#pragma once

#include <juce_audio_utils/juce_audio_utils.h>
#include <vector>

class UserPresets
{
public:
    UserPresets(juce::AudioProcessor& processor, juce::File directory);

    static juce::File defaultDirectory();
    juce::Array<juce::File> list(juce::Result& result) const;
    juce::Result save(const juce::String& name, juce::File& savedFile,
                      std::vector<float>* savedValues = nullptr) const;
    juce::Result load(const juce::File& file) const;

private:
    juce::AudioProcessor& processor;
    juce::File directory;
};
