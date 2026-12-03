// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/record_replay/skill_recording_hud_view.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "cc/paint/paint_flags.h"
#include "chrome/app/vector_icons/vector_icons.h"
#include "components/vector_icons/vector_icons.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/background.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/layout_types.h"
#include "ui/views/view_class_properties.h"

namespace context_hub {

// Displays a 7-bar symmetrical voice waveform while speaking and resting
// minimum-height bars while silent or muted.
class SkillRecordingHudView::WaveformView : public views::View {
  METADATA_HEADER(WaveformView, views::View)

 public:
  WaveformView() {
    current_heights_.fill(kWaveBarMinHeight);
    bar_history_.fill(kWaveBarMinHeight);
    SetCanProcessEventsWithinSubtree(false);
    GetViewAccessibility().SetRole(ax::mojom::Role::kStatus);
    UpdateAccessibleName();
  }
  WaveformView(const WaveformView&) = delete;
  WaveformView& operator=(const WaveformView&) = delete;
  ~WaveformView() override = default;

  void SetMuted(bool is_muted) {
    if (is_muted_ == is_muted) {
      return;
    }
    is_muted_ = is_muted;
    UpdateAccessibleName();
    if (is_muted_) {
      StopAnimation();
    }
    SchedulePaint();
  }

  void SetAudioLevel(float level) {
    if (!std::isfinite(level) || is_muted_) {
      level = 0.0f;
    }
    audio_level_ = std::clamp(level, 0.0f, 1.0f);
    const float normalized = std::clamp(audio_level_ * kAudioGain, 0.0f, 1.0f);
    if (is_muted_ || normalized < kSilenceThreshold) {
      return;
    }
    wave_sustain_until_ = base::TimeTicks::Now() + kWaveHoldDuration;
    if (!is_waving_) {
      is_waving_ = true;
      AdvanceWaveformStep(normalized);
      SchedulePaint();
    }
    if (!animation_timer_.IsRunning()) {
      static constexpr base::TimeDelta kWaveStepInterval =
          base::Milliseconds(30);
      // `base::Unretained(this)` is safe because `animation_timer_` is a
      // member of `this` and stops on destruction.
      animation_timer_.Start(FROM_HERE, kWaveStepInterval,
                             base::BindRepeating(&WaveformView::OnAnimationStep,
                                                 base::Unretained(this)));
    }
  }

  void StopAnimation() {
    const bool was_waving = is_waving_;
    animation_timer_.Stop();
    audio_level_ = 0.0f;
    is_waving_ = false;
    bar_history_.fill(kWaveBarMinHeight);
    current_heights_.fill(kWaveBarMinHeight);
    if (was_waving) {
      SchedulePaint();
    }
  }

  bool is_waving() const { return is_waving_; }
  float audio_level() const { return is_muted_ ? 0.0f : audio_level_; }

  // views::View:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override {
    static constexpr int kSlotWidth = 50;
    static constexpr int kSlotHeight = 26;
    return gfx::Size(kSlotWidth, kSlotHeight);
  }

  void OnPaint(gfx::Canvas* canvas) override {
    views::View::OnPaint(canvas);

    const gfx::RectF bounds(GetLocalBounds());
    if (bounds.IsEmpty()) {
      return;
    }

    const ui::ColorProvider* color_provider = GetColorProvider();
    const ui::ColorId color_id =
        is_muted_ ? ui::kColorSysStateDisabled : ui::kColorSysOnSurface;
    const SkColor bar_color = color_provider
                                  ? color_provider->GetColor(color_id)
                                  : gfx::kPlaceholderColor;

    cc::PaintFlags flags;
    flags.setAntiAlias(true);
    flags.setStyle(cc::PaintFlags::kFill_Style);
    flags.setColor(bar_color);

    static constexpr float kWaveBarWidth = 2.0f;
    static constexpr float kWaveBarGap = 4.0f;
    static constexpr float kTotalWidth =
        kBarCount * kWaveBarWidth + (kBarCount - 1) * kWaveBarGap;
    const float start_x = bounds.x() + (bounds.width() - kTotalWidth) / 2.0f;
    const float center_y = bounds.CenterPoint().y();

    for (size_t i = 0; i < kBarCount; ++i) {
      const float height =
          is_waving_ ? std::clamp(current_heights_[i], kWaveBarMinHeight,
                                  kWaveBarMaxHeight)
                     : kWaveBarMinHeight;
      const float x = start_x + i * (kWaveBarWidth + kWaveBarGap);
      const float y = center_y - height / 2.0f;
      canvas->DrawRoundRect(gfx::RectF(x, y, kWaveBarWidth, height),
                            kWaveBarWidth / 2.0f, flags);
    }
  }

 private:
  static constexpr int kHalfBars = 3;
  static constexpr size_t kBarCount = 2 * kHalfBars + 1;
  static constexpr float kWaveBarMinHeight = 3.0f;
  static constexpr float kWaveBarMaxHeight = 18.0f;
  static constexpr float kSilenceThreshold = 0.1f;
  static constexpr float kAudioGain = 2.5f;
  static constexpr base::TimeDelta kWaveHoldDuration = base::Milliseconds(1100);

  void UpdateAccessibleName() {
    GetViewAccessibility().SetName(is_muted_ ? u"Microphone off"
                                             : u"Microphone on");
  }

  void AdvanceWaveformStep(float normalized_level) {
    static constexpr float kLerpFactor = 0.25f;

    const float target_center =
        normalized_level >= kSilenceThreshold
            ? kWaveBarMinHeight + (normalized_level - kSilenceThreshold) /
                                      (1.0f - kSilenceThreshold) *
                                      (kWaveBarMaxHeight - kWaveBarMinHeight)
            : kWaveBarMinHeight;

    for (size_t i = kHalfBars; i > 0; --i) {
      bar_history_[i] = bar_history_[i - 1];
    }
    bar_history_[0] = target_center;

    for (int i = 0; i < static_cast<int>(kBarCount); ++i) {
      const int dist = std::abs(i - kHalfBars);
      const float tapered =
          std::max(kWaveBarMinHeight,
                   bar_history_[static_cast<size_t>(dist)] *
                       (1.0f - static_cast<float>(dist) / (kHalfBars + 1.0f)));
      current_heights_[static_cast<size_t>(i)] +=
          (tapered - current_heights_[static_cast<size_t>(i)]) * kLerpFactor;
    }
  }

  void OnAnimationStep() {
    if (base::TimeTicks::Now() >= wave_sustain_until_) {
      StopAnimation();
      return;
    }
    const float normalized = std::clamp(audio_level_ * kAudioGain, 0.0f, 1.0f);
    AdvanceWaveformStep(normalized);
    SchedulePaint();
  }

  bool is_muted_ = false;
  bool is_waving_ = false;
  float audio_level_ = 0.0f;
  base::TimeTicks wave_sustain_until_;
  std::array<float, kHalfBars + 1> bar_history_ = {};
  std::array<float, kBarCount> current_heights_ = {};
  base::RepeatingTimer animation_timer_;
};

BEGIN_METADATA(SkillRecordingHudView, WaveformView)
END_METADATA

SkillRecordingHudView::SkillRecordingHudView(
    base::RepeatingClosure on_done_clicked,
    SkillRecordingService* service)
    : service_(service) {
  CHECK(on_done_clicked);
  static constexpr int kBetweenChildSpacing = 6;
  static constexpr int kWaveformRightMargin = 8;
  static constexpr int kDoneButtonWidth = 52;
  static constexpr int kDoneButtonHeight = 36;
  static constexpr float kDoneButtonRadius = 18.0f;
  static constexpr int kDoneIconSize = 20;
  static constexpr int kMicButtonSize = 24;

  auto* layout = SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(),
      kBetweenChildSpacing));
  layout->set_main_axis_alignment(views::BoxLayout::MainAxisAlignment::kEnd);
  layout->set_cross_axis_alignment(
      views::BoxLayout::CrossAxisAlignment::kCenter);

  waveform_view_ = AddChildView(std::make_unique<WaveformView>());
  waveform_view_->SetProperty(views::kMarginsKey,
                              gfx::Insets::TLBR(0, 0, 0, kWaveformRightMargin));

  std::unique_ptr<views::ImageButton> done_button =
      views::CreateVectorImageButton(std::move(on_done_clicked));
  done_button->SetPreferredSize(gfx::Size(kDoneButtonWidth, kDoneButtonHeight));
  done_button->SetBackground(views::CreateRoundedRectBackground(
      ui::kColorSysPrimary, kDoneButtonRadius));
  views::InstallPillHighlightPathGenerator(done_button.get());
  views::InkDrop::Get(done_button.get())
      ->SetLayerRegion(views::LayerRegion::kAbove);
  done_button->SetFlipCanvasOnPaintForRTLUI(false);
  views::SetImageFromVectorIconWithColor(
      done_button.get(), kCheckIcon, kDoneIconSize,
      {ui::kColorSysOnPrimary, ui::kColorSysStateDisabled,
       ui::kColorSysOnPrimary});
  done_button->SetTooltipText(u"Done");
  done_button->GetViewAccessibility().SetName(u"Done recording");
  done_button_ = AddChildView(std::move(done_button));

  // `base::Unretained(this)` is safe because `this` owns child `mic_button_`.
  std::unique_ptr<views::ImageButton> mic_button =
      views::CreateVectorImageButton(base::BindRepeating(
          &SkillRecordingHudView::OnMicClicked, base::Unretained(this)));
  mic_button->SetPreferredSize(gfx::Size(kMicButtonSize, kMicButtonSize));
  views::InstallCircleHighlightPathGenerator(mic_button.get());
  mic_button->SetFlipCanvasOnPaintForRTLUI(false);
  mic_button_ = AddChildView(std::move(mic_button));

  if (service_) {
    service_observation_.Observe(service_);
  }
  UpdateAudioControls();
}

SkillRecordingHudView::~SkillRecordingHudView() = default;

void SkillRecordingHudView::Detach() {
  if (waveform_view_) {
    waveform_view_->StopAnimation();
  }
  service_observation_.Reset();
  service_ = nullptr;
}

void SkillRecordingHudView::OnAudioLevelChanged(float level) {
  if (waveform_view_) {
    waveform_view_->SetAudioLevel(level);
  }
}

void SkillRecordingHudView::OnMuteChanged(bool is_muted) {
  UpdateAudioControls();
}

void SkillRecordingHudView::OnAudioAvailabilityChanged(bool is_available) {
  UpdateAudioControls();
}

void SkillRecordingHudView::OnRecordingStopped(
    const RecordingArtifacts& artifacts) {
  Detach();
}

void SkillRecordingHudView::OnSkillRecordingServiceShuttingDown() {
  Detach();
}

views::View* SkillRecordingHudView::waveform_for_testing() {
  return waveform_view_;
}

bool SkillRecordingHudView::is_waving_for_testing() const {
  return waveform_view_ ? waveform_view_->is_waving() : false;
}

float SkillRecordingHudView::audio_level_for_testing() const {
  return waveform_view_ ? waveform_view_->audio_level() : 0.0f;
}

void SkillRecordingHudView::UpdateAudioControls() {
  static constexpr int kMicIconSize = 18;

  const bool available = service_ && service_->is_audio_available();
  const bool muted = !available || service_->is_muted();
  if (waveform_view_) {
    waveform_view_->SetMuted(muted);
  }
  if (mic_button_) {
    mic_button_->SetEnabled(available);
    const gfx::VectorIcon& icon =
        muted ? vector_icons::kMicOffIcon : vector_icons::kMicIcon;
    views::SetImageFromVectorIconWithColor(
        mic_button_, icon, kMicIconSize,
        {ui::kColorSysOnSurfaceVariant, ui::kColorSysStateDisabled,
         ui::kColorSysOnSurfaceVariant});
    const std::u16string label =
        !available ? u"Microphone unavailable"
                   : (muted ? u"Unmute microphone" : u"Mute microphone");
    mic_button_->SetTooltipText(label);
    mic_button_->GetViewAccessibility().SetName(label);
  }
}

void SkillRecordingHudView::OnMicClicked() {
  if (service_ && service_->is_audio_available()) {
    service_->ToggleMute();
  }
}

BEGIN_METADATA(SkillRecordingHudView)
END_METADATA

}  // namespace context_hub
