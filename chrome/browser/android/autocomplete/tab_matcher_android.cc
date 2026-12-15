// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/autocomplete/tab_matcher_android.h"

#include <string>
#include <utility>
#include <vector>

#include "base/android/device_info.h"
#include "base/android/jni_array.h"
#include "base/android/scoped_java_ref.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/flat_map.h"
#include "base/feature_list.h"
#include "base/memory/raw_ptr.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/android/tab_android_user_data.h"
#include "chrome/browser/flags/android/chrome_session_state.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_jni_bridge.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/page_classification_functions.h"
#include "components/omnibox/browser/tab_matcher.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search_engines/template_url_service.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "third_party/jni_zero/default_conversions.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/ui/android/omnibox/jni_headers/ChromeAutocompleteProviderClient_jni.h"

namespace {

GURL ComputeStrippedURL(const GURL& url,
                        const TemplateURLService* template_url_service) {
  if (!url.is_valid()) {
    return GURL();
  }
  // Use a blank input as the stripped URL will be reused with other inputs.
  // Also keep the search intent params. Otherwise, this can result in over
  // triggering of the Switch to Tab action on plain-text suggestions for open
  // entity SRPs, or vice versa, on entity suggestions for open plain-text SRPs.
  return AutocompleteMatch::GURLToStrippedGURL(
      url, AutocompleteInput(), template_url_service, std::u16string(),
      /*keep_search_intent_params=*/true);
}

class AutocompleteClientWebContentsUserData
    : public content::WebContentsUserData<
          AutocompleteClientWebContentsUserData> {
 public:
  ~AutocompleteClientWebContentsUserData() override = default;

  const GURL& GetStrippedURL(const GURL& current_url,
                             const TemplateURLService* template_url_service) {
    if (cached_url_ != current_url) {
      cached_url_ = current_url;
      stripped_url_ = ComputeStrippedURL(current_url, template_url_service);
    }
    return stripped_url_;
  }

 private:
  explicit AutocompleteClientWebContentsUserData(
      content::WebContents* web_contents)
      : content::WebContentsUserData<AutocompleteClientWebContentsUserData>(
            *web_contents) {}
  friend class content::WebContentsUserData<
      AutocompleteClientWebContentsUserData>;

  GURL cached_url_;
  GURL stripped_url_;

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};
WEB_CONTENTS_USER_DATA_KEY_IMPL(AutocompleteClientWebContentsUserData);

class AutocompleteClientTabAndroidUserData
    : public TabAndroidUserData<AutocompleteClientTabAndroidUserData> {
 public:
  ~AutocompleteClientTabAndroidUserData() override = default;

  const GURL& GetStrippedURL() const { return stripped_url_; }

  bool IsInitialized() const { return initialized_; }

  const GURL& GetStrippedURLForURL(
      const GURL& current_url,
      const TemplateURLService* template_url_service) {
    if (!initialized_ || cached_url_ != current_url) {
      initialized_ = true;
      cached_url_ = current_url;
      stripped_url_ = ComputeStrippedURL(current_url, template_url_service);
    }
    return stripped_url_;
  }

 private:
  explicit AutocompleteClientTabAndroidUserData(TabAndroid* tab) {}
  friend class TabAndroidUserData<AutocompleteClientTabAndroidUserData>;

  bool initialized_ = false;
  GURL cached_url_;
  GURL stripped_url_;

  TAB_ANDROID_USER_DATA_KEY_DECL();
};
TAB_ANDROID_USER_DATA_KEY_IMPL(AutocompleteClientTabAndroidUserData)

const GURL& GetStrippedURLForTab(
    TabAndroid* tab,
    const GURL* pending_url,
    const TemplateURLService* template_url_service) {
  if (pending_url) {
    // Tabs with pending LoadUrlParams (e.g. lazy background tabs with an
    // unnavigated WebContents or synced tabs updated via
    // discardAndAppendPendingNavigation()) take precedence over
    // WebContents::GetLastCommittedURL(), matching TabImpl#getUrl().
    AutocompleteClientTabAndroidUserData::CreateForTabAndroid(tab);
    AutocompleteClientTabAndroidUserData* user_data =
        AutocompleteClientTabAndroidUserData::FromTabAndroid(tab);
    CHECK(user_data);
    return user_data->GetStrippedURLForURL(*pending_url, template_url_service);
  }

  if (content::WebContents* web_contents = tab->web_contents()) {
    AutocompleteClientWebContentsUserData* user_data =
        AutocompleteClientWebContentsUserData::FromWebContents(web_contents);
    if (!user_data) {
      // Discard any unloaded/pending-load tab cache once a live WebContents
      // without pending LoadUrlParams takes over.
      tab->RemoveUserData(AutocompleteClientTabAndroidUserData::UserDataKey());
      AutocompleteClientWebContentsUserData::CreateForWebContents(web_contents);
      user_data =
          AutocompleteClientWebContentsUserData::FromWebContents(web_contents);
      CHECK(user_data);
    }

    // Cache the stripped URL keyed on the tab's current committed URL so
    // standard navigations as well as replace-entry navigations
    // (history.replaceState() / location.replace(), where
    // GetLastCommittedEntryIndex() does not change) stay accurate without
    // crossing JNI to read TabImpl.getUrl(). Reading GetLastCommittedURL()
    // matches TabMatcherDesktop and intentionally ignores uncommitted/pending
    // loads.
    return user_data->GetStrippedURL(web_contents->GetLastCommittedURL(),
                                     template_url_service);
  }

  // Browser did not load the tab yet after Chrome started. To avoid
  // reloading WebContents, cache the stripped URL on TabAndroid until
  // WebContents is initialized.
  AutocompleteClientTabAndroidUserData::CreateForTabAndroid(tab);
  AutocompleteClientTabAndroidUserData* user_data =
      AutocompleteClientTabAndroidUserData::FromTabAndroid(tab);
  CHECK(user_data);
  if (!user_data->IsInitialized()) {
    return user_data->GetStrippedURLForURL(tab->GetURL(), template_url_service);
  }
  return user_data->GetStrippedURL();
}
}  // namespace

TabMatcherAndroid::EligibleTabs::EligibleTabs() = default;
TabMatcherAndroid::EligibleTabs::~EligibleTabs() = default;
TabMatcherAndroid::EligibleTabs::EligibleTabs(EligibleTabs&&) noexcept =
    default;
TabMatcherAndroid::EligibleTabs& TabMatcherAndroid::EligibleTabs::operator=(
    EligibleTabs&&) = default;

TabMatcherAndroid::TabMatcherAndroid(
    const TemplateURLService* template_url_service,
    Profile* profile,
    WebContentsGetter web_contents_getter)
    : template_url_service_{template_url_service},
      profile_{profile},
      web_contents_getter_{std::move(web_contents_getter)} {}

TabMatcherAndroid::~TabMatcherAndroid() = default;

bool TabMatcherAndroid::IsTabOpenWithURL(const GURL& url,
                                         const AutocompleteInput* input) const {
  CHECK(input, base::NotFatalUntil::M161);
  const AutocompleteInput empty_input;
  if (!input)
    input = &empty_input;

  // Use a blank input as the stripped URL will be reused with other inputs.
  // Also keep the search intent params. Otherwise, this can result in over
  // triggering of the Switch to Tab action on plain-text suggestions for
  // open entity SRPs, or vice versa, on entity suggestions for open plain-text
  // SRPs.
  const GURL stripped_url = AutocompleteMatch::GURLToStrippedGURL(
      url, *input, template_url_service_, /*keyword=*/std::u16string(),
      /*keep_search_intent_params=*/true);
  const auto all_tabs = GetAllHiddenAndNonCCTTabInfos(input);
  return all_tabs.find(stripped_url) != all_tabs.end();
}

void TabMatcherAndroid::FindMatchingTabs(GURLToTabInfoMap* map,
                                         const AutocompleteInput* input) const {
  CHECK(map, base::NotFatalUntil::M161);
  CHECK(input, base::NotFatalUntil::M161);
  const AutocompleteInput empty_input;
  if (!input)
    input = &empty_input;

  auto all_tabs = GetAllHiddenAndNonCCTTabInfos(input);

  for (auto& gurl_to_tab_info : *map) {
    const GURL stripped_url = AutocompleteMatch::GURLToStrippedGURL(
        gurl_to_tab_info.first, *input, template_url_service_,
        /*keyword=*/std::u16string(),
        /*keep_search_intent_params=*/true);
    auto found_tab = all_tabs.find(stripped_url);
    if (found_tab != all_tabs.end()) {
      gurl_to_tab_info.second = found_tab->second;
    }
  }
}

std::vector<TabMatcher::TabWrapper> TabMatcherAndroid::GetOpenTabs(
    const AutocompleteInput* input,
    bool unused_exclude_active_tab) const {
  std::vector<TabMatcher::TabWrapper> open_tabs;
  EligibleTabs eligible_tabs = GetOpenAndroidTabs(input);
  for (TabAndroid* open_tab : eligible_tabs.tabs) {
    if (!open_tab) {
      continue;
    }
    open_tabs.emplace_back(open_tab->GetTitle(), open_tab->GetURL(),
                           open_tab->GetLastShownTimestamp());
  }

  return open_tabs;
}

TabMatcherAndroid::EligibleTabs TabMatcherAndroid::GetOpenAndroidTabs(
    const AutocompleteInput* input) const {
  using chrome::android::ActivityType;
  static const bool is_desktop = base::android::device_info::is_desktop();
  // Collect tab models that host tabs eligible for SwitchToTab.
  // Ignore:
  // - tab models for not matching profile (eg. incognito vs non-incognito)
  // - custom and trusted tabs.
  std::vector<TabModel*> tab_models;
  TabModelList::ForEach(profile_, [&](TabModel* model) {
    auto type = model->activity_type();
    if (type == ActivityType::kCustomTab ||
        type == ActivityType::kTrustedWebActivity) {
      return true;
    }

    // Ignore tab models for closed/persisted windows (headless) on Desktop
    // Android.
    if (is_desktop &&
        model->GetTabModelType() == TabModel::TabModelType::kHeadless) {
      return true;
    }

    tab_models.push_back(model);
    return true;
  });

  CHECK(input);
  if (omnibox::IsAndroidHubOrTabSearch(input->current_page_classification()) &&
      profile_->IsRegularProfile()) {
    TabModel* archived_tab_model = TabModelList::GetArchivedTabModel(profile_);
    if (archived_tab_model) {
      tab_models.push_back(archived_tab_model);
    }
  }

  // Short circuit in the event we have no tab models hosting eligible tabs.
  if (tab_models.size() == 0) {
    return EligibleTabs();
  }

  // Create and populate an array of Java TabModels.
  // The most expensive series of calls that reach to Java for every single tab
  // at least once start here and span until the end of this method.
  JNIEnv* env = base::android::AttachCurrentThread();
  jclass tab_model_clazz = TabModelJniBridge::GetClazz(env);
  auto j_tab_model_array = jni_zero::AdoptRef(
      env, env->NewObjectArray(tab_models.size(), tab_model_clazz, nullptr));
  // Get all the hidden and non CCT tabs. Filter the tabs in CCT tabmodel first.
  for (size_t i = 0; i < tab_models.size(); ++i) {
    env->SetObjectArrayElement(j_tab_model_array.obj(), i,
                               tab_models[i]->GetJavaObject().obj());
  }

  // Retrieve all Tabs associated with previously built TabModels array.
  int active_tab_id = TabAndroid::kInvalidTabId;
  if (web_contents_getter_) {
    content::WebContents* active_web_contents = web_contents_getter_.Run();
    if (active_web_contents) {
      TabAndroid* active_tab = TabAndroid::FromWebContents(active_web_contents);
      if (active_tab) {
        active_tab_id = active_tab->GetAndroidId();
      }
    }
  }

  base::android::ScopedJavaLocalRef<jobject> j_eligible_tabs =
      Java_ChromeAutocompleteProviderClient_getAllEligibleTabs(
          env, j_tab_model_array, input->current_page_classification(),
          active_tab_id);
  if (!j_eligible_tabs) {
    return EligibleTabs();
  }

  EligibleTabs result;
  std::vector<TabAndroid*> raw_tabs =
      Java_EligibleTabs_getTabs(env, j_eligible_tabs);
  result.tabs.assign(raw_tabs.begin(), raw_tabs.end());

  if (Java_EligibleTabs_hasPendingLoadTabs(env, j_eligible_tabs)) {
    std::vector<TabAndroid*> pending_tabs =
        Java_EligibleTabs_getPendingLoadTabs(env, j_eligible_tabs);
    std::vector<GURL> pending_urls =
        Java_EligibleTabs_getPendingLoadUrls(env, j_eligible_tabs);
    CHECK_EQ(pending_tabs.size(), pending_urls.size());
    std::vector<std::pair<raw_ptr<TabAndroid>, GURL>> entries;
    entries.reserve(pending_tabs.size());
    for (size_t i = 0; i < pending_tabs.size(); ++i) {
      if (pending_tabs[i]) {
        entries.emplace_back(pending_tabs[i], std::move(pending_urls[i]));
      }
    }
    result.pending_urls =
        base::flat_map<raw_ptr<TabAndroid>, GURL>(std::move(entries));
  }

  return result;
}

TabMatcher::GURLToTabInfoMap TabMatcherAndroid::GetAllHiddenAndNonCCTTabInfos(
    const AutocompleteInput* input) const {
  GURLToTabInfoMap tab_infos;
  EligibleTabs eligible_tabs = GetOpenAndroidTabs(input);

  for (TabAndroid* tab : eligible_tabs.tabs) {
    if (!tab) {
      continue;
    }

    const GURL* pending_url = nullptr;
    if (!eligible_tabs.pending_urls.empty()) {
      if (auto it = eligible_tabs.pending_urls.find(tab);
          it != eligible_tabs.pending_urls.end()) {
        pending_url = &it->second;
      }
    }

    const GURL& tab_stripped_url =
        GetStrippedURLForTab(tab, pending_url, template_url_service_);
    if (!tab_stripped_url.is_valid()) {
      continue;
    }

    TabInfo info;
    info.has_matching_tab = true;
    info.android_tab_id = tab->GetAndroidId();
    tab_infos[tab_stripped_url] = info;
  }

  return tab_infos;
}

DEFINE_JNI(ChromeAutocompleteProviderClient)
