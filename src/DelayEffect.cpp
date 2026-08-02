#include "DelayEffect.h"

#include <math.h>
#include <string.h>

namespace {

constexpr float MAX_FEEDBACK = 0.90F;
constexpr float PARAMETER_SMOOTH_SECONDS = 0.030F;
constexpr float SILENT_MIX_THRESHOLD = 0.0001F;

}  // namespace

DelayEffect::DelayEffect(int sampleRate)
    : sampleRate_(sampleRate),
      usableSamples_(static_cast<size_t>(
          static_cast<float>(sampleRate) * MAX_DELAY_MS * 0.001F
      )) {
    if (usableSamples_ < 2) {
        usableSamples_ = 2;
    } else if (usableSamples_ > MAX_DELAY_SAMPLES) {
        usableSamples_ = MAX_DELAY_SAMPLES;
    }
    reset();
}

void DelayEffect::clearBuffer() {
    memset(buffer_, 0, sizeof(buffer_));
    writeIndex_ = 0;
}

void DelayEffect::reset() {
    clearBuffer();
    smoothedDelaySamples_ = 1.0F;
    smoothedFeedback_ = 0.0F;
    smoothedMix_ = 0.0F;
    initialized_ = false;
    sleeping_ = true;
}

float DelayEffect::clampUnit(float value) {
    if (value < 0.0F) {
        return 0.0F;
    }
    if (value > 1.0F) {
        return 1.0F;
    }
    return value;
}

float DelayEffect::saturateFeedback(float value) {
    const float magnitude = fabsf(value);
    if (magnitude <= 0.8F) {
        return value;
    }

    const float excess = magnitude - 0.8F;
    const float compressed = 0.8F + excess / (1.0F + 5.0F * excess);
    return value < 0.0F ? -compressed : compressed;
}

float DelayEffect::process(
    float input,
    bool enabled,
    float timeMs,
    float feedback,
    float mix
) {
    if (timeMs < 1.0F) {
        timeMs = 1.0F;
    } else if (timeMs > MAX_DELAY_MS) {
        timeMs = MAX_DELAY_MS;
    }
    feedback = fminf(fmaxf(feedback, 0.0F), MAX_FEEDBACK);
    const float targetMix = enabled ? clampUnit(mix) : 0.0F;
    const float targetDelaySamples = fminf(
        timeMs * 0.001F * static_cast<float>(sampleRate_),
        static_cast<float>(usableSamples_ - 1)
    );
    const bool targetSilent = targetMix <= SILENT_MIX_THRESHOLD;

    // Once the wet signal is inaudible, bypass the delay entirely. This is
    // important on the ESP32: walking this large ring buffer for a disabled
    // effect needlessly consumes the core that also services the ribbon.
    if (targetSilent && sleeping_) {
        smoothedDelaySamples_ = targetDelaySamples;
        smoothedFeedback_ = feedback;
        smoothedMix_ = 0.0F;
        initialized_ = true;
        return input;
    }
    if (!targetSilent) {
        sleeping_ = false;
    }

    if (!initialized_) {
        smoothedDelaySamples_ = targetDelaySamples;
        smoothedFeedback_ = feedback;
        smoothedMix_ = targetMix;
        initialized_ = true;
    } else {
        const float coefficient =
            1.0F /
            (PARAMETER_SMOOTH_SECONDS * static_cast<float>(sampleRate_));
        smoothedDelaySamples_ +=
            coefficient * (targetDelaySamples - smoothedDelaySamples_);
        smoothedFeedback_ +=
            coefficient * (feedback - smoothedFeedback_);
        smoothedMix_ += coefficient * (targetMix - smoothedMix_);
    }

    // Let an active effect fade smoothly to dry, then clear its history once
    // and enter the zero-cost bypass path above.
    if (targetSilent && smoothedMix_ <= SILENT_MIX_THRESHOLD) {
        clearBuffer();
        smoothedDelaySamples_ = targetDelaySamples;
        smoothedFeedback_ = feedback;
        smoothedMix_ = 0.0F;
        sleeping_ = true;
        return input;
    }

    float readPosition =
        static_cast<float>(writeIndex_) - smoothedDelaySamples_;
    while (readPosition < 0.0F) {
        readPosition += static_cast<float>(usableSamples_);
    }
    while (readPosition >= static_cast<float>(usableSamples_)) {
        readPosition -= static_cast<float>(usableSamples_);
    }

    const size_t firstIndex = static_cast<size_t>(readPosition);
    const size_t secondIndex = (firstIndex + 1) % usableSamples_;
    const float fraction = readPosition - static_cast<float>(firstIndex);
    const float first = static_cast<float>(buffer_[firstIndex]) / 32768.0F;
    const float second = static_cast<float>(buffer_[secondIndex]) / 32768.0F;
    const float delayed = first + fraction * (second - first);

    const float feedbackInput = saturateFeedback(
        input + delayed * smoothedFeedback_
    );
    const float stored = fminf(fmaxf(feedbackInput, -1.0F), 1.0F);
    buffer_[writeIndex_] = static_cast<int16_t>(lrintf(stored * 32767.0F));
    writeIndex_ = (writeIndex_ + 1) % usableSamples_;

    return input + smoothedMix_ * (delayed - input);
}
