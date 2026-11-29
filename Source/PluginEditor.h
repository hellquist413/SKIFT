/*
  ==============================================================================

    PluginEditor.h
    Dark glyph / line-art studio interface for SKIFT.

  ==============================================================================
*/

#pragma once

#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "UI/MapButton.h"
#include "UI/SkinKeyboard.h"
#include "UI/AdsrComponent.h"
#include "UI/FilterComponent.h"
#include "UI/FxComponent.h"
#include "UI/LfoComponent.h"
#include "UI/LockButton.h"
#include "UI/OscComponent.h"
#include "UI/StepperComboBox.h"
#include "UI/WaveformVisualizerComponent.h"
#include "UI/PresetBrowserComponent.h"
#include "UI/SettingsComponent.h"
#include "UI/DonateComponent.h"
#include "UI/UpdateCheck.h"
#include "UI/SignalFlowComponent.h"
#include "Data/ModulationMatrix.h"
#include <array>
#include <vector>

namespace SeasonalDecor { struct LampBulb; }   // UI/SeasonalDecor.h

class SkiftAudioProcessorEditor : public juce::AudioProcessorEditor,
                                           private juce::ChangeListener
{
public:
    explicit SkiftAudioProcessorEditor(SkiftAudioProcessor&);
    ~SkiftAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

    void applyTheme();
    void applyZoomPercent(int percent);
    void setSettingsVisible(bool show);
    void configureForSnapshot(int viewTabIndex,
                              int lfoTabIndex = -1,
                              bool arpSeqMode = false,
                              int glitchPageIdx = -1,
                              int userRowIdx = -1,
                              bool expandLfo = false,
                              bool showDock = false,
                              bool showFlow = false,
                              bool showPresets = false,
                              bool showSettings = false);

private:
    enum class ViewTab
    {
        synth = 0,
        fx,
        matrix
    };

    enum class EnvTab
    {
        amp = 0,
        filter,
        mod,
        mod2,
        mod3,
        filter2
    };

    class ScaledUiComponent;
    class BacklightOverlay;
    class SeasonalOverlay;
    class JinglePlayer;
    class ModulationMappingRepaintTimer;

    SkiftAudioProcessor& audioProcessor;
    std::unique_ptr<ScaledUiComponent> scaledUi;
    // The light in the gaps, drawn over the chassis on a layer of its own above scaledUi: its frames then
    // never invalidate scaledUi's cached picture (which would repaint every control under it)
    std::unique_ptr<BacklightOverlay> backlightOverlay;
    // Christmas theme: the lamps under the top bar and the gingerbread on the status bar, above everything
    std::unique_ptr<SeasonalOverlay> seasonalOverlay;

    // Catches the mouse on the modulation rings around mapped knobs, so a mapping can be changed
    // by dragging its ring without entering MAP mode. Transparent everywhere else.
    class RingOverlay;
    std::unique_ptr<RingOverlay> ringOverlay;
    struct RingHit
    {
        juce::Slider* slider { nullptr };
        int route { -1 };
    };
    RingHit findMappingRingAt(juce::Point<float> scaledUiPosition) const;
    float uiScale { 1.0f };

    ViewTab activeViewTab { ViewTab::synth };
    EnvTab activeEnvTab { EnvTab::amp };
    int savedLfoTabBeforeFx { -1 };
    EnvTab savedEnvTabBeforeFx { EnvTab::amp };
    bool hasSavedTabsBeforeFx { false };

    class BassLookAndFeel : public juce::LookAndFeel_V4
    {
    public:
        BassLookAndFeel();
        void applyThemeColours();

        void drawRotarySlider(juce::Graphics& g,
                              int x, int y, int width, int height,
                              float sliderPosProportional,
                              float rotaryStartAngle,
                              float rotaryEndAngle,
                              juce::Slider& slider) override;

        void drawButtonBackground(juce::Graphics& g,
                                  juce::Button& button,
                                  const juce::Colour& backgroundColour,
                                  bool shouldDrawButtonAsHighlighted,
                                  bool shouldDrawButtonAsDown) override;

        void drawButtonText(juce::Graphics& g,
                            juce::TextButton& button,
                            bool shouldDrawButtonAsHighlighted,
                            bool shouldDrawButtonAsDown) override;

        void drawLabel(juce::Graphics& g, juce::Label& label) override;

        void drawComboBox(juce::Graphics& g,
                          int width, int height,
                          bool isButtonDown,
                          int buttonX, int buttonY, int buttonW, int buttonH,
                          juce::ComboBox& box) override;
        void positionComboBoxText(juce::ComboBox& box, juce::Label& label) override;

        juce::Font getTextButtonFont(juce::TextButton&, int buttonHeight) override;
        juce::Font getComboBoxFont(juce::ComboBox&) override;
        juce::Font getPopupMenuFont() override;
        juce::Font getSliderPopupFont(juce::Slider&) override;
        int getSliderPopupPlacement(juce::Slider&) override;
    };

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct MacroSlider
    {
        juce::Slider slider;
        juce::Label label;
        juce::Label valueLabel;
        std::unique_ptr<SliderAttachment> attachment;
    };

    struct MacroCombo
    {
        StepperComboBox comboBox;
        juce::Label label;
        std::unique_ptr<ComboAttachment> attachment;
    };

    struct MacroToggle
    {
        juce::TextButton button;
        std::unique_ptr<ButtonAttachment> attachment;
    };

    // Core modular sub-components
    OscComponent osc1;
    OscComponent osc2;
    OscComponent osc3;
    FilterComponent filter1Component;
    FilterComponent filter2Component;
    WaveformVisualizerComponent waveformVisualizer;
    LfoComponent lfoComponent;
    FxComponent fxComponent;

    std::unique_ptr<AdsrComponent> ampEnvComponent;
    std::unique_ptr<AdsrComponent> filterEnvComponent;
    std::unique_ptr<AdsrComponent> modEnvComponent;
    std::unique_ptr<AdsrComponent> modEnv2Component;
    std::unique_ptr<AdsrComponent> modEnv3Component;
    std::unique_ptr<AdsrComponent> filterEnv2Component;

    class WheelControl final : public juce::Component,
                               public juce::SettableTooltipClient
    {
    public:
        WheelControl(const juce::String& shortLabel, bool isBipolar, bool shouldSpringReturn, juce::Colour accentCol)
            : label(shortLabel), bipolar(isBipolar), springReturn(shouldSpringReturn), accent(accentCol)
        {
            setRepaintsOnMouseActivity(true);
        }

        void setAccentColour(juce::Colour c) noexcept { accent = c; repaint(); }
        void setExternalValue(float v) noexcept
        {
            if (dragging)
                return;
            const float clamped = bipolar ? juce::jlimit(-1.0f, 1.0f, v) : juce::jlimit(0.0f, 1.0f, v);
            if (std::abs(clamped - value) > 0.002f)
            {
                value = clamped;
                repaint();
            }
        }
        float getValue() const noexcept { return value; }

        std::function<void(float)> onValueChanged;
        std::function<void()> onMapRequested;

        void paint(juce::Graphics& g) override;
        void mouseDown(const juce::MouseEvent& e) override;
        void mouseDrag(const juce::MouseEvent& e) override;
        void mouseUp(const juce::MouseEvent& e) override;
        void mouseDoubleClick(const juce::MouseEvent& e) override;
        void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

    private:
        void updateFromY(float y);
        juce::Rectangle<float> trackBounds() const noexcept;

        juce::String label;
        bool bipolar { false };
        bool springReturn { false };
        juce::Colour accent;
        float value { 0.0f };
        bool dragging { false };
    };

    SkinKeyboard keyboardComponent;
    WheelControl kbdPitchWheel { "PB", true, true, SynthUi::coral };
    WheelControl kbdModWheel   { "MW", false, false, SynthUi::accent };
    juce::ComboBox pitchBendRangeBox;     // pitch wheel depth (PITCH_BEND_RANGE), under the wheels
    std::unique_ptr<ComboAttachment> pitchBendRangeAttachment;

    // Header navigation & preset controls
    juce::TextButton tabSynthButton  { "SYNTH" };
    juce::TextButton tabFxButton     { "FX" };
    juce::TextButton tabMatrixButton { "MATRIX" };

    juce::TextButton presetPrevButton   { "<" };
    juce::TextButton presetNextButton   { ">" };
    StepperComboBox presetSelector;
    juce::TextButton presetSaveAsButton { "SAVE" };
    juce::TextButton presetBrowseButton { "BROWSE" };
    PresetBrowserComponent presetBrowser { audioProcessor.getPresetManager() };   // overlay over the page body
    juce::TextButton undoButton, redoButton;   // framed like every other header button; the arrow is drawn by the look-and-feel

    int historyTick { 0 };
    LockButton headerFxLock { SynthUi::violet };
    juce::TextButton showKeyboardToggle { "KEYS" };
    juce::TextButton ecoButton { "ECO" };   // UiFrameRate::eco: scopes and decoration off
    juce::TextButton settingsButton;        // header gear button: opens SettingsComponent (themes & hardware style)
    SettingsComponent settingsOverlay;
    DonateButton donateButton;   // header donate key (sweeps every half hour): opens the floating DonateComponent popup
    DonateComponent donateOverlay;
    UpdateButton updateButton;   // header key shown only while a newer version is known
    void setDonateVisible(bool show);
    uint32_t lastAppliedThemeVersion { 0 };
    // DOCK: shows or hides the bottom dock (scopes, macros, routing); remembered with the state as "uiDock"
    juce::TextButton dockButton { "DOCK" };
    bool dockShown() const noexcept { return dockButton.getToggleState(); }
    void setDockShown(bool shouldShow);
    int frameTick { 0 };

    // Light behind the module cards, painted on the chassis under them so it shows only in the gaps.
    // AMBIENT (SynthUi::ambientMode): every active card glows into the gaps round it. When the first editor
    // of a session opens, lamps sweep once behind the cards and the active ones then light up in turn.
    juce::TextButton ambientButton;
    // What makes a lit card's glow swell: the synth's output, the envelopes, the LFOs, or nothing
    enum class BacklightDrive { steady, audio, envelope, lfo, count };
    struct BacklitCard
    {
        juce::Rectangle<int> bounds;
        juce::Colour colour;
        bool active { true };
        BacklightDrive drive { BacklightDrive::steady };
    };
    std::vector<BacklitCard> backlitCards() const;
    juce::RectangleList<int> backlightRegion() const;   // the chassis not covered by cards, strips or controls
    juce::RectangleList<int> pageOverlayArea() const;   // the open overlays over the page: no light is drawn there
    juce::RectangleList<int> backlightGaps;             // backlightRegion() as of the last glow redraw or full paint
    juce::Image backlightImage;                         // the light behind the cards, at half size, gaps only
    juce::Image backlightCanvas;                        // the same, drawn in software, copied into backlightImage
    bool backlightImageDirty { true }, backlightImageBlank { true };
    void renderBacklightImage(double sweepMs);

    // Ambient mode on the synth page: soft light that drifts through the gaps along the signal path
    // (oscillators > filters > MIX > master GAIN), as faint as the cards' shadows and as bright as the stage it
    // follows really sounds (the processor's per-stage level taps). Drawn into backlightImage.
    enum SignalLevel { levelOsc1, levelOsc2, levelOsc3, levelFilter1, levelFilter2, levelOut, numSignalLevels };
    struct SignalPath
    {
        std::vector<juce::Point<float>> points;
        juce::Colour colour;
        SignalLevel level { levelOut };
    };
    std::vector<SignalPath> signalPaths() const;
    // Draws the flowing light into signalLightImage (backlight picture size), keeping the brightest light at each
    // pixel rather than adding it up, so crossings and corners do not light up as lines; false when it is dark
    bool renderSignalLight(int width, int height, float scale);
    juce::Image signalLightImage;
    void repaintSignalPaths();
    void updateSignalPaths(bool animate);
    std::array<float, numSignalLevels> signalLevels {};   // smoothed, 0..1
    bool signalPathsLit { false };
    std::vector<SignalPath> cachedSignalPaths;           // signalPaths() as of this frame
    juce::Rectangle<float> cachedSignalPathArea;
    float backlightLevel(size_t cardIndex, bool cardActive, double sweepElapsedMs) const;
    double startupSweepElapsedMs() const;               // < 0 while no sweep is running
    juce::uint64 backlightStateKey() const;
    void paintBacklight(juce::Graphics&);
    // Christmas theme (SeasonalDecor.h): moss and snow in the gaps under the light; lamps, spruce and gingerbread on top.
    // Each layer is rendered for the layout and the physical scale it is shown at, then only copied.
    void paintSeasonalGround(juce::Graphics&);
    void paintSeasonalTop(juce::Graphics&);
    void updateSeasonalLamps(bool animate);     // lets a bulb blink now and then (30 Hz UI timer)
    std::vector<SeasonalDecor::LampBulb> seasonalBulbs;   // canvas pixels, from the last render of seasonalTop
    std::vector<float> seasonalBulbLevels;                // as last asked to be drawn
    juce::Image seasonalGround, seasonalTop;
    juce::RectangleList<int> seasonalGaps;      // backlightRegion() as of the last full redraw of the ground
    juce::int64 seasonalGroundKey { 0 }, seasonalTopKey { 0 };

    // Easter egg: the gingerbread men can be picked up and moved. Let go over a module's top edge, one sits down on
    // it; let go over the sequencer's grid, he plays a tune through the current sound. `at` is his seat when he sits
    // and his feet when he stands, in canvas pixels; the places last only while the window is open.
    struct GingerbreadMan { juce::Point<float> at; float tall, angle; juce::uint32 seed; bool sitting; };
    std::array<GingerbreadMan, 3> gingerbreadMen {{
        { { 420.0f, 364.0f }, 30.0f, -0.04f, 961, true },     // the sequencer, between MOD and the preset name
        { { 1150.0f, 244.0f }, 30.0f, 0.05f, 967, true },     // the envelopes, right of the tabs
        { { 1100.0f, 468.0f }, 28.0f, -0.02f, 971, true } }};  // the voice panel
    std::array<juce::Image, 6> gingerbreadImages;   // each man sitting, then standing, at gingerbreadScale
    float gingerbreadScale { 0.0f };
    int draggedMan { -1 };
    juce::Point<float> dragGrip;                    // where he was held, from his middle
    float dragSwing { 0.0f };
    juce::Point<float> gingerbreadCentre(size_t index) const;
    bool gingerbreadShown(size_t index) const;      // a sitting man needs his module's edge on this page
    juce::Rectangle<int> gingerbreadArea(size_t index) const;
    int gingerbreadAt(juce::Point<float> canvasPosition) const;
    void pickUpGingerbread(juce::Point<float> canvasPosition);
    void dragGingerbread(juce::Point<float> canvasPosition);
    void dropGingerbread(juce::Point<float> canvasPosition);
    std::unique_ptr<JinglePlayer> jinglePlayer;
    void paintBacklitRims(juce::Graphics&);
    void repaintBacklight();
    void updateBacklight(bool animate);
    // A drive's light in three rings that feed each other: it gathers at the card's edge, creeps out half-way,
    // then far out, each ring slower than the one inside it, so the light spreads outwards as it fades
    static constexpr size_t backlightRingCount = 3;
    using BacklightRings = std::array<float, backlightRingCount>;   // 0..1, nearest ring first
    BacklightRings backlightRings(BacklightDrive drive) const noexcept;
    std::array<BacklightRings, (size_t) BacklightDrive::count> backlightDrives {};
    std::array<BacklightRings, (size_t) BacklightDrive::count> backlightDrivesPainted {};   // as last drawn
    std::array<float, (size_t) BacklightDrive::count> backlightDriveAverage {};   // slow follower: onsets light, holds fade
    void startupSweepFrame();
    std::unique_ptr<juce::VBlankAttachment> startupSweep;
    double startupSweepStartMs { -1.0 };   // set on the sweep's first drawn frame
    bool startupSweepFinished { false };
    juce::uint64 backlightState { 0 };
    juce::Label parameterInfoLabel;

    // Envelope dock tabs
    juce::TextButton envTabAmpButton  { "AMP" };
    juce::TextButton envTabFiltButton { "FLT 1" };
    juce::TextButton envTabFilt2Button { "FLT 2" };
    juce::TextButton filterEnv2LinkButton { "LINK F1" };   // on: Filter 2 follows the first filter envelope
    std::unique_ptr<juce::AudioProcessorValueTreeState::ButtonAttachment> filterEnv2LinkAttachment;
    juce::TextButton envTabModButton  { "MOD 1" };
    juce::TextButton envTabMod2Button { "MOD 2" };
    juce::TextButton envTabMod3Button { "MOD 3" };
    MapButton modEnvMapButton;          // maps the open mod envelope (1, 2 or 3) onto any knob through the matrix
    juce::Label modEnvLegacyLabel;      // names built-in Mod Env 1 depths that an older patch still carries
    int modEnvMapSource() const noexcept;

    // Quick jump to Matrix tab from Synth view
    juce::TextButton openMatrixButton { "MATRIX" };

    // Section visual bounds (painted directly via SynthUi::drawModulePanel)
    juce::Rectangle<int> topBarBounds;
    juce::Rectangle<int> meterBounds;
    juce::Rectangle<int> statusFooterBounds;
    juce::Rectangle<int> viewBodyBounds;      // whole area below the header; an expanded scope fills it
    juce::Rectangle<int> filterCentreBounds;  // mix + routing strip between Filter 1 and Filter 2
    juce::Rectangle<int> oscPanelBounds;
    juce::Rectangle<int> filterPanelBounds;
    juce::Rectangle<int> voicePanelBounds;
    juce::Rectangle<int> envPanelBounds;
    juce::Rectangle<int> lfoPanelBounds;
    juce::Rectangle<int> dockScopeBounds;     // bottom dock, on every page: scopes
    juce::Rectangle<int> macroPanelBounds;
    std::array<juce::Rectangle<int>, 5> voiceRowBounds;   // VOICE / PLAY / CHORD / TUNE / OUT rows of the voice panel
    juce::Rectangle<int> matrixPanelBounds;
    juce::Rectangle<int> fxHeaderBounds;

    juce::Label routingFlowLabel;

    // Voice & Master controls
    MacroCombo voiceModeControl;
    MacroSlider voiceCountControl;
    MacroCombo notePriorityControl;
    MacroSlider velocityControl;
    MacroSlider glideControl;
    MacroSlider bendControl;
    MacroSlider masterGainControl;
    MacroSlider masterPanControl;
    MacroSlider masterWidthControl;
    MacroToggle masterLimiterControl;
    MacroToggle bassMonoControl;
    MacroSlider bassMonoFreqControl;
    MacroSlider modWheelControl;
    MapButton modWheelMapButton { "MAP" };   // the wheel is a plain matrix source
    MacroToggle filter2InvertControl;         // flips Filter 2's polarity
    MacroSlider unisonDetuneControl;   // spread of the unison stack, in cents
    MacroSlider unisonWidthControl;    // stereo spread of the unison stack

    // Header ROUTING button opens the interactive Signal Flow + A/B/C/D routing overlay
    juce::TextButton signalFlowButton { "ROUTING" };
    SignalFlowComponent signalFlow { audioProcessor };

    // Chord generator controls (live play, ARP, and SEQ)
    MacroToggle chordEnableControl;
    MacroCombo  chordTypeControl;

    // Microtuning controls in the VOICE & TUNING panel (the arpeggiator lives in the MODULATORS panel)
    MacroCombo  tuningScaleControl;
    MacroSlider tuningTransposeControl;
    juce::TextButton tuneOctaveDownButton { "-" };
    juce::TextButton tuneOctaveUpButton   { "+" };
    MacroSlider tuningFineControl;
    MacroSlider masterPitchControl;       // MASTER_PITCH: continuous, automatable, a matrix destination

    // Filter routing control (per-filter Env/Drive/Fat/Keytrack/Vel now live inside FilterComponent)
    MacroCombo filterRoutingControl;
    MacroSlider filterMixControl;
    MacroSlider filter1LevelControl, filter2LevelControl;   // F1 <-> F2 balance, sits between the two filter boxes

    // Macros & 8-Route Modulation Matrix
    std::array<MacroSlider, ModulationMatrix::macroCount> macroControls;
    std::array<MapButton, ModulationMatrix::macroCount> macroMapButtons;
    std::array<MacroCombo, ModulationMatrix::routeCount> matrixSourceControls;
    std::array<MacroCombo, ModulationMatrix::routeCount> matrixDestinationControls;
    std::array<MacroSlider, ModulationMatrix::routeCount> matrixAmountControls;
    std::array<juce::Label, ModulationMatrix::routeCount> matrixRouteLabels;
    std::array<MapButton, ModulationMatrix::routeCount> matrixMapButtons;
    std::array<juce::TextButton, ModulationMatrix::routeCount> matrixClearButtons;
    juce::Label matrixSourceHeading;
    juce::Label matrixDestinationHeading;
    juce::Label matrixAmountHeading;

    // Interactive mapping state
    int activeMacroMap { -1 };
    int activeMappingSource { (int) ModulationMatrix::Source::none };
    // Values are not printed under every knob: the label of the knob under the pointer (or being
    // dragged) shows its value, every other label its name.
    void setReadoutSlider(juce::Slider* slider);
    juce::Component::SafePointer<juce::Slider> readoutSlider;
    juce::Component::SafePointer<juce::Label> readoutLabel;
    int focusedModSource { (int) ModulationMatrix::Source::none };   // tab or LFO column clicked last
    juce::uint32 focusedModTime { 0 };                               // when it was clicked: the highlight fades after a moment
    void focusModulator(int source) noexcept { focusedModSource = source; focusedModTime = juce::Time::getMillisecondCounter(); }
    float modulatorFocusStrength() const noexcept;
    int activeMappingRoute { -1 };
    juce::String activeMappingLabel;
    std::vector<juce::Slider*> mappableSliders;
    // Per mappable slider: its matrix destination (looked up once) and whether a route reached it at the
    // last timer tick. Only routed knobs are repainted at animation rate.
    std::vector<int> mappableDestinations;
    std::vector<juce::String> mappableIds;   // the parameter each knob was bound to when its destination was looked up
    void refreshMappableDestinations();
    std::vector<bool> mappableWasRouted;
    struct RouteSnapshot { std::array<int, ModulationMatrix::routeCount> source {}, destination {}; };
    RouteSnapshot readRoutes() const;
    static bool isRouted(const RouteSnapshot& routes, int sliderDestination) noexcept;
    std::unique_ptr<ModulationMappingRepaintTimer> modulationMappingRepaintTimer;
    juce::Slider* mappingDragSlider { nullptr };
    int mappingDragRoute { -1 };
    float mappingDragStartY { 0.0f };
    float mappingDragStartAmount { 0.0f };
    bool mappingDragFine { false };
    juce::Slider* hoveredModKnob { nullptr };
    int hoveredRingRoute { -1 };
    void updateHoveredModulation(juce::Slider* knob, int route);

    // Meter smoothing state
    float smoothedMeterL { 0.0f };
    bool meterWasActive { true }, envelopeTabsWereActive { true };   // redraw once more after activity stops
    float smoothedMeterR { 0.0f };

    // Pre-rendered contour-line backdrop (drawn once per size, at 2x for crisp hairlines)
    juce::Image backdrop;
    // Page panels whose fill is baked into the backdrop (Original Dark), and the theme it was baked for
    std::vector<juce::Rectangle<int>> backdropPanels;
    uint32_t backdropThemeVersion { 0 };

    const int baseWidth = 1340;
    const int baseHeight = 850;       // logical height without the keyboard; the bottom dock is part of it
    const int keyboardHeight = 104;   // extra strip under the info bar while KEYS is on
    const int dockHeight = 100;
    BassLookAndFeel bassLookAndFeel;

    void updateWindowConstraints();
    void moveEditorChildrenToScaledUi();
    void paintScaledUi(juce::Graphics&);
    void paintOutputMeter(juce::Graphics& g, juce::Rectangle<int> bounds);
    void renderBackdrop(int width, int height);
    std::vector<juce::Rectangle<int>> pagePanelRects() const;
    void setupMacroSlider(MacroSlider& control, const juce::String& parameterId, const juce::String& labelText, juce::Colour accentColour = juce::Colour());
    void setupMacroCombo(MacroCombo& control, const juce::String& parameterId, const juce::String& labelText, const juce::StringArray& items);
    void setupMacroToggle(MacroToggle& control, const juce::String& parameterId, const juce::String& labelText, juce::Colour accentColour = juce::Colour());
    static void placeCompactSlider(MacroSlider& control, juce::Rectangle<int> area, int maxDial = 42);
    static void placeCompactCombo(MacroCombo& control, juce::Rectangle<int> area);
    static juce::Rectangle<int> getGridCell(juce::Rectangle<int> area, int index, int count);

    void selectViewTab(ViewTab tab);
    void selectEnvTab(EnvTab tab);
    void restyleViewTabs();
    void restyleEnvTabs();
    void updatePageVisibility();
    void updateRoutingFlowLabel();
    void updateMacroSliderReadout(MacroSlider& control, const juce::String& parameterId);
    // While the SEQ keyframes drive a macro its knob shows the value they give it (the parameter itself is
    // left alone, so nothing is recorded or marked as changed); after that it shows the parameter again
    void updateMacroAutomationDisplay();
    void updateMatrixSummaryButton();
    void layoutSynthView(juce::Rectangle<int> bodyArea);
    void layoutFxView(juce::Rectangle<int> bodyArea);
    void layoutEnvelopePanel(juce::Rectangle<int> bounds);
    void layoutLfoPanel(juce::Rectangle<int> bounds);
    bool lfoPanelExpanded() const noexcept;
    bool isOnPage(const juce::Component& component) const;
    void layoutMatrixView(juce::Rectangle<int> bodyArea);
    void layoutVoicePanel(juce::Rectangle<int> bounds);
    void layoutDock(juce::Rectangle<int> dockArea);
    void layoutMacrosPanel(juce::Rectangle<int> bounds);
    void layoutKeyboard(juce::Rectangle<int> strip);

    void setupMapButton(juce::TextButton& button, const juce::String& accessibleName);
    void setActiveMapping(int source, int route, const juce::String& label);
    void collectMappableSliders(juce::Component& parent);
    juce::Slider* findMappableSliderAt(juce::Point<int> editorPosition) const;
    int findRouteForMapping(int source, int destination, int preferredRoute = -1) const;
    int beginMappingDrag(juce::Slider& slider);
    bool splitSharedRoute(int route, juce::Slider& slider);
    void setMappingAmount(int route, float amount);
    bool removeMapping(juce::Slider& slider);
    void clearRoute(int route);
    void clearAllRoutesForDestination(const juce::String& parameterId);
    void clearAllRoutesForSource(int source);
    void clearAllRoutes();
    // Fixed mod-envelope / step-LFO depths from before everything went through MAP (index into kBuiltInDepthIds)
    juce::String builtInMappingText(int index) const;
    void refreshBuiltInMappingLabel();
    void resetParameterToDefault(const juce::String& parameterId);
    void resetAllMacros();
    bool showParameterContextMenu(juce::Component* target, juce::Point<int> screenPos);
    float getRouteAmount(int route) const;
    float getModulatedSliderPosition(const juce::Slider& slider, int destination, float modulation) const;
    juce::String mappingSummaryForSlider(const juce::Slider& slider) const;
    void paintModulationMappings(juce::Graphics& g);
    bool isMappingActive() const noexcept
    {
        return activeMappingSource != (int) ModulationMatrix::Source::none;
    }

    void configureSliderPopups(juce::Component& parent);
    void updateParameterInfo(juce::Component* source);
    void restoreHeaderText();
    void mouseEnter(const juce::MouseEvent& event) override;
    void mouseMove(const juce::MouseEvent& event) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void mouseExit(const juce::MouseEvent& event) override;

    void refreshPresetControls();
    void syncSectionLockButtons();
    void showPresetError(const juce::Result& result);
    void showPresetBrowser(bool openSaveForm);
    void changeListenerCallback(juce::ChangeBroadcaster* source) override;
    static juce::String formatMacroSliderValue(const juce::String& parameterId, double value);

    // Route polarity (UNI / BI per route) and what a route's ring shows
    ModulationMatrix::SourceStates currentSourceStates() const;
    int getRoutePolarity(int route) const;
    bool isRouteBipolar(int route, const ModulationMatrix::SourceStates& states) const;
    void setRoutePolarity(int route, ModulationMatrix::RoutePolarity polarity);
    void refreshRoutePolarityButtons();
    struct RouteSpan { float start { 0.0f }, end { 0.0f }, now { 0.0f }; };   // knob travel, 0..1
    RouteSpan getRouteSpan(int route, const juce::Slider& slider, const ModulationMatrix::SourceStates& states) const;
    float amountForSliderPosition(const juce::Slider& slider, int destination, float position) const;
    float mappingDragStartPosition { 0.0f };   // where the dragged route's point 2 was when the drag began
    std::array<juce::TextButton, ModulationMatrix::routeCount> matrixPolarityButtons;
    std::vector<std::unique_ptr<juce::ParameterAttachment>> polarityAttachments;
    struct PolarityButtonFollower;             // keeps each UNI / BI switch next to its route's amount knob
    std::unique_ptr<PolarityButtonFollower> polarityButtonFollower;
    // Envelope right-click: the envelope (by parameter prefix) a component belongs to, or empty
    juce::String envelopePrefixFor(const juce::Component* component) const;
    // The value of a knob shows while it is pressed or just moved by the wheel; hovering shows its name
    void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override;
    int wheelReadoutToken { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SkiftAudioProcessorEditor)
};
