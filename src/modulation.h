#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "vocalfocus.h"

namespace dsp {

// Chorus, flanger, vibrato and choir: one stereo effect built on delay lines
// whose length slowly moves, which bends the pitch of the delayed copy a
// little up and down.
//
// - Chorus mixes two to eight copies, each with its own delay and speed,
//   over the original, the way several players never quite agree. Only what
//   is above the low cut goes through it, so the bass and kick stay solid.
// - Flanger sweeps one very short delay and feeds it back into itself: the
//   moving comb of notches that sounds like a jet passing.
// - Vibrato is the swept copy alone, so the pitch itself wavers.
// - Choir is a crowd: each voice drifts on its own slow random path rather
//   than a regular sweep (a sweep is what makes a chorus sound like a pedal,
//   and the whole song seem to breathe in time), lags by its own 25 to 60 ms,
//   and stands at its own place across the stereo field. It sings along with
//   the lead voice alone, as VocalFocus picks it out of the mix, in the
//   singing range, 250 Hz to 5 kHz, so the band behind the voice is left as
//   it was. Picking the voice out takes 21 ms, which the copies' lag
//   absorbs: the sound itself is never delayed. Listening plays what was
//   picked out in place of the sound, to hear how well it works on a song.
//
// It runs inside PipeWire's audio thread (through the LADSPA plugin in
// ladspa/), so process() never allocates, locks or waits: everything is
// allocated when it is made. Changes to the settings glide over about 30 ms
// rather than jump, and a change of mode or of the number of voices fades
// the effect out and back in, so neither clicks. With the mix at zero it
// passes the sound through untouched, sample for sample.
class Modulation {
public:
    enum Mode { Chorus = 0, Flanger = 1, Vibrato = 2, Choir = 3 };

    struct Settings {
        int mode = Chorus;
        float rate = 0.6f;      // the sweep or the drift, in Hz
        float depth = 0.5f;     // how far it moves, 0 to 1
        float mix = 0.5f;       // how much of the effect, 0 to 1
        float feedback = 0.5f;  // the flanger's resonance, 0 to 0.85
        float spread = 0.7f;    // how wide it spreads, 0 to 1
        float lowCut = 200.0f;  // Hz; below it chorus, flanger and choir leave the sound alone
        int voices = 4;         // chorus and choir, 2 to 8
        float focus = 0.6f;     // how strictly the choir picks out the voice, 0 to 1
        bool listen = false;    // play only the voice the choir picks out
    };

    static constexpr int kMinVoices = 2;
    static constexpr int kMaxVoices = 8;
    static constexpr double kMaxDelay = 0.07; // seconds, the longest any mode reaches
    // Above 5 kHz a voice has little left but the hiss of its s and t
    // sounds, and a drum kit its sizzle: the crowd leaves both out.
    static constexpr float kChoirHighCut = 5000.0f;
    // What picking the voice out costs it in level, given back. On real
    // songs VocalFocus keeps about a tenth of the power in the middle of the
    // mix (-10 dB), and a crowd standing to both sides puts half of its own
    // in each ear: at full mix, this brings the crowd in each ear to about
    // the level of the middle of the mix, where the voice is.
    static constexpr float kChoirMakeUp = 3.9f, kListenMakeUp = 1.4f;

    explicit Modulation(double sampleRate)
        : m_rate(sampleRate > 0 ? sampleRate : 48000.0),
          m_smooth(float(1.0 - std::exp(-1.0 / (0.03 * m_rate)))),
          m_fadeStep(float(1.0 / (0.012 * m_rate))), m_period(1.0 / m_rate), m_isolate(m_rate),
          m_warmStep(float(1.0 / (0.01 * m_rate))) {
        std::size_t need = std::size_t(std::ceil(kMaxDelay * m_rate)) + 8, size = 1;
        while (size < need)
            size <<= 1;
        m_mask = size - 1;
        for (auto &line : m_lines)
            line.assign(size, 0.0f);
        m_lp = biquad(false, std::min<double>(kChoirHighCut, 0.45 * m_rate));
        reset();
    }

    // Silence in the delay lines, and the voices back where they start.
    void reset() {
        for (auto &line : m_lines)
            std::fill(line.begin(), line.end(), 0.0f);
        m_write = 0;
        m_feedbackState = {0, 0};
        m_hpState = {};
        m_lpState = {};
        m_started = false;
        m_isolating = false;
        m_listen = false;
        placeVoices(m_voices, m_mode);
    }

    // In and out may be the same buffers.
    void process(const float *inL, const float *inR, float *outL, float *outR, unsigned long frames,
                 const Settings &target) {
        const int mode = std::clamp(target.mode, 0, 3);
        const int voices = std::clamp(target.voices, kMinVoices, kMaxVoices);
        const float mix = clean(target.mix, 0.0f, 0.0f, 1.0f);
        const float depth = clean(target.depth, 0.5f, 0.0f, 1.0f);
        const float feedback = clean(target.feedback, 0.5f, 0.0f, 0.85f);
        const float spread = clean(target.spread, 0.7f, 0.0f, 1.0f);
        const float rate = clean(target.rate, 0.6f, 0.01f, 10.0f);
        const float lowCut = clean(target.lowCut, 200.0f, 10.0f, 2000.0f);
        const float focus = clean(target.focus, 0.6f, 0.0f, 1.0f);
        const bool listen = target.listen;
        if (std::fabs(lowCut - m_lowCut) >= 0.5f) {
            m_lowCut = lowCut;
            m_hp = biquad(true, std::min<double>(lowCut, 0.45 * m_rate));
        }

        // The first block takes the settings as they are, rather than gliding
        // in from the defaults.
        if (!m_started) {
            m_started = true;
            m_mode = mode;
            m_mix = mix;
            m_depth = depth;
            m_feedback = feedback;
            m_spread = spread;
            m_rateHz = rate;
            m_focus = focus;
            m_listen = listen;
            m_fade = 1.0f;
            placeVoices(voices, mode);
        }

        // Off and settled: the sound as it came. The delay lines still keep
        // up, so turning the effect on doesn't play back old sound; picking
        // out the voice stops, and starts afresh when it is next wanted.
        if (mix <= 0.0f && m_mix < 1e-5f && mode == m_mode && voices == m_voices && !listen && !m_listen &&
            m_fade >= 1.0f) {
            m_mix = 0.0f;
            m_feedbackState = {0, 0};
            m_isolating = false;
            for (unsigned long i = 0; i < frames; ++i) {
                const float l = inL[i], r = inR[i];
                m_lines[0][m_write] = l;
                m_lines[1][m_write] = r;
                m_lines[2][m_write] = 0.0f;
                m_write = (m_write + 1) & m_mask;
                outL[i] = l;
                outR[i] = r;
            }
            return;
        }

        const float sr = float(m_rate), smooth = m_smooth, fadeStep = m_fadeStep;
        const std::size_t sizeMask = m_mask;
        const double period = m_period;

        // The state lives in locals for the block. The loop stores floats
        // into the delay lines, and as members the compiler would have to
        // assume each store might change them, reloading every one of them
        // every sample; as locals they stay in registers.
        float sMix = m_mix, sDepth = m_depth, sFeedback = m_feedback, sSpread = m_spread, sRate = m_rateHz;
        float sFocus = m_focus, fade = m_fade, warm = m_warm;
        int current = m_mode, count = m_voices;
        bool listening = m_listen;
        const float warmStep = m_warmStep;
        // The voice comes out of VocalFocus this many samples late; the
        // choir reads that much less far back.
        const float late = float(m_isolate.latency());
        float held[2] = {m_feedbackState[0], m_feedbackState[1]};
        Biquad hp = m_hp;
        const Biquad lp = m_lp;
        float hpz[2][2] = {{m_hpState[0][0], m_hpState[0][1]}, {m_hpState[1][0], m_hpState[1][1]}};
        float lpz[2][2] = {{m_lpState[0][0], m_lpState[0][1]}, {m_lpState[1][0], m_lpState[1][1]}};
        float *lines[3] = {m_lines[0].data(), m_lines[1].data(), m_lines[2].data()};
        std::size_t write = m_write;
        Voice voice[kMaxVoices];
        std::copy(m_voice, m_voice + kMaxVoices, voice);

        // Where each choir voice stands, as left and right gains of equal
        // power. Spread changes slowly, so once a block is often enough.
        float panL[kMaxVoices], panR[kMaxVoices];
        for (int v = 0; v < count; ++v) {
            const float angle = 0.7853982f * (1.0f + voice[v].place * sSpread);
            panL[v] = std::cos(angle);
            panR[v] = std::sin(angle);
        }
        float level = voiceLevel(current, count, sFocus);
        // A member read every sample would be reloaded after every store, as
        // the state above would; a local stays in a register.
        bool isolating = m_isolating;
        if ((current == Choir || listening) && !isolating) {
            startIsolating();
            warm = 0.0f;
            isolating = true;
        }

        for (unsigned long i = 0; i < frames; ++i) {
            sMix += (mix - sMix) * smooth;
            sDepth += (depth - sDepth) * smooth;
            sFeedback += (feedback - sFeedback) * smooth;
            sSpread += (spread - sSpread) * smooth;
            sRate += (rate - sRate) * smooth;
            sFocus += (focus - sFocus) * smooth;

            // A new mode or number of voices, or listening, waits for the old
            // one to fade out, then fades in.
            if (mode != current || voices != count || listen != listening) {
                fade -= fadeStep;
                if (fade <= 0.0f) {
                    fade = 0.0f;
                    current = mode;
                    count = voices;
                    listening = listen;
                    held[0] = held[1] = 0.0f;
                    for (auto *z : {hpz[0], hpz[1], lpz[0], lpz[1]})
                        z[0] = z[1] = 0.0f;
                    placeVoices(count, current);
                    std::copy(m_voice, m_voice + kMaxVoices, voice);
                    for (int v = 0; v < count; ++v) {
                        const float angle = 0.7853982f * (1.0f + voice[v].place * sSpread);
                        panL[v] = std::cos(angle);
                        panR[v] = std::sin(angle);
                    }
                    level = voiceLevel(current, count, sFocus);
                    const bool wanted = current == Choir || listening;
                    if (wanted && !isolating) {
                        startIsolating();
                        warm = 0.0f;
                    }
                    isolating = wanted;
                }
            } else if (fade < 1.0f) {
                fade = std::min(1.0f, fade + fadeStep);
            }

            const float in[2] = {inL[i], inR[i]};
            // The voice, picked out of the mix. Starting afresh, the sound
            // going in fades up over 10 ms, so what comes out starts softly
            // rather than with the jump from the silence before it.
            float voiceNow = 0.0f;
            if (isolating) {
                const float ramp = warm < 1.0f ? (warm += warmStep) : 1.0f;
                voiceNow = m_isolate.next(in[0] * ramp, in[1] * ramp, sFocus);
            }
            lines[2][write] = voiceNow;
            const float amount = sMix * fade;
            const double step = double(sRate) * period;
            float wet[2] = {0.0f, 0.0f};

            if (current == Choir) {
                lines[0][write] = in[0];
                lines[1][write] = in[1];
                for (int v = 0; v < count; ++v) {
                    Voice &c = voice[v];
                    // A smooth random path: from one random point to the
                    // next, eased in and out, a new point every cycle.
                    c.phase += step * c.speed;
                    if (c.phase >= 1.0) {
                        c.phase -= 1.0;
                        c.from = c.to;
                        c.to = c.random();
                    }
                    const float t = float(c.phase);
                    const float drift = c.from + (c.to - c.from) * t * t * (3.0f - 2.0f * t);
                    // Up to 14 ms later still, never earlier: the voice can't
                    // be read before it has been picked out.
                    const float delay = (c.delay + 0.007f * sDepth * (1.0f + drift)) * sr - late;
                    const float sample = read(lines[2], write, sizeMask, std::max(delay, 2.0f));
                    wet[0] += panL[v] * sample;
                    wet[1] += panR[v] * sample;
                }
            } else {
                for (int v = 0; v < count; ++v) {
                    voice[v].phase += step * voice[v].speed;
                    if (voice[v].phase >= 1.0)
                        voice[v].phase -= 1.0;
                }
                for (int side = 0; side < 2; ++side) {
                    // The right side runs up to half a cycle behind the left.
                    const double offset = side ? 0.5 * sSpread : 0.0;
                    float *line = lines[side];
                    const bool flanger = current == Flanger;
                    line[write] = in[side] + (flanger ? sFeedback * held[side] : 0.0f);
                    if (current == Chorus) {
                        for (int v = 0; v < count; ++v) {
                            const float swing = 0.005f * sDepth * sine(voice[v].phase + offset);
                            wet[side] += read(line, write, sizeMask, (voice[v].delay + swing) * sr);
                        }
                    } else if (flanger) {
                        // From a third of a millisecond to about five.
                        const float sweep = 0.5f + 0.5f * sine(voice[0].phase + offset);
                        float w = read(line, write, sizeMask, (0.0003f + 0.0045f * sDepth * sweep) * sr);
                        held[side] = std::fabs(w) < 1e-15f ? 0.0f : w;
                        // Resonance piles up as the feedback rises; keep its
                        // peaks near the level of the sound.
                        wet[side] = w * std::min(1.0f, 1.5f * (1.0f - sFeedback));
                    } else {
                        const float sweep = 0.5f + 0.5f * sine(voice[0].phase + offset);
                        wet[side] = read(line, write, sizeMask, (0.002f + 0.003f * sDepth * sweep) * sr);
                    }
                }
            }

            float out[2];
            for (int side = 0; side < 2; ++side) {
                if (listening) {
                    // Once faded in, exactly the voice, the same on both sides.
                    out[side] = (1.0f - fade) * in[side] + fade * kListenMakeUp * voiceNow;
                    continue;
                }
                if (current == Vibrato) {
                    out[side] = in[side] + amount * (wet[side] - in[side]);
                    continue;
                }
                float y = (current == Chorus || current == Choir) ? wet[side] * level : wet[side];
                y = run(hp, hpz[side], y);
                if (current == Choir)
                    y = run(lp, lpz[side], y);
                out[side] = in[side] + amount * y;
            }
            write = (write + 1) & sizeMask;
            outL[i] = out[0];
            outR[i] = out[1];
        }

        m_mix = sMix;
        m_depth = sDepth;
        m_feedback = sFeedback;
        m_spread = sSpread;
        m_rateHz = sRate;
        m_focus = sFocus;
        m_fade = fade;
        m_warm = warm;
        m_isolating = isolating;
        m_mode = current;
        m_listen = listening;
        std::copy(voice, voice + kMaxVoices, m_voice);
        m_feedbackState = {held[0], held[1]};
        // Flushed once a block: a filter ringing down into denormal numbers
        // would slow every sample after it.
        for (int side = 0; side < 2; ++side)
            for (int k = 0; k < 2; ++k) {
                m_hpState[side][k] = std::fabs(hpz[side][k]) < 1e-20f ? 0.0f : hpz[side][k];
                m_lpState[side][k] = std::fabs(lpz[side][k]) < 1e-20f ? 0.0f : lpz[side][k];
            }
        m_write = write;
    }

private:
    struct Voice {
        float delay = 0.01f;   // seconds, where it sits
        double speed = 1.0;    // its pace against the rate
        double phase = 0.0;    // through its sweep, or towards its next point
        float place = 0.0f;    // across the stereo field, -1 to 1 (choir)
        float from = 0.0f, to = 0.0f;
        std::uint32_t seed = 1;
        // A small generator of its own (xorshift): no locks, no allocation.
        float random() {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            return float(seed) * (2.0f / 4294967296.0f) - 1.0f;
        }
    };

    struct Biquad {
        float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    };

    // Each copy's level. The copies add up in power, so the whole is as
    // loud with two as with eight: more voices make a fuller crowd, not a
    // louder one. A stricter focus keeps less of the voice (about 2.5 dB
    // from 0.3 to 0.9), which the choir gives back, so focus doesn't also
    // turn the crowd down.
    static float voiceLevel(int mode, int count, float focus) {
        const float whole = mode == Choir ? 1.1f * kChoirMakeUp * (0.85f + 0.5f * focus) : 0.78f;
        return whole / std::sqrt(float(count));
    }

    // Picking out the voice from nothing: no old sound in what it has heard
    // or in the line the choir reads it from, and the sound going in faded
    // up from silence. Clearing them takes microseconds, so it can happen in
    // the audio thread, once, when the choir or listening begins.
    void startIsolating() {
        m_isolate.reset();
        std::fill(m_lines[2].begin(), m_lines[2].end(), 0.0f);
    }

    // Where each voice sits for this many voices in this mode, the same
    // every time.
    void placeVoices(int count, int mode) {
        m_voices = std::clamp(count, kMinVoices, kMaxVoices);
        const int n = m_voices;
        for (int v = 0; v < kMaxVoices; ++v) {
            Voice &c = m_voice[v];
            const float order = n > 1 ? float(v) / float(n - 1) : 0.0f;
            // Speeds stepped by the golden ratio: never two alike, and
            // neighbouring delays get far-apart speeds, so no two voices
            // that sound alike also move alike.
            const float pace = float(std::fmod(0.5 + 0.6180339887 * v, 1.0));
            c.seed = 0x9E3779B9u * std::uint32_t(v + 1) ^ 0x51ED27u;
            if (mode == Choir) {
                // 26 to 46 ms behind, each a little off its even place.
                c.delay = 0.026f + 0.020f * order + 0.002f * c.random();
                c.speed = 0.7 + 0.6 * pace;
                // Alternately left and right, from the middle outwards.
                const int slot = v % 2 ? n - 1 - v / 2 : v / 2;
                c.place = n > 1 ? -1.0f + 2.0f * float(slot) / float(n - 1) : 0.0f;
                c.from = c.random();
                c.to = c.random();
            } else {
                c.delay = 0.0105f + 0.010f * order;
                c.speed = 0.83 + 0.36 * pace;
                c.place = 0.0f;
            }
            c.phase = double(v) / n;
        }
    }

    static float clean(float value, float fallback, float low, float high) {
        return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
    }

    // A sine from a table: the oscillators run every sample on every side,
    // and a lookup is far cheaper than std::sin. Phases arrive from 0 to 1.5
    // (a phase and a side's offset); no std::floor, which without SSE4.1 is
    // a call into libm rather than an instruction.
    static float sine(double phase) {
        if (phase >= 1.0)
            phase -= 1.0;
        const float position = float(phase) * 2048.0f;
        // Signed conversions: one instruction, where unsigned ones branch.
        const int index = std::min(int(position), 2047);
        const float t = position - float(index);
        return kSine[index] + t * (kSine[index + 1] - kSine[index]);
    }

    static std::array<float, 2049> sineTable() {
        std::array<float, 2049> t{};
        for (std::size_t i = 0; i < t.size(); ++i)
            t[i] = float(std::sin(2.0 * 3.14159265358979323846 * double(i) / 2048.0));
        return t;
    }
    static inline const std::array<float, 2049> kSine = sineTable();

    // The line's sound `delay` samples ago (at least a few), between samples
    // by four-point Hermite interpolation, which keeps the highs a linear
    // read would dull.
    static float read(const float *x, std::size_t write, std::size_t mask, float delay) {
        const int whole = int(delay);
        const float t = 1.0f - (delay - float(whole));
        // Between the sample `whole + 1` ago and the one `whole` ago.
        const std::size_t i = write - std::size_t(whole) - 1;
        const float xm1 = x[(i - 1) & mask], x0 = x[i & mask], x1 = x[(i + 1) & mask], x2 = x[(i + 2) & mask];
        const float c1 = 0.5f * (x1 - xm1);
        const float c2 = xm1 - 2.5f * x0 + 2.0f * x1 - 0.5f * x2;
        const float c3 = 0.5f * (x2 - xm1) + 1.5f * (x0 - x1);
        return ((c3 * t + c2) * t + c1) * t + x0;
    }

    // Butterworth high- and low-pass filters, from the Audio EQ Cookbook.
    Biquad biquad(bool highpass, double frequency) const {
        const double w0 = 2.0 * 3.14159265358979323846 * frequency / m_rate;
        const double alpha = std::sin(w0) / (2.0 * 0.7071067811865476), c = std::cos(w0), a0 = 1.0 + alpha;
        Biquad f;
        f.b0 = float((highpass ? 1.0 + c : 1.0 - c) / 2.0 / a0);
        f.b1 = float((highpass ? -(1.0 + c) : 1.0 - c) / a0);
        f.b2 = f.b0;
        f.a1 = float(-2.0 * c / a0);
        f.a2 = float((1.0 - alpha) / a0);
        return f;
    }

    static float run(const Biquad &f, float *z, float x) {
        const float y = f.b0 * x + z[0];
        z[0] = f.b1 * x - f.a1 * y + z[1];
        z[1] = f.b2 * x - f.a2 * y;
        return y;
    }

    double m_rate;
    float m_smooth;
    float m_fadeStep;
    double m_period;
    VocalFocus m_isolate;
    float m_warmStep;
    std::array<std::vector<float>, 3> m_lines; // left, right, and the voice the choir sings along with
    std::size_t m_mask = 0;
    std::size_t m_write = 0;
    Voice m_voice[kMaxVoices];
    int m_voices = 4;
    std::array<float, 2> m_feedbackState{};
    Biquad m_hp, m_lp;
    std::array<std::array<float, 2>, 2> m_hpState{}, m_lpState{};
    float m_lowCut = -1.0f;
    bool m_started = false;
    int m_mode = Chorus;
    float m_mix = 0, m_depth = 0, m_feedback = 0, m_spread = 0, m_rateHz = 0, m_focus = 0.6f, m_fade = 1;
    float m_warm = 1.0f;       // how far the sound into VocalFocus has faded up, 0 to 1
    bool m_isolating = false;  // VocalFocus is running
    bool m_listen = false;
};

} // namespace dsp
