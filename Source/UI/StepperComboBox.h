#pragma once

#include <JuceHeader.h>
#include <algorithm>
#include <cmath>
#include <vector>

class StepperComboBox : public juce::ComboBox
{
public:
    enum class Zone
    {
        none = 0,
        leftArrow,
        center,
        rightArrow
    };

    explicit StepperComboBox(const juce::String& componentName = {})
        : juce::ComboBox(componentName)
    {
        setRepaintsOnMouseActivity(true);
        setJustificationType(juce::Justification::centred);
    }

    void setShowStepButtons(bool shouldShow) noexcept
    {
        if (showStepButtons != shouldShow)
        {
            showStepButtons = shouldShow;
            resized();
            repaint();
        }
    }

    bool getShowStepButtons() const noexcept { return showStepButtons; }

    int getEffectiveArrowZoneWidth() const noexcept
    {
        if (! showStepButtons)
            return 0;
        if (getWidth() >= 180)
            return 22;
        return getWidth() >= 78 ? 14 : 11;
    }

    Zone getHoverZone() const noexcept { return hoverZone; }
    Zone getPressedZone() const noexcept { return pressedZone; }

    std::vector<int> getSelectableItemIds() const
    {
        std::vector<int> ids;
        if (const auto* root = getRootMenu())
            collectSelectableIds(*root, ids);
        return ids;
    }

    bool stepBy(int delta, bool wrap = true)
    {
        if (! isEnabled() || delta == 0)
            return false;

        const auto ids = getSelectableItemIds();
        if (ids.empty())
            return false;

        const int currentId = getSelectedId();
        int currentIndex = -1;
        for (int i = 0; i < (int) ids.size(); ++i)
        {
            if (ids[(size_t) i] == currentId)
            {
                currentIndex = i;
                break;
            }
        }

        int nextIndex = 0;
        if (currentIndex < 0)
        {
            nextIndex = delta > 0 ? 0 : (int) ids.size() - 1;
        }
        else if (wrap)
        {
            const int count = (int) ids.size();
            nextIndex = ((currentIndex + delta) % count + count) % count;
        }
        else
        {
            nextIndex = juce::jlimit(0, (int) ids.size() - 1, currentIndex + delta);
        }

        const int nextId = ids[(size_t) nextIndex];
        if (nextId == currentId)
            return false;

        setSelectedId(nextId, juce::sendNotificationSync);
        return true;
    }

    void mouseMove(const juce::MouseEvent& e) override
    {
        updateHoverZone(e.x);
        juce::ComboBox::mouseMove(e);
    }

    void mouseEnter(const juce::MouseEvent& e) override
    {
        updateHoverZone(e.x);
        juce::ComboBox::mouseEnter(e);
    }

    void mouseExit(const juce::MouseEvent& e) override
    {
        if (hoverZone != Zone::none || pressedZone != Zone::none)
        {
            hoverZone = Zone::none;
            pressedZone = Zone::none;
            repaint();
        }
        juce::ComboBox::mouseExit(e);
    }

    void mouseDown(const juce::MouseEvent& e) override
    {
        if (isEnabled() && showStepButtons && e.mods.isLeftButtonDown()
            && ! e.mods.isAnyModifierKeyDown())
        {
            const auto zone = hitTestZone(e.x);
            if (zone == Zone::leftArrow || zone == Zone::rightArrow)
            {
                pressedZone = zone;
                repaint();
                stepBy(zone == Zone::leftArrow ? -1 : 1, true);
                return;
            }
        }

        pressedZone = Zone::none;
        juce::ComboBox::mouseDown(e);
    }

    void mouseUp(const juce::MouseEvent& e) override
    {
        if (pressedZone != Zone::none)
        {
            pressedZone = Zone::none;
            updateHoverZone(e.x);
            repaint();
            return;
        }

        juce::ComboBox::mouseUp(e);
    }

    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        juce::ignoreUnused(e);

        if (! isEnabled() || wheel.isInertial)
            return;

        const float rawDelta = std::abs(wheel.deltaY) >= std::abs(wheel.deltaX)
            ? wheel.deltaY
            : -wheel.deltaX;

        if (std::abs(rawDelta) < 1.0e-4f)
            return;

        const auto nowMs = juce::Time::getMillisecondCounter();
        if (nowMs - lastWheelEventMs > 280u
            || (wheelAccumulator > 0.0f && rawDelta < 0.0f)
            || (wheelAccumulator < 0.0f && rawDelta > 0.0f))
        {
            wheelAccumulator = 0.0f;
        }
        lastWheelEventMs = nowMs;

        wheelAccumulator += rawDelta;

        constexpr float stepThreshold = 0.12f;
        constexpr juce::uint32 minStepIntervalMs = 45u;

        if (std::abs(wheelAccumulator) >= stepThreshold)
        {
            if (nowMs - lastStepMs >= minStepIntervalMs)
            {
                // Scroll down / swipe up (negative deltaY) -> next item; scroll up (positive deltaY) -> previous item
                const int dir = wheelAccumulator < 0.0f ? 1 : -1;
                stepBy(dir, false);
                lastStepMs = nowMs;
            }
            wheelAccumulator = 0.0f;
        }
    }

private:
    static void collectSelectableIds(const juce::PopupMenu& menu, std::vector<int>& out)
    {
        juce::PopupMenu::MenuItemIterator it(menu);
        while (it.next())
        {
            const auto& item = it.getItem();
            if (item.subMenu != nullptr)
            {
                collectSelectableIds(*item.subMenu, out);
            }
            else if (item.itemID > 0 && item.isEnabled && ! item.isSectionHeader && ! item.isSeparator)
            {
                if (std::find(out.begin(), out.end(), item.itemID) == out.end())
                    out.push_back(item.itemID);
            }
        }
    }

    Zone hitTestZone(int x) const noexcept
    {
        const int arrowW = getEffectiveArrowZoneWidth();
        if (arrowW <= 0)
            return Zone::center;
        if (x < arrowW)
            return Zone::leftArrow;
        if (x >= getWidth() - arrowW)
            return Zone::rightArrow;
        return Zone::center;
    }

    void updateHoverZone(int x)
    {
        const auto next = hitTestZone(x);
        if (next != hoverZone)
        {
            hoverZone = next;
            repaint();
        }
    }

    bool showStepButtons { true };
    Zone hoverZone { Zone::none };
    Zone pressedZone { Zone::none };
    float wheelAccumulator { 0.0f };
    juce::uint32 lastWheelEventMs { 0u };
    juce::uint32 lastStepMs { 0u };
};
