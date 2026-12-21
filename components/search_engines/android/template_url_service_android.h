// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEARCH_ENGINES_ANDROID_TEMPLATE_URL_SERVICE_ANDROID_H_
#define COMPONENTS_SEARCH_ENGINES_ANDROID_TEMPLATE_URL_SERVICE_ANDROID_H_

#include <optional>

#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "components/search_engines/search_engine_choice/search_engine_choice_service.h"
#include "components/search_engines/search_engine_settings_data_provider.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_service_observer.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"
#include "url/url_jni_headers/GURL_shared_jni.h"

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

  jni_zero::ScopedJavaLocalRef<jobject> GetJavaObject();
  void Load(JNIEnv* env);
  void SetUserSelectedDefaultSearchProvider(JNIEnv* env,
                                            jni_zero::JavaRef<jstring> jkeyword,
                                            int32_t choice_made_location);
  bool IsLoaded(JNIEnv* env) const;
  bool IsDefaultSearchManaged(JNIEnv* env);
  bool IsSearchByImageAvailable(JNIEnv* env);
  bool DoesDefaultSearchEngineHaveLogo(JNIEnv* env);
  bool IsDefaultSearchEngineGoogle(JNIEnv* env);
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
  jni_zero::ScopedJavaLocalRef<jobject> GetUrlForVoiceSearchQuery(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jquery);
  jni_zero::ScopedJavaLocalRef<jobject> GetComposeplateUrl(
      JNIEnv* env,
      jni_zero::JavaRef<jobject> obj);
  GURL ExpandUrlTemplate(const std::string& url_template,
                         const std::u16string& query);
  jni_zero::ScopedJavaLocalRef<jobject> GetUrlForContextualSearchQuery(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jquery,
      jni_zero::JavaRef<jstring> jalternate_term,
      bool jshould_prefetch,
      jni_zero::JavaRef<jstring> jprotocol_version);
  jni_zero::ScopedJavaLocalRef<jobject> GetTemplateUrlForKeyword(
      JNIEnv* env,
      const std::u16string& keyword);
  jni_zero::ScopedJavaLocalRef<jstring> GetSearchEngineUrlFromTemplateUrl(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jkeyword);
  int GetSearchEngineTypeFromTemplateUrl(JNIEnv* env,
                                         jni_zero::JavaRef<jstring> jkeyword);
  std::u16string GetFullNameFromTemplateUrl(JNIEnv* env,
                                            const std::u16string& keyword);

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
  bool RemoveSearchEngine(JNIEnv* env, const std::u16string& keyword);

  // Edits the search engine with the given keyword. Returns true if the search
  // engine was successfully edited, false if the search engine was not found or
  // try to edit the url of prepopulated search engines.
  bool EditSearchEngine(JNIEnv* env,
                        const std::u16string& keyword,
                        const std::u16string& short_name,
                        const std::u16string& new_keyword,
                        const std::string& display_url);

  // Adds a search engine with the given attributes. The new search engine is
  // active by default. Returns true if the search engine was successfully
  // added, false if the search engine with the given keyword already exists or
  // failed to add internally.
  bool AddSearchEngine(JNIEnv* env,
                       const std::u16string& short_name,
                       const std::u16string& keyword,
                       const std::string& display_url);

  // Returns true if the value of |new_name| is a valid search engine name to
  // use.
  bool IsSearchEngineNameValid(JNIEnv* env, const std::u16string& new_name);

  // Returns true if the value of |new_keyword| is a valid keyword for a new
  // search engine.
  bool IsSearchEngineKeywordValidToAdd(JNIEnv* env,
                                       const std::u16string& new_keyword);

  // Returns true if the value of |new_keyword| is a valid keyword for an
  // existing search engine.
  bool IsSearchEngineKeywordValidToEdit(JNIEnv* env,
                                        const std::u16string& new_keyword,
                                        const std::u16string& current_keyword);

  // Returns true if the value of |new_url| is a valid search engine URL for
  // adding a new search engine.
  bool IsSearchEngineUrlValidToAdd(JNIEnv* env, const std::string& new_url);

  // Returns true if the value of |new_url| is a valid search engine URL for
  // editing an existing search engine.
  bool IsSearchEngineUrlValidToEdit(JNIEnv* env,
                                    const std::string& new_url,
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
  void GetTemplateUrls(JNIEnv* env,
                       jni_zero::JavaRef<jobject> template_url_list_obj);

  // Creates a SearchEngineSettingsDataProvider owned by the Java caller.
  jni_zero::JniUniquePtr<search_engines::SearchEngineSettingsDataProvider>
  CreateSettingsDataProvider(JNIEnv* env);

  // Get current default search engine.
  jni_zero::ScopedJavaLocalRef<jobject> GetDefaultSearchEngine(JNIEnv* env);

  std::u16string GetDisplayUrl(JNIEnv* env, int64_t template_url_ptr);

  // Get the image search url and the post content.
  jni_zero::ScopedJavaLocalRef<jobjectArray> GetImageUrlAndPostContent(
      JNIEnv* env);

  // Activates the search engine with the given keyword.
  void ActivateSearchEngine(JNIEnv* env, const std::u16string& keyword);

  // Deactivates the search engine with the given keyword.
  void DeactivateSearchEngine(JNIEnv* env, const std::u16string& keyword);

 private:
  FRIEND_TEST_ALL_PREFIXES(TemplateUrlServiceAndroidUnitTest,
                           FilterUserSelectableTemplateUrls);
  FRIEND_TEST_ALL_PREFIXES(
      TemplateUrlServiceAndroidUnitTest,
      FilterUserSelectableTemplateUrlsKeepsDefaultSearchProvider);

  bool IsDefaultSearchEngineGoogle();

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

  jni_zero::ScopedJavaGlobalRef<jobject> java_ref_;

  // Pointer to the TemplateUrlService for the main profile.
  raw_ptr<TemplateURLService> template_url_service_;

  base::CallbackListSubscription template_url_subscription_;
};

#endif  // COMPONENTS_SEARCH_ENGINES_ANDROID_TEMPLATE_URL_SERVICE_ANDROID_H_
