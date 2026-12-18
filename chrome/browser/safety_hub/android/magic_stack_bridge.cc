// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/safety_hub/android/magic_stack_bridge.h"

#include <jni.h>

#include <optional>
#include <string>

#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/notreached.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/safety_hub/menu_notification_service.h"
#include "chrome/browser/ui/safety_hub/menu_notification_service_factory.h"
#include "chrome/browser/ui/safety_hub/safety_hub_constants.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/safety_hub/android/jni_headers/MagicStackBridge_jni.h"
#include "chrome/browser/safety_hub/android/jni_headers/MagicStackEntry_jni.h"

namespace {

constexpr char kSafeBrowsing[] = "safe_browsing";
constexpr char kRevokedPermissions[] = "revoked_permissions";
constexpr char kPasswords[] = "passwords";

std::string ModuleTypeToString(safety_hub::SafetyHubModuleType module) {
  switch (module) {
    case safety_hub::SafetyHubModuleType::SAFE_BROWSING:
      return kSafeBrowsing;
    case safety_hub::SafetyHubModuleType::UNUSED_SITE_PERMISSIONS:
      return kRevokedPermissions;
    case safety_hub::SafetyHubModuleType::PASSWORDS:
      return kPasswords;
    default:
      NOTREACHED() << "Module not supported on Android.";
  }
}

}  // namespace

namespace jni_zero {

// static
ScopedJavaLocalRef<JMagicStackEntry>
ToJniTrait<JMagicStackEntry, MenuNotificationEntry>::Convert(
    JNIEnv* env,
    const MenuNotificationEntry& obj) {
  return MagicStackEntryJni::create(env, obj.label,
                                    ModuleTypeToString(obj.module));
}

}  // namespace jni_zero

static std::optional<MenuNotificationEntry>
JNI_MagicStackBridge_GetModuleToShow(JNIEnv* env, Profile* profile) {
  SafetyHubMenuNotificationService* service =
      SafetyHubMenuNotificationServiceFactory::GetForProfile(profile);
  CHECK(service);
  return service->GetNotificationToShow();
}

static void JNI_MagicStackBridge_DismissActiveModule(JNIEnv* env,
                                                     Profile* profile) {
  SafetyHubMenuNotificationService* service =
      SafetyHubMenuNotificationServiceFactory::GetForProfile(profile);
  CHECK(service);
  service->DismissActiveNotification();
}

static void JNI_MagicStackBridge_DismissSafeBrowsingModule(JNIEnv* env,
                                                           Profile* profile) {
  SafetyHubMenuNotificationService* service =
      SafetyHubMenuNotificationServiceFactory::GetForProfile(profile);
  CHECK(service);
  service->DismissActiveNotificationOfModule(
      safety_hub::SafetyHubModuleType::SAFE_BROWSING);
}

static void JNI_MagicStackBridge_DismissCompromisedPasswordsModule(
    JNIEnv* env,
    Profile* profile) {
  SafetyHubMenuNotificationService* service =
      SafetyHubMenuNotificationServiceFactory::GetForProfile(profile);
  CHECK(service);
  service->DismissActiveNotificationOfModule(
      safety_hub::SafetyHubModuleType::PASSWORDS);
}

DEFINE_JNI(MagicStackBridge)
DEFINE_JNI(MagicStackEntry)
