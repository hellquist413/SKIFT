#pragma once

#include <JuceHeader.h>
#include <vector>
#include "../Data/SeqClip.h"

class SkiftAudioProcessor;

// The SEQ clip in a piano roll: keys on the left, a ruler with bar numbers and the loop's start and end (the
// clip's length) handles on top,
// the notes, a velocity lane below and scroll bars. Notes are drawn, moved, stretched and removed with the
// mouse (snapped to the chosen grid), and the keyboard edits the selection. A clip opens fitted whole in the
// view; while SEQ plays, the view turns a page when the playhead runs past its edge, until it is scrolled by
// hand (a double-click on the ruler follows again).
class SeqPianoRoll final : public juce::Component,
                           public juce::TooltipClient,
                           private juce::Timer,
                           private juce::ScrollBar::Listener
{
public:
    explicit SeqPianoRoll(SkiftAudioProcessor& processorToUse);
    ~SeqPianoRoll() override;

    void paint(juce::Graphics& g) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& event) override;
    void mouseDrag(const juce::MouseEvent& event) override;
    void mouseUp(const juce::MouseEvent& event) override;
    void mouseMove(const juce::MouseEvent& event) override;
    void mouseDoubleClick(const juce::MouseEvent& event) override;
    void mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel) override;
    void mouseMagnify(const juce::MouseEvent& event, float scaleFactor) override;
    bool keyPressed(const juce::KeyPress& key) override;
    juce::String getTooltip() override;

    // KEYS: the macro keyframes are edited over the notes. The roll then shows the whole clip and lets the
    // mouse through; clipArea is where the clip lies across the notes, so the keyframes line up with it.
    void setKeyframeEditing(bool editing);
    juce::Rectangle<float> clipArea() const;

private:
    enum class Snap { off = 0, quarter, half, step, beat, bar };
    enum class Drag { none, draw, move, resize, select, velocity, length, loopStart, pan };
    struct Layout { juce::Rectangle<float> corner, ruler, keys, notes, velocityLabel, velocity, hScroll, vScroll; };

    SkiftAudioProcessor& processor;
    juce::ScrollBar hBar { false }, vBar { true };

    SeqClip::Clip clip;                 // the working copy; handed to the processor on every change
    std::vector<bool> selected;         // per note, kept in step with clip.notes
    uint64_t clipRevision { 0 };
    Snap snap { Snap::step };
    double lastLength { 1.0 };          // a drawn note's length: the last one drawn or stretched

    double viewStart { 0.0 }, viewSpan { 16.0 };   // steps
    float viewTop { 72.0f };                         // the top row's note (absolute; a fraction scrolls smoothly)
    bool follow { true }, followPitch { true }, keyframeEditing { false }, fresh { true };
    double playhead { -1.0 };
    int frameTick { 0 };

    Drag drag { Drag::none };
    juce::Point<float> dragFrom;
    SeqClip::Clip dragOriginal;
    std::vector<bool> dragOriginalSelection;
    int dragNote { -1 };
    double dragStartSteps { 0.0 }, dragViewStart { 0.0 };
    float dragViewTop { 0.0f };
    bool dragChanged { false };
    bool clickMayPlace { false };   // a press on empty space that has not moved yet: placing a note on release
    juce::Rectangle<float> selectionBox;
    juce::String hoverText;

    Layout layout() const;
    float rowHeight() const;
    int visibleRows() const;
    int lowestNote() const noexcept { return juce::jlimit(0, 127, clip.rootNote + SeqClip::minPitch); }
    int highestNote() const noexcept { return juce::jlimit(0, 127, clip.rootNote + SeqClip::maxPitch); }
    double stepQuarters() const;
    double stepsPerBeat() const;
    double stepsPerBar() const;
    double snapSteps() const;
    double snapDown(double steps) const;
    float xOf(double steps) const;
    double stepsAt(float x) const;
    float yOf(int note) const;
    int noteAt(float y) const;
    int noteIndexAt(juce::Point<float> position, bool& onEnd) const;
    juce::Rectangle<float> noteBounds(const SeqClip::Note& note) const;
    bool overLengthHandle(juce::Point<float> position) const;
    bool overLoopStartHandle(juce::Point<float> position) const;

    void syncFromProcessor(bool force);
    void showClipStart();
    void placeNoteAt(juce::Point<float> position);   // a new note there, selected, drawn on by a drag (Drag::draw)
    bool centreRowsOn(double from, double to);
    double contentEnd() const;   // the loop's end, or the last note's end when notes lie past it
    double snapHandle(double steps) const;   // where a dragged loop handle lands
    double pageStartFor(double steps) const;
    void publish(bool finalEdit);
    void sortKeepingSelection();
    void clampView();
    void updateScrollBars();
    void showSnapMenu();
    void deleteSelected();
    void timerCallback() override;
    void scrollBarMoved(juce::ScrollBar* bar, double newRangeStart) override;

    void paintRuler(juce::Graphics& g, const Layout& l) const;
    void paintKeys(juce::Graphics& g, const Layout& l) const;
    void paintNotes(juce::Graphics& g, const Layout& l) const;
    void paintVelocity(juce::Graphics& g, const Layout& l) const;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SeqPianoRoll)
};
