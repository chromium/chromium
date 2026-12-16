// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_TEST_INTERACTION_INTERACTIVE_ANDROID_TEST_H_
#define CHROME_TEST_INTERACTION_INTERACTIVE_ANDROID_TEST_H_

#include <concepts>
#include <utility>

#include "chrome/test/base/android/android_browser_test.h"
#include "ui/base/interaction/interactive_test.h"

// Provides the test API for interactive tests on Android.
//
// Eventually, this will pull in `InteractiveBrowserWindowTest` but currently it
// is just the core set of Kombucha verbs and definitions.
class InteractiveAndroidTestApi : virtual public ui::test::InteractiveTestApi {
 public:
  InteractiveAndroidTestApi();
  ~InteractiveAndroidTestApi() override;
};

namespace internal {
// Waits until the browser view is shown and returns its context.
ui::ElementContext GetDefaultAndroidContext();
}  // namespace internal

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
    // Set the default context. Android currently doesn't support retrieving the
    // default native window (or doesn't care).
    private_test_impl().SetDefaultContext(internal::GetDefaultAndroidContext(),
                                          /*default_context_window=*/nullptr);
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
