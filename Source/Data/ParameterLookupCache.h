#pragma once

#include <JuceHeader.h>
#include <array>
#include <atomic>
#include <cstring>

// Fast path for reading parameters by id on the audio thread.
// AudioProcessorValueTreeState looks an id up by comparing strings down a tree; with several hundred
// parameters and several hundred reads per block that was most of an idle block's cost. Callers pass the
// same string literals every block, so the address of the id is used as the key. A hit is still checked
// against the parameter's own id, because an id built on the fly can reuse an address.
// Entries are atomics and the key is read again after the rest, so a read on another thread (the editor
// also asks for values) can at worst miss and fall back to the normal lookup.
class ParameterLookupCache final
{
public:
    explicit ParameterLookupCache(juce::AudioProcessorValueTreeState& stateToUse) : apvts(stateToUse) {}

    std::atomic<float>* find(const char* id) const noexcept
    {
        if (id == nullptr)
            return nullptr;

        auto& entry = entries[slotFor(id)];
        if (entry.key.load(std::memory_order_acquire) == id)
        {
            const char* stored = entry.storedId.load(std::memory_order_relaxed);
            auto* value = entry.value.load(std::memory_order_relaxed);
            if (stored != nullptr && value != nullptr && entry.key.load(std::memory_order_acquire) == id
                && std::strcmp(stored, id) == 0)
                return value;
        }

        auto* value = apvts.getRawParameterValue(id);
        if (value != nullptr)
            if (const auto* parameter = apvts.getParameter(id))
            {
                entry.key.store(nullptr, std::memory_order_release);
                entry.storedId.store(parameter->paramID.toRawUTF8(), std::memory_order_relaxed);   // lives as long as the parameter
                entry.value.store(value, std::memory_order_relaxed);
                entry.key.store(id, std::memory_order_release);
            }
        return value;
    }

    float get(const char* id, float fallback) const noexcept
    {
        const auto* value = find(id);
        return value != nullptr ? value->load(std::memory_order_relaxed) : fallback;
    }

private:
    struct Entry
    {
        std::atomic<const char*> key { nullptr };
        std::atomic<const char*> storedId { nullptr };
        std::atomic<std::atomic<float>*> value { nullptr };
    };

    static constexpr size_t slotBits = 12;
    static size_t slotFor(const char* id) noexcept
    {
        return (size_t) ((((juce::uint64) (juce::pointer_sized_uint) id >> 2) * 0x9E3779B97F4A7C15ull) >> (64 - slotBits));
    }

    juce::AudioProcessorValueTreeState& apvts;
    mutable std::array<Entry, (size_t) 1 << slotBits> entries;
};
