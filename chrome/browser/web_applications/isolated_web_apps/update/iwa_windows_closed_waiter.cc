// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/isolated_web_apps/update/iwa_windows_closed_waiter.h"

#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/values.h"
#include "chrome/browser/web_applications/locks/app_lock.h"
#include "chrome/browser/web_applications/web_app.h"
#include "chrome/browser/web_applications/web_app_command_scheduler.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_registrar.h"
#include "chrome/browser/web_applications/web_app_ui_manager.h"
#include "components/webapps/common/web_app_id.h"

namespace web_app {

void CloseIwaAndSubAppWindows(const webapps::AppId& iwa_id,
                              const WebAppRegistrar& registrar,
                              WebAppUiManager& ui_manager) {
  // Collect ids first: closing a window can run callbacks that change the
  // registrar, which must not happen while iterating over it.
  std::vector<webapps::AppId> app_ids = {iwa_id};
  for (const WebApp& app : registrar.GetAppsIncludingStubs()) {
    if (app.parent_app_id() == iwa_id) {
      app_ids.push_back(app.app_id());
    }
  }
  for (const webapps::AppId& app_id : app_ids) {
    ui_manager.CloseAppWindows(app_id);
  }
}

IwaWindowsClosedWaiter::IwaWindowsClosedWaiter(WebAppProvider& provider,
                                               webapps::AppId iwa_id)
    : provider_(provider), iwa_id_(std::move(iwa_id)) {}

IwaWindowsClosedWaiter::~IwaWindowsClosedWaiter() = default;

void IwaWindowsClosedWaiter::Wait(base::OnceClosure callback) {
  CHECK(callback_.is_null());
  callback_ = std::move(callback);
  if (!WaitForNextOpenWindow(provider_->registrar_unsafe(),
                             provider_->ui_manager())) {
    std::move(callback_).Run();
  }
}

bool IwaWindowsClosedWaiter::WaitForNextOpenWindow(
    const WebAppRegistrar& registrar,
    WebAppUiManager& ui_manager) {
  // Includes sub-apps that are being uninstalled. Known gap: a sub-app whose
  // record was deleted before `Wait()` started, or between two checks, is
  // never seen, so its window is not awaited while it closes. Uninstall
  // force-closes that window.
  for (const WebApp& app : registrar.GetAppsIncludingStubs()) {
    if (app.parent_app_id() == iwa_id_) {
      sub_app_ids_.insert(app.app_id());
    }
  }

  const webapps::AppId* open_app_id = nullptr;
  if (ui_manager.GetNumWindowsForApp(iwa_id_) > 0) {
    open_app_id = &iwa_id_;
  } else {
    for (const webapps::AppId& sub_app_id : sub_app_ids_) {
      if (ui_manager.GetNumWindowsForApp(sub_app_id) > 0) {
        open_app_id = &sub_app_id;
        break;
      }
    }
  }
  if (!open_app_id) {
    awaited_app_id_.reset();
    return false;
  }
  awaited_app_id_ = *open_app_id;

  // Wait for this app's windows, then check again: other windows of the IWA
  // or its sub-apps may still be open or may have opened in the meantime.
  ui_manager.NotifyOnAllAppWindowsClosed(
      *open_app_id, base::BindOnce(&IwaWindowsClosedWaiter::OnAppWindowsClosed,
                                   weak_factory_.GetWeakPtr()));
  return true;
}

void IwaWindowsClosedWaiter::OnAppWindowsClosed() {
  // New sub-app installs lock only their own id, so they are not serialized
  // with this check. An install that is already queued keeps running after the
  // window that started it closes. If it commits before the check, the check
  // sees the new sub-app. If not, the sub-app has no window yet, because
  // installing a sub-app does not open one.
  base::flat_set<webapps::AppId> app_ids = sub_app_ids_;
  app_ids.insert(iwa_id_);
  provider_->scheduler().ScheduleCallback<AppLock>(
      "IwaWindowsClosedWaiter::OnAppWindowsClosed",
      AppLockDescription(std::move(app_ids)),
      base::BindOnce(&IwaWindowsClosedWaiter::OnLockAcquired,
                     weak_factory_.GetWeakPtr()),
      /*on_complete=*/base::DoNothing());
}

void IwaWindowsClosedWaiter::OnLockAcquired(AppLock& lock,
                                            base::DictValue& debug_value) {
  debug_value.Set("iwa_id", iwa_id_);
  if (!WaitForNextOpenWindow(lock.registrar(), lock.ui_manager())) {
    // May delete `this`.
    std::move(callback_).Run();
  }
}

}  // namespace web_app
