#include "PresetBrowserComponent.h"
#include "Theme.h"

namespace
{
constexpr int headerHeight = 44;
constexpr int footerHeight = 28;
constexpr int rowHeight = 26;
constexpr int starColumnWidth = 34;

juce::Font uiFont(float size, bool bold = false)
{
    return bold ? juce::Font(juce::FontOptions(size).withStyle("Bold"))
                : juce::Font(juce::FontOptions(size));
}

void styleEditor(juce::TextEditor& editor, int maximumLength)
{
    const auto fieldBg = SynthUi::isLightTheme ? SynthUi::panel : SynthUi::displayBg;
    editor.setColour(juce::TextEditor::backgroundColourId, fieldBg);
    editor.setColour(juce::TextEditor::textColourId, SynthUi::text);
    editor.setColour(juce::TextEditor::outlineColourId, SynthUi::edge);
    editor.setColour(juce::TextEditor::focusedOutlineColourId, SynthUi::accent);
    editor.setColour(juce::TextEditor::highlightColourId, SynthUi::accent.withAlpha(0.35f));
    editor.setColour(juce::TextEditor::highlightedTextColourId, SynthUi::activeText);
    editor.setColour(juce::CaretComponent::caretColourId, SynthUi::accent);
    editor.applyColourToAllText(SynthUi::text, true);
    editor.setFont(uiFont(13.0f));
    editor.setInputRestrictions(maximumLength);
    editor.setIndents(7, 5);
    editor.setBorder(juce::BorderSize<int>(1));
}

juce::String formatDate(juce::int64 ms)
{
    return ms > 0 ? juce::Time(ms).formatted("%Y-%m-%d  %H:%M") : juce::String("Unknown");
}
}

//==============================================================================
class PresetBrowserComponent::FlatButton final : public juce::Button
{
public:
    enum class Tone { normal, accent, danger };

    explicit FlatButton(const juce::String& text, Tone newTone = Tone::normal)
        : juce::Button(text), tone(newTone)
    {
        setWantsKeyboardFocus(false);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
    }

    void paintButton(juce::Graphics& g, bool over, bool down) override
    {
        const auto bounds = getLocalBounds().toFloat().reduced(0.5f);
        const bool on = isEnabled();
        const auto line = tone == Tone::accent ? SynthUi::accent
                        : tone == Tone::danger ? SynthUi::coral
                                               : SynthUi::edgeBright;
        const auto fill = down ? SynthUi::controlPressed : over && on ? SynthUi::controlHover : SynthUi::control;

        g.setColour(fill.withAlpha(on ? 1.0f : 0.45f));
        g.fillRect(bounds);
        g.setColour(line.withAlpha(on ? (tone == Tone::normal ? 0.55f : 0.85f) : 0.25f));
        g.drawRect(bounds, 1.0f);

        g.setColour(! on ? SynthUi::textDim
                         : tone == Tone::normal ? SynthUi::text
                                                : (SynthUi::isLightTheme ? line.darker(0.35f) : line.brighter(0.25f)));
        g.setFont(uiFont(11.0f, true).withExtraKerningFactor(0.08f));
        g.drawText(getButtonText(), getLocalBounds().reduced(4, 0), juce::Justification::centred, true);
    }

    void setTone(Tone newTone)
    {
        if (tone != newTone)
        {
            tone = newTone;
            repaint();
        }
    }

private:
    Tone tone;
};

//==============================================================================
// A search field that hands Up / Down to the list so the arrow keys browse while the caret stays here.
class PresetBrowserComponent::SearchField final : public juce::TextEditor
{
public:
    std::function<bool(int)> onVerticalKey;

    bool keyPressed(const juce::KeyPress& key) override
    {
        if (onVerticalKey != nullptr)
        {
            if (key == juce::KeyPress::upKey && onVerticalKey(-1))   return true;
            if (key == juce::KeyPress::downKey && onVerticalKey(1))  return true;
        }

        return juce::TextEditor::keyPressed(key);
    }
};

//==============================================================================
class PresetBrowserComponent::ListModel final : public juce::ListBoxModel
{
public:
    ListModel(PresetBrowserComponent& ownerToUse, bool isSourceList)
        : owner(ownerToUse), sourceList(isSourceList) {}

    int getNumRows() override
    {
        return sourceList ? (int) owner.sources.size() : (int) owner.rows.size();
    }

    void paintListBoxItem(int row, juce::Graphics& g, int width, int height, bool selected) override
    {
        if (sourceList)
            owner.paintSourceRow(g, row, width, height, selected);
        else
            owner.paintPresetRow(g, row, width, height, selected);
    }

    void selectedRowsChanged(int lastRowSelected) override
    {
        if (sourceList)
            owner.sourceRowSelected(lastRowSelected);
        else
            owner.presetRowSelected(lastRowSelected);
    }

    void listBoxItemDoubleClicked(int row, const juce::MouseEvent& e) override
    {
        if (! sourceList && e.x >= starColumnWidth)
            owner.presetRowDoubleClicked(row);
    }

    void returnKeyPressed(int row) override
    {
        if (! sourceList)
            owner.presetRowDoubleClicked(row);
    }

    juce::String getNameForRow(int row) override
    {
        if (sourceList)
            return juce::isPositiveAndBelow(row, (int) owner.sources.size())
                ? owner.sources[(size_t) row].label : juce::String();

        const auto& presets = owner.manager.getPresets();
        return juce::isPositiveAndBelow(row, (int) owner.rows.size())
                && juce::isPositiveAndBelow(owner.rows[(size_t) row], (int) presets.size())
            ? presets[(size_t) owner.rows[(size_t) row]].name : juce::String();
    }

    juce::String getTooltipForRow(int row) override
    {
        const auto name = getNameForRow(row);
        if (name.isEmpty())
            return {};
        if (sourceList)
        {
            if (owner.sources[(size_t) row].kind == SourceRow::Kind::header)
                return {};
            return name + "  //  Show presets in this group.";
        }
        if (owner.presetList.getMouseXYRelative().x < starColumnWidth)
            return name + "  //  Click the star to toggle this preset in Favourites.";
        return name + "  //  Click to load. Double-click to load and close the browser.";
    }

private:
    PresetBrowserComponent& owner;
    bool sourceList;
};

//==============================================================================
PresetBrowserComponent::PresetBrowserComponent(PresetManager& managerToUse)
    : manager(managerToUse),
      sourceModel(std::make_unique<ListModel>(*this, true)),
      presetModel(std::make_unique<ListModel>(*this, false)),
      sourceList("Preset sources", sourceModel.get()),
      presetList("Presets", presetModel.get())
{
    setOpaque(false);
    setWantsKeyboardFocus(true);
    setTitle("Preset browser");

    for (auto* list : { &sourceList, &presetList })
    {
        list->setRowHeight(rowHeight);
        list->setColour(juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
        list->setColour(juce::ListBox::outlineColourId, juce::Colours::transparentBlack);
        list->getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, SynthUi::edgeBright);
        list->getVerticalScrollBar().setAutoHide(true);
        addAndMakeVisible(*list);
    }

    sourceList.setTitle("Preset sources");
    presetList.setTitle("Presets");
    presetList.setMultipleSelectionEnabled(false);
    sourceList.setMultipleSelectionEnabled(false);

    searchBox = std::make_unique<SearchField>();
    styleEditor(*searchBox, 64);
    searchBox->setTextToShowWhenEmpty("Search name, tag, author...", SynthUi::textDim);
    searchBox->setTitle("Search presets");
    searchBox->setDescription("Search by name, tag or author. Use the arrow keys to browse matches.");
    searchBox->addListener(this);
    searchBox->onVerticalKey = [this] (int delta) { return moveSelection(delta); };
    addAndMakeVisible(*searchBox);

    const auto makeButton = [this] (std::unique_ptr<FlatButton>& button, const juce::String& text,
                                    FlatButton::Tone tone = FlatButton::Tone::normal)
    {
        button = std::make_unique<FlatButton>(text, tone);
        button->setTitle(text);
        addAndMakeVisible(*button);
    };

    makeButton(closeButton, "X");
    makeButton(saveButton, "SAVE", FlatButton::Tone::accent);
    makeButton(saveAsButton, "SAVE AS...");
    makeButton(renameButton, "RENAME");
    makeButton(deleteButton, "DELETE", FlatButton::Tone::danger);
    makeButton(revealButton, "REVEAL IN FINDER");
    makeButton(initButton, "INIT");
    makeButton(formOk, "SAVE", FlatButton::Tone::accent);
    makeButton(formCancel, "CANCEL");

    closeButton->setTitle("Close preset browser");
    closeButton->setTooltip("Close the preset browser.");
    saveButton->setTooltip("Save changes to the current user preset, or open Save As.");
    saveAsButton->setTooltip("Save this patch as a named user preset.");
    renameButton->setTooltip("Rename the selected user preset.");
    deleteButton->setTooltip("Delete the selected user preset after confirmation.");
    revealButton->setTooltip("Show the selected preset file in its folder.");
    initButton->setTooltip("Load the synth's default patch.");
    formOk->setTooltip("Confirm and apply the current preset action.");
    formCancel->setTooltip("Cancel and return to the preset list.");
    closeButton->onClick = [this] { closePanel(); };
    saveButton->onClick = [this] { saveCurrent(); };
    saveAsButton->onClick = [this] { openSaveAs(); };
    renameButton->onClick = [this] { showRename(); };
    deleteButton->onClick = [this] { showDelete(); };
    revealButton->onClick = [this] { revealSelected(); };
    initButton->onClick = [this] { initPatch(); };
    formOk->onClick = [this] { submitForm(); };
    formCancel->onClick = [this] { cancelForm(); };

    styleEditor(nameEd, 64);
    styleEditor(authorEd, 64);
    styleEditor(tagsEd, 160);
    styleEditor(descEd, 1000);
    descEd.setMultiLine(true, true);
    descEd.setReturnKeyStartsNewLine(true);
    descEd.setScrollbarsShown(true);
    nameEd.setTitle("Preset name");
    nameEd.setTooltip("Enter a name for the preset.");
    authorEd.setTitle("Author");
    authorEd.setTooltip("Enter an optional author name for the preset.");
    tagsEd.setTitle("Tags, separated by commas");
    tagsEd.setTooltip("Enter comma-separated search tags for the preset.");
    descEd.setTitle("Description");
    descEd.setTooltip("Enter optional patch notes or playing tips.");
    tagsEd.setTextToShowWhenEmpty("e.g. bass, dark, analog", SynthUi::textDim);
    authorEd.setTextToShowWhenEmpty("optional", SynthUi::textDim);
    descEd.setTextToShowWhenEmpty("optional notes", SynthUi::textDim);

    for (auto* editor : { &nameEd, &authorEd, &tagsEd, &descEd })
    {
        editor->addListener(this);
        addChildComponent(*editor);
    }

    categoryBox.setEditableText(false);
    categoryBox.setTitle("Category");
    categoryBox.setTooltip("Choose a category for this preset (defaults to User).");
    categoryBox.setTextWhenNothingSelected("User");
    addChildComponent(categoryBox);

    applyTheme();

    manager.addChangeListener(this);
    rebuildSources();
    rebuildRows();
    updateModeVisibility();
}

PresetBrowserComponent::~PresetBrowserComponent()
{
    manager.removeChangeListener(this);
    stopTimer();
}

void PresetBrowserComponent::applyTheme()
{
    for (auto* list : { &sourceList, &presetList })
        list->getVerticalScrollBar().setColour(juce::ScrollBar::thumbColourId, SynthUi::edgeBright);

    if (searchBox != nullptr)
    {
        styleEditor(*searchBox, 64);
        searchBox->setTextToShowWhenEmpty("Search name, tag, author...", SynthUi::textDim);
    }

    styleEditor(nameEd, 64);
    styleEditor(authorEd, 64);
    styleEditor(tagsEd, 160);
    styleEditor(descEd, 1000);
    tagsEd.setTextToShowWhenEmpty("e.g. bass, dark, analog", SynthUi::textDim);
    authorEd.setTextToShowWhenEmpty("optional", SynthUi::textDim);
    descEd.setTextToShowWhenEmpty("optional notes", SynthUi::textDim);

    categoryBox.setColour(juce::ComboBox::backgroundColourId, SynthUi::isLightTheme ? SynthUi::panel : SynthUi::displayBg);
    categoryBox.setColour(juce::ComboBox::textColourId, SynthUi::text);
    categoryBox.setColour(juce::ComboBox::outlineColourId, SynthUi::edge);
    categoryBox.setColour(juce::ComboBox::arrowColourId, SynthUi::textMuted);
    categoryBox.setColour(juce::ComboBox::focusedOutlineColourId, SynthUi::accent);

    repaint();
}

//==============================================================================
void PresetBrowserComponent::open()
{
    if (const auto result = manager.refresh(); result.failed())
    {
        if (manager.getPresets().size() > 0)
            setMessage("User preset folder unavailable (factory presets active).", false);
        else
            setMessage(result.getErrorMessage(), true);
    }
    else
    {
        setMessage({}, false);
    }

    searchBox->setText({}, juce::dontSendNotification);
    sourceIndex = 0;

    if (const auto* current = manager.getCurrentPreset())
        selectedId = current->id;
    else
        selectedId.clear();

    setMode(Mode::browse);
    rebuildSources();
    rebuildRows();
    repaint();

    juce::Component::SafePointer<PresetBrowserComponent> safe(this);
    juce::MessageManager::callAsync([safe]
    {
        if (safe != nullptr && safe->isShowing() && safe->mode == Mode::browse)
            safe->searchBox->grabKeyboardFocus();
    });
}

void PresetBrowserComponent::visibilityChanged()
{
    if (isVisible())
        open();
}

void PresetBrowserComponent::closePanel()
{
    if (onClose != nullptr)
        onClose();
}

void PresetBrowserComponent::notifyChanged()
{
    if (onPresetChanged != nullptr)
        onPresetChanged();
}

void PresetBrowserComponent::setMessage(const juce::String& text, bool isError)
{
    message = text;
    messageIsError = isError;
    stopTimer();

    if (text.isNotEmpty())
        startTimer(5000);

    repaint(footerArea);
}

void PresetBrowserComponent::timerCallback()
{
    stopTimer();
    message.clear();
    repaint(footerArea);
}

void PresetBrowserComponent::changeListenerCallback(juce::ChangeBroadcaster*)
{
    // The manager changed (a load from the header, a save, a refresh): follow the loaded preset
    if (mode == Mode::browse)
    {
        if (const auto* current = manager.getCurrentPreset())
            selectedId = current->id;
        else if (findPreset(selectedId) == nullptr)
            selectedId.clear();
    }
    else if (findPreset(selectedId) == nullptr)
    {
        selectedId.clear();
        setMode(Mode::browse);
    }

    rebuildSources();
    rebuildRows();
    layoutRight();
    repaint();
}

//==============================================================================
const PresetManager::Preset* PresetBrowserComponent::findPreset(const juce::String& id, int* index) const
{
    const auto& presets = manager.getPresets();

    if (id.isNotEmpty())
        for (size_t i = 0; i < presets.size(); ++i)
            if (presets[i].id == id)
            {
                if (index != nullptr)
                    *index = (int) i;

                return &presets[i];
            }

    if (index != nullptr)
        *index = -1;

    return nullptr;
}

const PresetManager::Preset* PresetBrowserComponent::selectedPreset(int* index) const
{
    return findPreset(selectedId, index);
}

bool PresetBrowserComponent::selectedIsCurrent() const
{
    int index = -1;
    return selectedPreset(&index) != nullptr && index == manager.getCurrentPresetIndex();
}

void PresetBrowserComponent::rebuildSources()
{
    const auto& presets = manager.getPresets();
    int factoryCount = 0, userCount = 0, favouriteCount = 0;
    std::map<juce::String, int> categoryCounts;

    for (const auto& preset : presets)
    {
        (preset.origin == PresetManager::Origin::factory ? factoryCount : userCount)++;

        if (preset.favourite)
            ++favouriteCount;

        ++categoryCounts[PresetManager::displayCategory(preset)];
    }

    const auto previous = sourceIndex >= 0 && sourceIndex < (int) sources.size()
        ? sources[(size_t) sourceIndex] : SourceRow();

    sources.clear();
    sources.push_back({ SourceRow::Kind::all, "All", (int) presets.size() });
    sources.push_back({ SourceRow::Kind::factory, "Factory", factoryCount });
    sources.push_back({ SourceRow::Kind::user, "User", userCount });
    sources.push_back({ SourceRow::Kind::favourites, "Favourites", favouriteCount });
    sources.push_back({ SourceRow::Kind::header, "CATEGORIES", 0 });

    std::vector<std::pair<juce::String, int>> sorted(categoryCounts.begin(), categoryCounts.end());
    std::sort(sorted.begin(), sorted.end(), [] (const auto& a, const auto& b)
    {
        return a.first.compareNatural(b.first) < 0;
    });

    for (const auto& [name, count] : sorted)
        sources.push_back({ SourceRow::Kind::category, name, count });

    sourceIndex = 0;

    for (int i = 0; i < (int) sources.size(); ++i)
        if (sources[(size_t) i].kind == previous.kind
            && (previous.kind != SourceRow::Kind::category || sources[(size_t) i].label == previous.label))
        {
            sourceIndex = i;
            break;
        }

    sourceList.updateContent();
    ++suppressLoad;
    sourceList.selectRow(sourceIndex, true, true);
    --suppressLoad;
}

void PresetBrowserComponent::rebuildRows()
{
    const auto& presets = manager.getPresets();
    const auto& source = sources[(size_t) juce::jlimit(0, (int) sources.size() - 1, sourceIndex)];
    const auto tokens = juce::StringArray::fromTokens(searchBox->getText().trim().toLowerCase(), " ", "");

    rows.clear();

    for (int i = 0; i < (int) presets.size(); ++i)
    {
        const auto& preset = presets[(size_t) i];
        bool inSource = true;

        switch (source.kind)
        {
        case SourceRow::Kind::factory:    inSource = preset.origin == PresetManager::Origin::factory; break;
        case SourceRow::Kind::user:       inSource = preset.origin == PresetManager::Origin::user; break;
        case SourceRow::Kind::favourites: inSource = preset.favourite; break;
        case SourceRow::Kind::category:   inSource = PresetManager::displayCategory(preset) == source.label; break;
        default: break;
        }

        if (! inSource)
            continue;

        if (tokens.size() > 0)
        {
            const auto haystack = (preset.name + " " + preset.tags.joinIntoString(" ") + " " + preset.author
                                   + " " + PresetManager::displayCategory(preset)).toLowerCase();
            bool all = true;

            for (const auto& token : tokens)
                if (! haystack.contains(token))
                {
                    all = false;
                    break;
                }

            if (! all)
                continue;
        }

        rows.push_back(i);
    }

    std::stable_sort(rows.begin(), rows.end(), [&presets] (int a, int b)
    {
        const auto catA = PresetManager::displayCategory(presets[(size_t) a]);
        const auto catB = PresetManager::displayCategory(presets[(size_t) b]);
        const int byCat = catA.compareNatural(catB);
        if (byCat != 0)
            return byCat < 0;
        return presets[(size_t) a].name.compareNatural(presets[(size_t) b].name) < 0;
    });

    rowIds.clear();

    for (const int index : rows)
        rowIds.push_back(presets[(size_t) index].id);

    presetList.updateContent();
    syncSelectionToList();

    if (std::find(rowIds.begin(), rowIds.end(), selectedId) == rowIds.end())
        presetList.setVerticalPosition(0.0);

    presetList.repaint();
    repaint(middleArea);
}

void PresetBrowserComponent::syncSelectionToList()
{
    int row = -1;

    for (int i = 0; i < (int) rowIds.size(); ++i)
        if (rowIds[(size_t) i] == selectedId)
        {
            row = i;
            break;
        }

    ++suppressLoad;

    if (row >= 0)
        presetList.selectRow(row, false, true);
    else
        presetList.deselectAllRows();

    --suppressLoad;
}

juce::StringArray PresetBrowserComponent::getVisiblePresetIds() const
{
    juce::StringArray ids;

    for (const auto& id : rowIds)
        ids.add(id);

    return ids;
}

void PresetBrowserComponent::setSearchText(const juce::String& text)
{
    searchBox->setText(text, juce::dontSendNotification);
    rebuildRows();
}

bool PresetBrowserComponent::setSource(const juce::String& label)
{
    for (int i = 0; i < (int) sources.size(); ++i)
        if (sources[(size_t) i].kind != SourceRow::Kind::header && sources[(size_t) i].label == label)
        {
            sourceRowSelected(i);
            return true;
        }

    return false;
}

void PresetBrowserComponent::sourceRowSelected(int row)
{
    if (suppressLoad > 0)
        return;

    if (! juce::isPositiveAndBelow(row, (int) sources.size())
        || sources[(size_t) row].kind == SourceRow::Kind::header)
    {
        ++suppressLoad;
        sourceList.selectRow(sourceIndex, true, true);
        --suppressLoad;
        return;
    }

    sourceIndex = row;
    ++suppressLoad;
    sourceList.selectRow(row, true, true);
    --suppressLoad;
    rebuildRows();
}

bool PresetBrowserComponent::selectPreset(const juce::String& presetId, bool load)
{
    int index = -1;

    if (findPreset(presetId, &index) == nullptr)
        return false;

    if (load)
    {
        if (const auto result = manager.loadPreset(index); result.failed())
        {
            setMessage(result.getErrorMessage(), true);
            return false;
        }

        notifyChanged();
    }

    selectedId = presetId;
    setMode(Mode::browse);
    syncSelectionToList();
    layoutRight();
    repaint();
    return true;
}

void PresetBrowserComponent::presetRowSelected(int row)
{
    if (suppressLoad > 0 || ! juce::isPositiveAndBelow(row, (int) rowIds.size()))
        return;

    // A press on the star column toggles the favourite and leaves the selection alone
    auto mouse = juce::Desktop::getInstance().getMainMouseSource();

    if (mouse.isDragging())
    {
        const auto local = presetList.getLocalPoint(nullptr, mouse.getLastMouseDownPosition()).roundToInt();

        if (presetList.getLocalBounds().contains(local) && local.x < starColumnWidth)
        {
            const auto id = rowIds[(size_t) row];
            syncSelectionToList();
            toggleFavourite(id);
            return;
        }
    }

    const auto id = rowIds[(size_t) row];

    if (id == selectedId && mode == Mode::browse)
        return;

    int index = -1;

    if (findPreset(id, &index) == nullptr)
        return;

    if (index != manager.getCurrentPresetIndex())
    {
        if (const auto result = manager.loadPreset(index); result.failed())
        {
            setMessage(result.getErrorMessage(), true);
            syncSelectionToList();
            return;
        }

        setMessage({}, false);
        notifyChanged();
    }

    selectedId = id;
    setMode(Mode::browse);
    layoutRight();
    repaint();
}

void PresetBrowserComponent::presetRowDoubleClicked(int row)
{
    if (! juce::isPositiveAndBelow(row, (int) rowIds.size()))
        return;

    if (selectedId != rowIds[(size_t) row] || ! selectedIsCurrent())
        if (! selectPreset(rowIds[(size_t) row], true))
            return;

    closePanel();
}

bool PresetBrowserComponent::moveSelection(int delta)
{
    if (rowIds.empty())
        return false;

    int row = presetList.getSelectedRow();
    row = row < 0 ? (delta > 0 ? 0 : (int) rowIds.size() - 1)
                  : juce::jlimit(0, (int) rowIds.size() - 1, row + delta);

    presetList.selectRow(row, false, true);   // loads through presetRowSelected
    return true;
}

void PresetBrowserComponent::toggleFavourite(const juce::String& presetId)
{
    int index = -1;
    const auto* preset = findPreset(presetId, &index);

    if (preset == nullptr)
        return;

    const bool becomesFavourite = ! preset->favourite;

    if (const auto result = manager.setFavourite(presetId, becomesFavourite); result.failed())
        setMessage(result.getErrorMessage(), true);
}

//==============================================================================
void PresetBrowserComponent::setMode(Mode newMode)
{
    mode = newMode;
    updateModeVisibility();
    layoutRight();
    repaint();
}

void PresetBrowserComponent::updateModeVisibility()
{
    const bool browsing = mode == Mode::browse;
    const bool saving = mode == Mode::saveForm;
    const bool renaming = mode == Mode::renameForm;
    const bool confirming = mode == Mode::confirmReplace || mode == Mode::confirmDelete;

    for (auto* button : { saveButton.get(), saveAsButton.get(), renameButton.get(), deleteButton.get(),
                          revealButton.get(), initButton.get() })
    {
        button->setVisible(browsing);
    }

    nameEd.setVisible(saving || renaming);
    categoryBox.setVisible(saving);
    authorEd.setVisible(saving);
    tagsEd.setVisible(saving);
    descEd.setVisible(saving);
    formOk->setVisible(! browsing);
    formCancel->setVisible(! browsing);

    const auto* selected = selectedPreset();
    const bool isUser = selected != nullptr && selected->origin == PresetManager::Origin::user;
    saveButton->setEnabled(true);
    renameButton->setEnabled(isUser);
    deleteButton->setEnabled(isUser);
    revealButton->setEnabled(isUser);

    switch (mode)
    {
    case Mode::saveForm:
        formOk->setButtonText("SAVE");
        formCancel->setButtonText("CANCEL");
        formOk->setTooltip("Save this preset with the entered details.");
        formCancel->setTooltip("Discard changes and return to the preset list.");
        break;
    case Mode::renameForm:
        formOk->setButtonText("RENAME");
        formCancel->setButtonText("CANCEL");
        formOk->setTooltip("Apply the new preset name and details.");
        formCancel->setTooltip("Cancel renaming and return to the preset list.");
        break;
    case Mode::confirmReplace:
        formOk->setButtonText("REPLACE");
        formCancel->setButtonText("BACK");
        formOk->setTooltip("Overwrite the existing user preset.");
        formCancel->setTooltip("Go back to edit the preset name.");
        break;
    case Mode::confirmDelete:
        formOk->setButtonText("DELETE");
        formCancel->setButtonText("CANCEL");
        formOk->setTooltip("Permanently delete the selected user preset.");
        formCancel->setTooltip("Keep the preset and return to the list.");
        break;
    default: break;
    }
    formOk->setTitle(formOk->getButtonText());
    formCancel->setTitle(formCancel->getButtonText());

    formOk->setTone(mode == Mode::confirmDelete ? FlatButton::Tone::danger : FlatButton::Tone::accent);

    juce::ignoreUnused(confirming);
}

void PresetBrowserComponent::updateNameStatus()
{
    if (mode != Mode::saveForm && mode != Mode::renameForm)
        return;

    nameCheck = manager.checkName(nameEd.getText(), mode == Mode::renameForm ? selectedId : juce::String());

    if (mode == Mode::renameForm && nameCheck.status == PresetManager::NameCheck::Status::replaceUser)
        nameCheck.status = PresetManager::NameCheck::Status::invalid;   // a rename never replaces another preset

    const bool allowed = nameCheck.status == PresetManager::NameCheck::Status::ok
                      || (mode == Mode::saveForm && nameCheck.status == PresetManager::NameCheck::Status::replaceUser);
    formOk->setEnabled(allowed);
    repaint(nameMessageArea.expanded(4));
}

juce::String PresetBrowserComponent::makeUniqueName(const juce::String& requested) const
{
    const auto base = requested.trim().substring(0, 56);

    if (manager.checkName(base).status == PresetManager::NameCheck::Status::ok)
        return base;

    for (int n = 2; n < 1000; ++n)
    {
        const auto candidate = base + " " + juce::String(n);

        if (manager.checkName(candidate).status == PresetManager::NameCheck::Status::ok)
            return candidate;
    }

    return base;
}

void PresetBrowserComponent::textEditorTextChanged(juce::TextEditor& editor)
{
    if (&editor == searchBox.get())
        rebuildRows();
    else if (&editor == &nameEd)
        updateNameStatus();
}

void PresetBrowserComponent::textEditorReturnKeyPressed(juce::TextEditor& editor)
{
    if (&editor == searchBox.get())
    {
        if (rowIds.empty())
            return;

        const int row = presetList.getSelectedRow() >= 0 ? presetList.getSelectedRow() : 0;
        presetRowDoubleClicked(row);
    }
    else if (&editor == &nameEd && formOk->isEnabled())
    {
        submitForm();
    }
}

void PresetBrowserComponent::textEditorEscapeKeyPressed(juce::TextEditor& editor)
{
    if (&editor == searchBox.get() && searchBox->getText().isNotEmpty())
        setSearchText({});
    else if (mode != Mode::browse)
        cancelForm();
    else
        closePanel();
}

bool PresetBrowserComponent::keyPressed(const juce::KeyPress& key)
{
    if (key == juce::KeyPress::escapeKey)
    {
        if (mode != Mode::browse)
            cancelForm();
        else if (searchBox->getText().isNotEmpty())
            setSearchText({});
        else
            closePanel();

        return true;
    }

    if (mode == Mode::browse && key.getTextCharacter() >= 32 && ! key.getModifiers().isCommandDown()
        && ! key.getModifiers().isCtrlDown())
    {
        // Typing anywhere in the panel starts a search
        searchBox->grabKeyboardFocus();
        return false;
    }

    return false;
}

//==============================================================================
void PresetBrowserComponent::openSaveAs()
{
    int index = -1;
    const auto* selected = selectedPreset(&index);
    juce::ignoreUnused(index);

    formNote = selected != nullptr && selected->origin == PresetManager::Origin::factory
        ? "Factory presets are read-only. This saves a copy as a user preset."
        : juce::String();

    nameEd.setText(makeUniqueName(selected != nullptr ? selected->name + " copy" : juce::String("New Preset")),
                   juce::dontSendNotification);

    categoryBox.clear(juce::dontSendNotification);
    static const juce::StringArray kStandardCategories {
        "User", "Bass", "Lead", "Pad", "Keys", "Piano", "Pluck", "Arp",
        "Sequence", "Odd Meter", "Microtonal", "Tivoli", "Acid", "Drums", "FX", "Glitch", "Drone", "Sub"
    };
    juce::StringArray categoryChoices = kStandardCategories;
    for (const auto& preset : manager.getPresets())
        if (preset.origin == PresetManager::Origin::user && preset.category.isNotEmpty()
            && preset.category != PresetManager::uncategorisedName)
            categoryChoices.addIfNotAlreadyThere(preset.category, true);

    for (int i = 0; i < categoryChoices.size(); ++i)
        categoryBox.addItem(categoryChoices[i], i + 1);

    // Default to "User" when saving a new copy (keep existing category only when re-saving a user preset)
    juce::String defaultCat("User");
    if (selected != nullptr && selected->origin == PresetManager::Origin::user && selected->category.isNotEmpty())
        defaultCat = selected->category;
    const int catIdx = categoryChoices.indexOf(defaultCat, true);
    categoryBox.setSelectedId(catIdx >= 0 ? catIdx + 1 : 1, juce::dontSendNotification);
    authorEd.setText(selected != nullptr && selected->author.isNotEmpty() ? selected->author : lastAuthor,
                     juce::dontSendNotification);
    tagsEd.setText(selected != nullptr ? selected->tags.joinIntoString(", ") : juce::String(),
                   juce::dontSendNotification);
    descEd.setText(selected != nullptr ? selected->description : juce::String(), juce::dontSendNotification);

    setMode(Mode::saveForm);
    updateNameStatus();
    nameEd.grabKeyboardFocus();
    nameEd.selectAll();
}

void PresetBrowserComponent::saveCurrent()
{
    int index = -1;
    const auto* selected = selectedPreset(&index);

    if (selected != nullptr && selected->origin == PresetManager::Origin::user && selectedIsCurrent())
    {
        const auto name = selected->name;
        const auto result = manager.overwritePreset(index);

        if (result.failed())
        {
            setMessage(result.getErrorMessage(), true);
            return;
        }

        if (const auto* now = manager.getCurrentPreset())
            selectedId = now->id;

        setMessage("Saved \"" + name + "\"", false);
        notifyChanged();
        rebuildRows();
        layoutRight();
        repaint();
        return;
    }

    openSaveAs();
}

void PresetBrowserComponent::showRename()
{
    const auto* selected = selectedPreset();

    if (selected == nullptr || selected->origin != PresetManager::Origin::user)
        return;

    formNote = {};
    nameEd.setText(selected->name, juce::dontSendNotification);
    setMode(Mode::renameForm);
    updateNameStatus();
    nameEd.grabKeyboardFocus();
    nameEd.selectAll();
}

void PresetBrowserComponent::showDelete()
{
    const auto* selected = selectedPreset();

    if (selected == nullptr || selected->origin != PresetManager::Origin::user)
        return;

    setMode(Mode::confirmDelete);
}

void PresetBrowserComponent::setFormFields(const juce::String& name, const juce::String& category,
                                           const juce::String& author, const juce::String& description,
                                           const juce::String& tags)
{
    nameEd.setText(name, juce::dontSendNotification);
    categoryBox.setText(category, juce::dontSendNotification);
    authorEd.setText(author, juce::dontSendNotification);
    descEd.setText(description, juce::dontSendNotification);
    tagsEd.setText(tags, juce::dontSendNotification);
    updateNameStatus();
}

void PresetBrowserComponent::cancelForm()
{
    if (mode == Mode::confirmReplace)
    {
        setMode(Mode::saveForm);
        updateNameStatus();
        nameEd.grabKeyboardFocus();
        return;
    }

    setMode(Mode::browse);
    presetList.grabKeyboardFocus();
}

void PresetBrowserComponent::submitForm()
{
    switch (mode)
    {
    case Mode::saveForm:
    case Mode::confirmReplace:
    {
        updateNameStatus();

        if (! formOk->isEnabled())
            return;

        if (mode == Mode::saveForm && nameCheck.status == PresetManager::NameCheck::Status::replaceUser)
        {
            setMode(Mode::confirmReplace);
            return;
        }

        PresetManager::SaveRequest request;
        request.name = nameEd.getText().trim();
        request.category = categoryBox.getText().trim();
        if (request.category.isEmpty())
            request.category = "User";
        request.author = authorEd.getText();
        request.description = descEd.getText();
        request.tags = juce::StringArray::fromTokens(tagsEd.getText(), ",", "");
        request.replaceExisting = mode == Mode::confirmReplace;

        const auto result = manager.save(request);

        if (result.failed())
        {
            setMessage(result.getErrorMessage(), true);
            setMode(Mode::saveForm);
            updateNameStatus();
            return;
        }

        lastAuthor = request.author.trim();

        if (const auto* now = manager.getCurrentPreset())
            selectedId = now->id;

        setMode(Mode::browse);
        setMessage("Saved \"" + request.name + "\" to User", false);

        // Always land in User after saving a preset so the user sees their saved patch immediately
        searchBox->setText({}, juce::dontSendNotification);
        rebuildSources();
        for (int i = 0; i < (int) sources.size(); ++i)
            if (sources[(size_t) i].kind == SourceRow::Kind::user)
            {
                sourceIndex = i;
                break;
            }
        ++suppressLoad;
        sourceList.selectRow(sourceIndex, true, true);
        --suppressLoad;
        rebuildRows();

        notifyChanged();
        presetList.grabKeyboardFocus();
        break;
    }

    case Mode::renameForm:
    {
        updateNameStatus();

        if (! formOk->isEnabled())
            return;

        int index = -1;

        if (selectedPreset(&index) == nullptr)
            return;

        const auto newName = nameEd.getText().trim();

        if (const auto result = manager.renamePreset(index, newName); result.failed())
        {
            setMessage(result.getErrorMessage(), true);
            return;
        }

        setMode(Mode::browse);
        setMessage("Renamed to \"" + newName + "\"", false);
        rebuildRows();
        notifyChanged();
        break;
    }

    case Mode::confirmDelete:
    {
        int index = -1;
        const auto* selected = selectedPreset(&index);

        if (selected == nullptr)
            return;

        const auto name = selected->name;

        if (const auto result = manager.deletePreset(index); result.failed())
        {
            setMessage(result.getErrorMessage(), true);
            setMode(Mode::browse);
            return;
        }

        selectedId.clear();

        if (const auto* now = manager.getCurrentPreset())
            selectedId = now->id;

        setMode(Mode::browse);
        setMessage("Moved \"" + name + "\" to the Trash", false);
        rebuildSources();
        rebuildRows();
        notifyChanged();
        break;
    }

    default:
        break;
    }

    layoutRight();
    repaint();
}

void PresetBrowserComponent::initPatch()
{
    if (const auto result = manager.loadInit(); result.failed())
    {
        setMessage(result.getErrorMessage(), true);
        return;
    }

    selectedId.clear();
    setMode(Mode::browse);
    setMessage("Loaded the default patch", false);
    syncSelectionToList();
    notifyChanged();
}

void PresetBrowserComponent::revealSelected()
{
    int index = -1;

    if (selectedPreset(&index) == nullptr)
        return;

    if (const auto file = manager.getPresetFile(index); file.existsAsFile())
        file.revealToUser();
}

//==============================================================================
void PresetBrowserComponent::paintSourceRow(juce::Graphics& g, int row, int width, int height, bool selected)
{
    if (! juce::isPositiveAndBelow(row, (int) sources.size()))
        return;

    const auto& source = sources[(size_t) row];

    if (source.kind == SourceRow::Kind::header)
    {
        g.setColour(SynthUi::textDim);
        g.setFont(uiFont(10.5f, true).withExtraKerningFactor(0.14f));
        g.drawText(source.label, 12, height / 2, width - 16, height / 2, juce::Justification::centredLeft, true);
        g.setColour(SynthUi::grid);
        g.drawHorizontalLine(height / 2 - 1, 12.0f, (float) width - 10.0f);
        return;
    }

    if (selected)
    {
        g.setColour(SynthUi::accent.withAlpha(0.14f));
        g.fillRect(0, 0, width, height);
        g.setColour(SynthUi::accent);
        g.fillRect(0, 2, 3, height - 4);
    }

    const bool special = source.kind != SourceRow::Kind::category;
    g.setColour(selected ? SynthUi::activeText : special ? SynthUi::text : SynthUi::textMuted);
    g.setFont(uiFont(12.5f, special));
    g.drawText(source.label, 14, 0, width - 56, height, juce::Justification::centredLeft, true);

    g.setColour(SynthUi::textDim);
    g.setFont(uiFont(11.5f));
    g.drawText(juce::String(source.count), width - 46, 0, 36, height, juce::Justification::centredRight);
}

void PresetBrowserComponent::paintPresetRow(juce::Graphics& g, int row, int width, int height, bool selected)
{
    const auto& presets = manager.getPresets();

    if (! juce::isPositiveAndBelow(row, (int) rows.size())
        || ! juce::isPositiveAndBelow(rows[(size_t) row], (int) presets.size())
        || presets[(size_t) rows[(size_t) row]].id != rowIds[(size_t) row])
    {
        return;
    }

    const int index = rows[(size_t) row];
    const auto& preset = presets[(size_t) index];
    const bool current = index == manager.getCurrentPresetIndex();

    if (selected)
    {
        g.setColour(SynthUi::accent.withAlpha(0.14f));
        g.fillRect(0, 0, width, height);
    }
    else if (row % 2 == 1)
    {
        g.setColour(SynthUi::panelRaised.withAlpha(0.35f));
        g.fillRect(0, 0, width, height);
    }

    if (current)
    {
        g.setColour(SynthUi::accent);
        g.fillRect(0, 2, 3, height - 4);
    }

    // Favourite star
    juce::Path star;
    star.addStar({ 17.0f, (float) height * 0.5f }, 5, 3.6f, 7.2f, 0.0f);

    if (preset.favourite)
    {
        g.setColour(SynthUi::accent);
        g.fillPath(star);
    }
    else
    {
        g.setColour(SynthUi::textDim.withAlpha(0.8f));
        g.strokePath(star, juce::PathStrokeType(1.0f));
    }

    const int rightBlock = juce::jmin(190, width / 2);
    auto name = preset.name;

    if (current && manager.isDirty())
        name += " *";

    g.setColour(selected || current ? SynthUi::activeText : SynthUi::text);
    g.setFont(uiFont(13.0f, current));
    g.drawText(name, starColumnWidth, 0, width - starColumnWidth - rightBlock - 8, height,
               juce::Justification::centredLeft, true);

    auto right = juce::Rectangle<int>(width - rightBlock - 10, 0, rightBlock, height);

    if (preset.origin == PresetManager::Origin::user)
    {
        const auto userCol = SynthUi::isLightTheme ? SynthUi::emerald.darker(0.30f) : SynthUi::emerald;
        g.setColour(userCol.withAlpha(0.85f));
        g.setFont(uiFont(10.5f, true).withExtraKerningFactor(0.1f));
        g.drawText("USER", right.removeFromRight(36), juce::Justification::centredRight);
    }

    g.setColour(SynthUi::textDim);
    g.setFont(uiFont(11.5f));
    g.drawText(PresetManager::displayCategory(preset), right, juce::Justification::centredRight, true);
}

void PresetBrowserComponent::paint(juce::Graphics& g)
{
    const auto bounds = getLocalBounds();
    g.setColour(SynthUi::background);
    g.fillRect(bounds);
    g.setColour(SynthUi::panel.withAlpha(0.7f));
    g.fillRect(bounds.reduced(1));
    g.setColour(SynthUi::edge);
    g.drawRect(bounds, 1);
    SynthUi::drawCornerBrackets(g, bounds.toFloat().reduced(0.5f), SynthUi::accent.withAlpha(0.8f), 11.0f, 1.2f);

    // Title bar
    SynthUi::drawGlyph(g, { 16.0f, 14.0f, 16.0f, 16.0f }, SynthUi::Glyph::bars, SynthUi::accent, 1.1f);
    g.setColour(SynthUi::text);
    g.setFont(uiFont(13.0f, true).withExtraKerningFactor(0.16f));
    g.drawText("PRESETS", 40, 0, 160, headerHeight, juce::Justification::centredLeft);

    g.setColour(SynthUi::edge);
    g.drawHorizontalLine(headerHeight, 1.0f, (float) getWidth() - 1.0f);
    g.drawVerticalLine(leftArea.getRight(), (float) headerHeight, (float) footerArea.getY());
    g.drawVerticalLine(middleArea.getRight(), (float) headerHeight, (float) footerArea.getY());
    g.drawHorizontalLine(footerArea.getY(), 1.0f, (float) getWidth() - 1.0f);

    // Empty list hint
    if (rows.empty())
    {
        const auto& source = sources[(size_t) juce::jlimit(0, (int) sources.size() - 1, sourceIndex)];
        juce::String hint = searchBox->getText().isNotEmpty() ? "No preset matches the search."
                          : source.kind == SourceRow::Kind::favourites ? "No favourites yet. Click the star next to a preset."
                          : source.kind == SourceRow::Kind::user ? "No user presets yet. Use SAVE AS to keep your sound."
                          : "Nothing here.";
        g.setColour(SynthUi::textDim);
        g.setFont(uiFont(12.5f));
        g.drawFittedText(hint, presetList.getBounds().reduced(24, 40), juce::Justification::centredTop, 3);
    }

    // Footer
    const auto& presets = manager.getPresets();
    auto footer = footerArea.reduced(14, 0);
    g.setFont(uiFont(11.5f));
    g.setColour(SynthUi::textDim);
    const auto total = (int) presets.size();
    g.drawText(rows.size() == (size_t) total ? juce::String(total) + " presets"
                                             : juce::String((int) rows.size()) + " of " + juce::String(total) + " presets",
               footer.removeFromLeft(130), juce::Justification::centredLeft);

    juce::StringArray locked;

    if (manager.isSectionLocked(PresetManager::LockSection::glitchFx)) locked.add("GL");
    if (manager.isSectionLocked(PresetManager::LockSection::fxRack))   locked.add("FX");
    if (manager.isSectionLocked(PresetManager::LockSection::arp))      locked.add("ARP");

    if (message.isNotEmpty())
    {
        const auto msgCol = messageIsError ? SynthUi::coral : SynthUi::emerald;
        g.setColour(SynthUi::isLightTheme ? msgCol.darker(0.30f) : msgCol);
        g.setFont(uiFont(11.5f, true));
        g.drawText(message, footer, juce::Justification::centredRight, true);
    }
    else
    {
        g.setColour(SynthUi::textDim);
        auto hint = juce::String("Up/Down browse   Enter load and close   Esc close");

        if (! locked.isEmpty())
            hint = "Locked, kept on load: " + locked.joinIntoString(" ") + "     " + hint;

        g.drawText(hint, footer, juce::Justification::centredRight, true);
    }

    if (mode == Mode::browse)
        paintDetails(g);
    else
        paintForm(g);
}

void PresetBrowserComponent::paintDetails(juce::Graphics& g)
{
    auto area = rightArea.reduced(16, 14);
    const auto* preset = selectedPreset();

    area.removeFromBottom(3 * 28 + 2 * 6 + 12);   // the action buttons

    if (preset == nullptr)
    {
        g.setColour(SynthUi::text);
        g.setFont(uiFont(18.0f, true));
        g.drawText("Custom sound", area.removeFromTop(28), juce::Justification::centredLeft, true);
        const auto dirtyCol = SynthUi::isLightTheme ? SynthUi::amber.darker(0.30f) : SynthUi::amber;
        g.setColour(manager.isDirty() ? dirtyCol : SynthUi::textDim);
        g.setFont(uiFont(11.0f, true).withExtraKerningFactor(0.1f));
        g.drawText(manager.isDirty() ? "MODIFIED, NOT SAVED" : "NOT A SAVED PRESET", area.removeFromTop(18),
                   juce::Justification::centredLeft);
        area.removeFromTop(10);
        g.setColour(SynthUi::textMuted);
        g.setFont(uiFont(12.5f));
        g.drawFittedText("The current sound is not stored as a preset. SAVE keeps it as a user preset. "
                         "INIT loads the default patch.",
                         area, juce::Justification::topLeft, 6);
        return;
    }

    const bool isUser = preset->origin == PresetManager::Origin::user;
    const bool current = selectedIsCurrent();

    g.setColour(SynthUi::activeText);
    g.setFont(uiFont(19.0f, true));
    g.drawText(preset->name, area.removeFromTop(30), juce::Justification::centredLeft, true);

    auto badges = area.removeFromTop(18);
    g.setFont(uiFont(10.0f, true).withExtraKerningFactor(0.12f));
    const auto originCol = isUser ? SynthUi::emerald : SynthUi::accent;
    g.setColour(SynthUi::isLightTheme ? originCol.darker(0.30f) : originCol);
    const auto originText = isUser ? juce::String("USER PRESET") : juce::String("FACTORY PRESET");
    g.drawText(originText, badges.removeFromLeft(juce::roundToInt(juce::GlyphArrangement::getStringWidth(
                   g.getCurrentFont(), originText)) + 14), juce::Justification::centredLeft);

    if (current && manager.isDirty())
    {
        g.setColour(SynthUi::isLightTheme ? SynthUi::amber.darker(0.30f) : SynthUi::amber);
        g.drawText("MODIFIED", badges, juce::Justification::centredLeft);
    }

    area.removeFromTop(10);

    const auto field = [&] (const juce::String& label, const juce::String& value)
    {
        auto line = area.removeFromTop(20);
        g.setColour(SynthUi::textDim);
        g.setFont(uiFont(10.5f, true).withExtraKerningFactor(0.12f));
        g.drawText(label, line.removeFromLeft(86), juce::Justification::centredLeft);
        g.setColour(value.isEmpty() ? SynthUi::textDim : SynthUi::text);
        g.setFont(uiFont(12.5f));
        g.drawText(value.isEmpty() ? juce::String("-") : value, line, juce::Justification::centredLeft, true);
    };

    field("CATEGORY", PresetManager::displayCategory(*preset));
    field("AUTHOR", preset->author);
    field("TAGS", preset->tags.joinIntoString(", "));
    field("MODIFIED", isUser ? formatDate(preset->modifiedMs) : juce::String("Built in"));

    area.removeFromTop(8);
    g.setColour(SynthUi::textDim);
    g.setFont(uiFont(10.5f, true).withExtraKerningFactor(0.12f));
    g.drawText("NOTES", area.removeFromTop(16), juce::Justification::centredLeft);
    g.setColour(SynthUi::textMuted);
    g.setFont(uiFont(12.5f));
    g.drawFittedText(preset->description.isNotEmpty() ? preset->description : juce::String("No description."),
                     area, juce::Justification::topLeft, juce::jmax(1, area.getHeight() / 17));
}

void PresetBrowserComponent::paintForm(juce::Graphics& g)
{
    g.setColour(SynthUi::text);
    g.setFont(uiFont(13.0f, true).withExtraKerningFactor(0.12f));
    const auto title = mode == Mode::saveForm ? "SAVE AS NEW PRESET"
                     : mode == Mode::renameForm ? "RENAME PRESET"
                     : mode == Mode::confirmReplace ? "REPLACE EXISTING PRESET?"
                                                    : "DELETE PRESET?";
    g.drawText(title, rightArea.getX() + 16, rightArea.getY() + 10, rightArea.getWidth() - 32, 22,
               juce::Justification::centredLeft);

    if (mode == Mode::confirmReplace || mode == Mode::confirmDelete)
    {
        const auto name = mode == Mode::confirmReplace ? nameEd.getText().trim()
                                                       : (selectedPreset() != nullptr ? selectedPreset()->name : juce::String());
        const auto text = mode == Mode::confirmReplace
            ? "A user preset named \"" + name + "\" already exists. Replacing it overwrites that preset with the "
              "current sound and the details you entered. This cannot be undone."
            : "\"" + name + "\" will be moved to the Trash. The preset disappears from the library; "
              "you can restore the file from the Trash.";
        g.setColour(mode == Mode::confirmDelete
                        ? (SynthUi::isLightTheme ? SynthUi::coral.darker(0.25f) : SynthUi::coral.brighter(0.2f))
                        : SynthUi::amber);
        g.setFont(uiFont(12.5f));
        g.drawFittedText(text, detailsTextArea, juce::Justification::topLeft, 10);
        return;
    }

    if (formNote.isNotEmpty() && mode == Mode::saveForm)
    {
        g.setColour(SynthUi::amber);
        g.setFont(uiFont(11.5f));
        g.drawFittedText(formNote, formNoteArea, juce::Justification::topLeft, 2);
    }

    g.setFont(uiFont(10.5f, true).withExtraKerningFactor(0.12f));

    for (const auto& [label, area] : formLabels)
    {
        g.setColour(SynthUi::textDim);
        g.drawText(label, area, juce::Justification::bottomLeft);
    }

    // Live name status
    juce::String status;
    auto colour = SynthUi::textDim;

    switch (nameCheck.status)
    {
    case PresetManager::NameCheck::Status::ok:
        status = mode == Mode::renameForm ? "Keeps the sound, changes the name." : "Saved as a new user preset.";
        break;
    case PresetManager::NameCheck::Status::replaceUser:
        status = mode == Mode::saveForm ? "This name is taken. Saving asks before replacing it." : nameCheck.message;
        colour = mode == Mode::saveForm ? SynthUi::amber : SynthUi::coral;
        break;
    default:
        status = nameCheck.message;
        colour = SynthUi::coral;
        break;
    }

    g.setColour(colour);
    g.setFont(uiFont(11.5f));
    g.drawFittedText(status, nameMessageArea, juce::Justification::topLeft, 2);
}

//==============================================================================
void PresetBrowserComponent::resized()
{
    auto bounds = getLocalBounds().reduced(1);
    auto header = bounds.removeFromTop(headerHeight);
    footerArea = bounds.removeFromBottom(footerHeight);

    closeButton->setBounds(header.removeFromRight(40).reduced(6, 8).withTrimmedRight(2));

    const int leftWidth = juce::jlimit(150, 220, getWidth() * 17 / 100);
    const int rightWidth = juce::jlimit(310, 400, getWidth() * 29 / 100);
    leftArea = bounds.removeFromLeft(leftWidth);
    rightArea = bounds.removeFromRight(rightWidth);
    middleArea = bounds;

    sourceList.setBounds(leftArea.withTrimmedTop(6).withTrimmedBottom(4));

    auto middle = middleArea.reduced(10, 10);
    searchBox->setBounds(middle.removeFromTop(28));
    middle.removeFromTop(6);
    presetList.setBounds(middle);

    layoutRight();
}

void PresetBrowserComponent::layoutRight()
{
    auto area = rightArea.reduced(16, 14);

    // Browse mode: six action buttons in a grid at the bottom
    {
        auto grid = area.removeFromBottom(3 * 28 + 2 * 6);
        const int half = (grid.getWidth() - 6) / 2;
        const auto row = [&grid, half] (juce::Component& a, juce::Component& b)
        {
            auto line = grid.removeFromTop(28);
            a.setBounds(line.removeFromLeft(half));
            line.removeFromLeft(6);
            b.setBounds(line);
            grid.removeFromTop(6);
        };
        row(*saveButton, *saveAsButton);
        row(*renameButton, *deleteButton);
        row(*revealButton, *initButton);
    }

    // Form / confirm modes
    formLabels.clear();
    auto form = rightArea.reduced(16, 10);
    form.removeFromTop(26);   // title

    auto buttons = form.removeFromBottom(30);
    const int half = (buttons.getWidth() - 8) / 2;
    formOk->setBounds(buttons.removeFromLeft(half));
    buttons.removeFromLeft(8);
    formCancel->setBounds(buttons);
    form.removeFromBottom(8);

    detailsTextArea = form.withTrimmedTop(4);
    formNoteArea = {};
    nameMessageArea = {};

    if (mode == Mode::saveForm || mode == Mode::renameForm)
    {
        const bool saving = mode == Mode::saveForm;

        if (saving && formNote.isNotEmpty())
            formNoteArea = form.removeFromTop(32);

        const auto addLabel = [this, &form] (const juce::String& text)
        {
            const auto line = form.removeFromTop(16);
            formLabels.emplace_back(text, line);
        };

        addLabel("NAME");
        nameEd.setBounds(form.removeFromTop(26));
        nameMessageArea = form.removeFromTop(saving ? 32 : 30).withTrimmedTop(3);

        if (saving)
        {
            addLabel("CATEGORY");
            categoryBox.setBounds(form.removeFromTop(26));
            form.removeFromTop(4);
            addLabel("AUTHOR");
            authorEd.setBounds(form.removeFromTop(26));
            form.removeFromTop(4);
            addLabel("TAGS");
            tagsEd.setBounds(form.removeFromTop(26));
            form.removeFromTop(4);
            addLabel("DESCRIPTION");
            descEd.setBounds(form.withHeight(juce::jmax(40, form.getHeight())));
        }
    }

    repaint(rightArea);
}
