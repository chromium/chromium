// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/visited_url_ranking/internal/url_grouping/android/group_suggestions_service_android.h"

#include <jni.h>

#include <memory>

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"
#include "components/visited_url_ranking/public/url_grouping/group_suggestions.h"
#include "components/visited_url_ranking/public/url_grouping/group_suggestions_delegate.h"
#include "components/visited_url_ranking/public/url_grouping/group_suggestions_service.h"
#include "components/visited_url_ranking/public/url_grouping/tab_event_tracker.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/visited_url_ranking/internal/jni_headers/DelegateBridge_jni.h"
#include "components/visited_url_ranking/internal/jni_headers/GroupSuggestionsServiceImpl_jni.h"
#include "components/visited_url_ranking/public/jni_headers/CachedSuggestions_jni.h"
#include "components/visited_url_ranking/public/jni_headers/GroupSuggestion_jni.h"
#include "components/visited_url_ranking/public/jni_headers/GroupSuggestions_jni.h"
#include "components/visited_url_ranking/public/jni_headers/UserResponseMetadata_jni.h"

using base::android::AttachCurrentThread;
using base::android::JavaRef;
using base::android::ScopedJavaGlobalRef;
using base::android::ScopedJavaLocalRef;

namespace visited_url_ranking {
namespace {

const char kGroupSuggestionsServiceBridgeKey[] =
    "group_suggestions_service_bridge";

// TODO(crbug.com/397221723): Rethink the conversion plan. Maybe update the Java
// API to do the conversion at call site.

TabEventTracker::TabSelectionCause ConvertIntToTabSelectionCause(
    int tab_selection_cause) {
  switch (tab_selection_cause) {
    case 0:
      return TabEventTracker::TabSelectionCause::kFromCloseActiveTab;
    case 1:
      return TabEventTracker::TabSelectionCause::kFromAppExit;
    case 2:
      return TabEventTracker::TabSelectionCause::kFromNewTab;
    case 3:
      return TabEventTracker::TabSelectionCause::kFromUser;
    case 4:
      return TabEventTracker::TabSelectionCause::kFromOmnibox;
    case 5:
      return TabEventTracker::TabSelectionCause::kFromUndoClosure;
    default:
      return TabEventTracker::TabSelectionCause::kUnknown;
  }
}

UserResponse ConvertIntToUserResponse(int user_response) {
  switch (user_response) {
    case 0:
      return UserResponse::kUnknown;
    case 1:
      return UserResponse::kNotShown;
    case 2:
      return UserResponse::kAccepted;
    case 3:
      return UserResponse::kRejected;
    case 4:
      return UserResponse::kIgnored;
    default:
      return UserResponse::kUnknown;
  }
}

ScopedJavaLocalRef<jobject> GetJavaSuggestionFrom(
    JNIEnv* env,
    const GroupSuggestion& group_suggestion) {
  ScopedJavaLocalRef<jintArray> tab_ids =
      base::android::ToJavaIntArray(env, group_suggestion.tab_ids);
  ScopedJavaLocalRef<jstring> suggested_name =
      base::android::ConvertUTF16ToJavaString(env,
                                              group_suggestion.suggested_name);
  ScopedJavaLocalRef<jstring> promo_header =
      base::android::ConvertUTF8ToJavaString(env,
                                             group_suggestion.promo_header);
  ScopedJavaLocalRef<jstring> promo_contents =
      base::android::ConvertUTF8ToJavaString(env,
                                             group_suggestion.promo_contents);
  return Java_GroupSuggestion_createGroupSuggestion(
      env, tab_ids, group_suggestion.suggestion_id.GetUnsafeValue(),
      static_cast<int>(group_suggestion.suggestion_reason), suggested_name,
      promo_header, promo_contents);
}

ScopedJavaLocalRef<jobject> GetJavaSuggestionsFrom(
    JNIEnv* env,
    const GroupSuggestions& group_suggestions) {
  std::vector<base::android::ScopedJavaLocalRef<jobject>> suggestions;
  suggestions.reserve(group_suggestions.suggestions.size());
  for (const auto& group_suggestion : group_suggestions.suggestions) {
    suggestions.emplace_back(GetJavaSuggestionFrom(env, group_suggestion));
  }
  return Java_GroupSuggestions_createGroupSuggestions(env, suggestions);
}

}  // namespace

}  // namespace visited_url_ranking

namespace jni_zero {

// static
visited_url_ranking::UserResponseMetadata FromJniTrait<
    visited_url_ranking::UserResponseMetadata,
    JUserResponseMetadata>::Convert(JNIEnv* env,
                                    JavaRef<JUserResponseMetadata> j_metadata) {
  visited_url_ranking::UserResponseMetadata data;
  int suggestion_id_int = static_cast<int>(
      Java_UserResponseMetadata_getSuggestionId(env, j_metadata));
  data.suggestion_id =
      visited_url_ranking::UrlGroupingSuggestionId::FromUnsafeValue(
          suggestion_id_int);
  int response_int = static_cast<int>(
      Java_UserResponseMetadata_getUserResponse(env, j_metadata));
  data.user_response =
      visited_url_ranking::ConvertIntToUserResponse(response_int);
  return data;
}

}  // namespace jni_zero

namespace visited_url_ranking {

// Native counterpart of Java DelegateBridge. Observes the native service and
// sends events to the Java bridge.
class GroupSuggestionsServiceAndroid::SuggestionDelegateBridge
    : public GroupSuggestionsDelegate {
 public:
  SuggestionDelegateBridge(
      GroupSuggestionsService* group_suggestions_service,
      GroupSuggestionsServiceAndroid* group_suggestions_service_android);
  ~SuggestionDelegateBridge() override;

  SuggestionDelegateBridge(const SuggestionDelegateBridge&) = delete;
  SuggestionDelegateBridge& operator=(const SuggestionDelegateBridge&) = delete;

  // GroupSuggestionsDelegate impl:
  void ShowSuggestion(const GroupSuggestions& group_suggestions,
                      SuggestionResponseCallback response_callback) override;
  void OnDumpStateForFeedback(const std::string& dump_state) override;

 private:
  ScopedJavaGlobalRef<jobject> java_obj_;
  raw_ptr<GroupSuggestionsService> group_suggestions_service_;
};

GroupSuggestionsServiceAndroid::SuggestionDelegateBridge::
    SuggestionDelegateBridge(
        GroupSuggestionsService* group_suggestions_service,
        GroupSuggestionsServiceAndroid* group_suggestions_service_android)
    : group_suggestions_service_(group_suggestions_service) {
  java_obj_ = ScopedJavaGlobalRef<jobject>(
      AttachCurrentThread(),
      group_suggestions_service_android->GetJavaDelegateBridge());
  // TODO(crbug.com/397221723): Specify correct window information in scope to
  // handle multi-window.
  group_suggestions_service->RegisterDelegate(this,
                                              GroupSuggestionsService::Scope());
}

GroupSuggestionsServiceAndroid::SuggestionDelegateBridge::
    ~SuggestionDelegateBridge() {
  group_suggestions_service_->UnregisterDelegate(this);
}

void GroupSuggestionsServiceAndroid::SuggestionDelegateBridge::ShowSuggestion(
    const GroupSuggestions& group_suggestions,
    SuggestionResponseCallback response_callback) {
  JNIEnv* env = AttachCurrentThread();
  Java_DelegateBridge_showSuggestion(
      env, java_obj_, GetJavaSuggestionsFrom(env, group_suggestions),
      base::android::ToJniCallback<JUserResponseMetadata>(
          std::move(response_callback)));
}

void GroupSuggestionsServiceAndroid::SuggestionDelegateBridge::
    OnDumpStateForFeedback(const std::string& dump_state) {
  JNIEnv* env = AttachCurrentThread();
  Java_DelegateBridge_onDumpStateForFeedback(
      env, java_obj_, base::android::ConvertUTF8ToJavaString(env, dump_state));
}

// This function is declared in group_suggestions_service.h and
// should be linked in to any binary using
// GroupSuggestionsService::GetJavaObject.
// static
ScopedJavaLocalRef<jobject> GroupSuggestionsService::GetJavaObject(
    GroupSuggestionsService* service) {
  if (!service->GetUserData(kGroupSuggestionsServiceBridgeKey)) {
    service->SetUserData(
        kGroupSuggestionsServiceBridgeKey,
        std::make_unique<GroupSuggestionsServiceAndroid>(service));
  }

  GroupSuggestionsServiceAndroid* bridge =
      static_cast<GroupSuggestionsServiceAndroid*>(
          service->GetUserData(kGroupSuggestionsServiceBridgeKey));

  return bridge->GetJavaObject();
}

GroupSuggestionsServiceAndroid::GroupSuggestionsServiceAndroid(
    GroupSuggestionsService* group_suggestions_service)
    : group_suggestions_service_(group_suggestions_service) {
  DCHECK(group_suggestions_service_);
  JNIEnv* env = base::android::AttachCurrentThread();
  java_obj_.Reset(env, Java_GroupSuggestionsServiceImpl_create(
                           env, reinterpret_cast<int64_t>(this)));
}

GroupSuggestionsServiceAndroid::~GroupSuggestionsServiceAndroid() {
  JNIEnv* env = base::android::AttachCurrentThread();
  Java_GroupSuggestionsServiceImpl_clearNativePtr(env, java_obj_);
}

void GroupSuggestionsServiceAndroid::DidAddTab(JNIEnv* env,
                                               int tab_id,
                                               int tab_launch_type) {
  group_suggestions_service_->GetTabEventTracker()->DidAddTab(tab_id,
                                                              tab_launch_type);
}

void GroupSuggestionsServiceAndroid::DidSelectTab(JNIEnv* env,
                                                  int tab_id,
                                                  const JavaRef<jobject>& url,
                                                  int tab_selection_cause,
                                                  int last_id) {
  group_suggestions_service_->GetTabEventTracker()->DidSelectTab(
      tab_id, url::GURLAndroid::ToNativeGURL(env, url),
      ConvertIntToTabSelectionCause(tab_selection_cause), last_id);
}

void GroupSuggestionsServiceAndroid::WillCloseTab(JNIEnv* env, int tab_id) {
  group_suggestions_service_->GetTabEventTracker()->WillCloseTab(tab_id);
}

void GroupSuggestionsServiceAndroid::TabClosureUndone(JNIEnv* env, int tab_id) {
  group_suggestions_service_->GetTabEventTracker()->TabClosureUndone(tab_id);
}

void GroupSuggestionsServiceAndroid::TabClosureCommitted(JNIEnv* env,
                                                         int tab_id) {
  group_suggestions_service_->GetTabEventTracker()->TabClosureCommitted(tab_id);
}

void GroupSuggestionsServiceAndroid::OnDidFinishNavigation(
    JNIEnv* env,
    int tab_id,
    int page_transition) {
  group_suggestions_service_->GetTabEventTracker()->OnDidFinishNavigation(
      tab_id, ui::PageTransitionFromInt(page_transition));
}

void GroupSuggestionsServiceAndroid::DidEnterTabSwitcher(JNIEnv* env) {
  group_suggestions_service_->GetTabEventTracker()->DidEnterTabSwitcher();
}

base::android::ScopedJavaLocalRef<jobject>
GroupSuggestionsServiceAndroid::GetCachedSuggestions(JNIEnv* env,
                                                     int32_t window_id) {
  // TODO(ssid): Correctly map window_id to Scope.
  GroupSuggestionsService::Scope scope;
  std::optional<CachedSuggestions> cpp_cached_suggestions =
      group_suggestions_service_->GetCachedSuggestions(scope);

  ScopedJavaLocalRef<jobject> java_group_suggestions;
  if (!cpp_cached_suggestions) {
    return java_group_suggestions;
  }
  java_group_suggestions =
      GetJavaSuggestionsFrom(env, cpp_cached_suggestions->suggestions);

  return visited_url_ranking::Java_CachedSuggestions_create(
      env, java_group_suggestions,
      base::android::ToJniCallback<JUserResponseMetadata>(
          std::move(cpp_cached_suggestions->response_callback)));
}

ScopedJavaLocalRef<jobject> GroupSuggestionsServiceAndroid::GetJavaObject() {
  return ScopedJavaLocalRef<jobject>(java_obj_);
}

ScopedJavaLocalRef<jobject>
GroupSuggestionsServiceAndroid::GetJavaDelegateBridge() {
  JNIEnv* env = base::android::AttachCurrentThread();
  return Java_GroupSuggestionsServiceImpl_getDelegateBridge(env,
                                                            GetJavaObject());
}

}  // namespace visited_url_ranking

DEFINE_JNI(DelegateBridge)
DEFINE_JNI(GroupSuggestionsServiceImpl)
DEFINE_JNI(CachedSuggestions)
DEFINE_JNI(GroupSuggestion)
DEFINE_JNI(GroupSuggestions)
DEFINE_JNI(UserResponseMetadata)
