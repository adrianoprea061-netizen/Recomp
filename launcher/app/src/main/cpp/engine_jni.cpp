// JNI entry points for the recompiled-game runtime (<repo>/runtime + generated sources).
#include <jni.h>
#include <pthread.h>
#include <atomic>
#include <cstdio>
#include <exception>
#include <string>
#include <android/log.h>
#include "botw_rt.h"

namespace {
struct Job { std::string path; uint64_t base; std::string result; };
std::atomic<bool> g_running{false};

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
    rt_prepare_main_thread(c);   // TLS registers, x0 = 0, x1 = main thread handle (what the kernel passes to a main thread)
    rt_call(c, j->base);
    j->result = "entry returned normally";
  } catch (const RtExit& e) {
    j->result = "process exited, code " + std::to_string(e.code);
  } catch (const std::exception& e) {
    j->result = std::string("stopped: ") + e.what();
  } catch (...) {
    j->result = "stopped: unknown error";
  }
  rt_shutdown(1500);   // ask leftover guest threads to stop at their next kernel call
  return nullptr;
}
}  // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_runGame(JNIEnv* env, jobject, jstring path, jlong base) {
  if (g_running.exchange(true)) return env->NewStringUTF("already running");
  const char* p = env->GetStringUTFChars(path, nullptr);
  Job job{p, (uint64_t)base, ""};
  env->ReleaseStringUTFChars(path, p);
  // Recompiled guest code recurses on the host stack: run it on a thread with a big one.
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
  rt_register_all();  // idempotent
  return (jint)rt_function_count();
}

extern "C" JNIEXPORT jstring JNICALL
Java_dev_armrecomp_launcher_NativeBridge_diagnostics(JNIEnv* env, jobject) {
  return env->NewStringUTF(rt_diag_json().c_str());   // ASCII-only JSON, safe for NewStringUTF
}
