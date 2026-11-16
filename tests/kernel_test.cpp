// Kernel HLE tests: native C++ functions stand in for guest code and use the RAW SVC ABI through rt_svc().
// Build: g++ -std=c++17 -pthread -I../runtime kernel_test.cpp ../runtime/rt.cpp -o kernel_test
#include "botw_rt.h"
#include "romfs_fixture.h"
#include <atomic>
#include <chrono>
#include <thread>

static int fails = 0;
static void check(const char* name, bool ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", name); fflush(stdout); if (!ok) ++fails; }

static uint32_t svc(Ctx& c, unsigned n, std::initializer_list<uint64_t> args = {}) {
    int i = 0; for (uint64_t a : args) c.x[i++] = a;
    rt_svc(c, n);
    return (uint32_t)c.x[0];
}
static const uint32_t TIMED_OUT = 0xEA01, INVALID_STATE = 0xFA01, INVALID_HANDLE = 0xE401, LISTENERS = 0x40000000;
static void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static uint32_t ld(uint64_t a) { return rt_ld<uint32_t>(a); }
static void st(uint64_t a, uint32_t v) { rt_st<uint32_t>(a, v); }

static const uint64_t STACK = 0x2F000000;
static uint32_t spawn(Ctx& c, rt_fn fn, uint64_t entry, uint64_t arg) {
    rt_register(entry, fn);
    uint32_t r = svc(c, 0x08, {0, entry, arg, STACK, 44, 0});
    if (r != 0) return 0;
    uint32_t h = (uint32_t)c.x[1];
    if (svc(c, 0x09, {h}) != 0) return 0;
    return h;
}
static bool join(Ctx& c, uint32_t h) {
    c.x[1] = 0x7F00; st(0x7F00, h);
    uint32_t r = svc(c, 0x18, {0, 0x7F00, 1, (uint64_t)5000000000ll});
    return r == 0;
}

// ---- guest functions ---------------------------------------------------------------------------
static void g_store_arg(Ctx& c) { st(0x5000, (uint32_t)c.x[0]); svc(c, 0x0A); }

static void g_mutex_contender(Ctx& c) {       // takes mutex word 0x6000 held by tag in [0x6100], with tag [0x6104]
    const uint32_t owner = ld(0x6100), tag = ld(0x6104);
    uint32_t e = owner;
    __atomic_compare_exchange_n((uint32_t*)(g_mem + 0x6000), &e, owner | LISTENERS, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);   // set HasListeners
    st(0x6108, 1);                                                                                                                 // "about to block"
    svc(c, 0x1A, {owner, 0x6000, tag});
    st(0x610C, ld(0x6000) == tag ? 1 : 2);        // are we the owner now?
    svc(c, 0x0A);
}

static void g_cv_waiter(Ctx& c) {             // mutex 0x7000, key 0x7100, tag [0x7200]
    const uint32_t tag = ld(0x7200);
    uint32_t e = 0;
    __atomic_compare_exchange_n((uint32_t*)(g_mem + 0x7000), &e, tag, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);   // lock
    st(0x7204, 1);
    uint32_t r = svc(c, 0x1C, {0x7000, 0x7100, tag, (uint64_t)-1});
    st(0x7208, r == 0 && ld(0x7000) == tag ? 1 : 2);   // woke up holding the mutex?
    svc(c, 0x0A);
}

static void g_addr_waiter(Ctx& c) {
    uint32_t r = svc(c, 0x34, {0x8000, 2, 5, (uint64_t)-1});   // wait while *0x8000 == 5
    st(0x8004, r == 0 ? 1 : 2);
    svc(c, 0x0A);
}

static void g_exit_proc(Ctx& c) { sleep_ms(30); svc(c, 0x07, {7}); }

// ---- IPC helpers ---------------------------------------------------------------------------------
static uint64_t TLS = 0x31000000;
static void ipc_clear() { memset(g_mem + TLS, 0, 0x100); }
static uint32_t ipc_result() { return ld(TLS + 16 + 8); }          // response without special header: raw at +16, result at +8

int main() {
    rt_mem_init();

    // A. events
    {
        rt_hle_reset(); Ctx c; rt_prepare_main_thread(c);
        check("main thread gets x1 = handle, TLS regs", c.x[1] != 0 && c.tpidrro_el0 == TLS && c.tpidr_el0 == TLS);
        check("CreateEvent ok", svc(c, 0x45) == 0 && c.x[1] != 0 && c.x[2] != 0 && c.x[1] != c.x[2]);
        const uint32_t w = (uint32_t)c.x[1], r = (uint32_t)c.x[2];
        st(0x7F00, r);
        check("wait on unsignaled event times out", svc(c, 0x18, {0, 0x7F00, 1, 0}) == TIMED_OUT);
        check("signal needs the writable handle", svc(c, 0x11, {r}) == INVALID_HANDLE);
        check("SignalEvent", svc(c, 0x11, {w}) == 0);
        check("wait returns index 0", svc(c, 0x18, {0, 0x7F00, 1, 0}) == 0 && c.x[1] == 0);
        check("ResetSignal clears", svc(c, 0x17, {r}) == 0);
        check("ResetSignal on cleared event = InvalidState", svc(c, 0x17, {r}) == INVALID_STATE);
        check("wait with 5 ms timeout", svc(c, 0x18, {0, 0x7F00, 1, 5000000}) == TIMED_OUT);
        check("CloseHandle ok then invalid", svc(c, 0x16, {w}) == 0 && svc(c, 0x16, {w}) == INVALID_HANDLE);
        check("unimplemented SVC fails closed with its name", [&] { try { svc(c, 0x04, {1, 2, 3}); } catch (const std::exception& e) { return std::string(e.what()).find("MapMemory not implemented") != std::string::npos; } return false; }());
    }
    // B. thread create / start / join
    {
        rt_hle_reset(); Ctx c; rt_prepare_main_thread(c);
        st(0x5000, 0);
        check("CreateThread rejects bad priority", svc(c, 0x08, {0, 0x1000, 1, STACK, 64, 0}) == 0xE001);
        check("CreateThread rejects bad core", svc(c, 0x08, {0, 0x1000, 1, STACK, 44, 9}) == 0xE201);
        uint32_t h = spawn(c, g_store_arg, 0x1000, 0x1234);
        check("thread started", h != 0);
        check("join via WaitSynchronization", join(c, h));
        check("thread ran with x0 = arg", ld(0x5000) == 0x1234);
        check("StartThread twice = InvalidState", svc(c, 0x09, {h}) == INVALID_STATE);
        check("GetThreadId works", svc(c, 0x25, {0, h}) == 0 && c.x[1] != 0);
    }
    // C. mutex arbitration handoff
    {
        rt_hle_reset(); Ctx c; rt_prepare_main_thread(c);
        const uint32_t mainTag = (uint32_t)c.x[1];
        st(0x6000, mainTag); st(0x6100, mainTag); st(0x6108, 0); st(0x610C, 0);
        c.x[0] = 0;
        svc(c, 0x08, {0, 0x1100, 0, STACK, 44, 0});
        rt_register(0x1100, g_mutex_contender);
        const uint32_t h = (uint32_t)c.x[1];
        st(0x6104, h);                                   // the contender's tag is its own handle
        svc(c, 0x09, {h});
        for (int i = 0; i < 200 && ld(0x6108) == 0; ++i) sleep_ms(5);
        sleep_ms(30);                                    // let it reach the blocking call
        check("contender is blocked while owner holds the mutex", ld(0x610C) == 0 && ld(0x6000) == (mainTag | LISTENERS));
        check("ArbitrateUnlock hands the mutex over", svc(c, 0x1B, {0x6000}) == 0);
        check("contender joined", join(c, h));
        check("contender now owns the mutex word", ld(0x610C) == 1 && ld(0x6000) == h);
    }
    // D. condition variable (process-wide key)
    {
        rt_hle_reset(); Ctx c; rt_prepare_main_thread(c);
        const uint32_t mainTag = (uint32_t)c.x[1];
        st(0x7000, 0); st(0x7100, 0); st(0x7204, 0); st(0x7208, 0);
        svc(c, 0x08, {0, 0x1200, 0, STACK, 44, 0});
        rt_register(0x1200, g_cv_waiter);
        const uint32_t h = (uint32_t)c.x[1];
        st(0x7200, h);
        svc(c, 0x09, {h});
        for (int i = 0; i < 200 && ld(0x7204) == 0; ++i) sleep_ms(5);
        for (int i = 0; i < 200 && ld(0x7000) != 0; ++i) sleep_ms(5);   // waiter released the mutex
        check("waiter released the mutex when it started waiting", ld(0x7000) == 0);
        st(0x7000, mainTag);                                              // main takes the mutex
        check("SignalProcessWideKey wakes one waiter", [&] { c.x[0] = 0x7100; c.x[1] = 1; rt_svc(c, 0x1D); return true; }());
        for (int i = 0; i < 200 && ld(0x7000) != (mainTag | LISTENERS); ++i) sleep_ms(5);   // woken waiter queued behind main
        check("woken waiter queues on the mutex (HasListeners set)", ld(0x7000) == (mainTag | LISTENERS));
        svc(c, 0x1B, {0x7000});                                           // main unlocks
        check("waiter joined", join(c, h));
        check("waiter returned holding the mutex", ld(0x7208) == 1 && ld(0x7000) == h);
        // timeout path: mutex is released and NOT re-held
        st(0x7300, mainTag);
        check("WaitProcessWideKeyAtomic times out", svc(c, 0x1C, {0x7300, 0x7400, mainTag, 10000000}) == TIMED_OUT);
        check("mutex stays released after timeout", ld(0x7300) == 0);
    }
    // E. address arbiter
    {
        rt_hle_reset(); Ctx c; rt_prepare_main_thread(c);
        st(0x8000, 5); st(0x8004, 0);
        check("WaitForAddress with false condition = InvalidState", svc(c, 0x34, {0x8000, 2, 9, (uint64_t)-1}) == INVALID_STATE);
        const uint32_t h = spawn(c, g_addr_waiter, 0x1300, 0);
        sleep_ms(60);
        check("waiter is parked", ld(0x8004) == 0);
        check("SignalToAddress wakes it", svc(c, 0x35, {0x8000, 0, 0, 1}) == 0);
        check("waiter finished", join(c, h) && ld(0x8004) == 1);
    }
    // F. IPC: sm:
    {
        rt_hle_reset(); Ctx c; rt_prepare_main_thread(c);
        memcpy(g_mem + 0x9000, "sm:\0\0\0\0\0\0\0\0\0", 12);
        check("ConnectToNamedPort('sm:')", svc(c, 0x1F, {0, 0x9000}) == 0 && c.x[1] != 0);
        const uint32_t sess = (uint32_t)c.x[1];
        memcpy(g_mem + 0x9100, "foo\0\0\0\0\0\0\0\0\0", 12);
        check("unknown port is NotFound", svc(c, 0x1F, {0, 0x9100}) == 0xE01);
        // Initialize: type 4, special header with pid flag, raw at 32
        ipc_clear();
        st(TLS, 4); st(TLS + 4, 6 | 0x80000000u); st(TLS + 8, 1);
        st(TLS + 32, 0x49434653); st(TLS + 36, 0); st(TLS + 40, 0); st(TLS + 44, 0);
        check("sm: Initialize", svc(c, 0x21, {sess}) == 0 && ld(TLS + 16) == 0x4F434653 && ipc_result() == 0);
        // GetService("fsp-srv"): type 4, no special header, raw at 16
        ipc_clear();
        st(TLS, 4); st(TLS + 4, 6);
        st(TLS + 16, 0x49434653); st(TLS + 24, 1);
        memcpy(g_mem + TLS + 32, "hid", 4);
        check("sm: GetService of an unimplemented service reports ServiceNotRegistered", svc(c, 0x21, {sess}) == 0 && ipc_result() == 0x415);
        check("diagnostics name the missing service", rt_diag_json().find("GetService('hid')") != std::string::npos);
        // control: QueryPointerBufferSize
        ipc_clear();
        st(TLS, 5); st(TLS + 4, 4);
        st(TLS + 16, 0x49434653); st(TLS + 24, 3);
        check("control QueryPointerBufferSize", svc(c, 0x21, {sess}) == 0 && ipc_result() == 0);
        // control: CloneCurrentObjectEx returns a moved handle
        ipc_clear();
        st(TLS, 5); st(TLS + 4, 5); st(TLS + 16, 0x49434653); st(TLS + 24, 4);
        uint32_t ok = svc(c, 0x21, {sess});
        check("CloneCurrentObjectEx moves a new session handle", ok == 0 && (ld(TLS + 4) >> 31) == 1 && ld(TLS + 12) != 0 && ((ld(TLS + 8) >> 5) & 0xF) == 1);
        check("SendSyncRequest on a bad handle", svc(c, 0x21, {0x1234}) == INVALID_HANDLE);
        check("json is valid-looking", rt_diag_json().front() == '{' && rt_diag_json().back() == '}');
    }
    // G. ExitProcess from a child stops the main thread's blocking wait
    {
        rt_hle_reset(); Ctx c; rt_prepare_main_thread(c);
        svc(c, 0x45);
        st(0x7F00, (uint32_t)c.x[2]);
        const uint32_t evr = (uint32_t)c.x[2]; (void)evr;
        spawn(c, g_exit_proc, 0x1400, 0);
        bool got = false; uint64_t code = 0;
        try { svc(c, 0x18, {0, 0x7F00, 1, (uint64_t)-1}); } catch (const RtExit& e) { got = true; code = e.code; }
        check("main wait is aborted by a child's ExitProcess(7)", got && code == 7);
    }
    // H. fsp-srv + RomFS storage: the guest asks the service for its RomFS and reads it by offset
    {
        rt_hle_reset(); Ctx c; rt_prepare_main_thread(c);
        std::vector<RomFile> files = {{"Pack/a.pack", pattern(3000, 11)}, {"b.bin", pattern(100, 12)}};
        RomPlan plan = build_romfs(files);
        std::string path, err;
        int fd = plan_to_fd(plan, path); unlink(path.c_str());
        check("mount RomFS image for the service test", rt_romfs_mount_image(fd, err));
        memcpy(g_mem + 0x9000, "sm:\0\0\0\0\0\0\0\0\0", 12);
        svc(c, 0x1F, {0, 0x9000});
        const uint32_t sm = (uint32_t)c.x[1];
        auto request = [&](uint32_t session, uint32_t cmd, const std::vector<uint32_t>& payload) {
            ipc_clear();
            st(TLS, 4); st(TLS + 4, 4 + (uint32_t)payload.size());
            st(TLS + 16, 0x49434653); st(TLS + 24, cmd);
            for (size_t i = 0; i < payload.size(); ++i) st(TLS + 32 + 4 * i, payload[i]);
            return svc(c, 0x21, {session});
        };
        // sm: GetService("fsp-srv") -> moved session handle
        ipc_clear();
        st(TLS, 4); st(TLS + 4, 6); st(TLS + 16, 0x49434653); st(TLS + 24, 1); memcpy(g_mem + TLS + 32, "fsp-srv", 8);
        check("sm: GetService('fsp-srv') succeeds with a moved handle", svc(c, 0x21, {sm}) == 0 && (ld(TLS + 4) >> 31) == 1 && ld(TLS + 12) != 0 && ld(TLS + 16 + 16 + 0) != 0x415);
        const uint32_t fsp = ld(TLS + 12);
        check("fsp-srv SetCurrentProcess", request(fsp, 1, {0, 0}) == 0 && ipc_result() == 0);
        check("fsp-srv OpenDataStorageByCurrentProcess returns a storage handle", request(fsp, 200, {}) == 0 && ipc_result() == 0 && (ld(TLS + 4) >> 31) == 1 && ld(TLS + 12) != 0);
        const uint32_t sto = ld(TLS + 12);
        // IStorage::GetSize
        check("IStorage GetSize", request(sto, 4, {}) == 0 && ld(TLS + 16 + 8) == 0 && ld(TLS + 32) == (uint32_t)plan.total && ld(TLS + 36) == 0);
        // IStorage::Read(offset, length) with a B descriptor (receive buffer) at 0xA000
        auto read_req = [&](uint64_t offset, uint64_t length, uint64_t buf, uint64_t bufsize) {
            ipc_clear();
            st(TLS, 4 | (1u << 24)); st(TLS + 4, 8);
            st(TLS + 8, (uint32_t)bufsize); st(TLS + 12, (uint32_t)buf); st(TLS + 16, 0);      // B descriptor: size, address, packed
            st(TLS + 32, 0x49434653); st(TLS + 40, 0);                                          // SFCI, cmd 0 = Read
            memcpy(g_mem + TLS + 48, &offset, 8); memcpy(g_mem + TLS + 56, &length, 8);
            return svc(c, 0x21, {sto});
        };
        memset(g_mem + 0xA000, 0, 0x100);
        check("IStorage Read of the RomFS header", read_req(0, 0x50, 0xA000, 0x100) == 0 && ipc_result() == 0 && memcmp(g_mem + 0xA000, plan.head.data(), 0x50) == 0);
        check("header the guest reads says 0x50", rt_ld<uint64_t>(0xA000) == 0x50);
        const uint64_t file_off = plan.data_start;     // first file's data (alignment 16 from data_start)
        memset(g_mem + 0xA000, 0, 0x100);
        check("IStorage Read of file data by image offset", read_req(file_off, 64, 0xA000, 64) == 0 && ipc_result() == 0 && memcmp(g_mem + 0xA000, files[0].data.data(), 64) == 0);
        check("IStorage Read out of range", read_req(plan.total - 4, 64, 0xA000, 64) == 0 && ipc_result() == 0x177A02);
        check("IStorage Read into a too-small buffer", read_req(0, 64, 0xA000, 8) == 0 && ipc_result() == 0xCA01);
        check("IStorage Write is refused (read-only)", request(sto, 1, {0, 0, 0, 0}) == 0 && ipc_result() == 0x3FFFF);
        check("unknown fsp-srv command is logged with its number", request(fsp, 51, {}) == 0 && ipc_result() == 0x3FFFF && rt_diag_json().find("fsp-srv: command 51 not implemented") != std::string::npos);
        check("diagnostics include RomFS read counters", rt_diag_json().find("\"romfs\":{\"mounted\":true,\"kind\":\"image\"") != std::string::npos);
        rt_romfs_unmount();
        check("without a mount the storage request reports path-not-found", request(fsp, 200, {}) == 0 && ipc_result() == 0x202);
    }
    rt_hle_reset();
    printf(fails ? "\n%d FAILURES\n" : "\nall kernel tests passed\n", fails);
    return fails != 0;
}
