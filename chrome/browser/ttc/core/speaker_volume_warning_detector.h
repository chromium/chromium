// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_TTC_CORE_SPEAKER_VOLUME_WARNING_DETECTOR_H_
#define CHROME_BROWSER_TTC_CORE_SPEAKER_VOLUME_WARNING_DETECTOR_H_

#include <memory>
#include <optional>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "chrome/browser/ttc/core/output_volume_monitor.h"
#include "chrome/browser/ttc/core/warning_codes.h"

namespace ttc {

class DebugSink;
class SessionJournal;

// Tracks the system's default audio output while a TTC session is live and
// invokes `warning_callback` when the user might not hear model replies:
// - `WarningCode::kSpeakerMuted`: emitted immediately if already muted when
//   created, and on each subsequent transition to muted.
// - `WarningCode::kSpeakerVolumeLow`: emitted immediately if already unmuted
//   at or below `kTtcSpeakerVolumeMinPercent` when created, and on each
//   subsequent drop to that threshold after rising above
//   `kTtcSpeakerVolumeMinPercent + 5%` (or after muting/losing volume
//   control). Disabled when `kTtcSpeakerVolumeMinPercent <= 0`.
class SpeakerVolumeWarningDetector {
 public:
  using WarningCallback = base::RepeatingCallback<void(WarningCode)>;

  // Returns null if the platform cannot read the system output volume.
  static std::unique_ptr<SpeakerVolumeWarningDetector> MaybeCreate(
      SessionJournal& journal,
      WarningCallback warning_callback,
      DebugSink* debug_sink = nullptr);

  SpeakerVolumeWarningDetector(const SpeakerVolumeWarningDetector&) = delete;
  SpeakerVolumeWarningDetector& operator=(const SpeakerVolumeWarningDetector&) =
      delete;
  ~SpeakerVolumeWarningDetector();

 private:
  SpeakerVolumeWarningDetector(SessionJournal& journal,
                               WarningCallback warning_callback,
                               DebugSink* debug_sink);

  bool Start();
  void OnOutputVolumeChanged(const OutputVolumeState& state);

  // Owned by `SessionControllerImpl`, which outlives this detector.
  const raw_ref<SessionJournal> journal_;
  // Owned by `TtcDebugToolsService`, which outlives `SessionControllerImpl`
  // and keeps the record after the session ends. Null when debug tools are
  // disabled.
  const raw_ptr<DebugSink> debug_sink_;

  WarningCallback warning_callback_;

  // Last known OS output volume from `OutputVolumeMonitor`, or nullopt while
  // no active output device is reported. Detects false->true mute edges so
  // muted slider moves do not emit duplicate warnings.
  std::optional<OutputVolumeState> output_volume_;

  // True once `kSpeakerVolumeLow` has been emitted, until volume rises above
  // `kTtcSpeakerVolumeMinPercent + 5%`, mutes, loses volume control, or the
  // threshold is disabled. Prevents repeated warnings from jitter around the
  // threshold.
  bool low_volume_active_ = false;

  std::unique_ptr<OutputVolumeMonitor> monitor_;
};

}  // namespace ttc

#endif  // CHROME_BROWSER_TTC_CORE_SPEAKER_VOLUME_WARNING_DETECTOR_H_
