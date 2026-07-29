# Synthsuit

ESP32 ribbon synthesizer with four oscillators, amplitude and filter ADSR
envelopes, a bypassable low-pass filter, and a local web control surface.

## Configure Wi-Fi

Copy the example configuration, then replace the placeholder networks:

```sh
cp include/wifi_config.example.h include/wifi_config.h
```

Add more entries to `SYNTH_WIFI_NETWORKS` when the ESP32 should work in
multiple places:

```cpp
#define SYNTH_WIFI_HOSTNAME "synthsuit"

#define SYNTH_WIFI_NETWORKS \
    { "Studio WiFi", "studio-password" }, \
    { "Home WiFi", "home-password" }
```

The local config is ignored by Git. `include/wifi_config.example.h` is the
shareable template.

## Build and upload the firmware

```sh
pio run
pio run --target upload
pio device monitor
```

The serial monitor prints the ESP32's IP address after it connects. The API is
available at either that address or `http://synthsuit.local` when mDNS works on
the computer.

## Runtime tasks

The firmware isolates time-sensitive work with four FreeRTOS tasks:

- Audio synthesis and I2S run at priority 4 on core 1.
- Ribbon and button sampling run every 4 ms at priority 3 on core 1.
- Display updates run every 30 ms at priority 1 on core 0.
- Wi-Fi and HTTP handling run at priority 1 on core 0.

Ribbon pitch uses the averaged ADC reading through a short release guard.
Suspicious downward movement is held for four ribbon updates (about 16 ms):
reaching the note-off threshold discards those readings, while sustained
movement continues as a delayed downward slide. Display smoothing is separate
and cannot change the frequency sent to the audio engine. After note-off, the
oscillator holds its last active pitch while the amplitude envelope releases.

## Run the web control surface

From the project directory:

```sh
python3 -m http.server 8080 --directory web
```

Open `http://localhost:8080`, enter `http://synthsuit.local` or the IP printed
by the ESP32, and press **Connect**.

## Control API

Read the current control state:

```sh
curl http://synthsuit.local/api/v1/state
```

Apply a partial update:

```sh
curl -X PATCH http://synthsuit.local/api/v1/state \
  -H 'Content-Type: application/json' \
  -d '{
    "oscillators": [
      {"index": 0, "waveform": "sawtooth", "octave": 1, "level": 0.7}
    ],
    "amplitudeEnvelope": {
      "attackMs": 20,
      "decayMs": 180,
      "sustainLevel": 0.7,
      "releaseMs": 350
    },
    "filter": {
      "enabled": true,
      "cutoffHz": 2400,
      "resonance": 0.3,
      "envelopeAmount": 0.6,
      "envelope": {
        "attackMs": 40,
        "decayMs": 300,
        "sustainLevel": 0.25,
        "releaseMs": 500
      }
    }
  }'
```

Valid waveforms are `sine`, `triangle`, `sawtooth`, and `square`. Valid octave
offsets are `-2`, `-1`, `0`, and `1`. Envelope times range from 0 to 5000 ms;
sustain levels and filter envelope amount range from 0 to 1.
