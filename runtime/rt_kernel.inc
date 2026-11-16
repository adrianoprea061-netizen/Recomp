// Horizon kernel HLE: raw supervisor-call (SVC) ABI, threads, events, mutex / condition-variable arbitration,
// address arbiter, minimal IPC (sm: only), guest region table and diagnostics.
//
// Included at the end of rt.cpp so every existing build that compiles rt.cpp alone keeps working.
//
// ABI note: guest code executes the RAW kernel convention (what libnx's svc stubs pass to `svc`), not the
// libnx C prototypes. E.g. svcCreateThread takes entry/arg/stack in x1..x3 and returns the handle in w1.
//
// Concurrency model: all kernel objects and wait queues share one mutex (K) and one condition variable (KCV).
// Simple, obviously free of lost wake-ups, and fast enough for a prototype.
//
// NOT implemented (fail closed with a precise message): MapMemory/UnmapMemory, shared/transfer/code memory,
// CreateSession/ReplyAndReceive (guest-hosted services), domains, services other than sm:, exceptions.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <sstream>
#include <thread>
#include <unordered_map>
#include <vector>
#include <pthread.h>
#include <sched.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace {

// ---- result codes (module | description << 9)
// NB: not "R_OK": <unistd.h> defines that as a macro (access() mode = 4) and silently rewrote every success code. ---------------------------------------------------
constexpr uint32_t KRES_OK = 0, R_NOT_FOUND = 0xE01, R_INVALID_SIZE = 0xCA01, R_INVALID_ADDR = 0xCC01, R_OUT_OF_RESOURCE = 0xCE01,
                   R_INVALID_PRIORITY = 0xE001, R_INVALID_PROCESSOR = 0xE201, R_INVALID_HANDLE = 0xE401, R_TIMED_OUT = 0xEA01,
                   R_CANCELLED = 0xEC01, R_INVALID_ENUM = 0xF001, R_INVALID_STATE = 0xFA01,
                   R_SM_NOT_REGISTERED = 0x415,   // sm: "service not registered"
                   R_FS_NOT_FOUND = 0x202,        // fs 2002-0001 (path not found)
                   R_FS_OUT_OF_RANGE = 0x177A02,  // fs 2002-3005 (out of range)
                   R_HLE_UNIMPL = 0x3FFFF;        // NOT a real Horizon code: "this HLE command is not implemented"
constexpr uint32_t MUTEX_HAS_LISTENERS = 0x40000000u;
constexpr uint32_t PSEUDO_CUR_THREAD = 0xFFFF8000u, PSEUDO_CUR_PROCESS = 0xFFFF8001u;
constexpr uint64_t HEAP_BASE = 0x40000000ull, HEAP_MAX = 0x3E000000ull;   // below the import stubs at 0x7f000000
constexpr uint64_t TLS_BASE = 0x31000000ull, TLS_STRIDE = 0x1000ull;
constexpr size_t MAX_THREADS = 256;
constexpr size_t CHILD_STACK_BYTES = 32ull << 20;   // host stack per guest thread (lifted code recurses on it)

// ---- diagnostics state (guarded by g_mu) ---------------------------------------------------------
struct Region { std::string name; uint64_t start, size; uint32_t perm; };
std::mutex g_mu;
std::vector<Region> g_regions;
std::map<unsigned, uint64_t> g_svc_counts;
unsigned g_last_svc = 0xFFFFFFFF;
std::string g_last_error, g_debug_tail;
uint64_t g_heap_size = 0;
std::mutex g_ipc_mu;
std::deque<std::string> g_ipc_log;
std::atomic<uint64_t> g_threads_created{0}, g_threads_started{0}, g_threads_alive{0}, g_handles_open{0};

void ipc_log(const std::string& s) {
    std::lock_guard<std::mutex> l(g_ipc_mu);
    g_ipc_log.push_back(s);
    if (g_ipc_log.size() > 48) g_ipc_log.pop_front();
}

const char* svc_name(unsigned n) {
    switch (n) {
        case 0x01: return "SetHeapSize"; case 0x02: return "SetMemoryPermission"; case 0x03: return "SetMemoryAttribute";
        case 0x04: return "MapMemory"; case 0x05: return "UnmapMemory"; case 0x06: return "QueryMemory";
        case 0x07: return "ExitProcess"; case 0x08: return "CreateThread"; case 0x09: return "StartThread";
        case 0x0A: return "ExitThread"; case 0x0B: return "SleepThread"; case 0x0C: return "GetThreadPriority";
        case 0x0D: return "SetThreadPriority"; case 0x0E: return "GetThreadCoreMask"; case 0x0F: return "SetThreadCoreMask";
        case 0x10: return "GetCurrentProcessorNumber"; case 0x11: return "SignalEvent"; case 0x12: return "ClearEvent";
        case 0x13: return "MapSharedMemory"; case 0x14: return "UnmapSharedMemory"; case 0x15: return "CreateTransferMemory";
        case 0x16: return "CloseHandle"; case 0x17: return "ResetSignal"; case 0x18: return "WaitSynchronization";
        case 0x19: return "CancelSynchronization"; case 0x1A: return "ArbitrateLock"; case 0x1B: return "ArbitrateUnlock";
        case 0x1C: return "WaitProcessWideKeyAtomic"; case 0x1D: return "SignalProcessWideKey"; case 0x1E: return "GetSystemTick";
        case 0x1F: return "ConnectToNamedPort"; case 0x21: return "SendSyncRequest"; case 0x22: return "SendSyncRequestWithUserBuffer";
        case 0x24: return "GetProcessId"; case 0x25: return "GetThreadId"; case 0x26: return "Break";
        case 0x27: return "OutputDebugString"; case 0x28: return "ReturnFromException"; case 0x29: return "GetInfo";
        case 0x2C: return "MapPhysicalMemory"; case 0x2D: return "UnmapPhysicalMemory";
        case 0x34: return "WaitForAddress"; case 0x35: return "SignalToAddress"; case 0x40: return "CreateSession";
        case 0x41: return "AcceptSession"; case 0x43: return "ReplyAndReceive"; case 0x45: return "CreateEvent";
        default: return "?";
    }
}

void json_str(std::string& o, const std::string& s) {
    o += '"';
    for (unsigned char ch : s) {
        if (ch == '"' || ch == '\\') { o += '\\'; o += (char)ch; }
        else if (ch == '\n') o += "\\n";
        else if (ch < 0x20 || ch >= 0x80) o += ch < 0x20 ? ' ' : '?';   // keep the JSON valid ASCII for JNI
        else o += (char)ch;
    }
    o += '"';
}

void log_line(const std::string& s) {
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_INFO, "botw_hle", "%s", s.c_str());
#else
    fprintf(stderr, "%s\n", s.c_str());
#endif
}

// ---- kernel objects ------------------------------------------------------------------------------
struct Thread {
    uint32_t handle = 0;
    uint64_t id = 0, entry = 0, arg = 0, stack_top = 0, tls = 0, affinity = 0xF;
    int prio = 44, core = 0;
    bool started = false, finished = false, cancelled = false, is_main = false;
};
struct Event { bool signaled = false; };
struct Session { std::string service; };
enum class Kind { Thread, WEvent, REvent, Session };
struct Obj { Kind kind; std::shared_ptr<Thread> th; std::shared_ptr<Event> ev; std::shared_ptr<Session> se; };

struct MutexWaiter { uint32_t tag; bool granted = false; };
struct CvWaiter { uint32_t tag; uint64_t mutex_addr; bool signaled = false; };
struct AddrWaiter { bool woken = false; };

std::mutex K;
std::condition_variable KCV;
std::unordered_map<uint32_t, Obj> g_objs;
std::map<uint64_t, std::deque<MutexWaiter*>> g_mx;
std::map<uint64_t, std::deque<CvWaiter*>> g_cvq;
std::map<uint64_t, std::deque<AddrWaiter*>> g_addrq;
uint32_t g_next_handle = 0xD000;
uint64_t g_next_tid = 0x1000;
unsigned g_tls_slot = 0;
bool g_exit = false, g_main_ready = false;
uint64_t g_exit_code = 0;
std::string g_fatal;
std::shared_ptr<Thread> g_main_thread;
thread_local Thread* t_cur = nullptr;

struct GuestThreadExit : std::exception { const char* what() const noexcept override { return "guest thread exited"; } };

// ---- small helpers (K held where noted) ----------------------------------------------------------
inline bool in_mem(uint64_t a, uint64_t n) { return a < (1ull << 32) && n <= (1ull << 32) - a; }
inline bool word_ok(uint64_t a) { return (a & 3) == 0 && in_mem(a, 4) && a >= 0x1000; }
inline uint32_t* wptr(uint64_t a) { return reinterpret_cast<uint32_t*>(g_mem + a); }
inline uint32_t aload(uint64_t a) { return __atomic_load_n(wptr(a), __ATOMIC_SEQ_CST); }
inline void astore(uint64_t a, uint32_t v) { __atomic_store_n(wptr(a), v, __ATOMIC_SEQ_CST); }
inline bool acas(uint64_t a, uint32_t& exp, uint32_t des) {
    return __atomic_compare_exchange_n(wptr(a), &exp, des, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
inline uint32_t ld32(uint64_t a) { uint32_t v; memcpy(&v, g_mem + a, 4); return v; }
inline void st32(uint64_t a, uint32_t v) { memcpy(g_mem + a, &v, 4); }

uint32_t new_handle_locked(Obj o) { uint32_t h = g_next_handle++; g_objs[h] = std::move(o); ++g_handles_open; return h; }

std::shared_ptr<Thread> make_main_locked() {
    auto t = std::make_shared<Thread>();
    t->is_main = true; t->started = true; t->id = g_next_tid++; t->tls = TLS_BASE + (g_tls_slot++) * TLS_STRIDE;
    Obj o{Kind::Thread, t, nullptr, nullptr};
    t->handle = new_handle_locked(o);
    g_main_thread = t;
    return t;
}
Thread* cur_locked() {
    if (!t_cur) { auto t = g_main_thread ? g_main_thread : make_main_locked(); t_cur = t.get(); }
    return t_cur;
}
std::shared_ptr<Thread> thread_by_handle_locked(uint32_t h) {
    if (h == PSEUDO_CUR_THREAD) { Thread* c = cur_locked(); auto it = g_objs.find(c->handle); return it == g_objs.end() ? nullptr : it->second.th; }
    auto it = g_objs.find(h);
    return (it != g_objs.end() && it->second.kind == Kind::Thread) ? it->second.th : nullptr;
}
[[noreturn]] void throw_exit_locked() {
    if (!g_fatal.empty()) throw std::runtime_error(g_fatal);
    throw RtExit(g_exit_code);
}
// Wait with an optional deadline. timeout_ns < 0 means "forever". Returns false on timeout. Exits abort the guest.
template <class Pred> bool wait_locked(std::unique_lock<std::mutex>& lk, int64_t timeout_ns, Pred pred) {
    auto done = [&] { return g_exit || pred(); };
    bool ok;
    if (timeout_ns < 0 || timeout_ns > 4000000000000000ll) { KCV.wait(lk, done); ok = true; }
    else ok = KCV.wait_for(lk, std::chrono::nanoseconds(timeout_ns), done);
    if (g_exit) throw_exit_locked();
    return ok && pred();
}

template <class Pred> bool wait_locked_nothrow(std::unique_lock<std::mutex>& lk, int64_t timeout_ns, Pred pred) {
    auto done = [&] { return g_exit || pred(); };
    if (timeout_ns < 0 || timeout_ns > 4000000000000000ll) KCV.wait(lk, done);
    else KCV.wait_for(lk, std::chrono::nanoseconds(timeout_ns), done);
    return pred();
}

// Unlock protocol shared by ArbitrateUnlock and WaitProcessWideKeyAtomic: hand the mutex to the next waiter.
void release_mutex_locked(uint64_t addr) {
    auto it = g_mx.find(addr);
    if (it == g_mx.end() || it->second.empty()) { if (it != g_mx.end()) g_mx.erase(it); astore(addr, 0); return; }
    MutexWaiter* w = it->second.front();
    it->second.pop_front();
    const bool more = !it->second.empty();
    if (!more) g_mx.erase(it);
    astore(addr, w->tag | (more ? MUTEX_HAS_LISTENERS : 0u));
    w->granted = true;
    KCV.notify_all();
}
// Acquire a mutex word we do not currently own, queueing behind the owner if necessary.
void acquire_mutex_locked(std::unique_lock<std::mutex>& lk, uint64_t addr, uint32_t tag) {
    for (;;) {
        uint32_t v = aload(addr);
        if (v == 0) { uint32_t e = 0; if (acas(addr, e, tag)) return; continue; }
        if (!(v & MUTEX_HAS_LISTENERS)) { uint32_t e = v; if (!acas(addr, e, v | MUTEX_HAS_LISTENERS)) continue; }
        MutexWaiter w{tag};
        g_mx[addr].push_back(&w);
        KCV.wait(lk, [&] { return w.granted || g_exit; });
        if (w.granted) return;
        auto& q = g_mx[addr];
        for (auto it = q.begin(); it != q.end(); ++it) if (*it == &w) { q.erase(it); break; }
        throw_exit_locked();
    }
}

// ---- guest threads -------------------------------------------------------------------------------
struct ThreadStart { std::shared_ptr<Thread> t; };

void* guest_thread_main(void* p) {
    std::unique_ptr<ThreadStart> ts(static_cast<ThreadStart*>(p));
    std::shared_ptr<Thread> t = ts->t;
    t_cur = t.get();
    Ctx c;
    c.x[0] = t->arg;
    c.sp = t->stack_top;
    c.tpidr_el0 = c.tpidrro_el0 = t->tls;
    try { rt_call(c, t->entry); }
    catch (const GuestThreadExit&) {}
    catch (const RtExit& e) {
        std::lock_guard<std::mutex> l(K);
        if (!g_exit) { g_exit = true; g_exit_code = e.code; }
    }
    catch (const std::exception& e) {
        std::lock_guard<std::mutex> l(K);
        if (!g_exit) { g_exit = true; g_fatal = "[thread 0x" + [&] { char b[16]; snprintf(b, sizeof b, "%llx", (unsigned long long)t->id); return std::string(b); }() + "] " + e.what(); }
    }
    {
        std::lock_guard<std::mutex> l(K);
        t->finished = true;
        --g_threads_alive;
        KCV.notify_all();
    }
    return nullptr;
}

uint32_t clamp_core(int64_t core, bool& ok) { ok = core == -2 || (core >= 0 && core <= 3); return (uint32_t)(core == -2 ? 0 : core); }

}  // namespace

#include "rt_romfs.inc"

// ================================================================================================
// public: diagnostics / lifecycle
// ================================================================================================
void rt_diag_set_error(const std::string& msg) { std::lock_guard<std::mutex> l(g_mu); g_last_error = msg; }

void rt_region_add(const char* name, uint64_t start, uint64_t size, uint32_t perm) {
    std::lock_guard<std::mutex> l(g_mu);
    for (auto& r : g_regions) if (r.name == name) { r.start = start; r.size = size; r.perm = perm; return; }
    g_regions.push_back({name, start, size, perm});
}
void rt_region_clear() { std::lock_guard<std::mutex> l(g_mu); g_regions.clear(); }

// Ask every guest thread to stop (they notice at their next kernel call) and wait up to `ms` for them to finish.
void rt_shutdown(unsigned ms) {
    {
        std::lock_guard<std::mutex> l(K);
        if (!g_exit) { g_exit = true; g_exit_code = 0; }
        KCV.notify_all();
    }
    for (unsigned waited = 0; g_threads_alive.load() > 0 && waited < ms; waited += 5) std::this_thread::sleep_for(std::chrono::milliseconds(5));
}

void rt_hle_reset() {
    rt_shutdown(500);   // previous run's threads, if any
    {
        std::lock_guard<std::mutex> l(K);
        g_objs.clear(); g_mx.clear(); g_cvq.clear(); g_addrq.clear();
        g_next_handle = 0xD000; g_next_tid = 0x1000; g_tls_slot = 0;
        g_exit = false; g_exit_code = 0; g_fatal.clear(); g_main_thread.reset();
        g_threads_created = 0; g_threads_started = 0; g_handles_open = 0;
    }
    t_cur = nullptr;
    { std::lock_guard<std::mutex> l(g_ipc_mu); g_ipc_log.clear(); }
    std::lock_guard<std::mutex> l(g_mu);
    g_svc_counts.clear(); g_last_svc = 0xFFFFFFFF; g_last_error.clear(); g_debug_tail.clear(); g_heap_size = 0;
    for (size_t i = 0; i < g_regions.size();) if (g_regions[i].name == "heap") g_regions.erase(g_regions.begin() + i); else ++i;
}

// Call on the thread that will run the guest entry point. Mirrors what the kernel does for the main thread.
void rt_prepare_main_thread(Ctx& c) {
    std::lock_guard<std::mutex> l(K);
    t_cur = nullptr;
    g_main_thread.reset();
    Thread* t = cur_locked();
    c.tpidr_el0 = c.tpidrro_el0 = t->tls;
    c.x[0] = 0;
    c.x[1] = t->handle;   // loader convention: x1 = main thread handle
    g_main_ready = true;
}

std::string rt_diag_json() {
    std::string o;
    {
        std::lock_guard<std::mutex> l(g_mu);
        o = "{\"functions\":" + std::to_string(rt_function_count()) + ",\"guest_reserved\":" + std::to_string(g_mem ? (1ull << 32) : 0ull) +
            ",\"heap_size\":" + std::to_string(g_heap_size) + ",\"regions\":[";
        for (size_t i = 0; i < g_regions.size(); ++i) {
            if (i) o += ',';
            o += "{\"name\":"; json_str(o, g_regions[i].name);
            o += ",\"start\":" + std::to_string(g_regions[i].start) + ",\"size\":" + std::to_string(g_regions[i].size) + ",\"perm\":" + std::to_string(g_regions[i].perm) + "}";
        }
        o += "],\"svc\":[";
        bool first = true;
        for (auto& kv : g_svc_counts) {
            if (!first) o += ',';
            first = false;
            o += "{\"num\":" + std::to_string(kv.first) + ",\"name\":"; json_str(o, svc_name(kv.first));
            o += ",\"count\":" + std::to_string(kv.second) + "}";
        }
        o += "],\"last_svc\":" + (g_last_svc == 0xFFFFFFFF ? std::string("-1") : std::to_string(g_last_svc)) + ",\"last_error\":";
        json_str(o, g_last_error);
        o += ",\"debug_output\":"; json_str(o, g_debug_tail);
    }
    o += ",\"threads\":{\"created\":" + std::to_string(g_threads_created.load()) + ",\"started\":" + std::to_string(g_threads_started.load()) +
         ",\"alive\":" + std::to_string(g_threads_alive.load()) + "},\"handles\":" + std::to_string(g_handles_open.load()) + ",\"ipc\":[";
    {
        std::lock_guard<std::mutex> l(g_ipc_mu);
        for (size_t i = 0; i < g_ipc_log.size(); ++i) { if (i) o += ','; json_str(o, g_ipc_log[i]); }
    }
    o += "],\"romfs\":" + rt_romfs::diag_json() + "}";
    return o;
}

// Plain-text report kept for older callers (engine_jni.cpp at the repo root).
std::string rt_diagnostics() {
    std::ostringstream o;
    o << "Registered functions: " << rt_function_count() << "\n";
    o << "Guest memory: " << (g_mem ? "reserved 4 GiB virtual range" : "not initialized") << "\n";
    {
        std::lock_guard<std::mutex> l(g_mu);
        o << "Guest map:\n";
        for (auto& r : g_regions) { char b[96]; snprintf(b, sizeof b, "  0x%08llx-0x%08llx  %s\n", (unsigned long long)r.start, (unsigned long long)(r.start + r.size - 1), r.name.c_str()); o << b; }
        unsigned long long n = 0; for (auto& kv : g_svc_counts) n += kv.second;
        o << "SVC calls observed: " << n << "\n";
        char b[32]; snprintf(b, sizeof b, "0x%x", g_last_svc == 0xFFFFFFFF ? 0u : g_last_svc);
        o << "Last SVC: " << b << "\n";
        o << "Last runtime error: " << (g_last_error.empty() ? "none" : g_last_error) << "\n";
    }
    o << "Guest threads created/started/alive: " << g_threads_created.load() << "/" << g_threads_started.load() << "/" << g_threads_alive.load() << "\n";
    { std::lock_guard<std::mutex> l(g_ipc_mu); for (auto& s : g_ipc_log) o << "IPC: " << s << "\n"; }
    return o.str();
}

// ================================================================================================
// IPC (CMIF over the thread's TLS command buffer). Only the sm: port and its session are provided.
// ================================================================================================
namespace {

struct IpcRequest {
    uint32_t type = 0;
    bool pid = false;
    uint32_t copy = 0, move = 0;
    uint64_t raw = 0;        // guest address of the raw data section
    uint32_t raw_words = 0;
    uint32_t nx = 0, na = 0, nb = 0, nw = 0;
    uint64_t b_desc = 0;     // guest address of the first "B" (receive buffer) descriptor
};

bool parse_request(uint64_t tls, IpcRequest& r) {
    const uint32_t h0 = ld32(tls), h1 = ld32(tls + 4);
    r.type = h0 & 0xFFFF;
    const uint32_t nx = (h0 >> 16) & 0xF, na = (h0 >> 20) & 0xF, nb = (h0 >> 24) & 0xF, nw = (h0 >> 28) & 0xF;
    r.raw_words = h1 & 0x3FF;
    uint32_t off = 8;
    if ((h1 >> 31) & 1) {
        const uint32_t sp = ld32(tls + 8);
        r.pid = sp & 1; r.copy = (sp >> 1) & 0xF; r.move = (sp >> 5) & 0xF;
        off = 12 + (r.pid ? 8 : 0) + 4 * (r.copy + r.move);
    }
    r.nx = nx; r.na = na; r.nb = nb; r.nw = nw;
    off += 8 * nx;
    off += 12 * na;
    r.b_desc = tls + off;                    // B descriptors follow the A descriptors
    off += 12 * (nb + nw);
    off = (off + 15) & ~15u;                 // raw data is 16-byte aligned within the command buffer
    if (off + 16 > 0x100) return false;
    r.raw = tls + off;
    return true;
}

// Writes a CMIF response at tls: optional moved handle, result code and raw payload words.
void write_response(uint64_t tls, uint32_t result, const std::vector<uint32_t>& payload, const std::vector<uint32_t>& move_handles) {
    memset(g_mem + tls, 0, 0x100);
    const bool special = !move_handles.empty();
    uint32_t off = 8;
    if (special) off = 12 + 4 * (uint32_t)move_handles.size();
    const uint32_t raw_off = (off + 15) & ~15u;
    const uint32_t raw_words = 4 + (uint32_t)payload.size();
    st32(tls, 0);                                                    // type 0: response
    st32(tls + 4, raw_words | (special ? 0x80000000u : 0u));
    if (special) {
        st32(tls + 8, (uint32_t)move_handles.size() << 5);
        for (size_t i = 0; i < move_handles.size(); ++i) st32(tls + 12 + 4 * i, move_handles[i]);
    }
    st32(tls + raw_off, 0x4F434653);                                 // "SFCO"
    st32(tls + raw_off + 4, 0);
    st32(tls + raw_off + 8, result);
    st32(tls + raw_off + 12, 0);
    for (size_t i = 0; i < payload.size() && raw_off + 16 + 4 * i + 4 <= 0x100; ++i) st32(tls + raw_off + 16 + 4 * i, payload[i]);
}

std::string name8(uint64_t lo) {
    std::string s;
    for (int i = 0; i < 8; ++i) { char ch = (char)((lo >> (8 * i)) & 0xFF); if (!ch) break; s += (ch >= 0x20 && ch < 0x7f) ? ch : '?'; }
    return s;
}

// Returns the kernel result for svcSendSyncRequest (0 = message delivered; the service result is in the reply).
uint32_t ipc_dispatch(const std::shared_ptr<Session>& se, uint64_t tls) {
    IpcRequest rq;
    if (!parse_request(tls, rq)) { ipc_log(se->service + ": malformed request header"); return R_INVALID_ADDR; }
    char hdr[96];
    if (rq.type == 2) { return KRES_OK; }   // Close
    const bool control = rq.type == 5 || rq.type == 7;
    const bool request = rq.type == 4 || rq.type == 6;
    if (!control && !request) {
        snprintf(hdr, sizeof hdr, " unsupported message type %u (legacy CMIF?)", rq.type);
        ipc_log(se->service + ":" + hdr);
        write_response(tls, R_HLE_UNIMPL, {}, {});
        return KRES_OK;
    }
    if (ld32(rq.raw) != 0x49434653) { ipc_log(se->service + ": bad SFCI magic (domain message?)"); write_response(tls, R_HLE_UNIMPL, {}, {}); return KRES_OK; }
    const uint32_t cmd = ld32(rq.raw + 8);
    const uint64_t payload = rq.raw + 16;

    if (control) {
        switch (cmd) {
            case 3: write_response(tls, KRES_OK, {0u}, {}); return KRES_OK;   // QueryPointerBufferSize -> 0
            case 2: case 4: {                                              // CloneCurrentObject(Ex)
                std::unique_lock<std::mutex> lk(K);
                uint32_t h = new_handle_locked(Obj{Kind::Session, nullptr, nullptr, std::make_shared<Session>(*se)});
                lk.unlock();
                write_response(tls, KRES_OK, {}, {h});
                return KRES_OK;
            }
            default:
                snprintf(hdr, sizeof hdr, ": control command %u not implemented (domains are unsupported)", cmd);
                ipc_log(se->service + hdr);
                write_response(tls, R_HLE_UNIMPL, {}, {});
                return KRES_OK;
        }
    }

    if (se->service == "fsp-srv") {
        if (cmd == 1) { ipc_log("fsp-srv: SetCurrentProcess"); write_response(tls, KRES_OK, {}, {}); return KRES_OK; }
        if (cmd == 200) {   // OpenDataStorageByCurrentProcess: the game's RomFS, served as a raw read-only storage
            auto fs = rt_romfs::current();
            if (!fs) { ipc_log("fsp-srv: OpenDataStorageByCurrentProcess -> no RomFS mounted"); write_response(tls, R_FS_NOT_FOUND, {}, {}); return KRES_OK; }
            if (!fs->is_image()) { ipc_log("fsp-srv: OpenDataStorageByCurrentProcess -> RomFS is a folder; the guest needs a romfs.bin image to parse"); write_response(tls, R_HLE_UNIMPL, {}, {}); return KRES_OK; }
            std::unique_lock<std::mutex> lk(K);
            auto st = std::make_shared<Session>(); st->service = "fs:IStorage";
            const uint32_t h = new_handle_locked(Obj{Kind::Session, nullptr, nullptr, st});
            lk.unlock();
            ipc_log("fsp-srv: OpenDataStorageByCurrentProcess -> RomFS storage");
            write_response(tls, KRES_OK, {}, {h});
            return KRES_OK;
        }
        snprintf(hdr, sizeof hdr, "fsp-srv: command %u not implemented", cmd);
        ipc_log(hdr);
        write_response(tls, R_HLE_UNIMPL, {}, {});
        return KRES_OK;
    }
    if (se->service == "fs:IStorage") {
        auto fs = rt_romfs::current();
        if (!fs || !fs->is_image()) { write_response(tls, R_FS_NOT_FOUND, {}, {}); return KRES_OK; }
        if (cmd == 4) { const uint64_t sz = fs->image_size(); write_response(tls, KRES_OK, {(uint32_t)sz, (uint32_t)(sz >> 32)}, {}); return KRES_OK; }   // GetSize
        if (cmd == 2) { write_response(tls, KRES_OK, {}, {}); return KRES_OK; }                                                                           // Flush
        if (cmd == 0) {   // Read(u64 offset, u64 length) -> B buffer
            uint64_t offset, length; memcpy(&offset, g_mem + payload, 8); memcpy(&length, g_mem + payload + 8, 8);
            if (rq.nb < 1) { ipc_log("RomFS storage: Read without an output buffer descriptor"); write_response(tls, R_HLE_UNIMPL, {}, {}); return KRES_OK; }
            const uint32_t w0 = ld32(rq.b_desc), w1 = ld32(rq.b_desc + 4), w2 = ld32(rq.b_desc + 8);
            const uint64_t baddr = w1 | ((uint64_t)((w2 >> 28) & 0xF) << 32) | ((uint64_t)((w2 >> 2) & 0x7) << 36);
            const uint64_t bsize = w0 | ((uint64_t)((w2 >> 24) & 0xF) << 32);
            if (!in_mem(baddr, bsize) || length > bsize) { ipc_log("RomFS storage: Read buffer outside guest memory or too small"); write_response(tls, R_INVALID_SIZE, {}, {}); return KRES_OK; }
            if (length > fs->image_size() || offset > fs->image_size() - length) { write_response(tls, R_FS_OUT_OF_RANGE, {}, {}); return KRES_OK; }
            if (length && fs->read_image(offset, g_mem + baddr, (size_t)length) < 0) { write_response(tls, R_FS_OUT_OF_RANGE, {}, {}); return KRES_OK; }
            ++rt_romfs::g_reads; rt_romfs::g_bytes += length;
            write_response(tls, KRES_OK, {}, {});
            return KRES_OK;
        }
        snprintf(hdr, sizeof hdr, "RomFS storage: command %u not implemented (read-only)", cmd);
        ipc_log(hdr);
        write_response(tls, R_HLE_UNIMPL, {}, {});
        return KRES_OK;
    }
    if (se->service == "sm:") {
        if (cmd == 0) { ipc_log("sm: Initialize"); write_response(tls, KRES_OK, {}, {}); return KRES_OK; }
        if (cmd == 1) {
            uint64_t nm; memcpy(&nm, g_mem + payload, 8);
            const std::string svc = name8(nm);
            if (svc == "fsp-srv") {
                std::unique_lock<std::mutex> lk(K);
                auto fsrv = std::make_shared<Session>(); fsrv->service = "fsp-srv";
                const uint32_t h = new_handle_locked(Obj{Kind::Session, nullptr, nullptr, fsrv});
                lk.unlock();
                ipc_log("sm: GetService('fsp-srv') -> filesystem service (RomFS storage only)");
                write_response(tls, KRES_OK, {}, {h});
                return KRES_OK;
            }
            // Everything else is not implemented yet: report exactly which service the game asked for.
            ipc_log("sm: GetService('" + svc + "') -> not registered (service not implemented)");
            write_response(tls, R_SM_NOT_REGISTERED, {}, {});
            return KRES_OK;
        }
        snprintf(hdr, sizeof hdr, "sm: command %u not implemented", cmd);
        ipc_log(hdr);
        write_response(tls, R_HLE_UNIMPL, {}, {});
        return KRES_OK;
    }
    snprintf(hdr, sizeof hdr, ": command %u not implemented", cmd);
    ipc_log(se->service + hdr);
    write_response(tls, R_HLE_UNIMPL, {}, {});
    return KRES_OK;
}

}  // namespace

// ================================================================================================
// SVC dispatcher
// ================================================================================================
void rt_svc(Ctx& c, unsigned imm) {
    {
        std::lock_guard<std::mutex> l(g_mu);
        g_svc_counts[imm]++; g_last_svc = imm;
    }
    uint64_t* x = c.x;
    auto ret = [&](uint32_t r) { x[0] = r; };
    {   // a process exit requested by another thread stops this one at its next kernel call
        std::lock_guard<std::mutex> l(K);
        cur_locked();
        if (g_exit) throw_exit_locked();
    }

    switch (imm) {
        case 0x01: {   // SetHeapSize(x1 size) -> w0 result, x1 base
            const uint64_t size = x[1];
            if ((size & 0x1FFFFF) || size > HEAP_MAX) { ret(R_INVALID_SIZE); return; }
            { std::lock_guard<std::mutex> l(g_mu); g_heap_size = size; }
            rt_region_add("heap", HEAP_BASE, size, RT_PERM_R | RT_PERM_W);
            ret(KRES_OK); x[1] = HEAP_BASE; return;
        }
        case 0x02: case 0x03: ret(KRES_OK); return;   // SetMemoryPermission / SetMemoryAttribute: accepted, flat memory ignores them
        case 0x06: {   // QueryMemory(x0 info*, x2 addr) -> w0 result, x1 page info
            const uint64_t addr = x[2], out = x[0];
            if (!in_mem(out, 0x28)) { ret(R_INVALID_ADDR); return; }
            uint64_t base = 0, size = 1ull << 32; uint32_t type = 0, perm = 0;
            {
                std::lock_guard<std::mutex> l(g_mu);
                uint64_t next = 1ull << 32, prev_end = 0; bool hit = false;
                for (auto& r : g_regions) {
                    if (addr >= r.start && addr < r.start + r.size) { base = r.start; size = r.size; perm = r.perm; type = 3; hit = true; break; }
                    if (r.start > addr && r.start < next) next = r.start;
                    if (r.start + r.size <= addr && r.start + r.size > prev_end) prev_end = r.start + r.size;
                }
                if (!hit) { base = prev_end; size = next - prev_end; }
            }
            rt_st<uint64_t>(out + 0, base); rt_st<uint64_t>(out + 8, size); rt_st<uint32_t>(out + 16, type);
            rt_st<uint32_t>(out + 20, 0); rt_st<uint32_t>(out + 24, perm); rt_st<uint32_t>(out + 28, 0);
            rt_st<uint32_t>(out + 32, 0); rt_st<uint32_t>(out + 36, 0);
            ret(KRES_OK); x[1] = 0; return;
        }
        case 0x07: {   // ExitProcess
            std::lock_guard<std::mutex> l(K);
            if (!g_exit) { g_exit = true; g_exit_code = x[0]; }
            KCV.notify_all();
            throw RtExit(g_exit_code);
        }
        case 0x08: {   // CreateThread(x1 entry, x2 arg, x3 stack_top, w4 prio, w5 core) -> w0 result, w1 handle
            const int64_t prio = (int32_t)x[4], core = (int32_t)x[5];
            if (prio < 0 || prio > 63) { ret(R_INVALID_PRIORITY); return; }
            bool core_ok; const uint32_t cc = clamp_core(core, core_ok);
            if (!core_ok) { ret(R_INVALID_PROCESSOR); return; }
            if (x[1] == 0 || x[3] == 0 || !in_mem(x[1], 4)) { ret(R_INVALID_ADDR); return; }
            std::lock_guard<std::mutex> l(K);
            if (g_threads_created.load() >= MAX_THREADS) { ret(R_OUT_OF_RESOURCE); return; }
            auto t = std::make_shared<Thread>();
            t->entry = x[1]; t->arg = x[2]; t->stack_top = x[3]; t->prio = (int)prio; t->core = (int)cc;
            t->id = g_next_tid++; t->tls = TLS_BASE + (g_tls_slot++) * TLS_STRIDE;
            t->handle = new_handle_locked(Obj{Kind::Thread, t, nullptr, nullptr});
            ++g_threads_created;
            ret(KRES_OK); x[1] = t->handle; return;
        }
        case 0x09: {   // StartThread(w0 handle)
            std::shared_ptr<Thread> t;
            { std::lock_guard<std::mutex> l(K); t = thread_by_handle_locked((uint32_t)x[0]); if (!t) { ret(R_INVALID_HANDLE); return; }
              if (t->started) { ret(R_INVALID_STATE); return; } t->started = true; ++g_threads_alive; }
            pthread_attr_t attr; pthread_attr_init(&attr);
            pthread_attr_setstacksize(&attr, CHILD_STACK_BYTES);
            pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
            pthread_t pt;
            auto* ts = new ThreadStart{t};
            if (pthread_create(&pt, &attr, guest_thread_main, ts) != 0) {
                delete ts;
                std::lock_guard<std::mutex> l(K); t->started = false; --g_threads_alive;
                ret(R_OUT_OF_RESOURCE); return;
            }
            pthread_attr_destroy(&attr);
            ++g_threads_started;
            ret(KRES_OK); return;
        }
        case 0x0A: {   // ExitThread
            std::lock_guard<std::mutex> l(K);
            Thread* me = cur_locked();
            me->finished = true;
            KCV.notify_all();
            if (me->is_main) { if (!g_exit) { g_exit = true; g_exit_code = 0; } throw RtExit(0); }
            throw GuestThreadExit{};
        }
        case 0x0B: {   // SleepThread(x0 ns): <= 0 are the yield variants
            const int64_t ns = (int64_t)x[0];
            if (ns <= 0) { std::this_thread::yield(); return; }
            std::unique_lock<std::mutex> lk(K);
            KCV.wait_for(lk, std::chrono::nanoseconds(ns > 60000000000ll ? 60000000000ll : ns), [] { return g_exit; });
            if (g_exit) throw_exit_locked();
            return;
        }
        case 0x0C: case 0x0D: case 0x0E: case 0x0F: {   // thread priority / core mask
            std::lock_guard<std::mutex> l(K);
            const uint32_t h = (uint32_t)(imm == 0x0C ? x[1] : imm == 0x0E ? x[2] : x[0]);
            auto t = thread_by_handle_locked(h);
            if (!t) { ret(R_INVALID_HANDLE); return; }
            if (imm == 0x0C) { ret(KRES_OK); x[1] = (uint64_t)t->prio; return; }
            if (imm == 0x0E) { ret(KRES_OK); x[1] = (uint64_t)t->core; x[2] = t->affinity; return; }
            if (imm == 0x0D) { if ((int32_t)x[1] < 0 || (int32_t)x[1] > 63) { ret(R_INVALID_PRIORITY); return; } t->prio = (int)(int32_t)x[1]; ret(KRES_OK); return; }
            bool ok; const uint32_t cc = clamp_core((int32_t)x[1], ok);
            if (!ok) { ret(R_INVALID_PROCESSOR); return; }
            t->core = (int)cc; t->affinity = x[2]; ret(KRES_OK); return;
        }
        case 0x10: x[0] = 0; return;   // GetCurrentProcessorNumber
        case 0x11: case 0x12: case 0x17: {   // SignalEvent / ClearEvent / ResetSignal (w0 handle)
            std::lock_guard<std::mutex> l(K);
            auto it = g_objs.find((uint32_t)x[0]);
            if (it == g_objs.end() || !it->second.ev) { ret(R_INVALID_HANDLE); return; }
            Event& e = *it->second.ev;
            if (imm == 0x11) {
                if (it->second.kind != Kind::WEvent) { ret(R_INVALID_HANDLE); return; }
                e.signaled = true; KCV.notify_all(); ret(KRES_OK); return;
            }
            if (imm == 0x17) { if (it->second.kind != Kind::REvent) { ret(R_INVALID_HANDLE); return; } if (!e.signaled) { ret(R_INVALID_STATE); return; } }
            e.signaled = false; ret(KRES_OK); return;
        }
        case 0x16: {   // CloseHandle
            std::lock_guard<std::mutex> l(K);
            const uint32_t h = (uint32_t)x[0];
            if (h == PSEUDO_CUR_THREAD || h == PSEUDO_CUR_PROCESS || !g_objs.erase(h)) { ret(R_INVALID_HANDLE); return; }
            if (g_handles_open.load() > 0) --g_handles_open;
            ret(KRES_OK); return;
        }
        case 0x18: {   // WaitSynchronization(x1 handles*, w2 count, x3 timeout) -> w0 result, w1 index
            const uint32_t count = (uint32_t)x[2]; const int64_t timeout = (int64_t)x[3];
            if (count > 0x40) { ret(R_OUT_OF_RESOURCE); return; }
            if (!in_mem(x[1], (uint64_t)count * 4)) { ret(R_INVALID_ADDR); return; }
            std::vector<uint32_t> hs(count);
            for (uint32_t i = 0; i < count; ++i) hs[i] = rt_ld<uint32_t>(x[1] + 4ull * i);
            std::unique_lock<std::mutex> lk(K);
            Thread* me = cur_locked();
            for (uint32_t h : hs) {
                auto it = g_objs.find(h);
                if (it == g_objs.end() || it->second.kind == Kind::WEvent || it->second.kind == Kind::Session) { ret(R_INVALID_HANDLE); x[1] = 0xFFFFFFFFu; return; }
            }
            int found = -1; bool cancelled = false;
            auto pred = [&] {
                if (me->cancelled) { cancelled = true; return true; }
                for (uint32_t i = 0; i < count; ++i) {
                    auto it = g_objs.find(hs[i]);
                    if (it == g_objs.end()) continue;
                    const Obj& o = it->second;
                    if ((o.kind == Kind::Thread && o.th->finished) || (o.kind == Kind::REvent && o.ev->signaled)) { found = (int)i; return true; }
                }
                return false;
            };
            if (timeout == 0) { if (g_exit) throw_exit_locked(); pred(); }
            else wait_locked(lk, timeout, pred);
            if (cancelled) { me->cancelled = false; ret(R_CANCELLED); x[1] = 0xFFFFFFFFu; return; }
            if (found < 0) { ret(R_TIMED_OUT); x[1] = 0xFFFFFFFFu; return; }
            ret(KRES_OK); x[1] = (uint64_t)found; return;
        }
        case 0x19: {   // CancelSynchronization(w0 thread)
            std::lock_guard<std::mutex> l(K);
            auto t = thread_by_handle_locked((uint32_t)x[0]);
            if (!t) { ret(R_INVALID_HANDLE); return; }
            t->cancelled = true; KCV.notify_all(); ret(KRES_OK); return;
        }
        case 0x1A: {   // ArbitrateLock(w0 owner tag, x1 mutex addr, w2 my tag)
            const uint64_t addr = x[1]; const uint32_t owner = (uint32_t)x[0], tag = (uint32_t)x[2];
            if (!word_ok(addr)) { ret(R_INVALID_ADDR); return; }
            std::unique_lock<std::mutex> lk(K);
            if (aload(addr) != (owner | MUTEX_HAS_LISTENERS)) { ret(KRES_OK); return; }   // owner changed already: caller retries
            MutexWaiter w{tag};
            g_mx[addr].push_back(&w);
            KCV.wait(lk, [&] { return w.granted || g_exit; });
            if (!w.granted) {
                auto& q = g_mx[addr];
                for (auto it = q.begin(); it != q.end(); ++it) if (*it == &w) { q.erase(it); break; }
                throw_exit_locked();
            }
            ret(KRES_OK); return;
        }
        case 0x1B: {   // ArbitrateUnlock(x0 mutex addr)
            if (!word_ok(x[0])) { ret(R_INVALID_ADDR); return; }
            std::lock_guard<std::mutex> l(K);
            release_mutex_locked(x[0]);
            ret(KRES_OK); return;
        }
        case 0x1C: {   // WaitProcessWideKeyAtomic(x0 mutex addr, x1 key, w2 tag, x3 timeout)
            const uint64_t maddr = x[0], key = x[1]; const uint32_t tag = (uint32_t)x[2]; const int64_t timeout = (int64_t)x[3];
            if (!word_ok(maddr) || !word_ok(key)) { ret(R_INVALID_ADDR); return; }
            std::unique_lock<std::mutex> lk(K);
            release_mutex_locked(maddr);            // atomically drop the mutex...
            CvWaiter cw{tag, maddr};
            g_cvq[key].push_back(&cw);              // ...and join the condition variable's queue
            const bool signaled = wait_locked_nothrow(lk, timeout, [&] { return cw.signaled; });
            if (!signaled) {
                auto& q = g_cvq[key];
                for (auto it = q.begin(); it != q.end(); ++it) if (*it == &cw) { q.erase(it); break; }
                if (g_exit) throw_exit_locked();
                ret(R_TIMED_OUT); return;           // timed out: the mutex is NOT held (guest relocks)
            }
            acquire_mutex_locked(lk, maddr, tag);   // signalled: return holding the mutex
            ret(KRES_OK); return;
        }
        case 0x1D: {   // SignalProcessWideKey(x0 key, w1 count): count <= 0 wakes everyone
            const int32_t count = (int32_t)x[1];
            std::lock_guard<std::mutex> l(K);
            auto it = g_cvq.find(x[0]);
            int n = 0;
            while (it != g_cvq.end() && !it->second.empty() && (count <= 0 || n < count)) { it->second.front()->signaled = true; it->second.pop_front(); ++n; }
            if (it != g_cvq.end() && it->second.empty()) g_cvq.erase(it);
            KCV.notify_all();
            return;
        }
        case 0x1E: x[0] = rt_cntvct(); return;   // GetSystemTick
        case 0x1F: {   // ConnectToNamedPort(x1 name*) -> w0 result, w1 session
            if (!in_mem(x[1], 12)) { ret(R_INVALID_ADDR); return; }
            std::string name;
            for (int i = 0; i < 12; ++i) { char ch = (char)g_mem[x[1] + i]; if (!ch) break; name += (ch >= 0x20 && ch < 0x7f) ? ch : '?'; }
            if (name != "sm:") { ipc_log("ConnectToNamedPort('" + name + "') -> not found (port not implemented)"); ret(R_NOT_FOUND); x[1] = 0; return; }
            std::lock_guard<std::mutex> l(K);
            auto se = std::make_shared<Session>(); se->service = "sm:";
            const uint32_t h = new_handle_locked(Obj{Kind::Session, nullptr, nullptr, se});
            ret(KRES_OK); x[1] = h; return;
        }
        case 0x21: {   // SendSyncRequest(w0 session)
            std::shared_ptr<Session> se; uint64_t tls;
            { std::lock_guard<std::mutex> l(K); auto it = g_objs.find((uint32_t)x[0]);
              if (it == g_objs.end() || it->second.kind != Kind::Session) { ret(R_INVALID_HANDLE); return; }
              se = it->second.se; tls = cur_locked()->tls; }
            ret(ipc_dispatch(se, tls)); return;
        }
        case 0x24: { ret(KRES_OK); x[1] = 0x80; return; }   // GetProcessId
        case 0x25: {   // GetThreadId(w1 handle) -> w0 result, x1 id
            std::lock_guard<std::mutex> l(K);
            auto t = thread_by_handle_locked((uint32_t)x[1]);
            if (!t) { ret(R_INVALID_HANDLE); return; }
            ret(KRES_OK); x[1] = t->id; return;
        }
        case 0x26: rt_fail("[svc] Break: reason=0x%llx info=0x%llx size=0x%llx (guest abort)", (unsigned long long)x[0], (unsigned long long)x[1], (unsigned long long)x[2]);
        case 0x27: {   // OutputDebugString(x0 ptr, x1 len)
            const uint64_t p = x[0], n = x[1];
            if (n < 4096 && in_mem(p, n)) {
                std::string s((const char*)(g_mem + p), (size_t)n);
                log_line("[guest] " + s);
                std::lock_guard<std::mutex> l(g_mu);
                g_debug_tail += s; if (g_debug_tail.size() > 2048) g_debug_tail.erase(0, g_debug_tail.size() - 2048);
            }
            ret(KRES_OK); return;
        }
        case 0x29: {   // GetInfo(x1 type, x2 handle, x3 subtype) -> w0 result, x1 value
            uint64_t v = 0; uint32_t r = KRES_OK;
            switch (x[1]) {
                case 0: v = 0xF; break;                          case 1: v = 0xFFFFFFFFFFFFFFFFull; break;
                case 2: v = 0x08000000; break;                   case 3: v = 0x08000000; break;
                case 4: v = HEAP_BASE; break;                    case 5: v = HEAP_MAX; break;
                case 6: v = 0x100000000ull; break;               case 7: case 22: { std::lock_guard<std::mutex> l(g_mu); v = g_heap_size; } break;
                case 8: v = 0; break;                            case 12: v = 0x08000000; break;
                case 13: v = 0x38000000; break;                  case 14: v = 0x2F800000; break;
                case 15: v = 0x00800000; break;                  case 16: case 17: case 18: case 20: v = 0; break;
                case 21: v = 0x100000000ull; break;              case 23: v = 1; break;
                default: r = R_INVALID_ENUM; break;
            }
            ret(r); x[1] = v; return;
        }
        case 0x34: {   // WaitForAddress(x0 addr, w1 type, w2 value, x3 timeout)
            const uint64_t addr = x[0]; const uint32_t type = (uint32_t)x[1]; const int32_t value = (int32_t)x[2]; const int64_t timeout = (int64_t)x[3];
            if (!word_ok(addr)) { ret(R_INVALID_ADDR); return; }
            if (type > 2) { ret(R_INVALID_ENUM); return; }
            std::unique_lock<std::mutex> lk(K);
            int32_t cur = (int32_t)aload(addr);
            bool cond;
            if (type == 2) cond = cur == value;
            else {
                cond = cur < value;
                if (type == 1 && cond) { uint32_t e = (uint32_t)cur; while (!acas(addr, e, (uint32_t)((int32_t)e - 1))) { if ((int32_t)e >= value) { cond = false; break; } } }
            }
            if (!cond) { ret(R_INVALID_STATE); return; }
            if (timeout == 0) { ret(R_TIMED_OUT); return; }
            AddrWaiter w;
            g_addrq[addr].push_back(&w);
            const bool woke = wait_locked_nothrow(lk, timeout, [&] { return w.woken; });
            if (!woke) {
                auto& q = g_addrq[addr];
                for (auto it = q.begin(); it != q.end(); ++it) if (*it == &w) { q.erase(it); break; }
                if (g_exit) throw_exit_locked();
                ret(R_TIMED_OUT); return;
            }
            ret(KRES_OK); return;
        }
        case 0x35: {   // SignalToAddress(x0 addr, w1 type, w2 value, w3 count)
            const uint64_t addr = x[0]; const uint32_t type = (uint32_t)x[1]; const int32_t value = (int32_t)x[2]; const int32_t count = (int32_t)x[3];
            if (!word_ok(addr)) { ret(R_INVALID_ADDR); return; }
            if (type == 2) rt_fail("[svc] SignalToAddress type 2 (modify by waiter count) not implemented");
            if (type > 2) { ret(R_INVALID_ENUM); return; }
            std::lock_guard<std::mutex> l(K);
            if (type == 1) { uint32_t e = (uint32_t)value; if (!acas(addr, e, (uint32_t)(value + 1))) { ret(R_INVALID_STATE); return; } }
            auto it = g_addrq.find(addr); int n = 0;
            while (it != g_addrq.end() && !it->second.empty() && (count <= 0 || n < count)) { it->second.front()->woken = true; it->second.pop_front(); ++n; }
            if (it != g_addrq.end() && it->second.empty()) g_addrq.erase(it);
            KCV.notify_all(); ret(KRES_OK); return;
        }
        case 0x45: {   // CreateEvent() -> w0 result, w1 writable handle, w2 readable handle
            std::lock_guard<std::mutex> l(K);
            auto ev = std::make_shared<Event>();
            const uint32_t wh = new_handle_locked(Obj{Kind::WEvent, nullptr, ev, nullptr});
            const uint32_t rh = new_handle_locked(Obj{Kind::REvent, nullptr, ev, nullptr});
            ret(KRES_OK); x[1] = wh; x[2] = rh; return;
        }
        default:
            rt_fail("[svc] 0x%x %s not implemented (x0=0x%llx x1=0x%llx x2=0x%llx x3=0x%llx)", imm, svc_name(imm),
                    (unsigned long long)x[0], (unsigned long long)x[1], (unsigned long long)x[2], (unsigned long long)x[3]);
    }
}
