#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace dsp {

// Picks the singer out of a finished stereo mix, as far as that can be done
// as the sound plays, with no trained model and nothing heard ahead.
//
// About 190 times a second it takes the last 21 ms of both channels apart
// into frequency slices about 47 Hz wide (a short-time Fourier transform)
// and keeps the centre of the mix in each slice only as far as it sounds
// like the lead voice:
//
// - Centred: how much of the slice's middle is a sound exactly as loud on
//   both sides, against everything else, from each slice's power on each
//   side and what the sides share, averaged over about 20 ms. Lead vocals
//   are mixed dead centre; guitars, keys and backing parts are panned
//   partway or apart, and a stereo reverb differs between the sides. A
//   slice the voice shares with a guitar keeps the voice's part of it, by
//   power (a Wiener gain), rather than the whole slice whenever the voice
//   happens to be the louder.
// - Steady: holding a tone, as a voice does, rather than bursting in or
//   spreading evenly across neighbouring frequencies, as a snare or a
//   hi-hat does. A slice's middle level over the last 37 ms, against the
//   average of its neighbours now (harmonic/percussive separation); and a
//   slice that jumps above that level, a drum landing on a held note, is
//   brought back down to it.
// - In the singing range: from about 200 Hz to 9 kHz, so the bass, the
//   kick and a drum's low body are left out entirely.
//
// Focus, from 0 to 1, sets how strict the first two tests are. The kept
// slices are put back together into sound. What comes out is mostly the
// voice, never cleanly: a centred instrument holding notes in the voice's
// range gets through, and a voice mixed off centre or drenched in stereo
// effects is partly lost.
//
// The result is the voice from latency() samples ago, 21 ms at 48 kHz. Its
// tables and buffers are made once, in the constructor; next() and the
// frames it runs never allocate, lock or wait, so it can run in PipeWire's
// audio thread.
class VocalFocus {
public:
    static constexpr int kHistory = 7;  // frames the steadiness test looks back over
    static constexpr int kSpan = 6;     // slices either side the spreading test looks across

    explicit VocalFocus(double sampleRate) {
        const double rate = sampleRate > 0 ? sampleRate : 48000.0;
        // The largest power of two in 23.5 ms, for the transform: 1024
        // samples at 44.1 and 48 kHz.
        m_size = 256;
        while (double(m_size) * 2.0 <= 0.0235 * rate && m_size < 8192)
            m_size *= 2;
        m_hop = m_size / 4;
        m_bins = m_size / 2 + 1;
        m_mask = m_size - 1;

        // The square root of a Hann window, applied on the way in and on the
        // way out: overlapped by a quarter, the two add up to a constant.
        m_window.resize(m_size);
        for (std::size_t n = 0; n < m_size; ++n)
            m_window[n] = float(std::sqrt(0.5 - 0.5 * std::cos(2.0 * kPi * double(n) / double(m_size))));
        double sum = 0.0;
        for (std::size_t n = 0; n < m_size; n += m_hop)
            sum += double(m_window[n]) * double(m_window[n]);
        m_scale = float(1.0 / sum);

        m_cos.resize(m_size / 2);
        m_sin.resize(m_size / 2);
        for (std::size_t k = 0; k < m_size / 2; ++k) {
            m_cos[k] = float(std::cos(2.0 * kPi * double(k) / double(m_size)));
            m_sin[k] = float(-std::sin(2.0 * kPi * double(k) / double(m_size)));
        }
        int bits = 0;
        while ((std::size_t(1) << bits) < m_size)
            ++bits;
        m_reverse.resize(m_size);
        for (std::size_t i = 0; i < m_size; ++i) {
            std::size_t r = 0;
            for (int b = 0; b < bits; ++b)
                if (i & (std::size_t(1) << b))
                    r |= std::size_t(1) << (bits - 1 - b);
            m_reverse[i] = r;
        }

        m_band.resize(m_bins);
        for (std::size_t k = 0; k < m_bins; ++k) {
            const double f = double(k) * rate / double(m_size);
            m_band[k] = smooth(float((f - 150.0) / 100.0)) * (1.0f - smooth(float((f - 7000.0) / 4000.0)));
        }
        // How fast the averages behind the centred test follow, about 20 ms.
        m_follow = float(1.0 - std::exp(-double(m_hop) / (0.02 * rate)));

        for (auto *buffer : {&m_inL, &m_inR, &m_acc, &m_out, &m_re, &m_im})
            buffer->assign(m_size, 0.0f);
        for (auto *buffer : {&m_midRe, &m_midIm, &m_magnitude, &m_gain, &m_powerL, &m_powerR, &m_shared})
            buffer->assign(m_bins, 0.0f);
        m_sum.assign(m_bins + 1, 0.0f);
        m_history.assign(std::size_t(kHistory) * m_bins, 0.0f);
        reset();
    }

    // How far behind the input the voice comes out, in samples.
    int latency() const { return int(m_size); }

    void reset() {
        for (auto *buffer : {&m_inL, &m_inR, &m_acc, &m_out, &m_history, &m_powerL, &m_powerR, &m_shared})
            std::fill(buffer->begin(), buffer->end(), 0.0f);
        m_time = 0;
        m_count = 0;
        m_historyAt = 0;
    }

    // Takes the next stereo sample in, and gives the voice from latency()
    // samples before it.
    float next(float left, float right, float focus) {
        m_inL[m_time & m_mask] = left;
        m_inR[m_time & m_mask] = right;
        if (++m_count == m_hop) {
            m_count = 0;
            frame(std::clamp(focus, 0.0f, 1.0f));
        }
        // Each frame completes the hop of samples a whole window behind it,
        // and a frame comes every hop: the sample latency() ago is ready.
        const float out = m_out[(m_time - m_size) & m_mask];
        ++m_time;
        return out;
    }

private:
    static constexpr double kPi = 3.14159265358979323846;

    static float smooth(float x) {
        x = std::clamp(x, 0.0f, 1.0f);
        return x * x * (3.0f - 2.0f * x);
    }

    void frame(float focus) {
        const std::size_t start = m_time + 1 - m_size; // the window's first sample
        float *re = m_re.data(), *im = m_im.data();

        // Both channels in one transform: left as the real part, right as the
        // imaginary, in the bit-reversed order the transform works in.
        for (std::size_t n = 0; n < m_size; ++n) {
            const std::size_t at = (start + n) & m_mask, to = m_reverse[n];
            re[to] = m_inL[at] * m_window[n];
            im[to] = m_inR[at] * m_window[n];
        }
        transform<false>(re, im);

        const float follow = m_follow;
        for (std::size_t k = 0; k < m_bins; ++k) {
            // Untangled: L = (Z(k) + Z*(N-k)) / 2, R = -i (Z(k) - Z*(N-k)) / 2.
            const std::size_t j = (m_size - k) & m_mask;
            const float zr = re[k], zi = im[k], cr = re[j], ci = -im[j];
            const float lr = 0.5f * (zr + cr), li = 0.5f * (zi + ci);
            const float rr = 0.5f * (zi - ci), ri = -0.5f * (zr - cr);
            // Averages dying away in silence are flushed to zero before
            // they reach denormal numbers, which are many times slower.
            const float pl = m_powerL[k] + (lr * lr + li * li - m_powerL[k]) * follow;
            const float pr = m_powerR[k] + (rr * rr + ri * ri - m_powerR[k]) * follow;
            const float shared = m_shared[k] + (lr * rr + li * ri - m_shared[k]) * follow;
            m_powerL[k] = pl < 1e-30f ? 0.0f : pl;
            m_powerR[k] = pr < 1e-30f ? 0.0f : pr;
            m_shared[k] = std::fabs(shared) < 1e-30f ? 0.0f : shared;
            const float mr = 0.5f * (lr + rr), mi = 0.5f * (li + ri);
            m_midRe[k] = mr;
            m_midIm[k] = mi;
            m_magnitude[k] = std::sqrt(mr * mr + mi * mi);
        }
        std::copy(m_magnitude.begin(), m_magnitude.end(), m_history.begin() + std::ptrdiff_t(m_historyAt * m_bins));
        m_historyAt = (m_historyAt + 1) % kHistory;
        m_sum[0] = 0.0f;
        for (std::size_t k = 0; k < m_bins; ++k)
            m_sum[k + 1] = m_sum[k] + m_magnitude[k];

        // Stricter with focus: the sides count for more against the centre,
        // and the neighbours for more against a steady tone.
        const float sides = 1.0f + 7.0f * focus, stands = 0.3f + 0.7f * focus;
        for (std::size_t k = 0; k < m_bins; ++k) {
            // Outside the singing range, more than half the slices, nothing
            // passes whatever the tests say.
            if (m_band[k] <= 0.0f) {
                m_gain[k] = 0.0f;
                continue;
            }
            // The centre's power. Sounds that differ between the sides, two
            // guitars or a reverb, leave it as what the sides share. One
            // sound panned partway is in both sides too, louder in one: with
            // the centre C, and that sound at x on the left and y on the
            // right, the left's power is C + x, the right's C + y, and what
            // they share C + sqrt(xy), which gives C. The smaller of the two
            // holds in either case. A slice the same on both sides is
            // centre alone.
            const double pl = m_powerL[k], pr = m_powerR[k], shared = std::max(m_shared[k], 0.0f);
            const double apart = pl + pr - 2.0 * shared;
            double centre = shared;
            if (apart > 1e-3 * (pl + pr))
                centre = std::min(shared, std::max(pl * pr - shared * shared, 0.0) / apart);
            // Everything else in the middle of the mix, against it.
            const double others = std::max(0.25 * (pl + pr + 2.0 * shared) - centre, 0.0);
            const float centred = float(centre / (centre + double(sides) * others + 1e-30));

            float past[kHistory];
            for (int h = 0; h < kHistory; ++h)
                past[h] = m_history[std::size_t(h) * m_bins + k];
            std::nth_element(past, past + kHistory / 2, past + kHistory);
            // Steady means as loud now as it has mostly been: a sound dying
            // away, like a snare's tail, was louder a moment ago, and only
            // counts at what is left of it.
            const float now = m_magnitude[k], steady = past[kHistory / 2], held = std::min(steady, now);
            const std::size_t low = k >= std::size_t(kSpan) ? k - kSpan : 0, high = std::min(m_bins - 1, k + kSpan);
            // Noise sits at about its neighbours' average; a held harmonic
            // stands two to five times above it.
            const float around = (m_sum[high + 1] - m_sum[low]) / float(high - low + 1);
            const float tonal = smooth((held - stands * around) / (around + 1e-12f));
            // A hit landing on a held note: the slice jumps above its steady
            // level, and is brought back down to it, keeping the note.
            const float settled = now > steady ? steady / now : 1.0f;

            m_gain[k] = m_band[k] * centred * tonal * (settled * (1.0f - focus) + settled * settled * focus);
        }

        // A note fills two to four neighbouring slices; the edges of one
        // that passes keep at least half of it, so neither the note nor its
        // edges flicker. Then the centre of the mix where it passed,
        // mirrored into the spectrum of a real signal.
        const std::size_t half = m_size / 2;
        for (std::size_t k = 0; k < m_bins; ++k) {
            const float next = std::max(m_gain[k ? k - 1 : k], m_gain[std::min(k + 1, m_bins - 1)]);
            const float g = std::max(m_gain[k], 0.5f * next);
            const float yr = g * m_midRe[k], yi = g * m_midIm[k];
            re[m_reverse[k]] = yr;
            im[m_reverse[k]] = yi;
            if (k > 0 && k < half) {
                re[m_reverse[m_size - k]] = yr;
                im[m_reverse[m_size - k]] = -yi;
            }
        }
        transform<true>(re, im);

        // Overlap-add; the first hop of the window now has every frame that
        // covers it, and is done.
        for (std::size_t n = 0; n < m_size; ++n)
            m_acc[(start + n) & m_mask] += re[n] * m_window[n] * m_scale;
        for (std::size_t n = 0; n < m_hop; ++n) {
            const std::size_t at = (start + n) & m_mask;
            m_out[at] = m_acc[at];
            m_acc[at] = 0.0f;
        }
    }

    // An in-place radix-2 Fourier transform of input in bit-reversed order.
    // Complex arithmetic by hand: std::complex's multiply checks for
    // infinities on every call. The first two passes turn by nothing and by
    // a quarter turn, and are done without multiplying.
    template <bool inverse>
    void transform(float *re, float *im) const {
        for (std::size_t i = 0; i < m_size; i += 4) {
            const float ar = re[i] + re[i + 1], ai = im[i] + im[i + 1];
            const float br = re[i] - re[i + 1], bi = im[i] - im[i + 1];
            const float cr = re[i + 2] + re[i + 3], ci = im[i + 2] + im[i + 3];
            // The odd difference turned a quarter: by -i forwards, +i back.
            const float dr = inverse ? -(im[i + 2] - im[i + 3]) : im[i + 2] - im[i + 3];
            const float di = inverse ? re[i + 2] - re[i + 3] : -(re[i + 2] - re[i + 3]);
            re[i] = ar + cr;
            im[i] = ai + ci;
            re[i + 2] = ar - cr;
            im[i + 2] = ai - ci;
            re[i + 1] = br + dr;
            im[i + 1] = bi + di;
            re[i + 3] = br - dr;
            im[i + 3] = bi - di;
        }
        for (std::size_t length = 8; length <= m_size; length <<= 1) {
            const std::size_t half = length / 2, step = m_size / length;
            for (std::size_t i = 0; i < m_size; i += length)
                for (std::size_t j = 0; j < half; ++j) {
                    const float wr = m_cos[j * step], wi = inverse ? -m_sin[j * step] : m_sin[j * step];
                    const std::size_t a = i + j, b = a + half;
                    const float vr = re[b] * wr - im[b] * wi, vi = re[b] * wi + im[b] * wr;
                    re[b] = re[a] - vr;
                    im[b] = im[a] - vi;
                    re[a] += vr;
                    im[a] += vi;
                }
        }
        if (inverse) {
            const float scale = 1.0f / float(m_size);
            for (std::size_t n = 0; n < m_size; ++n)
                re[n] *= scale;
        }
    }

    std::size_t m_size = 1024, m_hop = 256, m_bins = 513, m_mask = 1023;
    float m_scale = 0.5f, m_follow = 0.2f;
    std::vector<float> m_window, m_cos, m_sin, m_band;
    std::vector<std::size_t> m_reverse;
    std::vector<float> m_inL, m_inR, m_acc, m_out, m_re, m_im;
    std::vector<float> m_midRe, m_midIm, m_magnitude, m_gain, m_sum, m_history;
    // Each slice's power on the left and on the right, and what the two
    // share, averaged.
    std::vector<float> m_powerL, m_powerR, m_shared;
    std::size_t m_time = 0, m_count = 0, m_historyAt = 0;
};

} // namespace dsp
