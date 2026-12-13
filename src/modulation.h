#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace dsp {

// Chorus, flanger and vibrato: one stereo effect built on a delay line whose
// length a slow oscillator sweeps, which bends the pitch of the delayed copy
// a little up and down.
//
// - Chorus mixes three such copies, each with its own delay and speed, over
//   the original, the way several players never quite agree. Only what is
//   above the low cut goes through it, so the bass and kick stay solid.
// - Flanger sweeps one very short delay and feeds it back into itself: the
//   moving comb of notches that sounds like a jet passing.
// - Vibrato is the swept copy alone, so the pitch itself wavers.
//
// It runs inside PipeWire's audio thread (through the LADSPA plugin in
// ladspa/), so process() never allocates, locks or waits: everything is
// allocated when it is made. Changes to the settings glide over about 30 ms
// rather than jump, and a change of mode fades the effect out and back in,
// so neither clicks. With the mix at zero it passes the sound through
// untouched, sample for sample.
class Modulation {
public:
    enum Mode { Chorus = 0, Flanger = 1, Vibrato = 2 };

    struct Settings {
        int mode = Chorus;
        float rate = 0.6f;      // the sweep, in Hz
        float depth = 0.5f;     // how far it sweeps, 0 to 1
        float mix = 0.5f;       // how much of the effect, 0 to 1
        float feedback = 0.5f;  // the flanger's resonance, 0 to 0.85
        float spread = 0.7f;    // how far apart the two sides sweep, 0 to 1
        float lowCut = 200.0f;  // Hz; below it chorus and flanger leave the sound alone
    };

    static constexpr int kVoices = 3;
    static constexpr double kMaxDelay = 0.032; // seconds, the longest any mode reaches

    explicit Modulation(double sampleRate)
        : m_rate(sampleRate > 0 ? sampleRate : 48000.0),
          m_smooth(float(1.0 - std::exp(-1.0 / (0.03 * m_rate)))),
          m_fadeStep(float(1.0 / (0.012 * m_rate))), m_period(1.0 / m_rate) {
        std::size_t need = std::size_t(std::ceil(kMaxDelay * m_rate)) + 8, size = 1;
        while (size < need)
            size <<= 1;
        m_mask = size - 1;
        for (auto &line : m_lines)
            line.assign(size, 0.0f);
        reset();
    }

    // Silence in the delay line, and the oscillators back where they start.
    void reset() {
        for (auto &line : m_lines)
            std::fill(line.begin(), line.end(), 0.0f);
        m_write = 0;
        for (int v = 0; v < kVoices; ++v)
            m_phase[v] = double(v) / kVoices;
        m_feedbackState = {0, 0};
        m_hp = {};
        m_started = false;
    }

    // In and out may be the same buffers.
    void process(const float *inL, const float *inR, float *outL, float *outR, unsigned long frames,
                 const Settings &target) {
        const int mode = std::clamp(target.mode, 0, 2);
        const float mix = clean(target.mix, 0.0f, 0.0f, 1.0f);
        const float depth = clean(target.depth, 0.5f, 0.0f, 1.0f);
        const float feedback = clean(target.feedback, 0.5f, 0.0f, 0.85f);
        const float spread = clean(target.spread, 0.7f, 0.0f, 1.0f);
        const float rate = clean(target.rate, 0.6f, 0.01f, 10.0f);
        setLowCut(clean(target.lowCut, 200.0f, 10.0f, 2000.0f));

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
            m_fade = 1.0f;
        }

        // Off and settled: the sound as it came. The delay line still keeps
        // up, so turning the effect on doesn't play back old sound.
        if (mix <= 0.0f && m_mix < 1e-5f && mode == m_mode && m_fade >= 1.0f) {
            m_mix = 0.0f;
            m_feedbackState = {0, 0};
            for (unsigned long i = 0; i < frames; ++i) {
                const float l = inL[i], r = inR[i];
                m_lines[0][m_write] = l;
                m_lines[1][m_write] = r;
                m_write = (m_write + 1) & m_mask;
                outL[i] = l;
                outR[i] = r;
            }
            return;
        }

        static constexpr double kVoiceSpeed[kVoices] = {1.0, 0.83, 1.19};
        static constexpr float kVoiceDelay[kVoices] = {0.0105f, 0.0155f, 0.0205f};
        const float sr = float(m_rate), smooth = m_smooth, fadeStep = m_fadeStep;
        const std::size_t sizeMask = m_mask;
        const double period = m_period;

        // The state lives in locals for the block. The loop stores floats
        // into the delay lines, and as members the compiler would have to
        // assume each store might change them, reloading every one of them
        // every sample; as locals they stay in registers.
        float sMix = m_mix, sDepth = m_depth, sFeedback = m_feedback, sSpread = m_spread, sRate = m_rateHz;
        float fade = m_fade;
        int current = m_mode;
        double phase[kVoices] = {m_phase[0], m_phase[1], m_phase[2]};
        float held[2] = {m_feedbackState[0], m_feedbackState[1]};
        float hp[2][2] = {{m_hp[0][0], m_hp[0][1]}, {m_hp[1][0], m_hp[1][1]}};
        const float b0 = m_b0, b1 = m_b1, b2 = m_b2, a1 = m_a1, a2 = m_a2;
        float *lines[2] = {m_lines[0].data(), m_lines[1].data()};
        std::size_t write = m_write;

        for (unsigned long i = 0; i < frames; ++i) {
            sMix += (mix - sMix) * smooth;
            sDepth += (depth - sDepth) * smooth;
            sFeedback += (feedback - sFeedback) * smooth;
            sSpread += (spread - sSpread) * smooth;
            sRate += (rate - sRate) * smooth;

            // A new mode waits for the old one to fade out, then fades in.
            if (mode != current) {
                fade -= fadeStep;
                if (fade <= 0.0f) {
                    fade = 0.0f;
                    current = mode;
                    held[0] = held[1] = 0.0f;
                    hp[0][0] = hp[0][1] = hp[1][0] = hp[1][1] = 0.0f;
                }
            } else if (fade < 1.0f) {
                fade = std::min(1.0f, fade + fadeStep);
            }

            const double step = double(sRate) * period;
            for (int v = 0; v < kVoices; ++v) {
                phase[v] += step * kVoiceSpeed[v];
                if (phase[v] >= 1.0)
                    phase[v] -= 1.0;
            }

            const float in[2] = {inL[i], inR[i]};
            float out[2];
            const float amount = sMix * fade;
            for (int side = 0; side < 2; ++side) {
                // The right side runs up to half a cycle behind the left.
                const double offset = side ? 0.5 * sSpread : 0.0;
                float *line = lines[side];
                const bool flanger = current == Flanger;
                line[write] = in[side] + (flanger ? sFeedback * held[side] : 0.0f);

                float wet = 0.0f;
                if (current == Chorus) {
                    for (int v = 0; v < kVoices; ++v) {
                        const float swing = 0.005f * sDepth * sine(phase[v] + offset);
                        wet += read(line, write, sizeMask, (kVoiceDelay[v] + swing) * sr);
                    }
                    wet *= 0.45f;
                } else if (flanger) {
                    // From a third of a millisecond to about five.
                    const float sweep = 0.5f + 0.5f * sine(phase[0] + offset);
                    wet = read(line, write, sizeMask, (0.0003f + 0.0045f * sDepth * sweep) * sr);
                    held[side] = std::fabs(wet) < 1e-15f ? 0.0f : wet;
                    // Resonance piles up as the feedback rises; keep its
                    // peaks near the level of the sound.
                    wet *= std::min(1.0f, 1.5f * (1.0f - sFeedback));
                } else {
                    const float sweep = 0.5f + 0.5f * sine(phase[0] + offset);
                    wet = read(line, write, sizeMask, (0.002f + 0.003f * sDepth * sweep) * sr);
                }

                if (current == Vibrato) {
                    out[side] = in[side] + amount * (wet - in[side]);
                } else {
                    // A Butterworth high-pass (the Audio EQ Cookbook's), on
                    // the effect only.
                    float *z = hp[side];
                    const float y = b0 * wet + z[0];
                    z[0] = b1 * wet - a1 * y + z[1];
                    z[1] = b2 * wet - a2 * y;
                    out[side] = in[side] + amount * y;
                }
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
        m_fade = fade;
        m_mode = current;
        for (int v = 0; v < kVoices; ++v)
            m_phase[v] = phase[v];
        m_feedbackState = {held[0], held[1]};
        // Flushed once a block: a filter ringing down into denormal numbers
        // would slow every sample after it.
        for (int side = 0; side < 2; ++side)
            for (int k = 0; k < 2; ++k)
                m_hp[side][k] = std::fabs(hp[side][k]) < 1e-20f ? 0.0f : hp[side][k];
        m_write = write;
    }

private:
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

    // The high-pass's coefficients, from the Audio EQ Cookbook.
    void setLowCut(float frequency) {
        if (std::fabs(frequency - m_lowCut) < 0.5f)
            return;
        m_lowCut = frequency;
        const double w0 = 2.0 * 3.14159265358979323846 * std::min<double>(frequency, 0.45 * m_rate) / m_rate;
        const double alpha = std::sin(w0) / (2.0 * 0.7071067811865476), c = std::cos(w0), a0 = 1.0 + alpha;
        m_b0 = float((1.0 + c) / 2.0 / a0);
        m_b1 = float(-(1.0 + c) / a0);
        m_b2 = m_b0;
        m_a1 = float(-2.0 * c / a0);
        m_a2 = float((1.0 - alpha) / a0);
    }

    double m_rate;
    float m_smooth;
    float m_fadeStep;
    double m_period;
    std::array<std::vector<float>, 2> m_lines;
    std::size_t m_mask = 0;
    std::size_t m_write = 0;
    double m_phase[kVoices] = {};
    std::array<float, 2> m_feedbackState{};
    std::array<std::array<float, 2>, 2> m_hp{};
    float m_lowCut = -1.0f;
    float m_b0 = 1, m_b1 = 0, m_b2 = 0, m_a1 = 0, m_a2 = 0;
    bool m_started = false;
    int m_mode = Chorus;
    float m_mix = 0, m_depth = 0, m_feedback = 0, m_spread = 0, m_rateHz = 0, m_fade = 1;
};

} // namespace dsp
