#include "SynthTypes.h"

#include <string.h>

SynthSettings makeDefaultSynthSettings() {
    SynthSettings settings = {};

    settings.oscillators[0] = {
        Waveform::Sine,
        0,
        1.0F,
        true
    };
    settings.oscillators[1] = {
        Waveform::Triangle,
        -1,
        0.5F,
        false
    };
    settings.oscillators[2] = {
        Waveform::Sawtooth,
        -2,
        0.35F,
        false
    };
    settings.oscillators[3] = {
        Waveform::Square,
        1,
        0.2F,
        false
    };
    settings.filter.enabled = true;
    settings.filter.cutoffHz = 18000.0F;
    settings.filter.resonance = 0.0F;
    settings.filter.envelopeAmount = 0.5F;
    settings.filter.envelope = {
        20.0F,
        250.0F,
        0.3F,
        400.0F
    };
    settings.amplitudeEnvelope = {
        10.0F,
        150.0F,
        0.75F,
        300.0F
    };
    settings.effects.delay = {
        false,
        250.0F,
        0.35F,
        0.25F
    };
    settings.effects.reverb = {
        false,
        0.55F,
        0.35F,
        0.20F
    };
    settings.baseFrequencyHz = 110.0F;
    settings.masterLevel = 0.12F;
    settings.gate = false;

    return settings;
}

const char *waveformName(Waveform waveform) {
    switch (waveform) {
        case Waveform::Sine:
            return "sine";
        case Waveform::Triangle:
            return "triangle";
        case Waveform::Sawtooth:
            return "sawtooth";
        case Waveform::Square:
            return "square";
        default:
            return "unknown";
    }
}

bool parseWaveform(const char *name, Waveform &waveform) {
    if (name == nullptr) {
        return false;
    }

    if (strcasecmp(name, "sine") == 0) {
        waveform = Waveform::Sine;
        return true;
    }
    if (strcasecmp(name, "triangle") == 0) {
        waveform = Waveform::Triangle;
        return true;
    }
    if (strcasecmp(name, "sawtooth") == 0 || strcasecmp(name, "saw") == 0) {
        waveform = Waveform::Sawtooth;
        return true;
    }
    if (strcasecmp(name, "square") == 0) {
        waveform = Waveform::Square;
        return true;
    }

    return false;
}
