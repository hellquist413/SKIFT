#include "FxPresets.h"
#include <array>

namespace
{
struct ParamSetting
{
    const char* id;
    float value;
};

constexpr size_t kMaxPresetParams = 22;

struct PresetDef
{
    const char* name;
    size_t count;
    std::array<ParamSetting, kMaxPresetParams> params;
};

struct PresetTable
{
    const PresetDef* data { nullptr };
    size_t size { 0 };
    const char* enableParamId { nullptr };
};

template <size_t N>
constexpr PresetDef makePreset(const char* name, const std::array<ParamSetting, N>& list)
{
    static_assert(N <= kMaxPresetParams, "Increase kMaxPresetParams");
    PresetDef def { name, N, {} };
    for (size_t i = 0; i < N; ++i)
        def.params[i] = list[i];
    return def;
}

juce::String bankParamId(const char* id, int bank)
{
    if (bank == 0) return juce::String(id);
    if (bank == 2) return "FXS_" + juce::String(id + 3);
    return "FX2_" + juce::String(id + 3);
}

void setParam(juce::AudioProcessorValueTreeState& apvts, const juce::String& id, float rawValue)
{
    if (auto* param = apvts.getParameter(id))
    {
        const float target = juce::jlimit(0.0f, 1.0f, param->convertTo0to1(rawValue));
        param->beginChangeGesture();
        param->setValueNotifyingHost(target);
        param->endChangeGesture();
    }
}

// =============================================================================
// 1. DISTORTION (18 presets — covers classic shapes + all 9 new modes)
// =============================================================================
constexpr std::array<PresetDef, 18> kDistortionPresets {{
    makePreset("Warm Tube", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_INPUT", 0.0f }, { "FX_DIST_DRIVE", 0.30f },
        { "FX_DIST_BIAS", 0.15f }, { "FX_DIST_LOCUT", 20.0f }, { "FX_DIST_TONE", 0.78f },
        { "FX_DIST_MIX", 0.60f }, { "FX_DIST_OUTPUT", 1.4f }
    }}),
    makePreset("Tape Glue", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 5.0f }, { "FX_DIST_INPUT", 2.0f }, { "FX_DIST_DRIVE", 0.42f },
        { "FX_DIST_BIAS", 0.05f }, { "FX_DIST_LOCUT", 20.0f }, { "FX_DIST_TONE", 0.70f },
        { "FX_DIST_MIX", 0.70f }, { "FX_DIST_OUTPUT", -1.0f }
    }}),
    makePreset("Console Silk", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 16.0f }, { "FX_DIST_INPUT", 3.0f }, { "FX_DIST_DRIVE", 0.36f },
        { "FX_DIST_BIAS", 0.08f }, { "FX_DIST_LOCUT", 30.0f }, { "FX_DIST_TONE", 0.88f },
        { "FX_DIST_MIX", 0.65f }, { "FX_DIST_OUTPUT", -2.7f }
    }}),
    makePreset("Warm Drive Lead", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 11.0f }, { "FX_DIST_INPUT", 2.0f }, { "FX_DIST_DRIVE", 0.52f },
        { "FX_DIST_BIAS", 0.10f }, { "FX_DIST_LOCUT", 80.0f }, { "FX_DIST_TONE", 0.74f },
        { "FX_DIST_MIX", 0.75f }, { "FX_DIST_OUTPUT", -0.5f }
    }}),
    makePreset("Amp Grit Rhythm", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 9.0f }, { "FX_DIST_INPUT", 4.0f }, { "FX_DIST_DRIVE", 0.60f },
        { "FX_DIST_BIAS", 0.12f }, { "FX_DIST_LOCUT", 95.0f }, { "FX_DIST_TONE", 0.72f },
        { "FX_DIST_MIX", 0.80f }, { "FX_DIST_OUTPUT", 0.0f }
    }}),
    makePreset("Bright Bite Edge", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 10.0f }, { "FX_DIST_INPUT", 3.0f }, { "FX_DIST_DRIVE", 0.64f },
        { "FX_DIST_BIAS", -0.10f }, { "FX_DIST_LOCUT", 130.0f }, { "FX_DIST_TONE", 0.90f },
        { "FX_DIST_MIX", 0.72f }, { "FX_DIST_OUTPUT", 1.0f }
    }}),
    makePreset("Mid Push Stomp", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 13.0f }, { "FX_DIST_INPUT", 4.0f }, { "FX_DIST_DRIVE", 0.58f },
        { "FX_DIST_BIAS", 0.00f }, { "FX_DIST_LOCUT", 150.0f }, { "FX_DIST_TONE", 0.68f },
        { "FX_DIST_MIX", 0.82f }, { "FX_DIST_OUTPUT", 2.6f }
    }}),
    makePreset("Valve Stage Amp", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 14.0f }, { "FX_DIST_INPUT", 5.0f }, { "FX_DIST_DRIVE", 0.68f },
        { "FX_DIST_BIAS", 0.20f }, { "FX_DIST_LOCUT", 75.0f }, { "FX_DIST_TONE", 0.76f },
        { "FX_DIST_MIX", 0.85f }, { "FX_DIST_OUTPUT", -0.1f }
    }}),
    makePreset("Raw Stomp 90s", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 12.0f }, { "FX_DIST_INPUT", 6.0f }, { "FX_DIST_DRIVE", 0.74f },
        { "FX_DIST_BIAS", 0.15f }, { "FX_DIST_LOCUT", 110.0f }, { "FX_DIST_TONE", 0.65f },
        { "FX_DIST_MIX", 0.90f }, { "FX_DIST_OUTPUT", 0.1f }
    }}),
    makePreset("Hard Edge", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 1.0f }, { "FX_DIST_INPUT", 2.0f }, { "FX_DIST_DRIVE", 0.55f },
        { "FX_DIST_BIAS", 0.00f }, { "FX_DIST_LOCUT", 90.0f }, { "FX_DIST_TONE", 0.85f },
        { "FX_DIST_MIX", 0.75f }, { "FX_DIST_OUTPUT", 1.0f }
    }}),
    makePreset("Fuzz Wall", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 6.0f }, { "FX_DIST_INPUT", 4.0f }, { "FX_DIST_DRIVE", 0.72f },
        { "FX_DIST_BIAS", 0.10f }, { "FX_DIST_LOCUT", 100.0f }, { "FX_DIST_TONE", 0.58f },
        { "FX_DIST_MIX", 0.90f }, { "FX_DIST_OUTPUT", -2.7f }
    }}),
    makePreset("Diode Bite", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 7.0f }, { "FX_DIST_INPUT", 2.0f }, { "FX_DIST_DRIVE", 0.58f },
        { "FX_DIST_BIAS", 0.35f }, { "FX_DIST_LOCUT", 110.0f }, { "FX_DIST_TONE", 0.82f },
        { "FX_DIST_MIX", 0.70f }, { "FX_DIST_OUTPUT", -1.0f }
    }}),
    makePreset("Acid Fold", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 2.0f }, { "FX_DIST_INPUT", 1.0f }, { "FX_DIST_DRIVE", 0.60f },
        { "FX_DIST_BIAS", 0.00f }, { "FX_DIST_LOCUT", 120.0f }, { "FX_DIST_TONE", 0.72f },
        { "FX_DIST_MIX", 0.65f }, { "FX_DIST_OUTPUT", -0.8f }
    }}),
    makePreset("Sine Mangler", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 8.0f }, { "FX_DIST_INPUT", 0.0f }, { "FX_DIST_DRIVE", 0.50f },
        { "FX_DIST_BIAS", 0.25f }, { "FX_DIST_LOCUT", 140.0f }, { "FX_DIST_TONE", 0.66f },
        { "FX_DIST_MIX", 0.60f }, { "FX_DIST_OUTPUT", -1.7f }
    }}),
    makePreset("Metal Chew Psy", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 17.0f }, { "FX_DIST_INPUT", 6.0f }, { "FX_DIST_DRIVE", 0.78f },
        { "FX_DIST_BIAS", -0.15f }, { "FX_DIST_LOCUT", 160.0f }, { "FX_DIST_TONE", 0.80f },
        { "FX_DIST_MIX", 0.82f }, { "FX_DIST_OUTPUT", 1.5f }
    }}),
    makePreset("Octave Rect", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 3.0f }, { "FX_DIST_INPUT", 2.0f }, { "FX_DIST_DRIVE", 0.50f },
        { "FX_DIST_BIAS", 0.00f }, { "FX_DIST_LOCUT", 180.0f }, { "FX_DIST_TONE", 0.80f },
        { "FX_DIST_MIX", 0.55f }, { "FX_DIST_OUTPUT", -1.2f }
    }}),
    makePreset("Step Quant Grit", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 15.0f }, { "FX_DIST_INPUT", 2.0f }, { "FX_DIST_DRIVE", 0.62f },
        { "FX_DIST_BIAS", 0.05f }, { "FX_DIST_LOCUT", 60.0f }, { "FX_DIST_TONE", 0.75f },
        { "FX_DIST_MIX", 0.78f }, { "FX_DIST_OUTPUT", -2.3f }
    }}),
    makePreset("Sub Thickener", std::array<ParamSetting, 8> {{
        { "FX_DIST_TYPE", 0.0f }, { "FX_DIST_INPUT", 3.0f }, { "FX_DIST_DRIVE", 0.48f },
        { "FX_DIST_BIAS", 0.30f }, { "FX_DIST_LOCUT", 20.0f }, { "FX_DIST_TONE", 0.40f },
        { "FX_DIST_MIX", 0.45f }, { "FX_DIST_OUTPUT", 0.8f }
    }})
}};

// =============================================================================
// 2. CHORUS (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kChorusPresets {{
    makePreset("Classic Ensemble", std::array<ParamSetting, 15> {{
        { "FX_CHORUS_MODE", 0.0f }, { "FX_CHORUS_SYNC", 0.0f }, { "FX_CHORUS_DIVISION", 4.0f },
        { "FX_CHORUS_RATE", 0.55f }, { "FX_CHORUS_DEPTH", 0.48f }, { "FX_CHORUS_DELAY", 6.5f },
        { "FX_CHORUS_FDBK", 0.12f }, { "FX_CHORUS_SPREAD", 0.90f }, { "FX_CHORUS_OFFSET", 0.0f },
        { "FX_CHORUS_SMEAR", 0.08f }, { "FX_CHORUS_DETUNE", 0.0f }, { "FX_CHORUS_LOCUT", 90.0f },
        { "FX_CHORUS_HICUT", 14000.0f }, { "FX_CHORUS_MIX", 0.48f }, { "FX_CHORUS_GAIN", 0.0f }
    }}),
    makePreset("Wide Stereo Spread", std::array<ParamSetting, 15> {{
        { "FX_CHORUS_MODE", 1.0f }, { "FX_CHORUS_SYNC", 0.0f }, { "FX_CHORUS_DIVISION", 4.0f },
        { "FX_CHORUS_RATE", 0.38f }, { "FX_CHORUS_DEPTH", 0.55f }, { "FX_CHORUS_DELAY", 9.0f },
        { "FX_CHORUS_FDBK", 0.10f }, { "FX_CHORUS_SPREAD", 1.00f }, { "FX_CHORUS_OFFSET", 4.5f },
        { "FX_CHORUS_SMEAR", 0.15f }, { "FX_CHORUS_DETUNE", 6.0f }, { "FX_CHORUS_LOCUT", 140.0f },
        { "FX_CHORUS_HICUT", 16000.0f }, { "FX_CHORUS_MIX", 0.52f }, { "FX_CHORUS_GAIN", 0.0f }
    }}),
    makePreset("Ensemble Strings", std::array<ParamSetting, 15> {{
        { "FX_CHORUS_MODE", 2.0f }, { "FX_CHORUS_SYNC", 0.0f }, { "FX_CHORUS_DIVISION", 4.0f },
        { "FX_CHORUS_RATE", 0.65f }, { "FX_CHORUS_DEPTH", 0.68f }, { "FX_CHORUS_DELAY", 11.0f },
        { "FX_CHORUS_FDBK", 0.22f }, { "FX_CHORUS_SPREAD", 0.95f }, { "FX_CHORUS_OFFSET", 1.5f },
        { "FX_CHORUS_SMEAR", 0.35f }, { "FX_CHORUS_DETUNE", 10.0f }, { "FX_CHORUS_LOCUT", 120.0f },
        { "FX_CHORUS_HICUT", 12000.0f }, { "FX_CHORUS_MIX", 0.62f }, { "FX_CHORUS_GAIN", 0.0f }
    }}),
    makePreset("Quad Lush Pad", std::array<ParamSetting, 15> {{
        { "FX_CHORUS_MODE", 3.0f }, { "FX_CHORUS_SYNC", 0.0f }, { "FX_CHORUS_DIVISION", 4.0f },
        { "FX_CHORUS_RATE", 0.42f }, { "FX_CHORUS_DEPTH", 0.72f }, { "FX_CHORUS_DELAY", 14.0f },
        { "FX_CHORUS_FDBK", 0.28f }, { "FX_CHORUS_SPREAD", 1.00f }, { "FX_CHORUS_OFFSET", 3.0f },
        { "FX_CHORUS_SMEAR", 0.55f }, { "FX_CHORUS_DETUNE", 14.0f }, { "FX_CHORUS_LOCUT", 160.0f },
        { "FX_CHORUS_HICUT", 10000.0f }, { "FX_CHORUS_MIX", 0.68f }, { "FX_CHORUS_GAIN", 0.0f }
    }}),
    makePreset("Tape Vibrato", std::array<ParamSetting, 15> {{
        { "FX_CHORUS_MODE", 4.0f }, { "FX_CHORUS_SYNC", 0.0f }, { "FX_CHORUS_DIVISION", 4.0f },
        { "FX_CHORUS_RATE", 4.20f }, { "FX_CHORUS_DEPTH", 0.42f }, { "FX_CHORUS_DELAY", 4.0f },
        { "FX_CHORUS_FDBK", 0.00f }, { "FX_CHORUS_SPREAD", 0.30f }, { "FX_CHORUS_OFFSET", 0.0f },
        { "FX_CHORUS_SMEAR", 0.05f }, { "FX_CHORUS_DETUNE", 0.0f }, { "FX_CHORUS_LOCUT", 20.0f },
        { "FX_CHORUS_HICUT", 9500.0f }, { "FX_CHORUS_MIX", 1.00f }, { "FX_CHORUS_GAIN", 0.0f }
    }}),
    makePreset("Sub-Clean Bass Width", std::array<ParamSetting, 15> {{
        { "FX_CHORUS_MODE", 1.0f }, { "FX_CHORUS_SYNC", 0.0f }, { "FX_CHORUS_DIVISION", 4.0f },
        { "FX_CHORUS_RATE", 0.75f }, { "FX_CHORUS_DEPTH", 0.35f }, { "FX_CHORUS_DELAY", 7.5f },
        { "FX_CHORUS_FDBK", 0.08f }, { "FX_CHORUS_SPREAD", 0.90f }, { "FX_CHORUS_OFFSET", 2.0f },
        { "FX_CHORUS_SMEAR", 0.00f }, { "FX_CHORUS_DETUNE", 8.0f }, { "FX_CHORUS_LOCUT", 320.0f },
        { "FX_CHORUS_HICUT", 14000.0f }, { "FX_CHORUS_MIX", 0.40f }, { "FX_CHORUS_GAIN", 0.0f }
    }}),
    makePreset("Metallic Resonance", std::array<ParamSetting, 15> {{
        { "FX_CHORUS_MODE", 0.0f }, { "FX_CHORUS_SYNC", 0.0f }, { "FX_CHORUS_DIVISION", 4.0f },
        { "FX_CHORUS_RATE", 0.90f }, { "FX_CHORUS_DEPTH", 0.62f }, { "FX_CHORUS_DELAY", 3.2f },
        { "FX_CHORUS_FDBK", 0.78f }, { "FX_CHORUS_SPREAD", 0.85f }, { "FX_CHORUS_OFFSET", -2.5f },
        { "FX_CHORUS_SMEAR", 0.10f }, { "FX_CHORUS_DETUNE", 0.0f }, { "FX_CHORUS_LOCUT", 180.0f },
        { "FX_CHORUS_HICUT", 15000.0f }, { "FX_CHORUS_MIX", 0.55f }, { "FX_CHORUS_GAIN", -1.5f }
    }}),
    makePreset("Negative Hollow", std::array<ParamSetting, 15> {{
        { "FX_CHORUS_MODE", 1.0f }, { "FX_CHORUS_SYNC", 0.0f }, { "FX_CHORUS_DIVISION", 4.0f },
        { "FX_CHORUS_RATE", 0.48f }, { "FX_CHORUS_DEPTH", 0.58f }, { "FX_CHORUS_DELAY", 5.5f },
        { "FX_CHORUS_FDBK", -0.68f }, { "FX_CHORUS_SPREAD", 0.95f }, { "FX_CHORUS_OFFSET", 0.0f },
        { "FX_CHORUS_SMEAR", 0.12f }, { "FX_CHORUS_DETUNE", 0.0f }, { "FX_CHORUS_LOCUT", 110.0f },
        { "FX_CHORUS_HICUT", 12000.0f }, { "FX_CHORUS_MIX", 0.50f }, { "FX_CHORUS_GAIN", 0.0f }
    }}),
    makePreset("Detune Thickener", std::array<ParamSetting, 15> {{
        { "FX_CHORUS_MODE", 1.0f }, { "FX_CHORUS_SYNC", 0.0f }, { "FX_CHORUS_DIVISION", 4.0f },
        { "FX_CHORUS_RATE", 0.18f }, { "FX_CHORUS_DEPTH", 0.22f }, { "FX_CHORUS_DELAY", 12.0f },
        { "FX_CHORUS_FDBK", 0.05f }, { "FX_CHORUS_SPREAD", 1.00f }, { "FX_CHORUS_OFFSET", 6.0f },
        { "FX_CHORUS_SMEAR", 0.20f }, { "FX_CHORUS_DETUNE", 24.0f }, { "FX_CHORUS_LOCUT", 100.0f },
        { "FX_CHORUS_HICUT", 18000.0f }, { "FX_CHORUS_MIX", 0.55f }, { "FX_CHORUS_GAIN", 0.0f }
    }}),
    makePreset("Smear Dream Wash", std::array<ParamSetting, 15> {{
        { "FX_CHORUS_MODE", 3.0f }, { "FX_CHORUS_SYNC", 0.0f }, { "FX_CHORUS_DIVISION", 4.0f },
        { "FX_CHORUS_RATE", 0.28f }, { "FX_CHORUS_DEPTH", 0.65f }, { "FX_CHORUS_DELAY", 18.0f },
        { "FX_CHORUS_FDBK", 0.42f }, { "FX_CHORUS_SPREAD", 1.00f }, { "FX_CHORUS_OFFSET", 8.0f },
        { "FX_CHORUS_SMEAR", 0.85f }, { "FX_CHORUS_DETUNE", 16.0f }, { "FX_CHORUS_LOCUT", 200.0f },
        { "FX_CHORUS_HICUT", 7500.0f }, { "FX_CHORUS_MIX", 0.72f }, { "FX_CHORUS_GAIN", 0.0f }
    }}),
    makePreset("Synced 1/2 Swirl", std::array<ParamSetting, 15> {{
        { "FX_CHORUS_MODE", 2.0f }, { "FX_CHORUS_SYNC", 1.0f }, { "FX_CHORUS_DIVISION", 3.0f },
        { "FX_CHORUS_RATE", 1.00f }, { "FX_CHORUS_DEPTH", 0.60f }, { "FX_CHORUS_DELAY", 8.5f },
        { "FX_CHORUS_FDBK", 0.35f }, { "FX_CHORUS_SPREAD", 1.00f }, { "FX_CHORUS_OFFSET", -3.0f },
        { "FX_CHORUS_SMEAR", 0.25f }, { "FX_CHORUS_DETUNE", 8.0f }, { "FX_CHORUS_LOCUT", 130.0f },
        { "FX_CHORUS_HICUT", 13000.0f }, { "FX_CHORUS_MIX", 0.54f }, { "FX_CHORUS_GAIN", 0.0f }
    }}),
    makePreset("Micro Haas Doubler", std::array<ParamSetting, 15> {{
        { "FX_CHORUS_MODE", 1.0f }, { "FX_CHORUS_SYNC", 0.0f }, { "FX_CHORUS_DIVISION", 4.0f },
        { "FX_CHORUS_RATE", 0.12f }, { "FX_CHORUS_DEPTH", 0.15f }, { "FX_CHORUS_DELAY", 4.5f },
        { "FX_CHORUS_FDBK", 0.00f }, { "FX_CHORUS_SPREAD", 0.80f }, { "FX_CHORUS_OFFSET", 11.0f },
        { "FX_CHORUS_SMEAR", 0.00f }, { "FX_CHORUS_DETUNE", 9.0f }, { "FX_CHORUS_LOCUT", 150.0f },
        { "FX_CHORUS_HICUT", 18000.0f }, { "FX_CHORUS_MIX", 0.45f }, { "FX_CHORUS_GAIN", 0.0f }
    }})
}};

// =============================================================================
// 3. DELAY (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kDelayPresets {{
    makePreset("Ping-Pong 1/8", std::array<ParamSetting, 20> {{
        { "FX_DELAY_MODE", 0.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f },
        { "FX_DELAY_LINK", 1.0f }, { "FX_DELAY_DIVISION", 5.0f }, { "FX_DELAY_DIVISION_R", 5.0f },
        { "FX_DELAY_TIME", 250.0f }, { "FX_DELAY_TIME_R", 250.0f }, { "FX_DELAY_FEEDBACK", 0.42f },
        { "FX_DELAY_STEREO", 0.08f }, { "FX_DELAY_WIDE", 1.35f }, { "FX_DELAY_DETUNE", 0.06f },
        { "FX_DELAY_SMEAR", 0.05f }, { "FX_DELAY_SHIMMER", 0.00f }, { "FX_DELAY_LOCUT", 180.0f },
        { "FX_DELAY_HICUT", 7200.0f }, { "FX_DELAY_FILTER", 1600.0f }, { "FX_DELAY_RES", 0.35f },
        { "FX_DELAY_MIX", 0.32f }, { "FX_DELAY_GAIN", 0.0f }
    }}),
    makePreset("Dotted 1/8 Classic", std::array<ParamSetting, 20> {{
        { "FX_DELAY_MODE", 0.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f },
        { "FX_DELAY_LINK", 1.0f }, { "FX_DELAY_DIVISION", 14.0f }, { "FX_DELAY_DIVISION_R", 14.0f },
        { "FX_DELAY_TIME", 375.0f }, { "FX_DELAY_TIME_R", 375.0f }, { "FX_DELAY_FEEDBACK", 0.48f },
        { "FX_DELAY_STEREO", 0.12f }, { "FX_DELAY_WIDE", 1.25f }, { "FX_DELAY_DETUNE", 0.10f },
        { "FX_DELAY_SMEAR", 0.10f }, { "FX_DELAY_SHIMMER", 0.00f }, { "FX_DELAY_LOCUT", 200.0f },
        { "FX_DELAY_HICUT", 5800.0f }, { "FX_DELAY_FILTER", 1400.0f }, { "FX_DELAY_RES", 0.35f },
        { "FX_DELAY_MIX", 0.35f }, { "FX_DELAY_GAIN", 0.0f }
    }}),
    makePreset("Tape Slapback", std::array<ParamSetting, 20> {{
        { "FX_DELAY_MODE", 3.0f }, { "FX_DELAY_SYNC", 0.0f }, { "FX_DELAY_PINGPONG", 0.0f },
        { "FX_DELAY_LINK", 1.0f }, { "FX_DELAY_DIVISION", 6.0f }, { "FX_DELAY_DIVISION_R", 6.0f },
        { "FX_DELAY_TIME", 95.0f }, { "FX_DELAY_TIME_R", 95.0f }, { "FX_DELAY_FEEDBACK", 0.18f },
        { "FX_DELAY_STEREO", 0.15f }, { "FX_DELAY_WIDE", 1.10f }, { "FX_DELAY_DETUNE", 0.32f },
        { "FX_DELAY_SMEAR", 0.08f }, { "FX_DELAY_SHIMMER", 0.00f }, { "FX_DELAY_LOCUT", 220.0f },
        { "FX_DELAY_HICUT", 3800.0f }, { "FX_DELAY_FILTER", 1200.0f }, { "FX_DELAY_RES", 0.30f },
        { "FX_DELAY_MIX", 0.28f }, { "FX_DELAY_GAIN", 0.0f }
    }}),
    makePreset("Dub Filtered", std::array<ParamSetting, 20> {{
        { "FX_DELAY_MODE", 2.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f },
        { "FX_DELAY_LINK", 1.0f }, { "FX_DELAY_DIVISION", 14.0f }, { "FX_DELAY_DIVISION_R", 14.0f },
        { "FX_DELAY_TIME", 375.0f }, { "FX_DELAY_TIME_R", 375.0f }, { "FX_DELAY_FEEDBACK", 0.66f },
        { "FX_DELAY_STEREO", 0.10f }, { "FX_DELAY_WIDE", 1.40f }, { "FX_DELAY_DETUNE", 0.24f },
        { "FX_DELAY_SMEAR", 0.20f }, { "FX_DELAY_SHIMMER", 0.00f }, { "FX_DELAY_LOCUT", 240.0f },
        { "FX_DELAY_HICUT", 4500.0f }, { "FX_DELAY_FILTER", 1150.0f }, { "FX_DELAY_RES", 0.62f },
        { "FX_DELAY_MIX", 0.42f }, { "FX_DELAY_GAIN", -1.0f }
    }}),
    makePreset("Shimmer Cathedral", std::array<ParamSetting, 20> {{
        { "FX_DELAY_MODE", 5.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f },
        { "FX_DELAY_LINK", 1.0f }, { "FX_DELAY_DIVISION", 4.0f }, { "FX_DELAY_DIVISION_R", 4.0f },
        { "FX_DELAY_TIME", 500.0f }, { "FX_DELAY_TIME_R", 500.0f }, { "FX_DELAY_FEEDBACK", 0.62f },
        { "FX_DELAY_STEREO", 0.20f }, { "FX_DELAY_WIDE", 1.60f }, { "FX_DELAY_DETUNE", 0.18f },
        { "FX_DELAY_SMEAR", 0.55f }, { "FX_DELAY_SHIMMER", 0.58f }, { "FX_DELAY_LOCUT", 260.0f },
        { "FX_DELAY_HICUT", 11000.0f }, { "FX_DELAY_FILTER", 2400.0f }, { "FX_DELAY_RES", 0.25f },
        { "FX_DELAY_MIX", 0.38f }, { "FX_DELAY_GAIN", -1.0f }
    }}),
    makePreset("Diffuse Cloud", std::array<ParamSetting, 20> {{
        { "FX_DELAY_MODE", 4.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f },
        { "FX_DELAY_LINK", 0.0f }, { "FX_DELAY_DIVISION", 14.0f }, { "FX_DELAY_DIVISION_R", 4.0f },
        { "FX_DELAY_TIME", 360.0f }, { "FX_DELAY_TIME_R", 500.0f }, { "FX_DELAY_FEEDBACK", 0.64f },
        { "FX_DELAY_STEREO", 0.18f }, { "FX_DELAY_WIDE", 1.70f }, { "FX_DELAY_DETUNE", 0.22f },
        { "FX_DELAY_SMEAR", 0.85f }, { "FX_DELAY_SHIMMER", 0.15f }, { "FX_DELAY_LOCUT", 220.0f },
        { "FX_DELAY_HICUT", 6400.0f }, { "FX_DELAY_FILTER", 1800.0f }, { "FX_DELAY_RES", 0.30f },
        { "FX_DELAY_MIX", 0.44f }, { "FX_DELAY_GAIN", 0.0f }
    }}),
    makePreset("L-C-R Wide Stage", std::array<ParamSetting, 20> {{
        { "FX_DELAY_MODE", 1.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_PINGPONG", 0.0f },
        { "FX_DELAY_LINK", 1.0f }, { "FX_DELAY_DIVISION", 5.0f }, { "FX_DELAY_DIVISION_R", 5.0f },
        { "FX_DELAY_TIME", 250.0f }, { "FX_DELAY_TIME_R", 250.0f }, { "FX_DELAY_FEEDBACK", 0.46f },
        { "FX_DELAY_STEREO", 0.15f }, { "FX_DELAY_WIDE", 1.50f }, { "FX_DELAY_DETUNE", 0.12f },
        { "FX_DELAY_SMEAR", 0.18f }, { "FX_DELAY_SHIMMER", 0.00f }, { "FX_DELAY_LOCUT", 160.0f },
        { "FX_DELAY_HICUT", 8200.0f }, { "FX_DELAY_FILTER", 1600.0f }, { "FX_DELAY_RES", 0.30f },
        { "FX_DELAY_MIX", 0.36f }, { "FX_DELAY_GAIN", 0.0f }
    }}),
    makePreset("Swing Groove", std::array<ParamSetting, 20> {{
        { "FX_DELAY_MODE", 6.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f },
        { "FX_DELAY_LINK", 1.0f }, { "FX_DELAY_DIVISION", 6.0f }, { "FX_DELAY_DIVISION_R", 6.0f },
        { "FX_DELAY_TIME", 180.0f }, { "FX_DELAY_TIME_R", 180.0f }, { "FX_DELAY_FEEDBACK", 0.50f },
        { "FX_DELAY_STEREO", 0.22f }, { "FX_DELAY_WIDE", 1.45f }, { "FX_DELAY_DETUNE", 0.08f },
        { "FX_DELAY_SMEAR", 0.08f }, { "FX_DELAY_SHIMMER", 0.00f }, { "FX_DELAY_LOCUT", 240.0f },
        { "FX_DELAY_HICUT", 6800.0f }, { "FX_DELAY_FILTER", 1500.0f }, { "FX_DELAY_RES", 0.35f },
        { "FX_DELAY_MIX", 0.34f }, { "FX_DELAY_GAIN", 0.0f }
    }}),
    makePreset("Dual Poly 1/8D + 1/4", std::array<ParamSetting, 20> {{
        { "FX_DELAY_MODE", 0.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_PINGPONG", 0.0f },
        { "FX_DELAY_LINK", 0.0f }, { "FX_DELAY_DIVISION", 14.0f }, { "FX_DELAY_DIVISION_R", 4.0f },
        { "FX_DELAY_TIME", 375.0f }, { "FX_DELAY_TIME_R", 500.0f }, { "FX_DELAY_FEEDBACK", 0.52f },
        { "FX_DELAY_STEREO", 0.00f }, { "FX_DELAY_WIDE", 1.35f }, { "FX_DELAY_DETUNE", 0.14f },
        { "FX_DELAY_SMEAR", 0.12f }, { "FX_DELAY_SHIMMER", 0.00f }, { "FX_DELAY_LOCUT", 190.0f },
        { "FX_DELAY_HICUT", 7500.0f }, { "FX_DELAY_FILTER", 1500.0f }, { "FX_DELAY_RES", 0.35f },
        { "FX_DELAY_MIX", 0.36f }, { "FX_DELAY_GAIN", 0.0f }
    }}),
    makePreset("Dark Analog Echo", std::array<ParamSetting, 20> {{
        { "FX_DELAY_MODE", 3.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_PINGPONG", 0.0f },
        { "FX_DELAY_LINK", 1.0f }, { "FX_DELAY_DIVISION", 4.0f }, { "FX_DELAY_DIVISION_R", 4.0f },
        { "FX_DELAY_TIME", 420.0f }, { "FX_DELAY_TIME_R", 420.0f }, { "FX_DELAY_FEEDBACK", 0.58f },
        { "FX_DELAY_STEREO", 0.18f }, { "FX_DELAY_WIDE", 1.15f }, { "FX_DELAY_DETUNE", 0.45f },
        { "FX_DELAY_SMEAR", 0.28f }, { "FX_DELAY_SHIMMER", 0.00f }, { "FX_DELAY_LOCUT", 150.0f },
        { "FX_DELAY_HICUT", 2600.0f }, { "FX_DELAY_FILTER", 950.0f }, { "FX_DELAY_RES", 0.40f },
        { "FX_DELAY_MIX", 0.38f }, { "FX_DELAY_GAIN", 0.0f }
    }}),
    makePreset("Psy Triplet Bounce", std::array<ParamSetting, 20> {{
        { "FX_DELAY_MODE", 2.0f }, { "FX_DELAY_SYNC", 1.0f }, { "FX_DELAY_PINGPONG", 1.0f },
        { "FX_DELAY_LINK", 0.0f }, { "FX_DELAY_DIVISION", 20.0f }, { "FX_DELAY_DIVISION_R", 15.0f },
        { "FX_DELAY_TIME", 160.0f }, { "FX_DELAY_TIME_R", 190.0f }, { "FX_DELAY_FEEDBACK", 0.56f },
        { "FX_DELAY_STEREO", 0.12f }, { "FX_DELAY_WIDE", 1.55f }, { "FX_DELAY_DETUNE", 0.10f },
        { "FX_DELAY_SMEAR", 0.10f }, { "FX_DELAY_SHIMMER", 0.00f }, { "FX_DELAY_LOCUT", 280.0f },
        { "FX_DELAY_HICUT", 8800.0f }, { "FX_DELAY_FILTER", 2100.0f }, { "FX_DELAY_RES", 0.55f },
        { "FX_DELAY_MIX", 0.34f }, { "FX_DELAY_GAIN", 0.0f }
    }}),
    makePreset("Micro Stereo Haas", std::array<ParamSetting, 20> {{
        { "FX_DELAY_MODE", 0.0f }, { "FX_DELAY_SYNC", 0.0f }, { "FX_DELAY_PINGPONG", 0.0f },
        { "FX_DELAY_LINK", 0.0f }, { "FX_DELAY_DIVISION", 6.0f }, { "FX_DELAY_DIVISION_R", 6.0f },
        { "FX_DELAY_TIME", 14.0f }, { "FX_DELAY_TIME_R", 26.0f }, { "FX_DELAY_FEEDBACK", 0.12f },
        { "FX_DELAY_STEREO", 0.05f }, { "FX_DELAY_WIDE", 1.45f }, { "FX_DELAY_DETUNE", 0.08f },
        { "FX_DELAY_SMEAR", 0.00f }, { "FX_DELAY_SHIMMER", 0.00f }, { "FX_DELAY_LOCUT", 250.0f },
        { "FX_DELAY_HICUT", 14000.0f }, { "FX_DELAY_FILTER", 2500.0f }, { "FX_DELAY_RES", 0.20f },
        { "FX_DELAY_MIX", 0.30f }, { "FX_DELAY_GAIN", 0.0f }
    }})
}};

// =============================================================================
// 4. REVERB (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kReverbPresets {{
    makePreset("Tight Studio Room", std::array<ParamSetting, 11> {{
        { "FX_REVERB_PINGPONG", 0.0f }, { "FX_REVERB_FREEZE", 0.0f }, { "FX_REVERB_SIZE", 0.26f },
        { "FX_REVERB_DAMP", 0.58f }, { "FX_REVERB_WIDTH", 0.72f }, { "FX_REVERB_PREDELAY", 8.0f },
        { "FX_REVERB_MOD", 0.08f }, { "FX_REVERB_LOCUT", 180.0f }, { "FX_REVERB_HICUT", 9000.0f },
        { "FX_REVERB_MIX", 0.22f }, { "FX_REVERB_GAIN", 0.0f }
    }}),
    makePreset("Bright Vocal Plate", std::array<ParamSetting, 11> {{
        { "FX_REVERB_PINGPONG", 0.0f }, { "FX_REVERB_FREEZE", 0.0f }, { "FX_REVERB_SIZE", 0.52f },
        { "FX_REVERB_DAMP", 0.24f }, { "FX_REVERB_WIDTH", 0.90f }, { "FX_REVERB_PREDELAY", 28.0f },
        { "FX_REVERB_MOD", 0.18f }, { "FX_REVERB_LOCUT", 260.0f }, { "FX_REVERB_HICUT", 14500.0f },
        { "FX_REVERB_MIX", 0.28f }, { "FX_REVERB_GAIN", 0.0f }
    }}),
    makePreset("Concert Hall", std::array<ParamSetting, 11> {{
        { "FX_REVERB_PINGPONG", 0.0f }, { "FX_REVERB_FREEZE", 0.0f }, { "FX_REVERB_SIZE", 0.74f },
        { "FX_REVERB_DAMP", 0.42f }, { "FX_REVERB_WIDTH", 0.95f }, { "FX_REVERB_PREDELAY", 36.0f },
        { "FX_REVERB_MOD", 0.22f }, { "FX_REVERB_LOCUT", 160.0f }, { "FX_REVERB_HICUT", 11000.0f },
        { "FX_REVERB_MIX", 0.34f }, { "FX_REVERB_GAIN", 0.0f }
    }}),
    makePreset("Vast Cathedral", std::array<ParamSetting, 11> {{
        { "FX_REVERB_PINGPONG", 0.0f }, { "FX_REVERB_FREEZE", 0.0f }, { "FX_REVERB_SIZE", 0.92f },
        { "FX_REVERB_DAMP", 0.28f }, { "FX_REVERB_WIDTH", 1.00f }, { "FX_REVERB_PREDELAY", 55.0f },
        { "FX_REVERB_MOD", 0.35f }, { "FX_REVERB_LOCUT", 200.0f }, { "FX_REVERB_HICUT", 12500.0f },
        { "FX_REVERB_MIX", 0.44f }, { "FX_REVERB_GAIN", -1.0f }
    }}),
    makePreset("Dark Underground Cave", std::array<ParamSetting, 11> {{
        { "FX_REVERB_PINGPONG", 0.0f }, { "FX_REVERB_FREEZE", 0.0f }, { "FX_REVERB_SIZE", 0.80f },
        { "FX_REVERB_DAMP", 0.78f }, { "FX_REVERB_WIDTH", 0.82f }, { "FX_REVERB_PREDELAY", 22.0f },
        { "FX_REVERB_MOD", 0.25f }, { "FX_REVERB_LOCUT", 140.0f }, { "FX_REVERB_HICUT", 3200.0f },
        { "FX_REVERB_MIX", 0.38f }, { "FX_REVERB_GAIN", 0.0f }
    }}),
    makePreset("Ping-Pong Space", std::array<ParamSetting, 11> {{
        { "FX_REVERB_PINGPONG", 1.0f }, { "FX_REVERB_FREEZE", 0.0f }, { "FX_REVERB_SIZE", 0.68f },
        { "FX_REVERB_DAMP", 0.36f }, { "FX_REVERB_WIDTH", 1.00f }, { "FX_REVERB_PREDELAY", 65.0f },
        { "FX_REVERB_MOD", 0.38f }, { "FX_REVERB_LOCUT", 240.0f }, { "FX_REVERB_HICUT", 10500.0f },
        { "FX_REVERB_MIX", 0.36f }, { "FX_REVERB_GAIN", 0.0f }
    }}),
    makePreset("Chorus Mod Cloud", std::array<ParamSetting, 11> {{
        { "FX_REVERB_PINGPONG", 1.0f }, { "FX_REVERB_FREEZE", 0.0f }, { "FX_REVERB_SIZE", 0.86f },
        { "FX_REVERB_DAMP", 0.32f }, { "FX_REVERB_WIDTH", 1.00f }, { "FX_REVERB_PREDELAY", 40.0f },
        { "FX_REVERB_MOD", 0.72f }, { "FX_REVERB_LOCUT", 220.0f }, { "FX_REVERB_HICUT", 9500.0f },
        { "FX_REVERB_MIX", 0.48f }, { "FX_REVERB_GAIN", -1.0f }
    }}),
    makePreset("Frozen Drone Pad", std::array<ParamSetting, 11> {{
        { "FX_REVERB_PINGPONG", 0.0f }, { "FX_REVERB_FREEZE", 1.0f }, { "FX_REVERB_SIZE", 0.88f },
        { "FX_REVERB_DAMP", 0.45f }, { "FX_REVERB_WIDTH", 1.00f }, { "FX_REVERB_PREDELAY", 15.0f },
        { "FX_REVERB_MOD", 0.45f }, { "FX_REVERB_LOCUT", 240.0f }, { "FX_REVERB_HICUT", 8000.0f },
        { "FX_REVERB_MIX", 0.55f }, { "FX_REVERB_GAIN", -2.0f }
    }}),
    makePreset("Pre-Delay Slap", std::array<ParamSetting, 11> {{
        { "FX_REVERB_PINGPONG", 0.0f }, { "FX_REVERB_FREEZE", 0.0f }, { "FX_REVERB_SIZE", 0.44f },
        { "FX_REVERB_DAMP", 0.48f }, { "FX_REVERB_WIDTH", 0.85f }, { "FX_REVERB_PREDELAY", 125.0f },
        { "FX_REVERB_MOD", 0.14f }, { "FX_REVERB_LOCUT", 260.0f }, { "FX_REVERB_HICUT", 9500.0f },
        { "FX_REVERB_MIX", 0.30f }, { "FX_REVERB_GAIN", 0.0f }
    }}),
    makePreset("Sub-Clean Club", std::array<ParamSetting, 11> {{
        { "FX_REVERB_PINGPONG", 0.0f }, { "FX_REVERB_FREEZE", 0.0f }, { "FX_REVERB_SIZE", 0.56f },
        { "FX_REVERB_DAMP", 0.50f }, { "FX_REVERB_WIDTH", 0.92f }, { "FX_REVERB_PREDELAY", 24.0f },
        { "FX_REVERB_MOD", 0.16f }, { "FX_REVERB_LOCUT", 480.0f }, { "FX_REVERB_HICUT", 8800.0f },
        { "FX_REVERB_MIX", 0.26f }, { "FX_REVERB_GAIN", 0.0f }
    }}),
    makePreset("Vintage Mono Spring", std::array<ParamSetting, 11> {{
        { "FX_REVERB_PINGPONG", 0.0f }, { "FX_REVERB_FREEZE", 0.0f }, { "FX_REVERB_SIZE", 0.48f },
        { "FX_REVERB_DAMP", 0.62f }, { "FX_REVERB_WIDTH", 0.20f }, { "FX_REVERB_PREDELAY", 18.0f },
        { "FX_REVERB_MOD", 0.12f }, { "FX_REVERB_LOCUT", 360.0f }, { "FX_REVERB_HICUT", 4600.0f },
        { "FX_REVERB_MIX", 0.32f }, { "FX_REVERB_GAIN", 0.0f }
    }}),
    makePreset("Ambient Shimmer Wash", std::array<ParamSetting, 11> {{
        { "FX_REVERB_PINGPONG", 1.0f }, { "FX_REVERB_FREEZE", 0.0f }, { "FX_REVERB_SIZE", 0.94f },
        { "FX_REVERB_DAMP", 0.18f }, { "FX_REVERB_WIDTH", 1.00f }, { "FX_REVERB_PREDELAY", 72.0f },
        { "FX_REVERB_MOD", 0.55f }, { "FX_REVERB_LOCUT", 300.0f }, { "FX_REVERB_HICUT", 16000.0f },
        { "FX_REVERB_MIX", 0.58f }, { "FX_REVERB_GAIN", -1.5f }
    }})
}};

// =============================================================================
// 5. PHASER (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kPhaserPresets {{
    makePreset("Slow Analog Drift", std::array<ParamSetting, 8> {{
        { "FX_PHASER_SYNC", 0.0f }, { "FX_PHASER_DIVISION", 2.0f }, { "FX_PHASER_RATE", 0.22f },
        { "FX_PHASER_DEPTH", 0.58f }, { "FX_PHASER_FREQ", 950.0f }, { "FX_PHASER_FDBK", 0.38f },
        { "FX_PHASER_MIX", 0.50f }, { "FX_PHASER_GAIN", 0.0f }
    }}),
    makePreset("Deep Psy Sweep", std::array<ParamSetting, 8> {{
        { "FX_PHASER_SYNC", 1.0f }, { "FX_PHASER_DIVISION", 1.0f }, { "FX_PHASER_RATE", 0.35f },
        { "FX_PHASER_DEPTH", 0.90f }, { "FX_PHASER_FREQ", 1200.0f }, { "FX_PHASER_FDBK", 0.78f },
        { "FX_PHASER_MIX", 0.68f }, { "FX_PHASER_GAIN", -1.0f }
    }}),
    makePreset("Funky 1/8 Sync", std::array<ParamSetting, 8> {{
        { "FX_PHASER_SYNC", 1.0f }, { "FX_PHASER_DIVISION", 5.0f }, { "FX_PHASER_RATE", 2.00f },
        { "FX_PHASER_DEPTH", 0.72f }, { "FX_PHASER_FREQ", 1450.0f }, { "FX_PHASER_FDBK", 0.55f },
        { "FX_PHASER_MIX", 0.60f }, { "FX_PHASER_GAIN", 0.0f }
    }}),
    makePreset("Negative Hollow", std::array<ParamSetting, 8> {{
        { "FX_PHASER_SYNC", 0.0f }, { "FX_PHASER_DIVISION", 3.0f }, { "FX_PHASER_RATE", 0.45f },
        { "FX_PHASER_DEPTH", 0.76f }, { "FX_PHASER_FREQ", 820.0f }, { "FX_PHASER_FDBK", -0.72f },
        { "FX_PHASER_MIX", 0.58f }, { "FX_PHASER_GAIN", 0.0f }
    }}),
    makePreset("Subtle Pad Sheen", std::array<ParamSetting, 8> {{
        { "FX_PHASER_SYNC", 0.0f }, { "FX_PHASER_DIVISION", 0.0f }, { "FX_PHASER_RATE", 0.14f },
        { "FX_PHASER_DEPTH", 0.36f }, { "FX_PHASER_FREQ", 1800.0f }, { "FX_PHASER_FDBK", 0.22f },
        { "FX_PHASER_MIX", 0.34f }, { "FX_PHASER_GAIN", 0.0f }
    }}),
    makePreset("Fast Rotary Wobble", std::array<ParamSetting, 8> {{
        { "FX_PHASER_SYNC", 0.0f }, { "FX_PHASER_DIVISION", 6.0f }, { "FX_PHASER_RATE", 5.20f },
        { "FX_PHASER_DEPTH", 0.52f }, { "FX_PHASER_FREQ", 1100.0f }, { "FX_PHASER_FDBK", 0.30f },
        { "FX_PHASER_MIX", 0.55f }, { "FX_PHASER_GAIN", 0.0f }
    }}),
    makePreset("Resonant Acid Laser", std::array<ParamSetting, 8> {{
        { "FX_PHASER_SYNC", 1.0f }, { "FX_PHASER_DIVISION", 4.0f }, { "FX_PHASER_RATE", 1.50f },
        { "FX_PHASER_DEPTH", 0.95f }, { "FX_PHASER_FREQ", 1600.0f }, { "FX_PHASER_FDBK", 0.88f },
        { "FX_PHASER_MIX", 0.72f }, { "FX_PHASER_GAIN", -1.5f }
    }}),
    makePreset("Dark Low Notch", std::array<ParamSetting, 8> {{
        { "FX_PHASER_SYNC", 0.0f }, { "FX_PHASER_DIVISION", 2.0f }, { "FX_PHASER_RATE", 0.32f },
        { "FX_PHASER_DEPTH", 0.65f }, { "FX_PHASER_FREQ", 380.0f }, { "FX_PHASER_FDBK", 0.62f },
        { "FX_PHASER_MIX", 0.54f }, { "FX_PHASER_GAIN", 0.0f }
    }}),
    makePreset("Crisp High Sparkle", std::array<ParamSetting, 8> {{
        { "FX_PHASER_SYNC", 0.0f }, { "FX_PHASER_DIVISION", 3.0f }, { "FX_PHASER_RATE", 0.85f },
        { "FX_PHASER_DEPTH", 0.60f }, { "FX_PHASER_FREQ", 3600.0f }, { "FX_PHASER_FDBK", 0.48f },
        { "FX_PHASER_MIX", 0.46f }, { "FX_PHASER_GAIN", 0.0f }
    }}),
    makePreset("4-Bar Epic Rise", std::array<ParamSetting, 8> {{
        { "FX_PHASER_SYNC", 1.0f }, { "FX_PHASER_DIVISION", 0.0f }, { "FX_PHASER_RATE", 0.10f },
        { "FX_PHASER_DEPTH", 0.88f }, { "FX_PHASER_FREQ", 1300.0f }, { "FX_PHASER_FDBK", 0.70f },
        { "FX_PHASER_MIX", 0.64f }, { "FX_PHASER_GAIN", -0.5f }
    }}),
    makePreset("Vocal Throat Phase", std::array<ParamSetting, 8> {{
        { "FX_PHASER_SYNC", 0.0f }, { "FX_PHASER_DIVISION", 4.0f }, { "FX_PHASER_RATE", 0.68f },
        { "FX_PHASER_DEPTH", 0.48f }, { "FX_PHASER_FREQ", 720.0f }, { "FX_PHASER_FDBK", -0.82f },
        { "FX_PHASER_MIX", 0.66f }, { "FX_PHASER_GAIN", 0.0f }
    }}),
    makePreset("Triplet 1/8T Pulse", std::array<ParamSetting, 8> {{
        { "FX_PHASER_SYNC", 1.0f }, { "FX_PHASER_DIVISION", 20.0f }, { "FX_PHASER_RATE", 2.50f },
        { "FX_PHASER_DEPTH", 0.78f }, { "FX_PHASER_FREQ", 1750.0f }, { "FX_PHASER_FDBK", 0.64f },
        { "FX_PHASER_MIX", 0.56f }, { "FX_PHASER_GAIN", 0.0f }
    }})
}};

// =============================================================================
// 6. FLANGER (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kFlangerPresets {{
    makePreset("Classic Jet Plane", std::array<ParamSetting, 7> {{
        { "FX_FLANGER_SYNC", 0.0f }, { "FX_FLANGER_DIVISION", 2.0f }, { "FX_FLANGER_RATE", 0.22f },
        { "FX_FLANGER_DEPTH", 0.78f }, { "FX_FLANGER_FDBK", 0.74f }, { "FX_FLANGER_MIX", 0.56f },
        { "FX_FLANGER_GAIN", -1.0f }
    }}),
    makePreset("Subtle Chorus Flange", std::array<ParamSetting, 7> {{
        { "FX_FLANGER_SYNC", 0.0f }, { "FX_FLANGER_DIVISION", 3.0f }, { "FX_FLANGER_RATE", 0.42f },
        { "FX_FLANGER_DEPTH", 0.34f }, { "FX_FLANGER_FDBK", 0.24f }, { "FX_FLANGER_MIX", 0.38f },
        { "FX_FLANGER_GAIN", 0.0f }
    }}),
    makePreset("Negative Hollow Pipe", std::array<ParamSetting, 7> {{
        { "FX_FLANGER_SYNC", 0.0f }, { "FX_FLANGER_DIVISION", 2.0f }, { "FX_FLANGER_RATE", 0.30f },
        { "FX_FLANGER_DEPTH", 0.68f }, { "FX_FLANGER_FDBK", -0.78f }, { "FX_FLANGER_MIX", 0.60f },
        { "FX_FLANGER_GAIN", 0.0f }
    }}),
    makePreset("Metallic Comb Ring", std::array<ParamSetting, 7> {{
        { "FX_FLANGER_SYNC", 0.0f }, { "FX_FLANGER_DIVISION", 4.0f }, { "FX_FLANGER_RATE", 0.08f },
        { "FX_FLANGER_DEPTH", 0.25f }, { "FX_FLANGER_FDBK", 0.90f }, { "FX_FLANGER_MIX", 0.64f },
        { "FX_FLANGER_GAIN", -2.0f }
    }}),
    makePreset("Synced 1-Bar Whoosh", std::array<ParamSetting, 7> {{
        { "FX_FLANGER_SYNC", 1.0f }, { "FX_FLANGER_DIVISION", 2.0f }, { "FX_FLANGER_RATE", 0.50f },
        { "FX_FLANGER_DEPTH", 0.85f }, { "FX_FLANGER_FDBK", 0.68f }, { "FX_FLANGER_MIX", 0.58f },
        { "FX_FLANGER_GAIN", -1.0f }
    }}),
    makePreset("Fast Wobble Warp", std::array<ParamSetting, 7> {{
        { "FX_FLANGER_SYNC", 0.0f }, { "FX_FLANGER_DIVISION", 5.0f }, { "FX_FLANGER_RATE", 3.40f },
        { "FX_FLANGER_DEPTH", 0.58f }, { "FX_FLANGER_FDBK", 0.55f }, { "FX_FLANGER_MIX", 0.50f },
        { "FX_FLANGER_GAIN", 0.0f }
    }}),
    makePreset("2-Bar Deep Tunnel", std::array<ParamSetting, 7> {{
        { "FX_FLANGER_SYNC", 1.0f }, { "FX_FLANGER_DIVISION", 1.0f }, { "FX_FLANGER_RATE", 0.16f },
        { "FX_FLANGER_DEPTH", 0.92f }, { "FX_FLANGER_FDBK", -0.86f }, { "FX_FLANGER_MIX", 0.68f },
        { "FX_FLANGER_GAIN", -1.0f }
    }}),
    makePreset("Acid Rez Flange", std::array<ParamSetting, 7> {{
        { "FX_FLANGER_SYNC", 1.0f }, { "FX_FLANGER_DIVISION", 4.0f }, { "FX_FLANGER_RATE", 1.00f },
        { "FX_FLANGER_DEPTH", 0.80f }, { "FX_FLANGER_FDBK", 0.84f }, { "FX_FLANGER_MIX", 0.62f },
        { "FX_FLANGER_GAIN", -1.5f }
    }}),
    makePreset("Liquid Detune Motion", std::array<ParamSetting, 7> {{
        { "FX_FLANGER_SYNC", 0.0f }, { "FX_FLANGER_DIVISION", 3.0f }, { "FX_FLANGER_RATE", 0.65f },
        { "FX_FLANGER_DEPTH", 0.52f }, { "FX_FLANGER_FDBK", -0.40f }, { "FX_FLANGER_MIX", 0.48f },
        { "FX_FLANGER_GAIN", 0.0f }
    }}),
    makePreset("Crisp Hi-Edge", std::array<ParamSetting, 7> {{
        { "FX_FLANGER_SYNC", 0.0f }, { "FX_FLANGER_DIVISION", 4.0f }, { "FX_FLANGER_RATE", 1.25f },
        { "FX_FLANGER_DEPTH", 0.42f }, { "FX_FLANGER_FDBK", 0.62f }, { "FX_FLANGER_MIX", 0.44f },
        { "FX_FLANGER_GAIN", 0.0f }
    }}),
    makePreset("Synced 1/8 Chop", std::array<ParamSetting, 7> {{
        { "FX_FLANGER_SYNC", 1.0f }, { "FX_FLANGER_DIVISION", 5.0f }, { "FX_FLANGER_RATE", 2.00f },
        { "FX_FLANGER_DEPTH", 0.72f }, { "FX_FLANGER_FDBK", -0.66f }, { "FX_FLANGER_MIX", 0.52f },
        { "FX_FLANGER_GAIN", 0.0f }
    }}),
    makePreset("Slow Tape Flanger", std::array<ParamSetting, 7> {{
        { "FX_FLANGER_SYNC", 0.0f }, { "FX_FLANGER_DIVISION", 0.0f }, { "FX_FLANGER_RATE", 0.11f },
        { "FX_FLANGER_DEPTH", 0.66f }, { "FX_FLANGER_FDBK", 0.46f }, { "FX_FLANGER_MIX", 0.50f },
        { "FX_FLANGER_GAIN", 0.0f }
    }})
}};

// =============================================================================
// 7. COMPRESSOR (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kCompressorPresets {{
    makePreset("Gentle Mix Glue", std::array<ParamSetting, 6> {{
        { "FX_COMP_THRESH", -14.0f }, { "FX_COMP_RATIO", 2.2f }, { "FX_COMP_ATTACK", 25.0f },
        { "FX_COMP_RELEASE", 160.0f }, { "FX_COMP_MIX", 1.00f }, { "FX_COMP_GAIN", 1.5f }
    }}),
    makePreset("Punchy Attack", std::array<ParamSetting, 6> {{
        { "FX_COMP_THRESH", -18.0f }, { "FX_COMP_RATIO", 4.5f }, { "FX_COMP_ATTACK", 28.0f },
        { "FX_COMP_RELEASE", 90.0f }, { "FX_COMP_MIX", 1.00f }, { "FX_COMP_GAIN", 3.0f }
    }}),
    makePreset("NY Parallel Smash", std::array<ParamSetting, 6> {{
        { "FX_COMP_THRESH", -30.0f }, { "FX_COMP_RATIO", 10.0f }, { "FX_COMP_ATTACK", 3.5f },
        { "FX_COMP_RELEASE", 85.0f }, { "FX_COMP_MIX", 0.42f }, { "FX_COMP_GAIN", 4.0f }
    }}),
    makePreset("Tight Bass Leveler", std::array<ParamSetting, 6> {{
        { "FX_COMP_THRESH", -20.0f }, { "FX_COMP_RATIO", 5.0f }, { "FX_COMP_ATTACK", 12.0f },
        { "FX_COMP_RELEASE", 110.0f }, { "FX_COMP_MIX", 1.00f }, { "FX_COMP_GAIN", 3.5f }
    }}),
    makePreset("Lead Sustain Lift", std::array<ParamSetting, 6> {{
        { "FX_COMP_THRESH", -24.0f }, { "FX_COMP_RATIO", 6.0f }, { "FX_COMP_ATTACK", 8.0f },
        { "FX_COMP_RELEASE", 220.0f }, { "FX_COMP_MIX", 0.85f }, { "FX_COMP_GAIN", 4.5f }
    }}),
    makePreset("Brickwall Catch", std::array<ParamSetting, 6> {{
        { "FX_COMP_THRESH", -8.0f }, { "FX_COMP_RATIO", 18.0f }, { "FX_COMP_ATTACK", 0.5f },
        { "FX_COMP_RELEASE", 60.0f }, { "FX_COMP_MIX", 1.00f }, { "FX_COMP_GAIN", 1.0f }
    }}),
    makePreset("Snappy Pluck Pop", std::array<ParamSetting, 6> {{
        { "FX_COMP_THRESH", -16.0f }, { "FX_COMP_RATIO", 4.0f }, { "FX_COMP_ATTACK", 38.0f },
        { "FX_COMP_RELEASE", 65.0f }, { "FX_COMP_MIX", 1.00f }, { "FX_COMP_GAIN", 2.5f }
    }}),
    makePreset("Optical Smooth", std::array<ParamSetting, 6> {{
        { "FX_COMP_THRESH", -20.0f }, { "FX_COMP_RATIO", 3.0f }, { "FX_COMP_ATTACK", 18.0f },
        { "FX_COMP_RELEASE", 320.0f }, { "FX_COMP_MIX", 1.00f }, { "FX_COMP_GAIN", 2.5f }
    }}),
    makePreset("Pumping Club Bus", std::array<ParamSetting, 6> {{
        { "FX_COMP_THRESH", -24.0f }, { "FX_COMP_RATIO", 7.0f }, { "FX_COMP_ATTACK", 14.0f },
        { "FX_COMP_RELEASE", 280.0f }, { "FX_COMP_MIX", 0.90f }, { "FX_COMP_GAIN", 4.0f }
    }}),
    makePreset("Soft Pad Tamer", std::array<ParamSetting, 6> {{
        { "FX_COMP_THRESH", -18.0f }, { "FX_COMP_RATIO", 2.5f }, { "FX_COMP_ATTACK", 45.0f },
        { "FX_COMP_RELEASE", 420.0f }, { "FX_COMP_MIX", 0.75f }, { "FX_COMP_GAIN", 1.5f }
    }}),
    makePreset("Aggressive Squash", std::array<ParamSetting, 6> {{
        { "FX_COMP_THRESH", -32.0f }, { "FX_COMP_RATIO", 14.0f }, { "FX_COMP_ATTACK", 1.5f },
        { "FX_COMP_RELEASE", 70.0f }, { "FX_COMP_MIX", 0.85f }, { "FX_COMP_GAIN", 6.0f }
    }}),
    makePreset("Transparent Peak Trim", std::array<ParamSetting, 6> {{
        { "FX_COMP_THRESH", -10.0f }, { "FX_COMP_RATIO", 3.5f }, { "FX_COMP_ATTACK", 2.0f },
        { "FX_COMP_RELEASE", 50.0f }, { "FX_COMP_MIX", 1.00f }, { "FX_COMP_GAIN", 1.0f }
    }})
}};

// =============================================================================
// 8. 3-BAND EQ (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kEqPresets {{
    makePreset("Sub Weight Boost", std::array<ParamSetting, 5> {{
        { "FX_EQ_LOW", 5.5f }, { "FX_EQ_MID", -1.5f }, { "FX_EQ_MIDFREQ", 420.0f },
        { "FX_EQ_HIGH", 0.5f }, { "FX_EQ_GAIN", -1.0f }
    }}),
    makePreset("Air & Sparkle", std::array<ParamSetting, 5> {{
        { "FX_EQ_LOW", -1.0f }, { "FX_EQ_MID", 1.0f }, { "FX_EQ_MIDFREQ", 3200.0f },
        { "FX_EQ_HIGH", 6.0f }, { "FX_EQ_GAIN", -1.0f }
    }}),
    makePreset("Club Smile Curve", std::array<ParamSetting, 5> {{
        { "FX_EQ_LOW", 4.5f }, { "FX_EQ_MID", -4.0f }, { "FX_EQ_MIDFREQ", 850.0f },
        { "FX_EQ_HIGH", 4.0f }, { "FX_EQ_GAIN", -1.0f }
    }}),
    makePreset("Midrange Presence", std::array<ParamSetting, 5> {{
        { "FX_EQ_LOW", -2.0f }, { "FX_EQ_MID", 5.0f }, { "FX_EQ_MIDFREQ", 1800.0f },
        { "FX_EQ_HIGH", 1.5f }, { "FX_EQ_GAIN", -1.5f }
    }}),
    makePreset("Mud Cleanup", std::array<ParamSetting, 5> {{
        { "FX_EQ_LOW", -1.5f }, { "FX_EQ_MID", -5.5f }, { "FX_EQ_MIDFREQ", 310.0f },
        { "FX_EQ_HIGH", 2.0f }, { "FX_EQ_GAIN", 1.0f }
    }}),
    makePreset("Telephone Band", std::array<ParamSetting, 5> {{
        { "FX_EQ_LOW", -14.0f }, { "FX_EQ_MID", 8.5f }, { "FX_EQ_MIDFREQ", 1450.0f },
        { "FX_EQ_HIGH", -14.0f }, { "FX_EQ_GAIN", 1.0f }
    }}),
    makePreset("Warm Vintage Dark", std::array<ParamSetting, 5> {{
        { "FX_EQ_LOW", 3.5f }, { "FX_EQ_MID", 1.5f }, { "FX_EQ_MIDFREQ", 520.0f },
        { "FX_EQ_HIGH", -6.5f }, { "FX_EQ_GAIN", 0.0f }
    }}),
    makePreset("Acid Mid Bite", std::array<ParamSetting, 5> {{
        { "FX_EQ_LOW", 2.0f }, { "FX_EQ_MID", 7.0f }, { "FX_EQ_MIDFREQ", 1150.0f },
        { "FX_EQ_HIGH", -2.0f }, { "FX_EQ_GAIN", -2.0f }
    }}),
    makePreset("Tight High-Pass Shelf", std::array<ParamSetting, 5> {{
        { "FX_EQ_LOW", -12.0f }, { "FX_EQ_MID", 0.5f }, { "FX_EQ_MIDFREQ", 1200.0f },
        { "FX_EQ_HIGH", 2.5f }, { "FX_EQ_GAIN", 1.0f }
    }}),
    makePreset("Lead Cut-Through", std::array<ParamSetting, 5> {{
        { "FX_EQ_LOW", -3.5f }, { "FX_EQ_MID", 4.5f }, { "FX_EQ_MIDFREQ", 2800.0f },
        { "FX_EQ_HIGH", 3.5f }, { "FX_EQ_GAIN", -1.5f }
    }}),
    makePreset("Hollow Scoop", std::array<ParamSetting, 5> {{
        { "FX_EQ_LOW", 3.0f }, { "FX_EQ_MID", -9.0f }, { "FX_EQ_MIDFREQ", 950.0f },
        { "FX_EQ_HIGH", 5.0f }, { "FX_EQ_GAIN", 0.0f }
    }}),
    makePreset("Lo-Fi Radio", std::array<ParamSetting, 5> {{
        { "FX_EQ_LOW", -10.0f }, { "FX_EQ_MID", 6.0f }, { "FX_EQ_MIDFREQ", 2200.0f },
        { "FX_EQ_HIGH", -11.0f }, { "FX_EQ_GAIN", 1.5f }
    }})
}};

// =============================================================================
// 9. BITCRUSHER (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kCrushPresets {{
    makePreset("12-Bit Vintage Sampler", std::array<ParamSetting, 4> {{
        { "FX_CRUSH_BITS", 12.0f }, { "FX_CRUSH_RATE", 0.16f }, { "FX_CRUSH_MIX", 0.72f }, { "FX_CRUSH_GAIN", 0.0f }
    }}),
    makePreset("8-Bit Arcade", std::array<ParamSetting, 4> {{
        { "FX_CRUSH_BITS", 8.0f }, { "FX_CRUSH_RATE", 0.34f }, { "FX_CRUSH_MIX", 0.85f }, { "FX_CRUSH_GAIN", -0.5f }
    }}),
    makePreset("Subtle Digital Sheen", std::array<ParamSetting, 4> {{
        { "FX_CRUSH_BITS", 13.5f }, { "FX_CRUSH_RATE", 0.10f }, { "FX_CRUSH_MIX", 0.42f }, { "FX_CRUSH_GAIN", 0.0f }
    }}),
    makePreset("Crisp Aliasing", std::array<ParamSetting, 4> {{
        { "FX_CRUSH_BITS", 14.0f }, { "FX_CRUSH_RATE", 0.56f }, { "FX_CRUSH_MIX", 0.70f }, { "FX_CRUSH_GAIN", -0.5f }
    }}),
    makePreset("Parallel Crunch Top", std::array<ParamSetting, 4> {{
        { "FX_CRUSH_BITS", 6.0f }, { "FX_CRUSH_RATE", 0.42f }, { "FX_CRUSH_MIX", 0.35f }, { "FX_CRUSH_GAIN", 0.0f }
    }}),
    makePreset("4-Bit Industrial", std::array<ParamSetting, 4> {{
        { "FX_CRUSH_BITS", 4.0f }, { "FX_CRUSH_RATE", 0.48f }, { "FX_CRUSH_MIX", 0.88f }, { "FX_CRUSH_GAIN", -2.0f }
    }}),
    makePreset("Robotic Ring Alias", std::array<ParamSetting, 4> {{
        { "FX_CRUSH_BITS", 9.0f }, { "FX_CRUSH_RATE", 0.72f }, { "FX_CRUSH_MIX", 0.80f }, { "FX_CRUSH_GAIN", -1.0f }
    }}),
    makePreset("Lo-Fi Telephone", std::array<ParamSetting, 4> {{
        { "FX_CRUSH_BITS", 7.0f }, { "FX_CRUSH_RATE", 0.45f }, { "FX_CRUSH_MIX", 0.92f }, { "FX_CRUSH_GAIN", -1.0f }
    }}),
    makePreset("Retro Console 6-Bit", std::array<ParamSetting, 4> {{
        { "FX_CRUSH_BITS", 6.0f }, { "FX_CRUSH_RATE", 0.28f }, { "FX_CRUSH_MIX", 0.90f }, { "FX_CRUSH_GAIN", -1.0f }
    }}),
    makePreset("VHS Dirty DAC", std::array<ParamSetting, 4> {{
        { "FX_CRUSH_BITS", 10.5f }, { "FX_CRUSH_RATE", 0.24f }, { "FX_CRUSH_MIX", 0.58f }, { "FX_CRUSH_GAIN", 0.0f }
    }}),
    makePreset("Extreme 2-Bit Destroy", std::array<ParamSetting, 4> {{
        { "FX_CRUSH_BITS", 2.4f }, { "FX_CRUSH_RATE", 0.65f }, { "FX_CRUSH_MIX", 0.95f }, { "FX_CRUSH_GAIN", -3.0f }
    }}),
    makePreset("Ultra-Low Sample Hold", std::array<ParamSetting, 4> {{
        { "FX_CRUSH_BITS", 11.0f }, { "FX_CRUSH_RATE", 0.88f }, { "FX_CRUSH_MIX", 0.82f }, { "FX_CRUSH_GAIN", -1.5f }
    }})
}};

// =============================================================================
// 10. TREMOLO / PAN (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kTremoloPresets {{
    makePreset("Soft Amp Tremolo", std::array<ParamSetting, 7> {{
        { "FX_TREM_SYNC", 0.0f }, { "FX_TREM_DIVISION", 5.0f }, { "FX_TREM_RATE", 4.50f },
        { "FX_TREM_DEPTH", 0.52f }, { "FX_TREM_STEREO", 0.00f }, { "FX_TREM_SHAPE", 0.10f },
        { "FX_TREM_GAIN", 1.0f }
    }}),
    makePreset("Trance Chop 1/16", std::array<ParamSetting, 7> {{
        { "FX_TREM_SYNC", 1.0f }, { "FX_TREM_DIVISION", 6.0f }, { "FX_TREM_RATE", 8.00f },
        { "FX_TREM_DEPTH", 0.92f }, { "FX_TREM_STEREO", 0.00f }, { "FX_TREM_SHAPE", 0.88f },
        { "FX_TREM_GAIN", 2.0f }
    }}),
    makePreset("Auto-Pan 1/8", std::array<ParamSetting, 7> {{
        { "FX_TREM_SYNC", 1.0f }, { "FX_TREM_DIVISION", 5.0f }, { "FX_TREM_RATE", 4.00f },
        { "FX_TREM_DEPTH", 0.78f }, { "FX_TREM_STEREO", 1.00f }, { "FX_TREM_SHAPE", 0.15f },
        { "FX_TREM_GAIN", 1.5f }
    }}),
    makePreset("Slow Stereo Swell", std::array<ParamSetting, 7> {{
        { "FX_TREM_SYNC", 1.0f }, { "FX_TREM_DIVISION", 2.0f }, { "FX_TREM_RATE", 0.50f },
        { "FX_TREM_DEPTH", 0.65f }, { "FX_TREM_STEREO", 0.85f }, { "FX_TREM_SHAPE", 0.00f },
        { "FX_TREM_GAIN", 1.0f }
    }}),
    makePreset("Helicopter Blades", std::array<ParamSetting, 7> {{
        { "FX_TREM_SYNC", 0.0f }, { "FX_TREM_DIVISION", 7.0f }, { "FX_TREM_RATE", 11.50f },
        { "FX_TREM_DEPTH", 0.96f }, { "FX_TREM_STEREO", 0.25f }, { "FX_TREM_SHAPE", 0.95f },
        { "FX_TREM_GAIN", 2.0f }
    }}),
    makePreset("Quarter Sidechain Pump", std::array<ParamSetting, 7> {{
        { "FX_TREM_SYNC", 1.0f }, { "FX_TREM_DIVISION", 4.0f }, { "FX_TREM_RATE", 2.00f },
        { "FX_TREM_DEPTH", 0.80f }, { "FX_TREM_STEREO", 0.00f }, { "FX_TREM_SHAPE", 0.42f },
        { "FX_TREM_GAIN", 1.5f }
    }}),
    makePreset("Triplet 1/8T Bounce", std::array<ParamSetting, 7> {{
        { "FX_TREM_SYNC", 1.0f }, { "FX_TREM_DIVISION", 20.0f }, { "FX_TREM_RATE", 6.00f },
        { "FX_TREM_DEPTH", 0.82f }, { "FX_TREM_STEREO", 0.70f }, { "FX_TREM_SHAPE", 0.55f },
        { "FX_TREM_GAIN", 1.5f }
    }}),
    makePreset("Hard Square Ping-Pong", std::array<ParamSetting, 7> {{
        { "FX_TREM_SYNC", 1.0f }, { "FX_TREM_DIVISION", 6.0f }, { "FX_TREM_RATE", 8.00f },
        { "FX_TREM_DEPTH", 0.95f }, { "FX_TREM_STEREO", 1.00f }, { "FX_TREM_SHAPE", 0.92f },
        { "FX_TREM_GAIN", 2.0f }
    }}),
    makePreset("Dotted 1/8 Pan", std::array<ParamSetting, 7> {{
        { "FX_TREM_SYNC", 1.0f }, { "FX_TREM_DIVISION", 14.0f }, { "FX_TREM_RATE", 3.00f },
        { "FX_TREM_DEPTH", 0.72f }, { "FX_TREM_STEREO", 0.95f }, { "FX_TREM_SHAPE", 0.28f },
        { "FX_TREM_GAIN", 1.0f }
    }}),
    makePreset("Fast Ring-Trem 18Hz", std::array<ParamSetting, 7> {{
        { "FX_TREM_SYNC", 0.0f }, { "FX_TREM_DIVISION", 7.0f }, { "FX_TREM_RATE", 18.00f },
        { "FX_TREM_DEPTH", 0.88f }, { "FX_TREM_STEREO", 0.45f }, { "FX_TREM_SHAPE", 0.30f },
        { "FX_TREM_GAIN", 1.5f }
    }}),
    makePreset("Subtle Pad Breath", std::array<ParamSetting, 7> {{
        { "FX_TREM_SYNC", 0.0f }, { "FX_TREM_DIVISION", 1.0f }, { "FX_TREM_RATE", 0.85f },
        { "FX_TREM_DEPTH", 0.30f }, { "FX_TREM_STEREO", 0.60f }, { "FX_TREM_SHAPE", 0.00f },
        { "FX_TREM_GAIN", 0.5f }
    }}),
    makePreset("1/32 Stutter Pan", std::array<ParamSetting, 7> {{
        { "FX_TREM_SYNC", 1.0f }, { "FX_TREM_DIVISION", 7.0f }, { "FX_TREM_RATE", 14.00f },
        { "FX_TREM_DEPTH", 0.90f }, { "FX_TREM_STEREO", 1.00f }, { "FX_TREM_SHAPE", 0.82f },
        { "FX_TREM_GAIN", 2.0f }
    }})
}};

// =============================================================================
// 11. FILTER (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kFilterPresets {{
    makePreset("Warm Ladder LP", std::array<ParamSetting, 8> {{
        { "FX_FILTER_TYPE", 4.0f }, { "FX_FILTER_SLOPE", 1.0f }, { "FX_FILTER_CUTOFF", 1450.0f },
        { "FX_FILTER_RES", 0.28f }, { "FX_FILTER_DRIVE", 4.5f }, { "FX_FILTER_FAT", 0.45f },
        { "FX_FILTER_MIX", 1.00f }, { "FX_FILTER_GAIN", 0.0f }
    }}),
    makePreset("Acid Squelch LP", std::array<ParamSetting, 8> {{
        { "FX_FILTER_TYPE", 5.0f }, { "FX_FILTER_SLOPE", 3.0f }, { "FX_FILTER_CUTOFF", 920.0f },
        { "FX_FILTER_RES", 0.76f }, { "FX_FILTER_DRIVE", 10.0f }, { "FX_FILTER_FAT", 0.55f },
        { "FX_FILTER_MIX", 1.00f }, { "FX_FILTER_GAIN", -1.5f }
    }}),
    makePreset("Clean High-Pass", std::array<ParamSetting, 8> {{
        { "FX_FILTER_TYPE", 1.0f }, { "FX_FILTER_SLOPE", 0.0f }, { "FX_FILTER_CUTOFF", 280.0f },
        { "FX_FILTER_RES", 0.14f }, { "FX_FILTER_DRIVE", 0.0f }, { "FX_FILTER_FAT", 0.00f },
        { "FX_FILTER_MIX", 1.00f }, { "FX_FILTER_GAIN", 0.0f }
    }}),
    makePreset("Vocal Formant Sweep", std::array<ParamSetting, 8> {{
        { "FX_FILTER_TYPE", 11.0f }, { "FX_FILTER_SLOPE", 0.0f }, { "FX_FILTER_CUTOFF", 1100.0f },
        { "FX_FILTER_RES", 0.62f }, { "FX_FILTER_DRIVE", 3.0f }, { "FX_FILTER_FAT", 0.20f },
        { "FX_FILTER_MIX", 0.82f }, { "FX_FILTER_GAIN", 0.0f }
    }}),
    makePreset("Bandpass Radio", std::array<ParamSetting, 8> {{
        { "FX_FILTER_TYPE", 2.0f }, { "FX_FILTER_SLOPE", 1.0f }, { "FX_FILTER_CUTOFF", 1350.0f },
        { "FX_FILTER_RES", 0.42f }, { "FX_FILTER_DRIVE", 6.0f }, { "FX_FILTER_FAT", 0.00f },
        { "FX_FILTER_MIX", 1.00f }, { "FX_FILTER_GAIN", 2.0f }
    }}),
    makePreset("Comb Metallic Ring", std::array<ParamSetting, 8> {{
        { "FX_FILTER_TYPE", 9.0f }, { "FX_FILTER_SLOPE", 0.0f }, { "FX_FILTER_CUTOFF", 440.0f },
        { "FX_FILTER_RES", 0.72f }, { "FX_FILTER_DRIVE", 2.0f }, { "FX_FILTER_FAT", 0.15f },
        { "FX_FILTER_MIX", 0.62f }, { "FX_FILTER_GAIN", -1.0f }
    }}),
    makePreset("Neuro Triple Notch", std::array<ParamSetting, 8> {{
        { "FX_FILTER_TYPE", 32.0f }, { "FX_FILTER_SLOPE", 0.0f }, { "FX_FILTER_CUTOFF", 880.0f },
        { "FX_FILTER_RES", 0.68f }, { "FX_FILTER_DRIVE", 5.0f }, { "FX_FILTER_FAT", 0.30f },
        { "FX_FILTER_MIX", 0.85f }, { "FX_FILTER_GAIN", 0.0f }
    }}),
    makePreset("Screaming Drive LP", std::array<ParamSetting, 8> {{
        { "FX_FILTER_TYPE", 19.0f }, { "FX_FILTER_SLOPE", 1.0f }, { "FX_FILTER_CUTOFF", 1800.0f },
        { "FX_FILTER_RES", 0.66f }, { "FX_FILTER_DRIVE", 14.0f }, { "FX_FILTER_FAT", 0.60f },
        { "FX_FILTER_MIX", 0.90f }, { "FX_FILTER_GAIN", -2.5f }
    }}),
    makePreset("Silk Air Shelf", std::array<ParamSetting, 8> {{
        { "FX_FILTER_TYPE", 29.0f }, { "FX_FILTER_SLOPE", 2.0f }, { "FX_FILTER_CUTOFF", 3200.0f },
        { "FX_FILTER_RES", 0.22f }, { "FX_FILTER_DRIVE", 1.5f }, { "FX_FILTER_FAT", 0.10f },
        { "FX_FILTER_MIX", 0.65f }, { "FX_FILTER_GAIN", 0.0f }
    }}),
    makePreset("Twin Peak Psy", std::array<ParamSetting, 8> {{
        { "FX_FILTER_TYPE", 16.0f }, { "FX_FILTER_SLOPE", 1.0f }, { "FX_FILTER_CUTOFF", 1250.0f },
        { "FX_FILTER_RES", 0.70f }, { "FX_FILTER_DRIVE", 6.5f }, { "FX_FILTER_FAT", 0.35f },
        { "FX_FILTER_MIX", 0.80f }, { "FX_FILTER_GAIN", -1.0f }
    }}),
    makePreset("8-Pole Phaser Comb", std::array<ParamSetting, 8> {{
        { "FX_FILTER_TYPE", 36.0f }, { "FX_FILTER_SLOPE", 0.0f }, { "FX_FILTER_CUTOFF", 1100.0f },
        { "FX_FILTER_RES", 0.64f }, { "FX_FILTER_DRIVE", 2.5f }, { "FX_FILTER_FAT", 0.15f },
        { "FX_FILTER_MIX", 0.72f }, { "FX_FILTER_GAIN", 0.0f }
    }}),
    makePreset("Sub-Zero Deep LP", std::array<ParamSetting, 8> {{
        { "FX_FILTER_TYPE", 21.0f }, { "FX_FILTER_SLOPE", 4.0f }, { "FX_FILTER_CUTOFF", 520.0f },
        { "FX_FILTER_RES", 0.32f }, { "FX_FILTER_DRIVE", 4.0f }, { "FX_FILTER_FAT", 0.75f },
        { "FX_FILTER_MIX", 1.00f }, { "FX_FILTER_GAIN", 0.0f }
    }})
}};

// =============================================================================
// 12. TAPE / VINYL (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kTapePresets {{
    makePreset("Classic Turntable Brake", std::array<ParamSetting, 6> {{
        { "FX_TAPE_MODE", 0.0f }, { "FX_TAPE_SPEED", 0.45f }, { "FX_TAPE_CURVE", 0.55f },
        { "FX_TAPE_FLUTTER", 0.20f }, { "FX_TAPE_MIX", 1.00f }, { "FX_TAPE_GAIN", 0.0f }
    }}),
    makePreset("Quick Power-Off", std::array<ParamSetting, 6> {{
        { "FX_TAPE_MODE", 0.0f }, { "FX_TAPE_SPEED", 0.78f }, { "FX_TAPE_CURVE", 0.75f },
        { "FX_TAPE_FLUTTER", 0.10f }, { "FX_TAPE_MIX", 1.00f }, { "FX_TAPE_GAIN", 0.0f }
    }}),
    makePreset("Slow Reel Shutdown", std::array<ParamSetting, 6> {{
        { "FX_TAPE_MODE", 0.0f }, { "FX_TAPE_SPEED", 0.20f }, { "FX_TAPE_CURVE", 0.35f },
        { "FX_TAPE_FLUTTER", 0.38f }, { "FX_TAPE_MIX", 1.00f }, { "FX_TAPE_GAIN", 0.0f }
    }}),
    makePreset("Vinyl Spin-Up", std::array<ParamSetting, 6> {{
        { "FX_TAPE_MODE", 1.0f }, { "FX_TAPE_SPEED", 0.52f }, { "FX_TAPE_CURVE", 0.60f },
        { "FX_TAPE_FLUTTER", 0.18f }, { "FX_TAPE_MIX", 1.00f }, { "FX_TAPE_GAIN", 0.0f }
    }}),
    makePreset("Fast Motor Launch", std::array<ParamSetting, 6> {{
        { "FX_TAPE_MODE", 1.0f }, { "FX_TAPE_SPEED", 0.84f }, { "FX_TAPE_CURVE", 0.82f },
        { "FX_TAPE_FLUTTER", 0.12f }, { "FX_TAPE_MIX", 0.90f }, { "FX_TAPE_GAIN", 0.0f }
    }}),
    makePreset("Half-Speed Dark Trap", std::array<ParamSetting, 6> {{
        { "FX_TAPE_MODE", 2.0f }, { "FX_TAPE_SPEED", 0.50f }, { "FX_TAPE_CURVE", 0.50f },
        { "FX_TAPE_FLUTTER", 0.25f }, { "FX_TAPE_MIX", 1.00f }, { "FX_TAPE_GAIN", 0.0f }
    }}),
    makePreset("Half-Speed Parallel", std::array<ParamSetting, 6> {{
        { "FX_TAPE_MODE", 2.0f }, { "FX_TAPE_SPEED", 0.40f }, { "FX_TAPE_CURVE", 0.45f },
        { "FX_TAPE_FLUTTER", 0.32f }, { "FX_TAPE_MIX", 0.48f }, { "FX_TAPE_GAIN", 0.0f }
    }}),
    makePreset("DJ Baby Scratch", std::array<ParamSetting, 6> {{
        { "FX_TAPE_MODE", 3.0f }, { "FX_TAPE_SPEED", 0.62f }, { "FX_TAPE_CURVE", 0.65f },
        { "FX_TAPE_FLUTTER", 0.15f }, { "FX_TAPE_MIX", 0.95f }, { "FX_TAPE_GAIN", 0.0f }
    }}),
    makePreset("Wild Backspin", std::array<ParamSetting, 6> {{
        { "FX_TAPE_MODE", 3.0f }, { "FX_TAPE_SPEED", 0.88f }, { "FX_TAPE_CURVE", 0.90f },
        { "FX_TAPE_FLUTTER", 0.28f }, { "FX_TAPE_MIX", 1.00f }, { "FX_TAPE_GAIN", 0.0f }
    }}),
    makePreset("Reverse Tape Swell", std::array<ParamSetting, 6> {{
        { "FX_TAPE_MODE", 4.0f }, { "FX_TAPE_SPEED", 0.42f }, { "FX_TAPE_CURVE", 0.50f },
        { "FX_TAPE_FLUTTER", 0.26f }, { "FX_TAPE_MIX", 0.85f }, { "FX_TAPE_GAIN", 0.0f }
    }}),
    makePreset("Ghost Reverse Layer", std::array<ParamSetting, 6> {{
        { "FX_TAPE_MODE", 4.0f }, { "FX_TAPE_SPEED", 0.68f }, { "FX_TAPE_CURVE", 0.40f },
        { "FX_TAPE_FLUTTER", 0.48f }, { "FX_TAPE_MIX", 0.45f }, { "FX_TAPE_GAIN", 0.0f }
    }}),
    makePreset("Warped Cassette Wobble", std::array<ParamSetting, 6> {{
        { "FX_TAPE_MODE", 0.0f }, { "FX_TAPE_SPEED", 0.15f }, { "FX_TAPE_CURVE", 0.22f },
        { "FX_TAPE_FLUTTER", 0.86f }, { "FX_TAPE_MIX", 0.65f }, { "FX_TAPE_GAIN", 0.0f }
    }})
}};

// =============================================================================
// 13. STUTTER (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kStutterPresets {{
    makePreset("1/16 Clean Repeat", std::array<ParamSetting, 7> {{
        { "FX_STUTTER_MODE", 0.0f }, { "FX_STUTTER_RATE", 0.50f }, { "FX_STUTTER_GATE", 0.85f },
        { "FX_STUTTER_PITCH", 0.0f }, { "FX_STUTTER_FDBK", 0.35f }, { "FX_STUTTER_MIX", 1.00f },
        { "FX_STUTTER_GAIN", 0.0f }
    }}),
    makePreset("Machine Gun 1/32", std::array<ParamSetting, 7> {{
        { "FX_STUTTER_MODE", 0.0f }, { "FX_STUTTER_RATE", 0.84f }, { "FX_STUTTER_GATE", 0.62f },
        { "FX_STUTTER_PITCH", 0.0f }, { "FX_STUTTER_FDBK", 0.68f }, { "FX_STUTTER_MIX", 1.00f },
        { "FX_STUTTER_GAIN", 0.0f }
    }}),
    makePreset("Rising Pitch Roll", std::array<ParamSetting, 7> {{
        { "FX_STUTTER_MODE", 1.0f }, { "FX_STUTTER_RATE", 0.64f }, { "FX_STUTTER_GATE", 0.80f },
        { "FX_STUTTER_PITCH", 5.0f }, { "FX_STUTTER_FDBK", 0.55f }, { "FX_STUTTER_MIX", 0.90f },
        { "FX_STUTTER_GAIN", 0.0f }
    }}),
    makePreset("Octave Climb Shred", std::array<ParamSetting, 7> {{
        { "FX_STUTTER_MODE", 1.0f }, { "FX_STUTTER_RATE", 0.78f }, { "FX_STUTTER_GATE", 0.72f },
        { "FX_STUTTER_PITCH", 12.0f }, { "FX_STUTTER_FDBK", 0.72f }, { "FX_STUTTER_MIX", 0.85f },
        { "FX_STUTTER_GAIN", -0.5f }
    }}),
    makePreset("Falling Tape Dive", std::array<ParamSetting, 7> {{
        { "FX_STUTTER_MODE", 2.0f }, { "FX_STUTTER_RATE", 0.58f }, { "FX_STUTTER_GATE", 0.86f },
        { "FX_STUTTER_PITCH", -7.0f }, { "FX_STUTTER_FDBK", 0.60f }, { "FX_STUTTER_MIX", 0.92f },
        { "FX_STUTTER_GAIN", 0.0f }
    }}),
    makePreset("Sub Drop Stutter", std::array<ParamSetting, 7> {{
        { "FX_STUTTER_MODE", 2.0f }, { "FX_STUTTER_RATE", 0.42f }, { "FX_STUTTER_GATE", 0.92f },
        { "FX_STUTTER_PITCH", -12.0f }, { "FX_STUTTER_FDBK", 0.48f }, { "FX_STUTTER_MIX", 0.80f },
        { "FX_STUTTER_GAIN", 0.0f }
    }}),
    makePreset("Reverse Glitch Chop", std::array<ParamSetting, 7> {{
        { "FX_STUTTER_MODE", 3.0f }, { "FX_STUTTER_RATE", 0.52f }, { "FX_STUTTER_GATE", 0.78f },
        { "FX_STUTTER_PITCH", 0.0f }, { "FX_STUTTER_FDBK", 0.45f }, { "FX_STUTTER_MIX", 0.88f },
        { "FX_STUTTER_GAIN", 0.0f }
    }}),
    makePreset("Reverse Psy Swirl", std::array<ParamSetting, 7> {{
        { "FX_STUTTER_MODE", 3.0f }, { "FX_STUTTER_RATE", 0.72f }, { "FX_STUTTER_GATE", 0.66f },
        { "FX_STUTTER_PITCH", 7.0f }, { "FX_STUTTER_FDBK", 0.64f }, { "FX_STUTTER_MIX", 0.74f },
        { "FX_STUTTER_GAIN", 0.0f }
    }}),
    makePreset("Drill Chaos", std::array<ParamSetting, 7> {{
        { "FX_STUTTER_MODE", 4.0f }, { "FX_STUTTER_RATE", 0.70f }, { "FX_STUTTER_GATE", 0.70f },
        { "FX_STUTTER_PITCH", 3.0f }, { "FX_STUTTER_FDBK", 0.76f }, { "FX_STUTTER_MIX", 0.95f },
        { "FX_STUTTER_GAIN", -0.5f }
    }}),
    makePreset("Tight Staccato Stabs", std::array<ParamSetting, 7> {{
        { "FX_STUTTER_MODE", 0.0f }, { "FX_STUTTER_RATE", 0.60f }, { "FX_STUTTER_GATE", 0.30f },
        { "FX_STUTTER_PITCH", 0.0f }, { "FX_STUTTER_FDBK", 0.40f }, { "FX_STUTTER_MIX", 0.90f },
        { "FX_STUTTER_GAIN", 0.5f }
    }}),
    makePreset("Subtle Ghost Repeats", std::array<ParamSetting, 7> {{
        { "FX_STUTTER_MODE", 0.0f }, { "FX_STUTTER_RATE", 0.46f }, { "FX_STUTTER_GATE", 0.75f },
        { "FX_STUTTER_PITCH", 0.0f }, { "FX_STUTTER_FDBK", 0.30f }, { "FX_STUTTER_MIX", 0.40f },
        { "FX_STUTTER_GAIN", 0.0f }
    }}),
    makePreset("Micro Drill Buzz", std::array<ParamSetting, 7> {{
        { "FX_STUTTER_MODE", 4.0f }, { "FX_STUTTER_RATE", 0.94f }, { "FX_STUTTER_GATE", 0.54f },
        { "FX_STUTTER_PITCH", -3.0f }, { "FX_STUTTER_FDBK", 0.84f }, { "FX_STUTTER_MIX", 0.82f },
        { "FX_STUTTER_GAIN", -1.0f }
    }})
}};

// =============================================================================
// 14. GRAIN (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kGranularPresets {{
    makePreset("Ambient Cloud", std::array<ParamSetting, 9> {{
        { "FX_GRAIN_MODE", 0.0f }, { "FX_GRAIN_SIZE", 115.0f }, { "FX_GRAIN_DENSITY", 0.82f },
        { "FX_GRAIN_PITCH", 0.0f }, { "FX_GRAIN_SCATTER", 0.45f }, { "FX_GRAIN_FDBK", 0.42f },
        { "FX_GRAIN_SPREAD", 0.85f }, { "FX_GRAIN_MIX", 0.52f }, { "FX_GRAIN_GAIN", 0.0f }
    }}),
    makePreset("Crystal Reverse", std::array<ParamSetting, 9> {{
        { "FX_GRAIN_MODE", 1.0f }, { "FX_GRAIN_SIZE", 90.0f }, { "FX_GRAIN_DENSITY", 0.75f },
        { "FX_GRAIN_PITCH", 12.0f }, { "FX_GRAIN_SCATTER", 0.38f }, { "FX_GRAIN_FDBK", 0.48f },
        { "FX_GRAIN_SPREAD", 0.90f }, { "FX_GRAIN_MIX", 0.46f }, { "FX_GRAIN_GAIN", -0.5f }
    }}),
    makePreset("Lush Time Stretch", std::array<ParamSetting, 9> {{
        { "FX_GRAIN_MODE", 2.0f }, { "FX_GRAIN_SIZE", 160.0f }, { "FX_GRAIN_DENSITY", 0.92f },
        { "FX_GRAIN_PITCH", 0.0f }, { "FX_GRAIN_SCATTER", 0.22f }, { "FX_GRAIN_FDBK", 0.52f },
        { "FX_GRAIN_SPREAD", 0.70f }, { "FX_GRAIN_MIX", 0.60f }, { "FX_GRAIN_GAIN", 0.0f }
    }}),
    makePreset("Octave Up Shimmer", std::array<ParamSetting, 9> {{
        { "FX_GRAIN_MODE", 3.0f }, { "FX_GRAIN_SIZE", 85.0f }, { "FX_GRAIN_DENSITY", 0.80f },
        { "FX_GRAIN_PITCH", 12.0f }, { "FX_GRAIN_SCATTER", 0.32f }, { "FX_GRAIN_FDBK", 0.45f },
        { "FX_GRAIN_SPREAD", 0.92f }, { "FX_GRAIN_MIX", 0.42f }, { "FX_GRAIN_GAIN", -0.5f }
    }}),
    makePreset("Fifth Halo", std::array<ParamSetting, 9> {{
        { "FX_GRAIN_MODE", 4.0f }, { "FX_GRAIN_SIZE", 110.0f }, { "FX_GRAIN_DENSITY", 0.78f },
        { "FX_GRAIN_PITCH", 7.0f }, { "FX_GRAIN_SCATTER", 0.40f }, { "FX_GRAIN_FDBK", 0.44f },
        { "FX_GRAIN_SPREAD", 0.88f }, { "FX_GRAIN_MIX", 0.45f }, { "FX_GRAIN_GAIN", 0.0f }
    }}),
    makePreset("Micro Glitch Swarm", std::array<ParamSetting, 9> {{
        { "FX_GRAIN_MODE", 0.0f }, { "FX_GRAIN_SIZE", 22.0f }, { "FX_GRAIN_DENSITY", 0.95f },
        { "FX_GRAIN_PITCH", 0.0f }, { "FX_GRAIN_SCATTER", 0.82f }, { "FX_GRAIN_FDBK", 0.35f },
        { "FX_GRAIN_SPREAD", 1.00f }, { "FX_GRAIN_MIX", 0.58f }, { "FX_GRAIN_GAIN", 0.0f }
    }}),
    makePreset("Dark Sub Drop Cloud", std::array<ParamSetting, 9> {{
        { "FX_GRAIN_MODE", 2.0f }, { "FX_GRAIN_SIZE", 145.0f }, { "FX_GRAIN_DENSITY", 0.84f },
        { "FX_GRAIN_PITCH", -12.0f }, { "FX_GRAIN_SCATTER", 0.30f }, { "FX_GRAIN_FDBK", 0.40f },
        { "FX_GRAIN_SPREAD", 0.62f }, { "FX_GRAIN_MIX", 0.48f }, { "FX_GRAIN_GAIN", 0.0f }
    }}),
    makePreset("Sparse Sparkling Dust", std::array<ParamSetting, 9> {{
        { "FX_GRAIN_MODE", 1.0f }, { "FX_GRAIN_SIZE", 42.0f }, { "FX_GRAIN_DENSITY", 0.32f },
        { "FX_GRAIN_PITCH", 19.0f }, { "FX_GRAIN_SCATTER", 0.75f }, { "FX_GRAIN_FDBK", 0.38f },
        { "FX_GRAIN_SPREAD", 1.00f }, { "FX_GRAIN_MIX", 0.38f }, { "FX_GRAIN_GAIN", 0.0f }
    }}),
    makePreset("Frozen Mist Pad", std::array<ParamSetting, 9> {{
        { "FX_GRAIN_MODE", 0.0f }, { "FX_GRAIN_SIZE", 220.0f }, { "FX_GRAIN_DENSITY", 0.96f },
        { "FX_GRAIN_PITCH", 0.0f }, { "FX_GRAIN_SCATTER", 0.58f }, { "FX_GRAIN_FDBK", 0.76f },
        { "FX_GRAIN_SPREAD", 0.95f }, { "FX_GRAIN_MIX", 0.68f }, { "FX_GRAIN_GAIN", -1.5f }
    }}),
    makePreset("Alien Fourth Shift", std::array<ParamSetting, 9> {{
        { "FX_GRAIN_MODE", 1.0f }, { "FX_GRAIN_SIZE", 56.0f }, { "FX_GRAIN_DENSITY", 0.68f },
        { "FX_GRAIN_PITCH", -5.0f }, { "FX_GRAIN_SCATTER", 0.65f }, { "FX_GRAIN_FDBK", 0.46f },
        { "FX_GRAIN_SPREAD", 0.85f }, { "FX_GRAIN_MIX", 0.50f }, { "FX_GRAIN_GAIN", 0.0f }
    }}),
    makePreset("Subtle Texture Bloom", std::array<ParamSetting, 9> {{
        { "FX_GRAIN_MODE", 0.0f }, { "FX_GRAIN_SIZE", 78.0f }, { "FX_GRAIN_DENSITY", 0.60f },
        { "FX_GRAIN_PITCH", 0.0f }, { "FX_GRAIN_SCATTER", 0.25f }, { "FX_GRAIN_FDBK", 0.22f },
        { "FX_GRAIN_SPREAD", 0.72f }, { "FX_GRAIN_MIX", 0.28f }, { "FX_GRAIN_GAIN", 0.0f }
    }}),
    makePreset("Psy Spiral Cascade", std::array<ParamSetting, 9> {{
        { "FX_GRAIN_MODE", 4.0f }, { "FX_GRAIN_SIZE", 48.0f }, { "FX_GRAIN_DENSITY", 0.86f },
        { "FX_GRAIN_PITCH", 7.0f }, { "FX_GRAIN_SCATTER", 0.60f }, { "FX_GRAIN_FDBK", 0.66f },
        { "FX_GRAIN_SPREAD", 1.00f }, { "FX_GRAIN_MIX", 0.54f }, { "FX_GRAIN_GAIN", -1.0f }
    }})
}};

// =============================================================================
// 15. RING / FREQ MOD (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kRingModPresets {{
    makePreset("Metallic Bell", std::array<ParamSetting, 7> {{
        { "FX_RING_MODE", 0.0f }, { "FX_RING_FREQ", 440.0f }, { "FX_RING_SPREAD", 0.18f },
        { "FX_RING_DRIVE", 0.20f }, { "FX_RING_TONE", 0.82f }, { "FX_RING_MIX", 0.52f },
        { "FX_RING_GAIN", 0.0f }
    }}),
    makePreset("Ring Trash Grind", std::array<ParamSetting, 7> {{
        { "FX_RING_MODE", 1.0f }, { "FX_RING_FREQ", 185.0f }, { "FX_RING_SPREAD", 0.30f },
        { "FX_RING_DRIVE", 0.78f }, { "FX_RING_TONE", 0.68f }, { "FX_RING_MIX", 0.62f },
        { "FX_RING_GAIN", -2.0f }
    }}),
    makePreset("Freq Shift Detune", std::array<ParamSetting, 7> {{
        { "FX_RING_MODE", 2.0f }, { "FX_RING_FREQ", 14.0f }, { "FX_RING_SPREAD", 0.35f },
        { "FX_RING_DRIVE", 0.10f }, { "FX_RING_TONE", 0.90f }, { "FX_RING_MIX", 0.45f },
        { "FX_RING_GAIN", 0.0f }
    }}),
    makePreset("Freq Shift Alien", std::array<ParamSetting, 7> {{
        { "FX_RING_MODE", 2.0f }, { "FX_RING_FREQ", 260.0f }, { "FX_RING_SPREAD", 0.48f },
        { "FX_RING_DRIVE", 0.25f }, { "FX_RING_TONE", 0.80f }, { "FX_RING_MIX", 0.65f },
        { "FX_RING_GAIN", 0.0f }
    }}),
    makePreset("AM Tremolo Pulse", std::array<ParamSetting, 7> {{
        { "FX_RING_MODE", 3.0f }, { "FX_RING_FREQ", 16.0f }, { "FX_RING_SPREAD", 0.20f },
        { "FX_RING_DRIVE", 0.22f }, { "FX_RING_TONE", 0.85f }, { "FX_RING_MIX", 0.70f },
        { "FX_RING_GAIN", 0.0f }
    }}),
    makePreset("Stereo Dual Warp", std::array<ParamSetting, 7> {{
        { "FX_RING_MODE", 4.0f }, { "FX_RING_FREQ", 320.0f }, { "FX_RING_SPREAD", 0.65f },
        { "FX_RING_DRIVE", 0.42f }, { "FX_RING_TONE", 0.76f }, { "FX_RING_MIX", 0.56f },
        { "FX_RING_GAIN", -0.5f }
    }}),
    makePreset("Robot Dalek Voice", std::array<ParamSetting, 7> {{
        { "FX_RING_MODE", 0.0f }, { "FX_RING_FREQ", 52.0f }, { "FX_RING_SPREAD", 0.05f },
        { "FX_RING_DRIVE", 0.55f }, { "FX_RING_TONE", 0.62f }, { "FX_RING_MIX", 0.85f },
        { "FX_RING_GAIN", -1.0f }
    }}),
    makePreset("Psy Laser Zap", std::array<ParamSetting, 7> {{
        { "FX_RING_MODE", 1.0f }, { "FX_RING_FREQ", 1250.0f }, { "FX_RING_SPREAD", 0.45f },
        { "FX_RING_DRIVE", 0.62f }, { "FX_RING_TONE", 0.88f }, { "FX_RING_MIX", 0.50f },
        { "FX_RING_GAIN", -1.0f }
    }}),
    makePreset("Sub Growl Carrier", std::array<ParamSetting, 7> {{
        { "FX_RING_MODE", 3.0f }, { "FX_RING_FREQ", 75.0f }, { "FX_RING_SPREAD", 0.15f },
        { "FX_RING_DRIVE", 0.68f }, { "FX_RING_TONE", 0.52f }, { "FX_RING_MIX", 0.58f },
        { "FX_RING_GAIN", -1.0f }
    }}),
    makePreset("Glass Shimmer High", std::array<ParamSetting, 7> {{
        { "FX_RING_MODE", 0.0f }, { "FX_RING_FREQ", 2200.0f }, { "FX_RING_SPREAD", 0.50f },
        { "FX_RING_DRIVE", 0.15f }, { "FX_RING_TONE", 0.92f }, { "FX_RING_MIX", 0.34f },
        { "FX_RING_GAIN", 0.0f }
    }}),
    makePreset("Warm Stereo Phaser-Shift", std::array<ParamSetting, 7> {{
        { "FX_RING_MODE", 2.0f }, { "FX_RING_FREQ", 11.0f }, { "FX_RING_SPREAD", 0.72f },
        { "FX_RING_DRIVE", 0.18f }, { "FX_RING_TONE", 0.72f }, { "FX_RING_MIX", 0.50f },
        { "FX_RING_GAIN", 0.0f }
    }}),
    makePreset("FM Chaos Shred", std::array<ParamSetting, 7> {{
        { "FX_RING_MODE", 4.0f }, { "FX_RING_FREQ", 890.0f }, { "FX_RING_SPREAD", 0.85f },
        { "FX_RING_DRIVE", 0.88f }, { "FX_RING_TONE", 0.70f }, { "FX_RING_MIX", 0.68f },
        { "FX_RING_GAIN", -2.5f }
    }})
}};

// =============================================================================
// 16. METALLIZER / RESONATOR (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kResonatorPresets {{
    makePreset("Metallic Comb+", std::array<ParamSetting, 7> {{
        { "FX_RES_MODE", 0.0f }, { "FX_RES_PITCH", 220.0f }, { "FX_RES_DECAY", 0.74f },
        { "FX_RES_DAMP", 0.30f }, { "FX_RES_SPREAD", 0.25f }, { "FX_RES_MIX", 0.52f },
        { "FX_RES_GAIN", -0.5f }
    }}),
    makePreset("Hollow Comb-", std::array<ParamSetting, 7> {{
        { "FX_RES_MODE", 1.0f }, { "FX_RES_PITCH", 165.0f }, { "FX_RES_DECAY", 0.70f },
        { "FX_RES_DAMP", 0.38f }, { "FX_RES_SPREAD", 0.32f }, { "FX_RES_MIX", 0.56f },
        { "FX_RES_GAIN", 0.0f }
    }}),
    makePreset("Dark Minor Chord", std::array<ParamSetting, 7> {{
        { "FX_RES_MODE", 2.0f }, { "FX_RES_PITCH", 146.8f }, { "FX_RES_DECAY", 0.82f },
        { "FX_RES_DAMP", 0.42f }, { "FX_RES_SPREAD", 0.45f }, { "FX_RES_MIX", 0.54f },
        { "FX_RES_GAIN", -1.0f }
    }}),
    makePreset("Bright Major Chord", std::array<ParamSetting, 7> {{
        { "FX_RES_MODE", 3.0f }, { "FX_RES_PITCH", 261.6f }, { "FX_RES_DECAY", 0.78f },
        { "FX_RES_DAMP", 0.26f }, { "FX_RES_SPREAD", 0.50f }, { "FX_RES_MIX", 0.50f },
        { "FX_RES_GAIN", -1.0f }
    }}),
    makePreset("Spectral Alien Drone", std::array<ParamSetting, 7> {{
        { "FX_RES_MODE", 4.0f }, { "FX_RES_PITCH", 196.0f }, { "FX_RES_DECAY", 0.86f },
        { "FX_RES_DAMP", 0.32f }, { "FX_RES_SPREAD", 0.65f }, { "FX_RES_MIX", 0.58f },
        { "FX_RES_GAIN", -1.5f }
    }}),
    makePreset("Glass Bell Chime", std::array<ParamSetting, 7> {{
        { "FX_RES_MODE", 0.0f }, { "FX_RES_PITCH", 660.0f }, { "FX_RES_DECAY", 0.84f },
        { "FX_RES_DAMP", 0.14f }, { "FX_RES_SPREAD", 0.40f }, { "FX_RES_MIX", 0.42f },
        { "FX_RES_GAIN", -1.0f }
    }}),
    makePreset("Tuned Sub Pipe", std::array<ParamSetting, 7> {{
        { "FX_RES_MODE", 1.0f }, { "FX_RES_PITCH", 65.4f }, { "FX_RES_DECAY", 0.66f },
        { "FX_RES_DAMP", 0.58f }, { "FX_RES_SPREAD", 0.15f }, { "FX_RES_MIX", 0.48f },
        { "FX_RES_GAIN", 0.0f }
    }}),
    makePreset("Industrial Clang", std::array<ParamSetting, 7> {{
        { "FX_RES_MODE", 4.0f }, { "FX_RES_PITCH", 370.0f }, { "FX_RES_DECAY", 0.90f },
        { "FX_RES_DAMP", 0.18f }, { "FX_RES_SPREAD", 0.78f }, { "FX_RES_MIX", 0.62f },
        { "FX_RES_GAIN", -2.0f }
    }}),
    makePreset("Wood Marimba Body", std::array<ParamSetting, 7> {{
        { "FX_RES_MODE", 0.0f }, { "FX_RES_PITCH", 293.7f }, { "FX_RES_DECAY", 0.46f },
        { "FX_RES_DAMP", 0.64f }, { "FX_RES_SPREAD", 0.20f }, { "FX_RES_MIX", 0.46f },
        { "FX_RES_GAIN", 0.0f }
    }}),
    makePreset("Acid Ping Resonator", std::array<ParamSetting, 7> {{
        { "FX_RES_MODE", 0.0f }, { "FX_RES_PITCH", 494.0f }, { "FX_RES_DECAY", 0.76f },
        { "FX_RES_DAMP", 0.22f }, { "FX_RES_SPREAD", 0.36f }, { "FX_RES_MIX", 0.44f },
        { "FX_RES_GAIN", -0.5f }
    }}),
    makePreset("Wide Shimmer Strings", std::array<ParamSetting, 7> {{
        { "FX_RES_MODE", 2.0f }, { "FX_RES_PITCH", 220.0f }, { "FX_RES_DECAY", 0.88f },
        { "FX_RES_DAMP", 0.34f }, { "FX_RES_SPREAD", 0.82f }, { "FX_RES_MIX", 0.48f },
        { "FX_RES_GAIN", -1.0f }
    }}),
    makePreset("Sci-Fi Metal Tube", std::array<ParamSetting, 7> {{
        { "FX_RES_MODE", 1.0f }, { "FX_RES_PITCH", 110.0f }, { "FX_RES_DECAY", 0.85f },
        { "FX_RES_DAMP", 0.25f }, { "FX_RES_SPREAD", 0.55f }, { "FX_RES_MIX", 0.60f },
        { "FX_RES_GAIN", -1.0f }
    }})
}};

// =============================================================================
// 17. PITCH / MICRO (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kPitchPresets {{
    makePreset("Micro Widen Classic", std::array<ParamSetting, 7> {{
        { "FX_PITCH_MODE", 1.0f }, { "FX_PITCH_SEMI", 0.0f }, { "FX_PITCH_FINE", 14.0f },
        { "FX_PITCH_DELAY", 22.0f }, { "FX_PITCH_FDBK", 0.00f }, { "FX_PITCH_MIX", 0.48f },
        { "FX_PITCH_GAIN", 0.0f }
    }}),
    makePreset("Sub Octave -12", std::array<ParamSetting, 7> {{
        { "FX_PITCH_MODE", 2.0f }, { "FX_PITCH_SEMI", -12.0f }, { "FX_PITCH_FINE", 0.0f },
        { "FX_PITCH_DELAY", 30.0f }, { "FX_PITCH_FDBK", 0.00f }, { "FX_PITCH_MIX", 0.45f },
        { "FX_PITCH_GAIN", 0.0f }
    }}),
    makePreset("High Octave +12", std::array<ParamSetting, 7> {{
        { "FX_PITCH_MODE", 0.0f }, { "FX_PITCH_SEMI", 12.0f }, { "FX_PITCH_FINE", 4.0f },
        { "FX_PITCH_DELAY", 24.0f }, { "FX_PITCH_FDBK", 0.12f }, { "FX_PITCH_MIX", 0.40f },
        { "FX_PITCH_GAIN", 0.0f }
    }}),
    makePreset("Power Fifth +7", std::array<ParamSetting, 7> {{
        { "FX_PITCH_MODE", 3.0f }, { "FX_PITCH_SEMI", 7.0f }, { "FX_PITCH_FINE", 3.0f },
        { "FX_PITCH_DELAY", 26.0f }, { "FX_PITCH_FDBK", 0.08f }, { "FX_PITCH_MIX", 0.44f },
        { "FX_PITCH_GAIN", 0.0f }
    }}),
    makePreset("Thick Detune Wall", std::array<ParamSetting, 7> {{
        { "FX_PITCH_MODE", 4.0f }, { "FX_PITCH_SEMI", 0.0f }, { "FX_PITCH_FINE", 28.0f },
        { "FX_PITCH_DELAY", 18.0f }, { "FX_PITCH_FDBK", 0.05f }, { "FX_PITCH_MIX", 0.56f },
        { "FX_PITCH_GAIN", 0.0f }
    }}),
    makePreset("Shimmer Climb Cascade", std::array<ParamSetting, 7> {{
        { "FX_PITCH_MODE", 0.0f }, { "FX_PITCH_SEMI", 12.0f }, { "FX_PITCH_FINE", 6.0f },
        { "FX_PITCH_DELAY", 64.0f }, { "FX_PITCH_FDBK", 0.58f }, { "FX_PITCH_MIX", 0.42f },
        { "FX_PITCH_GAIN", -1.0f }
    }}),
    makePreset("Minor Third Harmony", std::array<ParamSetting, 7> {{
        { "FX_PITCH_MODE", 0.0f }, { "FX_PITCH_SEMI", 3.0f }, { "FX_PITCH_FINE", 0.0f },
        { "FX_PITCH_DELAY", 24.0f }, { "FX_PITCH_FDBK", 0.00f }, { "FX_PITCH_MIX", 0.42f },
        { "FX_PITCH_GAIN", 0.0f }
    }}),
    makePreset("Monster Down -7", std::array<ParamSetting, 7> {{
        { "FX_PITCH_MODE", 0.0f }, { "FX_PITCH_SEMI", -7.0f }, { "FX_PITCH_FINE", -5.0f },
        { "FX_PITCH_DELAY", 36.0f }, { "FX_PITCH_FDBK", 0.14f }, { "FX_PITCH_MIX", 0.65f },
        { "FX_PITCH_GAIN", 0.0f }
    }}),
    makePreset("Subtle Vocal Doubler", std::array<ParamSetting, 7> {{
        { "FX_PITCH_MODE", 1.0f }, { "FX_PITCH_SEMI", 0.0f }, { "FX_PITCH_FINE", 8.0f },
        { "FX_PITCH_DELAY", 15.0f }, { "FX_PITCH_FDBK", 0.00f }, { "FX_PITCH_MIX", 0.34f },
        { "FX_PITCH_GAIN", 0.0f }
    }}),
    makePreset("Spiral Down Feedback", std::array<ParamSetting, 7> {{
        { "FX_PITCH_MODE", 0.0f }, { "FX_PITCH_SEMI", -5.0f }, { "FX_PITCH_FINE", -6.0f },
        { "FX_PITCH_DELAY", 82.0f }, { "FX_PITCH_FDBK", 0.62f }, { "FX_PITCH_MIX", 0.46f },
        { "FX_PITCH_GAIN", -1.0f }
    }}),
    makePreset("Dual Octaver Thick", std::array<ParamSetting, 7> {{
        { "FX_PITCH_MODE", 2.0f }, { "FX_PITCH_SEMI", 12.0f }, { "FX_PITCH_FINE", 12.0f },
        { "FX_PITCH_DELAY", 20.0f }, { "FX_PITCH_FDBK", 0.10f }, { "FX_PITCH_MIX", 0.50f },
        { "FX_PITCH_GAIN", 0.0f }
    }}),
    makePreset("Helium +19 Sparkle", std::array<ParamSetting, 7> {{
        { "FX_PITCH_MODE", 0.0f }, { "FX_PITCH_SEMI", 19.0f }, { "FX_PITCH_FINE", 8.0f },
        { "FX_PITCH_DELAY", 28.0f }, { "FX_PITCH_FDBK", 0.25f }, { "FX_PITCH_MIX", 0.30f },
        { "FX_PITCH_GAIN", 0.0f }
    }})
}};

// =============================================================================
// 18. TRANSIENT ISOLATOR (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kTransientPresets {{
    makePreset("Punchy Attack Boost", std::array<ParamSetting, 7> {{
        { "FX_TRANS_MODE", 0.0f }, { "FX_TRANS_ATTACK", 0.55f }, { "FX_TRANS_SUSTAIN", -0.10f },
        { "FX_TRANS_SENS", 0.55f }, { "FX_TRANS_DRIVE", 0.15f }, { "FX_TRANS_MIX", 1.00f },
        { "FX_TRANS_GAIN", -0.5f }
    }}),
    makePreset("Drum Snap Smack", std::array<ParamSetting, 7> {{
        { "FX_TRANS_MODE", 2.0f }, { "FX_TRANS_ATTACK", 0.72f }, { "FX_TRANS_SUSTAIN", -0.25f },
        { "FX_TRANS_SENS", 0.68f }, { "FX_TRANS_DRIVE", 0.30f }, { "FX_TRANS_MIX", 1.00f },
        { "FX_TRANS_GAIN", -1.0f }
    }}),
    makePreset("Isolate Clicks Only", std::array<ParamSetting, 7> {{
        { "FX_TRANS_MODE", 1.0f }, { "FX_TRANS_ATTACK", 0.80f }, { "FX_TRANS_SUSTAIN", -0.85f },
        { "FX_TRANS_SENS", 0.72f }, { "FX_TRANS_DRIVE", 0.20f }, { "FX_TRANS_MIX", 1.00f },
        { "FX_TRANS_GAIN", 1.0f }
    }}),
    makePreset("De-Click Softener", std::array<ParamSetting, 7> {{
        { "FX_TRANS_MODE", 3.0f }, { "FX_TRANS_ATTACK", -0.60f }, { "FX_TRANS_SUSTAIN", 0.15f },
        { "FX_TRANS_SENS", 0.65f }, { "FX_TRANS_DRIVE", 0.00f }, { "FX_TRANS_MIX", 1.00f },
        { "FX_TRANS_GAIN", 0.5f }
    }}),
    makePreset("Fat Sustain Bloom", std::array<ParamSetting, 7> {{
        { "FX_TRANS_MODE", 0.0f }, { "FX_TRANS_ATTACK", -0.15f }, { "FX_TRANS_SUSTAIN", 0.68f },
        { "FX_TRANS_SENS", 0.45f }, { "FX_TRANS_DRIVE", 0.22f }, { "FX_TRANS_MIX", 1.00f },
        { "FX_TRANS_GAIN", -1.5f }
    }}),
    makePreset("Tight Staccato Pluck", std::array<ParamSetting, 7> {{
        { "FX_TRANS_MODE", 0.0f }, { "FX_TRANS_ATTACK", 0.45f }, { "FX_TRANS_SUSTAIN", -0.58f },
        { "FX_TRANS_SENS", 0.60f }, { "FX_TRANS_DRIVE", 0.12f }, { "FX_TRANS_MIX", 1.00f },
        { "FX_TRANS_GAIN", 0.5f }
    }}),
    makePreset("Overdriven Punch", std::array<ParamSetting, 7> {{
        { "FX_TRANS_MODE", 2.0f }, { "FX_TRANS_ATTACK", 0.65f }, { "FX_TRANS_SUSTAIN", 0.25f },
        { "FX_TRANS_SENS", 0.58f }, { "FX_TRANS_DRIVE", 0.72f }, { "FX_TRANS_MIX", 0.85f },
        { "FX_TRANS_GAIN", -2.0f }
    }}),
    makePreset("Smooth Pad Swell", std::array<ParamSetting, 7> {{
        { "FX_TRANS_MODE", 3.0f }, { "FX_TRANS_ATTACK", -0.78f }, { "FX_TRANS_SUSTAIN", 0.42f },
        { "FX_TRANS_SENS", 0.50f }, { "FX_TRANS_DRIVE", 0.05f }, { "FX_TRANS_MIX", 0.90f },
        { "FX_TRANS_GAIN", 0.0f }
    }}),
    makePreset("Parallel Transient Lift", std::array<ParamSetting, 7> {{
        { "FX_TRANS_MODE", 1.0f }, { "FX_TRANS_ATTACK", 0.85f }, { "FX_TRANS_SUSTAIN", -0.60f },
        { "FX_TRANS_SENS", 0.64f }, { "FX_TRANS_DRIVE", 0.35f }, { "FX_TRANS_MIX", 0.38f },
        { "FX_TRANS_GAIN", 0.0f }
    }}),
    makePreset("Roomy Body Pump", std::array<ParamSetting, 7> {{
        { "FX_TRANS_MODE", 0.0f }, { "FX_TRANS_ATTACK", 0.10f }, { "FX_TRANS_SUSTAIN", 0.82f },
        { "FX_TRANS_SENS", 0.38f }, { "FX_TRANS_DRIVE", 0.18f }, { "FX_TRANS_MIX", 0.82f },
        { "FX_TRANS_GAIN", -2.0f }
    }}),
    makePreset("Crisp Psy Zap", std::array<ParamSetting, 7> {{
        { "FX_TRANS_MODE", 2.0f }, { "FX_TRANS_ATTACK", 0.90f }, { "FX_TRANS_SUSTAIN", -0.40f },
        { "FX_TRANS_SENS", 0.82f }, { "FX_TRANS_DRIVE", 0.45f }, { "FX_TRANS_MIX", 1.00f },
        { "FX_TRANS_GAIN", -1.5f }
    }}),
    makePreset("Clean Subtle Tighten", std::array<ParamSetting, 7> {{
        { "FX_TRANS_MODE", 0.0f }, { "FX_TRANS_ATTACK", 0.25f }, { "FX_TRANS_SUSTAIN", -0.20f },
        { "FX_TRANS_SENS", 0.50f }, { "FX_TRANS_DRIVE", 0.00f }, { "FX_TRANS_MIX", 0.85f },
        { "FX_TRANS_GAIN", 0.0f }
    }})
}};

// =============================================================================
// 19. FORMANT / AUTO-WAH (12 presets)
// =============================================================================
constexpr std::array<PresetDef, 12> kFormantPresets {{
    makePreset("Vocal A-E-I-O-U", std::array<ParamSetting, 7> {{
        { "FX_FORMANT_MODE", 0.0f }, { "FX_FORMANT_VOWEL", 0.30f }, { "FX_FORMANT_SHIFT", 0.0f },
        { "FX_FORMANT_RES", 0.68f }, { "FX_FORMANT_ENV", 0.40f }, { "FX_FORMANT_MIX", 0.78f },
        { "FX_FORMANT_GAIN", 0.0f }
    }}),
    makePreset("Funk Talkbox", std::array<ParamSetting, 7> {{
        { "FX_FORMANT_MODE", 1.0f }, { "FX_FORMANT_VOWEL", 0.45f }, { "FX_FORMANT_SHIFT", 2.0f },
        { "FX_FORMANT_RES", 0.76f }, { "FX_FORMANT_ENV", 0.65f }, { "FX_FORMANT_MIX", 0.85f },
        { "FX_FORMANT_GAIN", 0.0f }
    }}),
    makePreset("Envelope Auto-Wah", std::array<ParamSetting, 7> {{
        { "FX_FORMANT_MODE", 4.0f }, { "FX_FORMANT_VOWEL", 0.22f }, { "FX_FORMANT_SHIFT", 0.0f },
        { "FX_FORMANT_RES", 0.72f }, { "FX_FORMANT_ENV", 0.80f }, { "FX_FORMANT_MIX", 0.88f },
        { "FX_FORMANT_GAIN", 0.0f }
    }}),
    makePreset("Reverse Env Wah", std::array<ParamSetting, 7> {{
        { "FX_FORMANT_MODE", 4.0f }, { "FX_FORMANT_VOWEL", 0.78f }, { "FX_FORMANT_SHIFT", 0.0f },
        { "FX_FORMANT_RES", 0.70f }, { "FX_FORMANT_ENV", -0.75f }, { "FX_FORMANT_MIX", 0.84f },
        { "FX_FORMANT_GAIN", 0.0f }
    }}),
    makePreset("Robot Monotone", std::array<ParamSetting, 7> {{
        { "FX_FORMANT_MODE", 3.0f }, { "FX_FORMANT_VOWEL", 0.50f }, { "FX_FORMANT_SHIFT", -3.0f },
        { "FX_FORMANT_RES", 0.84f }, { "FX_FORMANT_ENV", 0.15f }, { "FX_FORMANT_MIX", 0.82f },
        { "FX_FORMANT_GAIN", -0.5f }
    }}),
    makePreset("Phaser Comb Vowel", std::array<ParamSetting, 7> {{
        { "FX_FORMANT_MODE", 2.0f }, { "FX_FORMANT_VOWEL", 0.38f }, { "FX_FORMANT_SHIFT", 0.0f },
        { "FX_FORMANT_RES", 0.74f }, { "FX_FORMANT_ENV", 0.52f }, { "FX_FORMANT_MIX", 0.70f },
        { "FX_FORMANT_GAIN", 0.0f }
    }}),
    makePreset("Deep Bass Throat", std::array<ParamSetting, 7> {{
        { "FX_FORMANT_MODE", 0.0f }, { "FX_FORMANT_VOWEL", 0.72f }, { "FX_FORMANT_SHIFT", -7.0f },
        { "FX_FORMANT_RES", 0.66f }, { "FX_FORMANT_ENV", 0.35f }, { "FX_FORMANT_MIX", 0.72f },
        { "FX_FORMANT_GAIN", 0.0f }
    }}),
    makePreset("Bright Angel Choir", std::array<ParamSetting, 7> {{
        { "FX_FORMANT_MODE", 0.0f }, { "FX_FORMANT_VOWEL", 0.18f }, { "FX_FORMANT_SHIFT", 6.0f },
        { "FX_FORMANT_RES", 0.58f }, { "FX_FORMANT_ENV", 0.22f }, { "FX_FORMANT_MIX", 0.64f },
        { "FX_FORMANT_GAIN", 0.0f }
    }}),
    makePreset("Acid Squelch Wah", std::array<ParamSetting, 7> {{
        { "FX_FORMANT_MODE", 4.0f }, { "FX_FORMANT_VOWEL", 0.15f }, { "FX_FORMANT_SHIFT", 3.0f },
        { "FX_FORMANT_RES", 0.90f }, { "FX_FORMANT_ENV", 0.90f }, { "FX_FORMANT_MIX", 0.90f },
        { "FX_FORMANT_GAIN", -1.0f }
    }}),
    makePreset("Alien Speech Morph", std::array<ParamSetting, 7> {{
        { "FX_FORMANT_MODE", 3.0f }, { "FX_FORMANT_VOWEL", 0.62f }, { "FX_FORMANT_SHIFT", 7.0f },
        { "FX_FORMANT_RES", 0.86f }, { "FX_FORMANT_ENV", -0.60f }, { "FX_FORMANT_MIX", 0.78f },
        { "FX_FORMANT_GAIN", -0.5f }
    }}),
    makePreset("Subtle Vocal Presence", std::array<ParamSetting, 7> {{
        { "FX_FORMANT_MODE", 1.0f }, { "FX_FORMANT_VOWEL", 0.34f }, { "FX_FORMANT_SHIFT", 0.0f },
        { "FX_FORMANT_RES", 0.44f }, { "FX_FORMANT_ENV", 0.20f }, { "FX_FORMANT_MIX", 0.36f },
        { "FX_FORMANT_GAIN", 0.0f }
    }}),
    makePreset("Nasal Psy Lead", std::array<ParamSetting, 7> {{
        { "FX_FORMANT_MODE", 2.0f }, { "FX_FORMANT_VOWEL", 0.55f }, { "FX_FORMANT_SHIFT", 4.0f },
        { "FX_FORMANT_RES", 0.82f }, { "FX_FORMANT_ENV", 0.58f }, { "FX_FORMANT_MIX", 0.74f },
        { "FX_FORMANT_GAIN", -0.5f }
    }})
}};

// =============================================================================
// FX-SEQ BUILT-IN EFFECT PAGES
// =============================================================================

// Page 0: GATE — Unified global Gate patterns & presets (stereo L/R steps + mode/grid/knobs)
struct GatePresetDef
{
    const char* name;
    const char* section; // non-null starts a section heading in the menu
    const char* stepsL;  // 16 chars: X=1.0, x=0.66, .=0.33, -=0.0
    const char* stepsR;  // 16 chars (same as stepsL for centered, distinct for stereo L/R)
    int mode;            // 0=Step, 1=Pump, 2=Trance, 3=Swell
    int grid;            // 0=Seq Grid, 1=1/4, 2=1/8, 3=1/8T, 4=1/16, 5=1/16T, 6=1/32
    int steps;           // 1..16
    float gate;          // depth 0..1
    float len;           // gate length 0..1
    float smooth;        // edge smoothing 0..1
    float swing;         // 0..1
    float accent;        // 0..1
};

constexpr float gateCharToLevel(char c) noexcept
{
    return c == 'X' ? 1.0f : (c == 'x' ? 0.66f : (c == '.' ? 0.33f : 0.0f));
}

constexpr std::array<GatePresetDef, 60> kFxSeqGatePresets {{
    // --- Trance Gates (30 patterns) ---
    { "Tight 1/16 Trance",    "Trance Gates",  "X-XX-XX-X-XX-XX-", "X-XX-XX-X-XX-XX-", 2, 4, 16, 0.90f, 0.44f, 0.14f, 0.04f, 0.65f },
    { "Offbeat",              nullptr,         "--X---X---X---X-", "--X---X---X---X-", 2, 4, 16, 0.92f, 0.50f, 0.14f, 0.00f, 0.60f },
    { "Sixteenths",           nullptr,         "XXXXXXXXXXXXXXXX", "XXXXXXXXXXXXXXXX", 2, 4, 16, 0.88f, 0.45f, 0.12f, 0.00f, 0.60f },
    { "Eighths",              nullptr,         "X-X-X-X-X-X-X-X-", "X-X-X-X-X-X-X-X-", 2, 4, 16, 0.90f, 0.52f, 0.14f, 0.00f, 0.62f },
    { "Gallop",               nullptr,         "X-XXX-XXX-XXX-XX", "X-XXX-XXX-XXX-XX", 2, 4, 16, 0.92f, 0.46f, 0.12f, 0.00f, 0.68f },
    { "Reverse Gallop",       nullptr,         "XX-XXX-XXX-XXX-X", "XX-XXX-XXX-XXX-X", 2, 4, 16, 0.92f, 0.46f, 0.12f, 0.00f, 0.68f },
    { "Classic 1",            nullptr,         "X-XX-XX-X-XX-XX-", "X-XX-XX-X-XX-XX-", 2, 4, 16, 0.90f, 0.48f, 0.15f, 0.00f, 0.64f },
    { "Classic 2",            nullptr,         "XX-XX-XX-XX-XX-X", "XX-XX-XX-XX-XX-X", 2, 4, 16, 0.90f, 0.46f, 0.14f, 0.00f, 0.64f },
    { "Classic 3",            nullptr,         "X-XXX-X-X-XXX-X-", "X-XXX-X-X-XXX-X-", 2, 4, 16, 0.90f, 0.48f, 0.15f, 0.00f, 0.66f },
    { "Dotted",               nullptr,         "X--X--X--X--X--X", "X--X--X--X--X--X", 2, 4, 16, 0.90f, 0.50f, 0.14f, 0.00f, 0.65f },
    { "Tresillo",             nullptr,         "X--X--X-X--X--X-", "X--X--X-X--X--X-", 2, 4, 16, 0.90f, 0.50f, 0.14f, 0.05f, 0.68f },
    { "Push",                 nullptr,         "-XXX-XXX-XXX-XXX", "-XXX-XXX-XXX-XXX", 2, 4, 16, 0.92f, 0.48f, 0.12f, 0.00f, 0.70f },
    { "Rolling",              nullptr,         "XXX-XXX-XXX-XXX-", "XXX-XXX-XXX-XXX-", 2, 4, 16, 0.92f, 0.46f, 0.12f, 0.00f, 0.68f },
    { "Syncopated",           nullptr,         "X-X--X-XX-X--X-X", "X-X--X-XX-X--X-X", 2, 4, 16, 0.90f, 0.48f, 0.14f, 0.06f, 0.70f },
    { "Stutter End",          nullptr,         "X-X-X-X-X-X-XXXX", "X-X-X-X-X-X-XXXX", 2, 4, 16, 0.92f, 0.44f, 0.12f, 0.00f, 0.72f },
    { "Sparse",               nullptr,         "X-----X-X----X--", "X-----X-X----X--", 2, 4, 16, 0.92f, 0.54f, 0.16f, 0.00f, 0.60f },
    { "Uplifter",             nullptr,         "X---X-X-X-XXXXXX", "X---X-X-X-XXXXXX", 2, 4, 16, 0.94f, 0.45f, 0.12f, 0.00f, 0.74f },
    { "Breakdown",            nullptr,         "XXXXXXXXX-X-X---", "XXXXXXXXX-X-X---", 2, 4, 16, 0.92f, 0.48f, 0.14f, 0.00f, 0.66f },
    { "Double Time End",      nullptr,         "X---X---X-X-XXXX", "X---X---X-X-XXXX", 2, 4, 16, 0.92f, 0.46f, 0.12f, 0.00f, 0.72f },
    { "Morse",                nullptr,         "X-XX-X--XX-X-XX-", "X-XX-X--XX-X-XX-", 2, 4, 16, 0.90f, 0.46f, 0.14f, 0.00f, 0.66f },
    { "Three Against Four",   nullptr,         "X--X--X--X--X-X-", "X--X--X--X--X-X-", 2, 4, 16, 0.90f, 0.48f, 0.14f, 0.00f, 0.68f },
    { "Psytrance KBBB",       nullptr,         "-XXX-XXX-XXX-XXX", "-XXX-XXX-XXX-XXX", 2, 4, 16, 0.96f, 0.36f, 0.08f, 0.00f, 0.80f },
    { "Goa 16th Drive",       nullptr,         "X-XX-XXX-XX-XXXX", "X-XX-XXX-XX-XXXX", 2, 4, 16, 0.94f, 0.40f, 0.10f, 0.00f, 0.76f },
    { "Progressive Lift",     nullptr,         "X--XX-X-X--XX-XX", "X--XX-X-X--XX-XX", 2, 4, 16, 0.88f, 0.54f, 0.18f, 0.04f, 0.64f },
    { "Euphoric Anthem",      nullptr,         "X-X-XX-XX-X-XX--", "X-X-XX-XX-X-XX--", 2, 4, 16, 0.90f, 0.50f, 0.16f, 0.00f, 0.66f },
    { "Berlin Techno Stab",   nullptr,         "X--X--X---X-X---", "X--X--X---X-X---", 2, 4, 16, 0.96f, 0.34f, 0.08f, 0.04f, 0.85f },
    { "Euclid 5/16",          nullptr,         "X--X--X---X--X--", "X--X--X---X--X--", 2, 4, 16, 0.92f, 0.46f, 0.12f, 0.00f, 0.70f },
    { "Triplet 1/8T Bounce",  nullptr,         "X-XX-XX-XX-X----", "X-XX-XX-XX-X----", 2, 3, 12, 0.88f, 0.48f, 0.16f, 0.00f, 0.70f },
    { "Polyrhythm 7-Step",    nullptr,         "X-XX-X----------", "X-XX-X----------", 2, 4,  7, 0.90f, 0.44f, 0.15f, 0.06f, 0.75f },
    { "1/32 Hyper Gate",      nullptr,         "X-XX-X-XX-XX-X-X", "X-XX-X-XX-XX-X-X", 2, 6, 16, 0.95f, 0.36f, 0.08f, 0.00f, 0.74f },

    // --- Stereo L/R Gates (14 patterns) ---
    { "Ping-Pong 1/16",       "Stereo L/R Gates", "X-X-X-X-X-X-X-X-", "-X-X-X-X-X-X-X-X", 2, 4, 16, 0.92f, 0.48f, 0.14f, 0.00f, 0.66f },
    { "Ping-Pong 1/8",        nullptr,            "X---X---X---X---", "--X---X---X---X-", 2, 4, 16, 0.92f, 0.56f, 0.16f, 0.00f, 0.64f },
    { "Stereo Gallop",        nullptr,            "X-XX--X-XX--X-XX", "-X--XX-X--XX-X--", 2, 4, 16, 0.92f, 0.46f, 0.12f, 0.00f, 0.68f },
    { "Wide Trance Bounce",   nullptr,            "X-XX-X--X-XX-X--", "--X-XX-X--X-XX-X", 2, 4, 16, 0.90f, 0.48f, 0.14f, 0.00f, 0.66f },
    { "L/R Dotted Cross",     nullptr,            "X--X--X--X--X--X", "-X--X--X--X--X--", 2, 4, 16, 0.90f, 0.50f, 0.14f, 0.00f, 0.66f },
    { "Stereo Call & Answer", nullptr,            "XXXX----XXXX----", "----XXXX----XXXX", 2, 4, 16, 0.92f, 0.52f, 0.16f, 0.00f, 0.68f },
    { "Center + Wide Echo",   nullptr,            "X-x-X--xX-x-X--x", "X--xX-x-X--xX-x-", 0, 4, 16, 0.88f, 0.56f, 0.22f, 0.04f, 0.64f },
    { "Psy Stereo Spiral",    nullptr,            "X-X--XX-X-X--XX-", "-XX-X--X-XX-X--X", 2, 4, 16, 0.94f, 0.42f, 0.10f, 0.00f, 0.74f },
    { "L/R Triplet Bounce",   nullptr,            "X-X-X-X-X-X-----", "-X-X-X-X-X-X----", 2, 3, 12, 0.90f, 0.48f, 0.14f, 0.00f, 0.68f },
    { "Stereo Stutter End",   nullptr,            "X-X-X-X-X-X-X-X-", "X-X-X-X-X-X--X-X", 2, 4, 16, 0.92f, 0.46f, 0.12f, 0.00f, 0.72f },
    { "Stereo Swell Cross",   nullptr,            "-..xxXXX---..xxX", "---..xxX-..xxXXX", 3, 4, 16, 0.78f, 0.78f, 0.60f, 0.04f, 0.48f },
    { "Hard Pan 1/32 Flicker",nullptr,            "X-X-X-X-X-X-X-X-", "-X-X-X-X-X-X-X-X", 2, 6, 16, 0.94f, 0.40f, 0.08f, 0.00f, 0.70f },
    { "Offbeat Wide Split",   nullptr,            "--X---x---X---x-", "--x---X---x---X-", 0, 4, 16, 0.86f, 0.56f, 0.20f, 0.00f, 0.60f },
    { "Left-Center-Right",    nullptr,            "X-X---X-X---X-X-", "--X-X---X-X---X-", 2, 4, 16, 0.90f, 0.48f, 0.14f, 0.00f, 0.66f },

    // --- Pulses, Pumps & Ramps (16 patterns) ---
    { "Sidechain Pump",       "Pulses & Ramps",   "-.xX-.xX-.xX-.xX", "-.xX-.xX-.xX-.xX", 1, 0, 16, 0.82f, 0.62f, 0.40f, 0.00f, 0.55f },
    { "Smooth Pad Swell",     nullptr,            "xXxXxXxXxXxXxXxX", "xXxXxXxXxXxXxXxX", 3, 0, 16, 0.68f, 0.74f, 0.76f, 0.08f, 0.42f },
    { "Staccato Perc Stabs",  nullptr,            "X-x-X-x-X-x-X-x-", "X-x-X-x-X-x-X-x-", 0, 0, 16, 0.92f, 0.26f, 0.08f, 0.12f, 0.85f },
    { "Hard Club Chopper",    nullptr,            "X-X-X-X-X-X-X-X-", "X-X-X-X-X-X-X-X-", 2, 2, 16, 0.96f, 0.30f, 0.06f, 0.06f, 0.90f },
    { "Soft Offbeat",         nullptr,            "..X...X...X...X.", "..X...X...X...X.", 0, 4, 16, 0.76f, 0.60f, 0.34f, 0.00f, 0.52f },
    { "Accent On One",        nullptr,            "X.x.x.x.X.x.x.x.", "X.x.x.x.X.x.x.x.", 0, 4, 16, 0.72f, 0.64f, 0.28f, 0.06f, 0.80f },
    { "Ramp Up",              nullptr,            "---....xxxxXXXXX", "---....xxxxXXXXX", 0, 4, 16, 0.86f, 0.70f, 0.42f, 0.00f, 0.55f },
    { "Ramp Down",            nullptr,            "XXXXXxxxx....---", "XXXXXxxxx....---", 0, 4, 16, 0.86f, 0.70f, 0.42f, 0.00f, 0.55f },
    { "Two Ramps",            nullptr,            "-..xxXXX-..xxXXX", "-..xxXXX-..xxXXX", 0, 4, 16, 0.84f, 0.68f, 0.38f, 0.00f, 0.56f },
    { "Wave",                 nullptr,            ".xXXx.-..xXXx.-.", ".xXXx.-..xXXx.-.", 0, 4, 16, 0.78f, 0.72f, 0.52f, 0.00f, 0.48f },
    { "Heavy Swing Shuffle",  nullptr,            "X-xX-xX-xX-xX-xX", "X-xX-xX-xX-xX-xX", 0, 0, 16, 0.74f, 0.50f, 0.24f, 0.54f, 0.80f },
    { "Breakbeat",            nullptr,            "X-x-X--x-xX-X-x.", "X-x-X--x-xX-X-x.", 0, 4, 16, 0.86f, 0.48f, 0.18f, 0.14f, 0.74f },
    { "Half Time Fall",       nullptr,            "XXxx..--XXxx..--", "XXxx..--XXxx..--", 0, 4, 16, 0.84f, 0.64f, 0.36f, 0.00f, 0.58f },
    { "Dub Stabs",            nullptr,            "--X.--X.--X.--X.", "--X.--X.--X.--X.", 0, 4, 16, 0.88f, 0.44f, 0.18f, 0.16f, 0.72f },
    { "Gentle Breath Pulse",  nullptr,            "x.X.x.X.x.X.x.X.", "x.X.x.X.x.X.x.X.", 3, 2,  8, 0.48f, 0.70f, 0.64f, 0.12f, 0.38f },
    { "Open Clean",           nullptr,            "XXXXXXXXXXXXXXXX", "XXXXXXXXXXXXXXXX", 0, 0, 16, 0.35f, 0.82f, 0.45f, 0.00f, 0.65f }
}};

// Page 1: GRAIN
constexpr std::array<PresetDef, 12> kFxSeqGrainPresets {{
    makePreset("Tight Micro Stutter", std::array<ParamSetting, 7> {{
        { "GLITCH_CHOP", 0.72f }, { "GLITCH_GRAIN_MS", 24.0f }, { "GLITCH_REVERSE", 0.10f },
        { "GLITCH_GRAIN_PITCH", 0.0f }, { "GLITCH_GRAIN_SCATTER", 0.12f }, { "GLITCH_GRAIN_DENSITY", 0.95f },
        { "GLITCH_GRAIN_SPREAD", 0.30f }
    }}),
    makePreset("Reverse Swell Chop", std::array<ParamSetting, 7> {{
        { "GLITCH_CHOP", 0.65f }, { "GLITCH_GRAIN_MS", 72.0f }, { "GLITCH_REVERSE", 0.90f },
        { "GLITCH_GRAIN_PITCH", 0.0f }, { "GLITCH_GRAIN_SCATTER", 0.28f }, { "GLITCH_GRAIN_DENSITY", 0.86f },
        { "GLITCH_GRAIN_SPREAD", 0.65f }
    }}),
    makePreset("Octave Up Shimmer", std::array<ParamSetting, 7> {{
        { "GLITCH_CHOP", 0.58f }, { "GLITCH_GRAIN_MS", 54.0f }, { "GLITCH_REVERSE", 0.35f },
        { "GLITCH_GRAIN_PITCH", 12.0f }, { "GLITCH_GRAIN_SCATTER", 0.35f }, { "GLITCH_GRAIN_DENSITY", 0.90f },
        { "GLITCH_GRAIN_SPREAD", 0.82f }
    }}),
    makePreset("Dark Octave Drop", std::array<ParamSetting, 7> {{
        { "GLITCH_CHOP", 0.62f }, { "GLITCH_GRAIN_MS", 92.0f }, { "GLITCH_REVERSE", 0.25f },
        { "GLITCH_GRAIN_PITCH", -12.0f }, { "GLITCH_GRAIN_SCATTER", 0.20f }, { "GLITCH_GRAIN_DENSITY", 0.92f },
        { "GLITCH_GRAIN_SPREAD", 0.45f }
    }}),
    makePreset("Fifth Harmonic Cloud", std::array<ParamSetting, 7> {{
        { "GLITCH_CHOP", 0.52f }, { "GLITCH_GRAIN_MS", 66.0f }, { "GLITCH_REVERSE", 0.45f },
        { "GLITCH_GRAIN_PITCH", 7.0f }, { "GLITCH_GRAIN_SCATTER", 0.42f }, { "GLITCH_GRAIN_DENSITY", 0.84f },
        { "GLITCH_GRAIN_SPREAD", 0.88f }
    }}),
    makePreset("Scattered Glitch Dust", std::array<ParamSetting, 7> {{
        { "GLITCH_CHOP", 0.78f }, { "GLITCH_GRAIN_MS", 32.0f }, { "GLITCH_REVERSE", 0.60f },
        { "GLITCH_GRAIN_PITCH", 0.0f }, { "GLITCH_GRAIN_SCATTER", 0.88f }, { "GLITCH_GRAIN_DENSITY", 0.48f },
        { "GLITCH_GRAIN_SPREAD", 1.00f }
    }}),
    makePreset("Dense Ambient Wash", std::array<ParamSetting, 7> {{
        { "GLITCH_CHOP", 0.56f }, { "GLITCH_GRAIN_MS", 128.0f }, { "GLITCH_REVERSE", 0.50f },
        { "GLITCH_GRAIN_PITCH", 0.0f }, { "GLITCH_GRAIN_SCATTER", 0.55f }, { "GLITCH_GRAIN_DENSITY", 1.00f },
        { "GLITCH_GRAIN_SPREAD", 0.92f }
    }}),
    makePreset("Psy Acid Slices", std::array<ParamSetting, 7> {{
        { "GLITCH_CHOP", 0.82f }, { "GLITCH_GRAIN_MS", 28.0f }, { "GLITCH_REVERSE", 0.48f },
        { "GLITCH_GRAIN_PITCH", 5.0f }, { "GLITCH_GRAIN_SCATTER", 0.52f }, { "GLITCH_GRAIN_DENSITY", 0.78f },
        { "GLITCH_GRAIN_SPREAD", 0.90f }
    }}),
    makePreset("Gappy Sparse Perc", std::array<ParamSetting, 7> {{
        { "GLITCH_CHOP", 0.74f }, { "GLITCH_GRAIN_MS", 36.0f }, { "GLITCH_REVERSE", 0.20f },
        { "GLITCH_GRAIN_PITCH", 0.0f }, { "GLITCH_GRAIN_SCATTER", 0.30f }, { "GLITCH_GRAIN_DENSITY", 0.30f },
        { "GLITCH_GRAIN_SPREAD", 0.55f }
    }}),
    makePreset("Subtle Stereo Grain", std::array<ParamSetting, 7> {{
        { "GLITCH_CHOP", 0.30f }, { "GLITCH_GRAIN_MS", 58.0f }, { "GLITCH_REVERSE", 0.18f },
        { "GLITCH_GRAIN_PITCH", 0.0f }, { "GLITCH_GRAIN_SCATTER", 0.25f }, { "GLITCH_GRAIN_DENSITY", 0.88f },
        { "GLITCH_GRAIN_SPREAD", 0.78f }
    }}),
    makePreset("Detuned Minor Drop", std::array<ParamSetting, 7> {{
        { "GLITCH_CHOP", 0.66f }, { "GLITCH_GRAIN_MS", 62.0f }, { "GLITCH_REVERSE", 0.55f },
        { "GLITCH_GRAIN_PITCH", -3.0f }, { "GLITCH_GRAIN_SCATTER", 0.46f }, { "GLITCH_GRAIN_DENSITY", 0.76f },
        { "GLITCH_GRAIN_SPREAD", 0.72f }
    }}),
    makePreset("Hyper Buzz Swarm", std::array<ParamSetting, 7> {{
        { "GLITCH_CHOP", 0.92f }, { "GLITCH_GRAIN_MS", 16.5f }, { "GLITCH_REVERSE", 0.72f },
        { "GLITCH_GRAIN_PITCH", 12.0f }, { "GLITCH_GRAIN_SCATTER", 0.78f }, { "GLITCH_GRAIN_DENSITY", 0.96f },
        { "GLITCH_GRAIN_SPREAD", 1.00f }
    }})
}};

// Page 2: FILT (pure filter parameters — Bitcrusher is its own dedicated FX-SEQ effect row)
constexpr std::array<PresetDef, 12> kFxSeqFiltPresets {{
    makePreset("Warm Step LP", std::array<ParamSetting, 3> {{
        { "GLITCH_FILT_MODE", 0.0f }, { "GLITCH_FILTER", 0.48f }, { "GLITCH_FILT_RES", 0.34f }
    }}),
    makePreset("Deep Acid LP", std::array<ParamSetting, 3> {{
        { "GLITCH_FILT_MODE", 0.0f }, { "GLITCH_FILTER", 0.78f }, { "GLITCH_FILT_RES", 0.76f }
    }}),
    makePreset("Resonant BP Talk", std::array<ParamSetting, 3> {{
        { "GLITCH_FILT_MODE", 1.0f }, { "GLITCH_FILTER", 0.68f }, { "GLITCH_FILT_RES", 0.72f }
    }}),
    makePreset("Tight BP Perc", std::array<ParamSetting, 3> {{
        { "GLITCH_FILT_MODE", 1.0f }, { "GLITCH_FILTER", 0.82f }, { "GLITCH_FILT_RES", 0.58f }
    }}),
    makePreset("Crispy Acid HP", std::array<ParamSetting, 3> {{
        { "GLITCH_FILT_MODE", 2.0f }, { "GLITCH_FILTER", 0.62f }, { "GLITCH_FILT_RES", 0.66f }
    }}),
    makePreset("Airy HP Sweep", std::array<ParamSetting, 3> {{
        { "GLITCH_FILT_MODE", 2.0f }, { "GLITCH_FILTER", 0.45f }, { "GLITCH_FILT_RES", 0.38f }
    }}),
    makePreset("Vocal Formant Steps", std::array<ParamSetting, 3> {{
        { "GLITCH_FILT_MODE", 3.0f }, { "GLITCH_FILTER", 0.72f }, { "GLITCH_FILT_RES", 0.68f }
    }}),
    makePreset("Alien Formant Peak", std::array<ParamSetting, 3> {{
        { "GLITCH_FILT_MODE", 3.0f }, { "GLITCH_FILTER", 0.86f }, { "GLITCH_FILT_RES", 0.82f }
    }}),
    makePreset("Liquid Sub LP", std::array<ParamSetting, 3> {{
        { "GLITCH_FILT_MODE", 0.0f }, { "GLITCH_FILTER", 0.64f }, { "GLITCH_FILT_RES", 0.52f }
    }}),
    makePreset("Telephone Step Band", std::array<ParamSetting, 3> {{
        { "GLITCH_FILT_MODE", 1.0f }, { "GLITCH_FILTER", 0.74f }, { "GLITCH_FILT_RES", 0.48f }
    }}),
    makePreset("Subtle Filter Motion", std::array<ParamSetting, 3> {{
        { "GLITCH_FILT_MODE", 0.0f }, { "GLITCH_FILTER", 0.28f }, { "GLITCH_FILT_RES", 0.24f }
    }}),
    makePreset("Extreme Acid Scream", std::array<ParamSetting, 3> {{
        { "GLITCH_FILT_MODE", 2.0f }, { "GLITCH_FILTER", 0.90f }, { "GLITCH_FILT_RES", 0.88f }
    }})
}};

// Page 3: REV
constexpr std::array<PresetDef, 12> kFxSeqRevPresets {{
    makePreset("Lush Plate Throws", std::array<ParamSetting, 8> {{
        { "GLITCH_REV_STYLE", 0.0f }, { "GLITCH_REV_WET", 0.50f }, { "GLITCH_REV_DECAY", 0.58f },
        { "GLITCH_REV_AUTO", 0.82f }, { "GLITCH_REV_PREDELAY", 22.0f }, { "GLITCH_REV_LOCUT", 220.0f },
        { "GLITCH_REV_HICUT", 12500.0f }, { "GLITCH_REV_WIDTH", 1.15f }
    }}),
    makePreset("Dark Hall Wash", std::array<ParamSetting, 8> {{
        { "GLITCH_REV_STYLE", 1.0f }, { "GLITCH_REV_WET", 0.58f }, { "GLITCH_REV_DECAY", 0.72f },
        { "GLITCH_REV_AUTO", 0.65f }, { "GLITCH_REV_PREDELAY", 32.0f }, { "GLITCH_REV_LOCUT", 160.0f },
        { "GLITCH_REV_HICUT", 4200.0f }, { "GLITCH_REV_WIDTH", 1.25f }
    }}),
    makePreset("Shimmer Cloud Throws", std::array<ParamSetting, 8> {{
        { "GLITCH_REV_STYLE", 2.0f }, { "GLITCH_REV_WET", 0.54f }, { "GLITCH_REV_DECAY", 0.78f },
        { "GLITCH_REV_AUTO", 0.88f }, { "GLITCH_REV_PREDELAY", 45.0f }, { "GLITCH_REV_LOCUT", 280.0f },
        { "GLITCH_REV_HICUT", 15000.0f }, { "GLITCH_REV_WIDTH", 1.45f }
    }}),
    makePreset("Dub Spring Splash", std::array<ParamSetting, 8> {{
        { "GLITCH_REV_STYLE", 3.0f }, { "GLITCH_REV_WET", 0.62f }, { "GLITCH_REV_DECAY", 0.60f },
        { "GLITCH_REV_AUTO", 0.94f }, { "GLITCH_REV_PREDELAY", 18.0f }, { "GLITCH_REV_LOCUT", 320.0f },
        { "GLITCH_REV_HICUT", 5800.0f }, { "GLITCH_REV_WIDTH", 0.85f }
    }}),
    makePreset("Giant Cathedral", std::array<ParamSetting, 8> {{
        { "GLITCH_REV_STYLE", 4.0f }, { "GLITCH_REV_WET", 0.60f }, { "GLITCH_REV_DECAY", 0.88f },
        { "GLITCH_REV_AUTO", 0.72f }, { "GLITCH_REV_PREDELAY", 60.0f }, { "GLITCH_REV_LOCUT", 200.0f },
        { "GLITCH_REV_HICUT", 11000.0f }, { "GLITCH_REV_WIDTH", 1.55f }
    }}),
    makePreset("Tribal Tight Room", std::array<ParamSetting, 8> {{
        { "GLITCH_REV_STYLE", 5.0f }, { "GLITCH_REV_WET", 0.42f }, { "GLITCH_REV_DECAY", 0.34f },
        { "GLITCH_REV_AUTO", 0.78f }, { "GLITCH_REV_PREDELAY", 8.0f }, { "GLITCH_REV_LOCUT", 240.0f },
        { "GLITCH_REV_HICUT", 8200.0f }, { "GLITCH_REV_WIDTH", 1.00f }
    }}),
    makePreset("Always-On Ambient Bed", std::array<ParamSetting, 8> {{
        { "GLITCH_REV_STYLE", 2.0f }, { "GLITCH_REV_WET", 0.48f }, { "GLITCH_REV_DECAY", 0.82f },
        { "GLITCH_REV_AUTO", 0.15f }, { "GLITCH_REV_PREDELAY", 36.0f }, { "GLITCH_REV_LOCUT", 260.0f },
        { "GLITCH_REV_HICUT", 10000.0f }, { "GLITCH_REV_WIDTH", 1.40f }
    }}),
    makePreset("Pre-Delay Dub Throw", std::array<ParamSetting, 8> {{
        { "GLITCH_REV_STYLE", 3.0f }, { "GLITCH_REV_WET", 0.68f }, { "GLITCH_REV_DECAY", 0.64f },
        { "GLITCH_REV_AUTO", 0.96f }, { "GLITCH_REV_PREDELAY", 120.0f }, { "GLITCH_REV_LOCUT", 360.0f },
        { "GLITCH_REV_HICUT", 6500.0f }, { "GLITCH_REV_WIDTH", 1.20f }
    }}),
    makePreset("High-Passed Air Tail", std::array<ParamSetting, 8> {{
        { "GLITCH_REV_STYLE", 0.0f }, { "GLITCH_REV_WET", 0.46f }, { "GLITCH_REV_DECAY", 0.66f },
        { "GLITCH_REV_AUTO", 0.80f }, { "GLITCH_REV_PREDELAY", 28.0f }, { "GLITCH_REV_LOCUT", 620.0f },
        { "GLITCH_REV_HICUT", 17000.0f }, { "GLITCH_REV_WIDTH", 1.35f }
    }}),
    makePreset("Narrow Mono Vintage", std::array<ParamSetting, 8> {{
        { "GLITCH_REV_STYLE", 3.0f }, { "GLITCH_REV_WET", 0.50f }, { "GLITCH_REV_DECAY", 0.52f },
        { "GLITCH_REV_AUTO", 0.85f }, { "GLITCH_REV_PREDELAY", 14.0f }, { "GLITCH_REV_LOCUT", 300.0f },
        { "GLITCH_REV_HICUT", 4600.0f }, { "GLITCH_REV_WIDTH", 0.25f }
    }}),
    makePreset("Wide Space Bloom", std::array<ParamSetting, 8> {{
        { "GLITCH_REV_STYLE", 4.0f }, { "GLITCH_REV_WET", 0.64f }, { "GLITCH_REV_DECAY", 0.84f },
        { "GLITCH_REV_AUTO", 0.90f }, { "GLITCH_REV_PREDELAY", 48.0f }, { "GLITCH_REV_LOCUT", 220.0f },
        { "GLITCH_REV_HICUT", 12000.0f }, { "GLITCH_REV_WIDTH", 1.80f }
    }}),
    makePreset("Short Slap Ambience", std::array<ParamSetting, 8> {{
        { "GLITCH_REV_STYLE", 5.0f }, { "GLITCH_REV_WET", 0.36f }, { "GLITCH_REV_DECAY", 0.24f },
        { "GLITCH_REV_AUTO", 0.70f }, { "GLITCH_REV_PREDELAY", 40.0f }, { "GLITCH_REV_LOCUT", 200.0f },
        { "GLITCH_REV_HICUT", 9500.0f }, { "GLITCH_REV_WIDTH", 1.05f }
    }})
}};

// Page 4: ECHO
constexpr std::array<PresetDef, 12> kFxSeqEchoPresets {{
    makePreset("Classic 3-Step Call", std::array<ParamSetting, 4> {{
        { "GLITCH_ECHO_TIME", 2.0f }, { "GLITCH_ECHO", 0.55f }, { "GLITCH_ECHO_FB", 0.38f }, { "GLITCH_ECHO_PITCH", 0.0f }
    }}),
    makePreset("Octave Up Answer", std::array<ParamSetting, 4> {{
        { "GLITCH_ECHO_TIME", 2.0f }, { "GLITCH_ECHO", 0.58f }, { "GLITCH_ECHO_FB", 0.46f }, { "GLITCH_ECHO_PITCH", 12.0f }
    }}),
    makePreset("Dark Sub Answer", std::array<ParamSetting, 4> {{
        { "GLITCH_ECHO_TIME", 3.0f }, { "GLITCH_ECHO", 0.52f }, { "GLITCH_ECHO_FB", 0.42f }, { "GLITCH_ECHO_PITCH", -12.0f }
    }}),
    makePreset("Tight 1-Step Slap", std::array<ParamSetting, 4> {{
        { "GLITCH_ECHO_TIME", 0.0f }, { "GLITCH_ECHO", 0.48f }, { "GLITCH_ECHO_FB", 0.28f }, { "GLITCH_ECHO_PITCH", 0.0f }
    }}),
    makePreset("Fifth Climb Spiral", std::array<ParamSetting, 4> {{
        { "GLITCH_ECHO_TIME", 1.0f }, { "GLITCH_ECHO", 0.62f }, { "GLITCH_ECHO_FB", 0.62f }, { "GLITCH_ECHO_PITCH", 7.0f }
    }}),
    makePreset("Dub 6-Step Polyrhythm", std::array<ParamSetting, 4> {{
        { "GLITCH_ECHO_TIME", 4.0f }, { "GLITCH_ECHO", 0.66f }, { "GLITCH_ECHO_FB", 0.68f }, { "GLITCH_ECHO_PITCH", 0.0f }
    }}),
    makePreset("Long 8-Step Dub Wash", std::array<ParamSetting, 4> {{
        { "GLITCH_ECHO_TIME", 5.0f }, { "GLITCH_ECHO", 0.60f }, { "GLITCH_ECHO_FB", 0.76f }, { "GLITCH_ECHO_PITCH", 0.0f }
    }}),
    makePreset("Minor Third Bounce", std::array<ParamSetting, 4> {{
        { "GLITCH_ECHO_TIME", 1.0f }, { "GLITCH_ECHO", 0.56f }, { "GLITCH_ECHO_FB", 0.48f }, { "GLITCH_ECHO_PITCH", 3.0f }
    }}),
    makePreset("Falling Psy Dive", std::array<ParamSetting, 4> {{
        { "GLITCH_ECHO_TIME", 2.0f }, { "GLITCH_ECHO", 0.64f }, { "GLITCH_ECHO_FB", 0.65f }, { "GLITCH_ECHO_PITCH", -5.0f }
    }}),
    makePreset("Subtle 4-Step Shadow", std::array<ParamSetting, 4> {{
        { "GLITCH_ECHO_TIME", 3.0f }, { "GLITCH_ECHO", 0.34f }, { "GLITCH_ECHO_FB", 0.30f }, { "GLITCH_ECHO_PITCH", 0.0f }
    }}),
    makePreset("Ratchet 1-Step Rise", std::array<ParamSetting, 4> {{
        { "GLITCH_ECHO_TIME", 0.0f }, { "GLITCH_ECHO", 0.68f }, { "GLITCH_ECHO_FB", 0.64f }, { "GLITCH_ECHO_PITCH", 2.0f }
    }}),
    makePreset("Infinite Space Replies", std::array<ParamSetting, 4> {{
        { "GLITCH_ECHO_TIME", 4.0f }, { "GLITCH_ECHO", 0.58f }, { "GLITCH_ECHO_FB", 0.84f }, { "GLITCH_ECHO_PITCH", 12.0f }
    }})
}};

// Page 5: PITCH
constexpr std::array<PresetDef, 12> kFxSeqPitchPresets {{
    makePreset("Tribal Minor Groove", std::array<ParamSetting, 4> {{
        { "GLITCH_GROOVE", 0.0f }, { "GLITCH_INTERVALS", 0.0f }, { "GLITCH_MELODY", 0.48f }, { "GLITCH_BEND", 2.0f }
    }}),
    makePreset("Psy Phrygian Tension", std::array<ParamSetting, 4> {{
        { "GLITCH_GROOVE", 4.0f }, { "GLITCH_INTERVALS", 1.0f }, { "GLITCH_MELODY", 0.68f }, { "GLITCH_BEND", 3.0f }
    }}),
    makePreset("Acid Octave Bounce", std::array<ParamSetting, 4> {{
        { "GLITCH_GROOVE", 9.0f }, { "GLITCH_INTERVALS", 5.0f }, { "GLITCH_MELODY", 0.72f }, { "GLITCH_BEND", 5.0f }
    }}),
    makePreset("Fifth Power Jumps", std::array<ParamSetting, 4> {{
        { "GLITCH_GROOVE", 1.0f }, { "GLITCH_INTERVALS", 4.0f }, { "GLITCH_MELODY", 0.58f }, { "GLITCH_BEND", 2.0f }
    }}),
    makePreset("Dark Sub Drops", std::array<ParamSetting, 4> {{
        { "GLITCH_GROOVE", 11.0f }, { "GLITCH_INTERVALS", 15.0f }, { "GLITCH_MELODY", 0.52f }, { "GLITCH_BEND", 7.0f }
    }}),
    makePreset("Hijaz Desert Lead", std::array<ParamSetting, 4> {{
        { "GLITCH_GROOVE", 8.0f }, { "GLITCH_INTERVALS", 12.0f }, { "GLITCH_MELODY", 0.74f }, { "GLITCH_BEND", 1.5f }
    }}),
    makePreset("Pentatonic Lift", std::array<ParamSetting, 4> {{
        { "GLITCH_GROOVE", 10.0f }, { "GLITCH_INTERVALS", 10.0f }, { "GLITCH_MELODY", 0.62f }, { "GLITCH_BEND", 2.0f }
    }}),
    makePreset("Chaos Dim Arpeggio", std::array<ParamSetting, 4> {{
        { "GLITCH_GROOVE", 5.0f }, { "GLITCH_INTERVALS", 13.0f }, { "GLITCH_MELODY", 0.85f }, { "GLITCH_BEND", 6.0f }
    }}),
    makePreset("Dub Skank Bend", std::array<ParamSetting, 4> {{
        { "GLITCH_GROOVE", 3.0f }, { "GLITCH_INTERVALS", 2.0f }, { "GLITCH_MELODY", 0.32f }, { "GLITCH_BEND", 4.0f }
    }}),
    makePreset("Octave Wide Jump", std::array<ParamSetting, 4> {{
        { "GLITCH_GROOVE", 6.0f }, { "GLITCH_INTERVALS", 7.0f }, { "GLITCH_MELODY", 0.78f }, { "GLITCH_BEND", 12.0f }
    }}),
    makePreset("Quartal Sci-Fi", std::array<ParamSetting, 4> {{
        { "GLITCH_GROOVE", 7.0f }, { "GLITCH_INTERVALS", 14.0f }, { "GLITCH_MELODY", 0.64f }, { "GLITCH_BEND", 3.5f }
    }}),
    makePreset("Subtle Micro Bend", std::array<ParamSetting, 4> {{
        { "GLITCH_GROOVE", 10.0f }, { "GLITCH_INTERVALS", 11.0f }, { "GLITCH_MELODY", 0.22f }, { "GLITCH_BEND", 1.0f }
    }})
}};

// Page 6: TIME
constexpr std::array<PresetDef, 12> kFxSeqTimePresets {{
    makePreset("Classic 2-3-4 Ratchet", std::array<ParamSetting, 3> {{
        { "GLITCH_TIME_SET", 0.0f }, { "GLITCH_TIME_CHANCE", 1.00f }, { "GLITCH_TIME_SHAPE", 0.00f }
    }}),
    makePreset("Tight 2-4-8 Rolls", std::array<ParamSetting, 3> {{
        { "GLITCH_TIME_SET", 1.0f }, { "GLITCH_TIME_CHANCE", 1.00f }, { "GLITCH_TIME_SHAPE", -0.25f }
    }}),
    makePreset("Triplet 3-6-12 Flurry", std::array<ParamSetting, 3> {{
        { "GLITCH_TIME_SET", 2.0f }, { "GLITCH_TIME_CHANCE", 1.00f }, { "GLITCH_TIME_SHAPE", -0.15f }
    }}),
    makePreset("Building Snare Roll", std::array<ParamSetting, 3> {{
        { "GLITCH_TIME_SET", 4.0f }, { "GLITCH_TIME_CHANCE", 1.00f }, { "GLITCH_TIME_SHAPE", 0.80f }
    }}),
    makePreset("Fading Echo Bursts", std::array<ParamSetting, 3> {{
        { "GLITCH_TIME_SET", 1.0f }, { "GLITCH_TIME_CHANCE", 1.00f }, { "GLITCH_TIME_SHAPE", -0.78f }
    }}),
    makePreset("Occasional Glitch 45%", std::array<ParamSetting, 3> {{
        { "GLITCH_TIME_SET", 3.0f }, { "GLITCH_TIME_CHANCE", 0.45f }, { "GLITCH_TIME_SHAPE", -0.20f }
    }}),
    makePreset("Probabilistic Triplets", std::array<ParamSetting, 3> {{
        { "GLITCH_TIME_SET", 2.0f }, { "GLITCH_TIME_CHANCE", 0.62f }, { "GLITCH_TIME_SHAPE", 0.35f }
    }}),
    makePreset("Fast 4-8-16 Drill", std::array<ParamSetting, 3> {{
        { "GLITCH_TIME_SET", 4.0f }, { "GLITCH_TIME_CHANCE", 0.90f }, { "GLITCH_TIME_SHAPE", -0.35f }
    }}),
    makePreset("Mixed Poly 2-3-6", std::array<ParamSetting, 3> {{
        { "GLITCH_TIME_SET", 3.0f }, { "GLITCH_TIME_CHANCE", 0.85f }, { "GLITCH_TIME_SHAPE", 0.10f }
    }}),
    makePreset("Swelling Stutter Rise", std::array<ParamSetting, 3> {{
        { "GLITCH_TIME_SET", 0.0f }, { "GLITCH_TIME_CHANCE", 0.92f }, { "GLITCH_TIME_SHAPE", 0.65f }
    }}),
    makePreset("Sparse Surprise 25%", std::array<ParamSetting, 3> {{
        { "GLITCH_TIME_SET", 4.0f }, { "GLITCH_TIME_CHANCE", 0.25f }, { "GLITCH_TIME_SHAPE", -0.50f }
    }}),
    makePreset("Ghost Tap Fade", std::array<ParamSetting, 3> {{
        { "GLITCH_TIME_SET", 0.0f }, { "GLITCH_TIME_CHANCE", 0.70f }, { "GLITCH_TIME_SHAPE", -0.90f }
    }})
}};

// Compile-time guarantee: every rack effect and every FX-SEQ page has at least 10 presets.
static_assert(kDistortionPresets.size() >= 10);
static_assert(kChorusPresets.size() >= 10);
static_assert(kDelayPresets.size() >= 10);
static_assert(kReverbPresets.size() >= 10);
static_assert(kPhaserPresets.size() >= 10);
static_assert(kFlangerPresets.size() >= 10);
static_assert(kCompressorPresets.size() >= 10);
static_assert(kEqPresets.size() >= 10);
static_assert(kCrushPresets.size() >= 10);
static_assert(kTremoloPresets.size() >= 10);
static_assert(kFilterPresets.size() >= 10);
static_assert(kTapePresets.size() >= 10);
static_assert(kStutterPresets.size() >= 10);
static_assert(kGranularPresets.size() >= 10);
static_assert(kRingModPresets.size() >= 10);
static_assert(kResonatorPresets.size() >= 10);
static_assert(kPitchPresets.size() >= 10);
static_assert(kTransientPresets.size() >= 10);
static_assert(kFormantPresets.size() >= 10);
static_assert(kFxSeqGatePresets.size() >= 10);
static_assert(kFxSeqGrainPresets.size() >= 10);
static_assert(kFxSeqFiltPresets.size() >= 10);
static_assert(kFxSeqRevPresets.size() >= 10);
static_assert(kFxSeqEchoPresets.size() >= 10);
static_assert(kFxSeqPitchPresets.size() >= 10);
static_assert(kFxSeqTimePresets.size() >= 10);

PresetTable tableForRackEffect(int effectType) noexcept
{
    switch (effectType)
    {
        case FxChain::distortion:   return { kDistortionPresets.data(), kDistortionPresets.size(), "FX_DIST_ENABLE" };
        case FxChain::chorusFx:     return { kChorusPresets.data(),     kChorusPresets.size(),     "FX_CHORUS_ENABLE" };
        case FxChain::delayFx:      return { kDelayPresets.data(),      kDelayPresets.size(),      "FX_DELAY_ENABLE" };
        case FxChain::reverbFx:     return { kReverbPresets.data(),     kReverbPresets.size(),     "FX_REVERB_ENABLE" };
        case FxChain::phaserFx:     return { kPhaserPresets.data(),     kPhaserPresets.size(),     "FX_PHASER_ENABLE" };
        case FxChain::flangerFx:    return { kFlangerPresets.data(),    kFlangerPresets.size(),    "FX_FLANGER_ENABLE" };
        case FxChain::compressorFx: return { kCompressorPresets.data(), kCompressorPresets.size(), "FX_COMP_ENABLE" };
        case FxChain::eqFx:         return { kEqPresets.data(),         kEqPresets.size(),         "FX_EQ_ENABLE" };
        case FxChain::crushFx:      return { kCrushPresets.data(),      kCrushPresets.size(),      "FX_CRUSH_ENABLE" };
        case FxChain::tremoloFx:    return { kTremoloPresets.data(),    kTremoloPresets.size(),    "FX_TREM_ENABLE" };
        case FxChain::filterFx:     return { kFilterPresets.data(),     kFilterPresets.size(),     "FX_FILTER_ENABLE" };
        case FxChain::tapeStopFx:   return { kTapePresets.data(),       kTapePresets.size(),       "FX_TAPE_ENABLE" };
        case FxChain::stutterFx:    return { kStutterPresets.data(),    kStutterPresets.size(),    "FX_STUTTER_ENABLE" };
        case FxChain::granularFx:   return { kGranularPresets.data(),   kGranularPresets.size(),   "FX_GRAIN_ENABLE" };
        case FxChain::ringModFx:    return { kRingModPresets.data(),    kRingModPresets.size(),    "FX_RING_ENABLE" };
        case FxChain::resonatorFx:  return { kResonatorPresets.data(),  kResonatorPresets.size(),  "FX_RES_ENABLE" };
        case FxChain::pitchFx:      return { kPitchPresets.data(),      kPitchPresets.size(),      "FX_PITCH_ENABLE" };
        case FxChain::transientFx:  return { kTransientPresets.data(),  kTransientPresets.size(),  "FX_TRANS_ENABLE" };
        case FxChain::formantFx:    return { kFormantPresets.data(),    kFormantPresets.size(),    "FX_FORMANT_ENABLE" };
        default:                    return {};
    }
}

PresetTable tableForFxSeqPage(int pageIndex) noexcept
{
    switch (pageIndex)
    {
        case 1:  return { kFxSeqGrainPresets.data(),      kFxSeqGrainPresets.size(),      nullptr };
        case 2:  return { kFxSeqFiltPresets.data(),       kFxSeqFiltPresets.size(),       nullptr };
        case 3:  return { kFxSeqRevPresets.data(),        kFxSeqRevPresets.size(),        nullptr };
        case 4:  return { kFxSeqEchoPresets.data(),       kFxSeqEchoPresets.size(),       nullptr };
        case 5:  return { kFxSeqPitchPresets.data(),      kFxSeqPitchPresets.size(),      nullptr };
        case 6:  return { kFxSeqTimePresets.data(),       kFxSeqTimePresets.size(),       nullptr };
        default: return {};
    }
}
} // namespace

namespace FxPresets
{
int getRackEffectPresetCount(int effectType) noexcept
{
    return (int) tableForRackEffect(effectType).size;
}

juce::StringArray getRackEffectPresetNames(int effectType)
{
    juce::StringArray names;
    const auto table = tableForRackEffect(effectType);
    for (size_t i = 0; i < table.size; ++i)
        names.add(table.data[i].name);
    return names;
}

void applyRackEffectPreset(juce::AudioProcessorValueTreeState& apvts,
                           int effectType,
                           int bank,
                           int presetIndex,
                           bool alsoEnable)
{
    const auto table = tableForRackEffect(effectType);
    if (table.data == nullptr || ! juce::isPositiveAndBelow(presetIndex, (int) table.size))
        return;

    if (alsoEnable && table.enableParamId != nullptr)
        setParam(apvts, bankParamId(table.enableParamId, bank), 1.0f);

    const auto& preset = table.data[(size_t) presetIndex];
    for (size_t i = 0; i < preset.count; ++i)
        setParam(apvts, bankParamId(preset.params[i].id, bank), preset.params[i].value);
}

void forEachRackPresetParam(int effectType,
                            int bank,
                            int presetIndex,
                            const std::function<void(const juce::String&, float)>& set)
{
    const auto table = tableForRackEffect(effectType);
    if (table.data == nullptr || ! juce::isPositiveAndBelow(presetIndex, (int) table.size))
        return;

    const auto& preset = table.data[(size_t) presetIndex];
    for (size_t i = 0; i < preset.count; ++i)
        set(bankParamId(preset.params[i].id, bank), preset.params[i].value);
}

juce::StringArray getFxSeqPagePresetNames(int pageIndex)
{
    juce::StringArray names;
    if (pageIndex == 0)
    {
        for (const auto& p : kFxSeqGatePresets)
            names.add(p.name);
        return names;
    }
    const auto table = tableForFxSeqPage(pageIndex);
    for (size_t i = 0; i < table.size; ++i)
        names.add(table.data[i].name);
    return names;
}

juce::StringArray getFxSeqPagePresetMenuEntries(int pageIndex)
{
    if (pageIndex != 0)
        return getFxSeqPagePresetNames(pageIndex);

    juce::StringArray entries;
    for (const auto& p : kFxSeqGatePresets)
    {
        if (p.section != nullptr)
            entries.add(juce::String("#") + p.section);
        entries.add(p.name);
    }
    return entries;
}

void applyFxSeqPagePreset(juce::AudioProcessorValueTreeState& apvts,
                          int pageIndex,
                          int presetIndex,
                          uint32_t lockMask)
{
    const auto setUnlocked = [&apvts, lockMask](const juce::String& id, float value)
    {
        if (GlitchStepEngine::isParamLocked(id, lockMask))
            return;
        setParam(apvts, id, value);
    };

    if (pageIndex == 0)
    {
        if (! juce::isPositiveAndBelow(presetIndex, (int) kFxSeqGatePresets.size()))
            return;
        // Gate presets only update the stereo L/R step pattern and leave all parameter knobs / grid / length untouched
        const auto& p = kFxSeqGatePresets[(size_t) presetIndex];
        for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
        {
            setUnlocked("GLITCH_TGATE_STEP_" + juce::String(step), gateCharToLevel(p.stepsL[step]));
            setUnlocked("GLITCH_TGATE_STEP_R_" + juce::String(step), gateCharToLevel(p.stepsR[step]));
        }
        return;
    }

    const auto table = tableForFxSeqPage(pageIndex);
    if (table.data == nullptr || ! juce::isPositiveAndBelow(presetIndex, (int) table.size))
        return;

    const auto& preset = table.data[(size_t) presetIndex];
    for (size_t i = 0; i < preset.count; ++i)
        setUnlocked(preset.params[i].id, preset.params[i].value);
}
} // namespace FxPresets
