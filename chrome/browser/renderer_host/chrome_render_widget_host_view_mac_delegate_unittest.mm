// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "chrome/browser/renderer_host/chrome_render_widget_host_view_mac_delegate.h"

#include "chrome/browser/renderer_host/chrome_render_widget_host_view_mac_delegate_options.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "content/public/browser/render_frame_host.h"
#import "content/public/browser/render_widget_host_view_mac_delegate.h"
#include "content/public/browser/web_contents.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

class ChromeRenderWidgetHostViewMacDelegateTest
    : public ChromeRenderViewHostTestHarness {
 protected:
  ChromeRenderWidgetHostViewMacDelegate* CreateDelegate() {
    return [[ChromeRenderWidgetHostViewMacDelegate alloc]
        initWithRenderWidgetHost:web_contents()
                                     ->GetPrimaryMainFrame()
                                     ->GetRenderWidgetHost()];
  }
};

TEST_F(ChromeRenderWidgetHostViewMacDelegateTest, DefaultsWithoutOptions) {
  EXPECT_EQ(ChromeRenderWidgetHostViewMacDelegateOptions::Get(nullptr),
            ChromeRenderWidgetHostViewMacDelegateOptions{});
  EXPECT_EQ(ChromeRenderWidgetHostViewMacDelegateOptions::Get(web_contents()),
            ChromeRenderWidgetHostViewMacDelegateOptions{});

  ChromeRenderWidgetHostViewMacDelegate* delegate = CreateDelegate();

  EXPECT_EQ([delegate acceptsMouseEventsOption],
            AcceptMouseEvents::kWhenInActiveWindow);
  EXPECT_EQ([delegate acceptsTooltipEvents],
            AcceptTooltipEvents::kWhenInKeyWindow);
  EXPECT_FALSE([delegate shouldBecomeFirstResponderOnRightClick]);
  EXPECT_FALSE([delegate shouldRefuseBecomingKeyView]);
}

TEST_F(ChromeRenderWidgetHostViewMacDelegateTest, BrowserUIDefaults) {
  ChromeRenderWidgetHostViewMacDelegateOptions::Set(
      web_contents(),
      ChromeRenderWidgetHostViewMacDelegateOptions::BrowserUIDefaults());
  ChromeRenderWidgetHostViewMacDelegate* delegate = CreateDelegate();

  EXPECT_EQ([delegate acceptsMouseEventsOption],
            AcceptMouseEvents::kWhenInActiveApp);
  EXPECT_EQ([delegate acceptsTooltipEvents],
            AcceptTooltipEvents::kWhenInActiveApp);
  EXPECT_TRUE([delegate shouldBecomeFirstResponderOnRightClick]);
  EXPECT_FALSE([delegate shouldRefuseBecomingKeyView]);
}

TEST_F(ChromeRenderWidgetHostViewMacDelegateTest, RefuseBecomingKeyViewOption) {
  ChromeRenderWidgetHostViewMacDelegateOptions::Set(
      web_contents(), ChromeRenderWidgetHostViewMacDelegateOptions{
                          .refuse_becoming_key_view = true,
                      });
  ChromeRenderWidgetHostViewMacDelegate* delegate = CreateDelegate();

  EXPECT_EQ([delegate acceptsMouseEventsOption],
            AcceptMouseEvents::kWhenInActiveWindow);
  EXPECT_EQ([delegate acceptsTooltipEvents],
            AcceptTooltipEvents::kWhenInKeyWindow);
  EXPECT_FALSE([delegate shouldBecomeFirstResponderOnRightClick]);
  EXPECT_TRUE([delegate shouldRefuseBecomingKeyView]);
}

TEST_F(ChromeRenderWidgetHostViewMacDelegateTest,
       SetOverwritesExistingOptions) {
  ChromeRenderWidgetHostViewMacDelegateOptions::Set(
      web_contents(),
      ChromeRenderWidgetHostViewMacDelegateOptions::BrowserUIDefaults());

  const ChromeRenderWidgetHostViewMacDelegateOptions updated = {
      .refuse_becoming_key_view = true,
  };
  ChromeRenderWidgetHostViewMacDelegateOptions::Set(web_contents(), updated);

  EXPECT_EQ(ChromeRenderWidgetHostViewMacDelegateOptions::Get(web_contents()),
            updated);
  ChromeRenderWidgetHostViewMacDelegate* delegate = CreateDelegate();
  EXPECT_EQ([delegate acceptsMouseEventsOption],
            AcceptMouseEvents::kWhenInActiveWindow);
  EXPECT_EQ([delegate acceptsTooltipEvents],
            AcceptTooltipEvents::kWhenInKeyWindow);
  EXPECT_FALSE([delegate shouldBecomeFirstResponderOnRightClick]);
  EXPECT_TRUE([delegate shouldRefuseBecomingKeyView]);

  // Setting default options removes the attached options holder and restores
  // defaults.
  ChromeRenderWidgetHostViewMacDelegateOptions::Set(
      web_contents(), ChromeRenderWidgetHostViewMacDelegateOptions{});
  EXPECT_EQ(ChromeRenderWidgetHostViewMacDelegateOptions::Get(web_contents()),
            ChromeRenderWidgetHostViewMacDelegateOptions{});
  EXPECT_FALSE([delegate shouldRefuseBecomingKeyView]);
}

}  // namespace
