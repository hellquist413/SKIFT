/*
  ==============================================================================

    SynthVoice.cpp
    Polyphonic voice rendering with Wavetable/Analog/FM/Noise oscillators,
    dual series/parallel filters, complete LFO 1/2 + editable Step LFO,
    and 8-route sample-accurate modulation matrix.

  ==============================================================================
*/

#include "SynthVoice.h"
#include "Data/FxChain.h"
#include <cmath>
#include <cstring>

SynthVoice::SynthVoice(juce::AudioProcessorValueTreeState& apvts)
    : apvts(apvts)
{
    // The custom files of the plugin instance that owns this parameter tree (registered before its voices)
    const auto* customSamples = SampleBank::customSamplesFor(&apvts);
    osc1.setCustomSamples(customSamples);
    osc2.setCustomSamples(customSamples);
    osc3.setCustomSamples(customSamples);

    for (int index = 0; index < ModulationMatrix::macroCount; ++index)
        macroParameters[(size_t) index] = apvts.getRawParameterValue(
            ModulationMatrix::macroParameterIds[(size_t) index]);

    for (int index = 0; index < ModulationMatrix::routeCount; ++index)
    {
        auto& route = matrixRouteParameters[(size_t) index];
        route.source = apvts.getRawParameterValue(ModulationMatrix::sourceParameterIds[(size_t) index]);
        route.destination = apvts.getRawParameterValue(ModulationMatrix::destinationParameterIds[(size_t) index]);
        route.amount = apvts.getRawParameterValue(ModulationMatrix::amountParameterIds[(size_t) index]);
        route.polarity = apvts.getRawParameterValue(ModulationMatrix::polarityParameterIds[(size_t) index]);
    }

    for (int step = 0; step < stepLfoMaxSteps; ++step)
    {
        const auto id = "STEP_LFO_STEP_" + juce::String(step);
        stepValueParameters[(size_t) step] = apvts.getRawParameterValue(id);
    }

    for (size_t lfo = 0; lfo < 2; ++lfo)
    {
        const juce::String prefix(lfo == 0 ? "LFO" : "LFO2");
        for (int point = 0; point < LfoData::drawPoints; ++point)
            lfoDrawParameters[lfo][(size_t) point] = apvts.getRawParameterValue(prefix + "_DRAW_" + juce::String(point));
        lfoDrawCurveParameters[lfo] = apvts.getRawParameterValue(prefix + "_DRAW_CURVE");
    }

    for (int index = 0; index < ModulationMatrix::parameterDestinationCount; ++index)
        parameterDestinationParameters[(size_t) index]
            = apvts.getParameter(ModulationMatrix::parameterDestinations[(size_t) index].id);
}

bool SynthVoice::canPlaySound(juce::SynthesiserSound* sound)
{
    return allocationEnabled && dynamic_cast<SynthSound*>(sound) != nullptr;
}

float SynthVoice::getParameterValue(const char* parameterId, float fallback) const
{
    for (int index = 0; index < parameterOverrideCount; ++index)
        if (std::strcmp(parameterOverrides[(size_t) index].id, parameterId) == 0)
            return parameterOverrides[(size_t) index].value;

    return parameterCache.get(parameterId, fallback);
}

float SynthVoice::modulatedParameterValue(int parameterDestination, float value) const noexcept
{
    const float amount = parameterMod[(size_t) parameterDestination];
    const auto* parameter = parameterDestinationParameters[(size_t) parameterDestination];
    if (parameter == nullptr || std::abs(amount) < 1.0e-4f)
        return value;

    const auto& range = parameter->getNormalisableRange();
    const float position = range.convertTo0to1(juce::jlimit(range.start, range.end, value));
    return range.convertFrom0to1(ModulationMatrix::modulatedPosition(position, amount));
}

void SynthVoice::applyModulatedEnvelopeSettings() noexcept
{
    // Runs for every voice every block: without a route onto an envelope there is nothing to reshape
    bool anyEnvelopeMod = false;
    for (int index = 0; index < ModulationMatrix::envelopeParameterCount && ! anyEnvelopeMod; ++index)
        anyEnvelopeMod = std::abs(parameterMod[(size_t) index]) >= 1.0e-4f;

    auto settings = baseEnvelopeSettings;
    for (int envelope = 0; anyEnvelopeMod && envelope < numEnvelopes; ++envelope)
    {
        const int first = envelope * ModulationMatrix::envelopeSegmentCount;
        auto& e = settings[(size_t) envelope];
        e.attack  = modulatedParameterValue(first,     e.attack);
        e.hold    = modulatedParameterValue(first + 1, e.hold);
        e.decay   = modulatedParameterValue(first + 2, e.decay);
        e.sustain = modulatedParameterValue(first + 3, e.sustain);
        e.release = modulatedParameterValue(first + 4, e.release);
    }

    ampEnvelope.applySettings(settings[ampEnv]);
    filterEnvelope.applySettings(settings[filterEnv]);
    modEnvelope.applySettings(settings[modEnv1]);
    modEnvelope2.applySettings(settings[modEnv2]);
    modEnvelope3.applySettings(settings[modEnv3]);
    filterEnvelope2.applySettings(settings[filterEnv2]);
}

void SynthVoice::updateParameterOverrides() noexcept
{
    parameterOverrideCount = 0;   // first, so the reads below see the knob values
    std::array<ParameterOverride, maxParameterOverrides> next {};
    int count = 0;
    for (int index = ModulationMatrix::envelopeParameterCount;
         index < ModulationMatrix::parameterDestinationCount && count < maxParameterOverrides; ++index)
    {
        // Master pitch takes its routes per sample in the render loop, from the knob value
        if (std::abs(parameterMod[(size_t) index]) < 1.0e-4f || index == ModulationMatrix::masterPitchParameterIndex)
            continue;
        const char* id = ModulationMatrix::parameterDestinations[(size_t) index].id;
        next[(size_t) count++] = { id, modulatedParameterValue(index, getParameterValue(id, 0.0f)) };
    }
    parameterOverrides = next;
    parameterOverrideCount = count;
}

// Sources that already have a value when a note starts; LFOs and envelopes count as zero.
float SynthVoice::noteStartSourceValue(int source) const noexcept
{
    using S = ModulationMatrix::Source;
    if (source == (int) S::velocity)   return noteVelocity;
    if (source == (int) S::modWheel)   return modWheelValue * getParameterValue("MOD_WHEEL_DEPTH", 1.0f);
    if (source == (int) S::aftertouch) return aftertouchValue;
    if (source == (int) S::random)     return noteRandomValue;
    if (source == (int) S::keyTrack)   return juce::jlimit(-1.0f, 1.0f, ((float) currentMidiNote - 60.0f) / 60.0f);
    if (source == (int) S::pitchBend)  return juce::jlimit(-1.0f, 1.0f, ((float) currentPitchWheelValue - 8192.0f) / 8192.0f);
    if (source >= (int) S::macro1 && source <= (int) S::macro4)
        return smoothedMacroValues[(size_t) (source - (int) S::macro1)].getTargetValue();
    return 0.0f;
}

bool SynthVoice::sourceHasNoteStartValue(int source) noexcept
{
    using S = ModulationMatrix::Source;
    return source == (int) S::velocity || source == (int) S::modWheel || source == (int) S::aftertouch
        || source == (int) S::random || source == (int) S::keyTrack || source == (int) S::pitchBend
        || (source >= (int) S::macro1 && source <= (int) S::macro4);
}

ModulationMatrix::SourceStates SynthVoice::currentSourceStates() const noexcept
{
    ModulationMatrix::SourceStates states;
    states.lfo1On = getParameterValue("LFO_ENABLE", 0.0f) >= 0.5f;
    states.lfo2On = getParameterValue("LFO2_ENABLE", 0.0f) >= 0.5f;
    states.stepOn = getParameterValue("STEP_LFO_ENABLE", 0.0f) >= 0.5f;
    states.lfo1Unipolar = getParameterValue("LFO_UNIPOLAR", 0.0f) >= 0.5f;
    states.lfo2Unipolar = getParameterValue("LFO2_UNIPOLAR", 0.0f) >= 0.5f;
    return states;
}

void SynthVoice::syncModulationMatrixTargets(bool snapToValues) noexcept
{
    for (int index = 0; index < ModulationMatrix::macroCount; ++index)
    {
        const auto* parameter = macroParameters[(size_t) index];
        const float knobValue = parameter != nullptr ? parameter->load() : 0.0f;
        const float value = macroOverrides[(size_t) index] >= 0.0f ? macroOverrides[(size_t) index] : knobValue;

        if (snapToValues)
            smoothedMacroValues[(size_t) index].setCurrentAndTargetValue(value);
        else
            smoothedMacroValues[(size_t) index].setTargetValue(value);
    }

    for (int index = 0; index < ModulationMatrix::routeCount; ++index)
    {
        const auto* parameter = matrixRouteParameters[(size_t) index].amount;
        const float value = parameter != nullptr ? parameter->load() : 0.0f;

        if (snapToValues)
            smoothedRouteAmounts[(size_t) index].setCurrentAndTargetValue(value);
        else
            smoothedRouteAmounts[(size_t) index].setTargetValue(value);
    }
}

void SynthVoice::setPitchWheelPosition(int newPitchWheelValue) noexcept
{
    currentPitchWheelValue = juce::jlimit(0, 16383, newPitchWheelValue);
}

float SynthVoice::getPitchBendSemitones() const
{
    const float bendRange = getParameterValue("PITCH_BEND_RANGE", 2.0f);
    const float normalisedBend = ((float) currentPitchWheelValue - 8192.0f) / 8192.0f;

    return juce::jlimit(-1.0f, 1.0f, normalisedBend) * bendRange;
}

void SynthVoice::updateOscillatorFrequencies(float baseFrequencyHz, float pitchModSemitones)
{
    const float semitoneOffset = getPitchBendSemitones() + pitchModSemitones;
    const float modulatedFrequency = baseFrequencyHz * std::pow(2.0f, semitoneOffset / 12.0f);

    osc1.setFrequency(modulatedFrequency);
    osc2.setFrequency(modulatedFrequency);
    osc3.setFrequency(modulatedFrequency);
}

float SynthVoice::getStepLfoValue(float rateHz,
                                  LfoData::TriggerMode mode,
                                  float smoothAmount,
                                  int length,
                                  float swing,
                                  const std::array<float, stepLfoMaxSteps>& steps) noexcept
{
    length = juce::jlimit(1, stepLfoMaxSteps, length);
    if (stepLfoIndex >= length)
        stepLfoIndex = 0;

    if (! (mode == LfoData::TriggerMode::envelope && stepEnvFinished))
    {
        stepLfoPhase += juce::jlimit(0.0, 80.0, (double) rateHz) / currentSampleRate;

        // Swing: steps come in pairs, the first one longer and the second one shorter by the same amount
        for (;;)
        {
            const double stepLength = stepLfoOffBeat ? 1.0 - (double) swing : 1.0 + (double) swing;
            if (stepLfoPhase < stepLength)
                break;

            stepLfoPhase -= stepLength;
            if (mode == LfoData::TriggerMode::envelope && stepLfoIndex >= length - 1)
            {
                stepEnvFinished = true;
                stepLfoPhase = 0.0;
                break;
            }
            stepLfoIndex = (stepLfoIndex + 1) % length;
            stepLfoOffBeat = ! stepLfoOffBeat;
        }
    }

    const float target = steps[(size_t) juce::jlimit(0, length - 1, stepLfoIndex)];
    if (smoothAmount <= 0.001f)
    {
        stepLfoSmoothedValue = target;
        return target;
    }

    const float tau = juce::jmap(smoothAmount, 0.0f, 1.0f, 0.001f, 0.12f);
    const float coeff = 1.0f - std::exp(-1.0f / (float) (currentSampleRate * (double) tau));
    stepLfoSmoothedValue += (target - stepLfoSmoothedValue) * coeff;
    return stepLfoSmoothedValue;
}

void SynthVoice::startNote(int midiNoteNumber, float velocity, juce::SynthesiserSound* /*sound*/, int currentPitchWheelPosition)
{
    if (nextStartBehaviour == StartBehaviour::fresh)
    {
        syncModulationMatrixTargets(true);
        filter1.reset();
        filter2.reset();
    }

    setPitchWheelPosition(currentPitchWheelPosition);

    currentMidiNote = midiNoteNumber;
    noteJustStarted = true;
    noteVelocity = juce::jlimit(0.0f, 1.0f, velocity);
    aftertouchValue = 0.0f;
    noteRandomValue = noteRandom.nextFloat() * 2.0f - 1.0f;

    const bool microOn     = getParameterValue("TUNING_MICRO_ENABLE", 0.0f) >= 0.5f;
    const int  scaleIdx    = (int) getParameterValue("TUNING_SCALE", 0.0f);
    const int  transposeSt = juce::roundToInt(getParameterValue("TUNING_TRANSPOSE", 0.0f));
    const float fineCents  = getParameterValue("TUNING_FINE", 0.0f);
    const float glide2Amt  = juce::jlimit(-1.0f, 1.0f, getParameterValue("TUNING_GLIDE2", 0.0f));
    const int  glideMode   = (int) getParameterValue("TUNING_GLIDE_MODE", 0.0f); // 0=Time, 1=Rate

    const float targetFrequency = Microtuning::midiNoteToFrequencyHz(
        midiNoteNumber, scaleIdx, microOn, transposeSt, fineCents);
    float glideSeconds = getParameterValue("GLIDE_TIME", 0.0f) * 0.001f;
    const bool isTransition = nextStartBehaviour != StartBehaviour::fresh;
    const float glideStartFrequency = isTransition ? lastFrequencyHz
                                                   : pendingGlideStartFrequencyHz;
    const bool shouldGlide = glideStartFrequency > 0.0f && glideSeconds > 0.0f;
    const bool shouldRetriggerEnvelopes = nextStartBehaviour != StartBehaviour::legatoHandover
        || ! ampEnvelope.isActive();

    if (shouldGlide)
    {
        if (glideMode == 1 && glideStartFrequency > 1.0f && targetFrequency > 1.0f)
        {
            const float octaves = std::abs(std::log2(targetFrequency / glideStartFrequency));
            glideSeconds = juce::jlimit(0.001f, 4.0f, glideSeconds * juce::jmax(0.15f, octaves));
        }

        const float glide2Seconds = juce::jlimit(0.001f, 4.0f, glideSeconds * std::pow(4.0f, glide2Amt));

        glideFrequencyHz.setCurrentAndTargetValue(glideStartFrequency);
        glideFrequencyHz.reset(currentSampleRate, glideSeconds);
        glideFrequencyHz.setTargetValue(targetFrequency);

        glide2FrequencyHz.setCurrentAndTargetValue(glideStartFrequency);
        glide2FrequencyHz.reset(currentSampleRate, glide2Seconds);
        glide2FrequencyHz.setTargetValue(targetFrequency);
    }
    else
    {
        glideFrequencyHz.reset(currentSampleRate, glideSeconds);
        glideFrequencyHz.setCurrentAndTargetValue(targetFrequency);
        glide2FrequencyHz.reset(currentSampleRate, glideSeconds);
        glide2FrequencyHz.setCurrentAndTargetValue(targetFrequency);
    }

    pendingGlideStartFrequencyHz = 0.0f;
    lastFrequencyHz = glideFrequencyHz.getCurrentValue();
    updateOscillatorFrequencies(lastFrequencyHz, 0.0f);

    if (shouldRetriggerEnvelopes)
    {
        // RAND is read once, right here, so only sources that already have a value at note start
        // (velocity, mod wheel, macros) can move it; LFOs and envelopes count as zero.
        // The same goes for parameter destinations: an envelope must know its times before it starts.
        std::array<float, 3> phaseRandomMod {};
        parameterMod.fill(0.0f);
        const auto sourceStates = currentSourceStates();
        for (const auto& route : matrixRouteParameters)
        {
            if (route.source == nullptr || route.destination == nullptr || route.amount == nullptr)
                continue;

            const int destination = (int) route.destination->load();
            const int source = (int) route.source->load();
            const int polarity = route.polarity != nullptr ? (int) route.polarity->load() : 0;
            // Sources without a value yet stay at zero; the others go through the route's polarity
            const float value = sourceHasNoteStartValue(source)
                ? ModulationMatrix::routeSourceMap(polarity, source, sourceStates)(noteStartSourceValue(source)) * route.amount->load()
                : 0.0f;
            const int oscillator = destination - (int) ModulationMatrix::Destination::osc1PhaseRandom;
            const int parameter = destination - (int) ModulationMatrix::Destination::parameterFirst;
            if (oscillator >= 0 && oscillator < 3)
                phaseRandomMod[(size_t) oscillator] += value;
            else if (parameter >= 0 && parameter < ModulationMatrix::parameterDestinationCount)
                parameterMod[(size_t) parameter] = juce::jlimit(-1.0f, 1.0f, parameterMod[(size_t) parameter] + value);
        }
        applyModulatedEnvelopeSettings();
        osc1.setPhaseRandomModulation(phaseRandomMod[0]);
        osc2.setPhaseRandomModulation(phaseRandomMod[1]);
        osc3.setPhaseRandomModulation(phaseRandomMod[2]);

        osc1.noteOn();
        osc2.noteOn();
        osc3.noteOn();
        ampEnvelope.noteOn();
        filterEnvelope.noteOn();
        modEnvelope.noteOn();
        modEnvelope2.noteOn();
        modEnvelope3.noteOn();
        filterEnvelope2.noteOn();

        const auto lfo1Mode = static_cast<LfoData::TriggerMode>(
            juce::jlimit(0, 2, (int) getParameterValue("LFO_MODE", 0.0f)));
        const auto lfo2Mode = static_cast<LfoData::TriggerMode>(
            juce::jlimit(0, 2, (int) getParameterValue("LFO2_MODE", 0.0f)));
        const auto stepMode = static_cast<LfoData::TriggerMode>(
            juce::jlimit(0, 2, (int) getParameterValue("STEP_LFO_MODE", 0.0f)));
        const float lfo1PhaseOff = getParameterValue("LFO_PHASE", 0.0f) / 360.0f;
        const float lfo2PhaseOff = getParameterValue("LFO2_PHASE", 0.0f) / 360.0f;

        lfo1.noteOn(lfo1PhaseOff, lfo1Mode);
        lfo2.noteOn(lfo2PhaseOff, lfo2Mode);

        if (stepMode != LfoData::TriggerMode::free)
        {
            stepLfoPhase = 0.0;
            stepLfoIndex = 0;
            stepLfoOffBeat = false;
            stepEnvFinished = false;
            if (stepValueParameters[0] != nullptr)
                stepLfoSmoothedValue = stepValueParameters[0]->load();
        }
    }

    const float velocitySensitivity = getParameterValue("VELOCITY_SENSITIVITY", 1.0f);
    const float targetVelocityGain = 1.0f - velocitySensitivity + velocitySensitivity * noteVelocity;

    if (nextStartBehaviour == StartBehaviour::legatoHandover)
        velocityGain.setTargetValue(targetVelocityGain);
    else
        velocityGain.setCurrentAndTargetValue(targetVelocityGain);

    nextStartBehaviour = StartBehaviour::fresh;
}

void SynthVoice::stopNote(float velocity, bool allowTailOff)
{
    juce::ignoreUnused(velocity);

    if (! allowTailOff)
    {
        const auto pendingStartBehaviour = nextStartBehaviour;

        if (pendingStartBehaviour != StartBehaviour::legatoHandover)
        {
            ampEnvelope.reset();
            filterEnvelope.reset();
            modEnvelope.reset();
            modEnvelope2.reset();
            modEnvelope3.reset();
            filterEnvelope2.reset();
        }

        clearCurrentNote();
        nextStartBehaviour = pendingStartBehaviour;
        return;
    }

    ampEnvelope.noteOff();
    filterEnvelope.noteOff();
    modEnvelope.noteOff();
    modEnvelope2.noteOff();
    modEnvelope3.noteOff();
    filterEnvelope2.noteOff();

    if (! ampEnvelope.isActive())
        clearCurrentNote();
}

void SynthVoice::controllerMoved(int controllerNumber, int newControllerValue)
{
    if (controllerNumber == 1)
        modWheelValue = (float) juce::jlimit(0, 127, newControllerValue) / 127.0f;
}

void SynthVoice::pitchWheelMoved(int newPitchWheelValue)
{
    setPitchWheelPosition(newPitchWheelValue);
}

void SynthVoice::prepareToPlay(double sampleRate, int samplesPerBlock, int outputChannels)
{
    currentSampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
    masterPitchSemitones.reset(currentSampleRate, 0.02);
    masterPitchSemitones.setCurrentAndTargetValue(parameterCache.get("MASTER_PITCH", 0.0f));

    juce::dsp::ProcessSpec spec;
    spec.sampleRate = sampleRate;
    spec.maximumBlockSize = static_cast<uint32_t>(samplesPerBlock);
    spec.numChannels = static_cast<uint32_t>(outputChannels);

    lastSpec = spec;

    osc1.prepareToPlay(spec);
    osc2.prepareToPlay(spec);
    osc3.prepareToPlay(spec);

    gain.prepare(spec);
    gain.setGainLinear(0.55f);

    ampEnvelope.setSampleRate(sampleRate);
    filterEnvelope.setSampleRate(sampleRate);
    modEnvelope.setSampleRate(sampleRate);
    modEnvelope2.setSampleRate(sampleRate);
    modEnvelope3.setSampleRate(sampleRate);
    filterEnvelope2.setSampleRate(sampleRate);

    lfo1.prepare(currentSampleRate);
    lfo2.prepare(currentSampleRate);
    stepLfoPhase = 0.0;
    stepLfoIndex = 0;
    stepLfoOffBeat = false;
    stepLfoSmoothedValue = 0.0f;
    stepEnvFinished = false;

    filter1.prepare(spec);
    filter2.prepare(spec);
    previousFilterTypeChoice = -1;
    previousFilterWas24dB = false;
    previousFilter2TypeChoice = -1;
    previousFilter2Was24dB = false;

    glideFrequencyHz.reset(currentSampleRate, 0.0);
    glideFrequencyHz.setCurrentAndTargetValue(juce::MidiMessage::getMidiNoteInHertz(currentMidiNote));
    glide2FrequencyHz.reset(currentSampleRate, 0.0);
    glide2FrequencyHz.setCurrentAndTargetValue(juce::MidiMessage::getMidiNoteInHertz(currentMidiNote));
    velocityGain.reset(currentSampleRate, 0.008);
    velocityGain.setCurrentAndTargetValue(1.0f);

    for (auto& value : smoothedMacroValues)
        value.reset(currentSampleRate, 0.02);
    for (auto& value : smoothedRouteAmounts)
        value.reset(currentSampleRate, 0.02);

    syncModulationMatrixTargets(true);
    lastFrequencyHz = glideFrequencyHz.getCurrentValue();
    noteVelocity = 1.0f;
    modWheelValue = 0.0f;
    visualFilterCutoff1Hz = getParameterValue("FILTER_CUTOFF", 380.0f);
    visualFilterCutoff2Hz = getParameterValue("FILTER2_CUTOFF", 12000.0f);
    nextStartBehaviour = StartBehaviour::fresh;

    preparedBlockSize = juce::jmax(8192, samplesPerBlock);
    synthBuffer.setSize(outputChannels, preparedBlockSize);
    filterInputBuffer.setSize(outputChannels, preparedBlockSize);
    filter2InputBuffer.setSize(outputChannels, preparedBlockSize);
    directInputBuffer.setSize(outputChannels, preparedBlockSize);
    tempOscBuffer.setSize(outputChannels, preparedBlockSize);
    modulationBuffer.setSize(modulationBufferChannelCount, preparedBlockSize);

    isPrepared = true;
}

void SynthVoice::renderNextBlock(juce::AudioBuffer<float>& outputBuffer, int startSample, int numSamples)
{
    if (! isVoiceActive() || ! isPrepared)
        return;

    while (numSamples > 0 && isVoiceActive())
    {
        const int chunkSize = juce::jmin(numSamples, preparedBlockSize);
        renderPreparedBlock(outputBuffer, startSample, chunkSize);
        startSample += chunkSize;
        numSamples -= chunkSize;
    }
}

void SynthVoice::renderPreparedBlock(juce::AudioBuffer<float>& outputBuffer,
                                     int startSample,
                                     int numSamples)
{
    computePreparedBlock(outputBuffer.getNumChannels(), startSample, numSamples);
    mixRendered(outputBuffer, startSample);
}

void SynthVoice::renderForMix(int numChannels, int startSample, int numSamples)
{
    pendingMixSamples = 0;
    if (isVoiceActive() && canRenderForMix(numSamples))
        computePreparedBlock(numChannels, startSample, numSamples);
}

void SynthVoice::mixRendered(juce::AudioBuffer<float>& outputBuffer, int startSample) const
{
    if (pendingMixSamples <= 0)
        return;
    const int numChannels = juce::jmin(outputBuffer.getNumChannels(), synthBuffer.getNumChannels(),
                                       (int) pendingMixGains.size());
    for (int ch = 0; ch < numChannels; ++ch)
        outputBuffer.addFrom(ch, startSample, synthBuffer, ch, 0, pendingMixSamples, pendingMixGains[(size_t) ch]);
}

// The voice's sound for one chunk, left in synthBuffer with the gains mixRendered adds it with
void SynthVoice::computePreparedBlock(int numChannels, int startSample, int numSamples)
{
    pendingMixSamples = 0;
    updateParameterOverrides();

    // Filter 1 independent parameters
    const bool filter1Enabled = getParameterValue("FILTER1_ENABLE", 1.0f) >= 0.5f;
    const float cutoffBase = getParameterValue("FILTER_CUTOFF", 380.0f);
    const float resValue = getParameterValue("FILTER_RES", 1.2f);
    const int typeChoice = juce::jlimit(0, MultiFilter::modelCount - 1, (int) getParameterValue("FILTER_TYPE", 0.0f));
    const int filterSlopeChoice = (int) getParameterValue("FILTER_SLOPE", 0.0f);
    const float filter1EnvDepth = getParameterValue("FILTER_ENV_DEPTH", 0.45f);
    const float filter1DriveDb = getParameterValue("FILTER_DRIVE", 6.0f);
    const float filter1Fat = getParameterValue("FILTER_FAT", 0.0f);
    const float filter1Keytrack = getParameterValue("FILTER_KEYTRACK", 0.35f);
    const float filter1VelDepth = getParameterValue("FILTER_VEL", 0.0f);

    // Filter 2 independent parameters
    const bool filter2Enabled = getParameterValue("FILTER2_ENABLE", 1.0f) >= 0.5f;
    const float cutoff2Base = getParameterValue("FILTER2_CUTOFF", 12000.0f);
    const float res2Value = getParameterValue("FILTER2_RES", 1.0f);
    const int type2Choice = juce::jlimit(0, MultiFilter::modelCount - 1, (int) getParameterValue("FILTER2_TYPE", 0.0f));
    const int filter2SlopeChoice = (int) getParameterValue("FILTER2_SLOPE", 0.0f);
    const float filter2EnvDepth = getParameterValue("FILTER2_ENV_DEPTH", 0.0f);
    const bool filter2EnvLinked = getParameterValue("FILT2_ENV_LINK", 1.0f) >= 0.5f;

    // A bypassed envelope is not run at all and reads 0 everywhere; an inverted mod envelope reads 1 - value
    const bool filterEnvBypassed  = getParameterValue("FILT_ENV_BYPASS", 0.0f) >= 0.5f;
    const bool filter2EnvBypassed = getParameterValue("FILT2_ENV_BYPASS", 0.0f) >= 0.5f;
    const bool modEnvBypassed[3]  { getParameterValue("MOD_ENV_BYPASS", 0.0f) >= 0.5f,
                                    getParameterValue("MOD2_ENV_BYPASS", 0.0f) >= 0.5f,
                                    getParameterValue("MOD3_ENV_BYPASS", 0.0f) >= 0.5f };
    const bool modEnvInverted[3]  { getParameterValue("MOD_ENV_INVERT", 0.0f) >= 0.5f,
                                    getParameterValue("MOD2_ENV_INVERT", 0.0f) >= 0.5f,
                                    getParameterValue("MOD3_ENV_INVERT", 0.0f) >= 0.5f };
    const bool filter2Inverted = getParameterValue("FILTER2_INVERT", 0.0f) >= 0.5f;
    const float filter2DriveDb = getParameterValue("FILTER2_DRIVE", 0.0f);
    const float filter2Fat = getParameterValue("FILTER2_FAT", 0.0f);
    const float filter2Keytrack = getParameterValue("FILTER2_KEYTRACK", 0.0f);
    const float filter2VelDepth = getParameterValue("FILTER2_VEL", 0.0f);

    const int filterRouting = juce::jlimit(0, 2, (int) getParameterValue("FILTER_ROUTING", 0.0f));
    // F1/F2 mix: 0 = Filter 1 only, 0.5 = both at full level, 1 = Filter 2 only
    const float filterMix = juce::jlimit(0.0f, 1.0f, getParameterValue("FILTER_MIX", 0.5f));
    const float filter1MixGain = juce::jmin(1.0f, 2.0f * (1.0f - filterMix));
    const float filter2MixGain = juce::jmin(1.0f, 2.0f * filterMix);
    const float filter1LevelGain = juce::Decibels::decibelsToGain(getParameterValue("FILTER1_LEVEL", 0.0f));
    const float filter2LevelGain = juce::Decibels::decibelsToGain(getParameterValue("FILTER2_LEVEL", 0.0f));
    const float modEnvPitchDepth = getParameterValue("MOD_ENV_PITCH_DEPTH", 0.0f);
    const float modEnvFilterDepth = getParameterValue("MOD_ENV_FILTER_DEPTH", 0.0f);
    const float modEnvPwmDepth = getParameterValue("MOD_ENV_PWM_DEPTH", 0.0f);

    const float osc1Level = getParameterValue("OSC1_LEVEL", 0.8f);
    const float osc2Level = getParameterValue("OSC2_LEVEL", 0.65f);
    const float osc3Level = getParameterValue("OSC3_LEVEL", 0.5f);

    // LFO 1
    const bool lfoEnabled = getParameterValue("LFO_ENABLE", 0.0f) >= 0.5f;
    const int lfoTarget = (int) getParameterValue("LFO_TARGET", 0.0f);
    const float lfoRate = getParameterValue("LFO_RATE", 2.0f);
    const bool lfoSync = getParameterValue("LFO_SYNC", 1.0f) >= 0.5f;
    const int lfoDivision = juce::jlimit(0, MusicalTime::divisionCount - 1, (int) getParameterValue("LFO_DIVISION", 4.0f));
    const float lfoDepth = getParameterValue("LFO_DEPTH", 0.0f);
    const float lfo1ModDepth = juce::jlimit(0.0f, 1.0f, getParameterValue("LFO_MOD_DEPTH", 1.0f));
    const auto lfo1Shape = static_cast<LfoData::Shape>(
        juce::jlimit(0, (int) LfoData::Shape::count - 1, (int) getParameterValue("LFO_SHAPE", 0.0f)));
    const auto lfo1Mode = static_cast<LfoData::TriggerMode>(
        juce::jlimit(0, (int) LfoData::TriggerMode::count - 1, (int) getParameterValue("LFO_MODE", 0.0f)));
    const float lfo1PhaseOffset = getParameterValue("LFO_PHASE", 0.0f) / 360.0f;
    const bool lfo1Unipolar = getParameterValue("LFO_UNIPOLAR", 0.0f) >= 0.5f;
    const float modWheelDepth = getParameterValue("MOD_WHEEL_DEPTH", 1.0f);
    // Depth an older patch still carries (normally moved to a route when the patch loads). The mod wheel
    // no longer adds to it: the wheel is a matrix source, scaled by the WHEEL knob.
    const float effectiveLfoDepth = lfoDepth;
    const float keyTrackValue = juce::jlimit(-1.0f, 1.0f, ((float) currentMidiNote - 60.0f) / 60.0f);

    // LFO 2
    const bool lfo2Enabled = getParameterValue("LFO2_ENABLE", 0.0f) >= 0.5f;
    const int lfo2Target = (int) getParameterValue("LFO2_TARGET", 0.0f);
    const float lfo2Rate = getParameterValue("LFO2_RATE", 0.65f);
    const bool lfo2Sync = getParameterValue("LFO2_SYNC", 1.0f) >= 0.5f;
    const int lfo2Division = juce::jlimit(0, MusicalTime::divisionCount - 1, (int) getParameterValue("LFO2_DIVISION", 2.0f));
    const float lfo2Depth = getParameterValue("LFO2_DEPTH", 0.0f);
    const float lfo2ModDepth = juce::jlimit(0.0f, 1.0f, getParameterValue("LFO2_MOD_DEPTH", 1.0f));
    const auto lfo2Shape = static_cast<LfoData::Shape>(
        juce::jlimit(0, (int) LfoData::Shape::count - 1, (int) getParameterValue("LFO2_SHAPE", 0.0f)));
    const auto lfo2Mode = static_cast<LfoData::TriggerMode>(
        juce::jlimit(0, (int) LfoData::TriggerMode::count - 1, (int) getParameterValue("LFO2_MODE", 0.0f)));

    // A drawn shape is copied from its parameters once per block
    for (size_t lfo = 0; lfo < 2; ++lfo)
    {
        if ((lfo == 0 ? lfo1Shape : lfo2Shape) != LfoData::Shape::drawn)
            continue;
        LfoData::DrawnShape points {};
        for (size_t point = 0; point < points.size(); ++point)
            if (const auto* value = lfoDrawParameters[lfo][point])
                points[point] = value->load();
        const float curve = lfoDrawCurveParameters[lfo] != nullptr ? lfoDrawCurveParameters[lfo]->load() : 0.5f;
        (lfo == 0 ? lfo1 : lfo2).setDrawnShape(points, curve);
    }
    const float lfo2PhaseOffset = getParameterValue("LFO2_PHASE", 0.0f) / 360.0f;
    const bool lfo2Unipolar = getParameterValue("LFO2_UNIPOLAR", 0.0f) >= 0.5f;

    // Step LFO
    const bool stepEnabled = getParameterValue("STEP_LFO_ENABLE", 0.0f) >= 0.5f;
    const int stepTarget = (int) getParameterValue("STEP_LFO_TARGET", 0.0f);
    const float stepRate = getParameterValue("STEP_LFO_RATE", 4.0f);
    const bool stepSync = getParameterValue("STEP_LFO_SYNC", 0.0f) >= 0.5f;
    const int stepDivision = juce::jlimit(0, MusicalTime::divisionCount - 1, (int) getParameterValue("STEP_LFO_DIVISION", 6.0f));
    const auto stepMode = static_cast<LfoData::TriggerMode>(
        juce::jlimit(0, (int) LfoData::TriggerMode::count - 1, (int) getParameterValue("STEP_LFO_MODE", 0.0f)));
    const float stepSmooth = getParameterValue("STEP_LFO_SMOOTH", 0.0f);
    const float stepDepth = getParameterValue("STEP_LFO_DEPTH", 0.0f);
    const float stepModDepth = juce::jlimit(0.0f, 1.0f, getParameterValue("STEP_LFO_MOD_DEPTH", 1.0f));

    const int stepLength = juce::jlimit(1, stepLfoMaxSteps, (int) getParameterValue("STEP_LFO_LENGTH", 8.0f));
    const float stepSwing = juce::jlimit(0.0f, 0.75f, getParameterValue("STEP_LFO_SWING", 0.0f));

    std::array<float, stepLfoMaxSteps> stepValuesArray {};
    for (int s = 0; s < stepLfoMaxSteps; ++s)
        stepValuesArray[(size_t) s] = stepValueParameters[(size_t) s] != nullptr
            ? stepValueParameters[(size_t) s]->load()
            : 0.0f;

    const float effectiveLfoRate = lfoSync
        ? (float) MusicalTime::getFrequencyHz(lfoDivision, hostTempoBpm)
        : lfoRate;
    const float effectiveLfo2Rate = lfo2Sync
        ? (float) MusicalTime::getFrequencyHz(lfo2Division, hostTempoBpm)
        : lfo2Rate;
    const float effectiveStepRate = stepSync
        ? (float) MusicalTime::getFrequencyHz(stepDivision, hostTempoBpm)
        : stepRate;

    // FREE mode: always lock to the continuous global clock (or DAW PPQ when Sync + host playing),
    // advancing by `startSample` so mid-block note-ons never retrigger or jump phase!
    const double startSec = (double) juce::jmax(0, startSample) / currentSampleRate;
    const double startBeats = startSec * (hostTempoBpm / 60.0);

    if (lfoEnabled && lfo1Mode == LfoData::TriggerMode::free)
    {
        if (lfoSync && hostTransportPlaying)
            lfo1.syncToHostPpq(hostPpqPosition + startBeats, lfoDivision, lfo1PhaseOffset, true);
        else
            lfo1.syncToFreePhase(globalFreeLfo.lfo1Phase + startSec * (double) effectiveLfoRate,
                                 globalFreeLfo.lfo1Rand, globalFreeLfo.lfo1NextRand, lfo1PhaseOffset);
    }
    if (lfo2Enabled && lfo2Mode == LfoData::TriggerMode::free)
    {
        if (lfo2Sync && hostTransportPlaying)
            lfo2.syncToHostPpq(hostPpqPosition + startBeats, lfo2Division, lfo2PhaseOffset, true);
        else
            lfo2.syncToFreePhase(globalFreeLfo.lfo2Phase + startSec * (double) effectiveLfo2Rate,
                                 globalFreeLfo.lfo2Rand, globalFreeLfo.lfo2NextRand, lfo2PhaseOffset);
    }
    if (stepEnabled && stepMode == LfoData::TriggerMode::free)
    {
        if (stepSync && hostTransportPlaying)
        {
            const double beats = MusicalTime::getBeatsPerCycle(stepDivision);
            if (beats > 0.0)
            {
                // Position inside the current pair of steps; the first of the pair is 1 + swing long
                const double totalSteps = (hostPpqPosition + startBeats) / beats;
                const int64_t pair = (int64_t) std::floor(totalSteps * 0.5);
                const double inPair = totalSteps - 2.0 * (double) pair;
                stepLfoOffBeat = inPair >= 1.0 + (double) stepSwing;
                const int64_t stepOrdinal = pair * 2 + (stepLfoOffBeat ? 1 : 0);
                stepLfoIndex = (int) (((stepOrdinal % stepLength) + stepLength) % stepLength);
                stepLfoPhase = stepLfoOffBeat ? inPair - (1.0 + (double) stepSwing) : inPair;
            }
        }
        else
        {
            stepLfoIndex = globalFreeLfo.stepIndex % stepLength;
            stepLfoOffBeat = globalFreeLfo.stepOffBeat;
            stepLfoPhase = globalFreeLfo.stepPhase + startSec * (double) effectiveStepRate;
            stepEnvFinished = false;
            for (int guard = 0; guard < 64; ++guard)
            {
                const double stepLen = stepLfoOffBeat ? (1.0 - (double) stepSwing) : (1.0 + (double) stepSwing);
                if (stepLfoPhase < stepLen)
                    break;
                stepLfoPhase -= stepLen;
                stepLfoIndex = (stepLfoIndex + 1) % stepLength;
                stepLfoOffBeat = ! stepLfoOffBeat;
            }
        }
    }

    syncModulationMatrixTargets(false);

    std::array<int, ModulationMatrix::routeCount> matrixSourceChoices {};
    std::array<int, ModulationMatrix::routeCount> matrixDestinationChoices {};
    std::array<ModulationMatrix::RouteSourceMap, ModulationMatrix::routeCount> matrixSourceMaps {};
    ModulationMatrix::SourceStates sourceStates;
    sourceStates.lfo1On = lfoEnabled;
    sourceStates.lfo2On = lfo2Enabled;
    sourceStates.stepOn = stepEnabled;
    sourceStates.lfo1Unipolar = lfo1Unipolar;
    sourceStates.lfo2Unipolar = lfo2Unipolar;

    for (int index = 0; index < ModulationMatrix::routeCount; ++index)
    {
        const auto& route = matrixRouteParameters[(size_t) index];
        matrixSourceChoices[(size_t) index] = route.source != nullptr
            ? juce::jlimit(0, (int) ModulationMatrix::Source::count - 1, (int) route.source->load())
            : 0;
        matrixDestinationChoices[(size_t) index] = route.destination != nullptr
            ? juce::jlimit(0, (int) ModulationMatrix::Destination::count - 1, (int) route.destination->load())
            : 0;
        matrixSourceMaps[(size_t) index] = ModulationMatrix::routeSourceMap(
            route.polarity != nullptr ? (int) route.polarity->load() : 0, matrixSourceChoices[(size_t) index], sourceStates);
    }

    enum ModulationChannel
    {
        frequencyChannel = 0,
        pwmChannel,
        lfo1Channel,
        lfo2Channel,
        stepChannel,
        modEnvelopeChannel,
        filterEnvelopeChannel,
        ampEnvelopeChannel,
        matrixCutoff1Channel,
        matrixCutoff2Channel,
        matrixRes1Channel,
        matrixRes2Channel,
        matrixDriveChannel,
        matrixFat1Channel,
        matrixDrive2Channel,
        matrixFat2Channel,
        matrixAmpChannel,
        osc1LevelChannel,
        osc2LevelChannel,
        osc3LevelChannel,
        osc1WtPosChannel,
        osc2WtPosChannel,
        osc3WtPosChannel,
        osc1WtWarpChannel,
        osc2WtWarpChannel,
        osc3WtWarpChannel,
        osc1PitchChannel,
        osc2PitchChannel,
        osc3PitchChannel,
        filterEnvelope2Channel,
        oscKnobFirstChannel,                              // 3 oscillators x 6 knobs
        modulationChannelCount = oscKnobFirstChannel + 18
    };

    static_assert(modulationChannelCount == modulationBufferChannelCount);

    modulationBuffer.setSize(modulationChannelCount, numSamples, false, false, true);
    auto* frequencyValues      = modulationBuffer.getWritePointer(frequencyChannel);
    auto* pwmValues            = modulationBuffer.getWritePointer(pwmChannel);
    auto* lfo1Values           = modulationBuffer.getWritePointer(lfo1Channel);
    auto* lfo2Values           = modulationBuffer.getWritePointer(lfo2Channel);
    auto* stepValues           = modulationBuffer.getWritePointer(stepChannel);
    auto* modEnvelopeValues    = modulationBuffer.getWritePointer(modEnvelopeChannel);
    auto* filterEnvelopeValues = modulationBuffer.getWritePointer(filterEnvelopeChannel);
    auto* filterEnvelope2Values = modulationBuffer.getWritePointer(filterEnvelope2Channel);
    auto* ampEnvelopeValues    = modulationBuffer.getWritePointer(ampEnvelopeChannel);
    auto* matrixCutoff1Values  = modulationBuffer.getWritePointer(matrixCutoff1Channel);
    auto* matrixCutoff2Values  = modulationBuffer.getWritePointer(matrixCutoff2Channel);
    auto* matrixRes1Values     = modulationBuffer.getWritePointer(matrixRes1Channel);
    auto* matrixRes2Values     = modulationBuffer.getWritePointer(matrixRes2Channel);
    auto* matrixDriveValues    = modulationBuffer.getWritePointer(matrixDriveChannel);
    auto* matrixFat1Values     = modulationBuffer.getWritePointer(matrixFat1Channel);
    auto* matrixDrive2Values   = modulationBuffer.getWritePointer(matrixDrive2Channel);
    auto* matrixFat2Values     = modulationBuffer.getWritePointer(matrixFat2Channel);
    auto* matrixAmpValues      = modulationBuffer.getWritePointer(matrixAmpChannel);
    auto* osc1LevelValues      = modulationBuffer.getWritePointer(osc1LevelChannel);
    auto* osc2LevelValues      = modulationBuffer.getWritePointer(osc2LevelChannel);
    auto* osc3LevelValues      = modulationBuffer.getWritePointer(osc3LevelChannel);
    auto* osc1WtPosValues      = modulationBuffer.getWritePointer(osc1WtPosChannel);
    auto* osc2WtPosValues      = modulationBuffer.getWritePointer(osc2WtPosChannel);
    auto* osc3WtPosValues      = modulationBuffer.getWritePointer(osc3WtPosChannel);
    auto* osc1WtWarpValues     = modulationBuffer.getWritePointer(osc1WtWarpChannel);
    auto* osc2WtWarpValues     = modulationBuffer.getWritePointer(osc2WtWarpChannel);
    auto* osc3WtWarpValues     = modulationBuffer.getWritePointer(osc3WtWarpChannel);
    auto* osc1PitchValues      = modulationBuffer.getWritePointer(osc1PitchChannel);
    auto* osc2PitchValues      = modulationBuffer.getWritePointer(osc2PitchChannel);
    auto* osc3PitchValues      = modulationBuffer.getWritePointer(osc3PitchChannel);

    const float pitchBendSemitones = getPitchBendSemitones()
        + unisonSpread * getParameterValue("VOICE_UNISON_DETUNE", 14.0f) * 0.01f; // unison stack detune (cents)
    const bool liveMicroOn     = getParameterValue("TUNING_MICRO_ENABLE", 0.0f) >= 0.5f;
    const int  liveScaleIdx    = (int) getParameterValue("TUNING_SCALE", 0.0f);
    const int  liveTransposeSt = juce::roundToInt(getParameterValue("TUNING_TRANSPOSE", 0.0f));
    const float liveFineCents  = getParameterValue("TUNING_FINE", 0.0f);
    const float liveTargetHz   = Microtuning::midiNoteToFrequencyHz(
        currentMidiNote, liveScaleIdx, liveMicroOn, liveTransposeSt, liveFineCents);
    if (std::abs(liveTargetHz - glideFrequencyHz.getTargetValue()) > 0.01f)
    {
        glideFrequencyHz.setTargetValue(liveTargetHz);
        glide2FrequencyHz.setTargetValue(liveTargetHz);
    }

    // Master pitch: smoothed so automation glides, then offset per sample by its matrix routes
    masterPitchSemitones.setTargetValue(parameterCache.get("MASTER_PITCH", 0.0f));

    GlobalModValues globalMod {};
    // [oscillator][knob]: PWM, FM freq, FM depth, spread, detune, phase
    std::array<std::array<float*, 6>, 3> oscKnobValues {};
    for (size_t osc = 0; osc < 3; ++osc)
        for (size_t knob = 0; knob < 6; ++knob)
            oscKnobValues[osc][knob] = modulationBuffer.getWritePointer(oscKnobFirstChannel + (int) (osc * 6 + knob));

    // Summed route amounts per destination; pre-compact active routes once per block so idle slots cost zero per sample.
    std::array<float, (size_t) ModulationMatrix::Destination::count> dest {};
    std::array<int, ModulationMatrix::routeCount> activeRoutes {};
    int activeRouteCount = 0;
    for (int route = 0; route < ModulationMatrix::routeCount; ++route)
    {
        if (matrixSourceChoices[(size_t) route] != (int) ModulationMatrix::Source::none
            && (std::abs(smoothedRouteAmounts[(size_t) route].getCurrentValue()) > 1.0e-6f
                || smoothedRouteAmounts[(size_t) route].isSmoothing()))
        {
            activeRoutes[(size_t) activeRouteCount++] = route;
        }
    }

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const float lfoValue = lfoEnabled
            ? lfo1.processSample(effectiveLfoRate, lfo1Shape, lfo1Mode, lfo1PhaseOffset, lfo1Unipolar) * lfo1ModDepth
            : 0.0f;
        const float lfo2Value = lfo2Enabled
            ? lfo2.processSample(effectiveLfo2Rate, lfo2Shape, lfo2Mode, lfo2PhaseOffset, lfo2Unipolar) * lfo2ModDepth
            : 0.0f;
        const float stepValue = stepEnabled
            ? getStepLfoValue(effectiveStepRate, stepMode, stepSmooth, stepLength, stepSwing, stepValuesArray) * stepModDepth
            : 0.0f;

        const float ampEnvelopeValue = ampEnvelope.getNextSample();
        const auto modEnvelopeOutput = [&](AdsrData& envelope, int index)
        {
            return modEnvBypassed[index] ? 0.0f
                 : modEnvInverted[index] ? 1.0f - envelope.getNextSample()
                                         : envelope.getNextSample();
        };
        const float modEnvelopeValue = modEnvelopeOutput(modEnvelope, 0);
        const float filterEnvelopeValue = filterEnvBypassed ? 0.0f : filterEnvelope.getNextSample();
        const float modEnvelope2Value = modEnvelopeOutput(modEnvelope2, 1);
        const float modEnvelope3Value = modEnvelopeOutput(modEnvelope3, 2);
        // Runs even while linked, so unlinking mid-note is seamless
        const float filterEnvelope2Value = filter2EnvBypassed ? 0.0f : filterEnvelope2.getNextSample();

        float pitchModSemitones = pitchBendSemitones + modEnvelopeValue * modEnvPitchDepth;
        float pwmModAmount = modEnvelopeValue * modEnvPwmDepth;

        if (lfoEnabled && lfoTarget == 1)
            pitchModSemitones += lfoValue * effectiveLfoDepth * 2.0f;
        else if (lfoEnabled && lfoTarget == 2)
            pwmModAmount += lfoValue * effectiveLfoDepth;

        if (lfo2Enabled && lfo2Target == 1)
            pitchModSemitones += lfo2Value * lfo2Depth * 2.0f;
        else if (lfo2Enabled && lfo2Target == 2)
            pwmModAmount += lfo2Value * lfo2Depth;

        if (stepEnabled && stepTarget == 1)
            pitchModSemitones += stepValue * stepDepth * 12.0f;
        else if (stepEnabled && stepTarget == 2)
            pwmModAmount += stepValue * stepDepth;

        std::array<float, (size_t) ModulationMatrix::Source::count> matrixSources {};
        matrixSources[(size_t) ModulationMatrix::Source::lfo1]           = lfoValue;
        matrixSources[(size_t) ModulationMatrix::Source::lfo2]           = lfo2Value;
        matrixSources[(size_t) ModulationMatrix::Source::stepLfo]        = stepValue;
        matrixSources[(size_t) ModulationMatrix::Source::modEnvelope]    = modEnvelopeValue;
        matrixSources[(size_t) ModulationMatrix::Source::velocity]       = noteVelocity;
        matrixSources[(size_t) ModulationMatrix::Source::modWheel]       = modWheelValue * modWheelDepth;
        matrixSources[(size_t) ModulationMatrix::Source::ampEnvelope]    = ampEnvelopeValue;
        matrixSources[(size_t) ModulationMatrix::Source::filterEnvelope] = filterEnvelopeValue;
        matrixSources[(size_t) ModulationMatrix::Source::modEnvelope2]   = modEnvelope2Value;
        matrixSources[(size_t) ModulationMatrix::Source::modEnvelope3]   = modEnvelope3Value;
        matrixSources[(size_t) ModulationMatrix::Source::filterEnvelope2] = filterEnvelope2Value;
        matrixSources[(size_t) ModulationMatrix::Source::aftertouch]     = aftertouchValue;
        matrixSources[(size_t) ModulationMatrix::Source::keyTrack]       = keyTrackValue;
        matrixSources[(size_t) ModulationMatrix::Source::random]         = noteRandomValue;
        matrixSources[(size_t) ModulationMatrix::Source::pitchBend]      = juce::jlimit(-1.0f, 1.0f, ((float) currentPitchWheelValue - 8192.0f) / 8192.0f);

        for (int macro = 0; macro < ModulationMatrix::macroCount; ++macro)
            matrixSources[(size_t) ModulationMatrix::Source::macro1 + (size_t) macro]
                = smoothedMacroValues[(size_t) macro].getNextValue();

        if (sample == numSamples - 1)
            visualModulationSources = matrixSources;

        if (activeRouteCount > 0)
        {
            for (int r = 0; r < activeRouteCount; ++r)
                dest[(size_t) matrixDestinationChoices[(size_t) activeRoutes[(size_t) r]]] = 0.0f;

            for (int r = 0; r < activeRouteCount; ++r)
            {
                const int route = activeRoutes[(size_t) r];
                const int source = matrixSourceChoices[(size_t) route];
                const int destination = matrixDestinationChoices[(size_t) route];
                const float amount = smoothedRouteAmounts[(size_t) route].getNextValue();
                if (std::abs(amount) > 1.0e-6f)
                    dest[(size_t) destination] += matrixSourceMaps[(size_t) route](matrixSources[(size_t) source]) * amount;
            }

            for (int r = 0; r < activeRouteCount; ++r)
            {
                auto& d = dest[(size_t) matrixDestinationChoices[(size_t) activeRoutes[(size_t) r]]];
                d = juce::jlimit(-1.0f, 1.0f, d);
            }
        }

        using D = ModulationMatrix::Destination;
        pitchModSemitones += dest[(size_t) D::pitch] * 12.0f + dest[(size_t) D::pitchWide] * 24.0f;
        {
            constexpr float span = ModulationMatrix::masterPitchRangeSemitones;
            const float masterBase = masterPitchSemitones.getNextValue();
            const float masterMod = dest[(size_t) D::parameterFirst + (size_t) ModulationMatrix::masterPitchParameterIndex];
            pitchModSemitones += std::abs(masterMod) < 1.0e-4f
                ? masterBase
                : ModulationMatrix::modulatedPosition((masterBase + span) / (2.0f * span), masterMod) * 2.0f * span - span;
        }
        if (glitchPitchSamples != nullptr && (startSample + sample) < glitchPitchNumSamples)
            pitchModSemitones += glitchPitchSamples[startSample + sample];
        pwmModAmount += dest[(size_t) D::pwm];

        const float glideFrequency  = glideFrequencyHz.getNextValue();
        const float glide2Frequency = glide2FrequencyHz.getNextValue();
        const float glide2OffsetSt  = (std::abs(glide2Frequency - glideFrequency) > 1.0e-3f && glideFrequency > 1.0f && glide2Frequency > 1.0f)
            ? (12.0f * std::log2(glide2Frequency / glideFrequency))
            : 0.0f;
        frequencyValues[sample]      = std::abs(pitchModSemitones) > 1.0e-5f
            ? (glideFrequency * std::pow(2.0f, pitchModSemitones / 12.0f))
            : glideFrequency;
        pwmValues[sample]            = pwmModAmount;
        lfo1Values[sample]           = lfoValue;
        lfo2Values[sample]           = lfo2Value;
        stepValues[sample]           = stepValue;
        modEnvelopeValues[sample]    = modEnvelopeValue;
        filterEnvelopeValues[sample] = filterEnvelopeValue;
        filterEnvelope2Values[sample] = filter2EnvLinked ? filterEnvelopeValue : filterEnvelope2Value;
        ampEnvelopeValues[sample]    = ampEnvelopeValue;

        const float sharedCutoffMod  = (dest[(size_t) D::filterCutoff] + dest[(size_t) D::filterCutoffWide]) * 10.0f;
        matrixCutoff1Values[sample]  = sharedCutoffMod + dest[(size_t) D::filter1Cutoff] * 10.0f;
        matrixCutoff2Values[sample]  = sharedCutoffMod + dest[(size_t) D::filter2Cutoff] * 10.0f;
        matrixRes1Values[sample]     = dest[(size_t) D::filter1Res] * 7.5f;
        matrixRes2Values[sample]     = dest[(size_t) D::filter2Res] * 7.5f;
        matrixDriveValues[sample]    = dest[(size_t) D::filterDrive] * 24.0f;
        matrixFat1Values[sample]     = dest[(size_t) D::filter1Fat];
        matrixDrive2Values[sample]   = dest[(size_t) D::filter2Drive] * 24.0f;
        matrixFat2Values[sample]     = dest[(size_t) D::filter2Fat];
        matrixAmpValues[sample]      = juce::jlimit(0.0f, 2.0f, 1.0f + dest[(size_t) D::amp]);

        osc1LevelValues[sample]      = juce::jlimit(0.0f, 1.0f, osc1Level + dest[(size_t) D::osc1Level]);
        osc2LevelValues[sample]      = juce::jlimit(0.0f, 1.0f, osc2Level + dest[(size_t) D::osc2Level]);
        osc3LevelValues[sample]      = juce::jlimit(0.0f, 1.0f, osc3Level + dest[(size_t) D::osc3Level]);

        osc1WtPosValues[sample]      = dest[(size_t) D::osc1WtPos];
        osc2WtPosValues[sample]      = dest[(size_t) D::osc2WtPos];
        osc3WtPosValues[sample]      = dest[(size_t) D::osc3WtPos];
        osc1WtWarpValues[sample]     = dest[(size_t) D::osc1WtWarp];
        osc2WtWarpValues[sample]     = dest[(size_t) D::osc2WtWarp];
        osc3WtWarpValues[sample]     = dest[(size_t) D::osc3WtWarp];

        osc1PitchValues[sample]      = dest[(size_t) D::osc1Pitch] * 96.0f + dest[(size_t) D::osc1Fine] * 2.0f;
        osc2PitchValues[sample]      = dest[(size_t) D::osc2Pitch] * 96.0f + dest[(size_t) D::osc2Fine] * 2.0f + glide2OffsetSt;
        osc3PitchValues[sample]      = dest[(size_t) D::osc3Pitch] * 96.0f + dest[(size_t) D::osc3Fine] * 2.0f + glide2OffsetSt * 0.5f;

        for (size_t osc = 0; osc < 3; ++osc)
            for (size_t knob = 0; knob < 6; ++knob)
                oscKnobValues[osc][knob][sample] = dest[(size_t) D::osc1Pwm + knob * 3 + osc];

        globalMod.fxDistMix   = dest[(size_t) D::fxDistMix];
        globalMod.fxChorusMix = dest[(size_t) D::fxChorusMix];
        globalMod.fxDelayMix  = dest[(size_t) D::fxDelayMix];
        globalMod.fxReverbMix = dest[(size_t) D::fxReverbMix];
        globalMod.masterPan   = dest[(size_t) D::masterPan] * 2.0f;

        if (sample == numSamples - 1)
            for (size_t index = 0; index < parameterMod.size(); ++index)
                parameterMod[index] = dest[(size_t) D::parameterFirst + index];
    }

    lastGlobalMod = globalMod;
    lastFrequencyHz = glideFrequencyHz.getCurrentValue();

    filter1.setModel(static_cast<MultiFilter::Model>(typeChoice), filterSlopeChoice);
    filter2.setModel(static_cast<MultiFilter::Model>(type2Choice), filter2SlopeChoice);
    previousFilterTypeChoice = typeChoice;
    previousFilterWas24dB = filterSlopeChoice == 1;
    previousFilter2TypeChoice = type2Choice;
    previousFilter2Was24dB = filter2SlopeChoice == 1;

    const bool osc1Filter1On = getParameterValue("OSC1_FILTER_ENABLE", 1.0f) >= 0.5f;
    const bool osc2Filter1On = getParameterValue("OSC2_FILTER_ENABLE", 1.0f) >= 0.5f;
    const bool osc3Filter1On = getParameterValue("OSC3_FILTER_ENABLE", 1.0f) >= 0.5f;
    const bool osc1Filter2On = filter2Enabled && (getParameterValue("OSC1_FILTER2_ENABLE", 0.0f) >= 0.5f);
    const bool osc2Filter2On = filter2Enabled && (getParameterValue("OSC2_FILTER2_ENABLE", 0.0f) >= 0.5f);
    const bool osc3Filter2On = filter2Enabled && (getParameterValue("OSC3_FILTER2_ENABLE", 0.0f) >= 0.5f);

    filterInputBuffer.setSize(numChannels, numSamples, false, false, true);
    filter2InputBuffer.setSize(numChannels, numSamples, false, false, true);
    directInputBuffer.setSize(numChannels, numSamples, false, false, true);
    tempOscBuffer.setSize(numChannels, numSamples, false, false, true);
    filterInputBuffer.clear();
    filter2InputBuffer.clear();
    directInputBuffer.clear();

    // Stage level taps (signal-flow view): one peak search per stage, only while a view asks for them
    const auto tapPeak = [&](float& slot, const juce::AudioBuffer<float>& source)
    {
        if (stageTapsEnabled)
            slot = juce::jmax(slot, source.getMagnitude(0, numSamples));
    };

    auto routeOscillator = [&](OscData& osc,
                               bool enabled,
                               bool toFilter1,
                               bool toFilter2,
                               const float* levelValues,
                               const float* wtPosValues,
                               const float* wtWarpValues,
                               const float* pitchModValues,
                               size_t oscIndex)
    {
        if (! enabled)
            return;

        tempOscBuffer.clear();
        juce::dsp::AudioBlock<float> tblock(tempOscBuffer);
        const auto& knobs = oscKnobValues[oscIndex];
        const OscData::KnobModBuffers knobMod { knobs[0], knobs[1], knobs[2], knobs[3], knobs[4], knobs[5] };
        osc.getNextAudioBlock(tblock, frequencyValues, pwmValues, wtPosValues, wtWarpValues, pitchModValues, &knobMod);

        if (stageTapsEnabled)
        {
            float peak = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                for (int sample = 0; sample < numSamples; ++sample)
                    peak = juce::jmax(peak, std::abs(tempOscBuffer.getSample(ch, sample) * levelValues[sample]));
            stageTaps.osc[oscIndex] = juce::jmax(stageTaps.osc[oscIndex], peak);
        }

        const auto addTo = [&](juce::AudioBuffer<float>& target, float routeGain)
        {
            for (int ch = 0; ch < numChannels; ++ch)
                for (int sample = 0; sample < numSamples; ++sample)
                    target.addSample(ch, sample,
                        tempOscBuffer.getSample(ch, sample) * levelValues[sample] * routeGain);
        };

        if (! toFilter1 && ! toFilter2)
        {
            addTo(directInputBuffer, 1.0f);
            return;
        }

        if (! filter2Enabled)
        {
            addTo(toFilter1 ? filterInputBuffer : directInputBuffer, 1.0f);
            return;
        }

        if (filterRouting == 0)
        {
            // Both filters get the oscillator at full level: with one of them closed down, the other
            // still sounds as loud as it would on its own.
            if (toFilter1)
                addTo(filterInputBuffer, 1.0f);
            if (toFilter2)
                addTo(filter2InputBuffer, 1.0f);
        }
        else if (filterRouting == 1)
        {
            addTo(toFilter1 ? filterInputBuffer : filter2InputBuffer, 1.0f);
        }
        else
        {
            addTo(toFilter2 ? filter2InputBuffer : filterInputBuffer, 1.0f);
        }
    };

    routeOscillator(osc1, osc1Enabled, osc1Filter1On, osc1Filter2On,
                    osc1LevelValues, osc1WtPosValues, osc1WtWarpValues, osc1PitchValues, 0);
    routeOscillator(osc2, osc2Enabled, osc2Filter1On, osc2Filter2On,
                    osc2LevelValues, osc2WtPosValues, osc2WtWarpValues, osc2PitchValues, 1);
    routeOscillator(osc3, osc3Enabled, osc3Filter1On, osc3Filter2On,
                    osc3LevelValues, osc3WtPosValues, osc3WtWarpValues, osc3PitchValues, 2);

    // Signal routing "Drive > Filter": the rack's distortion shapes each voice in front of its filters
    {
        const int signalRouting = (int) getParameterValue("SIGNAL_ROUTING", 0.0f);
        if (signalRouting == 1 && getParameterValue("FX_DIST_ENABLE", 0.0f) >= 0.5f)
        {
            const auto shape = FxChain::DistortionShape::make((int) getParameterValue("FX_DIST_TYPE", 0.0f),
                                                              getParameterValue("FX_DIST_DRIVE", 0.35f),
                                                              getParameterValue("FX_DIST_BIAS", 0.0f));
            const auto voicing = FxChain::DistortionVoicing::make((int) getParameterValue("FX_DIST_TYPE", 0.0f),
                                                                  getParameterValue("FX_DIST_DRIVE", 0.35f), currentSampleRate);
            const float driveMix = juce::jlimit(0.0f, 1.0f, getParameterValue("FX_DIST_MIX", 0.5f));
            const float driveOut = juce::Decibels::decibelsToGain(getParameterValue("FX_DIST_OUTPUT", 0.0f));
            const float dcCoeff = 1.0f - std::exp(-juce::MathConstants<float>::twoPi * 18.0f / (float) currentSampleRate);
            const bool blockDc = shape.leavesDcOffset();
            size_t stateIndex = 0;

            for (auto* voiceBuffer : { &filterInputBuffer, &filter2InputBuffer, &directInputBuffer })
                for (int ch = 0; ch < juce::jmin(2, voiceBuffer->getNumChannels()); ++ch, ++stateIndex)
                {
                    auto* data = voiceBuffer->getWritePointer(ch);
                    auto& dc = preDriveDc[juce::jmin(stateIndex, preDriveDc.size() - 1)];
                    auto& voiced = preDriveVoicing[juce::jmin(stateIndex, preDriveVoicing.size() - 1)];
                    for (int n = 0; n < juce::jmin(numSamples, voiceBuffer->getNumSamples()); ++n)
                    {
                        const float dry = data[n];
                        float wet = shape.process(voicing.processPre(voiced, dry));
                        if (blockDc)
                        {
                            dc += (wet - dc) * dcCoeff;
                            wet -= dc;
                        }
                        wet = voicing.processPost(voiced, wet);
                        data[n] = dry + (wet * driveOut - dry) * driveMix;
                    }
                }

            if (stageTapsEnabled)
            {
                float peak = 0.0f;
                for (auto* voiceBuffer : { &filterInputBuffer, &filter2InputBuffer, &directInputBuffer })
                    peak += voiceBuffer->getMagnitude(0, numSamples);
                stageTaps.drive = juce::jmax(stageTaps.drive, peak);
            }
        }
    }

    const float maximumCutoff = juce::jmax(20.0f,
        juce::jmin(20000.0f, (float) currentSampleRate * 0.49f));

    const auto processFilter = [&](juce::AudioBuffer<float>& buffer,
                                   MultiFilter& filt,
                                   float baseCutoff,
                                   float baseRes,
                                   float envDepth,
                                   float baseDriveDb,
                                   float baseFat,
                                   float keytrack,
                                   float velDepth,
                                   const float* envelopeValues,
                                   const float* matrixCutoffValues,
                                   const float* matrixResValues,
                                   const float* matrixDriveValues,
                                   const float* matrixFatValues,
                                   float& visualCutoffHz)
    {
        const float keyAndVelOctaves = (((float) currentMidiNote - 36.0f) * keytrack) / 12.0f
                                     + noteVelocity * velDepth * 5.0f;
        const float staticModCutoff = baseCutoff * std::pow(2.0f, keyAndVelOctaves);

        float prevCutoff = -1.0f;
        float prevRes    = -1.0f;
        float prevDrive  = -1.0f;
        float prevFat    = -1.0f;

        for (int sample = 0; sample < numSamples; ++sample)
        {
            float cutoffOctaveMod = matrixCutoffValues[sample];
            cutoffOctaveMod += envelopeValues[sample] * envDepth * 10.0f;
            cutoffOctaveMod += modEnvelopeValues[sample] * modEnvFilterDepth * 10.0f;

            if (lfoEnabled && lfoTarget == 0)
                cutoffOctaveMod += lfo1Values[sample] * effectiveLfoDepth * 10.0f;
            if (lfo2Enabled && lfo2Target == 0)
                cutoffOctaveMod += lfo2Values[sample] * lfo2Depth * 10.0f;
            if (stepEnabled && stepTarget == 0)
                cutoffOctaveMod += stepValues[sample] * stepDepth * 10.0f;

            float modCutoff = staticModCutoff;
            if (cutoffOctaveMod != 0.0f)
                modCutoff *= std::pow(2.0f, cutoffOctaveMod);

            modCutoff = juce::jlimit(20.0f, maximumCutoff, modCutoff);
            visualCutoffHz = modCutoff;

            const float effectiveRes = juce::jlimit(0.5f, 9.5f, baseRes + matrixResValues[sample]);
            const float effectiveDriveDb = juce::jlimit(0.0f, 30.0f, baseDriveDb + matrixDriveValues[sample]);
            const float effectiveFat = juce::jlimit(0.0f, 1.0f, baseFat + matrixFatValues[sample]);

            // Only recalculate SVF/ladder trig coefficients when any filter parameter actually moved
            if (std::abs(modCutoff - prevCutoff) > 0.02f
                || std::abs(effectiveRes - prevRes) > 1.0e-4f
                || std::abs(effectiveDriveDb - prevDrive) > 1.0e-3f
                || std::abs(effectiveFat - prevFat) > 1.0e-4f)
            {
                filt.setParameters(modCutoff, effectiveRes, effectiveDriveDb, effectiveFat);
                prevCutoff = modCutoff;
                prevRes    = effectiveRes;
                prevDrive  = effectiveDriveDb;
                prevFat    = effectiveFat;
            }

            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float inputSample = buffer.getSample(ch, sample);
                buffer.setSample(ch, sample, filt.processSample(ch, inputSample));
            }
        }
    };

    const auto runFilter1 = [&]()
    {
        tapPeak(stageTaps.filter1In, filterInputBuffer);
        if (! filter1Enabled)
        {
            visualFilterCutoff1Hz = cutoffBase;
            tapPeak(stageTaps.filter1Out, filterInputBuffer);
            return;
        }
        processFilter(filterInputBuffer, filter1,
                      cutoffBase, resValue, filter1EnvDepth, filter1DriveDb, filter1Fat, filter1Keytrack, filter1VelDepth,
                      filterEnvelopeValues,
                      matrixCutoff1Values, matrixRes1Values, matrixDriveValues, matrixFat1Values,
                      visualFilterCutoff1Hz);
        tapPeak(stageTaps.filter1Out, filterInputBuffer);
    };

    const auto runFilter2 = [&]()
    {
        tapPeak(stageTaps.filter2In, filter2InputBuffer);
        processFilter(filter2InputBuffer, filter2,
                      cutoff2Base, res2Value, filter2EnvDepth, filter2DriveDb, filter2Fat, filter2Keytrack, filter2VelDepth,
                      filterEnvelope2Values,
                      matrixCutoff2Values, matrixRes2Values, matrixDrive2Values, matrixFat2Values,
                      visualFilterCutoff2Hz);
        tapPeak(stageTaps.filter2Out, filter2InputBuffer);
        if (filter2Inverted)   // flips how Filter 2 sums with Filter 1 and the unfiltered path
            filter2InputBuffer.applyGain(0, numSamples, -1.0f);
    };

    if (! filter2Enabled)
    {
        runFilter1();
        visualFilterCutoff2Hz = cutoff2Base;
    }
    else if (filterRouting == 1)
    {
        runFilter1();
        for (int ch = 0; ch < numChannels; ++ch)
            filter2InputBuffer.addFrom(ch, 0, filterInputBuffer, ch, 0, numSamples);
        runFilter2();
    }
    else if (filterRouting == 2)
    {
        runFilter2();
        for (int ch = 0; ch < numChannels; ++ch)
            filterInputBuffer.addFrom(ch, 0, filter2InputBuffer, ch, 0, numSamples);
        runFilter1();
    }
    else
    {
        runFilter1();
        runFilter2();
    }

    // Each filter's own output level, ahead of the F1 / F2 balance
    filterInputBuffer.applyGain(0, numSamples, filter1LevelGain);
    filter2InputBuffer.applyGain(0, numSamples, filter2LevelGain);

    synthBuffer.setSize(numChannels, numSamples, false, false, true);
    synthBuffer.clear();

    for (int ch = 0; ch < numChannels; ++ch)
    {
        synthBuffer.addFrom(ch, 0, directInputBuffer, ch, 0, numSamples);
        if (! filter2Enabled)
        {
            synthBuffer.addFrom(ch, 0, filterInputBuffer, ch, 0, numSamples);
        }
        else if (filterRouting == 1)
        {
            // F1 > F2: centre = the full chain. Towards F1 the chain fades out and Filter 1 alone
            // takes over; towards F2 nothing changes (the chain already ends in Filter 2).
            synthBuffer.addFrom(ch, 0, filter2InputBuffer, ch, 0, numSamples, filter1MixGain < 1.0f ? 1.0f : filter2MixGain);
            if (filter2MixGain < 1.0f)
                synthBuffer.addFrom(ch, 0, filterInputBuffer, ch, 0, numSamples, 1.0f - filter2MixGain);
        }
        else if (filterRouting == 2)
        {
            // F2 > F1: mirror image of the case above.
            synthBuffer.addFrom(ch, 0, filterInputBuffer, ch, 0, numSamples, filter2MixGain < 1.0f ? 1.0f : filter1MixGain);
            if (filter1MixGain < 1.0f)
                synthBuffer.addFrom(ch, 0, filter2InputBuffer, ch, 0, numSamples, 1.0f - filter1MixGain);
        }
        else
        {
            synthBuffer.addFrom(ch, 0, filterInputBuffer, ch, 0, numSamples, filter1MixGain);
            synthBuffer.addFrom(ch, 0, filter2InputBuffer, ch, 0, numSamples, filter2MixGain);
        }
    }

    juce::dsp::AudioBlock<float> block { synthBuffer };
    gain.process(juce::dsp::ProcessContextReplacing<float>(block));
    tapPeak(stageTaps.ampIn, synthBuffer);

    const float velocitySensitivity = getParameterValue("VELOCITY_SENSITIVITY", 1.0f);
    velocityGain.setTargetValue(1.0f - velocitySensitivity + velocitySensitivity * noteVelocity);

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const float sampleGain = ampEnvelopeValues[sample]
                               * velocityGain.getNextValue()
                               * matrixAmpValues[sample];

        for (int channel = 0; channel < numChannels; ++channel)
            synthBuffer.setSample(channel, sample, synthBuffer.getSample(channel, sample) * sampleGain);
    }
    tapPeak(stageTaps.ampOut, synthBuffer);

    // Unison stack: each voice has its own place in the stereo field, and the stack is level-matched
    const float unisonGain = 1.0f / std::sqrt((float) unisonCount);
    const float unisonPan = unisonSpread * juce::jlimit(0.0f, 1.0f, getParameterValue("VOICE_UNISON_WIDTH", 0.7f));
    for (int ch = 0; ch < juce::jmin(numChannels, (int) pendingMixGains.size()); ++ch)
    {
        const float panGain = numChannels < 2 ? 1.0f
                            : (ch == 0 ? 1.0f - juce::jmax(0.0f, unisonPan) : 1.0f + juce::jmin(0.0f, unisonPan));
        pendingMixGains[(size_t) ch] = unisonGain * panGain;
    }
    pendingMixSamples = numSamples;

    if (! ampEnvelope.isActive())
        clearCurrentNote();
}
