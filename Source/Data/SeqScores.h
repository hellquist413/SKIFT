#pragma once

#include <JuceHeader.h>
#include "SeqScoresBallade.h"
#include <algorithm>
#include <cmath>
#include <vector>

// Written-out pieces the pattern sequencer can load into its clip (SeqClip::fromScore). Each voice is text,
// timed in eighth notes:
//   Db4:3       a note (letter, # or b, octave; C4 is MIDI 60) taking 3 eighths
//   Db2:1~6     taking 1 eighth in its voice but ringing for 6 (held by the pedal)
//   Db5+F5:2    notes struck together
//   r:2         a rest        @0.6   the velocity from here on        |   a bar line, checked
// A duration left out repeats the one before. `tempo` stretches each bar by its factor (rubato), the
// notes ringing over into it included. A piece taken from an existing edition comes as timed note data
// instead (see its own header for where it is from). Entries are only ever appended: ARPSEQ_SCORE stores
// the position.
namespace SeqScores
{
struct Note
{
    double start { 0.0 }, length { 0.0 };   // quarter notes; length is how long it rings, the pedal included
    int note { 60 };
    float velocity { 0.6f };
    double held { 0.0 };                     // how long the key is down, as written
};

struct Score
{
    juce::String name;
    int referenceNote { 60 };       // the key it is written in: a held key picks the key, in the nearest register
    double lengthQuarters { 0.0 };  // one pass; it then starts again
    std::vector<Note> notes;        // by start
    std::vector<double> barStarts;  // quarter notes, for the piano roll's bar lines
    std::vector<int> barBeats;      // beats in each bar, for its beat lines
    int lowestNote { 60 }, highestNote { 72 };
    juce::String error;             // empty when the text parsed and every bar adds up
};

struct Source
{
    const char* name;
    int referenceNote;
    int barEighths;
    int beatsPerBar;                // for the piano roll's beat lines (12/8 counts 4)
    std::vector<float> tempo;
    std::vector<const char*> voices;
};

// MIDI note of a name such as "Db4", "F#3" or "Cb6", -1 if it is not one
inline int parsePitch(const juce::String& text)
{
    static constexpr int letters[] { 9, 11, 0, 2, 4, 5, 7 };   // A B C D E F G
    if (text.length() < 2 || text[0] < 'A' || text[0] > 'G')
        return -1;
    int pitch = letters[text[0] - 'A'];
    int at = 1;
    if (text[at] == '#')      { ++pitch; ++at; }
    else if (text[at] == 'b') { --pitch; ++at; }
    const auto octave = text.substring(at);
    if (octave.isEmpty() || ! octave.containsOnly("-0123456789"))
        return -1;
    const int note = pitch + 12 * (octave.getIntValue() + 1);
    return juce::isPositiveAndBelow(note, 128) ? note : -1;
}

inline Score parse(const Source& source)
{
    Score score;
    score.name = source.name;
    score.referenceNote = source.referenceNote;
    const double bar = (double) source.barEighths;

    // Written eighths -> played quarters, through the per-bar tempo factors
    std::vector<double> barStart { 0.0 };
    const auto factor = [&source](size_t index) { return index < source.tempo.size() ? (double) source.tempo[index] : 1.0; };
    const auto played = [&](double eighths)
    {
        const auto index = (size_t) juce::jmax(0.0, std::floor(eighths / bar));
        while (barStart.size() <= index + 1)
            barStart.push_back(barStart.back() + bar * factor(barStart.size() - 1));
        return (barStart[index] + (eighths - (double) index * bar) * factor(index)) * 0.5;
    };

    double longest = 0.0, writtenEighths = 0.0;
    for (size_t voice = 0; voice < source.voices.size(); ++voice)
    {
        double position = 0.0, duration = 1.0;
        float velocity = 0.6f;
        int barNumber = 1;
        for (auto token : juce::StringArray::fromTokens(source.voices[voice], " ", ""))
        {
            const auto fail = [&](const juce::String& why)
            {
                if (score.error.isEmpty())
                    score.error = "voice " + juce::String(voice + 1) + ", bar " + juce::String(barNumber) + ": " + why;
            };
            if (token.isEmpty())
                continue;
            if (token == "|")
            {
                if (std::abs(position - bar * barNumber) > 1.0e-6)
                    fail("the bar adds up to " + juce::String(position - bar * (barNumber - 1)) + " eighths");
                ++barNumber;
                continue;
            }
            if (token.startsWithChar('@'))
            {
                velocity = juce::jlimit(0.0f, 1.0f, token.substring(1).getFloatValue());
                continue;
            }
            auto ring = token.fromFirstOccurrenceOf("~", false, false);
            auto body = token.upToFirstOccurrenceOf("~", false, false);
            if (body.containsChar(':'))
            {
                duration = body.fromFirstOccurrenceOf(":", false, false).getDoubleValue();
                body = body.upToFirstOccurrenceOf(":", false, false);
            }
            if (duration <= 0.0)
                fail("\"" + token + "\" has no length");
            if (body != "r")
            {
                const double sounding = ring.isNotEmpty() ? ring.getDoubleValue() : duration;
                for (const auto& name : juce::StringArray::fromTokens(body, "+", ""))
                {
                    const int pitch = parsePitch(name);
                    if (pitch < 0)
                    {
                        fail("\"" + name + "\" is not a note");
                        continue;
                    }
                    const double start = played(position);
                    score.notes.push_back({ start, played(position + sounding) - start, pitch, velocity,
                                            played(position + duration) - start });
                }
            }
            position += duration;
        }
        longest = juce::jmax(longest, played(position));
        writtenEighths = juce::jmax(writtenEighths, position);
    }
    score.lengthQuarters = longest;
    for (double at = 0.0; at < writtenEighths - 1.0e-6; at += bar)
    {
        score.barStarts.push_back(played(at));
        score.barBeats.push_back(source.beatsPerBar);
    }
    if (! score.notes.empty())
    {
        const auto [low, high] = std::minmax_element(score.notes.begin(), score.notes.end(),
                                                     [](const Note& a, const Note& b) { return a.note < b.note; });
        score.lowestNote = low->note;
        score.highestNote = high->note;
    }
    std::stable_sort(score.notes.begin(), score.notes.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
    return score;
}

inline const std::vector<Score>& all()
{
    static const std::vector<Score> scores = []
    {
        const std::vector<Source> sources {
            // An original nocturne in Chopin's manner (not a piece of his): D-flat major, 12/8, 26 bars.
            // The left hand rolls wide broken chords, pedalled every half bar; the right hand sings over it.
            // A (bars 3-10), a B-flat minor middle over a falling bass (11-16) that climbs to a climax and
            // falls back in a run, A again with ornaments (17-22), and a coda with a minor plagal close.
            { "Nocturne in D-flat", 61, 12, 4,
              { 1.06f, 1.02f, 1.0f, 1.0f, 1.02f, 1.08f, 1.0f, 1.0f, 1.03f, 1.12f, 1.0f, 1.0f, 0.98f,
                0.98f, 1.04f, 1.2f, 1.02f, 1.0f, 1.02f, 1.04f, 1.03f, 1.1f, 1.06f, 1.14f, 1.35f, 0.8f },
              {
                // Right hand
                "r:12 | "
                "r:11 @0.50 Ab4:1 | "
                "@0.58 F5:3 Gb5:1 F5:1 Eb5:1 Db5:3 Ab4:2 Db5:1 | "
                "@0.62 Bb5:3 Ab5:1 Gb5:1 F5:1 Eb5:4 Db5:1 Eb5:1 | "
                "@0.64 F5:2 Ab5:1 @0.68 Db6:3 C6:2 Bb5:1 @0.62 F5:3 | "
                "@0.62 Gb5:3 F5:1 Eb5:1 Db5:1 @0.56 C5:4 r:1 @0.50 Ab4:1 | "
                "@0.58 F5:3 @0.52 Gb5:0.5 F5:0.5 E5:0.5 F5:0.5 @0.58 Eb5:1 Db5:3 Ab4:2 Db5:1 | "
                "@0.64 Bb5:3 Db6:1 Bb5:1 Gb5:1 @0.66 G5:3 Bb5:2 Eb5:1 | "
                "@0.68 Ab5:2 F5:1 Db6:2 Ab5:1 @0.62 Gb5:2 Eb5:1 C5:2 Eb5:1 | "
                "@0.56 Db5:6 r:5 @0.50 F4:1 | "
                "@0.60 Bb4:3 C5:1 Db5:1 Eb5:1 @0.64 F5:3 Eb5:2 C5:1 | "
                "@0.66 Ab5:3 G5:1 F5:1 C5:1 @0.68 Db5:3 E5:2 G5:1 | "
                "@0.72 F5:3 Bb5:2 Db6:1 @0.74 C6:3 A5:2 Eb5:1 | "
                "@0.78 Db6:3 C6:1 Bb5:1 F5:1 @0.80 Gb5:3 Bb5:2 Db6:1 | "
                "@0.86 Gb6:3 F6:1 Eb6:1 Db6:1 @0.80 Cb6:3 Bb5:1 Gb5:2 | "
                "@0.76 A5:2 C6:1 Eb6:2 C6:1 @0.66 Eb6:0.5 C6:0.5 Gb5:0.5 Eb5:0.5 @0.58 C5:0.5 Gb4:0.5 Ab4:0.5 C5:0.5 @0.54 Eb5:0.5 Gb5:0.5 F5:0.5 Eb5:0.5 | "
                "@0.56 F5:3 @0.50 Gb5:0.5 F5:0.5 Eb5:0.5 F5:0.5 @0.56 Eb5:1 Db5:2 @0.50 Eb5:0.5 Db5:0.5 @0.56 Ab4:2 Db5:1 | "
                "@0.60 Bb5:3 Ab5:1 Gb5:1 F5:1 Eb5:4 Db5:1 Eb5:1 | "
                "@0.64 F5:2 Ab5:1 @0.70 Db6:2 F6:1 @0.66 Eb6:2 Db6:1 Bb5:1 F5:2 | "
                "@0.60 Gb5:3 F5:1 Eb5:1 Db5:1 @0.56 C5:2 Eb5:1 Gb5:2 Ab5:1 | "
                "@0.62 Bb5:3 Db6:1 Bb5:1 F5:1 @0.58 A5:3 Gb5:2 Db5:1 | "
                "@0.58 Ab5:2 F5:1 Db6:2 Ab5:1 @0.54 Gb5:1 F5:0.5 Gb5:0.5 Eb5:1 C5:2 Eb5:1 | "
                "@0.50 Db5:4 F5:1 Ab5:1 @0.48 Db6:3 Bb5:2 Gb5:1 | "
                "@0.46 F5:3 Ab5:2 Db6:1 @0.42 A5:3 Gb5:2 Db5:1 | "
                "@0.42 Db5+F5+Ab5+Db6:12 | "
                "r:12 | ",
                // Left hand
                "@0.48 Db2:1~6 @0.40 Ab2:1~5 F3:1~4 Ab3:1~3 F3:1~2 Ab2:1~1 @0.48 Db2:1~6 @0.40 Ab2:1~5 F3:1~4 Ab3:1~3 F3:1~2 Ab2:1~1 | "
                "@0.48 Db2:1~6 @0.40 Bb2:1~5 Gb3:1~4 Bb3:1~3 Gb3:1~2 Bb2:1~1 @0.48 Db2:1~6 @0.40 Ab2:1~5 F3:1~4 Ab3:1~3 F3:1~2 Ab2:1~1 | "
                "@0.48 Db2:1~6 @0.40 Ab2:1~5 F3:1~4 Ab3:1~3 F3:1~2 Ab2:1~1 @0.48 Db2:1~6 @0.40 Ab2:1~5 F3:1~4 Ab3:1~3 F3:1~2 Ab2:1~1 | "
                "@0.48 Gb2:1~6 @0.40 Db3:1~5 Bb3:1~4 Db4:1~3 Bb3:1~2 Db3:1~1 @0.48 Eb2:1~6 @0.40 Bb2:1~5 Gb3:1~4 Db4:1~3 Gb3:1~2 Bb2:1~1 | "
                "@0.48 F2:1~6 @0.40 Db3:1~5 Ab3:1~4 Db4:1~3 Ab3:1~2 Db3:1~1 @0.48 Bb1:1~6 @0.40 F2:1~5 Db3:1~4 F3:1~3 Db3:1~2 F2:1~1 | "
                "@0.48 Eb2:1~6 @0.40 Bb2:1~5 Gb3:1~4 Db4:1~3 Gb3:1~2 Bb2:1~1 @0.48 Ab1:1~6 @0.40 Gb2:1~5 C3:1~4 Eb3:1~3 C3:1~2 Gb2:1~1 | "
                "@0.48 Db2:1~6 @0.40 Ab2:1~5 F3:1~4 Ab3:1~3 F3:1~2 Ab2:1~1 @0.48 Db2:1~6 @0.40 Ab2:1~5 F3:1~4 Ab3:1~3 F3:1~2 Ab2:1~1 | "
                "@0.48 Gb2:1~6 @0.40 Db3:1~5 Bb3:1~4 Db4:1~3 Bb3:1~2 Db3:1~1 @0.48 Eb2:1~6 @0.40 Db3:1~5 G3:1~4 Bb3:1~3 G3:1~2 Db3:1~1 | "
                "@0.48 Ab1:1~6 @0.40 Ab2:1~5 Db3:1~4 F3:1~3 Db3:1~2 Ab2:1~1 @0.48 Ab1:1~6 @0.40 Gb2:1~5 C3:1~4 Eb3:1~3 C3:1~2 Gb2:1~1 | "
                "@0.48 Db2:1~6 @0.40 Ab2:1~5 F3:1~4 Ab3:1~3 F3:1~2 Ab2:1~1 @0.48 F2:1~6 @0.40 Eb3:1~5 A3:1~4 C4:1~3 A3:1~2 Eb3:1~1 | "
                "@0.52 Bb1:1~6 @0.44 F2:1~5 Db3:1~4 F3:1~3 Db3:1~2 F2:1~1 @0.52 A1:1~6 @0.44 F2:1~5 C3:1~4 Eb3:1~3 C3:1~2 F2:1~1 | "
                "@0.54 Ab1:1~6 @0.46 F2:1~5 C3:1~4 F3:1~3 C3:1~2 F2:1~1 @0.54 G1:1~6 @0.46 E2:1~5 Bb2:1~4 Db3:1~3 Bb2:1~2 E2:1~1 | "
                "@0.56 Gb1:1~6 @0.48 Db2:1~5 Bb2:1~4 F3:1~3 Bb2:1~2 Db2:1~1 @0.56 F1:1~6 @0.48 Eb2:1~5 A2:1~4 C3:1~3 A2:1~2 Eb2:1~1 | "
                "@0.58 Bb1:1~6 @0.50 F2:1~5 Db3:1~4 F3:1~3 Db3:1~2 F2:1~1 @0.58 Gb1:1~6 @0.50 Db2:1~5 Bb2:1~4 Db3:1~3 Bb2:1~2 Db2:1~1 | "
                "@0.62 Eb2:1~6 @0.54 Bb2:1~5 Gb3:1~4 Bb3:1~3 Gb3:1~2 Bb2:1~1 @0.62 Eb2:1~6 @0.54 B2:1~5 Gb3:1~4 B3:1~3 Gb3:1~2 B2:1~1 | "
                "@0.58 F2:1~6 @0.50 Eb3:1~5 A3:1~4 C4:1~3 A3:1~2 Eb3:1~1 @0.58 Ab1:1~6 @0.50 Gb2:1~5 C3:1~4 Eb3:1~3 C3:1~2 Gb2:1~1 | "
                "@0.48 Db2:1~6 @0.40 Ab2:1~5 F3:1~4 Ab3:1~3 F3:1~2 Ab2:1~1 @0.48 Db2:1~6 @0.40 Ab2:1~5 F3:1~4 Ab3:1~3 F3:1~2 Ab2:1~1 | "
                "@0.48 Gb2:1~6 @0.40 Db3:1~5 Bb3:1~4 Db4:1~3 Bb3:1~2 Db3:1~1 @0.48 Eb2:1~6 @0.40 Bb2:1~5 Gb3:1~4 Db4:1~3 Gb3:1~2 Bb2:1~1 | "
                "@0.48 F2:1~6 @0.40 Db3:1~5 Ab3:1~4 Db4:1~3 Ab3:1~2 Db3:1~1 @0.48 Bb1:1~6 @0.40 F2:1~5 Db3:1~4 F3:1~3 Db3:1~2 F2:1~1 | "
                "@0.48 Eb2:1~6 @0.40 Bb2:1~5 Gb3:1~4 Db4:1~3 Gb3:1~2 Bb2:1~1 @0.48 Ab1:1~6 @0.40 Gb2:1~5 C3:1~4 Eb3:1~3 C3:1~2 Gb2:1~1 | "
                "@0.48 Bb1:1~6 @0.40 F2:1~5 Db3:1~4 F3:1~3 Db3:1~2 F2:1~1 @0.48 Gb2:1~6 @0.40 Db3:1~5 A3:1~4 Db4:1~3 A3:1~2 Db3:1~1 | "
                "@0.48 Ab1:1~6 @0.40 Ab2:1~5 Db3:1~4 F3:1~3 Db3:1~2 Ab2:1~1 @0.48 Ab1:1~6 @0.40 Gb2:1~5 C3:1~4 Eb3:1~3 C3:1~2 Gb2:1~1 | "
                "@0.45 Db2:1~6 @0.37 Ab2:1~5 F3:1~4 Ab3:1~3 F3:1~2 Ab2:1~1 @0.45 Db2:1~6 @0.37 Bb2:1~5 Gb3:1~4 Bb3:1~3 Gb3:1~2 Bb2:1~1 | "
                "@0.43 Db2:1~6 @0.35 Ab2:1~5 F3:1~4 Ab3:1~3 F3:1~2 Ab2:1~1 @0.43 Db2:1~6 @0.35 A2:1~5 Gb3:1~4 A3:1~3 Gb3:1~2 A2:1~1 | "
                "@0.33 Db2:1~12 Ab2:1~11 F3:1~10 Ab3:1~9 Db4:1~8 F4:1~7 r:6 | "
                "r:12 | "
              } },
        };
        std::vector<Score> parsed;
        for (const auto& source : sources)
        {
            parsed.push_back(parse(source));
            jassert(parsed.back().error.isEmpty());
        }

        // Timed in milliseconds at 120 BPM: a quarter note is 500 ms
        Score ballade;
        ballade.name = "Ballade No. 1 (Chopin)";
        ballade.referenceNote = 67;   // G minor
        ballade.lengthQuarters = SeqScoresBallade::lengthMs / 500.0;
        for (const auto& event : SeqScoresBallade::notes)
            ballade.notes.push_back({ event.startMs / 500.0, event.lengthMs / 500.0, event.note,
                                      (float) event.velocity / 127.0f, event.heldMs / 500.0 });
        for (const int start : SeqScoresBallade::barStartsMs)
            ballade.barStarts.push_back(start / 500.0);
        ballade.barBeats.assign(SeqScoresBallade::barBeats.begin(), SeqScoresBallade::barBeats.end());
        ballade.lowestNote = 127;
        ballade.highestNote = 0;
        for (const auto& note : ballade.notes)
        {
            ballade.lowestNote = juce::jmin(ballade.lowestNote, note.note);
            ballade.highestNote = juce::jmax(ballade.highestNote, note.note);
        }
        std::stable_sort(ballade.notes.begin(), ballade.notes.end(), [](const Note& a, const Note& b) { return a.start < b.start; });
        parsed.push_back(std::move(ballade));
        return parsed;
    }();
    return scores;
}

} // namespace SeqScores
