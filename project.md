# Synthsuit codebase guide

Synthsuit is firmware for a LilyGo T-Display built around an ESP32. It reads a
ribbon controller, generates a four-oscillator synthesizer voice with amplitude
and filter ADSR envelopes, applies delay and reverb, sends stereo samples to an
I2S amplifier, provides a touchscreen control surface, and exposes the
synthesizer controls over a local HTTP API. A separate static web application
provides a browser-based control surface for that API.

## Where the program starts

PlatformIO builds the project with the Arduino framework using the environment
in [`platformio.ini`](platformio.ini#L1). The first project-owned function
called by Arduino is [`setup()` in `src/main.cpp`](src/main.cpp#L291).

`setup()`:

1. Initializes serial output, the ribbon input, and the hardware button.
2. Initializes the display and loads any stored touch calibration.
3. Configures the I2S audio output.
4. Starts the ribbon, UI, and network tasks so controls and the first display
   page are available before audio rendering begins.
5. Starts the high-priority audio task. A calibration explicitly requested with
   the hardware button runs from the UI task.

The Arduino [`loop()` function](src/main.cpp#L378) is intentionally idle. It
sleeps because all recurring runtime work belongs to dedicated FreeRTOS tasks.
In other words, the task functions are the program's real main loops.

## Runtime architecture

```mermaid
flowchart LR
    Ribbon["Ribbon ADC + button"] --> RibbonTask["ribbonTask"]
    RibbonTask --> State["ControlState"]
    RibbonTask --> Reading["RibbonReading snapshot"]

    Browser["Web control surface"] --> API["NetworkControl HTTP API"]
    API --> State

    Touch["Touchscreen"] --> UiTask["uiTask"]
    UiTask --> TouchUi["TouchUi"]
    TouchUi --> State

    State --> AudioTask["audioTask"]
    AudioTask --> Engine["SynthEngine"]
    Engine --> Delay["DelayEffect"]
    Delay --> Reverb["ReverbEffect"]
    Reverb --> I2S["I2S amplifier output"]

    State --> UiTask
    Reading --> UiTask
    UiTask --> TFT["TFT display"]
```

The four tasks are created in
[`setup()`](src/main.cpp#L291) and divide the work as follows:

| Task | Core / priority | Responsibility |
| --- | --- | --- |
| [`audioTask`](src/main.cpp#L119) | Core 1 / priority 4 | Snapshots the shared settings, renders the next audio block, and writes it to I2S. |
| [`ribbonTask`](src/main.cpp#L203) | Core 1 / priority 3 | Samples the ribbon and button every 4 ms, derives pitch and gate state, and updates shared state. |
| [`uiTask`](src/main.cpp#L239) | Core 0 / priority 1 | Polls touch every 10 ms, applies control changes, and renders dirty UI state at up to 20 Hz. |
| [`networkTask`](src/main.cpp#L278) | Core 0 / priority 1 | Connects Wi-Fi, starts the HTTP server, handles clients, and attempts reconnects. |

The audio and ribbon tasks share core 1 because they are the timing-sensitive
instrument path. Touch UI and networking run on core 0 at lower priority.

## Firmware modules

### `src/main.cpp`: hardware and orchestration

[`src/main.cpp`](src/main.cpp#L1) owns the hardware-facing configuration and
connects all firmware modules. Its global objects include the display,
[`ControlState`](src/main.cpp#L49),
[`NetworkControl`](src/main.cpp#L50), and
[`SynthEngine`](src/main.cpp#L51).

Important paths through this file are:

- [`setupI2S()`](src/main.cpp#L86) configures the ESP32 I2S peripheral for the
  MAX98357 amplifier.
- [`audioTask()`](src/main.cpp#L119) connects shared settings to audio
  rendering and I2S output.
- [`readRibbonAveraged()`](src/main.cpp#L161) samples the ribbon ADC.
- [`ribbonTask()`](src/main.cpp#L203) passes averaged ribbon readings through
  [`RibbonTracker`](include/RibbonTracker.h), then converts the accepted
  position into gate, percentage, and logarithmic pitch values. The tracker
  freezes suspicious downward readings briefly so a release transient cannot
  pull down the pitch, and note-off keeps the accepted pitch stable while the
  amplitude envelope releases.
- [`uiTask()`](src/main.cpp#L239) connects current ribbon, network, and
  synthesizer state to the touchscreen UI.
- [`networkTask()`](src/main.cpp#L278) gives `NetworkControl` its recurring
  service loop.

### `SynthTypes`: shared data model

[`include/SynthTypes.h`](include/SynthTypes.h#L5) defines the data exchanged
between the rest of the firmware:

- Four supported waveforms.
- Per-oscillator waveform, octave, level, and enabled state.
- Amplitude and filter ADSR settings.
- Shared filter bypass, cutoff, resonance, and envelope amount.
- Delay enable, time, feedback, and wet mix.
- Reverb enable, room size, damping, and wet mix.
- Base pitch, master level, and gate state.

[`src/SynthTypes.cpp`](src/SynthTypes.cpp#L5) supplies the default synthesizer
settings and converts waveform values between enum and text representations.
Those text conversions are shared by the touchscreen and JSON API.

### `ControlState`: synchronization boundary

[`ControlState`](include/ControlState.h#L5) is the central connection between
otherwise independent tasks. It owns one `SynthSettings` value and protects it
with an ESP32 critical-section mutex.

Its implementation in [`src/ControlState.cpp`](src/ControlState.cpp#L3)
supports several focused update paths:

- The ribbon task updates base frequency and gate through `setRibbon()`.
- The physical button cycles an oscillator waveform through
  `cycleWaveform()`.
- The touchscreen and network API use focused setters for oscillator, filter,
  envelope, delay, reverb, and master-level changes so unrelated concurrent
  updates are not overwritten.

Consumers call [`snapshot()`](src/ControlState.cpp#L7) to get a consistent copy
without retaining the lock while doing audio, UI, or network work.

### `TouchUi`: local control surface

[`TouchUi`](include/TouchUi.h#L8) owns touchscreen calibration, navigation,
hit-testing, sliders, and rendering for the 480x320 display. Calibration is
stored through ESP32 `Preferences`; holding the hardware button during reset
schedules calibration after the synth tasks start. Missing calibration is also
scheduled automatically without blocking audio or ribbon processing. The UI
checks XPT2046 IRQ on GPIO37 every 10 ms and falls back to polling the touch
controller every 100 ms while idle.

Display/touch SPI transactions and ribbon ADC sampling share a short critical
window in `main.cpp`. The ribbon task skips samples while the UI owns that
window and waits for switching noise to settle before sampling resumes. A new
press must also remain above the gate threshold for three consecutive samples,
which prevents a single display or touch transient from triggering a note.

The home page shows pitch, gate, and master level. Other pages edit all four
oscillators, filter cutoff/resonance/bypass, filter ADSR, amplitude ADSR, delay,
and reverb. The FX page has Delay and Reverb subpages. The UI writes directly
to `ControlState`; it does not make HTTP requests back to the device. Reusable
sprites buffer dynamic pitch, slider, button, and header components so partial
updates reach the LCD as complete images rather than visible erase-and-redraw
sequences.

### `SynthEngine`: audio generation

[`SynthEngine`](include/SynthEngine.h#L7) is the DSP module. Its main entry
point is [`render()`](src/SynthEngine.cpp#L167), which:

1. Starts the amplitude and filter ADSR stages on gate transitions.
2. Calculates each enabled oscillator's frequency from the ribbon base pitch
   and octave offset.
3. Generates and mixes sine, triangle, sawtooth, or square samples.
4. Modulates the cutoff with the filter envelope and passes the mix through a
   resonant biquad low-pass filter.
5. Smoothly blends between filtered and bypassed signals.
6. Applies the amplitude envelope.
7. Processes delay, including its bounded feedback loop.
8. Processes the damped comb/all-pass reverb network.
9. Applies master level and final output limiting.
10. Copies each output sample to the left and right I2S channels.

The engine does not read hardware or mutate `ControlState`; it renders only
from the settings snapshot passed by `audioTask()`.

[`DelayEffect`](include/DelayEffect.h) uses a fixed 600 ms, full-rate,
16-bit circular buffer with fractional reads and smoothed parameters.
[`ReverbEffect`](include/ReverbEffect.h) uses four parallel damped comb filters
and two serial all-pass filters with 16-bit delay lines. Both modules allocate
all audio memory statically and are tested independently of Arduino.

Host regression tests in `test/test_delay_effect.cpp` and
`test/test_reverb_effect.cpp` verify timing, feedback decay, bypass, reset,
finite output, and reverb-tail behavior. Firmware serial diagnostics report
maximum audio render time, missed 128-frame deadlines, and free heap for
hardware validation with Wi-Fi and the display active.

### `NetworkControl`: Wi-Fi and device API

[`NetworkControl`](include/NetworkControl.h#L7) owns the ESP32 `WebServer` and
holds a reference to `ControlState`.

At startup, [`begin()`](src/NetworkControl.cpp#L85) configures Wi-Fi and the
routes, tries each configured network, starts mDNS, and starts the HTTP server.
Its recurring [`loop()`](src/NetworkControl.cpp#L193) handles clients or
requests a reconnect when Wi-Fi is unavailable.

The routes are registered in
[`configureRoutes()`](src/NetworkControl.cpp#L156):

- `GET /api/v1/state` returns the complete current device and synth state.
- `PATCH /api/v1/state` validates a partial update, writes it to
  `ControlState`, and returns the resulting state.
- `OPTIONS /api/v1/state` supports browser CORS preflight requests.
- `GET /api/v1/health` returns a simple health response.

JSON request handling begins in
[`handlePatchState()`](src/NetworkControl.cpp#L225), while response
serialization is in [`sendState()`](src/NetworkControl.cpp#L361).

Wi-Fi credentials come from the local, ignored `include/wifi_config.h`.
[`include/wifi_config.example.h`](include/wifi_config.example.h#L1) is the
tracked template.

## Browser control surface

The `web/` directory is a static application and is not embedded in the
firmware:

- [`web/index.html`](web/index.html#L13) defines connection controls,
  instrument readouts, both ADSR panels, filter and effect controls, and the
  oscillator-card template.
- [`web/styles.css`](web/styles.css#L1) contains the visual design.
- [`web/app.js`](web/app.js#L1) contains all client behavior.

On page load, [`createOscillators()`](web/app.js#L159) creates four control
cards from the HTML template. The Connect button calls
[`connect()`](web/app.js#L264), which fetches `/api/v1/state` and begins
polling once per second.

User changes flow through [`sendPatch()`](web/app.js#L295) to the device's
`PATCH /api/v1/state` route. Continuous slider changes are merged and
debounced for 80 ms by [`schedulePatch()`](web/app.js#L316). API responses
flow back through [`renderState()`](web/app.js#L216) so the browser reflects
the device's authoritative state.

The end-to-end control path is therefore:

```text
Browser control
  -> HTTP PATCH
  -> NetworkControl
  -> ControlState
  -> SynthEngine / display
  -> HTTP state response
  -> browser render
```

## Build and local web development

The PlatformIO environment, board, libraries, TFT driver, display pins, and SPI
speeds are declared in [`platformio.ini`](platformio.ini#L1).

Build the firmware with:

```sh
pio run
```

Upload and monitor it with:

```sh
pio run --target upload
pio device monitor
```

Serve the browser control surface locally with:

```sh
python3 -m http.server 8080 --directory web
```

Generated PlatformIO output lives in `.pio/` and is ignored by Git.
