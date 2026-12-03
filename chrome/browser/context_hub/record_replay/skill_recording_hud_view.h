// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_SKILL_RECORDING_HUD_VIEW_H_
#define CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_SKILL_RECORDING_HUD_VIEW_H_

#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/views/view.h"

namespace views {
class ImageButton;
}  // namespace views

namespace context_hub {

// Browser-viewport-anchored floating pill HUD contents view for skill
// recording, displaying a primary "Done" button to finish recording.
class SkillRecordingHudView : public views::View {
  METADATA_HEADER(SkillRecordingHudView, views::View)

 public:
  // `on_done_clicked` must be non-null.
  explicit SkillRecordingHudView(base::RepeatingClosure on_done_clicked);
  SkillRecordingHudView(const SkillRecordingHudView&) = delete;
  SkillRecordingHudView& operator=(const SkillRecordingHudView&) = delete;
  ~SkillRecordingHudView() override;

  views::ImageButton* done_button_for_testing() { return done_button_; }

 private:
  raw_ptr<views::ImageButton> done_button_ = nullptr;
};

}  // namespace context_hub

#endif  // CHROME_BROWSER_CONTEXT_HUB_RECORD_REPLAY_SKILL_RECORDING_HUD_VIEW_H_
