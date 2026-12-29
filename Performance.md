# Measuring the residual FIR and bypass

After the [Windows build](README.md#build-and-test), build the optional engine benchmark and save the CSV output.

```powershell
cmake --build build --config Release --target DspBench
.\build\Release\DspBench.exe 512 7 | Set-Content -Encoding ascii build\engine.csv
```

The arguments specify 64-frame blocks per pass and measured passes per case. Use an odd pass count. One untimed warm-up precedes each case. The runner reports median nanoseconds per host frame. The checksum includes audio and meter readings across all passes. Compare runs with the same arguments, compiler settings, CPU affinity and power profile.

For an A/B with v0.4.1, copy the same DspBench.cpp beside the reference Dsp.h in a separate checkout. From an x64 Visual Studio developer shell in each source folder, compile with `cl /nologo /std:c++17 /O2 /DNDEBUG /EHsc /fp:precise /MT DspBench.cpp` and run `.\DspBench.exe 512 7`.

## Coverage

- The runner uses precomputed stereo two-tone input at 44.1, 48 and 96 kHz, mono and stereo, 1×, 2× and 4×. It measures defaults, driven settings, each of those in settled global bypass, and all four modules disabled.
- The driven case uses +12 dB on both drives, +12 and −9 dB emphasis, 80% bias and an enabled −12 dBFS clipper.
- The meters flag toggles internal peak collection. The level meters run in both cases. The engine test excludes plug-in hosting and drawing. Measure editor polling and painting separately in a host.

## Bypass behavior

Settled bypass still processes Summing and the compressor detector. It skips Clipper processing and can skip the Amplifier curve when emphasis is flat, bias is zero and the DC servo has settled. Input metering follows trimmed input, output metering follows compensated dry audio, and the processing meters receive zero reduction.

On re-entry, the first 40 samples of the 15 ms transition rebuild Clipper history while the output stays dry. If the Amplifier curve also slept, the transition reserves another 20 samples for pending contributions. The wet fade uses the remainder of the transition. No samples are added to the reported or actual path delay.

SignalPath compares the FIR to a scalar reference across phase changes and ring wraparound. It also checks re-entry against a continuously running wet engine, including release, delayed dry output and meter behavior.
