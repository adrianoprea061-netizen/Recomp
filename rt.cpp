#include "botw_rt.h"
#include <unordered_map>
#include <chrono>
#include <cstdarg>
#include <stdexcept>
#include <sys/mman.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif

uint8_t* g_mem = nullptr;
static std::unordered_map<uint64_t, rt_fn> g_fn;
static const uint64_t HLE_BASE = 0x7f000000ull;   // import stubs live here

void rt_fail(const char* fmt, ...) {
    char buf[512];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_ERROR, "botw_rt", "%s", buf);
#else
    fprintf(stderr, "%s\n", buf);
#endif
    throw std::runtime_error(buf);
}

void rt_register(uint64_t a, rt_fn f) { g_fn[a] = f; }
size_t rt_function_count() { return g_fn.size(); }

void rt_call(Ctx& c, uint64_t a) {
    auto it = g_fn.find(a);
    if (it != g_fn.end()) { it->second(c); return; }
    if (a >= HLE_BASE && a < HLE_BASE + 0x100000)
        rt_fail("[hle] unimplemented import stub #%llu", (unsigned long long)((a - HLE_BASE) / 4));
    rt_fail("[rt] call to unknown guest address 0x%llx", (unsigned long long)a);
}
void rt_svc(Ctx& c, unsigned imm) {
    rt_fail("[svc] 0x%x not implemented (x0=%llx)", imm, (unsigned long long)c.x[0]);
}
uint64_t rt_cntvct() {
    using namespace std::chrono;
    return duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count() * 192 / 10000;  // 19.2 MHz
}
uint64_t rt_cntfrq() { return 19200000; }
void rt_unimpl(Ctx&, uint64_t pc, uint32_t w) {
    rt_fail("[rt] instruction not lifted yet: pc=0x%llx word=0x%08x", (unsigned long long)pc, w);
}

void rt_mem_init() {
    if (g_mem) return;
    void* p = mmap(nullptr, 1ull << 32, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) rt_fail("mmap of 4 GiB guest space failed");
    g_mem = (uint8_t*)p;
}
