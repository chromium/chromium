// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/settings_sections.h"

#include <memory>
#include <vector>

#include "base/check.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webui/settings/search/ai_section.h"
#include "chrome/browser/ui/webui/settings/search/appearance_section.h"
#include "chrome/browser/ui/webui/settings/search/autofill_section.h"
#include "chrome/browser/ui/webui/settings/search/downloads_section.h"
#include "chrome/browser/ui/webui/settings/search/languages_section.h"
#include "chrome/browser/ui/webui/settings/search/on_startup_section.h"
#include "chrome/browser/ui/webui/settings/search/people_section.h"
#include "chrome/browser/ui/webui/settings/search/performance_section.h"
#include "chrome/browser/ui/webui/settings/search/privacy_section.h"
#include "chrome/browser/ui/webui/settings/search/reset_section.h"
#include "chrome/browser/ui/webui/settings/search/search_engine_section.h"
#include "chrome/browser/ui/webui/settings/search/security_section.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/browser/ui/webui/settings/search/site_settings_section.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "chrome/browser/ui/webui/settings/search/default_browser_section.h"
#include "chrome/browser/ui/webui/settings/search/system_section.h"
#endif

namespace settings_search {

std::vector<std::unique_ptr<SettingsSection>> CreateSettingsSections(
    SettingsSearchRegistry* registry,
    Profile* profile) {
  CHECK(registry);
  CHECK(profile);
  std::vector<std::unique_ptr<SettingsSection>> sections;
  sections.push_back(std::make_unique<AiSection>(registry, profile));
  sections.push_back(std::make_unique<AppearanceSection>(registry, profile));
  sections.push_back(std::make_unique<AutofillSection>(registry, profile));
#if !BUILDFLAG(IS_CHROMEOS)
  sections.push_back(
      std::make_unique<DefaultBrowserSection>(registry, profile));
#endif
  sections.push_back(std::make_unique<DownloadsSection>(registry, profile));
  sections.push_back(std::make_unique<LanguagesSection>(registry, profile));
  sections.push_back(std::make_unique<OnStartupSection>(registry, profile));
  sections.push_back(std::make_unique<PeopleSection>(registry, profile));
  sections.push_back(std::make_unique<PerformanceSection>(registry, profile));
  sections.push_back(std::make_unique<PrivacySection>(registry, profile));
  sections.push_back(std::make_unique<ResetSection>(registry, profile));
  sections.push_back(std::make_unique<SearchEngineSection>(registry, profile));
  sections.push_back(std::make_unique<SecuritySection>(registry, profile));
  sections.push_back(std::make_unique<SiteSettingsSection>(registry, profile));
#if !BUILDFLAG(IS_CHROMEOS)
  sections.push_back(std::make_unique<SystemSection>(registry, profile));
#endif
  return sections;
}

}  // namespace settings_search
