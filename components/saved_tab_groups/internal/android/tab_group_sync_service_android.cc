// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/saved_tab_groups/internal/android/tab_group_sync_service_android.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/uuid.h"
#include "components/saved_tab_groups/internal/android/versioning_message_controller_android.h"
#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_bridge.h"
#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_utils.h"
#include "components/saved_tab_groups/public/collaboration_finder.h"
#include "components/saved_tab_groups/public/tab_group_sync_service.h"
#include "components/saved_tab_groups/public/types.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/saved_tab_groups/internal/jni_headers/TabGroupSyncServiceImpl_jni.h"

using base::android::RunBooleanCallbackAndroid;
using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using jni_zero::ScopedJavaLocalRef;

namespace tab_groups {
namespace {

const char kTabGroupSyncServiceBridgeKey[] = "tab_group_sync_service_bridge";
const int kInvalidTabId = -1;

}  // namespace

// This function is declared in tab_group_sync_service.h and
// should be linked in to any binary using TabGroupSyncService::GetJavaObject.
// static
ScopedJavaLocalRef<JTabGroupSyncService> TabGroupSyncService::GetJavaObject(
    TabGroupSyncService* service) {
  if (!service->GetUserData(kTabGroupSyncServiceBridgeKey)) {
    service->SetUserData(kTabGroupSyncServiceBridgeKey,
                         std::make_unique<TabGroupSyncServiceAndroid>(service));
  }

  TabGroupSyncServiceAndroid* bridge = static_cast<TabGroupSyncServiceAndroid*>(
      service->GetUserData(kTabGroupSyncServiceBridgeKey));

  return bridge->GetJavaObject();
}

TabGroupSyncServiceAndroid::TabGroupSyncServiceAndroid(
    TabGroupSyncService* tab_group_sync_service)
    : tab_group_sync_service_(tab_group_sync_service) {
  DCHECK(tab_group_sync_service_);
  JNIEnv* env = AttachCurrentThread();
  versioning_messaging_controller_android_ =
      std::make_unique<VersioningMessageControllerAndroid>(
          tab_group_sync_service_->GetVersioningMessageController());
  java_obj_.Reset(env, TabGroupSyncServiceImplJni::create(
                           env, reinterpret_cast<int64_t>(this)));
  tab_group_sync_service_->AddObserver(this);
}

TabGroupSyncServiceAndroid::~TabGroupSyncServiceAndroid() {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->clearNativePtr(env);
  tab_group_sync_service_->RemoveObserver(this);
}

ScopedJavaLocalRef<JTabGroupSyncService>
TabGroupSyncServiceAndroid::GetJavaObject() {
  // TabGroupSyncServiceImpl implements TabGroupSyncService, and generated
  // mirror types are flat.
  return ScopedJavaLocalRef<JTabGroupSyncService>(
      java_obj_.As<JTabGroupSyncService>());
}

void TabGroupSyncServiceAndroid::OnInitialized() {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onInitialized(env);
}

void TabGroupSyncServiceAndroid::OnTabGroupAdded(const SavedTabGroup& group,
                                                 TriggerSource source) {
  JNIEnv* env = AttachCurrentThread();
  auto j_group = TabGroupSyncConversionsBridge::CreateGroup(env, group);
  java_obj_->onTabGroupAdded(env, j_group, static_cast<int32_t>(source));
}

void TabGroupSyncServiceAndroid::OnTabGroupUpdated(const SavedTabGroup& group,
                                                   TriggerSource source) {
  JNIEnv* env = AttachCurrentThread();
  auto j_group = TabGroupSyncConversionsBridge::CreateGroup(env, group);
  java_obj_->onTabGroupUpdated(env, j_group, static_cast<int32_t>(source));
}

void TabGroupSyncServiceAndroid::OnTabGroupRemoved(
    const LocalTabGroupID& local_id,
    TriggerSource source) {
  JNIEnv* env = AttachCurrentThread();
  auto j_group_id =
      TabGroupSyncConversionsBridge::ToJavaTabGroupId(env, local_id);
  java_obj_->onTabGroupRemovedWithLocalId(env, j_group_id,
                                          static_cast<int32_t>(source));
}

void TabGroupSyncServiceAndroid::OnTabGroupRemoved(const base::Uuid& sync_id,
                                                   TriggerSource source) {
  JNIEnv* env = AttachCurrentThread();
  java_obj_->onTabGroupRemovedWithSyncId(env, sync_id.AsLowercaseString(),
                                         static_cast<int32_t>(source));
}

void TabGroupSyncServiceAndroid::OnTabGroupLocalIdChanged(
    const base::Uuid& sync_id,
    const std::optional<LocalTabGroupID>& local_id) {
  JNIEnv* env = AttachCurrentThread();
  auto j_local_id =
      TabGroupSyncConversionsBridge::ToJavaTabGroupId(env, local_id);
  java_obj_->onTabGroupLocalIdChanged(env, sync_id.AsLowercaseString(),
                                      j_local_id);
}

void TabGroupSyncServiceAndroid::AddGroup(
    JNIEnv* env,
    JavaRef<JSavedTabGroup> j_saved_tab_group) {
  // Create an empty SavedTabGroup.
  SavedTabGroup group(std::u16string(), tab_groups::TabGroupColorId::kGrey,
                      std::vector<SavedTabGroupTab>());

  // Pass around the group pointer and populate the fields from Java.
  TabGroupSyncConversionsBridge::FillNativeSavedTabGroup(
      env, reinterpret_cast<int64_t>(&group), j_saved_tab_group);

  // Add the group to the service.
  tab_group_sync_service_->AddGroup(std::move(group));
}

void TabGroupSyncServiceAndroid::RemoveGroupByLocalId(
    JNIEnv* env,
    JavaRef<JLocalTabGroupId> j_local_group_id) {
  auto group_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_local_group_id);
  tab_group_sync_service_->RemoveGroup(group_id);
}

void TabGroupSyncServiceAndroid::RemoveGroupBySyncId(
    const std::string& sync_group_id) {
  tab_group_sync_service_->RemoveGroup(
      base::Uuid::ParseLowercase(sync_group_id));
}

void TabGroupSyncServiceAndroid::UpdateVisualData(
    JNIEnv* env,
    JavaRef<JLocalTabGroupId> j_group_id,
    std::u16string&& title,
    int32_t j_color) {
  auto group_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_group_id);
  auto color = static_cast<tab_groups::TabGroupColorId>(j_color);
  TabGroupVisualData visual_data(std::move(title), color,
                                 /*is_collapsed=*/false);
  tab_group_sync_service_->UpdateVisualData(group_id, visual_data);
}

void TabGroupSyncServiceAndroid::MakeTabGroupShared(
    JNIEnv* env,
    JavaRef<JLocalTabGroupId> j_group_id,
    std::string&& collaboration_id,
    JavaRef<JCallback<JBoolean>> j_callback) {
  LocalTabGroupID tab_group_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_group_id);

  TabGroupSyncService::TabGroupSharingCallback native_sharing_callback;
  if (j_callback) {
    native_sharing_callback = base::BindOnce(
        [](jni_zero::JavaRef<JCallback<JBoolean>> j_callback,
           TabGroupSyncService::TabGroupSharingResult result) {
          bool success =
              (result == TabGroupSyncService::TabGroupSharingResult::kSuccess);
          base::android::RunBooleanCallbackAndroid(j_callback, success);
        },
        ScopedJavaGlobalRef<JCallback<JBoolean>>(j_callback));
  }

  tab_group_sync_service_->MakeTabGroupShared(
      tab_group_id, syncer::CollaborationId(std::move(collaboration_id)),
      std::move(native_sharing_callback));
}

void TabGroupSyncServiceAndroid::AboutToUnShareTabGroup(
    JNIEnv* env,
    JavaRef<JLocalTabGroupId> j_group_id,
    JavaRef<JCallback<JBoolean>> j_callback) {
  LocalTabGroupID tab_group_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_group_id);
  tab_group_sync_service_->AboutToUnShareTabGroup(
      tab_group_id, base::BindOnce(
                        [](jni_zero::JavaRef<JCallback<JBoolean>> j_callback) {
                          base::android::RunBooleanCallbackAndroid(j_callback,
                                                                   true);
                        },
                        ScopedJavaGlobalRef<JCallback<JBoolean>>(j_callback)));
}

void TabGroupSyncServiceAndroid::OnTabGroupUnShareComplete(
    JNIEnv* env,
    JavaRef<JLocalTabGroupId> j_group_id,
    const bool j_success) {
  LocalTabGroupID tab_group_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_group_id);
  tab_group_sync_service_->OnTabGroupUnShareComplete(tab_group_id, j_success);
}

void TabGroupSyncServiceAndroid::AddTab(JNIEnv* env,
                                        JavaRef<JLocalTabGroupId> j_group_id,
                                        int32_t j_tab_id,
                                        const std::u16string& title,
                                        const GURL& url,
                                        int32_t j_position) {
  auto group_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_group_id);
  auto tab_id = FromJavaTabId(j_tab_id);
  std::optional<size_t> position =
      j_position < 0 ? std::nullopt : std::make_optional<size_t>(j_position);
  tab_group_sync_service_->AddTab(group_id, tab_id, title, url, position);
}

void TabGroupSyncServiceAndroid::UpdateTab(JNIEnv* env,
                                           JavaRef<JLocalTabGroupId> j_group_id,
                                           int32_t j_tab_id,
                                           const std::u16string& title,
                                           const GURL& url) {
  auto group_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_group_id);
  auto tab_id = FromJavaTabId(j_tab_id);
  tab_group_sync_service_->NavigateTab(group_id, tab_id, url, title);
}

void TabGroupSyncServiceAndroid::RemoveTab(JNIEnv* env,
                                           JavaRef<JLocalTabGroupId> j_group_id,
                                           int32_t j_tab_id) {
  auto group_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_group_id);
  auto tab_id = FromJavaTabId(j_tab_id);
  tab_group_sync_service_->RemoveTab(group_id, tab_id);
}

void TabGroupSyncServiceAndroid::MoveTab(JNIEnv* env,
                                         JavaRef<JLocalTabGroupId> j_group_id,
                                         int32_t j_tab_id,
                                         int j_new_index_in_group) {
  auto group_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_group_id);
  auto tab_id = FromJavaTabId(j_tab_id);
  tab_group_sync_service_->MoveTab(group_id, tab_id, j_new_index_in_group);
}

void TabGroupSyncServiceAndroid::SetTabSelected(
    JNIEnv* env,
    JavaRef<JLocalTabGroupId> j_group_id,
    int32_t j_tab_id,
    const std::u16string& tab_title) {
  std::optional<LocalTabGroupID> group_id;
  if (j_group_id) {
    group_id =
        TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_group_id);
  }
  auto tab_id = FromJavaTabId(j_tab_id);
  tab_group_sync_service_->OnTabSelected(group_id, tab_id, tab_title);
}

std::vector<std::string> TabGroupSyncServiceAndroid::GetAllGroupIds() {
  std::vector<std::string> sync_ids;
  const auto& groups = tab_group_sync_service_->GetAllGroups();
  for (const auto& group : groups) {
    sync_ids.emplace_back(group.saved_guid().AsLowercaseString());
  }

  return sync_ids;
}

ScopedJavaLocalRef<JSavedTabGroup>
TabGroupSyncServiceAndroid::GetGroupBySyncGroupId(
    JNIEnv* env,
    const std::string& sync_group_id) {
  std::optional<SavedTabGroup> group = tab_group_sync_service_->GetGroup(
      base::Uuid::ParseLowercase(sync_group_id));
  if (!group.has_value()) {
    return nullptr;
  }

  return TabGroupSyncConversionsBridge::CreateGroup(env, group.value());
}

ScopedJavaLocalRef<JSavedTabGroup>
TabGroupSyncServiceAndroid::GetGroupByLocalGroupId(
    JNIEnv* env,
    JavaRef<JLocalTabGroupId> j_local_group_id) {
  auto local_group_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_local_group_id);
  std::optional<SavedTabGroup> group =
      tab_group_sync_service_->GetGroup(local_group_id);
  if (!group.has_value()) {
    return nullptr;
  }
  return TabGroupSyncConversionsBridge::CreateGroup(env, group.value());
}

int32_t TabGroupSyncServiceAndroid::GetArchivedGroupCount() {
  int count = 0;
  for (const auto* group : tab_group_sync_service_->ReadAllGroups()) {
    if (group->archival_time().has_value()) {
      count++;
    }
  }
  return count;
}

std::vector<ScopedJavaLocalRef<JLocalTabGroupId>>
TabGroupSyncServiceAndroid::GetDeletedGroupIds(JNIEnv* env) {
  auto group_ids = tab_group_sync_service_->GetDeletedGroupIds();
  std::vector<ScopedJavaLocalRef<JLocalTabGroupId>> j_group_ids;
  j_group_ids.reserve(group_ids.size());
  for (const auto& group_id : group_ids) {
    auto j_group_id =
        TabGroupSyncConversionsBridge::ToJavaTabGroupId(env, group_id);
    j_group_ids.emplace_back(j_group_id);
  }
  return j_group_ids;
}

void TabGroupSyncServiceAndroid::UpdateLocalTabGroupMapping(
    JNIEnv* env,
    const std::string& sync_id,
    JavaRef<JLocalTabGroupId> j_local_id,
    int32_t j_opening_source) {
  auto local_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_local_id);
  auto opening_source = static_cast<OpeningSource>(j_opening_source);
  tab_group_sync_service_->UpdateLocalTabGroupMapping(
      base::Uuid::ParseLowercase(sync_id), local_id, opening_source);
}

void TabGroupSyncServiceAndroid::RemoveLocalTabGroupMapping(
    JNIEnv* env,
    JavaRef<JLocalTabGroupId> j_local_id,
    int32_t j_closing_source) {
  auto local_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_local_id);
  auto closing_source = static_cast<ClosingSource>(j_closing_source);
  tab_group_sync_service_->RemoveLocalTabGroupMapping(local_id, closing_source);
}

void TabGroupSyncServiceAndroid::UpdateLocalTabId(
    JNIEnv* env,
    JavaRef<JLocalTabGroupId> j_group_id,
    const std::string& sync_tab_id,
    int32_t j_local_tab_id) {
  auto local_group_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_group_id);
  auto local_tab_id = FromJavaTabId(j_local_tab_id);
  tab_group_sync_service_->UpdateLocalTabId(
      local_group_id, base::Uuid::ParseLowercase(sync_tab_id), local_tab_id);
}

bool TabGroupSyncServiceAndroid::IsRemoteDevice(std::string&& sync_cache_guid) {
  // Move into the temporary std::optional<std::string> parameter.
  return tab_group_sync_service_->IsRemoteDevice(std::move(sync_cache_guid));
}

bool TabGroupSyncServiceAndroid::IsSavedBridgeSyncing() const {
  return tab_group_sync_service_->IsSavedBridgeSyncing();
}

bool TabGroupSyncServiceAndroid::WasTabGroupClosedLocally(
    const std::string& sync_tab_group_id) {
  return tab_group_sync_service_->WasTabGroupClosedLocally(
      base::Uuid::ParseLowercase(sync_tab_group_id));
}

void TabGroupSyncServiceAndroid::RecordTabGroupEvent(
    JNIEnv* env,
    int32_t j_event_type,
    JavaRef<JLocalTabGroupId> j_local_group_id,
    int32_t j_local_tab_id,
    int32_t j_opening_source,
    int32_t j_closing_source) {
  EventDetails event_details(static_cast<TabGroupEvent>(j_event_type));
  event_details.local_tab_group_id =
      TabGroupSyncConversionsBridge::FromJavaTabGroupId(env, j_local_group_id);
  if (j_local_tab_id != kInvalidTabId) {
    event_details.local_tab_id = FromJavaTabId(j_local_tab_id);
  }

  auto opening_source = static_cast<OpeningSource>(j_opening_source);
  if (opening_source != OpeningSource::kUnknown) {
    event_details.opening_source = opening_source;
  }

  auto closing_source = static_cast<ClosingSource>(j_closing_source);
  if (closing_source != ClosingSource::kUnknown) {
    event_details.closing_source = closing_source;
  }

  tab_group_sync_service_->RecordTabGroupEvent(event_details);
}

void TabGroupSyncServiceAndroid::UpdateArchivalStatus(
    const std::string& sync_group_id,
    const bool j_archival_status) {
  tab_group_sync_service_->UpdateArchivalStatus(
      base::Uuid::ParseLowercase(sync_group_id), j_archival_status);
}

ScopedJavaLocalRef<JVersioningMessageController>
TabGroupSyncServiceAndroid::GetVersioningMessageController() {
  // VersioningMessageControllerImpl implements VersioningMessageController, and
  // generated mirror types are flat.
  return versioning_messaging_controller_android_->GetJavaObject()
      .As<JVersioningMessageController>();
}

void TabGroupSyncServiceAndroid::SetCollaborationAvailableInFinderForTesting(
    std::string&& collaboration_id) {
  tab_group_sync_service_->GetCollaborationFinderForTesting()
      ->SetCollaborationAvailableForTesting(
          syncer::CollaborationId(std::move(collaboration_id)));
}

}  // namespace tab_groups

DEFINE_JNI(TabGroupSyncServiceImpl)
