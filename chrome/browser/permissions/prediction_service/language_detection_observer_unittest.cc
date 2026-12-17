// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/permissions/prediction_service/language_detection_observer.h"

#include "base/test/bind.h"
#include "chrome/browser/translate/chrome_translate_client.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace permissions {

using LanguageDetectionObserverTest = ChromeRenderViewHostTestHarness;

// Regression test for b/594600897: only tabs have a `ChromeTranslateClient`.
// Permission requests from other `WebContents` (e.g. the Contextual Tasks side
// panel) must fall back instead of dereferencing a null client.
TEST_F(LanguageDetectionObserverTest, NoTranslateClientRunsFallback) {
  ASSERT_EQ(ChromeTranslateClient::FromWebContents(web_contents()), nullptr);

  bool english_detected = false;
  bool fallback_called = false;
  LanguageDetectionObserver observer;
  observer.Init(web_contents(),
                base::BindLambdaForTesting([&]() { english_detected = true; }),
                base::BindLambdaForTesting([&]() { fallback_called = true; }));

  EXPECT_TRUE(fallback_called);
  EXPECT_FALSE(english_detected);
  EXPECT_FALSE(observer.WaitingForLanguageDetection());

  // There is no `ChromeTranslateClient` to unregister from.
  observer.Reset();
}

}  // namespace permissions
