#include "TouchUi.h"

#include <Preferences.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

constexpr uint32_t TOUCH_CALIBRATION_VERSION = 4;
constexpr uint8_t TOUCH_ROTATION = 3;
constexpr uint32_t TOUCH_FALLBACK_POLL_MS = 100;
constexpr uint16_t TOUCH_PRESSURE_THRESHOLD = 300;
constexpr uint8_t TOUCH_RELEASE_GRACE_POLLS = 2;
// A full 480x320 ILI9488 redraw is relatively expensive over SPI. Leave an
// idle window between frames instead of trying to render at display-bus speed.
constexpr uint32_t UI_CONTROL_RENDER_INTERVAL_MS = 60;
constexpr uint32_t UI_IDLE_RENDER_INTERVAL_MS = 200;

constexpr int SCREEN_WIDTH = 480;
constexpr int HEADER_HEIGHT = 38;
constexpr int NAVIGATION_Y = 272;
constexpr int NAVIGATION_HEIGHT = 48;
constexpr int CONTENT_HEIGHT = NAVIGATION_Y - HEADER_HEIGHT;
constexpr int PITCH_SPRITE_WIDTH = 280;
constexpr int PITCH_SPRITE_HEIGHT = 50;
constexpr int PITCH_SPRITE_X = (SCREEN_WIDTH - PITCH_SPRITE_WIDTH) / 2;
constexpr int PITCH_SPRITE_Y = 80;

constexpr int SLIDER_LEFT = 120;
constexpr int SLIDER_WIDTH = 345;
constexpr int SLIDER_HIT_LEFT = 100;
constexpr int SLIDER_HIT_WIDTH = 380;
constexpr int SLIDER_ROW_HEIGHT = 44;
constexpr int CONTROL_SPRITE_WIDTH = SCREEN_WIDTH;
constexpr int CONTROL_SPRITE_HEIGHT = NAVIGATION_HEIGHT;
constexpr int NAVIGATION_COUNT = 5;

constexpr int FILTER_MAIN_Y[] = {90, 150, 210};
constexpr int ENVELOPE_Y[] = {90, 133, 176, 219};

constexpr const char *NAVIGATION_LABELS[] = {
    "HOME",
    "OSC",
    "FILTER",
    "AMP",
    "FX"
};

constexpr const char *WAVEFORM_LABELS[] = {
    "SINE",
    "TRI",
    "SAW",
    "SQR"
};

constexpr const char *OCTAVE_LABELS[] = {
    "-2",
    "-1",
    "0",
    "+1"
};

float clampUnit(float value) {
    if (value < 0.0F) {
        return 0.0F;
    }
    if (value > 1.0F) {
        return 1.0F;
    }
    return value;
}

float rounded(float value, float step) {
    return roundf(value / step) * step;
}

}  // namespace

TouchUi::TouchUi(
    TFT_eSPI &display,
    ControlState &controlState,
    uint8_t touchIrqPin
) : display_(display),
    controlState_(controlState),
    touchIrqPin_(touchIrqPin),
    pitchSprite_(&display),
    controlSprite_(&display) {
}

void TouchUi::begin(bool forceCalibration) {
    pinMode(touchIrqPin_, INPUT);

    Serial.println("Display: initializing ILI9488 at 20 MHz");
    display_.init();
    display_.setRotation(TOUCH_ROTATION);
    Serial.printf(
        "Display: initialized at %dx%d\n",
        display_.width(),
        display_.height()
    );

    display_.fillScreen(TFT_BLACK);

    pitchSprite_.setColorDepth(16);
    pitchSpriteReady_ =
        pitchSprite_.createSprite(PITCH_SPRITE_WIDTH, PITCH_SPRITE_HEIGHT) !=
        nullptr;
    Serial.printf(
        "Display: buffered pitch rendering %s\n",
        pitchSpriteReady_ ? "ready" : "unavailable"
    );

    // Controls only use a small fixed palette, so an 8-bit sprite avoids
    // visible erase/redraw phases while keeping the buffer under 24 KB.
    controlSprite_.setColorDepth(8);
    controlSpriteReady_ =
        controlSprite_.createSprite(
            CONTROL_SPRITE_WIDTH,
            CONTROL_SPRITE_HEIGHT
        ) != nullptr;
    Serial.printf(
        "Display: buffered control rendering %s\n",
        controlSpriteReady_ ? "ready" : "unavailable"
    );

    uint16_t calibration[5] = {};
    const bool hasCalibration = loadCalibration(calibration);
    if (forceCalibration || !hasCalibration) {
        calibrationPending_ = true;
        Serial.printf(
            "Touch: %s calibration scheduled after synth startup\n",
            forceCalibration ? "forced" : "first-time"
        );
    } else {
        display_.setTouch(calibration);
        touchReady_ = true;
        Serial.println("Touch: stored calibration loaded");
    }

    pageDirty_ = true;
}

bool TouchUi::loadCalibration(uint16_t *calibration) {
    Preferences preferences;
    // Open read-write so the namespace is created cleanly on first boot.
    if (!preferences.begin("synth-touch", false)) {
        return false;
    }

    const bool valid =
        preferences.getUInt("version", 0) == TOUCH_CALIBRATION_VERSION &&
        preferences.getUChar("rotation", 255) == TOUCH_ROTATION &&
        preferences.getBytesLength("calibration") ==
            sizeof(uint16_t) * 5;

    if (valid) {
        preferences.getBytes(
            "calibration",
            calibration,
            sizeof(uint16_t) * 5
        );
    }
    preferences.end();
    return valid;
}

void TouchUi::saveCalibration(const uint16_t *calibration) {
    Preferences preferences;
    if (!preferences.begin("synth-touch", false)) {
        return;
    }

    preferences.putUInt("version", TOUCH_CALIBRATION_VERSION);
    preferences.putUChar("rotation", TOUCH_ROTATION);
    preferences.putBytes(
        "calibration",
        calibration,
        sizeof(uint16_t) * 5
    );
    preferences.end();
}

void TouchUi::calibrateTouch(uint16_t *calibration) {
    display_.fillScreen(TFT_BLACK);
    display_.setTextColor(TFT_WHITE, TFT_BLACK);
    display_.setTextDatum(MC_DATUM);
    display_.setTextSize(2);
    display_.drawString("TOUCH CALIBRATION", SCREEN_WIDTH / 2, 95);
    display_.setTextSize(1);
    display_.drawString("Touch each highlighted corner", SCREEN_WIDTH / 2, 128);
    delay(800);
    display_.calibrateTouch(calibration, TFT_CYAN, TFT_BLACK, 15);
}

void TouchUi::runPendingCalibration() {
    if (!calibrationPending_) {
        return;
    }

    // This can wait indefinitely for touch input, so it runs from the UI task
    // only after the audio and ribbon tasks have already been started.
    calibrationPending_ = false;
    Serial.println("Touch: calibration started; touch each highlighted corner");

    uint16_t calibration[5] = {};
    calibrateTouch(calibration);
    display_.setTouch(calibration);
    saveCalibration(calibration);
    touchReady_ = true;
    touchDown_ = false;
    display_.fillScreen(TFT_BLACK);
    pageDirty_ = true;
    Serial.println("Touch: calibration saved");
}

bool TouchUi::envelopeEqual(
    const EnvelopeSettings &left,
    const EnvelopeSettings &right
) const {
    return
        left.attackMs == right.attackMs &&
        left.decayMs == right.decayMs &&
        left.sustainLevel == right.sustainLevel &&
        left.releaseMs == right.releaseMs;
}

bool TouchUi::controlsEqual(
    const SynthSettings &left,
    const SynthSettings &right
) const {
    for (size_t index = 0; index < OSCILLATOR_COUNT; ++index) {
        const OscillatorSettings &a = left.oscillators[index];
        const OscillatorSettings &b = right.oscillators[index];
        if (
            a.waveform != b.waveform ||
            a.octave != b.octave ||
            a.level != b.level ||
            a.enabled != b.enabled
        ) {
            return false;
        }
    }

    return
        left.filter.enabled == right.filter.enabled &&
        left.filter.cutoffHz == right.filter.cutoffHz &&
        left.filter.resonance == right.filter.resonance &&
        left.filter.envelopeAmount == right.filter.envelopeAmount &&
        envelopeEqual(left.filter.envelope, right.filter.envelope) &&
        envelopeEqual(left.amplitudeEnvelope, right.amplitudeEnvelope) &&
        left.effects.delay.enabled == right.effects.delay.enabled &&
        left.effects.delay.timeMs == right.effects.delay.timeMs &&
        left.effects.delay.feedback == right.effects.delay.feedback &&
        left.effects.delay.mix == right.effects.delay.mix &&
        left.effects.reverb.enabled == right.effects.reverb.enabled &&
        left.effects.reverb.roomSize == right.effects.reverb.roomSize &&
        left.effects.reverb.damping == right.effects.reverb.damping &&
        left.effects.reverb.mix == right.effects.reverb.mix &&
        left.masterLevel == right.masterLevel;
}

void TouchUi::update(
    uint32_t now,
    const SynthSettings &settings,
    float pitchHz,
    bool gate,
    const char *networkAddress
) {
    runPendingCalibration();

    SynthSettings visibleSettings = settings;
    uint16_t touchX = 0;
    uint16_t touchY = 0;
    const bool sampledTouch =
        touchReady_ && pollTouch(now, touchX, touchY);
    bool touched = sampledTouch;
    if (sampledTouch) {
        lastTouchX_ = touchX;
        lastTouchY_ = touchY;
        missedTouchPolls_ = 0;
    } else if (
        touchDown_ &&
        missedTouchPolls_ < TOUCH_RELEASE_GRACE_POLLS
    ) {
        // Resistive touch readings occasionally drop out during a light drag.
        // Briefly retain the last position instead of ending the gesture.
        ++missedTouchPolls_;
        touchX = lastTouchX_;
        touchY = lastTouchY_;
        touched = true;
    } else {
        missedTouchPolls_ = 0;
    }

    if (touched && !touchDown_) {
        handleTouchStart(touchX, touchY, visibleSettings);
    } else if (touched && activeSlider_ != Slider::None) {
        updateActiveSlider(touchX, visibleSettings);
    } else if (!touched) {
        activeSlider_ = Slider::None;
    }
    touchDown_ = touched;

    const bool settingsChanged =
        !hasLastSettings_ ||
        !controlsEqual(visibleSettings, lastSettings_);
    const bool pitchChanged =
        page_ == Page::Home && fabsf(pitchHz - lastPitchHz_) >= 0.5F;
    const bool gateChanged = page_ == Page::Home && gate != lastGate_;
    const bool performanceChanged = pitchChanged || gateChanged;
    const bool networkChanged =
        strncmp(
            networkAddress,
            lastNetworkAddress_,
            sizeof(lastNetworkAddress_)
        ) != 0;

    const uint32_t renderInterval = settingsChanged
        ? UI_CONTROL_RENDER_INTERVAL_MS
        : UI_IDLE_RENDER_INTERVAL_MS;
    const bool renderDue = now - lastRender_ >= renderInterval;
    bool rendered = false;
    if (pageDirty_) {
        draw(visibleSettings, pitchHz, gate, networkAddress);
        rendered = true;
        pageDirty_ = false;
    } else if (renderDue) {
        if (settingsChanged) {
            drawChangedSettings(lastSettings_, visibleSettings);
            rendered = true;
        }
        if (performanceChanged) {
            if (pitchChanged) {
                drawHomePitch(pitchHz);
            }
            if (gateChanged) {
                drawHomeGate(gate);
            }
            rendered = true;
        }
        if (networkChanged) {
            drawHeader(networkAddress);
            rendered = true;
        }
    }

    if (rendered) {
        lastSettings_ = visibleSettings;
        hasLastSettings_ = true;
        lastPitchHz_ = pitchHz;
        lastGate_ = gate;
        strncpy(
            lastNetworkAddress_,
            networkAddress,
            sizeof(lastNetworkAddress_) - 1
        );
        lastNetworkAddress_[sizeof(lastNetworkAddress_) - 1] = '\0';
        // Measure the quiet period from the end of this relatively slow SPI
        // transfer rather than from the beginning of the frame.
        lastRender_ = millis();
    }
}

void TouchUi::draw(
    const SynthSettings &settings,
    float pitchHz,
    bool gate,
    const char *networkAddress
) {
    drawHeader(networkAddress);
    drawNavigation();
    display_.fillRect(
        0,
        HEADER_HEIGHT,
        SCREEN_WIDTH,
        CONTENT_HEIGHT,
        TFT_BLACK
    );

    switch (page_) {
        case Page::Home:
            drawHome(settings, pitchHz, gate);
            break;
        case Page::Oscillator:
            drawOscillator(settings);
            break;
        case Page::Filter:
            drawFilter(settings);
            break;
        case Page::Amplitude:
            drawAmplitudeEnvelope(settings);
            break;
        case Page::Effects:
            drawEffects(settings);
            break;
    }
}

void TouchUi::drawHeader(const char *networkAddress) {
    if (controlSpriteReady_) {
        controlSprite_.fillSprite(TFT_NAVY);
        controlSprite_.setTextSize(1);
        controlSprite_.setTextColor(TFT_WHITE, TFT_NAVY);
        controlSprite_.setTextDatum(ML_DATUM);
        controlSprite_.drawString("SYNTHSUIT", 8, HEADER_HEIGHT / 2);
        controlSprite_.setTextDatum(MR_DATUM);
        controlSprite_.setTextColor(TFT_CYAN, TFT_NAVY);
        controlSprite_.drawString(
            networkAddress,
            SCREEN_WIDTH - 8,
            HEADER_HEIGHT / 2
        );
        controlSprite_.pushSprite(
            0,
            0,
            0,
            0,
            SCREEN_WIDTH,
            HEADER_HEIGHT
        );
        return;
    }

    display_.fillRect(0, 0, SCREEN_WIDTH, HEADER_HEIGHT, TFT_NAVY);
    display_.setTextSize(1);
    display_.setTextColor(TFT_WHITE, TFT_NAVY);
    display_.setTextDatum(ML_DATUM);
    display_.drawString("SYNTHSUIT", 8, HEADER_HEIGHT / 2);
    display_.setTextDatum(MR_DATUM);
    display_.setTextColor(TFT_CYAN, TFT_NAVY);
    display_.drawString(networkAddress, SCREEN_WIDTH - 8, HEADER_HEIGHT / 2);
}

void TouchUi::drawNavigation() {
    constexpr int navigationWidth = SCREEN_WIDTH / NAVIGATION_COUNT;
    for (int index = 0; index < NAVIGATION_COUNT; ++index) {
        drawButton(
            index * navigationWidth,
            NAVIGATION_Y,
            navigationWidth,
            NAVIGATION_HEIGHT,
            NAVIGATION_LABELS[index],
            static_cast<int>(page_) == index
        );
    }
}

void TouchUi::drawHome(
    const SynthSettings &settings,
    float pitchHz,
    bool gate
) {
    display_.setTextDatum(MC_DATUM);
    display_.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    display_.setTextSize(1);
    display_.drawString("RIBBON PITCH", SCREEN_WIDTH / 2, 62);
    drawHomePitch(pitchHz);
    drawHomeGate(gate);

    char masterText[16];
    snprintf(
        masterText,
        sizeof(masterText),
        "%d%%",
        static_cast<int>(roundf(settings.masterLevel * 200.0F))
    );
    drawSlider(
        215,
        "MASTER",
        masterText,
        settings.masterLevel / SYNTH_MAX_MASTER_LEVEL
    );
}

void TouchUi::drawHomePitch(float pitchHz) {
    char pitchText[24];
    snprintf(pitchText, sizeof(pitchText), "%.1f Hz", pitchHz);

    if (pitchSpriteReady_) {
        pitchSprite_.fillSprite(TFT_BLACK);
        pitchSprite_.setTextDatum(MC_DATUM);
        pitchSprite_.setTextColor(TFT_CYAN, TFT_BLACK);
        pitchSprite_.setTextSize(4);
        pitchSprite_.drawString(
            pitchText,
            PITCH_SPRITE_WIDTH / 2,
            PITCH_SPRITE_HEIGHT / 2
        );
        pitchSprite_.pushSprite(PITCH_SPRITE_X, PITCH_SPRITE_Y);
        return;
    }

    display_.fillRect(
        PITCH_SPRITE_X,
        PITCH_SPRITE_Y,
        PITCH_SPRITE_WIDTH,
        PITCH_SPRITE_HEIGHT,
        TFT_BLACK
    );
    display_.setTextDatum(MC_DATUM);
    display_.setTextColor(TFT_CYAN, TFT_BLACK);
    display_.setTextSize(4);
    display_.drawString(pitchText, SCREEN_WIDTH / 2, 105);
}

void TouchUi::drawHomeGate(bool gate) {
    drawButton(
        165,
        145,
        150,
        42,
        gate ? "PLAYING" : "RELEASED",
        gate
    );
}

void TouchUi::drawOscillator(const SynthSettings &settings) {
    for (size_t index = 0; index < OSCILLATOR_COUNT; ++index) {
        char label[4];
        snprintf(label, sizeof(label), "%u", static_cast<unsigned>(index + 1));
        drawButton(
            12 + static_cast<int>(index) * 62,
            48,
            56,
            38,
            label,
            selectedOscillator_ == index
        );
    }

    const OscillatorSettings &oscillator =
        settings.oscillators[selectedOscillator_];
    drawButton(
        330,
        48,
        138,
        38,
        oscillator.enabled ? "ENABLED" : "MUTED",
        oscillator.enabled
    );

    for (int index = 0; index < 4; ++index) {
        drawButton(
            12 + index * 115,
            105,
            105,
            40,
            WAVEFORM_LABELS[index],
            static_cast<int>(oscillator.waveform) == index
        );
        drawButton(
            12 + index * 115,
            160,
            105,
            40,
            OCTAVE_LABELS[index],
            oscillator.octave == index + MIN_OSCILLATOR_OCTAVE
        );
    }

    char levelText[16];
    snprintf(
        levelText,
        sizeof(levelText),
        "%d%%",
        static_cast<int>(roundf(oscillator.level * 100.0F))
    );
    drawSlider(218, "LEVEL", levelText, oscillator.level);
}

void TouchUi::drawFilter(const SynthSettings &settings) {
    drawButton(12, 48, 130, 38, "MAIN", !showFilterEnvelope_);
    drawButton(150, 48, 130, 38, "ENV", showFilterEnvelope_);
    drawButton(
        330,
        48,
        138,
        38,
        settings.filter.enabled ? "ENABLED" : "BYPASS",
        settings.filter.enabled
    );

    if (showFilterEnvelope_) {
        drawEnvelope(settings.filter.envelope);
        return;
    }

    for (int index = 0; index < 3; ++index) {
        drawFilterSlider(settings.filter, index);
    }
}

void TouchUi::drawAmplitudeEnvelope(const SynthSettings &settings) {
    display_.setTextDatum(MC_DATUM);
    display_.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    display_.setTextSize(1);
    display_.drawString("AMPLITUDE ENVELOPE", SCREEN_WIDTH / 2, 58);
    drawEnvelope(settings.amplitudeEnvelope);
}

void TouchUi::drawEffects(const SynthSettings &settings) {
    drawButton(12, 48, 130, 38, "DELAY", !showReverb_);
    drawButton(150, 48, 130, 38, "REVERB", showReverb_);

    if (showReverb_) {
        drawButton(
            330,
            48,
            138,
            38,
            settings.effects.reverb.enabled ? "ENABLED" : "BYPASS",
            settings.effects.reverb.enabled
        );
        for (int index = 0; index < 3; ++index) {
            drawReverbSlider(settings.effects.reverb, index);
        }
        return;
    }

    drawButton(
        330,
        48,
        138,
        38,
        settings.effects.delay.enabled ? "ENABLED" : "BYPASS",
        settings.effects.delay.enabled
    );
    for (int index = 0; index < 3; ++index) {
        drawDelaySlider(settings.effects.delay, index);
    }
}

void TouchUi::drawDelaySlider(const DelaySettings &delay, int index) {
    if (index == 0) {
        char valueText[20];
        snprintf(valueText, sizeof(valueText), "%.0f ms", delay.timeMs);
        const float normalized = sqrtf(
            clampUnit(
                (delay.timeMs - SYNTH_MIN_DELAY_TIME_MS) /
                (SYNTH_MAX_DELAY_TIME_MS - SYNTH_MIN_DELAY_TIME_MS)
            )
        );
        drawSlider(FILTER_MAIN_Y[index], "TIME", valueText, normalized);
        return;
    }

    const float value = index == 1 ? delay.feedback : delay.mix;
    char valueText[16];
    snprintf(
        valueText,
        sizeof(valueText),
        "%d%%",
        static_cast<int>(roundf(value * 100.0F))
    );
    drawSlider(
        FILTER_MAIN_Y[index],
        index == 1 ? "FEEDBACK" : "MIX",
        valueText,
        index == 1 ? value / SYNTH_MAX_DELAY_FEEDBACK : value
    );
}

void TouchUi::drawReverbSlider(const ReverbSettings &reverb, int index) {
    const float values[] = {
        reverb.roomSize,
        reverb.damping,
        reverb.mix
    };
    static const char *labels[] = {
        "ROOM",
        "DAMPING",
        "MIX"
    };
    char valueText[16];
    snprintf(
        valueText,
        sizeof(valueText),
        "%d%%",
        static_cast<int>(roundf(values[index] * 100.0F))
    );
    drawSlider(
        FILTER_MAIN_Y[index],
        labels[index],
        valueText,
        values[index]
    );
}

void TouchUi::drawEnvelope(const EnvelopeSettings &envelope) {
    for (int index = 0; index < 4; ++index) {
        drawEnvelopeSlider(envelope, index);
    }
}

void TouchUi::drawEnvelopeSlider(
    const EnvelopeSettings &envelope,
    int index
) {
    static const char *labels[] = {
        "ATTACK",
        "DECAY",
        "SUSTAIN",
        "RELEASE"
    };
    const float values[] = {
        envelope.attackMs,
        envelope.decayMs,
        envelope.sustainLevel,
        envelope.releaseMs
    };

    char valueText[20];
    float position;
    if (index == 2) {
        snprintf(
            valueText,
            sizeof(valueText),
            "%d%%",
            static_cast<int>(roundf(values[index] * 100.0F))
        );
        position = values[index];
    } else {
        if (values[index] >= 1000.0F) {
            snprintf(
                valueText,
                sizeof(valueText),
                "%.2f s",
                values[index] / 1000.0F
            );
        } else {
            snprintf(
                valueText,
                sizeof(valueText),
                "%.0f ms",
                values[index]
            );
        }
        position = envelopeTimeToSlider(values[index]);
    }
    drawSlider(ENVELOPE_Y[index], labels[index], valueText, position);
}

void TouchUi::drawFilterSlider(const FilterSettings &filter, int index) {
    if (index == 0) {
        char cutoffText[20];
        if (filter.cutoffHz >= 1000.0F) {
            snprintf(
                cutoffText,
                sizeof(cutoffText),
                "%.2f kHz",
                filter.cutoffHz / 1000.0F
            );
        } else {
            snprintf(
                cutoffText,
                sizeof(cutoffText),
                "%.0f Hz",
                filter.cutoffHz
            );
        }
        const float position =
            logf(filter.cutoffHz / SYNTH_MIN_FILTER_CUTOFF_HZ) /
            logf(SYNTH_MAX_FILTER_CUTOFF_HZ / SYNTH_MIN_FILTER_CUTOFF_HZ);
        drawSlider(FILTER_MAIN_Y[index], "CUTOFF", cutoffText, position);
        return;
    }

    char valueText[16];
    const float value = index == 1 ? filter.resonance : filter.envelopeAmount;
    snprintf(
        valueText,
        sizeof(valueText),
        "%d%%",
        static_cast<int>(roundf(value * 100.0F))
    );
    drawSlider(
        FILTER_MAIN_Y[index],
        index == 1 ? "RESONANCE" : "ENV AMT",
        valueText,
        value
    );
}

void TouchUi::drawChangedSettings(
    const SynthSettings &previous,
    const SynthSettings &current
) {
    if (page_ == Page::Home) {
        if (previous.masterLevel != current.masterLevel) {
            char masterText[16];
            snprintf(
                masterText,
                sizeof(masterText),
                "%d%%",
                static_cast<int>(roundf(current.masterLevel * 200.0F))
            );
            drawSlider(
                215,
                "MASTER",
                masterText,
                current.masterLevel / SYNTH_MAX_MASTER_LEVEL
            );
        }
        return;
    }

    if (page_ == Page::Oscillator) {
        const OscillatorSettings &oldOscillator =
            previous.oscillators[selectedOscillator_];
        const OscillatorSettings &newOscillator =
            current.oscillators[selectedOscillator_];

        if (oldOscillator.enabled != newOscillator.enabled) {
            drawButton(
                330,
                48,
                138,
                38,
                newOscillator.enabled ? "ENABLED" : "MUTED",
                newOscillator.enabled
            );
        }
        if (oldOscillator.waveform != newOscillator.waveform) {
            const int oldIndex = static_cast<int>(oldOscillator.waveform);
            const int newIndex = static_cast<int>(newOscillator.waveform);
            drawButton(
                12 + oldIndex * 115,
                105,
                105,
                40,
                WAVEFORM_LABELS[oldIndex],
                false
            );
            drawButton(
                12 + newIndex * 115,
                105,
                105,
                40,
                WAVEFORM_LABELS[newIndex],
                true
            );
        }
        if (oldOscillator.octave != newOscillator.octave) {
            const int oldIndex =
                oldOscillator.octave - MIN_OSCILLATOR_OCTAVE;
            const int newIndex =
                newOscillator.octave - MIN_OSCILLATOR_OCTAVE;
            drawButton(
                12 + oldIndex * 115,
                160,
                105,
                40,
                OCTAVE_LABELS[oldIndex],
                false
            );
            drawButton(
                12 + newIndex * 115,
                160,
                105,
                40,
                OCTAVE_LABELS[newIndex],
                true
            );
        }
        if (oldOscillator.level != newOscillator.level) {
            char levelText[16];
            snprintf(
                levelText,
                sizeof(levelText),
                "%d%%",
                static_cast<int>(roundf(newOscillator.level * 100.0F))
            );
            drawSlider(218, "LEVEL", levelText, newOscillator.level);
        }
        return;
    }

    if (page_ == Page::Filter) {
        if (previous.filter.enabled != current.filter.enabled) {
            drawButton(
                330,
                48,
                138,
                38,
                current.filter.enabled ? "ENABLED" : "BYPASS",
                current.filter.enabled
            );
        }

        if (showFilterEnvelope_) {
            const EnvelopeSettings &oldEnvelope = previous.filter.envelope;
            const EnvelopeSettings &newEnvelope = current.filter.envelope;
            const bool changed[] = {
                oldEnvelope.attackMs != newEnvelope.attackMs,
                oldEnvelope.decayMs != newEnvelope.decayMs,
                oldEnvelope.sustainLevel != newEnvelope.sustainLevel,
                oldEnvelope.releaseMs != newEnvelope.releaseMs
            };
            for (int index = 0; index < 4; ++index) {
                if (changed[index]) {
                    drawEnvelopeSlider(newEnvelope, index);
                }
            }
            return;
        }

        const bool changed[] = {
            previous.filter.cutoffHz != current.filter.cutoffHz,
            previous.filter.resonance != current.filter.resonance,
            previous.filter.envelopeAmount != current.filter.envelopeAmount
        };
        for (int index = 0; index < 3; ++index) {
            if (changed[index]) {
                drawFilterSlider(current.filter, index);
            }
        }
        return;
    }

    if (page_ == Page::Effects) {
        if (showReverb_) {
            const ReverbSettings &oldReverb = previous.effects.reverb;
            const ReverbSettings &newReverb = current.effects.reverb;
            if (oldReverb.enabled != newReverb.enabled) {
                drawButton(
                    330,
                    48,
                    138,
                    38,
                    newReverb.enabled ? "ENABLED" : "BYPASS",
                    newReverb.enabled
                );
            }
            const bool changed[] = {
                oldReverb.roomSize != newReverb.roomSize,
                oldReverb.damping != newReverb.damping,
                oldReverb.mix != newReverb.mix
            };
            for (int index = 0; index < 3; ++index) {
                if (changed[index]) {
                    drawReverbSlider(newReverb, index);
                }
            }
            return;
        }

        const DelaySettings &oldDelay = previous.effects.delay;
        const DelaySettings &newDelay = current.effects.delay;
        if (oldDelay.enabled != newDelay.enabled) {
            drawButton(
                330,
                48,
                138,
                38,
                newDelay.enabled ? "ENABLED" : "BYPASS",
                newDelay.enabled
            );
        }
        const bool changed[] = {
            oldDelay.timeMs != newDelay.timeMs,
            oldDelay.feedback != newDelay.feedback,
            oldDelay.mix != newDelay.mix
        };
        for (int index = 0; index < 3; ++index) {
            if (changed[index]) {
                drawDelaySlider(newDelay, index);
            }
        }
        return;
    }

    const EnvelopeSettings &oldEnvelope = previous.amplitudeEnvelope;
    const EnvelopeSettings &newEnvelope = current.amplitudeEnvelope;
    const bool changed[] = {
        oldEnvelope.attackMs != newEnvelope.attackMs,
        oldEnvelope.decayMs != newEnvelope.decayMs,
        oldEnvelope.sustainLevel != newEnvelope.sustainLevel,
        oldEnvelope.releaseMs != newEnvelope.releaseMs
    };
    for (int index = 0; index < 4; ++index) {
        if (changed[index]) {
            drawEnvelopeSlider(newEnvelope, index);
        }
    }
}

void TouchUi::drawButton(
    int x,
    int y,
    int width,
    int height,
    const char *label,
    bool selected
) {
    const uint16_t background = selected ? TFT_DARKCYAN : TFT_DARKGREY;
    const uint16_t foreground = selected ? TFT_WHITE : TFT_LIGHTGREY;

    if (controlSpriteReady_) {
        controlSprite_.fillSprite(background);
        controlSprite_.drawRect(
            0,
            0,
            width,
            height,
            selected ? TFT_CYAN : TFT_LIGHTGREY
        );
        controlSprite_.setTextDatum(MC_DATUM);
        controlSprite_.setTextColor(foreground, background);
        controlSprite_.setTextSize(1);
        controlSprite_.drawString(label, width / 2, height / 2);
        controlSprite_.pushSprite(x, y, 0, 0, width, height);
        return;
    }

    display_.fillRect(x, y, width, height, background);
    display_.drawRect(
        x,
        y,
        width,
        height,
        selected ? TFT_CYAN : TFT_LIGHTGREY
    );
    display_.setTextDatum(MC_DATUM);
    display_.setTextColor(foreground, background);
    display_.setTextSize(1);
    display_.drawString(label, x + width / 2, y + height / 2);
}

void TouchUi::drawSlider(
    int y,
    const char *label,
    const char *value,
    float normalized
) {
    normalized = clampUnit(normalized);

    if (controlSpriteReady_) {
        controlSprite_.fillSprite(TFT_BLACK);
        controlSprite_.setTextSize(1);
        controlSprite_.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
        controlSprite_.setTextDatum(ML_DATUM);
        controlSprite_.drawString(label, 8, 17);
        controlSprite_.setTextDatum(MR_DATUM);
        controlSprite_.setTextColor(TFT_WHITE, TFT_BLACK);
        controlSprite_.drawString(value, SCREEN_WIDTH - 10, 8);

        constexpr int trackY = 25;
        controlSprite_.fillRect(
            SLIDER_LEFT,
            trackY,
            SLIDER_WIDTH,
            5,
            TFT_DARKGREY
        );
        const int filledWidth = static_cast<int>(normalized * SLIDER_WIDTH);
        if (filledWidth > 0) {
            controlSprite_.fillRect(
                SLIDER_LEFT,
                trackY,
                filledWidth,
                5,
                TFT_CYAN
            );
        }
        const int knobX = SLIDER_LEFT + filledWidth;
        controlSprite_.fillCircle(knobX, trackY + 2, 7, TFT_WHITE);
        controlSprite_.pushSprite(
            0,
            y,
            0,
            0,
            SCREEN_WIDTH,
            SLIDER_ROW_HEIGHT
        );
        return;
    }

    display_.fillRect(0, y, SCREEN_WIDTH, SLIDER_ROW_HEIGHT, TFT_BLACK);
    display_.setTextSize(1);
    display_.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    display_.setTextDatum(ML_DATUM);
    display_.drawString(label, 8, y + 17);
    display_.setTextDatum(MR_DATUM);
    display_.setTextColor(TFT_WHITE, TFT_BLACK);
    display_.drawString(value, SCREEN_WIDTH - 10, y + 8);

    const int trackY = y + 25;
    display_.fillRect(SLIDER_LEFT, trackY, SLIDER_WIDTH, 5, TFT_DARKGREY);
    const int filledWidth = static_cast<int>(normalized * SLIDER_WIDTH);
    if (filledWidth > 0) {
        display_.fillRect(SLIDER_LEFT, trackY, filledWidth, 5, TFT_CYAN);
    }
    const int knobX = SLIDER_LEFT + filledWidth;
    display_.fillCircle(knobX, trackY + 2, 7, TFT_WHITE);
}

bool TouchUi::pollTouch(uint32_t now, uint16_t &x, uint16_t &y) {
    const bool irqActive = digitalRead(touchIrqPin_) == LOW;
    const bool fallbackDue = now - lastTouchPoll_ >= TOUCH_FALLBACK_POLL_MS;
    if (!touchDown_ && !irqActive && !fallbackDue) {
        return false;
    }

    lastTouchPoll_ = now;
    return display_.getTouch(&x, &y, TOUCH_PRESSURE_THRESHOLD);
}

void TouchUi::handleTouchStart(
    uint16_t x,
    uint16_t y,
    SynthSettings &settings
) {
    if (y >= NAVIGATION_Y) {
        const int pageIndex = constrain(
            static_cast<int>(x) / (SCREEN_WIDTH / NAVIGATION_COUNT),
            0,
            NAVIGATION_COUNT - 1
        );
        const Page selectedPage = static_cast<Page>(pageIndex);
        if (selectedPage == page_) {
            return;
        }
        page_ = selectedPage;
        activeSlider_ = Slider::None;
        pageDirty_ = true;
        return;
    }

    if (page_ == Page::Home) {
        if (hit(x, y, SLIDER_HIT_LEFT, 205, SLIDER_HIT_WIDTH, 58)) {
            activeSlider_ = Slider::Master;
            updateActiveSlider(x, settings);
        }
        return;
    }

    if (page_ == Page::Oscillator) {
        for (size_t index = 0; index < OSCILLATOR_COUNT; ++index) {
            if (hit(x, y, 12 + static_cast<int>(index) * 62, 48, 56, 38)) {
                if (selectedOscillator_ == index) {
                    return;
                }
                selectedOscillator_ = index;
                pageDirty_ = true;
                return;
            }
        }

        OscillatorSettings oscillator = settings.oscillators[selectedOscillator_];
        if (hit(x, y, 330, 48, 138, 38)) {
            oscillator.enabled = !oscillator.enabled;
        } else if (y >= 105 && y < 145) {
            const int index = constrain((static_cast<int>(x) - 12) / 115, 0, 3);
            oscillator.waveform = static_cast<Waveform>(index);
        } else if (y >= 160 && y < 200) {
            const int index = constrain((static_cast<int>(x) - 12) / 115, 0, 3);
            oscillator.octave = MIN_OSCILLATOR_OCTAVE + index;
        } else if (hit(x, y, SLIDER_HIT_LEFT, 208, SLIDER_HIT_WIDTH, 58)) {
            activeSlider_ = Slider::OscillatorLevel;
            updateActiveSlider(x, settings);
            return;
        } else {
            return;
        }

        settings.oscillators[selectedOscillator_] = oscillator;
        controlState_.setOscillator(selectedOscillator_, oscillator);
        return;
    }

    if (page_ == Page::Filter) {
        if (hit(x, y, 12, 48, 130, 38)) {
            if (!showFilterEnvelope_) {
                return;
            }
            showFilterEnvelope_ = false;
            pageDirty_ = true;
            return;
        }
        if (hit(x, y, 150, 48, 130, 38)) {
            if (showFilterEnvelope_) {
                return;
            }
            showFilterEnvelope_ = true;
            pageDirty_ = true;
            return;
        }
        if (hit(x, y, 330, 48, 138, 38)) {
            settings.filter.enabled = !settings.filter.enabled;
            controlState_.setFilter(settings.filter);
            return;
        }

        if (!showFilterEnvelope_) {
            const Slider sliders[] = {
                Slider::FilterCutoff,
                Slider::FilterResonance,
                Slider::FilterEnvelopeAmount
            };
            for (int index = 0; index < 3; ++index) {
                if (
                    hit(
                        x,
                        y,
                        SLIDER_HIT_LEFT,
                        FILTER_MAIN_Y[index],
                        SLIDER_HIT_WIDTH,
                        SLIDER_ROW_HEIGHT
                    )
                ) {
                    activeSlider_ = sliders[index];
                    updateActiveSlider(x, settings);
                    return;
                }
            }
            return;
        }

        const Slider sliders[] = {
            Slider::FilterAttack,
            Slider::FilterDecay,
            Slider::FilterSustain,
            Slider::FilterRelease
        };
        for (int index = 0; index < 4; ++index) {
            if (
                hit(
                    x,
                    y,
                    SLIDER_HIT_LEFT,
                    ENVELOPE_Y[index],
                    SLIDER_HIT_WIDTH,
                    SLIDER_ROW_HEIGHT
                )
            ) {
                activeSlider_ = sliders[index];
                updateActiveSlider(x, settings);
                return;
            }
        }
        return;
    }

    if (page_ == Page::Effects) {
        if (hit(x, y, 12, 48, 130, 38)) {
            if (!showReverb_) {
                return;
            }
            showReverb_ = false;
            pageDirty_ = true;
            return;
        }
        if (hit(x, y, 150, 48, 130, 38)) {
            if (showReverb_) {
                return;
            }
            showReverb_ = true;
            pageDirty_ = true;
            return;
        }

        if (showReverb_) {
            if (hit(x, y, 330, 48, 138, 38)) {
                settings.effects.reverb.enabled =
                    !settings.effects.reverb.enabled;
                controlState_.setReverb(settings.effects.reverb);
                return;
            }
            const Slider sliders[] = {
                Slider::ReverbRoomSize,
                Slider::ReverbDamping,
                Slider::ReverbMix
            };
            for (int index = 0; index < 3; ++index) {
                if (
                    hit(
                        x,
                        y,
                        SLIDER_HIT_LEFT,
                        FILTER_MAIN_Y[index],
                        SLIDER_HIT_WIDTH,
                        SLIDER_ROW_HEIGHT
                    )
                ) {
                    activeSlider_ = sliders[index];
                    updateActiveSlider(x, settings);
                    return;
                }
            }
            return;
        }

        if (hit(x, y, 330, 48, 138, 38)) {
            settings.effects.delay.enabled = !settings.effects.delay.enabled;
            controlState_.setDelay(settings.effects.delay);
            return;
        }
        const Slider sliders[] = {
            Slider::DelayTime,
            Slider::DelayFeedback,
            Slider::DelayMix
        };
        for (int index = 0; index < 3; ++index) {
            if (
                hit(
                    x,
                    y,
                    SLIDER_HIT_LEFT,
                    FILTER_MAIN_Y[index],
                    SLIDER_HIT_WIDTH,
                    SLIDER_ROW_HEIGHT
                )
            ) {
                activeSlider_ = sliders[index];
                updateActiveSlider(x, settings);
                return;
            }
        }
        return;
    }

    const Slider sliders[] = {
        Slider::AmplitudeAttack,
        Slider::AmplitudeDecay,
        Slider::AmplitudeSustain,
        Slider::AmplitudeRelease
    };
    for (int index = 0; index < 4; ++index) {
        if (
            hit(
                x,
                y,
                SLIDER_HIT_LEFT,
                ENVELOPE_Y[index],
                SLIDER_HIT_WIDTH,
                SLIDER_ROW_HEIGHT
            )
        ) {
            activeSlider_ = sliders[index];
            updateActiveSlider(x, settings);
            return;
        }
    }
}

void TouchUi::updateActiveSlider(uint16_t x, SynthSettings &settings) {
    const float position = sliderPosition(x);

    switch (activeSlider_) {
        case Slider::Master:
            settings.masterLevel = rounded(
                position * SYNTH_MAX_MASTER_LEVEL,
                0.001F
            );
            controlState_.setMasterLevel(settings.masterLevel);
            break;
        case Slider::OscillatorLevel: {
            OscillatorSettings &oscillator =
                settings.oscillators[selectedOscillator_];
            oscillator.level = rounded(position, 0.0025F);
            controlState_.setOscillator(selectedOscillator_, oscillator);
            break;
        }
        case Slider::FilterCutoff:
            settings.filter.cutoffHz =
                SYNTH_MIN_FILTER_CUTOFF_HZ *
                powf(
                    SYNTH_MAX_FILTER_CUTOFF_HZ /
                        SYNTH_MIN_FILTER_CUTOFF_HZ,
                    position
                );
            controlState_.setFilter(settings.filter);
            break;
        case Slider::FilterResonance:
            settings.filter.resonance = rounded(position, 0.0025F);
            controlState_.setFilter(settings.filter);
            break;
        case Slider::FilterEnvelopeAmount:
            settings.filter.envelopeAmount = rounded(position, 0.0025F);
            controlState_.setFilter(settings.filter);
            break;
        case Slider::FilterAttack:
        case Slider::FilterDecay:
        case Slider::FilterSustain:
        case Slider::FilterRelease:
            setEnvelopeSlider(
                activeSlider_,
                position,
                settings.filter.envelope
            );
            controlState_.setFilter(settings.filter);
            break;
        case Slider::AmplitudeAttack:
        case Slider::AmplitudeDecay:
        case Slider::AmplitudeSustain:
        case Slider::AmplitudeRelease:
            setEnvelopeSlider(
                activeSlider_,
                position,
                settings.amplitudeEnvelope
            );
            controlState_.setAmplitudeEnvelope(settings.amplitudeEnvelope);
            break;
        case Slider::DelayTime:
            settings.effects.delay.timeMs = rounded(
                SYNTH_MIN_DELAY_TIME_MS +
                    (SYNTH_MAX_DELAY_TIME_MS - SYNTH_MIN_DELAY_TIME_MS) *
                    position * position,
                1.0F
            );
            controlState_.setDelay(settings.effects.delay);
            break;
        case Slider::DelayFeedback:
            settings.effects.delay.feedback = rounded(
                position * SYNTH_MAX_DELAY_FEEDBACK,
                0.0025F
            );
            controlState_.setDelay(settings.effects.delay);
            break;
        case Slider::DelayMix:
            settings.effects.delay.mix = rounded(position, 0.0025F);
            controlState_.setDelay(settings.effects.delay);
            break;
        case Slider::ReverbRoomSize:
            settings.effects.reverb.roomSize = rounded(position, 0.0025F);
            controlState_.setReverb(settings.effects.reverb);
            break;
        case Slider::ReverbDamping:
            settings.effects.reverb.damping = rounded(position, 0.0025F);
            controlState_.setReverb(settings.effects.reverb);
            break;
        case Slider::ReverbMix:
            settings.effects.reverb.mix = rounded(position, 0.0025F);
            controlState_.setReverb(settings.effects.reverb);
            break;
        case Slider::None:
            break;
    }
}

bool TouchUi::hit(
    uint16_t x,
    uint16_t y,
    int left,
    int top,
    int width,
    int height
) const {
    return
        static_cast<int>(x) >= left &&
        static_cast<int>(x) < left + width &&
        static_cast<int>(y) >= top &&
        static_cast<int>(y) < top + height;
}

float TouchUi::sliderPosition(uint16_t x) const {
    return clampUnit(
        static_cast<float>(static_cast<int>(x) - SLIDER_LEFT) /
        static_cast<float>(SLIDER_WIDTH)
    );
}

float TouchUi::envelopeTimeFromSlider(float position) const {
    return rounded(
        SYNTH_MAX_ENVELOPE_TIME_MS * position * position,
        1.0F
    );
}

float TouchUi::envelopeTimeToSlider(float milliseconds) const {
    return sqrtf(
        clampUnit(milliseconds / SYNTH_MAX_ENVELOPE_TIME_MS)
    );
}

void TouchUi::setEnvelopeSlider(
    Slider slider,
    float position,
    EnvelopeSettings &envelope
) {
    switch (slider) {
        case Slider::FilterAttack:
        case Slider::AmplitudeAttack:
            envelope.attackMs = envelopeTimeFromSlider(position);
            break;
        case Slider::FilterDecay:
        case Slider::AmplitudeDecay:
            envelope.decayMs = envelopeTimeFromSlider(position);
            break;
        case Slider::FilterSustain:
        case Slider::AmplitudeSustain:
            envelope.sustainLevel = rounded(position, 0.0025F);
            break;
        case Slider::FilterRelease:
        case Slider::AmplitudeRelease:
            envelope.releaseMs = envelopeTimeFromSlider(position);
            break;
        default:
            break;
    }
}
