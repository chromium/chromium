// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/android/password_manager_lifecycle_helper_impl.h"

#include <jni.h>

#include <cstdint>
#include <utility>

#include "base/check.h"
#include "base/not_fatal_until.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/password_manager/android/jni_headers/PasswordManagerLifecycleHelper_jni.h"

PasswordManagerLifecycleHelperImpl::PasswordManagerLifecycleHelperImpl() {
  java_object_ = Java_PasswordManagerLifecycleHelper_getInstance(
      jni_zero::AttachCurrentThread());
}

void PasswordManagerLifecycleHelperImpl::RegisterObserver(
    base::RepeatingClosure foregrounding_callback) {
  foregrounding_callback_ = std::move(foregrounding_callback);
  Java_PasswordManagerLifecycleHelper_registerObserver(
      jni_zero::AttachCurrentThread(), java_object_,
      reinterpret_cast<intptr_t>(this));
}

void PasswordManagerLifecycleHelperImpl::UnregisterObserver() {
  Java_PasswordManagerLifecycleHelper_unregisterObserver(
      jni_zero::AttachCurrentThread(), java_object_,
      reinterpret_cast<intptr_t>(this));
  foregrounding_callback_.Reset();
}

PasswordManagerLifecycleHelperImpl::~PasswordManagerLifecycleHelperImpl() {
  CHECK(!foregrounding_callback_, base::NotFatalUntil::M161)
      << "Did not call UnregisterObserver!";
}

void PasswordManagerLifecycleHelperImpl::OnForegroundSessionStart(JNIEnv* env) {
  CHECK(foregrounding_callback_, base::NotFatalUntil::M161);
  foregrounding_callback_.Run();
}

DEFINE_JNI(PasswordManagerLifecycleHelper)
