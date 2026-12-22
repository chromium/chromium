// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_COLLABORATION_INTERNAL_ANDROID_MESSAGING_CONVERSION_UTILS_H_
#define COMPONENTS_COLLABORATION_INTERNAL_ANDROID_MESSAGING_CONVERSION_UTILS_H_

#include <set>

#include "components/collaboration/internal/messaging_jni_headers/ConversionUtils_shared_jni.h"
#include "components/collaboration/public/messaging/activity_log.h"
#include "components/collaboration/public/messaging/message.h"
#include "third_party/jni_zero/jni_zero.h"

namespace collaboration::messaging::android {

// Helper method to convert a PersistentMessage C++ object to a
// PersistentMessage Java object.
jni_zero::ScopedJavaLocalRef<JPersistentMessage> PersistentMessageToJava(
    JNIEnv* env,
    const PersistentMessage& message);

// Helper method to convert a PersistentMessage C++ list to a
// List<PersistentMessage> Java object.
jni_zero::ScopedJavaLocalRef<JList<JPersistentMessage>>
PersistentMessagesToJava(JNIEnv* env,
                         const std::vector<PersistentMessage>& messages);

// Helper method to convert an InstantMessage C++ object to a
// InstantMessage Java object.
jni_zero::ScopedJavaLocalRef<JInstantMessage> InstantMessageToJava(
    JNIEnv* env,
    const InstantMessage& message);

jni_zero::ScopedJavaLocalRef<JSet<jstring>> UuidSetToJavaStringSet(
    JNIEnv* env,
    const std::set<base::Uuid>& uuids);

// Helper method to convert a ActivityLogItem C++ list to a
// List<ActivityLogItem> Java object.
jni_zero::ScopedJavaLocalRef<JList<JActivityLogItem>> ActivityLogItemsToJava(
    JNIEnv* env,
    const std::vector<ActivityLogItem>& activity_log_items);

}  // namespace collaboration::messaging::android

#endif  // COMPONENTS_COLLABORATION_INTERNAL_ANDROID_MESSAGING_CONVERSION_UTILS_H_
