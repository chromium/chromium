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
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"

namespace agents {

namespace {

GURL GetFlyoutUrl(const extensions::ExtensionId& extension_id) {
  return net::AppendQueryParameter(
      GURL(base::StrCat({content::kChromeUIScheme, "://",
                         chrome::kChromeUIAgentsFlyoutHost, "/"})),
      "extension_id", extension_id);
}

}  // namespace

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
  ShowImpl(anchor, extension_id, /*for_hover=*/false);
}

void AgentFlyoutBubbleController::ShowForHover(
    views::View* anchor,
    const extensions::ExtensionId& extension_id) {
  ShowImpl(anchor, extension_id, /*for_hover=*/true);
}

void AgentFlyoutBubbleController::ShowImpl(
    views::View* anchor,
    const extensions::ExtensionId& extension_id,
    bool for_hover) {
  if (extension_id_ != extension_id || !bubble_manager_) {
    // The agent is part of the WebUI URL, so each agent needs its own bubble
    // manager.
    Close();
    extension_id_ = extension_id;
    bubble_manager_observation_.Reset();
    bubble_manager_ = WebUIBubbleManager::Create<AgentsFlyoutUI>(
        browser_, GetFlyoutUrl(extension_id), IDS_AGENTS_FLYOUT_TITLE);
    bubble_manager_observation_.Observe(bubble_manager_.get());
  }
  if (IsShowing()) {
    return;
  }
  StopWatchingHover();
  showing_for_hover_ = for_hover;
  bubble_manager_->ShowBubble(anchor, views::BubbleBorder::TOP_RIGHT);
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

bool AgentFlyoutBubbleController::IsShowing() const {
  views::Widget* widget = GetBubbleWidget();
  return widget && !widget->IsClosed();
}

void AgentFlyoutBubbleController::MouseMovedOutOfHost() {
  // The watcher has stopped itself, and is still on the stack, so don't
  // destroy it here.
  hover_anchor_.SetView(nullptr);
  if (bubble_manager_) {
    bubble_manager_->CloseBubble();
  }
}

void AgentFlyoutBubbleController::BeforeBubbleWidgetShowed(
    views::Widget* widget) {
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
