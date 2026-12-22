// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/feature_engagement/tracker_factory.h"

#include "chrome/browser/profiles/profile.h"
#include "components/feature_engagement/public/tracker.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/feature_engagement/jni_headers/TrackerFactory_jni.h"

static jni_zero::ScopedJavaLocalRef<JTracker>
JNI_TrackerFactory_GetTrackerForProfile(Profile* profile) {
  CHECK(profile, base::NotFatalUntil::M161);
  return feature_engagement::Tracker::GetJavaObject(
      feature_engagement::TrackerFactory::GetInstance()->GetForBrowserContext(
          profile));
}

DEFINE_JNI(TrackerFactory)
