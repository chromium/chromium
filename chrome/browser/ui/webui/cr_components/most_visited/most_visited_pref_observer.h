// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_MOST_VISITED_MOST_VISITED_PREF_OBSERVER_H_
#define CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_MOST_VISITED_MOST_VISITED_PREF_OBSERVER_H_

#include <string_view>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "components/prefs/pref_change_registrar.h"

class MostVisitedHandler;
class PrefRegistrySimple;
class PrefService;
class Profile;

// Manages and observes 1P preferences (custom links, enterprise shortcuts,
// visibility) for MostVisitedHandler. Used by 1P surfaces (NewTabPageUI,
// OmniboxEverywhereUI) so 3P surfaces (NewTabPageThirdPartyUI) remain isolated.
class MostVisitedPrefObserver final {
 public:
  using IsShortcutsVisibleCallback = base::RepeatingCallback<bool(Profile*)>;

  // `profile` and `handler` must be non-null and outlive this observer.
  MostVisitedPrefObserver(Profile* profile, MostVisitedHandler* handler);
  // Additionally observes `extra_visibility_pref` (if non-empty) and computes
  // shortcuts visibility with `is_shortcuts_visible` (re-evaluated on both
  // visibility and tile-type pref changes). `profile` and `handler` must be
  // non-null and outlive this observer. A null `is_shortcuts_visible` falls
  // back to `ntp_prefs::kNtpShortcutsVisible` and requires
  // `extra_visibility_pref` to be empty.
  MostVisitedPrefObserver(Profile* profile,
                          MostVisitedHandler* handler,
                          std::string_view extra_visibility_pref,
                          IsShortcutsVisibleCallback is_shortcuts_visible);
  MostVisitedPrefObserver(const MostVisitedPrefObserver&) = delete;
  MostVisitedPrefObserver& operator=(const MostVisitedPrefObserver&) = delete;
  ~MostVisitedPrefObserver();

  static void RegisterProfilePrefs(PrefRegistrySimple* registry);
  static void ResetProfilePrefs(PrefService* prefs);
  static void MigrateDeprecatedUseMostVisitedTilesPref(PrefService* prefs);
  static void MigrateDeprecatedShortcutsTypePref(PrefService* prefs);

 private:
  bool IsShortcutsVisible() const;
  void UpdateMostVisitedTileTypes();
  void OnTileTypesChanged();
  void OnTilesVisibilityPrefChanged();
  void OnEnterpriseShortcutsPolicyChanged();
  void MaybeEnableEnterpriseShortcutsVisibility();

  const raw_ptr<Profile> profile_;
  const raw_ptr<MostVisitedHandler> handler_;
  const IsShortcutsVisibleCallback is_shortcuts_visible_;
  PrefChangeRegistrar pref_change_registrar_;
};

#endif  // CHROME_BROWSER_UI_WEBUI_CR_COMPONENTS_MOST_VISITED_MOST_VISITED_PREF_OBSERVER_H_
