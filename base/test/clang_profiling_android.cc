// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/clang_profiling.h"

#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "base/clang_profiler_jni/ClangProfiler_jni.h"

// Used in java tests when clang profiling is enabled.
namespace base {

static void JNI_ClangProfiler_WriteClangProfilingProfile(JNIEnv* env) {
  WriteClangProfilingProfile();
}

}  // namespace base

DEFINE_JNI(ClangProfiler)
