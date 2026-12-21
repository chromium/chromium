// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/web_applications/isolated_web_apps/update/isolated_web_app_update_apply_waiter.h"

#include <optional>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/numerics/safe_conversions.h"
#include "base/values.h"
#include "chrome/browser/profiles/keep_alive/profile_keep_alive_types.h"
#include "chrome/browser/profiles/keep_alive/scoped_profile_keep_alive.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/web_applications/isolated_web_apps/isolated_web_app_url_info.h"
#include "chrome/browser/web_applications/web_app_provider.h"
#include "chrome/browser/web_applications/web_app_ui_manager.h"
#include "components/keep_alive_registry/keep_alive_types.h"
#include "components/keep_alive_registry/scoped_keep_alive.h"
#include "components/webapps/common/web_app_id.h"

namespace web_app {

IsolatedWebAppUpdateApplyWaiter::IsolatedWebAppUpdateApplyWaiter(
    IsolatedWebAppUrlInfo url_info,
    WebAppProvider& provider)
    : url_info_(std::move(url_info)),
      provider_(provider),
      windows_closed_waiter_(provider, url_info_.app_id()) {}

IsolatedWebAppUpdateApplyWaiter::~IsolatedWebAppUpdateApplyWaiter() = default;

void IsolatedWebAppUpdateApplyWaiter::Wait(Profile* profile,
                                           Callback callback) {
  CHECK(callback_.is_null());
  callback_ = std::move(callback);
  keep_alive_ = std::make_unique<ScopedKeepAlive>(
      KeepAliveOrigin::ISOLATED_WEB_APP_UPDATE,
      KeepAliveRestartOption::DISABLED);
  // Off the record profiles cannot have `ScopedProfileKeepAlive`s.
  profile_keep_alive_ =
      profile->IsOffTheRecord()
          ? nullptr
          : std::make_unique<ScopedProfileKeepAlive>(
                profile, ProfileKeepAliveOrigin::kIsolatedWebAppUpdate);

  // If we do not need to wait, then synchronously signal so that an update
  // apply task can immediately be scheduled before another update discovery
  // task is run. Sub-app windows would keep running code from the old bundle
  // after the update, so wait for them too.
  windows_closed_waiter_.Wait(
      // Do _not_ bind the keep alives to this callback - we want the
      // lifetimes of the keep alives to be tied to `this`, and not
      // `ui_manager` (which may keep the callback around for longer).
      base::BindOnce(&IsolatedWebAppUpdateApplyWaiter::Signal,
                     weak_factory_.GetWeakPtr()));
}

base::Value IsolatedWebAppUpdateApplyWaiter::AsDebugValue() const {
  const std::optional<webapps::AppId>& awaited_app_id =
      windows_closed_waiter_.awaited_app_id();
  return base::Value(base::DictValue()
                         .Set("app_id", url_info_.app_id())
                         .Set("bundle_id", url_info_.web_bundle_id().id())
                         .Set("signalled", callback_.is_null())
                         .Set("num_app_windows",
                              base::saturated_cast<int>(
                                  provider_->ui_manager().GetNumWindowsForApp(
                                      url_info_.app_id())))
                         .Set("awaited_app_id", awaited_app_id.value_or("")));
}

void IsolatedWebAppUpdateApplyWaiter::Signal() {
  std::move(callback_).Run(std::move(keep_alive_),
                           std::move(profile_keep_alive_));
}

}  // namespace web_app
