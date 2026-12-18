// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/test/test_file_util.h"

#include "base/android/jni_string.h"
#include "base/files/file_path.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "base/test/base_unittests_jni_headers/ContentUriTestUtils_jni.h"

namespace base {

FilePath InsertImageIntoMediaStore(const FilePath& path) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  std::string j_path = path.value();
  std::string uri =
      Java_ContentUriTestUtils_insertImageIntoMediaStore(env, j_path);
  return FilePath(uri);
}

}  // namespace base

DEFINE_JNI(ContentUriTestUtils)
