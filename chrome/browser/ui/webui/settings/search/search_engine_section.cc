// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/search/search_engine_section.h"

#include <algorithm>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/webui/settings/search/mojom/setting_id.mojom.h"
#include "chrome/browser/ui/webui/settings/search/settings_search_registry.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/grit/generated_resources.h"
#include "components/search_engines/search_engines_switches.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_service.h"

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
#include "base/functional/bind.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere/omnibox_everywhere_prefs.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/grit/branded_strings.h"
#include "components/prefs/pref_service.h"
#endif

namespace settings_search {

namespace {

using mojom::SettingId;

constexpr int kSearchBreadcrumbs[] = {IDS_SETTINGS_SEARCH};
constexpr int kSearchEnginesBreadcrumbs[] = {
    IDS_SETTINGS_SEARCH,
    IDS_SETTINGS_SEARCH_MANAGE_SEARCH_ENGINES_AND_SITE_SEARCH};

}  // namespace

SearchEngineSection::SearchEngineSection(SettingsSearchRegistry* registry,
                                         Profile* profile)
    : SettingsSection(registry) {
  CHECK(profile);
  RegisterSearchItems(profile);
}

SearchEngineSection::~SearchEngineSection() = default;

void SearchEngineSection::RegisterSearchItems(Profile* profile) {
  // Mirrors page_visibility.ts: the Search engine page is shown on all desktop
  // platforms, including ChromeOS and guest profiles.
  Page(registry(), chrome::kSearchSubPage, /*breadcrumb_ids=*/{})
      .Add(SettingId::kSearchEngine, IDS_SETTINGS_SEARCH,
           IDS_SETTINGS_TAG_SEARCH_ENGINE);

  Page search(registry(), chrome::kSearchSubPage, kSearchBreadcrumbs);
  search.Add(SettingId::kDefaultSearchEngine, IDS_SETTINGS_DEFAULT_SEARCH);

  // Mirrors search_page_index.html.ts: when kSearchSettingsUpdate is enabled,
  // shortcuts cards render directly on /search and the /searchEngines subpage
  // does not exist.
  if (base::FeatureList::IsEnabled(switches::kSearchSettingsUpdate)) {
    search.Add(SettingId::kSiteSearch, IDS_SETTINGS_SEARCH_ACTIVE_SHORTCUTS);
    search.Add(SettingId::kInactiveSearchShortcuts,
               IDS_SETTINGS_SEARCH_INACTIVE_SHORTCUTS);
    search.Add(SettingId::kActiveFeatureShortcuts,
               IDS_SETTINGS_SEARCH_EXTENSION_ENGINES_ACTIVE_SHORTCUTS);
    search.Add(SettingId::kInactiveFeatureShortcuts,
               IDS_SETTINGS_SEARCH_EXTENSION_ENGINES_INACTIVE_SHORTCUTS);
    search.Add(SettingId::kSearchEnginesKeyboardShortcut,
               IDS_SETTINGS_SEARCH_KEYBOARD_KEY_TITLE);
  } else {
    search.AddLink(SettingId::kManageSearchEngines,
                   chrome::kSearchEnginesSubPage,
                   IDS_SETTINGS_SEARCH_MANAGE_SEARCH_ENGINES_AND_SITE_SEARCH,
                   IDS_SETTINGS_TAG_MANAGE_SEARCH_ENGINES);

    Page search_engines(registry(), chrome::kSearchEnginesSubPage,
                        kSearchEnginesBreadcrumbs);
    search_engines.Add(SettingId::kSearchEnginesKeyboardShortcut,
                       IDS_SETTINGS_SEARCH_ENGINES_KEYBOARD_SHORTCUTS_TITLE);
    search_engines.Add(SettingId::kSearchEnginesList,
                       IDS_SETTINGS_SEARCH_ENGINES_SEARCH_ENGINES);
    search_engines.Add(SettingId::kSiteSearch,
                       IDS_SETTINGS_SEARCH_ENGINES_SITE_SEARCH);
    search_engines.Add(SettingId::kInactiveSearchShortcuts,
                       IDS_SETTINGS_SEARCH_ENGINES_INACTIVE_SHORTCUTS);

    if (TemplateURLService* service =
            TemplateURLServiceFactory::GetForProfile(profile)) {
      template_url_service_observation_.Observe(service);
      service->Load();
      UpdateSearchEngineExtensionsItem();
    }
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  // Mirrors loadTimeData "omniboxEverywhereSettingsEnabled".
  if (omnibox::IsOmniboxEverywhereEligible(profile)) {
    search.Add(SettingId::kOmniboxEverywhere,
               IDS_SETTINGS_OMNIBOX_EVERYWHERE_TOGGLE);
    PrefService* local_state = g_browser_process->local_state();
    CHECK(local_state);
    local_state_pref_registrar_.Init(local_state);
    local_state_pref_registrar_.Add(
        omnibox_everywhere::prefs::kOmniboxEverywhereEnabled,
        base::BindRepeating(&SearchEngineSection::UpdateOmniboxEverywhereItems,
                            base::Unretained(this)));
    UpdateOmniboxEverywhereItems();
  }
#endif
}

void SearchEngineSection::UpdateSearchEngineExtensionsItem() {
  TemplateURLService& service =
      CHECK_DEREF(template_url_service_observation_.GetSource());
  // Mirrors TemplateURLTableModel::Reload() and showExtensionsList_ in
  // search_engines_page.html.ts.
  const bool shown = std::ranges::any_of(
      service.GetTemplateURLs(), [&service](const TemplateURL* turl) {
        return turl->type() == TemplateURL::OMNIBOX_API_EXTENSION &&
               !service.ShowInDefaultList(turl) &&
               !service.HiddenFromLists(turl);
      });
  if (shown == search_engine_extensions_shown_) {
    return;
  }
  search_engine_extensions_shown_ = shown;
  if (!shown) {
    registry()->RemoveItem(SettingId::kSearchEngineExtensions);
    return;
  }
  Page search_engines(registry(), chrome::kSearchEnginesSubPage,
                      kSearchEnginesBreadcrumbs);
  search_engines.Add(SettingId::kSearchEngineExtensions,
                     IDS_SETTINGS_SEARCH_ENGINES_EXTENSION_ENGINES);
}

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
void SearchEngineSection::UpdateOmniboxEverywhereItems() {
  // Mirrors <cr-collapse ?opened="${this.isEnabled_}"> in
  // omnibox_everywhere_section.html.ts.
  const bool shown = local_state_pref_registrar_.prefs()->GetBoolean(
      omnibox_everywhere::prefs::kOmniboxEverywhereEnabled);
  if (shown == omnibox_everywhere_expanded_shown_) {
    return;
  }
  omnibox_everywhere_expanded_shown_ = shown;
  if (!shown) {
    registry()->RemoveItem(SettingId::kOmniboxEverywhereShortcut);
    registry()->RemoveItem(SettingId::kOmniboxEverywhereShowShortcuts);
    return;
  }
  Page search(registry(), chrome::kSearchSubPage, kSearchBreadcrumbs);
  search.Add(SettingId::kOmniboxEverywhereShortcut,
             IDS_SETTINGS_OMNIBOX_EVERYWHERE_SHORTCUT_TITLE);
  search.Add(SettingId::kOmniboxEverywhereShowShortcuts,
             IDS_SETTINGS_OMNIBOX_EVERYWHERE_SHOW_SHORTCUTS_TITLE);
}
#endif

void SearchEngineSection::OnTemplateURLServiceChanged() {
  UpdateSearchEngineExtensionsItem();
}

void SearchEngineSection::OnTemplateURLServiceShuttingDown() {
  template_url_service_observation_.Reset();
}

}  // namespace settings_search
