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

struct FilterSettings {
    float cutoffHz;
    float resonance;
};

struct SynthSettings {
    OscillatorSettings oscillators[OSCILLATOR_COUNT];
    FilterSettings filter;
    float baseFrequencyHz;
    float masterLevel;
    bool gate;
};

SynthSettings makeDefaultSynthSettings();
const char *waveformName(Waveform waveform);
bool parseWaveform(const char *name, Waveform &waveform);

