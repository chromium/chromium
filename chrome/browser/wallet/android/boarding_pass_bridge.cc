// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>
#include <utility>
#include <vector>

#include "base/android/callback_android.h"
#include "base/android/jni_string.h"
#include "base/functional/callback.h"
#include "chrome/browser/wallet/android/boarding_pass_detector.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/wallet/android/jni_headers/BoardingPassBridge_jni.h"

namespace wallet {

static bool JNI_BoardingPassBridge_ShouldDetect(const std::string& url) {
  return BoardingPassDetector::ShouldDetect(url);
}

static void JNI_BoardingPassBridge_DetectBoardingPass(
    content::WebContents* web_contents,
    base::OnceCallback<void(const std::vector<std::string>&)> callback) {
  // BoardingPassDetector is auto deleting.
  BoardingPassDetector* detector = new BoardingPassDetector();
  detector->DetectBoardingPass(web_contents, std::move(callback));
}

}  // namespace wallet

DEFINE_JNI(BoardingPassBridge)
