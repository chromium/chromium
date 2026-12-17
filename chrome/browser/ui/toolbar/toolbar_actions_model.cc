// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/toolbar/toolbar_actions_model.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

#include "base/functional/bind.h"
#include "base/json/values_util.h"
#include "base/location.h"
#include "base/metrics/histogram_base.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/observer_list.h"
#include "base/one_shot_event.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/extensions/extension_management.h"
#include "chrome/browser/extensions/extension_tab_util.h"
#include "chrome/browser/extensions/managed_toolbar_pin_mode.h"
#include "chrome/browser/extensions/profile_util.h"
#include "chrome/browser/extensions/sync/extension_sync_service.h"
#include "chrome/browser/extensions/tab_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/extensions/extension_action_view_model.h"
#include "chrome/browser/ui/toolbar/toolbar_action_view_model.h"
#include "chrome/browser/ui/toolbar/toolbar_actions_model_factory.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/common/pref_names.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/extension_action_manager.h"
#include "extensions/browser/extension_prefs.h"
#include "extensions/browser/extension_system.h"
#include "extensions/browser/extension_util.h"
#include "extensions/browser/management_policy.h"
#include "extensions/browser/permissions_manager.h"
#include "extensions/browser/pref_names.h"
#include "extensions/browser/uninstall_reason.h"
#include "extensions/browser/unloaded_extension_reason.h"
#include "extensions/common/extension_set.h"
#include "extensions/common/manifest.h"
#include "extensions/common/manifest_constants.h"
#include "extensions/common/permissions/permissions_data.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/ui/web_applications/app_browser_controller.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/extensions/api/agent/agent_info.h"
#endif

namespace {

// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class DefaultPinnedExtensionState {
  kPinned = 0,
  kUnpinned = 1,
  kMaxValue = kUnpinned,
};

bool IsExcludedAgentExtension(const extensions::Extension& extension) {
#if BUILDFLAG(IS_ANDROID)
  return false;
#else
  return base::FeatureList::IsEnabled(features::kAgents) &&
         extensions::AgentInfo::IsAgent(extension);
#endif
}

}  // namespace

ToolbarActionsModel::ToolbarActionsModel(
    Profile* profile,
    extensions::ExtensionPrefs* extension_prefs)
    : profile_(profile),
      extension_prefs_(extension_prefs),
      prefs_(profile_->GetPrefs()),
      extension_action_dispatcher_(
          extensions::ExtensionActionDispatcher::Get(profile_)),
      extension_registry_(extensions::ExtensionRegistry::Get(profile_)),
      extension_action_manager_(
          extensions::ExtensionActionManager::Get(profile_)),
      actions_initialized_(false) {
  extensions::ExtensionSystem::Get(profile_)->ready().Post(
      FROM_HERE, base::BindOnce(&ToolbarActionsModel::OnReady,
                                weak_ptr_factory_.GetWeakPtr()));

  // We only care about watching toolbar-order prefs if not in incognito mode.
  pref_change_registrar_.Init(prefs_);
  pref_change_registrar_.Add(
      extensions::pref_names::kPinnedExtensions,
      base::BindRepeating(
          &ToolbarActionsModel::UpdateAndNotifyPinnedActionIdsChanged,
          base::Unretained(this)));
}

ToolbarActionsModel::~ToolbarActionsModel() = default;

// static
ToolbarActionsModel* ToolbarActionsModel::Get(Profile* profile) {
  return ToolbarActionsModelFactory::GetForProfile(profile);
}

void ToolbarActionsModel::AddObserver(Observer* observer) {
  observers_.AddObserver(observer);
}

void ToolbarActionsModel::RemoveObserver(Observer* observer) {
  observers_.RemoveObserver(observer);
}

void ToolbarActionsModel::OnExtensionActionUpdated(
    extensions::ExtensionAction* extension_action,
    content::WebContents* web_contents,
    content::BrowserContext* browser_context) {
  NotifyToolbarActionUpdated(extension_action->extension_id());
}

void ToolbarActionsModel::OnExtensionInstalled(
    content::BrowserContext* browser_context,
    const extensions::Extension* extension,
    bool is_update) {
  // We want to pin the extension to the toolbar if the `default_pinned` policy
  // is set, but only during installation, not updates.
  if (is_update) {
    return;
  }

  // Skip pinning for incognito and guest profiles.
  if (profile_->IsOffTheRecord()) {
    return;
  }

  bool should_add_extension = ShouldAddExtension(extension);

  auto* extension_management =
      extensions::ExtensionManagementFactory::GetForBrowserContext(profile_);
  extensions::ManagedToolbarPinMode pin_mode =
      extension_management->GetToolbarPinMode(extension->id());
  extensions::ManagementPolicy* policy =
      extensions::ExtensionSystem::Get(profile_)->management_policy();
  const bool is_enterprise_extension =
      policy && (!policy->UserMayModifySettings(extension, nullptr) ||
                 policy->MustRemainInstalled(extension, nullptr));

  auto* sync_service = ExtensionSyncService::Get(profile_);
  const bool is_installed_from_sync =
      sync_service && sync_service->IsPendingSyncInstall(extension->id());

  const bool is_installed_by_default = extension->was_installed_by_default();

  const bool is_agent_extension = IsExcludedAgentExtension(*extension);

  bool is_feature_enabled =
      base::FeatureList::IsEnabled(features::kExtensionsPinnedByDefault);
  bool is_toggle_on =
      profile_->GetPrefs()->GetBoolean(prefs::kExtensionsPinnedByDefault);
  // Pin the extension if policy enforces default pinning, OR if no policy is
  // set and default pinning is enabled by feature flag and user preference
  // (excluding enterprise extensions, extensions installed from sync,
  // default-installed extensions, and agent extensions).
  const bool is_pinned_by_policy =
      pin_mode == extensions::ManagedToolbarPinMode::kDefaultPinned;
  const bool is_pinned_by_feature =
      pin_mode == extensions::ManagedToolbarPinMode::kNotSet &&
      !is_enterprise_extension && !is_installed_from_sync &&
      !is_installed_by_default && !is_agent_extension && is_feature_enabled &&
      is_toggle_on;

  // We can only pin extensions that have a toolbar action.
  if (should_add_extension) {
    if ((is_pinned_by_policy || is_pinned_by_feature) &&
        !std::ranges::contains(extension_prefs_->GetPinnedExtensions(),
                               extension->id())) {
      SetActionVisibility(extension->id(), true);
    }
  }

  // Record the pin reason for the first time an extension is installed (not on
  // updates). Don't record for component extensions which are built-in system
  // extensions.
  if (!extensions::Manifest::IsComponentLocation(extension->location())) {
    ExtensionPinReason pin_reason;
    if (!should_add_extension) {
      pin_reason = (is_agent_extension &&
                    extension_action_manager_->GetExtensionAction(*extension))
                       ? ExtensionPinReason::kNotPinnedAgentExtension
                       : ExtensionPinReason::kNotPinnedNoAction;
    } else if (pin_mode != extensions::ManagedToolbarPinMode::kNotSet) {
      pin_reason = ExtensionPinReason::kOverriddenByPolicy;
    } else if (is_enterprise_extension) {
      pin_reason = ExtensionPinReason::kNotPinnedEnterpriseExtension;
    } else if (is_installed_from_sync) {
      pin_reason = ExtensionPinReason::kNotPinnedInstalledFromSync;
    } else if (is_installed_by_default) {
      pin_reason = ExtensionPinReason::kNotPinnedInstalledByDefault;
    } else if (!is_feature_enabled) {
      pin_reason = ExtensionPinReason::kNotPinnedFeatureDisabled;
    } else if (!is_toggle_on) {
      pin_reason = ExtensionPinReason::kNotPinnedToggleOff;
    } else {
      pin_reason = ExtensionPinReason::kPinnedByDefault;
    }
    base::UmaHistogramEnumeration("Extensions.Install.PinReason", pin_reason);

    extension_prefs_->UpdateExtensionPref(
        extension->id(),
        extensions::pref_names::kPrefInstallTimeForActionMetric,
        base::TimeToValue(base::Time::Now()));
  }

  if (pin_mode == extensions::ManagedToolbarPinMode::kNotSet) {
    extension_prefs_->SetWasPinnedByDefault(extension->id(),
                                            is_pinned_by_feature);
  }
}

void ToolbarActionsModel::OnExtensionLoaded(
    content::BrowserContext* browser_context,
    const extensions::Extension* extension) {
  // We don't want to add the same extension twice. It may have already been
  // added by EXTENSION_BROWSER_ACTION_VISIBILITY_CHANGED below, if the user
  // hides the browser action and then disables and enables the extension.
  if (!HasAction(extension->id()) && ShouldAddExtension(extension)) {
    AddAction(extension->id());
  }
}

void ToolbarActionsModel::OnExtensionUnloaded(
    content::BrowserContext* browser_context,
    const extensions::Extension* extension,
    extensions::UnloadedExtensionReason reason) {
  RemoveAction(extension->id());
}

void ToolbarActionsModel::OnExtensionUninstalled(
    content::BrowserContext* browser_context,
    const extensions::Extension* extension,
    extensions::UninstallReason reason) {
  if (profile_->IsOffTheRecord()) {
    // The on-the-record version will update the prefs; incognito is read-only.
    return;
  }
  if (reason == extensions::UNINSTALL_REASON_INTERNAL_MANAGEMENT) {
    // If the extension is uninstalled by policy, keep it in the pinned list.
    // The "pinned extensions" pref field is synced, so removing it here would
    // be treated as a sync event, unpinning the extension on other devices
    // where it might still be installed. The extension will be filtered out of
    // the local toolbar while uninstalled.
    return;
  }

  // Remove the extension id from the ordered list, if it exists (the extension
  // might not be represented in the list because it might not have an icon).
  RemovePref(extension->id());
}

void ToolbarActionsModel::OnExtensionManagementSettingsChanged() {
  // First, update the force-pinned actions. This can notify observers.
  UpdateAndNotifyPinnedActionIdsChanged();

  // After that, check for any newly-applied `default_pinned` settings.
  // This can happen if policies are loaded after an extension is installed,
  // which is common for extensions installed via the registry.
  if (profile_->IsOffTheRecord()) {
    return;
  }

  auto* extension_management =
      extensions::ExtensionManagementFactory::GetForBrowserContext(profile_);

  // To avoid multiple preference writes and notifications, calculate all
  // changes and then commit them once.
  extensions::ExtensionIdList new_pinned_list =
      extension_prefs_->GetPinnedExtensions();
  std::vector<ActionId> actions_to_notify;

  // action_ids() is a sorted flat_set, so iteration order is deterministic.
  for (const auto& action_id : action_ids_) {
    // Force-pinned actions are handled by
    // `UpdateAndNotifyPinnedActionIdsChanged()` and are not stored in the
    // user-facing pref.
    if (IsActionForcePinned(action_id)) {
      continue;
    }

    const bool is_pinned = std::ranges::contains(new_pinned_list, action_id);
    const extensions::ManagedToolbarPinMode pin_mode =
        extension_management->GetToolbarPinMode(action_id);

    if (pin_mode == extensions::ManagedToolbarPinMode::kDefaultPinned &&
        !is_pinned) {
      // Pinning adds the extension to the end of the list.
      new_pinned_list.push_back(action_id);
      actions_to_notify.push_back(action_id);
    }
  }

  if (!actions_to_notify.empty()) {
    // This will trigger a single pref change notification, which in turn will
    // call UpdateAndNotifyPinnedActionIdsChanged() and notify observers once.
    extension_prefs_->SetPinnedExtensions(new_pinned_list);

    for (const auto& action_id : actions_to_notify) {
      extension_action_dispatcher_->OnActionPinnedStateChanged(action_id, true);
    }
  }
}

void ToolbarActionsModel::OnExtensionPermissionsUpdated(
    const extensions::Extension& extension,
    const extensions::PermissionSet& permissions,
    extensions::PermissionsManager::UpdateReason reason) {
  NotifyToolbarActionUpdated(extension.id());
}

void ToolbarActionsModel::OnActiveTabPermissionGranted(
    const extensions::Extension& extension) {
  NotifyToolbarActionUpdated(extension.id());
}

void ToolbarActionsModel::Shutdown() {
  for (Observer& observer : observers_) {
    observer.OnToolbarActionsModelShutdown();
  }
  permissions_manager_observation_.Reset();
}

void ToolbarActionsModel::RemovePref(const ActionId& action_id) {
  // The extension is already unloaded at this point, and so shouldn't be in
  // the active pinned set.
  DCHECK(!IsActionPinned(action_id));
  auto stored_pinned_actions = extension_prefs_->GetPinnedExtensions();
  if (std::erase(stored_pinned_actions, action_id) > 0) {
    extension_prefs_->SetPinnedExtensions(stored_pinned_actions);
  }
}

void ToolbarActionsModel::OnReady() {
  InitializeActionList();

  // Wait until the extension system is ready before observing any further
  // changes so that the toolbar buttons can be shown in their stable ordering
  // taken from prefs.
  extension_registry_observation_.Observe(extension_registry_.get());
  extension_action_observation_.Observe(extension_action_dispatcher_.get());
  permissions_manager_observation_.Observe(
      extensions::PermissionsManager::Get(profile_));

  auto* management =
      extensions::ExtensionManagementFactory::GetForBrowserContext(profile_);
  extension_management_observation_.Observe(management);

  actions_initialized_ = true;
  for (Observer& observer : observers_) {
    observer.OnToolbarModelInitialized();
  }
}

bool ToolbarActionsModel::ShouldAddExtension(
    const extensions::Extension* extension) {
  if (!extension) {
    return false;
  }

  // Agent extensions get a dedicated entry point when `features::kAgents` is
  // enabled and must never appear in the extensions container.
  if (IsExcludedAgentExtension(*extension)) {
    return false;
  }

  // In incognito mode, don't add any extensions that aren't incognito-enabled.
  if (profile_->IsOffTheRecord() &&
      !extensions::util::IsIncognitoEnabled(extension->id(), profile_)) {
    return false;
  }

  // In this case, we don't care about the browser action visibility, because
  // we want to show each extension regardless.
  return extension_action_manager_->GetExtensionAction(*extension) != nullptr;
}

void ToolbarActionsModel::AddAction(const ActionId& action_id) {
  // We only use AddAction() once the system is initialized.
  CHECK(actions_initialized_);

  action_ids_.insert(action_id);

  for (Observer& observer : observers_) {
    observer.OnToolbarActionAdded(action_id);
  }

  UpdateAndNotifyPinnedActionIdsChanged();
}

void ToolbarActionsModel::RemoveAction(const ActionId& action_id) {
  const bool did_erase = action_ids_.erase(action_id) > 0;
  // TODO(devlin): Can we DCHECK did_erase?
  if (!did_erase) {
    return;
  }

  // We call `UpdatePinnedActionIds()` instead of
  // `UpdateAndNotifyPinnedActionIdsChanged()` here to delay the notification.
  // Observers need to process `OnToolbarActionRemoved()` before
  // `OnToolbarPinnedActionsChanged()` to ensure that view models don't attempt
  // to update their pinned UI state while still holding references to the
  // removed extension.
  UpdatePinnedActionIds();

  for (Observer& observer : observers_) {
    observer.OnToolbarActionRemoved(action_id);
  }

  NotifyPinnedActionIdsChanged();
}

const std::u16string ToolbarActionsModel::GetExtensionName(
    const ActionId& action_id) const {
  return base::UTF8ToUTF16(
      extension_registry_->enabled_extensions().GetByID(action_id)->name());
}

bool ToolbarActionsModel::HasAction(const ActionId& action_id) const {
  return action_ids_.contains(action_id);
}

bool ToolbarActionsModel::CanShowActionsInToolbar(
    const BrowserWindowInterface& browser) {
  // Pinning extensions is not available in PWAs.
#if BUILDFLAG(IS_ANDROID)
  return browser.GetType() != BrowserWindowInterface::Type::TYPE_APP &&
         browser.GetType() != BrowserWindowInterface::Type::TYPE_APP_POPUP;
#else   // BUILDFLAG(IS_ANDROID)
  return !web_app::AppBrowserController::IsWebApp(&browser);
#endif  // BUILDFLAG(IS_ANDROID)
}

bool ToolbarActionsModel::IsRestrictedUrl(const GURL& url) const {
  // We consider a site to be restricted if it's restricted for every
  // extension in the toolbar. This can vary based on the extensions
  // installed - if the user has an extension that can execute script
  // everywhere and has an icon in the toolbar (like the non-ChromeOS version
  // of ChromeVox), then otherwise-restricted sites may not be.
  // If any extension has access, we want to properly message that (since
  // saying "No extensions can run..." is inaccurate). Other extensions
  // will still be properly attributed in UI.

  // A site is NOT restricted when there are no extensions installed.
  if (action_ids().empty()) {
    return false;
  }

  return std::ranges::all_of(action_ids(), [this, url](ActionId id) {
    // action_ids() could include disabled extensions that haven't been removed
    // yet from the set due to race conditions. Thus, we don't consider them in
    // the restricted url computation.
    auto* extension = GetExtensionById(id);
    if (!extension) {
      return true;
    }

    return extension->permissions_data()->IsRestrictedUrl(url,
                                                          /*error=*/nullptr);
  });
}

bool ToolbarActionsModel::IsPolicyBlockedHost(const GURL& url) const {
  extensions::ManagementPolicy* policy =
      extensions::ExtensionSystem::Get(profile_)->management_policy();
  auto is_enterprise_extension =
      [policy](const extensions::Extension& extension) {
        return !policy->UserMayModifySettings(&extension, nullptr) ||
               policy->MustRemainInstalled(&extension, nullptr);
      };

  // `url` is NOT a policy-blockedsite when there are no extensions installed.
  if (action_ids().empty()) {
    return false;
  }

  for (auto& action_id : action_ids()) {
    // Skip enterprise extensions since they could still access policy-blocked
    // sites.
    const extensions::Extension* extension = GetExtensionById(action_id);
    if (is_enterprise_extension(*extension)) {
      continue;
    }

    // `url` is NOT a policy-blocked sit when it's allowed for any
    // non-enterprise extension.
    if (!extension->permissions_data()->IsPolicyBlockedHost(url)) {
      return false;
    }
  }

  // `url` is a policy-blocked site when it's blocked for every non-enterprise
  // extension.
  return true;
}

bool ToolbarActionsModel::IsActionPinned(const ActionId& action_id) const {
  return std::ranges::contains(pinned_action_ids_, action_id);
}

bool ToolbarActionsModel::IsActionForcePinned(const ActionId& action_id) const {
  auto* management =
      extensions::ExtensionManagementFactory::GetForBrowserContext(profile_);
  return management->GetForcePinnedList().contains(action_id);
}

void ToolbarActionsModel::MovePinnedAction(const ActionId& action_id,
                                           size_t target_index) {
  // TODO(crbug.com/40204281): This code assumes all actions are in
  // stored_pinned_actions, which force-pinned actions aren't; so, always keep
  // them 'to the right' of other actions. Remove this guard if we ever add
  // force-pinned actions to the pref.
  if (IsActionForcePinned(action_id)) {
    return;
  }

  // If pinned actions are empty, we're going to have a real bad time (with
  // out Keep this a hard CHECK (not a DCHECK).
  CHECK(!pinned_action_ids_.empty());
  DCHECK(!profile_->IsOffTheRecord())
      << "Changing action position is disallowed in incognito.";

  auto current_position_on_toolbar =
      std::ranges::find(pinned_action_ids_, action_id);
  CHECK(current_position_on_toolbar != pinned_action_ids_.end());
  size_t current_index_on_toolbar =
      current_position_on_toolbar - pinned_action_ids_.begin();

  if (current_index_on_toolbar == target_index) {
    return;
  }

  bool is_left_to_right_move = target_index > current_index_on_toolbar;

  // Moving pinned actions is a bit tricky (unless we move it to the end - in
  // which case it's trivial). We need to store the updated state in prefs, but
  // the prefs also contain pin state information for unloaded (but still
  // installed) extensions. Thus, we can't just reorder the pinned_action_ids_
  // (which only include loaded extensions), and set those directly.
  //
  // Instead, we look at the destination of the action in the toolbar, and
  // find the ID of the action to its right (if any). Then in the stored prefs,
  // find that action, and insert the moved action to its left.
  //
  // To further complicate things, force-pinned actions are stored in
  // |pinned_action_ids_| but not in the pref (crbug.com/40204281). So we have
  // to find the ID not just of the action to its right, but the first action to
  // its right that is *not* force-pinned.
  //
  // For example:
  // Consider the pinned extension order in prefs is "A [B C] D E", where
  // B and C are unloaded extensions. Assume we want to A to index 1 on the
  // toolbar (swapping A and D). We would look for the new action to its
  // right (E), and insert it in prefs to the left of it. Thus, the new pref
  // order would be "[B C] D A E".

  // Force-pinned neighbors aren't saved in the pref, so find the preceding,
  // non-force-pinned neighbor. This basically keeps force-pinned actions on the
  // right at all times.
  //
  // TODO(crbug.com/40204281): Simplify this logic when force-pinned extensions
  // are saved in the pref.
  std::vector<ActionId>::iterator non_force_pinned_neighbor =
      pinned_action_ids_.end();
  if (is_left_to_right_move) {
    // LTR move. Starting with the extension to the right of the desired
    // location, do an RTL search for the first non-force-pinned extension.
    // Note: there's always an extension that matches these criteria (this
    // one!).

    // Avoid array bounds shenanigans when target_index >= n.
    auto search_start = std::max(pinned_action_ids_.rend() - target_index - 1,
                                 pinned_action_ids_.rbegin());
    auto reverse_iter = std::find_if(
        search_start, pinned_action_ids_.rend(),
        [this](const ActionId& id) { return !this->IsActionForcePinned(id); });
    non_force_pinned_neighbor = reverse_iter.base();
  } else {
    // RTL move. Starting with the extension to the left of the desired
    // location, do an LTR search for the first non-force-pinned extension.
    // Note: there's always an extension that matches these criteria (this
    // one!).
    non_force_pinned_neighbor = std::find_if(
        pinned_action_ids_.begin() + target_index, pinned_action_ids_.end(),
        [this](const ActionId& id) { return !this->IsActionForcePinned(id); });
  }

  auto stored_pinned_actions = extension_prefs_->GetPinnedExtensions();
  const bool move_to_end =
      non_force_pinned_neighbor == pinned_action_ids_.end();
  auto target_position = move_to_end
                             ? stored_pinned_actions.end()
                             : std::ranges::find(stored_pinned_actions,
                                                 *non_force_pinned_neighbor);

  auto current_position_in_prefs =
      std::ranges::find(stored_pinned_actions, action_id);
  CHECK(current_position_in_prefs != stored_pinned_actions.end());

  // Rotate |action_id| to be in the target position.
  if (is_left_to_right_move) {
    std::rotate(current_position_in_prefs, std::next(current_position_in_prefs),
                target_position);
  } else {
    std::rotate(target_position, current_position_in_prefs,
                std::next(current_position_in_prefs));
  }

  extension_prefs_->SetPinnedExtensions(stored_pinned_actions);
  // The |pinned_action_ids_| should be updated as a result of updating the
  // preference.
  DCHECK(pinned_action_ids_ == GetFilteredPinnedActionIds());
}

void ToolbarActionsModel::ReinitializeForTesting() {
  action_ids_.clear();
  pinned_action_ids_.clear();
  InitializeActionList();
}

// Combine the currently enabled extensions that have browser actions (which
// we get from the ExtensionRegistry) with the ordering we get from the pref
// service. For robustness we use a somewhat inefficient process:
// 1. Create a vector of actions sorted by their pref values. This vector may
// have holes.
// 2. Create a vector of actions that did not have a pref value.
// 3. Remove holes from the sorted vector and append the unsorted vector.
void ToolbarActionsModel::InitializeActionList() {
  CHECK(action_ids_.empty());  // We shouldn't have any actions yet.

  if (profile_->IsOffTheRecord()) {
    IncognitoPopulate();
  } else {
    Populate();
  }

  if (!profile_->IsOffTheRecord()) {
    // Prune any duplicate pinned extension IDs from preferences on startup
    // (e.g. from older builds or synced from other devices) so that subsequent
    // reordering logic in MovePinnedAction() is not corrupted.
    auto stored_pinned_actions = extension_prefs_->GetPinnedExtensions();
    base::flat_set<ActionId> seen;
    bool has_duplicates = false;
    std::vector<ActionId> deduped_pinned_actions;
    deduped_pinned_actions.reserve(stored_pinned_actions.size());
    for (const auto& id : stored_pinned_actions) {
      if (seen.insert(id).second) {
        deduped_pinned_actions.push_back(id);
      } else {
        has_duplicates = true;
      }
    }
    if (has_duplicates) {
      extension_prefs_->SetPinnedExtensions(deduped_pinned_actions);
    }
  }

  // Set |pinned_action_ids_| directly to avoid notifying observers that they
  // have changed even though they haven't.
  pinned_action_ids_ = GetFilteredPinnedActionIds();

  if (!profile_->IsOffTheRecord()) {
    if (extensions::profile_util::ProfileCanUseNonComponentExtensions(
            profile_)) {
      if (base::FeatureList::IsEnabled(features::kExtensionsPinnedByDefault)) {
        base::UmaHistogramBoolean(
            "Extensions.Settings.DefaultPinningStartupState",
            profile_->GetPrefs()->GetBoolean(
                prefs::kExtensionsPinnedByDefault));
      }
      base::UmaHistogramCounts100("Extension.Toolbar.BrowserActionsCount2",
                                  action_ids_.size());
    }
    if (!action_ids_.empty()) {
      base::UmaHistogramCounts100("Extensions.Toolbar.PinnedExtensionCount2",
                                  pinned_action_ids_.size());
      double percentage_double =
          static_cast<double>(pinned_action_ids_.size()) / action_ids_.size() *
          100.0;
      base::UmaHistogramPercentageObsoleteDoNotUse(
          "Extensions.Toolbar.PinnedExtensionPercentage3",
          base::ClampRound(percentage_double));
    }

    if (!base::FeatureList::IsEnabled(features::kExtensionsPinnedByDefault)) {
      return;
    }
    for (const auto& action_id : action_ids_) {
      if (extension_prefs_->WasPinnedByDefault(action_id) != true) {
        continue;
      }
      bool is_pinned = IsActionPinned(action_id);
      base::UmaHistogramEnumeration(
          "Extensions.Startup.DefaultPinnedExtensionState",
          is_pinned ? DefaultPinnedExtensionState::kPinned
                    : DefaultPinnedExtensionState::kUnpinned);
    }
  }
}

void ToolbarActionsModel::Populate() {
  DCHECK(!profile_->IsOffTheRecord());

  // Add the extension action ids to all_actions.
  const extensions::ExtensionSet& extensions =
      extension_registry_->enabled_extensions();
  for (const scoped_refptr<const extensions::Extension>& extension :
       extensions) {
    if (!ShouldAddExtension(extension.get())) {
      continue;
    }
    action_ids_.insert(extension->id());
  }
}

void ToolbarActionsModel::IncognitoPopulate() {
  DCHECK(profile_->IsOffTheRecord());
  const ToolbarActionsModel* original_model =
      ToolbarActionsModel::Get(profile_->GetOriginalProfile());

  // Only extensions enabled in incognito mode are added to the incognito mode
  // toolbar.
  base::flat_set<ActionId> incognito_ids = original_model->action_ids_;
  base::EraseIf(incognito_ids, [this](const ActionId& id) {
    return !ShouldAddExtension(GetExtensionById(id));
  });
  action_ids_ = std::move(incognito_ids);
}

void ToolbarActionsModel::SetActionVisibility(const ActionId& action_id,
                                              bool is_now_visible) {
  if (is_now_visible && !HasAction(action_id)) {
    return;
  }
  DCHECK_NE(is_now_visible, IsActionPinned(action_id));
  DCHECK(!IsActionForcePinned(action_id));
  DCHECK(!profile_->IsOffTheRecord())
      << "Changing action pin state is disallowed in incognito.";

  auto stored_pinned_action_ids = extension_prefs_->GetPinnedExtensions();
  if (is_now_visible) {
    if (std::ranges::contains(stored_pinned_action_ids, action_id)) {
      return;
    }
    stored_pinned_action_ids.push_back(action_id);
  } else {
    if (std::erase(stored_pinned_action_ids, action_id) == 0) {
      return;
    }
  }
  extension_prefs_->SetPinnedExtensions(stored_pinned_action_ids);
  // The |pinned_action_ids_| should be updated as a result of updating the
  // preference.
  DCHECK(pinned_action_ids_ == GetFilteredPinnedActionIds());

  extension_action_dispatcher_->OnActionPinnedStateChanged(action_id,
                                                           is_now_visible);
}

const extensions::Extension* ToolbarActionsModel::GetExtensionById(
    const ActionId& action_id) const {
  return extension_registry_->enabled_extensions().GetByID(action_id);
}

std::vector<ToolbarActionsModel::ActionId>
ToolbarActionsModel::GetFilteredPinnedActionIds() const {
  // Force-pinned extensions should always be present in the output vector.
  extensions::ExtensionIdList pinned = extension_prefs_->GetPinnedExtensions();

  auto* management =
      extensions::ExtensionManagementFactory::GetForBrowserContext(profile_);
  // O(n^2), but there are typically very few force-pinned extensions.
  std::ranges::copy_if(management->GetForcePinnedList(),
                       std::back_inserter(pinned),
                       [&pinned](const std::string& id) {
                         return !std::ranges::contains(pinned, id);
                       });

  // TODO(pbos): Make sure that the pinned IDs are pruned from ExtensionPrefs on
  // startup so that we don't keep saving stale IDs.
  std::vector<ActionId> filtered_action_ids;
  base::flat_set<ActionId> seen_action_ids;
  for (auto& action_id : pinned) {
    if (HasAction(action_id) && seen_action_ids.insert(action_id).second) {
      filtered_action_ids.push_back(action_id);
    }
  }
  return filtered_action_ids;
}

void ToolbarActionsModel::NotifyToolbarActionUpdated(
    const ActionId& action_id) {
  if (!HasAction(action_id)) {
    return;
  }

  for (Observer& observer : observers_) {
    observer.OnToolbarActionUpdated(action_id);
  }
}

void ToolbarActionsModel::UpdateAndNotifyPinnedActionIdsChanged() {
  UpdatePinnedActionIds();
  NotifyPinnedActionIdsChanged();
}

void ToolbarActionsModel::UpdatePinnedActionIds() {
  // If extensions are not ready, defer to later `Populate()` call.
  if (!actions_initialized_) {
    return;
  }

  std::vector<ActionId> pinned_extensions = GetFilteredPinnedActionIds();
  if (pinned_extensions == pinned_action_ids_) {
    return;
  }

  pinned_action_ids_ = pinned_extensions;
}

void ToolbarActionsModel::NotifyPinnedActionIdsChanged() {
  for (Observer& observer : observers_) {
    observer.OnToolbarPinnedActionsChanged();
  }
}
