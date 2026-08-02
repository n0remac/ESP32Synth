#include "SynthEngine.h"

#include <Arduino.h>
#include <math.h>

namespace {

constexpr float PHASE_CYCLE = 2.0F * PI;
constexpr float MIN_FILTER_CUTOFF_HZ = 40.0F;
constexpr float MAX_FILTER_CUTOFF_RATIO = 0.45F;
constexpr float MIN_FILTER_Q = 0.5F;
constexpr float MAX_FILTER_Q = 12.0F;
constexpr float MAX_FILTER_ENVELOPE_OCTAVES = 8.0F;

static_assert(
    SYNTH_MAX_DELAY_TIME_MS <= DelayEffect::MAX_DELAY_MS,
    "Synth delay setting exceeds the allocated delay buffer"
);

float limitOutput(float value) {
    const float magnitude = fabsf(value);
    if (magnitude <= 0.9F) {
        return value;
    }

    const float excess = magnitude - 0.9F;
    const float limited = 0.9F + excess / (1.0F + 10.0F * excess);
    return value < 0.0F ? -limited : limited;
}

}  // namespace

SynthEngine::SynthEngine(int sampleRate, int blockFrames)
    : sampleRate_(sampleRate),
      blockFrames_(blockFrames),
      delayEffect_(sampleRate),
      reverbEffect_(sampleRate) {
    reset();
}

void SynthEngine::reset() {
    for (size_t index = 0; index < OSCILLATOR_COUNT; ++index) {
        phases_[index] = 0.0F;
        smoothedOscillatorLevels_[index] = 0.0F;
    }

    amplitudeEnvelope_ = {};
    filterEnvelope_ = {};
    wasGateOpen_ = false;
    smoothedMasterLevel_ = 0.0F;
    smoothedFilterMix_ = 1.0F;
    filterZ1_ = 0.0F;
    filterZ2_ = 0.0F;
    delayEffect_.reset();
    reverbEffect_.reset();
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

void SynthEngine::beginEnvelopeAttack(
    EnvelopeState &state,
    const EnvelopeSettings &settings
) {
    const float attackSamples =
        settings.attackMs * 0.001F * static_cast<float>(sampleRate_);

    if (attackSamples <= 1.0F) {
        state.level = 1.0F;
        state.stage = EnvelopeStage::Decay;
        return;
    }

    state.attackStep = (1.0F - state.level) / attackSamples;
    state.stage = EnvelopeStage::Attack;
}

void SynthEngine::beginEnvelopeRelease(
    EnvelopeState &state,
    const EnvelopeSettings &settings
) {
    const float releaseSamples =
        settings.releaseMs * 0.001F * static_cast<float>(sampleRate_);

    if (releaseSamples <= 1.0F || state.level <= 0.0F) {
        state.level = 0.0F;
        state.stage = EnvelopeStage::Idle;
        return;
    }

    state.releaseStep = state.level / releaseSamples;
    state.stage = EnvelopeStage::Release;
}

float SynthEngine::advanceEnvelope(
    EnvelopeState &state,
    const EnvelopeSettings &settings
) {
    const float sustain = constrain(settings.sustainLevel, 0.0F, 1.0F);

    switch (state.stage) {
        case EnvelopeStage::Idle:
            state.level = 0.0F;
            break;
        case EnvelopeStage::Attack:
            state.level += state.attackStep;
            if (state.level >= 1.0F) {
                state.level = 1.0F;
                state.stage = EnvelopeStage::Decay;
            }
            break;
        case EnvelopeStage::Decay: {
            const float decaySamples =
                settings.decayMs * 0.001F * static_cast<float>(sampleRate_);
            if (decaySamples <= 1.0F || state.level <= sustain) {
                state.level = sustain;
                state.stage = EnvelopeStage::Sustain;
                break;
            }
            state.level -= (1.0F - sustain) / decaySamples;
            if (state.level <= sustain) {
                state.level = sustain;
                state.stage = EnvelopeStage::Sustain;
            }
            break;
        }
        case EnvelopeStage::Sustain:
            state.level = sustain;
            break;
        case EnvelopeStage::Release:
            state.level -= state.releaseStep;
            if (state.level <= 0.0F) {
                state.level = 0.0F;
                state.stage = EnvelopeStage::Idle;
            }
            break;
    }

    return state.level;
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
    if (settings.gate && !wasGateOpen_) {
        for (size_t index = 0; index < OSCILLATOR_COUNT; ++index) {
            phases_[index] = 0.0F;
        }
        beginEnvelopeAttack(
            amplitudeEnvelope_,
            settings.amplitudeEnvelope
        );
        beginEnvelopeAttack(filterEnvelope_, settings.filter.envelope);
    } else if (!settings.gate && wasGateOpen_) {
        beginEnvelopeRelease(
            amplitudeEnvelope_,
            settings.amplitudeEnvelope
        );
        beginEnvelopeRelease(filterEnvelope_, settings.filter.envelope);
    }
    wasGateOpen_ = settings.gate;

    const float envelopeDepth = constrain(
        settings.filter.envelopeAmount,
        0.0F,
        1.0F
    );
    const float cutoffOctaves =
        (filterEnvelope_.level - 1.0F) *
        envelopeDepth *
        MAX_FILTER_ENVELOPE_OCTAVES;
    const float modulatedCutoff =
        settings.filter.cutoffHz * powf(2.0F, cutoffOctaves);

    smoothedCutoffHz_ +=
        0.12F * (modulatedCutoff - smoothedCutoffHz_);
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

    const float masterCoefficient =
        1.0F / (0.015F * static_cast<float>(sampleRate_));
    const float oscillatorLevelCoefficient =
        1.0F / (0.010F * static_cast<float>(sampleRate_));
    const float filterMixCoefficient =
        1.0F / (0.005F * static_cast<float>(sampleRate_));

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
        const float filterMixTarget = settings.filter.enabled ? 1.0F : 0.0F;
        smoothedFilterMix_ +=
            filterMixCoefficient * (filterMixTarget - smoothedFilterMix_);
        const float filterOutput =
            mixedSample +
            smoothedFilterMix_ * (filteredSample - mixedSample);

        const float amplitudeEnvelope = advanceEnvelope(
            amplitudeEnvelope_,
            settings.amplitudeEnvelope
        );
        advanceEnvelope(filterEnvelope_, settings.filter.envelope);

        const float voiceOutput = filterOutput * amplitudeEnvelope;
        const DelaySettings &delay = settings.effects.delay;
        const float delayOutput = delayEffect_.process(
            voiceOutput,
            delay.enabled,
            delay.timeMs,
            delay.feedback,
            delay.mix
        );
        const ReverbSettings &reverb = settings.effects.reverb;
        const float reverbOutput = reverbEffect_.process(
            delayOutput,
            reverb.enabled,
            reverb.roomSize,
            reverb.damping,
            reverb.mix
        );

        smoothedMasterLevel_ +=
            masterCoefficient *
            (settings.masterLevel - smoothedMasterLevel_);
        const float output = limitOutput(
            reverbOutput * smoothedMasterLevel_
        );
        const int16_t sample =
            static_cast<int16_t>(output * 32767.0F);

        stereoOutput[frame * 2] = sample;
        stereoOutput[frame * 2 + 1] = sample;
    }
}
