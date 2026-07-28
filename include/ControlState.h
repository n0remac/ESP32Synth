#pragma once

#include "SynthTypes.h"

class ControlState {
public:
    ControlState();

    SynthSettings snapshot();
    void applyWebSettings(const SynthSettings &settings);
    void setRibbon(float baseFrequencyHz, bool gate);
    Waveform cycleWaveform(size_t oscillatorIndex);

private:
    SynthSettings settings_;
    portMUX_TYPE mux_ = portMUX_INITIALIZER_UNLOCKED;
};

