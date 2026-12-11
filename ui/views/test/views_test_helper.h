// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_VIEWS_TEST_VIEWS_TEST_HELPER_H_
#define UI_VIEWS_TEST_VIEWS_TEST_HELPER_H_

#include <memory>

#include "ui/gfx/native_ui_types.h"
#include "ui/views/buildflags.h"
#include "ui/views/test/test_views_delegate.h"

namespace views {

class Widget;

// A helper class owned by tests that performs platform-specific initialization
// required for running tests.
class ViewsTestHelper {
 public:
  // Creates and initializes a platform-specific instance. If `views_delegate`
  // is null, a default `TestViewsDelegate` is created.
  static std::unique_ptr<ViewsTestHelper> Create(
      std::unique_ptr<TestViewsDelegate> views_delegate = nullptr);

  // Simulates an OS-level destruction of the native window held by non-desktop
  // `widget`.
  static void SimulateNativeDestroy(Widget* widget);

#if BUILDFLAG(ENABLE_DESKTOP_AURA)
  // Simulates an OS-level destruction of the native window held by desktop
  // `widget`.
  static void SimulateDesktopNativeDestroy(Widget* widget);
#endif

  ViewsTestHelper(const ViewsTestHelper&) = delete;
  ViewsTestHelper& operator=(const ViewsTestHelper&) = delete;
  virtual ~ViewsTestHelper();

  // Returns a context window, e.g. the Aura root window.
  virtual gfx::NativeWindow GetContext();

  TestViewsDelegate* test_views_delegate() {
    return test_views_delegate_.get();
  }

 protected:
  explicit ViewsTestHelper(
      std::unique_ptr<TestViewsDelegate> views_delegate = nullptr);

 private:
  // Owned by the base class so it is destroyed after subclass destructors
  // finish. Subclasses may own objects like `gpu::RasterInProcessContext` that
  // spin the run loop on destruction while accessing the delegate (e.g. its
  // `LayoutProvider`).
  std::unique_ptr<TestViewsDelegate> test_views_delegate_;
};

}  // namespace views

#endif  // UI_VIEWS_TEST_VIEWS_TEST_HELPER_H_
