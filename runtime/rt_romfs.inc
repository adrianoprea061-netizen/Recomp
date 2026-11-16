// Read-only RomFS access for the runtime, by path. Included by rt.cpp (single translation unit).
//
// Two backends, same API:
//   * image     : a plain RomFS image (romfs.bin, the Switch layout: 0x50-byte header, UTF-8 names) read with pread().
//                 Nothing is loaded into RAM except the two metadata tables. Also serves raw reads of the image
//                 (what the game's own RomFS code asks the filesystem service for).
//   * directory : an already-extracted folder on a POSIX path (e.g. the app's "copy" folder).
// Nothing here decrypts anything; the input must already be plain RomFS data.
//
// Thread safety: a mounted Fs is immutable. The global mount is a shared_ptr, so mounting/unmounting while other
// threads read is safe.
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cerrno>
#include <set>

namespace rt_romfs {

constexpr uint32_t NONE = 0xFFFFFFFFu;
constexpr uint64_t MAX_TABLE = 256ull << 20;
constexpr size_t MAX_ENTRIES = 2000000;

struct Item { std::string name; bool dir; uint64_t size; };

inline uint32_t u32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
inline uint64_t u64(const uint8_t* p) { return u32(p) | ((uint64_t)u32(p + 4) << 32); }
inline bool in_range(uint64_t off, uint64_t len, uint64_t total) { return off <= total && len <= total - off; }

inline bool pread_all(int fd, void* dst, size_t n, uint64_t off) {
    auto* p = static_cast<uint8_t*>(dst);
    while (n) {
        ssize_t r = pread(fd, p, n, (off_t)off);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return false;
        p += r; n -= (size_t)r; off += (uint64_t)r;
    }
    return true;
}

// "/a//b/./c" -> "a/b/c". ".." and over-long paths are rejected. Matching is case-sensitive, like the real filesystem.
inline bool normalize(const std::string& in, std::string& out) {
    out.clear();
    if (in.size() > 1024 || in.find('\0') != std::string::npos) return false;
    size_t pos = 0;
    while (pos <= in.size()) {
        size_t e = in.find('/', pos);
        if (e == std::string::npos) e = in.size();
        const std::string seg = in.substr(pos, e - pos);
        if (!seg.empty() && seg != ".") {
            if (seg == "..") return false;
            if (!out.empty()) out += '/';
            out += seg;
        }
        pos = e + 1;
    }
    return true;
}
inline bool valid_name(const uint8_t* p, uint32_t n) {
    if (n == 0 || n > 0x400) return false;
    for (uint32_t i = 0; i < n; ++i) if (p[i] < 0x20 || p[i] == '/' || p[i] == 0x7f) return false;   // UTF-8 bytes >= 0x80 are fine
    return true;
}

class Fs {
public:
    Fs() = default;
    Fs(const Fs&) = delete;
    Fs& operator=(const Fs&) = delete;
    ~Fs() { if (fd_ >= 0) close(fd_); }

    // Takes ownership of fd on success AND on failure.
    bool mount_image(int fd, std::string& err) {
        fd_ = fd;
        struct stat st;
        if (fstat(fd, &st) != 0 || st.st_size < 0x50) { err = "file too small to be a RomFS image"; return false; }
        image_size_ = (uint64_t)st.st_size;
        uint8_t h[0x50];
        if (!pread_all(fd, h, sizeof h, 0)) { err = "cannot read RomFS header"; return false; }
        const uint64_t hdr = u64(h), dm_off = u64(h + 24), dm_size = u64(h + 32), fm_off = u64(h + 56), fm_size = u64(h + 64), data = u64(h + 72);
        const uint64_t dh_off = u64(h + 8), dh_size = u64(h + 16), fh_off = u64(h + 40), fh_size = u64(h + 48);
        if (hdr != 0x50) { err = "unexpected RomFS header size"; return false; }
        if (!in_range(dh_off, dh_size, image_size_) || !in_range(dm_off, dm_size, image_size_) || !in_range(fh_off, fh_size, image_size_) ||
            !in_range(fm_off, fm_size, image_size_) || data > image_size_) { err = "RomFS header has an out-of-range section"; return false; }
        if (dm_size < 24 || dm_size > MAX_TABLE || fm_size > MAX_TABLE) { err = "implausible RomFS metadata table size"; return false; }
        std::vector<uint8_t> dm(dm_size), fm(fm_size);
        if (!pread_all(fd, dm.data(), dm.size(), dm_off) || (fm_size && !pread_all(fd, fm.data(), fm.size(), fm_off))) { err = "cannot read RomFS metadata tables"; return false; }

        struct Todo { uint32_t off; std::string path; };
        std::vector<Todo> todo{{0, ""}};
        std::set<uint32_t> seen_dirs, seen_files;
        while (!todo.empty()) {
            Todo cur = std::move(todo.back()); todo.pop_back();
            if (!seen_dirs.insert(cur.off).second) { err = "directory links form a cycle"; return false; }
            if (!in_range(cur.off, 24, dm.size())) { err = "directory entry out of range"; return false; }
            const uint8_t* d = dm.data() + cur.off;
            const uint32_t child_dir = u32(d + 8), child_file = u32(d + 12), nlen = u32(d + 20);
            if (!in_range(cur.off + 24ull, nlen, dm.size()) || (cur.off == 0 && nlen != 0)) { err = "directory name out of range"; return false; }
            std::vector<Item>& list = dirs_[cur.path];
            ++ndirs_;
            for (uint32_t f = child_file; f != NONE;) {
                if (!seen_files.insert(f).second) { err = "file links form a cycle"; return false; }
                if (!in_range(f, 32, fm.size())) { err = "file entry out of range"; return false; }
                const uint8_t* e = fm.data() + f;
                const uint32_t parent = u32(e), sibling = u32(e + 4), fn = u32(e + 28);
                const uint64_t foff = u64(e + 8), fsize = u64(e + 16);
                if (parent != cur.off) { err = "file parent link mismatch"; return false; }
                if (!in_range(f + 32ull, fn, fm.size()) || !valid_name(e + 32, fn)) { err = "invalid file name"; return false; }
                if (foff > UINT64_MAX - data || !in_range(data + foff, fsize, image_size_)) { err = "file data outside the image"; return false; }
                const std::string name(reinterpret_cast<const char*>(e + 32), fn);
                const std::string path = cur.path.empty() ? name : cur.path + "/" + name;
                if (!files_.emplace(path, FileEnt{data + foff, fsize, std::string()}).second) { err = "duplicate path: " + path; return false; }
                list.push_back({name, false, fsize});
                if (++nfiles_ > MAX_ENTRIES) { err = "too many files"; return false; }
                f = sibling;
            }
            for (uint32_t c = child_dir; c != NONE;) {
                if (seen_dirs.count(c)) { err = "directory links form a cycle"; return false; }
                if (!in_range(c, 24, dm.size())) { err = "directory entry out of range"; return false; }
                const uint8_t* e = dm.data() + c;
                const uint32_t parent = u32(e), sibling = u32(e + 4), cn = u32(e + 20);
                if (parent != cur.off) { err = "directory parent link mismatch"; return false; }
                if (!in_range(c + 24ull, cn, dm.size()) || !valid_name(e + 24, cn)) { err = "invalid directory name"; return false; }
                const std::string name(reinterpret_cast<const char*>(e + 24), cn);
                const std::string path = cur.path.empty() ? name : cur.path + "/" + name;
                list.push_back({name, true, 0});
                todo.push_back({c, path});
                if (todo.size() + seen_dirs.size() > MAX_ENTRIES) { err = "too many directories"; return false; }
                c = sibling;
            }
        }
        return true;
    }

    bool mount_dir(std::string root, std::string& err) {
        while (root.size() > 1 && root.back() == '/') root.pop_back();
        root_ = root;
        struct Todo { std::string host, rel; int depth; };
        std::vector<Todo> todo{{root, "", 0}};
        while (!todo.empty()) {
            Todo cur = std::move(todo.back()); todo.pop_back();
            DIR* d = opendir(cur.host.c_str());
            if (!d) { err = "cannot open " + cur.host; return false; }
            std::vector<Item>& list = dirs_[cur.rel];
            ++ndirs_;
            while (dirent* de = readdir(d)) {
                const std::string name = de->d_name;
                if (name == "." || name == "..") continue;
                const std::string host = cur.host + "/" + name, rel = cur.rel.empty() ? name : cur.rel + "/" + name;
                struct stat st;
                if (lstat(host.c_str(), &st) != 0 || S_ISLNK(st.st_mode)) continue;      // never follow symlinks out of the folder
                if (S_ISDIR(st.st_mode)) {
                    if (cur.depth >= 32) continue;
                    list.push_back({name, true, 0});
                    todo.push_back({host, rel, cur.depth + 1});
                } else if (S_ISREG(st.st_mode)) {
                    list.push_back({name, false, (uint64_t)st.st_size});
                    files_[rel] = FileEnt{0, (uint64_t)st.st_size, host};
                    if (++nfiles_ > MAX_ENTRIES) { closedir(d); err = "too many files"; return false; }
                }
            }
            closedir(d);
        }
        return true;
    }

    bool is_image() const { return fd_ >= 0; }
    uint64_t image_size() const { return image_size_; }
    size_t files() const { return nfiles_; }
    size_t dirs() const { return ndirs_; }

    bool stat_path(const std::string& path, uint64_t& size, bool& is_dir) const {
        std::string p;
        if (!normalize(path, p)) return false;
        auto f = files_.find(p);
        if (f != files_.end()) { size = f->second.size; is_dir = false; return true; }
        if (dirs_.count(p)) { size = 0; is_dir = true; return true; }
        return false;
    }
    bool list(const std::string& dir, std::vector<Item>& out) const {
        std::string p;
        if (!normalize(dir, p)) return false;
        auto it = dirs_.find(p);
        if (it == dirs_.end()) return false;
        out = it->second;
        return true;
    }
    // Bytes copied (0 at/after EOF, clamped to the file size), or -1 if the path is not a file / the read failed.
    int64_t read(const std::string& path, uint64_t off, void* dst, size_t len) const {
        std::string p;
        if (!normalize(path, p)) return -1;
        auto it = files_.find(p);
        if (it == files_.end()) return -1;
        const FileEnt& f = it->second;
        if (off >= f.size || len == 0) return 0;
        const size_t n = (size_t)std::min<uint64_t>(len, f.size - off);
        if (fd_ >= 0) return pread_all(fd_, dst, n, f.off + off) ? (int64_t)n : -1;
        int fd = open(f.host.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return -1;
        const bool ok = pread_all(fd, dst, n, off);
        close(fd);
        return ok ? (int64_t)n : -1;
    }
    // Raw image bytes (what the guest's own RomFS code reads through the storage interface). Image backend only.
    int64_t read_image(uint64_t off, void* dst, size_t len) const {
        if (fd_ < 0 || !in_range(off, len, image_size_)) return -1;
        return pread_all(fd_, dst, len, off) ? (int64_t)len : -1;
    }

private:
    struct FileEnt { uint64_t off, size; std::string host; };
    int fd_ = -1;
    uint64_t image_size_ = 0;
    std::string root_;
    std::unordered_map<std::string, FileEnt> files_;
    std::map<std::string, std::vector<Item>> dirs_;
    size_t nfiles_ = 0, ndirs_ = 0;
};

std::mutex g_mount_mu;
std::shared_ptr<Fs> g_fs;
std::atomic<uint64_t> g_reads{0}, g_bytes{0}, g_misses_total{0};
std::mutex g_miss_mu;
std::deque<std::string> g_misses;

inline std::shared_ptr<Fs> current() { std::lock_guard<std::mutex> l(g_mount_mu); return g_fs; }
inline void note_miss(const std::string& p) {
    ++g_misses_total;
    std::lock_guard<std::mutex> l(g_miss_mu);
    g_misses.push_back(p.substr(0, 200));
    if (g_misses.size() > 16) g_misses.pop_front();
}

inline std::string diag_json() {
    auto fs = current();
    std::string o = "{\"mounted\":";
    o += fs ? "true" : "false";
    if (fs) o += std::string(",\"kind\":\"") + (fs->is_image() ? "image" : "directory") + "\",\"files\":" + std::to_string(fs->files()) + ",\"dirs\":" + std::to_string(fs->dirs());
    o += ",\"reads\":" + std::to_string(g_reads.load()) + ",\"bytes\":" + std::to_string(g_bytes.load()) + ",\"misses_total\":" + std::to_string(g_misses_total.load()) + ",\"misses\":[";
    std::lock_guard<std::mutex> l(g_miss_mu);
    for (size_t i = 0; i < g_misses.size(); ++i) { if (i) o += ','; json_str(o, g_misses[i]); }
    return o + "]}";
}

}  // namespace rt_romfs

// ---- public API (declared in botw_rt.h) ------------------------------------------------------------------------
bool rt_romfs_mount_image(int fd, std::string& err) {
    auto fs = std::make_shared<rt_romfs::Fs>();
    if (!fs->mount_image(fd, err)) return false;       // Fs destructor closes fd
    std::lock_guard<std::mutex> l(rt_romfs::g_mount_mu);
    rt_romfs::g_fs = fs;
    return true;
}
bool rt_romfs_mount_dir(const char* path, std::string& err) {
    auto fs = std::make_shared<rt_romfs::Fs>();
    if (!fs->mount_dir(path, err)) return false;
    std::lock_guard<std::mutex> l(rt_romfs::g_mount_mu);
    rt_romfs::g_fs = fs;
    return true;
}
void rt_romfs_unmount() { std::lock_guard<std::mutex> l(rt_romfs::g_mount_mu); rt_romfs::g_fs.reset(); }
bool rt_romfs_mounted() { return rt_romfs::current() != nullptr; }
bool rt_romfs_stat(const char* path, uint64_t* size, bool* is_dir) {
    auto fs = rt_romfs::current();
    uint64_t s = 0; bool d = false;
    if (!fs || !fs->stat_path(path, s, d)) { if (fs) rt_romfs::note_miss(path); return false; }
    if (size) *size = s;
    if (is_dir) *is_dir = d;
    return true;
}
int64_t rt_romfs_read(const char* path, uint64_t off, void* dst, size_t len) {
    auto fs = rt_romfs::current();
    if (!fs) return -1;
    int64_t n = fs->read(path, off, dst, len);
    if (n < 0) { rt_romfs::note_miss(path); return -1; }
    ++rt_romfs::g_reads; rt_romfs::g_bytes += (uint64_t)n;
    return n;
}
// Reads straight into guest memory. Returns bytes copied, or -1 (bad path, bad guest range, or nothing mounted).
int64_t rt_romfs_read_guest(const char* path, uint64_t off, uint64_t guest_dst, uint64_t len) {
    if (!g_mem || guest_dst >= (1ull << 32) || len > (1ull << 32) - guest_dst) return -1;
    return rt_romfs_read(path, off, g_mem + guest_dst, (size_t)len);
}
std::string rt_romfs_list(const char* dir) {
    auto fs = rt_romfs::current();
    std::vector<rt_romfs::Item> items;
    if (!fs || !fs->list(dir, items)) return std::string();
    std::string out;
    for (auto& i : items) { out += i.name; if (i.dir) out += '/'; out += '\n'; }
    return out;
}
uint64_t rt_romfs_file_count() { auto fs = rt_romfs::current(); return fs ? fs->files() : 0; }
std::string rt_romfs_diag_json() { return rt_romfs::diag_json(); }
