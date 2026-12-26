#pragma once

// The three phrases that every spectrogram on the product page is made from.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <vector>

namespace sinesoda::site {

inline constexpr double kSampleRate = 48000.0;

enum class SignalKind { HarmonicResolution, PitchStructure, TransientMotion };

struct NoteEvent {
  double start = 0.0;
  double duration = 0.0;
  int midiNote = 60;
  double velocity = 1.0;
};

inline double midiToHertz(int note) {
  return 440.0 * std::pow(2.0, (static_cast<double>(note) - 69.0) / 12.0);
}

inline std::vector<NoteEvent> makeNoteEvents(SignalKind kind, double duration) {
  std::vector<NoteEvent> events;
  const double usableDuration = std::max(duration, 1.0);
  if (kind == SignalKind::HarmonicResolution) {
    constexpr std::array<std::array<int, 6>, 4> chords{{
        {{36, 43, 48, 52, 59, 62}},
        {{38, 45, 48, 53, 57, 64}},
        {{29, 36, 41, 45, 52, 55}},
        {{31, 38, 41, 47, 52, 57}},
    }};
    const double chordDuration = usableDuration / static_cast<double>(chords.size());
    for (std::size_t chord = 0; chord < chords.size(); ++chord) {
      for (std::size_t voice = 0; voice < chords[chord].size(); ++voice) {
        events.push_back({chordDuration * static_cast<double>(chord), chordDuration * 0.91,
                          chords[chord][voice], 0.58 + 0.07 * static_cast<double>(voice)});
      }
    }
  } else if (kind == SignalKind::PitchStructure) {
    constexpr std::array<std::array<int, 5>, 4> chords{{
        {{48, 52, 55, 59, 62}},
        {{45, 48, 52, 55, 59}},
        {{41, 45, 48, 52, 55}},
        {{43, 47, 50, 53, 57}},
    }};
    const double step = usableDuration / 20.0;
    for (std::size_t chord = 0; chord < chords.size(); ++chord) {
      for (std::size_t voice = 0; voice < chords[chord].size(); ++voice) {
        const double start = step * static_cast<double>(chord * 5 + voice);
        events.push_back({start, step * 1.42, chords[chord][voice],
                          0.66 + 0.06 * static_cast<double>((voice + chord) % 4)});
      }
    }
  } else {
    const double step = usableDuration / 24.0;
    for (int index = 0; index < 24; ++index) {
      const int ascending = 36 + index;
      const int note = index % 6 == 5 ? ascending + 12 : ascending;
      const double noteDuration = index % 4 == 0 ? step * 0.82 : step * 0.34;
      events.push_back(
          {step * static_cast<double>(index), noteDuration, note, index % 3 == 0 ? 1.0 : 0.72});
      if (index % 6 == 0) {
        events.push_back({step * static_cast<double>(index), step * 0.18, note + 19, 0.82});
      }
    }
  }
  return events;
}

inline std::vector<float> synthesizeEvents(std::size_t size, const std::vector<NoteEvent>& events) {
  std::vector<float> signal(size, 0.0F);
  constexpr double twoPi = 2.0 * std::numbers::pi_v<double>;
  for (const auto& event : events) {
    const std::size_t first =
        std::min(size, static_cast<std::size_t>(std::max(event.start, 0.0) * kSampleRate));
    const std::size_t last =
        std::min(size, static_cast<std::size_t>((event.start + event.duration) * kSampleRate));
    const double fundamental = midiToHertz(event.midiNote);
    for (std::size_t sample = first; sample < last; ++sample) {
      const double localTime = static_cast<double>(sample - first) / kSampleRate;
      const double remaining = static_cast<double>(last - sample) / kSampleRate;
      const double attack = std::min(localTime / 0.012, 1.0);
      const double release = std::min(remaining / std::min(0.11, event.duration * 0.35), 1.0);
      const double envelope = attack * release;
      double value = 0.0;
      for (int harmonic = 1; harmonic <= 7; ++harmonic) {
        const double frequency = fundamental * static_cast<double>(harmonic);
        if (frequency >= kSampleRate * 0.49) {
          break;
        }
        const double amplitude = 1.0 / std::pow(static_cast<double>(harmonic), 1.28);
        value += amplitude * std::sin(twoPi * frequency * localTime + 0.11 * harmonic);
      }
      signal[sample] += static_cast<float>(0.075 * event.velocity * envelope * value);
    }
  }
  float peak = 0.0F;
  for (const float sample : signal) {
    peak = std::max(peak, std::abs(sample));
  }
  if (peak > 0.92F) {
    const float scale = 0.92F / peak;
    for (float& sample : signal) {
      sample *= scale;
    }
  }
  return signal;
}

}  // namespace sinesoda::site
