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

void ControlState::setRibbon(float baseFrequencyHz, bool gate) {
    portENTER_CRITICAL(&mux_);
    settings_.baseFrequencyHz = baseFrequencyHz;
    settings_.gate = gate;
    portEXIT_CRITICAL(&mux_);
}

void ControlState::setOscillator(
    size_t oscillatorIndex,
    const OscillatorSettings &settings
) {
    if (oscillatorIndex >= OSCILLATOR_COUNT) {
        return;
    }

    OscillatorSettings constrained = settings;
    if (static_cast<uint8_t>(constrained.waveform) >=
        static_cast<uint8_t>(Waveform::Count)) {
        constrained.waveform = Waveform::Sine;
    }
    constrained.octave = constrain(
        constrained.octave,
        MIN_OSCILLATOR_OCTAVE,
        MAX_OSCILLATOR_OCTAVE
    );
    constrained.level = constrain(
        constrained.level,
        SYNTH_MIN_LEVEL,
        SYNTH_MAX_OSCILLATOR_LEVEL
    );

    portENTER_CRITICAL(&mux_);
    settings_.oscillators[oscillatorIndex] = constrained;
    portEXIT_CRITICAL(&mux_);
}

void ControlState::setFilter(const FilterSettings &settings) {
    FilterSettings constrained = settings;
    constrained.cutoffHz = constrain(
        constrained.cutoffHz,
        SYNTH_MIN_FILTER_CUTOFF_HZ,
        SYNTH_MAX_FILTER_CUTOFF_HZ
    );
    constrained.resonance = constrain(
        constrained.resonance,
        SYNTH_MIN_LEVEL,
        1.0F
    );
    constrained.envelopeAmount = constrain(
        constrained.envelopeAmount,
        SYNTH_MIN_LEVEL,
        1.0F
    );
    constrained.envelope.attackMs = constrain(
        constrained.envelope.attackMs,
        SYNTH_MIN_LEVEL,
        SYNTH_MAX_ENVELOPE_TIME_MS
    );
    constrained.envelope.decayMs = constrain(
        constrained.envelope.decayMs,
        SYNTH_MIN_LEVEL,
        SYNTH_MAX_ENVELOPE_TIME_MS
    );
    constrained.envelope.sustainLevel = constrain(
        constrained.envelope.sustainLevel,
        SYNTH_MIN_LEVEL,
        1.0F
    );
    constrained.envelope.releaseMs = constrain(
        constrained.envelope.releaseMs,
        SYNTH_MIN_LEVEL,
        SYNTH_MAX_ENVELOPE_TIME_MS
    );

    portENTER_CRITICAL(&mux_);
    settings_.filter = constrained;
    portEXIT_CRITICAL(&mux_);
}

void ControlState::setAmplitudeEnvelope(const EnvelopeSettings &settings) {
    EnvelopeSettings constrained = settings;
    constrained.attackMs = constrain(
        constrained.attackMs,
        SYNTH_MIN_LEVEL,
        SYNTH_MAX_ENVELOPE_TIME_MS
    );
    constrained.decayMs = constrain(
        constrained.decayMs,
        SYNTH_MIN_LEVEL,
        SYNTH_MAX_ENVELOPE_TIME_MS
    );
    constrained.sustainLevel = constrain(
        constrained.sustainLevel,
        SYNTH_MIN_LEVEL,
        1.0F
    );
    constrained.releaseMs = constrain(
        constrained.releaseMs,
        SYNTH_MIN_LEVEL,
        SYNTH_MAX_ENVELOPE_TIME_MS
    );

    portENTER_CRITICAL(&mux_);
    settings_.amplitudeEnvelope = constrained;
    portEXIT_CRITICAL(&mux_);
}

void ControlState::setDelay(const DelaySettings &settings) {
    DelaySettings constrained = settings;
    constrained.timeMs = constrain(
        constrained.timeMs,
        SYNTH_MIN_DELAY_TIME_MS,
        SYNTH_MAX_DELAY_TIME_MS
    );
    constrained.feedback = constrain(
        constrained.feedback,
        SYNTH_MIN_LEVEL,
        SYNTH_MAX_DELAY_FEEDBACK
    );
    constrained.mix = constrain(
        constrained.mix,
        SYNTH_MIN_LEVEL,
        1.0F
    );

    portENTER_CRITICAL(&mux_);
    settings_.effects.delay = constrained;
    portEXIT_CRITICAL(&mux_);
}

void ControlState::setReverb(const ReverbSettings &settings) {
    ReverbSettings constrained = settings;
    constrained.roomSize = constrain(
        constrained.roomSize,
        SYNTH_MIN_LEVEL,
        1.0F
    );
    constrained.damping = constrain(
        constrained.damping,
        SYNTH_MIN_LEVEL,
        1.0F
    );
    constrained.mix = constrain(
        constrained.mix,
        SYNTH_MIN_LEVEL,
        1.0F
    );

    portENTER_CRITICAL(&mux_);
    settings_.effects.reverb = constrained;
    portEXIT_CRITICAL(&mux_);
}

void ControlState::setMasterLevel(float level) {
    portENTER_CRITICAL(&mux_);
    settings_.masterLevel = constrain(
        level,
        SYNTH_MIN_LEVEL,
        SYNTH_MAX_MASTER_LEVEL
    );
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
