#include "ReverbEffect.h"

#include <math.h>
#include <string.h>

namespace {

constexpr float PARAMETER_SMOOTH_SECONDS = 0.050F;
constexpr float REVERB_INPUT_GAIN = 0.22F;
constexpr float ALLPASS_FEEDBACK = 0.50F;
constexpr float SILENT_MIX_THRESHOLD = 0.0001F;

int16_t storeSample(float value) {
    if (value < -1.0F) {
        value = -1.0F;
    } else if (value > 1.0F) {
        value = 1.0F;
    }
    return static_cast<int16_t>(lrintf(value * 32767.0F));
}

}  // namespace

ReverbEffect::ReverbEffect(int sampleRate)
    : sampleRate_(sampleRate) {
    reset();
}

void ReverbEffect::clearBuffers() {
    memset(comb1_, 0, sizeof(comb1_));
    memset(comb2_, 0, sizeof(comb2_));
    memset(comb3_, 0, sizeof(comb3_));
    memset(comb4_, 0, sizeof(comb4_));
    memset(allpass1_, 0, sizeof(allpass1_));
    memset(allpass2_, 0, sizeof(allpass2_));
    memset(combIndices_, 0, sizeof(combIndices_));
    memset(allpassIndices_, 0, sizeof(allpassIndices_));
    memset(dampingStates_, 0, sizeof(dampingStates_));
}

void ReverbEffect::reset() {
    clearBuffers();
    smoothedFeedback_ = 0.70F;
    smoothedDamping_ = 0.35F;
    smoothedMix_ = 0.0F;
    initialized_ = false;
    sleeping_ = true;
}

float ReverbEffect::clampUnit(float value) {
    if (value < 0.0F) {
        return 0.0F;
    }
    if (value > 1.0F) {
        return 1.0F;
    }
    return value;
}

float ReverbEffect::processComb(
    float input,
    int16_t *buffer,
    size_t length,
    size_t &index,
    float &dampingState
) {
    const float output = static_cast<float>(buffer[index]) / 32768.0F;
    dampingState =
        output * (1.0F - smoothedDamping_) +
        dampingState * smoothedDamping_;
    buffer[index] = storeSample(
        input + dampingState * smoothedFeedback_
    );
    index = (index + 1) % length;
    return output;
}

float ReverbEffect::processAllpass(
    float input,
    int16_t *buffer,
    size_t length,
    size_t &index
) {
    const float delayed = static_cast<float>(buffer[index]) / 32768.0F;
    const float output = delayed - input;
    buffer[index] = storeSample(input + delayed * ALLPASS_FEEDBACK);
    index = (index + 1) % length;
    return output;
}

float ReverbEffect::process(
    float input,
    bool enabled,
    float roomSize,
    float damping,
    float mix
) {
    roomSize = clampUnit(roomSize);
    damping = clampUnit(damping);
    const float targetFeedback = 0.55F + roomSize * 0.35F;
    const float targetDamping = 0.05F + damping * 0.85F;
    const float targetMix = enabled ? clampUnit(mix) : 0.0F;
    const bool targetSilent = targetMix <= SILENT_MIX_THRESHOLD;

    // A bypassed reverb should cost no comb/all-pass processing. Besides
    // saving CPU, this keeps the audio task from starving input handling.
    if (targetSilent && sleeping_) {
        smoothedFeedback_ = targetFeedback;
        smoothedDamping_ = targetDamping;
        smoothedMix_ = 0.0F;
        initialized_ = true;
        return input;
    }
    if (!targetSilent) {
        sleeping_ = false;
    }

    if (!initialized_) {
        smoothedFeedback_ = targetFeedback;
        smoothedDamping_ = targetDamping;
        smoothedMix_ = targetMix;
        initialized_ = true;
    } else {
        const float coefficient =
            1.0F /
            (PARAMETER_SMOOTH_SECONDS * static_cast<float>(sampleRate_));
        smoothedFeedback_ +=
            coefficient * (targetFeedback - smoothedFeedback_);
        smoothedDamping_ +=
            coefficient * (targetDamping - smoothedDamping_);
        smoothedMix_ += coefficient * (targetMix - smoothedMix_);
    }

    // Preserve a click-free fade when bypassing, then discard the inaudible
    // tail and use the fast path on following samples.
    if (targetSilent && smoothedMix_ <= SILENT_MIX_THRESHOLD) {
        clearBuffers();
        smoothedFeedback_ = targetFeedback;
        smoothedDamping_ = targetDamping;
        smoothedMix_ = 0.0F;
        sleeping_ = true;
        return input;
    }

    const float reverbInput = input * REVERB_INPUT_GAIN;
    float wet = 0.0F;
    wet += processComb(
        reverbInput,
        comb1_,
        sizeof(comb1_) / sizeof(comb1_[0]),
        combIndices_[0],
        dampingStates_[0]
    );
    wet += processComb(
        reverbInput,
        comb2_,
        sizeof(comb2_) / sizeof(comb2_[0]),
        combIndices_[1],
        dampingStates_[1]
    );
    wet += processComb(
        reverbInput,
        comb3_,
        sizeof(comb3_) / sizeof(comb3_[0]),
        combIndices_[2],
        dampingStates_[2]
    );
    wet += processComb(
        reverbInput,
        comb4_,
        sizeof(comb4_) / sizeof(comb4_[0]),
        combIndices_[3],
        dampingStates_[3]
    );
    wet *= 0.25F;
    wet = processAllpass(
        wet,
        allpass1_,
        sizeof(allpass1_) / sizeof(allpass1_[0]),
        allpassIndices_[0]
    );
    wet = processAllpass(
        wet,
        allpass2_,
        sizeof(allpass2_) / sizeof(allpass2_[0]),
        allpassIndices_[1]
    );

    return input + smoothedMix_ * (wet - input);
}
