#pragma once

#include <JuceHeader.h>
#include <array>
#include <functional>
#include <vector>

class SkiftAudioProcessor;

// Interactive Signal Flow Overview showing ONLY active modules in the signal chain
// with live peak meters, cable patching (OSC -> Filter/Amp, Filter <-> Filter), and multi-bus drag
// routing for active FX & FX-SEQ (Bus A Main / Bus B Parallel / Post-Sum Master Bus + left/right reorder).
class SignalFlowComponent final : public juce::Component,
                                  public juce::TooltipClient,
                                  private juce::Timer
{
public:
    explicit SignalFlowComponent(SkiftAudioProcessor& processorToShow);
    ~SignalFlowComponent() override;

    // Called by the close button
    std::function<void()> onClose;

    juce::String getTooltip() override;
    void paint(juce::Graphics& g) override;
    void resized() override;
    void visibilityChanged() override;
    void applyTheme();

    void mouseMove(const juce::MouseEvent& event) override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void mouseExit(const juce::MouseEvent& event) override;

    // Titles of the nodes that are currently marked "signal stops here" (the mark is held for about a second)
    juce::StringArray getStoppedNodes() const;
    // One line per node: title, level in / out in dB, flags (for logs and tests)
    juce::String describeNodes() const;

private:
    struct Node
    {
        enum class Kind { osc, drive, filter, amp, seq, fx, master };

        int key { 0 };                      // index into the persistent per-node state
        Kind kind { Kind::osc };
        juce::String title, sub;
        juce::Colour colour;
        int column { 0 };
        float lane { 0.5f };                // vertical position, 0 top .. 1 bottom
        int oscIndex { -1 };                // 0..2 for Kind::osc
        int filterIndex { -1 };             // 0..1 for Kind::filter
        int slotIndex { -1 };               // 0..7 for Kind::fx
        int rackId { -1 };                  // rackId for Kind::fx
        int bus { 0 };                      // 0=Bus A, 1=Bus B (Parallel), 2=Post-Sum
        std::vector<int> inputs;            // nodes that feed this one
        bool measuredIn { false };          // the input level is a tap; otherwise it is the sum of the inputs
        bool off { false };
        bool bypass { false };
        float rawIn { 0.0f }, rawOut { 0.0f };
        float in { 0.0f }, out { 0.0f };
        bool stopped { false };
        bool dimmed { false };
        juce::Rectangle<float> bounds;
    };

    struct NodeState
    {
        float in { 0.0f }, out { 0.0f };
        int candidateFrames { 0 };
        juce::uint32 holdUntilMs { 0 };
    };

    enum class DragMode { none, cable, module };

    void timerCallback() override;
    void updateRunState();
    void rebuild();
    void layoutNodes();
    void evaluate();
    float tap(int id) const noexcept;
    float parameter(const char* id, float fallback) const noexcept;
    void setParameterValue(const juce::String& id, float rawValue);
    int addNode(Node::Kind kind, int key, const juce::String& title, juce::Colour colour, int column, float lane);
    void addInput(int node, int source);
    void paintEdge(juce::Graphics& g, const Node& from, const Node& to, bool highlighted);
    void paintNode(juce::Graphics& g, const Node& node, bool hovered, bool dragging);
    void paintBusLanes(juce::Graphics& g);
    void paintDragOverlay(juce::Graphics& g);
    juce::Rectangle<float> contentArea() const;

    int hitTestNode(juce::Point<float> pos) const noexcept;
    std::pair<int, int> hitTestWire(juce::Point<float> pos) const noexcept;
    bool computeDropTarget(juce::Point<float> pos, int& outBus, int& outInsertSlot) const noexcept;
    void commitCableDrop(int fromIdx, int toIdx);
    void commitModuleDrop(int draggedIdx, int targetBus, int targetSlot);
    void toggleWire(int fromIdx, int toIdx);
    void showNodeContextMenu(int nodeIdx);
    void moveSlotInRack(int fromSlot, int toSlot, int newBus);
    void resetFlowRouting();
    void syncHeaderButtons();

    SkiftAudioProcessor& processor;
    std::array<juce::TextButton, 4> routingModeButtons;
    juce::TextButton filterRouteButton { "F1 || F2" };
    juce::TextButton drivePreButton    { "DRIVE PRE" };
    juce::TextButton resetFlowButton   { "RESET ROUTING" };
    juce::TextButton closeButton       { "CLOSE" };

    std::vector<Node> nodes;
    std::array<NodeState, 64> state {};
    juce::String routingText;
    int columnCount { 1 };
    int postAmpStartCol { 3 };
    int postSumStartCol { 4 };
    int masterCol { 5 };
    bool parallelLanesVisible { false };
    float fontScale { 1.0f };
    float dashPhase { 0.0f };
    int frameTick { 0 };
    bool running { false };
    bool animating { false };
    juce::uint64 lastDrawSignature { 0 };

    // Interactive patching / drag state
    DragMode dragMode { DragMode::none };
    int dragNodeIndex { -1 };
    int hoverNodeIndex { -1 };
    std::pair<int, int> hoverWire { -1, -1 };
    juce::Point<float> dragStartPos {};
    juce::Point<float> dragCurrentPos {};
    int dropPreviewBus { -1 };
    int dropPreviewSlot { -1 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SignalFlowComponent)
};
