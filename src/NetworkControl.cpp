#include "NetworkControl.h"

#include <ArduinoJson.h>
#include <ESPmDNS.h>
#include <WiFi.h>

#include "SynthTypes.h"

namespace {

struct WifiCredential {
    const char *ssid;
    const char *password;
};

#if __has_include("wifi_config.h")
#include "wifi_config.h"
#else
#define SYNTH_WIFI_HOSTNAME "synthsuit"
#define SYNTH_WIFI_NETWORKS \
    { "", "" }
#endif

const WifiCredential WIFI_NETWORKS[] = {
    SYNTH_WIFI_NETWORKS
};

constexpr size_t WIFI_NETWORK_COUNT =
    sizeof(WIFI_NETWORKS) / sizeof(WIFI_NETWORKS[0]);
constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS = 8000;
constexpr uint32_t WIFI_RECONNECT_INTERVAL_MS = 10000;

void applyEnvelopePatch(
    JsonObject source,
    EnvelopeSettings &target
) {
    if (source.containsKey("attackMs")) {
        target.attackMs = constrain(
            source["attackMs"].as<float>(),
            SYNTH_MIN_LEVEL,
            SYNTH_MAX_ENVELOPE_TIME_MS
        );
    }
    if (source.containsKey("decayMs")) {
        target.decayMs = constrain(
            source["decayMs"].as<float>(),
            SYNTH_MIN_LEVEL,
            SYNTH_MAX_ENVELOPE_TIME_MS
        );
    }
    if (source.containsKey("sustainLevel")) {
        target.sustainLevel = constrain(
            source["sustainLevel"].as<float>(),
            SYNTH_MIN_LEVEL,
            1.0F
        );
    }
    if (source.containsKey("releaseMs")) {
        target.releaseMs = constrain(
            source["releaseMs"].as<float>(),
            SYNTH_MIN_LEVEL,
            SYNTH_MAX_ENVELOPE_TIME_MS
        );
    }
}

void serializeEnvelope(
    JsonObject target,
    const EnvelopeSettings &source
) {
    target["attackMs"] = source.attackMs;
    target["decayMs"] = source.decayMs;
    target["sustainLevel"] = source.sustainLevel;
    target["releaseMs"] = source.releaseMs;
}

void applyDelayPatch(JsonObject source, DelaySettings &target) {
    if (source.containsKey("enabled")) {
        target.enabled = source["enabled"].as<bool>();
    }
    if (source.containsKey("timeMs")) {
        target.timeMs = constrain(
            source["timeMs"].as<float>(),
            SYNTH_MIN_DELAY_TIME_MS,
            SYNTH_MAX_DELAY_TIME_MS
        );
    }
    if (source.containsKey("feedback")) {
        target.feedback = constrain(
            source["feedback"].as<float>(),
            SYNTH_MIN_LEVEL,
            SYNTH_MAX_DELAY_FEEDBACK
        );
    }
    if (source.containsKey("mix")) {
        target.mix = constrain(
            source["mix"].as<float>(),
            SYNTH_MIN_LEVEL,
            1.0F
        );
    }
}

void applyReverbPatch(JsonObject source, ReverbSettings &target) {
    if (source.containsKey("enabled")) {
        target.enabled = source["enabled"].as<bool>();
    }
    if (source.containsKey("roomSize")) {
        target.roomSize = constrain(
            source["roomSize"].as<float>(),
            SYNTH_MIN_LEVEL,
            1.0F
        );
    }
    if (source.containsKey("damping")) {
        target.damping = constrain(
            source["damping"].as<float>(),
            SYNTH_MIN_LEVEL,
            1.0F
        );
    }
    if (source.containsKey("mix")) {
        target.mix = constrain(
            source["mix"].as<float>(),
            SYNTH_MIN_LEVEL,
            1.0F
        );
    }
}

void serializeDelay(JsonObject target, const DelaySettings &source) {
    target["enabled"] = source.enabled;
    target["timeMs"] = source.timeMs;
    target["feedback"] = source.feedback;
    target["mix"] = source.mix;
}

void serializeReverb(JsonObject target, const ReverbSettings &source) {
    target["enabled"] = source.enabled;
    target["roomSize"] = source.roomSize;
    target["damping"] = source.damping;
    target["mix"] = source.mix;
}

}  // namespace

NetworkControl::NetworkControl(ControlState &controlState)
    : controlState_(controlState),
      server_(80) {
}

void NetworkControl::begin() {
    WiFi.mode(WIFI_STA);
    WiFi.setHostname(SYNTH_WIFI_HOSTNAME);
    WiFi.setAutoReconnect(true);

    configureRoutes();

    if (connectToConfiguredNetwork()) {
        startServer();
    } else {
        Serial.println(
            "Wi-Fi not connected; check include/wifi_config.h"
        );
    }
}

bool NetworkControl::connectToConfiguredNetwork() {
    for (size_t index = 0; index < WIFI_NETWORK_COUNT; ++index) {
        const WifiCredential &network = WIFI_NETWORKS[index];
        if (
            network.ssid == nullptr ||
            network.ssid[0] == '\0' ||
            strcmp(network.ssid, "YOUR_WIFI_NAME") == 0
        ) {
            continue;
        }

        Serial.printf("Connecting to Wi-Fi \"%s\"", network.ssid);
        WiFi.disconnect();
        WiFi.begin(network.ssid, network.password);

        const uint32_t startedAt = millis();
        while (
            WiFi.status() != WL_CONNECTED &&
            millis() - startedAt < WIFI_CONNECT_TIMEOUT_MS
        ) {
            delay(200);
            Serial.print('.');
        }
        Serial.println();

        if (WiFi.status() == WL_CONNECTED) {
            Serial.printf(
                "Wi-Fi connected: http://%s\n",
                WiFi.localIP().toString().c_str()
            );
            return true;
        }
    }

    return false;
}

void NetworkControl::startServer() {
    if (serverStarted_) {
        return;
    }

    if (MDNS.begin(SYNTH_WIFI_HOSTNAME)) {
        MDNS.addService("http", "tcp", 80);
        Serial.printf(
            "mDNS ready: http://%s.local\n",
            SYNTH_WIFI_HOSTNAME
        );
    }

    server_.begin();
    serverStarted_ = true;
    Serial.println("Synth control API ready");
}

void NetworkControl::configureRoutes() {
    server_.on(
        "/api/v1/state",
        HTTP_GET,
        [this]() {
            handleGetState();
        }
    );
    server_.on(
        "/api/v1/state",
        HTTP_PATCH,
        [this]() {
            handlePatchState();
        }
    );
    server_.on(
        "/api/v1/state",
        HTTP_OPTIONS,
        [this]() {
            handleOptions();
        }
    );
    server_.on(
        "/api/v1/health",
        HTTP_GET,
        [this]() {
            addCorsHeaders();
            server_.send(200, "application/json", "{\"status\":\"ok\"}");
        }
    );
    server_.onNotFound(
        [this]() {
            handleNotFound();
        }
    );
}

void NetworkControl::loop() {
    if (WiFi.status() == WL_CONNECTED) {
        if (!serverStarted_) {
            startServer();
        }
        server_.handleClient();
        return;
    }

    const uint32_t now = millis();
    if (now - lastReconnectAttempt_ >= WIFI_RECONNECT_INTERVAL_MS) {
        lastReconnectAttempt_ = now;
        Serial.println("Wi-Fi disconnected; attempting reconnect");
        WiFi.reconnect();
    }
}

bool NetworkControl::connected() const {
    return WiFi.status() == WL_CONNECTED;
}

String NetworkControl::address() const {
    if (!connected()) {
        return String("offline");
    }
    return WiFi.localIP().toString();
}

void NetworkControl::handleGetState() {
    sendState();
}

void NetworkControl::handlePatchState() {
    if (!server_.hasArg("plain")) {
        sendJsonError(400, "Expected a JSON request body");
        return;
    }

    StaticJsonDocument<2560> document;
    const DeserializationError error =
        deserializeJson(document, server_.arg("plain"));
    if (error) {
        sendJsonError(400, "Invalid JSON");
        return;
    }

    SynthSettings settings = controlState_.snapshot();
    bool oscillatorChanged[OSCILLATOR_COUNT] = {};

    if (document.containsKey("masterLevel")) {
        settings.masterLevel = constrain(
            document["masterLevel"].as<float>(),
            SYNTH_MIN_LEVEL,
            SYNTH_MAX_MASTER_LEVEL
        );
    }

    JsonObject filter = document["filter"];
    if (!filter.isNull()) {
        if (filter.containsKey("enabled")) {
            settings.filter.enabled = filter["enabled"].as<bool>();
        }
        if (filter.containsKey("cutoffHz")) {
            settings.filter.cutoffHz = constrain(
                filter["cutoffHz"].as<float>(),
                SYNTH_MIN_FILTER_CUTOFF_HZ,
                SYNTH_MAX_FILTER_CUTOFF_HZ
            );
        }
        if (filter.containsKey("resonance")) {
            settings.filter.resonance = constrain(
                filter["resonance"].as<float>(),
                SYNTH_MIN_LEVEL,
                1.0F
            );
        }
        if (filter.containsKey("envelopeAmount")) {
            settings.filter.envelopeAmount = constrain(
                filter["envelopeAmount"].as<float>(),
                SYNTH_MIN_LEVEL,
                1.0F
            );
        }
        JsonObject filterEnvelope = filter["envelope"];
        if (!filterEnvelope.isNull()) {
            applyEnvelopePatch(
                filterEnvelope,
                settings.filter.envelope
            );
        }
    }

    JsonObject amplitudeEnvelope = document["amplitudeEnvelope"];
    if (!amplitudeEnvelope.isNull()) {
        applyEnvelopePatch(
            amplitudeEnvelope,
            settings.amplitudeEnvelope
        );
    }

    JsonObject effects = document["effects"];
    JsonObject delay = effects["delay"];
    JsonObject reverb = effects["reverb"];
    if (!delay.isNull()) {
        applyDelayPatch(delay, settings.effects.delay);
    }
    if (!reverb.isNull()) {
        applyReverbPatch(reverb, settings.effects.reverb);
    }

    JsonArray oscillators = document["oscillators"];
    if (!oscillators.isNull()) {
        for (JsonObject oscillator : oscillators) {
            if (!oscillator.containsKey("index")) {
                sendJsonError(
                    400,
                    "Each oscillator update requires an index"
                );
                return;
            }

            const int index = oscillator["index"].as<int>();
            if (index < 0 || index >= static_cast<int>(OSCILLATOR_COUNT)) {
                sendJsonError(400, "Oscillator index is out of range");
                return;
            }

            OscillatorSettings &target = settings.oscillators[index];
            oscillatorChanged[index] = true;

            if (oscillator.containsKey("waveform")) {
                Waveform waveform;
                if (
                    !parseWaveform(
                        oscillator["waveform"].as<const char *>(),
                        waveform
                    )
                ) {
                    sendJsonError(400, "Unknown waveform");
                    return;
                }
                target.waveform = waveform;
            }
            if (oscillator.containsKey("octave")) {
                target.octave = constrain(
                    oscillator["octave"].as<int>(),
                    static_cast<int>(MIN_OSCILLATOR_OCTAVE),
                    static_cast<int>(MAX_OSCILLATOR_OCTAVE)
                );
            }
            if (oscillator.containsKey("level")) {
                target.level = constrain(
                    oscillator["level"].as<float>(),
                    SYNTH_MIN_LEVEL,
                    SYNTH_MAX_OSCILLATOR_LEVEL
                );
            }
            if (oscillator.containsKey("enabled")) {
                target.enabled = oscillator["enabled"].as<bool>();
            }
        }
    }

    if (document.containsKey("masterLevel")) {
        controlState_.setMasterLevel(settings.masterLevel);
    }
    if (!filter.isNull()) {
        controlState_.setFilter(settings.filter);
    }
    if (!amplitudeEnvelope.isNull()) {
        controlState_.setAmplitudeEnvelope(settings.amplitudeEnvelope);
    }
    if (!delay.isNull()) {
        controlState_.setDelay(settings.effects.delay);
    }
    if (!reverb.isNull()) {
        controlState_.setReverb(settings.effects.reverb);
    }
    for (size_t index = 0; index < OSCILLATOR_COUNT; ++index) {
        if (oscillatorChanged[index]) {
            controlState_.setOscillator(index, settings.oscillators[index]);
        }
    }
    sendState();
}

void NetworkControl::handleOptions() {
    addCorsHeaders();
    server_.send(204);
}

void NetworkControl::handleNotFound() {
    if (server_.method() == HTTP_OPTIONS) {
        handleOptions();
        return;
    }
    sendJsonError(404, "Endpoint not found");
}

void NetworkControl::sendState() {
    const SynthSettings settings = controlState_.snapshot();
    StaticJsonDocument<2560> document;

    JsonObject device = document.createNestedObject("device");
    device["hostname"] = SYNTH_WIFI_HOSTNAME;
    device["ip"] = address();
    device["connected"] = connected();

    document["baseFrequencyHz"] = settings.baseFrequencyHz;
    document["gate"] = settings.gate;
    document["masterLevel"] = settings.masterLevel;

    JsonObject filter = document.createNestedObject("filter");
    filter["enabled"] = settings.filter.enabled;
    filter["cutoffHz"] = settings.filter.cutoffHz;
    filter["resonance"] = settings.filter.resonance;
    filter["envelopeAmount"] = settings.filter.envelopeAmount;
    serializeEnvelope(
        filter.createNestedObject("envelope"),
        settings.filter.envelope
    );

    serializeEnvelope(
        document.createNestedObject("amplitudeEnvelope"),
        settings.amplitudeEnvelope
    );

    JsonObject effects = document.createNestedObject("effects");
    serializeDelay(
        effects.createNestedObject("delay"),
        settings.effects.delay
    );
    serializeReverb(
        effects.createNestedObject("reverb"),
        settings.effects.reverb
    );

    JsonArray oscillators = document.createNestedArray("oscillators");
    for (size_t index = 0; index < OSCILLATOR_COUNT; ++index) {
        const OscillatorSettings &source = settings.oscillators[index];
        JsonObject oscillator = oscillators.createNestedObject();
        oscillator["index"] = index;
        oscillator["waveform"] = waveformName(source.waveform);
        oscillator["octave"] = source.octave;
        oscillator["level"] = source.level;
        oscillator["enabled"] = source.enabled;
    }

    if (document.overflowed()) {
        sendJsonError(500, "State response exceeded JSON capacity");
        return;
    }

    String response;
    serializeJson(document, response);
    addCorsHeaders();
    server_.send(200, "application/json", response);
}

void NetworkControl::sendJsonError(int status, const char *message) {
    StaticJsonDocument<192> document;
    document["error"] = message;

    String response;
    serializeJson(document, response);
    addCorsHeaders();
    server_.send(status, "application/json", response);
}

void NetworkControl::addCorsHeaders() {
    server_.sendHeader("Access-Control-Allow-Origin", "*");
    server_.sendHeader(
        "Access-Control-Allow-Methods",
        "GET, PATCH, OPTIONS"
    );
    server_.sendHeader(
        "Access-Control-Allow-Headers",
        "Content-Type"
    );
    server_.sendHeader(
        "Access-Control-Allow-Private-Network",
        "true"
    );
    server_.sendHeader("Cache-Control", "no-store");
}
