#pragma once

#include <algorithm>
#include "voice_dsp.h"

namespace nk::talk {
constexpr int kToneMaxDb = 12;
constexpr int tone_min_db(bool stackchan) { return stackchan ? -6 : 0; }

inline float amplitude(float db) { return std::pow(10.0f, db / 20.0f); }

inline float tone_target(bool stackchan, int db) {
    return amplitude((stackchan ? -44.2f : -26.5f) + db);
}

inline float chain_gain(uint8_t m5, uint8_t mag, uint8_t reg) {
    return dsp::m5_gain(m5, mag) * dsp::dac_gain(reg);
}

inline dsp::ChainPlan voice_chain(uint8_t volume, uint8_t mag, bool limiter, bool stackchan) {
    return stackchan ? dsp::ChainPlan{volume, dsp::kDacRegUnity, 1} : dsp::plan_chain(volume, mag, limiter);
}

inline uint8_t chain_volume(uint8_t voice, uint8_t mag, bool limiter, bool stackchan, float target) {
    if (!voice) return 0;
    const float required = target / amplitude(-6);
    unsigned low = voice, high = 255;
    while (low < high) {
        const auto mid = (low + high) / 2;
        const auto plan = voice_chain(mid, mag, limiter, stackchan);
        if (chain_gain(plan.m5, mag, plan.reg32) >= required) high = mid;
        else low = mid + 1;
    }
    return low;
}

inline float tone_peak(float target, float actual) {
    return std::min(target / actual, amplitude(-1));
}

inline float voice_scale(const dsp::ChainPlan &voice, uint8_t mag, float actual) {
    const float normal = chain_gain(voice.m5, mag, voice.reg32);
    return std::min(1.0f, normal / actual);
}
}
