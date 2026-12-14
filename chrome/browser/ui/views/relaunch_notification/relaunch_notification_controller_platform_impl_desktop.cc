// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/relaunch_notification/relaunch_notification_controller_platform_impl_desktop.h"

#include "base/check.h"
#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/views/relaunch_notification/relaunch_recommended_bubble_view.h"
#include "chrome/browser/ui/views/relaunch_notification/relaunch_required_dialog_view.h"
#include "ui/views/widget/widget.h"

namespace {

// Returns the last active tabbed browser.
BrowserWindowInterface* FindLastActiveTabbedBrowser() {
  BrowserWindowInterface* last_active_browser = nullptr;
  ForEachCurrentAndNewBrowserWindowInterfaceOrderedByActivation(
      [&](BrowserWindowInterface* current_browser) {
        if (current_browser->GetType() == BrowserWindowInterface::TYPE_NORMAL) {
          last_active_browser = current_browser;
          return false;  // stop iterating
        }
        return true;  // continue iterating
      });
  return last_active_browser;
}

}  // namespace

RelaunchNotificationControllerPlatformImpl::
    RelaunchNotificationControllerPlatformImpl() = default;

RelaunchNotificationControllerPlatformImpl::
    ~RelaunchNotificationControllerPlatformImpl() {
  CHECK(!widget_, base::NotFatalUntil::M162);
  CHECK(!WidgetObserver::IsInObserverList());
}

void RelaunchNotificationControllerPlatformImpl::NotifyRelaunchRecommended(
    base::Time detection_time,
    bool /*past_deadline*/) {
  // Nothing to do if the bubble is visible.
  if (widget_) {
    return;
  }

  // Show the bubble in the most recently active browser.
  BrowserWindowInterface* browser = FindLastActiveTabbedBrowser();
  if (!browser) {
    return;
  }

  widget_ = RelaunchRecommendedBubbleView::ShowBubble(
      browser, detection_time,
      base::BindRepeating(&chrome::AttemptRelaunch,
                          chrome::RestartReason::kAdminPrompt));

  // Monitor the widget so that |widget_| can be cleared on close.
  widget_->AddObserver(this);
}

void RelaunchNotificationControllerPlatformImpl::NotifyRelaunchRequired(
    base::Time deadline,
    bool is_notification_style_ap_required,
    base::OnceCallback<base::Time()> on_visible) {
  // Nothing to do if the dialog is visible.
  if (widget_) {
    return;
  }

  // Show the dialog in the active tabbed browser window.
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->GetActiveBrowser();
  if (browser && browser->GetType() == BrowserWindowInterface::TYPE_NORMAL) {
    CHECK(!on_visible_, base::NotFatalUntil::M162);
    ShowRequiredNotification(browser, deadline,
                             is_notification_style_ap_required);
    return;
  }

  // If the instance is not already waiting for one to become active from a
  // previous call, start observing now.
  if (!on_visible_) {
    browser_collection_observation_.Observe(
        GlobalBrowserCollection::GetInstance());
  }

  is_notification_style_ap_required_ = is_notification_style_ap_required;
  // Hold on to the callback until an active tabbed browser is found.
  on_visible_ = std::move(on_visible);

  last_relaunch_deadline_ = deadline;
}

void RelaunchNotificationControllerPlatformImpl::CloseRelaunchNotification() {
  if (widget_) {
    widget_->RemoveObserver(this);
    widget_->Close();
    widget_ = nullptr;
  }
  if (on_visible_) {
    browser_collection_observation_.Reset();
    on_visible_.Reset();
    last_relaunch_deadline_ = base::Time();
  }
  has_shown_ = false;
}

void RelaunchNotificationControllerPlatformImpl::SetDeadline(
    base::Time deadline) {
  // Nothing to do if the dialog hasn't been shown yet (because no tabbed
  // browser has become active) or if the user has seen and dismissed the
  // dialog.
  if (widget_) {
    // The widget_ should always have a view; see https://crbug.com/324564051.
    CHECK_DEREF(RelaunchRequiredDialogView::FromWidget(widget_))
        .SetDeadline(deadline);
  }

  // Hold on to the new deadline if the instance is waiting for a Browser to
  // become active.
  if (on_visible_) {
    last_relaunch_deadline_ = deadline;
  }
}

bool RelaunchNotificationControllerPlatformImpl::IsRequiredNotificationShown()
    const {
  return widget_ != nullptr;
}

void RelaunchNotificationControllerPlatformImpl::OnWidgetDestroying(
    views::Widget* widget) {
  // TODO(crbug.com/591375349): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK_EQ(widget, widget_);
  widget->RemoveObserver(this);
  widget_ = nullptr;
}

void RelaunchNotificationControllerPlatformImpl::OnBrowserActivated(
    BrowserWindowInterface* browser) {
  // Ignore non-tabbed browsers.
  if (browser->GetType() != BrowserWindowInterface::TYPE_NORMAL) {
    return;
  }

  browser_collection_observation_.Reset();

  base::Time new_deadline =
      has_shown_ ? last_relaunch_deadline_ : std::move(on_visible_).Run();
  CHECK(!new_deadline.is_null(), base::NotFatalUntil::M162);

  on_visible_.Reset();
  last_relaunch_deadline_ = base::Time();
  bool ap_style = is_notification_style_ap_required_;
  is_notification_style_ap_required_ = false;
  ShowRequiredNotification(browser, new_deadline, ap_style);
}

void RelaunchNotificationControllerPlatformImpl::ShowRequiredNotification(
    BrowserWindowInterface* browser,
    base::Time deadline,
    bool is_notification_style_ap_required) {
  widget_ = RelaunchRequiredDialogView::Show(
      browser, deadline, is_notification_style_ap_required,
      base::BindRepeating(
          &chrome::AttemptRelaunch,
          is_notification_style_ap_required
              ? chrome::RestartReason::kAdvancedProtectionRequired
              : chrome::RestartReason::kAdminPrompt));
  has_shown_ = true;

  // Monitor the widget so that |widget_| can be cleared on close/destruction.
  widget_->AddObserver(this);
}
