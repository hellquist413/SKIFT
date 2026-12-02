// Logs every note the ARP / SEQ engine sends to the voices, sample by sample, for every SEQ pattern and every
// factory preset with ARP or SEQ on, across clock modes, swing, meter, RETRIG, FX LINK, Follow / Layer, latch,
// PLAY and block sizes. Two builds that play the same give byte-identical logs: run it before and after a
// change to the sequencer and diff the output. Run with Tests/run_seq_trace.sh.
//
// With two arguments, <shard> <shards>, it runs only every <shards>-th case starting at <shard>.
// The ARP's Random order is seeded from the clock, so it is replaced by Up here to keep the log repeatable.
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include "Data/ArpSeqPresets.h"

namespace
{
constexpr double sampleRate = 48000.0;
constexpr double seconds = 8.0;

// A host transport the scenarios drive: tempo, position, playing, and jumps
struct FakePlayHead final : juce::AudioPlayHead
{
    bool playing = false;
    double ppq = 0.0, bpm = 120.0;
    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm(bpm);
        info.setIsPlaying(playing);
        info.setPpqPosition(ppq);
        info.setTimeSignature(TimeSignature { 4, 4 });
        info.setPpqPositionOfLastBarStart(std::floor(ppq / 4.0) * 4.0);
        return info;
    }
};

struct Scenario
{
    const char* name;
    int blockSize;
    bool host;
    double startPpq;
    std::function<void(SkiftAudioProcessor&)> setup;
    // Keys and transport events: (time in seconds, action)
    std::vector<std::pair<double, std::function<void(SkiftAudioProcessor&, juce::MidiBuffer&, FakePlayHead&)>>> events;
};

void set(SkiftAudioProcessor& p, const juce::String& id, float value)
{
    if (auto* param = p.apvts.getParameter(id))
        param->setValueNotifyingHost(param->convertTo0to1(value));
}

auto keyOn(int note) { return [note](SkiftAudioProcessor&, juce::MidiBuffer& m, FakePlayHead&) { m.addEvent(juce::MidiMessage::noteOn(1, note, 0.8f), 0); }; }
auto keyOff(int note) { return [note](SkiftAudioProcessor&, juce::MidiBuffer& m, FakePlayHead&) { m.addEvent(juce::MidiMessage::noteOff(1, note), 0); }; }

std::vector<Scenario> scenarios()
{
    const auto chord = [](SkiftAudioProcessor&, juce::MidiBuffer& m, FakePlayHead&)
    {
        for (int n : { 48, 52, 55 }) m.addEvent(juce::MidiMessage::noteOn(1, n, 0.8f), 0);
    };
    const auto chordOff = [](SkiftAudioProcessor&, juce::MidiBuffer& m, FakePlayHead&)
    {
        for (int n : { 48, 52, 55 }) m.addEvent(juce::MidiMessage::noteOff(1, n), 0);
    };
    const auto arpOn = [](float combine) { return [combine](SkiftAudioProcessor& p) { set(p, "ARP_ENABLE", 1.0f); set(p, "ARPSEQ_COMBINE", combine); }; };
    std::vector<Scenario> list;
    list.push_back({ "free", 512, false, 0.0, {}, { { 0.05, keyOn(48) }, { 7.0, keyOff(48) } } });
    list.push_back({ "host", 333, true, 0.0, {}, { { 0.0, keyOn(48) }, { 7.0, keyOff(48) } } });
    list.push_back({ "host-offset", 64, true, 3.37, {}, { { 0.0, keyOn(48) }, { 7.0, keyOff(48) } } });
    list.push_back({ "host-jump", 512, true, 0.0, {}, { { 0.0, keyOn(48) },
        { 4.0, [](SkiftAudioProcessor&, juce::MidiBuffer&, FakePlayHead& h) { h.ppq += 7.5; } }, { 7.0, keyOff(48) } } });
    list.push_back({ "free-swing-meter", 512, false, 0.0,
        [](SkiftAudioProcessor& p) { set(p, "ARPSEQ_SWING", 0.6f); set(p, "ARPSEQ_METER", 10.0f); set(p, "ARPSEQ_SYNC", 1.0f); },
        { { 0.05, keyOn(48) }, { 7.0, keyOff(48) } } });
    list.push_back({ "host-noretrig-meter", 333, true, 0.0,
        [](SkiftAudioProcessor& p) { set(p, "ARPSEQ_RETRIGGER", 0.0f); set(p, "ARPSEQ_METER", 10.0f); set(p, "ARPSEQ_SWING", 0.6f); },
        { { 0.3, keyOn(48) }, { 7.0, keyOff(48) } } });
    list.push_back({ "free-link", 512, false, 0.0,
        [](SkiftAudioProcessor& p)
        {
            set(p, "ARPSEQ_LINK", 1.0f);
            set(p, "GLITCH_TIME_SET", 1.0f);
            for (int s = 0; s < 16; ++s)
                set(p, "GLITCH_TIME_STEP_" + juce::String(s), s % 5 == 2 ? 0.6f : (s % 7 == 3 ? 0.9f : 0.0f));
            set(p, "GLITCH_HOLD_STEP_3", 1.0f);
            set(p, "GLITCH_HOLD_STEP_10", 1.0f);
            set(p, "GLITCH_BEND_STEP_5", 0.5f);
        },
        { { 0.05, keyOn(48) }, { 7.0, keyOff(48) } } });
    list.push_back({ "follow-chord", 512, false, 0.0, arpOn(1.0f), { { 0.05, chord }, { 7.0, chordOff } } });
    list.push_back({ "layer-chord", 333, true, 0.0, arpOn(0.0f), { { 0.0, chord }, { 7.0, chordOff } } });
    list.push_back({ "latch-change", 512, false, 0.0, [](SkiftAudioProcessor& p) { set(p, "ARP_LATCH", 1.0f); },
        { { 0.05, keyOn(48) }, { 0.06, keyOn(52) }, { 0.5, keyOff(48) }, { 0.5, keyOff(52) },
          { 4.0, keyOn(50) }, { 4.01, keyOn(53) }, { 4.3, keyOff(50) }, { 4.3, keyOff(53) } } });
    list.push_back({ "play", 512, false, 0.0, {},
        { { 0.05, [](SkiftAudioProcessor& p, juce::MidiBuffer&, FakePlayHead&) { p.setArpSeqAutoPlay(true); } },
          { 6.0, [](SkiftAudioProcessor& p, juce::MidiBuffer&, FakePlayHead&) { p.setArpSeqAutoPlay(false); } } } });
    list.push_back({ "legato-keys", 512, false, 0.0, {},
        { { 0.05, keyOn(48) }, { 3.0, keyOn(52) }, { 5.0, keyOff(48) }, { 7.0, keyOff(52) } } });
    return list;
}

// One case: something that sets up the sequencer (a pattern on Init, or a factory preset)
struct Case { juce::String name; std::function<void(SkiftAudioProcessor&)> load; };

std::vector<Case> cases()
{
    std::vector<Case> list;
    for (size_t i = 0; i < ArpSeqPresets::seqPresets.size(); ++i)
        list.push_back({ "pattern " + juce::String(ArpSeqPresets::seqPresets[i].name), [i](SkiftAudioProcessor& p)
        {
            p.getPresetManager().loadInit();
            set(p, "ARPSEQ_ON", 1.0f);
            ArpSeqPresets::applySeqPreset(ArpSeqPresets::seqPresets[i], [&p](const juce::String& id, float v) { set(p, id, v); });
           #if __has_include("Data/SeqClip.h")
            p.syncSeqClipFromStepParameters();   // the clip, as the step grid sets it
           #endif
        } });

    // On the heap, as a host creates it: the processor is over 1 MB, more than a Windows main thread's stack
    const auto probeOwner = std::make_unique<SkiftAudioProcessor>();
    auto& probe = *probeOwner;
    const auto& presets = probe.getPresetManager().getPresets();
    for (int i = 0; i < (int) presets.size(); ++i)
    {
        if (presets[(size_t) i].origin != PresetManager::Origin::factory)
            continue;
        probe.getPresetManager().loadPreset(i);
        const auto raw = [&probe](const char* id) { auto* v = probe.apvts.getRawParameterValue(id); return v != nullptr ? v->load() : 0.0f; };
        if (raw("ARPSEQ_ON") < 0.5f && raw("ARP_ENABLE") < 0.5f)
            continue;
        const auto name = presets[(size_t) i].name;
        if (raw("ARPSEQ_SCORE") >= 0.5f || name.startsWith("PNO "))
            continue;   // a written-out piece: not a step pattern
        list.push_back({ "preset " + name, [name](SkiftAudioProcessor& p)
        {
            auto& manager = p.getPresetManager();
            for (int k = 0; k < (int) manager.getPresets().size(); ++k)
                if (manager.getPresets()[(size_t) k].name == name)
                    manager.loadPreset(k);
        } });
    }
    return list;
}

void run(SkiftAudioProcessor& processor, const Case& c, const Scenario& s, juce::String& log)
{
    c.load(processor);
    if (processor.apvts.getRawParameterValue("ARP_PATTERN")->load() > 3.5f && processor.apvts.getRawParameterValue("ARP_PATTERN")->load() < 4.5f)
        set(processor, "ARP_PATTERN", 0.0f);   // Random is seeded from the clock
    // Nothing that sounds matters here: oscillators and effects off keep the run quick
    for (const char* id : { "OSC1_ENABLE", "OSC2_ENABLE", "OSC3_ENABLE", "GLITCH_ENABLE" })
        set(processor, id, 0.0f);
    if (s.setup)
        s.setup(processor);

    FakePlayHead head;
    head.playing = s.host;
    head.ppq = s.startPpq;
    processor.setPlayHead(&head);
    processor.setRateAndBufferSizeDetails(sampleRate, s.blockSize);
    processor.prepareToPlay(sampleRate, s.blockSize);

    juce::AudioBuffer<float> buffer(2, s.blockSize);
    const int64_t total = (int64_t) (seconds * sampleRate);
    size_t nextEvent = 0;
    log << "## " << c.name << " | " << s.name << "\n";
    for (int64_t at = 0; at < total; at += s.blockSize)
    {
        juce::MidiBuffer midi;
        while (nextEvent < s.events.size() && (int64_t) (s.events[nextEvent].first * sampleRate) < at + s.blockSize)
            s.events[nextEvent++].second(processor, midi, head);
        buffer.clear();
        processor.processBlock(buffer, midi);
        for (const auto meta : midi)
        {
            const auto m = meta.getMessage();
            if (m.isNoteOn())
                log << (at + meta.samplePosition) << " on " << m.getChannel() << " " << m.getNoteNumber() << " "
                    << juce::String(m.getFloatVelocity(), 4) << "\n";
            else if (m.isNoteOff())
                log << (at + meta.samplePosition) << " off " << m.getChannel() << " " << m.getNoteNumber() << "\n";
        }
        if (s.host)
            head.ppq += (double) s.blockSize / sampleRate * head.bpm / 60.0;
    }
    processor.setPlayHead(nullptr);
    processor.releaseResources();
}
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    const int shards = argc > 2 ? juce::jmax(1, std::atoi(argv[2])) : 1;
    const int shard = argc > 2 ? juce::jlimit(0, shards - 1, std::atoi(argv[1])) : 0;

    const auto allCases = cases();
    const auto allScenarios = scenarios();
    for (int i = shard; i < (int) allCases.size(); i += shards)
    {
        const auto processorOwner = std::make_unique<SkiftAudioProcessor>();
        auto& processor = *processorOwner;
        juce::String log;
        for (const auto& s : allScenarios)
            run(processor, allCases[(size_t) i], s, log);
        // Case number first, so the shards' output can be put back in order
        std::printf("%s", ("#CASE " + juce::String(i).paddedLeft('0', 4) + "\n" + log).toRawUTF8());
    }
    return 0;
}
