#pragma once

#include <JuceHeader.h>
#include "FxChain.h"
#include "GlitchStepEngine.h"
#include <functional>

namespace FxPresets
{
    static constexpr int numFxSeqPresetPages = 7; // GATE, GRAIN, FILT, REV, ECHO, PITCH, TIME

    int getRackEffectPresetCount(int effectType) noexcept;
    juce::StringArray getRackEffectPresetNames(int effectType);
    void applyRackEffectPreset(juce::AudioProcessorValueTreeState& apvts,
                               int effectType,
                               int bank,
                               int presetIndex,
                               bool alsoEnable);
    void forEachRackPresetParam(int effectType,
                                int bank,
                                int presetIndex,
                                const std::function<void(const juce::String&, float)>& set);

    juce::StringArray getFxSeqPagePresetNames(int pageIndex);
    // Returns menu entries with optional "#Heading" section titles (used for grouped menus like GATE patterns)
    juce::StringArray getFxSeqPagePresetMenuEntries(int pageIndex);
    void applyFxSeqPagePreset(juce::AudioProcessorValueTreeState& apvts,
                              int pageIndex,
                              int presetIndex,
                              uint32_t lockMask = 0);
}
