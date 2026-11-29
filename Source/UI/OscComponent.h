#pragma once
#include <JuceHeader.h>
#include "../Data/WavetableBank.h"
#include "../Data/SampleBank.h"
#include "../Data/OscData.h"
#include "StepperComboBox.h"

class OscComponent : public juce::Component,
                     public juce::TooltipClient,
                     public juce::FileDragAndDropTarget,
                     private juce::Timer
{
public:
    OscComponent(juce::AudioProcessorValueTreeState& apvts,
                 juce::String oscEnableId,
                 juce::String levelId,
                 juce::String oscTypeId,
                 juce::String waveTypeId,
                 juce::String wtTableId,
                 juce::String wtPosId,
                 juce::String wtWarpModeId,
                 juce::String wtWarpId,
                 juce::String fmFreqId,
                 juce::String fmDepthId,
                 juce::String pwmWidthId,
                 juce::String stereoWidthId,
                 juce::String pitchId,
                 juce::String fineTuneId,
                 juce::String phaseId,
                 juce::String phaseRandomId,
                 juce::String unisonVoicesId,
                 juce::String unisonDetuneId,
                 juce::String syncRatioId,
                 juce::String filter1EnableId,
                 juce::String filter2EnableId,
                 juce::String labelText,
                 int oscIndex);

    ~OscComponent() override;

    // What is being played, so the unison picture drifts at the real beat rate of the sounding note.
    // Without a provider (or with nothing sounding) the copies are shown as a fixed fan.
    struct PlayedNote { int note { -1 }; uint32_t serial { 0 }; bool sounding { false }; };
    std::function<PlayedNote()> playedNote;

    juce::String getTooltip() override;
    void paint(juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;
    void applyTheme();

    // Drag & drop custom audio files (.wav/.aif/.flac/.mp3) onto the oscillator to load into Sample mode
    bool isInterestedInFileDrag(const juce::StringArray& files) override;
    void fileDragEnter(const juce::StringArray& files, int x, int y) override;
    void fileDragExit(const juce::StringArray& files) override;
    void filesDropped(const juce::StringArray& files, int x, int y) override;

private:
    juce::String componentName;

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    juce::AudioProcessorValueTreeState& apvts;

    class PowerButton : public juce::Button
    {
    public:
        PowerButton();
        void setOscillatorIndex(int index) noexcept { oscillatorIndex = index; }
        void paintButton(juce::Graphics&, bool highlighted, bool down) override;

    private:
        int oscillatorIndex { 1 };
    };

    PowerButton enableButton;
    std::unique_ptr<ButtonAttachment> enableAttachment;

    juce::Slider levelSlider;
    juce::Label levelLabel;
    std::unique_ptr<SliderAttachment> levelAttachment;

    juce::TextButton analogButton { "AN" };
    juce::TextButton wtButton     { "WT" };
    juce::TextButton fmButton     { "FM" };
    juce::TextButton noiseButton  { "NO" };
    juce::TextButton subButton    { "SB" };
    juce::TextButton sampleButton { "SM" };

    juce::TextButton filter1Button { "F1" };
    juce::TextButton filter2Button { "F2" };
    std::unique_ptr<ButtonAttachment> filter1Attachment;
    std::unique_ptr<ButtonAttachment> filter2Attachment;

    juce::RangedAudioParameter* oscTypeParam = nullptr;
    std::unique_ptr<juce::ParameterAttachment> oscTypeAttachment;

    StepperComboBox waveSelector;
    std::unique_ptr<ComboAttachment> waveTypeAttachment;

    // Wavetable controls
    StepperComboBox wtTableSelector;
    std::unique_ptr<ComboAttachment> wtTableAttachment;

    StepperComboBox wtWarpModeSelector;
    StepperComboBox fmRatioSelector;   // FM: fixed modulator frequency or a ratio that follows the note
    std::unique_ptr<juce::AudioProcessorValueTreeState::ComboBoxAttachment> fmRatioAttachment;
    std::unique_ptr<ComboAttachment> wtWarpModeAttachment;

    juce::Slider wtPosSlider;
    juce::Label wtPosLabel;
    std::unique_ptr<SliderAttachment> wtPosAttachment;

    juce::Slider wtWarpSlider;
    juce::Label wtWarpLabel;
    std::unique_ptr<SliderAttachment> wtWarpAttachment;

    juce::Slider fmFreqSlider;
    juce::Label  fmFreqLabel;
    std::unique_ptr<SliderAttachment> fmFreqAttachment;

    juce::Slider fmDepthSlider;
    juce::Label  fmDepthLabel;
    std::unique_ptr<SliderAttachment> fmDepthAttachment;

    juce::Slider pwmSlider;
    juce::Label pwmLabel;
    std::unique_ptr<SliderAttachment> pwmAttachment;

    juce::Slider stereoWidthSlider;
    juce::Label stereoWidthLabel;
    std::unique_ptr<SliderAttachment> stereoWidthAttachment;

    juce::Slider pitchSlider;
    juce::Label pitchLabel;
    std::unique_ptr<SliderAttachment> pitchAttachment;

    juce::TextButton octaveDownButton { "-" };
    juce::TextButton octaveUpButton { "+" };
    juce::RangedAudioParameter* pitchParam = nullptr;

    juce::Slider fineTuneSlider;
    juce::Label fineTuneLabel;
    std::unique_ptr<SliderAttachment> fineTuneAttachment;

    juce::Slider phaseSlider;
    juce::Label phaseLabel;
    std::unique_ptr<SliderAttachment> phaseAttachment;

    juce::Slider phaseRandomSlider;
    juce::Label phaseRandomLabel;
    std::unique_ptr<SliderAttachment> phaseRandomAttachment;

    juce::Slider unisonVoicesSlider;
    juce::Label unisonVoicesLabel;
    std::unique_ptr<SliderAttachment> unisonVoicesAttachment;

    juce::Slider unisonDetuneSlider;
    juce::Label unisonDetuneLabel;
    std::unique_ptr<SliderAttachment> unisonDetuneAttachment;

    StepperComboBox syncSelector;
    std::unique_ptr<ComboAttachment> syncAttachment;

    // Multi-Noise, Sub & Sample controls
    StepperComboBox noiseTypeSelector;
    std::unique_ptr<ComboAttachment> noiseTypeAttachment;

    StepperComboBox subShapeSelector;
    std::unique_ptr<ComboAttachment> subShapeAttachment;
    juce::Slider subDriveSlider;
    juce::Label  subDriveLabel;
    std::unique_ptr<SliderAttachment> subDriveAttachment;

    StepperComboBox sampleSelector;
    std::unique_ptr<ComboAttachment> sampleAttachment;
    juce::TextButton sampleLoadButton { "LOAD" };
    juce::TextButton sampleLoopButton { "LP" };
    juce::TextButton sampleRevButton  { "RV" };
    std::unique_ptr<ButtonAttachment> sampleLoopAttachment;
    std::unique_ptr<ButtonAttachment> sampleRevAttachment;
    juce::Slider sampleStartSlider;
    juce::Label  sampleStartLabel;
    std::unique_ptr<SliderAttachment> sampleStartAttachment;
    std::unique_ptr<juce::FileChooser> sampleChooser;
    bool fileDragHighlight { false };
    int oscSlotIndex { 0 };
    // The custom files of the plugin instance this editor belongs to
    SampleBank::CustomSamples& customSamples() const
    {
        if (auto* samples = SampleBank::customSamplesFor(&apvts))
            return *samples;
        static SampleBank::CustomSamples none;   // only if the processor did not register (never in SKIFT)
        return none;
    }

    void paintSampleWaveform(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour accentCol, bool enabled);
    void loadCustomSampleFile(const juce::File& file);

    juce::String oscTypeParamID;
    juce::String waveParamID;
    juce::String pwmWidthParamID;

    juce::Path oscPath;
    std::vector<juce::Path> oscPathChunks;
    float oscPathWidth { 0.0f };
    juce::Rectangle<int> oscGraphArea;
    void strokeOscPath(juce::Graphics& g, const juce::PathStrokeType& stroke,
                       const juce::AffineTransform& transform = {}) const;

    // Unison picture: the waveform's extra voices drift apart with DETUNE, and a small L..R strip
    // under the display shows where each voice is panned (position x SPREAD, as the oscillator does).
    juce::Rectangle<int> oscStripArea;
    std::array<juce::Rectangle<int>, 4> groupAreas;   // soft panels behind the knob groups (tall layout)
    double unisonSeconds { 0.0 };                     // time since the sounding note started
    double unisonNoteStartMs { 0.0 };
    uint32_t unisonNoteSerial { 0 };
    int unisonNote { -1 };                            // -1: nothing sounding, the copies stand as a fixed fan
    int frameTick { 0 };
    void timerCallback() override;
    void updateUnisonView();
    void paintUnisonCopies(juce::Graphics& g, juce::Colour colour, float alpha, int currentType);
    void paintUnisonStrip(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour colour, bool enabled);
    int unisonVoiceCount() const;

    void setupSliderWithLabel(juce::Slider& slider,
                              juce::Label& label,
                              juce::AudioProcessorValueTreeState& apvts,
                              juce::String paramId,
                              std::unique_ptr<SliderAttachment>& attachment,
                              const juce::String& labelString, const char* help);

    void updateControlsVisibility();
    void updateOscGraph();
    void paintWavetable3D(juce::Graphics& g, juce::Rectangle<float> area);
    void updateSliderReadout(juce::Slider& slider, juce::Label& label, const juce::String& labelString);
    void changePitchBySemitones(float semitones);
    static juce::String formatSliderReadout(const juce::String& labelString, double value);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OscComponent)
};
