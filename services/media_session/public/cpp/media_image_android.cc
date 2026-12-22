// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "services/media_session/public/cpp/media_image.h"

#include <string>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/check_op.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "services/media_session/public/cpp/android/media_session_jni_headers/MediaImage_jni.h"

using jni_zero::ScopedJavaLocalRef;

namespace media_session {

// static
ScopedJavaLocalRef<JArray<JMediaImage>> MediaImage::ToJavaArray(
    JNIEnv* env,
    const std::vector<MediaImage>& images) {
  ScopedJavaLocalRef<jclass> string_clazz =
      jni_zero::GetClass(env, "org/chromium/services/media_session/MediaImage");
  ScopedJavaLocalRef<JArray<JMediaImage>> joa =
      jni_zero::NewArray<JMediaImage>(env, images.size(), string_clazz.obj());

  for (size_t i = 0; i < images.size(); ++i) {
    ScopedJavaLocalRef<JMediaImage> item = images[i].CreateJavaObject(env);
    joa.Set(env, i, item);
  }
  return joa;
}

ScopedJavaLocalRef<JMediaImage> MediaImage::CreateJavaObject(
    JNIEnv* env) const {
  ScopedJavaLocalRef<JGURL> j_src(url::GURLAndroid::FromNativeGURL(env, src));
  ScopedJavaLocalRef<jstring> j_type(
      base::android::ConvertUTF16ToJavaString(env, type));

  // Create a Java array to store the sizes in.
  ScopedJavaLocalRef<jclass> string_clazz =
      jni_zero::GetClass(env, "android/graphics/Rect");
  ScopedJavaLocalRef<JArray<JRect>> joa =
      jni_zero::NewArray<JRect>(env, sizes.size(), string_clazz.obj());

  // Create an Android Rect for each size and store it in the array.
  for (size_t i = 0; i < sizes.size(); ++i) {
    ScopedJavaLocalRef<JRect> item =
        MediaImageJni::createRect(env, sizes[i].width(), sizes[i].height());
    joa.Set(env, i, item);
  }

  return MediaImageJni::create(env, j_src, j_type, joa);
}

// static
MediaImage MediaImage::FromJavaObject(JNIEnv* env,
                                      jni_zero::JavaRef<JMediaImage> j_image) {
  MediaImage image;
  if (!j_image) {
    return image;
  }

  image.src = j_image->getSrc(env);
  image.type = j_image->getType(env);

  std::vector<int32_t> sizes_flat = j_image->getSizesFlatArray(env);
  DCHECK_EQ(sizes_flat.size() % 2, 0u);
  for (size_t i = 0; i + 1 < sizes_flat.size(); i += 2) {
    image.sizes.emplace_back(sizes_flat[i], sizes_flat[i + 1]);
  }

  return image;
}

}  // namespace media_session

DEFINE_JNI(MediaImage)
