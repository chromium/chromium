// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/badging/badge_manager_delegate_linux.h"

#include <stdint.h>

#include <atomic>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/numerics/safe_conversions.h"
#include "base/sequence_checker.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/badging/badge_manager.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/shell_integration_linux.h"
#include "chrome/browser/web_applications/web_app_helpers.h"
#include "components/dbus/thread_linux/dbus_thread_linux.h"
#include "components/dbus/utils/variant.h"
#include "components/dbus/utils/write_value.h"
#include "components/webapps/common/web_app_id.h"
#include "dbus/bus.h"
#include "dbus/exported_object.h"
#include "dbus/message.h"
#include "dbus/object_path.h"

namespace badging {

BASE_FEATURE(kLinuxWebAppBadging, base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

dbus::ObjectPath MakeNextObjectPath() {
  static constexpr char kLauncherEntryPathPrefix[] =
      "/com/canonical/unity/launcherentry/chromium_";
  static std::atomic<uint64_t> next_id{1};
  return dbus::ObjectPath(base::StrCat(
      {kLauncherEntryPathPrefix,
       base::NumberToString(next_id.fetch_add(1, std::memory_order_relaxed))}));
}

bool ConnectBusOnDBusThread(scoped_refptr<dbus::Bus> bus) {
  if (bus->shutdown_completed()) {
    return false;
  }
  return bus->Connect() && bus->SetUpAsyncOperations();
}

}  // namespace

// static
BadgeManagerDelegateLinux::LauncherState
BadgeManagerDelegateLinux::LauncherState::FromBadge(
    const std::optional<BadgeManager::BadgeValue>& badge) {
  LauncherState state;
  if (badge.has_value()) {
    if (badge->has_value()) {
      if (**badge > 0) {
        // The Unity LauncherEntry protocol specifies int64 ("x"), but some
        // docks (such as KDE Plasma) store the count in a 32-bit int.
        state.count = int64_t{base::saturated_cast<int32_t>(**badge)};
        state.count_visible = true;
      }
    } else {
      state.urgent = true;
    }
  }
  return state;
}

bool BadgeManagerDelegateLinux::LauncherState::IsActive() const {
  return count_visible || urgent;
}

BadgeManagerDelegateLinux::BadgeManagerDelegateLinux(
    Profile* profile,
    BadgeManager* badge_manager)
    : BadgeManagerDelegateLinux(profile, badge_manager, nullptr) {}

BadgeManagerDelegateLinux::BadgeManagerDelegateLinux(
    Profile* profile,
    BadgeManager* badge_manager,
    scoped_refptr<dbus::Bus> bus)
    : BadgeManagerDelegate(profile, badge_manager),
      object_path_(MakeNextObjectPath()),
      bus_(std::move(bus)) {}

BadgeManagerDelegateLinux::~BadgeManagerDelegateLinux() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (bus_state_ == BusState::kConnected && exported_object_) {
    for (const auto& [app_id, active] : active_badges_) {
      EmitUpdateSignal(active.app_uri, LauncherState());
    }
  }
  if (exported_object_) {
    exported_object_.reset();
    bus_->UnregisterExportedObject(object_path_);
  }
}

void BadgeManagerDelegateLinux::OnAppBadgeUpdated(
    const webapps::AppId& app_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (bus_state_ == BusState::kFailed) {
    return;
  }
  if (bus_state_ == BusState::kConnected) {
    SendBadgeUpdate(app_id);
    return;
  }
  // Nothing has been sent yet, so an inactive badge needs no signal and no
  // D-Bus connection. Pending apps are re-read once connected.
  if (!LauncherState::FromBadge(badge_manager()->GetBadgeValue(app_id))
           .IsActive()) {
    return;
  }
  if (GetAppUri(app_id).empty()) {
    return;
  }

  pending_apps_.insert(app_id);
  if (bus_state_ == BusState::kConnecting) {
    return;
  }

  if (!bus_) {
    bus_ = dbus_thread_linux::GetSharedSessionBus();
  }
  base::SequencedTaskRunner* dbus_task_runner = bus_->GetDBusTaskRunner();
  if (!dbus_task_runner) {
    bus_state_ = BusState::kFailed;
    pending_apps_.clear();
    return;
  }

  exported_object_ = bus_->GetExportedObject(object_path_);
  if (!exported_object_) {
    bus_state_ = BusState::kFailed;
    pending_apps_.clear();
    return;
  }

  bus_state_ = BusState::kConnecting;
  if (!dbus_task_runner->PostTaskAndReplyWithResult(
          FROM_HERE, base::BindOnce(&ConnectBusOnDBusThread, bus_),
          base::BindOnce(&BadgeManagerDelegateLinux::OnBusConnected,
                         weak_factory_.GetWeakPtr()))) {
    OnBusConnected(false);
  }
}

std::string BadgeManagerDelegateLinux::GetAppUri(const webapps::AppId& app_id) {
  if (!profile()) {
    return std::string();
  }
  const base::FilePath profile_path = profile()->GetPath();
  const std::string_view stripped_app_id =
      base::RemovePrefix(app_id, web_app::kCrxAppPrefix).value_or(app_id);
  if (profile_path.empty() || stripped_app_id.empty()) {
    return std::string();
  }
  // TODO(crbug.com/383029260): Use the portal desktop ID when
  // `kWebAppsUseDynamicLauncherPortal` installs the app through the
  // DynamicLauncher portal.
  const std::string desktop_id =
      shell_integration_linux::GetXdgAppIdForWebApp(app_id, profile_path);
  std::string app_uri =
      base::StrCat({"application://", desktop_id, ".desktop"});
  // dbus::MessageWriter::AppendString() CHECKs for valid UTF-8.
  if (!base::IsStringUTF8(app_uri)) {
    return std::string();
  }
  return app_uri;
}

void BadgeManagerDelegateLinux::OnBusConnected(bool connected) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!connected) {
    bus_state_ = BusState::kFailed;
    pending_apps_.clear();
    if (exported_object_) {
      exported_object_.reset();
      bus_->UnregisterExportedObject(object_path_);
    }
    return;
  }

  bus_state_ = BusState::kConnected;
  std::set<webapps::AppId> pending_apps = std::move(pending_apps_);
  pending_apps_.clear();
  for (const webapps::AppId& app_id : pending_apps) {
    SendBadgeUpdate(app_id);
  }
}

void BadgeManagerDelegateLinux::SendBadgeUpdate(const webapps::AppId& app_id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  const LauncherState state =
      LauncherState::FromBadge(badge_manager()->GetBadgeValue(app_id));
  auto it = active_badges_.find(app_id);
  if (it != active_badges_.end()) {
    if (it->second.state == state) {
      return;
    }
    EmitUpdateSignal(it->second.app_uri, state);
    if (state.IsActive()) {
      it->second.state = state;
    } else {
      active_badges_.erase(it);
    }
    return;
  }
  if (!state.IsActive()) {
    return;
  }
  std::string app_uri = GetAppUri(app_id);
  if (app_uri.empty()) {
    return;
  }
  EmitUpdateSignal(app_uri, state);
  active_badges_.emplace(app_id, ActiveBadge{std::move(app_uri), state});
}

void BadgeManagerDelegateLinux::EmitUpdateSignal(const std::string& app_uri,
                                                 const LauncherState& state) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  static constexpr char kUnityLauncherEntryInterface[] =
      "com.canonical.Unity.LauncherEntry";
  static constexpr char kSignalUpdate[] = "Update";

  std::map<std::string, dbus_utils::Variant> properties;
  properties.emplace("count", dbus_utils::Variant::Wrap<"x">(state.count));
  properties.emplace("count-visible",
                     dbus_utils::Variant::Wrap<"b">(state.count_visible));
  properties.emplace("urgent", dbus_utils::Variant::Wrap<"b">(state.urgent));

  dbus::Signal signal(kUnityLauncherEntryInterface, kSignalUpdate);
  dbus::MessageWriter writer(&signal);
  dbus_utils::WriteValue(writer, app_uri);
  dbus_utils::WriteValue(writer, properties);
  exported_object_->SendSignal(&signal);
}

}  // namespace badging
