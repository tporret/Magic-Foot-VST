#pragma once
#include "MidiLearn.h"
#include "MagicFootLookAndFeel.h"

class MidiPanel final : public juce::Component, private juce::Timer
{
public:
    explicit MidiPanel(MidiLearn& model) : map(model)
    {
        setWantsKeyboardFocus(true);
        target.setName("MIDI Target");
        curve.setName("Pedal Curve");
        mode.setName("Switch Mode");
        for (int i=0;i<MidiLearn::count;++i) target.addItem(MidiLearn::targets[i].name,i+1);
        target.setSelectedId(1,juce::dontSendNotification);
        curve.addItemList({"Linear","Slow start","Fast start"},1);
        mode.addItemList({"Toggle","Momentary"},1);
        for (auto* c : {&target,&curve,&mode}) addAndMakeVisible(*c);
        for (auto* b : {&learn,&clear,&reset,&done}) addAndMakeVisible(*b);
        for (auto* b : {&omni,&reverse}) addAndMakeVisible(*b);
        for (auto* slider : {&low,&high})
        {
            slider->setName(slider==&low ? "Heel range" : "Toe range");
            slider->setRange(0,100,1);
            slider->setTextValueSuffix(" %");
            slider->setTextBoxStyle(juce::Slider::TextBoxRight,false,65,24);
            slider->setSliderStyle(juce::Slider::LinearHorizontal);
            MagicFootTheme::sliderColours(*slider);
            addAndMakeVisible(*slider);
        }
        target.onChange = [this] { map.cancel(); sync(); };
        low.onValueChange = [this] {
            if (high.getValue()<low.getValue()) high.setValue(low.getValue(),juce::dontSendNotification);
            apply();
        };
        high.onValueChange = [this] {
            if (low.getValue()>high.getValue()) low.setValue(high.getValue(),juce::dontSendNotification);
            apply();
        };
        curve.onChange = mode.onChange = reverse.onClick = [this] { apply(); };
        omni.onClick = [this] {
            if (map.learning()) map.arm(index(),omni.getToggleState());
            repaint();
        };
        learn.onClick = [this] {
            if (map.learning()) map.cancel();
            else map.arm(index(),omni.getToggleState());
            updateStatus();
        };
        clear.onClick = [this] {
            map.cancel();
            auto b = map.binding(index());
            b.cc = -1;
            map.assign(index(),b);
            sync();
        };
        reset.onClick = [this] {
            if (!confirm) { confirm = 75; reset.setButtonText("CONFIRM RESET"); return; }
            map.defaults(); confirm = 0; reset.setButtonText("RESET ALL"); sync();
        };
        done.onClick = [this] { setVisible(false); };
    }
    ~MidiPanel() override { map.cancel(); }
    void visibilityChanged() override
    {
        if (isVisible())
        {
            confirm = 0;
            reset.setButtonText("RESET ALL");
            sync();
            startTimerHz(25);
        }
        else { stopTimer(); map.cancel(); }
    }
    void mouseDown(const juce::MouseEvent& e) override
    {
        if (!card().contains(e.getPosition())) setVisible(false);
    }
    bool keyPressed(const juce::KeyPress& key) override
    {
        if (key != juce::KeyPress::escapeKey) return false;
        setVisible(false);
        return true;
    }
    void resized() override
    {
        auto r = card();
        auto place = [&](juce::Component& c,int x,int y,int w,int h=32)
        {
            c.setBounds(r.getX()+x,r.getY()+y,w,h);
        };
        place(target,24,75,258); place(learn,300,75,144); place(clear,456,75,112);
        place(omni,24,148,175); place(reverse,300,148,250);
        place(low,24,205,260); place(high,300,205,268);
        place(curve,24,261,258); place(mode,24,205,258);
        place(reset,24,312,150); place(done,456,312,112);
    }
    void paint(juce::Graphics& g) override
    {
        g.fillAll(juce::Colours::black.withAlpha(.62f));
        auto r = card();
        g.setColour(juce::Colour(0xff292038));
        g.fillRoundedRectangle(r.toFloat(),12);
        g.setColour(juce::Colour(0xff92849f));
        g.drawRoundedRectangle(r.toFloat(),12,1);
        g.setOrigin(r.getPosition());
        const auto text = [&](juce::String t,int x,int y,int w,float size,juce::Colour colour)
        {
            g.setFont(MagicFootTheme::mono(size));
            g.setColour(colour);
            g.drawFittedText(t,x,y,w,19,juce::Justification::centredLeft,1);
        };
        auto white = juce::Colours::white;
        auto muted = juce::Colour(0xffbdb2cc);
        text("MIDI LEARN",24,17,240,17,MagicFootTheme::lime);
        text("TARGET",24,52,200,11,muted);
        const auto b = map.binding(index());
        juce::String status = b.cc<0 ? "Unassigned" : "CC " + juce::String(b.cc)
            + (b.channel ? "   /   Channel " + juce::String(b.channel) : juce::String("   /   Omni"));
        if (map.learning()) status = "Waiting for MIDI CC ... move a pedal or press a switch";
        text(status,24,119,550,13,map.learning() ? juce::Colour(0xffffbb57) : MagicFootTheme::mint);
        text("On learn, an existing CC assignment moves to this target.",24,33,555,11,muted);
        if (MidiLearn::isSwitch(index()))
        {
            text("FOOTSWITCH MODE",24,183,250,11,muted);
            text("Toggle changes on press. Momentary follows the switch.",24,251,540,12,white);
        }
        else
        {
            text("MINIMUM",24,183,240,11,muted);
            text("MAXIMUM",300,183,240,11,muted);
            text("EXPRESSION CURVE",24,239,260,11,muted);
            text("Range uses the control's travel.",300,265,268,11,muted);
        }
        text("Map stays across patches",193,319,253,11,muted);
    }
private:
    juce::Rectangle<int> card() const { return getLocalBounds().withSizeKeepingCentre(592,364); }
    int index() const { return target.getSelectedItemIndex(); }
    void apply()
    {
        auto b = map.binding(index());
        b.low = int(low.getValue());
        b.high = int(high.getValue());
        b.curve = curve.getSelectedItemIndex();
        b.invert = reverse.getToggleState();
        b.momentary = mode.getSelectedItemIndex()==1;
        map.assign(index(),b);
    }
    void updateStatus()
    {
        waiting = map.learning();
        learn.setButtonText(waiting ? "CANCEL" : "LEARN");
        learn.setColour(juce::TextButton::buttonColourId,waiting ? juce::Colour(0xffac6116) : juce::Colour(0xff544264));
        clear.setEnabled(map.binding(index()).cc>=0);
        repaint();
    }
    void sync()
    {
        auto b = map.binding(index());
        const auto quiet = juce::dontSendNotification;
        low.setValue(b.low,quiet); high.setValue(b.high,quiet);
        reverse.setToggleState(b.invert,quiet);
        omni.setToggleState(b.cc>=0 && b.channel==0,quiet);
        curve.setSelectedId(b.curve+1,quiet);
        mode.setSelectedId(b.momentary ? 2 : 1,quiet);
        const bool pedal = !MidiLearn::isSwitch(index());
        low.setVisible(pedal); high.setVisible(pedal);
        curve.setVisible(pedal); mode.setVisible(!pedal);
        updateStatus();
    }
    void timerCallback() override
    {
        if (waiting != map.learning()) sync();
        if (confirm>0 && --confirm==0) reset.setButtonText("RESET ALL");
    }
    MidiLearn& map;
    juce::ComboBox target, curve, mode;
    juce::Slider low, high;
    juce::TextButton learn {"LEARN"}, clear {"CLEAR"}, reset {"RESET ALL"}, done {"DONE"};
    juce::ToggleButton omni {"Learn on all channels"}, reverse {"Invert"};
    bool waiting = false;
    int confirm = 0;
};
