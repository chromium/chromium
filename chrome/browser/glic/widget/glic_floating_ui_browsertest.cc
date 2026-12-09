// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/widget/glic_floating_ui.h"

#include "base/test/gmock_expected_support.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/widget/glic_widget.h"
#include "content/public/test/browser_test.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget_delegate.h"

namespace glic {
namespace {

GlicWidget* GetGlicWidgetForInstance(GlicInstanceImpl* instance) {
  if (!instance || !instance->IsDetached()) {
    return nullptr;
  }
  views::View* view = instance->GetActiveEmbedderGlicViewForTesting();
  return view ? static_cast<GlicWidget*>(view->GetWidget()) : nullptr;
}

using GlicFloatingUiBrowserTest = GlicBrowserTest;

IN_PROC_BROWSER_TEST_F(GlicFloatingUiBrowserTest,
                       DragResizeTogglePreservesBounds) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));

  GlicWidget* widget = GetGlicWidgetForInstance(instance);
  ASSERT_NE(widget, nullptr);
  ASSERT_NE(widget->widget_delegate(), nullptr);
  ASSERT_TRUE(widget->widget_delegate()->CanResize());

  const gfx::Rect initial_bounds = widget->GetClientAreaBoundsInScreen();
  EXPECT_EQ(initial_bounds.size(), GlicFloatingUi::GetDefaultSize());
  EXPECT_EQ(widget->GetWindowBoundsInScreen(), initial_bounds);

  // Toggling drag resize must flip CanResize() while preserving widget and
  // client bounds (regression test for Windows resizable-frame outset
  // inflation across CanResize() transitions).
  instance->host().SetDragResizeEnabled(false);
  EXPECT_FALSE(widget->widget_delegate()->CanResize());
  EXPECT_EQ(widget->GetClientAreaBoundsInScreen(), initial_bounds);
  EXPECT_EQ(widget->GetWindowBoundsInScreen(), initial_bounds);

  instance->host().SetDragResizeEnabled(true);
  EXPECT_TRUE(widget->widget_delegate()->CanResize());
  EXPECT_EQ(widget->GetClientAreaBoundsInScreen(), initial_bounds);
  EXPECT_EQ(widget->GetWindowBoundsInScreen(), initial_bounds);
}

IN_PROC_BROWSER_TEST_F(GlicFloatingUiBrowserTest,
                       DragResizeTogglePreservesBoundsAfterProgrammaticResize) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_OK(WaitForPanelWillOpenComplete(instance));

  GlicWidget* widget = GetGlicWidgetForInstance(instance);
  ASSERT_NE(widget, nullptr);
  ASSERT_NE(widget->widget_delegate(), nullptr);
  ASSERT_TRUE(widget->widget_delegate()->CanResize());

  const gfx::Size target_size(500, 450);
  base::test::TestFuture<void> resize_done;
  instance->host().ResizePanel(target_size, base::TimeDelta(),
                               resize_done.GetCallback());
  ASSERT_TRUE(resize_done.Wait());

  const gfx::Rect resized_bounds = widget->GetClientAreaBoundsInScreen();
  ASSERT_EQ(resized_bounds.size(), target_size);
  EXPECT_EQ(widget->GetWindowBoundsInScreen(), resized_bounds);

  // Toggling drag resize after a programmatic resize must preserve the
  // resized bounds without triggering a spurious re-animation.
  instance->host().SetDragResizeEnabled(false);
  EXPECT_FALSE(widget->widget_delegate()->CanResize());
  EXPECT_EQ(widget->GetClientAreaBoundsInScreen(), resized_bounds);
  EXPECT_EQ(widget->GetWindowBoundsInScreen(), resized_bounds);

  instance->host().SetDragResizeEnabled(true);
  EXPECT_TRUE(widget->widget_delegate()->CanResize());
  EXPECT_EQ(widget->GetClientAreaBoundsInScreen(), resized_bounds);
  EXPECT_EQ(widget->GetWindowBoundsInScreen(), resized_bounds);
}

}  // namespace
}  // namespace glic
