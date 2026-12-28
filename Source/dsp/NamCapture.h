#pragma once

#include <memory>
#include <string>

namespace amp
{
class NamCapture
{
public:
    struct State
    {
        std::string path, relativePath, json;
    };
    NamCapture();
    ~NamCapture();
    // Control-thread calls only. Host restores are built by the loader worker.
    std::string load(const State& state);
    void restore(const State& state);
    void prepare(double hostRate);
    // Non-realtime only: finish or wait for a pending restore before rendering.
    void finishPendingRestore();
    State state() const;
    std::string path() const;
    std::string status() const;

    // A bounded hazard-pointer pin; reclamation stays on the control/loader thread.
    // Report the padded round-trip delay (zero when rates match).
    int latencySamples() const noexcept;
    void beginBlock();
    void processBlock(const float* src, float* dst, int count, float driveDb, float referenceDbu);
    float process(float input, float driveDb, float referenceDbu);
    void endBlock();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};
}
