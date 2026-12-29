// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_flyout_bubble_controller.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ref.h"
#include "base/notreached.h"
#include "base/strings/strcat.h"
#include "base/timer/timer.h"
#include "chrome/browser/agents/agent.h"
#include "chrome/browser/agents/agent_prefs.h"
#include "chrome/browser/agents/agent_service.h"
#include "chrome/browser/agents/agent_service_factory.h"
#include "chrome/browser/extensions/extension_view_host.h"
#include "chrome/browser/extensions/extension_view_host_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/extensions/extension_popup_types.h"
#include "chrome/browser/ui/views/bubble/webui_bubble_manager.h"
#include "chrome/browser/ui/views/extensions/extension_popup.h"
#include "chrome/browser/ui/webui/agents_flyout/agents_flyout_ui.h"
#include "chrome/browser/ui/webui/top_chrome/webui_contents_wrapper.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/prefs/pref_service.h"
#include "components/sessions/content/session_tab_helper.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_accessibility_state.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/url_constants.h"
#include "extensions/browser/extension_action.h"
#include "extensions/browser/extension_action_manager.h"
#include "extensions/browser/extension_registry.h"
#include "extensions/common/constants.h"
#include "extensions/common/extension.h"
#include "extensions/common/extension_id.h"
#include "net/base/url_util.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/base/base_window.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/display/screen.h"
#include "ui/events/event.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/geometry/point.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/bubble/bubble_border.h"
#include "ui/views/bubble/bubble_dialog_delegate_view.h"
#include "ui/views/event_monitor.h"
#include "ui/views/mouse_constants.h"
#include "ui/views/mouse_watcher.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace agents {

namespace {

constexpr base::TimeDelta kNotificationDismissDelay = base::Seconds(10);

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
    : browser_(browser) {
  pref_change_registrar_.Init(browser_->GetProfile()->GetPrefs());
  pref_change_registrar_.Add(
      prefs::kAgentsFlyoutContent,
      base::BindRepeating(&AgentFlyoutBubbleController::Close,
                          base::Unretained(this)));
}

AgentFlyoutBubbleController::~AgentFlyoutBubbleController() {
  // Unlike the WebUI bubble, the extension popup isn't owned by this.
  if (extension_popup_) {
    extension_popup_->GetWidget()->Close();
  }
}

void AgentFlyoutBubbleController::Show(
    views::BubbleAnchor anchor,
    const extensions::ExtensionId& extension_id) {
  ShowImpl(anchor, Target::ForAgent(extension_id), ShowMode::kPersistent);
}

void AgentFlyoutBubbleController::ShowForHover(
    views::BubbleAnchor anchor,
    const extensions::ExtensionId& extension_id) {
  ShowImpl(anchor, Target::ForAgent(extension_id), ShowMode::kHover);
}

void AgentFlyoutBubbleController::ShowAll(views::BubbleAnchor anchor) {
  ShowImpl(anchor, Target::AllAgents(), ShowMode::kPersistent);
}

bool AgentFlyoutBubbleController::ShowAllForNotification(
    views::BubbleAnchor anchor) {
  if (IsShowing() && target_ != Target::AllAgents()) {
    return false;
  }
  if (is_showing_for_notification()) {
    RestartNotificationDismissTimer();
    return true;
  }
  // A showing all-agents flyout keeps its mode and updates its list in place.
  ShowImpl(anchor, Target::AllAgents(), ShowMode::kNotification);
  if (is_showing_for_notification()) {
    StartNotificationDismissal();
  }
  return IsShowingFor(Target::AllAgents());
}

void AgentFlyoutBubbleController::ShowImpl(views::BubbleAnchor anchor,
                                           const Target& target,
                                           ShowMode show_mode) {
  CHECK(!anchor.IsNull());
  // Hovering doesn't replace a notification.
  if (show_mode == ShowMode::kHover && is_showing_for_notification()) {
    return;
  }
  if (target_ != target || !bubble_manager_) {
    // The target is part of the WebUI URL, so each target needs its own bubble
    // manager.
    Close();
    FinishClosing();
    bubble_widget_observation_.Reset();
    target_ = target;
    bubble_manager_observation_.Reset();
    bubble_manager_ = WebUIBubbleManager::Create<AgentsFlyoutUI>(
        browser_, GetFlyoutUrl(target), IDS_AGENTS_FLYOUT_TITLE);
    bubble_manager_observation_.Observe(bubble_manager_.get());
  }
  if (IsShowing()) {
    if (show_mode_ == ShowMode::kPersistent) {
      return;
    }
    if (show_mode_ == ShowMode::kNotification) {
      if (show_mode == ShowMode::kPersistent) {
        PromoteToPersistent();
      }
      return;
    }
    const views::BubbleAnchor current_hover_anchor =
        hover_anchor_.view() ? views::BubbleAnchor(hover_anchor_.view())
                             : views::BubbleAnchor(hover_anchor_element_.get());
    if (!current_hover_anchor.IsSameAnchor(anchor)) {
      // `WebUIBubbleDialogView` stays bound to its initial anchor, so reopen
      // when switching to a different anchor.
      Close();
    } else {
      if (show_mode == ShowMode::kPersistent) {
        PromoteToPersistent();
      }
      return;
    }
  }
  StopWatchingHover();
  // Finalize any already-closing bubble synchronously so reshowing right after
  // an async close does not get rejected by WebUIBubbleManager::ShowBubble().
  FinishClosing();
  bubble_widget_observation_.Reset();
  last_deactivation_close_time_ = base::TimeTicks();
  last_deactivation_close_target_.reset();
  show_mode_ = show_mode;
  if (!ShowFlyoutContent(anchor) || show_mode_ != ShowMode::kHover) {
    return;
  }
  if (views::View* view_anchor = anchor.GetIfView()) {
    hover_anchor_.SetView(view_anchor);
  } else {
    hover_anchor_element_ = anchor.GetIfElement();
  }
  // MouseWatcher watches the pointer in all of Chrome's windows, since the
  // flyout is a separate window from the anchor's.
  mouse_watcher_ =
      std::make_unique<views::MouseWatcher>(std::make_unique<HoverArea>(*this),
                                            /*listener=*/this);
  mouse_watcher_->Start(browser_->GetWindow()->GetNativeWindow());
}

void AgentFlyoutBubbleController::PromoteToPersistent() {
  // Promoting stops mouse-exit dismissal and activates the bubble so standard
  // click-outside and Escape dismissal work.
  StopWatchingHover();
  StopNotificationDismissal();
  show_mode_ = ShowMode::kPersistent;
  if (extension_popup_) {
    extension_popup_->Activate();
    return;
  }
  views::Widget* widget = GetBubbleWidget();
  CHECK(widget);
  views::BubbleDialogDelegate* bubble =
      widget->widget_delegate()->AsBubbleDialogDelegate();
  bubble->SetCanActivate(true);
  bubble->set_close_on_deactivate(true);
  // Once the page is ready, the bubble activates and focuses its contents.
  if (!widget->IsVisible()) {
    return;
  }
  widget->Activate();
  bubble_manager_->GetContentsWrapper()->web_contents()->Focus();
}

void AgentFlyoutBubbleController::StartNotificationDismissal() {
  // Watch all of Chrome's windows, since the pointer moves over the flyout's
  // own window.
  notification_event_monitor_ = views::EventMonitor::CreateApplicationMonitor(
      this, browser_->GetWindow()->GetNativeWindow(),
      {ui::EventType::kMouseMoved, ui::EventType::kMouseExited});
  RestartNotificationDismissTimer();
}

void AgentFlyoutBubbleController::StopNotificationDismissal() {
  notification_dismiss_timer_.Stop();
  notification_event_monitor_.reset();
}

void AgentFlyoutBubbleController::RestartNotificationDismissTimer() {
  notification_dismiss_timer_.Stop();
  // The flyout shows once its page loads, which restarts the delay. Screen
  // reader users need time to find and read the flyout.
  views::Widget* widget = GetBubbleWidget();
  if (!widget || !widget->IsVisible() ||
      content::BrowserAccessibilityState::GetInstance()
          ->GetAccessibilityMode()
          .has_mode(ui::AXMode::kScreenReader) ||
      IsInFlyout(display::Screen::Get()->GetCursorScreenPoint())) {
    return;
  }
  // Unretained is safe because this owns the timer.
  notification_dismiss_timer_.Start(
      FROM_HERE, kNotificationDismissDelay,
      base::BindOnce(&AgentFlyoutBubbleController::Close,
                     base::Unretained(this)));
}

bool AgentFlyoutBubbleController::IsInFlyout(
    const gfx::Point& screen_point) const {
  views::Widget* widget = GetBubbleWidget();
  return widget && widget->IsVisible() &&
         widget->GetWindowBoundsInScreen().Contains(screen_point);
}

void AgentFlyoutBubbleController::Close() {
  StopNotificationDismissal();
  StopWatchingHover();
  CloseFlyoutContent();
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
  if (show_mode_ == ShowMode::kPersistent && target_ == target) {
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

void AgentFlyoutBubbleController::OnEvent(const ui::Event& event) {
  switch (event.type()) {
    case ui::EventType::kMouseMoved:
    case ui::EventType::kMouseExited:
      // Pause the delay while the pointer is over the flyout.
      if (IsInFlyout(display::Screen::Get()->GetCursorScreenPoint())) {
        notification_dismiss_timer_.Stop();
      } else if (!notification_dismiss_timer_.IsRunning()) {
        RestartNotificationDismissTimer();
      }
      return;
    default:
      NOTREACHED();
  }
}

void AgentFlyoutBubbleController::MouseMovedOutOfHost() {
  // The watcher has stopped itself, and is still on the stack, so don't
  // destroy it here.
  hover_anchor_.SetView(nullptr);
  hover_anchor_element_ = nullptr;
  CloseFlyoutContent();
}

void AgentFlyoutBubbleController::OnWidgetClosing(views::Widget* widget) {
  StopNotificationDismissal();
  if (show_mode_ == ShowMode::kPersistent &&
      widget->closed_reason() == views::Widget::ClosedReason::kLostFocus) {
    last_deactivation_close_time_ = base::TimeTicks::Now();
    last_deactivation_close_target_ = target_;
  }
}

void AgentFlyoutBubbleController::OnWidgetDestroying(views::Widget* widget) {
  StopNotificationDismissal();
  if (show_mode_ == ShowMode::kPersistent &&
      widget->closed_reason() == views::Widget::ClosedReason::kLostFocus) {
    last_deactivation_close_time_ = base::TimeTicks::Now();
    last_deactivation_close_target_ = target_;
  }
  bubble_widget_observation_.Reset();
  if (extension_popup_ && widget == extension_popup_->GetWidget()) {
    extension_popup_ = nullptr;
  }
}

void AgentFlyoutBubbleController::OnWidgetVisibilityChanged(
    views::Widget* widget,
    bool visible) {
  if (visible && is_showing_for_notification()) {
    RestartNotificationDismissTimer();
  }
}

void AgentFlyoutBubbleController::BeforeBubbleWidgetShowed(
    views::Widget* widget) {
  if (!bubble_widget_observation_.IsObservingSource(widget)) {
    bubble_widget_observation_.Observe(widget);
  }
  // This runs before the bubble shows, including when the bubble manager
  // shows cached contents synchronously, so a hover or notification never
  // activates the flyout.
  switch (show_mode_) {
    case ShowMode::kPersistent:
      return;
    case ShowMode::kHover:
      widget->widget_delegate()->SetCanActivate(false);
      return;
    case ShowMode::kNotification:
      widget->widget_delegate()->SetCanActivate(false);
      widget->widget_delegate()
          ->AsBubbleDialogDelegate()
          ->set_close_on_deactivate(false);
      return;
  }
}

base::OneShotTimer*
AgentFlyoutBubbleController::GetNotificationDismissTimerForTesting() {
  return &notification_dismiss_timer_;
}

bool AgentFlyoutBubbleController::ShowFlyoutContent(
    views::BubbleAnchor anchor) {
  if (target_->extension_id) {
    Profile* profile = browser_->GetProfile();
    if (const AgentService* service =
            AgentServiceFactory::GetForProfile(profile)) {
      if (const Agent* agent = service->GetAgent(*target_->extension_id)) {
        if (agent->flyout_disabled) {
          return false;
        }
        if (agent->flyout_url.is_valid()) {
          const extensions::Extension* extension =
              extensions::ExtensionRegistry::Get(profile)
                  ->enabled_extensions()
                  .GetByID(*target_->extension_id);
          if (extension &&
              ShowExtensionPopupForUrl(anchor, *extension, agent->flyout_url)) {
            return true;
          }
        }
      }
    }
  }
  switch (prefs::GetFlyoutContent(browser_->GetProfile()->GetPrefs())) {
    case prefs::FlyoutContent::kAgent:
      if (ShowExtensionPopup(anchor)) {
        return true;
      }
      break;
    case prefs::FlyoutContent::kChrome:
      break;
  }
  if (views::View* view_anchor = anchor.GetIfView()) {
    return bubble_manager_->ShowBubble(view_anchor, arrow_);
  }
  return bubble_manager_->ShowBubble(anchor.GetIfElement(), arrow_);
}

bool AgentFlyoutBubbleController::ShowExtensionPopup(
    views::BubbleAnchor anchor) {
  // The all-agents flyout has no single agent, so it always shows the WebUI.
  if (!target_->extension_id) {
    return false;
  }
  Profile* profile = browser_->GetProfile();
  const extensions::Extension* extension =
      extensions::ExtensionRegistry::Get(profile)->enabled_extensions().GetByID(
          *target_->extension_id);
  if (!extension) {
    return false;
  }
  extensions::ExtensionAction* action =
      extensions::ExtensionActionManager::Get(profile)->GetExtensionAction(
          *extension);
  if (!action) {
    return false;
  }
  tabs::TabInterface* tab = browser_->GetActiveTabInterface();
  const int tab_id =
      tab ? sessions::SessionTabHelper::IdForTab(tab->GetContents()).id()
          : extensions::ExtensionAction::kDefaultTabId;
  if (!action->GetIsVisible(tab_id) || !action->HasPopup(tab_id)) {
    return false;
  }
  return ShowExtensionPopupForUrl(anchor, *extension,
                                  action->GetPopupUrl(tab_id));
}

bool AgentFlyoutBubbleController::ShowExtensionPopupForUrl(
    views::BubbleAnchor anchor,
    const extensions::Extension& extension,
    const GURL& popup_url) {
  if (!popup_url.is_valid() ||
      !popup_url.SchemeIs(extensions::kExtensionScheme) ||
      url::Origin::Create(popup_url) != extension.origin()) {
    return false;
  }
  std::unique_ptr<extensions::ExtensionViewHost> host =
      extensions::ExtensionViewHostFactory::CreatePopupHost(
          extension, popup_url, browser_);
  if (!host) {
    return false;
  }
  // TODO(crbug.com/593046030): Coordinate with the extensions toolbar, which
  // doesn't know about this popup and can show another one for the agent.
  extension_popup_ = &ExtensionPopup::ShowPopup(
      browser_, std::move(host), anchor, arrow_, PopupShowAction::kShow,
      ShowPopupCallback(),
      /*activate=*/show_mode_ == ShowMode::kPersistent);
  bubble_widget_observation_.Observe(extension_popup_->GetWidget());
  return true;
}

void AgentFlyoutBubbleController::CloseFlyoutContent() {
  // On Mac the popup can close after this returns, so stop tracking it now to
  // let a new flyout show in the meantime.
  if (ExtensionPopup* popup = std::exchange(extension_popup_, nullptr)) {
    if (bubble_widget_observation_.IsObservingSource(popup->GetWidget())) {
      bubble_widget_observation_.Reset();
    }
    popup->CloseDeferredIfNecessary();
  }
  if (bubble_manager_) {
    bubble_manager_->CloseBubble();
  }
}

void AgentFlyoutBubbleController::FinishClosing() {
  if (views::Widget* widget = GetBubbleWidget(); widget && widget->IsClosed()) {
    widget->CloseNow();
  }
}

views::Widget* AgentFlyoutBubbleController::GetBubbleWidget() const {
  if (extension_popup_) {
    return extension_popup_->GetWidget();
  }
  return bubble_manager_ ? bubble_manager_->GetBubbleWidget() : nullptr;
}

bool AgentFlyoutBubbleController::IsInHoverArea(
    const gfx::Point& screen_point) const {
  const views::View* anchor = hover_anchor_.view();
  if (anchor && anchor->GetBoundsInScreen().Contains(screen_point)) {
    return true;
  }
  if (const ui::TrackedElement* element = hover_anchor_element_.get();
      element && element->GetScreenBounds().Contains(screen_point)) {
    return true;
  }
  return IsInFlyout(screen_point);
}

void AgentFlyoutBubbleController::StopWatchingHover() {
  mouse_watcher_.reset();
  hover_anchor_.SetView(nullptr);
  hover_anchor_element_ = nullptr;
}

}  // namespace agents
