// Minimal runtime for recompiled AArch64 code. Guest memory is one flat reservation (g_mem).
#pragma once
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <limits>
#include <type_traits>
#include <stdexcept>
#include <string>

struct Ctx {
    uint64_t x[32] = {};
    uint64_t sp = 0;
    bool n = false, z = false, c = false, v = false;
    uint64_t tpidr_el0 = 0, tpidrro_el0 = 0;
    uint64_t ex_addr = ~0ull, ex_val = 0;
    alignas(16) uint8_t vr[32][16] = {};   // SIMD&FP registers V0..V31 (little-endian lanes)
    uint32_t fpcr = 0, fpsr = 0;
};
typedef void (*rt_fn)(Ctx&);

extern uint8_t* g_mem;
void rt_register(uint64_t addr, rt_fn fn);
void rt_register_all();                 // generated: table.cpp
void rt_call(Ctx& c, uint64_t addr);    // indirect call / HLE dispatch
void rt_svc(Ctx& c, unsigned imm);      // Horizon supervisor calls (HLE)
uint64_t rt_cntvct();
uint64_t rt_cntfrq();
[[noreturn]] void rt_unimpl(Ctx& c, uint64_t pc, uint32_t word);
// Logs (logcat on Android) and throws std::runtime_error so a host app can report the failure.
[[noreturn]] void rt_fail(const char* fmt, ...);
void rt_mem_init();                     // reserves guest memory once
size_t rt_function_count();             // number of registered recompiled functions
#define RT_UNIMPL(c, pc, w) rt_unimpl((c), (pc), (w))

// Thrown by svcExitProcess so a host app can tell a clean exit from a failure.
struct RtExit : std::runtime_error { uint64_t code; explicit RtExit(uint64_t c) : std::runtime_error("process exited"), code(c) {} };

// ---- diagnostics (read-only, safe to call from another thread while the guest runs) --------------
enum { RT_PERM_R = 1, RT_PERM_W = 2, RT_PERM_X = 4 };
void rt_region_add(const char* name, uint64_t start, uint64_t size, uint32_t perm);
void rt_region_clear();
void rt_hle_reset();                    // clears HLE state + stats (call before each run; stops leftover guest threads)
void rt_prepare_main_thread(Ctx& c);    // call on the thread that runs the entry point: sets TLS regs, x0 = 0, x1 = main thread handle
void rt_shutdown(unsigned ms);          // ask all guest threads to stop and wait up to ms for them
std::string rt_diagnostics();           // plain-text report (compat)
//                    // clears HLE state + stats (call before each run)
std::string rt_diag_json();             // regions, svc statistics, last error, heap, function count

template <class T> static inline T rt_ld(uint64_t a) { T v; memcpy(&v, g_mem + a, sizeof v); return v; }
template <class T> static inline void rt_st(uint64_t a, T v) { memcpy(g_mem + a, &v, sizeof v); }

static inline bool rt_cond(const Ctx& c, int cc) {
    bool r;
    switch (cc >> 1) {
        case 0: r = c.z; break;
        case 1: r = c.c; break;
        case 2: r = c.n; break;
        case 3: r = c.v; break;
        case 4: r = c.c && !c.z; break;
        case 5: r = c.n == c.v; break;
        case 6: r = (c.n == c.v) && !c.z; break;
        default: return true;
    }
    return (cc & 1) ? !r : r;
}
static inline uint64_t rt_adds64(Ctx& c, uint64_t a, uint64_t b, uint64_t cin) {
    unsigned __int128 u = (unsigned __int128)a + b + cin;
    uint64_t r = (uint64_t)u;
    c.n = r >> 63; c.z = r == 0; c.c = (u >> 64) & 1; c.v = (((a ^ r) & (b ^ r)) >> 63) & 1;
    return r;
}
static inline uint32_t rt_adds32(Ctx& c, uint32_t a, uint32_t b, uint64_t cin) {
    uint64_t u = (uint64_t)a + b + cin;
    uint32_t r = (uint32_t)u;
    c.n = r >> 31; c.z = r == 0; c.c = (u >> 32) & 1; c.v = (((a ^ r) & (b ^ r)) >> 31) & 1;
    return r;
}
static inline void rt_logic_flags64(Ctx& c, uint64_t r) { c.n = r >> 63; c.z = r == 0; c.c = c.v = false; }
static inline void rt_logic_flags32(Ctx& c, uint32_t r) { c.n = r >> 31; c.z = r == 0; c.c = c.v = false; }
static inline uint64_t rt_ror64(uint64_t v, unsigned n) { n &= 63; return n ? (v >> n) | (v << (64 - n)) : v; }
static inline uint32_t rt_ror32(uint32_t v, unsigned n) { n &= 31; return n ? (v >> n) | (v << (32 - n)) : v; }
static inline uint64_t rt_udiv64(uint64_t a, uint64_t b) { return b ? a / b : 0; }
static inline uint32_t rt_udiv32(uint32_t a, uint32_t b) { return b ? a / b : 0; }
static inline uint64_t rt_sdiv64(uint64_t a, uint64_t b) {
    int64_t x = (int64_t)a, y = (int64_t)b;
    if (!y) return 0;
    if (y == -1) return (uint64_t)(0 - (uint64_t)x);
    return (uint64_t)(x / y);
}
static inline uint32_t rt_sdiv32(uint32_t a, uint32_t b) {
    int32_t x = (int32_t)a, y = (int32_t)b;
    if (!y) return 0;
    if (y == -1) return (uint32_t)(0 - (uint32_t)x);
    return (uint32_t)(x / y);
}

// ---- read-only RomFS access by path (plain RomFS image or extracted folder; nothing is decrypted) ----------
bool rt_romfs_mount_image(int fd, std::string& err);   // takes ownership of fd (also on failure)
bool rt_romfs_mount_dir(const char* path, std::string& err);
void rt_romfs_unmount();
bool rt_romfs_mounted();
bool rt_romfs_stat(const char* path, uint64_t* size, bool* is_dir);                 // "a/b/c" or "/a/b/c"; no ".."
int64_t rt_romfs_read(const char* path, uint64_t off, void* dst, size_t len);       // bytes copied, 0 at EOF, -1 on error
int64_t rt_romfs_read_guest(const char* path, uint64_t off, uint64_t guest_dst, uint64_t len);   // writes into g_mem
std::string rt_romfs_list(const char* dir);                                          // one name per line, directories end in '/'
uint64_t rt_romfs_file_count();
std::string rt_romfs_diag_json();

#include "rt_simd.h"
