#pragma once
#include <atomic>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace amp {
// UI issues odd numbered requests. Even numbers cancel. The audio thread
// owns counters and publishes each result as a single atomic snapshot.
class InputCheck {
public:
    struct Result {
        float left=0,right=0;
        int tenths=0;
        bool done() const { return tenths==100; }
    };
    void start() noexcept { request.store((request.load()+2u)|1u); }
    void cancel() noexcept { request.fetch_and(~1u); }
    Result result() const noexcept {
        auto bits=published.load();
        if(unsigned(bits>>32)!=request.load() || !(bits>>32&1)) return {};
        auto decode=[](std::uint64_t x){float v=float(x&4095)/4095; return v*v;};
        return {decode(bits),decode(bits>>12),int((bits>>24)&127)};
    }
    void prepare(double sr) noexcept {
        total=int(std::round(sr*10));
        seen=0;
    }
    void process(const float* l,const float* r,int count) noexcept {
        auto id=request.load();
        if(!(id&1) || total<=0) return;
        if(id!=seen) { seen=id; elapsed=0; peak[0]=peak[1]=0; }
        if(elapsed==total) return;
        int n=std::min(count,total-elapsed);
        for(int i=0;i<n;++i) {
            peak[0]=std::max(peak[0],std::abs(l[i]));
            peak[1]=std::max(peak[1],std::abs(r[i]));
        }
        elapsed+=n;
        auto encode=[](float x){return std::uint64_t(std::sqrt(std::min(1.f,x))*4095);};
        published.store((std::uint64_t(id)<<32) | ((std::uint64_t(elapsed)*100/total)<<24)
                        | (encode(peak[1])<<12) | encode(peak[0]));
    }
private:
    static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
    std::atomic<unsigned> request{0};
    std::atomic<std::uint64_t> published{0};
    unsigned seen=0;
    int elapsed=0,total=0;
    float peak[2]{};
};
}
