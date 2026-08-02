#pragma once

#include <Arduino.h>
#include <TFT_eSPI.h>

#include "ControlState.h"

class TouchUi {
public:
    TouchUi(
        TFT_eSPI &display,
        ControlState &controlState,
        uint8_t touchIrqPin
    );

    void begin(bool forceCalibration);
    void update(
        uint32_t now,
        const SynthSettings &settings,
        float pitchHz,
        bool gate,
        const char *networkAddress
    );

private:
    enum class Page : uint8_t {
        Home,
        Oscillator,
        Filter,
        Amplitude,
        Effects
    };

    enum class Slider : uint8_t {
        None,
        Master,
        OscillatorLevel,
        FilterCutoff,
        FilterResonance,
        FilterEnvelopeAmount,
        FilterAttack,
        FilterDecay,
        FilterSustain,
        FilterRelease,
        AmplitudeAttack,
        AmplitudeDecay,
        AmplitudeSustain,
        AmplitudeRelease,
        DelayTime,
        DelayFeedback,
        DelayMix,
        ReverbRoomSize,
        ReverbDamping,
        ReverbMix
    };

    bool loadCalibration(uint16_t *calibration);
    void saveCalibration(const uint16_t *calibration);
    void calibrateTouch(uint16_t *calibration);
    void runPendingCalibration();
    bool controlsEqual(
        const SynthSettings &left,
        const SynthSettings &right
    ) const;
    bool envelopeEqual(
        const EnvelopeSettings &left,
        const EnvelopeSettings &right
    ) const;

    void draw(
        const SynthSettings &settings,
        float pitchHz,
        bool gate,
        const char *networkAddress
    );
    void drawHeader(const char *networkAddress);
    void drawNavigation();
    void drawHome(const SynthSettings &settings, float pitchHz, bool gate);
    void drawHomePitch(float pitchHz);
    void drawHomeGate(bool gate);
    void drawOscillator(const SynthSettings &settings);
    void drawFilter(const SynthSettings &settings);
    void drawAmplitudeEnvelope(const SynthSettings &settings);
    void drawEffects(const SynthSettings &settings);
    void drawDelaySlider(const DelaySettings &delay, int index);
    void drawReverbSlider(const ReverbSettings &reverb, int index);
    void drawEnvelope(const EnvelopeSettings &envelope);
    void drawEnvelopeSlider(const EnvelopeSettings &envelope, int index);
    void drawFilterSlider(const FilterSettings &filter, int index);
    void drawChangedSettings(
        const SynthSettings &previous,
        const SynthSettings &current
    );
    void drawButton(
        int x,
        int y,
        int width,
        int height,
        const char *label,
        bool selected
    );
    void drawSlider(
        int y,
        const char *label,
        const char *value,
        float normalized
    );

    bool pollTouch(uint32_t now, uint16_t &x, uint16_t &y);
    void handleTouchStart(
        uint16_t x,
        uint16_t y,
        SynthSettings &settings
    );
    void updateActiveSlider(uint16_t x, SynthSettings &settings);
    bool hit(
        uint16_t x,
        uint16_t y,
        int left,
        int top,
        int width,
        int height
    ) const;

    float sliderPosition(uint16_t x) const;
    float envelopeTimeFromSlider(float position) const;
    float envelopeTimeToSlider(float milliseconds) const;
    void setEnvelopeSlider(
        Slider slider,
        float position,
        EnvelopeSettings &envelope
    );

    TFT_eSPI &display_;
    ControlState &controlState_;
    uint8_t touchIrqPin_;
    TFT_eSprite pitchSprite_;
    TFT_eSprite controlSprite_;
    Page page_ = Page::Home;
    Slider activeSlider_ = Slider::None;
    size_t selectedOscillator_ = 0;
    bool showFilterEnvelope_ = false;
    bool showReverb_ = false;
    bool touchDown_ = false;
    bool touchReady_ = false;
    bool calibrationPending_ = false;
    bool pitchSpriteReady_ = false;
    bool controlSpriteReady_ = false;
    uint8_t missedTouchPolls_ = 0;
    bool pageDirty_ = true;
    bool hasLastSettings_ = false;
    uint32_t lastTouchPoll_ = 0;
    uint32_t lastRender_ = 0;
    uint16_t lastTouchX_ = 0;
    uint16_t lastTouchY_ = 0;
    SynthSettings lastSettings_ = {};
    float lastPitchHz_ = -1.0F;
    bool lastGate_ = false;
    char lastNetworkAddress_[24] = {};
};
