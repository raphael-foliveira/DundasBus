# DundasBus Preview

An experimental Windows x64 VST3 for comparing a simpler signal path with DundasBus 0.3.0. It has a separate plug-in ID and saves its own state. You can keep both installed.

![DundasBus Preview](DundasBus.png)

## Audition

Copy the entire `DundasBusPreview.vst3` folder to `%LOCALAPPDATA%\Programs\Common\VST3\` and rescan in your DAW. Search for **DundasBus Preview**. For a level-matched comparison, use the same source, listen to one instance at a time, and adjust Output. The sections run in the order shown.

1. **Summing** rounds peaks with the cubic curve. Input is a global trim and stays active when Summing is off.
2. **Compressor** applies the same gain to both channels. Try 2:1, 30 ms attack, 100 ms release and 6 dB knee. Adjust Threshold for 1–3 dB reduction. A 1:1 ratio produces zero compression. Knee controls the transition width around Threshold. Sidechain HPF changes only detection. Makeup affects the compressed signal before Mix.
3. **Amplifier** uses PeakShifter-style Tanh. At zero Bias both halves are symmetrical. Raising Bias reduces positive headroom by up to two thirds and introduces even harmonics. A 5 Hz DC servo tracks only the extra distortion due to bias. Start at 20–30% Bias and bring up Drive to taste.
4. **Clipper** trims peaks with an adjustable knee. 0% hard clips. Output trim and oversampling filters can raise peaks above the internal threshold.

## Emphasis

Summing and Amplifier each have an independent pair of shelving filters. Drag the frequency and gain values vertically. Double-click to type frequency in Hz or gain in dB. Click **Emph** to compare with the shelves bypassed. Both default to 0 dB gain.

Try +3 dB at 3.5 kHz on Summing to round bright transients earlier, or −3 dB on Amplifier to ease off the highs. Each stage boosts or cuts the highs going into the curve and applies the inverse filter to the distortion it adds. Quiet signals remain flat. Loud sounds in one band can still affect other bands because each stage uses one full-band curve.

## Controls and metering

Use Shift to fine-tune, Ctrl-click to reset, and double-click for numeric entry. Right-click Ratio, Attack or Release to choose a marked value. All three adjust continuously. The ranges are 1:1–10:1, 0.1–100 ms and 20–1000 ms.

The three LEDs show peak attenuation inside each curve, held for 160 ms. Green starts at 0.01 dB, yellow at 1 dB, orange at 3 dB and red at 6 dB. The IN and OUT meters use a −18 dBFS peak sine for 0 VU. The vertical meters show sample peaks.

## Timing

This is an original linked feed-forward compressor. The static curve is a straight ratio above a quadratic knee. Timing is informed by Pro-C 3 Bus measurements. Release always adapts to the length of the hit. Short peaks recover faster and sustained sounds leave a longer tail. There is no separate Auto position.

The detector takes the larger absolute channel after filtering and holds peaks for 1 ms. All three nonlinear stages support 1x, 2x and 4x oversampling. Total latency is 60 samples in every mode, including bypass.

## Build and test

Use Visual Studio 2022 Desktop development with C++, CMake 3.25+ and a complete Steinberg VST3 SDK 3.8 checkout. From this source folder, run the following in PowerShell, adjusting the SDK path.

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DVST3_SDK_PATH=C:/dev/vst3sdk
cmake --build build --config Release --parallel 6
ctest --test-dir build -C Release --output-on-failure
```

The SDK runs its validator during the plug-in build. The resulting bundle is under `build/VST3/Release`. SignalPath checks the engine and Editor loads the binary in a hidden native host. To render the editor, append paths for the idle, running, enlarged and emphasis PNGs to the EditorTests command.

```powershell
.\build\Release\EditorTests.exe .\build\VST3\Release\DundasBusPreview.vst3\Contents\x86_64-win\DundasBusPreview.vst3 idle.png meters.png large.png clipper.png
```

