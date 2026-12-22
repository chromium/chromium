// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/bluetooth/android/outcome.h"

#include "base/android/jni_string.h"
#include "base/compiler_specific.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "device/bluetooth/jni_headers/Outcome_jni.h"

namespace device {

Outcome::~Outcome() = default;

bool Outcome::IsSuccessful() const {
  return j_outcome_->isSuccessful(jni_zero::AttachCurrentThread());
}

Outcome::operator bool() const {
  return IsSuccessful();
}

jni_zero::ScopedJavaLocalRef<jobject> Outcome::GetResult() const {
  return j_outcome_->getResult(jni_zero::AttachCurrentThread());
}

int Outcome::GetIntResult() const {
  return j_outcome_->getIntResult(jni_zero::AttachCurrentThread());
}

std::string Outcome::GetExceptionMessage() const {
  return j_outcome_->getExceptionMessage(jni_zero::AttachCurrentThread());
}

}  // namespace device

DEFINE_JNI(Outcome)
