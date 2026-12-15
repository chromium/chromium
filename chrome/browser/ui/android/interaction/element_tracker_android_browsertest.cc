// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/interaction/element_tracker_android.h"

#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/test/base/android/android_browser_test.h"
#include "content/public/test/browser_test.h"
#include "ui/base/interaction/interactive_test.h"

class ElementTrackerAndroidBrowserTest : public AndroidBrowserTest,
                                         public ui::test::InteractiveTestApi {
 public:
  ElementTrackerAndroidBrowserTest() = default;
  ~ElementTrackerAndroidBrowserTest() override = default;

  void SetUpOnMainThread() override {
    AndroidBrowserTest::SetUpOnMainThread();
    private_test_impl().DoTestSetUp();
  }

  void TearDownOnMainThread() override {
    private_test_impl().DoTestTearDown();
    AndroidBrowserTest::TearDownOnMainThread();
  }
};

IN_PROC_BROWSER_TEST_F(ElementTrackerAndroidBrowserTest,
                       CanWaitForAndroidElement) {
  const auto default_context =
      ui::ElementTrackerAndroid::GetInstance()->GetDefaultContextForTesting();

  RunTestSequenceInContext(default_context, WaitForShow(kLocationBarElementId));
}
