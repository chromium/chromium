// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/data_sharing/public/android/conversion_utils.h"

#include "base/android/jni_string.h"
#include "components/data_sharing/public/features.h"
#include "components/data_sharing/public/group_data.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "google_apis/gaia/gaia_id.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/data_sharing/public/jni_headers/DataSharingConversionUtils_jni.h"
#include "components/data_sharing/public/jni_headers/DataSharingNetworkResult_jni.h"
#include "components/data_sharing/public/jni_headers/GroupData_jni.h"
#include "components/data_sharing/public/jni_headers/GroupMember_jni.h"
#include "components/data_sharing/public/jni_headers/GroupToken_jni.h"
#include "components/data_sharing/public/jni_headers/SharedTabGroupPreview_jni.h"
#include "components/data_sharing/public/jni_headers/TabPreview_jni.h"

using jni_zero::ScopedJavaLocalRef;

namespace data_sharing::conversion {

ScopedJavaLocalRef<JGroupMember> CreateJavaGroupMember(
    JNIEnv* env,
    const GroupMember& member) {
  return GroupMemberJni::createGroupMember(
      env, member.gaia_id, member.display_name, member.email,
      static_cast<int>(member.role), member.avatar_url, member.given_name);
}

ScopedJavaLocalRef<JGroupToken> CreateJavaGroupToken(JNIEnv* env,
                                                     const GroupToken& token) {
  return GroupTokenJni::createGroupToken(env, token.group_id.value(),
                                         token.access_token);
}

ScopedJavaLocalRef<JGroupData> CreateJavaGroupData(
    JNIEnv* env,
    const GroupData& group_data) {
  std::vector<ScopedJavaLocalRef<JGroupMember>> j_members;
  j_members.reserve(group_data.members.size());
  for (const GroupMember& member : group_data.members) {
    j_members.push_back(CreateJavaGroupMember(env, member));
  }
  return GroupDataJni::createGroupData(
      env, group_data.group_token.group_id.value(), group_data.display_name,
      j_members, group_data.group_token.access_token);
}

ScopedJavaLocalRef<JSharedTabGroupPreview> CreateJavaSharedTabGroupPreview(
    JNIEnv* env,
    const SharedTabGroupPreview& preview) {
  std::vector<ScopedJavaLocalRef<JTabPreview>> j_tabs;
  for (const auto& tab : preview.tabs) {
    j_tabs.push_back(
        TabPreviewJni::createTabPreview(env, tab.url, tab.GetDisplayUrl()));
  }

  return SharedTabGroupPreviewJni::createSharedTabGroupPreview(
      env, preview.title, j_tabs);
}

ScopedJavaLocalRef<JDataSharingNetworkResult> CreateDataSharingNetworkResult(
    JNIEnv* env,
    DataSharingNetworkLoader::LoadResult* response) {
  if (response == nullptr) {
    return nullptr;
  }

  return DataSharingNetworkResultJni::createDataSharingNetworkResult(
      env, response->result_bytes, static_cast<int>(response->status),
      response->network_error_code);
}

}  // namespace data_sharing::conversion

namespace data_sharing {

// static
static int32_t JNI_DataSharingConversionUtils_GetServerEnvironment() {
  return static_cast<int32_t>(data_sharing::features::GetServerEnvironment());
}

}  // namespace data_sharing

DEFINE_JNI(DataSharingConversionUtils)
DEFINE_JNI(DataSharingNetworkResult)
DEFINE_JNI(GroupData)
DEFINE_JNI(GroupMember)
DEFINE_JNI(GroupToken)
DEFINE_JNI(SharedTabGroupPreview)
DEFINE_JNI(TabPreview)
