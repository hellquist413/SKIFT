#include "PluginProcessor.h"
#include "UI/UiFrameRate.h"
#include "PluginEditor.h"
#include "Data/Microtuning.h"
#include "UI/Theme.h"
#include "UI/SeasonalDecor.h"
#include <cmath>

namespace
{
juce::Font fitFontToWidth(juce::Font font,
                          const juce::String& text,
                          float availableWidth)
{
    const float textWidth = juce::GlyphArrangement::getStringWidth(font, text);
    if (textWidth > availableWidth && availableWidth > 0.0f)
        font.setHorizontalScale(font.getHorizontalScale()
                                * juce::jlimit(0.1f, 1.0f, availableWidth / textWidth));
    return font;
}

juce::Colour modulationSourceColour(int source)
{
    using Source = ModulationMatrix::Source;
    switch ((Source) source)
    {
    case Source::lfo1:            return SynthUi::accent;
    case Source::lfo2:            return SynthUi::amber;
    case Source::stepLfo:         return SynthUi::emerald;
    case Source::modEnvelope:     return SynthUi::violet;
    case Source::modEnvelope2:    return juce::Colour(0xff2ce6c8);
    case Source::modEnvelope3:    return juce::Colour(0xffff66c4);
    case Source::ampEnvelope:     return juce::Colour(0xffffd166);
    case Source::filterEnvelope:  return SynthUi::coral;
    case Source::filterEnvelope2: return juce::Colour(0xffff8a4c);
    case Source::velocity:        return juce::Colour(0xff8be84a);
    case Source::modWheel:        return juce::Colour(0xff52b2ff);
    case Source::pitchBend:       return juce::Colour(0xffff5577);
    case Source::aftertouch:      return juce::Colour(0xffc792ea);
    case Source::keyTrack:        return juce::Colour(0xff64dfdf);
    case Source::random:          return juce::Colour(0xfff4a261);
    case Source::macro1:          return juce::Colour(0xff38bdf8);
    case Source::macro2:          return juce::Colour(0xffc084fc);
    case Source::macro3:          return juce::Colour(0xfffacc15);
    case Source::macro4:          return juce::Colour(0xff34d399);
    default:                      return SynthUi::textMuted;
    }
}

juce::Colour distinctRingColour(int source, const std::vector<juce::Colour>& usedOnKnob)
{
    static constexpr std::array<juce::uint32, 8> kDistinctPalette {{
        0xff2ee6ff, // Vivid Cyan
        0xffffbe2e, // Vivid Gold
        0xffff4fd8, // Hot Magenta
        0xff7cff4f, // Electric Lime
        0xffff5a4f, // Bright Coral
        0xff9d6bff, // Electric Violet
        0xff2effb2, // Neon Mint
        0xff4da6ff  // Vivid Sky
    }};

    const auto hueDistance = [](juce::Colour a, juce::Colour b) noexcept -> float
    {
        const float diff = std::abs(a.getHue() - b.getHue());
        return juce::jmin(diff, 1.0f - diff);
    };

    const auto minDistanceToUsed = [&](juce::Colour candidate) noexcept -> float
    {
        float best = 1.0f;
        for (const auto& u : usedOnKnob)
            best = juce::jmin(best, hueDistance(candidate, u));
        return best;
    };

    const auto base = modulationSourceColour(source);
    if (usedOnKnob.empty() || minDistanceToUsed(base) >= 0.085f)
        return base;

    // Pick the palette colour maximally separated in hue from all earlier rings on this knob
    juce::Colour bestCol = base;
    float bestDist = minDistanceToUsed(base);
    for (const auto argb : kDistinctPalette)
    {
        const juce::Colour c(argb);
        const float d = minDistanceToUsed(c);
        if (d > bestDist)
        {
            bestDist = d;
            bestCol = c;
        }
    }
    return bestCol;
}

juce::String shortModSourceName(int source)
{
    using Source = ModulationMatrix::Source;
    switch ((Source) source)
    {
    case Source::lfo1:            return "LFO 1";
    case Source::lfo2:            return "LFO 2";
    case Source::stepLfo:         return "STEP";
    case Source::modEnvelope:     return "MOD 1";
    case Source::modEnvelope2:    return "MOD 2";
    case Source::modEnvelope3:    return "MOD 3";
    case Source::ampEnvelope:     return "AMP";
    case Source::filterEnvelope:  return "FLT 1";
    case Source::filterEnvelope2: return "FLT 2";
    case Source::velocity:        return "VEL";
    case Source::modWheel:        return "MW";
    case Source::pitchBend:       return "PB";
    case Source::aftertouch:      return "AT";
    case Source::keyTrack:        return "KEY";
    case Source::random:          return "RND";
    case Source::macro1:          return "M1";
    case Source::macro2:          return "M2";
    case Source::macro3:          return "M3";
    case Source::macro4:          return "M4";
    default:                      return "MOD";
    }
}
}

//==============================================================================
class SkiftAudioProcessorEditor::ScaledUiComponent final : public juce::Component
{
public:
    explicit ScaledUiComponent(SkiftAudioProcessorEditor& editor)
        : owner(editor)
    {
        setOpaque(true);
    }

    void paint(juce::Graphics& g) override { owner.paintScaledUi(g); }
    void paintOverChildren(juce::Graphics& g) override
    {
        owner.paintBacklitRims(g);
        owner.paintModulationMappings(g);
    }

private:
    SkiftAudioProcessorEditor& owner;
};

class SkiftAudioProcessorEditor::BacklightOverlay final : public juce::Component
{
public:
    explicit BacklightOverlay(SkiftAudioProcessorEditor& editor)
        : owner(editor)
    {
        setOpaque(false);
        setInterceptsMouseClicks(false, false);
        setAccessible(false);
    }

    void paint(juce::Graphics& g) override
    {
        owner.paintSeasonalGround(g);
        owner.paintBacklight(g);
    }

private:
    SkiftAudioProcessorEditor& owner;
};

class SkiftAudioProcessorEditor::SeasonalOverlay final : public juce::Component
{
public:
    explicit SeasonalOverlay(SkiftAudioProcessorEditor& editor)
        : owner(editor)
    {
        setOpaque(false);
        setInterceptsMouseClicks(true, false);   // only on a gingerbread man (hitTest): everything else passes through
        setAccessible(false);
    }

    void paint(juce::Graphics& g) override { owner.paintSeasonalTop(g); }
    bool hitTest(int x, int y) override { return owner.gingerbreadAt({ (float) x, (float) y }) >= 0; }
    juce::MouseCursor getMouseCursor() override
    {
        return owner.draggedMan >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::PointingHandCursor;
    }
    void mouseDown(const juce::MouseEvent& e) override { owner.pickUpGingerbread(e.position); }
    void mouseDrag(const juce::MouseEvent& e) override { owner.dragGingerbread(e.position); }
    void mouseUp(const juce::MouseEvent& e) override { owner.dropGingerbread(e.position); }

private:
    SkiftAudioProcessorEditor& owner;
};

// Plays the opening of Jingle Bells (traditional) through the synth, as if it were played on the keyboard
class SkiftAudioProcessorEditor::JinglePlayer final : private juce::Timer
{
public:
    explicit JinglePlayer(juce::MidiKeyboardState& state) : keys(state) {}
    ~JinglePlayer() override { stop(); }

    void play()
    {
        stop();
        step = 0;
        nextAt = juce::Time::getMillisecondCounterHiRes();
        startTimer(5);
    }

    void stop()
    {
        stopTimer();
        release();
    }

private:
    struct Note { int key; double beats; };
    static constexpr Note tune[] { { 64, 1 }, { 64, 1 }, { 64, 2 }, { 64, 1 }, { 64, 1 }, { 64, 2 },
                                   { 64, 1 }, { 67, 1 }, { 60, 1.5 }, { 62, 0.5 }, { 64, 4 } };
    static constexpr double beatMs = 210.0;

    void release()
    {
        if (sounding >= 0)
            keys.noteOff(1, sounding, 0.0f);
        sounding = -1;
    }

    void timerCallback() override
    {
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (sounding >= 0 && now >= offAt)
            release();
        if (now < nextAt)
            return;
        if (step >= (int) std::size(tune))
        {
            stop();
            return;
        }
        release();
        const auto& note = tune[(size_t) step++];
        keys.noteOn(1, note.key, 0.8f);
        sounding = note.key;
        offAt = now + note.beats * beatMs * 0.85;
        nextAt = now + note.beats * beatMs;
    }

    juce::MidiKeyboardState& keys;
    int step { 0 }, sounding { -1 };
    double nextAt { 0.0 }, offAt { 0.0 };
};

//==============================================================================
juce::Rectangle<float> SkiftAudioProcessorEditor::WheelControl::trackBounds() const noexcept
{
    auto b = getLocalBounds().toFloat().reduced(2.0f, 1.0f);
    return b.withTrimmedBottom(12.0f);
}

void SkiftAudioProcessorEditor::WheelControl::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    const auto track = trackBounds();
    const float norm = bipolar ? (value * 0.5f + 0.5f) : value; // 0 = bottom, 1 = top

    // Recessed hardware wheel housing
    g.setColour(SynthUi::displayBg);
    g.fillRoundedRectangle(track, 3.5f);
    g.setColour((dragging || isMouseOver()) ? accent.withAlpha(0.75f) : SynthUi::edge.withAlpha(0.85f));
    g.drawRoundedRectangle(track.reduced(0.5f), 3.5f, 1.0f);

    // Cylindrical barrel shading inside the slot
    auto barrel = track.reduced(2.5f, 2.5f);
    juce::ColourGradient barrelGrad(
        SynthUi::panel.darker(0.35f), barrel.getX(), barrel.getY(),
        SynthUi::panel.darker(0.35f), barrel.getX(), barrel.getBottom(), false);
    barrelGrad.addColour(0.5, SynthUi::panelRaised.brighter(SynthUi::isLightTheme ? 0.04f : 0.14f));
    g.setGradientFill(barrelGrad);
    g.fillRoundedRectangle(barrel, 2.0f);

    // Centre detent mark for bipolar Pitch Bend
    if (bipolar)
    {
        g.setColour(SynthUi::edgeBright.withAlpha(0.65f));
        g.drawHorizontalLine(juce::roundToInt(barrel.getCentreY()), barrel.getX() - 1.5f, barrel.getRight() + 1.5f);
    }

    // Active fill bar from rest point (centre for PB, bottom for MW)
    const float thumbY = juce::jmap(norm, 0.0f, 1.0f, barrel.getBottom() - 4.0f, barrel.getY() + 4.0f);
    const float restY  = bipolar ? barrel.getCentreY() : barrel.getBottom();
    const float fillTop = juce::jmin(thumbY, restY);
    const float fillBot = juce::jmax(thumbY, restY);
    if (fillBot - fillTop > 1.0f)
    {
        g.setColour(accent.withAlpha(0.32f));
        g.fillRoundedRectangle(barrel.getX() + 1.0f, fillTop, barrel.getWidth() - 2.0f, fillBot - fillTop, 1.5f);
    }

    // Tactile grip grooves moving with wheel position
    g.setColour(SynthUi::textMuted.withAlpha(0.30f));
    for (int i = -2; i <= 2; ++i)
    {
        const float gy = thumbY + (float) i * 4.5f;
        if (gy > barrel.getY() + 2.0f && gy < barrel.getBottom() - 2.0f)
            g.drawHorizontalLine(juce::roundToInt(gy), barrel.getX() + 3.0f, barrel.getRight() - 3.0f);
    }

    // Glowing indicator ridge on the wheel
    const auto ridge = juce::Rectangle<float>(barrel.getX() + 1.0f, thumbY - 2.0f, barrel.getWidth() - 2.0f, 4.0f);
    g.setColour(dragging ? accent.brighter(0.35f) : accent);
    g.fillRoundedRectangle(ridge, 1.5f);

    // Bottom label ("PB" / "MW")
    const auto labelRect = bounds.withTop(track.getBottom() + 1.0f);
    g.setFont(juce::FontOptions(12.5f).withStyle("Bold"));
    g.setColour(dragging ? accent : SynthUi::textMuted);
    g.drawText(label, labelRect, juce::Justification::centred, false);
}

void SkiftAudioProcessorEditor::WheelControl::updateFromY(float y)
{
    const auto barrel = trackBounds().reduced(2.5f, 2.5f);
    const float norm = juce::jlimit(0.0f, 1.0f,
        juce::jmap(y, barrel.getBottom() - 4.0f, barrel.getY() + 4.0f, 0.0f, 1.0f));
    const float nextVal = bipolar ? (norm * 2.0f - 1.0f) : norm;
    if (std::abs(nextVal - value) > 1.0e-4f)
    {
        value = nextVal;
        if (onValueChanged)
            onValueChanged(value);
        repaint();
    }
}

void SkiftAudioProcessorEditor::WheelControl::mouseDown(const juce::MouseEvent& e)
{
    if (e.mods.isPopupMenu() || e.mods.isRightButtonDown())
    {
        if (onMapRequested)
            onMapRequested();
        return;
    }
    dragging = true;
    updateFromY((float) e.y);
    repaint();
}

void SkiftAudioProcessorEditor::WheelControl::mouseDrag(const juce::MouseEvent& e)
{
    if (dragging)
        updateFromY((float) e.y);
}

void SkiftAudioProcessorEditor::WheelControl::mouseUp(const juce::MouseEvent&)
{
    if (! dragging)
        return;
    dragging = false;
    if (springReturn && std::abs(value) > 1.0e-4f)
    {
        value = 0.0f;
        if (onValueChanged)
            onValueChanged(0.0f);
    }
    repaint();
}

void SkiftAudioProcessorEditor::WheelControl::mouseDoubleClick(const juce::MouseEvent&)
{
    value = 0.0f;
    if (onValueChanged)
        onValueChanged(0.0f);
    repaint();
}

void SkiftAudioProcessorEditor::WheelControl::mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails& wheel)
{
    if (springReturn)
        return;
    const float nextVal = juce::jlimit(0.0f, 1.0f, value + wheel.deltaY * 0.25f);
    if (std::abs(nextVal - value) > 1.0e-4f)
    {
        value = nextVal;
        if (onValueChanged)
            onValueChanged(value);
        repaint();
    }
}

class SkiftAudioProcessorEditor::RingOverlay final : public juce::Component
{
public:
    explicit RingOverlay(SkiftAudioProcessorEditor& editor)
        : owner(editor)
    {
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
        setAlwaysOnTop(true);
    }

    bool hitTest(int x, int y) override
    {
        return ! owner.isMappingActive()
            && owner.findMappingRingAt({ (float) x, (float) y }).slider != nullptr;
    }

private:
    SkiftAudioProcessorEditor& owner;
};

// Each route's UNI / BI switch sits just left of the route's amount knob and shows whenever the knob does,
// so the matrix layout places it without knowing about it
struct SkiftAudioProcessorEditor::PolarityButtonFollower final : private juce::ComponentListener
{
    explicit PolarityButtonFollower(SkiftAudioProcessorEditor& editor) : owner(editor)
    {
        for (auto& control : owner.matrixAmountControls)
            control.slider.addComponentListener(this);
        for (int route = 0; route < ModulationMatrix::routeCount; ++route)
            place(route);
    }

    ~PolarityButtonFollower() override
    {
        for (auto& control : owner.matrixAmountControls)
            control.slider.removeComponentListener(this);
    }

private:
    void place(int route)
    {
        const auto& slider = owner.matrixAmountControls[(size_t) route].slider;
        auto& button = owner.matrixPolarityButtons[(size_t) route];
        button.setBounds(juce::Rectangle<int>(26, 16).withCentre({ slider.getX() - 15, slider.getBounds().getCentreY() }));
        button.setVisible(slider.isVisible() && ! slider.getBounds().isEmpty());
    }

    void placeFor(juce::Component& component)
    {
        for (int route = 0; route < ModulationMatrix::routeCount; ++route)
            if (&component == &owner.matrixAmountControls[(size_t) route].slider)
                place(route);
    }

    void componentMovedOrResized(juce::Component& component, bool, bool) override { placeFor(component); }
    void componentVisibilityChanged(juce::Component& component) override { placeFor(component); }

    SkiftAudioProcessorEditor& owner;
};

class SkiftAudioProcessorEditor::ModulationMappingRepaintTimer final : private juce::Timer
{
public:
    explicit ModulationMappingRepaintTimer(SkiftAudioProcessorEditor& editor)
        : owner(editor)
    {
        startTimerHz(30);
    }

    ~ModulationMappingRepaintTimer() override { stopTimer(); }

private:
    void timerCallback() override
    {
        if (owner.lastAppliedThemeVersion != SynthUi::themeVersion)
            owner.applyTheme();

        // Smooth output meters
        const float rawL = owner.audioProcessor.getOutputMeterLevel(0);
        const float rawR = owner.audioProcessor.getOutputMeterLevel(1);
        owner.smoothedMeterL = rawL > owner.smoothedMeterL ? rawL : owner.smoothedMeterL * 0.84f;
        owner.smoothedMeterR = rawR > owner.smoothedMeterR ? rawR : owner.smoothedMeterR * 0.84f;

        const bool animate = UiFrameRate::tick(owner.frameTick);
        owner.updateBacklight(animate);
        owner.updateSignalPaths(animate);
        owner.updateSeasonalLamps(animate);
        if (animate)
            owner.updateMacroAutomationDisplay();

        // The meter is redrawn while there is level, and once more when it has fallen to nothing
        const bool meterActive = owner.smoothedMeterL > 1.0e-4f || owner.smoothedMeterR > 1.0e-4f;
        if (animate)
        {
            if (! owner.meterBounds.isEmpty() && (meterActive || owner.meterWasActive))
                owner.scaledUi->repaint(owner.meterBounds.expanded(2));
            owner.meterWasActive = meterActive;
        }

        // Undo history: a new step is stored a few times a second, but only while the mouse is up,
        // so a whole drag (or a preset load) becomes one step.
        if (++owner.historyTick % 6 == 0)
        {
            auto& history = owner.audioProcessor.parameterHistory;
            if (! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown())
                history.capture();
            owner.undoButton.setEnabled(history.canUndo());
            owner.redoButton.setEnabled(history.canRedo());
            owner.refreshBuiltInMappingLabel();
            // Switches created later (FX rows, inspectors, pop-ups) get the same press response
            SynthUi::makeSwitchesRespondOnPress(owner);
        }

        // Only knobs that a route reaches (or reached at the last tick, so the ring is wiped) are
        // redrawn, and only when the live modulation value or focus halo actually moved.
        if (! animate)
            return;
        const auto routes = owner.readRoutes();
        const float focus = owner.modulatorFocusStrength();
        bool sourceMoved = std::abs(focus - lastFocusStrength) > 0.002f;
        for (int s = 0; s < (int) ModulationMatrix::Source::count; ++s)
        {
            const float val = owner.audioProcessor.getVisualModulationSourceValue(s);
            if (std::abs(val - lastSourceValues[(size_t) s]) > 0.002f)
                sourceMoved = true;
            lastSourceValues[(size_t) s] = val;
        }
        lastFocusStrength = focus;

        owner.refreshMappableDestinations();
        for (size_t index = 0; index < owner.mappableSliders.size(); ++index)
        {
            auto* slider = owner.mappableSliders[index];
            const bool routed = SkiftAudioProcessorEditor::isRouted(routes, owner.mappableDestinations[index]);
            const bool wasRouted = owner.mappableWasRouted[index];
            owner.mappableWasRouted[index] = routed;
            const bool stateChanged = (routed != wasRouted);
            if ((stateChanged || (routed && sourceMoved)) && slider != nullptr && owner.isOnPage(*slider))
                owner.scaledUi->repaint(
                    owner.scaledUi->getLocalArea(slider, slider->getLocalBounds()).expanded(28));
        }

        // Keep on-screen Pitch Bend & Mod Wheel synced with hardware/DAW MIDI
        if (owner.kbdPitchWheel.isShowing())
        {
            owner.kbdPitchWheel.setExternalValue(owner.audioProcessor.getVisualPitchWheel());
            owner.kbdModWheel.setExternalValue(owner.audioProcessor.getVisualModWheel());
        }

        // The envelope tabs carry a level bar: redrawn while a voice sounds, and once more after
        // The bars sit in a thin strip under the tabs, so the tab buttons are not redrawn with them.
        const bool envelopesActive = owner.audioProcessor.getActiveVoiceCount() > 0;
        if (owner.envTabAmpButton.isShowing() && (envelopesActive || owner.envelopeTabsWereActive))
        {
            const auto tabs = owner.envTabAmpButton.getBounds().getUnion(owner.envTabMod3Button.getBounds());
            owner.scaledUi->repaint(tabs.withY(tabs.getBottom()).withHeight(4));
        }
        owner.envelopeTabsWereActive = envelopesActive;
    }

    SkiftAudioProcessorEditor& owner;
    std::array<float, (size_t) ModulationMatrix::Source::count> lastSourceValues {};
    float lastFocusStrength { 0.0f };
};

//==============================================================================
SkiftAudioProcessorEditor::BassLookAndFeel::BassLookAndFeel()
{
    SynthUi::loadPreferencesOnce();
    applyThemeColours();
}

void SkiftAudioProcessorEditor::BassLookAndFeel::applyThemeColours()
{
    // The hardware skin is set in a lighter geometric face; the other themes keep the platform's default
   #if JUCE_MAC
    const juce::String skinFace("Avenir Next");
   #elif JUCE_WINDOWS
    const juce::String skinFace("Segoe UI");
   #else
    const juce::String skinFace;
   #endif
    juce::LookAndFeel::getDefaultLookAndFeel().setDefaultSansSerifTypefaceName(SynthUi::isHardwareSkin() ? skinFace : juce::String());

    setColour(juce::ResizableWindow::backgroundColourId, SynthUi::background);
    setColour(juce::Label::textColourId, SynthUi::text);
    setColour(juce::GroupComponent::outlineColourId, SynthUi::edge);
    setColour(juce::GroupComponent::textColourId, SynthUi::accentSoft);
    setColour(juce::Slider::rotarySliderFillColourId, SynthUi::accent);
    setColour(juce::Slider::rotarySliderOutlineColourId, SynthUi::edge);
    setColour(juce::Slider::thumbColourId, SynthUi::text);
    setColour(juce::TextButton::buttonColourId, SynthUi::control);
    setColour(juce::TextButton::buttonOnColourId, SynthUi::controlActive);
    setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    setColour(juce::TextButton::textColourOnId, SynthUi::activeText);
    setColour(juce::ComboBox::backgroundColourId, SynthUi::control);
    setColour(juce::ComboBox::outlineColourId, SynthUi::edge);
    setColour(juce::ComboBox::textColourId, SynthUi::text);
    setColour(juce::ComboBox::arrowColourId, SynthUi::isHardwareSkin() ? SynthUi::textDim : SynthUi::accent);
    setColour(juce::PopupMenu::backgroundColourId, SynthUi::panelRaised);
    setColour(juce::PopupMenu::textColourId, SynthUi::text);
    setColour(juce::PopupMenu::highlightedBackgroundColourId, SynthUi::controlActive);
    setColour(juce::PopupMenu::highlightedTextColourId, SynthUi::activeText);
    setColour(juce::BubbleComponent::backgroundColourId, SynthUi::panelRaised);
    setColour(juce::BubbleComponent::outlineColourId, SynthUi::accent);
    setColour(juce::TooltipWindow::backgroundColourId, SynthUi::panelRaised);
    setColour(juce::TooltipWindow::textColourId, SynthUi::text);
    setColour(juce::TooltipWindow::outlineColourId, SynthUi::edgeBright);
    if (SynthUi::isHardwareSkin())
    {
        // Dark navy keys; a played key lights up blue
        setColour(juce::MidiKeyboardComponent::whiteNoteColourId, juce::Colour(0xff262c4e));
        setColour(juce::MidiKeyboardComponent::blackNoteColourId, juce::Colour(0xff0c0d15));
        setColour(juce::MidiKeyboardComponent::keySeparatorLineColourId, juce::Colour(0xff0b0c11));
        setColour(juce::MidiKeyboardComponent::textLabelColourId, juce::Colour(0xff8f98c4));
        setColour(juce::MidiKeyboardComponent::keyDownOverlayColourId, SynthUi::accent.withAlpha(0.92f));
        setColour(juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, SynthUi::accent.withAlpha(0.25f));
        return;
    }
    setColour(juce::MidiKeyboardComponent::whiteNoteColourId,
              SynthUi::isLightTheme ? juce::Colour(0xfff7f9fb) : juce::Colour(0xffcfd6de));
    setColour(juce::MidiKeyboardComponent::blackNoteColourId,
              SynthUi::isLightTheme ? juce::Colour(0xff1b212b) : juce::Colour(0xff090b0e));
    setColour(juce::MidiKeyboardComponent::keySeparatorLineColourId, SynthUi::edge);
    setColour(juce::MidiKeyboardComponent::textLabelColourId, juce::Colours::black);
    setColour(juce::MidiKeyboardComponent::keyDownOverlayColourId, SynthUi::accent.withAlpha(0.75f));
    setColour(juce::MidiKeyboardComponent::mouseOverKeyOverlayColourId, SynthUi::accent.withAlpha(0.28f));
}

void SkiftAudioProcessorEditor::BassLookAndFeel::drawRotarySlider(
    juce::Graphics& g,
    int x, int y, int width, int height,
    float sliderPosProportional,
    float rotaryStartAngle,
    float rotaryEndAngle,
    juce::Slider& slider)
{
    auto bounds = juce::Rectangle<float>((float) x, (float) y, (float) width, (float) height).reduced(2.0f);
    const float radius = juce::jmin(bounds.getWidth(), bounds.getHeight()) * 0.5f;
    const auto centre = bounds.getCentre();
    const float angle = rotaryStartAngle + sliderPosProportional * (rotaryEndAngle - rotaryStartAngle);
    const bool moduleOff = SynthUi::isModuleOff(slider);   // its module is switched off: grey, but still usable
    const float alpha = (slider.isEnabled() && ! moduleOff) ? 1.0f : 0.40f;
    const auto fillColour = slider.findColour(juce::Slider::rotarySliderFillColourId).withMultipliedAlpha(alpha);

    if (SynthUi::isHardwareSkin())
    {
        // A knob with its shadow, inside a thin value arc that runs from a deep to a bright tone, inside a ring
        // of graduation ticks. The pointer is a small lit dot near the edge of the knob's top.
        // From the outside in: graduation ticks, the value arc, the knob
        const bool ticks = radius >= 9.0f;
        const float tickMargin = ! ticks ? 1.4f : (radius >= 15.0f ? 4.8f : (radius >= 12.0f ? 3.8f : 2.8f));
        const float arcR = juce::jmax(5.0f, radius - tickMargin);
        const float domeR = juce::jmax(4.0f, arcR - juce::jlimit(1.7f, 3.0f, radius * 0.10f));
        const auto arcColour = moduleOff ? SynthUi::edgeBright
                                         : (fillColour.getSaturation() < 0.16f ? SynthUi::accent : fillColour);
        const float arcWidth = juce::jlimit(1.8f, 2.6f, radius * 0.11f);
        const float span = rotaryEndAngle - rotaryStartAngle;
        const auto onArc = [&centre, arcR](float a) { return juce::Point<float>(centre.x + std::sin(a) * arcR, centre.y - std::cos(a) * arcR); };

        HardwareSkin::drawKnob(g, centre, domeR, alpha);

        if (ticks)
        {
            // Eleven hairline ticks, one per 10 %; the ends and the middle are longer and brighter
            constexpr int numTicks = 11;
            for (int t = 0; t < numTicks; ++t)
            {
                const float a = rotaryStartAngle + span * (float) t / (float) (numTicks - 1);
                const bool major = (t == 0 || t == 5 || t == 10);
                const float r0 = arcR + arcWidth * 0.5f + 0.9f;
                const float r1 = major ? radius : r0 + (radius - r0) * 0.7f;
                g.setColour(SynthUi::knobTick.withAlpha((major ? 0.62f : 0.34f) * alpha));
                g.drawLine(centre.x + std::sin(a) * r0, centre.y - std::cos(a) * r0,
                           centre.x + std::sin(a) * r1, centre.y - std::cos(a) * r1, major ? 1.1f : 0.9f);
            }
        }
        if (! ticks)
        {
            // Too small for ticks: a hairline track shows the range instead
            juce::Path track;
            track.addCentredArc(centre.x, centre.y, arcR, arcR, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
            g.setColour(juce::Colours::white.withAlpha(0.07f * alpha));
            g.strokePath(track, juce::PathStrokeType(0.75f));
        }

        if (sliderPosProportional > 0.002f)
        {
            // The arc fades in from a dim, deep tone at its foot to a bright one at the pointer
            juce::Path valueArc;
            valueArc.addCentredArc(centre.x, centre.y, arcR, arcR, 0.0f, rotaryStartAngle, angle, true);
            const auto foot = onArc(rotaryStartAngle), head = onArc(angle);
            const auto bright = arcColour.interpolatedWith(juce::Colours::white, 0.32f);
            const auto deep = arcColour.withRotatedHue(0.03f).darker(0.06f);
            const bool shortArc = foot.getDistanceFrom(head) < 3.0f;
            const auto fillWith = [&](float brightAlpha, float deepAlpha)
            {
                if (shortArc)
                    g.setColour(bright.withAlpha(brightAlpha * alpha));
                else
                    g.setGradientFill(juce::ColourGradient(deep.withAlpha(deepAlpha * alpha), foot.x, foot.y,
                                                           bright.withAlpha(brightAlpha * alpha), head.x, head.y, false));
            };
            const float glow = juce::jlimit(1.6f, 3.6f, radius * 0.15f);   // a tight halo, scaled to the knob
            fillWith(0.16f, 0.0f);
            g.strokePath(valueArc, juce::PathStrokeType(arcWidth + glow, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
            fillWith(1.0f, 0.82f);   // the foot stays nearly as strong as the head, so the whole arc reads in its colour
            g.strokePath(valueArc, juce::PathStrokeType(arcWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

            // The arc's light caught on the knob's rim
            juce::Path rimLight;
            // (on its side wall, between the edge and the raised top)
            const float wallR = domeR * (1.0f + HardwareSkin::detail::topFraction) * 0.5f;
            rimLight.addCentredArc(centre.x, centre.y, wallR, wallR, 0.0f, rotaryStartAngle, angle, true);
            fillWith(radius >= 15.0f ? 0.30f : 0.20f, 0.0f);
            g.strokePath(rimLight, juce::PathStrokeType(juce::jmax(0.8f, domeR * 0.05f), juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        }

        const auto direction = juce::Point<float>(std::sin(angle), -std::cos(angle));
        const auto dot = centre + direction * (domeR * HardwareSkin::detail::topFraction * 0.74f);   // on the top face
        const float dotR = juce::jlimit(1.1f, 1.9f, domeR * 0.09f);
        g.setColour(arcColour.withAlpha(0.18f * alpha));
        g.fillEllipse(juce::Rectangle<float>(dotR * 3.0f, dotR * 3.0f).withCentre(dot));
        g.setColour(arcColour.interpolatedWith(juce::Colours::white, 0.45f).withAlpha(alpha));
        g.fillEllipse(juce::Rectangle<float>(dotR * 2.0f, dotR * 2.0f).withCentre(dot));
        return;
    }

    // Radial thick hardware knob across all themes: precision radial graduation ticks,
    // thick value arc, machined skirt ring, matte cap and high-contrast thick pointer.
    const float outerTickR = radius;
    const float tickMargin = radius >= 12.0f ? 3.8f : 2.4f;
    const float arcR = juce::jmax(4.5f, radius - tickMargin);
    const float skirtR = juce::jmax(3.5f, arcR - 2.3f);
    const float capR = juce::jmax(2.5f, skirtR * 0.70f);

    if (radius >= 9.0f)
    {
        constexpr int numTicks = 11;
        for (int t = 0; t < numTicks; ++t)
        {
            const float norm = (float) t / (float) (numTicks - 1);
            const float a = rotaryStartAngle + norm * (rotaryEndAngle - rotaryStartAngle);
            const bool major = (t == 0 || t == 5 || t == 10);
            const float r0 = arcR + 1.0f;
            const float r1 = major ? outerTickR : (arcR + (outerTickR - arcR) * 0.68f);
            g.setColour(SynthUi::knobTick.withAlpha((major ? 0.90f : 0.50f) * alpha));
            g.drawLine(centre.x + std::sin(a) * r0, centre.y - std::cos(a) * r0,
                       centre.x + std::sin(a) * r1, centre.y - std::cos(a) * r1, major ? 1.35f : 0.9f);
        }
    }

    // Track + thick semantic value arc
    juce::Path track;
    track.addCentredArc(centre.x, centre.y, arcR, arcR, 0.0f, rotaryStartAngle, rotaryEndAngle, true);
    g.setColour(SynthUi::edge.withAlpha(0.72f * alpha));
    g.strokePath(track, juce::PathStrokeType(1.6f));

    if (sliderPosProportional > 0.002f)
    {
        juce::Path valueArc;
        valueArc.addCentredArc(centre.x, centre.y, arcR, arcR, 0.0f, rotaryStartAngle, angle, true);
        g.setColour(fillColour);
        g.strokePath(valueArc, juce::PathStrokeType(2.8f, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
    }

    // Fluted machined hardware skirt ring
    auto skirtBounds = juce::Rectangle<float>(centre.x - skirtR, centre.y - skirtR, skirtR * 2.0f, skirtR * 2.0f);
    g.setColour(SynthUi::knobRing.withAlpha(0.94f * alpha));
    g.fillEllipse(skirtBounds);
    g.setColour(SynthUi::knobCap.withAlpha(0.40f * alpha));
    g.drawEllipse(skirtBounds, 0.9f);

    // Inner matte cap
    auto capBounds = juce::Rectangle<float>(centre.x - capR, centre.y - capR, capR * 2.0f, capR * 2.0f);
    g.setColour(SynthUi::knobCap.withAlpha(alpha));
    g.fillEllipse(capBounds);
    g.setColour(SynthUi::knobRing.withAlpha(0.38f * alpha));
    g.drawEllipse(capBounds, 0.9f);

    // Thick high-contrast inset index crossing cap & skirt
    const auto direction = juce::Point<float>(std::sin(angle), -std::cos(angle));
    const juce::Line<float> index(centre + direction * (capR * 0.14f),
                                  centre + direction * skirtR);
    const float indexWidth = juce::jlimit(2.1f, 3.6f, radius * 0.15f);
    const auto indexColour = fillColour.getSaturation() < 0.16f ? SynthUi::amber : fillColour;
    g.setColour(SynthUi::knobCap.withAlpha(alpha));
    g.drawLine(index, indexWidth + 1.8f);
    g.setColour(indexColour.withAlpha(alpha));
    g.drawLine(index, indexWidth);
}

void SkiftAudioProcessorEditor::BassLookAndFeel::drawButtonBackground(
    juce::Graphics& g,
    juce::Button& button,
    const juce::Colour&,
    bool highlighted,
    bool down)
{
    auto bounds = button.getLocalBounds().toFloat().reduced(0.5f);
    const bool isOn = button.getToggleState();
    const bool moduleOff = SynthUi::isModuleOff(button);   // in a switched-off module a lit key goes grey
    const auto onCol = button.findColour(juce::TextButton::buttonOnColourId);
    const auto offCol = button.findColour(juce::TextButton::buttonColourId);
    const auto statusCol = button.findColour(juce::TextButton::textColourOnId);

    if (SynthUi::isHardwareSkin())
    {
        // Soft keys with no outline: a gradient face over a thin shadow. Off they are dark; on they are lit
        // in the button's own colour with only a faint halo, so a row of lit keys does not bloom.
        const float corner = 2.0f;
        const auto face = bounds.withTrimmedBottom(1.0f);
        g.setColour(juce::Colours::black.withAlpha(0.32f));
        g.fillRoundedRectangle(bounds.withTrimmedTop(1.0f), corner);
        if (isOn && ! moduleOff)
        {
            // The button's own hue, at one saturated mid brightness so white labels read on every colour
            auto hue = onCol.getAlpha() > 0 ? onCol.withAlpha(1.0f) : statusCol;
            if (hue.getSaturation() < 0.16f)
                hue = SynthUi::accent;
            // (lighter at the top, deeper at the bottom: the label sits on the mid tone)
            const float sat = juce::jmax(0.80f, hue.getSaturation());
            const auto lit = juce::Colour::fromHSV(hue.getHue(), sat, 0.74f, 1.0f);
            juce::ColourGradient fill(juce::Colour::fromHSV(hue.getHue(), sat * 0.90f, down ? 0.78f : 0.89f, 1.0f), 0.0f, face.getY(),
                                      juce::Colour::fromHSV(hue.getHue(), sat, 0.59f, 1.0f), 0.0f, face.getBottom(), false);
            fill.addColour(0.55, lit);
            g.setGradientFill(fill);
            g.fillRoundedRectangle(face, corner);
            g.setColour(juce::Colours::white.withAlpha(0.22f));
            g.fillRect(face.getX() + corner, face.getY(), face.getWidth() - corner * 2.0f, 1.0f);
        }
        else
        {
            auto base = down ? SynthUi::controlPressed : (highlighted ? SynthUi::controlHover : SynthUi::control);
            if (isOn)   // selected, in a module that is off: a shade lighter, no colour
                base = base.brighter(0.28f);
            const bool enabledGlow = ! moduleOff && (bool) button.getProperties().getWithDefault("tabEnabledGlow", false);
            juce::Colour glowLit;
            if (enabledGlow)
            {
                auto hue = onCol.getAlpha() > 0 ? onCol.withAlpha(1.0f) : statusCol;
                if (hue.getSaturation() < 0.16f)
                    hue = SynthUi::accent;
                glowLit = juce::Colour::fromHSV(hue.getHue(), juce::jmax(0.70f, hue.getSaturation()), 0.76f, 1.0f);
                base = base.interpolatedWith(glowLit, down ? 0.22f : (highlighted ? 0.34f : 0.26f));
            }
            juce::ColourGradient fill(base.brighter(0.07f), 0.0f, face.getY(), base.darker(0.18f), 0.0f, face.getBottom(), false);
            fill.addColour(0.55, base);
            g.setGradientFill(fill);
            g.fillRoundedRectangle(face, corner);
            g.setColour(juce::Colours::white.withAlpha(enabledGlow ? 0.12f : 0.075f));
            g.fillRect(face.getX() + corner, face.getY(), face.getWidth() - corner * 2.0f, 1.0f);
            if (enabledGlow)
            {
                juce::Graphics::ScopedSaveState clip(g);
                juce::Path faceClip;
                faceClip.addRoundedRectangle(face, corner);
                g.reduceClipRegion(faceClip);
                g.setColour(glowLit.brighter(0.28f).withAlpha(0.92f));
                g.fillRect(face.getX(), face.getBottom() - 2.0f, face.getWidth(), 2.0f);
            }
        }
        return;
    }

    const auto fill = isOn ? onCol
                           : (down ? SynthUi::controlPressed
                                   : (highlighted ? SynthUi::controlHover : offCol));
    const auto border = isOn ? statusCol.withAlpha(0.80f)
                             : (highlighted ? SynthUi::edgeBright : SynthUi::edge);

    const float corner = SynthUi::hardwareHeaderStyle ? 2.5f : 2.0f;
    g.setColour(fill);
    g.fillRoundedRectangle(bounds, corner);

    // Reference Image 2 backlit tactile hardware keycap highlight when engaged
    if (isOn && SynthUi::hardwareHeaderStyle && bounds.getHeight() >= 14.0f)
    {
        g.setColour(statusCol.withAlpha(SynthUi::isLightTheme ? 0.16f : 0.18f));
        g.fillRoundedRectangle(bounds.reduced(1.5f).withHeight(bounds.getHeight() * 0.42f), 1.5f);
    }

    g.setColour(border);
    g.drawRoundedRectangle(bounds, corner, isOn ? 1.15f : 0.95f);

    // Status LED dot on wide hardware buttons; compact corner notch on narrow buttons so text is never covered
    if (isOn && bounds.getWidth() > 22.0f && ! button.getProperties().contains("textInsetRight"))
    {
        if (SynthUi::hardwareHeaderStyle && bounds.getWidth() >= 52.0f)
        {
            const float d = 3.6f;
            g.setColour(statusCol.withAlpha(0.92f));
            g.fillEllipse(bounds.getRight() - d - 3.0f, bounds.getY() + 3.0f, d, d);
        }
        else
        {
            juce::Path notch;
            notch.addTriangle(bounds.getRight() - 4.5f, bounds.getY(), bounds.getRight(), bounds.getY(),
                              bounds.getRight(), bounds.getY() + 4.5f);
            g.setColour(statusCol.withAlpha(0.88f));
            g.fillPath(notch);
        }
    }
}

void SkiftAudioProcessorEditor::BassLookAndFeel::drawButtonText(
    juce::Graphics& g,
    juce::TextButton& button,
    bool, bool)
{
    // On the hardware skin an engaged button is a lit colour block, so its label is white
    const bool moduleOff = SynthUi::isModuleOff(button);
    // An unlit key's grey label is lifted towards the text colour so it reads crisply; a coloured one keeps its hue
    const auto offText = [](juce::Colour c)
    {
        return SynthUi::isHardwareSkin() && c.getSaturation() < 0.30f ? c.interpolatedWith(SynthUi::text, 0.45f) : c;
    };
    const auto textColour = moduleOff
        ? SynthUi::textMuted.withMultipliedAlpha(button.getToggleState() ? 0.85f : 0.50f)
        : (SynthUi::isHardwareSkin() && button.getToggleState()
               ? juce::Colours::white
               : (button.getToggleState() ? button.findColour(juce::TextButton::textColourOnId)
                                          : offText(button.findColour(juce::TextButton::textColourOffId))))
              .withMultipliedAlpha(button.isEnabled() ? 1.0f : 0.40f);

    if ((bool) button.getProperties().getWithDefault("powerGlyph", false))
    {
        // A tab's on/off switch: the power sign, an open ring with a bar through its gap
        const auto c = button.getLocalBounds().toFloat().getCentre();
        const float r = (float) juce::jmin(button.getWidth(), button.getHeight()) * 0.27f;
        juce::Path ring;
        ring.addCentredArc(c.x, c.y + 0.5f, r, r, 0.0f, 0.75f, juce::MathConstants<float>::twoPi - 0.75f, true);
        g.setColour(textColour);
        g.strokePath(ring, juce::PathStrokeType(1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.drawLine(c.x, c.y - r - 0.5f, c.x, c.y + 0.5f, 1.3f);
        return;
    }

    if (const auto icon = button.getProperties()["iconGlyph"].toString(); icon.isNotEmpty())
    {
        const auto centre = button.getLocalBounds().toFloat().getCentre();
        const float radius = (float) juce::jmin(button.getWidth(), button.getHeight()) * 0.27f;

        if (icon == "settings")
        {
            // Precision 8-tooth hardware gear icon for the Settings menu button
            g.setColour(textColour);
            const float innerR = radius * 0.48f;
            const float midR = radius * 0.85f;
            const float outerR = radius * 1.18f;
            g.drawEllipse(centre.x - midR, centre.y - midR, midR * 2.0f, midR * 2.0f, 1.4f);
            g.drawEllipse(centre.x - innerR, centre.y - innerR, innerR * 2.0f, innerR * 2.0f, 1.2f);
            for (int t = 0; t < 8; ++t)
            {
                const float a = juce::MathConstants<float>::twoPi * (float) t / 8.0f;
                g.drawLine(centre.x + std::sin(a) * (midR - 0.5f), centre.y - std::cos(a) * (midR - 0.5f),
                           centre.x + std::sin(a) * outerR, centre.y - std::cos(a) * outerR, 1.9f);
            }
            return;
        }
        if (icon == "keys")
        {
            // Miniature hardware piano keyboard icon (4 white keys, 3 black keys)
            const auto box = juce::Rectangle<float>(16.0f, 11.0f).withCentre(centre);
            g.setColour(textColour);
            g.drawRoundedRectangle(box, 1.2f, 1.2f);
            for (int k = 1; k < 4; ++k)
                g.drawVerticalLine(juce::roundToInt(box.getX() + box.getWidth() * (float) k / 4.0f),
                                   box.getY() + 1.0f, box.getBottom() - 1.0f);
            for (const float fx : { 0.25f, 0.50f, 0.75f })
                g.fillRect(box.getX() + box.getWidth() * fx - 1.3f, box.getY() + 1.0f, 2.6f, box.getHeight() * 0.56f);
            return;
        }
        if (icon == "ambient")
        {
            // A module card with light leaking out all round it
            g.setColour(textColour);
            g.fillRoundedRectangle(juce::Rectangle<float>(9.0f, 6.5f).withCentre(centre), 1.2f);
            for (int t = 0; t < 8; ++t)
            {
                const float a = juce::MathConstants<float>::twoPi * ((float) t + 0.5f) / 8.0f;
                g.drawLine(centre.x + std::sin(a) * 7.0f, centre.y - std::cos(a) * 6.0f,
                           centre.x + std::sin(a) * 9.6f, centre.y - std::cos(a) * 8.2f, 1.2f);
            }
            return;
        }
        if (icon == "dock")
        {
            // Bottom dock panel split icon
            const auto box = juce::Rectangle<float>(15.0f, 12.0f).withCentre(centre);
            g.setColour(textColour);
            g.drawRoundedRectangle(box, 1.2f, 1.2f);
            const float splitY = box.getBottom() - 4.2f;
            g.drawHorizontalLine(juce::roundToInt(splitY), box.getX() + 1.0f, box.getRight() - 1.0f);
            g.fillRect(box.getX() + 1.5f, splitY + 0.8f, box.getWidth() - 3.0f, 2.4f);
            return;
        }
        if (icon == "browse")
        {
            // Preset library folder / list icon
            const auto box = juce::Rectangle<float>(15.0f, 11.5f).withCentre(centre);
            juce::Path folder;
            folder.startNewSubPath(box.getX(), box.getY() + 2.5f);
            folder.lineTo(box.getX(), box.getY());
            folder.lineTo(box.getX() + 5.5f, box.getY());
            folder.lineTo(box.getX() + 7.2f, box.getY() + 2.2f);
            folder.lineTo(box.getRight(), box.getY() + 2.2f);
            folder.lineTo(box.getRight(), box.getBottom());
            folder.lineTo(box.getX(), box.getBottom());
            folder.closeSubPath();
            g.setColour(textColour);
            g.strokePath(folder, juce::PathStrokeType(1.25f));
            g.drawLine(box.getX() + 3.0f, box.getY() + 6.0f, box.getRight() - 3.0f, box.getY() + 6.0f, 1.0f);
            g.drawLine(box.getX() + 3.0f, box.getY() + 8.6f, box.getRight() - 5.0f, box.getY() + 8.6f, 1.0f);
            return;
        }
        if (icon == "save")
        {
            // Precision floppy / save icon
            const auto box = juce::Rectangle<float>(13.0f, 13.0f).withCentre(centre);
            juce::Path disk;
            disk.startNewSubPath(box.getX(), box.getY());
            disk.lineTo(box.getRight() - 3.0f, box.getY());
            disk.lineTo(box.getRight(), box.getY() + 3.0f);
            disk.lineTo(box.getRight(), box.getBottom());
            disk.lineTo(box.getX(), box.getBottom());
            disk.closeSubPath();
            g.setColour(textColour);
            g.strokePath(disk, juce::PathStrokeType(1.25f));
            g.drawRect(box.getX() + 3.0f, box.getY() + 1.0f, 6.0f, 3.8f, 1.0f);
            g.drawRect(box.getX() + 2.5f, box.getBottom() - 4.8f, box.getWidth() - 5.0f, 4.0f, 1.0f);
            return;
        }

        // Undo / redo: an open arc that ends in an arrow head, drawn inside the normal button frame
        constexpr float startAngle = -2.2f;
        juce::Path arc, head;
        arc.addCentredArc(centre.x, centre.y, radius, radius, 0.0f, startAngle, 1.5f, true);
        const juce::Point<float> start(centre.x + std::sin(startAngle) * radius, centre.y - std::cos(startAngle) * radius);
        const juce::Point<float> dir(-std::cos(startAngle), -std::sin(startAngle));
        const juce::Point<float> normal(-dir.y, dir.x);
        const auto base = start - dir * (radius * 0.25f);
        head.addTriangle(start + dir * (radius * 0.95f), base + normal * (radius * 0.62f), base - normal * (radius * 0.62f));

        const auto flip = icon == "redo" ? juce::AffineTransform::scale(-1.0f, 1.0f, centre.x, centre.y)
                                         : juce::AffineTransform();
        g.setColour(textColour);
        g.strokePath(arc, juce::PathStrokeType(1.5f), flip);
        g.fillPath(head, flip);
        return;
    }

    auto font = getTextButtonFont(button, button.getHeight());
    auto textArea = button.getLocalBounds().reduced(3, 1)
                        .withTrimmedLeft((int) button.getProperties().getWithDefault("textInsetLeft", 0))
                        .withTrimmedRight((int) button.getProperties().getWithDefault("textInsetRight", 0));
    if (textArea.getWidth() <= 0)
        return;

    font = fitFontToWidth(font, button.getButtonText(), (float) textArea.getWidth());
    g.setFont(font);
    g.setColour(SynthUi::isHardwareSkin() && button.getToggleState()
                    ? textColour   // white on the lit key
                    : button.findColour(button.getToggleState() ? juce::TextButton::textColourOnId
                                                                : juce::TextButton::textColourOffId)
                          .withMultipliedAlpha(button.isEnabled() ? 1.0f : 0.45f));
    g.drawText(button.getButtonText(), textArea, juce::Justification::centred, false);
}

void SkiftAudioProcessorEditor::BassLookAndFeel::drawLabel(
    juce::Graphics& g,
    juce::Label& label)
{
    g.fillAll(label.findColour(juce::Label::backgroundColourId));
    const float alpha = (label.isEnabled() && ! SynthUi::isModuleOff(label)) ? 1.0f : 0.45f;

    if (! label.isBeingEdited())
    {
        const auto textArea = getLabelBorderSize(label).subtractedFrom(label.getLocalBounds());
        const auto textColour = label.findColour(juce::Label::textColourId).withMultipliedAlpha(alpha);
        const bool stackedReadout = (bool) label.getProperties().getWithDefault("stackedReadout", false);

        // A knob label holds "value\nNAME" (or its value in the readoutValue property). It shows the
        // name; while its knob is under the pointer or being dragged it shows the value instead.
        const bool showValue = (bool) label.getProperties().getWithDefault("showValue", false);   // set by setReadoutSlider()
        if (stackedReadout && label.getText().containsChar('\n'))
        {
            juce::StringArray lines;
            lines.addLines(label.getText());
            const auto& line = lines[showValue ? 0 : lines.size() - 1];
            // Font heights here are JUCE line heights: a 13.5 line is about a 10 px letter size
            const auto lineFont = showValue ? getLabelFont(label).withHeight(14.5f).boldened()
                                            : getLabelFont(label).withHeight(SynthUi::isHardwareSkin() ? 13.5f : 11.25f)
                                                  .withExtraKerningFactor(SynthUi::isHardwareSkin() ? 0.04f : 0.0f);
            g.setColour((showValue ? SynthUi::activeText : SynthUi::textMuted).withMultipliedAlpha(alpha));
            g.setFont(fitFontToWidth(lineFont, line, (float) textArea.getWidth()));
            g.drawText(line, textArea, juce::Justification::centred, false);
        }
        else if (showValue && label.getProperties().contains("readoutValue"))
        {
            const auto value = label.getProperties()["readoutValue"].toString();
            g.setColour(SynthUi::activeText.withMultipliedAlpha(alpha));
            g.setFont(fitFontToWidth(getLabelFont(label).boldened(), value, (float) textArea.getWidth()));
            g.drawText(value, textArea, juce::Justification::centred, false);
        }
        else
        {
            auto baseFont = getLabelFont(label);
            if (SynthUi::isHardwareSkin())
                baseFont = baseFont.withExtraKerningFactor(0.04f);
            auto font = fitFontToWidth(baseFont, label.getText(), (float) textArea.getWidth());
            g.setColour(textColour);
            g.setFont(font);
            g.drawText(label.getText(), textArea, label.getJustificationType(), false);
        }
    }
}

void SkiftAudioProcessorEditor::BassLookAndFeel::drawComboBox(
    juce::Graphics& g,
    int width, int height,
    bool isButtonDown,
    int, int, int, int,
    juce::ComboBox& box)
{
    auto bounds = juce::Rectangle<float>(0.0f, 0.0f, (float) width, (float) height).reduced(0.5f);
    const auto* stepper = dynamic_cast<const StepperComboBox*>(&box);
    const bool showSteppers = stepper != nullptr && stepper->getShowStepButtons();

    const bool hardware = SynthUi::isHardwareSkin();
    if (hardware)   // a selector is a small recessed window
        HardwareSkin::drawWell(g, bounds, SynthUi::panel.darker(isButtonDown ? 0.32f : 0.42f), 2.0f);
    else
    {
        g.setColour(isButtonDown ? SynthUi::controlPressed : box.findColour(juce::ComboBox::backgroundColourId));
        g.fillRoundedRectangle(bounds, 2.0f);
    }

    if (showSteppers)
    {
        const float arrowW = (float) stepper->getEffectiveArrowZoneWidth();
        const auto hover = stepper->getHoverZone();
        const auto pressed = stepper->getPressedZone();
        const float enabledAlpha = (box.isEnabled() && ! SynthUi::isModuleOff(box)) ? 0.92f : 0.32f;

        auto drawZone = [&](juce::Rectangle<float> zoneRect, bool isLeft, StepperComboBox::Zone target)
        {
            const bool isPressed = pressed == target;
            const bool isHovered = hover == target;

            if (isPressed || isHovered)
            {
                g.setColour(SynthUi::accent.withAlpha(isPressed ? 0.28f : 0.14f));
                g.fillRoundedRectangle(zoneRect.reduced(1.0f), 3.0f);
            }

            const float cx = zoneRect.getCentreX();
            const float cy = zoneRect.getCentreY();
            const float dx = arrowW >= 13.0f ? 2.4f : 2.0f;
            const float dy = arrowW >= 13.0f ? 3.2f : 2.7f;

            juce::Path chev;
            if (isLeft)
            {
                chev.startNewSubPath(cx + dx * 0.55f, cy - dy);
                chev.lineTo(cx - dx * 0.65f, cy);
                chev.lineTo(cx + dx * 0.55f, cy + dy);
            }
            else
            {
                chev.startNewSubPath(cx - dx * 0.55f, cy - dy);
                chev.lineTo(cx + dx * 0.65f, cy);
                chev.lineTo(cx - dx * 0.55f, cy + dy);
            }

            g.setColour((isPressed || isHovered ? SynthUi::accent.brighter(0.2f)
                                                : hardware ? SynthUi::textDim
                                                           : box.findColour(juce::ComboBox::arrowColourId))
                            .withMultipliedAlpha(enabledAlpha));
            g.strokePath(chev, juce::PathStrokeType(1.45f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
        };

        drawZone({ bounds.getX(), bounds.getY(), arrowW, bounds.getHeight() }, true, StepperComboBox::Zone::leftArrow);
        drawZone({ bounds.getRight() - arrowW, bounds.getY(), arrowW, bounds.getHeight() }, false, StepperComboBox::Zone::rightArrow);

        // Subtle dividers separating < | text | >
        g.setColour(hardware ? juce::Colours::white.withAlpha(0.05f) : SynthUi::edge.withAlpha(0.45f));
        g.drawVerticalLine(juce::roundToInt(bounds.getX() + arrowW), bounds.getY() + 3.0f, bounds.getBottom() - 3.0f);
        g.drawVerticalLine(juce::roundToInt(bounds.getRight() - arrowW), bounds.getY() + 3.0f, bounds.getBottom() - 3.0f);
    }
    else
    {
        juce::Path arrow;
        const float cx = bounds.getRight() - 8.5f;
        const float cy = bounds.getCentreY();
        arrow.addTriangle(cx - 3.0f, cy - 1.5f, cx + 3.0f, cy - 1.5f, cx, cy + 2.8f);
        g.setColour(box.findColour(juce::ComboBox::arrowColourId).withMultipliedAlpha(box.isEnabled() ? 0.9f : 0.35f));
        g.fillPath(arrow);
    }

    if (! hardware)
    {
        g.setColour(box.findColour(juce::ComboBox::outlineColourId));
        g.drawRoundedRectangle(bounds, 2.0f, 1.0f);
    }
}

void SkiftAudioProcessorEditor::BassLookAndFeel::positionComboBoxText(juce::ComboBox& box, juce::Label& label)
{
    if (const auto* stepper = dynamic_cast<const StepperComboBox*>(&box);
        stepper != nullptr && stepper->getShowStepButtons())
    {
        const int pad = stepper->getEffectiveArrowZoneWidth() + 1;
        label.setBounds(pad, 1, juce::jmax(1, box.getWidth() - 2 * pad), juce::jmax(1, box.getHeight() - 2));
    }
    else
    {
        label.setBounds(4, 1, juce::jmax(1, box.getWidth() - 20), juce::jmax(1, box.getHeight() - 2));
    }
    label.setFont(getComboBoxFont(box));
}

juce::Font SkiftAudioProcessorEditor::BassLookAndFeel::getTextButtonFont(
    juce::TextButton& button, int buttonHeight)
{
    const char* weight = SynthUi::isHardwareSkin() ? "Demi Bold" : "Bold";
    const float tracking = SynthUi::isHardwareSkin() ? 0.06f : 0.0f;
    if ((bool) button.getProperties().getWithDefault("mapButton", false))
        return juce::Font(juce::FontOptions(13.5f).withStyle(weight)).withExtraKerningFactor(tracking);
    // (JUCE line heights: 15 is about an 11 px letter size)
    return juce::Font(juce::FontOptions(juce::jlimit(13.5f, 16.5f, (float) buttonHeight * 0.72f)).withStyle(weight))
               .withExtraKerningFactor(tracking);
}

juce::Font SkiftAudioProcessorEditor::BassLookAndFeel::getComboBoxFont(juce::ComboBox& box)
{
    const bool large = (bool) box.getProperties().getWithDefault("largeComboFont", false);
    float fontSize = large ? 17.0f
                           : ((bool) box.getProperties().getWithDefault("compactComboFont", false) ? 14.5f : 16.0f);
    auto font = large ? juce::Font(juce::FontOptions(fontSize).withStyle("Bold"))
                      : juce::Font(juce::FontOptions(fontSize));

    int reserved = large ? 18 : 22;
    if (const auto* stepper = dynamic_cast<const StepperComboBox*>(&box);
        stepper != nullptr && stepper->getShowStepButtons())
    {
        reserved = 2 * stepper->getEffectiveArrowZoneWidth() + 4;
    }

    const float available = (float) juce::jmax(1, box.getWidth() - reserved);
    const float textW = juce::GlyphArrangement::getStringWidth(font, box.getText());
    if (textW > available)
        font = large ? juce::Font(juce::FontOptions(juce::jmax(13.0f, fontSize * available / textW)).withStyle("Bold"))
                     : juce::Font(juce::FontOptions(juce::jmax(11.0f, fontSize * available / textW)));
    return font;
}

juce::Font SkiftAudioProcessorEditor::BassLookAndFeel::getPopupMenuFont()
{
    return juce::Font(juce::FontOptions(19.0f));
}

juce::Font SkiftAudioProcessorEditor::BassLookAndFeel::getSliderPopupFont(juce::Slider&)
{
    return juce::Font(juce::FontOptions(16.0f).withStyle("Bold"));
}

int SkiftAudioProcessorEditor::BassLookAndFeel::getSliderPopupPlacement(juce::Slider&)
{
    return juce::BubbleComponent::above;
}

//==============================================================================
SkiftAudioProcessorEditor::SkiftAudioProcessorEditor(SkiftAudioProcessor& p)
    : AudioProcessorEditor(&p),
      audioProcessor(p),
      osc1(audioProcessor.apvts,
           "OSC1_ENABLE", "OSC1_LEVEL", "OSC1TYPE", "OSC1_WAVETYPE",
           "OSC1_WT_TABLE", "OSC1_WT_POS", "OSC1_WT_WARP_MODE", "OSC1_WT_WARP",
           "OSC1_FMFREQ", "OSC1_FMDEPTH", "OSC1_PWM_WIDTH", "OSC1_STEREO_WIDTH",
           "OSC1_PITCH", "OSC1_FINE", "OSC1_PHASE", "OSC1_PHASE_RANDOM",
           "OSC1_UNISON_VOICES", "OSC1_UNISON_DETUNE", "OSC1_SYNC_RATIO",
           "OSC1_FILTER_ENABLE", "OSC1_FILTER2_ENABLE", "Osc 1", 1),
      osc2(audioProcessor.apvts,
           "OSC2_ENABLE", "OSC2_LEVEL", "OSC2TYPE", "OSC2_WAVETYPE",
           "OSC2_WT_TABLE", "OSC2_WT_POS", "OSC2_WT_WARP_MODE", "OSC2_WT_WARP",
           "OSC2_FMFREQ", "OSC2_FMDEPTH", "OSC2_PWM_WIDTH", "OSC2_STEREO_WIDTH",
           "OSC2_PITCH", "OSC2_FINE", "OSC2_PHASE", "OSC2_PHASE_RANDOM",
           "OSC2_UNISON_VOICES", "OSC2_UNISON_DETUNE", "OSC2_SYNC_RATIO",
           "OSC2_FILTER_ENABLE", "OSC2_FILTER2_ENABLE", "Osc 2", 2),
      osc3(audioProcessor.apvts,
           "OSC3_ENABLE", "OSC3_LEVEL", "OSC3TYPE", "OSC3_WAVETYPE",
           "OSC3_WT_TABLE", "OSC3_WT_POS", "OSC3_WT_WARP_MODE", "OSC3_WT_WARP",
           "OSC3_FMFREQ", "OSC3_FMDEPTH", "OSC3_PWM_WIDTH", "OSC3_STEREO_WIDTH",
           "OSC3_PITCH", "OSC3_FINE", "OSC3_PHASE", "OSC3_PHASE_RANDOM",
           "OSC3_UNISON_VOICES", "OSC3_UNISON_DETUNE", "OSC3_SYNC_RATIO",
           "OSC3_FILTER_ENABLE", "OSC3_FILTER2_ENABLE", "Osc 3", 3),
      filter1Component(audioProcessor.apvts,
                       "FILTER_TYPE", "FILTER_SLOPE", "FILTER_CUTOFF", "FILTER_RES",
                       "FILTER_ENV_DEPTH", "FILTER_DRIVE", "FILTER_FAT", "FILTER_KEYTRACK", "FILTER_VEL",
                       "Filter 1", "FILTER1_ENABLE"),
      filter2Component(audioProcessor.apvts,
                       "FILTER2_TYPE", "FILTER2_SLOPE", "FILTER2_CUTOFF", "FILTER2_RES",
                       "FILTER2_ENV_DEPTH", "FILTER2_DRIVE", "FILTER2_FAT", "FILTER2_KEYTRACK", "FILTER2_VEL",
                       "Filter 2", "FILTER2_ENABLE"),
      waveformVisualizer(audioProcessor),
      lfoComponent(audioProcessor, [this](int modSource, bool enableMap)
      {
          if (! enableMap)
          {
              setActiveMapping((int) ModulationMatrix::Source::none, -1, {});
              return;
          }
          const auto names = ModulationMatrix::sourceNames();
          const auto label = juce::isPositiveAndBelow(modSource, names.size())
              ? names[modSource].toUpperCase() : juce::String("LFO");
          setActiveMapping(modSource, -1, label);
      }),
      fxComponent(audioProcessor.apvts, [this](int effect) { return audioProcessor.getFxEffectLevel(effect); }),
      keyboardComponent(audioProcessor.keyboardState, juce::MidiKeyboardComponent::horizontalKeyboard)
{
    setLookAndFeel(&bassLookAndFeel);
    scaledUi = std::make_unique<ScaledUiComponent>(*this);
    // The whole UI is kept as one cached image. A redraw of any region then re-renders only the parts
    // that were really invalidated and copies the rest. Without it, a few small animated areas spread
    // over the window (meter, scopes, displays, rings) made the system redraw every knob, label and
    // button between them on each frame, which is what ate the host's UI thread.
    scaledUi->setBufferedToImage(true);
    addAndMakeVisible(*scaledUi);
    setResizable(true, true);

    filter1Component.setLiveCutoffProvider([this] { return audioProcessor.getVisualFilterCutoffHz(0); });
    filter2Component.setLiveCutoffProvider([this] { return audioProcessor.getVisualFilterCutoffHz(1); });

    ampEnvComponent    = std::make_unique<AdsrComponent>(audioProcessor.apvts, "Amp",    "AMP",  SynthUi::accent);
    filterEnvComponent = std::make_unique<AdsrComponent>(audioProcessor.apvts, "Filter", "FILT", SynthUi::amber, "FILT_ENV_BYPASS");
    modEnvComponent    = std::make_unique<AdsrComponent>(audioProcessor.apvts, "Mod 1",  "MOD",  SynthUi::violet, "MOD_ENV_BYPASS", "MOD_ENV_INVERT");
    modEnv2Component   = std::make_unique<AdsrComponent>(audioProcessor.apvts, "Mod 2",  "MOD2",
                                                         modulationSourceColour((int) ModulationMatrix::Source::modEnvelope2), "MOD2_ENV_BYPASS", "MOD2_ENV_INVERT");
    modEnv3Component   = std::make_unique<AdsrComponent>(audioProcessor.apvts, "Mod 3",  "MOD3",
                                                         modulationSourceColour((int) ModulationMatrix::Source::modEnvelope3), "MOD3_ENV_BYPASS", "MOD3_ENV_INVERT");

    // An expanded oscilloscope view covers the whole page; resized() gives it the room.
    waveformVisualizer.onExpandedChanged = [this] { resized(); };

    // Header View Tabs
    auto setupNavTab = [this](juce::TextButton& btn, ViewTab tab)
    {
        btn.setClickingTogglesState(false);
        SynthUi::markAsTab(btn);
        btn.onClick = [this, tab] { selectViewTab(tab); };
        addAndMakeVisible(btn);
    };
    setupNavTab(tabSynthButton,  ViewTab::synth);
    setupNavTab(tabFxButton,     ViewTab::fx);
    setupNavTab(tabMatrixButton, ViewTab::matrix);
    tabSynthButton.setTooltip("Edit the oscillators, filters, envelopes and sequencers.");
    tabFxButton.setTooltip("Open the effects rack and arrange the signal chain.");
    tabMatrixButton.setTooltip("Edit modulation sources, destinations, amounts and polarity.");

    // Envelope Dock Tabs
    auto setupEnvTab = [this](juce::TextButton& btn, EnvTab tab)
    {
        btn.setTooltip("Edit the " + btn.getButtonText() + " envelope.");
        btn.setClickingTogglesState(false);
        btn.getProperties().set("mapButton", true);
        SynthUi::markAsTab(btn);
        btn.onClick = [this, tab] { selectEnvTab(tab); };
        addAndMakeVisible(btn);
    };
    setupEnvTab(envTabAmpButton,  EnvTab::amp);
    setupEnvTab(envTabFiltButton, EnvTab::filter);
    setupEnvTab(envTabFilt2Button, EnvTab::filter2);

    filterEnv2Component = std::make_unique<AdsrComponent>(audioProcessor.apvts, "Filter 2", "FILT2", SynthUi::amber.brighter(0.25f), "FILT2_ENV_BYPASS");
    filterEnv2LinkButton.setClickingTogglesState(true);
    filterEnv2LinkButton.setTitle("Link Filter 2 Envelope");
    filterEnv2LinkButton.setDescription("On: Filter 2 follows the first filter envelope. Off: it uses this one.");
    filterEnv2LinkButton.getProperties().set("mapButton", true);
    filterEnv2LinkButton.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    filterEnv2LinkButton.setColour(juce::TextButton::buttonOnColourId, SynthUi::amber.withAlpha(0.25f));
    filterEnv2LinkButton.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    filterEnv2LinkButton.setColour(juce::TextButton::textColourOnId, SynthUi::amber.brighter(0.25f));
    const auto syncFilter2EnvDimmed = [this]
    {
        if (filterEnv2Component)   // a linked envelope is not in use, so it is shown dimmed
            filterEnv2Component->setDimmed(filterEnv2LinkButton.getToggleState());
    };
    filterEnv2LinkButton.onStateChange = syncFilter2EnvDimmed;
    filterEnv2LinkButton.onClick = syncFilter2EnvDimmed;
    addAndMakeVisible(filterEnv2LinkButton);
    filterEnv2LinkAttachment = std::make_unique<juce::AudioProcessorValueTreeState::ButtonAttachment>(
        audioProcessor.apvts, "FILT2_ENV_LINK", filterEnv2LinkButton);
    syncFilter2EnvDimmed();
    setupEnvTab(envTabModButton,  EnvTab::mod);
    setupEnvTab(envTabMod2Button, EnvTab::mod2);
    setupEnvTab(envTabMod3Button, EnvTab::mod3);

    // The mod envelopes have no fixed targets: MAP, then drag any highlighted knob
    setupMapButton(modEnvMapButton, "Map Mod Envelope");
    modEnvMapButton.onClick = [this]
    {
        if (modEnvMapButton.getToggleState())
            setActiveMapping(modEnvMapSource(), -1,
                             activeEnvTab == EnvTab::mod2 ? "MOD ENV 2" : activeEnvTab == EnvTab::mod3 ? "MOD ENV 3" : "MOD ENV 1");
        else
            setActiveMapping((int) ModulationMatrix::Source::none, -1, {});
    };

    modEnvLegacyLabel.setJustificationType(juce::Justification::centredLeft);
    modEnvLegacyLabel.setFont(juce::FontOptions(13.0f));
    modEnvLegacyLabel.setColour(juce::Label::textColourId, SynthUi::violet.brighter(0.3f));
    modEnvLegacyLabel.setMinimumHorizontalScale(0.6f);
    modEnvLegacyLabel.setInterceptsMouseClicks(false, false);
    addAndMakeVisible(modEnvLegacyLabel);

    // Preset controls (< and > live inside presetSelector's unified box)
    addChildComponent(presetPrevButton);
    addChildComponent(presetNextButton);
    presetSaveAsButton.getProperties().set("iconGlyph", "save");
    presetSaveAsButton.setTitle("Save Preset");
    presetSaveAsButton.setTooltip("Save current patch as a user preset");
    presetBrowseButton.getProperties().set("iconGlyph", "browse");
    presetBrowseButton.setTitle("Browse Presets");
    presetBrowseButton.setTooltip("Open preset browser");
    showKeyboardToggle.getProperties().set("iconGlyph", "keys");
    showKeyboardToggle.setTitle("On-Screen Keyboard");
    showKeyboardToggle.setTooltip("Toggle on-screen MIDI keyboard");

    addAndMakeVisible(presetSelector);
    addAndMakeVisible(presetSaveAsButton);
    addAndMakeVisible(presetBrowseButton);
    addChildComponent(presetBrowser);
    addAndMakeVisible(showKeyboardToggle);

    // ECO: controlled inside SettingsComponent (and remembered globally in ui_settings.xml)
    ecoButton.setClickingTogglesState(true);
    ecoButton.setToggleState(UiFrameRate::eco.load(), juce::dontSendNotification);
    addChildComponent(ecoButton);

    settingsButton.setTitle("Settings & Themes");
    settingsButton.setTooltip("Open Settings: switch visual themes, hardware knob/header style, and performance options.");
    settingsButton.getProperties().set("iconGlyph", "settings");
    settingsButton.setClickingTogglesState(false);
    settingsButton.onClick = [this] { setSettingsVisible(! settingsOverlay.isVisible()); };
    addAndMakeVisible(settingsButton);

    settingsOverlay.onThemeOrStyleChanged = [this] { applyTheme(); };
    settingsOverlay.onEcoChanged = [this](bool on)
    {
        ecoButton.setToggleState(on, juce::dontSendNotification);
        audioProcessor.apvts.state.setProperty("uiEco", on, nullptr);
        scaledUi->repaint();
    };
    settingsOverlay.onMultiCoreChanged = [] { SkiftAudioProcessor::applyMultiCoreSettingEverywhere(); };
    settingsOverlay.onZoomPresetSelected = [this](int percent) { applyZoomPercent(percent); };
    settingsOverlay.onClose = [this] { setSettingsVisible(false); };
    addChildComponent(settingsOverlay);

    donateButton.setTitle("Donate");
    donateButton.setTooltip("Support SKIFT development via PayPal.");
    donateButton.setClickingTogglesState(false);
    donateButton.onClick = [this] { setDonateVisible(! donateOverlay.isVisible()); };
    addAndMakeVisible(donateButton);

    updateButton.setTitle("Update available");
    updateButton.setToggleState(true, juce::dontSendNotification);   // lit: it only shows when there is news
    updateButton.onAvailabilityChanged = [this] { updateButton.setVisible(updateButton.isAvailable()); resized(); };
    addChildComponent(updateButton);

    donateOverlay.onClose = [this] { setDonateVisible(false); };
    addChildComponent(donateOverlay);

    // DOCK: the scopes, macros and signal routing along the bottom. Hidden until switched on; the
    // choice is kept with the plugin's state.
    dockButton.setClickingTogglesState(true);
    dockButton.getProperties().set("iconGlyph", "dock");
    dockButton.setTitle("Bottom Dock (Scopes, Macros & Signal Routing)");
    dockButton.setTooltip("Show or hide the bottom dock: scope, spectrum, 3D waterfall and vectorscope");
    dockButton.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    dockButton.setColour(juce::TextButton::buttonOnColourId, SynthUi::violet.withAlpha(0.26f));
    dockButton.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    dockButton.setColour(juce::TextButton::textColourOnId, SynthUi::violet.brighter(0.35f));
    dockButton.setToggleState((bool) audioProcessor.apvts.state.getProperty("uiDock", false), juce::dontSendNotification);
    dockButton.onClick = [this] { setDockShown(dockButton.getToggleState()); };
    addAndMakeVisible(dockButton);

    // AMBIENT: active modules glow into the gaps between the cards (remembered globally in ui_settings.xml)
    ambientButton.setClickingTogglesState(true);
    ambientButton.getProperties().set("iconGlyph", "ambient");
    ambientButton.setTitle("Ambient Light");
    ambientButton.setTooltip("Ambient mode: active modules light the gaps between the cards");
    ambientButton.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    ambientButton.setColour(juce::TextButton::buttonOnColourId, SynthUi::accent.withAlpha(0.24f));
    ambientButton.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    ambientButton.setColour(juce::TextButton::textColourOnId, SynthUi::accent.brighter(0.25f));
    ambientButton.setToggleState(SynthUi::ambientMode, juce::dontSendNotification);
    ambientButton.onClick = [this]
    {
        SynthUi::ambientMode = ambientButton.getToggleState();
        SynthUi::savePreferences();
        backlightState = backlightStateKey();
        backlightGaps.clear();   // worked out again, with the picture, on the next paint
        scaledUi->repaint();
    };
    addAndMakeVisible(ambientButton);
    addAndMakeVisible(parameterInfoLabel);
    parameterInfoLabel.setInterceptsMouseClicks(false, false);

    headerFxLock.setTitle("FX rack preset lock");
    headerFxLock.setDescription("Keep the FX rack settings when loading another synth preset");
    headerFxLock.setTooltip(headerFxLock.getDescription());
    headerFxLock.onClick = [this]
    {
        audioProcessor.getPresetManager().setSectionLocked(PresetManager::LockSection::fxRack, headerFxLock.getToggleState());
    };
    syncSectionLockButtons();

    // Undo / redo: one step back or forward through every change made to the synth
    for (auto* button : { &undoButton, &redoButton })
    {
        const bool isUndo = button == &undoButton;
        button->getProperties().set("iconGlyph", isUndo ? "undo" : "redo");
        button->setTitle(isUndo ? "Undo" : "Redo");
        button->setTooltip(isUndo ? "Undo the last change" : "Reapply the last undone change");
        button->setColour(juce::TextButton::buttonColourId, SynthUi::control);
        button->setColour(juce::TextButton::textColourOffId, SynthUi::text);
        addAndMakeVisible(*button);
    }
    undoButton.onClick = [this] { audioProcessor.parameterHistory.undo(); updateMatrixSummaryButton(); };
    redoButton.onClick = [this] { audioProcessor.parameterHistory.redo(); updateMatrixSummaryButton(); };

    presetSelector.setShowStepButtons(true); // < | Preset Name | > unified inside the same box
    presetSelector.setJustificationType(juce::Justification::centred);
    presetSelector.setTextWhenNothingSelected("Custom");
    presetSelector.setTitle("Preset library");
    presetSelector.setTooltip("Choose a synth preset. Click < / > or scroll to step through the list.");
    presetPrevButton.setTitle("Previous preset");
    presetPrevButton.setTooltip("Load the previous preset in the list.");
    presetNextButton.setTitle("Next preset");
    presetNextButton.setTooltip("Load the next preset in the list.");
    presetSaveAsButton.setTitle("Save preset as");
    presetBrowseButton.setTitle("Preset browser: search, categories, favourites, rename, delete");
    presetBrowseButton.onClick = [this] { showPresetBrowser(false); };
    presetBrowser.onClose = [this]
    {
        presetBrowser.setVisible(false);
        juce::Component::unfocusAllComponents();   // the search box held the keyboard
        scaledUi->repaint();
    };
    presetBrowser.onPresetChanged = [this] { refreshPresetControls(); };

    // The keyboard always starts hidden; KEYS adds it as an extra strip under the info bar
    showKeyboardToggle.setToggleState(false, juce::dontSendNotification);
    showKeyboardToggle.setTitle("Show Keyboard");
    showKeyboardToggle.setClickingTogglesState(true);
    showKeyboardToggle.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    showKeyboardToggle.setColour(juce::TextButton::buttonOnColourId, SynthUi::accent.withAlpha(0.24f));
    showKeyboardToggle.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    showKeyboardToggle.setColour(juce::TextButton::textColourOnId, SynthUi::accent.brighter(0.25f));
    showKeyboardToggle.onClick = [this]
    {
        updateWindowConstraints();
        const int newHeight = (int) (getWidth() / getConstrainer()->getFixedAspectRatio());
        setSize(getWidth(), newHeight);
        resized();
    };

    parameterInfoLabel.setJustificationType(juce::Justification::centredLeft);
    parameterInfoLabel.setColour(juce::Label::textColourId, SynthUi::textMuted);
    parameterInfoLabel.setFont(juce::FontOptions(15.5f));
    restoreHeaderText();

    openMatrixButton.getProperties().set("mapButton", true);
    openMatrixButton.setTitle("Open the modulation matrix");
    openMatrixButton.setTooltip("Switch to the Modulation Matrix view.");
    openMatrixButton.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    openMatrixButton.setColour(juce::TextButton::textColourOffId, SynthUi::accent);
    openMatrixButton.onClick = [this] { selectViewTab(ViewTab::matrix); };
    addAndMakeVisible(openMatrixButton);

    // Header ROUTING button: opens the interactive Signal Flow + A/B/C/D routing overlay
    signalFlowButton.setClickingTogglesState(true);
    SynthUi::markAsTab(signalFlowButton);
    signalFlowButton.setTitle("Signal Routing & Flow: pick A/B/C/D chain presets or drag cables and FX across Bus A / Bus B / Post");
    signalFlowButton.setTooltip("Open Signal Routing & live Signal Flow (choose A/B/C/D presets, filter order, and parallel FX buses).");
    signalFlowButton.setColour(juce::TextButton::buttonColourId, SynthUi::panel);
    signalFlowButton.setColour(juce::TextButton::buttonOnColourId, SynthUi::accent.withAlpha(0.26f));
    signalFlowButton.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    signalFlowButton.setColour(juce::TextButton::textColourOnId, SynthUi::accent.brighter(0.28f));
    signalFlowButton.onClick = [this]
    {
        signalFlow.setVisible(signalFlowButton.getToggleState());
        resized();
    };
    signalFlow.onClose = [this]
    {
        signalFlowButton.setToggleState(false, juce::dontSendNotification);
        signalFlow.setVisible(false);
    };
    addAndMakeVisible(signalFlowButton);
    addChildComponent(signalFlow);

    // Core sub-components
    addAndMakeVisible(osc1);
    addAndMakeVisible(osc2);
    addAndMakeVisible(osc3);
    addAndMakeVisible(filter1Component);
    addAndMakeVisible(filter2Component);
    addAndMakeVisible(waveformVisualizer);
    addAndMakeVisible(lfoComponent);
    addAndMakeVisible(fxComponent);
    addAndMakeVisible(ampEnvComponent.get());
    addAndMakeVisible(filterEnvComponent.get());
    addAndMakeVisible(modEnvComponent.get());
    addAndMakeVisible(modEnv2Component.get());
    addAndMakeVisible(modEnv3Component.get());
    addAndMakeVisible(filterEnv2Component.get());
    filterEnv2LinkButton.toFront(false);
    keyboardComponent.setScrollButtonsVisible(false);   // layoutKeyboard() sizes the keys so the whole range fits
    keyboardComponent.setTitle("On-screen MIDI keyboard");
    keyboardComponent.setDescription("Click or drag across the keys to play the synth.");
    addAndMakeVisible(keyboardComponent);

    kbdPitchWheel.setTitle("Pitch Bend Wheel");
    kbdPitchWheel.setTooltip("Drag up/down to bend pitch (springs back to centre). Right-click to map Pitch Bend in the Mod Matrix.");
    kbdPitchWheel.onValueChanged = [this](float v) { audioProcessor.setUiPitchWheel(v); };
    kbdPitchWheel.onMapRequested = [this] { setActiveMapping((int) ModulationMatrix::Source::pitchBend, -1, "Pitch Bend"); };
    addAndMakeVisible(kbdPitchWheel);

    kbdModWheel.setTitle("Modulation Wheel (CC1)");
    kbdModWheel.setTooltip("Drag up/down to send MIDI Mod Wheel (CC1). Right-click to map Mod Wheel in the Mod Matrix.");
    kbdModWheel.onValueChanged = [this](float v) { audioProcessor.setUiModWheel(v); };
    kbdModWheel.onMapRequested = [this] { setActiveMapping((int) ModulationMatrix::Source::modWheel, -1, "Mod Wheel"); };
    addAndMakeVisible(kbdModWheel);

    // Pitch wheel depth: +-48 semitones (the same parameter as BEND in the PLAY row)
    for (int semitones = 0; semitones <= 48; ++semitones)
        pitchBendRangeBox.addItem(semitones == 0 ? juce::String("OFF") : juce::String::charToString((juce::juce_wchar) 0x00b1) + juce::String(semitones), semitones + 1);
    pitchBendRangeBox.setName("Pitch Bend Range");
    pitchBendRangeBox.setTitle("Pitch Bend Range");
    pitchBendRangeBox.setDescription("PITCH_BEND_RANGE");
    pitchBendRangeBox.setTooltip("Pitch wheel depth: up to +/-48 semitones up and down.");
    pitchBendRangeBox.getProperties().set("largeComboFont", true);
    pitchBendRangeBox.setJustificationType(juce::Justification::centred);
    addAndMakeVisible(pitchBendRangeBox);
    if (audioProcessor.apvts.getParameter("PITCH_BEND_RANGE") != nullptr)
        pitchBendRangeAttachment = std::make_unique<ComboAttachment>(audioProcessor.apvts, "PITCH_BEND_RANGE", pitchBendRangeBox);

    routingFlowLabel.setJustificationType(juce::Justification::centredRight);
    routingFlowLabel.setColour(juce::Label::textColourId, SynthUi::emerald);
    routingFlowLabel.setFont(juce::FontOptions(13.5f).withStyle("Bold"));
    addAndMakeVisible(routingFlowLabel);

    // Voice & Master Controls
    const auto setSliderTooltip = [](MacroSlider& control, const juce::String& tooltip)
    {
        control.slider.setTooltip(tooltip);
        control.label.setTooltip(tooltip);
        control.valueLabel.setTooltip(tooltip);
    };
    const auto setComboTooltip = [](MacroCombo& control, const juce::String& tooltip)
    {
        control.comboBox.setTooltip(tooltip);
        control.label.setTooltip(tooltip);
    };

    setupMacroCombo(voiceModeControl, "VOICE_MODE", "MODE", {"Poly", "Mono", "Legato", "Unison", "Unison Legato"});
    setComboTooltip(voiceModeControl, "Choose voice allocation: Poly, Mono, Legato, or Unison.");
    setupMacroSlider(voiceCountControl, "VOICE_COUNT", "VOICES", SynthUi::accent);
    setSliderTooltip(voiceCountControl, "Maximum polyphony in Poly mode, or unison stack size in Unison modes.");
    setupMacroCombo(notePriorityControl, "NOTE_PRIORITY", "PRIORITY", {"Last", "Low", "High"});
    setComboTooltip(notePriorityControl, "Choose which held note plays in Mono or Legato mode.");
    setupMacroSlider(velocityControl, "VELOCITY_SENSITIVITY", "VEL", SynthUi::accent);
    setSliderTooltip(velocityControl, "Scale how strongly note velocity affects amplitude and mapped targets.");
    setupMacroSlider(glideControl, "GLIDE_TIME", "GLIDE", SynthUi::accent);
    setSliderTooltip(glideControl, "Portamento time for pitch glides between consecutive notes.");
    setupMacroSlider(bendControl, "PITCH_BEND_RANGE", "BEND", SynthUi::accent);
    setSliderTooltip(bendControl, "Pitch bend wheel range in semitones.");
    setupMacroSlider(masterGainControl, "MASTER_GAIN_DB", "GAIN", SynthUi::emerald);
    setSliderTooltip(masterGainControl, "Master output level in decibels.");
    setupMacroSlider(masterPanControl, "MASTER_PAN", "PAN", SynthUi::emerald);
    setSliderTooltip(masterPanControl, "Master stereo balance left to right.");
    setupMacroSlider(masterWidthControl, "MASTER_WIDTH", "WIDE", SynthUi::emerald);
    setSliderTooltip(masterWidthControl, "Master stereo width from mono to wide.");
    setupMacroToggle(masterLimiterControl, "MASTER_LIMITER", "LIM", SynthUi::emerald);
    masterLimiterControl.button.setTooltip("Soft-clipping safety limiter on the master output.");
    setupMacroToggle(bassMonoControl, "MASTER_BASS_MONO", "B.MONO", SynthUi::emerald);
    bassMonoControl.button.setTitle("Bass Mono");
    bassMonoControl.button.setTooltip("Bass Mono: everything below B FREQ is summed to the centre");
    setupMacroSlider(bassMonoFreqControl, "MASTER_BASS_MONO_FREQ", "B FREQ", SynthUi::emerald);
    setSliderTooltip(bassMonoFreqControl, "Crossover frequency below which Bass Mono sums audio to centre.");
    setupMacroSlider(modWheelControl, "MOD_WHEEL_DEPTH", "WHEEL", SynthUi::violet);
    setSliderTooltip(modWheelControl, "Mod wheel amount (CC1): scale modulation depth for Wheel routes.");
    setupMapButton(modWheelMapButton, "Map Mod Wheel");
    modWheelMapButton.setButtonText("MAP");
    modWheelMapButton.getProperties().set("mapSource", (int) ModulationMatrix::Source::modWheel);
    modWheelMapButton.onClick = [this]
    {
        if (modWheelMapButton.getToggleState())
            setActiveMapping((int) ModulationMatrix::Source::modWheel, -1, "MOD WHEEL");
        else
            setActiveMapping((int) ModulationMatrix::Source::none, -1, {});
    };
    setupMacroSlider(unisonDetuneControl, "VOICE_UNISON_DETUNE", "U DET", SynthUi::accent);
    setSliderTooltip(unisonDetuneControl, "Pitch spread between stacked unison voices.");
    setupMacroSlider(unisonWidthControl,  "VOICE_UNISON_WIDTH",  "U WIDE", SynthUi::accent);
    setSliderTooltip(unisonWidthControl, "Stereo pan spread across stacked unison voices.");

    // Chord Generator: expands played, arpeggiated, or sequenced notes into selectable chords
    setupMacroToggle(chordEnableControl, "CHORD_ENABLE", "CHORD", SynthUi::emerald);
    chordEnableControl.button.setTitle("Chord Mode: trigger full chords from single notes, ARP, or SEQ");
    chordEnableControl.button.setTooltip("Play chords from single keys, the Arpeggiator, or the Sequencer (automatically engages polyphony).");
    setupMacroCombo(chordTypeControl, "CHORD_TYPE", "VOICING", SkiftAudioProcessor::getChordTypeNames());
    setComboTooltip(chordTypeControl, "Choose the chord voicing played when CHORD mode is active.");

    // Microtuning: picking a scale switches microtuning on, "Default Scale" switches it off
    setupMacroCombo(tuningScaleControl, "TUNING_SCALE", "MICROSCALE", Microtuning::getScaleNames());
    setComboTooltip(tuningScaleControl, "Select a microtuning scale; Default Scale uses 12-TET.");
    tuningScaleControl.comboBox.onChange = [this]
    {
        const bool wantMicro = tuningScaleControl.comboBox.getSelectedItemIndex() > 0;
        if (auto* p = audioProcessor.apvts.getParameter("TUNING_MICRO_ENABLE"))
            if ((p->getValue() >= 0.5f) != wantMicro)
                p->setValueNotifyingHost(wantMicro ? 1.0f : 0.0f);
    };
    setupMacroSlider(tuningTransposeControl, "TUNING_TRANSPOSE", "TRANS", SynthUi::amber);
    setSliderTooltip(tuningTransposeControl, "Global pitch transposition in semitones.");
    auto setupTuneOctBtn = [this](juce::TextButton& btn, const juce::String& name, const juce::String& tip, float delta)
    {
        btn.setName(name);
        btn.setTitle(name);
        btn.setTooltip(tip);
        btn.setDescription(tip);
        btn.getProperties().set("mapButton", true);
        btn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        btn.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        btn.onClick = [this, delta]
        {
            if (auto* p = audioProcessor.apvts.getParameter("TUNING_TRANSPOSE"))
            {
                const auto& range = p->getNormalisableRange();
                const float cur = p->convertFrom0to1(p->getValue());
                const float next = range.snapToLegalValue(juce::jlimit(range.start, range.end, cur + delta));
                if (next != cur)
                {
                    p->beginChangeGesture();
                    p->setValueNotifyingHost(p->convertTo0to1(next));
                    p->endChangeGesture();
                }
            }
        };
        scaledUi->addAndMakeVisible(btn);
    };
    setupTuneOctBtn(tuneOctaveDownButton, "Transpose -12", "Lower global transpose by 12 semitones.", -12.0f);
    setupTuneOctBtn(tuneOctaveUpButton,   "Transpose +12", "Raise global transpose by 12 semitones.",  12.0f);
    setupMacroSlider(tuningFineControl,      "TUNING_FINE",      "FINE", SynthUi::amber);
    setSliderTooltip(tuningFineControl, "Global fine tuning offset in cents.");
    setupMacroSlider(masterPitchControl, "MASTER_PITCH", "PITCH", SynthUi::amber);
    setSliderTooltip(masterPitchControl, "Master pitch in semitones. It moves sounding notes too, so it can be automated "
                                         "and modulated from the MATRIX.");

    // Filter routing control (per-filter Env/Drive/Fat/Keytrack/Vel are inside Filter 1 & Filter 2)
    setupMacroCombo(filterRoutingControl, "FILTER_ROUTING", "FLOW", {"Parallel", "F1 > F2", "F2 > F1"});
    setComboTooltip(filterRoutingControl, "Choose Parallel or series routing (F1 > F2, F2 > F1).");
    filterRoutingControl.comboBox.onChange = [this] { updateRoutingFlowLabel(); };
    setupMacroSlider(filterMixControl, "FILTER_MIX", "F1 / F2", SynthUi::amber);
    setSliderTooltip(filterMixControl, "Balance between Filter 1 and Filter 2 in Parallel mode.");
    setupMacroSlider(filter1LevelControl, "FILTER1_LEVEL", "F1 VOL", SynthUi::amber);
    setSliderTooltip(filter1LevelControl, "Output level of Filter 1.");
    setupMacroSlider(filter2LevelControl, "FILTER2_LEVEL", "F2 VOL", SynthUi::amber);
    setSliderTooltip(filter2LevelControl, "Output level of Filter 2.");
    setupMacroToggle(filter2InvertControl, "FILTER2_INVERT", "F2 INV", SynthUi::amber);
    filter2InvertControl.button.setDescription("Flips Filter 2's polarity. Try it when the two filters sound thin together.");

    // Macros 1-4
    const std::array<juce::Colour, 4> macroColours {
        SynthUi::accent, SynthUi::violet, SynthUi::amber, SynthUi::emerald
    };
    for (int i = 0; i < ModulationMatrix::macroCount; ++i)
    {
        const auto n = juce::String(i + 1);
        setupMacroSlider(macroControls[(size_t) i], ModulationMatrix::macroParameterIds[(size_t) i],
                         "M" + n, macroColours[(size_t) i]);
        setSliderTooltip(macroControls[(size_t) i],
                         "Macro " + n + " knob: modulate any mapped parameters simultaneously.");
        auto& mapBtn = macroMapButtons[(size_t) i];
        setupMapButton(mapBtn, "Map Macro " + n);
        mapBtn.onClick = [this, i]
        {
            if (macroMapButtons[(size_t) i].getToggleState())
                setActiveMapping((int) ModulationMatrix::Source::macro1 + i, -1,
                                 "MACRO " + juce::String(i + 1));
            else
                setActiveMapping((int) ModulationMatrix::Source::none, -1, {});
        };
    }

    // 8-Route Modulation Matrix
    const auto sourceNames = ModulationMatrix::sourceNames();
    const auto destNames = ModulationMatrix::destinationNames();
    for (int i = 0; i < ModulationMatrix::routeCount; ++i)
    {
        const auto n = juce::String(i + 1);
        auto& src = matrixSourceControls[(size_t) i];
        auto& dst = matrixDestinationControls[(size_t) i];
        auto& amt = matrixAmountControls[(size_t) i];
        auto& lbl = matrixRouteLabels[(size_t) i];
        auto& mapBtn = matrixMapButtons[(size_t) i];
        auto& clrBtn = matrixClearButtons[(size_t) i];

        setupMacroCombo(src, ModulationMatrix::sourceParameterIds[(size_t) i], "SOURCE", sourceNames);
        setComboTooltip(src, "Select the modulation source for matrix route " + n + ".");
        setupMacroCombo(dst, ModulationMatrix::destinationParameterIds[(size_t) i], "DESTINATION", destNames);
        setComboTooltip(dst, "Select the target parameter for matrix route " + n + ".");
        setupMacroSlider(amt, ModulationMatrix::amountParameterIds[(size_t) i], "AMOUNT", SynthUi::violet);
        setSliderTooltip(amt, "Route " + n + " modulation depth (bipolar or unipolar).");

        lbl.setText("R" + n, juce::dontSendNotification);
        lbl.setTitle("Matrix Route " + n);
        lbl.setTooltip("Modulation matrix slot " + n + ".");
        lbl.setJustificationType(juce::Justification::centred);
        lbl.setColour(juce::Label::textColourId, SynthUi::amber);
        lbl.setFont(juce::FontOptions(15.5f).withStyle("Bold"));
        addAndMakeVisible(lbl);

        setupMapButton(mapBtn, "Map route " + n);
        mapBtn.onClick = [this, i, n]
        {
            if (! matrixMapButtons[(size_t) i].getToggleState())
            {
                setActiveMapping((int) ModulationMatrix::Source::none, -1, {});
                return;
            }
            const int srcIdx = matrixSourceControls[(size_t) i].comboBox.getSelectedItemIndex();
            if (srcIdx == (int) ModulationMatrix::Source::none)
            {
                matrixMapButtons[(size_t) i].setToggleState(false, juce::dontSendNotification);
                parameterInfoLabel.setText("MATRIX R" + n + " // Select a source first", juce::dontSendNotification);
                return;
            }
            setActiveMapping(srcIdx, i, "MATRIX R" + n);
        };

        clrBtn.setButtonText("X");
        clrBtn.setTitle("Clear modulation route " + n);
        clrBtn.setTooltip("Reset route " + n + " source, destination, and amount.");
        clrBtn.getProperties().set("mapButton", true);
        clrBtn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        clrBtn.setColour(juce::TextButton::textColourOffId, SynthUi::coral);
        clrBtn.onClick = [this, i] { clearRoute(i); updateMatrixSummaryButton(); };
        addAndMakeVisible(clrBtn);

        // UNI / BI: flips the route between sweeping from the knob value and swinging around it
        auto& polBtn = matrixPolarityButtons[(size_t) i];
        polBtn.getProperties().set("mapButton", true);
        polBtn.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        polBtn.setColour(juce::TextButton::buttonOnColourId, SynthUi::controlActive);
        polBtn.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        polBtn.setColour(juce::TextButton::textColourOnId, SynthUi::violet.brighter(0.3f));
        polBtn.setTitle("Route " + n + " polarity");
        SynthUi::markAsTab(polBtn);
        polBtn.onClick = [this, i]
        {
            setRoutePolarity(i, isRouteBipolar(i, currentSourceStates()) ? ModulationMatrix::RoutePolarity::unipolar
                                                                           : ModulationMatrix::RoutePolarity::bipolar);
        };
        addAndMakeVisible(polBtn);
        if (auto* polarityParameter = audioProcessor.apvts.getParameter(ModulationMatrix::polarityParameterIds[(size_t) i]))
            polarityAttachments.push_back(std::make_unique<juce::ParameterAttachment>(
                *polarityParameter, [this] (float) { refreshRoutePolarityButtons(); }));

        src.comboBox.onChange = [this, i, n]
        {
            updateMatrixSummaryButton();
            refreshRoutePolarityButtons();
            if (activeMappingRoute != i) return;
            const int srcIdx = matrixSourceControls[(size_t) i].comboBox.getSelectedItemIndex();
            if (srcIdx == (int) ModulationMatrix::Source::none)
                setActiveMapping((int) ModulationMatrix::Source::none, -1, {});
            else
                setActiveMapping(srcIdx, i, "MATRIX R" + n);
        };
    }

    auto setupHeading = [this](juce::Label& l, const juce::String& text)
    {
        l.setText(text, juce::dontSendNotification);
        l.setJustificationType(juce::Justification::centred);
        l.setColour(juce::Label::textColourId, SynthUi::textMuted);
        l.setFont(juce::FontOptions(15.5f).withStyle("Bold"));
        l.setInterceptsMouseClicks(false, false);
        addAndMakeVisible(l);
    };
    setupHeading(matrixSourceHeading, "SOURCE");
    setupHeading(matrixDestinationHeading, "DESTINATION");
    setupHeading(matrixAmountHeading, "AMOUNT");

    // A route left on "Source" follows its LFO's UNI toggle, so the switches are redrawn when that changes
    for (const auto* id : { "LFO_UNIPOLAR", "LFO2_UNIPOLAR" })
        if (auto* parameter = audioProcessor.apvts.getParameter(id))
            polarityAttachments.push_back(std::make_unique<juce::ParameterAttachment>(
                *parameter, [this] (float) { refreshRoutePolarityButtons(); }));
    polarityButtonFollower = std::make_unique<PolarityButtonFollower>(*this);
    refreshRoutePolarityButtons();

    const auto updateVoiceStates = [this]()
    {
        // VOICES is the polyphony in Poly and the stack size in the unison modes; mono and legato use one voice
        const int mode = voiceModeControl.comboBox.getSelectedItemIndex();
        const bool isPoly = mode == 0;
        const bool isUnison = mode >= 3;
        const auto enableSlider = [](MacroSlider& control, bool enabled)
        {
            control.slider.setEnabled(enabled);
            control.label.setEnabled(enabled);
            control.valueLabel.setEnabled(enabled);
        };
        enableSlider(voiceCountControl, isPoly || isUnison);
        enableSlider(unisonDetuneControl, isPoly || isUnison);
        enableSlider(unisonWidthControl, isPoly || isUnison);
        notePriorityControl.comboBox.setEnabled(! isPoly);
        notePriorityControl.label.setEnabled(! isPoly);
    };
    voiceModeControl.comboBox.onChange = updateVoiceStates;
    updateVoiceStates();
    updateRoutingFlowLabel();

    // Presets wiring
    auto& presetManager = audioProcessor.getPresetManager();
    presetManager.addChangeListener(this);
    presetSelector.onChange = [this]
    {
        const int idx = presetSelector.getSelectedId() - 1;
        if (idx >= 0)
            if (const auto r = audioProcessor.getPresetManager().loadPreset(idx); r.failed())
            {
                refreshPresetControls();
                showPresetError(r);
            }
        updateMatrixSummaryButton();
    };
    presetPrevButton.onClick = [this]
    {
        if (const auto r = audioProcessor.getPresetManager().loadPrevious(); r.failed())
            showPresetError(r);
        updateMatrixSummaryButton();
    };
    presetNextButton.onClick = [this]
    {
        if (const auto r = audioProcessor.getPresetManager().loadNext(); r.failed())
            showPresetError(r);
        updateMatrixSummaryButton();
    };
    presetSaveAsButton.onClick = [this] { showPresetBrowser(true); };

    moveEditorChildrenToScaledUi();
    ringOverlay = std::make_unique<RingOverlay>(*this);
    scaledUi->addAndMakeVisible(*ringOverlay);
    backlightOverlay = std::make_unique<BacklightOverlay>(*this);
    addAndMakeVisible(*backlightOverlay);
    seasonalOverlay = std::make_unique<SeasonalOverlay>(*this);
    addAndMakeVisible(*seasonalOverlay);
    if (resizableCorner != nullptr)
    {
        backlightOverlay->toBehind(resizableCorner.get());
        seasonalOverlay->toBehind(resizableCorner.get());
    }
    configureSliderPopups(*scaledUi);
    mappableSliders.clear();
    mappableDestinations.clear();
    mappableIds.clear();
    mappableWasRouted.clear();
    collectMappableSliders(*scaledUi);
    modulationMappingRepaintTimer = std::make_unique<ModulationMappingRepaintTimer>(*this);
    addMouseListener(this, true);

    // The start-up light sweep runs for the first editor of a session (not in ECO); it starts on the
    // first frame the window is really drawn, so the opening of the window does not swallow it.
    static bool startupSweepPlayed = false;
    if (! startupSweepPlayed && ! UiFrameRate::eco.load(std::memory_order_relaxed))
    {
        startupSweepPlayed = true;
        startupSweep = std::make_unique<juce::VBlankAttachment>(scaledUi.get(), [this] { startupSweepFrame(); });
    }

    lfoComponent.onModulatorFocused = [this] (int source) { focusModulator(source); };
    for (auto* osc : { &osc1, &osc2, &osc3 })
        osc->playedNote = [this]
        {
            return OscComponent::PlayedNote { audioProcessor.getLastStartedNote(), audioProcessor.getNoteStartSerial(),
                                              audioProcessor.getActiveVoiceCount() > 0 };
        };
    lfoComponent.onExpandChanged = [this] (bool)
    {
        updatePageVisibility();
        resized();
        scaledUi->repaint();
    };
    selectEnvTab(EnvTab::amp);
    selectViewTab(ViewTab::synth);
    SynthUi::makeSwitchesRespondOnPress(*this);

    updateWindowConstraints();
    const int initialZoom = juce::jlimit(50, 200, SynthUi::uiZoomPercent);
    setSize(juce::roundToInt((double) baseWidth * (double) initialZoom / 100.0),
            juce::roundToInt((double) baseHeight * (double) initialZoom / 100.0));

    if (const auto r = presetManager.refresh(); r.failed())
        showPresetError(r);
    refreshPresetControls();
    updateMatrixSummaryButton();
    waveformVisualizer.setActive(dockShown());
    applyTheme();
}

void SkiftAudioProcessorEditor::applyZoomPercent(int percent)
{
    const int clamped = juce::jlimit(50, 200, percent);
    SynthUi::uiZoomPercent = clamped;
    const int logicalH = showKeyboardToggle.getToggleState() ? (baseHeight + keyboardHeight) : baseHeight;
    const int targetW = juce::roundToInt((double) baseWidth * (double) clamped / 100.0);
    const int targetH = juce::roundToInt((double) logicalH * (double) clamped / 100.0);
    updateWindowConstraints();
    setSize(targetW, targetH);
    settingsOverlay.setCurrentZoomPercent(clamped);
}

void SkiftAudioProcessorEditor::setSettingsVisible(bool show)
{
    if (show)
    {
        settingsOverlay.syncFromState();
        settingsOverlay.setCurrentZoomPercent(juce::roundToInt(uiScale * 100.0f));
        settingsOverlay.applyTheme();
    donateOverlay.applyTheme();
        settingsOverlay.setBounds(scaledUi->getLocalBounds());
        settingsOverlay.setVisible(true);
        settingsOverlay.toFront(true);
        parameterInfoLabel.toFront(false);
    }
    else
    {
        settingsOverlay.setVisible(false);
    }
    settingsButton.setToggleState(show, juce::dontSendNotification);
    // The overlay covers the whole page: the scope stops reading and drawing under it
    waveformVisualizer.setActive(! show && isVisible() && waveformVisualizer.isVisible());
    scaledUi->repaint();
}

void SkiftAudioProcessorEditor::setDonateVisible(bool show)
{
    if (show)
    {
        if (settingsOverlay.isVisible())
            setSettingsVisible(false);
        donateOverlay.applyTheme();
        donateOverlay.setBounds(scaledUi->getLocalBounds());
        donateOverlay.setVisible(true);
        donateOverlay.toFront(true);
        parameterInfoLabel.toFront(false);
    }
    else
    {
        donateOverlay.setVisible(false);
    }
    donateButton.setToggleState(show, juce::dontSendNotification);
    // The overlay covers the whole page: the scope stops reading and drawing under it
    waveformVisualizer.setActive(! show && isVisible() && waveformVisualizer.isVisible());
    scaledUi->repaint();
}

void SkiftAudioProcessorEditor::applyTheme()
{
    lastAppliedThemeVersion = SynthUi::themeVersion;
    bassLookAndFeel.applyThemeColours();
    sendLookAndFeelChange();

    auto styleBtn = [](juce::TextButton& b, juce::Colour accentCol)
    {
        b.setColour(juce::TextButton::buttonColourId, SynthUi::control);
        b.setColour(juce::TextButton::buttonOnColourId, accentCol.withAlpha(SynthUi::isLightTheme ? 0.24f : 0.28f));
        b.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        b.setColour(juce::TextButton::textColourOnId, SynthUi::isLightTheme ? accentCol.darker(0.35f) : accentCol.brighter(0.28f));
    };

    styleBtn(filterEnv2LinkButton, SynthUi::amber);
    styleBtn(ecoButton, SynthUi::emerald);
    styleBtn(dockButton, SynthUi::violet);
    dockButton.setColour(juce::TextButton::textColourOffId, SynthUi::text);
    styleBtn(showKeyboardToggle, SynthUi::accent);
    showKeyboardToggle.setColour(juce::TextButton::textColourOffId, SynthUi::text);
    styleBtn(signalFlowButton, SynthUi::accent);
    signalFlowButton.setColour(juce::TextButton::buttonColourId, SynthUi::panel);
    signalFlowButton.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    styleBtn(settingsButton, SynthUi::accent);
    settingsButton.setColour(juce::TextButton::textColourOffId, SynthUi::text);
    styleBtn(updateButton, SynthUi::emerald);
    styleBtn(donateButton, SynthUi::amber);
    donateButton.setColour(juce::TextButton::buttonColourId, SynthUi::amber.withAlpha(SynthUi::isLightTheme ? 0.16f : 0.18f));
    donateButton.setColour(juce::TextButton::textColourOffId,
                           SynthUi::isLightTheme ? SynthUi::amber.darker(0.40f) : SynthUi::amber.brighter(0.28f));
    for (auto* iconBtn : { &presetBrowseButton, &presetSaveAsButton, &undoButton, &redoButton })
    {
        iconBtn->setColour(juce::TextButton::buttonColourId, SynthUi::control);
        iconBtn->setColour(juce::TextButton::textColourOffId, SynthUi::text);
    }
    openMatrixButton.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    openMatrixButton.setColour(juce::TextButton::textColourOffId,
                               SynthUi::isLightTheme ? SynthUi::accent.darker(0.35f) : SynthUi::accent);
    styleBtn(chordEnableControl.button, SynthUi::emerald);

    parameterInfoLabel.setColour(juce::Label::textColourId, SynthUi::textMuted);
    modEnvLegacyLabel.setColour(juce::Label::textColourId, SynthUi::violet.brighter(0.3f));
    routingFlowLabel.setColour(juce::Label::textColourId, SynthUi::emerald);

    headerFxLock.setLockedColour(SynthUi::violet);

    // Re-tint macros, voice controls & matrix controls
    const std::array<juce::Colour, 4> macroCols { SynthUi::accent, SynthUi::violet, SynthUi::amber, SynthUi::emerald };
    for (size_t i = 0; i < macroControls.size(); ++i)
    {
        macroControls[i].slider.setColour(juce::Slider::rotarySliderFillColourId, macroCols[i]);
        macroControls[i].slider.setColour(juce::Slider::thumbColourId, macroCols[i].brighter(0.25f));
        macroControls[i].label.setColour(juce::Label::textColourId, SynthUi::textMuted);
        macroControls[i].valueLabel.setColour(juce::Label::textColourId, SynthUi::text);
        styleBtn(macroMapButtons[i], SynthUi::violet);
    }

    auto tintMacro = [](MacroSlider& m, juce::Colour col)
    {
        m.slider.setColour(juce::Slider::rotarySliderFillColourId, col);
        m.slider.setColour(juce::Slider::thumbColourId, col.brighter(0.25f));
        m.label.setColour(juce::Label::textColourId, SynthUi::textMuted);
        m.valueLabel.setColour(juce::Label::textColourId, SynthUi::text);
    };
    tintMacro(voiceCountControl, SynthUi::emerald);
    tintMacro(velocityControl, SynthUi::emerald);
    tintMacro(glideControl, SynthUi::emerald);
    tintMacro(bendControl, SynthUi::emerald);
    tintMacro(masterGainControl, SynthUi::accent);
    tintMacro(masterPanControl, SynthUi::accent);
    tintMacro(masterWidthControl, SynthUi::accent);
    tintMacro(bassMonoFreqControl, SynthUi::accent);
    tintMacro(modWheelControl, SynthUi::violet);
    tintMacro(unisonDetuneControl, SynthUi::emerald);
    tintMacro(unisonWidthControl, SynthUi::emerald);
    tintMacro(tuningTransposeControl, SynthUi::emerald);
    for (auto* b : { &tuneOctaveDownButton, &tuneOctaveUpButton })
    {
        b->setColour(juce::TextButton::buttonColourId, SynthUi::control);
        b->setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    }
    tintMacro(tuningFineControl, SynthUi::emerald);
    tintMacro(masterPitchControl, SynthUi::emerald);
    tintMacro(filterMixControl, SynthUi::amber);
    tintMacro(filter1LevelControl, SynthUi::amber);
    tintMacro(filter2LevelControl, SynthUi::amber);
    styleBtn(masterLimiterControl.button, SynthUi::emerald);
    styleBtn(bassMonoControl.button, SynthUi::accent);
    styleBtn(filter2InvertControl.button, SynthUi::amber);
    styleBtn(modWheelMapButton, SynthUi::violet);
    styleBtn(modEnvMapButton, SynthUi::violet);

    for (auto* c : { &voiceModeControl, &notePriorityControl, &tuningScaleControl, &filterRoutingControl })
        c->label.setColour(juce::Label::textColourId, SynthUi::textMuted);

    matrixSourceHeading.setColour(juce::Label::textColourId, SynthUi::textMuted);
    matrixDestinationHeading.setColour(juce::Label::textColourId, SynthUi::textMuted);
    matrixAmountHeading.setColour(juce::Label::textColourId, SynthUi::textMuted);
    for (int r = 0; r < ModulationMatrix::routeCount; ++r)
    {
        matrixRouteLabels[(size_t) r].setColour(juce::Label::textColourId, SynthUi::amber);
        matrixClearButtons[(size_t) r].setColour(juce::TextButton::buttonColourId, SynthUi::control);
        matrixClearButtons[(size_t) r].setColour(juce::TextButton::textColourOffId, SynthUi::coral);
        styleBtn(matrixPolarityButtons[(size_t) r], SynthUi::violet);
        styleBtn(matrixMapButtons[(size_t) r], SynthUi::violet);
        tintMacro(matrixAmountControls[(size_t) r], SynthUi::amber);
    }

    restyleViewTabs();
    restyleEnvTabs();
    if (! SynthUi::showTooltips)
        restoreHeaderText();

    // Cascade theme to every modular sub-component
    osc1.applyTheme();
    osc2.applyTheme();
    osc3.applyTheme();
    filter1Component.applyTheme();
    filter2Component.applyTheme();
    if (ampEnvComponent)    ampEnvComponent->applyTheme(SynthUi::accent);
    if (filterEnvComponent) filterEnvComponent->applyTheme(SynthUi::amber);
    // In Studio Hardware, amber is sky blue and coral is warm red — RGB-mixing them cancels to grey.
    // Use vivid cyan (emerald) there so Filter 2's envelope clearly reads as active once LINK F1 is off.
    const auto filterEnv2Colour = SynthUi::isHardwareSkin()
        ? SynthUi::emerald
        : SynthUi::amber.interpolatedWith(SynthUi::coral, 0.35f);
    if (filterEnv2Component) filterEnv2Component->applyTheme(filterEnv2Colour);
    if (modEnvComponent)    modEnvComponent->applyTheme(SynthUi::violet);
    if (modEnv2Component)   modEnv2Component->applyTheme(modulationSourceColour((int) ModulationMatrix::Source::modEnvelope2));
    if (modEnv3Component)   modEnv3Component->applyTheme(modulationSourceColour((int) ModulationMatrix::Source::modEnvelope3));
    fxComponent.applyTheme();
    lfoComponent.applyTheme();
    presetBrowser.applyTheme();
    signalFlow.applyTheme();
    settingsOverlay.applyTheme();
    donateOverlay.applyTheme();
    kbdPitchWheel.setAccentColour(SynthUi::coral);
    kbdModWheel.setAccentColour(SynthUi::accent);

    // Force fresh schematic / contour backdrop render
    backdrop = {};
    if (scaledUi != nullptr)
        scaledUi->repaint();
    if (backlightOverlay != nullptr)
        backlightOverlay->repaint();
    if (seasonalOverlay != nullptr)
        seasonalOverlay->repaint();
    repaint();
}

void SkiftAudioProcessorEditor::configureForSnapshot(int viewTabIndex,
                                                              int lfoTabIndex,
                                                              bool arpSeqMode,
                                                              int glitchPageIdx,
                                                              int userRowIdx,
                                                              bool expandLfo,
                                                              bool showDock,
                                                              bool showFlow,
                                                              bool showPresets,
                                                              bool showSettings)
{
    setSettingsVisible(false);
    presetBrowser.setVisible(false);
    signalFlow.setVisible(false);
    signalFlowButton.setToggleState(false, juce::dontSendNotification);

    setDockShown(showDock);
    selectViewTab(static_cast<ViewTab>(juce::jlimit(0, 2, viewTabIndex)));

    if (lfoTabIndex >= 0)
        lfoComponent.selectTabForSnapshot(lfoTabIndex, arpSeqMode, glitchPageIdx, userRowIdx);

    if (lfoComponent.isExpanded() != expandLfo)
    {
        lfoComponent.setExpanded(expandLfo);
        if (lfoComponent.onExpandChanged != nullptr)
            lfoComponent.onExpandChanged(expandLfo);
    }

    if (showFlow)
    {
        signalFlowButton.setToggleState(true, juce::dontSendNotification);
        signalFlow.setVisible(true);
    }
    if (showPresets)
        showPresetBrowser(false);
    if (showSettings)
        setSettingsVisible(true);

    updatePageVisibility();
    resized();
    if (scaledUi != nullptr)
        scaledUi->repaint();
    repaint();
}

void SkiftAudioProcessorEditor::setDockShown(bool shouldShow)
{
    dockButton.setToggleState(shouldShow, juce::dontSendNotification);
    audioProcessor.apvts.state.setProperty("uiDock", shouldShow, nullptr);
    // A scope opened over the page belongs to the dock: it closes with it
    if (! shouldShow && waveformVisualizer.isExpanded())
        waveformVisualizer.collapse();
    updatePageVisibility();
    waveformVisualizer.setActive(shouldShow && isVisible());
    resized();
    scaledUi->repaint();
}

SkiftAudioProcessorEditor::~SkiftAudioProcessorEditor()
{
    startupSweep.reset();
    waveformVisualizer.setActive(false);
    removeMouseListener(this);
    audioProcessor.getPresetManager().removeChangeListener(this);
    setLookAndFeel(nullptr);
}

void SkiftAudioProcessorEditor::visibilityChanged()
{
    waveformVisualizer.setActive(isVisible() && waveformVisualizer.isVisible());
}

void SkiftAudioProcessorEditor::changeListenerCallback(juce::ChangeBroadcaster* source)
{
    if (source == &audioProcessor.getPresetManager())
    {
        refreshPresetControls();
        syncSectionLockButtons();
        updateMatrixSummaryButton();
    }
}

void SkiftAudioProcessorEditor::syncSectionLockButtons()
{
    const bool locked = audioProcessor.getPresetManager().isSectionLocked(PresetManager::LockSection::fxRack);
    headerFxLock.setToggleState(locked, juce::dontSendNotification);
    lfoComponent.syncLockState();
}

void SkiftAudioProcessorEditor::refreshPresetControls()
{
    auto& pm = audioProcessor.getPresetManager();
    const auto& presets = pm.getPresets();
    const int currentIdx = pm.getCurrentPresetIndex();
    const bool dirty = pm.isDirty();

    presetSelector.clear(juce::dontSendNotification);
    // One sub-menu per category, the same grouping the preset browser shows; user presets under "User"
    juce::StringArray groupNames;
    std::vector<juce::PopupMenu> groups;
    for (size_t i = 0; i < presets.size(); ++i)
    {
        auto displayName = presets[i].name;
        if ((int) i == currentIdx && dirty)
            displayName += " *";

        const auto group = presets[i].origin == PresetManager::Origin::user ? juce::String("User")
                                                                           : PresetManager::displayCategory(presets[i]);
        int index = groupNames.indexOf(group);
        if (index < 0)
        {
            index = groupNames.size();
            groupNames.add(group);
            groups.emplace_back();
        }
        groups[(size_t) index].addItem((int) i + 1, displayName, true, (int) i == currentIdx);
    }

    juce::StringArray sortedNames(groupNames);
    sortedNames.sortNatural();
    sortedNames.removeString("User");
    if (groupNames.contains("User"))
        sortedNames.add("User");   // the player's own presets last
    for (const auto& name : sortedNames)
        presetSelector.getRootMenu()->addSubMenu(name, groups[(size_t) groupNames.indexOf(name)]);

    if (juce::isPositiveAndBelow(currentIdx, (int) presets.size()))
        presetSelector.setSelectedId(currentIdx + 1, juce::dontSendNotification);
    else
    {
        presetSelector.setSelectedId(0, juce::dontSendNotification);
        presetSelector.setTextWhenNothingSelected(dirty ? "Custom *" : "Custom");
    }

    const bool hasPresets = ! presets.empty();
    presetPrevButton.setEnabled(hasPresets);
    presetNextButton.setEnabled(hasPresets);
}

void SkiftAudioProcessorEditor::showPresetError(const juce::Result& result)
{
    if (result.wasOk()) return;
    juce::AlertWindow::showMessageBoxAsync(juce::AlertWindow::WarningIcon,
                                           "Preset error", result.getErrorMessage(), "OK", this);
}

void SkiftAudioProcessorEditor::showPresetBrowser(bool openSaveForm)
{
    presetBrowser.setBounds(viewBodyBounds);
    presetBrowser.setVisible(true);   // resets the panel, so the save form is opened afterwards
    presetBrowser.toFront(true);
    if (openSaveForm)
        presetBrowser.openSaveAs();
}

//==============================================================================
void SkiftAudioProcessorEditor::setupMacroSlider(MacroSlider& control,
                                                          const juce::String& parameterId,
                                                          const juce::String& labelText,
                                                          juce::Colour accentColour)
{
    const auto* param = audioProcessor.apvts.getParameter(parameterId);
    const auto name = param != nullptr ? param->getName(80) : labelText;
    control.slider.setName(name);
    control.slider.setTitle(name);
    control.slider.setDescription(parameterId);
    control.slider.setSliderStyle(juce::Slider::RotaryHorizontalVerticalDrag);
    control.slider.setTextBoxStyle(juce::Slider::NoTextBox, false, 0, 0);
    if (! accentColour.isTransparent())
        control.slider.setColour(juce::Slider::rotarySliderFillColourId, accentColour);

    control.label.setText(labelText, juce::dontSendNotification);
    control.label.setTitle(name);
    control.valueLabel.setTitle(name);
    if (const auto tip = control.slider.getTooltip(); tip.isNotEmpty())
    {
        control.label.setTooltip(tip);
        control.valueLabel.setTooltip(tip);
    }
    control.label.setJustificationType(juce::Justification::centred);
    control.label.setColour(juce::Label::textColourId, SynthUi::textMuted);
    control.label.setFont(juce::FontOptions(13.5f));   // the same size as every other knob label
    control.label.setMinimumHorizontalScale(0.55f);

    control.valueLabel.setJustificationType(juce::Justification::centred);
    control.valueLabel.setColour(juce::Label::textColourId, SynthUi::text);
    control.valueLabel.setFont(juce::FontOptions(14.5f).withStyle("Bold"));
    control.valueLabel.setMinimumHorizontalScale(0.55f);

    addAndMakeVisible(control.slider);
    addAndMakeVisible(control.label);
    addAndMakeVisible(control.valueLabel);

    if (param != nullptr)
        control.attachment = std::make_unique<SliderAttachment>(audioProcessor.apvts, parameterId, control.slider);

    auto* ptr = &control;
    control.slider.onValueChange = [this, ptr, parameterId] { updateMacroSliderReadout(*ptr, parameterId); };
    updateMacroSliderReadout(control, parameterId);
}

void SkiftAudioProcessorEditor::setupMacroCombo(MacroCombo& control,
                                                         const juce::String& parameterId,
                                                         const juce::String& labelText,
                                                         const juce::StringArray& items)
{
    const auto* param = audioProcessor.apvts.getParameter(parameterId);
    const auto name = param != nullptr ? param->getName(80) : labelText;
    control.comboBox.setName(name);
    control.comboBox.setTitle(name);
    control.comboBox.setDescription(parameterId);
    control.comboBox.getProperties().set("compactComboFont", true);
    control.comboBox.setJustificationType(juce::Justification::centred);
    for (int i = 0; i < items.size(); ++i)
        control.comboBox.addItem(items[i], i + 1);

    control.label.setText(labelText, juce::dontSendNotification);
    control.label.setTitle(name);
    control.label.setJustificationType(juce::Justification::centred);
    control.label.setFont(juce::FontOptions(15.5f));
    control.label.setColour(juce::Label::textColourId, SynthUi::textMuted);

    addAndMakeVisible(control.comboBox);
    addAndMakeVisible(control.label);
    if (param != nullptr)
        control.attachment = std::make_unique<ComboAttachment>(audioProcessor.apvts, parameterId, control.comboBox);
}

void SkiftAudioProcessorEditor::setupMacroToggle(MacroToggle& control,
                                                          const juce::String& parameterId,
                                                          const juce::String& labelText,
                                                          juce::Colour accentColour)
{
    const auto* param = audioProcessor.apvts.getParameter(parameterId);
    const auto name = param != nullptr ? param->getName(80) : labelText;
    const auto activeCol = accentColour.isTransparent() ? SynthUi::accent : accentColour;
    control.button.setName(name);
    control.button.setTitle(name);
    control.button.setDescription(parameterId);
    control.button.setButtonText(labelText);
    control.button.setClickingTogglesState(true);
    control.button.getProperties().set("mapButton", true);
    control.button.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    control.button.setColour(juce::TextButton::buttonOnColourId, activeCol.withAlpha(0.25f));
    control.button.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    control.button.setColour(juce::TextButton::textColourOnId, activeCol.brighter(0.25f));
    addAndMakeVisible(control.button);
    if (param != nullptr)
        control.attachment = std::make_unique<ButtonAttachment>(audioProcessor.apvts, parameterId, control.button);
}

void SkiftAudioProcessorEditor::setupMapButton(juce::TextButton& button,
                                                        const juce::String& accessibleName)
{
    button.setButtonText("MAP");
    button.setName(accessibleName);
    button.setTitle(accessibleName);
    button.setDescription("Activate mapping, then drag any highlighted knob vertically.");
    button.getProperties().set("mapButton", true);
    button.setClickingTogglesState(true);
    button.setColour(juce::TextButton::buttonColourId, SynthUi::control);
    button.setColour(juce::TextButton::buttonOnColourId, SynthUi::violet.withAlpha(0.32f));
    button.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
    button.setColour(juce::TextButton::textColourOnId, SynthUi::violet.brighter(0.35f));
    addAndMakeVisible(button);
}

void SkiftAudioProcessorEditor::placeCompactSlider(MacroSlider& control, juce::Rectangle<int> area, int maxDial)
{
    // One line under the dial: the name, or the value while the knob is used
    area = area.reduced(2, 1);
    constexpr int lblH = 15;
    constexpr int textGap = 2;
    const int availDialH = juce::jmax(18, area.getHeight() - lblH - textGap);
    const int dial = juce::jlimit(24, maxDial, juce::jmin(area.getWidth(), availDialH));
    const int totalH = dial + textGap + lblH;
    const int topY = area.getCentreY() - totalH / 2;

    control.slider.setBounds(area.getCentreX() - dial / 2, topY, dial, dial);
    control.valueLabel.setBounds({});
    control.label.setBounds(area.getX(), topY + dial + textGap, area.getWidth(), lblH);
}

void SkiftAudioProcessorEditor::placeCompactCombo(MacroCombo& control, juce::Rectangle<int> area)
{
    area = area.reduced(2, 1);
    constexpr int lblH = 15;
    constexpr int gap = 2;
    const int comboH = juce::jmin(26, juce::jmax(18, area.getHeight() - lblH - gap));
    const int totalH = lblH + gap + comboH;
    const int topY = area.getCentreY() - totalH / 2;
    control.label.setBounds(area.getX(), topY, area.getWidth(), lblH);
    control.comboBox.setBounds(area.getX(), topY + lblH + gap, area.getWidth(), comboH);
}

juce::Rectangle<int> SkiftAudioProcessorEditor::getGridCell(juce::Rectangle<int> area, int index, int count)
{
    const int w = juce::jmax(1, area.getWidth() / count);
    const int x = area.getX() + index * w;
    return { x, area.getY(), index == count - 1 ? area.getRight() - x : w, area.getHeight() };
}

void SkiftAudioProcessorEditor::updateMacroSliderReadout(MacroSlider& control, const juce::String& parameterId)
{
    const auto text = formatMacroSliderValue(parameterId, control.slider.getValue());
    control.valueLabel.setText(text, juce::dontSendNotification);
    control.label.getProperties().set("readoutValue", text);   // shown in place of the name while the knob is used
    control.label.repaint();
}

void SkiftAudioProcessorEditor::updateMacroAutomationDisplay()
{
    for (int i = 0; i < ModulationMatrix::macroCount; ++i)
    {
        auto& control = macroControls[(size_t) i];
        if (control.slider.isMouseButtonDown())
            continue;   // the hand on the knob wins
        const auto* parameterId = ModulationMatrix::macroParameterIds[(size_t) i];
        const auto* param = audioProcessor.apvts.getParameter(parameterId);
        if (param == nullptr)
            continue;
        const float live = audioProcessor.getMacroAutomationValue(i);
        const double shown = param->getNormalisableRange().convertFrom0to1(live >= 0.0f ? live : param->getValue());
        if (std::abs(control.slider.getValue() - shown) < 1.0e-4)
            continue;
        control.slider.setValue(shown, juce::dontSendNotification);   // not sent: the attachment stays out of it
        updateMacroSliderReadout(control, parameterId);
    }
}

void SkiftAudioProcessorEditor::updateMatrixSummaryButton()
{
    int activeCount = 0;
    for (int i = 0; i < ModulationMatrix::routeCount; ++i)
        if (matrixSourceControls[(size_t) i].comboBox.getSelectedItemIndex() > 0)
            ++activeCount;
    openMatrixButton.setButtonText("MOD MATRIX (" + juce::String(activeCount) + "/"
                                   + juce::String(ModulationMatrix::routeCount) + ")");
}

void SkiftAudioProcessorEditor::updateRoutingFlowLabel()
{
    const int routing = filterRoutingControl.comboBox.getSelectedItemIndex();
    const juce::String flow = routing == 1 ? "OSC  >  F1  >  F2"
                            : routing == 2 ? "OSC  >  F2  >  F1"
                                           : "OSC  >  F1 + F2";
    routingFlowLabel.setText(flow, juce::dontSendNotification);
}

void SkiftAudioProcessorEditor::restyleViewTabs()
{
    auto styleTab = [](juce::TextButton& btn, bool on, juce::Colour col)
    {
        btn.setToggleState(on, juce::dontSendNotification);
        btn.setColour(juce::TextButton::buttonColourId, SynthUi::panel);
        btn.setColour(juce::TextButton::buttonOnColourId, col.withAlpha(SynthUi::isLightTheme ? 0.22f : 0.26f));
        btn.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        btn.setColour(juce::TextButton::textColourOnId, SynthUi::isLightTheme ? col.darker(0.35f) : col.brighter(0.28f));
    };

    styleTab(tabSynthButton,  activeViewTab == ViewTab::synth,  SynthUi::accent);
    styleTab(tabFxButton,     activeViewTab == ViewTab::fx,     SynthUi::violet);
    styleTab(tabMatrixButton, activeViewTab == ViewTab::matrix, SynthUi::amber);
}

void SkiftAudioProcessorEditor::restyleEnvTabs()
{
    auto styleTab = [](juce::TextButton& btn, bool on, juce::Colour col)
    {
        btn.setToggleState(on, juce::dontSendNotification);
        btn.setColour(juce::TextButton::buttonColourId, SynthUi::panel);
        btn.setColour(juce::TextButton::buttonOnColourId, col.withAlpha(SynthUi::isLightTheme ? 0.22f : 0.26f));
        btn.setColour(juce::TextButton::textColourOffId, SynthUi::textMuted);
        btn.setColour(juce::TextButton::textColourOnId, SynthUi::isLightTheme ? col.darker(0.35f) : col.brighter(0.28f));
    };

    styleTab(envTabAmpButton,   activeEnvTab == EnvTab::amp,     SynthUi::accent);
    styleTab(envTabFiltButton,  activeEnvTab == EnvTab::filter,  SynthUi::amber);
    styleTab(envTabFilt2Button, activeEnvTab == EnvTab::filter2,
             SynthUi::isHardwareSkin() ? SynthUi::emerald : SynthUi::amber.interpolatedWith(SynthUi::coral, 0.35f));
    styleTab(envTabModButton,   activeEnvTab == EnvTab::mod,     SynthUi::violet);
    styleTab(envTabMod2Button,  activeEnvTab == EnvTab::mod2,    modulationSourceColour((int) ModulationMatrix::Source::modEnvelope2));
    styleTab(envTabMod3Button,  activeEnvTab == EnvTab::mod3,    modulationSourceColour((int) ModulationMatrix::Source::modEnvelope3));
}

void SkiftAudioProcessorEditor::selectViewTab(ViewTab tab)
{
    // Close the Signal Routing overlay when switching to SYNTH, FX, or MATRIX
    if (signalFlow.isVisible() || signalFlowButton.getToggleState())
    {
        signalFlow.setVisible(false);
        signalFlowButton.setToggleState(false, juce::dontSendNotification);
    }

    // Opening the FX page temporarily brings up the modulators (LFO / STEP) and a mod envelope so FX knobs
    // can be mapped right away; returning to SYNTH restores whichever tabs the user had open before.
    if (tab == ViewTab::fx && activeViewTab != ViewTab::fx)
    {
        savedLfoTabBeforeFx = lfoComponent.getCurrentTabIndex();
        savedEnvTabBeforeFx = activeEnvTab;
        hasSavedTabsBeforeFx = true;
        lfoComponent.showModulatorPage();
        if (activeEnvTab == EnvTab::amp || activeEnvTab == EnvTab::filter || activeEnvTab == EnvTab::filter2)
            selectEnvTab(EnvTab::mod);
    }
    else if (tab == ViewTab::synth && activeViewTab == ViewTab::fx && hasSavedTabsBeforeFx)
    {
        lfoComponent.restoreTabIndex(savedLfoTabBeforeFx);
        selectEnvTab(savedEnvTabBeforeFx);
        hasSavedTabsBeforeFx = false;
    }
    activeViewTab = tab;
    restyleViewTabs();

    updatePageVisibility();
    restoreHeaderText();
    resized();
    scaledUi->repaint();
}

void SkiftAudioProcessorEditor::selectEnvTab(EnvTab tab)
{
    activeEnvTab = tab;
    restyleEnvTabs();

    // The envelope whose tab is open is the modulator in focus: its mappings stand out on the knobs
    using S = ModulationMatrix::Source;
    focusModulator((int) (tab == EnvTab::amp ? S::ampEnvelope : tab == EnvTab::filter ? S::filterEnvelope
                        : tab == EnvTab::filter2 ? S::filterEnvelope2 : tab == EnvTab::mod ? S::modEnvelope
                        : tab == EnvTab::mod2 ? S::modEnvelope2 : S::modEnvelope3));

    // A mapping started from another mod envelope's tab ends when the tab changes
    if (modEnvMapButton.getToggleState())
        setActiveMapping((int) ModulationMatrix::Source::none, -1, {});

    updatePageVisibility();
    resized();
}

int SkiftAudioProcessorEditor::modEnvMapSource() const noexcept
{
    return activeEnvTab == EnvTab::mod  ? (int) ModulationMatrix::Source::modEnvelope
         : activeEnvTab == EnvTab::mod2 ? (int) ModulationMatrix::Source::modEnvelope2
         : activeEnvTab == EnvTab::mod3 ? (int) ModulationMatrix::Source::modEnvelope3
                                        : (int) ModulationMatrix::Source::none;
}

void SkiftAudioProcessorEditor::updatePageVisibility()
{
    // An expanded FX-Sequencer & Modulators panel is alone on the page: every other page panel is hidden
    const bool lfoFull  = lfoPanelExpanded();
    const bool isSynth  = activeViewTab == ViewTab::synth && ! lfoFull;
    const bool isFx     = activeViewTab == ViewTab::fx && ! lfoFull;
    const bool isMatrix = activeViewTab == ViewTab::matrix;

    auto setSliderVis = [](MacroSlider& c, bool v)
    {
        c.slider.setVisible(v);
        c.label.setVisible(v);
        c.valueLabel.setVisible(v);
    };
    auto setComboVis = [](MacroCombo& c, bool v)
    {
        c.comboBox.setVisible(v);
        c.label.setVisible(v);
    };

    // The FX page shows the modulators (LFOs, step) and the envelopes under the rack
    const bool showOscEnv = isSynth || isFx;

    // SYNTH controls
    osc1.setVisible(isSynth);
    osc2.setVisible(isSynth);
    osc3.setVisible(isSynth);
    filter1Component.setVisible(isSynth);
    filter2Component.setVisible(isSynth);
    filterRoutingControl.comboBox.setVisible(isSynth);
    filterRoutingControl.label.setVisible(false);
    setSliderVis(filterMixControl, isSynth);
    setSliderVis(filter1LevelControl, isSynth);
    setSliderVis(filter2LevelControl, isSynth);
    filter2InvertControl.button.setVisible(isSynth);
    routingFlowLabel.setVisible(false);   // the routing box in the MIX strip already names the order

    envTabAmpButton.setVisible(showOscEnv);
    envTabFiltButton.setVisible(showOscEnv);
    envTabFilt2Button.setVisible(showOscEnv);
    filterEnv2LinkButton.setVisible(showOscEnv && activeEnvTab == EnvTab::filter2);
    if (filterEnv2Component) filterEnv2Component->setVisible(showOscEnv && activeEnvTab == EnvTab::filter2);
    envTabModButton.setVisible(showOscEnv);
    envTabMod2Button.setVisible(showOscEnv);
    envTabMod3Button.setVisible(showOscEnv);
    if (modEnv2Component) modEnv2Component->setVisible(showOscEnv && activeEnvTab == EnvTab::mod2);
    if (modEnv3Component) modEnv3Component->setVisible(showOscEnv && activeEnvTab == EnvTab::mod3);
    modEnvMapButton.setVisible(showOscEnv && (activeEnvTab == EnvTab::mod || activeEnvTab == EnvTab::mod2
                                           || activeEnvTab == EnvTab::mod3));
    modEnvLegacyLabel.setVisible(showOscEnv && activeEnvTab == EnvTab::mod);
    if (ampEnvComponent)   ampEnvComponent->setVisible(showOscEnv && activeEnvTab == EnvTab::amp);
    if (filterEnvComponent) filterEnvComponent->setVisible(showOscEnv && activeEnvTab == EnvTab::filter);
    if (modEnvComponent)    modEnvComponent->setVisible(showOscEnv && activeEnvTab == EnvTab::mod);

    lfoComponent.setVisible(showOscEnv || lfoFull);

    // FX controls
    fxComponent.setVisible(isFx);

    // Voice & Tuning on the Synth page
    const bool showVoice = isSynth;
    setComboVis(voiceModeControl, showVoice);
    setSliderVis(voiceCountControl, showVoice);
    setComboVis(notePriorityControl, showVoice);
    setSliderVis(velocityControl, showVoice);
    setSliderVis(unisonDetuneControl, showVoice);
    setSliderVis(unisonWidthControl, showVoice);
    setSliderVis(glideControl, showVoice);
    setSliderVis(bendControl, showVoice);
    setSliderVis(masterGainControl, showVoice);
    setSliderVis(masterPanControl, showVoice);
    setSliderVis(masterWidthControl, showVoice);
    masterLimiterControl.button.setVisible(showVoice);
    bassMonoControl.button.setVisible(showVoice);
    setSliderVis(bassMonoFreqControl, showVoice);

    setComboVis(tuningScaleControl, showVoice);
    setSliderVis(tuningTransposeControl, showVoice);
    tuneOctaveDownButton.setVisible(showVoice);
    tuneOctaveUpButton.setVisible(showVoice);
    setSliderVis(tuningFineControl, showVoice);
    setSliderVis(masterPitchControl, false); // Master Pitch stays mappable in Mod Matrix; TUNE shows SEMI & FINE only

    // Chord strip & Macros live stacked above Voice on the Synth page; ROUTING lives in the header bar
    chordEnableControl.button.setVisible(showVoice);
    setComboVis(chordTypeControl, showVoice);
    signalFlowButton.setVisible(true);

    for (int i = 0; i < ModulationMatrix::macroCount; ++i)
    {
        setSliderVis(macroControls[(size_t) i], showVoice);
        macroMapButtons[(size_t) i].setVisible(showVoice);
    }
    setSliderVis(modWheelControl, showVoice);
    modWheelMapButton.setVisible(showVoice);
    openMatrixButton.setVisible(showVoice);

    // Bottom dock: full-width live scopes
    const bool dock = dockShown();
    waveformVisualizer.setVisible(dock);

    // Matrix 8 routes visible on Matrix tab
    matrixSourceHeading.setVisible(isMatrix);
    matrixDestinationHeading.setVisible(isMatrix);
    matrixAmountHeading.setVisible(isMatrix);
    for (int i = 0; i < ModulationMatrix::routeCount; ++i)
    {
        setComboVis(matrixSourceControls[(size_t) i], isMatrix);
        setComboVis(matrixDestinationControls[(size_t) i], isMatrix);
        setSliderVis(matrixAmountControls[(size_t) i], isMatrix);
        matrixRouteLabels[(size_t) i].setVisible(isMatrix);
        matrixMapButtons[(size_t) i].setVisible(isMatrix);
        matrixClearButtons[(size_t) i].setVisible(isMatrix);
    }
}

//==============================================================================
void SkiftAudioProcessorEditor::setActiveMapping(int source, int route, const juce::String& label)
{
    const bool validSource = source > (int) ModulationMatrix::Source::none
        && source < (int) ModulationMatrix::Source::count;
    activeMappingSource = validSource ? source : (int) ModulationMatrix::Source::none;
    activeMappingRoute = validSource && juce::isPositiveAndBelow(route, ModulationMatrix::routeCount) ? route : -1;
    activeMappingLabel = validSource ? label : juce::String();

    activeMacroMap = activeMappingRoute < 0
        && activeMappingSource >= (int) ModulationMatrix::Source::macro1
        && activeMappingSource <= (int) ModulationMatrix::Source::macro4
            ? activeMappingSource - (int) ModulationMatrix::Source::macro1 : -1;

    for (int i = 0; i < ModulationMatrix::macroCount; ++i)
        macroMapButtons[(size_t) i].setToggleState(i == activeMacroMap, juce::dontSendNotification);

    lfoComponent.setActiveMapSource(activeMappingRoute < 0 ? activeMappingSource : 0);
    modWheelMapButton.setToggleState(activeMappingRoute < 0 && activeMappingSource == (int) ModulationMatrix::Source::modWheel,
                                     juce::dontSendNotification);
    modEnvMapButton.setToggleState(activeMappingRoute < 0 && isMappingActive()
                                       && activeMappingSource == modEnvMapSource(),
                                   juce::dontSendNotification);

    for (int i = 0; i < ModulationMatrix::routeCount; ++i)
        matrixMapButtons[(size_t) i].setToggleState(i == activeMappingRoute, juce::dontSendNotification);

    refreshMappableDestinations();
    for (size_t index = 0; index < mappableSliders.size(); ++index)
        if (auto* slider = mappableSliders[index]; slider != nullptr)
        {
            const bool mappable = mappableDestinations[index] >= 0;
            slider->setInterceptsMouseClicks(! (isMappingActive() && mappable), ! (isMappingActive() && mappable));
        }

    mappingDragSlider = nullptr;
    mappingDragRoute = -1;
    scaledUi->repaint();
    restoreHeaderText();
}

// 1 for two seconds after a modulator's tab was clicked, then a short fade to 0
float SkiftAudioProcessorEditor::modulatorFocusStrength() const noexcept
{
    constexpr float holdMs = 2000.0f, fadeMs = 600.0f;
    const float elapsed = (float) (juce::Time::getMillisecondCounter() - focusedModTime);
    return focusedModTime == 0 ? 0.0f : juce::jlimit(0.0f, 1.0f, 1.0f - (elapsed - holdMs) / fadeMs);
}

SkiftAudioProcessorEditor::RouteSnapshot SkiftAudioProcessorEditor::readRoutes() const
{
    RouteSnapshot routes;
    for (int r = 0; r < ModulationMatrix::routeCount; ++r)
    {
        routes.source[(size_t) r] = matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex();
        routes.destination[(size_t) r] = matrixDestinationControls[(size_t) r].comboBox.getSelectedItemIndex();
    }
    return routes;
}

bool SkiftAudioProcessorEditor::isRouted(const RouteSnapshot& routes, int sliderDestination) noexcept
{
    for (size_t r = 0; r < routes.source.size(); ++r)
        if (routes.source[r] > (int) ModulationMatrix::Source::none
            && ModulationMatrix::routeTargetsDestination(routes.destination[r], sliderDestination))
            return true;
    return false;
}

void SkiftAudioProcessorEditor::collectMappableSliders(juce::Component& parent)
{
    // Every knob is collected, mappable or not yet: the FX-Seq's effect-row knobs are bound to another
    // effect's parameters whenever the row changes, so their destination is looked up again then
    if (auto* slider = dynamic_cast<juce::Slider*>(&parent))
    {
        mappableSliders.push_back(slider);
        mappableIds.push_back(slider->getDescription());
        mappableDestinations.push_back(ModulationMatrix::destinationForParameterId(slider->getDescription()));
        mappableWasRouted.push_back(true);   // so every knob is drawn once
    }

    for (int child = 0; child < parent.getNumChildComponents(); ++child)
        collectMappableSliders(*parent.getChildComponent(child));
}

bool SkiftAudioProcessorEditor::isOnPage(const juce::Component& component) const
{
    // Showing, and not lying under an overlay (preset browser, signal flow, an expanded scope): the mapping
    // rings are painted over every child, so a covered knob must neither draw nor repaint through the overlay
    if (! component.isShowing())
        return false;
    const auto area = scaledUi->getLocalArea(&component, component.getLocalBounds());
    const auto covers = [&](const juce::Component& overlay)
    {
        return overlay.isVisible() && ! overlay.isParentOf(&component) && overlay.getBounds().intersects(area);
    };
    return ! (covers(presetBrowser) || covers(signalFlow) || covers(settingsOverlay) || covers(donateOverlay)
              || (waveformVisualizer.isExpanded() && covers(waveformVisualizer)));
}

void SkiftAudioProcessorEditor::refreshMappableDestinations()
{
    for (size_t index = 0; index < mappableSliders.size(); ++index)
        if (auto* slider = mappableSliders[index]; slider != nullptr && slider->getDescription() != mappableIds[index])
        {
            mappableIds[index] = slider->getDescription();
            mappableDestinations[index] = ModulationMatrix::destinationForParameterId(mappableIds[index]);
            mappableWasRouted[index] = true;   // redraw it once with its new binding
        }
}

juce::Slider* SkiftAudioProcessorEditor::findMappableSliderAt(juce::Point<int> editorPosition) const
{
    const auto scaledPos = scaledUi->getLocalPoint(this, editorPosition);
    for (auto it = mappableSliders.rbegin(); it != mappableSliders.rend(); ++it)
    {
        auto* s = *it;
        if (s != nullptr && isOnPage(*s)
            && scaledUi->getLocalArea(s, s->getLocalBounds()).contains(scaledPos)
            && ModulationMatrix::destinationForParameterId(s->getDescription()) >= 0)
            return s;
    }
    return nullptr;
}

int SkiftAudioProcessorEditor::findRouteForMapping(int source, int destination, int preferredRoute) const
{
    if (juce::isPositiveAndBelow(preferredRoute, ModulationMatrix::routeCount))
        return preferredRoute;

    int freeRoute = -1;
    for (int r = 0; r < ModulationMatrix::routeCount; ++r)
    {
        const int curSrc = matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex();
        const int curDst = matrixDestinationControls[(size_t) r].comboBox.getSelectedItemIndex();
        if (curSrc == source && curDst == destination)
            return r;
        if (freeRoute < 0 && curSrc == (int) ModulationMatrix::Source::none)
            freeRoute = r;
    }
    return freeRoute;
}

int SkiftAudioProcessorEditor::beginMappingDrag(juce::Slider& slider)
{
    if (! isMappingActive()) return -1;

    const int destination = ModulationMatrix::destinationForParameterId(slider.getDescription());
    if (destination < 0) return -1;

    const int route = findRouteForMapping(activeMappingSource, destination, activeMappingRoute);
    if (route < 0)
    {
        parameterInfoLabel.setText("MATRIX FULL (16/16) // Double-click a knob or clear a route in MATRIX tab",
                                   juce::dontSendNotification);
        return -1;
    }

    const bool sameMapping
        = matrixSourceControls[(size_t) route].comboBox.getSelectedItemIndex() == activeMappingSource
        && matrixDestinationControls[(size_t) route].comboBox.getSelectedItemIndex() == destination;

    matrixSourceControls[(size_t) route].comboBox.setSelectedItemIndex(activeMappingSource, juce::sendNotificationSync);
    matrixDestinationControls[(size_t) route].comboBox.setSelectedItemIndex(destination, juce::sendNotificationSync);
    // A new mapping starts at the knob's value (point 1) and runs UNI towards where the drag ends (point 2)
    if (! sameMapping)
    {
        matrixAmountControls[(size_t) route].slider.setValue(0.0, juce::sendNotificationSync);
        setRoutePolarity(route, ModulationMatrix::RoutePolarity::unipolar);
    }

    updateMatrixSummaryButton();
    parameterInfoLabel.setText("MAP " + activeMappingLabel + " > " + slider.getTitle()
                                   + " // Drag to the end point (Shift = fine), right-click for UNI / BI [Route " + juce::String(route + 1) + "]",
                               juce::dontSendNotification);
    return route;
}

// A route to a shared destination (every oscillator's pitch, both filters' cutoff, every PWM) shows as a
// ring on several knobs. Before one of those rings is adjusted the route becomes that knob's own and
// each sibling knob gets a copy at the same depth: the sound is unchanged, and from then on every
// knob's modulation is set on its own. Returns false when the route is not shared, or when the matrix
// has no free routes for the copies (the route then stays shared and moves its knobs together).
bool SkiftAudioProcessorEditor::splitSharedRoute(int route, juce::Slider& slider)
{
    using D = ModulationMatrix::Destination;
    if (! juce::isPositiveAndBelow(route, ModulationMatrix::routeCount))
        return false;

    const int shared = matrixDestinationControls[(size_t) route].comboBox.getSelectedItemIndex();
    const int own = ModulationMatrix::destinationForParameterId(slider.getDescription());
    if (own < 0 || shared == own)
        return false;

    std::vector<int> members;
    if (shared == (int) D::pitch || shared == (int) D::pitchWide)
        members = { (int) D::osc1Pitch, (int) D::osc2Pitch, (int) D::osc3Pitch };
    else if (shared == (int) D::filterCutoff || shared == (int) D::filterCutoffWide)
        members = { (int) D::filter1Cutoff, (int) D::filter2Cutoff };
    else if (shared == (int) D::pwm)
        members = { (int) D::osc1Pwm, (int) D::osc2Pwm, (int) D::osc3Pwm };
    if (std::find(members.begin(), members.end(), own) == members.end())
        return false;

    const size_t copies = members.size() - 1;
    std::vector<int> freeRoutes;
    for (int r = 0; r < ModulationMatrix::routeCount && freeRoutes.size() < copies; ++r)
        if (r != route
            && matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex() <= (int) ModulationMatrix::Source::none)
            freeRoutes.push_back(r);
    if (freeRoutes.size() < copies)
    {
        parameterInfoLabel.setText("MATRIX FULL // This route moves all its knobs together: free "
                                       + juce::String((int) copies) + " routes in the MATRIX tab to set them one by one",
                                   juce::dontSendNotification);
        return false;
    }

    const int source = matrixSourceControls[(size_t) route].comboBox.getSelectedItemIndex();
    const auto polarity = (ModulationMatrix::RoutePolarity) getRoutePolarity(route);
    // The same depth in the knob's own unit: a shared pitch route spans 12 or 24 st, an oscillator's own 96
    const float amount = getRouteAmount(route) * ModulationMatrix::amountScale(shared).span
                                               / ModulationMatrix::amountScale(own).span;

    matrixDestinationControls[(size_t) route].comboBox.setSelectedItemIndex(own, juce::sendNotificationSync);
    setMappingAmount(route, amount);
    size_t next = 0;
    for (const int member : members)
    {
        if (member == own)
            continue;
        const int copy = freeRoutes[next++];
        matrixSourceControls[(size_t) copy].comboBox.setSelectedItemIndex(source, juce::sendNotificationSync);
        matrixDestinationControls[(size_t) copy].comboBox.setSelectedItemIndex(member, juce::sendNotificationSync);
        setMappingAmount(copy, amount);
        setRoutePolarity(copy, polarity);
    }
    updateMatrixSummaryButton();
    return true;
}

void SkiftAudioProcessorEditor::setMappingAmount(int route, float amount)
{
    if (! juce::isPositiveAndBelow(route, ModulationMatrix::routeCount)) return;
    matrixAmountControls[(size_t) route].slider.setValue(juce::jlimit(-1.0f, 1.0f, amount), juce::sendNotificationSync);
}

bool SkiftAudioProcessorEditor::removeMapping(juce::Slider& slider)
{
    if (! isMappingActive()) return false;
    const int destination = ModulationMatrix::destinationForParameterId(slider.getDescription());
    bool removed = false;

    if (juce::isPositiveAndBelow(activeMappingRoute, ModulationMatrix::routeCount))
    {
        if (matrixDestinationControls[(size_t) activeMappingRoute].comboBox.getSelectedItemIndex() == destination)
        {
            clearRoute(activeMappingRoute);
            removed = true;
            setActiveMapping((int) ModulationMatrix::Source::none, -1, {});
        }
    }
    else
    {
        for (int r = 0; r < ModulationMatrix::routeCount; ++r)
        {
            if (matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex() == activeMappingSource
                && matrixDestinationControls[(size_t) r].comboBox.getSelectedItemIndex() == destination)
            {
                clearRoute(r);
                removed = true;
            }
        }
    }
    updateMatrixSummaryButton();
    return removed;
}

void SkiftAudioProcessorEditor::clearRoute(int route)
{
    if (! juce::isPositiveAndBelow(route, ModulationMatrix::routeCount)) return;
    matrixAmountControls[(size_t) route].slider.setValue(0.0, juce::sendNotificationSync);
    matrixSourceControls[(size_t) route].comboBox.setSelectedItemIndex(0, juce::sendNotificationSync);
    matrixDestinationControls[(size_t) route].comboBox.setSelectedItemIndex(0, juce::sendNotificationSync);
    setRoutePolarity(route, ModulationMatrix::RoutePolarity::source);
    updateMatrixSummaryButton();
}

void SkiftAudioProcessorEditor::clearAllRoutesForDestination(const juce::String& parameterId)
{
    for (int r = 0; r < ModulationMatrix::routeCount; ++r)
    {
        const int src = matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex();
        const int dst = matrixDestinationControls[(size_t) r].comboBox.getSelectedItemIndex();
        if (src != (int) ModulationMatrix::Source::none
            && ModulationMatrix::routeTargetsSlider(dst, parameterId))
            clearRoute(r);
    }
    updateMatrixSummaryButton();
    scaledUi->repaint();
}

namespace
{
// Fixed depths from before the mod envelope and the step LFO were MAP-only. They still work for older
// patches; the MAP right-click menus list them and take them away.
constexpr std::array<const char*, 4> kBuiltInDepthIds {
    "MOD_ENV_PITCH_DEPTH", "MOD_ENV_FILTER_DEPTH", "MOD_ENV_PWM_DEPTH", "STEP_LFO_DEPTH"
};

int builtInSource(int index) noexcept
{
    return index < 3 ? (int) ModulationMatrix::Source::modEnvelope : (int) ModulationMatrix::Source::stepLfo;
}
}

juce::String SkiftAudioProcessorEditor::builtInMappingText(int index) const
{
    const auto raw = [this](const char* id)
    {
        const auto* value = audioProcessor.apvts.getRawParameterValue(id);
        return value != nullptr ? value->load() : 0.0f;
    };
    const auto* id = kBuiltInDepthIds[(size_t) index];
    const float value = raw(id);
    if (std::abs(value) < 0.0005f)
        return {};

    switch (index)
    {
        case 0:  return "Pitch " + formatMacroSliderValue(id, value);
        case 1:  return "Filter cutoff " + formatMacroSliderValue(id, value);
        case 2:  return "PWM " + formatMacroSliderValue(id, value);
        default:
        {
            static const std::array<const char*, 3> targets { "Filter cutoff", "Pitch", "PWM" };
            return juce::String(targets[(size_t) juce::jlimit(0, 2, (int) raw("STEP_LFO_TARGET"))])
                 + " " + juce::String(juce::roundToInt(value * 100.0f)) + "%";
        }
    }
}

void SkiftAudioProcessorEditor::refreshBuiltInMappingLabel()
{
    juce::StringArray parts;
    for (int index = 0; index < 3; ++index)
        if (const auto text = builtInMappingText(index); text.isNotEmpty())
            parts.add(text);

    const auto text = parts.isEmpty() ? juce::String()
                                      : "BUILT-IN:  " + parts.joinIntoString("  |  ") + "   (right-click MAP to remove)";
    if (modEnvLegacyLabel.getText() != text)
        modEnvLegacyLabel.setText(text, juce::dontSendNotification);
}

void SkiftAudioProcessorEditor::clearAllRoutesForSource(int source)
{
    for (int r = 0; r < ModulationMatrix::routeCount; ++r)
    {
        if (matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex() == source)
            clearRoute(r);
    }
    for (int index = 0; index < (int) kBuiltInDepthIds.size(); ++index)
        if (builtInSource(index) == source)
            resetParameterToDefault(kBuiltInDepthIds[(size_t) index]);
    if (activeMappingSource == source)
        setActiveMapping((int) ModulationMatrix::Source::none, -1, {});
    updateMatrixSummaryButton();
    scaledUi->repaint();
}

void SkiftAudioProcessorEditor::clearAllRoutes()
{
    for (int r = 0; r < ModulationMatrix::routeCount; ++r)
        clearRoute(r);
    for (const auto* id : kBuiltInDepthIds)
        resetParameterToDefault(id);
    if (isMappingActive())
        setActiveMapping((int) ModulationMatrix::Source::none, -1, {});
    updateMatrixSummaryButton();
    scaledUi->repaint();
}

void SkiftAudioProcessorEditor::resetParameterToDefault(const juce::String& parameterId)
{
    if (auto* param = audioProcessor.apvts.getParameter(parameterId))
    {
        param->beginChangeGesture();
        param->setValueNotifyingHost(param->getDefaultValue());
        param->endChangeGesture();
    }
    scaledUi->repaint();
}

void SkiftAudioProcessorEditor::resetAllMacros()
{
    for (int i = 0; i < ModulationMatrix::macroCount; ++i)
        resetParameterToDefault(ModulationMatrix::macroParameterIds[(size_t) i]);
    scaledUi->repaint();
}

bool SkiftAudioProcessorEditor::showParameterContextMenu(juce::Component* target, juce::Point<int> screenPos)
{
    // A right-click on a ring, or on a knob while MAP is armed (the knobs then let the mouse through), is about that knob
    if (target == ringOverlay.get())
    {
        if (const auto hit = findMappingRingAt(scaledUi->getLocalPoint(nullptr, screenPos).toFloat()); hit.slider != nullptr)
            target = hit.slider;
    }
    else if (isMappingActive())
    {
        if (auto* mappable = findMappableSliderAt(getLocalPoint(nullptr, screenPos)))
            target = mappable;
    }
    const auto envelopePrefix = envelopePrefixFor(target);

    // Resolve clicked component to either a Slider with an APVTS param ID, a Macro MAP button, or a Matrix MAP button
    auto* comp = target;
    juce::Slider* clickedSlider = nullptr;
    int clickedMacroIndex = -1;
    int clickedMatrixRoute = -1;
    int clickedSource = 0;   // MAP button of an LFO, the step LFO or a mod envelope

    while (comp != nullptr && comp != this)
    {
        if (auto* s = dynamic_cast<juce::Slider*>(comp))
        {
            clickedSlider = s;
            break;
        }
        if (comp == &modEnvMapButton)
            clickedSource = modEnvMapSource();
        else if (dynamic_cast<juce::Button*>(comp) != nullptr && comp->getProperties().contains("mapSource"))
            clickedSource = (int) comp->getProperties()["mapSource"];
        if (clickedSource > 0)
            break;
        for (int i = 0; i < ModulationMatrix::macroCount; ++i)
            if (comp == &macroMapButtons[(size_t) i])
                clickedMacroIndex = i;
        for (int r = 0; r < ModulationMatrix::routeCount; ++r)
            if (comp == &matrixMapButtons[(size_t) r])
                clickedMatrixRoute = r;
        if (clickedMacroIndex >= 0 || clickedMatrixRoute >= 0)
            break;
        comp = comp->getParentComponent();
    }

    if (clickedSlider == nullptr && clickedMacroIndex < 0 && clickedMatrixRoute < 0 && clickedSource <= 0
        && envelopePrefix.isEmpty())
        return false;

    juce::String paramId;
    juce::String displayTitle;
    if (clickedSlider != nullptr)
    {
        paramId = clickedSlider->getDescription();
        displayTitle = clickedSlider->getTitle().trim();
        if (displayTitle.isEmpty())
            displayTitle = clickedSlider->getName().trim();
        if (paramId.isEmpty() || audioProcessor.apvts.getParameter(paramId) == nullptr)
            return false;

        for (int i = 0; i < ModulationMatrix::macroCount; ++i)
            if (paramId == ModulationMatrix::macroParameterIds[(size_t) i])
                clickedMacroIndex = i;
    }
    else if (clickedMacroIndex >= 0)
    {
        paramId = ModulationMatrix::macroParameterIds[(size_t) clickedMacroIndex];
        displayTitle = "Macro " + juce::String(clickedMacroIndex + 1);
    }
    else if (clickedMatrixRoute >= 0)
    {
        displayTitle = "Mod Matrix Route " + juce::String(clickedMatrixRoute + 1);
    }
    else if (clickedSource > 0)
    {
        displayTitle = ModulationMatrix::sourceNames()[clickedSource] + " Mappings";
    }
    else if (envelopePrefix.isNotEmpty())
    {
        displayTitle = envelopePrefix == "FILT" ? "Filter 1 Envelope"
                     : envelopePrefix == "FILT2" ? "Filter 2 Envelope"
                     : "Mod Envelope " + (envelopePrefix == "MOD" ? juce::String("1") : envelopePrefix.getLastCharacters(1));
    }

    juce::PopupMenu menu;
    menu.setLookAndFeel(&getLookAndFeel());
    menu.addSectionHeader(displayTitle);

    enum MenuIds
    {
        idResetParam = 1,
        idResetMacroAndClear = 2,
        idClearAllDestRoutes = 3,
        idClearAllSourceRoutes = 4,
        idClearClickedMatrixRoute = 5,
        idResetAllMacros = 6,
        idClearAllMatrixRoutes = 7,
        idClearClickedSource = 8,
        idToggleEnvelopeBypass = 9,
        idToggleEnvelopeInvert = 10,
        idRemoveSingleRouteBase = 100,   // + routeIndex (0..15)
        idQuickMapSourceBase    = 200,   // + sourceIndex
        idRemoveBuiltInBase     = 300,   // + index into kBuiltInDepthIds
        idPolarityUniBase       = 400,   // + routeIndex
        idPolarityBiBase        = 500    // + routeIndex
    };
    const auto sourceStates = currentSourceStates();
    // A route's UNI / BI pair, ticked as it plays now
    const auto addPolarityItems = [this, &menu, &sourceStates] (int route, const juce::String& name)
    {
        const bool bipolar = isRouteBipolar(route, sourceStates);
        const auto label = name + " [R" + juce::String(route + 1) + "]";
        menu.addItem(idPolarityUniBase + route, label + "  UNI: knob value to end point", true, ! bipolar);
        menu.addItem(idPolarityBiBase + route, label + "  BI: around the knob value", true, bipolar);
    };

    const auto sourceNames = ModulationMatrix::sourceNames();
    const auto destNames   = ModulationMatrix::destinationNames();

    int totalActiveRoutes = 0;
    for (int r = 0; r < ModulationMatrix::routeCount; ++r)
        if (matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex() != (int) ModulationMatrix::Source::none)
            ++totalActiveRoutes;
    int totalBuiltIn = 0;
    for (int index = 0; index < (int) kBuiltInDepthIds.size(); ++index)
        if (builtInMappingText(index).isNotEmpty())
            ++totalBuiltIn;

    // 0. MAP button of an LFO, the step LFO or a mod envelope: everything that source drives
    if (clickedSource > 0)
    {
        int count = 0;
        for (int r = 0; r < ModulationMatrix::routeCount; ++r)
        {
            if (matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex() != clickedSource)
                continue;
            const int dst = matrixDestinationControls[(size_t) r].comboBox.getSelectedItemIndex();
            const int pct = juce::roundToInt(getRouteAmount(r) * 100.0f);
            const auto dstName = juce::isPositiveAndBelow(dst, destNames.size()) ? destNames[dst] : "Target";
            menu.addItem(idRemoveSingleRouteBase + r,
                         "Remove: " + dstName + " (" + (pct > 0 ? "+" : "") + juce::String(pct) + "%) [R" + juce::String(r + 1) + "]");
            ++count;
        }
        for (int index = 0; index < (int) kBuiltInDepthIds.size(); ++index)
        {
            if (builtInSource(index) != clickedSource)
                continue;
            if (const auto text = builtInMappingText(index); text.isNotEmpty())
            {
                menu.addItem(idRemoveBuiltInBase + index, "Remove built-in: " + text);
                ++count;
            }
        }

        if (count > 0)
        {
            menu.addSeparator();
            menu.addItem(idClearClickedSource, "Remove All Mappings from " + sourceNames[clickedSource] + " (" + juce::String(count) + ")");
        }
        else
        {
            menu.addItem(999, "No mappings yet - press MAP, then drag a highlighted knob", false);
        }
    }

    // 1. Parameter Reset
    if (paramId.isNotEmpty())
    {
        if (auto* param = audioProcessor.apvts.getParameter(paramId))
        {
            const auto defTxt = param->getText(param->getDefaultValue(), 24);
            menu.addItem(idResetParam, "Reset " + displayTitle + " to Default (" + defTxt + ")");
        }
    }

    // 2. Macro knob / Macro MAP button actions
    if (clickedMacroIndex >= 0)
    {
        const int macroSource = (int) ModulationMatrix::Source::macro1 + clickedMacroIndex;
        std::vector<int> macroRoutes;
        for (int r = 0; r < ModulationMatrix::routeCount; ++r)
            if (matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex() == macroSource)
                macroRoutes.push_back(r);

        if (! macroRoutes.empty())
        {
            menu.addSeparator();
            menu.addItem(idResetMacroAndClear,
                         "Reset Macro " + juce::String(clickedMacroIndex + 1)
                         + " & Remove All Mappings (" + juce::String((int) macroRoutes.size()) + ")");
            menu.addItem(idClearAllSourceRoutes,
                         "Remove All Mappings from Macro " + juce::String(clickedMacroIndex + 1));
            for (int r : macroRoutes)
            {
                const int dst = matrixDestinationControls[(size_t) r].comboBox.getSelectedItemIndex();
                const int pct = juce::roundToInt(getRouteAmount(r) * 100.0f);
                const auto dstName = juce::isPositiveAndBelow(dst, destNames.size()) ? destNames[dst] : "Target";
                menu.addItem(idRemoveSingleRouteBase + r,
                             "Remove: " + dstName + " (" + (pct > 0 ? "+" : "") + juce::String(pct) + "%) [R" + juce::String(r + 1) + "]");
            }
        }
    }

    // 3. Matrix Route MAP button actions
    if (clickedMatrixRoute >= 0)
    {
        menu.addItem(idClearClickedMatrixRoute, "Clear Route R" + juce::String(clickedMatrixRoute + 1));
        const int src = matrixSourceControls[(size_t) clickedMatrixRoute].comboBox.getSelectedItemIndex();
        if (src != (int) ModulationMatrix::Source::none)
            addPolarityItems(clickedMatrixRoute, sourceNames[src]);
    }

    // 4. Mappable destination parameter actions (remove individual/all mappings, or quick-map a source)
    const int destIdx = paramId.isNotEmpty() ? ModulationMatrix::destinationForParameterId(paramId) : -1;
    if (destIdx >= 0)
    {
        std::vector<int> targetRoutes;
        for (int r = 0; r < ModulationMatrix::routeCount; ++r)
        {
            const int src = matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex();
            const int dst = matrixDestinationControls[(size_t) r].comboBox.getSelectedItemIndex();
            if (src != (int) ModulationMatrix::Source::none
                && ModulationMatrix::routeTargetsSlider(dst, paramId))
                targetRoutes.push_back(r);
        }

        if (! targetRoutes.empty())
        {
            menu.addSeparator();
            for (int r : targetRoutes)
            {
                const int src = matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex();
                const int pct = juce::roundToInt(getRouteAmount(r) * 100.0f);
                const auto srcName = juce::isPositiveAndBelow(src, sourceNames.size()) ? sourceNames[src] : "Source";
                menu.addItem(idRemoveSingleRouteBase + r,
                             "Remove Mapping: " + srcName + " (" + (pct > 0 ? "+" : "") + juce::String(pct) + "%) [R" + juce::String(r + 1) + "]");
            }
            if (targetRoutes.size() > 1)
                menu.addItem(idClearAllDestRoutes,
                             "Remove All Mappings on " + displayTitle + " (" + juce::String((int) targetRoutes.size()) + ")");

            menu.addSeparator();
            for (int r : targetRoutes)
            {
                const int src = matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex();
                addPolarityItems(r, juce::isPositiveAndBelow(src, sourceNames.size()) ? sourceNames[src] : "Source");
            }
        }

        // Quick-map submenu so you can also assign a Macro/LFO/Env directly from right-click!
        juce::PopupMenu mapSub;
        for (int s = 1; s < sourceNames.size(); ++s)
            mapSub.addItem(idQuickMapSourceBase + s, sourceNames[s]);
        menu.addSeparator();
        menu.addSubMenu("Modulate With...", mapSub);
    }

    // 4b. Envelope (its tab, graph or knobs): bypass, and invert for the mod envelopes, when the parameters exist
    if (envelopePrefix.isNotEmpty())
    {
        const auto* bypass = audioProcessor.apvts.getParameter(envelopePrefix + "_ENV_BYPASS");
        const auto* invert = envelopePrefix.startsWith("MOD") ? audioProcessor.apvts.getParameter(envelopePrefix + "_ENV_INVERT") : nullptr;
        if (bypass != nullptr || invert != nullptr)
            menu.addSeparator();
        if (bypass != nullptr)
            menu.addItem(idToggleEnvelopeBypass, "Bypass envelope", true, bypass->getValue() >= 0.5f);
        if (invert != nullptr)
            menu.addItem(idToggleEnvelopeInvert, "Invert envelope", true, invert->getValue() >= 0.5f);
    }

    // 5. Global Macro & Matrix Reset helpers
    menu.addSeparator();
    menu.addItem(idResetAllMacros, "Reset All Macros (M1-M4 -> 0%)");
    if (totalActiveRoutes + totalBuiltIn > 0)
        menu.addItem(idClearAllMatrixRoutes, "Clear All Mod Mappings (" + juce::String(totalActiveRoutes + totalBuiltIn) + ")");

    const auto safeThis = juce::Component::SafePointer<SkiftAudioProcessorEditor>(this);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea({ screenPos.x, screenPos.y, 1, 1 }),
                       [safeThis, paramId, displayTitle, clickedMacroIndex, clickedMatrixRoute, clickedSource, destIdx, envelopePrefix](int result)
                       {
                           if (safeThis == nullptr || result == 0)
                               return;

                           if (result == idToggleEnvelopeBypass || result == idToggleEnvelopeInvert)
                           {
                               if (auto* parameter = safeThis->audioProcessor.apvts.getParameter(
                                       envelopePrefix + (result == idToggleEnvelopeBypass ? "_ENV_BYPASS" : "_ENV_INVERT")))
                               {
                                   parameter->beginChangeGesture();
                                   parameter->setValueNotifyingHost(parameter->getValue() >= 0.5f ? 0.0f : 1.0f);
                                   parameter->endChangeGesture();
                               }
                               safeThis->scaledUi->repaint();
                           }
                           else if (result >= idPolarityUniBase && result < idPolarityBiBase + ModulationMatrix::routeCount)
                           {
                               const bool bipolar = result >= idPolarityBiBase;
                               safeThis->setRoutePolarity(result - (bipolar ? idPolarityBiBase : idPolarityUniBase),
                                                          bipolar ? ModulationMatrix::RoutePolarity::bipolar
                                                                  : ModulationMatrix::RoutePolarity::unipolar);
                           }
                           else if (result >= idRemoveBuiltInBase && result < idRemoveBuiltInBase + (int) kBuiltInDepthIds.size())
                           {
                               safeThis->resetParameterToDefault(kBuiltInDepthIds[(size_t) (result - idRemoveBuiltInBase)]);
                               safeThis->refreshBuiltInMappingLabel();
                           }
                           else if (result == idClearClickedSource && clickedSource > 0)
                           {
                               safeThis->clearAllRoutesForSource(clickedSource);
                               safeThis->refreshBuiltInMappingLabel();
                           }
                           else if (result == idResetParam)
                           {
                               safeThis->resetParameterToDefault(paramId);
                           }
                           else if (result == idResetMacroAndClear && clickedMacroIndex >= 0)
                           {
                               safeThis->resetParameterToDefault(ModulationMatrix::macroParameterIds[(size_t) clickedMacroIndex]);
                               safeThis->clearAllRoutesForSource((int) ModulationMatrix::Source::macro1 + clickedMacroIndex);
                           }
                           else if (result == idClearAllSourceRoutes && clickedMacroIndex >= 0)
                           {
                               safeThis->clearAllRoutesForSource((int) ModulationMatrix::Source::macro1 + clickedMacroIndex);
                           }
                           else if (result == idClearAllDestRoutes)
                           {
                               safeThis->clearAllRoutesForDestination(paramId);
                           }
                           else if (result == idClearClickedMatrixRoute && clickedMatrixRoute >= 0)
                           {
                               safeThis->clearRoute(clickedMatrixRoute);
                               safeThis->scaledUi->repaint();
                           }
                           else if (result == idResetAllMacros)
                           {
                               safeThis->resetAllMacros();
                           }
                           else if (result == idClearAllMatrixRoutes)
                           {
                               safeThis->clearAllRoutes();
                           }
                           else if (result >= idRemoveSingleRouteBase && result < idRemoveSingleRouteBase + ModulationMatrix::routeCount)
                           {
                               safeThis->clearRoute(result - idRemoveSingleRouteBase);
                               safeThis->scaledUi->repaint();
                           }
                           else if (result >= idQuickMapSourceBase && destIdx >= 0)
                           {
                               const int src = result - idQuickMapSourceBase;
                               const int route = safeThis->findRouteForMapping(src, destIdx, -1);
                               if (route >= 0)
                               {
                                   safeThis->matrixSourceControls[(size_t) route].comboBox.setSelectedItemIndex(src, juce::sendNotificationSync);
                                   safeThis->matrixDestinationControls[(size_t) route].comboBox.setSelectedItemIndex(destIdx, juce::sendNotificationSync);
                                   safeThis->matrixAmountControls[(size_t) route].slider.setValue(0.35, juce::sendNotificationSync);
                                   safeThis->setRoutePolarity(route, ModulationMatrix::RoutePolarity::unipolar);
                                   safeThis->updateMatrixSummaryButton();
                                   safeThis->scaledUi->repaint();
                               }
                               else
                               {
                                   safeThis->parameterInfoLabel.setText("MATRIX FULL // Right-click to remove a mapping first",
                                                                        juce::dontSendNotification);
                               }
                           }
                       });
    return true;
}

float SkiftAudioProcessorEditor::getRouteAmount(int route) const
{
    return juce::isPositiveAndBelow(route, ModulationMatrix::routeCount)
        ? (float) matrixAmountControls[(size_t) route].slider.getValue() : 0.0f;
}

ModulationMatrix::SourceStates SkiftAudioProcessorEditor::currentSourceStates() const
{
    const auto on = [this] (const char* id)
    {
        const auto* value = audioProcessor.apvts.getRawParameterValue(id);
        return value != nullptr && value->load() >= 0.5f;
    };
    ModulationMatrix::SourceStates states;
    states.lfo1On = on("LFO_ENABLE");
    states.lfo2On = on("LFO2_ENABLE");
    states.stepOn = on("STEP_LFO_ENABLE");
    states.lfo1Unipolar = on("LFO_UNIPOLAR");
    states.lfo2Unipolar = on("LFO2_UNIPOLAR");
    return states;
}

int SkiftAudioProcessorEditor::getRoutePolarity(int route) const
{
    const auto* value = juce::isPositiveAndBelow(route, ModulationMatrix::routeCount)
        ? audioProcessor.apvts.getRawParameterValue(ModulationMatrix::polarityParameterIds[(size_t) route]) : nullptr;
    return value != nullptr ? (int) value->load() : 0;
}

bool SkiftAudioProcessorEditor::isRouteBipolar(int route, const ModulationMatrix::SourceStates& states) const
{
    return juce::isPositiveAndBelow(route, ModulationMatrix::routeCount)
        && ModulationMatrix::routeIsBipolar(getRoutePolarity(route),
                                            matrixSourceControls[(size_t) route].comboBox.getSelectedItemIndex(), states);
}

void SkiftAudioProcessorEditor::setRoutePolarity(int route, ModulationMatrix::RoutePolarity polarity)
{
    if (! juce::isPositiveAndBelow(route, ModulationMatrix::routeCount) || getRoutePolarity(route) == (int) polarity)
        return;
    if (auto* parameter = audioProcessor.apvts.getParameter(ModulationMatrix::polarityParameterIds[(size_t) route]))
    {
        parameter->beginChangeGesture();
        parameter->setValueNotifyingHost(parameter->convertTo0to1((float) polarity));
        parameter->endChangeGesture();
    }
    refreshRoutePolarityButtons();
    scaledUi->repaint();
}

void SkiftAudioProcessorEditor::refreshRoutePolarityButtons()
{
    const auto states = currentSourceStates();
    for (int r = 0; r < ModulationMatrix::routeCount; ++r)
    {
        auto& button = matrixPolarityButtons[(size_t) r];
        const bool routed = matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex() != (int) ModulationMatrix::Source::none;
        const bool bipolar = isRouteBipolar(r, states);
        button.setButtonText(bipolar ? "BI" : "UNI");
        button.setToggleState(bipolar, juce::dontSendNotification);
        button.setEnabled(routed);
        button.setTooltip(bipolar ? "BI: swings around the knob value, to the end point and its mirror. Click for UNI."
                                  : "UNI: sweeps from the knob value to the end point. Click for BI.");
    }
}

// Knob travel (0..1) of the span the route sweeps and of where it is now, through the same polarity
// helpers the voices use: the ring shows what is heard, clipped where the parameter range ends
SkiftAudioProcessorEditor::RouteSpan SkiftAudioProcessorEditor::getRouteSpan(
    int route, const juce::Slider& slider, const ModulationMatrix::SourceStates& states) const
{
    const int src = matrixSourceControls[(size_t) route].comboBox.getSelectedItemIndex();
    const int dst = matrixDestinationControls[(size_t) route].comboBox.getSelectedItemIndex();
    const int polarity = getRoutePolarity(route);
    const float amount = getRouteAmount(route);
    const auto range = ModulationMatrix::routeModulationRange(amount, ModulationMatrix::routeIsBipolar(polarity, src, states));

    // Without a sounding voice nothing is modulated
    const float live = audioProcessor.getActiveVoiceCount() > 0
        ? ModulationMatrix::routeSourceMap(polarity, src, states)(audioProcessor.getVisualModulationSourceValue(src)) * amount
        : 0.0f;

    RouteSpan span;
    span.start = getModulatedSliderPosition(slider, dst, range.getStart());
    span.end   = getModulatedSliderPosition(slider, dst, range.getEnd());
    span.now   = getModulatedSliderPosition(slider, dst, live);
    return span;
}

juce::String SkiftAudioProcessorEditor::envelopePrefixFor(const juce::Component* component) const
{
    // The amp envelope is left out: bypassing it would leave a voice with no envelope at all
    const std::array<std::pair<const juce::Component*, const char*>, 10> envelopeParts {{
        { filterEnvComponent.get(), "FILT" },  { &envTabFiltButton, "FILT" },
        { filterEnv2Component.get(), "FILT2" }, { &envTabFilt2Button, "FILT2" },
        { modEnvComponent.get(), "MOD" },      { &envTabModButton, "MOD" },
        { modEnv2Component.get(), "MOD2" },    { &envTabMod2Button, "MOD2" },
        { modEnv3Component.get(), "MOD3" },    { &envTabMod3Button, "MOD3" } }};
    for (auto* c = component; c != nullptr && c != this; c = c->getParentComponent())
        for (const auto& [part, prefix] : envelopeParts)
            if (c == part)
                return prefix;
    return {};
}

// The amount that puts a route's point 2 at `position` of the knob's travel (the closest one within -1..+1)
float SkiftAudioProcessorEditor::amountForSliderPosition(const juce::Slider& slider, int destination, float position) const
{
    if (destination >= (int) ModulationMatrix::Destination::parameterFirst)
        if (auto* parameter = audioProcessor.apvts.getParameter(slider.getDescription()))
            return juce::jlimit(-1.0f, 1.0f, position - parameter->convertTo0to1((float) slider.getValue()));

    // The other destinations scale the amount in their own unit; the knob position rises with the amount
    float low = -1.0f, high = 1.0f;
    for (int step = 0; step < 32; ++step)
    {
        const float middle = 0.5f * (low + high);
        (getModulatedSliderPosition(slider, destination, middle) < position ? low : high) = middle;
    }
    return 0.5f * (low + high);
}

float SkiftAudioProcessorEditor::getModulatedSliderPosition(const juce::Slider& slider,
                                                                     int destination,
                                                                     float modulation) const
{
    auto* parameter = audioProcessor.apvts.getParameter(slider.getDescription());
    if (parameter == nullptr)
        return (float) juce::jlimit(0.0, 1.0,
            (slider.getValue() - slider.getMinimum())
                / juce::jmax(1.0e-6, slider.getMaximum() - slider.getMinimum()));

    // Parameter destinations move the knob itself: the amount is a share of its travel
    if (destination >= (int) ModulationMatrix::Destination::parameterFirst)
        return juce::jlimit(0.0f, 1.0f, parameter->convertTo0to1((float) slider.getValue()) + modulation);

    float value = (float) slider.getValue();
    using D = ModulationMatrix::Destination;
    switch ((D) destination)
    {
    case D::pitch:         value += modulation * 12.0f; break;
    case D::osc1Pwm: case D::osc2Pwm: case D::osc3Pwm:
    case D::pwm:           value += modulation * 0.98f; break;
    case D::filterCutoff:
    case D::filter1Cutoff:
    case D::filter2Cutoff:
    case D::filterCutoffWide: value *= std::pow(2.0f, modulation * 10.0f); break;
    case D::osc1FmFreq: case D::osc2FmFreq: case D::osc3FmFreq:
    case D::osc1FmDepth: case D::osc2FmDepth: case D::osc3FmDepth: value += modulation * 1000.0f; break;
    case D::osc1Detune: case D::osc2Detune: case D::osc3Detune:    value += modulation * 50.0f; break;
    case D::osc1Phase: case D::osc2Phase: case D::osc3Phase:       value += modulation * 360.0f; break;
    case D::pitchWide:     value += modulation * 24.0f; break;
    case D::osc1Pitch:
    case D::osc2Pitch:
    case D::osc3Pitch:     value += modulation * 96.0f; break;
    case D::osc1Fine:
    case D::osc2Fine:
    case D::osc3Fine:      value += modulation * 2.0f; break;
    case D::filter1Res:
    case D::filter2Res:    value += modulation * 7.5f; break;
    case D::filterDrive:
    case D::filter2Drive:  value += modulation * 24.0f; break;
    case D::masterPan:     value += modulation * 2.0f; break;
    case D::amp:           value += juce::Decibels::gainToDecibels(juce::jmax(0.001f, 1.0f + modulation)); break;
    default:               value += modulation; break;
    }

    const auto& range = parameter->getNormalisableRange();
    value = juce::jlimit(range.start, range.end, value);
    return juce::jlimit(0.0f, 1.0f, parameter->convertTo0to1(value));
}

juce::String SkiftAudioProcessorEditor::mappingSummaryForSlider(const juce::Slider& slider) const
{
    juce::StringArray summaries;
    const auto sourceNames = ModulationMatrix::sourceNames();
    const auto paramId = slider.getDescription();

    for (int r = 0; r < ModulationMatrix::routeCount; ++r)
    {
        const int src = matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex();
        const int dst = matrixDestinationControls[(size_t) r].comboBox.getSelectedItemIndex();
        if (src == (int) ModulationMatrix::Source::none
            || ! ModulationMatrix::routeTargetsSlider(dst, paramId))
            continue;

        summaries.add(sourceNames[src] + " " + ModulationMatrix::amountText(dst, getRouteAmount(r)));
    }
    return summaries.joinIntoString(" | ");
}

void SkiftAudioProcessorEditor::configureSliderPopups(juce::Component& parent)
{
    for (int i = 0; i < parent.getNumChildComponents(); ++i)
    {
        auto* child = parent.getChildComponent(i);
        if (auto* s = dynamic_cast<juce::Slider*>(child))
        {
            s->setPopupDisplayEnabled(true, false, scaledUi.get());
            s->setScrollWheelEnabled(true);
        }
        configureSliderPopups(*child);
    }
}

void SkiftAudioProcessorEditor::restoreHeaderText()
{
    if (isMappingActive())
    {
        parameterInfoLabel.setText("MAPPING " + activeMappingLabel
                                       + " // Drag any highlighted knob vertically  |  Alt+Click removes  |  Click MAP to finish",
                                   juce::dontSendNotification);
        return;
    }
    // The FX page has no title strip any more: how the rack works is told here instead
    parameterInfoLabel.setText(activeViewTab == ViewTab::fx
                                   ? "FX RACK  //  Signal runs left to right  |  A slot's title picks its effect, its corner grip moves it  |  Right-Click any knob: Reset, Unmap or Quick-Map"
                                   : "SKIFT  //  Right-Click any knob: Reset, Unmap or Quick-Map  |  Scroll wheel on any list",
                               juce::dontSendNotification);
}

void SkiftAudioProcessorEditor::updateParameterInfo(juce::Component* source)
{
    if (! SynthUi::showTooltips)
    {
        restoreHeaderText();
        return;
    }

    // JUCE composites (lists, editable selectors and text fields) can deliver the event
    // from an internal child. Use the nearest control or painted region with help.
    for (auto* target = source; target != nullptr && target != this; target = target->getParentComponent())
    {
        if (dynamic_cast<juce::Label*>(target) != nullptr
            && dynamic_cast<juce::ComboBox*>(target->getParentComponent()) != nullptr)
            continue;

        auto title = target->getTitle().trim();
        auto help = juce::String();
        if (auto* client = dynamic_cast<juce::TooltipClient*>(target))
            help = client->getTooltip().trim();

        const auto description = target->getDescription().trim();
        const auto* parameter = description.isEmpty() ? nullptr : audioProcessor.apvts.getParameter(description);
        if (parameter != nullptr && title.isEmpty())
            title = parameter->getName(100);
        if ((help.isEmpty() || help == title) && parameter == nullptr && description.isNotEmpty())
            help = description;

        if (title.isEmpty() && help.isEmpty())
            if (auto* button = dynamic_cast<juce::Button*>(target))
                title = button->getButtonText();

        if (title.isEmpty() && help.isEmpty())
            continue;

        auto text = title;
        auto* slider = dynamic_cast<juce::Slider*>(target);
        if (slider != nullptr && slider == readoutSlider.getComponent())
        {
            text += "  //  " + slider->getTextFromValue(slider->getValue());
            const auto mod = mappingSummaryForSlider(*slider);
            if (mod.isNotEmpty())
                text += "  //  MOD: " + mod;
        }
        if (help.isNotEmpty() && ! help.equalsIgnoreCase(title))
            text = text.isEmpty() ? help : text + "  //  " + help;

        if (slider != nullptr && isMappingActive()
            && ModulationMatrix::destinationForParameterId(description) >= 0)
            text = "MAP " + activeMappingLabel + " > " + text + "  [Drag Up/Down]";

        parameterInfoLabel.setText(text, juce::dontSendNotification);
        return;
    }

    if (source == scaledUi.get() && meterBounds.contains(scaledUi->getMouseXYRelative()))
        parameterInfoLabel.setText("Master output level  //  Left and right channels", juce::dontSendNotification);
    else
        restoreHeaderText();
}

void SkiftAudioProcessorEditor::mouseEnter(const juce::MouseEvent& event)
{
    const auto rel = event.getEventRelativeTo(this);
    if (isMappingActive())
        if (auto* s = findMappableSliderAt(rel.getPosition())) { updateParameterInfo(s); return; }
    updateParameterInfo(event.originalComponent);
}

// The knob whose label (and the header) shows its value: the one pressed or just turned by the wheel
void SkiftAudioProcessorEditor::setReadoutSlider(juce::Slider* slider)
{
    if (slider == readoutSlider.getComponent())
        return;

    if (auto* previous = readoutLabel.getComponent())
    {
        previous->getProperties().remove("showValue");
        previous->repaint();
    }
    readoutSlider = slider;
    readoutLabel = nullptr;

    // Its label is the nearest one straight below it in the same parent
    if (slider != nullptr)
        if (auto* parent = slider->getParentComponent())
            for (auto* child : parent->getChildren())
                if (auto* label = dynamic_cast<juce::Label*>(child);
                    label != nullptr && label->isVisible()
                    && std::abs(label->getBounds().getCentreX() - slider->getBounds().getCentreX()) <= 3
                    && label->getY() >= slider->getBottom() - 3 && label->getY() - slider->getBottom() < 60
                    && (readoutLabel == nullptr || label->getY() < readoutLabel->getY()))
                    readoutLabel = label;

    if (auto* current = readoutLabel.getComponent())
    {
        current->getProperties().set("showValue", true);
        current->repaint();
    }
}

void SkiftAudioProcessorEditor::updateHoveredModulation(juce::Slider* knob, int route)
{
    if (hoveredModKnob == knob && hoveredRingRoute == route)
        return;

    auto repaintKnobArea = [this](juce::Slider* s)
    {
        if (s != nullptr && scaledUi != nullptr && isOnPage(*s) && ! s->getBounds().isEmpty())
        {
            auto area = scaledUi->getLocalArea(s, s->getLocalBounds()).expanded(44, 34);
            area.setY(juce::jmax(0, area.getY() - 24));
            area.setHeight(area.getHeight() + 24);
            scaledUi->repaint(area);
        }
    };

    auto* prevKnob = hoveredModKnob;
    hoveredModKnob = knob;
    hoveredRingRoute = route;
    repaintKnobArea(prevKnob);
    if (hoveredModKnob != prevKnob)
        repaintKnobArea(hoveredModKnob);
}

void SkiftAudioProcessorEditor::mouseMove(const juce::MouseEvent& event)
{
    const auto rel = event.getEventRelativeTo(this);
    if (isMappingActive())
    {
        updateHoveredModulation(nullptr, -1);
        if (auto* s = findMappableSliderAt(rel.getPosition()))
        {
            setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
            updateParameterInfo(s);
            return;
        }
    }
    setMouseCursor(juce::MouseCursor::NormalCursor);

    // Hovering a modulation ring or dot: highlight its exact colour-coded ring + dot and show its badge
    if (! isMappingActive())
    {
        if (const auto hit = findMappingRingAt(scaledUi->getLocalPoint(this, rel.position)); hit.slider != nullptr)
        {
            updateHoveredModulation(hit.slider, hit.route);
            if (SynthUi::showTooltips)
            {
                const int source = matrixSourceControls[(size_t) hit.route].comboBox.getSelectedItemIndex();
                const int destination = matrixDestinationControls[(size_t) hit.route].comboBox.getSelectedItemIndex();
                parameterInfoLabel.setText(ModulationMatrix::sourceNames()[source].toUpperCase() + " > " + hit.slider->getTitle()
                                               + "  //  " + ModulationMatrix::amountText(destination, getRouteAmount(hit.route))
                                               + (isRouteBipolar(hit.route, currentSourceStates()) ? " BI" : " UNI")
                                               + "  //  Drag ring/dot to change  |  Shift = free  |  Double-click removes  |  Right-click: UNI / BI",
                                           juce::dontSendNotification);
            }
            return;
        }

        // Hovering a routed knob directly: light up all its rings & dots in distinct colours so each can be distinguished
        if (auto* hoveredSlider = dynamic_cast<juce::Slider*>(event.originalComponent))
        {
            if (std::find(mappableSliders.begin(), mappableSliders.end(), hoveredSlider) != mappableSliders.end())
                updateHoveredModulation(hoveredSlider, -1);
            else
                updateHoveredModulation(nullptr, -1);
        }
        else
        {
            updateHoveredModulation(nullptr, -1);
        }
    }

    updateParameterInfo(event.originalComponent);
}

void SkiftAudioProcessorEditor::mouseDown(const juce::MouseEvent& event)
{
    if (event.mods.isPopupMenu())
    {
        if (showParameterContextMenu(event.originalComponent, event.getScreenPosition()))
            return;
    }

    const auto rel = event.getEventRelativeTo(this);

    // Outside MAP mode a mapping is changed by dragging its ring; a double-click on the ring removes it
    if (! isMappingActive() && ! event.mods.isPopupMenu())
        if (const auto hit = findMappingRingAt(scaledUi->getLocalPoint(this, rel.position)); hit.slider != nullptr)
        {
            if (event.getNumberOfClicks() >= 2)
            {
                clearRoute(hit.route);
                updateHoveredModulation(nullptr, -1);
                scaledUi->repaint();
                return;
            }
            // A mapping belongs to one knob: a shared route is split before this knob's ring moves
            splitSharedRoute(hit.route, *hit.slider);
            updateHoveredModulation(hit.slider, hit.route);
            mappingDragRoute = hit.route;
            mappingDragSlider = hit.slider;
            mappingDragStartY = rel.position.y;
            mappingDragStartAmount = getRouteAmount(hit.route);
            mappingDragStartPosition = getModulatedSliderPosition(
                *hit.slider, matrixDestinationControls[(size_t) hit.route].comboBox.getSelectedItemIndex(), mappingDragStartAmount);
            return;
        }

    auto* slider = isMappingActive() ? findMappableSliderAt(rel.getPosition()) : nullptr;

    // A pressed knob shows its value until the button is released
    if (slider == nullptr && ! event.mods.isPopupMenu())
        setReadoutSlider(dynamic_cast<juce::Slider*>(event.originalComponent));
    updateParameterInfo(slider != nullptr ? slider : event.originalComponent);
    if (slider == nullptr) return;

    // Alt-click or double-click: take this mapping away again
    if (event.mods.isAltDown() || event.getNumberOfClicks() >= 2) { removeMapping(*slider); return; }

    // Point 1 is the knob's value (the knob itself does not move); the drag places point 2
    mappingDragRoute = beginMappingDrag(*slider);
    if (mappingDragRoute >= 0)
    {
        mappingDragSlider = slider;
        mappingDragStartY = rel.position.y;
        mappingDragStartAmount = getRouteAmount(mappingDragRoute);
        mappingDragStartPosition = getModulatedSliderPosition(
            *slider, matrixDestinationControls[(size_t) mappingDragRoute].comboBox.getSelectedItemIndex(), mappingDragStartAmount);
    }
}

void SkiftAudioProcessorEditor::mouseDrag(const juce::MouseEvent& event)
{
    if (mappingDragRoute >= 0 && mappingDragSlider != nullptr)
    {
        // Whole steps of the destination's unit (semitones, cents, 0.1 oct, percent); Shift drags freely and slower
        const auto rel = event.getEventRelativeTo(this);
        const bool fine = event.mods.isShiftDown();
        const int destination = matrixDestinationControls[(size_t) mappingDragRoute].comboBox.getSelectedItemIndex();
        const auto scale = ModulationMatrix::amountScale(destination);
        // The drag moves point 2 along the knob's travel (240 px for all of it); the amount is what puts it there
        const float pxRange = (fine ? 960.0f : 240.0f) * uiScale;
        const float endPosition = juce::jlimit(0.0f, 1.0f, mappingDragStartPosition + (mappingDragStartY - rel.position.y) / pxRange);
        float amount = amountForSliderPosition(*mappingDragSlider, destination, endPosition);
        if (! fine)
            amount = std::round(amount * scale.span / scale.step) * scale.step / scale.span;
        setMappingAmount(mappingDragRoute, amount);
        mappingDragFine = fine;
        const int source = matrixSourceControls[(size_t) mappingDragRoute].comboBox.getSelectedItemIndex();
        parameterInfoLabel.setText(ModulationMatrix::sourceNames()[source].toUpperCase() + " > " + mappingDragSlider->getTitle() + "  //  "
                                       + ModulationMatrix::amountText(destination, getRouteAmount(mappingDragRoute), fine)
                                       + (isRouteBipolar(mappingDragRoute, currentSourceStates()) ? "  BI" : "  UNI")
                                       + "  [Route " + juce::String(mappingDragRoute + 1) + "]  (Shift = free)",
                                   juce::dontSendNotification);
        scaledUi->repaint();
        return;
    }
    updateParameterInfo(event.originalComponent);
}

void SkiftAudioProcessorEditor::mouseUp(const juce::MouseEvent& event)
{
    mappingDragRoute = -1;
    mappingDragSlider = nullptr;
    const auto rel = event.getEventRelativeTo(this);
    if (! isMappingActive() && scaledUi != nullptr)
    {
        if (const auto hit = findMappingRingAt(scaledUi->getLocalPoint(this, rel.position)); hit.slider != nullptr)
            updateHoveredModulation(hit.slider, hit.route);
        else
            updateHoveredModulation(nullptr, -1);
    }
    scaledUi->repaint();

    // Released: back to the name, or to the default text once the pointer has left the knob
    setReadoutSlider(nullptr);
    auto* hovered = event.source.getComponentUnderMouse();
    updateParameterInfo(isParentOf(hovered) ? hovered : nullptr);
}

void SkiftAudioProcessorEditor::mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails&)
{
    // The knob has already moved (components get the wheel before their listeners): show its value for a moment
    auto* slider = dynamic_cast<juce::Slider*>(event.originalComponent);
    if (slider == nullptr || ! slider->isScrollWheelEnabled() || ! slider->isEnabled() || isMappingActive())
        return;

    setReadoutSlider(slider);
    updateParameterInfo(slider);
    const int token = ++wheelReadoutToken;
    juce::Timer::callAfterDelay(900, [safeThis = juce::Component::SafePointer<SkiftAudioProcessorEditor>(this), token]
    {
        if (safeThis == nullptr || token != safeThis->wheelReadoutToken
            || juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown())
            return;
        safeThis->setReadoutSlider(nullptr);
        auto* hovered = juce::Desktop::getInstance().getMainMouseSource().getComponentUnderMouse();
        safeThis->updateParameterInfo(safeThis->isParentOf(hovered) ? hovered : nullptr);
    });
}

void SkiftAudioProcessorEditor::mouseExit(const juce::MouseEvent&)
{
    if (! isMouseOver(true) && mappingDragSlider == nullptr)
        updateHoveredModulation(nullptr, -1);
    if (! isMouseOver(true) && readoutSlider == nullptr)
        restoreHeaderText();
}

juce::String SkiftAudioProcessorEditor::formatMacroSliderValue(const juce::String& id, double value)
{
    const auto signedStr = [](double v, int dec)
    {
        if (std::abs(v) < 0.0005) v = 0.0;
        return juce::String(v >= 0.0 ? "+" : "") + juce::String(v, dec);
    };

    if (id == "GLIDE_TIME") return juce::String(value, 0) + "ms";
    if (id == "PITCH_BEND_RANGE") return juce::String(value, 0) + "st";
    if (id == "TUNING_TRANSPOSE")
    {
        const int st = juce::roundToInt(value);
        return (st > 0 ? "+" : "") + juce::String(st) + "st";
    }
    if (id == "MASTER_PITCH")
        return (value > 0.005 ? "+" : "") + juce::String(value, 2) + "st";
    if (id == "TUNING_FINE")
    {
        const int ct = juce::roundToInt(value);
        return (ct > 0 ? "+" : "") + juce::String(ct) + "ct";
    }
    if (id == "TUNING_GLIDE2")
    {
        const int p = juce::roundToInt(value * 100.0);
        return (p > 0 ? "+" : "") + juce::String(p) + "%";
    }
    if (id == "VOICE_COUNT") return juce::String(value, 0) + "v";
    if (id == "VOICE_UNISON_DETUNE") return juce::String(value, 0) + "ct";
    if (id == "VOICE_UNISON_WIDTH") return juce::String(juce::roundToInt(value * 100.0)) + "%";
    if (id == "MASTER_WIDTH") return juce::String(juce::roundToInt(value * 100.0)) + "%";
    if (id == "FILTER1_LEVEL" || id == "FILTER2_LEVEL")
        return (value > 0.05 ? "+" : "") + juce::String(value, 1) + "dB";
    if (id == "FILTER_MIX")
    {
        // Centre keeps both filters at full level; either side fades the other filter out
        const int f1 = juce::roundToInt(juce::jmin(1.0, 2.0 * (1.0 - value)) * 100.0);
        const int f2 = juce::roundToInt(juce::jmin(1.0, 2.0 * value) * 100.0);
        return juce::String(f1) + ":" + juce::String(f2);
    }
    if (id == "VELOCITY_SENSITIVITY" || id == "MOD_WHEEL_DEPTH" || id.startsWith("MACRO_")
        || id == "FILTER_KEYTRACK" || id == "ARP_GATE" || id == "ARP_SWING")
        return juce::String(juce::roundToInt(value * 100.0)) + "%";
    if (id == "ARP_MULTIPLY")
        return juce::String(value, 2) + "x";
    if (id.startsWith("MOD_MATRIX_") && id.endsWith("_AMOUNT"))
    {
        const int p = juce::roundToInt(value * 100.0);
        return juce::String(p > 0 ? "+" : "") + juce::String(p) + "%";
    }
    if (id == "MASTER_GAIN_DB" || id == "FILTER_DRIVE") return juce::String(value, 1) + "dB";
    if (id == "MASTER_PAN")
    {
        if (std::abs(value) < 0.005) return "C";
        return juce::String(value < 0.0 ? "L" : "R") + juce::String(juce::roundToInt(std::abs(value) * 100.0));
    }
    if (id == "ARP_RATE") return juce::String(value, 1) + "Hz";
    if (id == "ARP_OCTAVES") return juce::String(value, 0) + " oct";
    if (id == "MOD_ENV_PITCH_DEPTH") return signedStr(value, 1) + "st";
    if (id == "FILTER_ENV_DEPTH" || id == "MOD_ENV_FILTER_DEPTH") return signedStr(value * 10.0, 1) + "oct";
    if (id == "MOD_ENV_PWM_DEPTH") return signedStr(value * 35.0, 0) + "%";
    return juce::String(value, 2);
}

void SkiftAudioProcessorEditor::moveEditorChildrenToScaledUi()
{
    std::vector<juce::Component*> children;
    for (int i = 0; i < getNumChildComponents(); ++i)
        // The resize corner stays on the editor itself, so it keeps to the real window corner at every size
        if (auto* c = getChildComponent(i); c != scaledUi.get() && c != resizableCorner.get())
            children.push_back(c);
    for (auto* c : children)
    {
        const bool wasVisible = c->isVisible();   // overlays such as the preset browser start hidden
        scaledUi->addChildComponent(*c);
        c->setVisible(wasVisible);
    }
}

void SkiftAudioProcessorEditor::updateWindowConstraints()
{
    const bool kbVis = showKeyboardToggle.getToggleState();
    const int h = kbVis ? (baseHeight + keyboardHeight) : baseHeight;
    if (auto* c = getConstrainer())
    {
        c->setFixedAspectRatio((double) baseWidth / (double) h);
        const int minW = baseWidth / 2; // Allow 50% zoom preset cleanly
        c->setMinimumSize(minW, (int) std::round((double) minW * (double) h / (double) baseWidth));
    }
}

//==============================================================================
// The names of the voice panel's rows (VOICE, PLAY, CHORD, TUNE, OUT): one font and one width rule,
// shared by the layout (which makes room for the name) and paint() (which draws it)
static juce::Font voiceRowNameFont()
{
    return juce::Font(juce::FontOptions(13.5f).withStyle("Bold")).withExtraKerningFactor(0.08f);
}

static int voiceRowNameWidth(const juce::String& name)
{
    return juce::roundToInt(juce::GlyphArrangement::getStringWidth(voiceRowNameFont(), name)) + 6;
}

void SkiftAudioProcessorEditor::paint(juce::Graphics& g)
{
    g.fillAll(SynthUi::background);
}

void SkiftAudioProcessorEditor::paintOutputMeter(juce::Graphics& g, juce::Rectangle<int> bounds)
{
    if (bounds.isEmpty()) return;

    auto bf = bounds.toFloat();
    SynthUi::drawOledScreen(g, bf, 4.0f, SynthUi::edge);

    auto inner = bf.reduced(5.0f, 4.0f);
    const int activeVoices = audioProcessor.getActiveVoiceCount();
    const int voiceMax = (int) audioProcessor.apvts.getRawParameterValue("VOICE_COUNT")->load();

    auto voiceTextArea = inner.removeFromLeft(44.0f);
    g.setColour(activeVoices > 0 ? (SynthUi::isLightTheme ? SynthUi::accent.darker(0.20f) : SynthUi::accent) : SynthUi::oledTextDim);
    g.setFont(juce::FontOptions(13.5f).withStyle("Bold"));
    g.drawText(juce::String(activeVoices) + "/" + juce::String(voiceMax) + "v",
               voiceTextArea, juce::Justification::centredLeft, false);

    inner.removeFromLeft(4.0f);
    const float barH = (inner.getHeight() - 3.0f) * 0.5f;

    auto drawBar = [&g](juce::Rectangle<float> barRect, float level)
    {
        g.setColour(SynthUi::oledControl);
        g.fillRoundedRectangle(barRect, 2.0f);

        const float db = juce::Decibels::gainToDecibels(juce::jmax(1.0e-4f, level), -48.0f);
        const float norm = juce::jlimit(0.0f, 1.0f, (db + 48.0f) / 51.0f);
        if (norm > 0.005f)
        {
            auto fill = barRect.withWidth(barRect.getWidth() * norm);
            juce::ColourGradient grad(SynthUi::emerald, barRect.getX(), 0.0f,
                                      SynthUi::coral, barRect.getRight(), 0.0f, false);
            grad.addColour(0.72, SynthUi::amber);
            g.setGradientFill(grad);
            g.fillRoundedRectangle(fill, 2.0f);
        }
    };

    drawBar(inner.removeFromTop(barH), smoothedMeterL);
    inner.removeFromTop(3.0f);
    drawBar(inner.removeFromTop(barH), smoothedMeterR);
}

void SkiftAudioProcessorEditor::renderBackdrop(int width, int height)
{
    // Pre-rendered 2x backdrop: either Reference Image 1 schematic PCB traces, classic contours, or clean matte
    constexpr float scale = 2.0f;
    backdrop = juce::Image(juce::Image::RGB, juce::roundToInt((float) width * scale),
                           juce::roundToInt((float) height * scale), false);
    juce::Graphics g(backdrop);
    g.addTransform(juce::AffineTransform::scale(scale));
    g.fillAll(SynthUi::background);

    juce::ignoreUnused(width, height);
}

namespace
{
// Start-up sweep: the lamps cross the window in lampTravelMs and fade out by lampSweepMs; in ambient mode the
// active cards then light up one after another, each warming up (a short swell) over cardWarmMs.
constexpr double lampTravelMs  = 1300.0;
constexpr double lampSweepMs   = 1450.0;
constexpr double cardsOnFromMs = 900.0;
constexpr double cardStepMs    = 55.0;
constexpr double cardWarmMs    = 300.0;
// Ambient glow in the gaps: next to dark at rest, lit by the card's drive (sound, envelopes, LFOs)
constexpr float glowRest  = 0.04f;
constexpr float glowSwing = 3.0f;
// The output drives the glow from glowFloorDb up to 0 dB, expanded so soft playing stays dim
constexpr float glowFloorDb = -24.0f;
constexpr float glowCurve   = 2.5f;
}

// The cards that light the gaps on the page on show, in signal-flow order (the order they light up in)
std::vector<SkiftAudioProcessorEditor::BacklitCard> SkiftAudioProcessorEditor::backlitCards() const
{
    const auto isOn = [this](const char* parameterId)
    {
        const auto* value = audioProcessor.apvts.getRawParameterValue(parameterId);
        return value == nullptr || value->load() > 0.5f;
    };
    std::vector<BacklitCard> cards;
    const auto add = [&cards](juce::Rectangle<int> bounds, juce::Colour colour, bool active,
                              BacklightDrive drive = BacklightDrive::steady)
    {
        if (! bounds.isEmpty())
            cards.push_back({ bounds, colour, active, drive });
    };
    constexpr auto audio = BacklightDrive::audio, envelope = BacklightDrive::envelope, lfo = BacklightDrive::lfo;
    const auto cardOf = [](const juce::Component& c) { return c.isVisible() ? c.getBounds() : juce::Rectangle<int>(); };

    if (lfoPanelExpanded())
    {
        add(lfoPanelBounds, SynthUi::emerald, true, lfo);
    }
    else if (activeViewTab == ViewTab::synth)
    {
        add(cardOf(osc1), SynthUi::accent, isOn("OSC1_ENABLE"), audio);
        add(cardOf(osc2), SynthUi::accent, isOn("OSC2_ENABLE"), audio);
        add(cardOf(osc3), SynthUi::accent, isOn("OSC3_ENABLE"), audio);
        add(cardOf(filter1Component), SynthUi::amber, isOn("FILTER1_ENABLE"), audio);
        add(filterCentreBounds, SynthUi::accentSoft, true, audio);
        add(cardOf(filter2Component), SynthUi::amber, isOn("FILTER2_ENABLE"), audio);
        add(envPanelBounds, SynthUi::amber, true, envelope);
        add(lfoPanelBounds, SynthUi::emerald, true, lfo);
        add(macroPanelBounds, SynthUi::violet, true);
        add(voicePanelBounds, SynthUi::emerald, true, audio);
    }
    else if (activeViewTab == ViewTab::fx)
    {
        add(lfoPanelBounds, SynthUi::emerald, true, lfo);
        add(envPanelBounds, SynthUi::amber, true, envelope);
    }
    else if (activeViewTab == ViewTab::matrix)
    {
        add(matrixPanelBounds, SynthUi::amber, true);
    }
    return cards;
}

juce::RectangleList<int> SkiftAudioProcessorEditor::backlightRegion() const
{
    const auto canvas = scaledUi->getLocalBounds();
    juce::RectangleList<int> region(canvas);
    region.subtract(topBarBounds);
    region.subtract(statusFooterBounds);
    for (const auto& card : backlitCards())
        region.subtract(card.bounds);
    // Every control, display and strip on the page covers the chassis too (the full-window overlays do not)
    for (const auto* child : scaledUi->getChildren())
        if (child->isVisible() && child->getBounds() != canvas)
            region.subtract(child->getBounds());
    region.consolidate();   // fewer, larger strips: each one is a separate redraw
    return region;
}

// The light and the cards' rims are painted above the page's children, so they leave out what an open overlay
// (preset browser, signal flow, settings, an expanded scope) covers
juce::RectangleList<int> SkiftAudioProcessorEditor::pageOverlayArea() const
{
    juce::RectangleList<int> area;
    const std::array<const juce::Component*, 4> overlays { &presetBrowser, &signalFlow, &settingsOverlay, &donateOverlay };
    for (const auto* overlay : overlays)
        if (overlay->isVisible())
            area.add(overlay->getBounds());
    if (waveformVisualizer.isVisible() && waveformVisualizer.isExpanded())
        area.add(waveformVisualizer.getBounds());
    return area;
}

double SkiftAudioProcessorEditor::startupSweepElapsedMs() const
{
    if (startupSweep == nullptr || startupSweepFinished)
        return -1.0;
    return startupSweepStartMs < 0.0 ? 0.0 : juce::Time::getMillisecondCounterHiRes() - startupSweepStartMs;
}

// How strongly a card glows: 0 when off or not lit yet, 1 when on, a little more while it warms up
float SkiftAudioProcessorEditor::backlightLevel(size_t cardIndex, bool cardActive, double sweepElapsedMs) const
{
    if (! SynthUi::ambientActive() || ! cardActive)
        return 0.0f;
    if (sweepElapsedMs < 0.0)
        return 1.0f;
    const double litAt = cardsOnFromMs + (double) cardIndex * cardStepMs;
    if (sweepElapsedMs < litAt)
        return 0.0f;
    const float x = (float) ((sweepElapsedMs - litAt) / cardWarmMs);
    if (x >= 1.0f)
        return 1.0f;
    return juce::jmin(1.0f, x / 0.35f) * (1.0f + 0.45f * std::sin(juce::MathConstants<float>::pi * x));
}

juce::uint64 SkiftAudioProcessorEditor::backlightStateKey() const
{
    if (! SynthUi::ambientActive())
        return 0;
    juce::uint64 key = 1 + (juce::uint64) activeViewTab * 2 + (lfoPanelExpanded() ? 16u : 0u);
    for (const auto& covered : pageOverlayArea())   // an overlay opening or closing changes the gaps
        key = key * 31 + (juce::uint64) (covered.getX() + covered.getWidth() * 7 + covered.getHeight() * 13);
    for (const auto& card : backlitCards())
        key = key * 3 + (card.active ? 2u : 1u);
    return key;
}

// Christmas theme: moss in the chassis gaps and a lip of snow on the cards' top edges, under the light
void SkiftAudioProcessorEditor::paintSeasonalGround(juce::Graphics& g)
{
    if (! SynthUi::isChristmasTheme() || settingsOverlay.isVisible() || donateOverlay.isVisible())
        return;
    const auto canvas = scaledUi->getLocalBounds();
    if (seasonalGaps.isEmpty() || g.getClipBounds().contains(canvas))
        seasonalGaps = backlightRegion();
    const float scale = juce::jlimit(1.0f, 3.0f, g.getInternalContext().getPhysicalPixelScaleFactor());

    std::vector<juce::Rectangle<int>> cardTops;
    for (const auto& card : backlitCards())
        cardTops.push_back(card.bounds);
    if (! statusFooterBounds.isEmpty())
        cardTops.push_back(statusFooterBounds);
    juce::int64 key = (juce::int64) std::lround(scale * 100.0f) * 1000003 + (juce::int64) SynthUi::themeVersion;
    for (const auto& r : seasonalGaps)
        key = key * 31 + r.getX() + r.getY() * 7 + r.getWidth() * 131 + r.getHeight() * 1031;
    for (const auto& c : cardTops)
        key = key * 17 + c.getX() * 3 + c.getY() + c.getWidth() * 5;
    if (key != seasonalGroundKey || ! seasonalGround.isValid())
    {
        seasonalGroundKey = key;
        // Drawn as a native image: the platform caches it, where a software image is copied on every draw
        seasonalGround = juce::NativeImageType().convert(SeasonalDecor::renderGround(canvas, seasonalGaps, cardTops, scale));
    }

    juce::Graphics::ScopedSaveState state(g);
    if (! g.reduceClipRegion(seasonalGaps))
        return;
    for (const auto& covered : pageOverlayArea())
        g.excludeClipRegion(covered);
    g.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
    g.drawImage(seasonalGround, canvas.toFloat());
}

// Christmas theme: a string of lamps round the outside of the synth, along the top and down the sides, sprigs of spruce at a few places and
// gingerbread men sitting on the top edges of three modules, where their legs dangle over nothing but the card
void SkiftAudioProcessorEditor::paintSeasonalTop(juce::Graphics& g)
{
    if (! SynthUi::isChristmasTheme() || settingsOverlay.isVisible() || donateOverlay.isVisible())
        return;
    const auto canvas = scaledUi->getLocalBounds();
    const float scale = juce::jlimit(1.0f, 2.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const juce::int64 key = (juce::int64) std::lround(scale * 100.0f) * 1000003 + (juce::int64) SynthUi::themeVersion
                          + topBarBounds.getBottom() * 7 + canvas.getWidth() * 31 + canvas.getHeight() * 131;
    if (key != seasonalTopKey || ! seasonalTop.isValid())
    {
        seasonalTopKey = key;
        seasonalTop = juce::Image(juce::Image::ARGB, juce::roundToInt((float) canvas.getWidth() * scale),
                                  juce::roundToInt((float) canvas.getHeight() * scale), true);
        juce::Graphics top(seasonalTop);
        top.addTransform(juce::AffineTransform::translation((float) -canvas.getX(), (float) -canvas.getY()).scaled(scale));
        const auto area = canvas.toFloat();
        const float topY = (float) topBarBounds.getBottom() + 1.0f;

        // Spruce first, so the lamps lie over it: two sprigs down each side, hung from just outside the window so
        // they hang along its edge and only their outer shoots reach in over the margin, clear of the controls
        constexpr float down = juce::MathConstants<float>::halfPi;
        SeasonalDecor::drawBranch(top, { area.getX() - 6.0f, area.getY() + area.getHeight() * 0.50f }, down - 0.14f, 72.0f, 1201);
        SeasonalDecor::drawBranch(top, { area.getX() - 6.0f, area.getY() + area.getHeight() * 0.76f }, down - 0.10f, 60.0f, 1237);
        SeasonalDecor::drawBranch(top, { area.getRight() + 6.0f, area.getY() + area.getHeight() * 0.56f }, down + 0.14f, 70.0f, 1213);
        SeasonalDecor::drawBranch(top, { area.getRight() + 6.0f, area.getY() + area.getHeight() * 0.80f }, down + 0.10f, 56.0f, 1229);
        seasonalBulbs = SeasonalDecor::drawLamps(top, area, area.getY() + area.getHeight() * 0.68f);
        seasonalBulbLevels.assign(seasonalBulbs.size(), 1.0f);

    }

    juce::Graphics::ScopedSaveState state(g);
    for (const auto& covered : pageOverlayArea())
        g.excludeClipRegion(covered);
    g.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
    g.drawImage(seasonalTop, canvas.toFloat());
    const auto clip = g.getClipBounds();
    for (size_t i = 0; i < seasonalBulbs.size(); ++i)
        if (clip.intersects(SeasonalDecor::bulbArea(seasonalBulbs[i])))
            SeasonalDecor::drawBulb(g, seasonalBulbs[i], i < seasonalBulbLevels.size() ? seasonalBulbLevels[i] : 1.0f);

    // The gingerbread men, each upright picture turned to his angle; the one being carried hangs and swings
    if (gingerbreadScale != scale || ! gingerbreadImages[0].isValid())
    {
        gingerbreadScale = scale;
        for (size_t i = 0; i < gingerbreadMen.size(); ++i)
        {
            gingerbreadImages[i] = juce::NativeImageType().convert(
                SeasonalDecor::renderGingerbread(gingerbreadMen[i].tall * scale, 0.0f, gingerbreadMen[i].seed, true));
            gingerbreadImages[i + 3] = juce::NativeImageType().convert(
                SeasonalDecor::renderGingerbread(gingerbreadMen[i].tall * scale, 0.0f, gingerbreadMen[i].seed, false));
        }
    }
    for (size_t i = 0; i < gingerbreadMen.size(); ++i)
    {
        if (! gingerbreadShown(i) || ! clip.intersects(gingerbreadArea(i)))
            continue;
        const auto& man = gingerbreadMen[i];
        const bool carried = draggedMan == (int) i;
        const auto& image = gingerbreadImages[man.sitting && ! carried ? i : i + 3];
        const auto centre = gingerbreadCentre(i);
        const float lift = carried ? 1.08f : 1.0f;
        g.drawImageTransformed(image, juce::AffineTransform::translation(-0.5f * (float) image.getWidth(), -0.5f * (float) image.getHeight())
                                          .scaled(lift / scale).rotated(carried ? dragSwing : man.angle).translated(centre));
    }
}

juce::Point<float> SkiftAudioProcessorEditor::gingerbreadCentre(size_t index) const
{
    const auto& man = gingerbreadMen[index];
    if (draggedMan == (int) index)
        return man.at;   // while carried, `at` is his middle
    return { man.at.x, man.at.y - (man.sitting ? 0.17f : 0.49f) * man.tall };
}

bool SkiftAudioProcessorEditor::gingerbreadShown(size_t index) const
{
    const auto& man = gingerbreadMen[index];
    if (! SynthUi::isChristmasTheme() || draggedMan == (int) index || ! man.sitting)
        return SynthUi::isChristmasTheme();
    const auto cards = backlitCards();
    return std::any_of(cards.begin(), cards.end(), [&man](const BacklitCard& c)
    {
        return std::abs((float) c.bounds.getY() - man.at.y) < 0.5f && man.at.x > (float) c.bounds.getX() && man.at.x < (float) c.bounds.getRight();
    });
}

juce::Rectangle<int> SkiftAudioProcessorEditor::gingerbreadArea(size_t index) const
{
    const float size = gingerbreadMen[index].tall * 1.5f + 16.0f;
    return juce::Rectangle<float>(size, size).withCentre(gingerbreadCentre(index)).getSmallestIntegerContainer();
}

int SkiftAudioProcessorEditor::gingerbreadAt(juce::Point<float> p) const
{
    if (! SynthUi::isChristmasTheme() || settingsOverlay.isVisible() || donateOverlay.isVisible())
        return -1;
    for (int i = (int) gingerbreadMen.size() - 1; i >= 0; --i)
    {
        if (! gingerbreadShown((size_t) i))
            continue;
        const auto& man = gingerbreadMen[(size_t) i];
        const auto c = gingerbreadCentre((size_t) i);
        if (juce::Rectangle<float>(0.62f * man.tall, man.tall).withCentre(c).contains(p))
            return i;
    }
    return -1;
}

void SkiftAudioProcessorEditor::pickUpGingerbread(juce::Point<float> p)
{
    const int index = gingerbreadAt(p);
    if (index < 0)
        return;
    seasonalOverlay->repaint(gingerbreadArea((size_t) index));
    const auto centre = gingerbreadCentre((size_t) index);
    draggedMan = index;
    dragGrip = p - centre;
    dragSwing = 0.0f;
    gingerbreadMen[(size_t) index].at = centre;
    seasonalOverlay->repaint(gingerbreadArea((size_t) index).expanded(4));
}

void SkiftAudioProcessorEditor::dragGingerbread(juce::Point<float> p)
{
    if (draggedMan < 0)
        return;
    auto& man = gingerbreadMen[(size_t) draggedMan];
    const auto before = gingerbreadArea((size_t) draggedMan);
    const auto canvas = scaledUi->getLocalBounds().toFloat();
    const auto centre = (p - dragGrip).withX(juce::jlimit(canvas.getX(), canvas.getRight(), p.x - dragGrip.x))
                                       .withY(juce::jlimit(canvas.getY(), canvas.getBottom(), p.y - dragGrip.y));
    // He hangs from where he is held and swings back against the way he is moved
    dragSwing = juce::jlimit(-0.6f, 0.6f, dragSwing * 0.7f - (centre.x - man.at.x) * 0.02f);
    man.at = centre;
    seasonalOverlay->repaint(before.getUnion(gingerbreadArea((size_t) draggedMan)).expanded(6));
}

void SkiftAudioProcessorEditor::dropGingerbread(juce::Point<float> p)
{
    if (draggedMan < 0)
        return;
    dragGingerbread(p);
    const auto index = (size_t) draggedMan;
    auto& man = gingerbreadMen[index];
    const auto before = gingerbreadArea(index);
    const auto centre = man.at;
    draggedMan = -1;

    // Over a module's top edge he sits down on it; anywhere else he stands where he was put
    man.sitting = false;
    const float seatY = centre.y + 0.17f * man.tall;
    for (const auto& card : backlitCards())
        if (centre.x > (float) card.bounds.getX() + 8.0f && centre.x < (float) card.bounds.getRight() - 8.0f
            && std::abs(seatY - (float) card.bounds.getY()) < 14.0f)
        {
            man.sitting = true;
            man.at = { centre.x, (float) card.bounds.getY() };
            break;
        }
    if (! man.sitting)
        man.at = { centre.x, centre.y + 0.49f * man.tall };
    man.angle = (juce::Random::getSystemRandom().nextFloat() - 0.5f) * 0.12f;

    // On the sequencer's grid (or whatever graph the tab shows) he plays a tune
    if (! man.sitting && lfoComponent.isVisible() && ! lfoComponent.getGraphArea().isEmpty())
    {
        const auto grid = scaledUi->getLocalArea(&lfoComponent, lfoComponent.getGraphArea()).toFloat();
        if (grid.contains(centre))
        {
            if (jinglePlayer == nullptr)
                jinglePlayer = std::make_unique<JinglePlayer>(audioProcessor.keyboardState);
            jinglePlayer->play();
        }
    }
    seasonalOverlay->repaint(before.getUnion(gingerbreadArea(index)).expanded(6));
}

void SkiftAudioProcessorEditor::updateSeasonalLamps(bool animate)
{
    if (! animate || seasonalOverlay == nullptr || ! SynthUi::isChristmasTheme() || seasonalBulbs.empty()
        || settingsOverlay.isVisible() || donateOverlay.isVisible())
        return;
    const double seconds = juce::Time::getMillisecondCounterHiRes() * 0.001;
    seasonalBulbLevels.resize(seasonalBulbs.size(), 1.0f);
    for (size_t i = 0; i < seasonalBulbs.size(); ++i)
    {
        const float level = SeasonalDecor::bulbLevel(i, seconds);
        if (std::abs(level - seasonalBulbLevels[i]) < 0.01f)
            continue;
        seasonalBulbLevels[i] = level;
        seasonalOverlay->repaint(SeasonalDecor::bulbArea(seasonalBulbs[i]));
    }
}

// The light behind the cards is drawn into backlightImage (at half size, it is all soft light) once per frame
// it changes; every redraw of a gap then only copies its share of that picture
void SkiftAudioProcessorEditor::paintBacklight(juce::Graphics& g)
{
    const double sweepMs = startupSweepElapsedMs();
    if ((sweepMs < 0.0 && ! SynthUi::ambientActive()) || settingsOverlay.isVisible() || donateOverlay.isVisible())
        return;

    // The gaps (and the picture) are worked out again on a full redraw: a new page, layout or setting
    const auto canvas = scaledUi->getLocalBounds();
    if (backlightGaps.isEmpty() || g.getClipBounds().contains(canvas))
    {
        backlightGaps = backlightRegion();
        backlightImageDirty = true;
    }
    if (backlightImageDirty)
        renderBacklightImage(sweepMs);
    if (backlightImageBlank)
        return;

    // The gaps grown by a pixel: the light also catches the cards' rims, so it seems to glide along their edges
    juce::RectangleList<int> withRims;
    for (const auto& gap : backlightGaps)
        withRims.add(gap.expanded(1));
    juce::Graphics::ScopedSaveState state(g);
    if (! g.reduceClipRegion(withRims))
        return;
    for (const auto& covered : pageOverlayArea())
        g.excludeClipRegion(covered);
    g.setOpacity(1.0f);
    g.setImageResamplingQuality(juce::Graphics::mediumResamplingQuality);
    g.drawImage(backlightImage, canvas.toFloat());
}

void SkiftAudioProcessorEditor::renderBacklightImage(double sweepMs)
{
    backlightImageDirty = false;
    backlightImageBlank = true;
    constexpr float scale = 0.5f;
    const auto canvas = scaledUi->getLocalBounds();
    const int w = juce::jmax(1, juce::roundToInt((float) canvas.getWidth() * scale));
    const int h = juce::jmax(1, juce::roundToInt((float) canvas.getHeight() * scale));
    // Drawn by JUCE's own renderer, which fills only the pixels inside the gaps (CoreGraphics shades a gradient's
    // whole box and masks it afterwards), then copied into the native picture that the window draws from
    if (! backlightCanvas.isValid() || backlightCanvas.getWidth() != w || backlightCanvas.getHeight() != h)
    {
        backlightCanvas = juce::Image(juce::Image::ARGB, w, h, true, juce::SoftwareImageType());
        backlightImage = juce::Image(juce::Image::ARGB, w, h, true);
    }
    else
    {
        backlightCanvas.clear(backlightCanvas.getBounds());
    }
    const juce::ScopeGuard copyToNative { [this]
    {
        const juce::Image::BitmapData from(backlightCanvas, juce::Image::BitmapData::readOnly);
        juce::Image::BitmapData to(backlightImage, juce::Image::BitmapData::writeOnly);
        const auto rowBytes = (size_t) juce::jmin(from.width * from.pixelStride, to.width * to.pixelStride);
        for (int y = 0; y < juce::jmin(from.height, to.height); ++y)
            std::memcpy(to.getLinePointer(y), from.getLinePointer(y), rowBytes);
    } };

    juce::Graphics g(backlightCanvas);
    g.addTransform(juce::AffineTransform::scale(scale));
    juce::RectangleList<int> withRims;   // light is only ever seen in the gaps and on the cards' rims
    for (const auto& gap : backlightGaps)
        withRims.add(gap.expanded(1));
    if (! g.reduceClipRegion(withRims))
        return;

    if (sweepMs >= 0.0 && sweepMs < lampSweepMs)
    {
        // Three coloured lamps drift across behind the cards, rising and falling a little
        const auto area = canvas.toFloat();
        const float p = (float) (sweepMs / lampTravelMs);
        const float fade = std::sin(juce::MathConstants<float>::pi * (float) juce::jmin(1.0, sweepMs / lampSweepMs));
        struct Lamp { juce::Colour colour; float y, speed, phase, radius; };
        const Lamp lamps[] { { SynthUi::accent,  0.30f, 1.00f,  0.00f, 0.29f },
                             { SynthUi::emerald, 0.72f, 1.15f, -0.25f, 0.24f },
                             { SynthUi::violet,  0.50f, 0.85f, -0.10f, 0.32f } };
        for (const auto& lamp : lamps)
        {
            const float x = area.getX() + area.getWidth() * (-0.3f + 1.6f * (p * lamp.speed + lamp.phase));
            const float y = area.getY() + area.getHeight() * (lamp.y + 0.12f * std::sin(p * 6.0f + lamp.phase * 9.0f));
            const float r = area.getWidth() * lamp.radius;
            juce::ColourGradient glow(lamp.colour.withAlpha(0.95f * fade), x, y, lamp.colour.withAlpha(0.0f), x + r, y, true);
            glow.addColour(0.35, lamp.colour.withAlpha(0.40f * fade));
            g.setGradientFill(glow);
            g.fillEllipse(x - r, y - r, r * 2.0f, r * 2.0f);
            backlightImageBlank = backlightImageBlank && fade <= 0.004f;
        }
    }

    if (renderSignalLight(w, h, scale))
    {
        backlightImageBlank = false;
        g.drawImageTransformed(signalLightImage, juce::AffineTransform::scale(1.0f / scale));
    }

    const auto cards = backlitCards();
    for (size_t i = 0; i < cards.size(); ++i)
    {
        // A dim resting light at the card's edge, and the drive's three rings on top of it, each one wider and
        // fainter than the last; while a card warms up at start-up its flash rides on the nearest ring
        const float level = backlightLevel(i, cards[i].active, sweepMs);
        if (level <= 0.0f)
            continue;
        const auto rings = backlightRings(cards[i].drive);
        const float nearK = level * (glowRest + glowSwing * rings[0]) + juce::jmax(0.0f, level - 1.0f) * 2.0f;
        const float midK  = level * glowSwing * rings[1];
        const float farK  = level * glowSwing * rings[2];
        // The light comes from a lamp behind the card's middle: it spills out strongest at the middle of each
        // edge and fades towards the corners and outwards, so the cards are not framed by an even band
        const auto spill = [this, &g, &card = cards[i]](float alpha, float spread)
        {
            alpha = juce::jmin(1.0f, alpha);
            if (alpha <= 0.004f)
                return;
            backlightImageBlank = false;
            const auto b = card.bounds.toFloat();
            const float ax = b.getWidth() * 0.5f + spread;
            const float ay = b.getHeight() * 0.5f + spread;
            const float edge = juce::jmin(b.getWidth() * 0.5f / ax, b.getHeight() * 0.5f / ay);
            juce::ColourGradient light(card.colour.withAlpha(alpha), 0.0f, 0.0f, card.colour.withAlpha(0.0f), 1.0f, 0.0f, true);
            light.addColour(edge, card.colour.withAlpha(alpha));
            light.addColour(edge + (1.0f - edge) * 0.4f, card.colour.withAlpha(alpha * 0.3f));
            juce::FillType fill(light);
            fill.transform = juce::AffineTransform::scale(ax, ay).translated(b.getCentreX(), b.getCentreY());
            g.setFillType(fill);
            g.fillRect(b.expanded(spread));
        };
        spill(0.20f * farK, 30.0f);
        spill(0.30f * midK, 14.0f);
        spill(0.45f * nearK, 5.0f);
    }
}

// In ambient mode a lit card also carries a faint hairline of its colour round its edge, and its top is shaded:
// the light sits behind the cards, so their faces turn darker towards the top edge
void SkiftAudioProcessorEditor::paintBacklitRims(juce::Graphics& g)
{
    if (! SynthUi::ambientActive())
        return;
    juce::Graphics::ScopedSaveState overlays(g);
    for (const auto& covered : pageOverlayArea())
        g.excludeClipRegion(covered);
    const double sweepMs = startupSweepElapsedMs();
    const auto cards = backlitCards();
    for (size_t i = 0; i < cards.size(); ++i)
    {
        const float k = backlightLevel(i, cards[i].active, sweepMs);
        if (k <= 0.01f || ! g.clipRegionIntersects(cards[i].bounds))
            continue;
        const auto r = cards[i].bounds.toFloat();
        const auto colour = cards[i].colour;
        g.setColour(colour.withAlpha(juce::jmin(1.0f, 0.06f * k)));
        g.drawRoundedRectangle(r.reduced(0.5f), HardwareSkin::cardRadius, 1.0f);

        juce::Graphics::ScopedSaveState state(g);
        juce::Path inside;
        inside.addRoundedRectangle(r.reduced(1.0f), HardwareSkin::cardRadius);
        g.reduceClipRegion(inside);
        constexpr float shadeDepth = 22.0f;
        g.setGradientFill(juce::ColourGradient(juce::Colours::black.withAlpha(juce::jmin(0.6f, 0.30f * k)), 0.0f, r.getY(),
                                               juce::Colours::black.withAlpha(0.0f), 0.0f, r.getY() + shadeDepth, false));
        g.fillRect(r.withHeight(shadeDepth));
    }
}

// Redraws the lit gaps and, in ambient mode, the cards' rims (not the cards' insides)
void SkiftAudioProcessorEditor::repaintBacklight()
{
    backlightGaps = backlightRegion();
    seasonalGaps = backlightGaps;
    backlightImageDirty = true;
    for (const auto& r : backlightGaps)
        backlightOverlay->repaint(r.expanded(1));
    if (! SynthUi::ambientActive())
        return;
    for (const auto& card : backlitCards())
    {
        auto b = card.bounds;
        scaledUi->repaint(b.removeFromTop(23));
        scaledUi->repaint(b.removeFromBottom(2));
        scaledUi->repaint(b.removeFromLeft(2));
        scaledUi->repaint(b.removeFromRight(2));
    }
}

SkiftAudioProcessorEditor::BacklightRings SkiftAudioProcessorEditor::backlightRings(BacklightDrive drive) const noexcept
{
    return drive == BacklightDrive::steady ? BacklightRings {} : backlightDrives[(size_t) drive];
}

// Called by the 30 Hz UI timer (`animate` on the frames ECO keeps): follows ambient mode switched in another
// window and modules switched on or off, and lets the glow in the gaps follow the sound and the modulators
void SkiftAudioProcessorEditor::updateBacklight(bool animate)
{
    if (ambientButton.getToggleState() != SynthUi::ambientMode)
        ambientButton.setToggleState(SynthUi::ambientMode, juce::dontSendNotification);
    ambientButton.setEnabled(! SynthUi::ecoActive());   // ECO turns the light off whatever AMBIENT says

    if (SynthUi::ambientActive() && animate)
    {
        // Each ring moves towards the one inside it (the nearest towards the drive itself) by a share per
        // frame: the light gathers at the edge in about 0.1 s, reaches half-way in about 0.25 s and far out in
        // about 0.5 s, and drains away outwards in the same order. Shares are given for 30 frames a second.
        const float framesScale = 30.0f / (float) UiFrameRate::framesPerSecond(30);
        const auto share = [framesScale](float perFrameAt30) { return 1.0f - std::pow(1.0f - perFrameAt30, framesScale); };
        const std::array<float, backlightRingCount> shares { share(0.30f), share(0.14f), share(0.07f) };
        // Only what rises above the drive's own recent level lights the rings: a hit flares and dies away,
        // a held note or a steady drone fades out after about a third of a second
        const float averageShare = share(0.10f);
        const auto follow = [this, &shares, averageShare](BacklightDrive drive, float target)
        {
            auto& rings = backlightDrives[(size_t) drive];
            auto& average = backlightDriveAverage[(size_t) drive];
            const float level = std::pow(juce::jlimit(0.0f, 1.0f, target), glowCurve);
            average += (level - average) * averageShare;
            float inner = juce::jlimit(0.0f, 1.0f, (level - average) * 1.6f);
            for (size_t ring = 0; ring < rings.size(); ++ring)
            {
                rings[ring] += (inner - rings[ring]) * shares[ring];
                inner = rings[ring];
            }
        };
        const auto source = [this](ModulationMatrix::Source s)
        {
            return audioProcessor.getVisualModulationSourceValue((int) s);
        };
        const float peak = juce::jmax(audioProcessor.getOutputMeterLevel(0), audioProcessor.getOutputMeterLevel(1));
        follow(BacklightDrive::audio,
               (juce::Decibels::gainToDecibels(peak, -100.0f) - glowFloorDb) / -glowFloorDb);
        follow(BacklightDrive::envelope,
               juce::jmax(source(ModulationMatrix::Source::ampEnvelope), source(ModulationMatrix::Source::filterEnvelope),
                          source(ModulationMatrix::Source::modEnvelope)));
        // The LFOs are bipolar: the glow swells towards both their peaks and rests where they are idle (0)
        follow(BacklightDrive::lfo,
               juce::jmax(std::abs(source(ModulationMatrix::Source::lfo1)), std::abs(source(ModulationMatrix::Source::lfo2))));
    }

    if (startupSweepElapsedMs() >= 0.0)
        return;   // the sweep redraws every frame anyway
    if (const auto key = backlightStateKey(); key != backlightState)
    {
        backlightState = key;
        backlightDrivesPainted = backlightDrives;
        repaintBacklight();
        return;
    }
    // Only the gaps follow the drive (the cards' rims stay at their resting light), and only when it moved
    if (SynthUi::ambientActive() && animate)
    {
        bool moved = false;
        for (size_t d = 0; d < backlightDrives.size(); ++d)
            for (size_t ring = 0; ring < backlightRingCount; ++ring)
                moved = moved || std::abs(backlightDrives[d][ring] - backlightDrivesPainted[d][ring]) > 0.004f;
        if (moved)
        {
            backlightDrivesPainted = backlightDrives;
            backlightGaps = backlightRegion();
            backlightImageDirty = true;
            for (const auto& r : backlightGaps)
                backlightOverlay->repaint(r.expanded(1));
        }
    }
}

// The cards' edges and the gaps between them, as the signal runs through the synth page. Mirrors the voice's
// routing (SynthVoice::renderNextBlock): an oscillator feeds Filter 1 and / or Filter 2 (Filter 2 only while it
// is on), or goes straight to the MIX; in series the first filter feeds the second. A switched-off filter only
// passes its input on, so no light runs into it. Everything ends at the master GAIN.
std::vector<SkiftAudioProcessorEditor::SignalPath> SkiftAudioProcessorEditor::signalPaths() const
{
    std::vector<SignalPath> paths;
    if (! SynthUi::ambientActive() || lfoPanelExpanded() || activeViewTab != ViewTab::synth)
        return paths;
    const std::array<juce::Rectangle<float>, 3> oscs { osc1.getBounds().toFloat(), osc2.getBounds().toFloat(),
                                                       osc3.getBounds().toFloat() };
    const auto f1 = filter1Component.getBounds().toFloat();
    const auto f2 = filter2Component.getBounds().toFloat();
    const auto mix = filterCentreBounds.toFloat();
    const auto voice = voicePanelBounds.toFloat();
    const auto& gainKnob = masterGainControl.slider;
    if (f1.isEmpty() || f2.isEmpty() || mix.isEmpty() || oscs[0].isEmpty() || voice.isEmpty() || ! gainKnob.isVisible())
        return paths;
    const auto gain = scaledUi->getLocalArea(&gainKnob, gainKnob.getLocalBounds()).toFloat().getCentre();

    const auto on = [this](const char* id, float fallback)
    {
        const auto* value = audioProcessor.apvts.getRawParameterValue(id);
        return (value != nullptr ? value->load() : fallback) >= 0.5f;
    };
    const auto routingValue = audioProcessor.apvts.getRawParameterValue("FILTER_ROUTING");
    const int routing = routingValue != nullptr ? juce::jlimit(0, 2, juce::roundToInt(routingValue->load())) : 0;
    const bool filter1On = on("FILTER1_ENABLE", 1.0f);
    const bool filter2On = on("FILTER2_ENABLE", 1.0f);

    // Centre lines of the gaps the paths run in
    const float half = (float) SynthUi::cardGap * 0.5f;
    const float underUpperRow = oscs[0].getBottom() + half;
    const float oscToFilterColumn = (oscs[2].getRight() + f1.getX()) * 0.5f;
    const float rightEdge = f2.getRight() + half + 1.0f;
    const float leftOfVoice = voice.getX() - half;
    const float underFilters = f1.getBottom() + half;
    const float underHeader = f1.getY() - half;
    const float filterIn = f1.getCentreY();
    const float filterOut = f1.getY() + f1.getHeight() * 0.62f;

    using P = juce::Point<float>;
    const auto add = [&paths](std::vector<P> points, juce::Colour colour, SignalLevel level)
    {
        paths.push_back({ std::move(points), colour, level });
    };

    bool filter1Fed = false, filter2Fed = false, anySound = false;
    static constexpr std::array<const char*, 3> enableIds    { "OSC1_ENABLE", "OSC2_ENABLE", "OSC3_ENABLE" };
    static constexpr std::array<const char*, 3> toFilter1Ids { "OSC1_FILTER_ENABLE", "OSC2_FILTER_ENABLE", "OSC3_FILTER_ENABLE" };
    static constexpr std::array<const char*, 3> toFilter2Ids { "OSC1_FILTER2_ENABLE", "OSC2_FILTER2_ENABLE", "OSC3_FILTER2_ENABLE" };
    for (size_t i = 0; i < oscs.size(); ++i)
    {
        if (! on(enableIds[i], 1.0f))
            continue;
        anySound = true;
        const auto level = (SignalLevel) ((int) levelOsc1 + (int) i);
        bool toFilter1 = on(toFilter1Ids[i], 1.0f);
        bool toFilter2 = filter2On && on(toFilter2Ids[i], 0.0f);
        if (toFilter1 || toFilter2)
        {
            if (! filter2On)        { toFilter2 = false; }
            else if (routing == 1)  { toFilter2 = ! toFilter1; }   // F1 > F2: the chain's first filter takes it
            else if (routing == 2)  { toFilter1 = ! toFilter2; }   // F2 > F1
        }
        // A switched-off Filter 1 hands its input on: to Filter 2 in series F1 > F2, else to the MIX
        if (toFilter1 && ! filter1On)
        {
            toFilter1 = false;
            toFilter2 = filter2On && routing == 1;
        }
        const P out { oscs[i].getCentreX(), oscs[i].getBottom() };
        const P down { out.x, underUpperRow };
        if (toFilter1)
            add({ out, down, { oscToFilterColumn, underUpperRow }, { oscToFilterColumn, filterIn }, { f1.getX(), filterIn } },
                SynthUi::accent, level);
        if (toFilter2)
            add({ out, down, { rightEdge, underUpperRow }, { rightEdge, filterIn }, { f2.getRight(), filterIn } },
                SynthUi::accent, level);
        if (! toFilter1 && ! toFilter2)
            add({ out, down, { oscToFilterColumn, underUpperRow }, { oscToFilterColumn, underFilters },
                  { mix.getCentreX(), underFilters }, { mix.getCentreX(), mix.getBottom() } },
                SynthUi::accent, level);
        filter1Fed = filter1Fed || toFilter1;
        filter2Fed = filter2Fed || toFilter2;
    }

    const std::vector<P> filter1ToMix { { f1.getRight(), filterOut }, { mix.getX(), filterOut } };
    const std::vector<P> filter2ToMix { { f2.getX(), filterOut }, { mix.getRight(), filterOut } };
    const std::vector<P> filter1ToFilter2 { { f1.getCentreX(), f1.getY() }, { f1.getCentreX(), underHeader },
                                            { f2.getCentreX(), underHeader }, { f2.getCentreX(), f2.getY() } };
    if (! filter2On || routing == 0)
    {
        if (filter1Fed) add(filter1ToMix, SynthUi::amber, levelFilter1);
        if (filter2Fed) add(filter2ToMix, SynthUi::amber, levelFilter2);
    }
    else if (routing == 1)
    {
        if (filter1Fed) add(filter1ToFilter2, SynthUi::amber, levelFilter1);
        if (filter1Fed || filter2Fed) add(filter2ToMix, SynthUi::amber, levelFilter2);
    }
    else if (filter1On)   // F2 > F1
    {
        if (filter2Fed) add({ filter1ToFilter2.rbegin(), filter1ToFilter2.rend() }, SynthUi::amber, levelFilter2);
        if (filter1Fed || filter2Fed) add(filter1ToMix, SynthUi::amber, levelFilter1);
    }
    else if (filter2Fed)  // F2 > F1 with Filter 1 off: Filter 2 alone
    {
        add(filter2ToMix, SynthUi::amber, levelFilter2);
    }

    // MIX > master GAIN: under the filters, then down the gap on the GAIN knob's nearer side of the VOICE card
    if (anySound)
    {
        const P from { mix.getCentreX(), mix.getBottom() };
        if (gain.x - voice.getX() < voice.getRight() - gain.x)
            add({ from, { from.x, underFilters }, { oscToFilterColumn, underFilters }, { oscToFilterColumn, underUpperRow },
                  { leftOfVoice, underUpperRow }, { leftOfVoice, gain.y }, { voice.getX(), gain.y } },
                SynthUi::emerald, levelOut);
        else
            add({ from, { from.x, underFilters }, { rightEdge, underFilters }, { rightEdge, gain.y }, { voice.getRight(), gain.y } },
                SynthUi::emerald, levelOut);
    }
    return paths;
}

// Light flowing along each sounding path: narrow streaks drawn out along the direction of travel, in soft waves
// that build towards their front (150 px apart, 90 px a second) and run into one another. Each pixel keeps the
// brightest streak that reaches it (a "lighten" blend, done by hand), so where paths meet, cross or turn a
// corner the light stays as even as along a straight run instead of adding up into bright lines.
bool SkiftAudioProcessorEditor::renderSignalLight(int width, int height, float scale)
{
    constexpr float step = 3.0f, lengthwise = 24.0f, across = 4.5f, wave = 150.0f;
    if (! signalLightImage.isValid() || signalLightImage.getWidth() != width || signalLightImage.getHeight() != height)
        signalLightImage = juce::Image(juce::Image::ARGB, width, height, true, juce::SoftwareImageType());
    else
        signalLightImage.clear(signalLightImage.getBounds());

    const float phase = (float) std::fmod(juce::Time::getMillisecondCounterHiRes() * 0.09, (double) wave);
    const float halfLength = lengthwise * scale, halfWidth = across * scale;
    bool lit = false;
    juce::Image::BitmapData pixels(signalLightImage, juce::Image::BitmapData::readWrite);
    for (const auto& path : cachedSignalPaths)
    {
        const float level = signalLevels[(size_t) path.level];
        if (level <= 0.01f || path.points.size() < 2)
            continue;
        std::vector<float> along(path.points.size(), 0.0f);
        for (size_t i = 1; i < path.points.size(); ++i)
            along[i] = along[i - 1] + path.points[i - 1].getDistanceFrom(path.points[i]);
        size_t segment = 0;
        for (float d = 0.0f; d <= along.back(); d += step)
        {
            while (segment + 2 < path.points.size() && along[segment + 1] < d)
                ++segment;
            const auto from = path.points[segment], to = path.points[segment + 1];
            const float span = juce::jmax(1.0e-4f, along[segment + 1] - along[segment]);
            const auto at = (from + (to - from) * ((d - along[segment]) / span)) * scale;
            // Position within the wave, 0 at its tail and 1 at its front: a slow build to a soft front
            float u = (d - phase) / wave;
            u -= std::floor(u);
            const float swell = std::pow(u, 1.6f) * (0.6f + 0.4f * std::sin(juce::MathConstants<float>::pi * u));
            const float ends = juce::jlimit(0.0f, 1.0f, juce::jmin(d, along.back() - d) / 24.0f);
            const float alpha = 0.13f * level * ends * (0.40f + 0.60f * swell);
            if (alpha <= 0.002f)
                continue;
            lit = true;

            // The streak: an ellipse along the path, brightest at its middle
            const auto direction = (to - from) / span;
            const float boxX = std::sqrt(juce::square(halfLength * direction.x) + juce::square(halfWidth * direction.y));
            const float boxY = std::sqrt(juce::square(halfLength * direction.y) + juce::square(halfWidth * direction.x));
            const int left = juce::jmax(0, (int) std::floor(at.x - boxX)), right = juce::jmin(width - 1, (int) std::ceil(at.x + boxX));
            const int top = juce::jmax(0, (int) std::floor(at.y - boxY)), bottom = juce::jmin(height - 1, (int) std::ceil(at.y + boxY));
            for (int y = top; y <= bottom; ++y)
            {
                for (int x = left; x <= right; ++x)
                {
                    const float fx = (float) x + 0.5f - at.x, fy = (float) y + 0.5f - at.y;
                    const float along2 = (fx * direction.x + fy * direction.y) / halfLength;
                    const float across2 = (fy * direction.x - fx * direction.y) / halfWidth;
                    const float r2 = along2 * along2 + across2 * across2;
                    if (r2 >= 1.0f)
                        continue;
                    const float a = alpha * (1.0f - std::sqrt(r2));
                    auto* pixel = reinterpret_cast<juce::PixelARGB*>(pixels.getPixelPointer(x, y));
                    const auto channel = [a](juce::uint8 existing, float value)
                    {
                        return (juce::uint8) juce::jmax((int) existing, juce::roundToInt(value * a * 255.0f));
                    };
                    pixel->setARGB(channel(pixel->getAlpha(), 1.0f),
                                   channel(pixel->getRed(),   path.colour.getFloatRed()),
                                   channel(pixel->getGreen(), path.colour.getFloatGreen()),
                                   channel(pixel->getBlue(),  path.colour.getFloatBlue()));
                }
            }
        }
    }
    return lit;
}

void SkiftAudioProcessorEditor::repaintSignalPaths()
{
    backlightImageDirty = true;
    for (const auto& path : cachedSignalPaths)
        for (size_t i = 1; i < path.points.size(); ++i)
            backlightOverlay->repaint(juce::Rectangle<float>(path.points[i - 1], path.points[i]).expanded(14.0f).getSmallestIntegerContainer());
}

// Follows the processor's per-stage levels (asked for while ambient mode or the signal-flow view is on) and
// moves the lines on while anything sounds
void SkiftAudioProcessorEditor::updateSignalPaths(bool animate)
{
    audioProcessor.setSignalTapsWanted(SynthUi::ambientActive() || signalFlow.isVisible());
    if (! animate)
        return;
    const auto toLevel = [](float peak)
    {
        return std::pow(juce::jlimit(0.0f, 1.0f, (juce::Decibels::gainToDecibels(peak, -100.0f) + 36.0f) / 36.0f), 1.5f);
    };
    using Tap = SkiftAudioProcessor::SignalTap;
    const std::array<float, numSignalLevels> targets {
        toLevel(audioProcessor.getSignalTap(Tap::tapOsc1)), toLevel(audioProcessor.getSignalTap(Tap::tapOsc2)),
        toLevel(audioProcessor.getSignalTap(Tap::tapOsc3)), toLevel(audioProcessor.getSignalTap(Tap::tapFilter1Out)),
        toLevel(audioProcessor.getSignalTap(Tap::tapFilter2Out)),
        toLevel(juce::jmax(audioProcessor.getOutputMeterLevel(0), audioProcessor.getOutputMeterLevel(1))) };
    bool lit = false;
    for (size_t i = 0; i < targets.size(); ++i)
    {
        auto& level = signalLevels[i];
        level += (targets[i] - level) * (targets[i] > level ? 0.6f : 0.25f);
        if (! SynthUi::ambientActive())
            level = 0.0f;
        lit = lit || level > 0.01f;
    }
    // Redrawn while lit (the dashes move) and once more when the sound has gone; a changed route (a module or
    // filter switched, the filter routing) is redrawn whole, old and new lines alike
    const auto previousArea = cachedSignalPathArea;
    const auto previous = cachedSignalPaths;
    cachedSignalPaths = signalPaths();
    cachedSignalPathArea = {};
    for (const auto& path : cachedSignalPaths)
        for (const auto& point : path.points)
            cachedSignalPathArea = cachedSignalPathArea.isEmpty() ? juce::Rectangle<float>(point, point).expanded(0.5f)
                                                                  : cachedSignalPathArea.getUnion(juce::Rectangle<float>(point, point));
    const auto same = [](const SignalPath& x, const SignalPath& y)
    {
        return x.points == y.points && x.level == y.level;
    };
    const bool routeChanged = ! std::equal(previous.begin(), previous.end(),
                                           cachedSignalPaths.begin(), cachedSignalPaths.end(), same);
    if (routeChanged)
    {
        backlightImageDirty = true;
        backlightOverlay->repaint(previousArea.getUnion(cachedSignalPathArea).expanded(14.0f).getSmallestIntegerContainer());
    }
    else if (lit || signalPathsLit)
    {
        repaintSignalPaths();
    }
    signalPathsLit = lit;
}

void SkiftAudioProcessorEditor::startupSweepFrame()
{
    if (startupSweepFinished)
        return;
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (startupSweepStartMs < 0.0)
        startupSweepStartMs = now;
    const double length = juce::jmax(lampSweepMs, SynthUi::ambientActive()
        ? cardsOnFromMs + (double) backlitCards().size() * cardStepMs + cardWarmMs : 0.0);
    if (now - startupSweepStartMs >= length)
    {
        // Done: one last redraw leaves the resting light, and the frame callback is let go
        startupSweepFinished = true;
        backlightState = backlightStateKey();
        repaintBacklight();
        juce::Component::SafePointer<SkiftAudioProcessorEditor> safeThis(this);
        juce::MessageManager::callAsync([safeThis]
        {
            if (safeThis != nullptr)
                safeThis->startupSweep.reset();
        });
        return;
    }
    repaintBacklight();
}

// The module panels of the page on show (the ones paintScaledUi draws)
std::vector<juce::Rectangle<int>> SkiftAudioProcessorEditor::pagePanelRects() const
{
    if (lfoPanelExpanded())
        return { lfoPanelBounds };
    if (activeViewTab == ViewTab::synth)
        return { oscPanelBounds, filterPanelBounds, macroPanelBounds,
                 voicePanelBounds, envPanelBounds, lfoPanelBounds };
    if (activeViewTab == ViewTab::fx)
        return { lfoPanelBounds, envPanelBounds };
    if (activeViewTab == ViewTab::matrix)
        return { matrixPanelBounds };
    return {};
}

void SkiftAudioProcessorEditor::paintScaledUi(juce::Graphics& g)
{
    const auto canvasInt = scaledUi->getLocalBounds();
    constexpr bool backdropTheme = false;
    if (backdropTheme)
    {
        // The translucent panel fills are baked into the backdrop, so a redraw copies them with the image
        // instead of blending them again. The backdrop is rebuilt when the page or its layout changes.
        auto panels = pagePanelRects();
        if (! backdrop.isValid()
            || backdrop.getWidth() != canvasInt.getWidth() * 2
            || backdrop.getHeight() != canvasInt.getHeight() * 2
            || panels != backdropPanels
            || backdropThemeVersion != SynthUi::themeVersion)
        {
            renderBackdrop(canvasInt.getWidth(), canvasInt.getHeight());
            juce::Graphics bg(backdrop);
            bg.addTransform(juce::AffineTransform::scale(2.0f));
            bg.setColour(SynthUi::modulePanelFill());
            for (const auto& panel : panels)
                if (! panel.isEmpty())
                    bg.fillRect(panel.toFloat().reduced(0.5f));
            backdropPanels = std::move(panels);
            backdropThemeVersion = SynthUi::themeVersion;
        }
        g.drawImage(backdrop, canvasInt.toFloat());
    }
    else
    {
        if (backdrop.isValid())
            backdrop = {};
        g.fillAll(SynthUi::background);
    }

    // A panel on the flat background is filled opaque; on the backdrop its fill is already there
    const auto drawPagePanel = [&](const juce::Rectangle<int>& bounds, const juce::String& title,
                                   juce::Colour accentColour, float headerRightReserved = 0.0f)
    {
        // On the hardware skin every oscillator and filter is its own card: no frame around the group
        if (SynthUi::isHardwareSkin() && (bounds == oscPanelBounds || bounds == filterPanelBounds))
            return;
        const auto base = ! backdropTheme ? SynthUi::PanelBase::background
                        : std::find(backdropPanels.begin(), backdropPanels.end(), bounds) != backdropPanels.end()
                            ? SynthUi::PanelBase::prefilled : SynthUi::PanelBase::unknown;
        const bool plain = SynthUi::isHardwareSkin() && bounds == lfoPanelBounds;   // its tab row carries the colours
        SynthUi::drawModulePanel(g, bounds.toFloat(), title, plain ? juce::Colours::transparentBlack : accentColour,
                                 headerRightReserved, base);
    };
    // The envelope card's marker sits centred over its first tab, as the on/off markers of the
    // oscillator and filter cards sit over their buttons
    const auto drawEnvPanel = [&]
    {
        drawPagePanel(envPanelBounds, {}, SynthUi::isHardwareSkin() ? juce::Colours::transparentBlack : SynthUi::amber);
        if (SynthUi::isHardwareSkin() && ! envPanelBounds.isEmpty())
        {
            const auto tab = envTabAmpButton.getBounds().toFloat();
            g.setColour(SynthUi::amber.withMultipliedAlpha(0.9f));
            g.fillRect(tab.getCentreX() - 10.0f, (float) envPanelBounds.getY() + 1.5f, 20.0f, 1.5f);
        }
    };
    // Header and footer strips: opaque on the flat background
    const auto stripFill = [backdropTheme](float alpha)
    {
        const auto fill = SynthUi::panel.withAlpha(alpha);
        return backdropTheme ? fill : SynthUi::blendOver(SynthUi::background, fill);
    };

    const auto clip = g.getClipBounds();
    const auto needsPaint = [&clip](const juce::Rectangle<int>& r) noexcept
    {
        return ! r.isEmpty() && clip.intersects(r.expanded(2));
    };

    // Top Header Bar
    if (needsPaint(topBarBounds))
    {
        auto r = topBarBounds.toFloat().reduced(0.5f);
        if (SynthUi::isHardwareSkin())
        {
            HardwareSkin::drawPlate(g, r, SynthUi::panel, SynthUi::background, 77u);
        }
        else
        {
            g.setColour(stripFill(0.94f));
            g.fillRect(r);
            g.setColour(SynthUi::edge);
            g.drawRect(r, 1.0f);
            SynthUi::drawCornerBrackets(g, r, SynthUi::accent.withAlpha(0.8f), 9.0f, 1.2f);
        }

        // SKIFT brand lockup: shift marker (two stacked slanted plates, the lower one shifted right)
        // + divider + spaced Studio Hardware wordmark (vector paths rendered crisp at every UI zoom level).
        {
            const auto brandArea = r.reduced(12.0f, 4.0f).removeFromLeft(156.0f);

            // Whole lockup is laid out on a 40-unit grid per cap height: marker 0..48, divider 58, wordmark 72 .. 72 + 5.94 h.
            constexpr float lockupNormW = 72.0f / 40.0f + 5.94f;
            const float h  = juce::jmin(16.5f, (brandArea.getWidth() - 6.0f) / lockupNormW);
            const float u  = h / 40.0f;
            const float bx = brandArea.getX() + 4.0f;
            const float y0 = brandArea.getCentreY() - h * 0.5f + 0.25f;
            const float t  = h * 0.168f; // Confident modern geometric stroke weight

            // 1. Shift marker: two parallelogram plates, silver on top, blue below and shifted right
            const auto makePlate = [bx, y0, u](float px, float py)
            {
                constexpr float plateW = 30.0f, slant = 8.0f, plateH = 14.4f;
                juce::Path p;
                p.startNewSubPath(bx + (px + slant) * u,          y0 + py * u);
                p.lineTo         (bx + (px + slant + plateW) * u, y0 + py * u);
                p.lineTo         (bx + (px + plateW) * u,         y0 + (py + plateH) * u);
                p.lineTo         (bx + px * u,                    y0 + (py + plateH) * u);
                p.closeSubPath();
                return p;
            };
            const juce::Path upperMark = makePlate(0.0f, 2.0f);
            const juce::Path lowerMark = makePlate(10.0f, 20.8f);

            // Contact shadows for both planes
            g.setColour(juce::Colours::black.withAlpha(0.55f));
            g.fillPath(upperMark, juce::AffineTransform::translation(0.0f, 1.1f));
            g.fillPath(lowerMark, juce::AffineTransform::translation(0.0f, 1.1f));

            // Fill lower shifted plane (cyan -> electric blue, lit from the upper right)
            {
                juce::ColourGradient lowerGrad(SynthUi::emerald.brighter(0.12f), bx + 48.0f * u, y0 + 20.8f * u,
                                               SynthUi::accent.darker(0.10f),    bx + 10.0f * u, y0 + 35.2f * u, false);
                lowerGrad.addColour(0.52, SynthUi::accent.brighter(0.10f));
                g.setGradientFill(lowerGrad);
                g.fillPath(lowerMark);
            }

            // Fill upper plane (machined cool silver-aluminum lit from above)
            {
                juce::ColourGradient upperGrad(juce::Colour(0xfff1f4fb), bx, y0 + 2.0f * u,
                                               juce::Colour(0xff9aa4bc), bx, y0 + 16.4f * u, false);
                upperGrad.addColour(0.55, juce::Colour(0xffcfd6e6));
                g.setGradientFill(upperGrad);
                g.fillPath(upperMark);
            }

            // Crisp overhead specular rim on the emblem
            {
                juce::Graphics::ScopedSaveState clip(g);
                g.reduceClipRegion(upperMark);
                g.setColour(juce::Colours::white.withAlpha(0.32f));
                g.strokePath(upperMark, juce::PathStrokeType(0.9f), juce::AffineTransform::translation(0.0f, 0.5f));
            }
            {
                juce::Graphics::ScopedSaveState clip(g);
                g.reduceClipRegion(lowerMark);
                g.setColour(juce::Colours::white.withAlpha(0.22f));
                g.strokePath(lowerMark, juce::PathStrokeType(0.9f), juce::AffineTransform::translation(0.0f, 0.5f));
            }

            // 2. Hairline divider between marker and wordmark
            g.setColour(SynthUi::accentSoft);
            g.fillRect(juce::Rectangle<float>(bx + 58.0f * u, y0 + 2.0f * u, 1.0f, h - 4.0f * u));

            // 3. Modernized SKIFT Wordmark: refined geometric Expansiva DNA in brushed studio aluminum,
            //    tracked +0.1 h between letters
            const float x0 = bx + 72.0f * u;

            juce::Path wordmark;

            // S (x: 0.00 .. 1.12): clean wide geometric curves with matched inner/outer corner radii
            {
                const float lx = x0;
                const float lw = h * 1.12f;
                const float rOut = h * 0.255f;
                const float rIn  = juce::jmax(0.8f, rOut - t);
                const float kOut = rOut * 0.552f;
                const float kIn  = rIn * 0.552f;
                const float yMidT = y0 + (h - t) * 0.5f;
                const float yMidB = yMidT + t;
                juce::Path s;
                s.startNewSubPath(lx + lw, y0);
                s.lineTo(lx + lw, y0 + t);
                s.lineTo(lx + t + rIn, y0 + t);
                s.cubicTo(lx + t + rIn - kIn, y0 + t, lx + t, y0 + t + rIn - kIn, lx + t, y0 + t + rIn);
                s.lineTo(lx + t, yMidT - rIn);
                s.cubicTo(lx + t, yMidT - rIn + kIn, lx + t + rIn - kIn, yMidT, lx + t + rIn, yMidT);
                s.lineTo(lx + lw - rOut, yMidT);
                s.cubicTo(lx + lw - rOut + kOut, yMidT, lx + lw, yMidT + rOut - kOut, lx + lw, yMidT + rOut);
                s.lineTo(lx + lw, y0 + h - rOut);
                s.cubicTo(lx + lw, y0 + h - rOut + kOut, lx + lw - rOut + kOut, y0 + h, lx + lw - rOut, y0 + h);
                s.lineTo(lx, y0 + h);
                s.lineTo(lx, y0 + h - t);
                s.lineTo(lx + lw - t - rIn, y0 + h - t);
                s.cubicTo(lx + lw - t - rIn + kIn, y0 + h - t, lx + lw - t, y0 + h - t - rIn + kIn, lx + lw - t, y0 + h - t - rIn);
                s.lineTo(lx + lw - t, yMidB + rIn);
                s.cubicTo(lx + lw - t, yMidB + rIn - kIn, lx + lw - t - rIn + kIn, yMidB, lx + lw - t - rIn, yMidB);
                s.lineTo(lx + rOut, yMidB);
                s.cubicTo(lx + rOut - kOut, yMidB, lx, yMidB - rOut + kOut, lx, yMidB - rOut);
                s.lineTo(lx, y0 + rOut);
                s.cubicTo(lx, y0 + rOut - kOut, lx + rOut - kOut, y0, lx + rOut, y0);
                s.closeSubPath();
                wordmark.addPath(s);
            }

            // K (x: 1.45 .. 2.59): clean architectural stem + short crossbar + crisp matched diagonals
            {
                const float lx = x0 + h * 1.45f;
                const float lw = h * 1.14f;
                const float yMidT = y0 + (h - t) * 0.5f;
                const float yMidB = yMidT + t;
                const float jx = lx + lw * 0.38f;
                const float armW = t * 1.36f;
                juce::Path k;
                k.startNewSubPath(lx, y0);
                k.lineTo(lx + t, y0);
                k.lineTo(lx + t, yMidT);
                k.lineTo(jx, yMidT);
                k.lineTo(lx + lw - armW, y0);
                k.lineTo(lx + lw, y0);
                k.lineTo(jx + armW * 0.88f, y0 + h * 0.5f);
                k.lineTo(lx + lw, y0 + h);
                k.lineTo(lx + lw - armW, y0 + h);
                k.lineTo(jx, yMidB);
                k.lineTo(lx + t, yMidB);
                k.lineTo(lx + t, y0 + h);
                k.lineTo(lx, y0 + h);
                k.closeSubPath();
                wordmark.addPath(k);
            }

            // I (x: 2.92 .. 3.09)
            wordmark.addRectangle(x0 + h * 2.92f, y0, t, h);

            // F (x: 3.42 .. 4.50): clean rounded top-left corner + crisp mid-bar
            {
                const float lx = x0 + h * 3.42f;
                const float lw = h * 1.08f;
                const float rOut = h * 0.255f;
                const float rIn  = juce::jmax(0.8f, rOut - t);
                const float kOut = rOut * 0.552f;
                const float kIn  = rIn * 0.552f;
                const float yMidT = y0 + (h - t) * 0.5f;
                const float yMidB = yMidT + t;
                const float midEnd = lx + lw * 0.90f;
                juce::Path f;
                f.startNewSubPath(lx + lw, y0);
                f.lineTo(lx + lw, y0 + t);
                f.lineTo(lx + t + rIn, y0 + t);
                f.cubicTo(lx + t + rIn - kIn, y0 + t, lx + t, y0 + t + rIn - kIn, lx + t, y0 + t + rIn);
                f.lineTo(lx + t, yMidT);
                f.lineTo(midEnd, yMidT);
                f.lineTo(midEnd, yMidB);
                f.lineTo(lx + t, yMidB);
                f.lineTo(lx + t, y0 + h);
                f.lineTo(lx, y0 + h);
                f.lineTo(lx, y0 + rOut);
                f.cubicTo(lx, y0 + rOut - kOut, lx + rOut - kOut, y0, lx + rOut, y0);
                f.closeSubPath();
                wordmark.addPath(f);
            }

            // T (x: 4.78 .. 5.94)
            {
                const float lx = x0 + h * 4.78f;
                const float lw = h * 1.16f;
                const float sx = lx + (lw - t) * 0.5f;
                juce::Path tp;
                tp.startNewSubPath(lx, y0);
                tp.lineTo(lx + lw, y0);
                tp.lineTo(lx + lw, y0 + t);
                tp.lineTo(sx + t, y0 + t);
                tp.lineTo(sx + t, y0 + h);
                tp.lineTo(sx, y0 + h);
                tp.lineTo(sx, y0 + t);
                tp.lineTo(lx, y0 + t);
                tp.closeSubPath();
                wordmark.addPath(tp);
            }

            // Crisp engraved drop shadow matching hardware faceplate typography
            g.setColour(juce::Colours::black.withAlpha(0.55f));
            g.fillPath(wordmark, juce::AffineTransform::translation(0.0f, 1.15f));

            // Refined cool studio-aluminum vertical gradient with subtle blue-steel bottom reflection
            juce::ColourGradient wordGrad(juce::Colour(0xfff0f4fc), x0, y0,
                                          juce::Colour(0xff9eb1ce), x0, y0 + h, false);
            wordGrad.addColour(0.52, juce::Colour(0xffcfd7e8));
            g.setGradientFill(wordGrad);
            g.fillPath(wordmark);

            // Subtle overhead hairline highlight (clean anodized finish, no heavy retro glow)
            {
                juce::Graphics::ScopedSaveState clip(g);
                g.reduceClipRegion(wordmark);
                g.setColour(juce::Colours::white.withAlpha(0.24f));
                g.strokePath(wordmark, juce::PathStrokeType(0.8f), juce::AffineTransform::translation(0.0f, 0.45f));
            }
        }
    }

    if (needsPaint(meterBounds))
        paintOutputMeter(g, meterBounds);

    // Active view panels (each culled against clip bounds so 30 Hz meter/ring repaints stay minimal)
    if (lfoPanelExpanded())
    {
        if (needsPaint(lfoPanelBounds))
            drawPagePanel(lfoPanelBounds, {}, SynthUi::coral);
    }
    else if (activeViewTab == ViewTab::synth)
    {
        if (needsPaint(oscPanelBounds))
            drawPagePanel(oscPanelBounds, {}, SynthUi::accent);
        if (needsPaint(filterPanelBounds))
            drawPagePanel(filterPanelBounds, {}, SynthUi::amber);
        if (needsPaint(macroPanelBounds))
            drawPagePanel(macroPanelBounds, "MACROS", SynthUi::violet, 118.0f);
        if (needsPaint(voicePanelBounds))
        {
            drawPagePanel(voicePanelBounds, {}, SynthUi::emerald);
            // The voice panel is sorted into named rows (CHORD sits right between PLAY and TUNE)
            static const std::array<const char*, 5> rowNames { "VOICE", "PLAY", "CHORD", "TUNE", "OUT" };
            for (int row = 0; row < (int) voiceRowBounds.size(); ++row)
            {
                const auto r = voiceRowBounds[(size_t) row].toFloat();
                if (r.isEmpty())
                    continue;
                // Rows are parted by a hairline; the caption alone names them
                if (row > 0)
                {
                    g.setColour(juce::Colours::black.withAlpha(0.35f));
                    g.drawHorizontalLine(juce::roundToInt(r.getY()) - 1, r.getX() + 2.0f, r.getRight() - 2.0f);
                    g.setColour(juce::Colours::white.withAlpha(0.04f));
                    g.drawHorizontalLine(juce::roundToInt(r.getY()), r.getX() + 2.0f, r.getRight() - 2.0f);
                }

                // The row's name reads left to right: in front of its dropdown's caption ("VOICE MODE"),
                // or, for OUT, beside the row's knobs
                const std::array<const juce::Label*, 4> captions { &voiceModeControl.label, &notePriorityControl.label,
                                                                   &chordTypeControl.label, &tuningScaleControl.label };
                const auto nameFont = voiceRowNameFont();
                g.setColour(SynthUi::azure);
                g.setFont(nameFont);
                if (row < (int) captions.size())
                {
                    const auto caption = captions[(size_t) row]->getBounds().toFloat();
                    const float nameW = (float) voiceRowNameWidth(rowNames[(size_t) row]);
                    g.drawText(rowNames[(size_t) row], caption.withX(caption.getX() - nameW).withWidth(nameW),
                               juce::Justification::centredLeft, false);
                }
                else
                {
                    g.drawText(rowNames[(size_t) row], r.withWidth(30.0f).translated(4.0f, 0.0f),
                               juce::Justification::centredLeft, false);
                }
            }
        }
        if (needsPaint(envPanelBounds))
            drawEnvPanel();
        if (needsPaint(lfoPanelBounds))
            drawPagePanel(lfoPanelBounds, {}, SynthUi::coral);

        // Mix / routing strip between the two filter boxes
        if (needsPaint(filterCentreBounds))
        {
            const auto strip = filterCentreBounds.toFloat();
            if (SynthUi::isHardwareSkin())
            {
                HardwareSkin::drawPlate(g, strip, SynthUi::panel, SynthUi::background, 2500u);
                HardwareSkin::drawPlateRim(g, strip, true);
            }
            else
            {
                g.setColour(SynthUi::panelRaised);
                g.fillRect(strip);
                g.setColour(SynthUi::edge);
                g.drawRect(strip, 1.0f);
                SynthUi::drawCornerBrackets(g, strip, SynthUi::amber.withAlpha(0.8f), 6.0f, 1.0f);
            }
            g.setColour(SynthUi::textMuted);
            g.setFont(juce::Font(juce::FontOptions(12.5f).withStyle("Bold")).withExtraKerningFactor(0.10f));
            g.drawText("MIX", strip.withHeight(16.0f).translated(0.0f, 3.0f), juce::Justification::centred, false);
        }
    }
    else if (activeViewTab == ViewTab::fx)
    {
        if (needsPaint(lfoPanelBounds))
            drawPagePanel(lfoPanelBounds, {}, SynthUi::coral);
        if (needsPaint(envPanelBounds))
            drawEnvPanel();
    }
    else if (activeViewTab == ViewTab::matrix)
    {
        if (needsPaint(matrixPanelBounds))
            drawPagePanel(matrixPanelBounds, {}, SynthUi::amber);
    }

    // Bottom dock: full-width live scopes
    if (waveformVisualizer.isExpanded() && needsPaint(dockScopeBounds))
    {
        // The scopes are open over the page; their slot in the dock says where they went
        const auto slot = dockScopeBounds.toFloat().reduced(0.5f);
        g.setColour(SynthUi::edge.withAlpha(0.8f));
        g.drawRect(slot, 1.0f);
        g.setColour(SynthUi::textDim);
        g.setFont(juce::Font(juce::FontOptions(13.0f).withStyle("Bold")).withExtraKerningFactor(0.10f));
        g.drawText("SCOPE OPEN ABOVE  //  CLICK IT TO RETURN", slot, juce::Justification::centred, false);
    }

    // Status footer strip, closed by a row of sigils
    if (needsPaint(statusFooterBounds))
    {
        const auto footer = statusFooterBounds.toFloat().reduced(0.5f);
        if (! SynthUi::isHardwareSkin())   // there the info line sits straight on the chassis
        {
            g.setColour(stripFill(0.90f));
            g.fillRect(footer);
        }
        if (! SynthUi::isHardwareSkin() || isMappingActive())
        {
            g.setColour(isMappingActive() ? SynthUi::violet : SynthUi::edge.withAlpha(0.8f));
            g.drawRect(footer, 1.0f);
        }

        for (int i = 0; i < (int) SynthUi::Glyph::count; ++i)
            SynthUi::drawGlyph(g, { footer.getRight() - 18.0f - (float) i * 17.0f, footer.getCentreY() - 5.0f, 10.0f, 10.0f },
                               (SynthUi::Glyph) i, SynthUi::accentSoft.withAlpha(0.75f), 0.9f);
    }
}

// Ring geometry shared by the painter and the hit test: ring k of a knob sits at ringRadius(base, k)
namespace
{
constexpr int maxRingsPerKnob = 5;
float ringBaseRadius(juce::Rectangle<float> knobBounds) noexcept
{
    return juce::jmax(5.0f, juce::jmin(knobBounds.getWidth(), knobBounds.getHeight()) * 0.5f - 1.0f);
}
float ringRadius(float baseRadius, int ringIndex) noexcept
{
    return baseRadius + 3.5f + (float) ringIndex * 3.8f;
}
}

SkiftAudioProcessorEditor::RingHit SkiftAudioProcessorEditor::findMappingRingAt(
    juce::Point<float> position) const
{
    constexpr float startAngle = juce::MathConstants<float>::pi * 1.2f;
    constexpr float endAngle = juce::MathConstants<float>::pi * 2.8f;

    const auto sourceStates = currentSourceStates();
    RingHit bestDotHit {};
    float bestDotDist = 6.0f;
    RingHit bestRingHit {};
    float bestRingDist = 2.25f;

    for (auto* slider : mappableSliders)
    {
        if (slider == nullptr || ! isOnPage(*slider) || slider->getBounds().isEmpty())
            continue;

        const auto bounds = scaledUi->getLocalArea(slider, slider->getLocalBounds()).toFloat();
        const auto centre = bounds.getCentre();
        const float baseRadius = ringBaseRadius(bounds);
        const float distance = position.getDistanceFrom(centre);
        if (distance < ringRadius(baseRadius, 0) - 6.0f
            || distance > ringRadius(baseRadius, maxRingsPerKnob - 1) + 6.5f)
            continue;

        const auto offset = position - centre;
        const bool onArc = std::abs(std::atan2(offset.x, -offset.y)) <= juce::MathConstants<float>::pi * 0.8f + 0.08f;

        const auto paramId = slider->getDescription();
        int ringIndex = 0;
        for (int r = 0; r < ModulationMatrix::routeCount && ringIndex < maxRingsPerKnob; ++r)
        {
            const int src = matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex();
            const int dst = matrixDestinationControls[(size_t) r].comboBox.getSelectedItemIndex();
            if (src == (int) ModulationMatrix::Source::none || ! ModulationMatrix::routeTargetsSlider(dst, paramId))
                continue;

            const float radius = ringRadius(baseRadius, ringIndex);

            // Check live dot ("pricken") first so hovering/grabbing a dot always hits that exact modulation
            const auto span = getRouteSpan(r, *slider, sourceStates);
            const float liveAng = startAngle + span.now * (endAngle - startAngle);
            const juce::Point<float> dotPos { centre.x + std::sin(liveAng) * radius,
                                              centre.y - std::cos(liveAng) * radius };
            const float dotDist = position.getDistanceFrom(dotPos);
            if (dotDist < bestDotDist)
            {
                bestDotDist = dotDist;
                bestDotHit = { slider, r };
            }

            if (onArc)
            {
                const float ringDelta = std::abs(distance - radius);
                if (ringDelta < bestRingDist)
                {
                    bestRingDist = ringDelta;
                    bestRingHit = { slider, r };
                }
            }
            ++ringIndex;
        }
    }
    return bestDotHit.slider != nullptr ? bestDotHit : bestRingHit;
}

void SkiftAudioProcessorEditor::paintModulationMappings(juce::Graphics& g)
{
    constexpr float startAngle = juce::MathConstants<float>::pi * 1.2f;
    constexpr float endAngle = juce::MathConstants<float>::pi * 2.8f;

    // Envelope tabs: a level bar along the bottom edge shows each envelope working, also when its tab is closed
    {
        using S = ModulationMatrix::Source;
        const std::array<std::pair<juce::TextButton*, S>, 6> tabs {{
            { &envTabAmpButton, S::ampEnvelope }, { &envTabFiltButton, S::filterEnvelope }, { &envTabFilt2Button, S::filterEnvelope2 },
            { &envTabModButton, S::modEnvelope }, { &envTabMod2Button, S::modEnvelope2 }, { &envTabMod3Button, S::modEnvelope3 } }};
        const auto routes = readRoutes();
        const auto paramOn = [this](const char* id, float fallback) noexcept
        {
            const auto* raw = audioProcessor.apvts.getRawParameterValue(id);
            return (raw != nullptr ? raw->load() : fallback) >= 0.5f;
        };
        const bool f1On       = paramOn("FILTER1_ENABLE", 1.0f);
        const bool f2On       = paramOn("FILTER2_ENABLE", 1.0f);
        const bool f2Linked   = paramOn("FILT2_ENV_LINK", 1.0f);
        const bool f1Bypassed = paramOn("FILT_ENV_BYPASS", 0.0f);
        const bool f2Bypassed = paramOn("FILT2_ENV_BYPASS", 0.0f);

        for (const auto& [button, source] : tabs)
        {
            if (! isOnPage(*button))
                continue;
            const bool hasRoute = std::find(routes.source.begin(), routes.source.end(), (int) source) != routes.source.end();
            // A mod envelope does nothing until it is mapped, so its bar stays dark until a route uses it
            const bool isModEnvelope = source == S::modEnvelope || source == S::modEnvelope2 || source == S::modEnvelope3;
            if (isModEnvelope && ! hasRoute)
                continue;
            // Filter 1 / Filter 2 envelope bars stay dark when their filter is off, linked away, or bypassed (unless mapped in Matrix)
            if (source == S::filterEnvelope && ! hasRoute && (f1Bypassed || (! f1On && ! (f2On && f2Linked))))
                continue;
            if (source == S::filterEnvelope2 && ! hasRoute && (f2Bypassed || ! f2On || f2Linked))
                continue;
            const float level = juce::jlimit(0.0f, 1.0f, audioProcessor.getVisualModulationSourceValue((int) source));
            if (level < 0.004f)
                continue;
            const auto area = scaledUi->getLocalArea(button, button->getLocalBounds()).toFloat().reduced(2.0f, 0.0f);
            const auto colour = modulationSourceColour((int) source).brighter(0.3f);
            // A bar just under the tab: the name keeps its contrast and the button itself is never redrawn for it
            const auto bar = juce::Rectangle<float>(area.getX(), area.getBottom() + 0.5f, area.getWidth(), 2.5f);
            g.setColour(juce::Colours::black.withAlpha(0.55f));
            g.fillRect(bar);
            g.setColour(colour);
            g.fillRect(bar.withWidth(area.getWidth() * level));
        }
    }

    // The modulator whose tab or LFO column was just clicked: for a couple of seconds its rings are
    // drawn heavier with a halo and the other rings dimmed, then everything settles back.
    const float focus = modulatorFocusStrength();
    bool focusHasRoutes = false;
    if (focus > 0.0f && focusedModSource != (int) ModulationMatrix::Source::none)
        for (int r = 0; r < ModulationMatrix::routeCount && ! focusHasRoutes; ++r)
            focusHasRoutes = matrixSourceControls[(size_t) r].comboBox.getSelectedItemIndex() == focusedModSource;

    const auto routes = readRoutes();
    const auto sourceStates = currentSourceStates();
    const bool mappingActive = isMappingActive();
    const auto clip = g.getClipBounds().toFloat();

    struct RingVisual
    {
        int route { -1 };
        int src { 0 };
        int dst { 0 };
        float radius { 0.0f };
        float arcStart { 0.0f };
        float arcEnd { 0.0f };
        float liveAng { 0.0f };
        juce::Colour colour;
    };

    for (size_t sliderIndex = 0; sliderIndex < mappableSliders.size(); ++sliderIndex)
    {
        auto* slider = mappableSliders[sliderIndex];
        const int sliderDestination = mappableDestinations[sliderIndex];

        // Most knobs have no route: they are skipped before anything is measured or compared
        if (slider == nullptr || sliderDestination < 0 || (! mappingActive && ! isRouted(routes, sliderDestination)))
            continue;
        if (! isOnPage(*slider) || slider->getBounds().isEmpty())
            continue;

        auto bounds = scaledUi->getLocalArea(slider, slider->getLocalBounds()).toFloat();
        if (! clip.intersects(bounds.expanded(48.0f)))
            continue;
        const auto centre = bounds.getCentre();
        const float baseRadius = ringBaseRadius(bounds);

        if (mappingActive)
        {
            g.setColour(modulationSourceColour(activeMappingSource).withAlpha(0.36f));
            g.drawEllipse(bounds.expanded(2.0f), 1.4f);
        }

        // Collect all rings for this knob and guarantee every stacked modulation gets its own distinct colour
        std::vector<RingVisual> knobRings;
        std::vector<juce::Colour> usedColours;
        knobRings.reserve((size_t) maxRingsPerKnob);
        usedColours.reserve((size_t) maxRingsPerKnob);

        int ringIndex = 0;
        for (int r = 0; r < ModulationMatrix::routeCount; ++r)
        {
            const int src = routes.source[(size_t) r];
            const int dst = routes.destination[(size_t) r];
            if (src <= (int) ModulationMatrix::Source::none
                || ! ModulationMatrix::routeTargetsDestination(dst, sliderDestination))
                continue;

            const auto span = getRouteSpan(r, *slider, sourceStates);
            RingVisual rv;
            rv.route    = r;
            rv.src      = src;
            rv.dst      = dst;
            rv.radius   = ringRadius(baseRadius, ringIndex);
            rv.arcStart = startAngle + juce::jmin(span.start, span.end) * (endAngle - startAngle);
            rv.arcEnd   = startAngle + juce::jmax(span.start, span.end) * (endAngle - startAngle);
            rv.liveAng  = startAngle + span.now * (endAngle - startAngle);
            rv.colour   = distinctRingColour(src, usedColours);
            usedColours.push_back(rv.colour);
            if (SynthUi::isModuleOff(*slider))   // the knob's module is off: the ring stays, without its colour
                rv.colour = rv.colour.withSaturation(0.0f).withMultipliedBrightness(0.55f);
            knobRings.push_back(rv);

            if (++ringIndex >= maxRingsPerKnob) break;
        }

        const bool isDraggedKnob = (slider == mappingDragSlider && juce::isPositiveAndBelow(mappingDragRoute, ModulationMatrix::routeCount));
        const bool isHoveredKnob = (slider == hoveredModKnob) || isDraggedKnob;
        const int highlightedRoute = isDraggedKnob ? mappingDragRoute
                                   : (slider == hoveredModKnob ? hoveredRingRoute : -1);

        // Draw non-highlighted rings first, then draw the hovered/dragged ring + dot on top
        auto drawRing = [&](const RingVisual& rv, bool isHighlighted)
        {
            const bool focused = focusHasRoutes && rv.src == focusedModSource;
            float ringAlpha = 1.0f;
            if (highlightedRoute >= 0 && ! isHighlighted)
                ringAlpha = 0.48f; // Keep distinct colours readable while making the grabbed ring pop
            else if (focusHasRoutes && ! focused && ! isHoveredKnob)
                ringAlpha = 1.0f - 0.55f * focus;

            const float brightBoost = isHighlighted ? 0.30f : (isHoveredKnob ? 0.24f : 0.18f);
            const auto col = rv.colour.brighter(brightBoost).withMultipliedAlpha(ringAlpha);
            const float extraWidth = (isHighlighted ? 1.5f : (isHoveredKnob ? 0.45f : 0.0f))
                                   + (focused ? 1.4f * focus : 0.0f);
            const juce::PathStrokeType rounded(3.0f + extraWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded);

            if (focused)
            {
                g.setColour(col.withAlpha(0.20f * focus));
                g.fillEllipse(bounds.expanded(7.0f));
                g.setColour(col.withAlpha(0.85f * focus));
                g.drawEllipse(bounds.expanded(7.0f), 1.3f);
            }

            // Full-travel track: brighter when hovering so the entire ring path is unmistakable
            juce::Path track;
            track.addCentredArc(centre.x, centre.y, rv.radius, rv.radius, 0.0f, startAngle, endAngle, true);
            const float trackAlpha = isHighlighted ? 0.48f : (isHoveredKnob ? 0.28f : 0.16f);
            g.setColour(col.withAlpha(trackAlpha * ringAlpha));
            g.strokePath(track, juce::PathStrokeType(isHighlighted ? 1.8f : 1.2f));

            if (std::abs(rv.arcEnd - rv.arcStart) > 0.002f)
            {
                juce::Path arc;
                arc.addCentredArc(centre.x, centre.y, rv.radius, rv.radius, 0.0f, rv.arcStart, rv.arcEnd, true);
                if (isHighlighted)
                {
                    g.setColour(rv.colour.withAlpha(0.32f));
                    g.strokePath(arc, juce::PathStrokeType(8.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                }
                g.setColour(juce::Colours::black.withAlpha(0.78f * ringAlpha));
                g.strokePath(arc, juce::PathStrokeType(5.2f + extraWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
                g.setColour(col);
                g.strokePath(arc, rounded);
            }

            // Live dot ("pricken"): colour-matched to its ring so stacked dots are immediately distinguishable
            const float lx = centre.x + std::sin(rv.liveAng) * rv.radius;
            const float ly = centre.y - std::cos(rv.liveAng) * rv.radius;
            if (isHighlighted)
            {
                g.setColour(rv.colour.withAlpha(0.38f));
                g.fillEllipse(lx - 7.2f, ly - 7.2f, 14.4f, 14.4f);
                g.setColour(juce::Colours::black.withAlpha(0.92f));
                g.fillEllipse(lx - 5.2f, ly - 5.2f, 10.4f, 10.4f);
                g.setColour(juce::Colours::white.withAlpha(0.95f));
                g.fillEllipse(lx - 4.3f, ly - 4.3f, 8.6f, 8.6f);
                g.setColour(rv.colour.brighter(0.25f));
                g.fillEllipse(lx - 3.3f, ly - 3.3f, 6.6f, 6.6f);
                g.setColour(juce::Colours::white.withAlpha(0.90f));
                g.fillEllipse(lx - 1.1f, ly - 1.1f, 2.2f, 2.2f);
            }
            else
            {
                const float outerR = isHoveredKnob ? 4.5f : 4.0f;
                const float fillR  = isHoveredKnob ? 3.3f : 2.8f;
                g.setColour(juce::Colours::black.withAlpha(0.86f * ringAlpha));
                g.fillEllipse(lx - outerR, ly - outerR, outerR * 2.0f, outerR * 2.0f);
                g.setColour(col);
                g.fillEllipse(lx - fillR, ly - fillR, fillR * 2.0f, fillR * 2.0f);
                g.setColour(juce::Colours::white.withAlpha(0.85f * ringAlpha));
                g.fillEllipse(lx - 1.0f, ly - 1.0f, 2.0f, 2.0f);
            }
        };

        const RingVisual* activeVisual = nullptr;
        for (const auto& rv : knobRings)
        {
            if (rv.route == highlightedRoute)
                activeVisual = &rv;
            else
                drawRing(rv, false);
        }
        if (activeVisual != nullptr)
            drawRing(*activeVisual, true);

        // Floating pill above the knob when hovering a specific ring/dot OR while dragging a mapping
        if (activeVisual != nullptr)
        {
            const auto amountStr = ModulationMatrix::amountText(activeVisual->dst, getRouteAmount(activeVisual->route),
                                                                isDraggedKnob && mappingDragFine);
            const auto text = shortModSourceName(activeVisual->src) + "  " + amountStr;
            const auto font = juce::Font(juce::FontOptions(14.0f, juce::Font::bold));
            const float textW = juce::GlyphArrangement::getStringWidth(font, text);
            const float boxW = juce::jmax(64.0f, textW + 22.0f);
            auto box = juce::Rectangle<float>(0.0f, 0.0f, boxW, 18.0f)
                           .withCentre({ centre.x, bounds.getY() - 18.0f });
            box.setX(juce::jlimit(2.0f, juce::jmax(2.0f, (float) baseWidth - boxW - 2.0f), box.getX()));
            box.setY(juce::jmax(2.0f, box.getY()));

            g.setColour(juce::Colours::black.withAlpha(0.92f));
            g.fillRoundedRectangle(box, 4.0f);
            const auto badgeCol = activeVisual->colour.brighter(0.28f);
            g.setColour(badgeCol);
            g.drawRoundedRectangle(box, 4.0f, 1.2f);
            // Colour dot swatch matching the grabbed ring & dot
            g.fillEllipse(box.getX() + 5.5f, box.getCentreY() - 3.0f, 6.0f, 6.0f);
            g.setFont(font);
            g.drawText(text, box.withTrimmedLeft(13.0f).withTrimmedRight(4.0f), juce::Justification::centred, false);
        }
    }
}

//==============================================================================
void SkiftAudioProcessorEditor::resized()
{
    const int margin = 10;
    const int topBarH = 44;
    const int footerH = 22;
    const int gap = SynthUi::cardGap;
    const int logicalH = showKeyboardToggle.getToggleState() ? (baseHeight + keyboardHeight) : baseHeight;

    scaledUi->setTransform(juce::AffineTransform());
    scaledUi->setBounds(0, 0, baseWidth, logicalH);
    if (ringOverlay != nullptr)
        ringOverlay->setBounds(scaledUi->getLocalBounds());

    uiScale = juce::jmax(0.01f, juce::jmin((float) getWidth() / (float) baseWidth,
                                           (float) getHeight() / (float) logicalH));
    const float offsetX = ((float) getWidth() - (float) baseWidth * uiScale) * 0.5f;
    const float offsetY = ((float) getHeight() - (float) logicalH * uiScale) * 0.5f;

    auto area = scaledUi->getLocalBounds();

    // Optional keyboard: an extra strip under the info bar
    if (showKeyboardToggle.getToggleState())
    {
        layoutKeyboard(area.removeFromBottom(keyboardHeight).reduced(margin, 2));
        keyboardComponent.setVisible(true);
        kbdPitchWheel.setVisible(true);
        kbdModWheel.setVisible(true);
        pitchBendRangeBox.setVisible(true);
    }
    else
    {
        keyboardComponent.setVisible(false);
        kbdPitchWheel.setVisible(false);
        kbdModWheel.setVisible(false);
        pitchBendRangeBox.setVisible(false);
    }

    auto body = area.reduced(margin, 8);

    // Header bar
    topBarBounds = body.removeFromTop(topBarH);
    auto hdr = topBarBounds.reduced(10, 8);
    hdr.removeFromLeft(154); // SKIFT emblem + wordmark lockup

    // View tabs + ROUTING button (immediately left of the preset selector)
    tabSynthButton.setBounds(hdr.removeFromLeft(64));  hdr.removeFromLeft(4);
    tabFxButton.setBounds(hdr.removeFromLeft(66));     hdr.removeFromLeft(4);
    headerFxLock.attachTo(tabFxButton);
    tabMatrixButton.setBounds(hdr.removeFromLeft(66)); hdr.removeFromLeft(8);
    signalFlowButton.setBounds(hdr.removeFromLeft(70)); hdr.removeFromLeft(8);

    // Right side of header: Meter + icon switches (DOCK, KEYS, DONATE, SETTINGS)
    settingsButton.setBounds(hdr.removeFromRight(28));
    hdr.removeFromRight(4);
    donateButton.setBounds(hdr.removeFromRight(62));
    hdr.removeFromRight(4);
    if (updateButton.isVisible())
    {
        updateButton.setBounds(hdr.removeFromRight(62));
        hdr.removeFromRight(4);
    }
    showKeyboardToggle.setBounds(hdr.removeFromRight(30));
    hdr.removeFromRight(4);
    dockButton.setBounds(hdr.removeFromRight(28));
    hdr.removeFromRight(4);
    ambientButton.setBounds(hdr.removeFromRight(28));
    hdr.removeFromRight(8);
    meterBounds = hdr.removeFromRight(108);
    hdr.removeFromRight(8);

    // Center of header: Unified < | Preset | > selector + icon buttons (BROWSE, SAVE, UNDO, REDO)
    presetPrevButton.setBounds({});
    presetNextButton.setBounds({});
    redoButton.setBounds(hdr.removeFromRight(28)); hdr.removeFromRight(3);
    undoButton.setBounds(hdr.removeFromRight(28)); hdr.removeFromRight(6);
    presetSaveAsButton.setBounds(hdr.removeFromRight(28)); hdr.removeFromRight(3);
    presetBrowseButton.setBounds(hdr.removeFromRight(28)); hdr.removeFromRight(5);
    presetSelector.setBounds(hdr);

    // Status footer strip
    statusFooterBounds = body.removeFromBottom(footerH);
    parameterInfoLabel.setBounds(statusFooterBounds.reduced(10, 1).withTrimmedRight(180));

    body.removeFromTop(gap);
    body.removeFromBottom(gap);

    // Bottom dock over the info bar, the same on every page; while it is hidden the page has its height
    if (dockShown())
    {
        layoutDock(body.removeFromBottom(dockHeight));
        body.removeFromBottom(gap);
    }
    else
    {
        dockScopeBounds = macroPanelBounds = {};
    }

    // Clear panel rects
    viewBodyBounds = body;
    filterCentreBounds = {};
    oscPanelBounds = filterPanelBounds = voicePanelBounds = envPanelBounds
        = lfoPanelBounds = matrixPanelBounds = fxHeaderBounds = {};
    for (auto& row : voiceRowBounds)
        row = {};

    switch (activeViewTab)
    {
        case ViewTab::synth:  layoutSynthView(body);  break;
        case ViewTab::fx:     layoutFxView(body);     break;
        case ViewTab::matrix: layoutMatrixView(body); break;
    }

    // A component in its expanded mode takes over the whole page body (everything between the header
    // and the dock) until it is collapsed again. The page's own panels stay laid out underneath.
    const auto expandIntoBody = [this](juce::Component& component)
    {
        component.setBounds(viewBodyBounds);
        component.toFront(false);
    };
    if (lfoPanelExpanded())
        layoutLfoPanel(viewBodyBounds);   // alone on the page; updatePageVisibility hides the other panels
    if (waveformVisualizer.isExpanded())
    {
        if (waveformVisualizer.isVisible())
            expandIntoBody(waveformVisualizer);
        else
            waveformVisualizer.collapse();
    }

    {
        // The signal-flow view covers the lower part of the page, so the modules above stay in reach
        auto flowArea = viewBodyBounds;
        signalFlow.setBounds(flowArea.removeFromBottom(juce::jmin(340, flowArea.getHeight() / 2)));
        if (signalFlow.isVisible())
            signalFlow.toFront(false);
    }
    presetBrowser.setBounds(viewBodyBounds);
    if (presetBrowser.isVisible())
        presetBrowser.toFront(false);
    settingsOverlay.setBounds(scaledUi->getLocalBounds());
    if (settingsOverlay.isVisible())
    {
        settingsOverlay.setCurrentZoomPercent(juce::roundToInt(uiScale * 100.0f));
        settingsOverlay.toFront(false);
        parameterInfoLabel.toFront(false);
    }
    donateOverlay.setBounds(scaledUi->getLocalBounds());
    if (donateOverlay.isVisible())
    {
        donateOverlay.toFront(false);
        parameterInfoLabel.toFront(false);
    }

    scaledUi->setTransform(juce::AffineTransform::scale(uiScale).translated(offsetX, offsetY));
    if (backlightOverlay != nullptr)
    {
        backlightOverlay->setTransform({});
        backlightOverlay->setBounds(scaledUi->getBounds());
        backlightOverlay->setTransform(scaledUi->getTransform());
    }
    if (seasonalOverlay != nullptr)
    {
        seasonalOverlay->setTransform({});
        seasonalOverlay->setBounds(scaledUi->getBounds());
        seasonalOverlay->setTransform(scaledUi->getTransform());
    }
}

void SkiftAudioProcessorEditor::layoutSynthView(juce::Rectangle<int> body)
{
    constexpr int gap = SynthUi::cardGap;
    // One column grid for the whole page: the three oscillators and the two filters share one card
    // width, the mix strip between the filters takes what is left, and the lower row splits where
    // FILTER 1 ends. The upper row keeps its height; the FX-Sequencer row gets everything else, also
    // the dock's height while the dock is hidden.
    constexpr int mixW = 110;
    const int cardW = (body.getWidth() - 5 * gap - mixW) / 5;
    const int upperH = juce::jmin(300, body.getHeight() / 2);
    auto upperRow = body.removeFromTop(upperH);
    body.removeFromTop(gap);
    auto lowerRow = body;

    // UPPER LEFT: Oscillators 1-3 side by side, each its own card, the full height of the row
    oscPanelBounds = upperRow.removeFromLeft(3 * cardW + 2 * gap);
    upperRow.removeFromLeft(gap);
    auto upperRight = upperRow;

    auto oscInner = oscPanelBounds;
    osc1.setBounds(oscInner.removeFromLeft(cardW)); oscInner.removeFromLeft(gap);
    osc2.setBounds(oscInner.removeFromLeft(cardW)); oscInner.removeFromLeft(gap);
    osc3.setBounds(oscInner);

    // UPPER RIGHT TOP: Dual Filters with the mix / routing strip between them
    const int filtH = juce::jmin(180, (int) (upperRight.getHeight() * 0.62f));
    filterPanelBounds = upperRight.removeFromTop(filtH);
    upperRight.removeFromTop(gap);

    auto fInner = filterPanelBounds;
    routingFlowLabel.setBounds({});
    auto f1Col = fInner.removeFromLeft(cardW);
    fInner.removeFromLeft(gap);
    auto f2Col = fInner.removeFromRight(cardW);
    fInner.removeFromRight(gap);
    filterCentreBounds = fInner;
    filter1Component.setBounds(f1Col);
    filter2Component.setBounds(f2Col);

    {
        auto strip = filterCentreBounds.reduced(5, 4);
        strip.removeFromTop(14); // "MIX" caption
        auto routingArea = strip.removeFromBottom(24);
        strip.removeFromBottom(3);
        filter2InvertControl.button.setBounds(strip.removeFromBottom(16).reduced(2, 0));
        strip.removeFromBottom(3);
        filterRoutingControl.comboBox.setBounds(routingArea.reduced(0, 1));
        filterRoutingControl.label.setBounds({});
        // Balance on top (the "MIX" caption names it), then each filter's own output level
        auto levelRow = strip.removeFromBottom(52);
        const int mixDial = juce::jlimit(24, 34, strip.getHeight() - 15);
        filterMixControl.slider.setBounds(strip.getCentreX() - mixDial / 2, strip.getY(), mixDial, mixDial);
        filterMixControl.valueLabel.setBounds({});
        filterMixControl.label.setBounds(strip.getX(), strip.getY() + mixDial + 1, strip.getWidth(), 13);
        placeCompactSlider(filter1LevelControl, getGridCell(levelRow, 0, 2), 34);
        placeCompactSlider(filter2LevelControl, getGridCell(levelRow, 1, 2), 34);
    }

    // UPPER RIGHT BOTTOM: Envelopes, directly under the filters
    layoutEnvelopePanel(upperRight);

    // LOWER ROW: FX-Sequencer & Modulators | Macros -> Voice & Tuning (with CHORD between PLAY & TUNE)
    auto rightCol = lowerRow.removeFromRight(mixW + gap + cardW);   // under the mix strip and FILTER 2
    lowerRow.removeFromRight(gap);
    layoutLfoPanel(lowerRow);
    macroPanelBounds = rightCol.removeFromTop(98);   // room for macro dials as large as the other small knobs
    rightCol.removeFromTop(gap);
    voicePanelBounds = rightCol;
    layoutMacrosPanel(macroPanelBounds);
    layoutVoicePanel(voicePanelBounds);
}

bool SkiftAudioProcessorEditor::lfoPanelExpanded() const noexcept
{
    return lfoComponent.isExpanded() && activeViewTab != ViewTab::matrix;
}

void SkiftAudioProcessorEditor::layoutLfoPanel(juce::Rectangle<int> bounds)
{
    // No title row: the component's tab row (each tab with its own on/off) is the panel's head
    lfoPanelBounds = bounds;
    lfoComponent.setBounds(lfoPanelBounds.reduced(5, 4));
}

void SkiftAudioProcessorEditor::layoutDock(juce::Rectangle<int> dock)
{
    // Full-width bottom dock for the four live scopes (routing and macros live in the right column)
    dockScopeBounds = dock;
    waveformVisualizer.setBounds(dockScopeBounds);
}

void SkiftAudioProcessorEditor::layoutKeyboard(juce::Rectangle<int> strip)
{
    // Left bay: Pitch Bend & Mod Wheel right beside the MIDI keyboard
    auto wheelsArea = strip.removeFromLeft(76);
    strip.removeFromLeft(6);
    pitchBendRangeBox.setBounds(wheelsArea.removeFromBottom(20));
    wheelsArea.removeFromBottom(3);
    const int wheelW = (wheelsArea.getWidth() - 4) / 2;
    kbdPitchWheel.setBounds(wheelsArea.removeFromLeft(wheelW));
    wheelsArea.removeFromLeft(4);
    kbdModWheel.setBounds(wheelsArea);

    // The keys are sized so the keyboard's whole range spans the remaining strip, centred, with no empty block
    int whiteKeys = 0;
    for (int note = keyboardComponent.getRangeStart(); note <= keyboardComponent.getRangeEnd(); ++note)
        if (! juce::MidiMessage::isMidiNoteBlack(note))
            ++whiteKeys;
    const float keyWidth = (float) strip.getWidth() / (float) juce::jmax(1, whiteKeys);
    keyboardComponent.setKeyWidth(keyWidth);
    keyboardComponent.setLowestVisibleKey(keyboardComponent.getRangeStart());
    const int keysW = juce::jmin(strip.getWidth(), (int) std::ceil(keyWidth * (float) whiteKeys));
    keyboardComponent.setBounds(strip.withSizeKeepingCentre(keysW, strip.getHeight()));
}

void SkiftAudioProcessorEditor::layoutEnvelopePanel(juce::Rectangle<int> bounds)
{
    envPanelBounds = bounds;
    {
        // The tab row is the panel's head: AMP .. MOD 3 from the left corner, no title
        auto e = envPanelBounds.reduced(7, 5);
        auto tabRow = e.removeFromTop(21);
        envTabAmpButton.setBounds(tabRow.removeFromLeft(44).reduced(0, 1));   tabRow.removeFromLeft(3);
        envTabFiltButton.setBounds(tabRow.removeFromLeft(50).reduced(0, 1));  tabRow.removeFromLeft(3);
        envTabFilt2Button.setBounds(tabRow.removeFromLeft(50).reduced(0, 1)); tabRow.removeFromLeft(3);
        envTabModButton.setBounds(tabRow.removeFromLeft(54).reduced(0, 1));   tabRow.removeFromLeft(3);
        envTabMod2Button.setBounds(tabRow.removeFromLeft(54).reduced(0, 1));  tabRow.removeFromLeft(3);
        envTabMod3Button.setBounds(tabRow.removeFromLeft(54).reduced(0, 1));
        e.removeFromTop(4);

        // Right of the tabs: a note about built-in Mod Env 1 depths an older patch may still carry
        modEnvLegacyLabel.setBounds(tabRow.withTrimmedLeft(10));

        if (ampEnvComponent)    ampEnvComponent->setBounds(e);
        if (filterEnvComponent) filterEnvComponent->setBounds(e);
        if (modEnvComponent)    modEnvComponent->setBounds(e);
        if (modEnv2Component)   modEnv2Component->setBounds(e);
        if (modEnv3Component)   modEnv3Component->setBounds(e);
        if (filterEnv2Component) filterEnv2Component->setBounds(e);

        // LINK F1 and MAP sit left of the envelope's Digital / Analog switch, wherever the envelope puts it
        const auto modeSwitch = ampEnvComponent != nullptr
            ? ampEnvComponent->getModeButtonBounds().translated(e.getX(), e.getY())
            : juce::Rectangle<int>(e.getRight() - 72, e.getY() + 2, 70, 18);
        filterEnv2LinkButton.setBounds(modeSwitch.getX() - 4 - 58, modeSwitch.getY(), 58, modeSwitch.getHeight());
        if (activeEnvTab == EnvTab::mod || activeEnvTab == EnvTab::mod2 || activeEnvTab == EnvTab::mod3)
        {
            modEnvMapButton.setBounds(modeSwitch.getX() - 4 - 52, modeSwitch.getY(), 52, modeSwitch.getHeight());
            modEnvMapButton.toFront(false);
        }
    }
}

void SkiftAudioProcessorEditor::layoutFxView(juce::Rectangle<int> body)
{
    // The rack starts at the top of the page: each slot's title names its effect, the header's FX lock
    // locks the rack. With the dock hidden the rack and the modulators share its height.
    constexpr int gap = 8;
    const int fxTotalH = juce::jmax(476, (int) (body.getHeight() * 0.64f));
    fxComponent.setBounds(body.removeFromTop(fxTotalH));
    body.removeFromTop(gap);

    // Modulators and envelopes under the rack, so an effect can be mapped without leaving the page
    layoutLfoPanel(body.removeFromLeft((int) (body.getWidth() * 0.60f)));
    body.removeFromLeft(gap);
    layoutEnvelopePanel(body);
}

void SkiftAudioProcessorEditor::layoutMatrixView(juce::Rectangle<int> body)
{
    // The macros live in the dock, so the matrix has the whole page
    matrixPanelBounds = body;

    auto content = matrixPanelBounds.reduced(14, 8);
    auto heading = content.removeFromTop(18);
    constexpr int idxW = 32, mapW = 54, amtW = 148, clrW = 30, colGap = 8;
    const int comboW = juce::jmax(100, (heading.getWidth() - idxW - mapW - amtW - clrW - 5 * colGap) / 2);

    heading.removeFromLeft(idxW + mapW + 2 * colGap);
    matrixSourceHeading.setBounds(heading.removeFromLeft(comboW)); heading.removeFromLeft(colGap);
    matrixDestinationHeading.setBounds(heading.removeFromLeft(comboW)); heading.removeFromLeft(colGap);
    matrixAmountHeading.setBounds(heading.removeFromLeft(amtW));

    content.removeFromTop(4);
    const int rowH = juce::jmax(26, content.getHeight() / ModulationMatrix::routeCount);

    for (int i = 0; i < ModulationMatrix::routeCount; ++i)
    {
        auto row = content.removeFromTop(rowH).reduced(0, 2);
        matrixRouteLabels[(size_t) i].setBounds(row.removeFromLeft(idxW)); row.removeFromLeft(colGap);
        matrixMapButtons[(size_t) i].setBounds(row.removeFromLeft(mapW).reduced(0, 3)); row.removeFromLeft(colGap);

        auto& src = matrixSourceControls[(size_t) i];
        src.label.setBounds({});
        src.comboBox.setBounds(row.removeFromLeft(comboW).reduced(0, 2));
        row.removeFromLeft(colGap);

        auto& dst = matrixDestinationControls[(size_t) i];
        dst.label.setBounds({});
        dst.comboBox.setBounds(row.removeFromLeft(comboW).reduced(0, 2));
        row.removeFromLeft(colGap);

        auto& amt = matrixAmountControls[(size_t) i];
        amt.label.setBounds({});
        auto amtArea = row.removeFromLeft(amtW);
        amt.valueLabel.setBounds(amtArea.removeFromRight(52));
        const int dial = juce::jmin(40, juce::jmin(amtArea.getWidth(), amtArea.getHeight()));
        amt.slider.setBounds(amtArea.getCentreX() - dial / 2, amtArea.getCentreY() - dial / 2, dial, dial);

        row.removeFromLeft(colGap);
        matrixClearButtons[(size_t) i].setBounds(row.removeFromLeft(clrW).reduced(0, 4));
    }
}

void SkiftAudioProcessorEditor::layoutVoicePanel(juce::Rectangle<int> bounds)
{
    // Five equal-height captioned rows (VOICE / PLAY / CHORD / TUNE / OUT) with a uniform left
    // dropdown column, level knobs on each row, and larger OUT dials beneath LIM and B.MONO.
    auto inner = bounds.reduced(6, 4);

    const int rowH = inner.getHeight() / 5;
    for (int i = 0; i < 4; ++i)
        voiceRowBounds[(size_t) i] = inner.removeFromTop(rowH).reduced(0, 1);
    voiceRowBounds[4] = inner.reduced(0, 1);

    // The row names are written left to right: VOICE..TUNE lead their dropdown's caption, OUT has a
    // narrow column of its own beside its knobs
    constexpr int outNameW = 30;
    const auto rowArea = [this](int row)
    {
        return voiceRowBounds[(size_t) row].withTrimmedLeft(row == 4 ? outNameW : 2).reduced(1, 0);
    };
    const auto leadCaption = [](MacroCombo& control, const char* rowName)
    {
        control.label.setJustificationType(juce::Justification::centredLeft);
        control.label.setBounds(control.label.getBounds().withTrimmedLeft(voiceRowNameWidth(rowName)));
    };
    const int dial = juce::jlimit(28, 42, rowArea(0).getHeight() - 20);

    // Shared left dropdown column width so MODE, PRIORITY, VOICING and MICROSCALE align identically
    const int comboColW = (rowArea(0).getWidth() * 47) / 100;
    const auto splitRow = [&rowArea, comboColW](int row) -> std::pair<juce::Rectangle<int>, juce::Rectangle<int>>
    {
        auto r = rowArea(row);
        auto left = r.removeFromLeft(comboColW);
        return { left, r };
    };
    const auto subCell = [](juce::Rectangle<int> area, int idx, int count)
    {
        const int x0 = area.getX() + (area.getWidth() * idx) / count;
        const int x1 = area.getX() + (area.getWidth() * (idx + 1)) / count;
        return juce::Rectangle<int>(x0, area.getY(), x1 - x0, area.getHeight());
    };

    // Row 0 — VOICE: uniform MODE dropdown + 3 unison/voice knobs
    {
        auto [left, right] = splitRow(0);
        placeCompactCombo(voiceModeControl, left);
        leadCaption(voiceModeControl, "VOICE");
        placeCompactSlider(voiceCountControl,   subCell(right, 0, 3), dial);
        placeCompactSlider(unisonDetuneControl, subCell(right, 1, 3), dial);
        placeCompactSlider(unisonWidthControl,  subCell(right, 2, 3), dial);
    }

    // Row 1 — PLAY: uniform PRIORITY dropdown + VEL, GLIDE, BEND
    {
        auto [left, right] = splitRow(1);
        placeCompactCombo(notePriorityControl, left);
        leadCaption(notePriorityControl, "PLAY");
        placeCompactSlider(velocityControl, subCell(right, 0, 3), dial);
        placeCompactSlider(glideControl,    subCell(right, 1, 3), dial);
        placeCompactSlider(bendControl,     subCell(right, 2, 3), dial);
    }

    // Row 2 — CHORD: uniform VOICING dropdown on the left + CHORD toggle level with the dropdown
    {
        auto [left, right] = splitRow(2);
        placeCompactCombo(chordTypeControl, left);
        leadCaption(chordTypeControl, "CHORD");
        const auto comboBounds = chordTypeControl.comboBox.getBounds();
        auto toggleCell = right.reduced(4, 0);
        const int btnW = juce::jmin(84, toggleCell.getWidth());
        chordEnableControl.button.setBounds(toggleCell.getCentreX() - btnW / 2,
                                            comboBounds.getY(), btnW, comboBounds.getHeight());
    }

    // Row 3 — TUNE: uniform MICROSCALE dropdown + TRANS (-/+) and FINE level on the same row height
    {
        auto [left, right] = splitRow(3);
        placeCompactCombo(tuningScaleControl, left);
        leadCaption(tuningScaleControl, "TUNE");
        masterPitchControl.slider.setBounds({});
        masterPitchControl.label.setBounds({});
        constexpr int octRowH = 13;
        constexpr int octW = 18;
        const int tuneDial = juce::jmin(dial, 36);
        auto transCell = subCell(right, 0, 2);
        auto fineCell  = subCell(right, 1, 2);
        placeCompactSlider(tuningTransposeControl, transCell.withTrimmedBottom(octRowH), tuneDial);
        placeCompactSlider(tuningFineControl,      fineCell.withTrimmedBottom(octRowH),  tuneDial);
        const int oy = tuningTransposeControl.label.getBottom() + 1;
        tuneOctaveDownButton.setBounds(transCell.getCentreX() - octW - 1, oy, octW, octRowH - 1);
        tuneOctaveUpButton.setBounds(transCell.getCentreX() + 1, oy, octW, octRowH - 1);
    }

    // Row 4 — OUT: LIM above GAIN and B.MONO above B FREQ, with all four larger dials aligned on one baseline
    {
        const auto outArea = rowArea(4);
        const int btnH = juce::jlimit(13, 15, outArea.getHeight() / 5);
        auto outKnobBand = outArea.withTrimmedTop(btnH + 2);
        constexpr int lblH = 13;
        constexpr int textGap = 1;
        const int colW = outArea.getWidth() / 4;
        const int outDial = juce::jlimit(28, 44, juce::jmin(colW - 6, outKnobBand.getHeight() - lblH - textGap));
        const int totalH = outDial + textGap + lblH;
        const int dialTopY = outKnobBand.getCentreY() - totalH / 2;

        const auto placeOutKnob = [&](MacroSlider& ctrl, int col)
        {
            const auto cell = subCell(outKnobBand, col, 4);
            ctrl.slider.setBounds(cell.getCentreX() - outDial / 2, dialTopY, outDial, outDial);
            ctrl.valueLabel.setBounds({});
            ctrl.label.setBounds(cell.getX(), dialTopY + outDial + textGap, cell.getWidth(), lblH);
        };

        placeOutKnob(masterGainControl,   0);
        placeOutKnob(masterPanControl,    1);
        placeOutKnob(masterWidthControl,  2);
        placeOutKnob(bassMonoFreqControl, 3);

        const int btnY = juce::jmax(outArea.getY() + 1, dialTopY - btnH - 2);
        {
            const auto gainCell = subCell(outArea, 0, 4);
            const int limW = juce::jmin(46, gainCell.getWidth() - 8);
            masterLimiterControl.button.setBounds(gainCell.getCentreX() - limW / 2, btnY, limW, btnH);
        }
        {
            const auto bassCell = subCell(outArea, 3, 4);
            const int bmW = juce::jmin(54, bassCell.getWidth() - 4);
            bassMonoControl.button.setBounds(bassCell.getCentreX() - bmW / 2, btnY, bmW, btnH);
        }
    }
}

void SkiftAudioProcessorEditor::layoutMacrosPanel(juce::Rectangle<int> bounds)
{
    // Compact Macros panel directly below Signal Routing: M1-M4 + Mod Wheel in 5 even columns,
    // MATRIX jump flush inside the right side of the 18px header banner.
    auto headerBand = bounds.withHeight(18).reduced(4, 1);
    openMatrixButton.setBounds(headerBand.removeFromRight(110));

    auto inner = bounds.reduced(5, 3);
    inner.removeFromTop(18);

    constexpr int mapH = 15;
    constexpr int totalCols = ModulationMatrix::macroCount + 1;
    for (int idx = 0; idx < ModulationMatrix::macroCount; ++idx)
    {
        auto cell = getGridCell(inner, idx, totalCols);
        macroMapButtons[(size_t) idx].setBounds(cell.removeFromBottom(mapH).reduced(2, 0));
        cell.removeFromBottom(1);
        placeCompactSlider(macroControls[(size_t) idx], cell, 36);
    }

    auto wheelCol = getGridCell(inner, ModulationMatrix::macroCount, totalCols);
    modWheelMapButton.setBounds(wheelCol.removeFromBottom(mapH).reduced(2, 0));
    wheelCol.removeFromBottom(1);
    placeCompactSlider(modWheelControl, wheelCol, 36);
}

