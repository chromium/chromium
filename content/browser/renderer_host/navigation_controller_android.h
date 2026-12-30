// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_RENDERER_HOST_NAVIGATION_CONTROLLER_ANDROID_H_
#define CONTENT_BROWSER_RENDERER_HOST_NAVIGATION_CONTROLLER_ANDROID_H_

#include <jni.h>

#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "content/common/content_export.h"
#include "content/public/android/content_jni_headers/NavigationControllerImpl_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/origin.h"

namespace content {

class NavigationControllerImpl;

// Android wrapper around NavigationController that provides safer passage
// from java and back to native and provides java with a means of communicating
// with its native counterpart.
class CONTENT_EXPORT NavigationControllerAndroid {
 public:
  explicit NavigationControllerAndroid(
      NavigationControllerImpl* navigation_controller);

  NavigationControllerAndroid(const NavigationControllerAndroid&) = delete;
  NavigationControllerAndroid& operator=(const NavigationControllerAndroid&) =
      delete;

  ~NavigationControllerAndroid();

  NavigationControllerImpl* navigation_controller() const {
    return navigation_controller_;
  }

  // Creates a new Java NavigationControllerImpl bound to this object. Called
  // once by WebContentsAndroid, whose Java WebContentsImpl owns the result.
  jni_zero::ScopedJavaLocalRef<JNavigationControllerImpl> CreateJavaObject(
      JNIEnv* env);

  bool CanGoBack();
  bool CanGoForward();
  bool CanGoToOffset(int32_t offset);
  void GoBack();
  void GoForward();
  void GoToOffset(int32_t offset);
  bool IsInitialNavigation();
  void LoadIfNecessary();
  void ContinuePendingReload();
  void Reload(bool check_for_repost);
  void ReloadBypassingCache(bool check_for_repost);
  bool NeedsReload();
  void SetNeedsReload();
  void CancelPendingReload();
  void GoToNavigationIndex(int32_t index);
  jni_zero::ScopedJavaLocalRef<JNavigationResult> LoadUrl(
      JNIEnv* env,
      const std::string& url,
      int32_t load_url_type,
      int32_t transition_type,
      std::optional<std::string> referrer_url,
      int32_t referrer_policy,
      int32_t ua_override_option,
      std::string&& extra_headers,
      jni_zero::JavaRef<JResourceRequestBody> j_post_data,
      const std::string& base_url_for_data_url,
      const std::string& virtual_url_for_special_cases,
      std::optional<std::string> data_url_as_string,
      bool can_load_local_resources,
      bool is_renderer_initiated,
      bool should_replace_current_entry,
      std::optional<url::Origin>&& initiator_origin,
      bool has_user_gesture,
      bool should_clear_history_list,
      jni_zero::JavaRef<JAdditionalNavigationParams>
          j_additional_navigation_params,
      int64_t input_start,
      int64_t navigation_ui_data_ptr,
      bool is_pdf,
      bool remove_extra_headers_on_cross_origin_redirect,
      std::optional<std::string>&& internal_scroll_to_text_fragment);
  void ClearSslPreferences();
  bool GetUseDesktopUserAgent();
  void SetUseDesktopUserAgent(bool state,
                              bool reload_on_state_change,
                              bool skip_on_initial_navigation);
  jni_zero::ScopedJavaLocalRef<JNavigationEntry> GetEntryAtIndex(JNIEnv* env,
                                                                 int index);
  jni_zero::ScopedJavaLocalRef<JNavigationEntry> GetVisibleEntry(JNIEnv* env);
  jni_zero::ScopedJavaLocalRef<JNavigationEntry> GetPendingEntry(JNIEnv* env);
  int GetNavigationHistory(JNIEnv* env,
                           jni_zero::JavaRef<JNavigationHistory> history);
  void GetDirectedNavigationHistory(
      JNIEnv* env,
      jni_zero::JavaRef<JNavigationHistory> history,
      bool is_forward,
      int32_t max_entries);
  void ClearHistory();
  int GetLastCommittedEntryIndex();
  bool CanViewSource();
  bool RemoveEntryAtIndex(int32_t index);
  void PruneForwardEntries();
  std::optional<std::u16string> GetEntryExtraData(int32_t index,
                                                  const std::string& key);
  void SetEntryExtraData(int32_t index,
                         std::string&& key,
                         std::u16string&& value);
  void CopyStateFrom(int64_t source_navigation_controller_ptr,
                     bool needs_reload);

 private:
  void SetUseDesktopUserAgentInternal(bool enabled,
                                      bool reload_on_state_change,
                                      bool skip_on_initial_navigation);

  raw_ptr<NavigationControllerImpl> navigation_controller_;
  base::WeakPtrFactory<NavigationControllerAndroid> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_RENDERER_HOST_NAVIGATION_CONTROLLER_ANDROID_H_
