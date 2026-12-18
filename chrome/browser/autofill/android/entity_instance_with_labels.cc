// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autofill/android/entity_instance_with_labels.h"

#include "base/android/jni_string.h"
#include "chrome/browser/autofill/android/entity_type_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/autofill/android/main_autofill_jni_headers/EntityInstanceWithLabels_jni.h"

namespace autofill {

EntityInstanceWithLabels::EntityInstanceWithLabels(
    std::string guid,
    EntityTypeAndroid entity_type,
    std::u16string entity_instance_label,
    std::u16string entity_instance_sublabel,
    bool stored_in_wallet,
    std::optional<std::string> wallet_entity_url)
    : guid(std::move(guid)),
      entity_type(std::move(entity_type)),
      entity_instance_label(std::move(entity_instance_label)),
      entity_instance_sublabel(std::move(entity_instance_sublabel)),
      stored_in_wallet(stored_in_wallet),
      wallet_entity_url(std::move(wallet_entity_url)) {}
EntityInstanceWithLabels::~EntityInstanceWithLabels() = default;
EntityInstanceWithLabels::EntityInstanceWithLabels(
    const EntityInstanceWithLabels&) = default;
EntityInstanceWithLabels& EntityInstanceWithLabels::operator=(
    const EntityInstanceWithLabels&) = default;
EntityInstanceWithLabels::EntityInstanceWithLabels(EntityInstanceWithLabels&&) =
    default;
EntityInstanceWithLabels& EntityInstanceWithLabels::operator=(
    EntityInstanceWithLabels&&) = default;

}  // namespace autofill

namespace jni_zero {

using autofill::EntityInstanceWithLabels;

ScopedJavaLocalRef<JEntityInstanceWithLabels>
ToJniTrait<JEntityInstanceWithLabels, EntityInstanceWithLabels>::Convert(
    JNIEnv* env,
    const EntityInstanceWithLabels& native_instance) {
  return autofill::Java_EntityInstanceWithLabels_Constructor(
      env, native_instance.guid, native_instance.entity_type,
      native_instance.entity_instance_label,
      native_instance.entity_instance_sublabel,
      native_instance.stored_in_wallet, native_instance.wallet_entity_url);
}

}  // namespace jni_zero
