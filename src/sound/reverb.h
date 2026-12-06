// I3DL2 reverb, ported from the Half-Life 2 recomp: the XDK effect is the same DSP code in both effects images
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "audio/output.h"

namespace sound {

// The XDK's I3DL2 reverb as its DSP program runs it: a 24 kHz core, delays in samples at that rate
struct Reverb {
    struct Pole {
        float a = 0;
        float b = 0;
        float z = 0;
        float Run(float x) { return z = a * z + b * x + 1e-20f; }  // the offset keeps silence out of denormals
    };
    struct Line {
        std::vector<float> s;
        uint32_t w = 0;
        // a delay of the whole line reads its oldest sample
        float At(uint32_t delay) const {
            uint32_t size = uint32_t(s.size());
            uint32_t back = delay < size ? delay : delay % size;
            return s[w >= back ? w - back : w + size - back];
        }
        // the DSP's words saturate at full scale: a loop that rings up stays at it, and a NaN goes silent
        void Put(float x) {
            s[w] = x > 1 ? 1 : x < -1 ? -1 : x == x ? x : 0;
            if (++w == s.size()) w = 0;
        }
    };
    // A Schroeder allpass: every frequency through at the same level, the timing smeared over its delay
    struct Allpass {
        std::vector<float> s;
        uint32_t w = 0;
        float g = 0;
        Allpass(uint32_t delay, float gain) : s(delay, 0.0f), g(gain) {}
        float Run(float x) {
            float d = s[w];
            float v = x + g * d + 1e-20f;  // the offset keeps silence out of denormals
            s[w] = v;
            if (++w == s.size()) w = 0;
            return d - g * v;
        }
    };
    // The core's loops are four delays of 58 to 103 ms with nothing ahead of them to spread a sound: a click (a
    // reload, a weapon switch, a fire mode) comes back as clicks a loop apart, the tail crackles instead of washing.
    // Allpasses ahead of the core and in each loop smear each echo into its neighbours, as reverbs do; the decay and
    // the levels stay the I3DL2 listener's. Delays in 24 kHz samples, prime so their echoes never line up
    Allpass in_diffuse[4] = {{113, 0.75f}, {83, 0.75f}, {307, 0.625f}, {227, 0.625f}};
    Allpass loop_diffuse[4] = {{541, 0.5f}, {457, 0.5f}, {619, 0.5f}, {733, 0.5f}};
    struct Params {
        uint32_t refl;
        uint32_t tap[4];
        uint32_t in[4];
        uint32_t chain[8];
        uint32_t comb[4];
        uint32_t echo;
        float early[4];
        float late;
        float diff[8];
        float rest;
        float cross;
        Pole in_lp;
        Pole chain_lp[3];
        Pole loop_lp[4];
        Pole echo_lp[2];
    };
    static constexpr int kLen[14] = {6000, 6000, 6000, 6000, 680, 612, 640, 720, 1392, 1684, 2044, 2476, 24000, 24000};
    Line line[14];
    Params now;
    Params next;
    bool on = false;
    bool pending = false;
    float fade = 1;
    float held[4] = {};
    float last[4] = {};
    float pair = 0;  // the first 48 kHz sample of the pair the core takes next
    uint32_t tick = 0;
    float set[12] = {};  // the listener last set

    Reverb() {
        for (int i = 0; i < 14; i++) line[i].s.assign(kLen[i], 0.0f);
    }
    static float Lin(float mb) { return std::pow(10.0f, mb / 2000.0f); }
    // y = a * y1 + b * x: mb millibels at 0 Hz, hf more at ref Hz
    static Pole Design(int mb, int hf, float ref, float rate) {
        Pole p;
        if (mb <= -10000) return p;
        // 1.0 is past the DSP's fractions and comes out as -1
        p.b = mb ? Lin(float(mb)) : -1;
        if (hf >= 0) return p;
        p.b = Lin(float(mb));
        float g = Lin(2.0f * hf);
        float c = std::cos(6.2831853f * ref / rate);
        p.a = (1 - g * c - std::sqrt(2 * g * (1 - c) - g * g * (1 - c * c))) / (1 - g);
        p.b *= 1 - p.a;
        return p;
    }
    // DSI3DL2LISTENER as 12 floats, the library's own conversion
    void Set(const float* p) {
        // the game sets the same room again and again: each change fades the reverb out and in, so a resend would
        // duck it for nothing, a crackle under every sound it comes with
        if (on && std::equal(p, p + 12, set)) return;
        std::copy(p, p + 12, set);
        static const float kGain[4] = {0.57f, 0.52f, 0.54f, 0.6f};
        static const float kTap[4] = {0.1052f, 0.0673f, 0.1737f, 0.2404f};
        static const float kComb[4] = {0.2469f, 0.2209f, 0.2311f, 0.2608f};
        static const float kCombBase[4] = {0.003651f, 0.003515f, 0.003673f, 0.003946f};
        static const float kChain[8] = {0.040023f, 0.288186f, 0.603764f, 0.851905f,
                                        0.021224f, 0.37542f,  0.623583f, 0.759229f};
        static const float kSign[8] = {1, -1, -1, 1, 1, 1, -1, -1};
        static const int kInput[4] = {0, 58, 134, 232};
        auto al = [](int n) { return (n + 1) & ~3; };
        // taps are read in blocks of 4 samples, 16 back at least
        auto tap = [](int n) { return uint32_t(std::max((n + 3) & ~3, 16)); };
        float decay = std::max(p[3], 0.1f);
        float ratio = std::max(p[4], 0.1f);
        float d = std::clamp(p[9] * 0.01f, 0.0f, 1.0f);
        float sc = std::clamp((2 - p[10] * 0.01f) * (decay - 1) * 5, 1.0f, 60.0f);
        float f = sc >= 2.5f ? 1.0f : (sc - 0.8f) * 0.5882353f;
        // a loop of n samples loses 60 dB in the decay time, high frequencies sooner by the ratio
        auto loop = [&](int n) {
            float x = n / 24000.0f / decay * -6000.0f;
            int lf = int(x);
            int hf = int(ratio < 1 ? x / ratio : x);
            return Design(lf, hf - lf, p[11], 24000);
        };
        Params q;
        q.in_lp = Design(0, int(p[1]), p[11], 48000);
        int refl = al(int(p[6] * 24000));
        int rev = int(p[8] * 24000);
        int echo = int(f * 24000);
        int prev = 0;
        q.refl = tap(refl);
        q.late = Lin(p[7] + p[0]);
        for (int k = 0; k < 4; k++) {
            q.early[k] = Lin(p[5] + p[0]) * kGain[k];
            q.tap[k] = tap(refl + al(int(rev * kTap[k])));
            q.in[k] = tap(refl + al(rev) + kInput[k]);
            q.comb[k] = tap(std::min(al(int((p[8] * kComb[k] + kCombBase[k]) * 24000)), kLen[4 + k] - 1));
            // the loop's allpass lengthens it: its loss counts the allpass's delay too, the decay stays the listener's
            q.loop_lp[k] = loop(kLen[8 + k] + int(loop_diffuse[k].s.size()));
            // echo times count from the input, a stage of the chain holds 250 ms
            int a = al(int(f * kChain[k] * 24000));
            int b = al(int(f * kChain[4 + k] * 24000));
            int m = std::max(a, b) - prev;
            float r = m > 5999 ? 5999.0f / m : 0;
            q.chain[k * 2] = tap(r ? al(int((a - prev) * r)) : a - prev);
            q.chain[k * 2 + 1] = tap(r ? al(int((b - prev) * r)) : b - prev);
            prev = b;
        }
        q.echo = tap(std::min(al(echo), 23999));
        for (int k = 0; k < 3; k++) q.chain_lp[k] = loop(echo >> 2);
        q.echo_lp[0] = q.echo_lp[1] = loop(echo);
        for (int k = 0; k < 8; k++) q.diff[k] = d * kSign[k];
        q.rest = d > 0 ? 1 - d : -1;
        q.cross = 0.2f * d;
        // a change fades out, swaps, fades in
        (on ? next : now) = q;
        pending = on;
        on = true;
    }
    // one 24 kHz sample in, front left, front right, back left, back right out
    void Frame(float x, float o[4]) {
        static const float kFeed[4] = {-0.4f, 0.4f, -0.4f, -0.4f};
        Params& q = now;
        Line* l = line;
        float t = l[0].At(q.refl);
        float e[4];
        float in[4];
        float c[8];
        float u[4];
        float sum = 0;
        for (int k = 0; k < 4; k++) {
            e[k] = t + l[0].At(q.tap[k]) + kFeed[k] * l[4 + k].At(q.comb[k]);
            in[k] = l[0].At(q.in[k]);
            c[k * 2] = l[k].At(q.chain[k * 2]);
            c[k * 2 + 1] = l[k].At(q.chain[k * 2 + 1]);
        }
        // the echoes, front and back
        float sa = c[1] + c[2] + c[4] + c[7];
        float sb = c[0] + c[3] + c[5] + c[6];
        float ea = q.rest * sa + l[12].At(q.echo);
        float eb = q.rest * sb + l[13].At(q.echo);
        // even diffusers read inputs 0 and 1, odd ones 2 and 3
        for (int j = 0; j < 4; j++) {
            const float* pair = j & 1 ? in + 2 : in;
            u[j] = l[8 + j].At(0) + q.diff[j * 2] * pair[0] + q.diff[j * 2 + 1] * pair[1];
            sum += u[j];
        }
        for (int j = 0; j < 4; j++) {
            o[j] = q.early[j] * e[j] + q.late * u[j] + q.late * 0.5f * (j < 2 ? ea : eb);
            l[4 + j].Put(e[j]);
            l[8 + j].Put(loop_diffuse[j].Run(q.loop_lp[j].Run(u[j] - 0.5f * sum + q.cross * (sa + sb))));
        }
        l[0].Put(x);
        for (int k = 0; k < 3; k++) l[k + 1].Put(q.chain_lp[k].Run(c[k * 2 + 1]));
        l[12].Put(q.echo_lp[0].Run(ea));
        l[13].Put(q.echo_lp[1].Run(eb));
    }
    // a pending change fades the output out and swaps, then fades back in
    void UpdateFade() {
        if (!pending) {
            fade = std::min(fade + 1 / 128.0f, 1.0f);
            return;
        }
        fade -= 1 / 128.0f;
        if (fade > 0) return;
        now = next;
        pending = false;
        fade = 0;
    }
    // adds the reverb of the 48 kHz send to the front and back pairs. The core runs at 24 kHz on each pair of 48 kHz
    // frames: it takes their mean, not one of them, and its output is drawn as a line between its samples, not held
    // for two frames. Either way the 24 kHz steps alias, a rasp on every sharp sound sent to the reverb
    void Run(const float* send, float* out, uint32_t frames) {
        static const audio::Speaker kOut[4] = {audio::FrontLeft, audio::FrontRight, audio::BackLeft, audio::BackRight};
        for (uint32_t i = 0; on && i < frames; i++) {
            float x = now.in_lp.Run(send[i] * 0.5f);
            float* frame = out + i * audio::kChannels;
            if (!(tick++ & 1)) {
                pair = x;
                for (int k = 0; k < 4; k++) frame[kOut[k]] += held[k];
                continue;
            }
            float o[4];
            UpdateFade();
            float in = 0.5f * (pair + x);
            for (Allpass& a : in_diffuse) in = a.Run(in);
            Frame(in, o);
            for (int k = 0; k < 4; k++) {
                last[k] = held[k];
                held[k] = o[k] * fade;
                frame[kOut[k]] += 0.5f * (last[k] + held[k]);
            }
        }
    }
};
inline Reverb g_reverb;

}  // namespace sound
