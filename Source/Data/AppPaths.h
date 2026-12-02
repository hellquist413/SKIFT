#pragma once

#include <JuceHeader.h>

// Where SKIFT keeps its files: a folder called SKIFT in the system's place for application data,
// ~/Library/Application Support/SKIFT on macOS and %APPDATA%\SKIFT on Windows. Presets, FX-SEQ
// patterns, settings and the update check's answer all live there.
//
// Earlier builds kept the files one level deeper, in a company folder, under SKIFT or under the
// project's working name. Those names appear only in this file: the first time SKIFT's folder is
// needed, an old folder is moved into place (copied, if it cannot be moved) and the company folder is
// removed once it is empty. Preset and settings files written under the working name still load.
namespace AppPaths
{
constexpr const char* productName = "SKIFT";
constexpr const char* legacyName = "synthFramework";
constexpr const char* legacyCompanyFolder = "Hellquist Music";

// The system's folder for application data
inline juce::File baseDirectory()
{
   #if JUCE_MAC
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile("Application Support");
   #else
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
   #endif
}

inline juce::File legacyCompanyDirectory()
{
    return juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory).getChildFile(legacyCompanyFolder);
}

// Moves the newest old folder into SKIFT's folder when SKIFT's does not exist yet. Nothing that is a
// link is followed. The old company folder goes once nothing is left in it.
inline bool migrateLegacyData()
{
    const auto current = baseDirectory().getChildFile(productName);
    const auto company = legacyCompanyDirectory();
    bool moved = false;

    if (! current.exists() && company.isDirectory() && ! company.isSymbolicLink() && ! baseDirectory().isSymbolicLink())
    {
        for (const auto* name : { productName, legacyName })   // the newer layout first
        {
            const auto legacy = company.getChildFile(name);
            if (! legacy.isDirectory() || legacy.isSymbolicLink())
                continue;
            baseDirectory().createDirectory();
            moved = legacy.moveFileTo(current) || legacy.copyDirectoryTo(current);
            break;
        }
    }

    if (company.isDirectory() && ! company.isSymbolicLink())
    {
        // Leftovers of the old layout that are already in SKIFT's folder can go; anything else stays
        for (const auto* name : { productName, legacyName })
        {
            const auto legacy = company.getChildFile(name);
            if (moved && legacy.isDirectory() && ! legacy.isSymbolicLink() && legacy.getNumberOfChildFiles(juce::File::findFilesAndDirectories) == 0)
                legacy.deleteFile();
        }
        const auto remaining = company.findChildFiles(juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles, false);
        if (remaining.isEmpty())
            company.deleteRecursively();   // empty, apart from hidden system files such as .DS_Store
    }
    return moved;
}

// SKIFT's own folder; the first call moves an old folder into it
inline juce::File productDirectory()
{
    static const bool migrated = migrateLegacyData();
    juce::ignoreUnused(migrated);
    return baseDirectory().getChildFile(productName);
}

// The preferences every SKIFT window shares (theme, zoom, ECO, MULTI-CORE VOICES, ...)
inline juce::File uiSettingsFile()
{
    return productDirectory().getChildFile("ui_settings.xml");
}

// Tags written into SKIFT's files, and the ones builds under the working name wrote
inline juce::String presetRootTag()        { return juce::String(productName).toUpperCase() + "_PRESET"; }
inline juce::String legacyPresetRootTag()  { return juce::String(legacyName).toUpperCase() + "_PRESET"; }
inline juce::String productId()            { return juce::String("com.HellquistMusic.") + productName; }
inline juce::String legacyProductId()      { return juce::String("com.HellquistMusic.") + legacyName; }
inline juce::String settingsTag()          { return juce::String("SkiftUiSettings"); }
inline juce::String legacySettingsTag()    { return juce::String(legacyName).replaceSection(0, 1, "S") + "UiSettings"; }
} // namespace AppPaths
