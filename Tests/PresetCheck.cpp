// Plays one note through every factory preset and reports sounds that are silent, not finite,
// over full scale or still ringing long after the key is released. Run with Tests/run_preset_check.sh.
//
// With two arguments, <shard> <shards>, it checks only every <shards>-th preset starting at <shard>,
// so the script can run several copies side by side; each copy then ends with one SHARD line that the
// script adds up.
#include <JuceHeader.h>
#include "PluginProcessor.h"

namespace
{
struct Result
{
    double peak { 0.0 }, heldRms { 0.0 }, tailRms { 0.0 };
    bool finite { true };
};

Result playNote(SkiftAudioProcessor& processor)
{
    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 256;
    constexpr int heldBlocks = 280;     // about 1.5 s with the key down
    constexpr int releaseBlocks = 750;  // 4 s after the key is released
    constexpr int tailBlocks = 47;      // the last quarter second is the "tail"

    processor.setRateAndBufferSizeDetails(sampleRate, blockSize);
    processor.prepareToPlay(sampleRate, blockSize);

    juce::AudioBuffer<float> buffer(2, blockSize);
    Result result;
    double heldSquares = 0.0, tailSquares = 0.0;

    for (int block = 0; block < heldBlocks + releaseBlocks; ++block)
    {
        juce::MidiBuffer midi;
        if (block == 1)          midi.addEvent(juce::MidiMessage::noteOn(1, 48, 0.8f), 0);
        if (block == heldBlocks) midi.addEvent(juce::MidiMessage::noteOff(1, 48), 0);

        buffer.clear();
        processor.processBlock(buffer, midi);

        for (int channel = 0; channel < 2; ++channel)
            for (int n = 0; n < blockSize; ++n)
            {
                const double value = buffer.getSample(channel, n);
                if (! std::isfinite(value)) { result.finite = false; continue; }
                result.peak = std::max(result.peak, std::abs(value));
                if (block > 0 && block < heldBlocks) heldSquares += value * value;
                if (block >= heldBlocks + releaseBlocks - tailBlocks) tailSquares += value * value;
            }
    }

    result.heldRms = std::sqrt(heldSquares / (2.0 * blockSize * (heldBlocks - 1)));
    result.tailRms = std::sqrt(tailSquares / (2.0 * blockSize * tailBlocks));
    return result;
}
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    const int shards = argc > 2 ? juce::jmax(1, std::atoi(argv[2])) : 1;
    const int shard = argc > 2 ? juce::jlimit(0, shards - 1, std::atoi(argv[1])) : 0;

    int presetCount = 0;
    {
        // On the heap, as a host creates it: the processor is over 1 MB, more than a Windows main thread's stack
        const auto probeOwner = std::make_unique<SkiftAudioProcessor>();
        auto& probe = *probeOwner;
        presetCount = (int) probe.getPresetManager().getPresets().size();
    }

    int checked = 0, failures = 0, warnings = 0;
    double quietest = 1.0e9, loudest = 0.0;
    juce::String quietestName, loudestName;
    for (int index = shard; index < presetCount; index += shards)
    {
        const auto processorOwner = std::make_unique<SkiftAudioProcessor>();   // a fresh instance per preset: no state carries over
        auto& processor = *processorOwner;
        auto& presets = processor.getPresetManager();
        if (index >= (int) presets.getPresets().size()
            || presets.getPresets()[(size_t) index].origin != PresetManager::Origin::factory)
            continue;

        const auto name = presets.getPresets()[(size_t) index].name;
        if (presets.loadPreset(index).failed())
        {
            std::printf("FAIL  %-34s could not be loaded\n", name.toRawUTF8());
            ++failures;
            continue;
        }

        const auto result = playNote(processor);
        ++checked;
        if (result.heldRms < quietest) { quietest = result.heldRms; quietestName = name; }
        if (result.heldRms > loudest)  { loudest = result.heldRms;  loudestName = name; }

        juce::StringArray problems;
        bool failed = false;
        if (! result.finite)          { problems.add("output not finite"); failed = true; }
        if (result.heldRms < 1.0e-4)  { problems.add("silent while the key is held"); failed = true; }
        if (result.peak > 1.0)        problems.add("peak " + juce::String(result.peak, 2) + " is over full scale");
        if (result.tailRms > 0.02)    problems.add("still at " + juce::String(result.tailRms, 3) + " RMS 4 s after release");

        if (problems.isEmpty())
            continue;

        failed ? ++failures : ++warnings;
        std::printf("%s  %-34s %s\n", failed ? "FAIL" : "WARN", name.toRawUTF8(), problems.joinIntoString("; ").toRawUTF8());
    }

    if (shards > 1)
    {
        // checked failures warnings quietest-rms loudest-rms, then the two names (tab separated)
        std::printf("SHARD\t%d\t%d\t%d\t%.4f\t%.4f\t%s\t%s\n", checked, failures, warnings,
                    quietest, loudest, quietestName.toRawUTF8(), loudestName.toRawUTF8());
        return failures > 0 ? 1 : 0;
    }

    std::printf("%d factory presets checked: %d failed, %d with warnings\n", checked, failures, warnings);
    if (checked > 0)
        std::printf("held RMS from %.4f (%s) to %.4f (%s)\n", quietest, quietestName.toRawUTF8(), loudest, loudestName.toRawUTF8());
    return failures > 0 ? 1 : 0;
}
