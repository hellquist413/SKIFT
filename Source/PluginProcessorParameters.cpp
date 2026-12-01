// SkiftAudioProcessor::createParams: every parameter, in host order (append-only, see docs/DECISIONS.md).

#include <cstring>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Data/Microtuning.h"
#include "Data/MultiFilter.h"
#include "Data/ArpDivisions.h"
#include "Data/ArpSeqPresets.h"
#include "Data/SeqScores.h"
#include "Data/ModulationMatrix.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>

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
