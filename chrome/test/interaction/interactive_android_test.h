// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_TEST_INTERACTION_INTERACTIVE_ANDROID_TEST_H_
#define CHROME_TEST_INTERACTION_INTERACTIVE_ANDROID_TEST_H_

#include <concepts>
#include <utility>

#include "chrome/test/base/android/android_browser_test.h"
#include "ui/base/interaction/element_tracker_android.h"
#include "ui/base/interaction/interactive_test.h"
#include "ui/gfx/native_ui_types.h"

// Provides the test API for interactive tests on Android.
//
// Eventually, this will pull in `InteractiveBrowserWindowTest` but currently it
// is just the core set of Kombucha verbs and definitions.
class InteractiveAndroidTestApi : virtual public ui::test::InteractiveTestApi {
 public:
  InteractiveAndroidTestApi();
  ~InteractiveAndroidTestApi() override;
};

// Provides a mixin for combining `InteractiveAndroidTestApi` with an arbitrary
// test fixture derived from `AndroidBrowserTest`. Automatically sets up the
// default context so that `RunTestSequence()` can be used, and the simulators
// so that verbs like `PressButton` and `SelectMenuItem` can be used.
template <typename T>
  requires std::derived_from<T, AndroidBrowserTest>
class InteractiveAndroidTestMixin : public T, public InteractiveAndroidTestApi {
 public:
  template <typename... Args>
  explicit InteractiveAndroidTestMixin(Args&&... args)
      : T(std::forward<Args>(args)...) {}
  ~InteractiveAndroidTestMixin() override = default;

 protected:
  void SetUpOnMainThread() override {
    T::SetUpOnMainThread();
    private_test_impl().DoTestSetUp();
    private_test_impl().SetDefaultContext(
        ui::ElementTrackerAndroid::GetInstance()->GetDefaultContextForTesting(),
        gfx::NativeWindow());
  }

  void TearDownOnMainThread() override {
    private_test_impl().DoTestTearDown();
    T::TearDownOnMainThread();
  }
};

// Provides a default class for generic Android browser tests. Use this unless
// you specifically need to wrap a different test class.
using InteractiveAndroidTest = InteractiveAndroidTestMixin<AndroidBrowserTest>;

#endif  // CHROME_TEST_INTERACTION_INTERACTIVE_ANDROID_TEST_H_
