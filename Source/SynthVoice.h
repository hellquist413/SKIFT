/*
  ==============================================================================

    SynthVoice.h
    Polyphonic synth voice: 3x Multi-Mode Oscillators (Analog/WT/FM/Noise),
    Dual Multimode Filters, 3x ADSR Envelopes, Complete LFO 1/2 + Step LFO,
    and 8-Route Modulation Matrix.

  ==============================================================================
*/

#pragma once
#include <JuceHeader.h>
#include <array>
#include <cmath>
#include "SynthSound.h"
#include "Data/ParameterLookupCache.h"
#include "Data/AdsrData.h"
#include "Data/FxChain.h"
#include "Data/LfoData.h"
#include "Data/Microtuning.h"
#include "Data/ModulationMatrix.h"
#include "Data/MultiFilter.h"
#include "Data/OscData.h"

class SynthVoice : public juce::SynthesiserVoice
{
public:
    enum class StartBehaviour
    {
        fresh,
        monoRetrigger,
        legatoHandover
    };

    struct GlobalModValues
    {
        float fxDistMix { 0.0f };
        float fxChorusMix { 0.0f };
        float fxDelayMix { 0.0f };
        float fxReverbMix { 0.0f };
        float masterPan { 0.0f };
    };

    SynthVoice(juce::AudioProcessorValueTreeState& apvts);
    ~SynthVoice() override = default;

    bool canPlaySound(juce::SynthesiserSound* sound) override;
    void startNote(int midiNoteNumber, float velocity, juce::SynthesiserSound* sound, int currentPitchWheelPosition) override;
    void stopNote(float velocity, bool allowTailOff) override;
    void controllerMoved(int controllerNumber, int newControllerValue) override;
    void pitchWheelMoved(int newPitchWheelValue) override;
    void aftertouchChanged(int newAftertouchValue) override       { aftertouchValue = (float) juce::jlimit(0, 127, newAftertouchValue) / 127.0f; }
    void channelPressureChanged(int newChannelPressureValue) override { aftertouchValue = (float) juce::jlimit(0, 127, newChannelPressureValue) / 127.0f; }

    // prepare/render
    void prepareToPlay(double sampleRate, int samplesPerBlock, int outputChannels);
    void renderNextBlock(juce::AudioBuffer<float>& outputBuffer, int startSample, int numSamples) override;

    // Multi-core rendering (VoiceManagedSynthesiser::renderVoices) splits renderNextBlock in two: renderForMix
    // computes the voice on any thread without touching the output, and mixRendered then adds it on the audio
    // thread, voice by voice in the usual order, so the sum is the same, bit for bit, as rendering in turn.
    // renderForMix takes one chunk only: canRenderForMix says whether the voice can take this many samples.
    bool canRenderForMix(int numSamples) const noexcept { return isPrepared && numSamples <= preparedBlockSize; }
    void renderForMix(int numChannels, int startSample, int numSamples);
    void mixRendered(juce::AudioBuffer<float>& outputBuffer, int startSample) const;

    // parameter updates
    // Envelope slots: amp, filter 1, mod 1, mod 2, mod 3, filter 2
    enum EnvelopeSlot { ampEnv = 0, filterEnv, modEnv1, modEnv2, modEnv3, filterEnv2, numEnvelopes };
    void applyEnvelopeSettings(const std::array<AdsrData::Settings, numEnvelopes>& settings) noexcept
    {
        baseEnvelopeSettings = settings;
        applyModulatedEnvelopeSettings();
    }

    // Matrix routes that move a parameter's own value (ModulationMatrix::parameterDestinations), as of the last block
    const std::array<float, ModulationMatrix::parameterDestinationCount>& getParameterModulation() const noexcept { return parameterMod; }

    // accessors for processor/editor
    OscData& getOscillator1() { return osc1; }
    OscData& getOscillator2() { return osc2; }
    OscData& getOscillator3() { return osc3; }

    // Level taps for the signal-flow view: peak of each stage over the last processor block (accumulated over
    // the chunks of that block). Measured only while enabled; the processor clears them before each block.
    struct StageTaps
    {
        std::array<float, 3> osc {};
        float drive { 0.0f }, filter1In { 0.0f }, filter1Out { 0.0f }, filter2In { 0.0f }, filter2Out { 0.0f },
              ampIn { 0.0f }, ampOut { 0.0f };
    };
    void setStageTaps(bool enabled) noexcept { stageTapsEnabled = enabled; stageTaps = {}; }
    const StageTaps& getStageTaps() const noexcept { return stageTaps; }

    float getVisualFilterCutoffHz(int filterIndex) const noexcept
    {
        return filterIndex == 1 ? visualFilterCutoff2Hz : visualFilterCutoff1Hz;
    }
    float getVisualModulationSourceValue(int source) const noexcept
    {
        return juce::isPositiveAndBelow(source, (int) visualModulationSources.size())
            ? visualModulationSources[(size_t) source] : 0.0f;
    }
    float getVisualLfoPhase(int lfoIndex) const noexcept
    {
        return lfoIndex == 1 ? (float) lfo2.getVisualPhase() : (float) lfo1.getVisualPhase();
    }
    int getVisualStepLfoIndex() const noexcept { return stepLfoIndex; }
    int getCurrentMidiNote() const noexcept { return currentMidiNote; }
    // True once after each startNote: the processor publishes the note for the oscillator displays
    bool consumeNoteStarted() noexcept { const bool started = noteJustStarted; noteJustStarted = false; return started; }
    GlobalModValues getLastGlobalModValues() const noexcept { return lastGlobalMod; }

    void setOsc1Enabled(bool isEnabled) noexcept { osc1Enabled = isEnabled; }
    void setOsc2Enabled(bool isEnabled) noexcept { osc2Enabled = isEnabled; }
    void setOsc3Enabled(bool isEnabled) noexcept { osc3Enabled = isEnabled; }
    void setAllocationEnabled(bool shouldAllocate) noexcept { allocationEnabled = shouldAllocate; }
    void setNextStartBehaviour(StartBehaviour behaviour) noexcept { nextStartBehaviour = behaviour; }
    // The pitch the voice is at now (mid-glide included), before bend and modulation
    float getCurrentFrequencyHz() const noexcept { return lastFrequencyHz; }

    void setPendingGlideStartFrequency(float frequencyHz) noexcept
    {
        pendingGlideStartFrequencyHz = frequencyHz;
    }
    struct GlobalFreeLfoState
    {
        double lfo1Phase { 0.0 };
        float  lfo1Rand { 0.0f };
        float  lfo1NextRand { 0.0f };
        double lfo2Phase { 0.0 };
        float  lfo2Rand { 0.0f };
        float  lfo2NextRand { 0.0f };
        double stepPhase { 0.0 };
        int    stepIndex { 0 };
        bool   stepOffBeat { false };
    };

    void setGlobalFreeLfoState(const GlobalFreeLfoState& state) noexcept
    {
        globalFreeLfo = state;
    }

    void setHostTransport(double bpm, double ppqPosition, bool isPlaying) noexcept
    {
        if (std::isfinite(bpm) && bpm > 0.0)
            hostTempoBpm = bpm;
        hostPpqPosition = std::isfinite(ppqPosition) ? ppqPosition : 0.0;
        hostTransportPlaying = isPlaying;
    }
    void setGlitchPitchMod(const float* pitchOffsetSamples, int numAvailableSamples) noexcept
    {
        glitchPitchSamples = pitchOffsetSamples;
        glitchPitchNumSamples = numAvailableSamples;
    }

private:
    float getParameterValue(const char* parameterId, float fallback) const;
    void setPitchWheelPosition(int newPitchWheelValue) noexcept;
    float getPitchBendSemitones() const;
    void renderPreparedBlock(juce::AudioBuffer<float>& outputBuffer, int startSample, int numSamples);
    void computePreparedBlock(int numChannels, int startSample, int numSamples);
    void updateOscillatorFrequencies(float baseFrequencyHz, float pitchModSemitones);
    float getStepLfoValue(float rateHz,
                          LfoData::TriggerMode mode,
                          float smoothAmount,
                          int length,
                          float swing,
                          const std::array<float, stepLfoMaxSteps>& steps) noexcept;
    void syncModulationMatrixTargets(bool snapToValues) noexcept;

public:
    // Unison modes stack several voices on one note; each voice gets its place in the stack.
    void setUnisonPosition(int index, int count) noexcept
    {
        unisonCount = juce::jmax(1, count);
        unisonSpread = unisonCount > 1 ? (2.0f * (float) index / (float) (unisonCount - 1) - 1.0f) : 0.0f;
    }

    // Poly voice spread: pans and gently detunes polyphonic voices via U WIDE / U DET at unity gain.
    void setPolySpread(float spread) noexcept
    {
        unisonCount = 1;
        unisonSpread = juce::jlimit(-1.0f, 1.0f, spread);
    }

    // Macro values driven by the automation keyframes; a negative entry leaves that macro on its knob.
    void setMacroOverrides(const std::array<float, ModulationMatrix::macroCount>& overrides) noexcept
    {
        macroOverrides = overrides;
    }

private:
    std::array<float, ModulationMatrix::macroCount> macroOverrides { -1.0f, -1.0f, -1.0f, -1.0f };
    float unisonSpread { 0.0f };   // -1..1 across the unison stack
    int unisonCount { 1 };
    std::array<float, 6> preDriveDc {};   // DC blockers for the drive-before-filter routing
    std::array<FxChain::DistortionVoicing::State, 6> preDriveVoicing {};   // its per-type filters

    struct MatrixRouteParameterPointers
    {
        std::atomic<float>* source { nullptr };
        std::atomic<float>* destination { nullptr };
        std::atomic<float>* amount { nullptr };
        std::atomic<float>* polarity { nullptr };   // ModulationMatrix::RoutePolarity
    };

    // DSP / sources
    OscData osc1;
    OscData osc2;
    OscData osc3;
    juce::AudioProcessorValueTreeState& apvts;
    ParameterLookupCache parameterCache { apvts };   // getParameterValue() without the string search

    // Envelopes
    AdsrData ampEnvelope;
    AdsrData filterEnvelope;
    AdsrData modEnvelope;
    AdsrData modEnvelope2;
    AdsrData modEnvelope3;
    AdsrData filterEnvelope2;   // drives Filter 2 unless FILT2_ENV_LINK ties it to the first one

    // LFOs
    LfoData lfo1;
    LfoData lfo2;

    MultiFilter filter1;
    MultiFilter filter2;

    juce::dsp::ProcessSpec lastSpec;
    juce::dsp::Gain<float> gain;

    juce::AudioBuffer<float> synthBuffer;
    juce::AudioBuffer<float> filterInputBuffer;
    juce::AudioBuffer<float> filter2InputBuffer;
    juce::AudioBuffer<float> directInputBuffer;
    juce::AudioBuffer<float> tempOscBuffer;
    juce::AudioBuffer<float> modulationBuffer;
    static constexpr int modulationBufferChannelCount = 48;
    int preparedBlockSize { 0 };
    // What computePreparedBlock left in synthBuffer for mixRendered: its length and the gain of each channel
    int pendingMixSamples { 0 };
    std::array<float, 2> pendingMixGains {};
    bool isPrepared { false };

    bool osc1Enabled { true };
    bool osc2Enabled { false };
    bool osc3Enabled { false };
    bool allocationEnabled { true };

    double currentSampleRate { 44100.0 };
    juce::SmoothedValue<float> glideFrequencyHz;
    juce::SmoothedValue<float> glide2FrequencyHz;
    juce::SmoothedValue<float> velocityGain;
    juce::SmoothedValue<float> masterPitchSemitones;   // MASTER_PITCH before its matrix routes
    float lastFrequencyHz { 0.0f };
    float pendingGlideStartFrequencyHz { 0.0f };
    float noteVelocity { 1.0f };
    float modWheelValue { 0.0f };
    float aftertouchValue { 0.0f };
    float noteRandomValue { 0.0f };   // matrix source Random: drawn once per note
    juce::Random noteRandom;
    bool stageTapsEnabled { false };
    StageTaps stageTaps;
    float visualFilterCutoff1Hz { 380.0f };
    float visualFilterCutoff2Hz { 12000.0f };
    std::array<float, (size_t) ModulationMatrix::Source::count> visualModulationSources {};
    GlobalModValues lastGlobalMod {};

    // Parameter destinations: the envelope ones reshape this voice's envelopes, the others
    // override what getParameterValue() returns for the next block.
    struct ParameterOverride { const char* id; float value; };
    static constexpr int maxParameterOverrides = ModulationMatrix::routeCount;
    void applyModulatedEnvelopeSettings() noexcept;
    void updateParameterOverrides() noexcept;
    float modulatedParameterValue(int parameterDestination, float value) const noexcept;
    float noteStartSourceValue(int source) const noexcept;
    static bool sourceHasNoteStartValue(int source) noexcept;
    ModulationMatrix::SourceStates currentSourceStates() const noexcept;
    std::array<AdsrData::Settings, numEnvelopes> baseEnvelopeSettings {};
    std::array<float, ModulationMatrix::parameterDestinationCount> parameterMod {};
    std::array<juce::RangedAudioParameter*, ModulationMatrix::parameterDestinationCount> parameterDestinationParameters {};
    std::array<ParameterOverride, maxParameterOverrides> parameterOverrides {};
    int parameterOverrideCount { 0 };

    std::array<std::atomic<float>*, ModulationMatrix::macroCount> macroParameters {};
    std::array<MatrixRouteParameterPointers, ModulationMatrix::routeCount> matrixRouteParameters {};
    std::array<std::atomic<float>*, stepLfoMaxSteps> stepValueParameters {};
    std::array<std::array<std::atomic<float>*, LfoData::drawPoints>, 2> lfoDrawParameters {};
    std::array<std::atomic<float>*, 2> lfoDrawCurveParameters {};
    std::array<juce::SmoothedValue<float>, ModulationMatrix::macroCount> smoothedMacroValues {};
    std::array<juce::SmoothedValue<float>, ModulationMatrix::routeCount> smoothedRouteAmounts {};

    StartBehaviour nextStartBehaviour { StartBehaviour::fresh };
    int currentMidiNote { 36 };
    bool noteJustStarted { false };
    int currentPitchWheelValue { 8192 };
    int previousFilterTypeChoice { -1 };
    bool previousFilterWas24dB { false };
    int previousFilter2TypeChoice { -1 };
    bool previousFilter2Was24dB { false };
    double hostTempoBpm { 120.0 };
    double hostPpqPosition { 0.0 };
    bool hostTransportPlaying { false };
    GlobalFreeLfoState globalFreeLfo {};

    double stepLfoPhase { 0.0 };
    int stepLfoIndex { 0 };
    float stepLfoSmoothedValue { 0.0f };
    bool stepEnvFinished { false };
    bool stepLfoOffBeat { false };   // swing: the step now playing is the shortened second half of a pair

    const float* glitchPitchSamples { nullptr };
    int glitchPitchNumSamples { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SynthVoice)
};
