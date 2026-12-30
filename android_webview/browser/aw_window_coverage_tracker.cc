// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <string>
#include <vector>

#include "android_webview/browser/aw_browser_process.h"
#include "android_webview/browser/metrics/visibility_metrics_logger.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "third_party/jni_zero/default_conversions.h"

// Must come after headers that provide symbols used by @JniType.
#include "android_webview/browser_jni_headers/AwWindowCoverageTracker_jni.h"

namespace android_webview {

static void JNI_AwWindowCoverageTracker_UpdateScreenCoverage(
    int32_t global_percentage,
    const std::vector<std::string>& schemes,
    const std::vector<int32_t>& scheme_percentages) {
  DCHECK(schemes.size() == scheme_percentages.size());

  std::vector<VisibilityMetricsLogger::Scheme> scheme_enums(schemes.size());
  for (size_t i = 0; i < schemes.size(); i++) {
    scheme_enums[i] = VisibilityMetricsLogger::SchemeStringToEnum(schemes[i]);
  }

  AwBrowserProcess::GetInstance()
      ->visibility_metrics_logger()
      ->UpdateScreenCoverage(global_percentage, scheme_enums,
                             scheme_percentages);
}

}  // namespace android_webview

DEFINE_JNI(AwWindowCoverageTracker)
