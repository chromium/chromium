// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_BASE_ANDROID_JNI_HDR_METADATA_H_
#define MEDIA_BASE_ANDROID_JNI_HDR_METADATA_H_

#include "base/memory/raw_ref.h"
#include "media/base/android/media_jni_headers/HdrMetadata_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/hdr_metadata.h"

namespace media {

class JniHdrMetadata {
 public:
  explicit JniHdrMetadata(const gfx::HDRMetadata& hdr_metadata);

  JniHdrMetadata(const JniHdrMetadata&) = delete;
  JniHdrMetadata& operator=(const JniHdrMetadata&) = delete;

  ~JniHdrMetadata();

  jni_zero::ScopedJavaLocalRef<JHdrMetadata> obj() { return jobject_; }

  // Java HdrMetadata implementation.

  float PrimaryRChromaticityX();
  float PrimaryRChromaticityY();
  float PrimaryGChromaticityX();
  float PrimaryGChromaticityY();
  float PrimaryBChromaticityX();
  float PrimaryBChromaticityY();
  float WhitePointChromaticityX();
  float WhitePointChromaticityY();
  float MaxColorVolumeLuminance();
  float MinColorVolumeLuminance();
  int32_t MaxContentLuminance();
  int32_t MaxFrameAverageLuminance();

 private:
  const raw_ref<const gfx::HDRMetadata> hdr_metadata_;
  jni_zero::ScopedJavaLocalRef<JHdrMetadata> jobject_;
};

}  // namespace media

#endif  // MEDIA_BASE_ANDROID_JNI_HDR_METADATA_H_
