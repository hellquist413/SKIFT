#include "SeqPianoRoll.h"
#include "Theme.h"
#include "UiFrameRate.h"
#include "../PluginProcessor.h"
#include "../Data/BarMeter.h"
#include <cmath>

namespace
{
constexpr float keysWidth = 34.0f, rulerHeight = 15.0f, velocityHeight = 34.0f, scrollSize = 10.0f;
constexpr double shortestNote = 1.0 / 64.0;   // steps, with the snap off

bool isBlackKey(int note) noexcept
{
    const int pc = ((note % 12) + 12) % 12;
    return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
}

juce::String noteName(int note)
{
    static const char* const names[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return names[((note % 12) + 12) % 12] + juce::String(note / 12 - 1);
}

juce::String stepsText(double steps)
{
    return std::abs(steps - std::round(steps)) < 1.0e-6 ? juce::String((int) std::round(steps)) : juce::String(steps, 2);
}

float raw(SkiftAudioProcessor& p, const char* id, float fallback)
{
    const auto* value = p.apvts.getRawParameterValue(id);
    return value != nullptr ? value->load() : fallback;
}
}

SeqPianoRoll::SeqPianoRoll(SkiftAudioProcessor& processorToUse)
    : processor(processorToUse)
{
    setWantsKeyboardFocus(true);
    setTitle("SEQ Piano Roll");
    setDescription("The notes SEQ plays: draw, move, stretch and remove them");
    for (auto* bar : { &hBar, &vBar })
    {
        bar->setAutoHide(false);
        bar->addListener(this);
        addAndMakeVisible(*bar);
    }
    syncFromProcessor(true);
    startTimerHz(30);
}

SeqPianoRoll::~SeqPianoRoll()
{
    hBar.removeListener(this);
    vBar.removeListener(this);
}

// --- Geometry ---------------------------------------------------------------------------------------------

SeqPianoRoll::Layout SeqPianoRoll::layout() const
{
    Layout l;
    auto area = getLocalBounds().toFloat().reduced(3.0f);
    auto top = area.removeFromTop(rulerHeight);
    l.corner = top.removeFromLeft(keysWidth);
    l.ruler = top.withTrimmedRight(scrollSize);
    auto bottom = area.removeFromBottom(scrollSize);
    l.hScroll = bottom.withTrimmedLeft(keysWidth).withTrimmedRight(scrollSize);
    auto velocity = area.removeFromBottom(velocityHeight);
    l.velocityLabel = velocity.removeFromLeft(keysWidth);
    l.velocity = velocity.withTrimmedRight(scrollSize);
    l.vScroll = area.removeFromRight(scrollSize);
    l.keys = area.removeFromLeft(keysWidth);
    l.notes = area;
    return l;
}

float SeqPianoRoll::rowHeight() const
{
    return juce::jlimit(5.0f, 12.0f, layout().notes.getHeight() / 30.0f);
}

int SeqPianoRoll::visibleRows() const
{
    return juce::jmax(1, (int) (layout().notes.getHeight() / rowHeight()));
}

double SeqPianoRoll::stepQuarters() const
{
    return SkiftAudioProcessor::getSeqDivisionQuarters((int) raw(processor, "ARPSEQ_DIVISION", 0.0f),
                                                       (int) raw(processor, "ARP_DIVISION", 5.0f));
}

double SeqPianoRoll::stepsPerBeat() const
{
    return juce::jmax(1.0e-3, 1.0 / juce::jmax(1.0e-6, stepQuarters()));
}

double SeqPianoRoll::stepsPerBar() const
{
    const double meterQuarters = BarMeter::barQuarters((int) raw(processor, "ARPSEQ_METER", 0.0f), 4, 4);
    return (meterQuarters > 0.0 ? meterQuarters : 4.0) * stepsPerBeat();
}

double SeqPianoRoll::snapSteps() const
{
    switch (snap)
    {
        case Snap::quarter: return 0.25;
        case Snap::half:    return 0.5;
        case Snap::step:    return 1.0;
        case Snap::beat:    return stepsPerBeat();
        case Snap::bar:     return stepsPerBar();
        case Snap::off:     break;
    }
    return 0.0;
}

double SeqPianoRoll::snapDown(double steps) const
{
    const double unit = snapSteps();
    return unit > 0.0 ? std::floor(steps / unit + 1.0e-6) * unit : steps;
}

float SeqPianoRoll::xOf(double steps) const
{
    const auto notes = layout().notes;
    return notes.getX() + (float) ((steps - viewStart) / viewSpan) * notes.getWidth();
}

double SeqPianoRoll::stepsAt(float x) const
{
    const auto notes = layout().notes;
    return viewStart + (double) ((x - notes.getX()) / juce::jmax(1.0f, notes.getWidth())) * viewSpan;
}

float SeqPianoRoll::yOf(int note) const
{
    return layout().notes.getY() + (viewTop - (float) note) * rowHeight();
}

int SeqPianoRoll::noteAt(float y) const
{
    const float rows = (y - layout().notes.getY()) / rowHeight();
    return (int) std::ceil(viewTop - rows - 1.0e-4f);
}

juce::Rectangle<float> SeqPianoRoll::noteBounds(const SeqClip::Note& note) const
{
    const float x = xOf(note.start);
    return { x, yOf(clip.rootNote + note.pitch) + 0.5f, juce::jmax(3.0f, xOf(note.start + note.length) - x - 1.0f),
             juce::jmax(2.0f, rowHeight() - 1.0f) };
}

// The note under a point (the topmost drawn, i.e. the last), and whether the point is on its right end
int SeqPianoRoll::noteIndexAt(juce::Point<float> position, bool& onEnd) const
{
    onEnd = false;
    for (int i = (int) clip.notes.size(); --i >= 0;)
    {
        const auto r = noteBounds(clip.notes[(size_t) i]);
        if (r.expanded(0.0f, 0.5f).contains(position))
        {
            onEnd = position.x >= r.getRight() - juce::jmin(6.0f, r.getWidth() * 0.4f);
            return i;
        }
    }
    return -1;
}

// Where the loop lies across the notes (the macro keyframes run over it)
juce::Rectangle<float> SeqPianoRoll::clipArea() const
{
    const auto notes = layout().notes;
    const float left = juce::jmax(notes.getX(), xOf(clip.loopFrom()));
    const float right = juce::jmin(notes.getRight(), xOf(clip.lengthSteps));
    return { left, notes.getY(), juce::jmax(0.0f, right - left), notes.getHeight() };
}

// The ruler's handles: the loop's end (the clip's length) wins where the two meet
bool SeqPianoRoll::overLengthHandle(juce::Point<float> position) const
{
    return position.y < layout().ruler.getBottom() && std::abs(position.x - xOf(clip.lengthSteps)) <= 7.0f;
}

bool SeqPianoRoll::overLoopStartHandle(juce::Point<float> position) const
{
    return position.y < layout().ruler.getBottom() && ! overLengthHandle(position)
        && std::abs(position.x - xOf(clip.loopFrom())) <= 7.0f;
}

// --- Model ------------------------------------------------------------------------------------------------

void SeqPianoRoll::syncFromProcessor(bool force)
{
    const auto revision = processor.getSeqClipRevision();
    if (! force && (revision == clipRevision || drag != Drag::none))
        return;
    auto incoming = processor.getSeqClip();
    const bool sameNotes = incoming.notes.size() == clip.notes.size();
    const bool otherClip = force || fresh || ! sameNotes || incoming.rootNote != clip.rootNote
                        || incoming.lengthSteps != clip.lengthSteps;
    clip = std::move(incoming);
    clipRevision = revision;
    if (! sameNotes || force)
        selected.assign(clip.notes.size(), false);

    // Another clip (a preset, the menu, undo): show it from its start, the whole of it when it is short
    if (otherClip)
        showClipStart();
    clampView();
    updateScrollBars();
    repaint();
}

// A clip comes in fitted: all of it in view, with a little room after its end for the length handle, the rows
// centred on all its notes. Before the roll has a size this waits for resized().
void SeqPianoRoll::showClipStart()
{
    fresh = layout().notes.getHeight() <= 0.0f;
    viewStart = 0.0;
    viewSpan = juce::jmax(4.0, contentEnd() * 1.08);
    if (! centreRowsOn(0.0, contentEnd()))
        viewTop = (float) clip.rootNote + 0.5f * (float) visibleRows();
    follow = true;
    followPitch = true;
}

// Where a loop handle lands: on a bar or beat line the roll draws or on a note's start when one is within
// a few pixels (a piece's bars rarely fall on whole steps), else on the snap grid
double SeqPianoRoll::snapHandle(double steps) const
{
    const float x = xOf(steps);
    double best = -1.0;
    float bestDistance = 8.0f;
    const auto consider = [&](double candidate)
    {
        if (const float distance = std::abs(xOf(candidate) - x); distance < bestDistance)
        {
            bestDistance = distance;
            best = candidate;
        }
    };
    consider(0.0);
    if (! clip.bars.empty())
    {
        for (size_t bar = 0; bar < clip.bars.size(); ++bar)
        {
            const double start = clip.bars[bar].start;
            const double end = bar + 1 < clip.bars.size() ? clip.bars[bar + 1].start : clip.lengthSteps;
            const int beats = juce::jmax(1, clip.bars[bar].beats);
            for (int b = 0; b < beats; ++b)
                consider(start + (end - start) * b / beats);
        }
    }
    else
    {
        for (const double unit : { stepsPerBeat(), stepsPerBar() })
            if (unit > 0.0)
                consider(std::round(steps / unit) * unit);
    }
    for (const auto& n : clip.notes)
        consider(n.start);
    if (best >= 0.0)
        return best;
    const double unit = snapSteps();
    return unit > 0.0 ? std::round(steps / unit) * unit : steps;
}

// Where the clip's content ends: the loop's end, or the last note when notes lie past it
double SeqPianoRoll::contentEnd() const
{
    double end = clip.lengthSteps;
    for (const auto& n : clip.notes)
        end = juce::jmax(end, n.start + n.length);
    return end;
}

// The rows centred on the notes sounding between two times; false when there are none
bool SeqPianoRoll::centreRowsOn(double from, double to)
{
    int low = 128, high = -1;
    for (const auto& n : clip.notes)
        if (n.start < to && n.start + n.length > from)
        {
            low = juce::jmin(low, clip.rootNote + n.pitch);
            high = juce::jmax(high, clip.rootNote + n.pitch);
        }
    if (high < low)
        return false;
    viewTop = 0.5f * (float) (low + high) + 0.5f * (float) visibleRows();
    return true;
}

// Where the page holding a time starts: the bar it lies in (the clip's own bars when it has them)
double SeqPianoRoll::pageStartFor(double steps) const
{
    double start = 0.0;
    if (clip.bars.size() > 1)
    {
        for (const auto& bar : clip.bars)
            if (bar.start <= steps)
                start = bar.start;
    }
    else if (const double bar = stepsPerBar(); bar > 0.0)
    {
        start = std::floor(steps / bar) * bar;
    }
    // A bar longer than the view: the page starts at the playhead itself
    return steps - start < viewSpan ? start : steps;
}

// Notes stay sorted (the player looks them up by start); the selection moves with them
void SeqPianoRoll::sortKeepingSelection()
{
    std::vector<std::pair<SeqClip::Note, bool>> pairs;
    pairs.reserve(clip.notes.size());
    for (size_t i = 0; i < clip.notes.size(); ++i)
        pairs.emplace_back(clip.notes[i], i < selected.size() && selected[i]);
    std::stable_sort(pairs.begin(), pairs.end(), [](const auto& a, const auto& b)
    {
        return a.first.start != b.first.start ? a.first.start < b.first.start : a.first.pitch < b.first.pitch;
    });
    for (size_t i = 0; i < pairs.size(); ++i)
    {
        clip.notes[i] = pairs[i].first;
        selected[i] = pairs[i].second;
    }
}

// The clip goes to the processor: while dragging it plays at once; the end of an edit also marks the preset
// as changed and tells the host (and is what undo captures)
void SeqPianoRoll::publish(bool finalEdit)
{
    selected.resize(clip.notes.size(), false);
    sortKeepingSelection();
    if (finalEdit)
        processor.editSeqClip(clip);
    else
        processor.setSeqClip(clip);
    clipRevision = processor.getSeqClipRevision();
    updateScrollBars();
    repaint();
}

void SeqPianoRoll::deleteSelected()
{
    for (size_t i = clip.notes.size(); i-- > 0;)
        if (selected[i])
        {
            clip.notes.erase(clip.notes.begin() + (long) i);
            selected.erase(selected.begin() + (long) i);
        }
    publish(true);
}

// --- View -------------------------------------------------------------------------------------------------

void SeqPianoRoll::clampView()
{
    viewSpan = juce::jlimit(1.0, juce::jmax(4.0, contentEnd() * 1.5), viewSpan);
    viewStart = juce::jlimit(-0.5 * viewSpan, juce::jmax(0.0, contentEnd() - 0.25 * viewSpan), viewStart);
    viewTop = juce::jlimit((float) (lowestNote() + visibleRows() - 1), (float) highestNote(), viewTop);
}

void SeqPianoRoll::updateScrollBars()
{
    const double end = juce::jmax(contentEnd(), viewStart + viewSpan);
    hBar.setRangeLimits(juce::jmin(0.0, viewStart), end, juce::dontSendNotification);
    hBar.setCurrentRange(viewStart, viewSpan, juce::dontSendNotification);
    const double rows = (double) (highestNote() - lowestNote() + 1);
    vBar.setRangeLimits(0.0, rows, juce::dontSendNotification);
    vBar.setCurrentRange((double) highestNote() - (double) viewTop, (double) visibleRows(), juce::dontSendNotification);
}

void SeqPianoRoll::scrollBarMoved(juce::ScrollBar* bar, double newRangeStart)
{
    if (bar == &hBar)
    {
        viewStart = newRangeStart;
        follow = false;
    }
    else
    {
        viewTop = (float) ((double) highestNote() - newRangeStart);
        followPitch = false;
    }
    clampView();
    repaint();
}

void SeqPianoRoll::setKeyframeEditing(bool editing)
{
    keyframeEditing = editing;
    setInterceptsMouseClicks(! editing, ! editing);
    if (editing)
    {
        follow = false;
        viewStart = 0.0;
        viewSpan = clip.lengthSteps;
    }
    clampView();
    updateScrollBars();
    repaint();
}

void SeqPianoRoll::timerCallback()
{
    if (! isShowing() || ! UiFrameRate::tick(frameTick))   // ECO mode: fewer frames
        return;
    syncFromProcessor(false);
    const double position = processor.getVisualSeqPosition();
    const bool moved = std::abs(position - playhead) > 1.0e-4;
    playhead = position;
    // Page by page: the view holds still while the playhead crosses it and turns to the next page once the
    // playhead runs past its right edge (or back before it, when the clip starts over)
    if (playhead >= 0.0 && follow && ! keyframeEditing && drag == Drag::none
        && (playhead < viewStart || playhead >= viewStart + viewSpan))
    {
        viewStart = pageStartFor(playhead);
        if (followPitch)
            centreRowsOn(viewStart, viewStart + viewSpan);
        clampView();
        updateScrollBars();
        repaint();
    }
    if (moved)
        repaint();
}

void SeqPianoRoll::resized()
{
    const auto l = layout();
    hBar.setBounds(l.hScroll.toNearestInt());
    vBar.setBounds(l.vScroll.toNearestInt());
    if (fresh)
        showClipStart();
    clampView();
    updateScrollBars();
}

// --- Painting ---------------------------------------------------------------------------------------------

void SeqPianoRoll::paint(juce::Graphics& g)
{
    const auto l = layout();
    SynthUi::drawOledScreen(g, getLocalBounds().toFloat(), 5.0f, SynthUi::emerald.withAlpha(0.45f));
    for (auto* bar : { &hBar, &vBar })
    {
        bar->setColour(juce::ScrollBar::thumbColourId, SynthUi::edgeBright);
        bar->setColour(juce::ScrollBar::trackColourId, SynthUi::displayBg);
    }
    paintNotes(g, l);
    paintRuler(g, l);
    paintKeys(g, l);
    paintVelocity(g, l);

    // The snap, in the corner over the keys
    g.setColour(SynthUi::oledControl.withAlpha(0.7f));
    g.fillRoundedRectangle(l.corner.reduced(1.0f), 2.0f);
    static const char* const snapNames[] { "FREE", "1/4", "1/2", "STEP", "BEAT", "BAR" };
    g.setColour(SynthUi::oledText);
    g.setFont(juce::FontOptions(9.5f).withStyle("Bold"));
    g.drawText(snapNames[(int) snap], l.corner, juce::Justification::centred, false);
}

void SeqPianoRoll::paintRuler(juce::Graphics& g, const Layout& l) const
{
    juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(l.ruler.toNearestInt());
    g.setColour(SynthUi::oledControl.withAlpha(0.45f));
    g.fillRect(l.ruler);
    g.setFont(juce::FontOptions(10.0f));

    const auto barLine = [&](double steps, int number)
    {
        const float x = xOf(steps);
        g.setColour(SynthUi::oledTextDim);
        g.fillRect(juce::Rectangle<float>(x, l.ruler.getY() + 4.0f, 1.0f, l.ruler.getHeight() - 4.0f));
        g.setColour(SynthUi::oledTextMuted);
        g.drawText(juce::String(number), juce::Rectangle<float>(x + 3.0f, l.ruler.getY(), 34.0f, l.ruler.getHeight()),
                   juce::Justification::centredLeft, false);
    };
    if (! clip.bars.empty())
    {
        for (size_t bar = 0; bar < clip.bars.size(); ++bar)
            if (clip.bars[bar].start >= viewStart - 40.0 && clip.bars[bar].start <= viewStart + viewSpan)
                barLine(clip.bars[bar].start, (int) bar + 1);
    }
    else
    {
        const double bar = stepsPerBar();
        const auto first = (int) std::floor(juce::jmax(0.0, viewStart) / bar);
        for (int i = first; (double) i * bar <= viewStart + viewSpan && i < 4096; ++i)
            barLine((double) i * bar, i + 1);
    }

    // The loop: a band from its start to its end (the clip's length), a handle at each end to drag
    const float start = xOf(clip.loopFrom());
    const float end = xOf(clip.lengthSteps);
    g.setColour(SynthUi::accent.withAlpha(0.22f));
    g.fillRect(juce::Rectangle<float>(start, l.ruler.getBottom() - 4.0f, juce::jmax(0.0f, end - start), 4.0f));
    juce::Path startHandle;
    startHandle.addTriangle(start, l.ruler.getY(), start + 9.0f, l.ruler.getY(), start, l.ruler.getBottom());
    g.setColour(SynthUi::accent.withAlpha(0.85f));
    g.fillPath(startHandle);
    juce::Path handle;
    handle.addTriangle(end - 6.0f, l.ruler.getY(), end + 6.0f, l.ruler.getY(), end, l.ruler.getBottom());
    g.setColour(SynthUi::accent);
    g.fillPath(handle);
    g.setColour(SynthUi::oledTextMuted);
    g.setFont(juce::FontOptions(9.5f).withStyle("Bold"));
    const auto length = clip.bars.empty() ? stepsText(clip.lengthSteps) + " STEPS" : juce::String((int) clip.bars.size()) + " BARS";
    const juce::Font font(juce::FontOptions(9.5f).withStyle("Bold"));
    const float width = juce::GlyphArrangement::getStringWidth(font, length) + 12.0f;
    const auto label = l.ruler.withLeft(l.ruler.getRight() - width).withTrimmedRight(8.0f);
    g.setColour(SynthUi::displayBg);
    g.fillRect(label.expanded(2.0f, 0.0f));
    g.setColour(SynthUi::oledTextMuted);
    g.drawText(length, label, juce::Justification::centredRight, false);
}

void SeqPianoRoll::paintKeys(juce::Graphics& g, const Layout& l) const
{
    juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(l.keys.toNearestInt());
    const float row = rowHeight();
    const int top = (int) std::ceil(viewTop) + 1;
    for (int note = top; note >= top - visibleRows() - 2; --note)
    {
        const auto key = juce::Rectangle<float>(l.keys.getX(), yOf(note), l.keys.getWidth(), row);
        const bool black = isBlackKey(note);
        g.setColour(juce::Colour(0xffd9dde4));
        g.fillRect(key);
        if (black)
        {
            g.setColour(juce::Colour(0xff15171d));
            g.fillRect(key.withWidth(key.getWidth() * 0.62f));
        }
        if (note == clip.rootNote)   // the key the clip is written from: a held key plays here
        {
            g.setColour(SynthUi::accent.withAlpha(0.55f));
            g.fillRect(key.withTrimmedLeft(key.getWidth() - 4.0f));
        }
        g.setColour(juce::Colour(0xff8a919c));
        g.fillRect(key.withTop(key.getBottom() - 0.6f));
        if (((note % 12) + 12) % 12 == 0)
        {
            g.setColour(juce::Colour(0xff2a2e36));
            g.setFont(juce::FontOptions(juce::jlimit(7.0f, 10.0f, row + 1.0f)).withStyle("Bold"));
            g.drawText(noteName(note), key.withTrimmedRight(5.0f), juce::Justification::centredRight, false);
        }
    }
    g.setColour(SynthUi::oledGrid);
    g.fillRect(juce::Rectangle<float>(l.keys.getRight() - 1.0f, l.keys.getY(), 1.0f, l.keys.getHeight()));
}

void SeqPianoRoll::paintNotes(juce::Graphics& g, const Layout& l) const
{
    juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(l.notes.toNearestInt());
    const float row = rowHeight();
    const int top = (int) std::ceil(viewTop) + 1;

    // Rows: the black keys' shaded, a line under every C
    for (int note = top; note >= top - visibleRows() - 2; --note)
    {
        const auto r = juce::Rectangle<float>(l.notes.getX(), yOf(note), l.notes.getWidth(), row);
        if (isBlackKey(note))
        {
            g.setColour(SynthUi::oledControl.withAlpha(0.35f));
            g.fillRect(r);
        }
        if (((note % 12) + 12) % 12 == 0)
        {
            g.setColour(SynthUi::oledGrid.withAlpha(0.9f));
            g.fillRect(r.withTop(r.getBottom() - 1.0f));
        }
    }

    // Steps, beats and bars
    const auto line = [&](double steps, juce::Colour colour)
    {
        g.setColour(colour);
        g.fillRect(juce::Rectangle<float>(xOf(steps), l.notes.getY(), 1.0f, l.notes.getHeight()));
    };
    const float stepWidth = l.notes.getWidth() / (float) viewSpan;
    const double from = juce::jmax(0.0, std::floor(viewStart)), to = viewStart + viewSpan;
    if (stepWidth >= 7.0f)
        for (double s = from; s <= to; s += 1.0)
            line(s, SynthUi::oledGrid.withAlpha(0.25f));
    if (! clip.bars.empty())
    {
        for (size_t bar = 0; bar < clip.bars.size(); ++bar)
        {
            const double start = clip.bars[bar].start;
            const double end = bar + 1 < clip.bars.size() ? clip.bars[bar + 1].start : clip.lengthSteps;
            if (end < viewStart || start > to)
                continue;
            const int beats = juce::jmax(1, clip.bars[bar].beats);
            for (int b = 1; b < beats; ++b)
                line(start + (end - start) * b / beats, SynthUi::oledGrid.withAlpha(0.55f));
            line(start, SynthUi::oledTextDim.withAlpha(0.8f));
        }
    }
    else
    {
        const double beat = stepsPerBeat(), bar = stepsPerBar();
        if (beat * stepWidth >= 5.0)
            for (double s = std::floor(from / beat) * beat; s <= to; s += beat)
                line(s, SynthUi::oledGrid.withAlpha(0.55f));
        for (double s = std::floor(from / bar) * bar; s <= to; s += bar)
            line(s, SynthUi::oledTextDim.withAlpha(0.8f));
    }

    // Past the clip's end: the next pass starts over, so the space is shaded
    const float end = xOf(clip.lengthSteps);
    if (end < l.notes.getRight())
    {
        g.setColour(juce::Colours::black.withAlpha(0.32f));
        g.fillRect(l.notes.withLeft(juce::jmax(l.notes.getX(), end)));
    }
    if (xOf(0.0) > l.notes.getX())
    {
        g.setColour(juce::Colours::black.withAlpha(0.32f));
        g.fillRect(l.notes.withRight(juce::jmin(l.notes.getRight(), xOf(0.0))));
    }
    // Before the loop's start: kept in the clip but not played, so lighter shading
    if (clip.loopFrom() > 0.0)
    {
        const float loopX = xOf(clip.loopFrom());
        g.setColour(juce::Colours::black.withAlpha(0.22f));
        g.fillRect(l.notes.withLeft(juce::jmax(l.notes.getX(), xOf(0.0))).withRight(juce::jmin(l.notes.getRight(), loopX)));
        line(clip.loopFrom(), SynthUi::accent.withAlpha(0.8f));
    }
    line(clip.lengthSteps, SynthUi::accent.withAlpha(0.8f));

    // Notes: the key held, a thin tail while a pedal (ring) or a slide carries it on
    for (size_t i = 0; i < clip.notes.size(); ++i)
    {
        const auto& n = clip.notes[i];
        if (n.start > to || n.start + n.length + n.ring + 1.0 < viewStart)
            continue;
        const auto body = noteBounds(n);
        if (body.getBottom() < l.notes.getY() || body.getY() > l.notes.getBottom())
            continue;
        const bool isSelected = i < selected.size() && selected[i];
        const bool sounding = playhead >= 0.0 && playhead >= n.start && playhead < n.start + n.length + n.ring;
        // Outside the loop (before its start, from its end on) a note is kept but does not play: drawn faint
        const bool outside = n.start < clip.loopFrom() || n.start >= clip.lengthSteps;
        const auto colour = (sounding ? SynthUi::accent : (isSelected ? SynthUi::amber : SynthUi::emerald))
                                .withMultipliedAlpha(outside && ! isSelected ? 0.45f : 1.0f);
        const float tail = n.ring > 0.0 ? xOf(n.start + n.length + n.ring) : (n.slide ? xOf(n.start + n.length + 0.5) : 0.0f);
        if (tail > body.getRight() + 1.0f)
        {
            g.setColour((n.slide ? SynthUi::azure : colour).withAlpha(0.45f));
            g.fillRect(juce::Rectangle<float>(body.getRight(), body.getCentreY() - 0.5f, tail - body.getRight(), 1.2f));
        }
        g.setColour(colour.withAlpha(sounding || isSelected ? 0.95f : 0.38f + 0.55f * n.velocity));
        g.fillRoundedRectangle(body, juce::jmin(2.0f, body.getHeight() * 0.4f));
        g.setColour(colour.brighter(0.45f).withAlpha(isSelected ? 1.0f : 0.7f));
        g.drawRoundedRectangle(body, juce::jmin(2.0f, body.getHeight() * 0.4f), isSelected ? 1.4f : 0.8f);
        if (n.accent)
        {
            g.setColour(SynthUi::coral);
            g.fillRect(body.withWidth(juce::jmin(4.0f, body.getWidth())));
        }
    }

    if (playhead >= 0.0)
    {
        g.setColour(SynthUi::accent.withAlpha(0.9f));
        g.fillRect(juce::Rectangle<float>(xOf(playhead) - 0.75f, l.notes.getY(), 1.5f, l.notes.getHeight()));
    }
    if (! selectionBox.isEmpty())
    {
        g.setColour(SynthUi::amber.withAlpha(0.15f));
        g.fillRect(selectionBox);
        g.setColour(SynthUi::amber.withAlpha(0.8f));
        g.drawRect(selectionBox, 1.0f);
    }
    if (clip.notes.empty())
    {
        g.setColour(SynthUi::oledTextMuted);
        g.setFont(juce::FontOptions(11.0f).withStyle("Bold"));
        g.drawText("CLICK TO PLACE NOTES, CMD-DRAG TO DRAW", l.notes, juce::Justification::centred, false);
    }
}

void SeqPianoRoll::paintVelocity(juce::Graphics& g, const Layout& l) const
{
    g.setColour(SynthUi::oledTextDim);
    g.setFont(juce::FontOptions(10.0f).withStyle("Bold"));
    g.drawText("VEL", l.velocityLabel.withTrimmedRight(6.0f), juce::Justification::centredRight, false);

    juce::Graphics::ScopedSaveState state(g);
    g.reduceClipRegion(l.velocity.toNearestInt());
    g.setColour(SynthUi::oledControl.withAlpha(0.35f));
    g.fillRect(l.velocity);
    const auto lane = l.velocity.reduced(0.0f, 3.0f);
    for (size_t i = 0; i < clip.notes.size(); ++i)
    {
        const auto& n = clip.notes[i];
        const float x = xOf(n.start);
        if (x < l.velocity.getX() - 4.0f || x > l.velocity.getRight() + 4.0f)
            continue;
        const bool isSelected = i < selected.size() && selected[i];
        const float h = juce::jmax(1.5f, n.velocity * lane.getHeight());
        g.setColour((isSelected ? SynthUi::amber : SynthUi::emerald).withAlpha(isSelected ? 0.95f : 0.6f));
        g.fillRect(juce::Rectangle<float>(x, lane.getBottom() - h, 2.0f, h));
        g.fillEllipse(juce::Rectangle<float>(x - 2.0f, lane.getBottom() - h - 2.0f, 5.0f, 5.0f));
    }
}

// --- Mouse and keys ---------------------------------------------------------------------------------------

void SeqPianoRoll::showSnapMenu()
{
    juce::PopupMenu menu;
    static const char* const names[] { "Free", "1/4 step", "1/2 step", "Step", "Beat", "Bar" };
    for (int i = 0; i < 6; ++i)
        menu.addItem(i + 1, names[i], true, (int) snap == i);
    menu.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this), [safe = juce::Component::SafePointer<SeqPianoRoll>(this)](int chosen)
    {
        if (safe != nullptr && chosen > 0)
        {
            safe->snap = (Snap) (chosen - 1);
            safe->repaint();
        }
    });
}

void SeqPianoRoll::mouseDown(const juce::MouseEvent& event)
{
    grabKeyboardFocus();
    const auto l = layout();
    const auto pos = event.position;
    dragFrom = pos;
    dragChanged = false;
    dragOriginal = clip;
    dragOriginalSelection = selected;
    dragViewStart = viewStart;
    dragViewTop = viewTop;
    dragStartSteps = stepsAt(pos.x);
    dragNote = -1;

    if (l.corner.contains(pos))
    {
        showSnapMenu();
        return;
    }
    const bool onLengthHandle = overLengthHandle(pos);
    const bool onLoopStartHandle = overLoopStartHandle(pos);
    if (onLengthHandle || onLoopStartHandle || l.ruler.contains(pos))
    {
        drag = onLengthHandle ? Drag::length : (onLoopStartHandle ? Drag::loopStart : Drag::pan);
        return;
    }
    if (l.velocity.contains(pos))
    {
        // The stem nearest the pointer (a selected one first)
        float best = 8.0f;
        for (size_t i = 0; i < clip.notes.size(); ++i)
        {
            const float distance = std::abs(xOf(clip.notes[i].start) - pos.x) - (selected[i] ? 1.0f : 0.0f);
            if (distance < best)
            {
                best = distance;
                dragNote = (int) i;
            }
        }
        if (dragNote >= 0)
        {
            drag = Drag::velocity;
            mouseDrag(event);
        }
        return;
    }
    if (! l.notes.contains(pos))
        return;

    bool onEnd = false;
    const int hit = noteIndexAt(pos, onEnd);
    if (event.mods.isPopupMenu() || event.mods.isAltDown())
    {
        // Right-click or Alt-click removes the note under the pointer
        if (hit >= 0)
        {
            clip.notes.erase(clip.notes.begin() + hit);
            selected.erase(selected.begin() + hit);
            publish(true);
        }
        return;
    }
    if (hit >= 0)
    {
        if (event.mods.isShiftDown())
            selected[(size_t) hit] = ! selected[(size_t) hit];
        else if (! selected[(size_t) hit])
        {
            std::fill(selected.begin(), selected.end(), false);
            selected[(size_t) hit] = true;
        }
        dragOriginalSelection = selected;
        dragNote = hit;
        drag = onEnd ? Drag::resize : Drag::move;
        repaint();
        return;
    }
    // Empty space: dragging selects the notes it covers (Shift adds them to the selection); a click without a
    // drag places a note there on release. Cmd-drag (Ctrl on Windows) draws a note, longer to the right.
    if (! event.mods.isCommandDown())
    {
        if (! event.mods.isShiftDown())
        {
            std::fill(selected.begin(), selected.end(), false);
            dragOriginalSelection = selected;
            repaint();
        }
        drag = Drag::select;
        clickMayPlace = ! event.mods.isShiftDown();
        return;
    }
    placeNoteAt(pos);
}

void SeqPianoRoll::placeNoteAt(juce::Point<float> pos)
{
    std::fill(selected.begin(), selected.end(), false);
    const int pitch = juce::jlimit(SeqClip::minPitch, SeqClip::maxPitch, noteAt(pos.y) - clip.rootNote);
    const double start = juce::jlimit(0.0, juce::jmax(0.0, clip.lengthSteps - shortestNote), snapDown(juce::jmax(0.0, stepsAt(pos.x))));
    if ((int) clip.notes.size() >= SeqClip::maxNotes || start >= clip.lengthSteps)
        return;
    clip.notes.push_back({ start, juce::jmax(snapSteps() > 0.0 ? snapSteps() : shortestNote, lastLength), 0.0, pitch, 0.8f });
    selected.push_back(true);
    publish(false);
    for (size_t i = 0; i < selected.size(); ++i)
        if (selected[i])
            dragNote = (int) i;
    dragOriginal = clip;
    dragOriginalSelection = selected;
    drag = Drag::draw;
    dragChanged = true;
}

void SeqPianoRoll::mouseDrag(const juce::MouseEvent& event)
{
    const auto l = layout();
    const auto pos = event.position;
    const double unit = snapSteps();
    const double minLength = unit > 0.0 ? unit : shortestNote;
    switch (drag)
    {
        case Drag::draw:
        {
            auto& n = clip.notes[(size_t) dragNote];
            const double end = unit > 0.0 ? std::ceil(stepsAt(pos.x) / unit - 1.0e-6) * unit : stepsAt(pos.x);
            n.length = juce::jlimit(minLength, SeqClip::maxLengthSteps, end - n.start);
            lastLength = n.length;
            break;
        }
        case Drag::move:
        {
            // The selection moves together: by whole snaps in time, by rows in pitch, and stays in the clip
            double delta = stepsAt(pos.x) - dragStartSteps;
            delta = unit > 0.0 ? std::round(delta / unit) * unit : delta;
            int rows = juce::roundToInt((dragFrom.y - pos.y) / rowHeight());
            double earliest = 1.0e9, latest = -1.0e9;
            int lowest = 1000, highest = -1000;
            for (size_t i = 0; i < dragOriginal.notes.size(); ++i)
                if (dragOriginalSelection[i])
                {
                    const auto& n = dragOriginal.notes[i];
                    earliest = juce::jmin(earliest, n.start);
                    latest = juce::jmax(latest, n.start);
                    lowest = juce::jmin(lowest, n.pitch);
                    highest = juce::jmax(highest, n.pitch);
                }
            delta = juce::jlimit(-earliest, SeqClip::maxLengthSteps - shortestNote - latest, delta);   // past the loop too
            rows = juce::jlimit(SeqClip::minPitch - lowest, SeqClip::maxPitch - highest, rows);
            clip = dragOriginal;
            selected = dragOriginalSelection;
            for (size_t i = 0; i < clip.notes.size(); ++i)
                if (selected[i])
                {
                    clip.notes[i].start = juce::jmax(0.0, clip.notes[i].start + delta);
                    clip.notes[i].pitch += rows;
                }
            break;
        }
        case Drag::resize:
        {
            double delta = stepsAt(pos.x) - dragStartSteps;
            delta = unit > 0.0 ? std::round(delta / unit) * unit : delta;
            clip = dragOriginal;
            selected = dragOriginalSelection;
            for (size_t i = 0; i < clip.notes.size(); ++i)
                if (selected[i])
                {
                    clip.notes[i].length = juce::jlimit(minLength, SeqClip::maxLengthSteps, clip.notes[i].length + delta);
                    if ((int) i == dragNote)
                        lastLength = clip.notes[i].length;
                }
            break;
        }
        case Drag::select:
        {
            if (clickMayPlace && pos.getDistanceFrom(dragFrom) < 4.0f)
                return;   // not yet a drag: still a click that places a note
            clickMayPlace = false;
            selectionBox = juce::Rectangle<float>(dragFrom, pos).getIntersection(l.notes);
            for (size_t i = 0; i < clip.notes.size(); ++i)
                selected[i] = dragOriginalSelection[i] || noteBounds(clip.notes[i]).intersects(selectionBox);
            repaint();
            return;
        }
        case Drag::velocity:
        {
            const auto lane = l.velocity.reduced(0.0f, 3.0f);
            const float value = juce::jlimit(0.0f, 1.0f, (lane.getBottom() - pos.y) / juce::jmax(1.0f, lane.getHeight()));
            const bool group = selected[(size_t) dragNote];
            for (size_t i = 0; i < clip.notes.size(); ++i)
                if ((int) i == dragNote || (group && selected[i]))
                    clip.notes[i].velocity = value;
            break;
        }
        case Drag::length:
        {
            // The loop's end: notes past it stay in the clip and in view, they just do not play
            const double length = juce::jlimit(juce::jmax(1.0, minLength), SeqClip::maxLengthSteps, snapHandle(stepsAt(pos.x)));
            clip = dragOriginal;
            selected = dragOriginalSelection;
            clip.lengthSteps = length;
            clip.loopStart = clip.loopFrom();   // the loop keeps at least a quarter step
            break;
        }
        case Drag::loopStart:
        {
            // From the clip's start up to a quarter step before its end, on the lines the roll shows
            const double start = juce::jlimit(0.0, juce::jmax(0.0, clip.lengthSteps - 0.25), snapHandle(stepsAt(pos.x)));
            if (start == clip.loopStart)
                return;
            clip.loopStart = start;
            break;
        }
        case Drag::pan:
        {
            viewStart = dragViewStart - (double) ((pos.x - dragFrom.x) / juce::jmax(1.0f, l.notes.getWidth())) * viewSpan;
            follow = false;
            clampView();
            updateScrollBars();
            repaint();
            return;
        }
        case Drag::none:
            return;
    }
    dragChanged = true;
    publish(false);
}

void SeqPianoRoll::mouseUp(const juce::MouseEvent&)
{
    // A click on empty space that never became a drag: a note of the last length there
    if (drag == Drag::select && clickMayPlace)
    {
        clickMayPlace = false;
        placeNoteAt(dragFrom);
    }
    if (dragChanged && drag != Drag::select && drag != Drag::pan)
        publish(true);
    drag = Drag::none;
    dragChanged = false;
    selectionBox = {};
    repaint();
}

void SeqPianoRoll::mouseMove(const juce::MouseEvent& event)
{
    const auto l = layout();
    const auto pos = event.position;
    bool onEnd = false;
    const int hit = l.notes.contains(pos) ? noteIndexAt(pos, onEnd) : -1;
    const bool overLength = overLengthHandle(pos);
    const bool overLoopStart = overLoopStartHandle(pos);
    setMouseCursor(overLength || overLoopStart || onEnd ? juce::MouseCursor::LeftRightResizeCursor
                                                        : juce::MouseCursor::NormalCursor);

    if (hit >= 0)
    {
        const auto& n = clip.notes[(size_t) hit];
        hoverText = noteName(clip.rootNote + n.pitch) + "  //  step " + stepsText(n.start + 1.0) + ", " + stepsText(n.length)
                  + " long, velocity " + juce::String(n.velocity, 2) + (n.accent ? ", accent" : "") + (n.slide ? ", slide" : "")
                  + ". Drag to move, drag the end to stretch, Alt-click to remove. A = accent, S = slide.";
    }
    else if (overLength)
        hoverText = "Loop end  //  Drag to set the clip's length: the loop ends here and starts over. Notes past it are kept but not played.";
    else if (overLoopStart)
        hoverText = "Loop start  //  Drag to set where the loop starts over from; it lands on bar and beat lines and note starts. Notes before it are kept but not played.";
    else if (l.ruler.contains(pos))
        hoverText = "Bars  //  Drag to scroll through the clip. Double-click: follow the playhead again.";
    else if (l.corner.contains(pos))
        hoverText = "Snap  //  The grid notes are drawn, moved and stretched to.";
    else if (l.velocity.contains(pos))
        hoverText = "Velocity  //  Drag a note's stem up or down (the whole selection when it is selected).";
    else if (l.notes.contains(pos))
        hoverText = "Notes  //  Click to place a note, drag to select notes (Shift adds), Cmd-drag to draw one; drag a selected note to move them all. Wheel: notes up and down, Shift-wheel: time, "
                    "Cmd-wheel: zoom. Delete removes, arrows move, Cmd+D duplicates. The highlighted key plays from the key you hold.";
    else
        hoverText = {};
}

void SeqPianoRoll::mouseDoubleClick(const juce::MouseEvent& event)
{
    if (layout().ruler.contains(event.position))
    {
        follow = true;
        followPitch = true;
        repaint();
    }
}

void SeqPianoRoll::mouseWheelMove(const juce::MouseEvent& event, const juce::MouseWheelDetails& wheel)
{
    const auto l = layout();
    const float sideways = std::abs(wheel.deltaX) > std::abs(wheel.deltaY) ? wheel.deltaX
                         : (event.mods.isShiftDown() ? wheel.deltaY : 0.0f);
    if (event.mods.isCommandDown() || event.mods.isCtrlDown())
    {
        const double anchor = stepsAt(event.position.x);
        const double span = viewSpan * std::pow(2.0, -(double) wheel.deltaY * 2.0);
        viewStart = anchor - (anchor - viewStart) * span / viewSpan;
        viewSpan = span;   // zooming keeps the page turning; only scrolling stops it
    }
    else if (sideways != 0.0f)
    {
        viewStart -= (double) sideways * viewSpan * 0.5;
        follow = false;
    }
    else
    {
        viewTop += wheel.deltaY * 24.0f;
        followPitch = false;
    }
    juce::ignoreUnused(l);
    clampView();
    updateScrollBars();
    repaint();
}

void SeqPianoRoll::mouseMagnify(const juce::MouseEvent& event, float scaleFactor)
{
    const double anchor = stepsAt(event.position.x);
    const double span = viewSpan / juce::jlimit(0.25, 4.0, (double) scaleFactor);
    viewStart = anchor - (anchor - viewStart) * span / viewSpan;
    viewSpan = span;
    clampView();
    updateScrollBars();
    repaint();
}

bool SeqPianoRoll::keyPressed(const juce::KeyPress& key)
{
    const bool any = std::find(selected.begin(), selected.end(), true) != selected.end();
    const auto code = key.getKeyCode();
    const auto mods = key.getModifiers();
    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
    {
        if (any)
            deleteSelected();
        return true;
    }
    if (mods.isCommandDown() && (code == 'A' || code == 'a'))
    {
        std::fill(selected.begin(), selected.end(), true);
        repaint();
        return true;
    }
    if (code == juce::KeyPress::escapeKey)
    {
        std::fill(selected.begin(), selected.end(), false);
        repaint();
        return true;
    }
    if (! any)
        return false;

    if (mods.isCommandDown() && (code == 'D' || code == 'd'))
    {
        // Duplicate: the selection again, right after itself
        double from = 1.0e9, to = -1.0e9;
        for (size_t i = 0; i < clip.notes.size(); ++i)
            if (selected[i])
            {
                from = juce::jmin(from, clip.notes[i].start);
                to = juce::jmax(to, clip.notes[i].start + clip.notes[i].length);
            }
        const double shift = snapSteps() > 0.0 ? std::ceil((to - from) / snapSteps() - 1.0e-9) * snapSteps() : to - from;
        const auto count = clip.notes.size();
        for (size_t i = 0; i < count; ++i)
            if (selected[i] && clip.notes[i].start + shift < clip.lengthSteps && (int) clip.notes.size() < SeqClip::maxNotes)
            {
                auto copy = clip.notes[i];
                copy.start += shift;
                clip.notes.push_back(copy);
                selected.push_back(true);
                selected[i] = false;
            }
        publish(true);
        return true;
    }
    int rows = 0;
    double steps = 0.0;
    if (code == juce::KeyPress::upKey)    rows = mods.isShiftDown() ? 12 : 1;
    if (code == juce::KeyPress::downKey)  rows = mods.isShiftDown() ? -12 : -1;
    if (code == juce::KeyPress::leftKey)  steps = -(snapSteps() > 0.0 ? snapSteps() : 1.0);
    if (code == juce::KeyPress::rightKey) steps = snapSteps() > 0.0 ? snapSteps() : 1.0;
    const bool accentKey = code == 'A' || code == 'a';
    const bool slideKey = code == 'S' || code == 's';
    if (rows == 0 && steps == 0.0 && ! accentKey && ! slideKey)
        return false;
    for (size_t i = 0; i < clip.notes.size(); ++i)
        if (selected[i])
        {
            auto& n = clip.notes[i];
            n.pitch = juce::jlimit(SeqClip::minPitch, SeqClip::maxPitch, n.pitch + rows);
            n.start = juce::jlimit(0.0, SeqClip::maxLengthSteps - shortestNote, n.start + steps);
            if (accentKey) n.accent = ! n.accent;
            if (slideKey)  n.slide = ! n.slide;
        }
    publish(true);
    return true;
}

juce::String SeqPianoRoll::getTooltip()
{
    return hoverText;
}
