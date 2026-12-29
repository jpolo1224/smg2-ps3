// Puts the game in memory the way a Wii does, then enters it.
#include "game_image.h"
#include "gx_front.h"
#include "import.h"
#include "ios.h"
#include "menu.h"
#include "ps3_runtime.h"
#include "hd_textures.h"
#include <ctime>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <memory>
#include <pthread.h>
#include <ppu-lv2.h>
#include <sys/process.h>
#include <sys/stat.h>
#include <unistd.h>

SYS_PROCESS_PARAM(1001, 0x100000)
extern "C" { extern FILE *ps3_log_err, *ps3_log_out; void ps3_call_game(uint32_t address, CpuContext*); }  // ps3/compat/ps3compat.c, glue.S
void kernel_start();
namespace {
size_t readTo(const char* name, uint8_t* to, size_t room) {
    char path[256]; snprintf(path, sizeof path, PS3_USRDIR "/disc/%s", name);
    FILE* in = fopen(path, "rb"); if (!in) ps3_fatal("cannot open %s", path);
    fseek(in, 0, SEEK_END); const size_t n = size_t(ftell(in)); fseek(in, 0, SEEK_SET);
    if (n > room || fread(to, 1, n, in) != n) ps3_fatal("cannot read %s", path);
    fclose(in); return n;
}
void loadGame() {
    constexpr size_t MOST = 9 << 20; std::unique_ptr<uint8_t[]> file(new uint8_t[MOST]);
    game::Image im{}; im.mem = ram(game::MEM1);
    const size_t n = readTo("sys/main.dol", file.get(), MOST);
    if (!game::load_dol(im, file.get(), n)) ps3_fatal("%s", im.error);
    ps3_fill_places(game::MEM1, game::IMAGE_END);
}
// What a Wii leaves at the bottom of its memory for the game
void lowMemory() {
    readTo("sys/boot.bin", ram(0x90000000u), 0x1000); std::memcpy(ram(0x80000000u), ram(0x90000000u), 32); std::memset(ram(0x90000000u), 0, 0x1000);
    if (std::memcmp(ram(0x80000000u), "SB4E01", 6) || at(0x80000004u) << 16) ps3_fatal("this is not the disc this program is made for (USA, first version)");
    std::unique_ptr<uint8_t[]> fst(new uint8_t[2 << 20]); const uint32_t n = uint32_t(readTo("sys/fst.bin", fst.get(), 2 << 20)), at_ = (0x81800000u - n) & ~31u, info = at_ - 0x2000;
    std::memcpy(ram(at_), fst.get(), n); readTo("sys/bi2.bin", ram(info), 0x2000);
    // The game measures time with the processor's clock, which on a PS3 runs at 79.8 MHz: four times that is the bus it is told of
    const uint32_t bus = uint32_t(TICKS) * 4;
    const uint32_t list[][2] = {
        {0x80000020u, 0x0D15EA5Eu}, {0x80000024u, 1}, {0x80000028u, 0x01800000u}, {0x8000002Cu, 0x23}, {0x80000030u, 0}, {0x80000034u, info}, {0x80000038u, at_}, {0x8000003Cu, n},
        {0x800000CCu, 0}, {0x800000ECu, 0x81800000u}, {0x800000F0u, 0x01800000u}, {0x800000F4u, info}, {0x800000F8u, bus}, {0x800000FCu, bus * 3},
        {0x80003100u, 0x01800000u}, {0x80003104u, 0x01800000u}, {0x80003108u, 0x81800000u}, {0x8000310Cu, 0}, {0x80003110u, 0}, {0x80003118u, 0x04000000u}, {0x8000311Cu, 0x04000000u},
        {0x80003120u, 0x93600000u}, {0x80003124u, 0x90000800u}, {0x80003128u, 0x935E0000u}, {0x80003130u, 0x935E0000u}, {0x80003134u, 0x93600000u}, {0x80003138u, 0x11},
        {0x80003140u, 0x0038161Du}, {0x80003144u, 0x00062507u}, {0x80003148u, 0x93600000u}, {0x8000314Cu, 0x93620000u}, {0x80003180u, at(0x80000000u)}, {0x80003184u, 0x80000000u}, {0x80003158u, 0x0000FF16u}, {0x8000315Cu, 0x80000000u}, {0x80003188u, 0x0038161Du}, {0x80003194u, 0}};
    for (auto& e : list) at(e[0]) = e[1];
    // Before a game begins, a Wii's menu sets the processor's clock to the time since 2000. Here the game's code adds this to the
    // upper half it reads (tools/lift): differences and the lower half stay as they are, and the date is right to half a minute.
    int zone = 0, summer = 0; lv2syscall2(144, uint32_t(uintptr_t(&zone)), uint32_t(uintptr_t(&summer)));  // sys_time_get_timezone, in minutes
    const int64_t since = int64_t(time(nullptr)) - 946684800 + 60 * (zone + summer), behind = since > 0 ? since * int64_t(TICKS) - int64_t(ticks()) : 0;
    at(DATE) = behind > 0 ? uint32_t((behind + 0x80000000ll) >> 32) : 0;
    ps3_log("[ps3] %lld seconds since 2000 (zone %d + %d minutes), clock %u ahead\n", (long long)since, zone, summer, unsigned(at(DATE)));
}
void* watch(void*) {
    for (unsigned s = 1;; s++) { sleep(1); if (s == 3 || s == 8 || s == 20 || s == 40 || s % 60 == 0) kernel_status(); }
}
void* run(void*) {
    ps3_start_runtime();
    if (!ps3_map_memory()) return nullptr;
    if (!import_files()) ps3_quit("no game to play");
    loadGame(); ps3_start_shared_block(); lowMemory();
    ps3_log("[ps3] the game is in memory\n");
    settings_load(); hd_start(); kernel_start(); hw_start(); ios_start(); gx::start();
    pthread_t w; pthread_create(&w, nullptr, watch, nullptr);
    static CpuContext cpu; cpu.gpr[1] = 0x817C0000u;
    ps3_log("[ps3] entering the game\n");
    ps3_call_game(game::ENTRY, &cpu);
    ps3_log("[ps3] the game returned\n");
    return nullptr;
}
}
void ps3_free_memory(unsigned* system, unsigned* own) {
    uint32_t info[2] = {}; lv2syscall1(352, uint64_t(uintptr_t(info))); *system = info[1] >> 10; *own = unsigned(mallinfo().fordblks) >> 10;
}
// The game's messages, in the log
GAME_FUNCTION(0x805B6210, OSReport) {
    static char line[1024]; size_t n = 0; unsigned g = 4, f = 1; uint32_t more = c.gpr[1] + 8;
    auto whole = [&]() -> uint32_t { if (g <= 10) return c.gpr[g++]; const uint32_t v = at(more); more += 4; return v; };
    for (const char* p = reinterpret_cast<const char*>(ram(c.gpr[3])); *p && n < sizeof line - 80; p++) {
        if (*p != '%') { line[n++] = *p; continue; }
        char form[24]; size_t k = 0; form[k++] = '%'; p++;
        while (*p && !strchr("diouxXcspfeEgG%", *p) && k < 16) { if (*p != 'l' && *p != 'h') form[k++] = *p; p++; }
        if (!*p) break;
        form[k++] = *p; form[k] = 0;
        if (*p == '%') line[n++] = '%';
        else if (*p == 's') { const uint32_t s = whole(); n += size_t(snprintf(line + n, 60, "%.55s", inRam(s, 1) ? reinterpret_cast<const char*>(ram(s)) : "?")); }
        else if (strchr("feEgG", *p)) n += size_t(snprintf(line + n, 40, form, f <= 8 ? c.fpr[f++] : 0.0));
        else if (*p == 'p') n += size_t(snprintf(line + n, 40, "%08x", unsigned(whole())));
        else n += size_t(snprintf(line + n, 40, form, whole()));
        if (n > sizeof line - 80) break;
    }
    line[n] = 0; ps3_log("[game] %s%s", line, n && line[n - 1] == '\n' ? "" : "\n");
    return false;
}
// Sets up the Wii's address translation, which is not needed here
GAME_FUNCTION(0x805BAAB0, RealMode) { (void)c; return false; }

// The logs stop growing at 16 MB each: a loop that complains must not fill the player's disk
static _READ_WRITE_RETURN_TYPE (*s_write[2])(struct _reent*, void*, const char*, int);
static size_t s_written[2];
template <int I> static _READ_WRITE_RETURN_TYPE capped(struct _reent* r, void* c, const char* b, int n) {
    if (s_written[I] > (16u << 20)) return n;
    s_written[I] += size_t(n); return s_write[I](r, c, b, n);
}
template <int I> static void cap(FILE* f) { s_write[I] = f->_write; f->_write = capped<I>; }
int main() {
    freopen(PS3_USRDIR "/log.txt", "w", stderr); setvbuf(stderr, nullptr, _IOLBF, 1024);
    freopen(PS3_USRDIR "/out.txt", "w", stdout); setvbuf(stdout, nullptr, _IOLBF, 1024);
    cap<0>(stderr); cap<1>(stdout); ps3_log_err = stderr; ps3_log_out = stdout;
    mkdir(PS3_USRDIR "/data", 0777);
    ps3_log("[ps3] " PS3_ID "\n");
    pthread_attr_t a; pthread_attr_init(&a); pthread_attr_setstacksize(&a, 1 << 20);
    pthread_t t; if (pthread_create(&t, &a, run, nullptr)) ps3_fatal("cannot start the game's thread");
    pthread_join(t, nullptr);
    return 0;
}
