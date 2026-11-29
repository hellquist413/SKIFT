#pragma once

#include <JuceHeader.h>
#include <array>
#include <cmath>
#include <vector>

class MultiFilter final
{
public:
    // Legacy indices 0..2 MUST remain LP / BP / HP for 100% preset backward compatibility!
    enum class Model
    {
        lpClean = 0,
        bpClean,
        hpClean,
        ladderLp,
        acidLp,
        fatLp,
        notch,
        peak,
        lpNotch,
        combPos,
        combNeg,
        formant,
        phaser4P,
        allpass,
        gritLp,       // clipping two-stage low-pass: the resonance screams and distorts
        gritHp,
        twinPeak,     // two resonant peaks, FAT sets how far apart
        ladderHp,     // the ladder's poles mixed into a high-pass / band-pass
        ladderBp,
        screamLp,       // Sallen-Key screaming diode-clipped low-pass
        smoothLp,        // smooth 12 dB state-variable low-pass with mid focus
        subZeroLp,    // steep low-pass with clean parallel sub-bass bypass
        silkLp,       // creamy dual-stage low-pass with even-harmonic air sheen
        screamBp,       // Sallen-Key diode-clipped screaming band-pass
        vocalBp,      // dual-formant talking band-pass
        wideBand,     // variable-bandwidth cascaded HP -> LP band-pass
        resoMorphBp,  // continuous BP -> LP -> HP morphing filter (FAT morphs, 0 = BP)
        screamHp,       // Sallen-Key resonant high-pass with sub thump
        acidHp,       // diode-saturated squelchy acid high-pass
        airShelfHp,   // musical high-pass + resonant air boost shelf
        vowelAeiou,   // crisp 4-band choir/robot A-E-I-O-U vowel morpher
        diffuserComb, // dual detuned comb + allpass smear resonator
        tripleNotch,  // 3 harmonically spaced moving notches (neuro/reese)
        hpPeak,       // high-pass with offset resonant peak above cutoff
        ringFilter,   // cutoff-tuned sine ring modulator + resonant LP/BP
        bitCrushLp,   // cutoff-coupled sample/bit crusher into warm LP
        phaser8P,     // lush 8-pole allpass phaser (4 deep notches)
        count
    };

    static constexpr int modelCount = (int) Model::count;

    static juce::StringArray getModelNames();
    static void populateGroupedComboBox(juce::ComboBox& box);
    static std::unique_ptr<juce::ParameterAttachment> attachGroupedComboBox(
        juce::AudioProcessorValueTreeState& apvts,
        const juce::String& paramId,
        juce::ComboBox& box,
        std::function<void()> onValueChanged = nullptr);

    void prepare(const juce::dsp::ProcessSpec& spec);
    void reset() noexcept;

    // Slope choices in parameter order (append-only, so saved 12 / 24 dB values keep their meaning)
    static juce::StringArray getSlopeNames() { return { "12 dB", "24 dB", "6 dB", "18 dB", "36 dB", "48 dB" }; }
    static int polesForSlopeChoice(int slopeChoice) noexcept
    {
        static constexpr std::array<int, 6> poles { 2, 4, 1, 3, 6, 8 };
        return poles[(size_t) juce::jlimit(0, 5, slopeChoice)];
    }

    void setModel(Model newModel, int slopeChoice) noexcept;
    void setParameters(float cutoffHz, float resonance, float driveDb, float fatAmount) noexcept;

    float processSample(int channel, float input) noexcept;

    // Accurate visual magnitude response in dB for the OLED graph
    static float computeVisualResponseDb(Model model,
                                         int slopeChoice,
                                         float cutoffHz,
                                         float resonance,
                                         float fatAmount,
                                         float freqHz) noexcept;

private:
    static constexpr int maxChannels = 2;
    static constexpr int combBufferSize = 4096;
    static constexpr int combBufferMask = combBufferSize - 1;

    struct SvfState
    {
        float ic1eq { 0.0f };
        float ic2eq { 0.0f };
        void reset() noexcept { ic1eq = 0.0f; ic2eq = 0.0f; }
    };

    struct SvfOut
    {
        float lp, bp, hp;
    };

    static SvfOut processSvfStage(SvfState& st, float v0, float g, float k) noexcept;

    // Top of the RES range for the clean LP / BP / HP models. Up to `screamStart` the knob is the
    // filter's Q as it always was; above it the first stage's Q is multiplied until the stage rings
    // on its own, and its states and output run into a soft clipper (0 = off, 1 = knob at maximum).
    static constexpr float screamStart = 5.0f;
    static constexpr float screamEnd = 8.0f;
    static float screamAmount(float resonance) noexcept
    {
        return juce::jlimit(0.0f, 1.0f, (resonance - screamStart) / (screamEnd - screamStart));
    }
    static float screamQMultiplier(float amount) noexcept { return std::pow(60.0f, std::pow(amount, 1.5f)); }
    // Linear up to `knee`, then bends towards knee + room
    static float softLimit(float x, float knee, float room) noexcept
    {
        const float magnitude = std::abs(x);
        if (magnitude <= knee)
            return x;
        return std::copysign(knee + room * std::tanh((magnitude - knee) / room), x);
    }

    struct ChannelState
    {
        SvfState svf1;
        SvfState svf2;
        SvfState svf3; // Extra stage for Formant 3rd band, LP+Notch or 36 dB
        SvfState svf4; // 48 dB
        SvfState post1, post2; // extra steepening behind the ladder models (36 / 48 dB)
        float onePole { 0.0f };  // 6 dB and 18 dB slopes
        float fbHp { 0.0f };     // high-pass inside the acid ladder's resonance loop
        std::array<float, 4> ladder {};
        std::array<float, 8> apState {};
        float phaserFeedback { 0.0f };
        float fatLowState { 0.0f };
        float subLpState { 0.0f };
        float skState1 { 0.0f };
        float skState2 { 0.0f };
        float ringPhase { 0.0f };
        float crushHold { 0.0f };
        float crushPhase { 0.0f };
        std::array<float, combBufferSize> combDelay {};
        int combWrite { 0 };
        float combLp { 0.0f };

        void reset() noexcept
        {
            svf1.reset();
            svf2.reset();
            svf3.reset();
            svf4.reset();
            post1.reset();
            post2.reset();
            onePole = 0.0f;
            fbHp = 0.0f;
            ladder.fill(0.0f);
            apState.fill(0.0f);
            phaserFeedback = 0.0f;
            fatLowState = 0.0f;
            subLpState = 0.0f;
            skState1 = 0.0f;
            skState2 = 0.0f;
            ringPhase = 0.0f;
            crushHold = 0.0f;
            crushPhase = 0.0f;
            combDelay.fill(0.0f);
            combWrite = 0;
            combLp = 0.0f;
        }
    };

    float onePoleLowpass(float& state, float input) const noexcept;
    float applyPostStages(ChannelState& st, float input) const noexcept;

    double sampleRate { 44100.0 };
    Model model { Model::lpClean };
    int poles { 2 };          // 1, 2, 3, 4, 6 or 8 (6 dB per pole)
    int svfStages { 1 };      // resonant 2-pole stages used by the clean models
    bool slope24dB { false }; // poles >= 4, for the models that only come in two flavours

    float cutoffHz { 1000.0f };
    float resonance { 1.0f };
    float driveDb { 0.0f };
    float fat { 0.0f };

    // Cached coefficients updated in setParameters()
    float svfG { 0.1f };
    float svfG2x { 0.05f };     // same cutoff at twice the sample rate
    float svfGTwin { 0.2f };    // Twin Peak: the upper peak's frequency
    float svfK { 1.0f };
    float svfKStage { 1.0f };
    float svfKFirst { 1.0f };   // first clean stage: carries the extra resonance at the top of the range
    float scream { 0.0f };      // screamAmount() of the current resonance
    float driveGain { 1.0f };
    float driveNorm { 1.0f };
    float driveMix { 0.0f };
    float fatShelfCoeff { 0.02f };

    std::array<ChannelState, maxChannels> channels {};
};
