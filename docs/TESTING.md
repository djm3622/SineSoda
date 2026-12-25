# Testing and validation

## Core tests

`SineSodaTests` is a test program without dependencies, registered with CTest.
It covers:

- the FFT, frequency scales, and every transform: level, position, and settings;
- streaming: exact hops, the same result for every host block size, and gaps;
- the analysis thread: queues, overload, settings changes, and closing the
  editor;
- the picture: history, freeze, time and frequency axes, scrolling, and drawing.

Run normal and sanitizer configurations with:

```sh
make test
make sanitize
```

Sanitizers are enabled for both compilation and linking of the DSP/runtime
library and test executable on Clang/GCC platforms.

## Plug-in tests

`make test-plugin` runs on Linux. It builds `src/plugin/SineSoda.cpp` inside
iPlug2's real VST3 wrapper, but replaces the window and the graphics with small
stand-ins in `tests/plugin/`. The tests cover:

- bit-exact pass-through;
- loading 1.0.0 states, later states, and damaged states;
- bypass and editor size after a project is reopened;
- parameter mapping, the order of saved parameters, and settings updates with
  the editor closed;
- the editor size at 100-200% Windows display scaling, and overlapping controls
  from 720 x 420 to 2560 x 1600;
- the picture after repeated parameter values, transport stops, and reopening
  while frozen.

These tests do not draw anything. They do not replace a look at the plug-in on
macOS and Windows.

## Exhaustive macOS analyzer matrix

`make qa-macos` builds and runs `SineSodaExhaustiveQA`. The matrix covers all
15 transforms at 22.05, 32, 44.1, 48, 88.2, 96, 176.4, 192, and 384 kHz. Each
of those 135 cases is run as one contiguous buffer, at fixed host blocks of 1,
32, 64, 512, and 2,048 samples, and with the repeating variable pattern
`1, 17, 64, 511, 3, 1024, 29`.

The gate checks frame dimensions and metadata, finite nonnegative magnitudes
and frequency coordinates, Nyquist bounds, reassigned-time coordinates,
measurable response to a deterministic multicomponent signal, and exact final
frame equality across every host block partition. The macOS run for version 1.0.0 passed
135/135 cases with a maximum block-partition delta of zero. The files in
`artifacts/qa/` are from that version; run the command again for current ones.

Generated evidence is written to `artifacts/qa/macos-exhaustive/`:

- `transform-matrix.json` is the machine-readable result;
- `transform-matrix.md` is the complete human-readable table;
- `transform-previews.svg` and the checked PNG rendering show actual analyzer
  frames for every transform at 48 kHz using a deterministic chirp, two tones,
  and three transients.

The proof image uses the plug-in's viridis mapping and fixed -96 to 0 dBFS
range for every panel. With a fixed 2,048-sample analysis
window, conventional FFT and wavelet localization becomes coarser as sample
rate increases. CQT/VQT instead preserve frequency geometry by increasing
their required sample support, which is visible in the report and should be
treated as a latency/resolution tradeoff rather than a block-size failure.

## Performance audit

`make benchmark` builds an optimized manual benchmark. It reports median
single-frame latency and a transform-only maximum frame rate for all catalog
entries at 48 kHz, FFT 2,048, and 192 requested bands. It is intentionally not
a CTest pass/fail gate because shared CI machines have unstable timing.

Interpret CQT/VQT results together with their required window: the default
20 Hz CQT needs about 81,906 trailing samples (1.71 seconds at 48 kHz), even
when its CPU time is low enough for live updates.

## VST3 validation

Build an optimized plug-in, then run Steinberg's validator:

```sh
cmake --preset release
cmake --build --preset release --target SineSoda-vst3
/path/to/validator build/release/out/SineSoda.vst3
/path/to/validator -e build/release/out/SineSoda.vst3
```

The validator comes with the pinned SDK in `_deps/vst3sdk-src`;
`.github/workflows/build.yml` shows how to build it. The standard suite exercises factory discovery, buses, 32/64-bit processing,
silence, flush, state, parameters, editor classes, and lifecycle behavior. The
`-e` suite substantially expands randomized process/state/parameter cases.

The validator does not check what the editor looks like.

### Results for 2.0.0

- The plug-in code in a Linux VST3 module without graphics: 47/47 standard and
  537/537 extensive tests passed. That module had the new drawing and
  analysis-thread code, but not yet the new transform code.
- The release archives for macOS and Windows go through both suites in GitHub
  Actions. See the run for the release tag.

### Results for 1.0.0 on macOS

- Steinberg's validator: 47/47 standard and 537/537 extensive tests, on a
  development build shortly before 1.0.
- FL Studio 2026 v26.1.1.5313 found and registered SineSoda as an effect. The
  transform menu, resizing, and reloading a saved project worked. This has not
  been repeated with 2.0.0.
- Captures are in `artifacts/qa/macos-performance-fix/`.

## Release checks

`.github/workflows/build.yml` runs for every push and pull request, and before
every release. It runs the core tests with sanitizers and the plug-in tests on Linux.
For macOS and Windows it then builds the archive, unpacks it, and checks that:

- the license and third-party notices are inside;
- the version in the bundle matches `src/plugin/config.h` and the release tag;
- the Mac binary contains arm64 and x86_64, needs no more than macOS 11, and has
  a valid ad-hoc signature;
- the Windows binary contains the font under the name the plug-in looks up;
- Steinberg's validator passes, standard and extensive. The Intel half of the Mac
  binary is included if the build machine has Rosetta.

`tools/check_bundle.py path/to/SineSoda.vst3` runs the version, architecture, and
font checks on any computer with Python 3.

## FL Studio smoke test

1. Copy the bundle to the VST3 directory from [INSTALL.md](INSTALL.md).
2. Open **Options > Manage plugins** and run **Find installed plugins**.
3. Confirm SineSoda reports `ok`, `VST3`, and `Effect`.
4. Insert it in a mixer effect slot and verify that audio remains bit-identical
   with the effect enabled. On Windows, check that all text is visible and that
   the editor fills its window at 100%, 125%, 150%, and 200% display scaling.
5. Play a sine sweep and inspect ridge direction and hover frequency.
6. Exercise every transform, palette, display scale, freeze/unfreeze, and editor
   resize. In Native/Linear modes, wheel-scroll over the piano or plot and
   confirm the keys, grid, spectrogram, and teal viewport indicator move
   together. Confirm Log returns to the complete piano range.
7. Save, close, and reload a project to verify the parameters, bypass, and editor size.
   Open a project saved with 1.0.0 as well.
8. Repeat at 22.05, 32, 44.1, 48, 88.2, 96, 176.4, 192, and 384 kHz and
   with host block sizes 1, 32, 64, 512, and 2,048 where the host permits.

Steinberg's validator checks the VST3 rules. FL Studio also shows problems with
scanning, resizing, focus, and drawing that the validator cannot see.

## Platform matrix

| Platform | Automated build and validator | Used by hand in FL Studio |
|---|---|---|
| macOS arm64 | GitHub Actions | 1.0.0 yes, 2.0.0 not yet |
| macOS x86_64 | GitHub Actions, validator only with Rosetta | Not yet |
| Windows x64 | GitHub Actions | Not yet |
