// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_OFFLINE_PAGES_ANDROID_REQUEST_COORDINATOR_BRIDGE_H_
#define CHROME_BROWSER_OFFLINE_PAGES_ANDROID_REQUEST_COORDINATOR_BRIDGE_H_

#include <memory>
#include <vector>

#include "chrome/android/chrome_jni_headers/SavePageRequest_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace offline_pages {

class SavePageRequest;

namespace android {

jni_zero::ScopedJavaLocalRef<JArray<JSavePageRequest>>
CreateJavaSavePageRequests(
    JNIEnv* env,
    const std::vector<std::unique_ptr<SavePageRequest>>& requests);

}  // namespace android
}  // namespace offline_pages

#endif  // CHROME_BROWSER_OFFLINE_PAGES_ANDROID_REQUEST_COORDINATOR_BRIDGE_H_
