// SkiftAudioProcessor: parameters, presets, MIDI/arp/sequencer handling and the audio engine of the plugin.

#pragma once

#include <JuceHeader.h>
#include <array>
#include <cstdint>
#include <limits>
#include "Data/ParameterLookupCache.h"
#include "Data/SampleBank.h"
#include "Data/FxChain.h"
#include "Data/GlitchStepEngine.h"
#include "Data/BarMeter.h"
#include "Data/MacroAutomation.h"
#include "Data/SeqScores.h"
#include "Data/SeqClip.h"
#include "Data/ParameterHistory.h"
#include "Data/WaveformCapture.h"
#include "Data/VoiceRenderPool.h"
#include "Presets/PresetManager.h"
#include "SynthSound.h"
#include "SynthVoice.h"

class VoiceManagedSynthesiser final : public juce::Synthesiser
{
public:
    enum class Mode
    {
        poly = 0,
        mono,
        legato,
        unison,          // every voice stacked on one note, retriggered
        unisonLegato     // the same stack, played legato
    };

    enum class Priority
    {
        last = 0,
        low,
        high
    };

    static constexpr int maxVoices = 16;

    void setConfiguration(int modeValue, int voiceCount, int priorityValue);
    void resetPerformanceState() noexcept;
    void noteOn(int midiChannel, int midiNoteNumber, float velocity) override;

    // The pool renderVoices spreads the voices over while it runs (MULTI-CORE VOICES); null renders in turn
    void setRenderPool(VoiceRenderPool* pool) noexcept { renderPool = pool; }

protected:
    void handleMidiEvent(const juce::MidiMessage& message) override;
    void handleSustainPedal(int channel, bool isDown) override;
    void renderVoices(juce::AudioBuffer<float>& outputAudio, int startSample, int numSamples) override;

private:
    struct HeldNote
    {
        uint16_t pressCount { 0 };
        bool sustained { false };
        float velocity { 0.0f };
        uint64_t order { 0 };

        bool isHeld() const noexcept { return pressCount > 0 || sustained; }
    };

    struct SelectedNote
    {
        int note { -1 };
        int channel { 1 };
        float velocity { 0.0f };
        uint64_t order { 0 };

        bool isValid() const noexcept { return note >= 0; }
    };

    static int noteSlot(int channel, int note) noexcept;
    void resetMonoState() noexcept;
    void handleMonoNoteOn(const juce::MidiMessage& message);
    void handleMonoNoteOff(const juce::MidiMessage& message);
    SelectedNote selectHeldNote() const noexcept;
    void updateSelectedMonoNote(bool forceRetrigger, float releaseVelocity);
    void startSelectedMonoNote(const SelectedNote& selected, SynthVoice::StartBehaviour behaviour);
    void releaseActiveMonoNote(float velocity);
    void updateVoiceAllocation() noexcept;
    static void renderVoiceTask(void* synthesiser, int taskIndex);

    // Below this many samples (a stretch between two MIDI events) waking the workers costs more than it saves
    static constexpr int minParallelSamples = 32;
    VoiceRenderPool* renderPool { nullptr };
    std::array<SynthVoice*, maxVoices> parallelVoices {};
    int parallelChannels { 0 };
    int parallelStart { 0 };
    int parallelSamples { 0 };

    std::array<HeldNote, 16 * 128> heldNotes {};
    std::array<bool, 16> sustainDown {};
    std::array<int, 16> modWheelValues {};
    uint64_t noteOrderCounter { 0 };
    bool isLegatoMode() const noexcept { return mode == Mode::legato || mode == Mode::unisonLegato; }
    bool isUnisonMode() const noexcept { return mode == Mode::unison || mode == Mode::unisonLegato; }
    int stackSize() const noexcept { return isUnisonMode() ? juce::jlimit(1, 8, configuredVoiceCount) : 1; }

    Mode mode { Mode::poly };
    Priority priority { Priority::last };
    int configuredVoiceCount { 8 };
    int activeMonoNote { -1 };
    int activeMonoChannel { 1 };
    float lastTriggeredFrequencyHz { 0.0f };
};

//==============================================================================
/**
*/
class SkiftAudioProcessor  : public juce::AudioProcessor
{
public:
    //==============================================================================
    SkiftAudioProcessor();
    ~SkiftAudioProcessor() override;

    //==============================================================================
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

   #ifndef JucePlugin_PreferredChannelConfigurations
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
   #endif

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    //==============================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override;

    //==============================================================================
    const juce::String getName() const override;

    bool acceptsMidi() const override;
    bool producesMidi() const override;
    bool isMidiEffect() const override;
    double getTailLengthSeconds() const override;

    //==============================================================================
    int getNumPrograms() override;
    int getCurrentProgram() override;
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int index, const juce::String& newName) override;

    //==============================================================================
    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    PresetManager& getPresetManager() noexcept { return presetManager; }

    // MULTI-CORE VOICES: starts or stops the voice threads of every open SKIFT to follow
    // VoiceRenderPool::wanted(). Message thread.
    static void applyMultiCoreSettingEverywhere();
    void audioWorkgroupContextChanged(const juce::AudioWorkgroup& workgroup) override;
    bool isRenderingOnSeveralCores() const noexcept { return voiceRenderPool.isRunning(); }
    const VoiceRenderPool& getVoiceRenderPool() const noexcept { return voiceRenderPool; }
    // FX-Sequencer row / tab / loop locks (bit layout: GlitchStepEngine::isParamLocked). Editor session state,
    // not parameters: saved with the plugin state, never changed by loading a preset.
    uint32_t getFxSeqLocks() const noexcept { return fxSeqLocks.load(std::memory_order_relaxed); }
    void setFxSeqLocks(uint32_t mask) noexcept { fxSeqLocks.store(mask, std::memory_order_relaxed); }
    bool isFxSeqParamLocked(const juce::String& paramId) const { return GlitchStepEngine::isParamLocked(paramId, getFxSeqLocks()); }
    uint32_t getFxSeqSoloMask() const noexcept { return fxSeqSoloMask.load(std::memory_order_relaxed); }
    void setFxSeqSoloMask(uint32_t mask) noexcept { fxSeqSoloMask.store(mask, std::memory_order_relaxed); }
    std::array<int, GlitchStepEngine::numUserRows> getFxSeqUserRowOrder() const noexcept
    {
        const uint32_t packed = fxSeqUserRowOrderPacked.load(std::memory_order_relaxed);
        std::array<int, GlitchStepEngine::numUserRows> out {};
        for (int i = 0; i < GlitchStepEngine::numUserRows; ++i)
            out[(size_t) i] = juce::jlimit(0, GlitchStepEngine::numUserRows - 1, (int) ((packed >> (i * 4)) & 0xFu));
        return out;
    }
    void setFxSeqUserRowOrder(const std::array<int, GlitchStepEngine::numUserRows>& order) noexcept
    {
        uint32_t packed = 0u;
        for (int i = 0; i < GlitchStepEngine::numUserRows; ++i)
            packed |= ((uint32_t) juce::jlimit(0, GlitchStepEngine::numUserRows - 1, order[(size_t) i]) & 0xFu) << (i * 4);
        fxSeqUserRowOrderPacked.store(packed, std::memory_order_relaxed);
    }
    const PresetManager& getPresetManager() const noexcept { return presetManager; }
    void setWaveformCaptureEnabled(bool shouldCapture) noexcept;
    bool popWaveformFrame(WaveformFrame& destination) noexcept;
    float getVisualFilterCutoffHz(int filterIndex) const noexcept
    {
        return filterIndex == 1 ? visualFilterCutoff2Hz.load() : visualFilterCutoff1Hz.load();
    }
    float getVisualModulationSourceValue(int source) const noexcept
    {
        return juce::isPositiveAndBelow(source, (int) visualModulationSources.size())
            ? visualModulationSources[(size_t) source].load() : 0.0f;
    }
    float getVisualLfoPhase(int lfoIndex) const noexcept
    {
        return lfoIndex == 1 ? visualLfo2Phase.load() : visualLfo1Phase.load();
    }
    int getVisualStepLfoIndex() const noexcept { return visualStepLfoIndex.load(); }
    const GlitchStepEngine& getGlitchStepEngine() const noexcept { return glitchStep; }
    int getVisualArpOctave() const noexcept { return visualArpOctave.load(std::memory_order_relaxed); }
    int getVisualArpStep() const noexcept { return visualArpStep.load(std::memory_order_relaxed); }
    static juce::StringArray getSeqDivisionNames();
    static double getSeqDivisionQuarters(int seqChoice, int arpChoice) noexcept;
    // The host's time signature as last seen (4/4 until a host reports one), for the "Host" meter in the UI
    int getHostMeterNumerator() const noexcept { return visualHostMeterNumerator.load(std::memory_order_relaxed); }
    int getHostMeterDenominator() const noexcept { return visualHostMeterDenominator.load(std::memory_order_relaxed); }
    int getVisualArpNote() const noexcept { return visualArpNote.load(std::memory_order_relaxed); }

    // The pattern sequencer's clip. setSeqClip hands a new clip to the audio thread (from the message thread or
    // wherever a state is set); getSeqClip copies the one in use. syncSeqClipFromStepParameters rebuilds it from
    // the 16 step parameters, for the step grid that still writes them.
    void setSeqClip(SeqClip::Clip clip);
    void editSeqClip(SeqClip::Clip clip);   // by hand: also marks the preset as changed and tells the host
    SeqClip::Clip getSeqClip() const;
    uint64_t getSeqClipRevision() const;
    void syncSeqClipFromStepParameters();

    // Autonomous Play/Stop trigger for ARP and SEQ (runs without holding a MIDI key)
    void setArpSeqAutoPlay(bool shouldPlay) noexcept { arpSeqAutoPlay.store(shouldPlay, std::memory_order_relaxed); }

    // On-screen keyboard Pitch Bend (-1..+1) and Mod Wheel (0..1) MIDI bridges
    void setUiPitchWheel(float bipolar) noexcept
    {
        const float clamped = juce::jlimit(-1.0f, 1.0f, bipolar);
        visualPitchWheel.store(clamped, std::memory_order_relaxed);
        pendingUiPitchWheel.store(juce::jlimit(0, 16383, juce::roundToInt((clamped + 1.0f) * 8191.5f)),
                                  std::memory_order_release);
    }
    void setUiModWheel(float unipolar) noexcept
    {
        const float clamped = juce::jlimit(0.0f, 1.0f, unipolar);
        visualModWheel.store(clamped, std::memory_order_relaxed);
        pendingUiModWheel.store(juce::jlimit(0, 127, juce::roundToInt(clamped * 127.0f)),
                                std::memory_order_release);
    }
    float getVisualPitchWheel() const noexcept { return visualPitchWheel.load(std::memory_order_relaxed); }
    float getVisualModWheel() const noexcept { return visualModWheel.load(std::memory_order_relaxed); }
    int getArpHistoryNote(int index) const noexcept
    {
        return juce::isPositiveAndBelow(index, 16)
            ? visualArpHistory[(size_t) index].load(std::memory_order_relaxed)
            : -1;
    }
    int getArpHistoryWritePos() const noexcept { return visualArpHistoryWrite.load(std::memory_order_relaxed); }
    // Level leaving a rack effect (rack id = type + bank * FxChain::numEffects)
    float getFxEffectLevel(int rackId) const noexcept
    {
        return FxChain::isRackEffect(rackId)
            ? fxChains[(size_t) FxChain::bankOfRackId(rackId)].getEffectLevel(FxChain::typeOfRackId(rackId)) : 0.0f;
    }

    // Level taps for the signal-flow view: the peak of each stage in the last block (held for about 80 ms),
    // voice stages summed over the voices. They are measured only while a view has asked for them.
    enum SignalTap
    {
        tapOsc1 = 0, tapOsc2, tapOsc3,      // oscillator outputs, after their LEVEL
        tapDrive,                           // after the per-voice drive (Drive > Filter routing)
        tapFilter1In, tapFilter1Out, tapFilter2In, tapFilter2Out,
        tapAmpIn, tapAmpOut,                // summed voices before / after the amp envelope
        tapSeqIn, tapSeqOut,                // the FX-Sequencer (only updated while it is on)
        numSignalTaps
    };
    void setSignalTapsWanted(bool wanted) noexcept { signalTapsWanted.store(wanted, std::memory_order_relaxed); }
    float getSignalTap(int tap) const noexcept
    {
        return juce::isPositiveAndBelow(tap, (int) numSignalTaps) ? signalTaps[(size_t) tap].load(std::memory_order_relaxed) : 0.0f;
    }

    // Pattern sequencer + macro automation, for the editor
    static constexpr int seqSteps = 16;
    int getVisualSeqStep() const noexcept { return visualSeqStep.load(std::memory_order_relaxed); }
    // Where in its clip SEQ is, in steps (the step playing plus how far it has come); -1 while it does not play
    double getVisualSeqPosition() const noexcept { return visualSeqPosition.load(std::memory_order_relaxed); }
    float getAutomationPhase() const noexcept { return visualAutomationPhase.load(std::memory_order_relaxed); }
    float getMacroAutomationValue(int macro) const noexcept
    {
        return juce::isPositiveAndBelow(macro, MacroAutomation::numMacros)
            ? visualMacroAutomation[(size_t) macro].load(std::memory_order_relaxed) : -1.0f;
    }
    MacroAutomation::Keyframes readKeyframes() const noexcept;

    // Whole-synth undo / redo (message thread)
    ParameterHistory parameterHistory { *this };
    float getOutputMeterLevel(int channel) const noexcept
    {
        return channel == 1 ? outputMeterR.load() : outputMeterL.load();
    }
    int getActiveVoiceCount() const noexcept { return activeVoiceCountAtomic.load(); }
    // The note started last and a counter that steps on every note start (for the oscillator displays)
    int getLastStartedNote() const noexcept { return visualLastNote.load(std::memory_order_relaxed); }
    uint32_t getNoteStartSerial() const noexcept { return visualNoteStartSerial.load(std::memory_order_relaxed); }

    static juce::StringArray getChordTypeNames();

    juce::AudioProcessorValueTreeState apvts;
    SampleBank::CustomSamples customSamples;   // this instance's custom files (SampleBank.h)
    ParameterLookupCache parameterCache { apvts };   // id -> value without the string search; see the class
    juce::MidiKeyboardState keyboardState;


private:
    struct ArpNoteState
    {
        uint16_t pressCount { 0 };
        bool sustained { false };
        float velocity { 0.0f };
        uint64_t order { 0 };

        bool isHeld() const noexcept { return pressCount > 0 || sustained; }
    };

    struct ArpStep
    {
        int outputNote { -1 };
        int channel { 1 };
        float velocity { 0.0f };
        uint64_t order { 0 };
        int octaveIndex { 0 };
    };

    static constexpr int arpNoteSlots = 16 * 128;
    static constexpr int maxArpSequenceSize = arpNoteSlots * 4;

    PresetManager presetManager;
    uint64_t lastPresetStateCounter { 0 };
    // Declared before the synth, which renders with it, so it is destroyed after it
    VoiceRenderPool voiceRenderPool;
    juce::CriticalSection multiCoreLock;   // the prepared state below, and starting or stopping the pool
    bool multiCorePrepared { false };
    double multiCoreSampleRate { 0.0 };
    int multiCoreBlockSize { 0 };
    void applyMultiCoreSetting();
    static juce::CriticalSection& liveProcessorsLock();
    static juce::Array<SkiftAudioProcessor*>& liveProcessors();   // every SkiftAudioProcessor alive
    VoiceManagedSynthesiser synth;
    GlitchStepEngine glitchStep;
    juce::AudioBuffer<float> sequencerLayer;   // the FX-Sequencer's own copy in the parallel routing
    std::array<FxChain, FxChain::numBanks> fxChains;
    // Bank B reads the FX2_ twins of the FX_ parameters; FX-SEQ User FX rows read their own dedicated FXS_ bank
    std::vector<std::pair<juce::String, std::atomic<float>*>> fxBankBParameters;     // sorted by id without "FX2_"
    std::vector<std::pair<juce::String, std::atomic<float>*>> fxSeqBankParameters;   // sorted by id without "FXS_"
    void cacheFxBankBParameters();
    float fxBankBValue(const char* bankAId, float fallback) const noexcept;
    float fxSeqBankValue(const char* bankAId, float fallback) const noexcept;
    mutable std::array<std::pair<const char*, std::atomic<float>*>, 512> fxBankBCache {};     // audio thread only
    mutable std::array<std::pair<const char*, std::atomic<float>*>, 512> fxSeqBankCache {};   // audio thread only
    juce::SmoothedValue<float> masterGain;
    juce::SmoothedValue<float> masterPan;
    // Averaged over the sounding voices at the end of a block, applied to parameter reads in the next one
    std::array<float, ModulationMatrix::parameterDestinationCount> parameterModulation {};
    WaveformCapture waveformCapture;
    std::atomic<float> visualFilterCutoff1Hz { std::numeric_limits<float>::quiet_NaN() };
    std::atomic<float> visualFilterCutoff2Hz { std::numeric_limits<float>::quiet_NaN() };
    std::atomic<float> visualLfo1Phase { 0.0f };
    std::atomic<float> visualLfo2Phase { 0.0f };
    std::atomic<int> visualStepLfoIndex { 0 };
    // Continuous audio-thread clock for FREE-mode LFO 1 / LFO 2 / Step LFO (runs even when no voices sound)
    SynthVoice::GlobalFreeLfoState globalFreeLfo {};
    juce::Random freeLfoRng { 0x4C464F31 };
    float bassMonoIc1 { 0.0f }, bassMonoIc2 { 0.0f };
    std::array<float, 2> dcBlockX1 {}, dcBlockY1 {};   // DC blocker at the master, ahead of the limiter   // BASS MONO: high-pass state of the side signal
    std::atomic<bool> signalTapsWanted { false };
    std::array<std::atomic<float>, (size_t) numSignalTaps> signalTaps {};
    bool voiceTapsOn { false };   // audio thread only: the voices are currently measuring
    void publishSignalTap(int tap, float peak, int numSamples) noexcept;
    std::atomic<float> outputMeterL { 0.0f };
    std::atomic<float> outputMeterR { 0.0f };
    std::atomic<int> activeVoiceCountAtomic { 0 };
    std::atomic<int> visualLastNote { -1 };
    std::atomic<uint32_t> visualNoteStartSerial { 0 };
    std::atomic<int> visualArpOctave { -1 };
    std::atomic<int> visualArpStep { 0 };
    std::atomic<int> visualHostMeterNumerator { 4 };
    std::atomic<int> visualHostMeterDenominator { 4 };
    std::atomic<int> visualArpNote { -1 };
    std::atomic<int> visualArpHistoryWrite { 0 };
    std::array<std::atomic<int>, 16> visualArpHistory {};
    std::array<std::atomic<float>, (size_t) ModulationMatrix::Source::count>
        visualModulationSources {};
    std::atomic<int> pendingUiPitchWheel { -1 };
    std::atomic<int> pendingUiModWheel { -1 };
    std::atomic<float> visualPitchWheel { 0.0f };
    std::atomic<float> visualModWheel { 0.0f };

    juce::AudioProcessorValueTreeState::ParameterLayout createParams();
    // processBlock's stages
    struct HostTransport { double ppq = 0.0; bool playing = false; };
    HostTransport readHostTransport();
    void prepareMidiInput(juce::MidiBuffer& midiMessages, int numSamples);
    // Parameter values for one block: a matrix route onto an FX or FX-SEQ knob replaces the stored value
    struct BlockParameters
    {
        struct Override { const char* id; float value; };
        std::array<Override, ModulationMatrix::routeCount> overrides {};
        int overrideCount = 0;
        const ParameterLookupCache* cache = nullptr;
        float value(const char* id, float fallback) const;
    };
    BlockParameters readBlockParameters();
    GlitchStepEngine::Params readFxSeqParams(const BlockParameters& blockParameters);
    void startFxSeqBlock(const GlitchStepEngine::Params& glitchParams, const juce::MidiBuffer& midiMessages,
                         int numSamples, double hostPpq, bool hostPlaying);
    void advanceFreeLfoClocks(const BlockParameters& blockParameters, int numSamples, double hostPpq, bool hostPlaying);
    // What the active voices report after rendering (sumActiveVoices)
    struct VoiceSums
    {
        float cutoff1Sum = 0.0f;
        float cutoff2Sum = 0.0f;
        std::array<float, (size_t) ModulationMatrix::Source::count> modulationSourceSums {};
        SynthVoice::GlobalModValues globalModSum {};
        std::array<float, ModulationMatrix::parameterDestinationCount> parameterModSum {};
        float latestLfo1Phase = 0.0f;
        float latestLfo2Phase = 0.0f;
        int latestStepIndex = 0;
        int activeVoiceCount = 0;
    };
    VoiceSums sumActiveVoices();
    SynthVoice::GlobalModValues publishVoiceState(const VoiceSums& sums, const BlockParameters& blockParameters);
    bool processFxRack(juce::AudioBuffer<float>& buffer, const BlockParameters& blockParameters,
                       const GlitchStepEngine::Params& glitchParams,
                       const SynthVoice::GlobalModValues& avgGlobalMod, bool tapsWanted);
    void publishOutput(const juce::AudioBuffer<float>& buffer);
    void processMasterOutput(juce::AudioBuffer<float>& buffer, float panModOffset);
    void processArpeggiator(juce::MidiBuffer& midiMessages, int numSamples);
    void processChordGenerator(juce::MidiBuffer& midiMessages);
    void resetChordGenerator() noexcept;
    void resetArpeggiator();

    struct ActiveChordEntry
    {
        int channel { 1 };
        int rootNote { -1 };
        std::array<int, 5> notes { -1, -1, -1, -1, -1 };
        int count { 0 };
    };
    std::array<ActiveChordEntry, 32> activeChordEntries {};
    std::array<uint8_t, 16 * 128> chordNoteRefCounts {};
    juce::MidiBuffer chordOutputBuffer;
    void clearArpNoteState() noexcept;
    void resetArpPlaybackState() noexcept;
    static int arpNoteSlot(int channel, int note) noexcept;
    bool hasPhysicalArpKeysDown() const noexcept;
    bool hasEffectiveArpNotes(bool latchEnabled) const noexcept;
    void copyPhysicalNotesToLatch();
    void rebuildArpSequence(bool latchEnabled, int octaves, int pattern, int progression);
    void stopActiveArpNote(juce::MidiBuffer& output, int samplePosition);
    void emitArpStep(juce::MidiBuffer& output,
                     int samplePosition,
                     int pattern,
                     int restartSteps,
                     double exactStepSamples,
                     float gate);
    bool updateArpNoteState(const juce::MidiMessage& message,
                            bool latchEnabled,
                            bool& startedNewLatchedChord);

    // --- Pattern sequencer (ARP / TUNE tab) -------------------------------------------------
    // Plays a drawn 16-step pattern (note offset + length per step) from the lowest held key,
    // optionally taking accent / ratchet / hold / bend from the FX-Sequencer lanes.
    struct SeqContext
    {
        int steps { seqSteps };
        double loopFrom { 0.0 };   // where SEQ loops from in the clip (may lie between steps)
        int loopSteps { seqSteps };  // steps the clock counts through in one pass of the loop
        bool linkFxLanes { false };
        float bendRange { 2.0f };
        float accent { 0.5f };   // how far an accented step stands out
        int timeSet { 0 };       // repeat counts of the linked TIME lane
    };
    // ARP on top of SEQ (both on): the arpeggio is a second voice beside the pattern's, on its own clock
    void emitArpLayerStep(juce::MidiBuffer& output, int samplePosition, uint64_t counter, int pattern,
                          int restartSteps, double exactStepSamples, float gate);
    void stopArpLayerNote(juce::MidiBuffer& output, int samplePosition);
    int arpSequenceIndex(uint64_t counter, int pattern, int restartSteps);
    const ArpStep& lowestArpStep() const noexcept;
    void emitSeqStep(juce::MidiBuffer& output, int samplePosition, double exactStepSamples,
                     float gate, const SeqContext& context, bool followArp = false);
    // Follow SEQ (ARP and SEQ both on): one arpeggio note on the current SEQ step's note
    void emitFollowStep(juce::MidiBuffer& output, int samplePosition, int pattern, int restartSteps,
                        double layerStepSamples, float gate);
    // Clips with chords, notes between steps or a written-out piece: each step queues the notes that start in
    // it (at their place inside the step) and they sound on voices of their own. With Follow SEQ they do not
    // sound; the ARP arpeggiates the notes they would sound instead.
    void queueClipStep(int samplePosition, double position, double stepSamples);
    void serviceClipNotes(juce::MidiBuffer& output, int samplePosition);
    void startClipNote(juce::MidiBuffer& output, int samplePosition, const SeqClip::Note& clipNote, double stepSamples);
    void stopClipVoices(juce::MidiBuffer& output, int samplePosition);
    void stepClipArp(juce::MidiBuffer& output, int samplePosition, int pattern, int octaves, int restartSteps,
                     double stepSamples, float gate, float swing);
    void cacheSequencerParameters();
    void updateMacroAutomation(int numSamples, double hostPpq, bool hostPlaying);

    // The SEQ clip as the audio thread plays it: the clip, its revision, and for each whole step the note that
    // starts there alone (-1: none, or more than one). Owned by the message side; the audio thread only reads.
    struct PlayableClip
    {
        SeqClip::Clip clip;
        uint64_t revision { 0 };
        bool polyphonic { false };          // chords, notes between steps, rings or a piece: the clip path plays it
        std::vector<int> noteAtStep;
        int noteStartingAt(int step) const noexcept
        {
            return juce::isPositiveAndBelow(step, (int) noteAtStep.size()) ? noteAtStep[(size_t) step] : -1;
        }
    };
    mutable juce::CriticalSection seqClipLock;
    std::vector<std::unique_ptr<PlayableClip>> seqClipOwners;   // the newest clip last, and the one the audio thread uses
    uint64_t seqClipRevisionCounter { 0 };
    std::atomic<const PlayableClip*> seqClipForAudio { nullptr };
    std::atomic<const PlayableClip*> seqClipInUse { nullptr };   // audio thread's hazard pointer: never freed
    const PlayableClip* playingClip { nullptr };                // audio thread: this block's clip
    // FX-Sequencer step lanes [lane][step], cached so the audio thread never builds their ids
    std::array<std::array<std::atomic<float>*, GlitchStepEngine::numSteps>, GlitchStepEngine::numAllLanes> glitchStepParams {};
    std::array<std::atomic<float>*, GlitchStepEngine::numUserRows> glitchUserTypeParams {};   // GLITCH_FXROWn_TYPE
    std::atomic<uint32_t> fxSeqLocks { 0 };
    std::atomic<uint32_t> fxSeqSoloMask { 0 };
    std::atomic<uint32_t> fxSeqUserRowOrderPacked { 0x00543210u };
    bool seqSlidePending { false };   // the step before this one slides into it
    std::array<std::atomic<float>*, seqSteps> fxAccentParams {};
    std::array<std::atomic<float>*, seqSteps> fxTimeParams {};
    std::array<std::atomic<float>*, seqSteps> fxHoldParams {};
    std::array<std::atomic<float>*, seqSteps> fxBendParams {};
    std::array<std::atomic<float>*, GlitchStepEngine::numSteps> tranceGateStepParams {};
    std::array<std::atomic<float>*, GlitchStepEngine::numSteps> tranceGateStepRParams {};
    struct KeyframeParams { std::atomic<float>* on {}; std::atomic<float>* position {}; std::atomic<float>* macro {};
                            std::atomic<float>* value {}; std::atomic<float>* mode {}; };
    std::array<KeyframeParams, MacroAutomation::numKeyframes> keyframeParams {};

    int ratchetRemaining { 0 };
    double ratchetIntervalSamples { 0.0 };
    double nextRatchetSample { 0.0 };
    int64_t ratchetGateSamples { 1 };
    int ratchetNote { -1 };
    int ratchetChannel { 1 };
    float ratchetVelocity { 0.8f };

    std::vector<float> arpBendBuffer;       // per-sample pitch offset (semitones) from the BEND lane
    std::vector<float> combinedPitchBuffer; // FX-Sequencer pitch + arp bend, handed to the voices
    bool arpBendActive { false };
    float arpBendAmount { 0.0f };
    double arpBendPosition { 0.0 };
    double arpBendLength { 0.0 };

    bool seqCycleRestarted { false };
    double automationPhase { 0.0 };
    std::array<float, MacroAutomation::numMacros> macroAutomation { -1.0f, -1.0f, -1.0f, -1.0f };
    std::atomic<int> visualSeqStep { -1 };
    std::atomic<double> visualSeqStepStart { 0.0 };   // where in the clip the playing step starts
    std::atomic<float> visualSeqStepProgress { 0.0f };   // 0..1 through the playing SEQ step
    std::atomic<double> visualSeqPosition { -1.0 };
    // The polyphonic clip path: voices, notes due later in the playing step, and this block's settings for them
    struct ClipVoice { int note { -1 }; int channel { 1 }; int64_t offSample { 0 }; float velocity { 0.6f }; uint64_t order { 0 }; bool slide { false }; };
    struct PendingClipNote { int64_t sample { 0 }; int noteIndex { 0 }; double stepSamples { 0.0 }; };
    std::array<ClipVoice, 32> clipVoices {};
    std::array<PendingClipNote, 256> pendingClipNotes {};
    int pendingClipCount { 0 };
    uint64_t clipNoteOrder { 0 };
    bool clipVoicesAudible { true };      // false while the ARP plays the clip's notes instead (Follow SEQ)
    float clipGate { 0.55f }, clipAccent { 0.5f };
    int clipArpNote { -1 }, clipArpChannel { 1 };
    int64_t clipArpNoteOff { -1 };
    double clipArpNextSample { 0.0 };
    uint64_t clipArpCounter { 0 };
    juce::Random clipArpRandom;
    int64_t seqStepStartSample { 0 };
    double seqStepLengthSamples { 0.0 };
    std::atomic<float> visualAutomationPhase { 0.0f };
    std::array<std::atomic<float>, MacroAutomation::numMacros> visualMacroAutomation {};

    std::array<ArpNoteState, arpNoteSlots> physicalArpNotes {};
    std::array<ArpNoteState, arpNoteSlots> latchedArpNotes {};
    std::array<bool, 16> arpSustainDown {};
    std::array<ArpStep, maxArpSequenceSize> arpSequence {};
    juce::MidiBuffer arpOutputBuffer;
    int arpSequenceSize { 0 };
    uint64_t arpPatternCounter { 0 };
    uint64_t arpNoteOrderCounter { 0 };
    int activeArpNote { -1 };
    std::atomic<bool> arpSeqAutoPlay { false };
    std::atomic<int> arpSeqAutoPlayNote { 48 };
    bool previousArpAutoPlay { false };
    int activeArpChannel { 1 };
    int64_t arpStreamSample { 0 };
    int64_t activeArpNoteOffSample { -1 };
    int arpLayerNote { -1 };            // the arp's own note while it plays on top of the sequencer
    // Follow SEQ: the step that is playing hands its pitch, velocity and length to the arpeggio
    bool followActive { false };
    int followTranspose { 0 };          // the step's pitch relative to the lowest held key
    float followVelocity { 0.8f };
    int64_t followUntilSample { 0 };    // the step's note ends here: no arpeggio note starts after it
    double followNextSample { 0.0 };
    uint64_t followCounter { 0 };
    int arpLayerChannel { 1 };
    int64_t arpLayerNoteOffSample { -1 };
    uint64_t arpLayerCounter { 0 };          // the arp's own step count while it plays on top of the sequencer
    double nextFreeArpLayerStepSample { 0.0 };
    bool wasArpLayered { false };
    double nextFreeArpStepSample { 0.0 };
    double freeStepScheduledSamples { 0.0 }; // the free clock's step length when its next step was set (0 = host grid)
    double freeStepScheduledPpq { 0.0 };
    double lastFreeArpStepSample { 0.0 };   // when the free main clock last stepped: a layer switched on joins its grid
    double expectedArpPpq { 0.0 };
    double lastKnownArpBpm { 120.0 };
    // Host time signature and the position of its last bar line (for the "Host" bar meter)
    int hostMeterNumerator { 4 };
    int hostMeterDenominator { 4 };
    double hostLastBarStartPpq { 0.0 };
    double arpBarPosQuarters { 0.0 };   // ARP / SEQ without the host clock: quarters since the last bar line
    bool wasArpEnabled { false };
    bool previousArpLatch { false };
    bool previousArpSync { false };
    bool expectedArpPpqValid { false };
    bool previousArpTransportPlaying { false };
    juce::Random arpRandom;

    //==============================================================================
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SkiftAudioProcessor)
};
