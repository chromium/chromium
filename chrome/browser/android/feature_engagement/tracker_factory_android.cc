// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/feature_engagement/tracker_factory.h"

#include "base/memory/ptr_util.h"
#include "chrome/browser/profiles/profile.h"
#include "components/feature_engagement/public/android/wrapping_test_tracker.h"
#include "components/feature_engagement/public/tracker.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/feature_engagement/jni_headers/TrackerFactory_jni.h"

namespace {

std::unique_ptr<KeyedService> CreateWrapperTrackerFactory(
    jni_zero::ScopedJavaGlobalRef<JCppWrappedTestTracker> jtracker,
    content::BrowserContext* context) {
  return base::WrapUnique(
      new feature_engagement::WrappingTestTracker(jtracker));
}

}  // namespace

static jni_zero::ScopedJavaLocalRef<JTracker>
JNI_TrackerFactory_GetTrackerForProfile(Profile* profile) {
  CHECK(profile, base::NotFatalUntil::M161);
  return feature_engagement::Tracker::GetJavaObject(
      feature_engagement::TrackerFactory::GetInstance()->GetForBrowserContext(
          profile));
}

static void JNI_TrackerFactory_SetTestingFactory(
    Profile* profile,
    jni_zero::JavaRef<JTracker> jtracker) {
  CHECK(profile, base::NotFatalUntil::M161);

  // `TrackerFactory.setTestingFactory` declares `Tracker`, while
  // `WrappingTestTracker` invokes `CppWrappedTestTracker` methods on it.
  feature_engagement::TrackerFactory::GetInstance()->SetTestingFactory(
      profile,
      base::BindRepeating(&CreateWrapperTrackerFactory,
                          jni_zero::ScopedJavaGlobalRef<JCppWrappedTestTracker>(
                              jtracker.As<JCppWrappedTestTracker>())));
}

DEFINE_JNI(TrackerFactory)
