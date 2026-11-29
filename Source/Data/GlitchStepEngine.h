#pragma once

#include <JuceHeader.h>
#include "LfoData.h"
#include "FxChain.h"
#include <array>
#include <atomic>
#include <functional>
#include <vector>

class GlitchStepEngine final
{
public:
    static constexpr int numSteps = 16;
    static constexpr int numGrooves = 12;
    static constexpr int numIntervalSets = 16;
    // The first 44 presets are the original bank; the style bank (Techno, Progressive Psy, Dark Prog,
    // Zenonesque, Hellquist: 8 each) is appended after them so saved pattern indices never move.
    static constexpr int numClassicPresets = 44;
    static constexpr int numStylePresets = 64;
    static constexpr int numPresets = numClassicPresets + numStylePresets;
    static constexpr int numChains = 6;
    enum Stage { stageGrain, stageGate, stageFilter, stageComp, stageEcho, stageReverb, numStages };
    using ChainOrder = std::array<int, numStages>;
    static constexpr int numChainOrders = 720;  // 6!
    static ChainOrder getChainOrder(int chain, int permutation) noexcept;
    static int getChainPermutation(int chain, const ChainOrder& order) noexcept;
    static constexpr int numEchoTimes = 6;
    static constexpr int numRhythms = 22;
    static constexpr int numGateModes = 4;
    static constexpr int numReverbStyles = 6;
    static constexpr int numFilterModes = 4;
    static constexpr int numLengthChoices = 4; // 4, 8, 12, 16

    enum class ReverbStyle
    {
        lushPlate = 0,
        darkHall,
        shimmerCloud,
        dubSpring,
        cathedral,
        tribalRoom,
        count
    };

    enum class FilterMode
    {
        warmLp = 0,
        resoBp,
        acidHp,
        formant,
        count
    };

    struct Params
    {
        bool enabled { false };
        bool sync { true };
        int division { 6 };      // 1/16
        float rateHz { 8.0f };
        int lengthChoice { 3 };  // 0=4, 1=8, 2=12, 3=16 steps
        int groove { 0 };
        int intervalSet { 0 };
        int revStyle { 0 };
        int filterMode { 0 };

        float chop { 0.45f };
        float grainMs { 48.0f };
        float reverse { 0.35f };
        float gate { 0.55f };
        float swing { 0.15f };
        float comp { 0.60f };
        float filter { 0.38f };
        float filterRes { 0.42f };
        float revWet { 0.45f };
        float revDecay { 0.55f };
        float revAuto { 0.75f };
        float melody { 0.40f };

        // Section-wide extensions (defaults leave the original sound untouched)
        float mix { 1.0f };            // dry/wet of the whole GlitchFX section
        float soft { 0.0f };           // SMOOTH: 0 = hard-cut steps (the earlier sound), 1 = flowing
        float accentAmt { 0.60f };     // depth of the ACCENT lane
        float bendRange { 2.0f };      // semitones reached by a full BEND lane value
        float crush { 0.0f };          // bit / sample-rate reduction
        float revPreDelayMs { 0.0f };  // added on top of the reverb style's own pre-delay
        float revLoCutHz { 20.0f };
        float revHiCutHz { 20000.0f };
        float revWidth { 1.0f };

        // GATE behaviour: 0 = Step (uses pattern L/R levels), 1 = Pump (beat-synced ducking),
        // 2 = Trance (hard on/off from L/R pattern), 3 = Swell (each step fades in).
        // The main sequencer GATE row controls dry/wet of this gate effect per step.
        int gateMode { 0 };
        int gateGrid { 0 };            // 0 = Follow Seq grid, else its own step length (getGateGridQuarters)
        int gateSteps { 16 };          // length of its pattern
        std::array<float, numSteps> tranceSteps { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
                                                  1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
        std::array<float, numSteps> tranceStepsR { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f,
                                                   1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f };
        int timeSet { 0 };             // which repeat counts the TIME lane uses
        float timeChance { 1.0f };     // how often a TIME step really repeats; below 1 the pattern varies per pass
        float timeShape { 0.0f };      // -1 = repeats die away, +1 = repeats build up

        // How the sequence starts: 0 = Retrig (restarts when a note starts from silence),
        // 1 = Free (never restarts on notes), 2 = Env (plays the loop once per note, then the effects rest)
        int trigMode { 0 };
        // 1 = every step plays its effects; lower = that share of steps, rolled per step and pass, play dry
        float density { 1.0f };
        // Bar meter (only with SYNC): bar length in quarter notes, 0 = off, and where bars are counted from
        double barQuarters { 0.0 };
        double barStartPpq { 0.0 };

        // Loop range inside the 16 steps (set by the loop brace in the sequencer)
        int loopStart { 0 };
        int loopLen { numSteps };

        // A bypassed lane behaves as if it was not there (built-in lanes, then the user effect rows)
        std::array<bool, 16> laneBypass {};
        // Bitmask of soloed lanes (bit i = lane i). When non-zero, every lane not in the mask is muted/bypassed.
        uint32_t laneSoloMask { 0 };

        // Granular cloud (grains are cut from the last ~300 ms of the synth's output)
        float grainPitch { 0.0f };     // semitones the grains are played back at
        float grainScatter { 0.0f };   // random start position: 0 = always the newest audio
        float grainSpread { 0.0f };    // random stereo placement per grain
        float grainDensity { 1.0f };   // 1 = grains overlap seamlessly, lower = gaps between them

        // Gate feel
        float gateLength { 0.5f };     // 0.5 = the groove's own step length; lower = stabs, higher = legato
        float gateSmooth { 0.3f };     // edge softness of the gate

        std::array<float, numSteps> steps {
            1.00f, 0.35f, 0.85f, 0.25f, 0.95f, 0.45f, 0.80f, 0.30f,
            0.96f, 0.30f, 0.78f, 0.50f, 0.92f, 0.38f, 0.88f, 0.42f
        };
        std::array<float, numSteps> chopSteps {
            0.15f, 0.75f, 0.20f, 0.90f, 0.15f, 0.65f, 0.95f, 0.60f,
            0.20f, 0.60f, 0.35f, 0.85f, 0.15f, 0.78f, 0.98f, 0.82f
        };
        std::array<float, numSteps> filtSteps {
            0.88f, 0.35f, 0.72f, 0.95f, 0.50f, 0.78f, 0.42f, 0.92f,
            0.84f, 0.42f, 0.65f, 0.98f, 0.56f, 0.82f, 0.38f, 1.00f
        };
        std::array<float, numSteps> revSteps {
            0.12f, 0.55f, 0.15f, 0.95f, 0.10f, 0.35f, 0.92f, 0.70f,
            0.10f, 0.45f, 0.22f, 0.90f, 0.12f, 0.42f, 0.96f, 0.85f
        };

        // Sequencer lanes: TIME (ratchet 1x..4x), TUNE (semitones), ACCENT, BEND (-1..1), HOLD (tie)
        std::array<float, numSteps> timeSteps {};
        std::array<float, numSteps> tuneSteps {};
        std::array<float, numSteps> accentSteps {};
        std::array<float, numSteps> bendSteps {};
        std::array<float, numSteps> holdSteps {};

        // ECHO: the "response" in call and response. The ECHO lane says which steps are sent into a
        // step-synced delay; the answer comes back echoTime steps later, optionally transposed.
        std::array<float, numSteps> echoSteps {};
        float echoLevel { 0.0f };
        int echoTime { 3 };          // index into 1 / 2 / 3 / 4 / 6 / 8 steps
        float echoFeedback { 0.35f };
        float echoPitch { 0.0f };    // semitones added to every repeat

        // Order of the processing stages (see getChainNames)
        int chain { 0 };
        int chainPermutation { 0 };  // zero preserves the original host-automatable chain choice

        // User effect rows: a rack effect type per row (0 = none, see getUserRowTypeNames), an optional
        // FxPresets index applied to the dedicated FX-SEQ FXS_ bank (-1 = leave FXS_ untouched), and steps.
        std::array<int, 6> userRowType {};
        std::array<int, 6> userRowPreset { -1, -1, -1, -1, -1, -1 };
        std::array<int, 6> userRowOrder { 0, 1, 2, 3, 4, 5 };
        std::array<std::array<float, numSteps>, 6> userRowSteps {};

        // Bitmask of built-in lanes (0..9, bit 6 ACCENT always 0) active in this preset.
        // Non-zero masks let the UI display only the channels relevant to the loaded preset.
        uint32_t visibleBuiltInMask { 0u };
    };

    // Step lanes in display order: the four FX lanes, then the five sequencer lanes.
    static constexpr int numLanes = 10;
    static constexpr int numLegacyLanes = 9;   // lanes that existed before the ECHO lane was appended
    static constexpr int numFxLanes = 4;
    struct LaneInfo
    {
        const char* name;
        const char* paramPrefix;
        float minValue;
        float maxValue;
        float interval;
    };
    // User effect rows follow the built-in lanes as lanes numLanes .. numAllLanes - 1. Each one runs its own
    // instance of a rack effect, set up from the rack's bank A parameters, with the steps as its wet amount.
    static constexpr int numUserRows = 6;
    static constexpr int firstUserLane = numLanes;
    static constexpr int numAllLanes = numLanes + numUserRows;
    static_assert(std::tuple_size<decltype(Params::laneBypass)>::value == (size_t) numAllLanes, "one bypass per lane");
    static_assert(std::tuple_size<decltype(Params::userRowType)>::value == (size_t) numUserRows, "one type per user row");
    static bool isUserLane(int laneIndex) noexcept { return laneIndex >= firstUserLane && laneIndex < numAllLanes; }
    static bool isLaneMuted(const Params& params, int lane) noexcept
    {
        if (lane < 0 || lane >= numAllLanes)
            return true;
        if (params.laneSoloMask != 0u)
            return (params.laneSoloMask & (1u << (uint32_t) lane)) == 0u;
        return params.laneBypass[(size_t) lane];
    }
    static juce::StringArray getUserRowTypeNames();          // "None" first, then the effects a row can run
    static const char* getUserRowShortName(int typeChoice) noexcept;
    static int getUserRowEffect(int typeChoice) noexcept;    // FxChain::Effect, or -1 for "None"
    static juce::String getUserRowTypeId(int row);           // GLITCH_FXROW1_TYPE ..

    static const LaneInfo& getLaneInfo(int laneIndex) noexcept;

    // Finer preset locks (session state of the editor, not parameters), packed into one mask:
    // bit lane       - that row's steps, bypass and (user rows) effect type
    // bit 16 + tab   - every selector and knob of that FX-Seq tab (GATE, GRAIN, FILT, REV, ECHO, PITCH, OUT)
    // bit 24         - the loop brace / loop length
    // A locked parameter keeps its value when an FX-Seq preset, pattern, randomiser or synth preset is applied.
    static constexpr int numLockTabs = 7;
    static constexpr uint32_t laneLockBit(int lane) noexcept { return 1u << (uint32_t) lane; }
    static constexpr uint32_t tabLockBit(int tab) noexcept { return 1u << (uint32_t) (16 + tab); }
    static constexpr uint32_t loopLockBit = 1u << 24;
    static bool isParamLocked(const juce::String& paramId, uint32_t lockMask);
    // TIME lane: the step's level picks one of three repeat counts from the chosen set (0 = no repeat)
    static int getRatchetCount(float timeValue, int timeSet = 0) noexcept;
    static juce::StringArray getTimeSetNames();

    static juce::StringArray getGrooveNames();
    static juce::StringArray getIntervalSetNames();
    static juce::StringArray getReverbStyleNames();
    static juce::StringArray getFilterModeNames();
    static juce::StringArray getLengthChoiceNames();
    static juce::StringArray getTrigModeNames() { return { "Retrig", "Free", "Env" }; }
    enum TrigMode { trigRetrig = 0, trigFree, trigEnv };
    static juce::StringArray getGateModeNames();
    static juce::StringArray getChainNames();
    static juce::StringArray getEchoTimeNames();
    static int getEchoTimeSteps(int choice) noexcept;
    // Rhythm templates for the GATE lane: 16 steps, true = hit, false = rest
    static juce::StringArray getRhythmNames();
    static std::array<bool, numSteps> getRhythm(int rhythmIndex) noexcept;
    // Fills one lane (GlitchStepEngine lane index) with a new musical pattern, leaving the others alone.
    // A locked lane (see isParamLocked) is left as it is.
    static void randomizeLane(juce::AudioProcessorValueTreeState& apvts, int laneIndex, juce::Random& rng,
                              uint32_t lockMask = 0);
    static int getActiveStepCount(int lengthChoice) noexcept;
    static juce::StringArray getPresetNames();
    static Params getPreset(int presetIndex) noexcept;
    static Params generateMusicalRandom(juce::Random& rng) noexcept;
    // Returns a Params whose five sequencer lanes (time/tune/accent/bend/hold) are filled in.
    static Params generateSequencerLanes(int grooveIndex, int intervalSetIndex, juce::Random& rng) noexcept;
    static void applyParamsToApvts(juce::AudioProcessorValueTreeState& apvts,
                                   const Params& params,
                                   bool forceEnable = false,
                                   uint32_t lockMask = 0);
    // Every parameter value a Params stands for (applyParamsToApvts without the enable switch and locks),
    // so a factory synth preset can carry an FX-Seq preset in its state
    static void forEachParamValue(const Params& params, const std::function<void(const juce::String&, float)>& set);

    static std::array<int, 3> getIntervalsForSet(int setIndex) noexcept;
    static int getStepPitchShiftSemitones(int grooveIndex, int intervalSetIndex, float melodyAmount,
                                          int stepIndex, int barIndex = 0) noexcept;
    static bool isStepChopAccent(int grooveIndex, int stepIndex) noexcept;

    void prepare(double sampleRate, int maxBlockSize);
    void reset() noexcept;
    void triggerNoteOnReset() noexcept;

    void prepareBlock(int numSamples,
                      double hostBpm,
                      double hostPpq,
                      bool hostPlaying,
                      const Params& params);

    const float* getPitchOffsetBuffer() const noexcept { return pitchOffsetBuffer.data(); }
    bool isPitchModActive() const noexcept { return pitchModActive; }
    bool isEnvPassFinished() const noexcept { return envFinished; }

    // rackParams: the FX rack's bank A settings, which the user effect rows take their sound from.
    // Without them (or with every row empty) the user rows do not run.
    void processAudio(juce::AudioBuffer<float>& buffer, const Params& params,
                      const FxChain::Params* rackParams = nullptr);

    int getVisualStep() const noexcept { return visualStep.load(std::memory_order_relaxed); }
    int getVisualGateStep() const noexcept { return visualGateStep.load(std::memory_order_relaxed); }
    // The gate pattern's grid ("Seq Grid" follows the main sequencer, else all musical divisions & time signatures).
    // Legacy indices 0..6 are preserved for 100% preset compatibility; new divisions are appended at 7..31.
    static constexpr int numGateGrids = 32;
    static juce::StringArray getGateGridNames()
    {
        return {
            // 0..6 legacy (DO NOT REORDER)
            "Seq Grid", "1/4", "1/8", "1/8 T", "1/16", "1/16 T", "1/32",
            // 7..10 bars
            "8/1", "4/1", "3/1", "2/1",
            // 11..13 straight
            "1/1", "1/2", "1/64",
            // 14..20 dotted
            "2/1 D", "1/1 D", "1/2 D", "1/4 D", "1/8 D", "1/16 D", "1/32 D",
            // 21..25 triplets
            "1/1 T", "1/2 T", "1/4 T", "1/32 T", "1/64 T",
            // 26..31 odd / poly / tuplets
            "3/4", "5/8", "7/8", "1/8 Q5", "1/16 Q5", "1/16 S7"
        };
    }
    static double getGateGridQuarters(int choice) noexcept
    {
        constexpr double quarters[numGateGrids] {
            0.0, 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0, 0.125,
            32.0, 16.0, 12.0, 8.0,
            4.0, 2.0, 0.0625,
            12.0, 6.0, 3.0, 1.5, 0.75, 0.375, 0.1875,
            8.0 / 3.0, 4.0 / 3.0, 2.0 / 3.0, 1.0 / 12.0, 1.0 / 24.0,
            3.0, 2.5, 3.5, 0.4, 0.2, 1.0 / 7.0
        };
        return quarters[juce::jlimit(0, numGateGrids - 1, choice)];
    }
    int getVisualBar() const noexcept { return visualBar.load(std::memory_order_relaxed); }
    float getVisualStepPhase() const noexcept { return visualStepPhase.load(std::memory_order_relaxed); }
    float getVisualReverbOpen() const noexcept { return visualReverbOpen.load(std::memory_order_relaxed); }
    float getVisualGateGain() const noexcept { return visualGateGain.load(std::memory_order_relaxed); }
    float getVisualPitchShift() const noexcept { return visualPitchShift.load(std::memory_order_relaxed); }

private:
    static constexpr int grainRingSize = 16384;
    static constexpr int grainRingMask = grainRingSize - 1;

    static constexpr int preDelaySize = 32768; // style pre-delay + up to 250 ms user pre-delay
    static constexpr int preDelayMask = preDelaySize - 1;
    static constexpr int diffuserSize = 1024;
    static constexpr int diffuserMask = diffuserSize - 1;
    static constexpr int fdnLineSize  = 8192;
    static constexpr int fdnLineMask  = fdnLineSize - 1;
    static constexpr int shimmerSize  = 2048;
    static constexpr int shimmerMask  = shimmerSize - 1;

    struct SvfState
    {
        float ic1eq { 0.0f };
        float ic2eq { 0.0f };
        void reset() noexcept { ic1eq = 0.0f; ic2eq = 0.0f; }
    };

    struct AllpassDelay
    {
        std::array<float, diffuserSize> buf {};
        int writePos { 0 };
        void reset() noexcept { buf.fill(0.0f); writePos = 0; }
        float process(float x, int delaySamples, float g) noexcept
        {
            const int d = juce::jlimit(8, diffuserSize - 2, delaySamples);
            const int readPos = (writePos - d) & diffuserMask;
            const float delayed = buf[(size_t) readPos];
            const float v = x - g * delayed;
            buf[(size_t) writePos] = std::isfinite(v) ? v : 0.0f;
            writePos = (writePos + 1) & diffuserMask;
            return delayed + g * v;
        }
    };

    // One rack effect instance per user row, with its own copy of the input for the dry / wet blend
    struct UserRowState
    {
        FxChain fx;
        juce::AudioBuffer<float> wet;
        float gain { 0.0f };       // smoothed wet amount
        int effect { -1 };         // effect running last block, -1 = idle
        bool wasStepActive { false };
        // Level match: slow power followers of what goes in and what comes out, and the makeup gain from them
        float dryPower { 0.0f }, wetPower { 0.0f };
        float makeup { 1.0f };
    };
    std::array<UserRowState, numUserRows> userRows;
    void processUserRows(juce::AudioBuffer<float>& buffer, const Params& params, const FxChain::Params& rackParams) noexcept;

    void processRichReverb(float inL, float inR, int styleIndex, float decayControl,
                           float extraPreDelayMs, float& outL, float& outR) noexcept;

    double sampleRate { 48000.0 };
    double stepPhase { 0.0 };
    int currentStep { 0 };
    int currentBar { 0 };

    float smoothedPitch { 0.0f };
    float smoothedGateL { 1.0f };
    float smoothedGateR { 1.0f };
    float smoothedFilterNorm { 0.85f };
    float smoothedRevWetGate { 0.0f };
    float smoothedRevSend { 0.0f };
    float compEnv { 0.0f };
    float compGain { 1.0f };
    // Section level: slow followers of the power going in and coming out, and the makeup gain from them
    float sectionInPower { 0.0f }, sectionOutPower { 0.0f }, sectionMakeup { 1.0f };

    std::array<float, 2> lowAnchorLp {};
    std::array<float, 2> revSendLp {};
    std::array<SvfState, 2> glitchSvf {};
    std::array<SvfState, 2> glitchSvf2 {}; // 2nd formant band

    std::array<std::array<float, grainRingSize>, 2> grainRing {};
    int grainWritePos { 0 };
    double grainPhaseA { 0.0 };
    double grainPhaseB { 0.5 };
    int grainStartA { 0 };
    int grainStartB { 0 };
    bool grainReverseA { false };
    bool grainReverseB { false };

    std::array<std::array<float, preDelaySize>, 2> preDelayRing {};
    int preDelayWritePos { 0 };
    std::array<std::array<AllpassDelay, 4>, 2> inputDiffusers {};
    std::array<std::array<float, fdnLineSize>, 4> fdnLines {};
    std::array<int, 4> fdnWritePos {};
    std::array<float, 4> fdnDampState {};
    std::array<float, 4> fdnDcState {};
    std::array<double, 4> fdnLfoPhase {};
    std::array<float, shimmerSize> shimmerRing {};
    int shimmerWritePos { 0 };
    double shimmerPhaseA { 0.0 };
    double shimmerPhaseB { 0.5 };
    float shimmerLp { 0.0f };
    float shimmerHp { 0.0f };
    std::array<AllpassDelay, 2> springDispersion {};
    float springBpLp { 0.0f };
    float springBpHp { 0.0f };

    float smoothedPreDelaySamples { 0.0f };
    std::array<float, 2> revWetLoState {};
    std::array<float, 2> revWetHiState {};
    // Echo (response) delay and its pitch shifter
    static constexpr int echoShiftSize = 4096;
    static constexpr int echoShiftMask = echoShiftSize - 1;
    std::array<std::vector<float>, 2> echoRing;
    int echoRingSize { 0 };
    int echoWritePos { 0 };
    float smoothedEchoDelay { 0.0f };
    float smoothedEchoSend { 0.0f };
    bool echoWasOn { false };
    std::array<std::array<float, echoShiftSize>, 2> echoShiftRing {};
    int echoShiftWrite { 0 };
    double echoShiftPhase { 0.0 };
    double currentStepSamples { 6000.0 };
    std::vector<float> echoSendBuffer;

    juce::Random grainRandom;
    juce::Random timeRandom;
    int timeRollStep { -1 };
    int timeRollBar { -1 };
    bool timeRollFires { true };
    juce::Random densityRandom;
    bool densityFires { true };      // DENSITY roll of the current step
    bool envFinished { false };      // Env mode: the loop has played once, the effects rest
    float smoothedRest { 0.0f };     // 0 = effects play, 1 = this step rests (thinned or Env finished)
    double gatePosSteps { 0.0 };     // the gate's own clock, in gate steps, 0 .. gateSteps
    std::atomic<int> visualGateStep { 0 };
    double barPosQuarters { 0.0 };   // bar meter without the host clock: quarters since the last bar line
    float grainSpeedA { 1.0f }, grainSpeedB { 1.0f };
    float grainPanA { 0.0f }, grainPanB { 0.0f };
    int crushCounter { 0 };
    std::array<float, 2> crushHold {};

    std::vector<float> pitchOffsetBuffer;
    std::vector<float> gateEnvBufferL;
    std::vector<float> gateEnvBufferR;
    std::vector<float> chopEnvBuffer;
    std::vector<float> filterNormBuffer;
    std::vector<float> revOpenBuffer;
    std::vector<float> revSendBuffer;
    std::vector<int> stepIndexBuffer;
    std::vector<uint8_t> chopModeBuffer;
    std::vector<float> restBuffer;   // smoothedRest per sample, read by the filter stage and the user rows
    bool pitchModActive { false };
    bool wasEnabled { false };

    std::atomic<int> visualStep { 0 };
    std::atomic<int> visualBar { 0 };
    std::atomic<float> visualStepPhase { 0.0f };
    std::atomic<float> visualReverbOpen { 0.0f };
    std::atomic<float> visualGateGain { 1.0f };
    std::atomic<float> visualPitchShift { 0.0f };
};
