#include "Ub99Bank.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

namespace
{
void write14BitParameter(std::vector<std::uint8_t>& bytes, std::size_t recordOffset,
                         int code, std::uint16_t value)
{
    const auto offset = recordOffset + 32 + 2 * static_cast<std::size_t>(code);
    bytes[offset] = static_cast<std::uint8_t>((value >> 7) & 0x7f);
    bytes[offset + 1] = static_cast<std::uint8_t>(value & 0x7f);
}

void write7BitParameter(std::vector<std::uint8_t>& bytes, std::size_t recordOffset,
                        int code, std::uint8_t value)
{
    bytes[recordOffset + 43 + static_cast<std::size_t>(code)] = value;
}

std::vector<std::uint8_t> makeTestBank()
{
    std::vector<std::uint8_t> bytes(Ub99Bank::fileSize, 0);
    constexpr char signature[] = "UB99 V1.00";
    for (std::size_t copy = 0; copy < 2; ++copy)
        std::copy(std::begin(signature), std::end(signature) - 1,
                  bytes.begin() + static_cast<std::ptrdiff_t>(copy * 64));

    const auto recordOffset = Ub99Bank::headerSize;
    bytes[recordOffset + 1] = 0x01;
    constexpr char name[] = "TestDelay";
    std::copy(std::begin(name), std::end(name) - 1,
              bytes.begin() + static_cast<std::ptrdiff_t>(recordOffset + 16));

    write14BitParameter(bytes, recordOffset, 0x08, 100);
    write14BitParameter(bytes, recordOffset, 0x09, 50);
    write14BitParameter(bytes, recordOffset, 0x00, 1234);

    constexpr int firstTapBase = 0x13;
    write7BitParameter(bytes, recordOffset, firstTapBase + 2, 60);
    write7BitParameter(bytes, recordOffset, firstTapBase + 5, 100);
    write7BitParameter(bytes, recordOffset, firstTapBase + 8, 75);
    write7BitParameter(bytes, recordOffset, firstTapBase + 9, 80);

    constexpr int secondTapBase = firstTapBase + 0x0b;
    write7BitParameter(bytes, recordOffset, secondTapBase + 2, 20);
    write7BitParameter(bytes, recordOffset, secondTapBase + 5, 100);
    write7BitParameter(bytes, recordOffset, secondTapBase + 8, 50);
    write7BitParameter(bytes, recordOffset, secondTapBase + 9, 80);

    return bytes;
}

bool testBankParsingAndMapping(std::uint8_t kind, MultiTapDelay::Routing routing)
{
    auto bytes = makeTestBank();
    bytes[Ub99Bank::headerSize + 1] = kind;
    Ub99Bank bank;
    std::string error;
    if (!Ub99Bank::parse(bytes.data(), bytes.size(), bank, error))
        return false;

    const auto& patch = bank.getPatches().front();
    if (patch.name != "TestDelay" || !patch.supportsEightTapDelay())
        return false;

    MultiTapDelay::Parameters parameters;
    if (!patch.toMultiTapParameters(parameters))
        return false;

    return parameters.routing == routing
        && parameters.taps[0].enabled
        && parameters.taps[0].delayMilliseconds == 123.4f
        && parameters.taps[0].level == 0.8f
        && parameters.taps[0].pan == 0.5f
        && parameters.mix > 0.66f && parameters.mix < 0.67f
        && parameters.feedback == 0.9f
        && parameters.taps[0].feedback == 0.6f
        && parameters.taps[1].feedback == 0.2f;
}

bool testInvalidBankRejected()
{
    auto bytes = makeTestBank();
    bytes[0] = 0;

    Ub99Bank bank;
    std::string error;
    return !Ub99Bank::parse(bytes.data(), bytes.size(), bank, error) && !error.empty();
}

bool testUnsupportedAlgorithmRejected()
{
    auto bytes = makeTestBank();
    bytes[Ub99Bank::headerSize + 1] = 0x03;

    Ub99Bank bank;
    std::string error;
    if (!Ub99Bank::parse(bytes.data(), bytes.size(), bank, error))
        return false;

    MultiTapDelay::Parameters parameters;
    return !bank.getPatches().front().supportsEightTapDelay()
        && !bank.getPatches().front().toMultiTapParameters(parameters);
}

bool testFieldScaling()
{
    using Field = Ub99Bank::Field;
    using Provenance = Ub99Bank::Provenance;
    const auto scale = [](int algorithm, Field field, Ub99Bank::RawValue raw, float& value,
                          Provenance provenance = Provenance::provisionalApprox)
    {
        Ub99Bank::ScaledValue scaled;
        if (!Ub99Bank::scale(algorithm, field, raw, scaled) || scaled.provenance != provenance)
            return false;
        value = scaled.value;
        return true;
    };
    float slow = 0, knee = 0, fast = 0, depth = 0, reverse = 0, normal = 0;
    float thru = 1, cut = 0, highCut = 0, wave = 0, sine = 1, sync = 0;
    float hpfThru = 1, hpfLow = 0, hpfHigh = 0, hpfMid = 0, lpfLow = 0, lpfHigh = 0, lpfThru = 1, feedback = 0;
    Ub99Bank::ScaledValue unused;
    constexpr auto manual = Provenance::verifiedManual;
    return scale(0x01, Field::speed, { 0, 0, 100 }, slow) && std::abs(slow - 0.1f) < 0.001f
        && scale(0x02, Field::speed, { 70, 0, 100 }, knee) && std::abs(knee - 3.0f) < 0.001f
        && scale(0x01, Field::speed, { 100, 0, 100 }, fast) && std::abs(fast - 18.0f) < 0.01f
        && scale(0x01, Field::depth, { 100, 0, 100 }, depth) && std::abs(depth - 5.0f) < 0.001f
        && scale(0x01, Field::phase, { 1, 0, 1 }, reverse) && reverse == 180.0f
        && scale(0x01, Field::phase, { 0, 0, 1 }, normal) && normal == 0.0f
        && scale(0x01, Field::lowCut, { 0, 0, 100 }, thru) && thru == 0.0f
        && scale(0x01, Field::lowCut, { 100, 0, 100 }, cut) && std::abs(cut - 800.0f) < 0.1f
        && scale(0x01, Field::highCut, { 100, 0, 100 }, highCut) && std::abs(highCut - 800.0f) < 0.1f
        && scale(0x01, Field::wave, { 1, 0, 1, 2 }, wave) && wave == 3.0f
        && scale(0x01, Field::wave, { 0, 0, 1, 2 }, sine) && sine == 0.0f
        && scale(0x02, Field::sync, { 3, 0, 7 }, sync) && sync == 3.0f
        // Delay+Rev HPF/LPF: Thru and the 02R96 published endpoints are exact.
        && scale(0x2a, Field::highPass, { 0, 0, 104 }, hpfThru, manual) && hpfThru == 0.0f
        && scale(0x2a, Field::highPass, { 1, 0, 104 }, hpfLow, manual) && std::abs(hpfLow - 21.2f) < 0.01f
        && scale(0x2b, Field::highPass, { 104, 0, 104 }, hpfHigh, manual) && std::abs(hpfHigh - 8000.0f) < 0.5f
        && scale(0x2a, Field::highPass, { 29, 0, 104 }, hpfMid) && std::abs(hpfMid - 106.0f) < 0.01f
        && scale(0x2a, Field::lowPass, { 0, 0, 101 }, lpfLow, manual) && std::abs(lpfLow - 50.0f) < 0.01f
        && scale(0x2a, Field::lowPass, { 100, 0, 101 }, lpfHigh, manual) && std::abs(lpfHigh - 16000.0f) < 1.0f
        && scale(0x2a, Field::lowPass, { 101, 0, 101 }, lpfThru, manual) && lpfThru == 0.0f
        && scale(0x2a, Field::feedback, { 0, 0, 198 }, feedback, manual) && feedback == -99.0f
        && !Ub99Bank::scale(0x03, Field::speed, { 50, 0, 100 }, unused)
        && !Ub99Bank::scale(0x2a, Field::speed, { 50, 0, 100 }, unused)
        && !Ub99Bank::scale(0x01, Field::highPass, { 50, 0, 104 }, unused)
        && !Ub99Bank::scale(0x01, Field::depth, { 101, 0, 100 }, unused)
        && Ub99Bank::fieldKey(0, Field::depth) == "dly.tap1.depth"
        && Ub99Bank::fieldKey(-1, Field::highPass) == "dly.highPass"
        && Ub99Bank::fieldKey(-1, Field::reverbTime) == "rev.time";
}

bool testFieldImport()
{
    auto bytes = makeTestBank();
    constexpr int firstTapBase = 0x13;
    constexpr int secondTapBase = firstTapBase + 0x0b;
    const auto record = Ub99Bank::headerSize;
    write7BitParameter(bytes, record, firstTapBase + 4, 1);
    write7BitParameter(bytes, record, firstTapBase + 6, 70);
    write7BitParameter(bytes, record, firstTapBase + 7, 40);
    write7BitParameter(bytes, record, firstTapBase + 0, 50);
    write7BitParameter(bytes, record, firstTapBase + 1, 100);
    write7BitParameter(bytes, record, firstTapBase + 3, 1);
    write7BitParameter(bytes, record, 0x0b, 2); // W.F. = Saw Down
    write7BitParameter(bytes, record, secondTapBase + 10, 0);
    Ub99Bank bank;
    std::string error;
    MultiTapDelay::Parameters parameters;
    Ub99Bank::RawFields raw;
    if (!Ub99Bank::parse(bytes.data(), bytes.size(), bank, error)
        || !bank.getPatches().front().toMultiTapParameters(parameters, &raw)
        || raw.size() != MultiTapDelay::tapCount * 7)
        return false;
    const auto find = [&raw](int tap, Ub99Bank::Field field)
    {
        for (const auto& entry : raw)
            if (entry.tap == tap && entry.field == field) return entry.raw;
        return Ub99Bank::RawValue { -1 };
    };
    using Field = Ub99Bank::Field;
    const auto& tap = parameters.taps[0];
    return std::abs(tap.lfoRateHz - 3.0f) < 0.001f && std::abs(tap.lfoDepthMilliseconds - 2.0f) < 0.001f
        && tap.lfoPhaseDegrees == 180.0f && find(0, Field::speed).raw == 70 && find(0, Field::depth).raw == 40
        && find(0, Field::phase).raw == 1 && find(0, Field::phase).maximum == 1
        && std::abs(tap.lowCutHz - 20.0f * std::sqrt(40.0f)) < 0.01f && std::abs(tap.highCutHz - 800.0f) < 0.1f
        && tap.lfoWaveform == MultiTapDelay::Waveform::sawDown && find(0, Field::wave).auxiliary == 2
        && parameters.taps[1].lfoWaveform == MultiTapDelay::Waveform::sine
        && parameters.taps[1].lowCutHz == 0.0f && parameters.taps[1].highCutHz == 0.0f
        && parameters.taps[1].lfoSyncTap == 0 && find(1, Field::sync).maximum == 7;
}

// Short-delay modulation should make the dry+wet comb sweep, pulsing at the imported LFO rate.
bool testTremoloCho(const MultiTapDelay::Parameters& imported)
{
    const auto& tap = imported.taps[0];
    if (tap.delayMilliseconds != 0.0f || std::abs(tap.lfoRateHz - 1.84f) > 0.02f
        || std::abs(tap.lfoDepthMilliseconds - 5.0f) > 0.001f)
        return false;

    constexpr double sampleRate = 48000.0;
    constexpr int blockSize = 480;
    constexpr int blocks = 300;
    const auto render = [&](const MultiTapDelay::Parameters& parameters)
    {
        MultiTapDelay delay;
        delay.prepare(sampleRate, parameters);
        std::vector<float> left(blockSize), right(blockSize), envelope;
        std::size_t frame = 0;
        for (int block = 0; block < blocks; ++block)
        {
            for (int i = 0; i < blockSize; ++i, ++frame)
                left[static_cast<std::size_t>(i)] = right[static_cast<std::size_t>(i)]
                    = 0.25f * static_cast<float>(std::sin(2.0 * 3.14159265358979 * 1000.0
                                                          * static_cast<double>(frame) / sampleRate));
            float* channels[] { left.data(), right.data() };
            delay.process(channels, 2, 2, blockSize, parameters);
            double sum = 0;
            for (const auto sample : left)
                sum += static_cast<double>(sample) * sample;
            envelope.push_back(static_cast<float>(std::sqrt(sum / blockSize)));
        }
        envelope.erase(envelope.begin(), envelope.begin() + 50);
        return envelope;
    };

    auto still = imported;
    for (auto& stillTap : still.taps)
        stillTap.lfoDepthMilliseconds = 0.0f;
    const auto flat = render(still);
    const auto moving = render(imported);
    const auto [flatMin, flatMax] = std::minmax_element(flat.begin(), flat.end());
    const auto [movingMin, movingMax] = std::minmax_element(moving.begin(), moving.end());
    if (*flatMax > *flatMin * 1.05f || *movingMax < *movingMin * 1.5f)
        return false;

    // Envelope period in 10 ms blocks should match 1 / 1.84 Hz, about 54 blocks.
    float mean = 0;
    for (const auto value : moving)
        mean += value / static_cast<float>(moving.size());
    auto bestLag = 0;
    auto bestCorrelation = -1.0f;
    for (int lag = 20; lag <= 100; ++lag)
    {
        float correlation = 0;
        for (std::size_t i = 0; i + static_cast<std::size_t>(lag) < moving.size(); ++i)
            correlation += (moving[i] - mean) * (moving[i + static_cast<std::size_t>(lag)] - mean);
        if (correlation > bestCorrelation)
        {
            bestCorrelation = correlation;
            bestLag = lag;
        }
    }
    return std::abs(bestLag - 54) <= 3;
}

bool testBankFile(const char* path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;

    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(file)),
                                          std::istreambuf_iterator<char>());

    Ub99Bank bank;
    std::string error;
    if (!Ub99Bank::parse(bytes.data(), bytes.size(), bank, error))
        return false;

    auto supportedCount = 0;
    for (const auto& patch : bank.getPatches())
    {
        if (!patch.supportsEightTapDelay())
            continue;

        MultiTapDelay::Parameters parameters;
        if (!patch.toMultiTapParameters(parameters))
            return false;
        if (patch.name == "EMTC 2 1"
            && (parameters.routing != MultiTapDelay::Routing::series
                || std::abs(parameters.taps[0].delayMilliseconds - 360.2f) > 0.001f
                || parameters.taps[0].feedback != 0.45f
                || parameters.taps[0].pan != 0.0f
                || parameters.taps[1].level != 0.6f
                || std::abs(parameters.taps[0].lfoDepthMilliseconds - 1.05f) > 0.001f
                || std::abs(parameters.taps[0].lfoRateHz - 0.1f * std::pow(30.0f, 45.0f / 70.0f)) > 0.001f
                || parameters.taps[0].lfoPhaseDegrees != 0.0f
                || parameters.feedbackLowCutHz != 0.0f || parameters.feedbackHighCutHz != 0.0f))
            return false;
        if (patch.name == "TremoloCho" && !testTremoloCho(parameters))
            return false;
        ++supportedCount;
    }

    return supportedCount > 0;
}
}

int main(int argc, char** argv)
{
    if (!testBankParsingAndMapping(0x01, MultiTapDelay::Routing::parallel)
        || !testBankParsingAndMapping(0x02, MultiTapDelay::Routing::series))
    {
        std::cerr << "UB99 bank parsing/mapping test failed\n";
        return 1;
    }

    if (!testInvalidBankRejected())
    {
        std::cerr << "UB99 invalid bank rejection test failed\n";
        return 1;
    }

    if (!testUnsupportedAlgorithmRejected())
    {
        std::cerr << "UB99 unsupported algorithm test failed\n";
        return 1;
    }

    if (!testFieldScaling() || !testFieldImport())
    {
        std::cerr << "UB99 field scaling/import test failed\n";
        return 1;
    }

    for (auto argument = 1; argument < argc; ++argument)
    {
        if (!testBankFile(argv[argument]))
        {
            std::cerr << "UB99 bank fixture test failed\n";
            return 1;
        }
    }

    std::cout << "UB99 bank tests passed\n";
    return 0;
}
