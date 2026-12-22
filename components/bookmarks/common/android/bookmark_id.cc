// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/bookmarks/common/android/bookmark_id.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/bookmarks/common/android/bookmarks_jni_headers/BookmarkId_jni.h"

namespace bookmarks {
namespace android {

int64_t JavaBookmarkIdGetId(JNIEnv* env, jni_zero::JavaRef<JBookmarkId> obj) {
  return obj->getId(env);
}

int JavaBookmarkIdGetType(JNIEnv* env, jni_zero::JavaRef<JBookmarkId> obj) {
  return obj->getType(env);
}

jni_zero::ScopedJavaLocalRef<JBookmarkId>
JavaBookmarkIdCreateBookmarkId(JNIEnv* env, int64_t id, int32_t type) {
  return BookmarkIdJni::createBookmarkId(env, id, type);
}

}  // namespace android
}  // namespace bookmarks

DEFINE_JNI(BookmarkId)
