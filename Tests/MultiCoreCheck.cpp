// MULTI-CORE VOICES must not change the sound. Four instances play a chord through every factory preset in
// the same order: three render the voices in turn, the fourth spreads them over the voice threads. The check
// fails if the multi-core output differs from the first by a single bit.
// Where the in-turn instances already differ, the sound draws random values that each instance seeds from
// the clock, so nothing can be compared; such presets are counted and skipped. Two witnesses, not one:
// a random choice between a few values (an ARP picking its next note) can come out the same twice.
//
// MultiCoreCheck --bench times every preset in turn and on several cores and lists the largest gains.
#include <JuceHeader.h>
#include "PluginProcessor.h"
#include <algorithm>
#include <chrono>
#include <cstring>
#include <vector>

namespace
{
constexpr double sampleRate = 48000.0;
constexpr int blockSize = 256;
constexpr int heldBlocks = 90;
constexpr int totalBlocks = 140;

struct Render
{
    std::vector<float> samples;
    double seconds { 0.0 };
    bool usedSeveralCores { false };
    bool loaded { false };
};

// A chord whose notes start at different points of the first blocks, so the voices render in stretches of
// different lengths, a few of them shorter than the multi-core minimum
void addChord(juce::MidiBuffer& midi, int block)
{
    static constexpr std::array<int, 8> notes { 36, 48, 55, 60, 64, 67, 71, 74 };
    static constexpr std::array<int, 8> starts { 0, 0, 13, 40, 41, 100, 255, 300 };   // samples into block 1

    for (size_t index = 0; index < notes.size(); ++index)
    {
        const int start = blockSize + starts[index];
        if (start / blockSize == block)
            midi.addEvent(juce::MidiMessage::noteOn(1, notes[index], 0.85f), start % blockSize);
        if (block == heldBlocks)
            midi.addEvent(juce::MidiMessage::noteOff(1, notes[index]), (int) index * 7);
    }
}

// Loads the preset into the instance and plays the chord, from a fresh prepareToPlay
Render play(SkiftAudioProcessor& processor, int presetIndex, bool severalCores)
{
    Render render;
    processor.releaseResources();
    if (processor.getPresetManager().loadPreset(presetIndex).failed())
        return render;
    render.loaded = true;

    VoiceRenderPool::wanted().store(severalCores, std::memory_order_relaxed);
    processor.setRateAndBufferSizeDetails(sampleRate, blockSize);
    processor.prepareToPlay(sampleRate, blockSize);
    render.usedSeveralCores = processor.isRenderingOnSeveralCores();

    juce::AudioBuffer<float> buffer(2, blockSize);
    render.samples.reserve((size_t) (2 * blockSize * totalBlocks));
    const auto started = std::chrono::steady_clock::now();
    for (int block = 0; block < totalBlocks; ++block)
    {
        juce::MidiBuffer midi;
        addChord(midi, block);
        buffer.clear();
        processor.processBlock(buffer, midi);
        for (int channel = 0; channel < 2; ++channel)
            render.samples.insert(render.samples.end(), buffer.getReadPointer(channel),
                                  buffer.getReadPointer(channel) + blockSize);
    }
    render.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return render;
}

// The first sample (counted over both channels, block by block) where two renders differ, or -1
long firstDifference(const Render& a, const Render& b)
{
    if (a.samples.size() != b.samples.size())
        return 0;
    for (size_t index = 0; index < a.samples.size(); ++index)
        if (std::memcmp(&a.samples[index], &b.samples[index], sizeof(float)) != 0)
            return (long) index;
    return -1;
}
} // namespace

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI juceInitialiser;
    const bool bench = argc > 1 && juce::String(argv[1]) == "--bench";

    const int workers = VoiceRenderPool::defaultWorkerCount(VoiceManagedSynthesiser::maxVoices);
    if (workers == 0)
    {
        std::printf("One CPU core: nothing to compare\n");
        return 0;
    }

    // On the heap, as a host creates them: each is over 1 MB
    const auto reference = std::make_unique<SkiftAudioProcessor>();
    const auto witness = std::make_unique<SkiftAudioProcessor>();
    const auto secondWitness = std::make_unique<SkiftAudioProcessor>();
    const auto severalCores = std::make_unique<SkiftAudioProcessor>();

    int compared = 0, skipped = 0, failures = 0;
    struct Timing { juce::String name; double inTurn, severalCores; };
    std::vector<Timing> timings;

    const auto presets = reference->getPresetManager().getPresets();
    for (int index = 0; index < (int) presets.size(); ++index)
    {
        if (presets[(size_t) index].origin != PresetManager::Origin::factory)
            continue;
        const auto& name = presets[(size_t) index].name;

        const auto inTurn = play(*reference, index, false);
        const auto again = play(*witness, index, false);
        const auto third = play(*secondWitness, index, false);
        const auto spread = play(*severalCores, index, true);
        if (! inTurn.loaded || ! again.loaded || ! third.loaded || ! spread.loaded)
        {
            std::printf("FAIL  %-34s could not be loaded\n", name.toRawUTF8());
            ++failures;
            continue;
        }
        if (inTurn.usedSeveralCores || ! spread.usedSeveralCores)
        {
            std::printf("FAIL  %-34s the voice threads did not %s\n", name.toRawUTF8(),
                        inTurn.usedSeveralCores ? "stay off" : "start");
            ++failures;
            continue;
        }

        timings.push_back({ name, inTurn.seconds, spread.seconds });
        if (firstDifference(inTurn, again) >= 0 || firstDifference(inTurn, third) >= 0)
        {
            ++skipped;
            continue;
        }

        ++compared;
        if (const auto at = firstDifference(inTurn, spread); at >= 0)
        {
            const long perBlock = 2L * blockSize;
            std::printf("FAIL  %-34s differs from block %ld, channel %ld, sample %ld: %.9g against %.9g\n",
                        name.toRawUTF8(), at / perBlock, (at % perBlock) / blockSize, at % blockSize,
                        (double) inTurn.samples[(size_t) at], (double) spread.samples[(size_t) at]);
            ++failures;
        }
    }

    if (bench)
    {
        std::sort(timings.begin(), timings.end(), [](const Timing& a, const Timing& b) { return a.inTurn > b.inTurn; });
        double totalInTurn = 0.0, totalSeveral = 0.0;
        for (const auto& timing : timings)
        {
            totalInTurn += timing.inTurn;
            totalSeveral += timing.severalCores;
        }
        std::printf("%d voice threads; %d presets, %.2f s of audio each\n", workers, (int) timings.size(),
                    totalBlocks * blockSize / sampleRate);
        std::printf("%-34s %10s %10s %7s\n", "heaviest presets", "in turn", "cores", "gain");
        for (size_t index = 0; index < std::min<size_t>(15, timings.size()); ++index)
            std::printf("%-34s %8.1fms %8.1fms %6.2fx\n", timings[index].name.toRawUTF8(), timings[index].inTurn * 1000.0,
                        timings[index].severalCores * 1000.0, timings[index].inTurn / timings[index].severalCores);
        std::printf("%-34s %8.1fms %8.1fms %6.2fx\n", "all presets", totalInTurn * 1000.0, totalSeveral * 1000.0,
                    totalInTurn / totalSeveral);
    }

    // The split must really have happened: jobs taken by the pool, and voices rendered on its threads
    const auto& pool = severalCores->getVoiceRenderPool();
    const auto jobs = pool.getJobsRun(), onWorkers = pool.getTasksOnWorkers();
    if (jobs == 0 || onWorkers == 0)
    {
        std::printf("FAIL  the multi-core instance rendered %llu jobs, %llu voices on worker threads\n",
                    (unsigned long long) jobs, (unsigned long long) onWorkers);
        ++failures;
    }
    if (reference->getVoiceRenderPool().getJobsRun() != 0)
    {
        std::printf("FAIL  the in-turn instance used the voice threads\n");
        ++failures;
    }

    std::printf("%d factory presets compared on %d voice threads: %d failed; %d skipped (random from the clock); "
                "%llu jobs, %llu voices rendered on worker threads\n",
                compared, workers, failures, skipped, (unsigned long long) jobs, (unsigned long long) onWorkers);
    return failures > 0 || compared == 0 ? 1 : 0;
}
