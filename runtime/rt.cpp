#include "botw_rt.h"
#include <unordered_map>
#include <chrono>
#include <cstdarg>
#include <stdexcept>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <memory>
#include <unordered_set>
#include <algorithm>
#include <limits>
#include <pthread.h>
#include <sstream>
#include <sys/mman.h>
#ifdef __ANDROID__
#include <android/log.h>
#endif

uint8_t* g_mem = nullptr;
static std::unordered_map<uint64_t, rt_fn> g_fn;
static const uint64_t HLE_BASE = 0x7f000000ull;   // import stubs live here
static std::atomic<uint64_t> g_svc_count{0};
static std::atomic<unsigned> g_last_svc{0};
static std::string g_last_error;
static std::mutex g_diag_mutex;

namespace {
// Minimal, explicitly scoped Horizon HLE objects. Handles are process-local and
// are not kernel handles; unsupported kernel semantics still fail closed.
struct GuestThreadExit final : public std::exception {
    const char* what() const noexcept override { return "guest thread exited"; }
};
struct ThreadObject {
    uint32_t handle = 0;
    uint64_t entry = 0;
    uint64_t arg = 0;
    uint64_t stack_top = 0;
    std::thread worker;
    std::atomic<bool> started{false};
    std::atomic<bool> finished{false};
    std::atomic<bool> signaled{false};
};
struct EventObject { std::mutex mutex; std::condition_variable cv; bool signaled=false; };
struct MutexObject { std::mutex mutex; std::condition_variable cv; bool locked=false; std::thread::id owner; };
std::mutex g_object_mutex;
std::unordered_map<uint32_t, std::shared_ptr<ThreadObject>> g_threads;
std::unordered_map<uint32_t, std::shared_ptr<EventObject>> g_events;
std::unordered_map<uint64_t, std::shared_ptr<MutexObject>> g_guest_mutexes;
std::atomic<uint32_t> g_next_handle{1};
std::atomic<uint64_t> g_thread_count{0}, g_thread_started{0}, g_mutex_calls{0}, g_wait_calls{0};

std::shared_ptr<ThreadObject> find_thread(uint32_t h) {
    std::lock_guard<std::mutex> lock(g_object_mutex);
    auto it=g_threads.find(h); return it==g_threads.end()?nullptr:it->second;
}
std::shared_ptr<EventObject> find_event(uint32_t h) {
    std::lock_guard<std::mutex> lock(g_object_mutex);
    auto it=g_events.find(h); return it==g_events.end()?nullptr:it->second;
}
void set_result(Ctx& c, uint32_t result) { c.x[0]=result; }
void guest_thread_main(std::shared_ptr<ThreadObject> t) {
    Ctx child;
    child.x[0]=t->arg;
    child.sp=t->stack_top;
    // Give each guest thread a distinct TLS page within the reserved TLS range.
    child.tpidr_el0=0x31000000ull + (uint64_t)t->handle*0x1000ull;
    try { rt_call(child,t->entry); }
    catch (const GuestThreadExit&) { /* expected guest-thread termination */ }
    catch (const std::exception& e) {
        std::lock_guard<std::mutex> lock(g_diag_mutex);
        g_last_error = std::string("[thread ") + std::to_string(t->handle) + "] " + e.what();
    }
    catch (...) {
        std::lock_guard<std::mutex> lock(g_diag_mutex);
        g_last_error = std::string("[thread ") + std::to_string(t->handle) + "] unknown exception";
    }
    t->finished=true; t->signaled=true;
}
}


void rt_fail(const char* fmt, ...) {
    char buf[512];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    { std::lock_guard<std::mutex> lock(g_diag_mutex); g_last_error = buf; }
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
    ++g_svc_count; g_last_svc = imm;
    // Horizon SVC subset. Return values follow the guest ABI's x0 register.
    // This is a compatibility layer, not a complete Horizon kernel.
    switch (imm) {
      case 0x0A: // ExitThread
        throw GuestThreadExit{};
      case 0x0B: { // SleepThread: x0 is nanoseconds; -1 means yield
        int64_t ns=(int64_t)c.x[0];
        if(ns==-1) std::this_thread::yield();
        else if(ns>0) std::this_thread::sleep_for(std::chrono::nanoseconds(ns));
        set_result(c,0); return;
      }
      case 0x08: { // CreateThread(out_handle, entry, arg, stack_top, priority, core)
        uint64_t out=c.x[0], entry=c.x[1], arg=c.x[2], stack=c.x[3];
        if(out+sizeof(uint32_t)>(1ull<<32) || entry==0 || stack==0) { set_result(c,0xE401); return; }
        auto t=std::make_shared<ThreadObject>();
        t->handle=g_next_handle.fetch_add(1); t->entry=entry; t->arg=arg; t->stack_top=stack;
        { std::lock_guard<std::mutex> lock(g_object_mutex); g_threads[t->handle]=t; }
        rt_st<uint32_t>(out,t->handle); ++g_thread_count; set_result(c,0); return;
      }
      case 0x09: { // StartThread(handle)
        auto t=find_thread((uint32_t)c.x[0]);
        if(!t) { set_result(c,0xE401); return; }
        bool expected=false;
        if(!t->started.compare_exchange_strong(expected,true)) { set_result(c,0xE401); return; }
        try { t->worker=std::thread(guest_thread_main,t); ++g_thread_started; set_result(c,0); }
        catch(...) { t->started=false; set_result(c,0xE401); }
        return;
      }
      case 0x16: { // CloseHandle
        uint32_t h=(uint32_t)c.x[0];
        std::shared_ptr<ThreadObject> t;
        { std::lock_guard<std::mutex> lock(g_object_mutex); auto it=g_threads.find(h); if(it!=g_threads.end()){t=it->second;g_threads.erase(it);} else {g_events.erase(h);} }
        if(t && t->worker.joinable()) { if(t->finished.load()) t->worker.join(); else t->worker.detach(); }
        set_result(c,0); return;
      }
      case 0x45: { // CreateEvent(out_handle, initially_signaled)
        uint64_t out=c.x[0];
        if(out+sizeof(uint32_t)>(1ull<<32)) { set_result(c,0xE401); return; }
        auto e=std::make_shared<EventObject>(); e->signaled=(c.x[1]!=0);
        uint32_t h=g_next_handle.fetch_add(1);
        { std::lock_guard<std::mutex> lock(g_object_mutex); g_events[h]=e; }
        rt_st<uint32_t>(out,h); set_result(c,0); return;
      }
      case 0x11: case 0x12: case 0x17: { // SignalEvent / ClearEvent / ResetSignal
        auto e=find_event((uint32_t)c.x[0]);
        if(!e) { set_result(c,0xE401); return; }
        { std::lock_guard<std::mutex> lock(e->mutex); e->signaled=(imm==0x11); }
        if(imm==0x11) e->cv.notify_all(); set_result(c,0); return;
      }
      case 0x18: { // WaitSynchronization(out_index, handles, count, timeout_ns)
        ++g_wait_calls;
        uint64_t out=c.x[0], array=c.x[1]; uint32_t count=(uint32_t)c.x[2]; int64_t timeout=(int64_t)c.x[3];
        if(count==0 || count>64 || array+(uint64_t)count*4>(1ull<<32) || out+4>(1ull<<32)) { set_result(c,0xE401); return; }
        auto ready=[&](uint32_t h)->bool { auto t=find_thread(h); if(t) return t->finished.load(); auto e=find_event(h); if(e){std::lock_guard<std::mutex> l(e->mutex);return e->signaled;} return false; };
        auto start=std::chrono::steady_clock::now();
        for(;;){ for(uint32_t i=0;i<count;i++){uint32_t h=rt_ld<uint32_t>(array+(uint64_t)i*4); if(ready(h)){rt_st<uint32_t>(out,i);set_result(c,0);return;}} if(timeout==0){set_result(c,0xEA01);return;} if(timeout>0 && std::chrono::steady_clock::now()-start>=std::chrono::nanoseconds(timeout)){set_result(c,0xEA01);return;} std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
      }
      case 0x1A: { // ArbitrateLock: host mutex keyed by guest mutex address
        ++g_mutex_calls; uint64_t addr=c.x[1];
        if(addr+4>(1ull<<32)) { set_result(c,0xE401); return; }
        std::shared_ptr<MutexObject> m;
        { std::lock_guard<std::mutex> lock(g_object_mutex); auto &slot=g_guest_mutexes[addr]; if(!slot) slot=std::make_shared<MutexObject>(); m=slot; }
        { std::unique_lock<std::mutex> lock(m->mutex);
          m->cv.wait(lock,[&]{return !m->locked;});
          m->locked=true; m->owner=std::this_thread::get_id(); }
        set_result(c,0); return;
      }
      case 0x1B: { // ArbitrateUnlock
        ++g_mutex_calls; uint64_t addr=c.x[0]; std::shared_ptr<MutexObject> m;
        { std::lock_guard<std::mutex> lock(g_object_mutex); auto it=g_guest_mutexes.find(addr); if(it!=g_guest_mutexes.end())m=it->second; }
        if(!m) { set_result(c,0xE401); return; }
        { std::lock_guard<std::mutex> lock(m->mutex);
          if(!m->locked || m->owner!=std::this_thread::get_id()) { set_result(c,0xE401); return; }
          m->locked=false; m->owner=std::thread::id{}; }
        m->cv.notify_one(); set_result(c,0); return;
      }
      case 0x1E: // GetSystemTick
        c.x[0]=rt_cntvct(); return;
      default:
        rt_fail("[svc] unsupported Horizon call 0x%x (x0=%llx, x1=%llx, x2=%llx, x3=%llx)",
                imm,(unsigned long long)c.x[0],(unsigned long long)c.x[1],(unsigned long long)c.x[2],(unsigned long long)c.x[3]);
    }
}
std::string rt_diagnostics() {
    std::ostringstream o;
    o << "Registered functions: " << rt_function_count() << "\n";
    o << "Guest memory: " << (g_mem ? "reserved 4 GiB virtual range" : "not initialized") << "\n";
    o << "Guest map (virtual offsets):\n"
      << "  0x00000000-0x07FFFFFF  reserved / loader\n"
      << "  0x08000000-0x2FFFFFFF  image and guest data (entry base 0x08000000)\n"
      << "  0x30000000-0x30FFFFFF  guest stack region (initial SP 0x30000000)\n"
      << "  0x31000000-0x31FFFFFF  TLS / thread-local region (initial TPIDR_EL0 0x31000000)\n"
      << "  0x32000000-0x7EFFFFFF  unassigned guest range\n"
      << "  0x7F000000-0x7F0FFFFF  import-stub address range\n";
    o << "HLE threads created/started: " << g_thread_count.load() << "/" << g_thread_started.load() << "\n";
    o << "HLE mutex operations: " << g_mutex_calls.load() << "\n";
    o << "HLE synchronization waits: " << g_wait_calls.load() << "\n";
    o << "SVC calls observed: " << g_svc_count.load() << "\n";
    o << "Last SVC: 0x" << std::hex << g_last_svc.load() << std::dec << "\n";
    { std::lock_guard<std::mutex> lock(g_diag_mutex); o << "Last runtime error: " << (g_last_error.empty() ? "none" : g_last_error) << "\n"; }
    return o.str();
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
