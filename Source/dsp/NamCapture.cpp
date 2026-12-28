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
    static constexpr int block = 32;
    std::vector<float> src, dst;
    int latency = 0;
    double pad = 0;
    float previousDb = 0, gain = 1;
    bool failed = false, first = true;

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

        ratio = rate / hostRate;
        const int capacity = static_cast<int>(std::ceil(block * ratio)) + 2;
        src.resize(capacity);
        dst.resize(capacity);
        core->Reset(rate, capacity);
        if (ratio != 1)
        {
            const double delay = halfKernel + halfKernel / ratio;
            latency = static_cast<int>(std::ceil(delay));
            pad = latency - delay;
            const auto bandwidth = std::min(hostRate, rate) * 0.45;
            makeKernel(inputKernel, bandwidth / hostRate);
            makeKernel(outputKernel, bandwidth / rate);
        }
    }

    void render(const float* input, float* output, int count, float db)
    {
        db -= inputLevelDbu;
        const float target = !first && previousDb == db ? gain : std::pow(10.f, db / 20.f);
        if (first) gain = target;
        first = false;
        previousDb = db;
        const float step = (target - gain) / static_cast<float>(count);
        int frames[block];
        int used = 0;
        const auto start = hostIndex + 1;
        for (int i = 0; i < count; ++i)
        {
            gain += step;
            const float x = input[i] * gain;
            if (ratio == 1) { src[used++] = x; continue; }
            inputHistory[static_cast<std::size_t>(++hostIndex) % historySize] = x;
            while (static_cast<double>(coreIndex + used + 1) / ratio <= static_cast<double>(hostIndex))
            {
                const double t = static_cast<double>(coreIndex + used + 1) / ratio;
                src[used++] = interpolate(inputHistory, hostIndex, t - halfKernel - pad, inputKernel);
            }
            frames[i] = used;
        }
        gain = target;
        auto* in = src.data();
        auto* out = dst.data();
        if (used) core->process(&in, &out, used);
        if (ratio == 1) { std::copy_n(out, count, output); return; }
        // Publish only frames available at each host instant. This preserves causality
        // and prevents read-ahead from overwriting history for large rate ratios.
        int cursor = 0;
        for (int i = 0; i < count; ++i)
        {
            while (cursor < frames[i])
                outputHistory[static_cast<std::size_t>(++coreIndex) % historySize] = out[cursor++];
            output[i] = interpolate(outputHistory, coreIndex,
                                    static_cast<double>(start + i) * ratio - halfKernel, outputKernel);
        }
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
    std::atomic<Model*> published { nullptr };
    std::atomic<Model*> pins[2] { nullptr, nullptr };
    std::atomic<int> latency { 0 };
    int live = 0, fade = 0, length = 1, warm = 0;
    void unpin()
    {
        pins[0].store(nullptr);
        pins[1].store(nullptr);
        fade = warm = 0;
    }
    std::atomic<Model*> failedModel { nullptr };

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
            return model.get() != published.load() && model.get() != pins[0].load() && model.get() != pins[1].load();
        }), models.end());
    }

    std::string build()
    {
        failedModel.store(nullptr);
        try
        {
            if (saved.path.empty() && saved.relativePath.empty() && saved.json.empty())
            {
                latency.store(0);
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
                latency.store(pointer->latency);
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
            latency.store(0);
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
        // Keep the last good model running until its replacement is built.
        impl->pending = true;
        impl->restorePending.store(true, std::memory_order_release);
    }
    impl->wake.notify_one();
}

void NamCapture::prepare(double hostRate)
{
    std::lock_guard<std::mutex> lock(impl->mutex);
    impl->unpin();
    impl->length = std::max(1, static_cast<int>(hostRate * .01));
    impl->hostRate = hostRate;
    impl->pending = false;
    impl->build();
}

void NamCapture::finishPendingRestore()
{
    impl->unpin();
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

int NamCapture::latencySamples() const noexcept { return impl->latency.load(); }

void NamCapture::beginBlock()
{
    auto& state = *impl;
    auto* next = state.published.load();
    if (!next) { state.unpin(); return; }
    auto* old = state.pins[state.live].load();
    if (old == next || state.fade) return;
    // Each model stays in the same hazard slot throughout its lifetime in the renderer.
    const int spare = 1 - state.live;
    state.pins[spare].store(next);
    if (next != state.published.load()) { state.pins[spare].store(nullptr); return; }
    state.live = spare;
    if (old) { state.warm = next->latency; state.fade = state.length; }
}

void NamCapture::processBlock(const float* src, float* dst, int count, float driveDb, float referenceDbu)
{
    auto& state = *impl;
    auto run = [&](Model* model, float* out, int n)
    {
        if (!model || model->failed) { std::fill_n(out, n, 0.f); return; }
        model->render(src, out, n, driveDb + referenceDbu);
        for (int i = 0; i < n; ++i)
            if (!std::isfinite(out[i]))
            {
                model->failed = true;
                state.failedModel.store(model);
                std::fill(out + i, out + n, 0.f);
                break;
            }
    };
    while (count > 0)
    {
        const auto n = std::min(count, Model::block);
        float prior[Model::block];
        if (state.fade) run(state.pins[1-state.live].load(), prior, n);
        run(state.pins[state.live].load(), dst, n);
        for (int i = 0; i < n && state.fade; ++i)
        {
            if (state.warm) { --state.warm; dst[i] = prior[i]; continue; }
            const float t = 1.f - static_cast<float>(--state.fade) / static_cast<float>(state.length);
            dst[i] = prior[i] + t * (dst[i] - prior[i]);
            if (!state.fade) state.pins[1-state.live].store(nullptr);
        }
        src += n;
        dst += n;
        count -= n;
    }
}

float NamCapture::process(float x, float driveDb, float referenceDbu)
{
    float out;
    processBlock(&x, &out, 1, driveDb, referenceDbu);
    return out;
}

void NamCapture::endBlock()
{
    // Pins persist across callback boundaries so old audio remains available for a fade.
}
}
