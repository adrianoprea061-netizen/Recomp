// JNI entry points for the recompiled-game runtime (<repo>/runtime + generated sources)
// + on-device AArch64 -> C++ lifter with cooperative progress/cancellation.
#include <jni.h>
#include <pthread.h>
#include <atomic>
#include <cstdio>
#include <exception>
#include <string>
#include <unistd.h>
#include <android/log.h>
#include "runtime/botw_rt.h"
#include "a64_lifter.h"

namespace {
struct Job { std::string path; uint64_t base; std::string result; };
std::atomic<bool> g_running{false};

std::string str_of(JNIEnv* env, jstring j) {
  if (!j) return {};
  const char* c = env->GetStringUTFChars(j, nullptr);
  std::string s = c ? c : "";
  if (c) env->ReleaseStringUTFChars(j, c);
  return s;
}

std::string ascii(const std::string& in) {
  std::string o;
  for (char c : in) o += ((unsigned char)c < 0x80) ? c : '?';
  return o;
}

class JniProgressReporter {
public:
  JniProgressReporter(JNIEnv* env, jobject callbackObj)
      : env_(env), callback_(callbackObj) {
    if (callback_) {
      jclass cls = env_->GetObjectClass(callback_);
      methodId_ = env_->GetMethodID(cls, "onProgress", "(ILjava/lang/String;)Z");
      env_->DeleteLocalRef(cls);
    }
  }

  bool report(int percent, const std::string& message) {
    if (!callback_ || !methodId_) return true;
    jstring jMsg = env_->NewStringUTF(ascii(message).c_str());
    jboolean keepGoing = env_->CallBooleanMethod(callback_, methodId_, static_cast<jint>(percent), jMsg);
    env_->DeleteLocalRef(jMsg);
    if (env_->ExceptionCheck()) {
      env_->ExceptionClear();
      return false;
    }
    return keepGoing == JNI_TRUE;
  }

private:
  JNIEnv* env_;
  jobject callback_;
  jmethodID methodId_ = nullptr;
};

void* worker(void* p) {
  Job* j = static_cast<Job*>(p);
  try {
    rt_mem_init();
    rt_hle_reset();
    rt_region_clear();
    FILE* f = fopen(j->path.c_str(), "rb");
    if (!f) { j->result = "cannot open image.bin"; return nullptr; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0 || j->base + (uint64_t)n > (1ull << 31)) { fclose(f); j->result = "image empty or does not fit guest space"; return nullptr; }
    size_t got = fread(g_mem + j->base, 1, (size_t)n, f); fclose(f);
    if (got != (size_t)n) { j->result = "short read on image.bin"; return nullptr; }
    rt_region_add("image", j->base, (uint64_t)n, RT_PERM_R | RT_PERM_W | RT_PERM_X);
    rt_region_add("stack", 0x2F800000ull, 0x800000ull, RT_PERM_R | RT_PERM_W);
    rt_region_add("tls", 0x31000000ull, 0x1000ull, RT_PERM_R | RT_PERM_W);
    rt_region_add("import stubs", 0x7f000000ull, 0x100000ull, RT_PERM_X);
    rt_register_all();
    Ctx c;
    c.sp = 0x30000000ull;
    rt_prepare_main_thread(c);
    rt_call(c, j->base);
    j->result = "entry returned normally";
  } catch (const RtExit& e) {
    j->result = "process exited, code " + std::to_string(e.code);
  } catch (const std::exception& e) {
    j->result = std::string("stopped: ") + e.what();
  } catch (...) {
    j->result = "stopped: unknown error";
  }
  rt_shutdown(1500);
  return nullptr;
}
}  // namespace

// ---- Genuine AArch64 -> C++ Static Recompiler Lifter JNI Entry Point ----
extern "C" JNIEXPORT jboolean JNICALL
Java_dev_armrecomp_launcher_NativeBridge_nativeLiftNsoToCpp(
    JNIEnv* env,
    jobject /* thiz */,
    jstring nsoPath,
    jstring outDir,
    jlong baseAddr,
    jint funcsPerFile,
    jobject callback) {
  JniProgressReporter reporter(env, callback);
  std::string inNso = str_of(env, nsoPath);
  std::string outPath = str_of(env, outDir);

  recomp::LiftResult res = recomp::liftNsoToCppProject(
      inNso,
      outPath,
      static_cast<uint64_t>(baseAddr),
      static_cast<int>(funcsPerFile),
      [&reporter](int pct, const std::string& msg) -> bool {
        return reporter.report(pct, msg);
      });

  if (!res.ok) {
    if (!res.cancelled) {
      __android_log_print(ANDROID_LOG_ERROR, "armrecomp", "Lifter error: %s", res.error.c_str());
      reporter.report(0, "Lifter failed: " + res.error);
    }
    return JNI_FALSE;
  }

  double pctLifted = res.instructionCount > 0
      ? (100.0 * double(res.liftedCount) / double(res.instructionCount))
      : 100.0;
  char summary[256];
  std::snprintf(summary, sizeof(summary),
                "Lifted %zu functions, %zu/%zu insns (%.1f%%) into %zu C++ chunks",
                res.functionCount, res.liftedCount, res.instructionCount, pctLifted, res.chunkFileCount);
  __android_log_print(ANDROID_LOG_INFO, "armrecomp", "%s", summary);
  return JNI_TRUE;
}

// ---- Existing Runtime & RomFS JNI Entry Points ----
extern "C" JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_runGame(JNIEnv* env, jobject, jstring path, jlong base) {
  if (g_running.exchange(true)) return env->NewStringUTF("already running");
  const char* p = env->GetStringUTFChars(path, nullptr);
  Job job{p, (uint64_t)base, ""};
  env->ReleaseStringUTFChars(path, p);
  pthread_attr_t attr; pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 512ull << 20);
  pthread_t t;
  if (pthread_create(&t, &attr, worker, &job) != 0) { g_running = false; return env->NewStringUTF("could not start worker thread (512 MiB stack)"); }
  pthread_join(t, nullptr);
  g_running = false;
  __android_log_print(ANDROID_LOG_INFO, "armrecomp", "%s", job.result.c_str());
  return env->NewStringUTF(job.result.c_str());
}

extern "C" JNIEXPORT jint JNICALL
Java_dev_armrecomp_launcher_NativeBridge_functionCount(JNIEnv*, jobject) {
  rt_register_all();
  return (jint)rt_function_count();
}

extern "C" JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_diagnostics(JNIEnv* env, jobject) {
  return env->NewStringUTF(rt_diag_json().c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_mountRomFsImage(JNIEnv* env, jobject, jint fd) {
  std::string err;
  const bool ok = rt_romfs_mount_image(fd, err);
  return env->NewStringUTF(ascii(ok ? "RomFS image mounted: " + std::to_string(rt_romfs_file_count()) + " files" : "RomFS mount failed: " + err).c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_mountRomFsDir(JNIEnv* env, jobject, jstring path) {
  std::string err;
  const bool ok = rt_romfs_mount_dir(str_of(env, path).c_str(), err);
  return env->NewStringUTF(ascii(ok ? "RomFS folder mounted: " + std::to_string(rt_romfs_file_count()) + " files" : "RomFS mount failed: " + err).c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_dev_armrecomp_launcher_NativeBridge_unmountRomFs(JNIEnv*, jobject) { rt_romfs_unmount(); }

extern "C" JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_romFsList(JNIEnv* env, jobject, jstring path) {
  return env->NewStringUTF(ascii(rt_romfs_list(str_of(env, path).c_str())).c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_romFsStat(JNIEnv* env, jobject, jstring path) {
  uint64_t size = 0; bool dir = false;
  std::string r = !rt_romfs_stat(str_of(env, path).c_str(), &size, &dir) ? "missing" : dir ? "dir" : "file " + std::to_string(size);
  return env->NewStringUTF(r.c_str());
}

extern "C" JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_romFsRead(JNIEnv* env, jobject, jstring path, jlong offset, jint length) {
  const int want = length < 0 ? 0 : length > 64 ? 64 : length;
  unsigned char buf[64];
  const int64_t n = rt_romfs_read(str_of(env, path).c_str(), (uint64_t)offset, buf, (size_t)want);
  if (n < 0) return env->NewStringUTF("read failed");
  std::string hex, asc;
  char b[4];
  for (int64_t i = 0; i < n; ++i) { snprintf(b, sizeof b, "%02x", buf[i]); hex += b; asc += (buf[i] >= 0x20 && buf[i] < 0x7f) ? (char)buf[i] : '.'; }
  return env->NewStringUTF((std::to_string(n) + " bytes: " + hex + " | " + asc).c_str());
}
