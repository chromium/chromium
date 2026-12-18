// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BOOKMARKS_COMMON_ANDROID_BOOKMARK_ID_H_
#define COMPONENTS_BOOKMARKS_COMMON_ANDROID_BOOKMARK_ID_H_

#include <jni.h>

#include "third_party/jni_zero/jni_zero.h"

namespace bookmarks {
namespace android {

// See BookmarkId#getId
long JavaBookmarkIdGetId(JNIEnv* env, jni_zero::JavaRef<jobject> obj);

// See BookmarkId#getType
int JavaBookmarkIdGetType(JNIEnv* env, jni_zero::JavaRef<jobject> obj);

// See BookmarkId#createBookmarkId
jni_zero::ScopedJavaLocalRef<jobject>
JavaBookmarkIdCreateBookmarkId(JNIEnv* env, int64_t id, int32_t type);

}  // namespace android
}  // namespace bookmarks

#endif  // COMPONENTS_BOOKMARKS_COMMON_ANDROID_BOOKMARK_ID_H_
