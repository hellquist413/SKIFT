#include "LfoComponent.h"
#include "UiFrameRate.h"
#include "Theme.h"
#include "../Data/Microtuning.h"
#include "../Data/ArpSeqPresets.h"
#include "../PluginProcessor.h"
#include <cmath>

namespace
{
juce::Colour onTextForTheme(juce::Colour col, float darkBrighter = 0.25f)
{
    return SynthUi::isLightTheme ? col.darker(0.35f) : col.brighter(darkBrighter);
}

void styleToggleButton(juce::TextButton& btn, juce::Colour col, float onAlpha = 0.28f, float darkBrighter = 0.25f)
{
    btn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    btn.setColour(juce::TextButton::buttonOnColourId, col.withAlpha(onAlpha));
    btn.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    btn.setColour(juce::TextButton::textColourOnId, onTextForTheme(col, darkBrighter));
}

void styleRotaryKnob(juce::Slider& s, juce::Label& l, juce::Colour col)
{
    s.setColour(juce::Slider::rotarySliderFillColourId, col);
    l.setColour(juce::Label::textColourId, SynthUi::textMuted);
}

void styleLinearRateBar(juce::Slider& s, juce::Colour col)
{
    s.setColour(juce::Slider::trackColourId, col.withAlpha(0.55f));
    s.setColour(juce::Slider::backgroundColourId, SynthUi::control);
    s.setColour(juce::Slider::textBoxOutlineColourId, SynthUi::edge);
    s.setColour(juce::Slider::textBoxTextColourId, SynthUi::text);
}
}

LfoComponent::LfoComponent(SkiftAudioProcessor& processorToUse,
                           std::function<void(int, bool)> onMapToggled)
    : processor(processorToUse),
      mapCallback(std::move(onMapToggled))
{
    auto setupTab = [this](juce::TextButton& btn, Tab tab)
    {
        btn.setClickingTogglesState(false);
        btn.getProperties().set("mapButton", true);
        SynthUi::markAsTab(btn);
        btn.onClick = [this, tab] { selectTab(tab); };
        addAndMakeVisible(btn);
    };

    // LFO 1, LFO 2 and the step LFO share one page (Tab::lfo1); the other two tab buttons stay unused
    setupTab(tabLfo1,   Tab::lfo1);
    tabLfo1.setButtonText("MOD");
    tabLfo1.setTitle("MOD: LFO 1, LFO 2 and Step LFO modulators");
    tabLfo1.setTooltip("Open LFO 1, LFO 2 and Step LFO waveforms and modulation routing.");
    setupTab(tabGlitch, Tab::glitch);
    tabGlitch.setTitle("FX sequencer");
    tabGlitch.setTooltip("Open the effect lanes and edit the selected effect.");
    // ARP and SEQ are two tabs on one page. A tab only shows its side; each has its own ON.
    setupTab(tabArp,  Tab::arp);
    setupTab(tabStep, Tab::arp);
    tabArp.setButtonText("ARP");
    tabStep.setButtonText("SEQ");
    tabArp.setTitle("Arpeggiator");
    tabArp.setTooltip("Open the arpeggiator controls and live note display.");
    tabStep.setTitle("Pattern sequencer");
    tabStep.setTooltip("Open the note, velocity, accent and slide lanes.");
    tabArp.onClick  = [this] { setSeqView(false); selectTab(Tab::arp); };
    tabStep.onClick = [this] { setSeqView(true);  selectTab(Tab::arp); };

    setupLfoUi(lfo1Ui, "LFO",  "LFO 1", ModulationMatrix::Source::lfo1, SynthUi::accent);
    setupLfoUi(lfo2Ui, "LFO2", "LFO 2", ModulationMatrix::Source::lfo2, SynthUi::amber);
    setupStepUi();
    setupGlitchUi();
    setupArpUi();

    expandBtn.setClickingTogglesState(false);
    expandBtn.setTitle("Expand the sequencer and modulator panel");
    SynthUi::markAsTab(expandBtn);
    expandBtn.setTooltip("Expand this panel across the full lower area for larger displays.");
    expandBtn.getProperties().set("mapButton", true);
    styleToggleButton(expandBtn, SynthUi::accent, 0.26f);
    expandBtn.onClick = [this]
    {
        setExpanded(! expanded);
        if (onExpandChanged)
            onExpandChanged(expanded);
    };
    addAndMakeVisible(expandBtn);

    // Standalone active-tab power & lock buttons sit cleanly beside the tab strip (no crammed icons inside tabs)
    makeTabPower(glitchUi.enableBtn, glitchAccent(SynthUi::coral));
    makeTabPower(arpUi.enableBtn, SynthUi::emerald);
    makeTabPower(arpUi.seqEnableBtn, SynthUi::emerald);
    addAndMakeVisible(glitchUi.lockBtn);
    addAndMakeVisible(arpUi.lockBtn);
    addAndMakeVisible(arpUi.seqLockBtn);
    modLockBtn.setTitle("MOD preset lock");
    modLockBtn.setDescription("Keep LFO 1, LFO 2, Step LFO, Mod Envelopes, Matrix and Macros when loading another preset");
    modLockBtn.setTooltip(modLockBtn.getDescription());
    modLockBtn.onClick = [this]
    {
        processor.getPresetManager().setSectionLocked(PresetManager::LockSection::mod, modLockBtn.getToggleState());
        syncLockState();
        repaint();
    };
    addAndMakeVisible(modLockBtn);
    addChildComponent(modPowerBtn);
    modPowerBtn.setVisible(false);

    selectTab(Tab::glitch); // the FX-Sequencer is the front page of the modulator panel
    syncLockState();
    startTimerHz(30);
}

LfoComponent::~LfoComponent()
{
    stopTimer();
}

void LfoComponent::makeTabPower(juce::TextButton& button, juce::Colour colour)
{
    // A square switch with a power sign (drawn by the editor's look-and-feel), lit in the tab's colour
    button.setButtonText({});
    button.setClickingTogglesState(true);
    button.getProperties().set("powerGlyph", true);
    button.getProperties().set("mapButton", true);
    button.setColour(juce::TextButton::buttonColourId, SynthUi::displayBg);
    button.setColour(juce::TextButton::buttonOnColourId, colour.withAlpha(0.45f));
    button.setColour(juce::TextButton::textColourOffId, SynthUi::textDim);
    button.setColour(juce::TextButton::textColourOnId, onTextForTheme(colour, 0.45f));
    if (button.getTooltip().isEmpty())
        button.setTooltip(button.getTitle());
}

void LfoComponent::updateModPower()
{
    const bool anyOn = lfo1Ui.enableBtn.getToggleState() || lfo2Ui.enableBtn.getToggleState()
                    || stepUi.enableBtn.getToggleState();
    if (modPowerBtn.getToggleState() != anyOn)
        modPowerBtn.setToggleState(anyOn, juce::dontSendNotification);
    applyTabTheme();
}

void LfoComponent::setupLfoUi(LfoUi& ui,
                              const juce::String& prefix,
                              const juce::String& name,
                              ModulationMatrix::Source mapSource,
                              juce::Colour colour)
{
    auto& apvts = processor.apvts;

    auto styleToggle = [colour](juce::TextButton& btn, const juce::String& title, const juce::String& tooltip)
    {
        btn.setClickingTogglesState(true);
        btn.setTitle(title);
        btn.setTooltip(tooltip);
        btn.getProperties().set("mapButton", true);
        styleToggleButton(btn, colour, 0.26f);
    };

    styleToggle(ui.enableBtn, name + " Enable",     "Toggle " + name + " modulation output on or off.");
    styleToggle(ui.syncBtn,   name + " Tempo Sync", "Lock " + name + " rate to host tempo divisions or run freely in Hz.");
    styleToggle(ui.uniBtn,    name + " Unipolar",   "Switch " + name + " between bipolar (-1..+1) and unipolar (0..+1) output.");
    styleToggle(ui.mapBtn,    "Map " + name,        "Enter map mode and drag any knob to modulate it. Right-click to clear.");
    ui.mapBtn.getProperties().set("mapSource", (int) mapSource);   // right-click: remove its mappings

    ui.enableAtt = std::make_unique<ButtonAttachment>(apvts, prefix + "_ENABLE", ui.enableBtn);
    ui.syncAtt   = std::make_unique<ButtonAttachment>(apvts, prefix + "_SYNC", ui.syncBtn);
    ui.uniAtt    = std::make_unique<ButtonAttachment>(apvts, prefix + "_UNIPOLAR", ui.uniBtn);

    ui.syncBtn.onStateChange = [this] { updateVisibility(); resized(); };
    ui.enableBtn.onStateChange = [this] { repaint(); updateModPower(); };
    ui.uniBtn.onStateChange = [this] { repaint(); };
    ui.mapBtn.onClick = [this, &ui, mapSource]
    {
        if (ui.mapBtn.getToggleState() && ! ui.enableBtn.getToggleState())
            ui.enableBtn.setToggleState(true, juce::sendNotificationSync);
        if (mapCallback)
            mapCallback((int) mapSource, ui.mapBtn.getToggleState());
    };

    auto setupCombo = [this](juce::ComboBox& box, const juce::String& title, const juce::String& desc, const juce::String& tooltip)
    {
        box.setTitle(title);
        box.setDescription(desc);
        box.setTooltip(tooltip);
        box.getProperties().set("compactComboFont", true);
        addAndMakeVisible(box);
    };

    const auto shapes = LfoData::getShapeNames();
    for (int i = 0; i < shapes.size(); ++i)
        ui.shapeBox.addItem(shapes[i], i + 1);
    setupCombo(ui.shapeBox, name + " Shape", prefix + "_SHAPE",
               "Select the waveform shape, or Draw to sketch your own curve.");
    ui.shapeAtt = std::make_unique<ComboAttachment>(apvts, prefix + "_SHAPE", ui.shapeBox);
    ui.shapeBox.onChange = [this] { updateVisibility(); resized(); repaint(); };

    const auto modes = LfoData::getTriggerModeNames();
    for (int i = 0; i < modes.size(); ++i)
        ui.modeBox.addItem(modes[i], i + 1);
    setupCombo(ui.modeBox, name + " Trigger Mode", prefix + "_MODE",
               "Choose how " + name + " restarts on new notes: Trig restarts it, Free lets it run, Env plays it once per note.");
    ui.modeAtt = std::make_unique<ComboAttachment>(apvts, prefix + "_MODE", ui.modeBox);

    MusicalTime::populateGroupedComboBox(ui.divisionBox);
    setupCombo(ui.divisionBox, name + " Time Division", prefix + "_DIVISION",
               "Synced musical note division for one " + name + " cycle.");
    ui.divAtt = MusicalTime::attachGroupedComboBox(apvts, prefix + "_DIVISION", ui.divisionBox);

    // No fixed target or depth: an LFO only reaches what it is mapped to with MAP.

    auto setupKnob = [this, colour](juce::Slider& s, juce::Label& l,
                                    const juce::String& id, const juce::String& title,
                                    const juce::String& tooltip)
    {
        s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        s.setTitle(title);
        s.setDescription(id);
        s.setTooltip(tooltip);
        s.setColour(juce::Slider::rotarySliderFillColourId, colour);
        l.setTitle(title);
        l.setTooltip(tooltip);
        l.setJustificationType(juce::Justification::centred);
        l.setFont(juce::FontOptions(14.5f));
        l.setMinimumHorizontalScale(0.55f);
        l.setColour(juce::Label::textColourId, SynthUi::textMuted);
        l.getProperties().set("stackedReadout", true);
        addAndMakeVisible(s);
        addAndMakeVisible(l);
        s.onValueChange = [this] { updateReadouts(); repaint(); };
    };

    setupKnob(ui.rateSlider,  ui.rateLabel,  prefix + "_RATE",       name + " Rate",
              "Free-running frequency of " + name + " in Hz.");
    setupKnob(ui.depthSlider, ui.depthLabel, prefix + "_MOD_DEPTH",  name + " Depth",
              "Master output depth scaling all " + name + " modulation routes (0-100%).");
    setupKnob(ui.phaseSlider, ui.phaseLabel, prefix + "_PHASE",      name + " Phase",
              "Starting phase offset of " + name + " in degrees.");

    setupKnob(ui.curveSlider, ui.curveLabel, prefix + "_DRAW_CURVE", name + " Draw Curve",
              "Bend drawn segments from stepped holds to smooth curves.");
    ui.curveAtt = std::make_unique<SliderAttachment>(apvts, prefix + "_DRAW_CURVE", ui.curveSlider);
    ui.rateAtt  = std::make_unique<SliderAttachment>(apvts, prefix + "_RATE",  ui.rateSlider);
    ui.depthAtt = std::make_unique<SliderAttachment>(apvts, prefix + "_MOD_DEPTH", ui.depthSlider);
    ui.phaseAtt = std::make_unique<SliderAttachment>(apvts, prefix + "_PHASE", ui.phaseSlider);

    addAndMakeVisible(ui.enableBtn);
    addAndMakeVisible(ui.syncBtn);
    addAndMakeVisible(ui.uniBtn);
    addAndMakeVisible(ui.mapBtn);
}

void LfoComponent::setupStepUi()
{
    auto& apvts = processor.apvts;
    const auto colour = SynthUi::emerald;

    auto styleToggle = [colour](juce::TextButton& btn, const juce::String& title, const juce::String& tooltip)
    {
        btn.setClickingTogglesState(true);
        btn.setTitle(title);
        btn.setTooltip(tooltip);
        btn.getProperties().set("mapButton", true);
        styleToggleButton(btn, colour, 0.26f);
    };

    styleToggle(stepUi.enableBtn, "Step LFO Enable",     "Toggle Step LFO modulation output on or off.");
    styleToggle(stepUi.syncBtn,   "Step LFO Tempo Sync", "Lock Step LFO speed to host tempo divisions or run freely in Hz.");
    styleToggle(stepUi.mapBtn,    "Map Step LFO",        "Enter map mode and drag any knob to modulate it. Right-click to clear.");
    stepUi.mapBtn.getProperties().set("mapSource", (int) ModulationMatrix::Source::stepLfo);

    stepUi.enableAtt = std::make_unique<ButtonAttachment>(apvts, "STEP_LFO_ENABLE", stepUi.enableBtn);
    stepUi.syncAtt   = std::make_unique<ButtonAttachment>(apvts, "STEP_LFO_SYNC",   stepUi.syncBtn);
    stepUi.syncBtn.onStateChange = [this] { updateVisibility(); resized(); };
    stepUi.enableBtn.onStateChange = [this] { repaint(); updateModPower(); };
    stepUi.mapBtn.onClick = [this]
    {
        if (stepUi.mapBtn.getToggleState() && ! stepUi.enableBtn.getToggleState())
            stepUi.enableBtn.setToggleState(true, juce::sendNotificationSync);
        if (mapCallback)
            mapCallback((int) ModulationMatrix::Source::stepLfo, stepUi.mapBtn.getToggleState());
    };

    const auto modes = LfoData::getTriggerModeNames();
    for (int i = 0; i < modes.size(); ++i)
        stepUi.modeBox.addItem(modes[i], i + 1);
    stepUi.modeBox.setTitle("Step Trigger Mode");
    stepUi.modeBox.setDescription("STEP_LFO_MODE");
    stepUi.modeBox.setTooltip("Choose how the Step LFO resets on new notes (Free, Key, Sync, One-Shot).");
    stepUi.modeBox.getProperties().set("compactComboFont", true);
    stepUi.modeAtt = std::make_unique<ComboAttachment>(apvts, "STEP_LFO_MODE", stepUi.modeBox);

    MusicalTime::populateGroupedComboBox(stepUi.divisionBox);
    stepUi.divisionBox.setTitle("Step Time Division");
    stepUi.divisionBox.setDescription("STEP_LFO_DIVISION");
    stepUi.divisionBox.setTooltip("Musical note duration of each step when synced to tempo.");
    stepUi.divisionBox.getProperties().set("compactComboFont", true);
    stepUi.divAtt = MusicalTime::attachGroupedComboBox(apvts, "STEP_LFO_DIVISION", stepUi.divisionBox);

    // The step LFO has no fixed target any more: MAP it onto any knob.
    // (STEP_LFO_TARGET / STEP_LFO_DEPTH still work for older patches; the MAP right-click menu removes them.)

    auto setupKnob = [this, colour](juce::Slider& s, juce::Label& l,
                                    const juce::String& id, const juce::String& title,
                                    const juce::String& tooltip)
    {
        s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        s.setTitle(title);
        s.setDescription(id);
        s.setTooltip(tooltip);
        s.setColour(juce::Slider::rotarySliderFillColourId, colour);
        l.setTitle(title);
        l.setTooltip(tooltip);
        l.setJustificationType(juce::Justification::centred);
        l.setFont(juce::FontOptions(14.5f));
        l.setMinimumHorizontalScale(0.55f);
        l.setColour(juce::Label::textColourId, SynthUi::textMuted);
        l.getProperties().set("stackedReadout", true);
        addAndMakeVisible(s);
        addAndMakeVisible(l);
        s.onValueChange = [this] { updateReadouts(); repaint(); };
    };

    setupKnob(stepUi.rateSlider,   stepUi.rateLabel,   "STEP_LFO_RATE",      "Step Rate",
              "Free-running step speed of the Step LFO in Hz.");
    setupKnob(stepUi.depthSlider,  stepUi.depthLabel,  "STEP_LFO_MOD_DEPTH", "Step Depth",
              "Master output depth scaling all Step LFO modulation routes (0-100%).");
    setupKnob(stepUi.smoothSlider, stepUi.smoothLabel, "STEP_LFO_SMOOTH",    "Step Smooth",
              "Glide smoothing between consecutive step levels.");

    setupKnob(stepUi.swingSlider,  stepUi.swingLabel,  "STEP_LFO_SWING",     "Step Swing",
              "Shift even-numbered steps later for a swung feel.");

    stepUi.rateAtt   = std::make_unique<SliderAttachment>(apvts, "STEP_LFO_RATE",      stepUi.rateSlider);
    stepUi.depthAtt  = std::make_unique<SliderAttachment>(apvts, "STEP_LFO_MOD_DEPTH", stepUi.depthSlider);
    stepUi.smoothAtt = std::make_unique<SliderAttachment>(apvts, "STEP_LFO_SMOOTH",    stepUi.smoothSlider);
    stepUi.swingAtt  = std::make_unique<SliderAttachment>(apvts, "STEP_LFO_SWING",     stepUi.swingSlider);

    // Loop length: 1 to 16 steps
    for (int steps = 1; steps <= stepLfoMaxSteps; ++steps)
        stepUi.lengthBox.addItem(juce::String(steps) + (steps == 1 ? " STEP" : " STEPS"), steps);
    stepUi.lengthBox.setTitle("Step Loop Length");
    stepUi.lengthBox.setDescription("STEP_LFO_LENGTH");
    stepUi.lengthBox.setTooltip("Number of steps (1-16) in the repeating Step LFO loop.");
    stepUi.lengthBox.getProperties().set("compactComboFont", true);
    if (auto* lengthParam = apvts.getParameter("STEP_LFO_LENGTH"))
    {
        stepUi.lengthAtt = std::make_unique<juce::ParameterAttachment>(*lengthParam, [this](float value)
        {
            stepUi.lengthBox.setSelectedId(juce::roundToInt(value), juce::dontSendNotification);
            repaint();
        });
        stepUi.lengthAtt->sendInitialUpdate();
        stepUi.lengthBox.onChange = [this]
        {
            if (stepUi.lengthBox.getSelectedId() > 0)
                stepUi.lengthAtt->setValueAsCompleteGesture((float) stepUi.lengthBox.getSelectedId());
        };
    }

    static const juce::StringArray patternNames {
        "Ramp Up", "Ramp Down", "Triangle", "Sine", "Square", "Half & Half", "Stairs",
        "Double Decay", "Downbeats", "Offbeats", "Gallop", "Tresillo", "Octave Jump", "Random", "Flat"
    };
    for (int i = 0; i < patternNames.size(); ++i)
        stepUi.patternBox.addItem(patternNames[i], i + 1);
    stepUi.patternBox.setTextWhenNothingSelected("PATTERN");
    stepUi.patternBox.setTitle("Step Pattern");
    stepUi.patternBox.setTooltip("Fill the current Step LFO loop with the selected shape.");
    stepUi.patternBox.getProperties().set("compactComboFont", true);
    stepUi.patternBox.onChange = [this] { applyStepPattern(stepUi.patternBox.getSelectedId() - 1); };

    addAndMakeVisible(stepUi.lengthBox);
    addAndMakeVisible(stepUi.patternBox);

    addAndMakeVisible(stepUi.enableBtn);
    addAndMakeVisible(stepUi.syncBtn);
    addAndMakeVisible(stepUi.mapBtn);
    addAndMakeVisible(stepUi.modeBox);
    addAndMakeVisible(stepUi.divisionBox);
}

int LfoComponent::stepLoopLength() const
{
    const auto* value = processor.apvts.getRawParameterValue("STEP_LFO_LENGTH");
    return juce::jlimit(1, stepLfoMaxSteps, value != nullptr ? juce::roundToInt(value->load()) : 8);
}

// Fills the looping steps with a shape. The loop length stays as it is, so every pattern fits any length.
void LfoComponent::applyStepPattern(int pattern)
{
    if (pattern < 0)
        return;

    const int length = stepLoopLength();
    juce::Random random;
    for (int step = 0; step < length; ++step)
    {
        const float t = length > 1 ? (float) step / (float) (length - 1) : 0.0f;   // 0..1 across the loop
        const float cycle = (float) step / (float) length;                         // 0..1, never reaching 1
        float value = 0.0f;
        switch (pattern)
        {
            case 0:  value = t * 2.0f - 1.0f; break;                                          // Ramp Up
            case 1:  value = 1.0f - t * 2.0f; break;                                          // Ramp Down
            case 2:  value = 1.0f - std::abs(cycle * 2.0f - 1.0f) * 2.0f; break;              // Triangle
            case 3:  value = std::sin(cycle * juce::MathConstants<float>::twoPi); break;      // Sine
            case 4:  value = step % 2 == 0 ? 1.0f : -1.0f; break;                             // Square
            case 5:  value = step < (length + 1) / 2 ? 1.0f : -1.0f; break;                   // Half & Half
            case 6:  value = (float) juce::jmin(3, (int) (cycle * 4.0f)) / 1.5f - 1.0f; break; // Stairs
            case 7:  value = 1.0f - 2.0f * std::fmod(cycle * 2.0f, 1.0f); break;              // Double Decay
            case 8:  value = step % 4 == 0 ? 1.0f : 0.0f; break;                              // Downbeats
            case 9:  value = step % 4 == 2 ? 1.0f : 0.0f; break;                              // Offbeats
            case 10: value = step % 4 == 0 ? 1.0f : (step % 4 == 1 ? 0.0f : 0.6f); break;     // Gallop
            case 11: value = (step % 8 == 0 || step % 8 == 3 || step % 8 == 6) ? 1.0f : -0.3f; break; // Tresillo
            case 12: value = step % 2 == 0 ? 0.0f : 1.0f; break;                              // Octave Jump
            case 13: value = random.nextFloat() * 2.0f - 1.0f; break;                         // Random
            default: value = 0.0f; break;                                                     // Flat
        }

        if (auto* param = processor.apvts.getParameter("STEP_LFO_STEP_" + juce::String(step)))
            param->setValueNotifyingHost(param->convertTo0to1(juce::jlimit(-1.0f, 1.0f, value)));
    }
    repaint();
}

void LfoComponent::setupGlitchUi()
{
    auto& apvts = processor.apvts;
    const auto coral = SynthUi::coral;

    auto styleToggle = [](juce::TextButton& btn, const juce::String& title, const juce::String& tooltip, juce::Colour col)
    {
        btn.setClickingTogglesState(true);
        btn.setTitle(title);
        btn.setTooltip(tooltip);
        btn.getProperties().set("mapButton", true);
        styleToggleButton(btn, col, 0.28f);
    };

    // Full GlitchFX section preset selector
    const auto glitchPresets = GlitchStepEngine::getPresetNames();
    for (int i = 0; i < glitchPresets.size(); ++i)
        glitchUi.presetBox.addItem(glitchPresets[i], i + 1);
    glitchUi.presetBox.setTitle("FX-Sequencer Preset");
    glitchUi.presetBox.setDescription("Load full GlitchFX preset");
    glitchUi.presetBox.setTooltip("Load a full FX-Sequencer preset (unlocked lanes and knobs update).");
    glitchUi.presetBox.setTextWhenNothingSelected("FX-Seq Preset");
    glitchUi.presetBox.getProperties().set("compactComboFont", true);
    glitchUi.presetBox.setSelectedId(1, juce::dontSendNotification);
    glitchUi.presetBox.onChange = [this]
    {
        const int idx = glitchUi.presetBox.getSelectedId() - 1;
        if (idx >= 0 && idx < GlitchStepEngine::numPresets)
        {
            // Locked rows, tabs and loop length keep their settings; unlocked built-in rows match the preset's active channels
            const auto preset = GlitchStepEngine::getPreset(idx);
            const auto locks = processor.getFxSeqLocks();
            GlitchStepEngine::applyParamsToApvts(processor.apvts, preset, true, locks);
            if (preset.visibleBuiltInMask != 0u)
            {
                for (int l = 0; l < GlitchStepEngine::numLanes; ++l)
                {
                    if (l == accentLane || (locks & GlitchStepEngine::laneLockBit(l)) != 0u)
                        continue;
                    if ((preset.visibleBuiltInMask & (1u << (uint32_t) l)) != 0u)
                        hiddenLanesMask &= ~(1u << (uint32_t) l);
                    else
                        hiddenLanesMask |= (1u << (uint32_t) l);
                }
            }
            for (int l = 0; l < GlitchStepEngine::numLanes; ++l)
                if (l != accentLane && (hiddenLanesMask & (1u << (uint32_t) l)) != 0u
                    && (locks & GlitchStepEngine::laneLockBit(l)) == 0u)
                    if (auto* bp = processor.apvts.getParameter("GLITCH_BYPASS_" + juce::String(l)))
                        bp->setValueNotifyingHost(1.0f);
            computeGlitchLaneRects();
            if ((isUserFxInspectorActive() && userRowType(selectedGlitchLane - GlitchStepEngine::firstUserLane) == 0)
                || (selectedGlitchLane >= 0 && ! GlitchStepEngine::isUserLane(selectedGlitchLane)
                    && (hiddenLanesMask & (1u << (uint32_t) selectedGlitchLane)) != 0u))
            {
                selectGlitchLane(firstVisibleGlitchLane());
            }
            else if (isUserFxInspectorActive())
            {
                rebuildUserFxInspector();
            }
            updateFxRowButton();
            refreshUserFxPageButtons();
            updateVisibility();
            resized();
            updateReadouts();
            repaint();
        }
    };

    // Smart Musical Randomizer button (all params + 16-step lanes)
    glitchUi.rndBtn.setClickingTogglesState(false);
    glitchUi.rndBtn.setTitle("Randomize All GlitchFX");
    glitchUi.rndBtn.setDescription("Generate musical GlitchFX preset, pattern & effects");
    glitchUi.rndBtn.setTooltip("Generate a new musical FX-Sequencer pattern while keeping locked items.");
    glitchUi.rndBtn.getProperties().set("mapButton", true);
    glitchUi.rndBtn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    glitchUi.rndBtn.setColour(juce::TextButton::textColourOffId, onTextForTheme(SynthUi::amber, 0.2f));
    glitchUi.rndBtn.onClick = [this]
    {
        // Randomize active built-in channels and User FX rows (types, FXS presets & steps); keep locked rows
        auto rndParams = GlitchStepEngine::generateMusicalRandom(glitchRng);
        const auto locks = processor.getFxSeqLocks();
        GlitchStepEngine::applyParamsToApvts(processor.apvts, rndParams, true, locks);
        if (rndParams.visibleBuiltInMask != 0u)
        {
            for (int l = 0; l < GlitchStepEngine::numLanes; ++l)
            {
                if (l == accentLane || (locks & GlitchStepEngine::laneLockBit(l)) != 0u)
                    continue;
                if ((rndParams.visibleBuiltInMask & (1u << (uint32_t) l)) != 0u)
                    hiddenLanesMask &= ~(1u << (uint32_t) l);
                else
                    hiddenLanesMask |= (1u << (uint32_t) l);
            }
        }
        for (int l = 0; l < GlitchStepEngine::numLanes; ++l)
            if (l != accentLane && (hiddenLanesMask & (1u << (uint32_t) l)) != 0u
                && (locks & GlitchStepEngine::laneLockBit(l)) == 0u)
                if (auto* bp = processor.apvts.getParameter("GLITCH_BYPASS_" + juce::String(l)))
                    bp->setValueNotifyingHost(1.0f);
        computeGlitchLaneRects();
        if ((isUserFxInspectorActive() && userRowType(selectedGlitchLane - GlitchStepEngine::firstUserLane) == 0)
            || (selectedGlitchLane >= 0 && ! GlitchStepEngine::isUserLane(selectedGlitchLane)
                && (hiddenLanesMask & (1u << (uint32_t) selectedGlitchLane)) != 0u))
        {
            selectGlitchLane(firstVisibleGlitchLane());
        }
        else if (isUserFxInspectorActive())
        {
            rebuildUserFxInspector();
        }
        glitchUi.presetBox.setSelectedId(0, juce::dontSendNotification);
        glitchUi.presetBox.setTextWhenNothingSelected("Random *");
        updateFxRowButton();
        refreshUserFxPageButtons();
        updateVisibility();
        resized();
        updateReadouts();
        repaint();
    };

    // RHYTHM: gate templates, combine operations and rests (each lane has its own random die now)
    glitchUi.rndSeqBtn.setClickingTogglesState(false);
    glitchUi.rndSeqBtn.setTitle("Lane Rhythm");
    glitchUi.rndSeqBtn.setDescription("Set, combine, rotate and thin out the rhythm of any lane");
    glitchUi.rndSeqBtn.setTooltip("Apply Euclidean rhythms, rotations, combinations or rests to a lane.");
    glitchUi.rndSeqBtn.getProperties().set("mapButton", true);
    glitchUi.rndSeqBtn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    glitchUi.rndSeqBtn.setColour(juce::TextButton::textColourOffId, onTextForTheme(SynthUi::emerald, 0.2f));
    glitchUi.rndSeqBtn.onClick = [this] { showRhythmMenu(); };

    styleToggle(glitchUi.enableBtn, "GlitchFX Enable",     "Switch the FX-Sequencer engine on or off.", coral);
    styleToggle(glitchUi.syncBtn,   "GlitchFX Tempo Sync", "Lock step speed to host tempo divisions or run freely in Hz.", SynthUi::accent);

    // The gate's own grid: standard division template with "Seq Grid" (index 0) pinned at top, keeping APVTS indices 0..31
    {
        MusicalTime::populateStandardDivisionBox(glitchUi.gateGridBox, GlitchStepEngine::getGateGridNames(), 0);

        for (int n = 1; n <= GlitchStepEngine::numSteps; ++n)
            glitchUi.gateStepsBox.addItem(juce::String(n) + (n == 1 ? " step" : " steps"), n);
    }
    glitchUi.gateGridBox.setTitle("FX-Sequencer Gate Grid");
    glitchUi.gateGridBox.setTooltip("Step rate for the stereo L/R gate pattern: Seq Grid follows the main sequencer, or pick any division / time signature.");
    glitchUi.gateStepsBox.setTitle("FX-Sequencer Gate Steps");
    glitchUi.gateStepsBox.setTooltip("How many steps the stereo L/R gate pattern has.");
    for (auto* box : { &glitchUi.gateGridBox, &glitchUi.gateStepsBox })
    {
        box->getProperties().set("compactComboFont", true);
        addAndMakeVisible(*box);
    }
    if (auto* param = apvts.getParameter("GLITCH_GATE_GRID"))
    {
        glitchUi.gateGridAtt = std::make_unique<juce::ParameterAttachment>(
            *param,
            [this](float newValue)
            {
                const int choice = juce::jlimit(0, GlitchStepEngine::numGateGrids - 1, juce::roundToInt(newValue));
                glitchUi.gateGridBox.setSelectedId(choice + 1, juce::dontSendNotification);
            });
        glitchUi.gateGridBox.onChange = [this]
        {
            const int id = glitchUi.gateGridBox.getSelectedId();
            if (id >= 1 && glitchUi.gateGridAtt != nullptr)
                glitchUi.gateGridAtt->setValueAsCompleteGesture((float) (id - 1));
            updateVisibility();
            repaint();
        };
        glitchUi.gateGridAtt->sendInitialUpdate();
    }
    glitchUi.gateStepsBox.onChange = [this] { updateVisibility(); repaint(); };
    glitchUi.gateStepsAtt = std::make_unique<ComboAttachment>(apvts, "GLITCH_GATE_STEPS", glitchUi.gateStepsBox);

    // Gate pattern shift (< / >) and invert (INV) controls
    const auto setupGateToolBtn = [this](juce::TextButton& btn, const char* title, const char* tip, std::function<void()> fn)
    {
        btn.setTitle(title);
        btn.setTooltip(tip);
        btn.getProperties().set("mapButton", true);
        btn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        btn.setColour(juce::TextButton::textColourOffId, SynthUi::text);
        btn.onClick = std::move(fn);
        addAndMakeVisible(btn);
    };
    setupGateToolBtn(glitchUi.gateShiftLeftBtn,  "Shift Gate Pattern Left",  "Rotate active stereo L/R gate steps left by one step.",  [this] { shiftGatePattern(-1); });
    setupGateToolBtn(glitchUi.gateShiftRightBtn, "Shift Gate Pattern Right", "Rotate active stereo L/R gate steps right by one step.", [this] { shiftGatePattern(1); });
    setupGateToolBtn(glitchUi.gateInvertBtn,     "Invert Gate Pattern",      "Invert active stereo L/R gate step levels (open <-> closed).", [this] { invertGatePattern(); });

    const auto timeSets = GlitchStepEngine::getTimeSetNames();
    for (int i = 0; i < timeSets.size(); ++i)
        glitchUi.timeSetBox.addItem(timeSets[i], i + 1);
    glitchUi.timeSetBox.setTitle("FX-Sequencer TIME lane repeat counts");
    glitchUi.timeSetBox.setDescription("GLITCH_TIME_SET");
    glitchUi.timeSetBox.setTooltip("Choose which repeat subdivisions the TIME ratchet lane uses.");
    glitchUi.timeSetBox.getProperties().set("compactComboFont", true);
    glitchUi.timeSetAtt = std::make_unique<ComboAttachment>(apvts, "GLITCH_TIME_SET", glitchUi.timeSetBox);
    glitchUi.timeSetBox.onChange = [this] { repaint(graphArea); };
    addAndMakeVisible(glitchUi.timeSetBox);

    // Patterns: only the step lanes and the loop brace, browsable on their own
    glitchUi.patternBox.setTitle("FX-Sequencer Pattern");
    glitchUi.patternBox.setDescription("Load a step pattern without touching the knobs");
    glitchUi.patternBox.setTooltip("Load a saved or factory step-lane pattern without changing knobs.");
    glitchUi.patternBox.setTextWhenNothingSelected("Pattern");
    glitchUi.patternBox.getProperties().set("compactComboFont", true);
    glitchUi.patternBox.onChange = [this] { applyPattern(glitchUi.patternBox.getSelectedItemIndex()); };
    addAndMakeVisible(glitchUi.patternBox);
    refreshPatternList();

    glitchUi.patternSaveBtn.setTitle("Save FX-Sequencer Pattern");
    glitchUi.patternSaveBtn.setTooltip("Save the current step lanes and loop range as a pattern.");
    glitchUi.patternSaveBtn.getProperties().set("mapButton", true);
    glitchUi.patternSaveBtn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    glitchUi.patternSaveBtn.setColour(juce::TextButton::textColourOffId, onTextForTheme(SynthUi::accent, 0.2f));
    glitchUi.patternSaveBtn.onClick = [this] { showSavePatternDialog(); };
    addAndMakeVisible(glitchUi.patternSaveBtn);

    glitchUi.enableAtt = std::make_unique<ButtonAttachment>(apvts, "GLITCH_ENABLE", glitchUi.enableBtn);
    glitchUi.syncAtt   = std::make_unique<ButtonAttachment>(apvts, "GLITCH_SYNC",   glitchUi.syncBtn);
    glitchUi.enableBtn.onStateChange = [this] { applyTabTheme(); repaint(); };
    glitchUi.syncBtn.onStateChange   = [this] { updateVisibility(); resized(); };

    // Lock GlitchFX across preset changes
    glitchUi.lockBtn.setTitle("FX-SEQ preset lock");
    glitchUi.lockBtn.setDescription("Keep FX-SEQ on/off and settings when loading another synth preset");
    glitchUi.lockBtn.setTooltip(glitchUi.lockBtn.getDescription());
    glitchUi.lockBtn.onClick = [this]
    {
        processor.getPresetManager().setSectionLocked(
            PresetManager::LockSection::glitchFx,
            glitchUi.lockBtn.getToggleState());
    };

    MusicalTime::populateGroupedComboBox(glitchUi.divisionBox);
    glitchUi.divisionBox.setTitle("GlitchFX Division");
    glitchUi.divisionBox.setDescription("GLITCH_DIVISION");
    glitchUi.divisionBox.setTooltip("Step duration as a musical note division when tempo sync is active.");
    glitchUi.divisionBox.getProperties().set("compactComboFont", true);
    glitchUi.divAtt = MusicalTime::attachGroupedComboBox(apvts, "GLITCH_DIVISION", glitchUi.divisionBox);

    const auto grooves = GlitchStepEngine::getGrooveNames();
    for (int i = 0; i < grooves.size(); ++i)
        glitchUi.grooveBox.addItem(grooves[i], i + 1);
    glitchUi.grooveBox.setTitle("GlitchFX Rhythm Pattern");
    glitchUi.grooveBox.setDescription("GLITCH_GROOVE");
    glitchUi.grooveBox.setTooltip("Select the groove: the accent pattern behind the MELODY intervals and the CHOP hits.");
    glitchUi.grooveBox.getProperties().set("compactComboFont", true);
    glitchUi.grooveAtt = std::make_unique<ComboAttachment>(apvts, "GLITCH_GROOVE", glitchUi.grooveBox);
    glitchUi.grooveBox.onChange = [this] { repaint(graphArea); };

    const auto intervals = GlitchStepEngine::getIntervalSetNames();
    for (int i = 0; i < intervals.size(); ++i)
        glitchUi.intervalsBox.addItem(intervals[i], i + 1);
    glitchUi.intervalsBox.setTitle("GlitchFX Melody Intervals");
    glitchUi.intervalsBox.setDescription("GLITCH_INTERVALS");
    glitchUi.intervalsBox.setTooltip("Scale or interval pattern applied by the MELODY knob across steps.");
    glitchUi.intervalsBox.getProperties().set("compactComboFont", true);
    glitchUi.intervalsAtt = std::make_unique<ComboAttachment>(apvts, "GLITCH_INTERVALS", glitchUi.intervalsBox);
    glitchUi.intervalsBox.onChange = [this] { repaint(graphArea); };

    const auto revStyles = GlitchStepEngine::getReverbStyleNames();
    for (int i = 0; i < revStyles.size(); ++i)
        glitchUi.revStyleBox.addItem(revStyles[i], i + 1);
    glitchUi.revStyleBox.setTitle("GlitchFX Reverb Style");
    glitchUi.revStyleBox.setDescription("GLITCH_REV_STYLE");
    glitchUi.revStyleBox.setTooltip("Character and space model of the FX-Sequencer reverb stage.");
    glitchUi.revStyleBox.getProperties().set("compactComboFont", true);
    glitchUi.revStyleAtt = std::make_unique<ComboAttachment>(apvts, "GLITCH_REV_STYLE", glitchUi.revStyleBox);

    const auto filtModes = GlitchStepEngine::getFilterModeNames();
    for (int i = 0; i < filtModes.size(); ++i)
        glitchUi.filtModeBox.addItem(filtModes[i], i + 1);
    glitchUi.filtModeBox.setTitle("GlitchFX Filter Mode");
    glitchUi.filtModeBox.setDescription("GLITCH_FILT_MODE");
    glitchUi.filtModeBox.setTooltip("Filter response (LP, BP, HP, Notch) driven by the FILT lane.");
    glitchUi.filtModeBox.getProperties().set("compactComboFont", true);
    glitchUi.filtModeAtt = std::make_unique<ComboAttachment>(apvts, "GLITCH_FILT_MODE", glitchUi.filtModeBox);

    glitchUi.rateBarSlider.setSliderStyle(juce::Slider::LinearBar);
    glitchUi.rateBarSlider.setTextValueSuffix(" Hz");
    glitchUi.rateBarSlider.setTitle("GlitchFX Rate");
    glitchUi.rateBarSlider.setDescription("GLITCH_RATE");
    glitchUi.rateBarSlider.setTooltip("Free-running step rate in Hz when SYNC is off.");
    glitchUi.rateBarSlider.setColour(juce::Slider::trackColourId, coral.withAlpha(0.55f));
    glitchUi.rateBarSlider.setColour(juce::Slider::backgroundColourId, SynthUi::control);
    glitchUi.rateBarSlider.setColour(juce::Slider::textBoxOutlineColourId, SynthUi::edge);
    glitchUi.rateBarSlider.setColour(juce::Slider::textBoxTextColourId, SynthUi::text);
    glitchUi.rateAtt = std::make_unique<SliderAttachment>(apvts, "GLITCH_RATE", glitchUi.rateBarSlider);

    glitchUi.trigModeBox.addItemList(GlitchStepEngine::getTrigModeNames(), 1);
    glitchUi.trigModeBox.setTitle("FX-Sequencer trigger mode");
    glitchUi.trigModeBox.setDescription("GLITCH_TRIG_MODE");
    glitchUi.trigModeBox.setTooltip("RETRIG restarts the sequence when a note starts from silence. "
                                    "FREE keeps running and never restarts on notes. "
                                    "ENV plays the loop once per note, then the effects rest.");
    glitchUi.trigModeBox.getProperties().set("compactComboFont", true);
    glitchUi.trigModeAtt = std::make_unique<ComboAttachment>(apvts, "GLITCH_TRIG_MODE", glitchUi.trigModeBox);

    const auto setupMeterBox = [&apvts](StepperComboBox& box, std::unique_ptr<ComboAttachment>& att, const char* paramId)
    {
        box.addItemList(BarMeter::getNames(), 1);
        box.setTitle("Bar meter");
        box.setDescription(paramId);
        box.setTooltip("METER (with SYNC on): the pattern restarts on every bar line. A shorter bar cuts the pattern, "
                       "a longer one lets it loop on until the next bar. HOST follows the DAW's time signature, OFF runs "
                       "the pattern on its own length.");
        box.getProperties().set("compactComboFont", true);
        att = std::make_unique<ComboAttachment>(apvts, paramId, box);
    };
    setupMeterBox(glitchUi.meterBox, glitchUi.meterAtt, "GLITCH_METER");
    setupMeterBox(arpUi.meterBox, arpUi.meterAtt, "ARP_METER");
    glitchUi.meterBox.onChange = [this] { repaint(graphArea); };
    arpUi.meterBox.onChange = [this] { repaint(); };

    glitchUi.seqDensityBar.setSliderStyle(juce::Slider::LinearBar);
    glitchUi.seqDensityBar.setTitle("FX-Sequencer density");
    glitchUi.seqDensityBar.setDescription("GLITCH_DENSITY");
    glitchUi.seqDensityBar.setTooltip("DENSITY: how many steps play their effects. Below 100% steps are skipped at random "
                                      "on each pass and play dry, so every effect gets sparser.");
    glitchUi.seqDensityAtt = std::make_unique<SliderAttachment>(apvts, "GLITCH_DENSITY", glitchUi.seqDensityBar);
    glitchUi.seqDensityBar.textFromValueFunction = [](double value)
    {
        return "DENS " + juce::String(juce::roundToInt(value * 100.0)) + "%";
    };
    glitchUi.seqDensityBar.valueFromTextFunction = [](const juce::String& text)
    {
        return juce::jlimit(0.0, 1.0, text.retainCharacters("0123456789.").getDoubleValue() / 100.0);
    };
    glitchUi.seqDensityBar.updateText();
    hookDensityEditor();

    auto setupKnob = [this](juce::Slider& s, juce::Label& l,
                            const juce::String& id, const juce::String& title,
                            const juce::String& tooltip,
                            juce::Colour col, std::unique_ptr<SliderAttachment>& att)
    {
        s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        s.setTitle(title);
        s.setDescription(id);
        s.setTooltip(tooltip);
        s.setColour(juce::Slider::rotarySliderFillColourId, col);
        l.setTitle(title);
        l.setTooltip(tooltip);
        l.setJustificationType(juce::Justification::centred);
        l.setFont(juce::FontOptions(13.0f));
        l.setMinimumHorizontalScale(0.55f);
        l.setColour(juce::Label::textColourId, SynthUi::textMuted);
        l.getProperties().set("stackedReadout", true);
        addAndMakeVisible(s);
        addAndMakeVisible(l);
        att = std::make_unique<SliderAttachment>(processor.apvts, id, s);
        s.onValueChange = [this] { updateReadouts(); repaint(graphArea); };
    };

    setupKnob(glitchUi.chopSlider,     glitchUi.chopLabel,     "GLITCH_CHOP",      "GlitchFX Granular Chop",
              "Amount of granular slicing triggered by the CHOP lane.",
              SynthUi::coral,   glitchUi.chopAtt);
    setupKnob(glitchUi.grainSlider,    glitchUi.grainLabel,    "GLITCH_GRAIN_MS",  "GlitchFX Grain Size",
              "Duration of each granular slice in milliseconds.",
              SynthUi::amber,   glitchUi.grainAtt);
    setupKnob(glitchUi.reverseSlider,  glitchUi.reverseLabel,  "GLITCH_REVERSE",   "GlitchFX Reverse Grain",
              "Probability of playing granular slices backwards.",
              SynthUi::coral.interpolatedWith(SynthUi::violet, 0.45f), glitchUi.reverseAtt);
    setupKnob(glitchUi.gateSlider,     glitchUi.gateLabel,     "GLITCH_GATE",      "GlitchFX Rhythmic Gate",
              "Depth of the rhythmic volume gate driven by the GATE lane.",
              SynthUi::emerald, glitchUi.gateAtt);
    setupKnob(glitchUi.swingSlider,    glitchUi.swingLabel,    "GLITCH_SWING",     "GlitchFX Shuffle Swing",
              "Delays every other step for a shuffled groove.",
              SynthUi::emerald.interpolatedWith(SynthUi::amber, 0.40f), glitchUi.swingAtt);
    setupKnob(glitchUi.compSlider,     glitchUi.compLabel,     "GLITCH_COMP",      "GlitchFX Fat Compressor",
              "Output compressor punch and glue across the FX-Seq chain.",
              SynthUi::accent,  glitchUi.compAtt);
    setupKnob(glitchUi.filterSlider,   glitchUi.filterLabel,   "GLITCH_FILTER",    "GlitchFX Filter Depth",
              "How far the FILT lane sweeps the step filter cutoff.",
              SynthUi::amber.brighter(0.12f), glitchUi.filterAtt);
    setupKnob(glitchUi.filtResSlider,  glitchUi.filtResLabel,  "GLITCH_FILT_RES",  "GlitchFX Filter Resonance",
              "Resonance peak of the FX-Sequencer step filter.",
              SynthUi::amber.interpolatedWith(SynthUi::coral, 0.42f), glitchUi.filtResAtt);
    setupKnob(glitchUi.revWetSlider,   glitchUi.revWetLabel,   "GLITCH_REV_WET",   "GlitchFX Reverb Wet",
              "Maximum wet mix sent into the FX-Sequencer reverb.",
              SynthUi::violet,  glitchUi.revWetAtt);
    setupKnob(glitchUi.revDecaySlider, glitchUi.revDecayLabel, "GLITCH_REV_DECAY", "GlitchFX Reverb Decay",
              "Tail length of the FX-Sequencer reverb.",
              SynthUi::violet.interpolatedWith(SynthUi::accent, 0.25f), glitchUi.revDecayAtt);
    setupKnob(glitchUi.revAutoSlider,  glitchUi.revAutoLabel,  "GLITCH_REV_AUTO",  "GlitchFX Auto Motion",
              "Blends reverb send from always open to fully REV-lane driven.",
              SynthUi::violet.interpolatedWith(SynthUi::accent, 0.55f), glitchUi.revAutoAtt);
    setupKnob(glitchUi.melodySlider,   glitchUi.melodyLabel,   "GLITCH_MELODY",    "GlitchFX Melody Shifts",
              "Depth of automatic interval pitch shifts from the groove pattern.",
              SynthUi::coral.interpolatedWith(SynthUi::amber, 0.55f), glitchUi.melodyAtt);

    const auto seqCol = SynthUi::accent;
    setupKnob(glitchUi.mixSlider,        glitchUi.mixLabel,        "GLITCH_MIX",          "GlitchFX Section Mix",
              "Overall wet/dry blend of the entire FX-Sequencer.",
              SynthUi::emerald, glitchUi.mixAtt);
    setupKnob(glitchUi.softSlider,       glitchUi.softLabel,       "GLITCH_SOFT",         "FX-Sequencer Smooth",
              "SMOOTH: takes the hard cuts off the whole FX-Sequencer. 0% is choppy and percussive, higher keeps "
              "the rhythm but lets the sound flow.",
              SynthUi::accent, glitchUi.softAtt);
    setupKnob(glitchUi.timeChanceSlider, glitchUi.timeChanceLabel, "GLITCH_TIME_CHANCE",  "TIME lane: how often a step repeats",
              "Probability that an active TIME step triggers its repeats.",
              seqCol,           glitchUi.timeChanceAtt);
    setupKnob(glitchUi.timeShapeSlider,  glitchUi.timeShapeLabel,  "GLITCH_TIME_SHAPE",   "TIME lane: repeats die away (left) or build up (right)",
              "Volume contour across repeats: fade out left, swell up right.",
              seqCol,           glitchUi.timeShapeAtt);
    setupKnob(glitchUi.bendSlider,       glitchUi.bendLabel,       "GLITCH_BEND",         "GlitchFX Bend Range",
              "Pitch bend depth in semitones applied by the BEND lane.",
              seqCol,           glitchUi.bendAtt);
    setupKnob(glitchUi.preDelaySlider,   glitchUi.preDelayLabel,   "GLITCH_REV_PREDELAY", "GlitchFX Reverb Pre-Delay",
              "Pre-delay before the FX-Sequencer reverb tail begins.",
              SynthUi::violet,  glitchUi.preDelayAtt);
    setupKnob(glitchUi.loCutSlider,      glitchUi.loCutLabel,      "GLITCH_REV_LOCUT",    "GlitchFX Reverb Low Cut",
              "High-pass filter cutting low rumble from the reverb tail.",
              SynthUi::violet,  glitchUi.loCutAtt);
    setupKnob(glitchUi.hiCutSlider,      glitchUi.hiCutLabel,      "GLITCH_REV_HICUT",    "GlitchFX Reverb High Cut",
              "Low-pass filter taming brightness in the reverb tail.",
              SynthUi::violet,  glitchUi.hiCutAtt);
    setupKnob(glitchUi.revWidthSlider,   glitchUi.revWidthLabel,   "GLITCH_REV_WIDTH",    "GlitchFX Reverb Width",
              "Stereo width of the FX-Sequencer reverb.",
              SynthUi::violet,  glitchUi.revWidthAtt);

    setupKnob(glitchUi.grainPitchSlider, glitchUi.grainPitchLabel, "GLITCH_GRAIN_PITCH",   "FX-Seq Grain Pitch",
              "Pitch shift in semitones applied to chopped grains.",
              SynthUi::coral,   glitchUi.grainPitchAtt);
    setupKnob(glitchUi.scatterSlider,    glitchUi.scatterLabel,    "GLITCH_GRAIN_SCATTER", "FX-Seq Grain Scatter",
              "Randomizes grain start timing for looser textures.",
              SynthUi::coral,   glitchUi.scatterAtt);
    setupKnob(glitchUi.densitySlider,    glitchUi.densityLabel,    "GLITCH_GRAIN_DENSITY", "FX-Seq Grain Density",
              "How tightly grains overlap inside the granular cloud.",
              SynthUi::coral,   glitchUi.densityAtt);
    setupKnob(glitchUi.spreadSlider,     glitchUi.spreadLabel,     "GLITCH_GRAIN_SPREAD",  "FX-Seq Grain Stereo Spread",
              "Stereo panning spread across individual granular slices.",
              SynthUi::amber,   glitchUi.spreadAtt);
    setupKnob(glitchUi.gateLenSlider,    glitchUi.gateLenLabel,    "GLITCH_GATE_LEN",      "FX-Seq Gate Length",
              "Proportion of each step that the rhythmic gate stays open.",
              SynthUi::emerald, glitchUi.gateLenAtt);
    setupKnob(glitchUi.gateSmoothSlider, glitchUi.gateSmoothLabel, "GLITCH_GATE_SMOOTH",   "FX-Seq Gate Smoothing",
              "Attack and release smoothing on gate transitions.",
              SynthUi::emerald, glitchUi.gateSmoothAtt);

    addAndMakeVisible(glitchUi.presetBox);
    addAndMakeVisible(glitchUi.rndBtn);
    addAndMakeVisible(glitchUi.rndSeqBtn);
    addAndMakeVisible(glitchUi.enableBtn);
    addAndMakeVisible(glitchUi.syncBtn);
    addAndMakeVisible(glitchUi.divisionBox);
    addAndMakeVisible(glitchUi.grooveBox);
    addAndMakeVisible(glitchUi.intervalsBox);
    addAndMakeVisible(glitchUi.revStyleBox);
    addAndMakeVisible(glitchUi.filtModeBox);
    addAndMakeVisible(glitchUi.rateBarSlider);
    addAndMakeVisible(glitchUi.trigModeBox);
    addAndMakeVisible(glitchUi.seqDensityBar);
    addAndMakeVisible(glitchUi.meterBox);
    addAndMakeVisible(arpUi.meterBox);

    glitchUi.chainLabel.setText("Chain", juce::dontSendNotification);
    glitchUi.chainLabel.setTitle("FX-Seq Signal Chain");
    glitchUi.chainLabel.setTooltip("Order of the six FX-Sequencer stages. Click any stage button to move it earlier or later.");
    glitchUi.chainLabel.setBorderSize({});
    glitchUi.chainLabel.setFont(juce::FontOptions(14.5f));
    addAndMakeVisible(glitchUi.chainLabel);
    for (int position = 0; position < GlitchStepEngine::numStages; ++position)
    {
        auto& button = glitchUi.chainStages[(size_t) position];
        button.getProperties().set("mapButton", true);
        button.onClick = [this, position] { moveGlitchStage(position); };
        addAndMakeVisible(button);
    }
    const auto refreshChain = [this](float) { refreshGlitchChain(); };
    glitchUi.chainAtt = std::make_unique<juce::ParameterAttachment>(*apvts.getParameter("GLITCH_CHAIN"), refreshChain);
    glitchUi.chainOrderAtt = std::make_unique<juce::ParameterAttachment>(*apvts.getParameter("GLITCH_CHAIN_ORDER"), refreshChain);
    refreshGlitchChain();

    // Echo: the ECHO lane picks the steps that get an answer
    const auto echoTimes = GlitchStepEngine::getEchoTimeNames();
    for (int i = 0; i < echoTimes.size(); ++i)
        glitchUi.echoTimeBox.addItem("Answer after " + echoTimes[i], i + 1);
    glitchUi.echoTimeBox.setTitle("FX-Sequencer Echo Time");
    glitchUi.echoTimeBox.setDescription("GLITCH_ECHO_TIME");
    glitchUi.echoTimeBox.setTooltip("Delay time between each ECHO lane call and its step answer.");
    glitchUi.echoTimeBox.getProperties().set("compactComboFont", true);
    glitchUi.echoTimeAtt = std::make_unique<ComboAttachment>(apvts, "GLITCH_ECHO_TIME", glitchUi.echoTimeBox);
    glitchUi.echoTimeBox.onChange = [this] { repaint(graphArea); };
    addAndMakeVisible(glitchUi.echoTimeBox);

    setupKnob(glitchUi.echoSlider,      glitchUi.echoLabel,      "GLITCH_ECHO",       "FX-Seq Echo Level",
              "Send level for steps marked in the ECHO call-and-response lane.",
              SynthUi::azure, glitchUi.echoAtt);
    setupKnob(glitchUi.echoFbSlider,    glitchUi.echoFbLabel,    "GLITCH_ECHO_FB",    "FX-Seq Echo Feedback",
              "Feedback amount controlling how many echo answers repeat.",
              SynthUi::azure, glitchUi.echoFbAtt);
    setupKnob(glitchUi.echoPitchSlider, glitchUi.echoPitchLabel, "GLITCH_ECHO_PITCH", "FX-Seq Echo Pitch per Repeat",
              "Pitch transposition in semitones added to each echo repeat.",
              SynthUi::azure.interpolatedWith(SynthUi::violet, 0.4f), glitchUi.echoPitchAtt);

    // One knob page per effect; each page owns the selectors and knobs of its lane
    const auto knob = [](juce::Slider& slider, juce::Label& label) { return std::pair<juce::Slider*, juce::Label*>(&slider, &label); };
    glitchPages = {
        { "GATE", "GATE lane = dry/wet of the gate effect. Draw stereo L/R gate steps below; HOLD ties steps.",
          SynthUi::emerald, { &glitchUi.gateGridBox, &glitchUi.gateStepsBox },
          { knob(glitchUi.gateSlider, glitchUi.gateLabel), knob(glitchUi.gateLenSlider, glitchUi.gateLenLabel),
            knob(glitchUi.gateSmoothSlider, glitchUi.gateSmoothLabel) } },
        { "GRAIN", "CHOP lane sends steps into the grain cloud: small slices that repeat, reverse, scatter and re-pitch.",
          SynthUi::coral, {},
          { knob(glitchUi.chopSlider, glitchUi.chopLabel), knob(glitchUi.grainSlider, glitchUi.grainLabel),
            knob(glitchUi.reverseSlider, glitchUi.reverseLabel), knob(glitchUi.grainPitchSlider, glitchUi.grainPitchLabel),
            knob(glitchUi.scatterSlider, glitchUi.scatterLabel), knob(glitchUi.densitySlider, glitchUi.densityLabel),
            knob(glitchUi.spreadSlider, glitchUi.spreadLabel) } },
        { "FILT", "FILT lane opens and closes the step filter.",
          SynthUi::amber, { &glitchUi.filtModeBox },
          { knob(glitchUi.filterSlider, glitchUi.filterLabel), knob(glitchUi.filtResSlider, glitchUi.filtResLabel) } },
        { "REV", "REV lane throws single steps into the reverb. AUTO goes from always open to fully lane-driven.",
          SynthUi::violet, { &glitchUi.revStyleBox },
          { knob(glitchUi.revWetSlider, glitchUi.revWetLabel), knob(glitchUi.revDecaySlider, glitchUi.revDecayLabel),
            knob(glitchUi.revAutoSlider, glitchUi.revAutoLabel), knob(glitchUi.preDelaySlider, glitchUi.preDelayLabel),
            knob(glitchUi.loCutSlider, glitchUi.loCutLabel), knob(glitchUi.hiCutSlider, glitchUi.hiCutLabel),
            knob(glitchUi.revWidthSlider, glitchUi.revWidthLabel) } },
        { "ECHO", "Call and response: the ECHO lane marks the calls, the outlined steps show where the answers land. PITCH transposes every repeat.",
          SynthUi::azure, { &glitchUi.echoTimeBox },
          { knob(glitchUi.echoSlider, glitchUi.echoLabel), knob(glitchUi.echoFbSlider, glitchUi.echoFbLabel),
            knob(glitchUi.echoPitchSlider, glitchUi.echoPitchLabel) } },
        { "PITCH", "TUNE row transposes single steps, BEND lane slides into them. MELODY adds the interval pattern on top.",
          SynthUi::accent, { &glitchUi.grooveBox, &glitchUi.intervalsBox },
          { knob(glitchUi.melodySlider, glitchUi.melodyLabel), knob(glitchUi.bendSlider, glitchUi.bendLabel) } },
        { "TIME", "TIME lane repeats a step (ratchet). REPEATS picks the counts, CHANCE how often it happens, SHAPE fades the repeats.",
          laneColour(4), { &glitchUi.timeSetBox },
          { knob(glitchUi.timeChanceSlider, glitchUi.timeChanceLabel), knob(glitchUi.timeShapeSlider, glitchUi.timeShapeLabel) } },
        { "OUT", "SWING shuffles the clock, SMOOTH softens cuts, COMP glues the output, MIX blends wet/dry.",
          SynthUi::text, {},
          { knob(glitchUi.swingSlider, glitchUi.swingLabel), knob(glitchUi.softSlider, glitchUi.softLabel),
            knob(glitchUi.compSlider, glitchUi.compLabel), knob(glitchUi.mixSlider, glitchUi.mixLabel) } }
    };
    jassert((int) glitchPages.size() == numGlitchPages);

    for (int page = 0; page < FxPresets::numFxSeqPresetPages; ++page)
    {
        auto& box = glitchUi.pagePresetBoxes[(size_t) page];
        const auto entries = FxPresets::getFxSeqPagePresetMenuEntries(page);
        int id = 1;
        for (const auto& entry : entries)
        {
            if (entry.startsWithChar('#'))
                box.addSectionHeading(entry.substring(1));
            else
                box.addItem(entry, id++);
        }
        const auto pageName = juce::String(glitchPages[(size_t) page].name);
        box.setTitle("FX-Seq " + pageName + " Preset");
        box.setTooltip(page == 0
            ? "Load a stereo L/R gate pattern (trance gates, stereo ping-pong, pulses and ramps). Only updates the step pattern."
            : "Load a starting preset for the FX-Seq " + pageName + " effect.");
        box.setTextWhenNothingSelected(page == 0 ? "Gate Preset" : "Preset");
        box.getProperties().set("compactComboFont", true);
        box.onChange = [this, page]
        {
            const int idx = glitchUi.pagePresetBoxes[(size_t) page].getSelectedId() - 1;
            if (idx >= 0)
            {
                FxPresets::applyFxSeqPagePreset(processor.apvts, page, idx, processor.getFxSeqLocks());
                updateReadouts();
                updateVisibility();
                resized();
                repaint();
            }
        };
        addAndMakeVisible(box);
    }

    for (int page = 0; page < numGlitchPages; ++page)
    {
        auto& btn = glitchPageBtns[(size_t) page];
        const auto col = glitchPages[(size_t) page].colour;
        const bool isOut = page == numGlitchPages - 1;
        btn.setButtonText(isOut
            ? juce::String(glitchPages[(size_t) page].name)
            : (juce::String(glitchPages[(size_t) page].name) + juce::String::fromUTF8(" \xe2\x96\xbe")));
        btn.setTitle(juce::String("FX-Sequencer ") + glitchPages[(size_t) page].name + " page");
        btn.setTooltip(isOut
            ? juce::String(glitchPages[(size_t) page].hint)
            : (juce::String(glitchPages[(size_t) page].hint) + " Click to switch channel or add an FX row."));
        btn.setClickingTogglesState(false);
        btn.getProperties().set("mapButton", true);
        btn.setColour(juce::TextButton::buttonColourId, SynthUi::panel);
        btn.setColour(juce::TextButton::buttonOnColourId, col.withAlpha(0.26f));
        btn.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        btn.setColour(juce::TextButton::textColourOnId, onTextForTheme(col, 0.25f));
        btn.setToggleState(page == glitchPage, juce::dontSendNotification);
        SynthUi::markAsTab(btn);
        btn.onClick = [this, page]
        {
            if (page < numGlitchPages - 1)
            {
                static constexpr std::array<int, 7> pageToLane { 0, 1, 2, 3, echoLane, tuneLane, 4 };
                const int activeLane = (selectedGlitchLane >= 0 && ! GlitchStepEngine::isUserLane(selectedGlitchLane))
                    ? selectedGlitchLane
                    : pageToLane[(size_t) page];
                showEffectSwitcherMenu(activeLane, &glitchPageBtns[(size_t) page]);
            }
            else
            {
                selectGlitchPage(page);
            }
        };
        addAndMakeVisible(btn);
    }

    for (int row = 0; row < GlitchStepEngine::numUserRows; ++row)
    {
        auto& btn = glitchUserPageBtns[(size_t) row];
        btn.setClickingTogglesState(false);
        btn.getProperties().set("mapButton", true);
        SynthUi::markAsTab(btn);
        btn.onClick = [this, row] { showEffectSwitcherMenu(GlitchStepEngine::firstUserLane + row, &glitchUserPageBtns[(size_t) row]); };
        addChildComponent(btn);
    }

    // Lock of the open tab / selected channel: synced with the row list lock so both stay identical
    tabLockBtn.setDescription("Lock or unlock this channel's settings and step lane across preset changes");
    tabLockBtn.setTooltip(tabLockBtn.getDescription());
    tabLockBtn.onClick = [this] { toggleTabLock(); };
    addAndMakeVisible(tabLockBtn);
    syncTabLockButton();

    // Effect rows: rack effects sequenced per step
    addFxRowBtn.setTitle("Add an FX-Sequencer effect row");
    addFxRowBtn.setTooltip("Choose an effect to add a row. Draw its wet amount per step. Click the top effect tab to switch or remove it.");
    addFxRowBtn.setDescription(addFxRowBtn.getTooltip());
    addFxRowBtn.getProperties().set("mapButton", true);
    addFxRowBtn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    addFxRowBtn.setColour(juce::TextButton::textColourOffId, onTextForTheme(SynthUi::azure, 0.2f));
    addFxRowBtn.onClick = [this] { addUserRow(); };
    addAndMakeVisible(addFxRowBtn);
    updateFxRowButton();

    // User FX Row Inspector (shown on the left when a User FX Row is selected)
    {
        auto& insp = userFxInspector;

        insp.presetBox.setTitle("FX Row Effect Preset");
        insp.presetBox.setTooltip("Load a starting preset for this FX-SEQ effect row (independent from the FX Rack page).");
        insp.presetBox.setTextWhenNothingSelected("Preset");
        insp.presetBox.getProperties().set("compactComboFont", true);
        insp.presetBox.onChange = [this]
        {
            if (! isUserFxInspectorActive())
                return;
            const int idx = userFxInspector.presetBox.getSelectedItemIndex();
            if (idx >= 0 && FxChain::isRealEffect(userFxInspector.boundEffect))
            {
                FxPresets::applyRackEffectPreset(processor.apvts, userFxInspector.boundEffect, 2, idx, false);
                updateUserFxInspectorReadouts();
                repaint();
            }
        };
        addChildComponent(insp.presetBox);

        insp.modeBox.setTitle("Effect Mode");
        insp.modeBox.setTooltip("Select the character or algorithm mode for this rack effect.");
        insp.modeBox.getProperties().set("compactComboFont", true);
        addChildComponent(insp.modeBox);

        auto styleMini = [](juce::TextButton& b, juce::Colour onCol, const juce::String& title, const juce::String& tooltip)
        {
            b.setTitle(title);
            b.setTooltip(tooltip);
            b.setClickingTogglesState(false);
            b.getProperties().set("mapButton", true);
            b.setColour(juce::TextButton::buttonColourId, SynthUi::control);
            b.setColour(juce::TextButton::buttonOnColourId, onCol.withAlpha(0.32f));
            b.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
            b.setColour(juce::TextButton::textColourOnId, onTextForTheme(onCol, 0.3f));
        };
        styleMini(insp.soloBtn,   glitchAccent(SynthUi::amber), "Solo this FX row",
                  "Solo this FX row so only soloed lanes are heard.");
        styleMini(insp.bypassBtn, glitchAccent(SynthUi::coral), "Bypass this FX row",
                  "Bypass this FX row without clearing its steps.");
        SynthUi::markAsTab(insp.soloBtn);
        SynthUi::markAsTab(insp.bypassBtn);
        styleMini(insp.clearBtn,  SynthUi::text,                "Clear all steps in this FX row",
                  "Reset all 16 steps of this FX row to zero.");
        styleMini(insp.rndBtn,    glitchAccent(SynthUi::azure), "Randomize steps in this FX row",
                  "Randomize the 16 step levels of this FX row.");

        insp.soloBtn.onClick = [this]
        {
            if (isUserFxInspectorActive())
            {
                toggleLaneSolo(selectedGlitchLane);
                syncUserFxInspectorButtons();
            }
        };
        insp.bypassBtn.onClick = [this]
        {
            if (isUserFxInspectorActive())
            {
                const auto id = "GLITCH_BYPASS_" + juce::String(selectedGlitchLane);
                if (auto* p = processor.apvts.getParameter(id))
                    p->setValueNotifyingHost(p->getValue() >= 0.5f ? 0.0f : 1.0f);
                syncUserFxInspectorButtons();
                repaint();
            }
        };
        insp.clearBtn.onClick = [this]
        {
            if (isUserFxInspectorActive())
            {
                const juce::String prefix(GlitchStepEngine::getLaneInfo(selectedGlitchLane).paramPrefix);
                for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
                    if (auto* p = processor.apvts.getParameter(prefix + juce::String(step)))
                        p->setValueNotifyingHost(0.0f);
                repaint(graphArea);
            }
        };
        insp.rndBtn.onClick = [this]
        {
            if (isUserFxInspectorActive())
            {
                GlitchStepEngine::randomizeLane(processor.apvts, selectedGlitchLane, glitchRng, processor.getFxSeqLocks());
                repaint(graphArea);
            }
        };
        addChildComponent(insp.soloBtn);
        addChildComponent(insp.bypassBtn);
        addChildComponent(insp.clearBtn);
        addChildComponent(insp.rndBtn);

        for (int i = 0; i < UserFxInspector::maxKnobs; ++i)
        {
            auto& s = insp.sliders[(size_t) i];
            auto& l = insp.labels[(size_t) i];
            s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
            s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
            s.onValueChange = [this] { updateUserFxInspectorReadouts(); };
            l.setJustificationType(juce::Justification::centred);
            l.setFont(juce::FontOptions(13.0f));
            l.setColour(juce::Label::textColourId, SynthUi::textMuted);
            l.setMinimumHorizontalScale(0.55f);
            l.getProperties().set("stackedReadout", true);
            addChildComponent(s);
            addChildComponent(l);
        }
    }
    applyGlitchTheme();
}

namespace
{
constexpr std::array<const char*, GlitchStepEngine::numStages> stageNames { "Chop", "Gate", "Filter", "Comp", "Echo", "Reverb" };
}

void LfoComponent::refreshGlitchChain()
{
    const auto& apvts = processor.apvts;
    const int chain = (int) apvts.getRawParameterValue("GLITCH_CHAIN")->load();
    const int permutation = (int) apvts.getRawParameterValue("GLITCH_CHAIN_ORDER")->load();
    const auto order = GlitchStepEngine::getChainOrder(chain, permutation);
    for (int slot = 0; slot < GlitchStepEngine::numStages; ++slot)
    {
        auto& button = glitchUi.chainStages[(size_t) slot];
        const juce::String name(stageNames[(size_t) order[(size_t) slot]]);
        button.setButtonText(name);
        button.setTitle("FX-Seq Chain " + juce::String(slot + 1) + " - " + name);
        button.setTooltip("Move " + name + " to another position in the FX-Seq signal chain.");
    }
}

void LfoComponent::moveGlitchStage(int position)
{
    const int chain = (int) processor.apvts.getRawParameterValue("GLITCH_CHAIN")->load();
    const int permutation = (int) processor.apvts.getRawParameterValue("GLITCH_CHAIN_ORDER")->load();
    const auto order = GlitchStepEngine::getChainOrder(chain, permutation);
    const juce::String name(stageNames[(size_t) order[(size_t) position]]);
    juce::PopupMenu menu;
    menu.addSectionHeader("Move " + name);
    for (int to = 0; to < GlitchStepEngine::numStages; ++to)
    {
        const juce::String neighbour(stageNames[(size_t) order[(size_t) to]]);
        const auto label = to == position ? name : (to < position ? "Before " : "After ") + neighbour;
        menu.addItem(to + 1, juce::String(to + 1) + "   " + label, to != position, to == position);
    }
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&glitchUi.chainStages[(size_t) position]),
        [safe = juce::Component::SafePointer<LfoComponent>(this), chain, permutation, order, position](int result)
        {
            if (safe == nullptr || ! juce::isPositiveAndBelow(result - 1, GlitchStepEngine::numStages))
                return;
            const auto& apvts = safe->processor.apvts;
            if ((int) apvts.getRawParameterValue("GLITCH_CHAIN")->load() != chain
                || (int) apvts.getRawParameterValue("GLITCH_CHAIN_ORDER")->load() != permutation)
                return;
            auto moved = order;
            auto from = moved.begin() + position;
            auto to = moved.begin() + (result - 1);
            if (from < to)
                std::rotate(from, from + 1, to + 1);
            else
                std::rotate(to, from, from + 1);
            safe->glitchUi.chainOrderAtt->setValueAsCompleteGesture((float) GlitchStepEngine::getChainPermutation(chain, moved));
        });
}

int LfoComponent::pageForLane(int lane) noexcept
{
    switch (lane)
    {
        case 1:        return 1;   // CHOP -> GRAIN
        case 2:        return 2;   // FILT
        case 3:        return 3;   // REV
        case echoLane: return 4;   // ECHO
        case tuneLane:
        case 7:        return 5;   // TUNE, BEND -> PITCH
        case 4:        return 6;   // TIME
        default:       return GlitchStepEngine::isUserLane(lane) ? -1   // effect rows: their sound is on the FX page
                                                                 : 0;   // GATE, ACCENT, HOLD -> GATE
    }
}

void LfoComponent::selectGlitchPage(int page)
{
    if (page < 0)
        return;
    page = juce::jlimit(0, numGlitchPages - 2, page);   // OUT (the last one) is a strip that is always on screen
    // OUT is global. The other inspectors follow the lane selected in the sequencer without reviving hidden lanes.
    static constexpr std::array<int, numGlitchPages> pageToLane { 0, 1, 2, 3, echoLane, tuneLane, 4, -1 };
    if (page == numGlitchPages - 1)
    {
        selectedGlitchLane = -1;
    }
    else if (selectedGlitchLane < 0 || pageForLane(selectedGlitchLane) != page
             || (! GlitchStepEngine::isUserLane(selectedGlitchLane)
                 && (hiddenLanesMask & (1u << (uint32_t) selectedGlitchLane)) != 0u))
    {
        int candidate = pageToLane[(size_t) page];
        if (candidate >= 0 && (hiddenLanesMask & (1u << (uint32_t) candidate)) != 0u)
        {
            candidate = -1;
            for (int r = 0; r < visibleLaneRows; ++r)
                if (pageForLane(rowLanes[(size_t) r]) == page)
                {
                    candidate = rowLanes[(size_t) r];
                    break;
                }
            if (candidate < 0)
                candidate = firstVisibleGlitchLane();
        }
        selectedGlitchLane = candidate;
        if (selectedGlitchLane >= 0 && ! GlitchStepEngine::isUserLane(selectedGlitchLane))
            page = juce::jlimit(0, numGlitchPages - 1, pageForLane(selectedGlitchLane));
    }

    glitchPage = page;
    for (int i = 0; i < numGlitchPages; ++i)
        glitchPageBtns[(size_t) i].setToggleState(! isUserFxInspectorActive() && i == glitchPage, juce::dontSendNotification);
    syncTabLockButton();
    updateVisibility();
    resized();
    repaint();
}

void LfoComponent::setupArpUi()
{
    auto& apvts = processor.apvts;
    const auto emerald = SynthUi::emerald;
    const auto amber   = SynthUi::amber;

    auto styleToggle = [](juce::TextButton& btn, const juce::String& title, const juce::String& tooltip, juce::Colour col)
    {
        btn.setClickingTogglesState(true);
        btn.setTitle(title);
        btn.setTooltip(tooltip);
        btn.getProperties().set("mapButton", true);
        styleToggleButton(btn, col, 0.28f);
    };

    styleToggle(arpUi.enableBtn,  "Arpeggiator Enable",       "Switch the arpeggiator on or off.", emerald);
    styleToggle(arpUi.playBtn,    "Play / Stop ARP or SEQ",   "Start or stop the arpeggiator/sequencer automatically without holding a MIDI key.", emerald);
    arpUi.playBtn.setButtonText("PLAY");
    arpUi.playBtn.onClick = [this]
    {
        const bool wantPlay = arpUi.playBtn.getToggleState();
        arpUi.playBtn.setButtonText(wantPlay ? "STOP" : "PLAY");
        if (wantPlay)
        {
            const char* targetId = seqMode ? "ARPSEQ_ON" : "ARP_ENABLE";   // the other one stays as it is
            if (auto* target = processor.apvts.getParameter(targetId); target != nullptr && target->getValue() < 0.5f)
            {
                target->beginChangeGesture();
                target->setValueNotifyingHost(1.0f);
                target->endChangeGesture();
            }
        }
        processor.setArpSeqAutoPlay(wantPlay);
        repaint();
    };
    addAndMakeVisible(arpUi.playBtn);
    styleToggle(arpUi.latchBtn,   "Arpeggiator Latch",        "Hold played notes after key release until the next chord.", SynthUi::accent);
    styleToggle(arpUi.syncBtn,    "Arpeggiator Sync",         "Lock step timing to host tempo divisions or run freely in Hz.", SynthUi::accent);
    styleToggle(arpUi.retrigBtn,  "Arpeggiator Retrigger",    "Restart the arp or sequence from step 1 on each new note.", emerald);
    styleToggle(arpUi.modeArpBtn, "Arpeggiator mode",         "Show the arpeggiator controls and live note display.", emerald);
    styleToggle(arpUi.modeSeqBtn, "Pattern sequencer mode",   "Show the step note, velocity, accent and slide lanes.", emerald);
    SynthUi::markAsTab(arpUi.modeArpBtn);
    SynthUi::markAsTab(arpUi.modeSeqBtn);
    styleToggle(arpUi.modBtn,     "Map the macros over the notes",
                "Choose a macro in the bar on top, then click on the notes to place its keyframes. They play whenever there are any. "
                "Right-click to remove all macro modulation.",
                SynthUi::violet);
    arpUi.modBtn.setClickingTogglesState(true);
    arpUi.modBtn.onRightClick = [this](const juce::MouseEvent& event) { offerToClearKeyframes(-1, event); };
    for (auto* button : std::initializer_list<juce::TextButton*> { &arpUi.modBtn, &arpUi.modeArpBtn, &arpUi.modeSeqBtn })
    {
        button->onStateChange = [this] { repaint(graphArea); };
        addAndMakeVisible(*button);
    }

    // Mode: ARP or SEQ. Each mode shows only its own controls.
    arpUi.modeArpBtn.setClickingTogglesState(false);
    arpUi.modeSeqBtn.setClickingTogglesState(false);
    // The sequencer's own ON. ARP and SEQ can run together: the arp then plays on top of the pattern.
    styleToggle(arpUi.seqEnableBtn, "Pattern Sequencer Enable", "Switch the pattern sequencer on or off.", emerald);
    arpUi.seqEnableAtt = std::make_unique<ButtonAttachment>(apvts, "ARPSEQ_ON", arpUi.seqEnableBtn);
    arpUi.seqEnableBtn.onStateChange = [this] { applyTabTheme(); repaint(graphArea); };
    addAndMakeVisible(arpUi.seqEnableBtn);

    const auto switchOff = [this] (const char* id)
    {
        if (auto* param = processor.apvts.getParameter(id); param != nullptr && param->getValue() >= 0.5f)
        {
            param->beginChangeGesture();
            param->setValueNotifyingHost(0.0f);
            param->endChangeGesture();
        }
    };
    arpUi.enableBtn.onClick = [this, switchOff]
    {
        if (! arpUi.enableBtn.getToggleState() && ! arpUi.seqEnableBtn.getToggleState())
        {
            processor.setArpSeqAutoPlay(false);
            arpUi.playBtn.setToggleState(false, juce::dontSendNotification);
            arpUi.playBtn.setButtonText("PLAY");
        }
        switchOff("ARPSEQ_ENABLE");   // the old mode flag must not turn this back into a sequencer state
        repaint();
    };
    arpUi.seqEnableBtn.onClick = [this, switchOff]
    {
        if (! arpUi.seqEnableBtn.getToggleState() && ! arpUi.enableBtn.getToggleState())
        {
            processor.setArpSeqAutoPlay(false);
            arpUi.playBtn.setToggleState(false, juce::dontSendNotification);
            arpUi.playBtn.setButtonText("PLAY");
        }
        switchOff("ARPSEQ_ENABLE");
        repaint();
    };
    if (auto* seqOnParam = apvts.getParameter("ARPSEQ_ON"))
        arpUi.modeAtt = std::make_unique<juce::ParameterAttachment>(*seqOnParam, [this](float value)
        {
            if (value >= 0.5f)
                setSeqView(true);   // a preset that runs the sequencer opens on the SEQ tab
        });

    arpUi.presetBox.setTitle("Arp / Sequencer Preset");
    arpUi.presetBox.setDescription("Rhythmic, repetitive and melodic starting points for the current mode");
    arpUi.presetBox.setTooltip("Load a rhythmic or melodic preset for the active mode.");
    arpUi.presetBox.getProperties().set("compactComboFont", true);
    arpUi.presetBox.onChange = [this] { applyArpSeqPreset(arpUi.presetBox.getSelectedItemIndex()); };
    addAndMakeVisible(arpUi.presetBox);

    arpUi.clearBtn.setTitle("Clear Clip");
    arpUi.clearBtn.setDescription("Remove every note from the SEQ clip");
    arpUi.clearBtn.setTooltip("Remove every note from the SEQ clip (its length stays).");
    arpUi.clearBtn.getProperties().set("mapButton", true);
    arpUi.clearBtn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    arpUi.clearBtn.setColour(juce::TextButton::textColourOffId, onTextForTheme(SynthUi::coral, 0.2f));
    arpUi.clearBtn.onClick = [this]
    {
        auto clip = processor.getSeqClip();
        clip.notes.clear();
        processor.editSeqClip(std::move(clip));
        repaint(graphArea);
    };
    addAndMakeVisible(arpUi.clearBtn);

    // The SEQ clip's piano roll lies over the display; with MOD on it shows the whole loop and lets the
    // keyframe editor have the mouse
    pianoRoll = std::make_unique<SeqPianoRoll>(processor);
    addChildComponent(*pianoRoll);
    arpUi.modBtn.onClick = [this]
    {
        if (pianoRoll != nullptr)
            pianoRoll->setKeyframeEditing(arpUi.modBtn.getToggleState());
        repaint(graphArea);
    };

    arpUi.enableAtt = std::make_unique<ButtonAttachment>(apvts, "ARP_ENABLE", arpUi.enableBtn);
    arpUi.latchAtt  = std::make_unique<ButtonAttachment>(apvts, "ARP_LATCH",  arpUi.latchBtn);
    arpUi.syncAtt   = std::make_unique<ButtonAttachment>(apvts, "ARP_SYNC",   arpUi.syncBtn);
    arpUi.retrigAtt = std::make_unique<ButtonAttachment>(apvts, "ARP_RETRIGGER", arpUi.retrigBtn);

    arpUi.syncBtn.onStateChange   = [this] { updateVisibility(); resized(); };
    arpUi.enableBtn.onStateChange = [this] { applyTabTheme(); repaint(graphArea); };

    for (auto* lock : { &arpUi.lockBtn, &arpUi.seqLockBtn })
    {
        lock->setTitle("ARP and SEQ preset lock");
        lock->setDescription("Keep both the arpeggiator and sequencer settings when loading another synth preset");
        lock->setTooltip(lock->getDescription());
        lock->onClick = [this, lock]
        {
            processor.getPresetManager().setSectionLocked(PresetManager::LockSection::arp, lock->getToggleState());
            syncLockState();
        };
    }

    auto setupCombo = [this](juce::ComboBox& box, const juce::String& title, const juce::String& desc, const juce::String& tooltip)
    {
        box.setTitle(title);
        box.setDescription(desc);
        box.setTooltip(tooltip);
        box.getProperties().set("compactComboFont", true);
        addAndMakeVisible(box);
    };

    // ARP and SEQ use the exact same standard division template (with multi-bar support) as the rest of the synth
    if (auto* arpDivision = dynamic_cast<juce::AudioParameterChoice*>(apvts.getParameter("ARP_DIVISION")))
        MusicalTime::populateStandardDivisionBox(arpUi.divisionBox, arpDivision->choices);
    setupCombo(arpUi.divisionBox, "Arp Division", "ARP_DIVISION",
               "Step duration as a musical note division when SYNC is on.");
    arpUi.divAtt = MusicalTime::attachGroupedComboBox(apvts, "ARP_DIVISION", arpUi.divisionBox);

    // The sequencer's own note value: "As ARP" (index 0) pinned at top, then the exact same standard template
    MusicalTime::populateStandardDivisionBox(arpUi.seqDivisionBox, SkiftAudioProcessor::getSeqDivisionNames(), 0);
    setupCombo(arpUi.seqDivisionBox, "Pattern Sequencer Division", "ARPSEQ_DIVISION",
               "The sequencer's own step length when SYNC is on. \"As ARP\" follows the arpeggiator's; pick another to run "
               "the pattern slower or faster than the arp playing on top of it.");
    arpUi.seqDivAtt = MusicalTime::attachGroupedComboBox(apvts, "ARPSEQ_DIVISION", arpUi.seqDivisionBox);

    arpUi.rateBarSlider.setSliderStyle(juce::Slider::LinearBar);
    arpUi.rateBarSlider.setTextValueSuffix(" Hz");
    arpUi.rateBarSlider.setTitle("Arp Rate");
    arpUi.rateBarSlider.setDescription("ARP_RATE");
    arpUi.rateBarSlider.setTooltip("Free-running step speed in Hz when SYNC is off.");
    arpUi.rateBarSlider.setColour(juce::Slider::trackColourId, emerald.withAlpha(0.55f));
    arpUi.rateBarSlider.setColour(juce::Slider::backgroundColourId, SynthUi::control);
    arpUi.rateBarSlider.setColour(juce::Slider::textBoxOutlineColourId, SynthUi::edge);
    arpUi.rateBarSlider.setColour(juce::Slider::textBoxTextColourId, SynthUi::text);
    arpUi.rateAtt = std::make_unique<SliderAttachment>(apvts, "ARP_RATE", arpUi.rateBarSlider);
    addAndMakeVisible(arpUi.rateBarSlider);

    // In the order of the ARP_PATTERN choices: the menu item at index i selects choice i
    const juce::StringArray patterns { "Up", "Down", "Up/Dn", "Down/Up", "Random", "As Played", "Up/Dn 2" };
    for (int i = 0; i < patterns.size(); ++i)
        arpUi.patternBox.addItem(patterns[i], i + 1);
    setupCombo(arpUi.patternBox, "Arp Pattern", "ARP_PATTERN",
               "Order in which held notes are stepped (Up, Down, As Played, etc.).");
    arpUi.patternAtt = std::make_unique<ComboAttachment>(apvts, "ARP_PATTERN", arpUi.patternBox);

    const juce::StringArray progs { "Serial", "Round", "Leap", "Repeat" };
    for (int i = 0; i < progs.size(); ++i)
        arpUi.progressionBox.addItem(progs[i], i + 1);
    setupCombo(arpUi.progressionBox, "Arp Progression", "ARP_PROGRESSION",
               "How octave jumps combine with the note order.");
    arpUi.progressionAtt = std::make_unique<ComboAttachment>(apvts, "ARP_PROGRESSION", arpUi.progressionBox);

    const juce::StringArray restarts { "Off", "3", "4", "5", "6", "7", "8", "10", "12", "16", "24", "32" };
    for (int i = 0; i < restarts.size(); ++i)
        arpUi.restartBox.addItem(restarts[i], i + 1);
    setupCombo(arpUi.restartBox, "Arp Restart", "ARP_RESTART",
               "Reset the arpeggio cycle every N steps, or Off for continuous.");
    arpUi.restartAtt = std::make_unique<ComboAttachment>(apvts, "ARP_RESTART", arpUi.restartBox);

    const auto scales = Microtuning::getScaleNames();
    for (int i = 0; i < scales.size(); ++i)
        arpUi.scaleBox.addItem(scales[i], i + 1);
    setupCombo(arpUi.scaleBox, "Microtuning Scale", "TUNING_SCALE",
               "Select a microtuning scale or Default 12-TET.");
    arpUi.scaleAtt = std::make_unique<ComboAttachment>(apvts, "TUNING_SCALE", arpUi.scaleBox);
    arpUi.scaleBox.onChange = [this]
    {
        // Picking a scale switches microtuning on; "Default Scale" switches it off
        const bool wantMicro = arpUi.scaleBox.getSelectedItemIndex() > 0;
        if (auto* p = processor.apvts.getParameter("TUNING_MICRO_ENABLE"))
            if ((p->getValue() >= 0.5f) != wantMicro)
                p->setValueNotifyingHost(wantMicro ? 1.0f : 0.0f);
        repaint(graphArea);
    };

    arpUi.glideModeBox.addItem("Time", 1);
    arpUi.glideModeBox.addItem("Rate", 2);
    setupCombo(arpUi.glideModeBox, "Glide Mode", "TUNING_GLIDE_MODE",
               "Choose constant-time or constant-rate pitch glide between notes.");
    arpUi.glideModeAtt = std::make_unique<ComboAttachment>(apvts, "TUNING_GLIDE_MODE", arpUi.glideModeBox);

    arpUi.combineBox.addItem("Layer", 1);
    arpUi.combineBox.addItem("Follow SEQ", 2);
    setupCombo(arpUi.combineBox, "ARP + SEQ Mode", "ARPSEQ_COMBINE",
               "With ARP and SEQ both on. Follow SEQ: every SEQ step starts an arpeggio on its note and rests are silent. "
               "Layer: ARP and SEQ play side by side, each on its own clock.");
    arpUi.combineAtt = std::make_unique<ComboAttachment>(apvts, "ARPSEQ_COMBINE", arpUi.combineBox);

    auto setupKnob = [this](juce::Slider& s, juce::Label& l,
                            const juce::String& id, const juce::String& title,
                            const juce::String& tooltip,
                            juce::Colour col, std::unique_ptr<SliderAttachment>& att)
    {
        s.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
        s.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
        s.setTitle(title);
        s.setDescription(id);
        s.setTooltip(tooltip);
        s.setColour(juce::Slider::rotarySliderFillColourId, col);
        l.setTitle(title);
        l.setTooltip(tooltip);
        l.setJustificationType(juce::Justification::centred);
        l.setFont(juce::FontOptions(13.0f));
        l.setMinimumHorizontalScale(0.55f);
        l.setColour(juce::Label::textColourId, SynthUi::textMuted);
        l.getProperties().set("stackedReadout", true);
        addAndMakeVisible(s);
        addAndMakeVisible(l);
        att = std::make_unique<SliderAttachment>(processor.apvts, id, s);
        s.onValueChange = [this] { updateReadouts(); repaint(graphArea); };
    };

    setupKnob(arpUi.octavesSlider,   arpUi.octavesLabel,   "ARP_OCTAVES",      "Arp Octaves",
              "Number of octaves the arpeggiator spans (1 to 4).",
              emerald, arpUi.octavesAtt);
    setupKnob(arpUi.gateSlider,      arpUi.gateLabel,      "ARP_GATE",         "Arp Gate Length",
              "Note gate length as a percentage of each step.",
              emerald.interpolatedWith(SynthUi::accent, 0.35f), arpUi.gateAtt);
    setupKnob(arpUi.swingSlider,     arpUi.swingLabel,     "ARP_SWING",        "Arp Swing",
              "Delays even steps for a swung rhythmic groove.",
              SynthUi::accent, arpUi.swingAtt);
    setupKnob(arpUi.multiplySlider,  arpUi.multiplyLabel,  "ARP_MULTIPLY",     "Arp Clock Multiply",
              "Multiplies or divides the step clock speed.",
              SynthUi::violet, arpUi.multiplyAtt);
    setupKnob(arpUi.transposeSlider, arpUi.transposeLabel, "TUNING_TRANSPOSE", "Master Transpose",
              "Global pitch transposition in semitones.",
              amber, arpUi.transposeAtt);
    setupKnob(arpUi.fineSlider,      arpUi.fineLabel,      "TUNING_FINE",      "Master Fine Tune",
              "Global fine tuning offset in cents.",
              amber.brighter(0.15f), arpUi.fineAtt);
    setupKnob(arpUi.glide2Slider,    arpUi.glide2Label,    "TUNING_GLIDE2",    "Glide 2 Offset",
              "Relative portamento offset for Oscillator 2.",
              SynthUi::coral, arpUi.glide2Att);
    setupKnob(arpUi.glideSlider,     arpUi.glideLabel,     "GLIDE_TIME",       "Glide Time",
              "Portamento glide time between consecutive notes.",
              SynthUi::coral.interpolatedWith(amber, 0.45f), arpUi.glideAtt);
    setupKnob(arpUi.filterVelSlider, arpUi.filterVelLabel, "FILTER_VEL",       "Filter 1 Velocity (step velocity opens the filter)",
              "How strongly sequenced step velocity opens Filter 1 cutoff.",
              amber, arpUi.filterVelAtt);
    setupKnob(arpUi.seqSwingSlider,  arpUi.seqSwingLabel,  "ARPSEQ_SWING",     "Pattern Swing",
              "Delays even steps of the pattern for a swung groove. The ARP has its own swing.",
              SynthUi::accent, arpUi.seqSwingAtt);
    setupKnob(arpUi.seqGateSlider,   arpUi.seqGateLabel,   "ARPSEQ_GATE",      "Pattern Gate Length",
              "Note length as a percentage of each pattern step. The ARP has its own gate.",
              emerald.interpolatedWith(SynthUi::accent, 0.35f), arpUi.seqGateAtt);
    setupKnob(arpUi.accentSlider,    arpUi.accentLabel,    "ARPSEQ_ACCENT",    "Accent amount for steps marked ACC",
              "Extra velocity and filter boost on steps marked ACC.",
              SynthUi::coral, arpUi.accentAtt);

    addAndMakeVisible(arpUi.enableBtn);
    addAndMakeVisible(arpUi.latchBtn);
    addAndMakeVisible(arpUi.syncBtn);
    addAndMakeVisible(arpUi.retrigBtn);

    if (arpUi.modeAtt != nullptr)
        arpUi.modeAtt->sendInitialUpdate();
    else
        refreshArpPresetBox();
}

void LfoComponent::syncLockState()
{
    const bool locked = processor.getPresetManager().isSectionLocked(PresetManager::LockSection::glitchFx);
    glitchUi.lockBtn.setToggleState(locked, juce::dontSendNotification);
    const bool arpLocked = processor.getPresetManager().isSectionLocked(PresetManager::LockSection::arp);
    arpUi.lockBtn.setToggleState(arpLocked, juce::dontSendNotification);
    arpUi.seqLockBtn.setToggleState(arpLocked, juce::dontSendNotification);
    const bool modLocked = processor.getPresetManager().isSectionLocked(PresetManager::LockSection::mod);
    modLockBtn.setToggleState(modLocked, juce::dontSendNotification);
    repaint();
}

void LfoComponent::setActiveMapSource(int modSource)
{
    currentMapSource = modSource;
    lfo1Ui.mapBtn.setToggleState(modSource == (int) ModulationMatrix::Source::lfo1, juce::dontSendNotification);
    lfo2Ui.mapBtn.setToggleState(modSource == (int) ModulationMatrix::Source::lfo2, juce::dontSendNotification);
    stepUi.mapBtn.setToggleState(modSource == (int) ModulationMatrix::Source::stepLfo, juce::dontSendNotification);
}

// SYNC, RETRIG, METER, RATE and MULTIPLY are the ARP's own on the ARP page and the sequencer's own on the SEQ page
void LfoComponent::bindArpSeqClockControls()
{
    auto& apvts = processor.apvts;
    const auto id = [this](const char* arpId, const char* seqId) { return juce::String(seqMode ? seqId : arpId); };
    arpUi.syncAtt.reset();
    arpUi.retrigAtt.reset();
    arpUi.meterAtt.reset();
    arpUi.rateAtt.reset();
    arpUi.multiplyAtt.reset();
    arpUi.syncAtt   = std::make_unique<ButtonAttachment>(apvts, id("ARP_SYNC", "ARPSEQ_SYNC"), arpUi.syncBtn);
    arpUi.retrigAtt = std::make_unique<ButtonAttachment>(apvts, id("ARP_RETRIGGER", "ARPSEQ_RETRIGGER"), arpUi.retrigBtn);
    arpUi.meterAtt  = std::make_unique<ComboAttachment>(apvts, id("ARP_METER", "ARPSEQ_METER"), arpUi.meterBox);
    arpUi.rateAtt   = std::make_unique<SliderAttachment>(apvts, id("ARP_RATE", "ARPSEQ_RATE"), arpUi.rateBarSlider);
    arpUi.multiplyAtt = std::make_unique<SliderAttachment>(apvts, id("ARP_MULTIPLY", "ARPSEQ_MULTIPLY"), arpUi.multiplySlider);
    arpUi.meterBox.setDescription(id("ARP_METER", "ARPSEQ_METER"));
    arpUi.rateBarSlider.setDescription(id("ARP_RATE", "ARPSEQ_RATE"));
    arpUi.multiplySlider.setDescription(id("ARP_MULTIPLY", "ARPSEQ_MULTIPLY"));
    arpUi.rateBarSlider.setTitle(seqMode ? "Pattern Rate" : "Arp Rate");
    arpUi.multiplySlider.setTitle(seqMode ? "Pattern Clock Multiply" : "Arp Clock Multiply");
}

void LfoComponent::setSeqView(bool showSequencer)
{
    if (seqMode == showSequencer)
        return;
    seqMode = showSequencer;
    bindArpSeqClockControls();
    refreshArpPresetBox();
    selectTab(activeTab);   // restyles the ARP / SEQ tabs and lays the page out again
    repaint();
}

void LfoComponent::applyTabTheme()
{
    const bool modOn    = lfo1Ui.enableBtn.getToggleState()
                       || lfo2Ui.enableBtn.getToggleState()
                       || stepUi.enableBtn.getToggleState();
    const bool glitchOn = glitchUi.enableBtn.getToggleState();
    const bool seqOn    = arpUi.seqEnableBtn.getToggleState();
    const bool arpOn    = arpUi.enableBtn.getToggleState();

    auto styleTab = [](juce::TextButton& btn, bool active, bool enabled, juce::Colour col)
    {
        btn.setToggleState(active, juce::dontSendNotification);
        btn.getProperties().set("tabEnabledGlow", enabled);
        btn.setColour(juce::TextButton::buttonColourId, SynthUi::panel);
        btn.setColour(juce::TextButton::buttonOnColourId, col.withAlpha(0.24f));
        btn.setColour(juce::TextButton::textColourOffId, enabled ? col.brighter(0.32f) : SynthUi::textMuted);
        btn.setColour(juce::TextButton::textColourOnId, onTextForTheme(col, 0.25f));
        btn.repaint();
    };

    styleTab(tabLfo1,   activeTab == Tab::lfo1,               modOn,    SynthUi::accent);
    styleTab(tabLfo2,   activeTab == Tab::lfo2,               false,    SynthUi::amber);
    styleTab(tabStep,   activeTab == Tab::arp && seqMode,     seqOn,    SynthUi::emerald);
    styleTab(tabGlitch, activeTab == Tab::glitch,             glitchOn, glitchAccent(SynthUi::coral));
    styleTab(tabArp,    activeTab == Tab::arp && ! seqMode,   arpOn,    SynthUi::emerald);
}

void LfoComponent::applyLfoTheme(LfoUi& ui, juce::Colour colour)
{
    styleToggleButton(ui.enableBtn, colour, 0.26f);
    styleToggleButton(ui.syncBtn,   colour, 0.26f);
    styleToggleButton(ui.uniBtn,    colour, 0.26f);
    styleToggleButton(ui.mapBtn,    colour, 0.26f);
    styleRotaryKnob(ui.rateSlider,  ui.rateLabel,  colour);
    styleRotaryKnob(ui.depthSlider, ui.depthLabel, colour);
    styleRotaryKnob(ui.phaseSlider, ui.phaseLabel, colour);
    styleRotaryKnob(ui.curveSlider, ui.curveLabel, colour);
}

void LfoComponent::applyStepTheme()
{
    const auto colour = SynthUi::emerald;
    styleToggleButton(stepUi.enableBtn, colour, 0.26f);
    styleToggleButton(stepUi.syncBtn,   colour, 0.26f);
    styleToggleButton(stepUi.mapBtn,    colour, 0.26f);
    styleRotaryKnob(stepUi.rateSlider,   stepUi.rateLabel,   colour);
    styleRotaryKnob(stepUi.depthSlider,  stepUi.depthLabel,  colour);
    styleRotaryKnob(stepUi.smoothSlider, stepUi.smoothLabel, colour);
    styleRotaryKnob(stepUi.swingSlider,  stepUi.swingLabel,  colour);
}

void LfoComponent::applyGlitchTheme()
{
    const auto coral  = glitchAccent(SynthUi::coral);


    glitchUi.rndBtn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    glitchUi.rndBtn.setColour(juce::TextButton::textColourOffId, SynthUi::text);
    glitchUi.rndSeqBtn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    glitchUi.rndSeqBtn.setColour(juce::TextButton::textColourOffId, SynthUi::text);
    glitchUi.patternSaveBtn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    glitchUi.patternSaveBtn.setColour(juce::TextButton::textColourOffId, SynthUi::text);
    for (auto* btn : { &glitchUi.gateShiftLeftBtn, &glitchUi.gateShiftRightBtn, &glitchUi.gateInvertBtn })
    {
        btn->setColour(juce::TextButton::buttonColourId, SynthUi::control);
        btn->setColour(juce::TextButton::textColourOffId, SynthUi::text);
    }

    styleToggleButton(glitchUi.syncBtn, glitchAccent(SynthUi::accent), 0.28f);
    makeTabPower(glitchUi.enableBtn, coral);
    glitchUi.lockBtn.setLockedColour(coral);
    styleLinearRateBar(glitchUi.rateBarSlider, coral);
    styleLinearRateBar(glitchUi.seqDensityBar, coral);
    hookDensityEditor();   // the bar's label is rebuilt when it is restyled

    glitchUi.chainLabel.setColour(juce::Label::textColourId, SynthUi::textMuted);
    for (auto& button : glitchUi.chainStages)
    {
        button.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        button.setColour(juce::TextButton::textColourOffId, SynthUi::text);
    }

    const std::array<juce::Colour, numGlitchPages> pageColours {
        SynthUi::emerald, SynthUi::coral, SynthUi::amber, SynthUi::violet,
        SynthUi::azure, SynthUi::accent, laneColour(4), SynthUi::text
    };
    for (int page = 0; page < numGlitchPages; ++page)
    {
        const auto col = glitchAccent(pageColours[(size_t) page]);
        auto& inspector = glitchPages[(size_t) page];
        inspector.colour = col;
        for (const auto& [slider, label] : inspector.knobs)
            styleRotaryKnob(*slider, *label, col);
        auto& btn = glitchPageBtns[(size_t) page];
        btn.setColour(juce::TextButton::buttonColourId, SynthUi::panel);
        btn.setColour(juce::TextButton::buttonOnColourId, col.withAlpha(0.26f));
        btn.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        btn.setColour(juce::TextButton::textColourOnId, onTextForTheme(col, 0.25f));
    }

    tabLockBtn.setLockedColour(glitchAccent(SynthUi::amber));
    addFxRowBtn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    addFxRowBtn.setColour(juce::TextButton::textColourOffId, SynthUi::text);
}

void LfoComponent::applyUserFxInspectorTheme()
{
    auto& insp = userFxInspector;
    auto styleMini = [](juce::TextButton& b, juce::Colour onCol)
    {
        b.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        b.setColour(juce::TextButton::buttonOnColourId, onCol.withAlpha(0.32f));
        b.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        b.setColour(juce::TextButton::textColourOnId, onTextForTheme(onCol, 0.3f));
    };
    styleMini(insp.soloBtn, glitchAccent(SynthUi::amber));
    styleMini(insp.bypassBtn, glitchAccent(SynthUi::coral));
    styleMini(insp.clearBtn, SynthUi::text);
    styleMini(insp.rndBtn, glitchAccent(SynthUi::azure));

    for (int i = 0; i < UserFxInspector::maxKnobs; ++i)
        insp.labels[(size_t) i].setColour(juce::Label::textColourId, SynthUi::textMuted);

    if (isUserFxInspectorActive())
        rebuildUserFxInspector();
    else
        insp.colour = glitchAccent(SynthUi::azure);
}

void LfoComponent::applyArpTheme()
{
    const auto emerald = SynthUi::emerald;
    const auto amber   = SynthUi::amber;

    styleToggleButton(arpUi.playBtn,    emerald,         0.32f);
    styleToggleButton(arpUi.latchBtn,   SynthUi::accent, 0.28f);
    styleToggleButton(arpUi.syncBtn,    SynthUi::accent, 0.28f);
    styleToggleButton(arpUi.retrigBtn,  emerald,         0.28f);
    styleToggleButton(arpUi.modeArpBtn, emerald,         0.28f);
    styleToggleButton(arpUi.modeSeqBtn, emerald,         0.28f);
    styleToggleButton(arpUi.modBtn,    SynthUi::violet, 0.28f);

    makeTabPower(arpUi.enableBtn, emerald);
    makeTabPower(arpUi.seqEnableBtn, emerald);

    arpUi.clearBtn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    arpUi.clearBtn.setColour(juce::TextButton::textColourOffId, onTextForTheme(SynthUi::coral, 0.2f));
    arpUi.lockBtn.setLockedColour(emerald);
    arpUi.seqLockBtn.setLockedColour(emerald);
    styleLinearRateBar(arpUi.rateBarSlider, emerald);

    styleRotaryKnob(arpUi.octavesSlider,   arpUi.octavesLabel,   emerald);
    styleRotaryKnob(arpUi.gateSlider,      arpUi.gateLabel,      emerald.interpolatedWith(SynthUi::accent, 0.35f));
    styleRotaryKnob(arpUi.swingSlider,     arpUi.swingLabel,     SynthUi::accent);
    styleRotaryKnob(arpUi.seqSwingSlider,  arpUi.seqSwingLabel,  SynthUi::accent);
    styleRotaryKnob(arpUi.seqGateSlider,   arpUi.seqGateLabel,   emerald.interpolatedWith(SynthUi::accent, 0.35f));
    styleRotaryKnob(arpUi.multiplySlider,  arpUi.multiplyLabel,  SynthUi::violet);
    styleRotaryKnob(arpUi.transposeSlider, arpUi.transposeLabel, amber);
    styleRotaryKnob(arpUi.fineSlider,      arpUi.fineLabel,      amber.brighter(0.15f));
    styleRotaryKnob(arpUi.glide2Slider,    arpUi.glide2Label,    SynthUi::coral);
    styleRotaryKnob(arpUi.glideSlider,     arpUi.glideLabel,     SynthUi::coral.interpolatedWith(amber, 0.45f));
    styleRotaryKnob(arpUi.filterVelSlider, arpUi.filterVelLabel, amber);
    styleRotaryKnob(arpUi.accentSlider,    arpUi.accentLabel,    SynthUi::coral);
}

void LfoComponent::applyTheme()
{
    applyTabTheme();
    styleToggleButton(expandBtn, SynthUi::accent, 0.26f);
    modLockBtn.setLockedColour(SynthUi::violet);
    makeTabPower(modPowerBtn, SynthUi::accent);

    applyLfoTheme(lfo1Ui, SynthUi::accent);
    applyLfoTheme(lfo2Ui, SynthUi::amber);
    applyStepTheme();
    applyGlitchTheme();
    applyUserFxInspectorTheme();
    applyArpTheme();

    updateVisibility();
    repaint();
}

void LfoComponent::selectTabForSnapshot(int tabIndex, bool seq, int glitchPageIdx, int userRowIdx)
{
    if (tabIndex == 1)
    {
        selectTab(Tab::lfo1);
    }
    else if (tabIndex == 2)
    {
        setSeqView(seq);
        selectTab(Tab::arp);
    }
    else
    {
        selectTab(Tab::glitch);
        if (userRowIdx >= 0)
            selectGlitchLane(GlitchStepEngine::firstUserLane + userRowIdx);
        else if (glitchPageIdx >= 0)
            selectGlitchPage(glitchPageIdx);
    }
}

void LfoComponent::selectTab(Tab newTab)
{
    activeTab = newTab;
    applyTabTheme();

    updateVisibility();
    updateReadouts();
    resized();
    repaint();
}

void LfoComponent::updateVisibility()
{
    auto setLfoVis = [](LfoUi& ui, bool vis)
    {
        const bool synced = ui.syncBtn.getToggleState();
        ui.enableBtn.setVisible(vis);
        ui.syncBtn.setVisible(vis);
        ui.uniBtn.setVisible(vis);
        ui.mapBtn.setVisible(vis);
        ui.shapeBox.setVisible(vis);
        ui.modeBox.setVisible(vis);
        ui.divisionBox.setVisible(vis && synced);
        ui.rateSlider.setVisible(vis && ! synced);
        ui.rateLabel.setVisible(vis && ! synced);
        ui.depthSlider.setVisible(vis);
        ui.depthLabel.setVisible(vis);
        ui.phaseSlider.setVisible(vis);
        ui.phaseLabel.setVisible(vis);
        const bool drawn = ui.shapeBox.getSelectedItemIndex() == (int) LfoData::Shape::drawn;
        ui.curveSlider.setVisible(vis && drawn);
        ui.curveLabel.setVisible(vis && drawn);
    };

    setLfoVis(lfo1Ui, activeTab == Tab::lfo1);
    setLfoVis(lfo2Ui, activeTab == Tab::lfo1);

    const bool stepVis = activeTab == Tab::lfo1;
    const bool stepSynced = stepUi.syncBtn.getToggleState();
    stepUi.enableBtn.setVisible(stepVis);
    stepUi.syncBtn.setVisible(stepVis);
    stepUi.mapBtn.setVisible(stepVis);
    stepUi.modeBox.setVisible(stepVis);
    stepUi.divisionBox.setVisible(stepVis && stepSynced);
    stepUi.rateSlider.setVisible(stepVis && ! stepSynced);
    stepUi.rateLabel.setVisible(stepVis && ! stepSynced);
    stepUi.depthSlider.setVisible(stepVis);
    stepUi.depthLabel.setVisible(stepVis);
    stepUi.smoothSlider.setVisible(stepVis);
    stepUi.smoothLabel.setVisible(stepVis);
    stepUi.swingSlider.setVisible(stepVis);
    stepUi.swingLabel.setVisible(stepVis);
    stepUi.lengthBox.setVisible(stepVis);
    stepUi.patternBox.setVisible(stepVis);

    const bool glitchVis = activeTab == Tab::glitch;
    const bool glitchSynced = glitchUi.syncBtn.getToggleState();
    glitchUi.presetBox.setVisible(glitchVis);
    glitchUi.rndBtn.setVisible(glitchVis);
    glitchUi.rndSeqBtn.setVisible(glitchVis);
    glitchUi.enableBtn.setVisible(true);
    glitchUi.lockBtn.setVisible(true);
    glitchUi.syncBtn.setVisible(glitchVis);
    glitchUi.divisionBox.setVisible(glitchVis && glitchSynced);
    glitchUi.rateBarSlider.setVisible(glitchVis && ! glitchSynced);
    glitchUi.trigModeBox.setVisible(glitchVis);
    glitchUi.seqDensityBar.setVisible(glitchVis);
    glitchUi.meterBox.setVisible(glitchVis);
    glitchUi.meterBox.setEnabled(glitchSynced);
    glitchUi.patternBox.setVisible(glitchVis);
    glitchUi.patternSaveBtn.setVisible(glitchVis);
    glitchUi.chainLabel.setVisible(false);
    for (auto& button : glitchUi.chainStages)
        button.setVisible(false);
    addFxRowBtn.setVisible(glitchVis);
    tabLockBtn.setVisible(glitchVis);

    // Knob pages: only the selectors and knobs of the open page are on screen (hidden when a User FX Row is selected)
    const bool userInspVis = glitchVis && isUserFxInspectorActive();
    const bool gateToolsVis = glitchVis && ! userInspVis && glitchPage == 0;
    glitchUi.gateStepsBox.setEnabled(true);
    glitchUi.gateShiftLeftBtn.setVisible(gateToolsVis);
    glitchUi.gateShiftRightBtn.setVisible(gateToolsVis);
    glitchUi.gateInvertBtn.setVisible(gateToolsVis);
    for (int page = 0; page < (int) glitchPages.size(); ++page)
    {
        const bool isOut = page == numGlitchPages - 1;   // the OUT strip: always there with the FX-Sequencer
        const bool pageVis = isOut ? glitchVis : (glitchVis && ! userInspVis && page == glitchPage);
        glitchPageBtns[(size_t) page].setVisible(pageVis && ! isOut);
        glitchPageBtns[(size_t) page].setToggleState(! userInspVis && page == glitchPage, juce::dontSendNotification);
        if (page < FxPresets::numFxSeqPresetPages)
            glitchUi.pagePresetBoxes[(size_t) page].setVisible(pageVis);
        for (auto* box : glitchPages[(size_t) page].selectors)
            box->setVisible(pageVis);
        for (const auto& [slider, label] : glitchPages[(size_t) page].knobs)
        {
            slider->setVisible(pageVis);
            label->setVisible(pageVis);
        }
    }

    {
        auto& insp = userFxInspector;
        insp.presetBox.setVisible(userInspVis && FxChain::isRealEffect(insp.boundEffect));
        insp.soloBtn.setVisible(userInspVis);
        insp.bypassBtn.setVisible(userInspVis);
        insp.clearBtn.setVisible(userInspVis);
        insp.rndBtn.setVisible(userInspVis);
        insp.modeBox.setVisible(userInspVis && insp.hasMode);
        for (int i = 0; i < UserFxInspector::maxKnobs; ++i)
        {
            const bool kVis = userInspVis && i < insp.activeKnobs;
            insp.sliders[(size_t) i].setVisible(kVis);
            insp.labels[(size_t) i].setVisible(kVis);
        }
    }
    refreshUserFxPageButtons();

    const bool arpVis = activeTab == Tab::arp;
    const bool arpSynced = arpUi.syncBtn.getToggleState();
    arpUi.enableBtn.setVisible(true);
    arpUi.lockBtn.setVisible(true);
    arpUi.seqEnableBtn.setVisible(true);
    arpUi.seqLockBtn.setVisible(true);
    arpUi.playBtn.setVisible(arpVis);
    modLockBtn.setVisible(true);
    modPowerBtn.setVisible(false);
    arpUi.latchBtn.setVisible(arpVis);
    arpUi.syncBtn.setVisible(arpVis);
    arpUi.retrigBtn.setVisible(arpVis);
    arpUi.modeArpBtn.setVisible(false);   // the ARP and SEQ tabs choose the mode now
    arpUi.modeSeqBtn.setVisible(false);
    arpUi.modBtn.setVisible(arpVis);
    arpUi.presetBox.setVisible(arpVis);
    arpUi.divisionBox.setVisible(arpVis && arpSynced && ! seqMode);
    arpUi.seqDivisionBox.setVisible(arpVis && arpSynced && seqMode);
    arpUi.meterBox.setVisible(arpVis && ! seqMode);   // SEQ loops its clip: the loop sets its length, no bar meter
    arpUi.meterBox.setEnabled(arpSynced);
    arpUi.rateBarSlider.setVisible(arpVis && ! arpSynced);
    arpUi.scaleBox.setVisible(false);     // MICROSCALE, TRANS, FINE and the glides live in VOICE & TUNING only
    arpUi.glideModeBox.setVisible(arpVis);
    arpUi.combineBox.setVisible(arpVis);

    // Controls that belong to one mode only
    const bool arpOnly = arpVis && ! seqMode;
    const bool seqOnly = arpVis && seqMode;
    arpUi.patternBox.setVisible(arpOnly);
    arpUi.progressionBox.setVisible(arpOnly);
    arpUi.restartBox.setVisible(arpOnly);
    arpUi.clearBtn.setVisible(seqOnly);
    if (pianoRoll != nullptr)
        pianoRoll->setVisible(seqOnly);

    auto setArpKnobVis = [arpVis](juce::Slider& s, juce::Label& l)
    {
        s.setVisible(arpVis);
        l.setVisible(arpVis);
    };
    arpUi.octavesSlider.setVisible(arpOnly);
    arpUi.octavesLabel.setVisible(arpOnly);
    arpUi.gateSlider.setVisible(arpOnly);
    arpUi.gateLabel.setVisible(arpOnly);
    arpUi.seqGateSlider.setVisible(seqOnly);
    arpUi.seqGateLabel.setVisible(seqOnly);
    arpUi.swingSlider.setVisible(arpOnly);
    arpUi.swingLabel.setVisible(arpOnly);
    arpUi.seqSwingSlider.setVisible(seqOnly);
    arpUi.seqSwingLabel.setVisible(seqOnly);
    setArpKnobVis(arpUi.multiplySlider,  arpUi.multiplyLabel);
    for (auto* c : std::initializer_list<juce::Component*> {
             &arpUi.transposeSlider, &arpUi.transposeLabel, &arpUi.fineSlider, &arpUi.fineLabel,
             &arpUi.glide2Slider, &arpUi.glide2Label, &arpUi.glideSlider, &arpUi.glideLabel })
        c->setVisible(false);
    arpUi.filterVelSlider.setVisible(seqOnly);
    arpUi.accentSlider.setVisible(seqOnly);
    arpUi.accentLabel.setVisible(seqOnly);
    arpUi.filterVelLabel.setVisible(seqOnly);
}

void LfoComponent::updateReadouts()
{
    auto fmtHz = [](double v) { return juce::String(v, v >= 10.0 ? 1 : 2) + "Hz"; };
    auto fmtPct = [](double v) { return juce::String(juce::roundToInt(v * 100.0)) + "%"; };

    lfo1Ui.rateLabel.setText(fmtHz(lfo1Ui.rateSlider.getValue()) + "\nRATE", juce::dontSendNotification);
    lfo1Ui.depthLabel.setText(fmtPct(lfo1Ui.depthSlider.getValue()) + "\nDEPTH", juce::dontSendNotification);
    for (auto* ui : { &lfo1Ui, &lfo2Ui })
    {
        const double curve = ui->curveSlider.getValue();
        ui->curveLabel.setText(juce::String(curve < 0.02 ? "Steps" : curve < 0.48 ? "Hold" : curve < 0.52 ? "Lines" : "Round") + "\nCURVE",
                               juce::dontSendNotification);
    }
    lfo1Ui.phaseLabel.setText(juce::String(juce::roundToInt(lfo1Ui.phaseSlider.getValue())) + juce::String::fromUTF8("°\nPHASE"), juce::dontSendNotification);

    lfo2Ui.rateLabel.setText(fmtHz(lfo2Ui.rateSlider.getValue()) + "\nRATE", juce::dontSendNotification);
    lfo2Ui.depthLabel.setText(fmtPct(lfo2Ui.depthSlider.getValue()) + "\nDEPTH", juce::dontSendNotification);
    lfo2Ui.phaseLabel.setText(juce::String(juce::roundToInt(lfo2Ui.phaseSlider.getValue())) + juce::String::fromUTF8("°\nPHASE"), juce::dontSendNotification);

    stepUi.rateLabel.setText(fmtHz(stepUi.rateSlider.getValue()) + "\nRATE", juce::dontSendNotification);
    stepUi.depthLabel.setText(fmtPct(stepUi.depthSlider.getValue()) + "\nDEPTH", juce::dontSendNotification);
    stepUi.smoothLabel.setText(fmtPct(stepUi.smoothSlider.getValue()) + "\nSMOOTH", juce::dontSendNotification);
    stepUi.swingLabel.setText(fmtPct(stepUi.swingSlider.getValue()) + "\nSWING", juce::dontSendNotification);

    glitchUi.chopLabel.setText(fmtPct(glitchUi.chopSlider.getValue()) + "\nCHOP", juce::dontSendNotification);
    glitchUi.grainLabel.setText(juce::String(juce::roundToInt(glitchUi.grainSlider.getValue())) + "ms\nGRAIN", juce::dontSendNotification);
    glitchUi.reverseLabel.setText(fmtPct(glitchUi.reverseSlider.getValue()) + "\nREVRS", juce::dontSendNotification);
    glitchUi.gateLabel.setText(fmtPct(glitchUi.gateSlider.getValue()) + "\nGATE", juce::dontSendNotification);
    glitchUi.swingLabel.setText(fmtPct(glitchUi.swingSlider.getValue()) + "\nSWING", juce::dontSendNotification);
    glitchUi.compLabel.setText(fmtPct(glitchUi.compSlider.getValue()) + "\nCOMP", juce::dontSendNotification);
    glitchUi.filterLabel.setText(fmtPct(glitchUi.filterSlider.getValue()) + "\nFILT", juce::dontSendNotification);
    glitchUi.filtResLabel.setText(fmtPct(glitchUi.filtResSlider.getValue()) + "\nRES", juce::dontSendNotification);
    glitchUi.revWetLabel.setText(fmtPct(glitchUi.revWetSlider.getValue()) + "\nREVERB", juce::dontSendNotification);
    glitchUi.revDecayLabel.setText(fmtPct(glitchUi.revDecaySlider.getValue()) + "\nDECAY", juce::dontSendNotification);
    glitchUi.revAutoLabel.setText(fmtPct(glitchUi.revAutoSlider.getValue()) + "\nAUTO", juce::dontSendNotification);
    glitchUi.melodyLabel.setText(fmtPct(glitchUi.melodySlider.getValue()) + "\nMELODY", juce::dontSendNotification);

    auto fmtCut = [](double hz)
    {
        return hz >= 1000.0 ? juce::String(hz / 1000.0, 1) + "k" : juce::String(juce::roundToInt(hz));
    };
    glitchUi.mixLabel.setText(fmtPct(glitchUi.mixSlider.getValue()) + "\nMIX", juce::dontSendNotification);
    glitchUi.softLabel.setText(fmtPct(glitchUi.softSlider.getValue()) + "\nSMOOTH", juce::dontSendNotification);
    glitchUi.timeChanceLabel.setText(fmtPct(glitchUi.timeChanceSlider.getValue()) + "\nCHANCE", juce::dontSendNotification);
    {
        const int shape = juce::roundToInt(glitchUi.timeShapeSlider.getValue() * 100.0);
        glitchUi.timeShapeLabel.setText((shape > 0 ? "+" : "") + juce::String(shape) + "%\nSHAPE", juce::dontSendNotification);
    }
    glitchUi.bendLabel.setText(juce::String(glitchUi.bendSlider.getValue(), 1) + "st\nBEND", juce::dontSendNotification);
    glitchUi.preDelayLabel.setText(juce::String(juce::roundToInt(glitchUi.preDelaySlider.getValue())) + "ms\nPREDLY", juce::dontSendNotification);
    glitchUi.loCutLabel.setText(fmtCut(glitchUi.loCutSlider.getValue()) + "\nLO CUT", juce::dontSendNotification);
    glitchUi.hiCutLabel.setText(fmtCut(glitchUi.hiCutSlider.getValue()) + "\nHI CUT", juce::dontSendNotification);
    glitchUi.revWidthLabel.setText(fmtPct(glitchUi.revWidthSlider.getValue()) + "\nWIDTH", juce::dontSendNotification);
    const int grainSemis = juce::roundToInt(glitchUi.grainPitchSlider.getValue());
    glitchUi.grainPitchLabel.setText((grainSemis > 0 ? "+" : "") + juce::String(grainSemis) + "st\nPITCH", juce::dontSendNotification);
    glitchUi.scatterLabel.setText(fmtPct(glitchUi.scatterSlider.getValue()) + "\nSCATTR", juce::dontSendNotification);
    glitchUi.spreadLabel.setText(fmtPct(glitchUi.spreadSlider.getValue()) + "\nSPREAD", juce::dontSendNotification);
    glitchUi.densityLabel.setText(fmtPct(glitchUi.densitySlider.getValue()) + "\nDENS", juce::dontSendNotification);
    glitchUi.gateLenLabel.setText(fmtPct(glitchUi.gateLenSlider.getValue()) + "\nLENGTH", juce::dontSendNotification);
    glitchUi.gateSmoothLabel.setText(fmtPct(glitchUi.gateSmoothSlider.getValue()) + "\nSMOOTH", juce::dontSendNotification);
    const int echoSemis = juce::roundToInt(glitchUi.echoPitchSlider.getValue());
    glitchUi.echoLabel.setText(fmtPct(glitchUi.echoSlider.getValue()) + "\nECHO", juce::dontSendNotification);
    glitchUi.echoFbLabel.setText(fmtPct(glitchUi.echoFbSlider.getValue()) + "\nFDBK", juce::dontSendNotification);
    glitchUi.echoPitchLabel.setText((echoSemis > 0 ? "+" : "") + juce::String(echoSemis) + "st\nPITCH", juce::dontSendNotification);

    const int transVal = juce::roundToInt(arpUi.transposeSlider.getValue());
    const int fineVal  = juce::roundToInt(arpUi.fineSlider.getValue());
    const int g2Pct    = juce::roundToInt(arpUi.glide2Slider.getValue() * 100.0);
    arpUi.octavesLabel.setText(juce::String(juce::roundToInt(arpUi.octavesSlider.getValue())) + " oct\nOCTAVES", juce::dontSendNotification);
    arpUi.gateLabel.setText(fmtPct(arpUi.gateSlider.getValue()) + "\nGATE", juce::dontSendNotification);
    arpUi.swingLabel.setText(fmtPct(arpUi.swingSlider.getValue()) + "\nSWING", juce::dontSendNotification);
    arpUi.seqSwingLabel.setText(fmtPct(arpUi.seqSwingSlider.getValue()) + "\nSWING", juce::dontSendNotification);
    arpUi.seqGateLabel.setText(fmtPct(arpUi.seqGateSlider.getValue()) + "\nGATE", juce::dontSendNotification);
    arpUi.multiplyLabel.setText(juce::String(arpUi.multiplySlider.getValue(), 2) + "x\nMULTIPLY", juce::dontSendNotification);
    arpUi.transposeLabel.setText((transVal > 0 ? "+" : "") + juce::String(transVal) + "st\nTRANS", juce::dontSendNotification);
    arpUi.fineLabel.setText((fineVal > 0 ? "+" : "") + juce::String(fineVal) + "ct\nFINE", juce::dontSendNotification);
    arpUi.glide2Label.setText((g2Pct > 0 ? "+" : "") + juce::String(g2Pct) + "%\nGLIDE 2", juce::dontSendNotification);
    arpUi.glideLabel.setText(juce::String(juce::roundToInt(arpUi.glideSlider.getValue())) + "ms\nGLIDE", juce::dontSendNotification);
    const int velPct = juce::roundToInt(arpUi.filterVelSlider.getValue() * 100.0);
    arpUi.filterVelLabel.setText((velPct > 0 ? "+" : "") + juce::String(velPct) + "%\nFLT VEL", juce::dontSendNotification);
    arpUi.accentLabel.setText(juce::String(juce::roundToInt(arpUi.accentSlider.getValue() * 100.0)) + "%\nACCENT", juce::dontSendNotification);
    updateUserFxInspectorReadouts();
    if (activeTab == Tab::glitch && ! isUserFxInspectorActive() && glitchPage == 0 && ! glitchGateVisRect.isEmpty())
        repaint(glitchGateVisRect);
}

void LfoComponent::timerCallback()
{
    if (! isShowing() || graphArea.isEmpty() || ! UiFrameRate::tick(frameTick))
        return;

    // Each page is redrawn only when what it shows has moved:
    //  - FX-SEQ and ARP / SEQ: when the playing step changes (a few times a second, not thirty)
    //  - LFO / STEP: the three displays, at timer rate, but only while a voice sounds (live dots)
    // Redrawing the whole step grid thirty times a second was the largest single cost on the UI thread.
    // Edits by mouse repaint on their own.
    const auto& engine = processor.getGlitchStepEngine();
    const bool sounding = processor.getActiveVoiceCount() > 0;
    juce::int64 state = (juce::int64) activeTab * 7 + (sounding ? 1 : 0);

    if (activeTab == Tab::glitch)
    {
        const uint64_t presetCounter = processor.getPresetManager().getStateReplaceCounter();
        if (presetCounter != lastPresetStateCounter)
        {
            lastPresetStateCounter = presetCounter;
            syncHiddenLanesFromPresetState();
        }

        // Effect rows and locks changed elsewhere (a preset load, the host, a restored session)
        if (userRowSignature() != lastUserRowSignature)
        {
            // Clear solo bits for any user rows that became empty
            uint32_t validSolo = (1u << (uint32_t) GlitchStepEngine::firstUserLane) - 1u;
            for (int r = 0; r < GlitchStepEngine::numUserRows; ++r)
                if (userRowType(r) > 0)
                    validSolo |= (1u << (uint32_t) (GlitchStepEngine::firstUserLane + r));
            if ((processor.getFxSeqSoloMask() & ~validSolo) != 0u)
                processor.setFxSeqSoloMask(processor.getFxSeqSoloMask() & validSolo);

            computeGlitchLaneRects();
            updateFxRowButton();
            refreshUserFxPageButtons();
            if (isUserFxInspectorActive())
            {
                const int row = selectedGlitchLane - GlitchStepEngine::firstUserLane;
                if (userRowType(row) == 0)
                    selectGlitchLane(firstVisibleGlitchLane());
                else
                {
                    rebuildUserFxInspector();
                    updateVisibility();
                }
            }
            resized();
            repaint();
        }
        if (isUserFxInspectorActive())
            syncUserFxInspectorButtons();
        if (processor.getFxSeqLocks() != lastLockMask)
        {
            lastLockMask = processor.getFxSeqLocks();
            syncTabLockButton();
            repaint();
        }
    }

    if (activeTab == Tab::lfo1)
    {
        const bool lfo1On = lfo1Ui.enableBtn.getToggleState();
        const bool lfo2On = lfo2Ui.enableBtn.getToggleState();
        const bool stepOn = stepUi.enableBtn.getToggleState();
        const int p1 = lfo1On ? juce::roundToInt(processor.getVisualLfoPhase(0) * 128.0f) : -1;
        const int p2 = lfo2On ? juce::roundToInt(processor.getVisualLfoPhase(1) * 128.0f) : -1;
        const int ps = stepOn ? processor.getVisualStepLfoIndex() : -1;
        state = ((state * 131 + p1) * 131 + p2) * 131 + ps;
        if (state != lastAnimationState)
        {
            if (lfo1On) repaint(modGraphRects[0]);
            if (lfo2On) repaint(modGraphRects[1]);
            if (stepOn) repaint(modGraphRects[2]);
        }
    }
    else if (activeTab == Tab::glitch)
    {
        // The gate editor follows the gate's own clock when it has one
        if (const int gateStep = engine.getVisualGateStep(); gateStep != lastGateEditorStep)
        {
            lastGateEditorStep = gateStep;
            if (! glitchGateVisRect.isEmpty())
                repaint(glitchGateVisRect);
        }
        // Only the playhead moves: the column it left, the column it entered and the readout in the corner
        const int step = engine.getVisualStep();
        state = state * 131 + step;
        if (step != lastGlitchStep)
        {
            const float stepW = glitchGridBounds.getWidth() / (float) GlitchStepEngine::numSteps;
            for (const int column : { lastGlitchStep, step })
                if (column >= 0)
                    repaint(juce::Rectangle<float>(glitchGridBounds.getX() + (float) column * stepW - 3.0f, (float) graphArea.getY(),
                                                   stepW + 6.0f, (float) graphArea.getHeight()).toNearestInt());
            repaint(graphArea.withTrimmedTop(graphArea.getHeight() - 20).withTrimmedLeft(graphArea.getWidth() - 150));
            if (! glitchGateVisRect.isEmpty())
                repaint(glitchGateVisRect);   // the gate editor shows the playing step too
            lastGlitchStep = step;
        }
    }
    else
    {
        // ARP / SEQ: each moving part is redrawn on its own. A changed tab or voice state redraws the page.
        const int seqStep = processor.getVisualSeqStep();
        const int arpStep = processor.getVisualArpStep();
        const int automationPos = (int) (processor.getAutomationPhase() * 32.0f);
        const auto baseState = state;
        for (const int part : { seqStep, arpStep, automationPos })
            state = state * 131 + part;

        if (baseState != lastArpBaseState)
        {
            repaint(graphArea);
        }
        else
        {
            if (! seqMode && arpStep != lastArpStep)
                repaint(arpSeqRect.getSmallestIntegerContainer());
            if (automationPos != lastAutomationPos)
                repaint(arpKeyRect.getSmallestIntegerContainer().expanded(2));
        }
        // The MOD button's bar (and the macro chips while MOD is on) follow the live macro value
        const int barMacro = modBarMacro();
        const int barLevel = barMacro < 0 ? -1
            : barMacro * 100 + juce::roundToInt(processor.getMacroAutomationValue(barMacro) * 64.0f);
        if (barLevel != lastModBarLevel)
        {
            repaint(modBarArea().expanded(1.0f).getSmallestIntegerContainer());
            if (arpUi.modBtn.getToggleState())
                for (const auto& chip : macroChipRects)
                    if (! chip.isEmpty())
                        repaint(chip.expanded(1.0f).getSmallestIntegerContainer());
            lastModBarLevel = barLevel;
        }
        lastArpBaseState = baseState;
        lastSeqStep = seqStep;
        lastArpStep = arpStep;
        lastAutomationPos = automationPos;
    }
    lastAnimationState = state;
}

void LfoComponent::paint(juce::Graphics& g)
{
    if (graphArea.isEmpty())
        return;

    auto gf = graphArea.toFloat();
    if (activeTab == Tab::lfo1)
    {
        static const std::array<const char*, 3> titles { "LFO 1", "LFO 2", "STEP" };
        const std::array<juce::Colour, 3> colours { SynthUi::accent, SynthUi::amber, SynthUi::emerald };
        const std::array<bool, 3> enabled {
            lfo1Ui.enableBtn.getToggleState(),
            lfo2Ui.enableBtn.getToggleState(),
            stepUi.enableBtn.getToggleState()
        };

        // Draw three visually distinct, self-contained module cards for LFO 1, LFO 2 and STEP
        for (size_t column = 0; column < 3; ++column)
        {
            const auto card = modCardRects[column].toFloat();
            if (card.isEmpty())
                continue;
            const auto accent = colours[column];
            const bool isOn = enabled[column];

            if (SynthUi::isHardwareSkin())
            {
                // No frame: a faintly darker field under a short tab in the modulator's colour
                g.setColour(juce::Colours::black.withAlpha(isOn ? 0.14f : 0.22f));
                g.fillRoundedRectangle(card, 3.0f);
                g.setColour(isOn ? accent.withAlpha(0.9f) : SynthUi::edgeBright.withAlpha(0.5f));
                g.fillRect(card.getX() + 10.0f, card.getY() + 1.0f, 20.0f, 1.5f);
                continue;
            }
            g.setColour(SynthUi::panelRaised.withAlpha(isOn ? 0.96f : 0.72f));
            g.fillRoundedRectangle(card, 4.0f);

            // Subtle dedicated header band behind [ON] TITLE [UNI] [SYNC] [MAP]
            auto headerBand = card.withHeight(28.0f);
            g.setColour((isOn ? accent.withAlpha(SynthUi::isLightTheme ? 0.14f : 0.12f)
                              : SynthUi::control.withAlpha(0.50f)));
            g.fillRoundedRectangle(headerBand, 4.0f);
            g.fillRect(headerBand.withTop(headerBand.getBottom() - 4.0f));

            // Crisp colored top accent bar
            g.setColour(isOn ? accent.withAlpha(0.90f) : SynthUi::edgeBright.withAlpha(0.50f));
            g.fillRect(card.getX() + 1.0f, card.getY() + 0.5f, card.getWidth() - 2.0f, 2.2f);

            // Card border + divider under header strip
            g.setColour(isOn ? accent.withAlpha(0.45f) : SynthUi::edge.withAlpha(0.75f));
            g.drawRoundedRectangle(card.reduced(0.5f), 4.0f, 1.0f);
            g.setColour(SynthUi::edge.withAlpha(0.55f));
            g.drawHorizontalLine(juce::roundToInt(headerBand.getBottom()), card.getX() + 1.0f, card.getRight() - 1.0f);
        }

        paintLfoGraph(g, modGraphRects[0].toFloat(), 0);
        paintLfoGraph(g, modGraphRects[1].toFloat(), 1);
        paintStepGraph(g, modGraphRects[2].toFloat());

        g.setFont(juce::FontOptions(14.5f, juce::Font::bold));
        for (size_t column = 0; column < titles.size(); ++column)
        {
            g.setColour(enabled[column] ? onTextForTheme(colours[column], 0.25f) : SynthUi::textMuted);
            g.drawText(titles[column], modTitleRects[column], juce::Justification::centredLeft);
        }
    }
    else if (activeTab == Tab::glitch)
    {
        paintGlitchGraph(g, gf);

        // Clean inspector frame without explanatory bottom clutter
        const bool userInsp = isUserFxInspectorActive();
        const auto frameColour = userInsp ? userFxInspector.colour : glitchPages[(size_t) glitchPage].colour;
        const auto block = glitchKnobBlock.toFloat();
        if (SynthUi::isHardwareSkin())
        {
            // The page's knobs sit straight on the card, under a short tab in the page's colour
            g.setColour(frameColour.withAlpha(0.85f));
            g.fillRect(block.getX() + 10.0f, block.getY() + 1.0f, 20.0f, 1.5f);
        }
        else
        {
            g.setColour(SynthUi::blendOver(SynthUi::flatModulePanel(), SynthUi::control.withAlpha(0.35f)));
            g.fillRect(block);
            g.setColour(frameColour.withAlpha(0.80f));
            g.fillRect(block.withHeight(2.0f));
        }

        if (! userInsp && glitchPage == 0 && ! glitchGateVisRect.isEmpty())
            paintGatePreview(g, glitchGateVisRect.toFloat());

        // OUT strip: a hairline above it and its name down the side
        if (! glitchOutStrip.isEmpty())
        {
            const auto strip = glitchOutStrip.toFloat();
            g.setColour(SynthUi::edge.withAlpha(0.9f));
            g.drawHorizontalLine(glitchOutStrip.getY() - 2, strip.getX() + 4.0f, strip.getRight() - 4.0f);
            g.setColour(SynthUi::textMuted);
            g.setFont(juce::Font(juce::FontOptions(12.5f).withStyle("Bold")).withExtraKerningFactor(0.14f));
            g.drawText("OUT", strip.withWidth(34.0f).translated(6.0f, 0.0f), juce::Justification::centredLeft, false);
        }
    }
    else
    {
        // SEQ: the piano roll is a child over the display; its keyframes are drawn over it (paintOverChildren)
        if (! seqMode)
        {
            paintArpGraph(g, arpSeqRect);
            paintKeyframeLane(g, arpKeyRect);
        }
    }
}

void LfoComponent::paintOverChildren(juce::Graphics& g)
{
    if (activeTab == Tab::arp && seqMode && pianoRoll != nullptr && pianoRoll->isVisible())
        paintKeyframeLane(g, arpKeyRect);

    if (activeTab == Tab::arp && arpUi.modBtn.isVisible())
        paintModBar(g);
}

void LfoComponent::setExpanded(bool shouldBeExpanded)
{
    if (expanded == shouldBeExpanded)
        return;
    expanded = shouldBeExpanded;
    expandBtn.setToggleState(expanded, juce::dontSendNotification);
    expandBtn.setButtonText(expanded ? "COLLAPSE" : "EXPAND");
    expandBtn.setTitle(expanded ? "Collapse the sequencer and modulator panel" : "Expand the sequencer and modulator panel");
    expandBtn.setTooltip(expanded ? "Return this panel to its compact height." : "Expand this panel across the full lower area for larger displays.");
    resized();
    repaint();
}

// The density bar reads "DENS 80%"; when it is clicked to type a value, the edit box holds only the number
void LfoComponent::hookDensityEditor()
{
    for (auto* child : glitchUi.seqDensityBar.getChildren())
        if (auto* label = dynamic_cast<juce::Label*>(child))
            label->onEditorShow = [label]
            {
                if (auto* editor = label->getCurrentTextEditor())
                {
                    editor->setText(label->getText().retainCharacters("0123456789."), false);
                    editor->selectAll();
                    editor->setInputRestrictions(5, "0123456789.");
                }
            };
}

bool LfoComponent::isFreeRunning(const char* modeParameterId) const
{
    const auto* mode = processor.apvts.getRawParameterValue(modeParameterId);
    return mode != nullptr && (int) mode->load() == (int) LfoData::TriggerMode::free;
}

void LfoComponent::paintLfoGraph(juce::Graphics& g, juce::Rectangle<float> area, int lfoIdx)
{
    const auto& ui = lfoIdx == 1 ? lfo2Ui : lfo1Ui;
    const auto colour = lfoIdx == 1 ? SynthUi::amber : SynthUi::accent;
    const bool enabled = ui.enableBtn.getToggleState();
    const bool unipolar = ui.uniBtn.getToggleState();
    const float phaseOff = (float) ui.phaseSlider.getValue() / 360.0f;
    const auto shape = static_cast<LfoData::Shape>(
        juce::jlimit(0, (int) LfoData::Shape::count - 1, ui.shapeBox.getSelectedItemIndex()));
    const bool drawn = shape == LfoData::Shape::drawn;
    const auto drawnPoints = drawn ? readDrawnShape(lfoIdx) : LfoData::DrawnShape {};
    const float drawnCurve = (float) ui.curveSlider.getValue();
    const auto shapeValue = [&] (double phase)
    {
        return drawn ? LfoData::evaluateDrawnShape(phase, drawnPoints, drawnCurve)
                     : LfoData::evaluateStaticShape(phase, shape);
    };

    SynthUi::drawOledScreen(g, area, 5.0f, enabled ? colour.withAlpha(0.40f) : SynthUi::edge.withAlpha(0.4f));

    auto inner = area.reduced(8.0f, 8.0f);
    g.saveState();
    g.reduceClipRegion(area.reduced(1.0f).toNearestInt());

    if (drawn)
    {
        // The pen's grid: one column per snap step, eight level rows
        const int columns = lfoDrawGrid[(size_t) lfoIdx];
        for (int i = 0; i <= columns; ++i)
        {
            g.setColour(SynthUi::oledGrid.withAlpha(i % juce::jmax(1, columns / 4) == 0 ? 0.42f : 0.16f));
            g.drawVerticalLine(juce::roundToInt(inner.getX() + inner.getWidth() * (float) i / (float) columns), inner.getY(), inner.getBottom());
        }
        g.setColour(SynthUi::oledGrid.withAlpha(0.14f));
        for (int i = 0; i <= 8; ++i)
            g.drawHorizontalLine(juce::roundToInt(inner.getY() + inner.getHeight() * (float) i / 8.0f), inner.getX(), inner.getRight());
        g.setColour(SynthUi::oledTextDim);
        g.setFont(juce::FontOptions(10.5f).withStyle("Bold"));
        g.drawText("DRAG = DRAW   RIGHT-CLICK = GRID / SHAPES", area.reduced(6.0f, 2.0f).withHeight(9.0f), juce::Justification::centredRight, false);
    }
    else
    {
        g.setColour(SynthUi::oledGrid.withAlpha(0.24f));
        for (int i = 1; i < 4; ++i)
        {
            const float gx = inner.getX() + inner.getWidth() * (float) i / 4.0f;
            g.drawVerticalLine(juce::roundToInt(gx), area.getY() + 2.0f, area.getBottom() - 2.0f);
        }
    }
    const float zeroY = unipolar ? inner.getBottom() : inner.getCentreY();
    g.setColour(SynthUi::oledGrid.withAlpha(0.45f));
    g.drawHorizontalLine(juce::roundToInt(zeroY), inner.getX(), inner.getRight());

    const float depth = juce::jlimit(0.0f, 1.0f, (float) ui.depthSlider.getValue());
    juce::Path path;
    juce::Path ghostPath;
    constexpr int samples = 160;
    for (int i = 0; i <= samples; ++i)
    {
        const double p = (double) i / (double) samples;
        float rawVal = shapeValue(p + (double) phaseOff);
        if (unipolar)
            rawVal = rawVal * 0.5f + 0.5f;
        const float val = rawVal * depth;

        const float x = inner.getX() + (float) p * inner.getWidth();
        const float y = unipolar
            ? juce::jmap(val, 0.0f, 1.0f, inner.getBottom(), inner.getY())
            : juce::jmap(val, -1.0f, 1.0f, inner.getBottom(), inner.getY());

        if (i == 0) path.startNewSubPath(x, y);
        else        path.lineTo(x, y);

        if (depth < 0.99f)
        {
            const float gy = unipolar
                ? juce::jmap(rawVal, 0.0f, 1.0f, inner.getBottom(), inner.getY())
                : juce::jmap(rawVal, -1.0f, 1.0f, inner.getBottom(), inner.getY());
            if (i == 0) ghostPath.startNewSubPath(x, gy);
            else        ghostPath.lineTo(x, gy);
        }
    }

    const float alpha = enabled ? 1.0f : 0.30f;
    if (depth < 0.99f)
    {
        g.setColour(colour.withAlpha(0.18f * alpha));
        g.strokePath(ghostPath, juce::PathStrokeType(1.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    juce::Path fill = path;
    fill.lineTo(inner.getRight(), zeroY);
    fill.lineTo(inner.getX(), zeroY);
    fill.closeSubPath();

    juce::ColourGradient grad(colour.withAlpha(0.24f * alpha), inner.getX(), inner.getY(),
                              colour.withAlpha(0.02f * alpha), inner.getX(), inner.getBottom(), false);
    g.setGradientFill(grad);
    g.fillPath(fill);

    g.setColour(colour.withAlpha(0.26f * alpha));
    g.strokePath(path, juce::PathStrokeType(4.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(colour.brighter(0.2f).withAlpha(alpha));
    g.strokePath(path, juce::PathStrokeType(1.75f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // A FREE LFO runs whether or not a voice sounds (the processor publishes its phase either way), so its
    // playhead stays on screen while notes retrigger; RETRIG / ENV LFOs only move inside a sounding voice.
    if (enabled && (processor.getActiveVoiceCount() > 0 || isFreeRunning(lfoIdx == 1 ? "LFO2_MODE" : "LFO_MODE")))
    {
        // The curve is drawn starting at the PHASE offset, so the dot sits that much further left than its phase
        const double livePhase = std::fmod((double) processor.getVisualLfoPhase(lfoIdx), 1.0);
        double shownPhase = livePhase - (double) phaseOff;
        shownPhase -= std::floor(shownPhase);
        const float px = inner.getX() + (float) shownPhase * inner.getWidth();
        float pVal = shapeValue(livePhase);
        if (unipolar) pVal = pVal * 0.5f + 0.5f;
        pVal *= depth;
        const float py = unipolar
            ? juce::jmap(pVal, 0.0f, 1.0f, inner.getBottom(), inner.getY())
            : juce::jmap(pVal, -1.0f, 1.0f, inner.getBottom(), inner.getY());

        g.setColour(colour.withAlpha(0.35f));
        g.drawVerticalLine(juce::roundToInt(px), area.getY() + 2.0f, area.getBottom() - 2.0f);
        g.setColour(colour.withAlpha(0.38f));
        g.fillEllipse(px - 7.0f, py - 7.0f, 14.0f, 14.0f);
        g.setColour(SynthUi::oledActiveText);
        g.fillEllipse(px - 3.2f, py - 3.2f, 6.4f, 6.4f);
    }

    g.restoreState();
}

void LfoComponent::paintStepGraph(juce::Graphics& g, juce::Rectangle<float> area)
{
    const bool enabled = stepUi.enableBtn.getToggleState();
    const auto colour = SynthUi::emerald;
    SynthUi::drawOledScreen(g, area, 5.0f, enabled ? colour.withAlpha(0.42f) : SynthUi::edge.withAlpha(0.4f));

    auto inner = area.reduced(8.0f, 7.0f);
    const float midY = inner.getCentreY();
    const float halfH = inner.getHeight() * 0.46f;
    const int length = stepLoopLength();
    const float stepW = inner.getWidth() / (float) length;
    const float barGap = juce::jmin(2.5f, stepW * 0.12f);
    const int activeStep = processor.getActiveVoiceCount() > 0 || isFreeRunning("STEP_LFO_MODE")
        ? processor.getVisualStepLfoIndex() : -1;

    g.setColour(SynthUi::oledGrid.withAlpha(0.45f));
    g.drawHorizontalLine(juce::roundToInt(midY), inner.getX(), inner.getRight());

    const float stepDepth = juce::jlimit(0.0f, 1.0f, (float) stepUi.depthSlider.getValue());
    for (int i = 0; i < length; ++i)
    {
        const auto id = "STEP_LFO_STEP_" + juce::String(i);
        const float rawVal = processor.apvts.getRawParameterValue(id) != nullptr
            ? processor.apvts.getRawParameterValue(id)->load()
            : 0.0f;
        const float val = rawVal * stepDepth;

        auto barCol = juce::Rectangle<float>(inner.getX() + (float) i * stepW + barGap,
                                             inner.getY(),
                                             stepW - barGap * 2.0f,
                                             inner.getHeight());

        const bool isCurrent = enabled && (i == activeStep);
        if (isCurrent)
        {
            g.setColour(colour.withAlpha(0.14f));
            g.fillRoundedRectangle(barCol, 3.0f);
        }

        const auto barColour = rawVal >= 0.0f ? colour : SynthUi::violet;
        const float alpha = enabled ? (isCurrent ? 1.0f : 0.75f) : 0.30f;

        if (stepDepth < 0.99f && std::abs(rawVal) > 0.01f)
        {
            const float gTop = rawVal >= 0.0f ? (midY - rawVal * halfH) : midY;
            const float gH = juce::jmax(2.0f, std::abs(rawVal) * halfH);
            g.setColour(barColour.withAlpha(0.16f * alpha));
            g.drawRoundedRectangle(barCol.getX(), gTop, barCol.getWidth(), gH, 2.5f, 1.0f);
        }

        const float yTop = val >= 0.0f ? (midY - val * halfH) : midY;
        const float barH = juce::jmax(2.0f, std::abs(val) * halfH);

        g.setColour(barColour.withAlpha(alpha));
        g.fillRoundedRectangle(barCol.getX(), yTop, barCol.getWidth(), barH, 2.5f);

        if (isCurrent)
        {
            g.setColour(SynthUi::oledActiveText);
            g.drawRoundedRectangle(barCol.getX(), yTop, barCol.getWidth(), barH, 2.5f, 1.2f);
        }
    }

    g.setColour(SynthUi::oledTextDim);
    g.setFont(juce::FontOptions(12.5f));
    g.drawText("DRAG BARS TO EDIT STEPS", area.reduced(8.0f, 3.0f).removeFromTop(12.0f),
               juce::Justification::centredRight, false);
}

void LfoComponent::paintArpGraph(juce::Graphics& g, juce::Rectangle<float> area)
{
    const bool arpOn = arpUi.enableBtn.getToggleState();
    const auto* microParam = processor.apvts.getRawParameterValue("TUNING_MICRO_ENABLE");
    const bool microOn = microParam != nullptr && microParam->load() >= 0.5f;
    SynthUi::drawOledScreen(g, area, 5.0f,
                            arpOn ? SynthUi::emerald.withAlpha(0.45f)
                                  : (microOn ? SynthUi::amber.withAlpha(0.38f) : SynthUi::edge.withAlpha(0.42f)));

    g.saveState();
    g.reduceClipRegion(area.reduced(1.0f).toNearestInt());

    auto inner = area.reduced(9.0f, 6.0f);

    // Left: the iconic 4 vertical Octave LEDs (OCT 4 down to OCT 1)
    auto ledCol = inner.removeFromLeft(68.0f);
    inner.removeFromLeft(10.0f);

    const int activeOct = arpOn ? processor.getVisualArpOctave() : -1;
    const int configuredOcts = juce::jlimit(1, 4, (int) arpUi.octavesSlider.getValue());
    const float ledRowH = ledCol.getHeight() / 4.0f;
    for (int oct = 3; oct >= 0; --oct)
    {
        const int rowIdx = 3 - oct;
        auto row = juce::Rectangle<float>(ledCol.getX(), ledCol.getY() + (float) rowIdx * ledRowH,
                                          ledCol.getWidth(), ledRowH);
        const bool inRange = oct < configuredOcts;
        const bool lit = (oct == activeOct);

        auto dot = juce::Rectangle<float>(row.getX() + 3.0f, row.getCentreY() - 4.0f, 8.0f, 8.0f);
        if (lit)
        {
            g.setColour(SynthUi::emerald.withAlpha(0.36f));
            g.fillEllipse(dot.expanded(3.0f));
            g.setColour(SynthUi::emerald.brighter(0.28f));
            g.fillEllipse(dot);
        }
        else
        {
            g.setColour(inRange ? SynthUi::oledControl : SynthUi::displayBg.brighter(0.08f));
            g.fillEllipse(dot);
            g.setColour(inRange ? SynthUi::edgeBright : SynthUi::edge.withAlpha(0.35f));
            g.drawEllipse(dot, 1.0f);
        }

        g.setColour(lit ? SynthUi::oledActiveText : (inRange ? SynthUi::oledTextMuted : SynthUi::oledTextDim));
        g.setFont(juce::Font(juce::FontOptions(12.5f).withStyle("Bold")));
        g.drawText("OCT " + juce::String(oct + 1), row.withTrimmedLeft(15.0f), juce::Justification::centredLeft, false);
    }

    g.setColour(SynthUi::edge.withAlpha(0.45f));
    g.drawVerticalLine(juce::roundToInt(inner.getX() - 5.0f), area.getY() + 5.0f, area.getBottom() - 5.0f);

    // Right: 16-step live melodic pitch roll
    const int writePos = processor.getArpHistoryWritePos();
    std::array<int, 16> notes {};
    int minN = 127, maxN = 0, validCount = 0;
    for (int i = 0; i < 16; ++i)
    {
        const int n = processor.getArpHistoryNote((writePos + i) & 15);
        notes[(size_t) i] = n;
        if (n >= 0 && n <= 127)
        {
            minN = juce::jmin(minN, n);
            maxN = juce::jmax(maxN, n);
            ++validCount;
        }
    }

    g.setColour(SynthUi::oledGrid.withAlpha(0.24f));
    for (int r = 1; r < 4; ++r)
    {
        const float gy = inner.getY() + inner.getHeight() * (float) r / 4.0f;
        g.drawHorizontalLine(juce::roundToInt(gy), inner.getX(), inner.getRight());
    }

    const float cellW = inner.getWidth() / 16.0f;
    const float span = (float) juce::jmax(12, maxN - minN + 4);
    const float lo = (float) (minN - 2);

    juce::Path melodyPath;
    bool pathStarted = false;
    for (int i = 0; i < 16; ++i)
    {
        const int n = notes[(size_t) i];
        const float cx = inner.getX() + ((float) i + 0.5f) * cellW;
        if (n < 0 || n > 127)
            continue;

        const float normY = juce::jlimit(0.05f, 0.95f, ((float) n - lo) / span);
        const float py = juce::jmap(normY, 0.0f, 1.0f, inner.getBottom() - 4.0f, inner.getY() + 14.0f);
        const bool isNewest = (i == 15);
        const float ageAlpha = juce::jmap((float) i, 0.0f, 15.0f, 0.25f, 1.0f) * (arpOn ? 1.0f : 0.38f);

        if (! pathStarted) { melodyPath.startNewSubPath(cx, py); pathStarted = true; }
        else               { melodyPath.lineTo(cx, py); }

        auto pill = juce::Rectangle<float>(cx - cellW * 0.34f, py - 3.8f, cellW * 0.68f, 7.6f);
        const auto noteCol = isNewest ? SynthUi::accent : (microOn ? SynthUi::amber : SynthUi::emerald);
        g.setColour(noteCol.withAlpha(ageAlpha));
        g.fillRoundedRectangle(pill, 2.5f);
        if (isNewest && arpOn)
        {
            g.setColour(SynthUi::oledActiveText);
            g.drawRoundedRectangle(pill, 2.5f, 1.0f);
        }
    }

    if (pathStarted)
    {
        g.setColour((microOn ? SynthUi::amber : SynthUi::emerald).withAlpha(arpOn ? 0.45f : 0.18f));
        g.strokePath(melodyPath, juce::PathStrokeType(1.35f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    const auto progName  = arpUi.progressionBox.getText();
    const auto restName  = arpUi.restartBox.getText();
    const auto scaleName = arpUi.scaleBox.getText();
    const int liveNote   = processor.getVisualArpNote();
    juce::String info = "PROG: " + progName.toUpperCase()
                      + "  |  RESTART: " + restName.toUpperCase()
                      + "  |  TUNING: " + (microOn ? scaleName.toUpperCase() : "12-TET");
    if (arpOn && liveNote >= 0 && liveNote <= 127)
        info += "  |  " + juce::MidiMessage::getMidiNoteName(liveNote, true, true, 3)
              + "  (S" + juce::String(processor.getVisualArpStep() + 1) + ")";
    else if (validCount == 0)
        info += "  |  ENABLE ARP + LATCH & HOLD A CHORD";

    g.setColour(microOn ? SynthUi::amber.brighter(0.20f) : SynthUi::oledTextMuted);
    g.setFont(juce::Font(juce::FontOptions(12.5f).withStyle("Bold")));
    g.drawText(info, inner.withHeight(13.0f), juce::Justification::centredLeft, false);

    g.restoreState();
}

void LfoComponent::applyGlitchStepValue(int laneIndex, int stepIndex, float normalisedValue)
{
    const int lane = juce::jlimit(0, GlitchStepEngine::numAllLanes - 1, laneIndex);
    const auto& info = GlitchStepEngine::getLaneInfo(lane);
    const int s = juce::jlimit(0, GlitchStepEngine::numSteps - 1, stepIndex);
    float norm = juce::jlimit(0.0f, 1.0f, normalisedValue);

    if (lane == 4) // TIME snaps to the four ratchet zones (1x / 2x / 3x / 4x)
    {
        static constexpr std::array<float, 4> zones { 0.0f, 0.3f, 0.6f, 0.95f };
        norm = zones[(size_t) juce::jlimit(0, 3, (int) (norm * 4.0f))];
    }
    else if (info.minValue < 0.0f && std::abs(norm - 0.5f) < 0.05f)
    {
        norm = 0.5f; // easy return to zero on bipolar lanes
    }
    else if (info.minValue >= 0.0f && lane >= GlitchStepEngine::numFxLanes && norm < 0.06f)
    {
        norm = 0.0f; // sequencer lanes switch fully off at the bottom
    }

    const float value = info.minValue + norm * (info.maxValue - info.minValue);
    if (auto* param = processor.apvts.getParameter(juce::String(info.paramPrefix) + juce::String(s)))
        param->setValueNotifyingHost(param->convertTo0to1(value));
}

void LfoComponent::editStepAtPosition(juce::Point<float> pos, bool isInitialClick)
{
    if (activeTab != Tab::lfo1 || modGraphRects[2].isEmpty())
        return;

    auto inner = modGraphRects[2].toFloat().reduced(8.0f, 7.0f);
    const int length = stepLoopLength();
    const int stepIdx = juce::jlimit(0, length - 1, (int) ((pos.x - inner.getX()) / (inner.getWidth() / (float) length)));
    const float value = juce::jlimit(-1.0f, 1.0f, (inner.getCentreY() - pos.y) / (inner.getHeight() * 0.46f));

    auto writeStep = [this](int idx, float v)
    {
        if (auto* param = processor.apvts.getParameter("STEP_LFO_STEP_" + juce::String(idx)))
            param->setValueNotifyingHost(param->convertTo0to1(v));
    };

    if (isInitialClick || draggingStepIndex < 0 || draggingStepIndex == stepIdx)
    {
        writeStep(stepIdx, value);
    }
    else
    {
        const int delta = stepIdx - draggingStepIndex;
        const int dir = delta > 0 ? 1 : -1;
        const int count = std::abs(delta);
        for (int k = 1; k <= count; ++k)
        {
            const float t = (float) k / (float) count;
            writeStep(draggingStepIndex + k * dir, juce::jmap(t, lastDragValue, value));
        }
    }

    draggingStepIndex = stepIdx;
    lastDragValue = value;
    repaint(graphArea);
}

void LfoComponent::resized()
{
    auto bounds = getLocalBounds().reduced(4, 2);

    // Clean top strip (22px): 4 cohesive tab groups [ON][TAB][LOCK] with generous spacing between groups
    auto header = bounds.removeFromTop(22);
    constexpr int gap = 3;
    constexpr int innerSeam = 1;
    constexpr int groupGap = 12;

    glitchUi.enableBtn.setBounds(header.removeFromLeft(20)); header.removeFromLeft(innerSeam);
    tabGlitch.setBounds(header.removeFromLeft(56));          header.removeFromLeft(innerSeam);
    glitchUi.lockBtn.setBounds(header.removeFromLeft(20));   header.removeFromLeft(groupGap);

    // SEQ, then ARP: the arp plays on top of the pattern
    arpUi.seqEnableBtn.setBounds(header.removeFromLeft(20)); header.removeFromLeft(innerSeam);
    tabStep.setBounds(header.removeFromLeft(38));            header.removeFromLeft(innerSeam);
    arpUi.seqLockBtn.setBounds(header.removeFromLeft(20));   header.removeFromLeft(groupGap);

    arpUi.enableBtn.setBounds(header.removeFromLeft(20));    header.removeFromLeft(innerSeam);
    tabArp.setBounds(header.removeFromLeft(38));             header.removeFromLeft(innerSeam);
    arpUi.lockBtn.setBounds(header.removeFromLeft(20));      header.removeFromLeft(groupGap);

    tabLfo1.setBounds(header.removeFromLeft(42));            header.removeFromLeft(innerSeam);
    modLockBtn.setBounds(header.removeFromLeft(20));         header.removeFromLeft(groupGap);
    modPowerBtn.setBounds({});

    if (activeTab == Tab::arp)
    {
        arpUi.playBtn.setBounds(header.removeFromLeft(46));
        header.removeFromLeft(6);
    }
    else
    {
        arpUi.playBtn.setBounds({});
    }

    expandBtn.setBounds(header.removeFromRight(expanded ? 74 : 62)); header.removeFromRight(gap + 2);

    // FX-Sequencer header, whole-section controls: [Section preset] [RND ALL] [SYNC]
    auto gHdr = header;
    glitchUi.syncBtn.setBounds(gHdr.removeFromRight(44));    gHdr.removeFromRight(gap);
    glitchUi.rndBtn.setBounds(gHdr.removeFromRight(62));     gHdr.removeFromRight(5);
    glitchUi.presetBox.setBounds(gHdr.removeFromRight(juce::jmin(310, gHdr.getWidth())));

    // ARP / SEQ header: ... [MOD] [LATCH] [SYNC] [RETRIG]
    auto aHdr = header;
    arpUi.retrigBtn.setBounds(aHdr.removeFromRight(54));  aHdr.removeFromRight(gap);
    arpUi.syncBtn.setBounds(aHdr.removeFromRight(42));    aHdr.removeFromRight(gap);
    arpUi.latchBtn.setBounds(aHdr.removeFromRight(50));   aHdr.removeFromRight(6);
    arpUi.modBtn.setBounds(aHdr.removeFromRight(42));    aHdr.removeFromRight(gap);

    bounds.removeFromTop(4);

    // Expanded: dials grow by about half; nothing grows without limit
    const auto dialLimit = [this](int normal) { return expanded ? normal + normal / 2 : normal; };
    auto placeKnob = [this](juce::Rectangle<int> cell, juce::Slider& s, juce::Label& l, int maxDial)
    {
        const int lblH = expanded ? 17 : 15;   // one line: the name, or the value while the knob is used
        constexpr int kgap = 2;
        if (! l.getProperties().contains("baseFontHeight"))
            l.getProperties().set("baseFontHeight", l.getFont().getHeight());
        const float baseFont = (float) l.getProperties()["baseFontHeight"];
        l.setFont(juce::FontOptions(expanded ? baseFont * 1.2f : baseFont));
        const int dial = juce::jlimit(24, maxDial, juce::jmin(cell.getWidth() - 2, cell.getHeight() - lblH - kgap));
        const int totalH = dial + kgap + lblH;
        const int topY = cell.getCentreY() - totalH / 2;
        s.setBounds(cell.getCentreX() - dial / 2, topY, dial, dial);
        l.setBounds(cell.getX(), topY + dial + kgap, cell.getWidth(), lblH);
    };

    if (activeTab == Tab::glitch)
    {
        // Left: selected lane's knob page / inspector (no chain bar — row order IS signal order).
        // Right: the step grid on top, with the control bar underneath (+ FX ROW on the left under the row labels).
        const int barH = expanded ? 24 : 22;
        const int knobBlockW = expanded ? juce::jlimit(340, 470, (int) (bounds.getWidth() * 0.34f))
                                        : juce::jlimit(276, 336, (int) (bounds.getWidth() * 0.30f));   // the step grid then starts under OSC 3
        auto left = bounds.removeFromLeft(knobBlockW);
        bounds.removeFromLeft(6);

        // Right column: grid above, bottom bar below
        auto seqBar = bounds.removeFromBottom(barH);
        bounds.removeFromBottom(4);
        graphArea = bounds;
        computeGlitchLaneRects();

        // Bottom bar under the grid: "+ FX ROW" sits directly under the lane labels on the left,
        // followed by Clock/Rate, Pattern selector, SAVE and RHYTHM.
        const int labelColSpan = ! glitchGridBounds.isEmpty()
            ? juce::jlimit(68, 140, (int) std::round(glitchGridBounds.getX() - (float) graphArea.getX()))
            : 84;
        juce::ignoreUnused(labelColSpan);
        addFxRowBtn.setBounds(seqBar.removeFromLeft(expanded ? 54 : 44));
        seqBar.removeFromLeft(4);
        const auto clockRect = seqBar.removeFromLeft(juce::jlimit(70, expanded ? 116 : 92, seqBar.getWidth() / 5));
        glitchUi.divisionBox.setBounds(clockRect);
        glitchUi.rateBarSlider.setBounds(clockRect);
        seqBar.removeFromLeft(4);
        glitchUi.trigModeBox.setBounds(seqBar.removeFromLeft(expanded ? 84 : 70));
        seqBar.removeFromLeft(4);
        glitchUi.seqDensityBar.setBounds(seqBar.removeFromLeft(expanded ? 104 : 86));
        seqBar.removeFromLeft(4);
        glitchUi.meterBox.setBounds(seqBar.removeFromLeft(expanded ? 58 : 48));
        seqBar.removeFromLeft(4);
        glitchUi.rndSeqBtn.setBounds(seqBar.removeFromRight(58));
        seqBar.removeFromRight(4);
        glitchUi.patternSaveBtn.setBounds(seqBar.removeFromRight(40));
        seqBar.removeFromRight(4);
        glitchUi.patternBox.setBounds(seqBar);

        // Chain buttons replaced by per-row up/down ordering
        glitchUi.chainLabel.setBounds({});
        for (auto& btn : glitchUi.chainStages)
            btn.setBounds({});

        // OUT strip along the bottom of the left column: SMOOTH, COMP and MIX for the whole section
        glitchOutStrip = left.removeFromBottom(expanded ? 96 : 66);
        left.removeFromBottom(4);
        {
            auto strip = glitchOutStrip.reduced(expanded ? 12 : 6, 2).withTrimmedLeft(expanded ? 40 : 30);
            const auto& outKnobs = glitchPages.back().knobs;
            const int cellW = strip.getWidth() / juce::jmax(1, (int) outKnobs.size());
            for (int index = 0; index < (int) outKnobs.size(); ++index)
                placeKnob({ strip.getX() + index * cellW, strip.getY(), cellW, strip.getHeight() },
                          *outKnobs[(size_t) index].first, *outKnobs[(size_t) index].second, expanded ? 56 : 38);
        }
        glitchPageBtns.back().setBounds({});

        auto pageRow = left.removeFromTop(expanded ? 24 : 20);
        if (isUserFxInspectorActive())
        {
            auto& userBtn = glitchUserPageBtns[(size_t) (selectedGlitchLane - GlitchStepEngine::firstUserLane)];
            userBtn.setBounds(pageRow);
            tabLockBtn.attachTo(userBtn);
        }
        else
        {
            auto& current = glitchPageBtns[(size_t) glitchPage];
            current.setBounds(pageRow);
            tabLockBtn.attachTo(current);
        }
        glitchKnobBlock = left;
        glitchHintRect = {};
        glitchGateVisRect = {};

        auto block = left.reduced(expanded ? 12 : 6, expanded ? 10 : 6);
        const int presetRowH = expanded ? 26 : 22;
        const int presetRowGap = expanded ? 8 : 5;

        if (isUserFxInspectorActive())
        {
            auto& insp = userFxInspector;
            insp.presetBox.setBounds(block.removeFromTop(presetRowH));
            block.removeFromTop(presetRowGap);

            auto topRow = block.removeFromTop(expanded ? 26 : 22);
            if (insp.hasMode)
            {
                const int btnW = expanded ? 34 : 24;
                insp.rndBtn.setBounds(topRow.removeFromRight(btnW + 4));
                topRow.removeFromRight(2);
                insp.clearBtn.setBounds(topRow.removeFromRight(btnW + 4));
                topRow.removeFromRight(2);
                insp.bypassBtn.setBounds(topRow.removeFromRight(btnW));
                topRow.removeFromRight(2);
                insp.soloBtn.setBounds(topRow.removeFromRight(btnW));
                topRow.removeFromRight(4);
                insp.modeBox.setBounds(topRow);
            }
            else
            {
                const int gap = 4;
                const int cellW = (topRow.getWidth() - gap * 3) / 4;
                insp.soloBtn.setBounds(topRow.removeFromLeft(cellW));
                topRow.removeFromLeft(gap);
                insp.bypassBtn.setBounds(topRow.removeFromLeft(cellW));
                topRow.removeFromLeft(gap);
                insp.clearBtn.setBounds(topRow.removeFromLeft(cellW));
                topRow.removeFromLeft(gap);
                insp.rndBtn.setBounds(topRow);
                insp.modeBox.setBounds({});
            }
            block.removeFromTop(expanded ? 8 : 5);

            constexpr int columns = 4;
            const int numRows = juce::jmax(1, (insp.activeKnobs + columns - 1) / columns);
            const int rowGap = expanded ? 16 : 4;
            const int maxRowH = expanded ? 116 : 88;
            const int rowH = juce::jmin(maxRowH, (block.getHeight() - (numRows - 1) * rowGap) / numRows);
            const int totalGridH = numRows * rowH + (numRows - 1) * rowGap;
            if (expanded)
                block.removeFromTop(14);
            auto grid = block.withHeight(juce::jmin(block.getHeight(), totalGridH));
            const int cellW = grid.getWidth() / columns;
            for (int index = 0; index < insp.activeKnobs; ++index)
            {
                const int r = index / columns;
                const int c = index % columns;
                placeKnob({ grid.getX() + c * cellW, grid.getY() + r * (rowH + rowGap), cellW, rowH },
                          insp.sliders[(size_t) index], insp.labels[(size_t) index], expanded ? 62 : 42);
            }
            return;
        }

        if (glitchPage < FxPresets::numFxSeqPresetPages)
        {
            glitchUi.pagePresetBoxes[(size_t) glitchPage].setBounds(block.removeFromTop(presetRowH));
            block.removeFromTop(presetRowGap);
        }

        const auto& page = glitchPages[(size_t) glitchPage];
        if (! page.selectors.empty())
        {
            auto selRow = block.removeFromTop(expanded ? 26 : 22);
            if (glitchPage == 0)
            {
                const int invW = expanded ? 40 : 30;
                const int arrowW = expanded ? 28 : 22;
                glitchUi.gateInvertBtn.setBounds(selRow.removeFromRight(invW));
                selRow.removeFromRight(3);
                glitchUi.gateShiftRightBtn.setBounds(selRow.removeFromRight(arrowW));
                selRow.removeFromRight(2);
                glitchUi.gateShiftLeftBtn.setBounds(selRow.removeFromRight(arrowW));
                selRow.removeFromRight(4);
            }
            const int count = (int) page.selectors.size();
            const int cellW = (selRow.getWidth() - (count - 1) * 4) / count;
            for (auto* box : page.selectors)
            {
                box->setBounds(selRow.removeFromLeft(cellW));
                selRow.removeFromLeft(4);
            }
            block.removeFromTop(expanded ? 8 : 5);
        }

        // Visual live Gate Output Envelope + Stereo L/R Pattern OLED directly above the Gate knob rows
        if (glitchPage == 0)
        {
            const int visH = expanded ? 174 : 104;
            glitchGateVisRect = block.removeFromTop(visH);
            block.removeFromTop(expanded ? 12 : 5);
        }
        else if (expanded)
        {
            block.removeFromTop(12);
        }

        // Balanced, cleanly aligned 4-column knob grid (tight & readable in both normal and expanded views)
        constexpr int columns = 4;
        const int numKnobs = (int) page.knobs.size();
        const int numRows = juce::jmax(1, (numKnobs + columns - 1) / columns);
        const int rowGap = expanded ? 16 : 4;
        const int maxRowH = expanded ? 116 : 88;
        const int rowH = juce::jmin(maxRowH, (block.getHeight() - (numRows - 1) * rowGap) / numRows);
        const int totalGridH = numRows * rowH + (numRows - 1) * rowGap;
        auto grid = block.withHeight(juce::jmin(block.getHeight(), totalGridH));
        const int cellW = grid.getWidth() / columns;
        for (int index = 0; index < numKnobs; ++index)
        {
            const int r = index / columns;
            const int c = index % columns;
            placeKnob({ grid.getX() + c * cellW, grid.getY() + r * (rowH + rowGap), cellW, rowH },
                      *page.knobs[(size_t) index].first, *page.knobs[(size_t) index].second, expanded ? 62 : 42);
        }
        return;
    }

    if (activeTab == Tab::arp)
    {
        const int knobDeckH = juce::jlimit(58, expanded ? 100 : 76, (int) (bounds.getHeight() * 0.25f));
        const int selRowH = 22;
        const int graphH = juce::jmax(86, bounds.getHeight() - selRowH - knobDeckH - 8);

        graphArea = bounds.removeFromTop(graphH);
        bounds.removeFromTop(4);

        // Display: the SEQ clip's piano roll, or the live note roll (ARP). The macro keyframes are drawn over
        // the notes and edited there while KEYS is on.
        arpSeqRect = graphArea.toFloat();
        arpKeyRect = arpSeqRect;
        if (pianoRoll != nullptr)
            pianoRoll->setBounds(graphArea);

        // Selector row. ARP: [Clock] [Order] [Progression] [Restart] [Preset] [Scale] [Glide mode]
        //               SEQ: [Clock] [Pattern preset] [CLEAR] [Scale] [Glide mode]
        auto selRow = bounds.removeFromTop(selRowH);
        const int remW = selRow.getWidth();
        const auto take = [&selRow](int width)
        {
            auto r = selRow.removeFromLeft(width);
            selRow.removeFromLeft(4);
            return r;
        };

        const auto divRect = take(juce::jlimit(74, 100, (int) (remW * 0.12f)));
        arpUi.divisionBox.setBounds(divRect);
        arpUi.seqDivisionBox.setBounds(divRect);
        arpUi.rateBarSlider.setBounds(divRect);
        arpUi.meterBox.setBounds(take(58));

        if (seqMode)
        {
            arpUi.presetBox.setBounds(take(juce::jlimit(130, 220, (int) (remW * 0.26f))));
            arpUi.clearBtn.setBounds(take(54));
        }
        else
        {
            arpUi.patternBox.setBounds(take(juce::jlimit(80, 110, (int) (remW * 0.13f))));
            arpUi.progressionBox.setBounds(take(juce::jlimit(76, 104, (int) (remW * 0.12f))));
            arpUi.restartBox.setBounds(take(juce::jlimit(60, 80, (int) (remW * 0.09f))));
            arpUi.presetBox.setBounds(take(juce::jlimit(120, 180, (int) (remW * 0.21f))));
        }
        arpUi.glideModeBox.setBounds(selRow.removeFromRight(juce::jlimit(64, 90, (int) (remW * 0.10f))));
        selRow.removeFromRight(4);
        arpUi.combineBox.setBounds(selRow.removeFromRight(juce::jlimit(96, 124, (int) (remW * 0.14f))));

        bounds.removeFromTop(4);

        // Knob deck. ARP: OCTAVES GATE SWING MULTIPLY TRANS FINE GLIDE 2 GLIDE; SEQ has no OCTAVES.
        std::vector<std::pair<juce::Slider*, juce::Label*>> deck;
        if (! seqMode)
            deck.push_back({ &arpUi.octavesSlider, &arpUi.octavesLabel });
        deck.push_back(seqMode ? std::make_pair(&arpUi.seqGateSlider, &arpUi.seqGateLabel)
                               : std::make_pair(&arpUi.gateSlider, &arpUi.gateLabel));
        deck.push_back(seqMode ? std::make_pair(&arpUi.seqSwingSlider, &arpUi.seqSwingLabel)
                               : std::make_pair(&arpUi.swingSlider, &arpUi.swingLabel));
        deck.push_back({ &arpUi.multiplySlider,  &arpUi.multiplyLabel });
        if (seqMode)
        {
            deck.push_back({ &arpUi.accentSlider, &arpUi.accentLabel });
            deck.push_back({ &arpUi.filterVelSlider, &arpUi.filterVelLabel });
        }

        const int count = (int) deck.size();
        for (int idx = 0; idx < count; ++idx)
        {
            const int x0 = bounds.getX() + (bounds.getWidth() * idx) / count;
            const int x1 = bounds.getX() + (bounds.getWidth() * (idx + 1)) / count;
            placeKnob({ x0, bounds.getY(), x1 - x0, bounds.getHeight() }, *deck[(size_t) idx].first, *deck[(size_t) idx].second, dialLimit(40));
        }
        return;
    }

    // LFO / STEP page: three columns, each with its own buttons, display, selectors and knobs
    graphArea = bounds;
    constexpr int columnGap = 10;
    constexpr int rowH = 20;
    const int columnW = (bounds.getWidth() - columnGap * 2) / 3;

    const auto layoutColumn = [&] (int column, juce::TextButton* uni, juce::TextButton& sync, juce::TextButton& enable,
                                   juce::TextButton& map, juce::ComboBox* shape, juce::ComboBox& mode,
                                   juce::ComboBox& division, juce::Slider& rate, juce::Label& rateLabel,
                                   juce::Slider& depth, juce::Label& depthLabel,
                                   juce::Slider& second, juce::Label& secondLabel,
                                   juce::Slider* third = nullptr, juce::Label* thirdLabel = nullptr)
    {
        auto card = juce::Rectangle<int>(bounds.getX() + column * (columnW + columnGap), bounds.getY(),
                                         columnW, bounds.getHeight());
        modCardRects[(size_t) column] = card;
        auto area = card.reduced(7, 5);

        auto top = area.removeFromTop(rowH);
        enable.setBounds(top.removeFromLeft(30));  top.removeFromLeft(6);   // ON first, then the name
        map.setBounds(top.removeFromRight(38));    top.removeFromRight(gap);
        sync.setBounds(top.removeFromRight(40));   top.removeFromRight(gap);
        if (uni != nullptr)
        {
            uni->setBounds(top.removeFromRight(32));
            top.removeFromRight(gap);
        }
        modTitleRects[(size_t) column] = top;
        area.removeFromTop(8); // space below the header divider line

        auto knobRow = area.removeFromBottom(juce::jlimit(46, expanded ? 92 : 62, area.getHeight() / 3));
        area.removeFromBottom(4);
        auto selectorRow = area.removeFromBottom(21);
        area.removeFromBottom(5);
        modGraphRects[(size_t) column] = area;

        if (shape != nullptr)
        {
            const int half = (selectorRow.getWidth() - 4) / 2;
            shape->setBounds(selectorRow.removeFromLeft(half));
            selectorRow.removeFromLeft(4);
        }
        mode.setBounds(selectorRow);

        // Evenly distribute [RATE / DIV] [DEPTH] [PHASE / SMOOTH] ([CURVE / SWING])
        const bool hasThird = (third != nullptr && thirdLabel != nullptr);
        const int numCells = hasThird ? 4 : 3;
        const int cellW = knobRow.getWidth() / numCells;

        auto cell0 = knobRow.removeFromLeft(cellW);
        division.setBounds(cell0.withSizeKeepingCentre(juce::jmax(56, cell0.getWidth() - 4), 22));
        placeKnob(cell0, rate, rateLabel, dialLimit(38));

        auto cell1 = knobRow.removeFromLeft(cellW);
        placeKnob(cell1, depth, depthLabel, dialLimit(38));

        if (hasThird)
        {
            auto cell2 = knobRow.removeFromLeft(cellW);
            placeKnob(cell2, second, secondLabel, dialLimit(38));
            placeKnob(knobRow, *third, *thirdLabel, dialLimit(38));
        }
        else
        {
            placeKnob(knobRow, second, secondLabel, dialLimit(38));
        }
    };

    // The CURVE knob joins RATE, DEPTH and PHASE while the shape is "Draw"
    layoutColumn(0, &lfo1Ui.uniBtn, lfo1Ui.syncBtn, lfo1Ui.enableBtn, lfo1Ui.mapBtn, &lfo1Ui.shapeBox, lfo1Ui.modeBox,
                 lfo1Ui.divisionBox, lfo1Ui.rateSlider, lfo1Ui.rateLabel, lfo1Ui.depthSlider, lfo1Ui.depthLabel,
                 lfo1Ui.phaseSlider, lfo1Ui.phaseLabel,
                 lfoIsDrawn(0) ? &lfo1Ui.curveSlider : nullptr, &lfo1Ui.curveLabel);
    layoutColumn(1, &lfo2Ui.uniBtn, lfo2Ui.syncBtn, lfo2Ui.enableBtn, lfo2Ui.mapBtn, &lfo2Ui.shapeBox, lfo2Ui.modeBox,
                 lfo2Ui.divisionBox, lfo2Ui.rateSlider, lfo2Ui.rateLabel, lfo2Ui.depthSlider, lfo2Ui.depthLabel,
                 lfo2Ui.phaseSlider, lfo2Ui.phaseLabel,
                 lfoIsDrawn(1) ? &lfo2Ui.curveSlider : nullptr, &lfo2Ui.curveLabel);
    layoutColumn(2, nullptr, stepUi.syncBtn, stepUi.enableBtn, stepUi.mapBtn, &stepUi.patternBox, stepUi.modeBox,
                 stepUi.divisionBox, stepUi.rateSlider, stepUi.rateLabel, stepUi.depthSlider, stepUi.depthLabel,
                 stepUi.smoothSlider, stepUi.smoothLabel,
                 &stepUi.swingSlider, &stepUi.swingLabel);

    // The loop length sits in the STEP title row, between the name and the buttons
    auto stepTitle = modTitleRects[2];
    stepUi.lengthBox.setBounds(stepTitle.removeFromRight(juce::jmin(84, stepTitle.getWidth() - 34)).reduced(0, 0));
    stepTitle.removeFromRight(4);
    modTitleRects[2] = stepTitle;
}
