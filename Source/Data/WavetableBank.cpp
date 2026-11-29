#include "WavetableBank.h"
#include <functional>
#include <algorithm>
#include <cmath>

namespace
{
constexpr float twoPiF = juce::MathConstants<float>::twoPi;
constexpr double twoPiD = juce::MathConstants<double>::twoPi;

inline double wrapPhase01(double p) noexcept
{
    p -= std::floor(p);
    return p < 0.0 ? p + 1.0 : p;
}
}

const WavetableBank& WavetableBank::getInstance()
{
    static const WavetableBank instance;
    return instance;
}

juce::StringArray WavetableBank::getTableNames()
{
    return {
        "Basic Shapes",
        "Analog Morph",
        "PWM & Sync",
        "Acid Resonant",
        "Formant Vowel",
        "Monster Growl",
        "Digital Glass",
        "FM Spectral",
        "Supersaw Stack",
        "Organ Drawbar",
        "Sub Harmonic",
        "Metal Chaos",
        "Comb Saw",
        "Hollow Reed",
        "Growl Phase",
        "Formant Sweep",
        "Sync Window",
        "Closing Saw",
        "Bell Partials",
        "Fold Sine"
    };
}

juce::StringArray WavetableBank::getWarpModeNames()
{
    return {
        "Off",
        "Sync",
        "Bend +",
        "Bend -",
        "Bend +/-",
        "PWM",
        "Asym",
        "Flip",
        "Mirror",
        "Quantize",
        "Fold"
    };
}

WavetableBank::WavetableBank()
    : tables((size_t) numTables)
{
    buildAllTables();
}

void WavetableBank::normaliseFrame(Frame& frame) noexcept
{
    double mean = 0.0;
    for (float s : frame)
        mean += (double) s;
    mean /= (double) tableSize;

    float peak = 0.0f;
    for (float& s : frame)
    {
        s -= (float) mean;
        peak = juce::jmax(peak, std::abs(s));
    }

    if (peak > 1.0e-5f)
    {
        const float scale = 0.96f / peak;
        for (float& s : frame)
            s *= scale;
    }
}

void WavetableBank::buildAllTables()
{
    std::array<float, tableSize> sinLut {};
    for (int i = 0; i < tableSize; ++i)
        sinLut[(size_t) i] = std::sin(twoPiF * (float) i / (float) tableSize);

    const auto lookupSin = [&sinLut](int harmonic, int sampleIndex) noexcept -> float
    {
        return sinLut[(size_t) ((harmonic * sampleIndex) & tableMask)];
    };

    const auto lookupCos = [&sinLut](int harmonic, int sampleIndex) noexcept -> float
    {
        return sinLut[(size_t) (((harmonic * sampleIndex) + tableSize / 4) & tableMask)];
    };

    // 0: Basic Shapes (Sine -> Triangle -> Saw -> Square -> Narrow Pulse)
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[0][(size_t) f];
        const float pos = (float) f / (float) (numFrames - 1) * 4.0f;
        const int seg = juce::jlimit(0, 3, (int) pos);
        const float frac = pos - (float) seg;

        for (int i = 0; i < tableSize; ++i)
        {
            const float p = (float) i / (float) tableSize;
            const float sine = sinLut[(size_t) i];

            // Band-limited triangle, saw, square, pulse (24 harmonics)
            float tri = 0.0f;
            float saw = 0.0f;
            float sqr = 0.0f;
            float pls = 0.0f;
            constexpr float pulseDuty = 0.16f;

            for (int h = 1; h <= 24; ++h)
            {
                const float invH = 1.0f / (float) h;
                const float sh = lookupSin(h, i);
                saw += (h % 2 == 1 ? 1.0f : -1.0f) * sh * invH;
                if (h % 2 == 1)
                {
                    sqr += sh * invH;
                    const float sign = ((h / 2) % 2 == 0) ? 1.0f : -1.0f;
                    tri += sign * sh * (invH * invH);
                }
                const float dutySin = std::sin(juce::MathConstants<float>::pi * (float) h * pulseDuty);
                pls += dutySin * lookupCos(h, i) * invH;
            }
            tri *= 0.81f;
            saw *= 0.63f;
            sqr *= 0.78f;
            pls *= 1.1f;

            float a = sine, b = tri;
            if (seg == 1) { a = tri; b = saw; }
            else if (seg == 2) { a = saw; b = sqr; }
            else if (seg == 3) { a = sqr; b = pls; }
            frame[(size_t) i] = a + (b - a) * frac;
        }
        normaliseFrame(frame);
    }

    // 1: Analog Morph (warm low-pass harmonic bloom + subtle even saturation)
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[1][(size_t) f];
        const float t = (float) f / (float) (numFrames - 1);
        const float cutoffHarm = 1.5f + t * t * 34.0f;
        const float evenMix = 0.25f + 0.75f * std::sin(t * juce::MathConstants<float>::pi);

        for (int i = 0; i < tableSize; ++i)
        {
            float sum = 0.0f;
            for (int h = 1; h <= 36; ++h)
            {
                const float rolloff = 1.0f / (1.0f + std::pow((float) h / cutoffHarm, 3.0f));
                const float parity = (h % 2 == 0) ? evenMix : 1.0f;
                sum += (parity * rolloff / std::pow((float) h, 0.85f)) * lookupSin(h, i);
            }
            frame[(size_t) i] = std::tanh(sum * (1.2f + t * 1.4f));
        }
        normaliseFrame(frame);
    }

    // 2: PWM & Sync (classic hard-sync saw sweeping harmonic ratio 1x -> 7x)
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[2][(size_t) f];
        const float t = (float) f / (float) (numFrames - 1);
        const float ratio = 1.0f + t * 6.5f;

        for (int i = 0; i < tableSize; ++i)
        {
            const float p = (float) i / (float) tableSize;
            const float win = 0.5f - 0.5f * std::cos(twoPiF * p);
            const float synced = std::fmod(p * ratio, 1.0f);
            const float saw = synced * 2.0f - 1.0f;
            const float sub = sinLut[(size_t) i];
            frame[(size_t) i] = saw * (0.35f + 0.65f * win) + sub * 0.25f;
        }
        normaliseFrame(frame);
    }

    // 3: Acid Resonant (sweeping resonant spectral peak)
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[3][(size_t) f];
        const float t = (float) f / (float) (numFrames - 1);
        const float peakHarm = 2.0f + t * 24.0f;
        const float width = 1.4f + t * 2.2f;

        for (int i = 0; i < tableSize; ++i)
        {
            float sum = 0.0f;
            for (int h = 1; h <= 36; ++h)
            {
                const float dist = ((float) h - peakHarm) / width;
                const float peak = std::exp(-0.5f * dist * dist) * 2.6f;
                const float base = ((float) h <= peakHarm + 3.0f) ? (1.0f / (float) h) : (0.18f / (float) h);
                sum += (base + peak / std::sqrt((float) h)) * lookupSin(h, i);
            }
            frame[(size_t) i] = std::tanh(sum * 0.95f);
        }
        normaliseFrame(frame);
    }

    // 4: Formant Vowel (A -> E -> I -> O -> U vocal formant peaks)
    static constexpr std::array<std::array<float, 3>, 5> vowelFormants {{
        { 4.5f, 9.5f, 18.0f },  // A
        { 3.5f, 14.0f, 20.0f }, // E
        { 2.5f, 17.0f, 24.0f }, // I
        { 3.5f, 6.5f, 17.0f },  // O
        { 2.5f, 5.0f, 15.0f }   // U
    }};
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[4][(size_t) f];
        const float pos = (float) f / (float) (numFrames - 1) * 4.0f;
        const int idx0 = juce::jlimit(0, 3, (int) pos);
        const float frac = pos - (float) idx0;

        std::array<float, 3> fmts {};
        for (int k = 0; k < 3; ++k)
            fmts[(size_t) k] = vowelFormants[(size_t) idx0][(size_t) k]
                + (vowelFormants[(size_t) (idx0 + 1)][(size_t) k]
                   - vowelFormants[(size_t) idx0][(size_t) k]) * frac;

        for (int i = 0; i < tableSize; ++i)
        {
            float sum = 0.45f * sinLut[(size_t) i];
            for (int h = 1; h <= 32; ++h)
            {
                float env = 0.0f;
                for (int k = 0; k < 3; ++k)
                {
                    const float bw = k == 0 ? 1.4f : (k == 1 ? 2.1f : 2.8f);
                    const float d = ((float) h - fmts[(size_t) k]) / bw;
                    const float gain = k == 0 ? 1.0f : (k == 1 ? 0.72f : 0.42f);
                    env += gain * std::exp(-0.5f * d * d);
                }
                sum += env * lookupSin(h, i);
            }
            frame[(size_t) i] = sum;
        }
        normaliseFrame(frame);
    }

    // 5: Monster Growl (neuro / dubstep talking comb-formant + FM bite)
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[5][(size_t) f];
        const float t = (float) f / (float) (numFrames - 1);
        const float modIdx = 0.8f + t * 5.2f;
        const float fmtA = 3.0f + t * 9.0f;
        const float fmtB = 18.0f - t * 9.0f;

        for (int i = 0; i < tableSize; ++i)
        {
            const float p = (float) i / (float) tableSize;
            const float fm = std::sin(twoPiF * p + modIdx * std::sin(twoPiF * 2.0f * p));
            float formant = 0.0f;
            for (int h = 2; h <= 28; ++h)
            {
                const float dA = ((float) h - fmtA) / 1.8f;
                const float dB = ((float) h - fmtB) / 2.2f;
                const float w = std::exp(-0.5f * dA * dA) + 0.75f * std::exp(-0.5f * dB * dB);
                formant += w * lookupSin(h, i) * ((h % 2 == 0) ? 1.0f : -0.7f);
            }
            frame[(size_t) i] = std::tanh((fm * 0.8f + formant * 0.45f) * (1.2f + t * 1.1f));
        }
        normaliseFrame(frame);
    }

    // 6: Digital Glass (crystalline sparse upper harmonics + bell ratios)
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[6][(size_t) f];
        const float t = (float) f / (float) (numFrames - 1);
        static constexpr std::array<int, 10> bellHarmonics { 1, 2, 3, 5, 7, 11, 13, 17, 23, 29 };

        for (int i = 0; i < tableSize; ++i)
        {
            float sum = sinLut[(size_t) i] * (1.0f - 0.4f * t);
            for (size_t k = 1; k < bellHarmonics.size(); ++k)
            {
                const float kf = (float) k / (float) (bellHarmonics.size() - 1);
                const float env = std::exp(-4.5f * (kf - t) * (kf - t)) * (0.25f + 0.75f * t);
                sum += (env / std::sqrt((float) bellHarmonics[k]))
                    * lookupSin(bellHarmonics[k], i);
            }
            frame[(size_t) i] = sum;
        }
        normaliseFrame(frame);
    }

    // 7: FM Spectral (evolving phase modulation carrier/modulator sweep)
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[7][(size_t) f];
        const float t = (float) f / (float) (numFrames - 1);
        const float index1 = t * 6.5f;
        const float index2 = t * t * 3.5f;

        for (int i = 0; i < tableSize; ++i)
        {
            const float p = (float) i / (float) tableSize;
            const float mod2 = std::sin(twoPiF * 3.0f * p);
            const float mod1 = std::sin(twoPiF * 2.0f * p + index2 * mod2);
            frame[(size_t) i] = std::sin(twoPiF * p + index1 * mod1);
        }
        normaliseFrame(frame);
    }

    // 8: Supersaw Stack (phase-dispersed multi-harmonic saw cluster)
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[8][(size_t) f];
        const float t = (float) f / (float) (numFrames - 1);

        for (int i = 0; i < tableSize; ++i)
        {
            const float p = (float) i / (float) tableSize;
            float sum = 0.0f;
            for (int h = 1; h <= 28; ++h)
            {
                const float phaseDisp = t * twoPiF * (0.37f * (float) h * (float) h);
                const float amp = (1.0f / (float) h) * (0.6f + 0.4f * std::cos(t * 3.14f * (float) h * 0.25f));
                sum += amp * std::sin(twoPiF * (float) h * p + phaseDisp);
            }
            frame[(size_t) i] = sum;
        }
        normaliseFrame(frame);
    }

    // 9: Organ Drawbar (classic additive drawbar registrations evolving)
    static constexpr std::array<int, 9> drawbars { 1, 2, 3, 4, 6, 8, 10, 12, 16 };
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[9][(size_t) f];
        const float t = (float) f / (float) (numFrames - 1);

        for (int i = 0; i < tableSize; ++i)
        {
            float sum = 0.0f;
            for (size_t d = 0; d < drawbars.size(); ++d)
            {
                const float df = (float) d / (float) (drawbars.size() - 1);
                const float level = 0.5f + 0.5f * std::cos(twoPiF * (df * 0.85f - t));
                const float weight = d == 0 ? 1.0f : level * (0.85f - df * 0.45f);
                sum += weight * lookupSin(drawbars[d], i);
            }
            frame[(size_t) i] = sum;
        }
        normaliseFrame(frame);
    }

    // 10: Sub Harmonic (pure fundamental -> warm 2nd/3rd/5th sub saturation)
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[10][(size_t) f];
        const float t = (float) f / (float) (numFrames - 1);

        for (int i = 0; i < tableSize; ++i)
        {
            const float s1 = lookupSin(1, i);
            const float s2 = lookupSin(2, i) * (0.55f * t);
            const float s3 = lookupSin(3, i) * (0.42f * t * t);
            const float s4 = lookupSin(4, i) * (0.22f * std::max(0.0f, t - 0.3f));
            const float s5 = lookupSin(5, i) * (0.18f * std::max(0.0f, t - 0.45f));
            frame[(size_t) i] = std::tanh((s1 + s2 + s3 + s4 + s5) * (1.0f + t * 1.2f));
        }
        normaliseFrame(frame);
    }

    // 11: Metal Chaos (ring-mod + wavefolder industrial timbre)
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[11][(size_t) f];
        const float t = (float) f / (float) (numFrames - 1);
        const float foldGain = 1.0f + t * 5.0f;

        for (int i = 0; i < tableSize; ++i)
        {
            const float p = (float) i / (float) tableSize;
            const float carrier = std::sin(twoPiF * p) + 0.5f * std::sin(twoPiF * 2.0f * p);
            const float ring = std::sin(twoPiF * (3.0f + std::floor(t * 7.0f)) * p);
            const float mixed = carrier * (1.0f - 0.65f * t) + (carrier * ring) * (0.65f * t);
            frame[(size_t) i] = std::sin(mixed * foldGain * juce::MathConstants<float>::halfPi);
        }
        normaliseFrame(frame);
    }

    // Additive tables below: a frame is a sum of harmonics with per-harmonic weights
    constexpr int maxHarmonic = 40;
    const auto buildAdditive = [&] (int table, const std::function<float(int harmonic, float t)>& weight)
    {
        for (int f = 0; f < numFrames; ++f)
        {
            auto& frame = tables[(size_t) table][(size_t) f];
            const float t = (float) f / (float) (numFrames - 1);
            std::array<float, maxHarmonic + 1> weights {};
            for (int h = 1; h <= maxHarmonic; ++h)
                weights[(size_t) h] = weight(h, t);

            for (int i = 0; i < tableSize; ++i)
            {
                float sum = 0.0f;
                for (int h = 1; h <= maxHarmonic; ++h)
                    sum += weights[(size_t) h] * lookupSin(h, i);
                frame[(size_t) i] = sum;
            }
            normaliseFrame(frame);
        }
    };

    // 12: Comb Saw (two saws drifting apart: the notches of a detuned pair, frozen and swept)
    buildAdditive(12, [] (int h, float t)
    {
        return std::cos(juce::MathConstants<float>::pi * (float) h * (0.02f + t * 0.48f)) / (float) h;
    });

    // 13: Hollow Reed (square that thins into a nasal, reedy tone as a peak climbs the odd harmonics)
    buildAdditive(13, [] (int h, float t)
    {
        if (h % 2 == 0)
            return 0.06f * t / (float) h;
        const float centre = 1.0f + t * 14.0f;
        const float distance = ((float) h - centre) / (2.0f + t * 2.0f);
        return (1.0f / (float) h) * (1.0f - t * 0.7f) + t * 0.9f * std::exp(-distance * distance);
    });

    // 14: Growl Phase (a sine bending its own phase harder and harder: round sub up to a rasping bass)
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[14][(size_t) f];
        const float t = (float) f / (float) (numFrames - 1);
        const float index = t * t * 7.0f;

        for (int i = 0; i < tableSize; ++i)
        {
            const float p = (float) i / (float) tableSize;
            const float bend = std::sin(twoPiF * p) + 0.5f * t * std::sin(twoPiF * 2.0f * p);
            frame[(size_t) i] = std::tanh(std::sin(twoPiF * p + index * bend) * (1.0f + t * 1.5f));
        }
        normaliseFrame(frame);
    }

    // 15: Formant Sweep (saw with one strong vocal peak travelling from the 2nd to the 30th harmonic)
    buildAdditive(15, [] (int h, float t)
    {
        const float centre = 2.0f + t * 28.0f;
        const float distance = ((float) h - centre) / (1.5f + t * 2.5f);
        return 0.35f / (float) h + std::exp(-distance * distance) * (h == 1 ? 0.5f : 1.0f);
    });

    // 16: Sync Window (a slave sine running 1x to 9x through a window that closes each cycle without a click)
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[16][(size_t) f];
        const float t = (float) f / (float) (numFrames - 1);
        const float ratio = 1.0f + t * 8.0f;

        for (int i = 0; i < tableSize; ++i)
        {
            const float p = (float) i / (float) tableSize;
            const float window = 0.5f + 0.5f * std::cos(juce::MathConstants<float>::pi * p);
            frame[(size_t) i] = std::sin(twoPiF * ratio * p) * window * window;
        }
        normaliseFrame(frame);
    }

    // 17: Closing Saw (full saw whose top rolls off towards a sine: a filter sweep without a filter)
    buildAdditive(17, [] (int h, float t)
    {
        const float cutoff = 40.0f * std::pow(1.0f / 40.0f, t);   // 40th harmonic down to the fundamental
        const float over = juce::jmax(0.0f, (float) h - cutoff);
        return (h % 2 == 1 ? 1.0f : -1.0f) / (float) h * std::exp(-over * over * 0.35f);
    });

    // 18: Bell Partials (sparse, wide-spaced partials that trade places: chime to dark gong)
    buildAdditive(18, [] (int h, float t)
    {
        static constexpr std::array<int, 8> partials { 1, 3, 4, 7, 11, 15, 22, 31 };
        for (size_t index = 0; index < partials.size(); ++index)
            if (partials[index] == h)
            {
                const float phase = (float) index / (float) (partials.size() - 1);
                const float level = 0.5f + 0.5f * std::cos(twoPiF * (phase * 0.75f - t));
                return (index == 0 ? 1.0f : level) / (1.0f + (float) index * 0.35f);
            }
        return 0.0f;
    });

    // 19: Fold Sine (one sine pushed through a wavefolder: pure tone to dense, buzzing folds)
    for (int f = 0; f < numFrames; ++f)
    {
        auto& frame = tables[19][(size_t) f];
        const float t = (float) f / (float) (numFrames - 1);
        const float gain = 1.0f + t * t * 9.0f;

        for (int i = 0; i < tableSize; ++i)
            frame[(size_t) i] = std::sin(sinLut[(size_t) i] * gain * juce::MathConstants<float>::halfPi);
        normaliseFrame(frame);
    }
}

double WavetableBank::applyPhaseWarp(double phase01, WarpMode mode, float amount) noexcept
{
    const double p = wrapPhase01(phase01);
    const double a = (double) juce::jlimit(0.0f, 1.0f, amount);

    if (a <= 1.0e-5 || mode == WarpMode::off)
        return p;

    switch (mode)
    {
        case WarpMode::sync:
        {
            const double ratio = 1.0 + a * 7.0;
            return wrapPhase01(p * ratio);
        }

        case WarpMode::bendPlus:
        {
            const double expVal = 1.0 / (1.0 + a * 3.5);
            return std::pow(p, expVal);
        }

        case WarpMode::bendMinus:
        {
            const double expVal = 1.0 + a * 3.5;
            return std::pow(p, expVal);
        }

        case WarpMode::bendPlusMinus:
        {
            // Symmetrical S-bend around 0.5
            const double centered = p * 2.0 - 1.0;
            const double sign = centered >= 0.0 ? 1.0 : -1.0;
            const double warped = sign * std::pow(std::abs(centered), 1.0 / (1.0 + a * 3.2));
            return 0.5 * (warped + 1.0);
        }

        case WarpMode::pwm:
        {
            const double split = juce::jlimit(0.06, 0.94, 0.5 - a * 0.44);
            if (p < split)
                return 0.5 * (p / split);
            return 0.5 + 0.5 * ((p - split) / (1.0 - split));
        }

        case WarpMode::asym:
        {
            const double k = a * 0.85;
            return wrapPhase01(p + k * std::sin(twoPiD * p) / twoPiD);
        }

        case WarpMode::mirror:
        {
            // Mirror second half smoothly based on amount
            const double mirrored = p < 0.5 ? (p * 2.0) : (2.0 - p * 2.0);
            return p + (mirrored - p) * a;
        }

        case WarpMode::flip:
        case WarpMode::quantize:
        case WarpMode::fold:
        case WarpMode::off:
        default:
            return p;
    }
}

float WavetableBank::applySampleWarp(float sampleValue, double phase01, WarpMode mode, float amount) noexcept
{
    const float a = juce::jlimit(0.0f, 1.0f, amount);
    if (a <= 1.0e-5f)
        return sampleValue;

    switch (mode)
    {
        case WarpMode::flip:
        {
            const float flipPoint = 1.0f - a * 0.85f;
            return phase01 >= (double) flipPoint ? -sampleValue : sampleValue;
        }

        case WarpMode::quantize:
        {
            const float steps = juce::jmap(a, 0.0f, 1.0f, 32.0f, 2.0f);
            return std::round(sampleValue * steps) / steps;
        }

        case WarpMode::fold:
        {
            const float drive = 1.0f + a * 5.0f;
            return std::sin(sampleValue * drive * juce::MathConstants<float>::halfPi);
        }

        default:
            return sampleValue;
    }
}

float WavetableBank::sampleRawFrame(int tableIndex, int frameIndex, double phase01) const noexcept
{
    const int safeTable = juce::jlimit(0, numTables - 1, tableIndex);
    const int safeFrame = juce::jlimit(0, numFrames - 1, frameIndex);
    const auto& frame = tables[(size_t) safeTable][(size_t) safeFrame];

    const double pos = wrapPhase01(phase01) * (double) tableSize;
    const int i0 = ((int) pos) & tableMask;
    const int i1 = (i0 + 1) & tableMask;
    const float frac = (float) (pos - std::floor(pos));

    return frame[(size_t) i0] + (frame[(size_t) i1] - frame[(size_t) i0]) * frac;
}

float WavetableBank::sample(int tableIndex,
                            float framePosition,
                            double phase01,
                            WarpMode warpMode,
                            float warpAmount) const noexcept
{
    const int safeTable = juce::jlimit(0, numTables - 1, tableIndex);
    const float clampedPos = juce::jlimit(0.0f, 1.0f, framePosition);
    const float scaledFrame = clampedPos * (float) (numFrames - 1);
    const int f0 = juce::jlimit(0, numFrames - 1, (int) scaledFrame);
    const int f1 = juce::jmin(numFrames - 1, f0 + 1);
    const float frameFrac = scaledFrame - (float) f0;

    const double warpedPhase = applyPhaseWarp(phase01, warpMode, warpAmount);
    const float s0 = sampleRawFrame(safeTable, f0, warpedPhase);
    const float s1 = f1 == f0 ? s0 : sampleRawFrame(safeTable, f1, warpedPhase);
    const float morphed = s0 + (s1 - s0) * frameFrac;

    return applySampleWarp(morphed, phase01, warpMode, warpAmount);
}
