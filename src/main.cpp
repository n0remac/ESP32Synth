#include <Arduino.h>
#include <TFT_eSPI.h>
#include <driver/i2s.h>
#include <math.h>

#include "ControlState.h"
#include "NetworkControl.h"
#include "RibbonTracker.h"
#include "SynthEngine.h"

namespace {

constexpr uint8_t RIBBON_PIN = 33;
// One face button on the original TTGO T-Display is active-low on GPIO 35.
// The board supplies its pull-up because GPIO 35 has no internal pull-up.
constexpr uint8_t WAVEFORM_BUTTON_PIN = 35;
constexpr uint32_t BUTTON_DEBOUNCE_MS = 30;

// ESP32 ADC range. Narrow these values later if the ribbon endpoints do not
// reach the full range.
constexpr int RIBBON_MIN = 0;
constexpr int RIBBON_MAX = 4095;
constexpr int PRESS_ON_THRESHOLD = 80;
constexpr int PRESS_OFF_THRESHOLD = 40;
constexpr int RIBBON_DOWNWARD_NOISE_FLOOR = 6;
constexpr int RIBBON_RELEASE_DROP_THRESHOLD = 32;
constexpr int RIBBON_UPWARD_RECOVERY_THRESHOLD = 12;
constexpr size_t RIBBON_LOOKBACK_SAMPLES = 4;

constexpr int SAMPLE_COUNT = 16;
constexpr uint32_t RIBBON_TASK_INTERVAL_MS = 4;
constexpr uint32_t DISPLAY_TASK_INTERVAL_MS = 30;
constexpr uint32_t NETWORK_TASK_INTERVAL_MS = 2;
constexpr uint32_t LOG_INTERVAL_MS = 250;

// ESP32 -> MAX98357 I2S connections.
constexpr gpio_num_t I2S_BCLK = GPIO_NUM_17;
constexpr gpio_num_t I2S_LRC = GPIO_NUM_13;
constexpr gpio_num_t I2S_DOUT = GPIO_NUM_15;

constexpr int SAMPLE_RATE = 44100;
constexpr int BUFFER_FRAMES = 128;
constexpr float MIN_FREQUENCY_HZ = 110.0F;
constexpr float MAX_FREQUENCY_HZ = 1760.0F;

struct RibbonReading {
    int raw;
    int percent;
    float frequencyHz;
    bool pressed;
};

TFT_eSPI display;
ControlState controlState;
NetworkControl networkControl(controlState);
SynthEngine synthEngine(SAMPLE_RATE, BUFFER_FRAMES);
RibbonTracker ribbonTracker(
    {
        PRESS_ON_THRESHOLD,
        PRESS_OFF_THRESHOLD,
        RIBBON_DOWNWARD_NOISE_FLOOR,
        RIBBON_RELEASE_DROP_THRESHOLD,
        RIBBON_UPWARD_RECOVERY_THRESHOLD,
        RIBBON_LOOKBACK_SAMPLES
    },
    RIBBON_MIN
);

float lastPlayedFrequencyHz = MIN_FREQUENCY_HZ;
bool lastButtonReading = HIGH;
bool stableButtonState = HIGH;
uint32_t lastButtonChange = 0;
float filteredDisplayRibbon = 0.0F;
bool displayRibbonFilterInitialized = false;
RibbonReading latestRibbonReading = {
    0,
    0,
    MIN_FREQUENCY_HZ,
    false
};
portMUX_TYPE ribbonReadingMux = portMUX_INITIALIZER_UNLOCKED;

int16_t audioSamples[BUFFER_FRAMES * 2];

esp_err_t setupI2S() {
    i2s_config_t config = {};
    config.mode = static_cast<i2s_mode_t>(I2S_MODE_MASTER | I2S_MODE_TX);
    config.sample_rate = SAMPLE_RATE;
    config.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
    config.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
    config.communication_format = I2S_COMM_FORMAT_STAND_I2S;
    config.intr_alloc_flags = ESP_INTR_FLAG_LEVEL1;
    config.dma_buf_count = 8;
    config.dma_buf_len = BUFFER_FRAMES;
    config.use_apll = false;
    config.tx_desc_auto_clear = true;
    config.fixed_mclk = 0;

    i2s_pin_config_t pins = {};
    pins.bck_io_num = I2S_BCLK;
    pins.ws_io_num = I2S_LRC;
    pins.data_out_num = I2S_DOUT;
    pins.data_in_num = I2S_PIN_NO_CHANGE;

    esp_err_t result = i2s_driver_install(I2S_NUM_0, &config, 0, nullptr);
    if (result != ESP_OK) {
        return result;
    }

    result = i2s_set_pin(I2S_NUM_0, &pins);
    if (result == ESP_OK) {
        i2s_zero_dma_buffer(I2S_NUM_0);
    }

    return result;
}

void audioTask(void *parameter) {
    (void)parameter;

    while (true) {
        const SynthSettings settings = controlState.snapshot();
        synthEngine.render(settings, audioSamples);

        size_t bytesWritten = 0;
        i2s_write(
            I2S_NUM_0,
            audioSamples,
            sizeof(audioSamples),
            &bytesWritten,
            portMAX_DELAY
        );
    }
}

void updateWaveformButton(uint32_t now) {
    const bool reading = digitalRead(WAVEFORM_BUTTON_PIN);

    if (reading != lastButtonReading) {
        lastButtonReading = reading;
        lastButtonChange = now;
    }

    if (
        now - lastButtonChange >= BUTTON_DEBOUNCE_MS &&
        reading != stableButtonState
    ) {
        stableButtonState = reading;

        if (stableButtonState == LOW) {
            const Waveform waveform = controlState.cycleWaveform(0);
            Serial.printf(
                "Oscillator 1 waveform changed to %s\n",
                waveformName(waveform)
            );
        }
    }
}

int readRibbonAveraged() {
    uint32_t total = 0;

    for (int sample = 0; sample < SAMPLE_COUNT; ++sample) {
        total += analogRead(RIBBON_PIN);
        delayMicroseconds(50);
    }

    return static_cast<int>(total / SAMPLE_COUNT);
}

float filterDisplayRibbon(int raw) {
    if (!displayRibbonFilterInitialized) {
        filteredDisplayRibbon = static_cast<float>(raw);
        displayRibbonFilterInitialized = true;
        return filteredDisplayRibbon;
    }

    const float difference =
        fabsf(static_cast<float>(raw) - filteredDisplayRibbon);

    float alpha;
    if (difference > 80.0F) {
        alpha = 0.60F;
    } else if (difference > 20.0F) {
        alpha = 0.25F;
    } else {
        alpha = 0.02F;
    }

    filteredDisplayRibbon +=
        alpha * (static_cast<float>(raw) - filteredDisplayRibbon);
    return filteredDisplayRibbon;
}

int rawToPercent(int raw) {
    const int constrainedRaw = constrain(raw, RIBBON_MIN, RIBBON_MAX);
    const long scaled =
        static_cast<long>(constrainedRaw - RIBBON_MIN) * 100L /
        static_cast<long>(RIBBON_MAX - RIBBON_MIN);
    return constrain(static_cast<int>(scaled), 0, 100);
}

float percentToFrequency(int percent) {
    const float position =
        static_cast<float>(constrain(percent, 0, 100)) / 100.0F;
    return MIN_FREQUENCY_HZ *
           powf(MAX_FREQUENCY_HZ / MIN_FREQUENCY_HZ, position);
}

void publishRibbonReading(const RibbonReading &reading) {
    portENTER_CRITICAL(&ribbonReadingMux);
    latestRibbonReading = reading;
    portEXIT_CRITICAL(&ribbonReadingMux);
}

RibbonReading snapshotRibbonReading() {
    RibbonReading reading;

    portENTER_CRITICAL(&ribbonReadingMux);
    reading = latestRibbonReading;
    portEXIT_CRITICAL(&ribbonReadingMux);

    return reading;
}

void drawStaticInterface() {
    display.fillScreen(TFT_BLACK);
    display.setTextDatum(MC_DATUM);
    display.setTextColor(TFT_WHITE, TFT_BLACK);
    display.setTextSize(1);
    display.drawString("SYNTHSUIT // 4 OSC", 120, 12);
    display.drawRect(15, 105, 210, 20, TFT_WHITE);
}

void drawReading(
    int percent,
    float frequency,
    bool pressed,
    const SynthSettings &settings
) {
    display.fillRect(0, 27, 240, 70, TFT_BLACK);

    char percentText[12];
    snprintf(percentText, sizeof(percentText), "%d%%", percent);

    display.setTextDatum(MC_DATUM);
    display.setTextColor(TFT_CYAN, TFT_BLACK);
    display.setTextSize(4);
    display.drawString(percentText, 120, 52);

    char statusText[80];
    snprintf(
        statusText,
        sizeof(statusText),
        "OSC1:%s  %.0fHz  %s",
        waveformName(settings.oscillators[0].waveform),
        frequency,
        pressed ? "PLAY" : "RELEASED"
    );

    display.setTextColor(TFT_WHITE, TFT_BLACK);
    display.setTextSize(1);
    display.drawString(statusText, 120, 83);

    char networkText[48];
    snprintf(
        networkText,
        sizeof(networkText),
        "NET:%s  LPF:%.0fHz",
        networkControl.address().c_str(),
        settings.filter.cutoffHz
    );
    display.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
    display.drawString(networkText, 120, 94);

    display.fillRect(18, 108, 204, 14, TFT_DARKGREY);
    const int filledWidth = map(percent, 0, 100, 0, 204);
    if (filledWidth > 0) {
        display.fillRect(
            18,
            108,
            filledWidth,
            14,
            pressed ? TFT_GREEN : TFT_DARKGREY
        );
    }
}

void ribbonTask(void *parameter) {
    (void)parameter;

    TickType_t nextWake = xTaskGetTickCount();

    while (true) {
        updateWaveformButton(millis());

        const int raw = readRibbonAveraged();

        const RibbonTrackerResult trackedRibbon = ribbonTracker.update(raw);

        const int percent = rawToPercent(raw);
        if (trackedRibbon.gate) {
            const int pitchPercent = rawToPercent(trackedRibbon.pitchRaw);
            lastPlayedFrequencyHz = percentToFrequency(pitchPercent);
        }

        // Keep the oscillator at the last played pitch while the amplitude
        // envelope releases. Resetting pitch from an unpressed ribbon would
        // make the release tail briefly fall to the 0% frequency.
        controlState.setRibbon(lastPlayedFrequencyHz, trackedRibbon.gate);
        publishRibbonReading({
            raw,
            percent,
            lastPlayedFrequencyHz,
            trackedRibbon.gate
        });

        vTaskDelayUntil(
            &nextWake,
            pdMS_TO_TICKS(RIBBON_TASK_INTERVAL_MS)
        );
    }
}

void displayTask(void *parameter) {
    (void)parameter;

    TickType_t nextWake = xTaskGetTickCount();
    uint32_t lastLogUpdate = 0;

    while (true) {
        const RibbonReading reading = snapshotRibbonReading();
        const int displayPercent = rawToPercent(
            static_cast<int>(filterDisplayRibbon(reading.raw))
        );
        const SynthSettings settings = controlState.snapshot();

        drawReading(
            displayPercent,
            reading.frequencyHz,
            reading.pressed,
            settings
        );

        const uint32_t now = millis();
        if (now - lastLogUpdate >= LOG_INTERVAL_MS) {
            lastLogUpdate = now;
            Serial.printf(
                "raw=%d frequency=%.1f gate=%s osc1=%s filter=%.0fHz\n",
                reading.raw,
                reading.frequencyHz,
                reading.pressed ? "on" : "off",
                waveformName(settings.oscillators[0].waveform),
                settings.filter.cutoffHz
            );
        }

        vTaskDelayUntil(
            &nextWake,
            pdMS_TO_TICKS(DISPLAY_TASK_INTERVAL_MS)
        );
    }
}

void networkTask(void *parameter) {
    (void)parameter;

    networkControl.begin();

    while (true) {
        networkControl.loop();
        vTaskDelay(pdMS_TO_TICKS(NETWORK_TASK_INTERVAL_MS));
    }
}

}  // namespace

void setup() {
    Serial.begin(115200);

    pinMode(RIBBON_PIN, INPUT);
    pinMode(WAVEFORM_BUTTON_PIN, INPUT);
    analogReadResolution(12);
    analogSetPinAttenuation(RIBBON_PIN, ADC_11db);

    display.init();
    display.setRotation(1);
    pinMode(TFT_BL, OUTPUT);
    digitalWrite(TFT_BL, TFT_BACKLIGHT_ON);
    drawStaticInterface();

    const esp_err_t i2sResult = setupI2S();
    BaseType_t audioTaskResult = pdFAIL;
    if (i2sResult == ESP_OK) {
        audioTaskResult = xTaskCreatePinnedToCore(
            audioTask,
            "audio",
            4096,
            nullptr,
            4,
            nullptr,
            1
        );
    }

    Serial.println();
    Serial.println("Synthsuit four-oscillator synthesizer started");
    Serial.printf(
        "I2S setup: %s (%d)\n",
        i2sResult == ESP_OK ? "ready" : "failed",
        static_cast<int>(i2sResult)
    );
    Serial.printf(
        "Audio task: %s (%ld)\n",
        audioTaskResult == pdPASS ? "running" : "failed",
        static_cast<long>(audioTaskResult)
    );

    // A short startup tone verifies the I2S wiring.
    if (audioTaskResult == pdPASS) {
        SynthSettings settings = controlState.snapshot();
        controlState.setRibbon(440.0F, true);
        delay(500);
        controlState.setRibbon(settings.baseFrequencyHz, false);
    }

    const BaseType_t ribbonTaskResult = xTaskCreatePinnedToCore(
        ribbonTask,
        "ribbon",
        3072,
        nullptr,
        3,
        nullptr,
        1
    );
    const BaseType_t displayTaskResult = xTaskCreatePinnedToCore(
        displayTask,
        "display",
        4096,
        nullptr,
        1,
        nullptr,
        0
    );
    const BaseType_t networkTaskResult = xTaskCreatePinnedToCore(
        networkTask,
        "network",
        8192,
        nullptr,
        1,
        nullptr,
        0
    );

    Serial.printf(
        "Ribbon task: %s\n",
        ribbonTaskResult == pdPASS ? "running" : "failed"
    );
    Serial.printf(
        "Display task: %s\n",
        displayTaskResult == pdPASS ? "running" : "failed"
    );
    Serial.printf(
        "Network task: %s\n",
        networkTaskResult == pdPASS ? "running" : "failed"
    );
}

void loop() {
    // Runtime work is owned by dedicated tasks. Keep Arduino's loop task idle.
    vTaskDelay(pdMS_TO_TICKS(1000));
}
