// The player's own files, found on a USB drive and copied to the console: the folder Dolphin makes when it extracts the
// disc (sys and files; a whole disc image does not fit on a FAT32 drive).
#include "import.h"
#include "ps3_runtime.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <malloc.h>
#include <string>
#include <strings.h>
#include <sys/stat.h>
#include <ppu-lv2.h>
#include <sysutil/msg.h>
#include <sysutil/sysutil.h>
#include <unistd.h>
#include <vector>

extern "C" { int rsx_video_init(void); void rsx_frame_begin(void); void rsx_clear(uint32_t); void rsx_efb_to_display(void); void rsx_frame_end(void); }

namespace {
struct File { std::string path; uint64_t size; };
enum Kind { NONE, GOOD, OTHER };  // OTHER: the game, from another region or revision

bool ends(const std::string& s, const char* with) { const size_t n = strlen(with); return s.size() > n && !strcasecmp(s.c_str() + s.size() - n, with); }
bool isFolder(const std::string& p) { struct stat st; return !stat(p.c_str(), &st) && S_ISDIR(st.st_mode); }
int64_t sizeOf(const std::string& p) { struct stat st; return stat(p.c_str(), &st) || S_ISDIR(st.st_mode) ? -1 : int64_t(st.st_size); }
std::vector<std::string> names(const std::string& dir) {
    std::vector<std::string> out;
    if (DIR* d = opendir(dir.c_str())) { while (dirent* e = readdir(d)) if (e->d_name[0] != '.') out.push_back(e->d_name); closedir(d); }
    std::sort(out.begin(), out.end());
    return out;
}
uint32_t sum(const void* p, size_t n) { uint32_t h = 2166136261u; for (size_t i = 0; i < n; i++) h = (h ^ static_cast<const unsigned char*>(p)[i]) * 16777619u; return h; }
Kind kind(const std::string& dir) {
    unsigned char b[8];
    FILE* f = fopen((dir + "/sys/boot.bin").c_str(), "rb");
    if (!f) return NONE;
    const bool ok = fread(b, sizeof b, 1, f) == 1; fclose(f);
    if (!ok || sum(b, 3) != 0xE6EF9F7Cu) return NONE;
    if (sum(b, 8) != 0x7916C5A0u) return OTHER;  // the disc's name and revision
    const int64_t size = sizeOf(dir + "/sys/main.dol");
    return size < 0 || !isFolder(dir + "/files") ? NONE : size == 7546080 ? GOOD : OTHER;
}
// Is every file there that the disc's own list has, at its size? A folder can be extracted or copied in part.
bool whole(const std::string& dir) {
    std::vector<unsigned char> l(size_t(std::max<int64_t>(sizeOf(dir + "/sys/fst.bin"), 0)));
    FILE* f = l.size() < 12 ? nullptr : fopen((dir + "/sys/fst.bin").c_str(), "rb"); if (!f) return false;
    const bool ok = fread(l.data(), 1, l.size(), f) == l.size(); fclose(f);
    auto w = [&](size_t at) { return uint32_t(l[at]) << 24 | l[at + 1] << 16 | l[at + 2] << 8 | l[at + 3]; };
    const size_t n = w(8), names = 12 * n; if (!ok || !n || n > l.size() / 12 || names >= l.size() || l.back()) return false;
    std::vector<std::pair<size_t, std::string>> in{{n, dir + "/files"}};
    for (size_t i = 1; i < n; i++) {
        while (in.size() > 1 && i >= in.back().first) in.pop_back();
        const size_t name = names + (w(12 * i) & 0xFFFFFF); if (name >= l.size()) return false;
        const std::string p = in.back().second + "/" + reinterpret_cast<const char*>(&l[name]);
        if (l[12 * i]) { in.push_back({w(12 * i + 8), p}); continue; }
        if (sizeOf(p) != int64_t(w(12 * i + 8))) { ps3_log("[import] missing or not whole: %s\n", p.c_str()); return false; }
    }
    return true;
}
// Down to a few folders deep, as Dolphin puts the game into one named DATA and players have their own order
Kind search(const std::string& dir, int depth, int& left, std::string* found, bool* image) {
    Kind best = kind(dir);
    if (best == GOOD) { *found = dir; return GOOD; }
    if (left-- <= 0) return best;
    for (const std::string& n : names(dir)) {
        const std::string p = dir + "/" + n;
        if (ends(n, ".rvz") || ends(n, ".wbfs") || ends(n, ".iso") || ends(n, ".wia") || ends(n, ".ciso")) { *image = true; continue; }
        if (depth <= 0 || left <= 0 || !isFolder(p)) continue;
        const Kind k = search(p, depth - 1, left, found, image);
        if (k == GOOD) return k;
        if (k != NONE) best = k;
    }
    return best;
}
std::vector<std::string> drives() {
    std::vector<std::string> out;
    for (int i = 0; i < 8; i++) { char d[32]; snprintf(d, sizeof d, "/dev_usb%03d", i); if (isFolder(d)) out.push_back(d); }
    return out;
}

// ---- the system's own windows, over a black picture
void event(u64 status, u64, void*) { if (status == SYSUTIL_EXIT_GAME) ps3_quit("while there is no game yet"); }
bool screen() {
    static int up = -1;
    if (up < 0) { up = rsx_video_init() == 0; if (up) sysUtilRegisterCallback(SYSUTIL_EVENT_SLOT0, event, nullptr); }
    return up == 1;
}
void show() { rsx_frame_begin(); rsx_clear(0xFF000000u); rsx_efb_to_display(); rsx_frame_end(); sysUtilCheckCallback(); }
void settle() { for (int i = 0; i < 20; i++) show(); }  // a window fades
volatile int s_answer;
void answered(msgButton b, void*) { s_answer = b == MSG_DIALOG_BTN_YES ? 1 : 2; }
bool ask(const char* text, bool question) {
    if (!screen()) return false;
    s_answer = 0;
    show();
    if (msgDialogOpen2(msgType(MSG_DIALOG_NORMAL | (question ? MSG_DIALOG_BTN_TYPE_YESNO : MSG_DIALOG_BTN_TYPE_OK)), text, answered, nullptr, nullptr)) return false;
    while (!s_answer) show();
    settle();
    return s_answer == 1;
}

struct Bar {
    bool open; int at = 0; uint64_t all, done = 0;
    Bar(const char* text, uint64_t bytes) : all(bytes ? bytes : 1) {
        const bool up = screen();  // nothing may have been asked before: without a picture a console shows no window
        show(); open = up && !msgDialogOpen2(msgType(MSG_DIALOG_MUTE_ON | MSG_DIALOG_SINGLE_PROGRESSBAR | MSG_DIALOG_DISABLE_CANCEL_ON), text, nullptr, nullptr, nullptr);
    }
    void add(uint64_t n) {
        done += n; const int percent = int(std::min<uint64_t>(done * 100 / all, 100));
        if (open && percent > at) { msgDialogProgressBarInc(MSG_PROGRESSBAR_INDEX0, percent - at); at = percent; }
        show();
    }
    ~Bar() { if (open) msgDialogAbort(); settle(); }
};
uint64_t room() {
    u64 all = 0, ours = 0;
    lv2syscall3(840, (u64)(uintptr_t)"/dev_hdd0", (u64)(uintptr_t)&all, (u64)(uintptr_t)&ours);
    return p1 ? 0 : ours;
}
constexpr uint64_t SPARE = 64ull << 20;
bool enough(uint64_t bytes) {
    if (room() >= bytes + SPARE) return true;
    char say[160]; snprintf(say, sizeof say, "There is not enough free space on the console. This needs %u MB.", unsigned((bytes >> 20) + 64));
    ask(say, false);
    return false;
}
constexpr size_t PIECE = 1 << 20;
bool copy(const File& from, const std::string& to, char* piece, Bar& bar) {
    FILE *in = fopen(from.path.c_str(), "rb"), *out = fopen(to.c_str(), "wb");
    if (in) setvbuf(in, nullptr, _IONBF, 0);
    if (out) setvbuf(out, nullptr, _IONBF, 0);
    bool ok = in && out;
    for (uint64_t left = from.size; ok && left;) {
        const size_t n = size_t(std::min<uint64_t>(PIECE, left));
        ok = fread(piece, 1, n, in) == n && fwrite(piece, 1, n, out) == n;
        left -= n; bar.add(n);
    }
    if (in) fclose(in);
    if (out && fclose(out)) ok = false;
    return ok && sizeOf(to) == int64_t(from.size);
}
const char* const FAILED = "The files could not be copied. Check the USB drive and try again.";

// ---- the game
#define DISC PS3_USRDIR "/disc"
void list(const std::string& root, const std::string& at, std::vector<std::string>& folders, std::vector<File>& files, uint64_t& bytes) {
    folders.push_back(at);
    for (const std::string& n : names(root + at)) {
        const std::string p = at + "/" + n;
        if (isFolder(root + p)) { list(root, p, folders, files, bytes); continue; }
        const int64_t size = sizeOf(root + p);
        if (size >= 0) { files.push_back({p, uint64_t(size)}); bytes += uint64_t(size); }
    }
}
bool copyGame(const std::string& from) {
    std::vector<std::string> folders; std::vector<File> files; uint64_t bytes = 0;
    list(from, "/sys", folders, files, bytes); list(from, "/files", folders, files, bytes);
    ps3_log("[import] the game's files are on USB: %u, %u MB\n", unsigned(files.size()), unsigned(bytes >> 20));
    const std::string to = DISC ".part";  // takes its name when all of it is there
    char* piece = static_cast<char*>(memalign(128, PIECE));
    bool ok = piece != nullptr, fits;
    {
        Bar bar("Copying the game to the console. This is only done once.\nLeave the USB drive plugged in.", bytes);
        settle();  // the window is there before the slow part: a full disk takes long to say how much is free
        fits = room() >= bytes + SPARE;
        if (fits) { mkdir(to.c_str(), 0777); for (const std::string& f : folders) { mkdir((to + f).c_str(), 0777); show(); } }
        if (fits) for (const File& f : files) if (!(ok = ok && copy({from + f.path, f.size}, to + f.path, piece, bar))) { ps3_log("[import] stopped at %s\n", f.path.c_str()); break; }
    }
    free(piece);
    if (!fits) { enough(bytes); return false; }
    if (ok && isFolder(DISC)) rename(DISC, (DISC ".old" + std::to_string(unsigned(room() >> 20))).c_str());  // not a game that can be played
    ok = ok && !rename(to.c_str(), DISC);
    ps3_log("[import] the game %s\n", ok ? "was copied" : "could not be copied");
    if (!ok) ask(FAILED, false);
    return ok;
}

}  // namespace

bool import_files() {
    while (kind(DISC) != GOOD) {
        std::string from; bool image = false, part = false; Kind k = kind(DISC);
        const std::vector<std::string> all = drives();
        // near the top of the drive first: it may hold whole PS3 games too, with more folders than are looked into
        for (int depth = 0; depth <= 4 && k != GOOD; depth++) for (const std::string& d : all) { int left = 1500; const Kind n = search(d, depth, left, &from, &image); if (n != NONE) k = n; if (n == GOOD) break; }
        if (k == GOOD) { part = !whole(from); if (!part && copyGame(from)) continue; }
        else ps3_log("[import] no game (%d%s)\n", int(k), image ? ", but a disc image" : "");
        const char* const why = part ? "Some of the game's files on the USB drive are missing or not complete.\n\nExtract the disc again with Dolphin and copy the whole folder.\n\nLook again?"
            : k == GOOD ? "Try to copy the game again?"
            : k == OTHER ? "This is another version of the game. It needs the US version.\n\nLook again?"
            : image ? "This disc image has to be extracted first.\n\nIn Dolphin on a computer: right-click the game, Properties, Filesystem, then right-click the disc and extract all of it. Copy that folder to the USB drive.\n\nLook again?"
            : all.empty() ? "No USB drive was found.\n\nThe PS3 only reads drives formatted as FAT32. Copy the folder with your own disc (US version, extracted with Dolphin) to one and plug it in.\n\nLook again?"
            : "The game's files were not found.\n\nExtract your own disc (US version) with Dolphin on a computer, copy that folder to a USB drive and plug it in.\n\nLook again?";
        if (!ask(why, true)) return false;
    }
    return true;
}
