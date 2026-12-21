// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/offline_pages/android/offline_page_bridge.h"

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/check_op.h"
#include "base/functional/bind.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/histogram_functions.h"
#include "base/notreached.h"
#include "base/strings/string_number_conversions.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/offline_pages/offline_page_mhtml_archiver.h"
#include "chrome/browser/offline_pages/offline_page_model_factory.h"
#include "chrome/browser/offline_pages/offline_page_tab_helper.h"
#include "chrome/browser/offline_pages/offline_page_utils.h"
#include "chrome/browser/offline_pages/recent_tab_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_key.h"
#include "chrome/browser/profiles/profile_key_android.h"
#include "components/offline_pages/core/archive_validator.h"
#include "components/offline_pages/core/background/request_queue_results.h"
#include "components/offline_pages/core/background/save_page_request.h"
#include "components/offline_pages/core/offline_page_client_policy.h"
#include "components/offline_pages/core/offline_page_feature.h"
#include "components/offline_pages/core/offline_page_item.h"
#include "components/offline_pages/core/offline_page_model.h"
#include "components/offline_pages/core/offline_page_types.h"
#include "components/offline_pages/core/page_criteria.h"
#include "components/offline_pages/core/request_header/offline_page_header.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "net/base/filename_util.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/android/chrome_jni_headers/OfflinePageBridge_jni.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

namespace offline_pages {
namespace android {

namespace {

const char kOfflinePageBridgeKey[] = "offline-page-bridge";

static ScopedJavaLocalRef<jobject> JNI_SavePageRequest_ToJavaOfflinePageItem(
    JNIEnv* env,
    const OfflinePageItem& offline_page) {
  return Java_OfflinePageBridge_createOfflinePageItem(
      env, offline_page.url.spec(), offline_page.offline_id,
      offline_page.client_id.name_space, offline_page.client_id.id,
      offline_page.title, offline_page.file_path.value(),
      offline_page.file_size,
      offline_page.creation_time.InMillisecondsSinceUnixEpoch(),
      offline_page.access_count,
      offline_page.last_access_time.InMillisecondsSinceUnixEpoch(),
      offline_page.request_origin);
}

static ScopedJavaLocalRef<jobject> JNI_SavePageRequest_ToJavaDeletedPageInfo(
    JNIEnv* env,
    const OfflinePageItem& deleted_page) {
  return Java_OfflinePageBridge_createDeletedPageInfo(
      env, deleted_page.offline_id, deleted_page.client_id.name_space,
      deleted_page.client_id.id, deleted_page.request_origin);
}

void MultipleOfflinePageItemCallback(
    const ScopedJavaGlobalRef<JList<JOfflinePageItem>>& j_result_obj,
    const ScopedJavaGlobalRef<JCallback<JList<JOfflinePageItem>>>&
        j_callback_obj,
    const OfflinePageModel::MultipleOfflinePageItemResult& result) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  OfflinePageBridge::AddOfflinePageItemsToJavaList(env, j_result_obj, result);
  base::android::RunObjectCallbackAndroid(j_callback_obj, j_result_obj);
}

void SavePageCallback(const ScopedJavaGlobalRef<jobject>& j_callback_obj,
                      const GURL& url,
                      OfflinePageModel::SavePageResult result,
                      int64_t offline_id) {
  JNIEnv* env = jni_zero::AttachCurrentThread();

  Java_SavePageCallback_onSavePageDone(
      env, j_callback_obj, static_cast<int>(result), url.spec(), offline_id);
}

void DeletePageCallback(
    const ScopedJavaGlobalRef<JCallback<JInteger>>& j_callback_obj,
    OfflinePageModel::DeletePageResult result) {
  base::android::RunIntCallbackAndroid(j_callback_obj,
                                       static_cast<int32_t>(result));
}

void SelectPageCallback(
    const ScopedJavaGlobalRef<JCallback<JOfflinePageItem>>& j_callback_obj,
    const std::vector<OfflinePageItem>& result) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<JOfflinePageItem> j_result;

  if (!result.empty())
    j_result = JNI_SavePageRequest_ToJavaOfflinePageItem(env, result.front());
  base::android::RunObjectCallbackAndroid(j_callback_obj, j_result);
}

void SingleOfflinePageItemCallback(
    const ScopedJavaGlobalRef<JCallback<JOfflinePageItem>>& j_callback_obj,
    const OfflinePageItem* result) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<JOfflinePageItem> j_result;

  if (result)
    j_result = JNI_SavePageRequest_ToJavaOfflinePageItem(env, *result);
  base::android::RunObjectCallbackAndroid(j_callback_obj, j_result);
}

void RunLoadUrlParamsCallbackAndroid(
    const ScopedJavaGlobalRef<jobject>& j_callback_obj,
    const GURL& url,
    const OfflinePageHeader& offline_page_header) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<JLoadUrlParams> loadUrlParams =
      Java_OfflinePageBridge_createLoadUrlParams(
          env, url.spec(), offline_page_header.GetHeaderKeyString(),
          offline_page_header.GetHeaderValueString());
  // Keep offline_page_bridge.h's callback params untyped to avoid exposing
  // chrome_jni_headers in public_deps for JLoadUrlParams.
  base::android::RunObjectCallbackAndroid(
      j_callback_obj.As<JCallback<JLoadUrlParams>>(), loadUrlParams);
}

void ValidateFileCallback(
    offline_items_collection::LaunchLocation launch_location,
    const ScopedJavaGlobalRef<jobject>& j_callback_obj,
    int64_t offline_id,
    const GURL& url,
    const base::FilePath& file_path,
    bool is_trusted) {
  // If trusted, the launch url will be the http/https url of the offline
  // page. If the file path is content URI, directly open it. Otherwise, the
  // launch url will be the file URL pointing to the archive file of the offline
  // page.
  GURL launch_url;
  if (is_trusted)
    launch_url = url;
  else if (file_path.IsContentUri())
    launch_url = GURL(file_path.value());
  else
    launch_url = net::FilePathToFileURL(file_path);
  offline_pages::OfflinePageHeader offline_header;
  switch (launch_location) {
    case offline_items_collection::LaunchLocation::NOTIFICATION:
      offline_header.reason =
          offline_pages::OfflinePageHeader::Reason::NOTIFICATION;
      break;
    case offline_items_collection::LaunchLocation::PROGRESS_BAR:
      offline_header.reason =
          offline_pages::OfflinePageHeader::Reason::PROGRESS_BAR;
      break;
    case offline_items_collection::LaunchLocation::SUGGESTION:
      offline_header.reason =
          offline_pages::OfflinePageHeader::Reason::SUGGESTION;
      break;
    case offline_items_collection::LaunchLocation::DOWNLOAD_HOME:
      offline_header.reason =
          offline_pages::OfflinePageHeader::Reason::DOWNLOAD;
      break;
    case offline_items_collection::LaunchLocation::NET_ERROR_SUGGESTION:
      offline_header.reason =
          offline_pages::OfflinePageHeader::Reason::NET_ERROR_SUGGESTION;
      break;
    case offline_items_collection::LaunchLocation::DOWNLOAD_BUBBLE:
      NOTREACHED();
    case offline_items_collection::LaunchLocation::DOWNLOAD_INTERSTITIAL:
      offline_header.reason =
          offline_pages::OfflinePageHeader::Reason::DOWNLOAD;
      break;
  }
  offline_header.need_to_persist = true;
  offline_header.id = base::NumberToString(offline_id);

  RunLoadUrlParamsCallbackAndroid(j_callback_obj, launch_url, offline_header);
}

void PublishPageDone(
    const ScopedJavaGlobalRef<JCallback<jstring>>& j_published_callback_obj,
    const base::FilePath& file_path,
    SavePageResult result) {
  base::FilePath file_path_or_empty;
  if (result != SavePageResult::SUCCESS)
    file_path_or_empty = file_path;

  base::android::RunStringCallbackAndroid(j_published_callback_obj,
                                          file_path.value());
}

}  // namespace

static bool JNI_OfflinePageBridge_CanSavePage(const GURL& url) {
  return OfflinePageModel::CanSaveURL(url);
}

static ScopedJavaLocalRef<jobject>
JNI_OfflinePageBridge_GetOfflinePageBridgeForProfileKey(
    JNIEnv* env,
    JavaRef<JProfileKey> j_profile_key) {
  ProfileKey* profile_key =
      ProfileKeyAndroid::FromProfileKeyAndroid(j_profile_key);

  // Return null if there is no reasonable context for the provided Java
  // profile.
  if (profile_key == nullptr)
    return ScopedJavaLocalRef<jobject>();

  OfflinePageModel* offline_page_model =
      OfflinePageModelFactory::GetForKey(profile_key);

  // Return null if we cannot get an offline page model for provided profile.
  if (offline_page_model == nullptr)
    return ScopedJavaLocalRef<jobject>();

  OfflinePageBridge* bridge = static_cast<OfflinePageBridge*>(
      offline_page_model->GetUserData(kOfflinePageBridgeKey));
  if (!bridge) {
    bridge = new OfflinePageBridge(env, profile_key, offline_page_model);
    offline_page_model->SetUserData(kOfflinePageBridgeKey,
                                    base::WrapUnique(bridge));
  }

  return ScopedJavaLocalRef<jobject>(bridge->java_ref());
}

// static
ScopedJavaLocalRef<jobject> OfflinePageBridge::ConvertToJavaOfflinePage(
    JNIEnv* env,
    const OfflinePageItem& offline_page) {
  return JNI_SavePageRequest_ToJavaOfflinePageItem(env, offline_page);
}

// static
void OfflinePageBridge::AddOfflinePageItemsToJavaList(
    JNIEnv* env,
    JavaRef<jobject> j_result_obj,
    const std::vector<OfflinePageItem>& offline_pages) {
  for (const OfflinePageItem& offline_page : offline_pages) {
    Java_OfflinePageBridge_createOfflinePageAndAddToList(
        env, j_result_obj, offline_page.url.spec(), offline_page.offline_id,
        offline_page.client_id.name_space, offline_page.client_id.id,
        offline_page.title, offline_page.file_path.value(),
        offline_page.file_size,
        offline_page.creation_time.InMillisecondsSinceUnixEpoch(),
        offline_page.access_count,
        offline_page.last_access_time.InMillisecondsSinceUnixEpoch(),
        offline_page.request_origin);
  }
}

// static
std::string OfflinePageBridge::GetEncodedOriginApp(
    const content::WebContents* web_contents) {
  const TabAndroid* tab = TabAndroid::FromWebContents(web_contents);
  if (!tab) {
    return "";
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<jobject> j_tab = tab->GetJavaObject();
  if (!j_tab) {
    return "";
  }
  return Java_OfflinePageBridge_getEncodedOriginApp(env, j_tab);
}

OfflinePageBridge::OfflinePageBridge(JNIEnv* env,
                                     SimpleFactoryKey* key,
                                     OfflinePageModel* offline_page_model)
    : key_(key), offline_page_model_(offline_page_model) {
  ScopedJavaLocalRef<jobject> j_offline_page_bridge =
      Java_OfflinePageBridge_create(env, reinterpret_cast<int64_t>(this));
  java_ref_.Reset(j_offline_page_bridge);

  NotifyIfDoneLoading();
  offline_page_model_->AddObserver(this);
}

OfflinePageBridge::~OfflinePageBridge() {
  JNIEnv* env = jni_zero::AttachCurrentThread();

  // Native shutdown causes the destruction of |this|.
  Java_OfflinePageBridge_offlinePageBridgeDestroyed(env, java_ref_);
}

void OfflinePageBridge::OfflinePageModelLoaded(OfflinePageModel* model) {
  CHECK_EQ(offline_page_model_, model, base::NotFatalUntil::M161);
  NotifyIfDoneLoading();
}

void OfflinePageBridge::OfflinePageAdded(OfflinePageModel* model,
                                         const OfflinePageItem& added_page) {
  CHECK_EQ(offline_page_model_, model, base::NotFatalUntil::M161);
  JNIEnv* env = jni_zero::AttachCurrentThread();

  Java_OfflinePageBridge_offlinePageAdded(
      env, java_ref_,
      JNI_SavePageRequest_ToJavaOfflinePageItem(env, added_page));
}

void OfflinePageBridge::OfflinePageDeleted(const OfflinePageItem& item) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_OfflinePageBridge_offlinePageDeleted(
      env, java_ref_, JNI_SavePageRequest_ToJavaDeletedPageInfo(env, item));
}

void OfflinePageBridge::GetAllPages(JNIEnv* env,
                                    JavaRef<jobject> j_result_obj,
                                    JavaRef<jobject> j_callback_obj) {
  CHECK(j_result_obj, base::NotFatalUntil::M161);
  CHECK(j_callback_obj, base::NotFatalUntil::M161);

  offline_page_model_->GetAllPages(base::BindOnce(
      &MultipleOfflinePageItemCallback,
      ScopedJavaGlobalRef<JList<JOfflinePageItem>>(j_result_obj),
      ScopedJavaGlobalRef<JCallback<JList<JOfflinePageItem>>>(j_callback_obj)));
}

void OfflinePageBridge::GetPageByOfflineId(JNIEnv* env,
                                           int64_t offline_id,
                                           JavaRef<jobject> j_callback_obj) {
  offline_page_model_->GetPageByOfflineId(
      offline_id,
      base::BindOnce(
          &SingleOfflinePageItemCallback,
          ScopedJavaGlobalRef<JCallback<JOfflinePageItem>>(j_callback_obj)));
}

std::vector<ClientId> getClientIds(const std::vector<std::string>& name_spaces,
                                   const std::vector<std::string>& ids) {
  CHECK_EQ(name_spaces.size(), ids.size(), base::NotFatalUntil::M161);
  std::vector<ClientId> client_ids;

  for (size_t i = 0; i < name_spaces.size(); i++) {
    offline_pages::ClientId client_id;
    client_id.name_space = name_spaces[i];
    client_id.id = ids[i];
    client_ids.emplace_back(client_id);
  }

  return client_ids;
}

void OfflinePageBridge::DeletePagesByClientId(
    const std::vector<std::string>& namespaces,
    const std::vector<std::string>& ids,
    JavaRef<jobject> j_callback_obj) {
  PageCriteria criteria;
  criteria.client_ids = getClientIds(namespaces, ids);
  offline_page_model_->DeletePagesWithCriteria(
      criteria,
      base::BindOnce(&DeletePageCallback,
                     ScopedJavaGlobalRef<JCallback<JInteger>>(j_callback_obj)));
}

void OfflinePageBridge::DeletePagesByClientIdAndOrigin(
    const std::vector<std::string>& namespaces,
    const std::vector<std::string>& ids,
    const std::string& origin,
    JavaRef<jobject> j_callback_obj) {
  PageCriteria criteria;
  criteria.client_ids = getClientIds(namespaces, ids);
  criteria.request_origin = origin;
  offline_page_model_->DeletePagesWithCriteria(
      criteria,
      base::BindOnce(&DeletePageCallback,
                     ScopedJavaGlobalRef<JCallback<JInteger>>(j_callback_obj)));
}

void OfflinePageBridge::DeletePagesByOfflineId(
    std::vector<int64_t>&& offline_ids,
    JavaRef<jobject> j_callback_obj) {
  PageCriteria criteria;
  criteria.offline_ids = std::move(offline_ids);
  offline_page_model_->DeletePagesWithCriteria(
      criteria,
      base::BindOnce(&DeletePageCallback,
                     ScopedJavaGlobalRef<JCallback<JInteger>>(j_callback_obj)));
}

void OfflinePageBridge::GetPagesByClientId(
    JavaRef<jobject> j_result_obj,
    const std::vector<std::string>& namespaces,
    const std::vector<std::string>& ids,
    JavaRef<jobject> j_callback_obj) {
  std::vector<ClientId> client_ids = getClientIds(namespaces, ids);
  PageCriteria criteria;
  criteria.client_ids = client_ids;
  offline_page_model_->GetPagesWithCriteria(
      criteria,
      base::BindOnce(&MultipleOfflinePageItemCallback,
                     ScopedJavaGlobalRef<JList<JOfflinePageItem>>(j_result_obj),
                     ScopedJavaGlobalRef<JCallback<JList<JOfflinePageItem>>>(
                         j_callback_obj)));
}

void OfflinePageBridge::GetPagesByRequestOrigin(
    JNIEnv* env,
    JavaRef<jobject> j_result_obj,
    const std::string& request_origin,
    JavaRef<jobject> j_callback_obj) {
  PageCriteria criteria;
  criteria.request_origin = request_origin;
  offline_page_model_->GetPagesWithCriteria(
      criteria,
      base::BindOnce(&MultipleOfflinePageItemCallback,
                     ScopedJavaGlobalRef<JList<JOfflinePageItem>>(j_result_obj),
                     ScopedJavaGlobalRef<JCallback<JList<JOfflinePageItem>>>(
                         j_callback_obj)));
}

void OfflinePageBridge::GetPagesByNamespace(JNIEnv* env,
                                            JavaRef<jobject> j_result_obj,
                                            const std::string& namespace_str,
                                            JavaRef<jobject> j_callback_obj) {
  PageCriteria criteria;
  criteria.client_namespaces = std::vector<std::string>{namespace_str};
  offline_page_model_->GetPagesWithCriteria(
      criteria,
      base::BindOnce(&MultipleOfflinePageItemCallback,
                     ScopedJavaGlobalRef<JList<JOfflinePageItem>>(j_result_obj),
                     ScopedJavaGlobalRef<JCallback<JList<JOfflinePageItem>>>(
                         j_callback_obj)));
}

void OfflinePageBridge::SelectPageForOnlineUrl(
    const GURL& online_url,
    int tab_id,
    JavaRef<jobject> j_callback_obj) {
  CHECK(j_callback_obj, base::NotFatalUntil::M161);

  OfflinePageUtils::SelectPagesForURL(
      key_, online_url, tab_id,
      base::BindOnce(
          &SelectPageCallback,
          ScopedJavaGlobalRef<JCallback<JOfflinePageItem>>(j_callback_obj)));
}

void OfflinePageBridge::SavePage(JavaRef<jobject> j_callback_obj,
                                 content::WebContents* web_contents,
                                 const std::string& namespace_str,
                                 const std::string& client_id,
                                 const std::string& origin) {
  CHECK(j_callback_obj, base::NotFatalUntil::M161);
  CHECK(web_contents, base::NotFatalUntil::M161);

  OfflinePageModel::SavePageParams save_page_params;
  std::unique_ptr<OfflinePageArchiver> archiver;

  if (web_contents) {
    save_page_params.url = web_contents->GetLastCommittedURL();
    archiver = std::make_unique<OfflinePageMHTMLArchiver>();
  }

  save_page_params.client_id.name_space = namespace_str;
  save_page_params.client_id.id = client_id;
  save_page_params.is_background = false;
  save_page_params.request_origin = origin;

  offline_page_model_->SavePage(
      save_page_params, std::move(archiver), web_contents,
      base::BindOnce(&SavePageCallback,
                     ScopedJavaGlobalRef<jobject>(j_callback_obj),
                     save_page_params.url));
}

void OfflinePageBridge::PublishInternalPageByOfflineId(
    JNIEnv* env,
    const int64_t j_offline_id,
    JavaRef<jobject> j_published_callback) {
  OfflinePageModel* offline_page_model =
      OfflinePageModelFactory::GetForKey(key_);
  CHECK(offline_page_model, base::NotFatalUntil::M161);

  offline_page_model->GetPageByOfflineId(
      j_offline_id, base::BindOnce(&OfflinePageBridge::PublishInternalArchive,
                                   weak_ptr_factory_.GetWeakPtr(),
                                   ScopedJavaGlobalRef<JCallback<jstring>>(
                                       j_published_callback)));
}

void OfflinePageBridge::PublishInternalPageByGuid(
    JNIEnv* env,
    const std::string& guid,
    JavaRef<jobject> j_published_callback) {
  OfflinePageModel* offline_page_model =
      OfflinePageModelFactory::GetForKey(key_);
  CHECK(offline_page_model, base::NotFatalUntil::M161);
  PageCriteria criteria;
  criteria.guid = guid;
  criteria.maximum_matches = 1;
  offline_page_model->GetPagesWithCriteria(
      criteria,
      base::BindOnce(
          &OfflinePageBridge::PublishInternalArchiveOfFirstItem,
          weak_ptr_factory_.GetWeakPtr(),
          ScopedJavaGlobalRef<JCallback<jstring>>(j_published_callback)));
}

void OfflinePageBridge::PublishInternalArchiveOfFirstItem(
    const ScopedJavaGlobalRef<JCallback<jstring>>& j_callback_obj,
    const std::vector<OfflinePageItem>& offline_pages) {
  // Should only ever be called with 0 or 1 page.
  CHECK_GE(1UL, offline_pages.size(), base::NotFatalUntil::M161);
  if (offline_pages.empty()) {
    PublishInternalArchive(j_callback_obj, nullptr);
    return;
  }
  PublishInternalArchive(j_callback_obj, &offline_pages[0]);
}

void OfflinePageBridge::PublishInternalArchive(
    const ScopedJavaGlobalRef<JCallback<jstring>>& j_callback_obj,
    const OfflinePageItem* offline_page) {
  if (!offline_page) {
    PublishPageDone(j_callback_obj, base::FilePath(),
                    SavePageResult::CANCELLED);
    return;
  }
  OfflinePageModel* offline_page_model =
      OfflinePageModelFactory::GetForKey(key_);
  CHECK(offline_page_model, base::NotFatalUntil::M161);

  // If it has already been published, bail out.
  if (!offline_page_model->IsArchiveInInternalDir(offline_page->file_path)) {
    PublishPageDone(j_callback_obj, offline_page->file_path,
                    SavePageResult::ALREADY_EXISTS);
    return;
  }

  offline_page_model->PublishInternalArchive(
      *offline_page,
      base::BindOnce(&PublishPageDone, std::move(j_callback_obj)));
}

std::optional<std::string> OfflinePageBridge::GetOfflinePageHeaderForReload(
    content::WebContents* web_contents) {
  if (!web_contents) {
    return std::nullopt;
  }

  const offline_pages::OfflinePageHeader* offline_header =
      offline_pages::OfflinePageUtils::GetOfflineHeaderFromWebContents(
          web_contents);
  if (!offline_header) {
    return std::nullopt;
  }

  // Only replaces the reason field with "reload" value that is used to trigger
  // the network conditon check again in deciding whether to load the offline
  // page. All other fields in the offline header should still carry to the
  // reload request in order to keep the consistent behavior if we do decide to
  // load the offline page. For example, "id" field should be kept in order to
  // load the same offline version again if desired.
  offline_pages::OfflinePageHeader offline_header_for_reload = *offline_header;
  offline_header_for_reload.reason =
      offline_pages::OfflinePageHeader::Reason::RELOAD;
  return offline_header_for_reload.GetCompleteHeaderString();
}

bool OfflinePageBridge::IsShowingOfflinePreview(
    content::WebContents* web_contents) {
  if (!web_contents)
    return false;
  return offline_pages::OfflinePageUtils::IsShowingOfflinePreview(web_contents);
}

bool OfflinePageBridge::IsShowingDownloadButtonInErrorPage(
    content::WebContents* web_contents) {
  if (!web_contents)
    return false;
  return offline_pages::OfflinePageUtils::IsShowingDownloadButtonInErrorPage(
      web_contents);
}

void OfflinePageBridge::WillCloseTab(content::WebContents* web_contents) {
  CHECK(web_contents, base::NotFatalUntil::M161);
  if (!web_contents)
    return;

  tabs::TabInterface* tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  RecentTabHelper* tab_helper = tab ? RecentTabHelper::From(tab) : nullptr;
  if (tab_helper)
    tab_helper->WillCloseTab();
}

void OfflinePageBridge::ScheduleDownload(content::WebContents* web_contents,
                                         const std::string& namespace_str,
                                         const std::string& url_spec,
                                         int ui_action,
                                         const std::string& origin) {
  OfflinePageUtils::ScheduleDownload(
      web_contents, namespace_str, GURL(url_spec),
      static_cast<OfflinePageUtils::DownloadUIActionFlags>(ui_action), origin);
}

bool OfflinePageBridge::IsOfflinePage(content::WebContents* web_contents) {
  return offline_pages::OfflinePageUtils::GetOfflinePageFromWebContents(
             web_contents) != nullptr;
}

bool OfflinePageBridge::IsInPrivateDirectory(const std::string& file_path) {
  return offline_page_model_->IsArchiveInInternalDir(base::FilePath(file_path));
}

bool OfflinePageBridge::IsTemporaryNamespace(const std::string& name_space) {
  return GetPolicy(name_space).lifetime_type == LifetimeType::TEMPORARY;
}

ScopedJavaLocalRef<jobject> OfflinePageBridge::GetOfflinePage(
    JNIEnv* env,
    content::WebContents* web_contents) {
  const offline_pages::OfflinePageItem* offline_page =
      offline_pages::OfflinePageUtils::GetOfflinePageFromWebContents(
          web_contents);
  if (!offline_page)
    return ScopedJavaLocalRef<jobject>();

  return offline_pages::android::OfflinePageBridge::ConvertToJavaOfflinePage(
      env, *offline_page);
}

void OfflinePageBridge::GetLoadUrlParamsByOfflineId(
    JNIEnv* env,
    int64_t j_offline_id,
    int32_t launch_location,
    JavaRef<jobject> j_callback_obj) {
  ScopedJavaGlobalRef<jobject> j_callback_ref(j_callback_obj);

  offline_page_model_->GetPageByOfflineId(
      j_offline_id,
      base::BindOnce(&OfflinePageBridge::GetPageByOfflineIdDone,
                     weak_ptr_factory_.GetWeakPtr(),
                     static_cast<offline_items_collection::LaunchLocation>(
                         launch_location),
                     j_callback_ref));
}

void OfflinePageBridge::GetLoadUrlParamsForOpeningMhtmlFileOrContent(
    JNIEnv* env,
    const std::string& url_spec,
    JavaRef<jobject> j_callback_obj) {
  GURL url(url_spec);
  base::FilePath file_path;
  if (url.SchemeIsFile()) {
    net::FileURLToFilePath(url, &file_path);
  } else {
    CHECK(url.SchemeIs("content"), base::NotFatalUntil::M161);
    // Content URI can be embeded in the file path and FileStream knows how to
    // read it.
    file_path = base::FilePath(url.spec());
  }

  ScopedJavaGlobalRef<jobject> j_callback_ref(j_callback_obj);
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
      base::BindOnce(&ArchiveValidator::GetSizeAndComputeDigest, file_path),
      base::BindOnce(&OfflinePageBridge::GetSizeAndComputeDigestDone,
                     weak_ptr_factory_.GetWeakPtr(), j_callback_ref, url));
}

bool OfflinePageBridge::IsShowingTrustedOfflinePage(
    content::WebContents* web_contents) {
  if (!web_contents)
    return false;
  return offline_pages::OfflinePageUtils::IsShowingTrustedOfflinePage(
      web_contents);
}

GURL OfflinePageBridge::GetUntrustedOnlineUrl(
    content::WebContents* web_contents) {
  // Going through GetOfflinePageFromWebContents ensures the tab helper's info
  // is not stale relative to a pending navigation.
  if (!web_contents ||
      !offline_pages::OfflinePageUtils::GetOfflinePageFromWebContents(
          web_contents)) {
    return GURL();
  }
  OfflinePageTabHelper* tab_helper =
      OfflinePageTabHelper::FromWebContents(web_contents);
  // The tab helper only records this URL for untrusted pages. Checking here as
  // well keeps that guarantee local to this method, so a trusted page can
  // never be reloaded through an unverified URL.
  if (tab_helper->IsShowingTrustedOfflinePage()) {
    return GURL();
  }
  return tab_helper->untrusted_online_url();
}

void OfflinePageBridge::GetPageByOfflineIdDone(
    offline_items_collection::LaunchLocation launch_location,
    const ScopedJavaGlobalRef<jobject>& j_callback_obj,
    const OfflinePageItem* offline_page) {
  if (!offline_page) {
    // See RunLoadUrlParamsCallbackAndroid() for why j_callback_obj is untyped.
    base::android::RunObjectCallbackAndroid(
        j_callback_obj.As<JCallback<JLoadUrlParams>>(), nullptr);
    return;
  }

  if (offline_page_model_->IsArchiveInInternalDir(offline_page->file_path)) {
    ValidateFileCallback(launch_location, j_callback_obj,
                         offline_page->offline_id, offline_page->url,
                         offline_page->file_path, true /* is_trusted*/);
    return;
  }

  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
      base::BindOnce(&ArchiveValidator::ValidateFile, offline_page->file_path,
                     offline_page->file_size, offline_page->digest),
      base::BindOnce(&ValidateFileCallback, launch_location, j_callback_obj,
                     offline_page->offline_id, offline_page->url,
                     offline_page->file_path));
}

void OfflinePageBridge::GetSizeAndComputeDigestDone(
    const ScopedJavaGlobalRef<jobject>& j_callback_obj,
    const GURL& intent_url,
    std::pair<int64_t, std::string> size_and_digest) {
  // If size or digest can't be obtained, launch the intent URL.
  if (!size_and_digest.first || size_and_digest.second.empty()) {
    RunLoadUrlParamsCallbackAndroid(j_callback_obj, intent_url,
                                    offline_pages::OfflinePageHeader());
    return;
  }
  PageCriteria criteria;
  criteria.file_size = size_and_digest.first;
  criteria.digest = size_and_digest.second;
  criteria.maximum_matches = 1;
  offline_page_model_->GetPagesWithCriteria(
      criteria, base::BindOnce(&OfflinePageBridge::GetPageBySizeAndDigestDone,
                               weak_ptr_factory_.GetWeakPtr(), j_callback_obj,
                               intent_url));
}

void OfflinePageBridge::GetPageBySizeAndDigestDone(
    const ScopedJavaGlobalRef<jobject>& j_callback_obj,
    const GURL& intent_url,
    const std::vector<OfflinePageItem>& offline_pages) {
  GURL launch_url;
  offline_pages::OfflinePageHeader offline_header;
  if (!offline_pages.empty()) {
    const OfflinePageItem& offline_page = offline_pages[0];
    launch_url = offline_page.url;
    offline_header.reason =
        intent_url.SchemeIsFile()
            ? offline_pages::OfflinePageHeader::Reason::FILE_URL_INTENT
            : offline_pages::OfflinePageHeader::Reason::CONTENT_URL_INTENT;
    offline_header.need_to_persist = true;
    offline_header.id = base::NumberToString(offline_page.offline_id);
    offline_header.intent_url = intent_url;
  } else {
    // If the offline page can't be found, launch the intent URL.
    launch_url = intent_url;
  }
  RunLoadUrlParamsCallbackAndroid(j_callback_obj, launch_url, offline_header);
}

void OfflinePageBridge::NotifyIfDoneLoading() const {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_OfflinePageBridge_offlinePageModelLoaded(env, java_ref_);
}


ScopedJavaLocalRef<jobject> OfflinePageBridge::CreateClientId(
    JNIEnv* env,
    const ClientId& client_id) const {
  return Java_OfflinePageBridge_createClientId(env, client_id.name_space,
                                               client_id.id);
}

}  // namespace android
}  // namespace offline_pages

DEFINE_JNI(OfflinePageBridge)
