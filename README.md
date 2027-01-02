# DundasBus 0.6.1

Windows x64 VST3 mix bus processor for mono and stereo tracks, with 32-bit and 64-bit audio support.

![DundasBus with Clip selected in Summing](DundasBus.png)

## Changes in 0.6.1

This release updates licensing and packaging. Audio processing, controls, latency, plug-in IDs and saved settings are unchanged from 0.6.0.

DundasBus 0.6.1 is distributed under the [GNU Affero General Public License v3](LICENSE), without warranty. See the [third-party notices](THIRD-PARTY-NOTICES.txt) for the Steinberg VST 3 SDK and its components.

The [complete corresponding source ZIP](https://github.com/raphael-foliveira/DundasBus/releases/download/v0.6.1/DundasBus-0.6.1-Corresponding-Source.zip) includes the tagged project, tests, build scripts and the SDK sources required for the Windows build. GitHub's automatic source archives contain only the project.

## Changes in 0.6.0

Use the **Cubic / Clip** switch in Summing to choose how peaks reach the compressor. Cubic stays selected for new instances and sessions saved with earlier versions. The switch is automatable and changes curves over 15 ms without adding latency.

- **Cubic** rounds peaks gradually and adds harmonics even at lower levels.
- **Clip** shaves transients with a fixed 10% knee. With Emphasis flat, the curve stays linear until about 0.9 dB below the threshold. The final Clipper's Knee knob is independent.

For light peak control, choose Clip, leave Summing Emphasis flat and raise Drive until the Summing LED just flashes yellow on the strongest hits. At 0 dB Drive the internal threshold is −1 dBFS. Each additional dB of Drive lowers that threshold by 1 dB relative to the trimmed input. The existing inverse trim compensates the drive gain.

Summing shapes transients before compression. Its oversampling filter and later processing can raise peaks again. Use the separate Clipper for a pre-Output sample ceiling. Save a project copy before upgrading if you might need to return to 0.5.0.

## Changes in 0.5.0

- **Zero Latency** runs at 1× for tracking and offline export. Stop the transport before switching. The setting is saved per instance, and switching back restores the selected oversampling rate and 60 samples of delay. Older sessions open in normal mode. Save a project copy before upgrading if you may need to return to an older version.
- **Clipper** now catches sample overshoots after the oversampling filter. With the clipper fully enabled and global bypass off, the ceiling applies to samples **before Output trim**. Positive trim, bypass and intersample peaks can exceed it. Use a true-peak limiter downstream if you need a true-peak ceiling.
- **Lower CPU use** in oversampled processing and settled global bypass. See [Performance](Performance.md) for the benchmark and bypass behavior.

The final clamp runs at the host sample rate. When it catches bright, heavily clipped peaks, harmonics can fold back into the audible band even at 4×. In a 48 kHz stress test with a 19 kHz sine at 0.95 amplitude and a −6 dBFS hard ceiling, the output peak fell from −2.67 to −6.00 dBFS while the folded 9 kHz component rose from −66.9 to −16.7 dBc. The old version clipped this tone much less. For gentler results on bright material, reduce the level into the clipper or raise its threshold.

## Changes in 0.4.1

Both Emphasis Gain knobs now cover ±24 dB. The middle half of the knob covers −6 to +6 dB, keeping the original sensitivity around zero. Turn the knob continuously or right-click for −24, −12, −6, −3, 0, +3, +6, +12 or +24 dB.

Saved 0.4.0 settings retain their gain in dB. Check existing DAW automation outside ±6 dB. The same normalized automation points can now produce a larger boost or cut. Keep a copy before saving if you need to return to an earlier version.

## Changes in 0.4.0

- **Summing and Amplifier** each have small Freq and Gain knobs. Click the Emphasis heading to bypass either pair without losing its settings.
- **Compressor** has a conventional threshold, ratio and knee, with attack and release informed by measurements of Pro-C 3 Bus. Short hits recover faster than sustained material.
- **Amplifier** replaces the two tube stages with a Tanh curve and a continuous Bias control.
- Latency drops from 120 to 60 samples at every oversampling setting.

## Install or upgrade

Download the [Windows x64 package](https://github.com/raphael-foliveira/DundasBus/releases/download/v0.6.1/DundasBus-0.6.1-Windows-x64.zip) and extract it. Close your DAW and back up earlier bundles outside your plug-in scan paths. Copy the complete `DundasBus.vst3` folder to `%LOCALAPPDATA%\Programs\Common\VST3\` or replace the existing copy in its original location. Rescan and look for **DundasBus** by **DundasDSP**.

When upgrading from 0.3.0 or earlier, the plug-in ID stays the same. Saved compressor settings are converted to the new ranges. Auto becomes 100 ms and releases longer than 1000 ms become 1000 ms. HF Lift and tube Balance are retired. Bias and emphasis gain start at zero. Existing mixes will sound different. Check any Ratio, Attack and Release automation because their normalized ranges changed. Save a project copy before upgrading.

The experimental **DundasBus Preview** had a separate plug-in ID. Replace Preview instances manually and copy their settings before removing that bundle.

## Signal path

For a level-matched comparison, adjust Output to match bypass. The sections run in the order shown.

1. **Summing** uses Cubic or Clip before the compressor. Input is a global trim and stays active when Summing is off.
2. **Compressor** applies the same gain to both channels. Try 2:1, 30 ms attack, 100 ms release and 6 dB knee. Adjust Threshold for 1–3 dB reduction. A 1:1 ratio produces zero compression. Knee controls the transition width around Threshold. Sidechain HPF changes only detection. Makeup affects the compressed signal before Mix.
3. **Amplifier** uses PeakShifter-style Tanh. At zero Bias both halves are symmetrical. Raising Bias reduces positive headroom by up to two thirds and introduces even harmonics. A 5 Hz DC servo tracks only the extra distortion due to bias. Start at 20–30% Bias and bring up Drive to taste.
4. **Clipper** trims peaks with an adjustable knee. 0% hard clips. When Clipper is fully enabled, a final sample-rate safety clamp catches peaks above the threshold after oversampling. The clamp can introduce some aliasing when it engages, especially at high frequencies. Output trim, intersample peaks and global bypass can still exceed the internal threshold.

## Emphasis

Summing and Amplifier each have an independent pair of shelving filters. Drag the Freq and Gain knobs vertically or use the mouse wheel. Double-click to type frequency in Hz or gain in dB. Click **Emphasis** to compare with the shelves bypassed. Each pair defaults to 3.5 kHz and 0 dB. Frequency spans 100 Hz to 16 kHz and gain spans ±24 dB. At extreme settings, start with Drive low and compare at matched loudness.

Try +3 dB at 3.5 kHz on Summing to round bright transients earlier, or −3 dB on Amplifier to ease off the highs. Each stage boosts or cuts the highs going into the curve and applies the inverse filter to the distortion it adds. Quiet signals remain flat. Loud sounds in one band can still affect other bands because each stage uses one full-band curve.

## Controls and metering

Use Shift to fine-tune, Ctrl-click to reset, and double-click for numeric entry. Right-click Ratio, Attack or Release to choose a marked value. All three adjust continuously. The ranges are 1:1–10:1, 0.1–100 ms and 20–1000 ms.

The three LEDs show peak attenuation inside each curve (including the Clipper safety clamp), held for 160 ms. Green starts at 0.01 dB, yellow at 1 dB, orange at 3 dB and red at 6 dB. The IN and OUT meters use a −18 dBFS peak sine for 0 VU. The vertical meters show sample peaks.

## Timing

This is an original linked feed-forward compressor. The static curve is a straight ratio above a quadratic knee. Timing is informed by Pro-C 3 Bus measurements. Release always adapts to the length of the hit. Short peaks recover faster and sustained sounds leave a longer tail. There is no separate Auto position.

The detector takes the larger absolute channel after filtering and holds peaks for 1 ms. All three nonlinear stages support 1x, 2x and 4x oversampling. Normal mode uses 60 samples of latency at every oversampling setting, including bypass.

Click **Zero Latency** in the header to run the same signal path directly at 1x with zero added samples, including global bypass. Oversampling controls are disabled while this mode is on, but the previous oversampling setting is retained for when you switch back. Zero Latency also applies to offline exports and is saved per instance. Older project states continue to load in normal mode. Switch while the transport is stopped so the host can update plug-in delay compensation. The direct 1x nonlinear stages can introduce more aliasing than oversampled normal mode.

## Build and test

Use Visual Studio 2022 with Desktop development with C++, the Windows SDK and CMake 3.25 or newer. Extract the corresponding source ZIP to a short writable path, keeping `DundasBus` and `vst3sdk` side by side. From the extracted `DundasBus` folder, run the following in PowerShell. For a Git checkout, place the SDK at the revisions in [third-party notices](THIRD-PARTY-NOTICES.txt) beside the repository or add `-DVST3_SDK_PATH=C:/dev/vst3sdk` to the configure command with your SDK path.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DBUILD_TESTING=ON
cmake --build build --config Release --target EditorTests DspTests --parallel 6
ctest --test-dir build -C Release --output-on-failure
```

The SDK runs its validator during the plug-in build. The resulting bundle is under `build/VST3/Release`. SignalPath checks the engine and Editor loads the binary in a hidden native host. To render the editor, append paths for the idle, running, enlarged, emphasis, Zero Latency and Clip PNGs to the EditorTests command.

```powershell
.\build\Release\EditorTests.exe .\build\VST3\Release\DundasBus.vst3\Contents\x86_64-win\DundasBus.vst3 idle.png meters.png large.png emphasis.png zero.png clip.png
```

