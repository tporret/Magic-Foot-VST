#include "NamCapture.h"
#include "SincKernel.h"

#include <NAM/get_dsp.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <thread>

namespace amp
{
static_assert(std::atomic<void*>::is_always_lock_free, "NAM handoff requires lock-free pointers");
namespace
{
constexpr std::size_t maximumJsonBytes = 32 * 1024 * 1024;

struct Model : dsp::SincKernel
{
    std::unique_ptr<nam::DSP> core;
    float inputLevelDbu = 12;
    double ratio = 1;
    std::int64_t hostIndex = -1, coreIndex = -1;
    std::array<float, historySize> inputHistory {}, outputHistory {};
    std::vector<float> inputKernel, outputKernel;
    bool failed = false;

    Model(const nlohmann::json& json, double hostRate)
    {
        core = nam::get_dsp(json, nam::DspLoadOptions { false });
        if (core->NumInputChannels() != 1 || core->NumOutputChannels() != 1)
            throw std::runtime_error("NAM Capture requires a mono-input, mono-output model.");
        auto rate = core->GetExpectedSampleRate();
        if (rate == NAM_UNKNOWN_EXPECTED_SAMPLE_RATE) rate = 48000;
        if (!std::isfinite(rate) || rate < 8000 || rate > 384000)
            throw std::runtime_error("Invalid NAM sample_rate (supported: 8000-384000 Hz).");
        if (core->HasInputLevel()) inputLevelDbu = static_cast<float>(core->GetInputLevel());
        if (!std::isfinite(inputLevelDbu))
            throw std::runtime_error("Invalid NAM input_level_dbu.");
        core->SetPrewarmOnReset(true);
        core->Reset(rate, 1);
        ratio = rate / hostRate;
        if (ratio != 1)
        {
            const auto bandwidth = std::min(hostRate, rate) * 0.45;
            makeKernel(inputKernel, bandwidth / hostRate);
            makeKernel(outputKernel, bandwidth / rate);
        }
    }

    float run(float x)
    {
        NAM_SAMPLE input = x, output = 0;
        auto* in = &input;
        auto* out = &output;
        core->process(&in, &out, 1);
        return static_cast<float>(output);
    }

    float process(float x)
    {
        if (ratio == 1) return run(x);
        ++hostIndex;
        inputHistory[static_cast<std::size_t>(hostIndex) % historySize] = x;
        // Integer sample indices avoid long-session accumulated phase drift.
        while (static_cast<double>(coreIndex + 1) / ratio <= static_cast<double>(hostIndex))
        {
            const auto time = static_cast<double>(coreIndex + 1) / ratio;
            const auto y = run(interpolate(inputHistory, hostIndex, time - halfKernel, inputKernel));
            ++coreIndex;
            outputHistory[static_cast<std::size_t>(coreIndex) % historySize] = y;
        }
        return interpolate(outputHistory, coreIndex,
                           static_cast<double>(hostIndex) * ratio - halfKernel, outputKernel);
    }
};

std::string readModel(const NamCapture::State& state)
{
    // Embedded state is authoritative: an edited/replaced external file must not change a saved tone.
    if (!state.json.empty())
    {
        if (state.json.size() > maximumJsonBytes) throw std::runtime_error("Embedded NAM model is too large.");
        return state.json;
    }
    for (const auto& path : { state.path, state.relativePath })
    {
        if (path.empty()) continue;
        std::ifstream stream(std::filesystem::u8path(path), std::ios::binary | std::ios::ate);
        if (!stream) continue;
        const auto size = stream.tellg();
        if (size <= 0 || size > static_cast<std::streamoff>(maximumJsonBytes))
            throw std::runtime_error("NAM file is empty or exceeds 32 MiB.");
        std::string text(static_cast<std::size_t>(size), '\0');
        stream.seekg(0);
        if (!stream.read(text.data(), size)) throw std::runtime_error("Could not read NAM file.");
        return text;
    }
    throw std::runtime_error("NAM file is missing and no embedded capture is available.");
}
}

struct NamCapture::Impl
{
    mutable std::mutex mutex;
    std::condition_variable wake;
    State saved;
    std::string message = "NO CAPTURE";
    double hostRate = 44100;
    bool pending = false, stopping = false;
    std::atomic<bool> restorePending { false };
    std::atomic<Model*> published { nullptr }, hazard { nullptr };
    std::atomic<Model*> failedModel { nullptr };
    Model* pinned = nullptr;
    std::vector<std::unique_ptr<Model>> models;
    std::thread worker;

    Impl() : worker([this] { work(); }) {}
    ~Impl()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
        }
        wake.notify_one();
        worker.join();
    }

    void reclaim()
    {
        models.erase(std::remove_if(models.begin(), models.end(), [this](const auto& model)
        {
            return model.get() != published.load() && model.get() != hazard.load();
        }), models.end());
    }

    std::string build()
    {
        failedModel.store(nullptr);
        try
        {
            if (saved.path.empty() && saved.relativePath.empty() && saved.json.empty())
            {
                published.store(nullptr);
                message = "NO CAPTURE";
            }
            else
            {
                auto text = readModel(saved);
                const auto json = nlohmann::json::parse(text);
                if (!json.is_object() || !json.contains("version") || !json.contains("architecture")
                    || !json.contains("config") || !json.at("config").is_object()
                    || !json.contains("weights") || !json.at("weights").is_array())
                    throw std::runtime_error("Invalid NAM model configuration.");
                for (const auto& weight : json.at("weights"))
                    if (!weight.is_number() || !std::isfinite(weight.get<float>()))
                        throw std::runtime_error("Invalid NAM model weight.");
                auto model = std::make_unique<Model>(json, hostRate);
                auto* pointer = model.get();
                models.push_back(std::move(model));
                saved.json = std::move(text);
                published.store(pointer);
                message = json.contains("sample_rate") ? "READY" : "READY (legacy rate: 48 kHz)";
            }
            reclaim();
            restorePending.store(false, std::memory_order_release);
            return {};
        }
        catch (const std::exception& error)
        {
            // Never play a previous capture under a new filename after a failed restore.
            published.store(nullptr);
            reclaim();
            message = std::string("NAM ERROR: ") + error.what();
            restorePending.store(false, std::memory_order_release);
            return message;
        }
    }

    void work()
    {
        std::unique_lock<std::mutex> lock(mutex);
        while (!stopping)
        {
            wake.wait_for(lock, std::chrono::milliseconds(100), [this] { return stopping || pending; });
            if (stopping) break;
            if (pending)
            {
                pending = false;
                build();
            }
            reclaim();
        }
    }
};

NamCapture::NamCapture() : impl(std::make_unique<Impl>()) {}
NamCapture::~NamCapture() = default;

std::string NamCapture::load(const State& state)
{
    std::lock_guard<std::mutex> lock(impl->mutex);
    impl->saved = state;
    impl->pending = false;
    return impl->build();
}

void NamCapture::restore(const State& state)
{
    {
        std::lock_guard<std::mutex> lock(impl->mutex);
        impl->saved = state;
        impl->message = "LOADING...";
        impl->published.store(nullptr);
        impl->pending = true;
        impl->restorePending.store(true, std::memory_order_release);
    }
    impl->wake.notify_one();
}

void NamCapture::prepare(double hostRate)
{
    std::lock_guard<std::mutex> lock(impl->mutex);
    impl->hostRate = hostRate;
    impl->pending = false;
    impl->build();
}

void NamCapture::finishPendingRestore()
{
    if (!impl->restorePending.load(std::memory_order_acquire))
        return;
    std::lock_guard<std::mutex> lock(impl->mutex);
    if (impl->pending)
    {
        impl->pending = false;
        impl->build();
    }
}

NamCapture::State NamCapture::state() const
{
    std::lock_guard<std::mutex> lock(impl->mutex);
    return impl->saved;
}

std::string NamCapture::path() const
{
    std::lock_guard<std::mutex> lock(impl->mutex);
    return impl->saved.path;
}

std::string NamCapture::status() const
{
    const auto* failed = impl->failedModel.load();
    if (failed != nullptr && failed == impl->published.load())
        return "NAM ERROR: non-finite model output (muted)";
    std::lock_guard<std::mutex> lock(impl->mutex);
    return impl->message;
}

void NamCapture::beginBlock()
{
    auto* pointer = impl->published.load();
    impl->hazard.store(pointer);
    impl->pinned = pointer == impl->published.load() ? pointer : nullptr;
}

float NamCapture::process(float input, float driveDb, float referenceDbu)
{
    if (impl->pinned == nullptr || impl->pinned->failed) return 0;
    const auto db = referenceDbu - impl->pinned->inputLevelDbu + driveDb;
    const auto output = impl->pinned->process(input * std::pow(10.0f, db / 20.0f));
    if (std::isfinite(output)) return output;
    impl->pinned->failed = true;
    impl->failedModel.store(impl->pinned);
    return 0;
}

void NamCapture::endBlock()
{
    impl->pinned = nullptr;
    impl->hazard.store(nullptr);
}
}
