# Synthsuit

ESP32 ribbon synthesizer with four oscillators, amplitude and filter ADSR
envelopes, a bypassable low-pass filter, delay with feedback, reverb, an
external touchscreen, and a local web control surface.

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

## External touchscreen

The firmware is configured for a 480x320 ILI9488 display with an XPT2046 touch
controller. The display and touch controller share the SPI clock and MOSI
lines:

| Signal | ESP32 pin |
| --- | ---: |
| TFT SCK / touch T_CLK | GPIO2 |
| TFT MOSI / touch T_DIN | GPIO21 |
| Touch T_DO | GPIO22 |
| TFT CS | GPIO27 |
| TFT DC | GPIO26 |
| TFT reset | GPIO25 |
| Touch CS | GPIO32 |
| Touch IRQ | GPIO37 |

The first boot starts calibration from the UI task after audio and ribbon
processing are running; its result is saved in nonvolatile storage for later
boots. Hold the physical waveform button while resetting the device to repeat
calibration. An unresponsive touch controller therefore cannot prevent the
synth from playing. Touch IRQ is optional at runtime because the UI also polls
the controller every 100 ms when idle.

The touchscreen provides home, oscillator, filter, filter-envelope,
amplitude-envelope, delay, and reverb controls. Changes made on the touchscreen
and through the web interface share the same synchronized synth state.

Frequently changing pitch, slider, button, and header components are rendered
off-screen and transferred only after each component is complete. This avoids
showing intermediate erase and redraw operations on the LCD.

## Runtime tasks

The firmware isolates time-sensitive work with four FreeRTOS tasks:

- Audio synthesis and I2S run at priority 4 on core 1.
- Ribbon and button sampling run every 4 ms at priority 3 on core 1. Ribbon
  samples are paused during display/touch SPI transactions and resume after a
  short electrical settling interval.
- Touch input is checked every 10 ms. Changed controls use partial rendering
  with a 60 ms minimum interval, while live performance updates remain capped
  at 5 Hz on core 0 at priority 1.
- Wi-Fi and HTTP handling run at priority 1 on core 0.

Ribbon pitch uses the averaged ADC reading through a short release guard.
Suspicious downward movement is held for four ribbon updates (about 16 ms):
reaching the note-off threshold discards those readings, while sustained
movement continues as a delayed downward slide. After note-off, the oscillator
holds its last active pitch while the amplitude envelope releases.

Serial diagnostics include the maximum observed audio-block render time,
audio deadline misses, and current free heap. With effects enabled,
`misses=0` indicates that 128-frame blocks are still completing before their
I2S deadline.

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
    },
    "effects": {
      "delay": {
        "enabled": true,
        "timeMs": 320,
        "feedback": 0.4,
        "mix": 0.3
      },
      "reverb": {
        "enabled": true,
        "roomSize": 0.6,
        "damping": 0.35,
        "mix": 0.2
      }
    }
  }'
```

Valid waveforms are `sine`, `triangle`, `sawtooth`, and `square`. Valid octave
offsets are `-2`, `-1`, `0`, and `1`. Envelope times range from 0 to 5000 ms;
sustain levels and filter envelope amount range from 0 to 1.

Delay time ranges from 1 to 600 ms, delay feedback from 0 to 0.9, and all wet
mix, reverb room-size, and reverb damping values range from 0 to 1.
