// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_prefs.h"

#include <algorithm>

#include "base/i18n/rtl.h"
#include "components/pref_registry/pref_registry_syncable.h"
#include "components/prefs/pref_service.h"

namespace agents::prefs {

void RegisterProfilePrefs(user_prefs::PrefRegistrySyncable* registry) {
  registry->RegisterBooleanPref(kAgentsAutoApprovePermissions, false);
  registry->RegisterIntegerPref(kAgentsEntryPointPosition,
                                static_cast<int>(kDefaultEntryPointPosition));
  registry->RegisterIntegerPref(kAgentsLeftClickAction,
                                static_cast<int>(kDefaultLeftClickAction));
  registry->RegisterIntegerPref(kAgentsHoverBehavior,
                                static_cast<int>(kDefaultHoverBehavior));
  registry->RegisterIntegerPref(kAgentsHoverDelayMs, kDefaultHoverDelayMs);
  registry->RegisterIntegerPref(kAgentsFlyoutContent,
                                static_cast<int>(kDefaultFlyoutContent));
  registry->RegisterBooleanPref(kAgentsSidePanelRightAligned,
                                GetDefaultSidePanelRightAligned());
  registry->RegisterIntegerPref(kAgentsTabIndicatorStyle,
                                static_cast<int>(kDefaultTabIndicatorStyle));
}

EntryPointPosition GetEntryPointPosition(const PrefService* prefs) {
  if (!prefs) {
    return kDefaultEntryPointPosition;
  }
  const int value = prefs->GetInteger(kAgentsEntryPointPosition);
  if (value < 0 || value > static_cast<int>(EntryPointPosition::kMaxValue)) {
    return kDefaultEntryPointPosition;
  }
  return static_cast<EntryPointPosition>(value);
}

LeftClickAction GetLeftClickAction(const PrefService* prefs) {
  if (!prefs) {
    return kDefaultLeftClickAction;
  }
  const int value = prefs->GetInteger(kAgentsLeftClickAction);
  if (value < 0 || value > static_cast<int>(LeftClickAction::kMaxValue)) {
    return kDefaultLeftClickAction;
  }
  return static_cast<LeftClickAction>(value);
}

HoverBehavior GetHoverBehavior(const PrefService* prefs) {
  if (!prefs) {
    return kDefaultHoverBehavior;
  }
  const int value = prefs->GetInteger(kAgentsHoverBehavior);
  if (value < 0 || value > static_cast<int>(HoverBehavior::kMaxValue)) {
    return kDefaultHoverBehavior;
  }
  return static_cast<HoverBehavior>(value);
}

TabIndicatorStyle GetTabIndicatorStyle(const PrefService* prefs) {
  if (!prefs) {
    return kDefaultTabIndicatorStyle;
  }
  const int value = prefs->GetInteger(kAgentsTabIndicatorStyle);
  if (value < 0 || value > static_cast<int>(TabIndicatorStyle::kMaxValue)) {
    return kDefaultTabIndicatorStyle;
  }
  return static_cast<TabIndicatorStyle>(value);
}

FlyoutContent GetFlyoutContent(const PrefService* prefs) {
  if (!prefs) {
    return kDefaultFlyoutContent;
  }
  const int value = prefs->GetInteger(kAgentsFlyoutContent);
  if (value < 0 || value > static_cast<int>(FlyoutContent::kMaxValue)) {
    return kDefaultFlyoutContent;
  }
  return static_cast<FlyoutContent>(value);
}

base::TimeDelta GetHoverDelay(const PrefService* prefs) {
  if (!prefs) {
    return base::Milliseconds(kDefaultHoverDelayMs);
  }
  const int delay_ms =
      std::clamp(prefs->GetInteger(kAgentsHoverDelayMs), 0, kMaxHoverDelayMs);
  return base::Milliseconds(delay_ms);
}

bool GetDefaultSidePanelRightAligned() {
  return base::i18n::IsRTL();
}

bool IsSidePanelRightAligned(const PrefService* prefs) {
  if (!prefs || !prefs->HasPrefPath(kAgentsSidePanelRightAligned)) {
    return GetDefaultSidePanelRightAligned();
  }
  return prefs->GetBoolean(kAgentsSidePanelRightAligned);
}

}  // namespace agents::prefs
