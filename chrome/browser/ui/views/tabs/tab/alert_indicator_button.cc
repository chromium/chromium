// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/tab/alert_indicator_button.h"

#include <cmath>
#include <utility>

#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "base/metrics/user_metrics.h"
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "cc/paint/skottie_wrapper.h"
#include "chrome/browser/actor/resources/grit/actor_browser_resources.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/tabs/alert/tab_alert_icon.h"
#include "chrome/browser/ui/views/tabs/tab.h"
#include "chrome/browser/ui/views/tabs/tab_slot_controller.h"
#include "chrome/common/chrome_features.h"
#include "chrome/grit/generated_resources.h"
#include "components/tabs/public/tab_alert.h"
#include "media/base/media_switches.h"
#include "third_party/skia/include/core/SkClipOp.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPath.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/multi_animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/color_utils.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/gfx/image/image_skia_operations.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/gfx/scoped_canvas.h"
#include "ui/lottie/animation.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/animation_delegate_views.h"
#include "ui/views/controls/animated_image_view.h"
#include "ui/views/view_class_properties.h"
#include "ui/views/widget/widget.h"

namespace {

// Fade-in/out duration for the tab indicator animations.  Fade-in is quick to
// immediately notify the user.  Fade-out is more gradual, so that the user has
// a chance of finding a tab that has quickly "blipped" on and off.
constexpr auto kIndicatorFadeInDuration = base::Milliseconds(200);
constexpr auto kIndicatorFadeOutDuration = base::Milliseconds(1000);

// A minimum delay before the alert indicator disappears.
constexpr auto kAlertIndicatorMinimumHoldDuration = base::Seconds(5);

// Interval between frame updates of the tab indicator animations.  This is not
// the usual 60 FPS because a trade-off must be made between tab UI animation
// smoothness and media recording/playback performance on low-end hardware.
constexpr base::TimeDelta kIndicatorFrameInterval =
    base::Milliseconds(50);  // 20 FPS

constexpr float kActorAccessingSpinnerScaleFactor = 0.7f;
constexpr float kActorAccessingSpinnerTotalFrames = 2007.0;
constexpr float kActorAccessingSpinnerStartFrame = 0.0;
constexpr float kActorAccessingSpinnerEndFrame = 180.0;

// Geometry for the rounded-square agent alert badge and optional status dot.
constexpr int kAgentBadgeContainerSize = 20;
constexpr float kAgentBadgeSize = 18.0f;
constexpr float kAgentBadgeCornerRadius = 5.5f;
constexpr int kAgentIconSize = 12;
constexpr float kAgentDotRadius = 2.5f;
constexpr float kAgentDotHaloRadius = 3.5f;

bool IsAgentAlert(std::optional<tabs::TabAlert> state) {
  return state == tabs::TabAlert::kAgentWorking ||
         state == tabs::TabAlert::kAgentNeedsAttention ||
         state == tabs::TabAlert::kAgentDone;
}

std::unique_ptr<gfx::MultiAnimation> CreateTabRecordingIndicatorAnimation() {
  // Number of times the throbber fades in and out. After these cycles a final
  // fade-in animation is played to end visible.
  constexpr size_t kFadeInFadeOutCycles = 2;

  gfx::MultiAnimation::Parts parts;
  for (size_t i = 0; i < kFadeInFadeOutCycles; ++i) {
    // Fade-in:
    parts.emplace_back(kIndicatorFadeInDuration, gfx::Tween::EASE_IN);
    // Fade-out (from 1 to 0):
    parts.emplace_back(kIndicatorFadeOutDuration, gfx::Tween::EASE_IN, 1.0,
                       0.0);
  }
  // Finish by fading in to show the indicator.
  parts.emplace_back(kIndicatorFadeInDuration, gfx::Tween::EASE_IN);

  auto animation =
      std::make_unique<gfx::MultiAnimation>(parts, kIndicatorFrameInterval);
  animation->set_continuous(false);
  return animation;
}

// The minimum required click-to-select area of an inactive Tab before allowing
// the click-to-mute functionality to be enabled.  These values are in terms of
// some percentage of the AlertIndicatorButton's width.  See comments in
// UpdateEnabledForMuteToggle().
const int kMinMouseSelectableAreaPercent = 250;
const int kMinGestureSelectableAreaPercent = 400;

// Returns true if either Shift or Control are being held down.  In this case,
// mouse events are delegated to the Tab, to perform tab selection in the tab
// strip instead.
bool IsShiftOrControlDown(const ui::Event& event) {
  return (event.flags() & (ui::EF_SHIFT_DOWN | ui::EF_CONTROL_DOWN)) != 0;
}

ui::ImageModel GetTabAlertIndicatorImageForPressedState(
    tabs::TabAlert alert_state,
    ui::ColorId button_color) {
  tabs::TabAlert pressed_alert_state = alert_state;
  if (alert_state == tabs::TabAlert::kAudioPlaying) {
    alert_state = tabs::TabAlert::kAudioMuting;
  } else if (alert_state == tabs::TabAlert::kAudioMuting) {
    alert_state = tabs::TabAlert::kAudioPlaying;
  }

  return tabs::GetAlertImageModel(pressed_alert_state, button_color);
}

}  // namespace

class AlertIndicatorButton::FadeAnimationDelegate
    : public views::AnimationDelegateViews {
 public:
  explicit FadeAnimationDelegate(AlertIndicatorButton* button)
      : AnimationDelegateViews(button), button_(button) {}
  FadeAnimationDelegate(const FadeAnimationDelegate&) = delete;
  FadeAnimationDelegate& operator=(const FadeAnimationDelegate&) = delete;
  ~FadeAnimationDelegate() override = default;

 private:
  // views::AnimationDelegateViews
  void AnimationProgressed(const gfx::Animation* animation) override {
    button_->SchedulePaint();
  }

  void AnimationCanceled(const gfx::Animation* animation) override {
    AnimationEnded(animation);
  }

  void AnimationEnded(const gfx::Animation* animation) override {
    button_->showing_alert_state_ = button_->alert_state_;
    if (!IsAgentAlert(button_->showing_alert_state_) &&
        button_->showing_agent_icon_ != button_->agent_icon_) {
      button_->showing_agent_icon_ = button_->agent_icon_;
      button_->cached_agent_icon_skia_ = gfx::ImageSkia();
      button_->cached_agent_icon_fallback_state_.reset();
    }
    button_->SchedulePaint();
    button_->delegate_->AlertStateChanged();
  }

  const raw_ptr<AlertIndicatorButton> button_;
};

AlertIndicatorButton::AlertIndicatorButton(Delegate* delegate)
    : delegate_(delegate) {
  CHECK(delegate_, base::NotFatalUntil::M162);
  SetEventTargeter(std::make_unique<views::ViewTargeter>(this));

  GetViewAccessibility().SetName(
      l10n_util::GetStringUTF16(IDS_ACCNAME_MUTE_TAB));

  SetProperty(views::kElementIdentifierKey, kTabAlertIndicatorButtonElementId);
}

AlertIndicatorButton::~AlertIndicatorButton() = default;

void AlertIndicatorButton::MaybeLoadActorAccessingSpinner() {
  if (actor_indicator_spinner_) {
    return;
  }

  actor_indicator_spinner_ =
      AddChildView(std::make_unique<views::AnimatedImageView>());
  if (!base::FeatureList::IsEnabled(features::kActorUiThemed)) {
    std::optional<std::vector<uint8_t>> lottie_bytes =
        ui::ResourceBundle::GetSharedInstance().GetLottieData(
            IDR_ACTOR_TAB_INDICATOR_SPINNER);
    CHECK(lottie_bytes);
    scoped_refptr<cc::SkottieWrapper> skottie =
        cc::SkottieWrapper::UnsafeCreateSerializable(std::move(*lottie_bytes));
    auto animation = std::make_unique<lottie::Animation>(skottie);

    // Load necessary frames.
    const base::TimeDelta total_duration = animation->GetAnimationDuration();
    base::TimeDelta time_per_frame =
        total_duration / kActorAccessingSpinnerTotalFrames;
    base::TimeDelta start_offset =
        time_per_frame * kActorAccessingSpinnerStartFrame;
    base::TimeDelta end_offset =
        time_per_frame * kActorAccessingSpinnerEndFrame;
    lottie::Animation::CycleBoundaries custom_cycle;
    custom_cycle.start_offset = start_offset;
    custom_cycle.end_offset = end_offset;
    std::vector<lottie::Animation::CycleBoundaries> scheduled_cycles;
    scheduled_cycles.push_back(custom_cycle);
    actor_indicator_config_.emplace(scheduled_cycles, custom_cycle.start_offset,
                                    0, lottie::Animation::Style::kLoop,
                                    /*ignore_reduced_motion=*/true);

    // Set all spinner properties.
    actor_indicator_spinner_->SetPaintToLayer(ui::LAYER_TEXTURED);
    actor_indicator_spinner_->layer()->SetFillsBoundsOpaquely(false);
    actor_indicator_spinner_->SetAnimatedImage(std::move(animation));
    actor_indicator_spinner_->SetVisible(false);
    actor_spinner_scaled_size_ = gfx::ScaleToCeiledSize(
        actor_indicator_spinner_->animated_image()->GetOriginalSize(),
        kActorAccessingSpinnerScaleFactor);
    actor_indicator_spinner_->SetImageSize(actor_spinner_scaled_size_.value());
    SetActorAccessingSpinnerBounds();
  } else {
    actor_indicator_spinner_->SetPaintToLayer(ui::LAYER_TEXTURED);
    actor_indicator_spinner_->layer()->SetFillsBoundsOpaquely(false);
    actor_indicator_spinner_->SetVisible(false);

    // Load the bytes, apply the color, and set the image.
    UpdateSpinnerTheme();
  }
}

void AlertIndicatorButton::SetActorAccessingSpinnerBounds() {
  if (!actor_indicator_spinner_ || !actor_spinner_scaled_size_.has_value()) {
    return;
  }

  gfx::Size spinner_scaled_size = actor_spinner_scaled_size_.value();
  const int x = (width() - spinner_scaled_size.width()) / 2;
  const int y = (height() - spinner_scaled_size.height()) / 2;

  actor_indicator_spinner_->SetBounds(x, y, spinner_scaled_size.width(),
                                      spinner_scaled_size.height());
}

void AlertIndicatorButton::TransitionToAlertState(
    std::optional<tabs::TabAlert> next_state) {
  if (next_state == alert_state_) {
    return;
  }

  std::optional<tabs::TabAlert> previous_alert_showing_state =
      showing_alert_state_;

  if (next_state) {
    UpdateIconForAlertState(next_state.value());
  }

  if ((alert_state_ == tabs::TabAlert::kAudioPlaying &&
       next_state == tabs::TabAlert::kAudioMuting) ||
      (alert_state_ == tabs::TabAlert::kAudioMuting &&
       next_state == tabs::TabAlert::kAudioPlaying) ||
      (IsAgentAlert(alert_state_) && IsAgentAlert(next_state))) {
    // Instant user feedback: No fade animation.
    showing_alert_state_ = next_state;
    fade_animation_.reset();
    SchedulePaint();
  } else {
    if (!next_state) {
      showing_alert_state_ = alert_state_;  // Fading-out indicator.
    } else {
      showing_alert_state_ = next_state;  // Fading-in to next indicator.
    }
    fade_animation_ = CreateTabAlertIndicatorFadeAnimation(next_state);
    if (!fade_animation_delegate_) {
      fade_animation_delegate_ = std::make_unique<FadeAnimationDelegate>(this);
    }
    fade_animation_->set_delegate(fade_animation_delegate_.get());
    fade_animation_->Start();
  }

  if (IsAgentAlert(next_state) || !IsAgentAlert(showing_alert_state_)) {
    if (showing_agent_icon_ != agent_icon_) {
      showing_agent_icon_ = agent_icon_;
      cached_agent_icon_skia_ = gfx::ImageSkia();
      cached_agent_icon_fallback_state_.reset();
    }
  }

  alert_state_ = next_state;

  if (previous_alert_showing_state != showing_alert_state_) {
    delegate_->AlertStateChanged();
  }

  UpdateAlertIndicatorAnimation();
  UpdateEnabledForMuteToggle();
}

void AlertIndicatorButton::UpdateEnabledForMuteToggle() {
  const bool was_enabled = GetEnabled();

  bool enable = base::FeatureList::IsEnabled(media::kEnableTabMuting) &&
                (alert_state_ == tabs::TabAlert::kAudioPlaying ||
                 alert_state_ == tabs::TabAlert::kAudioMuting);

  // If the tab is not the currently-active tab, make sure it is wide enough
  // before enabling click-to-mute.  This ensures that there is enough click
  // area for the user to activate a tab rather than unintentionally muting it.
  // Note that IsTriggerableEvent() is also overridden to provide an even wider
  // requirement for tap gestures.
  const int required_width = width() * kMinMouseSelectableAreaPercent / 100;
  enable = enable && delegate_->ShouldEnableMuteToggle(required_width);

  if (enable == was_enabled) {
    return;
  }

  SetEnabled(enable);
}

void AlertIndicatorButton::OnParentTabButtonColorChanged() {
  if (alert_state_ == tabs::TabAlert::kAudioPlaying ||
      alert_state_ == tabs::TabAlert::kAudioMuting) {
    UpdateIconForAlertState(alert_state_.value());
  }
}

views::View* AlertIndicatorButton::GetTooltipHandlerForPoint(
    const gfx::Point& point) {
  return nullptr;  // Tab (the parent View) provides the tooltip.
}

bool AlertIndicatorButton::OnMousePressed(const ui::MouseEvent& event) {
  // Do not handle this mouse event when anything but the left mouse button is
  // pressed or when any modifier keys are being held down.  Instead, the Tab
  // should react (e.g., middle-click for close, right-click for context menu).
  if (!event.IsOnlyLeftMouseButton() || IsShiftOrControlDown(event)) {
    return false;  // Event to be handled by Tab.
  }

  return ImageButton::OnMousePressed(event);
}

void AlertIndicatorButton::OnBoundsChanged(const gfx::Rect& previous_bounds) {
  UpdateEnabledForMuteToggle();
}

void AlertIndicatorButton::VisibilityChanged(View* starting_from,
                                             bool is_visible) {
  UpdateEnabledForMuteToggle();
}

void AlertIndicatorButton::UpdateSpinnerTheme() {
  CHECK(actor_indicator_spinner_);
  const ui::ColorProvider* color_provider = GetColorProvider();
  if (!color_provider) {
    return;
  }
  if (!alert_state_.has_value() ||
      alert_state_.value() != tabs::TabAlert::kActorAccessing) {
    return;
  }

  // Load lottie bytes
  std::optional<std::vector<uint8_t>> lottie_bytes =
      ui::ResourceBundle::GetSharedInstance().GetLottieData(
          IDR_ACTOR_AUTO_BROWSE_SPINNER);
  CHECK(lottie_bytes);
  scoped_refptr<cc::SkottieWrapper> skottie =
      cc::SkottieWrapper::UnsafeCreateSerializable(std::move(*lottie_bytes));

  // Set the color
  const ui::ColorId color_id = tabs::GetAlertIndicatorColor(
      alert_state_.value(), delegate_->IsApparentlyActive(),
      GetWidget()->ShouldPaintAsActive());

  cc::SkottieColorMap color_map;
  color_map[cc::HashSkottieResourceId("ThemeColor")] =
      color_provider->GetColor(color_id);
  actor_indicator_spinner_->SetAnimatedImage(
      std::make_unique<lottie::Animation>(skottie, color_map));

  // Set the size
  actor_spinner_scaled_size_ = gfx::ScaleToCeiledSize(
      actor_indicator_spinner_->animated_image()->GetOriginalSize(),
      kActorAccessingSpinnerScaleFactor);
  actor_indicator_spinner_->SetImageSize(actor_spinner_scaled_size_.value());
  SetActorAccessingSpinnerBounds();
}

void AlertIndicatorButton::OnThemeChanged() {
  ImageButton::OnThemeChanged();
  cached_agent_icon_skia_ = gfx::ImageSkia();
  cached_agent_icon_fallback_state_.reset();

  if (!actor_indicator_spinner_ ||
      !base::FeatureList::IsEnabled(features::kActorUiThemed)) {
    return;
  }

  UpdateSpinnerTheme();
  // Restart spinner if it is visible.
  if (actor_indicator_spinner_->GetVisible()) {
    actor_indicator_spinner_->Play();
  }
}

void AlertIndicatorButton::Layout(PassKey) {
  LayoutSuperclass<ImageButton>(this);
  SetActorAccessingSpinnerBounds();
}

bool AlertIndicatorButton::DoesIntersectRect(const views::View* target,
                                             const gfx::Rect& rect) const {
  // If this button is not enabled, Tab (the parent View) handles all mouse
  // events.
  return GetEnabled() &&
         views::ViewTargeterDelegate::DoesIntersectRect(target, rect);
}

void AlertIndicatorButton::NotifyClick(const ui::Event& event) {
  // Call TransitionToAlertState() to change the image, providing the user with
  // instant feedback.  In the very unlikely event that the mute toggle fails,
  // TransitionToAlertState() will be called again, via another code path, to
  // set the image to be consistent with the final outcome.
  if (alert_state_ == tabs::TabAlert::kAudioPlaying) {
    base::RecordAction(base::UserMetricsAction("AlertIndicatorButton_Mute"));
    TransitionToAlertState(tabs::TabAlert::kAudioMuting);
  } else {
    CHECK(alert_state_ == tabs::TabAlert::kAudioMuting,
          base::NotFatalUntil::M162);
    base::RecordAction(base::UserMetricsAction("AlertIndicatorButton_Unmute"));
    TransitionToAlertState(tabs::TabAlert::kAudioPlaying);
  }

  delegate_->ToggleTabAudioMute();
}

bool AlertIndicatorButton::IsTriggerableEvent(const ui::Event& event) {
  // For mouse events, only trigger on the left mouse button and when no
  // modifier keys are being held down.
  if (event.IsMouseEvent() &&
      (!static_cast<const ui::MouseEvent*>(&event)->IsOnlyLeftMouseButton() ||
       IsShiftOrControlDown(event))) {
    return false;
  }

  // For gesture events on an inactive tab, require an even wider tab before
  // click-to-mute can be triggered.  See comments in
  // UpdateEnabledForMuteToggle().
  const int required_width = width() * kMinGestureSelectableAreaPercent / 100;
  if (event.IsGestureEvent() &&
      !delegate_->ShouldEnableMuteToggle(required_width)) {
    return false;
  }

  return views::ImageButton::IsTriggerableEvent(event);
}

void AlertIndicatorButton::SetAgentIcon(const ui::ImageModel& icon) {
  if (agent_icon_ == icon) {
    return;
  }
  agent_icon_ = icon;
  // Keep the last non-empty icon only while fading out an agent alert
  // (`!IsAgentAlert(alert_state_) && IsAgentAlert(showing_alert_state_)`) so
  // the badge does not snap to the generic fallback icon mid-animation, while
  // still updating when handing off to an agent with an empty icon in the same
  // alert state.
  if (!icon.IsEmpty() || IsAgentAlert(alert_state_) ||
      !IsAgentAlert(showing_alert_state_)) {
    if (showing_agent_icon_ != icon) {
      showing_agent_icon_ = icon;
      cached_agent_icon_skia_ = gfx::ImageSkia();
      cached_agent_icon_fallback_state_.reset();
    }
  }
  if (IsAgentAlert(showing_alert_state_) || IsAgentAlert(alert_state_)) {
    SchedulePaint();
  }
}

gfx::Size AlertIndicatorButton::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  if (IsAgentAlert(showing_alert_state_) || IsAgentAlert(alert_state_)) {
    return gfx::Size(kAgentBadgeContainerSize, kAgentBadgeContainerSize);
  }
  return views::ImageButton::CalculatePreferredSize(available_size);
}

void AlertIndicatorButton::PaintButtonContents(gfx::Canvas* canvas) {
  double opaqueness = 1.0;
  if (fade_animation_) {
    opaqueness = fade_animation_->GetCurrentValue();
    if (!alert_state_) {
      opaqueness = 1.0 - opaqueness;  // Fading out, not in.
    }
  }
  if (opaqueness < 1.0) {
    canvas->SaveLayerAlpha(opaqueness * SK_AlphaOPAQUE);
  }
  if (IsAgentAlert(showing_alert_state_)) {
    PaintAgentIndicator(canvas, showing_alert_state_.value());
  } else {
    ImageButton::PaintButtonContents(canvas);
  }
  if (opaqueness < 1.0) {
    canvas->Restore();
  }
}

void AlertIndicatorButton::PaintAgentIndicator(gfx::Canvas* canvas,
                                               tabs::TabAlert alert_state) {
  const ui::ColorProvider* color_provider = GetColorProvider();
  if (!color_provider) {
    return;
  }

  gfx::ScopedCanvas scoped_canvas(canvas);
  const gfx::Rect contents = GetContentsBounds();
  const float origin_x =
      contents.x() + (contents.width() - kAgentBadgeContainerSize) * 0.5f;
  const float origin_y =
      contents.y() + (contents.height() - kAgentBadgeContainerSize) * 0.5f;
  const gfx::RectF badge_rect(origin_x + 0.5f, origin_y + 0.5f, kAgentBadgeSize,
                              kAgentBadgeSize);
  const SkRRect badge_rrect =
      SkRRect::MakeRectXY(gfx::RectFToSkRect(badge_rect),
                          kAgentBadgeCornerRadius, kAgentBadgeCornerRadius);

  // Determine bottom-right status dot before painting so its cutout halo can be
  // clipped cleanly out of the badge instead of overpainting an opaque color
  // onto the surrounding tab background.
  std::optional<ui::ColorId> dot_color_id;
  if (alert_state == tabs::TabAlert::kAgentNeedsAttention) {
    dot_color_id = kColorTabAlertAgentNeedsAttentionDot;
  } else if (alert_state == tabs::TabAlert::kAgentDone) {
    dot_color_id = kColorTabAlertAgentDoneDot;
  }
  const gfx::PointF dot_center(badge_rect.right() - 2.0f,
                               badge_rect.bottom() - 2.0f);

  {
    gfx::ScopedCanvas badge_scope(canvas);
    if (dot_color_id.has_value()) {
      SkPath halo_path =
          SkPath::Circle(dot_center.x(), dot_center.y(), kAgentDotHaloRadius);
      canvas->sk_canvas()->clipPath(halo_path, SkClipOp::kDifference,
                                    /*do_anti_alias=*/true);
    }

    // Paint soft-blue radial inner glow matching the agent tab indicator spec.
    const SkColor center_color =
        color_provider->GetColor(kColorTabAlertAgentBadgeCenter);
    const SkColor edge_color =
        color_provider->GetColor(kColorTabAlertAgentBadgeEdge);
    const SkColor mid_color =
        color_utils::AlphaBlend(edge_color, center_color, 0.45f);
    const SkColor4f gradient_colors[] = {
        SkColor4f::FromColor(center_color),
        SkColor4f::FromColor(center_color),
        SkColor4f::FromColor(mid_color),
        SkColor4f::FromColor(edge_color),
    };
    constexpr SkScalar gradient_pos[] = {0.0f, 0.52f, 0.82f, 1.0f};
    cc::PaintFlags bg_flags;
    bg_flags.setAntiAlias(true);
    bg_flags.setStyle(cc::PaintFlags::kFill_Style);
    bg_flags.setShader(cc::PaintShader::MakeRadialGradient(
        gfx::PointFToSkPoint(badge_rect.CenterPoint()), kAgentBadgeSize * 0.68f,
        gradient_colors, gradient_pos, 4, SkTileMode::kClamp));
    canvas->sk_canvas()->drawRRect(badge_rrect, bg_flags);

    // Subtle inner rim for crisp edge definition.
    {
      gfx::ScopedCanvas rim_scope(canvas);
      canvas->sk_canvas()->clipRRect(badge_rrect, /*do_anti_alias=*/true);
      cc::PaintFlags rim_flags;
      rim_flags.setAntiAlias(true);
      rim_flags.setStyle(cc::PaintFlags::kStroke_Style);
      rim_flags.setStrokeWidth(1.0f);
      rim_flags.setColor(SkColorSetA(edge_color, 0xD8));
      canvas->sk_canvas()->drawRRect(badge_rrect, rim_flags);
    }

    // Draw the agent's icon centered inside the badge (cached at 12x12 to avoid
    // resampling on every paint / fade animation frame).
    const bool using_fallback = showing_agent_icon_.IsEmpty();
    if (cached_agent_icon_skia_.isNull() ||
        (using_fallback && cached_agent_icon_fallback_state_ != alert_state)) {
      ui::ImageModel icon_model;
      if (using_fallback) {
        icon_model = ui::ImageModel::FromVectorIcon(
            tabs::GetAlertIcon(alert_state), ui::kColorSysPrimary,
            kAgentIconSize);
      } else if (showing_agent_icon_.IsVectorIcon()) {
        // Re-tint and size vector icons (e.g., Agent::GetPlaceholderIcon())
        // directly at kAgentIconSize instead of downscaling a 24px raster.
        const ui::VectorIconModel vector_icon =
            showing_agent_icon_.GetVectorIcon();
        icon_model = ui::ImageModel::FromVectorIcon(
            *vector_icon.vector_icon(), ui::kColorSysPrimary, kAgentIconSize,
            vector_icon.badge_icon());
      } else {
        icon_model = showing_agent_icon_;
      }
      gfx::ImageSkia icon_skia = icon_model.Rasterize(color_provider);
      const gfx::Size target_size(kAgentIconSize, kAgentIconSize);
      if (!icon_skia.isNull() && icon_skia.size() != target_size) {
        icon_skia = gfx::ImageSkiaOperations::CreateResizedImage(
            icon_skia, skia::ImageOperations::RESIZE_BEST, target_size);
      }
      cached_agent_icon_skia_ = std::move(icon_skia);
      cached_agent_icon_fallback_state_ =
          using_fallback ? std::make_optional(alert_state) : std::nullopt;
    }
    if (!cached_agent_icon_skia_.isNull()) {
      const int icon_x =
          std::round(badge_rect.CenterPoint().x() - kAgentIconSize * 0.5f);
      const int icon_y =
          std::round(badge_rect.CenterPoint().y() - kAgentIconSize * 0.5f);
      canvas->DrawImageInt(cached_agent_icon_skia_, icon_x, icon_y);
    }
  }

  // Paint bottom-right status dot for Needs Attention (orange) or Done (blue).
  if (dot_color_id.has_value()) {
    cc::PaintFlags dot_flags;
    dot_flags.setAntiAlias(true);
    dot_flags.setStyle(cc::PaintFlags::kFill_Style);
    dot_flags.setColor(color_provider->GetColor(*dot_color_id));
    canvas->DrawCircle(dot_center, kAgentDotRadius, dot_flags);
  }
}

gfx::ImageSkia AlertIndicatorButton::GetImageToPaint() {
  return views::ImageButton::GetImageToPaint();
}

void AlertIndicatorButton::UpdateAlertIndicatorAnimation() {
  // Can add different cases for other alert states that require an animation.
  if (alert_state_.has_value() &&
      alert_state_.value() == tabs::TabAlert::kActorAccessing) {
    MaybeLoadActorAccessingSpinner();

    actor_indicator_spinner_->SetVisible(true);
    if (!base::FeatureList::IsEnabled(features::kActorUiThemed)) {
      actor_indicator_spinner_->Play(*actor_indicator_config_);

    } else {
      actor_indicator_spinner_->Play();
    }
  } else if (actor_indicator_spinner_) {
    actor_indicator_spinner_->Stop();
    actor_indicator_spinner_->SetVisible(false);
  }
}

std::unique_ptr<gfx::Animation>
AlertIndicatorButton::CreateTabAlertIndicatorFadeAnimation(
    std::optional<tabs::TabAlert> alert_state) {
  if (alert_state == tabs::TabAlert::kMediaRecording ||
      alert_state == tabs::TabAlert::kAudioRecording ||
      alert_state == tabs::TabAlert::kVideoRecording ||
      alert_state == tabs::TabAlert::kTabCapturing ||
      alert_state == tabs::TabAlert::kDesktopCapturing) {
    if ((alert_state == tabs::TabAlert::kMediaRecording ||
         alert_state == tabs::TabAlert::kAudioRecording ||
         alert_state == tabs::TabAlert::kVideoRecording) &&
        camera_mic_indicator_start_time_ == base::Time()) {
      camera_mic_indicator_start_time_ = base::Time::Now();
    }

    return CreateTabRecordingIndicatorAnimation();
  }

  // TODO(pbos): Investigate if this functionality can be pushed down into a
  // parent class somehow, or leave a better paper trail of why doing so is not
  // feasible.
  // Note: While it seems silly to use a one-part MultiAnimation, it's the only
  // gfx::Animation implementation that lets us control the frame interval.
  gfx::MultiAnimation::Parts parts;
  const bool is_for_fade_in = alert_state.has_value();

  if (!is_for_fade_in && camera_mic_indicator_start_time_ != base::Time()) {
    base::TimeDelta delay =
        base::Time::Now() - camera_mic_indicator_start_time_;
    camera_mic_indicator_start_time_ = base::Time();

    // `delay` should not be smaller than `kIndicatorFadeOutDuration`.
    delay = std::max(kAlertIndicatorMinimumHoldDuration - delay,
                     kIndicatorFadeOutDuration);

    fadeout_animation_duration_for_testing_ = delay;
    parts.emplace_back(delay, gfx::Tween::EASE_IN);
  } else {
    parts.emplace_back(
        is_for_fade_in ? kIndicatorFadeInDuration : kIndicatorFadeOutDuration,
        gfx::Tween::EASE_IN);
  }

  auto animation =
      std::make_unique<gfx::MultiAnimation>(parts, kIndicatorFrameInterval);
  animation->set_continuous(false);
  return std::move(animation);
}

void AlertIndicatorButton::UpdateIconForAlertState(tabs::TabAlert state) {
  const ui::ColorId color =
      GetColorProvider()
          ? tabs::GetAlertIndicatorColor(state, delegate_->IsApparentlyActive(),
                                         GetWidget()->ShouldPaintAsActive())
          : gfx::kPlaceholderColor;
  const ui::ImageModel indicator_image = tabs::GetAlertImageModel(state, color);

  SetImageModel(views::Button::STATE_NORMAL, indicator_image);
  SetImageModel(views::Button::STATE_DISABLED, indicator_image);
  SetImageModel(views::Button::STATE_PRESSED,
                GetTabAlertIndicatorImageForPressedState(state, color));
}

BEGIN_METADATA(AlertIndicatorButton)
END_METADATA
