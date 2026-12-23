// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_actuation_overlay_view.h"

#include <algorithm>
#include <memory>
#include <utility>

#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/numerics/safe_conversions.h"
#include "base/time/time.h"
#include "cc/paint/paint_flags.h"
#include "cc/paint/paint_shader.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/grit/generated_resources.h"
#include "components/tabs/public/tab_interface.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkPoint.h"
#include "third_party/skia/include/core/SkRRect.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/skia_conversions.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/view_targeter.h"

namespace agents {

namespace {

constexpr int kBorderStrokeWidthDip = 4;
constexpr int kPillTopMarginDip = 12;
constexpr U8CPU kScrimAlpha = 0x14;

}  // namespace

AgentActuationOverlayView::AgentActuationOverlayView(
    BrowserWindowInterface* browser,
    views::WebView* contents_view)
    : views::AnimationDelegateViews(this),
      browser_(browser),
      tracks_contents_view_(contents_view != nullptr) {
  SetPaintToLayer();
  layer()->SetFillsBoundsOpaquely(false);
  layer()->SetMasksToBounds(true);
  SetVisible(false);
  SetEventTargeter(std::make_unique<views::ViewTargeter>(this));

  pulse_animation_.SetThrobDuration(base::Milliseconds(1400));
  pulse_animation_.SetTweenType(gfx::Tween::EASE_IN_OUT);

  auto button = std::make_unique<views::MdTextButton>(
      base::BindRepeating(&AgentActuationOverlayView::OnHandoffButtonPressed,
                          base::Unretained(this)),
      l10n_util::GetStringUTF16(IDS_AGENTS_TAKE_OVER_TASK));
  button->SetStyle(ui::ButtonStyle::kProminent);
  button->SetCornerRadius(16);
  // Override the macOS `ACCESSIBLE_ONLY` button default so the handoff button
  // remains directly focusable when keyboard focus leaves the blocked WebView.
  button->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
  handoff_button_ = AddChildView(std::move(button));

  if (browser_) {
    Profile* profile = browser_->GetProfile();
    if (AgentService* service = AgentServiceFactory::GetForProfile(profile)) {
      agent_service_ = service;
      agent_service_observation_.Observe(agent_service_);
    }
    pref_change_registrar_.Init(profile->GetPrefs());
    pref_change_registrar_.Add(
        prefs::kAgentsShowActuationOverlay,
        base::BindRepeating(&AgentActuationOverlayView::RefreshForCurrentTab,
                            base::Unretained(this)));
    if (TabStripModel* tab_strip_model = browser_->GetTabStripModel()) {
      // TabStripModelObserver automatically unregisters on destruction of
      // either this view or the TabStripModel.
      tab_strip_model->AddObserver(this);
    }
  }
  if (contents_view) {
    contents_view_tracker_.SetView(contents_view);
    contents_view_tracker_.SetIsDeletingCallback(
        base::BindOnce(&AgentActuationOverlayView::OnContentsViewDeleting,
                       base::Unretained(this)));
    web_contents_attached_subscription_ =
        contents_view->AddWebContentsAttachedCallback(base::BindRepeating(
            [](AgentActuationOverlayView* overlay, views::WebView*) {
              overlay->RefreshForCurrentTab();
            },
            base::Unretained(this)));
    web_contents_detached_subscription_ =
        contents_view->AddWebContentsDetachedCallback(base::BindRepeating(
            [](AgentActuationOverlayView* overlay, views::WebView*) {
              overlay->OnWebContentsDetached();
            },
            base::Unretained(this)));
  }
}

AgentActuationOverlayView::~AgentActuationOverlayView() {
  pulse_animation_.Stop();
  ReleaseInputBlock();
}

// static
bool AgentActuationOverlayView::ShouldAllowWebInputEvent(
    const blink::WebInputEvent& event) {
  // Allow debugger-injected input events (e.g. WebDriver BiDi / CDP
  // InputHandler) from the actuating 3P agent while blocking OS user input.
  // TODO(crbug.com/585298118): Scope admission to the lock-holding BiDi
  // session once DriverConnectionManager registers sessions with
  // AgentPermissionsManager.
  return (event.GetModifiers() & blink::WebInputEvent::kFromDebugger) != 0;
}

void AgentActuationOverlayView::SetRoundedCorners(
    const gfx::RoundedCornersF& radii) {
  if (rounded_corners_ == radii) {
    return;
  }
  rounded_corners_ = radii;
  SchedulePaint();
}

void AgentActuationOverlayView::RefreshForCurrentTab() {
  if (!agent_service_) {
    ApplyActivityState(TabActivityState::kIdle, /*input_locked=*/false,
                       nullptr);
    return;
  }
  auto [tab_handle, contents] = ResolveTargetTab();
  if (tab_handle == tabs::TabHandle::Null()) {
    ApplyActivityState(TabActivityState::kIdle, /*input_locked=*/false,
                       nullptr);
    return;
  }
  TabActivityState state = agent_service_->GetTabActivityState(tab_handle);
  if (state == TabActivityState::kWorking &&
      !prefs::ShouldShowActuationOverlay(pref_change_registrar_.prefs())) {
    state = TabActivityState::kIdle;
  }
  const bool input_locked = state == TabActivityState::kWorking &&
                            agent_service_->IsTabInputLocked(tab_handle);
  ApplyActivityState(state, input_locked, contents);
}

void AgentActuationOverlayView::BindForTesting(
    AgentService* service,
    tabs::TabHandle tab,
    content::WebContents* web_contents) {
  agent_service_observation_.Reset();
  agent_service_ = service;
  has_test_binding_ = true;
  bound_tab_ = tab;
  bound_web_contents_ = web_contents ? web_contents->GetWeakPtr() : nullptr;
  if (agent_service_) {
    agent_service_observation_.Observe(agent_service_);
  }
  RefreshForCurrentTab();
}

void AgentActuationOverlayView::Layout(PassKey) {
  if (handoff_button_) {
    const gfx::Size button_size = handoff_button_->GetPreferredSize();
    const bool fits = !GetLocalBounds().IsEmpty() &&
                      height() >= kPillTopMarginDip + button_size.height();
    handoff_button_->SetVisible(fits);
    if (fits) {
      const int clamped_width = std::min(width(), button_size.width());
      const int x = (width() - clamped_width) / 2;
      handoff_button_->SetBounds(x, kPillTopMarginDip, clamped_width,
                                 button_size.height());
    }
  }
  LayoutSuperclass<views::View>(this);
}

void AgentActuationOverlayView::OnPaint(gfx::Canvas* canvas) {
  if (state_ != TabActivityState::kWorking) {
    return;
  }

  const gfx::RectF bounds(GetLocalBounds());
  if (bounds.IsEmpty()) {
    return;
  }

  const float upper_left = base::i18n::IsRTL() ? rounded_corners_.upper_right()
                                               : rounded_corners_.upper_left();
  const float upper_right = base::i18n::IsRTL()
                                ? rounded_corners_.upper_left()
                                : rounded_corners_.upper_right();
  const float lower_right = base::i18n::IsRTL()
                                ? rounded_corners_.lower_left()
                                : rounded_corners_.lower_right();
  const float lower_left = base::i18n::IsRTL() ? rounded_corners_.lower_right()
                                               : rounded_corners_.lower_left();
  const ui::ColorProvider* color_provider = GetColorProvider();
  if (!color_provider) {
    return;
  }
  const SkColor gradient_start = color_provider->GetColor(ui::kColorSysPrimary);
  const SkColor gradient_end = color_provider->GetColor(ui::kColorSysTertiary);

  if (input_locked_) {
    SkVector radii[4] = {
        {upper_left, upper_left},
        {upper_right, upper_right},
        {lower_right, lower_right},
        {lower_left, lower_left},
    };
    cc::PaintFlags scrim_flags;
    scrim_flags.setAntiAlias(true);
    scrim_flags.setColor(SkColorSetA(gradient_start, kScrimAlpha));
    scrim_flags.setStyle(cc::PaintFlags::kFill_Style);
    SkRRect scrim_rrect;
    scrim_rrect.setRectRadii(gfx::RectFToSkRect(bounds), radii);
    canvas->sk_canvas()->drawRRect(scrim_rrect, scrim_flags);
  }

  const float pulse = static_cast<float>(pulse_animation_.GetCurrentValue());
  const U8CPU alpha = base::ClampRound<U8CPU>(170.0f + 85.0f * pulse);
  const SkColor4f colors[2] = {
      SkColor4f::FromColor(SkColorSetA(gradient_start, alpha)),
      SkColor4f::FromColor(SkColorSetA(gradient_end, alpha)),
  };
  const SkPoint points[2] = {
      SkPoint::Make(bounds.x(), bounds.y()),
      SkPoint::Make(bounds.right(), bounds.bottom()),
  };

  const float half_stroke = kBorderStrokeWidthDip / 2.0f;
  gfx::RectF stroke_rect = bounds;
  stroke_rect.Inset(half_stroke);
  SkVector border_radii[4] = {
      {std::max(0.0f, upper_left - half_stroke),
       std::max(0.0f, upper_left - half_stroke)},
      {std::max(0.0f, upper_right - half_stroke),
       std::max(0.0f, upper_right - half_stroke)},
      {std::max(0.0f, lower_right - half_stroke),
       std::max(0.0f, lower_right - half_stroke)},
      {std::max(0.0f, lower_left - half_stroke),
       std::max(0.0f, lower_left - half_stroke)},
  };
  SkRRect border_rrect;
  border_rrect.setRectRadii(gfx::RectFToSkRect(stroke_rect), border_radii);

  cc::PaintFlags border_flags;
  border_flags.setAntiAlias(true);
  border_flags.setStyle(cc::PaintFlags::kStroke_Style);
  border_flags.setStrokeWidth(kBorderStrokeWidthDip);
  border_flags.setShader(cc::PaintShader::MakeLinearGradient(
      points, colors, /*pos=*/nullptr, 2, SkTileMode::kClamp));
  canvas->sk_canvas()->drawRRect(border_rrect, border_flags);
}

void AgentActuationOverlayView::AddedToWidget() {
  views::View::AddedToWidget();
  RefreshForCurrentTab();
}

void AgentActuationOverlayView::RemovedFromWidget() {
  pulse_animation_.Stop();
  ReleaseInputBlock();
  views::View::RemovedFromWidget();
}

void AgentActuationOverlayView::VisibilityChanged(views::View* starting_from,
                                                  bool is_visible) {
  views::View::VisibilityChanged(starting_from, is_visible);
  UpdatePulseAnimation();
}

void AgentActuationOverlayView::OnThemeChanged() {
  views::View::OnThemeChanged();
  SchedulePaint();
}

bool AgentActuationOverlayView::DoesIntersectRect(const views::View* target,
                                                  const gfx::Rect& rect) const {
  if (!GetVisible()) {
    return false;
  }
  if (state_ == TabActivityState::kWorking && input_locked_) {
    // Intercept clicks across the full overlay scrim while the agent is
    // actively actuating the page with user input locked.
    return views::ViewTargeterDelegate::DoesIntersectRect(target, rect);
  }
  if ((state_ == TabActivityState::kWorking && !input_locked_) ||
      state_ == TabActivityState::kPausedByUser) {
    // When input is unlocked or user-paused, let pointer events outside the
    // floating handoff pill pass straight through to the page.
    if (!views::ViewTargeterDelegate::DoesIntersectRect(target, rect) ||
        !handoff_button_ || !handoff_button_->GetVisible()) {
      return false;
    }
    const gfx::Rect button_rect =
        views::View::ConvertRectToTarget(this, handoff_button_.get(), rect);
    return handoff_button_->HitTestRect(button_rect);
  }
  return false;
}

void AgentActuationOverlayView::AnimationProgressed(
    const gfx::Animation* animation) {
  if (animation == &pulse_animation_) {
    SchedulePaint();
  }
}

void AgentActuationOverlayView::OnAgentsChanged() {
  RefreshForCurrentTab();
}

void AgentActuationOverlayView::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (has_test_binding_) {
    return;
  }
  if (selection.active_tab_changed() ||
      change.type() == TabStripModelChange::kReplaced) {
    RefreshForCurrentTab();
  }
}

void AgentActuationOverlayView::OnHandoffButtonPressed() {
  if (!agent_service_) {
    return;
  }
  auto [current_tab, contents] = ResolveTargetTab();
  if (current_tab == tabs::TabHandle::Null()) {
    return;
  }
  if (state_ == TabActivityState::kPausedByUser) {
    agent_service_->ResumeTabActuation(current_tab);
  } else if (state_ == TabActivityState::kWorking) {
    agent_service_->PauseTabActuation(current_tab);
  }
}

void AgentActuationOverlayView::OnWebContentsDetached() {
  if (has_test_binding_) {
    return;
  }
  // WebView::SetWebContents(nullptr) notifies detach callbacks before clearing
  // web_contents(), so transition straight to kIdle instead of reading a stale
  // WebContents pointer via ResolveTargetTab().
  ApplyActivityState(TabActivityState::kIdle, /*input_locked=*/false, nullptr);
}

void AgentActuationOverlayView::OnContentsViewDeleting() {
  web_contents_attached_subscription_ = {};
  web_contents_detached_subscription_ = {};
  if (!has_test_binding_) {
    ApplyActivityState(TabActivityState::kIdle, /*input_locked=*/false,
                       nullptr);
  }
}

void AgentActuationOverlayView::UpdatePulseAnimation() {
  if (state_ != TabActivityState::kWorking) {
    pulse_animation_.Stop();
    return;
  }
  if (GetWidget() && IsDrawn() && gfx::Animation::ShouldRenderRichAnimation()) {
    if (!pulse_animation_.is_animating()) {
      pulse_animation_.Reset();
      pulse_animation_.StartThrobbing(/*cycles_til_stop=*/-1);
    }
  } else {
    pulse_animation_.Stop();
    pulse_animation_.Reset(1.0);
  }
}

void AgentActuationOverlayView::ApplyActivityState(
    TabActivityState state,
    bool input_locked,
    content::WebContents* target_contents) {
  if (ignored_web_contents_.get() != target_contents) {
    ReleaseInputBlock();
  }

  const bool was_visible = GetVisible();
  state_ = state;
  input_locked_ = input_locked;

  if (state_ != TabActivityState::kWorking &&
      state_ != TabActivityState::kPausedByUser) {
    pulse_animation_.Stop();
    ReleaseInputBlock();
    SetVisible(false);
    return;
  }

  bool contents_had_focus = false;
  if (state_ == TabActivityState::kWorking) {
    handoff_button_->SetText(
        l10n_util::GetStringUTF16(IDS_AGENTS_TAKE_OVER_TASK));
    if (input_locked_) {
      if (GetWidget() && !scoped_ignore_input_events_.has_value() &&
          target_contents) {
        ignored_web_contents_ = target_contents->GetWeakPtr();
        scoped_ignore_input_events_.emplace(
            target_contents->IgnoreInputEvents(base::BindRepeating(
                &AgentActuationOverlayView::ShouldAllowWebInputEvent)));
      }
      if (scoped_ignore_input_events_.has_value()) {
        if (views::View* contents_view = contents_view_tracker_.view()) {
          if (views::FocusManager* focus_manager = GetFocusManager();
              focus_manager &&
              contents_view->Contains(focus_manager->GetFocusedView())) {
            contents_had_focus = true;
          }
          if (contents_view->GetFocusBehavior() !=
              views::View::FocusBehavior::NEVER) {
            if (!saved_contents_focus_behavior_.has_value()) {
              saved_contents_focus_behavior_ =
                  contents_view->GetFocusBehavior();
            }
            contents_view->SetFocusBehavior(views::View::FocusBehavior::NEVER);
          }
        }
      }
    } else {
      ReleaseInputBlock();
    }
  } else if (state_ == TabActivityState::kPausedByUser) {
    handoff_button_->SetText(
        l10n_util::GetStringUTF16(IDS_AGENTS_GIVE_TASK_BACK));
    ReleaseInputBlock();
  }

  SetVisible(true);
  if (contents_had_focus) {
    if (views::FocusManager* focus_manager = GetFocusManager()) {
      if (handoff_button_ && handoff_button_->IsFocusable()) {
        focus_manager->SetFocusedView(handoff_button_);
      } else {
        focus_manager->ClearFocus();
      }
    }
  }
  UpdatePulseAnimation();
  if (!was_visible && parent()) {
    // Ensure ContentsContainerView recalculates bounds immediately when
    // actuation starts on an already-active tab.
    parent()->InvalidateLayout();
  }
  InvalidateLayout();
  SchedulePaint();
}

void AgentActuationOverlayView::ReleaseInputBlock() {
  scoped_ignore_input_events_.reset();
  ignored_web_contents_.reset();
  if (saved_contents_focus_behavior_.has_value()) {
    if (views::View* view = contents_view_tracker_.view()) {
      auto* web_view = static_cast<views::WebView*>(view);
      web_view->SetFocusBehavior(web_view->web_contents()
                                     ? *saved_contents_focus_behavior_
                                     : views::View::FocusBehavior::NEVER);
    }
    saved_contents_focus_behavior_.reset();
  }
}

std::pair<tabs::TabHandle, content::WebContents*>
AgentActuationOverlayView::ResolveTargetTab() {
  if (has_test_binding_) {
    return {bound_tab_, bound_web_contents_.get()};
  }
  if (tracks_contents_view_) {
    if (views::View* view = contents_view_tracker_.view()) {
      if (content::WebContents* contents =
              static_cast<views::WebView*>(view)->web_contents()) {
        if (tabs::TabInterface* tab =
                tabs::TabInterface::MaybeGetFromContents(contents)) {
          return {tab->GetHandle(), contents};
        }
      }
    }
    return {tabs::TabHandle::Null(), nullptr};
  }
  if (browser_ && browser_->GetTabStripModel()) {
    if (tabs::TabInterface* active =
            browser_->GetTabStripModel()->GetActiveTab()) {
      return {active->GetHandle(), active->GetContents()};
    }
  }
  return {tabs::TabHandle::Null(), nullptr};
}

BEGIN_METADATA(AgentActuationOverlayView)
END_METADATA

}  // namespace agents
