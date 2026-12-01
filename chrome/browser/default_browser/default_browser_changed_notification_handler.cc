// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/default_browser/default_browser_changed_notification_handler.h"

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/notreached.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/default_browser/default_browser_controller.h"
#include "chrome/browser/default_browser/default_browser_manager.h"
#include "chrome/browser/notifications/notification_display_service.h"
#include "chrome/browser/notifications/notification_display_service_factory.h"
#include "chrome/browser/notifications/notification_display_service_impl.h"

namespace default_browser {

namespace {

std::unique_ptr<DefaultBrowserController> CreateController() {
  DefaultBrowserManager* manager =
      DefaultBrowserManager::From(g_browser_process);
  // Null at shutdown: the manager is destroyed before profile services, and
  // this handler belongs to one.
  if (!manager) {
    return nullptr;
  }
  return manager->CreateControllerFor(
      DefaultBrowserEntrypointType::kChangeDetectedNotification);
}

}  // namespace

DefaultBrowserChangedNotificationHandler::
    DefaultBrowserChangedNotificationHandler() = default;

DefaultBrowserChangedNotificationHandler::
    ~DefaultBrowserChangedNotificationHandler() = default;

// static
bool DefaultBrowserChangedNotificationHandler::CloseNotification(
    Profile* profile) {
  auto* display_service =
      NotificationDisplayServiceImpl::GetForProfile(profile);
  if (!display_service) {
    return false;
  }
  auto* handler = static_cast<DefaultBrowserChangedNotificationHandler*>(
      display_service->GetNotificationHandler(
          NotificationHandler::Type::DEFAULT_BROWSER_CHANGED));
  if (!handler) {
    return false;
  }
  // Clear `showing_` before calling `Close()`, as the message-center fallback
  // dispatches `OnClose()` synchronously inside `Close()`.
  if (!std::exchange(handler->showing_, false)) {
    return false;
  }
  if (std::unique_ptr<DefaultBrowserController> controller =
          CreateController()) {
    controller->OnClosedOnDefaultRestored();
  }
  display_service->Close(NotificationHandler::Type::DEFAULT_BROWSER_CHANGED,
                         DefaultBrowserManager::kNotificationId);
  return true;
}

void DefaultBrowserChangedNotificationHandler::OnShow(
    Profile* profile,
    const std::string& notification_id) {
  if (notification_id != DefaultBrowserManager::kNotificationId) {
    return;
  }

  showing_ = true;
  if (std::unique_ptr<DefaultBrowserController> controller =
          CreateController()) {
    controller->OnShown();
  }
}

void DefaultBrowserChangedNotificationHandler::OnClose(
    Profile* profile,
    const GURL& origin,
    const std::string& notification_id,
    bool by_user,
    base::OnceClosure completed_closure) {
  base::ScopedClosureRunner completion_runner(std::move(completed_closure));

  if (notification_id != DefaultBrowserManager::kNotificationId) {
    return;
  }

  if (!std::exchange(showing_, false)) {
    return;
  }

  if (std::unique_ptr<DefaultBrowserController> controller =
          CreateController()) {
    // If the notification closes without a click action (e.g. user-initiated
    // close or system timeout), record the outcome as ignored or dismissed.
    if (by_user) {
      controller->OnDismissed();
    } else {
      controller->OnIgnored();
    }
  }
}

void DefaultBrowserChangedNotificationHandler::OnClick(
    Profile* profile,
    const GURL& origin,
    const std::string& notification_id,
    const std::optional<int>& action_index,
    const std::optional<std::u16string>& reply,
    base::OnceClosure completed_closure) {
  base::ScopedClosureRunner completion_runner(std::move(completed_closure));

  if (notification_id != DefaultBrowserManager::kNotificationId) {
    return;
  }

  if (!std::exchange(showing_, false)) {
    return;
  }

  if (std::unique_ptr<DefaultBrowserController> controller =
          CreateController()) {
    if (!action_index.has_value() || action_index.value() == 0) {
      auto* controller_ptr = controller.get();
      controller_ptr->OnAccepted(
          base::DoNothingWithBoundArgs(std::move(controller)));
    } else if (action_index.value() == 1) {
      controller->OnDismissed();
    } else {
      NOTREACHED();
    }
  }

  NotificationDisplayServiceFactory::GetForProfile(profile)->Close(
      NotificationHandler::Type::DEFAULT_BROWSER_CHANGED, notification_id);
}

}  // namespace default_browser
