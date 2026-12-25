# SineSoda

SineSoda is a free, open-source VST3 plug-in for exploring time-frequency
analysis on live audio. It gives researchers, engineers, educators, and curious
listeners a shared interface for comparing 15 spectral and time-frequency
representations while the audio passes through unchanged.

The project is intended to be useful beyond a single production workflow. It
can help with choosing a representation for an analysis pipeline, investigating
an unfamiliar signal, demonstrating time-frequency trade-offs, or testing a new
idea against an existing method. The implementation, algorithm notes, tests,
and build configuration are open for inspection and extension.

[Download for macOS](https://github.com/djm3622/SineSoda/releases/latest/download/SineSoda-macOS-universal.zip)
| [Download for Windows](https://github.com/djm3622/SineSoda/releases/latest/download/SineSoda-Windows-x64.zip)
| [Project page](https://djm3622.github.io/SineSoda/)

Version 2.0.0 runs on macOS 11 or later (Apple silicon and Intel) and on 64-bit
Windows 10 or later. It includes:

- calibrated STFT plus logarithmic, mel, Bark, and ERB filterbanks;
- CQT and VQT with selectable bins/octave, Q, and gamma;
- Morlet and generalized Morse CWTs, Stockwell transform, frequency-reassigned
  STFT, synchrosqueezed CWT, chroma, Haar wavelet packets, and a smoothed
  pseudo-Wigner-Ville distribution;
- 1,024-8,192 point FFTs, five windows, four hop ratios, 24-512 display bands,
  an adjustable analysis range, tuning of ±100 cents, and native/log/linear display axes;
- viridis, magma, inferno, turbo, grayscale, and Wave Candy-inspired palettes;
- a calibrated dBFS color bar with +6 dB headroom, adjustable floor/ceiling,
  hover readout, freeze, a piano-key frequency ruler with octave labels,
  scrollable Native/Linear pitch viewports, a full-range logarithmic piano
  view, and a resizable dark UI with horizontal parameter sliders;
- mono and stereo VST3 layouts with bit-exact pass-through. The project keeps
  all parameters, bypass, and the editor size. Projects saved with 1.0.0 load.

## Architecture and real-time behavior

`ProcessBlock()` copies the audio to the output and writes mono samples into a
preallocated lock-free queue. The audio thread never takes a lock or allocates
memory in SineSoda's code; a parameter change on that thread only sets a flag.
A timer on the host's main thread reads the flag and hands the new settings to
the analysis thread.

One `std::thread` per plug-in instance owns all transform state and sends
finished frames to the editor through a bounded queue. Settings are applied
within about 100 ms, also while a parameter is being automated; building a large
transform can add to that. Setting a parameter to the value it already has does
nothing. The analysis stops while the editor is closed or frozen, so a hidden
analyzer costs almost no CPU time.

Each analysis frame becomes one pixel column at the right-hand `NOW` edge, and
older columns move left. The time ruler follows the actual frame rate.
Freeze keeps the current picture until it is switched off, even if you change
other settings or close and reopen the editor. The frozen picture itself is not
saved in the project.

CQT, VQT, and the wavelet transforms (Morlet, Morse, Stockwell, synchrosqueezed)
take their rows from the low cutoff, the high cutoff, and bins/octave. The rows
lie on the A4 = 440 Hz note grid, shifted by Tuning. The Bands setting does not
affect them. See [docs/ALGORITHMS.md](docs/ALGORITHMS.md) for which settings
each transform uses.

The history is drawn as one image, interpolated between neighboring rows. If the
editor is wider than the largest image, the image is stretched to the plot.

The analysis measures how long a frame takes on your computer. If a transform is
too slow for the chosen speed, it makes frames less often and says so under the
plot. If it still falls behind, by half a second or slightly more for slow
settings, it skips old audio and leaves that part of the picture empty. Neither
changes the audio that passes through.

See [docs/ALGORITHMS.md](docs/ALGORITHMS.md) for definitions, parameter effects,
and implementation boundaries.

## Build

Requirements:

- CMake 3.25 or newer;
- Ninja;
- a C++20 compiler (AppleClang/Xcode command-line tools on macOS, or Visual
  Studio 2022 Build Tools on Windows);
- Git and network access for the first configure.

The first plug-in configure downloads pinned iPlug2 and Steinberg VST3 SDK
sources into the ignored `_deps/` directory, and later builds reuse them. On
Windows, iPlug2 also downloads WebView2 headers for each new build directory;
SineSoda does not use them.

```sh
make bootstrap
make build
```

The debug bundle is written to `build/debug/out/SineSoda.vst3`. For an optimized
universal macOS bundle (arm64 + x86_64):

```sh
cmake --preset release
cmake --build --preset release
```

On Windows, run the same commands from a Developer PowerShell. To build only
the native architecture on macOS, configure with
`-DSINESODA_UNIVERSAL_MACOS=OFF`. Local macOS bundles are ad-hoc signed by
default; production distribution still requires an Apple Developer ID
signature and notarization. If you built an earlier version, delete `build/` first: CMake keeps
the old minimum macOS version in existing build directories.

To use an existing iPlug2 checkout:

```sh
cmake --preset release -DIPLUG2_DIR=/absolute/path/to/iPlug2
```

If its `Dependencies/IPlug/VST3_SDK` placeholder is empty, CMake populates it
from the pinned SDK source.

## Test and validate

```sh
make check       # format check (when clang-format is installed) + core tests
make sanitize    # ASan + UBSan core tests
make test-plugin # the plug-in inside iPlug2's VST3 wrapper (Linux, no display)
make benchmark   # manual release-mode transform timing table
make qa-macos    # 15 transforms x 9 rates x 6 host block patterns + proof artifacts
```

VST3 host validation, FL Studio installation, and the detailed test matrix are
documented in [docs/TESTING.md](docs/TESTING.md).

## Install in FL Studio

Download and extract the archive for your system, then copy `SineSoda.vst3` to
the per-user VST3 directory:

- macOS: `~/Library/Audio/Plug-Ins/VST3/`
- Windows: `%LOCALAPPDATA%\Programs\Common\VST3\` or another folder configured
  in FL Studio's Plugin Manager

Then open **Options > Manage plugins**, run **Find installed plugins**, and add
SineSoda to a mixer effect slot. It is an analyzer effect, not a generator.
See [docs/INSTALL.md](docs/INSTALL.md) for platform-specific Gatekeeper and
Windows troubleshooting.

## Project status

What has been tested, and what has not:

- The analysis code has automated tests, also run with ASan and UBSan.
- The plug-in code is tested on Linux inside iPlug2's VST3 wrapper with a
  stand-in for the display. It passed Steinberg's validator there too.
- On macOS, version 1.0.0 was used in FL Studio 2026. The 2.0.0 changes have not
  been tried by hand in FL Studio yet.
- On Windows, we have not yet used SineSoda in FL Studio on a real computer. The
  2.0.0 fixes for missing text and for display scaling above 100% were checked
  in the build files and the Linux tests, not on a Windows screen.
- Every release archive is built, checked, and loaded in Steinberg's validator
  on macOS and Windows by GitHub Actions before it is published. The validator
  does not look at the picture.

Reports from Windows users are especially useful. Details are in
[docs/TESTING.md](docs/TESTING.md).

SineSoda is licensed under Apache-2.0. Contributions, validation on additional
hosts and hardware, and discussions about new analysis methods are welcome.
Third-party versions are in [THIRD_PARTY.md](THIRD_PARTY.md), and the license
texts that ship with the plug-in are in
[THIRD_PARTY_NOTICES.txt](THIRD_PARTY_NOTICES.txt).
