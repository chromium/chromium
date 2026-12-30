// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/collaboration/internal/android/messaging/conversion_utils.h"

#include <optional>
#include <string_view>
#include <type_traits>

#include "base/android/jni_string.h"
#include "base/compiler_specific.h"
#include "base/uuid.h"
#include "components/collaboration/public/messaging/activity_log.h"
#include "components/collaboration/public/messaging/message.h"
#include "components/data_sharing/public/android/conversion_utils.h"
#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_bridge.h"
#include "components/saved_tab_groups/public/android/tab_group_sync_conversions_utils.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/collaboration/internal/messaging_jni_headers/ConversionUtils_jni.h"

using jni_zero::ScopedJavaLocalRef;

namespace collaboration::messaging::android {
namespace {
std::optional<std::string_view> OptionalUuidToLowercaseString(
    const std::optional<base::Uuid>& uuid LIFETIME_BOUND) {
  if (!uuid.has_value()) {
    return std::nullopt;
  }
  // Guard against a dangling view if `AsLowercaseString()` ever returns by
  // value (see `base/uuid.h`).
  static_assert(
      std::is_lvalue_reference_v<decltype(uuid->AsLowercaseString())>);
  return uuid->AsLowercaseString();
}

// Helper method to provide a consistent way to create a MessageAttribution
// across multiple entry points.
ScopedJavaLocalRef<JMessageAttribution> MessageAttributionToJava(
    JNIEnv* env,
    const MessageAttribution& attribution) {
  ScopedJavaLocalRef<JLocalTabGroupId> j_local_tab_group_id = nullptr;
  std::optional<std::string_view> sync_tab_group_id;
  std::optional<std::string_view> last_known_tab_group_title;

  int32_t j_last_known_tab_group_color = -1;
  if (attribution.tab_group_metadata.has_value()) {
    j_local_tab_group_id =
        tab_groups::TabGroupSyncConversionsBridge::ToJavaTabGroupId(
            env, attribution.tab_group_metadata->local_tab_group_id);
    sync_tab_group_id = OptionalUuidToLowercaseString(
        attribution.tab_group_metadata->sync_tab_group_id);
    last_known_tab_group_title =
        attribution.tab_group_metadata->last_known_title;
    if (attribution.tab_group_metadata->last_known_color.has_value()) {
      j_last_known_tab_group_color = static_cast<int32_t>(
          *attribution.tab_group_metadata->last_known_color);
    }
  }

  int32_t j_local_tab_id = -1;
  std::optional<std::string_view> sync_tab_id;
  std::optional<std::string_view> last_known_tab_url;
  std::optional<std::string_view> last_known_tab_title;
  std::optional<std::string_view> previous_tab_url;
  if (attribution.tab_metadata.has_value()) {
    j_local_tab_id =
        tab_groups::ToJavaTabId((*attribution.tab_metadata).local_tab_id);
    sync_tab_id =
        OptionalUuidToLowercaseString(attribution.tab_metadata->sync_tab_id);

    last_known_tab_url = attribution.tab_metadata->last_known_url;
    last_known_tab_title = attribution.tab_metadata->last_known_title;

    previous_tab_url = attribution.tab_metadata->previous_url;
  }

  ScopedJavaLocalRef<JGroupMember> j_affected_user = nullptr;
  if (attribution.affected_user.has_value()) {
    j_affected_user = data_sharing::conversion::CreateJavaGroupMember(
        env, attribution.affected_user.value());
  }

  ScopedJavaLocalRef<JGroupMember> j_triggering_user = nullptr;
  if (attribution.triggering_user.has_value()) {
    j_triggering_user = data_sharing::conversion::CreateJavaGroupMember(
        env, attribution.triggering_user.value());
  }

  return ConversionUtilsJni::createAttributionFrom(
      env, OptionalUuidToLowercaseString(attribution.id),
      attribution.collaboration_id.value(), j_local_tab_group_id,
      sync_tab_group_id, last_known_tab_group_title,
      j_last_known_tab_group_color, j_local_tab_id, sync_tab_id,
      last_known_tab_title, last_known_tab_url, previous_tab_url,
      j_affected_user, attribution.affected_user_is_self, j_triggering_user,
      attribution.triggering_user_is_self);
}

// Helper method to provide a consistent way to create a PersistentMessage
// across multiple entry points.
ScopedJavaLocalRef<JPersistentMessage>
CreatePersistentMessageAndMaybeAddToListHelper(
    JNIEnv* env,
    jni_zero::JavaRef<JList<JPersistentMessage>> jlist,
    const PersistentMessage& message) {
  ScopedJavaLocalRef<JPersistentMessage> jmessage =
      ConversionUtilsJni::createPersistentMessageAndMaybeAddToList(
          env, jlist, MessageAttributionToJava(env, message.attribution),
          static_cast<int>(message.collaboration_event),
          static_cast<int>(message.type));

  return jmessage;
}

ScopedJavaLocalRef<JList<JMessageAttribution>> AttributionListToJava(
    JNIEnv* env,
    const std::vector<MessageAttribution>& attributions) {
  ScopedJavaLocalRef<JList<JMessageAttribution>> j_attribution_list;

  for (const auto& attribution : attributions) {
    auto j_attribution = MessageAttributionToJava(env, attribution);
    j_attribution_list = ConversionUtilsJni::addAttributionToList(
        env, j_attribution_list, j_attribution);
  }

  return j_attribution_list;
}

}  // namespace

ScopedJavaLocalRef<JPersistentMessage> PersistentMessageToJava(
    JNIEnv* env,
    const PersistentMessage& message) {
  return CreatePersistentMessageAndMaybeAddToListHelper(env, nullptr, message);
}

ScopedJavaLocalRef<JList<JPersistentMessage>> PersistentMessagesToJava(
    JNIEnv* env,
    const std::vector<PersistentMessage>& messages) {
  ScopedJavaLocalRef<JList<JPersistentMessage>> jlist =
      ConversionUtilsJni::createPersistentMessageList(env);

  for (const auto& message : messages) {
    CreatePersistentMessageAndMaybeAddToListHelper(env, jlist, message);
  }

  return jlist;
}

ScopedJavaLocalRef<JInstantMessage> InstantMessageToJava(
    JNIEnv* env,
    const InstantMessage& message) {
  ScopedJavaLocalRef<JList<JMessageAttribution>> j_attribution_list =
      AttributionListToJava(env, message.attributions);
  return ConversionUtilsJni::createInstantMessage(
      env, static_cast<int>(message.collaboration_event),
      static_cast<int>(message.level), static_cast<int>(message.type),
      message.localized_message, j_attribution_list);
}

ScopedJavaLocalRef<JList<JActivityLogItem>> ActivityLogItemsToJava(
    JNIEnv* env,
    const std::vector<ActivityLogItem>& activity_log_items) {
  ScopedJavaLocalRef<JList<JActivityLogItem>> jlist =
      ConversionUtilsJni::createActivityLogItemList(env);

  for (const auto& activity_log_item : activity_log_items) {
    ConversionUtilsJni::createActivityLogItemAndMaybeAddToList(
        env, jlist, static_cast<int>(activity_log_item.collaboration_event),
        activity_log_item.title_text, activity_log_item.description_text,
        activity_log_item.time_delta_text, activity_log_item.show_favicon,
        static_cast<int>(activity_log_item.action),
        MessageAttributionToJava(env, activity_log_item.activity_metadata));
  }

  return jlist;
}

}  // namespace collaboration::messaging::android

DEFINE_JNI(ConversionUtils)
