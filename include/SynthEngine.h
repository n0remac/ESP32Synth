#pragma once

#include <driver/i2s.h>

#include "DelayEffect.h"
#include "ReverbEffect.h"
#include "SynthTypes.h"

class SynthEngine {
public:
    SynthEngine(int sampleRate, int blockFrames);

    void reset();
    void render(const SynthSettings &settings, int16_t *stereoOutput);

private:
    enum class EnvelopeStage : uint8_t {
        Idle,
        Attack,
        Decay,
        Sustain,
        Release
    };

    struct EnvelopeState {
        EnvelopeStage stage = EnvelopeStage::Idle;
        float level = 0.0F;
        float attackStep = 0.0F;
        float releaseStep = 0.0F;
    };

    float oscillatorValue(Waveform waveform, float phase) const;
    void beginEnvelopeAttack(
        EnvelopeState &state,
        const EnvelopeSettings &settings
    );
    void beginEnvelopeRelease(
        EnvelopeState &state,
        const EnvelopeSettings &settings
    );
    float advanceEnvelope(
        EnvelopeState &state,
        const EnvelopeSettings &settings
    );
    void updateFilter(float cutoffHz, float resonance);
    float processFilter(float input);

    int sampleRate_;
    int blockFrames_;
    DelayEffect delayEffect_;
    ReverbEffect reverbEffect_;
    float phases_[OSCILLATOR_COUNT] = {};
    float smoothedOscillatorLevels_[OSCILLATOR_COUNT] = {};
    EnvelopeState amplitudeEnvelope_;
    EnvelopeState filterEnvelope_;
    bool wasGateOpen_ = false;
    float smoothedMasterLevel_ = 0.0F;
    float smoothedCutoffHz_ = 18000.0F;
    float smoothedResonance_ = 0.0F;
    float smoothedFilterMix_ = 1.0F;

    float filterB0_ = 1.0F;
    float filterB1_ = 0.0F;
    float filterB2_ = 0.0F;
    float filterA1_ = 0.0F;
    float filterA2_ = 0.0F;
    float filterZ1_ = 0.0F;
    float filterZ2_ = 0.0F;
};
