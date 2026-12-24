#pragma once

#include "Ub99Bank.h"
#include "dsp/AmpEngine.h"
#include "dsp/SpxParameters.h"

#include <vector>

namespace spx
{
struct CombinedPatch
{
    bool serial = false;
    float delayLeftMs = 0, delayRightMs = 0, feedbackTimeMs = 0, feedback = 0;
    float mix = 0, balance = 0;
    float feedbackHighPassHz = 0, feedbackLowPassHz = 0;
    Values reverb {};
    Ub99Bank::RawFields rawFields;
};

struct AmpPatch
{
    amp::Values values {};
    // AMP / DIST MULTI only: modulation + reverb SPX values and the series delay.
    bool multi = false;
    Values effects {};
    float delayLeftMs = 0, delayRightMs = 0, delayTimeMs = 0, delayFeedback = 0, delayMix = 0;
    float delayLowCutHz = 0, delayHighCutHz = 0, delayHighRatio = 1;
    comp::Values compressor = comp::defaultValues(); // enabled only for MULTI imports
    Ub99Bank::RawFields rawFields;
};

bool supportsCombinedPatch(const Ub99Bank::Patch& patch);
bool mapCombinedPatch(const Ub99Bank::Patch& patch, CombinedPatch& result, std::string& error);
bool supportsPatch(const Ub99Bank::Patch& patch);
// rawFields receives the tracked Symphonic / Reverb + Symphonic fields when non-null.
bool mapPatch(const Ub99Bank::Patch& patch, Values& values, std::string& error,
              Ub99Bank::RawFields* rawFields = nullptr);
// Amp Simulator (0x08), AMP MULTI (0x37-0x3a), Distortion (0x2f) and DIST MULTI (0x3b-0x3e).
// MULTI patches also map the compressor, modulation, delay and reverb.
bool supportsAmpPatch(const Ub99Bank::Patch& patch);
bool mapAmpPatch(const Ub99Bank::Patch& patch, AmpPatch& result, std::string& error);
// Built-in patches encoded from scratch as raw UB99 records (they import like any .ub9 patch).
std::vector<Ub99Bank::Patch> factoryPatches();
constexpr std::size_t originalFactoryPatchCount = 13;
constexpr std::size_t songFactoryPatchCount = 20;
bool parseSysEx(const std::uint8_t* bytes, std::size_t size,
                std::vector<Ub99Bank::Patch>& patches, std::string& error);
}
