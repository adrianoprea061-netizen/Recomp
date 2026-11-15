// JNI entry points for the recompiled-game runtime (runtime/ + generated/ sources).
#include <jni.h>
#include <pthread.h>
#include <atomic>
#include <cstdio>
#include <unistd.h>
#include <sys/stat.h>
#include <exception>
#include <string>
#include <android/log.h>
#include "runtime/botw_rt.h"

namespace {
struct Job { std::string path; uint64_t base; std::string result; };
std::atomic<bool> g_running{false};

void* worker(void* p) {
  Job* j = static_cast<Job*>(p);
  try {
    rt_mem_init();
    FILE* f = fopen(j->path.c_str(), "rb");
    if (!f) { j->result = "cannot open image.bin"; return nullptr; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0 || j->base + (uint64_t)n > (1ull << 31)) { fclose(f); j->result = "image empty or does not fit guest space"; return nullptr; }
    size_t got = fread(g_mem + j->base, 1, (size_t)n, f); fclose(f);
    if (got != (size_t)n) { j->result = "short read on image.bin"; return nullptr; }
    rt_register_all();
    Ctx c;
    c.sp = 0x30000000ull;
    c.tpidr_el0 = 0x31000000ull;
    rt_call(c, j->base);
    j->result = "entry returned normally";
  } catch (const std::exception& e) {
    j->result = std::string("stopped: ") + e.what();
  } catch (...) {
    j->result = "stopped: unknown error";
  }
  return nullptr;
}
}  // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_com_armrecomp_launcher_NativeBridge_runGame(JNIEnv* env, jobject, jstring path, jlong base) {
  if (g_running.exchange(true)) return env->NewStringUTF("already running");
  const char* p = env->GetStringUTFChars(path, nullptr);
  Job job{p, (uint64_t)base, ""};
  env->ReleaseStringUTFChars(path, p);
  // Recompiled guest code recurses on the host stack: run it on a thread with a big one.
  pthread_attr_t attr; pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 16ull << 20);
  pthread_t t;
  if (pthread_create(&t, &attr, worker, &job) != 0) { pthread_attr_destroy(&attr); g_running = false; return env->NewStringUTF("could not start worker thread (16 MiB stack)"); }
  pthread_attr_destroy(&attr);
  pthread_join(t, nullptr);
  g_running = false;
  __android_log_print(ANDROID_LOG_INFO, "armrecomp", "%s", job.result.c_str());
  return env->NewStringUTF(job.result.c_str());
}


extern "C" JNIEXPORT jstring JNICALL
Java_com_armrecomp_launcher_NativeBridge_runGameFd(JNIEnv* env, jobject, jint fd, jlong base) {
  if (g_running.exchange(true)) { close(fd); return env->NewStringUTF("already running"); }
  struct stat st{};
  if (fstat(fd, &st) != 0 || st.st_size <= 0 || (uint64_t)base + (uint64_t)st.st_size > (1ull << 31)) {
    close(fd); g_running = false;
    return env->NewStringUTF("image file is empty, inaccessible, or exceeds the guest image range");
  }
  struct FdJob { int fd; uint64_t base; size_t size; std::string result; } job{fd, (uint64_t)base, (size_t)st.st_size, ""};
  auto fdWorker = [](void* raw) -> void* {
    FdJob* j = static_cast<FdJob*>(raw);
    try {
      rt_mem_init();
      size_t total = j->size;
      if (!total) rt_fail("image.bin has zero length");
      size_t done = 0;
      while (done < total) {
        ssize_t n = pread(j->fd, g_mem + j->base + done, total - done, (off_t)done);
        if (n <= 0) rt_fail("short read while loading image.bin at %zu", done);
        done += (size_t)n;
      }
      rt_register_all();
      Ctx c; c.sp = 0x30000000ull; c.tpidr_el0 = 0x31000000ull;
      rt_call(c, j->base);
      j->result = "entry returned normally";
    } catch (const std::exception& e) { j->result = std::string("stopped: ") + e.what(); }
      catch (...) { j->result = "stopped: unknown error"; }
    close(j->fd); return nullptr;
  };
  pthread_attr_t attr; pthread_attr_init(&attr); pthread_attr_setstacksize(&attr, 16ull << 20);
  pthread_t t;
  if (pthread_create(&t, &attr, fdWorker, &job) != 0) {
    pthread_attr_destroy(&attr); close(fd); g_running = false;
    return env->NewStringUTF("could not start native worker thread");
  }
  pthread_attr_destroy(&attr); pthread_join(t, nullptr); g_running = false;
  __android_log_print(ANDROID_LOG_INFO, "armrecomp", "%s", job.result.c_str());
  return env->NewStringUTF(job.result.c_str());
}

extern "C" JNIEXPORT jint JNICALL
Java_com_armrecomp_launcher_NativeBridge_functionCount(JNIEnv*, jobject) {
  rt_register_all();  // idempotent
  return (jint)rt_function_count();
}

extern "C" JNIEXPORT jstring JNICALL
Java_com_armrecomp_launcher_NativeBridge_runtimeDiagnostics(JNIEnv* env, jclass) {
  const std::string report = rt_diagnostics();
  return env->NewStringUTF(report.c_str());
}
