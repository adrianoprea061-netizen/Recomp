// Synthetic RomFS image builder (Switch layout: 0x50-byte header, UTF-8 names) used only by tests.
#pragma once
#include <fcntl.h>
#include <unistd.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

struct RomFile { std::string path; std::vector<uint8_t> data; };
struct RomPlan {
    std::vector<uint8_t> head;                                      // header + hash tables + metadata tables (up to data_start)
    uint64_t data_start = 0, total = 0;
    std::vector<std::pair<uint64_t, std::vector<uint8_t>>> blobs;   // absolute offset -> payload (copies, so plans outlive their inputs)
};

inline std::vector<uint8_t> pattern(size_t n, unsigned seed) {
    std::vector<uint8_t> v(n);
    uint32_t x = seed * 2654435761u + 12345;
    for (size_t i = 0; i < n; ++i) { x = x * 1664525u + 1013904223u; v[i] = (uint8_t)(x >> 24); }
    return v;
}
inline void w32(std::vector<uint8_t>& v, size_t p, uint32_t x) { for (int i = 0; i < 4; ++i) v[p + i] = (x >> (8 * i)) & 0xFF; }
inline void w64(std::vector<uint8_t>& v, size_t p, uint64_t x) { for (int i = 0; i < 8; ++i) v[p + i] = (x >> (8 * i)) & 0xFF; }

inline RomPlan build_romfs(const std::vector<RomFile>& files, uint64_t min_data_start = 0) {
    struct D { std::string name; std::vector<int> subs, fl; uint32_t off = 0, parent_off = 0; };
    struct F { std::string name; int parent; const std::vector<uint8_t>* data; uint32_t off = 0; uint64_t doff = 0; };
    std::vector<D> ds(1);
    std::vector<F> fs;
    for (const auto& f : files) {
        std::vector<std::string> parts; size_t pos = 0;
        for (;;) { size_t e = f.path.find('/', pos); parts.push_back(f.path.substr(pos, e == std::string::npos ? std::string::npos : e - pos)); if (e == std::string::npos) break; pos = e + 1; }
        int cur = 0;
        for (size_t i = 0; i + 1 < parts.size(); ++i) {
            int found = -1;
            for (int s : ds[cur].subs) if (ds[s].name == parts[i]) found = s;
            if (found < 0) { ds.push_back(D()); ds.back().name = parts[i]; found = (int)ds.size() - 1; ds[cur].subs.push_back(found); }
            cur = found;
        }
        fs.push_back({parts.back(), cur, &f.data});
        ds[cur].fl.push_back((int)fs.size() - 1);
    }
    auto al = [](uint64_t x, uint64_t a) { return (x + a - 1) & ~(a - 1); };
    uint32_t o = 0;
    for (auto& d : ds) { d.off = o; o += 24 + (uint32_t)al(d.name.size(), 4); }
    const uint32_t dm_size = o;
    o = 0;
    for (auto& f : fs) { f.off = o; o += 32 + (uint32_t)al(f.name.size(), 4); }
    const uint32_t fm_size = o;
    uint64_t d = 0;
    for (auto& f : fs) { d = al(d, 16); f.doff = d; d += f.data->size(); }
    for (size_t i = 0; i < ds.size(); ++i) for (int s : ds[i].subs) ds[s].parent_off = ds[i].off;

    const uint64_t dh_off = 0x50, dm_off = 0x58, fh_off = al(dm_off + dm_size, 8), fm_off = al(fh_off + 8, 8), tables_end = fm_off + fm_size;
    RomPlan p;
    p.data_start = al(std::max<uint64_t>(tables_end, min_data_start), 0x20);
    p.head.assign((size_t)tables_end, 0);
    w64(p.head, 0, 0x50); w64(p.head, 8, dh_off); w64(p.head, 16, 8); w64(p.head, 24, dm_off); w64(p.head, 32, dm_size);
    w64(p.head, 40, fh_off); w64(p.head, 48, 8); w64(p.head, 56, fm_off); w64(p.head, 64, fm_size); w64(p.head, 72, p.data_start);
    w32(p.head, dh_off, 0xFFFFFFFFu); w32(p.head, dh_off + 4, 0xFFFFFFFFu); w32(p.head, fh_off, 0xFFFFFFFFu); w32(p.head, fh_off + 4, 0xFFFFFFFFu);
    for (size_t i = 0; i < ds.size(); ++i) {
        const size_t b = dm_off + ds[i].off;
        uint32_t sib = 0xFFFFFFFFu;
        // sibling = next subdirectory of the same parent
        for (size_t j = 0; j < ds.size(); ++j) { auto& s = ds[j].subs; for (size_t k = 0; k < s.size(); ++k) if ((size_t)s[k] == i && k + 1 < s.size()) sib = ds[s[k + 1]].off; }
        w32(p.head, b, ds[i].parent_off); w32(p.head, b + 4, sib);
        w32(p.head, b + 8, ds[i].subs.empty() ? 0xFFFFFFFFu : ds[ds[i].subs[0]].off);
        w32(p.head, b + 12, ds[i].fl.empty() ? 0xFFFFFFFFu : fs[ds[i].fl[0]].off);
        w32(p.head, b + 16, 0xFFFFFFFFu); w32(p.head, b + 20, (uint32_t)ds[i].name.size());
        memcpy(&p.head[b + 24], ds[i].name.data(), ds[i].name.size());
    }
    for (size_t i = 0; i < fs.size(); ++i) {
        const size_t b = fm_off + fs[i].off;
        uint32_t sib = 0xFFFFFFFFu;
        auto& l = ds[fs[i].parent].fl;
        for (size_t k = 0; k < l.size(); ++k) if ((size_t)l[k] == i && k + 1 < l.size()) sib = fs[l[k + 1]].off;
        w32(p.head, b, ds[fs[i].parent].off); w32(p.head, b + 4, sib);
        w64(p.head, b + 8, fs[i].doff); w64(p.head, b + 16, fs[i].data->size());
        w32(p.head, b + 24, 0xFFFFFFFFu); w32(p.head, b + 28, (uint32_t)fs[i].name.size());
        memcpy(&p.head[b + 32], fs[i].name.data(), fs[i].name.size());
        p.blobs.push_back({p.data_start + fs[i].doff, *fs[i].data});
    }
    p.total = p.data_start + d;
    return p;
}

// Writes the plan to a temp file (sparse if data_start is large) and returns a read-only fd; path is stored in `path_out`.
inline int plan_to_fd(const RomPlan& p, std::string& path_out) {
    char tmpl[] = "/tmp/romfs_test_XXXXXX";
    int wfd = mkstemp(tmpl);
    path_out = tmpl;
    if (wfd < 0) return -1;
    if (pwrite(wfd, p.head.data(), p.head.size(), 0) != (ssize_t)p.head.size()) { close(wfd); return -1; }
    for (auto& b : p.blobs) if (!b.second.empty() && pwrite(wfd, b.second.data(), b.second.size(), (off_t)b.first) != (ssize_t)b.second.size()) { close(wfd); return -1; }
    if (ftruncate(wfd, (off_t)p.total) != 0) { close(wfd); return -1; }
    close(wfd);
    return open(tmpl, O_RDONLY);
}
