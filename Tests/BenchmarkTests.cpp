#include "PluginProcessor.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <vector>

namespace
{
constexpr double pi = 3.14159265358979323846;
constexpr auto identity = R"({"version":"0.5.4","architecture":"Linear","config":{"receptive_field":1,"bias":false},"weights":[1.0],"sample_rate":48000})";

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

void set(MagicFootAudioProcessor& processor, const juce::String& id, float value)
{
    auto* parameter = processor.parameters.getParameter(id);
    require(parameter != nullptr, "Benchmark parameter not found");
    parameter->setValueNotifyingHost(parameter->convertTo0to1(value));
}

void enableNam(MagicFootAudioProcessor& processor)
{
    set(processor, "ampEnabled", 1);
    set(processor, "namCaptureEnabled", 1);
    set(processor, "ampCabinet", 0);
}

void loadModel(MagicFootAudioProcessor& processor, const juce::File& file)
{
    const auto result = processor.loadNamFile(file);
    if (result.failed()) throw std::runtime_error(result.getErrorMessage().toStdString());
    enableNam(processor);
}

void configureStress(MagicFootAudioProcessor& processor)
{
    set(processor, "compEnabled", 1);
    set(processor, "compThreshold", -30);
    set(processor, "compRatio", 12);
    set(processor, "ampGateThreshold", 3);
    for (const auto* id : { "ampPreEq1Gain", "ampPreEq2Gain", "ampPreEq3Gain",
                            "ampPostEq1Gain", "ampPostEq2Gain", "ampPostEq3Gain", "ampPostEq4Gain" })
        set(processor, id, 3);
    set(processor, "ampMultiChain", 1);
    set(processor, "spxModEnabled", 1);
    set(processor, "spxModMode", 0);
    set(processor, "spxVintage", 1);
    set(processor, "spxModMix", 50);
    set(processor, "spxRevEnabled", 1);
    set(processor, "spxRevMix", 50);
    set(processor, "spxCombinedFeedback", 40);
    set(processor, "delayEnabled", 1);
    set(processor, "mix", 0.8f);
    for (int tap = 0; tap < 8; ++tap)
    {
        set(processor, MagicFootAudioProcessor::getTapParameterID(tap, "Enabled"), 1);
        set(processor, MagicFootAudioProcessor::getTapParameterID(tap, "TimeMs"), 25.0f * (tap + 1));
        set(processor, MagicFootAudioProcessor::getTapParameterID(tap, "Level"), 0.35f);
        set(processor, MagicFootAudioProcessor::getTapParameterID(tap, "Pan"), tap % 2 == 0 ? -0.75f : 0.75f);
    }
}

void benchmarkTiming(const juce::File& model, double rate, int blockSize, bool silence)
{
    auto processor = std::make_unique<MagicFootAudioProcessor>();
    loadModel(*processor, model);
    configureStress(*processor);
    processor->prepareToPlay(rate, blockSize);
    require(processor->getNamStatus().startsWith("READY"), "Stress model did not prepare");
    constexpr int measured = 384;
    const auto warmup = static_cast<int>(std::ceil(rate / blockSize));
    juce::AudioBuffer<float> buffer(2, blockSize);
    juce::MidiBuffer midi;
    std::vector<double> times;
    times.reserve(measured);
    double checksum = 0;
    for (int block = 0; block < warmup + measured; ++block)
    {
        for (int i = 0; i < blockSize; ++i)
        {
            const auto time = static_cast<double>(block * blockSize + i) / rate;
            const auto value = silence ? 0.0f : static_cast<float>(
                0.11 * std::sin(2 * pi * 110 * time) + 0.045 * std::sin(2 * pi * 220 * time)
                + 0.02 * std::sin(2 * pi * 330 * time));
            buffer.setSample(0, i, value);
            buffer.setSample(1, i, value);
        }
        const auto start = std::chrono::steady_clock::now();
        processor->processBlock(buffer, midi);
        const auto end = std::chrono::steady_clock::now();
        if (block >= warmup)
        {
            times.push_back(std::chrono::duration<double, std::micro>(end - start).count());
            checksum += buffer.getSample(0, blockSize - 1);
        }
    }
    require(std::isfinite(checksum), "Non-finite stress output");
    const auto average = std::accumulate(times.begin(), times.end(), 0.0) / times.size();
    const auto maximum = *std::max_element(times.begin(), times.end());
    const auto budget = blockSize * 1.0e6 / rate;
    const auto overruns = std::count_if(times.begin(), times.end(), [budget](double t) { return t > budget; });
    std::sort(times.begin(), times.end());
    const auto p99 = times[static_cast<std::size_t>(std::ceil(0.99 * times.size())) - 1];
    std::cout << "TIMING rate=" << rate << " block=" << blockSize
              << " input=" << (silence ? "silence" : "identical-stereo-harmonics")
              << " warmup_blocks=" << warmup
              << " average_us=" << average << " average_budget_pct=" << average / budget * 100
              << " p99_us=" << p99 << " max_us=" << maximum
              << " max_budget_pct=" << maximum / budget * 100
              << " overruns=" << overruns << "/" << measured << '\n';
}

void measureLatency(double rate)
{
    auto processor = std::make_unique<MagicFootAudioProcessor>();
    enableNam(*processor);
    set(*processor, "delayEnabled", 0);
    auto state = processor->getNamState();
    state.setProperty("json", identity, nullptr);
    processor->restoreNamState(state);
    constexpr int blockSize = 64;
    processor->prepareToPlay(rate, blockSize);
    require(processor->getNamStatus().startsWith("READY"), "Identity model did not prepare");
    juce::AudioBuffer<float> buffer(2, blockSize);
    juce::MidiBuffer midi;
    const int warmupSamples = static_cast<int>(rate);
    const int measuredSamples = static_cast<int>(rate);
    double sine = 0, cosine = 0;
    const auto omega = 2 * pi * 200 / rate;
    for (int start = 0; start < warmupSamples + measuredSamples; start += blockSize)
    {
        const auto count = std::min(blockSize, warmupSamples + measuredSamples - start);
        juce::AudioBuffer<float> chunk(buffer.getArrayOfWritePointers(), 2, count);
        for (int i = 0; i < count; ++i)
            for (int channel = 0; channel < 2; ++channel)
                chunk.setSample(channel, i, static_cast<float>(0.1 * std::sin(omega * (start + i))));
        processor->processBlock(chunk, midi);
        for (int i = 0; i < count; ++i)
            if (start + i >= warmupSamples)
            {
                sine += chunk.getSample(0, i) * std::sin(omega * (start + i));
                cosine += chunk.getSample(0, i) * std::cos(omega * (start + i));
            }
    }
    const auto measured = -std::atan2(cosine, sine) / omega;
    const auto expected = rate == 48000 ? 0.0 : std::ceil(32 + 32 * rate / 48000);
    const auto reported = processor->getLatencySamples();
    std::cout << "LATENCY rate=" << rate << " measured_samples=" << measured
              << " expected_group_delay_samples=" << expected << " host_reported_samples=" << reported
              << " alignment=" << (std::abs(reported - measured) < 0.1 ? "MATCH" : "MISMATCH") << std::endl;
    require(reported == expected, "Host latency disagrees with converter");
    require(std::abs(measured - expected) < 0.1, "NAM latency measurement disagrees with conversion timing");
}

struct Stats
{
    double sumL = 0, sumR = 0, sumLL = 0, sumRR = 0, sumLR = 0;
    double sumM = 0, sumS = 0, sumMM = 0, sumSS = 0, sumMS = 0, peak = 0;
    std::size_t count = 0;
    void add(float left, float right)
    {
        require(std::isfinite(left) && std::isfinite(right), "Non-finite audio output");
        const double l = left, r = right, m = (l + r) * 0.5, s = (l - r) * 0.5;
        sumL += l; sumR += r; sumLL += l * l; sumRR += r * r; sumLR += l * r;
        sumM += m; sumS += s; sumMM += m * m; sumSS += s * s; sumMS += m * s;
        peak = std::max({ peak, std::abs(l), std::abs(r) });
        ++count;
    }
    void print(const char* label) const
    {
        require(count > 0 && peak > 0 && sumMM > 0, "Audio fixture lacks signal or mid energy");
        const auto n = static_cast<double>(count);
        const auto lrDenom = std::sqrt(std::max(0.0, (sumLL - sumL * sumL / n) * (sumRR - sumR * sumR / n)));
        const auto msDenom = std::sqrt(std::max(0.0, (sumMM - sumM * sumM / n) * (sumSS - sumS * sumS / n)));
        const auto rms = std::sqrt((sumLL + sumRR) / (2 * n));
        std::cout << label << " samples=" << count << " peak_dbfs=" << 20 * std::log10(peak)
                  << " rms_dbfs=" << 20 * std::log10(rms) << " crest_db=" << 20 * std::log10(peak / rms)
                  << " lr_pearson=";
        if (lrDenom > 0) std::cout << (sumLR - sumL * sumR / n) / lrDenom;
        else std::cout << "undefined";
        std::cout << " ms_pearson=";
        if (msDenom > 0) std::cout << (sumMS - sumM * sumS / n) / msDenom;
        else std::cout << "undefined";
        std::cout << " side_mid_rms_db=";
        if (sumSS > 0) std::cout << 10 * std::log10(sumSS / sumMM);
        else std::cout << "-inf";
        std::cout << '\n';
    }
};

void measureChorus(const juce::File& model, const juce::File& bankFile, const juce::File& audioFile,
                   juce::OutputStream* dryReferenceRender = nullptr)
{
    juce::MemoryBlock bytes;
    require(bankFile.loadFileAsData(bytes), "Cannot read UB99 bank");
    Ub99Bank bank;
    std::string error;
    if (!Ub99Bank::parse(static_cast<const std::uint8_t*>(bytes.getData()), bytes.getSize(), bank, error))
        throw std::runtime_error(error);
    const auto& patches = bank.getPatches();
    const auto patch = std::find_if(patches.begin(), patches.end(),
                                    [](const Ub99Bank::Patch& p) { return p.name == "AH Chorus1"; });
    require(patch != patches.end(), "AH Chorus1 not found in bank");

    juce::AudioFormatManager formats;
    formats.registerBasicFormats();
    std::unique_ptr<juce::AudioFormatReader> reader(formats.createReaderFor(audioFile));
    require(reader != nullptr && reader->numChannels == 2 && reader->sampleRate == 44100
            && reader->lengthInSamples >= 20 * 44100, "Need a 20-second 44.1 kHz stereo WAV fixture");
    constexpr int blockSize = 512, warmup = 2 * 44100;
    const int total = dryReferenceRender ? static_cast<int>(reader->lengthInSamples) : 20 * 44100;
    juce::AudioBuffer<float> input(2, total);
    require(reader->read(&input, 0, total, 0, true, true), "Cannot read input WAV");

    auto processor = std::make_unique<MagicFootAudioProcessor>();
    require(processor->applyUb99Patch(*patch), "Cannot apply AH Chorus1");
    if (!dryReferenceRender) loadModel(*processor, model);
    processor->prepareToPlay(reader->sampleRate, blockSize);
    if (!dryReferenceRender)
        require(processor->getNamStatus().startsWith("READY"), "Chorus model did not prepare");
    else
    {
        MultiTapDelay::Parameters p;
        require(patch->toMultiTapParameters(p), "Invalid delay parameters");
        std::cout << "AH Chorus1 only, mix=" << p.mix << ", feedback=" << p.feedback << '\n';
        for (const auto& tap : p.taps)
            std::cout << "tap " << tap.enabled << " ms=" << tap.delayMilliseconds
                      << " pan=" << tap.pan << " level=" << tap.level
                      << " Hz=" << tap.lfoRateHz << " depth_ms=" << tap.lfoDepthMilliseconds << '\n';
    }
    juce::AudioBuffer<float> buffer(2, blockSize);
    juce::MidiBuffer midi;
    Stats in, out;
    for (int start = 0; start < total; start += blockSize)
    {
        const auto count = std::min(blockSize, total - start);
        juce::AudioBuffer<float> chunk(buffer.getArrayOfWritePointers(), 2, count);
        for (int channel = 0; channel < 2; ++channel)
            chunk.copyFrom(channel, 0, input, channel, start, count);
        processor->processBlock(chunk, midi);
        if (dryReferenceRender)
            for (int i=0; i<count; ++i)
                for (int c=0; c<2; ++c)
                    require(dryReferenceRender->writeFloat(chunk.getSample(c,i)), "Cannot write patch render");
        for (int i = 0; i < count; ++i)
            if (start + i >= warmup)
            {
                in.add(input.getSample(0, start + i), input.getSample(1, start + i));
                out.add(chunk.getSample(0, i), chunk.getSample(1, i));
            }
    }
    std::cout << "CHORUS patch=AH_Chorus1 bank=" << bankFile.getFullPathName()
              << " input=" << audioFile.getFullPathName()
              << " rate=44100 block=512 analysed_seconds=2.." << total/44100.0 << "\n";
    in.print("INPUT");
    out.print("OUTPUT");
}
}

int main(int argc, char** argv)
{
    juce::ScopedJuceInitialiser_GUI init;
    try
    {
        if (argc == 5 && juce::String(argv[1]) == "--chorus-only")
        {
            const juce::File destination(juce::String::fromUTF8(argv[4]));
            require(!destination.exists(), "Choose a new output file");
            juce::FileOutputStream output(destination);
            require(output.openedOk(), "Cannot open output");
            measureChorus({}, juce::File(juce::String::fromUTF8(argv[2])),
                          juce::File(juce::String::fromUTF8(argv[3])), &output);
            output.flush();
            require(output.getStatus().wasOk(), "Output flush failed");
            return 0;
        }
        require(argc == 4, "Usage: BenchmarkTests <model.nam> <bank.ub9> <stereo-44100.wav>");
        const juce::File model(juce::String::fromUTF8(argv[1]));
        const juce::File bank(juce::String::fromUTF8(argv[2]));
        const juce::File audio(juce::String::fromUTF8(argv[3]));
        require(model.existsAsFile(), "Model file not found");
        std::cout << std::fixed << std::setprecision(3)
                  << "MODEL " << model.getFullPathName() << '\n'
                  << "TIMING warmup_at_least_seconds=1 measured_blocks=384 editor=closed layout=stereo\n";
        for (const auto rate : { 44100.0, 48000.0, 96000.0 }) measureLatency(rate);
        for (const auto rate : { 44100.0, 48000.0, 96000.0 })
            for (const auto block : { 64, 512 })
                for (const auto silence : { false, true })
                    benchmarkTiming(model, rate, block, silence);
        measureChorus(model, bank, audio);
        return 0;
    }
    catch (const std::exception& e)
    {
        std::cerr << "Benchmark failed: " << e.what() << '\n';
        return 1;
    }
}
