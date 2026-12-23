// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/offline_pages/android/request_coordinator_bridge.h"

#include <stdint.h>

#include <utility>

#include "base/android/callback_android.h"
#include "base/android/jni_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "chrome/browser/offline_pages/request_coordinator_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/offline_pages/core/background/request_coordinator.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/RequestCoordinatorBridge_jni.h"
#include "chrome/android/chrome_jni_headers/SavePageRequest_jni.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

namespace offline_pages {
namespace android {

namespace {

void OnGetAllRequestsDone(
    const ScopedJavaGlobalRef<JCallback<JArray<JSavePageRequest>>>&
        j_callback_obj,
    std::vector<std::unique_ptr<SavePageRequest>> all_requests) {
  JNIEnv* env = jni_zero::AttachCurrentThread();

  ScopedJavaLocalRef<JArray<JSavePageRequest>> j_result_obj =
      CreateJavaSavePageRequests(env, std::move(all_requests));
  base::android::RunObjectCallbackAndroid(j_callback_obj, j_result_obj);
}

UpdateRequestResult ToUpdateRequestResult(ItemActionStatus status) {
  switch (status) {
    case ItemActionStatus::SUCCESS:
      return UpdateRequestResult::SUCCESS;
    case ItemActionStatus::NOT_FOUND:
      return UpdateRequestResult::REQUEST_DOES_NOT_EXIST;
    case ItemActionStatus::STORE_ERROR:
      return UpdateRequestResult::STORE_FAILURE;
    case ItemActionStatus::ALREADY_EXISTS:
      NOTREACHED();
  }
  return UpdateRequestResult::STORE_FAILURE;
}

void OnRemoveRequestsDone(
    const ScopedJavaGlobalRef<
        JRequestCoordinatorBridge_RequestsRemovedCallback>& j_callback_obj,
    const MultipleItemStatuses& removed_request_results) {
  JNIEnv* env = jni_zero::AttachCurrentThread();

  std::vector<int> update_request_results;
  std::vector<int64_t> update_request_ids;

  for (const std::pair<int64_t, ItemActionStatus>& remove_result :
       removed_request_results) {
    update_request_ids.emplace_back(std::get<0>(remove_result));
    update_request_results.emplace_back(
        static_cast<int>(ToUpdateRequestResult(std::get<1>(remove_result))));
  }

  ScopedJavaLocalRef<JArray<int64_t>> j_result_ids =
      base::android::ToJavaLongArray(env, update_request_ids);
  ScopedJavaLocalRef<JArray<int32_t>> j_result_codes =
      base::android::ToJavaIntArray(env, update_request_results);

  j_callback_obj->onResult(env, j_result_ids, j_result_codes);
}

void SavePageLaterCallback(
    const ScopedJavaGlobalRef<JCallback<JInteger>>& j_callback_obj,
    AddRequestResult value) {
  base::android::RunIntCallbackAndroid(j_callback_obj,
                                       static_cast<int32_t>(value));
}

}  // namespace

ScopedJavaLocalRef<JArray<JSavePageRequest>> CreateJavaSavePageRequests(
    JNIEnv* env,
    const std::vector<std::unique_ptr<SavePageRequest>>& requests) {
  ScopedJavaLocalRef<jclass> save_page_request_clazz = jni_zero::GetClass(
      env, "org/chromium/chrome/browser/offlinepages/SavePageRequest");
  ScopedJavaLocalRef<JArray<JSavePageRequest>> joa =
      jni_zero::NewArray<JSavePageRequest>(env, requests.size(),
                                           save_page_request_clazz.obj());

  for (size_t i = 0; i < requests.size(); ++i) {
    const SavePageRequest& request = *(requests[i]);
    ScopedJavaLocalRef<JSavePageRequest> j_save_page_request =
        SavePageRequestJni::create(
            env, static_cast<int>(request.request_state()),
            request.request_id(), request.url().spec(),
            request.client_id().name_space, request.client_id().id,
            request.request_origin(),
            static_cast<int>(request.auto_fetch_notification_state()));
    joa.Set(env, i, j_save_page_request);
  }

  return joa;
}

static JNI_EXPORT void JNI_RequestCoordinatorBridge_SavePageLater(
    Profile* profile,
    JavaRef<JCallback<JInteger>> j_callback_obj,
    const std::string& url_spec,
    const std::string& namespace_str,
    const std::string& client_id_str,
    const std::string& origin,
    bool user_requested) {
  CHECK(j_callback_obj, base::NotFatalUntil::M161);

  offline_pages::ClientId client_id;
  client_id.name_space = namespace_str;
  client_id.id = client_id_str;

  RequestCoordinator* coordinator =
      offline_pages::RequestCoordinatorFactory::GetForBrowserContext(profile);

  if (!coordinator) {
    // Callback with null to signal that results are unavailable.
    base::android::RunObjectCallbackAndroid(j_callback_obj, nullptr);
    return;
  }

  RequestCoordinator::SavePageLaterParams params;
  params.url = GURL(url_spec);
  params.client_id = client_id;
  params.user_requested = user_requested;
  params.availability =
      RequestCoordinator::RequestAvailability::ENABLED_FOR_OFFLINER;
  params.request_origin = origin;

  coordinator->SavePageLater(
      params,
      base::BindOnce(&SavePageLaterCallback,
                     ScopedJavaGlobalRef<JCallback<JInteger>>(j_callback_obj)));
}

static JNI_EXPORT void JNI_RequestCoordinatorBridge_GetRequestsInQueue(
    Profile* profile,
    JavaRef<JCallback<JArray<JSavePageRequest>>> j_callback_obj) {
  ScopedJavaGlobalRef<JCallback<JArray<JSavePageRequest>>> j_callback_ref(
      j_callback_obj);

  RequestCoordinator* coordinator =
      offline_pages::RequestCoordinatorFactory::GetForBrowserContext(profile);

  if (!coordinator) {
    // Callback with null to signal that results are unavailable.
    base::android::RunObjectCallbackAndroid(j_callback_obj, nullptr);
    return;
  }

  coordinator->GetAllRequests(
      base::BindOnce(&OnGetAllRequestsDone, j_callback_ref));
}

static JNI_EXPORT void JNI_RequestCoordinatorBridge_RemoveRequestsFromQueue(
    JNIEnv* env,
    Profile* profile,
    JavaRef<JArray<int64_t>> j_request_ids_array,
    JavaRef<JRequestCoordinatorBridge_RequestsRemovedCallback> j_callback_obj) {
  std::vector<int64_t> request_ids;
  base::android::JavaLongArrayToInt64Vector(env, j_request_ids_array,
                                            &request_ids);
  ScopedJavaGlobalRef<JRequestCoordinatorBridge_RequestsRemovedCallback>
      j_callback_ref(j_callback_obj);

  RequestCoordinator* coordinator =
      offline_pages::RequestCoordinatorFactory::GetForBrowserContext(profile);

  if (!coordinator) {
    // RequestsRemovedCallback does not implement org.chromium.base.Callback and
    // wraps a non-null Callback<List<RequestRemovedResult>>, so report an empty
    // result through onResult() instead of RunObjectCallbackAndroid().
    OnRemoveRequestsDone(j_callback_ref, {});
    return;
  }

  coordinator->RemoveRequests(
      request_ids, base::BindOnce(&OnRemoveRequestsDone, j_callback_ref));
}

}  // namespace android
}  // namespace offline_pages

DEFINE_JNI(RequestCoordinatorBridge)
DEFINE_JNI(SavePageRequest)
