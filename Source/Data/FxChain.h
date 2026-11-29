#pragma once

#include <JuceHeader.h>
#include "MultiFilter.h"
#include "LfoData.h"
#include <array>
#include <atomic>
#include <vector>

class FxChain final
{
public:
    enum class DistortionType
    {
        softTube = 0,
        hardClip,
        foldback,
        rectify,
        bitcrush,
        tapeSat,
        fuzz,
        diode,
        sineFold,
        ampGrit,
        brightBite,
        warmDrive,
        rawStomp,
        midPush,
        valveStage,
        stepQuant,
        consoleWarm,
        metalChew,
        count
    };

    // Effect types. The rack has eight slots that each hold one effect or stay empty. Every type exists
    // twice (bank A and bank B, each a FxChain with its own parameters), so the same effect can sit in
    // two slots. A slot stores a rack id: type + bank * numEffects. Append-only: slot parameters store these.
    enum Effect
    {
        distortion = 0, chorusFx, delayFx, reverbFx,
        phaserFx, flangerFx, compressorFx, eqFx, crushFx, tremoloFx,
        emptySlot,    // index 10 has always meant "nothing in this slot"; effects added later follow it
        filterFx,
        tapeStopFx,
        stutterFx,
        granularFx,
        ringModFx,
        resonatorFx,
        pitchFx,
        transientFx,
        formantFx,
        numEffects    // size of per-effect tables; the emptySlot entry in them is unused
    };
    static constexpr bool isRealEffect(int effect) noexcept { return effect >= 0 && effect < numEffects && effect != emptySlot; }
    static constexpr int numSlots = 8;
    static constexpr int numBanks = 2;
    static constexpr int numRackIds = numEffects * numBanks;
    static constexpr int typeOfRackId(int rackId) noexcept { return rackId % numEffects; }
    static constexpr int bankOfRackId(int rackId) noexcept { return rackId / numEffects; }
    static constexpr bool isRackEffect(int rackId) noexcept
    {
        return rackId >= 0 && rackId < numRackIds && isRealEffect(typeOfRackId(rackId));
    }

    // The stateless core of the distortion, shared with the per-voice "drive before filter" routing.
    // Each type has its own gain range and curve; DistortionVoicing adds the filters and level around it.
    struct DistortionShape
    {
        DistortionType type { DistortionType::softTube };
        float drive { 0.0f }, preGain { 1.0f }, bias { 0.0f };

        // How much gain DRIVE 1 puts in front of each curve. The warm types stay in their soft range;
        // the pedal and amp types go far into clipping.
        static constexpr float maxGainFor(DistortionType t) noexcept
        {
            switch (t)
            {
                case DistortionType::softTube:    return 9.0f;
                case DistortionType::tapeSat:     return 12.0f;
                case DistortionType::warmDrive:   return 14.0f;
                case DistortionType::consoleWarm: return 7.0f;
                case DistortionType::valveStage:  return 18.0f;
                case DistortionType::midPush:     return 40.0f;
                case DistortionType::ampGrit:     return 30.0f;
                case DistortionType::rawStomp:    return 40.0f;
                case DistortionType::fuzz:        return 44.0f;
                case DistortionType::metalChew:   return 48.0f;
                default:                          return 22.0f;
            }
        }

        static DistortionShape make(int typeIndex, float driveAmount, float biasAmount) noexcept
        {
            DistortionShape shape;
            shape.type = static_cast<DistortionType>(juce::jlimit(0, (int) DistortionType::count - 1, typeIndex));
            shape.drive = juce::jlimit(0.0f, 1.0f, driveAmount);
            shape.preGain = 1.0f + shape.drive * maxGainFor(shape.type);
            shape.bias = juce::jlimit(-1.0f, 1.0f, biasAmount) * 0.6f;
            return shape;
        }

        // Smooth, slowly saturating sigmoid: rounder than tanh, so it holds its low harmonics longer
        static float soft(float x) noexcept { return x / std::sqrt(1.0f + x * x); }

        float process(float in) const noexcept
        {
            const float driven = in * preGain + bias;
            switch (type)
            {
                case DistortionType::softTube:
                {
                    // A biased triode: the offset tanh makes the second harmonic grow with level
                    constexpr float offset = 0.30f, atRest = 0.29131261f; // tanh(offset)
                    return (std::tanh(driven * 0.85f + offset) - atRest) * 1.15f;
                }
                case DistortionType::hardClip: return juce::jlimit(-0.85f, 0.85f, driven * 0.5f) / 0.85f;
                case DistortionType::foldback: return std::sin(driven * 0.7f);
                case DistortionType::rectify:  return juce::jlimit(-1.0f, 1.0f, std::abs(std::tanh(driven * 0.6f)) * 1.4f - 0.55f);
                case DistortionType::bitcrush:
                {
                    const float levels = juce::jmap(drive, 0.0f, 1.0f, 40.0f, 3.0f);
                    return std::round(juce::jlimit(-1.0f, 1.0f, (in + bias * 0.2f) * (1.0f + drive * 2.0f)) * levels) / levels;
                }
                case DistortionType::tapeSat:  return std::tanh(driven * 0.60f);
                case DistortionType::fuzz:
                {
                    // Germanium-style: the two halves saturate at different levels and slopes, with a kink
                    // at zero that keeps a sputter in the tail
                    const float x = driven * 0.50f;
                    return x >= 0.0f ? (1.0f - std::exp(-x * 1.3f))
                                     : -0.72f * (1.0f - std::exp(x * 0.80f));
                }
                case DistortionType::diode:    return driven >= 0.0f ? std::tanh(driven * 0.9f) : std::tanh(driven * 0.22f) * 0.6f;
                case DistortionType::sineFold: return std::sin(driven * 1.3f + std::sin(driven * 0.45f));
                case DistortionType::ampGrit:
                {
                    const float x = driven * 0.60f;
                    const float y = x >= 0.0f ? (x / std::sqrt(1.0f + x * x)) : (x / (1.0f - 0.95f * x));
                    return juce::jlimit(-1.0f, 1.0f, y);
                }
                case DistortionType::brightBite:
                {
                    const float x = driven * 0.85f;
                    const float sharp = x + 0.35f * drive * std::tanh(x * 1.8f);
                    const float y = sharp >= 0.0f
                        ? (2.0f / juce::MathConstants<float>::pi) * std::atan(sharp * 1.55f)
                        : std::tanh(sharp * 0.95f) * 0.92f;
                    return juce::jlimit(-1.0f, 1.0f, y);
                }
                case DistortionType::warmDrive:
                {
                    // Offset algebraic sigmoid: strong even harmonics, a knee that never turns square
                    constexpr float offset = 0.45f, atRest = 0.41036961f; // soft(offset)
                    return (soft(driven * 0.70f + offset) - atRest) * 1.05f;
                }
                case DistortionType::rawStomp:
                {
                    const float x = driven * 0.60f;
                    if (x > 0.65f)
                        return juce::jlimit(-1.0f, 1.0f, (0.65f + 0.10f * std::tanh((x - 0.65f) * 5.0f)) * 1.22f);
                    if (x < -0.82f)
                        return juce::jlimit(-1.0f, 1.0f, (-0.82f + 0.06f * std::tanh((x + 0.82f) * 6.0f)) * 1.12f);
                    return juce::jlimit(-1.0f, 1.0f, x * (x >= 0.0f ? 1.22f : 1.12f));
                }
                case DistortionType::midPush:
                {
                    // Diodes in an op-amp's feedback: a soft, nearly symmetric clip
                    constexpr float offset = 0.06f, atRest = 0.05992810f; // tanh(offset)
                    return std::tanh(driven * 0.50f + offset) - atRest;
                }
                case DistortionType::valveStage:
                {
                    const float x = driven * 0.58f + 0.18f * drive;
                    const float y = x >= 0.0f ? (1.0f - std::exp(-x * 1.15f))
                                              : (-0.90f * std::tanh(-x * 1.28f));
                    return juce::jlimit(-1.0f, 1.0f, y);
                }
                case DistortionType::stepQuant:
                {
                    const float u = juce::jlimit(-1.0f, 1.0f, (in + bias * 0.2f) * (1.0f + drive * 2.4f));
                    constexpr float mu = 12.0f;
                    constexpr float logMu = 2.56494936f; // ln(1 + mu)
                    const float comp = (u >= 0.0f ? 1.0f : -1.0f) * std::log(1.0f + mu * std::abs(u)) / logMu;
                    const float levels = juce::jmap(drive, 0.0f, 1.0f, 28.0f, 2.5f);
                    const float q = std::round(comp * levels) / levels;
                    const float expanded = (q >= 0.0f ? 1.0f : -1.0f) * (std::exp(std::abs(q) * logMu) - 1.0f) / mu;
                    return juce::jlimit(-1.0f, 1.0f, expanded);
                }
                case DistortionType::consoleWarm:
                {
                    // A transformer: gentle odd saturation plus a little bounded even bend
                    const float x = driven * 0.60f;
                    return soft(x) + 0.10f * x * x / (1.0f + x * x);
                }
                case DistortionType::metalChew:
                {
                    const float x = driven * 0.60f;
                    const float dead = 0.08f * drive;
                    const float ax = std::abs(x);
                    const float kinked = ax <= dead ? (x * 0.15f)
                                                    : ((x >= 0.0f ? 1.0f : -1.0f) * (ax - dead * 0.85f));
                    const float chewed = std::tanh(kinked * 1.45f)
                                       + 0.22f * drive * std::sin(juce::jlimit(-3.14159f, 3.14159f, kinked * 2.1f));
                    return juce::jlimit(-1.0f, 1.0f, chewed);
                }
                default: return in;
            }
        }

        bool leavesDcOffset() const noexcept
        {
            return std::abs(bias) > 0.001f
                || type == DistortionType::softTube
                || type == DistortionType::rectify
                || type == DistortionType::fuzz
                || type == DistortionType::diode
                || type == DistortionType::ampGrit
                || type == DistortionType::brightBite
                || type == DistortionType::warmDrive
                || type == DistortionType::rawStomp
                || type == DistortionType::midPush
                || type == DistortionType::valveStage
                || type == DistortionType::consoleWarm;
        }
    };

    // The tone around each distortion type's curve: an EQ in front (what the curve bites into), one
    // behind it (what is heard), a clean low path for the pedal types and a level trim, so the types
    // differ in voice but sit at a similar level. Coefficients only; the caller keeps one State per channel.
    struct DistortionVoicing
    {
        struct Section { float b0 { 1.0f }, b1 { 0.0f }, b2 { 0.0f }, a1 { 0.0f }, a2 { 0.0f }; };
        static constexpr int maxSections = 3;

        struct State
        {
            std::array<float, 2 * maxSections> pre {}, post {};
            float lows { 0.0f };
            void reset() noexcept { pre.fill(0.0f); post.fill(0.0f); lows = 0.0f; }
        };

        std::array<Section, maxSections> pre {}, post {};
        int numPre { 0 }, numPost { 0 };
        float cleanLowGain { 0.0f }, cleanLowCoeff { 0.0f };
        float makeup { 1.0f };

        static DistortionVoicing make(int typeIndex, float driveAmount, double sampleRate) noexcept;

        // Before the curve; also taps the clean low path from the unfiltered input
        float processPre(State& state, float x) const noexcept
        {
            if (cleanLowGain > 0.0f)
                state.lows += (x - state.lows) * cleanLowCoeff;
            return run(pre, numPre, state.pre, x);
        }
        // After the curve (and its DC blocker): adds the clean lows, filters, trims the level
        float processPost(State& state, float wet) const noexcept
        {
            return run(post, numPost, state.post, wet + state.lows * cleanLowGain) * makeup;
        }

    private:
        static float run(const std::array<Section, maxSections>& sections, int count,
                         std::array<float, 2 * maxSections>& z, float x) noexcept
        {
            for (int i = 0; i < count; ++i)
            {
                const auto& c = sections[(size_t) i];
                auto& z1 = z[(size_t) (2 * i)];
                auto& z2 = z[(size_t) (2 * i + 1)];
                const float y = c.b0 * x + z1;
                z1 = c.b1 * x - c.a1 * y + z2;
                z2 = c.b2 * x - c.a2 * y;
                x = y;
            }
            return x;
        }
    };

    struct Params
    {
        bool distEnable { false };
        int distType { 0 };
        float distDrive { 0.35f };
        float distMix { 0.5f };
        float distTone { 1.0f };       // post low-pass, 1 = fully open
        float distLoCutHz { 20.0f };   // pre high-pass: keeps the low end out of the shaper
        float distBias { 0.0f };       // asymmetry: adds even harmonics
        float distOutputDb { 0.0f };   // wet level trim
        float distInputDb { 0.0f };    // level into the shaper: how hard the signal hits it

        bool filterEnable { false };
        int filterType { 0 };          // index into getFilterTypeNames()
        int filterSlope { 0 };         // MultiFilter slope choice
        float filterCutoffHz { 2000.0f };
        float filterRes { 0.2f };
        float filterDriveDb { 0.0f };
        float filterFat { 0.0f };
        float filterMix { 1.0f };

        bool chorusEnable { false };
        float chorusRate { 0.8f };
        float chorusDepth { 0.35f };
        float chorusMix { 0.35f };
        int chorusMode { 0 };             // index into getChorusModeNames()
        float chorusDelayMs { 7.0f };     // centre delay of the modulated lines
        float chorusFeedback { 0.15f };   // -1.1 .. 1.1: past 100% the loop runs away into a soft clipper
        float chorusOffsetMs { 0.0f };    // extra delay on the right (+) or left (-) channel
        float chorusSmear { 0.0f };       // diffusion of the wet signal
        float chorusDetuneCents { 0.0f }; // adds a copy shifted up on the left and down on the right
        float chorusSpread { 1.0f };      // stereo spread of the modulation
        float chorusLoCutHz { 20.0f };    // filters on the wet signal only
        float chorusHiCutHz { 20000.0f };

        bool delayEnable { false };
        bool delaySync { true };
        int delayDivision { 5 }; // 1/8
        float delayTimeMs { 350.0f };
        int delayMode { 0 };              // index into getDelayModeNames()
        float delaySmear { 0.0f };        // diffusion inside the feedback loop: repeats wash out
        float delayShimmer { 0.0f };      // share of the feedback that goes round an octave up
        float delayFilterHz { 1200.0f };  // Filtered mode: resonant low-pass in the loop
        float delayFilterRes { 0.4f };
        bool delayLink { true };          // right channel follows the left time
        int delayDivisionR { 5 };
        float delayTimeMsR { 350.0f };
        float delayFeedback { 0.38f };
        bool delayPingPong { true };
        float delayMix { 0.28f };
        float delayStereo { 0.0f };       // L/R time offset (0 = both taps on the grid)
        float delayWide { 1.0f };         // mid/side width of the repeats
        float delayDetune { 0.0f };       // tape-style pitch drift on the repeats
        float delayLoCutHz { 20.0f };     // filter 1: high-pass in the feedback loop
        float delayHiCutHz { 6000.0f };   // filter 2: low-pass in the feedback loop

        bool reverbEnable { false };
        float reverbSize { 0.55f };
        float reverbDamp { 0.45f };
        float reverbWidth { 0.85f };
        float reverbMix { 0.25f };
        float reverbPreDelayMs { 0.0f };
        float reverbLoCutHz { 20.0f };    // wet-only EQ
        float reverbHiCutHz { 20000.0f };
        float reverbMod { 0.0f };         // chorus drift on the reverb input
        bool reverbPingPong { false };    // alternate the reverb input between L and R
        bool reverbFreeze { false };

        bool phaserEnable { false };
        float phaserRate { 0.5f }, phaserDepth { 0.6f }, phaserCentreHz { 1000.0f }, phaserFeedback { 0.4f }, phaserMix { 0.5f };

        bool flangerEnable { false };
        float flangerRate { 0.3f }, flangerDepth { 0.6f }, flangerFeedback { 0.5f }, flangerMix { 0.5f };

        bool compEnable { false };
        float compThresholdDb { -18.0f }, compRatio { 4.0f }, compAttackMs { 10.0f }, compReleaseMs { 120.0f }, compMix { 1.0f };

        bool eqEnable { false };
        float eqLowDb { 0.0f }, eqMidDb { 0.0f }, eqMidHz { 1000.0f }, eqHighDb { 0.0f };

        bool crushEnable { false };
        float crushBits { 8.0f }, crushRate { 0.3f }, crushMix { 1.0f };

        bool tremEnable { false };
        float tremRate { 4.0f }, tremDepth { 0.6f }, tremStereo { 0.0f }, tremShape { 0.0f };

        // Tape Stop / Vinyl
        bool tapeEnable { false };
        int tapeMode { 0 };
        float tapeSpeed { 0.45f }, tapeCurve { 0.5f }, tapeFlutter { 0.2f }, tapeMix { 1.0f };
        bool tapeTrigger { false }; // set by FX-SEQ when a step enters active state

        // Stutter: beat-synced slice repeats
        bool stutterEnable { false };
        int stutterMode { 0 };
        float stutterRate { 0.5f }, stutterGate { 0.85f }, stutterPitch { 0.0f }, stutterFeedback { 0.35f }, stutterMix { 1.0f };

        // Grain
        bool grainEnable { false };
        int grainMode { 0 };
        float grainSizeMs { 65.0f }, grainDensity { 0.7f }, grainPitch { 0.0f }, grainScatter { 0.35f };
        float grainFeedback { 0.3f }, grainSpread { 0.6f }, grainMix { 0.5f };

        // Ring / Freq Mod
        bool ringEnable { false };
        int ringMode { 0 };
        float ringFreqHz { 220.0f }, ringSpread { 0.25f }, ringDrive { 0.3f }, ringTone { 0.75f }, ringMix { 0.5f };

        // Metallizer: tuned comb lines
        bool resEnable { false };
        int resMode { 0 };
        float resPitchHz { 180.0f }, resDecay { 0.72f }, resDamp { 0.35f }, resSpread { 0.3f }, resMix { 0.5f };

        // Pitch / Micro: pitch shift, micro widen, octaver, fifth, detune
        bool pitchEnable { false };
        int pitchMode { 0 };
        float pitchSemitones { 0.0f }, pitchFine { 15.0f }, pitchDelayMs { 22.0f }, pitchFeedback { 0.0f }, pitchMix { 0.5f };

        // Transient shaper
        bool transEnable { false };
        int transMode { 0 };
        float transAttack { 0.35f }, transSustain { 0.0f }, transSens { 0.5f }, transDrive { 0.15f }, transMix { 1.0f };

        // Formant / Auto-Wah
        bool formantEnable { false };
        int formantMode { 0 };
        float formantVowel { 0.35f }, formantShift { 0.0f }, formantRes { 0.65f }, formantEnv { 0.35f }, formantMix { 0.75f };

        // Output gain per effect in dB, for gain staging between the slots (the distortion uses distOutputDb)
        std::array<float, numEffects> gainDb {};

        bool limiterEnable { true };

        double hostBpm { 120.0 };
    };

    static juce::StringArray getDistortionTypeNames()
    {
        return { "Soft Tube", "Hard Clip", "Foldback", "Rectify", "Bitcrush",
                 "Tape Sat", "Fuzz", "Diode", "Sine Fold",
                 "Amp Grit", "Bright Bite", "Warm Drive", "Raw Stomp",
                 "Mid Push", "Valve Stage", "Step Quant", "Console Warm", "Metal Chew" };
    }

    static juce::StringArray getEffectNames()
    {
        return { "DISTORTION", "CHORUS", "DELAY", "REVERB",
                 "PHASER", "FLANGER", "COMPRESSOR", "3-BAND EQ", "BITCRUSHER", "TREMOLO / PAN", "EMPTY", "FILTER",
                 "TAPE / VINYL", "STUTTER", "GRAIN", "RING / FREQ",
                 "METALLIZER", "PITCH / MICRO", "TRANSIENT", "FORMANT / WAH" };
    }

    static juce::StringArray getTapeStopModeNames()  { return { "Brake", "Spin Up", "Half-Speed", "Scratch", "Reverse" }; }
    static juce::StringArray getStutterModeNames()   { return { "Repeat", "Pitch Up", "Pitch Down", "Reverse", "Drill" }; }
    static juce::StringArray getGranularModeNames()  { return { "Cloud", "Crystal", "Stretch", "Octave Up", "Shimmer 5th" }; }
    static juce::StringArray getRingModModeNames()   { return { "Ring Sine", "Ring Trash", "Freq Shift", "AM Warp", "Stereo Dual" }; }
    static juce::StringArray getResonatorModeNames() { return { "Comb+", "Comb-", "Chord Min", "Chord Maj", "Spectral" }; }
    static juce::StringArray getPitchModeNames()     { return { "Pitch Shift", "Micro Widen", "Octaver", "Fifth", "Detune Thick" }; }
    static juce::StringArray getTransientModeNames() { return { "Classic", "Isolate", "Snap", "De-Click" }; }
    static juce::StringArray getFormantModeNames()   { return { "A-E-I-O-U", "Talkbox", "Phaser Comb", "Robot", "Auto-Wah" }; }

    // Names for the slot parameters: bank A as before, then bank B ("DISTORTION 2", ...)
    static juce::StringArray getRackNames()
    {
        auto names = getEffectNames();
        for (const auto& name : getEffectNames())
            names.add(name + " 2");
        return names;
    }

    // The rack filter runs the same models as the voice filters. The first four entries keep the
    // order the rack filter started with; filterModelForType() maps an entry to its model.
    static juce::StringArray getFilterTypeNames();
    static MultiFilter::Model filterModelForType(int type) noexcept;
    // FX Filter RES 0..1 -> the resonance (Q) the filter models take
    static float filterResonanceForKnob(float res) noexcept { return 0.5f * std::pow(16.0f, juce::jlimit(0.0f, 1.0f, res)); }

    enum DelayMode { delayStereo = 0, delayLcr, delayFiltered, delayTape, delayDiffuse, delayShimmerMode, delaySwing, numDelayModes };
    static juce::StringArray getDelayModeNames() { return { "Stereo", "L-C-R", "Filtered", "Tape", "Diffuse", "Shimmer", "Swing" }; }

    static juce::StringArray getChorusModeNames() { return { "Classic", "Wide", "Ensemble", "Quad", "Vibrato" }; }
    static int chorusVoicesForMode(int mode) noexcept;

    // Peak level leaving each effect in the last block (0 while the effect is bypassed); for the UI.
    float getEffectLevel(int effect) const noexcept
    {
        return effectLevels[(size_t) juce::jlimit(0, (int) numEffects - 1, effect)].load(std::memory_order_relaxed);
    }

    void prepare(const juce::dsp::ProcessSpec& spec);
    void reset();
    // Which part of the rack one process() call runs. The split lets the FX-Sequencer sit between the
    // tone effects and the two time effects (delay, reverb), so its chops ring out instead of being cut.
    enum class Stage { all, toneOnly, timeOnly };
    static constexpr bool isTimeEffect(int effect) noexcept { return effect == delayFx || effect == reverbFx; }
    // Runs one effect of this bank (its own enable, mix and gain apply) and updates its meter
    void processEffect(int effect, juce::AudioBuffer<float>& buffer, const Params& params);
    // An effect the rack does not run in this block (not in a slot): meter to zero, and its state counts as
    // stale, so it starts clean the next time it runs
    void clearEffectLevel(int effect) noexcept
    {
        if (isRealEffect(effect))
        {
            effectLevels[(size_t) effect].store(0.0f, std::memory_order_relaxed);
            wasActive[(size_t) effect] = false;
        }
    }
    // True while processEffect does any work for this effect with these parameters
    static bool isActive(int effect, const Params& params) noexcept;
    void processMasterLimiter(juce::AudioBuffer<float>& buffer, bool enable);

private:
    // An effect that is not running does no DSP at all (no LFO, no delay-line writes, no filter or smoothing
    // updates). Its state is cleared once on the way back in, so no stale tail or click comes with it.
    void resetEffectState(int effect);
    std::array<bool, numEffects> wasActive {};   // audio thread only: ran in the previous block
    std::array<bool, numEffects> hasRun {};      // audio thread only: has state that is not the prepared one

    void processDistortion(juce::AudioBuffer<float>& buffer, const Params& params);
    void processChorus(juce::AudioBuffer<float>& buffer, const Params& params);
    void processDelay(juce::AudioBuffer<float>& buffer, const Params& params);
    void processReverb(juce::AudioBuffer<float>& buffer, const Params& params);
    void processPhaser(juce::AudioBuffer<float>& buffer, const Params& params);
    void processFlanger(juce::AudioBuffer<float>& buffer, const Params& params);
    void processCompressor(juce::AudioBuffer<float>& buffer, const Params& params);
    void processEq(juce::AudioBuffer<float>& buffer, const Params& params);
    void processCrush(juce::AudioBuffer<float>& buffer, const Params& params);
    void processTremolo(juce::AudioBuffer<float>& buffer, const Params& params);
    void processFilter(juce::AudioBuffer<float>& buffer, const Params& params);
    void processTapeStop(juce::AudioBuffer<float>& buffer, const Params& params);
    void processStutter(juce::AudioBuffer<float>& buffer, const Params& params);
    void processGranular(juce::AudioBuffer<float>& buffer, const Params& params);
    void processRingMod(juce::AudioBuffer<float>& buffer, const Params& params);
    void processResonator(juce::AudioBuffer<float>& buffer, const Params& params);
    void processPitch(juce::AudioBuffer<float>& buffer, const Params& params);
    void processTransient(juce::AudioBuffer<float>& buffer, const Params& params);
    void processFormant(juce::AudioBuffer<float>& buffer, const Params& params);

    // Rack filter: one of the voice filter models, cutoff smoothed across the block
    MultiFilter rackFilter;
    float filterSmoothedHz { 2000.0f };

    // Chorus modes other than Classic: modulated taps on one delay line per channel
    void processChorusVoices(juce::AudioBuffer<float>& wet, const Params& params);
    std::array<std::vector<float>, 2> chorusLines;
    int chorusWritePos { 0 };
    std::array<double, 4> chorusPhases {};
    std::array<float, 2> chorusFeedbackState {}, chorusLoState {}, chorusHiState {}, chorusDcState {}, chorusLoopLoState {}, chorusLoopHiState {};
    float chorusSmoothedDelayMs { 7.0f };

    // Behind every chorus mode: channel offset, detuned copy and smear on the wet signal
    void processChorusPost(juce::AudioBuffer<float>& wet, const Params& params);
    std::array<std::vector<float>, 2> chorusPostLines;
    int chorusPostWritePos { 0 };
    float chorusSmoothedOffsetMs { 0.0f };
    double chorusDetunePhase { 0.0 };
    static constexpr int chorusSmearStages = 3;
    std::array<std::array<std::vector<float>, chorusSmearStages>, 2> chorusSmearLines;
    std::array<int, chorusSmearStages> chorusSmearPos {};
    int chorusLastMode { 0 };

    // Small RBJ biquad for the EQ (coefficients are plain floats, so nothing is allocated while audio runs)
    struct Biquad
    {
        float b0 { 1.0f }, b1 { 0.0f }, b2 { 0.0f }, a1 { 0.0f }, a2 { 0.0f };
        std::array<float, 2> z1 {}, z2 {};

        void reset() noexcept { z1.fill(0.0f); z2.fill(0.0f); }
        void setPeak(double sampleRate, double hz, double q, double gainDb) noexcept;
        void setShelf(double sampleRate, double hz, double gainDb, bool highShelf) noexcept;
        float process(int channel, float x) noexcept
        {
            const float y = b0 * x + z1[(size_t) channel];
            z1[(size_t) channel] = b1 * x - a1 * y + z2[(size_t) channel];
            z2[(size_t) channel] = b2 * x - a2 * y;
            return y;
        }
    };

    juce::dsp::Phaser<float> phaser;
    juce::dsp::Chorus<float> flanger;
    juce::dsp::Compressor<float> compressor;
    juce::AudioBuffer<float> dryScratch;
    Biquad eqLow, eqMid, eqHigh;
    std::array<float, 2> crushHold {};
    int crushCounter { 0 };
    double tremPhase { 0.0 };
    std::array<float, numEffects> lastGain {};

    double sampleRate { 44100.0 };
    bool prepared { false };
    std::array<std::atomic<float>, numEffects> effectLevels {};

    // Distortion filter / DC-blocker state per channel
    std::array<float, 2> distHpState {};
    std::array<float, 2> distLpState {};
    std::array<float, 2> distDcState {};
    std::array<DistortionVoicing::State, 2> distVoicingState {};

    // Chorus delay lines
    juce::dsp::Chorus<float> chorus;

    // Stereo / Ping-pong delay line
    static constexpr double maxDelaySeconds = 2.5;
    std::vector<float> delayLineL;
    std::vector<float> delayLineR;
    int delayWritePos { 0 };
    int delayLengthSamples { 1 };
    juce::SmoothedValue<float> smoothedDelaySamples, smoothedDelaySamplesR;
    float delayLpStateL { 0.0f };
    float delayLpStateR { 0.0f };
    float delayHpStateL { 0.0f };
    float delayHpStateR { 0.0f };
    double delayModPhase { 0.0 };
    // Delay modes: resonant loop filter, smear (all-pass diffusion) and shimmer (octave-up shifter) in the loop
    std::array<float, 2> delaySvfIc1 {}, delaySvfIc2 {};
    static constexpr int delaySmearStages = 3;
    std::array<std::array<std::vector<float>, delaySmearStages>, 2> delaySmearLines;
    std::array<int, delaySmearStages> delaySmearPos {};
    std::array<std::vector<float>, 2> delayShimmerLines;
    int delayShimmerWritePos { 0 };
    double delayShimmerPhase { 0.0 };
    int delayLastMode { 0 };

    // Reverb
    juce::Reverb reverb;
    juce::AudioBuffer<float> wetScratch;
    static constexpr double maxReverbPreDelaySeconds = 0.3;
    std::vector<float> reverbPreL;
    std::vector<float> reverbPreR;
    int reverbPreWritePos { 0 };
    int reverbPreLength { 1 };
    juce::SmoothedValue<float> smoothedReverbPreSamples;
    double reverbModPhase { 0.0 };
    double reverbPanPhase { 0.0 };
    std::array<float, 2> reverbLoState {};
    std::array<float, 2> reverbHiState {};

    // Soft limiter envelope follower
    float limiterEnv { 1.0f };

    // Tape / Vinyl state
    std::array<std::vector<float>, 2> tapeRing;
    int tapeWritePos { 0 };
    double tapeReadOffset { 0.0 };
    double tapePhase { 0.0 };
    double tapeFlutterPhase { 0.0 };
    std::array<float, 2> tapeLpState {};

    // Stutter state
    std::array<std::vector<float>, 2> stutterRing;
    int stutterCapturePos { 0 };
    double stutterReadPos { 0.0 };
    int stutterRepeatCount { 0 };
    int stutterCapturedLen { 2048 };
    bool stutterCapturing { true };
    juce::Random stutterRng;

    // Granular state
    struct GrainVoice
    {
        double phase { 0.0 };
        double startPos { 0.0 };
        double speed { 1.0 };
        float pan { 0.0f };
        bool reverse { false };
        bool active { false };
    };
    static constexpr int numGrainVoices = 4;
    std::array<std::vector<float>, 2> grainRing;
    int grainWritePos { 0 };
    double grainSpawnPhase { 0.0 };
    std::array<GrainVoice, numGrainVoices> grainVoices {};
    std::array<float, 2> grainFbState {};
    juce::Random grainRng;

    // Ring / Freq Mod state (includes 4-stage Hilbert allpass pairs per channel)
    double ringPhaseL { 0.0 }, ringPhaseR { 0.0 };
    std::array<std::array<float, 4>, 2> hilbertA {}, hilbertB {};
    std::array<float, 2> ringToneState {};

    // Metallizer / Resonator state (3 stereo comb lines)
    static constexpr int numResVoices = 3;
    std::array<std::array<std::vector<float>, numResVoices>, 2> resLines;
    std::array<int, numResVoices> resWritePos {};
    std::array<std::array<float, numResVoices>, 2> resDampState {};
    std::array<std::array<float, numResVoices>, 2> resDcState {};

    // Pitch / Micro state
    std::array<std::vector<float>, 2> pitchRing;
    int pitchWritePos { 0 };
    std::array<double, 2> pitchPhase {};
    std::array<double, 2> pitchSubPhase {};
    std::array<float, 2> pitchFbState {};

    // Transient Isolator state
    float transFastEnv { 0.0f };
    float transSlowEnv { 0.0f };
    float transGainSmooth { 1.0f };

    // Formant / Auto-Wah state (3 parallel TPT SVF bands per channel)
    struct FormantSvf
    {
        float ic1 { 0.0f }, ic2 { 0.0f };
        void reset() noexcept { ic1 = 0.0f; ic2 = 0.0f; }
    };
    std::array<std::array<FormantSvf, 3>, 2> formantSvf {};
    float formantEnvState { 0.0f };
};
