// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"

#include "base/memory/raw_ref.h"
#include "base/strings/strcat.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager.h"
#include "chrome/browser/ui/webui/agents_flyout/agents_flyout_ui.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "content/public/common/url_constants.h"
#include "net/base/url_util.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/mouse_constants.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"

namespace agents {

namespace {

GURL GetFlyoutUrl(const AgentFlyoutBubbleController::Target& target) {
  GURL url(base::StrCat({content::kChromeUIScheme, "://",
                         chrome::kChromeUIAgentsFlyoutHost, "/"}));
  if (!target.extension_id) {
    return url;
  }
  return net::AppendQueryParameter(url, "extension_id", *target.extension_id);
}

}  // namespace

// static
AgentFlyoutBubbleController::Target
AgentFlyoutBubbleController::Target::ForAgent(
    const extensions::ExtensionId& extension_id) {
  return Target{.extension_id = extension_id};
}

// static
AgentFlyoutBubbleController::Target
AgentFlyoutBubbleController::Target::AllAgents() {
  return Target();
}

// The area a hover flyout stays open over: its anchor and the flyout itself.
class AgentFlyoutBubbleController::HoverArea : public views::MouseWatcherHost {
 public:
  explicit HoverArea(const AgentFlyoutBubbleController& controller)
      : controller_(controller) {}

  // views::MouseWatcherHost:
  bool Contains(const gfx::Point& screen_point, EventType type) override {
    return controller_->IsInHoverArea(screen_point);
  }

 private:
  // Owns the MouseWatcher that owns this.
  const raw_ref<const AgentFlyoutBubbleController> controller_;
};

AgentFlyoutBubbleController::AgentFlyoutBubbleController(
    BrowserWindowInterface* browser)
    : browser_(browser) {}

AgentFlyoutBubbleController::~AgentFlyoutBubbleController() = default;

void AgentFlyoutBubbleController::Show(
    views::View* anchor,
    const extensions::ExtensionId& extension_id) {
  ShowImpl(anchor, Target::ForAgent(extension_id), /*for_hover=*/false);
}

void AgentFlyoutBubbleController::ShowForHover(
    views::View* anchor,
    const extensions::ExtensionId& extension_id) {
  ShowImpl(anchor, Target::ForAgent(extension_id), /*for_hover=*/true);
}

void AgentFlyoutBubbleController::ShowAll(views::View* anchor) {
  ShowImpl(anchor, Target::AllAgents(), /*for_hover=*/false);
}

void AgentFlyoutBubbleController::ShowImpl(views::View* anchor,
                                           const Target& target,
                                           bool for_hover) {
  if (target_ != target || !bubble_manager_) {
    // The target is part of the WebUI URL, so each target needs its own bubble
    // manager.
    Close();
    bubble_widget_observation_.Reset();
    target_ = target;
    bubble_manager_observation_.Reset();
    bubble_manager_ = WebUIBubbleManager::Create<AgentsFlyoutUI>(
        browser_, GetFlyoutUrl(target), IDS_AGENTS_FLYOUT_TITLE);
    bubble_manager_observation_.Observe(bubble_manager_.get());
  }
  if (IsShowing()) {
    // Promoting a hover flyout to persistent stops mouse-exit dismissal and
    // activates the bubble so standard click-outside / Escape dismissal works.
    if (showing_for_hover_ && !for_hover) {
      StopWatchingHover();
      showing_for_hover_ = false;
      if (views::Widget* widget = GetBubbleWidget()) {
        widget->widget_delegate()->SetCanActivate(true);
        if (widget->IsVisible()) {
          widget->Activate();
        }
      }
    }
    return;
  }
  StopWatchingHover();
  bubble_widget_observation_.Reset();
  // Finalize any already-closing bubble synchronously so reshowing right after
  // an async close does not get rejected by WebUIBubbleManager::ShowBubble().
  if (views::Widget* widget = GetBubbleWidget(); widget && widget->IsClosed()) {
    widget->CloseNow();
  }
  last_deactivation_close_time_ = base::TimeTicks();
  last_deactivation_close_target_.reset();
  showing_for_hover_ = for_hover;
  if (!bubble_manager_->ShowBubble(anchor, arrow_)) {
    return;
  }
  if (!for_hover) {
    return;
  }
  // MouseWatcher watches the pointer in all of Chrome's windows, since the
  // flyout is a separate window from the anchor's.
  hover_anchor_.SetView(anchor);
  mouse_watcher_ =
      std::make_unique<views::MouseWatcher>(std::make_unique<HoverArea>(*this),
                                            /*listener=*/this);
  mouse_watcher_->Start(anchor->GetWidget()->GetNativeWindow());
}

void AgentFlyoutBubbleController::Close() {
  StopWatchingHover();
  if (bubble_manager_) {
    bubble_manager_->CloseBubble();
  }
}

void AgentFlyoutBubbleController::SetArrow(views::BubbleBorder::Arrow arrow) {
  if (arrow_ == arrow) {
    return;
  }
  Close();
  arrow_ = arrow;
}

bool AgentFlyoutBubbleController::IsShowing() const {
  views::Widget* widget = GetBubbleWidget();
  return widget && !widget->IsClosed();
}

bool AgentFlyoutBubbleController::IsShowingFor(const Target& target) const {
  return IsShowing() && target_ == target;
}

bool AgentFlyoutBubbleController::WasRecentlyClosedByDeactivation(
    const Target& target) const {
  if (!showing_for_hover_ && target_ == target) {
    if (views::Widget* widget = GetBubbleWidget();
        widget && widget->IsClosed() &&
        widget->closed_reason() == views::Widget::ClosedReason::kLostFocus) {
      return true;
    }
  }
  return last_deactivation_close_target_ == target &&
         !last_deactivation_close_time_.is_null() &&
         (base::TimeTicks::Now() - last_deactivation_close_time_) <
             views::kMinimumTimeBetweenButtonClicks;
}

void AgentFlyoutBubbleController::MouseMovedOutOfHost() {
  // The watcher has stopped itself, and is still on the stack, so don't
  // destroy it here.
  hover_anchor_.SetView(nullptr);
  if (bubble_manager_) {
    bubble_manager_->CloseBubble();
  }
}

void AgentFlyoutBubbleController::OnWidgetClosing(views::Widget* widget) {
  if (!showing_for_hover_ &&
      widget->closed_reason() == views::Widget::ClosedReason::kLostFocus) {
    last_deactivation_close_time_ = base::TimeTicks::Now();
    last_deactivation_close_target_ = target_;
  }
}

void AgentFlyoutBubbleController::OnWidgetDestroying(views::Widget* widget) {
  if (!showing_for_hover_ &&
      widget->closed_reason() == views::Widget::ClosedReason::kLostFocus) {
    last_deactivation_close_time_ = base::TimeTicks::Now();
    last_deactivation_close_target_ = target_;
  }
  bubble_widget_observation_.Reset();
}

void AgentFlyoutBubbleController::BeforeBubbleWidgetShowed(
    views::Widget* widget) {
  if (!bubble_widget_observation_.IsObservingSource(widget)) {
    bubble_widget_observation_.Observe(widget);
  }
  // This runs before the bubble shows, including when the bubble manager
  // shows cached contents synchronously, so a hover never activates the
  // flyout.
  if (showing_for_hover_) {
    widget->widget_delegate()->SetCanActivate(false);
  }
}

views::Widget* AgentFlyoutBubbleController::GetBubbleWidget() const {
  return bubble_manager_ ? bubble_manager_->GetBubbleWidget() : nullptr;
}

bool AgentFlyoutBubbleController::IsInHoverArea(
    const gfx::Point& screen_point) const {
  const views::View* anchor = hover_anchor_.view();
  if (anchor && anchor->GetBoundsInScreen().Contains(screen_point)) {
    return true;
  }
  views::Widget* widget = GetBubbleWidget();
  return widget && widget->IsVisible() &&
         widget->GetWindowBoundsInScreen().Contains(screen_point);
}

void AgentFlyoutBubbleController::StopWatchingHover() {
  mouse_watcher_.reset();
  hover_anchor_.SetView(nullptr);
}

}  // namespace agents
