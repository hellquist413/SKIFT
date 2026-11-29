#pragma once

#include <JuceHeader.h>
#include "../Data/GlitchStepEngine.h"
#include "../Data/FxPresets.h"
#include "../Data/BarMeter.h"
#include "SeqPianoRoll.h"
#include "../Data/LfoData.h"
#include "../Data/ModulationMatrix.h"
#include "LockButton.h"
#include "MapButton.h"
#include "StepperComboBox.h"
#include <array>
#include <functional>
#include <utility>
#include <vector>

class SkiftAudioProcessor;

// A toggle that answers a right-click with its own action (the MOD button's menu) instead of toggling
class RightClickTextButton final : public juce::TextButton
{
public:
    using juce::TextButton::TextButton;
    std::function<void(const juce::MouseEvent&)> onRightClick;

    void mouseDown(const juce::MouseEvent& event) override
    {
        if (event.mods.isPopupMenu() && onRightClick != nullptr)
        {
            onRightClick(event);
            return;
        }
        juce::TextButton::mouseDown(event);
    }
    void mouseUp(const juce::MouseEvent& event) override
    {
        if (! (event.mods.isPopupMenu() && onRightClick != nullptr))
            juce::TextButton::mouseUp(event);
    }
};

class LfoComponent final : public juce::Component,
                           public juce::TooltipClient,
                           private juce::Timer
{
public:
    LfoComponent(SkiftAudioProcessor& processorToUse,
                 std::function<void(int modSource, bool enableMap)> onMapToggled);
    ~LfoComponent() override;

    void setActiveMapSource(int modSource);
    void syncLockState();
    juce::String getHoverHelp(juce::Point<int> position) const;
    juce::String getTooltip() override { return getHoverHelp(getMouseXYRelative()); }
    juce::Rectangle<int> getGraphArea() const noexcept { return graphArea; }   // the open tab's graph or step grid
    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void mouseMove(const juce::MouseEvent& event) override;
    void mouseExit(const juce::MouseEvent& event) override;
    void mouseDoubleClick(const juce::MouseEvent& event) override;
    void paintOverChildren(juce::Graphics& g) override;

    // Expand mode: the EXPAND button asks the editor for the whole body area (onExpandChanged);
    // the layout scales its step grid, lanes and knob pages to whatever size the component is given.
    std::function<void(bool)> onExpandChanged;
    bool isExpanded() const noexcept { return expanded; }
    void setExpanded(bool shouldBeExpanded);
    void applyTheme();
    void selectTabForSnapshot(int tabIndex, bool seq = false, int glitchPageIdx = -1, int userRowIdx = -1);

private:
    enum class Tab { glitch = 0, lfo1, lfo2, step, arp };

    using SliderAttachment = juce::AudioProcessorValueTreeState::SliderAttachment;
    using ComboAttachment  = juce::AudioProcessorValueTreeState::ComboBoxAttachment;
    using ButtonAttachment = juce::AudioProcessorValueTreeState::ButtonAttachment;

    struct LfoUi
    {
        juce::TextButton enableBtn { "ON" };
        juce::TextButton syncBtn   { "SYNC" };
        juce::TextButton uniBtn    { "UNI" };
        MapButton mapBtn           { "MAP" };
        StepperComboBox shapeBox;
        StepperComboBox modeBox;
        StepperComboBox divisionBox;
        juce::Slider rateSlider;
        juce::Label  rateLabel;
        juce::Slider depthSlider;
        juce::Label  depthLabel;
        juce::Slider phaseSlider;
        juce::Label  phaseLabel;

        std::unique_ptr<ButtonAttachment> enableAtt, syncAtt, uniAtt;
        std::unique_ptr<ComboAttachment> shapeAtt, modeAtt;
        std::unique_ptr<juce::ParameterAttachment> divAtt;
        std::unique_ptr<SliderAttachment> rateAtt, depthAtt, phaseAtt;

        // Shape "Draw": how the line bends between the drawn points
        juce::Slider curveSlider;
        juce::Label  curveLabel;
        std::unique_ptr<SliderAttachment> curveAtt;
    };

    struct StepUi
    {
        juce::TextButton enableBtn { "ON" };
        juce::TextButton syncBtn   { "SYNC" };
        MapButton mapBtn           { "MAP" };
        StepperComboBox modeBox;
        StepperComboBox divisionBox;
        juce::Slider rateSlider;
        juce::Label  rateLabel;
        juce::Slider depthSlider;
        juce::Label  depthLabel;
        juce::Slider smoothSlider;
        juce::Label  smoothLabel;
        juce::Slider swingSlider;
        juce::Label  swingLabel;
        StepperComboBox lengthBox;    // how many of the 16 steps loop
        StepperComboBox patternBox;   // writes a shape into the looping steps

        std::unique_ptr<ButtonAttachment> enableAtt, syncAtt;
        std::unique_ptr<ComboAttachment> modeAtt;
        std::unique_ptr<juce::ParameterAttachment> divAtt, lengthAtt;
        std::unique_ptr<SliderAttachment> rateAtt, depthAtt, smoothAtt, swingAtt;
    };

    struct GlitchUi
    {
        StepperComboBox presetBox;
        std::array<StepperComboBox, FxPresets::numFxSeqPresetPages> pagePresetBoxes;
        juce::TextButton rndBtn      { "RND ALL" };
        juce::TextButton rndSeqBtn   { "RHYTHM" };   // gate rhythm templates and combine operations
        juce::TextButton syncBtn     { "SYNC" };
        juce::TextButton enableBtn   { "ON" };
        LockButton lockBtn           { SynthUi::coral };

        StepperComboBox divisionBox;
        StepperComboBox grooveBox;
        StepperComboBox intervalsBox;
        StepperComboBox revStyleBox;
        StepperComboBox filtModeBox;
        // Call-and-response echo, and the order of the processing stages
        juce::Label chainLabel;
        std::array<juce::TextButton, GlitchStepEngine::numStages> chainStages;
        std::unique_ptr<juce::ParameterAttachment> chainAtt, chainOrderAtt;
        StepperComboBox echoTimeBox;
        std::unique_ptr<ComboAttachment> echoTimeAtt;
        juce::Slider echoSlider, echoFbSlider, echoPitchSlider;
        juce::Label  echoLabel,  echoFbLabel,  echoPitchLabel;
        std::unique_ptr<SliderAttachment> echoAtt, echoFbAtt, echoPitchAtt;
        // Granular cloud and gate feel
        juce::Slider grainPitchSlider, scatterSlider, spreadSlider, densitySlider, gateLenSlider, gateSmoothSlider;
        juce::Label  grainPitchLabel,  scatterLabel,  spreadLabel,  densityLabel,  gateLenLabel,  gateSmoothLabel;
        std::unique_ptr<SliderAttachment> grainPitchAtt, scatterAtt, spreadAtt, densityAtt, gateLenAtt, gateSmoothAtt;

        StepperComboBox gateGridBox, gateStepsBox;      // the gate's own grid and pattern length
        std::unique_ptr<juce::ParameterAttachment> gateGridAtt;
        std::unique_ptr<ComboAttachment> gateStepsAtt;
        juce::TextButton gateShiftLeftBtn  { "<" };
        juce::TextButton gateShiftRightBtn { ">" };
        juce::TextButton gateInvertBtn     { "INV" };
        StepperComboBox timeSetBox;                     // TIME lane: which repeat counts it uses
        std::unique_ptr<ComboAttachment> timeSetAtt;
        juce::Slider timeChanceSlider, timeShapeSlider;
        juce::Label  timeChanceLabel,  timeShapeLabel;
        std::unique_ptr<SliderAttachment> timeChanceAtt, timeShapeAtt;
        int rhythmLane { 0 };                           // lane the RHYTHM menu works on (GlitchStepEngine lane index, 0 = GATE)
        StepperComboBox patternBox;                     // step-lane patterns: factory + saved ones
        juce::TextButton patternSaveBtn { "SAVE" };
        juce::Slider rateBarSlider;
        StepperComboBox trigModeBox;                    // Retrig / Free / Env
        StepperComboBox meterBox;                       // bar meter: the pattern restarts on every bar line
        std::unique_ptr<ComboAttachment> meterAtt;
        std::unique_ptr<ComboAttachment> trigModeAtt;
        juce::Slider seqDensityBar;                     // DENSITY: share of steps that play their effects
        std::unique_ptr<SliderAttachment> seqDensityAtt;

        // Section, sequencer-lane depth and reverb-shaping knobs
        juce::Slider softSlider;                     // SMOOTH, in the always-visible OUT strip
        juce::Label  softLabel;
        std::unique_ptr<SliderAttachment> softAtt;
        juce::Slider mixSlider, bendSlider;
        juce::Slider preDelaySlider, loCutSlider, hiCutSlider, revWidthSlider;
        juce::Label  mixLabel,  bendLabel;
        juce::Label  preDelayLabel,  loCutLabel,  hiCutLabel,  revWidthLabel;
        std::unique_ptr<SliderAttachment> mixAtt, bendAtt;
        std::unique_ptr<SliderAttachment> preDelayAtt, loCutAtt, hiCutAtt, revWidthAtt;

        juce::Slider chopSlider, grainSlider, reverseSlider, gateSlider, swingSlider, compSlider;
        juce::Slider filterSlider, filtResSlider, revWetSlider, revDecaySlider, revAutoSlider, melodySlider;
        juce::Label  chopLabel,  grainLabel,  reverseLabel,  gateLabel,  swingLabel,  compLabel;
        juce::Label  filterLabel,  filtResLabel,  revWetLabel,  revDecayLabel,  revAutoLabel,  melodyLabel;

        std::unique_ptr<ButtonAttachment> enableAtt, syncAtt;
        std::unique_ptr<juce::ParameterAttachment> divAtt;
        std::unique_ptr<ComboAttachment> grooveAtt, intervalsAtt, revStyleAtt, filtModeAtt;
        std::unique_ptr<SliderAttachment> rateAtt;
        std::unique_ptr<SliderAttachment> chopAtt, grainAtt, reverseAtt, gateAtt, swingAtt, compAtt;
        std::unique_ptr<SliderAttachment> filterAtt, filtResAtt, revWetAtt, revDecayAtt, revAutoAtt, melodyAtt;
    };

    struct ArpUi
    {
        juce::TextButton enableBtn  { "ON" };
        juce::TextButton playBtn    { "PLAY" };
        juce::TextButton latchBtn   { "LATCH" };
        juce::TextButton syncBtn    { "SYNC" };
        juce::TextButton retrigBtn  { "RETRIG" };
        juce::TextButton modeArpBtn { "ARP" };       // the tab is either the arpeggiator ...
        juce::TextButton modeSeqBtn { "SEQ" };       // ... or the drawn pattern sequencer
        std::unique_ptr<juce::ParameterAttachment> modeAtt;   // follows ARPSEQ_ON: the SEQ tab opens when the sequencer is switched on
        juce::TextButton seqEnableBtn { "ON" };               // the sequencer's own ON, where the arp's sits on the ARP tab
        std::unique_ptr<ButtonAttachment> seqEnableAtt;
        StepperComboBox presetBox;                   // arp presets or seq patterns, depending on the mode
        juce::TextButton clearBtn   { "CLEAR" };     // turns every pattern step into a rest
        StepperComboBox seqDivisionBox;              // the sequencer's own note value ("As ARP" or its own)
        std::unique_ptr<juce::ParameterAttachment> seqDivAtt;
        // MOD: map the macros over the notes, as keyframes of the macro chosen in its bar (not a parameter).
        // There is no FX LINK or AUTO button: ARPSEQ_LINK stays as each preset sets it, and the keyframes play
        // whenever there are any.
        RightClickTextButton modBtn { "MOD" };       // right-click: remove the macro keyframes
        LockButton lockBtn          { SynthUi::emerald };
        LockButton seqLockBtn       { SynthUi::emerald };

        StepperComboBox divisionBox;
        StepperComboBox patternBox;
        StepperComboBox progressionBox;
        StepperComboBox restartBox;
        StepperComboBox meterBox;                       // bar meter: the pattern restarts on every bar line
        std::unique_ptr<ComboAttachment> meterAtt;
        StepperComboBox scaleBox;
        StepperComboBox glideModeBox;
        StepperComboBox combineBox;     // ARP + SEQ together: Layer or Follow SEQ
        juce::Slider rateBarSlider;

        juce::Slider octavesSlider, gateSlider, swingSlider, multiplySlider;
        juce::Slider transposeSlider, fineSlider, glide2Slider, glideSlider;
        juce::Label  octavesLabel,  gateLabel,  swingLabel,  multiplyLabel;
        juce::Label  transposeLabel,  fineLabel,  glide2Label,  glideLabel;
        juce::Slider filterVelSlider;                // SEQ: how far step velocity opens Filter 1
        juce::Label  filterVelLabel;
        std::unique_ptr<SliderAttachment> filterVelAtt;
        juce::Slider seqSwingSlider;                 // SEQ: the sequencer's own swing (ARP has swingSlider)
        juce::Label  seqSwingLabel;
        std::unique_ptr<SliderAttachment> seqSwingAtt;
        juce::Slider seqGateSlider;                  // SEQ: the sequencer's own gate (ARP has gateSlider)
        juce::Label  seqGateLabel;
        std::unique_ptr<SliderAttachment> seqGateAtt;
        juce::Slider accentSlider;                   // SEQ: how far accented steps stand out
        juce::Label  accentLabel;
        std::unique_ptr<SliderAttachment> accentAtt;

        std::unique_ptr<ButtonAttachment> enableAtt, latchAtt, syncAtt, retrigAtt;
        std::unique_ptr<juce::ParameterAttachment> divAtt;
        std::unique_ptr<ComboAttachment> patternAtt, progressionAtt, restartAtt, scaleAtt, glideModeAtt, combineAtt;
        std::unique_ptr<SliderAttachment> rateAtt;
        std::unique_ptr<SliderAttachment> octavesAtt, gateAtt, swingAtt, multiplyAtt;
        std::unique_ptr<SliderAttachment> transposeAtt, fineAtt, glide2Att, glideAtt;
    };

    void setupLfoUi(LfoUi& ui,
                    const juce::String& prefix,
                    const juce::String& name,
                    ModulationMatrix::Source mapSource,
                    juce::Colour colour);
    void setupStepUi();
    int stepLoopLength() const;
    void applyStepPattern(int pattern);
    void setupGlitchUi();
    void setupArpUi();
    void selectTab(Tab newTab);
    void setSeqView(bool showSequencer);   // which of ARP and SEQ the shared page shows; it does not switch either on
public:
    void showModulatorPage() { selectTab(Tab::lfo1); }   // the LFO / STEP page
    int getCurrentTabIndex() const noexcept { return (int) activeTab; }
    void restoreTabIndex(int tabIndex) { selectTab((Tab) juce::jlimit(0, (int) Tab::arp, tabIndex)); }
private:
    void updateVisibility();
    void updateReadouts();
    void applyLfoTheme(LfoUi& ui, juce::Colour colour);
    void applyStepTheme();
    void applyGlitchTheme();
    void applyArpTheme();
    void applyUserFxInspectorTheme();
    void applyTabTheme();
    void computeGlitchLaneRects();
    int firstVisibleGlitchLane() const noexcept;
    void paintGatePreview(juce::Graphics& g, juce::Rectangle<float> area);
    void applyGlitchStepValue(int laneIndex, int stepIndex, float normalisedValue);
    // Sequencer rows: the TUNE row sits on top (in the step header, where the pitch is shown),
    // followed by these nine lanes: the five effect lanes first, then the note lanes.
    // Values are GlitchStepEngine lane indices.
    static constexpr int tuneLane = 5;
    static constexpr int accentLane = 6; // retired from FX-SEQ
    static constexpr int echoLane = 9;
    static constexpr int numLaneRows = 8;
    static constexpr std::array<int, numLaneRows> laneRows { 0, 1, 2, 3, 9, 4, 7, 8 };
    // The user effect rows (lanes GlitchStepEngine::firstUserLane ..) that have an effect follow the fixed rows
    static constexpr int maxLaneRows = numLaneRows + GlitchStepEngine::numUserRows;
    std::array<int, maxLaneRows> customRowOrder { 0, 1, 2, 3, 9, 4, 7, 8, 10, 11, 12, 13, 14, 15 };
    std::array<int, maxLaneRows> rowLanes {};
    int visibleLaneRows { numLaneRows };
    void moveGlitchRow(int visibleRow, int delta);
    void syncAudioOrderFromRows();
    int userRowType(int row) const;
    int userRowSignature() const;         // which user rows are in use, to notice changes made elsewhere
    int lastUserRowSignature { -1 };
    uint32_t hiddenLanesMask { 0u };
    uint64_t lastPresetStateCounter { 0u };
    void syncHiddenLanesFromPresetState();
    void addUserRow();
    void resetGlitchLaneState(int lane);
    void removeGlitchLane(int lane);
    void restoreGlitchLane(int lane);
    void showEffectSwitcherMenu(int lane, juce::Component* target);
    void replaceLaneWithBuiltIn(int oldLane, int targetLane);
    void replaceLaneWithUserFx(int oldLane, int chosenType);
    void updateFxRowButton();
    void hookDensityEditor();
    static juce::Colour glitchAccent(juce::Colour colour)
    {
        return colour.interpolatedWith(SynthUi::textMuted, SynthUi::isLightTheme ? 0.16f : 0.08f);
    }
    static juce::Colour laneColour(int lane, int userType = 0);

    // Preset locks of rows, tabs and the loop (GlitchStepEngine::isParamLocked bits, kept by the processor)
    bool isLockBitSet(uint32_t bit) const;
    void toggleLockBit(uint32_t bit);
    void toggleLaneLock(int lane);
    void toggleTabLock();
    uint32_t lastLockMask { 0xffffffffu };
    void syncTabLockButton();

    // Per-channel selection & solo in the FX-SEQ list
    bool isLaneSoloed(int lane) const;
    void toggleLaneSolo(int lane);
    void refreshGlitchChain();
    void moveGlitchStage(int position);
    void selectGlitchLane(int lane);
    bool isUserFxInspectorActive() const noexcept { return GlitchStepEngine::isUserLane(selectedGlitchLane); }
    void rebuildUserFxInspector();
    void syncUserFxInspectorButtons();
    void updateUserFxInspectorReadouts();
    void refreshUserFxPageButtons();

    bool expanded { false };
    float uiScale() const noexcept { return expanded ? 1.25f : 1.0f; }
    void editStepAtPosition(juce::Point<float> pos, bool isInitialClick);
    void editGlitchAtPosition(juce::Point<float> pos, bool isInitialClick);

    // Knob pages to the right of the sequencer: one per effect. The page follows the lane being edited.
    struct GlitchPage
    {
        const char* name;
        const char* hint;
        juce::Colour colour;
        std::vector<juce::ComboBox*> selectors;
        std::vector<std::pair<juce::Slider*, juce::Label*>> knobs;
    };
    static constexpr int numGlitchPages = 8;   // the last one (OUT) is global
    static int pageForLane(int lane) noexcept;
    void selectGlitchPage(int page);
    void timerCallback() override;
    juce::int64 lastAnimationState { -1 };
    int frameTick { 0 };
    int lastSeqStep { -1 };
    int lastArpStep { -1 };
    int lastAutomationPos { -1 };
    int lastModBarLevel { -1 };   // the MOD button's live bar, as last drawn (0..64, -1 none)
    juce::int64 lastArpBaseState { -1 };
    int lastGlitchStep { -1 };               // FX-SEQ playhead column drawn last   // what the displays showed at the last tick; unchanged and silent = no redraw

    bool isFreeRunning(const char* modeParameterId) const;   // an LFO / step LFO in FREE mode

    void paintLfoGraph(juce::Graphics& g, juce::Rectangle<float> area, int lfoIdx);
    void paintStepGraph(juce::Graphics& g, juce::Rectangle<float> area);
    void paintGlitchGraph(juce::Graphics& g, juce::Rectangle<float> area);
    void paintArpGraph(juce::Graphics& g, juce::Rectangle<float> area);

    // --- FX-Sequencer display (LfoComponentSequencers.cpp) ---
    enum class GlitchDrag { none, lane, tune, loopStart, loopEnd, loopMove, gateEditor };
    // The 16-step stereo L/R gate editor in the GATE settings: click fills/clears, drag sets level
    juce::Rectangle<float> gateEditorEnvArea() const;
    juce::Rectangle<float> gateEditorBars() const;
    int gateEditorStepCount() const;
    void shiftGatePattern(int delta);
    void invertGatePattern();
    void gateEditorMouse(const juce::MouseEvent& event, bool isDown);
    int lastGateEditorStep { -2 };
    int gateEditStep { -1 };
    int gateEditChannel { 0 };     // 0 = L, 1 = R
    bool gateEditLinkLR { false }; // Shift held: edits both L and R together
    float gateEditStartValue { 0.0f };
    bool gateEditMoved { false };
    enum class LaneAction { none, moveUp, moveDown, lock, select, solo, bypass, randomize, remove };
    struct LaneHeaderHit { LaneAction action; int lane; int visibleRow { -1 }; };
    LaneHeaderHit laneHeaderAt(juce::Point<float> position) const;
    juce::String glitchHoverHelp(juce::Point<float> position) const;
    std::pair<int, int> getGlitchLoop() const;   // { first step, number of steps }
    // Bar meter of a sequencer as the grid draws it (inactive without SYNC or with the meter off)
    struct MeterInfo { bool active { false }; int stepsPerBar { 0 }; double stepQuarters { 0.25 }; double beatQuarters { 1.0 }; };
    MeterInfo makeMeterInfo(int meterChoice, bool synced, double stepQuarters) const;
    MeterInfo glitchMeterInfo() const;
    void glitchMouseDown(const juce::MouseEvent& event);
    void glitchMouseDrag(const juce::MouseEvent& event);

    struct FxPattern
    {
        juce::String name;
        int factoryPreset { -1 };   // >= 0: lanes of that section preset; -1: a saved file
        juce::File file;
    };
    void refreshPatternList();
    void applyPattern(int index);
    void writePattern(const juce::String& name);
    void showSavePatternDialog();
    void showRhythmMenu();
    void applyRhythmOperation(int menuId);

    // --- ARP / TUNE tab: MIDI pattern sequencer + macro automation keyframes ---
    juce::Rectangle<float> keyLaneBounds() const;
    void paintKeyframeLane(juce::Graphics& g, juce::Rectangle<float> area);
    // Drawn LFO shape: edited straight in the LFO display
    bool lfoIsDrawn(int lfoIdx) const;
    LfoData::DrawnShape readDrawnShape(int lfoIdx) const;
    void drawLfoAt(int lfoIdx, juce::Point<float> pos, bool isDown);
    void showLfoDrawMenu(int lfoIdx, const juce::MouseEvent& event);
    void applyLfoDrawPreset(int lfoIdx, int preset);
    int lfoDrawColumn { -1 };                     // LFO whose shape the mouse is drawing, or -1
    int lfoDrawLastPoint { -1 };
    float lfoDrawLastValue { 0.0f };
    std::array<int, 2> lfoDrawGrid { 16, 16 };    // columns the pen snaps to (4 / 8 / 16 / 32)
    bool lfoDrawSnapLevel { false };              // also snap the level to eighths

    void refreshArpPresetBox();
    void applyArpSeqPreset(int index);
    void keyframeMouseDown(const juce::MouseEvent& event);
    void moveKeyframe(int index, juce::Point<float> position);
    int keyframeAt(juce::Point<float> position) const;

    SkiftAudioProcessor& processor;
    std::function<void(int, bool)> mapCallback;
public:
    // Called with the matrix source of the LFO / step column that was clicked
    std::function<void(int)> onModulatorFocused;
private:

    Tab activeTab { Tab::glitch };
    int currentMapSource { (int) ModulationMatrix::Source::none };
    int draggingStepIndex { -1 };
    float lastDragValue { 0.5f };
    int draggingGlitchLane { -1 };
    juce::Random glitchRng;

    juce::TextButton tabLfo1   { "LFO 1" };
    juce::TextButton tabLfo2   { "LFO 2" };
    juce::TextButton tabStep   { "STEP" };
    juce::TextButton tabGlitch { "FX-SEQ" };
    juce::TextButton tabArp    { "ARP / SEQ" };
    juce::TextButton expandBtn { "EXPAND" };
    // Every tab carries its engine's on/off switch at its left edge (FX-SEQ, ARP and SEQ use their
    // own enable buttons there). LFO / STEP holds three modulators: its switch is lit while any of
    // them runs and switches all three; each column keeps its own ON.
    juce::TextButton modPowerBtn;
    void updateModPower();
    static void makeTabPower(juce::TextButton& button, juce::Colour colour);
    juce::Rectangle<int> glitchOutStrip;             // SMOOTH / COMP / MIX, always visible under the lane's page
    juce::TextButton addFxRowBtn { "+ FX" };
    LockButton tabLockBtn { SynthUi::amber };   // locks the FX-Seq tab that is open
    LockButton modLockBtn { SynthUi::violet };  // locks the MOD section (LFOs, Step LFO, Mod Envs, Matrix, Macros)

    LfoUi lfo1Ui;
    LfoUi lfo2Ui;
    StepUi stepUi;
    GlitchUi glitchUi;
    ArpUi arpUi;

    juce::Rectangle<int> graphArea;
    juce::Rectangle<float> glitchHeaderRow;
    juce::Rectangle<float> glitchGridBounds;
    std::array<juce::Rectangle<float>, maxLaneRows> glitchLaneRects;
    std::array<juce::Rectangle<float>, maxLaneRows> glitchLaneUpRects;
    std::array<juce::Rectangle<float>, maxLaneRows> glitchLaneDownRects;
    std::array<juce::Rectangle<float>, maxLaneRows> glitchLaneLabelRects;
    std::array<juce::Rectangle<float>, maxLaneRows> glitchLaneSoloRects;
    std::array<juce::Rectangle<float>, maxLaneRows> glitchLaneBypassRects;
    std::array<juce::Rectangle<float>, maxLaneRows> glitchLaneRandomRects;
    std::array<juce::Rectangle<float>, maxLaneRows> glitchLaneRemoveRects;
    std::array<juce::Rectangle<float>, maxLaneRows> glitchLaneLockRects;
    juce::Rectangle<float> glitchLoopRow, glitchTuneLabelRect, glitchTuneSoloRect, glitchTuneBypassRect,
                           glitchTuneRandomRect, glitchTuneRemoveRect, glitchTuneLockRect, glitchLoopLockRect;
    juce::Rectangle<float> glitchColOrderRect, glitchColNameRect, glitchColSoloRect,
                           glitchColBypassRect, glitchColRndRect, glitchColRemoveRect;
    LaneHeaderHit hoverHeaderHit { LaneAction::none, -1, -1 };
    bool hoverLoopLock { false };
    int selectedGlitchLane { 0 };

    // Right-hand inspector shown when a User FX Row is selected in the FX-SEQ channel list
    struct UserFxInspector
    {
        static constexpr int maxKnobs = 8;
        StepperComboBox presetBox;
        StepperComboBox modeBox;
        std::unique_ptr<ComboAttachment> modeAtt;
        bool hasMode { false };
        juce::TextButton soloBtn   { "S" };
        juce::TextButton bypassBtn { "B" };
        juce::TextButton clearBtn  { "CLR" };
        juce::TextButton rndBtn    { "RND" };
        std::array<juce::Slider, maxKnobs> sliders;
        std::array<juce::Label, maxKnobs> labels;
        std::array<std::unique_ptr<SliderAttachment>, maxKnobs> atts;
        std::array<juce::String, maxKnobs> shortNames;
        std::array<int, maxKnobs> units {};
        int activeKnobs { 0 };
        int boundRow { -1 };
        int boundEffect { -1 };
        juce::String hint;
        juce::Colour colour { SynthUi::azure };
    };
    UserFxInspector userFxInspector;
    GlitchDrag glitchDrag { GlitchDrag::none };
    float loopDragOffset { 0.0f };
    int tuneDragStep { 0 };
    float tuneDragStartY { 0.0f };
    float tuneDragStartValue { 0.0f };
    std::vector<FxPattern> glitchPatterns;

    juce::Rectangle<float> arpSeqRect, arpKeyRect;
    bool seqMode { false };
    void bindArpSeqClockControls();
    std::unique_ptr<SeqPianoRoll> pianoRoll;   // the SEQ clip, edited in a piano roll over the display
    int keyDragIndex { -1 };
    int lastKeyMacro { 0 };                                      // the macro MOD places (chosen in its bar)
    std::array<juce::Rectangle<float>, 4> macroChipRects {};     // MOD's macro choices, where they were drawn
    // The macro whose live value the MOD button shows (the chosen one while it plays, else the first that
    // plays), or -1; its bar's area just under the button
    int modBarMacro() const;
    juce::Rectangle<float> modBarArea() const;
    void paintModBar(juce::Graphics& g);
    // Removes the keyframes of one macro, or of all of them (-1), after asking in a menu at the pointer
    void offerToClearKeyframes(int macro, const juce::MouseEvent& event);

    std::vector<GlitchPage> glitchPages;
    std::array<juce::TextButton, numGlitchPages> glitchPageBtns;
    std::array<juce::TextButton, GlitchStepEngine::numUserRows> glitchUserPageBtns;
    int glitchPage { 0 };
    juce::Rectangle<int> glitchKnobBlock, glitchHintRect, glitchGateVisRect;
    // LFO / STEP tab: LFO 1, LFO 2 and the step LFO side by side as three distinct module cards
    std::array<juce::Rectangle<int>, 3> modCardRects;
    std::array<juce::Rectangle<int>, 3> modGraphRects;
    std::array<juce::Rectangle<int>, 3> modTitleRects;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(LfoComponent)
};
