// Feeds SKIFT damaged host sessions and damaged preset files and plays a note after each one. A host hands
// the plugin whatever its project file holds, and a preset can come from anywhere, so a broken file must
// never crash the host or make the output non-finite or runaway. Checked: truncated and bit-flipped
// sessions, every parameter set to nan, inf or huge values, damaged SEQ clips, sample paths that are not
// audio files, and preset files that are cut short, malformed or out of range.
//
// It prints a FAIL line per problem and exits non-zero on any. The damage is random but seeded, so a run
// is repeatable. Built with -DSKIFT_BUILD_TESTS=ON and run by ctest; it is most useful built with
// -fsanitize=address,undefined, where a memory error stops it at the line that caused it.
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include <cmath>
#include <functional>
#include <memory>

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int blockSize = 256;
constexpr int playBlocks = 40;   // about 0.2 s: enough for the voices, the FX and the sequencers to run
int cases = 0, failures = 0;

const char* const badValues[] = { "nan", "inf", "-inf", "1e30", "-1e30", "-5", "999999", "", "abc", "0x7fffffff" };

void prepare(SkiftAudioProcessor& processor)
{
    processor.setRateAndBufferSizeDetails(sampleRate, blockSize);
    processor.prepareToPlay(sampleRate, blockSize);
}

// Plays a held note and returns what went wrong, or an empty string
juce::String play(SkiftAudioProcessor& processor)
{
    juce::AudioBuffer<float> buffer(2, blockSize);
    double peak = 0.0;
    for (int block = 0; block < playBlocks; ++block)
    {
        juce::MidiBuffer midi;
        if (block == 1)               midi.addEvent(juce::MidiMessage::noteOn(1, 60, 0.9f), 0);
        if (block == playBlocks - 10) midi.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        buffer.clear();
        processor.processBlock(buffer, midi);
        for (int channel = 0; channel < 2; ++channel)
            for (int i = 0; i < blockSize; ++i)
            {
                const float sample = buffer.getSample(channel, i);
                if (! std::isfinite(sample))
                    return "non-finite output";
                peak = std::max(peak, (double) std::abs(sample));
            }
    }
    return peak > 8.0 ? "peak " + juce::String(peak, 2) : juce::String();
}

void report(const juce::String& what, const juce::String& problem)
{
    ++cases;
    if (problem.isNotEmpty())
    {
        ++failures;
        std::printf("FAIL  %s: %s\n", what.toRawUTF8(), problem.toRawUTF8());
    }
}

// One plugin instance per base session, as a host reuses one for every project it opens
struct SessionCase
{
    SkiftAudioProcessor& processor;
    const juce::MemoryBlock& base;
    juce::String baseName;

    void tryBinary(const juce::String& what, const void* data, int size)
    {
        processor.setStateInformation(base.getData(), (int) base.getSize());   // start each case from a sane state
        processor.setStateInformation(data, size);
        report(baseName + ", " + what, play(processor));
    }

    void tryXml(const juce::String& what, const juce::XmlElement& xml)
    {
        juce::MemoryBlock block;
        juce::AudioProcessor::copyXmlToBinary(xml, block);
        tryBinary(what, block.getData(), (int) block.getSize());
    }
};

juce::XmlElement* findParam(juce::XmlElement& state, const juce::String& id)
{
    for (auto* param : state.getChildWithTagNameIterator("PARAM"))
        if (param->getStringAttribute("id") == id)
            return param;
    return nullptr;
}

void checkSession(SessionCase& session, juce::Random& rng, const juce::File& work)
{
    const auto& base = session.base;

    for (int k = 1; k <= 12; ++k)
    {
        const int size = (int) base.getSize() * k / 13;
        session.tryBinary("cut to " + juce::String(size) + " bytes", base.getData(), size);
    }

    for (int k = 0; k < 20; ++k)
    {
        juce::MemoryBlock copy(base);
        auto* bytes = static_cast<uint8_t*>(copy.getData());
        for (int flips = 1 + rng.nextInt(20); flips > 0; --flips)
            bytes[rng.nextInt((int) copy.getSize())] = (uint8_t) rng.nextInt(256);
        session.tryBinary("random bytes #" + juce::String(k), copy.getData(), (int) copy.getSize());
    }

    const auto xml = juce::AudioProcessor::getXmlFromBinary(base.getData(), (int) base.getSize());
    if (xml == nullptr)
    {
        report(session.baseName, "its own saved state does not read back");
        return;
    }

    for (const auto* bad : badValues)
    {
        juce::XmlElement copy(*xml);
        for (auto* param : copy.getChildWithTagNameIterator("PARAM"))
            if (param->getStringAttribute("id") != SeqClip::stateId)
                param->setAttribute("value", bad);
        session.tryXml("every parameter '" + juce::String(bad) + "'", copy);
    }

    for (int k = 0; k < 30; ++k)
    {
        juce::XmlElement copy(*xml);
        juce::String changed;
        for (auto* param : copy.getChildWithTagNameIterator("PARAM"))
            if (param->getStringAttribute("id") != SeqClip::stateId && rng.nextInt(12) == 0)
            {
                const auto value = rng.nextBool() ? juce::String(badValues[rng.nextInt(10)])
                                                  : juce::String((rng.nextDouble() - 0.5) * std::pow(10.0, rng.nextInt(12)));
                param->setAttribute("value", value);
                if (changed.length() < 200)
                    changed << param->getStringAttribute("id") << "=" << value << " ";
            }
        session.tryXml("random parameters [" + changed.trim() + "]", copy);
    }

    // SEQ clips: limits, nonsense numbers, wrong shapes, and the largest clips the format allows
    juce::StringArray clips {
        "SEQCLIP1", "SEQCLIP1 L=0", "SEQCLIP1 L=-16", "SEQCLIP1 L=nan", "SEQCLIP1 L=1e300",
        "SEQCLIP1 L=16 N=0:0:0:0:0.8:0", "SEQCLIP1 L=16 N=0:-1:0:0:0.8:0", "SEQCLIP1 L=16 N=nan:1:0:0:0.8:0",
        "SEQCLIP1 L=16 N=0:1:0:999:0.8:0", "SEQCLIP1 L=16 N=0:1:0:0:nan:0", "SEQCLIP1 L=16 N=0:1:1e300:0:0.8:0",
        "SEQCLIP1 L=16 N=20:1:0:0:0.8:0", "SEQCLIP1 L=16 S=20 N=0:1:0:0:0.8:0", "SEQCLIP1 L=16 S=-3 N=0:1:0:0:0.8:0",
        "SEQCLIP1 L=16 S=nan N=0:1:0:0:0.8:0", "SEQCLIP1 L=16 B=0:0 N=0:1:0:0:0.8:0", "SEQCLIP1 L=16 B=-5:-4",
        "SEQCLIP1 L=16 B=0:99999", "SEQCLIP1 L=16 R=-500", "SEQCLIP1 L=16 R=500",
        "SEQCLIP1 L=0.0001 N=0:0.0001:0:0:0.8:0", "SEQCLIP1 L=4096 N=0:4096:4096:48:1:3",
        "SEQCLIP1 L=16 N=0:1:0:0:0.8:0:extra:fields", "SEQCLIP1 L=16 N=::::", "SEQCLIP1 L=16 N=0:1",
        "SEQCLIP2 L=16", "garbage",
        juce::String::repeatedString("N=0:1:0:0:0.8:0 ", 5000),
        "SEQCLIP1 L=16 M=0 " + juce::String::repeatedString("N=0:16:0:0:1:0 ", SeqClip::maxNotes),
        "SEQCLIP1 L=16 M=0 P=1 " + juce::String::repeatedString("N=0:16:16:48:1:0 N=0:16:16:-48:1:0 ", SeqClip::maxNotes / 2),
    };
    if (const auto* clipParam = findParam(*xml, SeqClip::stateId))
    {
        const auto clipText = clipParam->getStringAttribute("value");
        const char* const inserts[] = { "-", "9999", "nan", ":", " ", "e308", "0", "." };
        for (int k = 0; k < 15; ++k)
        {
            auto text = clipText;
            for (int edits = 1 + rng.nextInt(6); edits > 0; --edits)
            {
                const int at = rng.nextInt(juce::jmax(1, text.length()));
                text = text.substring(0, at) + inserts[rng.nextInt(8)] + text.substring(at + 1);
            }
            clips.add(text);
        }
    }
    for (int c = 0; c < clips.size(); ++c)
    {
        juce::XmlElement copy(*xml);
        auto* clipParam = findParam(copy, SeqClip::stateId);
        if (clipParam == nullptr)
        {
            clipParam = copy.createNewChildElement("PARAM");
            clipParam->setAttribute("id", SeqClip::stateId);
        }
        clipParam->setAttribute("value", clips[c]);
        session.tryXml("SEQ clip [" + clips[c].substring(0, 60) + "]", copy);
    }

    // Sample paths a session can hold that are not usable audio files
    const auto textFile = work.getChildFile("not-audio.wav");
    textFile.replaceWithText("this is not a wav file");
    const auto emptyFile = work.getChildFile("empty.wav");
    emptyFile.create();
    const juce::StringArray paths { "/does/not/exist.wav", work.getFullPathName(), textFile.getFullPathName(),
                                    emptyFile.getFullPathName(), "relative/path.wav",
                                    juce::String::repeatedString("/x", 3000) };
    for (const auto& path : paths)
    {
        juce::XmlElement copy(*xml);
        for (int osc = 0; osc < SampleBank::numOscSlots; ++osc)
            copy.setAttribute("customSamplePath" + juce::String(osc), path);
        session.tryXml("sample path [" + path.substring(0, 60) + "]", copy);
    }

    for (const auto* value : { "-1", "4294967295", "99999999999", "nan" })
    {
        juce::XmlElement copy(*xml);
        copy.setAttribute("fxSeqLocks", value);
        copy.setAttribute("fxSeqSolo", value);
        session.tryXml("FX-SEQ locks and solo '" + juce::String(value) + "'", copy);
    }

    {
        juce::XmlElement copy(*xml);
        for (auto* param : xml->getChildWithTagNameIterator("PARAM"))
            copy.addChildElement(new juce::XmlElement(*param));
        auto* unknown = copy.createNewChildElement("PARAM");
        unknown->setAttribute("id", "NOT_A_PARAMETER");
        unknown->setAttribute("value", "1");
        session.tryXml("every parameter twice, plus an unknown one", copy);
    }
}

// Damaged copies of a user preset file. The preset reader refuses a file with anything out of place, so
// most never reach the list; the check is that reading them never crashes and that whatever does load
// plays cleanly.
void checkPresetFiles(juce::Random& rng)
{
    // On the heap, as a host creates it: the processor is over 1 MB, more than a Windows main thread's stack
    const auto processorOwner = std::make_unique<SkiftAudioProcessor>();
    auto& processor = *processorOwner;
    prepare(processor);
    auto& presets = processor.getPresetManager();
    presets.refresh();

    for (int i = 0; i < (int) presets.getPresets().size(); ++i)
        if (presets.getPresets()[(size_t) i].name.startsWith("PNO Ballade"))
        {
            presets.loadPreset(i);   // a preset with a written-out SEQ clip
            break;
        }
    PresetManager::SaveRequest request;
    request.name = "Session Check";
    presets.save(request);

    juce::File source;
    for (int i = 0; i < (int) presets.getPresets().size(); ++i)
        if (presets.getPresets()[(size_t) i].name == request.name)
            source = presets.getPresetFile(i);
    if (! source.existsAsFile())
    {
        report("user preset files", "could not save the preset to damage");
        return;
    }

    const auto text = source.loadFileAsString();
    juce::StringArray variants;
    for (int k = 1; k <= 8; ++k)
        variants.add(text.substring(0, text.length() * k / 9));
    const char* const inserts[] = { "<", ">", "\"", "nan", "-1e30", "&", "9" };
    for (int k = 0; k < 20; ++k)
    {
        auto damaged = text;
        for (int edits = 1 + rng.nextInt(10); edits > 0; --edits)
        {
            const int at = rng.nextInt(juce::jmax(1, damaged.length()));
            damaged = damaged.substring(0, at) + inserts[rng.nextInt(7)] + damaged.substring(at + 1);
        }
        variants.add(damaged);
    }
    if (const auto document = juce::XmlDocument::parse(text))
    {
        // Well-formed files with values out of range or not numbers at all
        std::function<void(juce::XmlElement&)> damage = [&] (juce::XmlElement& element)
        {
            if (element.hasAttribute("value") && rng.nextInt(6) == 0)
                element.setAttribute("value", rng.nextBool() ? juce::String(badValues[rng.nextInt(10)])
                                                             : juce::String((rng.nextDouble() - 0.5) * std::pow(10.0, rng.nextInt(12))));
            for (auto* child : element.getChildIterator())
                damage(*child);
        };
        for (int k = 0; k < 20; ++k)
        {
            juce::XmlElement copy(*document);
            damage(copy);
            variants.add(copy.toString());
        }
    }
    variants.add(juce::String::repeatedString("<a>", 100000));

    // Each copy gets its own id, as the reader expects the file name to match the id inside
    const auto sourceId = source.getFileNameWithoutExtension();
    for (int k = 0; k < variants.size(); ++k)
    {
        const auto id = juce::Uuid().toDashedString();
        source.getSiblingFile(id + ".synthpreset")
              .replaceWithText(variants[k].replace(sourceId, id).replace(request.name, "Damaged " + juce::String(k)));
    }
    presets.refresh();

    int loaded = 0;
    for (int i = 0; i < (int) presets.getPresets().size(); ++i)
        if (presets.getPresets()[(size_t) i].origin == PresetManager::Origin::user)
        {
            presets.loadPreset(i);
            ++loaded;
            report("user preset '" + presets.getPresets()[(size_t) i].name + "'", play(processor));
        }
    std::printf("%d damaged preset files read, %d of them valid enough to load\n", variants.size(), loaded - 1);
}
}

int main()
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    const auto work = juce::File::createTempFile("skift-session-check");
    work.createDirectory();
    PresetManager::setUserDirectoryOverride(work.getChildFile("presets"));
    juce::Random rng(12345);

    // Base sessions from factory presets that use SEQ, a written-out piece, odd meters, microtuning,
    // acid and drums, so the damage reaches the sequencers, the clip and the tuning code
    const juce::StringArray prefixes { "SEQ", "PNO Ballade", "ODD", "MIC", "AC", "DR" };
    std::vector<std::pair<juce::String, juce::MemoryBlock>> bases;
    {
        const auto probeOwner = std::make_unique<SkiftAudioProcessor>();
        auto& probe = *probeOwner;
        prepare(probe);
        auto& presets = probe.getPresetManager();
        for (const auto& prefix : prefixes)
            for (int i = 0; i < (int) presets.getPresets().size(); ++i)
                if (presets.getPresets()[(size_t) i].name.startsWith(prefix))
                {
                    presets.loadPreset(i);
                    juce::MemoryBlock state;
                    probe.getStateInformation(state);
                    bases.emplace_back(presets.getPresets()[(size_t) i].name, state);
                    break;
                }
    }
    if (bases.size() != (size_t) prefixes.size())
        report("base sessions", "found " + juce::String((int) bases.size()) + " of " + juce::String(prefixes.size()));

    for (const auto& [name, state] : bases)
    {
        const auto processorOwner = std::make_unique<SkiftAudioProcessor>();
        auto& processor = *processorOwner;
        prepare(processor);
        SessionCase session { processor, state, name };
        checkSession(session, rng, work);
    }
    checkPresetFiles(rng);

    PresetManager::setUserDirectoryOverride({});
    work.deleteRecursively();
    std::printf("%d damaged sessions and presets checked: %d failed\n", cases, failures);
    return failures > 0 ? 1 : 0;
}
