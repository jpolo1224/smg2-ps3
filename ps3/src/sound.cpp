// Sound: the game mixes 32000 frames a second in blocks of 3 ms, the console plays 48000. A ring lies between them.
// Based on mkwps3's audio_backend_ps3.cpp (rooklz, GPL-3.0).
#include "ps3_runtime.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <pthread.h>
#include <unistd.h>
#include <audio/audio.h>
#include <sys/thread.h>
#include <altivec.h>

extern "C" void rsx_look(void);  // ps3/gx/src/video/rsx/rsx_video.c: when the RSX is through with a picture

namespace {
constexpr uint32_t FRAMES = 1u << 14, READY = 1600, MOST = 6400;  // of the game's: 50 ms before it starts, 200 at most
int16_t s_ring[FRAMES][2] __attribute__((aligned(16)));
std::atomic<uint32_t> s_in{0}, s_out{0}, s_rate{32000}, s_gaps{0};
std::atomic<float> s_gain{1.0f};
std::atomic<bool> s_muted{false}, s_up{false};
audioPortConfig s_port;

void* play(void*) {
    sys_ppu_thread_t self; sysThreadGetId(&self); sysThreadSetPriority(self, 200);
    float* const data = reinterpret_cast<float*>(uintptr_t(s_port.audioDataStart));
    volatile uint64_t* const read = reinterpret_cast<volatile uint64_t*>(uintptr_t(s_port.readIndex));
    const uint32_t blocks = s_port.numBlocks;
    uint32_t block = (uint32_t(*read) + 1) % blocks; float at = 0; bool playing = false;
    for (;;) {
        if ((block + blocks - uint32_t(*read)) % blocks > 4) { usleep(1000); rsx_look(); continue; }
        float* out = data + block * AUDIO_BLOCK_SAMPLES * 2;
        uint32_t tail = s_out.load(std::memory_order_relaxed), have = s_in.load(std::memory_order_acquire) - tail;
        if (!playing && have >= READY) playing = true;
        // the two clocks are never quite alike: a little faster when much is waiting, a little slower when it runs low
        const float step = s_rate.load() / 48000.0f * (have > READY * 2 ? 1.004f : have < READY / 2 ? 0.996f : 1.0f);
        const float gain = s_muted ? 0.0f : s_gain.load() / 32768.0f;
        // The samples as floats, all at once: one at a time each goes through memory, and a PS3 waits for that every time
        static float of[AUDIO_BLOCK_SAMPLES * 2 + 16][2] __attribute__((aligned(16)));
        const uint32_t first = tail & ~3u, most = (std::min<uint32_t>(have, AUDIO_BLOCK_SAMPLES * 2) + (tail - first) + 3) / 4;
        if (playing) for (uint32_t k = 0; k < most; k++) {
            const __vector signed short v = vec_ld(0, s_ring[(first + k * 4) % FRAMES]);
            vec_st(vec_ctf(vec_unpackh(v), 0), 0, of[k * 4]); vec_st(vec_ctf(vec_unpackl(v), 0), 0, of[k * 4 + 2]);
        }
        const float (*from)[2] = of + (tail - first); const uint32_t began = tail;
        for (int i = 0; i < AUDIO_BLOCK_SAMPLES; i++) {
            if (playing && have < 2) { playing = false; s_gaps++; }
            if (!playing) { out[i * 2] = out[i * 2 + 1] = 0; continue; }
            const float *a = from[tail - began], *b = a + 2;
            out[i * 2] = (a[0] + (b[0] - a[0]) * at) * gain; out[i * 2 + 1] = (a[1] + (b[1] - a[1]) * at) * gain;
            for (at += step; at >= 1 && have >= 2; at -= 1) { tail++; have--; }
        }
        s_out.store(tail, std::memory_order_release);
        block = (block + 1) % blocks;
    }
    return nullptr;
}
template <class F> bool push(size_t frames, F frame) {
    if (!s_up) return true;
    uint32_t in = s_in.load(std::memory_order_relaxed);
    for (size_t i = 0; i < frames && in - s_out.load(std::memory_order_acquire) < MOST; i++, in++) frame(i, s_ring[in % FRAMES]);
    s_in.store(in, std::memory_order_release);
    return true;
}
}

static uint32_t s_portId;
void ps3_sound_quiet() { if (s_up) audioPortStop(s_portId); }
void sound_start(uint32_t rate) {
    static bool tried = false;
    if (rate) s_rate = rate;
    if (tried) return;
    tried = true;
    audioPortParam p; std::memset(&p, 0, sizeof p);
    p.numChannels = AUDIO_PORT_2CH; p.numBlocks = AUDIO_BLOCK_8; p.level = 1.0f;
    uint32_t& port = s_portId; int step = 0, r = audioInit();
    if (!r) { step++; r = audioPortOpen(&p, &port); }
    if (!r) { step++; r = audioGetPortConfig(port, &s_port); }
    if (!r) { step++; r = audioPortStart(port); }
    pthread_t t;
    if (!r) { step++; r = pthread_create(&t, nullptr, play, nullptr); }
    if (r) { ps3_log("[sound] none: step %d gave %x\n", step, r); return; }
    pthread_detach(t); s_up = true;
    ps3_log("[sound] on, %u frames a second\n", unsigned(rate));
}
// The Wii's sound chip takes the right side first
void sound_push(const uint8_t* data, uint32_t bytes) {
    const int16_t* s = reinterpret_cast<const int16_t*>(data);
    push(bytes / 4, [s](size_t i, int16_t* f) { f[0] = s[i * 2 + 1]; f[1] = s[i * 2]; });
}
uint32_t ps3_sound_gaps() { return s_gaps; }
void ps3_sound_volume(float gain) { s_gain.store(gain); }
