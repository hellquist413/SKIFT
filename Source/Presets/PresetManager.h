#pragma once

#include <JuceHeader.h>
#include <atomic>
#include <map>
#include <cstdint>
#include <utility>
#include <vector>

class PresetManager final : public juce::ChangeBroadcaster,
                            private juce::AudioProcessorValueTreeState::Listener,
                            private juce::AsyncUpdater
{
public:
    enum class Origin
    {
        factory,
        user
    };

    struct Preset
    {
        juce::String id;
        juce::String name;
        Origin origin { Origin::user };
        // Optional metadata. Old preset files carry none: category is then empty ("Uncategorised").
        juce::String category;
        juce::String author;
        juce::String description;
        juce::StringArray tags;
        juce::int64 modifiedMs { 0 };   // milliseconds since the epoch, 0 = unknown
        bool favourite { false };
    };

    struct FactoryPreset
    {
        juce::String id;
        juce::String name;
        juce::ValueTree state;
        juce::String category;          // optional, derived from the id when empty
    };

    // Everything the save flow can set on a user preset.
    struct SaveRequest
    {
        juce::String name;
        juce::String category;
        juce::String author;
        juce::String description;
        juce::StringArray tags;
        bool replaceExisting { false }; // allow replacing a user preset of the same name
    };

    struct NameCheck
    {
        enum class Status { ok, replaceUser, factoryConflict, invalid };
        Status status { Status::invalid };
        juce::String message;           // why the name is rejected / what saving will do
        juce::String existingId;        // set for replaceUser / factoryConflict
    };

    static constexpr const char* uncategorisedName = "Uncategorised";

    explicit PresetManager(juce::AudioProcessorValueTreeState& state);
    ~PresetManager() override;

    juce::Result initialise(juce::ValueTree newDefaultState,
                            std::vector<FactoryPreset> newFactoryPresets);
    juce::Result refresh();
    juce::Result applyExternalState(const juce::ValueTree& state);
    juce::ValueTree copyStateWithMetadata() const;

    const std::vector<Preset>& getPresets() const noexcept { return presets; }
    int getCurrentPresetIndex() const noexcept { return currentPresetIndex.load(); }
    const Preset* getCurrentPreset() const noexcept;
    bool isDirty() const noexcept { return dirty.load(); }
    uint64_t getStateReplaceCounter() const noexcept { return stateReplaceCounter.load(std::memory_order_acquire); }

    enum class LockSection
    {
        glitchFx = 0,
        fxRack = 1,
        arp = 2,
        mod = 3
    };

    void setSectionLocked(LockSection section, bool locked) noexcept;
    bool isSectionLocked(LockSection section) const noexcept;
    bool isParameterLocked(const juce::String& parameterId) const noexcept;
    // Finer locks kept by the owner (the FX-Sequencer's row / tab / loop locks): true keeps that
    // parameter's live value when a preset loads, like a locked section. Set once, before presets load.
    std::function<bool(const juce::String& parameterId)> extraParameterLock;
    // Data kept beside the parameters (the SEQ clip), carried in presets and sessions as PARAM children whose
    // ids (extraStateIds) are not parameters; builds that do not know them skip them. Set once, before presets
    // load. validateExtraState decides whether a value read from a file or session is kept (an invalid one is
    // left out, never failing the rest); captureExtraState gives the current values for a save;
    // onStateReplaced gets every state just applied (keepLive: the ARP / SEQ section is locked, so what
    // plays now stays). notifyExtraStateEdited marks the preset as changed after an edit of that data.
    juce::StringArray extraStateIds;
    std::function<bool(const juce::String& id, const juce::String& value)> validateExtraState;
    std::function<juce::StringPairArray()> captureExtraState;
    std::function<void(const juce::ValueTree& state, bool keepLive)> onStateReplaced;
    void notifyExtraStateEdited();

    juce::Result loadPreset(int index);
    juce::Result loadPrevious();
    juce::Result loadNext();

    // Browser / save-panel API. All of these run on the message thread.
    NameCheck checkName(const juce::String& name, const juce::String& ignoreId = {}) const;
    juce::Result save(const SaveRequest& request);               // new preset, or replace a user preset of that name
    juce::Result overwritePreset(int index);                     // user presets: current sound over the file, metadata kept
    juce::Result renamePreset(int index, const juce::String& newName);
    juce::Result deletePreset(int index);                        // moves the file to the system trash
    juce::Result loadInit();                                     // default patch, honours the section locks
    juce::Result setFavourite(const juce::String& id, bool shouldBeFavourite);
    juce::File getPresetFile(int index) const;                   // empty for factory presets
    static juce::String displayCategory(const Preset& preset);

    // Test hook: use this folder instead of the per-user preset folder (and a ".trash" folder inside it
    // instead of the system trash). Pass an empty file to switch back. Call before refresh().
    static void setUserDirectoryOverride(const juce::File& directory);

    static juce::File defaultDirectory();

private:
    struct ParameterInfo
    {
        juce::String id;
        juce::RangedAudioParameter* parameter { nullptr };
        std::atomic<float>* value { nullptr };
    };

    struct ParsedPreset
    {
        juce::StringPairArray extra;   // values of extraStateIds the owner accepted
        juce::String uuid;
        juce::String name;
        juce::String category, author, description;
        juce::StringArray tags;
        juce::int64 modifiedMs { 0 };
        std::vector<std::pair<size_t, float>> values;
    };

    struct ScannedPreset
    {
        Preset preset;
        juce::File file;
    };

    struct CacheEntry
    {
        juce::int64 size { 0 };
        juce::int64 modifiedMs { 0 };
        bool valid { false };
        Preset preset;
    };

    class LibraryLock;

    void parameterChanged(const juce::String&, float) override;
    void handleAsyncUpdate() override;

    juce::Result parsePresetFile(const juce::File& file, ParsedPreset& parsed) const;
    juce::Result buildMergedState(const ParsedPreset& parsed, juce::ValueTree& state) const;
    juce::Result buildMergedState(const juce::ValueTree& incoming,
                                  juce::ValueTree& state,
                                  bool allowRangeMigration = false) const;
    juce::ValueTree copyCurrentParameterStateLocked(uint64_t* capturedRevision = nullptr,
                                                    bool* stableSnapshot = nullptr,
                                                    std::vector<float>* capturedValues = nullptr) const;
    juce::Result commitSave(const SaveRequest& request, const juce::String& targetId);
    juce::Result writePresetFile(const juce::File& target, const juce::String& xml, bool mustNotExist) const;
    juce::Result rewriteFile(const juce::File& file, const juce::String& newName) const;
    void loadFavouritesFile();
    juce::Result saveFavouritesFile() const;
    juce::File favouritesFile() const;
    static bool usesDirectoryOverride() noexcept;
    juce::Result createPresetXml(const juce::String& uuid,
                                 const SaveRequest& request,
                                 juce::int64 modifiedMs,
                                 juce::String& xml,
                                 uint64_t& capturedRevision,
                                 std::vector<float>& capturedValues) const;
    juce::Result ensureLibraryDirectory(const juce::File& directory) const;
    bool hasSaveCapacity(const juce::File& directory) const;
    bool isDirectPresetFile(const juce::File& file) const;
    int findParameter(const juce::String& id) const noexcept;
    int findPreset(const juce::String& id) const noexcept;
    void replaceStateAndSelect(const juce::ValueTree& state,
                               int index,
                               juce::String selectedId = {},
                               bool newDirtyState = false,
                               bool respectLocks = false);
    void preserveLockedParameters(juce::ValueTree& incomingState) const;

    static bool isValidName(const juce::String& name) noexcept;
    static juce::String validateUserName(const juce::String& name);
    static juce::String cleanText(const juce::String& text, int maximumLength, bool allowNewlines);
    static juce::StringArray cleanTags(const juce::StringArray& tags);
    static juce::String factoryCategoryFor(const juce::String& id);
    static bool isCanonicalUuid(const juce::String& text) noexcept;
    static bool parseFiniteNumber(const juce::String& text, double& value) noexcept;
    static bool containsDoctype(const juce::MemoryBlock& data) noexcept;

    juce::AudioProcessorValueTreeState& apvts;
    juce::ValueTree defaultState;
    std::vector<ParameterInfo> parameters;
    std::vector<Preset> factoryPresets;
    std::vector<juce::ValueTree> factoryStates;
    std::vector<Preset> presets;
    std::vector<juce::File> presetFiles;
    std::map<juce::String, CacheEntry> scanCache;
    juce::StringArray favouriteIds;
    std::atomic<int> currentPresetIndex { 0 };
    std::atomic<bool> dirty { false };
    std::atomic<uint64_t> stateRevision { 0 };
    std::atomic<uint64_t> stateReplaceCounter { 0 };
    std::atomic<bool> pendingLibraryResolution { false };
    std::atomic<bool> glitchFxLocked { false };
    std::atomic<bool> fxRackLocked { false };
    std::atomic<bool> arpLocked { false };
    std::atomic<bool> modLocked { false };
    juce::String selectedPresetId;
    std::vector<float> cleanParameterValues;
    mutable juce::CriticalSection stateReplacementLock;
    bool initialised { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PresetManager)
};
