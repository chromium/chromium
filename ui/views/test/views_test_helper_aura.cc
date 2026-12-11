// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <utility>

#include "ui/aura/test/aura_test_helper.h"
#include "ui/aura/window.h"
#include "ui/views/buildflags.h"
#include "ui/views/test/test_views_delegate.h"
#include "ui/views/test/views_test_helper.h"
#include "ui/views/widget/widget.h"

#if BUILDFLAG(ENABLE_DESKTOP_AURA)
#include "ui/views/widget/desktop_aura/desktop_native_widget_aura.h"
#include "ui/views/widget/desktop_aura/desktop_window_tree_host.h"
#endif

namespace views {

namespace {

class ViewsTestHelperAura final : public ViewsTestHelper {
 public:
  explicit ViewsTestHelperAura(
      std::unique_ptr<TestViewsDelegate> views_delegate)
      : ViewsTestHelper(std::move(views_delegate)) {
    aura_test_helper_.SetUp();
  }
  ViewsTestHelperAura(const ViewsTestHelperAura&) = delete;
  ViewsTestHelperAura& operator=(const ViewsTestHelperAura&) = delete;
  ~ViewsTestHelperAura() override { aura_test_helper_.TearDown(); }

  // ViewsTestHelper:
  gfx::NativeWindow GetContext() override {
    return aura_test_helper_.GetContext();
  }

 private:
  aura::test::AuraTestHelper aura_test_helper_;
};

}  // namespace

// static
std::unique_ptr<ViewsTestHelper> ViewsTestHelper::Create(
    std::unique_ptr<TestViewsDelegate> views_delegate) {
  return std::make_unique<ViewsTestHelperAura>(std::move(views_delegate));
}

// static
void ViewsTestHelper::SimulateNativeDestroy(Widget* widget) {
  delete widget->GetNativeView();
}

#if BUILDFLAG(ENABLE_DESKTOP_AURA)
// static
void ViewsTestHelper::SimulateDesktopNativeDestroy(Widget* widget) {
  static_cast<DesktopNativeWidgetAura*>(widget->native_widget())
      ->desktop_window_tree_host_for_testing()
      ->Close();
}
#endif  // BUILDFLAG(ENABLE_DESKTOP_AURA)

}  // namespace views
