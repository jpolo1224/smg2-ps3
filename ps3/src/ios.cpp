// The Wii's other processor, which looks after the disc, the saved games and the power. The game sends it requests through
// two mailboxes and is told when each is done; ours are worked on by threads of their own.
#include "ps3_runtime.h"
#include "ios.h"
#include "menu.h"
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <deque>
#include <dirent.h>
#include <map>
#include <pthread.h>
#include <ppu-lv2.h>
#include <string>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

extern "C" void dirty_mark(uint32_t, uint32_t);
#define NAND PS3_USRDIR "/nand"
#define DISC PS3_USRDIR "/disc"
namespace {
enum { OPEN = 1, CLOSE, READ, WRITE, SEEK, IOCTL, IOCTLV };
constexpr int32_t NOT_THERE = -106, THERE = -105, INVALID = -101;
struct Lock { pthread_mutex_t m = PTHREAD_MUTEX_INITIALIZER; void lock() { pthread_mutex_lock(&m); } void unlock() { pthread_mutex_unlock(&m); } } s_lock;
struct Hold { Hold() { s_lock.lock(); } ~Hold() { s_lock.unlock(); } };
struct Queue { std::deque<uint32_t> list; uint32_t bell = 0; } s_disc, s_rest;
std::deque<uint32_t> s_done; uint32_t s_msg, s_arm; std::atomic<uint32_t> s_enable{0}, s_ack{0}, s_reply{0}; bool s_free = true;

void next() {  // with the lock held
    if (!s_free || s_reply || s_done.empty()) return;
    s_arm = s_done.front(); s_done.pop_front(); s_free = false; s_reply = 4;
}
uint32_t phys(uint32_t a) { return a & 0x1FFFFFFFu; }
void done(uint32_t r, int32_t result) {
    at<int32_t>(r + 4) = result; at(r + 8) = at(r); at(r) = 8;
    { Hold h; s_done.push_back(phys(r)); next(); }
    kernel_ring();
}

// ---- the disc
struct Place { uint32_t from, size; std::string path; };  // from: in words
std::vector<Place> s_places; FILE* s_file; const Place* s_open; uint64_t s_bytes, s_reads;
const char* discRead(uint32_t to, uint32_t n, uint32_t from) {
    if (!inRam(to, n)) return "no memory there";
    s_reads++; s_bytes += n;
    const uint32_t begin = to, all = n; std::memset(ram(to), 0, n);
    static int slow = -1;  // for tests: debug/slow_disc.txt, the ms every read takes longer, as on a PS3's drive
    if (slow < 0) { slow = 0; if (FILE* f = fopen(PS3_USRDIR "/debug/slow_disc.txt", "r")) { if (fscanf(f, "%d", &slow) != 1 || slow < 0 || slow > 1000) slow = 0; fclose(f); ps3_log("[disc] every read takes %d ms longer, as asked\n", slow); } }
    if (slow) usleep(useconds_t(slow) * 1000);
    const char* wrong = nullptr;
    while (n) {
        auto it = std::upper_bound(s_places.begin(), s_places.end(), from, [](uint32_t f, const Place& p) { return f < p.from; });
        const uint64_t want = uint64_t(from) * 4;
        uint32_t here = n;
        if (it != s_places.end()) here = uint32_t(std::min<uint64_t>(n, uint64_t(it->from) * 4 - want));
        if (it != s_places.begin()) {
            const Place& p = *--it; const uint64_t into = want - uint64_t(p.from) * 4;
            if (into < p.size) {
                if (s_open != &p) { if (s_file) fclose(s_file); s_file = fopen((DISC + p.path).c_str(), "rb"); if (s_file) setvbuf(s_file, nullptr, _IONBF, 0); s_open = s_file ? &p : nullptr; }
                const uint32_t k = uint32_t(std::min<uint64_t>(here, p.size - into));
                if (!s_file || fseek(s_file, long(into), SEEK_SET) || fread(ram(to), 1, k, s_file) != k) { ps3_log("[disc] cannot read %s\n", p.path.c_str()); wrong = "a file is missing"; }
            }
        }
        to += here; n -= here; from += here / 4; if (here & 3) break;
    }
    dirty_mark(begin, all);
    return wrong;
}
uint32_t s_discError;
int32_t disc(uint32_t r) {
    const uint32_t cmd = at(r + 12), in = cached(at(r + 16)), out = cached(at(r + 24)), outN = at(r + 28);
    if (at(r) == IOCTLV) return 1;
    switch (cmd) {
        case 0x12: std::memset(ram(out), 0, outN); at(out + 4) = 0x20060526; at(out + 8) = 0x41000000; return 1;
        case 0x70: return discRead(out, 32, 0) ? 2 : 1;
        case 0x71: { static unsigned said; const char* w = discRead(out, at(in + 4), at(in + 8)); if (said < 40 && s_open) { said++; ps3_log("[disc] %s s: %u bytes of %s\n", ps3_seconds(), unsigned(at(in + 4)), s_open->path.c_str()); } s_discError = w ? 0x031100 : 0; return w ? 2 : 1; }
        case 0x7A: case 0x95: case 0x96: if (outN >= 4) at(out) = 0; return 1;
        case 0x88: if (outN >= 4) at(out) = 2; return 1;       // a disc is there
        case 0x8D: if (at(in + 8) >= 0x46090000u) { s_discError = 0x052100; return 2; } if (outN) std::memset(ram(out), 0, outN); s_discError = 0; return 1;  // past the end of a disc: no such block
        case 0x79: return 4;                                   // the lid is closed
        case 0x80: case 0x81: case 0x82: case 0xA4: case 0xD0: case 0xD1: case 0xDA: s_discError = 0x052000; return 2;  // for DVD video, which a Wii's drive does not know
        case 0xE0: if (outN >= 4) at(out) = s_discError; s_discError = 0; return 1;
    }
    return 1;
}
void findPlaces() {
    static const struct { uint32_t from; const char* name; } sys[] = {{0, "/sys/boot.bin"}, {0x440 / 4, "/sys/bi2.bin"}, {0x2440 / 4, "/sys/apploader.img"}};
    struct stat st;
    for (auto& s : sys) if (!stat((std::string(DISC) + s.name).c_str(), &st)) s_places.push_back({s.from, uint32_t(st.st_size), s.name});
    const uint32_t fst = at(0x80000038u), n = at(fst + 8), names = fst + 12 * n;
    std::vector<std::pair<uint32_t, std::string>> in{{n, "/files"}};
    for (uint32_t i = 1; i < n; i++) {
        while (in.size() > 1 && i >= in.back().first) in.pop_back();
        const uint32_t e = fst + 12 * i, w = at(e); const std::string p = in.back().second + "/" + reinterpret_cast<const char*>(ram(names + (w & 0xFFFFFF)));
        if (w >> 24) in.push_back({at(e + 8), p}); else if (at(e + 8)) s_places.push_back({at(e + 4), at(e + 8), p});
    }
    std::stable_sort(s_places.begin(), s_places.end(), [](const Place& a, const Place& b) { return a.from < b.from; });
    ps3_log("[disc] %u files\n", unsigned(s_places.size()));
}

// ---- the saved games
struct Open { std::string path; FILE* file; };
std::map<int32_t, Open> s_files; int32_t s_nextFile = 32;
std::string host(const char* p) { return std::string(NAND) + p; }
std::string pathAt(uint32_t a) { return std::string(reinterpret_cast<const char*>(ram(a)), strnlen(reinterpret_cast<const char*>(ram(a)), 64)); }
bool isDir(const std::string& p) { struct stat st; return !stat(p.c_str(), &st) && S_ISDIR(st.st_mode); }
bool exists(const std::string& p) { struct stat st; return !stat(p.c_str(), &st); }
void makeDirs(const std::string& p) { for (size_t i = sizeof NAND; i != std::string::npos; i = p.find('/', i + 1)) mkdir(p.substr(0, i).c_str(), 0777); mkdir(p.c_str(), 0777); }
std::vector<std::string> names(const std::string& p) { std::vector<std::string> v; if (DIR* d = opendir(p.c_str())) { while (dirent* e = readdir(d)) if (e->d_name[0] != '.') v.push_back(e->d_name); closedir(d); } return v; }
bool removeAll(const std::string& p) { if (isDir(p)) { for (auto& n : names(p)) removeAll(p + "/" + n); return !rmdir(p.c_str()); } return !unlink(p.c_str()); }
void usage(const std::string& p, uint32_t& blocks, uint32_t& inodes) {
    struct stat st; if (stat(p.c_str(), &st)) return; inodes++;
    if (S_ISDIR(st.st_mode)) for (auto& n : names(p)) usage(p + "/" + n, blocks, inodes); else blocks += uint32_t((st.st_size + 0x3FFF) / 0x4000);
}
int32_t saves(uint32_t r) {
    const uint32_t cmd = at(r + 12);
    if (at(r) == IOCTLV) {
        const uint32_t vec = cached(at(r + 24)), ins = at(r + 16); const std::string p = host(pathAt(cached(at(vec))).c_str());
        if (cmd == 4) {
            if (!isDir(p)) return NOT_THERE;
            const auto l = names(p);
            if (ins == 2) { uint32_t o = cached(at(vec + 16)), most = at(cached(at(vec + 8))), n = 0; for (auto& s : l) { if (n >= most) break; std::memcpy(ram(o), s.c_str(), s.size() + 1); o += s.size() + 1; n++; } at(cached(at(vec + 24))) = n; }
            else at(cached(at(vec + 8))) = uint32_t(l.size());
            return 0;
        }
        if (cmd == 12) { uint32_t b = 0, i = 0; if (!exists(p)) return NOT_THERE; usage(p, b, i); at(cached(at(vec + 8))) = b; at(cached(at(vec + 16))) = i; return 0; }
        return INVALID;
    }
    const uint32_t in = cached(at(r + 16)), out = cached(at(r + 24)), outN = at(r + 28);
    switch (cmd) {
        case 2: { const uint32_t v[7] = {0x4000, 0x5DEC, 0x1DD4, 0x10, 0x2F0, 0x146B, 0x394}; std::memcpy(ram(out), v, sizeof v); return 0; }
        case 3: case 9: {
            const std::string p = host(pathAt(in + 6).c_str()); if (exists(p)) return THERE;
            if (cmd == 3) return mkdir(p.c_str(), 0777) ? NOT_THERE : 0;
            FILE* f = fopen(p.c_str(), "wb"); if (!f) return NOT_THERE; fclose(f); return 0;
        }
        case 5: return exists(host(pathAt(in + 6).c_str())) ? 0 : NOT_THERE;
        case 6: { const std::string q = pathAt(in); if (!exists(host(q.c_str()))) return NOT_THERE; std::memset(ram(out), 0, outN < 0x4C ? outN : 0x4C); at(out) = 0x1000; at<uint16_t>(out + 4) = 0x3031; std::memcpy(ram(out + 6), q.c_str(), q.size() < 64 ? q.size() : 64); at(out + 0x46) = 0x03030300u; return 0; }
        case 7: return !exists(host(pathAt(in).c_str())) ? NOT_THERE : removeAll(host(pathAt(in).c_str())) ? 0 : INVALID;
        case 8: { const std::string a = host(pathAt(in).c_str()), b = host(pathAt(in + 64).c_str()); if (!exists(a)) return NOT_THERE; if (exists(b)) removeAll(b); return rename(a.c_str(), b.c_str()) ? NOT_THERE : 0; }
        case 1: case 10: case 13: return 0;
    }
    return INVALID;
}
int32_t file(uint32_t r, Open& o) {
    const uint32_t a = cached(at(r + 12)), n = at(r + 16);
    switch (at(r)) {
        case READ: return inRam(a, n) ? int32_t(fread(ram(a), 1, n, o.file)) : INVALID;
        case WRITE: return inRam(a, n) ? int32_t(fwrite(ram(a), 1, n, o.file)) : INVALID;
        case SEEK: return fseek(o.file, at<int32_t>(r + 12), n == 0 ? SEEK_SET : n == 1 ? SEEK_CUR : SEEK_END) ? INVALID : int32_t(ftell(o.file));
        case CLOSE: fclose(o.file); s_files.erase(at<int32_t>(r + 8)); return 0;
        case IOCTL: if (at(r + 12) == 11) { const long was = ftell(o.file); fseek(o.file, 0, SEEK_END); const uint32_t out = cached(at(r + 24)); at(out) = uint32_t(ftell(o.file)); at(out + 4) = uint32_t(was); fseek(o.file, was, SEEK_SET); return 0; }
    }
    return INVALID;
}

// ---- the rest
constexpr uint32_t TITLE_HIGH = 0x00010000u; uint32_t titleLow() { return at(0x80000000u); }
int32_t titles(uint32_t r) {
    const uint32_t cmd = at(r + 12), ins = at(r + 16), outs = at(r + 20), vec = cached(at(r + 24)); auto out = [&](uint32_t i) { return cached(at(vec + 8 * (ins + i))); };
    if (at(r) != IOCTLV) return 0;
    if (cmd == 0x20) { at(out(0)) = TITLE_HIGH; at(out(0) + 4) = titleLow(); return 0; }
    if (cmd == 0x1D) { char p[32]; snprintf(p, sizeof p, "/title/%08x/%08x/data", unsigned(TITLE_HIGH), unsigned(titleLow())); std::memcpy(ram(out(0)), p, 30); return 0; }
    if (cmd == 8) ps3_quit("to the Wii's menu");  // another title is to start
    for (uint32_t i = 0; i < outs; i++) if (inRam(out(i), at(vec + 8 * (ins + i) + 4))) std::memset(ram(out(i)), 0, at(vec + 8 * (ins + i) + 4));
    ps3_log("[ios] titles: %02x with %u in, %u out\n", unsigned(cmd), unsigned(ins), unsigned(outs));
    return 0;
}
// The network: nothing to do, as on a console that has none
int32_t network(uint32_t r) {
    const auto clear = [](uint32_t a, uint32_t n) { a = cached(a); if (n && inRam(a, n)) std::memset(ram(a), 0, n); };
    if (at(r) == IOCTL) clear(at(r + 24), at(r + 28));
    if (at(r) == IOCTLV) { const uint32_t ins = at(r + 16), outs = at(r + 20), vec = cached(at(r + 24)); for (uint32_t i = ins; i < ins + outs; i++) clear(at(vec + 8 * i), at(vec + 8 * i + 4)); }
    return 0;
}
enum { FD_DISC = 1, FD_SAVES, FD_TITLES, FD_POWER, FD_HOOK, FD_NETWORK };
bool handle(uint32_t r, int32_t& result) {
    const uint32_t cmd = at(r); result = 0;
    if (cmd == OPEN) {
        const char* n = reinterpret_cast<const char*>(ram(cached(at(r + 12)))); const uint32_t mode = at(r + 16);
        static const struct { const char* name; int fd; } devices[] = {{"/dev/di", FD_DISC}, {"/dev/fs", FD_SAVES}, {"/dev/es", FD_TITLES}, {"/dev/stm/immediate", FD_POWER}, {"/dev/stm/eventhook", FD_HOOK}, {"/dev/net/kd/request", FD_NETWORK}, {"/dev/net/kd/time", FD_NETWORK}, {"/dev/net/ncd/manage", FD_NETWORK}};
        for (auto& d : devices) if (!strcmp(n, d.name)) { result = d.fd; ps3_log("[ios] %s\n", n); return true; }
        if (!strncmp(n, "/dev/", 5)) { result = -6; ps3_log("[ios] %s: not here\n", n); return true; }
        const std::string p = host(n); FILE* f = isDir(p) || !exists(p) ? nullptr : fopen(p.c_str(), mode == 1 ? "rb" : "rb+");
        ps3_log("[ios] %s%s\n", n, f ? "" : ": not there");
        if (!f) { result = NOT_THERE; return true; }
        result = s_nextFile++; s_files[result] = {n, f}; return true;
    }
    const int32_t fd = at<int32_t>(r + 8);
    if (fd >= 32) { auto it = s_files.find(fd); result = it == s_files.end() ? INVALID : file(r, it->second); return true; }
    if (cmd == CLOSE) return true;
    switch (fd) {
        case FD_DISC: result = disc(r); return true;
        case FD_SAVES: result = saves(r); return true;
        case FD_TITLES: result = titles(r); return true;
        case FD_NETWORK: result = network(r); return true;
        case FD_HOOK: return false;  // answered when a button of the console is pressed
        case FD_POWER: { const uint32_t c = at(r + 12); if (c == 0x2003 || c == 0x2001 || c == 0x2002) ps3_quit("by the game"); if (at(r + 28) && at(r + 24)) std::memset(ram(cached(at(r + 24))), 0, at(r + 28)); return true; }
    }
    result = INVALID; return true;
}
void* work(void* q) {
    Queue& queue = *static_cast<Queue*>(q);
    for (;;) {
        uint32_t r = 0; { Hold h; if (!queue.list.empty()) { r = queue.list.front(); queue.list.pop_front(); } }
        if (!r) { lv2syscall2(92, queue.bell, 0); continue; }
        int32_t result; if (handle(r, result)) done(r, result);
    }
}
void ring(uint32_t bell) { lv2syscall2(94, bell, 1); }

// The console's settings, as its menu would have left them
void makeSettings() {
    for (const char* d : {"/shared2/sys", "/shared2/wc24", "/shared1", "/sys", "/meta", "/import", "/ticket", "/title/00000001/00000002/data"}) makeDirs(host(d));
    char p[96]; snprintf(p, sizeof p, "/title/%08x/%08x/data", unsigned(TITLE_HIGH), unsigned(titleLow())); makeDirs(host(p)); makeDirs(host("/tmp"));
    std::vector<uint8_t> items; std::vector<uint16_t> places;
    auto item = [&](int type, const char* n, std::vector<uint8_t> v) { places.push_back(uint16_t(items.size())); items.push_back(uint8_t(type << 5 | (strlen(n) - 1))); items.insert(items.end(), n, n + strlen(n)); if (type == 2) items.push_back(uint8_t(v.size() - 1)); if (type == 1) { items.push_back(uint8_t((v.size() - 1) >> 8)); items.push_back(uint8_t(v.size() - 1)); } items.insert(items.end(), v.begin(), v.end()); };
    item(3, "IPL.AR", {1}); item(3, "IPL.LNG", {uint8_t(settings_language())}); item(3, "IPL.SND", {1}); item(3, "IPL.PGS", {1}); item(3, "IPL.E60", {1}); item(3, "IPL.DH", {0}); item(3, "IPL.SSV", {0});
    item(7, "IPL.CD", {1}); item(7, "IPL.EULA", {1}); item(5, "IPL.CB", {0, 0, 0, 0}); item(5, "IPL.INC", {0, 0, 0, 8}); item(5, "IPL.FRC", {0, 0, 0, 0x28}); item(2, "IPL.IDL", {0, 0}); item(3, "IPL.UPT", {2});
    item(1, "IPL.NIK", std::vector<uint8_t>(22, 0)); item(5, "BT.SENS", {0, 0, 0, 3}); item(3, "BT.SPKV", {0x59}); item(3, "BT.MOT", {1}); item(3, "BT.BAR", {1});
    std::vector<uint8_t> all(0x4000, 0); std::memcpy(all.data(), "SCv0", 4); const uint16_t n = uint16_t(places.size()), head = uint16_t(6 + 2 * (n + 1));
    auto half = [&](size_t o, uint16_t v) { all[o] = uint8_t(v >> 8); all[o + 1] = uint8_t(v); };
    half(4, n); for (int i = 0; i < n; i++) half(6 + 2 * i, uint16_t(places[i] + head)); half(6 + 2 * n, uint16_t(items.size() + head));
    std::copy(items.begin(), items.end(), all.begin() + head); std::memcpy(all.data() + 0x3FFC, "SCed", 4);
    if (FILE* f = fopen(NAND "/shared2/sys/SYSCONF", "rb+")) {  // the language may be another than the last time
        std::vector<char> b(0x4000); const size_t got = fread(b.data(), 1, b.size(), f); static const char name[] = "IPL.LNG"; const char now = char(settings_language());
        const size_t p = size_t(std::search(b.begin(), b.begin() + got, name, name + 7) - b.begin());
        if (p + 7 < got && b[p + 7] != now) { fseek(f, long(p) + 7, SEEK_SET); fputc(now, f); }
        fclose(f);
    } else if (FILE* f = fopen(NAND "/shared2/sys/SYSCONF", "wb")) { fwrite(all.data(), 1, all.size(), f); fclose(f); }
    // where the console is from: the game reads this from memory, scrambled
    static const char text[] = "AREA=USA\r\nMODEL=RVL-001(USA)\r\nDVD=0\r\nMPCH=0x7FFE\r\nCODE=LU\r\nSERNO=123456789\r\nVIDEO=NTSC\r\nGAME=US\r\n";
    uint32_t key = 0x73B5DBFAu; for (uint32_t i = 0; i < 256; i++) { at<uint8_t>(0x80003800u + i) = uint8_t((i < sizeof text - 1 ? text[i] : 0) ^ key); key = key << 1 | key >> 31; }
}
}

uint32_t ipc_read(uint32_t r) { Hold h; return r == 0 ? s_msg : r == 1 ? s_enable | s_ack | s_reply : r == 2 ? s_arm : 0; }
bool ipc_wants() { return (s_reply && s_enable & 0x10) || (s_ack && s_enable & 0x20); }
void ipc_write(uint32_t r, uint32_t v) {
    uint32_t bell = 0;
    {
        Hold h;
        if (r == 0) { s_msg = v; return; }
        if (r != 1) return;
        s_enable = v & 0x30; if (v & 2) s_ack = 0; if (v & 4) s_reply = 0; if (v & 8) s_free = true;
        if (v & 1) {
            const uint32_t q = cached(s_msg); s_ack = 2;
            if (!inRam(q, 32)) ps3_log("[ios] a request at %08x\n", unsigned(s_msg));
            else { Queue& to = at(q) != OPEN && at(q + 8) == FD_DISC ? s_disc : s_rest; to.list.push_back(q); bell = to.bell; }
        }
        next();
    }
    at(PEND) = 1; if (bell) ring(bell);
}
void ios_start() {
    findPlaces(); makeSettings();
    for (Queue* q : {&s_disc, &s_rest}) {
        struct { uint32_t protocol, shared; uint64_t key; int32_t flags; uint32_t pad; char name[8]; } a = {2, 0x200, 0, 0, 0, "ios"};
        lv2syscall4(90, uint64_t(uintptr_t(&q->bell)), uint64_t(uintptr_t(&a)), 0, 0x7FFF);
        pthread_attr_t t; pthread_attr_init(&t); pthread_attr_setstacksize(&t, 128 << 10);
        pthread_t h; if (pthread_create(&h, &t, work, q)) ps3_fatal("cannot start a thread for the disc");
    }
}
