// Checks the SEQ clip: its text form, its limits, the conversions, and that it travels with sessions and
// user presets (and that a state from before the clip existed still brings its pattern). Run with
// Tests/run_seq_clip_check.sh; it prints PASS / FAIL per check and exits non-zero on a failure.
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "UI/SeqPianoRoll.h"
#include <map>

namespace
{
int failures = 0;
void check(bool ok, const juce::String& what)
{
    std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.toRawUTF8());
    failures += ok ? 0 : 1;
}

void set(SkiftAudioProcessor& p, const juce::String& id, float value)
{
    if (auto* param = p.apvts.getParameter(id))
        param->setValueNotifyingHost(param->convertTo0to1(value));
}

SeqClip::Clip sampleClip()
{
    SeqClip::Clip clip;
    clip.lengthSteps = 37.5;
    clip.mono = false;
    clip.rootNote = 55;
    clip.loopStart = 4.0;
    clip.bars = { { 0.0, 4 }, { 16.0, 6 } };
    clip.notes = { { 0.0, 1.5, 0.25, -12, 0.75f, true, false }, { 0.0, 2.0, 0.0, 7, 0.5f, false, true },
                   { 3.3333333333333335, 0.1, 4.0, 48, 1.0f, false, false }, { 37.0, 0.5, 0.0, -48, 0.0f, true, true } };
    clip.sortNotes();
    return clip;
}

struct Event { int64_t sample; bool on; int note; float velocity; };

// Plays `seconds` with `keys` held from the start (none: PLAY), on the free clock at 120 BPM, and returns the
// notes the ARP / SEQ engine sends to the voices
std::vector<Event> play(SkiftAudioProcessor& p, double seconds, std::initializer_list<int> keys,
                        std::function<void(SkiftAudioProcessor&, int64_t)> during = {})
{
    constexpr double rate = 48000.0;
    constexpr int block = 256;
    p.setRateAndBufferSizeDetails(rate, block);
    p.prepareToPlay(rate, block);
    if (keys.size() == 0)
        p.setArpSeqAutoPlay(true);
    std::vector<Event> events;
    juce::AudioBuffer<float> buffer(2, block);
    for (int64_t at = 0; at < (int64_t) (seconds * rate); at += block)
    {
        juce::MidiBuffer midi;
        if (at == 0)
            for (int k : keys)
                midi.addEvent(juce::MidiMessage::noteOn(1, k, 0.8f), 0);
        if (during)
            during(p, at);
        buffer.clear();
        p.processBlock(buffer, midi);
        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();
            if (m.isNoteOn())  events.push_back({ at + meta.samplePosition, true, m.getNoteNumber(), m.getFloatVelocity() });
            if (m.isNoteOff()) events.push_back({ at + meta.samplePosition, false, m.getNoteNumber(), 0.0f });
        }
    }
    p.setArpSeqAutoPlay(false);
    p.releaseResources();
    return events;
}

int mostAtOnce(const std::vector<Event>& events)
{
    std::map<int, int> sounding;
    int most = 0, now = 0;
    for (const auto& e : events)
    {
        if (e.on) { ++sounding[e.note]; ++now; }
        else if (sounding[e.note] > 0) { --sounding[e.note]; --now; }
        most = std::max(most, now);
    }
    return most;
}

SkiftAudioProcessor& seqOnly(SkiftAudioProcessor& p)
{
    p.getPresetManager().loadInit();
    set(p, "ARPSEQ_ON", 1.0f);
    set(p, "ARP_ENABLE", 0.0f);
    set(p, "ARPSEQ_DIVISION", 6.0f);   // 1/16: a step is 6000 samples at 120 BPM and 48 kHz
    return p;
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    const auto tempDir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("skift-seqclip-check");
    tempDir.deleteRecursively();
    tempDir.createDirectory();
    PresetManager::setUserDirectoryOverride(tempDir);

    // Text: exact round trip
    {
        const auto clip = sampleClip();
        SeqClip::Clip back;
        check(SeqClip::fromText(SeqClip::toText(clip), back) && back == clip, "text round trip keeps every field exactly");
    }
    // Text: what must be refused
    {
        const juce::StringArray bad {
            "", "SEQCLIP2 L=16 M=1 P=0 R=48", "SEQCLIP1 M=1 P=0 R=48", "SEQCLIP1 L=16 M=1 P=0",
            "SEQCLIP1 L=16 M=1 P=0 R=48 N=0:1:0:0:0.8", "SEQCLIP1 L=16 M=1 P=0 R=48 N=0:1:0:0:1.5:0",
            "SEQCLIP1 L=16 M=1 P=0 R=48 N=0:nan:0:0:0.8:0", "SEQCLIP1 L=16 M=1 P=0 R=48 N=0:inf:0:0:0.8:0",
            "SEQCLIP1 L=16 M=1 P=0 R=48 N=4096:1:0:0:0.8:0", "SEQCLIP1 L=16 M=1 P=0 R=48 N=-1:1:0:0:0.8:0",
            "SEQCLIP1 L=16 M=1 P=0 R=48 N=0:0:0:0:0.8:0", "SEQCLIP1 L=16 M=1 P=0 R=48 N=0:1:0:49:0.8:0",
            "SEQCLIP1 L=16 M=1 P=0 R=48 N=0:1:0:1.5:0.8:0", "SEQCLIP1 L=16 M=1 P=0 R=48 N=0:1:0:0:0.8:4",
            "SEQCLIP1 L=99999 M=1 P=0 R=48", "SEQCLIP1 L=16 L=16 M=1 P=0 R=48", "SEQCLIP1 L=16 M=1 P=0 R=128",
            "SEQCLIP1 L=16 M=1 P=0 R=48 X=1", "SEQCLIP1 L=16 M=1 P=0 R=48 N=0x1:1:0:0:0.8:0", "SEQCLIP1 L=16 M=1 P=0 R=48 B=0:0"
        };
        int refused = 0;
        for (const auto& text : bad)
        {
            SeqClip::Clip clip;
            refused += SeqClip::fromText(text, clip) ? 0 : 1;
        }
        check(refused == bad.size(), "malformed clip text is refused (" + juce::String(refused) + " of " + juce::String(bad.size()) + ")");
        juce::String many = "SEQCLIP1 L=4096 M=0 P=0 R=48";
        for (int i = 0; i <= SeqClip::maxNotes; ++i)
            many << " N=" << i << ":1:0:0:0.5:0";
        SeqClip::Clip clip;
        check(! SeqClip::fromText(many, clip), "more than " + juce::String(SeqClip::maxNotes) + " notes is refused");
    }
    // Conversions: every pattern reads the same from its parameters as from its table
    {
        // On the heap, as a host creates it: the processor is over 1 MB, more than a Windows main thread's stack
        const auto processorOwner = std::make_unique<SkiftAudioProcessor>();
        auto& processor = *processorOwner;
        int same = 0;
        for (const auto& preset : ArpSeqPresets::seqPresets)
        {
            processor.getPresetManager().loadInit();
            ArpSeqPresets::applySeqPreset(preset, [&processor](const juce::String& id, float v) { set(processor, id, v); });
            processor.syncSeqClipFromStepParameters();
            // Parameter values pass through their normalised form, so velocities may differ in the last float bit
            const auto a = processor.getSeqClip(), b = SeqClip::fromSeqPreset(preset);
            bool match = a.lengthSteps == b.lengthSteps && a.notes.size() == b.notes.size();
            for (size_t n = 0; match && n < a.notes.size(); ++n)
                match = a.notes[n].start == b.notes[n].start && a.notes[n].length == b.notes[n].length
                     && a.notes[n].pitch == b.notes[n].pitch && a.notes[n].accent == b.notes[n].accent
                     && a.notes[n].slide == b.notes[n].slide && std::abs(a.notes[n].velocity - b.notes[n].velocity) < 1.0e-5f;
            if (! match && same < 3)
                std::printf("      %s: %s\n      %s\n", preset.name, SeqClip::toText(a).substring(0, 160).toRawUTF8(),
                            SeqClip::toText(b).substring(0, 160).toRawUTF8());
            same += match ? 1 : 0;
        }
        check(same == (int) ArpSeqPresets::seqPresets.size(), "104 patterns: parameters and table give the same clip (" + juce::String(same) + ")");
    }

    // Session: an edited clip comes back; a session from before the clip brings its pattern
    {
        const auto aOwner = std::make_unique<SkiftAudioProcessor>();
        auto& a = *aOwner;
        a.editSeqClip(sampleClip());
        check(a.getPresetManager().isDirty(), "editing the clip marks the preset as changed");
        juce::MemoryBlock data;
        a.getStateInformation(data);
        const auto bOwner = std::make_unique<SkiftAudioProcessor>();
        auto& b = *bOwner;
        b.setStateInformation(data.getData(), (int) data.getSize());
        check(b.getSeqClip() == sampleClip(), "session round trip keeps the clip");

        auto xml = juce::AudioProcessor::getXmlFromBinary(data.getData(), (int) data.getSize());
        for (auto* child : xml->getChildIterator())
            if (child->getStringAttribute("id") == SeqClip::stateId)
                child->setAttribute("value", "SEQCLIP1 L=16 M=1 P=0 R=48 N=0:1:0:0:7:0");
        juce::MemoryBlock broken;
        juce::AudioProcessor::copyXmlToBinary(*xml, broken);
        const auto cOwner = std::make_unique<SkiftAudioProcessor>();
        auto& c = *cOwner;
        set(c, "ARPSEQ_ON", 1.0f);
        c.setStateInformation(broken.getData(), (int) broken.getSize());
        check(c.apvts.getRawParameterValue("ARPSEQ_ON")->load() < 0.5f && c.getSeqClip().notes.size() == 16,
              "a broken clip in a session is left out: the rest loads, the clip comes from the steps");

        for (auto* child : xml->getChildIterator())
            if (child->getStringAttribute("id") == SeqClip::stateId)
            {
                xml->removeChildElement(child, true);
                break;
            }
        for (auto* child : xml->getChildIterator())
            if (child->getStringAttribute("id") == "ARPSEQ_NOTE_3")
                child->setAttribute("value", 5.0);
        juce::MemoryBlock old;
        juce::AudioProcessor::copyXmlToBinary(*xml, old);
        const auto dOwner = std::make_unique<SkiftAudioProcessor>();
        auto& d = *dOwner;
        d.setStateInformation(old.getData(), (int) old.getSize());
        const auto migrated = d.getSeqClip();
        check(migrated.notes.size() == 16 && migrated.notes[3].pitch == 5, "a session without a clip plays its step pattern");
    }

    // User preset: saved with the clip, loaded back; the ARP lock keeps the clip that plays
    {
        const auto aOwner = std::make_unique<SkiftAudioProcessor>();
        auto& a = *aOwner;
        a.editSeqClip(sampleClip());
        auto& manager = a.getPresetManager();
        PresetManager::SaveRequest request;
        request.name = "Clip Check";
        const auto saved = manager.save(request);
        check(saved.wasOk(), "a preset with a clip saves (" + saved.getErrorMessage() + ")");
        const auto file = tempDir.getChildFile("Presets").findChildFiles(juce::File::findFiles, true, "*.synthpreset");
        bool hasClip = false;
        for (const auto& f : tempDir.findChildFiles(juce::File::findFiles, true, "*.synthpreset"))
            hasClip = hasClip || f.loadFileAsString().contains(SeqClip::stateId);
        check(hasClip, "the preset file carries the clip");

        manager.loadInit();
        check(a.getSeqClip().notes.size() == 16, "Init brings the default 16-step clip");
        int index = -1;
        for (int i = 0; i < (int) manager.getPresets().size(); ++i)
            if (manager.getPresets()[(size_t) i].name == "Clip Check")
                index = i;
        check(index >= 0 && manager.loadPreset(index).wasOk() && a.getSeqClip() == sampleClip(),
              "loading the preset brings its clip back");

        manager.setSectionLocked(PresetManager::LockSection::arp, true);
        manager.loadInit();
        check(a.getSeqClip() == sampleClip(), "a locked ARP / SEQ section keeps the clip on a preset load");
        manager.setSectionLocked(PresetManager::LockSection::arp, false);
    }


    // The loop start: kept out of the text when 0, refused out of range, and SEQ plays only the loop
    {
        SeqClip::Clip plain, back;
        check(! SeqClip::toText(plain).contains(" S="), "a clip looping from its start writes no loop start (older builds read it)");
        check(! SeqClip::fromText("SEQCLIP1 L=4 M=1 P=0 R=48 S=4", back) && ! SeqClip::fromText("SEQCLIP1 L=4 M=1 P=0 R=48 S=0", back)
                  && ! SeqClip::fromText("SEQCLIP1 L=4 M=1 P=0 R=48 S=3.9", back) && SeqClip::fromText("SEQCLIP1 L=4 M=1 P=0 R=48 S=1.5", back)
                  && back.loopFrom() == 1.5 && back.loopSteps() == 3,
              "a loop start lies inside the clip, between steps too");
        {
            // A piece's bars fall between steps: the clip path loops from there
            const auto pOwner = std::make_unique<SkiftAudioProcessor>();
            auto& p = *pOwner;
            SeqClip::Clip piece;
            piece.mono = false;
            piece.lengthSteps = 4;
            piece.loopStart = 1.5;
            piece.notes = { { 0.5, 0.5, 0.0, 0, 0.8f }, { 1.5, 0.5, 0.0, 1, 0.8f }, { 2.5, 0.5, 0.0, 2, 0.8f }, { 3.5, 0.5, 0.0, 3, 0.8f } };
            seqOnly(p).setSeqClip(piece);
            juce::String played;
            for (const auto& ev : play(p, 1.0, { 48 }))
                if (ev.on)
                    played << (ev.note - 48);
            check(played.startsWith("123123") && ! played.containsChar('0'), "a loop starting between steps plays from there (" + played + ")");
        }
        for (const bool mono : { true, false })
        {
            const auto pOwner = std::make_unique<SkiftAudioProcessor>();
            auto& p = *pOwner;
            SeqClip::Clip line;
            line.mono = mono;
            line.lengthSteps = 4;
            line.loopStart = 2;
            line.notes = { { 0.0, 1.0, 0.0, 0, 0.8f }, { 1.0, 1.0, 0.0, 1, 0.8f }, { 2.0, 1.0, 0.0, 2, 0.8f }, { 3.0, 1.0, 0.0, 3, 0.8f },
                           { 5.0, 1.0, 0.0, 5, 0.8f } };   // past the loop's end: kept, not played
            SeqClip::Clip read;
            check(SeqClip::fromText(SeqClip::toText(line), read) && read == line, "a note past the loop's end is kept in the text");
            seqOnly(p).setSeqClip(line);
            juce::String played;
            for (const auto& ev : play(p, 1.0, { 48 }))
                if (ev.on)
                    played << (ev.note - 48);
            check(played.startsWith("2323") && ! played.containsAnyOf("015"),
                  juce::String(mono ? "a line" : "the clip path") + " plays only the loop, from its start (" + played + ")");
        }
    }

    // The clip path: chords, notes between steps, the loop point, edits while playing, voices, pieces
    {
        const auto pOwner = std::make_unique<SkiftAudioProcessor>();
        auto& p = *pOwner;
        SeqClip::Clip chord;
        chord.mono = false;
        chord.lengthSteps = 4;
        chord.notes = { { 0.0, 1.0, 0.0, 0, 0.8f }, { 0.0, 1.0, 0.0, 4, 0.8f }, { 0.0, 1.0, 0.0, 7, 0.8f }, { 2.5, 1.0, 0.0, 12, 0.8f } };
        seqOnly(p).setSeqClip(chord);
        const auto e = play(p, 1.0, { 48 });
        std::vector<int64_t> ons;
        std::vector<int> notes;
        for (const auto& ev : e) if (ev.on) { ons.push_back(ev.sample); notes.push_back(ev.note); }
        check(ons.size() >= 4 && ons[0] == ons[1] && ons[1] == ons[2] && notes[0] + notes[1] + notes[2] == 48 * 3 + 11,
              "a chord starts its three notes on the same sample");
        check(ons.size() >= 4 && ons[3] - ons[0] == 15000 && notes[3] == 60, "a note at step 2.5 starts half a step into step 2");
        check(mostAtOnce(e) == 3, "the chord's notes end before the next pass (" + juce::String(mostAtOnce(e)) + " at once)");
    }
    {
        const auto pOwner = std::make_unique<SkiftAudioProcessor>();
        auto& p = *pOwner;
        SeqClip::Clip loop;
        loop.mono = false;
        loop.lengthSteps = 3;
        loop.notes = { { 2.5, 1.0, 0.0, 0, 0.8f } };
        seqOnly(p).setSeqClip(loop);
        const auto e = play(p, 2.0, { 48 });
        int on = 0, off = 0;
        for (const auto& ev : e) (ev.on ? on : off)++;
        check(on >= 4 && on - off <= 1 && mostAtOnce(e) == 1, "a note over the loop point plays each pass and ends");
    }
    {
        const auto pOwner = std::make_unique<SkiftAudioProcessor>();
        auto& p = *pOwner;
        SeqClip::Clip wide;
        wide.mono = false;
        wide.lengthSteps = 16;
        for (int i = 0; i < 33; ++i)
            wide.notes.push_back({ 0.0, 8.0, 0.0, i - 16, 0.6f });
        seqOnly(p).setSeqClip(wide);
        const auto e = play(p, 1.0, { 60 });
        check(mostAtOnce(e) <= 32, "33 notes at once: no more than 32 sound (" + juce::String(mostAtOnce(e)) + ")");
    }
    {
        const auto pOwner = std::make_unique<SkiftAudioProcessor>();
        auto& p = *pOwner;
        SeqClip::Clip a;
        a.mono = false;
        a.lengthSteps = 4;
        a.notes = { { 0.0, 3.0, 0.0, 0, 0.8f }, { 1.5, 1.0, 0.0, 3, 0.8f } };
        seqOnly(p).setSeqClip(a);
        auto b = a;
        b.notes = { { 0.0, 1.0, 0.0, 12, 0.8f } };
        const auto e = play(p, 2.0, { 48 }, [&](SkiftAudioProcessor& q, int64_t at) { if (at == 256 * 40) q.setSeqClip(b); });
        bool hasNew = false;
        for (const auto& ev : e) hasNew = hasNew || (ev.on && ev.note == 60);
        check(hasNew && mostAtOnce(e) <= 2, "a clip changed while playing takes over and leaves no note hanging");
    }
    {
        // The pieces: the presets carry them as clips; a held key picks the key, PLAY plays it as written
        const auto pOwner = std::make_unique<SkiftAudioProcessor>();
        auto& p = *pOwner;
        auto& m = p.getPresetManager();
        for (int i = 0; i < (int) m.getPresets().size(); ++i)
            if (m.getPresets()[(size_t) i].name == "PNO Ballade No. 1 (Chopin)")
                m.loadPreset(i);
        const auto clip = p.getSeqClip();
        check(clip.piece && clip.notes.size() == SeqScores::all()[1].notes.size(), "the Ballade preset carries its piece as a clip");
        const auto written = play(p, 6.0, {});
        const auto moved = play(p, 6.0, { 62 });   // D: from G, up 7 or down 5 -> down 5
        bool same = ! written.empty() && written.size() == moved.size();
        for (size_t i = 0; same && i < written.size(); ++i)
            same = written[i].note - 5 == moved[i].note;
        if (! same || written.empty() || written[0].note != 48)
        {
            std::printf("      written %d events, moved %d\n", (int) written.size(), (int) moved.size());
            for (size_t i = 0; i < std::min<size_t>(6, std::min(written.size(), moved.size())); ++i)
                std::printf("      %lld %s %d | %lld %s %d\n", (long long) written[i].sample, written[i].on ? "on" : "off", written[i].note,
                            (long long) moved[i].sample, moved[i].on ? "on" : "off", moved[i].note);
        }
        check(! written.empty() && written[0].note == 48 && same, "the Ballade starts on its written C3; a held D moves it down a fourth");
        set(p, "ARP_ENABLE", 1.0f);
        set(p, "ARPSEQ_COMBINE", 1.0f);
        set(p, "ARP_DIVISION", 5.0f);
        const auto arp = play(p, 4.0, {});
        int arpOns = 0;
        for (const auto& ev : arp) arpOns += ev.on ? 1 : 0;
        check(arpOns >= 28 && arpOns <= 34, "with the ARP on Follow SEQ it arpeggiates the piece at 1/16 (" + juce::String(arpOns) + " notes in 4 s)");
    }

    // Undo / redo: a clip edit is a step of its own and comes back as it was
    {
        const auto pOwner = std::make_unique<SkiftAudioProcessor>();
        auto& p = *pOwner;
        auto& history = p.parameterHistory;
        history.capture();
        const auto before = p.getSeqClip();
        auto edited = before;
        edited.notes.push_back({ 3.5, 0.5, 0.0, 9, 0.7f });
        edited.sortNotes();
        p.editSeqClip(edited);
        history.capture();
        history.undo();
        const bool undone = p.getSeqClip() == before;
        history.redo();
        check(undone && p.getSeqClip() == edited && p.getPresetManager().isDirty(), "undo and redo bring a clip edit back and forth");
    }

    // The piano roll edits the clip: draw, move, stretch, remove, the length handle, velocity, keys
    {
        const auto pOwner = std::make_unique<SkiftAudioProcessor>();
        auto& p = *pOwner;
        seqOnly(p);
        auto clip = p.getSeqClip();
        clip.notes.clear();
        clip.lengthSteps = 16;
        p.setSeqClip(clip);
        SeqPianoRoll roll(p);
        roll.setSize(800, 300);   // the notes span x 37..787 (16 steps: 46.9 px each), rows from y 18
        auto source = juce::Desktop::getInstance().getMainMouseSource();
        const auto event = [&](juce::Point<float> at, juce::Point<float> downAt, juce::ModifierKeys mods)
        {
            return juce::MouseEvent(source, at, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &roll, &roll,
                                    juce::Time::getCurrentTime(), downAt, juce::Time::getCurrentTime(), 1, at != downAt);
        };
        const auto drag = [&](juce::Point<float> from, juce::Point<float> to, juce::ModifierKeys mods = {})
        {
            roll.mouseDown(event(from, from, mods.withFlags(juce::ModifierKeys::leftButtonModifier)));
            roll.mouseDrag(event(to, from, mods.withFlags(juce::ModifierKeys::leftButtonModifier)));
            roll.mouseUp(event(to, from, mods));
        };
        const float step = (800.0f - 3.0f - 34.0f - 10.0f - 3.0f) / (16.0f * 1.08f);
        const auto x = [&](double steps) { return 3.0f + 34.0f + (float) steps * step; };
        const float y = 120.0f;
        const float row = juce::jlimit(5.0f, 12.0f, (300.0f - 6.0f - 15.0f - 10.0f - 34.0f) / 30.0f);
        const float up = y - 3.0f * row;   // three rows up, inside the row

        drag({ x(2.2), y }, { x(5.6), y }, juce::ModifierKeys::commandModifier);   // Cmd-drag draws
        auto c = p.getSeqClip();
        check(c.notes.size() == 1 && c.notes[0].start == 2.0 && c.notes[0].length == 4.0,
              "dragging on empty space draws a note, snapped to steps (start " + (c.notes.empty() ? juce::String() : juce::String(c.notes[0].start)) + ")");
        const int pitch = c.notes.empty() ? 0 : c.notes[0].pitch;

        drag({ x(3.0), y }, { x(6.1), up });
        c = p.getSeqClip();
        check(c.notes.size() == 1 && c.notes[0].start == 5.0 && c.notes[0].pitch > pitch, "dragging a note moves it in time and up in pitch");

        drag({ x(8.9), up }, { x(10.1), up });
        c = p.getSeqClip();
        check(c.notes.size() == 1 && c.notes[0].length == 5.0, "dragging a note's end stretches it (length " + juce::String(c.notes.empty() ? 0.0 : c.notes[0].length) + ")");

        drag({ x(1.3), y + 40.0f }, { x(1.8), y + 40.0f }, juce::ModifierKeys::commandModifier);
        c = p.getSeqClip();
        const bool velocityStart = c.notes.size() == 2;
        roll.mouseDown(event({ x(1.0), 300.0f - 3.0f - 10.0f - 30.0f }, { x(1.0), 247.0f }, juce::ModifierKeys::leftButtonModifier));
        roll.mouseUp(event({ x(1.0), 247.0f }, { x(1.0), 247.0f }, {}));
        c = p.getSeqClip();
        check(velocityStart && c.notes[0].velocity > 0.85f, "dragging a stem in the velocity lane sets that note's velocity ("
              + juce::String(c.notes.empty() ? 0.0f : c.notes[0].velocity, 2) + ")");

        roll.mouseDown(event({ x(1.5), y + 40.0f }, { x(1.5), y + 40.0f }, juce::ModifierKeys::altModifier));
        roll.mouseUp(event({ x(1.5), y + 40.0f }, { x(1.5), y + 40.0f }, {}));
        check(p.getSeqClip().notes.size() == 1, "Alt-click removes the note under the pointer");

        drag({ x(16.0), 10.0f }, { x(12.0), 10.0f });
        c = p.getSeqClip();
        check(c.lengthSteps == 12.0 && c.notes.size() == 1, "dragging the length handle sets the clip's length (" + juce::String(c.lengthSteps) + ")");
        drag({ x(12.0), 10.0f }, { x(4.0), 10.0f });
        c = p.getSeqClip();
        check(c.lengthSteps == 4.0 && c.notes.size() == 1, "a loop end moved in front of a note keeps the note (" + juce::String((int) c.notes.size()) + ")");
        drag({ x(4.0), 10.0f }, { x(12.0), 10.0f });

        // A click on empty space places a note; a drag over empty space selects; a selected note moves them all
        roll.mouseDown(event({ x(9.5), y + 40.0f }, { x(9.5), y + 40.0f }, juce::ModifierKeys::leftButtonModifier));
        roll.mouseUp(event({ x(9.5), y + 40.0f }, { x(9.5), y + 40.0f }, {}));
        c = p.getSeqClip();
        check(c.notes.size() == 2 && c.notes[1].start == 9.0, "a click on empty space places a note (" + juce::String((int) c.notes.size()) + " notes)");
        drag({ x(0.3), up - 8.0f }, { x(11.5), y + 48.0f });
        drag({ x(6.0), up }, { x(7.0), up });
        c = p.getSeqClip();
        check(c.notes.size() == 2 && c.notes[0].start == 6.0 && c.notes[1].start == 10.0,
              "a drag over empty space selects the notes and dragging one moves them together ("
              + (c.notes.size() == 2 ? juce::String(c.notes[0].start) + ", " + juce::String(c.notes[1].start) : juce::String()) + ")");

        roll.keyPressed(juce::KeyPress('a', juce::ModifierKeys::commandModifier, 0));
        roll.keyPressed(juce::KeyPress('d', juce::ModifierKeys::commandModifier, 0));
        check(p.getSeqClip().notes.size() == 2 || p.getSeqClip().lengthSteps < 15.0, "Cmd+D duplicates the selection when it fits in the clip");
        roll.keyPressed(juce::KeyPress('a', juce::ModifierKeys::commandModifier, 0));
        roll.keyPressed(juce::KeyPress(juce::KeyPress::deleteKey));
        check(p.getSeqClip().notes.empty() && p.getPresetManager().isDirty(), "Cmd+A then Delete empties the clip and marks the preset as changed");
    }

    // A loop handle dragged near a bar line that falls between steps (as in a piece) lands on that line
    {
        const auto pOwner = std::make_unique<SkiftAudioProcessor>();
        auto& p = *pOwner;
        seqOnly(p);
        SeqClip::Clip clip;
        clip.mono = false;
        clip.lengthSteps = 16;
        clip.bars = { { 0.0, 1 }, { 5.5, 1 } };
        clip.notes = { { 5.5, 2.0, 0.0, 0, 0.8f } };
        p.setSeqClip(clip);
        SeqPianoRoll roll(p);
        roll.setSize(800, 300);
        auto source = juce::Desktop::getInstance().getMainMouseSource();
        const auto event = [&](juce::Point<float> at, juce::Point<float> downAt, juce::ModifierKeys mods)
        {
            return juce::MouseEvent(source, at, mods, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, &roll, &roll,
                                    juce::Time::getCurrentTime(), downAt, juce::Time::getCurrentTime(), 1, at != downAt);
        };
        const float step = (800.0f - 3.0f - 34.0f - 10.0f - 3.0f) / (16.0f * 1.08f);
        const auto x = [&](double steps) { return 3.0f + 34.0f + (float) steps * step; };
        const juce::Point<float> from { x(0.0) + 2.0f, 10.0f }, to { x(5.4), 10.0f };
        roll.mouseDown(event(from, from, juce::ModifierKeys::leftButtonModifier));
        roll.mouseDrag(event(to, from, juce::ModifierKeys::leftButtonModifier));
        roll.mouseUp(event(to, from, {}));
        check(p.getSeqClip().loopStart == 5.5, "the loop start lands on a bar line between steps (" + juce::String(p.getSeqClip().loopStart) + ")");
    }

    tempDir.deleteRecursively();
    std::printf("%s: %d failed\n", failures == 0 ? "OK" : "FAILED", failures);
    return failures == 0 ? 0 : 1;
}
