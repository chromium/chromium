// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SEARCH_ENGINE_SECTION_H_
#define CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SEARCH_ENGINE_SECTION_H_

#include "base/scoped_observation.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webui/settings/search/settings_section.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_service_observer.h"

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
#include "components/prefs/pref_change_registrar.h"
#endif

class Profile;

namespace settings_search {

// Searchable settings on the Search engine page and its Manage search engines
// and site search subpage. Each item is registered under the same conditions
// that show its control on the page.
class SearchEngineSection : public SettingsSection,
                            public TemplateURLServiceObserver {
 public:
  // `registry` must be non-null and outlive this; `profile` must be non-null
  // and is only used during construction.
  SearchEngineSection(SettingsSearchRegistry* registry, Profile* profile);
  SearchEngineSection(const SearchEngineSection&) = delete;
  SearchEngineSection& operator=(const SearchEngineSection&) = delete;
  ~SearchEngineSection() override;

 private:
  void RegisterSearchItems(Profile* profile);

  // "Extensions" on /searchEngines is shown only when at least one visible
  // omnibox API extension engine exists.
  void UpdateSearchEngineExtensionsItem();

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  // The shortcut and show-shortcuts controls inside Omnibox Everywhere are
  // collapsed while the local-state toggle pref is off.
  void UpdateOmniboxEverywhereItems();
#endif

  // TemplateURLServiceObserver:
  void OnTemplateURLServiceChanged() override;
  void OnTemplateURLServiceShuttingDown() override;

  base::ScopedObservation<TemplateURLService, TemplateURLServiceObserver>
      template_url_service_observation_{this};
  bool search_engine_extensions_shown_ = false;
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  PrefChangeRegistrar local_state_pref_registrar_;
  bool omnibox_everywhere_expanded_shown_ = false;
#endif
};

}  // namespace settings_search

#endif  // CHROME_BROWSER_UI_WEBUI_SETTINGS_SEARCH_SEARCH_ENGINE_SECTION_H_
