#pragma once

#include <JuceHeader.h>
#include "../Data/MultiFilter.h"
#include "StepperComboBox.h"
#include <functional>

class FilterComponent : public juce::Component,
                        public juce::TooltipClient,
                        private juce::Timer
{
public:
    FilterComponent(juce::AudioProcessorValueTreeState& apvts,
                    juce::String filterTypeId,
                    juce::String slopeId,
                    juce::String cutoffId,
                    juce::String resId,
                    juce::String envDepthId,
                    juce::String driveId,
                    juce::String fatId,
                    juce::String keytrackId,
                    juce::String velId,
                    juce::String displayName,
                    juce::String enableId = {});

    ~FilterComponent() override;

    juce::String getTooltip() override;
    void paint(juce::Graphics&) override;
    void resized() override;
    void applyTheme();
    void setLiveCutoffProvider(std::function<float()> provider);

private:
    void timerCallback() override;
    void updateGraph();
    void updateReadouts();
    void setupKnob(juce::Slider& slider,
                   juce::Label& label,
                   const juce::String& paramId,
                   const juce::String& accessibleTitle,
                   juce::Colour accentColour,
                   const char* help,
                   std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>& attachment);
    static juce::String formatFrequencyValue(double hz);
    static juce::String formatSignedPercent(double value);

    juce::AudioProcessorValueTreeState& apvts;

    juce::TextButton enableToggle { "ON" };
    StepperComboBox filterTypeSelector;
    StepperComboBox filterSlopeSelector;

    juce::Slider cutoffSlider;
    juce::Slider resSlider;
    juce::Slider envSlider;
    juce::Slider driveSlider;
    juce::Slider fatSlider;
    juce::Slider keytrackSlider;
    juce::Slider velSlider;

    juce::Label cutoffLabel;
    juce::Label resLabel;
    juce::Label envLabel;
    juce::Label driveLabel;
    juce::Label fatLabel;
    juce::Label keytrackLabel;
    juce::Label velLabel;

    using SliderAttachment   = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboBoxAttachment = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment   = juce::AudioProcessorValueTreeState::ButtonAttachment;

    std::unique_ptr<ButtonAttachment> enableAttachment;
    std::unique_ptr<juce::ParameterAttachment> filterTypeAttachment;
    std::unique_ptr<juce::ParameterAttachment> filterSlopeAttachment;
    std::unique_ptr<SliderAttachment> cutoffAttachment;
    std::unique_ptr<SliderAttachment> resAttachment;
    std::unique_ptr<SliderAttachment> envAttachment;
    std::unique_ptr<SliderAttachment> driveAttachment;
    std::unique_ptr<SliderAttachment> fatAttachment;
    std::unique_ptr<SliderAttachment> keytrackAttachment;
    std::unique_ptr<SliderAttachment> velAttachment;

    juce::Rectangle<int> headerBadgeBounds;
    juce::Rectangle<int> graphBounds;
    juce::Rectangle<int> bottomStripBounds;
    juce::Path filterPath;

    std::function<float()> liveCutoffProvider;
    float displayCutoffHz { 0.0f };
    bool displayingLiveCutoff { false };
    int frameTick { 0 };
    bool hasEnableControl { false };

    juce::String paramIdType;
    juce::String paramIdSlope;
    juce::String paramIdCutoff;
    juce::String paramIdRes;
    juce::String paramIdEnv;
    juce::String paramIdDrive;
    juce::String paramIdFat;
    juce::String paramIdKeytrack;
    juce::String paramIdVel;
    juce::String filterName;
    juce::String shortBadge;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FilterComponent)
};
