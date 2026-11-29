#include "OscComponent.h"
#include "../Data/OscData.h"
#include "Theme.h"
#include "UiFrameRate.h"
#include <algorithm>
#include <cmath>

OscComponent::PowerButton::PowerButton()
    : juce::Button("Oscillator power")
{
    setClickingTogglesState(true);
}

void OscComponent::PowerButton::paintButton(juce::Graphics& g, bool highlighted, bool down)
{
    // On / off is shown by colour alone, the same way as the F1 / F2 filter switches
    auto bounds = getLocalBounds().toFloat().reduced(0.5f);
    const bool enabled = getToggleState();
    if (SynthUi::isHardwareSkin())
    {
        // The same soft key as the mode tabs beside it (no outline, same tone), with a blue LED in
        // front of its number
        constexpr float corner = 2.0f;
        const auto face = bounds.withTrimmedBottom(1.0f);
        g.setColour(juce::Colours::black.withAlpha(0.32f));
        g.fillRoundedRectangle(bounds.withTrimmedTop(1.0f), corner);
        const auto base = down ? SynthUi::controlPressed : (highlighted ? SynthUi::controlHover : SynthUi::control);
        juce::ColourGradient body(base.brighter(0.07f), 0.0f, face.getY(), base.darker(0.18f), 0.0f, face.getBottom(), false);
        body.addColour(0.55, base);
        g.setGradientFill(body);
        g.fillRoundedRectangle(face, corner);
        g.setColour(juce::Colours::white.withAlpha(0.07f));
        g.fillRect(face.getX() + corner, face.getY(), face.getWidth() - corner * 2.0f, 1.0f);
        const float ledR = juce::jmin(3.2f, bounds.getHeight() * 0.16f);
        HardwareSkin::drawLed(g, { bounds.getX() + ledR + 5.0f, bounds.getCentreY() }, ledR, SynthUi::accent, enabled);
        g.setColour(enabled ? SynthUi::text : SynthUi::textDim);
        g.setFont(juce::FontOptions(15.5f).withStyle("Bold"));
        g.drawText(juce::String(oscillatorIndex), bounds.withTrimmedLeft(ledR * 2.0f + 6.0f), juce::Justification::centred, false);
        return;
    }
    const auto onText = SynthUi::isLightTheme ? SynthUi::accent.darker(0.35f) : SynthUi::accent.brighter(0.25f);
    const auto fill = enabled ? SynthUi::accent.withAlpha(0.28f)
                              : (down ? SynthUi::controlPressed : (highlighted ? SynthUi::controlHover : SynthUi::control));
    const auto edge = enabled ? onText.withAlpha(0.65f) : (highlighted ? SynthUi::edgeBright : SynthUi::edge);

    g.setColour(fill);
    g.fillRoundedRectangle(bounds, 2.0f);
    g.setColour(edge);
    g.drawRoundedRectangle(bounds, 2.0f, 1.0f);

    if (enabled)
    {
        // The corner notch every engaged switch carries
        juce::Path notch;
        notch.addTriangle(bounds.getRight() - 5.0f, bounds.getY(), bounds.getRight(), bounds.getY(),
                          bounds.getRight(), bounds.getY() + 5.0f);
        g.setColour(onText.withAlpha(0.85f));
        g.fillPath(notch);
    }

    g.setColour(enabled ? onText : SynthUi::textDim);
    g.setFont(juce::FontOptions(16.0f).withStyle("Bold"));
    g.drawText("O" + juce::String(oscillatorIndex), bounds, juce::Justification::centred, false);
}

OscComponent::OscComponent(juce::AudioProcessorValueTreeState& apvts,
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
                           int oscIndex)
    : componentName(labelText),
      apvts(apvts),
      oscSlotIndex(juce::jlimit(0, SampleBank::numOscSlots - 1, oscIndex - 1)),
      oscTypeParamID(oscTypeId),
      waveParamID(waveTypeId),
      pwmWidthParamID(pwmWidthId)
{
    enableButton.setOscillatorIndex(oscIndex);
    enableButton.setName(componentName + " On");
    enableButton.setTitle(componentName + " On");
    enableButton.setDescription("Enable " + componentName);
    addAndMakeVisible(enableButton);
    if (apvts.getParameter(oscEnableId) != nullptr)
        enableAttachment = std::make_unique<ButtonAttachment>(apvts, oscEnableId, enableButton);
    enableButton.getProperties().set("moduleSwitch", true);
    enableButton.onStateChange = [this]
    {
        SynthUi::setModuleOff(*this, ! enableButton.getToggleState());
        enableButton.repaint();
        repaint();
        updateUnisonView();
    };

    auto setupFilterSend = [this](juce::TextButton& button, const juce::String& filterName)
    {
        button.setButtonText(filterName);
        button.setTooltip("Route " + componentName + " to " + filterName);
        button.setName(componentName + " To " + filterName);
        button.setTitle(componentName + " To " + filterName);
        button.setDescription("Route " + componentName + " to " + filterName);
        button.setClickingTogglesState(true);
        button.getProperties().set("mapButton", true);
        button.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        button.setColour(juce::TextButton::buttonOnColourId, SynthUi::amber.withAlpha(0.24f));
        button.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        button.setColour(juce::TextButton::textColourOnId, SynthUi::amber.brighter(0.25f));
        addAndMakeVisible(button);
    };

    setupFilterSend(filter1Button, "F1");
    setupFilterSend(filter2Button, "F2");

    if (apvts.getParameter(filter1EnableId) != nullptr)
        filter1Attachment = std::make_unique<ButtonAttachment>(apvts, filter1EnableId, filter1Button);
    if (apvts.getParameter(filter2EnableId) != nullptr)
        filter2Attachment = std::make_unique<ButtonAttachment>(apvts, filter2EnableId, filter2Button);

    // Oscillator mode segmented buttons: AN | WT | FM | NO | SB | SM
    oscTypeParam = apvts.getParameter(oscTypeId);

    auto updateAllOscTypeButtons = [this](int currentType)
    {
        analogButton.setToggleState(currentType == 1, juce::dontSendNotification);
        fmButton.setToggleState(currentType == 2, juce::dontSendNotification);
        noiseButton.setToggleState(currentType == 3, juce::dontSendNotification);
        wtButton.setToggleState(currentType == 4, juce::dontSendNotification);
        subButton.setToggleState(currentType == 5, juce::dontSendNotification);
        sampleButton.setToggleState(currentType == 6, juce::dontSendNotification);
        updateControlsVisibility();
    };

    auto setupModeButton = [this, oscIndex](juce::TextButton& button,
                                            juce::String text,
                                            juce::String accessibleMode,
                                            juce::Colour activeColour)
    {
        button.setButtonText(text);
        button.setName(componentName + " " + accessibleMode);
        button.setTitle(componentName + " " + accessibleMode);
        button.setDescription("Select " + accessibleMode + " oscillator mode");
        button.setClickingTogglesState(true);
        button.setRadioGroupId(100 + oscIndex);
        button.getProperties().set("mapButton", true);
        button.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        button.setColour(juce::TextButton::textColourOnId, activeColour.brighter(0.25f));
        button.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        button.setColour(juce::TextButton::buttonOnColourId, activeColour.withAlpha(0.24f));
        addAndMakeVisible(button);
    };

    setupModeButton(analogButton, "AN", "Analog", SynthUi::accent);
    setupModeButton(wtButton,     "WT", "Wavetable", SynthUi::violet);
    setupModeButton(fmButton,     "FM", "FM", SynthUi::amber);
    setupModeButton(noiseButton,  "NO", "Noise", SynthUi::emerald);
    setupModeButton(subButton,    "SB", "Sub", SynthUi::azure);
    setupModeButton(sampleButton, "SM", "Sample", SynthUi::coral);

    auto bindModeClick = [this, updateAllOscTypeButtons](int value, juce::TextButton& btn)
    {
        btn.onClick = [this, value, updateAllOscTypeButtons, &btn]
        {
            if (oscTypeParam != nullptr)
            {
                if (oscTypeAttachment != nullptr)
                    oscTypeAttachment->setValueAsCompleteGesture((float) value);
                else
                    oscTypeParam->setValueNotifyingHost(oscTypeParam->convertTo0to1((float) value));
                updateAllOscTypeButtons(value);
            }
            btn.setToggleState(true, juce::dontSendNotification);
        };
    };

    bindModeClick(1, analogButton);
    bindModeClick(2, fmButton);
    bindModeClick(3, noiseButton);
    bindModeClick(4, wtButton);
    bindModeClick(5, subButton);
    bindModeClick(6, sampleButton);

    if (oscTypeParam != nullptr)
    {
        int initialValue = juce::roundToInt(oscTypeParam->convertFrom0to1(oscTypeParam->getValue()));
        updateAllOscTypeButtons(initialValue);

        oscTypeAttachment = std::make_unique<juce::ParameterAttachment>(
            *oscTypeParam,
            [updateAllOscTypeButtons](float newValue)
            {
                updateAllOscTypeButtons(juce::roundToInt(newValue));
            });
    }

    // Analog wave selector
    waveSelector.addItem("Sine", 1);
    waveSelector.addItem("Saw", 2);
    waveSelector.addItem("Square", 3);
    waveSelector.addItem("PWM", 4);
    waveSelector.addItem("Triangle", 5);
    waveSelector.setName(componentName + " Wave");
    waveSelector.setTitle(componentName + " Wave");
    waveSelector.setDescription("Wave shape");
    waveSelector.getProperties().set("compactComboFont", true);
    addAndMakeVisible(waveSelector);
    if (apvts.getParameter(waveTypeId) != nullptr)
        waveTypeAttachment = std::make_unique<ComboAttachment>(apvts, waveTypeId, waveSelector);
    waveSelector.onChange = [this] { updateControlsVisibility(); updateOscGraph(); };

    // Wavetable bank selector
    const auto wtNames = WavetableBank::getTableNames();
    for (int i = 0; i < wtNames.size(); ++i)
        wtTableSelector.addItem(wtNames[i], i + 1);
    wtTableSelector.setName(componentName + " Wavetable");
    wtTableSelector.setTitle(componentName + " Wavetable");
    wtTableSelector.setDescription(wtTableId);
    wtTableSelector.setTooltip("Choose the wavetable bank for this oscillator.");
    wtTableSelector.getProperties().set("compactComboFont", true);
    addAndMakeVisible(wtTableSelector);
    if (apvts.getParameter(wtTableId) != nullptr)
        wtTableAttachment = std::make_unique<ComboAttachment>(apvts, wtTableId, wtTableSelector);
    wtTableSelector.onChange = [this] { updateOscGraph(); };

    // Wavetable warp mode selector
    const auto warpNames = WavetableBank::getWarpModeNames();
    for (int i = 0; i < warpNames.size(); ++i)
        wtWarpModeSelector.addItem(warpNames[i], i + 1);
    wtWarpModeSelector.setName(componentName + " Warp Mode");
    wtWarpModeSelector.setTitle(componentName + " Warp Mode");
    wtWarpModeSelector.setDescription(wtWarpModeId);
    wtWarpModeSelector.setTooltip("Choose how the WARP knob reshapes the wavetable.");
    wtWarpModeSelector.getProperties().set("compactComboFont", true);
    addAndMakeVisible(wtWarpModeSelector);
    if (apvts.getParameter(wtWarpModeId) != nullptr)
        wtWarpModeAttachment = std::make_unique<ComboAttachment>(apvts, wtWarpModeId, wtWarpModeSelector);
    wtWarpModeSelector.onChange = [this] { updateOscGraph(); };

    // Wavetable POS & WARP knobs
    setupSliderWithLabel(wtPosSlider, wtPosLabel, apvts, wtPosId, wtPosAttachment, "WT POS", "Scan through the frames of the selected wavetable.");
    wtPosSlider.setColour(juce::Slider::rotarySliderFillColourId, SynthUi::violet);
    wtPosSlider.onValueChange = [this]
    {
        updateSliderReadout(wtPosSlider, wtPosLabel, "WT POS");
        updateOscGraph();
    };

    setupSliderWithLabel(wtWarpSlider, wtWarpLabel, apvts, wtWarpId, wtWarpAttachment, "WARP", "Set how much the selected warp mode reshapes the wavetable.");
    wtWarpSlider.setColour(juce::Slider::rotarySliderFillColourId, SynthUi::violet);
    wtWarpSlider.onValueChange = [this]
    {
        updateSliderReadout(wtWarpSlider, wtWarpLabel, "WARP");
        updateOscGraph();
    };

    // PWM
    setupSliderWithLabel(pwmSlider, pwmLabel, apvts, pwmWidthId, pwmAttachment, "PWM", "Set the width of the pulse waveform.");
    pwmSlider.onValueChange = [this]
    {
        updateSliderReadout(pwmSlider, pwmLabel, "PWM");
        updateOscGraph();
    };

    // FM modulator tuning
    {
        const auto ratioId = fmFreqId.replace("FMFREQ", "FM_RATIO");
        const auto ratioNames = OscData::getFmRatioNames();
        for (int i = 0; i < ratioNames.size(); ++i)
            fmRatioSelector.addItem(i == 0 ? juce::String("FM: Fixed Hz") : "FM Ratio " + ratioNames[i], i + 1);
        fmRatioSelector.setName(componentName + " FM Ratio");
        fmRatioSelector.setTitle(componentName + " FM Ratio");
        fmRatioSelector.setDescription(ratioId);
        fmRatioSelector.setTooltip("Choose a harmonic FM ratio or Fixed Hz mode.");
        fmRatioSelector.getProperties().set("compactComboFont", true);
        addAndMakeVisible(fmRatioSelector);
        if (apvts.getParameter(ratioId) != nullptr)
            fmRatioAttachment = std::make_unique<ComboAttachment>(apvts, ratioId, fmRatioSelector);
        fmRatioSelector.onChange = [this] { updateControlsVisibility(); resized(); };
    }

    // FM
    setupSliderWithLabel(fmFreqSlider, fmFreqLabel, apvts, fmFreqId, fmFreqAttachment, "FM FRQ", "Set the modulator frequency in fixed-Hz mode.");
    setupSliderWithLabel(fmDepthSlider, fmDepthLabel, apvts, fmDepthId, fmDepthAttachment, "FM AMT", "Set how far the modulator shifts the carrier frequency.");
    fmFreqSlider.setColour(juce::Slider::rotarySliderFillColourId, SynthUi::amber);
    fmDepthSlider.setColour(juce::Slider::rotarySliderFillColourId, SynthUi::amber);
    fmFreqSlider.onValueChange = [this]
    {
        updateSliderReadout(fmFreqSlider, fmFreqLabel, "FM FRQ");
        updateOscGraph();
    };
    fmDepthSlider.onValueChange = [this]
    {
        updateSliderReadout(fmDepthSlider, fmDepthLabel, "FM AMT");
        updateOscGraph();
    };

    // Core knobs
    setupSliderWithLabel(levelSlider, levelLabel, apvts, levelId, levelAttachment, "LEVEL", "Set the output level of this oscillator.");
    setupSliderWithLabel(stereoWidthSlider, stereoWidthLabel, apvts, stereoWidthId, stereoWidthAttachment, "SPREAD", "Spread the unison voices across the stereo field.");
    setupSliderWithLabel(pitchSlider, pitchLabel, apvts, pitchId, pitchAttachment, "PITCH", "Transpose this oscillator in semitones.");
    setupSliderWithLabel(fineTuneSlider, fineTuneLabel, apvts, fineTuneId, fineTuneAttachment, "FINE", "Fine-tune this oscillator in cents.");
    setupSliderWithLabel(phaseSlider, phaseLabel, apvts, phaseId, phaseAttachment, "PHASE", "Set the starting phase of each note.");
    setupSliderWithLabel(phaseRandomSlider, phaseRandomLabel, apvts, phaseRandomId, phaseRandomAttachment, "RAND", "Set how much the starting phase varies between notes.");
    setupSliderWithLabel(unisonDetuneSlider, unisonDetuneLabel, apvts, unisonDetuneId, unisonDetuneAttachment, "DETUNE", "Set the pitch spread between unison voices.");
    pitchParam = apvts.getParameter(pitchId);

    // Unison: voice count, then how far the stack is detuned and spread across the stereo field
    setupSliderWithLabel(unisonVoicesSlider, unisonVoicesLabel, apvts, unisonVoicesId, unisonVoicesAttachment, "UNISON", "Choose the number of voices stacked on each note.");

    const juce::StringArray syncNames { "Sync -", "2x", "3x", "4x", "6x", "8x" };
    for (int index = 0; index < syncNames.size(); ++index)
        syncSelector.addItem(syncNames[index], index + 1);
    syncSelector.setName(componentName + " Hard Sync");
    syncSelector.setTitle(componentName + " Hard Sync");
    syncSelector.setDescription(syncRatioId);
    syncSelector.setTooltip("Set the hard-sync slave oscillator pitch multiplier.");
    syncSelector.setJustificationType(juce::Justification::centred);
    syncSelector.getProperties().set("compactComboFont", true);
    addAndMakeVisible(syncSelector);
    if (apvts.getParameter(syncRatioId) != nullptr)
        syncAttachment = std::make_unique<ComboAttachment>(apvts, syncRatioId, syncSelector);
    syncSelector.onChange = [this] { updateOscGraph(); };

    // Multi-Noise selector
    {
        const juce::String pfx = "OSC" + juce::String(oscIndex) + "_";
        const auto noiseNames = OscData::getNoiseTypeNames();
        for (int i = 0; i < noiseNames.size(); ++i)
            noiseTypeSelector.addItem(noiseNames[i], i + 1);
        noiseTypeSelector.setName(componentName + " Noise Type");
        noiseTypeSelector.setTitle(componentName + " Noise Type");
        noiseTypeSelector.setDescription(pfx + "NOISE_TYPE");
        noiseTypeSelector.setTooltip("Choose the noise character: White, Pink, Brown, Violet, Tape Hiss, Vinyl Crackle, Digital LFSR, Sample & Hold, Metallic or Wind / Air.");
        noiseTypeSelector.getProperties().set("compactComboFont", true);
        addAndMakeVisible(noiseTypeSelector);
        if (apvts.getParameter(pfx + "NOISE_TYPE") != nullptr)
            noiseTypeAttachment = std::make_unique<ComboAttachment>(apvts, pfx + "NOISE_TYPE", noiseTypeSelector);
        noiseTypeSelector.onChange = [this] { updateOscGraph(); };

        // Sub generator shape + drive
        const auto subNames = OscData::getSubShapeNames();
        for (int i = 0; i < subNames.size(); ++i)
            subShapeSelector.addItem(subNames[i], i + 1);
        subShapeSelector.setName(componentName + " Sub Shape");
        subShapeSelector.setTitle(componentName + " Sub Shape");
        subShapeSelector.setDescription(pfx + "SUB_SHAPE");
        subShapeSelector.setTooltip("Choose the dedicated sub-oscillator waveform (plays 1 octave below note pitch).");
        subShapeSelector.getProperties().set("compactComboFont", true);
        addAndMakeVisible(subShapeSelector);
        if (apvts.getParameter(pfx + "SUB_SHAPE") != nullptr)
            subShapeAttachment = std::make_unique<ComboAttachment>(apvts, pfx + "SUB_SHAPE", subShapeSelector);
        subShapeSelector.onChange = [this] { updateOscGraph(); };

        setupSliderWithLabel(subDriveSlider, subDriveLabel, apvts, pfx + "SUB_DRIVE", subDriveAttachment,
                             "DRIVE", "Add warm harmonic saturation to the sub-oscillator.");
        subDriveSlider.onValueChange = [this]
        {
            updateSliderReadout(subDriveSlider, subDriveLabel, "DRIVE");
            updateOscGraph();
        };

        // Sample generator selector + LOAD + LOOP + REV + START
        const auto sampleNames = SampleBank::getSampleNames();
        for (int i = 0; i < sampleNames.size(); ++i)
            sampleSelector.addItem(sampleNames[i], i + 1);
        if (customSamples().hasSample(oscSlotIndex))
            sampleSelector.changeItemText(SampleBank::customSampleIndex + 1,
                                          customSamples().getName(oscSlotIndex));
        sampleSelector.setName(componentName + " Sample");
        sampleSelector.setTitle(componentName + " Sample");
        sampleSelector.setDescription(pfx + "SAMPLE_INDEX");
        sampleSelector.setTooltip("Pick a built-in character sample or drag & drop your own WAV/AIFF/FLAC/MP3/M4A onto the oscillator.");
        sampleSelector.getProperties().set("compactComboFont", true);
        addAndMakeVisible(sampleSelector);
        if (apvts.getParameter(pfx + "SAMPLE_INDEX") != nullptr)
            sampleAttachment = std::make_unique<ComboAttachment>(apvts, pfx + "SAMPLE_INDEX", sampleSelector);
        sampleSelector.onChange = [this] { repaint(oscGraphArea); };

        sampleLoadButton.setName(componentName + " Load Sample");
        sampleLoadButton.setTitle(componentName + " Load Sample");
        sampleLoadButton.setTooltip("Load a custom WAV, AIFF, FLAC, MP3 or M4A file (or drag & drop directly onto the oscillator).");
        sampleLoadButton.getProperties().set("mapButton", true);
        sampleLoadButton.onClick = [this]
        {
            sampleChooser = std::make_unique<juce::FileChooser>(
                "Load Sample into " + componentName,
                juce::File::getSpecialLocation(juce::File::userMusicDirectory),
                "*.wav;*.wave;*.aif;*.aiff;*.aifc;*.flac;*.mp3;*.ogg;*.m4a;*.caf");
            sampleChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles,
                                       [safeThis = juce::Component::SafePointer<OscComponent>(this)](const juce::FileChooser& fc)
                                       {
                                           if (safeThis != nullptr)
                                               safeThis->loadCustomSampleFile(fc.getResult());
                                       });
        };
        addAndMakeVisible(sampleLoadButton);

        auto setupSampleToggle = [this](juce::TextButton& b, const juce::String& title, const juce::String& tip,
                                        const juce::String& paramId, std::unique_ptr<ButtonAttachment>& att)
        {
            b.setName(componentName + " " + title);
            b.setTitle(componentName + " " + title);
            b.setTooltip(tip);
            b.setClickingTogglesState(true);
            b.getProperties().set("mapButton", true);
            addAndMakeVisible(b);
            if (this->apvts.getParameter(paramId) != nullptr)
                att = std::make_unique<ButtonAttachment>(this->apvts, paramId, b);
            b.onStateChange = [this] { repaint(oscGraphArea); };
        };
        setupSampleToggle(sampleLoopButton, "Sample Loop", "Loop the sample continuously while a note is held.", pfx + "SAMPLE_LOOP", sampleLoopAttachment);
        setupSampleToggle(sampleRevButton,  "Sample Reverse", "Play the sample backwards.", pfx + "SAMPLE_REVERSE", sampleRevAttachment);

        setupSliderWithLabel(sampleStartSlider, sampleStartLabel, apvts, pfx + "SAMPLE_START", sampleStartAttachment,
                             "START", "Set the playback start offset inside the sample.");
        sampleStartSlider.onValueChange = [this]
        {
            updateSliderReadout(sampleStartSlider, sampleStartLabel, "START");
            repaint(oscGraphArea);
        };
    }

    phaseSlider.onValueChange = [this]
    {
        updateSliderReadout(phaseSlider, phaseLabel, "PHASE");
        updateOscGraph();
    };

    unisonVoicesSlider.onValueChange = [this]
    {
        updateSliderReadout(unisonVoicesSlider, unisonVoicesLabel, "UNISON");
        updateUnisonView();
    };
    unisonDetuneSlider.onValueChange = [this]
    {
        updateSliderReadout(unisonDetuneSlider, unisonDetuneLabel, "DETUNE");
        updateUnisonView();
    };
    stereoWidthSlider.onValueChange = [this]
    {
        updateSliderReadout(stereoWidthSlider, stereoWidthLabel, "SPREAD");
        updateUnisonView();
    };

    auto setupOctaveButton = [this](juce::TextButton& button,
                                    const juce::String& accessibleAction,
                                    const juce::String& description)
    {
        button.setName(componentName + " " + accessibleAction);
        button.setTitle(componentName + " " + accessibleAction);
        button.setDescription(description);
        button.getProperties().set("mapButton", true);
        button.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        button.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        addAndMakeVisible(button);
    };

    setupOctaveButton(octaveDownButton, "Octave Down", "Lower pitch by 12 semitones.");
    setupOctaveButton(octaveUpButton,   "Octave Up",   "Raise pitch by 12 semitones.");
    octaveDownButton.onClick = [this] { changePitchBySemitones(-12.0f); };
    octaveUpButton.onClick   = [this] { changePitchBySemitones(12.0f); };

    auto updatePitchReadouts = [this]()
    {
        updateSliderReadout(pitchSlider, pitchLabel, "PITCH");
        updateSliderReadout(fineTuneSlider, fineTuneLabel, "FINE");
        updateOscGraph();
    };
    pitchSlider.onValueChange = updatePitchReadouts;
    fineTuneSlider.onValueChange = updatePitchReadouts;
    updatePitchReadouts();

    if (oscTypeAttachment != nullptr)
        oscTypeAttachment->sendInitialUpdate();
    else
        updateControlsVisibility();
    applyTheme();
    resized();
}

OscComponent::~OscComponent() { stopTimer(); }

void OscComponent::applyTheme()
{
    const auto styleModeButton = [](juce::TextButton& button, juce::Colour activeColour)
    {
        button.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        button.setColour(juce::TextButton::textColourOnId,
                         SynthUi::isLightTheme ? activeColour.darker(0.35f) : activeColour.brighter(0.25f));
        button.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        button.setColour(juce::TextButton::buttonOnColourId, activeColour.withAlpha(0.24f));
    };

    styleModeButton(analogButton, SynthUi::accent);
    styleModeButton(wtButton,     SynthUi::violet);
    styleModeButton(fmButton,     SynthUi::amber);
    styleModeButton(noiseButton,  SynthUi::emerald);
    styleModeButton(subButton,    SynthUi::azure);
    styleModeButton(sampleButton, SynthUi::coral);

    for (auto* button : { &filter1Button, &filter2Button })
    {
        button->setColour(juce::TextButton::buttonColourId, SynthUi::control);
        button->setColour(juce::TextButton::buttonOnColourId, SynthUi::amber.withAlpha(0.24f));
        button->setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        button->setColour(juce::TextButton::textColourOnId,
                          SynthUi::isLightTheme ? SynthUi::amber.darker(0.35f) : SynthUi::amber.brighter(0.25f));
    }

    sampleLoadButton.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    sampleLoadButton.setColour(juce::TextButton::textColourOffId,
                               SynthUi::isLightTheme ? SynthUi::coral.darker(0.35f) : SynthUi::coral.brighter(0.20f));
    for (auto* button : { &sampleLoopButton, &sampleRevButton })
    {
        button->setColour(juce::TextButton::buttonColourId, SynthUi::control);
        button->setColour(juce::TextButton::buttonOnColourId, SynthUi::coral.withAlpha(0.26f));
        button->setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        button->setColour(juce::TextButton::textColourOnId,
                          SynthUi::isLightTheme ? SynthUi::coral.darker(0.35f) : SynthUi::coral.brighter(0.25f));
    }

    for (auto* button : { &octaveDownButton, &octaveUpButton })
    {
        button->setColour(juce::TextButton::buttonColourId, SynthUi::control);
        button->setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    }

    const auto styleKnob = [](juce::Slider& slider, juce::Label& label, juce::Colour col)
    {
        slider.setColour(juce::Slider::rotarySliderFillColourId, col);
        label.setColour(juce::Label::textColourId, SynthUi::textMuted);
    };

    styleKnob(levelSlider,        levelLabel,        SynthUi::accent);
    styleKnob(wtPosSlider,        wtPosLabel,        SynthUi::violet);
    styleKnob(wtWarpSlider,       wtWarpLabel,       SynthUi::violet);
    styleKnob(fmFreqSlider,       fmFreqLabel,       SynthUi::amber);
    styleKnob(fmDepthSlider,      fmDepthLabel,      SynthUi::amber);
    styleKnob(pwmSlider,          pwmLabel,          SynthUi::accent);
    styleKnob(subDriveSlider,     subDriveLabel,     SynthUi::azure);
    styleKnob(sampleStartSlider,  sampleStartLabel,  SynthUi::coral);
    styleKnob(stereoWidthSlider,  stereoWidthLabel,  SynthUi::accent);
    styleKnob(pitchSlider,        pitchLabel,        SynthUi::accent);
    styleKnob(fineTuneSlider,     fineTuneLabel,     SynthUi::accent);
    styleKnob(phaseSlider,        phaseLabel,        SynthUi::accent);
    styleKnob(phaseRandomSlider,  phaseRandomLabel,  SynthUi::accent);
    styleKnob(unisonVoicesSlider, unisonVoicesLabel, SynthUi::accent);
    styleKnob(unisonDetuneSlider, unisonDetuneLabel, SynthUi::accent);

    repaint();
}

void OscComponent::paintWavetable3D(juce::Graphics& g, juce::Rectangle<float> area)
{
    const int tableIdx = juce::jmax(0, wtTableSelector.getSelectedId() - 1);
    const float wtPos = (float) wtPosSlider.getValue();
    const auto warpMode = static_cast<WavetableBank::WarpMode>(
        juce::jlimit(0, (int) WavetableBank::WarpMode::count - 1, wtWarpModeSelector.getSelectedItemIndex()));
    const float warpAmt = (float) wtWarpSlider.getValue();
    const auto& bank = WavetableBank::getInstance();

    const float padX = 6.0f;
    const float padY = 6.0f;
    auto inner = area.reduced(padX, padY);
    const float w = inner.getWidth();
    const float h = inner.getHeight();
    if (w < 8.0f || h < 8.0f)
        return;

    // Render 8 translucent background 3D stacked slices from the wavetable
    constexpr int slices = 8;
    constexpr int pts = 64;
    for (int s = slices - 1; s >= 0; --s)
    {
        const float sliceT = (float) s / (float) (slices - 1);
        const int frameIdx = juce::jlimit(0, WavetableBank::numFrames - 1,
                                          juce::roundToInt(sliceT * (float) (WavetableBank::numFrames - 1)));
        const float depthY = inner.getBottom() - h * 0.22f - sliceT * (h * 0.56f);
        const float perspScale = juce::jmap(sliceT, 1.0f, 0.72f);
        const float xOffset = (w - w * perspScale) * 0.5f;
        const float waveAmp = h * 0.15f * perspScale;

        juce::Path slicePath;
        for (int i = 0; i < pts; ++i)
        {
            const double p = (double) i / (double) (pts - 1);
            const float val = bank.sampleRawFrame(tableIdx, frameIdx, p);
            const float x = inner.getX() + xOffset + (float) p * w * perspScale;
            const float y = depthY - val * waveAmp;
            if (i == 0) slicePath.startNewSubPath(x, y);
            else        slicePath.lineTo(x, y);
        }

        const float proximity = 1.0f - std::abs(sliceT - wtPos);
        g.setColour(SynthUi::violet.withAlpha(0.10f + 0.18f * proximity));
        g.strokePath(slicePath, juce::PathStrokeType(0.9f));
    }

    // Active morphed & warped waveform drawn bright at its 3D depth plane
    const float activeY = inner.getBottom() - h * 0.22f - wtPos * (h * 0.56f);
    const float activeScale = juce::jmap(wtPos, 1.0f, 0.78f);
    const float activeXOff = (w - w * activeScale) * 0.5f;
    const float activeAmp = h * 0.22f;

    // Unison / Wide simulation for Wavetable mode: stereo-fanned & phase-drifting voice copies
    const int voices = unisonVoiceCount();
    const float detune = (float) unisonDetuneSlider.getValue();
    const float spread = (float) stereoWidthSlider.getValue();
    const bool enabled = enableButton.getToggleState();
    const float alpha = enabled ? 1.0f : 0.35f;

    if (voices >= 2 && (detune >= 0.05f || spread >= 0.05f))
    {
        const bool live = unisonNote >= 0;
        const double oscillatorHz = 440.0 * std::exp2(((double) unisonNote - 69.0 + pitchSlider.getValue() + fineTuneSlider.getValue()) / 12.0);
        const int drawn = juce::jmin(voices, 8);

        for (int v = 0; v < drawn; ++v)
        {
            const float position = 2.0f * (float) v / (float) (drawn - 1) - 1.0f;
            if (std::abs(position) < 0.01f)
                continue;

            const double phaseShift = live
                ? oscillatorHz * (std::exp2((double) position * (double) detune / 1200.0) - 1.0) * unisonSeconds
                : (double) position * (0.04 + (double) detune / 50.0 * 0.14);
            const float stereoFanX = position * spread * (w * 0.045f);
            const float stereoFanY = position * spread * (h * 0.055f);

            juce::Path copyPath;
            for (int i = 0; i < 72; ++i)
            {
                const double p = (double) i / 71.0;
                double shifted = p + phaseShift;
                shifted -= std::floor(shifted);
                const float val = bank.sample(tableIdx, wtPos, shifted, warpMode, warpAmt);
                const float x = inner.getX() + activeXOff + stereoFanX + (float) p * w * activeScale;
                const float y = activeY + stereoFanY - val * activeAmp * 0.94f;
                if (i == 0) copyPath.startNewSubPath(x, y);
                else        copyPath.lineTo(x, y);
            }

            const auto voiceCol = position < 0.0f
                ? SynthUi::accent.interpolatedWith(SynthUi::violet, 0.35f)
                : SynthUi::violet.brighter(0.25f);
            g.setColour(voiceCol.withAlpha((0.24f + 0.14f * spread) * alpha));
            g.strokePath(copyPath, juce::PathStrokeType(1.1f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }
    }

    juce::Path activePath;
    for (int i = 0; i < 96; ++i)
    {
        const double p = (double) i / 95.0;
        const float val = bank.sample(tableIdx, wtPos, p, warpMode, warpAmt);
        const float x = inner.getX() + activeXOff + (float) p * w * activeScale;
        const float y = activeY - val * activeAmp;
        if (i == 0) activePath.startNewSubPath(x, y);
        else        activePath.lineTo(x, y);
    }

    // Subtle fill + neon glow
    g.setColour(SynthUi::accent.withAlpha(0.28f * alpha));
    g.strokePath(activePath, juce::PathStrokeType(4.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(SynthUi::accent.brighter(0.25f).withAlpha(alpha));
    g.strokePath(activePath, juce::PathStrokeType(1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Tiny WT pos indicator rail on right edge
    const float railX = area.getRight() - 4.0f;
    const float railY = juce::jmap(wtPos, area.getBottom() - 6.0f, area.getY() + 6.0f);
    g.setColour(SynthUi::violet);
    g.fillRoundedRectangle(railX - 1.5f, railY - 3.0f, 3.0f, 6.0f, 1.5f);
}

void OscComponent::paintSampleWaveform(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour accentCol, bool enabled)
{
    const int sampleIdx = juce::jmax(0, sampleSelector.getSelectedId() - 1);
    const auto sample = customSamples().getSample(oscSlotIndex, sampleIdx);
    const float alpha = enabled ? 1.0f : 0.35f;

    auto inner = area.reduced(4.0f, 5.0f);
    if (sample == nullptr || sample->getNumSamples() <= 1 || inner.getWidth() < 8.0f || inner.getHeight() < 8.0f)
        return;

    const float cy = inner.getCentreY();
    const float halfH = inner.getHeight() * 0.44f;
    g.setColour(SynthUi::grid.withAlpha(0.35f));
    g.drawHorizontalLine(juce::roundToInt(cy), inner.getX(), inner.getRight());

    const int totalSamples = sample->getNumSamples();
    const int cols = juce::jlimit(32, 220, (int) inner.getWidth());
    const bool reversed = sampleRevButton.getToggleState();

    juce::Path upperPath;
    juce::Path lowerPath;
    juce::Path fillPath;

    for (int i = 0; i < cols; ++i)
    {
        const int colIndex = reversed ? (cols - 1 - i) : i;
        const int s0 = (colIndex * totalSamples) / cols;
        const int s1 = juce::jmax(s0 + 1, ((colIndex + 1) * totalSamples) / cols);
        float minV = 0.0f;
        float maxV = 0.0f;
        const int step = juce::jmax(1, (s1 - s0) / 16);
        for (int s = s0; s < s1 && s < totalSamples; s += step)
        {
            const float v = 0.5f * (sample->left[(size_t) s] + sample->right[(size_t) s]);
            if (v < minV) minV = v;
            if (v > maxV) maxV = v;
        }
        const float x = inner.getX() + ((float) i / (float) (cols - 1)) * inner.getWidth();
        const float yTop = cy - maxV * halfH;
        const float yBot = cy - minV * halfH;
        if (i == 0)
        {
            upperPath.startNewSubPath(x, yTop);
            lowerPath.startNewSubPath(x, yBot);
            fillPath.startNewSubPath(x, yTop);
        }
        else
        {
            upperPath.lineTo(x, yTop);
            lowerPath.lineTo(x, yBot);
            fillPath.lineTo(x, yTop);
        }
    }
    for (int i = cols - 1; i >= 0; --i)
    {
        const int colIndex = reversed ? (cols - 1 - i) : i;
        const int s0 = (colIndex * totalSamples) / cols;
        const int s1 = juce::jmax(s0 + 1, ((colIndex + 1) * totalSamples) / cols);
        float minV = 0.0f;
        const int step = juce::jmax(1, (s1 - s0) / 16);
        for (int s = s0; s < s1 && s < totalSamples; s += step)
        {
            const float v = 0.5f * (sample->left[(size_t) s] + sample->right[(size_t) s]);
            if (v < minV) minV = v;
        }
        const float x = inner.getX() + ((float) i / (float) (cols - 1)) * inner.getWidth();
        fillPath.lineTo(x, cy - minV * halfH);
    }
    fillPath.closeSubPath();

    g.setColour(accentCol.withAlpha(0.24f * alpha));
    g.fillPath(fillPath);
    g.setColour(accentCol.brighter(0.2f).withAlpha(0.90f * alpha));
    g.strokePath(upperPath, juce::PathStrokeType(1.25f));
    g.strokePath(lowerPath, juce::PathStrokeType(1.25f));

    // Start offset marker + dimmed skipped region
    const float startNorm = (float) juce::jlimit(0.0, 0.90, sampleStartSlider.getValue());
    if (startNorm > 0.005f)
    {
        const float markerX = inner.getX() + startNorm * inner.getWidth();
        g.setColour(SynthUi::displayBg.withAlpha(0.55f));
        g.fillRect(inner.getX(), inner.getY(), markerX - inner.getX(), inner.getHeight());
        g.setColour(SynthUi::amber.withAlpha(0.90f * alpha));
        g.drawVerticalLine(juce::roundToInt(markerX), inner.getY(), inner.getBottom());
    }

    // Subtle badge showing loaded sample name / loop / reverse
    juce::String badge = sample->name;
    if (sampleIdx == SampleBank::customSampleIndex && ! customSamples().hasSample(oscSlotIndex))
        badge = "DROP WAV / CLICK LOAD";
    if (sampleLoopButton.getToggleState()) badge += "  [LOOP]";
    if (reversed)                          badge += "  [REV]";

    g.setFont(juce::FontOptions(11.0f).withStyle("Bold"));
    g.setColour(SynthUi::oledTextDim.withAlpha(0.85f * alpha));
    g.drawText(badge, inner.withHeight(12.0f).reduced(2.0f, 0.0f), juce::Justification::centredLeft, true);
}

void OscComponent::loadCustomSampleFile(const juce::File& file)
{
    if (! customSamples().loadFile(oscSlotIndex, file))
        return;

    // Auto-enable the oscillator so a dropped sample is audible right away
    const juce::String enableId = "OSC" + juce::String(oscSlotIndex + 1) + "_ENABLE";
    if (auto* enParam = apvts.getParameter(enableId); enParam != nullptr && enParam->getValue() < 0.5f)
    {
        enParam->beginChangeGesture();
        enParam->setValueNotifyingHost(1.0f);
        enParam->endChangeGesture();
    }

    if (oscTypeParam != nullptr)
    {
        oscTypeParam->beginChangeGesture();
        oscTypeParam->setValueNotifyingHost(oscTypeParam->convertTo0to1(6.0f));
        oscTypeParam->endChangeGesture();
    }
    sampleSelector.changeItemText(SampleBank::customSampleIndex + 1, file.getFileNameWithoutExtension());
    sampleSelector.setSelectedId(SampleBank::customSampleIndex + 1, juce::sendNotificationSync);
    updateControlsVisibility();
    repaint();
}

bool OscComponent::isInterestedInFileDrag(const juce::StringArray& files)
{
    for (const auto& path : files)
        if (SampleBank::isSupportedAudioFile(juce::File(path)))
            return true;
    return false;
}

void OscComponent::fileDragEnter(const juce::StringArray&, int, int)
{
    fileDragHighlight = true;
    repaint();
}

void OscComponent::fileDragExit(const juce::StringArray&)
{
    fileDragHighlight = false;
    repaint();
}

void OscComponent::filesDropped(const juce::StringArray& files, int, int)
{
    fileDragHighlight = false;
    for (const auto& path : files)
    {
        const juce::File f(path);
        if (SampleBank::isSupportedAudioFile(f))
        {
            loadCustomSampleFile(f);
            break;
        }
    }
    repaint();
}

void OscComponent::paint(juce::Graphics& g)
{
    auto bounds = getLocalBounds().toFloat().reduced(0.5f);
    const bool enabled = enableButton.getToggleState();
    auto* currentOscTypeParam = apvts.getParameter(oscTypeParamID);
    const int currentType = currentOscTypeParam
        ? juce::roundToInt(currentOscTypeParam->convertFrom0to1(currentOscTypeParam->getValue()))
        : 1;

    const auto modeAccent = currentType == 4 ? SynthUi::violet
                          : currentType == 2 ? SynthUi::amber
                          : currentType == 3 ? SynthUi::emerald
                          : currentType == 5 ? SynthUi::azure
                          : currentType == 6 ? SynthUi::coral
                                             : SynthUi::accent;

    if (SynthUi::isHardwareSkin())
    {
        // Its own card on the chassis, darker while the oscillator is off
        HardwareSkin::drawPlate(g, bounds, enabled ? SynthUi::panel : SynthUi::panel.darker(0.30f), SynthUi::background,
                                1000u + (juce::uint32) oscSlotIndex);
        HardwareSkin::drawPlateRim(g, bounds, enabled);
        // Marker centred over the on/off button: lit in the mode's colour only while the oscillator is on
        const auto power = enableButton.getBounds().toFloat();
        const float markerW = juce::jmin(20.0f, power.getWidth() - 6.0f);
        g.setColour(enabled ? modeAccent.withMultipliedAlpha(0.9f) : SynthUi::edge);
        g.fillRect(power.getCentreX() - markerW * 0.5f, bounds.getY() + 1.0f, markerW, 1.5f);
    }
    else
    {
        const auto faceplate = enabled ? SynthUi::panelRaised : SynthUi::panel.darker(0.12f);
        g.setColour(faceplate);
        g.fillRect(bounds);
    }
    if (! SynthUi::isHardwareSkin())
    {
        g.setColour(SynthUi::edge.withAlpha(enabled ? 0.9f : 0.45f));
        g.drawRect(bounds, 1.0f);
    }

    // Knob groups are tinted boxes; on the hardware skin the knobs sit straight on the card
    if (! SynthUi::isHardwareSkin())
    {
        g.setColour(SynthUi::control.withAlpha(enabled ? 0.55f : 0.28f));
        for (const auto& area : groupAreas)
            if (! area.isEmpty())
                g.fillRoundedRectangle(area.toFloat(), 4.0f);
    }

    // Corner brackets carry the oscillator's on-state and mode colour
    SynthUi::drawCornerBrackets(g, bounds, enabled ? modeAccent.withAlpha(0.9f) : SynthUi::edgeBright.withAlpha(0.4f), 8.0f, 1.2f);

    // The display is only drawn when the area being repainted touches it: a modulation ring moving
    // next to a knob used to redraw the whole wavetable picture thirty times a second.
    if (! oscGraphArea.isEmpty() && g.clipRegionIntersects(oscGraphArea))
    {
        auto graph = oscGraphArea.toFloat();
        SynthUi::drawOledScreen(g, graph, 5.0f,
                                enabled ? modeAccent.withAlpha(0.42f) : SynthUi::edge.withAlpha(0.4f));

        g.saveState();
        g.reduceClipRegion(oscGraphArea.reduced(1));

        if (currentType == 4)
        {
            paintWavetable3D(g, graph);
        }
        else if (currentType == 6)
        {
            paintSampleWaveform(g, graph, modeAccent, enabled);
        }
        else
        {
            g.setColour(SynthUi::grid.withAlpha(0.35f));
            g.drawHorizontalLine(oscGraphArea.getCentreY(), graph.getX() + 4.0f, graph.getRight() - 4.0f);

            const float alpha = enabled ? 1.0f : 0.35f;
            paintUnisonCopies(g, modeAccent, alpha, currentType);
            g.setColour(modeAccent.withAlpha(0.24f * alpha));
            strokeOscPath(g, juce::PathStrokeType(4.5f, juce::PathStrokeType::beveled, juce::PathStrokeType::butt));
            g.setColour(modeAccent.brighter(0.2f).withAlpha(alpha));
            strokeOscPath(g, juce::PathStrokeType(1.75f, juce::PathStrokeType::beveled, juce::PathStrokeType::butt));
        }

        g.restoreState();
    }

    if (! oscStripArea.isEmpty() && g.clipRegionIntersects(oscStripArea))
        paintUnisonStrip(g, oscStripArea.toFloat(), modeAccent, enabled);

    if (fileDragHighlight)
    {
        g.setColour(SynthUi::coral.withAlpha(0.18f));
        g.fillRoundedRectangle(bounds.reduced(2.0f), 4.0f);
        g.setColour(SynthUi::coral);
        g.drawRoundedRectangle(bounds.reduced(2.0f), 4.0f, 2.0f);
        g.setFont(juce::FontOptions(14.5f).withStyle("Bold"));
        g.setColour(SynthUi::text);
        g.drawText("DROP AUDIO SAMPLE", bounds, juce::Justification::centred, false);
    }
}

juce::String OscComponent::getTooltip()
{
    const auto pos = getMouseXYRelative();
    if (oscGraphArea.contains(pos))
        return componentName + " waveform preview.";
    if (oscStripArea.contains(pos))
        return componentName + " unison spread. Each marker shows one voice's stereo position.";
    return {};
}

int OscComponent::unisonVoiceCount() const
{
    return OscData::unisonVoicesForChoice(juce::roundToInt(unisonVoicesSlider.getValue()));
}

// Extra voices as dim copies of the cached waveform. A voice sits at position p (-1..1) in the stack and
// runs p x DETUNE cents off the centre, so its phase slides away at a rate that grows with DETUNE.
// The copy is the same path moved sideways by that phase (and once more a period back, to fill the gap).
void OscComponent::strokeOscPath(juce::Graphics& g,
                                 const juce::PathStrokeType& stroke,
                                 const juce::AffineTransform& transform) const
{
    for (const auto& chunk : oscPathChunks)
        g.strokePath(chunk, stroke, transform);
}

void OscComponent::paintUnisonCopies(juce::Graphics& g, juce::Colour colour, float alpha, int currentType)
{
    const int voices = unisonVoiceCount();
    const float detune = (float) unisonDetuneSlider.getValue();
    if (voices < 2 || detune < 0.05f || currentType == 3 || currentType == 4 || currentType == 6 || oscPathChunks.empty())
        return;

    // The preview path spans exactly one master cycle (analog; a synced slave restarts with it, so the whole
    // picture moves with the master) or three carrier cycles (FM). A copy is the same path moved sideways
    // and wrapped at the path's own width, so its two halves always join.
    const float pathWidth = oscPathWidth;
    const double cyclesShown = currentType == 2 ? 3.0 : 1.0;

    // While a note sounds each copy sits where that unison voice's phase really is: a voice c cents off
    // gains f * (2^(c/1200) - 1) cycles per second on the centre (f = the oscillator's frequency for the
    // played note). All voices start in phase at note-on. With nothing sounding the copies stand as a
    // fixed fan so DETUNE still reads.
    const bool live = unisonNote >= 0;
    const double oscillatorHz = 440.0 * std::exp2(((double) unisonNote - 69.0 + pitchSlider.getValue() + fineTuneSlider.getValue()) / 12.0);

    juce::Graphics::ScopedSaveState clip(g);
    g.reduceClipRegion(oscGraphArea);

    constexpr int maxCopies = 10;   // more voices than this are drawn as an evenly spaced sample
    const int drawn = juce::jmin(voices, maxCopies);
    const juce::PathStrokeType stroke(1.1f, juce::PathStrokeType::beveled, juce::PathStrokeType::butt);
    g.setColour(colour.withAlpha(0.30f * alpha));
    for (int i = 0; i < drawn; ++i)
    {
        const float position = 2.0f * (float) i / (float) (drawn - 1) - 1.0f;
        if (std::abs(position) < 0.01f)
            continue;   // the centre voice is the main waveform
        const double shift = live ? oscillatorHz * (std::exp2((double) position * (double) detune / 1200.0) - 1.0) * unisonSeconds
                                  : (double) position * (double) detune / 50.0 * 0.12;
        const double wrapped = shift / cyclesShown;
        const float dx = (float) (wrapped - std::floor(wrapped)) * pathWidth;
        strokeOscPath(g, stroke, juce::AffineTransform::translation(dx, 0.0f));
        strokeOscPath(g, stroke, juce::AffineTransform::translation(dx - pathWidth, 0.0f));
    }
}

void OscComponent::paintUnisonStrip(juce::Graphics& g, juce::Rectangle<float> area, juce::Colour colour, bool enabled)
{
    g.setColour(SynthUi::displayBg);
    g.fillRoundedRectangle(area, 3.0f);
    g.setColour((enabled ? colour.withAlpha(0.30f) : SynthUi::edge.withAlpha(0.35f)));
    g.drawRoundedRectangle(area.reduced(0.5f), 3.0f, 1.0f);

    g.setFont(juce::FontOptions(11.0f).withStyle("Bold"));
    g.setColour(SynthUi::oledTextDim);
    g.drawText("L", area.withWidth(12.0f), juce::Justification::centred, false);
    g.drawText("R", area.withTrimmedLeft(area.getWidth() - 12.0f), juce::Justification::centred, false);

    const float half = (area.getWidth() - 28.0f) * 0.5f;
    const float cx = area.getCentreX();
    const float cy = area.getCentreY();
    g.setColour(SynthUi::oledGrid.withAlpha(0.6f));
    g.drawHorizontalLine(juce::roundToInt(cy), cx - half, cx + half);
    g.drawVerticalLine(juce::roundToInt(cx), cy - 2.0f, cy + 2.0f);

    // Same placement as the oscillator: evenly spaced position (-1..1) times SPREAD
    const int voices = unisonVoiceCount();
    const float spread = (float) stereoWidthSlider.getValue();
    g.setColour(colour.brighter(0.2f).withAlpha(enabled ? 0.85f : 0.35f));
    for (int i = 0; i < voices; ++i)
    {
        const float position = voices == 1 ? 0.0f : 2.0f * (float) i / (float) (voices - 1) - 1.0f;
        const float x = cx + position * spread * half;
        g.fillEllipse(x - 2.0f, cy - 2.0f, 4.0f, 4.0f);
    }
}

// Starts or stops the drift: only a visible, enabled analog / FM oscillator with several detuned voices moves.
// ECO pauses it (the picture stays where it is).
void OscComponent::updateUnisonView()
{
    auto* typeParam = apvts.getParameter(oscTypeParamID);
    const int type = typeParam ? juce::roundToInt(typeParam->convertFrom0to1(typeParam->getValue())) : 1;
    const bool moving = isShowing() && enableButton.getToggleState() && (type == 1 || type == 2 || type == 4 || type == 5)
                        && unisonVoiceCount() > 1 && unisonDetuneSlider.getValue() >= 0.05;
    if (moving && ! isTimerRunning())
        startTimerHz(30);
    else if (! moving && isTimerRunning())
        stopTimer();
    repaint(oscGraphArea);
    repaint(oscStripArea);
}

void OscComponent::timerCallback()
{
    if (! isShowing() || UiFrameRate::eco.load(std::memory_order_relaxed) || ! UiFrameRate::tick(frameTick))
        return;
    const auto played = playedNote != nullptr ? playedNote() : PlayedNote {};
    const double nowMs = juce::Time::getMillisecondCounterHiRes();
    if (played.serial != unisonNoteSerial)
    {
        unisonNoteSerial = played.serial;
        unisonNoteStartMs = nowMs;
    }
    const int note = played.sounding ? played.note : -1;
    if (note < 0 && unisonNote < 0)
        return;   // nothing sounding: the fixed fan is already on screen
    unisonNote = note;
    unisonSeconds = (nowMs - unisonNoteStartMs) * 0.001;
    repaint(oscGraphArea);
}

void OscComponent::visibilityChanged()
{
    updateUnisonView();
}

void OscComponent::resized()
{
    // Compact vertical strip: header row, selector row, waveform display, then a two-row knob grid.
    SynthUi::setModuleOff(*this, ! enableButton.getToggleState());   // also right after a state was loaded
    auto bounds = getLocalBounds().reduced(5, 5);
    constexpr int gap = 2;

    // Row 1: Power | AN WT FM NO SB SM | F1 F2
    auto headerRow = bounds.removeFromTop(20);
    enableButton.setBounds(headerRow.removeFromLeft(26));
    headerRow.removeFromLeft(3);
    filter2Button.setBounds(headerRow.removeFromRight(22));
    headerRow.removeFromRight(gap);
    filter1Button.setBounds(headerRow.removeFromRight(22));
    headerRow.removeFromRight(3);
    const int modeBtnW = (headerRow.getWidth() - 5 * gap) / 6;
    analogButton.setBounds(headerRow.removeFromLeft(modeBtnW)); headerRow.removeFromLeft(gap);
    wtButton.setBounds(headerRow.removeFromLeft(modeBtnW));     headerRow.removeFromLeft(gap);
    fmButton.setBounds(headerRow.removeFromLeft(modeBtnW));     headerRow.removeFromLeft(gap);
    noiseButton.setBounds(headerRow.removeFromLeft(modeBtnW));  headerRow.removeFromLeft(gap);
    subButton.setBounds(headerRow.removeFromLeft(modeBtnW));    headerRow.removeFromLeft(gap);
    sampleButton.setBounds(headerRow);

    bounds.removeFromTop(3);

    // Row 2: Mode selector row (Wave/WT/FM + Sync/Warp, or full-width Noise/Sub, or Sample + LOAD/LP/RV)
    auto fullSelectorRow = bounds.removeFromTop(20);
    auto selectorRow = fullSelectorRow;
    auto extraArea = selectorRow.removeFromRight(juce::jmin(72, selectorRow.getWidth() / 3));
    selectorRow.removeFromRight(gap);
    waveSelector.setBounds(selectorRow);
    wtTableSelector.setBounds(selectorRow);
    fmRatioSelector.setBounds(selectorRow);
    syncSelector.setBounds(extraArea);
    wtWarpModeSelector.setBounds(extraArea);

    noiseTypeSelector.setBounds(fullSelectorRow);
    subShapeSelector.setBounds(fullSelectorRow);

    auto sampleRow = fullSelectorRow;
    sampleRevButton.setBounds(sampleRow.removeFromRight(22));
    sampleRow.removeFromRight(gap);
    sampleLoopButton.setBounds(sampleRow.removeFromRight(22));
    sampleRow.removeFromRight(gap);
    sampleLoadButton.setBounds(sampleRow.removeFromRight(36));
    sampleRow.removeFromRight(gap);
    sampleSelector.setBounds(sampleRow);

    bounds.removeFromTop(4);

    auto* currentOscTypeParam = apvts.getParameter(oscTypeParamID);
    const int currentType = currentOscTypeParam
        ? juce::roundToInt(currentOscTypeParam->convertFrom0to1(currentOscTypeParam->getValue()))
        : 1;
    const bool noiseMode = (currentType == 3);
    for (auto& area : groupAreas)
        area = {};
    oscStripArea = {};

    const auto placeDial = [](juce::Slider& slider, juce::Label& label, juce::Rectangle<int> cell, int maxDial)
    {
        // One line under the dial: the name, or the value while the knob is used
        constexpr int labelH = 15;
        const int dial = juce::jmax(26, juce::jmin(maxDial, juce::jmin(cell.getWidth() - 2, cell.getHeight() - labelH - 2)));
        const int topY = cell.getCentreY() - (dial + 2 + labelH) / 2;
        slider.setBounds(cell.getCentreX() - dial / 2, topY, dial, dial);
        label.setBounds(cell.getX(), topY + dial + 2, cell.getWidth(), labelH);
    };

    // Clear everything mode-specific; the visible ones are placed again below
    for (auto* c : std::initializer_list<juce::Component*> {
             &pwmSlider, &pwmLabel, &fmFreqSlider, &fmFreqLabel, &fmDepthSlider, &fmDepthLabel,
             &wtPosSlider, &wtPosLabel, &wtWarpSlider, &wtWarpLabel,
             &subDriveSlider, &subDriveLabel, &sampleStartSlider, &sampleStartLabel,
             &pitchSlider, &pitchLabel, &octaveDownButton, &octaveUpButton })
        c->setBounds({});

    constexpr int stripH = 10;       // the L..R unison strip right under the display
    constexpr int octaveRowH = 13;   // PITCH gives up a strip under its dial to the two octave buttons
    constexpr int rowGap = 3;
    const bool tall = bounds.getHeight() >= 190;
    // Every oscillator mode shares the same preview height: the tall layout has two knob rows, and
    // the mode's own knobs join the unison row instead of opening a third one
    constexpr int knobRowH = 54;
    const int tallRowsH = stripH + 2 + 4 + knobRowH * 2 + octaveRowH + rowGap;
    const int unifiedGraphH = tall
        ? juce::jmax(40, bounds.getHeight() - tallRowsH)
        : juce::jlimit(30, 72, bounds.getHeight() - 112 - stripH - 2);

    if (noiseMode)
    {
        // PITCH (with -12/+12 octave buttons for clocked/tonal noises), LEVEL, and SPREAD
        oscGraphArea = bounds.removeFromTop(unifiedGraphH);
        bounds.removeFromTop(4);
        const int colW = bounds.getWidth() / 3;
        const int knobRowH = juce::jmin(bounds.getHeight(), tall ? 96 : bounds.getHeight());
        auto knobRow = bounds.withSizeKeepingCentre(bounds.getWidth(), knobRowH);
        auto pitchCell  = knobRow.removeFromLeft(colW);
        auto levelCell  = knobRow.removeFromLeft(colW);
        auto spreadCell = knobRow;
        placeDial(pitchSlider, pitchLabel, pitchCell.withTrimmedBottom(octaveRowH), 46);
        constexpr int octW = 19;
        const int octY = pitchLabel.getBottom() + 1;
        octaveDownButton.setBounds(pitchCell.getCentreX() - octW - 1, octY, octW, octaveRowH - 1);
        octaveUpButton.setBounds(pitchCell.getCentreX() + 1, octY, octW, octaveRowH - 1);
        placeDial(levelSlider, levelLabel, levelCell.withTrimmedBottom(octaveRowH), 46);
        placeDial(stereoWidthSlider, stereoWidthLabel, spreadCell.withTrimmedBottom(octaveRowH), 46);
        updateOscGraph();
        return;
    }

    using Control = std::pair<juce::Slider*, juce::Label*>;
    std::vector<Control> extras;   // the mode's own knobs: WT POS/WARP, FM FRQ/AMT, PWM, SUB DRIVE, SAMPLE START
    if (wtPosSlider.isVisible())
    {
        extras.push_back({ &wtPosSlider, &wtPosLabel });
        extras.push_back({ &wtWarpSlider, &wtWarpLabel });
    }
    else if (fmDepthSlider.isVisible())
    {
        if (fmFreqSlider.isVisible())   // hidden in ratio mode: the modulator follows the note
            extras.push_back({ &fmFreqSlider, &fmFreqLabel });
        extras.push_back({ &fmDepthSlider, &fmDepthLabel });
    }
    else if (pwmSlider.isVisible())
    {
        extras.push_back({ &pwmSlider, &pwmLabel });
    }
    else if (subDriveSlider.isVisible())
    {
        extras.push_back({ &subDriveSlider, &subDriveLabel });
    }
    else if (sampleStartSlider.isVisible())
    {
        extras.push_back({ &sampleStartSlider, &sampleStartLabel });
    }

    if (! tall)
    {
        // Compact layout: display, strip, then two rows on one column grid. PITCH and FINE always
        // share the first column, so they stay put when the mode changes; the mode's own knobs sit
        // between LEVEL and PHASE.
        oscGraphArea = bounds.removeFromTop(unifiedGraphH);
        bounds.removeFromTop(2);
        oscStripArea = bounds.removeFromTop(stripH);
        bounds.removeFromTop(4);

        std::vector<Control> topRow { { &pitchSlider, &pitchLabel }, { &levelSlider, &levelLabel } };
        topRow.insert(topRow.end(), extras.begin(), extras.end());
        topRow.push_back({ &phaseSlider, &phaseLabel });
        topRow.push_back({ &phaseRandomSlider, &phaseRandomLabel });

        const std::vector<Control> bottomRow { { &fineTuneSlider, &fineTuneLabel }, { &unisonVoicesSlider, &unisonVoicesLabel },
                                               { &unisonDetuneSlider, &unisonDetuneLabel }, { &stereoWidthSlider, &stereoWidthLabel } };

        const int columns = (int) juce::jmax(topRow.size(), bottomRow.size());
        const int rowH = bounds.getHeight() / 2;
        const auto cellAt = [&](int row, int col)
        {
            const int x0 = bounds.getX() + (bounds.getWidth() * col) / columns;
            const int x1 = bounds.getX() + (bounds.getWidth() * (col + 1)) / columns;
            return juce::Rectangle<int>(x0, bounds.getY() + row * rowH, x1 - x0, rowH).reduced(1, 0);
        };

        for (int col = 0; col < (int) topRow.size(); ++col)
            placeDial(*topRow[(size_t) col].first, *topRow[(size_t) col].second,
                      col == 0 ? cellAt(0, col).withTrimmedBottom(octaveRowH) : cellAt(0, col), 34);
        for (int col = 0; col < (int) bottomRow.size(); ++col)
            placeDial(*bottomRow[(size_t) col].first, *bottomRow[(size_t) col].second, cellAt(1, col), 34);

        // Octave steps: minus and plus side by side right under PITCH
        const auto pitchCell = cellAt(0, 0);
        constexpr int octW = 17;
        const int y = pitchLabel.getBottom() + 1;
        octaveDownButton.setBounds(pitchCell.getCentreX() - octW - 1, y, octW, octaveRowH - 1);
        octaveUpButton.setBounds(pitchCell.getCentreX() + 1, y, octW, octaveRowH - 1);

        updateOscGraph();
        return;
    }

    // Tall layout: the same preview height in every oscillator mode, then two knob rows
    const int rowH = knobRowH;

    oscGraphArea = bounds.removeFromTop(unifiedGraphH);
    bounds.removeFromTop(2);
    oscStripArea = bounds.removeFromTop(stripH);
    bounds.removeFromTop(4);

    constexpr int maxDial = 44;
    const auto unisonRow = bounds.removeFromTop(rowH);
    bounds.removeFromTop(rowGap);
    const auto mainRow = bounds.removeFromTop(rowH + octaveRowH);

    // Unison row: UNISON, DETUNE, SPREAD, then the mode's own knobs. Alone, the three unison knobs
    // sit centred in cells no wider than a main-row column pair; with mode knobs the row is divided evenly.
    {
        const int cells = 3 + (int) extras.size();
        const int cellW = extras.empty() ? juce::jmin(unisonRow.getWidth() / 3, 72) : unisonRow.getWidth() / cells;
        auto group = unisonRow.withSizeKeepingCentre(cellW * cells, unisonRow.getHeight());
        groupAreas[0] = group.withWidth(cellW * 3);
        placeDial(unisonVoicesSlider, unisonVoicesLabel, group.removeFromLeft(cellW), maxDial);
        placeDial(unisonDetuneSlider, unisonDetuneLabel, group.removeFromLeft(cellW), maxDial);
        placeDial(stereoWidthSlider, stereoWidthLabel, group.removeFromLeft(cellW), maxDial);
        if (! extras.empty())
        {
            groupAreas[3] = group;
            for (const auto& control : extras)
                placeDial(*control.first, *control.second, group.removeFromLeft(cellW), maxDial);
        }
    }

    // Main row: pitch group (PITCH + octave steps, FINE) and level group (LEVEL, PHASE, RAND)
    {
        const std::array<Control, 5> cells { { { &pitchSlider, &pitchLabel }, { &fineTuneSlider, &fineTuneLabel },
                                               { &levelSlider, &levelLabel }, { &phaseSlider, &phaseLabel },
                                               { &phaseRandomSlider, &phaseRandomLabel } } };
        const auto cellAt = [&](int col)
        {
            const int x0 = mainRow.getX() + (mainRow.getWidth() * col) / 5;
            const int x1 = mainRow.getX() + (mainRow.getWidth() * (col + 1)) / 5;
            return juce::Rectangle<int>(x0, mainRow.getY(), x1 - x0, mainRow.getHeight()).reduced(1, 0);
        };
        for (int col = 0; col < 5; ++col)
            placeDial(*cells[(size_t) col].first, *cells[(size_t) col].second,
                      cellAt(col).withTrimmedBottom(octaveRowH), maxDial);

        groupAreas[1] = cellAt(0).getUnion(cellAt(1));
        groupAreas[2] = cellAt(2).getUnion(cellAt(4));

        constexpr int octW = 19;
        const auto pitchCell = cellAt(0);
        const int y = pitchLabel.getBottom() + 1;
        octaveDownButton.setBounds(pitchCell.getCentreX() - octW - 1, y, octW, octaveRowH - 1);
        octaveUpButton.setBounds(pitchCell.getCentreX() + 1, y, octW, octaveRowH - 1);
    }

    updateOscGraph();
}

void OscComponent::updateControlsVisibility()
{
    auto* currentOscTypeParam = apvts.getParameter(oscTypeParamID);
    if (currentOscTypeParam == nullptr)
        return;

    const int currentType = juce::roundToInt(currentOscTypeParam->convertFrom0to1(currentOscTypeParam->getValue()));
    const bool isAnalog    = (currentType == 1);
    const bool isFM        = (currentType == 2);
    const bool isNoise     = (currentType == 3);
    const bool isWavetable = (currentType == 4);
    const bool isSub       = (currentType == 5);
    const bool isSample    = (currentType == 6);

    bool isPWMWave = false;
    if (auto* waveTypeParam = dynamic_cast<juce::AudioParameterChoice*>(apvts.getParameter(waveParamID)))
        isPWMWave = (waveTypeParam->getIndex() == 3);

    waveSelector.setVisible(isAnalog);
    wtTableSelector.setVisible(isWavetable);
    wtWarpModeSelector.setVisible(isWavetable);
    wtPosSlider.setVisible(isWavetable);
    wtPosLabel.setVisible(isWavetable);
    wtWarpSlider.setVisible(isWavetable);
    wtWarpLabel.setVisible(isWavetable);

    noiseTypeSelector.setVisible(isNoise);
    subShapeSelector.setVisible(isSub);
    subDriveSlider.setVisible(isSub);
    subDriveLabel.setVisible(isSub);

    sampleSelector.setVisible(isSample);
    sampleLoadButton.setVisible(isSample);
    sampleLoopButton.setVisible(isSample);
    sampleRevButton.setVisible(isSample);
    sampleStartSlider.setVisible(isSample);
    sampleStartLabel.setVisible(isSample);

    const bool fmFixed = fmRatioSelector.getSelectedItemIndex() <= 0;
    fmRatioSelector.setVisible(isFM);
    fmFreqSlider.setVisible(isFM && fmFixed);
    fmFreqLabel.setVisible(isFM && fmFixed);
    fmDepthSlider.setVisible(isFM);
    fmDepthLabel.setVisible(isFM);

    const bool showPWM = isAnalog && isPWMWave;
    pwmSlider.setVisible(showPWM);
    pwmLabel.setVisible(showPWM);

    levelSlider.setVisible(true);
    levelLabel.setVisible(true);
    stereoWidthSlider.setVisible(true);
    stereoWidthLabel.setVisible(true);

    pitchSlider.setVisible(true);
    pitchLabel.setVisible(true);
    octaveDownButton.setVisible(true);
    octaveUpButton.setVisible(true);
    fineTuneSlider.setVisible(! isNoise);
    fineTuneLabel.setVisible(! isNoise);
    phaseSlider.setVisible(! isNoise);
    phaseLabel.setVisible(! isNoise);
    phaseRandomSlider.setVisible(! isNoise);
    phaseRandomLabel.setVisible(! isNoise);
    unisonVoicesSlider.setVisible(! isNoise);
    unisonVoicesLabel.setVisible(! isNoise);
    unisonDetuneSlider.setVisible(! isNoise);
    unisonDetuneLabel.setVisible(! isNoise);
    syncSelector.setVisible(isAnalog);

    updateOscGraph();
    resized();
    updateUnisonView();
    repaint();
}

void OscComponent::updateOscGraph()
{
    oscPath.clear();
    oscPathChunks.clear();
    oscPathWidth = 0.0f;
    if (oscGraphArea.isEmpty())
        return;

    auto* currentOscTypeParam = apvts.getParameter(oscTypeParamID);
    const int currentType = currentOscTypeParam
        ? juce::roundToInt(currentOscTypeParam->convertFrom0to1(currentOscTypeParam->getValue()))
        : 1;

    if (currentType == 4 || currentType == 6)
    {
        repaint(oscGraphArea);
        return;
    }

    const int waveIdx = juce::jmax(0, waveSelector.getSelectedId() - 1);
    const int noiseIdx = juce::jlimit(0, 9, noiseTypeSelector.getSelectedItemIndex());
    const int subIdx = juce::jlimit(0, 7, subShapeSelector.getSelectedItemIndex());
    const float subDrive = (float) subDriveSlider.getValue();
    const float pwm = (float) pwmSlider.getValue();
    const float fmF = (float) fmFreqSlider.getValue();
    const float fmD = (float) fmDepthSlider.getValue();
    const float phaseOffset = juce::degreesToRadians((float) phaseSlider.getValue());
    static constexpr std::array<float, 6> syncRatios { 1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f };
    const int syncIndex = juce::jlimit(0, (int) syncRatios.size() - 1, syncSelector.getSelectedItemIndex());
    const float previewSyncRatio = syncRatios[(size_t) syncIndex];

    auto area = oscGraphArea.toFloat().reduced(4.0f, 6.0f);
    const int samples = juce::jmax(128, (int) area.getWidth());
    constexpr float twoPi = juce::MathConstants<float>::twoPi;

    auto val = [&](float normalisedTime, float phase)
    {
        if (currentType == 3)
        {
            // Distinct visual signatures for each of the 10 Noise types
            const float white = std::sin(phase * 17.3f) * std::cos(phase * 41.7f) + 0.45f * std::sin(phase * 73.1f);
            switch (noiseIdx)
            {
                case 0: // White
                    return juce::jlimit(-0.88f, 0.88f, white * 0.72f);
                case 1: // Pink
                    return juce::jlimit(-0.85f, 0.85f, 0.48f * std::sin(phase * 5.2f) + 0.32f * std::cos(phase * 13.7f) + 0.24f * white);
                case 2: // Brown
                    return juce::jlimit(-0.85f, 0.85f, 0.62f * std::sin(phase * 1.8f + 0.4f) + 0.25f * std::cos(phase * 4.1f));
                case 3: // Violet (high-frequency edge)
                    return juce::jlimit(-0.90f, 0.90f, ((int) std::floor(normalisedTime * 96.0f) % 2 == 0 ? 1.0f : -1.0f) * (0.32f + 0.55f * std::abs(white)));
                case 4: // Tape Hiss
                    return juce::jlimit(-0.85f, 0.85f, 0.18f * std::sin(phase * 2.0f) + 0.52f * std::sin(phase * 31.4f) * std::cos(phase * 19.1f));
                case 5: // Vinyl Crackle (low bed + sharp dust ticks)
                {
                    const float tickA = std::exp(-std::pow((normalisedTime - 0.18f) * 55.0f, 2.0f)) * 0.88f;
                    const float tickB = -std::exp(-std::pow((normalisedTime - 0.54f) * 65.0f, 2.0f)) * 0.82f;
                    const float tickC = std::exp(-std::pow((normalisedTime - 0.81f) * 50.0f, 2.0f)) * 0.75f;
                    return juce::jlimit(-0.90f, 0.90f, 0.14f * white + tickA + tickB + tickC);
                }
                case 6: // Digital LFSR (stepped 1-bit chiptune)
                {
                    const int step = (int) std::floor(normalisedTime * 28.0f);
                    const uint32_t hash = (uint32_t) ((step * 2654435761u) ^ (step << 7));
                    return (hash & 1u) ? 0.68f : -0.68f;
                }
                case 7: // Sample & Hold (stepped random voltage)
                {
                    const int step = (int) std::floor(normalisedTime * 16.0f);
                    const float held = std::sin((float) step * 2.399f) * std::cos((float) step * 1.17f);
                    return juce::jlimit(-0.85f, 0.85f, held * 0.88f);
                }
                case 8: // Metallic (inharmonic ring)
                    return juce::jlimit(-0.88f, 0.88f,
                        0.32f * std::sin(phase * 7.0f) + 0.28f * std::sin(phase * 11.4f)
                        + 0.24f * std::sin(phase * 17.9f) + 0.20f * std::sin(phase * 23.3f));
                case 9: // Wind / Air (slow formant swell)
                    return juce::jlimit(-0.85f, 0.85f,
                        (0.35f + 0.50f * std::sin(normalisedTime * juce::MathConstants<float>::pi))
                        * (0.55f * std::sin(phase * 9.0f) + 0.35f * std::cos(phase * 14.3f)));
                default:
                    return juce::jlimit(-0.85f, 0.85f, white * 0.7f);
            }
        }
        if (currentType == 5)
        {
            const float ph = phase + phaseOffset;
            const float pNorm = std::fmod(ph, twoPi) / twoPi;
            float s = 0.0f;
            switch (subIdx)
            {
                case 0: s = std::sin(ph); break;
                case 1: s = 0.55f * (4.0f * std::abs(pNorm - 0.5f) - 1.0f) + 0.45f * std::sin(ph); break;
                case 2: s = std::tanh(3.2f * std::sin(ph)); break;
                case 3: s = std::tanh(2.4f * std::sin(ph) + 0.35f * std::sin(2.0f * ph)); break;
                case 4: s = 0.70f * std::sin(ph) + 0.36f * std::sin(2.0f * ph); break;
                case 5: s = 0.68f * std::sin(ph) + 0.38f * std::sin(1.5f * ph); break;
                case 6: s = 0.52f * std::sin(ph) + 0.48f * (2.0f * pNorm - 1.0f); break;
                case 7: s = std::sin(ph + 1.8f * std::exp(-normalisedTime * 4.0f)); break;
                default: s = std::sin(ph); break;
            }
            if (subDrive > 0.001f)
            {
                const float g = 1.0f + subDrive * 4.5f;
                s = std::tanh(s * g) / std::tanh(g);
            }
            return juce::jlimit(-0.96f, 0.96f, s);
        }
        if (currentType == 2)
        {
            constexpr float previewCarrierHz = 110.0f;
            constexpr float previewCycles = 3.0f;
            const float timeSeconds = normalisedTime * previewCycles / previewCarrierHz;
            float fmPhaseOffset = 0.0f;
            if (fmF > 0.0001f)
                fmPhaseOffset = (fmD / fmF) * (1.0f - std::cos(twoPi * fmF * timeSeconds));
            return std::sin(twoPi * previewCarrierHz * timeSeconds + fmPhaseOffset);
        }
        phase = phase * previewSyncRatio + phaseOffset;
        if (waveIdx == 0)
            return std::sin(phase);
        if (waveIdx == 1)
            return juce::jmap(std::fmod(phase, twoPi) / twoPi, 0.0f, 1.0f, -1.0f, 1.0f);
        if (waveIdx == 2)
            return std::sin(phase) >= 0.0f ? 1.0f : -1.0f;
        if (waveIdx == 4)
            return 4.0f * std::abs(std::fmod(phase, twoPi) / twoPi - 0.5f) - 1.0f;
        const float duty = juce::jmap(pwm, 0.01f, 0.99f, 0.05f, 0.95f);
        return (std::fmod(phase, twoPi) / twoPi) < duty ? 1.0f : -1.0f;
    };

    const float yC = area.getCentreY();
    const float yS = area.getHeight() * 0.44f;
    const float x0 = area.getX();
    const float w = area.getWidth();

    constexpr int maxChunkSegments = 8;
    juce::Path currentChunk;
    int chunkSegs = 0;

    for (int i = 0; i < samples; ++i)
    {
        const float t = (float) i / (float) (samples - 1);
        const float ph = t * twoPi;
        const float y = yC - yS * val(t, ph);
        const float x = x0 + t * w;
        if (i == 0)
        {
            oscPath.startNewSubPath(x, y);
            currentChunk.startNewSubPath(x, y);
        }
        else
        {
            oscPath.lineTo(x, y);
            currentChunk.lineTo(x, y);
            if (++chunkSegs >= maxChunkSegments)
            {
                oscPathChunks.push_back(std::move(currentChunk));
                currentChunk = {};
                currentChunk.startNewSubPath(x, y);
                chunkSegs = 0;
            }
        }
    }
    if (chunkSegs > 0)
        oscPathChunks.push_back(std::move(currentChunk));
    oscPathWidth = w;

    repaint(oscGraphArea);
}

void OscComponent::setupSliderWithLabel(juce::Slider& slider,
                                        juce::Label& label,
                                        juce::AudioProcessorValueTreeState& apvts,
                                        juce::String paramId,
                                        std::unique_ptr<SliderAttachment>& attachment,
                                        const juce::String& labelString, const char* help)
{
    slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    slider.setScrollWheelEnabled(true);
    slider.setName(componentName + " " + labelString);
    slider.setTitle(componentName + " " + labelString);
    slider.setTooltip(help);
    label.setTitle(slider.getTitle());
    label.setTooltip(help);
    slider.setDescription(paramId);
    addAndMakeVisible(slider);

    auto* param = apvts.getParameter(paramId);
    if (param != nullptr)
        attachment = std::make_unique<SliderAttachment>(apvts, paramId, slider);

    juce::String textToDisplay = labelString.isNotEmpty() ? labelString : paramId;

    label.setColour(juce::Label::textColourId, SynthUi::textMuted);
    label.setFont(juce::FontOptions(15.0f));
    label.setMinimumHorizontalScale(0.55f);
    label.setJustificationType(juce::Justification::centred);
    label.getProperties().set("stackedReadout", true);
    addAndMakeVisible(label);

    updateSliderReadout(slider, label, textToDisplay);
    auto* sliderPtr = &slider;
    auto* labelPtr = &label;
    slider.onValueChange = [this, sliderPtr, labelPtr, textToDisplay]()
    {
        updateSliderReadout(*sliderPtr, *labelPtr, textToDisplay);
    };
}

void OscComponent::updateSliderReadout(juce::Slider& slider, juce::Label& label, const juce::String& labelString)
{
    label.setText(formatSliderReadout(labelString, slider.getValue()), juce::dontSendNotification);
}

void OscComponent::changePitchBySemitones(float semitones)
{
    if (pitchParam == nullptr)
        return;

    const auto& range = pitchParam->getNormalisableRange();
    const auto currentValue = pitchParam->convertFrom0to1(pitchParam->getValue());
    const auto targetValue = range.snapToLegalValue(
        juce::jlimit(range.start, range.end, currentValue + semitones));

    if (targetValue == currentValue)
        return;

    pitchParam->beginChangeGesture();
    pitchParam->setValueNotifyingHost(pitchParam->convertTo0to1(targetValue));
    pitchParam->endChangeGesture();
}

juce::String OscComponent::formatSliderReadout(const juce::String& labelString, double value)
{
    const auto signedString = [](double v, int decimals)
    {
        if (std::abs(v) < 0.0005)
            v = 0.0;
        return juce::String(v >= 0.0 ? "+" : "") + juce::String(v, decimals);
    };
    const auto stacked = [](const juce::String& valueText, const juce::String& name)
    {
        return valueText + "\n" + name;
    };

    if (labelString == "PITCH")  return stacked(signedString(std::round(value), 0) + "st", "PITCH");
    if (labelString == "FINE")   return stacked(signedString(std::round(value * 100.0), 0) + "ct", "FINE");
    if (labelString == "SPREAD") return stacked(juce::String(juce::roundToInt(value * 100.0)) + "%", "SPREAD");
    if (labelString == "LEVEL")  return stacked(juce::String(juce::roundToInt(value * 100.0)) + "%", "LEVEL");
    if (labelString == "WT POS") return stacked(juce::String(juce::roundToInt(value * 100.0)) + "%", "WT POS");
    if (labelString == "WARP")   return stacked(juce::String(juce::roundToInt(value * 100.0)) + "%", "WARP");
    if (labelString == "DRIVE")  return stacked(juce::String(juce::roundToInt(value * 100.0)) + "%", "DRIVE");
    if (labelString == "START")  return stacked(juce::String(juce::roundToInt(value * 100.0)) + "%", "START");
    if (labelString == "PHASE")  return stacked(juce::String(juce::roundToInt(value)) + juce::String::fromUTF8("°"), "PHASE");
    if (labelString == "RAND")   return stacked(juce::String(juce::roundToInt(value * 100.0)) + "%", "RAND");
    if (labelString == "UNISON") return stacked(juce::String(OscData::unisonVoicesForChoice(juce::roundToInt(value))) + "V", "UNISON");
    if (labelString == "DETUNE") return stacked(juce::String(value, value >= 10.0 ? 0 : 1) + "ct", "DETUNE");
    if (labelString == "PWM")
        return stacked(juce::String(juce::roundToInt(juce::jmap(value, 0.01, 0.99, 0.05, 0.95) * 100.0)) + "%", "PWM");
    if (labelString == "FM FRQ") return stacked(juce::String(value, value >= 100.0 ? 0 : 1) + "Hz", "FM FRQ");
    if (labelString == "FM AMT") return stacked(juce::String(value, 0) + "Hz", "FM AMT");

    return stacked(juce::String(value, 2), labelString);
}
