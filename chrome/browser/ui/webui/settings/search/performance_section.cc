// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/performance_section.h"

#include "base/check.h"
#include "base/feature_list.h"
#include "chrome/browser/performance_manager/public/user_tuning/battery_saver_mode_manager.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_tuning_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "third_party/blink/public/common/features_generated.h"

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kPerformanceBreadcrumbs[] = {IDS_SETTINGS_PERFORMANCE_PAGE_TITLE};

SettingId EnergySaverSettingId() {
  // Mirrors loadTimeData "isBatterySaverModeManagedByOS" in
  // battery_page.html.ts.
  return performance_manager::user_tuning::IsBatterySaverModeManagedByOS()
             ? SettingId::kOpenChromeOsEnergySaver
             : SettingId::kEnergySaver;
}

}  // namespace

PerformanceSection::PerformanceSection(SettingsSearchRegistry* registry,
                                       Profile* profile)
    : SettingsSection(registry) {
  CHECK(profile);
  RegisterSearchItems(profile);
}

PerformanceSection::~PerformanceSection() = default;

void PerformanceSection::RegisterSearchItems(Profile* profile) {
  // Mirrors page_visibility.ts: guests don't get the Performance page on any
  // platform (including ChromeOS).
  if (settings_utils::IsGuest(profile)) {
    return;
  }

  Page(registry(), chrome::kPerformanceSubPage, /*breadcrumb_ids=*/{})
      .Add(SettingId::kPerformance, IDS_SETTINGS_PERFORMANCE_PAGE_TITLE,
           IDS_SETTINGS_TAG_PERFORMANCE);

  Page performance(registry(), chrome::kPerformanceSubPage,
                   kPerformanceBreadcrumbs);
  performance.Add(
      SettingId::kPerformanceIssueAlerts,
      IDS_SETTINGS_PERFORMANCE_INTERVENTION_NOTIFICATION_ENABLED_LABEL,
      IDS_SETTINGS_TAG_PERFORMANCE_ISSUE_ALERTS);
  performance.Add(SettingId::kInactiveTabsAppearance,
                  IDS_SETTINGS_PERFORMANCE_DISCARD_RING_TREATMENT_ENABLED_LABEL,
                  IDS_SETTINGS_TAG_INACTIVE_TABS_APPEARANCE);
  performance.Add(SettingId::kAlwaysKeepSitesActive,
                  IDS_SETTINGS_PERFORMANCE_TAB_DISCARDING_EXCEPTIONS_HEADER);
  // Mirrors loadTimeData "showHoverCardImagesOption".
  if (base::FeatureList::IsEnabled(features::kTabHoverCardImages)) {
    performance.Add(SettingId::kShowTabPreviewImages,
                    IDS_SETTINGS_SHOW_HOVER_CARD_IMAGES,
                    IDS_SETTINGS_TAG_SHOW_TAB_PREVIEW_IMAGES);
  }
  performance.Add(SettingId::kShowTabMemoryUsage,
                  IDS_SETTINGS_SHOW_HOVER_CARD_MEMORY_USAGE,
                  IDS_SETTINGS_TAG_SHOW_TAB_MEMORY_USAGE);
  performance.Add(SettingId::kMemorySaver,
                  IDS_SETTINGS_PERFORMANCE_MEMORY_SAVER_MODE_SETTING,
                  IDS_SETTINGS_TAG_MEMORY_SAVER);
  performance.Add(SettingId::kPreloadPages, IDS_SETTINGS_PRELOAD_PAGES_TITLE,
                  IDS_SETTINGS_TAG_PRELOAD_PAGES);
  // Mirrors loadTimeData "cpuPerformanceEnabled".
  if (base::FeatureList::IsEnabled(blink::features::kCpuPerformance)) {
    performance.Add(SettingId::kOverrideCpuPerformanceTier,
                    IDS_SETTINGS_CPU_PERFORMANCE_OVERRIDE_TITLE);
  }

  // Mirrors performance_page_index.ts: the Power section is shown only when
  // the device has a battery, which BatterySaverModeManager may determine
  // asynchronously.
  auto* manager =
      performance_manager::user_tuning::BatterySaverModeManager::GetInstance();
  battery_saver_observation_.Observe(manager);
  UpdateEnergySaverItem(manager->DeviceHasBattery());
}

void PerformanceSection::UpdateEnergySaverItem(bool device_has_battery) {
  if (device_has_battery == energy_saver_shown_) {
    return;
  }
  energy_saver_shown_ = device_has_battery;
  const SettingId id = EnergySaverSettingId();
  if (!device_has_battery) {
    registry()->RemoveItem(id);
    return;
  }
  Page performance(registry(), chrome::kPerformanceSubPage,
                   kPerformanceBreadcrumbs);
  performance.Add(id, IDS_SETTINGS_PERFORMANCE_BATTERY_SAVER_MODE_SETTING,
                  IDS_SETTINGS_TAG_ENERGY_SAVER);
}

void PerformanceSection::OnDeviceHasBatteryChanged(bool device_has_battery) {
  UpdateEnergySaverItem(device_has_battery);
}

void PerformanceSection::OnBatterySaverModeManagerDestroyed() {
  battery_saver_observation_.Reset();
}

}  // namespace settings_search
