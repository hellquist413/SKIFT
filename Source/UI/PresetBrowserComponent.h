#pragma once

#include <JuceHeader.h>
#include "../Presets/PresetManager.h"

// Overlay panel for browsing, loading and saving presets. The editor shows it over the body area and
// hides it from onClose. Everything (save form, replace / delete confirmation) happens inside the panel.
class PresetBrowserComponent final : public juce::Component,
                                     private juce::ChangeListener,
                                     private juce::Timer,
                                     private juce::TextEditor::Listener
{
public:
    enum class Mode
    {
        browse,
        saveForm,
        renameForm,
        confirmReplace,
        confirmDelete
    };

    explicit PresetBrowserComponent(PresetManager& manager);
    ~PresetBrowserComponent() override;

    std::function<void()> onClose;           // close button, Esc, double click, Enter
    std::function<void()> onPresetChanged;   // after the panel loaded, saved, renamed, deleted or initialised

    // Refreshes the library and resets the panel (also done whenever the panel becomes visible).
    void open();

    // Actions, also reachable from scripts and tests
    void openSaveAs();                       // the save form, for the header SAVE button
    void saveCurrent();                      // SAVE: overwrite a user preset, otherwise the save form
    void showRename();
    void showDelete();
    void initPatch();
    void revealSelected();
    void toggleFavourite(const juce::String& presetId);
    void setFormFields(const juce::String& name, const juce::String& category, const juce::String& author,
                       const juce::String& description, const juce::String& tags);
    void submitForm();                       // the form's primary button (SAVE / REPLACE / RENAME / DELETE)
    void cancelForm();
    void setSearchText(const juce::String& text);
    bool setSource(const juce::String& label);  // "All", "Factory", "User", "Favourites" or a category
    bool selectPreset(const juce::String& presetId, bool load);
    juce::StringArray getVisiblePresetIds() const;
    const juce::String& getMessage() const noexcept { return message; }

    void paint(juce::Graphics& g) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;
    void visibilityChanged() override;
    void applyTheme();

private:
    class FlatButton;
    class SearchField;
    class ListModel;

    struct SourceRow
    {
        enum class Kind { all, factory, user, favourites, header, category };
        Kind kind { Kind::all };
        juce::String label;
        int count { 0 };
    };

    void changeListenerCallback(juce::ChangeBroadcaster*) override;
    void timerCallback() override;
    void textEditorTextChanged(juce::TextEditor&) override;
    void textEditorReturnKeyPressed(juce::TextEditor&) override;
    void textEditorEscapeKeyPressed(juce::TextEditor&) override;

    void rebuildSources();
    void rebuildRows();
    void syncSelectionToList();
    void sourceRowSelected(int row);
    void presetRowSelected(int row);
    void presetRowDoubleClicked(int row);
    void paintSourceRow(juce::Graphics& g, int row, int width, int height, bool selected);
    void paintPresetRow(juce::Graphics& g, int row, int width, int height, bool selected);

    void setMode(Mode newMode);
    void updateModeVisibility();
    void updateNameStatus();
    void layoutRight();
    void paintDetails(juce::Graphics& g);
    void paintForm(juce::Graphics& g);
    void setMessage(const juce::String& text, bool isError);
    void notifyChanged();
    void closePanel();
    bool moveSelection(int delta);
    juce::String makeUniqueName(const juce::String& base) const;
    const PresetManager::Preset* findPreset(const juce::String& id, int* index = nullptr) const;
    const PresetManager::Preset* selectedPreset(int* index = nullptr) const;
    bool selectedIsCurrent() const;

    PresetManager& manager;

    std::vector<SourceRow> sources;
    int sourceIndex { 0 };
    std::vector<int> rows;                  // indices into manager.getPresets()
    std::vector<juce::String> rowIds;       // the ids those indices had when the rows were built
    juce::String selectedId;
    int suppressLoad { 0 };

    Mode mode { Mode::browse };
    juce::String message;
    bool messageIsError { false };
    juce::String formNote;
    juce::String lastAuthor;
    PresetManager::NameCheck nameCheck;

    // Layout
    juce::Rectangle<int> leftArea, middleArea, rightArea, footerArea;
    std::vector<std::pair<juce::String, juce::Rectangle<int>>> formLabels;
    juce::Rectangle<int> nameMessageArea, formNoteArea, detailsTextArea;

    std::unique_ptr<ListModel> sourceModel, presetModel;
    juce::ListBox sourceList, presetList;
    std::unique_ptr<SearchField> searchBox;
    std::unique_ptr<FlatButton> closeButton, saveButton, saveAsButton, renameButton, deleteButton,
                                revealButton, initButton, formOk, formCancel;
    juce::TextEditor nameEd, authorEd, tagsEd, descEd;
    juce::ComboBox categoryBox;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PresetBrowserComponent)
};
