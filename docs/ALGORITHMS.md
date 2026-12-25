# Algorithms and parameters

All magnitudes use linear amplitude internally and are converted to dBFS only
for display. Every transform is calibrated so that a steady sine of amplitude
`A` reads about `A` at its row: a full-scale sine reads about 0 dB. See
[Level accuracy](#level-accuracy) for the tolerance of each transform.

## Transform catalog

| Transform | Best suited to | Main trade-off and relevant parameters |
|---|---|---|
| STFT | General spectral inspection, transients, mixing | Fixed linear frequency resolution `sampleRate / FFT size`. Larger FFTs sharpen frequency and smear time. Window controls leakage; speed controls hop. |
| Log filterbank | Musical spectra with compact log-frequency rows | Triangular filters over one STFT. `Bands`, low/high frequency, FFT size, window. |
| Mel | Perceptual speech/audio overview | Mel-spaced triangular filters emphasize resolution at lower frequencies. Same filterbank parameters. |
| Bark | Critical-band-style auditory analysis | Bark-spaced filters approximate human critical bands. Same filterbank parameters. |
| ERB | Cochlear/auditory resolution | ERB-rate-spaced filters provide a smooth auditory scale. Same filterbank parameters. |
| CQT | Notes, harmonics, tuning, wide musical ranges | Constant relative bandwidth. Long low-frequency windows create inherent latency. `Bins/octave`, Q, tuning, low/high, window. |
| VQT | CQT-like pitch resolution with shorter low-frequency windows | Uses bandwidth `f/Q + gamma`; increasing gamma shortens low-frequency windows and weakens strict constant-Q behavior. |
| Morlet CWT | Ridges, chirps, multiscale events | Analytic Gaussian/Morlet frequency responses with `omega0 = 6 Q`. FFT size limits time support and low-frequency resolution. `Bins/octave`, Q, tuning, low/high. |
| Morse CWT | Tunable analytic wavelet analysis | Peak-normalized generalized Morse response with gamma fixed to 3 and `beta = 20 Q`. Same parameters as Morlet. |
| Stockwell | S-transform style frequency-dependent localization | Magnitude of the Gaussian S-transform, `omega0 = 2 pi Q`. At equal Q it is almost the same picture as Morlet. Same parameters as Morlet. |
| Reassigned STFT (frequency) | Sharper sinusoidal and chirp ridges | Moves the energy of each bin to its local frequency, estimated from the derivative of the selected window. The current renderer uses frequency reassignment; time offsets remain available in `SpectralFrame` for a future nonuniform-time renderer. |
| Synchrosqueezed CWT | Concentrated instantaneous-frequency ridges | Moves Morlet coefficients to the row nearest their instantaneous frequency. Keeping the maximum, not the sum, avoids gain from rows that see the same tone. Same parameters as Morlet. |
| Chroma | Harmony, chords, pitch-class activity | Folds the power of reassigned STFT bins into 12 pitch classes. Tuning, FFT size, and low/high range matter; the window is always Hann. Octave information is intentionally discarded. |
| Haar wavelet packet | Orthogonal multiresolution/transient analysis | Full dyadic Haar packet tree. The tree has the largest power of two no greater than `Bands` and FFT size; bands outside the low/high range are left out. Haar filters are short, so tones leak into other bands. |
| Smoothed pseudo-Wigner-Ville | High-resolution single-component structure | Time- and lag-smoothed quadratic distribution of the analytic signal. Each of the `Bands` rows shows the largest value inside it. Cross-terms can appear halfway between two components. Negative values are clipped to zero before the square root. |

## Core parameters

- **FFT size (1,024-8,192):** analysis frame for all transforms except CQT and
  VQT. Larger values improve linear frequency resolution at the cost of temporal
  smearing and compute.
- **Window:** Hann is the balanced default. Blackman-Harris suppresses sidelobes,
  Hamming is a classic alternative, flat-top favors amplitude measurement, and
  rectangular gives maximum nominal resolution with high leakage. Used by STFT,
  the filterbanks, CQT, VQT, and reassigned STFT. The wavelets, Chroma, Haar, and
  Wigner-Ville ignore it.
- **Speed:** selects a hop of FFT/2, FFT/4, FFT/8, or FFT/16. Smaller hops add
  more columns and overlap. Exact CQT/VQT can impose a larger effective hop to
  preserve live operation.
- **Bands:** number of rows for the filterbanks and Wigner-Ville, and the upper
  limit for Haar. All other transforms ignore it: STFT and reassigned STFT show
  every FFT bin in range, Chroma has 12 rows, and CQT, VQT, and the wavelets get
  their row count from low, high, and bins/octave.
- **Bins/octave:** row density of CQT, VQT, and the wavelets. Rows sit at
  `440 * 2^(k / binsPerOctave)` Hz, so with 12, 24, 36, or 48 bins every
  equal-tempered note has its own row. All rows between low and high are used.
- **Tuning (-100 to 100 cents):** shifts the 440 Hz reference of those rows and
  of the Chroma pitch classes. Other transforms ignore it.
- **Low/high:** transform construction and rendered frequency limits. High is
  clamped to the current sample-rate Nyquist frequency. If the range lies between
  two FFT bins, or between two CQT or wavelet rows, the nearest ones are shown.
- **Q:** multiplier on the nominal CQT Q,
  `1 / (2^(1 / binsPerOctave) - 1)`, and a concentration multiplier for
  analytic wavelet responses. CQT and VQT stop getting sharper once neighboring
  rows cross at -3 dB, because sharper filters would hide tones between rows. That
  is at a Q multiplier of about 1.44 for Hann, 1.30 for Hamming, 1.90 for
  Blackman-Harris, 3.72 for flat-top, and 0.89 for rectangular. For more
  resolution, raise bins/octave.
- **Gamma:** additive VQT bandwidth in hertz. It is ignored by CQT.
- **Floor/ceiling:** dBFS endpoints of the palette and color bar; they never
  modify analysis values.
- **Display scale:** native row placement, logarithmic hertz, or linear hertz.
  Logarithmic mode fits the complete analyzed piano range. Native and linear
  modes keep keys readable and support mouse-wheel pitch scrolling; Shift-wheel
  moves by one semitone. Chroma always uses native pitch-class placement.

## Level accuracy

Readings of a full-scale steady sine, at 48 kHz unless noted.

| Transform | Tone at the center of a row | Tone anywhere in range |
|---|---|---|
| STFT | 0 dB | Down to -1.4 dB (Hann), -0.8 (Blackman-Harris), -1.8 (Hamming), -0.02 (flat-top), -3.9 (rectangular) between two bins |
| Log, Mel, Bark, ERB | within 0.1 dB | Down to -3 dB between two rows |
| CQT, VQT | within 0.1 dB | Down to -1.4 dB with Q 1 and Hann, -3 dB at the Q limit |
| Morlet, Morse, Stockwell, synchrosqueezed | within 0.1 dB from 2.5 cycles per frame | Down to -0.2 dB with Q 1, -2.3 dB with Q 4 and 12 bins/octave |
| Reassigned STFT | within 0.1 dB, 1.5 dB with a rectangular window | -3 dB when a tone lies exactly between two bins and splits evenly |
| Chroma | within 0.1 dB up to 30 cents off the note | -3 dB in two classes, 50 cents off |
| Haar wavelet packet | 0 to -9 dB with 128 bands | About -12 dB with 512 bands, because of leakage; within 0.5 dB in the lowest band with up to 128 bands |
| Smoothed pseudo-Wigner-Ville | within 0.5 dB | within 0.5 dB |

Filterbank rows add up power, so a row reads a tone at its own level however wide
the row is, while broadband noise reads higher in wider rows. In the bass, rows
narrower than one FFT bin interpolate between bins: they are smooth, but do not
resolve more than the FFT does. Bin zero (DC) is never used.

The table holds from about two FFT bins upward. Below about six bins, and with a
rectangular window, leakage of the mirror image below 0 Hz adds an error of up to
about 1 dB. Below two bins the error grows to several dB, up to 9 dB for a
flat-top window at the first bin. A larger FFT moves this limit down.

VQT bass rows with a large gamma have windows shorter than two cycles. They also
respond to a DC offset in the audio.

## Boundary assumptions

**Latency.** A column shows the middle of the frame it was computed from. That is
half the FFT size for STFT, the filterbanks, reassigned STFT, all wavelets, Haar,
and Wigner-Ville (21 ms for 2,048 samples at 48 kHz), so events line up between
these transforms.

**Wavelets** (Morlet, Morse, Stockwell, synchrosqueezed) are evaluated at the
middle of the frame. A wavelet may span at most the frame, at three standard
deviations to each side; below that frequency its Q is reduced, so bass rows
become broader instead of wrapping around the frame edges. With Q 1 this starts
at about `5.7 * sampleRate / FFT size` (134 Hz for 2,048 samples at 48 kHz,
34 Hz for 8,192). A higher Q moves the limit up in proportion. Notes need about
two and a half cycles in the frame to appear at the right row.

**CQT and VQT** use trailing windows that all end at the newest sample. A row's
latency is half its own window, so bass rows respond later than treble rows, and
the complete longest window is needed before old zero-padding has left the
history. A window is at most 4 seconds long, and all windows together at most
16.8 million samples. The second limit applies when many bins per octave,
a high sample rate, a high Q, or a very low limit come together, for example 36
bins/octave from 20 Hz at 192 kHz. It shortens the longest
bass windows: levels stay correct, bass resolution drops.

**Chroma** needs about six cycles of the lowest note. If the selected FFT is too
short for that, it uses a longer frame, sized for the low limit but never for
notes below E1 (41.2 Hz). With default settings at 48 kHz the frame is 8,192
samples whatever smaller FFT is selected, a latency of 85 ms. Raising the low
limit shortens it. Notes that sound together must also be about two FFT bins
apart to be separated.

**Very short windows.** Treble rows of CQT, VQT, and the wavelets look at only a
few dozen samples per column. When the hop is longer than that, a single click
can fall between two columns and be missing from the treble rows. A higher speed
reduces the gaps.

The UI begins displaying immediately, so the earliest columns contain startup
padding.

The analyzer downsamples stereo to `0.5 * (left + right)`. Phase-opposed stereo
content can therefore cancel in the visualization even though pass-through
audio remains unchanged. Mid/side and per-channel display modes are natural
future additions.
