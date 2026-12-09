// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/performance_section.h"

#include "base/check.h"
#include "base/feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/settings_utils.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "third_party/blink/public/common/features_generated.h"

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kPerformanceBreadcrumbs[] = {IDS_SETTINGS_PERFORMANCE_PAGE_TITLE};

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
      IDS_SETTINGS_PERFORMANCE_INTERVENTION_NOTIFICATION_ENABLED_LABEL);
  performance.Add(
      SettingId::kInactiveTabsAppearance,
      IDS_SETTINGS_PERFORMANCE_DISCARD_RING_TREATMENT_ENABLED_LABEL);
  performance.Add(SettingId::kAlwaysKeepSitesActive,
                  IDS_SETTINGS_PERFORMANCE_TAB_DISCARDING_EXCEPTIONS_HEADER);
  // Mirrors loadTimeData "showHoverCardImagesOption".
  if (base::FeatureList::IsEnabled(features::kTabHoverCardImages)) {
    performance.Add(SettingId::kShowTabPreviewImages,
                    IDS_SETTINGS_SHOW_HOVER_CARD_IMAGES);
  }
  performance.Add(SettingId::kShowTabMemoryUsage,
                  IDS_SETTINGS_SHOW_HOVER_CARD_MEMORY_USAGE);
  performance.Add(SettingId::kMemorySaver,
                  IDS_SETTINGS_PERFORMANCE_MEMORY_SAVER_MODE_SETTING,
                  IDS_SETTINGS_TAG_MEMORY_SAVER);
  performance.Add(SettingId::kPreloadPages, IDS_SETTINGS_PRELOAD_PAGES_TITLE);
  // Mirrors loadTimeData "cpuPerformanceEnabled".
  if (base::FeatureList::IsEnabled(blink::features::kCpuPerformance)) {
    performance.Add(SettingId::kOverrideCpuPerformanceTier,
                    IDS_SETTINGS_CPU_PERFORMANCE_OVERRIDE_TITLE);
  }
}

}  // namespace settings_search
