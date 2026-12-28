// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/dbus/xdg/systemd.h"

#include <unistd.h>

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/barrier_callback.h"
#include "base/containers/circular_deque.h"
#include "base/containers/extend.h"
#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/nix/xdg_util.h"
#include "base/process/process_iterator.h"
#include "base/sequence_checker.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/task/thread_pool.h"
#include "base/version_info/nix/version_extra_utils.h"
#include "build/branding_buildflags.h"
#include "components/dbus/utils/name_has_owner.h"
#include "components/dbus/utils/variant.h"
#include "components/dbus/utils/write_value.h"
#include "components/dbus/xdg/systemd_constants.h"
#include "dbus/bus.h"
#include "dbus/message.h"
#include "dbus/object_path.h"
#include "dbus/object_proxy.h"
#include "dbus/property.h"

namespace dbus_xdg {

// Systemd dictionaries use structs instead of dict entries for some reason.
template <typename T>
using Dict = std::vector<std::tuple<std::string, T>>;
using VarDict = Dict<dbus_utils::Variant>;
using InheritedProperty =
    std::optional<std::tuple<std::string, dbus_utils::Variant>>;

using internal::DedicatedSystemdUnitType;
using internal::SystemdUnitCallback;
using internal::SystemdUnitStatus;
using SystemdUnitCallbacks = std::vector<SystemdUnitCallback>;

namespace {

constexpr char kUnitNameFormat[] = "app-$1-$2.scope";

constexpr char kModeReplace[] = "replace";

// The number of times to scan for and migrate descendant processes that are
// still outside of the new scope.
constexpr int kMaxMigrationPasses = 3;

// Watches the object to become active and fires callbacks.
// The callbacks are fired whenever a response with the
// state being "active" or "failed" (or similar) comes.
//
// PS firing callbacks results in destroying this object. So any references
// to this become invalid.
class SystemdUnitActiveStateWatcher : public dbus::PropertySet {
 public:
  SystemdUnitActiveStateWatcher(scoped_refptr<dbus::Bus> bus,
                                dbus::ObjectProxy* object_proxy,
                                SystemdUnitCallback callback)
      : dbus::PropertySet(object_proxy,
                          kInterfaceSystemdUnit,
                          base::BindRepeating(
                              &SystemdUnitActiveStateWatcher::OnPropertyChanged,
                              base::Unretained(this))),
        bus_(bus),
        callback_(std::move(callback)) {
    RegisterProperty(kSystemdActiveStateProp, &active_state_);
    ConnectSignals();
    GetAll();
  }

  ~SystemdUnitActiveStateWatcher() override {
    bus_->RemoveObjectProxy(kServiceNameSystemd, object_proxy()->object_path(),
                            base::DoNothing());
  }

 private:
  void OnPropertyChanged(const std::string& property_name) {
    DCHECK(active_state_.is_valid());
    const std::string state_value = active_state_.value();
    if (!callback_ || state_value == "activating" ||
        state_value == "reloading") {
      // Ignore if callbacks have already been fired or continue waiting until
      // the state changes to something else.
      return;
    }

    // There are other states as failed, inactive, and deactivating. Treat all
    // of them as failed.
    std::move(callback_).Run(state_value == kSystemdStateActive
                                 ? SystemdUnitStatus::kUnitStarted
                                 : SystemdUnitStatus::kFailedToStart);
    MaybeDeleteSelf();
  }

  void OnGetAll(dbus::Response* response) override {
    dbus::PropertySet::OnGetAll(response);
    keep_alive_ = false;
    MaybeDeleteSelf();
  }

  void MaybeDeleteSelf() {
    if (!keep_alive_ && !callback_) {
      delete this;
    }
  }

  // Registered property that this listens updates to.
  dbus::Property<std::string> active_state_;

  // Control variable that helps to defer the destruction of |this| as deleting
  // self when the state changes to active during |OnGetAll| will result in a
  // segfault.
  bool keep_alive_ = true;

  scoped_refptr<dbus::Bus> bus_;
  SystemdUnitCallback callback_;
};

void OnGetPathResponse(scoped_refptr<dbus::Bus> bus,
                       SystemdUnitCallback callback,
                       dbus::Response* response) {
  dbus::MessageReader reader(response);
  dbus::ObjectPath obj_path;
  if (!response || !reader.PopObjectPath(&obj_path) || !obj_path.IsValid()) {
    // We didn't get a valid response. Treat this as failed service.
    std::move(callback).Run(SystemdUnitStatus::kFailedToStart);
    return;
  }

  dbus::ObjectProxy* unit_proxy =
      bus->GetObjectProxy(kServiceNameSystemd, obj_path);
  // Create the active state property watcher. It will destroy itself once
  // it gets notified about the state change.
  std::unique_ptr<SystemdUnitActiveStateWatcher> active_state_watcher =
      std::make_unique<SystemdUnitActiveStateWatcher>(bus, unit_proxy,
                                                      std::move(callback));
  active_state_watcher.release();
}

void WaitUnitActivateAndRunCallbacks(scoped_refptr<dbus::Bus> bus,
                                     std::string unit_name,
                                     SystemdUnitCallback callback) {
  // Get the path of the unit, which looks similar to
  // /org/freedesktop/systemd1/unit/app_2dorg_2echromium_2eChromium_2d3182191_2escope
  // and then wait for it activation.
  dbus::ObjectProxy* systemd = bus->GetObjectProxy(
      kServiceNameSystemd, dbus::ObjectPath(kObjectPathSystemd));

  dbus::MethodCall method_call(kInterfaceSystemdManager, kMethodGetUnit);
  dbus::MessageWriter writer(&method_call);
  writer.AppendString(unit_name);

  systemd->CallMethod(
      &method_call, dbus::ObjectProxy::TIMEOUT_USE_DEFAULT,
      base::BindOnce(&OnGetPathResponse, std::move(bus), std::move(callback)));
}

void OnStartTransientUnitResponse(scoped_refptr<dbus::Bus> bus,
                                  std::string unit_name,
                                  SystemdUnitCallback callback,
                                  dbus::Response* response) {
  SystemdUnitStatus result = response ? SystemdUnitStatus::kUnitStarted
                                      : SystemdUnitStatus::kFailedToStart;
  // If the start of the unit failed, immediately notify the client. Otherwise,
  // wait for its activation.
  if (result == SystemdUnitStatus::kFailedToStart) {
    std::move(callback).Run(result);
  } else {
    WaitUnitActivateAndRunCallbacks(std::move(bus), unit_name,
                                    std::move(callback));
  }
}

void MigrateDescendantsToUnit(scoped_refptr<dbus::Bus> bus,
                              base::FilePath proc_dir,
                              std::string unit_name,
                              int passes_left);

void OnAttachProcessesResponses(scoped_refptr<dbus::Bus> bus,
                                base::FilePath proc_dir,
                                std::string unit_name,
                                int passes_left,
                                std::vector<bool> results) {
  // Children may have forked while their parents were being migrated, so scan
  // again, unless AttachProcessesToUnit() is not working at all (e.g. systemd
  // older than v238).
  if (std::ranges::contains(results, true)) {
    MigrateDescendantsToUnit(std::move(bus), std::move(proc_dir),
                             std::move(unit_name), passes_left - 1);
  }
}

void OnDescendantsFound(scoped_refptr<dbus::Bus> bus,
                        base::FilePath proc_dir,
                        std::string unit_name,
                        int passes_left,
                        std::vector<pid_t> pids) {
  if (pids.empty()) {
    return;
  }

  auto barrier = base::BarrierCallback<bool>(
      pids.size(), base::BindOnce(&OnAttachProcessesResponses, bus,
                                  std::move(proc_dir), unit_name, passes_left));
  auto* systemd = bus->GetObjectProxy(kServiceNameSystemd,
                                      dbus::ObjectPath(kObjectPathSystemd));
  // Attach the processes one at a time, since the whole call fails with ESRCH
  // if any of the processes has exited in the meantime. `pids` lists parents
  // before children, so long-lived parents like the zygotes are moved first
  // and their new children inherit the new scope.
  for (pid_t pid : pids) {
    dbus::MethodCall method_call(kInterfaceSystemdManager,
                                 kMethodAttachProcessesToUnit);
    dbus::MessageWriter writer(&method_call);
    writer.AppendString(unit_name);
    // Attach to the root cgroup of the unit.
    writer.AppendString("");
    const uint32_t pids_to_attach[] = {static_cast<uint32_t>(pid)};
    writer.AppendArrayOfUint32s(pids_to_attach);
    systemd->CallMethod(&method_call, dbus::ObjectProxy::TIMEOUT_USE_DEFAULT,
                        base::BindOnce([](dbus::Response* response) {
                          return !!response;
                        }).Then(barrier));
  }
}

// Moves the descendants of this process that are still in the original cgroup
// (e.g. the zygotes, the GPU process and renderers that were created before
// the scope) into `unit_name`. Otherwise, stopping the original scope (e.g.
// when the terminal that launched the browser closes, or when the session
// ends) kills them while the browser process keeps running, which leads to a
// browser crash when the GPU process can't be relaunched (crbug.com/528177806).
void MigrateDescendantsToUnit(scoped_refptr<dbus::Bus> bus,
                              base::FilePath proc_dir,
                              std::string unit_name,
                              int passes_left) {
  if (passes_left <= 0) {
    return;
  }
  auto scan_task = base::BindOnce(&internal::GetDescendantsOutsideCgroup,
                                  proc_dir, getpid());
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      std::move(scan_task),
      base::BindOnce(&OnDescendantsFound, std::move(bus), std::move(proc_dir),
                     std::move(unit_name), passes_left));
}

void OnUnitActive(scoped_refptr<dbus::Bus> bus,
                  base::FilePath proc_dir,
                  std::string unit_name,
                  SystemdUnitCallback callback,
                  SystemdUnitStatus status) {
  if (status == SystemdUnitStatus::kUnitStarted) {
    MigrateDescendantsToUnit(std::move(bus), std::move(proc_dir),
                             std::move(unit_name), kMaxMigrationPasses);
  }
  std::move(callback).Run(status);
}

void StartScopeUnit(scoped_refptr<dbus::Bus> bus,
                    base::FilePath proc_dir,
                    pid_t pid,
                    SystemdUnitCallback callback,
                    VarDict inherited_properties) {
  std::string app_name =
      version_info::nix::GetAppName(*base::Environment::Create());

  // The unit naming format is specified in
  // https://systemd.io/DESKTOP_ENVIRONMENTS/
  auto unit_name = base::ReplaceStringPlaceholders(
      kUnitNameFormat,
      {internal::EscapeSystemdUnitName(app_name), base::NumberToString(pid)},
      nullptr);

  auto* systemd = bus->GetObjectProxy(kServiceNameSystemd,
                                      dbus::ObjectPath(kObjectPathSystemd));
  dbus::MethodCall method_call(kInterfaceSystemdManager,
                               kMethodStartTransientUnit);
  dbus::MessageWriter writer(&method_call);
  writer.AppendString(unit_name);
  writer.AppendString(kModeReplace);
  // Only this process is added when creating the scope. Its existing
  // descendants are attached afterwards, one at a time, since passing all of
  // them here fails the whole call if any of them exits in the meantime.
  std::vector<uint32_t> pids = {static_cast<uint32_t>(pid)};
  VarDict properties;
  properties.emplace_back("PIDs",
                          dbus_utils::Variant::Wrap<"au">(std::move(pids)));
  // AttachProcessesToUnit() requires a delegated unit.
  properties.emplace_back("Delegate", dbus_utils::Variant::Wrap<"b">(true));
  base::Extend(properties, std::move(inherited_properties));
  dbus_utils::WriteValue(writer, properties);
  // No auxiliary units.
  dbus_utils::WriteValue(writer, Dict<VarDict>());
  systemd->CallMethod(
      &method_call, dbus::ObjectProxy::TIMEOUT_USE_DEFAULT,
      base::BindOnce(&OnStartTransientUnitResponse, bus, unit_name,
                     base::BindOnce(&OnUnitActive, bus, std::move(proc_dir),
                                    unit_name, std::move(callback))));
}

InheritedProperty ParseStringProperty(std::string property_name,
                                      dbus::Response* response) {
  if (!response) {
    return std::nullopt;
  }
  dbus::MessageReader reader(response);
  std::string value;
  if (!reader.PopVariantOfString(&value) || value.empty()) {
    return std::nullopt;
  }
  return std::make_tuple(std::move(property_name),
                         dbus_utils::Variant::Wrap<"s">(std::move(value)));
}

InheritedProperty ParseStringArrayProperty(std::string property_name,
                                           dbus::Response* response) {
  if (!response) {
    return std::nullopt;
  }
  dbus::MessageReader reader(response);
  dbus::MessageReader variant_reader(nullptr);
  std::vector<std::string> values;
  if (!reader.PopVariant(&variant_reader) ||
      !variant_reader.PopArrayOfStrings(&values) || values.empty()) {
    return std::nullopt;
  }
  return std::make_tuple(std::move(property_name),
                         dbus_utils::Variant::Wrap<"as">(std::move(values)));
}

void OnInheritedPropertiesRead(scoped_refptr<dbus::Bus> bus,
                               base::FilePath proc_dir,
                               pid_t pid,
                               dbus::ObjectPath launcher_unit_path,
                               SystemdUnitCallback callback,
                               std::vector<InheritedProperty> results) {
  bus->RemoveObjectProxy(kServiceNameSystemd, launcher_unit_path,
                         base::DoNothing());
  VarDict inherited_properties;
  for (auto& prop : results) {
    if (prop.has_value()) {
      inherited_properties.push_back(std::move(*prop));
    }
  }
  StartScopeUnit(std::move(bus), std::move(proc_dir), pid, std::move(callback),
                 std::move(inherited_properties));
}

void GetUnitProperty(
    dbus::ObjectProxy* unit_proxy,
    const char* interface_name,
    const char* property_name,
    base::OnceCallback<InheritedProperty(dbus::Response*)> parser,
    base::RepeatingCallback<void(InheritedProperty)> barrier) {
  dbus::MethodCall method_call(dbus::kPropertiesInterface,
                               dbus::kPropertiesGet);
  dbus::MessageWriter writer(&method_call);
  writer.AppendString(interface_name);
  writer.AppendString(property_name);
  unit_proxy->CallMethod(&method_call, dbus::ObjectProxy::TIMEOUT_USE_DEFAULT,
                         std::move(parser).Then(std::move(barrier)));
}

void OnGetLauncherUnitPath(scoped_refptr<dbus::Bus> bus,
                           base::FilePath proc_dir,
                           pid_t pid,
                           DedicatedSystemdUnitType unit_type,
                           SystemdUnitCallback callback,
                           dbus::Response* response) {
  dbus::ObjectPath launcher_unit_path;
  if (!response) {
    StartScopeUnit(std::move(bus), std::move(proc_dir), pid,
                   std::move(callback), {});
    return;
  }
  dbus::MessageReader reader(response);
  if (!reader.PopObjectPath(&launcher_unit_path) ||
      !launcher_unit_path.IsValid()) {
    StartScopeUnit(std::move(bus), std::move(proc_dir), pid,
                   std::move(callback), {});
    return;
  }

  // Inherit Slice, PartOf, and BindsTo from the launcher's unit so the new
  // app scope stays in the launcher's slice (preserving resource limits) and
  // tears down with the graphical session.
  dbus::ObjectProxy* unit_proxy =
      bus->GetObjectProxy(kServiceNameSystemd, launcher_unit_path);
  auto barrier = base::BarrierCallback<InheritedProperty>(
      3, base::BindOnce(&OnInheritedPropertiesRead, std::move(bus),
                        std::move(proc_dir), pid, launcher_unit_path,
                        std::move(callback)));

  const char* slice_interface = unit_type == DedicatedSystemdUnitType::kScope
                                    ? kInterfaceSystemdScope
                                    : kInterfaceSystemdService;
  GetUnitProperty(unit_proxy, slice_interface, kSystemdSliceProp,
                  base::BindOnce(&ParseStringProperty, kSystemdSliceProp),
                  barrier);
  GetUnitProperty(unit_proxy, kInterfaceSystemdUnit, kSystemdPartOfProp,
                  base::BindOnce(&ParseStringArrayProperty, kSystemdPartOfProp),
                  barrier);
  GetUnitProperty(
      unit_proxy, kInterfaceSystemdUnit, kSystemdBindsToProp,
      base::BindOnce(&ParseStringArrayProperty, kSystemdBindsToProp), barrier);
}

// Returns the cgroup v2 path of `pid`, or an empty string.
std::string GetCgroupPath(const base::FilePath& proc_dir, pid_t pid) {
  std::string contents;
  if (!base::ReadFileToString(
          proc_dir.Append(base::NumberToString(pid)).Append("cgroup"),
          &contents)) {
    return "";
  }
  for (std::string_view line : base::SplitStringPiece(
           contents, "\n", base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY)) {
    if (line.starts_with("0::")) {
      return std::string(line.substr(3));
    }
  }
  return "";
}

// Returns the dedicated unit type of `pid`, or nullopt if it is bound to a VRF.
// `ip vrf exec NAME` moves the process to a "<original cgroup>/vrf/NAME" cgroup
// with a BPF program that binds new sockets to the VRF device.
std::optional<DedicatedSystemdUnitType> GetUnitTypeUnlessBoundToVrf(
    const base::FilePath& proc_dir,
    pid_t pid,
    pid_t ppid) {
  if (GetCgroupPath(proc_dir, pid).contains("/vrf/")) {
    return std::nullopt;
  }
  return internal::GetDedicatedSystemdUnitType(proc_dir, pid, ppid);
}

void OnDedicatedUnitTypeChecked(
    scoped_refptr<dbus::Bus> bus,
    base::FilePath proc_dir,
    pid_t pid,
    SystemdUnitCallback callback,
    std::optional<DedicatedSystemdUnitType> unit_type) {
  if (!unit_type.has_value()) {
    std::move(callback).Run(SystemdUnitStatus::kBoundToVrf);
    return;
  }

  if (*unit_type == DedicatedSystemdUnitType::kNone) {
    StartScopeUnit(std::move(bus), std::move(proc_dir), pid,
                   std::move(callback), {});
    return;
  }

  dbus::ObjectProxy* systemd = bus->GetObjectProxy(
      kServiceNameSystemd, dbus::ObjectPath(kObjectPathSystemd));
  dbus::MethodCall method_call(kInterfaceSystemdManager, kMethodGetUnitByPID);
  dbus::MessageWriter writer(&method_call);
  writer.AppendUint32(static_cast<uint32_t>(pid));
  systemd->CallMethod(&method_call, dbus::ObjectProxy::TIMEOUT_USE_DEFAULT,
                      base::BindOnce(&OnGetLauncherUnitPath, std::move(bus),
                                     std::move(proc_dir), pid, *unit_type,
                                     std::move(callback)));
}

void OnNameHasOwnerResponse(scoped_refptr<dbus::Bus> bus,
                            base::FilePath proc_dir,
                            SystemdUnitCallback callback,
                            std::optional<bool> name_has_owner) {
  if (!name_has_owner.value_or(false)) {
    std::move(callback).Run(SystemdUnitStatus::kNoSystemdService);
    return;
  }

  pid_t pid = getpid();
  if (pid <= 1) {
    std::move(callback).Run(SystemdUnitStatus::kInvalidPid);
    return;
  }

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::MayBlock(), base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::CONTINUE_ON_SHUTDOWN},
      base::BindOnce(&GetUnitTypeUnlessBoundToVrf, proc_dir, pid, getppid()),
      base::BindOnce(&OnDedicatedUnitTypeChecked, std::move(bus), proc_dir, pid,
                     std::move(callback)));
}

// Extracts the user-manager unit cgroup prefix and its type from a cgroup v2
// path (ignoring `init.scope` and non-user units like login session scopes).
std::pair<std::string_view, DedicatedSystemdUnitType> GetUserSystemdUnit(
    std::string_view cgroup) {
  const size_t user_pos = cgroup.find("/user@");
  if (user_pos == std::string_view::npos) {
    return {{}, DedicatedSystemdUnitType::kNone};
  }
  const size_t after_user = cgroup.find('/', user_pos + 1);
  if (after_user == std::string_view::npos) {
    return {{}, DedicatedSystemdUnitType::kNone};
  }

  size_t pos = after_user + 1;
  while (pos < cgroup.size()) {
    const size_t slash = cgroup.find('/', pos);
    const size_t end = slash == std::string_view::npos ? cgroup.size() : slash;
    const std::string_view comp = cgroup.substr(pos, end - pos);
    if (comp == "init.scope") {
      return {{}, DedicatedSystemdUnitType::kNone};
    }
    if (comp.ends_with(".scope")) {
      return {cgroup.substr(0, end), DedicatedSystemdUnitType::kScope};
    }
    if (comp.ends_with(".service")) {
      return {cgroup.substr(0, end), DedicatedSystemdUnitType::kService};
    }
    if (slash == std::string_view::npos) {
      break;
    }
    pos = slash + 1;
  }
  return {{}, DedicatedSystemdUnitType::kNone};
}

}  // namespace

namespace internal {

std::string EscapeSystemdUnitName(std::string_view name) {
  std::string escaped;
  for (char c : name) {
    if (c == '/') {
      escaped.push_back('-');
    } else if (base::IsAsciiAlphaNumeric(c) || c == ':' || c == '_') {
      escaped.push_back(c);
    } else if (c == '.') {
      if (escaped.empty()) {
        escaped.append("\\x2e");
      } else {
        escaped.push_back(c);
      }
    } else {
      escaped.append(
          base::StringPrintf("\\x%02x", static_cast<unsigned char>(c)));
    }
  }
  return escaped;
}

std::vector<pid_t> GetDescendantsOutsideCgroup(const base::FilePath& proc_dir,
                                               pid_t root) {
  std::string root_cgroup;
  if (!base::ReadFileToString(
          proc_dir.Append(base::NumberToString(root)).Append("cgroup"),
          &root_cgroup)) {
    return {};
  }

  std::map<pid_t, std::vector<pid_t>> children;
  base::ProcessIterator iter(/*filter=*/nullptr, proc_dir);
  while (const base::ProcessEntry* entry = iter.NextProcessEntry()) {
    children[entry->parent_pid()].push_back(entry->pid());
  }

  // Breadth-first, so that parents come before their children.
  std::vector<pid_t> result;
  std::set<pid_t> visited = {root};
  base::circular_deque<pid_t> queue = {root};
  while (!queue.empty()) {
    pid_t pid = queue.front();
    queue.pop_front();
    auto it = children.find(pid);
    if (it == children.end()) {
      continue;
    }
    std::ranges::sort(it->second);
    for (pid_t child : it->second) {
      if (!visited.insert(child).second) {
        continue;
      }
      queue.push_back(child);
      std::string cgroup;
      if (base::ReadFileToString(
              proc_dir.Append(base::NumberToString(child)).Append("cgroup"),
              &cgroup) &&
          cgroup != root_cgroup) {
        result.push_back(child);
      }
    }
  }
  return result;
}

DedicatedSystemdUnitType GetDedicatedSystemdUnitType(
    const base::FilePath& proc_dir,
    pid_t pid,
    pid_t ppid) {
  const std::string cgroup = GetCgroupPath(proc_dir, pid);
  const auto [unit_cgroup, unit_type] = GetUserSystemdUnit(cgroup);
  if (unit_type == DedicatedSystemdUnitType::kNone) {
    return DedicatedSystemdUnitType::kNone;
  }

  // A process spawned by another process in the same unit (e.g. by a shell in
  // a terminal's scope) inherited the unit rather than getting its own.
  const std::string parent_cgroup = GetCgroupPath(proc_dir, ppid);
  if (parent_cgroup.empty()) {
    return DedicatedSystemdUnitType::kNone;
  }
  const auto [parent_unit_cgroup, parent_unit_type] =
      GetUserSystemdUnit(parent_cgroup);
  if (parent_unit_cgroup == unit_cgroup) {
    return DedicatedSystemdUnitType::kNone;
  }

  // A process in a scope whose parent is the service manager was orphaned and
  // reparented, so it may have inherited the scope from its original parent.
  // Services, however, are spawned by the service manager directly.
  if (unit_type == DedicatedSystemdUnitType::kScope &&
      parent_cgroup.ends_with("/init.scope")) {
    return DedicatedSystemdUnitType::kNone;
  }

  return unit_type;
}

void SetSystemdScopeUnitNameForXdgPortal(dbus::Bus* bus,
                                         const base::FilePath& proc_dir,
                                         SystemdUnitCallback callback) {
#if DCHECK_IS_ON()
  static base::SequenceChecker sequence_checker;
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker);
#endif

  if (base::nix::GetAppSandbox() != base::nix::AppSandbox::kNone) {
    // xdg-desktop-portal has a separate reliable way of detecting the
    // application name for Flatpak and Snap environments, so the systemd unit
    // is not necessary in these cases.
    std::move(callback).Run(SystemdUnitStatus::kUnitNotNecessary);
    return;
  }

  // Check if the systemd service is available
  dbus_utils::NameHasOwner(
      bus, kServiceNameSystemd,
      base::BindOnce(&OnNameHasOwnerResponse, base::WrapRefCounted(bus),
                     proc_dir, std::move(callback)));
}

}  // namespace internal

}  // namespace dbus_xdg
