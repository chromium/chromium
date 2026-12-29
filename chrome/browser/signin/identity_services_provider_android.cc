// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/signin/account_preview_data_service_android.h"
#include "chrome/browser/signin/account_preview_data_service_factory.h"
#include "chrome/browser/signin/android/signin_manager_android.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/browser/signin/signin_manager_android_factory.h"
#include "components/signin/public/browser/account_preview_data_service.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/signin/services/android/jni_headers/IdentityServicesProvider_jni.h"

using jni_zero::ScopedJavaLocalRef;

static signin::IdentityManager* JNI_IdentityServicesProvider_GetIdentityManager(
    Profile* profile) {
  return IdentityManagerFactory::GetForProfile(profile);
}

static ScopedJavaLocalRef<JSigninManager>
JNI_IdentityServicesProvider_GetSigninManager(Profile* profile) {
  SigninManagerAndroid* signin_manager =
      SigninManagerAndroidFactory::GetForProfile(profile);
  // Ensuring that the pointer is not null here produces unactionable stack
  // traces, so just let the Java side handle possible issues with null.
  // `SigninManagerImpl` implements `SigninManager`.
  return signin_manager ? signin_manager->GetJavaObject().As<JSigninManager>()
                        : nullptr;
}

static signin::AccountPreviewDataService*
JNI_IdentityServicesProvider_GetAccountPreviewDataService(Profile* profile) {
  return AccountPreviewDataServiceFactory::GetForProfile(profile);
}

DEFINE_JNI(IdentityServicesProvider)
