// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_DATA_SHARING_PUBLIC_ANDROID_CONVERSION_UTILS_H_
#define COMPONENTS_DATA_SHARING_PUBLIC_ANDROID_CONVERSION_UTILS_H_

#include <set>

#include "components/data_sharing/public/data_sharing_network_loader.h"
#include "components/data_sharing/public/group_data.h"
#include "components/data_sharing/public/jni_headers/DataSharingNetworkResult_shared_jni.h"
#include "components/data_sharing/public/jni_headers/GroupData_shared_jni.h"
#include "components/data_sharing/public/jni_headers/GroupMember_shared_jni.h"
#include "components/data_sharing/public/jni_headers/GroupToken_shared_jni.h"
#include "components/data_sharing/public/jni_headers/SharedTabGroupPreview_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace data_sharing::conversion {

// Creates an object of org.chromium.components.data_sharing.GroupMember.
jni_zero::ScopedJavaLocalRef<JGroupMember> CreateJavaGroupMember(
    JNIEnv* env,
    const GroupMember& member);

// Creates an object of org.chromium.components.data_sharing.GroupToken.
jni_zero::ScopedJavaLocalRef<JGroupToken> CreateJavaGroupToken(
    JNIEnv* env,
    const GroupToken& token);

// Creates an object of org.chromium.components.data_sharing.GroupData.
jni_zero::ScopedJavaLocalRef<JGroupData> CreateJavaGroupData(
    JNIEnv* env,
    const GroupData& group_data);

jni_zero::ScopedJavaLocalRef<JArray<JGroupData>> CreateGroupedDataArray(
    JNIEnv* env,
    const std::set<GroupData>& data);

// Creates an object of
// org.chromium.components.data_sharing.SharedTabGroupPreview.
jni_zero::ScopedJavaLocalRef<JSharedTabGroupPreview>
CreateJavaSharedTabGroupPreview(JNIEnv* env,
                                const SharedTabGroupPreview& preview);

jni_zero::ScopedJavaLocalRef<JDataSharingNetworkResult>
CreateDataSharingNetworkResult(JNIEnv* env,
                               DataSharingNetworkLoader::LoadResult* response);

}  // namespace data_sharing::conversion

#endif  // COMPONENTS_DATA_SHARING_PUBLIC_ANDROID_CONVERSION_UTILS_H_
