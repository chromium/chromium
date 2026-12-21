// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_VISITED_URL_RANKING_INTERNAL_URL_GROUPING_ANDROID_GROUP_SUGGESTIONS_SERVICE_ANDROID_H_
#define COMPONENTS_VISITED_URL_RANKING_INTERNAL_URL_GROUPING_ANDROID_GROUP_SUGGESTIONS_SERVICE_ANDROID_H_

#include "base/memory/raw_ptr.h"
#include "base/supports_user_data.h"
#include "components/visited_url_ranking/public/jni_headers/UserResponseMetadata_shared_jni.h"
#include "components/visited_url_ranking/public/url_grouping/group_suggestions_service.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/url_jni_headers/GURL_shared_jni.h"

namespace visited_url_ranking {

// Helper class responsible for bridging the GroupSuggestionsService between
// C++ and Java.
class GroupSuggestionsServiceAndroid : public base::SupportsUserData::Data {
 public:
  explicit GroupSuggestionsServiceAndroid(GroupSuggestionsService* service);
  ~GroupSuggestionsServiceAndroid() override;

  void DidAddTab(JNIEnv* env, int tab_id, int tab_launch_type);

  void DidSelectTab(JNIEnv* env,
                    int tab_id,
                    jni_zero::JavaRef<JGURL> url,
                    int tab_selection_type,
                    int last_id);

  void WillCloseTab(JNIEnv* env, int tab_id);

  void TabClosureUndone(JNIEnv* env, int tab_id);

  void TabClosureCommitted(JNIEnv* env, int tab_id);

  void OnDidFinishNavigation(JNIEnv* env, int tab_id, int page_transition);

  void DidEnterTabSwitcher(JNIEnv* env);

  jni_zero::ScopedJavaLocalRef<jobject> GetCachedSuggestions(JNIEnv* env,
                                                             int32_t window_id);

  jni_zero::ScopedJavaLocalRef<jobject> GetJavaObject();

  // Returns the delegate that routes the events to Java delegates. The
  // returned object is of type:
  // org.chromium.components.visited_url_ranking.url_grouping.DelegateBridge.
  jni_zero::ScopedJavaLocalRef<jobject> GetJavaDelegateBridge();

 private:
  class SuggestionDelegateBridge;

  // A reference to the Java counterpart of this class. See
  // GroupSuggestionsServiceImpl.java.
  jni_zero::ScopedJavaGlobalRef<jobject> java_obj_;

  // Not owned.
  raw_ptr<GroupSuggestionsService> group_suggestions_service_;

  std::unique_ptr<SuggestionDelegateBridge> delegate_bridge_;
};

}  // namespace visited_url_ranking

namespace jni_zero {

template <>
struct FromJniTrait<visited_url_ranking::UserResponseMetadata,
                    JUserResponseMetadata> {
  static visited_url_ranking::UserResponseMetadata Convert(
      JNIEnv* env,
      JavaRef<JUserResponseMetadata> j_metadata);
};

}  // namespace jni_zero

#endif  // COMPONENTS_VISITED_URL_RANKING_INTERNAL_URL_GROUPING_ANDROID_GROUP_SUGGESTIONS_SERVICE_ANDROID_H_
