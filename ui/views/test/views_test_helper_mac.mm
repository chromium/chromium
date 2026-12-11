// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/test/views_test_helper.h"

#import <Cocoa/Cocoa.h>

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "ui/base/test/scoped_fake_full_keyboard_access.h"
#include "ui/base/test/scoped_fake_nswindow_focus.h"
#include "ui/base/test/scoped_fake_nswindow_fullscreen.h"
#include "ui/base/test/ui_controls.h"
#include "ui/compositor/test/test_context_factories.h"
#include "ui/display/screen.h"
#include "ui/events/test/event_generator.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/test/event_generator_delegate_mac.h"
#include "ui/views/test/test_views_delegate.h"
#include "ui/views/widget/widget.h"

namespace views {

namespace {

class ViewsTestHelperMac final : public ViewsTestHelper {
 public:
  explicit ViewsTestHelperMac(
      std::unique_ptr<TestViewsDelegate> views_delegate);
  ViewsTestHelperMac(const ViewsTestHelperMac&) = delete;
  ViewsTestHelperMac& operator=(const ViewsTestHelperMac&) = delete;
  ~ViewsTestHelperMac() override;

 private:
  ui::TestContextFactories context_factories_{false};

  // Disable animations during tests.
  gfx::ScopedAnimationDurationScaleMode zero_duration_mode_{
      gfx::ScopedAnimationDurationScaleMode::ZERO_DURATION};

  // When using desktop widgets on Mac, window activation is asynchronous
  // because the window server is involved. A window may also be deactivated by
  // a test running in parallel, making it flaky. In non-interactive/sharded
  // tests, `faked_focus_` is initialized, permitting a unit test to "fake" this
  // activation, causing it to be synchronous and per-process instead.
  std::unique_ptr<ui::test::ScopedFakeNSWindowFocus> faked_focus_;

  // Toggling fullscreen mode on Mac can be flaky for tests run in parallel
  // because only one window may be animating into or out of fullscreen at a
  // time. In non-interactive/sharded tests, `faked_fullscreen_` is initialized,
  // permitting a unit test to 'fake' toggling fullscreen mode.
  std::unique_ptr<ui::test::ScopedFakeNSWindowFullscreen> faked_fullscreen_;

  // Enable fake full keyboard access by default, so that tests don't depend on
  // system setting of the test machine. Also, this helps to make tests on Mac
  // more consistent with other platforms, where most views are focusable by
  // default.
  ui::test::ScopedFakeFullKeyboardAccess faked_full_keyboard_access_;

  display::ScopedNativeScreen screen_;
};

ViewsTestHelperMac::ViewsTestHelperMac(
    std::unique_ptr<TestViewsDelegate> views_delegate)
    : ViewsTestHelper(std::move(views_delegate)) {
  test_views_delegate()->set_context_factory(
      context_factories_.GetContextFactory());

  // Unbundled applications (those without Info.plist) default to
  // NSApplicationActivationPolicyProhibited, which prohibits the application
  // obtaining key status or activating windows without user interaction.
  NSApp.activationPolicy = NSApplicationActivationPolicyRegular;

  ui::test::EventGeneratorDelegate::SetFactoryFunction(
      base::BindRepeating(&test::CreateEventGeneratorDelegateMac));

  // Assume that if the methods in the ui_controls.h test header are enabled
  // then the test runner is in a non-sharded mode, and will use "real"
  // activations and fullscreen mode. This allows interactive_ui_tests to test
  // the actual OS window activation and fullscreen codepaths.
  if (!ui_controls::IsUIControlsEnabled()) {
    faked_focus_ = std::make_unique<ui::test::ScopedFakeNSWindowFocus>();
    faked_fullscreen_ =
        std::make_unique<ui::test::ScopedFakeNSWindowFullscreen>();
  }
}

ViewsTestHelperMac::~ViewsTestHelperMac() {
  test_views_delegate()->set_context_factory(nullptr);

  // Ensure all Widgets are closed explicitly in tests. The Widget may be
  // hosting a Compositor. If that's torn down after the test ContextFactory
  // then a lot of confusing use-after-free errors result. In browser tests,
  // this is handled automatically by views::Widget::CloseAllSecondaryWidgets().
  // Unit tests on Aura may create Widgets owned by a RootWindow that gets torn
  // down, but on Mac we need to be more explicit.
  @autoreleasepool {
    NSArray* native_windows = NSApp.windows;
    for (NSWindow* window : native_windows) {
      DCHECK(!Widget::GetWidgetForNativeWindow(gfx::NativeWindow(window)))
          << "Widget not closed.";
    }

    ui::test::EventGeneratorDelegate::SetFactoryFunction(
        ui::test::EventGeneratorDelegate::FactoryFunction());
  }
}

}  // namespace

// static
std::unique_ptr<ViewsTestHelper> ViewsTestHelper::Create(
    std::unique_ptr<TestViewsDelegate> views_delegate) {
  return std::make_unique<ViewsTestHelperMac>(std::move(views_delegate));
}

// static
void ViewsTestHelper::SimulateNativeDestroy(Widget* widget) {
  // Retain the window while closing it, otherwise the window may lose its
  // last owner before -[NSWindow close] completes (this offends AppKit).
  // Usually this reference will exist on an event delivered to the runloop.
  NSWindow* window = widget->GetNativeWindow().GetNativeNSWindow();
  [window close];
}

}  // namespace views
