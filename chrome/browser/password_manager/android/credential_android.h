// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_CREDENTIAL_ANDROID_H_
#define CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_CREDENTIAL_ANDROID_H_

#include <stddef.h>

#include "chrome/android/chrome_jni_headers/Credential_shared_jni.h"
#include "components/password_manager/core/browser/password_form.h"
#include "third_party/jni_zero/jni_zero.h"

// Creates Java counterpart of password_manager::PasswordForm, assigning it a
// |position| in case form is part of some array of forms and |type| which
// should be either local or federated.
jni_zero::ScopedJavaLocalRef<JCredential> CreateNativeCredential(
    JNIEnv* env,
    const password_manager::PasswordForm& password_form,
    int position);

// Creates Java Credential[] array of size |size|.
jni_zero::ScopedJavaLocalRef<JArray<JCredential>> CreateNativeCredentialArray(
    JNIEnv* env,
    size_t size);

#endif  // CHROME_BROWSER_PASSWORD_MANAGER_ANDROID_CREDENTIAL_ANDROID_H_
