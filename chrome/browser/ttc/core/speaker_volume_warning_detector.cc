// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ttc/core/speaker_volume_warning_detector.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "chrome/browser/ttc/core/features.h"
#include "chrome/browser/ttc/core/warning_codes.h"
#include "components/actor/core/journal_details_builder.h"
#include "components/ttc/app/public/debug_sink.h"
#include "components/ttc/app/public/session_journal.h"

namespace ttc {

// static
std::unique_ptr<SpeakerVolumeWarningDetector>
SpeakerVolumeWarningDetector::MaybeCreate(SessionJournal& journal,
                                          WarningCallback warning_callback,
                                          DebugSink* debug_sink) {
  auto detector = base::WrapUnique(new SpeakerVolumeWarningDetector(
      journal, std::move(warning_callback), debug_sink));
  if (!detector->Start()) {
    return nullptr;
  }
  return detector;
}

SpeakerVolumeWarningDetector::SpeakerVolumeWarningDetector(
    SessionJournal& journal,
    WarningCallback warning_callback,
    DebugSink* debug_sink)
    : journal_(journal),
      debug_sink_(debug_sink),
      warning_callback_(std::move(warning_callback)) {}

SpeakerVolumeWarningDetector::~SpeakerVolumeWarningDetector() = default;

bool SpeakerVolumeWarningDetector::Start() {
  // Unretained is safe: `this` owns `monitor_`, which only runs the callback
  // while alive.
  monitor_ = OutputVolumeMonitor::Create(
      base::BindRepeating(&SpeakerVolumeWarningDetector::OnOutputVolumeChanged,
                          base::Unretained(this)));
  if (!monitor_) {
    return false;
  }
  if (std::optional<OutputVolumeState> state = monitor_->GetState()) {
    OnOutputVolumeChanged(*state);
  }
  return true;
}

void SpeakerVolumeWarningDetector::OnOutputVolumeChanged(
    const OutputVolumeState& state) {
  actor::JournalDetailsBuilder details;
  details.Add("muted", state.muted);
  if (state.level) {
    details.Add("level", *state.level);
  }
  journal_->Log("TtcSystemSpeakerVolume", std::move(details).Build());
  if (debug_sink_) {
    debug_sink_->OnOutputVolume(state.muted, state.level);
  }

  const bool was_muted = output_volume_ && output_volume_->muted;
  output_volume_ = state;
  if (state.muted) {
    low_volume_active_ = false;
    if (!was_muted) {
      warning_callback_.Run(WarningCode::kSpeakerMuted);
    }
    return;
  }

  // Muting has its own warning. A device without volume control or a disabled
  // threshold (<= 0) is never low.
  const int min_percent = kTtcSpeakerVolumeMinPercent.Get();
  if (min_percent <= 0 || !state.level) {
    low_volume_active_ = false;
    return;
  }
  const int hysteresis_percent =
      std::max(0, kTtcSpeakerVolumeResetHysteresisPercent.Get());
  if (*state.level <= min_percent / 100.0f) {
    if (!low_volume_active_) {
      low_volume_active_ = true;
      warning_callback_.Run(WarningCode::kSpeakerVolumeLow);
    }
  } else if (*state.level > (min_percent + hysteresis_percent) / 100.0f) {
    low_volume_active_ = false;
  }
}

}  // namespace ttc
