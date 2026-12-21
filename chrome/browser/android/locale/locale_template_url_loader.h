// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_LOCALE_LOCALE_TEMPLATE_URL_LOADER_H_
#define CHROME_BROWSER_ANDROID_LOCALE_LOCALE_TEMPLATE_URL_LOADER_H_

#include <memory>
#include <string>
#include <vector>

#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/scoped_observation.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "components/search_engines/template_url.h"

class TemplateURLService;

class LocaleTemplateUrlLoader : public ProfileObserver {
 public:
  LocaleTemplateUrlLoader(const std::string& locale,
                          TemplateURLService* service,
                          Profile* profile);
  bool LoadTemplateUrls();
  void RemoveTemplateUrls();
  // Overrides the default search provider to the designated special-locale
  // engine when Google is currently the default and user-modifiable. Returns
  // whether the effective default search provider was changed.
  bool OverrideDefaultSearchProvider();

  // Reverts the default search provider back to Google when the designated
  // special-locale engine is currently the default and user-modifiable.
  // Returns whether the effective default search provider was changed.
  bool SetGoogleAsDefaultSearch();

  LocaleTemplateUrlLoader(const LocaleTemplateUrlLoader&) = delete;
  LocaleTemplateUrlLoader& operator=(const LocaleTemplateUrlLoader&) = delete;

  ~LocaleTemplateUrlLoader() override;

  // ProfileObserver overrides.
  void OnProfileWillBeDestroyed(Profile* profile) override;

 protected:
  virtual std::vector<std::unique_ptr<TemplateURLData>>
  GetLocalPrepopulatedEngines();
  virtual int GetDesignatedSearchEngineForChina();

 private:
  FRIEND_TEST_ALL_PREFIXES(LocaleTemplateUrlLoaderTest,
                           GetLocalPrepopulatedEngines);
  FRIEND_TEST_ALL_PREFIXES(LocaleTemplateUrlLoaderTest,
                           OnProfileWillBeDestroyed);

  // Switches the default search provider from the prepopulated engine with
  // `expected_id` to `target_id` when the current default matches
  // `expected_id`, `target_id` is present, and the user can modify it. Returns
  // whether the effective default search provider matches `target_id`
  // afterward.
  bool SwitchDefaultSearchProvider(int expected_id, int target_id);

  std::string locale_;

  // Tracks all local search engines that were added to TURL service.
  std::vector<int> prepopulate_ids_;

  // Pointer to the TemplateUrlService for the main profile.
  raw_ptr<TemplateURLService> template_url_service_;

  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
};

#endif  // CHROME_BROWSER_ANDROID_LOCALE_LOCALE_TEMPLATE_URL_LOADER_H_
