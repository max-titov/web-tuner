#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace WebTuner {

constexpr uint32_t wakeThreshold = 1400;
constexpr uint32_t wakeHoldMs = 500;
constexpr uint8_t releaseSamples = 3;
constexpr std::array<uint32_t, 5> channelThresholds = {1500, 1700, 2600, 5100, 7600};
constexpr uint8_t idleWindowSamples = 25;
constexpr uint32_t idleWakeMargin = 36;
constexpr uint32_t idleReleaseMargin = 24;

struct TunerSelection {
  uint8_t selected = 1;
  uint32_t peak = 0;
  uint32_t wakePeak = 0;
  uint32_t wakeStarted = 0;
  uint8_t quietSamples = 0;
  uint32_t idleTicks = 0;
  std::array<uint32_t, idleWindowSamples> idleCandidates{};
  uint8_t idleWindowCount = 0;
  uint8_t idleCandidateCount = 0;

  bool active() const { return peak != 0; }

  uint32_t wakeAt() const {
    return std::max(wakeThreshold, idleTicks + idleWakeMargin);
  }

  uint32_t releaseAt() const {
    return std::min(channelThresholds.front() - 1, std::max(wakeThreshold, idleTicks + idleReleaseMargin));
  }

  void observeIdle(uint32_t ticks, uint32_t timeout) {
    // Only use the band below channel 1. A held channel cannot set the idle level.
    if (ticks > 0 && ticks < channelThresholds.front() && ticks != timeout) {
      idleCandidates[idleCandidateCount++] = ticks;
    }
    if (++idleWindowCount < idleWindowSamples) return;

    if (idleCandidateCount > idleWindowSamples / 2) {
      auto median = idleCandidates.begin() + idleCandidateCount / 2;
      std::nth_element(idleCandidates.begin(), median, idleCandidates.begin() + idleCandidateCount);
      // Defer an upward change during a possible wake gesture until it qualifies.
      if (!idleTicks || active() || *median <= releaseAt()) idleTicks = *median;
    }
    idleWindowCount = 0;
    idleCandidateCount = 0;
  }

  uint8_t candidate() const {
    const auto end = std::upper_bound(channelThresholds.begin(), channelThresholds.end(), peak);
    return static_cast<uint8_t>(end - channelThresholds.begin());
  }

  void cancel() {
    peak = 0;
    wakePeak = 0;
    quietSamples = 0;
  }

  void sample(uint32_t ticks, uint32_t timeout, uint32_t now) {
    observeIdle(ticks, timeout);
    if (ticks == timeout) {
      wakePeak = 0;
      quietSamples = 0;
      return;
    }

    if (!active()) {
      if (ticks <= wakeAt()) {
        wakePeak = 0;
        return;
      }
      if (!wakePeak) wakeStarted = now;
      wakePeak = std::max(wakePeak, ticks);
      if (now - wakeStarted < wakeHoldMs) return;
      peak = wakePeak;
      wakePeak = 0;
      return;
    }

    peak = std::max(peak, ticks);
    if (ticks > releaseAt()) {
      quietSamples = 0;
      return;
    }
    if (++quietSamples < releaseSamples) return;
    const uint8_t tuned = candidate();
    if (tuned) selected = tuned;
    cancel();
  }
};

}  // namespace WebTuner
