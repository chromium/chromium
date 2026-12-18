// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/segmentation_platform/segmentation_platform_service_factory.h"

#include "chrome/browser/profiles/profile.h"
#include "components/segmentation_platform/public/segmentation_platform_service.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/segmentation_platform/jni_headers/SegmentationPlatformServiceFactory_jni.h"

static jni_zero::ScopedJavaLocalRef<jobject>
JNI_SegmentationPlatformServiceFactory_GetForProfile(JNIEnv* env,
                                                     Profile* profile) {
  CHECK(profile, base::NotFatalUntil::M162);
  segmentation_platform::SegmentationPlatformService* service =
      segmentation_platform::SegmentationPlatformServiceFactory::GetForProfile(
          profile);
  return segmentation_platform::SegmentationPlatformService::GetJavaObject(
      service);
}

DEFINE_JNI(SegmentationPlatformServiceFactory)
