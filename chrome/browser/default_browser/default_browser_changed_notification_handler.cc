// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/default_browser/default_browser_changed_notification_handler.h"

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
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

  // `action_index` comes from OS notification activation arguments and may be
  // out of range. Ignore unexpected indices without consuming `showing_`.
  if (action_index.has_value() && *action_index != 0 && *action_index != 1) {
    return;
  }

  if (!std::exchange(showing_, false)) {
    return;
  }

  if (std::unique_ptr<DefaultBrowserController> controller =
          CreateController()) {
    if (!action_index.has_value() || *action_index == 0) {
      controller->OnAccepted(base::DoNothing());
    } else {
      controller->OnDismissed();
    }
  }

  if (NotificationDisplayService* display_service =
          profile ? NotificationDisplayServiceFactory::GetForProfile(profile)
                  : nullptr) {
    display_service->Close(NotificationHandler::Type::DEFAULT_BROWSER_CHANGED,
                           notification_id);
  }
}

}  // namespace default_browser
