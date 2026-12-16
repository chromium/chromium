// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/side_panel/side_panel_prefs.h"

#include <optional>

#include "base/feature_list.h"
#include "base/i18n/rtl.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/side_panel/side_panel_entry_id.h"
#include "chrome/common/pref_names.h"
#include "chrome/grit/generated_resources.h"
#include "components/contextual_tasks/public/features.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "ui/actions/actions.h"
#include "ui/base/l10n/l10n_util.h"

#if !BUILDFLAG(IS_ANDROID)
// gn check does not evaluate the guard above, and these dependencies are only
// defined for non-Android.
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"  // nogncheck
#include "chrome/browser/ui/browser_actions.h"  // nogncheck crbug.com/428946261
#include "chrome/browser/ui/side_panel/side_panel_entry_key.h"
#include "chrome/common/chrome_features.h"     // nogncheck
#include "extensions/buildflags/buildflags.h"  // nogncheck

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/agents/agent_prefs.h"              // nogncheck
#include "chrome/common/extensions/api/agent/agent_info.h"  // nogncheck
#include "extensions/browser/extension_registry.h"          // nogncheck
#include "extensions/common/extension.h"                    // nogncheck
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#endif  // !BUILDFLAG(IS_ANDROID)

namespace side_panel_prefs {

void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterDictionaryPref(prefs::kSidePanelIdToWidth);

// TODO(crbug.com/489780965): Move policies over as features are implemented.
#if !BUILDFLAG(IS_ANDROID)
  // When in RTL mode, the side panel should default to the left of the screen.
  // Otherwise, the side panel should default to the right side of the screen.
  // TODO(dljames): Add enum values kAlternateSide / kDefaultSide that will
  // replace false and true respectively.
  registry->RegisterBooleanPref(prefs::kSidePanelHorizontalAlignment,
                                !base::i18n::IsRTL());
  registry->RegisterBooleanPref(prefs::kGoogleSearchSidePanelEnabled, true);

  base::DictValue alignment_overrides;
  alignment_overrides.Set(SidePanelEntryIdToString(SidePanelEntryId::kGlic),
                          !base::i18n::IsRTL());
  const bool contextual_tasks_alignment =
      base::FeatureList::IsEnabled(
          contextual_tasks::kContextualTasksSidePanelDefaultRight)
          ? !base::i18n::IsRTL()
          : base::i18n::IsRTL();
  alignment_overrides.Set(
      SidePanelEntryIdToString(SidePanelEntryId::kContextualTasks),
      contextual_tasks_alignment);
  registry->RegisterDictionaryPref(prefs::kSidePanelAlignmentOverrides,
                                   std::move(alignment_overrides));
#endif
}

base::ListValue GetConfigurableSidePanelAlignments(Profile* profile) {
  base::ListValue panels;
#if !BUILDFLAG(IS_ANDROID)
  BrowserWindowInterface* browser =
      ProfileBrowserCollection::GetForProfile(profile)->FindTabbedBrowser();
  if (!browser) {
    return panels;
  }

  BrowserActions* const browser_actions = BrowserActions::From(browser);
  actions::ActionItem* root_action_item =
      browser_actions ? browser_actions->root_action_item() : nullptr;

  const base::DictValue& overrides =
      profile->GetPrefs()->GetDict(prefs::kSidePanelAlignmentOverrides);

  for (auto item : overrides) {
    std::optional<SidePanelEntryId> id = SidePanelEntryIdFromString(item.first);

    if (!id.has_value()) {
      continue;
    }

    std::optional<actions::ActionId> action_id =
        SidePanelEntryIdToActionId(*id);
    if (!action_id.has_value()) {
      continue;
    }
    actions::ActionItem* action_item =
        actions::ActionManager::Get().FindAction(*action_id, root_action_item);
    bool is_configurable = false;
    switch (*id) {
      case SidePanelEntryId::kContextualTasks: {
        // `kActionSidePanelShowContextualTasks` visibility gates toolbar button
        // pinning (which requires sign-in). However, signed-out users can still
        // open the Contextual Tasks side panel via Lens side panel unification
        // and need to be able to configure its alignment in Settings.
        auto* manager =
            contextual_tasks::ContextualTasksEligibilityManager::GetForProfile(
                profile);
        is_configurable =
            action_item && manager && manager->IsSidePanelAvailable();
        break;
      }
      default:
        is_configurable = action_item && action_item->GetVisible();
        break;
    }
    if (!is_configurable) {
      continue;
    }

    base::DictValue panel_data;
    panel_data.Set("id", item.first);

    std::u16string label;
    // By default use the ActionItem text for the label, but features can
    // override that here.
    switch (*id) {
      case SidePanelEntryId::kContextualTasks:
        label = l10n_util::GetStringUTF16(
            IDS_SETTINGS_SIDE_PANEL_ALIGNMENT_CONTEXTUAL_TASKS_GOOGLE_SEARCH);
        break;
      default:
        label = std::u16string(action_item->GetText());
        break;
    }
    panel_data.Set("label", label);
    panels.Append(std::move(panel_data));
  }
#endif
  return panels;
}

#if !BUILDFLAG(IS_ANDROID)
bool IsSidePanelRightAligned(const PrefService& pref_service,
                             SidePanelEntryId entry_id) {
  const base::DictValue& overrides =
      pref_service.GetDict(prefs::kSidePanelAlignmentOverrides);
  if (std::optional<bool> override_value =
          overrides.FindBool(SidePanelEntryIdToString(entry_id))) {
    return *override_value;
  }
  return pref_service.GetBoolean(prefs::kSidePanelHorizontalAlignment);
}

bool IsSidePanelRightAligned(
    Profile& profile,
    const std::optional<SidePanelEntryKey>& entry_key) {
  const PrefService& pref_service = *profile.GetPrefs();
  if (!entry_key.has_value()) {
    return pref_service.GetBoolean(prefs::kSidePanelHorizontalAlignment);
  }
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  if (entry_key->id() == SidePanelEntryId::kExtension &&
      entry_key->extension_id().has_value() && profile.IsRegularProfile() &&
      base::FeatureList::IsEnabled(features::kAgents)) {
    const auto* registry = extensions::ExtensionRegistry::Get(&profile);
    const extensions::Extension* extension =
        registry
            ? registry->enabled_extensions().GetByID(*entry_key->extension_id())
            : nullptr;
    if (extension && extensions::AgentInfo::IsAgent(*extension)) {
      switch (agents::prefs::GetLeftClickAction(&pref_service)) {
        case agents::prefs::LeftClickAction::kChatAboutCurrentTabLeft:
          return false;
        case agents::prefs::LeftClickAction::kChatAboutCurrentTabRight:
          return true;
        case agents::prefs::LeftClickAction::kOpenFlyout:
        case agents::prefs::LeftClickAction::kNewFullScreenChat:
          // Default agent extension side panels to the leading edge (left in
          // LTR, right in RTL).
          return base::i18n::IsRTL();
      }
    }
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  return IsSidePanelRightAligned(pref_service, entry_key->id());
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace side_panel_prefs
