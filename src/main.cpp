#include <Arduino.h>
#include <TFT_eSPI.h>
#include <driver/i2s.h>
#include <math.h>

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

constexpr int SAMPLE_COUNT = 16;
constexpr uint32_t CONTROL_INTERVAL_MS = 4;
constexpr uint32_t DISPLAY_INTERVAL_MS = 30;
constexpr uint32_t LOG_INTERVAL_MS = 100;

// ESP32 -> MAX98357 I2S connections.
constexpr gpio_num_t I2S_BCLK = GPIO_NUM_17;
constexpr gpio_num_t I2S_LRC = GPIO_NUM_13;
constexpr gpio_num_t I2S_DOUT = GPIO_NUM_15;

constexpr int SAMPLE_RATE = 44100;
constexpr int BUFFER_FRAMES = 128;
constexpr float MIN_FREQUENCY_HZ = 110.0F;
constexpr float MAX_FREQUENCY_HZ = 1760.0F;
constexpr float PLAY_AMPLITUDE = 0.12F;

enum class Waveform : uint8_t {
    Sine,
    Triangle,
    Sawtooth,
    Square,
    Count
};

TFT_eSPI display;

bool ribbonPressed = false;
bool lastButtonReading = HIGH;
bool stableButtonState = HIGH;
uint32_t lastButtonChange = 0;
float filteredRibbon = 0.0F;
bool ribbonFilterInitialized = false;
float stableRibbon = 0.0F;
bool stableRibbonInitialized = false;
uint32_t lastControlUpdate = 0;
uint32_t lastDisplayUpdate = 0;
uint32_t lastLogUpdate = 0;

volatile float targetFrequency = MIN_FREQUENCY_HZ;
volatile float targetAmplitude = 0.0F;
volatile Waveform targetWaveform = Waveform::Sine;
portMUX_TYPE audioMux = portMUX_INITIALIZER_UNLOCKED;

int16_t audioSamples[BUFFER_FRAMES * 2];

esp_err_t setupI2S();
void audioTask(void *parameter);
void writeWaveformChunk(
    float frequency,
    float amplitude,
    Waveform waveform,
    float &phase
);

const char *waveformName(Waveform waveform) {
    switch (waveform) {
        case Waveform::Sine:
            return "SINE";
        case Waveform::Triangle:
            return "TRIANGLE";
        case Waveform::Sawtooth:
            return "SAWTOOTH";
        case Waveform::Square:
            return "SQUARE";
        default:
            return "UNKNOWN";
    }
}

Waveform readWaveform() {
    Waveform waveform;

    portENTER_CRITICAL(&audioMux);
    waveform = targetWaveform;
    portEXIT_CRITICAL(&audioMux);

    return waveform;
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
            portENTER_CRITICAL(&audioMux);
            const uint8_t next =
                (static_cast<uint8_t>(targetWaveform) + 1) %
                static_cast<uint8_t>(Waveform::Count);
            targetWaveform = static_cast<Waveform>(next);
            portEXIT_CRITICAL(&audioMux);

            Serial.printf(
                "Waveform changed to %s\n",
                waveformName(readWaveform())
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

float filterRibbon(int raw) {
    if (!ribbonFilterInitialized) {
        filteredRibbon = static_cast<float>(raw);
        ribbonFilterInitialized = true;
        return filteredRibbon;
    }

    const float difference =
        fabsf(static_cast<float>(raw) - filteredRibbon);

    float alpha;

    if (difference > 80.0F) {
        // Large finger movement: respond very quickly.
        alpha = 0.60F;
    } else if (difference > 20.0F) {
        // Normal movement.
        alpha = 0.25F;
    } else {
        // Finger appears stationary: suppress ADC noise.
        alpha = 0.02F;
    }

    filteredRibbon +=
        alpha * (static_cast<float>(raw) - filteredRibbon);

    return filteredRibbon;
}

float stabilizeRibbon(float filtered) {
    if (!stableRibbonInitialized) {
        stableRibbon = filtered;
        stableRibbonInitialized = true;
        return stableRibbon;
    }

    constexpr float HOLD_THRESHOLD = 6.0F;
    const float difference = filtered - stableRibbon;

    if (difference > HOLD_THRESHOLD) {
        stableRibbon += difference - HOLD_THRESHOLD;
    } else if (difference < -HOLD_THRESHOLD) {
        stableRibbon += difference + HOLD_THRESHOLD;
    }

    return stableRibbon;
}

int rawToPercent(int raw) {
    const int constrainedRaw = constrain(raw, RIBBON_MIN, RIBBON_MAX);

    const long scaled =
        static_cast<long>(constrainedRaw - RIBBON_MIN) * 100L /
        static_cast<long>(RIBBON_MAX - RIBBON_MIN);

    return constrain(static_cast<int>(scaled), 0, 100);
}

float rawToFrequency(float raw) {
    const float constrainedRaw =
        constrain(
            raw,
            static_cast<float>(RIBBON_MIN),
            static_cast<float>(RIBBON_MAX)
        );

    const float position =
        (constrainedRaw - static_cast<float>(RIBBON_MIN)) /
        static_cast<float>(RIBBON_MAX - RIBBON_MIN);

    return MIN_FREQUENCY_HZ *
           powf(MAX_FREQUENCY_HZ / MIN_FREQUENCY_HZ, position);
}

void drawStaticInterface() {
    display.fillScreen(TFT_BLACK);
    display.setTextDatum(MC_DATUM);

    display.setTextColor(TFT_WHITE, TFT_BLACK);
    display.setTextSize(1);
    display.drawString("RIBBON POSITION", 120, 12);

    // Border surrounding the position bar.
    display.drawRect(15, 105, 210, 20, TFT_WHITE);
}

void drawReading(
    int raw,
    int percent,
    float frequency,
    bool pressed,
    Waveform waveform
) {
    // Clear only the changing text area.
    display.fillRect(0, 27, 240, 70, TFT_BLACK);

    char percentText[12];
    snprintf(percentText, sizeof(percentText), "%d%%", percent);

    display.setTextDatum(MC_DATUM);
    display.setTextColor(TFT_CYAN, TFT_BLACK);
    display.setTextSize(4);
    display.drawString(percentText, 120, 55);

    char statusText[64];
    if (pressed) {
        snprintf(
            statusText,
            sizeof(statusText),
            "%s  RAW:%d  %.0f Hz  PLAY",
            waveformName(waveform),
            raw,
            frequency
        );
    } else {
        snprintf(
            statusText,
            sizeof(statusText),
            "%s  RAW:%d  RELEASED",
            waveformName(waveform),
            raw
        );
    }

    display.setTextColor(TFT_WHITE, TFT_BLACK);
    display.setTextSize(1);
    display.drawString(statusText, 120, 88);

    // Clear the inside of the bar.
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

float waveformValue(Waveform waveform, float phase) {
    switch (waveform) {
        case Waveform::Sine:
            return sinf(phase);
        case Waveform::Triangle:
            return (2.0F / PI) * asinf(sinf(phase));
        case Waveform::Sawtooth:
            return (phase / PI) - 1.0F;
        case Waveform::Square:
            return phase < PI ? 1.0F : -1.0F;
        default:
            return 0.0F;
    }
}

void writeWaveformChunk(
    float frequency,
    float amplitude,
    Waveform waveform,
    float &phase
) {
    constexpr float PHASE_CYCLE = 2.0F * PI;
    const float phaseIncrement =
        PHASE_CYCLE * frequency / static_cast<float>(SAMPLE_RATE);

    for (int frame = 0; frame < BUFFER_FRAMES; ++frame) {
        const int16_t sample =
            static_cast<int16_t>(
                waveformValue(waveform, phase) * amplitude * 32767.0F
            );

        audioSamples[frame * 2] = sample;
        audioSamples[frame * 2 + 1] = sample;

        phase += phaseIncrement;
        if (phase >= PHASE_CYCLE) {
            phase -= PHASE_CYCLE;
        }
    }

    size_t bytesWritten = 0;
    i2s_write(
        I2S_NUM_0,
        audioSamples,
        sizeof(audioSamples),
        &bytesWritten,
        portMAX_DELAY
    );
}

void audioTask(void *parameter) {
    (void)parameter;

    float phase = 0.0F;
    float frequency = targetFrequency;
    float amplitude = 0.0F;
    Waveform waveform = Waveform::Sine;
    bool wasPlaying = false;

    while (true) {
        float requestedFrequency;
        float requestedAmplitude;
        Waveform requestedWaveform;

        portENTER_CRITICAL(&audioMux);
        requestedFrequency = targetFrequency;
        requestedAmplitude = targetAmplitude;
        requestedWaveform = targetWaveform;
        portEXIT_CRITICAL(&audioMux);

        const bool isPlaying = requestedAmplitude > 0.0F;

        // Pitch changes are immediate. Resetting phase on note-on starts the
        // waveform from a consistent point.
        frequency = requestedFrequency;
        waveform = requestedWaveform;
        if (isPlaying && !wasPlaying) {
            phase = 0.0F;
        }

        // A roughly 10 ms amplitude ramp avoids clicks without feeling slow.
        amplitude += 0.25F * (requestedAmplitude - amplitude);
        wasPlaying = isPlaying;

        writeWaveformChunk(frequency, amplitude, waveform, phase);
    }
}

}  // namespace

void setup() {
    Serial.begin(115200);

    pinMode(RIBBON_PIN, INPUT);
    pinMode(WAVEFORM_BUTTON_PIN, INPUT);

    // Original ESP32 ADC resolution is 12 bits: 0–4095.
    analogReadResolution(12);

    // Widest available ADC input range.
    analogSetPinAttenuation(RIBBON_PIN, ADC_11db);

    display.init();
    display.setRotation(1);  // Landscape: 240 × 135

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
            2,
            nullptr,
            0
        );
    }

    Serial.println();
    Serial.println("Ribbon I2S synthesizer started");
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

    // A short startup tone verifies the I2S wiring independently of the ribbon.
    if (audioTaskResult == pdPASS) {
        Serial.println("Playing 440 Hz startup test tone");

        portENTER_CRITICAL(&audioMux);
        targetFrequency = 440.0F;
        targetAmplitude = PLAY_AMPLITUDE;
        portEXIT_CRITICAL(&audioMux);

        delay(1000);

        portENTER_CRITICAL(&audioMux);
        targetAmplitude = 0.0F;
        portEXIT_CRITICAL(&audioMux);
    }
}

void loop() {
    const uint32_t now = millis();

    if (now - lastControlUpdate < CONTROL_INTERVAL_MS) {
        return;
    }

    lastControlUpdate = now;
    updateWaveformButton(now);

    const int raw = readRibbonAveraged();
    const float smoothRaw = filterRibbon(raw);
    const float pitchRaw = stabilizeRibbon(smoothRaw);

    // Hysteresis prevents noisy ADC values from rapidly starting and stopping.
    if (ribbonPressed) {
        ribbonPressed = raw > PRESS_OFF_THRESHOLD;
    } else {
        ribbonPressed = raw >= PRESS_ON_THRESHOLD;
    }

    // The display may use integer percentages, but pitch remains continuous.
    const int percent = rawToPercent(static_cast<int>(smoothRaw));

    const float frequency = rawToFrequency(pitchRaw);
    const float amplitude = ribbonPressed ? PLAY_AMPLITUDE : 0.0F;
    const Waveform waveform = readWaveform();

    portENTER_CRITICAL(&audioMux);
    targetFrequency = frequency;
    targetAmplitude = amplitude;
    portEXIT_CRITICAL(&audioMux);

    if (now - lastDisplayUpdate >= DISPLAY_INTERVAL_MS) {
        lastDisplayUpdate = now;
        drawReading(raw, percent, frequency, ribbonPressed, waveform);
    }

    if (now - lastLogUpdate >= LOG_INTERVAL_MS) {
        lastLogUpdate = now;
        Serial.printf(
            "raw=%d percent=%d frequency=%.1f waveform=%s state=%s\n",
            raw,
            percent,
            frequency,
            waveformName(waveform),
            ribbonPressed ? "PLAY" : "RELEASED"
        );
    }
}
