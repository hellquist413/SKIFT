#include "GlitchStepEngine.h"
#include "FxPresets.h"
#include <algorithm>
#include <cmath>

namespace
{
struct GrooveSpec
{
    std::array<uint8_t, 8> chopMask;       // 0=off, 1=grain, 2=reverse/stutter, 3=fast 1/32 ratchet
    std::array<uint8_t, 8> revThrowMask;   // 0=duck/close, 1=half-open, 2=full auto-open bloom
    std::array<float, 8> dutyCycle;        // Base gate open duration (0..1)
    std::array<float, 8> filtAccent;       // Rhythmic filter accent target (0..1)
    std::array<int8_t, 8> melodyBar0;      // 0=root, 1..3=interval slot
    std::array<int8_t, 8> melodyBar1;      // Bar 2/4 variation for 16-step & multi-bar depth
    bool doubleTimeFillOnBar4;
    float baseSwing;
};

static constexpr std::array<GrooveSpec, GlitchStepEngine::numGrooves> kGrooves {{
    // 0: Tribal 4-Bar
    {
        { 0, 1, 0, 2, 0, 1, 3, 2 },
        { 0, 1, 0, 2, 0, 0, 2, 1 },
        { 0.80f, 0.36f, 0.66f, 0.30f, 0.84f, 0.42f, 0.58f, 0.32f },
        { 0.90f, 0.40f, 0.72f, 0.95f, 0.52f, 0.78f, 0.45f, 0.96f },
        { 0, 0, 0, 1, 0, 0, 2, 0 },
        { 0, 0, 1, 0, 0, 2, 0, 3 },
        true, 0.10f
    },
    // 1: Minimal 3+3+2
    {
        { 0, 0, 1, 2, 0, 0, 3, 1 },
        { 0, 2, 0, 1, 0, 2, 0, 2 },
        { 0.72f, 0.25f, 0.38f, 0.70f, 0.28f, 0.32f, 0.68f, 0.24f },
        { 0.92f, 0.28f, 0.46f, 0.88f, 0.32f, 0.52f, 0.94f, 0.30f },
        { 0, 0, 0, 1, 0, 0, 2, 0 },
        { 0, 0, 0, 2, 0, 1, 3, 0 },
        true, 0.08f
    },
    // 2: Ratchet Stutter
    {
        { 1, 3, 2, 3, 0, 3, 2, 3 },
        { 0, 0, 2, 0, 0, 1, 0, 2 },
        { 0.56f, 0.44f, 0.38f, 0.52f, 0.74f, 0.36f, 0.42f, 0.30f },
        { 0.85f, 0.98f, 0.42f, 0.92f, 0.58f, 0.95f, 0.36f, 1.00f },
        { 0, 1, 0, 0, 0, 2, 0, 1 },
        { 0, 0, 1, 2, 0, 0, 3, 2 },
        true, 0.04f
    },
    // 3: Dub Skank
    {
        { 0, 0, 1, 0, 0, 0, 2, 1 },
        { 0, 0, 2, 2, 0, 0, 2, 2 },
        { 0.86f, 0.28f, 0.46f, 0.22f, 0.82f, 0.26f, 0.42f, 0.20f },
        { 0.65f, 0.30f, 0.96f, 0.48f, 0.55f, 0.28f, 0.92f, 0.38f },
        { 0, 0, 1, 0, 0, 0, 2, 0 },
        { 0, 0, 0, 0, 1, 0, 3, 2 },
        false, 0.14f
    },
    // 4: Shaman Poly
    {
        { 1, 0, 0, 2, 0, 0, 3, 1 },
        { 0, 1, 2, 0, 1, 2, 0, 2 },
        { 0.74f, 0.42f, 0.34f, 0.76f, 0.38f, 0.32f, 0.70f, 0.30f },
        { 0.88f, 0.50f, 0.34f, 0.92f, 0.46f, 0.38f, 0.95f, 0.42f },
        { 0, 0, 0, 1, 0, 0, 2, 0 },
        { 0, 0, 0, 2, 0, 0, 3, 1 },
        true, 0.12f
    },
    // 5: Chaos Evolve
    {
        { 2, 3, 2, 1, 3, 2, 3, 2 },
        { 1, 0, 2, 1, 0, 2, 1, 2 },
        { 0.60f, 0.46f, 0.50f, 0.42f, 0.64f, 0.44f, 0.54f, 0.38f },
        { 0.75f, 0.96f, 0.35f, 0.84f, 0.48f, 0.98f, 0.40f, 0.92f },
        { 0, 1, 0, 2, 0, 1, 3, 0 },
        { 0, 2, 1, 0, 3, 0, 2, 1 },
        true, 0.06f
    },
    // 6: Euclidean 5/8
    {
        { 0, 2, 1, 0, 2, 1, 3, 0 },
        { 0, 2, 0, 0, 2, 0, 1, 2 },
        { 0.80f, 0.22f, 0.72f, 0.64f, 0.24f, 0.76f, 0.60f, 0.20f },
        { 0.94f, 0.26f, 0.78f, 0.88f, 0.30f, 0.84f, 0.96f, 0.24f },
        { 0, 0, 1, 0, 0, 2, 0, 0 },
        { 0, 0, 0, 1, 0, 0, 3, 0 },
        true, 0.05f
    },
    // 7: Broken Beat
    {
        { 0, 1, 0, 3, 1, 0, 2, 3 },
        { 0, 1, 2, 0, 0, 2, 1, 2 },
        { 0.78f, 0.32f, 0.26f, 0.72f, 0.46f, 0.24f, 0.66f, 0.34f },
        { 0.92f, 0.42f, 0.34f, 0.98f, 0.55f, 0.30f, 0.86f, 0.62f },
        { 0, 0, 0, 1, 0, 0, 0, 2 },
        { 0, 0, 0, 2, 1, 0, 3, 0 },
        true, 0.16f
    },
    // 8: Afro Clave
    {
        { 0, 1, 2, 0, 1, 2, 0, 3 },
        { 0, 1, 2, 0, 1, 2, 0, 2 },
        { 0.84f, 0.28f, 0.30f, 0.82f, 0.30f, 0.28f, 0.78f, 0.34f },
        { 0.95f, 0.44f, 0.36f, 0.92f, 0.48f, 0.38f, 0.96f, 0.52f },
        { 0, 0, 0, 1, 0, 0, 2, 0 },
        { 0, 0, 1, 0, 0, 0, 2, 3 },
        true, 0.12f
    },
    // 9: Acid Bounce
    {
        { 0, 1, 3, 0, 2, 0, 3, 1 },
        { 0, 0, 1, 2, 0, 1, 0, 2 },
        { 0.70f, 0.46f, 0.58f, 0.32f, 0.76f, 0.44f, 0.62f, 0.34f },
        { 0.48f, 0.94f, 0.60f, 0.32f, 0.98f, 0.52f, 0.86f, 0.40f },
        { 0, 1, 0, 0, 2, 0, 1, 0 },
        { 0, 2, 0, 1, 0, 0, 3, 2 },
        true, 0.06f
    },
    // 10: Liquid Drift
    {
        { 1, 0, 1, 2, 0, 1, 0, 2 },
        { 1, 2, 1, 2, 0, 2, 2, 1 },
        { 0.92f, 0.74f, 0.84f, 0.68f, 0.94f, 0.72f, 0.86f, 0.64f },
        { 0.60f, 0.74f, 0.86f, 0.94f, 0.78f, 0.62f, 0.48f, 0.82f },
        { 0, 0, 0, 0, 1, 0, 2, 0 },
        { 0, 0, 1, 0, 0, 2, 0, 3 },
        false, 0.04f
    },
    // 11: Tech Roller
    {
        { 0, 1, 0, 1, 0, 3, 0, 2 },
        { 0, 0, 0, 2, 0, 0, 1, 2 },
        { 0.66f, 0.52f, 0.62f, 0.42f, 0.70f, 0.50f, 0.60f, 0.38f },
        { 0.86f, 0.54f, 0.72f, 0.94f, 0.64f, 0.82f, 0.58f, 0.98f },
        { 0, 0, 0, 1, 0, 0, 0, 2 },
        { 0, 0, 0, 0, 0, 1, 0, 3 },
        true, 0.07f
    }
}};

static constexpr std::array<std::array<int, 3>, GlitchStepEngine::numIntervalSets> kIntervals {{
    {  3,  7, 10 }, // Min +3/7/10
    {  1,  5,  7 }, // Phryg +1/5/7
    {  2,  3,  7 }, // Dor +2/3/7
    {  1,  7, 10 }, // Shaman 1/7/10
    {  5,  7, 12 }, // Fifth 5/7/12
    {  3, 10, 12 }, // Acid 3/10/12
    { -2,  3,  7 }, // Dark -2/3/7
    {  7, 12, -12 }, // Oct 7/12/-12
    {  2,  4,  7 }, // Maj +2/4/7
    {  4,  7, 11 }, // Maj7 4/7/11
    {  3,  5,  7 }, // Pent 3/5/7
    {  2,  7,  9 }, // Sus 2/7/9
    {  1,  4,  8 }, // Hijaz 1/4/8
    {  3,  6,  9 }, // Dim 3/6/9
    {  5, 10, 15 }, // Quartal 5/10/15
    { -12, -5, 7 }  // Deep -12/-5/7
}};

static constexpr std::array<GlitchStepEngine::LaneInfo, GlitchStepEngine::numAllLanes> kLanes {{
    { "GATE",   "GLITCH_STEP_",        0.0f,  1.0f,  0.01f },
    { "CHOP",   "GLITCH_CHOP_STEP_",   0.0f,  1.0f,  0.01f },
    { "FILT",   "GLITCH_FILT_STEP_",   0.0f,  1.0f,  0.01f },
    { "REV",    "GLITCH_REV_STEP_",    0.0f,  1.0f,  0.01f },
    { "TIME",   "GLITCH_TIME_STEP_",   0.0f,  1.0f,  0.01f },
    { "TUNE",   "GLITCH_TUNE_STEP_", -48.0f, 48.0f,  1.0f  },
    { "ACCENT", "GLITCH_ACCENT_STEP_", 0.0f,  1.0f,  0.01f },
    { "BEND",   "GLITCH_BEND_STEP_",  -1.0f,  1.0f,  0.01f },
    { "HOLD",   "GLITCH_HOLD_STEP_",   0.0f,  1.0f,  0.01f },
    { "ECHO",   "GLITCH_ECHO_STEP_",   0.0f,  1.0f,  0.01f },
    // User effect rows: wet amount of the row's rack effect per step
    { "FX 1",   "GLITCH_FXROW1_STEP_", 0.0f,  1.0f,  0.01f },
    { "FX 2",   "GLITCH_FXROW2_STEP_", 0.0f,  1.0f,  0.01f },
    { "FX 3",   "GLITCH_FXROW3_STEP_", 0.0f,  1.0f,  0.01f },
    { "FX 4",   "GLITCH_FXROW4_STEP_", 0.0f,  1.0f,  0.01f },
    { "FX 5",   "GLITCH_FXROW5_STEP_", 0.0f,  1.0f,  0.01f },
    { "FX 6",   "GLITCH_FXROW6_STEP_", 0.0f,  1.0f,  0.01f }
}};

// All shared rack effects available as FX-Sequencer rows (indices 0..8 preserved for saved preset compatibility).
struct UserRowType { const char* name; const char* shortName; int effect; };
static constexpr std::array<UserRowType, 20> kUserRowTypes {{
    { "None",            "",        -1 },
    { "Distortion",      "DRIVE",   FxChain::distortion },
    { "Chorus",          "CHORUS",  FxChain::chorusFx },
    { "Phaser",          "PHASER",  FxChain::phaserFx },
    { "Flanger",         "FLANGE",  FxChain::flangerFx },
    { "Bitcrusher",      "CRUSH",   FxChain::crushFx },
    { "Tremolo / Pan",   "TREM",    FxChain::tremoloFx },
    { "Filter",          "FILTER",  FxChain::filterFx },
    { "3-Band EQ",       "EQ",      FxChain::eqFx },
    { "Tape / Vinyl",    "TAPE",    FxChain::tapeStopFx },
    { "Stutter","STUTTER", FxChain::stutterFx },
    { "Grain",           "GRAIN",   FxChain::granularFx },
    { "Ring / Freq Mod", "RING",    FxChain::ringModFx },
    { "Metallizer",      "METAL",   FxChain::resonatorFx },
    { "Pitch / Micro",   "PITCH",   FxChain::pitchFx },
    { "Transient",       "TRANS",   FxChain::transientFx },
    { "Formant / Wah",   "FORMANT", FxChain::formantFx },
    { "Delay",           "DELAY",   FxChain::delayFx },
    { "Reverb",          "REVERB",  FxChain::reverbFx },
    { "Compressor",      "COMP",    FxChain::compressorFx }
}};

// The parameters on each FX-Seq tab, for the tab locks (lane steps belong to the row locks)
struct TabParam { const char* id; int tab; };
static constexpr std::array<TabParam, 40> kTabParams {{
    { "GLITCH_GATE_MODE", 0 }, { "GLITCH_GROOVE", 5 }, { "GLITCH_TIME_SET", 6 }, { "GLITCH_GATE", 0 },
    { "GLITCH_GATE_GRID", 0 }, { "GLITCH_GATE_STEPS", 0 },
    { "GLITCH_GATE_LEN", 0 }, { "GLITCH_GATE_SMOOTH", 0 },
    { "GLITCH_TIME_CHANCE", 6 }, { "GLITCH_TIME_SHAPE", 6 },
    { "GLITCH_CHOP", 1 }, { "GLITCH_GRAIN_MS", 1 }, { "GLITCH_REVERSE", 1 }, { "GLITCH_GRAIN_PITCH", 1 },
    { "GLITCH_GRAIN_SCATTER", 1 }, { "GLITCH_GRAIN_DENSITY", 1 }, { "GLITCH_GRAIN_SPREAD", 1 },
    { "GLITCH_FILT_MODE", 2 }, { "GLITCH_FILTER", 2 }, { "GLITCH_FILT_RES", 2 },
    { "GLITCH_REV_STYLE", 3 }, { "GLITCH_REV_WET", 3 }, { "GLITCH_REV_DECAY", 3 }, { "GLITCH_REV_AUTO", 3 },
    { "GLITCH_REV_PREDELAY", 3 }, { "GLITCH_REV_LOCUT", 3 }, { "GLITCH_REV_HICUT", 3 }, { "GLITCH_REV_WIDTH", 3 },
    { "GLITCH_ECHO_TIME", 4 }, { "GLITCH_ECHO", 4 }, { "GLITCH_ECHO_FB", 4 }, { "GLITCH_ECHO_PITCH", 4 },
    { "GLITCH_INTERVALS", 5 }, { "GLITCH_MELODY", 5 }, { "GLITCH_BEND", 5 },
    { "GLITCH_SWING", 7 }, { "GLITCH_COMP", 7 }, { "GLITCH_MIX", 7 }, { "GLITCH_SOFT", 7 },
    { "GLITCH_CHAIN", -1 }   // the stage order belongs to no tab
}};

struct ReverbStyleSpec
{
    float preDelayMs;
    float feedback;
    float dampHz;
    float diffGain;
    float modDepthSamples;
    float modRateScale;
    float shimmerAmt;
    float springAmt;
    float erMix;
    float outGain;
};

static constexpr std::array<ReverbStyleSpec, GlitchStepEngine::numReverbStyles> kReverbStyles {{
    { 18.0f, 0.84f, 8800.0f, 0.66f, 11.0f, 1.10f, 0.00f, 0.00f, 0.25f, 1.12f }, // Lush Plate
    { 32.0f, 0.87f, 3600.0f, 0.70f, 14.0f, 0.72f, 0.00f, 0.00f, 0.30f, 1.24f }, // Dark Hall
    { 26.0f, 0.88f, 7600.0f, 0.72f, 16.0f, 0.90f, 0.34f, 0.00f, 0.20f, 1.14f }, // Shimmer
    { 11.0f, 0.79f, 4400.0f, 0.56f,  5.5f, 1.45f, 0.00f, 0.72f, 0.38f, 1.28f }, // Dub Spring
    { 46.0f, 0.92f, 6800.0f, 0.72f, 18.0f, 0.58f, 0.08f, 0.00f, 0.22f, 1.06f }, // Cathedral
    {  7.0f, 0.68f, 5800.0f, 0.54f,  7.5f, 1.25f, 0.00f, 0.00f, 0.78f, 1.32f }  // Tribal Room
}};

inline float sanitize(float v) noexcept
{
    return std::isfinite(v) ? v : 0.0f;
}

inline float onePoleCoeff(float cutoffHz, double sampleRate) noexcept
{
    return 1.0f - std::exp(-2.0f * juce::MathConstants<float>::pi * cutoffHz / (float) sampleRate);
}
}

juce::StringArray GlitchStepEngine::getGrooveNames()
{
    return {
        "Tribal 4-Bar", "Minimal 3+3+2", "Ratchet Stutter", "Dub Skank",
        "Shaman Poly", "Chaos Evolve", "Euclidean 5/8", "Broken Beat",
        "Afro Clave", "Acid Bounce", "Liquid Drift", "Tech Roller"
    };
}

juce::StringArray GlitchStepEngine::getIntervalSetNames()
{
    return {
        "Min +3/7/10", "Phryg +1/5/7", "Dor +2/3/7", "Shaman 1/7/10",
        "Fifth 5/7/12", "Acid 3/10/12", "Dark -2/3/7", "Oct 7/12/-12",
        "Maj +2/4/7", "Maj7 4/7/11", "Pent 3/5/7", "Sus 2/7/9",
        "Hijaz 1/4/8", "Dim 3/6/9", "Quartal 5/10/15", "Deep -12/-5/7"
    };
}

juce::StringArray GlitchStepEngine::getReverbStyleNames()
{
    return { "Lush Plate", "Dark Hall", "Shimmer", "Dub Spring", "Cathedral", "Tribal Room" };
}

juce::StringArray GlitchStepEngine::getFilterModeNames()
{
    return { "Warm LP", "Reso BP", "Acid HP", "Formant" };
}

// A permutation records which of the remaining stages moves into each slot.
// Using the legacy chain as the starting order keeps its original parameter range and automation.
GlitchStepEngine::ChainOrder GlitchStepEngine::getChainOrder(int chain, int permutation) noexcept
{
    static constexpr std::array<ChainOrder, numChains> kChains {{
        { stageGrain, stageGate, stageFilter, stageComp, stageEcho, stageReverb },   // 0: the classic order
        { stageGate, stageGrain, stageFilter, stageComp, stageEcho, stageReverb },   // 1: grains fill the gated gaps
        { stageFilter, stageGrain, stageGate, stageComp, stageEcho, stageReverb },   // 2: grains cut from the filtered sound
        { stageGrain, stageFilter, stageComp, stageEcho, stageReverb, stageGate },   // 3: gate last, chops the tails too
        { stageEcho, stageGrain, stageGate, stageFilter, stageComp, stageReverb },   // 4: the answer gets mangled as well
        { stageGrain, stageGate, stageComp, stageReverb, stageEcho, stageFilter }    // 5: filter sweeps the whole wash
    }};
    auto order = kChains[(size_t) juce::jlimit(0, numChains - 1, chain)];
    permutation = juce::jlimit(0, numChainOrders - 1, permutation);
    for (int slot = 0; permutation > 0; ++slot)
    {
        const int remaining = numStages - slot;
        auto first = order.begin() + slot;
        auto chosen = first + permutation % remaining;
        std::rotate(first, chosen, chosen + 1);
        permutation /= remaining;
    }
    return order;
}

int GlitchStepEngine::getChainPermutation(int chain, const ChainOrder& order) noexcept
{
    auto remaining = getChainOrder(chain, 0);
    int rank = 0, weight = 1;
    for (int slot = 0; slot < numStages; ++slot)
    {
        auto first = remaining.begin() + slot;
        auto chosen = std::find(first, remaining.end(), order[(size_t) slot]);
        if (chosen == remaining.end())
            return 0;
        rank += weight * (int) (chosen - first);
        weight *= numStages - slot;
        std::rotate(first, chosen, chosen + 1);
    }
    return rank;
}

juce::StringArray GlitchStepEngine::getChainNames()
{
    return {
        "Chop > Gate > Filter > Echo > Reverb",
        "Gate > Chop > Filter > Echo > Reverb",
        "Filter > Chop > Gate > Echo > Reverb",
        "Chop > Filter > Echo > Reverb > Gate",
        "Echo > Chop > Gate > Filter > Reverb",
        "Chop > Gate > Reverb > Echo > Filter"
    };
}

juce::StringArray GlitchStepEngine::getEchoTimeNames()
{
    return { "1 Step", "2 Steps", "3 Steps", "4 Steps", "6 Steps", "8 Steps" };
}

int GlitchStepEngine::getEchoTimeSteps(int choice) noexcept
{
    static constexpr std::array<int, numEchoTimes> steps { 1, 2, 3, 4, 6, 8 };
    return steps[(size_t) juce::jlimit(0, numEchoTimes - 1, choice)];
}

juce::StringArray GlitchStepEngine::getGateModeNames()
{
    return { "Gate: Step", "Gate: Pump", "Gate: Trance", "Gate: Swell" };
}

namespace
{
struct RhythmSpec { const char* name; const char* hits; };
constexpr std::array<RhythmSpec, GlitchStepEngine::numRhythms> kRhythms {{
    { "Four On The Floor", "x---x---x---x---" },
    { "Offbeats",          "--x---x---x---x-" },
    { "Eighths",           "x-x-x-x-x-x-x-x-" },
    { "Sixteenths",        "xxxxxxxxxxxxxxxx" },
    { "Half Time",         "x-------x-------" },
    { "Tresillo 3+3+2",    "x--x--x-x--x--x-" },
    { "Son Clave",         "x--x--x---x-x---" },
    { "Rumba Clave",       "x--x---x--x-x---" },
    { "Bossa",             "x--x--x---x--x--" },
    { "Gallop",            "x-xxx-xxx-xxx-xx" },
    { "Reverse Gallop",    "xx-xxx-xxx-xxx-x" },
    { "Euclid 5",          "x--x--x--x--x---" },
    { "Euclid 7",          "x--x-x-x-x--x-x-" },
    { "Euclid 9",          "x-xx-x-x-xx-x-x-" },
    { "Euclid 11",         "x-xxx-xx-xxx-xx-" },
    { "Dotted",            "x--x--x--x--x--x" },
    { "Push Pull",         "x--x-x--x--x-x--" },
    { "Shuffle Pairs",     "xx--xx--xx--xx--" },
    { "Stutter End",       "x---x---x---xxxx" },
    { "Broken",            "x-x---xx--x-x--x" },
    { "Sparse",            "x-----x---x-----" },
    { "Call & Response",   "xxx-----xxx--x--" }
}};
}

juce::StringArray GlitchStepEngine::getRhythmNames()
{
    juce::StringArray names;
    for (const auto& rhythm : kRhythms)
        names.add(rhythm.name);
    return names;
}

std::array<bool, GlitchStepEngine::numSteps> GlitchStepEngine::getRhythm(int rhythmIndex) noexcept
{
    std::array<bool, numSteps> hits {};
    const auto& rhythm = kRhythms[(size_t) juce::jlimit(0, numRhythms - 1, rhythmIndex)];
    for (int i = 0; i < numSteps; ++i)
        hits[(size_t) i] = rhythm.hits[i] == 'x';
    return hits;
}

juce::StringArray GlitchStepEngine::getLengthChoiceNames()
{
    return { "4 St", "8 St", "12 St", "16 St" };
}

const GlitchStepEngine::LaneInfo& GlitchStepEngine::getLaneInfo(int laneIndex) noexcept
{
    return kLanes[(size_t) juce::jlimit(0, numAllLanes - 1, laneIndex)];
}

juce::StringArray GlitchStepEngine::getUserRowTypeNames()
{
    juce::StringArray names;
    for (const auto& type : kUserRowTypes)
        names.add(type.name);
    return names;
}

const char* GlitchStepEngine::getUserRowShortName(int typeChoice) noexcept
{
    return kUserRowTypes[(size_t) juce::jlimit(0, (int) kUserRowTypes.size() - 1, typeChoice)].shortName;
}

int GlitchStepEngine::getUserRowEffect(int typeChoice) noexcept
{
    return juce::isPositiveAndBelow(typeChoice, (int) kUserRowTypes.size()) ? kUserRowTypes[(size_t) typeChoice].effect : -1;
}

juce::String GlitchStepEngine::getUserRowTypeId(int row)
{
    return "GLITCH_FXROW" + juce::String(juce::jlimit(0, numUserRows - 1, row) + 1) + "_TYPE";
}

bool GlitchStepEngine::isParamLocked(const juce::String& paramId, uint32_t lockMask)
{
    if (lockMask == 0 || ! paramId.startsWith("GLITCH_"))
        return false;

    if ((lockMask & loopLockBit) != 0
        && (paramId == "GLITCH_LOOP_START" || paramId == "GLITCH_LOOP_END" || paramId == "GLITCH_LENGTH"))
        return true;

    const auto isTabEffectivelyLocked = [lockMask](int tab) noexcept -> bool
    {
        if (tab < 0)
            return false;
        if ((lockMask & tabLockBit(tab)) != 0)
            return true;
        // Locking a channel in the FX-SEQ row list also protects its left-hand settings page
        switch (tab)
        {
            case 0: return (lockMask & laneLockBit(0)) != 0;                                   // GATE
            case 1: return (lockMask & laneLockBit(1)) != 0;                                   // CHOP / GRAIN
            case 2: return (lockMask & laneLockBit(2)) != 0;                                   // FILT
            case 3: return (lockMask & laneLockBit(3)) != 0;                                   // REV
            case 4: return (lockMask & laneLockBit(9)) != 0;                                   // ECHO
            case 5: return (lockMask & (laneLockBit(5) | laneLockBit(7))) != 0;                // TUNE / BEND -> PITCH
            case 6: return (lockMask & (laneLockBit(4) | laneLockBit(0) | tabLockBit(0))) != 0; // TIME: a GATE lock still covers it, as before
            default: return false;
        }
    };

    for (const auto& entry : kTabParams)
        if (paramId == entry.id)
            return isTabEffectivelyLocked(entry.tab);

    // The trance gate's steps go with the GATE tab
    if (paramId.startsWith("GLITCH_TGATE_STEP_"))
        return isTabEffectivelyLocked(0);

    // Row settings: GLITCH_BYPASS_<lane>, and a user row's effect type
    if (paramId.startsWith("GLITCH_BYPASS_"))
    {
        const auto number = paramId.substring(14);
        const int lane = number.getIntValue();
        return number.containsOnly("0123456789") && juce::isPositiveAndBelow(lane, numAllLanes)
            && (lockMask & laneLockBit(lane)) != 0;
    }
    for (int row = 0; row < numUserRows; ++row)
        if (paramId == getUserRowTypeId(row))
            return (lockMask & laneLockBit(firstUserLane + row)) != 0;

    // Row steps: <lane prefix><step>
    for (int lane = 0; lane < numAllLanes; ++lane)
    {
        const juce::String prefix(kLanes[(size_t) lane].paramPrefix);
        if (paramId.startsWith(prefix) && paramId.substring(prefix.length()).containsOnly("0123456789"))
            return (lockMask & laneLockBit(lane)) != 0;
    }
    return false;
}

int GlitchStepEngine::getRatchetCount(float timeValue, int timeSet) noexcept
{
    static constexpr std::array<std::array<int, 4>, 5> sets {{
        { 1, 2, 3, 4 }, { 1, 2, 4, 8 }, { 1, 3, 6, 12 }, { 1, 2, 3, 6 }, { 1, 4, 8, 16 } }};
    const auto& counts = sets[(size_t) juce::jlimit(0, (int) sets.size() - 1, timeSet)];
    return counts[(size_t) juce::jlimit(0, 3, (int) (timeValue * 3.999f))];
}

juce::StringArray GlitchStepEngine::getTimeSetNames()
{
    return { "Repeat 2-3-4", "Repeat 2-4-8", "Triplet 3-6-12", "Mixed 2-3-6", "Roll 4-8-16" };
}

int GlitchStepEngine::getActiveStepCount(int lengthChoice) noexcept
{
    static constexpr std::array<int, 4> counts { 4, 8, 12, 16 };
    return counts[(size_t) juce::jlimit(0, 3, lengthChoice)];
}

namespace
{
// Lane strings for the style presets, one character per step (a shorter string leaves the other steps at 0).
// Levels: '-' = 0, '1'..'9' = 0.1..0.9, 'X' = 1.0. BEND also takes 'a'..'i' = -0.1..-0.9 and 'Z' = -1.0.
// TUNE: '-' = 0, '1'..'9' = +1..+9 semitones, 'A' 'B' 'C' = +10 +11 +12, 'a'..'l' = -1..-12.
using Lane = std::array<float, GlitchStepEngine::numSteps>;

void levelLane(Lane& lane, const char* text) noexcept
{
    lane.fill(0.0f);
    for (int i = 0; i < GlitchStepEngine::numSteps && text[i] != 0; ++i)
    {
        const char c = text[i];
        lane[(size_t) i] = c == 'X' ? 1.0f : ((c >= '1' && c <= '9') ? (float) (c - '0') * 0.1f : 0.0f);
    }
}

void bendLane(Lane& lane, const char* text) noexcept
{
    levelLane(lane, text);
    for (int i = 0; i < GlitchStepEngine::numSteps && text[i] != 0; ++i)
    {
        const char c = text[i];
        if (c >= 'a' && c <= 'i') lane[(size_t) i] = -(float) (c - 'a' + 1) * 0.1f;
        if (c == 'Z')             lane[(size_t) i] = -1.0f;
    }
}

void tuneLane(Lane& lane, const char* text) noexcept
{
    lane.fill(0.0f);
    for (int i = 0; i < GlitchStepEngine::numSteps && text[i] != 0; ++i)
    {
        const char c = text[i];
        if (c >= '1' && c <= '9')      lane[(size_t) i] = (float) (c - '0');
        else if (c >= 'A' && c <= 'C') lane[(size_t) i] = (float) (10 + c - 'A');
        else if (c >= 'a' && c <= 'l') lane[(size_t) i] = -(float) (c - 'a' + 1);
    }
}

// Clean builder helpers for the 108 redesigned FX-SEQ presets:
// Every preset activates only its curated built-in channels (visibleBuiltInMask, never ACCENT)
// plus 0..4 tailored User FX rows on the dedicated FXS_ (Bank 2) parameter bank.
void setGate(GlitchStepEngine::Params& p,
             const char* wetStr,
             const char* leftStr,
             const char* rightStr,
             int grid,
             int gateSteps,
             float depth,
             float length,
             float smooth) noexcept
{
    p.visibleBuiltInMask |= (1u << 0);
    levelLane(p.steps, wetStr);
    levelLane(p.tranceSteps, leftStr);
    levelLane(p.tranceStepsR, rightStr);
    p.gateGrid = grid;
    p.gateSteps = juce::jlimit(1, GlitchStepEngine::numSteps, gateSteps);
    p.gate = depth;
    p.gateLength = length;
    p.gateSmooth = smooth;
}

void setChop(GlitchStepEngine::Params& p,
             const char* stepStr,
             float amt,
             float ms,
             float rev,
             float pitch = 0.0f,
             float scatter = 0.20f,
             float density = 0.85f,
             float spread = 0.45f) noexcept
{
    p.visibleBuiltInMask |= (1u << 1);
    levelLane(p.chopSteps, stepStr);
    p.chop = amt;
    p.grainMs = ms;
    p.reverse = rev;
    p.grainPitch = pitch;
    p.grainScatter = scatter;
    p.grainDensity = density;
    p.grainSpread = spread;
}

void setFilt(GlitchStepEngine::Params& p,
             const char* stepStr,
             int mode,
             float depth,
             float res) noexcept
{
    p.visibleBuiltInMask |= (1u << 2);
    levelLane(p.filtSteps, stepStr);
    p.filterMode = mode;
    p.filter = depth;
    p.filterRes = res;
}

void setRev(GlitchStepEngine::Params& p,
            const char* stepStr,
            int style,
            float wet,
            float decay,
            float autoM,
            float preDly = 16.0f,
            float loCut = 180.0f,
            float hiCut = 9500.0f,
            float width = 1.15f) noexcept
{
    p.visibleBuiltInMask |= (1u << 3);
    levelLane(p.revSteps, stepStr);
    p.revStyle = style;
    p.revWet = wet;
    p.revDecay = decay;
    p.revAuto = autoM;
    p.revPreDelayMs = preDly;
    p.revLoCutHz = loCut;
    p.revHiCutHz = hiCut;
    p.revWidth = width;
}

void setTime(GlitchStepEngine::Params& p,
             const char* stepStr,
             int timeSet,
             float chance = 1.0f,
             float shape = 0.0f) noexcept
{
    p.visibleBuiltInMask |= (1u << 4);
    levelLane(p.timeSteps, stepStr);
    p.timeSet = timeSet;
    p.timeChance = chance;
    p.timeShape = shape;
}

void setEcho(GlitchStepEngine::Params& p,
             const char* stepStr,
             float level,
             int timeIdx,
             float fb,
             float pitch = 0.0f) noexcept
{
    p.visibleBuiltInMask |= (1u << 9);
    levelLane(p.echoSteps, stepStr);
    p.echoLevel = level;
    p.echoTime = timeIdx;
    p.echoFeedback = fb;
    p.echoPitch = pitch;
}

void setPitch(GlitchStepEngine::Params& p,
              const char* tuneStr,
              const char* bendStr,
              const char* holdStr,
              float bendRange = 2.0f,
              int groove = 11,
              int intervals = 0,
              float melody = 0.0f) noexcept
{
    if (tuneStr != nullptr && tuneStr[0] != 0)
    {
        p.visibleBuiltInMask |= (1u << 5);
        tuneLane(p.tuneSteps, tuneStr);
    }
    if (bendStr != nullptr && bendStr[0] != 0)
    {
        p.visibleBuiltInMask |= (1u << 7);
        bendLane(p.bendSteps, bendStr);
        p.bendRange = bendRange;
    }
    if (holdStr != nullptr && holdStr[0] != 0)
    {
        p.visibleBuiltInMask |= (1u << 8);
        levelLane(p.holdSteps, holdStr);
    }
    p.groove = groove;
    p.intervalSet = intervals;
    p.melody = melody;
}

void addFx(GlitchStepEngine::Params& p,
           int slot,
           int typeChoice,
           int fxsPresetIdx,
           const char* stepStr) noexcept
{
    if (slot < 0 || slot >= GlitchStepEngine::numUserRows)
        return;
    p.userRowType[(size_t) slot] = typeChoice;
    p.userRowPreset[(size_t) slot] = fxsPresetIdx;
    levelLane(p.userRowSteps[(size_t) slot], stepStr);
}

GlitchStepEngine::Params makeBlankPreset(int division = 6,
                                         int loopLen = 16,
                                         int loopStart = 0,
                                         float swing = 0.0f,
                                         float soft = 0.08f,
                                         float comp = 0.62f,
                                         float mix = 1.0f,
                                         int chain = 0) noexcept
{
    GlitchStepEngine::Params p;
    p.enabled = true;
    p.sync = true;
    p.division = division;
    p.lengthChoice = loopLen <= 4 ? 0 : (loopLen <= 8 ? 1 : (loopLen <= 12 ? 2 : 3));
    p.loopStart = loopStart;
    p.loopLen = loopLen;
    p.groove = 11;
    p.intervalSet = 0;
    p.melody = 0.0f;
    p.chop = 0.0f;
    p.gate = 0.0f;
    p.gateMode = 0;
    p.gateGrid = 0;
    p.gateSteps = loopLen;
    p.filter = 0.0f;
    p.revWet = 0.0f;
    p.echoLevel = 0.0f;
    p.accentAmt = 0.0f;
    p.crush = 0.0f;
    p.swing = swing;
    p.soft = soft;
    p.comp = comp;
    p.mix = mix;
    p.chain = chain;
    p.steps.fill(0.0f);
    p.tranceSteps.fill(1.0f);
    p.tranceStepsR.fill(1.0f);
    p.chopSteps.fill(0.0f);
    p.filtSteps.fill(0.55f);
    p.revSteps.fill(0.0f);
    p.timeSteps.fill(0.0f);
    p.tuneSteps.fill(0.0f);
    p.accentSteps.fill(0.0f);
    p.bendSteps.fill(0.0f);
    p.holdSteps.fill(0.0f);
    p.echoSteps.fill(0.0f);
    p.visibleBuiltInMask = 0u;
    return p;
}

// Style bank (indices 0..63 -> presets 44..107)
// User FX types: 1=Drive 2=Chorus 3=Phaser 4=Flanger 5=Crush 6=Trem 7=Filter 8=EQ
// 9=Tape 10=Stutter 11=Grain 12=Ring 13=Metal 14=Pitch 15=Trans 16=Formant 17=Delay 18=Reverb 19=Comp
GlitchStepEngine::Params makeStylePreset(int index) noexcept
{
    switch (index)
    {
    // ---- TECHNO (0..7) ----
    case 0: // TEK Hypno Sixteenths: stripped pulse + climbing filter + EQ snap
    {
        auto p = makeBlankPreset(6, 16, 0, 0.04f, 0.05f, 0.72f, 1.0f, 0);
        setGate(p, "X796X865X79586X7", "X-XX-XX-X-XX-X-X", "X-XX-X-XX-XX-XX-", 4, 16, 0.84f, 0.44f, 0.08f);
        setFilt(p, "345645675678679X", 0, 0.68f, 0.52f);
        addFx(p, 0, 8, 2, "7---6---8---7-9-"); // EQ
        return p;
    }
    case 1: // TEK Rolling Offbeat: offbeat bass pump + dotted echo + tape brake + compressor
    {
        auto p = makeBlankPreset(6, 16, 0, 0.10f, 0.04f, 0.78f, 1.0f, 4);
        setGate(p, "--X6--X5--X7--9-", "--XX--XX--XX--XX", "--XX--X---XX--XX", 4, 16, 0.90f, 0.56f, 0.07f);
        setEcho(p, "------X-------X-", 0.42f, 2, 0.38f, 0.0f);
        addFx(p, 0, 19, 3, "8---8---8---9---"); // Compressor
        addFx(p, 1, 9,  4, "-------------68X"); // Tape Stop
        return p;
    }
    case 2: // TEK Warehouse Pump: dark hall wash + amp distortion + metallizer
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.22f, 0.80f, 1.0f, 3);
        setGate(p, "-8XX-8XX-9XX-7XX", "-XXX-XXX-XXX-XXX", "-XXX-XX--XXX-XXX", 4, 16, 0.82f, 0.68f, 0.26f);
        setRev(p, "----7-------9--X", 1, 0.40f, 0.74f, 0.62f, 28.0f, 120.0f, 4200.0f, 1.25f);
        addFx(p, 0, 1,  9, "8---6---9---7-9-"); // Distortion (Amp Grit)
        addFx(p, 1, 13, 5, "-------7-------9"); // Metallizer
        return p;
    }
    case 3: // TEK Dotted Stab 3/16: 12-step poly stab + bandpass + ring mod + delay
    {
        auto p = makeBlankPreset(6, 12, 0, 0.00f, 0.04f, 0.74f, 1.0f, 2);
        setFilt(p, "9447448445X7", 1, 0.66f, 0.64f);
        setEcho(p, "X-----X-----", 0.44f, 1, 0.46f, 0.0f);
        addFx(p, 0, 12, 2, "8-----7--6--"); // Ring Mod
        addFx(p, 1, 17, 6, "---8-----9--"); // Delay
        return p;
    }
    case 4: // TEK Twelve Over Sixteen: offset 12-step chop + flanger + stutter
    {
        auto p = makeBlankPreset(6, 12, 2, 0.08f, 0.06f, 0.70f, 1.0f, 1);
        setChop(p, "----6---8---9X--", 0.46f, 26.0f, 0.30f, 0.0f, 0.25f, 0.90f, 0.55f);
        setFilt(p, "746846947X587496", 0, 0.56f, 0.48f);
        addFx(p, 0, 4,  3, "--7---8---7---9-"); // Flanger
        addFx(p, 1, 10, 4, "----------789---"); // Stutter
        return p;
    }
    case 5: // TEK Ratchet Rattle: tight 8-step ratchet percussion + bitcrusher + transient
    {
        auto p = makeBlankPreset(6, 8, 0, 0.12f, 0.02f, 0.76f, 1.0f, 2);
        setTime(p, "---5--7X", 1, 0.88f, -0.42f);
        addFx(p, 0, 5,  4, "---7--89"); // Bitcrusher
        addFx(p, 1, 15, 2, "9---8---"); // Transient
        addFx(p, 2, 10, 1, "-----68X"); // Stutter
        return p;
    }
    case 6: // TEK Talking Filter: vocal formant sweep + phaser + formant wah (no gate!)
    {
        auto p = makeBlankPreset(6, 16, 0, 0.06f, 0.16f, 0.68f, 1.0f, 0);
        setFilt(p, "395X48697X5896X4", 3, 0.82f, 0.74f);
        addFx(p, 0, 16, 3, "8-5-9-6-8-7-X-6-"); // Formant
        addFx(p, 1, 3,  5, "5678987656789X87"); // Phaser
        return p;
    }
    case 7: // TEK Tunnel Echo: dark pitched echo tunnel + reverb + pitch micro
    {
        auto p = makeBlankPreset(5, 16, 0, 0.00f, 0.20f, 0.65f, 1.0f, 5);
        setEcho(p, "X---7---X----8--", 0.64f, 3, 0.62f, -5.0f);
        setRev(p, "---6-------8---X", 1, 0.44f, 0.78f, 0.70f, 36.0f, 180.0f, 4800.0f, 1.35f);
        addFx(p, 0, 14, 7, "----7-------89--"); // Pitch/Micro
        addFx(p, 1, 7,  4, "4567876545678987"); // Filter
        return p;
    }

    // ---- PROGRESSIVE PSY (8..15) ----
    case 8: // PSY Rolling KBBB: classic psy bass gate + transient + distortion
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.03f, 0.82f, 1.0f, 0);
        setGate(p, "-XXX-XXX-XXX-XXX", "-XXX-XXX-XXX-XXX", "-XXX-XXX-XXX-XXX", 4, 16, 0.92f, 0.50f, 0.06f);
        setFilt(p, "-579-58X-679-69X", 0, 0.60f, 0.54f);
        addFx(p, 0, 15, 0, "-867-867-867-978"); // Transient
        addFx(p, 1, 1,  12, "-----7-------89-"); // Distortion (Raw Stomp)
        return p;
    }
    case 9: // PSY Gallop KBB-: stereo gallop gate + phaser + delay
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.04f, 0.78f, 1.0f, 0);
        setGate(p, "-XX--XX--XX--XX-", "-XX--XX--XX--XX-", "--XX--XX--XX--XX", 4, 16, 0.88f, 0.46f, 0.08f);
        addFx(p, 0, 3,  2, "-78--78--89--9X-"); // Phaser
        addFx(p, 1, 17, 3, "---8-------9----"); // Delay
        return p;
    }
    case 10: // PSY Triplet Roll: 1/16T rolling triplets + acid HP + chorus
    {
        auto p = makeBlankPreset(21, 12, 0, 0.00f, 0.05f, 0.76f, 1.0f, 2);
        setGate(p, "-XX-XX-XX-XX", "-XX-XX-XX-XX", "XX-XX-XX-XX-", 5, 12, 0.82f, 0.48f, 0.09f);
        setFilt(p, "47958X68979X", 2, 0.64f, 0.62f);
        addFx(p, 0, 2,  6, "---7--8---9X"); // Chorus
        return p;
    }
    case 11: // PSY Formant Roll: squelchy psy formant + bend + formant wah
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.08f, 0.74f, 1.0f, 0);
        setPitch(p, nullptr, "-6---d---7---f--", nullptr, 3.0f, 11, 2, 0.0f);
        setFilt(p, "597X48695X78496X", 3, 0.78f, 0.76f);
        addFx(p, 0, 16, 6, "7-9-6-X-7-9-8-X-"); // Formant
        addFx(p, 1, 1,  14, "----7-------8---"); // Distortion (Valve Stage)
        return p;
    }
    case 12: // PSY Night Pulse: dark stereo gate + ring mod + metallizer
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.05f, 0.76f, 1.0f, 3);
        setGate(p, "X-85X-96X-84X97X", "X-X-X--XX-X-X-XX", "X--XX-X-X--XX-X-", 4, 16, 0.84f, 0.40f, 0.06f);
        addFx(p, 0, 12, 5, "--7---8---7---9-"); // Ring Mod
        addFx(p, 1, 13, 3, "----6-------8-9-"); // Metallizer
        return p;
    }
    case 13: // PSY Fifteen Step Drift: 15-step polymetric melody + echo + flanger
    {
        auto p = makeBlankPreset(6, 15, 0, 0.04f, 0.12f, 0.68f, 1.0f, 4);
        setPitch(p, "0-3-0-7-0-3-A-7", nullptr, "-7---7---8---8-", 2.0f, 11, 1, 0.0f);
        setEcho(p, "---X-----X----8", 0.46f, 2, 0.44f, 7.0f);
        addFx(p, 0, 4,  7, "567898765678987"); // Flanger
        return p;
    }
    case 14: // PSY Bend Roll: rubbery pitch dives + bandpass + pitch/micro + delay
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.08f, 0.72f, 1.0f, 2);
        setPitch(p, "0--0-C--0--7-0--", "a--8-Z--b--9-Z--", nullptr, 5.0f, 11, 0, 0.0f);
        setFilt(p, "6849685X7958697X", 1, 0.62f, 0.66f);
        addFx(p, 0, 14, 4, "----8-------9---"); // Pitch/Micro
        addFx(p, 1, 17, 8, "--7-------8-----"); // Delay
        return p;
    }
    case 15: // PSY Echo Roll: rhythmic call/response echo + stereo tremolo + reverb
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.14f, 0.68f, 1.0f, 4);
        setEcho(p, "X-8---X---9---7-", 0.62f, 2, 0.56f, 12.0f);
        setRev(p, "----6-------9---", 2, 0.36f, 0.68f, 0.75f, 24.0f, 240.0f, 10000.0f, 1.45f);
        addFx(p, 0, 6,  5, "6789876789X98765"); // Tremolo/Pan
        return p;
    }

    // ---- DARK PROG (16..23) ----
    case 16: // DRK Minor Second Pulse: eerie m2 tension + dark LP + distortion + EQ
    {
        auto p = makeBlankPreset(6, 16, 0, 0.06f, 0.08f, 0.74f, 1.0f, 0);
        setPitch(p, "0--10---0--1--0-", nullptr, nullptr, 2.0f, 11, 2, 0.0f);
        setFilt(p, "4574358456743695", 0, 0.70f, 0.58f);
        addFx(p, 0, 1,  17, "---9-------X----"); // Distortion (Metal Chew)
        addFx(p, 1, 8,  6,  "6---6---7---8---"); // EQ
        return p;
    }
    case 17: // DRK Tritone Hook: tritone jumps + bend + ring mod + dark hall
    {
        auto p = makeBlankPreset(6, 16, 0, 0.04f, 0.10f, 0.72f, 1.0f, 3);
        setPitch(p, "0---6---0--6-0-l", "----d-------Z---", nullptr, 4.0f, 11, 6, 0.0f);
        setRev(p, "----7-------9---", 1, 0.42f, 0.76f, 0.65f, 34.0f, 160.0f, 3800.0f, 1.20f);
        addFx(p, 0, 12, 7, "----8-------9---"); // Ring Mod
        return p;
    }
    case 18: // DRK Fourteen Shadow: 14-step dark chop + grain + reverb
    {
        auto p = makeBlankPreset(6, 14, 0, 0.08f, 0.16f, 0.68f, 1.0f, 1);
        setChop(p, "--7---8---6-9X", 0.58f, 44.0f, 0.62f, -12.0f, 0.40f, 0.78f, 0.72f);
        addFx(p, 0, 11, 5, "---7---8---9--"); // Grain
        addFx(p, 1, 18, 4, "------8------9"); // Reverb
        return p;
    }
    case 19: // DRK Hall Throws: sparse dark dub throws into cathedral + tape + delay
    {
        auto p = makeBlankPreset(5, 16, 0, 0.10f, 0.24f, 0.64f, 1.0f, 5);
        setRev(p, "--X-------X---8-", 4, 0.62f, 0.84f, 0.85f, 42.0f, 140.0f, 4600.0f, 1.40f);
        addFx(p, 0, 17, 9, "--8-------9-----"); // Delay
        addFx(p, 1, 9,  7, "-------------79X"); // Tape Stop
        return p;
    }
    case 20: // DRK Dotted Crawler: 1/8D crawling filter + phaser + tremolo
    {
        auto p = makeBlankPreset(14, 12, 0, 0.00f, 0.18f, 0.70f, 1.0f, 0);
        setFilt(p, "357964368X75", 1, 0.74f, 0.68f);
        addFx(p, 0, 3,  8, "7586796879X8"); // Phaser
        addFx(p, 1, 6,  3, "468X86468X86"); // Tremolo
        return p;
    }
    case 21: // DRK Octave Drop: sub-octave plunges + compressor + transient + filter
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.05f, 0.78f, 1.0f, 0);
        setPitch(p, "0--l0---0--l-0-l", nullptr, "7--8----7--8----", 2.0f, 11, 15, 0.0f);
        addFx(p, 0, 7,  2, "8574857496859786"); // Filter
        addFx(p, 1, 19, 6, "X---8---X---9---"); // Compressor
        addFx(p, 2, 15, 5, "9--7----9--8----"); // Transient
        return p;
    }
    case 22: // DRK Crushed Pulse: gated industrial pulse + bitcrusher + distortion (real crusher!)
    {
        auto p = makeBlankPreset(6, 10, 0, 0.00f, 0.03f, 0.80f, 1.0f, 3);
        setGate(p, "X8-9X6-89X", "X-XX-XX-XX", "XX-XX-XX-X", 4, 10, 0.86f, 0.38f, 0.05f);
        addFx(p, 0, 5,  7, "8-6-9-7-X-"); // Bitcrusher
        addFx(p, 1, 1,  15, "7---8---9-"); // Distortion (Step Quant)
        return p;
    }
    case 23: // DRK Swell Grind: slow reverse swell + flanger + metallizer + formant
    {
        auto p = makeBlankPreset(5, 8, 0, 0.00f, 0.36f, 0.66f, 1.0f, 5);
        setGate(p, "468X579X", "357X357X", "X753357X", 2, 8, 0.74f, 0.82f, 0.52f);
        addFx(p, 0, 4,  9, "56789876"); // Flanger
        addFx(p, 1, 13, 8, "--78--9X"); // Metallizer
        addFx(p, 2, 16, 9, "479X6897"); // Formant
        return p;
    }

    // ---- ZENONESQUE (24..31) ----
    case 24: // ZEN Five Against Four: 5-step hypnotic polyrhythm + metallizer + EQ
    {
        auto p = makeBlankPreset(6, 5, 0, 0.00f, 0.06f, 0.70f, 1.0f, 2);
        setGate(p, "X6958", "X-XX-", "X--XX", 4, 5, 0.82f, 0.42f, 0.08f);
        setFilt(p, "84957", 1, 0.62f, 0.58f);
        addFx(p, 0, 13, 2, "8-6-9"); // Metallizer
        addFx(p, 1, 8,  4, "7--8-"); // EQ
        return p;
    }
    case 25: // ZEN Seven Glass: 7-step glassy pitch shards + pitch/micro + shimmer rev
    {
        auto p = makeBlankPreset(6, 7, 0, 0.00f, 0.14f, 0.64f, 1.0f, 4);
        setPitch(p, "0-7-3-C", nullptr, nullptr, 2.0f, 11, 14, 0.0f);
        setRev(p, "--8--7X", 2, 0.48f, 0.72f, 0.80f, 22.0f, 300.0f, 12000.0f, 1.45f);
        addFx(p, 0, 14, 9, "-7-8-9-"); // Pitch/Micro
        return p;
    }
    case 26: // ZEN Eleven Drops: 11-step sparse drops + echo + ring mod + tape
    {
        auto p = makeBlankPreset(6, 11, 0, 0.05f, 0.10f, 0.68f, 1.0f, 4);
        setEcho(p, "X----8---9-", 0.52f, 2, 0.48f, -7.0f);
        addFx(p, 0, 12, 4, "--7---8---9"); // Ring Mod
        addFx(p, 1, 9,  2, "---------79"); // Tape Stop
        return p;
    }
    case 27: // ZEN Sparse Space: ultra-minimalist space + grain + chorus + reverb (no gate!)
    {
        auto p = makeBlankPreset(5, 16, 0, 0.00f, 0.34f, 0.54f, 0.90f, 5);
        setRev(p, "X-------8-------", 4, 0.58f, 0.86f, 0.72f, 52.0f, 220.0f, 8200.0f, 1.50f);
        addFx(p, 0, 11, 8, "---7-------8----"); // Grain
        addFx(p, 1, 2,  9, "5566776655667788"); // Chorus
        return p;
    }
    case 28: // ZEN Granular Hiccup: quirky reverse micro-grains + stutter + bitcrusher
    {
        auto p = makeBlankPreset(6, 13, 0, 0.14f, 0.06f, 0.72f, 1.0f, 1);
        setChop(p, "-8--7-9--6-8X", 0.68f, 22.0f, 0.72f, 7.0f, 0.65f, 0.72f, 0.85f);
        addFx(p, 0, 10, 6, "---7----8--9-"); // Stutter
        addFx(p, 1, 5,  3, "------7-----8"); // Bitcrusher
        return p;
    }
    case 29: // ZEN Thirteen Wonk: 13-step swung bend + formant + phaser
    {
        auto p = makeBlankPreset(6, 13, 0, 0.24f, 0.10f, 0.70f, 1.0f, 2);
        setPitch(p, "0--3--0-6--0-", "-7---d---9--e", nullptr, 3.5f, 11, 13, 0.0f);
        addFx(p, 0, 16, 5, "7--8--6--9--7"); // Formant
        addFx(p, 1, 3,  9, "4567876545678"); // Phaser
        return p;
    }
    case 30: // ZEN Formant Mutter: talking bandpass + formant + delay + filter
    {
        auto p = makeBlankPreset(6, 16, 0, 0.16f, 0.12f, 0.68f, 1.0f, 0);
        setFilt(p, "486X579648X75698", 3, 0.76f, 0.78f);
        addFx(p, 0, 16, 1, "8569758X679856X7"); // Formant
        addFx(p, 1, 17, 5, "---8-------9----"); // Delay
        return p;
    }
    case 31: // ZEN Echo Maze: polyrhythmic 9-step echo maze + tremolo + chorus
    {
        auto p = makeBlankPreset(6, 9, 0, 0.00f, 0.15f, 0.66f, 1.0f, 4);
        setEcho(p, "X--7--9--", 0.64f, 1, 0.60f, 5.0f);
        addFx(p, 0, 6,  7, "758697869"); // Tremolo
        addFx(p, 1, 2,  4, "667788776"); // Chorus
        return p;
    }

    // ---- HELLQUIST (32..39) ----
    case 32: // HQ Tight Pulse 3-3-2: punchy 3+3+2 stereo gate + transient + distortion
    {
        auto p = makeBlankPreset(6, 16, 0, 0.04f, 0.03f, 0.80f, 1.0f, 0);
        setGate(p, "X75X75X6X75X75X8", "X--X--X-X--X--X-", "X--X--X-X--X--XX", 4, 16, 0.88f, 0.42f, 0.06f);
        addFx(p, 0, 15, 3, "X--8--9-X--8--9-"); // Transient
        addFx(p, 1, 1,  10, "7--6--8-7--6--9-"); // Distortion (Bright Bite)
        return p;
    }
    case 33: // HQ Dark Tonal Grid: dark minor scale grid + metallizer + filter
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.06f, 0.76f, 1.0f, 2);
        setPitch(p, "0-030-7-0-030-A-", nullptr, nullptr, 2.0f, 11, 1, 0.0f);
        setFilt(p, "64857596648776X8", 0, 0.64f, 0.56f);
        addFx(p, 0, 13, 6, "--7---8---7---9-"); // Metallizer
        addFx(p, 1, 7,  7, "8---6---9---7---"); // Filter
        return p;
    }
    case 34: // HQ Groove Lock: locked 12-step swing groove + compressor + phaser
    {
        auto p = makeBlankPreset(6, 12, 0, 0.24f, 0.08f, 0.82f, 1.0f, 0);
        setGate(p, "X-86X-97X-89", "X-XX-XX-XX-X", "X-XX-X-XX-XX", 4, 12, 0.80f, 0.50f, 0.10f);
        addFx(p, 0, 19, 1, "9---8---9---"); // Compressor
        addFx(p, 1, 3,  4, "--7---8---9-"); // Phaser
        return p;
    }
    case 35: // HQ Pulse 12 on 16: 12-step offset pulse + echo + EQ
    {
        auto p = makeBlankPreset(6, 12, 0, 0.08f, 0.06f, 0.74f, 1.0f, 4);
        setEcho(p, "X---8---X---", 0.48f, 2, 0.42f, 0.0f);
        setFilt(p, "75896578968X", 1, 0.60f, 0.54f);
        addFx(p, 0, 8,  7, "8---7---9---"); // EQ
        return p;
    }
    case 36: // HQ Knock Gate: hard surgical stereo ping-pong gate + transient + drive
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.02f, 0.84f, 1.0f, 0);
        setGate(p, "X9X8X9X7X9X8X9XX", "X-X-X-X-X-X-X-X-", "-X-X-X-X-X-X-X-X", 4, 16, 0.90f, 0.34f, 0.04f);
        addFx(p, 0, 15, 7, "X-8-X-8-X-8-X-9-"); // Transient
        addFx(p, 1, 1,  13, "8---7---9---8---"); // Distortion (Mid Push)
        return p;
    }
    case 37: // HQ Driven Accents: dynamic drive + formant + stutter fills (zero Accent lane!)
    {
        auto p = makeBlankPreset(6, 16, 0, 0.10f, 0.05f, 0.78f, 1.0f, 2);
        setFilt(p, "845794588459X569", 0, 0.66f, 0.62f);
        addFx(p, 0, 1,  11, "X---8---X---9-8-"); // Distortion (Warm Drive)
        addFx(p, 1, 16, 7,  "----7-------8---"); // Formant
        addFx(p, 2, 10, 3,  "-------------79X"); // Stutter
        return p;
    }
    case 38: // HQ Minor Third Bounce: bouncy m3 arp + delay + chorus
    {
        auto p = makeBlankPreset(6, 16, 0, 0.18f, 0.10f, 0.70f, 1.0f, 4);
        setPitch(p, "0-3-0-3-7-3-0-3-", nullptr, "-6---6---7---6--", 2.0f, 11, 1, 0.0f);
        addFx(p, 0, 17, 2, "---8-------9----"); // Delay
        addFx(p, 1, 2,  5, "5667787656677898"); // Chorus
        return p;
    }
    case 39: // HQ Shadow Ratchet: stealthy ratchets + dark chop + tape + bitcrusher
    {
        auto p = makeBlankPreset(6, 16, 0, 0.06f, 0.05f, 0.76f, 1.0f, 1);
        setTime(p, "---3---6---3--99", 2, 0.85f, 0.35f);
        setChop(p, "--6---7---8--9X-", 0.48f, 32.0f, 0.50f, 0.0f, 0.35f, 0.82f, 0.65f);
        addFx(p, 0, 5,  6, "---6-------89---"); // Bitcrusher
        addFx(p, 1, 9,  8, "-------------689"); // Tape Stop
        return p;
    }

    // ---- DARK PROGRESSIVE (40..43) ----
    case 40: // DPR Abyssal Gate: deep slow stereo gate + cathedral + sub filter
    {
        auto p = makeBlankPreset(5, 16, 0, 0.00f, 0.24f, 0.70f, 1.0f, 3);
        setGate(p, "X-8-9-7-X-8-968-", "X-X-XX--X-X-XX--", "--XXX-X---XXX-X-", 2, 16, 0.82f, 0.58f, 0.28f);
        setRev(p, "----7-------9---", 4, 0.48f, 0.82f, 0.72f, 38.0f, 110.0f, 3800.0f, 1.35f);
        addFx(p, 0, 7,  6, "4567654567898765"); // Filter
        return p;
    }
    case 41: // DPR Subterranean Chop: dark sub-octave grain chop + ring mod + reverb
    {
        auto p = makeBlankPreset(5, 16, 0, 0.08f, 0.18f, 0.68f, 1.0f, 1);
        setChop(p, "7-5-8-6-7-5-9-8-", 0.62f, 58.0f, 0.60f, -12.0f, 0.45f, 0.80f, 0.70f);
        addFx(p, 0, 12, 8, "---7-------8----"); // Ring Mod
        addFx(p, 1, 18, 7, "----6-------8---"); // Reverb
        return p;
    }
    case 42: // DPR Nocturne Echo: hypnotic dark echo + flanger + pitch/micro
    {
        auto p = makeBlankPreset(14, 12, 0, 0.00f, 0.22f, 0.66f, 1.0f, 4);
        setEcho(p, "X---7---9---", 0.58f, 3, 0.58f, -12.0f);
        addFx(p, 0, 4,  5, "567898765678"); // Flanger
        addFx(p, 1, 14, 6, "---7-----8--"); // Pitch/Micro
        return p;
    }
    case 43: // DPR Black Sun Swell: glacial breathing swells + grain + chorus + reverb
    {
        auto p = makeBlankPreset(4, 8, 0, 0.00f, 0.44f, 0.58f, 0.95f, 5);
        setGate(p, "579X579X", "369X963-", "-369X963", 1, 8, 0.72f, 0.86f, 0.62f);
        addFx(p, 0, 11, 9, "--78--9X"); // Grain
        addFx(p, 1, 2,  10, "77889988"); // Chorus
        addFx(p, 2, 18, 9, "----89--"); // Reverb
        return p;
    }

    // ---- PROGRESSIVE (44..47) ----
    case 44: // PRG Horizon Pulse: uplifting wide stereo trance gate + chorus + delay
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.14f, 0.68f, 1.0f, 0);
        setGate(p, "X8X7X9X8X8X7X9XX", "X-XX-XX-X-XX-XXX", "XX-XX-X-XX-XX-XX", 4, 16, 0.84f, 0.52f, 0.16f);
        addFx(p, 0, 2,  1, "6677887766778899"); // Chorus
        addFx(p, 1, 17, 1, "---7-------8----"); // Delay
        return p;
    }
    case 45: // PRG Velvet Filter: lush silky LP filter sweep + phaser + reverb
    {
        auto p = makeBlankPreset(6, 16, 0, 0.06f, 0.28f, 0.62f, 1.0f, 5);
        setFilt(p, "456789X98765468X", 0, 0.64f, 0.36f);
        setRev(p, "----6-------8---", 0, 0.42f, 0.68f, 0.65f, 24.0f, 200.0f, 11000.0f, 1.35f);
        addFx(p, 0, 3,  1, "5678987656789X87"); // Phaser
        return p;
    }
    case 46: // PRG Dotted Shimmer: shimmering 1/8D echo + octave grain + pitch/micro
    {
        auto p = makeBlankPreset(14, 16, 0, 0.00f, 0.24f, 0.60f, 1.0f, 4);
        setEcho(p, "X---8---X---9---", 0.56f, 2, 0.54f, 12.0f);
        setRev(p, "--7---8---7---9-", 2, 0.46f, 0.78f, 0.72f, 30.0f, 260.0f, 13000.0f, 1.50f);
        addFx(p, 0, 11, 2, "---7-------8----"); // Grain
        addFx(p, 1, 14, 2, "------7-------9-"); // Pitch/Micro
        return p;
    }
    case 47: // PRG Dawn Ratchet: melodic rising ratchets + tune + tremolo
    {
        auto p = makeBlankPreset(6, 16, 0, 0.08f, 0.14f, 0.66f, 1.0f, 2);
        setTime(p, "------3-----6-89", 0, 0.90f, 0.45f);
        setPitch(p, "0-4-7-C-0-4-7-9-", nullptr, "-6---6---7---7--", 2.0f, 11, 4, 0.0f);
        addFx(p, 0, 6,  2, "5678765678987654"); // Tremolo
        return p;
    }

    // ---- PSYGRESSIVE (48..51) ----
    case 48: // PSG Forest KBBB: organic forest psy pulse + formant + filter + drive
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.06f, 0.78f, 1.0f, 0);
        setGate(p, "-X89-X78-X89-X9X", "-XXX-XXX-XXX-XXX", "-XX--XXX-XX--XXX", 4, 16, 0.88f, 0.48f, 0.08f);
        addFx(p, 0, 16, 4, "-768-789-768-89X"); // Formant
        addFx(p, 1, 7,  9, "57865896578769X7"); // Filter
        addFx(p, 2, 1,  16, "----6-------8---"); // Distortion (Console Warm)
        return p;
    }
    case 49: // PSG Tribal Tom Chop: percussive tom-like chop + transient + EQ + delay
    {
        auto p = makeBlankPreset(6, 16, 0, 0.22f, 0.05f, 0.76f, 1.0f, 1);
        setChop(p, "X--7--8-X--7-9X-", 0.56f, 34.0f, 0.25f, -5.0f, 0.22f, 0.88f, 0.55f);
        addFx(p, 0, 15, 4, "X--8--8-X--8--9-"); // Transient
        addFx(p, 1, 8,  8, "7---6---8---7---"); // EQ
        addFx(p, 2, 17, 7, "------8-------9-"); // Delay
        return p;
    }
    case 50: // PSG Liquid Acid: squelchy acid tune + hold + phaser + distortion
    {
        auto p = makeBlankPreset(6, 16, 0, 0.04f, 0.08f, 0.76f, 1.0f, 0);
        setPitch(p, "0-03-70-0-05-A7-", "-7--6---8--7----", "-8---8---9---8--", 3.0f, 11, 5, 0.0f);
        setFilt(p, "496X58794X68597X", 0, 0.84f, 0.80f);
        addFx(p, 0, 3,  6, "678987656789X876"); // Phaser
        addFx(p, 1, 1,  7, "8---7---9---X---"); // Distortion (Diode)
        return p;
    }
    case 51: // PSG Seven Spiral: 7-step spiral echo + metallizer + flanger
    {
        auto p = makeBlankPreset(6, 7, 0, 0.00f, 0.10f, 0.72f, 1.0f, 4);
        setEcho(p, "X--8--9", 0.54f, 1, 0.52f, 7.0f);
        setChop(p, "---6--8", 0.42f, 38.0f, 0.45f, 12.0f, 0.35f, 0.80f, 0.75f);
        addFx(p, 0, 13, 9, "7-8-6-9"); // Metallizer
        addFx(p, 1, 4,  6, "5678987"); // Flanger
        return p;
    }

    // ---- TECHNO EXPANSION (52..55) ----
    case 52: // TEK Industrial Stomp: raw warehouse stomp + drive + compressor + bitcrusher
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.03f, 0.86f, 1.0f, 0);
        setGate(p, "X-85X-86X-85X-97", "X-XX-X-XX-XX-X-X", "X-X-XX-XX-X-XX-X", 4, 16, 0.84f, 0.44f, 0.05f);
        addFx(p, 0, 1,  1, "9-6-9-6-9-6-9-8-"); // Distortion (Hard Clip)
        addFx(p, 1, 19, 8, "X---X---X---X---"); // Compressor
        addFx(p, 2, 5,  9, "----7-------89--"); // Bitcrusher
        return p;
    }
    case 53: // TEK Warehouse Rumble: dark low-passed rumble reverb + distortion + EQ
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.24f, 0.82f, 1.0f, 3);
        setRev(p, "964296429642X753", 1, 0.58f, 0.76f, 0.60f, 14.0f, 45.0f, 950.0f, 1.10f);
        addFx(p, 0, 1,  6, "6677667777888899"); // Distortion (Fuzz)
        addFx(p, 1, 8,  1, "8888888899999999"); // EQ
        return p;
    }
    case 54: // TEK Drum Ratchet: mechanical ratchet fills + stutter + transient
    {
        auto p = makeBlankPreset(6, 16, 0, 0.06f, 0.02f, 0.78f, 1.0f, 2);
        setTime(p, "---4---5---6--8X", 0, 0.94f, 0.35f);
        addFx(p, 0, 10, 7, "---7---8---7--XX"); // Stutter
        addFx(p, 1, 15, 8, "X---8---X---9---"); // Transient
        return p;
    }
    case 55: // TEK Metal Perc Grid: resonant metallic percussion + acid HP + metallizer + ring
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.03f, 0.76f, 1.0f, 2);
        setGate(p, "X-7-X-8-X-7-X-97", "X--XX-X-X--XX-XX", "X-X-X--XX-X-X--X", 4, 16, 0.86f, 0.32f, 0.05f);
        setFilt(p, "859685X6859796X8", 2, 0.68f, 0.70f);
        addFx(p, 0, 13, 1, "X-6-9-6-X-6-9-8-"); // Metallizer
        addFx(p, 1, 12, 9, "---7-------8----"); // Ring Mod
        return p;
    }

    // ---- PSYTECHNO (56..59) ----
    case 56: // PTE Acid Torque FX: resonant bandpass + octave echo + distortion + formant
    {
        auto p = makeBlankPreset(6, 16, 0, 0.04f, 0.06f, 0.76f, 1.0f, 0);
        setFilt(p, "495X48695X68497X", 1, 0.76f, 0.80f);
        setEcho(p, "---8-------9---8", 0.44f, 2, 0.46f, 12.0f);
        addFx(p, 0, 1,  8, "75867596758786X7"); // Distortion (Sine Fold)
        addFx(p, 1, 16, 8, "--7---8---7---9-"); // Formant
        return p;
    }
    case 57: // PTE Shadow Glitch: micro-stutter chop + ring mod + stutter + tape
    {
        auto p = makeBlankPreset(6, 16, 0, 0.08f, 0.05f, 0.74f, 1.0f, 1);
        setChop(p, "--8---7---9--8X-", 0.60f, 26.0f, 0.48f, 0.0f, 0.38f, 0.85f, 0.70f);
        addFx(p, 0, 12, 3, "--8---7---9---X-"); // Ring Mod
        addFx(p, 1, 10, 8, "-------8------9X"); // Stutter
        addFx(p, 2, 9,  5, "------------678-"); // Tape Stop
        return p;
    }
    case 58: // PTE Tunnel Shift: pitch-shifted echo + cathedral + pitch/micro + chorus
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.18f, 0.66f, 1.0f, 5);
        setEcho(p, "X---6---X---7---", 0.56f, 3, 0.66f, -5.0f);
        setRev(p, "--6-------8-----", 4, 0.38f, 0.74f, 0.68f, 32.0f, 180.0f, 7200.0f, 1.40f);
        addFx(p, 0, 14, 5, "---7---7---8--9-"); // Pitch/Micro
        addFx(p, 1, 2,  7, "5566778866778899"); // Chorus
        return p;
    }
    case 59: // PTE Polyrhythm 5: 5-step hypnotic filter + drive + phaser
    {
        auto p = makeBlankPreset(6, 5, 0, 0.00f, 0.06f, 0.76f, 1.0f, 0);
        setFilt(p, "596X7", 0, 0.66f, 0.64f);
        addFx(p, 0, 1,  2, "85769"); // Distortion (Foldback)
        addFx(p, 1, 3,  7, "68597"); // Phaser
        return p;
    }

    // ---- PSYTECH (60..63) ----
    case 60: // PTC Minimal Clicks: surgical micro-gate + transient + EQ
    {
        auto p = makeBlankPreset(6, 16, 0, 0.26f, 0.03f, 0.78f, 1.0f, 0);
        setGate(p, "X-6-X8-6X-6-X9-7", "X---X-X-X---X-XX", "X-X---X-X-X---X-", 4, 16, 0.88f, 0.28f, 0.06f);
        addFx(p, 0, 15, 6, "X-7-X-8-X-7-X-9-"); // Transient
        addFx(p, 1, 8,  9, "7---7---8---9---"); // EQ
        return p;
    }
    case 61: // PTC Tribal Swing: swung percussion weave + echo + flanger + tremolo
    {
        auto p = makeBlankPreset(6, 16, 0, 0.34f, 0.08f, 0.72f, 1.0f, 4);
        setEcho(p, "---7---8---7---9", 0.46f, 1, 0.52f, 0.0f);
        addFx(p, 0, 4,  2, "5-7-6-8-5-7-6-9-"); // Flanger
        addFx(p, 1, 6,  8, "7685769576858796"); // Tremolo
        return p;
    }
    case 62: // PTC Grain Dust: subtle octave granular sparkle + grain + reverb + chorus
    {
        auto p = makeBlankPreset(6, 16, 0, 0.08f, 0.16f, 0.64f, 1.0f, 1);
        setChop(p, "---7---6---8---9", 0.44f, 42.0f, 0.40f, 12.0f, 0.55f, 0.78f, 0.82f);
        addFx(p, 0, 11, 3, "---6---7---8---9"); // Grain
        addFx(p, 1, 18, 2, "------7-------8-"); // Reverb
        return p;
    }
    default: // 63: PTC Dark Drum Break: tape-stop + formant + bitcrusher + compressor
    {
        auto p = makeBlankPreset(6, 16, 0, 0.14f, 0.05f, 0.80f, 1.0f, 3);
        setGate(p, "X-8-6X-8X-8-69X-", "X-XX-XX-X-XX-X-X", "X-X-XXX-X-X-XX-X", 4, 16, 0.76f, 0.46f, 0.07f);
        addFx(p, 0, 9,  6, "------------789X"); // Tape Stop
        addFx(p, 1, 16, 10, "X-6-8-6-X-6-9---"); // Formant
        addFx(p, 2, 5,  2, "------7-------8-"); // Bitcrusher
        return p;
    }
    }
}
} // namespace

juce::StringArray GlitchStepEngine::getPresetNames()
{
    return {
        "Tribal Pulse", "Minimal Micro Lead", "Shaman Dub Throw", "Neuro Glitch Cut",
        "Hypno Euclidean", "Acid Micro Arp", "Liquid Space Chop", "Broken Jungle",
        "Afro Clave Lead", "Tech Roller FX", "Ambient Swarm", "Cyber Stutter",
        "Ratchet Oracle", "Glyph Bender", "Hold The Void", "Copper Arp",
        "Cinnabar Stabs", "Verdigris Drift", "Sigil Roller", "Moon Phase Dub",
        "Hex Ratchet", "Triad Ascend", "Black Sun Pulse", "Aether Crush",
        "Sidechain Pump", "Trance Gate 16", "Swell Tide", "Five Step Loop",
        "Seven Drift", "Quartal Skip", "Dub Chords", "Ritual Stutter",
        "Grain Cloud", "Octave Shards", "Sub Granulator", "Scatter Rain",
        "Clave Stabs", "Half-Time Breath", "Gallop Rests", "Broken Machine",
        "Call & Response", "Octave Answer", "Dub Answer", "Fifth Ladder",
        // Style bank (makeStylePreset)
        "TEK  Hypno Sixteenths", "TEK  Rolling Offbeat", "TEK  Warehouse Pump", "TEK  Dotted Stab 3/16",
        "TEK  Twelve Over Sixteen", "TEK  Ratchet Rattle", "TEK  Talking Filter", "TEK  Tunnel Echo",
        "PSY  Rolling KBBB", "PSY  Gallop KBB-", "PSY  Triplet Roll", "PSY  Formant Roll",
        "PSY  Night Pulse", "PSY  Fifteen Step Drift", "PSY  Bend Roll", "PSY  Echo Roll",
        "DRK  Minor Second Pulse", "DRK  Tritone Hook", "DRK  Fourteen Shadow", "DRK  Hall Throws",
        "DRK  Dotted Crawler", "DRK  Octave Drop", "DRK  Crushed Pulse", "DRK  Swell Grind",
        "ZEN  Five Against Four", "ZEN  Seven Glass", "ZEN  Eleven Drops", "ZEN  Sparse Space",
        "ZEN  Granular Hiccup", "ZEN  Thirteen Wonk", "ZEN  Formant Mutter", "ZEN  Echo Maze",
        "HQ   Tight Pulse 3-3-2", "HQ   Dark Tonal Grid", "HQ   Groove Lock", "HQ   Pulse 12 on 16",
        "HQ   Knock Gate", "HQ   Driven Accents", "HQ   Minor Third Bounce", "HQ   Shadow Ratchet",
        // Dark Progressive, Progressive, Psygressive, Techno, Psytechno, Psytech expansion (+24)
        "DPR  Abyssal Gate", "DPR  Subterranean Chop", "DPR  Nocturne Echo", "DPR  Black Sun Swell",
        "PRG  Horizon Pulse", "PRG  Velvet Filter", "PRG  Dotted Shimmer", "PRG  Dawn Ratchet",
        "PSG  Forest KBBB", "PSG  Tribal Tom Chop", "PSG  Liquid Acid", "PSG  Seven Spiral",
        "TEK  Industrial Stomp", "TEK  Warehouse Rumble", "TEK  Drum Ratchet", "TEK  Metal Perc Grid",
        "PTE  Acid Torque FX", "PTE  Shadow Glitch", "PTE  Tunnel Shift", "PTE  Polyrhythm 5",
        "PTC  Minimal Clicks", "PTC  Tribal Swing", "PTC  Grain Dust", "PTC  Dark Drum Break"
    };
}

// Classic bank (indices 0..43) + Style bank (44..107) — 108 varied, focused FX-SEQ presets
GlitchStepEngine::Params GlitchStepEngine::getPreset(int presetIndex) noexcept
{
    if (presetIndex >= numClassicPresets)
        return makeStylePreset(juce::jlimit(0, numStylePresets - 1, presetIndex - numClassicPresets));

    switch (juce::jlimit(0, numClassicPresets - 1, presetIndex))
    {
    case 0: // Tribal Pulse: earthy tribal stereo gate + ratchets + transient + EQ
    {
        auto p = makeBlankPreset(6, 16, 0, 0.22f, 0.06f, 0.72f, 1.0f, 0);
        setGate(p, "X5849684X5849-XX", "X-XX--X-X-XX--XX", "X--XX-X-X--XX-X-", 4, 16, 0.78f, 0.46f, 0.10f);
        setFilt(p, "94795849857X684X", 0, 0.50f, 0.46f);
        setTime(p, "-------------3-6", 0, 0.90f, -0.20f);
        addFx(p, 0, 15, 1, "8---7---8---7-9-"); // Transient
        addFx(p, 1, 8,  0, "6---6---7---8---"); // EQ
        return p;
    }
    case 1: // Minimal Micro Lead: clean micro-gate + dotted echo + phaser + compressor
    {
        auto p = makeBlankPreset(6, 16, 0, 0.16f, 0.05f, 0.76f, 1.0f, 4);
        setGate(p, "X-59--8-X--9--6-", "X--X--X-X--X--X-", "X--X--X---XX--X-", 4, 16, 0.74f, 0.42f, 0.08f);
        setEcho(p, "---X------X-----", 0.46f, 2, 0.38f, 0.0f);
        addFx(p, 0, 3,  0, "5676567867876789"); // Phaser
        addFx(p, 1, 19, 0, "8---7---8---9---"); // Compressor
        return p;
    }
    case 2: // Shaman Dub Throw: spring dub reverb + dotted echo + grain + tape + delay (no gate!)
    {
        auto p = makeBlankPreset(20, 16, 0, 0.28f, 0.18f, 0.68f, 1.0f, 5);
        setRev(p, "--X9----8-X9--7-", 3, 0.60f, 0.74f, 0.90f, 24.0f, 220.0f, 6200.0f, 1.30f);
        setEcho(p, "--X-------X-----", 0.56f, 3, 0.54f, 0.0f);
        addFx(p, 0, 11, 0, "--7---8---9---6-"); // Grain
        addFx(p, 1, 9,  0, "------------678-"); // Tape Stop
        addFx(p, 2, 17, 4, "----7-------8---"); // Delay
        return p;
    }
    case 3: // Neuro Glitch Cut: aggressive chopper + ratchets + pitch dives + stutter + formant + drive
    {
        auto p = makeBlankPreset(6, 16, 0, 0.08f, 0.03f, 0.84f, 1.0f, 2);
        setChop(p, "5X89397X4X8959XX", 0.72f, 26.0f, 0.64f, 0.0f, 0.40f, 0.92f, 0.65f);
        setTime(p, "---3--6----6-99-", 1, 0.85f, -0.30f);
        setPitch(p, nullptr, "---d-------e--Z-", nullptr, 5.0f, 2, 6, 0.0f);
        addFx(p, 0, 10, 0, "-7-8--7--8-9--X-"); // Stutter
        addFx(p, 1, 16, 0, "--6--7----7--9--"); // Formant
        addFx(p, 2, 1,  3, "8--7----9--8--X-"); // Distortion (Rectify)
        return p;
    }
    case 4: // Hypno Euclidean: 12-step polymetric stereo gate + bandpass + metallizer + phaser
    {
        auto p = makeBlankPreset(6, 12, 0, 0.14f, 0.08f, 0.70f, 1.0f, 1);
        setGate(p, "X-87-97-X-89", "X-XX-XX-X-XX", "X--XX-XX-X-X", 4, 12, 0.78f, 0.48f, 0.10f);
        setFilt(p, "93783893849X", 1, 0.58f, 0.54f);
        addFx(p, 0, 13, 0, "7----7---89-"); // Metallizer
        addFx(p, 1, 3,  3, "567876567898"); // Phaser
        return p;
    }
    case 5: // Acid Micro Arp: 16-step evolving acid melody + slides + LP filter + drive + formant
    {
        auto p = makeBlankPreset(6, 16, 0, 0.18f, 0.06f, 0.78f, 1.0f, 0);
        setPitch(p, "03-703-A05-7C73-", nullptr, "-7---7---8---8--", 3.0f, 9, 5, 0.0f);
        setFilt(p, "4963X5845X74X695", 0, 0.78f, 0.78f);
        addFx(p, 0, 1,  0, "8---9---8---X---"); // Distortion (Warm Tube)
        addFx(p, 1, 16, 2, "-76-8-7--87-9-8-"); // Formant
        return p;
    }
    case 6: // Liquid Space Chop: dreamy 14-step reverse cloud + shimmer + chorus + grain + reverb
    {
        auto p = makeBlankPreset(5, 14, 0, 0.08f, 0.28f, 0.60f, 0.95f, 5);
        setChop(p, "63784648647958", 0.58f, 92.0f, 0.58f, 12.0f, 0.50f, 0.85f, 0.80f);
        setRev(p, "58593896585949", 2, 0.62f, 0.78f, 0.72f, 28.0f, 220.0f, 11000.0f, 1.45f);
        addFx(p, 0, 2,  0, "56765678678976"); // Chorus
        addFx(p, 1, 11, 1, "--6--7-8--7--9"); // Grain
        addFx(p, 2, 18, 0, "----7-----89--"); // Reverb
        return p;
    }
    case 7: // Broken Jungle: swung breakbeat gate + triplet ratchets + stutter + tape + bitcrusher
    {
        auto p = makeBlankPreset(6, 16, 0, 0.30f, 0.04f, 0.82f, 1.0f, 3);
        setGate(p, "X4-95-84X-49-X6X", "X--X-XX-X--X-XXX", "X-X--X-XX-X--XX-", 4, 16, 0.82f, 0.42f, 0.06f);
        setTime(p, "------3-----6996", 2, 0.92f, 0.35f);
        addFx(p, 0, 10, 2, "---7---8---8-9X-"); // Stutter
        addFx(p, 1, 9,  1, "-------------689"); // Tape Stop
        addFx(p, 2, 5,  0, "------7-----8-9-"); // Bitcrusher
        return p;
    }
    case 8: // Afro Clave Lead: crisp clave pulse + short echo + transient + chorus + EQ
    {
        auto p = makeBlankPreset(6, 16, 0, 0.24f, 0.06f, 0.74f, 1.0f, 0);
        setGate(p, "X--9--9-X--9-7-8", "X--X--X-X--X--X-", "X--X--X---XX--X-", 4, 16, 0.78f, 0.44f, 0.08f);
        setEcho(p, "------X-------X-", 0.34f, 1, 0.32f, 0.0f);
        addFx(p, 0, 15, 0, "8--7--7-9--7--8-"); // Transient
        addFx(p, 1, 2,  2, "----6-------7---"); // Chorus
        addFx(p, 2, 8,  3, "7--6--7-8--6--7-"); // EQ
        return p;
    }
    case 9: // Tech Roller FX: driving 16th filter climb + gate + compressor + distortion + tape
    {
        auto p = makeBlankPreset(6, 16, 0, 0.14f, 0.05f, 0.80f, 1.0f, 0);
        setGate(p, "X685X684X785X796", "XXXX-XXXXXXX-XXX", "XXXXXXXX-XXXXXXX", 4, 16, 0.68f, 0.56f, 0.10f);
        setFilt(p, "857968597689899X", 0, 0.64f, 0.58f);
        addFx(p, 0, 19, 2, "8---8---8---9---"); // Compressor
        addFx(p, 1, 1,  5, "----6-------7-8-"); // Distortion (Tape Sat)
        addFx(p, 2, 9,  3, "--------------79"); // Tape Stop
        return p;
    }
    case 10: // Ambient Swarm: 13-step granular cathedral cloud + grain + chorus + tremolo + reverb
    {
        auto p = makeBlankPreset(20, 13, 0, 0.00f, 0.36f, 0.56f, 0.92f, 5);
        setChop(p, "748695768597X", 0.70f, 108.0f, 0.75f, 7.0f, 0.70f, 0.88f, 0.92f);
        setRev(p, "687958976897X", 4, 0.68f, 0.86f, 0.68f, 44.0f, 200.0f, 10500.0f, 1.55f);
        addFx(p, 0, 11, 4, "6-7-8-7-9-8-X"); // Grain
        addFx(p, 1, 2,  3, "7766887799887"); // Chorus
        addFx(p, 2, 6,  0, "--567--678--7"); // Tremolo
        addFx(p, 3, 18, 1, "----7---8---9"); // Reverb
        return p;
    }
    case 11: // Cyber Stutter: 1/16T glitch stutter + octave sparks + stutter + bitcrusher + ring
    {
        auto p = makeBlankPreset(21, 16, 0, 0.00f, 0.03f, 0.80f, 1.0f, 1);
        setTime(p, "--6--3--9---69-9", 1, 0.88f, 0.25f);
        setPitch(p, "-------C------7C", nullptr, nullptr, 2.0f, 2, 6, 0.0f);
        addFx(p, 0, 10, 5, "-878-7-8-989-8-X"); // Stutter
        addFx(p, 1, 5,  1, "------7-----89--"); // Bitcrusher
        addFx(p, 2, 12, 0, "---6------7---9-"); // Ring Mod
        return p;
    }
    case 12: // Ratchet Oracle: evolving ratchets + clean gate + delay + filter
    {
        auto p = makeBlankPreset(6, 16, 0, 0.10f, 0.06f, 0.72f, 1.0f, 0);
        setTime(p, "-3-6-3-9-3-6--99", 0, 0.90f, -0.30f);
        setGate(p, "X7-8X6-9X7-8X9-X", "X-XX-XX-X-XX-XXX", "X-XX-XX-X-XX-XXX", 4, 16, 0.64f, 0.48f, 0.10f);
        addFx(p, 0, 17, 0, "---7-------8----"); // Delay
        addFx(p, 1, 7,  0, "678767897898789X"); // Filter
        return p;
    }
    case 13: // Glyph Bender: expressive pitch-bend lead + pitch/micro + phaser + flanger
    {
        auto p = makeBlankPreset(6, 16, 0, 0.12f, 0.14f, 0.68f, 1.0f, 2);
        setPitch(p, "0--3--0--7--0--5", "-X-f-7-Z-e-8-d-X", nullptr, 4.0f, 3, 1, 0.0f);
        addFx(p, 0, 14, 0, "-7-6-7-8-8-7-8-9"); // Pitch/Micro
        addFx(p, 1, 3,  1, "---6---7---7---9"); // Phaser
        addFx(p, 2, 4,  0, "----567-----678-"); // Flanger
        return p;
    }
    case 14: // Hold The Void: legato cathedral drones + tune + hold + grain + reverb
    {
        auto p = makeBlankPreset(5, 16, 0, 0.00f, 0.34f, 0.58f, 0.95f, 5);
        setPitch(p, "00700e0C00500l07", nullptr, "9989989999899899", 2.0f, 10, 4, 0.0f);
        setRev(p, "567867895678789X", 4, 0.64f, 0.88f, 0.64f, 46.0f, 160.0f, 8800.0f, 1.50f);
        addFx(p, 0, 11, 6, "---7--6----8--9-"); // Grain
        addFx(p, 1, 18, 3, "----67------78--"); // Reverb
        return p;
    }
    case 15: // Copper Arp: 16-step ascending/answering minor arpeggio + echo + pitch + chorus
    {
        auto p = makeBlankPreset(6, 16, 0, 0.08f, 0.08f, 0.70f, 1.0f, 4);
        setPitch(p, "037C7A73037CA753", nullptr, "-6---6---7---6--", 2.0f, 8, 1, 0.0f);
        setEcho(p, "---X-------X----", 0.38f, 2, 0.36f, 0.0f);
        addFx(p, 0, 14, 1, "---6---7---8---9"); // Pitch/Micro
        addFx(p, 1, 2,  8, "5676567656787654"); // Chorus
        return p;
    }
    case 16: // Cinnabar Stabs: sparse industrial stabs + acid HP + ring mod + drive + transient
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.04f, 0.82f, 1.0f, 3);
        setGate(p, "X--9--9-X--9--X-", "X--X--X-X--X--X-", "X--X--X-X--X--X-", 4, 16, 0.84f, 0.36f, 0.06f);
        setFilt(p, "94494494944944X4", 2, 0.62f, 0.64f);
        addFx(p, 0, 12, 1, "7--7--8-8--7--9-"); // Ring Mod
        addFx(p, 1, 1,  4, "X--8--9-X--8--X-"); // Distortion (Bitcrush)
        addFx(p, 2, 15, 9, "9--8--8-9--8--9-"); // Transient
        return p;
    }
    case 17: // Verdigris Drift: 10-step drifting bends + shimmer + flanger + tremolo + chorus
    {
        auto p = makeBlankPreset(5, 10, 0, 0.06f, 0.30f, 0.60f, 0.94f, 5);
        setPitch(p, nullptr, "5-c-7-e-9-", "8-8-8-9-9-", 2.5f, 10, 4, 0.0f);
        setRev(p, "--78--89--", 2, 0.56f, 0.80f, 0.70f, 32.0f, 240.0f, 11500.0f, 1.45f);
        addFx(p, 0, 4,  1, "5678657897"); // Flanger
        addFx(p, 1, 6,  1, "4687568975"); // Tremolo
        addFx(p, 2, 2,  11, "6677887766"); // Chorus
        return p;
    }
    case 18: // Sigil Roller: tight rolling LP filter + stereo offbeat gate + EQ + compressor
    {
        auto p = makeBlankPreset(6, 16, 0, 0.14f, 0.06f, 0.78f, 1.0f, 0);
        setGate(p, "X685X685X786X797", "X-XX-XX-X-XX-XX-", "-XX-XX-X-XX-XX-X", 4, 16, 0.72f, 0.52f, 0.10f);
        setFilt(p, "857968597689789X", 0, 0.62f, 0.56f);
        addFx(p, 0, 8,  5, "7---6---8---7---"); // EQ
        addFx(p, 1, 19, 4, "8---8---9---9---"); // Compressor
        return p;
    }
    case 19: // Moon Phase Dub: 1/8D dub throws + spring + phaser + tremolo + delay
    {
        auto p = makeBlankPreset(14, 16, 0, 0.16f, 0.20f, 0.66f, 1.0f, 4);
        setEcho(p, "--X-------X---X-", 0.60f, 2, 0.54f, 0.0f);
        setRev(p, "--9-------9---8-", 3, 0.52f, 0.74f, 0.86f, 28.0f, 240.0f, 5800.0f, 1.30f);
        addFx(p, 0, 3,  10, "--7---8---9---7-"); // Phaser
        addFx(p, 1, 6,  4,  "---567----6789--"); // Tremolo
        addFx(p, 2, 17, 10, "--8-------8-----"); // Delay
        return p;
    }
    case 20: // Hex Ratchet: escalating 16-step ratchet staircase + chop + stutter + bitcrusher
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.04f, 0.78f, 1.0f, 2);
        setTime(p, "-3-3-639-3-63999", 2, 0.92f, 0.45f);
        setChop(p, "--5-6-78--6-789X", 0.52f, 28.0f, 0.42f, 0.0f, 0.30f, 0.90f, 0.60f);
        addFx(p, 0, 10, 9, "-6-6-789-7-8-9XX"); // Stutter
        addFx(p, 1, 5,  5, "-----678-----89X"); // Bitcrusher
        return p;
    }
    case 21: // Triad Ascend: major triad phrase + hold + chorus + delay + reverb
    {
        auto p = makeBlankPreset(6, 16, 0, 0.08f, 0.14f, 0.64f, 1.0f, 4);
        setPitch(p, "047C47CC047C9740", nullptr, "---8---X---8--9-", 2.0f, 10, 4, 0.0f);
        addFx(p, 0, 2,  4, "5667788756677898"); // Chorus
        addFx(p, 1, 17, 11, "---7-------8----"); // Delay
        addFx(p, 2, 18, 5, "------7-------9-"); // Reverb
        return p;
    }
    case 22: // Black Sun Pulse: sub-octave pulses + dark gate + ring mod + drive + filter
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.05f, 0.80f, 1.0f, 3);
        setPitch(p, "l000l007l000l0e0", nullptr, nullptr, 2.0f, 11, 15, 0.0f);
        setGate(p, "X876X879X876X98X", "X-XXX-X-X-XXX-XX", "X-XX-XX-X-XX-XXX", 4, 16, 0.76f, 0.52f, 0.09f);
        addFx(p, 0, 12, 6, "7---7--68---8--9"); // Ring Mod
        addFx(p, 1, 1,  9, "9---8---X---9---"); // Distortion (Amp Grit)
        addFx(p, 2, 7,  3, "567867895678789X"); // Filter
        return p;
    }
    case 23: // Aether Crush: chaotic 4-FX glitch swarm + chop + time + crush + ring + grain + flanger
    {
        auto p = makeBlankPreset(6, 16, 0, 0.08f, 0.05f, 0.78f, 1.0f, 1);
        setChop(p, "6958796X68597X8X", 0.64f, 24.0f, 0.68f, 5.0f, 0.65f, 0.85f, 0.85f);
        setTime(p, "-3---6-3--6--9-6", 3, 0.76f, 0.0f);
        addFx(p, 0, 5,  8, "6--7--8--7--8-9X"); // Bitcrusher
        addFx(p, 1, 12, 10, "-7-6-7-8-8-7-8-9"); // Ring Mod
        addFx(p, 2, 11, 7, "--7---8---7---9-"); // Grain
        addFx(p, 3, 4,  8, "---6---7---7---8"); // Flanger
        return p;
    }
    case 24: // Sidechain Pump: smooth 4-on-the-floor ducking pump + compressor + EQ
    {
        auto p = makeBlankPreset(6, 8, 0, 0.00f, 0.24f, 0.76f, 1.0f, 0);
        setGate(p, "9X989X98", "-XXX-XXX", "-XXX-XXX", 4, 8, 0.88f, 0.78f, 0.44f);
        addFx(p, 0, 19, 5, "9---9---"); // Compressor
        addFx(p, 1, 8,  2, "66776677"); // EQ
        return p;
    }
    case 25: // Trance Gate 16: wide stereo syncopated trance gate + formant + chorus + delay
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.06f, 0.76f, 1.0f, 0);
        setGate(p, "X9X8X9X7X9X8X9XX", "X-XX-XX-X-XX-XXX", "XX-X-XXX-XX-X-XX", 4, 16, 0.90f, 0.46f, 0.09f);
        addFx(p, 0, 16, 11, "---6---7---7---9"); // Formant
        addFx(p, 1, 2,  6,  "----67------789-"); // Chorus
        addFx(p, 2, 17, 1,  "------7-------8-"); // Delay
        return p;
    }
    case 26: // Swell Tide: slow breathing stereo swells + cathedral + tremolo + flanger
    {
        auto p = makeBlankPreset(5, 8, 0, 0.00f, 0.42f, 0.58f, 0.95f, 5);
        setGate(p, "468X579X", "247X247X", "X742247X", 2, 8, 0.78f, 0.84f, 0.60f);
        setRev(p, "--68--7X", 4, 0.62f, 0.84f, 0.72f, 40.0f, 180.0f, 9200.0f, 1.48f);
        addFx(p, 0, 6,  6, "56789876"); // Tremolo
        addFx(p, 1, 4,  4, "---678--"); // Flanger
        return p;
    }
    case 27: // Five Step Loop: 5-step polymetric stereo gate + bandpass + metallizer + crush
    {
        auto p = makeBlankPreset(6, 5, 0, 0.00f, 0.04f, 0.74f, 1.0f, 2);
        setGate(p, "X796X", "X-XX-", "-XX-X", 4, 5, 0.84f, 0.42f, 0.07f);
        setFilt(p, "9584X", 1, 0.64f, 0.60f);
        addFx(p, 0, 13, 4, "7-6-9"); // Metallizer
        addFx(p, 1, 5,  10, "--6-8"); // Bitcrusher
        return p;
    }
    case 28: // Seven Drift: 7-step melodic pentatonic drift + echo + pitch/micro + phaser
    {
        auto p = makeBlankPreset(6, 7, 0, 0.08f, 0.14f, 0.66f, 1.0f, 4);
        setPitch(p, "0257975", nullptr, "-6--7--", 2.0f, 6, 4, 0.0f);
        setEcho(p, "X---8--", 0.44f, 2, 0.44f, 0.0f);
        addFx(p, 0, 14, 3, "--7---8"); // Pitch/Micro
        addFx(p, 1, 3,  11, "5678765"); // Phaser
        return p;
    }
    case 29: // Quartal Skip: offset 12-step loop (start 3) + quartal bends + echo + ring + filter
    {
        auto p = makeBlankPreset(6, 12, 3, 0.06f, 0.10f, 0.70f, 1.0f, 4);
        setPitch(p, "---05A505A75", "---6--d--8--", nullptr, 5.0f, 11, 14, 0.0f);
        setEcho(p, "---X-----X--", 0.44f, 2, 0.42f, 5.0f);
        addFx(p, 0, 12, 11, "---7---6---8"); // Ring Mod
        addFx(p, 1, 7,  8,  "---678987654"); // Filter
        return p;
    }
    case 30: // Dub Chords: swung offbeat skanks + echo + spring + phaser + delay
    {
        auto p = makeBlankPreset(6, 16, 0, 0.24f, 0.12f, 0.70f, 1.0f, 5);
        setGate(p, "--X---X---X---9-", "--X---X---X---X-", "--X---X---X---X-", 4, 16, 0.80f, 0.44f, 0.10f);
        setEcho(p, "--X---X---X-----", 0.56f, 2, 0.52f, 0.0f);
        setRev(p, "--9---8---9---7-", 3, 0.52f, 0.72f, 0.86f, 30.0f, 240.0f, 5400.0f, 1.30f);
        addFx(p, 0, 3,  2, "--6---7---6---8-"); // Phaser
        addFx(p, 1, 17, 3, "--7---7---8---9-"); // Delay
        return p;
    }
    case 31: // Ritual Stutter: 1/16T triplet trance gate + escalating ratchets + stutter + drive + metal
    {
        auto p = makeBlankPreset(21, 12, 0, 0.00f, 0.04f, 0.80f, 1.0f, 3);
        setGate(p, "X8X6X9X7X8XX", "X-XX-XX-XX-X", "XX-X-XX-X-XX", 5, 12, 0.82f, 0.40f, 0.06f);
        setTime(p, "-3--3-69-699", 1, 0.90f, 0.25f);
        addFx(p, 0, 10, 10, "-7-7-6-8-8-X"); // Stutter
        addFx(p, 1, 1,  14, "8--7--8-9--X"); // Distortion (Valve Stage)
        addFx(p, 2, 13, 7,  "---6---7---9"); // Metallizer
        return p;
    }
    case 32: // Grain Cloud: pure ambient granular cloud + grain + pitch/micro + reverb
    {
        auto p = makeBlankPreset(5, 16, 0, 0.00f, 0.34f, 0.56f, 0.92f, 1);
        setChop(p, "768786977687989X", 0.72f, 98.0f, 0.65f, 0.0f, 0.75f, 0.90f, 0.90f);
        addFx(p, 0, 11, 10, "768676878797879X"); // Grain
        addFx(p, 1, 14, 10, "---7-------8----"); // Pitch/Micro
        addFx(p, 2, 18, 6,  "5676567867876789"); // Reverb
        return p;
    }
    case 33: // Octave Shards: 12-step glassy +12st grains + octave sparks + metallizer + pitch + delay
    {
        auto p = makeBlankPreset(6, 12, 0, 0.00f, 0.12f, 0.66f, 1.0f, 1);
        setChop(p, "8-6--8-79-8-", 0.62f, 38.0f, 0.45f, 12.0f, 0.48f, 0.80f, 0.82f);
        setPitch(p, "0--C--0--C--", nullptr, nullptr, 2.0f, 6, 7, 0.0f);
        addFx(p, 0, 13, 10, "8-7--8-79-8-"); // Metallizer
        addFx(p, 1, 14, 8,  "7----8---9--"); // Pitch/Micro
        addFx(p, 2, 17, 6,  "---7-----8--"); // Delay
        return p;
    }
    case 34: // Sub Granulator: dark -12st grain bed + warm LP + EQ + compressor (no gate!)
    {
        auto p = makeBlankPreset(5, 16, 0, 0.00f, 0.22f, 0.76f, 1.0f, 0);
        setChop(p, "8675867687859786", 0.58f, 84.0f, 0.30f, -12.0f, 0.35f, 0.92f, 0.45f);
        setFilt(p, "6575647565867687", 0, 0.48f, 0.34f);
        addFx(p, 0, 8,  10, "8888888888888888"); // EQ
        addFx(p, 1, 19, 9,  "7777888877779999"); // Compressor
        return p;
    }
    case 35: // Scatter Rain: 15-step +7st stereo droplets + shimmer + tremolo + grain + chorus
    {
        auto p = makeBlankPreset(6, 15, 0, 0.00f, 0.20f, 0.62f, 0.96f, 1);
        setChop(p, "77-87-8887-97-9", 0.64f, 48.0f, 0.55f, 7.0f, 0.82f, 0.70f, 0.96f);
        setRev(p, "--6---7---8---9", 2, 0.54f, 0.76f, 0.78f, 26.0f, 280.0f, 12500.0f, 1.50f);
        addFx(p, 0, 6,  9,  "-67-87-6-78-98-"); // Tremolo
        addFx(p, 1, 11, 11, "77-87-8887-97-X"); // Grain
        addFx(p, 2, 2,  10, "556677665566778"); // Chorus
        return p;
    }
    case 36: // Clave Stabs: crisp son clave stabs + transient + filter + EQ
    {
        auto p = makeBlankPreset(6, 16, 0, 0.14f, 0.04f, 0.78f, 1.0f, 0);
        setGate(p, "X--9--9---9-8---", "X--X--X---X-X---", "X--X--X---X-X---", 4, 16, 0.88f, 0.36f, 0.06f);
        addFx(p, 0, 15, 10, "8--7--8---9-7---"); // Transient
        addFx(p, 1, 7,  5,  "9--7--8---9-7---"); // Filter
        addFx(p, 2, 8,  11, "7--7--8---8-7---"); // EQ
        return p;
    }
    case 37: // Half-Time Breath: slow 1/4 cathedral swells + tape + reverb
    {
        auto p = makeBlankPreset(4, 8, 0, 0.00f, 0.44f, 0.58f, 0.94f, 5);
        setGate(p, "8X7-8X7-", "6X8-6X8-", "8X6-8X6-", 1, 8, 0.74f, 0.80f, 0.56f);
        setRev(p, "47X847X9", 4, 0.64f, 0.86f, 0.76f, 48.0f, 180.0f, 9000.0f, 1.50f);
        addFx(p, 0, 9,  10, "--6---7-"); // Tape Stop
        addFx(p, 1, 18, 10, "-687-698"); // Reverb
        return p;
    }
    case 38: // Gallop Rests: tight stereo gallop + bandpass + transient + flanger
    {
        auto p = makeBlankPreset(6, 16, 0, 0.08f, 0.04f, 0.76f, 1.0f, 0);
        setGate(p, "X-89X---X-89----", "X-XXX---X-XXX---", "X-XX----X-XXX---", 4, 16, 0.86f, 0.42f, 0.07f);
        setFilt(p, "9-68X---9-79----", 1, 0.56f, 0.52f);
        addFx(p, 0, 15, 11, "9---9---9-------"); // Transient
        addFx(p, 1, 4,  10, "--78------89----"); // Flanger
        return p;
    }
    case 39: // Broken Machine: 11-step polyrhythmic glitch machine + time + chop + stutter + tape + crush
    {
        auto p = makeBlankPreset(6, 11, 0, 0.12f, 0.03f, 0.80f, 1.0f, 2);
        setTime(p, "--3-6--6-99", 2, 0.84f, -0.25f);
        setChop(p, "7--6-8--7-X", 0.56f, 28.0f, 0.54f, 0.0f, 0.42f, 0.84f, 0.68f);
        addFx(p, 0, 10, 11, "--7-68--8-X"); // Stutter
        addFx(p, 1, 9,  11, "---------79"); // Tape Stop
        addFx(p, 2, 5,  11, "7---6---8-9"); // Bitcrusher
        return p;
    }
    case 40: // Call & Response: clean 2-beat call + 2-beat echo response + delay + chorus
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.12f, 0.66f, 1.0f, 4);
        setGate(p, "X999----X99-----", "XXXX----XXXX----", "XXXX----XXXX----", 4, 16, 0.88f, 0.78f, 0.14f);
        setEcho(p, "XXXX----XXX-----", 0.88f, 3, 0.22f, 0.0f);
        addFx(p, 0, 17, 1, "----7777----8888"); // Delay
        addFx(p, 1, 2,  1, "----6666----7777"); // Chorus
        return p;
    }
    case 41: // Octave Answer: climbing +12st echo answer + shimmer + pitch/micro
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.14f, 0.64f, 1.0f, 4);
        setGate(p, "X99-----X8------", "XXX-----XXX-----", "XXX-----XXX-----", 4, 16, 0.86f, 0.70f, 0.16f);
        setEcho(p, "XXX-----XX------", 0.84f, 3, 0.38f, 12.0f);
        setRev(p, "---6789----6789-", 2, 0.46f, 0.68f, 0.56f, 30.0f, 240.0f, 12000.0f, 1.48f);
        addFx(p, 0, 14, 11, "777-----88------"); // Pitch/Micro
        return p;
    }
    case 42: // Dub Answer: offbeat dub skanks into dotted filtered echo + spring + formant + phaser
    {
        auto p = makeBlankPreset(6, 16, 0, 0.22f, 0.10f, 0.68f, 1.0f, 5);
        setGate(p, "--X---9---X-----", "--X---X---X-----", "--X---X---X-----", 4, 16, 0.86f, 0.46f, 0.10f);
        setEcho(p, "--X---X---X-----", 0.78f, 2, 0.56f, 0.0f);
        setRev(p, "--96--97--96----", 3, 0.48f, 0.70f, 0.85f, 48.0f, 260.0f, 5200.0f, 1.25f);
        addFx(p, 0, 16, 9, "--7---7---8-----"); // Formant
        addFx(p, 1, 3,  7, "--6---8---7-----"); // Phaser
        return p;
    }
    default: // 43: Fifth Ladder: short calls stacking in +7st fifths + metallizer + filter
    {
        auto p = makeBlankPreset(6, 16, 0, 0.00f, 0.08f, 0.70f, 1.0f, 4);
        setGate(p, "X---9---X-----8-", "X---X---X-----X-", "X---X---X-----X-", 4, 16, 0.88f, 0.40f, 0.09f);
        setEcho(p, "X---X---X-----X-", 0.76f, 1, 0.60f, 7.0f);
        addFx(p, 0, 13, 11, "7---7---8-----9-"); // Metallizer
        addFx(p, 1, 7,  11, "9765976597659876"); // Filter
        return p;
    }
    }
}

GlitchStepEngine::Params GlitchStepEngine::generateSequencerLanes(int grooveIndex, int intervalSetIndex,
                                                                 juce::Random& rng) noexcept
{
    Params p;
    const auto& g = kGrooves[(size_t) juce::jlimit(0, numGrooves - 1, grooveIndex)];
    const auto intervals = getIntervalsForSet(intervalSetIndex);
    const bool melodic = rng.nextFloat() < 0.6f;

    for (int i = 0; i < numSteps; ++i)
    {
        const int m = i & 7;
        const bool downbeat = (i & 3) == 0;

        // Ratchets land on off-beats and get denser towards the end of the bar
        const float ratchetChance = downbeat ? 0.04f : (m >= 6 ? 0.42f : 0.16f);
        p.timeSteps[(size_t) i] = rng.nextFloat() < ratchetChance
            ? (rng.nextFloat() < 0.65f ? 0.3f : (rng.nextFloat() < 0.6f ? 0.6f : 0.95f))
            : 0.0f;

        // Tune stays on the root for the pulse and picks scale tones elsewhere
        float tune = 0.0f;
        if (melodic && ! downbeat && rng.nextFloat() < 0.45f)
        {
            tune = (float) intervals[(size_t) rng.nextInt(3)];
            if (rng.nextFloat() < 0.15f)
                tune -= 12.0f;
        }
        p.tuneSteps[(size_t) i] = juce::jlimit(-12.0f, 12.0f, tune);
        p.accentSteps[(size_t) i] = 0.0f; // ACCENT lane retired from FX-SEQ

        p.bendSteps[(size_t) i] = (! downbeat && rng.nextFloat() < 0.18f)
            ? (rng.nextBool() ? 1.0f : -1.0f) * juce::jmap(rng.nextFloat(), 0.4f, 1.0f)
            : 0.0f;

        p.holdSteps[(size_t) i] = (p.timeSteps[(size_t) i] < 0.1f && rng.nextFloat() < 0.16f)
            ? juce::jmap(rng.nextFloat(), 0.6f, 1.0f)
            : 0.0f;
    }

    return p;
}

GlitchStepEngine::Params GlitchStepEngine::generateMusicalRandom(juce::Random& rng) noexcept
{
    static constexpr std::array<int, 6> musicalDivs { 5, 6, 13, 14, 20, 21 };
    Params p;
    p.enabled = true;
    p.sync = true;
    p.division = musicalDivs[(size_t) rng.nextInt((int) musicalDivs.size())];
    p.lengthChoice = rng.nextFloat() < 0.72f ? 3 : (rng.nextFloat() < 0.65f ? 2 : 1); // mostly 16 or 12 steps
    p.loopStart = 0;
    p.loopLen = getActiveStepCount(p.lengthChoice);
    p.gateMode = rng.nextFloat() < 0.65f ? 0 : 1 + rng.nextInt(3);

    // Trance gate: stereo L/R rhythm built from common cells
    p.gateGrid = 0;
    p.gateSteps = numSteps;
    p.tranceSteps.fill(1.0f);
    p.tranceStepsR.fill(1.0f);
    if (rng.nextFloat() < 0.65f)
    {
        static constexpr std::array<int, 5> grids { 0, 2, 4, 4, 5 };              // Seq Grid, 1/8, 1/16, 1/16 T
        static constexpr std::array<int, 4> lengths { 8, 12, 16, 16 };
        static constexpr std::array<const char*, 8> cells { "X-XX", "XX-X", "X-X-", "-XXX", "XXX-", "X--X", "--X-", "XXXX" };
        p.gateGrid = grids[(size_t) rng.nextInt((int) grids.size())];
        p.gateSteps = lengths[(size_t) rng.nextInt((int) lengths.size())];
        const char* a = cells[(size_t) rng.nextInt((int) cells.size())];
        const char* b = cells[(size_t) rng.nextInt((int) cells.size())];
        const bool stereoSplit = rng.nextFloat() < 0.35f;
        for (int i = 0; i < numSteps; ++i)
        {
            const char c = ((i / 4) % 2 == 0 || i >= 12 ? a : b)[i & 3];
            const float val = c == 'X' ? (rng.nextFloat() < 0.2f ? 0.66f : 1.0f) : 0.0f;
            p.tranceSteps[(size_t) i] = val;
            p.tranceStepsR[(size_t) i] = stereoSplit ? (((i & 1) == 0) ? val : (val > 0.5f ? 0.0f : 1.0f)) : val;
        }
        p.tranceSteps[0] = 1.0f;
        p.tranceStepsR[0] = 1.0f;
    }
    p.timeSet = rng.nextInt(3);
    p.timeChance = rng.nextFloat() < 0.55f ? 1.0f : juce::jmap(rng.nextFloat(), 0.55f, 0.95f);
    p.timeShape = juce::jmap(rng.nextFloat(), -0.55f, 0.55f);
    static constexpr std::array<float, 6> musicalGrainPitches { 0.0f, 0.0f, 12.0f, -12.0f, 7.0f, 5.0f };
    p.grainPitch = musicalGrainPitches[(size_t) rng.nextInt((int) musicalGrainPitches.size())];
    p.grainScatter = rng.nextFloat() < 0.5f ? rng.nextFloat() * 0.8f : 0.0f;
    p.grainSpread = rng.nextFloat() * 0.9f;
    p.grainDensity = juce::jmap(rng.nextFloat(), 0.45f, 1.0f);
    p.gateLength = juce::jmap(rng.nextFloat(), 0.25f, 0.75f);
    p.gateSmooth = juce::jmap(rng.nextFloat(), 0.05f, 0.5f);
    p.chain = rng.nextFloat() < 0.5f ? 0 : rng.nextInt(numChains);
    p.echoLevel = 0.0f;
    if (rng.nextFloat() < 0.60f)
    {
        p.echoLevel = juce::jmap(rng.nextFloat(), 0.35f, 0.85f);
        p.echoTime = 1 + rng.nextInt(4);
        p.echoFeedback = juce::jmap(rng.nextFloat(), 0.15f, 0.60f);
        static constexpr std::array<float, 5> answers { 0.0f, 0.0f, 12.0f, 7.0f, -12.0f };
        p.echoPitch = answers[(size_t) rng.nextInt((int) answers.size())];
        const int style = rng.nextInt(3);
        for (int i = 0; i < numSteps; ++i)
        {
            if (style == 0)      p.echoSteps[(size_t) i] = (i & 7) < 3 ? 1.0f : 0.0f;
            else if (style == 1) p.echoSteps[(size_t) i] = ((i & 3) == 2 || i == 15) ? 1.0f : 0.0f;
            else                 p.echoSteps[(size_t) i] = (rng.nextFloat() < 0.22f) ? 1.0f : 0.0f;
        }
    }
    p.groove = rng.nextInt(numGrooves);
    p.intervalSet = rng.nextInt(numIntervalSets);
    p.revStyle = rng.nextInt(numReverbStyles);
    p.filterMode = rng.nextInt(numFilterModes);

    p.chop      = juce::jmap(rng.nextFloat(), 0.25f, 0.82f);
    p.grainMs   = juce::jmap(rng.nextFloat(), 22.0f, 108.0f);
    p.reverse   = juce::jmap(rng.nextFloat(), 0.10f, 0.78f);
    p.gate      = juce::jmap(rng.nextFloat(), 0.32f, 0.82f);
    p.swing     = juce::jmap(rng.nextFloat(), 0.00f, 0.45f);
    p.comp      = juce::jmap(rng.nextFloat(), 0.52f, 0.86f);
    p.filter    = juce::jmap(rng.nextFloat(), 0.22f, 0.78f);
    p.filterRes = juce::jmap(rng.nextFloat(), 0.25f, 0.78f);
    p.revWet    = juce::jmap(rng.nextFloat(), 0.25f, 0.72f);
    p.revDecay  = juce::jmap(rng.nextFloat(), 0.35f, 0.82f);
    p.revAuto   = juce::jmap(rng.nextFloat(), 0.58f, 0.96f);
    p.melody    = juce::jmap(rng.nextFloat(), 0.20f, 0.85f);

    const auto& g = kGrooves[(size_t) p.groove];
    for (int i = 0; i < numSteps; ++i)
    {
        const int m = i & 7;
        const float anchor = (i == 0 || i == 8) ? 0.90f : ((m == 4) ? 0.75f : 0.18f);
        p.steps[(size_t) i] = juce::jlimit(0.14f, 1.0f, anchor + rng.nextFloat() * (m == 0 ? 0.10f : 0.78f));

        const float chopBias = g.chopMask[(size_t) m] > 0 ? 0.52f : 0.08f;
        p.chopSteps[(size_t) i] = juce::jlimit(0.05f, 1.0f, chopBias + rng.nextFloat() * 0.48f);

        p.filtSteps[(size_t) i] = juce::jlimit(0.18f, 1.0f, g.filtAccent[(size_t) m] * 0.62f + rng.nextFloat() * 0.42f);

        const float revBias = g.revThrowMask[(size_t) m] >= 2 ? 0.65f : 0.08f;
        p.revSteps[(size_t) i] = juce::jlimit(0.05f, 1.0f, revBias + rng.nextFloat() * 0.35f);
    }

    p.accentAmt = 0.0f;
    p.bendRange = (float) (1 + rng.nextInt(7));
    p.crush     = 0.0f;
    p.revPreDelayMs = juce::jmap(rng.nextFloat(), 0.0f, 90.0f);
    p.revWidth  = juce::jmap(rng.nextFloat(), 0.9f, 1.7f);
    const auto lanes = generateSequencerLanes(p.groove, p.intervalSet, rng);
    p.timeSteps = lanes.timeSteps;
    p.tuneSteps = lanes.tuneSteps;
    p.accentSteps.fill(0.0f);
    p.bendSteps = lanes.bendSteps;
    p.holdSteps = lanes.holdSteps;

    // Pick a varied subset of 2..5 active built-in lanes so every random patch feels focused, not cluttered
    static constexpr std::array<int, 9> candidateLanes { 0, 1, 2, 3, 4, 5, 7, 8, 9 };
    std::array<int, 9> shuffled = candidateLanes;
    for (int i = 8; i > 0; --i)
        std::swap(shuffled[(size_t) i], shuffled[(size_t) rng.nextInt(i + 1)]);
    const int activeBuiltIns = 2 + rng.nextInt(4); // 2..5 built-in channels
    uint32_t visMask = 0u;
    for (int i = 0; i < activeBuiltIns; ++i)
        visMask |= (1u << (uint32_t) shuffled[(size_t) i]);
    p.visibleBuiltInMask = visMask;
    if ((visMask & (1u << 0)) == 0u) { p.gate = 0.0f; p.steps.fill(0.0f); }
    if ((visMask & (1u << 1)) == 0u) { p.chop = 0.0f; p.chopSteps.fill(0.0f); }
    if ((visMask & (1u << 2)) == 0u) { p.filter = 0.0f; p.filtSteps.fill(0.5f); }
    if ((visMask & (1u << 3)) == 0u) { p.revWet = 0.0f; p.revSteps.fill(0.0f); }
    if ((visMask & (1u << 4)) == 0u) { p.timeSteps.fill(0.0f); }
    if ((visMask & (1u << 5)) == 0u) { p.tuneSteps.fill(0.0f); p.melody = 0.0f; }
    if ((visMask & (1u << 7)) == 0u) { p.bendSteps.fill(0.0f); }
    if ((visMask & (1u << 8)) == 0u) { p.holdSteps.fill(0.0f); }
    if ((visMask & (1u << 9)) == 0u) { p.echoLevel = 0.0f; p.echoSteps.fill(0.0f); }

    // Also randomize 1..3 distinct User FX rows with musical step patterns and dedicated FXS_ presets
    const int numFxRows = 1 + rng.nextInt(3); // 1, 2 or 3 active FX rows
    constexpr int maxFxType = (int) kUserRowTypes.size() - 1; // 1..19
    for (int row = 0; row < numFxRows && row < numUserRows; ++row)
    {
        int chosen = 1 + rng.nextInt(maxFxType);
        for (int tries = 0; tries < 8; ++tries)
        {
            bool dup = false;
            for (int prev = 0; prev < row; ++prev)
                if (p.userRowType[(size_t) prev] == chosen)
                    dup = true;
            if (! dup)
                break;
            chosen = 1 + rng.nextInt(maxFxType);
        }
        p.userRowType[(size_t) row] = chosen;
        const int fxId = getUserRowEffect(chosen);
        const int pCount = FxPresets::getRackEffectPresetCount(fxId);
        if (pCount > 0)
            p.userRowPreset[(size_t) row] = rng.nextInt(pCount);
        const float density = juce::jmap(rng.nextFloat(), 0.18f, 0.48f);
        for (int i = 0; i < numSteps; ++i)
        {
            const int m = i & 7;
            const bool hit = (g.chopMask[(size_t) m] > 0 && rng.nextFloat() < 0.55f)
                          || (rng.nextFloat() < density);
            p.userRowSteps[(size_t) row][(size_t) i] = hit ? juce::jmap(rng.nextFloat(), 0.50f, 1.0f) : 0.0f;
        }
    }

    return p;
}

void GlitchStepEngine::randomizeLane(juce::AudioProcessorValueTreeState& apvts, int laneIndex, juce::Random& rng,
                                     uint32_t lockMask)
{
    const int lane = juce::jlimit(0, numAllLanes - 1, laneIndex);
    if ((lockMask & laneLockBit(lane)) != 0)
        return;
    const auto raw = [&apvts](const char* id)
    {
        const auto* value = apvts.getRawParameterValue(id);
        return value != nullptr ? (int) value->load() : 0;
    };
    const int grooveIdx = juce::jlimit(0, numGrooves - 1, raw("GLITCH_GROOVE"));
    const auto& g = kGrooves[(size_t) grooveIdx];
    const auto seqLanes = generateSequencerLanes(grooveIdx, raw("GLITCH_INTERVALS"), rng);
    const auto& info = getLaneInfo(lane);

    for (int i = 0; i < numSteps; ++i)
    {
        const int m = i & 7;
        float value = 0.0f;
        switch (lane)
        {
            case 0:
            {
                const float anchor = (i == 0 || i == 8) ? 0.88f : ((m == 4) ? 0.72f : 0.16f);
                value = juce::jlimit(0.12f, 1.0f, anchor + rng.nextFloat() * (m == 0 ? 0.12f : 0.80f));
                if (m != 0 && rng.nextFloat() < 0.28f)
                    value = 0.0f; // real rests keep the rhythm breathing
                break;
            }
            case 1: value = juce::jlimit(0.05f, 1.0f, (g.chopMask[(size_t) m] > 0 ? 0.50f : 0.08f) + rng.nextFloat() * 0.50f); break;
            case 2: value = juce::jlimit(0.15f, 1.0f, g.filtAccent[(size_t) m] * 0.55f + rng.nextFloat() * 0.48f); break;
            case 3: value = juce::jlimit(0.04f, 1.0f, (g.revThrowMask[(size_t) m] >= 2 ? 0.62f : 0.06f) + rng.nextFloat() * 0.38f); break;
            case 4: value = seqLanes.timeSteps[(size_t) i]; break;
            case 5: value = seqLanes.tuneSteps[(size_t) i]; break;
            case 6: value = seqLanes.accentSteps[(size_t) i]; break;
            case 7: value = seqLanes.bendSteps[(size_t) i]; break;
            case 8: value = seqLanes.holdSteps[(size_t) i]; break;
            case 10: case 11: case 12: case 13: case 14: case 15:
                // User effect rows: hits on the groove's chop accents, some off-beat throws, the rest dry
                value = (g.chopMask[(size_t) m] > 0 || rng.nextFloat() < 0.22f) ? 0.55f + rng.nextFloat() * 0.45f : 0.0f;
                break;
            default: value = ((i & 3) == 0 || rng.nextFloat() < 0.2f) && rng.nextFloat() < 0.75f ? 1.0f : 0.0f; break; // ECHO sends
        }

        if (auto* param = apvts.getParameter(juce::String(info.paramPrefix) + juce::String(i)))
            param->setValueNotifyingHost(param->convertTo0to1(value));
    }
}

void GlitchStepEngine::applyParamsToApvts(juce::AudioProcessorValueTreeState& apvts,
                                          const Params& p,
                                          bool forceEnable,
                                          uint32_t lockMask)
{
    auto setP = [&apvts, lockMask](const juce::String& id, float value)
    {
        if (lockMask != 0 && isParamLocked(id, lockMask))
            return;
        if (auto* param = apvts.getParameter(id))
            param->setValueNotifyingHost(param->convertTo0to1(value));
    };

    if (forceEnable)
        setP("GLITCH_ENABLE", 1.0f);
    // Respect per-row locks for each User FX row's dedicated FXS_ preset
    Params filtered = p;
    if (lockMask != 0)
        for (int row = 0; row < numUserRows; ++row)
            if ((lockMask & laneLockBit(firstUserLane + row)) != 0)
                filtered.userRowPreset[(size_t) row] = -1;
    forEachParamValue(filtered, setP);
}

void GlitchStepEngine::forEachParamValue(const Params& p,
                                         const std::function<void(const juce::String&, float)>& setP)
{
    setP("GLITCH_SYNC",      p.sync ? 1.0f : 0.0f);
    setP("GLITCH_DIVISION",  (float) p.division);
    setP("GLITCH_LENGTH",    (float) p.lengthChoice);
    setP("GLITCH_LOOP_START", (float) p.loopStart);
    setP("GLITCH_LOOP_END",   (float) (p.loopStart + p.loopLen));
    setP("GLITCH_GATE_MODE",  (float) p.gateMode);
    // The trance gate belongs to the pattern too: its grid, its length and its L/R steps
    setP("GLITCH_GATE_GRID",  (float) p.gateGrid);
    setP("GLITCH_GATE_STEPS", (float) (juce::jlimit(1, numSteps, p.gateSteps) - 1));
    for (int i = 0; i < numSteps; ++i)
    {
        setP("GLITCH_TGATE_STEP_" + juce::String(i), p.tranceSteps[(size_t) i]);
        setP("GLITCH_TGATE_STEP_R_" + juce::String(i), p.tranceStepsR[(size_t) i]);
    }
    setP("GLITCH_TIME_SET",   (float) p.timeSet);
    setP("GLITCH_TIME_CHANCE", p.timeChance);
    setP("GLITCH_TIME_SHAPE",  p.timeShape);
    setP("GLITCH_GRAIN_PITCH",   p.grainPitch);
    setP("GLITCH_GRAIN_SCATTER", p.grainScatter);
    setP("GLITCH_GRAIN_SPREAD",  p.grainSpread);
    setP("GLITCH_GRAIN_DENSITY", p.grainDensity);
    setP("GLITCH_GATE_LEN",      p.gateLength);
    setP("GLITCH_GATE_SMOOTH",   p.gateSmooth);
    setP("GLITCH_ECHO",          p.echoLevel);
    setP("GLITCH_ECHO_TIME",     (float) p.echoTime);
    setP("GLITCH_ECHO_FB",       p.echoFeedback);
    setP("GLITCH_ECHO_PITCH",    p.echoPitch);
    setP("GLITCH_CHAIN",         (float) p.chain);
    setP("GLITCH_CHAIN_ORDER",   (float) p.chainPermutation);
    for (int step = 0; step < numSteps; ++step)
        setP("GLITCH_ECHO_STEP_" + juce::String(step), p.echoSteps[(size_t) step]);
    for (int lane = 0; lane < numAllLanes; ++lane)
    {
        const bool hiddenByMask = (lane < numLanes)
            && (lane == 6 || (p.visibleBuiltInMask != 0u && (p.visibleBuiltInMask & (1u << (uint32_t) lane)) == 0u));
        setP("GLITCH_BYPASS_" + juce::String(lane), (p.laneBypass[(size_t) lane] || hiddenByMask) ? 1.0f : 0.0f);
    }
    for (int row = 0; row < numUserRows; ++row)
    {
        setP(getUserRowTypeId(row), (float) p.userRowType[(size_t) row]);
        const juce::String prefix(kLanes[(size_t) (firstUserLane + row)].paramPrefix);
        for (int step = 0; step < numSteps; ++step)
            setP(prefix + juce::String(step), p.userRowSteps[(size_t) row][(size_t) step]);
        const int fxId = getUserRowEffect(p.userRowType[(size_t) row]);
        const int presetIdx = p.userRowPreset[(size_t) row];
        if (fxId >= 0 && presetIdx >= 0)
            FxPresets::forEachRackPresetParam(fxId, 2, presetIdx, setP);
    }
    setP("GLITCH_GROOVE",    (float) p.groove);
    setP("GLITCH_INTERVALS", (float) p.intervalSet);
    setP("GLITCH_REV_STYLE", (float) p.revStyle);
    setP("GLITCH_FILT_MODE", (float) p.filterMode);
    setP("GLITCH_CHOP",      p.chop);
    setP("GLITCH_GRAIN_MS",  p.grainMs);
    setP("GLITCH_REVERSE",   p.reverse);
    setP("GLITCH_GATE",      p.gate);
    setP("GLITCH_SWING",     p.swing);
    setP("GLITCH_SOFT",      p.soft);
    setP("GLITCH_COMP",      p.comp);
    setP("GLITCH_FILTER",    p.filter);
    setP("GLITCH_FILT_RES",  p.filterRes);
    setP("GLITCH_REV_WET",   p.revWet);
    setP("GLITCH_REV_DECAY", p.revDecay);
    setP("GLITCH_REV_AUTO",  p.revAuto);
    setP("GLITCH_MELODY",    p.melody);
    setP("GLITCH_MIX",          p.mix);
    setP("GLITCH_ACCENT",       p.accentAmt);
    setP("GLITCH_BEND",         p.bendRange);
    setP("GLITCH_CRUSH",        p.crush);
    setP("GLITCH_REV_PREDELAY", p.revPreDelayMs);
    setP("GLITCH_REV_LOCUT",    p.revLoCutHz);
    setP("GLITCH_REV_HICUT",    p.revHiCutHz);
    setP("GLITCH_REV_WIDTH",    p.revWidth);

    for (int s = 0; s < numSteps; ++s)
    {
        setP("GLITCH_TIME_STEP_" + juce::String(s),   p.timeSteps[(size_t) s]);
        setP("GLITCH_TUNE_STEP_" + juce::String(s),   p.tuneSteps[(size_t) s]);
        setP("GLITCH_ACCENT_STEP_" + juce::String(s), p.accentSteps[(size_t) s]);
        setP("GLITCH_BEND_STEP_" + juce::String(s),   p.bendSteps[(size_t) s]);
        setP("GLITCH_HOLD_STEP_" + juce::String(s),   p.holdSteps[(size_t) s]);
        setP("GLITCH_STEP_" + juce::String(s),      p.steps[(size_t) s]);
        setP("GLITCH_CHOP_STEP_" + juce::String(s), p.chopSteps[(size_t) s]);
        setP("GLITCH_FILT_STEP_" + juce::String(s), p.filtSteps[(size_t) s]);
        setP("GLITCH_REV_STEP_" + juce::String(s),  p.revSteps[(size_t) s]);
    }
}

std::array<int, 3> GlitchStepEngine::getIntervalsForSet(int setIndex) noexcept
{
    return kIntervals[(size_t) juce::jlimit(0, numIntervalSets - 1, setIndex)];
}

int GlitchStepEngine::getStepPitchShiftSemitones(int grooveIndex,
                                                 int intervalSetIndex,
                                                 float melodyAmount,
                                                 int stepIndex,
                                                 int barIndex) noexcept
{
    if (melodyAmount <= 0.01f)
        return 0;

    const auto& g = kGrooves[(size_t) juce::jlimit(0, numGrooves - 1, grooveIndex)];
    const int s8 = stepIndex & 7;
    const bool secondHalf = (stepIndex >= 8) ^ ((barIndex & 1) != 0);
    int slot = secondHalf ? g.melodyBar1[(size_t) s8] : g.melodyBar0[(size_t) s8];

    if (stepIndex == 15 && slot == 0 && melodyAmount > 0.55f)
        slot = 3;

    if (slot <= 0)
        return 0;

    const int maxSlots = melodyAmount < 0.36f ? 1 : (melodyAmount < 0.70f ? 2 : 3);
    if (slot > maxSlots)
        return 0;

    const auto intervals = getIntervalsForSet(intervalSetIndex);
    return intervals[(size_t) (slot - 1)];
}

bool GlitchStepEngine::isStepChopAccent(int grooveIndex, int stepIndex) noexcept
{
    const auto& g = kGrooves[(size_t) juce::jlimit(0, numGrooves - 1, grooveIndex)];
    return g.chopMask[(size_t) (stepIndex & 7)] > 0;
}

void GlitchStepEngine::prepare(double sr, int maxBlockSize)
{
    sampleRate = sr > 1000.0 ? sr : 48000.0;
    const int allocSize = juce::jmax(1024, maxBlockSize);

    pitchOffsetBuffer.assign((size_t) allocSize, 0.0f);
    gateEnvBufferL.assign((size_t) allocSize, 1.0f);
    gateEnvBufferR.assign((size_t) allocSize, 1.0f);
    chopEnvBuffer.assign((size_t) allocSize, 0.0f);
    filterNormBuffer.assign((size_t) allocSize, 0.85f);
    revOpenBuffer.assign((size_t) allocSize, 0.0f);
    revSendBuffer.assign((size_t) allocSize, 0.0f);
    stepIndexBuffer.assign((size_t) allocSize, 0);
    chopModeBuffer.assign((size_t) allocSize, 0);
    restBuffer.assign((size_t) allocSize, 0.0f);
    echoSendBuffer.assign((size_t) allocSize, 0.0f);

    // Room for an answer up to four seconds after the call
    echoRingSize = (int) (sampleRate * 4.0) + 16;
    for (auto& channel : echoRing)
        channel.assign((size_t) echoRingSize, 0.0f);

    // User effect rows: each has its own rack effect instance and a buffer for the processed copy
    const juce::dsp::ProcessSpec rowSpec { sampleRate, (juce::uint32) allocSize, 2 };
    for (auto& row : userRows)
    {
        row.fx.prepare(rowSpec);
        row.wet.setSize(2, allocSize, false, true, false);
    }

    reset();
}

void GlitchStepEngine::reset() noexcept
{
    sectionInPower = sectionOutPower = 0.0f;
    sectionMakeup = 1.0f;
    stepPhase = 0.0;
    gatePosSteps = 0.0;
    currentStep = 0;
    currentBar = 0;
    smoothedPitch = 0.0f;
    smoothedGateL = 1.0f;
    smoothedGateR = 1.0f;
    smoothedFilterNorm = 0.85f;
    smoothedRevWetGate = 0.0f;
    smoothedRevSend = 0.0f;
    compEnv = 0.0f;
    compGain = 1.0f;
    lowAnchorLp.fill(0.0f);
    revSendLp.fill(0.0f);
    for (auto& st : glitchSvf)  st.reset();
    for (auto& st : glitchSvf2) st.reset();
    for (auto& ch : grainRing)  ch.fill(0.0f);
    grainWritePos = 0;
    grainPhaseA = 0.0;
    grainPhaseB = 0.5;
    grainStartA = 0;
    grainStartB = 0;
    grainReverseA = false;
    grainReverseB = false;
    grainSpeedA = 1.0f;
    grainSpeedB = 1.0f;
    grainPanA = 0.0f;
    grainPanB = 0.0f;
    grainRandom.setSeed(0x5A17C0DE12345678LL);
    timeRandom.setSeed(0x713E5EED87654321LL);
    densityRandom.setSeed(0x0D3E5171D3E51717LL);
    densityFires = true;
    envFinished = false;
    barPosQuarters = 0.0;
    timeRollStep = -1;
    timeRollBar = -1;
    timeRollFires = true;
    wasEnabled = false;

    for (auto& ch : preDelayRing) ch.fill(0.0f);
    preDelayWritePos = 0;
    for (auto& ch : inputDiffusers)
        for (auto& ap : ch) ap.reset();
    for (auto& line : fdnLines) line.fill(0.0f);
    fdnWritePos.fill(0);
    fdnDampState.fill(0.0f);
    fdnDcState.fill(0.0f);
    fdnLfoPhase = { 0.0, 0.25, 0.5, 0.75 };
    shimmerRing.fill(0.0f);
    shimmerWritePos = 0;
    shimmerPhaseA = 0.0;
    shimmerPhaseB = 0.5;
    shimmerLp = 0.0f;
    shimmerHp = 0.0f;
    for (auto& sp : springDispersion) sp.reset();
    springBpLp = 0.0f;
    springBpHp = 0.0f;
    smoothedPreDelaySamples = 0.0f;
    revWetLoState.fill(0.0f);
    revWetHiState.fill(0.0f);
    crushCounter = 0;
    crushHold.fill(0.0f);
    for (auto& channel : echoRing)
        std::fill(channel.begin(), channel.end(), 0.0f);
    for (auto& channel : echoShiftRing)
        channel.fill(0.0f);
    echoWritePos = 0;
    echoShiftWrite = 0;
    echoShiftPhase = 0.0;
    smoothedEchoDelay = 0.0f;
    smoothedEchoSend = 0.0f;
    echoWasOn = false;
    for (auto& row : userRows)
    {
        row.fx.reset();
        row.gain = 0.0f;
        row.effect = -1;
        row.wasStepActive = false;
    }

    visualStep.store(0, std::memory_order_relaxed);
    visualBar.store(0, std::memory_order_relaxed);
    visualStepPhase.store(0.0f, std::memory_order_relaxed);
    visualReverbOpen.store(0.0f, std::memory_order_relaxed);
    visualGateGain.store(1.0f, std::memory_order_relaxed);
    visualPitchShift.store(0.0f, std::memory_order_relaxed);
}

void GlitchStepEngine::triggerNoteOnReset() noexcept
{
    gatePosSteps = 0.0;
    stepPhase = 0.0;
    currentStep = 0;
    currentBar = 0;
    grainPhaseA = 0.0;
    grainPhaseB = 0.5;
    grainReverseA = false;
    grainReverseB = false;
    grainSpeedA = 1.0f;
    grainSpeedB = 1.0f;
    grainPanA = 0.0f;
    grainPanB = 0.0f;
    grainRandom.setSeed(0x5A17C0DE12345678LL);
    timeRandom.setSeed(0x713E5EED87654321LL);
    densityRandom.setSeed(0x0D3E5171D3E51717LL);
    densityFires = true;
    envFinished = false;
    barPosQuarters = 0.0;
    timeRollStep = -1;
    timeRollBar = -1;
    timeRollFires = true;
    smoothedPitch = 0.0f;
    smoothedGateL = 1.0f;
    smoothedGateR = 1.0f;
    smoothedFilterNorm = 0.85f;
    smoothedRevWetGate = 0.0f;
    smoothedRevSend = 0.0f;
}

void GlitchStepEngine::prepareBlock(int numSamples,
                                    double hostBpm,
                                    double hostPpq,
                                    bool hostPlaying,
                                    const Params& params)
{
    if (numSamples <= 0)
        return;

    if ((int) pitchOffsetBuffer.size() < numSamples)
    {
        pitchOffsetBuffer.resize((size_t) numSamples, 0.0f);
        gateEnvBufferL.resize((size_t) numSamples, 1.0f);
        gateEnvBufferR.resize((size_t) numSamples, 1.0f);
        chopEnvBuffer.resize((size_t) numSamples, 0.0f);
        filterNormBuffer.resize((size_t) numSamples, 0.85f);
        revOpenBuffer.resize((size_t) numSamples, 0.0f);
        revSendBuffer.resize((size_t) numSamples, 0.0f);
        stepIndexBuffer.resize((size_t) numSamples, 0);
        chopModeBuffer.resize((size_t) numSamples, 0);
        restBuffer.resize((size_t) numSamples, 0.0f);
        echoSendBuffer.resize((size_t) numSamples, 0.0f);
    }

    if (! params.enabled)
    {
        if (wasEnabled)
            reset();
        std::fill_n(pitchOffsetBuffer.data(), numSamples, 0.0f);
        pitchModActive = false;
        visualReverbOpen.store(0.0f, std::memory_order_relaxed);
        visualGateGain.store(1.0f, std::memory_order_relaxed);
        visualPitchShift.store(0.0f, std::memory_order_relaxed);
        return;
    }

    // Deterministic start whenever FX-SEQ transitions from disabled -> enabled
    if (! wasEnabled)
    {
        reset();
        wasEnabled = true;
    }

    // currentStep counts inside the loop brace; the step that plays is loopStart + currentStep
    const int loopStart = juce::jlimit(0, numSteps - 1, params.loopStart);
    const int activeLen = juce::jlimit(1, numSteps - loopStart, params.loopLen);
    if (currentStep >= activeLen)
        currentStep %= activeLen;

    const double bpm = (std::isfinite(hostBpm) && hostBpm > 20.0) ? hostBpm : 120.0;
    const double effectiveRateHz = params.sync
        ? MusicalTime::getFrequencyHz(params.division, bpm)
        : (double) juce::jlimit(0.5f, 40.0f, params.rateHz);

    // Only Env mode rests after a pass; leaving it lets the sequence run on from where it stopped
    if (params.trigMode != trigEnv)
        envFinished = false;

    // Env mode follows the note, not the host's song position
    // Bar meter: the pattern restarts on every bar line (only when the steps are tempo-synced)
    const double stepQuarters = MusicalTime::getBeatsPerCycle(params.division);
    const bool meterActive = params.sync && params.barQuarters > 0.0 && stepQuarters > 0.0;

    // User SWING directly controls clock shuffle; 0% = strictly straight grid (no hidden groove swing).
    const float effectiveSwing = params.swing <= 0.001f
        ? 0.0f
        : juce::jlimit(0.0f, 0.34f, params.swing * 0.32f);

    // Piecewise-linear swing warp matching the per-sample swingFactor (1/(1+s) on even steps, 1/(1-s) on odd steps)
    // so host PPQ resync at every audio block boundary stays 100% phase-continuous with zero jitter.
    const auto applySwingWarp = [](double linearSteps, double swingAmt) noexcept -> double
    {
        if (swingAmt <= 1.0e-6)
            return linearSteps;
        const double pair = std::floor(linearSteps * 0.5) * 2.0;
        const double inPair = linearSteps - pair;
        const double split = 1.0 + swingAmt;
        if (inPair < split)
            return pair + inPair / split;
        return pair + 1.0 + (inPair - split) / juce::jmax(0.1, 2.0 - split);
    };

    if (params.sync && hostPlaying && params.trigMode != trigEnv)
    {
        const double beats = stepQuarters;
        if (meterActive && std::isfinite(hostPpq))
        {
            const double sinceOrigin = hostPpq - params.barStartPpq;
            const double barIndex = std::floor(sinceOrigin / params.barQuarters + 1.0e-9);
            barPosQuarters = juce::jmax(0.0, sinceOrigin - barIndex * params.barQuarters);
            const double stepsInBar = applySwingWarp(barPosQuarters / beats, (double) effectiveSwing);
            const int64_t stepOrd = (int64_t) std::floor(stepsInBar + 1.0e-9);
            currentStep = (int) (stepOrd % activeLen);
            currentBar = (int) ((((int64_t) barIndex % 4) + 4) % 4);
            stepPhase = juce::jlimit(0.0, 0.999999, stepsInBar - (double) stepOrd);
        }
        else if (beats > 0.0 && std::isfinite(hostPpq))
        {
            const double totalSteps = applySwingWarp(hostPpq / beats, (double) effectiveSwing);
            const int64_t stepOrd = (int64_t) std::floor(totalSteps);
            currentStep = (int) (((stepOrd % activeLen) + activeLen) % activeLen);
            currentBar = (int) ((((stepOrd / activeLen) % 4) + 4) % 4);
            stepPhase = totalSteps - std::floor(totalSteps);
        }
    }

    // The trance gate's clock: its own step length and pattern length, apart from the FX-Seq steps
    const double gateQuarters = getGateGridQuarters(params.gateGrid);
    const bool gateOwnGrid = gateQuarters > 0.0;
    const int gateLen = juce::jlimit(1, numSteps, params.gateSteps);
    if (gateOwnGrid && params.sync && hostPlaying && params.trigMode != trigEnv && std::isfinite(hostPpq))
    {
        const double rawGateTotal = meterActive ? (barPosQuarters / gateQuarters) : (hostPpq / gateQuarters);
        const double swungGateTotal = applySwingWarp(rawGateTotal, (double) effectiveSwing);
        gatePosSteps = swungGateTotal - std::floor(swungGateTotal / (double) gateLen) * (double) gateLen;
    }
    if (! (gatePosSteps >= 0.0 && gatePosSteps < (double) gateLen))
        gatePosSteps = 0.0;

    const auto& groove = kGrooves[(size_t) juce::jlimit(0, numGrooves - 1, params.groove)];
    const double basePhaseInc = juce::jlimit(0.0, 60.0, effectiveRateHz) / sampleRate;
    const double gateBasePhaseInc = ! gateOwnGrid ? 0.0
        : (params.sync
            ? (((bpm / 60.0) / gateQuarters) / sampleRate)
            : (basePhaseInc * (stepQuarters > 0.0 ? stepQuarters : 0.25) / gateQuarters));
    currentStepSamples = sampleRate / juce::jmax(0.25, effectiveRateHz);
    const float echoSendCoeff = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.004));

    const float pitchCoeff   = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.0025));
    // SMOOTH takes the hard edges off the whole section: the gate never closes all the way and moves
    // slower, the grain chops are thinner, and the filter no longer jumps with every gate edge.
    const float soft = juce::jlimit(0.0f, 1.0f, params.soft);
    const float gateSmooth = juce::jlimit(0.0f, 1.0f, params.gateSmooth + 0.55f * soft);
    const double gateAtkSec = 0.0015 + 0.015 * (double) gateSmooth + 0.0285 * (double) gateSmooth * (double) gateSmooth;
    const double gateRelSec = 0.0050 + 0.035 * (double) gateSmooth + 0.070 * (double) gateSmooth * (double) gateSmooth;
    const float gateAtkCoeff = 1.0f - std::exp(-1.0f / (float) (sampleRate * gateAtkSec));
    const float gateRelCoeff = 1.0f - std::exp(-1.0f / (float) (sampleRate * gateRelSec));
    const float filtCoeff    = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.0085 * (1.0 + 4.0 * (double) soft)));
    const float revOpenAtk   = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.0130));
    const float revOpenRel   = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.0085));
    const float revSendCoeff = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.0060));

    const float accentAmt = juce::jlimit(0.0f, 1.0f, params.accentAmt);
    const bool tuneMuted = isLaneMuted(params, 5);
    const bool bendMuted = isLaneMuted(params, 7);
    const float effectiveMelody = tuneMuted ? 0.0f : params.melody;
    const float bendRange = bendMuted ? 0.0f : juce::jlimit(0.0f, 12.0f, params.bendRange);
    bool anyPitchLane = false;
    for (int s = loopStart; s < loopStart + activeLen; ++s)
        anyPitchLane = anyPitchLane
            || (! tuneMuted && std::abs(params.tuneSteps[(size_t) s]) > 0.01f)
            || (bendRange > 0.01f && std::abs(params.bendSteps[(size_t) s]) > 0.01f);
    pitchModActive = effectiveMelody > 0.01f || anyPitchLane;
    if (! pitchModActive)
        smoothedPitch = 0.0f;

    for (int i = 0; i < numSamples; ++i)
    {
        const int st = juce::jlimit(0, numSteps - 1, loopStart + currentStep);
        const int st8 = st & 7;
        stepIndexBuffer[(size_t) i] = st;

        const float stepLvl     = juce::jlimit(0.0f, 1.0f, params.steps[(size_t) st]);
        const float stepChopLvl = juce::jlimit(0.0f, 1.0f, params.chopSteps[(size_t) st]);
        const float stepFiltLvl = juce::jlimit(0.0f, 1.0f, params.filtSteps[(size_t) st]);
        const float stepRevLvl  = juce::jlimit(0.0f, 1.0f, params.revSteps[(size_t) st]);

        const float cycleProgress = ((float) currentBar * (float) activeLen + (float) currentStep + (float) stepPhase)
                                  / (float) (activeLen * 4);
        const float autoBreath = 0.5f + 0.5f * std::sin(juce::MathConstants<float>::twoPi * cycleProgress);
        const bool isTurnaroundFill = groove.doubleTimeFillOnBar4
            && ((currentBar & 1) == 1) && (currentStep >= activeLen - 2);

        // TIME: one roll per step and pass decides whether it repeats this time
        if (st != timeRollStep || currentBar != timeRollBar)
        {
            timeRollStep = st;
            timeRollBar = currentBar;
            timeRollFires = params.timeChance >= 0.999f || timeRandom.nextFloat() < params.timeChance;
            // DENSITY: a thinned step plays dry (gate open, no chop, filter, reverb send, echo, repeats or FX rows)
            densityFires = params.density >= 0.999f || densityRandom.nextFloat() < params.density;
        }
        const bool rest = envFinished || ! densityFires;
        smoothedRest += ((rest ? 1.0f : 0.0f) - smoothedRest) * gateRelCoeff;
        restBuffer[(size_t) i] = smoothedRest;
        const int ratchet        = (timeRollFires && ! rest) ? getRatchetCount(params.timeSteps[(size_t) st], params.timeSet) : 1;
        const float stepTune     = (envFinished || tuneMuted) ? 0.0f : juce::jlimit(-48.0f, 48.0f, params.tuneSteps[(size_t) st]);
        const float stepAccent   = 0.0f; // ACCENT lane retired from FX-SEQ
        const float stepBend     = (envFinished || bendMuted) ? 0.0f : juce::jlimit(-1.0f, 1.0f, params.bendSteps[(size_t) st]);
        const float stepHold     = rest ? 0.0f : juce::jlimit(0.0f, 1.0f, params.holdSteps[(size_t) st]);

        // BEND starts the step off-pitch and falls back onto the note across the step
        const float bendFall = (1.0f - (float) stepPhase) * (1.0f - (float) stepPhase);
        const float targetPitch = (envFinished || ! pitchModActive) ? 0.0f
                                : (float) getStepPitchShiftSemitones(
                                      params.groove, params.intervalSet, effectiveMelody, st, currentBar)
                                + stepTune + stepBend * bendRange * bendFall;
        smoothedPitch = pitchModActive ? (smoothedPitch + (targetPitch - smoothedPitch) * pitchCoeff) : 0.0f;
        pitchOffsetBuffer[(size_t) i] = smoothedPitch;

        // Gate phase follows the exact step clock (subdivided only by explicit TIME ratchets, never hidden turnaround fills)
        const double gateSubPhase = (ratchet > 1)
            ? std::fmod(stepPhase * (double) ratchet, 1.0)
            : stepPhase;

        // Stereo L/R Gate pattern: runs on its own grid when set, or follows the main sequencer step clock.
        // The main sequencer GATE row (stepLvl) acts as dry/wet for the gate effect per step.
        const int tStep = gateOwnGrid
            ? juce::jlimit(0, gateLen - 1, (int) gatePosSteps)
            : (st % gateLen);
        const double tPhase = gateOwnGrid ? (gatePosSteps - (double) tStep) : gateSubPhase;
        const float lvlL = juce::jlimit(0.0f, 1.0f, params.tranceSteps[(size_t) tStep]);
        const float lvlR = juce::jlimit(0.0f, 1.0f, params.tranceStepsR[(size_t) tStep]);
        const float gateLenParam = juce::jlimit(0.0f, 1.0f, params.gateLength);
        const double baseOpen = (gateLenParam >= 0.96f) ? 1.0 : (0.15 + 0.85 * (double) gateLenParam);
        const double openFrac = (baseOpen >= 0.999 || stepHold > 0.5f)
            ? 1.01
            : juce::jlimit(0.10, 0.99, baseOpen + (1.0 - baseOpen) * (double) stepHold);
        const bool inGateOpen = tPhase < openFrac;

        float wetGateL = (lvlL >= 0.02f && inGateOpen) ? lvlL : 0.0f;
        float wetGateR = (lvlR >= 0.02f && inGateOpen) ? lvlR : 0.0f;
        if (ratchet > 1 && std::abs(params.timeShape) > 0.01f)
        {
            const float repeat = (float) juce::jmin(ratchet - 1, (int) (stepPhase * (double) ratchet)) / (float) (ratchet - 1);
            const float shapeGain = params.timeShape < 0.0f ? 1.0f + params.timeShape * repeat
                                                            : 1.0f - params.timeShape * (1.0f - repeat);
            wetGateL *= shapeGain;
            wetGateR *= shapeGain;
        }

        // Main sequencer GATE lane = dry/wet send (0 = completely dry, 1 = full gate effect)
        const float gateWet = (isLaneMuted(params, 0) || rest)
            ? 0.0f
            : juce::jlimit(0.0f, 1.0f, stepLvl * params.gate * (1.0f - 0.60f * soft));
        const float accentGain = 1.0f + 0.6f * stepAccent;
        const float targetGateL = juce::jmap(gateWet, 1.0f, wetGateL) * accentGain;
        const float targetGateR = juce::jmap(gateWet, 1.0f, wetGateR) * accentGain;
        smoothedGateL += (targetGateL - smoothedGateL) * (targetGateL > smoothedGateL ? gateAtkCoeff : gateRelCoeff);
        smoothedGateR += (targetGateR - smoothedGateR) * (targetGateR > smoothedGateR ? gateAtkCoeff : gateRelCoeff);
        gateEnvBufferL[(size_t) i] = smoothedGateL;
        gateEnvBufferR[(size_t) i] = smoothedGateR;

        uint8_t chopType = groove.chopMask[(size_t) st8];
        if (isTurnaroundFill)
            chopType = 3;
        else if (chopType == 0 && stepChopLvl > 0.50f)
            chopType = (params.reverse > 0.55f && (st & 1) != 0) ? 2 : 1;

        chopModeBuffer[(size_t) i] = chopType;
        float chopAmt = isLaneMuted(params, 1) ? 0.0f : params.chop * stepChopLvl * (1.0f - 0.55f * soft);
        if (chopType == 0)
            chopAmt *= 0.25f;
        else if (chopType == 2)
            chopAmt *= (stepPhase > 0.10 && stepPhase < 0.90) ? 1.0f : 0.45f;
        else if (chopType == 3)
            chopAmt = juce::jmin(1.0f, chopAmt * 1.18f);
        if (rest)
        {
            chopType = 0;
            chopModeBuffer[(size_t) i] = 0;
            chopAmt = 0.0f;
        }
        chopEnvBuffer[(size_t) i] = juce::jlimit(0.0f, 1.0f, chopAmt * (0.35f + 0.65f * stepLvl));

        const float patternFilt = groove.filtAccent[(size_t) st8];
        const float baseFilt = stepFiltLvl * 0.72f + patternFilt * 0.28f;
        const float autoFiltMod = (autoBreath - 0.5f) * 0.34f * params.revAuto
                                + (inGateOpen ? 0.10f : -0.14f) * params.gate * (1.0f - 0.7f * soft);
        const float targetFiltNorm = juce::jlimit(0.05f, 1.0f, baseFilt + autoFiltMod + 0.28f * stepAccent);
        smoothedFilterNorm += (targetFiltNorm - smoothedFilterNorm) * filtCoeff;
        filterNormBuffer[(size_t) i] = smoothedFilterNorm;

        const uint8_t revMode = groove.revThrowMask[(size_t) st8];
        const float revLaneWeight = 0.35f + 0.65f * stepRevLvl;
        float targetRevOpen = 0.06f;
        float targetRevSend = 0.25f;

        if (revMode == 2 || stepRevLvl > 0.70f || isTurnaroundFill)
        {
            targetRevSend = (stepPhase < 0.55 ? 1.0f : 0.35f) * revLaneWeight;
            if (stepPhase < 0.12)
                targetRevOpen = 0.30f * revLaneWeight;
            else if (stepPhase < 0.86)
                targetRevOpen = juce::jlimit(0.15f, 1.0f, revLaneWeight * (0.85f + 0.25f * autoBreath));
            else
                targetRevOpen = 0.10f;
        }
        else if (revMode == 1 || stepRevLvl > 0.38f)
        {
            targetRevSend = (stepPhase < 0.35 ? 0.65f : 0.20f) * revLaneWeight;
            targetRevOpen = (stepPhase > 0.26 && stepPhase < 0.84) ? (0.72f * revLaneWeight) : 0.08f;
        }
        else
        {
            targetRevSend = (stepPhase < 0.22 ? 0.35f : 0.10f) * revLaneWeight;
            targetRevOpen = (! inGateOpen && stepPhase < 0.88) ? (0.40f * revLaneWeight) : (0.04f + 0.10f * stepRevLvl);
        }

        if (rest)
        {
            // No new send; the tail already in the reverb keeps ringing at a low level
            targetRevSend = 0.0f;
            targetRevOpen = 0.06f;
        }

        const float rCoeff = targetRevOpen > smoothedRevWetGate ? revOpenAtk : revOpenRel;
        smoothedRevWetGate += (targetRevOpen - smoothedRevWetGate) * rCoeff;
        smoothedRevSend += (targetRevSend - smoothedRevSend) * revSendCoeff;

        revOpenBuffer[(size_t) i] = smoothedRevWetGate;
        revSendBuffer[(size_t) i] = smoothedRevSend;

        const float echoTarget = (isLaneMuted(params, 9) || rest) ? 0.0f : juce::jlimit(0.0f, 1.0f, params.echoSteps[(size_t) st]);
        smoothedEchoSend += (echoTarget - smoothedEchoSend) * echoSendCoeff;
        echoSendBuffer[(size_t) i] = smoothedEchoSend;

        const double swingFactor = ((st & 1) == 0)
            ? (1.0 / (1.0 + (double) effectiveSwing))
            : (1.0 / (1.0 - (double) effectiveSwing));
        if (! envFinished)
        {
            stepPhase += basePhaseInc * swingFactor;
            if (gateOwnGrid)
            {
                const int curGateStep = juce::jlimit(0, gateLen - 1, (int) gatePosSteps);
                const double gateSwingFactor = ((curGateStep & 1) == 0)
                    ? (1.0 / (1.0 + (double) effectiveSwing))
                    : (1.0 / (1.0 - (double) effectiveSwing));
                gatePosSteps += gateBasePhaseInc * gateSwingFactor;
                if (gatePosSteps >= (double) gateLen)
                    gatePosSteps -= std::floor(gatePosSteps / (double) gateLen) * (double) gateLen;
            }
        }
        while (stepPhase >= 1.0)
        {
            stepPhase -= 1.0;
            if (params.trigMode == trigEnv && currentStep + 1 >= activeLen)
            {
                // Env: one pass per note; the playhead stops on the last step and the effects rest
                envFinished = true;
                stepPhase = 0.0;
                break;
            }
            currentStep = (currentStep + 1) % activeLen;
            if (currentStep == 0 && ! meterActive)
                currentBar = (currentBar + 1) & 3;
        }

        if (meterActive && ! envFinished)
        {
            // Real time, not swung step time, decides where the bar line falls
            barPosQuarters += basePhaseInc * stepQuarters;
            if (barPosQuarters >= params.barQuarters - 1.0e-9)
            {
                barPosQuarters = juce::jmax(0.0, barPosQuarters - params.barQuarters);
                if (params.trigMode == trigEnv)
                {
                    envFinished = true;      // Env: one bar per note when a meter is set
                    stepPhase = 0.0;
                }
                else
                {
                    currentStep = 0;
                    stepPhase = juce::jlimit(0.0, 0.999999, applySwingWarp(barPosQuarters / stepQuarters, (double) effectiveSwing));
                    if (gateOwnGrid)
                    {
                        const double swungGateInBar = applySwingWarp(barPosQuarters / gateQuarters, (double) effectiveSwing);
                        gatePosSteps = swungGateInBar - std::floor(swungGateInBar / (double) gateLen) * (double) gateLen;
                    }
                    currentBar = (currentBar + 1) & 3;
                }
            }
        }
    }

    visualStep.store(loopStart + currentStep, std::memory_order_relaxed);
    visualGateStep.store(gateOwnGrid ? juce::jlimit(0, gateLen - 1, (int) gatePosSteps)
                                     : ((loopStart + currentStep) % gateLen),
                         std::memory_order_relaxed);
    visualBar.store(currentBar, std::memory_order_relaxed);
    visualStepPhase.store((float) stepPhase, std::memory_order_relaxed);
    visualReverbOpen.store(juce::jmap(params.revAuto, 1.0f, smoothedRevWetGate) * params.revWet,
                           std::memory_order_relaxed);
    visualGateGain.store(0.5f * (smoothedGateL + smoothedGateR), std::memory_order_relaxed);
    visualPitchShift.store(smoothedPitch, std::memory_order_relaxed);
}

void GlitchStepEngine::processRichReverb(float inL, float inR, int styleIndex, float decayControl,
                                         float extraPreDelayMs, float& outL, float& outR) noexcept
{
    const auto& spec = kReverbStyles[(size_t) juce::jlimit(0, numReverbStyles - 1, styleIndex)];
    const float srScale = (float) (sampleRate / 48000.0);
    // Scale feedback cleanly from compact to colossal using user's REV DECAY knob (0..1)
    const float effectiveFeedback = juce::jlimit(0.35f, 0.945f,
        spec.feedback + (decayControl - 0.55f) * 0.24f);

    preDelayRing[0][(size_t) preDelayWritePos] = inL;
    preDelayRing[1][(size_t) preDelayWritePos] = inR;

    const float targetPreSamp = (spec.preDelayMs + juce::jlimit(0.0f, 250.0f, extraPreDelayMs))
                              * 0.001f * (float) sampleRate;
    smoothedPreDelaySamples += (targetPreSamp - smoothedPreDelaySamples) * 0.0015f;
    const int preSamp = juce::jlimit(8, preDelaySize - 64, (int) smoothedPreDelaySamples);
    const float pdL = preDelayRing[0][(size_t) ((preDelayWritePos - preSamp) & preDelayMask)];
    const float pdR = preDelayRing[1][(size_t) ((preDelayWritePos - preSamp - (int) (12.0f * srScale)) & preDelayMask)];

    float erL = 0.0f;
    float erR = 0.0f;
    if (spec.erMix > 0.01f)
    {
        static constexpr std::array<int, 4> erTapsL { 311, 587, 941, 1423 };
        static constexpr std::array<int, 4> erTapsR { 367, 673, 1087, 1579 };
        static constexpr std::array<float, 4> erGains { 0.48f, -0.34f, 0.24f, -0.17f };
        for (int t = 0; t < 4; ++t)
        {
            const int dL = juce::jlimit(16, preDelaySize - 8, (int) ((float) erTapsL[(size_t) t] * srScale));
            const int dR = juce::jlimit(16, preDelaySize - 8, (int) ((float) erTapsR[(size_t) t] * srScale));
            erL += preDelayRing[0][(size_t) ((preDelayWritePos - dL) & preDelayMask)] * erGains[(size_t) t];
            erR += preDelayRing[1][(size_t) ((preDelayWritePos - dR) & preDelayMask)] * erGains[(size_t) t];
        }
    }
    preDelayWritePos = (preDelayWritePos + 1) & preDelayMask;

    static constexpr std::array<int, 4> diffLenL { 142, 211, 317, 467 };
    static constexpr std::array<int, 4> diffLenR { 157, 233, 349, 503 };
    float dL = pdL;
    float dR = pdR;
    for (int s = 0; s < 4; ++s)
    {
        dL = inputDiffusers[0][(size_t) s].process(dL, (int) ((float) diffLenL[(size_t) s] * srScale), spec.diffGain);
        dR = inputDiffusers[1][(size_t) s].process(dR, (int) ((float) diffLenR[(size_t) s] * srScale), spec.diffGain);
    }

    if (spec.springAmt > 0.01f)
    {
        float sprL = springDispersion[0].process(dL, (int) (89.0f * srScale), 0.72f);
        float sprR = springDispersion[1].process(dR, (int) (103.0f * srScale), 0.72f);
        const float monoSpr = 0.5f * (sprL + sprR);
        const float lpC = 1.0f - std::exp(-2.0f * juce::MathConstants<float>::pi * 3400.0f / (float) sampleRate);
        const float hpC = 1.0f - std::exp(-2.0f * juce::MathConstants<float>::pi * 320.0f / (float) sampleRate);
        springBpLp += (monoSpr - springBpLp) * lpC;
        springBpHp += (springBpLp - springBpHp) * hpC;
        const float springBody = (springBpLp - springBpHp) * 1.35f;
        dL = dL * (1.0f - spec.springAmt * 0.45f) + (sprL * 0.6f + springBody * 0.65f) * spec.springAmt;
        dR = dR * (1.0f - spec.springAmt * 0.45f) + (sprR * 0.6f - springBody * 0.55f) * spec.springAmt;
    }

    static constexpr std::array<float, 4> baseDelays { 1487.0f, 1933.0f, 2417.0f, 3041.0f };
    static constexpr std::array<double, 4> lfoRates  { 0.37, 0.53, 0.71, 0.89 };

    const float dampCoeff = 1.0f - std::exp(-2.0f * juce::MathConstants<float>::pi * spec.dampHz / (float) sampleRate);
    const float dcCoeff   = 1.0f - std::exp(-2.0f * juce::MathConstants<float>::pi * 45.0f / (float) sampleRate);

    std::array<float, 4> taps {};
    for (int k = 0; k < 4; ++k)
    {
        fdnLfoPhase[(size_t) k] += (lfoRates[(size_t) k] * (double) spec.modRateScale) / sampleRate;
        if (fdnLfoPhase[(size_t) k] >= 1.0)
            fdnLfoPhase[(size_t) k] -= 1.0;

        const float modOff = std::sin(juce::MathConstants<float>::twoPi * (float) fdnLfoPhase[(size_t) k])
                           * spec.modDepthSamples * srScale;
        const float delayF = juce::jlimit(64.0f, (float) (fdnLineSize - 64),
                                          baseDelays[(size_t) k] * srScale + modOff);

        float readPos = (float) fdnWritePos[(size_t) k] - delayF;
        while (readPos < 0.0f) readPos += (float) fdnLineSize;
        const int i0 = ((int) readPos) & fdnLineMask;
        const int i1 = (i0 + 1) & fdnLineMask;
        const float frac = readPos - std::floor(readPos);
        const auto& line = fdnLines[(size_t) k];
        float y = line[(size_t) i0] + (line[(size_t) i1] - line[(size_t) i0]) * frac;

        fdnDampState[(size_t) k] += (y - fdnDampState[(size_t) k]) * dampCoeff;
        y = fdnDampState[(size_t) k];
        fdnDcState[(size_t) k] += (y - fdnDcState[(size_t) k]) * dcCoeff;
        taps[(size_t) k] = sanitize(y - fdnDcState[(size_t) k]);
    }

    float shimmerSig = 0.0f;
    if (spec.shimmerAmt > 0.01f)
    {
        const float tankMono = 0.25f * (taps[0] + taps[1] + taps[2] + taps[3]);
        shimmerRing[(size_t) shimmerWritePos] = tankMono;

        const double winLen = 1024.0;
        const double inc = 1.0 / winLen;
        shimmerPhaseA += inc; if (shimmerPhaseA >= 1.0) shimmerPhaseA -= 1.0;
        shimmerPhaseB += inc; if (shimmerPhaseB >= 1.0) shimmerPhaseB -= 1.0;

        auto readShimmer = [&](double ph) noexcept -> float
        {
            const float win = 0.5f - 0.5f * std::cos(juce::MathConstants<float>::twoPi * (float) ph);
            float pos = (float) shimmerWritePos - (float) ((1.0 - ph) * winLen);
            while (pos < 0.0f) pos += (float) shimmerSize;
            const int i0 = ((int) pos) & shimmerMask;
            const int i1 = (i0 + 1) & shimmerMask;
            const float fr = pos - std::floor(pos);
            return (shimmerRing[(size_t) i0] + (shimmerRing[(size_t) i1] - shimmerRing[(size_t) i0]) * fr) * win;
        };

        const float rawShim = readShimmer(shimmerPhaseA) + readShimmer(shimmerPhaseB);
        const float sLpC = 1.0f - std::exp(-2.0f * juce::MathConstants<float>::pi * 7200.0f / (float) sampleRate);
        const float sHpC = 1.0f - std::exp(-2.0f * juce::MathConstants<float>::pi * 420.0f / (float) sampleRate);
        shimmerLp += (rawShim - shimmerLp) * sLpC;
        shimmerHp += (shimmerLp - shimmerHp) * sHpC;
        shimmerSig = (shimmerLp - shimmerHp) * spec.shimmerAmt;
        shimmerWritePos = (shimmerWritePos + 1) & shimmerMask;
    }

    const float h0 = 0.5f * (taps[0] + taps[1] + taps[2] + taps[3]);
    const float h1 = 0.5f * (taps[0] - taps[1] + taps[2] - taps[3]);
    const float h2 = 0.5f * (taps[0] + taps[1] - taps[2] - taps[3]);
    const float h3 = 0.5f * (taps[0] - taps[1] - taps[2] + taps[3]);
    const std::array<float, 4> mixed { h0, h1, h2, h3 };
    const std::array<float, 4> inputs {
        dL * 0.72f + shimmerSig,
        dR * 0.72f - shimmerSig * 0.85f,
        (dL + dR) * 0.45f + shimmerSig * 0.75f,
        (dL - dR) * 0.45f - shimmerSig * 0.65f
    };

    for (int k = 0; k < 4; ++k)
    {
        const float fb = std::tanh(mixed[(size_t) k] * effectiveFeedback + inputs[(size_t) k]);
        fdnLines[(size_t) k][(size_t) fdnWritePos[(size_t) k]] = sanitize(fb);
        fdnWritePos[(size_t) k] = (fdnWritePos[(size_t) k] + 1) & fdnLineMask;
    }

    const float tankL = (taps[0] + taps[2] - taps[3] * 0.45f) * 0.58f;
    const float tankR = (taps[1] - taps[3] + taps[2] * 0.45f) * 0.58f;

    outL = sanitize((tankL + erL * spec.erMix) * spec.outGain);
    outR = sanitize((tankR + erR * spec.erMix) * spec.outGain);
}

void GlitchStepEngine::processAudio(juce::AudioBuffer<float>& buffer, const Params& params,
                                    const FxChain::Params* rackParams)
{
    if (! params.enabled)
        return;

    const int numSamples = buffer.getNumSamples();
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    if (numSamples <= 0 || numChannels <= 0)
        return;

    const auto blockPower = [&buffer, numSamples, numChannels]
    {
        double e = 0.0;
        for (int ch = 0; ch < numChannels; ++ch)
        {
            const auto* d = buffer.getReadPointer(ch);
            for (int i = 0; i < numSamples; ++i)
                e += (double) d[i] * d[i];
        }
        return (float) (e / (double) (numSamples * numChannels));
    };
    const float inPower = blockPower();

    const float baseGrainSamples = juce::jlimit(128.0f, 7000.0f,
        (float) (sampleRate * (double) juce::jlimit(15.0f, 140.0f, params.grainMs) * 0.001));

    const float lowAnchorCoeff = 1.0f - std::exp(-2.0f * juce::MathConstants<float>::pi * 155.0f / (float) sampleRate);
    const float revHpCoeff = 1.0f - std::exp(-2.0f * juce::MathConstants<float>::pi * 195.0f / (float) sampleRate);

    const float compAtkCoeff = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.006));
    const float compRelCoeff = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.085));
    const float compAmt = juce::jlimit(0.0f, 1.0f, params.comp);
    const float compDrive = 1.0f + compAmt * 0.85f;
    const float compNorm  = 1.0f / std::tanh(compDrive);
    const float threshDb = juce::jmap(compAmt, -6.0f, -22.0f);
    const float ratio = juce::jmap(compAmt, 1.5f, 5.5f);
    const float makeupGain = juce::Decibels::decibelsToGain(compAmt * 7.5f);
    const bool revActive = params.revWet > 0.002f && ! isLaneMuted(params, 3);

    const float filtAmt = isLaneMuted(params, 2) ? 0.0f : juce::jlimit(0.0f, 1.0f, params.filter);
    const int filtMode = juce::jlimit(0, numFilterModes - 1, params.filterMode);
    const float maxCutoff = juce::jmin(16000.0f, (float) sampleRate * 0.44f);
    const float svfQ = juce::jmap(juce::jlimit(0.0f, 1.0f, params.filterRes), 0.72f, 9.5f);
    const float svfK = 1.0f / svfQ;

    const float revProb = juce::jlimit(0.0f, 1.0f, params.reverse);

    // Granular cloud controls
    const float grainSpeed = std::pow(2.0f, juce::jlimit(-12.0f, 12.0f, params.grainPitch) / 12.0f);
    const float grainScatter = juce::jlimit(0.0f, 1.0f, params.grainScatter);
    const float grainSpread = juce::jlimit(0.0f, 1.0f, params.grainSpread);
    const float grainDensity = juce::jlimit(0.15f, 1.0f, params.grainDensity);
    const float scatterSamples = grainScatter * (float) sampleRate * 0.12f;
    const auto startGrain = [&](float grainSamples, float lookbackFactor, float speed, int& start, float& pan)
    {
        // Far enough back that a faster-than-realtime grain never overtakes the write head, plus the scatter
        const float lookback = grainSamples * lookbackFactor
                             + juce::jmax(0.0f, grainSamples * (speed - 1.0f))
                             + grainRandom.nextFloat() * scatterSamples;
        start = (grainWritePos - juce::jlimit(64, grainRingSize - 128, (int) lookback)) & grainRingMask;
        pan = (grainRandom.nextFloat() * 2.0f - 1.0f) * grainSpread;
    };
    const auto grainWindow = [grainDensity](double phase) noexcept
    {
        const float p = (float) phase / grainDensity;
        return p < 1.0f ? 0.5f - 0.5f * std::cos(juce::MathConstants<float>::twoPi * p) : 0.0f;
    };

    const float sectionMix = juce::jlimit(0.0f, 1.0f, params.mix);
    const float crushAmt = juce::jlimit(0.0f, 1.0f, params.crush);
    const int crushPeriod = 1 + (int) (crushAmt * crushAmt * 40.0f);
    const float crushLevels = std::pow(2.0f, 15.0f - 12.0f * crushAmt);
    const bool revLoCutOn = params.revLoCutHz > 21.0f;
    const bool revHiCutOn = params.revHiCutHz < 19900.0f;
    const float revLoCoeff = onePoleCoeff(juce::jlimit(20.0f, 2000.0f, params.revLoCutHz), sampleRate);
    const float revHiCoeff = onePoleCoeff(juce::jlimit(500.0f, juce::jmin(20000.0f, (float) sampleRate * 0.45f),
                                                       params.revHiCutHz), sampleRate);
    const float revWidth = juce::jlimit(0.0f, 2.0f, params.revWidth);

    // Stage order and the echo (response) delay
    const auto order = getChainOrder(params.chain, params.chainPermutation);
    const float echoLevel = juce::jlimit(0.0f, 1.0f, params.echoLevel);
    const bool echoOn = echoLevel > 0.002f && ! isLaneMuted(params, 9) && echoRingSize > 64;
    if (echoOn && ! echoWasOn)
    {
        // Coming back on: start from silence instead of an old answer
        for (auto& channel : echoRing)
            std::fill(channel.begin(), channel.end(), 0.0f);
        smoothedEchoDelay = 0.0f;
    }
    echoWasOn = echoOn;
    const float echoFeedback = juce::jlimit(0.0f, 1.0f, params.echoFeedback);
    const float echoDelayTarget = juce::jlimit(32.0f, (float) (echoRingSize - 8),
                                               (float) (currentStepSamples * (double) getEchoTimeSteps(params.echoTime)));
    if (smoothedEchoDelay < 16.0f)
        smoothedEchoDelay = echoDelayTarget;
    const float echoRatio = std::pow(2.0f, juce::jlimit(-12.0f, 12.0f, params.echoPitch) / 12.0f);
    const bool echoShiftOn = std::abs(params.echoPitch) > 0.01f;
    constexpr double echoShiftWindow = 2048.0;
    const double echoShiftInc = (1.0 - (double) echoRatio) / echoShiftWindow;

    auto* left = buffer.getWritePointer(0);
    auto* right = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;

    const auto readRing = [&](int ch, float pos) noexcept -> float
    {
        while (pos < 0.0f) pos += (float) grainRingSize;
        const int i0 = ((int) pos) & grainRingMask;
        const int i1 = (i0 + 1) & grainRingMask;
        const float frac = pos - std::floor(pos);
        const auto& r = grainRing[(size_t) ch];
        return r[(size_t) i0] + (r[(size_t) i1] - r[(size_t) i0]) * frac;
    };

    // Compute SVF coefficients once per stereo sample (shared across L/R, halves pow/tan trig cost)
    const float formantK2 = 1.0f / juce::jmap(params.filterRes, 1.8f, 5.5f);
    const auto processSvfStereo = [&](float& ioL, float& ioR, float fn) noexcept
    {
        const float cutoffHz = juce::jlimit(120.0f, maxCutoff, 140.0f * std::pow(82.0f, fn));
        const float g = std::tan(juce::MathConstants<float>::pi * cutoffHz / (float) sampleRate);
        const float a1 = 1.0f / (1.0f + g * (g + svfK));
        const float a2 = g * a1;
        const float a3 = g * a2;

        float b1 = 0.0f, b2 = 0.0f, b3 = 0.0f;
        if (filtMode == 3)
        {
            const float f2Hz = juce::jlimit(550.0f, 3400.0f, 700.0f + fn * 2200.0f);
            const float g2 = std::tan(juce::MathConstants<float>::pi * f2Hz / (float) sampleRate);
            b1 = 1.0f / (1.0f + g2 * (g2 + formantK2));
            b2 = g2 * b1;
            b3 = g2 * b2;
        }

        const auto runCh = [&](SvfState& st1, SvfState& st2, float v0) noexcept -> float
        {
            const float v3 = v0 - st1.ic2eq;
            const float v1 = a1 * st1.ic1eq + a2 * v3;
            const float v2 = st1.ic2eq + a2 * st1.ic1eq + a3 * v3;
            st1.ic1eq = sanitize(2.0f * v1 - st1.ic1eq);
            st1.ic2eq = sanitize(2.0f * v2 - st1.ic2eq);
            if (filtMode == 1) return v1 * 1.45f;
            if (filtMode == 2) return v0 - svfK * v1 - v2;
            if (filtMode == 3)
            {
                const float u3 = v0 - st2.ic2eq;
                const float u1 = b1 * st2.ic1eq + b2 * u3;
                const float u2 = st2.ic2eq + b2 * st2.ic1eq + b3 * u3;
                st2.ic1eq = sanitize(2.0f * u1 - st2.ic1eq);
                st2.ic2eq = sanitize(2.0f * u2 - st2.ic2eq);
                return v0 * 0.28f + v1 * 0.85f + u1 * 0.80f;
            }
            return v2 + v1 * 0.14f;
        };

        const float fltL = runCh(glitchSvf[0], glitchSvf2[0], ioL);
        const float fltR = runCh(glitchSvf[1], glitchSvf2[1], ioR);
        ioL += (fltL - ioL) * filtAmt;
        ioR += (fltR - ioR) * filtAmt;
    };

    for (int i = 0; i < numSamples; ++i)
    {
        const float inL = sanitize(left[i]);
        const float inR = right != nullptr ? sanitize(right[i]) : inL;

        grainRing[0][(size_t) grainWritePos] = inL;
        grainRing[1][(size_t) grainWritePos] = inR;

        const int st = stepIndexBuffer[(size_t) i];
        const uint8_t chopType = chopModeBuffer[(size_t) i];
        const float chopAmt = chopEnvBuffer[(size_t) i];

        const float grainSamples = (chopType == 3)
            ? juce::jmax(128.0f, baseGrainSamples * 0.5f)
            : baseGrainSamples;
        const double grainInc = 1.0 / (double) grainSamples;

        grainPhaseA += grainInc;
        if (grainPhaseA >= 1.0)
        {
            grainPhaseA -= 1.0;
            const bool revTrigger = (revProb > 0.72f)
                || (revProb > 0.20f && chopType == 2)
                || (revProb > 0.45f && (st % 3 == 1));
            grainSpeedA = grainSpeed * (chopType == 3 ? 1.5f : 1.0f);
            startGrain(grainSamples, revTrigger ? 1.35f : 1.05f, grainSpeedA, grainStartA, grainPanA);
            grainReverseA = revTrigger;
        }

        grainPhaseB += grainInc;
        if (grainPhaseB >= 1.0)
        {
            grainPhaseB -= 1.0;
            const bool revTrigger = (revProb > 0.58f && (st & 1) == 0)
                || (revProb > 0.28f && chopType == 2 && (st & 1) == 0);
            grainSpeedB = grainSpeed;
            startGrain(grainSamples, 1.15f, grainSpeedB, grainStartB, grainPanB);
            grainReverseB = revTrigger;
        }

        float procL = inL;
        float procR = inR;

        for (const int stage : order)
        {
            switch (stage)
            {
                case stageGrain:
                {
                    // Granular chopping + reverse texture; the lows below ~155 Hz stay solid
                    lowAnchorLp[0] += (procL - lowAnchorLp[0]) * lowAnchorCoeff;
                    lowAnchorLp[1] += (procR - lowAnchorLp[1]) * lowAnchorCoeff;

                    if (chopAmt > 0.002f)
                    {
                        const float winA = grainWindow(grainPhaseA);
                        const float winB = grainWindow(grainPhaseB);

                        const float offA = grainReverseA
                            ? (grainSamples - (float) grainPhaseA * grainSamples) * grainSpeedA
                            : ((float) grainPhaseA * grainSamples * grainSpeedA);
                        const float offB = grainReverseB
                            ? (grainSamples - (float) grainPhaseB * grainSamples) * grainSpeedB
                            : ((float) grainPhaseB * grainSamples * grainSpeedB);

                        // Each grain sits at its own place in the stereo field
                        const float aL = winA * (1.0f - juce::jmax(0.0f, grainPanA)), aR = winA * (1.0f + juce::jmin(0.0f, grainPanA));
                        const float bL = winB * (1.0f - juce::jmax(0.0f, grainPanB)), bR = winB * (1.0f + juce::jmin(0.0f, grainPanB));
                        const float grainL = readRing(0, (float) grainStartA + offA) * aL
                                           + readRing(0, (float) grainStartB + offB) * bL;
                        const float grainR = readRing(1, (float) grainStartA + offA * 0.94f) * aR
                                           + readRing(1, (float) grainStartB + offB * 1.06f) * bR;

                        const float dryHighL = procL - lowAnchorLp[0];
                        const float dryHighR = procR - lowAnchorLp[1];
                        procL = lowAnchorLp[0] + dryHighL * (1.0f - chopAmt * 0.72f) + grainL * (chopAmt * 0.95f);
                        procR = lowAnchorLp[1] + dryHighR * (1.0f - chopAmt * 0.72f) + grainR * (chopAmt * 0.95f);
                    }

                    // Bit / sample-rate crush belongs to the grain stage
                    if (crushAmt > 0.005f)
                    {
                        if (++crushCounter >= crushPeriod)
                        {
                            crushCounter = 0;
                            crushHold[0] = std::round(procL * crushLevels) / crushLevels;
                            crushHold[1] = std::round(procR * crushLevels) / crushLevels;
                        }
                        procL = crushHold[0];
                        procR = crushHold[1];
                    }
                    break;
                }

                case stageGate:
                {
                    procL *= gateEnvBufferL[(size_t) i];
                    procR *= gateEnvBufferR[(size_t) i];
                    break;
                }

                case stageFilter:
                {
                    if (filtAmt > 0.005f)
                    {
                        const float rest = restBuffer[(size_t) i];
                        const float dryL = procL, dryR = procR;
                        processSvfStereo(procL, procR, filterNormBuffer[(size_t) i]);
                        procL += (dryL - procL) * rest;
                        procR += (dryR - procR) * rest;
                    }
                    break;
                }

                case stageComp:
                {
                    if (compAmt > 0.005f)
                    {
                        const float det = juce::jmax(std::abs(procL), std::abs(procR));
                        const float envCoeff = det > compEnv ? compAtkCoeff : compRelCoeff;
                        compEnv += (det - compEnv) * envCoeff;

                        const float envDb = juce::Decibels::gainToDecibels(juce::jmax(1.0e-5f, compEnv));
                        float grDb = 0.0f;
                        if (envDb > threshDb)
                            grDb = (threshDb - envDb) * (1.0f - 1.0f / ratio);

                        const float targetCompGain = juce::Decibels::decibelsToGain(grDb) * makeupGain;
                        compGain += (targetCompGain - compGain) * 0.08f;

                        procL = std::tanh(procL * compGain * compDrive) * compNorm;
                        procR = std::tanh(procR * compGain * compDrive) * compNorm;
                    }
                    break;
                }

                case stageEcho:
                {
                    if (! echoOn)
                        break;

                    // Step-synced delay: what the ECHO lane sends in comes back echoTime steps later
                    smoothedEchoDelay += (echoDelayTarget - smoothedEchoDelay) * 0.0008f;
                    float readPos = (float) echoWritePos - smoothedEchoDelay;
                    while (readPos < 0.0f) readPos += (float) echoRingSize;
                    const int i0 = ((int) readPos) % echoRingSize;
                    const int i1 = (i0 + 1) % echoRingSize;
                    const float frac = readPos - std::floor(readPos);
                    float echoL = echoRing[0][(size_t) i0] + (echoRing[0][(size_t) i1] - echoRing[0][(size_t) i0]) * frac;
                    float echoR = echoRing[1][(size_t) i0] + (echoRing[1][(size_t) i1] - echoRing[1][(size_t) i0]) * frac;

                    if (echoShiftOn)
                    {
                        // Two crossfading read heads moving against the write head transpose the answer.
                        // It sits inside the feedback loop, so every repeat is transposed again.
                        echoShiftRing[0][(size_t) echoShiftWrite] = echoL;
                        echoShiftRing[1][(size_t) echoShiftWrite] = echoR;
                        echoShiftPhase += echoShiftInc;
                        echoShiftPhase -= std::floor(echoShiftPhase);
                        const double phaseB = echoShiftPhase + 0.5 - std::floor(echoShiftPhase + 0.5);
                        const float winA = 0.5f - 0.5f * std::cos(juce::MathConstants<float>::twoPi * (float) echoShiftPhase);
                        const float winB = 1.0f - winA;
                        const auto readShift = [&](int ch, double phase) noexcept
                        {
                            float pos = (float) echoShiftWrite - (float) (phase * echoShiftWindow);
                            while (pos < 0.0f) pos += (float) echoShiftSize;
                            const int a0 = ((int) pos) & echoShiftMask;
                            const int a1 = (a0 + 1) & echoShiftMask;
                            const float fr = pos - std::floor(pos);
                            const auto& ring = echoShiftRing[(size_t) ch];
                            return ring[(size_t) a0] + (ring[(size_t) a1] - ring[(size_t) a0]) * fr;
                        };
                        echoL = readShift(0, echoShiftPhase) * winA + readShift(0, phaseB) * winB;
                        echoR = readShift(1, echoShiftPhase) * winA + readShift(1, phaseB) * winB;
                        echoShiftWrite = (echoShiftWrite + 1) & echoShiftMask;
                    }

                    // Cross-fed feedback: repeats bounce between left and right
                    const float send = echoSendBuffer[(size_t) i];
                    echoRing[0][(size_t) echoWritePos] = sanitize(std::tanh(procL * send + echoR * echoFeedback));
                    echoRing[1][(size_t) echoWritePos] = sanitize(std::tanh(procR * send + echoL * echoFeedback));
                    echoWritePos = (echoWritePos + 1) % echoRingSize;

                    procL += echoL * echoLevel;
                    procR += echoR * echoLevel;
                    break;
                }

                case stageReverb:
                default:
                {
                    if (revActive)
                    {
                        revSendLp[0] += (procL - revSendLp[0]) * revHpCoeff;
                        revSendLp[1] += (procR - revSendLp[1]) * revHpCoeff;
                        const float sendAmt = juce::jmap(params.revAuto, 0.85f, revSendBuffer[(size_t) i]);
                        const float sendL = (procL - revSendLp[0]) * sendAmt;
                        const float sendR = (procR - revSendLp[1]) * sendAmt;

                        float wetL = 0.0f;
                        float wetR = 0.0f;
                        processRichReverb(sendL, sendR, params.revStyle, params.revDecay,
                                          params.revPreDelayMs, wetL, wetR);

                        // Wet-only EQ and stereo width
                        if (revLoCutOn)
                        {
                            revWetLoState[0] += (wetL - revWetLoState[0]) * revLoCoeff;
                            revWetLoState[1] += (wetR - revWetLoState[1]) * revLoCoeff;
                            wetL -= revWetLoState[0];
                            wetR -= revWetLoState[1];
                        }
                        if (revHiCutOn)
                        {
                            revWetHiState[0] += (wetL - revWetHiState[0]) * revHiCoeff;
                            revWetHiState[1] += (wetR - revWetHiState[1]) * revHiCoeff;
                            wetL = revWetHiState[0];
                            wetR = revWetHiState[1];
                        }
                        const float wetMid = 0.5f * (wetL + wetR);
                        const float wetSide = 0.5f * (wetL - wetR) * revWidth;
                        wetL = wetMid + wetSide;
                        wetR = wetMid - wetSide;

                        const float autoGate = juce::jmap(params.revAuto, 1.0f, revOpenBuffer[(size_t) i]);
                        const float wet = juce::jlimit(0.0f, 1.0f, params.revWet * autoGate);
                        const float dry = 1.0f - wet * 0.30f;

                        procL = sanitize(procL * dry + wetL * wet * 1.18f);
                        procR = sanitize(procR * dry + wetR * wet * 1.18f);
                    }
                    break;
                }
            }
        }

        left[i] = inL + (procL - inL) * sectionMix;
        if (right != nullptr)
            right[i] = inR + (procR - inR) * sectionMix;

        grainWritePos = (grainWritePos + 1) & grainRingMask;
    }

    if (rackParams != nullptr)
        processUserRows(buffer, params, *rackParams);

    // Section level: gating and chopping take energy out, so a sequenced sound came out several dB quieter
    // than the dry one. Half of the loss is made up (never more than +6 dB, never a cut), following slowly
    // (~1.5 s) and only while there is input, so the rhythm keeps its accents and the tails are not pulled up.
    {
        const float follow = 1.0f - std::exp(-(float) numSamples / (float) (sampleRate * 1.5));
        sectionInPower += (inPower - sectionInPower) * follow;
        sectionOutPower += (blockPower() - sectionOutPower) * follow;
        if (sectionInPower > 1.0e-6f && sectionOutPower > 1.0e-9f)
        {
            const float target = juce::jlimit(1.0f, 2.0f, std::pow(sectionInPower / sectionOutPower, 0.25f));
            sectionMakeup += (target - sectionMakeup) * follow;
        }
        const float gain = 1.0f + (sectionMakeup - 1.0f) * juce::jlimit(0.0f, 1.0f, params.mix);
        if (std::abs(gain - 1.0f) > 1.0e-3f)
            buffer.applyGain(0, numSamples, gain);
    }
}

// User effect rows run after the built-in stages, one after the other. Each row runs its effect on a copy
// of the signal and blends it in by the row's step value (smoothed, so a step change never clicks).
// The effect's sound comes from the rack's bank A parameters; the rack's own enable and slots do not matter.
void GlitchStepEngine::processUserRows(juce::AudioBuffer<float>& buffer, const Params& params,
                                       const FxChain::Params& rackParams) noexcept
{
    const int numSamples = buffer.getNumSamples();
    const int numChannels = juce::jmin(2, buffer.getNumChannels());
    const float sectionMix = juce::jlimit(0.0f, 1.0f, params.mix);
    const float gainCoeff = 1.0f - std::exp(-1.0f / (float) (sampleRate * 0.004));

    for (int slot = 0; slot < numUserRows; ++slot)
    {
        const int r = juce::jlimit(0, numUserRows - 1, params.userRowOrder[(size_t) slot]);
        auto& row = userRows[(size_t) r];
        const int effect = getUserRowEffect(params.userRowType[(size_t) r]);
        const bool bypassed = isLaneMuted(params, firstUserLane + r);
        const auto& steps = params.userRowSteps[(size_t) r];

        bool anyStep = false;
        for (const float step : steps)
            anyStep = anyStep || step > 0.0005f;

        // An empty, bypassed or silent row costs nothing once its last blend has faded out
        if (effect < 0 || row.wet.getNumSamples() < numSamples
            || ((bypassed || ! anyStep || sectionMix <= 0.0f) && row.gain < 1.0e-4f))
        {
            if (row.effect >= 0)
                row.fx.clearEffectLevel(row.effect);
            row.gain = 0.0f;
            row.effect = -1;
            row.wasStepActive = false;
            row.dryPower = row.wetPower = 0.0f;
            row.makeup = 1.0f;
            continue;
        }
        if (row.effect >= 0 && row.effect != effect)
        {
            row.fx.clearEffectLevel(row.effect);
            row.dryPower = row.wetPower = 0.0f;   // a new effect is matched from scratch
            row.makeup = 1.0f;
        }
        row.effect = effect;

        const int firstSt = numSamples > 0 ? juce::jlimit(0, numSteps - 1, stepIndexBuffer[0]) : 0;
        const bool stepActiveNow = ! bypassed && steps[(size_t) firstSt] > 0.01f
                                && (numSamples <= 0 || restBuffer[0] < 0.5f);
        const bool risingEdge = stepActiveNow && ! row.wasStepActive;
        row.wasStepActive = stepActiveNow;

        // The effect at full wet: the step value is the blend
        auto fx = rackParams;
        switch (effect)
        {
            case FxChain::distortion:   fx.distEnable = true;    fx.distMix = 1.0f;    break;
            case FxChain::chorusFx:     fx.chorusEnable = true;  fx.chorusMix = 1.0f;  break;
            case FxChain::delayFx:      fx.delayEnable = true;   fx.delayMix = 1.0f;   break;
            case FxChain::reverbFx:     fx.reverbEnable = true;  fx.reverbMix = 1.0f;  break;
            case FxChain::phaserFx:     fx.phaserEnable = true;  fx.phaserMix = 1.0f;  break;
            case FxChain::flangerFx:    fx.flangerEnable = true; fx.flangerMix = 1.0f; break;
            case FxChain::compressorFx: fx.compEnable = true;    fx.compMix = 1.0f;    break;
            case FxChain::eqFx:         fx.eqEnable = true;                            break;
            case FxChain::crushFx:      fx.crushEnable = true;   fx.crushMix = 1.0f;   break;
            case FxChain::tremoloFx:    fx.tremEnable = true;                          break;
            case FxChain::filterFx:     fx.filterEnable = true;  fx.filterMix = 1.0f;  break;
            case FxChain::tapeStopFx:   fx.tapeEnable = true;    fx.tapeMix = 1.0f; fx.tapeTrigger = risingEdge; break;
            case FxChain::stutterFx:    fx.stutterEnable = true; fx.stutterMix = 1.0f; break;
            case FxChain::granularFx:   fx.grainEnable = true;   fx.grainMix = 1.0f;   break;
            case FxChain::ringModFx:    fx.ringEnable = true;    fx.ringMix = 1.0f;    break;
            case FxChain::resonatorFx:  fx.resEnable = true;     fx.resMix = 1.0f;     break;
            case FxChain::pitchFx:      fx.pitchEnable = true;   fx.pitchMix = 1.0f;   break;
            case FxChain::transientFx:  fx.transEnable = true;   fx.transMix = 1.0f;   break;
            case FxChain::formantFx:    fx.formantEnable = true; fx.formantMix = 1.0f; break;
            default: break;
        }

        juce::AudioBuffer<float> wet(row.wet.getArrayOfWritePointers(), numChannels, numSamples);
        for (int ch = 0; ch < numChannels; ++ch)
            wet.copyFrom(ch, 0, buffer, ch, 0, numSamples);
        row.fx.processEffect(effect, wet, fx);

        // Level match: every row effect comes out about as loud as it went in, so switching rows on and off
        // changes the sound, not the volume. The followers are slow (~0.4 s), the gain only moves while there
        // is input (a delay or reverb tail is not pulled up), and it never corrects more than 9 dB.
        {
            const float follow = 1.0f - std::exp(-(float) numSamples / (float) (sampleRate * 0.4));
            double dry = 0.0, wetE = 0.0;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const auto* d = buffer.getReadPointer(ch);
                const auto* w = wet.getReadPointer(ch);
                for (int i = 0; i < numSamples; ++i)
                {
                    dry += (double) d[i] * d[i];
                    wetE += (double) w[i] * w[i];
                }
            }
            const float norm = 1.0f / (float) juce::jmax(1, numSamples * numChannels);
            row.dryPower += ((float) dry * norm - row.dryPower) * follow;
            row.wetPower += ((float) wetE * norm - row.wetPower) * follow;
            if (row.dryPower > 1.0e-6f && row.wetPower > 1.0e-9f)
            {
                const float target = juce::jlimit(0.355f, 2.82f, std::sqrt(row.dryPower / row.wetPower));
                row.makeup += (target - row.makeup) * follow;
            }
            if (std::abs(row.makeup - 1.0f) > 1.0e-3f)
                wet.applyGainRamp(0, numSamples, row.makeup, row.makeup);
        }

        auto* outL = buffer.getWritePointer(0);
        auto* outR = numChannels > 1 ? buffer.getWritePointer(1) : nullptr;
        const auto* wetL = wet.getReadPointer(0);
        const auto* wetR = numChannels > 1 ? wet.getReadPointer(1) : nullptr;
        for (int i = 0; i < numSamples; ++i)
        {
            const int st = juce::jlimit(0, numSteps - 1, stepIndexBuffer[(size_t) i]);
            const float target = bypassed ? 0.0f : juce::jlimit(0.0f, 1.0f, steps[(size_t) st]) * sectionMix
                                                 * (1.0f - restBuffer[(size_t) i]);
            row.gain += (target - row.gain) * gainCoeff;
            outL[i] = sanitize(outL[i] + (wetL[i] - outL[i]) * row.gain);
            if (outR != nullptr)
                outR[i] = sanitize(outR[i] + (wetR[i] - outR[i]) * row.gain);
        }
    }
}
