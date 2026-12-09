// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/renderer/ash_merge_session_loader_throttle.h"

#include <memory>
#include <string_view>

#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chrome/renderer/chrome_render_thread_observer.h"
#include "services/network/public/cpp/resource_request.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/loader/url_loader_throttle.h"
#include "third_party/blink/public/mojom/loader/resource_load_info.mojom-shared.h"
#include "url/gurl.h"

namespace {

class TestChromeOSListener
    : public ChromeRenderThreadObserver::ChromeOSListener {
 public:
  TestChromeOSListener() = default;

 private:
  ~TestChromeOSListener() override = default;
};

class TestThrottleDelegate : public blink::URLLoaderThrottle::Delegate {
 public:
  void CancelWithError(int error_code,
                       std::string_view custom_reason) override {}
  void Resume() override { resumed_future_.SetValue(); }

  bool WaitForResume() { return resumed_future_.Wait(); }
  bool resumed() const { return resumed_future_.IsReady(); }

 private:
  base::test::TestFuture<void> resumed_future_;
};

}  // namespace

class AshMergeSessionLoaderThrottleTest : public ::testing::Test {
 public:
  AshMergeSessionLoaderThrottleTest() = default;
  AshMergeSessionLoaderThrottleTest(const AshMergeSessionLoaderThrottleTest&) =
      delete;
  AshMergeSessionLoaderThrottleTest& operator=(
      const AshMergeSessionLoaderThrottleTest&) = delete;
  ~AshMergeSessionLoaderThrottleTest() override = default;

 protected:
  void SetUp() override {
    listener_ = base::MakeRefCounted<TestChromeOSListener>();
    throttler_ = std::make_unique<AshMergeSessionLoaderThrottle>(listener_);
    throttler_->set_delegate(&delegate_);
  }

  network::ResourceRequest CreateGoogleXHRRequest() {
    network::ResourceRequest url_request;
    url_request.resource_type =
        static_cast<int>(blink::mojom::ResourceType::kXhr);
    url_request.url = GURL("https://www.google.com");
    return url_request;
  }

  network::ResourceRequest CreateNonGoogleXHRRequest() {
    network::ResourceRequest url_request;
    url_request.resource_type =
        static_cast<int>(blink::mojom::ResourceType::kXhr);
    url_request.url = GURL("https://www.example.com");
    return url_request;
  }

  base::test::SingleThreadTaskEnvironment task_environment_;
  TestThrottleDelegate delegate_;
  scoped_refptr<TestChromeOSListener> listener_;
  std::unique_ptr<AshMergeSessionLoaderThrottle> throttler_;
};

// Requests to a Google subdomain should be throttled until cookie minting is
// complete.
TEST_F(AshMergeSessionLoaderThrottleTest, RequestsToGoogleShouldBeThrottled) {
  network::ResourceRequest url_request = CreateGoogleXHRRequest();
  bool will_be_throttled = false;
  throttler_->WillStartRequest(&url_request, &will_be_throttled);
  EXPECT_TRUE(will_be_throttled);
}

// Requests to a non-Google resource should not be throttled even if cookie
// minting is in progress.
TEST_F(AshMergeSessionLoaderThrottleTest,
       RequestsToNonGoogleResourcesShouldNotBeThrottled) {
  network::ResourceRequest url_request = CreateNonGoogleXHRRequest();

  // `will_be_throttled` is `false` here and should remain `false` after
  // `AshMergeSessionLoaderThrottle::WillStartRequest()` is called.
  // `AshMergeSessionLoaderThrottle::WillStartRequest()` doesn't change the
  // value of `will_be_throttled` if the request will not be throttled.
  bool will_be_throttled = false;
  throttler_->WillStartRequest(&url_request, &will_be_throttled);
  EXPECT_FALSE(will_be_throttled);
}

// Offline requests to Google should not be throttled even when cookie minting
// is in progress, and throttling should resume if connectivity returns.
TEST_F(AshMergeSessionLoaderThrottleTest,
       OfflineRequestsToGoogleShouldNotBeThrottled) {
  base::test::ScopedFeatureList scoped_feature_list{
      kAshMergeSessionThrottleSkipOffline};

  listener_->SetOnline(false);

  network::ResourceRequest url_request = CreateGoogleXHRRequest();
  bool will_be_throttled = false;
  throttler_->WillStartRequest(&url_request, &will_be_throttled);
  EXPECT_FALSE(will_be_throttled);

  listener_->SetOnline(true);
  throttler_->WillStartRequest(&url_request, &will_be_throttled);
  EXPECT_TRUE(will_be_throttled);
}

// Transitioning offline while a Google request is already deferred should
// resume it immediately rather than waiting for the 20s timeout.
TEST_F(AshMergeSessionLoaderThrottleTest,
       OfflineTransitionResumesAlreadyDeferredRequest) {
  base::test::ScopedFeatureList scoped_feature_list{
      kAshMergeSessionThrottleSkipOffline};

  network::ResourceRequest url_request = CreateGoogleXHRRequest();
  bool will_be_throttled = false;
  throttler_->WillStartRequest(&url_request, &will_be_throttled);
  EXPECT_TRUE(will_be_throttled);
  EXPECT_FALSE(delegate_.resumed());

  listener_->SetOnline(false);
  EXPECT_TRUE(delegate_.WaitForResume());
}

// Disabling the feature keeps offline Google XHR requests throttled and
// prevents offline transitions from resuming already-deferred requests early.
TEST_F(AshMergeSessionLoaderThrottleTest,
       OfflineRequestsStillThrottledWhenFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(
      kAshMergeSessionThrottleSkipOffline);

  listener_->SetOnline(false);

  network::ResourceRequest url_request = CreateGoogleXHRRequest();
  bool will_be_throttled = false;
  throttler_->WillStartRequest(&url_request, &will_be_throttled);
  EXPECT_TRUE(will_be_throttled);

  listener_->SetOnline(false);

  // Flush any tasks that SetOnline(false) would have posted if enabled.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_FALSE(delegate_.resumed());
}
