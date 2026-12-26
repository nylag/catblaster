<img width="1081" height="883" alt="Catblaster" src="https://github.com/user-attachments/assets/3ad00e20-4b90-47ba-ab0b-a1da5950f702" />
# CatBlaster

A 16-pad drum synthesizer VST3 plugin built on the Steinberg VST3 SDK 3.8.1 (MIT) and VSTGUI.

Every pad is a complete synthesized drum voice, and every drum hit is made of two
independently generated layers: the **drum body oscillator** and the **transient
generator** that fires at the start of the hit.

## The 16 pads

- Pads map to MIDI notes **36–51** (pad 1 = note 36); MIDI note 52 triggers
  **Cat Blast** and MIDI note 53 triggers **Meow** (see below).
- The grid is laid out like a drum machine: **pad 1 is bottom-left, pad 16 is top-right**.
- **Click a pad to play it** and select it for editing; click height sets velocity.
  MIDI notes 36–51 trigger the same pads. (Pad clicks need the host to be
  processing audio, which most DAWs do while the editor is open.)
- Pads illuminate when triggered, whether from the mouse or from MIDI notes.
- **Cat pad faces**: each pad shows one of the six cat images in `resources/`,
  assigned round-robin (pad 1 = black cat, 2 = pink nose, 3 = peeking cat,
  4 = wide-eyed cat, 5 = staring cat, 6 = kitten, then repeating). The animated
  pads (3, 6, 9, 12 and 15) are static at rest and **play their animation once
  each time the pad is triggered**, returning to the rest frame afterwards.
  Retriggering a pad from MIDI while it is still lit restarts the animation from
  the first frame (the processor sends per-pad trigger counters to the editor).
- Velocity scales the hit; pads are one-shot and monophonic per pad, so a
  retrigger restarts that drum.
- The factory kit starts with a full set of drums (kick, snare, clap, hats,
  toms, rim, cowbell, shaker, crash, perc) and distinct parameters per pad.

## Per-pad voice

### Drum body
- Mip-mapped wavetable oscillator (2 048-sample tables, 8 band-limited mips)
- Shapes: **Sine, Triangle, Saw, Reverse Saw, Square**
- Pitch (20 Hz–2 kHz), pitch sweep (±48 semitones with a fast pitch envelope),
  decay (10–3000 ms) and level
- Exponential amp envelope, hard one-shot retrigger

### Transient (independent of the body)
- **Length exactly 0–100 ms**; 0 ms disables it completely
- Its **own wavetable oscillator** with its own pitch (50 Hz–16 kHz) and shape
  (Sine, Triangle, Saw, Reverse Saw, Square)
- **Noise generator** with selectable type: **White, Pink, Brown**
- **Noise / Oscillator mix**
- **Shaping**: tone filter (200 Hz → 18 kHz) plus progressive drive
- Level
- Own phase, noise state, filter state and envelope, so changing the body never
  alters the transient and the transient keeps sounding after the body decays

### Pad FX
- **Fold** – sine wavefolder that folds the waveform back on itself, with a
  dry/wet blend so 0 is an exact bypass
- **Crush** – hard-clip decimator: drive into a hard clip, sample & hold
  (1–64 samples) and bit-depth reduction (15–3 bits)

## Master

- **Master Volume**
- **Hot Sauce** – a horizontal fader in its own adjustment panel directly below
  the Transient Generator (click the track to jump, drag, Shift = fine, wheel,
  right-click = reset): a two-pass sine wavefolder followed by an ultra limiter
  (instant attack, 120 ms release, −0.45 dBFS ceiling). It distorts by folding
  instead of clipping and pins the output to the ceiling, so turning it up fills
  the limit of destruction without ever exceeding it. 0 % is an exact bypass.
- Mod wheel (CC 1) controls Hot Sauce.
- **Hot Sauce bottle artwork** – the artwork panel sits below the adjustment
  panel and has no drawn labels or readouts; instead the `000.png`–`004.png`
  bottle stages react to the smoothed **final-output RMS** (post master + Hot
  Sauce). `000.png` is the lowest stage and `004.png` the hottest; silence
  returns to `000.png`. The processor publishes the smoothed RMS as a read-only
  parameter for the editor, using a soft `1 − e^(−rms / 0.2)` response with a
  short ~120 ms release: quiet hits stay in the low stages, normal full-velocity
  hits sit mid-scale (stages 2–3), and the top stage is reserved for genuinely
  hot, sustained output such as stacked global effects or Hot Sauce maxed.

## Cat Blast

- **CAT BLAST** button at the bottom of the pads panel, or **MIDI note 52**
  (velocity 0 is ignored, note 53 is Meow and notes 54+ are ignored).
- A 2-second global burst: all pads flash in changing colors and every animated
  cat pad loops for the duration.
- The burst stutters, repeats, holds and folds the whole mix (randomized glitch
  slices with a short fade-out at the tail, output bounded to ±1) and pushes the
  transient generator up and randomized per slice (pitch up to 4×, shape, noise
  type, mix and level raised). Pads with silent stored transient settings still
  get transient material during the burst.
- Randomized pad hits are scheduled during the burst, so Cat Blast is audible
  even without incoming MIDI.
- Retriggering restarts / extends the 2-second burst. Stored pad, transient and
  FX parameters are never modified.

## Meow

- **MEOW** button directly above CAT BLAST in the pads panel, or **MIDI note 53**
  (velocity 0 and notes 54+ are ignored). Notes 36–51 and 52 keep their pad and
  Cat Blast functions.
- Triggers **only the five animated cat pads** (pads 3, 6, 9, 12 and 15). They
  fire as a **staggered meow sequence**, one cat every ~90 ms in a shuffled
  order, so the five meows roll after each other.
- Each burst picks a random base pitch per trigger, log-uniform between the
  lower/realistic **~350 Hz** and the higher/cute **~600 Hz** register, with
  ±50 cents of per-cat detune and a 1300–1800 ms meow length. With the ~90 ms
  stagger the full sequence lasts about **1.7–2.2 seconds**.
- The **transient generator and its shaping filter** synthesize the meow: a
  saw oscillator with a low brown-noise blend is driven through the shaping
  lowpass with a rising-then-falling pitch contour (+4 semitones by ~30%, then
  down to −5 semitones) and a low → bright → dark filter sweep, while the
  vowel envelope gives a ~60 ms attack, sustain and a release over the last 30%.
  The pitch/filter contour stretches with the longer duration for a slow drawl.
  The body oscillator is silenced for the meow and the per-pad Fold/Crush still
  apply as usual.
- Meow is audible even when the animated pads' stored body/transient levels are
  zero, and stored pad/transient parameters are never modified. Non-animated
  pads are unaffected, and the MEOW button stays lit while the sequence plays.
- Retriggering restarts the whole staggered sequence.

## Pad artwork

The cat images in `resources/` drive the pad faces:

- `face_*.png` are generated from the source cats (`blac cat.png`, `cathi.png`,
  `cat-kitty.gif`, `catlook.png`, `catstare.png`, `kitten.gif`) and packaged into
  the `.vst3` under `Contents/Resources/`. Each frame is 202×188 (2× the on-screen
  pad cell).
- Static cats become one 202×188 center-cropped face; the GIFs become sprite
  sheets whose frames are resampled to the editor's 50 ms timer (the 30 ms/89-frame
  cat becomes 53 frames ≈ 2.65 s, the 50 ms/10-frame kitten stays 10 frames = 0.5 s).
- Animated pads play once per trigger. Triggers come from mouse clicks (local) or
  from the read-only Pad Activity and Pad Triggers parameters the processor emits
  for MIDI/host playback; the four Pad Triggers parameters pack 4-bit per-pad
  trigger counters so retriggers are seen even while a pad is still lit (see
  `PadGrid` in `source/editor.cpp`).
- `000.png`–`004.png` are the Hot Sauce bottle stages displayed on the Hot
  Sauce panel (also under `Contents/Resources/`).
- Regenerate the faces after changing an image or the grid size:

```powershell
powershell -ExecutionPolicy Bypass -File tools\convert_pad_assets.ps1
```

If a face bitmap is missing the pads fall back to the original plain colored cells.

## Build (Windows)

Prerequisites: CMake 3.25+, Visual Studio 2022 C++ toolchain, and a local
Steinberg VST3 SDK checkout (with VSTGUI). The SDK is **not** vendored in this
repository; by default it is expected next to this folder at `../external/vst3sdk`,
or pass `-DVST3SDK_PATH=<path>` to point somewhere else.

```powershell
& 'C:\Program Files\CMake\bin\cmake.exe' -S . -B build -G "Visual Studio 17 2022" -A x64 -DSMTG_CREATE_PLUGIN_LINK=0
& 'C:\Program Files\CMake\bin\cmake.exe' --build build --config Release --parallel 8
```

Outputs:

- `build\VST3\Release\CatBlaster.vst3` – VST3 bundle (with `Contents\Resources\face_*.png` and `000.png`–`004.png`)
- `build\Release\catblaster_tests.exe` – offline DSP verification suite
- `build\Release\catblaster_processor_tests.exe` – processor-to-editor pad feedback checks
- `build\bin\Release\validator.exe` – Steinberg VST3 plug-in validator

Run verification:

```powershell
& '.\build\Release\catblaster_tests.exe'
& '.\build\Release\catblaster_processor_tests.exe'
& '.\build\bin\Release\validator.exe' '.\build\VST3\Release\CatBlaster.vst3'
```

## Install

Copy `build\VST3\Release\CatBlaster.vst3` into your VST3 folder. On Windows the
per-user folder is:

```
%LOCALAPPDATA%\Programs\Common\VST3\CatBlaster.vst3
```
