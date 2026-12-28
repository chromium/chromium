// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/collaboration/collaboration_service_factory.h"

#include "chrome/browser/profiles/profile.h"
#include "components/collaboration/public/collaboration_service.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/collaboration/jni_headers/CollaborationServiceFactory_jni.h"

namespace collaboration {

static jni_zero::ScopedJavaLocalRef<JCollaborationService>
JNI_CollaborationServiceFactory_GetForProfile(Profile* profile) {
  CHECK(profile, base::NotFatalUntil::M161);
  CollaborationService* service =
      CollaborationServiceFactory::GetForProfile(profile);
  return CollaborationService::GetJavaObject(service);
}

}  // namespace collaboration

DEFINE_JNI(CollaborationServiceFactory)
