// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/base/android/jni_hdr_metadata.h"

#include "base/android/jni_android.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/hdr_metadata.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "media/base/android/media_jni_headers/HdrMetadata_jni.h"

namespace media {

namespace {

constexpr skhdr::ContentLightLevelInformation kDefaultCLLI;
constexpr skhdr::MasteringDisplayColorVolume kDefaultMDCV;

}  // namespace

JniHdrMetadata::JniHdrMetadata(const gfx::HDRMetadata& hdr_metadata)
    : hdr_metadata_(hdr_metadata) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jobject_ = HdrMetadataJni::create(env, jni_zero::MakeRaw(this));
  base::android::CheckException(env);
}

JniHdrMetadata::~JniHdrMetadata() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jobject_->close(env);
}

float JniHdrMetadata::PrimaryRChromaticityX() {
  return (hdr_metadata_->HasMDCV() ? hdr_metadata_->GetMDCV() : kDefaultMDCV)
      .fDisplayPrimaries.fRX;
}

float JniHdrMetadata::PrimaryRChromaticityY() {
  return (hdr_metadata_->HasMDCV() ? hdr_metadata_->GetMDCV() : kDefaultMDCV)
      .fDisplayPrimaries.fRY;
}

float JniHdrMetadata::PrimaryGChromaticityX() {
  return (hdr_metadata_->HasMDCV() ? hdr_metadata_->GetMDCV() : kDefaultMDCV)
      .fDisplayPrimaries.fGX;
}

float JniHdrMetadata::PrimaryGChromaticityY() {
  return (hdr_metadata_->HasMDCV() ? hdr_metadata_->GetMDCV() : kDefaultMDCV)
      .fDisplayPrimaries.fGY;
}

float JniHdrMetadata::PrimaryBChromaticityX() {
  return (hdr_metadata_->HasMDCV() ? hdr_metadata_->GetMDCV() : kDefaultMDCV)
      .fDisplayPrimaries.fBX;
}

float JniHdrMetadata::PrimaryBChromaticityY() {
  return (hdr_metadata_->HasMDCV() ? hdr_metadata_->GetMDCV() : kDefaultMDCV)
      .fDisplayPrimaries.fBY;
}

float JniHdrMetadata::WhitePointChromaticityX() {
  return (hdr_metadata_->HasMDCV() ? hdr_metadata_->GetMDCV() : kDefaultMDCV)
      .fDisplayPrimaries.fWX;
}

float JniHdrMetadata::WhitePointChromaticityY() {
  return (hdr_metadata_->HasMDCV() ? hdr_metadata_->GetMDCV() : kDefaultMDCV)
      .fDisplayPrimaries.fWY;
}

float JniHdrMetadata::MaxColorVolumeLuminance() {
  return (hdr_metadata_->HasMDCV() ? hdr_metadata_->GetMDCV() : kDefaultMDCV)
      .fMaximumDisplayMasteringLuminance;
}

float JniHdrMetadata::MinColorVolumeLuminance() {
  return (hdr_metadata_->HasMDCV() ? hdr_metadata_->GetMDCV() : kDefaultMDCV)
      .fMinimumDisplayMasteringLuminance;
}

int32_t JniHdrMetadata::MaxContentLuminance() {
  if (hdr_metadata_->HasCLLI()) {
    return hdr_metadata_->GetCLLI().getUint16MaxCLL();
  }
  return kDefaultCLLI.getUint16MaxCLL();
}

int32_t JniHdrMetadata::MaxFrameAverageLuminance() {
  if (hdr_metadata_->HasCLLI()) {
    return hdr_metadata_->GetCLLI().getUint16MaxFALL();
  }
  return kDefaultCLLI.getUint16MaxFALL();
}

}  // namespace media

DEFINE_JNI(HdrMetadata)
