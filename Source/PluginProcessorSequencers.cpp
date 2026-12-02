// SkiftAudioProcessor's MIDI generators: the chord generator, the ARP, the SEQ clip and the macro keyframes.

#include <cstring>
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Data/Microtuning.h"
#include "Data/MultiFilter.h"
#include "Data/ArpDivisions.h"
#include "Data/ArpSeqPresets.h"
#include "Data/SeqScores.h"
#include "Data/ModulationMatrix.h"
#include <algorithm>
#include <cmath>
#include <initializer_list>

int SkiftAudioProcessor::arpNoteSlot(int channel, int note) noexcept
{
    return (juce::jlimit(1, 16, channel) - 1) * 128 + juce::jlimit(0, 127, note);
}

void SkiftAudioProcessor::clearArpNoteState() noexcept
{
    physicalArpNotes.fill({});
    latchedArpNotes.fill({});
    arpSustainDown.fill(false);
    arpSequenceSize = 0;
    arpNoteOrderCounter = 0;
}

void SkiftAudioProcessor::resetArpPlaybackState() noexcept
{
    arpPatternCounter = 0;
    activeArpNote = -1;
    activeArpChannel = 1;
    activeArpNoteOffSample = -1;
    ratchetRemaining = 0;
    arpBendLength = 0.0;
    arpBendActive = false;
    visualSeqStep.store(-1, std::memory_order_relaxed);
    nextFreeArpStepSample = (double) arpStreamSample;
    expectedArpPpq = 0.0;
    expectedArpPpqValid = false;
    previousArpTransportPlaying = false;
    visualArpOctave.store(-1, std::memory_order_relaxed);
    visualArpStep.store(0, std::memory_order_relaxed);
    visualArpNote.store(-1, std::memory_order_relaxed);
    visualArpHistoryWrite.store(0, std::memory_order_relaxed);
    for (auto& h : visualArpHistory)
        h.store(-1, std::memory_order_relaxed);
    // The clip path's notes are forgotten, not ended: the voices are reset with it
    for (auto& voice : clipVoices)
        voice.note = -1;
    pendingClipCount = 0;
    clipArpNote = -1;
    clipArpCounter = 0;
    clipArpNextSample = (double) arpStreamSample;   // else a restarted stream waits out the time already played
    visualSeqPosition.store(-1.0, std::memory_order_relaxed);
}

void SkiftAudioProcessor::resetArpeggiator()
{
    resetChordGenerator();
    arpStreamSample = 0;
    clearArpNoteState();
    resetArpPlaybackState();
    arpOutputBuffer.clear();
    wasArpEnabled = false;
    previousArpLatch = false;
    previousArpSync = false;
}

bool SkiftAudioProcessor::hasPhysicalArpKeysDown() const noexcept
{
    return std::any_of(physicalArpNotes.begin(), physicalArpNotes.end(), [] (const auto& note)
    {
        return note.pressCount > 0;
    });
}

bool SkiftAudioProcessor::hasEffectiveArpNotes(bool latchEnabled) const noexcept
{
    const auto& notes = latchEnabled ? latchedArpNotes : physicalArpNotes;
    return std::any_of(notes.begin(), notes.end(), [] (const auto& note)
    {
        return note.isHeld();
    });
}

void SkiftAudioProcessor::copyPhysicalNotesToLatch()
{
    latchedArpNotes.fill({});

    for (size_t index = 0; index < physicalArpNotes.size(); ++index)
        if (physicalArpNotes[index].isHeld())
            latchedArpNotes[index] = physicalArpNotes[index];
}

void SkiftAudioProcessor::rebuildArpSequence(bool latchEnabled, int octaves, int pattern, int progression)
{
    const auto& notes = latchEnabled ? latchedArpNotes : physicalArpNotes;
    arpSequenceSize = 0;
    octaves = juce::jlimit(1, 4, octaves);
    pattern = juce::jlimit(0, 6, pattern);
    progression = juce::jlimit(0, 3, progression);
    const bool sortByOrder = (pattern == 5);

    // 1. Collect base chord notes (1 octave)
    std::array<ArpStep, 64> baseNotes {};
    int baseCount = 0;
    for (int slot = 0; slot < (int) notes.size() && baseCount < (int) baseNotes.size(); ++slot)
    {
        const auto& source = notes[(size_t) slot];
        if (! source.isHeld())
            continue;
        baseNotes[(size_t) baseCount++] = { slot % 128, slot / 128 + 1, source.velocity, source.order, 0 };
    }

    if (baseCount == 0 && arpSeqAutoPlay.load(std::memory_order_relaxed))
    {
        const int root = juce::jlimit(24, 84, arpSeqAutoPlayNote.load(std::memory_order_relaxed));
        const bool seqOn = parameterCache.find("ARPSEQ_ON") != nullptr
                        && parameterCache.find("ARPSEQ_ON")->load() >= 0.5f;
        const bool arpOn = parameterCache.get("ARP_ENABLE", 0.0f) >= 0.5f;
        if (seqOn && ! arpOn)
        {
            baseNotes[0] = { root, 1, 110.0f / 127.0f, 0, 0 };
            baseCount = 1;
        }
        else
        {
            // Play a dark-minor triad automatically when ARP Play is active with no held keys
            baseNotes[0] = { root,     1, 110.0f / 127.0f, 0, 0 };
            baseNotes[1] = { root + 3, 1, 104.0f / 127.0f, 1, 0 };
            baseNotes[2] = { root + 7, 1, 108.0f / 127.0f, 2, 0 };
            baseCount = 3;
        }
    }

    if (baseCount == 0)
        return;

    if (sortByOrder)
    {
        std::sort(baseNotes.begin(), baseNotes.begin() + baseCount, [](const ArpStep& a, const ArpStep& b)
        {
            return a.order != b.order ? a.order < b.order : a.outputNote < b.outputNote;
        });
    }
    else
    {
        std::sort(baseNotes.begin(), baseNotes.begin() + baseCount, [](const ArpStep& a, const ArpStep& b)
        {
            if (a.outputNote != b.outputNote) return a.outputNote < b.outputNote;
            if (a.channel != b.channel)       return a.channel < b.channel;
            return a.order < b.order;
        });
    }

    auto appendStep = [&](const ArpStep& base, int oct)
    {
        const int note = base.outputNote + oct * 12;
        if (note <= 127 && arpSequenceSize < maxArpSequenceSize)
            arpSequence[(size_t) arpSequenceSize++] = { note, base.channel, base.velocity, base.order, oct };
    };

    // 2. Build single-octave directional order for the Round / Leap / Repeat progressions
    std::array<ArpStep, 128> dirNotes {};
    int dirCount = 0;
    auto pushDir = [&](int idx)
    {
        if (dirCount < (int) dirNotes.size())
            dirNotes[(size_t) dirCount++] = baseNotes[(size_t) idx];
    };

    if (pattern == 1) // Down
    {
        for (int i = baseCount - 1; i >= 0; --i) pushDir(i);
    }
    else if (pattern == 2) // Up/Dn 1 (exclusive turns)
    {
        for (int i = 0; i < baseCount; ++i) pushDir(i);
        for (int i = baseCount - 2; i >= 1; --i) pushDir(i);
    }
    else if (pattern == 3) // Down/Up (exclusive turns)
    {
        for (int i = baseCount - 1; i >= 0; --i) pushDir(i);
        for (int i = 1; i < baseCount - 1; ++i) pushDir(i);
    }
    else if (pattern == 6) // Up/Dn 2 (repeats top & bottom turns!)
    {
        for (int i = 0; i < baseCount; ++i) pushDir(i);
        for (int i = baseCount - 1; i >= 0; --i) pushDir(i);
    }
    else // Up, Random, As Played
    {
        for (int i = 0; i < baseCount; ++i) pushDir(i);
    }

    // 3. Apply Progression across octaves
    if (progression == 0) // Serial (classic multi-octave sweep)
    {
        std::array<ArpStep, 256> linear {};
        int linCount = 0;
        for (int oct = 0; oct < octaves; ++oct)
        {
            for (int i = 0; i < baseCount && linCount < (int) linear.size(); ++i)
            {
                const int n = baseNotes[(size_t) i].outputNote + oct * 12;
                if (n <= 127)
                    linear[(size_t) linCount++] = { n, baseNotes[(size_t) i].channel,
                                                    baseNotes[(size_t) i].velocity, baseNotes[(size_t) i].order, oct };
            }
        }
        if (linCount == 0) return;

        auto pushLin = [&](int idx)
        {
            if (arpSequenceSize < maxArpSequenceSize)
                arpSequence[(size_t) arpSequenceSize++] = linear[(size_t) idx];
        };

        if (pattern == 1) // Down
            for (int i = linCount - 1; i >= 0; --i) pushLin(i);
        else if (pattern == 2) // Up/Dn 1
        {
            for (int i = 0; i < linCount; ++i) pushLin(i);
            for (int i = linCount - 2; i >= 1; --i) pushLin(i);
        }
        else if (pattern == 3) // Down/Up
        {
            for (int i = linCount - 1; i >= 0; --i) pushLin(i);
            for (int i = 1; i < linCount - 1; ++i) pushLin(i);
        }
        else if (pattern == 6) // Up/Dn 2 (repeating turns)
        {
            for (int i = 0; i < linCount; ++i) pushLin(i);
            for (int i = linCount - 1; i >= 0; --i) pushLin(i);
        }
        else
            for (int i = 0; i < linCount; ++i) pushLin(i);
    }
    else if (progression == 1) // Round (octaves 0..O-1 then back O-2..1)
    {
        for (int oct = 0; oct < octaves; ++oct)
            for (int i = 0; i < dirCount; ++i)
                appendStep(dirNotes[(size_t) i], oct);
        for (int oct = octaves - 2; oct >= 1; --oct)
            for (int i = 0; i < dirCount; ++i)
                appendStep(dirNotes[(size_t) i], oct);
    }
    else if (progression == 2) // Leap (interleaves octave jump per note!)
    {
        auto gcdInt = [](int a, int b)
        {
            while (b != 0) { const int t = a % b; a = b; b = t; }
            return a > 0 ? a : 1;
        };
        const int period = juce::jmin(128, (dirCount / gcdInt(dirCount, octaves)) * octaves);
        for (int k = 0; k < period; ++k)
            appendStep(dirNotes[(size_t) (k % dirCount)], k % octaves);
    }
    else // 3: Repeat (repeats each note across all octaves before moving to next note!)
    {
        for (int i = 0; i < dirCount; ++i)
            for (int oct = 0; oct < octaves; ++oct)
                appendStep(dirNotes[(size_t) i], oct);
    }
}

void SkiftAudioProcessor::stopActiveArpNote(juce::MidiBuffer& output, int samplePosition)
{
    if (activeArpNote >= 0)
        output.addEvent(juce::MidiMessage::noteOff(activeArpChannel, activeArpNote), samplePosition);

    activeArpNote = -1;
    activeArpChannel = 1;
    activeArpNoteOffSample = -1;
}

void SkiftAudioProcessor::stopArpLayerNote(juce::MidiBuffer& output, int samplePosition)
{
    if (arpLayerNote >= 0)
        output.addEvent(juce::MidiMessage::noteOff(arpLayerChannel, arpLayerNote), samplePosition);

    arpLayerNote = -1;
    arpLayerChannel = 1;
    arpLayerNoteOffSample = -1;
}

// Which entry of the arp sequence a step counter lands on (the same rule emitArpStep uses)
int SkiftAudioProcessor::arpSequenceIndex(uint64_t counter, int pattern, int restartSteps)
{
    if (arpSequenceSize <= 0)
        return 0;
    const uint64_t effectiveCounter = restartSteps > 0 ? (counter % (uint64_t) restartSteps) : counter;
    return pattern == 4 ? arpRandom.nextInt(arpSequenceSize)
                        : (int) (effectiveCounter % (uint64_t) arpSequenceSize);
}

// The lowest held key: where the pattern sequencer plays from, whatever order the arp sequence is in
const SkiftAudioProcessor::ArpStep& SkiftAudioProcessor::lowestArpStep() const noexcept
{
    int best = 0;
    for (int index = 1; index < arpSequenceSize; ++index)
    {
        const auto& candidate = arpSequence[(size_t) index];
        const auto& current = arpSequence[(size_t) best];
        if (candidate.octaveIndex < current.octaveIndex
            || (candidate.octaveIndex == current.octaveIndex && candidate.outputNote < current.outputNote))
            best = index;
    }
    return arpSequence[(size_t) best];
}

// The arpeggio as a second voice beside the sequencer's note, on the same clock
void SkiftAudioProcessor::emitArpLayerStep(juce::MidiBuffer& output, int samplePosition, uint64_t counter,
                                                    int pattern, int restartSteps, double exactStepSamples, float gate)
{
    if (arpSequenceSize <= 0)
        return;

    stopArpLayerNote(output, samplePosition);
    const auto& step = arpSequence[(size_t) arpSequenceIndex(counter, pattern, restartSteps)];

    visualArpOctave.store(step.octaveIndex, std::memory_order_relaxed);
    visualArpNote.store(step.outputNote, std::memory_order_relaxed);
    const int wp = visualArpHistoryWrite.load(std::memory_order_relaxed);
    visualArpHistory[(size_t) (wp & 15)].store(step.outputNote, std::memory_order_relaxed);
    visualArpHistoryWrite.store((wp + 1) & 15, std::memory_order_relaxed);

    // The sequencer already sounds this very note: a second note-on would only retrigger it
    if (step.outputNote == activeArpNote && step.channel == activeArpChannel)
        return;

    output.addEvent(juce::MidiMessage::noteOn(step.channel, step.outputNote, juce::jlimit(0.0f, 1.0f, step.velocity)),
                    samplePosition);
    const int64_t roundedStep = juce::jmax<int64_t>(1, (int64_t) std::llround(exactStepSamples));
    arpLayerNote = step.outputNote;
    arpLayerChannel = step.channel;
    arpLayerNoteOffSample = arpStreamSample + samplePosition
                          + juce::jlimit<int64_t>(1, roundedStep, (int64_t) std::llround(exactStepSamples * gate));
}

void SkiftAudioProcessor::emitFollowStep(juce::MidiBuffer& output, int samplePosition, int pattern,
                                         int restartSteps, double layerStepSamples, float gate)
{
    if (arpSequenceSize <= 0)
        return;

    stopArpLayerNote(output, samplePosition);
    const auto& step = arpSequence[(size_t) arpSequenceIndex(followCounter++, pattern, restartSteps)];
    const int note = juce::jlimit(0, 127, step.outputNote + followTranspose);
    output.addEvent(juce::MidiMessage::noteOn(step.channel, note, juce::jlimit(0.02f, 1.0f, followVelocity)), samplePosition);

    const int64_t now = arpStreamSample + samplePosition;
    const int64_t length = juce::jmax<int64_t>(1, (int64_t) std::llround(layerStepSamples * gate));
    arpLayerNote = note;
    arpLayerChannel = step.channel;
    arpLayerNoteOffSample = juce::jmax(now + 1, juce::jmin(now + length, followUntilSample));

    visualArpOctave.store(step.octaveIndex, std::memory_order_relaxed);
    visualArpNote.store(note, std::memory_order_relaxed);
    const int wp = visualArpHistoryWrite.load(std::memory_order_relaxed);
    visualArpHistory[(size_t) (wp & 15)].store(note, std::memory_order_relaxed);
    visualArpHistoryWrite.store((wp + 1) & 15, std::memory_order_relaxed);
}

// The polyphonic clip path. A step queues the clip's notes that start inside it, each at its place in the step
// (a swung step stretches or squeezes them with it); serviceClipNotes starts them when their sample comes and
// ends the ones that have rung out. Every note is timed when it starts: steps of a new tempo do not move it.
void SkiftAudioProcessor::queueClipStep(int samplePosition, double position, double stepSamples)
{
    // The notes from `position` to one step later (the loop may start between steps)
    const auto& notes = playingClip->clip.notes;
    const auto first = std::lower_bound(notes.begin(), notes.end(), position - 1.0e-9,
                                        [](const SeqClip::Note& note, double at) { return note.start < at; });
    const int64_t stepStart = arpStreamSample + samplePosition;
    // Up to the loop's end: notes past it stay in the clip without playing
    const double until = juce::jmin(position + 1.0, playingClip->clip.lengthSteps);
    for (auto it = first; it != notes.end() && it->start < until - 1.0e-9; ++it)
    {
        if (pendingClipCount >= (int) pendingClipNotes.size())
            break;   // more notes in one step than the queue holds: the rest of the step is left out
        const double offset = juce::jmax(0.0, it->start - position) * stepSamples;
        pendingClipNotes[(size_t) pendingClipCount++] = { stepStart + (int64_t) std::llround(offset),
                                                          (int) std::distance(notes.begin(), it), stepSamples };
    }
}

void SkiftAudioProcessor::serviceClipNotes(juce::MidiBuffer& output, int samplePosition)
{
    const int64_t now = arpStreamSample + samplePosition;
    for (auto& voice : clipVoices)
        if (voice.note >= 0 && voice.offSample <= now)
        {
            if (clipVoicesAudible)
                output.addEvent(juce::MidiMessage::noteOff(voice.channel, voice.note), samplePosition);
            voice.note = -1;
        }
    if (pendingClipCount == 0 || playingClip == nullptr)
        return;
    int kept = 0;
    for (int i = 0; i < pendingClipCount; ++i)
    {
        const auto pending = pendingClipNotes[(size_t) i];
        if (pending.sample <= now && juce::isPositiveAndBelow(pending.noteIndex, (int) playingClip->clip.notes.size()))
            startClipNote(output, samplePosition, playingClip->clip.notes[(size_t) pending.noteIndex], pending.stepSamples);
        else if (pending.sample > now)
            pendingClipNotes[(size_t) kept++] = pending;
    }
    pendingClipCount = kept;
}

void SkiftAudioProcessor::startClipNote(juce::MidiBuffer& output, int samplePosition, const SeqClip::Note& clipNote,
                                        double stepSamples)
{
    if (arpSequenceSize <= 0 || playingClip == nullptr)
        return;
    const auto& clip = playingClip->clip;
    const auto& root = lowestArpStep();
    const bool keysHeld = hasEffectiveArpNotes(parameterCache.get("ARP_LATCH", 0.0f) >= 0.5f);

    // A pattern plays from the lowest held key; a piece is written in its own key, which a held key moves to
    // its own (at most a tritone, so it stays in the register it was written for); PLAY plays it as written
    int base = root.outputNote;
    float velocity = juce::jlimit(0.02f, 1.0f, root.velocity * clipNote.velocity / 0.8f);
    if (clip.piece)
    {
        int transpose = 0;
        if (keysHeld)
        {
            transpose = ((root.outputNote - clip.rootNote) % 12 + 12) % 12;
            if (transpose > 6)
                transpose -= 12;
        }
        base = clip.rootNote + transpose;
        velocity = juce::jlimit(0.02f, 1.0f, clipNote.velocity);
    }
    else
    {
        velocity = clipNote.accent ? juce::jmin(1.0f, velocity + clipAccent * 0.6f)
                                   : juce::jmax(0.02f, velocity * (1.0f - clipAccent * 0.35f));
    }
    const int note = base + clipNote.pitch;
    if (! juce::isPositiveAndBelow(note, 128))
        return;

    // A piece rings for its written length plus the pedal; a pattern note is shortened by GATE like a step,
    // and a slide holds it half a step into the next
    const double lengthSamples = clip.piece
        ? (clipNote.length + clipNote.ring) * stepSamples
        : (clipNote.slide ? (std::ceil(clipNote.length) + 0.5) * stepSamples
                          : (clipNote.length >= 1.0 ? clipNote.length - 1.0 + (double) clipGate
                                                    : clipNote.length * (double) clipGate) * stepSamples
                            + clipNote.ring * stepSamples);
    const int64_t now = arpStreamSample + samplePosition;
    const int64_t offSample = now + juce::jmax<int64_t>(1, (int64_t) std::llround(lengthSamples));

    // A note that slides holds into the next: the same pitch after it is tied (it rings on), another pitch
    // starts while it still sounds (legato). Otherwise the same pitch ends before it starts again, and in a
    // mono clip (one line) a new note ends the ones before it.
    bool legato = false;
    for (auto& voice : clipVoices)
    {
        if (voice.note < 0 || voice.offSample <= now)
            continue;
        if (voice.slide && voice.note == note && voice.channel == root.channel)
        {
            voice.offSample = offSample;
            voice.slide = clipNote.slide;
            return;
        }
        legato = legato || voice.slide;
    }
    const auto end = [&](ClipVoice& voice)
    {
        if (clipVoicesAudible)
            output.addEvent(juce::MidiMessage::noteOff(voice.channel, voice.note), samplePosition);
        voice.note = -1;
    };
    for (auto& voice : clipVoices)
        if (voice.note == note && voice.channel == root.channel)
            end(voice);
    if (clip.mono && ! legato)
        for (auto& voice : clipVoices)
            if (voice.note >= 0)
                end(voice);

    // The ARP's own voice must never start the same note twice in a row
    if (arpLayerNote == note && arpLayerChannel == root.channel)
        stopArpLayerNote(output, samplePosition);

    ClipVoice* free = nullptr;
    for (auto& voice : clipVoices)
        if (voice.note < 0)
        {
            free = &voice;
            break;
        }
    if (free == nullptr)
    {
        free = &*std::min_element(clipVoices.begin(), clipVoices.end(),
                                  [](const ClipVoice& a, const ClipVoice& b) { return a.offSample < b.offSample; });
        end(*free);
    }
    if (clipVoicesAudible)
        output.addEvent(juce::MidiMessage::noteOn(root.channel, note, velocity), samplePosition);
    *free = { note, root.channel, offSample, velocity, clipNoteOrder++, clipNote.slide };
    // In a mono clip the line slides on: the notes before it end now that this one has started
    if (clip.mono && legato)
        for (auto& voice : clipVoices)
            if (voice.note >= 0 && &voice != free)
                end(voice);
    visualArpNote.store(note, std::memory_order_relaxed);
}

void SkiftAudioProcessor::stopClipVoices(juce::MidiBuffer& output, int samplePosition)
{
    for (auto& voice : clipVoices)
        if (voice.note >= 0)
        {
            if (clipVoicesAudible)
                output.addEvent(juce::MidiMessage::noteOff(voice.channel, voice.note), samplePosition);
            voice.note = -1;
        }
    if (clipArpNote >= 0)
        output.addEvent(juce::MidiMessage::noteOff(clipArpChannel, clipArpNote), samplePosition);
    clipArpNote = -1;
    pendingClipCount = 0;
}

// One ARP step over a polyphonic clip (Follow SEQ): the notes the clip sounds now, low to high (or in the order
// they were struck with "Played"), spread over the ARP's octaves and read in its pattern. Nothing sounding rests.
void SkiftAudioProcessor::stepClipArp(juce::MidiBuffer& output, int samplePosition, int pattern, int octaves,
                                      int restartSteps, double stepSamples, float gate, float swing)
{
    const int64_t now = arpStreamSample + samplePosition;
    if (clipArpNote >= 0 && clipArpNoteOff <= now)
    {
        output.addEvent(juce::MidiMessage::noteOff(clipArpChannel, clipArpNote), samplePosition);
        clipArpNote = -1;
    }
    if (clipArpNextSample > (double) now + 0.5)
        return;

    const bool even = (clipArpCounter & 1u) == 0u;
    const double length = juce::jmax(1.0, stepSamples * (even ? 1.0 + (double) swing * 0.36 : 1.0 - (double) swing * 0.36));
    clipArpNextSample = juce::jmax(clipArpNextSample + length, (double) now + 1.0);

    std::array<const ClipVoice*, std::tuple_size<decltype(clipVoices)>::value> sounding {};
    int count = 0;
    for (const auto& voice : clipVoices)
        if (voice.note >= 0)
            sounding[(size_t) count++] = &voice;
    const uint64_t counter = restartSteps > 0 ? clipArpCounter % (uint64_t) restartSteps : clipArpCounter;
    ++clipArpCounter;
    if (count == 0)
        return;

    std::sort(sounding.begin(), sounding.begin() + count, [pattern](const ClipVoice* a, const ClipVoice* b)
    {
        return pattern == 5 ? a->order < b->order : a->note < b->note;
    });
    const int size = count * juce::jmax(1, octaves);
    const auto pingPong = [size](uint64_t c)   // 0 1 2 1 0 1 ...
    {
        if (size < 2)
            return 0;
        const auto period = (uint64_t) (2 * size - 2);
        const int k = (int) (c % period);
        return k < size ? k : (int) period - k;
    };
    int index = (int) (counter % (uint64_t) size);
    switch (pattern)
    {
        case 1: index = size - 1 - index; break;                       // Down
        case 2: index = pingPong(counter); break;                      // Up/Dn 1
        case 3: index = size - 1 - pingPong(counter); break;           // Down/Up
        case 4: index = clipArpRandom.nextInt(size); break;            // Random
        case 6:                                                        // Up/Dn 2: the ends repeat
        {
            const int k = (int) (counter % (uint64_t) (2 * size));
            index = k < size ? k : 2 * size - 1 - k;
            break;
        }
        default: break;                                                // Up, Played
    }
    const auto* voice = sounding[(size_t) (index % count)];
    const int note = voice->note + 12 * (index / count);
    if (! juce::isPositiveAndBelow(note, 128))
        return;
    if (clipArpNote >= 0)
        output.addEvent(juce::MidiMessage::noteOff(clipArpChannel, clipArpNote), samplePosition);
    output.addEvent(juce::MidiMessage::noteOn(voice->channel, note, voice->velocity), samplePosition);
    clipArpNote = note;
    clipArpChannel = voice->channel;
    clipArpNoteOff = now + juce::jmax<int64_t>(1, (int64_t) std::llround(length * (double) gate));
}

void SkiftAudioProcessor::emitArpStep(juce::MidiBuffer& output,
                                               int samplePosition,
                                               int pattern,
                                               int restartSteps,
                                               double exactStepSamples,
                                               float gate)
{
    if (arpSequenceSize <= 0)
        return;

    const uint64_t effectiveCounter = (restartSteps > 0)
        ? (arpPatternCounter % (uint64_t) restartSteps)
        : arpPatternCounter;

    const int sequenceIndex = (pattern == 4)
        ? arpRandom.nextInt(arpSequenceSize)
        : (int) (effectiveCounter % (uint64_t) arpSequenceSize);

    stopActiveArpNote(output, samplePosition);
    const auto& step = arpSequence[(size_t) sequenceIndex];
    output.addEvent(juce::MidiMessage::noteOn(step.channel,
                                              step.outputNote,
                                              juce::jlimit(0.0f, 1.0f, step.velocity)),
                    samplePosition);

    const int64_t roundedStep = juce::jmax<int64_t>(1, (int64_t) std::llround(exactStepSamples));
    const int64_t gateSamples = juce::jlimit<int64_t>(1,
                                                      roundedStep,
                                                      (int64_t) std::llround(exactStepSamples * gate));
    activeArpNote = step.outputNote;
    activeArpChannel = step.channel;
    activeArpNoteOffSample = arpStreamSample + samplePosition + gateSamples;

    visualArpOctave.store(step.octaveIndex, std::memory_order_relaxed);
    visualArpStep.store((int) (effectiveCounter % 32u), std::memory_order_relaxed);
    visualArpNote.store(step.outputNote, std::memory_order_relaxed);
    const int wp = visualArpHistoryWrite.load(std::memory_order_relaxed);
    visualArpHistory[(size_t) (wp & 15)].store(step.outputNote, std::memory_order_relaxed);
    visualArpHistoryWrite.store((wp + 1) & 15, std::memory_order_relaxed);

    ++arpPatternCounter;
}

void SkiftAudioProcessor::setSeqClip(SeqClip::Clip clip)
{
    clip.sortNotes();
    auto playable = std::make_unique<PlayableClip>();
    playable->noteAtStep.assign((size_t) clip.stepCount(), -1);
    for (size_t i = 0; i < clip.notes.size(); ++i)
    {
        const double start = clip.notes[i].start;
        const int step = (int) start;
        if ((double) step != start || ! juce::isPositiveAndBelow(step, (int) playable->noteAtStep.size()))
            continue;
        auto& slot = playable->noteAtStep[(size_t) step];
        slot = slot == -1 ? (int) i : -2;   // two notes on one step: not a single line here
    }
    for (auto& slot : playable->noteAtStep)
        slot = juce::jmax(-1, slot);
    // The step model plays one line of notes on whole steps; anything else goes to the clip path. Notes past
    // the loop's end are kept in the clip but never play, so they do not count.
    int notesOnSteps = 0;
    for (const int slot : playable->noteAtStep)
        notesOnSteps += slot >= 0 ? 1 : 0;
    const auto inLoop = [&clip](const SeqClip::Note& n) { return n.start < clip.lengthSteps; };
    const int notesInLoop = (int) std::count_if(clip.notes.begin(), clip.notes.end(), inLoop);
    playable->polyphonic = ! clip.mono || clip.piece || notesOnSteps != notesInLoop
        || std::any_of(clip.notes.begin(), clip.notes.end(), [&inLoop](const SeqClip::Note& n) { return inLoop(n) && n.ring > 0.0; });
    playable->clip = std::move(clip);

    const juce::ScopedLock lock(seqClipLock);
    playable->revision = ++seqClipRevisionCounter;
    seqClipForAudio.store(playable.get(), std::memory_order_seq_cst);
    seqClipOwners.push_back(std::move(playable));
    // Everything but the newest clip and the one the audio thread has claimed is free. The audio thread claims
    // a clip and then checks it is still the newest (processArpeggiator); read after the store above, the
    // claim is either seen here or the audio thread sees the newer clip and claims that one instead.
    const auto* inUse = seqClipInUse.load(std::memory_order_seq_cst);
    seqClipOwners.erase(std::remove_if(seqClipOwners.begin(), seqClipOwners.end() - 1,
                                       [inUse](const std::unique_ptr<PlayableClip>& owned) { return owned.get() != inUse; }),
                        seqClipOwners.end() - 1);
}

void SkiftAudioProcessor::editSeqClip(SeqClip::Clip clip)
{
    setSeqClip(std::move(clip));
    presetManager.notifyExtraStateEdited();
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
}

SeqClip::Clip SkiftAudioProcessor::getSeqClip() const
{
    const juce::ScopedLock lock(seqClipLock);
    return seqClipOwners.empty() ? SeqClip::Clip {} : seqClipOwners.back()->clip;
}

uint64_t SkiftAudioProcessor::getSeqClipRevision() const
{
    const juce::ScopedLock lock(seqClipLock);
    return seqClipOwners.empty() ? 0 : seqClipOwners.back()->revision;
}

void SkiftAudioProcessor::syncSeqClipFromStepParameters()
{
    setSeqClip(SeqClip::fromStepParameters([this](const juce::String& id, float fallback)
    {
        const auto* value = apvts.getRawParameterValue(id);
        return value != nullptr ? value->load() : fallback;
    }));
}

void SkiftAudioProcessor::cacheSequencerParameters()
{
    for (int step = 0; step < seqSteps; ++step)
    {
        const auto n = juce::String(step);
        for (int lane = 0; lane < GlitchStepEngine::numAllLanes; ++lane)
            glitchStepParams[(size_t) lane][(size_t) step]
                = apvts.getRawParameterValue(juce::String(GlitchStepEngine::getLaneInfo(lane).paramPrefix) + n);
        fxAccentParams[(size_t) step]  = apvts.getRawParameterValue("GLITCH_ACCENT_STEP_" + n);
        fxTimeParams[(size_t) step]    = apvts.getRawParameterValue("GLITCH_TIME_STEP_" + n);
        fxHoldParams[(size_t) step]    = apvts.getRawParameterValue("GLITCH_HOLD_STEP_" + n);
        fxBendParams[(size_t) step]    = apvts.getRawParameterValue("GLITCH_BEND_STEP_" + n);
        tranceGateStepParams[(size_t) step] = apvts.getRawParameterValue("GLITCH_TGATE_STEP_" + n);
        tranceGateStepRParams[(size_t) step] = apvts.getRawParameterValue("GLITCH_TGATE_STEP_R_" + n);
    }

    for (int row = 0; row < GlitchStepEngine::numUserRows; ++row)
        glitchUserTypeParams[(size_t) row] = apvts.getRawParameterValue(GlitchStepEngine::getUserRowTypeId(row));

    for (int key = 0; key < MacroAutomation::numKeyframes; ++key)
    {
        auto& params = keyframeParams[(size_t) key];
        params.on       = apvts.getRawParameterValue(MacroAutomation::paramId(key, "ON"));
        params.position = apvts.getRawParameterValue(MacroAutomation::paramId(key, "POS"));
        params.macro    = apvts.getRawParameterValue(MacroAutomation::paramId(key, "MACRO"));
        params.value    = apvts.getRawParameterValue(MacroAutomation::paramId(key, "VALUE"));
        params.mode     = apvts.getRawParameterValue(MacroAutomation::paramId(key, "MODE"));
    }
}

MacroAutomation::Keyframes SkiftAudioProcessor::readKeyframes() const noexcept
{
    MacroAutomation::Keyframes keys;
    for (size_t key = 0; key < keys.size(); ++key)
    {
        const auto& params = keyframeParams[key];
        if (params.on == nullptr || params.position == nullptr || params.macro == nullptr
            || params.value == nullptr || params.mode == nullptr)
            continue;
        keys[key].on = params.on->load() >= 0.5f;
        keys[key].position = params.position->load();
        keys[key].macro = (int) params.macro->load();
        keys[key].value = params.value->load();
        keys[key].mode = (int) params.mode->load();
    }
    return keys;
}

void SkiftAudioProcessor::updateMacroAutomation(int numSamples, double hostPpq, bool hostPlaying)
{
    const auto raw = [this](const char* id, float fallback) { return parameterCache.get(id, fallback); };

    // The keyframes play whenever there are any (KEY_ENABLE is no longer a switch of its own: older states
    // that had it off with keyframes in place now play them)
    const auto keys = readKeyframes();
    if (std::none_of(keys.begin(), keys.end(), [](const MacroAutomation::Keyframe& key) { return key.on; }))
    {
        macroAutomation.fill(-1.0f);
        for (auto& value : visualMacroAutomation)
            value.store(-1.0f, std::memory_order_relaxed);
        return;
    }

    // One automation cycle spans the SEQ loop: its steps on the arp clock
    const int steps = playingClip != nullptr ? playingClip->clip.loopSteps() : 16;
    // The clock that runs the pattern: the sequencer's own settings while it is on
    const bool seqOn = raw("ARPSEQ_ON", 0.0f) >= 0.5f;
    const auto clockSetting = [&raw, seqOn](const char* seqId, const char* arpId, float fallback)
    { return raw(seqOn ? seqId : arpId, fallback); };
    const bool sync = clockSetting("ARPSEQ_SYNC", "ARP_SYNC", 1.0f) >= 0.5f;
    const double multiply = juce::jlimit(0.5, 2.0, (double) clockSetting("ARPSEQ_MULTIPLY", "ARP_MULTIPLY", 1.0f));
    const int arpDivisionChoice = (int) raw("ARP_DIVISION", 5.0f);
    const double divisionPpq = seqOn ? getSeqDivisionQuarters((int) raw("ARPSEQ_DIVISION", 0.0f), arpDivisionChoice)
                                     : arpDivisionPpq((float) arpDivisionChoice);
    const double stepPpq = divisionPpq / multiply;
    const double sampleRate = juce::jmax(1.0, getSampleRate());
    const double stepSeconds = sync ? stepPpq * 60.0 / juce::jmax(1.0, lastKnownArpBpm)
                                    : 1.0 / (juce::jlimit(1.0, 24.0, (double) clockSetting("ARPSEQ_RATE", "ARP_RATE", 8.0f)) * multiply);
    const double cycleSeconds = juce::jmax(0.02, stepSeconds * (double) steps);

    if (sync && hostPlaying && std::isfinite(hostPpq))
    {
        const double cycles = hostPpq / (stepPpq * (double) steps);
        automationPhase = cycles - std::floor(cycles);
    }
    else
    {
        if (seqCycleRestarted)
            automationPhase = 0.0;   // lock to the pattern whenever it wraps to step 1
        automationPhase += (double) numSamples / (cycleSeconds * sampleRate);
        automationPhase -= std::floor(automationPhase);
    }
    seqCycleRestarted = false;

    for (int macro = 0; macro < MacroAutomation::numMacros; ++macro)
    {
        macroAutomation[(size_t) macro] = MacroAutomation::evaluate(keys, macro, (float) automationPhase);
        visualMacroAutomation[(size_t) macro].store(macroAutomation[(size_t) macro], std::memory_order_relaxed);
    }
    visualAutomationPhase.store((float) automationPhase, std::memory_order_relaxed);
}

void SkiftAudioProcessor::emitSeqStep(juce::MidiBuffer& output,
                                               int samplePosition,
                                               double exactStepSamples,
                                               float gate,
                                               const SeqContext& context,
                                               bool followArp)
{
    if (arpSequenceSize <= 0)
        return;

    // The counter runs through the loop: from the clip's loop start (which may lie between steps) to its end,
    // over and over; a step covers the clip from `position` to one step later
    const int passSteps = juce::jmax(1, context.loopSteps);
    const uint64_t stepInPass = arpPatternCounter % (uint64_t) passSteps;
    const double position = context.loopFrom + (double) stepInPass;
    const int stepIndex = juce::jlimit(0, juce::jmax(0, context.steps - 1), (int) std::floor(position + 1.0e-9));
    ++arpPatternCounter;
    visualSeqStep.store(stepIndex, std::memory_order_relaxed);
    visualSeqStepStart.store(position, std::memory_order_relaxed);
    visualArpStep.store(stepIndex, std::memory_order_relaxed);
    seqStepStartSample = arpStreamSample + samplePosition;
    seqStepLengthSamples = exactStepSamples;
    if (stepInPass == 0)
        seqCycleRestarted = true;

    // Chords, notes between steps or a piece: the clip path plays this step's notes
    if (playingClip != nullptr && playingClip->polyphonic)
    {
        seqSlidePending = false;
        clipGate = gate;
        clipAccent = context.accent;
        queueClipStep(samplePosition, position, exactStepSamples);
        return;
    }

    const auto load = [](const std::atomic<float>* value, float fallback)
    {
        return value != nullptr ? value->load(std::memory_order_relaxed) : fallback;
    };

    // The clip's note that starts on this step; none is a rest
    const int noteIndex = playingClip != nullptr ? playingClip->noteStartingAt(stepIndex) : -1;
    if (noteIndex < 0)
    {
        seqSlidePending = false;
        return; // a rest: whatever is sounding keeps its own length
    }
    const auto& clipNote = playingClip->clip.notes[(size_t) noteIndex];
    float lengthSteps = (float) clipNote.length;

    // The pattern plays from the lowest held key
    const auto& root = lowestArpStep();
    const int note = juce::jlimit(0, 127, root.outputNote + clipNote.pitch);

    // Step velocity scales how hard the key was played (0.8 = as played)
    float velocity = juce::jlimit(0.02f, 1.0f, root.velocity * clipNote.velocity / 0.8f);
    int ratchet = 1;
    if (context.linkFxLanes && ! followArp)
    {
        // Lanes shared with the FX-Sequencer: TIME -> ratchet, HOLD -> tie, BEND -> pitch dive. The lanes have
        // seqSteps steps and a clip may be longer, so a long clip goes round the lanes again.
        const auto lane = (size_t) (stepIndex % seqSteps);
        ratchet = GlitchStepEngine::getRatchetCount(load(fxTimeParams[lane], 0.0f), context.timeSet);
        if (load(fxHoldParams[lane], 0.0f) > 0.5f)
            lengthSteps += 1.0f;

        const float bend = load(fxBendParams[lane], 0.0f);
        if (std::abs(bend) > 0.01f)
        {
            arpBendAmount = bend * context.bendRange;
            arpBendPosition = 0.0;
            arpBendLength = exactStepSamples;
        }
    }

    // Acid-style step flags. ACCENT: the step hits harder, the others step back (FLT VEL turns that
    // into filter movement). SLIDE: the note is held into the next step, which then starts legato
    // (the same pitch is simply tied), so a mono / legato voice glides instead of retriggering.
    const bool accented = clipNote.accent;
    velocity = accented ? juce::jmin(1.0f, velocity + context.accent * 0.6f)
                        : juce::jmax(0.02f, velocity * (1.0f - context.accent * 0.35f));
    const bool slideOut = clipNote.slide;
    const bool slideIn = seqSlidePending && (followArp ? followActive : activeArpNote >= 0);
    seqSlidePending = slideOut;

    // A one-step note is shortened by GATE like the arpeggiator's; longer notes add whole steps in front of that
    double durationSamples = lengthSteps >= 1.0f
        ? ((double) lengthSteps - 1.0 + (double) gate) * exactStepSamples
        : (double) lengthSteps * (double) gate * exactStepSamples;
    if (slideOut)
    {
        ratchet = 1;
        durationSamples = (std::ceil((double) lengthSteps) + 0.5) * exactStepSamples;
    }

    if (followArp)
    {
        // Follow SEQ: the step does not sound itself. Its note becomes the arpeggio's root, and the
        // arpeggio starts over on it (a slide carries the running arpeggio on, legato, to the new pitch)
        stopActiveArpNote(output, samplePosition);
        ratchetRemaining = 0;
        const auto stepStart = arpStreamSample + samplePosition;
        followTranspose = note - root.outputNote;
        followVelocity = velocity;
        // The arpeggio fills the step's whole length (HOLD and longer notes included); GATE shortens each of its notes
        const double followSamples = slideOut ? durationSamples : (double) lengthSteps * exactStepSamples;
        followUntilSample = stepStart + juce::jmax<int64_t>(1, (int64_t) std::llround(followSamples));
        if (! slideIn)
        {
            stopArpLayerNote(output, samplePosition);
            followCounter = 0;
            followNextSample = (double) stepStart;
        }
        followActive = true;
        visualArpNote.store(note, std::memory_order_relaxed);
        return;
    }

    if (slideIn && activeArpNote == note)
    {
        activeArpNoteOffSample = arpStreamSample + samplePosition + juce::jmax<int64_t>(1, (int64_t) std::llround(durationSamples));
        ratchetRemaining = 0;
        return;
    }

    // If the arp's own voice still holds this note, end it first: a note must never be started twice in a row
    if (arpLayerNote == note && arpLayerChannel == root.channel)
        stopArpLayerNote(output, samplePosition);

    if (slideIn)
    {
        // New note first, then the old one's release: the voice sees an overlap
        const int previousNote = activeArpNote, previousChannel = activeArpChannel;
        output.addEvent(juce::MidiMessage::noteOn(root.channel, note, velocity), samplePosition);
        output.addEvent(juce::MidiMessage::noteOff(previousChannel, previousNote), samplePosition);
    }
    else
    {
        stopActiveArpNote(output, samplePosition);
        output.addEvent(juce::MidiMessage::noteOn(root.channel, note, velocity), samplePosition);
    }

    ratchetRemaining = 0;
    if (ratchet > 1)
    {
        ratchetIntervalSamples = exactStepSamples / (double) ratchet;
        durationSamples = ratchetIntervalSamples * (double) gate;
        ratchetRemaining = ratchet - 1;
        nextRatchetSample = (double) (arpStreamSample + samplePosition) + ratchetIntervalSamples;
        ratchetGateSamples = juce::jmax<int64_t>(1, (int64_t) std::llround(durationSamples));
        ratchetNote = note;
        ratchetChannel = root.channel;
        ratchetVelocity = velocity * 0.85f;
    }

    activeArpNote = note;
    activeArpChannel = root.channel;
    activeArpNoteOffSample = arpStreamSample + samplePosition + juce::jmax<int64_t>(1, (int64_t) std::llround(durationSamples));

    visualArpNote.store(note, std::memory_order_relaxed);
    const int wp = visualArpHistoryWrite.load(std::memory_order_relaxed);
    visualArpHistory[(size_t) (wp & 15)].store(note, std::memory_order_relaxed);
    visualArpHistoryWrite.store((wp + 1) & 15, std::memory_order_relaxed);
}

bool SkiftAudioProcessor::updateArpNoteState(const juce::MidiMessage& message,
                                                       bool latchEnabled,
                                                       bool& startedNewLatchedChord)
{
    if (message.isAllNotesOff() || message.isAllSoundOff())
    {
        const int channelIndex = juce::jlimit(0, 15, message.getChannel() - 1);
        const int firstSlot = channelIndex * 128;

        for (int note = 0; note < 128; ++note)
        {
            physicalArpNotes[(size_t) (firstSlot + note)] = {};
            latchedArpNotes[(size_t) (firstSlot + note)] = {};
        }

        arpSustainDown[(size_t) channelIndex] = false;
        startedNewLatchedChord = false;
        return true;
    }

    if (message.isNoteOn())
    {
        const bool startsNewChord = latchEnabled && !hasPhysicalArpKeysDown();

        if (startsNewChord)
        {
            latchedArpNotes.fill({});
            startedNewLatchedChord = true;
        }

        const int slot = arpNoteSlot(message.getChannel(), message.getNoteNumber());
        auto& physical = physicalArpNotes[(size_t) slot];
        physical.pressCount = (uint16_t) juce::jmin<int>((int) physical.pressCount + 1, 65535);
        physical.sustained = false;
        physical.velocity = message.getFloatVelocity();
        physical.order = ++arpNoteOrderCounter;

        if (latchEnabled)
            latchedArpNotes[(size_t) slot] = physical;

        return true;
    }

    if (message.isNoteOff())
    {
        auto& physical = physicalArpNotes[(size_t) arpNoteSlot(message.getChannel(), message.getNoteNumber())];

        if (physical.pressCount > 0)
            --physical.pressCount;

        if (physical.pressCount == 0)
        {
            const int channelIndex = juce::jlimit(0, 15, message.getChannel() - 1);

            if (arpSustainDown[(size_t) channelIndex])
                physical.sustained = true;
            else
                physical = {};
        }

        return true;
    }

    if (message.isController() && message.getControllerNumber() == 64)
    {
        const int channelIndex = juce::jlimit(0, 15, message.getChannel() - 1);
        const bool isDown = message.getControllerValue() >= 64;
        arpSustainDown[(size_t) channelIndex] = isDown;

        if (!isDown)
        {
            const int firstSlot = channelIndex * 128;

            for (int note = 0; note < 128; ++note)
            {
                auto& state = physicalArpNotes[(size_t) (firstSlot + note)];

                if (state.pressCount == 0 && state.sustained)
                    state = {};
            }
        }

        return true;
    }

    return false;
}

juce::StringArray SkiftAudioProcessor::getChordTypeNames()
{
    return {
        "Major", "Minor", "Power 5th", "Octaves",
        "Sus2", "Sus4", "Maj7", "Min7",
        "Dom7", "Min9", "Maj9", "Add9",
        "Min11", "Dim7", "Aug", "Techno Min",
        "Quartal", "Dark Phryg"
    };
}

void SkiftAudioProcessor::resetChordGenerator() noexcept
{
    for (auto& e : activeChordEntries)
        e = {};
    chordNoteRefCounts.fill(0);
}

void SkiftAudioProcessor::processChordGenerator(juce::MidiBuffer& midiMessages)
{
    const bool chordOn = parameterCache.get("CHORD_ENABLE", 0.0f) >= 0.5f;
    const int chordType = juce::jlimit(0, 17, (int) parameterCache.get("CHORD_TYPE", 0.0f));

    // Check if any expanded chord notes are currently active (must still release cleanly if turned off mid-note)
    bool hasActive = false;
    for (const auto& e : activeChordEntries)
        if (e.count > 0) { hasActive = true; break; }

    if (! chordOn && ! hasActive)
        return;

    struct ChordIntervals { std::array<int, 5> semi; int len; };
    static constexpr std::array<ChordIntervals, 18> kChords {{
        { { 0,  4,  7,  0,  0 }, 3 }, // Major
        { { 0,  3,  7,  0,  0 }, 3 }, // Minor
        { { 0,  7, 12,  0,  0 }, 3 }, // Power 5th
        { { 0, 12, 24,  0,  0 }, 3 }, // Octaves
        { { 0,  2,  7,  0,  0 }, 3 }, // Sus2
        { { 0,  5,  7,  0,  0 }, 3 }, // Sus4
        { { 0,  4,  7, 11,  0 }, 4 }, // Maj7
        { { 0,  3,  7, 10,  0 }, 4 }, // Min7
        { { 0,  4,  7, 10,  0 }, 4 }, // Dom7
        { { 0,  3,  7, 10, 14 }, 5 }, // Min9
        { { 0,  4,  7, 11, 14 }, 5 }, // Maj9
        { { 0,  4,  7, 14,  0 }, 4 }, // Add9
        { { 0,  3,  7, 10, 17 }, 5 }, // Min11
        { { 0,  3,  6,  9,  0 }, 4 }, // Dim7
        { { 0,  4,  8,  0,  0 }, 3 }, // Aug
        { { 0,  3,  7, 10, 12 }, 5 }, // Techno Min
        { { 0,  5, 10, 15,  0 }, 4 }, // Quartal
        { { 0,  1,  7, 10,  0 }, 4 }  // Dark Phryg
    }};

    const auto slotOf = [](int ch, int note) noexcept -> size_t
    {
        return (size_t) (juce::jlimit(0, 15, ch - 1) * 128 + juce::jlimit(0, 127, note));
    };

    const auto releaseEntry = [&](ActiveChordEntry& entry, int samplePos)
    {
        for (int i = 0; i < entry.count; ++i)
        {
            const int n = entry.notes[(size_t) i];
            if (n < 0 || n > 127)
                continue;
            const size_t sl = slotOf(entry.channel, n);
            if (chordNoteRefCounts[sl] > 0)
            {
                if (--chordNoteRefCounts[sl] == 0)
                    chordOutputBuffer.addEvent(juce::MidiMessage::noteOff(entry.channel, n), samplePos);
            }
            else
            {
                chordOutputBuffer.addEvent(juce::MidiMessage::noteOff(entry.channel, n), samplePos);
            }
        }
        entry = {};
    };

    chordOutputBuffer.clear();

    for (const auto metadata : midiMessages)
    {
        const auto msg = metadata.getMessage();
        const int pos = metadata.samplePosition;

        if (msg.isAllNotesOff() || msg.isAllSoundOff())
        {
            resetChordGenerator();
            chordOutputBuffer.addEvent(msg, pos);
            continue;
        }

        if (msg.isNoteOn())
        {
            const int ch = msg.getChannel();
            const int root = msg.getNoteNumber();
            const float vel = msg.getFloatVelocity();

            // Release any prior active chord bound to the exact same (ch, root)
            for (auto& e : activeChordEntries)
                if (e.count > 0 && e.channel == ch && e.rootNote == root)
                    releaseEntry(e, pos);

            if (! chordOn)
            {
                chordOutputBuffer.addEvent(msg, pos);
                continue;
            }

            // Find a free slot (fallback: steal slot 0 cleanly)
            ActiveChordEntry* target = nullptr;
            for (auto& e : activeChordEntries)
                if (e.count == 0) { target = &e; break; }
            if (target == nullptr)
            {
                releaseEntry(activeChordEntries[0], pos);
                target = &activeChordEntries[0];
            }

            const auto& def = kChords[(size_t) chordType];
            target->channel = ch;
            target->rootNote = root;
            target->count = 0;
            for (int i = 0; i < def.len; ++i)
            {
                const int n = root + def.semi[(size_t) i];
                if (n < 0 || n > 127)
                    continue;
                target->notes[(size_t) target->count++] = n;
                const size_t sl = slotOf(ch, n);
                if (chordNoteRefCounts[sl] < 255)
                    ++chordNoteRefCounts[sl];
                chordOutputBuffer.addEvent(juce::MidiMessage::noteOn(ch, n, vel), pos);
            }
            continue;
        }

        if (msg.isNoteOff())
        {
            const int ch = msg.getChannel();
            const int root = msg.getNoteNumber();
            bool matched = false;
            for (auto& e : activeChordEntries)
            {
                if (e.count > 0 && e.channel == ch && e.rootNote == root)
                {
                    releaseEntry(e, pos);
                    matched = true;
                    break;
                }
            }
            if (! matched)
                chordOutputBuffer.addEvent(msg, pos);
            continue;
        }

        chordOutputBuffer.addEvent(msg, pos);
    }

    midiMessages.swapWith(chordOutputBuffer);
}

void SkiftAudioProcessor::processArpeggiator(juce::MidiBuffer& midiMessages, int numSamples)
{
    // The newest SEQ clip, claimed before it is used: the message side never frees the claimed clip, and if a
    // newer one arrived before the claim was made the claim moves to that one (see setSeqClip)
    const auto* clip = seqClipForAudio.load(std::memory_order_seq_cst);
    for (;;)
    {
        seqClipInUse.store(clip, std::memory_order_seq_cst);
        const auto* newest = seqClipForAudio.load(std::memory_order_seq_cst);
        if (newest == clip)
            break;
        clip = newest;
    }
    playingClip = clip;

    // The arpeggiator and the pattern sequencer each have their own ON. With both on, the arpeggio plays
    // on top of the pattern as a second voice with its own note value, so a slow pattern can be filled in
    // by a fast arpeggio (or the other way round).
    const bool seqOn = parameterCache.find("ARPSEQ_ON")->load() >= 0.5f;
    const bool arpOn = parameterCache.find("ARP_ENABLE")->load() >= 0.5f;
    const bool arpEnabled = seqOn || arpOn;
    // A clip with chords, notes between steps or a written-out piece plays on the clip path. With the ARP on,
    // Follow SEQ has the arpeggio run on the notes it sounds (the clip itself goes silent); Layer plays beside it
    const bool polyClip = seqOn && playingClip != nullptr && playingClip->polyphonic;
    const bool followMode = juce::roundToInt(parameterCache.get("ARPSEQ_COMBINE", 0.0f)) == 1;
    const bool clipArp = polyClip && arpOn && followMode;
    const bool arpLayered = seqOn && arpOn && ! clipArp;
    // With both on, Follow SEQ plays the arpeggio on the sequencer's steps instead of beside them
    const bool followSeq = arpLayered && juce::roundToInt(parameterCache.get("ARPSEQ_COMBINE", 0.0f)) == 1;
    if (! followSeq)
        followActive = false;
    // LATCH acts on the held keys, which ARP and SEQ both play from, so it stays one setting.
    const bool latchEnabled = parameterCache.find("ARP_LATCH")->load() >= 0.5f;
    // The main clock is the sequencer's while it runs, with its own SYNC, RETRIG, RATE, MULTIPLY and METER;
    // the arp keeps its own for the arp alone and for its layer on top of the sequencer
    const auto clockSetting = [this, seqOn](const char* seqId, const char* arpId, float fallback)
    {
        return parameterCache.get(seqOn ? seqId : arpId, fallback);
    };
    const bool syncEnabled = clockSetting("ARPSEQ_SYNC", "ARP_SYNC", 1.0f) >= 0.5f;
    const bool retriggerEnabled = clockSetting("ARPSEQ_RETRIGGER", "ARP_RETRIGGER", 1.0f) >= 0.5f;
    const bool arpSync = parameterCache.get("ARP_SYNC", 1.0f) >= 0.5f;
    const bool arpRetrigger = parameterCache.get("ARP_RETRIGGER", 1.0f) >= 0.5f;
    const int octaves = juce::jlimit(1, 4, (int) parameterCache.find("ARP_OCTAVES")->load());
    const int pattern = juce::jlimit(0, 6, (int) parameterCache.find("ARP_PATTERN")->load());
    const int progression = parameterCache.find("ARP_PROGRESSION") != nullptr
        ? juce::jlimit(0, 3, (int) parameterCache.find("ARP_PROGRESSION")->load())
        : 0;
    const int restartChoice = parameterCache.find("ARP_RESTART") != nullptr
        ? juce::jlimit(0, 11, (int) parameterCache.find("ARP_RESTART")->load())
        : 0;
    static constexpr std::array<int, 12> kRestartCounts { 0, 3, 4, 5, 6, 7, 8, 10, 12, 16, 24, 32 };
    const int restartSteps = kRestartCounts[(size_t) restartChoice];
    // The ARP's swing; the main clock swings with the sequencer's own while the sequencer runs it
    const float swing = parameterCache.find("ARP_SWING") != nullptr
        ? juce::jlimit(0.0f, 1.0f, parameterCache.find("ARP_SWING")->load())
        : 0.0f;
    const float mainSwing = seqOn ? juce::jlimit(0.0f, 1.0f, parameterCache.get("ARPSEQ_SWING", 0.0f)) : swing;
    const float clockMultiply = juce::jlimit(0.5f, 2.0f, clockSetting("ARPSEQ_MULTIPLY", "ARP_MULTIPLY", 1.0f));
    const float arpMultiply = juce::jlimit(0.5f, 2.0f, parameterCache.get("ARP_MULTIPLY", 1.0f));
    // The ARP's gate; SEQ steps use the sequencer's own while the sequencer runs
    const float gate = juce::jlimit(0.05f, 0.95f, parameterCache.find("ARP_GATE")->load());
    const float seqGate = juce::jlimit(0.05f, 0.95f, parameterCache.get("ARPSEQ_GATE", 0.55f));
    const int blockSamples = juce::jmax(0, numSamples);

    // Pattern sequencer: replaces the arpeggio order with the drawn 16-step pattern
    const auto rawOr = [this](const char* id, float fallback) { return parameterCache.get(id, fallback); };
    const bool seqEnabled = seqOn;
    SeqContext seqContext;
    seqContext.steps = playingClip != nullptr ? playingClip->clip.stepCount() : 16;
    seqContext.loopFrom = playingClip != nullptr ? playingClip->clip.loopFrom() : 0.0;
    seqContext.loopSteps = playingClip != nullptr ? playingClip->clip.loopSteps() : seqContext.steps;
    seqContext.linkFxLanes = rawOr("ARPSEQ_LINK", 1.0f) >= 0.5f;
    seqContext.bendRange = rawOr("GLITCH_BEND", 2.0f);
    seqContext.accent = rawOr("ARPSEQ_ACCENT", 0.5f);
    seqContext.timeSet = (int) rawOr("GLITCH_TIME_SET", 0.0f);

    arpBendActive = false;
    if ((int) arpBendBuffer.size() < blockSamples)
    {
        arpBendBuffer.resize((size_t) blockSamples, 0.0f);
        combinedPitchBuffer.resize((size_t) blockSamples, 0.0f);
    }

    if (!arpEnabled)
    {
        ratchetRemaining = 0;
        arpBendLength = 0.0;
        visualSeqStep.store(-1, std::memory_order_relaxed);
        if (wasArpEnabled)
        {
            arpOutputBuffer.clear();
            stopActiveArpNote(arpOutputBuffer, 0);
            stopArpLayerNote(arpOutputBuffer, 0);
            stopClipVoices(arpOutputBuffer, 0);
            visualSeqPosition.store(-1.0, std::memory_order_relaxed);

            for (int channel = 0; channel < 16; ++channel)
                if (arpSustainDown[(size_t) channel])
                    arpOutputBuffer.addEvent(juce::MidiMessage::controllerEvent(channel + 1, 64, 127), 0);

            for (int slot = 0; slot < (int) physicalArpNotes.size(); ++slot)
            {
                const auto& state = physicalArpNotes[(size_t) slot];

                if (!state.isHeld())
                    continue;

                const int channel = slot / 128 + 1;
                const int note = slot % 128;
                arpOutputBuffer.addEvent(juce::MidiMessage::noteOn(channel, note, state.velocity), 0);

                if (state.pressCount == 0 && state.sustained)
                    arpOutputBuffer.addEvent(juce::MidiMessage::noteOff(channel, note), 0);
            }

            arpOutputBuffer.addEvents(midiMessages, 0, -1, 0);
        }

        bool ignoredNewChord = false;

        for (const auto metadata : midiMessages)
            updateArpNoteState(metadata.getMessage(), false, ignoredNewChord);

        latchedArpNotes.fill({});
        arpSequenceSize = 0;
        expectedArpPpqValid = false;
        previousArpTransportPlaying = false;

        if (wasArpEnabled)
        {
            midiMessages.clear();
            midiMessages.addEvents(arpOutputBuffer, 0, -1, 0);
        }

        wasArpEnabled = false;
        previousArpLatch = false;
        previousArpSync = syncEnabled;
        arpStreamSample += blockSamples;
        return;
    }

    arpOutputBuffer.clear();
    if (! arpLayered)
        stopArpLayerNote(arpOutputBuffer, 0);   // the arp was switched off while its note sounded
    if (! polyClip)
        stopClipVoices(arpOutputBuffer, 0);   // the steps again, or SEQ off: the clip path's notes end
    if (clipVoicesAudible == clipArp)
    {
        // The ARP takes the clip's notes over, or hands them back: the clip keeps its place, only what
        // sounds changes (the notes ringing now end; from the next one on the other side plays)
        for (auto& voice : clipVoices)
            if (voice.note >= 0)
            {
                if (clipVoicesAudible)
                    arpOutputBuffer.addEvent(juce::MidiMessage::noteOff(voice.channel, voice.note), 0);
                else
                    voice.note = -1;   // never sounded: nothing to end later
            }
        if (clipArpNote >= 0)
            arpOutputBuffer.addEvent(juce::MidiMessage::noteOff(clipArpChannel, clipArpNote), 0);
        clipArpNote = -1;
        clipArpNextSample = (double) arpStreamSample;
        clipVoicesAudible = ! clipArp;
    }

    const bool enablingArp = !wasArpEnabled;
    const bool syncChanged = wasArpEnabled && syncEnabled != previousArpSync;

    if (enablingArp)
    {
        for (int channel = 0; channel < 16; ++channel)
            if (arpSustainDown[(size_t) channel])
                arpOutputBuffer.addEvent(juce::MidiMessage::controllerEvent(channel + 1, 64, 0), 0);

        for (int slot = 0; slot < (int) physicalArpNotes.size(); ++slot)
        {
            if (!physicalArpNotes[(size_t) slot].isHeld())
                continue;

            arpOutputBuffer.addEvent(juce::MidiMessage::noteOff(slot / 128 + 1, slot % 128), 0);
        }
    }

    const bool autoPlayEnabled = arpSeqAutoPlay.load(std::memory_order_relaxed);
    const bool autoPlayStopped = ! autoPlayEnabled && previousArpAutoPlay;
    const bool autoPlayStarted = autoPlayEnabled && ! previousArpAutoPlay;
    previousArpAutoPlay = autoPlayEnabled;

    // Update the auto-play root note whenever the user taps any MIDI note
    for (const auto metadata : midiMessages)
    {
        const auto msg = metadata.getMessage();
        if (msg.isNoteOn())
            arpSeqAutoPlayNote.store(juce::jlimit(24, 84, msg.getNoteNumber()), std::memory_order_relaxed);
    }

    const bool latchWasReleased = !latchEnabled && previousArpLatch;

    if (latchEnabled && !previousArpLatch)
        copyPhysicalNotesToLatch();
    else if (latchWasReleased)
        latchedArpNotes.fill({});

    // The sequencer alone only needs the held keys sorted low to high (it plays from the lowest one);
    // with the arp on as well, the arpeggio's own order is built for it
    const auto rebuildSequence = [&]
    {
        if (seqEnabled && ! arpOn)
            rebuildArpSequence(latchEnabled, 1, 0, 0);
        else
            rebuildArpSequence(latchEnabled, octaves, pattern, progression);
    };
    rebuildSequence();

    if ((latchWasReleased || autoPlayStopped) && arpSequenceSize == 0)
    {
        stopActiveArpNote(arpOutputBuffer, 0);
        stopArpLayerNote(arpOutputBuffer, 0);
        stopClipVoices(arpOutputBuffer, 0);
    }

    // The main clock is the sequencer's when it is on (its own note value, or the arp's with "As ARP")
    const int arpDivisionChoice = (int) parameterCache.find("ARP_DIVISION")->load();
    const double arpOwnStepPpq = arpDivisionPpq((float) arpDivisionChoice);
    const double divisionStepPpq = seqOn
        ? getSeqDivisionQuarters((int) parameterCache.get("ARPSEQ_DIVISION", 0.0f), arpDivisionChoice)
        : arpOwnStepPpq;
    const double sampleRate = juce::jmax(1.0, getSampleRate());
    const float freeRate = juce::jlimit(1.0f, 24.0f, clockSetting("ARPSEQ_RATE", "ARP_RATE", 8.0f));
    const float arpFreeRate = juce::jlimit(1.0f, 24.0f, parameterCache.get("ARP_RATE", 8.0f));

    juce::Optional<juce::AudioPlayHead::PositionInfo> position;

    if (auto* playHead = getPlayHead())
        position = playHead->getPosition();

    bool transportPlaying = false;
    bool hasValidTempo = false;
    bool hasValidPpq = false;
    double blockStartPpq = 0.0;
    double bpm = lastKnownArpBpm;

    if (position)
    {
        transportPlaying = position->getIsPlaying();

        if (const auto hostBpm = position->getBpm(); hostBpm && *hostBpm > 0.0)
        {
            bpm = *hostBpm;
            lastKnownArpBpm = bpm;
            hasValidTempo = true;
        }

        if (const auto hostPpq = position->getPpqPosition())
        {
            blockStartPpq = *hostPpq;
            hasValidPpq = std::isfinite(blockStartPpq);
        }
    }

    const bool useHostGrid = syncEnabled && transportPlaying && hasValidTempo && hasValidPpq;
    const bool layerHostGrid = arpSync && transportPlaying && hasValidTempo && hasValidPpq;

    // Bar meter: with SYNC on, the pattern restarts on the first step at or after every bar line
    const int arpMeter = (int) clockSetting("ARPSEQ_METER", "ARP_METER", 0.0f);
    const bool pieceOn = seqOn && playingClip != nullptr && playingClip->clip.piece;   // a piece ignores METER
    const double arpBarQ = syncEnabled && ! pieceOn ? BarMeter::barQuarters(arpMeter, hostMeterNumerator, hostMeterDenominator) : 0.0;
    const bool arpMeterActive = arpBarQ > 0.0;
    const double arpBarOrigin = arpMeter == BarMeter::host ? hostLastBarStartPpq : 0.0;
    const double samplesPerQuarter = sampleRate * 60.0 / juce::jmax(1.0, bpm);
    const double ppqPerSample = 1.0 / samplesPerQuarter;
    const double scaledDivisionPpq = divisionStepPpq / (double) clockMultiply;
    const double exactStepSamples = juce::jmax(1.0,
        syncEnabled ? samplesPerQuarter * scaledDivisionPpq
                    : (sampleRate / (double) freeRate) / (double) clockMultiply);
    // The arp's own clock while it plays on top of the sequencer: its own SYNC, RATE and MULTIPLY
    const double layerDivisionPpq = arpOwnStepPpq / (double) arpMultiply;
    const double layerStepSamples = juce::jmax(1.0, arpSync ? samplesPerQuarter * layerDivisionPpq
                                                            : (sampleRate / (double) arpFreeRate) / (double) arpMultiply);
    const bool transportChanged = syncEnabled && transportPlaying != previousArpTransportPlaying;
    const double ppqDiscontinuityTolerance = juce::jmax(2.0 * ppqPerSample, 1.0 / 192.0);
    const bool ppqDiscontinuity = useHostGrid && expectedArpPpqValid
        && std::abs(blockStartPpq - expectedArpPpq) > ppqDiscontinuityTolerance;
    const bool clockDiscontinuity = syncChanged || transportChanged || ppqDiscontinuity;

    if (clockDiscontinuity)
    {
        stopActiveArpNote(arpOutputBuffer, 0);
        stopArpLayerNote(arpOutputBuffer, 0);
        stopClipVoices(arpOutputBuffer, 0);

        if (retriggerEnabled)
        {
            arpPatternCounter = 0;
            arpBarPosQuarters = 0.0;
        }
        if (arpRetrigger)
            arpLayerCounter = 0;

        expectedArpPpqValid = false;
    }

    // A new step length (division, MULTIPLY or RATE) starts on the next step of the new grid, counted from
    // the step now playing, instead of after that step has run its old length (a 1/1 step is a whole bar)
    if (! useHostGrid && freeStepScheduledSamples > 0.0
        && std::abs(exactStepSamples - freeStepScheduledSamples) > 0.5)
    {
        const double origin = juce::jmin(lastFreeArpStepSample, (double) arpStreamSample);
        const double elapsed = (double) arpStreamSample - origin;
        const double steps = juce::jmax(1.0, std::ceil(elapsed / exactStepSamples - 1.0e-9));
        nextFreeArpStepSample = origin + steps * exactStepSamples;
        if (! retriggerEnabled)
            arpPatternCounter += (uint64_t) (steps - 1.0);
        if (arpMeterActive)
            arpBarPosQuarters += steps * scaledDivisionPpq - freeStepScheduledPpq;
        // The note of the step now playing ends by the new step at the latest
        const auto nextStep = juce::jmax<int64_t>(arpStreamSample, (int64_t) std::llround(nextFreeArpStepSample));
        if (activeArpNoteOffSample > nextStep)
            activeArpNoteOffSample = nextStep;
        if (followUntilSample > nextStep)
            followUntilSample = nextStep;
    }
    freeStepScheduledSamples = useHostGrid ? 0.0 : exactStepSamples;
    freeStepScheduledPpq = scaledDivisionPpq;

    if (!useHostGrid)
    {
        if ((enablingArp || clockDiscontinuity) && retriggerEnabled)
        {
            nextFreeArpStepSample = (double) arpStreamSample;
            lastFreeArpStepSample = (double) arpStreamSample;
            arpPatternCounter = 0;
            arpBarPosQuarters = 0.0;
        }
        else if (nextFreeArpStepSample < (double) arpStreamSample - 0.5)
        {
            const auto skipped = (uint64_t) (std::floor(
                ((double) arpStreamSample - 0.5 - nextFreeArpStepSample) / exactStepSamples) + 1.0);
            nextFreeArpStepSample += (double) skipped * exactStepSamples;

            if (!retriggerEnabled)
                arpPatternCounter += skipped;
        }
    }

    // PLAY starts the pattern from its first step, like a transport start. Its note is not a MIDI note, so
    // RETRIG never sees it. On the host grid the step still lands on the host's next grid line.
    if (autoPlayStarted)
    {
        stopActiveArpNote(arpOutputBuffer, 0);
        stopArpLayerNote(arpOutputBuffer, 0);
        stopClipVoices(arpOutputBuffer, 0);
        ratchetRemaining = 0;
        followActive = false;
        seqSlidePending = false;
        arpPatternCounter = 0;
        arpBarPosQuarters = 0.0;
        arpLayerCounter = 0;
        if (! useHostGrid)
        {
            nextFreeArpStepSample = (double) arpStreamSample;
            lastFreeArpStepSample = (double) arpStreamSample;
        }
        if (! layerHostGrid)
            nextFreeArpLayerStepSample = (double) arpStreamSample;
    }

    if (! layerHostGrid && (enablingArp || clockDiscontinuity) && arpRetrigger)
    {
        nextFreeArpLayerStepSample = (double) arpStreamSample;
        arpLayerCounter = 0;
    }

    // The layer's free clock: started with the layer, and caught up if it fell behind
    if (arpLayered && ! layerHostGrid)
    {
        if (! wasArpLayered)
        {
            // Join the sequencer's grid: count whole layer steps from the sequencer's latest step, so an
            // ARP switched on mid-step lands where it would have been had it run all along
            const double origin = juce::jmin(lastFreeArpStepSample, (double) arpStreamSample);
            const double behind = (double) arpStreamSample - origin;
            const double stepsBehind = std::ceil(behind / layerStepSamples - 1.0e-9);
            nextFreeArpLayerStepSample = origin + stepsBehind * layerStepSamples;
            arpLayerCounter = (uint64_t) juce::jmax(0.0, stepsBehind);
        }
        else if (nextFreeArpLayerStepSample < (double) arpStreamSample - 0.5)
        {
            const auto skipped = (uint64_t) (std::floor(
                ((double) arpStreamSample - 0.5 - nextFreeArpLayerStepSample) / layerStepSamples) + 1.0);
            nextFreeArpLayerStepSample += (double) skipped * layerStepSamples;
            if (! arpRetrigger)
                arpLayerCounter += skipped;
        }
    }
    wasArpLayered = arpLayered;

    // The layer on the host grid: its own ordinal and tick, like the main clock's below
    int64_t layerGridOrdinal = 0;
    int layerTickSample = blockSamples;
    const auto updateLayerTickSample = [&]
    {
        const double swingOffsetSamples = ((layerGridOrdinal & 1) != 0) ? (layerStepSamples * (double) swing * 0.36) : 0.0;
        layerTickSample = (int) std::llround(((double) layerGridOrdinal * layerDivisionPpq - blockStartPpq)
                                             * samplesPerQuarter + swingOffsetSamples);
    };
    if (arpLayered && layerHostGrid)
    {
        layerGridOrdinal = (int64_t) std::ceil((blockStartPpq - 0.5 * ppqPerSample) / layerDivisionPpq) - 1;
        updateLayerTickSample();
        while (layerTickSample < 0)
        {
            ++layerGridOrdinal;
            updateLayerTickSample();
        }
    }

    int64_t hostGridOrdinal = 0;
    int hostTickSample = blockSamples;

    const auto updateHostTickSample = [&]
    {
        const double swingOffsetSamples = ((hostGridOrdinal & 1) != 0)
            ? (exactStepSamples * (double) mainSwing * 0.36)
            : 0.0;
        hostTickSample = (int) std::llround(
            ((double) hostGridOrdinal * scaledDivisionPpq - blockStartPpq)
            * samplesPerQuarter + swingOffsetSamples);
    };

    if (useHostGrid)
    {
        hostGridOrdinal = (int64_t) std::ceil(
            (blockStartPpq - 0.5 * ppqPerSample) / scaledDivisionPpq) - 1;
        updateHostTickSample();

        while (hostTickSample < 0)
        {
            ++hostGridOrdinal;
            updateHostTickSample();
        }
    }

    auto eventIterator = midiMessages.cbegin();
    const auto eventEnd = midiMessages.cend();

    for (int sample = 0; sample < blockSamples; ++sample)
    {
        const int64_t absoluteSample = arpStreamSample + sample;

        if (activeArpNoteOffSample >= 0 && activeArpNoteOffSample <= absoluteSample)
            stopActiveArpNote(arpOutputBuffer, sample);
        if (arpLayerNoteOffSample >= 0 && arpLayerNoteOffSample <= absoluteSample)
            stopArpLayerNote(arpOutputBuffer, sample);

        // Ratchet repeats inside the current pattern step
        if (ratchetRemaining > 0 && nextRatchetSample <= (double) absoluteSample + 0.5)
        {
            stopActiveArpNote(arpOutputBuffer, sample);
            arpOutputBuffer.addEvent(juce::MidiMessage::noteOn(ratchetChannel, ratchetNote, ratchetVelocity), sample);
            activeArpNote = ratchetNote;
            activeArpChannel = ratchetChannel;
            activeArpNoteOffSample = absoluteSample + ratchetGateSamples;
            nextRatchetSample += ratchetIntervalSamples;
            --ratchetRemaining;
        }

        // BEND lane: the step starts off-pitch and falls onto the note
        float bendNow = 0.0f;
        if (arpBendLength > 0.0)
        {
            const float remaining = (float) (1.0 - arpBendPosition / arpBendLength);
            bendNow = arpBendAmount * remaining * remaining;
            arpBendActive = true;
            if (++arpBendPosition >= arpBendLength)
                arpBendLength = 0.0;
        }
        arpBendBuffer[(size_t) sample] = bendNow;

        bool hadEffectiveNotes = false;
        bool capturedEffectiveState = false;
        bool noteSetChanged = false;
        bool startedNewLatchedChord = false;

        while (eventIterator != eventEnd)
        {
            const auto metadata = *eventIterator;
            const int eventSample = juce::jlimit(0, juce::jmax(0, blockSamples - 1), metadata.samplePosition);

            if (eventSample != sample)
                break;

            const auto message = metadata.getMessage();
            const bool trackedMessage = message.isNoteOn()
                || message.isNoteOff()
                || message.isAllNotesOff()
                || message.isAllSoundOff()
                || (message.isController() && message.getControllerNumber() == 64);

            if (trackedMessage)
            {
                if (!capturedEffectiveState)
                {
                    hadEffectiveNotes = hasEffectiveArpNotes(latchEnabled);
                    capturedEffectiveState = true;
                }

                noteSetChanged |= updateArpNoteState(message, latchEnabled, startedNewLatchedChord);
            }

            if (!trackedMessage || message.isAllNotesOff() || message.isAllSoundOff())
                arpOutputBuffer.addEvent(message, sample);

            ++eventIterator;
        }

        if (noteSetChanged)
        {
            rebuildSequence();
            const bool hasEffectiveNotesNow = hasEffectiveArpNotes(latchEnabled);

            if (!hasEffectiveNotesNow)
            {
                stopActiveArpNote(arpOutputBuffer, sample);
                stopArpLayerNote(arpOutputBuffer, sample);
                stopClipVoices(arpOutputBuffer, sample);
                ratchetRemaining = 0;
                followActive = false;
            }
            else if (!hadEffectiveNotes || startedNewLatchedChord)
            {
                if (retriggerEnabled)
                {
                    arpPatternCounter = 0;
                    arpBarPosQuarters = 0.0;
                    if (!useHostGrid)
                    {
                        nextFreeArpStepSample = (double) absoluteSample;
                        lastFreeArpStepSample = (double) absoluteSample;
                    }
                }
                if (arpRetrigger)
                {
                    arpLayerCounter = 0;
                    if (! layerHostGrid)
                        nextFreeArpLayerStepSample = (double) absoluteSample;
                }
            }
        }

        // The arp on top of the sequencer, on its own clock. Its steps are emitted at the end of this
        // sample, after the sequencer's, so a note the sequencer has just started is not doubled.
        const auto layerStepDue = [&]
        {
            if (! arpLayered || followSeq)
                return false;
            return layerHostGrid ? layerTickSample == sample
                                 : nextFreeArpLayerStepSample <= (double) absoluteSample + 0.5;
        };
        const auto emitLayerStep = [&]
        {
            if (layerHostGrid)
            {
                if (arpSequenceSize > 0)
                {
                    uint64_t counter = arpLayerCounter++;
                    if (! arpRetrigger)
                    {
                        const int64_t period = restartSteps > 0 ? (int64_t) restartSteps : (int64_t) arpSequenceSize;
                        int64_t wrapped = layerGridOrdinal % period;
                        if (wrapped < 0)
                            wrapped += period;
                        counter = (uint64_t) wrapped;
                    }
                    emitArpLayerStep(arpOutputBuffer, sample, counter, pattern, restartSteps, layerStepSamples, gate);
                }
                ++layerGridOrdinal;
                updateLayerTickSample();
            }
            else
            {
                const bool evenStep = (arpLayerCounter & 1u) == 0u;
                const double swung = layerStepSamples * (evenStep ? (1.0 + (double) swing * 0.36) : (1.0 - (double) swing * 0.36));
                if (arpSequenceSize > 0)
                    emitArpLayerStep(arpOutputBuffer, sample, arpLayerCounter, pattern, restartSteps, swung, gate);
                ++arpLayerCounter;
                nextFreeArpLayerStepSample += juce::jmax(1.0, swung);
            }
        };

        if (useHostGrid)
        {
            while (hostTickSample == sample)
            {
                if (arpSequenceSize > 0)
                {
                    if (arpMeterActive)
                    {
                        // The step's place in its bar picks the pattern step
                        const double tickPpq = (double) hostGridOrdinal * scaledDivisionPpq - arpBarOrigin;
                        const double posInBar = tickPpq - std::floor(tickPpq / arpBarQ + 1.0e-9) * arpBarQ;
                        arpPatternCounter = (uint64_t) juce::jmax<int64_t>(0, (int64_t) std::floor(posInBar / scaledDivisionPpq + 1.0e-6));
                    }
                    else if (!retriggerEnabled)
                    {
                        const int64_t period = seqEnabled ? (int64_t) seqContext.loopSteps
                                             : (restartSteps > 0 ? (int64_t) restartSteps : (int64_t) arpSequenceSize);
                        int64_t wrappedOrdinal = hostGridOrdinal % period;
                        if (wrappedOrdinal < 0)
                            wrappedOrdinal += period;
                        arpPatternCounter = (uint64_t) wrappedOrdinal;
                    }

                    if (seqEnabled)
                        emitSeqStep(arpOutputBuffer, sample, exactStepSamples, seqGate, seqContext, followSeq);
                    else
                        emitArpStep(arpOutputBuffer, sample, pattern, restartSteps, exactStepSamples, gate);
                }

                ++hostGridOrdinal;
                updateHostTickSample();
            }
        }
        else
        {
            while (nextFreeArpStepSample <= (double) absoluteSample + 0.5)
            {
                if (arpMeterActive)
                {
                    if (arpBarPosQuarters >= arpBarQ - 1.0e-6)
                    {
                        arpBarPosQuarters = std::fmod(arpBarPosQuarters, arpBarQ);
                        if (arpBarPosQuarters > arpBarQ - 1.0e-6)
                            arpBarPosQuarters = 0.0;
                        arpPatternCounter = 0;
                    }
                    arpBarPosQuarters += scaledDivisionPpq;
                }

                const bool isEvenStep = (arpPatternCounter & 1u) == 0u;
                const double swungStepSamples = exactStepSamples
                    * (isEvenStep ? (1.0 + (double) mainSwing * 0.36) : (1.0 - (double) mainSwing * 0.36));

                if (arpSequenceSize > 0 && seqEnabled)
                    emitSeqStep(arpOutputBuffer, sample, swungStepSamples, seqGate, seqContext, followSeq);
                else if (arpSequenceSize > 0)
                    emitArpStep(arpOutputBuffer, sample, pattern, restartSteps, swungStepSamples, gate);
                else if (!retriggerEnabled)
                    ++arpPatternCounter;

                lastFreeArpStepSample = nextFreeArpStepSample;
                nextFreeArpStepSample += juce::jmax(1.0, swungStepSamples);
            }
        }

        // The clip path: notes due in the playing step start, rung-out ones end; with Follow SEQ the ARP plays them
        if (polyClip)
        {
            serviceClipNotes(arpOutputBuffer, sample);
            if (clipArp && arpSequenceSize > 0)
                stepClipArp(arpOutputBuffer, sample, pattern, octaves, restartSteps, layerStepSamples, gate, swing);
        }

        while (layerStepDue())
            emitLayerStep();

        // Follow SEQ: arpeggio notes at the ARP's own rate, from the start of the step until its note ends
        while (followSeq && followActive && followNextSample <= (double) absoluteSample + 0.5)
        {
            if (followNextSample >= (double) followUntilSample - 0.5)
            {
                followActive = false;
                break;
            }
            const bool evenStep = (followCounter & 1u) == 0u;
            const double swung = layerStepSamples * (evenStep ? (1.0 + (double) swing * 0.36) : (1.0 - (double) swing * 0.36));
            emitFollowStep(arpOutputBuffer, sample, pattern, restartSteps, swung, gate);
            followNextSample += juce::jmax(1.0, swung);
        }
    }

    if (useHostGrid)
    {
        expectedArpPpq = blockStartPpq + (double) blockSamples * ppqPerSample;
        expectedArpPpqValid = true;
    }
    else
    {
        expectedArpPpqValid = false;
    }

    previousArpTransportPlaying = syncEnabled && transportPlaying;
    previousArpLatch = latchEnabled;
    previousArpSync = syncEnabled;
    wasArpEnabled = true;
    // How far the playing SEQ step has come, for the playhead in the pattern grid and the piano roll
    if (seqOn && seqStepLengthSamples > 0.0)
    {
        const double progress = juce::jlimit(0.0, 1.0,
            (double) (arpStreamSample + blockSamples - seqStepStartSample) / seqStepLengthSamples);
        visualSeqStepProgress.store((float) progress, std::memory_order_relaxed);
        const int step = visualSeqStep.load(std::memory_order_relaxed);
        visualSeqPosition.store(step >= 0 && arpSequenceSize > 0 ? visualSeqStepStart.load(std::memory_order_relaxed) + progress : -1.0,
                                std::memory_order_relaxed);
    }
    else
    {
        visualSeqPosition.store(-1.0, std::memory_order_relaxed);
    }
    arpStreamSample += blockSamples;
    midiMessages.clear();
    midiMessages.addEvents(arpOutputBuffer, 0, -1, 0);
}

// ARPSEQ_DIVISION: "As ARP" first, then the arp's own note values
juce::StringArray SkiftAudioProcessor::getSeqDivisionNames()
{
    juce::StringArray names { "As ARP" };
    for (const auto& d : arpDivisions)
        names.add(d.name);
    return names;
}

double SkiftAudioProcessor::getSeqDivisionQuarters(int seqChoice, int arpChoice) noexcept
{
    return arpDivisionPpq((float) (seqChoice <= 0 ? arpChoice : seqChoice - 1));
}
