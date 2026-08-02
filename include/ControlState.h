#pragma once

#include "SynthTypes.h"

class ControlState {
public:
    ControlState();

    SynthSettings snapshot();
    void setRibbon(float baseFrequencyHz, bool gate);
    void setOscillator(
        size_t oscillatorIndex,
        const OscillatorSettings &settings
    );
    void setFilter(const FilterSettings &settings);
    void setAmplitudeEnvelope(const EnvelopeSettings &settings);
    void setDelay(const DelaySettings &settings);
    void setReverb(const ReverbSettings &settings);
    void setMasterLevel(float level);
    Waveform cycleWaveform(size_t oscillatorIndex);

private:
    SynthSettings settings_;
    portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
};
