#pragma once

#include <JuceHeader.h>
#include <string_view>
#include <array>

namespace ModulationMatrix
{
constexpr int routeCount = 16;
constexpr int legacyRouteCount = 4;
constexpr int secondBlockRouteCount = 8;   // routes 5-8 sit mid-list in the parameter layout, 9-16 at its end
constexpr int macroCount = 4;

// Append-only Source enum so existing saved preset indices 0..10 remain identical!
enum class Source
{
    none = 0,
    lfo1,
    lfo2,
    stepLfo,
    modEnvelope,
    velocity,
    modWheel,
    macro1,
    macro2,
    macro3,
    macro4,
    ampEnvelope,
    filterEnvelope,
    modEnvelope2,
    modEnvelope3,
    filterEnvelope2,
    aftertouch,    // channel pressure or poly aftertouch, 0..1
    keyTrack,      // note number around middle C, -1..1 over five octaves each way
    random,        // a new value per note, -1..1
    pitchBend,     // MIDI pitch wheel, -1..+1
    count
};

// Destinations that offset a parameter's own value: a full amount moves the knob across its whole travel.
// Append-only, like the Destination enum they extend. The six envelopes (A/H/D/S/R each, in voice slot
// order) come first: every voice applies those to its own envelopes, the rest are read as parameters.
struct ParameterDestination
{
    const char* id;
    const char* name;
};

constexpr int envelopeParameterCount = 30;
constexpr int envelopeSegmentCount = 5;

inline constexpr std::array<ParameterDestination, 337> parameterDestinations {{
    { "AMP_ATTACK", "Amp Env Attack" },
    { "AMP_HOLD", "Amp Env Hold" },
    { "AMP_DECAY", "Amp Env Decay" },
    { "AMP_SUSTAIN", "Amp Env Sustain" },
    { "AMP_RELEASE", "Amp Env Release" },
    { "FILT_ATTACK", "Filter Env Attack" },
    { "FILT_HOLD", "Filter Env Hold" },
    { "FILT_DECAY", "Filter Env Decay" },
    { "FILT_SUSTAIN", "Filter Env Sustain" },
    { "FILT_RELEASE", "Filter Env Release" },
    { "MOD_ATTACK", "Mod Env Attack" },
    { "MOD_HOLD", "Mod Env Hold" },
    { "MOD_DECAY", "Mod Env Decay" },
    { "MOD_SUSTAIN", "Mod Env Sustain" },
    { "MOD_RELEASE", "Mod Env Release" },
    { "MOD2_ATTACK", "Mod Env 2 Attack" },
    { "MOD2_HOLD", "Mod Env 2 Hold" },
    { "MOD2_DECAY", "Mod Env 2 Decay" },
    { "MOD2_SUSTAIN", "Mod Env 2 Sustain" },
    { "MOD2_RELEASE", "Mod Env 2 Release" },
    { "MOD3_ATTACK", "Mod Env 3 Attack" },
    { "MOD3_HOLD", "Mod Env 3 Hold" },
    { "MOD3_DECAY", "Mod Env 3 Decay" },
    { "MOD3_SUSTAIN", "Mod Env 3 Sustain" },
    { "MOD3_RELEASE", "Mod Env 3 Release" },
    { "FILT2_ATTACK", "Filter Env 2 Attack" },
    { "FILT2_HOLD", "Filter Env 2 Hold" },
    { "FILT2_DECAY", "Filter Env 2 Decay" },
    { "FILT2_SUSTAIN", "Filter Env 2 Sustain" },
    { "FILT2_RELEASE", "Filter Env 2 Release" },
    { "FILTER_ENV_DEPTH", "Filter 1 Env Amt" },
    { "FILTER2_ENV_DEPTH", "Filter 2 Env Amt" },
    { "FILTER_KEYTRACK", "Filter 1 Key Track" },
    { "FILTER2_KEYTRACK", "Filter 2 Key Track" },
    { "FILTER_VEL", "Filter 1 Velocity" },
    { "FILTER2_VEL", "Filter 2 Velocity" },
    { "FILTER_MIX", "Filter Mix" },
    { "LFO_RATE", "LFO 1 Rate" },
    { "LFO2_RATE", "LFO 2 Rate" },
    { "STEP_LFO_RATE", "Step Rate" },
    { "STEP_LFO_SMOOTH", "Step Smooth" },
    { "STEP_LFO_SWING", "Step Swing" },
    { "GLIDE_TIME", "Glide Time" },
    { "VOICE_UNISON_DETUNE", "Unison Detune" },
    { "VOICE_UNISON_WIDTH", "Unison Width" },
    { "FX_DIST_DRIVE", "FX Dist Drive" },
    { "FX_DIST_TONE", "FX Dist Tone" },
    { "FX_DIST_LOCUT", "FX Dist Lo Cut" },
    { "FX_DIST_BIAS", "FX Dist Bias" },
    { "FX_DIST_OUTPUT", "FX Dist Output" },
    { "FX_CHORUS_RATE", "FX Chorus Rate" },
    { "FX_CHORUS_DEPTH", "FX Chorus Depth" },
    { "FX_DELAY_TIME", "FX Delay Time" },
    { "FX_DELAY_FEEDBACK", "FX Delay Feedback" },
    { "FX_DELAY_STEREO", "FX Delay Stereo" },
    { "FX_DELAY_WIDE", "FX Delay Wide" },
    { "FX_DELAY_DETUNE", "FX Delay Detune" },
    { "FX_DELAY_LOCUT", "FX Delay Lo Cut" },
    { "FX_DELAY_HICUT", "FX Delay Hi Cut" },
    { "FX_REVERB_SIZE", "FX Reverb Size" },
    { "FX_REVERB_DAMP", "FX Reverb Damp" },
    { "FX_REVERB_WIDTH", "FX Reverb Width" },
    { "FX_REVERB_PREDELAY", "FX Reverb Pre-Delay" },
    { "FX_REVERB_LOCUT", "FX Reverb Lo Cut" },
    { "FX_REVERB_HICUT", "FX Reverb Hi Cut" },
    { "FX_REVERB_MOD", "FX Reverb Mod" },
    { "FX_PHASER_RATE", "FX Phaser Rate" },
    { "FX_PHASER_DEPTH", "FX Phaser Depth" },
    { "FX_PHASER_FREQ", "FX Phaser Freq" },
    { "FX_PHASER_FDBK", "FX Phaser Feedback" },
    { "FX_PHASER_MIX", "FX Phaser Mix" },
    { "FX_FLANGER_RATE", "FX Flanger Rate" },
    { "FX_FLANGER_DEPTH", "FX Flanger Depth" },
    { "FX_FLANGER_FDBK", "FX Flanger Feedback" },
    { "FX_FLANGER_MIX", "FX Flanger Mix" },
    { "FX_COMP_THRESH", "FX Comp Threshold" },
    { "FX_COMP_RATIO", "FX Comp Ratio" },
    { "FX_COMP_ATTACK", "FX Comp Attack" },
    { "FX_COMP_RELEASE", "FX Comp Release" },
    { "FX_COMP_MIX", "FX Comp Mix" },
    { "FX_EQ_LOW", "FX EQ Low" },
    { "FX_EQ_MID", "FX EQ Mid" },
    { "FX_EQ_MIDFREQ", "FX EQ Mid Freq" },
    { "FX_EQ_HIGH", "FX EQ High" },
    { "FX_CRUSH_BITS", "FX Crush Bits" },
    { "FX_CRUSH_RATE", "FX Crush Rate" },
    { "FX_CRUSH_MIX", "FX Crush Mix" },
    { "FX_TREM_RATE", "FX Tremolo Rate" },
    { "FX_TREM_DEPTH", "FX Tremolo Depth" },
    { "FX_TREM_STEREO", "FX Tremolo Stereo" },
    { "FX_TREM_SHAPE", "FX Tremolo Shape" },
    { "FX_CHORUS_GAIN", "FX Chorus Gain" },
    { "FX_DELAY_GAIN", "FX Delay Gain" },
    { "FX_REVERB_GAIN", "FX Reverb Gain" },
    { "FX_PHASER_GAIN", "FX Phaser Gain" },
    { "FX_FLANGER_GAIN", "FX Flanger Gain" },
    { "FX_COMP_GAIN", "FX Comp Gain" },
    { "FX_EQ_GAIN", "FX EQ Gain" },
    { "FX_CRUSH_GAIN", "FX Crush Gain" },
    { "FX_TREM_GAIN", "FX Tremolo Gain" },
    { "GLITCH_MIX", "FX-Seq Mix" },
    { "GLITCH_CHOP", "FX-Seq Chop" },
    { "GLITCH_GRAIN_MS", "FX-Seq Grain" },
    { "GLITCH_GATE", "FX-Seq Gate" },
    { "GLITCH_FILTER", "FX-Seq Filter" },
    { "GLITCH_FILT_RES", "FX-Seq Filter Res" },
    { "GLITCH_CRUSH", "FX-Seq Crush" },
    { "GLITCH_REV_WET", "FX-Seq Reverb" },
    { "GLITCH_ECHO", "FX-Seq Echo" },
    { "GLITCH_ECHO_FB", "FX-Seq Echo Feedback" },
    { "GLITCH_ACCENT", "FX-Seq Accent" },
    { "GLITCH_BEND", "FX-Seq Bend" },
    { "FX_DIST_INPUT", "FX Dist Input" },
    { "FX_FILTER_CUTOFF", "FX Filter Cutoff" },
    { "FX_FILTER_RES", "FX Filter Res" },
    { "FX_FILTER_MIX", "FX Filter Mix" },
    { "FX_FILTER_GAIN", "FX Filter Gain" },
    { "FILTER1_LEVEL", "Filter 1 Level" },
    { "FILTER2_LEVEL", "Filter 2 Level" },
    { "GLITCH_TIME_CHANCE", "FX-Seq Time Chance" },
    { "GLITCH_TIME_SHAPE", "FX-Seq Time Shape" },
    { "LFO_DRAW_CURVE", "LFO 1 Draw Curve" },
    { "LFO2_DRAW_CURVE", "LFO 2 Draw Curve" },
    // Second instance of every rack effect (the FX2_ parameters)
    { "FX2_DIST_MIX", "FX Dist Mix 2" },
    { "FX2_CHORUS_MIX", "FX Chorus Mix 2" },
    { "FX2_DELAY_MIX", "FX Delay Mix 2" },
    { "FX2_REVERB_MIX", "FX Reverb Mix 2" },
    { "FX2_DIST_DRIVE", "FX Dist Drive 2" },
    { "FX2_DIST_TONE", "FX Dist Tone 2" },
    { "FX2_DIST_LOCUT", "FX Dist Lo Cut 2" },
    { "FX2_DIST_BIAS", "FX Dist Bias 2" },
    { "FX2_DIST_OUTPUT", "FX Dist Output 2" },
    { "FX2_CHORUS_RATE", "FX Chorus Rate 2" },
    { "FX2_CHORUS_DEPTH", "FX Chorus Depth 2" },
    { "FX2_DELAY_TIME", "FX Delay Time 2" },
    { "FX2_DELAY_FEEDBACK", "FX Delay Feedback 2" },
    { "FX2_DELAY_STEREO", "FX Delay Stereo 2" },
    { "FX2_DELAY_WIDE", "FX Delay Wide 2" },
    { "FX2_DELAY_DETUNE", "FX Delay Detune 2" },
    { "FX2_DELAY_LOCUT", "FX Delay Lo Cut 2" },
    { "FX2_DELAY_HICUT", "FX Delay Hi Cut 2" },
    { "FX2_REVERB_SIZE", "FX Reverb Size 2" },
    { "FX2_REVERB_DAMP", "FX Reverb Damp 2" },
    { "FX2_REVERB_WIDTH", "FX Reverb Width 2" },
    { "FX2_REVERB_PREDELAY", "FX Reverb Pre-Delay 2" },
    { "FX2_REVERB_LOCUT", "FX Reverb Lo Cut 2" },
    { "FX2_REVERB_HICUT", "FX Reverb Hi Cut 2" },
    { "FX2_REVERB_MOD", "FX Reverb Mod 2" },
    { "FX2_PHASER_RATE", "FX Phaser Rate 2" },
    { "FX2_PHASER_DEPTH", "FX Phaser Depth 2" },
    { "FX2_PHASER_FREQ", "FX Phaser Freq 2" },
    { "FX2_PHASER_FDBK", "FX Phaser Feedback 2" },
    { "FX2_PHASER_MIX", "FX Phaser Mix 2" },
    { "FX2_FLANGER_RATE", "FX Flanger Rate 2" },
    { "FX2_FLANGER_DEPTH", "FX Flanger Depth 2" },
    { "FX2_FLANGER_FDBK", "FX Flanger Feedback 2" },
    { "FX2_FLANGER_MIX", "FX Flanger Mix 2" },
    { "FX2_COMP_THRESH", "FX Comp Threshold 2" },
    { "FX2_COMP_RATIO", "FX Comp Ratio 2" },
    { "FX2_COMP_ATTACK", "FX Comp Attack 2" },
    { "FX2_COMP_RELEASE", "FX Comp Release 2" },
    { "FX2_COMP_MIX", "FX Comp Mix 2" },
    { "FX2_EQ_LOW", "FX EQ Low 2" },
    { "FX2_EQ_MID", "FX EQ Mid 2" },
    { "FX2_EQ_MIDFREQ", "FX EQ Mid Freq 2" },
    { "FX2_EQ_HIGH", "FX EQ High 2" },
    { "FX2_CRUSH_BITS", "FX Crush Bits 2" },
    { "FX2_CRUSH_RATE", "FX Crush Rate 2" },
    { "FX2_CRUSH_MIX", "FX Crush Mix 2" },
    { "FX2_TREM_RATE", "FX Tremolo Rate 2" },
    { "FX2_TREM_DEPTH", "FX Tremolo Depth 2" },
    { "FX2_TREM_STEREO", "FX Tremolo Stereo 2" },
    { "FX2_TREM_SHAPE", "FX Tremolo Shape 2" },
    { "FX2_CHORUS_GAIN", "FX Chorus Gain 2" },
    { "FX2_DELAY_GAIN", "FX Delay Gain 2" },
    { "FX2_REVERB_GAIN", "FX Reverb Gain 2" },
    { "FX2_PHASER_GAIN", "FX Phaser Gain 2" },
    { "FX2_FLANGER_GAIN", "FX Flanger Gain 2" },
    { "FX2_COMP_GAIN", "FX Comp Gain 2" },
    { "FX2_EQ_GAIN", "FX EQ Gain 2" },
    { "FX2_CRUSH_GAIN", "FX Crush Gain 2" },
    { "FX2_TREM_GAIN", "FX Tremolo Gain 2" },
    { "FX2_DIST_INPUT", "FX Dist Input 2" },
    { "FX2_FILTER_CUTOFF", "FX Filter Cutoff 2" },
    { "FX2_FILTER_RES", "FX Filter Res 2" },
    { "FX2_FILTER_MIX", "FX Filter Mix 2" },
    { "FX2_FILTER_GAIN", "FX Filter Gain 2" },
    // Rack filter drive / fat and the chorus shaping knobs, both instances
    { "FX_FILTER_DRIVE", "FX Filter Drive" },
    { "FX_FILTER_FAT", "FX Filter Fat" },
    { "FX_CHORUS_DELAY", "FX Chorus Delay" },
    { "FX_CHORUS_FDBK", "FX Chorus Feedback" },
    { "FX_CHORUS_SPREAD", "FX Chorus Spread" },
    { "FX_CHORUS_LOCUT", "FX Chorus Low Cut" },
    { "FX_CHORUS_HICUT", "FX Chorus High Cut" },
    { "FX2_FILTER_DRIVE", "FX Filter Drive 2" },
    { "FX2_FILTER_FAT", "FX Filter Fat 2" },
    { "FX2_CHORUS_DELAY", "FX Chorus Delay 2" },
    { "FX2_CHORUS_FDBK", "FX Chorus Feedback 2" },
    { "FX2_CHORUS_SPREAD", "FX Chorus Spread 2" },
    { "FX2_CHORUS_LOCUT", "FX Chorus Low Cut 2" },
    { "FX2_CHORUS_HICUT", "FX Chorus High Cut 2" },
    { "FX_DELAY_TIME_R", "FX Delay Time R" },
    { "FX2_DELAY_TIME_R", "FX Delay Time R 2" },
    { "MASTER_BASS_MONO_FREQ", "Bass Mono Freq" },
    { "FX_CHORUS_OFFSET", "FX Chorus Offset" },
    { "FX_CHORUS_SMEAR", "FX Chorus Smear" },
    { "FX_CHORUS_DETUNE", "FX Chorus Detune" },
    { "FX2_CHORUS_OFFSET", "FX Chorus Offset 2" },
    { "FX2_CHORUS_SMEAR", "FX Chorus Smear 2" },
    { "FX2_CHORUS_DETUNE", "FX Chorus Detune 2" },
    { "FX_DELAY_SMEAR", "FX Delay Smear" },
    { "FX_DELAY_SHIMMER", "FX Delay Shimmer" },
    { "FX_DELAY_FILTER", "FX Delay Filter" },
    { "FX_DELAY_RES", "FX Delay Filter Res" },
    { "FX2_DELAY_SMEAR", "FX Delay Smear 2" },
    { "FX2_DELAY_SHIMMER", "FX Delay Shimmer 2" },
    { "FX2_DELAY_FILTER", "FX Delay Filter 2" },
    { "FX2_DELAY_RES", "FX Delay Filter Res 2" },
    // Master pitch, applied per voice (a full amount moves it across its whole 96-semitone travel)
    { "MASTER_PITCH", "Master Pitch" },
    // The newer rack effects (both banks), so their knobs can be mapped like the others
    { "FX_FORMANT_VOWEL", "FX Formant Vowel" }, { "FX_FORMANT_SHIFT", "FX Formant Shift" }, { "FX_FORMANT_RES", "FX Formant Resonance" }, { "FX_FORMANT_ENV", "FX Formant Envelope" }, { "FX_FORMANT_MIX", "FX Formant Mix" }, { "FX_FORMANT_GAIN", "FX Formant Gain" },
    { "FX_GRAIN_SIZE", "FX Grain Size" }, { "FX_GRAIN_DENSITY", "FX Grain Density" }, { "FX_GRAIN_PITCH", "FX Grain Pitch" }, { "FX_GRAIN_SCATTER", "FX Grain Scatter" }, { "FX_GRAIN_FDBK", "FX Grain Feedback" }, { "FX_GRAIN_SPREAD", "FX Grain Spread" }, { "FX_GRAIN_MIX", "FX Grain Mix" }, { "FX_GRAIN_GAIN", "FX Grain Gain" },
    { "FX_PITCH_SEMI", "FX Pitch Semitones" }, { "FX_PITCH_FINE", "FX Pitch Fine" }, { "FX_PITCH_DELAY", "FX Pitch Delay" }, { "FX_PITCH_FDBK", "FX Pitch Feedback" }, { "FX_PITCH_MIX", "FX Pitch Mix" }, { "FX_PITCH_GAIN", "FX Pitch Gain" },
    { "FX_RES_PITCH", "FX Metallizer Pitch" }, { "FX_RES_DECAY", "FX Metallizer Decay" }, { "FX_RES_DAMP", "FX Metallizer Damp" }, { "FX_RES_SPREAD", "FX Metallizer Spread" }, { "FX_RES_MIX", "FX Metallizer Mix" }, { "FX_RES_GAIN", "FX Metallizer Gain" },
    { "FX_RING_FREQ", "FX Ring Mod Freq" }, { "FX_RING_SPREAD", "FX Ring Mod Spread" }, { "FX_RING_DRIVE", "FX Ring Mod Drive" }, { "FX_RING_TONE", "FX Ring Mod Tone" }, { "FX_RING_MIX", "FX Ring Mod Mix" }, { "FX_RING_GAIN", "FX Ring Mod Gain" },
    { "FX_STUTTER_RATE", "FX Stutter Rate" }, { "FX_STUTTER_GATE", "FX Stutter Gate" }, { "FX_STUTTER_PITCH", "FX Stutter Pitch" }, { "FX_STUTTER_FDBK", "FX Stutter Feedback" }, { "FX_STUTTER_MIX", "FX Stutter Mix" }, { "FX_STUTTER_GAIN", "FX Stutter Gain" },
    { "FX_TAPE_SPEED", "FX Tape Speed" }, { "FX_TAPE_CURVE", "FX Tape Curve" }, { "FX_TAPE_FLUTTER", "FX Tape Flutter" }, { "FX_TAPE_MIX", "FX Tape Mix" }, { "FX_TAPE_GAIN", "FX Tape Gain" },
    { "FX_TRANS_ATTACK", "FX Transient Attack" }, { "FX_TRANS_SUSTAIN", "FX Transient Sustain" }, { "FX_TRANS_SENS", "FX Transient Sensitivity" }, { "FX_TRANS_DRIVE", "FX Transient Drive" }, { "FX_TRANS_MIX", "FX Transient Mix" }, { "FX_TRANS_GAIN", "FX Transient Gain" },
    { "FX2_FORMANT_VOWEL", "FX Formant Vowel 2" }, { "FX2_FORMANT_SHIFT", "FX Formant Shift 2" }, { "FX2_FORMANT_RES", "FX Formant Resonance 2" }, { "FX2_FORMANT_ENV", "FX Formant Envelope 2" }, { "FX2_FORMANT_MIX", "FX Formant Mix 2" }, { "FX2_FORMANT_GAIN", "FX Formant Gain 2" },
    { "FX2_GRAIN_SIZE", "FX Grain Size 2" }, { "FX2_GRAIN_DENSITY", "FX Grain Density 2" }, { "FX2_GRAIN_PITCH", "FX Grain Pitch 2" }, { "FX2_GRAIN_SCATTER", "FX Grain Scatter 2" }, { "FX2_GRAIN_FDBK", "FX Grain Feedback 2" }, { "FX2_GRAIN_SPREAD", "FX Grain Spread 2" }, { "FX2_GRAIN_MIX", "FX Grain Mix 2" }, { "FX2_GRAIN_GAIN", "FX Grain Gain 2" },
    { "FX2_PITCH_SEMI", "FX Pitch Semitones 2" }, { "FX2_PITCH_FINE", "FX Pitch Fine 2" }, { "FX2_PITCH_DELAY", "FX Pitch Delay 2" }, { "FX2_PITCH_FDBK", "FX Pitch Feedback 2" }, { "FX2_PITCH_MIX", "FX Pitch Mix 2" }, { "FX2_PITCH_GAIN", "FX Pitch Gain 2" },
    { "FX2_RES_PITCH", "FX Metallizer Pitch 2" }, { "FX2_RES_DECAY", "FX Metallizer Decay 2" }, { "FX2_RES_DAMP", "FX Metallizer Damp 2" }, { "FX2_RES_SPREAD", "FX Metallizer Spread 2" }, { "FX2_RES_MIX", "FX Metallizer Mix 2" }, { "FX2_RES_GAIN", "FX Metallizer Gain 2" },
    { "FX2_RING_FREQ", "FX Ring Mod Freq 2" }, { "FX2_RING_SPREAD", "FX Ring Mod Spread 2" }, { "FX2_RING_DRIVE", "FX Ring Mod Drive 2" }, { "FX2_RING_TONE", "FX Ring Mod Tone 2" }, { "FX2_RING_MIX", "FX Ring Mod Mix 2" }, { "FX2_RING_GAIN", "FX Ring Mod Gain 2" },
    { "FX2_STUTTER_RATE", "FX Stutter Rate 2" }, { "FX2_STUTTER_GATE", "FX Stutter Gate 2" }, { "FX2_STUTTER_PITCH", "FX Stutter Pitch 2" }, { "FX2_STUTTER_FDBK", "FX Stutter Feedback 2" }, { "FX2_STUTTER_MIX", "FX Stutter Mix 2" }, { "FX2_STUTTER_GAIN", "FX Stutter Gain 2" },
    { "FX2_TAPE_SPEED", "FX Tape Speed 2" }, { "FX2_TAPE_CURVE", "FX Tape Curve 2" }, { "FX2_TAPE_FLUTTER", "FX Tape Flutter 2" }, { "FX2_TAPE_MIX", "FX Tape Mix 2" }, { "FX2_TAPE_GAIN", "FX Tape Gain 2" },
    { "FX2_TRANS_ATTACK", "FX Transient Attack 2" }, { "FX2_TRANS_SUSTAIN", "FX Transient Sustain 2" }, { "FX2_TRANS_SENS", "FX Transient Sensitivity 2" }, { "FX2_TRANS_DRIVE", "FX Transient Drive 2" }, { "FX2_TRANS_MIX", "FX Transient Mix 2" }, { "FX2_TRANS_GAIN", "FX Transient Gain 2" },
    // The rest of the FX-Sequencer's knobs
    { "GLITCH_RATE", "FX-Seq Rate" },
    { "GLITCH_DENSITY", "FX-Seq Density" },
    { "GLITCH_SOFT", "FX-Seq Smooth" },
    { "GLITCH_COMP", "FX-Seq Comp" },
    { "GLITCH_SWING", "FX-Seq Swing" },
    { "GLITCH_GATE_LEN", "FX-Seq Gate Length" },
    { "GLITCH_GATE_SMOOTH", "FX-Seq Gate Smooth" },
    { "GLITCH_REVERSE", "FX-Seq Grain Reverse" },
    { "GLITCH_GRAIN_PITCH", "FX-Seq Grain Pitch" },
    { "GLITCH_GRAIN_SCATTER", "FX-Seq Grain Scatter" },
    { "GLITCH_GRAIN_SPREAD", "FX-Seq Grain Spread" },
    { "GLITCH_GRAIN_DENSITY", "FX-Seq Grain Density" },
    { "GLITCH_REV_AUTO", "FX-Seq Reverb Auto" },
    { "GLITCH_REV_DECAY", "FX-Seq Reverb Decay" },
    { "GLITCH_REV_PREDELAY", "FX-Seq Reverb Pre-Delay" },
    { "GLITCH_REV_LOCUT", "FX-Seq Reverb Lo Cut" },
    { "GLITCH_REV_HICUT", "FX-Seq Reverb Hi Cut" },
    { "GLITCH_REV_WIDTH", "FX-Seq Reverb Width" },
    { "GLITCH_ECHO_PITCH", "FX-Seq Echo Pitch" },
    { "GLITCH_MELODY", "FX-Seq Melody" }
}};

constexpr int parameterDestinationCount = (int) parameterDestinations.size();

// Index of a parameter in parameterDestinations (a Destination is parameterFirst + index), -1 if absent
constexpr int parameterDestinationIndex(std::string_view parameterId) noexcept
{
    for (int index = 0; index < parameterDestinationCount; ++index)
        if (parameterId == parameterDestinations[(size_t) index].id)
            return index;
    return -1;
}

constexpr int masterPitchParameterIndex = parameterDestinationIndex("MASTER_PITCH");
static_assert(masterPitchParameterIndex >= 0);
constexpr float masterPitchRangeSemitones = 48.0f;   // MASTER_PITCH runs -48..+48 st

// Append-only Destination enum so existing saved preset indices 0..6 remain identical!
enum class Destination
{
    pitch = 0,
    filterCutoff,      // Legacy F1 + F2 Cutoffs
    pwm,
    amp,
    osc1Level,
    osc2Level,
    osc3Level,
    // Expanded destinations:
    filter1Cutoff,
    filter2Cutoff,
    filter1Res,
    filter2Res,
    filterDrive,
    osc1WtPos,
    osc2WtPos,
    osc3WtPos,
    osc1WtWarp,
    osc2WtWarp,
    osc3WtWarp,
    osc1Pitch,
    osc2Pitch,
    osc3Pitch,
    fxDistMix,
    fxChorusMix,
    fxDelayMix,
    fxReverbMix,
    masterPan,
    filter1Fat,
    filter2Drive,
    filter2Fat,
    // One destination per remaining oscillator knob, grouped by knob: index = first + knob * 3 + oscillator
    osc1Pwm, osc2Pwm, osc3Pwm,
    osc1FmFreq, osc2FmFreq, osc3FmFreq,
    osc1FmDepth, osc2FmDepth, osc3FmDepth,
    osc1Spread, osc2Spread, osc3Spread,
    osc1Detune, osc2Detune, osc3Detune,
    osc1Phase, osc2Phase, osc3Phase,
    osc1PhaseRandom, osc2PhaseRandom, osc3PhaseRandom,
    pitchWide,         // all oscillators, +/-24 st at full amount (D::pitch is +/-12)
    filterCutoffWide,  // both filters, +/-10 octaves at full amount (D::filterCutoff is +/-4)
    osc1Fine, osc2Fine, osc3Fine,   // +/-100 cents at full amount; the PITCH knobs own osc<n>Pitch
    parameterFirst,    // one destination per entry of parameterDestinations
    count = parameterFirst + parameterDestinationCount
};

inline constexpr std::array<const char*, macroCount> macroParameterIds {
    "MACRO_1", "MACRO_2", "MACRO_3", "MACRO_4"
};

inline constexpr std::array<const char*, routeCount> sourceParameterIds {
    "MOD_MATRIX_1_SOURCE", "MOD_MATRIX_2_SOURCE", "MOD_MATRIX_3_SOURCE", "MOD_MATRIX_4_SOURCE",
    "MOD_MATRIX_5_SOURCE", "MOD_MATRIX_6_SOURCE", "MOD_MATRIX_7_SOURCE", "MOD_MATRIX_8_SOURCE",
    "MOD_MATRIX_9_SOURCE", "MOD_MATRIX_10_SOURCE", "MOD_MATRIX_11_SOURCE", "MOD_MATRIX_12_SOURCE",
    "MOD_MATRIX_13_SOURCE", "MOD_MATRIX_14_SOURCE", "MOD_MATRIX_15_SOURCE", "MOD_MATRIX_16_SOURCE"
};

inline constexpr std::array<const char*, routeCount> destinationParameterIds {
    "MOD_MATRIX_1_DESTINATION", "MOD_MATRIX_2_DESTINATION",
    "MOD_MATRIX_3_DESTINATION", "MOD_MATRIX_4_DESTINATION",
    "MOD_MATRIX_5_DESTINATION", "MOD_MATRIX_6_DESTINATION",
    "MOD_MATRIX_7_DESTINATION", "MOD_MATRIX_8_DESTINATION",
    "MOD_MATRIX_9_DESTINATION", "MOD_MATRIX_10_DESTINATION",
    "MOD_MATRIX_11_DESTINATION", "MOD_MATRIX_12_DESTINATION",
    "MOD_MATRIX_13_DESTINATION", "MOD_MATRIX_14_DESTINATION",
    "MOD_MATRIX_15_DESTINATION", "MOD_MATRIX_16_DESTINATION"
};

inline constexpr std::array<const char*, routeCount> amountParameterIds {
    "MOD_MATRIX_1_AMOUNT", "MOD_MATRIX_2_AMOUNT", "MOD_MATRIX_3_AMOUNT", "MOD_MATRIX_4_AMOUNT",
    "MOD_MATRIX_5_AMOUNT", "MOD_MATRIX_6_AMOUNT", "MOD_MATRIX_7_AMOUNT", "MOD_MATRIX_8_AMOUNT",
    "MOD_MATRIX_9_AMOUNT", "MOD_MATRIX_10_AMOUNT", "MOD_MATRIX_11_AMOUNT", "MOD_MATRIX_12_AMOUNT",
    "MOD_MATRIX_13_AMOUNT", "MOD_MATRIX_14_AMOUNT", "MOD_MATRIX_15_AMOUNT", "MOD_MATRIX_16_AMOUNT"
};

inline juce::StringArray sourceNames()
{
    return {
        "None", "LFO 1", "LFO 2", "Step LFO", "Mod Env", "Velocity",
        "Mod Wheel", "Macro 1", "Macro 2", "Macro 3", "Macro 4",
        "Amp Env", "Filter Env", "Mod Env 2", "Mod Env 3",
        "Filter Env 2", "Aftertouch", "Key Track", "Random", "Pitch Bend"
    };
}

inline juce::StringArray destinationNames()
{
    juce::StringArray names {
        "All Osc Pitch", "F1 + F2 Cutoffs", "All Osc PWM", "Output Amp",
        "Osc 1 Level", "Osc 2 Level", "Osc 3 Level",
        "Filter 1 Cutoff", "Filter 2 Cutoff", "Filter 1 Res", "Filter 2 Res", "Filter 1 Drive",
        "Osc 1 WT Pos", "Osc 2 WT Pos", "Osc 3 WT Pos",
        "Osc 1 WT Warp", "Osc 2 WT Warp", "Osc 3 WT Warp",
        "Osc 1 Pitch", "Osc 2 Pitch", "Osc 3 Pitch",
        "FX Dist Mix", "FX Chorus Mix", "FX Delay Mix", "FX Reverb Mix", "Master Pan",
        "Filter 1 Fat", "Filter 2 Drive", "Filter 2 Fat",
        "Osc 1 PWM", "Osc 2 PWM", "Osc 3 PWM",
        "Osc 1 FM Freq", "Osc 2 FM Freq", "Osc 3 FM Freq",
        "Osc 1 FM Amt", "Osc 2 FM Amt", "Osc 3 FM Amt",
        "Osc 1 Spread", "Osc 2 Spread", "Osc 3 Spread",
        "Osc 1 Detune", "Osc 2 Detune", "Osc 3 Detune",
        "Osc 1 Phase", "Osc 2 Phase", "Osc 3 Phase",
        "Osc 1 Phase Rand", "Osc 2 Phase Rand", "Osc 3 Phase Rand",
        "All Osc Pitch 2 Oct", "F1 + F2 Cutoffs 10 Oct",
        "Osc 1 Fine", "Osc 2 Fine", "Osc 3 Fine"
    };
    for (const auto& destination : parameterDestinations)
        names.add(destination.name);
    return names;
}

inline bool sourceIsBipolar(int source)
{
    return source == (int) Source::lfo1
        || source == (int) Source::lfo2
        || source == (int) Source::stepLfo
        || source == (int) Source::keyTrack
        || source == (int) Source::random
        || source == (int) Source::pitchBend;
}

// --- Route polarity ---
// A UNI route sweeps its destination from the knob value (point 1) to knob + amount (point 2); a BI route
// swings it around the knob value, from knob - amount to knob + amount. Either holds whatever range the
// source has by nature: its signal is rescaled to 0..1 or -1..+1 first. The default, "Source", keeps the
// source's own range (LFO UNI toggle included): every route saved before the choice existed sounds the same.
enum class RoutePolarity { source = 0, unipolar, bipolar };

inline juce::StringArray routePolarityNames() { return { "Source", "UNI", "BI" }; }

inline constexpr std::array<const char*, routeCount> polarityParameterIds {
    "MOD_MATRIX_1_POLARITY", "MOD_MATRIX_2_POLARITY", "MOD_MATRIX_3_POLARITY", "MOD_MATRIX_4_POLARITY",
    "MOD_MATRIX_5_POLARITY", "MOD_MATRIX_6_POLARITY", "MOD_MATRIX_7_POLARITY", "MOD_MATRIX_8_POLARITY",
    "MOD_MATRIX_9_POLARITY", "MOD_MATRIX_10_POLARITY", "MOD_MATRIX_11_POLARITY", "MOD_MATRIX_12_POLARITY",
    "MOD_MATRIX_13_POLARITY", "MOD_MATRIX_14_POLARITY", "MOD_MATRIX_15_POLARITY", "MOD_MATRIX_16_POLARITY"
};

// The switches that change a source's range or silence it
struct SourceStates
{
    bool lfo1On { true }, lfo2On { true }, stepOn { true };
    bool lfo1Unipolar { false }, lfo2Unipolar { false };
};

// The source's own range: -1..+1 (true) or 0..1
inline bool sourceIsBipolar(int source, const SourceStates& states) noexcept
{
    if (source == (int) Source::lfo1) return ! states.lfo1Unipolar;
    if (source == (int) Source::lfo2) return ! states.lfo2Unipolar;
    return sourceIsBipolar(source);
}

inline bool routeIsBipolar(int polarity, int source, const SourceStates& states) noexcept
{
    if (polarity == (int) RoutePolarity::unipolar) return false;
    if (polarity == (int) RoutePolarity::bipolar)  return true;
    return sourceIsBipolar(source, states);
}

// raw * scale + offset is the source signal a route multiplies by its amount
struct RouteSourceMap
{
    float scale { 1.0f }, offset { 0.0f };
    float operator()(float raw) const noexcept { return raw * scale + offset; }
};

// The voices and the editor's rings both go through this, so what is drawn is what is heard.
// A switched-off LFO or step LFO adds nothing, whatever the polarity.
inline RouteSourceMap routeSourceMap(int polarity, int source, const SourceStates& states) noexcept
{
    if ((source == (int) Source::lfo1 && ! states.lfo1On) || (source == (int) Source::lfo2 && ! states.lfo2On)
        || (source == (int) Source::stepLfo && ! states.stepOn))
        return { 0.0f, 0.0f };
    const bool from = sourceIsBipolar(source, states), to = routeIsBipolar(polarity, source, states);
    if (from == to) return {};
    return to ? RouteSourceMap { 2.0f, -1.0f } : RouteSourceMap { 0.5f, 0.5f };
}

// What a route adds at its destination over the source's whole travel, in amount units
inline juce::Range<float> routeModulationRange(float amount, bool routeBipolar) noexcept
{
    if (routeBipolar)
        return { -std::abs(amount), std::abs(amount) };
    return { juce::jmin(0.0f, amount), juce::jmax(0.0f, amount) };
}

// A parameter destination's knob position (0..1) once modulated: the voices, the FX rack and the rings use it
inline float modulatedPosition(float knobPosition, float modulation) noexcept
{
    return juce::jlimit(0.0f, 1.0f, knobPosition + modulation);
}

inline int destinationForParameterId(const juce::String& parameterId)
{
    if (parameterId == "OSC1_LEVEL")       return (int) Destination::osc1Level;
    if (parameterId == "OSC2_LEVEL")       return (int) Destination::osc2Level;
    if (parameterId == "OSC3_LEVEL")       return (int) Destination::osc3Level;
    if (parameterId == "OSC1_WT_POS")      return (int) Destination::osc1WtPos;
    if (parameterId == "OSC2_WT_POS")      return (int) Destination::osc2WtPos;
    if (parameterId == "OSC3_WT_POS")      return (int) Destination::osc3WtPos;
    if (parameterId == "OSC1_WT_WARP")     return (int) Destination::osc1WtWarp;
    if (parameterId == "OSC2_WT_WARP")     return (int) Destination::osc2WtWarp;
    if (parameterId == "OSC3_WT_WARP")     return (int) Destination::osc3WtWarp;
    if (parameterId == "OSC1_PITCH")       return (int) Destination::osc1Pitch;
    if (parameterId == "OSC2_PITCH")       return (int) Destination::osc2Pitch;
    if (parameterId == "OSC3_PITCH")       return (int) Destination::osc3Pitch;
    if (parameterId == "OSC1_FINE")        return (int) Destination::osc1Fine;
    if (parameterId == "OSC2_FINE")        return (int) Destination::osc2Fine;
    if (parameterId == "OSC3_FINE")        return (int) Destination::osc3Fine;
    if (parameterId == "FILTER_CUTOFF")    return (int) Destination::filter1Cutoff;
    if (parameterId == "FILTER2_CUTOFF")   return (int) Destination::filter2Cutoff;
    if (parameterId == "FILTER_RES")       return (int) Destination::filter1Res;
    if (parameterId == "FILTER2_RES")      return (int) Destination::filter2Res;
    if (parameterId == "FILTER_DRIVE")     return (int) Destination::filterDrive;
    if (parameterId == "FILTER_FAT")       return (int) Destination::filter1Fat;
    if (parameterId == "FILTER2_DRIVE")    return (int) Destination::filter2Drive;
    if (parameterId == "FILTER2_FAT")      return (int) Destination::filter2Fat;
    // Remaining oscillator knobs: OSC<n>_<suffix>, one destination per oscillator
    static constexpr std::array<const char*, 7> oscKnobSuffixes {
        "_PWM_WIDTH", "_FMFREQ", "_FMDEPTH", "_STEREO_WIDTH", "_UNISON_DETUNE", "_PHASE", "_PHASE_RANDOM"
    };
    if (parameterId.length() > 4 && parameterId.startsWith("OSC"))
    {
        const int oscillator = parameterId[3] - '1';
        const auto suffix = parameterId.substring(4);
        if (oscillator >= 0 && oscillator < 3)
            for (size_t knob = 0; knob < oscKnobSuffixes.size(); ++knob)
                if (suffix == oscKnobSuffixes[knob])
                    return (int) Destination::osc1Pwm + (int) knob * 3 + oscillator;
    }
    if (parameterId == "MASTER_GAIN_DB")   return (int) Destination::amp;
    if (parameterId == "MASTER_PAN")       return (int) Destination::masterPan;
    if (parameterId == "FX_DIST_MIX")      return (int) Destination::fxDistMix;
    if (parameterId == "FX_CHORUS_MIX")    return (int) Destination::fxChorusMix;
    if (parameterId == "FX_DELAY_MIX")     return (int) Destination::fxDelayMix;
    if (parameterId == "FX_REVERB_MIX")    return (int) Destination::fxReverbMix;

    for (int index = 0; index < parameterDestinationCount; ++index)
        if (parameterId == parameterDestinations[(size_t) index].id)
            return (int) Destination::parameterFirst + index;

    return -1;
}

// What a full route amount (1.0) means at a destination, for readouts and for stepping a MAP drag.
struct AmountScale
{
    float span;         // value reached at amount 1.0, in `unit`
    const char* unit;
    float step;         // drag step, in `unit`
    int decimals;
};

inline AmountScale amountScale(int destination)
{
    if (destination == (int) Destination::parameterFirst + masterPitchParameterIndex)
        return { masterPitchRangeSemitones * 2.0f, "st", 1.0f, 0 };
    switch ((Destination) destination)
    {
    case Destination::pitch:            return { 12.0f, "st", 1.0f, 0 };
    case Destination::pitchWide:        return { 24.0f, "st", 1.0f, 0 };
    case Destination::osc1Pitch:
    case Destination::osc2Pitch:
    case Destination::osc3Pitch:        return { 96.0f, "st", 1.0f, 0 };
    case Destination::osc1Fine:
    case Destination::osc2Fine:
    case Destination::osc3Fine:         return { 200.0f, "ct", 1.0f, 0 };
    case Destination::filterCutoff:
    case Destination::filter1Cutoff:
    case Destination::filter2Cutoff:
    case Destination::filterCutoffWide: return { 10.0f, "oct", 0.1f, 1 };
    default:                            return { 100.0f, "%", 1.0f, 0 };
    }
}

// `fine` shows two more decimals (Shift-drag leaves the steps)
inline juce::String amountText(int destination, float amount, bool fine = false)
{
    const auto scale = amountScale(destination);
    const float value = amount * scale.span;
    const int decimals = scale.decimals + (fine ? 2 : 0);
    const float shown = decimals > 0 ? value : std::round(value);
    return (shown > 0.0f ? "+" : "") + juce::String(shown, decimals) + " " + scale.unit;
}

// The same test as routeTargetsSlider() for a slider whose destination index is already known
// (destinationForParameterId); the editor uses it many times per frame, so it must not compare strings.
inline bool routeTargetsDestination(int routeDestination, int sliderDestination) noexcept
{
    if (sliderDestination < 0)
        return false;
    if (routeDestination == sliderDestination)
        return true;

    using D = Destination;
    const auto isOneOf = [sliderDestination] (D a, D b, D c) { return sliderDestination == (int) a || sliderDestination == (int) b || sliderDestination == (int) c; };
    if (routeDestination == (int) D::filterCutoff || routeDestination == (int) D::filterCutoffWide)
        return sliderDestination == (int) D::filter1Cutoff || sliderDestination == (int) D::filter2Cutoff;
    if (routeDestination == (int) D::pitch || routeDestination == (int) D::pitchWide)
        return isOneOf(D::osc1Pitch, D::osc2Pitch, D::osc3Pitch);
    if (routeDestination == (int) D::pwm)
        return isOneOf(D::osc1Pwm, D::osc2Pwm, D::osc3Pwm);
    return false;
}

inline bool routeTargetsSlider(int routeDestination, const juce::String& parameterId)
{
    const int directDest = destinationForParameterId(parameterId);
    if (directDest >= 0 && routeDestination == directDest)
        return true;

    // Legacy shared destinations also highlight/animate their corresponding dials
    if ((routeDestination == (int) Destination::filterCutoff || routeDestination == (int) Destination::filterCutoffWide)
        && (parameterId == "FILTER_CUTOFF" || parameterId == "FILTER2_CUTOFF"))
        return true;
    if (routeDestination == (int) Destination::pitch
        && (parameterId == "OSC1_PITCH" || parameterId == "OSC2_PITCH" || parameterId == "OSC3_PITCH"))
        return true;
    if (routeDestination == (int) Destination::pitchWide
        && (parameterId == "OSC1_PITCH" || parameterId == "OSC2_PITCH" || parameterId == "OSC3_PITCH"))
        return true;
    if (routeDestination == (int) Destination::pwm
        && (parameterId == "OSC1_PWM_WIDTH" || parameterId == "OSC2_PWM_WIDTH" || parameterId == "OSC3_PWM_WIDTH"))
        return true;

    return false;
}

// Mod Env 1 used to carry fixed pitch / filter / PWM depths, and LFO 1 / LFO 2 / Step a fixed target
// (filter, pitch or PWM) with its own depth. Returns a copy of an APVTS state where each of those has become an ordinary
// route in an unused slot, so it shows up and can be removed like any other mapping. A depth that
// finds no free slot stays where it is and the voice keeps honouring it.
inline juce::ValueTree withBuiltInModulationAsRoutes(const juce::ValueTree& state)
{
    auto migrated = state;
    bool copied = false;

    const auto valueOf = [&migrated] (const char* id)
    {
        return (float) migrated.getChildWithProperty("id", id).getProperty("value", 0.0f);
    };
    const auto set = [&migrated] (const char* id, float value)
    {
        auto child = migrated.getChildWithProperty("id", id);
        if (! child.isValid())
        {
            child = juce::ValueTree("PARAM");
            child.setProperty("id", id, nullptr);
            migrated.appendChild(child, nullptr);
        }
        child.setProperty("value", value, nullptr);
    };
    const auto moveToRoute = [&] (const char* depthId, Source source, Destination destination, float amount)
    {
        for (int route = 0; route < routeCount; ++route)
        {
            if ((int) valueOf(sourceParameterIds[(size_t) route]) != (int) Source::none)
                continue;

            if (! copied)
            {
                migrated = state.createCopy();
                copied = true;
            }
            set(sourceParameterIds[(size_t) route], (float) source);
            set(destinationParameterIds[(size_t) route], (float) destination);
            set(amountParameterIds[(size_t) route], juce::jlimit(-1.0f, 1.0f, amount));
            set(depthId, 0.0f);
            return;
        }
    };

    if (const float depth = valueOf("MOD_ENV_PITCH_DEPTH"); std::abs(depth) >= 0.005f)
        moveToRoute("MOD_ENV_PITCH_DEPTH", Source::modEnvelope, Destination::pitchWide, depth / 24.0f);
    if (const float depth = valueOf("MOD_ENV_FILTER_DEPTH"); std::abs(depth) >= 0.0005f)
        moveToRoute("MOD_ENV_FILTER_DEPTH", Source::modEnvelope, Destination::filterCutoffWide, depth);
    if (const float depth = valueOf("MOD_ENV_PWM_DEPTH"); std::abs(depth) >= 0.0005f)
        moveToRoute("MOD_ENV_PWM_DEPTH", Source::modEnvelope, Destination::pwm, depth);

    struct LfoIds { const char* depth; const char* target; Source source; };
    for (const auto& lfo : { LfoIds { "LFO_DEPTH", "LFO_TARGET", Source::lfo1 },
                             LfoIds { "LFO2_DEPTH", "LFO2_TARGET", Source::lfo2 } })
    {
        const float depth = valueOf(lfo.depth);
        if (depth < 0.0005f)
            continue;

        // Same reach as the fixed targets had: 4 octaves of cutoff, 2 semitones, full PWM
        const int target = (int) valueOf(lfo.target);
        if (target == 1)      moveToRoute(lfo.depth, lfo.source, Destination::pitch, depth * 2.0f / 12.0f);
        else if (target == 2) moveToRoute(lfo.depth, lfo.source, Destination::pwm, depth);
        else                  moveToRoute(lfo.depth, lfo.source, Destination::filterCutoff, depth);
    }

    // Step LFO: 4 octaves of cutoff, 12 semitones, full PWM
    if (const float depth = valueOf("STEP_LFO_DEPTH"); depth >= 0.0005f)
    {
        const int target = (int) valueOf("STEP_LFO_TARGET");
        moveToRoute("STEP_LFO_DEPTH", Source::stepLfo,
                    target == 1 ? Destination::pitch : (target == 2 ? Destination::pwm : Destination::filterCutoff), depth);
    }

    return migrated;
}
}
