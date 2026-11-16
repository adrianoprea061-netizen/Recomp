// Read-only RomFS access tests. Build: g++ -std=c++17 -pthread -I../runtime romfs_test.cpp ../runtime/rt.cpp
#include "botw_rt.h"
#include "romfs_fixture.h"
#include "detect.h"
#include <sys/stat.h>
#include <atomic>
#include <chrono>
#include <thread>

static int fails = 0;
static void check(const char* n, bool ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); if (!ok) ++fails; }

static std::vector<RomFile> sample() {
    return {
        {"Pack/Dungeon000.pack", pattern(5000, 1)}, {"Pack/Dungeon001.pack", pattern(70000, 2)}, {"Pack/Sub/deep/file.bin", pattern(33, 3)},
        {"Sound/\xC3\x9C" "nicode.bwav", pattern(100, 4)}, {"empty.txt", {}}, {"root.txt", pattern(16, 5)},
    };
}
static const std::vector<RomFile> S = sample();
static const std::vector<uint8_t>& data_of(const char* p) { for (auto& f : S) if (f.path == p) return f.data; static std::vector<uint8_t> none; return none; }

static bool mount_plan(const RomPlan& p, std::string* err_out = nullptr) {
    std::string path, err;
    int fd = plan_to_fd(p, path);
    unlink(path.c_str());
    bool ok = rt_romfs_mount_image(fd, err);
    if (err_out) *err_out = err;
    return ok;
}
static std::string mount_err(RomPlan p, void (*corrupt)(RomPlan&)) {
    corrupt(p);
    std::string err;
    return mount_plan(p, &err) ? std::string() : (err.empty() ? "?" : err);
}

int main() {
    rt_mem_init();

    // ---- image backend -------------------------------------------------------------------------------
    {
        RomPlan plan = build_romfs(S);
        check("mount a Switch-layout RomFS image", mount_plan(plan) && rt_romfs_mounted());
        check("file count", rt_romfs_file_count() == S.size());
        uint64_t sz = 0; bool dir = true;
        check("stat file", rt_romfs_stat("Pack/Dungeon001.pack", &sz, &dir) && sz == 70000 && !dir);
        check("stat directory", rt_romfs_stat("Pack/Sub", &sz, &dir) && dir);
        check("stat with leading slash and dots", rt_romfs_stat("/Pack//./Sub/deep/file.bin", &sz, &dir) && sz == 33);
        check("stat empty file", rt_romfs_stat("empty.txt", &sz, &dir) && sz == 0 && !dir);
        check("missing path", !rt_romfs_stat("Pack/nope.pack", nullptr, nullptr));
        check("lookups are case-sensitive", !rt_romfs_stat("pack/Dungeon000.pack", nullptr, nullptr));
        check("'..' is rejected", !rt_romfs_stat("Pack/../root.txt", nullptr, nullptr) && rt_romfs_read("../x", 0, &sz, 8) == -1);
        check("UTF-8 names work", rt_romfs_stat("Sound/\xC3\x9C" "nicode.bwav", &sz, nullptr) && sz == 100);

        std::vector<uint8_t> buf(70000);
        check("read a whole file", rt_romfs_read("Pack/Dungeon001.pack", 0, buf.data(), buf.size()) == 70000 && memcmp(buf.data(), data_of("Pack/Dungeon001.pack").data(), 70000) == 0);
        check("read in the middle", rt_romfs_read("Pack/Dungeon001.pack", 12345, buf.data(), 1000) == 1000 && memcmp(buf.data(), data_of("Pack/Dungeon001.pack").data() + 12345, 1000) == 0);
        check("read is clamped at EOF", rt_romfs_read("Pack/Dungeon000.pack", 4990, buf.data(), 1000) == 10 && memcmp(buf.data(), data_of("Pack/Dungeon000.pack").data() + 4990, 10) == 0);
        check("read at/after EOF returns 0", rt_romfs_read("Pack/Dungeon000.pack", 5000, buf.data(), 10) == 0 && rt_romfs_read("Pack/Dungeon000.pack", 99999, buf.data(), 10) == 0);
        check("read of a directory or missing file fails", rt_romfs_read("Pack", 0, buf.data(), 10) == -1 && rt_romfs_read("zzz", 0, buf.data(), 10) == -1);
        check("every file reads back correctly", [&] {
            for (auto& f : S) { std::vector<uint8_t> b(f.data.size() + 1); int64_t n = rt_romfs_read(f.path.c_str(), 0, b.data(), b.size());
                if (n != (int64_t)f.data.size() || (!f.data.empty() && memcmp(b.data(), f.data.data(), f.data.size()) != 0)) return false; }
            return true; }());
        const std::string root = rt_romfs_list("");
        check("list root", root.find("Pack/\n") != std::string::npos && root.find("Sound/\n") != std::string::npos && root.find("root.txt\n") != std::string::npos && root.find("empty.txt\n") != std::string::npos);
        const std::string pk = rt_romfs_list("/Pack");
        check("list a subdirectory", pk.find("Dungeon000.pack\n") != std::string::npos && pk.find("Dungeon001.pack\n") != std::string::npos && pk.find("Sub/\n") != std::string::npos);
        check("list of a missing directory is empty", rt_romfs_list("nope").empty());
        check("diagnostics report the mount", rt_romfs_diag_json().find("\"mounted\":true,\"kind\":\"image\"") != std::string::npos && rt_romfs_diag_json().find("\"misses\":[\"") != std::string::npos);

        // guest memory path
        check("read straight into guest memory", rt_romfs_read_guest("root.txt", 0, 0x4000, 16) == 16 && memcmp(g_mem + 0x4000, data_of("root.txt").data(), 16) == 0);
        check("guest destination range is validated", rt_romfs_read_guest("root.txt", 0, 0xFFFFFFF8ull, 16) == -1 && rt_romfs_read_guest("root.txt", 0, 1ull << 33, 4) == -1);
        rt_romfs_unmount();
        check("unmount", !rt_romfs_mounted() && rt_romfs_read("root.txt", 0, buf.data(), 4) == -1);
    }

    // ---- plain-header recognition (launcher detect.cpp) -----------------------------------------------
    {
        RomPlan plan = build_romfs(S);
        std::string path; int fd = plan_to_fd(plan, path);
        recomp::Probe pr = recomp::probeFile(fd, "romfs.bin"); close(fd);
        check("detect recognises a RomFS image", pr.kind == "romfs");
        std::vector<uint8_t> noise = pattern(4096, 99);
        char tmpl[] = "/tmp/romfs_noise_XXXXXX"; int nfd = mkstemp(tmpl); (void)!write(nfd, noise.data(), noise.size()); lseek(nfd, 0, SEEK_SET);
        check("detect does not mistake random data for RomFS", recomp::probeFile(nfd, "romfs.bin").kind == "other");
        close(nfd); unlink(tmpl); unlink(path.c_str());
        RomPlan bad = build_romfs(S); w32(bad.head, 0x58 + 20, 5);          // root directory with a non-empty name
        std::string p2; int bfd = plan_to_fd(bad, p2);
        check("detect rejects a RomFS whose root entry is wrong", recomp::probeFile(bfd, "romfs.bin").kind == "other");
        close(bfd); unlink(p2.c_str());
    }

    // ---- >4 GiB sparse image: 64-bit offsets ---------------------------------------------------------
    {
        RomPlan plan = build_romfs(S, 0x140000000ull);       // file data starts at 5 GiB
        check("image with data beyond 4 GiB mounts", mount_plan(plan));
        std::vector<uint8_t> b(100);
        check("read past the 4 GiB mark", rt_romfs_read("Sound/\xC3\x9C" "nicode.bwav", 0, b.data(), 100) == 100 && memcmp(b.data(), data_of("Sound/\xC3\x9C" "nicode.bwav").data(), 100) == 0);
        rt_romfs_unmount();
    }

    // ---- malformed images are rejected (never crash) -------------------------------------------------
    {
        RomPlan good = build_romfs(S);
        check("bad header size", !mount_err(good, [](RomPlan& p) { w64(p.head, 0, 0x28); }).empty());
        check("section outside the image", !mount_err(good, [](RomPlan& p) { w64(p.head, 24, 1ull << 40); }).empty());
        check("absurd metadata table size", !mount_err(good, [](RomPlan& p) { w64(p.head, 32, 1ull << 33); }).empty());
        check("directory cycle (child points at root)", !mount_err(good, [](RomPlan& p) { w32(p.head, 0x58 + 8, 0); }).empty());
        check("file name length overflows the table", !mount_err(good, [](RomPlan& p) { uint64_t fm = 0; for (int i = 0; i < 8; ++i) fm |= (uint64_t)p.head[56 + i] << (8 * i); w32(p.head, fm + 28, 0x7FFFFFFF); }).empty());
        check("file data beyond the image", !mount_err(good, [](RomPlan& p) { uint64_t fm = 0; for (int i = 0; i < 8; ++i) fm |= (uint64_t)p.head[56 + i] << (8 * i); w64(p.head, fm + 8, 1ull << 50); }).empty());
        check("file with a bad parent link", !mount_err(good, [](RomPlan& p) { uint64_t fm = 0; for (int i = 0; i < 8; ++i) fm |= (uint64_t)p.head[56 + i] << (8 * i); w32(p.head, fm, 0x7777); }).empty());
        check("file name containing '/'", !mount_err(good, [](RomPlan& p) { uint64_t fm = 0; for (int i = 0; i < 8; ++i) fm |= (uint64_t)p.head[56 + i] << (8 * i); p.head[fm + 32] = '/'; }).empty());
        check("duplicate path", [&] { RomPlan d = build_romfs({{"a.bin", {1}}, {"a.bin", {2}}}); std::string e; return !mount_plan(d, &e) && e.find("duplicate") != std::string::npos; }());
        check("truncated image", [&] { RomPlan t = good; t.total = t.head.size() - 5; t.blobs.clear(); t.head.resize(t.head.size() - 5); std::string e; return !mount_plan(t, &e); }());
        check("tiny file", [&] { int fd = open("/dev/null", O_RDONLY); std::string e; return !rt_romfs_mount_image(fd, e); }());
        check("a failed mount leaves nothing mounted", !rt_romfs_mounted());
    }

    // ---- directory backend ---------------------------------------------------------------------------
    {
        char tmpl[] = "/tmp/romfs_dir_XXXXXX";
        std::string root = mkdtemp(tmpl);
        auto put = [&](const std::string& rel, const std::vector<uint8_t>& d) {
            std::string full = root + "/" + rel;
            for (size_t i = root.size() + 1; i < full.size(); ++i) if (full[i] == '/') mkdir(full.substr(0, i).c_str(), 0755);
            FILE* f = fopen(full.c_str(), "wb"); if (!d.empty()) fwrite(d.data(), 1, d.size(), f); fclose(f);
        };
        for (auto& f : S) put(f.path, f.data);
        symlink("/etc/passwd", (root + "/evil_link").c_str());
        std::string err;
        check("mount an extracted folder", rt_romfs_mount_dir(root.c_str(), err) && rt_romfs_mounted());
        std::vector<uint8_t> b(70000);
        check("folder: same lookups and reads", rt_romfs_read("Pack/Dungeon001.pack", 100, b.data(), 500) == 500 && memcmp(b.data(), data_of("Pack/Dungeon001.pack").data() + 100, 500) == 0);
        check("folder: symlinks are not followed", !rt_romfs_stat("evil_link", nullptr, nullptr) && rt_romfs_file_count() == S.size());
        check("folder: list works", rt_romfs_list("Pack").find("Sub/\n") != std::string::npos);
        check("folder: '..' rejected", rt_romfs_read("Pack/../../etc/passwd", 0, b.data(), 10) == -1);
        rt_romfs_unmount();
        std::string cmd = "rm -rf " + root; if (system(cmd.c_str()) != 0) {}
    }

    // ---- concurrency: readers keep working while the mount is replaced ---------------------------------
    {
        RomPlan a = build_romfs(S);
        check("mount for the concurrency test", mount_plan(a));
        std::atomic<bool> stop{false};
        std::atomic<int> bad{0}, reads{0};
        std::vector<std::thread> ts;
        for (int t = 0; t < 6; ++t) ts.emplace_back([&, t] {
            unsigned x = 1234 + t;
            while (!stop) {
                x = x * 1103515245u + 12345u;
                const RomFile& f = S[(x >> 8) % S.size()];
                if (f.data.empty()) continue;
                const uint64_t off = (x >> 4) % f.data.size();
                const size_t len = 1 + (x >> 12) % 700;
                std::vector<uint8_t> b(len);
                int64_t n = rt_romfs_read(f.path.c_str(), off, b.data(), len);
                const int64_t want = (int64_t)std::min<uint64_t>(len, f.data.size() - off);
                if (n != want || memcmp(b.data(), f.data.data() + off, (size_t)want) != 0) ++bad;
                ++reads;
            }
        });
        for (int i = 0; i < 60; ++i) { RomPlan b = build_romfs(S); mount_plan(b); std::this_thread::sleep_for(std::chrono::milliseconds(3)); }
        stop = true;
        for (auto& t : ts) t.join();
        check("concurrent reads stay correct across remounts", bad == 0 && reads > 1000);
        rt_romfs_unmount();
    }

    printf(fails ? "\n%d FAILURES\n" : "\nall romfs tests passed\n", fails);
    return fails != 0;
}
