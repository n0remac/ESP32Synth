#pragma once

#include <Arduino.h>

constexpr size_t OSCILLATOR_COUNT = 4;
constexpr int8_t MIN_OSCILLATOR_OCTAVE = -2;
constexpr int8_t MAX_OSCILLATOR_OCTAVE = 1;
constexpr float SYNTH_MIN_LEVEL = 0.0F;
constexpr float SYNTH_MAX_OSCILLATOR_LEVEL = 1.0F;
constexpr float SYNTH_MAX_MASTER_LEVEL = 0.5F;
constexpr float SYNTH_MIN_FILTER_CUTOFF_HZ = 40.0F;
constexpr float SYNTH_MAX_FILTER_CUTOFF_HZ = 18000.0F;
constexpr float SYNTH_MAX_ENVELOPE_TIME_MS = 5000.0F;
constexpr float SYNTH_MIN_DELAY_TIME_MS = 1.0F;
constexpr float SYNTH_MAX_DELAY_TIME_MS = 600.0F;
constexpr float SYNTH_MAX_DELAY_FEEDBACK = 0.90F;

enum class Waveform : uint8_t {
    Sine,
    Triangle,
    Sawtooth,
    Square,
    Count
};

struct OscillatorSettings {
    Waveform waveform;
    int8_t octave;
    float level;
    bool enabled;
};

struct EnvelopeSettings {
    float attackMs;
    float decayMs;
    float sustainLevel;
    float releaseMs;
};

struct FilterSettings {
    bool enabled;
    float cutoffHz;
    float resonance;
    float envelopeAmount;
    EnvelopeSettings envelope;
};

struct DelaySettings {
    bool enabled;
    float timeMs;
    float feedback;
    float mix;
};

struct ReverbSettings {
    bool enabled;
    float roomSize;
    float damping;
    float mix;
};

struct EffectsSettings {
    DelaySettings delay;
    ReverbSettings reverb;
};

struct SynthSettings {
    OscillatorSettings oscillators[OSCILLATOR_COUNT];
    FilterSettings filter;
    EnvelopeSettings amplitudeEnvelope;
    EffectsSettings effects;
    float baseFrequencyHz;
    float masterLevel;
    bool gate;
};

SynthSettings makeDefaultSynthSettings();
const char *waveformName(Waveform waveform);
bool parseWaveform(const char *name, Waveform &waveform);
