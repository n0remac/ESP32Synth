#include "SynthEngine.h"

#include <Arduino.h>
#include <math.h>

namespace {

constexpr float PHASE_CYCLE = 2.0F * PI;
constexpr float MIN_FILTER_CUTOFF_HZ = 40.0F;
constexpr float MAX_FILTER_CUTOFF_RATIO = 0.45F;
constexpr float MIN_FILTER_Q = 0.5F;
constexpr float MAX_FILTER_Q = 12.0F;

}  // namespace

SynthEngine::SynthEngine(int sampleRate, int blockFrames)
    : sampleRate_(sampleRate),
      blockFrames_(blockFrames) {
    reset();
}

void SynthEngine::reset() {
    for (size_t index = 0; index < OSCILLATOR_COUNT; ++index) {
        phases_[index] = 0.0F;
        smoothedOscillatorLevels_[index] = 0.0F;
    }

    gateEnvelope_ = 0.0F;
    wasGateOpen_ = false;
    smoothedMasterLevel_ = 0.0F;
    filterZ1_ = 0.0F;
    filterZ2_ = 0.0F;
    updateFilter(smoothedCutoffHz_, smoothedResonance_);
}

float SynthEngine::oscillatorValue(
    Waveform waveform,
    float phase
) const {
    switch (waveform) {
        case Waveform::Sine:
            return sinf(phase);
        case Waveform::Triangle:
            return (2.0F / PI) * asinf(sinf(phase));
        case Waveform::Sawtooth:
            return (phase / PI) - 1.0F;
        case Waveform::Square:
            return phase < PI ? 1.0F : -1.0F;
        default:
            return 0.0F;
    }
}

void SynthEngine::updateFilter(float cutoffHz, float resonance) {
    const float maximumCutoff =
        static_cast<float>(sampleRate_) * MAX_FILTER_CUTOFF_RATIO;
    cutoffHz = constrain(cutoffHz, MIN_FILTER_CUTOFF_HZ, maximumCutoff);
    resonance = constrain(resonance, 0.0F, 1.0F);

    const float q =
        MIN_FILTER_Q + resonance * (MAX_FILTER_Q - MIN_FILTER_Q);
    const float omega =
        PHASE_CYCLE * cutoffHz / static_cast<float>(sampleRate_);
    const float cosine = cosf(omega);
    const float sine = sinf(omega);
    const float alpha = sine / (2.0F * q);

    const float a0 = 1.0F + alpha;
    filterB0_ = ((1.0F - cosine) * 0.5F) / a0;
    filterB1_ = (1.0F - cosine) / a0;
    filterB2_ = filterB0_;
    filterA1_ = (-2.0F * cosine) / a0;
    filterA2_ = (1.0F - alpha) / a0;
}

float SynthEngine::processFilter(float input) {
    const float output = filterB0_ * input + filterZ1_;
    filterZ1_ = filterB1_ * input - filterA1_ * output + filterZ2_;
    filterZ2_ = filterB2_ * input - filterA2_ * output;
    return output;
}

void SynthEngine::render(
    const SynthSettings &settings,
    int16_t *stereoOutput
) {
    smoothedCutoffHz_ +=
        0.12F * (settings.filter.cutoffHz - smoothedCutoffHz_);
    smoothedResonance_ +=
        0.12F * (settings.filter.resonance - smoothedResonance_);
    updateFilter(smoothedCutoffHz_, smoothedResonance_);

    float phaseIncrements[OSCILLATOR_COUNT] = {};
    float targetOscillatorLevels[OSCILLATOR_COUNT] = {};
    bool processOscillator[OSCILLATOR_COUNT] = {};
    float totalOscillatorLevel = 0.0F;

    for (size_t index = 0; index < OSCILLATOR_COUNT; ++index) {
        const OscillatorSettings &oscillator =
            settings.oscillators[index];
        const float targetLevel =
            oscillator.enabled ? oscillator.level : 0.0F;

        targetOscillatorLevels[index] = targetLevel;
        totalOscillatorLevel += targetLevel;

        // Continue processing briefly while a disabled oscillator fades out,
        // then remove it entirely from the sample loop.
        processOscillator[index] =
            targetLevel > 0.0001F ||
            smoothedOscillatorLevels_[index] > 0.0001F;

        if (processOscillator[index]) {
            const float frequency =
                settings.baseFrequencyHz * powf(2.0F, oscillator.octave);
            phaseIncrements[index] =
                PHASE_CYCLE * frequency / static_cast<float>(sampleRate_);
        }
    }

    const float mixerScale =
        totalOscillatorLevel > 1.0F ? 1.0F / totalOscillatorLevel : 1.0F;

    const float gateTarget = settings.gate ? 1.0F : 0.0F;
    const float masterCoefficient =
        1.0F / (0.015F * static_cast<float>(sampleRate_));
    const float oscillatorLevelCoefficient =
        1.0F / (0.010F * static_cast<float>(sampleRate_));

    // Match the previous firmware: reset phase at note-on and update the
    // click-suppression envelope once per 128-frame audio block.
    if (settings.gate && !wasGateOpen_) {
        for (size_t index = 0; index < OSCILLATOR_COUNT; ++index) {
            phases_[index] = 0.0F;
        }
    }
    gateEnvelope_ += 0.25F * (gateTarget - gateEnvelope_);
    wasGateOpen_ = settings.gate;

    for (int frame = 0; frame < blockFrames_; ++frame) {
        float mixedSample = 0.0F;

        for (size_t index = 0; index < OSCILLATOR_COUNT; ++index) {
            smoothedOscillatorLevels_[index] +=
                oscillatorLevelCoefficient *
                (
                    targetOscillatorLevels[index] -
                    smoothedOscillatorLevels_[index]
                );

            if (!processOscillator[index]) {
                continue;
            }

            mixedSample +=
                oscillatorValue(
                    settings.oscillators[index].waveform,
                    phases_[index]
                ) *
                smoothedOscillatorLevels_[index];

            phases_[index] += phaseIncrements[index];
            while (phases_[index] >= PHASE_CYCLE) {
                phases_[index] -= PHASE_CYCLE;
            }
        }

        mixedSample *= mixerScale;
        const float filteredSample = processFilter(mixedSample);

        smoothedMasterLevel_ +=
            masterCoefficient *
            (settings.masterLevel - smoothedMasterLevel_);

        const float output =
            constrain(
                filteredSample * gateEnvelope_ * smoothedMasterLevel_,
                -1.0F,
                1.0F
            );
        const int16_t sample =
            static_cast<int16_t>(output * 32767.0F);

        stereoOutput[frame * 2] = sample;
        stereoOutput[frame * 2 + 1] = sample;
    }
}
