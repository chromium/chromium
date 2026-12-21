// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_WEB_APPLICATIONS_ISOLATED_WEB_APPS_UPDATE_IWA_WINDOWS_CLOSED_WAITER_H_
#define CHROME_BROWSER_WEB_APPLICATIONS_ISOLATED_WEB_APPS_UPDATE_IWA_WINDOWS_CLOSED_WAITER_H_

#include <optional>

#include "base/containers/flat_set.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "components/webapps/common/web_app_id.h"

namespace base {
class DictValue;
}  // namespace base

namespace web_app {

class AppLock;
class WebAppProvider;
class WebAppRegistrar;
class WebAppUiManager;

// Closes all windows of the IWA `iwa_id` and of its sub-apps, including ones
// being uninstalled.
void CloseIwaAndSubAppWindows(const webapps::AppId& iwa_id,
                              const WebAppRegistrar& registrar,
                              WebAppUiManager& ui_manager);

// Waits until no window of an IWA or of any of its sub-apps is open. Sub-apps
// share the IWA's origin and bundle, so their windows run the IWA's code.
class IwaWindowsClosedWaiter {
 public:
  // `provider` must outlive this object.
  IwaWindowsClosedWaiter(WebAppProvider& provider, webapps::AppId iwa_id);
  ~IwaWindowsClosedWaiter();

  IwaWindowsClosedWaiter(const IwaWindowsClosedWaiter&) = delete;
  IwaWindowsClosedWaiter& operator=(const IwaWindowsClosedWaiter&) = delete;

  // Runs `callback` once no window is open, synchronously if none is open now.
  // The first check reads the registrar directly so the caller can queue its
  // work before other commands run. This is safe: the registrar only changes
  // on the UI thread, the check does not yield or run callbacks while it scans
  // the registrar, and the scan includes sub-apps being uninstalled. Checks
  // after windows close run under an `AppLock` for the IWA and its known
  // sub-apps.
  void Wait(base::OnceClosure callback);

  // The app whose windows are being waited on, if any. For debugging.
  const std::optional<webapps::AppId>& awaited_app_id() const {
    return awaited_app_id_;
  }

 private:
  // Starts waiting for the next app with open windows. Returns false if no
  // window is open.
  bool WaitForNextOpenWindow(const WebAppRegistrar& registrar,
                             WebAppUiManager& ui_manager);
  void OnAppWindowsClosed();
  void OnLockAcquired(AppLock& lock, base::DictValue& debug_value);

  const raw_ref<WebAppProvider> provider_;
  const webapps::AppId iwa_id_;
  // Sub-apps seen so far. They stay here after uninstall starts, because
  // their windows close asynchronously.
  base::flat_set<webapps::AppId> sub_app_ids_;
  std::optional<webapps::AppId> awaited_app_id_;
  base::OnceClosure callback_;

  base::WeakPtrFactory<IwaWindowsClosedWaiter> weak_factory_{this};
};

}  // namespace web_app

#endif  // CHROME_BROWSER_WEB_APPLICATIONS_ISOLATED_WEB_APPS_UPDATE_IWA_WINDOWS_CLOSED_WAITER_H_
