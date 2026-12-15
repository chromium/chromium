// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/chromeos/tab_scrubber/tab_scrubber.h"

#include <stdint.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>

#include "ash/shell.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/location.h"
#include "base/metrics/histogram_macros.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/immersive/immersive_mode_controller.h"
#include "chrome/browser/ui/tabs/tab_scrubber_target.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/tabs/tab_strip_user_gesture_details.h"
#include "chrome/browser/ui/window_feature_controller/window_feature_controller.h"
#include "chromeos/ash/components/browser_delegate/browser_controller.h"
#include "chromeos/ash/components/browser_delegate/browser_delegate.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/event_utils.h"
#include "ui/events/gesture_detection/gesture_configuration.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/widget/widget.h"

namespace ash {

namespace {

TabScrubber* g_tab_scrubber = nullptr;

BrowserDelegate* GetActiveBrowser() {
  BrowserDelegate* browser =
      BrowserController::GetInstance()->GetLastUsedBrowser();
  if (!browser ||
      !WindowFeatureController::From(&browser->GetBrowser())
           ->SupportsWindowFeature(
               WindowFeatureController::WindowFeature::kFeatureTabStrip) ||
      !browser->IsActive()) {
    return nullptr;
  }
  return browser;
}

views::Widget* GetWidget(BrowserDelegate* browser) {
  CHECK(browser);
  return views::Widget::GetWidgetForNativeWindow(browser->GetNativeWindow());
}

gfx::Point ComputeStartPoint(const gfx::Rect& tab_bounds,
                             const gfx::Insets& contents_insets,
                             int tab_overlap,
                             TabScrubber::Direction direction) {
  // Start the swipe where the tab contents start/end.  This provides a small
  // amount of slop inside the tab before a swipe will change tabs.
  int left = contents_insets.left();
  int right = contents_insets.right();

  // The contents insets are logical rather than physical, so reverse them for
  // RTL.
  if (base::i18n::IsRTL()) {
    std::swap(left, right);
  }

  // For very narrow tabs, the contents insets may be too large.  Clamp to the
  // opposite edges of the tab, which should be at (overlap / 2).
  gfx::Rect tab_edges = tab_bounds;
  // For odd overlap values, be conservative and inset both edges rounding up.
  tab_edges.Inset(gfx::Insets::VH(0, (tab_overlap + 1) / 2));
  const int x = (direction == TabScrubber::LEFT)
                    ? std::min(tab_bounds.x() + left, tab_edges.right())
                    : std::max(tab_bounds.right() - right, tab_edges.x());

  return gfx::Point(x, tab_bounds.CenterPoint().y());
}

}  // namespace

// static
TabScrubber* TabScrubber::GetInstance() {
  return g_tab_scrubber;
}

// static
gfx::Point TabScrubber::GetStartPoint(const TabScrubberTarget* target,
                                      int index,
                                      TabScrubber::Direction direction) {
  CHECK(target);
  return ComputeStartPoint(target->GetTabBoundsInStrip(index),
                           target->GetTabContentsInsets(index),
                           target->GetTabOverlap(index), direction);
}

bool TabScrubber::IsActivationPending() {
  return activate_timer_.IsRunning();
}

void TabScrubber::SetEnabled(bool enabled) {
  enabled_ = enabled;
}

void TabScrubber::SynthesizedScrollEvent(float x_offset,
                                         bool is_fling_scroll_event) {
  // EventType::kScrollFlingStart and EventType::kScrollFlingCancel are both
  // handled in the same way inside OnScrollEvent(), so we can set
  // EventType::kScrollFlingStart if `is_fling_scroll_event` is true.
  // TODO(crbug.com/40207972): Instead of generating event here, use the real
  // event passed from wayland.
  ui::EventType event_type = is_fling_scroll_event
                                 ? ui::EventType::kScrollFlingStart
                                 : ui::EventType::kScroll;
  // Set `y_offset` as zero so that its absolute value is always not larger than
  // that of `x_offset` to represent the horizontal scroll.
  constexpr float y_offset = 0.f;
  ui::ScrollEvent event(event_type, gfx::PointF(), gfx::PointF(),
                        ui::EventTimeForNow(),
                        /*flags=*/0, x_offset, y_offset,
                        /*x_offset_ordinal=*/0.f,
                        /*y_offset_ordinal=*/0.f, kFingerCount);
  OnScrollEvent(&event);
}

TabScrubber::TabScrubber() {
  CHECK(!g_tab_scrubber);
  g_tab_scrubber = this;
  ash::Shell::Get()->AddPreTargetHandler(this);
  browser_controller_observation_.Observe(BrowserController::GetInstance());
}

TabScrubber::~TabScrubber() {
  CHECK_EQ(g_tab_scrubber, this);
  TabStripModelObserver::StopObservingAll(this);
  g_tab_scrubber = nullptr;
  ash::Shell::Get()->RemovePreTargetHandler(this);
}

void TabScrubber::OnScrollEvent(ui::ScrollEvent* event) {
  if (!enabled_) {
    return;
  }

  if (event->IsFlingScrollEvent()) {
    // If we are not scrubbing, do not mark the event as handled here so that
    // other events can consume it.
    if (FinishScrub(true)) {
      event->SetHandled();
    }
    immersive_reveal_lock_.reset();
    return;
  }

  if (event->finger_count() != kFingerCount) {
    return;
  }

  BrowserDelegate* browser = GetActiveBrowser();
  if (!browser || (scrubbing_ && browser_ && browser != browser_) ||
      (highlighted_tab_ != -1 && static_cast<size_t>(highlighted_tab_) >=
                                     browser->GetWebContentsCount())) {
    if (FinishScrub(false)) {
      event->SetHandled();
    }
    return;
  }

  TabScrubberTarget* const target =
      TabScrubberTarget::From(&browser->GetBrowser());
  if (!target || !target->CanScrub() || (scrubbing_ && target->IsAnimating())) {
    if (FinishScrub(false)) {
      event->SetHandled();
    }
    return;
  }

  // If the scroll is vertical, do not start scrubbing.
  if (!scrubbing_ &&
      std::abs(event->x_offset()) < std::abs(event->y_offset())) {
    return;
  }

  // We are handling the event.
  event->SetHandled();

  // The event's x_offset doesn't change in an RTL layout. Negative value means
  // left, positive means right.
  float x_offset = event->x_offset();
  if (!scrubbing_) {
    BeginScrub(browser, target, x_offset);
  } else if (highlighted_tab_ == -1) {
    // Has the direction of the swipe changed while scrubbing?
    Direction direction = (x_offset < 0) ? LEFT : RIGHT;
    if (direction != swipe_direction_) {
      ScrubDirectionChanged(direction);
    }
  }

  UpdateSwipeX(x_offset);

  const gfx::Point swipe_point(swipe_x_, swipe_y_);
  std::optional<int> new_index = target->GetTabIndexAtPoint(swipe_point);
  if (!new_index) {
    return;
  }

  TabStripModel* const model = browser_->GetBrowser().GetTabStripModel();
  if (!model->ContainsIndex(*new_index) || model->IsTabCollapsed(*new_index)) {
    return;
  }

  if (highlighted_tab_ == -1 && *new_index == model->active_index()) {
    return;
  }

  if (*new_index != highlighted_tab_) {
    if (activate_timer_.IsRunning()) {
      activate_timer_.Reset();
    } else {
      ScheduleFinishScrubIfNeeded();
    }
  }

  UpdateHighlightedTab(*new_index);
}

void TabScrubber::OnBrowserActivated(BrowserDelegate* browser) {
  if (scrubbing_ && browser_ && browser != browser_) {
    FinishScrub(false);
    immersive_reveal_lock_.reset();
  }
}

void TabScrubber::OnBrowserClosed(BrowserDelegate* browser) {
  if (browser != browser_) {
    return;
  }

  // Avoid mutating hover state on tabs belonging to a closing browser.
  highlighted_tab_ = -1;
  FinishScrub(false);
  immersive_reveal_lock_.reset();
}

void TabScrubber::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  switch (change.type()) {
    case TabStripModelChange::kInserted:
      for (const auto& contents : change.GetInsert()->contents) {
        OnTabAdded(contents.index);
      }
      break;
    case TabStripModelChange::kRemoved:
      for (const auto& contents : change.GetRemove()->contents) {
        OnTabRemoved(contents.index);
        if (!scrubbing_) {
          break;
        }
      }
      break;
    case TabStripModelChange::kMoved: {
      const auto* move = change.GetMove();
      OnTabMoved(move->from_index, move->to_index);
      break;
    }
    case TabStripModelChange::kReplaced:
    case TabStripModelChange::kSelectionOnly:
      break;
  }
}

void TabScrubber::OnTabAdded(int index) {
  if (highlighted_tab_ == -1) {
    return;
  }

  if (index <= highlighted_tab_) {
    ++highlighted_tab_;
  }
}

void TabScrubber::OnTabMoved(int from_index, int to_index) {
  if (highlighted_tab_ == -1) {
    return;
  }

  if (from_index == highlighted_tab_) {
    highlighted_tab_ = to_index;
  } else if (from_index < highlighted_tab_ && highlighted_tab_ <= to_index) {
    --highlighted_tab_;
  } else if (from_index > highlighted_tab_ && highlighted_tab_ >= to_index) {
    ++highlighted_tab_;
  }
}

void TabScrubber::OnTabRemoved(int index) {
  if (highlighted_tab_ == -1) {
    return;
  }
  if (index == highlighted_tab_) {
    highlighted_tab_ = -1;
    FinishScrub(false);
    return;
  }
  if (index < highlighted_tab_) {
    --highlighted_tab_;
  }
}

void TabScrubber::BeginScrub(BrowserDelegate* browser,
                             TabScrubberTarget* target,
                             float x_offset) {
  CHECK(browser, base::NotFatalUntil::M162);
  CHECK(target, base::NotFatalUntil::M162);
  CHECK(target->CanScrub(), base::NotFatalUntil::M162);

  scrubbing_start_time_ = base::TimeTicks::Now();
  scrubbing_ = true;
  browser_ = browser;

  Direction direction = (x_offset < 0) ? LEFT : RIGHT;
  ScrubDirectionChanged(direction);

  if (auto* const immersive_controller =
          ImmersiveModeController::From(&browser_->GetBrowser());
      immersive_controller && immersive_controller->IsEnabled()) {
    immersive_reveal_lock_ = immersive_controller->GetRevealedLock(
        ImmersiveModeController::ANIMATE_REVEAL_YES);
  }

  browser_->GetBrowser().GetTabStripModel()->AddObserver(this);

  // Capture the event so that the scroll event will not be handled by other
  // clients. This is required to work well with overview mode gesture.
  if (views::Widget* widget = GetWidget(browser_)) {
    widget->SetCapture(/*view=*/nullptr);
  }
}

bool TabScrubber::FinishScrub(bool activate) {
  const bool stops_scrubbing = scrubbing_;
  activate_timer_.Stop();
  TabStripModelObserver::StopObservingAll(this);

  if (browser_) {
    if (views::Widget* widget = GetWidget(browser_)) {
      widget->ReleaseCapture();
    }

    TabScrubberTarget* const target =
        TabScrubberTarget::From(&browser_->GetBrowser());
    if (highlighted_tab_ != -1 && target) {
      target->HideTabHover(highlighted_tab_);
    }

    if (activate && highlighted_tab_ != -1) {
      TabStripModel* const model = browser_->GetBrowser().GetTabStripModel();
      if (model->ContainsIndex(highlighted_tab_) &&
          !model->IsTabCollapsed(highlighted_tab_)) {
        int distance = std::abs(highlighted_tab_ - model->active_index());
        UMA_HISTOGRAM_CUSTOM_COUNTS("Tabs.ScrubDistance", distance, 1, 20, 21);
        UMA_HISTOGRAM_TIMES("Tabs.ScrubDuration",
                            base::TimeTicks::Now() - scrubbing_start_time_);
        model->ActivateTabAt(
            highlighted_tab_,
            TabStripUserGestureDetails(
                TabStripUserGestureDetails::GestureType::kOther));
      }
    }
  }

  browser_ = nullptr;
  swipe_x_ = -1;
  swipe_y_ = -1;
  scrubbing_ = false;
  highlighted_tab_ = -1;

  return stops_scrubbing;
}

void TabScrubber::ScheduleFinishScrubIfNeeded() {
  // Tests use a really long delay to ensure RunLoops don't unnecessarily
  // trigger the timer running.
  const base::TimeDelta delay =
      base::Milliseconds(use_default_activation_delay_ ? 200 : 20000);
  activate_timer_.Start(
      FROM_HERE, delay,
      base::BindRepeating(base::IgnoreResult(&TabScrubber::FinishScrub),
                          base::Unretained(this), true));
}

void TabScrubber::ScrubDirectionChanged(Direction direction) {
  CHECK(browser_, base::NotFatalUntil::M162);
  CHECK(scrubbing_, base::NotFatalUntil::M162);

  swipe_direction_ = direction;
  TabScrubberTarget* const target =
      TabScrubberTarget::From(&browser_->GetBrowser());
  if (!target) {
    return;
  }
  const gfx::Point start_point = GetStartPoint(
      target, browser_->GetBrowser().GetTabStripModel()->active_index(),
      swipe_direction_);
  swipe_x_ = start_point.x();
  swipe_y_ = start_point.y();
}

void TabScrubber::UpdateSwipeX(float x_offset) {
  CHECK(browser_, base::NotFatalUntil::M162);
  CHECK(scrubbing_, base::NotFatalUntil::M162);

  TabScrubberTarget* const target =
      TabScrubberTarget::From(&browser_->GetBrowser());
  if (!target) {
    return;
  }
  TabStripModel* const model = browser_->GetBrowser().GetTabStripModel();
  const int tab_count = std::min(target->GetTabCount(), model->count());
  if (tab_count <= 0) {
    return;
  }

  // Skip tabs inside collapsed tab groups when computing scrub endpoints.
  int first_visible_index = -1;
  int last_visible_index = -1;
  for (int i = 0; i < tab_count; ++i) {
    if (!model->IsTabCollapsed(i)) {
      if (first_visible_index == -1) {
        first_visible_index = i;
      }
      last_visible_index = i;
    }
  }
  if (first_visible_index == -1) {
    return;
  }

  // Make the swipe speed inversely proportional with the number of tabs:
  // Each added tab introduces a reduction of 2% in |x_offset|, with a value of
  // one fourth of |x_offset| as the minimum (i.e. we need 38 tabs to reach
  // that minimum reduction). Please note, x_offset might be negative.
  float min = 0.25f * x_offset;
  float max = x_offset;
  if (x_offset < 0) {
    std::swap(min, max);
  }
  swipe_x_ += std::clamp(x_offset - (tab_count * 0.02f * x_offset), min, max);

  // In an RTL layout, everything is mirrored, i.e. the index of the first tab
  // (with the smallest X mirrored co-ordinates) is actually the index of the
  // last tab. Same for the index of the last tab.
  const int first_tab_index =
      base::i18n::IsRTL() ? last_visible_index : first_visible_index;
  const int last_tab_index =
      base::i18n::IsRTL() ? first_visible_index : last_visible_index;

  const int first_tab_center =
      target->GetTabBoundsInStrip(first_tab_index).CenterPoint().x();
  const int last_tab_center =
      target->GetTabBoundsInStrip(last_tab_index).CenterPoint().x();

  const float min_x =
      static_cast<float>(std::min(first_tab_center, last_tab_center));
  const float max_x =
      static_cast<float>(std::max(first_tab_center, last_tab_center));
  swipe_x_ = std::clamp(swipe_x_, min_x, max_x);
}

void TabScrubber::UpdateHighlightedTab(int new_index) {
  CHECK(scrubbing_, base::NotFatalUntil::M162);

  if (new_index == highlighted_tab_) {
    return;
  }

  TabScrubberTarget* const target =
      TabScrubberTarget::From(&browser_->GetBrowser());
  if (!target) {
    return;
  }

  if (highlighted_tab_ != -1) {
    target->HideTabHover(highlighted_tab_);
  }

  if (new_index != browser_->GetBrowser().GetTabStripModel()->active_index()) {
    highlighted_tab_ = new_index;
    target->ShowTabHover(new_index);
  } else {
    highlighted_tab_ = -1;
  }

  target->ScrollTabToVisible(new_index);
}

}  // namespace ash
