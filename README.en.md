# SD-Duck

[日本語](README.md) | [English](README.en.md)

A 64-bit VST3 ducking plug-in that supports three trigger methods: DAW playback position sync, external sidechain audio, and MIDI note-on. It provides frequency band split processing, Mid-only application, and a visual display of the gain reduction waveform.

- **Format**: VST3 (64-bit)
- **Supported OS**: Windows 10 / Windows 11 (x64)
- **Framework**: JUCE 8 (C++20)
- **Version**: 0.6.0
- **License**: GNU General Public License v3.0 (GPLv3)

## Features

- **Three trigger modes**
  - **`Sync` (Tempo Sync)**: Calculates the phase directly from the DAW timeline position (`ppqPosition`) for each sample. The phase does not drift on BPM change markers, meter changes, loop playback, or random seeks. On playback stop, the gain returns to `1.0`. When Attack + Hold + Release exceeds the period, the release time is limited to a length that fits within the period.
  - **`Audio` (Sidechain)**: Detects the signal from the external input (`ch 3/4`) and runs ducking in `Follow` mode, which tracks continuously (time constant is 0.33 times the set value, with `6 dB` of overshoot past full Depth), or in `One-Shot` mode, which acts only on the attack (refractory period `30 ms`, hysteresis `-3 dB`).
  - **`MIDI` (MIDI Trigger)**: Runs the envelope at the sample position where an incoming MIDI note-on signal is received. The target note number (`Any Note` or `0-127`) and the velocity sensitivity (`0-100 %`) can be set.
- **Frequency split and target channel**
  - When `Split Active` is enabled, a 4th-order Linkwitz-Riley filter (`24 dB/oct`) splits the low and high bands, applies ducking only to the low band, and recombines them.
  - `Target` selects `Stereo` or `Mid Only` (only `M = 0.5(L + R)` is attenuated).
  - `Mix` blends the unprocessed dry signal (before filtering) with the processed signal.
- **Zero latency and click prevention**
  - No look-ahead processing is used, so the plug-in latency (PDC) is `0` samples. In `Audio` mode, setting `Lookahead` to `2 ms` / `5 ms` delays the main input by that amount and reports the same number of samples as PDC to the host (at 48 kHz, `2 ms` = 96 samples and `5 ms` = 240 samples). In `Sync` / `MIDI` mode, lookahead does not apply and the latency is `0`.
  - A one-pole low-pass smoothing with a time constant of `1.0 ms` is applied to the calculated gain factor, which prevents click noise on steep attacks and period resets.
- **Difference waveform visualizer and fixed-palette UI**
  - Draws the remaining post-duck waveform (Post-Duck) and the attenuated difference region in separate colors, and shows a gain reduction curve from `0 dB` to `-24 dB` with a peak-held `Max GR` value.
  - Overlays the external sidechain waveform (Kick View). It draws the peak of the filtered sidechain on the same amplitude scale as the Post waveform, so the trigger timing can be compared with the GR curve side by side. It is not drawn while the sidechain is silent.
  - Shows the sidechain input receive state in real time (`SC: ACTIVE` / `SC: NO SIGNAL` / `SC: READY`).
  - When playback is stopped and silence (at or below `-80 dB`) continues for 1 second, display updates pause.
  - The UI uses a fixed Light / Orange palette: white background (`#FFFFFF`), sidebar (`#FF9800`), accent (`#FF8C00`). There is no theme switch. The display fonts are Audiowide and Share Tech Mono.
- **A/B slot comparison**
  - The `A` / `B` button at the top right of the visualizer switches between two settings slots. Click switches the slot; right-click copies the current slot to the other slot. Slot switching does not send automation notifications to the host.
  - The A/B slots and the current preset number are included in project saves. Older save data has no A/B information, so the slots are reset when it is loaded.
- **12 factory presets**
  - Select them from the host's program menu: `Default`, `Four-on-the-Floor`, `Short Kick`, `Slap Bass`, `Vocal Duck`, `Bass Pump`, `Pad Breathe`, `Kick & Bass Tight`, `Gentle Glue`, `MIDI Trigger`, `YTPMV Fast`, and `Deep House`. Applying a preset rewrites all parameters in one operation, so it is a single Undo step on hosts that support it (verification in REAPER is still needed).
  - `Lookahead`, `SC Listen`, and `Sync Phase` are not overwritten by a preset. Editing a parameter by hand after applying a preset makes the state Custom.
- **Analysis state reset on bypass**
  - While bypassed, the audio passes through and the gain, envelope follower, One-Shot timer, and visualizer state are reset, so no stale attenuation from before the bypass remains after un-bypassing. While `Lookahead` is enabled, the bypassed signal is delayed by the same number of samples.

## Glossary

- **Ducking**: A process that lowers the volume of one track (such as bass or chords) temporarily, in time with the input of another signal (such as a kick) or a fixed rhythm.
- **Sidechain**: A routing method that inputs an audio signal (`ch 3/4`) from a track other than the track to be attenuated, and uses it as the trigger for volume control.
- **Envelope Follower**: A process that tracks momentary amplitude changes in the input signal and extracts a smooth volume-change curve (envelope).
- **Hysteresis**: A mechanism that sets different thresholds for turning a trigger on and off, which prevents repeated false triggering near the boundary (chattering).
- **Linkwitz-Riley filter**: A filter design in which the amplitude response near the crossover frequency stays flat when the low and high bands are recombined after a band split.
- **Mid / Side (M-S) processing**: A method that converts a stereo signal into a center component (Mid) and a left-right spread component (Side), and processes only a specific component.
- **A/B slot**: Two storage areas that hold the current parameter settings and one other set of settings. The button switches between the two settings for comparison.

## Usage

1. Select the trigger method (`Sync` / `Audio` / `MIDI`) with `Mode`.
2. Adjust the attenuation amount and the shape of its time change with `Depth`, `Attack`, `Hold`, `Release`, and `Curve`.
3. To suppress only the low band, enable `Split Active` and set the split frequency with `Split Freq`.

### Screen operations

| Operation | Action |
| :--- | :--- |
| Drag / mouse wheel | Change a parameter value |
| Double-click | Return a parameter to its default value |
| `Alt` + click / `Shift` + double-click | Enter a value from the keyboard |
| `Shift` + drag | Fine adjustment of a parameter value |
| Click the `A` / `B` button at the top right of the visualizer | Switch the A/B slot |
| Right-click the `A` / `B` button at the top right of the visualizer | Copy the current slot to the other slot (`Copy A -> B` / `Copy B -> A`) |
| Drag the bottom-right corner of the window | Resize while keeping the aspect ratio (`720:560`) |

### Sidechain setup in REAPER (`Audio` mode)

1. From the `ROUTE` button of the trigger source track (such as a kick), add a send to the target track.
2. Set the send destination channels to `Audio: 1/2 => 3/4`.
3. Insert `SD-Duck` on the target track and set `Mode` to `Audio`.
4. Check that the status display at the top of the screen shows `SC: ACTIVE` (enabling `SC Listen` monitors the filtered sidechain signal on its own).

## Parameters

All parameters support DAW automation and project saving.

| Parameter ID | Display name | Range / choices | Default | Description |
| :--- | :--- | :--- | :--- | :--- |
| `mode` | Mode | `Sync` / `Audio` / `MIDI` | `Sync` | Trigger method selection |
| `sync_rate` | Rate | `1/1`, `1/2`, `1/4`, `1/8`, `1/16`, `1/4T`, `1/8D` | `1/4` | Period note value in `Sync` mode |
| `sc_detect` | Detect Type | `Follow` / `One-Shot` | `One-Shot` | Detection method in `Audio` mode |
| `threshold` | Threshold | `-60.0 to 0.0 dB` | `-18.0 dB` | Detection threshold in `Audio` mode |
| `depth` | Depth | `0.0 to 100.0 %` | `80.0 %` | Maximum volume reduction rate (`100%` is silence) |
| `attack` | Attack | `0.0 to 100.0 ms` | `2.0 ms` | Time to reach attenuation (logarithmic change, centre value `10 ms`) |
| `hold` | Hold | `0.0 to 500.0 ms` | `20.0 ms` | Time the maximum attenuation is held (logarithmic change, centre value `50 ms`) |
| `release` | Release | `10.0 to 1000.0 ms` | `150.0 ms` | Time to return to the original volume (logarithmic change, centre value `150 ms`) |
| `curve` | Curve | `-1.0 to +1.0` | `0.0` | Response curve of the release and Follow detection (`-1.0`: fast, `0.0`: linear, `+1.0`: slow) |
| `split_enabled` | Split Active | `Off` / `On` | `Off` | Enable low-band-only ducking |
| `split_freq` | Split Freq | `30.0 to 500.0 Hz` | `120.0 Hz` | 4th-order Linkwitz-Riley crossover frequency |
| `channel_mode` | Target | `Stereo` / `Mid Only` | `Stereo` | Component to which ducking is applied |
| `midi_note` | MIDI Note | `0 to 128` | `0` | MIDI trigger target (`0`: all notes, `1-128`: notes 0-127) |
| `midi_vel_sens` | Vel Sens | `0.0 to 100.0 %` | `0.0 %` | Depth modulation sensitivity by MIDI velocity |
| `sc_hpf` | SC HPF | `20.0 to 2000.0 Hz` | `20.0 Hz` | High-pass filter for sidechain detection |
| `sc_lpf` | SC LPF | `200.0 to 20000.0 Hz` | `20000.0 Hz` | Low-pass filter for sidechain detection (limited to HPF + 10 Hz or above) |
| `sc_listen` | SC Listen | `Off` / `On` | `Off` | When enabled, outputs the sidechain signal for detection to the main output at 100% |
| `mix` | Mix | `0.0 to 100.0 %` | `100.0 %` | Blend ratio of the dry signal and the processed (Wet) signal |
| `lookahead` | Lookahead | `Off` / `2 ms` / `5 ms` | `Off` | Lookahead in `Audio` mode. Delays the main input and reports the same number of samples as PDC. Not automatable |
| `sync_phase` | Sync Phase | `-50.0 to +50.0 %` | `0.0 %` | Phase shift in `Sync` mode. Shifts the envelope start position as a percentage of the period |

## Installation and Build

### Installation

#### Installer (recommended)

1. Download `SD-Duck-<version>-win64-setup.exe` from the Releases page and run it. `SD-Duck.vst3` is placed in the following directory.
   ```text
   C:\Program Files\Common Files\VST3\SD-Audio\SD-Duck.vst3
   ```
   If Windows SmartScreen shows a warning, select "More info" and then "Run anyway".
2. Start the DAW and rescan VST3 plug-ins.

#### ZIP (manual placement)

1. Place the `SD-Duck.vst3` folder obtained from the Releases page, or built locally, in the following directory.
   ```text
   C:\Program Files\Common Files\VST3\SD-Duck.vst3
   ```
   The `C:\Program Files\Common Files\VST3\SD-Audio\` subfolder can also be used.
2. Start the DAW and rescan VST3 plug-ins.

### Build steps (Windows x64)

Requirements: Windows 10 / 11 (x64), CMake 3.22 or later, Visual Studio 2022 (Desktop development with C++ workload), Git (JUCE 8.0.6 is fetched automatically)

```powershell
# 1. Clone the repository
git clone https://github.com/SagyouDarui900/SD-Duck.git
cd SD-Duck

# 2. Configure with CMake
cmake -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Release

# 3. Release build
cmake --build build --config Release --target SD-Duck_VST3
```

After the build completes, `build/SD-Duck_artefacts/Release/VST3/SD-Duck.vst3` is generated and automatically placed in `C:\Program Files\Common Files\VST3\` (writing to `C:\Program Files\` requires administrator rights in some cases).

### Tests

```powershell
ctest --test-dir build -C Release --output-on-failure
```

- `CrossoverFilterTest`: unit test for the Linkwitz-Riley crossover
- `DuckingEngineTest`: unit test for the envelope and ducking processing
- `ProcessorTest`: integration test for the processor and state saving (including factory presets, analysis state reset on bypass, lookahead and PDC, A/B slot persistence, and sync phase shift)

## Notes on Specifications

### Directory Structure

```text
SD-Duck/
├── .github/workflows/
│   └── build.yml            # Linux / Windows / ASan-UBSan build and test, pluginval validation, and release workflow
├── CMakeLists.txt
├── LICENSE
├── README.md                # Japanese
├── README.en.md             # English
├── Resources/
│   └── Fonts/               # Audiowide, Share Tech Mono (SIL OFL 1.1)
├── Source/
│   ├── BiquadFilter.h
│   ├── CrossoverFilter.h
│   ├── DuckingEngine.h
│   ├── PluginEditor.*       # GUI editor
│   ├── PluginProcessor.*    # Audio processor and APVTS
│   └── ui/
│       └── RetroLookAndFeel.h
└── Tests/
    ├── CrossoverFilterTest.cpp
    ├── DuckingEngineTest.cpp
    └── ProcessorTest.cpp
```

## Notes

- This plugin was created with the support of generative AI. Support for environment-specific issues and feature requests may not be available. Pull requests for bug fixes are welcome.
- The author is not responsible for any damage or problems arising from the use of this software.
- Behaviour changes in v0.5.0: factory presets increased from 0 to 12. The A/B slots, previously discarded on load, are now kept in project saves. The analysis state is reset while bypassed, so no stale attenuation remains after un-bypassing.
- Behaviour changes in v0.6.0: the sidebar was removed and the window size changed to 800x600. Latency reporting moved to the message thread. Frequency text input now treats a unitless value as Hz, and invalid input keeps the current value. Curve values are clamped to prevent out-of-range access.

## License

- **Main source code**: [GNU General Public License v3.0](https://www.gnu.org/licenses/gpl-3.0.html) (Copyright (c) 2026 🈂️行, see `LICENSE`)
- **VST3 binary built with JUCE 8**: JUCE 8 is available under either AGPLv3 or a commercial licence. A binary distributed under AGPLv3 is subject to the AGPLv3 terms. A change to a commercial licence is a future consideration.
- **Embedded fonts** (`Audiowide`, `Share Tech Mono`): SIL Open Font License 1.1 (`Resources/Fonts/Audiowide-OFL.txt`, `Resources/Fonts/ShareTechMono-OFL.txt`)
- **JUCE 8**: Follows the [JUCE licence terms](https://juce.com/juce-8-licence/)

This section is not legal advice; it states the licence of the author's own code and the terms of the JUCE 8-linked binary separately as a wording clarification.
