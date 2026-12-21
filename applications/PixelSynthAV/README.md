# PixelSynthAV

An experimental audio-visual instrument for SumaShield. The 16×16 LED field and the sound share a simulation or synthesis engine; the eight keys are available for playing instead of choosing modes. This is a separate Arduino sketch, leaving the visual-only `PixelSynth` unchanged.

## Hardware: GP8 external matrix

**Important: v0.5 assigns GP8 to BTN B. Before powering the board with this sketch, physically isolate/disconnect the BTN B switch from GP8 (or use a board on which it is not fitted). Do not press a connected BTN B against the driven GP8 output. The sketch never configures BTN B as an input, but firmware alone cannot remove that electrical connection.**

| Device | Connection |
|---|---|
| WS2812B RGB matrix | GP8 through a suitable 3.3 V-to-5 V logic buffer (e.g. 74AHCT125); DIN, not DOUT |
| Matrix power | Separate regulated 5 V supply sized for the panel; common ground with SumaShield |
| PT8211 | Existing GP19 data, GP20/21 word/bit clocks with `swapClocks()`, LSBJ |
| OLED | Existing GP4 SDA / GP5 SCL, 72×40 SSD1306 |
| Key matrix | Existing SumaDrums mapping (columns GP12–15 inputs; rows GP16–17 active low) |
| Encoder | GP9 button, GP10/11 quadrature |
| Potentiometers | GP26 and GP27 |
| Button A | GP7 |

Default output order is GRB with horizontal serpentine wiring, first pixel at top-left. `xy()` in `av_engine.h` handles addressing. The matrix is not powered from the Pico's GPIO or USB supply. Add supply decoupling and signal series resistance appropriate to the panel and buffer, and avoid backfeeding the Pico USB rail. Full-white theoretical current for 256 traditional 60mA LEDs is about 15.4 A. Firmware starts with brightness capped at 96/255 and an estimated 1 A current limit (including 1mA baseline/pixel); this is only an estimate and does not replace correctly rated wiring, a current-limited supply, or protection. Verify actual draw and logic levels on the bench.

## Instruments (MVP)

| Mode | Eight keys | POT1 | POT2 | A button |
|---|---|---|---|---|
| RIPPLE | Strike 8 sites in the wave field | Modal ring time | Wave persistence | Freeze/unfreeze wave propagation |
| BOUNCE | Launch or remove one ball per key; wall impacts strike resonators | Speed / pitch | Restitution / ring time | Pause/resume motion |
| PHOSPHOR | Hold notes (C major pentatonic, 8 voices) | FM depth | Phosphor persistence | Clear visual trails |

Rotate the encoder to select an instrument (wraps); press to reset the current instrument. The OLED shows mode, two parameters, hold state and initialization errors. Reset/mode change also releases the sound with a short fade. Held keys must be released and pressed again after switching.

RIPPLE's 16×16 damped wave equation runs at the display rate; its sound uses a three-partial modal approximation driven by the same strikes, not direct audio-rate simulation of the grid. BOUNCE's wall events excite damped partials. PHOSPHOR uses eight independently enveloped sine-table FM voices and captures min/max samples of the outgoing audio to draw the phosphor trace.

## Firmware build

Open `PixelSynthAV.ino` in Arduino IDE with the **Earle Philhower Arduino-Pico** board core, select Raspberry Pi Pico 2 (recommended) or Pico, install U8g2, and compile/upload. No FastLED or MIDI dependency is needed. Refer to the parent repository's SumaShield hardware notes and [Arduino-Pico I2S API](https://arduino-pico.readthedocs.io/en/latest/i2s.html). The original sketch's contradictory GPIO 2/6 documentation does not apply here.

- Core 0: UI, debounce, fixed-rate visual simulation and OLED; target 60 FPS matrix / 10 Hz OLED.
- Core 1: oscillator/resonator mixing at target 48 kHz, 16-bit stereo; PT8211 I2S PIO/DMA via board core.
- Separate dynamically claimed PIO SM and DMA channel feed WS2812; 256 × 24 bits at 800 kHz takes 7.68 ms, plus latch interval. Matrix DMA starts only after audio initialization has claimed its resources.
- SPSC queue (acquire/release), bounded event processing and overflow recovery; no key/LED/display work in the sample loop. DSP uses fixed-point phases, envelopes and integer mixing.
- No flash settings, MIDI, mic input, or B button in the MVP.

## Desktop tests / interactive simulator

The shared engine has no Arduino or SDL dependency. Run headless tests on macOS/Linux:

```sh
c++ -std=c++11 -O2 -Wall -Wextra -Werror tests/test_av.cpp -o /tmp/av-test
/tmp/av-test
```

Or use CMake/CTest:

```sh
cmake -S simulator -B /tmp/pixelsynth-av-tests -DPIXELSYNTH_SIMULATOR=OFF
cmake --build /tmp/pixelsynth-av-tests
ctest --test-dir /tmp/pixelsynth-av-tests --output-on-failure
```

To play on a computer with SDL2 development libraries installed (macOS: `brew install sdl2`):

```sh
cmake -S simulator -B /tmp/pixelsynth-av
cmake --build /tmp/pixelsynth-av
/tmp/pixelsynth-av/pixelsynth_av
```

Keys `Q W E R` / `A S D F` are the 4×2 keybed. Left/right or mouse wheel switches mode, Enter resets, Space is button A, Z/X changes pot 1, C/V changes pot 2. Esc exits. The simulator shares the engine and renders the logical panel (without actual LED current limiting or board-specific timing).

## Verification and next steps

Host engine tests cover eight-key sounding/lighting, mode switch silence, FM key release, BOUNCE toggle, matrix mapping/GRB, full-white current estimate, overflow recovery, and repeated switches/extreme pot values. The C++11 host test passed with warnings-as-errors and address/undefined-behavior sanitizers (leak checking disabled in the sandbox). The simulator source is provided; CMake, SDL2 and Arduino cross-builds are not verified here because the environment lacks CMake and the corresponding SDKs/libraries. The direct C++ test command was verified. No UF2 or real hardware test has been produced yet.

Bench checklist:
1. Verify GP8 is electrically clear of BTN B; check LED power and common ground.
2. Compile for Pico 2, then Pico. Verify PIO/DMA allocation and PT8211 stereo/clock format.
3. Confirm key matrix order, ghosting with multiple held keys (depends on diode wiring), encoder direction and OLED size. Measure LED frame time, actual draw, audio underflow and voice load; lower rates if required.
4. Listen and tune resonator/oscillator levels and the visual dynamics.
5. Add PARTICLE, CELL, ORBIT, RAIN, TERRAIN, REACTION, SAND, LOGIC and MATRIX using the same engine/controls. Add optional MIDI and settings only after bench verification.

Firmware license: MIT (see repository root).
