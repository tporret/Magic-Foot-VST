#pragma once
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>

// A map belongs to the controller setup, independent of the selected patch.
// The audio thread reads one atomic word per destination. Parameter gestures
// are mirrored later on the message thread, outside the render callback.
class MidiLearn
{
public:
    enum Target { mix, feedback, reverb, ampOn, delayOn, modOn, revOn, bypass,
                  freeze, output, gain, master, tone, threshold, modMix, rate, depth,
                  pitchA, pitchB, width, decay, size, combined, balance, parallel, count };
    struct Destination { const char* id; const char* name; int cc = -1; };
    inline static constexpr Destination targets[count] {
        {"mix","Delay mix",11}, {"feedback","Delay feedback",1}, {"spxRevMix","Reverb mix",2},
        {"ampEnabled","Amp / Dist on",80}, {"delayEnabled","Delay on",81},
        {"spxModEnabled","Modulation on",82}, {"spxRevEnabled","Reverb on",83},
        {"rackBypass","Rack bypass",84}, {"spxInfinityFreeze","Infinity Freeze"},
        {"globalOutputDb","Global output"}, {"ampGain","Amp / NAM gain"},
        {"ampMaster","Amp master"}, {"ampTone","Amp tone"}, {"ampGateThreshold","Gate threshold"},
        {"spxModMix","Modulation mix"}, {"spxModRate","Modulation rate"},
        {"spxModDepth","Modulation depth"}, {"spxPitch1","Pitch 1"}, {"spxPitch2","Pitch 2"},
        {"spxMicroWidth","MicroPitch width"}, {"spxRevTime","Reverb time"},
        {"spxInfinitySize","Infinity size"}, {"spxCombinedMix","Combined wet level"},
        {"spxCombinedBalance","Combined balance"}, {"spxParallelMix","Parallel wet level"}
    };
    static bool isSwitch(int i) { return i >= ampOn && i <= freeze; }
    struct Binding
    {
        int cc = -1, channel = 0, low = 0, high = 100, curve = 0;
        bool invert = false, momentary = false;
        unsigned pack() const
        {
            return unsigned(cc+1) | (unsigned(channel)<<8) | (unsigned(low)<<13)
                | (unsigned(high)<<20) | (unsigned(curve)<<27)
                | (unsigned(invert)<<29) | (unsigned(momentary)<<30);
        }
        static Binding unpack(unsigned v)
        {
            return {int(v&255)-1,int((v>>8)&31),int((v>>13)&127),int((v>>20)&127),
                    int((v>>27)&3),bool(v&(1u<<29)),bool(v&(1u<<30))};
        }
    };
    void initialise(juce::AudioProcessorValueTreeState& tree)
    {
        for (int i=0;i<count;++i)
        {
            slots[i].param = tree.getParameter(targets[i].id);
            slots[i].raw = tree.getRawParameterValue(targets[i].id);
            jassert(slots[i].param && slots[i].raw);
        }
        defaults();
    }
    Binding binding(int i) const { return Binding::unpack(slots[i].word.load()); }
    void assign(int i, Binding b)
    {
        if (i<0 || i>=count || b.cc < -1 || b.cc>127 || b.channel<0 || b.channel>16 ||
            b.low<0 || b.low>b.high || b.high>100 || b.curve<0 || b.curve>2) return;
        slots[i].word.store(b.pack());
    }
    void defaults()
    {
        cancel();
        for (int i=0;i<count;++i) assign(i,Binding{targets[i].cc});
    }
    void arm(int i, bool omni)
    {
        if (i>=0 && i<count) armed.store(i+(omni ? count : 0));
    }
    void cancel() { armed.store(-1); }
    bool learning() const { return armed.load()>=0; }
    unsigned activity() const { return events.load(std::memory_order_relaxed); }
    void prepare() noexcept
    {
        for (auto& s : slots) { s.down=0; s.last=0; }
    }
    float read(int i) const noexcept
    {
        const auto& s = slots[i];
        const float v = s.pending.load();
        return v < 0 ? s.raw->load(std::memory_order_relaxed) : s.param->convertFrom0to1(v);
    }
    void receive(int cc, int channel, int value) noexcept
    {
        if (channel<1 || channel>16 || cc<0 || cc>127 || value<0 || value>127) return;
        events.fetch_add(1,std::memory_order_relaxed);
        const unsigned bit = 1u<<(channel-1);
        const int capture = armed.load() >= 0 ? armed.exchange(-1) : -1;
        if (capture>=0)
        {
            const int i = capture%count;
            auto b = binding(i);
            b.cc = cc;
            b.channel = capture>=count ? 0 : channel;
            // Move an overlapping assignment, keeping disjoint channels.
            for (int j=0;j<count;++j)
            {
                auto old = binding(j);
                if (j!=i && old.cc==cc && (!b.channel || !old.channel || b.channel==old.channel))
                {
                    old.cc = -1;
                    assign(j,old);
                }
            }
            assign(i,b);
            slots[i].last = b.pack();
            slots[i].down = ((value>=64) != b.invert) ? bit : 0;
            // The learn gesture binds without changing the sound.
            return;
        }
        for (int i=0;i<count;++i)
        {
            auto& s = slots[i];
            const unsigned word = s.word.load(std::memory_order_relaxed);
            if (s.last != word) { s.last = word; s.down = 0; }
            if (int(word&255)!=cc+1) continue;
            const auto b = Binding::unpack(word);
            if (b.channel && b.channel!=channel) continue;
            if (isSwitch(i))
            {
                const bool down = (value>=64) != b.invert;
                const bool rising = down && !(s.down&bit);
                if (down) s.down |= bit; else s.down &= ~bit;
                if (b.momentary) s.pending.store(s.down ? 1.f : 0.f);
                else if (rising) s.pending.store(read(i)>=.5f ? 0.f : 1.f);
            }
            else
            {
                float x = float(b.invert ? 127-value : value)/127.f;
                if (b.curve==1) x *= x;
                if (b.curve==2) x = 1-(1-x)*(1-x);
                s.pending.store((float(b.low)+float(b.high-b.low)*x)*.01f);
            }
        }
    }
    void flush()
    {
        for (auto& s : slots)
        {
            float v = s.pending.load();
            if (v<0) continue;
            s.param->beginChangeGesture();
            s.param->setValueNotifyingHost(v);
            s.param->endChangeGesture();
            // Keep a newer pedal move if one arrived during the gesture.
            s.pending.compare_exchange_strong(v,-1.f);
        }
    }
    void snapshot(juce::ValueTree& state) const
    {
        // Preserve a pedal move even if the DAW saves before the next UI tick.
        for (int i=0;i<count;++i)
        {
            const float v = slots[i].pending.load();
            if (v>=0)
                state.getChildWithProperty("id",targets[i].id).setProperty(
                    "value",slots[i].param->convertFrom0to1(v),nullptr);
        }
    }
    juce::ValueTree save() const
    {
        juce::ValueTree map("MidiLearn");
        for (int i=0;i<count;++i)
            map.setProperty(targets[i].id, int(slots[i].word.load()), nullptr);
        return map;
    }
    void restore(const juce::ValueTree& map)
    {
        defaults();
        for (int i=0;i<count;++i)
        {
            slots[i].pending.store(-1);
            if (map.hasProperty(targets[i].id))
                assign(i,Binding::unpack(unsigned(int(map.getProperty(targets[i].id)))));
        }
    }
private:
    static_assert(std::atomic<unsigned>::is_always_lock_free && std::atomic<float>::is_always_lock_free);
    struct Slot
    {
        juce::RangedAudioParameter* param = nullptr;
        std::atomic<float>* raw = nullptr;
        std::atomic<unsigned> word {0};
        std::atomic<float> pending {-1};
        unsigned last = 0, down = 0;
    };
    std::array<Slot,count> slots {};
    std::atomic<int> armed {-1};
    std::atomic<unsigned> events {0};
};
