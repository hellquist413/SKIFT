#pragma once

#include <JuceHeader.h>
#include <memory>
#include <vector>
#include "SeqClip.h"

// Whole-synth undo / redo. Each entry is a snapshot of every parameter and of the SEQ clip, so one step back
// undoes whatever happened since the last capture: a knob move, a clip edit, a preset load, a randomise.
// Message thread only; the editor calls capture() whenever the mouse is up and something has changed.
class ParameterHistory
{
public:
    explicit ParameterHistory(juce::AudioProcessor& processorToUse) : processor(processorToUse) {}

    // The SEQ clip, which is not a parameter: its revision (changes with every new clip), a copy of it, and
    // how to put one back (as an edit, so the preset shows as changed). Set by the processor.
    std::function<uint64_t()> clipRevision;
    std::function<SeqClip::Clip()> currentClip;
    std::function<void(const SeqClip::Clip&)> restoreClip;

    struct Snapshot
    {
        std::vector<float> values;
        std::shared_ptr<const SeqClip::Clip> clip;
        uint64_t clipRevision { 0 };
    };

    Snapshot takeSnapshot() const
    {
        Snapshot snapshot;
        const auto& parameters = processor.getParameters();
        snapshot.values.reserve((size_t) parameters.size());
        for (auto* parameter : parameters)
            snapshot.values.push_back(parameter->getValue());
        if (clipRevision && currentClip)
        {
            snapshot.clipRevision = clipRevision();
            // The clip is only copied when it is a new one
            if (index >= 0 && states[(size_t) index].clipRevision == snapshot.clipRevision)
                snapshot.clip = states[(size_t) index].clip;
            else
                snapshot.clip = std::make_shared<const SeqClip::Clip>(currentClip());
        }
        return snapshot;
    }

    void applySnapshot(const Snapshot& snapshot)
    {
        const auto& parameters = processor.getParameters();
        for (int i = 0; i < parameters.size() && i < (int) snapshot.values.size(); ++i)
        {
            auto* parameter = parameters[i];
            if (std::abs(parameter->getValue() - snapshot.values[(size_t) i]) > 1.0e-6f)
                parameter->setValueNotifyingHost(snapshot.values[(size_t) i]);
        }
        if (snapshot.clip != nullptr && restoreClip && currentClip && currentClip() != *snapshot.clip)
            restoreClip(*snapshot.clip);
    }

    // Stores the current state as a new undo step if it differs from the step we are on.
    void capture()
    {
        auto current = takeSnapshot();
        if (index >= 0 && ! differs(current, states[(size_t) index]))
            return;

        states.resize((size_t) (index + 1));   // a new edit drops the redo branch
        states.push_back(std::move(current));
        if ((int) states.size() > maxStates)
            states.erase(states.begin());
        index = (int) states.size() - 1;
    }

    bool canUndo() const noexcept { return index > 0; }
    bool canRedo() const noexcept { return index >= 0 && index < (int) states.size() - 1; }

    void undo()
    {
        if (canUndo())
            applySnapshot(states[(size_t) --index]);
    }

    void redo()
    {
        if (canRedo())
            applySnapshot(states[(size_t) ++index]);
    }

private:
    static bool differs(const Snapshot& a, const Snapshot& b)
    {
        if (a.values.size() != b.values.size())
            return true;
        for (size_t i = 0; i < a.values.size(); ++i)
            if (std::abs(a.values[i] - b.values[i]) > 1.0e-6f)
                return true;
        // A new clip that is the same as the one before (a preset reloaded) is no step of its own
        return a.clipRevision != b.clipRevision && (a.clip == nullptr || b.clip == nullptr || *a.clip != *b.clip);
    }

    static constexpr int maxStates = 64;
    juce::AudioProcessor& processor;
    std::vector<Snapshot> states;
    int index { -1 };
};
