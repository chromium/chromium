// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/memory_coordinator/memory_consumer_android.h"

#include <cstdint>
#include <string>

#include "base/android/jni_string.h"  // IWYU pragma: keep
#include "base/android/library_loader/library_loader_hooks.h"
#include "base/memory_coordinator/memory_limit.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "base/memory_coordinator_jni/MemoryConsumerRegistration_jni.h"

namespace base::android {

namespace {

// LINT.IfChange(TraitsFromJava)
base::MemoryConsumerTraits TraitsFromJava(int32_t packed) {
  const auto consumer_type =
      static_cast<base::MemoryConsumerTraits::ConsumerType>(packed & 0x1);
  const auto estimated_memory_usage =
      static_cast<base::MemoryConsumerTraits::EstimatedMemoryUsage>(
          (packed >> 1) & 0x3);
  const auto release_memory_data_access =
      static_cast<base::MemoryConsumerTraits::ReleaseMemoryDataAccess>(
          (packed >> 3) & 0x3);
  const auto information_retention =
      static_cast<base::MemoryConsumerTraits::InformationRetention>(
          (packed >> 5) & 0x3);
  const auto execution_type =
      static_cast<base::MemoryConsumerTraits::ExecutionType>((packed >> 7) &
                                                             0x1);
  const auto supports_memory_limit =
      static_cast<base::MemoryConsumerTraits::SupportsMemoryLimit>(
          (packed >> 8) & 0x1);
  const auto in_process =
      static_cast<base::MemoryConsumerTraits::InProcess>((packed >> 9) & 0x3);
  const auto recreate_memory_cost =
      static_cast<base::MemoryConsumerTraits::RecreateMemoryCost>(
          (packed >> 11) & 0x3);
  const auto memory_type =
      static_cast<base::MemoryConsumerTraits::MemoryType>((packed >> 13) & 0x7);
  const auto garbage_collects_v8_heap =
      static_cast<base::MemoryConsumerTraits::GarbageCollectsV8Heap>(
          (packed >> 16) & 0x1);
  const auto is_stateful =
      static_cast<base::MemoryConsumerTraits::IsStateful>((packed >> 17) & 0x1);
  const auto release_memory_cpu_cost =
      static_cast<base::MemoryConsumerTraits::ReleaseMemoryCpuCost>(
          (packed >> 18) & 0x3);
  const auto recovery_behavior =
      static_cast<base::MemoryConsumerTraits::RecoveryBehavior>((packed >> 20) &
                                                                0x3);
  const auto affected_by_backgrounding =
      static_cast<base::MemoryConsumerTraits::AffectedByBackgrounding>(
          (packed >> 22) & 0x3);
  const auto affected_by_memory_pressure =
      static_cast<base::MemoryConsumerTraits::AffectedByMemoryPressure>(
          (packed >> 24) & 0x1);

  if (consumer_type == base::MemoryConsumerTraits::ConsumerType::kPassive) {
    return base::MemoryConsumerTraits(
        consumer_type, supports_memory_limit, in_process, memory_type,
        affected_by_backgrounding, affected_by_memory_pressure);
  }

  return base::MemoryConsumerTraits(
      estimated_memory_usage, release_memory_data_access, information_retention,
      execution_type, supports_memory_limit, in_process, recreate_memory_cost,
      memory_type, garbage_collects_v8_heap, is_stateful, recovery_behavior,
      release_memory_cpu_cost, affected_by_backgrounding,
      affected_by_memory_pressure);
}
// LINT.ThenChange(//base/android/java/src/org/chromium/base/memory_coordinator/MemoryConsumerTraits.java)

bool SupportsJavaMemoryConsumers() {
  auto process_type = base::android::GetLibraryProcessType();
  return process_type == base::android::PROCESS_BROWSER ||
         process_type == base::android::PROCESS_WEBVIEW;
}

}  // namespace

MemoryConsumerAndroid::MemoryConsumerAndroid(
    JNIEnv* env,
    jni_zero::JavaRef<jobject> java_consumer,
    std::string_view consumer_name,
    base::MemoryConsumerTraits traits)
    : is_passive_(traits.consumer_type ==
                  base::MemoryConsumerTraits::ConsumerType::kPassive),
      java_consumer_(env, java_consumer),
      registration_(
          consumer_name,
          traits,
          this,
          base::MemoryConsumerRegistration::CheckUnregister::kDisabled) {}

MemoryConsumerAndroid::~MemoryConsumerAndroid() = default;

void MemoryConsumerAndroid::NotifyInitialLimitIfNonDefault() {
  if (memory_limit() != base::MemoryLimit::Default()) {
    OnUpdateMemoryLimit();
  }
}

void MemoryConsumerAndroid::OnUpdateMemoryLimit() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_MemoryConsumerRegistration_onUpdateMemoryLimit(env, java_consumer_,
                                                      memory_limit().percent());
}

void MemoryConsumerAndroid::OnReleaseMemory() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_MemoryConsumerRegistration_onReleaseMemory(env, java_consumer_);
}

bool MemoryConsumerAndroid::IsPassive() const {
  return is_passive_;
}

static jni_zero::JniUniquePtr<MemoryConsumerAndroid>
JNI_MemoryConsumerRegistration_Register(JNIEnv* env,
                                        const std::string& consumer_name,
                                        int32_t packed_traits,
                                        jni_zero::JavaRef<jobject> j_consumer) {
  base::MemoryConsumerTraits traits =
      base::android::TraitsFromJava(packed_traits);
  auto native_peer = jni_zero::MakeUnique<base::android::MemoryConsumerAndroid>(
      env, j_consumer, consumer_name, traits);
  native_peer->NotifyInitialLimitIfNonDefault();
  return native_peer;
}

void FlushPendingMemoryConsumerRegistrations() {
  if (!SupportsJavaMemoryConsumers()) {
    return;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_MemoryConsumerRegistration_flushPendingRegistrations(env);
}

void OnMemoryConsumerRegistryDestroyed() {
  if (!SupportsJavaMemoryConsumers()) {
    return;
  }
  JNIEnv* env = jni_zero::AttachCurrentThread();
  Java_MemoryConsumerRegistration_onNativeRegistryDestroyed(env);
}

}  // namespace base::android

DEFINE_JNI(MemoryConsumerRegistration)
