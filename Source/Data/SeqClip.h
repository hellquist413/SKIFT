#pragma once

#include <JuceHeader.h>
#include <algorithm>
#include <cmath>
#include <vector>
#include "ArpSeqPresets.h"
#include "NumberText.h"
#include "SeqScores.h"

// The pattern sequencer's notes: a clip of any length with any number of notes at once, timed in SEQ steps
// (so the division, MULTIPLY, SYNC, RATE, swing and meter keep their meaning). A 16-step pattern is a clip
// whose notes sit on whole steps, one at a time ("mono": a new note cuts the one before, as the steps always
// did); a written-out piece is a clip of its own kind. Clips are values: an edit makes a new one.
//
// A clip travels in presets and sessions as text, in the value of a PARAM element whose id is not a
// parameter ("SEQ_CLIP"); builds that do not know it skip it. The text:
//   SEQCLIP1 L=16 M=1 P=0 R=48 B=0:4 N=0:1:0:0:0.8:0 N=1:...
//   L length in steps; M mono; P piece; R the note PLAY plays from (a piece's written key);
//   S where the loop starts, in steps (only when not 0; older builds then fall back to the step pattern);
//   B a bar's start in steps and its beats (for the piano roll); N a note:
//   start : length : ring (steps it rings on after its length) : pitch (semitones from the held key) :
//   velocity : flags (1 accent, 2 slide)
namespace SeqClip
{
inline constexpr const char* stateId = "SEQ_CLIP";
inline constexpr int maxNotes = 2048;
inline constexpr double maxLengthSteps = 4096.0;
inline constexpr int minPitch = -48, maxPitch = 48;
inline constexpr int maxBars = 1024;
inline constexpr int maxTextLength = 200000;

struct Note
{
    double start { 0.0 }, length { 1.0 };   // steps
    double ring { 0.0 };                     // steps it rings on after its length, as on a held pedal
    int pitch { 0 };                         // semitones from the held key
    float velocity { 0.8f };
    bool accent { false }, slide { false };

    bool operator== (const Note& o) const noexcept
    {
        return start == o.start && length == o.length && ring == o.ring && pitch == o.pitch
            && velocity == o.velocity && accent == o.accent && slide == o.slide;
    }
};

struct Bar { double start { 0.0 }; int beats { 4 }; };

struct Clip
{
    double lengthSteps { 16.0 };
    bool mono { true };            // one line on whole steps, a new note cuts the one before (the 16-step model)
    bool piece { false };          // a written-out piece: velocities as written, a held key picks the key
    int rootNote { 48 };           // PLAY plays from this note; a piece is written in this key
    double loopStart { 0.0 };      // steps (between steps too): SEQ loops from here to the clip's end (the length)
    std::vector<Bar> bars;         // for the piano roll; none = drawn from the step grid
    std::vector<Note> notes;       // by start, then pitch

    bool operator== (const Clip& o) const noexcept
    {
        return lengthSteps == o.lengthSteps && mono == o.mono && piece == o.piece && rootNote == o.rootNote
            && loopStart == o.loopStart && notes == o.notes && bars.size() == o.bars.size()
            && std::equal(bars.begin(), bars.end(), o.bars.begin(),
                          [](const Bar& a, const Bar& b) { return a.start == b.start && a.beats == b.beats; });
    }
    bool operator!= (const Clip& o) const noexcept { return ! (*this == o); }

    void sortNotes()
    {
        std::stable_sort(notes.begin(), notes.end(), [](const Note& a, const Note& b)
        {
            return a.start != b.start ? a.start < b.start : a.pitch < b.pitch;
        });
    }

    // Number of whole steps the clock counts through (a clip of 4.5 steps plays 5)
    int stepCount() const noexcept { return juce::jlimit(1, (int) maxLengthSteps, (int) std::ceil(lengthSteps - 1.0e-9)); }
    // Where the loop starts, always at least a quarter step before its end
    double loopFrom() const noexcept { return juce::jlimit(0.0, juce::jmax(0.0, lengthSteps - 0.25), loopStart); }
    // Steps the clock counts through in one pass of the loop (a pass of 2.5 steps counts 3, the last one partly empty)
    int loopSteps() const noexcept { return juce::jmax(1, (int) std::ceil(lengthSteps - loopFrom() - 1.0e-9)); }
};

// --- Text ------------------------------------------------------------------------------------------------

// Shortest text that reads back to the same double
inline juce::String number(double value)
{
    return juce::String(NumberText::shortest(value));
}

inline juce::String toText(const Clip& clip)
{
    juce::String text;
    text.preallocateBytes(64 + clip.notes.size() * 32);
    text << "SEQCLIP1 L=" << number(clip.lengthSteps) << " M=" << (clip.mono ? 1 : 0) << " P=" << (clip.piece ? 1 : 0)
         << " R=" << clip.rootNote;
    if (clip.loopStart > 0.0)
        text << " S=" << number(clip.loopStart);   // only when set: a clip without it reads in older builds
    for (const auto& bar : clip.bars)
        text << " B=" << number(bar.start) << ":" << bar.beats;
    for (const auto& n : clip.notes)
        text << " N=" << number(n.start) << ":" << number(n.length) << ":" << number(n.ring) << ":" << n.pitch << ":"
             << number((double) n.velocity) << ":" << ((n.accent ? 1 : 0) | (n.slide ? 2 : 0));
    return text;
}

// Strict number reading: the whole field, finite, nothing else
inline bool readNumber(const juce::String& field, double& value)
{
    const auto utf8 = field.toStdString();
    if (utf8.empty() || utf8.size() > 40)
        return false;
    return NumberText::read(utf8.data(), utf8.data() + utf8.size(), value);
}

inline bool readInt(const juce::String& field, int low, int high, int& value)
{
    double d = 0.0;
    if (! readNumber(field, d) || d != std::floor(d) || d < low || d > high)
        return false;
    value = (int) d;
    return true;
}

// Reads a clip from text; false (and the clip untouched) when anything is out of place or out of range
inline bool fromText(const juce::String& text, Clip& out)
{
    if (text.length() > maxTextLength)
        return false;
    const auto tokens = juce::StringArray::fromTokens(text, " ", "");
    if (tokens.isEmpty() || tokens[0] != "SEQCLIP1" || tokens.size() > maxNotes + maxBars + 8)
        return false;

    Clip clip;
    clip.notes.clear();
    bool hasLength = false, hasMono = false, hasPiece = false, hasRoot = false, hasLoopStart = false;
    for (int i = 1; i < tokens.size(); ++i)
    {
        const auto& token = tokens[i];
        if (token.length() < 3 || token[1] != '=')
            return false;
        const auto body = token.substring(2);
        int flag = 0;
        switch (token[0])
        {
            case 'L':
                if (hasLength || ! readNumber(body, clip.lengthSteps) || clip.lengthSteps < 0.25 || clip.lengthSteps > maxLengthSteps)
                    return false;
                hasLength = true;
                break;
            case 'M':
                if (hasMono || ! readInt(body, 0, 1, flag)) return false;
                clip.mono = flag == 1; hasMono = true;
                break;
            case 'P':
                if (hasPiece || ! readInt(body, 0, 1, flag)) return false;
                clip.piece = flag == 1; hasPiece = true;
                break;
            case 'R':
                if (hasRoot || ! readInt(body, 0, 127, clip.rootNote)) return false;
                hasRoot = true;
                break;
            case 'S':
                if (hasLoopStart || ! readNumber(body, clip.loopStart) || clip.loopStart <= 0.0 || clip.loopStart >= maxLengthSteps)
                    return false;
                hasLoopStart = true;
                break;
            case 'B':
            {
                const auto fields = juce::StringArray::fromTokens(body, ":", "");
                Bar bar;
                if (fields.size() != 2 || (int) clip.bars.size() >= maxBars || ! readNumber(fields[0], bar.start)
                    || ! readInt(fields[1], 1, 32, bar.beats) || bar.start < 0.0 || bar.start > maxLengthSteps)
                    return false;
                clip.bars.push_back(bar);
                break;
            }
            case 'N':
            {
                const auto fields = juce::StringArray::fromTokens(body, ":", "");
                Note n;
                double velocity = 0.0;
                if (fields.size() != 6 || (int) clip.notes.size() >= maxNotes
                    || ! readNumber(fields[0], n.start) || ! readNumber(fields[1], n.length) || ! readNumber(fields[2], n.ring)
                    || ! readInt(fields[3], minPitch, maxPitch, n.pitch) || ! readNumber(fields[4], velocity)
                    || ! readInt(fields[5], 0, 3, flag))
                    return false;
                if (n.start < 0.0 || n.start >= maxLengthSteps || n.length <= 0.0 || n.length > maxLengthSteps
                    || n.ring < 0.0 || n.ring > maxLengthSteps || velocity < 0.0 || velocity > 1.0)
                    return false;
                n.velocity = (float) velocity;
                n.accent = (flag & 1) != 0;
                n.slide = (flag & 2) != 0;
                clip.notes.push_back(n);
                break;
            }
            default:
                return false;
        }
    }
    if (! hasLength || ! hasMono || ! hasPiece || ! hasRoot)
        return false;
    if (clip.loopStart > clip.lengthSteps - 0.25)
        return false;   // the loop keeps at least a quarter step
    // Notes may start past the loop's end (the clip's length): they are kept and shown, not played. Older
    // builds refuse such a clip and play the step pattern instead.
    clip.sortNotes();
    out = std::move(clip);
    return true;
}

// --- Conversions -----------------------------------------------------------------------------------------

// The 16-step pattern as the sequencer's parameters hold it: `value(id)` reads ARPSEQ_STEPS, ARPSEQ_NOTE_n,
// ARPSEQ_LEN_n, ARPSEQ_VEL_n, ARPSEQ_ACC_n and ARPSEQ_SLIDE_n. Rests (LEN below 0.01) are left out.
template <typename ValueFn>
Clip fromStepParameters(ValueFn&& value)
{
    Clip clip;
    const int steps = juce::jlimit(1, 16, (int) value("ARPSEQ_STEPS", 16.0f));
    clip.lengthSteps = steps;
    for (int step = 0; step < steps; ++step)
    {
        const auto n = juce::String(step);
        const float length = value("ARPSEQ_LEN_" + n, 1.0f);
        if (length < 0.01f)
            continue;
        Note note;
        note.start = step;
        note.length = length;
        note.pitch = juce::roundToInt(value("ARPSEQ_NOTE_" + n, 0.0f));
        note.velocity = value("ARPSEQ_VEL_" + n, 0.8f);
        note.accent = value("ARPSEQ_ACC_" + n, 0.0f) > 0.5f;
        note.slide = value("ARPSEQ_SLIDE_" + n, 0.0f) > 0.5f;
        clip.notes.push_back(note);
    }
    return clip;
}

inline Clip fromSeqPreset(const ArpSeqPresets::SeqPreset& preset)
{
    Clip clip;
    clip.lengthSteps = juce::jlimit(1, 16, preset.steps);
    for (int step = 0; step < (int) clip.lengthSteps; ++step)
    {
        if (preset.lengths[(size_t) step] < 0.01f)
            continue;
        Note note;
        note.start = step;
        note.length = preset.lengths[(size_t) step];
        note.pitch = preset.notes[(size_t) step];
        note.velocity = preset.velocity[(size_t) step];
        note.accent = preset.accent[(size_t) step] > 0.5f;
        note.slide = preset.slide[(size_t) step] > 0.5f;
        clip.notes.push_back(note);
    }
    return clip;
}

// A written-out piece, its quarter notes turned into steps of `stepQuarters` (the division it plays at)
inline Clip fromScore(const SeqScores::Score& score, double stepQuarters)
{
    Clip clip;
    const double perStep = 1.0 / juce::jmax(1.0e-6, stepQuarters);
    clip.mono = false;
    clip.piece = true;
    clip.rootNote = score.referenceNote;
    clip.lengthSteps = juce::jlimit(1.0, maxLengthSteps, score.lengthQuarters * perStep);
    for (size_t bar = 0; bar < score.barStarts.size() && (int) bar < maxBars; ++bar)
        clip.bars.push_back({ score.barStarts[bar] * perStep, bar < score.barBeats.size() ? score.barBeats[bar] : 4 });
    for (const auto& written : score.notes)
    {
        if ((int) clip.notes.size() >= maxNotes)
            break;
        Note note;
        note.start = written.start * perStep;
        note.length = juce::jmax(1.0e-3, written.held * perStep);
        note.ring = juce::jmax(0.0, (written.length - written.held) * perStep);
        note.pitch = juce::jlimit(minPitch, maxPitch, written.note - score.referenceNote);
        note.velocity = written.velocity;
        if (note.start < clip.lengthSteps)
            clip.notes.push_back(note);
    }
    clip.sortNotes();
    return clip;
}
} // namespace SeqClip
