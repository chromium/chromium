// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BADGING_BADGE_MANAGER_DELEGATE_LINUX_H_
#define CHROME_BROWSER_BADGING_BADGE_MANAGER_DELEGATE_LINUX_H_

#include <stdint.h>

#include <map>
#include <optional>
#include <set>
#include <string>

#include "base/feature_list.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "chrome/browser/badging/badge_manager.h"
#include "chrome/browser/badging/badge_manager_delegate.h"
#include "components/webapps/common/web_app_id.h"
#include "dbus/object_path.h"

class Profile;

namespace dbus {
class Bus;
class ExportedObject;
}  // namespace dbus

namespace badging {

// Kill switch for `BadgeManagerDelegateLinux`.
BASE_DECLARE_FEATURE(kLinuxWebAppBadging);

// Linux implementation of BadgeManagerDelegate using the
// com.canonical.Unity.LauncherEntry D-Bus interface.
class BadgeManagerDelegateLinux : public BadgeManagerDelegate {
 public:
  BadgeManagerDelegateLinux(Profile* profile, BadgeManager* badge_manager);
  BadgeManagerDelegateLinux(Profile* profile,
                            BadgeManager* badge_manager,
                            scoped_refptr<dbus::Bus> bus);

  BadgeManagerDelegateLinux(const BadgeManagerDelegateLinux&) = delete;
  BadgeManagerDelegateLinux& operator=(const BadgeManagerDelegateLinux&) =
      delete;

  ~BadgeManagerDelegateLinux() override;

  // BadgeManagerDelegate:
  void OnAppBadgeUpdated(const webapps::AppId& app_id) override;

 private:
  enum class BusState {
    kNotConnected,
    kConnecting,
    kConnected,
    kFailed,
  };

  // Properties sent in a LauncherEntry Update signal.
  struct LauncherState {
    static LauncherState FromBadge(
        const std::optional<BadgeManager::BadgeValue>& badge);
    bool IsActive() const;
    bool operator==(const LauncherState&) const = default;

    int64_t count = 0;
    bool count_visible = false;
    bool urgent = false;
  };

  struct ActiveBadge {
    std::string app_uri;
    LauncherState state;
  };

  std::string GetAppUri(const webapps::AppId& app_id);
  void OnBusConnected(bool connected);
  void SendBadgeUpdate(const webapps::AppId& app_id);
  void EmitUpdateSignal(const std::string& app_uri, const LauncherState& state);

  SEQUENCE_CHECKER(sequence_checker_);

  const dbus::ObjectPath object_path_;
  scoped_refptr<dbus::Bus> bus_ GUARDED_BY_CONTEXT(sequence_checker_);
  scoped_refptr<dbus::ExportedObject> exported_object_
      GUARDED_BY_CONTEXT(sequence_checker_);
  BusState bus_state_ GUARDED_BY_CONTEXT(sequence_checker_) =
      BusState::kNotConnected;

  // Apps whose badge changed before the D-Bus session bus finished connecting.
  std::set<webapps::AppId> pending_apps_ GUARDED_BY_CONTEXT(sequence_checker_);

  // Apps with an active badge or urgent state, with the last state sent, so
  // duplicate updates are skipped and badges can be cleared on destruction
  // without reading BadgeManager state.
  std::map<webapps::AppId, ActiveBadge> active_badges_
      GUARDED_BY_CONTEXT(sequence_checker_);

  base::WeakPtrFactory<BadgeManagerDelegateLinux> weak_factory_{this};
};

}  // namespace badging

#endif  // CHROME_BROWSER_BADGING_BADGE_MANAGER_DELEGATE_LINUX_H_
