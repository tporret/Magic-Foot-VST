#include "UserPresets.h"
#include "PluginProcessor.h"

#include <charconv>
#include <cmath>
#include <filesystem>
#include <limits>
#include <vector>

namespace
{
bool validName(const juce::String& name)
{
    if (name.isEmpty() || name.length() > 64 || name != name.trim()
        || name.startsWithChar('.') || name.endsWithChar('.')
        || name.containsAnyOf("/\\:*?\"<>|"))
        return false;
    for (auto c : name)
        if (c < 32 || c == 127)
            return false;
    const auto base = name.upToFirstOccurrenceOf(".", false, false).toUpperCase();
    if (base == "CON" || base == "PRN" || base == "AUX" || base == "NUL")
        return false;
    for (int i = 1; i <= 9; ++i)
        if (base == "COM" + juce::String(i) || base == "LPT" + juce::String(i))
            return false;
    return true;
}

juce::String floatText(float value)
{
    char buffer[64] {};
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value,
                                      std::chars_format::general, std::numeric_limits<float>::max_digits10);
    return juce::String::fromUTF8(buffer, static_cast<int>(result.ptr - buffer));
}
}

UserPresets::UserPresets(juce::AudioProcessor& owner, juce::File folder)
    : processor(owner), directory(std::move(folder))
{
}

juce::File UserPresets::defaultDirectory()
{
    auto base = juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    base = base.getChildFile("Application Support");
   #endif
    return base.getChildFile("MagicFoot").getChildFile("Presets");
}

juce::Array<juce::File> UserPresets::list(juce::Result& result) const
{
    result = juce::Result::ok();
    if (!directory.exists())
        return {};
    if (!directory.isDirectory() || !directory.hasReadAccess())
    {
        result = juce::Result::fail("Cannot read the MagicFoot preset folder.");
        return {};
    }
    auto files = directory.findChildFiles(juce::File::findFiles | juce::File::ignoreHiddenFiles,
                                          false, "*.mfpreset");
    for (int i = files.size(); --i >= 0;)
        if (files[i].getFileName().startsWithChar('.'))
            files.remove(i);
    files.sort();
    return files;
}

juce::Result UserPresets::save(const juce::String& name, juce::File& savedFile,
                               std::vector<float>* savedValues) const
{
    if (!validName(name))
        return juce::Result::fail("Invalid preset name. Avoid file separators, reserved names and leading or trailing spaces.");
    if (const auto result = directory.createDirectory(); result.failed())
        return juce::Result::fail("Could not create preset folder: " + result.getErrorMessage());
    auto listing = juce::Result::ok();
    const auto files = list(listing);
    if (listing.failed())
        return listing;
    for (const auto& file : files)
        if (file.getFileNameWithoutExtension().equalsIgnoreCase(name))
            return juce::Result::fail("A preset with that name already exists. Choose another name.");

    if (auto* magicFoot = dynamic_cast<MagicFootAudioProcessor*>(&processor))
        magicFoot->midiMap.flush();
    juce::XmlElement root("MagicFootPreset");
    root.setAttribute("version", 3);
    std::vector<float> values;
    for (auto* parameter : processor.getParameters())
    {
        const auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameter);
        if (ranged == nullptr)
            return juce::Result::fail("Cannot save an unsupported parameter.");
        const auto value = ranged->getValue();
        if (!std::isfinite(value) || value < 0.0f || value > 1.0f)
            return juce::Result::fail("Cannot save an invalid parameter value.");
        // The browser snapshot follows host parameter order, even for global controls.
        values.push_back(value);
        if (ranged->getParameterID() == MagicFootAudioProcessor::outputID) continue;
        auto* entry = root.createNewChildElement("Parameter");
        entry->setAttribute("id", ranged->getParameterID());
        entry->setAttribute("value", floatText(value));
    }
    if (const auto* magicFoot = dynamic_cast<const MagicFootAudioProcessor*>(&processor))
    {
        root.addChildElement(magicFoot->getNamState(directory).createXml().release());
        if (const auto importState = magicFoot->getImportState(); importState.isValid())
            root.addChildElement(importState.createXml().release());
    }

    const auto target = directory.getChildFile(name + ".mfpreset");
    const juce::TemporaryFile temporary(target, juce::TemporaryFile::useHiddenFile);
    const auto text = root.toString();
    const auto bytes = text.toUTF8();
    const auto size = bytes.sizeInBytes() - 1;
    {
        juce::FileOutputStream stream(temporary.getFile());
        if (!stream.openedOk() || !stream.write(bytes.getAddress(), size))
            return juce::Result::fail("Could not write preset file.");
        stream.flush();
        if (stream.getStatus().failed())
            return juce::Result::fail("Could not flush preset file.");
    }
    if (temporary.getFile().getSize() != static_cast<juce::int64>(size))
        return juce::Result::fail("Preset write was incomplete.");
    std::error_code error;
   #if JUCE_WINDOWS
    const std::filesystem::path temporaryPath(temporary.getFile().getFullPathName().toWideCharPointer());
    const std::filesystem::path targetPath(target.getFullPathName().toWideCharPointer());
   #else
    const std::filesystem::path temporaryPath(temporary.getFile().getFullPathName().toStdString());
    const std::filesystem::path targetPath(target.getFullPathName().toStdString());
   #endif
    std::filesystem::create_hard_link(temporaryPath, targetPath, error);
    if (error)
        return juce::Result::fail("Could not save preset without overwriting an existing file: "
                                  + juce::String(error.message()));
    savedFile = target;
    if (savedValues != nullptr)
        *savedValues = std::move(values);
    return juce::Result::ok();
}

juce::Result UserPresets::load(const juce::File& file) const
{
    if (!file.existsAsFile() || file.getSize() <= 0 || file.getSize() > 64 * 1024 * 1024)
        return juce::Result::fail("Preset file is missing, empty or too large.");
    juce::MemoryBlock data;
    if (!file.loadFileAsData(data))
        return juce::Result::fail("Could not read preset file.");
    const auto text = juce::String::fromUTF8(static_cast<const char*>(data.getData()),
                                             static_cast<int>(data.getSize()));
    if (text.containsIgnoreCase("<!DOCTYPE") || text.containsIgnoreCase("<!ENTITY"))
        return juce::Result::fail("Preset contains an unsupported XML declaration.");
    const auto xml = juce::XmlDocument::parse(text);
    const auto version = xml == nullptr ? juce::String() : xml->getStringAttribute("version");
    if (xml == nullptr || !xml->hasTagName("MagicFootPreset")
        || (version != "1" && version != "2" && version != "3"))
        return juce::Result::fail("Invalid or unsupported MagicFoot preset.");

    const auto& parameters = processor.getParameters();
    std::vector<float> values(static_cast<std::size_t>(parameters.size()));
    std::vector<bool> seen(static_cast<std::size_t>(parameters.size()), false);
    juce::ValueTree importState;
    juce::ValueTree namState;
    for (auto* entry : xml->getChildIterator())
    {
        if (version == "3" && entry->hasTagName(MagicFootAudioProcessor::namStateType) && !namState.isValid())
        {
            namState = juce::ValueTree::fromXml(*entry);
            continue;
        }
        if (version != "1" && entry->hasTagName(MagicFootAudioProcessor::importStateType)
            && !importState.isValid())
        {
            importState = juce::ValueTree::fromXml(*entry);
            continue;
        }
        if (!entry->hasTagName("Parameter"))
            return juce::Result::fail("Preset contains an unexpected entry.");
        const auto id = entry->getStringAttribute("id");
        int index = 0;
        for (; index < parameters.size(); ++index)
        {
            const auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameters[index]);
            if (ranged != nullptr && ranged->getParameterID() == id)
                break;
        }
        if (index == parameters.size() || seen[static_cast<std::size_t>(index)])
            return juce::Result::fail("Preset contains an unknown or duplicate parameter.");
        const auto raw = entry->getStringAttribute("value").toStdString();
        float value = 0.0f;
        const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), value);
        if (parsed.ec != std::errc() || parsed.ptr != raw.data() + raw.size()
            || !std::isfinite(value) || value < 0.0f || value > 1.0f)
            return juce::Result::fail("Preset contains an invalid parameter value.");
        const auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameters[index]);
        const auto snapped = ranged->convertTo0to1(ranged->convertFrom0to1(value));
        if (!ranged->isBoolean() && std::abs(snapped - value) > 0.00001f)
            return juce::Result::fail("Preset contains an invalid stepped parameter value.");
        values[static_cast<std::size_t>(index)] = value;
        seen[static_cast<std::size_t>(index)] = true;
    }
    const juce::StringArray addedIds { "spxCombinedRouting", "spxCombinedMix", "spxCombinedBalance",
                                       "spxCombinedFeedbackTime", "spxCombinedFeedback" };
    juce::StringArray hardwareRateIds { MagicFootAudioProcessor::lfoExtendedRangeParameterID };
    juce::StringArray tapShapeIds;
    for (int tap = 0; tap < static_cast<int>(MagicFootAudioProcessor::tapCount); ++tap)
    {
        hardwareRateIds.add(MagicFootAudioProcessor::getTapParameterID(tap, "LfoExtendedRateHz"));
        for (const auto* suffix : { "LowCutHz", "HighCutHz", "LfoWave", "LfoSync" })
            tapShapeIds.add(MagicFootAudioProcessor::getTapParameterID(tap, suffix));
    }
    const auto countMissing = [&](const juce::StringArray& ids)
    {
        auto missing = 0;
        for (int i = 0; i < parameters.size(); ++i)
        {
            const auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameters[i]);
            if (ids.contains(ranged->getParameterID()) && !seen[static_cast<std::size_t>(i)])
                ++missing;
        }
        return missing;
    };
    const auto missingAdded = countMissing(addedIds);
    const auto missingHardwareRate = countMissing(hardwareRateIds);
    const auto missingTapShape = countMissing(tapShapeIds);
    if ((missingAdded != 0 && missingAdded != addedIds.size())
        || (missingHardwareRate != 0 && missingHardwareRate != hardwareRateIds.size())
        || (missingTapShape != 0 && missingTapShape != tapShapeIds.size()))
        return juce::Result::fail("Preset is missing a parameter.");
    const auto findIndex = [&parameters](const juce::String& id)
    {
        for (int i = 0; i < parameters.size(); ++i)
            if (dynamic_cast<juce::RangedAudioParameter*>(parameters[i])->getParameterID() == id)
                return i;
        return -1;
    };
    for (int i = 0; i < parameters.size(); ++i)
    {
        if (seen[static_cast<std::size_t>(i)])
            continue;
        const auto* ranged = dynamic_cast<juce::RangedAudioParameter*>(parameters[i]);
        const auto id = ranged->getParameterID();
        if (id == MagicFootAudioProcessor::trimID || id == MagicFootAudioProcessor::outputID
            || id == MagicFootAudioProcessor::rackBypassParameterID
            || id == MagicFootAudioProcessor::highRatioParameterID
            || id.startsWith("comp")
            || id == "ampGateMode" || id == "ampGateHysteresis" || id == "ampGateRange"
            || id == "ampGateFilter" || id == "outputProtection" || id == "outputCeiling" || id == "outputRelease"
            || id == "spxRevEngine" || id.startsWith("spxInfinity")
            || id == "spxPitchEngine" || id == "spxMicroCross" || id == "spxMicroWidth"
            || id == "spxPhaseStages" || id == "spxPhaseOffset" || id == "spxPhaseVoice"
            || (version != "3" && id == amp::parameterInfo()[amp::namInputCalDbu].id)
            || (version != "3" && id == amp::parameterInfo()[amp::namEnabled].id)
            || (missingAdded == addedIds.size() && addedIds.contains(id))
            || (missingTapShape != 0 && tapShapeIds.contains(id)))
            values[static_cast<std::size_t>(i)] = ranged->getDefaultValue();
        else if (id == spx::parameterInfo()[spx::modFeedback].id)
        {
            // Stereo Phasing had no regeneration before Modulation Feedback existed.
            const auto mode = findIndex(spx::parameterInfo()[spx::modMode].id);
            const auto* modeParameter = dynamic_cast<juce::RangedAudioParameter*>(parameters[mode]);
            values[static_cast<std::size_t>(i)] = modeParameter->convertFrom0to1(values[static_cast<std::size_t>(mode)]) == 1.0f
                ? ranged->convertTo0to1(0.0f) : ranged->getDefaultValue();
        }
        else if (missingHardwareRate != 0 && id == MagicFootAudioProcessor::lfoExtendedRangeParameterID)
            values[static_cast<std::size_t>(i)] = 0.0f; // Version-1 presets keep the legacy 10 Hz curve.
        else if (missingHardwareRate != 0 && hardwareRateIds.contains(id))
        {
            const auto legacy = findIndex(id.replace("LfoExtendedRateHz", "LfoRateHz"));
            const auto* legacyRate = dynamic_cast<juce::RangedAudioParameter*>(parameters[legacy]);
            values[static_cast<std::size_t>(i)] = ranged->convertTo0to1(
                legacyRate->convertFrom0to1(values[static_cast<std::size_t>(legacy)]));
        }
        else
            return juce::Result::fail("Preset is missing a parameter.");
    }
    if (auto* magicFoot = dynamic_cast<MagicFootAudioProcessor*>(&processor))
        magicFoot->midiMap.flush();
    for (int i = 0; i < parameters.size(); ++i)
    {
        if (static_cast<juce::RangedAudioParameter*>(parameters[i])->getParameterID()
            == MagicFootAudioProcessor::outputID) continue;
        parameters[i]->beginChangeGesture();
        parameters[i]->setValueNotifyingHost(values[static_cast<std::size_t>(i)]);
        parameters[i]->endChangeGesture();
    }
    if (auto* magicFoot = dynamic_cast<MagicFootAudioProcessor*>(&processor))
    {
        magicFoot->restoreImportState(importState);
        magicFoot->restoreNamState(namState, file.getParentDirectory());
    }
    return juce::Result::ok();
}
