#pragma once

#include <JuceHeader.h>
#include "../Data/FxChain.h"
#include "../Data/FxPresets.h"
#include "../Data/LfoData.h"
#include "StepperComboBox.h"
#include <array>
#include <functional>
#include <memory>
#include <vector>

// The FX rack: eight slots across the window. Each slot holds one effect type (or stays empty),
// the signal runs left to right, and every effect ends in its own GAIN stage with a level meter.
class FxComponent final : public juce::Component,
                          public juce::TooltipClient,
                          private juce::Timer
{
public:
    // levelProvider returns the live peak level leaving an effect (FxChain::Effect index).
    FxComponent(juce::AudioProcessorValueTreeState& apvtsToUse, std::function<float(int)> levelProvider);
    ~FxComponent() override { stopTimer(); }

    void paint(juce::Graphics& g) override;
    void paintOverChildren(juce::Graphics& g) override;
    void resized() override;
    void mouseMove(const juce::MouseEvent& event) override;
    void mouseExit(const juce::MouseEvent& event) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    juce::String getTooltip() override;

    void applyTheme();

private:
    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;
    using Order = std::array<int, FxChain::numSlots>;

    enum class Unit { percent, bipolarPercent, hertz, rate, cutoff, ms, dB, ratio, bits, cents, semitones };
    enum class KnobColourRole { effect, gain, accent };

    struct Knob
    {
        juce::Slider slider;
        juce::Label label;
        std::unique_ptr<SliderAttachment> attachment;
        juce::String shortName;
        Unit unit { Unit::percent };
        int effectType { 0 };
        bool isGain { false };
        bool isAccent { false };
        bool newRow { false };   // starts a new row in the knob grid, so related knobs sit side by side
    };

    // Everything that belongs to one effect type; it is laid out in whichever slot holds that effect
    struct EffectUi
    {
        juce::TextButton enable { "ON" };
        std::unique_ptr<ButtonAttachment> enableAtt;
        StepperComboBox presetBox;                                  // uniform preset selector directly under the display
        std::vector<Knob*> knobs;                                   // layout order, GAIN last
        std::vector<std::vector<juce::Component*>> selectorRows;    // rows between the preset selector and the knobs
        juce::Rectangle<int> vis;
    };

    struct SlotUi
    {
        juce::ComboBox typeBox;                 // the card title: replaces the effect in this slot
        juce::Rectangle<int> bounds;
        juce::Rectangle<int> grip;              // top right corner: drag it to move the card along the chain
    };

    Knob& addKnob(int effect, const juce::String& paramId, const juce::String& title,
                  const juce::String& shortName, Unit unit, KnobColourRole colourRole = KnobColourRole::effect);
    void setupToggle(juce::TextButton& btn, std::unique_ptr<ButtonAttachment>& att,
                     const juce::String& paramId, const juce::String& text, juce::Colour accent);
    void styleToggle(juce::TextButton& btn, juce::Colour accent);
    void styleKnob(Knob& knob);
    void updateReadouts();
    bool hiddenByMode(const juce::Component* component) const;
    void layoutEffect(int effect, juce::Rectangle<int> area, juce::Rectangle<int> enableArea);

    float value(const char* paramId) const;
    bool isOn(int effect) const;
    bool isInRack(int effect) const;

    void paintVisual(juce::Graphics& g, int effect);
    void paintDistVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha);
    void paintChorusVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha);
    void paintDelayVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha);
    void paintReverbVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha);
    void paintPhaserVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha);
    void paintFlangerVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha);
    void paintCompVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha);
    void paintEqVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha);
    void paintCrushVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha);
    void paintTremVisual(juce::Graphics& g, juce::Rectangle<float> inner, float alpha);
    void paintRackFilterVisual(juce::Graphics& g, juce::Rectangle<float> inner, juce::Colour colour, float alpha);
    void paintCreativeFxVisual(juce::Graphics& g, int type, juce::Rectangle<float> inner, juce::Colour colour, float alpha);
    void paintFilterCurve(juce::Graphics& g, juce::Rectangle<float> area, float loCutHz, float hiCutHz,
                          juce::Colour colour, float alpha);
    void paintLevelMeter(juce::Graphics& g, juce::Rectangle<float> area, int effect, juce::Colour colour);

    // Rack order: which effect sits in which of the eight slots
    void timerCallback() override;
    void stepDisplays();
    Order readOrder() const;
    void writeOrder(const Order& newOrder);
    void refreshSlotBoxes();
    void slotChosen(int slot);
    void moveSlot(int from, int to);
    int gripSlotAt(juce::Point<int> position) const;
    int slotAtX(int x) const;
    void setupRateSync(int bank, int index, int effectType, const juce::String& prefix, const juce::String& name,
                       Knob& rateKnob, juce::Colour accent, bool keepSelectorRows);

    juce::AudioProcessorValueTreeState& apvts;
    std::function<float(int)> getLevel;
    std::array<float, FxChain::numRackIds> smoothedLevels {};
    Order order {};
    int dragSlot { -1 }, dragTarget { -1 };   // a card being moved by its grip, and the slot it would land in
    float animTime { 0.0f };
    float drawTime { 0.0f };   // the time the display being painted shows: frozen at zero while its effect is off
    int frameTick { 0 };
    // Raw parameter values looked up once (the pointers stay valid as long as the apvts)
    std::array<std::atomic<float>*, FxChain::numSlots> slotRaw {};
    std::array<std::atomic<float>*, FxChain::numRackIds> enableRaw {};
    void requestRepaint(juce::Rectangle<int> area) { repaint(area); }
    // Live level of the effect whose display is being painted (value() follows the same bank)
    float liveLevel(int type) const noexcept { return smoothedLevels[(size_t) (type + valueBank * FxChain::numEffects)]; }

    std::array<SlotUi, FxChain::numSlots> slots;
    std::array<EffectUi, FxChain::numRackIds> effects;   // indexed by rack id (type + bank * numEffects)
    std::array<juce::Rectangle<int>, FxChain::numRackIds> fixedRowBounds {};   // the MIX / GAIN row of each card
    std::vector<std::unique_ptr<Knob>> knobStore;

    // Controls that belong to one effect type, once per bank (A = FX_ parameters, B = FX2_)
    struct BankUi
    {
        // Distortion
        StepperComboBox distTypeBox;
        std::unique_ptr<ComboAttachment> distTypeAtt;

        // Delay
        juce::TextButton delaySync { "SYNC" };
        juce::TextButton delayPingPong { "P-P" };
        std::unique_ptr<ButtonAttachment> delaySyncAtt, delayPingPongAtt;
        StepperComboBox delayDivisionBox;
        std::unique_ptr<juce::ParameterAttachment> delayDivisionAtt;
        Knob* delayTimeKnob { nullptr };
        juce::TextButton delayLink { "L=R" };
        std::unique_ptr<ButtonAttachment> delayLinkAtt;
        StepperComboBox delayDivisionBoxR;
        std::unique_ptr<juce::ParameterAttachment> delayDivisionAttR;
        Knob* delayTimeKnobR { nullptr };
        StepperComboBox delayModeBox;
        std::unique_ptr<ComboAttachment> delayModeAtt;
        Knob* delayFilterKnob { nullptr };
        Knob* delayResKnob { nullptr };
        Knob* delayLoCutKnob { nullptr };
        Knob* delayHiCutKnob { nullptr };
        juce::Label delayLeftMark, delayRightMark;   // "L" / "R" in front of the two times once L=R is off

        // Tempo sync of the modulated effects: SYNC swaps the RATE knob for a division
        struct RateSync
        {
            juce::TextButton sync { "SYNC" };
            std::unique_ptr<ButtonAttachment> syncAtt;
            StepperComboBox division;
            std::unique_ptr<juce::ParameterAttachment> divisionAtt;
            Knob* rateKnob { nullptr };
        };
        std::array<RateSync, 4> rateSync;   // chorus, phaser, flanger, tremolo

        // Rack filter
        StepperComboBox filterTypeBox, filterSlopeBox;
        std::unique_ptr<ComboAttachment> filterTypeAtt, filterSlopeAtt;

        // Chorus
        StepperComboBox chorusModeBox;
        std::unique_ptr<ComboAttachment> chorusModeAtt;

        // Reverb
        juce::TextButton reverbPingPong { "P-P" };
        juce::TextButton reverbFreeze { "FREEZE" };
        std::unique_ptr<ButtonAttachment> reverbPingPongAtt, reverbFreezeAtt;

        // Mode selectors for the 8 creative effects (Tape, Stutter, Grain, Ring, Resonator, Pitch, Transient, Formant)
        std::array<StepperComboBox, 8> creativeModeBox;
        std::array<std::unique_ptr<ComboAttachment>, 8> creativeModeAtt;
    };
    std::array<BankUi, FxChain::numBanks> banks;
    int valueBank { 0 };   // which bank value() reads; set while one effect's display is painted

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(FxComponent)
};
