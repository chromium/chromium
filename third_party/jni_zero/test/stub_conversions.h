// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef _JNI_ZERO_STUB_CONVERSIONS_H_
#define _JNI_ZERO_STUB_CONVERSIONS_H_

#include <string>

#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/jni_zero/test/sample_for_tests.h"

// This file contains empty conversion functions needed by the compile tests.

#define EMPTY_TYPE_CONVERSIONS(JType, T)                       \
  template <>                                                  \
  struct FromJniTrait<T, JType> {                              \
    static T Convert(JavaRef<JType> j_object) { return {}; }   \
  };                                                           \
  template <>                                                  \
  struct ToJniTrait<JType, T> {                                \
    static ScopedJavaLocalRef<JType> Convert(const T& input) { \
      return nullptr;                                          \
    }                                                          \
  };

namespace jni_zero {

// These conversion functions are normally provided by the embedding app.
EMPTY_TYPE_CONVERSIONS(jobject, tests::CPPClass)
EMPTY_TYPE_CONVERSIONS(jstring, std::string)
EMPTY_TYPE_CONVERSIONS(jstring, std::u16string)

template <>
struct ToJniTrait<jstring, const char*> {
  static ScopedJavaLocalRef<jstring> Convert(const char* input) {
    return nullptr;
  }
};

template <>
struct FromJniTrait<tests::CPPClass*, jobject> {
  static tests::CPPClass* Convert(JavaRef<jobject> j_obj) { return nullptr; }
};

}  // namespace jni_zero
#endif
