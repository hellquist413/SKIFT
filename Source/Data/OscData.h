#pragma once
#include <JuceHeader.h>
#include <array>
#include "WavetableBank.h"
#include "SampleBank.h"

enum class OscType
{
    Analog = 1,
    FM,
    Noise,
    Wavetable,
    Sub,
    Sample
};

enum class NoiseType
{
    White = 0,
    Pink,
    Brown,
    Violet,
    TapeHiss,
    VinylCrackle,
    DigitalLfsr,
    SampleAndHold,
    Metallic,
    WindAir,
    count
};

enum class SubShape
{
    PureSine = 0,
    WarmTri,
    SubSquare,
    SatSine,
    OctaveSine,
    FifthSub,
    SawSub,
    PunchSine,
    count
};

enum class WaveType
{
    Sine = 0,
    Saw,
    Square,
    PWM,
    Triangle
};

class OscData
{
public:
    void prepareToPlay(const juce::dsp::ProcessSpec& spec);

    void setOscType(OscType newType);

    void setWaveType(WaveType wave);

    void setNoiseType(int typeIndex) noexcept { noiseType = static_cast<NoiseType>(juce::jlimit(0, (int) NoiseType::count - 1, typeIndex)); }
    static juce::StringArray getNoiseTypeNames()
    {
        return { "White", "Pink", "Brown", "Violet", "Tape Hiss", "Vinyl Crackle", "Digital LFSR", "Sample & Hold", "Metallic", "Wind / Air" };
    }

    void setSubParams(int shapeIndex, float drive) noexcept
    {
        subShape = static_cast<SubShape>(juce::jlimit(0, (int) SubShape::count - 1, shapeIndex));
        subDrive = juce::jlimit(0.0f, 1.0f, drive);
    }
    static juce::StringArray getSubShapeNames()
    {
        return { "Pure Sine", "Warm Tri", "Sub Square", "Sat Sine", "Octave Sine", "Fifth Sub", "Saw Sub", "Punch Sine" };
    }

    // The plugin instance's custom files (none: the custom choice plays the first factory sample)
    void setCustomSamples(const SampleBank::CustomSamples* samples) noexcept { customSamples = samples; }
    std::shared_ptr<const SampleBank::SampleBuffer> currentSample() const
    {
        return customSamples != nullptr ? customSamples->getSample(oscSlotIndex, sampleIndex)
                                        : SampleBank::getInstance().getFactorySample(sampleIndex);
    }

    void setSampleParams(int oscSlot, int idx, bool loop, float startNorm, bool reverse) noexcept
    {
        oscSlotIndex = juce::jlimit(0, SampleBank::numOscSlots - 1, oscSlot);
        sampleIndex = juce::jlimit(0, SampleBank::numChoices - 1, idx);
        sampleLoop = loop;
        sampleStartNorm = juce::jlimit(0.0f, 0.95f, startNorm);
        sampleReverse = reverse;
    }

    void setWavetableParams(int tableIndex, float pos, WavetableBank::WarpMode warpMode, float warpAmount) noexcept;

    void setFrequency(float freqHz);

    void setFmParams(float depth, float freq);
    // FM modulator tuning. Choice 0 keeps the modulator at the fixed FM FRQ in Hz; the others lock it
    // to the note at that ratio (FM FRQ then detunes it in Hz, and FM AMT becomes the modulation index).
    static juce::StringArray getFmRatioNames() { return { "Fixed Hz", "0.5x", "1x", "1.5x", "2x", "3x", "4x", "5x", "7x", "9x" }; }
    void setFmRatioChoice(int choice) noexcept
    {
        static constexpr std::array<float, 10> ratios { 0.0f, 0.5f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f, 5.0f, 7.0f, 9.0f };
        fmRatio = ratios[(size_t) juce::jlimit(0, 9, choice)];
    }
    void setPWMWidth(float width) { pwmWidth = juce::jlimit(0.01f, 0.99f, width); }
    void setStereoWidth(float width);
    void setPitch(float semitones);
    void setPhaseDegrees(float degrees);
    void setPhaseRandom(float amount);
    void setUnisonVoices(int voices);
    // Voice count for each entry of the OSC<n>_UNISON_VOICES choice list (append-only)
    static int unisonVoicesForChoice(int choice) noexcept
    {
        static constexpr std::array<int, 14> counts { 1, 2, 3, 4, 5, 6, 7, 8, 12, 16, 24, 32, 48, 64 };
        return counts[(size_t) juce::jlimit(0, (int) counts.size() - 1, choice)];
    }
    void setUnisonDetune(float cents);
    void setSyncRatio(float ratio);
    void noteOn();

    // Per-sample modulation-matrix offsets for the remaining knobs, each -1..1 of the knob's range.
    // Any pointer may be null.
    struct KnobModBuffers
    {
        const float* pwm { nullptr };
        const float* fmFreq { nullptr };
        const float* fmDepth { nullptr };
        const float* spread { nullptr };
        const float* detune { nullptr };
        const float* phase { nullptr };
    };
    // RAND is read once in noteOn(), so its modulation offset (-1..1) has to be set before that call
    void setPhaseRandomModulation(float offset) noexcept { phaseRandomMod = offset; }

    void getNextAudioBlock(juce::dsp::AudioBlock<float>& block,
                           const float* baseFrequenciesHz = nullptr,
                           const float* pwmModulation = nullptr,
                           const float* wtPosModulation = nullptr,
                           const float* wtWarpModulation = nullptr,
                           const float* oscPitchModSemitones = nullptr,
                           const KnobModBuffers* knobMod = nullptr);

private:
    static constexpr int maxUnisonVoices = 64;

    static float polyBlep(double phase, double phaseDelta) noexcept;
    static bool advancePhase(double& phase, double phaseDelta) noexcept;
    float renderAnalogSample(double phase, double phaseDelta, float pulseWidth) const noexcept;
    float renderSubSample(double phase, double phaseDelta, float punch) const noexcept;
    std::pair<float, float> renderNoiseSample(float pitchHz, float width) noexcept;
    float clampFrequency(float frequencyHz) const noexcept;

    juce::Random noiseGen;
    juce::Random rightNoiseGen;

    // --- State ---
    OscType oscType { OscType::Analog };
    WaveType waveType = WaveType::Sine;
    NoiseType noiseType { NoiseType::White };
    SubShape subShape { SubShape::PureSine };
    float subDrive { 0.15f };
    float subPunchEnv { 0.0f };

    // Noise generator DSP states
    std::array<float, 7> pinkL {}, pinkR {};
    float brownL { 0.0f }, brownR { 0.0f };
    float prevWhiteL { 0.0f }, prevWhiteR { 0.0f };
    float tapeLpL { 0.0f }, tapeLpR { 0.0f }, tapeHpL { 0.0f }, tapeHpR { 0.0f };
    float vinylPopL { 0.0f }, vinylPopR { 0.0f };
    uint32_t lfsrL { 0x5A3Cu }, lfsrR { 0x3C95u };
    double shPhase { 0.0 };
    float shHoldL { 0.0f }, shHoldR { 0.0f };
    std::array<double, 6> metalPhases {};
    float windLpL { 0.0f }, windLpR { 0.0f }, windBpL { 0.0f }, windBpR { 0.0f };

    // Sample generator state
    int oscSlotIndex { 0 };
    const SampleBank::CustomSamples* customSamples { nullptr };
    int sampleIndex { 0 };
    bool sampleLoop { false };
    float sampleStartNorm { 0.0f };
    bool sampleReverse { false };
    std::array<double, maxUnisonVoices> samplePlayheads {};
    std::array<bool, maxUnisonVoices> sampleFinished {};

    int wavetableIndex { 0 };
    float wavetablePos { 0.0f };
    WavetableBank::WarpMode wavetableWarpMode { WavetableBank::WarpMode::off };
    float wavetableWarpAmount { 0.0f };

    float baseFreqHz { 440.0f };
    float fmDepth = 0.0f;
    float fmFrequencyHz = 0.0f;
    float fmRatio { 0.0f };   // 0 = fixed frequency
    float pwmWidth { 0.8f };
    float stereoWidth { 0.0f };
    float pitchSemitones { 0.0f };
    float phaseOffset { 0.0f };
    float phaseRandom { 0.0f };
    float unisonDetuneCents { 0.0f };
    float syncRatio { 1.0f };
    int unisonVoices { 1 };
    float phaseRandomMod { 0.0f };

    double sampleRate { 44100.0 };
    std::array<double, maxUnisonVoices> oscillatorPhases {};
    std::array<double, maxUnisonVoices> masterPhases {};
    double fmPhase { 0.0 };
};
