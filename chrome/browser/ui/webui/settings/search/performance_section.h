// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PERFORMANCE_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PERFORMANCE_SECTION_H_

#include "base/scoped_observation.h"
#include "chrome/browser/performance_manager/public/user_tuning/battery_saver_mode_manager.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"

class Profile;

namespace settings_search {

// Searchable settings on the Performance page. Each item is registered under
// the same conditions that show its control on the page.
class PerformanceSection : public SettingsSection,
                           public performance_manager::user_tuning::
                               BatterySaverModeManager::Observer {
 public:
  // `registry` must be non-null and outlive this; `profile` must be non-null
  // and is only used during construction.
  PerformanceSection(SettingsSearchRegistry* registry, Profile* profile);
  PerformanceSection(const PerformanceSection&) = delete;
  PerformanceSection& operator=(const PerformanceSection&) = delete;
  ~PerformanceSection() override;

 private:
  void RegisterSearchItems(Profile* profile);

  // Adds or removes the Energy Saver item to match whether the Performance
  // page shows the Power section.
  void UpdateEnergySaverItem(bool device_has_battery);

  // performance_manager::user_tuning::BatterySaverModeManager::Observer:
  void OnDeviceHasBatteryChanged(bool device_has_battery) override;
  void OnBatterySaverModeManagerDestroyed() override;

  base::ScopedObservation<
      performance_manager::user_tuning::BatterySaverModeManager,
      performance_manager::user_tuning::BatterySaverModeManager::Observer>
      battery_saver_observation_{this};
  bool energy_saver_shown_ = false;
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_PERFORMANCE_SECTION_H_
