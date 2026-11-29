#pragma once

#include <JuceHeader.h>
#include "Theme.h"
#include <array>
#include <atomic>
#include <functional>

// Looks for a newer SKIFT release on GitHub once a day and, when there is one, lets the header show an
// UPDATE key that opens the release's download page.
//
// What goes over the network: one HTTPS GET of the repository's "latest release" (GitHub's REST API),
// with a generic User-Agent and nothing about the user. Only two fields are taken from the answer: the
// release's tag (its version, "v1.2.0" or "1.2.0") and the branch it was made from, which must be main.
// The page the UPDATE key opens is the fixed `pageUrl`, never an address read from the answer. A failed
// or odd answer is ignored without a message: while the repository is private GitHub answers "not found",
// and nothing shows. SynthUi::checkForUpdates turns the whole thing off.
namespace UpdateCheck
{
constexpr const char* versionUrl = "https://api.github.com/repos/hellquist413/SKIFT/releases/latest";
constexpr const char* pageUrl = "https://github.com/hellquist413/SKIFT/releases/latest";
constexpr const char* releaseBranch = "main";
constexpr int maxAnswerBytes = 256 * 1024;   // a release's notes and asset list, with room to spare
constexpr juce::int64 checkIntervalMs = 24 * 60 * 60 * 1000;

// "1.2" or "1.2.3" (up to four numbers of at most five digits) as numbers; anything else is refused
inline bool parseVersion(const juce::String& text, std::array<int, 4>& out)
{
    out = { 0, 0, 0, 0 };
    const auto trimmed = text.trim();
    if (trimmed.isEmpty() || trimmed.length() > 23 || ! trimmed.containsOnly("0123456789."))
        return false;
    juce::StringArray parts;
    parts.addTokens(trimmed, ".", {});
    if (parts.size() < 2 || parts.size() > 4)
        return false;
    for (int i = 0; i < parts.size(); ++i)
    {
        if (parts[i].isEmpty() || parts[i].length() > 5)
            return false;
        out[(size_t) i] = parts[i].getIntValue();
    }
    return true;
}

inline bool isNewer(const juce::String& candidate, const juce::String& current)
{
    std::array<int, 4> a, b;
    return parseVersion(candidate, a) && parseVersion(current, b) && a > b;
}

// The version of a GitHub release answer, from its tag ("v1.2.0" or "1.2.0"), when the release is a
// published, non-pre-release one made from the release branch (or from a commit, which is how a tag
// pushed from main shows); else an empty string
inline juce::String versionFromAnswer(const juce::String& answer)
{
    const auto json = juce::JSON::parse(answer);
    auto* object = json.getDynamicObject();
    if (object == nullptr)
        return {};
    if ((bool) object->getProperty("draft") || (bool) object->getProperty("prerelease"))
        return {};

    const auto target = object->getProperty("target_commitish");
    if (target.isString())
    {
        const auto branch = target.toString();
        const bool isCommit = branch.length() == 40 && branch.containsOnly("0123456789abcdef");
        if (! isCommit && branch != releaseBranch)
            return {};
    }

    const auto tag = object->getProperty("tag_name");
    if (! tag.isString())
        return {};
    auto version = tag.toString().trim();
    if (version.startsWithIgnoreCase("v"))
        version = version.substring(1);
    std::array<int, 4> parsed;
    return parseVersion(version, parsed) ? version : juce::String();
}

// One per process (held through a SharedResourcePointer by whoever shows the UPDATE key)
class Checker final : private juce::Thread
{
public:
    Checker() : juce::Thread("SKIFT update check")
    {
        if (! SynthUi::checkForUpdates)
            return;

        // The last answer is kept for a day, so opening the synth many times asks only once
        if (auto xml = juce::parseXML(cacheFile()); xml != nullptr && xml->hasTagName("SkiftUpdateCheck"))
        {
            const auto checkedAt = xml->getStringAttribute("checkedAt").getLargeIntValue();
            const auto age = juce::Time::currentTimeMillis() - checkedAt;
            if (age >= 0 && age < checkIntervalMs)
            {
                setLatest(xml->getStringAttribute("latest"));
                return;
            }
        }
        startThread(juce::Thread::Priority::background);
    }

    ~Checker() override
    {
        stopThread(8000);
    }

    bool updateAvailable() const noexcept { return available.load(std::memory_order_relaxed); }

    juce::String latestVersion() const
    {
        const juce::ScopedLock lock(latestLock);
        return latest;
    }

private:
    static juce::File cacheFile()
    {
        return SynthUi::settingsFile().getSiblingFile("update_check.xml");
    }

    void setLatest(const juce::String& version)
    {
        {
            const juce::ScopedLock lock(latestLock);
            latest = version;
        }
        available.store(isNewer(version, JucePlugin_VersionString), std::memory_order_relaxed);
    }

    void run() override
    {
        const juce::URL url(versionUrl);
        // GitHub refuses requests without a User-Agent; this one names only the program
        const auto options = juce::URL::InputStreamOptions(juce::URL::ParameterHandling::inAddress)
                                 .withExtraHeaders("User-Agent: SKIFT-update-check\r\n"
                                                   "Accept: application/vnd.github+json\r\n")
                                 .withConnectionTimeoutMs(6000)
                                 .withNumRedirectsToFollow(2);
        juce::String answer;
        if (auto stream = url.createInputStream(options))
        {
            juce::MemoryBlock data;
            char buffer[512];
            while (! threadShouldExit() && (int) data.getSize() <= maxAnswerBytes)
            {
                const int read = stream->read(buffer, (int) sizeof(buffer));
                if (read <= 0)
                    break;
                data.append(buffer, (size_t) read);
            }
            if ((int) data.getSize() <= maxAnswerBytes)   // a longer answer is not the version file
                answer = juce::String::fromUTF8((const char*) data.getData(), (int) data.getSize());
        }
        if (threadShouldExit())
            return;

        const auto version = versionFromAnswer(answer);
        if (version.isEmpty())
            return;   // no answer, or not the file: ask again next time

        setLatest(version);
        juce::XmlElement xml("SkiftUpdateCheck");
        xml.setAttribute("checkedAt", juce::String(juce::Time::currentTimeMillis()));
        xml.setAttribute("latest", version);
        cacheFile().getParentDirectory().createDirectory();
        xml.writeTo(cacheFile());
    }

    std::atomic<bool> available { false };
    juce::CriticalSection latestLock;
    juce::String latest;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(Checker)
};
} // namespace UpdateCheck

// The header's UPDATE key: hidden until a newer version is known, then it opens the release's download page.
class UpdateButton final : public juce::TextButton,
                           private juce::Timer
{
public:
    UpdateButton() : juce::TextButton("UPDATE")
    {
        setVisible(false);
        onClick = [] { juce::URL(UpdateCheck::pageUrl).launchInDefaultBrowser(); };   // the newest release's downloads
        startTimer(1000);
    }

    // Called when the key appears or goes away, so the header can be laid out again
    std::function<void()> onAvailabilityChanged;

    bool isAvailable() const noexcept { return shown; }

private:
    void timerCallback() override
    {
        const bool available = SynthUi::checkForUpdates && checker->updateAvailable();
        if (available == shown)
            return;
        shown = available;
        if (available)
            setTooltip("SKIFT " + checker->latestVersion() + " is available (you have " JucePlugin_VersionString
                       "). Opens its download page in your browser.");
        if (onAvailabilityChanged != nullptr)
            onAvailabilityChanged();
    }

    juce::SharedResourcePointer<UpdateCheck::Checker> checker;
    bool shown { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(UpdateButton)
};
