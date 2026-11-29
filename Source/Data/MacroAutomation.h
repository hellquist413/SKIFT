#pragma once

#include <JuceHeader.h>
#include <array>
#include <cmath>

// Keyframe automation for the four macros. Each keyframe sits at a position in the pattern cycle,
// targets one macro and holds a value; its mode says how the value travels to the next keyframe
// of the same macro. The cycle wraps, so the last keyframe leads back into the first.
namespace MacroAutomation
{
constexpr int numKeyframes = 8;
constexpr int numMacros = 4;

enum Mode { step = 0, linear, smooth, easeIn, easeOut, wobble, numModes };

inline juce::StringArray modeNames()
{
    return { "Step", "Linear", "Smooth", "Ease In", "Ease Out", "Wobble" };
}

struct Keyframe
{
    bool on { false };
    float position { 0.0f };  // 0..1 through the cycle
    int macro { 0 };          // 0..3
    float value { 0.5f };     // 0..1
    int mode { smooth };
};

using Keyframes = std::array<Keyframe, numKeyframes>;

inline juce::String paramId(int keyframeIndex, const char* suffix)
{
    return "KEY_" + juce::String(keyframeIndex + 1) + "_" + suffix;
}

// How far along the way to the next keyframe we are, for progress t in 0..1.
inline float shape(int mode, float t) noexcept
{
    t = juce::jlimit(0.0f, 1.0f, t);
    switch (mode)
    {
        case step:    return 0.0f;
        case smooth:  return t * t * (3.0f - 2.0f * t);
        case easeIn:  return t * t;
        case easeOut: return 1.0f - (1.0f - t) * (1.0f - t);
        default:      return t; // linear, and the base line of wobble
    }
}

// Value of `macro` at `phase` (0..1), or -1 when no active keyframe targets that macro.
inline float evaluate(const Keyframes& keys, int macro, float phase) noexcept
{
    std::array<const Keyframe*, numKeyframes> sorted {};
    int count = 0;
    for (const auto& key : keys)
    {
        if (! key.on || key.macro != macro)
            continue;
        int insertAt = count;
        while (insertAt > 0 && sorted[(size_t) insertAt - 1]->position > key.position)
        {
            sorted[(size_t) insertAt] = sorted[(size_t) insertAt - 1];
            --insertAt;
        }
        sorted[(size_t) insertAt] = &key;
        ++count;
    }

    if (count == 0)
        return -1.0f;
    if (count == 1)
        return sorted[0]->value;

    phase = phase - std::floor(phase);
    int from = count - 1;
    for (int i = 0; i < count; ++i)
        if (sorted[(size_t) i]->position <= phase)
            from = i;
    if (phase < sorted[0]->position)
        from = count - 1;
    const int to = (from + 1) % count;

    float start = sorted[(size_t) from]->position;
    float end = sorted[(size_t) to]->position;
    if (to <= from)
        end += 1.0f;        // segment wraps over the end of the cycle
    if (phase < start)
        phase += 1.0f;

    const float span = end - start;
    const float t = span > 1.0e-5f ? (phase - start) / span : 0.0f;
    const int mode = sorted[(size_t) from]->mode;
    float value = sorted[(size_t) from]->value
                + (sorted[(size_t) to]->value - sorted[(size_t) from]->value) * shape(mode, t);

    // Wobble: a modulated glide that swings around the straight line and settles on the target
    if (mode == wobble)
        value += std::sin(juce::MathConstants<float>::twoPi * 4.0f * t)
               * std::sin(juce::MathConstants<float>::pi * t) * 0.14f;

    return juce::jlimit(0.0f, 1.0f, value);
}
}
