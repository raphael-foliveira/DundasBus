# DundasBus 0.3.0

A fixed-order stereo buss processor for the DundasDSP suite. Windows x64 VST3, mono or stereo, with 32-bit and 64-bit host buffers.

![DundasBus in the native editor](DundasBus.png)

## New in 0.3.0

**Ratio, Attack and Release** now move continuously between their original settings. Drag, scroll or double-click to type a ratio (2–10), attack (0.1–30 ms) or release (100–2000 ms). Turn Release fully clockwise for Auto. Right-click any of these knobs for the original menu. The ticks mark those settings.

The compressor now follows measurements of RF-BUS more closely. At the default 6 dB Knee, changing Ratio also changes the onset of compression and the speed of attack on loud peaks. Auto recovers quickly after a short hit and holds more gain reduction after sustained audio.

The clipper has the same four-color LED and 160 ms hold as Summing and Amplifier. Both VU scales now read 0, 1, 2, 3 in red.

**Session recall** — Versions 0.1.0 and 0.2.0 retain their parameter IDs and saved knob positions. Existing mixes can sound different because the compressor has changed. Automation at the old switch marks retains its values. Points between marks now interpolate freely. Keep a copy of older sessions before saving because older builds cannot read the 0.3.0 state.

## Amplifier and activity LEDs

The Amplifier has a single **Balance** knob. Turning it left favors Pentode and turning it right favors Triode. The readout shows Pentode / Triode drive settings, from 65 / 35 through 50 / 50 to 35 / 65. The tubes run in series. Their individual drive settings move in opposite directions, with a trim to keep small-signal gain constant. HF Lift is now one illuminated on/off button.

Ctrl-click Balance to return to center. Double-click to type the Triode value (35–65). The same value appears in DAW automation as **Balance (Triode)**. Sessions from 0.1.0 load at 50 / 50.

The **Summing**, **Amplifier** and **Clipper** lamps measure instantaneous peak attenuation inside the individual curves, with a 160 ms hold across both channels. The Amplifier displays whichever tube rounds peaks more. The Clipper also shows the held value in dB. These readings describe peak reduction inside each stage. THD and final output peaks are separate measurements.

| Lamp | Peak attenuation |
| --- | --- |
| Off | Below 0.01 dB or bypassed |
| Green | 0.01 to under 1 dB |
| Yellow | 1 to under 3 dB |
| Orange | 3 to under 6 dB |
| Red | 6 dB or more |

## Install and audition

Close the DAW, extract the Windows archive and copy the entire `DundasBus.vst3` folder to `%LOCALAPPDATA%\Programs\Common\VST3\`. If upgrading, back up the old bundle outside the scan paths and replace it in its original location. Keep a single installed copy. Rescan new or modified VST3 plug-ins in the DAW. Find **DundasBus** under **DundasDSP**. No other audio plug-ins are required.

Start with the clipper off. Set the compressor threshold for 1–3 dB of gain reduction during the loudest section. Match the bypassed level with Output before comparing. Click the power symbol next to each section for individual comparisons. The upper right power button bypasses the entire chain.

## Signal path

1. **Input** is a clean global trim. The IN meter follows this trim.
2. **Summing** runs the symmetrical cubic curve from DundaStrip and PeakShifter with a fixed internal −1 dBFS threshold. Drive defaults to −9 dB with the opposite trim applied afterward. Input stays active when Summing is off.
3. **Compressor** uses a shared detector and one gain value for both channels. Knee blends a hard knee at 0 dB into the measured response at 6 dB. Higher values broaden the transition. The sidechain high-pass affects detection only, with Off at 0 Hz. Start with 30 ms attack and Auto release for punch. Try 10 ms and 100 ms for a tighter response. Makeup feeds the compressed path, then Mix blends it with the post-Summing signal. GR displays the wet-path reduction before Mix.
4. **Amplifier** uses the two TubeBox 1.6.0 stages and the intervening filters. Both stages default to 50. Drive defaults to −12 dB with compensating trim. HF Lift is off initially. Turn it on to hear the original presence lift. The compensation follows the drive value, so some loudness variation from saturation is expected.
5. **Clipper** uses the PeakShifter quadratic knee and starts off. At 0% it hard clips. At 25% it matches the DundaStrip Soft curve. Set a threshold for occasional reduction, then adjust Output separately.
6. **Output** is a clean trim after all modules. The OUT meters measure this signal. Oversampling filters and output trim can cause peaks above the internal clip threshold. Use a separate true-peak limiter when delivery requires a guaranteed ceiling.

## Controls and timing

Drag vertically or use the wheel. Hold Shift for fine adjustment, Ctrl-click to restore a default, double-click a continuous knob to enter a value, and right-click Ratio, Attack or Release to select from a menu. Hover over a control for its help text.

The Off, 2× and 4× settings apply to all three nonlinear stages. The detector and gain computer run at the host rate. The default is 4×. Total reported and measured latency is 120 samples (2.5 ms at 48 kHz), including bypass. The VU meters use a −18 dBFS peak sine for 0 VU. The right-hand columns show sample peaks.

## Development notes

The compressor is an original linked feed-forward design. The detector takes the larger absolute channel after optional filtering, holds peaks for 1 ms and smooths gain reduction in dB. The manual release marks use approximate exponential time constants of 80, 117, 225 and 413 ms. Auto combines a 43 ms fast recovery with a slower memory that decays over about 4.2 seconds. The model approximates RF-BUS dynamics. Color comes from the independent Summing and Amplifier stages.

For comparison, set RF-BUS Threshold to 0 and disable Auto Gain. Set DundasBus Threshold to −22 dB and Knee to 6 dB. Disable Summing, Amplifier, Clipper and both sidechain filters. At 48 kHz with a 1 kHz stereo sine stepping from −48 to −12 dBFS peak for 500 ms, 10 ms attack and 100 ms release, the following reductions were measured in 1 ms windows. The pairs show RF-BUS / DundasBus in dB.

| Ratio | First 10 ms, last window | End of tone | 100 ms into recovery |
| --- | --- | --- | --- |
| 2:1 | 2.30 / 2.25 | 5.75 / 5.70 | 1.66 / 1.66 |
| 4:1 | 2.81 / 2.83 | 5.05 / 5.03 | 1.46 / 1.47 |
| 10:1 | 3.53 / 3.50 | 4.59 / 4.62 | 1.33 / 1.35 |

These are calibration checks at one level and timing. For music, match gain reduction first and then match output level before comparing.

The editor, meter ballistics and VST3 plumbing derive from DundaStrip. The local Tube directory contains the original TubeBox DSP and tables. The build has its own processor and controller IDs. Store new parameters at the end of the list in Params.h and update state migration for any layout changes.

## Build and test

Use Visual Studio 2022 Desktop development with C++, CMake 3.25+ and a complete Steinberg VST3 SDK 3.8 checkout. From this source folder, run the following in PowerShell, adjusting the SDK path.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DVST3_SDK_PATH=C:/dev/vst3sdk
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --output-on-failure
```

The SDK runs its validator during the plug-in build. The resulting bundle is under `build/VST3/Release`. SignalPath checks the engine and Editor loads the binary in a hidden native host. To render the editor, append paths for the idle, running and enlarged PNGs to the EditorTests command.

```powershell
.\build\Release\EditorTests.exe .\build\VST3\Release\DundasBus.vst3\Contents\x86_64-win\DundasBus.vst3 idle.png meters.png large.png clipper.png
```

