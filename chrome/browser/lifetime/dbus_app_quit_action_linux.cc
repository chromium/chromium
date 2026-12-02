// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/lifetime/dbus_app_quit_action_linux.h"

#include <dbus/dbus.h>

#include <map>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/logging.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/sequence_checker.h"
#include "base/task/sequenced_task_runner.h"
#include "base/thread_annotations.h"
#include "chrome/browser/lifetime/application_lifetime.h"
#include "components/dbus/properties/success_barrier_callback.h"
#include "components/dbus/thread_linux/dbus_thread_linux.h"
#include "components/dbus/utils/export_method.h"
#include "components/dbus/utils/types.h"
#include "components/dbus/utils/variant.h"
#include "dbus/bus.h"
#include "dbus/exported_object.h"
#include "dbus/object_path.h"

BASE_FEATURE(kDbusAppQuitAction, base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

constexpr char kInterface[] = "org.gtk.Actions";
constexpr char kQuitAction[] = "quit";

// Replies with the "a{s(bgav)}" description of the "quit" action: enabled, no
// parameter and no state. GDBusActionGroup only calls DescribeAll and Activate
// for stateless actions.
dbus_utils::ExportMethodResultSig<"a{s(bgav)}"> DescribeAll() {
  std::map<std::string, std::tuple<bool, dbus_utils::Signature,
                                   std::vector<dbus_utils::Variant>>>
      actions;
  actions.emplace(kQuitAction,
                  std::make_tuple(true, dbus_utils::Signature(""),
                                  std::vector<dbus_utils::Variant>{}));
  return std::make_tuple(std::move(actions));
}

dbus_utils::ExportMethodResult<> Activate(
    const base::RepeatingClosure& quit_callback,
    std::string action_name,
    std::vector<dbus_utils::Variant> parameter,
    std::map<std::string, dbus_utils::Variant> platform_data) {
  if (action_name != kQuitAction || !parameter.empty()) {
    return base::unexpected(dbus_utils::ExportMethodError{
        DBUS_ERROR_INVALID_ARGS, "Unknown action or unexpected parameter"});
  }
  // Quit after replying, outside of the D-Bus method handler.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                           quit_callback);
  return std::make_tuple();
}

enum class ExportState { kNotStarted, kExporting, kDone };

// State of the one-time export.
struct SharedExport {
  SEQUENCE_CHECKER(sequence_checker);
  ExportState export_state GUARDED_BY_CONTEXT(sequence_checker) =
      ExportState::kNotStarted;
  // Empty if exporting failed.
  std::string unique_bus_name GUARDED_BY_CONTEXT(sequence_checker);
  std::vector<DbusAppQuitActionExportedCallback> callbacks
      GUARDED_BY_CONTEXT(sequence_checker);
};

SharedExport& GetSharedExport() {
  static base::NoDestructor<SharedExport> shared_export;
  return *shared_export;
}

void OnSharedExportDone(scoped_refptr<dbus::Bus> bus, bool success) {
  SharedExport& shared_export = GetSharedExport();
  DCHECK_CALLED_ON_VALID_SEQUENCE(shared_export.sequence_checker);
  shared_export.export_state = ExportState::kDone;
  shared_export.unique_bus_name = success ? bus->GetConnectionName() : "";
  if (shared_export.unique_bus_name.empty()) {
    LOG(ERROR) << "Failed to export " << kInterface;
  }
  std::vector<DbusAppQuitActionExportedCallback> callbacks =
      std::move(shared_export.callbacks);
  shared_export.callbacks.clear();
  for (auto& callback : callbacks) {
    std::move(callback).Run(shared_export.unique_bus_name);
  }
}

}  // namespace

void ExportDbusAppQuitAction(DbusAppQuitActionExportedCallback on_exported,
                             scoped_refptr<dbus::Bus> bus,
                             base::RepeatingClosure quit_callback) {
  if (!base::FeatureList::IsEnabled(kDbusAppQuitAction)) {
    if (on_exported) {
      std::move(on_exported).Run(std::string());
    }
    return;
  }

  SharedExport& shared_export = GetSharedExport();
  DCHECK_CALLED_ON_VALID_SEQUENCE(shared_export.sequence_checker);
  if (shared_export.export_state == ExportState::kDone) {
    if (on_exported) {
      std::move(on_exported).Run(shared_export.unique_bus_name);
    }
    return;
  }
  if (on_exported) {
    shared_export.callbacks.push_back(std::move(on_exported));
  }
  if (shared_export.export_state == ExportState::kExporting) {
    return;
  }
  shared_export.export_state = ExportState::kExporting;
  if (!bus) {
    bus = dbus_thread_linux::GetSharedSessionBus();
  }
  if (!quit_callback) {
    quit_callback = base::BindRepeating(&chrome::AttemptUserExit);
  }
  dbus::ExportedObject* exported_object =
      bus->GetExportedObject(dbus::ObjectPath(kDbusAppQuitActionObjectPath));
  auto on_method_exported =
      base::IgnoreArgs<const std::string&, const std::string&>(
          SuccessBarrierCallback(2, base::BindOnce(&OnSharedExportDone, bus)));
  dbus_utils::ExportMethod<"", "a{s(bgav)}">(
      exported_object, kInterface, "DescribeAll",
      base::BindRepeating(&DescribeAll), on_method_exported);
  dbus_utils::ExportMethod<"sava{sv}", "">(
      exported_object, kInterface, "Activate",
      base::BindRepeating(&Activate, std::move(quit_callback)),
      on_method_exported);
}

void ResetDbusAppQuitActionForTesting() {
  SharedExport& shared_export = GetSharedExport();
  DCHECK_CALLED_ON_VALID_SEQUENCE(shared_export.sequence_checker);
  shared_export.export_state = ExportState::kNotStarted;
  shared_export.unique_bus_name.clear();
  shared_export.callbacks.clear();
  DETACH_FROM_SEQUENCE(shared_export.sequence_checker);
}
