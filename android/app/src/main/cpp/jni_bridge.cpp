#include <jni.h>
#include <pthread.h>
#include <string>
#include <stdexcept>
#include <android/log.h>
#include "botw_rt.h"

namespace {
struct Job { std::string path; uint64_t base; std::string result; };

void* worker(void* p) {
    Job* j = (Job*)p;
    try {
        rt_mem_init();
        FILE* f = fopen(j->path.c_str(), "rb");
        if (!f) { j->result = "cannot open image.bin"; return nullptr; }
        fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
        if (j->base + n > (1ull << 31)) { fclose(f); j->result = "image does not fit guest space"; return nullptr; }
        size_t got = fread(g_mem + j->base, 1, n, f); fclose(f);
        if (got != (size_t)n) { j->result = "short read on image.bin"; return nullptr; }
        rt_register_all();
        Ctx c;
        c.sp = 0x30000000ull;
        c.tpidr_el0 = 0x31000000ull;
        rt_call(c, j->base);
        j->result = "entry returned normally";
    } catch (const std::exception& e) {
        j->result = std::string("stopped: ") + e.what();
    }
    return nullptr;
}
}  // namespace

extern "C" JNIEXPORT jstring JNICALL
Java_dev_botwrecomp_NativeBridge_run(JNIEnv* env, jobject, jstring path, jlong base) {
    const char* p = env->GetStringUTFChars(path, nullptr);
    Job job{p, (uint64_t)base, ""};
    env->ReleaseStringUTFChars(path, p);
    // Guest code recurses on the host stack, so run it on a thread with a large one.
    pthread_attr_t attr; pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 512ull << 20);
    pthread_t t;
    if (pthread_create(&t, &attr, worker, &job) != 0) return env->NewStringUTF("could not start worker thread");
    pthread_join(t, nullptr);
    __android_log_print(ANDROID_LOG_INFO, "botw_native", "%s", job.result.c_str());
    return env->NewStringUTF(job.result.c_str());
}

extern "C" JNIEXPORT jint JNICALL
Java_dev_botwrecomp_NativeBridge_functionCount(JNIEnv*, jobject) {
    rt_register_all();   // idempotent
    return (jint)rt_function_count();
}
