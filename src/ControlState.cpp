#include "ControlState.h"

ControlState::ControlState()
    : settings_(makeDefaultSynthSettings()) {
}

SynthSettings ControlState::snapshot() {
    SynthSettings copy;

    portENTER_CRITICAL(&mux_);
    copy = settings_;
    portEXIT_CRITICAL(&mux_);

    return copy;
}

void ControlState::applyWebSettings(const SynthSettings &settings) {
    portENTER_CRITICAL(&mux_);

    for (size_t index = 0; index < OSCILLATOR_COUNT; ++index) {
        settings_.oscillators[index] = settings.oscillators[index];
    }
    settings_.filter = settings.filter;
    settings_.amplitudeEnvelope = settings.amplitudeEnvelope;
    settings_.masterLevel = settings.masterLevel;

    portEXIT_CRITICAL(&mux_);
}

void ControlState::setRibbon(float baseFrequencyHz, bool gate) {
    portENTER_CRITICAL(&mux_);
    settings_.baseFrequencyHz = baseFrequencyHz;
    settings_.gate = gate;
    portEXIT_CRITICAL(&mux_);
}

Waveform ControlState::cycleWaveform(size_t oscillatorIndex) {
    if (oscillatorIndex >= OSCILLATOR_COUNT) {
        return Waveform::Sine;
    }

    portENTER_CRITICAL(&mux_);
    const uint8_t next =
        (static_cast<uint8_t>(
            settings_.oscillators[oscillatorIndex].waveform
        ) + 1) %
        static_cast<uint8_t>(Waveform::Count);
    settings_.oscillators[oscillatorIndex].waveform =
        static_cast<Waveform>(next);
    const Waveform waveform =
        settings_.oscillators[oscillatorIndex].waveform;
    portEXIT_CRITICAL(&mux_);

    return waveform;
}
