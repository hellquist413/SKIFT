#include "PresetManager.h"
#include "../Data/AppPaths.h"
#include "../Data/ArpSeqPresets.h"
#include "../Data/GlitchStepEngine.h"
#include "../Data/ModulationMatrix.h"
#include "../Data/NumberText.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace
{
constexpr auto parameterContainerTag = "Parameters";
constexpr auto parameterTag = "PARAM";
constexpr auto presetExtension = ".synthpreset";
constexpr auto selectedPresetIdProperty = "presetLibraryId";
constexpr auto presetDirtyProperty = "presetLibraryDirty";
constexpr int formatVersion = 1;
constexpr int maxPresetFiles = 1000;
constexpr int maxParameterElements = 4096;
constexpr juce::int64 maxPresetBytes = 256 * 1024;
constexpr juce::int64 maxScanBytes = 64 * 1024 * 1024;   // freshly read bytes per refresh; unchanged files come from the cache
constexpr int maxFavourites = 4096;
constexpr juce::int64 maxFavouritesBytes = 256 * 1024;
constexpr int maxTags = 12;
constexpr auto presetLibraryLockName = "com.HellquistMusic.SKIFT.preset-library";

thread_local const PresetManager* stateReplacementSource = nullptr;

// Presets and sessions saved before a parameter existed keep the behaviour they were made with.
// `merged` is the full state; `saved(id)` says whether the saved one set that parameter.
template <typename SavedFn>
void seedSequencerParameters(juce::ValueTree& merged, SavedFn saved)
{
    // The pattern sequencer ran on the ARP's swing, gate and clock settings before it had its own
    for (const auto& [seqId, arpId] : ArpSeqPresets::seqOwnSettings)
    {
        if (saved(seqId))
            continue;
        auto own = merged.getChildWithProperty("id", seqId);
        const auto shared = merged.getChildWithProperty("id", arpId);
        if (own.isValid() && shared.isValid())
            own.setProperty("value", shared.getProperty("value"), nullptr);
    }
    // ARP and SEQ together always played as two layers before the Follow SEQ mode
    if (! saved("ARPSEQ_COMBINE"))
        if (auto combine = merged.getChildWithProperty("id", "ARPSEQ_COMBINE"); combine.isValid())
            combine.setProperty("value", 0.0f, nullptr);
}

juce::File& userDirectoryOverrideStorage()
{
    static juce::File directory;
    return directory;
}

juce::int64 fileModifiedMs(const juce::File& file)
{
    return file.getLastModificationTime().toMilliseconds();
}

juce::Result invalidPresetResult()
{
    return juce::Result::fail("Preset file is invalid.");
}

juce::Result libraryUnavailableResult()
{
    return juce::Result::fail("Preset library is unavailable.");
}

bool isPrintableText(const juce::String& text, int maximumLength) noexcept
{
    if (text.isEmpty() || text.length() > maximumLength)
        return false;

    auto character = text.getCharPointer();

    while (! character.isEmpty())
    {
        const auto codepoint = character.getAndAdvance();

        if (codepoint < 0x20 || (codepoint >= 0x7f && codepoint <= 0x9f))
            return false;
    }

    return true;
}

bool isWithinParameterRange(double value, const juce::NormalisableRange<float>& range) noexcept
{
    if (value < -(double) std::numeric_limits<float>::max()
        || value > (double) std::numeric_limits<float>::max())
    {
        return false;
    }

    const float parameterValue = (float) value;
    const float minimum = std::min(range.start, range.end);
    const float maximum = std::max(range.start, range.end);
    return std::isfinite(parameterValue)
        && parameterValue >= minimum
        && parameterValue <= maximum;
}
}

PresetManager::PresetManager(juce::AudioProcessorValueTreeState& state)
    : apvts(state)
{
    for (auto* processorParameter : apvts.processor.getParameters())
    {
        auto* rangedParameter = dynamic_cast<juce::RangedAudioParameter*>(processorParameter);

        if (rangedParameter == nullptr
            || apvts.getParameter(rangedParameter->paramID) != rangedParameter
            || findParameter(rangedParameter->paramID) >= 0)
        {
            continue;
        }

        parameters.push_back({ rangedParameter->paramID,
                               rangedParameter,
                               apvts.getRawParameterValue(rangedParameter->paramID) });
    }
}

PresetManager::~PresetManager()
{
    cancelPendingUpdate();

    if (initialised)
        for (const auto& parameter : parameters)
            apvts.removeParameterListener(parameter.id, this);
}

juce::Result PresetManager::initialise(juce::ValueTree newDefaultState,
                                       std::vector<FactoryPreset> newFactoryPresets)
{
    if (initialised)
        return juce::Result::fail("Preset manager is already initialised.");

    if (! newDefaultState.isValid()
        || newDefaultState.getType() != apvts.state.getType())
    {
        return juce::Result::fail("Default preset state is unavailable.");
    }

    defaultState = newDefaultState.createCopy();
    juce::ValueTree validatedDefaultState;
    auto result = buildMergedState(newDefaultState, validatedDefaultState);

    if (result.failed())
    {
        defaultState = {};
        return result;
    }

    defaultState = validatedDefaultState.createCopy();
    std::vector<Preset> validatedFactoryPresets;
    std::vector<juce::ValueTree> validatedFactoryStates;

    if (newFactoryPresets.empty())
        newFactoryPresets.push_back({ "factory.init", "Init", defaultState.createCopy() });

    if (newFactoryPresets.size() > (size_t) maxPresetFiles)
    {
        defaultState = {};
        return juce::Result::fail("Too many factory presets were provided.");
    }

    validatedFactoryPresets.reserve(newFactoryPresets.size());
    validatedFactoryStates.reserve(newFactoryPresets.size());

    for (const auto& factoryPreset : newFactoryPresets)
    {
        const auto id = factoryPreset.id.trim();
        const auto name = factoryPreset.name.trim();

        if (id != factoryPreset.id
            || ! isPrintableText(id, 128)
            || ! isValidName(name)
            || name != factoryPreset.name
            || ! factoryPreset.state.isValid()
            || factoryPreset.state.getType() != defaultState.getType())
        {
            defaultState = {};
            return juce::Result::fail("Factory preset data is invalid.");
        }

        for (const auto& existing : validatedFactoryPresets)
        {
            if (existing.id == id || existing.name.compareIgnoreCase(name) == 0)
            {
                defaultState = {};
                return juce::Result::fail("Factory preset identifiers and names must be unique.");
            }
        }

        juce::ValueTree mergedState;
        result = buildMergedState(factoryPreset.state, mergedState);

        if (result.failed())
        {
            defaultState = {};
            return juce::Result::fail("Factory preset data is invalid.");
        }

        auto category = cleanText(factoryPreset.category, 32, false);
        if (category.isEmpty())
        {
            if      (name.startsWith("AC "))  category = "Acid";
            else if (name.startsWith("ARP ")) category = "Arp";
            else if (name.startsWith("BS "))  category = "Bass";
            else if (name.startsWith("DR "))  category = "Drums";
            else if (name.startsWith("FX "))  category = "FX";
            else if (name.startsWith("KEY ")) category = "Keys";
            else if (name.startsWith("LD "))  category = "Lead";
            else if (name.startsWith("MIC ")) category = "Microtonal";
            else if (name.startsWith("ODD ")) category = "Odd Meter";
            else if (name.startsWith("PAD ")) category = "Pad";
            else if (name.startsWith("PNO ")) category = "Piano";
            else if (name.startsWith("PLK ")) category = "Pluck";
            else if (name.startsWith("SEQ ")) category = "Sequence";
            else if (name.startsWith("TIV ")) category = "Tivoli";
            else                              category = factoryCategoryFor(id);
        }
        validatedFactoryPresets.push_back({ id, name, Origin::factory, category });
        validatedFactoryStates.push_back(std::move(mergedState));
    }

    // Sort all factory presets (and their ValueTree states in lockstep) by category, then name
    {
        std::vector<size_t> order(validatedFactoryPresets.size());
        for (size_t i = 0; i < order.size(); ++i)
            order[i] = i;
        std::stable_sort(order.begin(), order.end(), [&validatedFactoryPresets] (size_t a, size_t b)
        {
            const auto& pa = validatedFactoryPresets[a];
            const auto& pb = validatedFactoryPresets[b];
            const int byCat = pa.category.compareNatural(pb.category);
            if (byCat != 0)
                return byCat < 0;
            return pa.name.compareNatural(pb.name) < 0;
        });

        std::vector<Preset> sortedPresets;
        std::vector<juce::ValueTree> sortedStates;
        sortedPresets.reserve(order.size());
        sortedStates.reserve(order.size());
        for (size_t idx : order)
        {
            sortedPresets.push_back(std::move(validatedFactoryPresets[idx]));
            sortedStates.push_back(std::move(validatedFactoryStates[idx]));
        }
        validatedFactoryPresets = std::move(sortedPresets);
        validatedFactoryStates = std::move(sortedStates);
    }

    factoryPresets = std::move(validatedFactoryPresets);
    factoryStates = std::move(validatedFactoryStates);
    presets = factoryPresets;
    presetFiles.assign(presets.size(), {});
    int initialIndex = presets.empty() ? -1 : 0;
    for (size_t i = 0; i < presets.size(); ++i)
        if (presets[i].id == "factory.init-bass")
        {
            initialIndex = (int) i;
            break;
        }
    currentPresetIndex = initialIndex;
    selectedPresetId = initialIndex >= 0 ? presets[(size_t) initialIndex].id : juce::String();
    dirty = false;
    cleanParameterValues.resize(parameters.size());

    for (size_t index = 0; index < parameters.size(); ++index)
        cleanParameterValues[index] = parameters[index].value->load(std::memory_order_acquire);

    for (const auto& parameter : parameters)
        apvts.addParameterListener(parameter.id, this);

    initialised = true;
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        sendChangeMessage();

    return juce::Result::ok();
}

juce::Result PresetManager::refresh()
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (! initialised)
        return juce::Result::fail("Preset manager is not initialised.");

    pendingLibraryResolution = false;

    const auto directory = defaultDirectory();
    std::vector<ScannedPreset> scanned;

    if (directory.exists())
    {
        const auto companyDirectory = AppPaths::baseDirectory();
        const auto productDirectory = AppPaths::productDirectory();

        if (! directory.isDirectory()
            || directory.isSymbolicLink()
            || (! usesDirectoryOverride()
                && (companyDirectory.isSymbolicLink() || productDirectory.isSymbolicLink())))
        {
            return libraryUnavailableResult();
        }

        std::vector<std::pair<juce::File, juce::int64>> candidates;
        int visited = 0;

        for (const auto& entry : juce::RangedDirectoryIterator(directory,
                                                                false,
                                                                "*.synthpreset",
                                                                juce::File::findFiles,
                                                                juce::File::FollowSymlinks::no))
        {
            if (++visited > maxPresetFiles)
                break;

            const auto file = entry.getFile();

            if (isDirectPresetFile(file))
                candidates.emplace_back(file, entry.getFileSize());
        }

        std::sort(candidates.begin(), candidates.end(), [] (const auto& a, const auto& b)
        {
            return a.first.getFileName().compareIgnoreCase(b.first.getFileName()) < 0;
        });

        juce::int64 scannedBytes = 0;
        std::map<juce::String, CacheEntry> newCache;

        for (const auto& [file, fileSize] : candidates)
        {
            if (fileSize <= 0 || fileSize > maxPresetBytes)
                continue;

            const auto key = file.getFileName();
            const auto modifiedMs = fileModifiedMs(file);
            const auto cached = scanCache.find(key);

            if (cached != scanCache.end()
                && cached->second.size == fileSize
                && cached->second.modifiedMs == modifiedMs)
            {
                // Unchanged since the last scan: no need to read and parse it again
                if (cached->second.valid)
                    scanned.push_back({ cached->second.preset, file });

                newCache.emplace(key, cached->second);
                continue;
            }

            if (scannedBytes + fileSize > maxScanBytes)
                break;

            scannedBytes += fileSize;
            ParsedPreset parsed;
            CacheEntry entry;
            entry.size = fileSize;
            entry.modifiedMs = modifiedMs;

            if (parsePresetFile(file, parsed).wasOk())
            {
                entry.valid = true;
                entry.preset = { parsed.uuid, parsed.name, Origin::user,
                                 parsed.category, parsed.author, parsed.description, parsed.tags,
                                 parsed.modifiedMs > 0 ? parsed.modifiedMs : modifiedMs, false };
                scanned.push_back({ entry.preset, file });
            }

            newCache.emplace(key, std::move(entry));
        }

        scanCache.swap(newCache);
    }
    else
    {
        scanCache.clear();
    }

    std::sort(scanned.begin(), scanned.end(), [] (const auto& a, const auto& b)
    {
        const int byName = a.preset.name.compareIgnoreCase(b.preset.name);
        return byName != 0 ? byName < 0 : a.preset.id < b.preset.id;
    });

    loadFavouritesFile();

    std::vector<Preset> refreshedPresets = factoryPresets;
    std::vector<juce::File> refreshedFiles(factoryPresets.size());
    refreshedPresets.reserve(scanned.size() + factoryPresets.size());
    refreshedFiles.reserve(scanned.size() + factoryPresets.size());

    for (auto& item : scanned)
    {
        // Only the id has to be unique: two files may share a name (for example a copied file),
        // and both stay visible. New saves still refuse a name that is already taken.
        const bool duplicate = std::any_of(refreshedPresets.begin(),
                                           refreshedPresets.end(),
                                           [&item] (const Preset& existing)
        {
            return existing.id == item.preset.id;
        });

        if (duplicate)
            continue;

        refreshedPresets.push_back(std::move(item.preset));
        refreshedFiles.push_back(std::move(item.file));
    }

    for (auto& preset : refreshedPresets)
        preset.favourite = favouriteIds.contains(preset.id);

    presets.swap(refreshedPresets);
    presetFiles.swap(refreshedFiles);

    juce::String selectionToResolve;

    {
        const juce::ScopedLock lock(stateReplacementLock);
        selectionToResolve = selectedPresetId;
    }

    const int restoredIndex = selectionToResolve.isEmpty() ? -1 : findPreset(selectionToResolve);

    {
        const juce::ScopedLock lock(stateReplacementLock);

        if (selectedPresetId == selectionToResolve)
        {
            currentPresetIndex = restoredIndex;

            if (restoredIndex < 0)
            {
                selectedPresetId.clear();
                dirty = true;
                cleanParameterValues.clear();
            }
        }
    }

    sendChangeMessage();
    return juce::Result::ok();
}

juce::Result PresetManager::applyExternalState(const juce::ValueTree& state)
{
    if (! initialised)
        return juce::Result::fail("Preset manager is not initialised.");

    juce::ValueTree mergedState;
    const auto result = buildMergedState(state, mergedState, true);

    if (result.failed())
        return result;

    juce::String restoredId;
    bool restoredDirty = false;

    if (state.hasProperty(selectedPresetIdProperty))
    {
        restoredId = state.getProperty(selectedPresetIdProperty).toString();

        if ((! restoredId.startsWith("factory.") && ! isCanonicalUuid(restoredId))
            || ! isPrintableText(restoredId, 128))
        {
            restoredId.clear();
            restoredDirty = true;
        }
    }

    if (state.hasProperty(presetDirtyProperty))
    {
        const auto dirtyText = state.getProperty(presetDirtyProperty).toString();

        if (dirtyText == "1" || dirtyText.equalsIgnoreCase("true"))
            restoredDirty = true;
        else if (dirtyText != "0" && ! dirtyText.equalsIgnoreCase("false"))
            restoredDirty = true;
    }

    int restoredIndex = -1;

    if (restoredId.isNotEmpty())
    {
        if (auto* messageManager = juce::MessageManager::getInstanceWithoutCreating();
            messageManager != nullptr && messageManager->isThisTheMessageThread())
        {
            restoredIndex = findPreset(restoredId);

            if (restoredIndex < 0 && restoredId.startsWith("factory."))
            {
                restoredId.clear();
                restoredDirty = true;
            }
        }
        else
        {
            for (int index = 0; index < (int) factoryPresets.size(); ++index)
                if (factoryPresets[(size_t) index].id == restoredId)
                {
                    restoredIndex = index;
                    break;
                }

            if (restoredIndex < 0)
            {
                if (restoredId.startsWith("factory."))
                {
                    restoredId.clear();
                    restoredDirty = true;
                }
            }
        }
    }

    pendingLibraryResolution = restoredId.isNotEmpty()
        && restoredIndex < 0
        && isCanonicalUuid(restoredId);

    replaceStateAndSelect(mergedState, restoredIndex, restoredId, restoredDirty);
    return juce::Result::ok();
}

juce::ValueTree PresetManager::copyStateWithMetadata() const
{
    juce::ValueTree state;
    juce::String presetId;
    bool presetIsDirty = false;
    std::vector<float> snapshotValues;

    {
        const juce::ScopedLock lock(stateReplacementLock);
        bool stableSnapshot = false;
        state = copyCurrentParameterStateLocked(nullptr, &stableSnapshot, &snapshotValues);
        presetId = selectedPresetId;
        presetIsDirty = dirty.load()
            || ! stableSnapshot
            || (presetId.isNotEmpty()
                && (cleanParameterValues.size() != snapshotValues.size()
                    || ! std::equal(cleanParameterValues.begin(),
                                    cleanParameterValues.end(),
                                    snapshotValues.begin(),
                                    [] (float expected, float actual)
                                    {
                                        return juce::approximatelyEqual(expected, actual);
                                    })));
    }

    if (! state.isValid())
        return {};

    if (captureExtraState)
    {
        const auto extra = captureExtraState();
        for (const auto& id : extra.getAllKeys())
        {
            juce::ValueTree child("PARAM");
            child.setProperty("id", id, nullptr);
            child.setProperty("value", extra[id], nullptr);
            state.appendChild(child, nullptr);
        }
    }

    if (presetId.isNotEmpty())
        state.setProperty(selectedPresetIdProperty, presetId, nullptr);
    else
        state.removeProperty(selectedPresetIdProperty, nullptr);

    state.setProperty(presetDirtyProperty, presetIsDirty, nullptr);
    return state;
}

const PresetManager::Preset* PresetManager::getCurrentPreset() const noexcept
{
    const int index = currentPresetIndex.load();
    return juce::isPositiveAndBelow(index, (int) presets.size()) ? &presets[(size_t) index] : nullptr;
}

void PresetManager::setSectionLocked(LockSection section, bool locked) noexcept
{
    bool changed = false;
    switch (section)
    {
    case LockSection::glitchFx: changed = glitchFxLocked.exchange(locked) != locked; break;
    case LockSection::fxRack:   changed = fxRackLocked.exchange(locked) != locked; break;
    case LockSection::arp:      changed = arpLocked.exchange(locked) != locked; break;
    case LockSection::mod:      changed = modLocked.exchange(locked) != locked; break;
    }

    if (changed && juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        sendChangeMessage();
}

bool PresetManager::isSectionLocked(LockSection section) const noexcept
{
    switch (section)
    {
    case LockSection::glitchFx: return glitchFxLocked.load(std::memory_order_relaxed);
    case LockSection::fxRack:   return fxRackLocked.load(std::memory_order_relaxed);
    case LockSection::arp:      return arpLocked.load(std::memory_order_relaxed);
    case LockSection::mod:      return modLocked.load(std::memory_order_relaxed);
    }
    return false;
}

bool PresetManager::isParameterLocked(const juce::String& parameterId) const noexcept
{
    if (glitchFxLocked.load(std::memory_order_relaxed)
        && (parameterId.startsWith("GLITCH_") || parameterId.startsWith("FXS_")))
        return true;
    if (fxRackLocked.load(std::memory_order_relaxed) && (parameterId.startsWith("FX_") || parameterId.startsWith("FX2_")))
        return true;
    // The ARP lock covers the whole ARP / SEQ tab: arpeggiator, pattern sequencer and macro keyframes
    if (arpLocked.load(std::memory_order_relaxed)
        && (parameterId.startsWith("ARP_") || parameterId.startsWith("ARPSEQ_") || parameterId.startsWith("KEY_")))
        return true;
    // The MOD lock covers LFO 1, LFO 2, STEP LFO, MOD envelopes, Mod Matrix and Macros
    if (modLocked.load(std::memory_order_relaxed)
        && (parameterId.startsWith("LFO_") || parameterId.startsWith("LFO2_")
            || parameterId.startsWith("STEP_LFO_") || parameterId.startsWith("MOD_")
            || parameterId.startsWith("MOD2_") || parameterId.startsWith("MOD3_")
            || parameterId.startsWith("MATRIX_") || parameterId.startsWith("MACRO_")))
        return true;
    return extraParameterLock != nullptr && extraParameterLock(parameterId);
}

void PresetManager::preserveLockedParameters(juce::ValueTree& incomingState) const
{
    if (! glitchFxLocked.load(std::memory_order_relaxed)
        && ! fxRackLocked.load(std::memory_order_relaxed)
        && ! arpLocked.load(std::memory_order_relaxed)
        && ! modLocked.load(std::memory_order_relaxed)
        && extraParameterLock == nullptr)
    {
        return;
    }

    for (const auto& param : parameters)
    {
        if (! isParameterLocked(param.id) || param.value == nullptr)
            continue;

        const float liveValue = param.value->load(std::memory_order_acquire);
        auto child = incomingState.getChildWithProperty("id", param.id);
        if (child.isValid())
        {
            child.setProperty("value", liveValue, nullptr);
        }
        else
        {
            juce::ValueTree paramTree(parameterTag);
            paramTree.setProperty("id", param.id, nullptr);
            paramTree.setProperty("value", liveValue, nullptr);
            incomingState.appendChild(paramTree, nullptr);
        }
    }
}

juce::Result PresetManager::loadPreset(int index)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (! juce::isPositiveAndBelow(index, (int) presets.size())
        || presetFiles.size() != presets.size())
    {
        return juce::Result::fail("Preset selection is invalid.");
    }

    if (presets[(size_t) index].origin == Origin::factory)
    {
        if (! juce::isPositiveAndBelow(index, (int) factoryStates.size())
            || ! juce::isPositiveAndBelow(index, (int) factoryPresets.size())
            || presets[(size_t) index].id != factoryPresets[(size_t) index].id
            || ! factoryStates[(size_t) index].isValid())
        {
            return juce::Result::fail("Factory preset is unavailable.");
        }

        auto stateCopy = factoryStates[(size_t) index].createCopy();
        preserveLockedParameters(stateCopy);
        replaceStateAndSelect(stateCopy, index, {}, false, true);
        return juce::Result::ok();
    }

    ParsedPreset parsed;
    auto result = parsePresetFile(presetFiles[(size_t) index], parsed);

    if (result.failed() || parsed.uuid != presets[(size_t) index].id)
        return invalidPresetResult();

    juce::ValueTree mergedState;
    result = buildMergedState(parsed, mergedState);

    if (result.failed())
        return result;

    presets[(size_t) index].name = parsed.name;
    preserveLockedParameters(mergedState);
    replaceStateAndSelect(mergedState, index, {}, false, true);
    return juce::Result::ok();
}

juce::Result PresetManager::loadPrevious()
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (presets.empty())
        return juce::Result::fail("No presets are available.");

    const int current = currentPresetIndex.load();
    const int previous = current < 0 ? (int) presets.size() - 1
                                     : (current - 1 + (int) presets.size()) % (int) presets.size();
    return loadPreset(previous);
}

juce::Result PresetManager::loadNext()
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (presets.empty())
        return juce::Result::fail("No presets are available.");

    const int current = currentPresetIndex.load();
    const int next = current < 0 ? 0 : (current + 1) % (int) presets.size();
    return loadPreset(next);
}

class PresetManager::LibraryLock final
{
public:
    LibraryLock() : lock(presetLibraryLockName) { held = lock.enter(1000); }
    ~LibraryLock() { if (held) lock.exit(); }
    bool isHeld() const noexcept { return held; }

private:
    juce::InterProcessLock lock;
    bool held { false };

    JUCE_DECLARE_NON_COPYABLE(LibraryLock)
};

PresetManager::NameCheck PresetManager::checkName(const juce::String& requestedName,
                                                  const juce::String& ignoreId) const
{
    NameCheck result;
    const auto name = requestedName.trim();
    result.message = validateUserName(name);

    if (result.message.isNotEmpty())
        return result;

    for (const auto& preset : presets)
    {
        if (preset.id == ignoreId || preset.name.compareIgnoreCase(name) != 0)
            continue;

        result.existingId = preset.id;

        if (preset.origin == Origin::factory)
        {
            result.status = NameCheck::Status::factoryConflict;
            result.message = "A factory preset already has this name. Factory presets cannot be replaced.";
        }
        else
        {
            result.status = NameCheck::Status::replaceUser;
            result.message = "A preset with this name already exists.";
        }

        return result;
    }

    result.status = NameCheck::Status::ok;
    return result;
}

juce::Result PresetManager::save(const SaveRequest& request)
{
    return commitSave(request, {});
}

juce::Result PresetManager::overwritePreset(int index)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (! juce::isPositiveAndBelow(index, (int) presets.size()))
        return juce::Result::fail("Preset selection is invalid.");

    const auto preset = presets[(size_t) index];

    if (preset.origin == Origin::factory)
        return juce::Result::fail("Factory presets cannot be overwritten. Use Save As to make a copy.");

    SaveRequest request;
    request.name = preset.name;
    request.category = preset.category;
    request.author = preset.author;
    request.description = preset.description;
    request.tags = preset.tags;
    return commitSave(request, preset.id);
}

// Writes the current sound as a user preset. targetId empty: new preset, or the user preset of the same name
// when request.replaceExisting is set. targetId set: that user preset is overwritten (under its own name).
juce::Result PresetManager::commitSave(const SaveRequest& requestedSave, const juce::String& targetId)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (! initialised)
        return juce::Result::fail("Preset manager is not initialised.");

    SaveRequest request = requestedSave;
    request.name = request.name.trim();

    if (const auto reason = validateUserName(request.name); reason.isNotEmpty())
        return juce::Result::fail(reason);

    request.category = cleanText(request.category, 32, false);
    if (request.category.isEmpty())
        request.category = "User";
    request.author = cleanText(request.author, 64, false);
    request.description = cleanText(request.description, 1000, true);
    request.tags = cleanTags(request.tags);

    LibraryLock libraryLock;

    if (! libraryLock.isHeld())
        return juce::Result::fail("Preset library is busy.");

    auto result = refresh();

    if (result.failed())
        return result;

    juce::String uuid = targetId;

    if (targetId.isNotEmpty())
    {
        const int targetIndex = findPreset(targetId);

        if (targetIndex < 0 || presets[(size_t) targetIndex].origin != Origin::user)
            return juce::Result::fail("The preset is no longer available.");
    }

    const auto check = checkName(request.name, targetId);

    if (check.status == NameCheck::Status::factoryConflict)
        return juce::Result::fail(check.message);

    if (check.status == NameCheck::Status::replaceUser)
    {
        if (targetId.isNotEmpty() || ! request.replaceExisting)
            return juce::Result::fail(check.message);

        uuid = check.existingId;
    }

    const bool replacing = uuid.isNotEmpty();

    if (! replacing)
        uuid = juce::Uuid().toDashedString();

    juce::String xml;
    uint64_t capturedRevision = 0;
    std::vector<float> capturedValues;
    result = createPresetXml(uuid, request, juce::Time::currentTimeMillis(), xml, capturedRevision, capturedValues);

    if (result.failed())
        return result;

    const auto directory = defaultDirectory();
    result = ensureLibraryDirectory(directory);

    if (result.failed())
        return result;

    if (! replacing && ! hasSaveCapacity(directory))
        return juce::Result::fail("Preset library is full.");

    const auto target = directory.getChildFile(uuid + presetExtension);

    if (! isDirectPresetFile(target)
        || (! replacing && target.exists())
        || (replacing && ! target.existsAsFile()))
    {
        return juce::Result::fail("Preset could not be saved.");
    }

    result = writePresetFile(target, xml, ! replacing);

    if (result.failed())
        return result;

    result = refresh();

    if (result.failed())
        return juce::Result::fail("Preset was saved, but the library could not be refreshed.");

    const int savedIndex = findPreset(uuid);

    if (savedIndex < 0)
        return juce::Result::fail("Preset was saved, but is not available in the library.");

    cancelPendingUpdate();

    {
        const juce::ScopedLock lock(stateReplacementLock);

        const auto valuesStillMatch = [&]
        {
            if (capturedValues.size() != parameters.size())
                return false;

            for (size_t index = 0; index < parameters.size(); ++index)
                if (parameters[index].value->load(std::memory_order_acquire) != capturedValues[index])
                    return false;

            return true;
        };

        if (stateRevision.load(std::memory_order_acquire) == capturedRevision
            && valuesStillMatch())
        {
            dirty = false;

            if (stateRevision.load(std::memory_order_acquire) == capturedRevision
                && valuesStillMatch())
            {
                currentPresetIndex = savedIndex;
                selectedPresetId = uuid;
                cleanParameterValues = capturedValues;
            }
            else
            {
                dirty = true;
            }
        }
    }

    sendChangeMessage();
    return juce::Result::ok();
}

juce::Result PresetManager::writePresetFile(const juce::File& target,
                                            const juce::String& xml,
                                            bool mustNotExist) const
{
    juce::TemporaryFile temporary(target);
    bool writeSucceeded = false;

    {
        juce::FileOutputStream output(temporary.getFile());

        if (output.openedOk()
            && output.setPosition(0)
            && output.truncate().wasOk()
            && output.writeText(xml, false, false, "\n"))
        {
            output.flush();
            writeSucceeded = output.getStatus().wasOk();
        }
    }

    if (! writeSucceeded
        || (mustNotExist && target.exists())
        || ! temporary.overwriteTargetFileWithTemporary())
    {
        return juce::Result::fail("Preset could not be saved.");
    }

    return juce::Result::ok();
}

// Rewrites an existing, valid preset file with a new name and modification time; the sound stays as it is.
juce::Result PresetManager::rewriteFile(const juce::File& file, const juce::String& newName) const
{
    ParsedPreset parsed;

    if (parsePresetFile(file, parsed).failed())
        return invalidPresetResult();

    auto input = file.createInputStream();
    juce::MemoryBlock data;

    if (input == nullptr || input->readIntoMemoryBlock(data, (ssize_t) maxPresetBytes + 1) == 0)
        return invalidPresetResult();

    juce::XmlDocument document(juce::String::fromUTF8(static_cast<const char*>(data.getData()),
                                                      (int) data.getSize()));
    document.setEmptyTextElementsIgnored(true);
    auto root = document.getDocumentElement();

    if (root == nullptr)
        return invalidPresetResult();

    root->setAttribute("name", newName);
    root->setAttribute("modified", juce::String(juce::Time::currentTimeMillis()));
    const auto xml = root->toString();

    if (xml.isEmpty() || xml.getNumBytesAsUTF8() > (size_t) maxPresetBytes)
        return juce::Result::fail("Preset data is too large.");

    return writePresetFile(file, xml, false);
}

juce::Result PresetManager::renamePreset(int index, const juce::String& requestedName)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (! initialised)
        return juce::Result::fail("Preset manager is not initialised.");

    if (! juce::isPositiveAndBelow(index, (int) presets.size()))
        return juce::Result::fail("Preset selection is invalid.");

    if (presets[(size_t) index].origin == Origin::factory)
        return juce::Result::fail("Factory presets cannot be renamed.");

    const auto id = presets[(size_t) index].id;
    const auto name = requestedName.trim();

    if (const auto reason = validateUserName(name); reason.isNotEmpty())
        return juce::Result::fail(reason);

    LibraryLock libraryLock;

    if (! libraryLock.isHeld())
        return juce::Result::fail("Preset library is busy.");

    auto result = refresh();

    if (result.failed())
        return result;

    const int current = findPreset(id);

    if (current < 0 || presets[(size_t) current].origin != Origin::user)
        return juce::Result::fail("The preset is no longer available.");

    if (const auto check = checkName(name, id); check.status != NameCheck::Status::ok)
        return juce::Result::fail(check.message);

    result = rewriteFile(presetFiles[(size_t) current], name);

    if (result.failed())
        return result;

    return refresh();
}

juce::Result PresetManager::deletePreset(int index)
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (! initialised)
        return juce::Result::fail("Preset manager is not initialised.");

    if (! juce::isPositiveAndBelow(index, (int) presets.size()))
        return juce::Result::fail("Preset selection is invalid.");

    if (presets[(size_t) index].origin == Origin::factory)
        return juce::Result::fail("Factory presets cannot be deleted.");

    const auto id = presets[(size_t) index].id;
    LibraryLock libraryLock;

    if (! libraryLock.isHeld())
        return juce::Result::fail("Preset library is busy.");

    auto result = refresh();

    if (result.failed())
        return result;

    const int current = findPreset(id);

    if (current < 0 || presets[(size_t) current].origin != Origin::user)
        return juce::Result::fail("The preset is no longer available.");

    const auto file = presetFiles[(size_t) current];

    if (! isDirectPresetFile(file) || ! file.existsAsFile())
        return juce::Result::fail("The preset file is no longer available.");

    bool moved = false;

    if (usesDirectoryOverride())
    {
        const auto trash = defaultDirectory().getChildFile(".trash");
        moved = trash.createDirectory().wasOk()
             && file.moveFileTo(trash.getChildFile(file.getFileName()));
    }
    else
    {
        moved = file.moveToTrash();
    }

    if (! moved)
        return juce::Result::fail("The preset file could not be moved to the trash.");

    if (favouriteIds.contains(id))
    {
        favouriteIds.removeString(id);
        saveFavouritesFile();
    }

    return refresh();
}

juce::Result PresetManager::loadInit()
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (! initialised || ! defaultState.isValid())
        return juce::Result::fail("Default preset state is unavailable.");

    auto state = defaultState.createCopy();
    preserveLockedParameters(state);
    replaceStateAndSelect(state, -1, {}, false, true);
    return juce::Result::ok();
}

juce::Result PresetManager::setFavourite(const juce::String& id, bool shouldBeFavourite)
{
    JUCE_ASSERT_MESSAGE_THREAD

    const int index = findPreset(id);

    if (index < 0)
        return juce::Result::fail("Preset selection is invalid.");

    if (favouriteIds.contains(id) == shouldBeFavourite)
        return juce::Result::ok();

    if (shouldBeFavourite)
    {
        if (favouriteIds.size() >= maxFavourites)
            return juce::Result::fail("Too many favourites.");

        favouriteIds.add(id);
    }
    else
    {
        favouriteIds.removeString(id);
    }

    presets[(size_t) index].favourite = shouldBeFavourite;
    const auto result = saveFavouritesFile();
    sendChangeMessage();
    return result;
}

juce::File PresetManager::favouritesFile() const
{
    return defaultDirectory().getChildFile("favourites.txt");
}

void PresetManager::loadFavouritesFile()
{
    favouriteIds.clear();
    const auto file = favouritesFile();

    if (file.isSymbolicLink() || ! file.existsAsFile())
        return;

    const auto size = file.getSize();

    if (size <= 0 || size > maxFavouritesBytes)
        return;

    juce::StringArray lines;
    lines.addLines(file.loadFileAsString());

    for (const auto& line : lines)
    {
        const auto id = line.trim();

        if (id.isEmpty() || id.length() > 128)
            continue;

        if ((id.startsWith("factory.") && isPrintableText(id, 128)) || isCanonicalUuid(id))
            favouriteIds.addIfNotAlreadyThere(id);

        if (favouriteIds.size() >= maxFavourites)
            break;
    }
}

juce::Result PresetManager::saveFavouritesFile() const
{
    const auto directory = defaultDirectory();
    const auto prepared = ensureLibraryDirectory(directory);

    if (prepared.failed())
        return prepared;

    const auto target = favouritesFile();

    if (target.isSymbolicLink())
        return libraryUnavailableResult();

    const auto text = favouriteIds.joinIntoString("\n") + "\n";
    juce::TemporaryFile temporary(target);

    if (! temporary.getFile().replaceWithText(text, false, false, "\n")
        || ! temporary.overwriteTargetFileWithTemporary())
    {
        return juce::Result::fail("Favourites could not be saved.");
    }

    return juce::Result::ok();
}

juce::File PresetManager::getPresetFile(int index) const
{
    if (juce::isPositiveAndBelow(index, (int) presets.size())
        && presets[(size_t) index].origin == Origin::user
        && presetFiles.size() == presets.size())
    {
        return presetFiles[(size_t) index];
    }

    return {};
}

juce::String PresetManager::displayCategory(const Preset& preset)
{
    return preset.category.isNotEmpty() ? preset.category : juce::String(uncategorisedName);
}

void PresetManager::setUserDirectoryOverride(const juce::File& directory)
{
    userDirectoryOverrideStorage() = directory;
}

bool PresetManager::usesDirectoryOverride() noexcept
{
    return userDirectoryOverrideStorage() != juce::File();
}

juce::File PresetManager::defaultDirectory()
{
    if (usesDirectoryOverride())
        return userDirectoryOverrideStorage();

    return AppPaths::productDirectory().getChildFile("Presets");
}

void PresetManager::notifyExtraStateEdited()
{
    stateRevision.fetch_add(1, std::memory_order_acq_rel);

    if (! dirty.exchange(true)
        && juce::MessageManager::getInstanceWithoutCreating() != nullptr)
    {
        triggerAsyncUpdate();
    }
}

void PresetManager::parameterChanged(const juce::String&, float)
{
    if (stateReplacementSource == this)
        return;

    stateRevision.fetch_add(1, std::memory_order_acq_rel);

    if (! dirty.exchange(true)
        && juce::MessageManager::getInstanceWithoutCreating() != nullptr)
    {
        triggerAsyncUpdate();
    }
}

void PresetManager::handleAsyncUpdate()
{
    juce::String pendingId;

    {
        const juce::ScopedLock lock(stateReplacementLock);

        if (currentPresetIndex.load() < 0)
            pendingId = selectedPresetId;
    }

    if (pendingId.isNotEmpty())
    {
        if (pendingLibraryResolution.exchange(false))
        {
            if (refresh().failed())
            {
                {
                    const juce::ScopedLock lock(stateReplacementLock);

                    if (currentPresetIndex.load() < 0 && selectedPresetId == pendingId)
                    {
                        selectedPresetId.clear();
                        dirty = true;
                        cleanParameterValues.clear();
                    }
                }

                sendChangeMessage();
            }

            return;
        }

        const int resolvedIndex = findPreset(pendingId);

        if (resolvedIndex >= 0)
        {
            const juce::ScopedLock lock(stateReplacementLock);

            if (currentPresetIndex.load() < 0 && selectedPresetId == pendingId)
                currentPresetIndex = resolvedIndex;
        }
    }

    sendChangeMessage();
}

juce::Result PresetManager::parsePresetFile(const juce::File& file, ParsedPreset& parsed) const
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (! isDirectPresetFile(file) || ! file.existsAsFile())
        return invalidPresetResult();

    const auto fileSize = file.getSize();

    if (fileSize <= 0 || fileSize > maxPresetBytes)
        return invalidPresetResult();

    auto input = file.createInputStream();
    juce::MemoryBlock data;

    if (input == nullptr
        || input->readIntoMemoryBlock(data, (ssize_t) maxPresetBytes + 1) == 0
        || data.getSize() == 0
        || data.getSize() > (size_t) maxPresetBytes
        || std::memchr(data.getData(), 0, data.getSize()) != nullptr
        || containsDoctype(data))
    {
        return invalidPresetResult();
    }

    const auto* utf8 = static_cast<const char*>(data.getData());

    if (! juce::CharPointer_UTF8::isValidString(utf8, (int) data.getSize()))
        return invalidPresetResult();

    juce::XmlDocument document(juce::String::fromUTF8(utf8, (int) data.getSize()));
    document.setEmptyTextElementsIgnored(true);
    auto root = document.getDocumentElement();

    if (root == nullptr
        || ! (root->hasTagName(AppPaths::presetRootTag()) || root->hasTagName(AppPaths::legacyPresetRootTag()))
        || root->getNumAttributes() < 4
        || root->getNumAttributes() > 9
        || ! root->hasAttribute("productId")
        || ! root->hasAttribute("formatVersion")
        || ! root->hasAttribute("uuid")
        || ! root->hasAttribute("name"))
    {
        return invalidPresetResult();
    }

    // The four identity attributes are required; the metadata attributes are optional (files saved by
    // older versions have none). Anything else makes the file invalid.
    for (int attribute = 0; attribute < root->getNumAttributes(); ++attribute)
    {
        const auto& attributeName = root->getAttributeName(attribute);

        if (attributeName != "productId"
            && attributeName != "formatVersion"
            && attributeName != "uuid"
            && attributeName != "name"
            && attributeName != "category"
            && attributeName != "author"
            && attributeName != "description"
            && attributeName != "tags"
            && attributeName != "modified")
        {
            return invalidPresetResult();
        }
    }

    parsed.uuid = root->getStringAttribute("uuid");
    parsed.name = root->getStringAttribute("name");
    parsed.category = cleanText(root->getStringAttribute("category"), 32, false);
    parsed.author = cleanText(root->getStringAttribute("author"), 64, false);
    parsed.description = cleanText(root->getStringAttribute("description"), 1000, true);
    parsed.tags = cleanTags(juce::StringArray::fromTokens(root->getStringAttribute("tags").substring(0, 512), ",", ""));
    parsed.modifiedMs = 0;

    if (const auto modifiedText = root->getStringAttribute("modified");
        modifiedText.length() > 0 && modifiedText.length() <= 15 && modifiedText.containsOnly("0123456789"))
    {
        parsed.modifiedMs = modifiedText.getLargeIntValue();
    }

    if ((root->getStringAttribute("productId") != AppPaths::productId()
         && root->getStringAttribute("productId") != AppPaths::legacyProductId())
        || root->getStringAttribute("formatVersion") != juce::String(formatVersion)
        || ! isCanonicalUuid(parsed.uuid)
        || parsed.uuid != file.getFileNameWithoutExtension()
        || ! isValidName(parsed.name)
        || parsed.name != parsed.name.trim()
        || root->getNumChildElements() != 1)
    {
        return invalidPresetResult();
    }

    const auto* parameterContainer = root->getChildElement(0);

    if (parameterContainer == nullptr
        || ! parameterContainer->hasTagName(parameterContainerTag)
        || parameterContainer->getNumAttributes() != 0
        || parameterContainer->getNumChildElements() > maxParameterElements)
    {
        return invalidPresetResult();
    }

    parsed.values.clear();
    parsed.values.reserve((size_t) juce::jmin(parameterContainer->getNumChildElements(),
                                              (int) parameters.size()));
    std::vector<bool> seen(parameters.size(), false);

    for (const auto* parameterElement : parameterContainer->getChildIterator())
    {
        if (parameterElement == nullptr
            || ! parameterElement->hasTagName(parameterTag)
            || parameterElement->getNumAttributes() != 2
            || parameterElement->getNumChildElements() != 0
            || ! parameterElement->hasAttribute("id")
            || ! parameterElement->hasAttribute("value"))
        {
            return invalidPresetResult();
        }

        for (int attribute = 0; attribute < parameterElement->getNumAttributes(); ++attribute)
        {
            const auto& attributeName = parameterElement->getAttributeName(attribute);

            if (attributeName != "id" && attributeName != "value")
                return invalidPresetResult();
        }

        const auto id = parameterElement->getStringAttribute("id");

        if (id.isEmpty() || id.length() > 128)
            return invalidPresetResult();

        if (extraStateIds.contains(id))
        {
            const auto valueText = parameterElement->getStringAttribute("value");
            if (! parsed.extra.containsKey(id) && validateExtraState && validateExtraState(id, valueText))
                parsed.extra.set(id, valueText);
            continue;
        }

        const int parameterIndex = findParameter(id);

        if (parameterIndex < 0)
            continue;

        if (seen[(size_t) parameterIndex])
            return invalidPresetResult();

        seen[(size_t) parameterIndex] = true;
        const auto valueText = parameterElement->getStringAttribute("value");
        double value = 0.0;

        if (valueText.isEmpty() || valueText.length() > 64 || ! parseFiniteNumber(valueText, value))
            return invalidPresetResult();

        const auto& range = parameters[(size_t) parameterIndex].parameter->getNormalisableRange();
        if (! isWithinParameterRange(value, range))
            return invalidPresetResult();

        parsed.values.emplace_back((size_t) parameterIndex, (float) value);
    }

    return juce::Result::ok();
}

juce::Result PresetManager::buildMergedState(const ParsedPreset& parsed, juce::ValueTree& state) const
{
    state = defaultState.createCopy();

    if (! state.isValid() || state.getNumChildren() > maxParameterElements)
        return juce::Result::fail("Default preset state is unavailable.");

    for (const auto& [parameterIndex, value] : parsed.values)
    {
        if (parameterIndex >= parameters.size())
            return invalidPresetResult();

        auto child = state.getChildWithProperty("id", parameters[parameterIndex].id);

        if (! child.isValid())
            return juce::Result::fail("Default preset state is unavailable.");

        const auto& range = parameters[parameterIndex].parameter->getNormalisableRange();
        const float snappedValue = range.snapToLegalValue(value);

        if (! std::isfinite(snappedValue))
            return invalidPresetResult();

        child.setProperty("value", snappedValue, nullptr);
    }

    for (const auto& id : parsed.extra.getAllKeys())
    {
        juce::ValueTree extra("PARAM");
        extra.setProperty("id", id, nullptr);
        extra.setProperty("value", parsed.extra[id], nullptr);
        state.appendChild(extra, nullptr);
    }

    seedSequencerParameters(state, [this, &parsed] (const char* id)
    {
        const int index = findParameter(id);
        return std::any_of(parsed.values.begin(), parsed.values.end(),
                           [index] (const auto& entry) { return (int) entry.first == index; });
    });
    return juce::Result::ok();
}

juce::Result PresetManager::buildMergedState(const juce::ValueTree& incoming,
                                              juce::ValueTree& state,
                                              bool allowRangeMigration) const
{
    if (! defaultState.isValid()
        || ! incoming.isValid()
        || incoming.getType() != defaultState.getType())
    {
        return invalidPresetResult();
    }

    state = defaultState.createCopy();

    if (! state.isValid() || state.getNumChildren() > maxParameterElements)
        return juce::Result::fail("Default preset state is unavailable.");

    if (incoming.getNumChildren() > maxParameterElements)
        return invalidPresetResult();

    std::vector<bool> defaultSeen(parameters.size(), false);

    for (int childIndex = 0; childIndex < state.getNumChildren(); ++childIndex)
    {
        auto child = state.getChild(childIndex);

        if (! child.hasProperty("id"))
            continue;

        const auto id = child.getProperty("id").toString();
        const int parameterIndex = findParameter(id);

        if (parameterIndex < 0)
            continue;

        if (defaultSeen[(size_t) parameterIndex] || ! child.hasProperty("value"))
            return juce::Result::fail("Default preset state is unavailable.");

        defaultSeen[(size_t) parameterIndex] = true;
        const auto valueText = child.getProperty("value").toString();
        double value = 0.0;

        if (valueText.isEmpty() || valueText.length() > 64 || ! parseFiniteNumber(valueText, value))
            return juce::Result::fail("Default preset state is unavailable.");

        const auto& range = parameters[(size_t) parameterIndex].parameter->getNormalisableRange();
        if (! isWithinParameterRange(value, range))
            return juce::Result::fail("Default preset state is unavailable.");

        child.setProperty("value", range.snapToLegalValue((float) value), nullptr);
    }

    if (std::any_of(defaultSeen.begin(), defaultSeen.end(), [] (bool seen) { return ! seen; }))
        return juce::Result::fail("Default preset state is unavailable.");

    std::vector<bool> incomingSeen(parameters.size(), false);

    for (int childIndex = 0; childIndex < incoming.getNumChildren(); ++childIndex)
    {
        const auto child = incoming.getChild(childIndex);

        if (! child.hasProperty("id"))
            return invalidPresetResult();

        const auto id = child.getProperty("id").toString();

        if (id.isEmpty() || id.length() > 128)
            return invalidPresetResult();

        if (extraStateIds.contains(id))
        {
            const auto valueText = child.getProperty("value").toString();
            if (! state.getChildWithProperty("id", id).isValid() && validateExtraState && validateExtraState(id, valueText))
            {
                juce::ValueTree extra("PARAM");
                extra.setProperty("id", id, nullptr);
                extra.setProperty("value", valueText, nullptr);
                state.appendChild(extra, nullptr);
            }
            continue;
        }

        const int parameterIndex = findParameter(id);

        if (parameterIndex < 0)
            continue;

        if (incomingSeen[(size_t) parameterIndex] || ! child.hasProperty("value"))
            return invalidPresetResult();

        incomingSeen[(size_t) parameterIndex] = true;
        const auto valueText = child.getProperty("value").toString();
        double value = 0.0;

        if (valueText.isEmpty() || valueText.length() > 64 || ! parseFiniteNumber(valueText, value))
            return invalidPresetResult();

        const auto& parameter = parameters[(size_t) parameterIndex];
        const auto& range = parameter.parameter->getNormalisableRange();
        const double minimum = std::min((double) range.start, (double) range.end);
        const double maximum = std::max((double) range.start, (double) range.end);

        if (value < -(double) std::numeric_limits<float>::max()
            || value > (double) std::numeric_limits<float>::max())
            return invalidPresetResult();

        if (! allowRangeMigration && ! isWithinParameterRange(value, range))
            return invalidPresetResult();

        auto destination = state.getChildWithProperty("id", parameter.id);

        if (! destination.isValid())
            return juce::Result::fail("Default preset state is unavailable.");

        const float migratedValue = (float) juce::jlimit(minimum, maximum, value);
        const float snappedValue = range.snapToLegalValue(migratedValue);

        if (! std::isfinite(snappedValue))
            return invalidPresetResult();

        destination.setProperty("value", snappedValue, nullptr);
    }

    seedSequencerParameters(state, [this, &incomingSeen] (const char* id)
    {
        const int index = findParameter(id);
        return index >= 0 && incomingSeen[(size_t) index];
    });
    return juce::Result::ok();
}

juce::ValueTree PresetManager::copyCurrentParameterStateLocked(uint64_t* capturedRevision,
                                                               bool* stableSnapshot,
                                                               std::vector<float>* capturedValues) const
{
    auto state = defaultState.createCopy();
    bool stable = false;
    uint64_t revisionAfter = stateRevision.load(std::memory_order_acquire);

    if (capturedValues != nullptr)
        capturedValues->resize(parameters.size());

    if (state.isValid())
    {
        for (int attempt = 0; attempt < 3; ++attempt)
        {
            const auto revisionBefore = stateRevision.load(std::memory_order_acquire);

            for (size_t index = 0; index < parameters.size(); ++index)
            {
                const auto& parameter = parameters[index];
                auto destination = state.getChildWithProperty("id", parameter.id);

                if (! destination.isValid() || parameter.value == nullptr)
                    return {};

                const float value = parameter.value->load(std::memory_order_acquire);
                destination.setProperty("value", value, nullptr);

                if (capturedValues != nullptr)
                    (*capturedValues)[index] = value;
            }

            revisionAfter = stateRevision.load(std::memory_order_acquire);
            stable = revisionBefore == revisionAfter;

            if (stable)
                break;
        }
    }

    if (capturedRevision != nullptr)
        *capturedRevision = stable
            ? revisionAfter
            : std::numeric_limits<uint64_t>::max();

    if (stableSnapshot != nullptr)
        *stableSnapshot = stable;

    return state;
}

juce::Result PresetManager::createPresetXml(const juce::String& uuid,
                                             const SaveRequest& request,
                                             juce::int64 modifiedMs,
                                             juce::String& xml,
                                             uint64_t& capturedRevision,
                                             std::vector<float>& capturedValues) const
{
    const auto& name = request.name;

    if (! isCanonicalUuid(uuid) || ! isValidName(name))
        return juce::Result::fail("Preset data is invalid.");

    juce::ValueTree state;

    {
        const juce::ScopedLock lock(stateReplacementLock);
        state = copyCurrentParameterStateLocked(&capturedRevision, nullptr, &capturedValues);
    }

    if (! state.isValid())
        return juce::Result::fail("Preset data is unavailable.");

    juce::XmlElement root(AppPaths::presetRootTag());
    root.setAttribute("productId", AppPaths::productId());
    root.setAttribute("formatVersion", formatVersion);
    root.setAttribute("uuid", uuid);
    root.setAttribute("name", name);

    if (request.category.isNotEmpty())    root.setAttribute("category", request.category);
    if (request.author.isNotEmpty())      root.setAttribute("author", request.author);
    if (request.description.isNotEmpty()) root.setAttribute("description", request.description);
    if (request.tags.size() > 0)          root.setAttribute("tags", request.tags.joinIntoString(","));
    if (modifiedMs > 0)                   root.setAttribute("modified", juce::String(modifiedMs));

    auto parameterContainer = std::make_unique<juce::XmlElement>(parameterContainerTag);

    for (const auto& parameter : parameters)
    {
        const auto stateParameter = state.getChildWithProperty("id", parameter.id);

        if (! stateParameter.isValid() || ! stateParameter.hasProperty("value"))
            return juce::Result::fail("Preset data is unavailable.");

        const float value = (float) stateParameter.getProperty("value");
        const auto& range = parameter.parameter->getNormalisableRange();
        const float minimum = std::min(range.start, range.end);
        const float maximum = std::max(range.start, range.end);

        if (! std::isfinite(value) || value < minimum || value > maximum)
            return juce::Result::fail("Preset data is invalid.");

        const float snappedValue = range.snapToLegalValue(value);

        if (! std::isfinite(snappedValue))
            return juce::Result::fail("Preset data is invalid.");

        auto element = std::make_unique<juce::XmlElement>(parameterTag);
        element->setAttribute("id", parameter.id);
        element->setAttribute("value", juce::String((double) snappedValue,
                                                     std::numeric_limits<float>::max_digits10));
        parameterContainer->addChildElement(element.release());
    }

    if (captureExtraState)
    {
        const auto extra = captureExtraState();
        for (const auto& id : extra.getAllKeys())
        {
            auto element = std::make_unique<juce::XmlElement>(parameterTag);
            element->setAttribute("id", id);
            element->setAttribute("value", extra[id]);
            parameterContainer->addChildElement(element.release());
        }
    }

    root.addChildElement(parameterContainer.release());
    xml = root.toString();

    if (xml.isEmpty() || xml.getNumBytesAsUTF8() > (size_t) maxPresetBytes)
        return juce::Result::fail("Preset data is too large.");

    return juce::Result::ok();
}

juce::Result PresetManager::ensureLibraryDirectory(const juce::File& directory) const
{
    JUCE_ASSERT_MESSAGE_THREAD

    if (directory != defaultDirectory())
        return libraryUnavailableResult();

    std::vector<juce::File> directories;

    if (! usesDirectoryOverride())
    {
        directories.push_back(AppPaths::baseDirectory());
        directories.push_back(AppPaths::productDirectory());
    }

    directories.push_back(directory);

    for (const auto& current : directories)
    {
        if (current.exists())
        {
            if (! current.isDirectory() || current.isSymbolicLink())
                return libraryUnavailableResult();
        }
        else if (! current.createDirectory())
        {
            return libraryUnavailableResult();
        }

        if (! current.isDirectory() || current.isSymbolicLink())
            return libraryUnavailableResult();
    }

    return juce::Result::ok();
}

bool PresetManager::hasSaveCapacity(const juce::File& directory) const
{
    JUCE_ASSERT_MESSAGE_THREAD

    int visited = 0;

    for (const auto& entry : juce::RangedDirectoryIterator(directory,
                                                            false,
                                                            "*.synthpreset",
                                                            juce::File::findFiles,
                                                            juce::File::FollowSymlinks::no))
    {
        juce::ignoreUnused(entry);

        if (++visited >= maxPresetFiles)
            return false;
    }

    return true;
}

bool PresetManager::isDirectPresetFile(const juce::File& file) const
{
    JUCE_ASSERT_MESSAGE_THREAD

    const auto directory = defaultDirectory();
    const auto companyDirectory = AppPaths::baseDirectory();
    const auto productDirectory = AppPaths::productDirectory();

    return file.getParentDirectory() == directory
        && file.getFileName().endsWith(presetExtension)
        && ! file.isSymbolicLink()
        && ! companyDirectory.isSymbolicLink()
        && ! productDirectory.isSymbolicLink()
        && ! directory.isSymbolicLink();
}

int PresetManager::findParameter(const juce::String& id) const noexcept
{
    for (int index = 0; index < (int) parameters.size(); ++index)
        if (parameters[(size_t) index].id == id)
            return index;

    return -1;
}

int PresetManager::findPreset(const juce::String& id) const noexcept
{
    for (int index = 0; index < (int) presets.size(); ++index)
        if (presets[(size_t) index].id == id)
            return index;

    return -1;
}

void PresetManager::replaceStateAndSelect(const juce::ValueTree& incomingState,
                                          int index,
                                          juce::String selectedId,
                                          bool newDirtyState,
                                          bool respectLocks)
{
    // Every preset / session load passes through here: old fixed Mod Env 1 / LFO depths become routes
    auto state = ModulationMatrix::withBuiltInModulationAsRoutes(incomingState);

    // The pattern sequencer has its own ON. Older states say "arp on" plus "sequencer mode" instead:
    // that becomes sequencer on, arp off, and the old mode flag is cleared so it is not read again.
    {
        const auto valueOf = [&state] (const char* id)
        {
            return (float) state.getChildWithProperty("id", id).getProperty("value", 0.0f);
        };
        if (valueOf("ARP_ENABLE") >= 0.5f && valueOf("ARPSEQ_ENABLE") >= 0.5f)
        {
            state = state.createCopy();
            const auto set = [&state] (const char* id, float value)
            {
                auto child = state.getChildWithProperty("id", id);
                if (! child.isValid())
                {
                    child = juce::ValueTree("PARAM");
                    child.setProperty("id", id, nullptr);
                    state.appendChild(child, nullptr);
                }
                child.setProperty("value", value, nullptr);
            };
            set("ARPSEQ_ON", 1.0f);
            set("ARP_ENABLE", 0.0f);
            set("ARPSEQ_ENABLE", 0.0f);
        }

        // States saved before stereo L/R trance gates carry only L steps; mirror them to R so mono gates stay centred
        if (state.getChildWithProperty("id", "GLITCH_TGATE_STEP_0").isValid()
            && ! state.getChildWithProperty("id", "GLITCH_TGATE_STEP_R_0").isValid())
        {
            state = state.createCopy();
            for (int step = 0; step < GlitchStepEngine::numSteps; ++step)
            {
                const auto srcId = "GLITCH_TGATE_STEP_" + juce::String(step);
                const auto dstId = "GLITCH_TGATE_STEP_R_" + juce::String(step);
                const float val = (float) state.getChildWithProperty("id", srcId).getProperty("value", 1.0f);
                juce::ValueTree child("PARAM");
                child.setProperty("id", dstId, nullptr);
                child.setProperty("value", val, nullptr);
                state.appendChild(child, nullptr);
            }
        }

        // States saved before V3.26 (dedicated FX-SEQ FXS_ parameter bank) shared Bank A (FX_) params
        // with FX-SEQ User FX rows; seed FXS_* from FX_* so legacy presets sound identical on load.
        if (! state.getChildWithProperty("id", "FXS_DIST_DRIVE").isValid())
        {
            state = state.createCopy();
            const int childCount = state.getNumChildren();
            for (int c = 0; c < childCount; ++c)
            {
                const auto src = state.getChild(c);
                const auto id = src.getProperty("id").toString();
                if (! id.startsWith("FX_") || id.startsWith("FX_SLOT_") || id.endsWith("_ENABLE"))
                    continue;
                juce::ValueTree copy("PARAM");
                copy.setProperty("id", "FXS_" + id.substring(3), nullptr);
                copy.setProperty("value", src.getProperty("value"), nullptr);
                state.appendChild(copy, nullptr);
            }
        }
    }

    if (selectedId.isEmpty() && juce::isPositiveAndBelow(index, (int) presets.size()))
        selectedId = presets[(size_t) index].id;

    bool selectionNeedsResolution = false;

    // What is not a parameter (the SEQ clip) goes to its owner below, not into the APVTS state
    const auto fullState = state.createCopy();
    for (int c = state.getNumChildren(); --c >= 0;)
        if (findParameter(state.getChild(c).getProperty("id").toString()) < 0)
            state.removeChild(c, nullptr);

    {
        const juce::ScopedLock lock(stateReplacementLock);
        const auto revisionBefore = stateRevision.load(std::memory_order_acquire);
        dirty = newDirtyState;
        const auto* previousReplacementSource = stateReplacementSource;
        stateReplacementSource = this;
        apvts.replaceState(state);
        stateReplacementSource = previousReplacementSource;
        stateReplaceCounter.fetch_add(1, std::memory_order_release);
        if (onStateReplaced)
            onStateReplaced(fullState, respectLocks && isSectionLocked(LockSection::arp));

        const auto revisionBeforeOwnChange =
            stateRevision.fetch_add(1, std::memory_order_acq_rel);

        if (revisionBeforeOwnChange != revisionBefore)
            dirty = true;

        cancelPendingUpdate();
        currentPresetIndex = index;
        selectedPresetId = std::move(selectedId);
        selectionNeedsResolution = index < 0 && selectedPresetId.isNotEmpty();

        if (! dirty.load() && selectedPresetId.isNotEmpty())
        {
            cleanParameterValues.resize(parameters.size());
            bool baselineIsValid = true;

            for (size_t parameterIndex = 0; parameterIndex < parameters.size(); ++parameterIndex)
            {
                const auto parameterState =
                    state.getChildWithProperty("id", parameters[parameterIndex].id);

                if (! parameterState.isValid() || ! parameterState.hasProperty("value"))
                {
                    baselineIsValid = false;
                    break;
                }

                cleanParameterValues[parameterIndex] = (float) parameterState.getProperty("value");
            }

            if (! baselineIsValid)
            {
                cleanParameterValues.clear();
                dirty = true;
            }
        }
        else
        {
            cleanParameterValues.clear();
        }
    }

    if (auto* messageManager = juce::MessageManager::getInstanceWithoutCreating())
    {
        if (selectionNeedsResolution)
            triggerAsyncUpdate();
        else if (messageManager->isThisTheMessageThread())
            sendChangeMessage();
        else
            triggerAsyncUpdate();
    }
}

bool PresetManager::isValidName(const juce::String& name) noexcept
{
    return isPrintableText(name, 64);
}

juce::String PresetManager::validateUserName(const juce::String& name)
{
    if (name.isEmpty())
        return "Enter a name.";

    if (name.length() > 64)
        return "The name is too long (64 characters at most).";

    if (name != name.trim())
        return "The name cannot start or end with a space.";

    if (name.containsAnyOf("/\\:"))
        return "The name cannot contain / \\ or :";

    if (name.containsOnly("."))
        return "The name cannot consist of dots only.";

    if (! isPrintableText(name, 64))
        return "The name contains characters that cannot be used.";

    return {};
}

juce::String PresetManager::cleanText(const juce::String& text, int maximumLength, bool allowNewlines)
{
    juce::String result;
    auto character = text.substring(0, maximumLength * 4).getCharPointer();

    while (! character.isEmpty() && result.length() < maximumLength)
    {
        auto codepoint = character.getAndAdvance();

        if (codepoint == '\t' || (codepoint == '\n' && ! allowNewlines))
            codepoint = ' ';
        else if (codepoint == '\r')
            continue;
        else if (codepoint < 0x20 && codepoint != '\n')
            continue;
        else if (codepoint >= 0x7f && codepoint <= 0x9f)
            continue;

        result += juce::String::charToString(codepoint);
    }

    return result.trim();
}

juce::StringArray PresetManager::cleanTags(const juce::StringArray& tags)
{
    juce::StringArray result;

    for (const auto& tag : tags)
    {
        const auto cleaned = cleanText(tag.replaceCharacter(',', ' '), 24, false);

        if (cleaned.isNotEmpty())
            result.addIfNotAlreadyThere(cleaned, true);

        if (result.size() >= maxTags)
            break;
    }

    return result;
}

juce::String PresetManager::factoryCategoryFor(const juce::String& id)
{
    if (id.startsWith("factory.drum."))     return "Drums";
    if (id.startsWith("factory.bass."))     return "Bass";
    if (id.startsWith("factory.seq."))      return "Sequence";
    if (id.startsWith("factory.meter."))    return "Odd Meter";
    if (id.startsWith("factory.micro."))    return "Microtonal";
    if (id.startsWith("factory.tivoli."))   return "Tivoli";
    if (id.startsWith("factory.piano."))    return "Piano";
    if (id.startsWith("factory.acid."))     return "Acid";
    if (id.startsWith("factory.lead."))     return "Lead";
    if (id.startsWith("factory.pad."))      return "Pad";
    if (id.startsWith("factory.pluck."))    return "Pluck";
    if (id.startsWith("factory.arp."))      return "Arp";
    if (id.startsWith("factory.general."))  return "Keys";
    if (id.startsWith("factory.glitch."))   return "FX";
    if (id.startsWith("factory.sample."))   return "FX";
    if (id.startsWith("factory.wt."))       return "FX";
    if (id.startsWith("factory.gigante."))  return "FX";
    if (id.contains("squelch") || id.contains("knorr") || id.contains("acid") || id.contains("wobble-resin"))
        return "Acid";
    if (id.contains("pad"))                 return "Pad";
    if (id.contains("pluck"))               return "Pluck";
    if (id.contains("lead"))                return "Lead";
    if (id.contains("arp"))                 return "Arp";
    if (id.contains("bass"))                return "Bass";
    return "FX";
}

bool PresetManager::isCanonicalUuid(const juce::String& text) noexcept
{
    if (text.length() != 36)
        return false;

    const juce::Uuid uuid(text);
    return ! uuid.isNull() && uuid.toDashedString() == text;
}

bool PresetManager::parseFiniteNumber(const juce::String& text, double& value) noexcept
{
    const auto* begin = text.toRawUTF8();
    const auto* end = begin + text.getNumBytesAsUTF8();
    return NumberText::read(begin, end, value);
}

bool PresetManager::containsDoctype(const juce::MemoryBlock& data) noexcept
{
    static constexpr char marker[] = "<!DOCTYPE";
    const auto* bytes = static_cast<const unsigned char*>(data.getData());
    constexpr size_t markerLength = sizeof(marker) - 1;

    if (data.getSize() < markerLength)
        return false;

    for (size_t offset = 0; offset + markerLength <= data.getSize(); ++offset)
    {
        bool matches = true;

        for (size_t index = 0; index < markerLength; ++index)
        {
            auto byte = bytes[offset + index];

            if (byte >= 'a' && byte <= 'z')
                byte = (unsigned char) (byte - 'a' + 'A');

            if (byte != (unsigned char) marker[index])
            {
                matches = false;
                break;
            }
        }

        if (matches)
            return true;
    }

    return false;
}
