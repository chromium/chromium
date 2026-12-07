// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.
#include "chrome/browser/ui/passwords/well_known_change_password_navigation_throttle.h"

#include <optional>

#include "base/memory/raw_ptr.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/enterprise/isolated_mode/scoped_isolated_mode_override_for_testing.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_navigation_throttle_registry.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/features.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace {

url::Origin SettingsOrigin() {
  return url::Origin::Create(GURL("chrome://settings/passwords/check"));
}

// An option struct to simplify setting up a specific navigation throttle. By
// default, the navigation is a link click in Chrome settings.
struct NavigationThrottleOptions {
  GURL url;
  raw_ptr<content::RenderFrameHost> rfh = nullptr;
  ui::PageTransition page_transition = ui::PAGE_TRANSITION_LINK;
  std::optional<url::Origin> initiator_origin = SettingsOrigin();
  bool is_renderer_initiated = false;
};

}  // namespace

class WellKnownChangePasswordNavigationThrottleTest
    : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    content::RenderFrameHostTester::For(main_rfh())
        ->InitializeRenderFrameIfNeeded();
  }

  bool CreateNavigationThrottle(NavigationThrottleOptions opts) {
    content::MockNavigationHandle handle(
        opts.url, opts.rfh ? opts.rfh.get() : main_rfh());
    handle.set_page_transition(opts.page_transition);
    handle.set_is_renderer_initiated(opts.is_renderer_initiated);
    if (opts.initiator_origin) {
      handle.set_initiator_origin(*opts.initiator_origin);
    }
    content::MockNavigationThrottleRegistry registry(
        &handle,
        content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
    WellKnownChangePasswordNavigationThrottle::MaybeCreateAndAdd(registry);
    return !registry.throttles().empty();
  }

 private:
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
};

TEST_F(WellKnownChangePasswordNavigationThrottleTest,
       CreateNavigationThrottle_ChangePasswordUrl) {
  // change-password url without trailing slash
  GURL url("https://google.com/.well-known/change-password");
  EXPECT_TRUE(CreateNavigationThrottle({url}));

  // change-password url with trailing slash
  url = GURL("https://google.com/.well-known/change-password/");
  EXPECT_TRUE(CreateNavigationThrottle({url}));
}

TEST_F(WellKnownChangePasswordNavigationThrottleTest,
       CreateNavigationThrottle_ChangePasswordUrl_FromGoogleLink) {
  EXPECT_TRUE(CreateNavigationThrottle({
      .url = GURL("https://google.com/.well-known/change-password"),
      .page_transition = ui::PAGE_TRANSITION_LINK,
      .initiator_origin = SettingsOrigin(),
  }));

  EXPECT_TRUE(CreateNavigationThrottle({
      .url = GURL("https://google.com/.well-known/change-password/"),
      .page_transition = ui::PAGE_TRANSITION_LINK,
      .initiator_origin =
          url::Origin::Create(GURL("https://passwords.google.com/checkup")),
  }));
}

TEST_F(WellKnownChangePasswordNavigationThrottleTest,
       NeverCreateNavigationThrottle_FromOtherLink) {
  EXPECT_FALSE(CreateNavigationThrottle({
      .url = GURL("https://google.com/.well-known/change-password"),
      .page_transition = ui::PAGE_TRANSITION_LINK,
      .initiator_origin = url::Origin::Create(GURL("https://example.com")),
  }));

  EXPECT_FALSE(CreateNavigationThrottle({
      .url = GURL("https://google.com/.well-known/change-password/"),
      .page_transition = ui::PAGE_TRANSITION_LINK,
      .initiator_origin = url::Origin::Create(GURL("https://example.com")),
  }));
}

// `PAGE_TRANSITION_FROM_API` alone is only trusted on Android, and these tests
// don't run there. E.g. `chrome.tabs.update()` navigations carry it. They are
// renderer-initiated and can be triggered by untrusted content, e.g. by a link
// in a PDF.
TEST_F(WellKnownChangePasswordNavigationThrottleTest,
       NeverCreateNavigationThrottle_FromApi) {
  const GURL url("https://google.com/.well-known/change-password");
  EXPECT_FALSE(CreateNavigationThrottle({
      .url = url,
      .page_transition = ui::PAGE_TRANSITION_FROM_API,
      .initiator_origin = url::Origin::Create(
          GURL("chrome-extension://mhjfbmdgcfjbbpaeojofohoefgiehjai")),
      .is_renderer_initiated = true,
  }));

  EXPECT_FALSE(CreateNavigationThrottle({
      .url = url,
      .page_transition = ui::PAGE_TRANSITION_FROM_API,
      .initiator_origin = std::nullopt,
  }));
}

// The `PAGE_TRANSITION_FROM_API` qualifier doesn't affect the initiator check
// for link clicks.
TEST_F(WellKnownChangePasswordNavigationThrottleTest,
       FromApiLinkChecksInitiator) {
  const GURL url("https://google.com/.well-known/change-password");
  const ui::PageTransition transition = ui::PageTransitionFromInt(
      ui::PAGE_TRANSITION_LINK | ui::PAGE_TRANSITION_FROM_API);
  EXPECT_TRUE(CreateNavigationThrottle({
      .url = url,
      .page_transition = transition,
      .initiator_origin = SettingsOrigin(),
  }));

  EXPECT_FALSE(CreateNavigationThrottle({
      .url = url,
      .page_transition = transition,
      .initiator_origin = url::Origin::Create(GURL("https://example.com")),
  }));
}

TEST_F(WellKnownChangePasswordNavigationThrottleTest,
       NeverCreateNavigationThrottle_DifferentUrl) {
  GURL url("https://google.com/.well-known/time");
  EXPECT_FALSE(CreateNavigationThrottle({url}));

  url = GURL("https://google.com/foo");
  EXPECT_FALSE(CreateNavigationThrottle({url}));

  url = GURL("chrome://settings/");
  EXPECT_FALSE(CreateNavigationThrottle({url}));

  url = GURL("mailto:?subject=test");
  EXPECT_FALSE(CreateNavigationThrottle({url}));
}

// A WellKnownChangePasswordNavigationThrottle should never be created for a
// navigation initiated by a subframe.
TEST_F(WellKnownChangePasswordNavigationThrottleTest,
       NeverCreateNavigationThrottle_Subframe) {
  content::RenderFrameHost* subframe =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  // change-password url without trailing slash
  GURL url("https://google.com/.well-known/change-password");
  EXPECT_FALSE(CreateNavigationThrottle({url, subframe}));

  // change-password url with trailing slash
  url = GURL("https://google.com/.well-known/change-password/");
  EXPECT_FALSE(CreateNavigationThrottle({url, subframe}));
}

class WellKnownChangePasswordNavigationThrottleFencedFramesTest
    : public WellKnownChangePasswordNavigationThrottleTest {
 public:
  WellKnownChangePasswordNavigationThrottleFencedFramesTest() {
    scoped_feature_list_.InitAndEnableFeatureWithParameters(
        blink::features::kFencedFrames, {{"implementation_type", "mparch"}});
  }
  ~WellKnownChangePasswordNavigationThrottleFencedFramesTest() override =
      default;

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// A WellKnownChangePasswordNavigationThrottle should never be created for a
// navigation initiated by a fenced frame.
TEST_F(WellKnownChangePasswordNavigationThrottleFencedFramesTest,
       NeverCreateNavigationThrottle_FencedFrame) {
  content::RenderFrameHost* fenced_frame =
      content::RenderFrameHostTester::For(main_rfh())->AppendFencedFrame();

  GURL url("https://google.com/.well-known/change-password");
  EXPECT_FALSE(CreateNavigationThrottle({url, fenced_frame}));
}

TEST_F(WellKnownChangePasswordNavigationThrottleTest,
       CreateNavigationThrottle_IncognitoProfile) {
  Profile* incognito_profile = profile()->GetPrimaryOTRProfile(true);
  ASSERT_TRUE(incognito_profile->IsIncognitoProfile());

  std::unique_ptr<content::WebContents> incognito_web_contents =
      content::WebContentsTester::CreateTestWebContents(incognito_profile,
                                                        nullptr);

  GURL url("https://google.com/.well-known/change-password");
  content::MockNavigationHandle handle(
      url, incognito_web_contents->GetPrimaryMainFrame());
  handle.set_page_transition(ui::PAGE_TRANSITION_LINK);
  handle.set_initiator_origin(SettingsOrigin());
  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  WellKnownChangePasswordNavigationThrottle::MaybeCreateAndAdd(registry);
  EXPECT_FALSE(registry.throttles().empty());
}

class WellKnownChangePasswordNavigationThrottleIsolatedModeTest
    : public WellKnownChangePasswordNavigationThrottleTest {
 private:
  enterprise_isolated_mode::ScopedIsolatedModeOverrideForTesting
      scoped_isolated_mode_;
};

TEST_F(WellKnownChangePasswordNavigationThrottleIsolatedModeTest,
       CreateNavigationThrottle_EnterpriseIsolatedModeProfile) {
  Profile* isolated_profile = profile()->GetPrimaryOTRProfile(true);
  ASSERT_TRUE(isolated_profile->IsEnterpriseIsolatedModeProfile());

  std::unique_ptr<content::WebContents> isolated_web_contents =
      content::WebContentsTester::CreateTestWebContents(isolated_profile,
                                                        nullptr);

  GURL url("https://google.com/.well-known/change-password");
  content::MockNavigationHandle handle(
      url, isolated_web_contents->GetPrimaryMainFrame());
  handle.set_page_transition(ui::PAGE_TRANSITION_LINK);
  handle.set_initiator_origin(SettingsOrigin());
  content::MockNavigationThrottleRegistry registry(
      &handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  WellKnownChangePasswordNavigationThrottle::MaybeCreateAndAdd(registry);
  EXPECT_FALSE(registry.throttles().empty());
}
