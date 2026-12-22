// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEARCH_ENGINES_ANDROID_TEMPLATE_URL_SERVICE_ANDROID_H_
#define COMPONENTS_SEARCH_ENGINES_ANDROID_TEMPLATE_URL_SERVICE_ANDROID_H_

#include <optional>

#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "components/search_engines/android/jni_headers/TemplateUrlService_shared_jni.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_service.h"
#include "components/search_engines/search_engine_settings_data_provider.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_service_observer.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

// Android wrapper of the TemplateUrlService which provides access from the Java
// layer. Note that on Android, there's only a single profile, and therefore
// a single instance of this wrapper.
class TemplateUrlServiceAndroid : public TemplateURLServiceObserver {
 public:
  using TemplateUrlCategory = search_engines::TemplateUrlCategory;

  explicit TemplateUrlServiceAndroid(TemplateURLService* template_url_service);

  TemplateUrlServiceAndroid(const TemplateUrlServiceAndroid&) = delete;
  TemplateUrlServiceAndroid& operator=(const TemplateUrlServiceAndroid&) =
      delete;

  ~TemplateUrlServiceAndroid() override;

  jni_zero::ScopedJavaLocalRef<JTemplateUrlService> GetJavaObject();
  void Load();
  void SetUserSelectedDefaultSearchProvider(JNIEnv* env,
                                            jni_zero::JavaRef<jstring> jkeyword,
                                            int32_t choice_made_location);
  bool IsLoaded() const;
  bool IsDefaultSearchManaged();
  bool IsSearchByImageAvailable();
  bool DoesDefaultSearchEngineHaveLogo();
  bool IsDefaultSearchEngineGoogle();
  bool IsSearchResultsPageFromDefaultSearchProvider(
      JNIEnv* env,
      jni_zero::JavaRef<JGURL> jurl);
  jni_zero::ScopedJavaLocalRef<jstring> GetUrlForSearchQuery(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jquery,
      jni_zero::JavaRef<JArray<jstring>> jsearch_params);
  jni_zero::ScopedJavaLocalRef<jstring> GetSearchQueryForUrl(
      JNIEnv* env,
      jni_zero::JavaRef<JGURL> jurl);
  jni_zero::ScopedJavaLocalRef<JGURL> GetUrlForVoiceSearchQuery(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jquery);
  jni_zero::ScopedJavaLocalRef<JGURL> GetComposeplateUrl(
      JNIEnv* env,
      jni_zero::JavaRef<JTemplateUrlService> obj);
  GURL ExpandUrlTemplate(const std::string& url_template,
                         const std::u16string& query);
  jni_zero::ScopedJavaLocalRef<JGURL> GetUrlForContextualSearchQuery(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jquery,
      jni_zero::JavaRef<jstring> jalternate_term,
      bool jshould_prefetch,
      jni_zero::JavaRef<jstring> jprotocol_version);
  jni_zero::ScopedJavaLocalRef<JTemplateUrl> GetTemplateUrlForKeyword(
      JNIEnv* env,
      const std::u16string& keyword);
  jni_zero::ScopedJavaLocalRef<jstring> GetSearchEngineUrlFromTemplateUrl(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jkeyword);
  int GetSearchEngineTypeFromTemplateUrl(JNIEnv* env,
                                         jni_zero::JavaRef<jstring> jkeyword);
  std::u16string GetFullNameFromTemplateUrl(const std::u16string& keyword);

  // Adds a search engine, set by Play API. Sets it as DSE if possible.
  // Returns true if search engine was successfully added, false if search
  // engine from Play API with such keyword already existed (e.g. from previous
  // attempt to set search engine).
  bool SetPlayAPISearchEngine(JNIEnv* env,
                              jni_zero::JavaRef<jstring> jname,
                              jni_zero::JavaRef<jstring> jkeyword,
                              jni_zero::JavaRef<jstring> jsearch_url,
                              jni_zero::JavaRef<jstring> jsuggest_url,
                              jni_zero::JavaRef<jstring> jfavicon_url,
                              jni_zero::JavaRef<jstring> jnew_tab_url,
                              jni_zero::JavaRef<jstring> jimage_url,
                              jni_zero::JavaRef<jstring> jimage_url_post_params,
                              std::optional<int> prepopulated_id);

  // Removes the search engine with the given keyword. Returns true if the
  // search engine was successfully removed, false if the search engine was not
  // found or if it is the default search engine.
  bool RemoveSearchEngine(const std::u16string& keyword);

  // Edits the search engine with the given keyword. Returns true if the search
  // engine was successfully edited, false if the search engine was not found or
  // try to edit the url of prepopulated search engines.
  bool EditSearchEngine(const std::u16string& keyword,
                        const std::u16string& short_name,
                        const std::u16string& new_keyword,
                        const std::string& display_url);

  // Adds a search engine with the given attributes. The new search engine is
  // active by default. Returns true if the search engine was successfully
  // added, false if the search engine with the given keyword already exists or
  // failed to add internally.
  bool AddSearchEngine(const std::u16string& short_name,
                       const std::u16string& keyword,
                       const std::string& display_url);

  // Returns true if the value of |new_name| is a valid search engine name to
  // use.
  bool IsSearchEngineNameValid(const std::u16string& new_name);

  // Returns true if the value of |new_keyword| is a valid keyword for a new
  // search engine.
  bool IsSearchEngineKeywordValidToAdd(const std::u16string& new_keyword);

  // Returns true if the value of |new_keyword| is a valid keyword for an
  // existing search engine.
  bool IsSearchEngineKeywordValidToEdit(const std::u16string& new_keyword,
                                        const std::u16string& current_keyword);

  // Returns true if the value of |new_url| is a valid search engine URL for
  // adding a new search engine.
  bool IsSearchEngineUrlValidToAdd(const std::string& new_url);

  // Returns true if the value of |new_url| is a valid search engine URL for
  // editing an existing search engine.
  bool IsSearchEngineUrlValidToEdit(const std::string& new_url,
                                    const std::u16string& current_keyword);

  // Adds a custom search engine, sets |jkeyword| as its short_name and keyword,
  // and sets its date_created as |age_in_days| days before the current time.
  jni_zero::ScopedJavaLocalRef<jstring> AddSearchEngineForTesting(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jkeyword,
      int32_t age_in_days);

  // Finds the search engine whose keyword matches |jkeyword| and sets its
  // last_visited time as the current time.
  jni_zero::ScopedJavaLocalRef<jstring> UpdateLastVisitedForTesting(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jkeyword);

  // Get all the available search engines and add them to the
  // |template_url_list_obj| list.
  void GetTemplateUrls(
      JNIEnv* env,
      jni_zero::JavaRef<JList<JTemplateUrl>> template_url_list_obj);

  // Creates a SearchEngineSettingsDataProvider owned by the Java caller.
  jni_zero::JniUniquePtr<search_engines::SearchEngineSettingsDataProvider>
  CreateSettingsDataProvider();

  // Get current default search engine.
  jni_zero::ScopedJavaLocalRef<JTemplateUrl> GetDefaultSearchEngine(
      JNIEnv* env);

  std::u16string GetDisplayUrl(int64_t template_url_ptr);

  // Get the image search url and the post content.
  jni_zero::ScopedJavaLocalRef<JArray<jstring>> GetImageUrlAndPostContent(
      JNIEnv* env);

  // Activates the search engine with the given keyword.
  void ActivateSearchEngine(const std::u16string& keyword);

  // Deactivates the search engine with the given keyword.
  void DeactivateSearchEngine(const std::u16string& keyword);

 private:
  FRIEND_TEST_ALL_PREFIXES(TemplateUrlServiceAndroidUnitTest,
                           FilterUserSelectableTemplateUrls);
  FRIEND_TEST_ALL_PREFIXES(
      TemplateUrlServiceAndroidUnitTest,
      FilterUserSelectableTemplateUrlsKeepsDefaultSearchProvider);

  void OnTemplateURLServiceLoaded();

  // TemplateUrlServiceObserver:
  void OnTemplateURLServiceChanged() override;

  // Given a vector of TemplateURL pointers, returns an array of TemplateURLs
  // that should be selectable by the user as their primary Search Engine.
  // `default_search_provider` may be null; if non-null and present in
  // `template_urls`, it is always included.
  static std::vector<raw_ptr<TemplateURL>> FilterUserSelectableTemplateUrls(
      std::vector<raw_ptr<TemplateURL, DanglingUntriaged>> template_urls,
      const TemplateURL* default_search_provider);

  jni_zero::ScopedJavaGlobalRef<JTemplateUrlService> java_ref_;

  // Pointer to the TemplateUrlService for the main profile.
  raw_ptr<TemplateURLService> template_url_service_;

  base::CallbackListSubscription template_url_subscription_;
};

#endif  // COMPONENTS_SEARCH_ENGINES_ANDROID_TEMPLATE_URL_SERVICE_ANDROID_H_
