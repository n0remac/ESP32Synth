#pragma once

#include <stddef.h>
#include <stdint.h>

class DelayEffect {
public:
    static constexpr float MAX_DELAY_MS = 600.0F;
    static constexpr size_t MAX_DELAY_SAMPLES = 26460;

    explicit DelayEffect(int sampleRate);

    void reset();
    float process(
        float input,
        bool enabled,
        float timeMs,
        float feedback,
        float mix
    );

private:
    static float clampUnit(float value);
    static float saturateFeedback(float value);
    void clearBuffer();

    int sampleRate_;
    size_t usableSamples_;
    int16_t buffer_[MAX_DELAY_SAMPLES] = {};
    size_t writeIndex_ = 0;
    float smoothedDelaySamples_ = 1.0F;
    float smoothedFeedback_ = 0.0F;
    float smoothedMix_ = 0.0F;
    bool initialized_ = false;
    bool sleeping_ = true;
};
