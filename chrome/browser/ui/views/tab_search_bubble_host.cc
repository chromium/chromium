// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tab_search_bubble_host.h"

#include <optional>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/strcat.h"
#include "base/trace_event/named_trigger.h"
#include "base/trace_event/trace_event.h"
#include "chrome/browser/feature_engagement/tracker_factory.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/fullscreen/browser_window_fullscreen_controller.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/tabs/tab_group_model.h"
#include "chrome/browser/ui/tabs/tab_strip_prefs.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/view_ids.h"
#include "chrome/browser/ui/views/tab_search_bubble_host_observer.h"
#include "chrome/browser/ui/views/tabs/tab_strip.h"
#include "chrome/browser/ui/views/tabs/tab_strip_controller.h"
#include "chrome/browser/ui/webui/tab_search/tab_search_prefs.h"
#include "chrome/browser/ui/webui/tab_search/tab_search_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/feature_engagement/public/event_constants.h"
#include "components/feature_engagement/public/feature_constants.h"
#include "components/feature_engagement/public/tracker.h"
#include "components/prefs/pref_service.h"
#include "components/saved_tab_groups/public/features.h"
#include "content/public/browser/navigation_controller.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/compositor/compositor.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/views/widget/widget.h"

namespace {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class TabSearchOpenAction {
  kMouseClick = 0,
  kKeyboardNavigation = 1,
  kKeyboardShortcut = 2,
  kTouchGesture = 3,
  kMaxValue = kTouchGesture,
};

TabSearchOpenAction GetActionForEvent(const ui::Event& event) {
  if (event.IsMouseEvent()) {
    return TabSearchOpenAction::kMouseClick;
  }
  return event.IsKeyEvent() ? TabSearchOpenAction::kKeyboardNavigation
                            : TabSearchOpenAction::kTouchGesture;
}

}  // namespace

TabSearchBubbleHost::TabSearchBubbleHost(
    views::Button* button,
    BrowserWindowInterface* browser_window_interface)
    : TabSearchBubbleHost(button,
                          browser_window_interface,
                          ui::ElementIdentifier()) {
  CHECK(button_);
  // LINT.IfChange(menu_button_controller)
  auto menu_button_controller = std::make_unique<views::MenuButtonController>(
      button_,
      base::BindRepeating(&TabSearchBubbleHost::ButtonPressed,
                          base::Unretained(this)),
      std::make_unique<views::Button::DefaultButtonControllerDelegate>(
          button_));
  // LINT.ThenChange(:pressed_lock_)
  button_->SetButtonController(std::move(menu_button_controller));
}

TabSearchBubbleHost::TabSearchBubbleHost(
    BrowserWindowInterface* browser_window_interface,
    ui::ElementIdentifier anchor_element_id)
    : TabSearchBubbleHost(/*button=*/nullptr,
                          browser_window_interface,
                          anchor_element_id) {
  CHECK(anchor_element_id_);
}

TabSearchBubbleHost::TabSearchBubbleHost(
    views::Button* button,
    BrowserWindowInterface* browser_window_interface,
    ui::ElementIdentifier anchor_element_id)
    : button_(button),
      anchor_element_id_(anchor_element_id),
      profile_(browser_window_interface->GetProfile()),
      browser_window_interface_(browser_window_interface),
      webui_bubble_manager_(WebUIBubbleManager::Create<TabSearchUI>(
          browser_window_interface,
          GURL(chrome::kChromeUITabSearchURL),
          IDS_ACCNAME_TAB_SEARCH)),
      widget_open_timer_(base::BindRepeating([](base::TimeDelta time_elapsed) {
        base::UmaHistogramMediumTimes("Tabs.TabSearch.WindowDisplayedDuration3",
                                      time_elapsed);
      })) {
  webui_bubble_manager_observer_.Observe(webui_bubble_manager_.get());
}

TabSearchBubbleHost::~TabSearchBubbleHost() {
  for (auto& observer : observers_) {
    observer.OnHostDestroying();
  }
}

void TabSearchBubbleHost::OnWidgetVisibilityChanged(views::Widget* widget,
                                                    bool visible) {
  CHECK_EQ(webui_bubble_manager_->GetBubbleWidget(), widget);
  if (visible && widget && bubble_created_time_.has_value()) {
    widget->GetCompositor()->RequestSuccessfulPresentationTimeForNextFrame(
        base::BindOnce(
            [](base::TimeTicks bubble_created_time,
               bool bubble_using_cached_web_contents,
               WebUIContentsWarmupLevel contents_warmup_level,
               const viz::FrameTimingDetails& frame_timing_details) {
              base::TimeTicks presentation_timestamp =
                  frame_timing_details.presentation_feedback.timestamp;
              base::TimeDelta time_to_show =
                  presentation_timestamp - bubble_created_time;
              base::UmaHistogramMediumTimes(
                  bubble_using_cached_web_contents
                      ? "Tabs.TabSearch.WindowTimeToShowCachedWebView2"
                      : "Tabs.TabSearch.WindowTimeToShowUncachedWebView2",
                  time_to_show);
              base::UmaHistogramMediumTimes(
                  base::StrCat({"Tabs.TabSearch.TimeToShow.",
                                ToString(contents_warmup_level)}),
                  time_to_show);
            },
            *bubble_created_time_,
            webui_bubble_manager_->bubble_using_cached_web_contents(),
            webui_bubble_manager_->contents_warmup_level()));
  } else if (!visible && bubble_created_time_.has_value()) {
    const base::TimeDelta time_to_close =
        base::TimeTicks::Now() - bubble_created_time_.value();
    base::UmaHistogramMediumTimes("Tabs.TabSearch.TimeToClose", time_to_close);
    bubble_created_time_.reset();
  }
}

void TabSearchBubbleHost::OnWidgetDestroying(views::Widget* widget) {
  CHECK_EQ(webui_bubble_manager_->GetBubbleWidget(), widget,
           base::NotFatalUntil::M162);
  CHECK(bubble_widget_observation_.IsObservingSource(
            webui_bubble_manager_->GetBubbleWidget()),
        base::NotFatalUntil::M162);
  bubble_widget_observation_.Reset();
  pressed_lock_.reset();

  for (auto& observer : observers_) {
    observer.OnBubbleDestroying();
  }
}

void TabSearchBubbleHost::BeforeBubbleWidgetShowed(views::Widget* widget) {
  CHECK_EQ(widget, webui_bubble_manager_->GetBubbleWidget());
  // There should only ever be a single bubble widget active for the
  // TabSearchBubbleHost.
  CHECK(!bubble_widget_observation_.IsObserving(), base::NotFatalUntil::M162);
  bubble_widget_observation_.Observe(widget);
  widget_open_timer_.Reset(widget);

  // Notify the TabSearchUI that the bubble widget is shown. Since the bubble
  // manager can preload the page, this allows the UI to force refresh the
  // contents of the page.
  if (auto* tab_search_ui = GetTabSearchUI()) {
    tab_search_ui->BeforeBubbleWidgetShowed();
  }

  widget->GetCompositor()->RequestSuccessfulPresentationTimeForNextFrame(
      base::BindOnce(
          [](base::TimeTicks button_pressed_time,
             const viz::FrameTimingDetails& frame_timing_details) {
            base::TimeTicks presentation_timestamp =
                frame_timing_details.presentation_feedback.timestamp;
            base::UmaHistogramMediumTimes(
                "Tabs.TabSearch."
                "ButtonPressedToNextFramePresented",
                presentation_timestamp - button_pressed_time);
          },
          base::TimeTicks::Now()));
}

void TabSearchBubbleHost::AddObserver(TabSearchBubbleHostObserver* observer) {
  observers_.AddObserver(observer);
}

void TabSearchBubbleHost::RemoveObserver(
    TabSearchBubbleHostObserver* observer) {
  observers_.RemoveObserver(observer);
}

bool TabSearchBubbleHost::ShowTabSearchBubble(
    bool triggered_by_keyboard_shortcut,
    std::optional<gfx::Rect> anchor_rect) {
  TRACE_EVENT0("ui", "TabSearchBubbleHost::ShowTabSearchBubble");
  base::trace_event::EmitNamedTrigger("show-tab-search-bubble");

  if (webui_bubble_manager_->GetBubbleWidget() ||
      BrowserWindowFullscreenController::IsLockedFullscreen(
          browser_window_interface_)) {
    return false;
  }

  const std::optional<WebUIBubbleManager::Anchor> anchor =
      ResolveAnchor(anchor_rect);
  if (!anchor.has_value()) {
    return false;
  }

  for (auto& observer : observers_) {
    observer.OnBubbleInitializing();
  }

  bubble_created_time_ = base::TimeTicks::Now();
  webui_bubble_manager_->set_widget_initialization_callback(base::BindOnce(
      [](base::TimeTicks bubble_init_start_time) {
        base::UmaHistogramMediumTimes(
            "Tabs.TabSearch.BubbleWidgetInitializationTime",
            base::TimeTicks::Now() - bubble_init_start_time);
      },
      *bubble_created_time_));

  const tabs::TabSearchPosition position =
      tabs::GetTabSearchPosition(browser_window_interface_);
  webui_bubble_manager_->ShowBubble(
      *anchor,
      (position == tabs::TabSearchPosition::kLeadingHorizontalTabstrip ||
       position == tabs::TabSearchPosition::kVerticalTabstrip)
          ? views::BubbleBorder::TOP_LEFT
          : views::BubbleBorder::TOP_RIGHT,
      kTabSearchBubbleElementId);

  auto* tracker =
      feature_engagement::TrackerFactory::GetForBrowserContext(profile_);
  if (tracker) {
    tracker->NotifyEvent(feature_engagement::events::kTabSearchOpened);
  }

  if (triggered_by_keyboard_shortcut) {
    base::UmaHistogramEnumeration("Tabs.TabSearch.OpenAction",
                                  TabSearchOpenAction::kKeyboardShortcut);
  }

  if (button_) {
    // Hold the pressed lock while the |bubble_| is active.
    // LINT.IfChange(pressed_lock_)
    pressed_lock_ =
        static_cast<views::MenuButtonController*>(button_->button_controller())
            ->TakeLock();
    // LINT.ThenChange(:menu_button_controller)
  }
  return true;
}

void TabSearchBubbleHost::CloseTabSearchBubble() {
  webui_bubble_manager_->CloseBubble();
}

void TabSearchBubbleHost::ButtonPressed(const ui::Event& event) {
  if (ShowTabSearchBubble()) {
    // Only log the open action if it resulted in creating a new instance of the
    // Tab Search bubble.
    base::UmaHistogramEnumeration("Tabs.TabSearch.OpenAction",
                                  GetActionForEvent(event));
    return;
  }
  CloseTabSearchBubble();
}

std::optional<WebUIBubbleManager::Anchor> TabSearchBubbleHost::ResolveAnchor(
    std::optional<gfx::Rect> anchor_rect) {
  if (anchor_rect.has_value()) {
    return *anchor_rect != gfx::Rect()
               ? std::optional<WebUIBubbleManager::Anchor>(*anchor_rect)
               : std::nullopt;
  }
  if (button_) {
    return WebUIBubbleManager::Anchor(button_);
  }
  if (anchor_element_id_) {
    if (auto* browser_elements =
            BrowserElements::From(browser_window_interface_)) {
      if (ui::TrackedElement* element =
              browser_elements->GetElement(anchor_element_id_)) {
        if (const gfx::Rect bounds = element->GetScreenBounds();
            bounds != gfx::Rect()) {
          return bounds;
        }
      }
    }
  }
  return std::nullopt;
}

TabSearchUI* TabSearchBubbleHost::GetTabSearchUI() {
  auto* wrapper = webui_bubble_manager_->GetContentsWrapper();
  if (!wrapper) {
    return nullptr;
  }

  auto* web_contents = wrapper->web_contents();
  if (!web_contents) {
    return nullptr;
  }

  auto* web_ui = web_contents->GetWebUI();
  if (!web_ui) {
    return nullptr;
  }

  return web_ui->GetController()->GetAs<TabSearchUI>();
}
