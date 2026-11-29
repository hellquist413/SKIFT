#pragma once

#include <JuceHeader.h>

// Envelope editor: Attack / Hold / Decay / Sustain / Release dials, a master CURVE dial,
// a Digital / Analog switch, and a graph where the handles set times and levels and
// each curved segment can be dragged to bend it on its own.
class AdsrComponent : public juce::Component,
                      public juce::TooltipClient
{
public:
    // Builds the editor for the envelope whose parameters share `prefix` ("AMP", "FILT", "MOD", "MOD2", ...).
    AdsrComponent(juce::AudioProcessorValueTreeState& apvts,
                  const juce::String& envelopeName,
                  const juce::String& prefix,
                  juce::Colour curveColour = juce::Colour(0xffffad3b),
                  const juce::String& bypassId = {},     // BYP toggle (empty: no button)
                  const juce::String& invertId = {});    // INV toggle, mod envelopes only (empty: no button)

    ~AdsrComponent() override;

    juce::String getTooltip() override;
    void paint(juce::Graphics&) override;
    void paintOverChildren(juce::Graphics&) override;
    void applyTheme(juce::Colour newAccent);
    void setDimmed(bool shouldBeDimmed);   // shown faded: the envelope is not in use
    // Where the DIGITAL switch sits (component coordinates); the editor puts MAP / LINK beside it
    juce::Rectangle<int> getModeButtonBounds() const { return modeButton.getBounds(); }
    void resized() override;
    void mouseMove(const juce::MouseEvent& event) override;
    void mouseExit(const juce::MouseEvent& event) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void mouseDoubleClick(const juce::MouseEvent& event) override;

private:
    // What the mouse is over or dragging in the graph
    enum class Target { none, attackHandle, holdHandle, decaySustainHandle, releaseHandle,
                        attackSegment, decaySegment, releaseSegment };

    struct GraphPoints
    {
        juce::Point<float> start, attackEnd, holdEnd, decayEnd, sustainEnd, releaseEnd;
    };

    void setSliderParams(juce::Slider& slider);
    void setupDial(juce::Slider& slider, juce::Label& label, const juce::String& title, const juce::String& paramId,
                   const char* help, std::unique_ptr<juce::AudioProcessorValueTreeState::SliderAttachment>& attachment);
    void updateReadouts();
    GraphPoints computeGraphPoints() const;
    Target hitTestGraph(juce::Point<float> position) const;
    juce::Point<float> toGraphSpace(juce::Point<float> screen) const;   // undoes the INV flip for mouse input
    float normalisedValue(const juce::String& paramId) const;
    float segmentCurve(Target segment) const;          // master curve + that segment's own offset
    juce::String segmentParamId(Target segment) const;
    void beginGesture(const juce::String& paramId);
    void endGesture(const juce::String& paramId);
    static juce::String formatTimeValue(double seconds);
    static juce::String formatPercentValue(double value);

    juce::AudioProcessorValueTreeState& apvts;
    juce::String attackId, holdId, decayId, sustainId, releaseId;
    juce::String curveId, attackCurveId, decayCurveId, releaseCurveId;
    juce::Colour accentColour;

    juce::Slider attackSlider, holdSlider, decaySlider, sustainSlider, releaseSlider, curveSlider;
    juce::Label attackLabel, holdLabel, decayLabel, sustainLabel, releaseLabel, curveLabel;

    juce::TextButton modeButton { "DIGITAL" };   // toggles Digital <-> Analog segment shapes
    juce::RangedAudioParameter* modeParam { nullptr };
    std::unique_ptr<juce::ParameterAttachment> modeAttachment;
    bool analogMode { false };

    juce::Rectangle<int> graphArea;
    Target activeTarget { Target::none };
    Target hoverTarget { Target::none };
    float dragStartY { 0.0f };
    float graphFit() const;          // horizontal stretch that makes the shape span the whole graph
    float dragFit { 0.0f };          // the stretch held while a handle is dragged; 0 when idle
    float dragStartOffset { 0.0f };

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    std::unique_ptr<SliderAttachment> attackAttachment, holdAttachment, decayAttachment,
                                      sustainAttachment, releaseAttachment, curveAttachment;

    bool dimmed { false };

    // BYP: the envelope is skipped (graph veiled). INV: the output is 1 - value (graph flipped).
    juce::TextButton bypassButton { "BYP" }, invertButton { "INV" };
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> bypassAttachment, invertAttachment;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(AdsrComponent)
};
