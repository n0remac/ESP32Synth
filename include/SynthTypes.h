#pragma once

#include <Arduino.h>

constexpr size_t OSCILLATOR_COUNT = 4;
constexpr int8_t MIN_OSCILLATOR_OCTAVE = -2;
constexpr int8_t MAX_OSCILLATOR_OCTAVE = 1;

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

struct SynthSettings {
    OscillatorSettings oscillators[OSCILLATOR_COUNT];
    FilterSettings filter;
    EnvelopeSettings amplitudeEnvelope;
    float baseFrequencyHz;
    float masterLevel;
    bool gate;
};

SynthSettings makeDefaultSynthSettings();
const char *waveformName(Waveform waveform);
bool parseWaveform(const char *name, Waveform &waveform);
