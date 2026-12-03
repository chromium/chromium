// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_SKILL_RECORDING_HUD_VIEW_H_
#define CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_SKILL_RECORDING_HUD_VIEW_H_

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/context_hub/record_replay/skill_recording_service.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/view.h"

namespace views {
class ImageButton;
}  // namespace views

namespace context_hub {

// Browser-viewport-anchored floating pill HUD contents view for skill
// recording, displaying a live voice waveform, primary "Done" button, and
// microphone mute toggle button.
class SkillRecordingHudView : public views::View,
                              public SkillRecordingService::Observer {
  METADATA_HEADER(SkillRecordingHudView, views::View)

 public:
  // `on_done_clicked` must be non-null. `service` may be null; if non-null,
  // it is observed for live audio waveform and mute state updates.
  explicit SkillRecordingHudView(base::RepeatingClosure on_done_clicked,
                                 SkillRecordingService* service = nullptr);
  SkillRecordingHudView(const SkillRecordingHudView&) = delete;
  SkillRecordingHudView& operator=(const SkillRecordingHudView&) = delete;
  ~SkillRecordingHudView() override;

  // Stops active animations and resets `service_observation_` before teardown.
  void Detach();

  // SkillRecordingService::Observer:
  void OnAudioLevelChanged(float level) override;
  void OnMuteChanged(bool is_muted) override;
  void OnAudioAvailabilityChanged(bool is_available) override;
  void OnRecordingStopped(const RecordingArtifacts& artifacts) override;
  void OnSkillRecordingServiceShuttingDown() override;

  views::ImageButton* done_button_for_testing() { return done_button_; }
  views::ImageButton* mic_button_for_testing() { return mic_button_; }
  views::View* waveform_for_testing();
  bool is_waving_for_testing() const;
  float audio_level_for_testing() const;

 private:
  class WaveformView;

  void UpdateAudioControls();
  void OnMicClicked();

  raw_ptr<SkillRecordingService> service_ = nullptr;
  raw_ptr<WaveformView> waveform_view_ = nullptr;
  raw_ptr<views::ImageButton> done_button_ = nullptr;
  raw_ptr<views::ImageButton> mic_button_ = nullptr;

  base::ScopedObservation<SkillRecordingService,
                          SkillRecordingService::Observer>
      service_observation_{this};
};

}  // namespace context_hub

#endif  // CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_SKILL_RECORDING_HUD_VIEW_H_
