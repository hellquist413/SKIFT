// SkiftAudioProcessor implementation: parameter layout, factory presets, state, MIDI and audio processing.

#include <cstring>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Data/Microtuning.h"
#include "Data/MultiFilter.h"
#include "Data/ArpSeqPresets.h"
#include "Data/SeqScores.h"
#include "Data/ModulationMatrix.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace
{
constexpr int maxHostStateBytes = 1024 * 1024;

// ARP / SEQ step lengths in quarter notes, in ARP_DIVISION choice order (append-only: indices 0..19 stay
// fixed so all saved patches keep their division; multi-bar & remaining standard divisions follow at 20..27)
struct ArpDivision { const char* name; double ppq; };
constexpr std::array<ArpDivision, 28> arpDivisions {{
    { "1/4", 1.0 }, { "1/8 D", 0.75 }, { "1/8", 0.5 }, { "1/16 D", 0.375 }, { "1/8 T", 1.0 / 3.0 },
    { "1/16", 0.25 }, { "1/16 T", 1.0 / 6.0 }, { "1/32", 0.125 },
    { "1/1", 4.0 }, { "1/2", 2.0 }, { "1/2 D", 3.0 }, { "1/2 T", 4.0 / 3.0 }, { "1/4 D", 1.5 }, { "1/4 T", 2.0 / 3.0 },
    { "1/32 D", 0.1875 }, { "1/32 T", 1.0 / 12.0 }, { "1/64", 0.0625 }, { "1/64 T", 1.0 / 24.0 },
    { "5/8", 2.5 }, { "7/8", 3.5 },
    { "8/1", 32.0 }, { "4/1", 16.0 }, { "3/1", 12.0 }, { "2/1", 8.0 }, { "2/1 D", 12.0 },
    { "1/1 D", 6.0 }, { "1/1 T", 8.0 / 3.0 }, { "3/4", 3.0 }
}};
double arpDivisionPpq(float choice) noexcept
{
    return arpDivisions[(size_t) juce::jlimit(0, (int) arpDivisions.size() - 1, (int) choice)].ppq;
}

bool containsDoctype(const void* data, size_t size) noexcept
{
    static constexpr char marker[] = "<!DOCTYPE";
    constexpr size_t markerLength = sizeof(marker) - 1;

    if (data == nullptr || size < markerLength)
        return false;

    const auto* bytes = static_cast<const unsigned char*>(data);

    for (size_t offset = 0; offset + markerLength <= size; ++offset)
    {
        bool matches = true;

        for (size_t index = 0; index < markerLength; ++index)
        {
            auto byte = bytes[offset + index];

            if (byte >= 'a' && byte <= 'z')
                byte = (unsigned char) (byte - 'a' + 'A');

            if (byte != (unsigned char) marker[index])
            {
                matches = false;
                break;
            }
        }

        if (matches)
            return true;
    }

    return false;
}
}

int VoiceManagedSynthesiser::noteSlot(int channel, int note) noexcept
{
    return (juce::jlimit(1, 16, channel) - 1) * 128 + juce::jlimit(0, 127, note);
}

void VoiceManagedSynthesiser::resetMonoState() noexcept
{
    heldNotes.fill({});
    sustainDown.fill(false);
    noteOrderCounter = 0;
    activeMonoNote = -1;
    activeMonoChannel = 1;
    lastTriggeredFrequencyHz = 0.0f;
}

void VoiceManagedSynthesiser::resetPerformanceState() noexcept
{
    allNotesOff(0, false);

    for (int channel = 1; channel <= 16; ++channel)
        juce::Synthesiser::handleMidiEvent(juce::MidiMessage::pitchWheel(channel, 8192));

    resetMonoState();
    modWheelValues.fill(0);
}

void VoiceManagedSynthesiser::updateVoiceAllocation() noexcept
{
    const int activeLimit = mode == Mode::poly ? configuredVoiceCount : stackSize();
    // Balanced L/R stereo/detune offsets for polyphonic voices (voice 0 stays dead centre)
    static constexpr std::array<float, maxVoices> polySpreads {
         0.00f, -0.55f,  0.55f, -0.95f,  0.95f, -0.30f,  0.30f, -0.78f,
         0.78f, -0.18f,  0.18f, -0.66f,  0.66f, -0.44f,  0.44f, -0.88f
    };

    for (int index = 0; index < getNumVoices(); ++index)
        if (auto* voice = dynamic_cast<SynthVoice*>(getVoice(index)))
        {
            const bool shouldAllocate = index < activeLimit;
            if (isUnisonMode())
                voice->setUnisonPosition(index, stackSize());
            else if (mode == Mode::poly)
                voice->setPolySpread(polySpreads[(size_t) (index % maxVoices)]);
            else
                voice->setUnisonPosition(0, 1);

            if (! shouldAllocate && voice->isVoiceActive())
                voice->stopNote(0.0f, false);

            voice->setAllocationEnabled(shouldAllocate);
        }
}

void VoiceManagedSynthesiser::setConfiguration(int modeValue, int voiceCount, int priorityValue)
{
    const auto newMode = static_cast<Mode>(juce::jlimit(0, 4, modeValue));
    const auto newPriority = static_cast<Priority>(juce::jlimit(0, 2, priorityValue));
    const int newVoiceCount = juce::jlimit(1, maxVoices, voiceCount);
    const bool modeChanged = newMode != mode;
    const bool priorityChanged = newPriority != priority;

    if (modeChanged)
    {
        allNotesOff(0, false);
        resetMonoState();
    }

    mode = newMode;
    priority = newPriority;
    configuredVoiceCount = newVoiceCount;
    updateVoiceAllocation();

    if (!modeChanged && priorityChanged && mode != Mode::poly)
        updateSelectedMonoNote(false, 0.0f);
}

void VoiceManagedSynthesiser::noteOn(int midiChannel, int midiNoteNumber, float velocity)
{
    if (mode != Mode::poly)
    {
        handleMonoNoteOn(juce::MidiMessage::noteOn(midiChannel, midiNoteNumber, velocity));
        return;
    }

    bool hasActiveVoice = false;
    for (int index = 0; index < getNumVoices(); ++index)
        if (const auto* voice = getVoice(index); voice != nullptr && voice->isVoiceActive())
        {
            hasActiveVoice = true;
            break;
        }

    const float glideStartFrequency = hasActiveVoice ? lastTriggeredFrequencyHz : 0.0f;
    for (int index = 0; index < getNumVoices(); ++index)
        if (auto* voice = dynamic_cast<SynthVoice*>(getVoice(index)))
            voice->setPendingGlideStartFrequency(glideStartFrequency);

    juce::Synthesiser::noteOn(midiChannel, midiNoteNumber, velocity);
    lastTriggeredFrequencyHz = juce::MidiMessage::getMidiNoteInHertz(midiNoteNumber);

    for (int index = 0; index < getNumVoices(); ++index)
        if (auto* voice = dynamic_cast<SynthVoice*>(getVoice(index)))
            voice->setPendingGlideStartFrequency(0.0f);

    const int wheelValue = modWheelValues[(size_t) juce::jlimit(0, 15, midiChannel - 1)];

    for (int index = 0; index < getNumVoices(); ++index)
    {
        auto* voice = getVoice(index);

        if (voice != nullptr
            && voice->getCurrentlyPlayingNote() == midiNoteNumber
            && voice->isPlayingChannel(midiChannel)
            && voice->isKeyDown())
        {
            voice->controllerMoved(1, wheelValue);
        }
    }
}

void VoiceManagedSynthesiser::handleMidiEvent(const juce::MidiMessage& message)
{
    const int channel = juce::jlimit(1, 16, message.getChannel());

    if (message.isController() && message.getControllerNumber() == 1)
        modWheelValues[(size_t) (channel - 1)] = juce::jlimit(0, 127, message.getControllerValue());

    if (message.isAllSoundOff())
    {
        for (int index = 0; index < getNumVoices(); ++index)
            if (auto* voice = getVoice(index);
                voice != nullptr && voice->isPlayingChannel(channel))
                voice->stopNote(0.0f, false);

        handleSustainPedal(channel, false);

        if (mode == Mode::poly)
            return;

        const int firstSlot = (channel - 1) * 128;

        for (int note = 0; note < 128; ++note)
            heldNotes[(size_t) (firstSlot + note)] = {};

        const bool stoppedActiveChannel = activeMonoNote >= 0 && activeMonoChannel == channel;

        if (stoppedActiveChannel)
        {
            activeMonoNote = -1;
            activeMonoChannel = 1;
            updateSelectedMonoNote(false, 0.0f);
        }

        return;
    }

    if (mode == Mode::poly)
    {
        juce::Synthesiser::handleMidiEvent(message);
        return;
    }

    if (message.isNoteOn())
    {
        handleMonoNoteOn(message);
        return;
    }

    if (message.isNoteOff())
    {
        handleMonoNoteOff(message);
        return;
    }

    if (message.isAllNotesOff())
    {
        const int firstSlot = (channel - 1) * 128;

        for (int note = 0; note < 128; ++note)
            heldNotes[(size_t) (firstSlot + note)] = {};

        sustainDown[(size_t) (channel - 1)] = false;
        const bool stoppedActiveChannel = activeMonoNote >= 0 && activeMonoChannel == channel;
        juce::Synthesiser::handleMidiEvent(message);

        if (stoppedActiveChannel)
        {
            activeMonoNote = -1;
            activeMonoChannel = 1;
            updateSelectedMonoNote(false, 0.0f);
        }

        return;
    }

    juce::Synthesiser::handleMidiEvent(message);
}

void VoiceManagedSynthesiser::handleMonoNoteOn(const juce::MidiMessage& message)
{
    auto& held = heldNotes[(size_t) noteSlot(message.getChannel(), message.getNoteNumber())];
    held.pressCount = (uint16_t) juce::jmin<int>((int) held.pressCount + 1, 65535);
    held.sustained = false;
    held.velocity = message.getFloatVelocity();
    held.order = ++noteOrderCounter;

    const bool retriggerSameNote = (mode == Mode::mono || mode == Mode::unison)
        && activeMonoNote == message.getNoteNumber()
        && activeMonoChannel == message.getChannel();
    updateSelectedMonoNote(retriggerSameNote, 0.0f);
}

void VoiceManagedSynthesiser::handleMonoNoteOff(const juce::MidiMessage& message)
{
    auto& held = heldNotes[(size_t) noteSlot(message.getChannel(), message.getNoteNumber())];

    if (held.pressCount > 0)
        --held.pressCount;

    if (held.pressCount == 0)
    {
        if (sustainDown[(size_t) juce::jlimit(0, 15, message.getChannel() - 1)])
            held.sustained = true;
        else
            held = {};
    }

    updateSelectedMonoNote(false, message.getFloatVelocity());
}

void VoiceManagedSynthesiser::handleSustainPedal(int channel, bool isDown)
{
    juce::Synthesiser::handleSustainPedal(channel, isDown);
    const int channelIndex = juce::jlimit(0, 15, channel - 1);
    sustainDown[(size_t) channelIndex] = isDown;

    if (!isDown)
    {
        const int firstSlot = channelIndex * 128;

        for (int note = 0; note < 128; ++note)
        {
            auto& held = heldNotes[(size_t) (firstSlot + note)];

            if (held.pressCount == 0 && held.sustained)
                held = {};
        }

        updateSelectedMonoNote(false, 0.0f);
    }
}

VoiceManagedSynthesiser::SelectedNote VoiceManagedSynthesiser::selectHeldNote() const noexcept
{
    SelectedNote selected;

    for (int slot = 0; slot < (int) heldNotes.size(); ++slot)
    {
        const auto& held = heldNotes[(size_t) slot];

        if (!held.isHeld())
            continue;

        SelectedNote candidate;
        candidate.note = slot % 128;
        candidate.channel = slot / 128 + 1;
        candidate.velocity = held.velocity;
        candidate.order = held.order;

        bool shouldSelect = !selected.isValid();

        if (!shouldSelect && priority == Priority::last)
            shouldSelect = candidate.order > selected.order;
        else if (!shouldSelect && priority == Priority::low)
            shouldSelect = candidate.note < selected.note
                || (candidate.note == selected.note && candidate.order > selected.order);
        else if (!shouldSelect && priority == Priority::high)
            shouldSelect = candidate.note > selected.note
                || (candidate.note == selected.note && candidate.order > selected.order);

        if (shouldSelect)
            selected = candidate;
    }

    return selected;
}

void VoiceManagedSynthesiser::updateSelectedMonoNote(bool forceRetrigger, float releaseVelocity)
{
    const auto selected = selectHeldNote();

    if (!selected.isValid())
    {
        releaseActiveMonoNote(releaseVelocity);
        return;
    }

    const bool sameNote = selected.note == activeMonoNote && selected.channel == activeMonoChannel;

    if (sameNote && !forceRetrigger)
        return;

    SynthVoice::StartBehaviour behaviour = SynthVoice::StartBehaviour::fresh;

    if (activeMonoNote >= 0)
        behaviour = isLegatoMode()
            ? SynthVoice::StartBehaviour::legatoHandover
            : SynthVoice::StartBehaviour::monoRetrigger;

    startSelectedMonoNote(selected, behaviour);
}

void VoiceManagedSynthesiser::startSelectedMonoNote(const SelectedNote& selected,
                                                    SynthVoice::StartBehaviour behaviour)
{
    juce::SynthesiserSound* selectedSound = nullptr;

    for (auto* sound : sounds)
    {
        if (sound->appliesToNote(selected.note) && sound->appliesToChannel(selected.channel))
        {
            selectedSound = sound;
            break;
        }
    }

    if (selectedSound == nullptr)
        return;

    // Mono and legato use one voice; the unison modes start the whole stack on the same note
    const int voicesToStart = juce::jmin(stackSize(), getNumVoices());
    for (int index = 0; index < voicesToStart; ++index)
        if (auto* voice = dynamic_cast<SynthVoice*>(getVoice(index)))
        {
            voice->setNextStartBehaviour(behaviour);
            // A detached note glides from the one still ringing out, as in Poly; after silence it starts on pitch
            voice->setPendingGlideStartFrequency(voice->isVoiceActive() ? voice->getCurrentFrequencyHz() : 0.0f);
            startVoice(voice, selectedSound, selected.channel, selected.note, selected.velocity);
            voice->controllerMoved(1, modWheelValues[(size_t) (selected.channel - 1)]);
        }

    activeMonoNote = selected.note;
    activeMonoChannel = selected.channel;
}

void VoiceManagedSynthesiser::releaseActiveMonoNote(float velocity)
{
    if (activeMonoNote < 0)
        return;

    juce::Synthesiser::noteOff(activeMonoChannel, activeMonoNote, velocity, true);
    activeMonoNote = -1;
    activeMonoChannel = 1;
}

//==============================================================================
SkiftAudioProcessor::SkiftAudioProcessor()
#ifndef JucePlugin_PreferredChannelConfigurations
    : AudioProcessor(BusesProperties()
#if !JucePlugin_IsMidiEffect
#if !JucePlugin_IsSynth
                         .withInput("Input", juce::AudioChannelSet::stereo(), true)
#endif
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)
#endif
                         )
#else
    : AudioProcessor()
#endif
    , apvts(*this, nullptr, "Parameters", createParams())
    , presetManager(apvts)
{
    for (auto& source : visualModulationSources)
        source.store(0.0f);

    synth.addSound(new SynthSound());

    SampleBank::registerCustomSamples(&apvts, &customSamples);   // before the voices, which look it up
    for (int i = 0; i < VoiceManagedSynthesiser::maxVoices; ++i)
        synth.addVoice(new SynthVoice(apvts));

    synth.setNoteStealingEnabled(true);
    synth.setMinimumRenderingSubdivisionSize(1, true);

    // Initialize a bass-focused default patch.
    if (auto *p = apvts.getParameter("OSC1_ENABLE"))
        p->setValueNotifyingHost(1.0f);

    if (auto *p = dynamic_cast<juce::AudioParameterInt *>(apvts.getParameter("OSC1TYPE")))
        p->setValueNotifyingHost(p->convertTo0to1(1));

    if (auto *p = dynamic_cast<juce::AudioParameterChoice *>(apvts.getParameter("OSC1_WAVETYPE")))
        p->setValueNotifyingHost(p->convertTo0to1(1));

    if (auto *p = apvts.getParameter("OSC1_FILTER_ENABLE"))
        p->setValueNotifyingHost(1.0f);

    if (auto *p = apvts.getParameter("OSC2_ENABLE"))
        p->setValueNotifyingHost(1.0f);

    if (auto *p = dynamic_cast<juce::AudioParameterInt *>(apvts.getParameter("OSC2TYPE")))
        p->setValueNotifyingHost(p->convertTo0to1(1));

    if (auto *p = dynamic_cast<juce::AudioParameterChoice *>(apvts.getParameter("OSC2_WAVETYPE")))
        p->setValueNotifyingHost(p->convertTo0to1(0));

    if (auto *p = dynamic_cast<juce::AudioParameterFloat *>(apvts.getParameter("OSC2_PITCH")))
        p->setValueNotifyingHost(p->convertTo0to1(-12.0f));

    if (auto *p = dynamic_cast<juce::AudioParameterFloat *>(apvts.getParameter("OSC2_FINE")))
        p->setValueNotifyingHost(p->convertTo0to1(0.0f));

    if (auto *p = apvts.getParameter("OSC2_FILTER_ENABLE"))
        p->setValueNotifyingHost(1.0f);

    if (auto *p = dynamic_cast<juce::AudioParameterInt *>(apvts.getParameter("OSC3TYPE")))
        p->setValueNotifyingHost(p->convertTo0to1(3));

    cacheSequencerParameters();
    cacheFxBankBParameters();

    const auto defaultState = apvts.copyState();
    // fxSeqPreset / seqPattern: an FX-Sequencer preset (GlitchStepEngine::getPreset) or a step sequencer
    // pattern (ArpSeqPresets::seqPresets) the sound is built around; values listed in `values` still win.
    const auto makeFactoryPreset = [this, &defaultState](
                                       juce::String id,
                                       juce::String name,
                                       const std::vector<std::pair<const char*, float>>& values,
                                       int fxSeqPreset = -1,
                                       int seqPattern = -1)
    {
        auto state = defaultState.createCopy();

        for (const auto& [parameterId, value] : values)
            if (auto parameterState = state.getChildWithProperty("id", parameterId);
                parameterState.isValid())
                if (const auto* parameter = apvts.getParameter(parameterId))
                    parameterState.setProperty(
                        "value", parameter->getNormalisableRange().snapToLegalValue(value), nullptr);

        // ---- V2.8 voicing pass ---------------------------------------------------------------
        // Every factory preset is brought up to this version: envelope shapes, stereo width,
        // delay / reverb / distortion shaping and the FX-Sequencer lanes are voiced per sound type.
        // A value the preset sets explicitly above is never overridden.
        const auto read = [&state](const char* parameterId)
        {
            const auto child = state.getChildWithProperty("id", parameterId);
            return child.isValid() ? (float) child.getProperty("value") : 0.0f;
        };
        const auto isExplicit = [&values](const juce::String& parameterId)
        {
            for (const auto& entry : values)
                if (parameterId == entry.first)
                    return true;
            return false;
        };
        const auto voice = [this, &state, &isExplicit](const juce::String& parameterId, float value)
        {
            if (isExplicit(parameterId))
                return;
            if (auto parameterState = state.getChildWithProperty("id", parameterId); parameterState.isValid())
                if (const auto* parameter = apvts.getParameter(parameterId))
                    parameterState.setProperty(
                        "value", parameter->getNormalisableRange().snapToLegalValue(value), nullptr);
        };

        const auto lowerName = name.toLowerCase();
        const auto nameHas = [&lowerName](std::initializer_list<const char*> words)
        {
            for (const auto* word : words)
                if (lowerName.contains(word))
                    return true;
            return false;
        };

        const bool isBass  = id.contains(".bass.") || nameHas({ "bass", "sub", "knorr", "squelch", "acid", "reese", "stomp" });
        const bool isPad   = ! isBass && (read("AMP_ATTACK") >= 0.15f || nameHas({ "pad", "choir", "bloom", "swarm", "riser" }));
        const bool isPluck = ! isBass && ! isPad
                          && (nameHas({ "pluck", "glass", "arp", "pulse", "chirp" }) || read("AMP_SUSTAIN") < 0.3f);

        // Envelopes: Digital segment shapes throughout; the curve amount follows the sound type
        if (isBass)
        {
            voice("AMP_ENV_MODE", 0.0f);  voice("AMP_ENV_CURVE", 0.30f);
            voice("FILT_ENV_MODE", 0.0f); voice("FILT_ENV_CURVE", 0.50f);
            voice("MOD_ENV_MODE", 0.0f);  voice("MOD_ENV_CURVE", 0.45f);
        }
        else if (isPad)
        {
            voice("AMP_ENV_MODE", 0.0f);  voice("AMP_ENV_CURVE", -0.35f);
            voice("FILT_ENV_MODE", 0.0f); voice("FILT_ENV_CURVE", -0.30f);
            voice("MOD_ENV_MODE", 0.0f);  voice("MOD_ENV_CURVE", -0.20f);
        }
        else if (isPluck)
        {
            voice("AMP_ENV_MODE", 0.0f);  voice("AMP_ENV_CURVE", 0.45f);
            voice("FILT_ENV_MODE", 0.0f); voice("FILT_ENV_CURVE", 0.60f);
            voice("MOD_ENV_MODE", 0.0f);  voice("MOD_ENV_CURVE", 0.40f);
        }
        else
        {
            voice("AMP_ENV_MODE", 0.0f);  voice("AMP_ENV_CURVE", 0.15f);
            voice("FILT_ENV_MODE", 0.0f); voice("FILT_ENV_CURVE", 0.30f);
            voice("MOD_ENV_MODE", 0.0f);  voice("MOD_ENV_CURVE", 0.20f);
        }

        // Dual-filter routing & Filter 2 voicing are handled in the V3.16 pass once all preset flags are known.

        // Master width: basses stay close to mono, pads open up
        voice("MASTER_WIDTH", isBass ? 0.85f : (isPad ? 1.30f : (isPluck ? 1.15f : 1.05f)));

        if (read("FX_DELAY_ENABLE") >= 0.5f)
        {
            voice("FX_DELAY_STEREO", isPad ? 0.30f : (isBass ? 0.08f : 0.16f));
            voice("FX_DELAY_WIDE",   isBass ? 1.10f : 1.35f);
            voice("FX_DELAY_DETUNE", isPad ? 0.28f : 0.10f);
            voice("FX_DELAY_LOCUT",  isBass ? 240.0f : 150.0f);
            voice("FX_DELAY_HICUT",  isBass ? 4500.0f : (isPad ? 5200.0f : 7200.0f));
        }

        if (read("FX_REVERB_ENABLE") >= 0.5f)
        {
            voice("FX_REVERB_PREDELAY", isBass ? 12.0f : (isPad ? 46.0f : (isPluck ? 28.0f : 22.0f)));
            voice("FX_REVERB_LOCUT",    isBass ? 280.0f : 170.0f);
            voice("FX_REVERB_HICUT",    isPad ? 8500.0f : 11000.0f);
            voice("FX_REVERB_MOD",      isPad ? 0.35f : 0.12f);
        }

        if (read("FX_DIST_ENABLE") >= 0.5f)
        {
            voice("FX_DIST_TONE",  isBass ? 0.62f : 0.80f);
            voice("FX_DIST_LOCUT", isBass ? 20.0f : 90.0f);
            voice("FX_DIST_BIAS",  isBass ? 0.18f : 0.08f);
        }

        if (read("GLITCH_ENABLE") >= 0.5f)
        {
            // Clean FX-SEQ voicing (accent & crush retired; smooth stereo trance gate defaults)
            voice("GLITCH_ACCENT", 0.0f);
            voice("GLITCH_CRUSH", 0.0f);
            voice("GLITCH_GATE_LEN", 0.68f);
            voice("GLITCH_GATE_SMOOTH", 0.24f);
            voice("GLITCH_SOFT", 0.20f);
            voice("GLITCH_BEND", 3.0f);
            voice("GLITCH_REV_PREDELAY", 22.0f);
            voice("GLITCH_REV_LOCUT", 190.0f);
            voice("GLITCH_REV_WIDTH", 1.25f);
            for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
            {
                const auto n = juce::String(step);
                voice("GLITCH_ACCENT_STEP_" + n, 0.0f);
                voice("GLITCH_TIME_STEP_" + n, step == 7 ? 0.3f : (step == 15 ? 0.6f : 0.0f));
            }
            voice("GLITCH_BEND_STEP_11", -0.6f);
            voice("GLITCH_HOLD_STEP_14", 0.8f);
        }

        const auto setValue = [this, &state](const juce::String& parameterId, float value)
        {
            const auto* parameter = apvts.getParameter(parameterId);
            if (parameter == nullptr)
                return;
            auto parameterState = state.getChildWithProperty("id", parameterId);
            if (! parameterState.isValid())
            {
                parameterState = juce::ValueTree("PARAM");
                parameterState.setProperty("id", parameterId, nullptr);
                state.appendChild(parameterState, nullptr);
            }
            parameterState.setProperty("value", parameter->getNormalisableRange().snapToLegalValue(value), nullptr);
        };

        // A sound built around a sequence: the FX-Seq preset and / or step pattern replace the lane voicing
        // above; the values the preset lists itself are written again after them, so they still win.
        if (fxSeqPreset >= 0 || seqPattern >= 0)
        {
            if (juce::isPositiveAndBelow(fxSeqPreset, GlitchStepEngine::numPresets))
            {
                setValue("GLITCH_ENABLE", 1.0f);
                GlitchStepEngine::forEachParamValue(GlitchStepEngine::getPreset(fxSeqPreset), setValue);
            }
            if (juce::isPositiveAndBelow(seqPattern, (int) ArpSeqPresets::seqPresets.size()))
            {
                setValue("ARPSEQ_ON", 1.0f);
                ArpSeqPresets::applySeqPreset(ArpSeqPresets::seqPresets[(size_t) seqPattern], setValue);
                setValue("ARP_GATE", ArpSeqPresets::seqPresets[(size_t) seqPattern].gate); // as when the two shared it
            }
            for (const auto& [parameterId, value] : values)
                setValue(parameterId, value);
        }

        // ---- V3.16 pass: the current feature set ---------------------------------------------------------
        // Old fixed modulation depths become visible matrix routes and every route states its polarity.
        // Each macro without a route gets a job that suits the sound: 1 tone (centred, so the patch sounds
        // as before at half way), 2 character, 3 envelope / motion, 4 space or length. Velocity reaches
        // the filter, leads get the mod wheel on the filter, basses are mono below 120 Hz, delay and chorus
        // use the mode that fits the sound, and a switched-on effect without a rack slot gets one.
        // Values and routes the preset sets itself are never overridden.
        {
            using Src = ModulationMatrix::Source;
            using Polarity = ModulationMatrix::RoutePolarity;
            state = ModulationMatrix::withBuiltInModulationAsRoutes(state);

            const auto sourceOf = [&read](int route)
            {
                return juce::roundToInt(read(ModulationMatrix::sourceParameterIds[(size_t) route]));
            };
            const auto hasSource = [&sourceOf](Src source)
            {
                for (int route = 0; route < ModulationMatrix::routeCount; ++route)
                    if (sourceOf(route) == (int) source)
                        return true;
                return false;
            };
            const auto addRoute = [&](Src source, const char* parameterId, float amount, Polarity polarity)
            {
                const int destination = ModulationMatrix::destinationForParameterId(parameterId);
                if (destination < 0 || std::abs(amount) < 0.005f)
                    return false;
                for (int route = 0; route < ModulationMatrix::routeCount; ++route)
                {
                    if (sourceOf(route) != (int) Src::none)
                        continue;
                    setValue(ModulationMatrix::sourceParameterIds[(size_t) route], (float) source);
                    setValue(ModulationMatrix::destinationParameterIds[(size_t) route], (float) destination);
                    setValue(ModulationMatrix::amountParameterIds[(size_t) route], amount);
                    setValue(ModulationMatrix::polarityParameterIds[(size_t) route], (float) polarity);
                    return true;
                }
                return false;
            };
            // A UNI route that would run past the end of its knob's travel is turned round
            const auto fit = [this, &read](const char* parameterId, float amount)
            {
                if (const auto* parameter = apvts.getParameter(parameterId))
                {
                    const float position = parameter->getNormalisableRange().convertTo0to1(read(parameterId));
                    if (amount > 0.0f && position + amount > 1.0f && position > 0.5f)
                        return -juce::jmin(amount, position);
                    if (amount < 0.0f && position + amount < 0.0f && position < 0.5f)
                        return juce::jmin(-amount, 1.0f - position);
                }
                return amount;
            };
            const auto assignMacro = [&](int macro, const char* parameterId, float amount, bool centred)
            {
                const auto source = (Src) ((int) Src::macro1 + macro);
                if (hasSource(source))
                    return;
                const auto* macroId = ModulationMatrix::macroParameterIds[(size_t) macro];
                centred = centred && ! isExplicit(macroId);
                if (addRoute(source, parameterId, centred ? amount : fit(parameterId, amount),
                             centred ? Polarity::bipolar : Polarity::unipolar)
                    && ! isExplicit(macroId))
                    setValue(macroId, centred ? 0.5f : 0.0f);
            };

            const bool isAcid   = id.contains("squelch") || id.contains("knorr") || id.contains("acid")
                               || id.contains("wobble-resin") || nameHas({ "acid" });
            const bool isGlitch = read("GLITCH_ENABLE") >= 0.5f;
            const bool isSeq    = read("ARP_ENABLE") >= 0.5f || read("ARPSEQ_ON") >= 0.5f;
            const bool isArp    = read("ARP_ENABLE") >= 0.5f;
            const int voiceMode = juce::roundToInt(read("VOICE_MODE"));
            const bool isMono   = voiceMode == 1 || voiceMode == 2;
            const bool isLead   = ! isBass && ! isPad && (nameHas({ "lead" }) || (isMono && ! isPluck && ! isSeq));
            const int osc1Type  = juce::roundToInt(read("OSC1TYPE"));
            const bool isWt     = osc1Type == 4 || juce::roundToInt(read("OSC2TYPE")) == 4;

            // ---- Dual-Filter (Filter 2) Voicing Upgrade -----------------------------------------
            // Presets that did not explicitly configure Filter 2 or filter routing get musical
            // parallel or serial Filter 2 sculpting matched to the sound type, keeping the
            // fundamental strong and resonance/gain balanced.
            const bool hasExplicitFilter2 = isExplicit("FILTER2_ENABLE")
                                         || isExplicit("OSC1_FILTER2_ENABLE")
                                         || isExplicit("OSC2_FILTER2_ENABLE")
                                         || isExplicit("OSC3_FILTER2_ENABLE")
                                         || isExplicit("FILTER_ROUTING")
                                         || isExplicit("FILTER2_TYPE")
                                         || isExplicit("FILTER2_CUTOFF");
            if (! hasExplicitFilter2)
            {
                const bool osc2On = read("OSC2_ENABLE") >= 0.5f;
                const bool osc3On = read("OSC3_ENABLE") >= 0.5f;
                const int f1Type  = juce::roundToInt(read("FILTER_TYPE"));
                const unsigned h  = (unsigned) id.hashCode();

                voice("FILTER2_ENABLE", 1.0f);
                voice("OSC1_FILTER2_ENABLE", 1.0f);
                voice("OSC2_FILTER2_ENABLE", osc2On ? 1.0f : 0.0f);

                if (isAcid)
                {
                    if ((h % 2u) == 0u)
                    {
                        voice("FILTER_ROUTING", 1.0f); // F1 > F2 serial Peak bite
                        voice("FILTER2_TYPE", 7.0f);   // Peak
                        voice("FILTER2_CUTOFF", 1150.0f);
                        voice("FILTER2_RES", 2.1f);
                        voice("FILTER2_ENV_DEPTH", 0.25f);
                        voice("FILTER2_DRIVE", 6.0f);
                        voice("FILTER_MIX", 0.36f);
                        voice("FILTER2_LEVEL", -2.0f);
                    }
                    else
                    {
                        voice("FILTER_ROUTING", 0.0f); // Parallel Formant / Twin Peak layer
                        voice("FILTER2_TYPE", f1Type == 11 ? 16.0f : 11.0f);
                        voice("FILTER2_CUTOFF", 1050.0f);
                        voice("FILTER2_RES", 2.0f);
                        voice("FILTER2_FAT", 0.25f);
                        voice("FILTER2_ENV_DEPTH", 0.30f);
                        voice("FILTER_MIX", 0.32f);
                        voice("FILTER2_LEVEL", -3.0f);
                    }
                }
                else if (isBass)
                {
                    voice("FILTER_ROUTING", 0.0f); // Parallel keeps Filter 1's sub 100% solid
                    if (nameHas({ "sub", "boom", "rumble" }))
                    {
                        voice("FILTER2_TYPE", 7.0f);   // Peak upper-harmonic presence
                        voice("FILTER2_CUTOFF", 520.0f);
                        voice("FILTER2_RES", 1.6f);
                        voice("FILTER2_ENV_DEPTH", 0.20f);
                        voice("FILTER2_DRIVE", 4.0f);
                        voice("FILTER_MIX", 0.26f);
                        voice("FILTER2_LEVEL", -5.0f);
                    }
                    else
                    {
                        const int pick = (int) (h % 3u);
                        voice("FILTER2_TYPE", pick == 0 ? 18.0f : (pick == 1 ? 11.0f : 8.0f)); // Ladder BP / Formant / LP+Notch
                        voice("FILTER2_CUTOFF", pick == 0 ? 760.0f : (pick == 1 ? 880.0f : 1150.0f));
                        voice("FILTER2_RES", pick == 1 ? 2.1f : 1.9f);
                        voice("FILTER2_FAT", pick == 0 ? 0.15f : 0.25f);
                        voice("FILTER2_ENV_DEPTH", 0.30f);
                        voice("FILTER2_DRIVE", 5.0f);
                        voice("FILTER_MIX", 0.30f);
                        voice("FILTER2_LEVEL", -3.5f);
                    }
                }
                else if (isPad)
                {
                    voice("OSC3_FILTER2_ENABLE", osc3On ? 1.0f : 0.0f);
                    voice("FILTER_ROUTING", 0.0f);
                    const int pick = (int) (h % 4u);
                    const float type = (pick == 0) ? (f1Type == 11 ? 12.0f : 11.0f)
                                     : (pick == 1) ? 12.0f
                                     : (pick == 2) ? 16.0f : 2.0f; // Formant / Phaser 4P / Twin Peak / HP Clean
                    voice("FILTER2_TYPE", type);
                    voice("FILTER2_CUTOFF", pick == 3 ? 1150.0f : (pick == 2 ? 920.0f : 1100.0f));
                    voice("FILTER2_RES", pick == 3 ? 1.5f : 1.85f);
                    voice("FILTER2_FAT", pick == 2 ? 0.35f : 0.20f);
                    voice("FILTER2_ENV_DEPTH", 0.20f);
                    voice("FILTER_MIX", 0.38f);
                    voice("FILTER2_LEVEL", -3.0f);
                }
                else if (isLead)
                {
                    const bool f1IsLp = f1Type == 0 || f1Type == 3 || f1Type == 4 || f1Type == 5 || f1Type == 14;
                    if (f1IsLp && (h % 2u) == 0u)
                    {
                        voice("FILTER_ROUTING", 1.0f); // F1 > F2 serial Peak presence
                        voice("FILTER2_TYPE", 7.0f);
                        voice("FILTER2_CUTOFF", 1550.0f);
                        voice("FILTER2_RES", 2.0f);
                        voice("FILTER2_DRIVE", 4.0f);
                        voice("FILTER_MIX", 0.36f);
                        voice("FILTER2_LEVEL", -2.0f);
                    }
                    else
                    {
                        voice("FILTER_ROUTING", 0.0f);
                        const float type = (f1Type == 11) ? 5.0f : ((h % 2u) == 0u ? 11.0f : 18.0f); // Fat LP / Formant / Ladder BP
                        voice("FILTER2_TYPE", type);
                        voice("FILTER2_CUTOFF", f1Type == 11 ? 2600.0f : 1350.0f);
                        voice("FILTER2_RES", 2.0f);
                        voice("FILTER2_ENV_DEPTH", 0.24f);
                        voice("FILTER_MIX", 0.34f);
                        voice("FILTER2_LEVEL", -2.5f);
                    }
                    voice("FILTER2_KEYTRACK", 0.35f);
                }
                else if (isGlitch)
                {
                    voice("FILTER_ROUTING", 0.0f);
                    voice("FILTER2_TYPE", (h % 2u) == 0u ? 11.0f : 16.0f); // Formant / Twin Peak
                    voice("FILTER2_CUTOFF", (h % 2u) == 0u ? 1100.0f : 960.0f);
                    voice("FILTER2_RES", 2.1f);
                    voice("FILTER2_FAT", 0.28f);
                    voice("FILTER2_ENV_DEPTH", 0.24f);
                    voice("FILTER_MIX", 0.36f);
                    voice("FILTER2_LEVEL", -2.5f);
                }
                else if (isPluck || isArp || isSeq)
                {
                    voice("FILTER_ROUTING", 0.0f);
                    const int pick = (int) (h % 3u);
                    if (pick == 0 && f1Type != 9)
                    {
                        voice("FILTER2_TYPE", 9.0f); // Comb +
                        voice("FILTER2_CUTOFF", 900.0f);
                        voice("FILTER2_RES", 1.7f);
                        voice("FILTER2_KEYTRACK", 0.65f);
                    }
                    else
                    {
                        voice("FILTER2_TYPE", pick == 1 ? 18.0f : 7.0f); // Ladder BP / Peak
                        voice("FILTER2_CUTOFF", pick == 1 ? 1250.0f : 1600.0f);
                        voice("FILTER2_RES", 1.95f);
                        voice("FILTER2_ENV_DEPTH", 0.30f);
                    }
                    voice("FILTER_MIX", 0.32f);
                    voice("FILTER2_LEVEL", -3.0f);
                }
                else
                {
                    voice("FILTER_ROUTING", 0.0f);
                    voice("FILTER2_TYPE", isWt ? 12.0f : 7.0f); // Phaser 4P / Peak
                    voice("FILTER2_CUTOFF", isWt ? 1200.0f : 1500.0f);
                    voice("FILTER2_RES", 1.8f);
                    voice("FILTER_MIX", 0.32f);
                    voice("FILTER2_LEVEL", -3.0f);
                }
            }

            // Ensure Bank A resonator/grain feedback defaults are safe for FX-SEQ user rows (< 4s tail)
            voice("FX_RES_DECAY", 0.48f);
            voice("FX_GRAIN_FDBK", 0.28f);

            const bool filter1  = read("FILTER1_ENABLE") >= 0.5f;
            const char* cutoffId = filter1 ? "FILTER_CUTOFF" : "FILTER2_CUTOFF";
            const char* driveId  = filter1 ? "FILTER_DRIVE" : "FILTER2_DRIVE";
            const char* resId    = filter1 ? "FILTER_RES" : "FILTER2_RES";
            const char* envId    = filter1 ? "FILTER_ENV_DEPTH" : "FILTER2_ENV_DEPTH";

            // Macro 1: tone
            assignMacro(0, cutoffId, isPad ? 0.35f : 0.30f, true);

            // Macro 2: character
            if (isGlitch)                                         assignMacro(1, "GLITCH_CHOP", 0.35f, false);
            else if (isAcid)                                      assignMacro(1, resId, 0.30f, false);
            else if (osc1Type == 4)                               assignMacro(1, "OSC1_WT_POS", 0.40f, false);
            else if (osc1Type == 2)                               assignMacro(1, "OSC1_FMDEPTH", 0.30f, false);
            else if (isPad && read("OSC1_UNISON_VOICES") >= 0.5f) assignMacro(1, "OSC1_UNISON_DETUNE", 0.25f, false);
            else                                                  assignMacro(1, driveId, 0.35f, false);

            // Macro 3: envelope or motion
            if (isGlitch)              assignMacro(2, "GLITCH_FILTER", 0.35f, false);
            else if (isPad)            assignMacro(2, "AMP_ATTACK", 0.25f, false);
            else if (isLead && isMono) assignMacro(2, "GLIDE_TIME", 0.30f, false);
            else                       assignMacro(2, envId, read(envId) < -0.05f ? -0.30f : 0.30f, false);

            // Macro 4: space, or length for the short sounds
            if (isGlitch)                                    assignMacro(3, "GLITCH_REV_WET", 0.35f, false);
            else if (read("FX_REVERB_ENABLE") >= 0.5f)       assignMacro(3, "FX_REVERB_MIX", 0.30f, false);
            else if (read("FX_DELAY_ENABLE") >= 0.5f)        assignMacro(3, "FX_DELAY_MIX", 0.30f, false);
            else if (isPad)                                  assignMacro(3, "AMP_RELEASE", 0.25f, false);
            else if (isBass || isAcid || isPluck || isSeq)   assignMacro(3, "FILT_DECAY", 0.25f, false);
            else                                             assignMacro(3, resId, 0.30f, false);

            if (! isPad && ! hasSource(Src::velocity)
                && std::abs(read("FILTER_VEL")) < 0.01f && std::abs(read("FILTER2_VEL")) < 0.01f)
                addRoute(Src::velocity, cutoffId, 0.12f, Polarity::unipolar);
            if (isLead && ! hasSource(Src::modWheel))
                addRoute(Src::modWheel, cutoffId, 0.35f, Polarity::unipolar);

            // Every route states UNI or BI; the choice is the source's own range, so the sound does not change
            ModulationMatrix::SourceStates sourceStates;
            sourceStates.lfo1Unipolar = read("LFO_UNIPOLAR") >= 0.5f;
            sourceStates.lfo2Unipolar = read("LFO2_UNIPOLAR") >= 0.5f;
            for (int route = 0; route < ModulationMatrix::routeCount; ++route)
            {
                const auto* polarityId = ModulationMatrix::polarityParameterIds[(size_t) route];
                const int source = sourceOf(route);
                if (source == (int) Src::none || isExplicit(polarityId) || juce::roundToInt(read(polarityId)) != 0)
                    continue;
                setValue(polarityId, (float) (ModulationMatrix::sourceIsBipolar(source, sourceStates)
                                                  ? Polarity::bipolar : Polarity::unipolar));
            }

            if (isBass)
            {
                voice("MASTER_BASS_MONO", 1.0f);
                voice("MASTER_BASS_MONO_FREQ", 120.0f);
            }
            if (read("FX_DELAY_ENABLE") >= 0.5f)
            {
                if (isPad)       { voice("FX_DELAY_MODE", (float) FxChain::delayDiffuse); voice("FX_DELAY_SMEAR", 0.35f); }
                else if (isLead) { voice("FX_DELAY_MODE", (float) FxChain::delayTape); }
            }
            if (read("FX_CHORUS_ENABLE") >= 0.5f)
                voice("FX_CHORUS_MODE", isPad ? 2.0f : (isLead ? 1.0f : 0.0f));   // Ensemble / Wide / Classic

            // A switched-on effect that sits in no rack slot is never heard: it takes a slot whose effect is off
            struct EffectSwitch { int effect; const char* enableId; };
            static constexpr std::array<EffectSwitch, 19> effectSwitches {{
                { FxChain::distortion, "FX_DIST_ENABLE" }, { FxChain::chorusFx, "FX_CHORUS_ENABLE" },
                { FxChain::delayFx, "FX_DELAY_ENABLE" }, { FxChain::reverbFx, "FX_REVERB_ENABLE" },
                { FxChain::phaserFx, "FX_PHASER_ENABLE" }, { FxChain::flangerFx, "FX_FLANGER_ENABLE" },
                { FxChain::compressorFx, "FX_COMP_ENABLE" }, { FxChain::eqFx, "FX_EQ_ENABLE" },
                { FxChain::crushFx, "FX_CRUSH_ENABLE" }, { FxChain::tremoloFx, "FX_TREM_ENABLE" },
                { FxChain::filterFx, "FX_FILTER_ENABLE" }, { FxChain::tapeStopFx, "FX_TAPE_ENABLE" },
                { FxChain::stutterFx, "FX_STUTTER_ENABLE" }, { FxChain::granularFx, "FX_GRAIN_ENABLE" },
                { FxChain::ringModFx, "FX_RING_ENABLE" }, { FxChain::resonatorFx, "FX_RES_ENABLE" },
                { FxChain::pitchFx, "FX_PITCH_ENABLE" }, { FxChain::transientFx, "FX_TRANS_ENABLE" },
                { FxChain::formantFx, "FX_FORMANT_ENABLE" }
            }};
            const auto slotId = [](int slot) { return "FX_SLOT_" + juce::String(slot + 1); };
            const auto effectIsOn = [&read](int effect)
            {
                for (const auto& entry : effectSwitches)
                    if (entry.effect == effect)
                        return read(entry.enableId) >= 0.5f;
                return false;
            };
            for (const auto& entry : effectSwitches)
            {
                if (read(entry.enableId) < 0.5f)
                    continue;
                bool inRack = false;
                for (int slot = 0; slot < FxChain::numSlots && ! inRack; ++slot)
                    inRack = juce::roundToInt(read(slotId(slot).toRawUTF8())) == entry.effect;
                for (int slot = 0; slot < FxChain::numSlots && ! inRack; ++slot)
                {
                    const int held = juce::roundToInt(read(slotId(slot).toRawUTF8()));
                    if (held < FxChain::numEffects && ! effectIsOn(held))
                    {
                        setValue(slotId(slot), (float) entry.effect);
                        inRack = true;
                    }
                }
            }
        }

        // A patch with the sequencer on was voiced when it ran on the ARP's settings: it keeps them as its own,
        // unless it lists the sequencer's own value
        if (read("ARPSEQ_ON") >= 0.5f)
            for (const auto& [seqId, arpId] : ArpSeqPresets::seqOwnSettings)
            {
                bool listed = false;
                for (const auto& entry : values)
                    listed = listed || juce::String(entry.first) == seqId;
                if (! listed)
                    setValue(seqId, read(arpId));
            }

        return PresetManager::FactoryPreset { std::move(id), std::move(name), std::move(state) };
    };

    std::vector<PresetManager::FactoryPreset> factoryPresets;
    factoryPresets.reserve(196);
    // Step patterns by name, and the clock choices of ARP / SEQ by name, so the factory sounds read like the menus
    const auto seqPattern = [](const char* patternName)
    {
        for (int index = 0; index < (int) ArpSeqPresets::seqPresets.size(); ++index)
            if (juce::String(ArpSeqPresets::seqPresets[(size_t) index].name) == patternName)
                return index;
        jassertfalse;
        return -1;
    };
    const auto meter = [](const char* meterName)
    {
        for (int index = 0; index < (int) BarMeter::meters.size(); ++index)
            if (juce::String(BarMeter::meters[(size_t) index].name) == meterName)
                return (float) index;
        jassertfalse;
        return 0.0f;
    };
    const auto arpDiv = [](const char* divisionName)
    {
        for (int index = 0; index < (int) arpDivisions.size(); ++index)
            if (juce::String(arpDivisions[(size_t) index].name) == divisionName)
                return (float) index;
        jassertfalse;
        return 5.0f;
    };
    const auto seqDiv = [&arpDiv](const char* divisionName) { return arpDiv(divisionName) + 1.0f; }; // 0 is "As ARP"
    const auto restart = [](int steps)
    {
        static constexpr std::array<int, 12> counts { 0, 3, 4, 5, 6, 7, 8, 10, 12, 16, 24, 32 };
        for (int index = 0; index < (int) counts.size(); ++index)
            if (counts[(size_t) index] == steps)
                return (float) index;
        jassertfalse;
        return 0.0f;
    };
    constexpr float layer = 0.0f, followSeq = 1.0f;   // ARPSEQ_COMBINE

    factoryPresets.push_back(makeFactoryPreset(
        "factory.init-bass", "BS  Init Bass",
        {
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 2.5f },
            { "OSC1_STEREO_WIDTH", 0.18f }, { "OSC1_PHASE", 0.0f },
            { "OSC1_PHASE_RANDOM", 0.08f }, { "OSC1_SYNC_RATIO", 0.0f },
            { "OSC2_PHASE", 90.0f }, { "OSC2_PHASE_RANDOM", 0.12f },
            { "MASTER_GAIN_DB", -2.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.wide-pad", "PAD Wide Pad",
        {
            { "VOICE_COUNT", 12.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC2_WAVETYPE", 1.0f },
            { "OSC1_STEREO_WIDTH", 0.65f }, { "OSC2_STEREO_WIDTH", 0.65f },
            { "OSC1_UNISON_VOICES", 4.0f }, { "OSC2_UNISON_VOICES", 2.0f },
            { "OSC1_UNISON_DETUNE", 13.0f }, { "OSC2_UNISON_DETUNE", 8.0f },
            { "OSC1_PHASE_RANDOM", 0.7f }, { "OSC2_PHASE_RANDOM", 0.55f },
            { "OSC1_PHASE", 0.0f }, { "OSC2_PHASE", 90.0f },
            { "OSC1_SYNC_RATIO", 0.0f }, { "OSC2_SYNC_RATIO", 0.0f },
            { "OSC2_PITCH", 7.0f }, { "OSC1_LEVEL", 0.7f }, { "OSC2_LEVEL", 0.55f },
            { "FILTER_CUTOFF", 1600.0f }, { "FILTER_ENV_DEPTH", 0.18f }, { "FILTER_DRIVE", 2.0f },
            { "AMP_ATTACK", 0.45f }, { "AMP_DECAY", 1.0f }, { "AMP_SUSTAIN", 0.75f },
            { "AMP_RELEASE", 1.8f }, { "LFO_ENABLE", 1.0f }, { "LFO_RATE", 0.18f },
            { "LFO_DEPTH", 0.12f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MODE", 2.0f }, { "FX_CHORUS_MIX", 0.25f },
            { "FX_PITCH_ENABLE", 1.0f }, { "FX_PITCH_MODE", 1.0f }, { "FX_PITCH_FINE", 14.0f },
            { "FX_PITCH_DELAY", 22.0f }, { "FX_PITCH_FDBK", 0.0f }, { "FX_PITCH_MIX", 0.30f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.70f }, { "FX_REVERB_MIX", 0.20f },
            { "MASTER_GAIN_DB", -5.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.tight-pluck", "PLK Tight Pluck",
        {
            { "OSC2_WAVETYPE", 2.0f }, { "OSC2_LEVEL", 0.25f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 3.0f },
            { "OSC1_STEREO_WIDTH", 0.2f }, { "OSC1_PHASE_RANDOM", 0.1f },
            { "OSC2_PHASE", 45.0f }, { "OSC1_SYNC_RATIO", 0.0f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.3f }, { "AMP_SUSTAIN", 0.0f },
            { "AMP_RELEASE", 0.15f }, { "FILT_ATTACK", 0.002f }, { "FILT_DECAY", 0.18f },
            { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.12f }, { "FILTER_CUTOFF", 250.0f },
            { "FILTER_RES", 2.2f }, { "FILTER_ENV_DEPTH", 0.6f }, { "FILTER_DRIVE", 8.0f },
            { "FX_TRANS_ENABLE", 1.0f }, { "FX_TRANS_MODE", 2.0f }, { "FX_TRANS_ATTACK", 0.40f },
            { "FX_TRANS_SUSTAIN", -0.10f }, { "FX_TRANS_SENS", 0.55f }, { "FX_TRANS_DRIVE", 0.15f },
            { "FX_TRANS_MIX", 0.60f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_MODE", 2.0f }, { "FX_DELAY_FILTER", 2400.0f },
            { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f }, { "FX_DELAY_FEEDBACK", 0.28f },
            { "FX_DELAY_MIX", 0.12f },
            { "MASTER_GAIN_DB", 2.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.arp-pulse", "ARP Arp Pulse",
        {
            { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.3f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 4.5f },
            { "OSC1_STEREO_WIDTH", 0.32f }, { "OSC1_PHASE_RANDOM", 0.25f },
            { "OSC1_SYNC_RATIO", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 5.0f },
            { "ARP_GATE", 0.45f }, { "ARP_OCTAVES", 2.0f }, { "ARP_PATTERN", 2.0f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.16f }, { "AMP_SUSTAIN", 0.35f },
            { "AMP_RELEASE", 0.08f },
            { "MASTER_GAIN_DB", -2.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.fm-glass", "KEY FM Glass",
        {
            { "OSC1TYPE", 2.0f }, { "OSC1_FMFREQ", 220.0f },
            { "OSC1_FMDEPTH", 300.0f }, { "OSC1_LEVEL", 0.92f }, { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 2.0f }, { "OSC1_UNISON_VOICES", 4.0f }, { "OSC1_UNISON_DETUNE", 7.0f },
            { "OSC1_STEREO_WIDTH", 0.8f }, { "OSC1_PHASE_RANDOM", 1.0f },
            { "FILTER_CUTOFF", 160.0f }, { "FILTER_DRIVE", 3.0f }, { "AMP_ATTACK", 0.008f },
            { "AMP_DECAY", 0.7f }, { "AMP_SUSTAIN", 0.48f }, { "AMP_RELEASE", 1.8f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.55f }, { "FX_REVERB_MIX", 0.18f },
            { "MASTER_GAIN_DB", 4.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.mono-lead", "LD  Mono Lead",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 120.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", 7.0f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 7.0f },
            { "OSC1_STEREO_WIDTH", 0.55f }, { "OSC1_PHASE_RANDOM", 0.2f },
            { "OSC1_SYNC_RATIO", 1.0f }, { "OSC2_PHASE", 90.0f },
            { "OSC1_LEVEL", 0.75f }, { "OSC2_LEVEL", 0.38f }, { "FILTER_CUTOFF", 1100.0f },
            { "FILTER_RES", 2.0f }, { "FILTER_ENV_DEPTH", 0.3f }, { "AMP_ATTACK", 0.006f },
            { "AMP_RELEASE", 0.22f }, { "MOD_WHEEL_DEPTH", 0.65f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f },
            { "FX_DELAY_FEEDBACK", 0.30f }, { "FX_DELAY_MIX", 0.14f },
            { "MASTER_GAIN_DB", -1.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.macro-motion", "FX  Macro Motion",
        {
            { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.5f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", 7.0f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 5.0f },
            { "OSC1_STEREO_WIDTH", 0.45f }, { "OSC1_PHASE_RANDOM", 0.35f },
            { "OSC2_UNISON_VOICES", 2.0f }, { "OSC2_UNISON_DETUNE", 4.0f },
            { "OSC2_STEREO_WIDTH", 0.35f }, { "OSC2_PHASE", 90.0f },
            { "FILTER_TYPE", 1.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 900.0f },
            { "FILTER_RES", 1.8f }, { "AMP_ATTACK", 0.03f }, { "AMP_RELEASE", 0.65f },
            { "MACRO_1", 0.25f }, { "MACRO_2", 0.5f },
            { "MACRO_3", 0.4f }, { "MACRO_4", 0.2f },
            { "MOD_MATRIX_1_SOURCE", 7.0f }, { "MOD_MATRIX_1_DESTINATION", 1.0f },
            { "MOD_MATRIX_1_AMOUNT", 0.8f },
            { "MOD_MATRIX_2_SOURCE", 8.0f }, { "MOD_MATRIX_2_DESTINATION", 0.0f },
            { "MOD_MATRIX_2_AMOUNT", 0.2f }, { "MOD_MATRIX_2_POLARITY", 2.0f },   // BI: Macro 2 in the middle = in tune
            { "MOD_MATRIX_3_SOURCE", 9.0f }, { "MOD_MATRIX_3_DESTINATION", 2.0f },
            { "MOD_MATRIX_3_AMOUNT", 0.35f },
            { "MOD_MATRIX_4_SOURCE", 10.0f }, { "MOD_MATRIX_4_DESTINATION", 5.0f },
            { "MOD_MATRIX_4_AMOUNT", 0.5f },
            { "MASTER_GAIN_DB", 6.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.acid-squelch", "AC  Acid Squelch",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 55.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.82f },
            { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.28f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 2.5f },
            { "OSC1_STEREO_WIDTH", 0.18f }, { "OSC1_PHASE_RANDOM", 0.05f },
            { "OSC1_SYNC_RATIO", 1.0f }, { "OSC2_PHASE", 90.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 180.0f },
            { "FILTER_RES", 6.2f }, { "FILTER_ENV_DEPTH", 0.92f }, { "FILTER_DRIVE", 14.0f },
            { "FILTER_KEYTRACK", 0.2f }, { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.22f },
            { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.08f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.11f }, { "MOD_SUSTAIN", 0.0f },
            { "MOD_RELEASE", 0.06f }, { "MOD_ENV_PITCH_DEPTH", 7.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 1.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 6.0f }, { "LFO_DEPTH", 0.28f },
            { "FX_FORMANT_ENABLE", 1.0f }, { "FX_FORMANT_MODE", 4.0f }, { "FX_FORMANT_VOWEL", 0.35f },
            { "FX_FORMANT_RES", 0.55f }, { "FX_FORMANT_ENV", 0.55f }, { "FX_FORMANT_MIX", 0.36f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.28f }, { "AMP_SUSTAIN", 0.45f },
            { "AMP_RELEASE", 0.1f }, { "MASTER_GAIN_DB", -2.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.rubber-knorr", "AC  Rubber Knorr",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 90.0f },
            { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.38f }, { "OSC1_LEVEL", 0.78f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.35f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 4.0f },
            { "OSC1_STEREO_WIDTH", 0.32f }, { "OSC1_PHASE_RANDOM", 0.18f },
            { "OSC1_SYNC_RATIO", 1.0f }, { "OSC2_PHASE", 180.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 260.0f },
            { "FILTER_RES", 4.8f }, { "FILTER_ENV_DEPTH", 0.7f }, { "FILTER_DRIVE", 18.0f },
            { "FILTER_KEYTRACK", 0.45f }, { "FILT_ATTACK", 0.006f }, { "FILT_DECAY", 0.45f },
            { "FILT_SUSTAIN", 0.05f }, { "FILT_RELEASE", 0.18f },
            { "MOD_ATTACK", 0.002f }, { "MOD_DECAY", 0.32f }, { "MOD_SUSTAIN", 0.0f },
            { "MOD_RELEASE", 0.12f }, { "MOD_ENV_PITCH_DEPTH", -8.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 1.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 4.0f }, { "LFO_DEPTH", 0.45f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 0.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 5.0f }, { "LFO2_DEPTH", 0.2f },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.38f }, { "AMP_SUSTAIN", 0.52f },
            { "AMP_RELEASE", 0.16f }, { "MASTER_GAIN_DB", -6.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.acid-chirp", "AC  Acid Chirp",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f }, { "OSC2_ENABLE", 0.0f },
            { "OSC1_WAVETYPE", 2.0f }, { "OSC1_LEVEL", 0.9f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 3.0f },
            { "OSC1_STEREO_WIDTH", 0.22f }, { "OSC1_PHASE_RANDOM", 0.05f },
            { "OSC1_SYNC_RATIO", 1.0f },
            { "FILTER_TYPE", 1.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 500.0f },
            { "FILTER_RES", 7.0f }, { "FILTER_ENV_DEPTH", 0.88f }, { "FILTER_DRIVE", 12.0f },
            { "FILTER_KEYTRACK", 0.15f }, { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.095f },
            { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.05f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.07f }, { "MOD_SUSTAIN", 0.0f },
            { "MOD_RELEASE", 0.04f }, { "MOD_ENV_PITCH_DEPTH", 24.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 1.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 5.0f }, { "LFO_DEPTH", 0.16f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.18f }, { "AMP_SUSTAIN", 0.0f },
            { "AMP_RELEASE", 0.06f }, { "MASTER_GAIN_DB", 2.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.negative-squelch", "AC  Negative Squelch",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 72.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.82f }, { "OSC2_ENABLE", 0.0f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 3.5f },
            { "OSC1_STEREO_WIDTH", 0.25f }, { "OSC1_PHASE_RANDOM", 0.12f },
            { "OSC1_SYNC_RATIO", 1.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 520.0f },
            { "FILTER_RES", 5.5f }, { "FILTER_ENV_DEPTH", -0.65f }, { "FILTER_DRIVE", 16.0f },
            { "FILTER2_TYPE", 1.0f }, { "FILTER2_SLOPE", 1.0f },
            { "FILTER2_CUTOFF", 1800.0f }, { "FILTER2_RES", 3.5f }, { "FILTER_ROUTING", 1.0f },
            { "FILTER2_ENV_DEPTH", -0.65f }, { "FILTER2_DRIVE", 16.0f },
            { "FILT_ATTACK", 0.002f }, { "FILT_DECAY", 0.3f }, { "FILT_SUSTAIN", 0.05f },
            { "FILT_RELEASE", 0.12f }, { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.2f },
            { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.08f }, { "MOD_ENV_PITCH_DEPTH", -3.0f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 1.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 3.0f }, { "LFO2_DEPTH", 0.3f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.34f }, { "AMP_SUSTAIN", 0.38f },
            { "AMP_RELEASE", 0.14f }, { "MASTER_GAIN_DB", 1.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.wobble-resin", "BS  Wobble Resin",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.46f }, { "OSC1_LEVEL", 0.72f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", 7.0f }, { "OSC2_LEVEL", 0.3f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 6.0f },
            { "OSC1_STEREO_WIDTH", 0.5f }, { "OSC1_PHASE_RANDOM", 0.3f },
            { "OSC1_SYNC_RATIO", 1.0f }, { "OSC2_UNISON_VOICES", 2.0f },
            { "OSC2_UNISON_DETUNE", 3.0f }, { "OSC2_STEREO_WIDTH", 0.25f },
            { "OSC2_PHASE", 90.0f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "FILTER_ROUTING", 0.0f }, { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f },
            { "FILTER_CUTOFF", 340.0f }, { "FILTER_RES", 4.2f },
            { "FILTER2_TYPE", 1.0f }, { "FILTER2_SLOPE", 0.0f },
            { "FILTER2_CUTOFF", 1050.0f }, { "FILTER2_RES", 5.2f },
            { "FILTER_ENV_DEPTH", 0.72f }, { "FILTER_DRIVE", 14.0f },
            { "FILT_ATTACK", 0.008f }, { "FILT_DECAY", 0.5f }, { "FILT_SUSTAIN", 0.12f },
            { "FILT_RELEASE", 0.22f }, { "MOD_ATTACK", 0.003f }, { "MOD_DECAY", 0.26f },
            { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.1f }, { "MOD_ENV_PITCH_DEPTH", 5.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 1.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 5.0f }, { "LFO_DEPTH", 0.75f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 0.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 4.0f }, { "LFO2_DEPTH", 0.6f },
            { "AMP_ATTACK", 0.004f }, { "AMP_DECAY", 0.55f }, { "AMP_SUSTAIN", 0.62f },
            { "AMP_RELEASE", 0.28f }, { "MASTER_GAIN_DB", -8.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.sub-knorr", "BS  Sub Knorr",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 110.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.65f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.6f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 2.0f },
            { "OSC1_STEREO_WIDTH", 0.15f }, { "OSC1_PHASE_RANDOM", 0.05f },
            { "OSC2_PHASE", 90.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 120.0f },
            { "FILTER_RES", 5.0f }, { "FILTER_ENV_DEPTH", 0.55f }, { "FILTER_DRIVE", 20.0f },
            { "FILTER_KEYTRACK", 0.3f }, { "FILT_ATTACK", 0.004f }, { "FILT_DECAY", 0.38f },
            { "FILT_SUSTAIN", 0.08f }, { "FILT_RELEASE", 0.2f },
            { "MOD_ATTACK", 0.002f }, { "MOD_DECAY", 0.24f }, { "MOD_SUSTAIN", 0.0f },
            { "MOD_RELEASE", 0.12f }, { "MOD_ENV_PITCH_DEPTH", -5.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 1.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 2.0f }, { "LFO_DEPTH", 0.35f },
            { "AMP_ATTACK", 0.004f }, { "AMP_DECAY", 0.42f }, { "AMP_SUSTAIN", 0.68f },
            { "AMP_RELEASE", 0.24f }, { "MASTER_GAIN_DB", -7.0f }
        }));

    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.abyss-reactor", "BS  Abyss Reactor",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 85.0f },
            { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.72f },
            { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 4.0f },
            { "OSC1_STEREO_WIDTH", 0.28f }, { "OSC1_PHASE_RANDOM", 0.08f },
            { "OSC1_SYNC_RATIO", 2.0f },
            { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f },
            { "OSC2_LEVEL", 0.62f }, { "OSC2_PHASE", 90.0f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_LEVEL", 0.045f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "OSC3_FILTER2_ENABLE", 1.0f }, { "FILTER_ROUTING", 1.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 115.0f },
            { "FILTER_RES", 5.8f }, { "FILTER_ENV_DEPTH", 0.72f }, { "FILTER_DRIVE", 22.0f },
            { "FILTER_KEYTRACK", 0.25f }, { "FILTER_FAT", 0.35f }, { "FILTER2_TYPE", 1.0f },
            { "FILTER2_SLOPE", 0.0f }, { "FILTER2_CUTOFF", 720.0f }, { "FILTER2_RES", 4.5f },
            { "FILTER2_ENV_DEPTH", 0.55f }, { "FILTER2_DRIVE", 12.0f },
            { "FILT_ATTACK", 0.003f }, { "FILT_DECAY", 0.42f }, { "FILT_SUSTAIN", 0.08f },
            { "FILT_RELEASE", 0.2f }, { "MOD_ATTACK", 0.002f }, { "MOD_DECAY", 0.25f },
            { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.12f },
            { "MOD_ENV_PITCH_DEPTH", -1.25f }, { "LFO_ENABLE", 1.0f },
            { "LFO_TARGET", 0.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 5.0f },
            { "LFO_DEPTH", 0.42f }, { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 1.0f },
            { "LFO2_SYNC", 1.0f }, { "LFO2_DIVISION", 2.0f }, { "LFO2_DEPTH", 0.06f },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.34f }, { "AMP_SUSTAIN", 0.72f },
            { "AMP_RELEASE", 0.22f }, { "MASTER_GAIN_DB", -2.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.black-helix", "LD  Black Helix",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 135.0f },
            { "PITCH_BEND_RANGE", 12.0f }, { "OSC1TYPE", 2.0f },
            { "OSC1_WAVETYPE", 0.0f }, { "OSC1_FMFREQ", 330.0f }, { "OSC1_FMDEPTH", 420.0f },
            { "OSC1_LEVEL", 0.68f }, { "OSC1_UNISON_VOICES", 2.0f },
            { "OSC1_UNISON_DETUNE", 6.0f }, { "OSC1_STEREO_WIDTH", 0.58f },
            { "OSC1_PHASE_RANDOM", 0.22f }, { "OSC2TYPE", 1.0f },
            { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PWM_WIDTH", 0.36f }, { "OSC2_PITCH", 7.0f },
            { "OSC2_LEVEL", 0.34f }, { "OSC2_UNISON_VOICES", 1.0f },
            { "OSC2_UNISON_DETUNE", 3.0f }, { "OSC2_STEREO_WIDTH", 0.32f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "FILTER_ROUTING", 1.0f }, { "FILTER_TYPE", 1.0f }, { "FILTER_SLOPE", 1.0f },
            { "FILTER_CUTOFF", 780.0f }, { "FILTER_RES", 4.6f },
            { "FILTER_ENV_DEPTH", 0.55f }, { "FILTER_DRIVE", 14.0f },
            { "FILTER2_TYPE", 0.0f }, { "FILTER2_SLOPE", 0.0f },
            { "FILTER2_CUTOFF", 3600.0f }, { "FILTER2_RES", 2.4f },
            { "FILT_ATTACK", 0.005f }, { "FILT_DECAY", 0.38f }, { "FILT_SUSTAIN", 0.18f },
            { "FILT_RELEASE", 0.24f }, { "MOD_ATTACK", 0.002f }, { "MOD_DECAY", 0.2f },
            { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.12f },
            { "MOD_ENV_PITCH_DEPTH", 3.0f }, { "MOD_ENV_PWM_DEPTH", 0.34f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 1.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 3.0f }, { "LFO_DEPTH", 0.08f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 2.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 5.0f }, { "LFO2_DEPTH", 0.4f },
            { "MACRO_1", 0.42f }, { "MACRO_2", 0.5f }, { "MOD_MATRIX_2_POLARITY", 2.0f },   // pitch macro centred: in tune at rest
            { "MOD_MATRIX_1_SOURCE", 7.0f }, { "MOD_MATRIX_1_DESTINATION", 1.0f },
            { "MOD_MATRIX_1_AMOUNT", 0.38f }, { "MOD_MATRIX_2_SOURCE", 8.0f },
            { "MOD_MATRIX_2_DESTINATION", 0.0f }, { "MOD_MATRIX_2_AMOUNT", 0.1f },
            { "AMP_ATTACK", 0.006f }, { "AMP_DECAY", 0.28f }, { "AMP_SUSTAIN", 0.68f },
            { "AMP_RELEASE", 0.32f }, { "MASTER_GAIN_DB", -2.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.colossus-gate", "FX  Colossus Gate",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 8.0f },
            { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.55f },
            { "OSC1_UNISON_VOICES", 6.0f }, { "OSC1_UNISON_DETUNE", 16.0f },
            { "OSC1_STEREO_WIDTH", 0.92f }, { "OSC1_PHASE_RANDOM", 0.72f },
            { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f },
            { "OSC2_LEVEL", 0.48f }, { "OSC2_UNISON_VOICES", 4.0f },
            { "OSC2_UNISON_DETUNE", 10.0f }, { "OSC2_STEREO_WIDTH", 0.72f },
            { "OSC2_PHASE_RANDOM", 0.58f }, { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 1.0f },
            { "OSC3_WAVETYPE", 2.0f }, { "OSC3_PITCH", 7.0f }, { "OSC3_LEVEL", 0.22f },
            { "OSC3_UNISON_VOICES", 2.0f }, { "OSC3_UNISON_DETUNE", 7.0f },
            { "OSC3_STEREO_WIDTH", 0.58f }, { "OSC3_PHASE_RANDOM", 0.65f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "OSC3_FILTER2_ENABLE", 1.0f }, { "FILTER_ROUTING", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 620.0f },
            { "FILTER_RES", 2.8f }, { "FILTER_ENV_DEPTH", 0.38f }, { "FILTER_DRIVE", 12.0f },
            { "FILTER2_TYPE", 1.0f }, { "FILTER2_SLOPE", 0.0f },
            { "FILTER2_CUTOFF", 2100.0f }, { "FILTER2_RES", 3.2f },
            { "FILT_ATTACK", 0.02f }, { "FILT_DECAY", 0.7f }, { "FILT_SUSTAIN", 0.42f },
            { "FILT_RELEASE", 0.8f }, { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 0.0f },
            { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 3.0f }, { "LFO_DEPTH", 0.16f },
            { "AMP_ATTACK", 0.012f }, { "AMP_DECAY", 0.55f }, { "AMP_SUSTAIN", 0.78f },
            { "AMP_RELEASE", 0.72f }, { "MASTER_GAIN_DB", -3.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.cryptic-swarm", "ARP Cryptic Swarm",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 22.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FMFREQ", 690.0f }, { "OSC1_FMDEPTH", 760.0f },
            { "OSC1_LEVEL", 0.52f }, { "OSC1_PHASE_RANDOM", 0.9f },
            { "OSC2TYPE", 3.0f }, { "OSC2_LEVEL", 0.12f }, { "OSC2_PITCH", 12.0f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 1.0f }, { "OSC3_WAVETYPE", 2.0f },
            { "OSC3_PITCH", -12.0f }, { "OSC3_LEVEL", 0.28f }, { "OSC3_PHASE_RANDOM", 0.75f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "OSC3_FILTER2_ENABLE", 1.0f }, { "FILTER_ROUTING", 0.0f },
            { "FILTER_TYPE", 2.0f }, { "FILTER_CUTOFF", 420.0f }, { "FILTER_RES", 5.7f },
            { "FILTER_DRIVE", 18.0f }, { "FILTER2_TYPE", 1.0f },
            { "FILTER2_CUTOFF", 3100.0f }, { "FILTER2_RES", 6.2f },
            { "STEP_LFO_ENABLE", 1.0f }, { "STEP_LFO_TARGET", 1.0f },
            { "STEP_LFO_RATE", 17.0f }, { "STEP_LFO_DEPTH", 0.65f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 1.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 7.0f }, { "LFO_DEPTH", 0.1f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 0.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 6.0f }, { "LFO2_DEPTH", 0.7f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 7.0f },
            { "ARP_GATE", 0.14f }, { "ARP_OCTAVES", 2.0f }, { "ARP_PATTERN", 2.0f },
            { "FX_STUTTER_ENABLE", 1.0f }, { "FX_STUTTER_MODE", 4.0f }, { "FX_STUTTER_RATE", 0.72f },
            { "FX_STUTTER_GATE", 0.70f }, { "FX_STUTTER_FDBK", 0.35f }, { "FX_STUTTER_MIX", 0.30f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.12f }, { "AMP_SUSTAIN", 0.18f },
            { "AMP_RELEASE", 0.06f }, { "MASTER_GAIN_DB", -1.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.dark-matter-pad", "PAD Dark Matter Pad",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 16.0f },
            { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.46f },
            { "OSC1_UNISON_VOICES", 5.0f }, { "OSC1_UNISON_DETUNE", 21.0f },
            { "OSC1_STEREO_WIDTH", 1.0f }, { "OSC1_PHASE_RANDOM", 1.0f },
            { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PWM_WIDTH", 0.44f },
            { "OSC2_PITCH", 7.0f }, { "OSC2_LEVEL", 0.32f },
            { "OSC2_UNISON_VOICES", 3.0f }, { "OSC2_UNISON_DETUNE", 13.0f },
            { "OSC2_STEREO_WIDTH", 0.82f }, { "OSC2_PHASE_RANDOM", 0.85f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 1.0f }, { "OSC3_WAVETYPE", 0.0f },
            { "OSC3_PITCH", -12.0f }, { "OSC3_LEVEL", 0.26f },
            { "OSC3_STEREO_WIDTH", 0.45f }, { "OSC3_PHASE_RANDOM", 0.7f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "OSC3_FILTER2_ENABLE", 1.0f }, { "FILTER_ROUTING", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 0.0f }, { "FILTER_CUTOFF", 364.0f },
            { "FILTER_RES", 2.2f }, { "FILTER_ENV_DEPTH", 0.48f }, { "FILTER_DRIVE", 9.0f },
            { "FILTER2_TYPE", 1.0f }, { "FILTER2_SLOPE", 0.0f },
            { "FILTER2_CUTOFF", 746.0f }, { "FILTER2_RES", 2.8f },
            { "FILT_ATTACK", 1.4f }, { "FILT_DECAY", 2.2f }, { "FILT_SUSTAIN", 0.62f },
            { "FILT_RELEASE", 3.5f }, { "MOD_ATTACK", 0.8f }, { "MOD_DECAY", 2.5f },
            { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 3.0f },
            { "MOD_ENV_PITCH_DEPTH", 2.5f }, { "MOD_ENV_FILTER_DEPTH", -0.11f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 0.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 0.0f }, { "LFO_DEPTH", 0.4f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 2.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 1.0f }, { "LFO2_DEPTH", 0.35f },
            { "FX_PITCH_ENABLE", 1.0f }, { "FX_PITCH_MODE", 4.0f }, { "FX_PITCH_FINE", 18.0f },
            { "FX_PITCH_DELAY", 26.0f }, { "FX_PITCH_FDBK", 0.0f }, { "FX_PITCH_MIX", 0.32f },
            { "AMP_ATTACK", 1.1f }, { "AMP_DECAY", 1.8f }, { "AMP_SUSTAIN", 0.82f },
            { "AMP_RELEASE", 3.8f }, { "MASTER_GAIN_DB", -3.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.fractal-stomp", "ARP Fractal Stomp",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 34.0f },
            { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.32f },
            { "OSC1_LEVEL", 0.76f }, { "OSC1_SYNC_RATIO", 3.0f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 4.0f },
            { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f },
            { "OSC2_LEVEL", 0.48f }, { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f },
            { "FILTER_CUTOFF", 180.0f }, { "FILTER_RES", 6.5f },
            { "FILTER_ENV_DEPTH", 0.88f }, { "FILTER_DRIVE", 20.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.16f }, { "FILT_SUSTAIN", 0.0f },
            { "FILT_RELEASE", 0.08f }, { "STEP_LFO_ENABLE", 1.0f },
            { "STEP_LFO_TARGET", 0.0f }, { "STEP_LFO_RATE", 13.0f },
            { "STEP_LFO_DEPTH", 0.85f }, { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 2.0f },
            { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 5.0f }, { "LFO_DEPTH", 0.55f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 6.0f },
            { "ARP_GATE", 0.22f }, { "ARP_OCTAVES", 2.0f }, { "ARP_PATTERN", 2.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.16f }, { "AMP_SUSTAIN", 0.42f },
            { "AMP_RELEASE", 0.07f }, { "MASTER_GAIN_DB", -4.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.ghost-protocol", "PAD Ghost Protocol",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 6.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FMFREQ", 140.0f }, { "OSC1_FMDEPTH", 180.0f },
            { "OSC1_LEVEL", 0.42f }, { "OSC1_UNISON_VOICES", 3.0f },
            { "OSC1_UNISON_DETUNE", 12.0f }, { "OSC1_STEREO_WIDTH", 0.92f },
            { "OSC1_PHASE_RANDOM", 1.0f }, { "OSC2TYPE", 1.0f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.26f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_LEVEL", 0.16f },
            { "OSC3_STEREO_WIDTH", 1.0f }, { "OSC3_PHASE_RANDOM", 1.0f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "OSC3_FILTER2_ENABLE", 1.0f }, { "FILTER_ROUTING", 0.0f },
            { "FILTER_TYPE", 1.0f }, { "FILTER_CUTOFF", 950.0f }, { "FILTER_RES", 6.4f },
            { "FILTER_ENV_DEPTH", -0.32f }, { "FILTER_DRIVE", 9.0f },
            { "FILTER2_TYPE", 2.0f }, { "FILTER2_CUTOFF", 4200.0f }, { "FILTER2_RES", 4.8f },
            { "MOD_ATTACK", 0.2f }, { "MOD_DECAY", 1.8f }, { "MOD_SUSTAIN", 0.35f },
            { "MOD_RELEASE", 2.2f }, { "MOD_ENV_FILTER_DEPTH", -0.65f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 0.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 1.0f }, { "LFO_DEPTH", 0.65f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 1.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 0.0f }, { "LFO2_DEPTH", 0.05f },
            { "STEP_LFO_ENABLE", 1.0f }, { "STEP_LFO_TARGET", 2.0f },
            { "STEP_LFO_RATE", 2.7f }, { "STEP_LFO_DEPTH", 0.45f },
            { "MOD_MATRIX_1_SOURCE", 4.0f }, { "MOD_MATRIX_1_DESTINATION", 3.0f },
            { "MOD_MATRIX_1_AMOUNT", 0.55f },
            { "FX_GRAIN_ENABLE", 1.0f }, { "FX_GRAIN_MODE", 1.0f }, { "FX_GRAIN_SIZE", 80.0f },
            { "FX_GRAIN_DENSITY", 0.68f }, { "FX_GRAIN_SCATTER", 0.45f }, { "FX_GRAIN_FDBK", 0.28f },
            { "FX_GRAIN_SPREAD", 0.75f }, { "FX_GRAIN_MIX", 0.30f },
            { "AMP_ATTACK", 0.6f },
            { "AMP_DECAY", 1.6f }, { "AMP_SUSTAIN", 0.58f }, { "AMP_RELEASE", 2.8f },
            { "MASTER_GAIN_DB", -8.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.glitch-leviathan", "FX  Glitch Leviathan",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 18.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FMFREQ", 510.0f }, { "OSC1_FMDEPTH", 680.0f },
            { "OSC1_LEVEL", 0.58f }, { "OSC1_PHASE_RANDOM", 0.7f },
            { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PWM_WIDTH", 0.2f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.38f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_LEVEL", 0.08f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "OSC3_FILTER2_ENABLE", 1.0f }, { "FILTER_ROUTING", 2.0f },
            { "FILTER_TYPE", 1.0f }, { "FILTER_CUTOFF", 640.0f }, { "FILTER_RES", 5.8f },
            { "FILTER_DRIVE", 21.0f }, { "FILTER2_TYPE", 2.0f },
            { "FILTER2_CUTOFF", 160.0f }, { "FILTER2_RES", 3.8f }, { "FILTER2_DRIVE", 12.0f },
            { "STEP_LFO_ENABLE", 1.0f }, { "STEP_LFO_TARGET", 1.0f },
            { "STEP_LFO_RATE", 19.0f }, { "STEP_LFO_DEPTH", 0.78f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 1.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 7.0f }, { "LFO_DEPTH", 0.14f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 0.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 6.0f }, { "LFO2_DEPTH", 0.72f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.09f }, { "MOD_SUSTAIN", 0.0f },
            { "MOD_RELEASE", 0.04f }, { "MOD_ENV_PITCH_DEPTH", 24.0f },
            { "FX_STUTTER_ENABLE", 1.0f }, { "FX_STUTTER_MODE", 4.0f }, { "FX_STUTTER_RATE", 0.68f },
            { "FX_STUTTER_GATE", 0.72f }, { "FX_STUTTER_FDBK", 0.35f }, { "FX_STUTTER_MIX", 0.34f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.13f }, { "AMP_SUSTAIN", 0.24f },
            { "AMP_RELEASE", 0.05f }, { "MASTER_GAIN_DB", 2.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.graviton-bass", "BS  Graviton Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 105.0f },
            { "NOTE_PRIORITY", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f },
            { "OSC1_LEVEL", 0.66f }, { "OSC1_UNISON_VOICES", 2.0f },
            { "OSC1_UNISON_DETUNE", 2.5f }, { "OSC1_STEREO_WIDTH", 0.16f },
            { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f },
            { "OSC2_LEVEL", 0.72f }, { "OSC2_PHASE", 90.0f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 1.0f }, { "OSC3_WAVETYPE", 2.0f },
            { "OSC3_PITCH", -24.0f }, { "OSC3_LEVEL", 0.18f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 82.0f },
            { "FILTER_RES", 5.2f }, { "FILTER_ENV_DEPTH", 0.62f }, { "FILTER_DRIVE", 24.0f },
            { "FILTER_KEYTRACK", 0.3f }, { "FILT_ATTACK", 0.003f }, { "FILT_DECAY", 0.36f },
            { "FILT_SUSTAIN", 0.1f }, { "FILT_RELEASE", 0.18f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.18f }, { "MOD_SUSTAIN", 0.0f },
            { "MOD_RELEASE", 0.09f }, { "MOD_ENV_PITCH_DEPTH", -0.88f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 0.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 4.0f }, { "LFO_DEPTH", 0.28f },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.32f }, { "AMP_SUSTAIN", 0.76f },
            { "AMP_RELEASE", 0.2f }, { "MASTER_GAIN_DB", -9.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.iron-mandala", "ARP Iron Mandala",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 6.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FMFREQ", 440.0f }, { "OSC1_FMDEPTH", 560.0f },
            { "OSC1_LEVEL", 0.55f }, { "OSC1_UNISON_VOICES", 3.0f },
            { "OSC1_UNISON_DETUNE", 9.0f }, { "OSC1_STEREO_WIDTH", 0.82f },
            { "OSC1_PHASE_RANDOM", 0.86f }, { "OSC2TYPE", 2.0f },
            { "OSC2_FMFREQ", 660.0f }, { "OSC2_FMDEPTH", 390.0f }, { "OSC2_PITCH", 12.0f },
            { "OSC2_LEVEL", 0.28f }, { "OSC2_STEREO_WIDTH", 0.64f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "FILTER_ROUTING", 2.0f }, { "FILTER_TYPE", 1.0f },
            { "FILTER_CUTOFF", 2200.0f }, { "FILTER_RES", 6.2f }, { "FILTER_DRIVE", 10.0f },
            { "FILTER2_TYPE", 2.0f }, { "FILTER2_CUTOFF", 580.0f }, { "FILTER2_RES", 4.4f },
            { "FILTER_ENV_DEPTH", 0.48f }, { "FILT_ATTACK", 0.001f },
            { "FILT_DECAY", 0.22f }, { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.35f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.12f }, { "MOD_SUSTAIN", 0.0f },
            { "MOD_RELEASE", 0.1f }, { "MOD_ENV_PITCH_DEPTH", 3.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 1.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 5.0f }, { "LFO_DEPTH", 0.06f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 5.0f },
            { "ARP_GATE", 0.38f }, { "ARP_OCTAVES", 2.0f }, { "ARP_PATTERN", 0.0f },
            { "FX_RES_ENABLE", 1.0f }, { "FX_RES_MODE", 2.0f }, { "FX_RES_PITCH", 196.0f },
            { "FX_RES_DECAY", 0.48f }, { "FX_RES_DAMP", 0.40f }, { "FX_RES_SPREAD", 0.40f },
            { "FX_RES_MIX", 0.28f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.24f }, { "AMP_SUSTAIN", 0.05f },
            { "AMP_RELEASE", 0.48f }, { "MASTER_GAIN_DB", 11.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.kali-circuit", "ARP Kali Circuit",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 8.0f },
            { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.27f },
            { "OSC1_LEVEL", 0.62f }, { "OSC1_SYNC_RATIO", 2.0f },
            { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 8.0f },
            { "OSC1_STEREO_WIDTH", 0.72f }, { "OSC1_PHASE_RANDOM", 0.35f },
            { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f },
            { "OSC2_LEVEL", 0.36f }, { "OSC2_UNISON_VOICES", 2.0f },
            { "OSC2_UNISON_DETUNE", 4.0f }, { "OSC2_STEREO_WIDTH", 0.42f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 240.0f },
            { "FILTER_RES", 5.6f }, { "FILTER_ENV_DEPTH", 0.86f }, { "FILTER_DRIVE", 16.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.19f }, { "FILT_SUSTAIN", 0.05f },
            { "FILT_RELEASE", 0.09f }, { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 0.0f },
            { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 5.0f }, { "LFO_DEPTH", 0.55f },
            { "STEP_LFO_ENABLE", 1.0f }, { "STEP_LFO_TARGET", 1.0f },
            { "STEP_LFO_RATE", 9.0f }, { "STEP_LFO_DEPTH", 0.16f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 6.0f },
            { "ARP_GATE", 0.3f }, { "ARP_OCTAVES", 3.0f }, { "ARP_PATTERN", 1.0f },
            { "ARP_RETRIGGER", 1.0f }, { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.2f },
            { "AMP_SUSTAIN", 0.34f }, { "AMP_RELEASE", 0.08f }, { "MASTER_GAIN_DB", -3.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.night-titan", "BS  Night Titan",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 145.0f },
            { "PITCH_BEND_RANGE", 12.0f }, { "OSC1TYPE", 1.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.62f },
            { "OSC1_UNISON_VOICES", 6.0f }, { "OSC1_UNISON_DETUNE", 11.0f },
            { "OSC1_STEREO_WIDTH", 0.86f }, { "OSC1_PHASE_RANDOM", 0.32f },
            { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", -12.0f },
            { "OSC2_LEVEL", 0.52f }, { "OSC2_UNISON_VOICES", 3.0f },
            { "OSC2_UNISON_DETUNE", 5.0f }, { "OSC2_STEREO_WIDTH", 0.44f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 1.0f }, { "OSC3_WAVETYPE", 0.0f },
            { "OSC3_PITCH", -24.0f }, { "OSC3_LEVEL", 0.28f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "OSC3_FILTER2_ENABLE", 1.0f }, { "FILTER_ROUTING", 1.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 150.0f },
            { "FILTER_RES", 4.8f }, { "FILTER_ENV_DEPTH", 0.7f }, { "FILTER_DRIVE", 21.0f }, { "FILTER_FAT", 0.30f },
            { "FILTER2_TYPE", 0.0f }, { "FILTER2_SLOPE", 0.0f },
            { "FILTER2_CUTOFF", 1800.0f }, { "FILTER2_RES", 2.6f },
            { "FILTER2_ENV_DEPTH", 0.45f }, { "FILTER2_DRIVE", 12.0f },
            { "MOD_ATTACK", 0.002f }, { "MOD_DECAY", 0.28f }, { "MOD_SUSTAIN", 0.0f },
            { "MOD_RELEASE", 0.14f }, { "MOD_ENV_PITCH_DEPTH", -1.75f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 0.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 4.0f }, { "LFO_DEPTH", 0.36f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 2.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 5.0f }, { "LFO2_DEPTH", 0.3f },
            { "AMP_ATTACK", 0.004f }, { "AMP_DECAY", 0.45f }, { "AMP_SUSTAIN", 0.8f },
            { "AMP_RELEASE", 0.34f }, { "MASTER_GAIN_DB", -5.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.obsidian-pulse", "BS  Obsidian Pulse",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 62.0f },
            { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.18f },
            { "OSC1_LEVEL", 0.78f }, { "OSC1_UNISON_VOICES", 2.0f },
            { "OSC1_UNISON_DETUNE", 5.0f }, { "OSC1_STEREO_WIDTH", 0.38f },
            { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f },
            { "OSC2_LEVEL", 0.52f }, { "OSC1_FILTER2_ENABLE", 1.0f },
            { "OSC2_FILTER2_ENABLE", 1.0f }, { "FILTER_ROUTING", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 190.0f },
            { "FILTER_RES", 5.9f }, { "FILTER_ENV_DEPTH", 0.68f }, { "FILTER_DRIVE", 19.0f },
            { "FILTER2_TYPE", 1.0f }, { "FILTER2_CUTOFF", 880.0f }, { "FILTER2_RES", 5.0f },
            { "FILT_ATTACK", 0.002f }, { "FILT_DECAY", 0.28f }, { "FILT_SUSTAIN", 0.12f },
            { "FILT_RELEASE", 0.14f }, { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 2.0f },
            { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 5.0f }, { "LFO_DEPTH", 0.78f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 0.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 4.0f }, { "LFO2_DEPTH", 0.48f },
            { "STEP_LFO_ENABLE", 1.0f }, { "STEP_LFO_TARGET", 0.0f },
            { "STEP_LFO_RATE", 6.0f }, { "STEP_LFO_DEPTH", 0.32f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.3f }, { "AMP_SUSTAIN", 0.65f },
            { "AMP_RELEASE", 0.17f }, { "MASTER_GAIN_DB", -7.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.parasitic-bloom", "LD  Parasitic Bloom",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 118.0f },
            { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.66f },
            { "OSC1_SYNC_RATIO", 3.0f }, { "OSC1_UNISON_VOICES", 3.0f },
            { "OSC1_UNISON_DETUNE", 7.0f }, { "OSC1_STEREO_WIDTH", 0.58f },
            { "OSC1_PHASE_RANDOM", 0.2f }, { "OSC2TYPE", 2.0f },
            { "OSC2_FMFREQ", 280.0f }, { "OSC2_FMDEPTH", 360.0f }, { "OSC2_PITCH", 7.0f },
            { "OSC2_LEVEL", 0.33f }, { "OSC2_STEREO_WIDTH", 0.4f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "FILTER_ROUTING", 1.0f }, { "FILTER_TYPE", 1.0f },
            { "FILTER_CUTOFF", 520.0f }, { "FILTER_RES", 6.3f },
            { "FILTER_ENV_DEPTH", 0.82f }, { "FILTER_DRIVE", 17.0f },
            { "FILTER2_TYPE", 0.0f }, { "FILTER2_CUTOFF", 2600.0f }, { "FILTER2_RES", 3.0f },
            { "FILTER2_ENV_DEPTH", 0.55f }, { "FILTER2_DRIVE", 10.0f },
            { "FILT_ATTACK", 0.003f }, { "FILT_DECAY", 0.34f }, { "FILT_SUSTAIN", 0.08f },
            { "FILT_RELEASE", 0.18f }, { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.18f },
            { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.08f },
            { "MOD_ENV_PITCH_DEPTH", -3.0f }, { "MOD_ENV_FILTER_DEPTH", 0.45f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 1.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 6.0f }, { "LFO_DEPTH", 0.12f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 0.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 5.0f }, { "LFO2_DEPTH", 0.46f },
            { "MOD_WHEEL_DEPTH", 0.75f }, { "AMP_ATTACK", 0.004f },
            { "AMP_DECAY", 0.38f }, { "AMP_SUSTAIN", 0.66f }, { "AMP_RELEASE", 0.3f },
            { "MASTER_GAIN_DB", -6.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.quantum-ritual", "PAD Quantum Ritual",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 10.0f },
            { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.48f },
            { "OSC1_UNISON_VOICES", 4.0f }, { "OSC1_UNISON_DETUNE", 17.0f },
            { "OSC1_STEREO_WIDTH", 0.94f }, { "OSC1_PHASE_RANDOM", 0.85f },
            { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PWM_WIDTH", 0.55f },
            { "OSC2_PITCH", 7.0f }, { "OSC2_LEVEL", 0.34f },
            { "OSC2_UNISON_VOICES", 3.0f }, { "OSC2_UNISON_DETUNE", 12.0f },
            { "OSC2_STEREO_WIDTH", 0.76f }, { "OSC2_PHASE_RANDOM", 0.72f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 1.0f }, { "OSC3_WAVETYPE", 0.0f },
            { "OSC3_PITCH", -12.0f }, { "OSC3_LEVEL", 0.28f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "OSC3_FILTER2_ENABLE", 1.0f }, { "FILTER_ROUTING", 0.0f },
            { "FILTER_TYPE", 1.0f }, { "FILTER_CUTOFF", 760.0f }, { "FILTER_RES", 4.8f },
            { "FILTER_ENV_DEPTH", 0.34f }, { "FILTER_DRIVE", 8.0f },
            { "FILTER2_TYPE", 0.0f }, { "FILTER2_CUTOFF", 3200.0f }, { "FILTER2_RES", 2.2f },
            { "FILT_ATTACK", 0.4f }, { "FILT_DECAY", 1.8f }, { "FILT_SUSTAIN", 0.52f },
            { "FILT_RELEASE", 2.4f }, { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 0.0f },
            { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 1.0f }, { "LFO_DEPTH", 0.34f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 2.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 2.0f }, { "LFO2_DEPTH", 0.28f },
            { "MACRO_1", 0.36f }, { "MACRO_2", 0.22f },
            { "MOD_MATRIX_1_SOURCE", 7.0f }, { "MOD_MATRIX_1_DESTINATION", 1.0f },
            { "MOD_MATRIX_1_AMOUNT", 0.32f }, { "MOD_MATRIX_2_SOURCE", 8.0f },
            { "MOD_MATRIX_2_DESTINATION", 2.0f }, { "MOD_MATRIX_2_AMOUNT", 0.28f },
            { "FX_RES_ENABLE", 1.0f }, { "FX_RES_MODE", 0.0f }, { "FX_RES_PITCH", 165.0f },
            { "FX_RES_DECAY", 0.46f }, { "FX_RES_DAMP", 0.45f }, { "FX_RES_SPREAD", 0.35f },
            { "FX_RES_MIX", 0.26f },
            { "AMP_ATTACK", 0.52f }, { "AMP_DECAY", 1.4f }, { "AMP_SUSTAIN", 0.76f },
            { "AMP_RELEASE", 2.8f }, { "MASTER_GAIN_DB", 1.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.shadow-triplet", "ARP Shadow Triplet",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 8.0f },
            { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.62f },
            { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 9.0f },
            { "OSC1_STEREO_WIDTH", 0.72f }, { "OSC1_PHASE_RANDOM", 0.42f },
            { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", 12.0f },
            { "OSC2_LEVEL", 0.3f }, { "OSC2_UNISON_VOICES", 2.0f },
            { "OSC2_UNISON_DETUNE", 5.0f }, { "OSC2_STEREO_WIDTH", 0.5f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 320.0f },
            { "FILTER_RES", 5.0f }, { "FILTER_ENV_DEPTH", 0.8f }, { "FILTER_DRIVE", 13.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.24f }, { "FILT_SUSTAIN", 0.04f },
            { "FILT_RELEASE", 0.12f }, { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 0.0f },
            { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 5.0f }, { "LFO_DEPTH", 0.4f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 1.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 6.0f }, { "LFO2_DEPTH", 0.07f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 6.0f },
            { "ARP_GATE", 0.36f }, { "ARP_OCTAVES", 3.0f }, { "ARP_PATTERN", 2.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.23f }, { "AMP_SUSTAIN", 0.3f },
            { "AMP_RELEASE", 0.1f }, { "MASTER_GAIN_DB", -3.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.singularity-riser", "FX  Singularity Riser",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.48f },
            { "OSC1_UNISON_VOICES", 5.0f }, { "OSC1_UNISON_DETUNE", 18.0f },
            { "OSC1_STEREO_WIDTH", 1.0f }, { "OSC1_PHASE_RANDOM", 1.0f },
            { "OSC2TYPE", 2.0f }, { "OSC2_FMFREQ", 90.0f }, { "OSC2_FMDEPTH", 220.0f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.28f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_LEVEL", 0.16f },
            { "OSC3_STEREO_WIDTH", 1.0f }, { "OSC1_FILTER2_ENABLE", 1.0f },
            { "OSC2_FILTER2_ENABLE", 1.0f }, { "OSC3_FILTER2_ENABLE", 1.0f },
            { "FILTER_ROUTING", 2.0f }, { "FILTER_TYPE", 2.0f },
            { "FILTER_CUTOFF", 90.0f }, { "FILTER_RES", 4.2f }, { "FILTER_DRIVE", 12.0f },
            { "FILTER2_TYPE", 1.0f }, { "FILTER2_CUTOFF", 4200.0f }, { "FILTER2_RES", 5.5f },
            { "FILTER_ENV_DEPTH", 0.95f }, { "FILT_ATTACK", 2.4f },
            { "FILT_DECAY", 2.8f }, { "FILT_SUSTAIN", 0.82f }, { "FILT_RELEASE", 3.6f },
            { "MOD_ATTACK", 2.0f }, { "MOD_DECAY", 2.8f }, { "MOD_SUSTAIN", 1.0f },
            { "MOD_RELEASE", 3.5f }, { "MOD_ENV_PITCH_DEPTH", 24.0f },
            { "MOD_ENV_FILTER_DEPTH", 0.85f }, { "LFO_ENABLE", 1.0f },
            { "LFO_TARGET", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 3.0f },
            { "LFO_DEPTH", 0.08f }, { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 0.0f },
            { "LFO2_SYNC", 1.0f }, { "LFO2_DIVISION", 1.0f }, { "LFO2_DEPTH", 0.5f },
            { "MOD_MATRIX_1_SOURCE", 4.0f }, { "MOD_MATRIX_1_DESTINATION", 0.0f },
            { "MOD_MATRIX_1_AMOUNT", 0.7f }, { "MOD_MATRIX_2_SOURCE", 4.0f },
            { "MOD_MATRIX_2_DESTINATION", 1.0f }, { "MOD_MATRIX_2_AMOUNT", 0.8f },
            { "AMP_ATTACK", 0.7f }, { "AMP_DECAY", 2.0f }, { "AMP_SUSTAIN", 0.9f },
            { "AMP_RELEASE", 4.0f }, { "MASTER_GAIN_DB", -7.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.spectral-predator", "LD  Spectral Predator",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 76.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FMFREQ", 370.0f }, { "OSC1_FMDEPTH", 610.0f },
            { "OSC1_LEVEL", 0.62f }, { "OSC1_UNISON_VOICES", 4.0f },
            { "OSC1_UNISON_DETUNE", 12.0f }, { "OSC1_STEREO_WIDTH", 0.84f },
            { "OSC1_PHASE_RANDOM", 0.64f }, { "OSC2TYPE", 2.0f },
            { "OSC2_FMFREQ", 740.0f }, { "OSC2_FMDEPTH", 450.0f }, { "OSC2_PITCH", -12.0f },
            { "OSC2_LEVEL", 0.3f }, { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 1.0f },
            { "OSC3_WAVETYPE", 3.0f }, { "OSC3_PWM_WIDTH", 0.41f },
            { "OSC3_PITCH", 7.0f }, { "OSC3_LEVEL", 0.18f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "OSC3_FILTER2_ENABLE", 1.0f }, { "FILTER_ROUTING", 2.0f },
            { "FILTER_TYPE", 1.0f }, { "FILTER_CUTOFF", 1300.0f }, { "FILTER_RES", 6.1f },
            { "FILTER_DRIVE", 15.0f }, { "FILTER2_TYPE", 2.0f },
            { "FILTER2_CUTOFF", 340.0f }, { "FILTER2_RES", 4.2f },
            { "MOD_ATTACK", 0.002f }, { "MOD_DECAY", 0.22f }, { "MOD_SUSTAIN", 0.0f },
            { "MOD_RELEASE", 0.12f }, { "MOD_ENV_PITCH_DEPTH", 2.25f },
            { "MOD_ENV_PWM_DEPTH", -0.46f }, { "LFO_ENABLE", 1.0f },
            { "LFO_TARGET", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 5.0f },
            { "LFO_DEPTH", 0.11f }, { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 2.0f },
            { "LFO2_SYNC", 1.0f }, { "LFO2_DIVISION", 6.0f }, { "LFO2_DEPTH", 0.62f },
            { "STEP_LFO_ENABLE", 1.0f }, { "STEP_LFO_TARGET", 0.0f },
            { "STEP_LFO_RATE", 11.0f }, { "STEP_LFO_DEPTH", 0.48f },
            { "FX_RING_ENABLE", 1.0f }, { "FX_RING_MODE", 2.0f }, { "FX_RING_FREQ", 85.0f },
            { "FX_RING_SPREAD", 0.35f }, { "FX_RING_DRIVE", 0.25f }, { "FX_RING_TONE", 0.70f },
            { "FX_RING_MIX", 0.28f },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.32f }, { "AMP_SUSTAIN", 0.64f },
            { "AMP_RELEASE", 0.26f }, { "MASTER_GAIN_DB", 3.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.void-transmission", "FX  Void Transmission",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 210.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FMFREQ", 73.0f }, { "OSC1_FMDEPTH", 520.0f },
            { "OSC1_LEVEL", 0.46f }, { "OSC1_PHASE_RANDOM", 1.0f },
            { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -24.0f },
            { "OSC2_LEVEL", 0.38f }, { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f },
            { "OSC3_LEVEL", 0.19f }, { "OSC3_STEREO_WIDTH", 1.0f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "OSC3_FILTER2_ENABLE", 1.0f }, { "FILTER_ROUTING", 0.0f },
            { "FILTER_TYPE", 1.0f }, { "FILTER_CUTOFF", 420.0f }, { "FILTER_RES", 7.2f },
            { "FILTER_ENV_DEPTH", -0.56f }, { "FILTER_DRIVE", 14.0f },
            { "FILTER2_TYPE", 2.0f }, { "FILTER2_CUTOFF", 2800.0f }, { "FILTER2_RES", 6.4f },
            { "FILTER2_ENV_DEPTH", -0.45f }, { "FILTER2_DRIVE", 10.0f },
            { "FILT_ATTACK", 0.08f }, { "FILT_DECAY", 1.4f }, { "FILT_SUSTAIN", 0.46f },
            { "FILT_RELEASE", 2.2f }, { "MOD_ATTACK", 0.04f }, { "MOD_DECAY", 0.9f },
            { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 1.6f },
            { "MOD_ENV_PITCH_DEPTH", -18.0f }, { "LFO_ENABLE", 1.0f },
            { "LFO_TARGET", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 2.0f },
            { "LFO_DEPTH", 0.18f }, { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 0.0f },
            { "LFO2_SYNC", 1.0f }, { "LFO2_DIVISION", 3.0f }, { "LFO2_DEPTH", 0.74f },
            { "STEP_LFO_ENABLE", 1.0f }, { "STEP_LFO_TARGET", 1.0f },
            { "STEP_LFO_RATE", 7.3f }, { "STEP_LFO_DEPTH", 0.38f },
            { "FX_RING_ENABLE", 1.0f }, { "FX_RING_MODE", 1.0f }, { "FX_RING_FREQ", 160.0f },
            { "FX_RING_SPREAD", 0.40f }, { "FX_RING_DRIVE", 0.30f }, { "FX_RING_TONE", 0.65f },
            { "FX_RING_MIX", 0.24f },
            { "AMP_ATTACK", 0.06f }, { "AMP_DECAY", 0.9f }, { "AMP_SUSTAIN", 0.58f },
            { "AMP_RELEASE", 2.4f }, { "MASTER_GAIN_DB", -6.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.wormhole-crusher", "BS  Wormhole Crusher",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 96.0f },
            { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.58f },
            { "OSC1_SYNC_RATIO", 4.0f }, { "OSC1_UNISON_VOICES", 6.0f },
            { "OSC1_UNISON_DETUNE", 14.0f }, { "OSC1_STEREO_WIDTH", 0.9f },
            { "OSC1_PHASE_RANDOM", 0.38f }, { "OSC2TYPE", 2.0f },
            { "OSC2_FMFREQ", 180.0f }, { "OSC2_FMDEPTH", 480.0f }, { "OSC2_PITCH", -12.0f },
            { "OSC2_LEVEL", 0.36f }, { "OSC2_UNISON_VOICES", 3.0f },
            { "OSC2_UNISON_DETUNE", 6.0f }, { "OSC2_STEREO_WIDTH", 0.46f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 1.0f }, { "OSC3_WAVETYPE", 2.0f },
            { "OSC3_PITCH", -24.0f }, { "OSC3_LEVEL", 0.24f },
            { "OSC1_FILTER2_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 1.0f },
            { "OSC3_FILTER2_ENABLE", 1.0f }, { "FILTER_ROUTING", 1.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 105.0f },
            { "FILTER_RES", 6.0f }, { "FILTER_ENV_DEPTH", 0.82f }, { "FILTER_DRIVE", 24.0f },
            { "FILTER_KEYTRACK", 0.4f }, { "FILTER_FAT", 0.35f }, { "FILTER2_TYPE", 1.0f },
            { "FILTER2_SLOPE", 1.0f }, { "FILTER2_CUTOFF", 980.0f }, { "FILTER2_RES", 5.5f },
            { "FILTER2_ENV_DEPTH", 0.65f }, { "FILTER2_DRIVE", 14.0f },
            { "FILT_ATTACK", 0.003f }, { "FILT_DECAY", 0.46f }, { "FILT_SUSTAIN", 0.12f },
            { "FILT_RELEASE", 0.22f }, { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.24f },
            { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.12f },
            { "MOD_ENV_PITCH_DEPTH", -2.25f }, { "MOD_ENV_FILTER_DEPTH", 0.4f },
            { "LFO_ENABLE", 1.0f }, { "LFO_TARGET", 0.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 5.0f }, { "LFO_DEPTH", 0.52f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_TARGET", 2.0f }, { "LFO2_SYNC", 1.0f },
            { "LFO2_DIVISION", 6.0f }, { "LFO2_DEPTH", 0.42f },
            { "MACRO_1", 0.5f }, { "MACRO_2", 0.5f }, { "MOD_MATRIX_2_POLARITY", 2.0f }, { "MACRO_3", 0.25f },
            { "MOD_MATRIX_1_SOURCE", 7.0f }, { "MOD_MATRIX_1_DESTINATION", 1.0f },
            { "MOD_MATRIX_1_AMOUNT", 0.48f }, { "MOD_MATRIX_2_SOURCE", 8.0f },
            { "MOD_MATRIX_2_DESTINATION", 0.0f }, { "MOD_MATRIX_2_AMOUNT", 0.12f },
            { "MOD_MATRIX_3_SOURCE", 9.0f }, { "MOD_MATRIX_3_DESTINATION", 2.0f },
            { "MOD_MATRIX_3_AMOUNT", 0.36f },
            { "FX_RING_ENABLE", 1.0f }, { "FX_RING_MODE", 2.0f }, { "FX_RING_FREQ", 65.0f },
            { "FX_RING_SPREAD", 0.30f }, { "FX_RING_DRIVE", 0.32f }, { "FX_RING_TONE", 0.65f },
            { "FX_RING_MIX", 0.26f },
            { "AMP_ATTACK", 0.003f },
            { "AMP_DECAY", 0.4f }, { "AMP_SUSTAIN", 0.76f }, { "AMP_RELEASE", 0.28f },
            { "MASTER_GAIN_DB", -5.0f }
        }));

    factoryPresets.push_back(makeFactoryPreset(
        "factory.wt.crystal-glass", "KEY Crystal Glass WT",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 10.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 6.0f },
            { "OSC1_WT_POS", 0.32f }, { "OSC1_WT_WARP_MODE", 6.0f }, { "OSC1_WT_WARP", 0.25f },
            { "OSC1_UNISON_VOICES", 4.0f }, { "OSC1_UNISON_DETUNE", 11.0f }, { "OSC1_STEREO_WIDTH", 0.85f },
            { "OSC1_LEVEL", 0.72f }, { "OSC1_FILTER_ENABLE", 1.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 4.0f }, { "OSC2_WT_TABLE", 0.0f },
            { "OSC2_WT_POS", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.42f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 1800.0f },
            { "FILTER_RES", 1.8f }, { "FILTER_ENV_DEPTH", 0.42f }, { "FILTER_DRIVE", 3.5f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 0.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 12.0f },
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.55f },
            { "MOD_MATRIX_2_SOURCE", 12.0f }, { "MOD_MATRIX_2_DESTINATION", 15.0f }, { "MOD_MATRIX_2_AMOUNT", 0.40f },
            { "AMP_ATTACK", 0.015f }, { "AMP_DECAY", 0.65f }, { "AMP_SUSTAIN", 0.62f }, { "AMP_RELEASE", 1.1f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MIX", 0.32f },
            { "FX_GRAIN_ENABLE", 1.0f }, { "FX_GRAIN_MODE", 1.0f }, { "FX_GRAIN_SIZE", 65.0f },
            { "FX_GRAIN_DENSITY", 0.72f }, { "FX_GRAIN_SCATTER", 0.35f }, { "FX_GRAIN_FDBK", 0.28f },
            { "FX_GRAIN_SPREAD", 0.72f }, { "FX_GRAIN_MIX", 0.28f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f }, { "FX_DELAY_MIX", 0.26f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.72f }, { "FX_REVERB_MIX", 0.34f },
            { "MASTER_GAIN_DB", -0.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.wt.neuro-growl", "BS  Neuro Growl WT",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 75.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 5.0f },
            { "OSC1_WT_POS", 0.22f }, { "OSC1_WT_WARP_MODE", 4.0f }, { "OSC1_WT_WARP", 0.45f },
            { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 9.0f }, { "OSC1_STEREO_WIDTH", 0.55f },
            { "OSC1_LEVEL", 0.82f }, { "OSC1_FILTER_ENABLE", 1.0f }, { "OSC1_FILTER2_ENABLE", 1.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 4.0f }, { "OSC2_WT_TABLE", 10.0f },
            { "OSC2_WT_POS", 0.35f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.58f },
            { "FILTER_ROUTING", 1.0f }, { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f },
            { "FILTER_CUTOFF", 320.0f }, { "FILTER_RES", 4.4f }, { "FILTER_DRIVE", 16.0f }, { "FILTER_FAT", 0.45f },
            { "FILTER2_ENABLE", 1.0f }, { "FILTER2_TYPE", 11.0f }, { "FILTER2_CUTOFF", 1100.0f }, { "FILTER2_RES", 3.6f },
            { "FILTER2_DRIVE", 10.0f }, { "FILTER2_FAT", 0.25f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 2.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 20.0f },
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.72f },
            { "MOD_MATRIX_2_SOURCE", 1.0f }, { "MOD_MATRIX_2_DESTINATION", 7.0f }, { "MOD_MATRIX_2_AMOUNT", 0.52f },
            { "MOD_MATRIX_3_SOURCE", 1.0f }, { "MOD_MATRIX_3_DESTINATION", 8.0f }, { "MOD_MATRIX_3_AMOUNT", -0.35f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.55f }, { "FX_DIST_MIX", 0.65f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MIX", 0.22f },
            { "FX_FORMANT_ENABLE", 1.0f }, { "FX_FORMANT_MODE", 1.0f }, { "FX_FORMANT_VOWEL", 0.25f },
            { "FX_FORMANT_SHIFT", -2.0f }, { "FX_FORMANT_RES", 0.60f }, { "FX_FORMANT_ENV", 0.45f }, { "FX_FORMANT_MIX", 0.45f },
            { "AMP_ATTACK", 0.004f }, { "AMP_DECAY", 0.35f }, { "AMP_SUSTAIN", 0.82f }, { "AMP_RELEASE", 0.18f },
            { "MASTER_GAIN_DB", -8.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.wt.formant-choir", "PAD Formant Choir WT",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 4.0f },
            { "OSC1_WT_POS", 0.45f }, { "OSC1_UNISON_VOICES", 5.0f }, { "OSC1_UNISON_DETUNE", 14.0f },
            { "OSC1_STEREO_WIDTH", 0.92f }, { "OSC1_PHASE_RANDOM", 0.8f }, { "OSC1_LEVEL", 0.7f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 4.0f }, { "OSC2_WT_TABLE", 8.0f },
            { "OSC2_WT_POS", 0.3f }, { "OSC2_PITCH", 12.0f }, { "OSC2_UNISON_VOICES", 3.0f },
            { "OSC2_UNISON_DETUNE", 10.0f }, { "OSC2_STEREO_WIDTH", 0.8f }, { "OSC2_LEVEL", 0.35f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 2800.0f }, { "FILTER_RES", 1.4f }, { "FILTER_DRIVE", 2.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 0.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 0.0f },
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.48f },
            { "AMP_ATTACK", 0.55f }, { "AMP_DECAY", 1.2f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 2.1f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_RATE", 0.45f }, { "FX_CHORUS_MIX", 0.42f },
            { "FX_PITCH_ENABLE", 1.0f }, { "FX_PITCH_MODE", 3.0f }, { "FX_PITCH_FINE", 12.0f },
            { "FX_PITCH_DELAY", 24.0f }, { "FX_PITCH_FDBK", 0.15f }, { "FX_PITCH_MIX", 0.25f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.85f }, { "FX_REVERB_DAMP", 0.35f }, { "FX_REVERB_MIX", 0.48f },
            { "MASTER_GAIN_DB", 1.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.wt.cyber-pluck", "PLK Cyber Pluck FX",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 10.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 7.0f },
            { "OSC1_WT_POS", 0.18f }, { "OSC1_WT_WARP_MODE", 1.0f }, { "OSC1_WT_WARP", 0.22f },
            { "OSC1_UNISON_VOICES", 4.0f }, { "OSC1_UNISON_DETUNE", 8.5f }, { "OSC1_STEREO_WIDTH", 0.72f },
            { "OSC1_LEVEL", 0.78f }, { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 4.0f }, { "OSC2_WT_TABLE", 1.0f },
            { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.32f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 360.0f },
            { "FILTER_RES", 2.4f }, { "FILTER_ENV_DEPTH", 0.68f }, { "FILTER_DRIVE", 7.5f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.21f }, { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.14f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.32f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.18f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 8.0f }, { "LFO_MODE", 2.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 5.0f },
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.65f },
            { "FX_RING_ENABLE", 1.0f }, { "FX_RING_MODE", 0.0f }, { "FX_RING_FREQ", 310.0f },
            { "FX_RING_SPREAD", 0.35f }, { "FX_RING_DRIVE", 0.20f }, { "FX_RING_TONE", 0.78f }, { "FX_RING_MIX", 0.24f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f },
            { "FX_DELAY_FEEDBACK", 0.44f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_MIX", 0.34f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.62f }, { "FX_REVERB_MIX", 0.25f },
            { "MASTER_GAIN_DB", -4.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.wt.polyrhythm-acid", "AC  Polyrhythm Acid",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 45.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 3.0f },
            { "OSC1_WT_POS", 0.28f }, { "OSC1_WT_WARP_MODE", 10.0f }, { "OSC1_WT_WARP", 0.18f },
            { "OSC1_LEVEL", 0.85f }, { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 220.0f },
            { "FILTER_RES", 5.6f }, { "FILTER_ENV_DEPTH", 0.78f }, { "FILTER_DRIVE", 14.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 2.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 15.0f },
            { "STEP_LFO_ENABLE", 1.0f }, { "STEP_LFO_SYNC", 1.0f }, { "STEP_LFO_DIVISION", 26.0f },
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.62f },
            { "MOD_MATRIX_2_SOURCE", 3.0f }, { "MOD_MATRIX_2_DESTINATION", 7.0f }, { "MOD_MATRIX_2_AMOUNT", 0.38f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 5.0f }, { "ARP_OCTAVES", 2.0f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 1.0f }, { "FX_DIST_DRIVE", 0.38f }, { "FX_DIST_MIX", 0.45f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 15.0f }, { "FX_DELAY_MIX", 0.24f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.22f }, { "AMP_SUSTAIN", 0.35f }, { "AMP_RELEASE", 0.1f },
            { "MASTER_GAIN_DB", -6.2f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.wt.horizon-pad", "PAD Deep Horizon Pad",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 14.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 2.0f },
            { "OSC1_WT_POS", 0.18f }, { "OSC1_WT_WARP_MODE", 3.0f }, { "OSC1_WT_WARP", 0.25f },
            { "OSC1_UNISON_VOICES", 6.0f }, { "OSC1_UNISON_DETUNE", 15.0f }, { "OSC1_STEREO_WIDTH", 0.95f },
            { "OSC1_PHASE_RANDOM", 0.9f }, { "OSC1_LEVEL", 0.62f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 4.0f }, { "OSC2_WT_TABLE", 9.0f },
            { "OSC2_WT_POS", 0.5f }, { "OSC2_PITCH", 7.0f }, { "OSC2_UNISON_VOICES", 4.0f },
            { "OSC2_UNISON_DETUNE", 12.0f }, { "OSC2_STEREO_WIDTH", 0.85f }, { "OSC2_LEVEL", 0.42f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 0.0f }, { "FILTER_CUTOFF", 1250.0f },
            { "FILTER_RES", 1.6f }, { "FILTER_ENV_DEPTH", 0.28f }, { "FILTER_DRIVE", 3.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 0.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 8.0f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_SHAPE", 1.0f }, { "LFO2_SYNC", 1.0f }, { "LFO2_DIVISION", 11.0f },
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.55f },
            { "MOD_MATRIX_2_SOURCE", 2.0f }, { "MOD_MATRIX_2_DESTINATION", 13.0f }, { "MOD_MATRIX_2_AMOUNT", 0.45f },
            { "AMP_ATTACK", 0.85f }, { "AMP_DECAY", 1.5f }, { "AMP_SUSTAIN", 0.82f }, { "AMP_RELEASE", 2.6f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MIX", 0.45f },
            { "FX_GRAIN_ENABLE", 1.0f }, { "FX_GRAIN_MODE", 0.0f }, { "FX_GRAIN_SIZE", 110.0f },
            { "FX_GRAIN_DENSITY", 0.78f }, { "FX_GRAIN_SCATTER", 0.45f }, { "FX_GRAIN_FDBK", 0.28f },
            { "FX_GRAIN_SPREAD", 0.80f }, { "FX_GRAIN_MIX", 0.30f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 13.0f }, { "FX_DELAY_MIX", 0.28f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.88f }, { "FX_REVERB_MIX", 0.52f },
            { "MASTER_GAIN_DB", -1.5f }
        }));

    // --- BASS PACK: Rolling Basses & Pitch-Bent Basses (14 presets) ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.psy-16th-roller", "BS  Psy 1/16 Rolling Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 12.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f },
            { "OSC1_LEVEL", 0.88f }, { "OSC1_PHASE", 0.0f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC1_UNISON_VOICES", 0.0f }, { "OSC1_STEREO_WIDTH", 0.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f },
            { "OSC2_PITCH", 0.0f }, { "OSC2_LEVEL", 0.52f }, { "OSC2_PHASE", 0.0f }, { "OSC2_PHASE_RANDOM", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 140.0f },
            { "FILTER_RES", 1.85f }, { "FILTER_ENV_DEPTH", 0.55f }, { "FILTER_DRIVE", 11.0f }, { "FILTER_KEYTRACK", 0.5f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.085f }, { "FILT_SUSTAIN", 0.04f }, { "FILT_RELEASE", 0.05f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 8.0f }, { "LFO_MODE", 0.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 6.0f }, { "LFO_UNIPOLAR", 1.0f }, { "LFO_TARGET", 0.0f }, { "LFO_DEPTH", 0.0f },
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 7.0f }, { "MOD_MATRIX_1_AMOUNT", 0.72f },
            { "MOD_MATRIX_2_SOURCE", 1.0f }, { "MOD_MATRIX_2_DESTINATION", 3.0f }, { "MOD_MATRIX_2_AMOUNT", 0.35f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.24f }, { "FX_DIST_MIX", 0.35f },
            { "FX_TRANS_ENABLE", 1.0f }, { "FX_TRANS_MODE", 2.0f }, { "FX_TRANS_ATTACK", 0.35f },
            { "FX_TRANS_SENS", 0.60f }, { "FX_TRANS_DRIVE", 0.15f }, { "FX_TRANS_MIX", 0.55f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.14f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.06f },
            { "MASTER_GAIN_DB", -7.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.triplet-gallop", "BS  Triplet Rolling Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 18.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 1.0f },
            { "OSC1_WT_POS", 0.22f }, { "OSC1_WT_WARP_MODE", 2.0f }, { "OSC1_WT_WARP", 0.28f },
            { "OSC1_LEVEL", 0.86f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 4.0f }, { "OSC2_WT_TABLE", 10.0f },
            { "OSC2_WT_POS", 0.25f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.55f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 165.0f },
            { "FILTER_RES", 2.4f }, { "FILTER_ENV_DEPTH", 0.42f }, { "FILTER_DRIVE", 12.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 2.0f }, { "LFO_MODE", 0.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 20.0f }, { "LFO_UNIPOLAR", 1.0f }, // 1/8 T triplet roll!
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 7.0f }, { "MOD_MATRIX_1_AMOUNT", 0.78f },
            { "MOD_MATRIX_2_SOURCE", 1.0f }, { "MOD_MATRIX_2_DESTINATION", 12.0f }, { "MOD_MATRIX_2_AMOUNT", 0.58f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.30f }, { "FX_DIST_MIX", 0.42f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.22f }, { "AMP_SUSTAIN", 0.88f }, { "AMP_RELEASE", 0.08f },
            { "MASTER_GAIN_DB", -8.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.melodic-techno-roller", "BS  Melodic Techno Roller",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 24.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 6.0f }, { "OSC1_STEREO_WIDTH", 0.42f },
            { "OSC1_LEVEL", 0.82f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PWM_WIDTH", 0.35f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.58f }, { "OSC2_STEREO_WIDTH", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 190.0f },
            { "FILTER_RES", 2.8f }, { "FILTER_ENV_DEPTH", 0.62f }, { "FILTER_DRIVE", 10.0f },
            { "FILT_ATTACK", 0.002f }, { "FILT_DECAY", 0.14f }, { "FILT_SUSTAIN", 0.08f }, { "FILT_RELEASE", 0.09f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 0.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 15.0f }, // 1/16 D
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 7.0f }, { "MOD_MATRIX_1_AMOUNT", 0.42f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 5.0f }, // 1/16
            { "ARP_GATE", 0.52f }, { "ARP_OCTAVES", 1.0f }, { "ARP_PATTERN", 0.0f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_RATE", 0.65f }, { "FX_CHORUS_MIX", 0.22f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f },
            { "FX_DELAY_FEEDBACK", 0.28f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_MIX", 0.18f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.18f }, { "AMP_SUSTAIN", 0.52f }, { "AMP_RELEASE", 0.09f },
            { "MASTER_GAIN_DB", 0.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.acid-roller", "BS  Acid Roller",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 52.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 3.0f },
            { "OSC1_WT_POS", 0.28f }, { "OSC1_WT_WARP_MODE", 2.0f }, { "OSC1_WT_WARP", 0.22f },
            { "OSC1_LEVEL", 0.90f }, { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 4.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 185.0f },
            { "FILTER_RES", 5.4f }, { "FILTER_ENV_DEPTH", 0.78f }, { "FILTER_DRIVE", 15.0f },
            { "FILTER_FAT", 0.38f }, { "FILTER_VEL", 0.28f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.17f }, { "FILT_SUSTAIN", 0.05f }, { "FILT_RELEASE", 0.08f },
            { "STEP_LFO_ENABLE", 1.0f }, { "STEP_LFO_SYNC", 1.0f }, { "STEP_LFO_DIVISION", 6.0f },
            { "STEP_LFO_SMOOTH", 0.15f },
            { "MOD_MATRIX_1_SOURCE", 3.0f }, { "MOD_MATRIX_1_DESTINATION", 7.0f }, { "MOD_MATRIX_1_AMOUNT", 0.56f },
            { "MOD_MATRIX_2_SOURCE", 3.0f }, { "MOD_MATRIX_2_DESTINATION", 12.0f }, { "MOD_MATRIX_2_AMOUNT", 0.52f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 1.0f }, { "FX_DIST_DRIVE", 0.34f }, { "FX_DIST_MIX", 0.45f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.24f }, { "AMP_SUSTAIN", 0.72f }, { "AMP_RELEASE", 0.09f },
            { "MASTER_GAIN_DB", -2.8f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.neuro-tech-roller", "BS  Neuro Tech Roller",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 68.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 5.0f },
            { "OSC1_WT_POS", 0.34f }, { "OSC1_WT_WARP_MODE", 4.0f }, { "OSC1_WT_WARP", 0.42f },
            { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 11.0f }, { "OSC1_STEREO_WIDTH", 0.62f },
            { "OSC1_LEVEL", 0.85f }, { "OSC1_FILTER_ENABLE", 1.0f }, { "OSC1_FILTER2_ENABLE", 1.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 4.0f }, { "OSC2_WT_TABLE", 10.0f },
            { "OSC2_WT_POS", 0.3f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.68f },
            { "OSC2_FILTER_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 0.0f },
            { "FILTER_ROUTING", 0.0f }, { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f },
            { "FILTER_CUTOFF", 260.0f }, { "FILTER_RES", 3.8f }, { "FILTER_DRIVE", 16.0f }, { "FILTER_FAT", 0.42f },
            { "FILTER2_ENABLE", 1.0f }, { "FILTER2_TYPE", 8.0f }, { "FILTER2_CUTOFF", 980.0f }, { "FILTER2_RES", 4.2f },
            { "FILTER2_DRIVE", 12.0f }, { "FILTER2_FAT", 0.30f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 2.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 5.0f }, // 1/8
            { "LFO2_ENABLE", 1.0f }, { "LFO2_SHAPE", 1.0f }, { "LFO2_SYNC", 1.0f }, { "LFO2_DIVISION", 19.0f }, // 1/4 T
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.62f },
            { "MOD_MATRIX_2_SOURCE", 1.0f }, { "MOD_MATRIX_2_DESTINATION", 7.0f }, { "MOD_MATRIX_2_AMOUNT", 0.55f },
            { "MOD_MATRIX_3_SOURCE", 2.0f }, { "MOD_MATRIX_3_DESTINATION", 8.0f }, { "MOD_MATRIX_3_AMOUNT", 0.68f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.48f }, { "FX_DIST_MIX", 0.55f },
            { "FX_RING_ENABLE", 1.0f }, { "FX_RING_MODE", 2.0f }, { "FX_RING_FREQ", 48.0f },
            { "FX_RING_SPREAD", 0.25f }, { "FX_RING_DRIVE", 0.20f }, { "FX_RING_TONE", 0.72f }, { "FX_RING_MIX", 0.22f },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.35f }, { "AMP_SUSTAIN", 0.88f }, { "AMP_RELEASE", 0.14f },
            { "MASTER_GAIN_DB", -9.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.sub-pulse-roller", "BS  Sub Pulse Roller",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 22.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 10.0f },
            { "OSC1_WT_POS", 0.45f }, { "OSC1_LEVEL", 0.92f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.55f }, { "OSC2_PHASE_RANDOM", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 155.0f },
            { "FILTER_RES", 1.5f }, { "FILTER_ENV_DEPTH", 0.35f }, { "FILTER_DRIVE", 8.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 8.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 5.0f }, // 1/8
            { "LFO_UNIPOLAR", 1.0f },
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 7.0f }, { "MOD_MATRIX_1_AMOUNT", 0.52f },
            { "MOD_MATRIX_2_SOURCE", 1.0f }, { "MOD_MATRIX_2_DESTINATION", 12.0f }, { "MOD_MATRIX_2_AMOUNT", 0.45f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.22f }, { "FX_DIST_MIX", 0.32f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.2f }, { "AMP_SUSTAIN", 0.90f }, { "AMP_RELEASE", 0.09f },
            { "MASTER_GAIN_DB", -8.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.step-arp-bassline", "BS  Step Arp Bassline",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 15.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 2.0f },
            { "OSC1_WT_POS", 0.38f }, { "OSC1_WT_WARP_MODE", 1.0f }, { "OSC1_WT_WARP", 0.24f },
            { "OSC1_UNISON_VOICES", 1.0f }, { "OSC1_UNISON_DETUNE", 4.0f }, { "OSC1_STEREO_WIDTH", 0.28f },
            { "OSC1_LEVEL", 0.85f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 2.0f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.48f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 210.0f },
            { "FILTER_RES", 3.2f }, { "FILTER_ENV_DEPTH", 0.68f }, { "FILTER_DRIVE", 12.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.13f }, { "FILT_SUSTAIN", 0.05f }, { "FILT_RELEASE", 0.06f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 5.0f }, // 1/16
            { "ARP_GATE", 0.58f }, { "ARP_OCTAVES", 2.0f }, { "ARP_PATTERN", 2.0f },
            // The bassline steps through a Phrygian SEQ line of eighths; the ARP bounces each step's note an octave
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.52f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.28f }, { "FX_DIST_MIX", 0.35f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.16f }, { "AMP_SUSTAIN", 0.48f }, { "AMP_RELEASE", 0.07f },
            { "MASTER_GAIN_DB", -6.0f }
        }, -1, seqPattern("DPR  Shadow Phrygian")));

    // Pitch-bent basses in various forms
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.boom-glide-sub", "BS  Boom Glide Sub",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 135.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 10.0f },
            { "OSC1_WT_POS", 0.32f }, { "OSC1_LEVEL", 0.94f }, { "OSC1_PHASE", 0.0f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 220.0f },
            { "FILTER_RES", 1.1f }, { "FILTER_ENV_DEPTH", 0.25f }, { "FILTER_DRIVE", 14.0f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.055f }, { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.04f },
            { "MOD_ENV_PITCH_DEPTH", 14.0f }, // drum-machine style pitch-punch transient
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.36f }, { "FX_DIST_MIX", 0.42f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.85f }, { "AMP_SUSTAIN", 0.72f }, { "AMP_RELEASE", 0.28f },
            { "MASTER_GAIN_DB", -9.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.pitch-drop-reese", "BS  Pitch Drop Reese",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 185.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 8.0f },
            { "OSC1_WT_POS", 0.42f }, { "OSC1_WT_WARP_MODE", 3.0f }, { "OSC1_WT_WARP", 0.25f },
            { "OSC1_UNISON_VOICES", 4.0f }, { "OSC1_UNISON_DETUNE", 16.0f }, { "OSC1_STEREO_WIDTH", 0.78f },
            { "OSC1_LEVEL", 0.82f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 1.0f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_FINE", 0.14f }, { "OSC2_LEVEL", 0.62f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 310.0f },
            { "FILTER_RES", 2.4f }, { "FILTER_ENV_DEPTH", 0.45f }, { "FILTER_DRIVE", 15.0f },
            { "MOD_ATTACK", 0.003f }, { "MOD_DECAY", 0.38f }, { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.22f },
            { "MOD_ENV_PITCH_DEPTH", 12.0f }, // dramatic octave drop bend into target bass note
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 0.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 2.0f },
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.50f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_RATE", 0.55f }, { "FX_CHORUS_MIX", 0.26f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.34f }, { "FX_DIST_MIX", 0.40f },
            { "AMP_ATTACK", 0.006f }, { "AMP_DECAY", 0.45f }, { "AMP_SUSTAIN", 0.88f }, { "AMP_RELEASE", 0.32f },
            { "MASTER_GAIN_DB", -5.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.laser-pitch-zap", "BS  Laser Pitch Zap Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 42.0f }, { "PITCH_BEND_RANGE", 24.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 3.0f },
            { "OSC1_WT_POS", 0.55f }, { "OSC1_WT_WARP_MODE", 1.0f }, { "OSC1_WT_WARP", 0.32f },
            { "OSC1_LEVEL", 0.88f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.52f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 240.0f },
            { "FILTER_RES", 4.6f }, { "FILTER_ENV_DEPTH", 0.72f }, { "FILTER_DRIVE", 16.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.14f }, { "FILT_SUSTAIN", 0.12f }, { "FILT_RELEASE", 0.08f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.072f }, { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.05f },
            { "MOD_ENV_PITCH_DEPTH", 24.0f }, // razor-sharp +2 octave zap down to fundamental
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 1.0f }, { "FX_DIST_DRIVE", 0.32f }, { "FX_DIST_MIX", 0.42f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.25f }, { "AMP_SUSTAIN", 0.78f }, { "AMP_RELEASE", 0.11f },
            { "MASTER_GAIN_DB", -8.4f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.swoop-up-bass", "BS  Swoop Up Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 95.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.32f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 7.0f }, { "OSC1_STEREO_WIDTH", 0.45f },
            { "OSC1_LEVEL", 0.85f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.60f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 280.0f },
            { "FILTER_RES", 2.6f }, { "FILTER_ENV_DEPTH", 0.58f }, { "FILTER_DRIVE", 11.0f },
            { "FILT_ATTACK", 0.018f }, { "FILT_DECAY", 0.28f }, { "FILT_SUSTAIN", 0.22f }, { "FILT_RELEASE", 0.14f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.11f }, { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.08f },
            { "MOD_ENV_PITCH_DEPTH", -12.0f }, // swoops UP from -1 octave into target pitch!
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_RATE", 0.8f }, { "FX_CHORUS_MIX", 0.22f },
            { "AMP_ATTACK", 0.004f }, { "AMP_DECAY", 0.32f }, { "AMP_SUSTAIN", 0.82f }, { "AMP_RELEASE", 0.16f },
            { "MASTER_GAIN_DB", -3.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.pitch-wobble-bend", "BS  Pitch Wobble Bend",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 110.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 5.0f },
            { "OSC1_WT_POS", 0.25f }, { "OSC1_WT_WARP_MODE", 4.0f }, { "OSC1_WT_WARP", 0.48f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 8.0f }, { "OSC1_STEREO_WIDTH", 0.5f },
            { "OSC1_LEVEL", 0.88f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 4.0f }, { "OSC2_WT_TABLE", 10.0f },
            { "OSC2_WT_POS", 0.2f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.62f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 210.0f },
            { "FILTER_RES", 4.2f }, { "FILTER_ENV_DEPTH", 0.32f }, { "FILTER_DRIVE", 16.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 0.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 20.0f }, // 1/8 T
            { "LFO2_ENABLE", 1.0f }, { "LFO2_SHAPE", 2.0f }, { "LFO2_SYNC", 1.0f }, { "LFO2_DIVISION", 4.0f }, // 1/4 pitch bend wave
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 7.0f }, { "MOD_MATRIX_1_AMOUNT", 0.68f },
            { "MOD_MATRIX_2_SOURCE", 1.0f }, { "MOD_MATRIX_2_DESTINATION", 12.0f }, { "MOD_MATRIX_2_AMOUNT", 0.65f },
            { "MOD_MATRIX_3_SOURCE", 2.0f }, { "MOD_MATRIX_3_DESTINATION", 0.0f }, { "MOD_MATRIX_3_AMOUNT", 0.14f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.45f }, { "FX_DIST_MIX", 0.52f },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.38f }, { "AMP_SUSTAIN", 0.88f }, { "AMP_RELEASE", 0.15f },
            { "MASTER_GAIN_DB", -10.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.rubber-pitch-pluck", "BS  Rubber Pitch Pluck",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 78.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 4.0f },
            { "OSC1_WT_POS", 0.38f }, { "OSC1_WT_WARP_MODE", 6.0f }, { "OSC1_WT_WARP", 0.35f },
            { "OSC1_LEVEL", 0.88f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.58f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 290.0f },
            { "FILTER_RES", 3.8f }, { "FILTER_ENV_DEPTH", 0.64f }, { "FILTER_DRIVE", 12.0f },
            { "FILT_ATTACK", 0.002f }, { "FILT_DECAY", 0.18f }, { "FILT_SUSTAIN", 0.10f }, { "FILT_RELEASE", 0.10f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.065f }, { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.05f },
            { "MOD_ENV_PITCH_DEPTH", 7.0f }, // bouncy +5th rubber pitch snap
            { "MOD_MATRIX_1_SOURCE", 4.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.45f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_RATE", 1.1f }, { "FX_CHORUS_MIX", 0.24f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.28f }, { "AMP_SUSTAIN", 0.55f }, { "AMP_RELEASE", 0.14f },
            { "MASTER_GAIN_DB", -2.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.octave-dive-sub", "BS  Octave Dive Sub",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 220.0f }, { "PITCH_BEND_RANGE", 24.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 10.0f },
            { "OSC1_WT_POS", 0.65f }, { "OSC1_WT_WARP_MODE", 10.0f }, { "OSC1_WT_WARP", 0.15f },
            { "OSC1_LEVEL", 0.90f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.65f }, { "OSC2_PHASE_RANDOM", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 260.0f },
            { "FILTER_RES", 1.6f }, { "FILTER_ENV_DEPTH", 0.35f }, { "FILTER_DRIVE", 14.0f },
            { "MOD_ATTACK", 0.002f }, { "MOD_DECAY", 0.42f }, { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.25f },
            { "MOD_ENV_PITCH_DEPTH", 12.0f }, // huge slow cinematic octave pitch dive
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.40f }, { "FX_DIST_MIX", 0.45f },
            { "AMP_ATTACK", 0.004f }, { "AMP_DECAY", 0.95f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.35f },
            { "MASTER_GAIN_DB", -9.5f }
        }));

    // --- BASS PACK 2: techno and dark progressive basses, several built on the newer wavetables (10 presets) ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.dark-rumble-sub", "BS  Dark Rumble Sub",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 20.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 10.0f }, { "OSC1_WT_POS", 0.45f },
            { "OSC1_LEVEL", 0.90f }, { "OSC1_PHASE", 0.0f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.55f },
            { "OSC2_PHASE", 0.0f }, { "OSC2_PHASE_RANDOM", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 120.0f }, { "FILTER_RES", 1.2f },
            { "FILTER_ENV_DEPTH", 0.30f }, { "FILTER_DRIVE", 12.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.16f }, { "FILT_SUSTAIN", 0.10f }, { "FILT_RELEASE", 0.08f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.30f }, { "FX_DIST_MIX", 0.40f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.80f }, { "AMP_RELEASE", 0.07f },
            { "MASTER_GAIN_DB", -9.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.warehouse-offbeat", "BS  Warehouse Offbeat Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 8.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.85f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.50f },
            { "OSC2_PHASE_RANDOM", 0.0f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 170.0f }, { "FILTER_RES", 2.2f },
            { "FILTER_ENV_DEPTH", 0.62f }, { "FILTER_DRIVE", 10.0f }, { "FILTER_KEYTRACK", 0.4f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.12f }, { "FILT_SUSTAIN", 0.05f }, { "FILT_RELEASE", 0.06f },
            { "MOD_MATRIX_1_SOURCE", 5.0f }, { "MOD_MATRIX_1_DESTINATION", 7.0f }, { "MOD_MATRIX_1_AMOUNT", 0.25f }, // velocity opens the filter
            { "FX_TRANS_ENABLE", 1.0f }, { "FX_TRANS_MODE", 0.0f }, { "FX_TRANS_ATTACK", 0.45f },
            { "FX_TRANS_SUSTAIN", -0.10f }, { "FX_TRANS_SENS", 0.55f }, { "FX_TRANS_DRIVE", 0.20f }, { "FX_TRANS_MIX", 0.65f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.18f }, { "AMP_SUSTAIN", 0.55f }, { "AMP_RELEASE", 0.05f },
            { "MASTER_GAIN_DB", 5.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.comb-reese", "BS  Comb Reese Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 45.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 12.0f }, { "OSC1_WT_POS", 0.30f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 9.0f }, { "OSC1_STEREO_WIDTH", 0.35f }, { "OSC1_LEVEL", 0.82f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.55f },
            { "OSC2_PHASE_RANDOM", 0.0f },
            { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 420.0f }, { "FILTER_RES", 1.4f },
            { "FILTER_ENV_DEPTH", 0.20f }, { "FILTER_DRIVE", 9.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 1.0f }, { "LFO_SYNC", 0.0f }, { "LFO_RATE", 0.18f }, { "LFO_DEPTH", 0.0f },
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.28f }, // slow comb sweep
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.28f }, { "FX_DIST_MIX", 0.35f },
            { "AMP_ATTACK", 0.004f }, { "AMP_DECAY", 0.40f }, { "AMP_SUSTAIN", 0.90f }, { "AMP_RELEASE", 0.12f },
            { "MASTER_GAIN_DB", -5.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.growl-phase", "BS  Growl Phase Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 30.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 14.0f }, { "OSC1_WT_POS", 0.18f },
            { "OSC1_LEVEL", 0.86f }, { "OSC1_PHASE", 0.0f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.50f },
            { "OSC2_PHASE_RANDOM", 0.0f },
            { "FILTER_TYPE", 4.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 380.0f }, { "FILTER_RES", 2.0f },
            { "FILTER_ENV_DEPTH", 0.40f }, { "FILTER_DRIVE", 10.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.22f }, { "FILT_SUSTAIN", 0.20f }, { "FILT_RELEASE", 0.10f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.26f }, { "MOD_SUSTAIN", 0.15f }, { "MOD_RELEASE", 0.10f },
            { "MOD_MATRIX_1_SOURCE", 4.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.55f }, // growl on the attack
            { "MOD_MATRIX_2_SOURCE", 6.0f }, { "MOD_MATRIX_2_DESTINATION", 12.0f }, { "MOD_MATRIX_2_AMOUNT", 0.35f }, // mod wheel: more rasp
            { "FX_FORMANT_ENABLE", 1.0f }, { "FX_FORMANT_MODE", 2.0f }, { "FX_FORMANT_VOWEL", 0.38f },
            { "FX_FORMANT_RES", 0.55f }, { "FX_FORMANT_ENV", 0.35f }, { "FX_FORMANT_MIX", 0.38f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.80f }, { "AMP_RELEASE", 0.08f },
            { "MASTER_GAIN_DB", -1.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.hypnotic-fm", "BS  Hypnotic FM Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 10.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 2.0f }, { "OSC1_WAVETYPE", 0.0f }, { "OSC1_FM_RATIO", 2.0f }, { "OSC1_FMDEPTH", 180.0f },
            { "OSC1_LEVEL", 0.88f }, { "OSC1_PHASE", 0.0f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.45f },
            { "OSC2_PHASE_RANDOM", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 900.0f }, { "FILTER_RES", 0.8f },
            { "FILTER_ENV_DEPTH", 0.25f }, { "FILTER_DRIVE", 6.0f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.14f }, { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.08f },
            { "MOD_MATRIX_1_SOURCE", 4.0f }, { "MOD_MATRIX_1_DESTINATION", 35.0f }, { "MOD_MATRIX_1_AMOUNT", 0.45f }, // FM bite that decays
            { "MOD_MATRIX_2_SOURCE", 5.0f }, { "MOD_MATRIX_2_DESTINATION", 35.0f }, { "MOD_MATRIX_2_AMOUNT", 0.20f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.20f }, { "AMP_SUSTAIN", 0.60f }, { "AMP_RELEASE", 0.06f },
            { "MASTER_GAIN_DB", -1.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.closing-saw-pluck", "BS  Closing Saw Pluck Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 6.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 17.0f }, { "OSC1_WT_POS", 0.80f },
            { "OSC1_LEVEL", 0.88f }, { "OSC1_PHASE", 0.0f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.50f },
            { "OSC2_PHASE_RANDOM", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 0.0f }, { "FILTER_CUTOFF", 2400.0f }, { "FILTER_RES", 0.6f },
            { "FILTER_ENV_DEPTH", 0.0f }, { "FILTER_DRIVE", 6.0f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.16f }, { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.08f },
            { "MOD_MATRIX_1_SOURCE", 4.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", -0.70f }, // the table does the filter sweep
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.24f }, { "AMP_SUSTAIN", 0.50f }, { "AMP_RELEASE", 0.06f },
            { "MASTER_GAIN_DB", 2.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.fold-sine-sub", "BS  Fold Sine Sub",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 25.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 19.0f }, { "OSC1_WT_POS", 0.22f },
            { "OSC1_LEVEL", 0.90f }, { "OSC1_PHASE", 0.0f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 600.0f }, { "FILTER_RES", 0.9f },
            { "FILTER_ENV_DEPTH", 0.20f }, { "FILTER_DRIVE", 8.0f },
            { "MOD_MATRIX_1_SOURCE", 5.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.30f }, // harder hits fold more
            { "MOD_MATRIX_2_SOURCE", 6.0f }, { "MOD_MATRIX_2_DESTINATION", 12.0f }, { "MOD_MATRIX_2_AMOUNT", 0.45f },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.35f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.09f },
            { "MASTER_GAIN_DB", -4.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.dark-prog-roller", "BS  Dark Prog Roller",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 14.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.84f },
            { "OSC1_PHASE", 0.0f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 4.0f }, { "OSC2_WT_TABLE", 13.0f }, { "OSC2_WT_POS", 0.35f },
            { "OSC2_PITCH", 0.0f }, { "OSC2_LEVEL", 0.40f }, { "OSC2_PHASE_RANDOM", 0.0f },
            { "FILTER_TYPE", 4.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 130.0f }, { "FILTER_RES", 2.4f },
            { "FILTER_ENV_DEPTH", 0.35f }, { "FILTER_DRIVE", 12.0f }, { "FILTER_KEYTRACK", 0.5f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.09f }, { "FILT_SUSTAIN", 0.05f }, { "FILT_RELEASE", 0.05f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 8.0f }, { "LFO_MODE", 0.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 6.0f }, { "LFO_UNIPOLAR", 1.0f }, { "LFO_DEPTH", 0.0f },
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 7.0f }, { "MOD_MATRIX_1_AMOUNT", 0.60f }, // 1/16 pluck on the filter
            { "MOD_MATRIX_2_SOURCE", 1.0f }, { "MOD_MATRIX_2_DESTINATION", 13.0f }, { "MOD_MATRIX_2_AMOUNT", 0.30f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.26f }, { "FX_DIST_MIX", 0.38f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.15f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.06f },
            { "MASTER_GAIN_DB", -1.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.sync-window-stab", "BS  Sync Window Stab Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 10.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 16.0f }, { "OSC1_WT_POS", 0.10f },
            { "OSC1_LEVEL", 0.86f }, { "OSC1_PHASE", 0.0f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.55f },
            { "OSC2_PHASE_RANDOM", 0.0f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 1400.0f }, { "FILTER_RES", 1.0f },
            { "FILTER_ENV_DEPTH", 0.30f }, { "FILTER_DRIVE", 8.0f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.20f }, { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.10f },
            { "MOD_MATRIX_1_SOURCE", 4.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.50f }, // sync sweep down on every note
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.22f }, { "AMP_SUSTAIN", 0.60f }, { "AMP_RELEASE", 0.07f },
            { "MASTER_GAIN_DB", 3.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.formant-talker", "BS  Formant Talker Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 60.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 15.0f }, { "OSC1_WT_POS", 0.15f },
            { "OSC1_LEVEL", 0.84f }, { "OSC1_PHASE", 0.0f }, { "OSC1_PHASE_RANDOM", 0.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.55f },
            { "OSC2_PHASE_RANDOM", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 1800.0f }, { "FILTER_RES", 0.8f },
            { "FILTER_ENV_DEPTH", 0.10f }, { "FILTER_DRIVE", 7.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SHAPE", 1.0f }, { "LFO_MODE", 0.0f }, { "LFO_SYNC", 1.0f },
            { "LFO_DIVISION", 4.0f }, { "LFO_UNIPOLAR", 1.0f }, { "LFO_DEPTH", 0.0f },
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 12.0f }, { "MOD_MATRIX_1_AMOUNT", 0.40f }, // vowel moves with the beat
            { "FX_FORMANT_ENABLE", 1.0f }, { "FX_FORMANT_MODE", 0.0f }, { "FX_FORMANT_VOWEL", 0.30f },
            { "FX_FORMANT_RES", 0.58f }, { "FX_FORMANT_ENV", 0.48f }, { "FX_FORMANT_MIX", 0.42f },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.09f },
            { "MASTER_GAIN_DB", -2.0f }
        }));

    // =========================================================================
    // GLITCHSTEP PACK (Tribal, Minimal & Experimental Leads)
    // =========================================================================
    factoryPresets.push_back(makeFactoryPreset(
        "factory.glitch.tribal-lead", "LD  Tribal Glitch Lead",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 55.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 2.0f },
            { "OSC1_WT_POS", 0.36f }, { "OSC1_WT_WARP_MODE", 2.0f }, { "OSC1_WT_WARP", 0.28f },
            { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 8.5f }, { "OSC1_STEREO_WIDTH", 0.55f },
            { "OSC1_LEVEL", 0.86f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 1.0f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.48f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f },
            { "FILTER_CUTOFF", 680.0f }, { "FILTER_RES", 2.8f }, { "FILTER_ENV_DEPTH", 0.42f },
            { "FILTER_DRIVE", 11.0f }, { "FILTER_FAT", 0.48f }, { "FILTER_KEYTRACK", 0.45f }, { "FILTER_VEL", 0.25f },
            { "GLITCH_ENABLE", 1.0f }, { "GLITCH_SYNC", 1.0f }, { "GLITCH_DIVISION", 6.0f },
            { "GLITCH_GROOVE", 0.0f }, { "GLITCH_INTERVALS", 1.0f },
            { "GLITCH_CHOP", 0.48f }, { "GLITCH_GRAIN_MS", 44.0f }, { "GLITCH_GATE", 0.72f },
            { "GLITCH_GATE_GRID", 4.0f }, { "GLITCH_GATE_STEPS", 15.0f },
            { "GLITCH_GATE_LEN", 0.62f }, { "GLITCH_GATE_SMOOTH", 0.18f },
            { "GLITCH_SWING", 0.14f }, { "GLITCH_SOFT", 0.18f },
            { "GLITCH_TGATE_STEP_0", 1.0f }, { "GLITCH_TGATE_STEP_1", 0.0f }, { "GLITCH_TGATE_STEP_2", 1.0f }, { "GLITCH_TGATE_STEP_3", 0.8f },
            { "GLITCH_TGATE_STEP_4", 0.0f }, { "GLITCH_TGATE_STEP_5", 1.0f }, { "GLITCH_TGATE_STEP_6", 1.0f }, { "GLITCH_TGATE_STEP_7", 0.0f },
            { "GLITCH_TGATE_STEP_8", 1.0f }, { "GLITCH_TGATE_STEP_9", 0.0f }, { "GLITCH_TGATE_STEP_10", 1.0f }, { "GLITCH_TGATE_STEP_11", 0.9f },
            { "GLITCH_TGATE_STEP_12", 0.0f }, { "GLITCH_TGATE_STEP_13", 1.0f }, { "GLITCH_TGATE_STEP_14", 0.8f }, { "GLITCH_TGATE_STEP_15", 0.0f },
            { "GLITCH_TGATE_STEP_R_0", 1.0f }, { "GLITCH_TGATE_STEP_R_1", 0.0f }, { "GLITCH_TGATE_STEP_R_2", 0.8f }, { "GLITCH_TGATE_STEP_R_3", 1.0f },
            { "GLITCH_TGATE_STEP_R_4", 0.0f }, { "GLITCH_TGATE_STEP_R_5", 0.8f }, { "GLITCH_TGATE_STEP_R_6", 1.0f }, { "GLITCH_TGATE_STEP_R_7", 0.6f },
            { "GLITCH_TGATE_STEP_R_8", 1.0f }, { "GLITCH_TGATE_STEP_R_9", 0.0f }, { "GLITCH_TGATE_STEP_R_10", 0.9f }, { "GLITCH_TGATE_STEP_R_11", 1.0f },
            { "GLITCH_TGATE_STEP_R_12", 0.0f }, { "GLITCH_TGATE_STEP_R_13", 0.9f }, { "GLITCH_TGATE_STEP_R_14", 1.0f }, { "GLITCH_TGATE_STEP_R_15", 0.0f },
            { "GLITCH_COMP", 0.72f }, { "GLITCH_REV_WET", 0.46f }, { "GLITCH_REV_AUTO", 0.82f },
            { "GLITCH_MELODY", 0.52f },
            { "GLITCH_BYPASS_2", 1.0f }, { "GLITCH_BYPASS_4", 1.0f }, { "GLITCH_BYPASS_6", 1.0f },
            { "GLITCH_BYPASS_7", 1.0f }, { "GLITCH_BYPASS_8", 1.0f }, { "GLITCH_BYPASS_9", 1.0f },
            { "FXS_FORMANT_MODE", 0.0f }, { "FXS_FORMANT_VOWEL", 0.35f }, { "FXS_FORMANT_RES", 0.58f },
            { "FXS_TRANS_MODE", 2.0f }, { "FXS_TRANS_ATTACK", 0.38f },
            { "GLITCH_FXROW1_TYPE", 16.0f },
            { "GLITCH_FXROW1_STEP_2", 0.65f }, { "GLITCH_FXROW1_STEP_6", 0.60f },
            { "GLITCH_FXROW1_STEP_10", 0.70f }, { "GLITCH_FXROW1_STEP_14", 0.65f },
            { "GLITCH_FXROW2_TYPE", 15.0f },
            { "GLITCH_FXROW2_STEP_0", 0.70f }, { "GLITCH_FXROW2_STEP_4", 0.65f },
            { "GLITCH_FXROW2_STEP_8", 0.70f }, { "GLITCH_FXROW2_STEP_12", 0.65f },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.45f }, { "AMP_SUSTAIN", 0.88f }, { "AMP_RELEASE", 0.28f },
            { "MASTER_GAIN_DB", -4.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.glitch.minimal-chop", "LD  Minimal Chop Lead",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 38.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 0.0f },
            { "OSC1_WT_POS", 0.52f }, { "OSC1_WT_WARP_MODE", 3.0f }, { "OSC1_WT_WARP", 0.32f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 6.0f }, { "OSC1_STEREO_WIDTH", 0.45f },
            { "OSC1_LEVEL", 0.90f }, { "OSC2_ENABLE", 0.0f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f },
            { "FILTER_CUTOFF", 820.0f }, { "FILTER_RES", 3.2f }, { "FILTER_ENV_DEPTH", 0.48f },
            { "FILTER_DRIVE", 10.0f }, { "FILTER_FAT", 0.42f }, { "FILTER_KEYTRACK", 0.50f },
            { "GLITCH_ENABLE", 1.0f }, { "GLITCH_SYNC", 1.0f }, { "GLITCH_DIVISION", 6.0f },
            { "GLITCH_GROOVE", 1.0f }, { "GLITCH_INTERVALS", 0.0f },
            { "GLITCH_CHOP", 0.42f }, { "GLITCH_GRAIN_MS", 36.0f }, { "GLITCH_GATE", 0.78f },
            { "GLITCH_GATE_GRID", 4.0f }, { "GLITCH_GATE_STEPS", 15.0f },
            { "GLITCH_GATE_LEN", 0.54f }, { "GLITCH_GATE_SMOOTH", 0.14f },
            { "GLITCH_SWING", 0.08f }, { "GLITCH_SOFT", 0.14f },
            { "GLITCH_TGATE_STEP_0", 1.0f }, { "GLITCH_TGATE_STEP_1", 0.0f }, { "GLITCH_TGATE_STEP_2", 1.0f }, { "GLITCH_TGATE_STEP_3", 0.0f },
            { "GLITCH_TGATE_STEP_4", 1.0f }, { "GLITCH_TGATE_STEP_5", 1.0f }, { "GLITCH_TGATE_STEP_6", 0.0f }, { "GLITCH_TGATE_STEP_7", 1.0f },
            { "GLITCH_TGATE_STEP_8", 1.0f }, { "GLITCH_TGATE_STEP_9", 0.0f }, { "GLITCH_TGATE_STEP_10", 1.0f }, { "GLITCH_TGATE_STEP_11", 0.0f },
            { "GLITCH_TGATE_STEP_12", 1.0f }, { "GLITCH_TGATE_STEP_13", 0.0f }, { "GLITCH_TGATE_STEP_14", 1.0f }, { "GLITCH_TGATE_STEP_15", 1.0f },
            { "GLITCH_TGATE_STEP_R_0", 1.0f }, { "GLITCH_TGATE_STEP_R_1", 0.0f }, { "GLITCH_TGATE_STEP_R_2", 0.0f }, { "GLITCH_TGATE_STEP_R_3", 1.0f },
            { "GLITCH_TGATE_STEP_R_4", 1.0f }, { "GLITCH_TGATE_STEP_R_5", 0.0f }, { "GLITCH_TGATE_STEP_R_6", 1.0f }, { "GLITCH_TGATE_STEP_R_7", 1.0f },
            { "GLITCH_TGATE_STEP_R_8", 1.0f }, { "GLITCH_TGATE_STEP_R_9", 0.0f }, { "GLITCH_TGATE_STEP_R_10", 0.0f }, { "GLITCH_TGATE_STEP_R_11", 1.0f },
            { "GLITCH_TGATE_STEP_R_12", 1.0f }, { "GLITCH_TGATE_STEP_R_13", 1.0f }, { "GLITCH_TGATE_STEP_R_14", 0.0f }, { "GLITCH_TGATE_STEP_R_15", 1.0f },
            { "GLITCH_COMP", 0.78f }, { "GLITCH_REV_WET", 0.52f }, { "GLITCH_REV_AUTO", 0.90f },
            { "GLITCH_MELODY", 0.32f },
            { "GLITCH_BYPASS_2", 1.0f }, { "GLITCH_BYPASS_4", 1.0f }, { "GLITCH_BYPASS_6", 1.0f },
            { "GLITCH_BYPASS_7", 1.0f }, { "GLITCH_BYPASS_8", 1.0f }, { "GLITCH_BYPASS_9", 1.0f },
            { "FX_TAPE_ENABLE", 1.0f }, { "FX_TAPE_MODE", 2.0f }, { "FX_TAPE_SPEED", 0.50f },
            { "FX_TAPE_FLUTTER", 0.30f }, { "FX_TAPE_MIX", 0.22f },
            { "FXS_TAPE_MODE", 2.0f }, { "FXS_TAPE_SPEED", 0.50f }, { "FXS_TAPE_FLUTTER", 0.30f },
            { "FXS_STUTTER_MODE", 0.0f }, { "FXS_STUTTER_RATE", 0.65f }, { "FXS_STUTTER_GATE", 0.75f },
            { "GLITCH_FXROW1_TYPE", 9.0f },
            { "GLITCH_FXROW1_STEP_7", 0.55f }, { "GLITCH_FXROW1_STEP_15", 0.65f },
            { "GLITCH_FXROW2_TYPE", 10.0f },
            { "GLITCH_FXROW2_STEP_3", 0.60f }, { "GLITCH_FXROW2_STEP_11", 0.60f }, { "GLITCH_FXROW2_STEP_14", 0.65f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.38f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.22f },
            { "MASTER_GAIN_DB", -1.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.glitch.hypno-shaman", "FX  Hypno Shaman Texture",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 75.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 4.0f },
            { "OSC1_WT_POS", 0.40f }, { "OSC1_WT_WARP_MODE", 4.0f }, { "OSC1_WT_WARP", 0.35f },
            { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 10.0f }, { "OSC1_STEREO_WIDTH", 0.68f },
            { "OSC1_LEVEL", 0.84f }, { "OSC1_FILTER_ENABLE", 1.0f }, { "OSC1_FILTER2_ENABLE", 1.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 0.0f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.55f }, { "OSC2_FILTER_ENABLE", 1.0f },
            { "FILTER_ROUTING", 0.0f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f },
            { "FILTER_CUTOFF", 540.0f }, { "FILTER_RES", 2.4f }, { "FILTER_DRIVE", 12.0f }, { "FILTER_FAT", 0.50f },
            { "FILTER2_ENABLE", 1.0f }, { "FILTER2_TYPE", 11.0f }, { "FILTER2_CUTOFF", 960.0f },
            { "FILTER2_RES", 3.6f }, { "FILTER2_DRIVE", 8.0f }, { "FILTER2_FAT", 0.25f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 2.0f },
            { "MOD_MATRIX_1_SOURCE", 1.0f }, { "MOD_MATRIX_1_DESTINATION", 8.0f }, { "MOD_MATRIX_1_AMOUNT", 0.45f },
            { "GLITCH_ENABLE", 1.0f }, { "GLITCH_SYNC", 1.0f }, { "GLITCH_DIVISION", 20.0f }, // 1/8 T tribal groove
            { "GLITCH_GROOVE", 4.0f }, { "GLITCH_INTERVALS", 3.0f },
            { "GLITCH_CHOP", 0.54f }, { "GLITCH_GRAIN_MS", 58.0f }, { "GLITCH_GATE", 0.68f },
            { "GLITCH_GATE_GRID", 5.0f }, { "GLITCH_GATE_STEPS", 11.0f }, // 1/16 T, 12 steps
            { "GLITCH_GATE_LEN", 0.72f }, { "GLITCH_GATE_SMOOTH", 0.28f },
            { "GLITCH_SWING", 0.0f }, { "GLITCH_SOFT", 0.24f },
            { "GLITCH_TGATE_STEP_0", 1.0f }, { "GLITCH_TGATE_STEP_1", 0.7f }, { "GLITCH_TGATE_STEP_2", 0.0f },
            { "GLITCH_TGATE_STEP_3", 1.0f }, { "GLITCH_TGATE_STEP_4", 0.0f }, { "GLITCH_TGATE_STEP_5", 0.8f },
            { "GLITCH_TGATE_STEP_6", 1.0f }, { "GLITCH_TGATE_STEP_7", 0.7f }, { "GLITCH_TGATE_STEP_8", 0.0f },
            { "GLITCH_TGATE_STEP_9", 1.0f }, { "GLITCH_TGATE_STEP_10", 0.8f }, { "GLITCH_TGATE_STEP_11", 0.0f },
            { "GLITCH_TGATE_STEP_R_0", 0.8f }, { "GLITCH_TGATE_STEP_R_1", 1.0f }, { "GLITCH_TGATE_STEP_R_2", 0.0f },
            { "GLITCH_TGATE_STEP_R_3", 0.8f }, { "GLITCH_TGATE_STEP_R_4", 1.0f }, { "GLITCH_TGATE_STEP_R_5", 0.0f },
            { "GLITCH_TGATE_STEP_R_6", 0.8f }, { "GLITCH_TGATE_STEP_R_7", 1.0f }, { "GLITCH_TGATE_STEP_R_8", 0.6f },
            { "GLITCH_TGATE_STEP_R_9", 1.0f }, { "GLITCH_TGATE_STEP_R_10", 0.0f }, { "GLITCH_TGATE_STEP_R_11", 0.8f },
            { "GLITCH_COMP", 0.74f }, { "GLITCH_REV_WET", 0.56f }, { "GLITCH_REV_AUTO", 0.88f },
            { "GLITCH_MELODY", 0.76f },
            { "GLITCH_BYPASS_2", 1.0f }, { "GLITCH_BYPASS_4", 1.0f }, { "GLITCH_BYPASS_6", 1.0f },
            { "GLITCH_BYPASS_7", 1.0f }, { "GLITCH_BYPASS_8", 1.0f }, { "GLITCH_BYPASS_9", 1.0f },
            { "FXS_GRAIN_MODE", 1.0f }, { "FXS_GRAIN_FDBK", 0.28f }, { "FXS_RES_MODE", 0.0f }, { "FXS_RES_DECAY", 0.45f },
            { "GLITCH_FXROW1_TYPE", 11.0f },
            { "GLITCH_FXROW1_STEP_2", 0.60f }, { "GLITCH_FXROW1_STEP_5", 0.55f },
            { "GLITCH_FXROW1_STEP_8", 0.65f }, { "GLITCH_FXROW1_STEP_11", 0.60f }, { "GLITCH_FXROW1_STEP_14", 0.65f },
            { "GLITCH_FXROW2_TYPE", 13.0f },
            { "GLITCH_FXROW2_STEP_6", 0.45f }, { "GLITCH_FXROW2_STEP_15", 0.50f },
            { "AMP_ATTACK", 0.004f }, { "AMP_DECAY", 0.50f }, { "AMP_SUSTAIN", 0.88f }, { "AMP_RELEASE", 0.35f },
            { "MASTER_GAIN_DB", -2.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.glitch.acid-stutter", "FX  Acid Glitch Throw",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 45.0f }, { "PITCH_BEND_RANGE", 12.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 3.0f },
            { "OSC1_WT_POS", 0.32f }, { "OSC1_WT_WARP_MODE", 1.0f }, { "OSC1_WT_WARP", 0.25f },
            { "OSC1_LEVEL", 0.90f }, { "OSC2_ENABLE", 0.0f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 4.0f }, { "FILTER_SLOPE", 1.0f },
            { "FILTER_CUTOFF", 420.0f }, { "FILTER_RES", 5.2f }, { "FILTER_ENV_DEPTH", 0.65f },
            { "FILTER_DRIVE", 14.0f }, { "FILTER_FAT", 0.45f }, { "FILTER_KEYTRACK", 0.35f },
            { "GLITCH_ENABLE", 1.0f }, { "GLITCH_SYNC", 1.0f }, { "GLITCH_DIVISION", 6.0f },
            { "GLITCH_GROOVE", 3.0f }, { "GLITCH_INTERVALS", 5.0f },
            { "GLITCH_CHOP", 0.58f }, { "GLITCH_GRAIN_MS", 32.0f }, { "GLITCH_GATE", 0.74f },
            { "GLITCH_GATE_GRID", 4.0f }, { "GLITCH_GATE_STEPS", 15.0f },
            { "GLITCH_GATE_LEN", 0.52f }, { "GLITCH_GATE_SMOOTH", 0.12f },
            { "GLITCH_SWING", 0.06f }, { "GLITCH_SOFT", 0.14f },
            { "GLITCH_TGATE_STEP_0", 1.0f }, { "GLITCH_TGATE_STEP_1", 1.0f }, { "GLITCH_TGATE_STEP_2", 0.0f }, { "GLITCH_TGATE_STEP_3", 1.0f },
            { "GLITCH_TGATE_STEP_4", 0.0f }, { "GLITCH_TGATE_STEP_5", 1.0f }, { "GLITCH_TGATE_STEP_6", 1.0f }, { "GLITCH_TGATE_STEP_7", 0.0f },
            { "GLITCH_TGATE_STEP_8", 1.0f }, { "GLITCH_TGATE_STEP_9", 0.0f }, { "GLITCH_TGATE_STEP_10", 1.0f }, { "GLITCH_TGATE_STEP_11", 1.0f },
            { "GLITCH_TGATE_STEP_12", 0.0f }, { "GLITCH_TGATE_STEP_13", 1.0f }, { "GLITCH_TGATE_STEP_14", 0.0f }, { "GLITCH_TGATE_STEP_15", 1.0f },
            { "GLITCH_TGATE_STEP_R_0", 1.0f }, { "GLITCH_TGATE_STEP_R_1", 0.0f }, { "GLITCH_TGATE_STEP_R_2", 1.0f }, { "GLITCH_TGATE_STEP_R_3", 1.0f },
            { "GLITCH_TGATE_STEP_R_4", 0.0f }, { "GLITCH_TGATE_STEP_R_5", 1.0f }, { "GLITCH_TGATE_STEP_R_6", 0.0f }, { "GLITCH_TGATE_STEP_R_7", 1.0f },
            { "GLITCH_TGATE_STEP_R_8", 1.0f }, { "GLITCH_TGATE_STEP_R_9", 1.0f }, { "GLITCH_TGATE_STEP_R_10", 0.0f }, { "GLITCH_TGATE_STEP_R_11", 1.0f },
            { "GLITCH_TGATE_STEP_R_12", 0.0f }, { "GLITCH_TGATE_STEP_R_13", 1.0f }, { "GLITCH_TGATE_STEP_R_14", 1.0f }, { "GLITCH_TGATE_STEP_R_15", 0.0f },
            { "GLITCH_COMP", 0.80f }, { "GLITCH_REV_WET", 0.58f }, { "GLITCH_REV_AUTO", 0.95f },
            { "GLITCH_MELODY", 0.65f },
            { "GLITCH_BYPASS_2", 1.0f }, { "GLITCH_BYPASS_4", 1.0f }, { "GLITCH_BYPASS_6", 1.0f },
            { "GLITCH_BYPASS_7", 1.0f }, { "GLITCH_BYPASS_8", 1.0f }, { "GLITCH_BYPASS_9", 1.0f },
            { "FX_STUTTER_ENABLE", 1.0f }, { "FX_STUTTER_MODE", 4.0f }, { "FX_STUTTER_RATE", 0.66f },
            { "FX_STUTTER_GATE", 0.74f }, { "FX_STUTTER_FDBK", 0.32f }, { "FX_STUTTER_MIX", 0.32f },
            { "FXS_STUTTER_MODE", 4.0f }, { "FXS_STUTTER_RATE", 0.66f }, { "FXS_STUTTER_GATE", 0.74f }, { "FXS_STUTTER_FDBK", 0.32f },
            { "FXS_RING_MODE", 2.0f }, { "FXS_RING_FREQ", 95.0f },
            { "GLITCH_FXROW1_TYPE", 10.0f },
            { "GLITCH_FXROW1_STEP_3", 0.60f }, { "GLITCH_FXROW1_STEP_7", 0.65f },
            { "GLITCH_FXROW1_STEP_11", 0.60f }, { "GLITCH_FXROW1_STEP_15", 0.70f },
            { "GLITCH_FXROW2_TYPE", 12.0f },
            { "GLITCH_FXROW2_STEP_6", 0.40f }, { "GLITCH_FXROW2_STEP_13", 0.45f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.35f }, { "AMP_SUSTAIN", 0.86f }, { "AMP_RELEASE", 0.20f },
            { "MASTER_GAIN_DB", -2.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.glitch.leap-melody", "ARP Leap Melody",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 8.0f }, { "GLIDE_TIME", 22.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f },
            { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 7.5f }, { "OSC1_STEREO_WIDTH", 0.62f },
            { "OSC1_LEVEL", 0.82f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 3.0f },
            { "OSC2_PWM_WIDTH", 0.32f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.44f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, // Ladder LP 24dB
            { "FILTER_CUTOFF", 460.0f }, { "FILTER_RES", 2.6f }, { "FILTER_ENV_DEPTH", 0.58f },
            { "FILTER_DRIVE", 8.0f }, { "FILTER_FAT", 0.38f }, { "FILTER_KEYTRACK", 0.55f }, { "FILTER_VEL", 0.30f },
            { "FILT_ATTACK", 0.002f }, { "FILT_DECAY", 0.22f }, { "FILT_SUSTAIN", 0.14f }, { "FILT_RELEASE", 0.18f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 5.0f }, // 1/16
            { "ARP_GATE", 0.58f }, { "ARP_OCTAVES", 3.0f }, { "ARP_PATTERN", 0.0f }, // Up
            { "ARP_PROGRESSION", 2.0f }, { "ARP_RESTART", 9.0f }, { "ARP_SWING", 0.18f }, { "ARP_MULTIPLY", 1.0f }, // Leap + Restart 16
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_RATE", 0.7f }, { "FX_CHORUS_MIX", 0.24f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f },
            { "FX_DELAY_FEEDBACK", 0.36f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_MIX", 0.24f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.68f }, { "FX_REVERB_MIX", 0.22f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.24f }, { "AMP_SUSTAIN", 0.32f }, { "AMP_RELEASE", 0.26f },
            { "MASTER_GAIN_DB", -1.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.glitch.berlin-repeat-arp", "ARP Berlin Repeat Arp",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 18.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 6.0f }, { "OSC1_STEREO_WIDTH", 0.40f },
            { "OSC1_LEVEL", 0.88f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 2.0f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.56f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f }, // Fat LP 24dB
            { "FILTER_CUTOFF", 320.0f }, { "FILTER_RES", 3.4f }, { "FILTER_ENV_DEPTH", 0.64f },
            { "FILTER_DRIVE", 12.0f }, { "FILTER_FAT", 0.45f }, { "FILTER_KEYTRACK", 0.50f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.16f }, { "FILT_SUSTAIN", 0.08f }, { "FILT_RELEASE", 0.12f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 5.0f }, // 1/16
            { "ARP_GATE", 0.48f }, { "ARP_OCTAVES", 3.0f }, { "ARP_PATTERN", 0.0f },
            { "ARP_PROGRESSION", 3.0f }, { "ARP_RESTART", 6.0f }, { "ARP_SWING", 0.14f }, { "ARP_MULTIPLY", 1.0f }, // Repeat + Restart 8
            { "FX_TAPE_ENABLE", 1.0f }, { "FX_TAPE_MODE", 2.0f }, { "FX_TAPE_SPEED", 0.55f },
            { "FX_TAPE_FLUTTER", 0.28f }, { "FX_TAPE_MIX", 0.22f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 13.0f },
            { "FX_DELAY_FEEDBACK", 0.34f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_MIX", 0.22f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.18f }, { "AMP_SUSTAIN", 0.25f }, { "AMP_RELEASE", 0.14f },
            { "MASTER_GAIN_DB", 1.5f }
        }));

    // ======================================================================================================
    // V3.16 presets: built on the current feature set. Routes are written out as SOURCE / DESTINATION /
    // AMOUNT / POLARITY (1 = UNI, 2 = BI); the macros a preset leaves free get their jobs from the V3.16 pass.
    // ======================================================================================================
    using MS = ModulationMatrix::Source;
    const auto src = [](MS source) { return (float) source; };
    const auto dst = [](const char* parameterId) { return (float) ModulationMatrix::destinationForParameterId(parameterId); };
    const float allPitch = (float) ModulationMatrix::Destination::pitch;
    constexpr float uni = 1.0f, bi = 2.0f;
    // FX-Seq style bank by name, so the factory sounds read like the menus
    const auto fxSeq = [](int styleIndex) { return GlitchStepEngine::numClassicPresets + styleIndex; };

    // --- Leads ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.lead.hollow-ladder", "LD  Hollow Ladder Lead",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 70.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 1.0f }, { "OSC1_UNISON_DETUNE", 6.0f },
            { "OSC1_STEREO_WIDTH", 0.35f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.22f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 900.0f }, { "FILTER_RES", 2.4f },
            { "FILTER_ENV_DEPTH", 0.35f }, { "FILTER_DRIVE", 9.0f }, { "FILTER_FAT", 0.25f }, { "FILTER_KEYTRACK", 0.50f },
            { "FILT_ATTACK", 0.004f }, { "FILT_DECAY", 0.45f }, { "FILT_SUSTAIN", 0.35f }, { "FILT_RELEASE", 0.25f },
            { "AMP_ATTACK", 0.004f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.25f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 0.0f }, { "LFO_RATE", 5.2f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_FINE") },
            { "MOD_MATRIX_1_AMOUNT", 0.06f }, { "MOD_MATRIX_1_POLARITY", bi },
            { "MOD_MATRIX_2_SOURCE", src(MS::aftertouch) }, { "MOD_MATRIX_2_DESTINATION", dst("FILTER_CUTOFF") },
            { "MOD_MATRIX_2_AMOUNT", 0.25f }, { "MOD_MATRIX_2_POLARITY", uni },
            { "FX_PITCH_ENABLE", 1.0f }, { "FX_PITCH_MODE", 1.0f }, { "FX_PITCH_FINE", 12.0f },
            { "FX_PITCH_DELAY", 18.0f }, { "FX_PITCH_FDBK", 0.0f }, { "FX_PITCH_MIX", 0.26f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_MODE", 3.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f },
            { "FX_DELAY_FEEDBACK", 0.32f }, { "FX_DELAY_MIX", 0.18f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.50f }, { "FX_REVERB_MIX", 0.14f },
            { "MASTER_GAIN_DB", -3.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.lead.sync-sweep", "LD  Sync Sweep Lead",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 40.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 0.0f }, { "OSC1_WT_POS", 0.33f },
            { "OSC1_WT_WARP_MODE", 1.0f }, { "OSC1_WT_WARP", 0.20f }, { "OSC1_LEVEL", 0.85f },
            { "OSC1_UNISON_VOICES", 1.0f }, { "OSC1_UNISON_DETUNE", 5.0f }, { "OSC1_STEREO_WIDTH", 0.30f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 14.0f }, { "FILTER_CUTOFF", 2400.0f }, { "FILTER_RES", 1.4f }, { "FILTER_DRIVE", 8.0f },
            { "FILTER_ENV_DEPTH", 0.20f }, { "FILTER_KEYTRACK", 0.40f },
            { "MOD2_ATTACK", 0.001f }, { "MOD2_DECAY", 0.35f }, { "MOD2_SUSTAIN", 0.20f }, { "MOD2_RELEASE", 0.20f },
            { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope2) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_WT_WARP") },
            { "MOD_MATRIX_1_AMOUNT", 0.55f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "MOD_MATRIX_2_SOURCE", src(MS::macro2) }, { "MOD_MATRIX_2_DESTINATION", dst("OSC1_WT_WARP") },
            { "MOD_MATRIX_2_AMOUNT", 0.40f }, { "MOD_MATRIX_2_POLARITY", uni },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.20f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 5.0f }, { "FX_DIST_DRIVE", 0.30f }, { "FX_DIST_MIX", 0.40f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 5.0f },
            { "FX_DELAY_FEEDBACK", 0.28f }, { "FX_DELAY_MIX", 0.15f },
            { "MASTER_GAIN_DB", -3.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.lead.fm-reed", "LD  FM Reed Lead",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 50.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 4.0f }, { "OSC1_FMDEPTH", 260.0f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 3200.0f }, { "FILTER_RES", 1.0f }, { "FILTER_ENV_DEPTH", 0.15f },
            { "FILTER_DRIVE", 4.0f },
            { "MOD_ATTACK", 0.010f }, { "MOD_DECAY", 0.40f }, { "MOD_SUSTAIN", 0.30f }, { "MOD_RELEASE", 0.20f },
            { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_FMDEPTH") },
            { "MOD_MATRIX_1_AMOUNT", 0.25f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "MOD_MATRIX_2_SOURCE", src(MS::velocity) }, { "MOD_MATRIX_2_DESTINATION", dst("OSC1_FMDEPTH") },
            { "MOD_MATRIX_2_AMOUNT", 0.15f }, { "MOD_MATRIX_2_POLARITY", uni },
            { "AMP_ATTACK", 0.015f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.80f }, { "AMP_RELEASE", 0.22f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MODE", 1.0f }, { "FX_CHORUS_MIX", 0.25f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.45f }, { "FX_REVERB_MIX", 0.15f },
            { "MASTER_GAIN_DB", -5.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.lead.formant-talk", "LD  Formant Talk Lead",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 60.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 4.0f }, { "OSC1_WT_POS", 0.30f }, { "OSC1_LEVEL", 0.85f },
            { "OSC1_UNISON_VOICES", 1.0f }, { "OSC1_UNISON_DETUNE", 4.0f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.30f },
            { "FILTER_TYPE", 11.0f }, { "FILTER_CUTOFF", 1200.0f }, { "FILTER_RES", 2.0f }, { "FILTER_ENV_DEPTH", 0.20f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 4.0f }, { "LFO_SHAPE", 1.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_WT_POS") },
            { "MOD_MATRIX_1_AMOUNT", 0.25f }, { "MOD_MATRIX_1_POLARITY", bi },
            { "AMP_ATTACK", 0.006f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.25f },
            { "FX_FORMANT_ENABLE", 1.0f }, { "FX_FORMANT_MODE", 0.0f }, { "FX_FORMANT_VOWEL", 0.40f },
            { "FX_FORMANT_RES", 0.55f }, { "FX_FORMANT_ENV", 0.38f }, { "FX_FORMANT_MIX", 0.40f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_MODE", 3.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 4.0f },
            { "FX_DELAY_FEEDBACK", 0.30f }, { "FX_DELAY_MIX", 0.20f },
            { "MASTER_GAIN_DB", -1.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.lead.square-pulse", "LD  Square Pulse Lead",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 25.0f },
            { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.35f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.20f },
            { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 1400.0f }, { "FILTER_RES", 1.8f },
            { "FILTER_ENV_DEPTH", 0.30f }, { "FILTER_DRIVE", 6.0f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_SYNC", 0.0f }, { "LFO2_RATE", 0.30f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo2) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_PWM_WIDTH") },
            { "MOD_MATRIX_1_AMOUNT", 0.20f }, { "MOD_MATRIX_1_POLARITY", bi },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.25f }, { "AMP_SUSTAIN", 0.80f }, { "AMP_RELEASE", 0.18f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_MODE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 5.0f },
            { "FX_DELAY_FEEDBACK", 0.30f }, { "FX_DELAY_MIX", 0.20f },
            { "MASTER_GAIN_DB", -1.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.lead.dark-reese", "LD  Dark Reese Lead",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 90.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 4.0f }, { "OSC1_UNISON_DETUNE", 14.0f },
            { "OSC1_STEREO_WIDTH", 0.60f }, { "OSC1_LEVEL", 0.70f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_UNISON_VOICES", 2.0f },
            { "OSC2_UNISON_DETUNE", 8.0f }, { "OSC2_LEVEL", 0.45f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 1200.0f }, { "FILTER_RES", 1.5f },
            { "FILTER_ENV_DEPTH", 0.25f }, { "FILTER_DRIVE", 10.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 0.0f }, { "LFO_RATE", 0.20f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_1_DESTINATION", dst("FILTER_CUTOFF") },
            { "MOD_MATRIX_1_AMOUNT", 0.10f }, { "MOD_MATRIX_1_POLARITY", bi },
            { "AMP_ATTACK", 0.006f }, { "AMP_DECAY", 0.40f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.30f },
            { "FX_PITCH_ENABLE", 1.0f }, { "FX_PITCH_MODE", 4.0f }, { "FX_PITCH_FINE", 16.0f },
            { "FX_PITCH_DELAY", 20.0f }, { "FX_PITCH_FDBK", 0.0f }, { "FX_PITCH_MIX", 0.28f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.60f }, { "FX_REVERB_DAMP", 0.65f }, { "FX_REVERB_MIX", 0.18f },
            { "MASTER_GAIN_DB", -3.5f }
        }));

    // --- Pads ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pad.glass-ensemble", "PAD Glass Ensemble Pad",
        {
            { "VOICE_COUNT", 12.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 6.0f }, { "OSC1_WT_POS", 0.40f }, { "OSC1_LEVEL", 0.65f },
            { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 10.0f }, { "OSC1_STEREO_WIDTH", 0.80f },
            { "OSC1_PHASE_RANDOM", 0.80f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.15f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 2400.0f }, { "FILTER_RES", 0.9f }, { "FILTER_ENV_DEPTH", 0.15f },
            { "FILT_ATTACK", 0.80f }, { "FILT_DECAY", 1.50f }, { "FILT_SUSTAIN", 0.60f }, { "FILT_RELEASE", 2.0f },
            { "AMP_ATTACK", 0.80f }, { "AMP_DECAY", 1.50f }, { "AMP_SUSTAIN", 0.80f }, { "AMP_RELEASE", 2.2f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 0.0f }, { "LFO_RATE", 0.12f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_WT_POS") },
            { "MOD_MATRIX_1_AMOUNT", 0.20f }, { "MOD_MATRIX_1_POLARITY", bi },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MODE", 2.0f }, { "FX_CHORUS_MIX", 0.35f },
            { "FX_GRAIN_ENABLE", 1.0f }, { "FX_GRAIN_MODE", 1.0f }, { "FX_GRAIN_SIZE", 75.0f },
            { "FX_GRAIN_DENSITY", 0.72f }, { "FX_GRAIN_PITCH", 12.0f }, { "FX_GRAIN_SCATTER", 0.35f },
            { "FX_GRAIN_FDBK", 0.25f }, { "FX_GRAIN_SPREAD", 0.75f }, { "FX_GRAIN_MIX", 0.26f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.80f }, { "FX_REVERB_MIX", 0.32f }, { "FX_REVERB_PREDELAY", 40.0f },
            { "MASTER_GAIN_DB", -4.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pad.warm-analog", "PAD Warm Analog Pad",
        {
            { "VOICE_COUNT", 12.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 9.0f },
            { "OSC1_STEREO_WIDTH", 0.70f }, { "OSC1_PHASE_RANDOM", 0.70f }, { "OSC1_LEVEL", 0.60f },
            { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PITCH", 0.0f }, { "OSC2_FINE", 0.08f }, { "OSC2_PWM_WIDTH", 0.40f },
            { "OSC2_LEVEL", 0.45f }, { "OSC2_STEREO_WIDTH", 0.50f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 900.0f }, { "FILTER_RES", 1.2f },
            { "FILTER_ENV_DEPTH", 0.25f }, { "FILTER_DRIVE", 4.0f },
            { "FILT_ATTACK", 0.90f }, { "FILT_DECAY", 2.0f }, { "FILT_SUSTAIN", 0.50f }, { "FILT_RELEASE", 2.0f },
            { "AMP_ATTACK", 0.60f }, { "AMP_DECAY", 1.20f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 2.0f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_SYNC", 0.0f }, { "LFO2_RATE", 0.25f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo2) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC2_PWM_WIDTH") },
            { "MOD_MATRIX_1_AMOUNT", 0.20f }, { "MOD_MATRIX_1_POLARITY", bi },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MODE", 2.0f }, { "FX_CHORUS_MIX", 0.30f },
            { "FX_TAPE_ENABLE", 1.0f }, { "FX_TAPE_MODE", 2.0f }, { "FX_TAPE_SPEED", 0.38f },
            { "FX_TAPE_FLUTTER", 0.42f }, { "FX_TAPE_MIX", 0.20f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.70f }, { "FX_REVERB_MIX", 0.25f },
            { "MASTER_GAIN_DB", -5.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pad.dark-choir", "PAD Dark Choir Pad",
        {
            { "VOICE_COUNT", 12.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 15.0f }, { "OSC1_WT_POS", 0.20f }, { "OSC1_LEVEL", 0.70f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 8.0f }, { "OSC1_STEREO_WIDTH", 0.70f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.25f },
            { "FILTER_TYPE", 11.0f }, { "FILTER_CUTOFF", 800.0f }, { "FILTER_RES", 1.8f }, { "FILTER_ENV_DEPTH", 0.10f },
            { "AMP_ATTACK", 1.20f }, { "AMP_DECAY", 1.50f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 3.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 2.0f }, { "LFO_SHAPE", 1.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_WT_POS") },
            { "MOD_MATRIX_1_AMOUNT", 0.30f }, { "MOD_MATRIX_1_POLARITY", bi },
            { "FX_PITCH_ENABLE", 1.0f }, { "FX_PITCH_MODE", 1.0f }, { "FX_PITCH_FINE", 16.0f },
            { "FX_PITCH_DELAY", 24.0f }, { "FX_PITCH_FDBK", 0.0f }, { "FX_PITCH_MIX", 0.28f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.85f }, { "FX_REVERB_DAMP", 0.60f }, { "FX_REVERB_MIX", 0.35f },
            { "MASTER_GAIN_DB", -6.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pad.shimmer-drift", "PAD Shimmer Drift Pad",
        {
            { "VOICE_COUNT", 12.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 5.0f }, { "OSC1_UNISON_DETUNE", 18.0f },
            { "OSC1_STEREO_WIDTH", 0.90f }, { "OSC1_PHASE_RANDOM", 1.0f }, { "OSC1_LEVEL", 0.55f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1600.0f }, { "FILTER_RES", 0.8f }, { "FILTER_ENV_DEPTH", 0.10f },
            { "AMP_ATTACK", 1.50f }, { "AMP_DECAY", 2.0f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 3.0f },
            { "FX_GRAIN_ENABLE", 1.0f }, { "FX_GRAIN_MODE", 4.0f }, { "FX_GRAIN_SIZE", 95.0f },
            { "FX_GRAIN_DENSITY", 0.75f }, { "FX_GRAIN_SCATTER", 0.40f }, { "FX_GRAIN_FDBK", 0.30f },
            { "FX_GRAIN_SPREAD", 0.80f }, { "FX_GRAIN_MIX", 0.30f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_MODE", 5.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 13.0f },
            { "FX_DELAY_FEEDBACK", 0.55f }, { "FX_DELAY_MIX", 0.25f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.80f }, { "FX_REVERB_MIX", 0.30f },
            { "MASTER_GAIN_DB", 0.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pad.phase-tide", "PAD Phase Tide Pad",
        {
            { "VOICE_COUNT", 12.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 7.0f },
            { "OSC1_STEREO_WIDTH", 0.60f }, { "OSC1_LEVEL", 0.60f },
            { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", 0.0f }, { "OSC2_FINE", -0.06f }, { "OSC2_LEVEL", 0.35f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1800.0f }, { "FILTER_RES", 1.0f }, { "FILTER_ENV_DEPTH", 0.10f },
            { "AMP_ATTACK", 0.70f }, { "AMP_DECAY", 1.50f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 2.5f },
            { "FX_PHASER_ENABLE", 1.0f }, { "FX_PHASER_SYNC", 1.0f }, { "FX_PHASER_DIVISION", 2.0f },
            { "FX_PHASER_DEPTH", 0.70f }, { "FX_PHASER_FDBK", 0.50f }, { "FX_PHASER_MIX", 0.50f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.70f }, { "FX_REVERB_MIX", 0.25f },
            // Phaser before the reverb, so the tail is not swept
            { "FX_SLOT_1", 0.0f }, { "FX_SLOT_2", 4.0f }, { "FX_SLOT_3", 1.0f }, { "FX_SLOT_4", 2.0f },
            { "FX_SLOT_5", 3.0f }, { "FX_SLOT_6", 6.0f }, { "FX_SLOT_7", 7.0f }, { "FX_SLOT_8", 9.0f },
            { "MASTER_GAIN_DB", -4.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pad.breath-air", "PAD Breath Air Pad",
        {
            { "VOICE_COUNT", 12.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 11.0f },
            { "OSC1_STEREO_WIDTH", 0.80f }, { "OSC1_LEVEL", 0.55f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", 0.0f }, { "OSC2_LEVEL", 0.40f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_LEVEL", 0.05f }, { "OSC3_STEREO_WIDTH", 1.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 3000.0f }, { "FILTER_RES", 0.7f }, { "FILTER_ENV_DEPTH", 0.0f },
            { "AMP_ATTACK", 1.0f }, { "AMP_DECAY", 1.5f }, { "AMP_SUSTAIN", 0.70f }, { "AMP_RELEASE", 3.0f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 0.0f }, { "LFO_RATE", 0.08f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_1_DESTINATION", dst("FILTER_CUTOFF") },
            { "MOD_MATRIX_1_AMOUNT", 0.15f }, { "MOD_MATRIX_1_POLARITY", bi },
            { "FX_GRAIN_ENABLE", 1.0f }, { "FX_GRAIN_MODE", 0.0f }, { "FX_GRAIN_SIZE", 120.0f },
            { "FX_GRAIN_DENSITY", 0.70f }, { "FX_GRAIN_SCATTER", 0.40f }, { "FX_GRAIN_FDBK", 0.25f },
            { "FX_GRAIN_SPREAD", 0.80f }, { "FX_GRAIN_MIX", 0.26f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.75f }, { "FX_REVERB_MIX", 0.30f },
            { "MASTER_GAIN_DB", -1.5f }
        }));

    // --- Plucks ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pluck.fm-bell", "PLK FM Bell Pluck",
        {
            { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 5.0f }, { "OSC1_FMDEPTH", 400.0f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 6000.0f }, { "FILTER_RES", 0.8f }, { "FILTER_ENV_DEPTH", 0.0f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.35f }, { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.30f },
            { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_FMDEPTH") },
            { "MOD_MATRIX_1_AMOUNT", 0.35f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.60f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.50f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_MODE", 2.0f }, { "FX_DELAY_FILTER", 2600.0f }, { "FX_DELAY_RES", 0.20f },
            { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f }, { "FX_DELAY_FEEDBACK", 0.35f }, { "FX_DELAY_MIX", 0.20f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.55f }, { "FX_REVERB_MIX", 0.15f },
            { "MASTER_GAIN_DB", 1.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pluck.muted-saw", "PLK Muted Saw Pluck",
        {
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 1.0f }, { "OSC1_UNISON_DETUNE", 5.0f },
            { "OSC1_STEREO_WIDTH", 0.30f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", 0.0f }, { "OSC2_FINE", 0.07f }, { "OSC2_LEVEL", 0.35f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 300.0f }, { "FILTER_RES", 1.8f },
            { "FILTER_ENV_DEPTH", 0.65f }, { "FILTER_DRIVE", 6.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.18f }, { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.15f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.32f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.20f },
            { "FX_TAPE_ENABLE", 1.0f }, { "FX_TAPE_MODE", 2.0f }, { "FX_TAPE_SPEED", 0.45f },
            { "FX_TAPE_FLUTTER", 0.32f }, { "FX_TAPE_MIX", 0.20f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 15.0f },
            { "FX_DELAY_FEEDBACK", 0.30f }, { "FX_DELAY_MIX", 0.15f },
            { "MASTER_GAIN_DB", 8.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pluck.glass-tick", "PLK Glass Tick Pluck",
        {
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 6.0f }, { "OSC1_WT_POS", 0.60f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 5000.0f }, { "FILTER_RES", 1.0f }, { "FILTER_ENV_DEPTH", 0.0f },
            { "MOD2_ATTACK", 0.001f }, { "MOD2_DECAY", 0.20f }, { "MOD2_SUSTAIN", 0.0f }, { "MOD2_RELEASE", 0.10f },
            { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope2) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_WT_POS") },
            { "MOD_MATRIX_1_AMOUNT", -0.40f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.18f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.15f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_MODE", 2.0f }, { "FX_DELAY_FILTER", 3000.0f },
            { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 6.0f }, { "FX_DELAY_FEEDBACK", 0.40f }, { "FX_DELAY_MIX", 0.25f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.50f }, { "FX_REVERB_MIX", 0.18f },
            { "MASTER_GAIN_DB", 1.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pluck.rubber-square", "PLK Rubber Square Pluck",
        {
            { "OSC1_WAVETYPE", 2.0f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.40f },
            { "FILTER_TYPE", 4.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 400.0f }, { "FILTER_RES", 3.5f },
            { "FILTER_ENV_DEPTH", 0.55f }, { "FILTER_DRIVE", 8.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.16f }, { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.12f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.06f }, { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.05f },
            { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope) }, { "MOD_MATRIX_1_DESTINATION", allPitch },
            { "MOD_MATRIX_1_AMOUNT", 0.10f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.25f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.15f },
            { "FX_TRANS_ENABLE", 1.0f }, { "FX_TRANS_MODE", 2.0f }, { "FX_TRANS_ATTACK", 0.40f },
            { "FX_TRANS_SENS", 0.55f }, { "FX_TRANS_DRIVE", 0.15f }, { "FX_TRANS_MIX", 0.60f },
            { "MASTER_GAIN_DB", 5.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pluck.comb-string", "PLK Comb String Pluck",
        {
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_ENABLE", 0.0f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_LEVEL", 0.12f },
            { "FILTER_TYPE", 9.0f }, { "FILTER_CUTOFF", 600.0f }, { "FILTER_RES", 3.0f }, { "FILTER_ENV_DEPTH", 0.30f },
            { "FILTER_KEYTRACK", 1.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.30f }, { "FILT_SUSTAIN", 0.10f }, { "FILT_RELEASE", 0.30f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.50f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.40f },
            { "FX_RES_ENABLE", 1.0f }, { "FX_RES_MODE", 0.0f }, { "FX_RES_PITCH", 260.0f },
            { "FX_RES_DECAY", 0.48f }, { "FX_RES_DAMP", 0.38f }, { "FX_RES_SPREAD", 0.30f }, { "FX_RES_MIX", 0.26f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.50f }, { "FX_REVERB_MIX", 0.20f },
            { "MASTER_GAIN_DB", 3.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pluck.dark-mallet", "PLK Dark Mallet Pluck",
        {
            { "OSC1_WAVETYPE", 4.0f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.30f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1800.0f }, { "FILTER_RES", 1.0f }, { "FILTER_ENV_DEPTH", 0.40f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.25f }, { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.25f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.45f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.40f },
            { "FX_TRANS_ENABLE", 1.0f }, { "FX_TRANS_MODE", 0.0f }, { "FX_TRANS_ATTACK", 0.38f },
            { "FX_TRANS_SENS", 0.50f }, { "FX_TRANS_DRIVE", 0.10f }, { "FX_TRANS_MIX", 0.60f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.60f }, { "FX_REVERB_DAMP", 0.65f }, { "FX_REVERB_MIX", 0.22f },
            { "MASTER_GAIN_DB", 1.0f }
        }));

    // --- Arp ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.arp.rolling-16", "ARP Rolling Arp 16",
        {
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.85f }, { "OSC2_WAVETYPE", 0.0f }, { "OSC2_LEVEL", 0.35f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 700.0f }, { "FILTER_RES", 2.0f },
            { "FILTER_ENV_DEPTH", 0.50f }, { "FILTER_DRIVE", 6.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.14f }, { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.10f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.20f }, { "AMP_SUSTAIN", 0.30f }, { "AMP_RELEASE", 0.10f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 5.0f }, { "ARP_PATTERN", 0.0f },
            { "ARP_OCTAVES", 1.0f }, { "ARP_GATE", 0.35f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_MODE", 2.0f }, { "FX_DELAY_FILTER", 2200.0f },
            { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f }, { "FX_DELAY_FEEDBACK", 0.30f }, { "FX_DELAY_MIX", 0.20f },
            { "MASTER_GAIN_DB", 5.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.arp.triplet-glass", "ARP Triplet Glass Arp",
        {
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 6.0f }, { "OSC1_WT_POS", 0.45f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 3500.0f }, { "FILTER_RES", 1.0f }, { "FILTER_ENV_DEPTH", 0.20f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.25f }, { "AMP_SUSTAIN", 0.20f }, { "AMP_RELEASE", 0.20f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 6.0f }, { "ARP_PATTERN", 6.0f },
            { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.40f },
            { "FX_PITCH_ENABLE", 1.0f }, { "FX_PITCH_MODE", 3.0f }, { "FX_PITCH_FINE", 10.0f },
            { "FX_PITCH_DELAY", 20.0f }, { "FX_PITCH_FDBK", 0.15f }, { "FX_PITCH_MIX", 0.22f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 4.0f },
            { "FX_DELAY_FEEDBACK", 0.35f }, { "FX_DELAY_MIX", 0.20f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.55f }, { "FX_REVERB_MIX", 0.18f },
            { "MASTER_GAIN_DB", -5.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.arp.dotted-pulse", "ARP Dotted Pulse Arp",
        {
            { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.30f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_LEVEL", 0.30f },
            { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 900.0f }, { "FILTER_RES", 1.6f },
            { "FILTER_ENV_DEPTH", 0.40f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.20f }, { "FILT_SUSTAIN", 0.10f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.22f }, { "AMP_SUSTAIN", 0.40f }, { "AMP_RELEASE", 0.12f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 3.0f }, { "ARP_PATTERN", 5.0f },
            { "ARP_OCTAVES", 1.0f }, { "ARP_GATE", 0.40f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 5.0f },
            { "FX_DELAY_FEEDBACK", 0.28f }, { "FX_DELAY_MIX", 0.18f },
            { "MASTER_GAIN_DB", 1.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.arp.restart-five", "ARP Restart Five Arp",
        {
            { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 4.0f }, { "OSC1_FMDEPTH", 220.0f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 2200.0f }, { "FILTER_RES", 1.2f }, { "FILTER_ENV_DEPTH", 0.30f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.18f }, { "FILT_SUSTAIN", 0.10f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.22f }, { "AMP_SUSTAIN", 0.20f }, { "AMP_RELEASE", 0.15f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 5.0f }, { "ARP_PATTERN", 0.0f },
            { "ARP_OCTAVES", 3.0f }, { "ARP_RESTART", 3.0f }, { "ARP_GATE", 0.30f }, { "ARP_SWING", 0.15f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.50f }, { "FX_REVERB_MIX", 0.18f },
            { "MASTER_GAIN_DB", -4.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.arp.octave-bounce", "ARP Octave Bounce Arp",
        {
            { "OSC1_WAVETYPE", 2.0f }, { "OSC1_LEVEL", 0.80f }, { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 4.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 600.0f }, { "FILTER_RES", 3.0f },
            { "FILTER_ENV_DEPTH", 0.50f }, { "FILTER_DRIVE", 8.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.15f }, { "FILT_SUSTAIN", 0.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.20f }, { "AMP_SUSTAIN", 0.30f }, { "AMP_RELEASE", 0.10f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 5.0f }, { "ARP_PATTERN", 2.0f },
            { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.45f },
            { "MASTER_GAIN_DB", 0.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.arp.random-drops", "ARP Random Drops Arp",
        {
            { "OSC1_WAVETYPE", 0.0f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2TYPE", 2.0f }, { "OSC2_FM_RATIO", 6.0f }, { "OSC2_FMDEPTH", 150.0f }, { "OSC2_PITCH", 12.0f },
            { "OSC2_LEVEL", 0.25f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 2500.0f }, { "FILTER_RES", 0.9f }, { "FILTER_ENV_DEPTH", 0.20f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.10f }, { "AMP_RELEASE", 0.30f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 4.0f }, { "ARP_PATTERN", 4.0f },
            { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.25f }, { "ARP_SWING", 0.30f },
            { "FX_STUTTER_ENABLE", 1.0f }, { "FX_STUTTER_MODE", 1.0f }, { "FX_STUTTER_RATE", 0.55f },
            { "FX_STUTTER_PITCH", 12.0f }, { "FX_STUTTER_FDBK", 0.30f }, { "FX_STUTTER_MIX", 0.26f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 13.0f },
            { "FX_DELAY_FEEDBACK", 0.45f }, { "FX_DELAY_MIX", 0.30f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.65f }, { "FX_REVERB_MIX", 0.25f },
            { "MASTER_GAIN_DB", -5.0f }
        }));

    // --- General ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.general.electric-keys", "KEY Electric Keys",
        {
            { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 2.0f }, { "OSC1_FMDEPTH", 180.0f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 4000.0f }, { "FILTER_RES", 0.8f }, { "FILTER_ENV_DEPTH", 0.0f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.80f }, { "MOD_SUSTAIN", 0.10f }, { "MOD_RELEASE", 0.30f },
            { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_FMDEPTH") },
            { "MOD_MATRIX_1_AMOUNT", 0.30f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "MOD_MATRIX_2_SOURCE", src(MS::velocity) }, { "MOD_MATRIX_2_DESTINATION", dst("OSC1_FMDEPTH") },
            { "MOD_MATRIX_2_AMOUNT", 0.20f }, { "MOD_MATRIX_2_POLARITY", uni },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 1.20f }, { "AMP_SUSTAIN", 0.30f }, { "AMP_RELEASE", 0.40f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MIX", 0.25f },
            { "FX_TAPE_ENABLE", 1.0f }, { "FX_TAPE_MODE", 2.0f }, { "FX_TAPE_SPEED", 0.40f },
            { "FX_TAPE_FLUTTER", 0.34f }, { "FX_TAPE_MIX", 0.20f },
            { "FX_TREM_ENABLE", 1.0f }, { "FX_TREM_SYNC", 1.0f }, { "FX_TREM_DIVISION", 5.0f }, { "FX_TREM_DEPTH", 0.25f },
            { "FX_TREM_STEREO", 1.0f },
            { "MASTER_GAIN_DB", 4.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.general.drawbar-organ", "KEY Drawbar Organ",
        {
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 9.0f }, { "OSC1_WT_POS", 0.50f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 6000.0f }, { "FILTER_RES", 0.7f }, { "FILTER_ENV_DEPTH", 0.0f },
            { "FILTER_KEYTRACK", 0.0f },
            { "AMP_ATTACK", 0.005f }, { "AMP_DECAY", 0.10f }, { "AMP_SUSTAIN", 1.0f }, { "AMP_RELEASE", 0.08f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MODE", 4.0f }, { "FX_CHORUS_MIX", 0.40f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.40f }, { "FX_REVERB_MIX", 0.12f },
            { "MASTER_GAIN_DB", -4.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.general.brass-stab", "KEY Brass Stab",
        {
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 8.0f },
            { "OSC1_STEREO_WIDTH", 0.50f }, { "OSC1_LEVEL", 0.75f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", 0.0f }, { "OSC2_FINE", 0.05f }, { "OSC2_LEVEL", 0.40f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 600.0f }, { "FILTER_RES", 1.2f },
            { "FILTER_ENV_DEPTH", 0.55f },
            { "FILT_ATTACK", 0.030f }, { "FILT_DECAY", 0.35f }, { "FILT_SUSTAIN", 0.30f }, { "FILT_RELEASE", 0.20f },
            { "AMP_ATTACK", 0.010f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.70f }, { "AMP_RELEASE", 0.20f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.45f }, { "FX_REVERB_MIX", 0.15f },
            { "MASTER_GAIN_DB", -5.5f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.general.bell-keys", "KEY Bell Partial Keys",
        {
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 18.0f }, { "OSC1_WT_POS", 0.40f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", 0.0f }, { "OSC2_LEVEL", 0.30f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 5000.0f }, { "FILTER_RES", 0.8f }, { "FILTER_ENV_DEPTH", 0.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 2.0f }, { "AMP_SUSTAIN", 0.10f }, { "AMP_RELEASE", 1.2f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.60f }, { "FX_REVERB_MIX", 0.20f },
            { "MASTER_GAIN_DB", -3.0f }
        }));
    // --- Piano: a concert grand, and the pieces it plays ---
    // Hammer and strings: a 1:1 FM tone whose upper partials are struck in and fall away (harder notes hit
    // brighter), a triangle for the body, a short click for the hammer, two strings a note that beat gently.
    // A struck string has no sustain: it falls for seconds, the bass longer than the treble, and stops short
    // when the damper falls. The keyboard keeps the bass round and the treble clear; a concert hall around it.
    const std::vector<std::pair<const char*, float>> grandPiano {
        { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 16.0f }, { "VELOCITY_SENSITIVITY", 1.0f }, { "GLIDE_TIME", 0.0f },
        { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 2.0f }, { "OSC1_FMDEPTH", 60.0f }, { "OSC1_LEVEL", 0.40f },
        { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 1.6f }, { "OSC1_STEREO_WIDTH", 0.40f },
        { "OSC2_WAVETYPE", 4.0f }, { "OSC2_LEVEL", 0.42f }, { "OSC2_UNISON_VOICES", 2.0f },
        { "OSC2_UNISON_DETUNE", 1.2f }, { "OSC2_STEREO_WIDTH", 0.45f },
        { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 6.0f }, { "OSC3_SAMPLE_INDEX", 1.0f }, { "OSC3_LEVEL", 0.05f },
        { "FILTER2_ENABLE", 0.0f }, { "OSC1_FILTER2_ENABLE", 0.0f }, { "OSC2_FILTER2_ENABLE", 0.0f },
        { "OSC3_FILTER2_ENABLE", 0.0f },
        { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1700.0f }, { "FILTER_RES", 0.3f }, { "FILTER_ENV_DEPTH", 0.55f },
        { "FILTER_KEYTRACK", 0.90f }, { "FILTER_VEL", 0.85f },
        { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 1.80f }, { "FILT_SUSTAIN", 0.10f }, { "FILT_RELEASE", 0.35f },
        // The strike: the FM's brightness and the bright layer's level fall away in the first half second
        { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.35f }, { "MOD_SUSTAIN", 0.0f }, { "MOD_RELEASE", 0.30f },
        { "MOD2_ATTACK", 0.001f }, { "MOD2_DECAY", 0.55f }, { "MOD2_SUSTAIN", 0.0f }, { "MOD2_RELEASE", 0.30f },
        { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_FMDEPTH") },
        { "MOD_MATRIX_1_AMOUNT", 0.45f }, { "MOD_MATRIX_1_POLARITY", uni },
        { "MOD_MATRIX_2_SOURCE", src(MS::velocity) }, { "MOD_MATRIX_2_DESTINATION", dst("OSC1_FMDEPTH") },
        { "MOD_MATRIX_2_AMOUNT", 0.70f }, { "MOD_MATRIX_2_POLARITY", uni },
        { "MOD_MATRIX_3_SOURCE", src(MS::modEnvelope2) }, { "MOD_MATRIX_3_DESTINATION", dst("OSC1_LEVEL") },
        { "MOD_MATRIX_3_AMOUNT", 0.30f }, { "MOD_MATRIX_3_POLARITY", uni },
        // Higher notes fall sooner
        { "MOD_MATRIX_4_SOURCE", src(MS::keyTrack) }, { "MOD_MATRIX_4_DESTINATION", dst("AMP_DECAY") },
        { "MOD_MATRIX_4_AMOUNT", -0.30f }, { "MOD_MATRIX_4_POLARITY", bi },
        // A harder strike also brings more of the bright layer
        { "MOD_MATRIX_5_SOURCE", src(MS::velocity) }, { "MOD_MATRIX_5_DESTINATION", dst("OSC1_LEVEL") },
        { "MOD_MATRIX_5_AMOUNT", 0.25f }, { "MOD_MATRIX_5_POLARITY", uni },
        { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 5.0f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.40f },
        // A concert hall: body below 140 Hz, the edge taken off the upper mids
        { "FX_EQ_ENABLE", 1.0f }, { "FX_EQ_LOW", 2.5f }, { "FX_EQ_MID", -1.5f }, { "FX_EQ_MIDFREQ", 3000.0f },
        { "FX_EQ_HIGH", 0.0f },
        { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.86f }, { "FX_REVERB_MIX", 0.28f },
        { "FX_REVERB_PREDELAY", 25.0f },
        { "MASTER_GAIN_DB", -13.0f }
    };
    // The grand with SEQ set to play a written-out piece: hold a key (it picks the key) or press PLAY
    const auto pianoWith = [&grandPiano](std::initializer_list<std::pair<const char*, float>> extra)
    {
        auto values = grandPiano;
        values.insert(values.end(), extra);
        return values;
    };
    // A written-out piece rides in its preset as a SEQ clip, in steps of the division the preset plays it at
    const auto withPiece = [](PresetManager::FactoryPreset preset, size_t scoreIndex)
    {
        const auto value = [&preset](const char* id)
        {
            const auto child = preset.state.getChildWithProperty("id", id);
            return child.isValid() ? (float) child.getProperty("value") : 0.0f;
        };
        const double stepQuarters = getSeqDivisionQuarters((int) value("ARPSEQ_DIVISION"), (int) value("ARP_DIVISION"));
        juce::ValueTree clip("PARAM");
        clip.setProperty("id", SeqClip::stateId, nullptr);
        clip.setProperty("value", SeqClip::toText(SeqClip::fromScore(SeqScores::all()[scoreIndex], stepQuarters)), nullptr);
        preset.state.appendChild(clip, nullptr);
        return preset;
    };
    factoryPresets.push_back(makeFactoryPreset("factory.piano.concert-grand", "PNO Concert Grand", grandPiano));
    // The D-flat nocturne (an original in Chopin's manner): MULTIPLY 0.65 puts a 12/8 bar at about 4.8 s at
    // 120 BPM, a pass about 2:05
    factoryPresets.push_back(withPiece(makeFactoryPreset(
        "factory.general.nocturne-d-flat", "PNO Nocturne in D-flat",
        pianoWith({
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_DIVISION", seqDiv("1/16") }, { "ARPSEQ_SYNC", 1.0f }, { "ARPSEQ_MULTIPLY", 0.65f },
            { "ARPSEQ_RETRIGGER", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_METER", 0.0f },
            { "ARPSEQ_GATE", 0.55f }, { "ARPSEQ_SWING", 0.0f }, { "ARP_ENABLE", 0.0f }
        })), 0));
    // The opening of Chopin's Ballade No. 1 in G minor (bars 1-35, from the Mutopia Project edition, CC BY-SA 4.0:
    // see Data/SeqScoresBallade.h): MULTIPLY 1.0 keeps the edition's tempi at 120 BPM, about 2:28
    factoryPresets.push_back(withPiece(makeFactoryPreset(
        "factory.general.ballade-g-minor", "PNO Ballade No. 1 (Chopin)",
        pianoWith({
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_DIVISION", seqDiv("1/16") }, { "ARPSEQ_SYNC", 1.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARPSEQ_RETRIGGER", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_METER", 0.0f },
            { "ARPSEQ_GATE", 0.55f }, { "ARPSEQ_SWING", 0.0f }, { "ARP_ENABLE", 0.0f }
        })), 1));

    // --- Acid ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.acid.ladder-line", "AC  Acid Ladder Line",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 45.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.85f }, { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 4.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 220.0f }, { "FILTER_RES", 6.5f },
            { "FILTER_ENV_DEPTH", 0.85f }, { "FILTER_DRIVE", 12.0f }, { "FILTER_KEYTRACK", 0.25f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.20f }, { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.08f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.60f }, { "AMP_RELEASE", 0.08f },
            { "MOD_MATRIX_1_SOURCE", src(MS::velocity) }, { "MOD_MATRIX_1_DESTINATION", dst("FILTER_ENV_DEPTH") },
            { "MOD_MATRIX_1_AMOUNT", 0.12f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 5.0f }, { "FX_DIST_DRIVE", 0.30f }, { "FX_DIST_MIX", 0.35f },
            { "FX_FORMANT_ENABLE", 1.0f }, { "FX_FORMANT_MODE", 4.0f }, { "FX_FORMANT_VOWEL", 0.30f },
            { "FX_FORMANT_RES", 0.52f }, { "FX_FORMANT_ENV", 0.50f }, { "FX_FORMANT_MIX", 0.34f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", 1.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.acid.square-bite", "AC  Square Acid Bite",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 35.0f },
            { "OSC1_WAVETYPE", 2.0f }, { "OSC1_LEVEL", 0.80f }, { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 4.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 300.0f }, { "FILTER_RES", 7.0f },
            { "FILTER_ENV_DEPTH", 0.80f }, { "FILTER_DRIVE", 10.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.14f }, { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.06f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.25f }, { "AMP_SUSTAIN", 0.55f }, { "AMP_RELEASE", 0.06f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 1.0f }, { "FX_DIST_DRIVE", 0.25f }, { "FX_DIST_MIX", 0.25f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_MODE", 2.0f }, { "FX_DELAY_FILTER", 1800.0f },
            { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f }, { "FX_DELAY_FEEDBACK", 0.30f }, { "FX_DELAY_MIX", 0.15f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", 0.9f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.acid.slide-knock", "AC  Acid Slide Knock",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 55.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.85f }, { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 4.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 260.0f }, { "FILTER_RES", 6.0f },
            { "FILTER_ENV_DEPTH", 0.80f }, { "FILTER_DRIVE", 12.0f }, { "FILTER_VEL", 0.35f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.18f }, { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.06f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.60f }, { "AMP_RELEASE", 0.06f },
            { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_ACCENT", 0.70f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 5.0f }, { "FX_DIST_DRIVE", 0.35f }, { "FX_DIST_MIX", 0.40f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", 2.5f }
        }, -1, seqPattern("TEK  Slide Knock")));

    // --- Wavetable & FX ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.wt.metal-drone", "FX  Metal Chaos Drone WT",
        {
            { "VOICE_COUNT", 8.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 11.0f }, { "OSC1_WT_POS", 0.30f },
            { "OSC1_WT_WARP_MODE", 10.0f }, { "OSC1_WT_WARP", 0.20f }, { "OSC1_LEVEL", 0.70f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 9.0f }, { "OSC1_STEREO_WIDTH", 0.70f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.35f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1800.0f }, { "FILTER_RES", 1.2f }, { "FILTER_ENV_DEPTH", 0.10f },
            { "AMP_ATTACK", 0.40f }, { "AMP_DECAY", 1.0f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 1.5f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 2.0f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_SYNC", 1.0f }, { "LFO2_DIVISION", 3.0f }, { "LFO2_SHAPE", 7.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_WT_POS") },
            { "MOD_MATRIX_1_AMOUNT", 0.30f }, { "MOD_MATRIX_1_POLARITY", bi },
            { "MOD_MATRIX_2_SOURCE", src(MS::lfo2) }, { "MOD_MATRIX_2_DESTINATION", dst("OSC1_WT_WARP") },
            { "MOD_MATRIX_2_AMOUNT", 0.20f }, { "MOD_MATRIX_2_POLARITY", bi },
            { "FX_FLANGER_ENABLE", 1.0f }, { "FX_FLANGER_SYNC", 1.0f }, { "FX_FLANGER_DIVISION", 2.0f },
            { "FX_FLANGER_FDBK", 0.40f }, { "FX_FLANGER_MIX", 0.35f },
            { "FX_RES_ENABLE", 1.0f }, { "FX_RES_MODE", 4.0f }, { "FX_RES_PITCH", 145.0f },
            { "FX_RES_DECAY", 0.50f }, { "FX_RES_DAMP", 0.35f }, { "FX_RES_SPREAD", 0.45f }, { "FX_RES_MIX", 0.32f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.75f }, { "FX_REVERB_MIX", 0.28f },
            // Flanger in front of the reverb
            { "FX_SLOT_1", 0.0f }, { "FX_SLOT_2", 5.0f }, { "FX_SLOT_3", 1.0f }, { "FX_SLOT_4", 2.0f },
            { "FX_SLOT_5", 3.0f }, { "FX_SLOT_6", 6.0f }, { "FX_SLOT_7", 7.0f }, { "FX_SLOT_8", 9.0f },
            { "MASTER_GAIN_DB", -4.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.wt.growl-stab", "PLK Growl Phase Stab WT",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 30.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 14.0f }, { "OSC1_WT_POS", 0.15f }, { "OSC1_LEVEL", 0.80f },
            { "OSC1_UNISON_VOICES", 1.0f }, { "OSC1_UNISON_DETUNE", 6.0f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.45f },
            { "FILTER_TYPE", 14.0f }, { "FILTER_CUTOFF", 1400.0f }, { "FILTER_RES", 1.6f }, { "FILTER_ENV_DEPTH", 0.30f },
            { "FILTER_DRIVE", 10.0f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.30f }, { "MOD_SUSTAIN", 0.10f }, { "MOD_RELEASE", 0.15f },
            { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_WT_POS") },
            { "MOD_MATRIX_1_AMOUNT", 0.50f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.35f }, { "AMP_SUSTAIN", 0.50f }, { "AMP_RELEASE", 0.12f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 2.0f }, { "FX_DIST_DRIVE", 0.30f }, { "FX_DIST_MIX", 0.35f },
            { "FX_FORMANT_ENABLE", 1.0f }, { "FX_FORMANT_MODE", 1.0f }, { "FX_FORMANT_VOWEL", 0.22f },
            { "FX_FORMANT_RES", 0.58f }, { "FX_FORMANT_ENV", 0.52f }, { "FX_FORMANT_MIX", 0.42f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", -3.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.wt.hollow-reed", "LD  Hollow Reed WT",
        {
            { "VOICE_COUNT", 8.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 13.0f }, { "OSC1_WT_POS", 0.35f }, { "OSC1_LEVEL", 0.80f },
            { "OSC1_UNISON_VOICES", 1.0f }, { "OSC1_UNISON_DETUNE", 5.0f }, { "OSC1_STEREO_WIDTH", 0.40f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 1.0f }, { "FILTER_CUTOFF", 1100.0f }, { "FILTER_RES", 1.4f }, { "FILTER_ENV_DEPTH", 0.25f },
            { "FILT_ATTACK", 0.05f }, { "FILT_DECAY", 0.60f }, { "FILT_SUSTAIN", 0.40f },
            { "AMP_ATTACK", 0.03f }, { "AMP_DECAY", 0.50f }, { "AMP_SUSTAIN", 0.80f }, { "AMP_RELEASE", 0.40f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 0.0f }, { "LFO_RATE", 4.5f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_FINE") },
            { "MOD_MATRIX_1_AMOUNT", 0.05f }, { "MOD_MATRIX_1_POLARITY", bi },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MODE", 1.0f }, { "FX_CHORUS_MIX", 0.25f },
            { "FX_PITCH_ENABLE", 1.0f }, { "FX_PITCH_MODE", 1.0f }, { "FX_PITCH_FINE", 14.0f },
            { "FX_PITCH_DELAY", 20.0f }, { "FX_PITCH_FDBK", 0.0f }, { "FX_PITCH_MIX", 0.26f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.55f }, { "FX_REVERB_MIX", 0.20f },
            { "MASTER_GAIN_DB", 4.5f }
        }));

    // --- GlitchStep: sustained sources for the FX-Seq style bank ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.glitch.tek-drive", "FX  Tek Glitch Drive",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 1.0f }, { "OSC1_UNISON_DETUNE", 4.0f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.50f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 700.0f }, { "FILTER_RES", 2.0f },
            { "FILTER_ENV_DEPTH", 0.20f }, { "FILTER_DRIVE", 10.0f },
            { "AMP_ATTACK", 0.002f }, { "AMP_SUSTAIN", 1.0f }, { "AMP_RELEASE", 0.15f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", -1.5f }
        }, fxSeq(0)));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.glitch.zen-glass", "FX  Zen Grain Glass",
        {
            { "VOICE_COUNT", 8.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 6.0f }, { "OSC1_WT_POS", 0.35f }, { "OSC1_LEVEL", 0.80f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 8.0f }, { "OSC1_STEREO_WIDTH", 0.70f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 3000.0f }, { "FILTER_RES", 1.0f }, { "FILTER_ENV_DEPTH", 0.0f },
            { "AMP_ATTACK", 0.01f }, { "AMP_SUSTAIN", 1.0f }, { "AMP_RELEASE", 0.50f },
            { "FX_GRAIN_ENABLE", 1.0f }, { "FX_GRAIN_MODE", 1.0f }, { "FX_GRAIN_SIZE", 60.0f },
            { "FX_GRAIN_DENSITY", 0.72f }, { "FX_GRAIN_SCATTER", 0.35f }, { "FX_GRAIN_FDBK", 0.25f },
            { "FX_GRAIN_SPREAD", 0.70f }, { "FX_GRAIN_MIX", 0.28f },
            { "MASTER_GAIN_DB", 0.0f }
        }, fxSeq(25)));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.glitch.psy-formant", "FX  Psy Formant Glitch",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 3.0f }, { "OSC1_WT_POS", 0.40f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.45f },
            { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 900.0f }, { "FILTER_RES", 2.2f },
            { "FILTER_ENV_DEPTH", 0.15f }, { "FILTER_DRIVE", 9.0f },
            { "AMP_ATTACK", 0.002f }, { "AMP_SUSTAIN", 1.0f }, { "AMP_RELEASE", 0.12f },
            { "FX_FORMANT_ENABLE", 1.0f }, { "FX_FORMANT_MODE", 0.0f }, { "FX_FORMANT_VOWEL", 0.35f },
            { "FX_FORMANT_RES", 0.58f }, { "FX_FORMANT_ENV", 0.42f }, { "FX_FORMANT_MIX", 0.38f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", -3.0f }
        }, fxSeq(11)));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.glitch.crushed-pulse", "FX  Crushed Pulse Glitch",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.30f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.40f },
            { "FILTER_TYPE", 14.0f }, { "FILTER_CUTOFF", 1100.0f }, { "FILTER_RES", 1.8f }, { "FILTER_ENV_DEPTH", 0.15f },
            { "FILTER_DRIVE", 8.0f },
            { "AMP_ATTACK", 0.002f }, { "AMP_SUSTAIN", 1.0f }, { "AMP_RELEASE", 0.12f },
            { "FXS_DIST_DRIVE", 0.45f }, { "FXS_DIST_TYPE", 6.0f },
            { "FX_STUTTER_ENABLE", 1.0f }, { "FX_STUTTER_MODE", 0.0f }, { "FX_STUTTER_RATE", 0.72f },
            { "FX_STUTTER_GATE", 0.72f }, { "FX_STUTTER_FDBK", 0.32f }, { "FX_STUTTER_MIX", 0.30f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", -8.5f }
        }, fxSeq(22)));

    // --- Bass ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.ladder-sub", "BS  Ladder Sub Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 60.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.60f },
            { "OSC2_WAVETYPE", 4.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.70f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 260.0f }, { "FILTER_RES", 2.2f },
            { "FILTER_ENV_DEPTH", 0.40f }, { "FILTER_DRIVE", 10.0f }, { "FILTER_FAT", 0.30f },
            { "FILT_ATTACK", 0.002f }, { "FILT_DECAY", 0.30f }, { "FILT_SUSTAIN", 0.15f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.12f },
            { "MASTER_GAIN_DB", 4.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.tight-techno", "BS  Tight Techno Bass",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.75f },
            { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.45f },
            { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 320.0f }, { "FILTER_RES", 1.8f },
            { "FILTER_ENV_DEPTH", 0.55f }, { "FILTER_DRIVE", 12.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.15f }, { "FILT_SUSTAIN", 0.05f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.20f }, { "AMP_SUSTAIN", 0.25f }, { "AMP_RELEASE", 0.06f },
            { "FX_TRANS_ENABLE", 1.0f }, { "FX_TRANS_MODE", 2.0f }, { "FX_TRANS_ATTACK", 0.42f },
            { "FX_TRANS_SUSTAIN", -0.10f }, { "FX_TRANS_SENS", 0.55f }, { "FX_TRANS_DRIVE", 0.20f }, { "FX_TRANS_MIX", 0.60f },
            { "MASTER_GAIN_DB", 7.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.fat-reese", "BS  Fat Reese Bass",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 80.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 12.0f },
            { "OSC1_STEREO_WIDTH", 0.40f }, { "OSC1_LEVEL", 0.65f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.60f },
            { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 500.0f }, { "FILTER_RES", 1.4f },
            { "FILTER_ENV_DEPTH", 0.20f }, { "FILTER_DRIVE", 12.0f }, { "FILTER_FAT", 0.40f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 3.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_UNISON_DETUNE") },
            { "MOD_MATRIX_1_AMOUNT", 0.10f }, { "MOD_MATRIX_1_POLARITY", bi },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.40f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.15f },
            { "MASTER_GAIN_DB", -1.0f }
        }));

    // --- Gigante ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.monolith-engine", "BS  Monolith Engine",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 100.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 5.0f }, { "OSC1_UNISON_DETUNE", 16.0f },
            { "OSC1_STEREO_WIDTH", 0.80f }, { "OSC1_LEVEL", 0.60f },
            { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.50f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 1.0f }, { "OSC3_WAVETYPE", 0.0f }, { "OSC3_PITCH", -24.0f },
            { "OSC3_LEVEL", 0.30f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 500.0f }, { "FILTER_RES", 2.5f },
            { "FILTER_ENV_DEPTH", 0.50f }, { "FILTER_DRIVE", 14.0f }, { "FILTER_FAT", 0.35f },
            { "FILT_ATTACK", 0.003f }, { "FILT_DECAY", 0.50f }, { "FILT_SUSTAIN", 0.20f },
            { "MOD2_ATTACK", 0.001f }, { "MOD2_DECAY", 0.25f }, { "MOD2_SUSTAIN", 0.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope2) }, { "MOD_MATRIX_1_DESTINATION", dst("FILTER_DRIVE") },
            { "MOD_MATRIX_1_AMOUNT", 0.25f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.40f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.30f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.30f }, { "FX_DIST_MIX", 0.35f },
            { "FX_RES_ENABLE", 1.0f }, { "FX_RES_MODE", 4.0f }, { "FX_RES_PITCH", 110.0f },
            { "FX_RES_DECAY", 0.46f }, { "FX_RES_DAMP", 0.45f }, { "FX_RES_SPREAD", 0.35f }, { "FX_RES_MIX", 0.24f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.65f }, { "FX_REVERB_MIX", 0.15f },
            { "MASTER_GAIN_DB", -5.8f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.gigante.nebula-cascade", "ARP Nebula Cascade",
        {
            { "VOICE_COUNT", 12.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 8.0f }, { "OSC1_WT_POS", 0.50f }, { "OSC1_LEVEL", 0.65f },
            { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 12.0f }, { "OSC1_STEREO_WIDTH", 0.90f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1500.0f }, { "FILTER_RES", 1.2f }, { "FILTER_ENV_DEPTH", 0.30f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.25f }, { "FILT_SUSTAIN", 0.20f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.40f }, { "AMP_SUSTAIN", 0.40f }, { "AMP_RELEASE", 0.60f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 5.0f }, { "ARP_PATTERN", 2.0f },
            { "ARP_OCTAVES", 3.0f }, { "ARP_GATE", 0.50f },
            // The cascade moves: a slow SEQ progression of half-bar roots, each one arpeggiated over three octaves
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/4") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.88f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "FX_GRAIN_ENABLE", 1.0f }, { "FX_GRAIN_MODE", 4.0f }, { "FX_GRAIN_SIZE", 85.0f },
            { "FX_GRAIN_DENSITY", 0.75f }, { "FX_GRAIN_SCATTER", 0.45f }, { "FX_GRAIN_FDBK", 0.30f },
            { "FX_GRAIN_SPREAD", 0.85f }, { "FX_GRAIN_MIX", 0.30f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f },
            { "FX_DELAY_FEEDBACK", 0.45f }, { "FX_DELAY_MIX", 0.25f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.80f }, { "FX_REVERB_MIX", 0.30f },
            { "MASTER_GAIN_DB", -9.0f }
        }, -1, seqPattern("AMB  Floating Minor 9")));

    // --- Sequence: full-featured sequenced patches (100% active Pattern Sequencer + dual filters, mod matrix, multi-bus FX & FX-SEQ) ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.seq.warehouse-roller", "SEQ Warehouse Roller",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 12.0f }, { "OSC1_WT_POS", 0.34f },
            { "OSC1_WT_WARP_MODE", 2.0f }, { "OSC1_WT_WARP", 0.30f }, { "OSC1_LEVEL", 0.78f },
            { "OSC1_FILTER_ENABLE", 1.0f }, { "OSC1_FILTER2_ENABLE", 1.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 3.0f }, { "OSC2_SUB_DRIVE", 0.45f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.62f }, { "OSC2_FILTER_ENABLE", 1.0f }, { "OSC2_FILTER2_ENABLE", 0.0f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_NOISE_TYPE", 2.0f }, { "OSC3_LEVEL", 0.16f },
            { "OSC3_FILTER_ENABLE", 0.0f }, { "OSC3_FILTER2_ENABLE", 1.0f },
            { "FILTER_ROUTING", 1.0f }, { "FILTER_MIX", 0.35f }, // Parallel dual filters
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 290.0f },
            { "FILTER_RES", 2.1f }, { "FILTER_ENV_DEPTH", 0.54f }, { "FILTER_DRIVE", 12.0f }, { "FILTER_VEL", 0.30f },
            { "FILTER2_ENABLE", 1.0f }, { "FILTER2_TYPE", 1.0f }, { "FILTER2_CUTOFF", 1250.0f }, { "FILTER2_RES", 2.8f },
            { "FILTER2_ENV_DEPTH", 0.36f }, { "FILTER2_DRIVE", 8.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.15f }, { "FILT_SUSTAIN", 0.05f },
            { "FILT2_ATTACK", 0.002f }, { "FILT2_DECAY", 0.12f }, { "FILT2_SUSTAIN", 0.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.24f }, { "AMP_SUSTAIN", 0.45f }, { "AMP_RELEASE", 0.06f },
            { "STEP_LFO_ENABLE", 1.0f }, { "STEP_LFO_SYNC", 1.0f }, { "STEP_LFO_DIVISION", 6.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::stepLfo) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_WT_POS") },
            { "MOD_MATRIX_1_AMOUNT", 0.36f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 2.0f },
            { "MOD_MATRIX_2_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_2_DESTINATION", dst("FILTER2_CUTOFF") },
            { "MOD_MATRIX_2_AMOUNT", 0.28f }, { "MOD_MATRIX_2_POLARITY", bi },
            { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_ACCENT", 0.65f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 9.0f }, { "FX_DIST_DRIVE", 0.32f }, { "FX_DIST_MIX", 0.34f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_MODE", 2.0f }, { "FX_DELAY_FILTER", 1600.0f },
            { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f }, { "FX_DELAY_FEEDBACK", 0.30f }, { "FX_DELAY_MIX", 0.22f },
            { "FX_SLOT_3_BUS", 1.0f }, // Parallel Bus B delay
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", 2.5f }
        }, -1, seqPattern("TEK  Offbeat Rumble")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.seq.hypno-drive", "SEQ Hypno Tech Drive",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 24.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 1.0f }, { "OSC1_WT_POS", 0.42f },
            { "OSC1_WT_WARP_MODE", 3.0f }, { "OSC1_WT_WARP", 0.34f }, { "OSC1_UNISON_VOICES", 2.0f },
            { "OSC1_UNISON_DETUNE", 7.0f }, { "OSC1_LEVEL", 0.78f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.48f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 5.0f }, { "OSC3_SUB_SHAPE", 0.0f }, { "OSC3_LEVEL", 0.42f },
            { "FILTER_ROUTING", 0.0f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 460.0f },
            { "FILTER_RES", 2.6f }, { "FILTER_ENV_DEPTH", 0.48f }, { "FILTER_DRIVE", 11.0f },
            { "FILTER2_ENABLE", 1.0f }, { "FILTER2_TYPE", 11.0f }, { "FILTER2_CUTOFF", 1150.0f }, { "FILTER2_RES", 2.4f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.14f }, { "FILT_SUSTAIN", 0.10f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.20f }, { "AMP_SUSTAIN", 0.55f }, { "AMP_RELEASE", 0.08f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 1.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_WT_WARP") },
            { "MOD_MATRIX_1_AMOUNT", 0.42f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_SYNC", 1.0f }, { "LFO2_DIVISION", 2.0f },
            { "MOD_MATRIX_2_SOURCE", src(MS::lfo2) }, { "MOD_MATRIX_2_DESTINATION", dst("FILTER2_CUTOFF") },
            { "MOD_MATRIX_2_AMOUNT", 0.35f }, { "MOD_MATRIX_2_POLARITY", bi },
            { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_ACCENT", 0.58f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MIX", 0.28f }, { "FX_SLOT_2_BUS", 1.0f },
            { "FX_COMP_ENABLE", 1.0f }, { "FX_SLOT_7_BUS", 2.0f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", -1.5f }
        }, fxSeq(0), seqPattern("ELC  Cyberpunk Drive")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.seq.prog-psy-roller", "SEQ Prog Psy Roller",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f },
            { "OSC1_PHASE_RANDOM", 0.0f }, { "OSC1_LEVEL", 0.78f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 7.0f }, { "OSC2_SUB_DRIVE", 0.38f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_PHASE_RANDOM", 0.0f }, { "OSC2_LEVEL", 0.58f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 2.0f }, { "OSC3_FM_RATIO", 4.0f }, { "OSC3_FMDEPTH", 240.0f },
            { "OSC3_LEVEL", 0.08f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 4.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 220.0f },
            { "FILTER_RES", 3.0f }, { "FILTER_ENV_DEPTH", 0.64f }, { "FILTER_DRIVE", 12.0f }, { "FILTER_VEL", 0.28f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.095f }, { "FILT_SUSTAIN", 0.0f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.028f }, { "MOD_SUSTAIN", 0.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC3_LEVEL") },
            { "MOD_MATRIX_1_AMOUNT", 0.34f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.12f }, { "AMP_SUSTAIN", 0.32f }, { "AMP_RELEASE", 0.04f },
            { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_ACCENT", 0.55f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 11.0f }, { "FX_DIST_DRIVE", 0.24f }, { "FX_DIST_MIX", 0.22f },
            { "FX_TRANS_ENABLE", 1.0f }, { "FX_TRANS_MODE", 2.0f }, { "FX_TRANS_ATTACK", 0.38f },
            { "FX_TRANS_SENS", 0.58f }, { "FX_TRANS_DRIVE", 0.15f }, { "FX_TRANS_MIX", 0.55f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", 2.5f }
        }, -1, seqPattern("PSY  KBBB Root")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.seq.psy-triplet-engine", "SEQ Psy Triplet Engine",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 18.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 3.0f }, { "OSC1_WT_POS", 0.38f },
            { "OSC1_WT_WARP_MODE", 1.0f }, { "OSC1_WT_WARP", 0.30f }, { "OSC1_LEVEL", 0.76f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.54f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 2.0f }, { "OSC3_FM_RATIO", 3.0f }, { "OSC3_FMDEPTH", 180.0f },
            { "OSC3_PITCH", 7.0f }, { "OSC3_LEVEL", 0.22f },
            { "FILTER_ROUTING", 0.0f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 4.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 320.0f },
            { "FILTER_RES", 3.2f }, { "FILTER_ENV_DEPTH", 0.54f }, { "FILTER_DRIVE", 12.0f },
            { "FILTER2_ENABLE", 1.0f }, { "FILTER2_TYPE", 8.0f }, { "FILTER2_CUTOFF", 920.0f }, { "FILTER2_RES", 2.6f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.11f }, { "FILT_SUSTAIN", 0.04f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.14f }, { "AMP_SUSTAIN", 0.38f }, { "AMP_RELEASE", 0.05f },
            { "STEP_LFO_ENABLE", 1.0f }, { "STEP_LFO_SYNC", 1.0f }, { "STEP_LFO_DIVISION", 20.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::stepLfo) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_WT_WARP") },
            { "MOD_MATRIX_1_AMOUNT", 0.38f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 2.0f },
            { "MOD_MATRIX_2_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_2_DESTINATION", dst("FILTER2_CUTOFF") },
            { "MOD_MATRIX_2_AMOUNT", 0.32f }, { "MOD_MATRIX_2_POLARITY", bi },
            { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_ACCENT", 0.60f },
            { "FX_PHASER_ENABLE", 1.0f }, { "FX_PHASER_MIX", 0.28f }, { "FX_SLOT_5_BUS", 1.0f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_SYNC", 1.0f },
            { "FX_DELAY_DIVISION", 20.0f }, { "FX_DELAY_FEEDBACK", 0.34f }, { "FX_DELAY_MIX", 0.20f }, { "FX_SLOT_3_BUS", 2.0f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", 0.5f }
        }, fxSeq(10), seqPattern("PSY  Triplet KBB")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.seq.dark-prog-crawler", "SEQ Dark Prog Crawler",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 17.0f }, { "OSC1_WT_POS", 0.32f },
            { "OSC1_WT_WARP_MODE", 4.0f }, { "OSC1_WT_WARP", 0.26f }, { "OSC1_UNISON_VOICES", 2.0f },
            { "OSC1_UNISON_DETUNE", 8.0f }, { "OSC1_LEVEL", 0.76f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 2.0f }, { "OSC2_SUB_DRIVE", 0.48f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.56f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 6.0f }, { "OSC3_SAMPLE_INDEX", 3.0f }, { "OSC3_LEVEL", 0.24f },
            { "FILTER_ROUTING", 1.0f }, { "FILTER_MIX", 0.30f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 270.0f },
            { "FILTER_RES", 2.6f }, { "FILTER_ENV_DEPTH", 0.52f }, { "FILTER_DRIVE", 12.0f }, { "FILTER_VEL", 0.25f },
            { "FILTER2_ENABLE", 1.0f }, { "FILTER2_TYPE", 1.0f }, { "FILTER2_CUTOFF", 1400.0f }, { "FILTER2_RES", 3.2f },
            { "FILTER2_ENV_DEPTH", 0.42f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.14f }, { "FILT_SUSTAIN", 0.0f },
            { "FILT2_ATTACK", 0.001f }, { "FILT2_DECAY", 0.10f }, { "FILT2_SUSTAIN", 0.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.15f }, { "AMP_SUSTAIN", 0.38f }, { "AMP_RELEASE", 0.05f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 1.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_WT_POS") },
            { "MOD_MATRIX_1_AMOUNT", 0.32f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_ACCENT", 0.60f },
            { "FX_TAPE_ENABLE", 1.0f }, { "FX_TAPE_MODE", 2.0f }, { "FX_TAPE_SPEED", 0.50f },
            { "FX_TAPE_FLUTTER", 0.28f }, { "FX_TAPE_MIX", 0.22f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.72f }, { "FX_REVERB_DAMP", 0.70f }, { "FX_REVERB_MIX", 0.18f },
            { "FX_SLOT_4_BUS", 1.0f }, // Parallel Bus B dark reverb
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", 2.0f }
        }, -1, seqPattern("DRK  Semitone Crawl")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.seq.dark-octave-grinder", "SEQ Dark Octave Grinder",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 28.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 7.0f }, { "OSC1_LEVEL", 0.76f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PWM_WIDTH", 0.34f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.50f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 5.0f }, { "OSC3_SUB_SHAPE", 4.0f }, { "OSC3_SUB_DRIVE", 0.42f },
            { "OSC3_PITCH", -12.0f }, { "OSC3_LEVEL", 0.44f },
            { "FILTER_ROUTING", 0.0f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 6.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 360.0f },
            { "FILTER_RES", 5.4f }, { "FILTER_ENV_DEPTH", 0.62f }, { "FILTER_DRIVE", 14.0f },
            { "FILTER2_ENABLE", 1.0f }, { "FILTER2_TYPE", 14.0f }, { "FILTER2_CUTOFF", 1800.0f }, { "FILTER2_RES", 1.8f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.14f }, { "FILT_SUSTAIN", 0.08f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.20f }, { "AMP_SUSTAIN", 0.42f }, { "AMP_RELEASE", 0.07f },
            { "LFO2_ENABLE", 1.0f }, { "LFO2_SYNC", 1.0f }, { "LFO2_DIVISION", 4.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo2) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC2_PWM_WIDTH") },
            { "MOD_MATRIX_1_AMOUNT", 0.35f }, { "MOD_MATRIX_1_POLARITY", bi },
            { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_ACCENT", 0.66f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 13.0f }, { "FX_DIST_DRIVE", 0.36f }, { "FX_DIST_MIX", 0.34f },
            { "FX_RING_ENABLE", 1.0f }, { "FX_RING_MODE", 1.0f }, { "FX_RING_FREQ", 110.0f },
            { "FX_RING_SPREAD", 0.32f }, { "FX_RING_DRIVE", 0.25f }, { "FX_RING_TONE", 0.65f }, { "FX_RING_MIX", 0.20f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", -1.5f }
        }, fxSeq(21), seqPattern("ACD  Squishy Octave")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.seq.zen-five-cell", "SEQ Zen Five Cell",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 3.0f }, { "OSC1_FMDEPTH", 180.0f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 6.0f }, { "OSC2_SAMPLE_INDEX", 3.0f }, { "OSC2_LEVEL", 0.34f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 5.0f }, { "OSC3_SUB_SHAPE", 0.0f }, { "OSC3_PITCH", -12.0f }, { "OSC3_LEVEL", 0.48f },
            { "FILTER_ROUTING", 1.0f }, { "FILTER_MIX", 0.42f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 850.0f }, { "FILTER_RES", 1.8f }, { "FILTER_ENV_DEPTH", 0.45f },
            { "FILTER2_ENABLE", 1.0f }, { "FILTER2_TYPE", 11.0f }, { "FILTER2_CUTOFF", 1300.0f }, { "FILTER2_RES", 3.4f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.16f }, { "FILT_SUSTAIN", 0.0f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.14f }, { "MOD_SUSTAIN", 0.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_FMDEPTH") },
            { "MOD_MATRIX_1_AMOUNT", 0.30f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "STEP_LFO_ENABLE", 1.0f }, { "STEP_LFO_SYNC", 1.0f }, { "STEP_LFO_DIVISION", 6.0f },
            { "MOD_MATRIX_2_SOURCE", src(MS::stepLfo) }, { "MOD_MATRIX_2_DESTINATION", dst("FILTER2_CUTOFF") },
            { "MOD_MATRIX_2_AMOUNT", 0.36f }, { "MOD_MATRIX_2_POLARITY", bi },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.22f }, { "AMP_SUSTAIN", 0.18f }, { "AMP_RELEASE", 0.12f },
            { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_ACCENT", 0.55f },
            { "FX_RES_ENABLE", 1.0f }, { "FX_RES_MODE", 2.0f }, { "FX_RES_PITCH", 220.0f },
            { "FX_RES_DECAY", 0.48f }, { "FX_RES_DAMP", 0.42f }, { "FX_RES_SPREAD", 0.38f }, { "FX_RES_MIX", 0.26f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_MODE", 4.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f },
            { "FX_DELAY_FEEDBACK", 0.42f }, { "FX_DELAY_MIX", 0.24f }, { "FX_SLOT_3_BUS", 2.0f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.80f }, { "FX_REVERB_MIX", 0.22f }, { "FX_SLOT_4_BUS", 2.0f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", -2.0f }
        }, -1, seqPattern("PLY  5-Step Minor Motif")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.seq.hellquist-pulse-grid", "SEQ Pulse Grid 3-3-2",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 8.0f }, { "OSC1_WT_POS", 0.40f },
            { "OSC1_WT_WARP_MODE", 6.0f }, { "OSC1_WT_WARP", 0.28f }, { "OSC1_LEVEL", 0.74f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PWM_WIDTH", 0.34f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.52f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 5.0f }, { "OSC3_SUB_SHAPE", 1.0f }, { "OSC3_SUB_DRIVE", 0.35f },
            { "OSC3_PITCH", -12.0f }, { "OSC3_LEVEL", 0.42f },
            { "FILTER_ROUTING", 0.0f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 310.0f },
            { "FILTER_RES", 2.4f }, { "FILTER_ENV_DEPTH", 0.50f }, { "FILTER_DRIVE", 12.0f }, { "FILTER_FAT", 0.28f }, { "FILTER_VEL", 0.35f },
            { "FILTER2_ENABLE", 1.0f }, { "FILTER2_TYPE", 2.0f }, { "FILTER2_CUTOFF", 1600.0f }, { "FILTER2_RES", 2.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.12f }, { "FILT_SUSTAIN", 0.05f },
            { "MOD2_ATTACK", 0.002f }, { "MOD2_DECAY", 0.16f }, { "MOD2_SUSTAIN", 0.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope2) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_WT_WARP") },
            { "MOD_MATRIX_1_AMOUNT", 0.38f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 3.0f },
            { "MOD_MATRIX_2_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_2_DESTINATION", dst("OSC2_PWM_WIDTH") },
            { "MOD_MATRIX_2_AMOUNT", 0.28f }, { "MOD_MATRIX_2_POLARITY", bi },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.14f }, { "AMP_SUSTAIN", 0.35f }, { "AMP_RELEASE", 0.04f },
            { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_ACCENT", 0.68f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 10.0f }, { "FX_DIST_DRIVE", 0.30f }, { "FX_DIST_MIX", 0.28f },
            { "FX_TAPE_ENABLE", 1.0f }, { "FX_TAPE_MODE", 2.0f }, { "FX_TAPE_SPEED", 0.48f },
            { "FX_TAPE_FLUTTER", 0.25f }, { "FX_TAPE_MIX", 0.20f },
            { "FX_FLANGER_ENABLE", 1.0f }, { "FX_FLANGER_MIX", 0.20f }, { "FX_SLOT_6_BUS", 1.0f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", 5.7f }
        }, -1, seqPattern("HQ   Pulse 3-3-2")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.seq.hellquist-tonal-drive", "SEQ Tonal Drive Line",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 6.0f }, { "GLIDE_TIME", 16.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 16.0f }, { "OSC1_WT_POS", 0.34f },
            { "OSC1_WT_WARP_MODE", 2.0f }, { "OSC1_WT_WARP", 0.24f }, { "OSC1_UNISON_VOICES", 3.0f },
            { "OSC1_UNISON_DETUNE", 11.0f }, { "OSC1_STEREO_WIDTH", 0.72f }, { "OSC1_LEVEL", 0.76f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.32f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 5.0f }, { "OSC3_SUB_SHAPE", 0.0f }, { "OSC3_PITCH", -12.0f }, { "OSC3_LEVEL", 0.46f },
            { "FILTER_ROUTING", 0.0f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 580.0f },
            { "FILTER_RES", 2.4f }, { "FILTER_ENV_DEPTH", 0.56f }, { "FILTER_DRIVE", 10.0f }, { "FILTER_FAT", 0.22f },
            { "FILT_ATTACK", 0.002f }, { "FILT_DECAY", 0.22f }, { "FILT_SUSTAIN", 0.16f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.26f }, { "AMP_SUSTAIN", 0.48f }, { "AMP_RELEASE", 0.22f },
            { "LFO_ENABLE", 1.0f }, { "LFO_SYNC", 1.0f }, { "LFO_DIVISION", 1.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::lfo1) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC1_WT_POS") },
            { "MOD_MATRIX_1_AMOUNT", 0.38f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_ACCENT", 0.54f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MIX", 0.30f }, { "FX_SLOT_2_BUS", 1.0f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_SYNC", 1.0f },
            { "FX_DELAY_DIVISION", 14.0f }, { "FX_DELAY_FEEDBACK", 0.38f }, { "FX_DELAY_MIX", 0.24f }, { "FX_SLOT_3_BUS", 2.0f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.72f }, { "FX_REVERB_MIX", 0.20f }, { "FX_SLOT_4_BUS", 2.0f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", -1.5f }
        }, fxSeq(33), seqPattern("TRN  Euphoric Uplift")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.seq.hellquist-knock", "SEQ Knock Bass Grid",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 2.0f }, { "OSC1_PHASE_RANDOM", 0.0f }, { "OSC1_LEVEL", 0.68f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 7.0f }, { "OSC2_SUB_DRIVE", 0.52f },
            { "OSC2_PITCH", -12.0f }, { "OSC2_PHASE_RANDOM", 0.0f }, { "OSC2_LEVEL", 0.64f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 6.0f }, { "OSC3_SAMPLE_INDEX", 1.0f }, { "OSC3_LEVEL", 0.22f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 250.0f },
            { "FILTER_RES", 1.8f }, { "FILTER_ENV_DEPTH", 0.58f }, { "FILTER_DRIVE", 14.0f }, { "FILTER_VEL", 0.32f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.095f }, { "FILT_SUSTAIN", 0.0f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.022f }, { "MOD_SUSTAIN", 0.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope) }, { "MOD_MATRIX_1_DESTINATION", allPitch },
            { "MOD_MATRIX_1_AMOUNT", 0.14f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.12f }, { "AMP_SUSTAIN", 0.22f }, { "AMP_RELEASE", 0.04f },
            { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_ACCENT", 0.65f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 12.0f }, { "FX_DIST_DRIVE", 0.28f }, { "FX_DIST_MIX", 0.26f },
            { "FX_TRANS_ENABLE", 1.0f }, { "FX_TRANS_MODE", 2.0f }, { "FX_TRANS_ATTACK", 0.44f },
            { "FX_TRANS_SENS", 0.60f }, { "FX_TRANS_DRIVE", 0.18f }, { "FX_TRANS_MIX", 0.55f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", 4.0f }
        }, -1, seqPattern("HQ   Knock")));

    // =========================================================================
    // Dark Progressive, Progressive, Psygressive, Techno, Psytechno, Psytech
    // + Sample-based & Drum-based Factory Presets (+28)
    // =========================================================================

    // --- Drums & Percussion (8) ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.drum.warehouse-sub-kick", "DR  Warehouse Sub Kick",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 0.0f }, { "OSC1_LEVEL", 0.90f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 7.0f }, { "OSC2_SUB_DRIVE", 0.45f }, { "OSC2_LEVEL", 0.55f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 6.0f }, { "OSC3_SAMPLE_INDEX", 1.0f }, { "OSC3_LEVEL", 0.35f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 1800.0f }, { "FILTER_RES", 1.4f }, { "FILTER_DRIVE", 10.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.34f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.06f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.38f }, { "FX_DIST_MIX", 0.40f },
            { "MASTER_BASS_MONO", 1.0f }, { "MASTER_GAIN_DB", 3.0f }
        }, -1, seqPattern("TEK  Warehouse Kick")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.drum.rumble-kick-sub", "DR  Rumble Kick & Sub",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 0.0f }, { "OSC1_LEVEL", 0.92f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 3.0f }, { "OSC2_SUB_DRIVE", 0.62f }, { "OSC2_LEVEL", 0.48f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_NOISE_TYPE", 2.0f }, { "OSC3_LEVEL", 0.14f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 420.0f }, { "FILTER_ENV_DEPTH", 0.45f }, { "FILTER_DRIVE", 12.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.14f }, { "FILT_SUSTAIN", 0.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.42f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.08f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.65f }, { "FX_REVERB_MIX", 0.34f }, { "FX_REVERB_HICUT", 420.0f },
            { "MASTER_BASS_MONO", 1.0f }, { "MASTER_GAIN_DB", 2.0f }
        }, fxSeq(53)));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.drum.tribal-tom-groove", "DR  Tribal Tom Groove",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 4.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 5.0f }, { "OSC1_LEVEL", 0.88f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 6.0f }, { "OSC2_SAMPLE_INDEX", 3.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.38f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 3200.0f }, { "FILTER_RES", 1.8f }, { "FILTER_DRIVE", 6.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.28f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.08f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 3.0f }, { "FX_DELAY_FEEDBACK", 0.42f }, { "FX_DELAY_MIX", 0.28f },
            { "MASTER_GAIN_DB", 3.0f }
        }, -1, seqPattern("PTC  Tribal Tom Grid")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.drum.industrial-metal-hat", "DR  Industrial Metal Hat",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 4.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 3.0f }, { "OSC1_NOISE_TYPE", 8.0f }, { "OSC1_LEVEL", 0.78f }, { "OSC1_STEREO_WIDTH", 0.65f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 6.0f }, { "OSC2_SAMPLE_INDEX", 1.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.55f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_NOISE_TYPE", 3.0f }, { "OSC3_LEVEL", 0.35f },
            { "FILTER_TYPE", 2.0f }, { "FILTER_CUTOFF", 4600.0f }, { "FILTER_RES", 2.6f }, { "FILTER_DRIVE", 8.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.085f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.04f },
            { "FX_CRUSH_ENABLE", 1.0f }, { "FX_CRUSH_BITS", 9.0f }, { "FX_CRUSH_RATE", 0.18f }, { "FX_CRUSH_MIX", 0.35f },
            { "MASTER_GAIN_DB", 2.0f }
        }, -1, seqPattern("TEK  Industrial Hat")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.drum.wooden-perc-click", "DR  Wooden Perc Click",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 4.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 3.0f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 6.0f }, { "OSC2_SAMPLE_INDEX", 1.0f }, { "OSC2_PITCH", 7.0f }, { "OSC2_LEVEL", 0.52f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 1.0f }, { "FILTER_CUTOFF", 1600.0f }, { "FILTER_RES", 2.4f }, { "FILTER_ENV_DEPTH", 0.35f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.09f }, { "FILT_SUSTAIN", 0.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.16f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.05f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_DIVISION", 3.0f }, { "FX_DELAY_MIX", 0.30f },
            { "MASTER_GAIN_DB", 3.5f }
        }, fxSeq(49)));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.drum.acid-zap-perc", "DR  Acid Zap Perc",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 9.0f }, { "OSC1_LEVEL", 0.90f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 2.0f }, { "OSC2_FM_RATIO", 4.0f }, { "OSC2_FMDEPTH", 420.0f }, { "OSC2_LEVEL", 0.35f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 6.0f }, { "FILTER_CUTOFF", 1400.0f }, { "FILTER_RES", 5.2f }, { "FILTER_ENV_DEPTH", 0.65f }, { "FILTER_DRIVE", 11.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.11f }, { "FILT_SUSTAIN", 0.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.18f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.05f },
            { "FX_RES_ENABLE", 1.0f }, { "FX_RES_PITCH", 240.0f }, { "FX_RES_DECAY", 0.58f }, { "FX_RES_MIX", 0.32f },
            { "MASTER_GAIN_DB", 2.0f }
        }, -1, seqPattern("PTE  Dark Stutter")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.drum.vinyl-dust-perc", "DR  Vinyl Dust Percussion",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 6.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 5.0f }, { "OSC1_LEVEL", 0.72f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 3.0f }, { "OSC2_NOISE_TYPE", 5.0f }, { "OSC2_LEVEL", 0.62f }, { "OSC2_STEREO_WIDTH", 0.85f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 6.0f }, { "OSC3_SAMPLE_INDEX", 2.0f }, { "OSC3_SAMPLE_LOOP", 1.0f }, { "OSC3_LEVEL", 0.45f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 2800.0f }, { "FILTER_RES", 2.0f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.24f }, { "AMP_SUSTAIN", 0.12f }, { "AMP_RELEASE", 0.14f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.62f }, { "FX_REVERB_MIX", 0.32f },
            { "MASTER_GAIN_DB", 2.5f }
        }, fxSeq(41)));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.drum.psytech-rim-click", "DR  Psytech Rim & Click",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 4.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 1.0f }, { "OSC1_LEVEL", 0.86f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 6.0f }, { "OSC2_SAMPLE_INDEX", 6.0f }, { "OSC2_SAMPLE_START", 0.04f }, { "OSC2_LEVEL", 0.56f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_NOISE_TYPE", 6.0f }, { "OSC3_LEVEL", 0.18f },
            { "FILTER_TYPE", 1.0f }, { "FILTER_CUTOFF", 2200.0f }, { "FILTER_RES", 2.8f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.12f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.04f },
            { "FX_STUTTER_ENABLE", 1.0f }, { "FX_STUTTER_RATE", 0.65f }, { "FX_STUTTER_MIX", 0.34f },
            { "MASTER_GAIN_DB", 3.0f }
        }, -1, seqPattern("PTC  Minimal Perc 12")));

    // --- Sample-based Instruments & Textures (8) ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.sample.glass-bell-nocturne", "KEY Glass Bell Nocturne",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 6.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 4.0f }, { "OSC1_LEVEL", 0.84f }, { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 11.0f }, { "OSC1_STEREO_WIDTH", 0.72f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 0.0f }, { "OSC2_LEVEL", 0.38f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 4200.0f }, { "FILTER_RES", 1.2f },
            { "AMP_ATTACK", 0.004f }, { "AMP_DECAY", 1.15f }, { "AMP_SUSTAIN", 0.25f }, { "AMP_RELEASE", 0.95f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_DIVISION", 3.0f }, { "FX_DELAY_FEEDBACK", 0.48f }, { "FX_DELAY_MIX", 0.30f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.78f }, { "FX_REVERB_MIX", 0.36f },
            { "MASTER_GAIN_DB", 1.0f }
        }, -1, seqPattern("DPR  Nocturne Ostinato")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.sample.cathedral-choir-pad", "PAD Cathedral Choir Pad",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 8.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 7.0f }, { "OSC1_SAMPLE_LOOP", 1.0f }, { "OSC1_LEVEL", 0.82f }, { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 14.0f }, { "OSC1_STEREO_WIDTH", 0.85f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 4.0f }, { "OSC2_WT_TABLE", 5.0f }, { "OSC2_WT_POS", 0.42f }, { "OSC2_LEVEL", 0.36f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 5.0f }, { "OSC3_SUB_SHAPE", 4.0f }, { "OSC3_LEVEL", 0.28f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 2600.0f }, { "FILTER_RES", 1.1f },
            { "AMP_ATTACK", 0.48f }, { "AMP_DECAY", 0.80f }, { "AMP_SUSTAIN", 0.88f }, { "AMP_RELEASE", 1.35f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MIX", 0.40f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.84f }, { "FX_REVERB_MIX", 0.42f },
            { "MASTER_GAIN_DB", -1.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.sample.bowed-shadow-drone", "FX  Bowed Shadow Drone",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 4.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 8.0f }, { "OSC1_SAMPLE_LOOP", 1.0f }, { "OSC1_LEVEL", 0.86f }, { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 16.0f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 4.0f }, { "OSC2_SUB_DRIVE", 0.32f }, { "OSC2_LEVEL", 0.45f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_NOISE_TYPE", 9.0f }, { "OSC3_LEVEL", 0.22f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_CUTOFF", 1350.0f }, { "FILTER_RES", 2.4f }, { "FILTER_DRIVE", 6.0f },
            { "AMP_ATTACK", 0.32f }, { "AMP_DECAY", 0.60f }, { "AMP_SUSTAIN", 0.90f }, { "AMP_RELEASE", 1.10f },
            { "FX_GRAIN_ENABLE", 1.0f }, { "FX_GRAIN_PITCH", 12.0f }, { "FX_GRAIN_MIX", 0.32f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.78f }, { "FX_REVERB_MIX", 0.36f },
            { "MASTER_GAIN_DB", 0.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.sample.breath-flute-ritual", "LD  Breath Flute Ritual",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 0.06f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 10.0f }, { "OSC1_SAMPLE_LOOP", 1.0f }, { "OSC1_LEVEL", 0.86f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 3.0f }, { "OSC2_NOISE_TYPE", 9.0f }, { "OSC2_LEVEL", 0.24f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 3100.0f }, { "FILTER_RES", 1.6f },
            { "AMP_ATTACK", 0.07f }, { "AMP_DECAY", 0.40f }, { "AMP_SUSTAIN", 0.80f }, { "AMP_RELEASE", 0.55f },
            { "FX_FORMANT_ENABLE", 1.0f }, { "FX_FORMANT_VOWEL", 0.42f }, { "FX_FORMANT_MIX", 0.38f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_DIVISION", 3.0f }, { "FX_DELAY_FEEDBACK", 0.52f }, { "FX_DELAY_MIX", 0.34f },
            { "MASTER_GAIN_DB", 1.5f }
        }, fxSeq(42)));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.sample.metal-ping-hypno", "PLK Metal Ping Hypno",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 6.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 6.0f }, { "OSC1_LEVEL", 0.82f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 6.0f }, { "OSC2_SAMPLE_INDEX", 3.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.48f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 1.0f }, { "FILTER_CUTOFF", 1900.0f }, { "FILTER_RES", 3.2f }, { "FILTER_ENV_DEPTH", 0.35f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.16f }, { "FILT_SUSTAIN", 0.10f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.24f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.12f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_DIVISION", 3.0f }, { "FX_DELAY_FEEDBACK", 0.50f }, { "FX_DELAY_MIX", 0.32f },
            { "MASTER_GAIN_DB", 2.0f }
        }, -1, seqPattern("PTC  Micro Hook")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.sample.reverse-glass-shards", "FX  Reverse Glass Shards",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 6.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 4.0f }, { "OSC1_SAMPLE_REVERSE", 1.0f }, { "OSC1_SAMPLE_LOOP", 1.0f }, { "OSC1_SAMPLE_START", 0.15f }, { "OSC1_LEVEL", 0.86f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 6.0f }, { "OSC2_SAMPLE_INDEX", 6.0f }, { "OSC2_SAMPLE_REVERSE", 1.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.38f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 5400.0f }, { "FILTER_RES", 2.0f },
            { "AMP_ATTACK", 0.01f }, { "AMP_DECAY", 0.55f }, { "AMP_SUSTAIN", 0.72f }, { "AMP_RELEASE", 0.65f },
            { "FX_GRAIN_ENABLE", 1.0f }, { "FX_GRAIN_MODE", 2.0f }, { "FX_GRAIN_MIX", 0.36f },
            { "MASTER_GAIN_DB", 1.0f }
        }, fxSeq(57)));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.sample.sub-drone-reactor", "BS  Sub Drone Reactor",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 11.0f }, { "OSC1_SAMPLE_LOOP", 1.0f }, { "OSC1_LEVEL", 0.86f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 2.0f }, { "OSC2_SUB_DRIVE", 0.50f }, { "OSC2_LEVEL", 0.52f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_NOISE_TYPE", 4.0f }, { "OSC3_LEVEL", 0.20f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 520.0f }, { "FILTER_RES", 2.2f }, { "FILTER_DRIVE", 14.0f },
            { "AMP_ATTACK", 0.01f }, { "AMP_SUSTAIN", 1.0f }, { "AMP_RELEASE", 0.25f },
            { "MASTER_BASS_MONO", 1.0f }, { "MASTER_GAIN_DB", -1.0f }
        }, fxSeq(52)));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.sample.vinyl-pluck-keys", "KEY Vinyl Pluck Keys",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 8.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 3.0f }, { "OSC1_LEVEL", 0.84f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 4.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.34f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_NOISE_TYPE", 5.0f }, { "OSC3_LEVEL", 0.22f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 2200.0f }, { "FILTER_ENV_DEPTH", 0.42f },
            { "FILT_ATTACK", 0.002f }, { "FILT_DECAY", 0.22f }, { "FILT_SUSTAIN", 0.15f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.38f }, { "AMP_SUSTAIN", 0.10f }, { "AMP_RELEASE", 0.28f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MIX", 0.32f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_DIVISION", 3.0f }, { "FX_DELAY_MIX", 0.26f },
            { "MASTER_GAIN_DB", 1.5f }
        }, -1, seqPattern("PRG  Horizon Pluck")));

    // --- Genre-Focused Synth Patches: Dark Prog, Progressive, Psygressive, Techno, Psytechno, Psytech (12) ---
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.dpr-abyssal-roll", "BS  Abyssal Rolling Bass",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.72f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 3.0f }, { "OSC2_SUB_DRIVE", 0.48f }, { "OSC2_LEVEL", 0.76f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 190.0f }, { "FILTER_RES", 1.8f }, { "FILTER_ENV_DEPTH", 0.62f }, { "FILTER_DRIVE", 9.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.12f }, { "FILT_SUSTAIN", 0.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.16f }, { "AMP_SUSTAIN", 0.22f }, { "AMP_RELEASE", 0.04f },
            { "MASTER_BASS_MONO", 1.0f }, { "MASTER_GAIN_DB", 4.5f }
        }, -1, seqPattern("DPR  Abyssal Roll")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.lead.dpr-midnight-swarm", "LD  Midnight Swarm Lead",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 0.045f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 9.0f }, { "OSC1_WT_POS", 0.36f }, { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 15.0f }, { "OSC1_STEREO_WIDTH", 0.75f }, { "OSC1_LEVEL", 0.78f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.45f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_NOISE_TYPE", 9.0f }, { "OSC3_LEVEL", 0.18f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_CUTOFF", 980.0f }, { "FILTER_RES", 2.6f }, { "FILTER_ENV_DEPTH", 0.45f }, { "FILTER_DRIVE", 8.0f },
            { "FILT_ATTACK", 0.006f }, { "FILT_DECAY", 0.32f }, { "FILT_SUSTAIN", 0.28f },
            { "AMP_ATTACK", 0.006f }, { "AMP_SUSTAIN", 0.85f }, { "AMP_RELEASE", 0.32f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_DIVISION", 3.0f }, { "FX_DELAY_MIX", 0.28f },
            { "MASTER_GAIN_DB", 0.5f }
        }, fxSeq(40)));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pluck.prg-velvet-horizon", "PLK Velvet Horizon Pluck",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 8.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 12.0f }, { "OSC1_STEREO_WIDTH", 0.70f }, { "OSC1_LEVEL", 0.76f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 1.0f }, { "OSC2_LEVEL", 0.46f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 460.0f }, { "FILTER_RES", 1.4f }, { "FILTER_ENV_DEPTH", 0.65f },
            { "FILT_ATTACK", 0.002f }, { "FILT_DECAY", 0.26f }, { "FILT_SUSTAIN", 0.08f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.34f }, { "AMP_SUSTAIN", 0.06f }, { "AMP_RELEASE", 0.26f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_DIVISION", 3.0f }, { "FX_DELAY_FEEDBACK", 0.46f }, { "FX_DELAY_MIX", 0.32f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.72f }, { "FX_REVERB_MIX", 0.26f },
            { "MASTER_GAIN_DB", 1.5f }
        }, -1, seqPattern("PRG  Velvet Groove")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pad.prg-aurora-pad", "PAD Aurora Progressive Pad",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 8.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 3.0f }, { "OSC1_WT_POS", 0.45f }, { "OSC1_UNISON_VOICES", 4.0f }, { "OSC1_UNISON_DETUNE", 18.0f }, { "OSC1_STEREO_WIDTH", 0.90f }, { "OSC1_LEVEL", 0.72f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 4.0f }, { "OSC2_LEVEL", 0.38f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_NOISE_TYPE", 1.0f }, { "OSC3_LEVEL", 0.12f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1900.0f }, { "FILTER_RES", 1.2f },
            { "AMP_ATTACK", 0.65f }, { "AMP_DECAY", 0.90f }, { "AMP_SUSTAIN", 0.86f }, { "AMP_RELEASE", 1.50f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MIX", 0.44f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.85f }, { "FX_REVERB_MIX", 0.40f },
            { "MASTER_GAIN_DB", -1.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.psg-kbbb-bass", "BS  Psygressive KBBB Bass",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.82f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 7.0f }, { "OSC2_SUB_DRIVE", 0.32f }, { "OSC2_LEVEL", 0.68f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 165.0f }, { "FILTER_RES", 1.6f }, { "FILTER_ENV_DEPTH", 0.68f }, { "FILTER_DRIVE", 8.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.095f }, { "FILT_SUSTAIN", 0.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.14f }, { "AMP_SUSTAIN", 0.18f }, { "AMP_RELEASE", 0.03f },
            { "MASTER_BASS_MONO", 1.0f }, { "MASTER_GAIN_DB", 5.0f }
        }, -1, seqPattern("PSG  KBBB Tribal")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.acid.psg-forest-squelch", "AC  Forest Acid Squelch",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 0.04f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.78f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 2.0f }, { "OSC2_FM_RATIO", 3.0f }, { "OSC2_FMDEPTH", 260.0f }, { "OSC2_LEVEL", 0.42f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 6.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 360.0f }, { "FILTER_RES", 6.8f }, { "FILTER_ENV_DEPTH", 0.76f }, { "FILTER_DRIVE", 14.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.15f }, { "FILT_SUSTAIN", 0.08f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.22f }, { "AMP_SUSTAIN", 0.45f }, { "AMP_RELEASE", 0.08f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_DIVISION", 5.0f }, { "FX_DELAY_MIX", 0.28f },
            { "MASTER_GAIN_DB", 1.0f }
        }, fxSeq(50)));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.tek-berlin-rumble", "BS  Berlin Rumble Bass",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 5.0f }, { "OSC1_SUB_SHAPE", 2.0f }, { "OSC1_SUB_DRIVE", 0.65f }, { "OSC1_LEVEL", 0.88f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.46f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 3.0f }, { "OSC3_NOISE_TYPE", 2.0f }, { "OSC3_LEVEL", 0.22f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 210.0f }, { "FILTER_RES", 2.2f }, { "FILTER_ENV_DEPTH", 0.48f }, { "FILTER_DRIVE", 16.0f },
            { "FILT_ATTACK", 0.002f }, { "FILT_DECAY", 0.16f }, { "FILT_SUSTAIN", 0.12f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.24f }, { "AMP_SUSTAIN", 0.55f }, { "AMP_RELEASE", 0.08f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 2.0f }, { "FX_DIST_DRIVE", 0.42f }, { "FX_DIST_MIX", 0.36f },
            { "MASTER_BASS_MONO", 1.0f }, { "MASTER_GAIN_DB", 2.0f }
        }, -1, seqPattern("TEK  Rumble Sub 16")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.pluck.tek-warehouse-stab", "PLK Raw Warehouse Stab",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 6.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 12.0f }, { "OSC1_WT_POS", 0.52f }, { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 14.0f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 5.0f }, { "OSC2_SUB_DRIVE", 0.40f }, { "OSC2_LEVEL", 0.58f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 420.0f }, { "FILTER_RES", 2.8f }, { "FILTER_ENV_DEPTH", 0.62f }, { "FILTER_DRIVE", 14.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.14f }, { "FILT_SUSTAIN", 0.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.18f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.14f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.74f }, { "FX_REVERB_MIX", 0.36f },
            { "MASTER_GAIN_DB", 2.0f }
        }, -1, seqPattern("TEK  Berghain 5-Cell")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.arp.pte-hypno-arp", "ARP Psytechno Hypno Arp",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 4.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 2.0f }, { "OSC1_FMDEPTH", 310.0f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 4.0f }, { "OSC2_WT_TABLE", 14.0f }, { "OSC2_WT_POS", 0.34f }, { "OSC2_LEVEL", 0.46f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 1.0f }, { "FILTER_CUTOFF", 1100.0f }, { "FILTER_RES", 3.4f }, { "FILTER_ENV_DEPTH", 0.50f }, { "FILTER_DRIVE", 9.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.14f }, { "FILT_SUSTAIN", 0.05f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.18f }, { "AMP_SUSTAIN", 0.10f }, { "AMP_RELEASE", 0.09f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", 5.0f }, { "ARP_PATTERN", 2.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.40f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_DIVISION", 3.0f }, { "FX_DELAY_MIX", 0.30f },
            { "MASTER_GAIN_DB", 2.0f }
        }));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.acid.pte-acid-torque", "AC  Acid Torque Lead",
        {
            { "VOICE_MODE", 2.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 0.035f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 1.0f }, { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.28f }, { "OSC1_LEVEL", 0.82f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 5.0f }, { "OSC2_SUB_SHAPE", 6.0f }, { "OSC2_SUB_DRIVE", 0.55f }, { "OSC2_LEVEL", 0.50f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 6.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 320.0f }, { "FILTER_RES", 6.4f }, { "FILTER_ENV_DEPTH", 0.72f }, { "FILTER_DRIVE", 15.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.14f }, { "FILT_SUSTAIN", 0.06f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.20f }, { "AMP_SUSTAIN", 0.35f }, { "AMP_RELEASE", 0.06f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 1.0f }, { "FX_DIST_DRIVE", 0.45f }, { "FX_DIST_MIX", 0.40f },
            { "MASTER_GAIN_DB", 1.0f }
        }, -1, seqPattern("PTE  Acid Torque")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.bass.ptc-rubber-bass", "BS  Psytech Rubber Bass",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 5.0f }, { "OSC1_SUB_SHAPE", 3.0f }, { "OSC1_SUB_DRIVE", 0.38f }, { "OSC1_LEVEL", 0.85f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 1.0f }, { "OSC2_WAVETYPE", 1.0f }, { "OSC2_LEVEL", 0.62f },
            { "OSC3_ENABLE", 0.0f },
            { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 220.0f }, { "FILTER_RES", 2.0f }, { "FILTER_ENV_DEPTH", 0.56f }, { "FILTER_DRIVE", 11.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.09f }, { "FILT_SUSTAIN", 0.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.13f }, { "AMP_SUSTAIN", 0.15f }, { "AMP_RELEASE", 0.03f },
            { "MASTER_BASS_MONO", 1.0f }, { "MASTER_GAIN_DB", 5.0f }
        }, -1, seqPattern("PTC  Rubber Bass")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.seq.ptc-minimal-tribal-hook", "SEQ Minimal Tribal Hook",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_ENABLE", 1.0f }, { "OSC1TYPE", 6.0f }, { "OSC1_SAMPLE_INDEX", 3.0f }, { "OSC1_LEVEL", 0.76f },
            { "OSC2_ENABLE", 1.0f }, { "OSC2TYPE", 2.0f }, { "OSC2_FM_RATIO", 5.0f }, { "OSC2_FMDEPTH", 210.0f }, { "OSC2_LEVEL", 0.42f },
            { "OSC3_ENABLE", 1.0f }, { "OSC3TYPE", 4.0f }, { "OSC3_WT_TABLE", 14.0f }, { "OSC3_WT_POS", 0.36f }, { "OSC3_LEVEL", 0.32f },
            { "FILTER_ROUTING", 1.0f }, { "FILTER_MIX", 0.38f },
            { "FILTER1_ENABLE", 1.0f }, { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1450.0f }, { "FILTER_RES", 2.6f }, { "FILTER_ENV_DEPTH", 0.44f },
            { "FILTER2_ENABLE", 1.0f }, { "FILTER2_TYPE", 1.0f }, { "FILTER2_CUTOFF", 2100.0f }, { "FILTER2_RES", 3.4f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.12f }, { "FILT_SUSTAIN", 0.04f },
            { "MOD_ATTACK", 0.001f }, { "MOD_DECAY", 0.08f }, { "MOD_SUSTAIN", 0.0f },
            { "MOD_MATRIX_1_SOURCE", src(MS::modEnvelope) }, { "MOD_MATRIX_1_DESTINATION", dst("OSC2_FMDEPTH") },
            { "MOD_MATRIX_1_AMOUNT", 0.32f }, { "MOD_MATRIX_1_POLARITY", uni },
            { "STEP_LFO_ENABLE", 1.0f }, { "STEP_LFO_SYNC", 1.0f }, { "STEP_LFO_DIVISION", 6.0f },
            { "MOD_MATRIX_2_SOURCE", src(MS::stepLfo) }, { "MOD_MATRIX_2_DESTINATION", dst("OSC3_WT_POS") },
            { "MOD_MATRIX_2_AMOUNT", 0.42f }, { "MOD_MATRIX_2_POLARITY", uni },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.16f }, { "AMP_SUSTAIN", 0.06f }, { "AMP_RELEASE", 0.06f },
            { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_ACCENT", 0.56f },
            { "FX_FORMANT_ENABLE", 1.0f }, { "FX_FORMANT_VOWEL", 0.42f }, { "FX_FORMANT_MIX", 0.24f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_DIVISION", 3.0f }, { "FX_DELAY_MIX", 0.28f },
            { "FX_SLOT_3_BUS", 2.0f },
            { "MASTER_GAIN_DB", 2.0f }
        }, fxSeq(60), seqPattern("PTC  Micro Hook")));

    // --- Odd Meter: SEQ and ARP in different time signatures ---
    // SEQ restarts on its own bar (ARPSEQ_METER) at its own note value; the ARP either fills every SEQ step
    // with an arpeggio (Follow SEQ: triplets, quintuplets or septuplets inside the step) or runs on top on
    // its own clock with a cycle of its own (Layer: ARP_RESTART against the SEQ bar). The sequencer's own
    // gate, swing, multiply and meter are always listed, so none of them is taken over from the ARP's.
    factoryPresets.push_back(makeFactoryPreset(
        "factory.meter.quintuplet-cells", "ODD 5/4 Quintuplet Cells",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 6.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 4.0f }, { "OSC1_FMDEPTH", 240.0f }, { "OSC1_LEVEL", 0.82f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.25f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 2400.0f }, { "FILTER_RES", 1.2f }, { "FILTER_ENV_DEPTH", 0.32f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.16f }, { "FILT_SUSTAIN", 0.08f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.20f }, { "AMP_SUSTAIN", 0.15f }, { "AMP_RELEASE", 0.14f },
            // SEQ: five quarter-note roots in 5/4; ARP: five notes in every beat (1/16 x 1.25)
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/4") }, { "ARPSEQ_METER", meter("5/4") },
            { "ARPSEQ_GATE", 0.90f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") }, { "ARP_MULTIPLY", 1.25f },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.42f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f },
            { "FX_DELAY_FEEDBACK", 0.26f }, { "FX_DELAY_MIX", 0.14f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.50f }, { "FX_REVERB_MIX", 0.16f },
            { "MASTER_GAIN_DB", -4.5f }
        }, -1, seqPattern("PLY  5-Step Minor Motif")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.meter.berlin-seven-five", "ODD 7/8 Berlin Over Five",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 6.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 5.0f },
            { "OSC1_STEREO_WIDTH", 0.40f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PWM_WIDTH", 0.32f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.40f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 520.0f }, { "FILTER_RES", 2.4f },
            { "FILTER_ENV_DEPTH", 0.55f }, { "FILTER_DRIVE", 8.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.15f }, { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.10f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.18f }, { "AMP_SUSTAIN", 0.25f }, { "AMP_RELEASE", 0.10f },
            // SEQ: a seven-step Berlin pulse in 7/8; ARP on top: a five-note 1/16 cell, so the two meet every five bars
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", layer },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("7/8") },
            { "ARPSEQ_GATE", 0.38f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") }, { "ARP_RESTART", restart(5) },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 3.0f }, { "ARP_GATE", 0.28f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 13.0f },
            { "FX_DELAY_FEEDBACK", 0.30f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_MIX", 0.18f },
            { "MASTER_GAIN_DB", 3.0f }
        }, -1, seqPattern("PLY  7-Step Berlin Pulse")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.meter.triplet-spiral", "ODD 9/8 Triplet Spiral",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 8.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 6.0f }, { "OSC1_WT_POS", 0.45f }, { "OSC1_LEVEL", 0.80f },
            { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 7.0f }, { "OSC1_STEREO_WIDTH", 0.70f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.20f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 3200.0f }, { "FILTER_RES", 0.9f }, { "FILTER_ENV_DEPTH", 0.20f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.12f }, { "AMP_RELEASE", 0.25f },
            // SEQ: a nine-step spiral of eighths in 9/8; ARP: three triplet sixteenths in every step
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("9/8") },
            { "ARPSEQ_GATE", 0.50f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16 T") },
            { "ARP_PATTERN", 2.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.45f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MIX", 0.20f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.60f }, { "FX_REVERB_MIX", 0.22f },
            { "MASTER_GAIN_DB", -6.5f }
        }, -1, seqPattern("PLY  9-Step Spiral")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.meter.fractal-roll", "ODD 11/8 Fractal Roll",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f }, { "GLIDE_TIME", 12.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 5.0f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.45f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 240.0f }, { "FILTER_RES", 3.0f },
            { "FILTER_ENV_DEPTH", 0.66f }, { "FILTER_DRIVE", 12.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.11f }, { "FILT_SUSTAIN", 0.03f }, { "FILT_RELEASE", 0.06f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.14f }, { "AMP_SUSTAIN", 0.40f }, { "AMP_RELEASE", 0.05f },
            // SEQ: an eleven-step line of eighths in 11/8; ARP: four 1/32 notes per step in a three-note cycle
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("11/8") },
            { "ARPSEQ_GATE", 0.44f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/32") }, { "ARP_RESTART", restart(3) },
            { "ARP_PATTERN", 2.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.50f },
            { "FX_DIST_ENABLE", 1.0f }, { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_DRIVE", 0.22f }, { "FX_DIST_MIX", 0.30f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", -6.0f }
        }, -1, seqPattern("PLY  11-Step Fractal")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.meter.thirteen-drift", "ODD 13/8 Triplet Drift",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 10.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 4.0f }, { "OSC1_UNISON_DETUNE", 11.0f },
            { "OSC1_STEREO_WIDTH", 0.80f }, { "OSC1_LEVEL", 0.70f },
            { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.25f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 900.0f }, { "FILTER_RES", 1.4f },
            { "FILTER_ENV_DEPTH", 0.35f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.30f }, { "FILT_SUSTAIN", 0.20f },
            { "AMP_ATTACK", 0.004f }, { "AMP_DECAY", 0.45f }, { "AMP_SUSTAIN", 0.30f }, { "AMP_RELEASE", 0.50f },
            // SEQ: a thirteen-step drift in 13/8; ARP on top: a four-note cell of triplet eighths
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", layer },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("13/8") },
            { "ARPSEQ_GATE", 0.54f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/8 T") }, { "ARP_RESTART", restart(4) },
            { "ARP_PATTERN", 2.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.35f },
            { "FX_CHORUS_ENABLE", 1.0f }, { "FX_CHORUS_MIX", 0.22f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f },
            { "FX_DELAY_FEEDBACK", 0.32f }, { "FX_DELAY_MIX", 0.16f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.70f }, { "FX_REVERB_MIX", 0.24f },
            { "MASTER_GAIN_DB", -6.0f }
        }, -1, seqPattern("PLY  13-Step Drift")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.meter.forest-ratchets", "ODD 7/16 Forest Ratchets",
        {
            { "VOICE_MODE", 1.0f }, { "VOICE_COUNT", 1.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.40f },
            { "FILTER_TYPE", 3.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 260.0f }, { "FILTER_RES", 3.4f },
            { "FILTER_ENV_DEPTH", 0.70f }, { "FILTER_DRIVE", 10.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.09f }, { "FILT_SUSTAIN", 0.0f }, { "FILT_RELEASE", 0.05f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.10f }, { "AMP_SUSTAIN", 0.35f }, { "AMP_RELEASE", 0.04f },
            // SEQ: a seven-step forest groove in 7/16; ARP: every step splits into three 1/32 triplets
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/16") }, { "ARPSEQ_METER", meter("7/16") },
            { "ARPSEQ_GATE", 0.38f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/32 T") },
            { "ARP_PATTERN", 5.0f }, { "ARP_OCTAVES", 1.0f }, { "ARP_GATE", 0.55f },
            { "MASTER_BASS_MONO", 1.0f },
            { "MASTER_GAIN_DB", 0.0f }
        }, -1, seqPattern("PSG  Forest 7/16")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.meter.dotted-fifteen", "ODD 15/16 Dotted Five",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 6.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 2.0f }, { "OSC1_FMDEPTH", 280.0f }, { "OSC1_LEVEL", 0.78f },
            { "OSC2TYPE", 4.0f }, { "OSC2_WT_TABLE", 14.0f }, { "OSC2_WT_POS", 0.30f }, { "OSC2_LEVEL", 0.35f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1200.0f }, { "FILTER_RES", 2.6f }, { "FILTER_ENV_DEPTH", 0.45f },
            { "FILTER_DRIVE", 8.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.14f }, { "FILT_SUSTAIN", 0.05f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.17f }, { "AMP_SUSTAIN", 0.12f }, { "AMP_RELEASE", 0.09f },
            // SEQ: a fifteen-step roll in 15/16; ARP on top: five dotted eighths, exactly one 15/16 bar
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", layer },
            { "ARPSEQ_DIVISION", seqDiv("1/16") }, { "ARPSEQ_METER", meter("15/16") },
            { "ARPSEQ_GATE", 0.45f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/8 D") }, { "ARP_RESTART", restart(5) },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 3.0f }, { "ARP_GATE", 0.30f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_DIVISION", 3.0f }, { "FX_DELAY_MIX", 0.22f },
            { "MASTER_GAIN_DB", 2.5f }
        }, -1, seqPattern("PSY  Fifteen Roll")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.meter.four-over-six", "ODD 12/8 Four Over Six",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 8.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 5.0f }, { "OSC1_UNISON_DETUNE", 14.0f },
            { "OSC1_STEREO_WIDTH", 0.85f }, { "OSC1_LEVEL", 0.70f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_UNISON_VOICES", 2.0f }, { "OSC2_LEVEL", 0.30f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1800.0f }, { "FILTER_RES", 1.3f }, { "FILTER_ENV_DEPTH", 0.40f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.20f }, { "FILT_SUSTAIN", 0.10f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.26f }, { "AMP_SUSTAIN", 0.18f }, { "AMP_RELEASE", 0.30f },
            // SEQ: four dotted-quarter roots in 12/8; ARP: six sixteenths per step in a four-note cycle (4 over 6)
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/4 D") }, { "ARPSEQ_METER", meter("12/8") },
            { "ARPSEQ_GATE", 0.90f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") }, { "ARP_RESTART", restart(4) },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 3.0f }, { "ARP_GATE", 0.40f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f },
            { "FX_DELAY_FEEDBACK", 0.30f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_MIX", 0.20f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.65f }, { "FX_REVERB_MIX", 0.20f },
            { "MASTER_GAIN_DB", -5.0f }
        }, -1, seqPattern("REP  Three Against Four")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.meter.septuplet-bells", "ODD 7/4 Septuplet Bells",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 10.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 4.0f }, { "OSC1_FMDEPTH", 180.0f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.18f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 4200.0f }, { "FILTER_RES", 0.8f }, { "FILTER_ENV_DEPTH", 0.15f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.50f }, { "AMP_SUSTAIN", 0.10f }, { "AMP_RELEASE", 0.40f },
            // SEQ: seven quarter-note roots in 7/4; ARP: seven notes in every beat (1/16 x 1.75)
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/4") }, { "ARPSEQ_METER", meter("7/4") },
            { "ARPSEQ_GATE", 0.90f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") }, { "ARP_MULTIPLY", 1.75f },
            { "ARP_PATTERN", 6.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.50f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.70f }, { "FX_REVERB_MIX", 0.24f },
            { "MASTER_GAIN_DB", -9.0f }
        }, -1, seqPattern("REP  Seven Drift")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.meter.five-eight-triplets", "ODD 5/8 Triplet Mallet",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 8.0f },
            { "OSC1_WAVETYPE", 0.0f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2TYPE", 2.0f }, { "OSC2_FM_RATIO", 5.0f }, { "OSC2_FMDEPTH", 120.0f }, { "OSC2_PITCH", 12.0f },
            { "OSC2_LEVEL", 0.25f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1600.0f }, { "FILTER_RES", 1.0f }, { "FILTER_ENV_DEPTH", 0.40f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.12f }, { "FILT_SUSTAIN", 0.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.28f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.20f },
            // SEQ: a five-step cell in 5/8; ARP on top: triplet eighths, 7.5 of them to the bar
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", layer },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("5/8") },
            { "ARPSEQ_GATE", 0.45f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/8 T") },
            { "ARP_PATTERN", 2.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.30f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.55f }, { "FX_REVERB_MIX", 0.20f },
            { "MASTER_GAIN_DB", -5.0f }
        }, -1, seqPattern("REP  Five Cell")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.meter.horizon-triplets", "ODD 5/4 Horizon Triplets",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 12.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 8.0f }, { "OSC1_WT_POS", 0.50f }, { "OSC1_LEVEL", 0.62f },
            { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 12.0f }, { "OSC1_STEREO_WIDTH", 0.90f },
            { "OSC2_ENABLE", 0.0f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1400.0f }, { "FILTER_RES", 1.2f }, { "FILTER_ENV_DEPTH", 0.30f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.25f }, { "FILT_SUSTAIN", 0.20f },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.40f }, { "AMP_SUSTAIN", 0.35f }, { "AMP_RELEASE", 0.60f },
            // SEQ: half-note roots cut to a 5/4 bar (root, fifth, fourth); ARP: triplet sixteenths over three octaves
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/4") }, { "ARPSEQ_METER", meter("5/4") },
            { "ARPSEQ_GATE", 0.92f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16 T") },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 3.0f }, { "ARP_GATE", 0.50f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f },
            { "FX_DELAY_FEEDBACK", 0.40f }, { "FX_DELAY_MIX", 0.22f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.80f }, { "FX_REVERB_MIX", 0.30f },
            { "MASTER_GAIN_DB", -11.0f }
        }, -1, seqPattern("AMB  Slow Horizon Steps")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.meter.eleven-quarters", "ODD 11/8 Hypno Quarters",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 6.0f },
            { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.32f }, { "OSC1_UNISON_VOICES", 2.0f },
            { "OSC1_UNISON_DETUNE", 5.0f }, { "OSC1_LEVEL", 0.75f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.35f },
            { "FILTER_TYPE", 5.0f }, { "FILTER_SLOPE", 1.0f }, { "FILTER_CUTOFF", 700.0f }, { "FILTER_RES", 2.2f },
            { "FILTER_ENV_DEPTH", 0.55f }, { "FILTER_DRIVE", 10.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.13f }, { "FILT_SUSTAIN", 0.04f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.16f }, { "AMP_SUSTAIN", 0.20f }, { "AMP_RELEASE", 0.08f },
            // SEQ: an eleven-step space pattern in 11/8; ARP on top: a straight four-sixteenth cell, one per beat
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", layer },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("11/8") },
            { "ARPSEQ_GATE", 0.35f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") }, { "ARP_RESTART", restart(4) },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.30f }, { "ARP_SWING", 0.12f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 13.0f },
            { "FX_DELAY_FEEDBACK", 0.30f }, { "FX_DELAY_MIX", 0.18f },
            { "MASTER_GAIN_DB", -1.0f }
        }, -1, seqPattern("ZEN  Eleven")));

    // --- Tivoli: SEQ, ARP, CHORD and the FX-SEQ TUNE lane in one MICROSCALE, wild on purpose ---
    // MICROSCALE retunes keys, so every SEQ offset, ARP octave (+12 keys) and CHORD interval counts keys of
    // the scale: in Bohlen Pierce, Equal 19, Slendro and Pelog a key is a scale step, in the twelve-key tunings
    // it picks the tuning's own note. Each SEQ pattern (TIV) is written for its scale and each chord type chosen
    // for what it becomes there. The FX-SEQ TUNE lane shifts the sound in equal-tempered semitones after the
    // scale, so its steps are the intervals the scale shares with them: 19 is a 3:1 tritave, 12 an octave,
    // 7 and 5 the fifth and fourth of 19-EDO and the near-just scales. The BEND lane, whose glides would leave
    // the scale, is off. The modes are written on C4: hold middle C, other keys give other modes of the scale.
    const auto scale = [](const char* scaleName)
    {
        const int index = Microtuning::getScaleNames().indexOf(scaleName);
        jassert(index >= 0);
        return (float) juce::jmax(0, index);
    };
    const auto chord = [](const char* chordName)
    {
        const int index = getChordTypeNames().indexOf(chordName);
        jassert(index >= 0);
        return (float) juce::jmax(0, index);
    };
    const auto withFxTune = [](std::vector<std::pair<const char*, float>> values, std::initializer_list<float> tune)
    {
        static constexpr std::array<const char*, GlitchStepEngine::numSteps> tuneIds {
            "GLITCH_TUNE_STEP_0", "GLITCH_TUNE_STEP_1", "GLITCH_TUNE_STEP_2", "GLITCH_TUNE_STEP_3",
            "GLITCH_TUNE_STEP_4", "GLITCH_TUNE_STEP_5", "GLITCH_TUNE_STEP_6", "GLITCH_TUNE_STEP_7",
            "GLITCH_TUNE_STEP_8", "GLITCH_TUNE_STEP_9", "GLITCH_TUNE_STEP_10", "GLITCH_TUNE_STEP_11",
            "GLITCH_TUNE_STEP_12", "GLITCH_TUNE_STEP_13", "GLITCH_TUNE_STEP_14", "GLITCH_TUNE_STEP_15"
        };
        jassert(tune.size() <= tuneIds.size());
        auto step = tune.begin();
        for (const auto* id : tuneIds)
            values.push_back({ id, step != tune.end() ? *step++ : 0.0f });
        values.push_back({ "GLITCH_BYPASS_5", 0.0f });   // TUNE lane on
        values.push_back({ "GLITCH_BYPASS_7", 1.0f });   // BEND lane off
        values.push_back({ "GLITCH_MELODY", 0.0f });     // no equal-tempered melody on top
        values.push_back({ "TUNING_MICRO_ENABLE", 1.0f });
        return values;
    };
    factoryPresets.push_back(makeFactoryPreset(
        "factory.tivoli.bohlen-pierce-tritaves", "TIV Bohlen-Pierce Tritaves",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 16.0f },
            // Odd harmonics only: square waves and a twelfth (3:1) above, the timbre Bohlen Pierce is consonant in
            { "OSC1_WAVETYPE", 2.0f }, { "OSC1_LEVEL", 0.72f },
            { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", 19.0f }, { "OSC2_LEVEL", 0.20f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 2600.0f }, { "FILTER_RES", 1.0f }, { "FILTER_ENV_DEPTH", 0.30f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.22f }, { "FILT_SUSTAIN", 0.25f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.40f }, { "AMP_RELEASE", 0.18f },
            // Bohlen Pierce; CHORD Major (keys 0 4 7) is the 5:7:9 triad there
            { "TUNING_SCALE", scale("Bohlen Pierce") },
            { "CHORD_ENABLE", 1.0f }, { "CHORD_TYPE", chord("Major") },
            // SEQ: thirteen eighths in 13/8; ARP: two sixteenths per step, the step and twelve keys above it
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("13/8") },
            { "ARPSEQ_GATE", 0.55f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") },
            { "ARP_PATTERN", 2.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.40f },
            // FX-SEQ on the SEQ's eighths: the second half of the bar a tritave up, its last step a tritave down
            { "GLITCH_DIVISION", 5.0f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.55f }, { "FX_REVERB_MIX", 0.18f },
            { "MASTER_GAIN_DB", -10.5f }
        }, { 0, 0, 0, 0, 0, 0, 0, 0, 19, 19, 0, 0, -19 }), fxSeq(29), seqPattern("TIV  BP Lambda 13")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.tivoli.nineteen-meantone", "TIV 19-EDO Meantone Run",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 8.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 4.0f }, { "OSC1_LEVEL", 0.78f },
            { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PWM_WIDTH", 0.30f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.28f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1800.0f }, { "FILTER_RES", 1.6f }, { "FILTER_ENV_DEPTH", 0.50f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.16f }, { "FILT_SUSTAIN", 0.05f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.22f }, { "AMP_SUSTAIN", 0.10f }, { "AMP_RELEASE", 0.12f },
            { "TUNING_SCALE", scale("Equal 19") },
            { "CHORD_ENABLE", 0.0f },
            // SEQ: a sixteenth run through 19-EDO; ARP: every step rolled as three 1/32 triplets
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/16") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.50f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/32 T") },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 1.0f }, { "ARP_GATE", 0.50f },
            // FX-SEQ: the run moves I - V - IV - I, an octave up at the end (fifth and fourth within 5 cents of 19-EDO)
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 13.0f },
            { "FX_DELAY_FEEDBACK", 0.28f }, { "FX_DELAY_MIX", 0.16f },
            { "MASTER_GAIN_DB", -2.5f }
        }, { 0, 0, 0, 0, 7, 7, 7, 7, 5, 5, 5, 5, 0, 0, 12, 12 }), fxSeq(45), seqPattern("TIV  19-EDO Meantone")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.tivoli.slendro-gong-chime", "TIV Slendro Gong Chime",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 16.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 3.0f }, { "OSC1_FMDEPTH", 220.0f }, { "OSC1_LEVEL", 0.75f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.20f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 5000.0f }, { "FILTER_RES", 0.8f }, { "FILTER_ENV_DEPTH", 0.15f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.45f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.30f },
            // Slendro; CHORD Minor (keys 0 3 7) is the root, the slendro fifth and the fourth an octave up
            { "TUNING_SCALE", scale("Slendro") },
            { "CHORD_ENABLE", 1.0f }, { "CHORD_TYPE", chord("Minor") },
            // SEQ: a balungan of eighths in 5/4; ARP: each step struck, then twelve keys (two octaves and two steps) up
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("5/4") },
            { "ARPSEQ_GATE", 0.48f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.35f },
            // FX-SEQ: a five-sixteenth gate cycle against the 5/4 bar, with an octave flick on its fourth step
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.60f }, { "FX_REVERB_MIX", 0.22f },
            { "MASTER_GAIN_DB", -8.0f }
        }, { 0, 0, 0, 12, 0 }), fxSeq(24), seqPattern("TIV  Slendro Balungan")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.tivoli.pelog-seven-spiral", "TIV Pelog Seven Spiral",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 16.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 6.0f }, { "OSC1_WT_POS", 0.40f }, { "OSC1_LEVEL", 0.78f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.25f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 2200.0f }, { "FILTER_RES", 1.4f }, { "FILTER_ENV_DEPTH", 0.40f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.18f }, { "FILT_SUSTAIN", 0.06f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.28f }, { "AMP_SUSTAIN", 0.12f }, { "AMP_RELEASE", 0.20f },
            // Pelog; CHORD Major (keys 0 4 7) is the root, the pelog fifth (682 cents) and the octave
            { "TUNING_SCALE", scale("Pelog") },
            { "CHORD_ENABLE", 1.0f }, { "CHORD_TYPE", chord("Major") },
            // SEQ: seven eighths in 7/8; ARP: three triplet sixteenths per step, up and down over twelve keys
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("7/8") },
            { "ARPSEQ_GATE", 0.52f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16 T") },
            { "ARP_PATTERN", 2.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.40f },
            // FX-SEQ: seven sixteenths against the seven eighths, an octave up on the last; the echo answers an octave up
            { "GLITCH_ECHO_PITCH", 12.0f },
            { "MASTER_GAIN_DB", -3.0f }
        }, { 0, 0, 0, 0, 0, 0, 12 }), fxSeq(51), seqPattern("TIV  Pelog Seven")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.tivoli.hijaz-aksak", "TIV Hijaz Aksak 9/8",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 12.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PWM_WIDTH", 0.22f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.28f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1400.0f }, { "FILTER_RES", 2.2f }, { "FILTER_ENV_DEPTH", 0.60f },
            { "FILTER_DRIVE", 4.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.12f }, { "FILT_SUSTAIN", 0.0f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.24f }, { "AMP_SUSTAIN", 0.05f }, { "AMP_RELEASE", 0.12f },
            // Eastern Frets (maqam Hijaz on C); CHORD Power 5th gives just 3:2 fifths on most of the maqam's notes
            { "TUNING_SCALE", scale("Eastern Frets") },
            { "CHORD_ENABLE", 1.0f }, { "CHORD_TYPE", chord("Power 5th") },
            // SEQ: nine eighths in 9/8, accented 2+2+2+3; ARP: triplet sixteenths over two octaves
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("9/8") },
            { "ARPSEQ_GATE", 0.46f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16 T") },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.35f },
            // FX-SEQ: nine sixteenths, the last three a fifth up (Hijaz on G); the echo answers an octave up
            { "GLITCH_ECHO_PITCH", 12.0f },
            { "MASTER_GAIN_DB", -2.5f }
        }, { 0, 0, 0, 0, 0, 0, 7, 7, 7 }), fxSeq(31), seqPattern("TIV  Hijaz Aksak 9")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.tivoli.rast-neutral", "TIV Maqam Rast Neutral",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 16.0f },
            { "OSC1_WAVETYPE", 4.0f }, { "OSC1_LEVEL", 0.80f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.30f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 2600.0f }, { "FILTER_RES", 1.2f }, { "FILTER_ENV_DEPTH", 0.35f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.20f }, { "FILT_SUSTAIN", 0.10f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.35f }, { "AMP_SUSTAIN", 0.08f }, { "AMP_RELEASE", 0.25f },
            // Eastern Keys (maqam Rast on C, quarter tones); CHORD Minor (keys 0 3 7) is the neutral triad 0 350 700
            { "TUNING_SCALE", scale("Eastern Keys") },
            { "CHORD_ENABLE", 1.0f }, { "CHORD_TYPE", chord("Minor") },
            // SEQ: a Rast line of eighths in 12/8; ARP on top: a five-note cell of sixteenths on the held key
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", layer },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("12/8") },
            { "ARPSEQ_GATE", 0.50f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") }, { "ARP_RESTART", restart(5) },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.25f },
            // FX-SEQ: fifteen sixteenths moving the maqam to G and F; every shift stays on the quarter-tone grid
            { "GLITCH_ECHO_PITCH", 7.0f },
            { "MASTER_GAIN_DB", -5.0f }
        }, { 0, 0, 0, 0, 0, 7, 7, 7, 7, 7, 0, 0, 0, 5, 5 }), fxSeq(13), seqPattern("TIV  Rast 12/8")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.tivoli.crypto-bach-toccata", "TIV Crypto Bach Toccata",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 16.0f },
            { "OSC1_WAVETYPE", 2.0f }, { "OSC1_LEVEL", 0.60f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.30f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 3200.0f }, { "FILTER_RES", 0.7f }, { "FILTER_ENV_DEPTH", 0.10f },
            { "AMP_ATTACK", 0.003f }, { "AMP_DECAY", 0.20f }, { "AMP_SUSTAIN", 0.70f }, { "AMP_RELEASE", 0.10f },
            // Crypto Bach plays key k as pitch class 7k; CHORD Dim7 (keys 0 3 6 9) stays a diminished seventh on every key
            { "TUNING_SCALE", scale("Crypto Bach") },
            { "CHORD_ENABLE", 1.0f }, { "CHORD_TYPE", chord("Dim7") },
            // SEQ: a prelude figure of eighths over two bars; ARP: each note and its octave in sixteenths
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.50f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.50f },
            // FX-SEQ: twelve dotted eighths, the figure moved to the fourth and the fifth
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.75f }, { "FX_REVERB_MIX", 0.25f },
            { "MASTER_GAIN_DB", -9.0f }
        }, { 0, 0, 0, 0, 5, 5, 5, 5, 7, 7, 0, 0 }), fxSeq(20), seqPattern("TIV  Crypto Bach Figure")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.tivoli.negative-harmony", "TIV Negative Harmony",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 16.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_UNISON_VOICES", 4.0f }, { "OSC1_UNISON_DETUNE", 12.0f },
            { "OSC1_STEREO_WIDTH", 0.80f }, { "OSC1_LEVEL", 0.62f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.25f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 2000.0f }, { "FILTER_RES", 1.0f }, { "FILTER_ENV_DEPTH", 0.30f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.25f }, { "FILT_SUSTAIN", 0.15f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.30f }, { "AMP_RELEASE", 0.25f },
            // Inverted Octaves mirrors keys around C: CHORD Major comes out minor, the roots C A F G as C Eb G F
            { "TUNING_SCALE", scale("Inverted Octaves") },
            { "CHORD_ENABLE", 1.0f }, { "CHORD_TYPE", chord("Major") },
            // SEQ: half-note roots over two bars; ARP: sixteenths up and down over three (true) octaves
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/4") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.90f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") },
            { "ARP_PATTERN", 2.0f }, { "ARP_OCTAVES", 3.0f }, { "ARP_GATE", 0.45f },
            // FX-SEQ: the trance gate, an octave up on the last beat but one
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.65f }, { "FX_REVERB_MIX", 0.20f },
            { "MASTER_GAIN_DB", -9.5f }
        }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 12, 12, 0, 0 }), fxSeq(44), seqPattern("TIV  Mirror Roots")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.tivoli.whole-tone-mist", "TIV Whole-Tone Mist",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 16.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 8.0f }, { "OSC1_WT_POS", 0.50f }, { "OSC1_LEVEL", 0.60f },
            { "OSC1_UNISON_VOICES", 3.0f }, { "OSC1_UNISON_DETUNE", 9.0f }, { "OSC1_STEREO_WIDTH", 0.90f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.20f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 3000.0f }, { "FILTER_RES", 0.8f }, { "FILTER_ENV_DEPTH", 0.20f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.30f }, { "FILT_SUSTAIN", 0.20f },
            { "AMP_ATTACK", 0.004f }, { "AMP_DECAY", 0.50f }, { "AMP_SUSTAIN", 0.20f }, { "AMP_RELEASE", 0.35f },
            // Impressionism 1: two whole-tone scales a comma apart; CHORD Aug (keys 0 4 8) is augmented in both
            { "TUNING_SCALE", scale("Impressionism 1") },
            { "CHORD_ENABLE", 1.0f }, { "CHORD_TYPE", chord("Aug") },
            // SEQ: quarter notes through the whole-tone scale over four bars; ARP: sixteenths over three octaves
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/4") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.88f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") },
            { "ARP_PATTERN", 6.0f }, { "ARP_OCTAVES", 3.0f }, { "ARP_GATE", 0.35f },
            // FX-SEQ: the space reverb throws, the whole line a whole tone up, then down; its grain row is off
            { "GLITCH_FXROW1_TYPE", 0.0f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f },
            { "FX_DELAY_FEEDBACK", 0.35f }, { "FX_DELAY_MIX", 0.18f },
            { "MASTER_GAIN_DB", -4.0f }
        }, { 0, 0, 0, 0, 2, 2, 2, 2, 0, 0, 0, 0, -2, -2, -2, -2 }), fxSeq(27), seqPattern("TIV  Whole-Tone Mist")));
    factoryPresets.push_back(makeFactoryPreset(
        "factory.tivoli.octave-toggle-leaps", "TIV Octave Toggle Leaps",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 16.0f },
            { "OSC1_WAVETYPE", 3.0f }, { "OSC1_PWM_WIDTH", 0.30f }, { "OSC1_LEVEL", 0.75f },
            { "OSC2_WAVETYPE", 1.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.30f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1200.0f }, { "FILTER_RES", 2.0f }, { "FILTER_ENV_DEPTH", 0.50f },
            { "FILTER_DRIVE", 6.0f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.14f }, { "FILT_SUSTAIN", 0.04f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.18f }, { "AMP_SUSTAIN", 0.20f }, { "AMP_RELEASE", 0.10f },
            // Octave Toggle lifts odd keys an octave; CHORD Quartal (keys 0 5 10 15) spreads to C Bb F Eb over three octaves
            { "TUNING_SCALE", scale("Octave Toggle") },
            { "CHORD_ENABLE", 1.0f }, { "CHORD_TYPE", chord("Quartal") },
            // SEQ: eleven eighths in 11/8; ARP on top: a seven-note cell of sixteenths on the held key
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", layer },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("11/8") },
            { "ARPSEQ_GATE", 0.40f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") }, { "ARP_RESTART", restart(7) },
            { "ARP_PATTERN", 3.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.28f },
            // FX-SEQ: the five-step filter cycle, a fifth up and a fourth down; its drive row is off
            { "GLITCH_FXROW1_TYPE", 0.0f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 13.0f },
            { "FX_DELAY_FEEDBACK", 0.30f }, { "FX_DELAY_PINGPONG", 1.0f }, { "FX_DELAY_MIX", 0.18f },
            { "MASTER_GAIN_DB", -3.0f }
        }, { 0, 0, 7, 0, -5 }), fxSeq(59), seqPattern("TIV  Toggle Eleven")));

    // --- Microtonal: written chords, every note on an interval its MICROSCALE tunes pure or close to it ---
    // The chords are written out in a SEQ clip (pitches in keys from C3, where PLAY starts), so no chord type
    // or ARP octave has to land by chance: the ARP (Follow SEQ, one octave) arpeggiates the written notes, and
    // CHORD is on only where its type is pure in the scale on every root the line plays (Major in Just
    // Intonation on C F G, Quartal in the Pythagorean Gamut away from its one wolf, Octaves anywhere, Major in
    // Pelog as root, kempyung and gembyang). Bohlen Pierce, Slendro and Pelog start their degrees on C4, so their
    // clips count from twelve keys up. The FX-SEQ TUNE lane moves the whole sound, so chords stay pure through it.
    struct ClipChord { double start, length; std::vector<int> keys; float velocity; };
    const auto withClip = [](PresetManager::FactoryPreset preset, double lengthSteps, bool mono,
                             const std::vector<ClipChord>& chords)
    {
        SeqClip::Clip clip;
        clip.lengthSteps = lengthSteps;
        clip.mono = mono;
        clip.piece = false;
        clip.rootNote = 48;
        for (const auto& chordNotes : chords)
            for (const int key : chordNotes.keys)
            {
                SeqClip::Note note;
                note.start = chordNotes.start;
                note.length = chordNotes.length;
                note.pitch = key;
                note.velocity = chordNotes.velocity;
                clip.notes.push_back(note);
            }
        clip.sortNotes();
        juce::ValueTree param("PARAM");
        param.setProperty("id", SeqClip::stateId, nullptr);
        param.setProperty("value", SeqClip::toText(clip), nullptr);
        preset.state.appendChild(param, nullptr);
        return preset;
    };
    // Just Intonation on C: I, vi, IV and V are 4:5:6 and 10:12:15 triads with no beating
    factoryPresets.push_back(withClip(makeFactoryPreset(
        "factory.micro.just-cadence", "MIC Just Intonation Cadence",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 12.0f },
            { "OSC1_WAVETYPE", 4.0f }, { "OSC1_LEVEL", 0.72f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.25f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 2600.0f }, { "FILTER_RES", 0.8f }, { "FILTER_ENV_DEPTH", 0.25f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.40f }, { "FILT_SUSTAIN", 0.30f },
            { "AMP_ATTACK", 0.002f }, { "AMP_DECAY", 0.90f }, { "AMP_SUSTAIN", 0.35f }, { "AMP_RELEASE", 0.50f },
            { "TUNING_SCALE", scale("Just Intonation") },
            { "CHORD_ENABLE", 0.0f },
            // SEQ: one chord a bar; ARP: the written notes up and down in sixteenths
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/16") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.90f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") },
            { "ARP_PATTERN", 2.0f }, { "ARP_OCTAVES", 1.0f }, { "ARP_GATE", 0.60f },
            // FX-SEQ in quarters: the last beat of the four bars an octave up
            { "GLITCH_DIVISION", 4.0f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.60f }, { "FX_REVERB_MIX", 0.22f },
            { "MASTER_GAIN_DB", -8.5f }
        }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 12 }), fxSeq(45)),
        64.0, false, {
            { 0.0,  16.0, { 0, 7, 12, 16, 19 }, 0.85f },    // C
            { 16.0, 16.0, { -3, 4, 9, 12, 16 }, 0.80f },    // Am
            { 32.0, 16.0, { -7, 0, 5, 9, 12 }, 0.82f },     // F
            { 48.0, 16.0, { -5, 2, 7, 11, 14 }, 0.84f }     // G
        }));
    // Just Intonation, CHORD Major: on C, F and G the chord is a pure 4:5:6
    factoryPresets.push_back(withClip(makeFactoryPreset(
        "factory.micro.just-major-pulse", "MIC Just Major Pulse",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 12.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.72f },
            { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", -12.0f }, { "OSC2_LEVEL", 0.30f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1600.0f }, { "FILTER_RES", 1.2f }, { "FILTER_ENV_DEPTH", 0.50f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.20f }, { "FILT_SUSTAIN", 0.10f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.30f }, { "AMP_SUSTAIN", 0.20f }, { "AMP_RELEASE", 0.15f },
            { "TUNING_SCALE", scale("Just Intonation") },
            { "CHORD_ENABLE", 1.0f }, { "CHORD_TYPE", chord("Major") },
            // SEQ: roots C F G C, a bar each; ARP: each root and its octave in sixteenths, a pure triad on both
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.90f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.35f },
            // FX-SEQ: the trance gate, the last two sixteenths of each bar an octave up
            { "MASTER_GAIN_DB", -2.0f }
        }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 12, 12 }), fxSeq(44)),
        32.0, true, {
            { 0.0,  8.0, { 0 }, 0.90f },     // C
            { 8.0,  8.0, { -7 }, 0.85f },    // F
            { 16.0, 8.0, { -5 }, 0.88f },    // G
            { 24.0, 8.0, { 0 }, 0.85f }      // C
        }));
    // Impressionism 2 on C is a just Lydian: Cmaj7, D/C, Bm7 and Em7 are all pure
    factoryPresets.push_back(withClip(makeFactoryPreset(
        "factory.micro.lydian-pure-maj7", "MIC Lydian Pure Maj7",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 14.0f },
            { "OSC1TYPE", 4.0f }, { "OSC1_WT_TABLE", 8.0f }, { "OSC1_WT_POS", 0.45f }, { "OSC1_LEVEL", 0.66f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 3.0f }, { "OSC1_STEREO_WIDTH", 0.70f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.20f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 3200.0f }, { "FILTER_RES", 0.7f }, { "FILTER_ENV_DEPTH", 0.20f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.50f }, { "FILT_SUSTAIN", 0.40f },
            { "AMP_ATTACK", 0.004f }, { "AMP_DECAY", 1.00f }, { "AMP_SUSTAIN", 0.40f }, { "AMP_RELEASE", 0.70f },
            { "TUNING_SCALE", scale("Impressionism 2") },
            { "CHORD_ENABLE", 0.0f },
            // SEQ: one chord a bar; ARP: the written notes up and down in sixteenths
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/16") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.90f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") },
            { "ARP_PATTERN", 2.0f }, { "ARP_OCTAVES", 1.0f }, { "ARP_GATE", 0.50f },
            // FX-SEQ in quarters: the reverb throws, the last beat of the four bars an octave up
            { "GLITCH_DIVISION", 4.0f }, { "GLITCH_FXROW1_TYPE", 0.0f },
            { "FX_DELAY_ENABLE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_DIVISION", 14.0f },
            { "FX_DELAY_FEEDBACK", 0.30f }, { "FX_DELAY_MIX", 0.16f },
            { "MASTER_GAIN_DB", -2.5f }
        }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 12 }), fxSeq(27)),
        64.0, false, {
            { 0.0,  16.0, { -12, -5, 3, 10, 19 }, 0.85f },  // Cmaj7
            { 16.0, 16.0, { -12, 1, 5, 9, 13 }, 0.80f },    // D/C
            { 32.0, 16.0, { -14, -7, 1, 9, 17 }, 0.82f },   // Bm7
            { 48.0, 16.0, { -9, -2, 7, 13, 15 }, 0.84f }    // Em7
        }));
    // Equal 19 (third-comma meantone): 6 steps a major third, 5 a pure minor third, 11 a fifth, 19 the octave
    factoryPresets.push_back(withClip(makeFactoryPreset(
        "factory.micro.meantone-chorale", "MIC 19-EDO Meantone Chorale",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 12.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.70f },
            { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PWM_WIDTH", 0.20f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.25f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 4200.0f }, { "FILTER_RES", 0.6f }, { "FILTER_ENV_DEPTH", 0.30f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.25f }, { "FILT_SUSTAIN", 0.10f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.70f }, { "AMP_SUSTAIN", 0.10f }, { "AMP_RELEASE", 0.35f },
            { "TUNING_SCALE", scale("Equal 19") },
            { "CHORD_ENABLE", 0.0f },
            // SEQ: I vi IV V in 19 steps, a bar each; ARP: the written notes up and down (one octave: in 19-EDO
            // twelve keys are not one)
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/16") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.90f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") },
            { "ARP_PATTERN", 2.0f }, { "ARP_OCTAVES", 1.0f }, { "ARP_GATE", 0.50f },
            // FX-SEQ in quarters: the last beat of the four bars an octave up (twelve semitones are 19 steps)
            { "GLITCH_DIVISION", 4.0f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.50f }, { "FX_REVERB_MIX", 0.18f },
            { "MASTER_GAIN_DB", -8.0f }
        }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 12 }), fxSeq(45)),
        64.0, false, {
            { 0.0,  16.0, { 0, 11, 19, 25, 30 }, 0.85f },   // C
            { 16.0, 16.0, { -5, 6, 14, 19, 25 }, 0.80f },   // Am
            { 32.0, 16.0, { -11, 0, 8, 14, 19 }, 0.82f },   // F
            { 48.0, 16.0, { -8, 3, 11, 17, 22 }, 0.84f }    // G
        }));
    // Pythagorean Gamut, CHORD Quartal: stacks of pure 4:3 fourths on every root here (its one wolf, Db-F#, is avoided)
    factoryPresets.push_back(withClip(makeFactoryPreset(
        "factory.micro.pythagorean-quartal", "MIC Pythagorean Quartal",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 14.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 1.0f }, { "OSC1_FMDEPTH", 110.0f }, { "OSC1_LEVEL", 0.72f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.18f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 3000.0f }, { "FILTER_RES", 0.7f }, { "FILTER_ENV_DEPTH", 0.25f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.30f }, { "FILT_SUSTAIN", 0.20f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.50f }, { "AMP_SUSTAIN", 0.25f }, { "AMP_RELEASE", 0.25f },
            { "TUNING_SCALE", scale("Gamut") },
            { "CHORD_ENABLE", 1.0f }, { "CHORD_TYPE", chord("Quartal") },
            // SEQ: roots D C F G, a bar each; ARP: each root and its octave in sixteenths, a fourth stack on both
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.90f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.30f },
            // FX-SEQ: the filter sweep, the second half of each bar the stack moved up a fourth
            { "MASTER_GAIN_DB", -3.5f }
        }, { 0, 0, 0, 0, 0, 0, 0, 0, 5, 5, 5, 5, 5, 5, 5, 5 }), fxSeq(45)),
        32.0, true, {
            { 0.0,  8.0, { 2 }, 0.90f },     // D
            { 8.0,  8.0, { 0 }, 0.85f },     // C
            { 16.0, 8.0, { 5 }, 0.88f },     // F
            { 24.0, 8.0, { -5 }, 0.85f }     // G
        }));
    // Slendro: each balungan note with the slendro fifth (kempyung, three keys up) and the octave below
    // (gembyang, five keys), the two intervals gamelan doubles a melody in; C4 is the first degree
    factoryPresets.push_back(withClip(makeFactoryPreset(
        "factory.micro.slendro-bell-garden", "MIC Slendro Bell Garden",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 16.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 3.0f }, { "OSC1_FMDEPTH", 150.0f }, { "OSC1_LEVEL", 0.72f },
            { "OSC1_UNISON_VOICES", 2.0f }, { "OSC1_UNISON_DETUNE", 4.0f }, { "OSC1_STEREO_WIDTH", 0.50f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_LEVEL", 0.25f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 5200.0f }, { "FILTER_RES", 0.6f }, { "FILTER_ENV_DEPTH", 0.15f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 1.20f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.80f },
            { "TUNING_MICRO_ENABLE", 1.0f }, { "TUNING_SCALE", scale("Slendro") },
            { "CHORD_ENABLE", 0.0f },
            // SEQ: a balungan of eight notes, half a bar each; ARP: octave, note and fifth in sixteenths
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.90f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 1.0f }, { "ARP_GATE", 0.40f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.70f }, { "FX_REVERB_MIX", 0.26f },
            { "MASTER_GAIN_DB", -7.0f }
        }),
        32.0, false, {
            { 0.0,  4.0, { 9, 14, 17 }, 0.82f },
            { 4.0,  4.0, { 10, 15, 18 }, 0.80f },
            { 8.0,  4.0, { 9, 14, 17 }, 0.82f },
            { 12.0, 4.0, { 8, 13, 16 }, 0.90f },
            { 16.0, 4.0, { 9, 14, 17 }, 0.82f },
            { 20.0, 4.0, { 8, 13, 16 }, 0.80f },
            { 24.0, 4.0, { 7, 12, 15 }, 0.84f },
            { 28.0, 4.0, { 6, 11, 14 }, 0.92f }
        }));
    // Pelog, CHORD Major: root, kempyung (four keys, 682-696 cents on these degrees) and gembyang (seven keys)
    factoryPresets.push_back(withClip(makeFactoryPreset(
        "factory.micro.pelog-kempyung", "MIC Pelog Kempyung",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 16.0f },
            { "OSC1TYPE", 2.0f }, { "OSC1_FM_RATIO", 4.0f }, { "OSC1_FMDEPTH", 90.0f }, { "OSC1_LEVEL", 0.72f },
            { "OSC2_WAVETYPE", 0.0f }, { "OSC2_LEVEL", 0.30f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 4800.0f }, { "FILTER_RES", 0.6f }, { "FILTER_ENV_DEPTH", 0.15f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.90f }, { "AMP_SUSTAIN", 0.0f }, { "AMP_RELEASE", 0.60f },
            { "TUNING_SCALE", scale("Pelog") },
            { "CHORD_ENABLE", 1.0f }, { "CHORD_TYPE", chord("Major") },
            // SEQ: a pelog line of half bars (C4 is the first degree); ARP on top: a half-note stroke on
            // the held key, as a gong
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", layer },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.70f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/2") },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 1.0f }, { "ARP_GATE", 0.50f },
            // FX-SEQ in quarters: the reverb throws, the last beat of the four bars an octave up
            { "GLITCH_DIVISION", 4.0f }, { "GLITCH_FXROW1_TYPE", 0.0f },
            { "MASTER_GAIN_DB", -2.0f }
        }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 12 }), fxSeq(27)),
        32.0, true, {
            { 0.0,  4.0, { 14 }, 0.85f },
            { 4.0,  4.0, { 13 }, 0.80f },
            { 8.0,  4.0, { 12 }, 0.86f },
            { 12.0, 4.0, { 13 }, 0.80f },
            { 16.0, 4.0, { 14 }, 0.85f },
            { 20.0, 4.0, { 13 }, 0.82f },
            { 24.0, 4.0, { 14 }, 0.84f },
            { 28.0, 4.0, { 12 }, 0.90f }
        }));
    // Eastern Frets (Hijaz on C) over a drone: CHORD Octaves doubles the line, the ARP pulses the held C
    factoryPresets.push_back(withClip(makeFactoryPreset(
        "factory.micro.hijaz-drone", "MIC Hijaz Over Drone",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 14.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.75f },
            { "OSC2_WAVETYPE", 3.0f }, { "OSC2_PWM_WIDTH", 0.25f }, { "OSC2_LEVEL", 0.25f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1500.0f }, { "FILTER_RES", 1.5f }, { "FILTER_ENV_DEPTH", 0.50f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.15f }, { "FILT_SUSTAIN", 0.05f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.35f }, { "AMP_SUSTAIN", 0.10f }, { "AMP_RELEASE", 0.20f },
            { "TUNING_SCALE", scale("Eastern Frets") },
            { "CHORD_ENABLE", 1.0f }, { "CHORD_TYPE", chord("Octaves") },
            // SEQ: a Hijaz phrase of eighths over four bars; ARP on top: the held key in eighths, up and down an octave
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", layer },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.80f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/8") },
            { "ARP_PATTERN", 2.0f }, { "ARP_OCTAVES", 2.0f }, { "ARP_GATE", 0.30f },
            // FX-SEQ in quarters: the last bar moves the maqam and its drone to G
            { "GLITCH_DIVISION", 4.0f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.55f }, { "FX_REVERB_MIX", 0.18f },
            { "MASTER_GAIN_DB", -6.0f }
        }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 7, 7, 7, 7 }), fxSeq(45)),
        32.0, true, {
            { 0.0,  2.0, { 0 }, 0.86f },  { 2.0,  1.0, { 1 }, 0.74f },  { 3.0,  1.0, { 4 }, 0.78f },
            { 4.0,  2.0, { 5 }, 0.84f },  { 6.0,  2.0, { 7 }, 0.88f },  { 8.0,  1.0, { 8 }, 0.80f },
            { 9.0,  1.0, { 7 }, 0.76f },  { 10.0, 1.0, { 5 }, 0.78f },  { 11.0, 1.0, { 4 }, 0.76f },
            { 12.0, 2.0, { 5 }, 0.84f },  { 14.0, 2.0, { 4 }, 0.80f },  { 16.0, 2.0, { 1 }, 0.82f },
            { 18.0, 6.0, { 0 }, 0.90f },  { 24.0, 2.0, { 7 }, 0.84f },  { 26.0, 2.0, { 8 }, 0.80f },
            { 28.0, 4.0, { 7 }, 0.88f }
        }));
    // Barock and Roll (a Kirnberger-like well temperament): broken chords in C, where its thirds are purest
    factoryPresets.push_back(withClip(makeFactoryPreset(
        "factory.micro.barock-prelude", "MIC Barock Prelude",
        {
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 12.0f },
            { "OSC1_WAVETYPE", 1.0f }, { "OSC1_LEVEL", 0.62f },
            { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", 12.0f }, { "OSC2_LEVEL", 0.20f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 5000.0f }, { "FILTER_RES", 0.5f }, { "FILTER_ENV_DEPTH", 0.30f },
            { "FILT_ATTACK", 0.001f }, { "FILT_DECAY", 0.20f }, { "FILT_SUSTAIN", 0.10f },
            { "AMP_ATTACK", 0.001f }, { "AMP_DECAY", 0.50f }, { "AMP_SUSTAIN", 0.05f }, { "AMP_RELEASE", 0.30f },
            { "TUNING_MICRO_ENABLE", 1.0f }, { "TUNING_SCALE", scale("Barock and Roll") },
            { "CHORD_ENABLE", 0.0f },
            // SEQ: C, Dm7/C, G7/B, C, Am/C, D7/C, G/B, C, a bar each; ARP: the written notes rising in sixteenths
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/16") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.90f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/16") },
            { "ARP_PATTERN", 0.0f }, { "ARP_OCTAVES", 1.0f }, { "ARP_GATE", 0.55f },
            { "FX_REVERB_ENABLE", 1.0f }, { "FX_REVERB_SIZE", 0.70f }, { "FX_REVERB_MIX", 0.22f },
            { "MASTER_GAIN_DB", -2.5f }
        }),
        128.0, false, {
            { 0.0,   16.0, { 0, 4, 7, 12, 16 }, 0.84f },    // C
            { 16.0,  16.0, { 0, 2, 9, 14, 17 }, 0.80f },    // Dm7/C
            { 32.0,  16.0, { -1, 2, 7, 14, 17 }, 0.82f },   // G7/B
            { 48.0,  16.0, { 0, 4, 7, 12, 16 }, 0.84f },    // C
            { 64.0,  16.0, { 0, 4, 9, 16, 21 }, 0.80f },    // Am/C
            { 80.0,  16.0, { 0, 2, 9, 14, 18 }, 0.82f },    // D7/C
            { 96.0,  16.0, { -1, 2, 7, 14, 19 }, 0.82f },   // G/B
            { 112.0, 16.0, { 0, 4, 7, 12, 16 }, 0.86f }     // C
        }));
    // Bohlen Pierce: 3:5:7 chords (0 6 10 steps) and their 5:7:9 inversion (0 4 7), 13 steps to the 3:1 tritave,
    // on odd-harmonic square waves; C4 is the first degree
    factoryPresets.push_back(withClip(makeFactoryPreset(
        "factory.micro.bohlen-pierce-chorale", "MIC Bohlen-Pierce Chorale",
        withFxTune({
            { "VOICE_MODE", 0.0f }, { "VOICE_COUNT", 14.0f },
            { "OSC1_WAVETYPE", 2.0f }, { "OSC1_LEVEL", 0.70f },
            { "OSC2_WAVETYPE", 2.0f }, { "OSC2_PITCH", 19.0f }, { "OSC2_LEVEL", 0.12f },
            { "FILTER_TYPE", 0.0f }, { "FILTER_CUTOFF", 1600.0f }, { "FILTER_RES", 0.7f }, { "FILTER_ENV_DEPTH", 0.15f },
            { "FILT_ATTACK", 0.02f }, { "FILT_DECAY", 0.50f }, { "FILT_SUSTAIN", 0.60f },
            { "AMP_ATTACK", 0.03f }, { "AMP_DECAY", 0.50f }, { "AMP_SUSTAIN", 0.70f }, { "AMP_RELEASE", 0.40f },
            { "TUNING_SCALE", scale("Bohlen Pierce") },
            { "CHORD_ENABLE", 0.0f },
            // SEQ: four chords, two bars each; ARP: the written notes up and down in eighths
            { "ARPSEQ_ON", 1.0f }, { "ARPSEQ_LINK", 0.0f }, { "ARPSEQ_COMBINE", followSeq },
            { "ARPSEQ_DIVISION", seqDiv("1/8") }, { "ARPSEQ_METER", meter("Off") },
            { "ARPSEQ_GATE", 0.90f }, { "ARPSEQ_SWING", 0.0f }, { "ARPSEQ_MULTIPLY", 1.0f },
            { "ARP_ENABLE", 1.0f }, { "ARP_SYNC", 1.0f }, { "ARP_DIVISION", arpDiv("1/8") },
            { "ARP_PATTERN", 2.0f }, { "ARP_OCTAVES", 1.0f }, { "ARP_GATE", 0.80f },
            // FX-SEQ in quarters: the reverb throws, the last beat of four bars a tritave up
            { "GLITCH_DIVISION", 4.0f }, { "GLITCH_FXROW1_TYPE", 0.0f },
            { "MASTER_GAIN_DB", -2.5f }
        }, { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 19 }), fxSeq(27)),
        64.0, false, {
            { 0.0,  16.0, { -1, 5, 12, 18, 22 }, 0.82f },   // 3:5:7 on the first degree
            { 16.0, 16.0, { 1, 14, 18, 21, 27 }, 0.78f },   // 5:7:9 on step 2
            { 32.0, 16.0, { 2, 8, 15, 21, 25 }, 0.80f },    // 3:5:7 on step 3
            { 48.0, 16.0, { 6, 12, 19, 25, 29 }, 0.82f }    // 3:5:7 on step 7
        }));

    // The FX-Seq row / tab / loop locks keep their parameters through a synth preset load, like the section locks
    presetManager.extraParameterLock = [this] (const juce::String& parameterId) { return isFxSeqParamLocked(parameterId); };
    // The SEQ clip travels in presets and sessions beside the parameters. A state without one (saved before
    // the clip existed) brings it in its 16 step parameters. A locked ARP / SEQ section keeps the clip that plays.
    presetManager.extraStateIds = { SeqClip::stateId };
    presetManager.validateExtraState = [] (const juce::String& id, const juce::String& value)
    {
        SeqClip::Clip clip;
        return id == SeqClip::stateId && SeqClip::fromText(value, clip);
    };
    presetManager.captureExtraState = [this]
    {
        juce::StringPairArray extra;
        extra.set(SeqClip::stateId, SeqClip::toText(getSeqClip()));
        return extra;
    };
    presetManager.onStateReplaced = [this] (const juce::ValueTree& state, bool keepLive)
    {
        if (keepLive)
            return;
        SeqClip::Clip clip;
        const auto saved = state.getChildWithProperty("id", SeqClip::stateId);
        if (saved.isValid() && SeqClip::fromText(saved.getProperty("value").toString(), clip))
            setSeqClip(std::move(clip));
        else
            syncSeqClipFromStepParameters();
    };
    syncSeqClipFromStepParameters();   // the default pattern, until a preset loads
    parameterHistory.clipRevision = [this] { return getSeqClipRevision(); };
    parameterHistory.currentClip = [this] { return getSeqClip(); };
    parameterHistory.restoreClip = [this] (const SeqClip::Clip& clip) { editSeqClip(clip); };

    // SEQ has no bar meter of its own on its page any more: its loop sets how long it runs. A factory sound
    // that cut its pattern to a bar (ARPSEQ_METER) loops a pattern as long as that bar instead, its steps
    // repeated up to the bar's length, and plays the same notes.
    for (auto& preset : factoryPresets)
    {
        const auto child = [&preset](const juce::String& id) { return preset.state.getChildWithProperty("id", id); };
        const auto value = [&child](const juce::String& id, float fallback)
        {
            const auto c = child(id);
            return c.isValid() ? (float) c.getProperty("value") : fallback;
        };
        const auto setTo = [this, &child](const juce::String& id, float v)
        {
            auto c = child(id);
            if (const auto* parameter = apvts.getParameter(id); c.isValid() && parameter != nullptr)
                c.setProperty("value", parameter->getNormalisableRange().snapToLegalValue(v), nullptr);
        };
        const int meterIndex = (int) value("ARPSEQ_METER", 0.0f);
        if (value("ARPSEQ_ON", 0.0f) < 0.5f || meterIndex < 2 || meterIndex >= (int) BarMeter::meters.size()
            || child(SeqClip::stateId).isValid())
            continue;   // 0 is Off, 1 follows the host; a written clip keeps its own length
        const auto& bar = BarMeter::meters[(size_t) meterIndex];
        const double barQuarters = 4.0 * bar.numerator / bar.denominator;
        const double stepQuarters = getSeqDivisionQuarters((int) value("ARPSEQ_DIVISION", 0.0f), (int) value("ARP_DIVISION", 5.0f))
                                  / juce::jlimit(0.5, 2.0, (double) value("ARPSEQ_MULTIPLY", 1.0f));
        const double exactSteps = barQuarters / stepQuarters;
        const int barSteps = juce::roundToInt(exactSteps);
        jassert(std::abs(exactSteps - barSteps) < 1.0e-6 && barSteps >= 1 && barSteps <= seqSteps);
        if (std::abs(exactSteps - barSteps) >= 1.0e-6 || barSteps < 1 || barSteps > seqSteps)
            continue;
        const int steps = juce::jlimit(1, seqSteps, (int) value("ARPSEQ_STEPS", (float) seqSteps));
        for (int step = steps; step < barSteps; ++step)
            for (const char* lane : { "ARPSEQ_NOTE_", "ARPSEQ_LEN_", "ARPSEQ_VEL_", "ARPSEQ_ACC_", "ARPSEQ_SLIDE_" })
                setTo(lane + juce::String(step), value(lane + juce::String(step % steps), 0.0f));
        setTo("ARPSEQ_STEPS", (float) barSteps);
        setTo("ARPSEQ_METER", 0.0f);
    }

    const auto presetInitialisation =
        presetManager.initialise(defaultState.createCopy(), std::move(factoryPresets));
    jassert(presetInitialisation.wasOk());
}

SkiftAudioProcessor::~SkiftAudioProcessor()
{
    SampleBank::registerCustomSamples(&apvts, nullptr);
}

//==============================================================================
const juce::String SkiftAudioProcessor::getName() const
{
    return JucePlugin_Name;
}

bool SkiftAudioProcessor::acceptsMidi() const
{
#if JucePlugin_WantsMidiInput
    return true;
#else
    return false;
#endif
}

bool SkiftAudioProcessor::producesMidi() const
{
#if JucePlugin_ProducesMidiOutput
    return true;
#else
    return false;
#endif
}

bool SkiftAudioProcessor::isMidiEffect() const
{
#if JucePlugin_IsMidiEffect
    return true;
#else
    return false;
#endif
}

double SkiftAudioProcessor::getTailLengthSeconds() const
{
    return 5.0;
}

int SkiftAudioProcessor::getNumPrograms()
{
    return 1; // NB: some hosts don't cope very well if you tell them there are 0 programs,
              // so this should be at least 1, even if you're not really implementing programs.
}

int SkiftAudioProcessor::getCurrentProgram()
{
    return 0;
}

void SkiftAudioProcessor::setCurrentProgram(int index)
{
}

const juce::String SkiftAudioProcessor::getProgramName(int index)
{
    return {};
}

void SkiftAudioProcessor::changeProgramName(int index, const juce::String &newName)
{
}

//==============================================================================
void SkiftAudioProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    synth.resetPerformanceState();
    keyboardState.reset();
    synth.setCurrentPlaybackSampleRate(sampleRate);
    sequencerLayer.setSize(2, juce::jmax(8192, samplesPerBlock), false, true, true);
    resetArpeggiator();
    arpOutputBuffer.ensureSize((size_t) juce::jmax(262144, samplesPerBlock * 256));
    arpBendBuffer.assign((size_t) juce::jmax(4096, samplesPerBlock), 0.0f);
    combinedPitchBuffer.assign(arpBendBuffer.size(), 0.0f);
    waveformCapture.prepare(sampleRate);
    juce::dsp::ProcessSpec fxSpec;
    fxSpec.sampleRate = sampleRate > 0.0 ? sampleRate : 44100.0;
    fxSpec.maximumBlockSize = (uint32_t) juce::jmax(1, samplesPerBlock);
    fxSpec.numChannels = (uint32_t) juce::jmax(2, getTotalNumOutputChannels());
    for (auto& chain : fxChains)
        chain.prepare(fxSpec);
    glitchStep.prepare(fxSpec.sampleRate, (int) fxSpec.maximumBlockSize);
    masterGain.reset(sampleRate, 0.02);
    masterPan.reset(sampleRate, 0.02);
    masterGain.setCurrentAndTargetValue(juce::Decibels::decibelsToGain(
        parameterCache.find("MASTER_GAIN_DB")->load()));
    masterPan.setCurrentAndTargetValue(parameterCache.find("MASTER_PAN")->load());
    outputMeterL.store(0.0f);
    outputMeterR.store(0.0f);

    for (int i = 0; i < synth.getNumVoices(); i++)
    {
        if (auto voice = dynamic_cast<SynthVoice *>(synth.getVoice(i)))
        {
            voice->prepareToPlay(sampleRate, samplesPerBlock, getTotalNumOutputChannels());
        }
    }
    // Use this method as the place to do any pre-playback
    // initialisation that you need..
}

void SkiftAudioProcessor::releaseResources()
{
    synth.resetPerformanceState();
    keyboardState.reset();
    resetArpeggiator();
    for (auto& chain : fxChains)
        chain.reset();
    glitchStep.reset();
}

#ifndef JucePlugin_PreferredChannelConfigurations
bool SkiftAudioProcessor::isBusesLayoutSupported(const BusesLayout &layouts) const
{
#if JucePlugin_IsMidiEffect
    juce::ignoreUnused(layouts);
    return true;
#else
    // Mono or stereo output only
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::mono() && layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;

    // This checks if the input layout matches the output layout
#if !JucePlugin_IsSynth
    if (layouts.getMainOutputChannelSet() != layouts.getMainInputChannelSet())
        return false;
#endif

    return true;
#endif
}
#endif

void SkiftAudioProcessor::processBlock(juce::AudioBuffer<float> &buffer, juce::MidiBuffer &midiMessages)
{
    juce::ScopedNoDenormals noDenormals;
    auto totalNumInputChannels = getTotalNumInputChannels();
    auto totalNumOutputChannels = getTotalNumOutputChannels();

    for (auto i = totalNumInputChannels; i < totalNumOutputChannels; ++i)
        buffer.clear(i, 0, buffer.getNumSamples());

    double hostPpq = 0.0;
    bool hostPlaying = false;

    if (auto* playHead = getPlayHead())
        if (const auto position = playHead->getPosition(); position)
        {
            hostPlaying = position->getIsPlaying();
            if (const auto bpm = position->getBpm(); bpm && *bpm > 0.0)
                lastKnownArpBpm = *bpm;
            if (const auto ppq = position->getPpqPosition(); ppq && std::isfinite(*ppq))
                hostPpq = *ppq;
            if (const auto signature = position->getTimeSignature();
                signature && signature->numerator > 0 && signature->denominator > 0)
            {
                hostMeterNumerator = signature->numerator;
                hostMeterDenominator = signature->denominator;
                visualHostMeterNumerator.store(hostMeterNumerator, std::memory_order_relaxed);
                visualHostMeterDenominator.store(hostMeterDenominator, std::memory_order_relaxed);
            }
            if (const auto barStart = position->getPpqPositionOfLastBarStart(); barStart && std::isfinite(*barStart))
                hostLastBarStartPpq = *barStart;
        }

    const bool chordEnabled = parameterCache.get("CHORD_ENABLE", 0.0f) >= 0.5f;
    const int voiceModeParam = (int) parameterCache.find("VOICE_MODE")->load();
    const int voiceCountParam = (int) parameterCache.find("VOICE_COUNT")->load();
    synth.setConfiguration(
        chordEnabled ? 0 : voiceModeParam,
        chordEnabled ? juce::jmax(voiceCountParam, 10) : voiceCountParam,
        (int) parameterCache.find("NOTE_PRIORITY")->load());

    // Inject any Pitch Bend / Mod Wheel drags from the on-screen keyboard wheels
    if (const int pw = pendingUiPitchWheel.exchange(-1, std::memory_order_acq_rel); pw >= 0)
        midiMessages.addEvent(juce::MidiMessage::pitchWheel(1, pw), 0);
    if (const int mw = pendingUiModWheel.exchange(-1, std::memory_order_acq_rel); mw >= 0)
        midiMessages.addEvent(juce::MidiMessage::controllerEvent(1, 1, mw), 0);

    // Track incoming hardware/DAW Pitch Bend & CC1 Mod Wheel for live UI wheels
    for (const auto metadata : midiMessages)
    {
        const auto msg = metadata.getMessage();
        if (msg.isPitchWheel())
            visualPitchWheel.store(juce::jlimit(-1.0f, 1.0f, ((float) msg.getPitchWheelValue() - 8192.0f) / 8192.0f),
                                   std::memory_order_relaxed);
        else if (msg.isControllerOfType(1))
            visualModWheel.store(juce::jlimit(0.0f, 1.0f, (float) msg.getControllerValue() / 127.0f),
                                 std::memory_order_relaxed);
    }

    keyboardState.processNextMidiBuffer(midiMessages, 0, buffer.getNumSamples(), true);
    processArpeggiator(midiMessages, buffer.getNumSamples());
    processChordGenerator(midiMessages);

    // 1. Load Enable States
    // Note: We use the safe '?' operator check on the FM parameters below, but assume these core parameters exist.
    bool osc1On = (bool)parameterCache.find("OSC1_ENABLE")->load();
    bool osc2On = (bool)parameterCache.find("OSC2_ENABLE")->load();
    bool osc3On = (bool)parameterCache.find("OSC3_ENABLE")->load();

    // 2. Load Oscillator Types (1=Analog, 2=FM, 3=Noise)
    int osc1Type = (int)parameterCache.find("OSC1TYPE")->load();
    int osc2Type = (int)parameterCache.find("OSC2TYPE")->load();
    int osc3Type = (int)parameterCache.find("OSC3TYPE")->load();

    // 3. Load Wave Types (0=Sine, 1=Saw, 2=Square - depends on your enum mapping)
    // Using 0-based index from AudioParameterChoice
    int osc1WaveType = (int)parameterCache.find("OSC1_WAVETYPE")->load();
    int osc2WaveType = (int)parameterCache.find("OSC2_WAVETYPE")->load();
    int osc3WaveType = (int)parameterCache.find("OSC3_WAVETYPE")->load();

    // 4. Load unique FM parameters safely.
    float osc1_fmDepth = parameterCache.find("OSC1_FMDEPTH") ? parameterCache.find("OSC1_FMDEPTH")->load() : 0.0f;
    float osc1_fmFreq = parameterCache.find("OSC1_FMFREQ") ? parameterCache.find("OSC1_FMFREQ")->load() : 0.0f;

    float osc2_fmDepth = parameterCache.find("OSC2_FMDEPTH") ? parameterCache.find("OSC2_FMDEPTH")->load() : 0.0f;
    float osc2_fmFreq = parameterCache.find("OSC2_FMFREQ") ? parameterCache.find("OSC2_FMFREQ")->load() : 0.0f;

    float osc3_fmDepth = parameterCache.find("OSC3_FMDEPTH") ? parameterCache.find("OSC3_FMDEPTH")->load() : 0.0f;
    float osc3_fmFreq = parameterCache.find("OSC3_FMFREQ") ? parameterCache.find("OSC3_FMFREQ")->load() : 0.0f;

    float osc1_pwmWidth = parameterCache.find("OSC1_PWM_WIDTH")->load();
    float osc2_pwmWidth = parameterCache.find("OSC2_PWM_WIDTH")->load();
    float osc3_pwmWidth = parameterCache.find("OSC3_PWM_WIDTH")->load();

    // Matrix routes onto FX / FX-Seq knobs: the voices' average from the last block moves the value read here.
    // Envelope destinations are left out; every voice reshapes its own envelopes.
    struct ParameterOverride { const char* id; float value; };
    std::array<ParameterOverride, ModulationMatrix::routeCount> parameterOverrides {};
    int parameterOverrideCount = 0;
    for (int index = ModulationMatrix::envelopeParameterCount;
         index < ModulationMatrix::parameterDestinationCount && parameterOverrideCount < (int) parameterOverrides.size(); ++index)
    {
        const float amount = parameterModulation[(size_t) index];
        if (std::abs(amount) < 1.0e-4f || index == ModulationMatrix::masterPitchParameterIndex)   // voices apply it
            continue;
        const char* id = ModulationMatrix::parameterDestinations[(size_t) index].id;
        if (const auto* parameter = apvts.getParameter(id))
        {
            const auto& range = parameter->getNormalisableRange();
            parameterOverrides[(size_t) parameterOverrideCount++]
                = { id, range.convertFrom0to1(ModulationMatrix::modulatedPosition(parameter->getValue(), amount)) };
        }
    }

    const auto parameterValue = [this, &parameterOverrides, &parameterOverrideCount](const char* id, float fallback)
    {
        for (int index = 0; index < parameterOverrideCount; ++index)
            if (std::strcmp(parameterOverrides[(size_t) index].id, id) == 0)
                return parameterOverrides[(size_t) index].value;

        return parameterCache.get(id, fallback);
    };
    const auto syncRatioFromChoice = [](int choice)
    {
        static constexpr std::array<float, 6> ratios { 1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f };
        return ratios[(size_t) juce::jlimit(0, (int) ratios.size() - 1, choice)];
    };

    const std::array<float, 3> oscillatorPhases {
        parameterValue("OSC1_PHASE", 0.0f),
        parameterValue("OSC2_PHASE", 0.0f),
        parameterValue("OSC3_PHASE", 0.0f)
    };
    const std::array<float, 3> oscillatorPhaseRandom {
        parameterValue("OSC1_PHASE_RANDOM", 0.0f),
        parameterValue("OSC2_PHASE_RANDOM", 0.0f),
        parameterValue("OSC3_PHASE_RANDOM", 0.0f)
    };
    const std::array<int, 3> oscillatorUnisonVoices {
        OscData::unisonVoicesForChoice((int) parameterValue("OSC1_UNISON_VOICES", 0.0f)),
        OscData::unisonVoicesForChoice((int) parameterValue("OSC2_UNISON_VOICES", 0.0f)),
        OscData::unisonVoicesForChoice((int) parameterValue("OSC3_UNISON_VOICES", 0.0f))
    };
    const std::array<float, 3> oscillatorUnisonDetune {
        parameterValue("OSC1_UNISON_DETUNE", 0.0f),
        parameterValue("OSC2_UNISON_DETUNE", 0.0f),
        parameterValue("OSC3_UNISON_DETUNE", 0.0f)
    };
    const std::array<float, 3> oscillatorSyncRatios {
        syncRatioFromChoice((int) parameterValue("OSC1_SYNC_RATIO", 0.0f)),
        syncRatioFromChoice((int) parameterValue("OSC2_SYNC_RATIO", 0.0f)),
        syncRatioFromChoice((int) parameterValue("OSC3_SYNC_RATIO", 0.0f))
    };
    const std::array<int, 3> oscillatorWtTables {
        (int) parameterValue("OSC1_WT_TABLE", 0.0f),
        (int) parameterValue("OSC2_WT_TABLE", 0.0f),
        (int) parameterValue("OSC3_WT_TABLE", 0.0f)
    };
    const std::array<float, 3> oscillatorWtPos {
        parameterValue("OSC1_WT_POS", 0.0f),
        parameterValue("OSC2_WT_POS", 0.0f),
        parameterValue("OSC3_WT_POS", 0.0f)
    };
    const std::array<WavetableBank::WarpMode, 3> oscillatorWtWarpModes {
        static_cast<WavetableBank::WarpMode>(juce::jlimit(0, (int) WavetableBank::WarpMode::count - 1, (int) parameterValue("OSC1_WT_WARP_MODE", 0.0f))),
        static_cast<WavetableBank::WarpMode>(juce::jlimit(0, (int) WavetableBank::WarpMode::count - 1, (int) parameterValue("OSC2_WT_WARP_MODE", 0.0f))),
        static_cast<WavetableBank::WarpMode>(juce::jlimit(0, (int) WavetableBank::WarpMode::count - 1, (int) parameterValue("OSC3_WT_WARP_MODE", 0.0f)))
    };
    const std::array<float, 3> oscillatorWtWarp {
        parameterValue("OSC1_WT_WARP", 0.0f),
        parameterValue("OSC2_WT_WARP", 0.0f),
        parameterValue("OSC3_WT_WARP", 0.0f)
    };

    // Prepare GlitchStep modulator & rhythmic/melodic engine BEFORE rendering voices
    GlitchStepEngine::Params glitchParams;
    glitchParams.enabled = parameterValue("GLITCH_ENABLE", 0.0f) >= 0.5f;
    if (glitchParams.enabled)
    {
        glitchParams.sync         = parameterValue("GLITCH_SYNC", 1.0f) >= 0.5f;
        glitchParams.division     = (int) parameterValue("GLITCH_DIVISION", 6.0f);
        glitchParams.rateHz       = parameterValue("GLITCH_RATE", 8.0f);
        glitchParams.lengthChoice = (int) parameterValue("GLITCH_LENGTH", 3.0f);
        glitchParams.groove       = (int) parameterValue("GLITCH_GROOVE", 0.0f);
        glitchParams.intervalSet  = (int) parameterValue("GLITCH_INTERVALS", 0.0f);
        glitchParams.revStyle     = (int) parameterValue("GLITCH_REV_STYLE", 0.0f);
        glitchParams.filterMode   = (int) parameterValue("GLITCH_FILT_MODE", 0.0f);
        glitchParams.chop         = parameterValue("GLITCH_CHOP", 0.45f);
        glitchParams.grainMs      = parameterValue("GLITCH_GRAIN_MS", 48.0f);
        glitchParams.reverse      = parameterValue("GLITCH_REVERSE", 0.35f);
        glitchParams.gate         = parameterValue("GLITCH_GATE", 0.55f);
        glitchParams.swing        = parameterValue("GLITCH_SWING", 0.15f);
        glitchParams.comp         = parameterValue("GLITCH_COMP", 0.60f);
        glitchParams.filter       = parameterValue("GLITCH_FILTER", 0.38f);
        glitchParams.filterRes    = parameterValue("GLITCH_FILT_RES", 0.42f);
        glitchParams.revWet       = parameterValue("GLITCH_REV_WET", 0.45f);
        glitchParams.revDecay     = parameterValue("GLITCH_REV_DECAY", 0.55f);
        glitchParams.revAuto      = parameterValue("GLITCH_REV_AUTO", 0.75f);
        glitchParams.melody       = parameterValue("GLITCH_MELODY", 0.40f);
        glitchParams.mix           = parameterValue("GLITCH_MIX", 1.0f);
        glitchParams.soft          = parameterValue("GLITCH_SOFT", 0.45f);
        glitchParams.accentAmt     = parameterValue("GLITCH_ACCENT", 0.60f);
        glitchParams.bendRange     = parameterValue("GLITCH_BEND", 2.0f);
        glitchParams.crush         = parameterValue("GLITCH_CRUSH", 0.0f);
        glitchParams.revPreDelayMs = parameterValue("GLITCH_REV_PREDELAY", 0.0f);
        glitchParams.revLoCutHz    = parameterValue("GLITCH_REV_LOCUT", 20.0f);
        glitchParams.revHiCutHz    = parameterValue("GLITCH_REV_HICUT", 20000.0f);
        glitchParams.revWidth      = parameterValue("GLITCH_REV_WIDTH", 1.0f);
        glitchParams.gateMode      = (int) parameterValue("GLITCH_GATE_MODE", 0.0f);
        glitchParams.gateGrid      = (int) parameterValue("GLITCH_GATE_GRID", 0.0f);
        glitchParams.gateSteps     = (int) parameterValue("GLITCH_GATE_STEPS", 15.0f) + 1;
        glitchParams.timeSet       = (int) parameterValue("GLITCH_TIME_SET", 0.0f);
        glitchParams.timeChance    = parameterValue("GLITCH_TIME_CHANCE", 1.0f);
        glitchParams.timeShape     = parameterValue("GLITCH_TIME_SHAPE", 0.0f);
        glitchParams.trigMode      = juce::jlimit(0, 2, (int) parameterValue("GLITCH_TRIG_MODE", 0.0f));
        glitchParams.density       = juce::jlimit(0.0f, 1.0f, parameterValue("GLITCH_DENSITY", 1.0f));
        {
            const int meter = (int) parameterValue("GLITCH_METER", 0.0f);
            glitchParams.barQuarters = BarMeter::barQuarters(meter, hostMeterNumerator, hostMeterDenominator);
            // Fixed meters count bars from the start of the song; Host uses the host's own bar lines
            glitchParams.barStartPpq = meter == BarMeter::host ? hostLastBarStartPpq : 0.0;
        }
        glitchParams.grainPitch    = parameterValue("GLITCH_GRAIN_PITCH", 0.0f);
        glitchParams.grainScatter  = parameterValue("GLITCH_GRAIN_SCATTER", 0.0f);
        glitchParams.grainSpread   = parameterValue("GLITCH_GRAIN_SPREAD", 0.0f);
        glitchParams.grainDensity  = parameterValue("GLITCH_GRAIN_DENSITY", 1.0f);
        glitchParams.gateLength    = parameterValue("GLITCH_GATE_LEN", 0.5f);
        glitchParams.gateSmooth    = parameterValue("GLITCH_GATE_SMOOTH", 0.3f);
        glitchParams.echoLevel     = parameterValue("GLITCH_ECHO", 0.0f);
        glitchParams.echoTime      = (int) parameterValue("GLITCH_ECHO_TIME", 3.0f);
        glitchParams.echoFeedback  = parameterValue("GLITCH_ECHO_FB", 0.35f);
        glitchParams.echoPitch     = parameterValue("GLITCH_ECHO_PITCH", 0.0f);
        glitchParams.chain         = (int) parameterValue("GLITCH_CHAIN", 0.0f);
        glitchParams.chainPermutation = (int) parameterValue("GLITCH_CHAIN_ORDER", 0.0f);
        glitchParams.userRowOrder  = getFxSeqUserRowOrder();
        {
            // Loop brace: an explicit start / end wins; otherwise the legacy 4 / 8 / 12 / 16 length applies
            const int loopStart = juce::jlimit(0, GlitchStepEngine::numSteps - 1, (int) parameterValue("GLITCH_LOOP_START", 0.0f));
            const int loopEnd = (int) parameterValue("GLITCH_LOOP_END", 0.0f);
            glitchParams.loopStart = loopEnd > loopStart ? loopStart : 0;
            glitchParams.loopLen = loopEnd > loopStart ? juce::jmin(GlitchStepEngine::numSteps, loopEnd) - loopStart
                                                       : GlitchStepEngine::getActiveStepCount(glitchParams.lengthChoice);
            static const std::array<const char*, GlitchStepEngine::numAllLanes> bypassIds {
                "GLITCH_BYPASS_0", "GLITCH_BYPASS_1", "GLITCH_BYPASS_2", "GLITCH_BYPASS_3", "GLITCH_BYPASS_4",
                "GLITCH_BYPASS_5", "GLITCH_BYPASS_6", "GLITCH_BYPASS_7", "GLITCH_BYPASS_8", "GLITCH_BYPASS_9",
                "GLITCH_BYPASS_10", "GLITCH_BYPASS_11", "GLITCH_BYPASS_12", "GLITCH_BYPASS_13",
                "GLITCH_BYPASS_14", "GLITCH_BYPASS_15"
            };
            for (size_t lane = 0; lane < bypassIds.size(); ++lane)
                glitchParams.laneBypass[lane] = parameterValue(bypassIds[lane], 0.0f) >= 0.5f;
            glitchParams.laneSoloMask = getFxSeqSoloMask();
        }
        // Step lanes: the parameter pointers were looked up once (cacheSequencerParameters); building each
        // id as a string and searching for it cost 160 allocations and searches per block.
        {
            const auto lane = [this] (int laneIndex, int step, float fallback)
            {
                const auto* value = glitchStepParams[(size_t) laneIndex][(size_t) step];
                return value != nullptr ? value->load(std::memory_order_relaxed) : fallback;
            };
            // User effect rows: an empty row's steps are not read, and an inactive user row cannot hold solo
            uint32_t validSoloMask = (1u << (uint32_t) GlitchStepEngine::firstUserLane) - 1u;
            for (int row = 0; row < GlitchStepEngine::numUserRows; ++row)
            {
                const auto* type = glitchUserTypeParams[(size_t) row];
                glitchParams.userRowType[(size_t) row] = type != nullptr ? (int) type->load(std::memory_order_relaxed) : 0;
                if (glitchParams.userRowType[(size_t) row] == 0)
                    continue;
                validSoloMask |= (1u << (uint32_t) (GlitchStepEngine::firstUserLane + row));
                for (int s = 0; s < GlitchStepEngine::numSteps; ++s)
                    glitchParams.userRowSteps[(size_t) row][(size_t) s] = lane(GlitchStepEngine::firstUserLane + row, s, 0.0f);
            }
            glitchParams.laneSoloMask &= validSoloMask;

            const bool muteTime   = GlitchStepEngine::isLaneMuted(glitchParams, 4);
            const bool muteTune   = GlitchStepEngine::isLaneMuted(glitchParams, 5);
            const bool muteAccent = GlitchStepEngine::isLaneMuted(glitchParams, 6);
            const bool muteBend   = GlitchStepEngine::isLaneMuted(glitchParams, 7);
            const bool muteHold   = GlitchStepEngine::isLaneMuted(glitchParams, 8);
            for (int s = 0; s < GlitchStepEngine::numSteps; ++s)
            {
                const auto i = (size_t) s;
                // Lane order as in GlitchStepEngine: GATE, CHOP, FILT, REV, TIME, TUNE, ACCENT, BEND, HOLD, ECHO
                glitchParams.steps[i]       = lane(0, s, glitchParams.steps[i]);
                if (const auto* tranceStep = tranceGateStepParams[i])
                    glitchParams.tranceSteps[i] = tranceStep->load(std::memory_order_relaxed);
                if (const auto* tranceStepR = tranceGateStepRParams[i])
                    glitchParams.tranceStepsR[i] = tranceStepR->load(std::memory_order_relaxed);
                glitchParams.chopSteps[i]   = lane(1, s, glitchParams.chopSteps[i]);
                glitchParams.filtSteps[i]   = lane(2, s, glitchParams.filtSteps[i]);
                glitchParams.revSteps[i]    = lane(3, s, glitchParams.revSteps[i]);
                glitchParams.timeSteps[i]   = muteTime   ? 0.0f : lane(4, s, 0.0f);
                glitchParams.tuneSteps[i]   = muteTune   ? 0.0f : lane(5, s, 0.0f);
                glitchParams.accentSteps[i] = muteAccent ? 0.0f : lane(6, s, 0.0f);
                glitchParams.bendSteps[i]   = muteBend   ? 0.0f : lane(7, s, 0.0f);
                glitchParams.holdSteps[i]   = muteHold   ? 0.0f : lane(8, s, 0.0f);
                glitchParams.echoSteps[i]   = lane(9, s, 0.0f);
            }
        }
    }

    // Deterministic FX-SEQ reset whenever a preset or host state is loaded
    const uint64_t presetStateCounter = presetManager.getStateReplaceCounter();
    if (presetStateCounter != lastPresetStateCounter)
    {
        lastPresetStateCounter = presetStateCounter;
        glitchStep.reset();
    }

    // Retrig restarts the sequence when a note starts from silence (unless it follows the host's song
    // position), Env does so too and also on any new note once its pass has played out (overlapping notes,
    // ARP / SEQ PLAY), Free never restarts
    const bool glitchFollowsHost = glitchParams.sync && hostPlaying && glitchParams.trigMode != GlitchStepEngine::trigEnv;
    if (glitchParams.enabled && glitchParams.trigMode != GlitchStepEngine::trigFree && ! glitchFollowsHost)
    {
        bool anyVoiceActiveBefore = false;
        for (int vi = 0; vi < synth.getNumVoices(); ++vi)
            if (auto* voice = synth.getVoice(vi); voice != nullptr && voice->isVoiceActive())
            {
                anyVoiceActiveBefore = true;
                break;
            }
        const bool envRearmed = glitchParams.trigMode == GlitchStepEngine::trigEnv && glitchStep.isEnvPassFinished();
        if (! anyVoiceActiveBefore || envRearmed)
        {
            for (const auto meta : midiMessages)
            {
                if (meta.getMessage().isNoteOn())
                {
                    glitchStep.triggerNoteOnReset();
                    break;
                }
            }
        }
    }

    glitchStep.prepareBlock(buffer.getNumSamples(), lastKnownArpBpm, hostPpq, hostPlaying, glitchParams);

    // Envelope settings are read once per block and shared by every voice.
    // Each segment bends by the envelope's master CURVE plus that segment's own offset.
    std::array<AdsrData::Settings, SynthVoice::numEnvelopes> envelopeSettings;
    {
        static const std::array<const char*, SynthVoice::numEnvelopes> prefixes { "AMP", "FILT", "MOD", "MOD2", "MOD3", "FILT2" };
        for (size_t e = 0; e < prefixes.size(); ++e)
        {
            // The ids are built once; joining strings here cost an allocation per read, every block
            static const std::array<const char*, 9> suffixes { "_ENV_CURVE", "_ATTACK", "_HOLD", "_DECAY", "_SUSTAIN", "_RELEASE",
                                                               "_ENV_ACURVE", "_ENV_DCURVE", "_ENV_RCURVE" };
            static const auto ids = []
            {
                std::array<std::array<juce::String, 10>, SynthVoice::numEnvelopes> built;
                for (size_t envelope = 0; envelope < built.size(); ++envelope)
                {
                    for (size_t index = 0; index < suffixes.size(); ++index)
                        built[envelope][index] = juce::String(prefixes[envelope]) + suffixes[index];
                    built[envelope][9] = juce::String(prefixes[envelope]) + "_ENV_MODE";
                }
                return built;
            }();
            const auto value = [&](const char* suffix, float fallback)
            {
                for (size_t index = 0; index < suffixes.size(); ++index)
                    if (std::strcmp(suffixes[index], suffix) == 0)
                        return parameterValue(ids[e][index].toRawUTF8(), fallback);
                return parameterValue(ids[e][9].toRawUTF8(), fallback);
            };
            auto& settings = envelopeSettings[e];
            const float masterCurve = value("_ENV_CURVE", 0.0f);
            settings.attack  = value("_ATTACK", 0.005f);
            settings.hold    = value("_HOLD", 0.0f);
            settings.decay   = value("_DECAY", 0.18f);
            settings.sustain = value("_SUSTAIN", 1.0f);
            settings.release = value("_RELEASE", 0.1f);
            settings.attackCurve  = masterCurve + value("_ENV_ACURVE", 0.0f);
            settings.decayCurve   = masterCurve + value("_ENV_DCURVE", 0.0f);
            settings.releaseCurve = masterCurve + value("_ENV_RCURVE", 0.0f);
            settings.mode = (int) value("_ENV_MODE", 0.0f);
        }
    }

    updateMacroAutomation(buffer.getNumSamples(), hostPpq, hostPlaying);

    // Per-sample pitch offset for the voices: FX-Sequencer melody / tune / bend plus the arp pattern's bend
    const float* voicePitchMod = glitchStep.isPitchModActive() ? glitchStep.getPitchOffsetBuffer() : nullptr;
    if (arpBendActive && (int) combinedPitchBuffer.size() >= buffer.getNumSamples())
    {
        for (int n = 0; n < buffer.getNumSamples(); ++n)
            combinedPitchBuffer[(size_t) n] = arpBendBuffer[(size_t) n] + (voicePitchMod != nullptr ? voicePitchMod[n] : 0.0f);
        voicePitchMod = combinedPitchBuffer.data();
    }

    // Hoist per-block oscillator parameters ONCE outside the 16-voice loop (avoids 16x redundant hash lookups)
    const std::array<int, 3> oscTypes { osc1Type, osc2Type, osc3Type };
    const std::array<int, 3> oscWaveTypes { osc1WaveType, osc2WaveType, osc3WaveType };
    const std::array<bool, 3> oscEnabledFlags { osc1On, osc2On, osc3On };
    const std::array<float, 3> oscFmDepths { osc1_fmDepth, osc2_fmDepth, osc3_fmDepth };
    const std::array<float, 3> oscFmFreqs { osc1_fmFreq, osc2_fmFreq, osc3_fmFreq };
    const std::array<float, 3> oscPwmWidths { osc1_pwmWidth, osc2_pwmWidth, osc3_pwmWidth };
    const std::array<int, 3> oscFmRatios {
        osc1Type == (int) OscType::FM ? (int) parameterValue("OSC1_FM_RATIO", 0.0f) : 0,
        osc2Type == (int) OscType::FM ? (int) parameterValue("OSC2_FM_RATIO", 0.0f) : 0,
        osc3Type == (int) OscType::FM ? (int) parameterValue("OSC3_FM_RATIO", 0.0f) : 0
    };
    const std::array<float, 3> oscStereoWidths {
        parameterValue("OSC1_STEREO_WIDTH", 0.0f),
        parameterValue("OSC2_STEREO_WIDTH", 0.0f),
        parameterValue("OSC3_STEREO_WIDTH", 0.0f)
    };
    const std::array<float, 3> oscPitchTotals {
        parameterValue("OSC1_PITCH", 0.0f) + parameterValue("OSC1_FINE", 0.0f),
        parameterValue("OSC2_PITCH", 0.0f) + parameterValue("OSC2_FINE", 0.0f),
        parameterValue("OSC3_PITCH", 0.0f) + parameterValue("OSC3_FINE", 0.0f)
    };
    const std::array<int, 3> oscNoiseTypes {
        osc1Type == (int) OscType::Noise ? (int) parameterValue("OSC1_NOISE_TYPE", 0.0f) : 0,
        osc2Type == (int) OscType::Noise ? (int) parameterValue("OSC2_NOISE_TYPE", 0.0f) : 0,
        osc3Type == (int) OscType::Noise ? (int) parameterValue("OSC3_NOISE_TYPE", 0.0f) : 0
    };
    const std::array<int, 3> oscSubShapes {
        osc1Type == (int) OscType::Sub ? (int) parameterValue("OSC1_SUB_SHAPE", 0.0f) : 0,
        osc2Type == (int) OscType::Sub ? (int) parameterValue("OSC2_SUB_SHAPE", 0.0f) : 0,
        osc3Type == (int) OscType::Sub ? (int) parameterValue("OSC3_SUB_SHAPE", 0.0f) : 0
    };
    const std::array<float, 3> oscSubDrives {
        osc1Type == (int) OscType::Sub ? parameterValue("OSC1_SUB_DRIVE", 0.15f) : 0.15f,
        osc2Type == (int) OscType::Sub ? parameterValue("OSC2_SUB_DRIVE", 0.15f) : 0.15f,
        osc3Type == (int) OscType::Sub ? parameterValue("OSC3_SUB_DRIVE", 0.15f) : 0.15f
    };
    const std::array<int, 3> oscSampleIndices {
        osc1Type == (int) OscType::Sample ? (int) parameterValue("OSC1_SAMPLE_INDEX", 0.0f) : 0,
        osc2Type == (int) OscType::Sample ? (int) parameterValue("OSC2_SAMPLE_INDEX", 0.0f) : 0,
        osc3Type == (int) OscType::Sample ? (int) parameterValue("OSC3_SAMPLE_INDEX", 0.0f) : 0
    };
    const std::array<bool, 3> oscSampleLoops {
        osc1Type == (int) OscType::Sample && parameterValue("OSC1_SAMPLE_LOOP", 0.0f) >= 0.5f,
        osc2Type == (int) OscType::Sample && parameterValue("OSC2_SAMPLE_LOOP", 0.0f) >= 0.5f,
        osc3Type == (int) OscType::Sample && parameterValue("OSC3_SAMPLE_LOOP", 0.0f) >= 0.5f
    };
    const std::array<float, 3> oscSampleStarts {
        osc1Type == (int) OscType::Sample ? parameterValue("OSC1_SAMPLE_START", 0.0f) : 0.0f,
        osc2Type == (int) OscType::Sample ? parameterValue("OSC2_SAMPLE_START", 0.0f) : 0.0f,
        osc3Type == (int) OscType::Sample ? parameterValue("OSC3_SAMPLE_START", 0.0f) : 0.0f
    };
    const std::array<bool, 3> oscSampleRevs {
        osc1Type == (int) OscType::Sample && parameterValue("OSC1_SAMPLE_REVERSE", 0.0f) >= 0.5f,
        osc2Type == (int) OscType::Sample && parameterValue("OSC2_SAMPLE_REVERSE", 0.0f) >= 0.5f,
        osc3Type == (int) OscType::Sample && parameterValue("OSC3_SAMPLE_REVERSE", 0.0f) >= 0.5f
    };

    for (int i = 0; i < synth.getNumVoices(); ++i)
    {
        if (auto *v = dynamic_cast<SynthVoice *>(synth.getVoice(i)))
        {
            v->setHostTransport(lastKnownArpBpm, hostPpq, hostPlaying);
            v->setGlobalFreeLfoState(globalFreeLfo);
            v->setGlitchPitchMod(voicePitchMod, buffer.getNumSamples());
            v->setMacroOverrides(macroAutomation);

            v->applyEnvelopeSettings(envelopeSettings);

            v->setOsc1Enabled(osc1On);
            v->setOsc2Enabled(osc2On);
            v->setOsc3Enabled(osc3On);

            std::array<OscData*, 3> oscillators {
                &v->getOscillator1(), &v->getOscillator2(), &v->getOscillator3()
            };

            for (size_t o = 0; o < oscillators.size(); ++o)
            {
                if (! oscEnabledFlags[o])
                    continue;
                auto* osc = oscillators[o];
                const auto type = static_cast<OscType>(oscTypes[o]);
                osc->setOscType(type);
                osc->setStereoWidth(oscStereoWidths[o]);
                osc->setPitch(oscPitchTotals[o]);
                osc->setPhaseDegrees(oscillatorPhases[o]);
                osc->setPhaseRandom(oscillatorPhaseRandom[o]);
                osc->setUnisonVoices(oscillatorUnisonVoices[o]);
                osc->setUnisonDetune(oscillatorUnisonDetune[o]);

                if (type == OscType::Analog)
                {
                    osc->setWaveType(static_cast<WaveType>(oscWaveTypes[o]));
                    osc->setPWMWidth(oscPwmWidths[o]);
                    osc->setSyncRatio(oscillatorSyncRatios[o]);
                }
                else if (type == OscType::FM)
                {
                    osc->setFmParams(oscFmDepths[o], oscFmFreqs[o]);
                    osc->setFmRatioChoice(oscFmRatios[o]);
                }
                else if (type == OscType::Wavetable)
                {
                    osc->setWavetableParams(oscillatorWtTables[o],
                                            oscillatorWtPos[o],
                                            oscillatorWtWarpModes[o],
                                            oscillatorWtWarp[o]);
                }
                else if (type == OscType::Noise)
                {
                    osc->setNoiseType(oscNoiseTypes[o]);
                }
                else if (type == OscType::Sub)
                {
                    osc->setSubParams(oscSubShapes[o], oscSubDrives[o]);
                }
                else if (type == OscType::Sample)
                {
                    osc->setSampleParams((int) o, oscSampleIndices[o], oscSampleLoops[o],
                                         oscSampleStarts[o], oscSampleRevs[o]);
                }
            }
        }
    }

    // Level taps for the signal-flow view: the voices measure their stages only while a view asks for it
    const bool tapsWanted = signalTapsWanted.load(std::memory_order_relaxed);
    if (tapsWanted || voiceTapsOn)
    {
        for (int voiceIndex = 0; voiceIndex < synth.getNumVoices(); ++voiceIndex)
            if (auto* voice = dynamic_cast<SynthVoice*>(synth.getVoice(voiceIndex)))
                voice->setStageTaps(tapsWanted);
        voiceTapsOn = tapsWanted;
    }

    synth.renderNextBlock(buffer, midiMessages, 0, buffer.getNumSamples());

    if (tapsWanted)
    {
        SynthVoice::StageTaps sum;
        for (int voiceIndex = 0; voiceIndex < synth.getNumVoices(); ++voiceIndex)
            if (auto* voice = dynamic_cast<SynthVoice*>(synth.getVoice(voiceIndex)))
            {
                const auto& taps = voice->getStageTaps();
                // Voices add up as uncorrelated signals: root of the summed squares of their peaks
                const auto add = [](float& total, float peak) { total += peak * peak; };
                for (size_t osc = 0; osc < sum.osc.size(); ++osc)
                    add(sum.osc[osc], taps.osc[osc]);
                add(sum.drive, taps.drive);
                add(sum.filter1In, taps.filter1In);   add(sum.filter1Out, taps.filter1Out);
                add(sum.filter2In, taps.filter2In);   add(sum.filter2Out, taps.filter2Out);
                add(sum.ampIn, taps.ampIn);           add(sum.ampOut, taps.ampOut);
            }
        for (auto& osc : sum.osc)
            osc = std::sqrt(osc);
        for (float* total : { &sum.drive, &sum.filter1In, &sum.filter1Out, &sum.filter2In, &sum.filter2Out, &sum.ampIn, &sum.ampOut })
            *total = std::sqrt(*total);
        const int tapSamples = buffer.getNumSamples();
        for (int osc = 0; osc < 3; ++osc)
            publishSignalTap(tapOsc1 + osc, sum.osc[(size_t) osc], tapSamples);
        publishSignalTap(tapDrive, sum.drive, tapSamples);
        publishSignalTap(tapFilter1In, sum.filter1In, tapSamples);   publishSignalTap(tapFilter1Out, sum.filter1Out, tapSamples);
        publishSignalTap(tapFilter2In, sum.filter2In, tapSamples);   publishSignalTap(tapFilter2Out, sum.filter2Out, tapSamples);
        publishSignalTap(tapAmpIn, sum.ampIn, tapSamples);           publishSignalTap(tapAmpOut, sum.ampOut, tapSamples);
    }

    // The FX-Sequencer, with its input and output level for the signal-flow view
    const FxChain::Params* sequencerRackParams = nullptr;   // bank A settings for the FX-Seq effect rows, set once read
    const auto runSequencer = [&](juce::AudioBuffer<float>& target)
    {
        const bool measure = tapsWanted && glitchParams.enabled;
        if (measure)
            publishSignalTap(tapSeqIn, target.getMagnitude(0, target.getNumSamples()), target.getNumSamples());
        glitchStep.processAudio(target, glitchParams, sequencerRackParams);
        if (measure)
            publishSignalTap(tapSeqOut, target.getMagnitude(0, target.getNumSamples()), target.getNumSamples());
    };

    // Signal routing: 0 Filter > FX-Seq > FX rack
    //                 1 Drive > Filter > FX-Seq > FX rack (the rack's distortion runs per voice, in front of the filters)
    //                 2 Filter > tone FX > FX-Seq > Delay / Reverb (the sequencer chops the shaped sound, the tails ring out)
    //                 3 Filter > FX rack, with the FX-Seq as a parallel layer beside it
    const int signalRouting = juce::jlimit(0, 3, (int) parameterValue("SIGNAL_ROUTING", 0.0f));
    const bool driveBeforeFilter = signalRouting == 1;
    const bool splitRack = signalRouting == 2;
    const bool parallelSequencer = signalRouting == 3 && glitchParams.enabled
        && buffer.getNumSamples() <= sequencerLayer.getNumSamples()
        && buffer.getNumChannels() <= sequencerLayer.getNumChannels();
    float cutoff1Sum = 0.0f;
    float cutoff2Sum = 0.0f;
    std::array<float, (size_t) ModulationMatrix::Source::count> modulationSourceSums {};
    SynthVoice::GlobalModValues globalModSum {};
    std::array<float, ModulationMatrix::parameterDestinationCount> parameterModSum {};
    float latestLfo1Phase = 0.0f;
    float latestLfo2Phase = 0.0f;
    int latestStepIndex = 0;
    int activeVoiceCount = 0;

    for (int voiceIndex = 0; voiceIndex < synth.getNumVoices(); ++voiceIndex)
    {
        if (auto* voice = dynamic_cast<SynthVoice*>(synth.getVoice(voiceIndex));
            voice != nullptr && voice->isVoiceActive())
        {
            if (voice->consumeNoteStarted())
            {
                visualLastNote.store(voice->getCurrentMidiNote(), std::memory_order_relaxed);
                visualNoteStartSerial.fetch_add(1, std::memory_order_relaxed);
            }
            cutoff1Sum += voice->getVisualFilterCutoffHz(0);
            cutoff2Sum += voice->getVisualFilterCutoffHz(1);
            latestLfo1Phase = voice->getVisualLfoPhase(0);
            latestLfo2Phase = voice->getVisualLfoPhase(1);
            latestStepIndex = voice->getVisualStepLfoIndex();

            // Shared (not per-voice) targets take the strongest voice's modulation, not the mean: with the
            // mean, every voice still releasing (its envelopes near zero) pulled the movement down to a sliver
            const auto strongest = [](float& kept, float candidate) noexcept
            {
                if (std::abs(candidate) > std::abs(kept))
                    kept = candidate;
            };
            const auto gMod = voice->getLastGlobalModValues();
            strongest(globalModSum.fxDistMix,   gMod.fxDistMix);
            strongest(globalModSum.fxChorusMix, gMod.fxChorusMix);
            strongest(globalModSum.fxDelayMix,  gMod.fxDelayMix);
            strongest(globalModSum.fxReverbMix, gMod.fxReverbMix);
            strongest(globalModSum.masterPan,   gMod.masterPan);

            const auto& voiceParameterMod = voice->getParameterModulation();
            for (size_t index = 0; index < parameterModSum.size(); ++index)
                strongest(parameterModSum[index], voiceParameterMod[index]);

            for (int source = 0; source < (int) ModulationMatrix::Source::count; ++source)
                strongest(modulationSourceSums[(size_t) source], voice->getVisualModulationSourceValue(source));

            ++activeVoiceCount;
        }
    }

    // Advance the continuous global FREE-mode LFO clocks by one block (runs even with 0 active voices!)
    {
        const double sr = getSampleRate() > 0.0 ? getSampleRate() : 48000.0;
        const double blockSec = (double) buffer.getNumSamples() / sr;
        const auto advanceFreeLfo = [&](double& ph, float& rCurr, float& rNext,
                                        bool synced, int divIdx, float rateHz)
        {
            const double hz = synced ? MusicalTime::getFrequencyHz(divIdx, lastKnownArpBpm)
                                     : (double) juce::jlimit(0.0f, 100.0f, rateHz);
            if (synced && hostPlaying && std::isfinite(hostPpq))
            {
                const double beats = MusicalTime::getBeatsPerCycle(divIdx);
                if (beats > 0.0)
                {
                    const double cyc = (hostPpq + blockSec * (lastKnownArpBpm / 60.0)) / beats;
                    ph = cyc - std::floor(cyc);
                    if (ph < 0.0) ph += 1.0;
                    return;
                }
            }
            ph += hz * blockSec;
            if (ph >= 1.0)
            {
                ph -= std::floor(ph);
                rCurr = rNext;
                rNext = freeLfoRng.nextFloat() * 2.0f - 1.0f;
            }
        };

        advanceFreeLfo(globalFreeLfo.lfo1Phase, globalFreeLfo.lfo1Rand, globalFreeLfo.lfo1NextRand,
                       parameterValue("LFO_SYNC", 0.0f) >= 0.5f,
                       (int) parameterValue("LFO_DIVISION", 4.0f),
                       parameterValue("LFO_RATE", 2.0f));
        advanceFreeLfo(globalFreeLfo.lfo2Phase, globalFreeLfo.lfo2Rand, globalFreeLfo.lfo2NextRand,
                       parameterValue("LFO2_SYNC", 0.0f) >= 0.5f,
                       (int) parameterValue("LFO2_DIVISION", 4.0f),
                       parameterValue("LFO2_RATE", 2.0f));

        const bool stSync = parameterValue("STEP_LFO_SYNC", 1.0f) >= 0.5f;
        const int stDiv = (int) parameterValue("STEP_LFO_DIVISION", 6.0f);
        const int stLen = juce::jlimit(1, stepLfoMaxSteps, (int) parameterValue("STEP_LFO_LENGTH", 8.0f));
        const float stSwing = juce::jlimit(0.0f, 0.5f, parameterValue("STEP_LFO_SWING", 0.0f));
        const double stHz = stSync ? MusicalTime::getFrequencyHz(stDiv, lastKnownArpBpm)
                                   : (double) juce::jlimit(0.0f, 80.0f, parameterValue("STEP_LFO_RATE", 4.0f));
        if (stSync && hostPlaying && std::isfinite(hostPpq))
        {
            const double beats = MusicalTime::getBeatsPerCycle(stDiv);
            if (beats > 0.0)
            {
                const double total = (hostPpq + blockSec * (lastKnownArpBpm / 60.0)) / beats;
                const int64_t pair = (int64_t) std::floor(total * 0.5);
                const double inPair = total - 2.0 * (double) pair;
                globalFreeLfo.stepOffBeat = inPair >= 1.0 + (double) stSwing;
                const int64_t ord = pair * 2 + (globalFreeLfo.stepOffBeat ? 1 : 0);
                globalFreeLfo.stepIndex = (int) (((ord % stLen) + stLen) % stLen);
                globalFreeLfo.stepPhase = globalFreeLfo.stepOffBeat ? inPair - (1.0 + (double) stSwing) : inPair;
            }
        }
        else
        {
            globalFreeLfo.stepPhase += stHz * blockSec;
            for (int guard = 0; guard < 64; ++guard)
            {
                const double stepLen = globalFreeLfo.stepOffBeat ? (1.0 - (double) stSwing) : (1.0 + (double) stSwing);
                if (globalFreeLfo.stepPhase < stepLen)
                    break;
                globalFreeLfo.stepPhase -= stepLen;
                globalFreeLfo.stepIndex = (globalFreeLfo.stepIndex + 1) % stLen;
                globalFreeLfo.stepOffBeat = ! globalFreeLfo.stepOffBeat;
            }
        }
    }

    activeVoiceCountAtomic.store(activeVoiceCount);

    SynthVoice::GlobalModValues avgGlobalMod {};
    if (activeVoiceCount > 0)
    {
        const float invVoices = 1.0f / (float) activeVoiceCount;
        visualFilterCutoff1Hz.store(cutoff1Sum * invVoices);
        visualFilterCutoff2Hz.store(cutoff2Sum * invVoices);
        visualLfo1Phase.store(latestLfo1Phase);
        visualLfo2Phase.store(latestLfo2Phase);
        visualStepLfoIndex.store(latestStepIndex);

        avgGlobalMod = globalModSum;   // already the strongest voice's values
        for (size_t index = 0; index < parameterModSum.size(); ++index)
            parameterModulation[index] = parameterModSum[index];

        for (int source = 0; source < (int) ModulationMatrix::Source::count; ++source)
            visualModulationSources[(size_t) source].store(modulationSourceSums[(size_t) source]);
    }
    else
    {
        visualFilterCutoff1Hz.store(std::numeric_limits<float>::quiet_NaN());
        visualFilterCutoff2Hz.store(std::numeric_limits<float>::quiet_NaN());
        // Keep FREE-mode LFO playheads visibly gliding even when no voices are held
        if (parameterValue("LFO_ENABLE", 0.0f) >= 0.5f && (int) parameterValue("LFO_MODE", 0.0f) == (int) LfoData::TriggerMode::free)
            visualLfo1Phase.store((float) std::fmod(globalFreeLfo.lfo1Phase + (double) (parameterValue("LFO_PHASE", 0.0f) / 360.0f), 1.0));
        if (parameterValue("LFO2_ENABLE", 0.0f) >= 0.5f && (int) parameterValue("LFO2_MODE", 0.0f) == (int) LfoData::TriggerMode::free)
            visualLfo2Phase.store((float) std::fmod(globalFreeLfo.lfo2Phase + (double) (parameterValue("LFO2_PHASE", 0.0f) / 360.0f), 1.0));
        if (parameterValue("STEP_LFO_ENABLE", 0.0f) >= 0.5f && (int) parameterValue("STEP_LFO_MODE", 0.0f) == (int) LfoData::TriggerMode::free)
            visualStepLfoIndex.store(globalFreeLfo.stepIndex);
        parameterModulation.fill(0.0f);

        for (auto& source : visualModulationSources)
            source.store(0.0f);
        visualModulationSources[(size_t) ModulationMatrix::Source::pitchBend].store(
            visualPitchWheel.load(std::memory_order_relaxed));
        visualModulationSources[(size_t) ModulationMatrix::Source::modWheel].store(
            visualModWheel.load(std::memory_order_relaxed) * parameterCache.get("MOD_WHEEL_DEPTH", 1.0f));
    }

    // Master FX Rack (Distortion -> Chorus -> Delay -> Reverb -> Soft Limiter)
    // The rack has two banks of every effect: bank A reads the FX_ parameters (and their matrix
    // modulation), bank B the FX2_ copies.
    // Which effect sits in each of the eight slots, in processing order
    std::array<int, FxChain::numSlots> rackOrder {};
    std::array<int, FxChain::numSlots> rackBus {};
    {
        static const std::array<const char*, FxChain::numSlots> slotIds {
            "FX_SLOT_1", "FX_SLOT_2", "FX_SLOT_3", "FX_SLOT_4", "FX_SLOT_5", "FX_SLOT_6", "FX_SLOT_7", "FX_SLOT_8"
        };
        static const std::array<const char*, FxChain::numSlots> busIds {
            "FX_SLOT_1_BUS", "FX_SLOT_2_BUS", "FX_SLOT_3_BUS", "FX_SLOT_4_BUS",
            "FX_SLOT_5_BUS", "FX_SLOT_6_BUS", "FX_SLOT_7_BUS", "FX_SLOT_8_BUS"
        };
        for (size_t slot = 0; slot < slotIds.size(); ++slot)
        {
            rackOrder[slot] = (int) parameterValue(slotIds[slot], (float) FxChain::emptySlot);
            rackBus[slot]   = juce::jlimit(0, 2, (int) parameterValue(busIds[slot], 0.0f));
        }
    }

    // Bank B's ~120 parameters are only read while one of its effects sits in a slot;
    // furthermore, any individual effect that is neither placed+enabled nor used by FX-SEQ skips all its parameter reads.
    bool bankInRack[FxChain::numBanks] {};
    std::array<std::array<bool, FxChain::numEffects>, FxChain::numBanks> placedEffect {};
    for (const int rackId : rackOrder)
        if (FxChain::isRackEffect(rackId))
        {
            const int b = FxChain::bankOfRackId(rackId);
            const int t = FxChain::typeOfRackId(rackId);
            bankInRack[b] = true;
            if (juce::isPositiveAndBelow(t, FxChain::numEffects))
                placedEffect[(size_t) b][(size_t) t] = true;
        }

    std::array<bool, FxChain::numEffects> userFxNeeds {};
    bool anyUserFxNeeded = false;
    if (glitchParams.enabled)
    {
        for (int row = 0; row < GlitchStepEngine::numUserRows; ++row)
        {
            const int fx = GlitchStepEngine::getUserRowEffect(glitchParams.userRowType[(size_t) row]);
            if (juce::isPositiveAndBelow(fx, FxChain::numEffects))
            {
                userFxNeeds[(size_t) fx] = true;
                anyUserFxNeeded = true;
            }
        }
    }

    // Bank 0 = FX Rack Bank A (FX_), Bank 1 = FX Rack Bank B (FX2_), Bank 2 = Dedicated FX-SEQ User FX Bank (FXS_)
    std::array<FxChain::Params, FxChain::numBanks + 1> fxBankParams;
    for (int bank = 0; bank < FxChain::numBanks + 1; ++bank)
    {
        if (bank == 1 && ! bankInRack[1])
            continue;
        if (bank == 2 && ! anyUserFxNeeded)
            continue;
        auto& fxParams = fxBankParams[(size_t) bank];
        const auto fxValue = [&](const char* id, float fallback)
        {
            if (bank == 0)
                return parameterValue(id, fallback);
            if (bank == 2)
                return fxSeqBankValue(id, fallback);
            // Matrix routes onto the second instance are listed under their FX2_ id
            for (int index = 0; index < parameterOverrideCount; ++index)
                if (const char* overrideId = parameterOverrides[(size_t) index].id;
                    std::strncmp(overrideId, "FX2_", 4) == 0 && std::strncmp(id, "FX_", 3) == 0
                    && std::strcmp(overrideId + 4, id + 3) == 0)
                    return parameterOverrides[(size_t) index].value;
            return fxBankBValue(id, fallback);
        };
        const auto rateValue = [&](const char* rateId, const char* syncId, const char* divisionId, float fallback)
        {
            if (fxValue(syncId, 0.0f) >= 0.5f)
                return (float) MusicalTime::getFrequencyHz((int) fxValue(divisionId, 4.0f), lastKnownArpBpm);
            return fxValue(rateId, fallback);
        };
        const auto isPlaced = [&](int fxIdx) noexcept -> bool
        {
            return bank < FxChain::numBanks && placedEffect[(size_t) bank][(size_t) fxIdx];
        };
        const auto isNeeded = [&](int fxIdx, bool enabledFlag) noexcept
        {
            return bank == 2 ? userFxNeeds[(size_t) fxIdx]
                             : (placedEffect[(size_t) bank][(size_t) fxIdx] && enabledFlag);
        };

        // With "Drive > Filter" the voices have already applied the distortion in front of their filters
        fxParams.distEnable = (bank == 1 || ! driveBeforeFilter) && isPlaced(FxChain::distortion)
                           && fxValue("FX_DIST_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::distortion, fxParams.distEnable))
        {
            fxParams.distType     = (int) fxValue("FX_DIST_TYPE", 0.0f);
            fxParams.distDrive    = fxValue("FX_DIST_DRIVE", 0.35f);
            fxParams.distMix      = juce::jlimit(0.0f, 1.0f, fxValue("FX_DIST_MIX", 0.5f) + (bank == 0 ? avgGlobalMod.fxDistMix : 0.0f));
            fxParams.distTone     = fxValue("FX_DIST_TONE", 1.0f);
            fxParams.distLoCutHz  = fxValue("FX_DIST_LOCUT", 20.0f);
            fxParams.distBias     = fxValue("FX_DIST_BIAS", 0.0f);
            fxParams.distOutputDb = fxValue("FX_DIST_OUTPUT", 0.0f);
            fxParams.distInputDb  = fxValue("FX_DIST_INPUT", 0.0f);
        }

        fxParams.filterEnable = isPlaced(FxChain::filterFx) && fxValue("FX_FILTER_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::filterFx, fxParams.filterEnable))
        {
            fxParams.filterType     = (int) fxValue("FX_FILTER_TYPE", 0.0f);
            fxParams.filterCutoffHz = fxValue("FX_FILTER_CUTOFF", 2000.0f);
            fxParams.filterRes      = fxValue("FX_FILTER_RES", 0.2f);
            fxParams.filterMix      = fxValue("FX_FILTER_MIX", 1.0f);
            fxParams.filterSlope    = (int) fxValue("FX_FILTER_SLOPE", 0.0f);
            fxParams.filterDriveDb  = fxValue("FX_FILTER_DRIVE", 0.0f);
            fxParams.filterFat      = fxValue("FX_FILTER_FAT", 0.0f);
        }

        fxParams.phaserEnable = isPlaced(FxChain::phaserFx) && fxValue("FX_PHASER_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::phaserFx, fxParams.phaserEnable))
        {
            fxParams.phaserRate     = rateValue("FX_PHASER_RATE", "FX_PHASER_SYNC", "FX_PHASER_DIVISION", 0.5f);
            fxParams.phaserDepth    = fxValue("FX_PHASER_DEPTH", 0.6f);
            fxParams.phaserCentreHz = fxValue("FX_PHASER_FREQ", 1000.0f);
            fxParams.phaserFeedback = fxValue("FX_PHASER_FDBK", 0.4f);
            fxParams.phaserMix      = fxValue("FX_PHASER_MIX", 0.5f);
        }

        fxParams.flangerEnable = isPlaced(FxChain::flangerFx) && fxValue("FX_FLANGER_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::flangerFx, fxParams.flangerEnable))
        {
            fxParams.flangerRate     = rateValue("FX_FLANGER_RATE", "FX_FLANGER_SYNC", "FX_FLANGER_DIVISION", 0.3f);
            fxParams.flangerDepth    = fxValue("FX_FLANGER_DEPTH", 0.6f);
            fxParams.flangerFeedback = fxValue("FX_FLANGER_FDBK", 0.5f);
            fxParams.flangerMix      = fxValue("FX_FLANGER_MIX", 0.5f);
        }

        fxParams.compEnable = isPlaced(FxChain::compressorFx) && fxValue("FX_COMP_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::compressorFx, fxParams.compEnable))
        {
            fxParams.compThresholdDb = fxValue("FX_COMP_THRESH", -18.0f);
            fxParams.compRatio       = fxValue("FX_COMP_RATIO", 4.0f);
            fxParams.compAttackMs    = fxValue("FX_COMP_ATTACK", 10.0f);
            fxParams.compReleaseMs   = fxValue("FX_COMP_RELEASE", 120.0f);
            fxParams.compMix         = fxValue("FX_COMP_MIX", 1.0f);
        }

        fxParams.eqEnable = isPlaced(FxChain::eqFx) && fxValue("FX_EQ_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::eqFx, fxParams.eqEnable))
        {
            fxParams.eqLowDb  = fxValue("FX_EQ_LOW", 0.0f);
            fxParams.eqMidDb  = fxValue("FX_EQ_MID", 0.0f);
            fxParams.eqMidHz  = fxValue("FX_EQ_MIDFREQ", 1000.0f);
            fxParams.eqHighDb = fxValue("FX_EQ_HIGH", 0.0f);
        }

        fxParams.crushEnable = isPlaced(FxChain::crushFx) && fxValue("FX_CRUSH_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::crushFx, fxParams.crushEnable))
        {
            fxParams.crushBits = fxValue("FX_CRUSH_BITS", 8.0f);
            fxParams.crushRate = fxValue("FX_CRUSH_RATE", 0.3f);
            fxParams.crushMix  = fxValue("FX_CRUSH_MIX", 1.0f);
        }

        fxParams.tremEnable = isPlaced(FxChain::tremoloFx) && fxValue("FX_TREM_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::tremoloFx, fxParams.tremEnable))
        {
            fxParams.tremRate   = rateValue("FX_TREM_RATE", "FX_TREM_SYNC", "FX_TREM_DIVISION", 4.0f);
            fxParams.tremDepth  = fxValue("FX_TREM_DEPTH", 0.6f);
            fxParams.tremStereo = fxValue("FX_TREM_STEREO", 0.0f);
            fxParams.tremShape  = fxValue("FX_TREM_SHAPE", 0.0f);
        }

        fxParams.tapeEnable = isPlaced(FxChain::tapeStopFx) && fxValue("FX_TAPE_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::tapeStopFx, fxParams.tapeEnable))
        {
            fxParams.tapeMode    = (int) fxValue("FX_TAPE_MODE", 0.0f);
            fxParams.tapeSpeed   = fxValue("FX_TAPE_SPEED", 0.45f);
            fxParams.tapeCurve   = fxValue("FX_TAPE_CURVE", 0.5f);
            fxParams.tapeFlutter = fxValue("FX_TAPE_FLUTTER", 0.2f);
            fxParams.tapeMix     = fxValue("FX_TAPE_MIX", 1.0f);
        }

        fxParams.stutterEnable = isPlaced(FxChain::stutterFx) && fxValue("FX_STUTTER_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::stutterFx, fxParams.stutterEnable))
        {
            fxParams.stutterMode     = (int) fxValue("FX_STUTTER_MODE", 0.0f);
            fxParams.stutterRate     = fxValue("FX_STUTTER_RATE", 0.5f);
            fxParams.stutterGate     = fxValue("FX_STUTTER_GATE", 0.85f);
            fxParams.stutterPitch    = fxValue("FX_STUTTER_PITCH", 0.0f);
            fxParams.stutterFeedback = fxValue("FX_STUTTER_FDBK", 0.35f);
            fxParams.stutterMix      = fxValue("FX_STUTTER_MIX", 1.0f);
        }

        fxParams.grainEnable = isPlaced(FxChain::granularFx) && fxValue("FX_GRAIN_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::granularFx, fxParams.grainEnable))
        {
            fxParams.grainMode     = (int) fxValue("FX_GRAIN_MODE", 0.0f);
            fxParams.grainSizeMs   = fxValue("FX_GRAIN_SIZE", 65.0f);
            fxParams.grainDensity  = fxValue("FX_GRAIN_DENSITY", 0.7f);
            fxParams.grainPitch    = fxValue("FX_GRAIN_PITCH", 0.0f);
            fxParams.grainScatter  = fxValue("FX_GRAIN_SCATTER", 0.35f);
            fxParams.grainFeedback = fxValue("FX_GRAIN_FDBK", 0.3f);
            fxParams.grainSpread   = fxValue("FX_GRAIN_SPREAD", 0.6f);
            fxParams.grainMix      = fxValue("FX_GRAIN_MIX", 0.5f);
        }

        fxParams.ringEnable = isPlaced(FxChain::ringModFx) && fxValue("FX_RING_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::ringModFx, fxParams.ringEnable))
        {
            fxParams.ringMode   = (int) fxValue("FX_RING_MODE", 0.0f);
            fxParams.ringFreqHz = fxValue("FX_RING_FREQ", 220.0f);
            fxParams.ringSpread = fxValue("FX_RING_SPREAD", 0.25f);
            fxParams.ringDrive  = fxValue("FX_RING_DRIVE", 0.3f);
            fxParams.ringTone   = fxValue("FX_RING_TONE", 0.75f);
            fxParams.ringMix    = fxValue("FX_RING_MIX", 0.5f);
        }

        fxParams.resEnable = isPlaced(FxChain::resonatorFx) && fxValue("FX_RES_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::resonatorFx, fxParams.resEnable))
        {
            fxParams.resMode    = (int) fxValue("FX_RES_MODE", 0.0f);
            fxParams.resPitchHz = fxValue("FX_RES_PITCH", 180.0f);
            fxParams.resDecay   = fxValue("FX_RES_DECAY", 0.72f);
            fxParams.resDamp    = fxValue("FX_RES_DAMP", 0.35f);
            fxParams.resSpread  = fxValue("FX_RES_SPREAD", 0.3f);
            fxParams.resMix     = fxValue("FX_RES_MIX", 0.5f);
        }

        fxParams.pitchEnable = isPlaced(FxChain::pitchFx) && fxValue("FX_PITCH_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::pitchFx, fxParams.pitchEnable))
        {
            fxParams.pitchMode      = (int) fxValue("FX_PITCH_MODE", 0.0f);
            fxParams.pitchSemitones = fxValue("FX_PITCH_SEMI", 0.0f);
            fxParams.pitchFine      = fxValue("FX_PITCH_FINE", 15.0f);
            fxParams.pitchDelayMs   = fxValue("FX_PITCH_DELAY", 22.0f);
            fxParams.pitchFeedback  = fxValue("FX_PITCH_FDBK", 0.0f);
            fxParams.pitchMix       = fxValue("FX_PITCH_MIX", 0.5f);
        }

        fxParams.transEnable = isPlaced(FxChain::transientFx) && fxValue("FX_TRANS_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::transientFx, fxParams.transEnable))
        {
            fxParams.transMode    = (int) fxValue("FX_TRANS_MODE", 0.0f);
            fxParams.transAttack  = fxValue("FX_TRANS_ATTACK", 0.35f);
            fxParams.transSustain = fxValue("FX_TRANS_SUSTAIN", 0.0f);
            fxParams.transSens    = fxValue("FX_TRANS_SENS", 0.5f);
            fxParams.transDrive   = fxValue("FX_TRANS_DRIVE", 0.15f);
            fxParams.transMix     = fxValue("FX_TRANS_MIX", 1.0f);
        }

        fxParams.formantEnable = isPlaced(FxChain::formantFx) && fxValue("FX_FORMANT_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::formantFx, fxParams.formantEnable))
        {
            fxParams.formantMode  = (int) fxValue("FX_FORMANT_MODE", 0.0f);
            fxParams.formantVowel = fxValue("FX_FORMANT_VOWEL", 0.35f);
            fxParams.formantShift = fxValue("FX_FORMANT_SHIFT", 0.0f);
            fxParams.formantRes   = fxValue("FX_FORMANT_RES", 0.65f);
            fxParams.formantEnv   = fxValue("FX_FORMANT_ENV", 0.35f);
            fxParams.formantMix   = fxValue("FX_FORMANT_MIX", 0.75f);
        }

        fxParams.chorusEnable = isPlaced(FxChain::chorusFx) && fxValue("FX_CHORUS_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::chorusFx, fxParams.chorusEnable))
        {
            fxParams.chorusRate        = rateValue("FX_CHORUS_RATE", "FX_CHORUS_SYNC", "FX_CHORUS_DIVISION", 0.8f);
            fxParams.chorusDepth       = fxValue("FX_CHORUS_DEPTH", 0.35f);
            fxParams.chorusMode        = (int) fxValue("FX_CHORUS_MODE", 0.0f);
            fxParams.chorusDelayMs     = fxValue("FX_CHORUS_DELAY", 7.0f);
            fxParams.chorusFeedback    = fxValue("FX_CHORUS_FDBK", 0.15f);
            fxParams.chorusSpread      = fxValue("FX_CHORUS_SPREAD", 1.0f);
            fxParams.chorusOffsetMs    = fxValue("FX_CHORUS_OFFSET", 0.0f);
            fxParams.chorusSmear       = fxValue("FX_CHORUS_SMEAR", 0.0f);
            fxParams.chorusDetuneCents = fxValue("FX_CHORUS_DETUNE", 0.0f);
            fxParams.chorusLoCutHz     = fxValue("FX_CHORUS_LOCUT", 20.0f);
            fxParams.chorusHiCutHz     = fxValue("FX_CHORUS_HICUT", 20000.0f);
            fxParams.chorusMix         = juce::jlimit(0.0f, 1.0f, fxValue("FX_CHORUS_MIX", 0.35f) + (bank == 0 ? avgGlobalMod.fxChorusMix : 0.0f));
        }

        fxParams.delayEnable = isPlaced(FxChain::delayFx) && fxValue("FX_DELAY_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::delayFx, fxParams.delayEnable))
        {
            fxParams.delaySync      = fxValue("FX_DELAY_SYNC", 1.0f) >= 0.5f;
            fxParams.delayDivision  = (int) fxValue("FX_DELAY_DIVISION", 5.0f);
            fxParams.delayTimeMs    = fxValue("FX_DELAY_TIME", 350.0f);
            fxParams.delayLink      = fxValue("FX_DELAY_LINK", 1.0f) >= 0.5f;
            fxParams.delayMode      = (int) fxValue("FX_DELAY_MODE", 0.0f);
            fxParams.delaySmear     = fxValue("FX_DELAY_SMEAR", 0.0f);
            fxParams.delayShimmer   = fxValue("FX_DELAY_SHIMMER", 0.0f);
            fxParams.delayFilterHz  = fxValue("FX_DELAY_FILTER", 1200.0f);
            fxParams.delayFilterRes = fxValue("FX_DELAY_RES", 0.4f);
            fxParams.delayDivisionR = (int) fxValue("FX_DELAY_DIVISION_R", 5.0f);
            fxParams.delayTimeMsR   = fxValue("FX_DELAY_TIME_R", 350.0f);
            fxParams.delayFeedback  = fxValue("FX_DELAY_FEEDBACK", 0.38f);
            fxParams.delayPingPong  = fxValue("FX_DELAY_PINGPONG", 1.0f) >= 0.5f;
            fxParams.delayMix       = juce::jlimit(0.0f, 1.0f, fxValue("FX_DELAY_MIX", 0.28f) + (bank == 0 ? avgGlobalMod.fxDelayMix : 0.0f));
            fxParams.delayStereo    = fxValue("FX_DELAY_STEREO", 0.0f);
            fxParams.delayWide      = fxValue("FX_DELAY_WIDE", 1.0f);
            fxParams.delayDetune    = fxValue("FX_DELAY_DETUNE", 0.0f);
            fxParams.delayLoCutHz   = fxValue("FX_DELAY_LOCUT", 20.0f);
            fxParams.delayHiCutHz   = fxValue("FX_DELAY_HICUT", 6000.0f);
        }

        fxParams.reverbEnable = isPlaced(FxChain::reverbFx) && fxValue("FX_REVERB_ENABLE", 0.0f) >= 0.5f;
        if (isNeeded(FxChain::reverbFx, fxParams.reverbEnable))
        {
            fxParams.reverbSize       = fxValue("FX_REVERB_SIZE", 0.55f);
            fxParams.reverbDamp       = fxValue("FX_REVERB_DAMP", 0.45f);
            fxParams.reverbWidth      = fxValue("FX_REVERB_WIDTH", 0.85f);
            fxParams.reverbMix        = juce::jlimit(0.0f, 1.0f, fxValue("FX_REVERB_MIX", 0.25f) + (bank == 0 ? avgGlobalMod.fxReverbMix : 0.0f));
            fxParams.reverbPreDelayMs = fxValue("FX_REVERB_PREDELAY", 0.0f);
            fxParams.reverbLoCutHz    = fxValue("FX_REVERB_LOCUT", 20.0f);
            fxParams.reverbHiCutHz    = fxValue("FX_REVERB_HICUT", 20000.0f);
            fxParams.reverbMod        = fxValue("FX_REVERB_MOD", 0.0f);
            fxParams.reverbPingPong   = fxValue("FX_REVERB_PINGPONG", 0.0f) >= 0.5f;
            fxParams.reverbFreeze     = fxValue("FX_REVERB_FREEZE", 0.0f) >= 0.5f;
        }

        {
            // Only read output gain for effects that are active in this bank or used by FX-SEQ User FX
            static const std::array<const char*, FxChain::numEffects> gainIds {
                nullptr, "FX_CHORUS_GAIN", "FX_DELAY_GAIN", "FX_REVERB_GAIN", "FX_PHASER_GAIN", "FX_FLANGER_GAIN",
                "FX_COMP_GAIN", "FX_EQ_GAIN", "FX_CRUSH_GAIN", "FX_TREM_GAIN", nullptr, "FX_FILTER_GAIN",
                "FX_TAPE_GAIN", "FX_STUTTER_GAIN", "FX_GRAIN_GAIN", "FX_RING_GAIN",
                "FX_RES_GAIN", "FX_PITCH_GAIN", "FX_TRANS_GAIN", "FX_FORMANT_GAIN"
            };
            const std::array<bool, FxChain::numEffects> activeFlags {
                fxParams.distEnable, fxParams.chorusEnable, fxParams.delayEnable, fxParams.reverbEnable,
                fxParams.phaserEnable, fxParams.flangerEnable, fxParams.compEnable, fxParams.eqEnable,
                fxParams.crushEnable, fxParams.tremEnable, false, fxParams.filterEnable,
                fxParams.tapeEnable, fxParams.stutterEnable, fxParams.grainEnable, fxParams.ringEnable,
                fxParams.resEnable, fxParams.pitchEnable, fxParams.transEnable, fxParams.formantEnable
            };
            for (size_t effect = 0; effect < gainIds.size(); ++effect)
                fxParams.gainDb[effect] = (gainIds[effect] != nullptr && isNeeded((int) effect, activeFlags[effect]))
                                        ? fxValue(gainIds[effect], 0.0f)
                                        : 0.0f;
        }

        fxParams.limiterEnable = (bank == 0) ? (fxValue("MASTER_LIMITER", 1.0f) >= 0.5f) : false;
        fxParams.hostBpm       = lastKnownArpBpm;
    }
    auto& fxParams = fxBankParams[0];

    // The FX-Seq's user effect rows run their own effect instances with the dedicated FXS_ bank (bank 2),
    // completely independent from FX Rack bank A (FX_) and bank B (FX2_).
    sequencerRackParams = &fxBankParams[2];

    const int glitchFlowBus = juce::jlimit(0, 3, (int) parameterValue("GLITCH_FLOW_BUS", 0.0f));
    const int glitchFlowPos = juce::jlimit(0, FxChain::numSlots, (int) parameterValue("GLITCH_FLOW_POS", 0.0f));
    bool anyCustomBus = (glitchFlowBus != 0);
    if (! anyCustomBus)
        for (size_t slot = 0; slot < rackOrder.size(); ++slot)
            if (FxChain::isRackEffect(rackOrder[slot]) && rackBus[slot] != 0)
            {
                anyCustomBus = true;
                break;
            }

    if (anyCustomBus)
    {
        // Multi-bus flow: Bus A (Main) and Bus B (Parallel) split out of Amp, then sum into Post (Master Bus).
        std::array<bool, FxChain::numRackIds> done {};
        const int effSeqBus = glitchFlowBus > 0 ? (glitchFlowBus - 1) : (signalRouting == 3 ? 1 : 0);
        const int effSeqPos = glitchFlowBus > 0 ? glitchFlowPos : 0;

        const auto runBus = [&](juce::AudioBuffer<float>& target, int busIndex, bool includeSeq, int seqPos)
        {
            bool seqRan = false;
            for (int slot = 0; slot < FxChain::numSlots; ++slot)
            {
                if (includeSeq && ! seqRan && slot == seqPos)
                {
                    runSequencer(target);
                    seqRan = true;
                }
                if (rackBus[(size_t) slot] != busIndex)
                    continue;
                const int rackId = rackOrder[(size_t) slot];
                if (! FxChain::isRackEffect(rackId) || done[(size_t) rackId])
                    continue;
                done[(size_t) rackId] = true;
                const int bank = FxChain::bankOfRackId(rackId);
                fxChains[(size_t) bank].processEffect(FxChain::typeOfRackId(rackId), target, fxBankParams[(size_t) bank]);
            }
            if (includeSeq && ! seqRan)
                runSequencer(target);
        };

        const auto isRackEffectActive = [&](int rackId) noexcept -> bool
        {
            if (! FxChain::isRackEffect(rackId))
                return false;
            const auto& fp = fxBankParams[(size_t) FxChain::bankOfRackId(rackId)];
            switch (FxChain::typeOfRackId(rackId))
            {
                case FxChain::distortion:   return fp.distEnable    && fp.distMix > 0.001f;
                case FxChain::chorusFx:     return fp.chorusEnable  && fp.chorusMix > 0.001f;
                case FxChain::delayFx:      return fp.delayEnable   && fp.delayMix > 0.001f;
                case FxChain::reverbFx:     return fp.reverbEnable  && fp.reverbMix > 0.001f;
                case FxChain::phaserFx:     return fp.phaserEnable  && fp.phaserMix > 0.001f;
                case FxChain::flangerFx:    return fp.flangerEnable && fp.flangerMix > 0.001f;
                case FxChain::compressorFx: return fp.compEnable;
                case FxChain::eqFx:         return fp.eqEnable;
                case FxChain::crushFx:      return fp.crushEnable   && fp.crushMix > 0.001f;
                case FxChain::tremoloFx:    return fp.tremEnable    && fp.tremDepth > 0.001f;
                case FxChain::filterFx:     return fp.filterEnable  && fp.filterMix > 0.001f;
                case FxChain::tapeStopFx:   return fp.tapeEnable    && fp.tapeMix > 0.001f;
                case FxChain::stutterFx:    return fp.stutterEnable && fp.stutterMix > 0.001f;
                case FxChain::granularFx:   return fp.grainEnable   && fp.grainMix > 0.001f;
                case FxChain::ringModFx:    return fp.ringEnable    && fp.ringMix > 0.001f;
                case FxChain::resonatorFx:  return fp.resEnable     && fp.resMix > 0.001f;
                case FxChain::pitchFx:      return fp.pitchEnable   && fp.pitchMix > 0.001f;
                case FxChain::transientFx:  return fp.transEnable   && fp.transMix > 0.001f;
                case FxChain::formantFx:    return fp.formantEnable && fp.formantMix > 0.001f;
                default:                    return false;
            }
        };

        bool hasBusB = (effSeqBus == 1 && glitchParams.enabled);
        for (int slot = 0; slot < FxChain::numSlots && ! hasBusB; ++slot)
            if (rackBus[(size_t) slot] == 1 && isRackEffectActive(rackOrder[(size_t) slot]))
                hasBusB = true;

        const bool canRunParallel = hasBusB
            && buffer.getNumSamples() <= sequencerLayer.getNumSamples()
            && buffer.getNumChannels() <= sequencerLayer.getNumChannels();

        if (canRunParallel)
        {
            const int numSamples = buffer.getNumSamples();
            juce::AudioBuffer<float> busB(sequencerLayer.getArrayOfWritePointers(), buffer.getNumChannels(), numSamples);
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                busB.copyFrom(channel, 0, buffer, channel, 0, numSamples);

            runBus(buffer, 0, effSeqBus == 0, effSeqPos);
            runBus(busB,   1, effSeqBus == 1, effSeqPos);

            constexpr float layerGain = 0.7071f;
            buffer.applyGain(layerGain);
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                buffer.addFrom(channel, 0, busB, channel, 0, numSamples, layerGain);
        }
        else
        {
            runBus(buffer, 0, effSeqBus == 0 || effSeqBus == 1, effSeqPos);
        }

        // Post-sum bus (Master Bus): processes after Bus A + Bus B merge
        runBus(buffer, 2, effSeqBus == 2, effSeqPos);

        for (int rackId = 0; rackId < FxChain::numRackIds; ++rackId)
            if (! done[(size_t) rackId])
                fxChains[(size_t) FxChain::bankOfRackId(rackId)].clearEffectLevel(FxChain::typeOfRackId(rackId));
    }
    else
    {
        if (signalRouting <= 1)
            runSequencer(buffer);

        // Slots run left to right. An effect named in two slots runs once; one in no slot does not run.
        // With a stage given, only the tone effects or only the time effects (delay, reverb) run, and the
        // others keep their meters for the call that handles them.
        const auto runRack = [&](juce::AudioBuffer<float>& target, FxChain::Stage stage)
        {
            std::array<bool, FxChain::numRackIds> done {};
            const auto inStage = [stage](int type)
            {
                return stage == FxChain::Stage::all || FxChain::isTimeEffect(type) == (stage == FxChain::Stage::timeOnly);
            };
            for (const int rackId : rackOrder)
            {
                if (! FxChain::isRackEffect(rackId) || done[(size_t) rackId] || ! inStage(FxChain::typeOfRackId(rackId)))
                    continue;
                done[(size_t) rackId] = true;
                const int bank = FxChain::bankOfRackId(rackId);
                fxChains[(size_t) bank].processEffect(FxChain::typeOfRackId(rackId), target, fxBankParams[(size_t) bank]);
            }
            for (int rackId = 0; rackId < FxChain::numRackIds; ++rackId)
                if (! done[(size_t) rackId] && inStage(FxChain::typeOfRackId(rackId)))
                    fxChains[(size_t) FxChain::bankOfRackId(rackId)].clearEffectLevel(FxChain::typeOfRackId(rackId));
        };

        if (splitRack)
        {
            runRack(buffer, FxChain::Stage::toneOnly);
            runSequencer(buffer);
            runRack(buffer, FxChain::Stage::timeOnly);
        }
        else if (parallelSequencer)
        {
            // The sequencer works on its own copy; the rack keeps the unchopped sound. Each layer at -3 dB.
            const int numSamples = buffer.getNumSamples();
            juce::AudioBuffer<float> layer(sequencerLayer.getArrayOfWritePointers(), buffer.getNumChannels(), numSamples);
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                layer.copyFrom(channel, 0, buffer, channel, 0, numSamples);

            runSequencer(layer);
            runRack(buffer, FxChain::Stage::all);

            constexpr float layerGain = 0.7071f;
            buffer.applyGain(layerGain);
            for (int channel = 0; channel < buffer.getNumChannels(); ++channel)
                buffer.addFrom(channel, 0, layer, channel, 0, numSamples, layerGain);
        }
        else
        {
            runRack(buffer, FxChain::Stage::all);
        }
    }
    processMasterOutput(buffer, avgGlobalMod.masterPan);
    fxChains[0].processMasterLimiter(buffer, fxParams.limiterEnable);

    float finalPeakL = 0.0f;
    float finalPeakR = 0.0f;
    const int outCh = buffer.getNumChannels();
    const int outN = buffer.getNumSamples();
    if (outCh >= 1)
        finalPeakL = buffer.getMagnitude(0, 0, outN);
    finalPeakR = outCh >= 2 ? buffer.getMagnitude(1, 0, outN) : finalPeakL;
    outputMeterL.store(finalPeakL);
    outputMeterR.store(finalPeakR);

    waveformCapture.pushAudioBlock(buffer);
}

void SkiftAudioProcessor::setWaveformCaptureEnabled(bool shouldCapture) noexcept
{
    waveformCapture.setEnabled(shouldCapture);
}

bool SkiftAudioProcessor::popWaveformFrame(WaveformFrame& destination) noexcept
{
    return waveformCapture.pop(destination);
}

// Peak of a stage in this block, held with a short decay so the UI's slower polling still sees it
void SkiftAudioProcessor::publishSignalTap(int tap, float peak, int numSamples) noexcept
{
    auto& slot = signalTaps[(size_t) tap];
    const float decay = std::exp(-(float) numSamples / (0.08f * (float) juce::jmax(8000.0, getSampleRate())));
    slot.store(juce::jmax(peak, slot.load(std::memory_order_relaxed) * decay), std::memory_order_relaxed);
}

void SkiftAudioProcessor::processMasterOutput(juce::AudioBuffer<float>& buffer, float panModOffset)
{
    const int numChannels = buffer.getNumChannels();
    const int numSamples = buffer.getNumSamples();

    // DC blocker (5 Hz): pulse waves, asymmetric drive and bias leave an offset that otherwise eats the
    // limiter's headroom and clicks when notes stop
    {
        const float r = std::exp(-juce::MathConstants<float>::twoPi * 5.0f / (float) juce::jmax(8000.0, getSampleRate()));
        for (int channel = 0; channel < juce::jmin(2, numChannels); ++channel)
        {
            auto* data = buffer.getWritePointer(channel);
            float x1 = dcBlockX1[(size_t) channel], y1 = dcBlockY1[(size_t) channel];
            for (int i = 0; i < numSamples; ++i)
            {
                const float x = data[i];
                y1 = x - x1 + r * y1;
                x1 = x;
                data[i] = y1;
            }
            dcBlockX1[(size_t) channel] = x1;
            dcBlockY1[(size_t) channel] = std::abs(y1) < 1.0e-20f ? 0.0f : y1;
        }
    }

    masterGain.setTargetValue(juce::Decibels::decibelsToGain(
        parameterCache.find("MASTER_GAIN_DB")->load()));
    masterPan.setTargetValue(juce::jlimit(-1.0f, 1.0f,
        parameterCache.find("MASTER_PAN")->load() + panModOffset));

    const auto* widthParam = parameterCache.find("MASTER_WIDTH");
    const float width = widthParam != nullptr ? juce::jlimit(0.0f, 2.0f, widthParam->load()) : 1.0f;

    // BASS MONO: a 12 dB high-pass on the side signal, so everything below the frequency sits in the centre
    const auto* bassMonoParam = parameterCache.find("MASTER_BASS_MONO");
    const bool bassMono = numChannels >= 2 && bassMonoParam != nullptr && bassMonoParam->load() >= 0.5f;
    float bassA1 = 0.0f, bassA2 = 0.0f, bassA3 = 0.0f;
    constexpr float bassK = 1.41421356f;
    if (bassMono)
    {
        const float hz = juce::jlimit(40.0f, 400.0f, parameterCache.get("MASTER_BASS_MONO_FREQ", 120.0f));
        const float g = std::tan(juce::MathConstants<float>::pi * hz / (float) getSampleRate());
        bassA1 = 1.0f / (1.0f + g * (g + bassK));
        bassA2 = g * bassA1;
        bassA3 = g * bassA2;
    }
    else
    {
        bassMonoIc1 = bassMonoIc2 = 0.0f;
    }

    float peakL = 0.0f;
    float peakR = 0.0f;

    for (int sample = 0; sample < numSamples; ++sample)
    {
        const float gainValue = masterGain.getNextValue();
        const float panValue = juce::jlimit(-1.0f, 1.0f, masterPan.getNextValue());

        if (numChannels == 1)
        {
            const float v = buffer.getSample(0, sample) * gainValue;
            buffer.setSample(0, sample, v);
            peakL = juce::jmax(peakL, std::abs(v));
            peakR = peakL;
            continue;
        }

        const float leftGain = gainValue * (panValue > 0.0f ? 1.0f - panValue : 1.0f);
        const float rightGain = gainValue * (panValue < 0.0f ? 1.0f + panValue : 1.0f);
        // WIDE: mid/side width (0 = mono, 1 = unchanged, 2 = extra wide), applied before pan
        const float inL = buffer.getSample(0, sample);
        const float inR = buffer.getSample(1, sample);
        const float mid = 0.5f * (inL + inR);
        float side = 0.5f * (inL - inR);
        if (bassMono)
        {
            const float v3 = side - bassMonoIc2;
            const float v1 = bassA1 * bassMonoIc1 + bassA2 * v3;
            const float v2 = bassMonoIc2 + bassA2 * bassMonoIc1 + bassA3 * v3;
            bassMonoIc1 = 2.0f * v1 - bassMonoIc1;
            bassMonoIc2 = 2.0f * v2 - bassMonoIc2;
            side = side - bassK * v1 - v2;
        }
        side *= width;
        const float outL = (mid + side) * leftGain;
        const float outR = (mid - side) * rightGain;
        buffer.setSample(0, sample, outL);
        buffer.setSample(1, sample, outR);
        peakL = juce::jmax(peakL, std::abs(outL));
        peakR = juce::jmax(peakR, std::abs(outR));

        for (int channel = 2; channel < numChannels; ++channel)
            buffer.setSample(channel, sample, buffer.getSample(channel, sample) * gainValue);
    }

    outputMeterL.store(peakL);
    outputMeterR.store(peakR);
}

//==============================================================================
bool SkiftAudioProcessor::hasEditor() const
{
    return true; // (change this to false if you choose to not supply an editor)
}

juce::AudioProcessorEditor *SkiftAudioProcessor::createEditor()
{
    return new SkiftAudioProcessorEditor(*this);
}

//==============================================================================
static constexpr const char* fxSeqLocksProperty = "fxSeqLocks";
static constexpr const char* fxSeqSoloProperty  = "fxSeqSolo";

void SkiftAudioProcessor::getStateInformation(juce::MemoryBlock &destData)
{
    if (auto state = presetManager.copyStateWithMetadata(); state.isValid())
    {
        // Editor session state that is not a parameter
        state.setProperty(fxSeqLocksProperty, (int) getFxSeqLocks(), nullptr);
        state.setProperty(fxSeqSoloProperty, (int) getFxSeqSoloMask(), nullptr);
        for (int osc = 0; osc < SampleBank::numOscSlots; ++osc)
        {
            const auto path = customSamples.getPath(osc);
            if (path.isNotEmpty())
                state.setProperty("customSamplePath" + juce::String(osc), path, nullptr);
        }
        if (auto xmlState = state.createXml())
            copyXmlToBinary(*xmlState, destData);
    }
}

void SkiftAudioProcessor::setStateInformation(const void *data, int sizeInBytes)
{
    if (data == nullptr
        || sizeInBytes <= 0
        || sizeInBytes > maxHostStateBytes
        || containsDoctype(data, (size_t) sizeInBytes))
    {
        return;
    }

    if (auto xmlState = getXmlFromBinary(data, sizeInBytes))
    {
        if (xmlState->hasTagName("Parameters"))
        {
            if (xmlState->hasAttribute(fxSeqLocksProperty))
                setFxSeqLocks((uint32_t) xmlState->getIntAttribute(fxSeqLocksProperty));
            setFxSeqSoloMask(xmlState->hasAttribute(fxSeqSoloProperty)
                                 ? (uint32_t) xmlState->getIntAttribute(fxSeqSoloProperty)
                                 : 0u);
            for (int osc = 0; osc < SampleBank::numOscSlots; ++osc)
            {
                // A state without a file for this slot clears it: nothing from another session stays loaded
                const auto attr = "customSamplePath" + juce::String(osc);
                const auto path = xmlState->getStringAttribute(attr);
                if (path.isEmpty())
                    customSamples.clear(osc);
                else if (! customSamples.loadFile(osc, juce::File::isAbsolutePath(path) ? juce::File(path) : juce::File()))
                    customSamples.setMissing(osc, path);
            }
            presetManager.applyExternalState(juce::ValueTree::fromXml(*xmlState));
        }
    }
}

//==============================================================================

int SkiftAudioProcessor::arpNoteSlot(int channel, int note) noexcept
{
    return (juce::jlimit(1, 16, channel) - 1) * 128 + juce::jlimit(0, 127, note);
}

void SkiftAudioProcessor::clearArpNoteState() noexcept
{
    physicalArpNotes.fill({});
    latchedArpNotes.fill({});
    arpSustainDown.fill(false);
    arpSequenceSize = 0;
    arpNoteOrderCounter = 0;
}

void SkiftAudioProcessor::resetArpPlaybackState() noexcept
{
    arpPatternCounter = 0;
    activeArpNote = -1;
    activeArpChannel = 1;
    activeArpNoteOffSample = -1;
    ratchetRemaining = 0;
    arpBendLength = 0.0;
    arpBendActive = false;
    visualSeqStep.store(-1, std::memory_order_relaxed);
    nextFreeArpStepSample = (double) arpStreamSample;
    expectedArpPpq = 0.0;
    expectedArpPpqValid = false;
    previousArpTransportPlaying = false;
    visualArpOctave.store(-1, std::memory_order_relaxed);
    visualArpStep.store(0, std::memory_order_relaxed);
    visualArpNote.store(-1, std::memory_order_relaxed);
    visualArpHistoryWrite.store(0, std::memory_order_relaxed);
    for (auto& h : visualArpHistory)
        h.store(-1, std::memory_order_relaxed);
    // The clip path's notes are forgotten, not ended: the voices are reset with it
    for (auto& voice : clipVoices)
        voice.note = -1;
    pendingClipCount = 0;
    clipArpNote = -1;
    clipArpCounter = 0;
    clipArpNextSample = (double) arpStreamSample;   // else a restarted stream waits out the time already played
    visualSeqPosition.store(-1.0, std::memory_order_relaxed);
}

void SkiftAudioProcessor::resetArpeggiator()
{
    resetChordGenerator();
    arpStreamSample = 0;
    clearArpNoteState();
    resetArpPlaybackState();
    arpOutputBuffer.clear();
    wasArpEnabled = false;
    previousArpLatch = false;
    previousArpSync = false;
}

bool SkiftAudioProcessor::hasPhysicalArpKeysDown() const noexcept
{
    return std::any_of(physicalArpNotes.begin(), physicalArpNotes.end(), [] (const auto& note)
    {
        return note.pressCount > 0;
    });
}

bool SkiftAudioProcessor::hasEffectiveArpNotes(bool latchEnabled) const noexcept
{
    const auto& notes = latchEnabled ? latchedArpNotes : physicalArpNotes;
    return std::any_of(notes.begin(), notes.end(), [] (const auto& note)
    {
        return note.isHeld();
    });
}

void SkiftAudioProcessor::copyPhysicalNotesToLatch()
{
    latchedArpNotes.fill({});

    for (size_t index = 0; index < physicalArpNotes.size(); ++index)
        if (physicalArpNotes[index].isHeld())
            latchedArpNotes[index] = physicalArpNotes[index];
}

void SkiftAudioProcessor::rebuildArpSequence(bool latchEnabled, int octaves, int pattern, int progression)
{
    const auto& notes = latchEnabled ? latchedArpNotes : physicalArpNotes;
    arpSequenceSize = 0;
    octaves = juce::jlimit(1, 4, octaves);
    pattern = juce::jlimit(0, 6, pattern);
    progression = juce::jlimit(0, 3, progression);
    const bool sortByOrder = (pattern == 5);

    // 1. Collect base chord notes (1 octave)
    std::array<ArpStep, 64> baseNotes {};
    int baseCount = 0;
    for (int slot = 0; slot < (int) notes.size() && baseCount < (int) baseNotes.size(); ++slot)
    {
        const auto& source = notes[(size_t) slot];
        if (! source.isHeld())
            continue;
        baseNotes[(size_t) baseCount++] = { slot % 128, slot / 128 + 1, source.velocity, source.order, 0 };
    }

    if (baseCount == 0 && arpSeqAutoPlay.load(std::memory_order_relaxed))
    {
        const int root = juce::jlimit(24, 84, arpSeqAutoPlayNote.load(std::memory_order_relaxed));
        const bool seqOn = parameterCache.find("ARPSEQ_ON") != nullptr
                        && parameterCache.find("ARPSEQ_ON")->load() >= 0.5f;
        const bool arpOn = parameterCache.get("ARP_ENABLE", 0.0f) >= 0.5f;
        if (seqOn && ! arpOn)
        {
            baseNotes[0] = { root, 1, 110.0f / 127.0f, 0, 0 };
            baseCount = 1;
        }
        else
        {
            // Play a dark-minor triad automatically when ARP Play is active with no held keys
            baseNotes[0] = { root,     1, 110.0f / 127.0f, 0, 0 };
            baseNotes[1] = { root + 3, 1, 104.0f / 127.0f, 1, 0 };
            baseNotes[2] = { root + 7, 1, 108.0f / 127.0f, 2, 0 };
            baseCount = 3;
        }
    }

    if (baseCount == 0)
        return;

    if (sortByOrder)
    {
        std::sort(baseNotes.begin(), baseNotes.begin() + baseCount, [](const ArpStep& a, const ArpStep& b)
        {
            return a.order != b.order ? a.order < b.order : a.outputNote < b.outputNote;
        });
    }
    else
    {
        std::sort(baseNotes.begin(), baseNotes.begin() + baseCount, [](const ArpStep& a, const ArpStep& b)
        {
            if (a.outputNote != b.outputNote) return a.outputNote < b.outputNote;
            if (a.channel != b.channel)       return a.channel < b.channel;
            return a.order < b.order;
        });
    }

    auto appendStep = [&](const ArpStep& base, int oct)
    {
        const int note = base.outputNote + oct * 12;
        if (note <= 127 && arpSequenceSize < maxArpSequenceSize)
            arpSequence[(size_t) arpSequenceSize++] = { note, base.channel, base.velocity, base.order, oct };
    };

    // 2. Build single-octave directional order for the Round / Leap / Repeat progressions
    std::array<ArpStep, 128> dirNotes {};
    int dirCount = 0;
    auto pushDir = [&](int idx)
    {
        if (dirCount < (int) dirNotes.size())
            dirNotes[(size_t) dirCount++] = baseNotes[(size_t) idx];
    };

    if (pattern == 1) // Down
    {
        for (int i = baseCount - 1; i >= 0; --i) pushDir(i);
    }
    else if (pattern == 2) // Up/Dn 1 (exclusive turns)
    {
        for (int i = 0; i < baseCount; ++i) pushDir(i);
        for (int i = baseCount - 2; i >= 1; --i) pushDir(i);
    }
    else if (pattern == 3) // Down/Up (exclusive turns)
    {
        for (int i = baseCount - 1; i >= 0; --i) pushDir(i);
        for (int i = 1; i < baseCount - 1; ++i) pushDir(i);
    }
    else if (pattern == 6) // Up/Dn 2 (repeats top & bottom turns!)
    {
        for (int i = 0; i < baseCount; ++i) pushDir(i);
        for (int i = baseCount - 1; i >= 0; --i) pushDir(i);
    }
    else // Up, Random, As Played
    {
        for (int i = 0; i < baseCount; ++i) pushDir(i);
    }

    // 3. Apply Progression across octaves
    if (progression == 0) // Serial (classic multi-octave sweep)
    {
        std::array<ArpStep, 256> linear {};
        int linCount = 0;
        for (int oct = 0; oct < octaves; ++oct)
        {
            for (int i = 0; i < baseCount && linCount < (int) linear.size(); ++i)
            {
                const int n = baseNotes[(size_t) i].outputNote + oct * 12;
                if (n <= 127)
                    linear[(size_t) linCount++] = { n, baseNotes[(size_t) i].channel,
                                                    baseNotes[(size_t) i].velocity, baseNotes[(size_t) i].order, oct };
            }
        }
        if (linCount == 0) return;

        auto pushLin = [&](int idx)
        {
            if (arpSequenceSize < maxArpSequenceSize)
                arpSequence[(size_t) arpSequenceSize++] = linear[(size_t) idx];
        };

        if (pattern == 1) // Down
            for (int i = linCount - 1; i >= 0; --i) pushLin(i);
        else if (pattern == 2) // Up/Dn 1
        {
            for (int i = 0; i < linCount; ++i) pushLin(i);
            for (int i = linCount - 2; i >= 1; --i) pushLin(i);
        }
        else if (pattern == 3) // Down/Up
        {
            for (int i = linCount - 1; i >= 0; --i) pushLin(i);
            for (int i = 1; i < linCount - 1; ++i) pushLin(i);
        }
        else if (pattern == 6) // Up/Dn 2 (repeating turns)
        {
            for (int i = 0; i < linCount; ++i) pushLin(i);
            for (int i = linCount - 1; i >= 0; --i) pushLin(i);
        }
        else
            for (int i = 0; i < linCount; ++i) pushLin(i);
    }
    else if (progression == 1) // Round (octaves 0..O-1 then back O-2..1)
    {
        for (int oct = 0; oct < octaves; ++oct)
            for (int i = 0; i < dirCount; ++i)
                appendStep(dirNotes[(size_t) i], oct);
        for (int oct = octaves - 2; oct >= 1; --oct)
            for (int i = 0; i < dirCount; ++i)
                appendStep(dirNotes[(size_t) i], oct);
    }
    else if (progression == 2) // Leap (interleaves octave jump per note!)
    {
        auto gcdInt = [](int a, int b)
        {
            while (b != 0) { const int t = a % b; a = b; b = t; }
            return a > 0 ? a : 1;
        };
        const int period = juce::jmin(128, (dirCount / gcdInt(dirCount, octaves)) * octaves);
        for (int k = 0; k < period; ++k)
            appendStep(dirNotes[(size_t) (k % dirCount)], k % octaves);
    }
    else // 3: Repeat (repeats each note across all octaves before moving to next note!)
    {
        for (int i = 0; i < dirCount; ++i)
            for (int oct = 0; oct < octaves; ++oct)
                appendStep(dirNotes[(size_t) i], oct);
    }
}

void SkiftAudioProcessor::stopActiveArpNote(juce::MidiBuffer& output, int samplePosition)
{
    if (activeArpNote >= 0)
        output.addEvent(juce::MidiMessage::noteOff(activeArpChannel, activeArpNote), samplePosition);

    activeArpNote = -1;
    activeArpChannel = 1;
    activeArpNoteOffSample = -1;
}

void SkiftAudioProcessor::stopArpLayerNote(juce::MidiBuffer& output, int samplePosition)
{
    if (arpLayerNote >= 0)
        output.addEvent(juce::MidiMessage::noteOff(arpLayerChannel, arpLayerNote), samplePosition);

    arpLayerNote = -1;
    arpLayerChannel = 1;
    arpLayerNoteOffSample = -1;
}

// Which entry of the arp sequence a step counter lands on (the same rule emitArpStep uses)
int SkiftAudioProcessor::arpSequenceIndex(uint64_t counter, int pattern, int restartSteps)
{
    if (arpSequenceSize <= 0)
        return 0;
    const uint64_t effectiveCounter = restartSteps > 0 ? (counter % (uint64_t) restartSteps) : counter;
    return pattern == 4 ? arpRandom.nextInt(arpSequenceSize)
                        : (int) (effectiveCounter % (uint64_t) arpSequenceSize);
}

// The lowest held key: where the pattern sequencer plays from, whatever order the arp sequence is in
const SkiftAudioProcessor::ArpStep& SkiftAudioProcessor::lowestArpStep() const noexcept
{
    int best = 0;
    for (int index = 1; index < arpSequenceSize; ++index)
    {
        const auto& candidate = arpSequence[(size_t) index];
        const auto& current = arpSequence[(size_t) best];
        if (candidate.octaveIndex < current.octaveIndex
            || (candidate.octaveIndex == current.octaveIndex && candidate.outputNote < current.outputNote))
            best = index;
    }
    return arpSequence[(size_t) best];
}

// The arpeggio as a second voice beside the sequencer's note, on the same clock
void SkiftAudioProcessor::emitArpLayerStep(juce::MidiBuffer& output, int samplePosition, uint64_t counter,
                                                    int pattern, int restartSteps, double exactStepSamples, float gate)
{
    if (arpSequenceSize <= 0)
        return;

    stopArpLayerNote(output, samplePosition);
    const auto& step = arpSequence[(size_t) arpSequenceIndex(counter, pattern, restartSteps)];

    visualArpOctave.store(step.octaveIndex, std::memory_order_relaxed);
    visualArpNote.store(step.outputNote, std::memory_order_relaxed);
    const int wp = visualArpHistoryWrite.load(std::memory_order_relaxed);
    visualArpHistory[(size_t) (wp & 15)].store(step.outputNote, std::memory_order_relaxed);
    visualArpHistoryWrite.store((wp + 1) & 15, std::memory_order_relaxed);

    // The sequencer already sounds this very note: a second note-on would only retrigger it
    if (step.outputNote == activeArpNote && step.channel == activeArpChannel)
        return;

    output.addEvent(juce::MidiMessage::noteOn(step.channel, step.outputNote, juce::jlimit(0.0f, 1.0f, step.velocity)),
                    samplePosition);
    const int64_t roundedStep = juce::jmax<int64_t>(1, (int64_t) std::llround(exactStepSamples));
    arpLayerNote = step.outputNote;
    arpLayerChannel = step.channel;
    arpLayerNoteOffSample = arpStreamSample + samplePosition
                          + juce::jlimit<int64_t>(1, roundedStep, (int64_t) std::llround(exactStepSamples * gate));
}

void SkiftAudioProcessor::emitFollowStep(juce::MidiBuffer& output, int samplePosition, int pattern,
                                         int restartSteps, double layerStepSamples, float gate)
{
    if (arpSequenceSize <= 0)
        return;

    stopArpLayerNote(output, samplePosition);
    const auto& step = arpSequence[(size_t) arpSequenceIndex(followCounter++, pattern, restartSteps)];
    const int note = juce::jlimit(0, 127, step.outputNote + followTranspose);
    output.addEvent(juce::MidiMessage::noteOn(step.channel, note, juce::jlimit(0.02f, 1.0f, followVelocity)), samplePosition);

    const int64_t now = arpStreamSample + samplePosition;
    const int64_t length = juce::jmax<int64_t>(1, (int64_t) std::llround(layerStepSamples * gate));
    arpLayerNote = note;
    arpLayerChannel = step.channel;
    arpLayerNoteOffSample = juce::jmax(now + 1, juce::jmin(now + length, followUntilSample));

    visualArpOctave.store(step.octaveIndex, std::memory_order_relaxed);
    visualArpNote.store(note, std::memory_order_relaxed);
    const int wp = visualArpHistoryWrite.load(std::memory_order_relaxed);
    visualArpHistory[(size_t) (wp & 15)].store(note, std::memory_order_relaxed);
    visualArpHistoryWrite.store((wp + 1) & 15, std::memory_order_relaxed);
}

// The polyphonic clip path. A step queues the clip's notes that start inside it, each at its place in the step
// (a swung step stretches or squeezes them with it); serviceClipNotes starts them when their sample comes and
// ends the ones that have rung out. Every note is timed when it starts: steps of a new tempo do not move it.
void SkiftAudioProcessor::queueClipStep(int samplePosition, double position, double stepSamples)
{
    // The notes from `position` to one step later (the loop may start between steps)
    const auto& notes = playingClip->clip.notes;
    const auto first = std::lower_bound(notes.begin(), notes.end(), position - 1.0e-9,
                                        [](const SeqClip::Note& note, double at) { return note.start < at; });
    const int64_t stepStart = arpStreamSample + samplePosition;
    // Up to the loop's end: notes past it stay in the clip without playing
    const double until = juce::jmin(position + 1.0, playingClip->clip.lengthSteps);
    for (auto it = first; it != notes.end() && it->start < until - 1.0e-9; ++it)
    {
        if (pendingClipCount >= (int) pendingClipNotes.size())
            break;   // more notes in one step than the queue holds: the rest of the step is left out
        const double offset = juce::jmax(0.0, it->start - position) * stepSamples;
        pendingClipNotes[(size_t) pendingClipCount++] = { stepStart + (int64_t) std::llround(offset),
                                                          (int) std::distance(notes.begin(), it), stepSamples };
    }
}

void SkiftAudioProcessor::serviceClipNotes(juce::MidiBuffer& output, int samplePosition)
{
    const int64_t now = arpStreamSample + samplePosition;
    for (auto& voice : clipVoices)
        if (voice.note >= 0 && voice.offSample <= now)
        {
            if (clipVoicesAudible)
                output.addEvent(juce::MidiMessage::noteOff(voice.channel, voice.note), samplePosition);
            voice.note = -1;
        }
    if (pendingClipCount == 0 || playingClip == nullptr)
        return;
    int kept = 0;
    for (int i = 0; i < pendingClipCount; ++i)
    {
        const auto pending = pendingClipNotes[(size_t) i];
        if (pending.sample <= now && juce::isPositiveAndBelow(pending.noteIndex, (int) playingClip->clip.notes.size()))
            startClipNote(output, samplePosition, playingClip->clip.notes[(size_t) pending.noteIndex], pending.stepSamples);
        else if (pending.sample > now)
            pendingClipNotes[(size_t) kept++] = pending;
    }
    pendingClipCount = kept;
}

void SkiftAudioProcessor::startClipNote(juce::MidiBuffer& output, int samplePosition, const SeqClip::Note& clipNote,
                                        double stepSamples)
{
    if (arpSequenceSize <= 0 || playingClip == nullptr)
        return;
    const auto& clip = playingClip->clip;
    const auto& root = lowestArpStep();
    const bool keysHeld = hasEffectiveArpNotes(parameterCache.get("ARP_LATCH", 0.0f) >= 0.5f);

    // A pattern plays from the lowest held key; a piece is written in its own key, which a held key moves to
    // its own (at most a tritone, so it stays in the register it was written for); PLAY plays it as written
    int base = root.outputNote;
    float velocity = juce::jlimit(0.02f, 1.0f, root.velocity * clipNote.velocity / 0.8f);
    if (clip.piece)
    {
        int transpose = 0;
        if (keysHeld)
        {
            transpose = ((root.outputNote - clip.rootNote) % 12 + 12) % 12;
            if (transpose > 6)
                transpose -= 12;
        }
        base = clip.rootNote + transpose;
        velocity = juce::jlimit(0.02f, 1.0f, clipNote.velocity);
    }
    else
    {
        velocity = clipNote.accent ? juce::jmin(1.0f, velocity + clipAccent * 0.6f)
                                   : juce::jmax(0.02f, velocity * (1.0f - clipAccent * 0.35f));
    }
    const int note = base + clipNote.pitch;
    if (! juce::isPositiveAndBelow(note, 128))
        return;

    // A piece rings for its written length plus the pedal; a pattern note is shortened by GATE like a step,
    // and a slide holds it half a step into the next
    const double lengthSamples = clip.piece
        ? (clipNote.length + clipNote.ring) * stepSamples
        : (clipNote.slide ? (std::ceil(clipNote.length) + 0.5) * stepSamples
                          : (clipNote.length >= 1.0 ? clipNote.length - 1.0 + (double) clipGate
                                                    : clipNote.length * (double) clipGate) * stepSamples
                            + clipNote.ring * stepSamples);
    const int64_t now = arpStreamSample + samplePosition;
    const int64_t offSample = now + juce::jmax<int64_t>(1, (int64_t) std::llround(lengthSamples));

    // A note that slides holds into the next: the same pitch after it is tied (it rings on), another pitch
    // starts while it still sounds (legato). Otherwise the same pitch ends before it starts again, and in a
    // mono clip (one line) a new note ends the ones before it.
    bool legato = false;
    for (auto& voice : clipVoices)
    {
        if (voice.note < 0 || voice.offSample <= now)
            continue;
        if (voice.slide && voice.note == note && voice.channel == root.channel)
        {
            voice.offSample = offSample;
            voice.slide = clipNote.slide;
            return;
        }
        legato = legato || voice.slide;
    }
    const auto end = [&](ClipVoice& voice)
    {
        if (clipVoicesAudible)
            output.addEvent(juce::MidiMessage::noteOff(voice.channel, voice.note), samplePosition);
        voice.note = -1;
    };
    for (auto& voice : clipVoices)
        if (voice.note == note && voice.channel == root.channel)
            end(voice);
    if (clip.mono && ! legato)
        for (auto& voice : clipVoices)
            if (voice.note >= 0)
                end(voice);

    // The ARP's own voice must never start the same note twice in a row
    if (arpLayerNote == note && arpLayerChannel == root.channel)
        stopArpLayerNote(output, samplePosition);

    ClipVoice* free = nullptr;
    for (auto& voice : clipVoices)
        if (voice.note < 0)
        {
            free = &voice;
            break;
        }
    if (free == nullptr)
    {
        free = &*std::min_element(clipVoices.begin(), clipVoices.end(),
                                  [](const ClipVoice& a, const ClipVoice& b) { return a.offSample < b.offSample; });
        end(*free);
    }
    if (clipVoicesAudible)
        output.addEvent(juce::MidiMessage::noteOn(root.channel, note, velocity), samplePosition);
    *free = { note, root.channel, offSample, velocity, clipNoteOrder++, clipNote.slide };
    // In a mono clip the line slides on: the notes before it end now that this one has started
    if (clip.mono && legato)
        for (auto& voice : clipVoices)
            if (voice.note >= 0 && &voice != free)
                end(voice);
    visualArpNote.store(note, std::memory_order_relaxed);
}

void SkiftAudioProcessor::stopClipVoices(juce::MidiBuffer& output, int samplePosition)
{
    for (auto& voice : clipVoices)
        if (voice.note >= 0)
        {
            if (clipVoicesAudible)
                output.addEvent(juce::MidiMessage::noteOff(voice.channel, voice.note), samplePosition);
            voice.note = -1;
        }
    if (clipArpNote >= 0)
        output.addEvent(juce::MidiMessage::noteOff(clipArpChannel, clipArpNote), samplePosition);
    clipArpNote = -1;
    pendingClipCount = 0;
}

// One ARP step over a polyphonic clip (Follow SEQ): the notes the clip sounds now, low to high (or in the order
// they were struck with "Played"), spread over the ARP's octaves and read in its pattern. Nothing sounding rests.
void SkiftAudioProcessor::stepClipArp(juce::MidiBuffer& output, int samplePosition, int pattern, int octaves,
                                      int restartSteps, double stepSamples, float gate, float swing)
{
    const int64_t now = arpStreamSample + samplePosition;
    if (clipArpNote >= 0 && clipArpNoteOff <= now)
    {
        output.addEvent(juce::MidiMessage::noteOff(clipArpChannel, clipArpNote), samplePosition);
        clipArpNote = -1;
    }
    if (clipArpNextSample > (double) now + 0.5)
        return;

    const bool even = (clipArpCounter & 1u) == 0u;
    const double length = juce::jmax(1.0, stepSamples * (even ? 1.0 + (double) swing * 0.36 : 1.0 - (double) swing * 0.36));
    clipArpNextSample = juce::jmax(clipArpNextSample + length, (double) now + 1.0);

    std::array<const ClipVoice*, std::tuple_size<decltype(clipVoices)>::value> sounding {};
    int count = 0;
    for (const auto& voice : clipVoices)
        if (voice.note >= 0)
            sounding[(size_t) count++] = &voice;
    const uint64_t counter = restartSteps > 0 ? clipArpCounter % (uint64_t) restartSteps : clipArpCounter;
    ++clipArpCounter;
    if (count == 0)
        return;

    std::sort(sounding.begin(), sounding.begin() + count, [pattern](const ClipVoice* a, const ClipVoice* b)
    {
        return pattern == 5 ? a->order < b->order : a->note < b->note;
    });
    const int size = count * juce::jmax(1, octaves);
    const auto pingPong = [size](uint64_t c)   // 0 1 2 1 0 1 ...
    {
        if (size < 2)
            return 0;
        const auto period = (uint64_t) (2 * size - 2);
        const int k = (int) (c % period);
        return k < size ? k : (int) period - k;
    };
    int index = (int) (counter % (uint64_t) size);
    switch (pattern)
    {
        case 1: index = size - 1 - index; break;                       // Down
        case 2: index = pingPong(counter); break;                      // Up/Dn 1
        case 3: index = size - 1 - pingPong(counter); break;           // Down/Up
        case 4: index = clipArpRandom.nextInt(size); break;            // Random
        case 6:                                                        // Up/Dn 2: the ends repeat
        {
            const int k = (int) (counter % (uint64_t) (2 * size));
            index = k < size ? k : 2 * size - 1 - k;
            break;
        }
        default: break;                                                // Up, Played
    }
    const auto* voice = sounding[(size_t) (index % count)];
    const int note = voice->note + 12 * (index / count);
    if (! juce::isPositiveAndBelow(note, 128))
        return;
    if (clipArpNote >= 0)
        output.addEvent(juce::MidiMessage::noteOff(clipArpChannel, clipArpNote), samplePosition);
    output.addEvent(juce::MidiMessage::noteOn(voice->channel, note, voice->velocity), samplePosition);
    clipArpNote = note;
    clipArpChannel = voice->channel;
    clipArpNoteOff = now + juce::jmax<int64_t>(1, (int64_t) std::llround(length * (double) gate));
}

void SkiftAudioProcessor::emitArpStep(juce::MidiBuffer& output,
                                               int samplePosition,
                                               int pattern,
                                               int restartSteps,
                                               double exactStepSamples,
                                               float gate)
{
    if (arpSequenceSize <= 0)
        return;

    const uint64_t effectiveCounter = (restartSteps > 0)
        ? (arpPatternCounter % (uint64_t) restartSteps)
        : arpPatternCounter;

    const int sequenceIndex = (pattern == 4)
        ? arpRandom.nextInt(arpSequenceSize)
        : (int) (effectiveCounter % (uint64_t) arpSequenceSize);

    stopActiveArpNote(output, samplePosition);
    const auto& step = arpSequence[(size_t) sequenceIndex];
    output.addEvent(juce::MidiMessage::noteOn(step.channel,
                                              step.outputNote,
                                              juce::jlimit(0.0f, 1.0f, step.velocity)),
                    samplePosition);

    const int64_t roundedStep = juce::jmax<int64_t>(1, (int64_t) std::llround(exactStepSamples));
    const int64_t gateSamples = juce::jlimit<int64_t>(1,
                                                      roundedStep,
                                                      (int64_t) std::llround(exactStepSamples * gate));
    activeArpNote = step.outputNote;
    activeArpChannel = step.channel;
    activeArpNoteOffSample = arpStreamSample + samplePosition + gateSamples;

    visualArpOctave.store(step.octaveIndex, std::memory_order_relaxed);
    visualArpStep.store((int) (effectiveCounter % 32u), std::memory_order_relaxed);
    visualArpNote.store(step.outputNote, std::memory_order_relaxed);
    const int wp = visualArpHistoryWrite.load(std::memory_order_relaxed);
    visualArpHistory[(size_t) (wp & 15)].store(step.outputNote, std::memory_order_relaxed);
    visualArpHistoryWrite.store((wp + 1) & 15, std::memory_order_relaxed);

    ++arpPatternCounter;
}

void SkiftAudioProcessor::setSeqClip(SeqClip::Clip clip)
{
    clip.sortNotes();
    auto playable = std::make_unique<PlayableClip>();
    playable->noteAtStep.assign((size_t) clip.stepCount(), -1);
    for (size_t i = 0; i < clip.notes.size(); ++i)
    {
        const double start = clip.notes[i].start;
        const int step = (int) start;
        if ((double) step != start || ! juce::isPositiveAndBelow(step, (int) playable->noteAtStep.size()))
            continue;
        auto& slot = playable->noteAtStep[(size_t) step];
        slot = slot == -1 ? (int) i : -2;   // two notes on one step: not a single line here
    }
    for (auto& slot : playable->noteAtStep)
        slot = juce::jmax(-1, slot);
    // The step model plays one line of notes on whole steps; anything else goes to the clip path. Notes past
    // the loop's end are kept in the clip but never play, so they do not count.
    int notesOnSteps = 0;
    for (const int slot : playable->noteAtStep)
        notesOnSteps += slot >= 0 ? 1 : 0;
    const auto inLoop = [&clip](const SeqClip::Note& n) { return n.start < clip.lengthSteps; };
    const int notesInLoop = (int) std::count_if(clip.notes.begin(), clip.notes.end(), inLoop);
    playable->polyphonic = ! clip.mono || clip.piece || notesOnSteps != notesInLoop
        || std::any_of(clip.notes.begin(), clip.notes.end(), [&inLoop](const SeqClip::Note& n) { return inLoop(n) && n.ring > 0.0; });
    playable->clip = std::move(clip);

    const juce::ScopedLock lock(seqClipLock);
    playable->revision = ++seqClipRevisionCounter;
    seqClipForAudio.store(playable.get(), std::memory_order_seq_cst);
    seqClipOwners.push_back(std::move(playable));
    // Everything but the newest clip and the one the audio thread has claimed is free. The audio thread claims
    // a clip and then checks it is still the newest (processArpeggiator); read after the store above, the
    // claim is either seen here or the audio thread sees the newer clip and claims that one instead.
    const auto* inUse = seqClipInUse.load(std::memory_order_seq_cst);
    seqClipOwners.erase(std::remove_if(seqClipOwners.begin(), seqClipOwners.end() - 1,
                                       [inUse](const std::unique_ptr<PlayableClip>& owned) { return owned.get() != inUse; }),
                        seqClipOwners.end() - 1);
}

void SkiftAudioProcessor::editSeqClip(SeqClip::Clip clip)
{
    setSeqClip(std::move(clip));
    presetManager.notifyExtraStateEdited();
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
}

SeqClip::Clip SkiftAudioProcessor::getSeqClip() const
{
    const juce::ScopedLock lock(seqClipLock);
    return seqClipOwners.empty() ? SeqClip::Clip {} : seqClipOwners.back()->clip;
}

uint64_t SkiftAudioProcessor::getSeqClipRevision() const
{
    const juce::ScopedLock lock(seqClipLock);
    return seqClipOwners.empty() ? 0 : seqClipOwners.back()->revision;
}

void SkiftAudioProcessor::syncSeqClipFromStepParameters()
{
    setSeqClip(SeqClip::fromStepParameters([this](const juce::String& id, float fallback)
    {
        const auto* value = apvts.getRawParameterValue(id);
        return value != nullptr ? value->load() : fallback;
    }));
}

void SkiftAudioProcessor::cacheSequencerParameters()
{
    for (int step = 0; step < seqSteps; ++step)
    {
        const auto n = juce::String(step);
        for (int lane = 0; lane < GlitchStepEngine::numAllLanes; ++lane)
            glitchStepParams[(size_t) lane][(size_t) step]
                = apvts.getRawParameterValue(juce::String(GlitchStepEngine::getLaneInfo(lane).paramPrefix) + n);
        fxAccentParams[(size_t) step]  = apvts.getRawParameterValue("GLITCH_ACCENT_STEP_" + n);
        fxTimeParams[(size_t) step]    = apvts.getRawParameterValue("GLITCH_TIME_STEP_" + n);
        fxHoldParams[(size_t) step]    = apvts.getRawParameterValue("GLITCH_HOLD_STEP_" + n);
        fxBendParams[(size_t) step]    = apvts.getRawParameterValue("GLITCH_BEND_STEP_" + n);
        tranceGateStepParams[(size_t) step] = apvts.getRawParameterValue("GLITCH_TGATE_STEP_" + n);
        tranceGateStepRParams[(size_t) step] = apvts.getRawParameterValue("GLITCH_TGATE_STEP_R_" + n);
    }

    for (int row = 0; row < GlitchStepEngine::numUserRows; ++row)
        glitchUserTypeParams[(size_t) row] = apvts.getRawParameterValue(GlitchStepEngine::getUserRowTypeId(row));

    for (int key = 0; key < MacroAutomation::numKeyframes; ++key)
    {
        auto& params = keyframeParams[(size_t) key];
        params.on       = apvts.getRawParameterValue(MacroAutomation::paramId(key, "ON"));
        params.position = apvts.getRawParameterValue(MacroAutomation::paramId(key, "POS"));
        params.macro    = apvts.getRawParameterValue(MacroAutomation::paramId(key, "MACRO"));
        params.value    = apvts.getRawParameterValue(MacroAutomation::paramId(key, "VALUE"));
        params.mode     = apvts.getRawParameterValue(MacroAutomation::paramId(key, "MODE"));
    }
}

MacroAutomation::Keyframes SkiftAudioProcessor::readKeyframes() const noexcept
{
    MacroAutomation::Keyframes keys;
    for (size_t key = 0; key < keys.size(); ++key)
    {
        const auto& params = keyframeParams[key];
        if (params.on == nullptr || params.position == nullptr || params.macro == nullptr
            || params.value == nullptr || params.mode == nullptr)
            continue;
        keys[key].on = params.on->load() >= 0.5f;
        keys[key].position = params.position->load();
        keys[key].macro = (int) params.macro->load();
        keys[key].value = params.value->load();
        keys[key].mode = (int) params.mode->load();
    }
    return keys;
}

void SkiftAudioProcessor::updateMacroAutomation(int numSamples, double hostPpq, bool hostPlaying)
{
    const auto raw = [this](const char* id, float fallback) { return parameterCache.get(id, fallback); };

    // The keyframes play whenever there are any (KEY_ENABLE is no longer a switch of its own: older states
    // that had it off with keyframes in place now play them)
    const auto keys = readKeyframes();
    if (std::none_of(keys.begin(), keys.end(), [](const MacroAutomation::Keyframe& key) { return key.on; }))
    {
        macroAutomation.fill(-1.0f);
        for (auto& value : visualMacroAutomation)
            value.store(-1.0f, std::memory_order_relaxed);
        return;
    }

    // One automation cycle spans the SEQ loop: its steps on the arp clock
    const int steps = playingClip != nullptr ? playingClip->clip.loopSteps() : 16;
    // The clock that runs the pattern: the sequencer's own settings while it is on
    const bool seqOn = raw("ARPSEQ_ON", 0.0f) >= 0.5f;
    const auto clockSetting = [&raw, seqOn](const char* seqId, const char* arpId, float fallback)
    { return raw(seqOn ? seqId : arpId, fallback); };
    const bool sync = clockSetting("ARPSEQ_SYNC", "ARP_SYNC", 1.0f) >= 0.5f;
    const double multiply = juce::jlimit(0.5, 2.0, (double) clockSetting("ARPSEQ_MULTIPLY", "ARP_MULTIPLY", 1.0f));
    const int arpDivisionChoice = (int) raw("ARP_DIVISION", 5.0f);
    const double divisionPpq = seqOn ? getSeqDivisionQuarters((int) raw("ARPSEQ_DIVISION", 0.0f), arpDivisionChoice)
                                     : arpDivisionPpq((float) arpDivisionChoice);
    const double stepPpq = divisionPpq / multiply;
    const double sampleRate = juce::jmax(1.0, getSampleRate());
    const double stepSeconds = sync ? stepPpq * 60.0 / juce::jmax(1.0, lastKnownArpBpm)
                                    : 1.0 / (juce::jlimit(1.0, 24.0, (double) clockSetting("ARPSEQ_RATE", "ARP_RATE", 8.0f)) * multiply);
    const double cycleSeconds = juce::jmax(0.02, stepSeconds * (double) steps);

    if (sync && hostPlaying && std::isfinite(hostPpq))
    {
        const double cycles = hostPpq / (stepPpq * (double) steps);
        automationPhase = cycles - std::floor(cycles);
    }
    else
    {
        if (seqCycleRestarted)
            automationPhase = 0.0;   // lock to the pattern whenever it wraps to step 1
        automationPhase += (double) numSamples / (cycleSeconds * sampleRate);
        automationPhase -= std::floor(automationPhase);
    }
    seqCycleRestarted = false;

    for (int macro = 0; macro < MacroAutomation::numMacros; ++macro)
    {
        macroAutomation[(size_t) macro] = MacroAutomation::evaluate(keys, macro, (float) automationPhase);
        visualMacroAutomation[(size_t) macro].store(macroAutomation[(size_t) macro], std::memory_order_relaxed);
    }
    visualAutomationPhase.store((float) automationPhase, std::memory_order_relaxed);
}

void SkiftAudioProcessor::emitSeqStep(juce::MidiBuffer& output,
                                               int samplePosition,
                                               double exactStepSamples,
                                               float gate,
                                               const SeqContext& context,
                                               bool followArp)
{
    if (arpSequenceSize <= 0)
        return;

    // The counter runs through the loop: from the clip's loop start (which may lie between steps) to its end,
    // over and over; a step covers the clip from `position` to one step later
    const int passSteps = juce::jmax(1, context.loopSteps);
    const uint64_t stepInPass = arpPatternCounter % (uint64_t) passSteps;
    const double position = context.loopFrom + (double) stepInPass;
    const int stepIndex = juce::jlimit(0, juce::jmax(0, context.steps - 1), (int) std::floor(position + 1.0e-9));
    ++arpPatternCounter;
    visualSeqStep.store(stepIndex, std::memory_order_relaxed);
    visualSeqStepStart.store(position, std::memory_order_relaxed);
    visualArpStep.store(stepIndex, std::memory_order_relaxed);
    seqStepStartSample = arpStreamSample + samplePosition;
    seqStepLengthSamples = exactStepSamples;
    if (stepInPass == 0)
        seqCycleRestarted = true;

    // Chords, notes between steps or a piece: the clip path plays this step's notes
    if (playingClip != nullptr && playingClip->polyphonic)
    {
        seqSlidePending = false;
        clipGate = gate;
        clipAccent = context.accent;
        queueClipStep(samplePosition, position, exactStepSamples);
        return;
    }

    const auto load = [](const std::atomic<float>* value, float fallback)
    {
        return value != nullptr ? value->load(std::memory_order_relaxed) : fallback;
    };

    // The clip's note that starts on this step; none is a rest
    const int noteIndex = playingClip != nullptr ? playingClip->noteStartingAt(stepIndex) : -1;
    if (noteIndex < 0)
    {
        seqSlidePending = false;
        return; // a rest: whatever is sounding keeps its own length
    }
    const auto& clipNote = playingClip->clip.notes[(size_t) noteIndex];
    float lengthSteps = (float) clipNote.length;

    // The pattern plays from the lowest held key
    const auto& root = lowestArpStep();
    const int note = juce::jlimit(0, 127, root.outputNote + clipNote.pitch);

    // Step velocity scales how hard the key was played (0.8 = as played)
    float velocity = juce::jlimit(0.02f, 1.0f, root.velocity * clipNote.velocity / 0.8f);
    int ratchet = 1;
    if (context.linkFxLanes && ! followArp)
    {
        // Lanes shared with the FX-Sequencer: TIME -> ratchet, HOLD -> tie, BEND -> pitch dive. The lanes have
        // seqSteps steps and a clip may be longer, so a long clip goes round the lanes again.
        const auto lane = (size_t) (stepIndex % seqSteps);
        ratchet = GlitchStepEngine::getRatchetCount(load(fxTimeParams[lane], 0.0f), context.timeSet);
        if (load(fxHoldParams[lane], 0.0f) > 0.5f)
            lengthSteps += 1.0f;

        const float bend = load(fxBendParams[lane], 0.0f);
        if (std::abs(bend) > 0.01f)
        {
            arpBendAmount = bend * context.bendRange;
            arpBendPosition = 0.0;
            arpBendLength = exactStepSamples;
        }
    }

    // Acid-style step flags. ACCENT: the step hits harder, the others step back (FLT VEL turns that
    // into filter movement). SLIDE: the note is held into the next step, which then starts legato
    // (the same pitch is simply tied), so a mono / legato voice glides instead of retriggering.
    const bool accented = clipNote.accent;
    velocity = accented ? juce::jmin(1.0f, velocity + context.accent * 0.6f)
                        : juce::jmax(0.02f, velocity * (1.0f - context.accent * 0.35f));
    const bool slideOut = clipNote.slide;
    const bool slideIn = seqSlidePending && (followArp ? followActive : activeArpNote >= 0);
    seqSlidePending = slideOut;

    // A one-step note is shortened by GATE like the arpeggiator's; longer notes add whole steps in front of that
    double durationSamples = lengthSteps >= 1.0f
        ? ((double) lengthSteps - 1.0 + (double) gate) * exactStepSamples
        : (double) lengthSteps * (double) gate * exactStepSamples;
    if (slideOut)
    {
        ratchet = 1;
        durationSamples = (std::ceil((double) lengthSteps) + 0.5) * exactStepSamples;
    }

    if (followArp)
    {
        // Follow SEQ: the step does not sound itself. Its note becomes the arpeggio's root, and the
        // arpeggio starts over on it (a slide carries the running arpeggio on, legato, to the new pitch)
        stopActiveArpNote(output, samplePosition);
        ratchetRemaining = 0;
        const auto stepStart = arpStreamSample + samplePosition;
        followTranspose = note - root.outputNote;
        followVelocity = velocity;
        // The arpeggio fills the step's whole length (HOLD and longer notes included); GATE shortens each of its notes
        const double followSamples = slideOut ? durationSamples : (double) lengthSteps * exactStepSamples;
        followUntilSample = stepStart + juce::jmax<int64_t>(1, (int64_t) std::llround(followSamples));
        if (! slideIn)
        {
            stopArpLayerNote(output, samplePosition);
            followCounter = 0;
            followNextSample = (double) stepStart;
        }
        followActive = true;
        visualArpNote.store(note, std::memory_order_relaxed);
        return;
    }

    if (slideIn && activeArpNote == note)
    {
        activeArpNoteOffSample = arpStreamSample + samplePosition + juce::jmax<int64_t>(1, (int64_t) std::llround(durationSamples));
        ratchetRemaining = 0;
        return;
    }

    // If the arp's own voice still holds this note, end it first: a note must never be started twice in a row
    if (arpLayerNote == note && arpLayerChannel == root.channel)
        stopArpLayerNote(output, samplePosition);

    if (slideIn)
    {
        // New note first, then the old one's release: the voice sees an overlap
        const int previousNote = activeArpNote, previousChannel = activeArpChannel;
        output.addEvent(juce::MidiMessage::noteOn(root.channel, note, velocity), samplePosition);
        output.addEvent(juce::MidiMessage::noteOff(previousChannel, previousNote), samplePosition);
    }
    else
    {
        stopActiveArpNote(output, samplePosition);
        output.addEvent(juce::MidiMessage::noteOn(root.channel, note, velocity), samplePosition);
    }

    ratchetRemaining = 0;
    if (ratchet > 1)
    {
        ratchetIntervalSamples = exactStepSamples / (double) ratchet;
        durationSamples = ratchetIntervalSamples * (double) gate;
        ratchetRemaining = ratchet - 1;
        nextRatchetSample = (double) (arpStreamSample + samplePosition) + ratchetIntervalSamples;
        ratchetGateSamples = juce::jmax<int64_t>(1, (int64_t) std::llround(durationSamples));
        ratchetNote = note;
        ratchetChannel = root.channel;
        ratchetVelocity = velocity * 0.85f;
    }

    activeArpNote = note;
    activeArpChannel = root.channel;
    activeArpNoteOffSample = arpStreamSample + samplePosition + juce::jmax<int64_t>(1, (int64_t) std::llround(durationSamples));

    visualArpNote.store(note, std::memory_order_relaxed);
    const int wp = visualArpHistoryWrite.load(std::memory_order_relaxed);
    visualArpHistory[(size_t) (wp & 15)].store(note, std::memory_order_relaxed);
    visualArpHistoryWrite.store((wp + 1) & 15, std::memory_order_relaxed);
}

bool SkiftAudioProcessor::updateArpNoteState(const juce::MidiMessage& message,
                                                       bool latchEnabled,
                                                       bool& startedNewLatchedChord)
{
    if (message.isAllNotesOff() || message.isAllSoundOff())
    {
        const int channelIndex = juce::jlimit(0, 15, message.getChannel() - 1);
        const int firstSlot = channelIndex * 128;

        for (int note = 0; note < 128; ++note)
        {
            physicalArpNotes[(size_t) (firstSlot + note)] = {};
            latchedArpNotes[(size_t) (firstSlot + note)] = {};
        }

        arpSustainDown[(size_t) channelIndex] = false;
        startedNewLatchedChord = false;
        return true;
    }

    if (message.isNoteOn())
    {
        const bool startsNewChord = latchEnabled && !hasPhysicalArpKeysDown();

        if (startsNewChord)
        {
            latchedArpNotes.fill({});
            startedNewLatchedChord = true;
        }

        const int slot = arpNoteSlot(message.getChannel(), message.getNoteNumber());
        auto& physical = physicalArpNotes[(size_t) slot];
        physical.pressCount = (uint16_t) juce::jmin<int>((int) physical.pressCount + 1, 65535);
        physical.sustained = false;
        physical.velocity = message.getFloatVelocity();
        physical.order = ++arpNoteOrderCounter;

        if (latchEnabled)
            latchedArpNotes[(size_t) slot] = physical;

        return true;
    }

    if (message.isNoteOff())
    {
        auto& physical = physicalArpNotes[(size_t) arpNoteSlot(message.getChannel(), message.getNoteNumber())];

        if (physical.pressCount > 0)
            --physical.pressCount;

        if (physical.pressCount == 0)
        {
            const int channelIndex = juce::jlimit(0, 15, message.getChannel() - 1);

            if (arpSustainDown[(size_t) channelIndex])
                physical.sustained = true;
            else
                physical = {};
        }

        return true;
    }

    if (message.isController() && message.getControllerNumber() == 64)
    {
        const int channelIndex = juce::jlimit(0, 15, message.getChannel() - 1);
        const bool isDown = message.getControllerValue() >= 64;
        arpSustainDown[(size_t) channelIndex] = isDown;

        if (!isDown)
        {
            const int firstSlot = channelIndex * 128;

            for (int note = 0; note < 128; ++note)
            {
                auto& state = physicalArpNotes[(size_t) (firstSlot + note)];

                if (state.pressCount == 0 && state.sustained)
                    state = {};
            }
        }

        return true;
    }

    return false;
}

juce::StringArray SkiftAudioProcessor::getChordTypeNames()
{
    return {
        "Major", "Minor", "Power 5th", "Octaves",
        "Sus2", "Sus4", "Maj7", "Min7",
        "Dom7", "Min9", "Maj9", "Add9",
        "Min11", "Dim7", "Aug", "Techno Min",
        "Quartal", "Dark Phryg"
    };
}

void SkiftAudioProcessor::resetChordGenerator() noexcept
{
    for (auto& e : activeChordEntries)
        e = {};
    chordNoteRefCounts.fill(0);
}

void SkiftAudioProcessor::processChordGenerator(juce::MidiBuffer& midiMessages)
{
    const bool chordOn = parameterCache.get("CHORD_ENABLE", 0.0f) >= 0.5f;
    const int chordType = juce::jlimit(0, 17, (int) parameterCache.get("CHORD_TYPE", 0.0f));

    // Check if any expanded chord notes are currently active (must still release cleanly if turned off mid-note)
    bool hasActive = false;
    for (const auto& e : activeChordEntries)
        if (e.count > 0) { hasActive = true; break; }

    if (! chordOn && ! hasActive)
        return;

    struct ChordIntervals { std::array<int, 5> semi; int len; };
    static constexpr std::array<ChordIntervals, 18> kChords {{
        { { 0,  4,  7,  0,  0 }, 3 }, // Major
        { { 0,  3,  7,  0,  0 }, 3 }, // Minor
        { { 0,  7, 12,  0,  0 }, 3 }, // Power 5th
        { { 0, 12, 24,  0,  0 }, 3 }, // Octaves
        { { 0,  2,  7,  0,  0 }, 3 }, // Sus2
        { { 0,  5,  7,  0,  0 }, 3 }, // Sus4
        { { 0,  4,  7, 11,  0 }, 4 }, // Maj7
        { { 0,  3,  7, 10,  0 }, 4 }, // Min7
        { { 0,  4,  7, 10,  0 }, 4 }, // Dom7
        { { 0,  3,  7, 10, 14 }, 5 }, // Min9
        { { 0,  4,  7, 11, 14 }, 5 }, // Maj9
        { { 0,  4,  7, 14,  0 }, 4 }, // Add9
        { { 0,  3,  7, 10, 17 }, 5 }, // Min11
        { { 0,  3,  6,  9,  0 }, 4 }, // Dim7
        { { 0,  4,  8,  0,  0 }, 3 }, // Aug
        { { 0,  3,  7, 10, 12 }, 5 }, // Techno Min
        { { 0,  5, 10, 15,  0 }, 4 }, // Quartal
        { { 0,  1,  7, 10,  0 }, 4 }  // Dark Phryg
    }};

    const auto slotOf = [](int ch, int note) noexcept -> size_t
    {
        return (size_t) (juce::jlimit(0, 15, ch - 1) * 128 + juce::jlimit(0, 127, note));
    };

    const auto releaseEntry = [&](ActiveChordEntry& entry, int samplePos)
    {
        for (int i = 0; i < entry.count; ++i)
        {
            const int n = entry.notes[(size_t) i];
            if (n < 0 || n > 127)
                continue;
            const size_t sl = slotOf(entry.channel, n);
            if (chordNoteRefCounts[sl] > 0)
            {
                if (--chordNoteRefCounts[sl] == 0)
                    chordOutputBuffer.addEvent(juce::MidiMessage::noteOff(entry.channel, n), samplePos);
            }
            else
            {
                chordOutputBuffer.addEvent(juce::MidiMessage::noteOff(entry.channel, n), samplePos);
            }
        }
        entry = {};
    };

    chordOutputBuffer.clear();

    for (const auto metadata : midiMessages)
    {
        const auto msg = metadata.getMessage();
        const int pos = metadata.samplePosition;

        if (msg.isAllNotesOff() || msg.isAllSoundOff())
        {
            resetChordGenerator();
            chordOutputBuffer.addEvent(msg, pos);
            continue;
        }

        if (msg.isNoteOn())
        {
            const int ch = msg.getChannel();
            const int root = msg.getNoteNumber();
            const float vel = msg.getFloatVelocity();

            // Release any prior active chord bound to the exact same (ch, root)
            for (auto& e : activeChordEntries)
                if (e.count > 0 && e.channel == ch && e.rootNote == root)
                    releaseEntry(e, pos);

            if (! chordOn)
            {
                chordOutputBuffer.addEvent(msg, pos);
                continue;
            }

            // Find a free slot (fallback: steal slot 0 cleanly)
            ActiveChordEntry* target = nullptr;
            for (auto& e : activeChordEntries)
                if (e.count == 0) { target = &e; break; }
            if (target == nullptr)
            {
                releaseEntry(activeChordEntries[0], pos);
                target = &activeChordEntries[0];
            }

            const auto& def = kChords[(size_t) chordType];
            target->channel = ch;
            target->rootNote = root;
            target->count = 0;
            for (int i = 0; i < def.len; ++i)
            {
                const int n = root + def.semi[(size_t) i];
                if (n < 0 || n > 127)
                    continue;
                target->notes[(size_t) target->count++] = n;
                const size_t sl = slotOf(ch, n);
                if (chordNoteRefCounts[sl] < 255)
                    ++chordNoteRefCounts[sl];
                chordOutputBuffer.addEvent(juce::MidiMessage::noteOn(ch, n, vel), pos);
            }
            continue;
        }

        if (msg.isNoteOff())
        {
            const int ch = msg.getChannel();
            const int root = msg.getNoteNumber();
            bool matched = false;
            for (auto& e : activeChordEntries)
            {
                if (e.count > 0 && e.channel == ch && e.rootNote == root)
                {
                    releaseEntry(e, pos);
                    matched = true;
                    break;
                }
            }
            if (! matched)
                chordOutputBuffer.addEvent(msg, pos);
            continue;
        }

        chordOutputBuffer.addEvent(msg, pos);
    }

    midiMessages.swapWith(chordOutputBuffer);
}

void SkiftAudioProcessor::processArpeggiator(juce::MidiBuffer& midiMessages, int numSamples)
{
    // The newest SEQ clip, claimed before it is used: the message side never frees the claimed clip, and if a
    // newer one arrived before the claim was made the claim moves to that one (see setSeqClip)
    const auto* clip = seqClipForAudio.load(std::memory_order_seq_cst);
    for (;;)
    {
        seqClipInUse.store(clip, std::memory_order_seq_cst);
        const auto* newest = seqClipForAudio.load(std::memory_order_seq_cst);
        if (newest == clip)
            break;
        clip = newest;
    }
    playingClip = clip;

    // The arpeggiator and the pattern sequencer each have their own ON. With both on, the arpeggio plays
    // on top of the pattern as a second voice with its own note value, so a slow pattern can be filled in
    // by a fast arpeggio (or the other way round).
    const bool seqOn = parameterCache.find("ARPSEQ_ON")->load() >= 0.5f;
    const bool arpOn = parameterCache.find("ARP_ENABLE")->load() >= 0.5f;
    const bool arpEnabled = seqOn || arpOn;
    // A clip with chords, notes between steps or a written-out piece plays on the clip path. With the ARP on,
    // Follow SEQ has the arpeggio run on the notes it sounds (the clip itself goes silent); Layer plays beside it
    const bool polyClip = seqOn && playingClip != nullptr && playingClip->polyphonic;
    const bool followMode = juce::roundToInt(parameterCache.get("ARPSEQ_COMBINE", 0.0f)) == 1;
    const bool clipArp = polyClip && arpOn && followMode;
    const bool arpLayered = seqOn && arpOn && ! clipArp;
    // With both on, Follow SEQ plays the arpeggio on the sequencer's steps instead of beside them
    const bool followSeq = arpLayered && juce::roundToInt(parameterCache.get("ARPSEQ_COMBINE", 0.0f)) == 1;
    if (! followSeq)
        followActive = false;
    // LATCH acts on the held keys, which ARP and SEQ both play from, so it stays one setting.
    const bool latchEnabled = parameterCache.find("ARP_LATCH")->load() >= 0.5f;
    // The main clock is the sequencer's while it runs, with its own SYNC, RETRIG, RATE, MULTIPLY and METER;
    // the arp keeps its own for the arp alone and for its layer on top of the sequencer
    const auto clockSetting = [this, seqOn](const char* seqId, const char* arpId, float fallback)
    {
        return parameterCache.get(seqOn ? seqId : arpId, fallback);
    };
    const bool syncEnabled = clockSetting("ARPSEQ_SYNC", "ARP_SYNC", 1.0f) >= 0.5f;
    const bool retriggerEnabled = clockSetting("ARPSEQ_RETRIGGER", "ARP_RETRIGGER", 1.0f) >= 0.5f;
    const bool arpSync = parameterCache.get("ARP_SYNC", 1.0f) >= 0.5f;
    const bool arpRetrigger = parameterCache.get("ARP_RETRIGGER", 1.0f) >= 0.5f;
    const int octaves = juce::jlimit(1, 4, (int) parameterCache.find("ARP_OCTAVES")->load());
    const int pattern = juce::jlimit(0, 6, (int) parameterCache.find("ARP_PATTERN")->load());
    const int progression = parameterCache.find("ARP_PROGRESSION") != nullptr
        ? juce::jlimit(0, 3, (int) parameterCache.find("ARP_PROGRESSION")->load())
        : 0;
    const int restartChoice = parameterCache.find("ARP_RESTART") != nullptr
        ? juce::jlimit(0, 11, (int) parameterCache.find("ARP_RESTART")->load())
        : 0;
    static constexpr std::array<int, 12> kRestartCounts { 0, 3, 4, 5, 6, 7, 8, 10, 12, 16, 24, 32 };
    const int restartSteps = kRestartCounts[(size_t) restartChoice];
    // The ARP's swing; the main clock swings with the sequencer's own while the sequencer runs it
    const float swing = parameterCache.find("ARP_SWING") != nullptr
        ? juce::jlimit(0.0f, 1.0f, parameterCache.find("ARP_SWING")->load())
        : 0.0f;
    const float mainSwing = seqOn ? juce::jlimit(0.0f, 1.0f, parameterCache.get("ARPSEQ_SWING", 0.0f)) : swing;
    const float clockMultiply = juce::jlimit(0.5f, 2.0f, clockSetting("ARPSEQ_MULTIPLY", "ARP_MULTIPLY", 1.0f));
    const float arpMultiply = juce::jlimit(0.5f, 2.0f, parameterCache.get("ARP_MULTIPLY", 1.0f));
    // The ARP's gate; SEQ steps use the sequencer's own while the sequencer runs
    const float gate = juce::jlimit(0.05f, 0.95f, parameterCache.find("ARP_GATE")->load());
    const float seqGate = juce::jlimit(0.05f, 0.95f, parameterCache.get("ARPSEQ_GATE", 0.55f));
    const int blockSamples = juce::jmax(0, numSamples);

    // Pattern sequencer: replaces the arpeggio order with the drawn 16-step pattern
    const auto rawOr = [this](const char* id, float fallback) { return parameterCache.get(id, fallback); };
    const bool seqEnabled = seqOn;
    SeqContext seqContext;
    seqContext.steps = playingClip != nullptr ? playingClip->clip.stepCount() : 16;
    seqContext.loopFrom = playingClip != nullptr ? playingClip->clip.loopFrom() : 0.0;
    seqContext.loopSteps = playingClip != nullptr ? playingClip->clip.loopSteps() : seqContext.steps;
    seqContext.linkFxLanes = rawOr("ARPSEQ_LINK", 1.0f) >= 0.5f;
    seqContext.bendRange = rawOr("GLITCH_BEND", 2.0f);
    seqContext.accent = rawOr("ARPSEQ_ACCENT", 0.5f);
    seqContext.timeSet = (int) rawOr("GLITCH_TIME_SET", 0.0f);

    arpBendActive = false;
    if ((int) arpBendBuffer.size() < blockSamples)
    {
        arpBendBuffer.resize((size_t) blockSamples, 0.0f);
        combinedPitchBuffer.resize((size_t) blockSamples, 0.0f);
    }

    if (!arpEnabled)
    {
        ratchetRemaining = 0;
        arpBendLength = 0.0;
        visualSeqStep.store(-1, std::memory_order_relaxed);
        if (wasArpEnabled)
        {
            arpOutputBuffer.clear();
            stopActiveArpNote(arpOutputBuffer, 0);
            stopArpLayerNote(arpOutputBuffer, 0);
            stopClipVoices(arpOutputBuffer, 0);
            visualSeqPosition.store(-1.0, std::memory_order_relaxed);

            for (int channel = 0; channel < 16; ++channel)
                if (arpSustainDown[(size_t) channel])
                    arpOutputBuffer.addEvent(juce::MidiMessage::controllerEvent(channel + 1, 64, 127), 0);

            for (int slot = 0; slot < (int) physicalArpNotes.size(); ++slot)
            {
                const auto& state = physicalArpNotes[(size_t) slot];

                if (!state.isHeld())
                    continue;

                const int channel = slot / 128 + 1;
                const int note = slot % 128;
                arpOutputBuffer.addEvent(juce::MidiMessage::noteOn(channel, note, state.velocity), 0);

                if (state.pressCount == 0 && state.sustained)
                    arpOutputBuffer.addEvent(juce::MidiMessage::noteOff(channel, note), 0);
            }

            arpOutputBuffer.addEvents(midiMessages, 0, -1, 0);
        }

        bool ignoredNewChord = false;

        for (const auto metadata : midiMessages)
            updateArpNoteState(metadata.getMessage(), false, ignoredNewChord);

        latchedArpNotes.fill({});
        arpSequenceSize = 0;
        expectedArpPpqValid = false;
        previousArpTransportPlaying = false;

        if (wasArpEnabled)
        {
            midiMessages.clear();
            midiMessages.addEvents(arpOutputBuffer, 0, -1, 0);
        }

        wasArpEnabled = false;
        previousArpLatch = false;
        previousArpSync = syncEnabled;
        arpStreamSample += blockSamples;
        return;
    }

    arpOutputBuffer.clear();
    if (! arpLayered)
        stopArpLayerNote(arpOutputBuffer, 0);   // the arp was switched off while its note sounded
    if (! polyClip)
        stopClipVoices(arpOutputBuffer, 0);   // the steps again, or SEQ off: the clip path's notes end
    if (clipVoicesAudible == clipArp)
    {
        // The ARP takes the clip's notes over, or hands them back: the clip keeps its place, only what
        // sounds changes (the notes ringing now end; from the next one on the other side plays)
        for (auto& voice : clipVoices)
            if (voice.note >= 0)
            {
                if (clipVoicesAudible)
                    arpOutputBuffer.addEvent(juce::MidiMessage::noteOff(voice.channel, voice.note), 0);
                else
                    voice.note = -1;   // never sounded: nothing to end later
            }
        if (clipArpNote >= 0)
            arpOutputBuffer.addEvent(juce::MidiMessage::noteOff(clipArpChannel, clipArpNote), 0);
        clipArpNote = -1;
        clipArpNextSample = (double) arpStreamSample;
        clipVoicesAudible = ! clipArp;
    }

    const bool enablingArp = !wasArpEnabled;
    const bool syncChanged = wasArpEnabled && syncEnabled != previousArpSync;

    if (enablingArp)
    {
        for (int channel = 0; channel < 16; ++channel)
            if (arpSustainDown[(size_t) channel])
                arpOutputBuffer.addEvent(juce::MidiMessage::controllerEvent(channel + 1, 64, 0), 0);

        for (int slot = 0; slot < (int) physicalArpNotes.size(); ++slot)
        {
            if (!physicalArpNotes[(size_t) slot].isHeld())
                continue;

            arpOutputBuffer.addEvent(juce::MidiMessage::noteOff(slot / 128 + 1, slot % 128), 0);
        }
    }

    const bool autoPlayEnabled = arpSeqAutoPlay.load(std::memory_order_relaxed);
    const bool autoPlayStopped = ! autoPlayEnabled && previousArpAutoPlay;
    const bool autoPlayStarted = autoPlayEnabled && ! previousArpAutoPlay;
    previousArpAutoPlay = autoPlayEnabled;

    // Update the auto-play root note whenever the user taps any MIDI note
    for (const auto metadata : midiMessages)
    {
        const auto msg = metadata.getMessage();
        if (msg.isNoteOn())
            arpSeqAutoPlayNote.store(juce::jlimit(24, 84, msg.getNoteNumber()), std::memory_order_relaxed);
    }

    const bool latchWasReleased = !latchEnabled && previousArpLatch;

    if (latchEnabled && !previousArpLatch)
        copyPhysicalNotesToLatch();
    else if (latchWasReleased)
        latchedArpNotes.fill({});

    // The sequencer alone only needs the held keys sorted low to high (it plays from the lowest one);
    // with the arp on as well, the arpeggio's own order is built for it
    const auto rebuildSequence = [&]
    {
        if (seqEnabled && ! arpOn)
            rebuildArpSequence(latchEnabled, 1, 0, 0);
        else
            rebuildArpSequence(latchEnabled, octaves, pattern, progression);
    };
    rebuildSequence();

    if ((latchWasReleased || autoPlayStopped) && arpSequenceSize == 0)
    {
        stopActiveArpNote(arpOutputBuffer, 0);
        stopArpLayerNote(arpOutputBuffer, 0);
        stopClipVoices(arpOutputBuffer, 0);
    }

    // The main clock is the sequencer's when it is on (its own note value, or the arp's with "As ARP")
    const int arpDivisionChoice = (int) parameterCache.find("ARP_DIVISION")->load();
    const double arpOwnStepPpq = arpDivisionPpq((float) arpDivisionChoice);
    const double divisionStepPpq = seqOn
        ? getSeqDivisionQuarters((int) parameterCache.get("ARPSEQ_DIVISION", 0.0f), arpDivisionChoice)
        : arpOwnStepPpq;
    const double sampleRate = juce::jmax(1.0, getSampleRate());
    const float freeRate = juce::jlimit(1.0f, 24.0f, clockSetting("ARPSEQ_RATE", "ARP_RATE", 8.0f));
    const float arpFreeRate = juce::jlimit(1.0f, 24.0f, parameterCache.get("ARP_RATE", 8.0f));

    juce::Optional<juce::AudioPlayHead::PositionInfo> position;

    if (auto* playHead = getPlayHead())
        position = playHead->getPosition();

    bool transportPlaying = false;
    bool hasValidTempo = false;
    bool hasValidPpq = false;
    double blockStartPpq = 0.0;
    double bpm = lastKnownArpBpm;

    if (position)
    {
        transportPlaying = position->getIsPlaying();

        if (const auto hostBpm = position->getBpm(); hostBpm && *hostBpm > 0.0)
        {
            bpm = *hostBpm;
            lastKnownArpBpm = bpm;
            hasValidTempo = true;
        }

        if (const auto hostPpq = position->getPpqPosition())
        {
            blockStartPpq = *hostPpq;
            hasValidPpq = std::isfinite(blockStartPpq);
        }
    }

    const bool useHostGrid = syncEnabled && transportPlaying && hasValidTempo && hasValidPpq;
    const bool layerHostGrid = arpSync && transportPlaying && hasValidTempo && hasValidPpq;

    // Bar meter: with SYNC on, the pattern restarts on the first step at or after every bar line
    const int arpMeter = (int) clockSetting("ARPSEQ_METER", "ARP_METER", 0.0f);
    const bool pieceOn = seqOn && playingClip != nullptr && playingClip->clip.piece;   // a piece ignores METER
    const double arpBarQ = syncEnabled && ! pieceOn ? BarMeter::barQuarters(arpMeter, hostMeterNumerator, hostMeterDenominator) : 0.0;
    const bool arpMeterActive = arpBarQ > 0.0;
    const double arpBarOrigin = arpMeter == BarMeter::host ? hostLastBarStartPpq : 0.0;
    const double samplesPerQuarter = sampleRate * 60.0 / juce::jmax(1.0, bpm);
    const double ppqPerSample = 1.0 / samplesPerQuarter;
    const double scaledDivisionPpq = divisionStepPpq / (double) clockMultiply;
    const double exactStepSamples = juce::jmax(1.0,
        syncEnabled ? samplesPerQuarter * scaledDivisionPpq
                    : (sampleRate / (double) freeRate) / (double) clockMultiply);
    // The arp's own clock while it plays on top of the sequencer: its own SYNC, RATE and MULTIPLY
    const double layerDivisionPpq = arpOwnStepPpq / (double) arpMultiply;
    const double layerStepSamples = juce::jmax(1.0, arpSync ? samplesPerQuarter * layerDivisionPpq
                                                            : (sampleRate / (double) arpFreeRate) / (double) arpMultiply);
    const bool transportChanged = syncEnabled && transportPlaying != previousArpTransportPlaying;
    const double ppqDiscontinuityTolerance = juce::jmax(2.0 * ppqPerSample, 1.0 / 192.0);
    const bool ppqDiscontinuity = useHostGrid && expectedArpPpqValid
        && std::abs(blockStartPpq - expectedArpPpq) > ppqDiscontinuityTolerance;
    const bool clockDiscontinuity = syncChanged || transportChanged || ppqDiscontinuity;

    if (clockDiscontinuity)
    {
        stopActiveArpNote(arpOutputBuffer, 0);
        stopArpLayerNote(arpOutputBuffer, 0);
        stopClipVoices(arpOutputBuffer, 0);

        if (retriggerEnabled)
        {
            arpPatternCounter = 0;
            arpBarPosQuarters = 0.0;
        }
        if (arpRetrigger)
            arpLayerCounter = 0;

        expectedArpPpqValid = false;
    }

    // A new step length (division, MULTIPLY or RATE) starts on the next step of the new grid, counted from
    // the step now playing, instead of after that step has run its old length (a 1/1 step is a whole bar)
    if (! useHostGrid && freeStepScheduledSamples > 0.0
        && std::abs(exactStepSamples - freeStepScheduledSamples) > 0.5)
    {
        const double origin = juce::jmin(lastFreeArpStepSample, (double) arpStreamSample);
        const double elapsed = (double) arpStreamSample - origin;
        const double steps = juce::jmax(1.0, std::ceil(elapsed / exactStepSamples - 1.0e-9));
        nextFreeArpStepSample = origin + steps * exactStepSamples;
        if (! retriggerEnabled)
            arpPatternCounter += (uint64_t) (steps - 1.0);
        if (arpMeterActive)
            arpBarPosQuarters += steps * scaledDivisionPpq - freeStepScheduledPpq;
        // The note of the step now playing ends by the new step at the latest
        const auto nextStep = juce::jmax<int64_t>(arpStreamSample, (int64_t) std::llround(nextFreeArpStepSample));
        if (activeArpNoteOffSample > nextStep)
            activeArpNoteOffSample = nextStep;
        if (followUntilSample > nextStep)
            followUntilSample = nextStep;
    }
    freeStepScheduledSamples = useHostGrid ? 0.0 : exactStepSamples;
    freeStepScheduledPpq = scaledDivisionPpq;

    if (!useHostGrid)
    {
        if ((enablingArp || clockDiscontinuity) && retriggerEnabled)
        {
            nextFreeArpStepSample = (double) arpStreamSample;
            lastFreeArpStepSample = (double) arpStreamSample;
            arpPatternCounter = 0;
            arpBarPosQuarters = 0.0;
        }
        else if (nextFreeArpStepSample < (double) arpStreamSample - 0.5)
        {
            const auto skipped = (uint64_t) (std::floor(
                ((double) arpStreamSample - 0.5 - nextFreeArpStepSample) / exactStepSamples) + 1.0);
            nextFreeArpStepSample += (double) skipped * exactStepSamples;

            if (!retriggerEnabled)
                arpPatternCounter += skipped;
        }
    }

    // PLAY starts the pattern from its first step, like a transport start. Its note is not a MIDI note, so
    // RETRIG never sees it. On the host grid the step still lands on the host's next grid line.
    if (autoPlayStarted)
    {
        stopActiveArpNote(arpOutputBuffer, 0);
        stopArpLayerNote(arpOutputBuffer, 0);
        stopClipVoices(arpOutputBuffer, 0);
        ratchetRemaining = 0;
        followActive = false;
        seqSlidePending = false;
        arpPatternCounter = 0;
        arpBarPosQuarters = 0.0;
        arpLayerCounter = 0;
        if (! useHostGrid)
        {
            nextFreeArpStepSample = (double) arpStreamSample;
            lastFreeArpStepSample = (double) arpStreamSample;
        }
        if (! layerHostGrid)
            nextFreeArpLayerStepSample = (double) arpStreamSample;
    }

    if (! layerHostGrid && (enablingArp || clockDiscontinuity) && arpRetrigger)
    {
        nextFreeArpLayerStepSample = (double) arpStreamSample;
        arpLayerCounter = 0;
    }

    // The layer's free clock: started with the layer, and caught up if it fell behind
    if (arpLayered && ! layerHostGrid)
    {
        if (! wasArpLayered)
        {
            // Join the sequencer's grid: count whole layer steps from the sequencer's latest step, so an
            // ARP switched on mid-step lands where it would have been had it run all along
            const double origin = juce::jmin(lastFreeArpStepSample, (double) arpStreamSample);
            const double behind = (double) arpStreamSample - origin;
            const double stepsBehind = std::ceil(behind / layerStepSamples - 1.0e-9);
            nextFreeArpLayerStepSample = origin + stepsBehind * layerStepSamples;
            arpLayerCounter = (uint64_t) juce::jmax(0.0, stepsBehind);
        }
        else if (nextFreeArpLayerStepSample < (double) arpStreamSample - 0.5)
        {
            const auto skipped = (uint64_t) (std::floor(
                ((double) arpStreamSample - 0.5 - nextFreeArpLayerStepSample) / layerStepSamples) + 1.0);
            nextFreeArpLayerStepSample += (double) skipped * layerStepSamples;
            if (! arpRetrigger)
                arpLayerCounter += skipped;
        }
    }
    wasArpLayered = arpLayered;

    // The layer on the host grid: its own ordinal and tick, like the main clock's below
    int64_t layerGridOrdinal = 0;
    int layerTickSample = blockSamples;
    const auto updateLayerTickSample = [&]
    {
        const double swingOffsetSamples = ((layerGridOrdinal & 1) != 0) ? (layerStepSamples * (double) swing * 0.36) : 0.0;
        layerTickSample = (int) std::llround(((double) layerGridOrdinal * layerDivisionPpq - blockStartPpq)
                                             * samplesPerQuarter + swingOffsetSamples);
    };
    if (arpLayered && layerHostGrid)
    {
        layerGridOrdinal = (int64_t) std::ceil((blockStartPpq - 0.5 * ppqPerSample) / layerDivisionPpq) - 1;
        updateLayerTickSample();
        while (layerTickSample < 0)
        {
            ++layerGridOrdinal;
            updateLayerTickSample();
        }
    }

    int64_t hostGridOrdinal = 0;
    int hostTickSample = blockSamples;

    const auto updateHostTickSample = [&]
    {
        const double swingOffsetSamples = ((hostGridOrdinal & 1) != 0)
            ? (exactStepSamples * (double) mainSwing * 0.36)
            : 0.0;
        hostTickSample = (int) std::llround(
            ((double) hostGridOrdinal * scaledDivisionPpq - blockStartPpq)
            * samplesPerQuarter + swingOffsetSamples);
    };

    if (useHostGrid)
    {
        hostGridOrdinal = (int64_t) std::ceil(
            (blockStartPpq - 0.5 * ppqPerSample) / scaledDivisionPpq) - 1;
        updateHostTickSample();

        while (hostTickSample < 0)
        {
            ++hostGridOrdinal;
            updateHostTickSample();
        }
    }

    auto eventIterator = midiMessages.cbegin();
    const auto eventEnd = midiMessages.cend();

    for (int sample = 0; sample < blockSamples; ++sample)
    {
        const int64_t absoluteSample = arpStreamSample + sample;

        if (activeArpNoteOffSample >= 0 && activeArpNoteOffSample <= absoluteSample)
            stopActiveArpNote(arpOutputBuffer, sample);
        if (arpLayerNoteOffSample >= 0 && arpLayerNoteOffSample <= absoluteSample)
            stopArpLayerNote(arpOutputBuffer, sample);

        // Ratchet repeats inside the current pattern step
        if (ratchetRemaining > 0 && nextRatchetSample <= (double) absoluteSample + 0.5)
        {
            stopActiveArpNote(arpOutputBuffer, sample);
            arpOutputBuffer.addEvent(juce::MidiMessage::noteOn(ratchetChannel, ratchetNote, ratchetVelocity), sample);
            activeArpNote = ratchetNote;
            activeArpChannel = ratchetChannel;
            activeArpNoteOffSample = absoluteSample + ratchetGateSamples;
            nextRatchetSample += ratchetIntervalSamples;
            --ratchetRemaining;
        }

        // BEND lane: the step starts off-pitch and falls onto the note
        float bendNow = 0.0f;
        if (arpBendLength > 0.0)
        {
            const float remaining = (float) (1.0 - arpBendPosition / arpBendLength);
            bendNow = arpBendAmount * remaining * remaining;
            arpBendActive = true;
            if (++arpBendPosition >= arpBendLength)
                arpBendLength = 0.0;
        }
        arpBendBuffer[(size_t) sample] = bendNow;

        bool hadEffectiveNotes = false;
        bool capturedEffectiveState = false;
        bool noteSetChanged = false;
        bool startedNewLatchedChord = false;

        while (eventIterator != eventEnd)
        {
            const auto metadata = *eventIterator;
            const int eventSample = juce::jlimit(0, juce::jmax(0, blockSamples - 1), metadata.samplePosition);

            if (eventSample != sample)
                break;

            const auto message = metadata.getMessage();
            const bool trackedMessage = message.isNoteOn()
                || message.isNoteOff()
                || message.isAllNotesOff()
                || message.isAllSoundOff()
                || (message.isController() && message.getControllerNumber() == 64);

            if (trackedMessage)
            {
                if (!capturedEffectiveState)
                {
                    hadEffectiveNotes = hasEffectiveArpNotes(latchEnabled);
                    capturedEffectiveState = true;
                }

                noteSetChanged |= updateArpNoteState(message, latchEnabled, startedNewLatchedChord);
            }

            if (!trackedMessage || message.isAllNotesOff() || message.isAllSoundOff())
                arpOutputBuffer.addEvent(message, sample);

            ++eventIterator;
        }

        if (noteSetChanged)
        {
            rebuildSequence();
            const bool hasEffectiveNotesNow = hasEffectiveArpNotes(latchEnabled);

            if (!hasEffectiveNotesNow)
            {
                stopActiveArpNote(arpOutputBuffer, sample);
                stopArpLayerNote(arpOutputBuffer, sample);
                stopClipVoices(arpOutputBuffer, sample);
                ratchetRemaining = 0;
                followActive = false;
            }
            else if (!hadEffectiveNotes || startedNewLatchedChord)
            {
                if (retriggerEnabled)
                {
                    arpPatternCounter = 0;
                    arpBarPosQuarters = 0.0;
                    if (!useHostGrid)
                    {
                        nextFreeArpStepSample = (double) absoluteSample;
                        lastFreeArpStepSample = (double) absoluteSample;
                    }
                }
                if (arpRetrigger)
                {
                    arpLayerCounter = 0;
                    if (! layerHostGrid)
                        nextFreeArpLayerStepSample = (double) absoluteSample;
                }
            }
        }

        // The arp on top of the sequencer, on its own clock. Its steps are emitted at the end of this
        // sample, after the sequencer's, so a note the sequencer has just started is not doubled.
        const auto layerStepDue = [&]
        {
            if (! arpLayered || followSeq)
                return false;
            return layerHostGrid ? layerTickSample == sample
                                 : nextFreeArpLayerStepSample <= (double) absoluteSample + 0.5;
        };
        const auto emitLayerStep = [&]
        {
            if (layerHostGrid)
            {
                if (arpSequenceSize > 0)
                {
                    uint64_t counter = arpLayerCounter++;
                    if (! arpRetrigger)
                    {
                        const int64_t period = restartSteps > 0 ? (int64_t) restartSteps : (int64_t) arpSequenceSize;
                        int64_t wrapped = layerGridOrdinal % period;
                        if (wrapped < 0)
                            wrapped += period;
                        counter = (uint64_t) wrapped;
                    }
                    emitArpLayerStep(arpOutputBuffer, sample, counter, pattern, restartSteps, layerStepSamples, gate);
                }
                ++layerGridOrdinal;
                updateLayerTickSample();
            }
            else
            {
                const bool evenStep = (arpLayerCounter & 1u) == 0u;
                const double swung = layerStepSamples * (evenStep ? (1.0 + (double) swing * 0.36) : (1.0 - (double) swing * 0.36));
                if (arpSequenceSize > 0)
                    emitArpLayerStep(arpOutputBuffer, sample, arpLayerCounter, pattern, restartSteps, swung, gate);
                ++arpLayerCounter;
                nextFreeArpLayerStepSample += juce::jmax(1.0, swung);
            }
        };

        if (useHostGrid)
        {
            while (hostTickSample == sample)
            {
                if (arpSequenceSize > 0)
                {
                    if (arpMeterActive)
                    {
                        // The step's place in its bar picks the pattern step
                        const double tickPpq = (double) hostGridOrdinal * scaledDivisionPpq - arpBarOrigin;
                        const double posInBar = tickPpq - std::floor(tickPpq / arpBarQ + 1.0e-9) * arpBarQ;
                        arpPatternCounter = (uint64_t) juce::jmax<int64_t>(0, (int64_t) std::floor(posInBar / scaledDivisionPpq + 1.0e-6));
                    }
                    else if (!retriggerEnabled)
                    {
                        const int64_t period = seqEnabled ? (int64_t) seqContext.loopSteps
                                             : (restartSteps > 0 ? (int64_t) restartSteps : (int64_t) arpSequenceSize);
                        int64_t wrappedOrdinal = hostGridOrdinal % period;
                        if (wrappedOrdinal < 0)
                            wrappedOrdinal += period;
                        arpPatternCounter = (uint64_t) wrappedOrdinal;
                    }

                    if (seqEnabled)
                        emitSeqStep(arpOutputBuffer, sample, exactStepSamples, seqGate, seqContext, followSeq);
                    else
                        emitArpStep(arpOutputBuffer, sample, pattern, restartSteps, exactStepSamples, gate);
                }

                ++hostGridOrdinal;
                updateHostTickSample();
            }
        }
        else
        {
            while (nextFreeArpStepSample <= (double) absoluteSample + 0.5)
            {
                if (arpMeterActive)
                {
                    if (arpBarPosQuarters >= arpBarQ - 1.0e-6)
                    {
                        arpBarPosQuarters = std::fmod(arpBarPosQuarters, arpBarQ);
                        if (arpBarPosQuarters > arpBarQ - 1.0e-6)
                            arpBarPosQuarters = 0.0;
                        arpPatternCounter = 0;
                    }
                    arpBarPosQuarters += scaledDivisionPpq;
                }

                const bool isEvenStep = (arpPatternCounter & 1u) == 0u;
                const double swungStepSamples = exactStepSamples
                    * (isEvenStep ? (1.0 + (double) mainSwing * 0.36) : (1.0 - (double) mainSwing * 0.36));

                if (arpSequenceSize > 0 && seqEnabled)
                    emitSeqStep(arpOutputBuffer, sample, swungStepSamples, seqGate, seqContext, followSeq);
                else if (arpSequenceSize > 0)
                    emitArpStep(arpOutputBuffer, sample, pattern, restartSteps, swungStepSamples, gate);
                else if (!retriggerEnabled)
                    ++arpPatternCounter;

                lastFreeArpStepSample = nextFreeArpStepSample;
                nextFreeArpStepSample += juce::jmax(1.0, swungStepSamples);
            }
        }

        // The clip path: notes due in the playing step start, rung-out ones end; with Follow SEQ the ARP plays them
        if (polyClip)
        {
            serviceClipNotes(arpOutputBuffer, sample);
            if (clipArp && arpSequenceSize > 0)
                stepClipArp(arpOutputBuffer, sample, pattern, octaves, restartSteps, layerStepSamples, gate, swing);
        }

        while (layerStepDue())
            emitLayerStep();

        // Follow SEQ: arpeggio notes at the ARP's own rate, from the start of the step until its note ends
        while (followSeq && followActive && followNextSample <= (double) absoluteSample + 0.5)
        {
            if (followNextSample >= (double) followUntilSample - 0.5)
            {
                followActive = false;
                break;
            }
            const bool evenStep = (followCounter & 1u) == 0u;
            const double swung = layerStepSamples * (evenStep ? (1.0 + (double) swing * 0.36) : (1.0 - (double) swing * 0.36));
            emitFollowStep(arpOutputBuffer, sample, pattern, restartSteps, swung, gate);
            followNextSample += juce::jmax(1.0, swung);
        }
    }

    if (useHostGrid)
    {
        expectedArpPpq = blockStartPpq + (double) blockSamples * ppqPerSample;
        expectedArpPpqValid = true;
    }
    else
    {
        expectedArpPpqValid = false;
    }

    previousArpTransportPlaying = syncEnabled && transportPlaying;
    previousArpLatch = latchEnabled;
    previousArpSync = syncEnabled;
    wasArpEnabled = true;
    // How far the playing SEQ step has come, for the playhead in the pattern grid and the piano roll
    if (seqOn && seqStepLengthSamples > 0.0)
    {
        const double progress = juce::jlimit(0.0, 1.0,
            (double) (arpStreamSample + blockSamples - seqStepStartSample) / seqStepLengthSamples);
        visualSeqStepProgress.store((float) progress, std::memory_order_relaxed);
        const int step = visualSeqStep.load(std::memory_order_relaxed);
        visualSeqPosition.store(step >= 0 && arpSequenceSize > 0 ? visualSeqStepStart.load(std::memory_order_relaxed) + progress : -1.0,
                                std::memory_order_relaxed);
    }
    else
    {
        visualSeqPosition.store(-1.0, std::memory_order_relaxed);
    }
    arpStreamSample += blockSamples;
    midiMessages.clear();
    midiMessages.addEvents(arpOutputBuffer, 0, -1, 0);
}

// ARPSEQ_DIVISION: "As ARP" first, then the arp's own note values
juce::StringArray SkiftAudioProcessor::getSeqDivisionNames()
{
    juce::StringArray names { "As ARP" };
    for (const auto& d : arpDivisions)
        names.add(d.name);
    return names;
}

double SkiftAudioProcessor::getSeqDivisionQuarters(int seqChoice, int arpChoice) noexcept
{
    return arpDivisionPpq((float) (seqChoice <= 0 ? arpChoice : seqChoice - 1));
}

// Valuetree

juce::AudioProcessorValueTreeState::ParameterLayout SkiftAudioProcessor::createParams()
{
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;

    params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"OSC1_ENABLE", 1}, "Osc 1 Enable", true));
    params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"OSC2_ENABLE", 1}, "Osc 2 Enable", true));
    params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"OSC3_ENABLE", 1}, "Osc 3 Enable", false));

    // Reserved in place so existing host automation/state keeps stable parameter
    // indices. OSC1TYPE/OSC2TYPE/OSC3TYPE now exclusively own oscillator engines.
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"SYNTH_MODE", 1}, "Legacy Synth Mode", juce::StringArray{"FM", "Analog"}, 1,
        juce::AudioParameterChoiceAttributes().withMeta(true).withAutomatable(false)));

    params.push_back(std::make_unique<juce::AudioParameterInt>(juce::ParameterID{"OSC1TYPE", 1}, "Osc 1 Type", 1, 6, 1));
    params.push_back(std::make_unique<juce::AudioParameterInt>(juce::ParameterID{"OSC2TYPE", 1}, "Osc 2 Type", 1, 6, 1));
    params.push_back(std::make_unique<juce::AudioParameterInt>(juce::ParameterID{"OSC3TYPE", 1}, "Osc 3 Type", 1, 6, 3));

    for (int oscIdx = 1; oscIdx <= 3; ++oscIdx)
    {
        const juce::String pfx = "OSC" + juce::String(oscIdx) + "_";
        const juce::String namePfx = "Osc " + juce::String(oscIdx) + " ";
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{pfx + "NOISE_TYPE", 1}, namePfx + "Noise Type", OscData::getNoiseTypeNames(), 0));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{pfx + "SUB_SHAPE", 1}, namePfx + "Sub Shape", OscData::getSubShapeNames(), 0));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{pfx + "SUB_DRIVE", 1}, namePfx + "Sub Drive",
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.15f));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{pfx + "SAMPLE_INDEX", 1}, namePfx + "Sample", SampleBank::getSampleNames(), 0));
        params.push_back(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{pfx + "SAMPLE_LOOP", 1}, namePfx + "Sample Loop", false));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{pfx + "SAMPLE_START", 1}, namePfx + "Sample Start",
            juce::NormalisableRange<float>(0.0f, 0.95f, 0.005f), 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{pfx + "SAMPLE_REVERSE", 1}, namePfx + "Sample Reverse", false));
    }

    params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"OSC1_FILTER_ENABLE", 1}, "Osc 1 To Filter 1", true));
    params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"OSC2_FILTER_ENABLE", 1}, "Osc 2 To Filter 1", true));
    params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"OSC3_FILTER_ENABLE", 1}, "Osc 3 To Filter 1", true));

    // --- Oscillator Wave Types
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"OSC1_WAVETYPE", 1}, "Osc 1 Wave", juce::StringArray{"Sine", "Saw", "Square", "PWM", "Triangle"}, 1));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"OSC2_WAVETYPE", 1}, "Osc 2 Wave", juce::StringArray{"Sine", "Saw", "Square", "PWM", "Triangle"}, 0));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"OSC3_WAVETYPE", 1}, "Osc 3 Wave", juce::StringArray{"Sine", "Saw", "Square", "PWM", "Triangle"}, 0));

    // --- OSC 1 FM Params ---
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"OSC1_FMFREQ", 1}, "Osc 1 FM Freq",
        juce::NormalisableRange<float>(0.0f, 1000.0f, 0.01f, 0.3f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"OSC1_FMDEPTH", 1}, "Osc 1 FM Depth",
        juce::NormalisableRange<float>(0.0f, 1000.0f, 0.01f, 0.3f), 200.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"OSC2_FMFREQ", 1}, "Osc 2 FM Freq",
        juce::NormalisableRange<float>(0.0f, 1000.0f, 0.01f, 0.3f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"OSC2_FMDEPTH", 1}, "Osc 2 FM Depth",
        juce::NormalisableRange<float>(0.0f, 1000.0f, 0.01f, 0.3f), 200.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"OSC3_FMFREQ", 1}, "Osc 3 FM Freq",
        juce::NormalisableRange<float>(0.0f, 1000.0f, 0.01f, 0.3f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"OSC3_FMDEPTH", 1}, "Osc 3 FM Depth",
        juce::NormalisableRange<float>(0.0f, 1000.0f, 0.01f, 0.3f), 200.0f));

    // --- PWM Parameters (Unique per Oscillator) ---
    juce::NormalisableRange<float> pwmRange(0.01f, 0.99f, 0.01f); // 1% to 99%

    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"OSC1_PWM_WIDTH", 1}, "Osc 1 PWM Width", pwmRange, 0.8f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"OSC2_PWM_WIDTH", 1}, "Osc 2 PWM Width", pwmRange, 0.8f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"OSC3_PWM_WIDTH", 1}, "Osc 3 PWM Width", pwmRange, 0.8f));

    // --- Stereo Width Parameters (Unique per Oscillator) ---
    juce::NormalisableRange<float> stereoWidthRange(0.0f, 1.0f, 0.01f); // 0.0 = mono, 1.0 = full stereo

    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"OSC1_STEREO_WIDTH", 1}, "Osc 1 Stereo Width", stereoWidthRange, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"OSC2_STEREO_WIDTH", 1}, "Osc 2 Stereo Width", stereoWidthRange, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"OSC3_STEREO_WIDTH", 1}, "Osc 3 Stereo Width", stereoWidthRange, 0.0f));

    // --- Pitch Parameters (Unique per Oscillator) ---
    juce::NormalisableRange<float> pitchRange(-48.0f, 48.0f, 1.0f); // semitone steps
    juce::NormalisableRange<float> fineTuneRange(-1.0f, 1.0f, 0.01f); // ±100 cents in one-cent steps

    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"OSC1_PITCH", 1}, "Osc 1 Pitch", pitchRange, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"OSC2_PITCH", 1}, "Osc 2 Pitch", pitchRange, -12.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"OSC3_PITCH", 1}, "Osc 3 Pitch", pitchRange, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"OSC1_FINE", 1}, "Osc 1 Fine Tune", fineTuneRange, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"OSC2_FINE", 1}, "Osc 2 Fine Tune", fineTuneRange, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"OSC3_FINE", 1}, "Osc 3 Fine Tune", fineTuneRange, 0.0f));

    // --- AMP Envelope ---
    juce::NormalisableRange<float> envelopeTimeRange(0.001f, 5.0f, 0.001f, 0.35f);

    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"AMP_ATTACK", 1}, "Amp Attack", envelopeTimeRange, 0.005f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"AMP_DECAY", 1}, "Amp Decay", envelopeTimeRange, 0.18f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"AMP_SUSTAIN", 1}, "Amp Sustain", juce::NormalisableRange<float>(0.f, 1.f), 0.85f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"AMP_RELEASE", 1}, "Amp Release", envelopeTimeRange, 0.08f));

    // --- FILTER Envelope ---
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"FILT_ATTACK", 1}, "Filter Attack", envelopeTimeRange, 0.004f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"FILT_DECAY", 1}, "Filter Decay", envelopeTimeRange, 0.22f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"FILT_SUSTAIN", 1}, "Filter Sustain", juce::NormalisableRange<float>(0.f, 1.f), 0.2f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"FILT_RELEASE", 1}, "Filter Release", envelopeTimeRange, 0.09f));

    // --- MOD Envelope ---
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"MOD_ATTACK", 1}, "Mod Attack", envelopeTimeRange, 0.002f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"MOD_DECAY", 1}, "Mod Decay", envelopeTimeRange, 0.16f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"MOD_SUSTAIN", 1}, "Mod Sustain", juce::NormalisableRange<float>(0.f, 1.f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{"MOD_RELEASE", 1}, "Mod Release", envelopeTimeRange, 0.08f));

    // FILTER PARAMETERS

    // Filter Type: 0=LowPass, 1=BandPass, 2=HighPass
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"FILTER_TYPE", 1}, "Filter Type", MultiFilter::getModelNames(), 0));

    // Cutoff: 20Hz to 20kHz, with a skew factor of 0.6 for a logarithmic feel
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER_CUTOFF", 1}, "Filter Cutoff",
        juce::NormalisableRange<float>(20.0f, 20000.0f, 1.0f, 0.35f), 380.0f));

    // Resonance: 0.1 to 10.0
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER_RES", 1}, "Filter Resonance",
        juce::NormalisableRange<float>(0.5f, 8.0f, 0.01f, 0.6f), 1.2f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER_ENV_DEPTH", 1}, "Filter Env Depth",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.45f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER_DRIVE", 1}, "Filter Drive",
        juce::NormalisableRange<float>(0.0f, 24.0f, 0.01f, 0.65f), 6.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER_KEYTRACK", 1}, "Filter Keytrack",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.35f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"MOD_ENV_PITCH_DEPTH", 1}, "Mod Env Pitch",
        juce::NormalisableRange<float>(-24.0f, 24.0f, 0.01f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"MOD_ENV_FILTER_DEPTH", 1}, "Mod Env Filter",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"MOD_ENV_PWM_DEPTH", 1}, "Mod Env PWM",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLIDE_TIME", 1}, "Glide Time",
        juce::NormalisableRange<float>(0.0f, 500.0f, 0.1f, 0.45f), 0.0f));   // off unless a sound asks for it (it glided every poly note)

    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{"PITCH_BEND_RANGE", 1}, "Pitch Bend Range", 0, 48, 2));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"LFO_ENABLE", 1}, "LFO 1 Enable", false));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"LFO_TARGET", 1}, "LFO 1 Target", juce::StringArray{"Filter", "Pitch", "PWM"}, 0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"LFO_RATE", 1}, "LFO 1 Rate",
        juce::NormalisableRange<float>(0.02f, 50.0f, 0.001f, 0.35f), 2.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"LFO_DEPTH", 1}, "LFO 1 Depth",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"LFO2_ENABLE", 1}, "LFO 2 Enable", false));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"LFO2_TARGET", 1}, "LFO 2 Target", juce::StringArray{"Filter", "Pitch", "PWM"}, 0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"LFO2_RATE", 1}, "LFO 2 Rate",
        juce::NormalisableRange<float>(0.02f, 50.0f, 0.001f, 0.35f), 0.65f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"LFO2_DEPTH", 1}, "LFO 2 Depth",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"STEP_LFO_ENABLE", 1}, "Step LFO Enable", false));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"STEP_LFO_TARGET", 1}, "Step LFO Target", juce::StringArray{"Filter", "Pitch", "PWM"}, 0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"STEP_LFO_RATE", 1}, "Step LFO Rate",
        juce::NormalisableRange<float>(0.05f, 40.0f, 0.001f, 0.4f), 4.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"STEP_LFO_DEPTH", 1}, "Step LFO Depth",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"ARP_ENABLE", 1}, "Arp Enable", false));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"ARP_RATE", 1}, "Arp Rate",
        juce::NormalisableRange<float>(1.0f, 24.0f, 0.001f, 0.6f), 8.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"ARP_GATE", 1}, "Arp Gate",
        juce::NormalisableRange<float>(0.05f, 0.95f, 0.001f), 0.55f));

    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{"ARP_OCTAVES", 1}, "Arp Octaves", 1, 4, 1));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"ARP_PATTERN", 1}, "Arp Pattern",
        juce::StringArray{"Up", "Down", "Up/Dn 1", "Down/Up", "Random", "Played", "Up/Dn 2"}, 0));

    // Voice and output controls are appended to preserve the ordering of existing host parameters.
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"VOICE_MODE", 1}, "Voice Mode", juce::StringArray{"Poly", "Mono", "Legato", "Unison", "Unison Legato"}, 0));

    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{"VOICE_COUNT", 1}, "Voice Count", 1, VoiceManagedSynthesiser::maxVoices, 8));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"NOTE_PRIORITY", 1}, "Note Priority", juce::StringArray{"Last", "Low", "High"}, 0));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"VELOCITY_SENSITIVITY", 1}, "Velocity Sensitivity",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 1.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"OSC1_LEVEL", 1}, "Osc 1 Level",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.8f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"OSC2_LEVEL", 1}, "Osc 2 Level",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.65f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"OSC3_LEVEL", 1}, "Osc 3 Level",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.5f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"MASTER_GAIN_DB", 1}, "Master Gain",
        juce::NormalisableRange<float>(-60.0f, 12.0f, 0.01f), -2.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"MASTER_PAN", 1}, "Master Pan",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"MOD_WHEEL_DEPTH", 1}, "Mod Wheel Depth",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 1.0f));

    // Arpeggiator extensions are appended so all existing host parameter indices remain stable.
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"ARP_SYNC", 1}, "Arp Sync", true));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"ARP_DIVISION", 1}, "Arp Division",
        [] { juce::StringArray names; for (const auto& d : arpDivisions) names.add(d.name); return names; }(), 5));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"ARP_LATCH", 1}, "Arp Latch", false));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"ARP_RETRIGGER", 1}, "Arp Retrigger", true));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"FILTER_SLOPE", 1}, "Filter Slope",
        MultiFilter::getSlopeNames(), 0));

    for (int macro = 0; macro < ModulationMatrix::macroCount; ++macro)
    {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ModulationMatrix::macroParameterIds[(size_t) macro], 1},
            "Macro " + juce::String(macro + 1),
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));
    }

    for (int route = 0; route < ModulationMatrix::legacyRouteCount; ++route)
    {
        const auto routeNumber = juce::String(route + 1);
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ModulationMatrix::sourceParameterIds[(size_t) route], 1},
            "Mod Route " + routeNumber + " Source", ModulationMatrix::sourceNames(), 0));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ModulationMatrix::destinationParameterIds[(size_t) route], 1},
            "Mod Route " + routeNumber + " Destination", ModulationMatrix::destinationNames(), 0));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ModulationMatrix::amountParameterIds[(size_t) route], 1},
            "Mod Route " + routeNumber + " Amount",
            juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));
    }

    // Dual-filter routing and tempo-synced LFO extensions are appended so
    // existing host automation indices remain stable.
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"OSC1_FILTER2_ENABLE", 1}, "Osc 1 To Filter 2", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"OSC2_FILTER2_ENABLE", 1}, "Osc 2 To Filter 2", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"OSC3_FILTER2_ENABLE", 1}, "Osc 3 To Filter 2", false));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"FILTER2_TYPE", 1}, "Filter 2 Type",
        MultiFilter::getModelNames(), 0));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER2_CUTOFF", 1}, "Filter 2 Cutoff",
        juce::NormalisableRange<float>(20.0f, 20000.0f, 1.0f, 0.35f), 20000.0f));   // open: transparent behind Filter 1
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER2_RES", 1}, "Filter 2 Resonance",
        juce::NormalisableRange<float>(0.5f, 8.0f, 0.01f, 0.6f), 1.0f));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"FILTER2_SLOPE", 1}, "Filter 2 Slope",
        MultiFilter::getSlopeNames(), 0));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"FILTER_ROUTING", 1}, "Filter Routing",
        juce::StringArray{"Parallel", "Filter 1 To Filter 2", "Filter 2 To Filter 1"}, 1));   // new patches run in series

    const auto lfoDivisions = MusicalTime::getChoiceNames();
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"LFO_SYNC", 1}, "LFO 1 Sync", true));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"LFO_DIVISION", 1}, "LFO 1 Division", lfoDivisions, 4));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"LFO2_SYNC", 1}, "LFO 2 Sync", true));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"LFO2_DIVISION", 1}, "LFO 2 Division", lfoDivisions, 2));

    // Modern oscillator controls are append-only to preserve all existing host
    // parameter indices and automation assignments.
    const juce::StringArray unisonVoiceCounts { "1", "2", "3", "4", "5", "6", "7", "8", "12", "16", "24", "32", "48", "64" };
    const juce::StringArray syncRatios { "Off", "2x", "3x", "4x", "6x", "8x" };
    const juce::NormalisableRange<float> phaseRange(0.0f, 359.0f, 1.0f);
    const juce::NormalisableRange<float> phaseRandomRange(0.0f, 1.0f, 0.001f);
    const juce::NormalisableRange<float> unisonDetuneRange(0.0f, 50.0f, 0.01f, 0.55f);

    for (int oscillator = 1; oscillator <= 3; ++oscillator)
    {
        const auto prefix = "OSC" + juce::String(oscillator);
        const auto displayPrefix = "Osc " + juce::String(oscillator) + " ";
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{prefix + "_PHASE", 1}, displayPrefix + "Phase",
            phaseRange, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{prefix + "_PHASE_RANDOM", 1}, displayPrefix + "Phase Random",
            phaseRandomRange, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{prefix + "_UNISON_VOICES", 1}, displayPrefix + "Unison Voices",
            unisonVoiceCounts, 0));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{prefix + "_UNISON_DETUNE", 1}, displayPrefix + "Unison Detune",
            unisonDetuneRange, 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{prefix + "_SYNC_RATIO", 1}, displayPrefix + "Hard Sync",
            syncRatios, 0));
    }

    // --- V2 Append-Only Extensions (Wavetable, Complete LFO, Step Seq, Mod Matrix 5-8, FX Rack) ---
    const auto wtTableNames = WavetableBank::getTableNames();
    const auto wtWarpNames = WavetableBank::getWarpModeNames();
    for (int oscillator = 1; oscillator <= 3; ++oscillator)
    {
        const auto prefix = "OSC" + juce::String(oscillator);
        const auto displayPrefix = "Osc " + juce::String(oscillator) + " ";
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{prefix + "_WT_TABLE", 1}, displayPrefix + "Wavetable", wtTableNames, 0));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{prefix + "_WT_POS", 1}, displayPrefix + "WT Position",
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{prefix + "_WT_WARP_MODE", 1}, displayPrefix + "Warp Mode", wtWarpNames, 0));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{prefix + "_WT_WARP", 1}, displayPrefix + "WT Warp",
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));
    }

    const auto lfoShapeNames = LfoData::getShapeNames();
    const auto lfoModeNames = LfoData::getTriggerModeNames();
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"LFO_SHAPE", 1}, "LFO 1 Shape", lfoShapeNames, 0));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"LFO_MODE", 1}, "LFO 1 Mode", lfoModeNames, 0));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"LFO_PHASE", 1}, "LFO 1 Phase", phaseRange, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"LFO_UNIPOLAR", 1}, "LFO 1 Unipolar", false));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"LFO2_SHAPE", 1}, "LFO 2 Shape", lfoShapeNames, 0));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"LFO2_MODE", 1}, "LFO 2 Mode", lfoModeNames, 0));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"LFO2_PHASE", 1}, "LFO 2 Phase", phaseRange, 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"LFO2_UNIPOLAR", 1}, "LFO 2 Unipolar", false));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"STEP_LFO_SYNC", 1}, "Step LFO Sync", false));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"STEP_LFO_DIVISION", 1}, "Step LFO Division", lfoDivisions, 6));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"STEP_LFO_MODE", 1}, "Step LFO Mode", lfoModeNames, 0));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"STEP_LFO_SMOOTH", 1}, "Step LFO Smooth",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));

    static constexpr std::array<float, 8> defaultStepValues {
        -0.75f, 0.25f, -0.15f, 0.65f, -0.45f, 0.1f, 0.85f, -0.25f
    };
    for (int step = 0; step < 8; ++step)
    {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{"STEP_LFO_STEP_" + juce::String(step), 1},
            "Step LFO Step " + juce::String(step + 1),
            juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f),
            defaultStepValues[(size_t) step]));
    }

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"FILTER2_ENABLE", 1}, "Filter 2 Enable", true));

    // Mod Matrix routes 5-8
    for (int route = ModulationMatrix::legacyRouteCount; route < ModulationMatrix::secondBlockRouteCount; ++route)
    {
        const auto routeNumber = juce::String(route + 1);
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ModulationMatrix::sourceParameterIds[(size_t) route], 1},
            "Mod Route " + routeNumber + " Source", ModulationMatrix::sourceNames(), 0));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ModulationMatrix::destinationParameterIds[(size_t) route], 1},
            "Mod Route " + routeNumber + " Destination", ModulationMatrix::destinationNames(), 0));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ModulationMatrix::amountParameterIds[(size_t) route], 1},
            "Mod Route " + routeNumber + " Amount",
            juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));
    }

    // Master FX Rack
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"FX_DIST_ENABLE", 1}, "FX Distortion Enable", false));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"FX_DIST_TYPE", 1}, "FX Distortion Type", FxChain::getDistortionTypeNames(), 0));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FX_DIST_DRIVE", 1}, "FX Distortion Drive",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.35f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FX_DIST_MIX", 1}, "FX Distortion Mix",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.5f));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"FX_CHORUS_ENABLE", 1}, "FX Chorus Enable", false));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FX_CHORUS_RATE", 1}, "FX Chorus Rate",
        juce::NormalisableRange<float>(0.05f, 8.0f, 0.01f, 0.45f), 0.8f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FX_CHORUS_DEPTH", 1}, "FX Chorus Depth",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.35f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FX_CHORUS_MIX", 1}, "FX Chorus Mix",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.35f));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"FX_DELAY_ENABLE", 1}, "FX Delay Enable", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"FX_DELAY_SYNC", 1}, "FX Delay Sync", true));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"FX_DELAY_DIVISION", 1}, "FX Delay Division", lfoDivisions, 5));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FX_DELAY_TIME", 1}, "FX Delay Time",
        juce::NormalisableRange<float>(10.0f, 2000.0f, 1.0f, 0.45f), 350.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FX_DELAY_FEEDBACK", 1}, "FX Delay Feedback",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.38f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"FX_DELAY_PINGPONG", 1}, "FX Delay Ping-Pong", true));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FX_DELAY_MIX", 1}, "FX Delay Mix",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.28f));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"FX_REVERB_ENABLE", 1}, "FX Reverb Enable", false));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FX_REVERB_SIZE", 1}, "FX Reverb Size",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.55f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FX_REVERB_DAMP", 1}, "FX Reverb Damping",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.45f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FX_REVERB_WIDTH", 1}, "FX Reverb Width",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.85f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FX_REVERB_MIX", 1}, "FX Reverb Mix",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.25f));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"MASTER_LIMITER", 1}, "Master Soft Limiter", true));

    // --- V2.1 Append-Only Per-Filter Extensions (Separate Env / Drive / Fat / Keytrack / Vel for F1 & F2) ---
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER_FAT", 1}, "Filter 1 Fat",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER_VEL", 1}, "Filter 1 Velocity",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));

    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER2_ENV_DEPTH", 1}, "Filter 2 Env Depth",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER2_DRIVE", 1}, "Filter 2 Drive",
        juce::NormalisableRange<float>(0.0f, 24.0f, 0.01f, 0.65f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER2_FAT", 1}, "Filter 2 Fat",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER2_KEYTRACK", 1}, "Filter 2 Keytrack",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"FILTER2_VEL", 1}, "Filter 2 Velocity",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));

    // --- V2.2 Append-Only Extensions (Filter 1 Enable + GlitchStep Modulator Engine) ---
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"FILTER1_ENABLE", 1}, "Filter 1 Enable", true));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"GLITCH_ENABLE", 1}, "GlitchStep Enable", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"GLITCH_SYNC", 1}, "GlitchStep Sync", true));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"GLITCH_DIVISION", 1}, "GlitchStep Division", lfoDivisions, 6));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLITCH_RATE", 1}, "GlitchStep Rate",
        juce::NormalisableRange<float>(0.5f, 32.0f, 0.01f, 0.45f), 8.0f));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"GLITCH_GROOVE", 1}, "GlitchStep Groove", GlitchStepEngine::getGrooveNames(), 0));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"GLITCH_INTERVALS", 1}, "GlitchStep Intervals", GlitchStepEngine::getIntervalSetNames(), 0));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLITCH_CHOP", 1}, "GlitchStep Chop",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.45f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLITCH_GRAIN_MS", 1}, "GlitchStep Grain",
        juce::NormalisableRange<float>(15.0f, 140.0f, 0.1f, 0.5f), 48.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLITCH_GATE", 1}, "GlitchStep Gate",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.55f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLITCH_COMP", 1}, "GlitchStep Comp",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.60f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLITCH_REV_WET", 1}, "GlitchStep Reverb Wet",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.45f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLITCH_REV_AUTO", 1}, "GlitchStep Reverb Auto",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.75f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLITCH_MELODY", 1}, "GlitchStep Melody",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.40f));

    constexpr int legacyGlitchSteps = 8;
    const GlitchStepEngine::Params defaultGlitchParams;
    for (int step = 0; step < legacyGlitchSteps; ++step)
    {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{"GLITCH_STEP_" + juce::String(step), 1},
            "GlitchStep Step " + juce::String(step + 1),
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f),
            defaultGlitchParams.steps[(size_t) step]));
    }

    // --- V2.3 Append-Only GlitchFX Filter + Per-Step Effect Lanes (Chop / Filter / Reverb) ---
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLITCH_FILTER", 1}, "GlitchStep Filter",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.38f));

    for (int step = 0; step < legacyGlitchSteps; ++step)
    {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{"GLITCH_CHOP_STEP_" + juce::String(step), 1},
            "GlitchStep Chop Step " + juce::String(step + 1),
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f),
            defaultGlitchParams.chopSteps[(size_t) step]));
    }
    for (int step = 0; step < legacyGlitchSteps; ++step)
    {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{"GLITCH_FILT_STEP_" + juce::String(step), 1},
            "GlitchStep Filter Step " + juce::String(step + 1),
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f),
            defaultGlitchParams.filtSteps[(size_t) step]));
    }
    for (int step = 0; step < legacyGlitchSteps; ++step)
    {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{"GLITCH_REV_STEP_" + juce::String(step), 1},
            "GlitchStep Reverb Step " + juce::String(step + 1),
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f),
            defaultGlitchParams.revSteps[(size_t) step]));
    }

    // --- V2.4 Append-Only Extensions (GlitchFX Reverb Styles + Arpeggiator Engine) ---
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"GLITCH_REV_STYLE", 1}, "GlitchFX Reverb Style",
        GlitchStepEngine::getReverbStyleNames(), 0));

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"ARP_PROGRESSION", 1}, "Arp Progression",
        juce::StringArray{"Serial", "Round", "Leap", "Repeat"}, 0));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"ARP_RESTART", 1}, "Arp Restart",
        juce::StringArray{"Off", "3", "4", "5", "6", "7", "8", "10", "12", "16", "24", "32"}, 0));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"ARP_SWING", 1}, "Arp Swing",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"ARP_MULTIPLY", 1}, "Arp Clock Multiply",
        juce::NormalisableRange<float>(0.5f, 2.0f, 0.01f, 0.7f), 1.0f));

    // --- V2.5 Append-Only Extensions (16-Step GlitchFX Studio + Filter Modes + Reverse/Swing/Res/Decay) ---
    for (int step = legacyGlitchSteps; step < GlitchStepEngine::numSteps; ++step)
    {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{"GLITCH_STEP_" + juce::String(step), 1},
            "GlitchStep Step " + juce::String(step + 1),
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f),
            defaultGlitchParams.steps[(size_t) step]));
    }
    for (int step = legacyGlitchSteps; step < GlitchStepEngine::numSteps; ++step)
    {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{"GLITCH_CHOP_STEP_" + juce::String(step), 1},
            "GlitchStep Chop Step " + juce::String(step + 1),
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f),
            defaultGlitchParams.chopSteps[(size_t) step]));
    }
    for (int step = legacyGlitchSteps; step < GlitchStepEngine::numSteps; ++step)
    {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{"GLITCH_FILT_STEP_" + juce::String(step), 1},
            "GlitchStep Filter Step " + juce::String(step + 1),
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f),
            defaultGlitchParams.filtSteps[(size_t) step]));
    }
    for (int step = legacyGlitchSteps; step < GlitchStepEngine::numSteps; ++step)
    {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{"GLITCH_REV_STEP_" + juce::String(step), 1},
            "GlitchStep Reverb Step " + juce::String(step + 1),
            juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f),
            defaultGlitchParams.revSteps[(size_t) step]));
    }

    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"GLITCH_LENGTH", 1}, "GlitchFX Length",
        GlitchStepEngine::getLengthChoiceNames(), 3));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"GLITCH_FILT_MODE", 1}, "GlitchFX Filter Mode",
        GlitchStepEngine::getFilterModeNames(), 0));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLITCH_REVERSE", 1}, "GlitchFX Grain Reverse",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.35f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLITCH_SWING", 1}, "GlitchFX Swing",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.15f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLITCH_FILT_RES", 1}, "GlitchFX Filter Resonance",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.42f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"GLITCH_REV_DECAY", 1}, "GlitchFX Reverb Decay",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.55f));

    // --- V2.6 Append-Only Extensions (Microtuning & Voicecircuit Tuning Engine) ---
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"TUNING_MICRO_ENABLE", 1}, "Microtuning Enable", false));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"TUNING_SCALE", 1}, "Microtuning Scale",
        Microtuning::getScaleNames(), 0));
    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{"TUNING_TRANSPOSE", 1}, "Master Transpose", -24, 24, 0));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"TUNING_FINE", 1}, "Master Fine Tune",
        juce::NormalisableRange<float>(-100.0f, 100.0f, 0.1f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"TUNING_GLIDE2", 1}, "Glide 2 Offset",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"TUNING_GLIDE_MODE", 1}, "Glide Mode",
        juce::StringArray{"Time", "Rate"}, 0));

    // --- V2.7 Append-Only Extensions (Master Width, Delay/Reverb shaping, GlitchFX sequencer lanes) ---
    const auto addFloat = [&params](const juce::String& id, const juce::String& name,
                                    juce::NormalisableRange<float> range, float defaultValue)
    {
        params.push_back(std::make_unique<juce::AudioParameterFloat>(juce::ParameterID{id, 1}, name, range, defaultValue));
    };
    const juce::NormalisableRange<float> unitRange(0.0f, 1.0f, 0.001f);
    const juce::NormalisableRange<float> widthRange(0.0f, 2.0f, 0.001f);
    const juce::NormalisableRange<float> loCutRange(20.0f, 2000.0f, 1.0f, 0.35f);
    const juce::NormalisableRange<float> hiCutRange(500.0f, 20000.0f, 1.0f, 0.35f);
    const juce::NormalisableRange<float> preDelayRange(0.0f, 250.0f, 0.1f, 0.5f);

    addFloat("MASTER_WIDTH", "Master Stereo Width", widthRange, 1.0f);

    addFloat("FX_DELAY_STEREO", "FX Delay Stereo Offset", unitRange, 0.0f);
    addFloat("FX_DELAY_WIDE",   "FX Delay Width", widthRange, 1.0f);
    addFloat("FX_DELAY_DETUNE", "FX Delay Detune", unitRange, 0.0f);
    addFloat("FX_DELAY_LOCUT",  "FX Delay Low Cut", loCutRange, 20.0f);
    addFloat("FX_DELAY_HICUT",  "FX Delay High Cut", hiCutRange, 6000.0f);

    addFloat("FX_REVERB_PREDELAY", "FX Reverb Pre-Delay", preDelayRange, 0.0f);
    addFloat("FX_REVERB_LOCUT",    "FX Reverb Low Cut", loCutRange, 20.0f);
    addFloat("FX_REVERB_HICUT",    "FX Reverb High Cut", hiCutRange, 20000.0f);
    addFloat("FX_REVERB_MOD",      "FX Reverb Modulation", unitRange, 0.0f);
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"FX_REVERB_PINGPONG", 1}, "FX Reverb Ping-Pong", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"FX_REVERB_FREEZE", 1}, "FX Reverb Freeze", false));

    addFloat("GLITCH_MIX",          "GlitchFX Mix", unitRange, 1.0f);
    addFloat("GLITCH_ACCENT",       "GlitchFX Accent Amount", unitRange, 0.60f);
    addFloat("GLITCH_BEND",         "GlitchFX Bend Range", juce::NormalisableRange<float>(0.0f, 12.0f, 0.1f), 2.0f);
    addFloat("GLITCH_CRUSH",        "GlitchFX Crush", unitRange, 0.0f);
    addFloat("GLITCH_REV_PREDELAY", "GlitchFX Reverb Pre-Delay", preDelayRange, 0.0f);
    addFloat("GLITCH_REV_LOCUT",    "GlitchFX Reverb Low Cut", loCutRange, 20.0f);
    addFloat("GLITCH_REV_HICUT",    "GlitchFX Reverb High Cut", hiCutRange, 20000.0f);
    addFloat("GLITCH_REV_WIDTH",    "GlitchFX Reverb Width", widthRange, 1.0f);

    for (int lane = GlitchStepEngine::numFxLanes; lane < GlitchStepEngine::numLegacyLanes; ++lane)
    {
        const auto& info = GlitchStepEngine::getLaneInfo(lane);
        const auto laneName = juce::String(info.name).toLowerCase();
        for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
            addFloat(juce::String(info.paramPrefix) + juce::String(step),
                     "GlitchFX " + laneName.substring(0, 1).toUpperCase() + laneName.substring(1)
                         + " Step " + juce::String(step + 1),
                     juce::NormalisableRange<float>(info.minValue, info.maxValue, info.interval), 0.0f);
    }

    // --- V2.8 Append-Only Extensions (Envelope shapes, Filter mix, Distortion shaping, FX slot order) ---
    const juce::NormalisableRange<float> bipolarRange(-1.0f, 1.0f, 0.001f);
    const juce::StringArray envModes { "Digital", "Analog" };
    for (const auto& prefix : { juce::String("AMP"), juce::String("FILT"), juce::String("MOD") })
    {
        const auto label = prefix == "AMP" ? juce::String("Amp") : (prefix == "FILT" ? juce::String("Filter") : juce::String("Mod"));
        addFloat(prefix + "_ENV_CURVE", label + " Envelope Curve", bipolarRange, 0.0f);
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{prefix + "_ENV_MODE", 1}, label + " Envelope Mode", envModes, 0));
    }

    addFloat("FILTER_MIX", "Filter 1 / Filter 2 Mix", unitRange, 0.5f);

    addFloat("FX_DIST_TONE",   "FX Distortion Tone", unitRange, 1.0f);
    addFloat("FX_DIST_LOCUT",  "FX Distortion Low Cut", juce::NormalisableRange<float>(20.0f, 800.0f, 1.0f, 0.4f), 20.0f);
    addFloat("FX_DIST_BIAS",   "FX Distortion Bias", bipolarRange, 0.0f);
    addFloat("FX_DIST_OUTPUT", "FX Distortion Output", juce::NormalisableRange<float>(-24.0f, 12.0f, 0.1f), 0.0f);

    for (int slot = 0; slot < 4; ++slot)
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{"FX_SLOT_" + juce::String(slot + 1), 1},
            "FX Slot " + juce::String(slot + 1), FxChain::getRackNames(), slot));

    // --- V2.9 Append-Only Extensions (Envelope hold + per-segment curves, Mod Envelopes 2 & 3) ---
    const juce::NormalisableRange<float> envTimeRange(0.001f, 5.0f, 0.001f, 0.35f);
    const juce::NormalisableRange<float> holdRange(0.0f, 2.0f, 0.001f, 0.35f);
    struct EnvelopeSpec { const char* prefix; const char* label; bool isNew; };
    for (const auto& [prefix, label, isNew] : std::array<EnvelopeSpec, 5> {{
             { "AMP", "Amp", false }, { "FILT", "Filter", false }, { "MOD", "Mod", false },
             { "MOD2", "Mod 2", true }, { "MOD3", "Mod 3", true } }})
    {
        const juce::String p(prefix), l(label);
        if (isNew)
        {
            addFloat(p + "_ATTACK",  l + " Attack",  envTimeRange, 0.002f);
            addFloat(p + "_DECAY",   l + " Decay",   envTimeRange, 0.16f);
            addFloat(p + "_SUSTAIN", l + " Sustain", unitRange, 0.0f);
            addFloat(p + "_RELEASE", l + " Release", envTimeRange, 0.08f);
            addFloat(p + "_ENV_CURVE", l + " Envelope Curve", bipolarRange, 0.0f);
            params.push_back(std::make_unique<juce::AudioParameterChoice>(
                juce::ParameterID{p + "_ENV_MODE", 1}, l + " Envelope Mode", envModes, 0));
        }
        addFloat(p + "_HOLD", l + " Hold", holdRange, 0.0f);
        const juce::NormalisableRange<float> segCurveRange(-2.0f, 2.0f, 0.001f);
        addFloat(p + "_ENV_ACURVE", l + " Attack Curve",  segCurveRange, 0.0f);
        addFloat(p + "_ENV_DCURVE", l + " Decay Curve",   segCurveRange, 0.0f);
        addFloat(p + "_ENV_RCURVE", l + " Release Curve", segCurveRange, 0.0f);
    }

    // --- V3.0 Append-Only Extensions (FX-Seq gate modes / bypass / loop, pattern sequencer, macro keyframes) ---
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"GLITCH_GATE_MODE", 1}, "FX-Seq Gate Mode", GlitchStepEngine::getGateModeNames(), 0));
    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{"GLITCH_LOOP_START", 1}, "FX-Seq Loop Start", 0, GlitchStepEngine::numSteps - 1, 0));
    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{"GLITCH_LOOP_END", 1}, "FX-Seq Loop End", 0, GlitchStepEngine::numSteps, 0));
    for (int lane = 0; lane < GlitchStepEngine::numLegacyLanes; ++lane)
        params.push_back(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{"GLITCH_BYPASS_" + juce::String(lane), 1},
            "FX-Seq Bypass " + juce::String(GlitchStepEngine::getLaneInfo(lane).name), false));

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"ARPSEQ_ENABLE", 1}, "Pattern Sequencer Enable", false));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"ARPSEQ_LINK", 1}, "Pattern Uses FX-Seq Lanes", true));
    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{"ARPSEQ_STEPS", 1}, "Pattern Steps", 1, seqSteps, seqSteps));
    for (int step = 0; step < seqSteps; ++step)
    {
        addFloat("ARPSEQ_NOTE_" + juce::String(step), "Pattern Note " + juce::String(step + 1),
                 juce::NormalisableRange<float>(-24.0f, 24.0f, 1.0f), 0.0f);
        addFloat("ARPSEQ_LEN_" + juce::String(step), "Pattern Length " + juce::String(step + 1),
                 juce::NormalisableRange<float>(0.0f, 4.0f, 0.25f), 1.0f);
    }

    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"KEY_ENABLE", 1}, "Macro Automation Enable", false));
    for (int key = 0; key < MacroAutomation::numKeyframes; ++key)
    {
        const auto label = "Keyframe " + juce::String(key + 1);
        params.push_back(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{MacroAutomation::paramId(key, "ON"), 1}, label + " On", false));
        addFloat(MacroAutomation::paramId(key, "POS"), label + " Position", unitRange, 0.0f);
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{MacroAutomation::paramId(key, "MACRO"), 1}, label + " Macro",
            juce::StringArray{"Macro 1", "Macro 2", "Macro 3", "Macro 4"}, 0));
        addFloat(MacroAutomation::paramId(key, "VALUE"), label + " Value", unitRange, 0.5f);
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{MacroAutomation::paramId(key, "MODE"), 1}, label + " Mode",
            MacroAutomation::modeNames(), MacroAutomation::smooth));
    }

    // --- V3.1 Append-Only Extensions (granular cloud, gate feel, pattern step velocity) ---
    addFloat("GLITCH_GRAIN_PITCH",   "FX-Seq Grain Pitch", juce::NormalisableRange<float>(-12.0f, 12.0f, 1.0f), 0.0f);
    addFloat("GLITCH_GRAIN_SCATTER", "FX-Seq Grain Scatter", unitRange, 0.0f);
    addFloat("GLITCH_GRAIN_SPREAD",  "FX-Seq Grain Spread", unitRange, 0.0f);
    addFloat("GLITCH_GRAIN_DENSITY", "FX-Seq Grain Density", juce::NormalisableRange<float>(0.15f, 1.0f, 0.001f), 1.0f);
    addFloat("GLITCH_GATE_LEN",      "FX-Seq Gate Length", unitRange, 0.5f);
    addFloat("GLITCH_GATE_SMOOTH",   "FX-Seq Gate Smooth", unitRange, 0.3f);
    for (int step = 0; step < seqSteps; ++step)
        addFloat("ARPSEQ_VEL_" + juce::String(step), "Pattern Velocity " + juce::String(step + 1), unitRange, 0.8f);

    // --- V3.2 Append-Only Extensions (FX-Seq echo / response lane and stage order) ---
    addFloat("GLITCH_ECHO", "FX-Seq Echo Level", unitRange, 0.0f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"GLITCH_ECHO_TIME", 1}, "FX-Seq Echo Time", GlitchStepEngine::getEchoTimeNames(), 3));
    addFloat("GLITCH_ECHO_FB", "FX-Seq Echo Feedback", juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.35f);
    addFloat("GLITCH_ECHO_PITCH", "FX-Seq Echo Pitch", juce::NormalisableRange<float>(-12.0f, 12.0f, 1.0f), 0.0f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"GLITCH_CHAIN", 1}, "FX-Seq Signal Chain", GlitchStepEngine::getChainNames(), 0));
    for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
        addFloat("GLITCH_ECHO_STEP_" + juce::String(step), "FX-Seq Echo Step " + juce::String(step + 1),
                 juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f);
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"GLITCH_BYPASS_9", 1}, "FX-Seq Bypass ECHO", false));

    // --- V3.3 Append-Only Extensions (unison modes, signal routing, eight-slot FX rack with six more effects) ---
    addFloat("VOICE_UNISON_DETUNE", "Unison Detune", juce::NormalisableRange<float>(0.0f, 50.0f, 0.1f), 14.0f);
    addFloat("VOICE_UNISON_WIDTH",  "Unison Width", unitRange, 0.7f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"SIGNAL_ROUTING", 1}, "Signal Routing",
        juce::StringArray{"Filter > FX-Seq > FX Rack", "Drive > Filter > FX-Seq > FX Rack",
                          "Filter > Tone FX > FX-Seq > Delay + Reverb", "Filter > FX Rack + FX-Seq Parallel"}, 0));

    static constexpr std::array<int, 4> defaultLateSlots {
        FxChain::phaserFx, FxChain::compressorFx, FxChain::eqFx, FxChain::tremoloFx
    };
    for (int slot = 4; slot < FxChain::numSlots; ++slot)
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{"FX_SLOT_" + juce::String(slot + 1), 1},
            "FX Slot " + juce::String(slot + 1), FxChain::getRackNames(), defaultLateSlots[(size_t) (slot - 4)]));

    const auto addSwitch = [&params](const juce::String& id, const juce::String& name)
    {
        params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{id, 1}, name, false));
    };
    const juce::NormalisableRange<float> fxGainRange(-24.0f, 24.0f, 0.1f);
    const juce::NormalisableRange<float> feedbackRange(-1.0f, 1.0f, 0.001f);

    addSwitch("FX_PHASER_ENABLE", "FX Phaser Enable");
    addFloat("FX_PHASER_RATE",  "FX Phaser Rate", juce::NormalisableRange<float>(0.02f, 8.0f, 0.01f, 0.4f), 0.5f);
    addFloat("FX_PHASER_DEPTH", "FX Phaser Depth", unitRange, 0.6f);
    addFloat("FX_PHASER_FREQ",  "FX Phaser Frequency", juce::NormalisableRange<float>(200.0f, 6000.0f, 1.0f, 0.4f), 1000.0f);
    addFloat("FX_PHASER_FDBK",  "FX Phaser Feedback", feedbackRange, 0.4f);
    addFloat("FX_PHASER_MIX",   "FX Phaser Mix", unitRange, 0.5f);

    addSwitch("FX_FLANGER_ENABLE", "FX Flanger Enable");
    addFloat("FX_FLANGER_RATE",  "FX Flanger Rate", juce::NormalisableRange<float>(0.02f, 5.0f, 0.01f, 0.4f), 0.3f);
    addFloat("FX_FLANGER_DEPTH", "FX Flanger Depth", unitRange, 0.6f);
    addFloat("FX_FLANGER_FDBK",  "FX Flanger Feedback", feedbackRange, 0.5f);
    addFloat("FX_FLANGER_MIX",   "FX Flanger Mix", unitRange, 0.5f);

    addSwitch("FX_COMP_ENABLE", "FX Compressor Enable");
    addFloat("FX_COMP_THRESH",  "FX Compressor Threshold", juce::NormalisableRange<float>(-48.0f, 0.0f, 0.1f), -18.0f);
    addFloat("FX_COMP_RATIO",   "FX Compressor Ratio", juce::NormalisableRange<float>(1.0f, 20.0f, 0.1f, 0.5f), 4.0f);
    addFloat("FX_COMP_ATTACK",  "FX Compressor Attack", juce::NormalisableRange<float>(0.1f, 100.0f, 0.1f, 0.4f), 10.0f);
    addFloat("FX_COMP_RELEASE", "FX Compressor Release", juce::NormalisableRange<float>(10.0f, 1000.0f, 1.0f, 0.4f), 120.0f);
    addFloat("FX_COMP_MIX",     "FX Compressor Mix", unitRange, 1.0f);

    addSwitch("FX_EQ_ENABLE", "FX EQ Enable");
    const juce::NormalisableRange<float> eqGainRange(-18.0f, 18.0f, 0.1f);
    addFloat("FX_EQ_LOW",     "FX EQ Low", eqGainRange, 0.0f);
    addFloat("FX_EQ_MID",     "FX EQ Mid", eqGainRange, 0.0f);
    addFloat("FX_EQ_MIDFREQ", "FX EQ Mid Frequency", juce::NormalisableRange<float>(200.0f, 8000.0f, 1.0f, 0.4f), 1000.0f);
    addFloat("FX_EQ_HIGH",    "FX EQ High", eqGainRange, 0.0f);

    addSwitch("FX_CRUSH_ENABLE", "FX Bitcrusher Enable");
    addFloat("FX_CRUSH_BITS", "FX Bitcrusher Bits", juce::NormalisableRange<float>(2.0f, 16.0f, 0.1f), 8.0f);
    addFloat("FX_CRUSH_RATE", "FX Bitcrusher Downsample", unitRange, 0.3f);
    addFloat("FX_CRUSH_MIX",  "FX Bitcrusher Mix", unitRange, 1.0f);

    addSwitch("FX_TREM_ENABLE", "FX Tremolo Enable");
    addFloat("FX_TREM_RATE",   "FX Tremolo Rate", juce::NormalisableRange<float>(0.1f, 20.0f, 0.01f, 0.4f), 4.0f);
    addFloat("FX_TREM_DEPTH",  "FX Tremolo Depth", unitRange, 0.6f);
    addFloat("FX_TREM_STEREO", "FX Tremolo Stereo", unitRange, 0.0f);
    addFloat("FX_TREM_SHAPE",  "FX Tremolo Shape", unitRange, 0.0f);

    for (const auto* id : { "FX_CHORUS_GAIN", "FX_DELAY_GAIN", "FX_REVERB_GAIN", "FX_PHASER_GAIN", "FX_FLANGER_GAIN",
                            "FX_COMP_GAIN", "FX_EQ_GAIN", "FX_CRUSH_GAIN", "FX_TREM_GAIN" })
        addFloat(id, juce::String(id).replace("_", " ") + " dB", fxGainRange, 0.0f);

    // --- V3.4 Append-Only Extensions (Filter 2's own envelope) ---
    // LINK defaults to on, so every earlier patch keeps driving Filter 2 from the first filter envelope.
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"FILT2_ENV_LINK", 1}, "Filter 2 Envelope Link", true));
    addFloat("FILT2_ATTACK",  "Filter 2 Attack",  envTimeRange, 0.002f);
    addFloat("FILT2_HOLD",    "Filter 2 Hold",    holdRange, 0.0f);
    addFloat("FILT2_DECAY",   "Filter 2 Decay",   envTimeRange, 0.16f);
    addFloat("FILT2_SUSTAIN", "Filter 2 Sustain", unitRange, 0.0f);
    addFloat("FILT2_RELEASE", "Filter 2 Release", envTimeRange, 0.08f);
    addFloat("FILT2_ENV_CURVE",  "Filter 2 Envelope Curve", bipolarRange, 0.0f);
    const juce::NormalisableRange<float> filt2SegCurveRange(-2.0f, 2.0f, 0.001f);
    addFloat("FILT2_ENV_ACURVE", "Filter 2 Attack Curve",   filt2SegCurveRange, 0.0f);
    addFloat("FILT2_ENV_DCURVE", "Filter 2 Decay Curve",    filt2SegCurveRange, 0.0f);
    addFloat("FILT2_ENV_RCURVE", "Filter 2 Release Curve",  filt2SegCurveRange, 0.0f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"FILT2_ENV_MODE", 1}, "Filter 2 Envelope Mode", envModes, 0));

    // --- V3.5 Append-Only Extensions (mod routes 9-16, FM ratio, Filter 2 polarity) ---
    for (int route = ModulationMatrix::secondBlockRouteCount; route < ModulationMatrix::routeCount; ++route)
    {
        const auto routeNumber = juce::String(route + 1);
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ModulationMatrix::sourceParameterIds[(size_t) route], 1},
            "Mod Route " + routeNumber + " Source", ModulationMatrix::sourceNames(), 0));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ModulationMatrix::destinationParameterIds[(size_t) route], 1},
            "Mod Route " + routeNumber + " Destination", ModulationMatrix::destinationNames(), 0));
        params.push_back(std::make_unique<juce::AudioParameterFloat>(
            juce::ParameterID{ModulationMatrix::amountParameterIds[(size_t) route], 1},
            "Mod Route " + routeNumber + " Amount",
            juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));
    }
    for (int osc = 1; osc <= 3; ++osc)
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{"OSC" + juce::String(osc) + "_FM_RATIO", 1}, "Osc " + juce::String(osc) + " FM Ratio",
            OscData::getFmRatioNames(), 0));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"FILTER2_INVERT", 1}, "Filter 2 Invert", false));

    // --- V3.6 Append-Only Extensions (step LFO: loop length, swing, steps 9-16) ---
    params.push_back(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID{"STEP_LFO_LENGTH", 1}, "Step LFO Length", 1, stepLfoMaxSteps, 8));
    addFloat("STEP_LFO_SWING", "Step LFO Swing", juce::NormalisableRange<float>(0.0f, 0.75f, 0.01f), 0.0f);
    for (int step = 8; step < stepLfoMaxSteps; ++step)
        addFloat("STEP_LFO_STEP_" + juce::String(step), "Step LFO Step " + juce::String(step + 1),
                 juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f);

    // --- V3.7 Append-Only Extensions (pattern sequencer accent / slide per step, filter output levels) ---
    for (int step = 0; step < seqSteps; ++step)
    {
        params.push_back(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{"ARPSEQ_ACC_" + juce::String(step), 1}, "Pattern Accent " + juce::String(step + 1), false));
        params.push_back(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{"ARPSEQ_SLIDE_" + juce::String(step), 1}, "Pattern Slide " + juce::String(step + 1), false));
    }
    addFloat("ARPSEQ_ACCENT", "Pattern Accent Amount", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.5f);
    // Drawn LFO shape (shape "Draw"): 32 points per LFO and how the line bends between them
    for (const auto* prefix : { "LFO", "LFO2" })
    {
        const juce::String p(prefix), l(p == "LFO" ? "LFO 1" : "LFO 2");
        for (int point = 0; point < LfoData::drawPoints; ++point)
            addFloat(p + "_DRAW_" + juce::String(point), l + " Draw Point " + juce::String(point + 1),
                     juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f),
                     1.0f - 2.0f * (float) point / (float) (LfoData::drawPoints - 1));
        addFloat(p + "_DRAW_CURVE", l + " Draw Curve", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.5f);
    }
    // FX rack: input gain for the distortion, and a filter as an eleventh effect type
    addFloat("FX_DIST_INPUT", "FX Distortion Input Gain", juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f), 0.0f);
    params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"FX_FILTER_ENABLE", 1}, "FX Filter Enable", false));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"FX_FILTER_TYPE", 1}, "FX Filter Type", FxChain::getFilterTypeNames(), 0));
    addFloat("FX_FILTER_CUTOFF", "FX Filter Cutoff", juce::NormalisableRange<float>(20.0f, 20000.0f, 1.0f, 0.25f), 2000.0f);
    addFloat("FX_FILTER_RES",    "FX Filter Resonance", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.2f);
    addFloat("FX_FILTER_MIX",    "FX Filter Mix", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f);
    addFloat("FX_FILTER_GAIN",   "FX Filter Gain", juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f), 0.0f);
    // FX-Sequencer TIME lane: repeat counts, how often a step repeats, and the level curve of the repeats
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"GLITCH_TIME_SET", 1}, "FX-Seq Time Repeats", GlitchStepEngine::getTimeSetNames(), 0));
    addFloat("GLITCH_TIME_CHANCE", "FX-Seq Time Chance", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f);
    addFloat("GLITCH_TIME_SHAPE", "FX-Seq Time Shape", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f);
    {
        const juce::NormalisableRange<float> levelRange(-24.0f, 12.0f, 0.1f);
        addFloat("FILTER1_LEVEL", "Filter 1 Level", levelRange, 0.0f);
        addFloat("FILTER2_LEVEL", "Filter 2 Level", levelRange, 0.0f);
    }

    // --- V3.9 Append-Only Extensions (the pattern sequencer's own ON) ---
    // ARPSEQ_ENABLE used to pick ARP or SEQ under the one ARP_ENABLE switch. It is only read when a
    // state from before this block loads (PresetManager turns "arp on + sequencer mode" into ARPSEQ_ON).
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"ARPSEQ_ON", 1}, "Pattern Sequencer On", false));

    // --- V3.8 Append-Only Extensions (FX rack bank B: a second instance of every effect) ---
    // Every FX_ parameter gets an FX2_ twin with the same range and default; the slot order stays shared.
    const auto addBankBTwins = [&params](size_t first)
    {
        const size_t existing = params.size();
        for (size_t index = first; index < existing; ++index)
        {
            auto* source = params[index].get();
            const auto id = source->paramID;
            if (! id.startsWith("FX_") || id.startsWith("FX_SLOT_"))
                continue;

            const juce::ParameterID twinId { "FX2_" + id.substring(3), 1 };
            const auto twinName = source->name.startsWith("FX ") ? "FX 2 " + source->name.substring(3) : source->name + " 2";
            const float defaultValue = source->convertFrom0to1(source->getDefaultValue());
            if (auto* asFloat = dynamic_cast<juce::AudioParameterFloat*>(source))
                params.push_back(std::make_unique<juce::AudioParameterFloat>(twinId, twinName, asFloat->range, defaultValue));
            else if (auto* asChoice = dynamic_cast<juce::AudioParameterChoice*>(source))
                params.push_back(std::make_unique<juce::AudioParameterChoice>(twinId, twinName, asChoice->choices, juce::roundToInt(defaultValue)));
            else if (auto* asInt = dynamic_cast<juce::AudioParameterInt*>(source))
                params.push_back(std::make_unique<juce::AudioParameterInt>(twinId, twinName, asInt->getRange().getStart(),
                                                                          asInt->getRange().getEnd(), juce::roundToInt(defaultValue)));
            else if (dynamic_cast<juce::AudioParameterBool*>(source) != nullptr)
                params.push_back(std::make_unique<juce::AudioParameterBool>(twinId, twinName,
                                                                           ! id.endsWith("_ENABLE") && defaultValue >= 0.5f));
        }
    };
    addBankBTwins(0);

    // --- V3.10 Append-Only Extensions (rack filter: slope, drive, fat; chorus: modes and shaping) ---
    {
        const size_t first = params.size();
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{"FX_FILTER_SLOPE", 1}, "FX Filter Slope", MultiFilter::getSlopeNames(), 0));
        addFloat("FX_FILTER_DRIVE", "FX Filter Drive", juce::NormalisableRange<float>(0.0f, 24.0f, 0.1f), 0.0f);
        addFloat("FX_FILTER_FAT",   "FX Filter Fat",   juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f);
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{"FX_CHORUS_MODE", 1}, "FX Chorus Mode", FxChain::getChorusModeNames(), 0));
        addFloat("FX_CHORUS_DELAY",  "FX Chorus Delay",    juce::NormalisableRange<float>(1.0f, 30.0f, 0.1f, 0.5f), 7.0f);
        addFloat("FX_CHORUS_FDBK",   "FX Chorus Feedback", juce::NormalisableRange<float>(-1.1f, 1.1f, 0.01f), 0.15f);
        addFloat("FX_CHORUS_SPREAD", "FX Chorus Spread",   juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f);
        addFloat("FX_CHORUS_LOCUT",  "FX Chorus Low Cut",  juce::NormalisableRange<float>(20.0f, 2000.0f, 1.0f, 0.35f), 20.0f);
        addFloat("FX_CHORUS_HICUT",  "FX Chorus High Cut", juce::NormalisableRange<float>(500.0f, 20000.0f, 1.0f, 0.35f), 20000.0f);
        addBankBTwins(first);
    }

    // --- V3.11 Append-Only Extensions (tempo sync for the modulated effects, right delay time, bass mono) ---
    {
        const size_t first = params.size();
        const auto divisions = MusicalTime::getChoiceNames();
        for (const auto& [prefix, name] : { std::pair<const char*, const char*> { "FX_CHORUS", "FX Chorus" }, { "FX_PHASER", "FX Phaser" },
                                            { "FX_FLANGER", "FX Flanger" }, { "FX_TREM", "FX Tremolo" } })
        {
            params.push_back(std::make_unique<juce::AudioParameterBool>(
                juce::ParameterID{juce::String(prefix) + "_SYNC", 1}, juce::String(name) + " Sync", false));
            params.push_back(std::make_unique<juce::AudioParameterChoice>(
                juce::ParameterID{juce::String(prefix) + "_DIVISION", 1}, juce::String(name) + " Division", divisions, 4));
        }
        params.push_back(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{"FX_DELAY_LINK", 1}, "FX Delay Link Left / Right", true));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{"FX_DELAY_DIVISION_R", 1}, "FX Delay Division Right", divisions, 5));
        addFloat("FX_DELAY_TIME_R", "FX Delay Time Right", juce::NormalisableRange<float>(10.0f, 2000.0f, 1.0f, 0.45f), 350.0f);
        addBankBTwins(first);

        params.push_back(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{"MASTER_BASS_MONO", 1}, "Bass Mono", false));
        addFloat("MASTER_BASS_MONO_FREQ", "Bass Mono Frequency", juce::NormalisableRange<float>(40.0f, 400.0f, 1.0f, 0.5f), 120.0f);
    }

    // --- V3.13 Append-Only Extensions (delay: modes, smear, shimmer, loop filter) ---
    // (declared in front of V3.12 in the source; the parameters are still created after it, see below)
    const auto addDelayModeParameters = [&]
    {
        const size_t first = params.size();
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{"FX_DELAY_MODE", 1}, "FX Delay Mode", FxChain::getDelayModeNames(), 0));
        addFloat("FX_DELAY_SMEAR",   "FX Delay Smear",   juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f);
        addFloat("FX_DELAY_SHIMMER", "FX Delay Shimmer", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f);
        addFloat("FX_DELAY_FILTER",  "FX Delay Filter Cutoff", juce::NormalisableRange<float>(80.0f, 12000.0f, 1.0f, 0.3f), 1200.0f);
        addFloat("FX_DELAY_RES",     "FX Delay Filter Resonance", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.4f);
        addBankBTwins(first);
    };

    // --- V3.12 Append-Only Extensions (chorus: channel offset, smear, detune) ---
    {
        const size_t first = params.size();
        addFloat("FX_CHORUS_OFFSET", "FX Chorus L/R Offset", juce::NormalisableRange<float>(-20.0f, 20.0f, 0.1f), 0.0f);
        addFloat("FX_CHORUS_SMEAR",  "FX Chorus Smear",      juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f);
        addFloat("FX_CHORUS_DETUNE", "FX Chorus Detune",     juce::NormalisableRange<float>(0.0f, 50.0f, 0.1f), 0.0f);
        addBankBTwins(first);
    }
    addDelayModeParameters();

    // --- V3.14 (modulation route polarity) ---
    // "Source" (the default) keeps each route's old behaviour; UNI / BI are set per route from MAP or the matrix
    for (int route = 0; route < ModulationMatrix::routeCount; ++route)
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{ModulationMatrix::polarityParameterIds[(size_t) route], 1},
            "Mod Route " + juce::String(route + 1) + " Polarity", ModulationMatrix::routePolarityNames(), 0));

    // --- V3.15 (envelope bypass / invert) ---
    for (const auto& [id, name] : { std::pair<const char*, const char*> { "FILT_ENV_BYPASS", "Filter Envelope Bypass" },
                                    { "FILT2_ENV_BYPASS", "Filter 2 Envelope Bypass" },
                                    { "MOD_ENV_BYPASS", "Mod Envelope Bypass" },
                                    { "MOD2_ENV_BYPASS", "Mod 2 Envelope Bypass" },
                                    { "MOD3_ENV_BYPASS", "Mod 3 Envelope Bypass" },
                                    { "MOD_ENV_INVERT", "Mod Envelope Invert" },
                                    { "MOD2_ENV_INVERT", "Mod 2 Envelope Invert" },
                                    { "MOD3_ENV_INVERT", "Mod 3 Envelope Invert" } })
        params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{id, 1}, name, false));

    // --- V3.16 (FX-Seq rack lanes) ---
    // Up to four user effect rows in the FX-Sequencer: the rack effect each one runs (0 = none), its wet
    // amount per step (same step count and naming as the built-in lanes) and its bypass, which continues
    // the GLITCH_BYPASS_<lane> numbering after the ECHO lane.
    for (int row = 0; row < GlitchStepEngine::numUserRows; ++row)
    {
        const int lane = GlitchStepEngine::firstUserLane + row;
        const auto rowName = "FX Row " + juce::String(row + 1);
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{GlitchStepEngine::getUserRowTypeId(row), 1}, "FX-Seq " + rowName + " Effect",
            GlitchStepEngine::getUserRowTypeNames(), 0));
        for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
            addFloat(juce::String(GlitchStepEngine::getLaneInfo(lane).paramPrefix) + juce::String(step),
                     "FX-Seq " + rowName + " Step " + juce::String(step + 1),
                     juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f);
        params.push_back(std::make_unique<juce::AudioParameterBool>(
            juce::ParameterID{"GLITCH_BYPASS_" + juce::String(lane), 1}, "FX-Seq Bypass " + rowName, false));
    }

    // --- V3.17 (8 new shared creative FX for both FX Rack & FX-SEQ) ---
    {
        const size_t first = params.size();
        const auto gainRange = juce::NormalisableRange<float>(-24.0f, 24.0f, 0.1f);

        // 1. Tape / Vinyl
        params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"FX_TAPE_ENABLE", 1}, "FX Tape Enable", false));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"FX_TAPE_MODE", 1}, "FX Tape Mode", FxChain::getTapeStopModeNames(), 0));
        addFloat("FX_TAPE_SPEED",   "FX Tape Speed",   juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.45f);
        addFloat("FX_TAPE_CURVE",   "FX Tape Curve",   juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.50f);
        addFloat("FX_TAPE_FLUTTER", "FX Tape Flutter", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.20f);
        addFloat("FX_TAPE_MIX",     "FX Tape Mix",     juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.00f);
        addFloat("FX_TAPE_GAIN",    "FX Tape Gain",    gainRange, 0.0f);

        // 2. Stutter
        params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"FX_STUTTER_ENABLE", 1}, "FX Stutter Enable", false));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"FX_STUTTER_MODE", 1}, "FX Stutter Mode", FxChain::getStutterModeNames(), 0));
        addFloat("FX_STUTTER_RATE",  "FX Stutter Rate",     juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.50f);
        addFloat("FX_STUTTER_GATE",  "FX Stutter Gate",     juce::NormalisableRange<float>(0.1f, 1.0f, 0.01f), 0.85f);
        addFloat("FX_STUTTER_PITCH", "FX Stutter Pitch",    juce::NormalisableRange<float>(-12.0f, 12.0f, 0.5f), 0.0f);
        addFloat("FX_STUTTER_FDBK",  "FX Stutter Feedback", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.35f);
        addFloat("FX_STUTTER_MIX",   "FX Stutter Mix",      juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.00f);
        addFloat("FX_STUTTER_GAIN",  "FX Stutter Gain",     gainRange, 0.0f);

        // 3. Grain
        params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"FX_GRAIN_ENABLE", 1}, "FX Grain Enable", false));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"FX_GRAIN_MODE", 1}, "FX Grain Mode", FxChain::getGranularModeNames(), 0));
        addFloat("FX_GRAIN_SIZE",    "FX Grain Size",     juce::NormalisableRange<float>(15.0f, 280.0f, 1.0f, 0.6f), 65.0f);
        addFloat("FX_GRAIN_DENSITY", "FX Grain Density",  juce::NormalisableRange<float>(0.15f, 1.0f, 0.01f), 0.70f);
        addFloat("FX_GRAIN_PITCH",   "FX Grain Pitch",    juce::NormalisableRange<float>(-24.0f, 24.0f, 1.0f), 0.0f);
        addFloat("FX_GRAIN_SCATTER", "FX Grain Scatter",  juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.35f);
        addFloat("FX_GRAIN_FDBK",    "FX Grain Feedback", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.30f);
        addFloat("FX_GRAIN_SPREAD",  "FX Grain Spread",   juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.60f);
        addFloat("FX_GRAIN_MIX",     "FX Grain Mix",      juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.50f);
        addFloat("FX_GRAIN_GAIN",    "FX Grain Gain",     gainRange, 0.0f);

        // 4. Ring / Freq Mod
        params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"FX_RING_ENABLE", 1}, "FX Ring Enable", false));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"FX_RING_MODE", 1}, "FX Ring Mode", FxChain::getRingModModeNames(), 0));
        addFloat("FX_RING_FREQ",   "FX Ring Freq",   juce::NormalisableRange<float>(10.0f, 4000.0f, 0.5f, 0.35f), 220.0f);
        addFloat("FX_RING_SPREAD", "FX Ring Spread", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.25f);
        addFloat("FX_RING_DRIVE",  "FX Ring Drive",  juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.30f);
        addFloat("FX_RING_TONE",   "FX Ring Tone",   juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.75f);
        addFloat("FX_RING_MIX",    "FX Ring Mix",    juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.50f);
        addFloat("FX_RING_GAIN",   "FX Ring Gain",   gainRange, 0.0f);

        // 5. Metallizer / Resonator
        params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"FX_RES_ENABLE", 1}, "FX Metallizer Enable", false));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"FX_RES_MODE", 1}, "FX Metallizer Mode", FxChain::getResonatorModeNames(), 0));
        addFloat("FX_RES_PITCH",  "FX Metallizer Pitch",  juce::NormalisableRange<float>(40.0f, 2000.0f, 0.5f, 0.35f), 180.0f);
        addFloat("FX_RES_DECAY",  "FX Metallizer Decay",  juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.72f);
        addFloat("FX_RES_DAMP",   "FX Metallizer Damp",   juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.35f);
        addFloat("FX_RES_SPREAD", "FX Metallizer Spread", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.30f);
        addFloat("FX_RES_MIX",    "FX Metallizer Mix",    juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.50f);
        addFloat("FX_RES_GAIN",   "FX Metallizer Gain",   gainRange, 0.0f);

        // 6. Pitch / Micro
        params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"FX_PITCH_ENABLE", 1}, "FX Pitch Enable", false));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"FX_PITCH_MODE", 1}, "FX Pitch Mode", FxChain::getPitchModeNames(), 0));
        addFloat("FX_PITCH_SEMI",  "FX Pitch Semitones", juce::NormalisableRange<float>(-24.0f, 24.0f, 1.0f), 0.0f);
        addFloat("FX_PITCH_FINE",  "FX Pitch Fine",      juce::NormalisableRange<float>(-50.0f, 50.0f, 0.5f), 15.0f);
        addFloat("FX_PITCH_DELAY", "FX Pitch Delay",     juce::NormalisableRange<float>(8.0f, 120.0f, 0.5f), 22.0f);
        addFloat("FX_PITCH_FDBK",  "FX Pitch Feedback",  juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.0f);
        addFloat("FX_PITCH_MIX",   "FX Pitch Mix",       juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.50f);
        addFloat("FX_PITCH_GAIN",  "FX Pitch Gain",      gainRange, 0.0f);

        // 7. Transient Isolator
        params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"FX_TRANS_ENABLE", 1}, "FX Transient Enable", false));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"FX_TRANS_MODE", 1}, "FX Transient Mode", FxChain::getTransientModeNames(), 0));
        addFloat("FX_TRANS_ATTACK",  "FX Transient Attack",  juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.35f);
        addFloat("FX_TRANS_SUSTAIN", "FX Transient Sustain", juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.0f);
        addFloat("FX_TRANS_SENS",    "FX Transient Sens",    juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.50f);
        addFloat("FX_TRANS_DRIVE",   "FX Transient Drive",   juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.15f);
        addFloat("FX_TRANS_MIX",     "FX Transient Mix",     juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.00f);
        addFloat("FX_TRANS_GAIN",    "FX Transient Gain",    gainRange, 0.0f);

        // 8. Formant / Auto-Wah
        params.push_back(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"FX_FORMANT_ENABLE", 1}, "FX Formant Enable", false));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"FX_FORMANT_MODE", 1}, "FX Formant Mode", FxChain::getFormantModeNames(), 0));
        addFloat("FX_FORMANT_VOWEL", "FX Formant Vowel", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.35f);
        addFloat("FX_FORMANT_SHIFT", "FX Formant Shift", juce::NormalisableRange<float>(-12.0f, 12.0f, 0.5f), 0.0f);
        addFloat("FX_FORMANT_RES",   "FX Formant Res",   juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.65f);
        addFloat("FX_FORMANT_ENV",   "FX Formant Env",   juce::NormalisableRange<float>(-1.0f, 1.0f, 0.01f), 0.35f);
        addFloat("FX_FORMANT_MIX",   "FX Formant Mix",   juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.75f);
        addFloat("FX_FORMANT_GAIN",  "FX Formant Gain",  gainRange, 0.0f);

        addBankBTwins(first);
    }

    params.push_back(std::make_unique<juce::AudioParameterInt>(juce::ParameterID{"GLITCH_CHAIN_ORDER", 2},
        "FX-Seq Stage Order", 0, GlitchStepEngine::numChainOrders - 1, 0));

    // --- V3.18 (Modulator master output depth: 0..100%, defaults to 100% for backward compatibility) ---
    addFloat("LFO_MOD_DEPTH",      "LFO 1 Depth",    juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f);
    addFloat("LFO2_MOD_DEPTH",     "LFO 2 Depth",    juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f);
    addFloat("STEP_LFO_MOD_DEPTH", "Step LFO Depth", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f);

    // --- V3.19 (FX-Seq start mode and density; the defaults keep the earlier behaviour) ---
    params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"GLITCH_TRIG_MODE", 1},
        "FX-Seq Trigger Mode", GlitchStepEngine::getTrigModeNames(), 0));
    addFloat("GLITCH_DENSITY", "FX-Seq Density", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f);

    // --- V3.20 (bar meters: the pattern restarts on every bar line; Off keeps the earlier behaviour) ---
    params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"GLITCH_METER", 1},
        "FX-Seq Meter", BarMeter::getNames(), BarMeter::off));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"ARP_METER", 1},
        "Arp / Seq Meter", BarMeter::getNames(), BarMeter::off));

    // --- V3.21 (master pitch: continuous, automatable and a matrix destination; 0 keeps the earlier pitch) ---
    addFloat("MASTER_PITCH", "Master Pitch",
             juce::NormalisableRange<float>(-ModulationMatrix::masterPitchRangeSemitones,
                                            ModulationMatrix::masterPitchRangeSemitones, 0.01f), 0.0f);

    // --- V3.22 (ARP and SEQ can run together, each with its own note value; "As ARP" keeps the earlier shared one) ---
    params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"ARPSEQ_DIVISION", 1},
        "Pattern Sequencer Division", getSeqDivisionNames(), 0));

    // --- V3.23 (FX-Seq SMOOTH: takes the hard cuts off the section; 0 is the earlier, choppy sound) ---
    addFloat("GLITCH_SOFT", "FX-Seq Smooth", juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 0.45f);

    // --- V3.24 (trance gate: a gate of its own beside the FX-Seq rows, with its own steps, grid and length; off by default) ---
    for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
        addFloat("GLITCH_TGATE_STEP_" + juce::String(step), "FX-Seq Trance Gate " + juce::String(step + 1),
                 juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f);
    params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"GLITCH_GATE_GRID", 1},
        "FX-Seq Gate Grid", GlitchStepEngine::getGateGridNames(), 0));
    {
        juce::StringArray counts;
        for (int n = 1; n <= GlitchStepEngine::numSteps; ++n)
            counts.add(juce::String(n) + (n == 1 ? " step" : " steps"));
        params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"GLITCH_GATE_STEPS", 1},
            "FX-Seq Gate Steps", counts, GlitchStepEngine::numSteps - 1));
    }

    // --- V3.25 (stereo L/R trance gate: independent right-channel step levels, default 1.0) ---
    for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
        addFloat("GLITCH_TGATE_STEP_R_" + juce::String(step), "FX-Seq Trance Gate R " + juce::String(step + 1),
                 juce::NormalisableRange<float>(0.0f, 1.0f, 0.01f), 1.0f);

    // --- V3.26 (dedicated FX-SEQ effect parameter bank FXS_: completely isolated from FX Rack Bank A & B) ---
    {
        const size_t existing = params.size();
        for (size_t index = 0; index < existing; ++index)
        {
            auto* source = params[index].get();
            const auto id = source->paramID;
            if (! id.startsWith("FX_") || id.startsWith("FX_SLOT_") || id.endsWith("_ENABLE"))
                continue;

            const juce::ParameterID seqId { "FXS_" + id.substring(3), 1 };
            const auto seqName = source->name.startsWith("FX ") ? "FX-Seq " + source->name.substring(3) : "FX-Seq " + source->name;
            const float defaultValue = source->convertFrom0to1(source->getDefaultValue());
            if (auto* asFloat = dynamic_cast<juce::AudioParameterFloat*>(source))
                params.push_back(std::make_unique<juce::AudioParameterFloat>(seqId, seqName, asFloat->range, defaultValue));
            else if (auto* asChoice = dynamic_cast<juce::AudioParameterChoice*>(source))
                params.push_back(std::make_unique<juce::AudioParameterChoice>(seqId, seqName, asChoice->choices, juce::roundToInt(defaultValue)));
            else if (auto* asInt = dynamic_cast<juce::AudioParameterInt*>(source))
                params.push_back(std::make_unique<juce::AudioParameterInt>(seqId, seqName, asInt->getRange().getStart(),
                                                                           asInt->getRange().getEnd(), juce::roundToInt(defaultValue)));
            else if (dynamic_cast<juce::AudioParameterBool*>(source) != nullptr)
                params.push_back(std::make_unique<juce::AudioParameterBool>(seqId, seqName, defaultValue >= 0.5f));
        }
    }

    // --- V3.27 (multi-bus Signal Flow routing: Bus A / Bus B Parallel / Post-Sum) ---
    {
        const juce::StringArray slotBusChoices { "Bus A", "Bus B", "Post" };
        for (int slot = 1; slot <= FxChain::numSlots; ++slot)
            params.push_back(std::make_unique<juce::AudioParameterChoice>(
                juce::ParameterID{"FX_SLOT_" + juce::String(slot) + "_BUS", 1},
                "FX Slot " + juce::String(slot) + " Bus", slotBusChoices, 0));

        const juce::StringArray seqBusChoices { "Auto", "Bus A", "Bus B", "Post" };
        params.push_back(std::make_unique<juce::AudioParameterChoice>(
            juce::ParameterID{"GLITCH_FLOW_BUS", 1}, "FX-Seq Flow Bus", seqBusChoices, 0));
        params.push_back(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{"GLITCH_FLOW_POS", 1}, "FX-Seq Flow Position", 0, FxChain::numSlots, 0));
    }

    // --- V3.28 (Chord Generator mode: works with live playing, ARP, and SEQ) ---
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"CHORD_ENABLE", 1}, "Chord Mode", false));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"CHORD_TYPE", 1}, "Chord Type", getChordTypeNames(), 1)); // default Minor

    // --- V3.29 (the pattern sequencer's own swing; until now SEQ and ARP shared ARP_SWING) ---
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"ARPSEQ_SWING", 1}, "Pattern Swing",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));

    // --- V3.30 (ARP and SEQ both on: Layer = two voices on their own clocks, as before;
    //            Follow SEQ = each SEQ step starts an arpeggio on its note, rests are silent) ---
    params.push_back(std::make_unique<juce::AudioParameterChoice>(
        juce::ParameterID{"ARPSEQ_COMBINE", 1}, "ARP + SEQ Mode", juce::StringArray{ "Layer", "Follow SEQ" }, 1));

    // --- V3.31 (the pattern sequencer's own gate; until now SEQ and ARP shared ARP_GATE) ---
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"ARPSEQ_GATE", 1}, "Pattern Gate",
        juce::NormalisableRange<float>(0.05f, 0.95f, 0.001f), 0.55f));

    // --- V3.32 (the pattern sequencer's own clock settings; until now it ran on the ARP's) ---
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"ARPSEQ_MULTIPLY", 1}, "Pattern Clock Multiply",
        juce::NormalisableRange<float>(0.5f, 2.0f, 0.01f, 0.7f), 1.0f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"ARPSEQ_SYNC", 1}, "Pattern Sync", true));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"ARPSEQ_RATE", 1}, "Pattern Rate",
        juce::NormalisableRange<float>(1.0f, 24.0f, 0.001f, 0.6f), 8.0f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID{"ARPSEQ_RETRIGGER", 1}, "Pattern Retrigger", true));
    params.push_back(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"ARPSEQ_METER", 1},
        "Pattern Meter", BarMeter::getNames(), BarMeter::off));

    return {params.begin(), params.end()};
}

void SkiftAudioProcessor::cacheFxBankBParameters()
{
    fxBankBParameters.clear();
    fxSeqBankParameters.clear();
    for (auto* parameter : getParameters())
    {
        if (auto* withId = dynamic_cast<juce::AudioProcessorParameterWithID*>(parameter); withId != nullptr)
        {
            if (withId->paramID.startsWith("FX2_"))
                fxBankBParameters.push_back({ withId->paramID.substring(4), apvts.getRawParameterValue(withId->paramID) });
            else if (withId->paramID.startsWith("FXS_"))
                fxSeqBankParameters.push_back({ withId->paramID.substring(4), apvts.getRawParameterValue(withId->paramID) });
        }
    }
    const auto byName = [] (const auto& a, const auto& b) { return std::strcmp(a.first.toRawUTF8(), b.first.toRawUTF8()) < 0; };
    std::sort(fxBankBParameters.begin(), fxBankBParameters.end(), byName);
    std::sort(fxSeqBankParameters.begin(), fxSeqBankParameters.end(), byName);
}

float SkiftAudioProcessor::fxBankBValue(const char* bankAId, float fallback) const noexcept
{
    // Anything that is not an effect's own parameter (slot order, master limiter) is shared with bank A
    if (std::strncmp(bankAId, "FX_", 3) != 0 || std::strncmp(bankAId, "FX_SLOT_", 8) == 0)
    {
        return parameterCache.get(bankAId, fallback);
    }

    // The ids are string literals, so their address finds the value straight away after the first read
    auto& cached = fxBankBCache[(size_t) (((juce::pointer_sized_uint) bankAId >> 2) * 2654435761u) % fxBankBCache.size()];
    if (cached.first == bankAId && cached.second != nullptr)
        return cached.second->load(std::memory_order_relaxed);

    const char* suffix = bankAId + 3;
    const auto found = std::lower_bound(fxBankBParameters.begin(), fxBankBParameters.end(), suffix,
                                        [] (const auto& entry, const char* key) { return std::strcmp(entry.first.toRawUTF8(), key) < 0; });
    if (found != fxBankBParameters.end() && found->second != nullptr && std::strcmp(found->first.toRawUTF8(), suffix) == 0)
    {
        cached = { bankAId, found->second };
        return found->second->load();
    }
    return fallback;
}

float SkiftAudioProcessor::fxSeqBankValue(const char* bankAId, float fallback) const noexcept
{
    if (std::strncmp(bankAId, "FX_", 3) != 0 || std::strncmp(bankAId, "FX_SLOT_", 8) == 0)
        return fallback;

    auto& cached = fxSeqBankCache[(size_t) (((juce::pointer_sized_uint) bankAId >> 2) * 2654435761u) % fxSeqBankCache.size()];
    if (cached.first == bankAId && cached.second != nullptr)
        return cached.second->load(std::memory_order_relaxed);

    const char* suffix = bankAId + 3;
    const auto found = std::lower_bound(fxSeqBankParameters.begin(), fxSeqBankParameters.end(), suffix,
                                        [] (const auto& entry, const char* key) { return std::strcmp(entry.first.toRawUTF8(), key) < 0; });
    if (found != fxSeqBankParameters.end() && found->second != nullptr && std::strcmp(found->first.toRawUTF8(), suffix) == 0)
    {
        cached = { bankAId, found->second };
        return found->second->load(std::memory_order_relaxed);
    }
    return fallback;
}

//==============================================================================
// This creates new instances of the plugin..

AudioProcessor *JUCE_CALLTYPE createPluginFilter()
{
    return new SkiftAudioProcessor();
}
