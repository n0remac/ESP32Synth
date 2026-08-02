#pragma once

#include <stddef.h>
#include <stdint.h>

class ReverbEffect {
public:
    explicit ReverbEffect(int sampleRate);

    void reset();
    float process(
        float input,
        bool enabled,
        float roomSize,
        float damping,
        float mix
    );

private:
    static float clampUnit(float value);
    void clearBuffers();
    float processComb(
        float input,
        int16_t *buffer,
        size_t length,
        size_t &index,
        float &dampingState
    );
    static float processAllpass(
        float input,
        int16_t *buffer,
        size_t length,
        size_t &index
    );

    int sampleRate_;
    int16_t comb1_[1116] = {};
    int16_t comb2_[1188] = {};
    int16_t comb3_[1277] = {};
    int16_t comb4_[1356] = {};
    int16_t allpass1_[225] = {};
    int16_t allpass2_[556] = {};
    size_t combIndices_[4] = {};
    size_t allpassIndices_[2] = {};
    float dampingStates_[4] = {};
    float smoothedFeedback_ = 0.70F;
    float smoothedDamping_ = 0.35F;
    float smoothedMix_ = 0.0F;
    bool initialized_ = false;
    bool sleeping_ = true;
};
