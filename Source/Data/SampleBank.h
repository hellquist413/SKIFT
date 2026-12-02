#pragma once
#include <JuceHeader.h>
#include <algorithm>
#include <array>
#include <map>
#include <utility>
#include <cmath>
#include <memory>
#include <vector>

// The 12 built-in procedural character samples, and per plugin instance 3 custom user-loaded slots (one per oscillator).
class SampleBank
{
public:
    static constexpr int numFactorySamples = 12;
    static constexpr int customSampleIndex = numFactorySamples;
    static constexpr int numChoices = numFactorySamples + 1;
    static constexpr int numOscSlots = 3;

    struct SampleBuffer
    {
        juce::String name;
        juce::String filePath;
        double sampleRate { 44100.0 };
        std::vector<float> left;
        std::vector<float> right;
        bool defaultLoop { false };

        int getNumSamples() const noexcept { return (int) left.size(); }
    };

    static bool isSupportedAudioFile(const juce::File& file)
    {
        const auto ext = file.getFileExtension().toLowerCase();
        return ext == ".wav" || ext == ".wave" || ext == ".aif" || ext == ".aiff"
            || ext == ".aifc" || ext == ".flac" || ext == ".mp3" || ext == ".ogg"
            || ext == ".m4a" || ext == ".caf";
    }

    static SampleBank& getInstance()
    {
        static SampleBank instance;
        return instance;
    }

    static juce::StringArray getSampleNames()
    {
        return {
            "Analog Kick", "Click Attack", "Vinyl Dust", "Wood Pluck",
            "Glass Bell",  "Tribal Tom",   "Metal Ping", "Choir Ah",
            "Bowed String","Acid Zap",     "Breath Flute","Sub Drone",
            "Custom File"
        };
    }

    // A factory sample (an index past them, such as the custom slot, gives the first)
    std::shared_ptr<const SampleBuffer> getFactorySample(int sampleIndex) const
    {
        return factorySamples[(size_t) juce::jlimit(0, numFactorySamples - 1, sampleIndex)];
    }

    // The custom files of one plugin instance, one slot per oscillator. Each processor owns one and
    // registers it under its parameter tree, so its voices and its editor find it and two instances in a
    // session keep their own files. Loading happens on the message thread; the audio thread only reads.
    class CustomSamples
    {
    public:
        // The sample an oscillator plays: its custom file when the custom choice has one, else a factory sample
        std::shared_ptr<const SampleBuffer> getSample(int oscIndex, int sampleIndex) const
        {
            if (sampleIndex == customSampleIndex && juce::isPositiveAndBelow(oscIndex, numOscSlots))
            {
                const juce::SpinLock::ScopedLockType sl(lock);
                if (const auto& slot = slots[(size_t) oscIndex]; slot != nullptr && slot->getNumSamples() > 0)
                    return slot;
            }
            return getInstance().getFactorySample(sampleIndex);
        }

        bool hasSample(int oscIndex) const
        {
            const auto slot = get(oscIndex);
            return slot != nullptr && slot->getNumSamples() > 0;
        }

        juce::String getName(int oscIndex) const
        {
            const auto slot = get(oscIndex);
            return slot != nullptr ? slot->name : juce::String();
        }

        // The file to save with the session: the loaded one, or one that could not be found when the session
        // was opened (kept, so a drive that is not plugged in does not lose the file from the session)
        juce::String getPath(int oscIndex) const
        {
            const auto slot = get(oscIndex);
            if (slot != nullptr)
                return slot->filePath;
            return juce::isPositiveAndBelow(oscIndex, numOscSlots) ? missingPaths[(size_t) oscIndex] : juce::String();
        }

        // Clears the slot but remembers the file the session asked for
        void setMissing(int oscIndex, const juce::String& path)
        {
            clear(oscIndex);
            if (juce::isPositiveAndBelow(oscIndex, numOscSlots))
                missingPaths[(size_t) oscIndex] = path;
        }

        bool loadFile(int oscIndex, const juce::File& file)
        {
            if (! juce::isPositiveAndBelow(oscIndex, numOscSlots))
                return false;
            auto buffer = readFile(file);
            if (buffer == nullptr)
                return false;
            replace(oscIndex, std::move(buffer));
            missingPaths[(size_t) oscIndex] = {};
            return true;
        }

        void clear(int oscIndex)
        {
            if (juce::isPositiveAndBelow(oscIndex, numOscSlots))
            {
                replace(oscIndex, nullptr);
                missingPaths[(size_t) oscIndex] = {};
            }
        }

    private:
        std::shared_ptr<const SampleBuffer> get(int oscIndex) const
        {
            if (! juce::isPositiveAndBelow(oscIndex, numOscSlots))
                return {};
            const juce::SpinLock::ScopedLockType sl(lock);
            return slots[(size_t) oscIndex];
        }

        // The old buffer is kept until no voice holds it any more, so it is never freed on the audio thread
        void replace(int oscIndex, std::shared_ptr<const SampleBuffer> buffer)
        {
            std::shared_ptr<const SampleBuffer> old;
            {
                const juce::SpinLock::ScopedLockType sl(lock);
                old = std::exchange(slots[(size_t) oscIndex], std::move(buffer));
            }
            retired.erase(std::remove_if(retired.begin(), retired.end(),
                                         [](const auto& b) { return b.use_count() == 1; }),
                          retired.end());
            if (old != nullptr)
                retired.push_back(std::move(old));
        }

        mutable juce::SpinLock lock;
        std::array<std::shared_ptr<const SampleBuffer>, numOscSlots> slots;
        std::vector<std::shared_ptr<const SampleBuffer>> retired;   // message thread only
        std::array<juce::String, numOscSlots> missingPaths;          // message thread only
    };

    // Finding an instance's custom samples by its parameter tree (message thread)
    static void registerCustomSamples(const void* owner, CustomSamples* samples)
    {
        const juce::ScopedLock sl(registryLock());
        if (samples != nullptr)
            registry()[owner] = samples;
        else
            registry().erase(owner);
    }

    static CustomSamples* customSamplesFor(const void* owner)
    {
        const juce::ScopedLock sl(registryLock());
        const auto found = registry().find(owner);
        return found != registry().end() ? found->second : nullptr;
    }

    // Reads an audio file into a sample: at most 12 seconds, peak-normalised; nullptr if it cannot be read
    static std::shared_ptr<const SampleBuffer> readFile(const juce::File& file)
    {
        if (! file.existsAsFile() || ! isSupportedAudioFile(file))
            return {};

        juce::AudioFormatManager fm;
        fm.registerBasicFormats();
        std::unique_ptr<juce::AudioFormatReader> reader(fm.createReaderFor(file));
        if (reader == nullptr || reader->lengthInSamples <= 0)
            return {};

        // Cap custom sample length at 12 seconds to keep memory bounded and responsive
        const double fileRate = reader->sampleRate > 1000.0 ? reader->sampleRate : 44100.0;
        const int maxSamples = juce::jmax(1, (int) (juce::jmin(fileRate, 384000.0) * 12.0));
        // Both arguments as juce::int64, without naming the type in jmin<>: on Linux that also instantiates
        // juce_dsp's SIMD jmin for long long, which does not exist there, and the build fails
        const int numSamples = (int) juce::jmin(reader->lengthInSamples, (juce::int64) maxSamples);
        const int numCh = juce::jlimit(1, 2, (int) reader->numChannels);

        juce::AudioBuffer<float> tmp(numCh, numSamples);
        if (! reader->read(&tmp, 0, numSamples, 0, true, numCh > 1))
            return {};

        auto buf = std::make_shared<SampleBuffer>();
        buf->name = file.getFileNameWithoutExtension();
        buf->filePath = file.getFullPathName();
        buf->sampleRate = fileRate;
        buf->left.resize((size_t) numSamples);
        buf->right.resize((size_t) numSamples);

        float peak = 0.0001f;
        const float* srcL = tmp.getReadPointer(0);
        const float* srcR = tmp.getReadPointer(numCh > 1 ? 1 : 0);
        for (int i = 0; i < numSamples; ++i)
        {
            const float l = std::isfinite(srcL[i]) ? srcL[i] : 0.0f;
            const float r = std::isfinite(srcR[i]) ? srcR[i] : 0.0f;
            peak = juce::jmax(peak, juce::jmax(std::abs(l), std::abs(r)));
            buf->left[(size_t) i] = l;
            buf->right[(size_t) i] = r;
        }
        const float norm = peak > 0.01f ? (0.94f / peak) : 1.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            buf->left[(size_t) i] *= norm;
            buf->right[(size_t) i] *= norm;
        }
        return buf;
    }

private:
    SampleBank()
    {
        buildFactorySamples();
    }

    void buildFactorySamples()
    {
        constexpr double sr = 44100.0;
        constexpr double twoPi = juce::MathConstants<double>::twoPi;
        constexpr double c3Hz = 261.6255653005986; // Root pitch MIDI 60

        const auto normalizeAndFade = [](SampleBuffer& b, bool loopable)
        {
            const int n = b.getNumSamples();
            if (n <= 0) return;
            float peak = 0.0001f;
            for (int i = 0; i < n; ++i)
                peak = juce::jmax(peak, juce::jmax(std::abs(b.left[(size_t) i]), std::abs(b.right[(size_t) i])));
            const float g = 0.92f / peak;
            for (int i = 0; i < n; ++i)
            {
                b.left[(size_t) i] *= g;
                b.right[(size_t) i] *= g;
            }
            if (! loopable)
            {
                const int fadeOut = juce::jmin(256, n / 8);
                for (int i = 0; i < fadeOut; ++i)
                {
                    const float w = 1.0f - (float) i / (float) fadeOut;
                    b.left[(size_t) (n - 1 - i)] *= w;
                    b.right[(size_t) (n - 1 - i)] *= w;
                }
            }
            else
            {
                // Seamless loop-end crossfade over 1024 samples
                const int xf = juce::jmin(1024, n / 6);
                for (int i = 0; i < xf; ++i)
                {
                    const float t = (float) i / (float) xf;
                    const int tailIdx = n - xf + i;
                    b.left[(size_t) tailIdx]  = b.left[(size_t) tailIdx]  * (1.0f - t) + b.left[(size_t) i]  * t;
                    b.right[(size_t) tailIdx] = b.right[(size_t) tailIdx] * (1.0f - t) + b.right[(size_t) i] * t;
                }
            }
            b.defaultLoop = loopable;
        };

        const auto names = getSampleNames();
        for (int idx = 0; idx < numFactorySamples; ++idx)
        {
            auto buf = std::make_shared<SampleBuffer>();
            buf->name = names[idx];
            buf->sampleRate = sr;
            juce::Random rng(1001 + idx * 7919);

            int n = (int) (sr * 0.6);
            bool loopable = false;

            if (idx == 0) // Analog Kick (0.38s)
            {
                n = (int) (sr * 0.38);
                buf->left.resize((size_t) n); buf->right.resize((size_t) n);
                double ph = 0.0;
                for (int i = 0; i < n; ++i)
                {
                    const double t = (double) i / sr;
                    const double hz = 48.0 + 180.0 * std::exp(-t * 36.0);
                    ph += twoPi * hz / sr;
                    const double env = std::exp(-t * 9.5);
                    const double click = std::exp(-t * 280.0) * (rng.nextDouble() * 0.4 + std::sin(twoPi * 1600.0 * t) * 0.6);
                    const float s = (float) std::tanh((std::sin(ph) * env + click * 0.45) * 1.65);
                    buf->left[(size_t) i] = buf->right[(size_t) i] = s;
                }
            }
            else if (idx == 1) // Click Attack (0.045s)
            {
                n = (int) (sr * 0.045);
                buf->left.resize((size_t) n); buf->right.resize((size_t) n);
                for (int i = 0; i < n; ++i)
                {
                    const double t = (double) i / sr;
                    const double env = std::exp(-t * 140.0);
                    const float sL = (float) ((std::sin(twoPi * 2400.0 * t) * 0.5 + std::sin(twoPi * 5100.0 * t) * 0.3 + (rng.nextDouble() * 2.0 - 1.0) * 0.45) * env);
                    const float sR = (float) ((std::sin(twoPi * 2460.0 * t) * 0.5 + std::sin(twoPi * 4980.0 * t) * 0.3 + (rng.nextDouble() * 2.0 - 1.0) * 0.45) * env);
                    buf->left[(size_t) i] = sL; buf->right[(size_t) i] = sR;
                }
            }
            else if (idx == 2) // Vinyl Dust (1.5s loopable)
            {
                n = (int) (sr * 1.5); loopable = true;
                buf->left.resize((size_t) n); buf->right.resize((size_t) n);
                float lpL = 0.0f, lpR = 0.0f, popL = 0.0f, popR = 0.0f;
                for (int i = 0; i < n; ++i)
                {
                    lpL += 0.16f * ((rng.nextFloat() * 2.0f - 1.0f) * 0.24f - lpL);
                    lpR += 0.16f * ((rng.nextFloat() * 2.0f - 1.0f) * 0.24f - lpR);
                    if (rng.nextFloat() < 0.0014f) popL = (rng.nextFloat() * 2.0f - 1.0f) * 1.2f;
                    if (rng.nextFloat() < 0.0014f) popR = (rng.nextFloat() * 2.0f - 1.0f) * 1.2f;
                    popL *= 0.84f; popR *= 0.84f;
                    buf->left[(size_t) i] = lpL + popL;
                    buf->right[(size_t) i] = lpR + popR;
                }
            }
            else if (idx == 3) // Wood Pluck (0.65s, pitched to C3)
            {
                n = (int) (sr * 0.65);
                buf->left.resize((size_t) n); buf->right.resize((size_t) n);
                for (int i = 0; i < n; ++i)
                {
                    const double t = (double) i / sr;
                    const double s1 = std::sin(twoPi * c3Hz * t) * std::exp(-t * 6.5);
                    const double s2 = std::sin(twoPi * c3Hz * 3.92 * t) * 0.45 * std::exp(-t * 18.0);
                    const double s3 = std::sin(twoPi * c3Hz * 9.15 * t) * 0.22 * std::exp(-t * 42.0);
                    const double mallet = (rng.nextDouble() * 2.0 - 1.0) * 0.35 * std::exp(-t * 180.0);
                    buf->left[(size_t) i]  = (float) (s1 + s2 + s3 + mallet);
                    buf->right[(size_t) i] = (float) (s1 + s2 * 0.92 + s3 * 1.08 + mallet * 0.85);
                }
            }
            else if (idx == 4) // Glass Bell (1.2s, pitched to C3)
            {
                n = (int) (sr * 1.2);
                buf->left.resize((size_t) n); buf->right.resize((size_t) n);
                static constexpr double ratios[5] { 1.0, 2.756, 5.404, 8.933, 11.3 };
                static constexpr double decays[5] { 2.4, 3.8, 5.5, 8.2, 11.0 };
                for (int i = 0; i < n; ++i)
                {
                    const double t = (double) i / sr;
                    double l = 0.0, r = 0.0;
                    for (int h = 0; h < 5; ++h)
                    {
                        const double amp = std::exp(-t * decays[h]) / (1.0 + (double) h * 0.65);
                        l += std::sin(twoPi * c3Hz * ratios[h] * t) * amp;
                        r += std::sin(twoPi * (c3Hz * ratios[h] + (double) h * 0.8) * t) * amp;
                    }
                    buf->left[(size_t) i] = (float) l; buf->right[(size_t) i] = (float) r;
                }
            }
            else if (idx == 5) // Tribal Tom (0.55s)
            {
                n = (int) (sr * 0.55);
                buf->left.resize((size_t) n); buf->right.resize((size_t) n);
                double ph1 = 0.0, ph2 = 0.0;
                for (int i = 0; i < n; ++i)
                {
                    const double t = (double) i / sr;
                    const double hz = c3Hz * 0.5 * (1.0 + 0.65 * std::exp(-t * 24.0));
                    ph1 += twoPi * hz / sr;
                    ph2 += twoPi * hz * 1.59 / sr;
                    const double skin = (rng.nextDouble() * 2.0 - 1.0) * 0.25 * std::exp(-t * 95.0);
                    const float s = (float) std::tanh((std::sin(ph1) * std::exp(-t * 6.8) + std::sin(ph2) * 0.35 * std::exp(-t * 14.0) + skin) * 1.3);
                    buf->left[(size_t) i] = s;
                    buf->right[(size_t) i] = (float) (s * 0.96 + skin * 0.25);
                }
            }
            else if (idx == 6) // Metal Ping (0.75s)
            {
                n = (int) (sr * 0.75);
                buf->left.resize((size_t) n); buf->right.resize((size_t) n);
                for (int i = 0; i < n; ++i)
                {
                    const double t = (double) i / sr;
                    const double fm = std::sin(twoPi * c3Hz * 3.14159 * t) * 4.2 * std::exp(-t * 11.0);
                    const double sL = std::sin(twoPi * c3Hz * 2.0 * t + fm) * std::exp(-t * 4.8);
                    const double sR = std::sin(twoPi * (c3Hz * 2.0 + 2.2) * t + fm * 0.94) * std::exp(-t * 4.8);
                    buf->left[(size_t) i] = (float) sL; buf->right[(size_t) i] = (float) sR;
                }
            }
            else if (idx == 7) // Choir Ah (1.5s loopable, pitched to C3)
            {
                n = (int) (sr * 1.5); loopable = true;
                buf->left.resize((size_t) n); buf->right.resize((size_t) n);
                // Additive formant harmonics peaking near 700 Hz, 1150 Hz, 2600 Hz
                for (int i = 0; i < n; ++i)
                {
                    const double t = (double) i / sr;
                    double l = 0.0, r = 0.0;
                    for (int h = 1; h <= 14; ++h)
                    {
                        const double f = c3Hz * (double) h;
                        const double form = std::exp(-std::pow((f - 720.0) / 220.0, 2.0))
                                          + 0.75 * std::exp(-std::pow((f - 1220.0) / 260.0, 2.0))
                                          + 0.35 * std::exp(-std::pow((f - 2600.0) / 420.0, 2.0))
                                          + 0.14 / (double) h;
                        const double vib = std::sin(twoPi * (4.8 + (double) (h % 3) * 0.4) * t) * 0.004;
                        l += std::sin(twoPi * f * (1.0 + vib) * t + (double) h * 0.7) * form;
                        r += std::sin(twoPi * f * (1.0 - vib) * t + (double) h * 1.9) * form;
                    }
                    buf->left[(size_t) i] = (float) l; buf->right[(size_t) i] = (float) r;
                }
            }
            else if (idx == 8) // Bowed String (1.5s loopable, pitched to C3)
            {
                n = (int) (sr * 1.5); loopable = true;
                buf->left.resize((size_t) n); buf->right.resize((size_t) n);
                for (int i = 0; i < n; ++i)
                {
                    const double t = (double) i / sr;
                    double l = 0.0, r = 0.0;
                    for (int h = 1; h <= 12; ++h)
                    {
                        const double amp = 1.0 / std::pow((double) h, 0.92);
                        const double detL = 1.0 + 0.0025 * std::sin(twoPi * 5.2 * t + (double) h);
                        const double detR = 1.0 - 0.0028 * std::sin(twoPi * 4.9 * t + (double) h * 1.3);
                        l += std::sin(twoPi * c3Hz * (double) h * detL * t + (double) h * 0.4) * amp;
                        r += std::sin(twoPi * c3Hz * (double) h * detR * t + (double) h * 1.6) * amp;
                    }
                    buf->left[(size_t) i] = (float) l; buf->right[(size_t) i] = (float) r;
                }
            }
            else if (idx == 9) // Acid Zap (0.28s)
            {
                n = (int) (sr * 0.28);
                buf->left.resize((size_t) n); buf->right.resize((size_t) n);
                double ph = 0.0;
                for (int i = 0; i < n; ++i)
                {
                    const double t = (double) i / sr;
                    const double hz = 95.0 + 2600.0 * std::exp(-t * 26.0);
                    ph += twoPi * hz / sr;
                    const double env = std::exp(-t * 11.0);
                    const float s = (float) std::tanh((std::sin(ph) + 0.4 * std::sin(ph * 2.0)) * env * 1.8);
                    buf->left[(size_t) i] = buf->right[(size_t) i] = s;
                }
            }
            else if (idx == 10) // Breath Flute (1.0s, pitched to C3)
            {
                n = (int) (sr * 1.0);
                buf->left.resize((size_t) n); buf->right.resize((size_t) n);
                float bpL = 0.0f, bpR = 0.0f;
                for (int i = 0; i < n; ++i)
                {
                    const double t = (double) i / sr;
                    const double att = 1.0 - std::exp(-t * 28.0);
                    const double dec = std::exp(-t * 2.2);
                    const double tone = (std::sin(twoPi * c3Hz * t) + 0.28 * std::sin(twoPi * c3Hz * 2.0 * t)) * att * dec;
                    const float airEnv = (float) (std::exp(-t * 14.0) * 0.55 + 0.10 * dec);
                    bpL += 0.25f * ((rng.nextFloat() * 2.0f - 1.0f) - bpL);
                    bpR += 0.25f * ((rng.nextFloat() * 2.0f - 1.0f) - bpR);
                    buf->left[(size_t) i]  = (float) tone + bpL * airEnv;
                    buf->right[(size_t) i] = (float) tone + bpR * airEnv;
                }
            }
            else // 11: Sub Drone (1.5s loopable, pitched to C3)
            {
                n = (int) (sr * 1.5); loopable = true;
                buf->left.resize((size_t) n); buf->right.resize((size_t) n);
                for (int i = 0; i < n; ++i)
                {
                    const double t = (double) i / sr;
                    const double l = std::sin(twoPi * c3Hz * 0.5 * t) * 0.75
                                   + std::sin(twoPi * (c3Hz + 0.6) * t) * 0.25
                                   + std::sin(twoPi * (c3Hz * 1.5 - 0.4) * t) * 0.16;
                    const double r = std::sin(twoPi * c3Hz * 0.5 * t) * 0.75
                                   + std::sin(twoPi * (c3Hz - 0.6) * t) * 0.25
                                   + std::sin(twoPi * (c3Hz * 1.5 + 0.4) * t) * 0.16;
                    buf->left[(size_t) i] = (float) std::tanh(l * 1.35);
                    buf->right[(size_t) i] = (float) std::tanh(r * 1.35);
                }
            }

            normalizeAndFade(*buf, loopable);
            factorySamples[(size_t) idx] = std::move(buf);
        }
    }

    static std::map<const void*, CustomSamples*>& registry()
    {
        static std::map<const void*, CustomSamples*> map;
        return map;
    }

    static juce::CriticalSection& registryLock()
    {
        static juce::CriticalSection lock;
        return lock;
    }

    std::array<std::shared_ptr<const SampleBuffer>, numFactorySamples> factorySamples;
};
