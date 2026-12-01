// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "fuchsia_web/webengine/browser/navigation_policy_throttle.h"

#include <fuchsia/web/cpp/fidl.h>
#include <lib/fidl/cpp/binding.h>

#include "base/test/task_environment.h"
#include "content/public/browser/frame_type.h"
#include "content/public/test/mock_navigation_handle.h"
#include "content/public/test/mock_navigation_throttle_registry.h"
#include "fuchsia_web/webengine/browser/fake_navigation_policy_provider.h"
#include "fuchsia_web/webengine/browser/navigation_policy_handler.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

const char kUrl1[] = "http://test.net/";
const char kUrl2[] = "http://page.net/";

void CheckRequestedNavigationFieldsEqual(
    fuchsia::web::RequestedNavigation* requested_navigation,
    const std::string& url,
    bool is_main_frame,
    bool is_same_document) {
  ASSERT_TRUE(requested_navigation->has_url() &&
              requested_navigation->has_is_main_frame() &&
              requested_navigation->has_is_same_document());
  EXPECT_EQ(requested_navigation->url(), url);
  EXPECT_EQ(requested_navigation->is_main_frame(), is_main_frame);
  EXPECT_EQ(requested_navigation->is_same_document(), is_same_document);
}

}  // namespace

class MockNavigationPolicyHandle : public content::MockNavigationHandle {
 public:
  explicit MockNavigationPolicyHandle(const GURL& url)
      : content::MockNavigationHandle(url, nullptr) {}
  ~MockNavigationPolicyHandle() override = default;

  MockNavigationPolicyHandle(const MockNavigationPolicyHandle&) = delete;
  MockNavigationPolicyHandle& operator=(const MockNavigationPolicyHandle&) =
      delete;

  void set_frame_type(content::FrameType frame_type) {
    frame_type_ = frame_type;
    set_is_in_primary_main_frame(frame_type_ ==
                                 content::FrameType::kPrimaryMainFrame);
  }

  content::FrameType GetNavigatingFrameType() const override {
    return frame_type_;
  }

  bool IsInMainFrame() const override {
    return frame_type_ != content::FrameType::kSubframe;
  }

 private:
  content::FrameType frame_type_ = content::FrameType::kPrimaryMainFrame;
};

class NavigationPolicyThrottleTest : public testing::Test {
 public:
  NavigationPolicyThrottleTest()
      : policy_provider_binding_(&policy_provider_) {}

  ~NavigationPolicyThrottleTest() override = default;

  NavigationPolicyThrottleTest(const NavigationPolicyThrottleTest&) = delete;
  NavigationPolicyThrottleTest& operator=(const NavigationPolicyThrottleTest&) =
      delete;

  void SetUp() override {
    fuchsia::web::NavigationPolicyProviderParams params;
    *params.mutable_main_frame_phases() =
        fuchsia::web::NavigationPhase::START |
        fuchsia::web::NavigationPhase::PROCESS_RESPONSE;
    *params.mutable_subframe_phases() =
        fuchsia::web::NavigationPhase::REDIRECT |
        fuchsia::web::NavigationPhase::FAIL;
    policy_handler_ = std::make_unique<NavigationPolicyHandler>(
        std::move(params), policy_provider_binding_.NewBinding());
  }

  FakeNavigationPolicyProvider* policy_provider() { return &policy_provider_; }

 protected:
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::SingleThreadTaskEnvironment::MainThreadType::IO};
  std::unique_ptr<NavigationPolicyHandler> policy_handler_;
  fidl::Binding<fuchsia::web::NavigationPolicyProvider>
      policy_provider_binding_;
  FakeNavigationPolicyProvider policy_provider_;
};

// The navigation is expected to be evaluated, based on the params and
// NavigationPhase. The navigation is set to be aborted.
TEST_F(NavigationPolicyThrottleTest, WillStartRequest_MainFrame) {
  MockNavigationPolicyHandle navigation_handle((GURL(kUrl1)));
  navigation_handle.set_is_same_document(true);

  policy_provider()->set_should_abort_navigation(true);
  content::MockNavigationThrottleRegistry registry(
      &navigation_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  NavigationPolicyThrottle throttle(registry, policy_handler_.get());
  auto result = throttle.WillStartRequest();
  EXPECT_EQ(content::NavigationThrottle::DEFER, result);

  base::RunLoop run_loop;
  throttle.set_cancel_deferred_navigation_callback_for_testing(
      base::BindRepeating(
          [](base::RunLoop* run_loop,
             content::NavigationThrottle::ThrottleCheckResult result) {
            EXPECT_EQ(content::NavigationThrottle::CANCEL, result);
            run_loop->Quit();
          },
          base::Unretained(&run_loop)));
  run_loop.Run();

  CheckRequestedNavigationFieldsEqual(policy_provider()->requested_navigation(),
                                      kUrl1, /* is_main_frame = */ true,
                                      /* is_same_document = */ true);
  EXPECT_EQ(policy_provider()->num_evaluated_navigations(), 1);
}

// Based on the params, the client is not interested in WillStartRequests for
// subframes. It will not be evaluated and the navigation is expected to
// proceed, even if the NavigationPolicyProvider is set to abort the current
// request.
TEST_F(NavigationPolicyThrottleTest, WillStartRequest_SubFrame) {
  MockNavigationPolicyHandle navigation_handle((GURL(kUrl2)));
  navigation_handle.set_frame_type(content::FrameType::kSubframe);
  navigation_handle.set_is_same_document(false);

  policy_provider()->set_should_abort_navigation(true);
  content::MockNavigationThrottleRegistry registry(
      &navigation_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  NavigationPolicyThrottle throttle(registry, policy_handler_.get());
  auto result = throttle.WillStartRequest();

  EXPECT_EQ(content::NavigationThrottle::PROCEED, result);
}

// Fenced-frame roots have IsInMainFrame() == true, but must be treated as
// subframes rather than primary main frames.
TEST_F(NavigationPolicyThrottleTest, FencedFrameRootTreatedAsSubframe) {
  MockNavigationPolicyHandle navigation_handle((GURL(kUrl2)));
  navigation_handle.set_frame_type(content::FrameType::kFencedFrameRoot);
  navigation_handle.set_is_same_document(false);
  ASSERT_TRUE(navigation_handle.IsInMainFrame());
  ASSERT_FALSE(navigation_handle.IsInPrimaryMainFrame());

  policy_provider()->set_should_abort_navigation(false);
  content::MockNavigationThrottleRegistry registry(
      &navigation_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  NavigationPolicyThrottle throttle(registry, policy_handler_.get());

  // START is only enabled for main frames, so a fenced-frame root proceeds
  // without evaluation.
  EXPECT_EQ(content::NavigationThrottle::PROCEED, throttle.WillStartRequest());
  EXPECT_EQ(policy_provider()->num_evaluated_navigations(), 0);

  // FAIL is enabled for subframes, so a fenced-frame root is evaluated with
  // `is_main_frame == false`.
  EXPECT_EQ(content::NavigationThrottle::DEFER, throttle.WillFailRequest());

  base::RunLoop run_loop;
  throttle.set_resume_callback_for_testing(run_loop.QuitClosure());
  run_loop.Run();

  CheckRequestedNavigationFieldsEqual(policy_provider()->requested_navigation(),
                                      kUrl2, /* is_main_frame = */ false,
                                      /* is_same_document = */ false);
  EXPECT_EQ(policy_provider()->num_evaluated_navigations(), 1);
}

// Prerendered main-frame navigations must be cancelled without consulting the
// NavigationPolicyProvider so speculative loads cannot trigger provider side
// effects or bypass policy upon activation.
TEST_F(NavigationPolicyThrottleTest, WillStartRequest_PrerenderMainFrame) {
  MockNavigationPolicyHandle navigation_handle((GURL(kUrl1)));
  navigation_handle.set_frame_type(content::FrameType::kPrerenderMainFrame);
  ASSERT_TRUE(navigation_handle.IsInMainFrame());
  ASSERT_FALSE(navigation_handle.IsInPrimaryMainFrame());

  policy_provider()->set_should_abort_navigation(false);
  content::MockNavigationThrottleRegistry registry(
      &navigation_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  NavigationPolicyThrottle throttle(registry, policy_handler_.get());

  EXPECT_EQ(content::NavigationThrottle::CANCEL, throttle.WillStartRequest());
  EXPECT_EQ(policy_provider()->num_evaluated_navigations(), 0);
}

// GuestView main-frame navigations are unsupported and must be cancelled
// without consulting the NavigationPolicyProvider.
TEST_F(NavigationPolicyThrottleTest, WillStartRequest_GuestMainFrame) {
  MockNavigationPolicyHandle navigation_handle((GURL(kUrl1)));
  navigation_handle.set_frame_type(content::FrameType::kGuestMainFrame);
  ASSERT_TRUE(navigation_handle.IsInMainFrame());
  ASSERT_FALSE(navigation_handle.IsInPrimaryMainFrame());

  policy_provider()->set_should_abort_navigation(false);
  content::MockNavigationThrottleRegistry registry(
      &navigation_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  NavigationPolicyThrottle throttle(registry, policy_handler_.get());

  EXPECT_EQ(content::NavigationThrottle::CANCEL, throttle.WillStartRequest());
  EXPECT_EQ(policy_provider()->num_evaluated_navigations(), 0);
}

// This is equivalent to WillStartRequest_SubFrame with a different
// NavigationPhase.
TEST_F(NavigationPolicyThrottleTest, WillRedirectRequest) {
  MockNavigationPolicyHandle navigation_handle((GURL(kUrl2)));
  navigation_handle.set_is_same_document(false);

  policy_provider()->set_should_abort_navigation(true);
  content::MockNavigationThrottleRegistry registry(
      &navigation_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  NavigationPolicyThrottle throttle(registry, policy_handler_.get());
  auto result = throttle.WillRedirectRequest();

  EXPECT_EQ(content::NavigationThrottle::PROCEED, result);
}

// The navigation will be evaluated, and will proceed due to the value set in
// |policy_provider_|.
TEST_F(NavigationPolicyThrottleTest, WillFailRequest) {
  MockNavigationPolicyHandle navigation_handle((GURL(kUrl1)));
  navigation_handle.set_frame_type(content::FrameType::kSubframe);
  navigation_handle.set_is_same_document(true);

  policy_provider()->set_should_abort_navigation(false);
  content::MockNavigationThrottleRegistry registry(
      &navigation_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  NavigationPolicyThrottle throttle(registry, policy_handler_.get());
  auto result = throttle.WillFailRequest();
  EXPECT_EQ(content::NavigationThrottle::DEFER, result);

  base::RunLoop run_loop;
  throttle.set_resume_callback_for_testing(run_loop.QuitClosure());
  run_loop.Run();

  CheckRequestedNavigationFieldsEqual(policy_provider()->requested_navigation(),
                                      kUrl1, /* is_main_frame = */ false,
                                      /* is_same_document = */ true);
  EXPECT_EQ(policy_provider()->num_evaluated_navigations(), 1);
}

// This navigation will be evaluated and will proceed.
TEST_F(NavigationPolicyThrottleTest, WillProcessResponse) {
  MockNavigationPolicyHandle navigation_handle((GURL(kUrl2)));
  navigation_handle.set_is_same_document(true);

  policy_provider()->set_should_abort_navigation(false);
  content::MockNavigationThrottleRegistry registry(
      &navigation_handle,
      content::MockNavigationThrottleRegistry::RegistrationMode::kHold);
  NavigationPolicyThrottle throttle(registry, policy_handler_.get());
  auto result = throttle.WillProcessResponse();
  EXPECT_EQ(content::NavigationThrottle::DEFER, result);

  base::RunLoop run_loop;
  throttle.set_resume_callback_for_testing(run_loop.QuitClosure());
  run_loop.Run();

  CheckRequestedNavigationFieldsEqual(policy_provider()->requested_navigation(),
                                      kUrl2, /* is_main_frame = */ true,
                                      /* is_same_document = */ true);
  EXPECT_EQ(policy_provider()->num_evaluated_navigations(), 1);
}
