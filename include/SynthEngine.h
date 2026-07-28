#pragma once

#include <driver/i2s.h>

#include "SynthTypes.h"

class SynthEngine {
public:
    SynthEngine(int sampleRate, int blockFrames);

    void reset();
    void render(const SynthSettings &settings, int16_t *stereoOutput);

private:
    float oscillatorValue(Waveform waveform, float phase) const;
    void updateFilter(float cutoffHz, float resonance);
    float processFilter(float input);

    int sampleRate_;
    int blockFrames_;
    float phases_[OSCILLATOR_COUNT] = {};
    float smoothedOscillatorLevels_[OSCILLATOR_COUNT] = {};
    float gateEnvelope_ = 0.0F;
    bool wasGateOpen_ = false;
    float smoothedMasterLevel_ = 0.0F;
    float smoothedCutoffHz_ = 18000.0F;
    float smoothedResonance_ = 0.0F;

    float filterB0_ = 1.0F;
    float filterB1_ = 0.0F;
    float filterB2_ = 0.0F;
    float filterA1_ = 0.0F;
    float filterA2_ = 0.0F;
    float filterZ1_ = 0.0F;
    float filterZ2_ = 0.0F;
};
