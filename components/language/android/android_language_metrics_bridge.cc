// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string>

#include "base/android/jni_string.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/metrics_hashes.h"

// Must come after headers that provide symbols used by @JniType.
#include "components/language/android/jni_headers/AndroidLanguageMetricsBridge_jni.h"

// Records the HashMetric of |value| in the sparse histogram |histogramName|.
static void JNI_AndroidLanguageMetricsBridge_ReportHashMetricName(
    const std::string& histogramName,
    const std::string& value) {
  base::UmaHistogramSparse(histogramName, base::HashMetricName(value));
}

DEFINE_JNI(AndroidLanguageMetricsBridge)
