#pragma once

#include <juce_audio_utils/juce_audio_utils.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <vector>

static_assert(std::atomic<bool>::is_always_lock_free, "Parameter notifications require lock-free flags");

class PolledParameterLink;

class ParameterLinkPoller
{
public:
    void add(PolledParameterLink& link) { links.push_back(&link); }
    void remove(PolledParameterLink& link)
    {
        links.erase(std::remove(links.begin(), links.end(), &link), links.end());
    }
    void poll();

private:
    std::vector<PolledParameterLink*> links;
};

class PolledParameterLink final : private juce::AudioProcessorParameter::Listener
{
public:
    PolledParameterLink(ParameterLinkPoller& owner, juce::AudioProcessorValueTreeState& state,
                        const juce::String& id, std::function<void(float)> update)
        : poller(owner), parameter(*state.getParameter(id)), undoManager(state.undoManager),
          updateControl(std::move(update)), messageThread(juce::Thread::getCurrentThreadId())
    {
        poller.add(*this);
        parameter.addListener(this);
    }

    ~PolledParameterLink() override
    {
        parameter.removeListener(this);
        poller.remove(*this);
    }

    void refresh() { updateControl(parameter.convertFrom0to1(parameter.getValue())); }
    void poll()
    {
        if (dirty.exchange(false, std::memory_order_acq_rel))
            refresh();
    }
    void beginGesture()
    {
        if (undoManager != nullptr)
            undoManager->beginNewTransaction();
        parameter.beginChangeGesture();
    }
    void endGesture() { parameter.endChangeGesture(); }
    void setValue(float plain, bool completeGesture)
    {
        const auto value = parameter.convertTo0to1(plain);
        if (juce::approximatelyEqual(value, parameter.getValue()))
            return;
        if (completeGesture) beginGesture();
        parameter.setValueNotifyingHost(value);
        if (completeGesture) endGesture();
    }
    juce::RangedAudioParameter& getParameter() { return parameter; }

private:
    void parameterValueChanged(int, float) override
    {
        if (juce::Thread::getCurrentThreadId() == messageThread)
            refresh();
        else
            dirty.store(true, std::memory_order_release);
    }
    void parameterGestureChanged(int, bool) override {}

    ParameterLinkPoller& poller;
    juce::RangedAudioParameter& parameter;
    juce::UndoManager* undoManager;
    std::function<void(float)> updateControl;
    const juce::Thread::ThreadID messageThread;
    std::atomic<bool> dirty { false };
};

inline void ParameterLinkPoller::poll()
{
    for (auto* link : links)
        link->poll();
}

class PolledSliderAttachment final : private juce::Slider::Listener
{
public:
    PolledSliderAttachment(ParameterLinkPoller& poller, juce::AudioProcessorValueTreeState& state,
                           const juce::String& id, juce::Slider& control)
        : slider(control), link(poller, state, id, [this](float value)
          {
              const juce::ScopedValueSetter<bool> guard(updating, true);
              slider.setValue(value, juce::sendNotificationSync);
          })
    {
        auto& parameter = link.getParameter();
        const auto range = parameter.getNormalisableRange();
        juce::NormalisableRange<double> sliderRange(
            range.start, range.end,
            [range](double, double, double value) { return static_cast<double>(range.convertFrom0to1(static_cast<float>(value))); },
            [range](double, double, double value) { return static_cast<double>(range.convertTo0to1(static_cast<float>(value))); },
            [range](double, double, double value) { return static_cast<double>(range.snapToLegalValue(static_cast<float>(value))); });
        sliderRange.interval = range.interval;
        sliderRange.skew = range.skew;
        sliderRange.symmetricSkew = range.symmetricSkew;
        slider.setNormalisableRange(sliderRange);
        slider.valueFromTextFunction = [&parameter](const juce::String& text)
        {
            return static_cast<double>(parameter.convertFrom0to1(parameter.getValueForText(text)));
        };
        slider.textFromValueFunction = [&parameter](double value)
        {
            return parameter.getText(parameter.convertTo0to1(static_cast<float>(value)), 0);
        };
        slider.setDoubleClickReturnValue(true, parameter.convertFrom0to1(parameter.getDefaultValue()));
        link.refresh();
        slider.valueChanged();
        slider.addListener(this);
    }

    ~PolledSliderAttachment() override { slider.removeListener(this); }

private:
    void sliderValueChanged(juce::Slider*) override
    {
        if (!updating) link.setValue(static_cast<float>(slider.getValue()), false);
    }
    void sliderDragStarted(juce::Slider*) override { link.beginGesture(); }
    void sliderDragEnded(juce::Slider*) override { link.endGesture(); }

    juce::Slider& slider;
    bool updating = false;
    PolledParameterLink link;
};

class PolledButtonAttachment final : private juce::Button::Listener
{
public:
    PolledButtonAttachment(ParameterLinkPoller& poller, juce::AudioProcessorValueTreeState& state,
                           const juce::String& id, juce::Button& control)
        : button(control), link(poller, state, id, [this](float value)
          {
              const juce::ScopedValueSetter<bool> guard(updating, true);
              button.setToggleState(value >= 0.5f, juce::sendNotificationSync);
          })
    {
        link.refresh();
        button.addListener(this);
    }
    ~PolledButtonAttachment() override { button.removeListener(this); }

private:
    void buttonClicked(juce::Button*) override
    {
        if (!updating) link.setValue(button.getToggleState() ? 1.0f : 0.0f, true);
    }
    juce::Button& button;
    bool updating = false;
    PolledParameterLink link;
};

class PolledComboBoxAttachment final : private juce::ComboBox::Listener
{
public:
    PolledComboBoxAttachment(ParameterLinkPoller& poller, juce::AudioProcessorValueTreeState& state,
                             const juce::String& id, juce::ComboBox& control)
        : combo(control), link(poller, state, id, [this](float value)
          {
              const auto normalized = link.getParameter().convertTo0to1(value);
              const auto index = juce::roundToInt(normalized * static_cast<float>(combo.getNumItems() - 1));
              const juce::ScopedValueSetter<bool> guard(updating, true);
              combo.setSelectedItemIndex(index, juce::sendNotificationSync);
          })
    {
        link.refresh();
        combo.addListener(this);
    }
    ~PolledComboBoxAttachment() override { combo.removeListener(this); }

private:
    void comboBoxChanged(juce::ComboBox*) override
    {
        if (updating) return;
        const auto count = combo.getNumItems();
        const auto normalized = count > 1 ? static_cast<float>(combo.getSelectedItemIndex()) / (count - 1) : 0.0f;
        link.setValue(link.getParameter().convertFrom0to1(normalized), true);
    }
    juce::ComboBox& combo;
    bool updating = false;
    PolledParameterLink link;
};
