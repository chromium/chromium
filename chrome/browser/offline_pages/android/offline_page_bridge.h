// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_OFFLINE_PAGES_ANDROID_OFFLINE_PAGE_BRIDGE_H_
#define CHROME_BROWSER_OFFLINE_PAGES_ANDROID_OFFLINE_PAGE_BRIDGE_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_android.h"
#include "base/android/jni_weak_ref.h"
#include "base/android/scoped_java_ref.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/supports_user_data.h"
#include "components/offline_items_collection/core/launch_location.h"
#include "components/offline_pages/core/background/save_page_request.h"
#include "components/offline_pages/core/offline_page_item.h"
#include "components/offline_pages/core/offline_page_model.h"

class GURL;
class SimpleFactoryKey;

namespace content {
class WebContents;
}

namespace offline_pages {
namespace android {

/**
 * Bridge between C++ and Java for exposing native implementation of offline
 * pages model in managed code.
 */
class OfflinePageBridge : public OfflinePageModel::Observer,
                          public base::SupportsUserData::Data {
 public:
  static base::android::ScopedJavaLocalRef<jobject> ConvertToJavaOfflinePage(
      JNIEnv* env,
      const OfflinePageItem& offline_page);

  static void AddOfflinePageItemsToJavaList(
      JNIEnv* env,
      base::android::JavaRef<jobject> j_result_obj,
      const std::vector<OfflinePageItem>& offline_pages);

  static std::string GetEncodedOriginApp(
      const content::WebContents* web_contents);

  OfflinePageBridge(JNIEnv* env,
                    SimpleFactoryKey* key,
                    OfflinePageModel* offline_page_model);

  OfflinePageBridge(const OfflinePageBridge&) = delete;
  OfflinePageBridge& operator=(const OfflinePageBridge&) = delete;

  ~OfflinePageBridge() override;

  // OfflinePageModel::Observer implementation.
  void OfflinePageModelLoaded(OfflinePageModel* model) override;
  void OfflinePageAdded(OfflinePageModel* model,
                        const OfflinePageItem& added_page) override;
  void OfflinePageDeleted(const OfflinePageItem& item) override;

  void GetAllPages(JNIEnv* env,
                   base::android::JavaRef<jobject> j_result_obj,
                   base::android::JavaRef<jobject> j_callback_obj);

  void GetPageByOfflineId(JNIEnv* env,
                          int64_t offline_id,
                          base::android::JavaRef<jobject> j_callback_obj);

  void DeletePagesByClientId(const std::vector<std::string>& namespaces,
                             const std::vector<std::string>& ids,
                             base::android::JavaRef<jobject> j_callback_obj);

  void DeletePagesByClientIdAndOrigin(
      const std::vector<std::string>& namespaces,
      const std::vector<std::string>& ids,
      const std::string& origin,
      base::android::JavaRef<jobject> j_callback_obj);

  void DeletePagesByOfflineId(std::vector<int64_t>&& offline_ids,
                              base::android::JavaRef<jobject> j_callback_obj);

  void GetPagesByClientId(base::android::JavaRef<jobject> j_result_obj,
                          const std::vector<std::string>& namespaces,
                          const std::vector<std::string>& ids,
                          base::android::JavaRef<jobject> j_callback_obj);

  void GetPagesByRequestOrigin(JNIEnv* env,
                               base::android::JavaRef<jobject> j_result_obj,
                               const std::string& request_origin,
                               base::android::JavaRef<jobject> j_callback_obj);

  void GetPagesByNamespace(JNIEnv* env,
                           base::android::JavaRef<jobject> j_result_obj,
                           const std::string& namespace_str,
                           base::android::JavaRef<jobject> j_callback_obj);

  void SelectPageForOnlineUrl(const GURL& online_url,
                              int tab_id,
                              base::android::JavaRef<jobject> j_callback_obj);

  void SavePage(base::android::JavaRef<jobject> j_callback_obj,
                content::WebContents* web_contents,
                const std::string& namespace_str,
                const std::string& client_id,
                const std::string& origin);

  void PublishInternalPageByOfflineId(
      JNIEnv* env,
      const int64_t j_offline_id,
      base::android::JavaRef<jobject> j_published_callback);

  void PublishInternalPageByGuid(
      JNIEnv* env,
      const std::string& guid,
      base::android::JavaRef<jobject> j_published_callback);

  bool IsShowingOfflinePreview(content::WebContents* web_contents);

  bool IsShowingDownloadButtonInErrorPage(content::WebContents* web_contents);

  std::optional<std::string> GetOfflinePageHeaderForReload(
      content::WebContents* web_contents);

  void WillCloseTab(content::WebContents* web_contents);
  void ScheduleDownload(content::WebContents* web_contents,
                        const std::string& namespace_str,
                        const std::string& url_spec,
                        int ui_action,
                        const std::string& origin);

  base::android::ScopedJavaGlobalRef<jobject> java_ref() { return java_ref_; }

  bool IsOfflinePage(content::WebContents* web_contents);

  bool IsInPrivateDirectory(const std::string& file_path);

  bool IsTemporaryNamespace(const std::string& name_space);

  base::android::ScopedJavaLocalRef<jobject> GetOfflinePage(
      JNIEnv* env,
      content::WebContents* web_contents);

  void GetLoadUrlParamsByOfflineId(
      JNIEnv* env,
      int64_t j_offline_id,
      int32_t launch_location,
      base::android::JavaRef<jobject> j_callback_obj);

  void GetLoadUrlParamsForOpeningMhtmlFileOrContent(
      JNIEnv* env,
      const std::string& url_spec,
      base::android::JavaRef<jobject> j_callback_obj);

  bool IsShowingTrustedOfflinePage(content::WebContents* web_contents);

  // Returns the unverified online URL of the untrusted offline page shown in
  // |web_contents|, or an empty GURL if there is none.
  GURL GetUntrustedOnlineUrl(content::WebContents* web_contents);

 private:
  void GetPageByOfflineIdDone(
      offline_items_collection::LaunchLocation launch_location,
      const base::android::ScopedJavaGlobalRef<jobject>& j_callback_obj,
      const OfflinePageItem* offline_page);

  void GetSizeAndComputeDigestDone(
      const base::android::ScopedJavaGlobalRef<jobject>& j_callback_obj,
      const GURL& intent_url,
      std::pair<int64_t, std::string> size_and_digest);

  void GetPageBySizeAndDigestDone(
      const base::android::ScopedJavaGlobalRef<jobject>& j_callback_obj,
      const GURL& intent_url,
      const std::vector<OfflinePageItem>& offline_pages);

  void NotifyIfDoneLoading() const;

  base::android::ScopedJavaLocalRef<jobject> CreateClientId(
      JNIEnv* env,
      const ClientId& clientId) const;

  void PublishInternalArchive(
      const base::android::ScopedJavaGlobalRef<jobject>& j_callback_obj,
      const OfflinePageItem* offline_pages);

  void PublishInternalArchiveOfFirstItem(
      const base::android::ScopedJavaGlobalRef<jobject>& j_callback_obj,
      const std::vector<OfflinePageItem>& offline_pages);

  base::android::ScopedJavaGlobalRef<jobject> java_ref_;
  // Not owned.
  raw_ptr<SimpleFactoryKey> key_;
  // Not owned.
  raw_ptr<OfflinePageModel> offline_page_model_;

  base::WeakPtrFactory<OfflinePageBridge> weak_ptr_factory_{this};
};

}  // namespace android
}  // namespace offline_pages

#endif  // CHROME_BROWSER_OFFLINE_PAGES_ANDROID_OFFLINE_PAGE_BRIDGE_H_
