// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/components/security_interstitials/safe_browsing/safe_browsing_tab_helper.h"

#import <Foundation/Foundation.h>

#import <memory>
#import <optional>
#import <vector>

#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/strings/string_number_conversions.h"
#import "base/test/bind.h"
#import "base/test/run_until.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/test_future.h"
#import "components/safe_browsing/core/common/features.h"
#import "components/safe_browsing/ios/browser/safe_browsing_url_allow_list.h"
#import "components/security_interstitials/core/unsafe_resource.h"
#import "ios/components/security_interstitials/safe_browsing/fake_safe_browsing_client.h"
#import "ios/components/security_interstitials/safe_browsing/fake_safe_browsing_service.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_error.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_query_manager.h"
#import "ios/components/security_interstitials/safe_browsing/safe_browsing_unsafe_resource_container.h"
#import "ios/web/public/navigation/navigation_item.h"
#import "ios/web/public/test/fakes/fake_browser_state.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "net/base/apple/url_conversions.h"
#import "services/network/public/mojom/fetch_api.mojom.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/gtest_mac.h"
#import "testing/platform_test.h"

namespace {
enum class SafeBrowsingDecisionTimingWithAsync {
  kBeforeResponseAsyncDisabled,
  kBeforeResponseAsyncEnabled,
  kAfterResponseAsyncDisabled,
  kAfterResponseAsyncEnabled
};

// `FakeWebState` subclass that records its registered `WebStatePolicyDecider`
// and `WebStateObserver` so tests can invoke `ShouldAllowResponse()` or
// `DidFinishNavigation()` directly without hitting `FakeWebState`'s
// non-reentrant `ObserverList` checks on synchronous `WebState` destruction
// (production `WebStateImpl` uses `base::ReentrantObserverList`).
class PolicyDeciderCapturingFakeWebState : public web::FakeWebState {
 public:
  void AddPolicyDecider(web::WebStatePolicyDecider* decider) override {
    CHECK(!policy_decider_);
    policy_decider_ = decider;
    web::FakeWebState::AddPolicyDecider(decider);
  }

  void RemovePolicyDecider(web::WebStatePolicyDecider* decider) override {
    if (policy_decider_ == decider) {
      policy_decider_ = nullptr;
    }
    web::FakeWebState::RemovePolicyDecider(decider);
  }

  void AddObserver(web::WebStateObserver* observer) override {
    CHECK(!web_state_observer_);
    web_state_observer_ = observer;
    web::FakeWebState::AddObserver(observer);
  }

  void RemoveObserver(web::WebStateObserver* observer) override {
    if (web_state_observer_ == observer) {
      web_state_observer_ = nullptr;
    }
    web::FakeWebState::RemoveObserver(observer);
  }

  web::WebStatePolicyDecider* policy_decider() { return policy_decider_; }
  web::WebStateObserver* web_state_observer() { return web_state_observer_; }

 private:
  raw_ptr<web::WebStatePolicyDecider> policy_decider_ = nullptr;
  raw_ptr<web::WebStateObserver> web_state_observer_ = nullptr;
};
}  // namespace

class SafeBrowsingTabHelperTest
    : public testing::TestWithParam<
          std::tuple<SafeBrowsingDecisionTimingWithAsync, bool>> {
 protected:
  SafeBrowsingTabHelperTest()
      : browser_state_(std::make_unique<web::FakeBrowserState>()),
        client_(/*pref_service=*/nullptr) {
    feature_list_.InitWithFeatureState(safe_browsing::kLocalListsUseSBv5,
                                       UseV5());
    SafeBrowsingQueryManager::CreateForWebState(&web_state_, &client_);
    SafeBrowsingTabHelper::CreateForWebState(&web_state_, &client_);
    SafeBrowsingUrlAllowList::CreateForWebState(&web_state_);
    SafeBrowsingUnsafeResourceContainer::CreateForWebState(&web_state_);
    auto navigation_manager = std::make_unique<web::FakeNavigationManager>();
    navigation_manager_ = navigation_manager.get();
    web_state_.SetNavigationManager(std::move(navigation_manager));
    web_state_.SetBrowserState(browser_state_.get());
  }

  SafeBrowsingDecisionTimingWithAsync GetTiming() const {
    return std::get<0>(GetParam());
  }

  bool UseV5() const { return std::get<1>(GetParam()); }

  // Whether Safe Browsing decisions arrive before calls to
  // ShouldAllowResponseUrl().
  bool SafeBrowsingDecisionArrivesBeforeResponse() const {
    return GetTiming() == SafeBrowsingDecisionTimingWithAsync::
                              kBeforeResponseAsyncDisabled ||
           GetTiming() ==
               SafeBrowsingDecisionTimingWithAsync::kBeforeResponseAsyncEnabled;
  }

  // Helper function that calls into WebState::ShouldAllowRequest with the
  // given `url` and `for_main_frame`.
  web::WebStatePolicyDecider::PolicyDecision ShouldAllowRequestUrl(
      const GURL& url,
      bool for_main_frame = true,
      ui::PageTransition transition =
          ui::PageTransition::PAGE_TRANSITION_FIRST) {
    const web::WebStatePolicyDecider::RequestInfo request_info(
        transition, for_main_frame, /*target_frame_is_cross_origin=*/false,
        /*target_window_is_cross_origin=*/false,
        /*is_user_initiated=*/false, /*user_tapped_recently=*/false,
        /*source_frame_origin=*/std::nullopt);
    __block bool callback_called = false;
    __block web::WebStatePolicyDecider::PolicyDecision policy_decision =
        web::WebStatePolicyDecider::PolicyDecision::Allow();
    auto callback =
        base::BindOnce(^(web::WebStatePolicyDecider::PolicyDecision decision) {
          policy_decision = decision;
          callback_called = true;
        });
    web_state_.ShouldAllowRequest(
        [NSURLRequest requestWithURL:net::NSURLWithGURL(url)], request_info,
        std::move(callback));
    EXPECT_TRUE(callback_called);
    return policy_decision;
  }

  // Helper function that calls into WebState::ShouldAllowResponse with the
  // given `url` and `for_main_frame`, waits for the callback with the decision
  // to be called, and returns the decision.
  web::WebStatePolicyDecider::PolicyDecision ShouldAllowResponseUrl(
      const GURL& url,
      bool for_main_frame = true) {
    NSURLResponse* response =
        [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url)
                                  MIMEType:@"text/html"
                     expectedContentLength:0
                          textEncodingName:nil];
    __block bool callback_called = false;
    __block web::WebStatePolicyDecider::PolicyDecision policy_decision =
        web::WebStatePolicyDecider::PolicyDecision::Allow();
    auto callback =
        base::BindOnce(^(web::WebStatePolicyDecider::PolicyDecision decision) {
          policy_decision = decision;
          callback_called = true;
        });
    web::WebStatePolicyDecider::ResponseInfo response_info(for_main_frame);
    web_state_.ShouldAllowResponse(response, response_info,
                                   std::move(callback));
    base::RunLoop().RunUntilIdle();
    EXPECT_TRUE(callback_called);
    return policy_decision;
  }

  // Helper function that simulates a main frame load to a safe URL, returning
  // the NavigationItem that was committed.  Used for sub frame tests.
  web::NavigationItem* SimulateSafeMainFrameLoad() {
    GURL safe_url("http://chromium.test");
    navigation_manager_->AddItem(safe_url, ui::PAGE_TRANSITION_LINK);
    web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
        navigation_manager_->GetItemCount() - 1);
    navigation_manager_->SetLastCommittedItem(item);

    web::FakeNavigationContext context;
    context.SetHasCommitted(true);
    web_state_.OnNavigationFinished(&context);

    return item;
  }

  // Helper function that simulates a main frame redirect.
  void SimulateMainFrameRedirect() {
    web::FakeNavigationContext context;
    web_state_.OnNavigationRedirected(&context);
  }

  // Helper function to run all async callbacks first then sync callbacks.
  void RunAsyncCallbacksThenSyncCallbacks() {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(^() {
          client_.run_async_callbacks();
        }));
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(^() {
          client_.run_sync_callbacks();
        }));

    // TODO(crbug.com/359420122): Remove when clean up is complete.
    if (SafeBrowsingDecisionArrivesBeforeResponse()) {
      base::RunLoop().RunUntilIdle();
    }
  }

  // Helper function to run all sync callbacks first then async callbacks.
  void RunSyncCallbacksThenAsyncCallbacks() {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(^() {
          client_.run_sync_callbacks();
        }));
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(^() {
          client_.run_async_callbacks();
        }));

    // TODO(crbug.com/359420122): Remove when clean up is complete.
    if (SafeBrowsingDecisionArrivesBeforeResponse()) {
      base::RunLoop().RunUntilIdle();
    }
  }

  // Posts a task to run all pending sync callbacks stored on `client_`.
  void PostRunSyncCallbacks() {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&SafeBrowsingTabHelperTest::RunSyncCallbacks,
                                  weak_factory_.GetWeakPtr()));
  }

  // Posts a task to run all pending sync callbacks stored on `client_` and,
  // when Safe Browsing decisions arrive before `ShouldAllowResponse()`, waits
  // until all sync callbacks have run.
  [[nodiscard]] bool PostRunSyncCallbacksAndWaitIfBeforeResponse() {
    PostRunSyncCallbacks();
    return !SafeBrowsingDecisionArrivesBeforeResponse() ||
           base::test::RunUntil(
               [&] { return client_.sync_completion_callbacks_.empty(); });
  }

  // Runs all pending sync callbacks stored on `client_`.
  void RunSyncCallbacks() { client_.run_sync_callbacks(); }

  // Waits until the unsafe verdict for `url` has been processed and recorded
  // as a pending decision in `SafeBrowsingUrlAllowList`. Unsafe verdicts reach
  // `SafeBrowsingTabHelper` through a posted task that displays the blocking
  // page, so they are not processed when `run_async_callbacks()` returns.
  [[nodiscard]] bool WaitForPendingUnsafeNavigationDecision(const GURL& url) {
    return base::test::RunUntil([&] {
      SafeBrowsingUrlAllowList* allow_list =
          SafeBrowsingUrlAllowList::FromWebState(&web_state_);
      return allow_list && allow_list->IsUnsafeNavigationDecisionPending(url);
    });
  }

  // Creates a `FakeWebState` attached to `browser_state_` and `client_` with
  // Safe Browsing helpers installed, for tests that destroy the `WebState`
  // synchronously during a callback.
  std::unique_ptr<PolicyDeciderCapturingFakeWebState> CreateWebState() {
    auto web_state = std::make_unique<PolicyDeciderCapturingFakeWebState>();
    SafeBrowsingQueryManager::CreateForWebState(web_state.get(), &client_);
    SafeBrowsingTabHelper::CreateForWebState(web_state.get(), &client_);
    SafeBrowsingUrlAllowList::CreateForWebState(web_state.get());
    SafeBrowsingUnsafeResourceContainer::CreateForWebState(web_state.get());
    web_state->SetNavigationManager(
        std::make_unique<web::FakeNavigationManager>());
    web_state->SetBrowserState(browser_state_.get());
    return web_state;
  }

  // Calls `web_state->ShouldAllowRequest()` with `url` and `for_main_frame`
  // and returns the synchronous decision.
  web::WebStatePolicyDecider::PolicyDecision ShouldAllowRequestUrlForWebState(
      web::FakeWebState* web_state,
      const GURL& url,
      bool for_main_frame = true,
      ui::PageTransition transition =
          ui::PageTransition::PAGE_TRANSITION_FIRST) {
    const web::WebStatePolicyDecider::RequestInfo request_info(
        transition, for_main_frame, /*target_frame_is_cross_origin=*/false,
        /*target_window_is_cross_origin=*/false,
        /*is_user_initiated=*/false, /*user_tapped_recently=*/false,
        /*source_frame_origin=*/std::nullopt);
    __block bool callback_called = false;
    __block web::WebStatePolicyDecider::PolicyDecision policy_decision =
        web::WebStatePolicyDecider::PolicyDecision::Allow();
    auto callback =
        base::BindOnce(^(web::WebStatePolicyDecider::PolicyDecision decision) {
          policy_decision = decision;
          callback_called = true;
        });
    web_state->ShouldAllowRequest(
        [NSURLRequest requestWithURL:net::NSURLWithGURL(url)], request_info,
        std::move(callback));
    EXPECT_TRUE(callback_called);
    return policy_decision;
  }

  // Calls `web_state->ShouldAllowResponse()` with `url` and `for_main_frame`,
  // waits for the decision callback to run, and returns the decision.
  web::WebStatePolicyDecider::PolicyDecision ShouldAllowResponseUrlForWebState(
      web::FakeWebState* web_state,
      const GURL& url,
      bool for_main_frame = true) {
    NSURLResponse* response =
        [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url)
                                  MIMEType:@"text/html"
                     expectedContentLength:0
                          textEncodingName:nil];
    base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;
    web::WebStatePolicyDecider::ResponseInfo response_info(for_main_frame);
    web_state->ShouldAllowResponse(response, response_info,
                                   future.GetCallback());
    return future.Take();
  }

  // Simulates the web layer committing `context` to `url`.
  void CommitNavigation(
      web::FakeNavigationContext* context,
      const GURL& url,
      ui::PageTransition transition = ui::PAGE_TRANSITION_LINK) {
    navigation_manager_->AddItem(url, transition);
    navigation_manager_->SetLastCommittedItem(
        navigation_manager_->GetItemAtIndex(
            navigation_manager_->GetItemCount() - 1));
    context->SetHasCommitted(true);
    web_state_.OnNavigationFinished(context);
  }

  // Simulates `context` finishing without committing.
  void CancelNavigation(web::FakeNavigationContext* context) {
    context->SetHasCommitted(false);
    context->SetIsSameDocument(false);
    web_state_.OnNavigationFinished(context);
  }

  // Exercises clearing `pending_main_frame_redirect_chain_` when `WebState` is
  // destroyed synchronously by a discarded query's `response_callback` on a
  // sync-unsafe response, either immediately in `ShouldAllowResponse()` or
  // delayed in `OnMainFrameUrlSyncQueryDecided()`.
  void VerifySyncUnsafeRedirectClearDestroyingWebState(
      bool deliver_sync_before_response) {
    GURL url_a("http://chromium-a.test");
    GURL url_b("http://" + FakeSafeBrowsingService::kUnsafeHost);
    bool a_callback_called = false;
    web::WebStatePolicyDecider::PolicyDecision a_decision =
        web::WebStatePolicyDecider::PolicyDecision::Allow();
    base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> b_future;
    std::unique_ptr<PolicyDeciderCapturingFakeWebState> local_web_state =
        CreateWebState();
    base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();

    web::WebStatePolicyDecider* policy_decider =
        local_web_state->policy_decider();
    ASSERT_TRUE(policy_decider);
    web::WebStateObserver* observer = local_web_state->web_state_observer();
    ASSERT_TRUE(observer);

    // Navigation A stores a pending `response_callback` on
    // `pending_main_frame_query_` while its sync check is still incomplete.
    EXPECT_TRUE(ShouldAllowRequestUrlForWebState(local_web_state.get(), url_a)
                    .ShouldAllowNavigation());
    NSURLResponse* response_a =
        [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url_a)
                                  MIMEType:@"text/html"
                     expectedContentLength:0
                          textEncodingName:nil];
    policy_decider->ShouldAllowResponse(
        response_a,
        web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
        base::BindLambdaForTesting(
            [&](web::WebStatePolicyDecider::PolicyDecision decision) {
              a_decision = decision;
              a_callback_called = true;
              local_web_state.reset();
            }));
    ASSERT_FALSE(a_callback_called);

    // Navigation B starts and redirects, moving `url_a` (with its live
    // `response_callback`) into `pending_main_frame_redirect_chain_`.
    EXPECT_TRUE(ShouldAllowRequestUrlForWebState(local_web_state.get(), url_b)
                    .ShouldAllowNavigation());
    web::FakeNavigationContext context_b;
    context_b.SetUrl(url_b);
    observer->DidRedirectNavigation(local_web_state.get(), &context_b);

    if (deliver_sync_before_response) {
      client_.run_sync_callbacks();
      SafeBrowsingUrlAllowList* allow_list =
          SafeBrowsingUrlAllowList::FromWebState(local_web_state.get());
      ASSERT_TRUE(allow_list);
      ASSERT_TRUE(base::test::RunUntil([&] {
        return allow_list->IsUnsafeNavigationDecisionPending(url_b);
      }));
    }
    ASSERT_TRUE(weak_web_state);
    ASSERT_FALSE(a_callback_called);

    NSURLResponse* response_b =
        [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url_b)
                                  MIMEType:@"text/html"
                     expectedContentLength:0
                          textEncodingName:nil];
    policy_decider->ShouldAllowResponse(
        response_b,
        web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
        b_future.GetCallback());

    if (!deliver_sync_before_response) {
      ASSERT_FALSE(b_future.IsReady());
      client_.run_sync_callbacks();
    }

    web::WebStatePolicyDecider::PolicyDecision b_decision = b_future.Take();
    EXPECT_FALSE(weak_web_state);
    EXPECT_TRUE(a_callback_called);
    EXPECT_TRUE(a_decision.ShouldCancelNavigation());
    EXPECT_FALSE(a_decision.ShouldDisplayError());
    EXPECT_TRUE(b_decision.ShouldCancelNavigation());
    EXPECT_FALSE(b_decision.ShouldDisplayError());
    if (!deliver_sync_before_response) {
      EXPECT_FALSE(client_.main_frame_cancellation_decided_called());
    }
  }

  static constexpr size_t kMaxInFlightNavigations =
      SafeBrowsingTabHelper::kMaxInFlightNavigations;

  base::test::ScopedFeatureList feature_list_;
  web::WebTaskEnvironment task_environment_{
      web::WebTaskEnvironment::MainThreadType::IO};
  std::unique_ptr<web::FakeBrowserState> browser_state_;
  web::FakeWebState web_state_;
  raw_ptr<web::FakeNavigationManager> navigation_manager_ = nullptr;
  FakeSafeBrowsingClient client_;
  base::WeakPtrFactory<SafeBrowsingTabHelperTest> weak_factory_{this};
};

// Tests the case of a single navigation request and response, for a URL that is
// safe.
TEST_P(SafeBrowsingTabHelperTest, SingleSafeRequestAndResponse) {
  GURL url("http://chromium.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
}

// Tests the case of a single navigation request and response, for a URL that is
// safe where the async query completes before the sync query.
TEST_P(SafeBrowsingTabHelperTest, SingleSafeRequestAndResponseAsyncQueryFirst) {
  GURL url("http://chromium.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  RunAsyncCallbacksThenSyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
}

// Tests the case of a single navigation request and response, for a URL that is
// unsafe.
TEST_P(SafeBrowsingTabHelperTest, SingleUnsafeRequestAndResponse) {
  GURL url("http://" + FakeSafeBrowsingService::kUnsafeHost);
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());

  NSError* decision_error = response_decision.GetDisplayError();
  EXPECT_NSEQ(decision_error.domain, kSafeBrowsingErrorDomain);
  EXPECT_EQ(static_cast<SafeBrowsingErrorCode>(decision_error.code),
            SafeBrowsingErrorCode::kUnsafeResource);
}

// Tests the case of a single navigation request and response, for a URL that is
// blocked by an Enterprise organization.
TEST_P(SafeBrowsingTabHelperTest, SingleEnterpriseBlockRequestAndResponse) {
  GURL url("http://" + FakeSafeBrowsingService::kEnterpriseBlockHost);
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);

  EXPECT_TRUE(response_decision.ShouldCancelNavigation());

  NSError* decision_error = response_decision.GetDisplayError();
  EXPECT_NSEQ(decision_error.domain, kSafeBrowsingErrorDomain);
  EXPECT_EQ(static_cast<SafeBrowsingErrorCode>(decision_error.code),
            SafeBrowsingErrorCode::kEnterpriseBlock);
}

// Tests the case of a single navigation request and response, for a URL that
// requires displaying a warning from an Enterprise organization.
TEST_P(SafeBrowsingTabHelperTest, SingleEnterpriseWarnRequestAndResponse) {
  GURL url("http://" + FakeSafeBrowsingService::kEnterpriseWarnHost);
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);

  EXPECT_TRUE(response_decision.ShouldCancelNavigation());

  NSError* decision_error = response_decision.GetDisplayError();
  EXPECT_NSEQ(decision_error.domain, kSafeBrowsingErrorDomain);
  EXPECT_EQ(static_cast<SafeBrowsingErrorCode>(decision_error.code),
            SafeBrowsingErrorCode::kEnterpriseWarn);
}

// Tests the case of a single navigation request and response, for a URL that is
// unsafe where the async query is completed before the sync query.
TEST_P(SafeBrowsingTabHelperTest,
       SingleUnsafeRequestAndResponseAsyncQueryFirst) {
  GURL url("http://" + FakeSafeBrowsingService::kUnsafeHost);
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  RunAsyncCallbacksThenSyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
}

// Tests the case of a single safe navigation where the response URL has a
// different ref than the request URL.
TEST_P(SafeBrowsingTabHelperTest, SafeRequestAndResponseWithDifferingRef) {
  GURL request_url("http://chromium.test");
  GURL response_url("http://chromium.test#ref");
  EXPECT_TRUE(ShouldAllowRequestUrl(request_url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(response_url);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
}

// Tests the case of a single unsafe navigation where the response URL has a
// different ref than the request URL.
TEST_P(SafeBrowsingTabHelperTest, UnsafeRequestAndResponseWithDifferingRef) {
  GURL request_url("http://" + FakeSafeBrowsingService::kUnsafeHost);
  GURL response_url("http://" + FakeSafeBrowsingService::kUnsafeHost + "#ref");
  EXPECT_TRUE(ShouldAllowRequestUrl(request_url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(response_url);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
}

// Tests the case of a single navigation request followed by multiple responses
// for the same URL.
TEST_P(SafeBrowsingTabHelperTest, RepeatedResponse) {
  GURL url("http://chromium.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
  response_decision = ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
  response_decision = ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
}

// Tests the case of multiple requests, followed by a single response skipping
// some of the request URLs.
TEST_P(SafeBrowsingTabHelperTest, MultipleRequestsSingleResponse) {
  GURL url1("http://chromium.test");
  GURL url2("http://chromium3.test");
  GURL url3("http://" + FakeSafeBrowsingService::kUnsafeHost);
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url3);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
}

// Tests the case of repeated requests for the same unsafe URL, ensuring that
// request decisions are not re-used and distinct errors are returned.
TEST_P(SafeBrowsingTabHelperTest, RepeatedRequestsGetDistinctError) {
  // Compare the NSError objects.
  GURL url("http://" + FakeSafeBrowsingService::kUnsafeHost);
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldDisplayError());

  auto request_decision2 = ShouldAllowRequestUrl(url);
  EXPECT_TRUE(request_decision2.ShouldDisplayError());
  EXPECT_NE(response_decision.GetDisplayError(),
            request_decision2.GetDisplayError());
}

// Tests the case of a request and response with URLs that have an unsupported
// scheme.
TEST_P(SafeBrowsingTabHelperTest, RequestAndResponseWithUnsupportedScheme) {
  GURL request_url("blob:http://chromium.test/123");
  EXPECT_TRUE(ShouldAllowRequestUrl(request_url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  GURL response_url("blob:http://chromium.test/456");
  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(response_url);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
}

// Tests the case of a request and response that are not identical, but have
// the same host.
TEST_P(SafeBrowsingTabHelperTest, RequestAndResponseWithOnlyMatchingHost) {
  GURL request_url("http://chromium.test/page1.html");
  GURL response_url("http://chromium.test/page2.html");

  EXPECT_TRUE(ShouldAllowRequestUrl(request_url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  // We cannot use `ShouldAllowResponseUrl` directly because the verification
  // check now begins during ShouldAllowResponse, requiring manual invocation of
  // test callbacks to fulfill it.
  NSURLResponse* response =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(response_url)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  bool callback_called = false;
  web::WebStatePolicyDecider::PolicyDecision policy_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  auto callback = base::BindLambdaForTesting(
      [&](web::WebStatePolicyDecider::PolicyDecision decision) {
        policy_decision = decision;
        callback_called = true;
      });
  web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);
  web_state_.ShouldAllowResponse(response, response_info, std::move(callback));

  // Fulfill the queued on-demand Safe Browsing check for response_url.
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil([&] { return callback_called; }));

  EXPECT_TRUE(policy_decision.ShouldAllowNavigation());
}

// Tests the case of a single sub frame navigation request and response, for a
// URL that is unsafe.
TEST_P(SafeBrowsingTabHelperTest, UnsafeSubFrameRequestAndResponse) {
  GURL url("http://" + FakeSafeBrowsingService::kUnsafeHost);
  SimulateSafeMainFrameLoad();

  // Execute ShouldAllowRequest() for an unsafe subframe navigation.
  auto sub_frame_request_decision =
      ShouldAllowRequestUrl(url, /*for_main_frame=*/false);
  EXPECT_TRUE(sub_frame_request_decision.ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  // Verify that the sub frame navigation is allowed.
  web::WebStatePolicyDecider::PolicyDecision sub_frame_response_decision =
      ShouldAllowResponseUrl(url, /*for_main_frame=*/false);
  EXPECT_TRUE(sub_frame_response_decision.ShouldAllowNavigation());
}

// Tests the case of a main frame reload request that arrives when both the last
// committed item and pending items are null.
TEST_P(SafeBrowsingTabHelperTest, MainFrameReload) {
  GURL url("http://chromium.test");
  ASSERT_FALSE(navigation_manager_->GetLastCommittedItem());
  ASSERT_FALSE(navigation_manager_->GetPendingItem());

  auto request_decision = ShouldAllowRequestUrl(
      url, /*for_main_frame=*/true, ui::PageTransition::PAGE_TRANSITION_RELOAD);
  EXPECT_TRUE(request_decision.ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
}

// Tests the case of a redirection chain, where all URLs in the chain are safe.
TEST_P(SafeBrowsingTabHelperTest, SafeRedirectChain) {
  GURL url1("http://chromium1.test");
  GURL url2("http://chromium2.test");
  GURL url3("http://chromium3.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  SimulateMainFrameRedirect();

  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url3);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());

  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&context);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(),
            std::vector<GURL>({url1, url2, url3}));
}

// Tests that GetRedirectChain returns the expected URL for a navigation without
// redirects.
TEST_P(SafeBrowsingTabHelperTest, NonRedirectChain) {
  GURL url("http://chromium.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());

  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&context);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url}));
}

// Tests the case of a redirection chain, where the first URL in the chain is
// unsafe and the rest are safe.
TEST_P(SafeBrowsingTabHelperTest, RedirectChainFirstRequestUnsafe) {
  GURL url1("http://" + FakeSafeBrowsingService::kUnsafeHost);
  GURL url2("http://chromium2.test");
  GURL url3("http://chromium3.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url3);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
}

// Tests the case of a redirection chain with async checks, where the first URL
// in the chain is found as unsafe from sync queries and the rest are safe.
TEST_P(SafeBrowsingTabHelperTest,
       RedirectChainFirstRequestUnsafeWithAsyncChecks) {
  GURL url1("http://" + FakeSafeBrowsingService::kUnsafeHost);
  GURL url2("http://chromium2.test");
  GURL url3("http://chromium3.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url3);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
}

// Tests the case of a redirection chain, where the middle URL in the chain is
// unsafe and the rest are safe.
TEST_P(SafeBrowsingTabHelperTest, RedirectChainMiddleRequestUnsafe) {
  GURL url1("http://chromium1.test");
  GURL url2("http://" + FakeSafeBrowsingService::kUnsafeHost);
  GURL url3("http://chromium3.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url3);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
}

// Tests the case of a redirection chain with async checks, where the middle URL
// in the chain is found as unsafe from sync queries and the rest are safe.
TEST_P(SafeBrowsingTabHelperTest,
       RedirectChainMiddleRequestUnsafeWithAsyncCheck) {
  GURL url1("http://chromium1.test");
  GURL url2("http://" + FakeSafeBrowsingService::kUnsafeHost);
  GURL url3("http://chromium3.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  SimulateMainFrameRedirect();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url3);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
}

// Tests the case of a redirection chain, where the final URL in the chain is
// unsafe and the rest are safe.
TEST_P(SafeBrowsingTabHelperTest, RedirectChainFinalRequestUnsafe) {
  GURL url1("http://chromium1.test");
  GURL url2("http://chromium3.test");
  GURL url3("http://" + FakeSafeBrowsingService::kUnsafeHost);
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url3);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
}

// Tests the case of a redirection chain with async check, where the final URL
// in the chain is found as unsafe from sync queries and the rest are safe.
TEST_P(SafeBrowsingTabHelperTest,
       RedirectChainFinalRequestUnsafeWithAsyncCheck) {
  GURL url1("http://chromium1.test");
  GURL url2("http://chromium3.test");
  GURL url3("http://" + FakeSafeBrowsingService::kUnsafeHost);
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url3);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
}

// Tests the case of a redirection chain, where the all URLs in the chain are
// unsafe.
TEST_P(SafeBrowsingTabHelperTest, RedirectChainAllRequestsUnsafe) {
  GURL url1("http://" + FakeSafeBrowsingService::kUnsafeHost + "/1");
  GURL url2("http://" + FakeSafeBrowsingService::kUnsafeHost + "/2");
  GURL url3("http://" + FakeSafeBrowsingService::kUnsafeHost + "/3");
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url3);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
}

// Tests the case of a redirection chain with async check, where the all URLs in
// the chain are found as unsafe from sync queries.
TEST_P(SafeBrowsingTabHelperTest,
       RedirectChainAllRequestsUnsafeWithAsyncCheck) {
  GURL url1("http://" + FakeSafeBrowsingService::kUnsafeHost + "/1");
  GURL url2("http://" + FakeSafeBrowsingService::kUnsafeHost + "/2");
  GURL url3("http://" + FakeSafeBrowsingService::kUnsafeHost + "/3");
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url3);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
}

// Tests that when there are consecutive requests without a redirect, the
// decision for the final request is unaffected by the decision for an earlier
// request.
TEST_P(SafeBrowsingTabHelperTest, ConsecutiveRequestsWithoutRedirect) {
  GURL url1("http://" + FakeSafeBrowsingService::kUnsafeHost + "/1");
  GURL url2("http://" + FakeSafeBrowsingService::kUnsafeHost + "/2");
  GURL url3("http://chromium.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  // Since there was no redirect, `url3` should be treated as safe.
  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url3);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
}

// Tests the case of a redirection chain that is interuppted by an unrelated
// request.
TEST_P(SafeBrowsingTabHelperTest, InterruptedUnsafeRedirectChain) {
  GURL url1("http://" + FakeSafeBrowsingService::kUnsafeHost + "/1");
  GURL url2("http://" + FakeSafeBrowsingService::kUnsafeHost + "/2");
  GURL url3("http://chromium3.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  // Interrupt the redirection chain with a brand new unrelated query. This
  // should be treated as safe.
  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url3);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
}

// Tests the case of a redirection chain with sync and async checks that are
// interrupted by an unrelated request.
TEST_P(SafeBrowsingTabHelperTest,
       InterruptedUnsafeRedirectChainWithAsyncCheck) {
  GURL url1("http://" + FakeSafeBrowsingService::kUnsafeHost + "/1");
  GURL url2("http://" + FakeSafeBrowsingService::kUnsafeHost + "/2");
  GURL url3("http://chromium3.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  // Interrupt the redirection chain with a brand new unrelated query. This
  // should be treated as safe.
  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url3);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
}

// Tests the case of a redirection chain where a safe URL redirects to itself.
TEST_P(SafeBrowsingTabHelperTest, RedirectToSameSafeURL) {
  GURL url("http://chromium.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  // Simulate the URL redirecting to itself multiple times before producing a
  // response.
  SimulateMainFrameRedirect();
  SimulateMainFrameRedirect();
  SimulateMainFrameRedirect();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
}

// Tests the case of a redirection chain where an unsafe URL redirects to
// itself.
TEST_P(SafeBrowsingTabHelperTest, RedirectToSameUnsafeURL) {
  GURL url("http://" + FakeSafeBrowsingService::kUnsafeHost);
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  // Simulate the URL redirecting to itself multiple times before producing a
  // response.
  SimulateMainFrameRedirect();
  SimulateMainFrameRedirect();
  SimulateMainFrameRedirect();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
}

// Tests the case of a redirection chain where all URLs in the chain are safe,
// and one URL appears multiple times.
TEST_P(SafeBrowsingTabHelperTest, SafeRedirectChainWithRepeatedURL) {
  GURL url1("http://chromium1.test");
  GURL url2("http://chromium2.test");
  GURL url3("http://chromium3.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url1);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
}

// Tests the case of a redirection chain where an unsafe URL appears multiple
// times.
TEST_P(SafeBrowsingTabHelperTest, UnsafeRedirectChainWithRepeatedURL) {
  GURL url1("http://chromium1.test");
  GURL url2("http://" + FakeSafeBrowsingService::kUnsafeHost);
  GURL url3("http://chromium3.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  base::RunLoop().RunUntilIdle();
  SimulateMainFrameRedirect();

  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  SimulateMainFrameRedirect();

  // Because the unsafe decision for `url2` was recorded even when stale, the
  // repeated request to `url2` is cancelled immediately at request time.
  auto request_decision = ShouldAllowRequestUrl(url2);
  EXPECT_TRUE(request_decision.ShouldCancelNavigation());
  EXPECT_TRUE(request_decision.ShouldDisplayError());
}

// Tests the case of a redirection where ShouldAllowRequest is not called on
// the target of the redirection but instead called a second time on the source.
TEST_P(SafeBrowsingTabHelperTest, RedirectWithMissingShouldAllowRequest) {
  GURL url1("http://chromium1.test/page1.html");
  GURL url2("http://chromium2.test/page2.html");
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  SimulateMainFrameRedirect();

  // We cannot use `ShouldAllowResponseUrl` directly because the verification
  // check now begins during ShouldAllowResponse, requiring manual invocation of
  // test callbacks to fulfill it.
  NSURLResponse* response =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url2)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  bool callback_called = false;
  web::WebStatePolicyDecider::PolicyDecision policy_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  auto callback = base::BindLambdaForTesting(
      [&](web::WebStatePolicyDecider::PolicyDecision decision) {
        policy_decision = decision;
        callback_called = true;
      });
  web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);
  web_state_.ShouldAllowResponse(response, response_info, std::move(callback));

  // Fulfill the queued on-demand Safe Browsing check for url2.
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil([&] { return callback_called; }));

  EXPECT_TRUE(callback_called);
  EXPECT_TRUE(policy_decision.ShouldAllowNavigation());
}

// Tests the case of a redirection where ShouldAllowRequest is skipped for an
// unsafe target URL, ensuring that Safe Browsing identifies the mismatch and
// blocks it.
TEST_P(SafeBrowsingTabHelperTest, RedirectWithMissingShouldAllowRequestUnsafe) {
  GURL url1("http://chromium1.test/page1.html");
  GURL url2("http://" + FakeSafeBrowsingService::kUnsafeHost);
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  // Simulate quirk: ShouldAllowRequest is called on source again instead of
  // target.
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();

  SimulateMainFrameRedirect();

  // We cannot use `ShouldAllowResponseUrl` directly because it expects
  // completion. In this edge case, the check begins during ShouldAllowResponse.
  NSURLResponse* response =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url2)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  bool callback_called = false;
  web::WebStatePolicyDecider::PolicyDecision policy_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  auto callback = base::BindLambdaForTesting(
      [&](web::WebStatePolicyDecider::PolicyDecision decision) {
        policy_decision = decision;
        callback_called = true;
      });
  web::WebStatePolicyDecider::ResponseInfo response_info(
      /*for_main_frame=*/true);
  web_state_.ShouldAllowResponse(response, response_info, std::move(callback));

  // Verify callback was NOT called yet, as the on-demand check was just queued.
  EXPECT_FALSE(callback_called);

  // Run the queued Safe Browsing checks.
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil([&] { return callback_called; }));

  EXPECT_TRUE(callback_called);
  EXPECT_TRUE(policy_decision.ShouldCancelNavigation());
  EXPECT_TRUE(policy_decision.ShouldDisplayError());
}

// Tests that client is notified when URL loaded in the main frame is unsafe.
TEST_P(SafeBrowsingTabHelperTest, UnsafeMainFrameRequestNotifiesClient) {
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kUnsafeHost);

  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url).ShouldAllowNavigation());

  // When `unsafe_url` is determined to be unsafe, the client should be
  // notified.
  EXPECT_FALSE(client_.main_frame_cancellation_decided_called());
  RunSyncCallbacksThenAsyncCallbacks();
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    base::RunLoop().RunUntilIdle();
    EXPECT_TRUE(client_.main_frame_cancellation_decided_called());
  } else {
    web::WebStatePolicyDecider::PolicyDecision response_decision =
        ShouldAllowResponseUrl(unsafe_url);
    EXPECT_TRUE(response_decision.ShouldCancelNavigation());
    EXPECT_TRUE(client_.main_frame_cancellation_decided_called());
  }
}

// Tests that client is not notified when the main frame URL is safe.
TEST_P(SafeBrowsingTabHelperTest, SafeMainFrameRequestDoesNotNotifyClient) {
  GURL safe_url("http://chromium.test");

  EXPECT_TRUE(ShouldAllowRequestUrl(safe_url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  EXPECT_FALSE(client_.main_frame_cancellation_decided_called());
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    base::RunLoop().RunUntilIdle();
  }

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(safe_url);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());
  EXPECT_FALSE(client_.main_frame_cancellation_decided_called());
}

// Tests sync check and ShouldAllowResponse() complete, but async
// check returns after a page loads. Tests that the async check forcefully
// reloads the page, and the reload request is directly cancelled.
TEST_P(SafeBrowsingTabHelperTest,
       UnsafeCommittedRedirectChainReloadAndResponse) {
  GURL url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  ASSERT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));

  // TODO(crbug.com/359420122): Remove when clean up is complete.
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    base::RunLoop().RunUntilIdle();
  }

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());

  // Simulate page loading and navigation being finished.
  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&context);

  client_.run_async_callbacks();
  // TODO(crbug.com/359420122): Remove when clean up is complete.
  base::RunLoop().RunUntilIdle();
  EXPECT_TRUE(navigation_manager_->ReloadWasCalled());

  // Simulate forced reload and triggers blocking page logic.
  auto main_frame_reload_request_decision = ShouldAllowRequestUrl(
      url, /*for_main_frame=*/true, ui::PageTransition::PAGE_TRANSITION_RELOAD);
  EXPECT_TRUE(main_frame_reload_request_decision.ShouldCancelNavigation());
  EXPECT_TRUE(main_frame_reload_request_decision.ShouldDisplayError());
}

// Tests sync check and ShouldAllowResponse() complete, and async
// check completes before a page committed. Tests that the async check allows
// the navigation to go through and reloads when the page commits, with the
// reload request being directly cancelled.
TEST_P(SafeBrowsingTabHelperTest,
       UnsafeToBeCommittedRedirectChainReloadAndResponse) {
  GURL url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  ASSERT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));

  // TODO(crbug.com/359420122): Remove when clean up is complete.
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    base::RunLoop().RunUntilIdle();
  }
  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url);
  EXPECT_TRUE(response_decision.ShouldAllowNavigation());

  client_.run_async_callbacks();
  // TODO(crbug.com/359420122): Remove when clean up is complete.
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());

  // Simulate page loading and navigation being finished.
  web::FakeNavigationContext context;
  context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&context);
  EXPECT_TRUE(navigation_manager_->ReloadWasCalled());

  // Simulate reload and triggers blocking page logic.
  auto main_frame_reload_request_decision = ShouldAllowRequestUrl(
      url, /*for_main_frame=*/true, ui::PageTransition::PAGE_TRANSITION_RELOAD);
  EXPECT_TRUE(main_frame_reload_request_decision.ShouldCancelNavigation());
  EXPECT_TRUE(main_frame_reload_request_decision.ShouldDisplayError());
}

// This is a control case for
// `PostCommitAsyncVerdictReloadShowsInterstitialWithReplaceState` below.
//
// Tests that without a `history.replaceState()` rewrite, the forced reload
// issued when a late async verdict flags an already-committed page targets
// the flagged URL itself, and the reload request is immediately cancelled
// to show the Safe Browsing interstitial.
TEST_P(SafeBrowsingTabHelperTest,
       PostCommitAsyncVerdictReloadShowsInterstitialWithoutReplaceState) {
  GURL phishing_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/phishing.html");
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Navigation to the phishing URL starts; the sync (local database) check
  // finds nothing, so the response is allowed while the async
  // (hash-real-time / URL-real-time) check is still in flight.
  EXPECT_TRUE(ShouldAllowRequestUrl(phishing_url).ShouldAllowNavigation());
  // The sync check callback is queued by the request above; run it from a
  // posted task so that it completes asynchronously, as in production.
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));

  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(phishing_url).ShouldAllowNavigation());

  // The phishing page commits with a last-committed NavigationItem.
  navigation_manager_->AddItem(phishing_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);
  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(phishing_url);
  commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&commit_context);

  // The async verdict for the phishing URL arrives: unsafe. This triggers
  // ReloadPage(), which issues a fresh navigation to the last-committed
  // item's URL — still the phishing URL.
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return navigation_manager_->LoadURLWithParamsWasCalled(); }));

  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(phishing_url, last_params->url);

  // The reload request matches the stored UnsafeResource exactly, so it is
  // cancelled and the error page (interstitial) is displayed.
  auto reload_decision =
      ShouldAllowRequestUrl(phishing_url, /*for_main_frame=*/true,
                            ui::PageTransition::PAGE_TRANSITION_RELOAD);
  EXPECT_TRUE(reload_decision.ShouldCancelNavigation());
  EXPECT_TRUE(reload_decision.ShouldDisplayError());
}

// Tests that `history.replaceState()` cannot bypass a late async Safe Browsing
// verdict:
// 1. The page commits while the async check is in flight (sync check clean).
// 2. The page runs history.replaceState({}, '', '/innocent.html'), rewriting
//    the last-committed NavigationItem's URL.
// 3. The async verdict arrives (unsafe) and ReloadPage() navigates to the
//    flagged URL rather than the attacker-chosen replaceState URL.
// 4. The reload request for the flagged URL is cancelled with an error page
//    (interstitial).
// 5. In the residual weakness scenario where the tab's back/forward history
//    already contains the replaceState target and the web-layer error /
//    back-forward repair machinery tries to reload the current WebKit
//    back-forward item (whose URL was updated by replaceState to innocent_url),
//    ShouldAllowRequest() also cancels and displays the error page because
//    an unsafe navigation decision is pending for the host.
TEST_P(SafeBrowsingTabHelperTest,
       PostCommitAsyncVerdictReloadShowsInterstitialWithReplaceState) {
  GURL phishing_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/phishing.html");
  GURL innocent_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/innocent.html");
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Navigation to the phishing URL starts; the sync (local database) check
  // finds nothing, so the response is allowed while the async
  // (hash-real-time / URL-real-time) check is still in flight.
  EXPECT_TRUE(ShouldAllowRequestUrl(phishing_url).ShouldAllowNavigation());
  // The sync check callback is queued by the request above; run it from a
  // posted task so that it completes asynchronously, as in production.
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));

  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(phishing_url).ShouldAllowNavigation());

  // The phishing page commits with a last-committed NavigationItem.
  navigation_manager_->AddItem(phishing_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);
  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(phishing_url);
  commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&commit_context);

  // The committed page runs `history.replaceState({}, '', '/innocent.html')`.
  // `NavigationManagerImpl::UpdateCurrentItemForReplaceState()` rewrites the
  // last-committed NavigationItem's URL in place, and the resulting
  // same-document navigation is ignored by DidFinishNavigation(), so the
  // committed redirect chain (with its pending async query for the phishing
  // URL) is preserved.
  item->SetURL(innocent_url);
  web::FakeNavigationContext replace_state_context;
  replace_state_context.SetUrl(innocent_url);
  replace_state_context.SetHasCommitted(true);
  replace_state_context.SetIsSameDocument(true);
  web_state_.OnNavigationFinished(&replace_state_context);

  // The async verdict for the phishing URL arrives: unsafe. This triggers
  // `ReloadPage()`, which issues a fresh navigation to the flagged URL.
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return navigation_manager_->LoadURLWithParamsWasCalled(); }));

  // The forced navigation targets the flagged URL, not the attacker-chosen
  // replaceState URL.
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(phishing_url, last_params->url);

  // The reload request for the flagged URL matches the stored UnsafeResource,
  // so it is cancelled and the error page (interstitial) is displayed.
  auto reload_decision =
      ShouldAllowRequestUrl(phishing_url, /*for_main_frame=*/true,
                            ui::PageTransition::PAGE_TRANSITION_RELOAD);
  EXPECT_TRUE(reload_decision.ShouldCancelNavigation());
  EXPECT_TRUE(reload_decision.ShouldDisplayError());

  // When web-layer error / back-forward repair machinery tries to reload the
  // current WebKit back-forward item (rewritten to innocent_url),
  // `ShouldAllowRequest()` must also cancel and display the error page because
  // an unsafe navigation decision is pending for the host.
  auto repair_decision =
      ShouldAllowRequestUrl(innocent_url, /*for_main_frame=*/true,
                            ui::PageTransition::PAGE_TRANSITION_RELOAD);
  EXPECT_TRUE(repair_decision.ShouldCancelNavigation());
  EXPECT_TRUE(repair_decision.ShouldDisplayError());

  // That blocked repair load commits its own error page, which rebuilds the
  // decider's committed navigation state. A further repair load must still be
  // blocked, so the block must not depend on state that this commit replaces.
  web::FakeNavigationContext error_commit_context;
  error_commit_context.SetUrl(innocent_url);
  error_commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&error_commit_context);
  auto second_repair_decision =
      ShouldAllowRequestUrl(innocent_url, /*for_main_frame=*/true,
                            ui::PageTransition::PAGE_TRANSITION_RELOAD);
  EXPECT_TRUE(second_repair_decision.ShouldCancelNavigation());
  EXPECT_TRUE(second_repair_decision.ShouldDisplayError());

  // However, an unrelated clean origin without a pending decision is not
  // blocked.
  GURL clean_url("http://safe.chromium.test/clean.html");
  auto clean_decision =
      ShouldAllowRequestUrl(clean_url, /*for_main_frame=*/true,
                            ui::PageTransition::PAGE_TRANSITION_LINK);
  EXPECT_TRUE(clean_decision.ShouldAllowNavigation());
  EXPECT_FALSE(clean_decision.ShouldDisplayError());
}

// Tests that an early navigation failure (simulating a local error) correctly
// caches the Safe Browsing state for a subsequent back/forward navigation.
TEST_P(SafeBrowsingTabHelperTest,
       UnsafeNavigationFailureFollowedByBackForward) {
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kUnsafeHost);

  // Start navigation to unsafe URL.
  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url).ShouldAllowNavigation());

  // Navigation fails pre-commit.
  web::FakeNavigationContext fail_context;
  fail_context.SetUrl(unsafe_url);
  fail_context.SetHasCommitted(false);
  web_state_.OnNavigationFinished(&fail_context);

  // Error page navigation begins (same URL).
  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url).ShouldAllowNavigation());

  // Query finishes (unsafe). It sets reload_page_on_commit_.
  RunSyncCallbacksThenAsyncCallbacks();
  base::RunLoop().RunUntilIdle();

  // The error page commits.
  navigation_manager_->AddItem(unsafe_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);

  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(unsafe_url);
  commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&commit_context);

  // Clear reload flag by checking it, because this test simulates going forward
  // right away (ignoring the programmatic reload).
  // Wait, if it reloads, FakeNavigationManager just records
  // LoadURLWithParamsWasCalled. The test can just proceed.

  // Start another navigation (to safe URL).
  GURL safe_url("http://chromium.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(safe_url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  ShouldAllowResponseUrl(safe_url);
  navigation_manager_->AddItem(safe_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* safe_item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(safe_item);

  web::FakeNavigationContext safe_context;
  safe_context.SetUrl(safe_url);
  safe_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&safe_context);

  // Go back to the unsafe URL.
  auto back_request_decision =
      ShouldAllowRequestUrl(unsafe_url, /*for_main_frame=*/true,
                            ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK);
  EXPECT_TRUE(back_request_decision.ShouldCancelNavigation());
  EXPECT_TRUE(back_request_decision.ShouldDisplayError());
}

// Tests that an early navigation failure (simulating a local error page load)
// correctly sets up a reload of the page when the async safe browsing check
// completes.
TEST_P(SafeBrowsingTabHelperTest, UnsafeNavigationFailureImmediateReload) {
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kUnsafeHost);

  // Start navigation to unsafe URL.
  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url).ShouldAllowNavigation());

  // Navigation fails pre-commit.
  web::FakeNavigationContext fail_context;
  fail_context.SetUrl(unsafe_url);
  fail_context.SetHasCommitted(false);
  web_state_.OnNavigationFinished(&fail_context);

  // Error page navigation begins (same URL).
  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url).ShouldAllowNavigation());

  // Query finishes (unsafe). Because the error page navigation is pending
  // with the same URL, it matches the query and sets reload_page_on_commit_.
  RunSyncCallbacksThenAsyncCallbacks();
  base::RunLoop().RunUntilIdle();

  // The error page commits.
  navigation_manager_->AddItem(unsafe_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);

  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(unsafe_url);
  commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&commit_context);

  // Check if ReloadPage() triggered LoadURLWithParams.
  EXPECT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(unsafe_url, last_params->url);
  EXPECT_EQ(static_cast<int>(ui::PAGE_TRANSITION_RELOAD),
            static_cast<int>(last_params->transition_type));

  // Simulate the reload intercept by Safe Browsing.
  auto reload_decision = ShouldAllowRequestUrl(unsafe_url);
  EXPECT_TRUE(reload_decision.ShouldCancelNavigation());
  EXPECT_TRUE(reload_decision.ShouldDisplayError());
}

// Tests that if an asynchronous Safe Browsing check finishes after a local
// error page has already fully committed, the page is immediately reloaded to
// show the warning.
TEST_P(SafeBrowsingTabHelperTest, UnsafeNavigationFailureLateVerdict) {
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kUnsafeHost);

  // Start navigation to unsafe URL.
  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url).ShouldAllowNavigation());

  // Navigation fails pre-commit.
  web::FakeNavigationContext fail_context;
  fail_context.SetUrl(unsafe_url);
  fail_context.SetHasCommitted(false);
  web_state_.OnNavigationFinished(&fail_context);

  // Error page navigation begins (same URL).
  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url).ShouldAllowNavigation());

  // The error page commits BEFORE the Safe Browsing query finishes.
  navigation_manager_->AddItem(unsafe_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);

  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(unsafe_url);
  commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&commit_context);

  // Ensure no reload has happened yet.
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Now the Query finishes (unsafe). Since the error page is currently visible,
  // it should trigger an immediate reload.
  RunSyncCallbacksThenAsyncCallbacks();
  base::RunLoop().RunUntilIdle();

  // Check if ReloadPage() triggered LoadURLWithParams.
  EXPECT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(unsafe_url, last_params->url);
  EXPECT_EQ(static_cast<int>(ui::PAGE_TRANSITION_RELOAD),
            static_cast<int>(last_params->transition_type));

  // Simulate the reload intercept by Safe Browsing.
  auto reload_decision = ShouldAllowRequestUrl(unsafe_url);
  EXPECT_TRUE(reload_decision.ShouldCancelNavigation());
  EXPECT_TRUE(reload_decision.ShouldDisplayError());
}

// Tests that when a navigation commits and then fails mid-stream (post-commit
// error page load, which bypasses `ShouldAllowRequest`),
// `committed_redirect_chain_` is preserved so a late async Safe Browsing
// verdict still reloads the flagged URL to display the interstitial.
TEST_P(SafeBrowsingTabHelperTest,
       PostCommitNavigationFailureLateAsyncVerdictShowsInterstitial) {
  GURL url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Start navigation to `url`; sync check passes while async check remains in
  // flight.
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));

  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(url).ShouldAllowNavigation());

  // Call #1 (`webView:didCommitNavigation:`): the initial response commits,
  // moving `to_be_committed_redirect_chain_` into `committed_redirect_chain_`.
  navigation_manager_->AddItem(url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);
  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(url);
  commit_context.SetHasCommitted(true);
  commit_context.SetError(nil);
  web_state_.OnNavigationFinished(&commit_context);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url}));

  // Call #2 (`webView:didFailNavigation:withError:` -> error page commit):
  // the error page commits without calling `ShouldAllowRequest`, reusing the
  // same navigation context/ID. Because `GetError()` is non-nil and matches the
  // committed navigation ID, `committed_redirect_chain_` is preserved.
  commit_context.SetError([NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorNetworkConnectionLost
             userInfo:nil]);
  web_state_.OnNavigationFinished(&commit_context);

  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url}));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Now the async verdict arrives (unsafe) and reloads `url`.
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return navigation_manager_->LoadURLWithParamsWasCalled(); }));

  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(url, last_params->url);
  EXPECT_EQ(static_cast<int>(ui::PAGE_TRANSITION_RELOAD),
            static_cast<int>(last_params->transition_type));

  auto reload_decision = ShouldAllowRequestUrl(
      url, /*for_main_frame=*/true, ui::PageTransition::PAGE_TRANSITION_RELOAD);
  EXPECT_TRUE(reload_decision.ShouldCancelNavigation());
  EXPECT_TRUE(reload_decision.ShouldDisplayError());
}

// Tests that when a post-commit navigation failure occurs for a page whose
// in-flight asynchronous Safe Browsing verdict is SAFE, the redirect chain is
// preserved and no reload is triggered when the safe async verdict arrives.
TEST_P(SafeBrowsingTabHelperTest,
       PostCommitNavigationFailureLateSafeAsyncVerdictDoesNotReload) {
  GURL url("http://safe.chromium.test");
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Start navigation to `url`; sync check passes while async check remains in
  // flight.
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));

  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(url).ShouldAllowNavigation());

  // Call #1 (`webView:didCommitNavigation:`): the initial response commits.
  navigation_manager_->AddItem(url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);
  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(url);
  commit_context.SetHasCommitted(true);
  commit_context.SetError(nil);
  web_state_.OnNavigationFinished(&commit_context);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url}));

  // Call #2 (`webView:didFailNavigation:withError:` -> error page commit):
  // the error page commits with a non-nil error reusing the same navigation
  // context/ID, preserving the redirect chain.
  commit_context.SetError([NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorNetworkConnectionLost
             userInfo:nil]);
  web_state_.OnNavigationFinished(&commit_context);

  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url}));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Deliver the async verdict (SAFE). Unlike unsafe verdicts, which post a task
  // to display the blocking page, a safe verdict reaches
  // `SafeBrowsingTabHelper` synchronously within `run_async_callbacks()`.
  client_.run_async_callbacks();

  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url}));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
}

// Tests that when a navigation encounters a post-commit failure while an async
// UNSAFE check is pending, and the user then navigates to a new safe URL, the
// preserved redirect chain is replaced by the new URL, and a subsequent stale
// async verdict for the original unsafe URL does not trigger a reload.
TEST_P(SafeBrowsingTabHelperTest,
       PostCommitErrorPagePreservedChainReplacedByNextNavigation) {
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Start navigation to `unsafe_url`; sync check passes while async check
  // remains in flight.
  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url).ShouldAllowNavigation());
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));

  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(unsafe_url).ShouldAllowNavigation());

  // Call #1: `unsafe_url` commits.
  navigation_manager_->AddItem(unsafe_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item1 = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item1);
  web::FakeNavigationContext commit_context1;
  commit_context1.SetUrl(unsafe_url);
  commit_context1.SetHasCommitted(true);
  commit_context1.SetError(nil);
  web_state_.OnNavigationFinished(&commit_context1);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({unsafe_url}));

  // Call #2: post-commit error page commits for `unsafe_url`, reusing the
  // initial navigation context/ID.
  commit_context1.SetError([NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorNetworkConnectionLost
             userInfo:nil]);
  web_state_.OnNavigationFinished(&commit_context1);

  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({unsafe_url}));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // User now navigates to a new safe URL.
  GURL safe_url("http://safe.chromium.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(safe_url).ShouldAllowNavigation());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(safe_url).ShouldAllowNavigation());

  navigation_manager_->AddItem(safe_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item2 = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item2);
  web::FakeNavigationContext commit_context2;
  commit_context2.SetUrl(safe_url);
  commit_context2.SetHasCommitted(true);
  commit_context2.SetError(nil);
  web_state_.OnNavigationFinished(&commit_context2);

  // The redirect chain is now replaced by `{safe_url}`.
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({safe_url}));

  // Deliver the stale async callbacks (containing the unsafe verdict for
  // `unsafe_url`).
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(unsafe_url));

  // No reload should have occurred because `unsafe_url` is no longer in the
  // committed redirect chain.
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
}

// Tests that when a navigation to an async-unsafe URL commits, executes a
// same-document `history.replaceState` to rewrite the URL to an innocent URL,
// and subsequently suffers a post-commit navigation failure, the late async
// UNSAFE verdict reloads the original flagged URL (not the rewritten URL) with
// a `PAGE_TRANSITION_RELOAD` transition and displays the interstitial.
TEST_P(SafeBrowsingTabHelperTest,
       PostCommitNavigationFailureAfterReplaceStateReloadsFlaggedUrl) {
  GURL flagged_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                   "/phishing.html");
  GURL innocent_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/innocent.html");
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Start navigation to `flagged_url`; sync check passes while async check
  // remains in flight.
  EXPECT_TRUE(ShouldAllowRequestUrl(flagged_url).ShouldAllowNavigation());
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));

  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(flagged_url).ShouldAllowNavigation());

  // Call #1: `flagged_url` commits.
  navigation_manager_->AddItem(flagged_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);
  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(flagged_url);
  commit_context.SetHasCommitted(true);
  commit_context.SetError(nil);
  web_state_.OnNavigationFinished(&commit_context);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({flagged_url}));

  // Simulate `history.replaceState({}, '', '/innocent.html')`.
  item->SetURL(innocent_url);
  web::FakeNavigationContext replace_state_context;
  replace_state_context.SetUrl(innocent_url);
  replace_state_context.SetHasCommitted(true);
  replace_state_context.SetIsSameDocument(true);
  web_state_.OnNavigationFinished(&replace_state_context);

  // Call #2: post-commit error page commits (non-same-document, with error),
  // reusing the initial navigation context/ID.
  commit_context.SetError([NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorNetworkConnectionLost
             userInfo:nil]);
  web_state_.OnNavigationFinished(&commit_context);

  // The chain is preserved as `{flagged_url}`.
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({flagged_url}));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Deliver the async verdict (UNSAFE for `flagged_url`).
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return navigation_manager_->LoadURLWithParamsWasCalled(); }));

  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(flagged_url, last_params->url);
  EXPECT_EQ(static_cast<int>(ui::PAGE_TRANSITION_RELOAD),
            static_cast<int>(last_params->transition_type));

  auto reload_decision =
      ShouldAllowRequestUrl(flagged_url, /*for_main_frame=*/true,
                            ui::PageTransition::PAGE_TRANSITION_RELOAD);
  EXPECT_TRUE(reload_decision.ShouldCancelNavigation());
  EXPECT_TRUE(reload_decision.ShouldDisplayError());
}

// Tests that navigating to and committing an unchecked URL (such as
// `about:blank`, which bypasses URL checks and has `GetError() == nil`) clears
// `committed_redirect_chain_` so a late async verdict for the previous page is
// treated as stale and does not reload over `about:blank`.
TEST_P(SafeBrowsingTabHelperTest,
       UncheckedUrlNavigationClearsCommittedRedirectChain) {
  GURL url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Start and commit a navigation to `url` while its async check is in flight.
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));

  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(url).ShouldAllowNavigation());

  navigation_manager_->AddItem(url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);
  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(url);
  commit_context.SetHasCommitted(true);
  commit_context.SetError(nil);
  web_state_.OnNavigationFinished(&commit_context);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url}));

  // Navigate to and commit an unchecked URL (`about:blank`).
  GURL about_blank("about:blank");
  EXPECT_TRUE(ShouldAllowRequestUrl(about_blank).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowResponseUrl(about_blank).ShouldAllowNavigation());
  navigation_manager_->AddItem(about_blank, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* about_item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(about_item);
  web::FakeNavigationContext about_context;
  about_context.SetUrl(about_blank);
  about_context.SetHasCommitted(true);
  about_context.SetError(nil);
  web_state_.OnNavigationFinished(&about_context);

  EXPECT_TRUE(tab_helper->GetRedirectChain().empty());

  // Trigger the late async verdict for the previous page; it should be ignored
  // as stale and must not trigger a reload.
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url));

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
}

// Tests that when a new navigation to an unchecked URL (such as `about:blank`)
// fails and commits an error page, its different navigation ID causes
// `committed_redirect_chain_` to be cleared (rather than preserved), ensuring a
// late async verdict for the prior page is ignored and does not reload.
TEST_P(SafeBrowsingTabHelperTest,
       UncheckedUrlErrorPageClearsCommittedRedirectChain) {
  GURL url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Start and commit a navigation to `url` while its async check is in flight.
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));

  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(url).ShouldAllowNavigation());

  navigation_manager_->AddItem(url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);
  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(url);
  commit_context.SetHasCommitted(true);
  commit_context.SetError(nil);
  web_state_.OnNavigationFinished(&commit_context);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url}));

  // Simulate a new navigation to an unchecked URL (`about:blank`) that fails
  // and commits an error page. Because this is a new navigation with a
  // different navigation ID, `committed_redirect_chain_` is cleared.
  GURL about_blank("about:blank");
  navigation_manager_->AddItem(about_blank, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* about_item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(about_item);
  web::FakeNavigationContext error_context;
  error_context.SetUrl(about_blank);
  error_context.SetHasCommitted(true);
  error_context.SetError([NSError errorWithDomain:NSURLErrorDomain
                                             code:NSURLErrorCannotFindHost
                                         userInfo:nil]);
  web_state_.OnNavigationFinished(&error_context);

  EXPECT_TRUE(tab_helper->GetRedirectChain().empty());

  // Trigger the late async verdict for the previous page; it should be ignored
  // as stale and must not trigger a reload.
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url));

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
}

// Tests that when a new checked navigation fails provisionally and commits an
// error page, its different navigation ID causes its pending query to replace
// the previously committed redirect chain (rather than preserving it), so a
// late async verdict for the prior page is ignored and does not reload.
TEST_P(SafeBrowsingTabHelperTest,
       ProvisionalFailureOfCheckedUrlReplacesCommittedRedirectChain) {
  GURL url_a("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL url_b("http://chromium-b.test");
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Start and commit a navigation to `url_a` while its async check is in
  // flight.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));

  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(url_a).ShouldAllowNavigation());

  navigation_manager_->AddItem(url_a, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_a = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_a);
  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  context_a.SetHasCommitted(true);
  context_a.SetError(nil);
  web_state_.OnNavigationFinished(&context_a);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_a}));

  // Start a checked navigation to `url_b`, which populates
  // `pending_main_frame_query_`, then fail it before `ShouldAllowResponse()`
  // and commit its error page with a new navigation context/ID.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_b).ShouldAllowNavigation());

  navigation_manager_->AddItem(url_b, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_b = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_b);
  web::FakeNavigationContext context_b;
  context_b.SetUrl(url_b);
  context_b.SetHasCommitted(true);
  context_b.SetError([NSError errorWithDomain:NSURLErrorDomain
                                         code:NSURLErrorCannotFindHost
                                     userInfo:nil]);
  ASSERT_NE(context_a.GetNavigationId(), context_b.GetNavigationId());
  web_state_.OnNavigationFinished(&context_b);

  // `url_b`'s pending query replaces `url_a`'s committed chain.
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_b}));

  // The late async verdict for `url_a` is stale and must not trigger a reload.
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_a));

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
}

// Tests that when an async unsafe verdict arrives for a page that already
// performed `history.replaceState` before another navigation committed, the
// stale verdict is recorded so that a subsequent back navigation to the
// replaced URL is blocked.
TEST_P(SafeBrowsingTabHelperTest,
       StaleAsyncUnsafeVerdictBlocksBackNavigationAfterReplaceState) {
  GURL flagged_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                   "/phishing.html");
  GURL innocent_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/innocent.html");
  GURL url_b("http://chromium-b.test");
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Start and commit `flagged_url` while its async check is in flight.
  EXPECT_TRUE(ShouldAllowRequestUrl(flagged_url).ShouldAllowNavigation());
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));

  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(flagged_url).ShouldAllowNavigation());

  navigation_manager_->AddItem(flagged_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_a = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_a);
  web::FakeNavigationContext context_a;
  context_a.SetUrl(flagged_url);
  context_a.SetHasCommitted(true);
  context_a.SetError(nil);
  web_state_.OnNavigationFinished(&context_a);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({flagged_url}));

  // Simulate `history.replaceState` to `innocent_url`.
  item_a->SetURL(innocent_url);
  web::FakeNavigationContext replace_state_context;
  replace_state_context.SetUrl(innocent_url);
  replace_state_context.SetHasCommitted(true);
  replace_state_context.SetIsSameDocument(true);
  web_state_.OnNavigationFinished(&replace_state_context);

  // Start a checked navigation to `url_b`, fail it provisionally before
  // `ShouldAllowResponse()`, and commit its error page with `context_b`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_b).ShouldAllowNavigation());

  navigation_manager_->AddItem(url_b, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_b = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_b);
  web::FakeNavigationContext context_b;
  context_b.SetUrl(url_b);
  context_b.SetHasCommitted(true);
  context_b.SetError([NSError errorWithDomain:NSURLErrorDomain
                                         code:NSURLErrorCannotFindHost
                                     userInfo:nil]);
  ASSERT_NE(context_a.GetNavigationId(), context_b.GetNavigationId());
  web_state_.OnNavigationFinished(&context_b);

  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_b}));

  // Deliver late async verdict for `flagged_url`. It must not reload `url_b`.
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(flagged_url));

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Simulate a back navigation to `innocent_url`. The recorded unsafe decision
  // must block it.
  auto back_decision =
      ShouldAllowRequestUrl(innocent_url, /*for_main_frame=*/true,
                            ui::PageTransition::PAGE_TRANSITION_FORWARD_BACK);
  EXPECT_TRUE(back_decision.ShouldCancelNavigation());
  EXPECT_TRUE(back_decision.ShouldDisplayError());
}

// Tests that when a navigation has reached `ShouldAllowResponse()` and
// populated `to_be_committed_redirect_chain_`, an interim navigation starting
// and populating `pending_main_frame_query_` does not supersede the committed
// redirect chain when the first navigation commits.
TEST_P(SafeBrowsingTabHelperTest,
       ToBeCommittedRedirectChainPreferredOverPendingMainFrameQuery) {
  GURL url_a("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL url_b("http://chromium-b.test");
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  // Start `url_a`, let sync check pass, and call
  // `ShouldAllowResponseUrl(url_a)` so `to_be_committed_redirect_chain_` holds
  // `{url_a}` while its async check remains in flight.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));

  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(url_a).ShouldAllowNavigation());

  // Before `url_a` commits, `url_b` starts and populates
  // `pending_main_frame_query_`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_b).ShouldAllowNavigation());

  // Commit `url_a`.
  navigation_manager_->AddItem(url_a, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_a = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_a);
  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  context_a.SetHasCommitted(true);
  context_a.SetError(nil);
  web_state_.OnNavigationFinished(&context_a);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_a}));

  // Run async check which determines `url_a` is unsafe. It should reload
  // `url_a`.
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return navigation_manager_->LoadURLWithParamsWasCalled(); }));
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(url_a, last_params->url);
  EXPECT_EQ(static_cast<int>(ui::PAGE_TRANSITION_RELOAD),
            static_cast<int>(last_params->transition_type));
}

// Tests that a navigation whose response was allowed but which never commits
// does not leave state behind that corrupts a later navigation which fails
// before its own response. Navigation A is abandoned post-response (a
// download, a 204/205, a stopped load, or preemption), then navigation B
// starts and fails before `ShouldAllowResponse()`, committing an error page.
// Because `ShouldAllowRequest()` for B does not discard
// `to_be_committed_redirect_chain_`, A's late unsafe async verdict flags
// `reload_on_commit` on A's to-be-committed query. When B's error page
// commits, it must commit B's pending query and discard A's stale
// to-be-committed chain rather than adopting A's chain and triggering a
// reload. Intentionally omits `OnNavigationStarted()` to cover the
// unknown-owner fallback path (complementing the known-owner
// `SafeBrowsingTabHelperStaleReloadTest` error-page tests).
TEST_P(SafeBrowsingTabHelperTest,
       AllowedResponseNeverCommitsThenNextNavigationFailsPreResponse) {
  GURL url_a("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL url_b("http://chromium-b.test");

  // Navigation A: request and response both allowed, which moves the query
  // into `to_be_committed_redirect_chain_`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());

  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrl(url_a).ShouldAllowNavigation());

  // Navigation A is abandoned before committing. No non-committed finish fires,
  // so `to_be_committed_redirect_chain_` still holds A.

  // Navigation B starts, populating `pending_main_frame_query_`.
  // `ShouldAllowRequest()` does not discard `to_be_committed_redirect_chain_`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_b).ShouldAllowNavigation());

  // Navigation A's async unsafe verdict completes while A is still in
  // `to_be_committed_redirect_chain_`, setting `reload_on_commit` on A's query.
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_a));

  // Navigation B fails before its response (e.g. the host cannot be found),
  // committing an error page without `ShouldAllowResponse()` ever running.
  navigation_manager_->AddItem(url_b, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_b = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_b);

  web::FakeNavigationContext error_context;
  error_context.SetUrl(url_b);
  error_context.SetHasCommitted(true);
  error_context.SetError([NSError errorWithDomain:NSURLErrorDomain
                                             code:NSURLErrorCannotFindHost
                                         userInfo:nil]);
  web_state_.OnNavigationFinished(&error_context);

  // Navigation B's commit must adopt B's pending query and discard A's stale
  // to-be-committed chain rather than adopting A's chain or triggering a
  // reload.
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_b}));
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_a));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
}

// Tests that a superseded navigation's pending redirect chain is not spliced
// into an error page committed by a subsequent navigation that fails before its
// response. Navigation A redirects (A1 -> A2), leaving A1 in the pending
// redirect chain and A2 as the pending query. Navigation B starts before A's
// response, superseding A2, but without a redirect notification. If B then
// fails pre-response and commits an error page, A1 must not be spliced into the
// error page's committed redirect chain.
TEST_P(SafeBrowsingTabHelperTest,
       SupersededRedirectChainNotSplicedWhenNextNavigationFailsPreResponse) {
  GURL url_a1("http://chromium-a1.test");
  GURL url_a2("http://chromium-a2.test");
  GURL url_b("http://chromium-b.test");

  // Navigation A starts with `url_a1`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a1).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  client_.run_async_callbacks();

  // Navigation A redirects to `url_a2`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a2).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  SimulateMainFrameRedirect();

  // Navigation B starts without a redirect notification, superseding A.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_b).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  client_.run_async_callbacks();

  // Navigation B fails before response and commits an error page.
  web::FakeNavigationContext error_context;
  error_context.SetUrl(url_b);
  error_context.SetHasCommitted(true);
  error_context.SetError([NSError errorWithDomain:NSURLErrorDomain
                                             code:NSURLErrorCannotFindHost
                                         userInfo:nil]);
  web_state_.OnNavigationFinished(&error_context);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_b}));
}

// Tests that a post-commit error page matching the committed navigation ID
// preserves the committed redirect chain even if an uncommitted navigation
// started and populated `pending_main_frame_query_` in the interim.
TEST_P(SafeBrowsingTabHelperTest,
       PostCommitErrorPageIgnoresInterimUncommittedNavigation) {
  GURL url_a("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL url_b("http://chromium-b.test");

  // Navigation A starts and response is allowed before async check completes.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(url_a).ShouldAllowNavigation());

  // Navigation A commits.
  navigation_manager_->AddItem(url_a, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_a = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_a);

  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  context_a.SetHasCommitted(true);
  context_a.SetError(nil);
  web_state_.OnNavigationFinished(&context_a);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_a}));

  // Interim navigation B starts and populates `pending_main_frame_query_`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_b).ShouldAllowNavigation());

  // Navigation A subsequently commits an error page (reusing `context_a`).
  context_a.SetError([NSError errorWithDomain:NSURLErrorDomain
                                         code:NSURLErrorTimedOut
                                     userInfo:nil]);
  web_state_.OnNavigationFinished(&context_a);

  // The committed redirect chain for A must be preserved and not overwritten
  // by interim query state for B.
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_a}));

  // Run async check which determines `url_a` is unsafe.
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return navigation_manager_->LoadURLWithParamsWasCalled(); }));
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(url_a, last_params->url);
}

// Tests that committing an unchecked URL (e.g. `about:blank`) without
// `ShouldAllowResponse()` clears uncommitted query state in
// `SetCommittedRedirectChain()` so late async verdicts for an abandoned
// navigation do not trigger reloads.
TEST_P(SafeBrowsingTabHelperTest,
       UncheckedUrlNavigationClearsUncommittedRedirectChain) {
  GURL url_a("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL about_blank("about:blank");

  // Navigation A starts and gets allowed through response, populating
  // `to_be_committed_redirect_chain_` and `to_be_committed_navigation_id_`,
  // but does not commit.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  web_state_.OnNavigationStarted(&context_a);
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrl(url_a).ShouldAllowNavigation());

  // Navigation B to an unchecked URL starts and commits without calling
  // `ShouldAllowResponse()`, exercising `SetCommittedRedirectChain()`'s clear
  // path directly.
  EXPECT_TRUE(ShouldAllowRequestUrl(about_blank).ShouldAllowNavigation());
  web::FakeNavigationContext about_context;
  about_context.SetUrl(about_blank);
  web_state_.OnNavigationStarted(&about_context);

  navigation_manager_->AddItem(about_blank, ui::PAGE_TRANSITION_TYPED);
  web::NavigationItem* about_item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(about_item);

  about_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&about_context);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_TRUE(tab_helper->GetRedirectChain().empty());
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_a));

  // A late async verdict for uncommitted navigation A arrives.
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_a));

  // The uncommitted chain was discarded when navigation B committed, so no
  // reload should be triggered.
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
}

// Tests that a late async unsafe verdict for a navigation whose response was
// allowed but never committed (e.g. a download or HTTP 204 No Content) does
// not trigger a reload once a later navigation's response replaces the
// to-be-committed redirect chain and commits.
TEST_P(SafeBrowsingTabHelperTest,
       LateVerdictForUncommittedNavigationDoesNotReloadNextCommit) {
  GURL url_a("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL safe_url("http://chromium-safe.test");

  // Navigation A starts and response is allowed.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(url_a).ShouldAllowNavigation());

  // Navigation finishes without committing (e.g. aborted or download).
  web::FakeNavigationContext aborted_context;
  aborted_context.SetUrl(url_a);
  aborted_context.SetHasCommitted(false);
  aborted_context.SetIsSameDocument(false);
  web_state_.OnNavigationFinished(&aborted_context);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_a));

  // A late async verdict for the aborted navigation arrives.
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_a));

  // Subsequent safe Navigation B starts and commits.
  EXPECT_TRUE(ShouldAllowRequestUrl(safe_url).ShouldAllowNavigation());
  RunSyncCallbacksThenAsyncCallbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(safe_url).ShouldAllowNavigation());

  navigation_manager_->AddItem(safe_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_safe = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_safe);

  web::FakeNavigationContext safe_context;
  safe_context.SetUrl(safe_url);
  safe_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&safe_context);

  // Navigation A's late unsafe verdict must not reload navigation B's page.
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({safe_url}));
}

// Tests that when an earlier redirect hop receives an async unsafe verdict
// after the redirected response is allowed but before commit, committing
// reloads the flagged hop (not the committed URL) and clears tracked query
// state for the reload.
TEST_P(SafeBrowsingTabHelperTest,
       UnsafeRedirectChainReloadOnCommitClearsTrackedQueries) {
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL final_safe_url("http://chromium-safe.test");

  // Initial request to `unsafe_url`, keeping its async check pending until
  // after the redirected response is allowed.
  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url).ShouldAllowNavigation());

  // Request and server redirect to `final_safe_url`.
  EXPECT_TRUE(ShouldAllowRequestUrl(final_safe_url).ShouldAllowNavigation());
  SimulateMainFrameRedirect();

  // Complete sync checks for both hops so the response is allowed while
  // keeping async checks pending.
  ASSERT_EQ(client_.sync_completion_callbacks_.size(), 2u);
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    client_.run_sync_callbacks();
  } else {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindLambdaForTesting([&] { client_.run_sync_callbacks(); }));
  }

  // Response for `final_safe_url` is allowed, moving the redirect chain into
  // `to_be_committed_redirect_chain_`.
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, final_safe_url)
                  .ShouldAllowNavigation());

  // Run async checks while the chain is in `to_be_committed_redirect_chain_`.
  // `unsafe_url` is flagged as unsafe and marked `reload_on_commit`, while
  // `final_safe_url` is safe.
  ASSERT_EQ(client_.async_completion_callbacks_.size(), 2u);
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(unsafe_url));

  // Commit `final_safe_url`.
  navigation_manager_->AddItem(final_safe_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);

  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(final_safe_url);
  commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&commit_context);

  // `ReloadPage()` reloads `unsafe_url` (not `final_safe_url`) and clears
  // tracked query state.
  EXPECT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(unsafe_url, last_params->url);
  EXPECT_NE(final_safe_url, last_params->url);
  EXPECT_EQ(static_cast<int>(ui::PAGE_TRANSITION_RELOAD),
            static_cast<int>(last_params->transition_type));

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_TRUE(tab_helper->GetRedirectChain().empty());
  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
}

// Tests that when multiple hops in a to-be-committed redirect chain receive
// async unsafe verdicts before commit, committing reloads the flagged hop
// matching the single stored `UnsafeResource` in
// `SafeBrowsingUnsafeResourceContainer`.
TEST_P(SafeBrowsingTabHelperTest,
       MultipleFlaggedHopsInRedirectChainReloadStoredResourceHopOnCommit) {
  GURL unsafe_url_1("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/hop1.html");
  GURL unsafe_url_2("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/hop2.html");
  GURL final_safe_url("http://chromium-safe.test");

  // Start `unsafe_url_1` -> `unsafe_url_2` -> `final_safe_url`.
  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url_1).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url_2).ShouldAllowNavigation());
  SimulateMainFrameRedirect();
  EXPECT_TRUE(ShouldAllowRequestUrl(final_safe_url).ShouldAllowNavigation());
  SimulateMainFrameRedirect();

  // Complete sync checks so the response is allowed and the chain moves into
  // `to_be_committed_redirect_chain_`.
  ASSERT_EQ(client_.sync_completion_callbacks_.size(), 3u);
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    client_.run_sync_callbacks();
  } else {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindLambdaForTesting([&] { client_.run_sync_callbacks(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, final_safe_url)
                  .ShouldAllowNavigation());

  ASSERT_EQ(client_.async_completion_callbacks_.size(), 3u);
  base::OnceClosure async_1 = std::move(client_.async_completion_callbacks_[0]);
  base::OnceClosure async_2 = std::move(client_.async_completion_callbacks_[1]);
  base::OnceClosure async_3 = std::move(client_.async_completion_callbacks_[2]);
  client_.async_completion_callbacks_.clear();

  // Deliver `unsafe_url_1`'s async verdict first, then `unsafe_url_2`'s
  // verdict strictly afterwards while both remain in
  // `to_be_committed_redirect_chain_`, overwriting the single-slot container.
  bool first_verdict_processed = false;
  client_.set_on_main_frame_cancellation_decided_callback(
      base::BindLambdaForTesting([&] { first_verdict_processed = true; }));
  std::move(async_1).Run();
  ASSERT_TRUE(base::test::RunUntil([&] { return first_verdict_processed; }));

  bool second_verdict_processed = false;
  client_.set_on_main_frame_cancellation_decided_callback(
      base::BindLambdaForTesting([&] { second_verdict_processed = true; }));
  std::move(async_2).Run();
  ASSERT_TRUE(base::test::RunUntil([&] { return second_verdict_processed; }));

  std::move(async_3).Run();

  SafeBrowsingUnsafeResourceContainer* container =
      SafeBrowsingUnsafeResourceContainer::FromWebState(&web_state_);
  ASSERT_TRUE(container);
  ASSERT_TRUE(container->GetMainFrameUnsafeResource());
  EXPECT_EQ(unsafe_url_2, container->GetMainFrameUnsafeResource()->url);

  // Commit `final_safe_url`.
  navigation_manager_->AddItem(final_safe_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);

  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(final_safe_url);
  commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&commit_context);

  // Committing reloads `unsafe_url_2`, matching the stored resource in
  // `SafeBrowsingUnsafeResourceContainer`.
  EXPECT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(unsafe_url_2, last_params->url);
  EXPECT_EQ(static_cast<int>(ui::PAGE_TRANSITION_RELOAD),
            static_cast<int>(last_params->transition_type));
}

// Tests that when multiple hops in a to-be-committed redirect chain receive
// async unsafe verdicts out of order (the earlier hop's verdict arrives last),
// committing reloads the earlier hop matching the stored `UnsafeResource`.
TEST_P(
    SafeBrowsingTabHelperTest,
    MultipleFlaggedHopsInRedirectChainReloadStoredResourceHopOutOfOrderVerdicts) {
  GURL unsafe_url_1("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/hop1.html");
  GURL unsafe_url_2("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/hop2.html");
  GURL final_safe_url("http://chromium-safe.test");

  // Start `unsafe_url_1` -> `unsafe_url_2` -> `final_safe_url`.
  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url_1).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url_2).ShouldAllowNavigation());
  SimulateMainFrameRedirect();
  EXPECT_TRUE(ShouldAllowRequestUrl(final_safe_url).ShouldAllowNavigation());
  SimulateMainFrameRedirect();

  // Complete sync checks so the response is allowed and the chain moves into
  // `to_be_committed_redirect_chain_`.
  ASSERT_EQ(client_.sync_completion_callbacks_.size(), 3u);
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    client_.run_sync_callbacks();
  } else {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindLambdaForTesting([&] { client_.run_sync_callbacks(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, final_safe_url)
                  .ShouldAllowNavigation());

  ASSERT_EQ(client_.async_completion_callbacks_.size(), 3u);
  base::OnceClosure async_1 = std::move(client_.async_completion_callbacks_[0]);
  base::OnceClosure async_2 = std::move(client_.async_completion_callbacks_[1]);
  base::OnceClosure async_3 = std::move(client_.async_completion_callbacks_[2]);
  client_.async_completion_callbacks_.clear();

  // Deliver `unsafe_url_2`'s async verdict first, then `unsafe_url_1`'s
  // verdict strictly afterwards so `unsafe_url_1` occupies the single-slot
  // container.
  bool first_verdict_processed = false;
  client_.set_on_main_frame_cancellation_decided_callback(
      base::BindLambdaForTesting([&] { first_verdict_processed = true; }));
  std::move(async_2).Run();
  ASSERT_TRUE(base::test::RunUntil([&] { return first_verdict_processed; }));

  bool second_verdict_processed = false;
  client_.set_on_main_frame_cancellation_decided_callback(
      base::BindLambdaForTesting([&] { second_verdict_processed = true; }));
  std::move(async_1).Run();
  ASSERT_TRUE(base::test::RunUntil([&] { return second_verdict_processed; }));

  std::move(async_3).Run();

  SafeBrowsingUnsafeResourceContainer* container =
      SafeBrowsingUnsafeResourceContainer::FromWebState(&web_state_);
  ASSERT_TRUE(container);
  ASSERT_TRUE(container->GetMainFrameUnsafeResource());
  EXPECT_EQ(unsafe_url_1, container->GetMainFrameUnsafeResource()->url);

  // Commit `final_safe_url`.
  navigation_manager_->AddItem(final_safe_url, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);

  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(final_safe_url);
  commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&commit_context);

  // Committing reloads `unsafe_url_1`, matching the stored resource in
  // `SafeBrowsingUnsafeResourceContainer`.
  EXPECT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(unsafe_url_1, last_params->url);
  EXPECT_EQ(static_cast<int>(ui::PAGE_TRANSITION_RELOAD),
            static_cast<int>(last_params->transition_type));
}

// Tests that an abandoned navigation finishing does not clear pending main
// frame state for a newer navigation.
TEST_P(SafeBrowsingTabHelperTest,
       AbandonedNavigationFinishDoesNotClearNewerPendingQuery) {
  GURL url_a("http://chromium-a.test");
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());

  GURL url_c("http://" + FakeSafeBrowsingService::kUnsafeHost);
  EXPECT_TRUE(ShouldAllowRequestUrl(url_c).ShouldAllowNavigation());

  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  context_a.SetHasCommitted(false);
  context_a.SetIsSameDocument(false);
  web_state_.OnNavigationFinished(&context_a);

  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url_c);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());

  NSError* decision_error = response_decision.GetDisplayError();
  EXPECT_NSEQ(decision_error.domain, kSafeBrowsingErrorDomain);
  EXPECT_EQ(static_cast<SafeBrowsingErrorCode>(decision_error.code),
            SafeBrowsingErrorCode::kUnsafeResource);
}

// Tests that a post-commit error page does not clear pending main frame state
// for a newer navigation.
TEST_P(SafeBrowsingTabHelperTest,
       PostCommitErrorPageDoesNotClearNewerPendingQuery) {
  GURL url_a("http://chromium-a.test");
  GURL url_c("http://" + FakeSafeBrowsingService::kUnsafeHost);

  // Navigation A starts and response is allowed before async check completes.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(url_a).ShouldAllowNavigation());

  // Navigation A commits.
  navigation_manager_->AddItem(url_a, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_a = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_a);

  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  context_a.SetHasCommitted(true);
  context_a.SetError(nil);
  web_state_.OnNavigationFinished(&context_a);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_a}));

  // Request sync-UNSAFE URL C.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_c).ShouldAllowNavigation());

  // Navigation A subsequently commits an error page (reusing `context_a`).
  context_a.SetError([NSError errorWithDomain:NSURLErrorDomain
                                         code:NSURLErrorTimedOut
                                     userInfo:nil]);
  web_state_.OnNavigationFinished(&context_a);

  // The committed redirect chain for A must be preserved.
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_a}));

  RunSyncCallbacksThenAsyncCallbacks();

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url_c);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());

  NSError* decision_error = response_decision.GetDisplayError();
  EXPECT_NSEQ(decision_error.domain, kSafeBrowsingErrorDomain);
  EXPECT_EQ(static_cast<SafeBrowsingErrorCode>(decision_error.code),
            SafeBrowsingErrorCode::kUnsafeResource);
}

// Tests that `HasPendingMainFrameChecks()` tracks both sync and async checks
// across pending, to-be-committed, and committed main-frame states.
TEST_P(SafeBrowsingTabHelperTest, HasPendingMainFrameChecksWithAsyncChecks) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());

  GURL url("http://chromium.test/page.html");
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());

  // Completing only the sync check leaves the async check pending across
  // response and commit.
  client_.run_sync_callbacks();
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());

  EXPECT_TRUE(ShouldAllowResponseUrl(url).ShouldAllowNavigation());
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());

  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(url);
  commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&commit_context);
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());

  // Completing the async check clears the pending check state.
  client_.run_async_callbacks();
  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
}

// Tests that `HasPendingMainFrameChecks()` returns `false` once the sync check
// completes when async checks are disabled.
TEST_P(SafeBrowsingTabHelperTest,
       HasPendingMainFrameChecksWhenAsyncChecksDisabled) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  client_.set_should_force_sync_real_time_url_checks(true);

  GURL url("http://chromium.test/sync_only.html");
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());

  // With async checks disabled, `FakeSafeBrowsingService::CreateUrlChecker`
  // posts completion on the current task runner.
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !tab_helper->HasPendingMainFrameChecks(); }));
}

// Tests that `IsUrlInCurrentOrPendingNavigation()` matches URLs (including
// redirects and URLs with fragments) across pending, to-be-committed, and
// committed states, and stops matching superseded or interrupted navigations.
TEST_P(SafeBrowsingTabHelperTest,
       IsUrlInCurrentOrPendingNavigationLifecycleAndRedirects) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL url1("http://chromium1.test/start.html");
  GURL url2("http://chromium2.test/final.html");
  GURL url2_with_ref("http://chromium2.test/final.html#section");
  GURL unrelated_url("http://other.test/");

  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url1));

  // Start `url1` and redirect to `url2`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url1).ShouldAllowNavigation());
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url1));
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(unrelated_url));

  EXPECT_TRUE(ShouldAllowRequestUrl(url2).ShouldAllowNavigation());
  // Even before `DidRedirectNavigation()`, `url1` is tracked as the candidate
  // redirect source.
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url1));
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url2));
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url2_with_ref));

  SimulateMainFrameRedirect();
  client_.run_sync_callbacks();
  client_.run_async_callbacks();

  EXPECT_TRUE(ShouldAllowResponseUrl(url2).ShouldAllowNavigation());
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url1));
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url2));

  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(url2);
  commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&commit_context);
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url1));
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url2));

  // Start an interrupted request (`interrupted_url`), then supersede it without
  // redirecting by navigating to and committing `url3`.
  GURL interrupted_url("http://interrupted.test/");
  GURL url3("http://chromium3.test/");
  EXPECT_TRUE(ShouldAllowRequestUrl(interrupted_url).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowRequestUrl(url3).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(url3).ShouldAllowNavigation());

  web::FakeNavigationContext url3_commit_context;
  url3_commit_context.SetUrl(url3);
  url3_commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&url3_commit_context);

  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url1));
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url2));
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(interrupted_url));
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url3));
}

// Tests that a redirect chain cancelled by a Safe Browsing blocking decision is
// excluded from both `HasPendingMainFrameChecks()` and
// `IsUrlInCurrentOrPendingNavigation()`.
TEST_P(SafeBrowsingTabHelperTest,
       CancelledNavigationExcludedFromPendingChecksAndCurrentNavigation) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL safe_redirect_source("http://chromium1.test/redirect.html");
  GURL unsafe_target("http://" + FakeSafeBrowsingService::kUnsafeHost);

  EXPECT_TRUE(
      ShouldAllowRequestUrl(safe_redirect_source).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_target).ShouldAllowNavigation());
  SimulateMainFrameRedirect();

  // Complete sync checks so `unsafe_target` receives a cancel decision while
  // async callbacks are still unrun.
  client_.run_sync_callbacks();

  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_FALSE(
      tab_helper->IsUrlInCurrentOrPendingNavigation(safe_redirect_source));
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(unsafe_target));
}

// Tests that when an unsafe redirect source redirects to a safe target and the
// blocking sync decision arrives before `ShouldAllowResponse()` cancels the
// navigation, `safe_target` is cleared rather than left pending or promoted on
// error-page commit.
TEST_P(SafeBrowsingTabHelperTest,
       UnsafeRedirectSourceToSafeTargetCancelledBeforeResponse) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL unsafe_source("http://" + FakeSafeBrowsingService::kUnsafeHost);
  GURL safe_target("http://chromium.test/safe_target.html");

  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_source).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowRequestUrl(safe_target).ShouldAllowNavigation());
  SimulateMainFrameRedirect();
  client_.run_sync_callbacks();

  EXPECT_TRUE(ShouldAllowResponseUrl(safe_target).ShouldCancelNavigation());
  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(unsafe_source));
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(safe_target));

  // Committing the Safe Browsing error page must not promote `safe_target` into
  // the committed redirect chain.
  web::FakeNavigationContext error_commit_context;
  error_commit_context.SetUrl(unsafe_source);
  error_commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&error_commit_context);
  EXPECT_TRUE(tab_helper->GetRedirectChain().empty());
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(safe_target));
}

// Tests that when an unsafe redirect source redirects to a safe target and
// `ShouldAllowResponse()` is cancelled asynchronously once the blocking sync
// decision arrives, `safe_target` is cleared rather than left pending or
// promoted on error-page commit.
TEST_P(SafeBrowsingTabHelperTest,
       UnsafeRedirectSourceToSafeTargetCancelledAfterResponse) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL unsafe_source("http://" + FakeSafeBrowsingService::kUnsafeHost);
  GURL safe_target("http://chromium.test/safe_target.html");

  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_source).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowRequestUrl(safe_target).ShouldAllowNavigation());
  SimulateMainFrameRedirect();

  NSURLResponse* response =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(safe_target)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      decision_future;
  web_state_.ShouldAllowResponse(
      response,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      decision_future.GetCallback());
  EXPECT_FALSE(decision_future.IsReady());

  client_.run_sync_callbacks();
  EXPECT_TRUE(decision_future.Get().ShouldCancelNavigation());
  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(unsafe_source));
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(safe_target));

  // Committing the Safe Browsing error page must not promote `safe_target` into
  // the committed redirect chain.
  web::FakeNavigationContext error_commit_context;
  error_commit_context.SetUrl(unsafe_source);
  error_commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&error_commit_context);
  EXPECT_TRUE(tab_helper->GetRedirectChain().empty());
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(safe_target));
}

// Tests that `HasPendingMainFrameChecks()` clears properly when a redirect
// source completes its sync and async checks while temporarily held in
// `previous_main_frame_query_` (after `ShouldAllowRequest()` for the redirect
// target, before `DidRedirectNavigation()`).
TEST_P(SafeBrowsingTabHelperTest,
       RedirectCheckCompletedBeforeDidRedirectNavigation) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL redirect_source("http://chromium1.test/redirect_source.html");
  GURL redirect_target("http://chromium2.test/redirect_target.html");

  EXPECT_TRUE(ShouldAllowRequestUrl(redirect_source).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowRequestUrl(redirect_target).ShouldAllowNavigation());

  // Complete all currently queued callbacks before `DidRedirectNavigation()`
  // moves `redirect_source` into `pending_main_frame_redirect_chain_`.
  client_.run_sync_callbacks();
  client_.run_async_callbacks();

  SimulateMainFrameRedirect();
  EXPECT_TRUE(ShouldAllowResponseUrl(redirect_target).ShouldAllowNavigation());

  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(redirect_target);
  commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&commit_context);

  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(redirect_source));
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(redirect_target));
}

// Tests that receiving a response for an unchecked URL (such as `about:blank`)
// after starting a checkable navigation clears the superseded pending query
// before commit.
TEST_P(SafeBrowsingTabHelperTest,
       UncheckedResponseClearsSupersededPendingQuery) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL aborted_url("http://chromium.test/aborted.html");
  GURL unchecked_url("about:blank");

  EXPECT_TRUE(ShouldAllowRequestUrl(aborted_url).ShouldAllowNavigation());
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(aborted_url));

  EXPECT_TRUE(ShouldAllowRequestUrl(unchecked_url).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowResponseUrl(unchecked_url).ShouldAllowNavigation());

  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(aborted_url));
}

// Tests that committing an unchecked URL (such as `about:blank` or
// `chrome://newtab`) without a prior `ShouldAllowResponse()` call clears any
// superseded pending query from `HasPendingMainFrameChecks()` and
// `IsUrlInCurrentOrPendingNavigation()`.
TEST_P(SafeBrowsingTabHelperTest,
       UncheckedCommittedNavigationClearsSupersededPendingQuery) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL aborted_url("http://chromium.test/aborted.html");
  GURL unchecked_url("about:blank");

  EXPECT_TRUE(ShouldAllowRequestUrl(aborted_url).ShouldAllowNavigation());
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(aborted_url));

  // Preempt `aborted_url` by navigating to and committing `about:blank`.
  EXPECT_TRUE(ShouldAllowRequestUrl(unchecked_url).ShouldAllowNavigation());
  web::FakeNavigationContext unchecked_commit_context;
  unchecked_commit_context.SetUrl(unchecked_url);
  unchecked_commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&unchecked_commit_context);

  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(aborted_url));
}

// Tests that when a sync-unsafe redirect source completes its check while held
// in `previous_main_frame_query_` (before `DidRedirectNavigation()`), the
// redirect target response is cancelled with an error and pending state is
// cleared.
TEST_P(SafeBrowsingTabHelperTest,
       SyncUnsafeRedirectCheckCompletedBeforeDidRedirectNavigation) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL unsafe_source("http://" + FakeSafeBrowsingService::kUnsafeHost);
  GURL safe_target("http://chromium.test/safe_target.html");

  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_source).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowRequestUrl(safe_target).ShouldAllowNavigation());

  client_.run_sync_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(unsafe_source));
  EXPECT_FALSE(client_.main_frame_cancellation_decided_called());

  SimulateMainFrameRedirect();
  EXPECT_TRUE(client_.main_frame_cancellation_decided_called());
  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(unsafe_source));
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(safe_target));

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(safe_target);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
  EXPECT_TRUE(response_decision.ShouldDisplayError());
}

// Tests that when an async-unsafe redirect source completes both its sync and
// async checks while held in `previous_main_frame_query_` (before
// `DidRedirectNavigation()`), the redirect target response is cancelled with an
// error and `HasPendingMainFrameChecks()` does not stay wedged at `true`.
TEST_P(SafeBrowsingTabHelperTest,
       AsyncUnsafeRedirectCheckCompletedBeforeDidRedirectNavigation) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL async_unsafe_source("http://" +
                           FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL safe_target("http://chromium.test/safe_target.html");

  EXPECT_TRUE(
      ShouldAllowRequestUrl(async_unsafe_source).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowRequestUrl(safe_target).ShouldAllowNavigation());

  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(async_unsafe_source));
  EXPECT_FALSE(client_.main_frame_cancellation_decided_called());

  SimulateMainFrameRedirect();
  EXPECT_TRUE(client_.main_frame_cancellation_decided_called());
  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_FALSE(
      tab_helper->IsUrlInCurrentOrPendingNavigation(async_unsafe_source));
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(safe_target));

  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(safe_target);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
  EXPECT_TRUE(response_decision.ShouldDisplayError());
}

// Tests that `HasPendingMainFrameChecks()` and
// `IsUrlInCurrentOrPendingNavigation()` remain active across a post-commit
// error page reusing the committed `NavigationContext` until the in-flight
// async check finishes.
TEST_P(SafeBrowsingTabHelperTest,
       HasPendingMainFrameChecksPreservedAcrossPostCommitErrorPage) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL url("http://chromium.test/page.html");
  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(url).ShouldAllowNavigation());

  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(url);
  commit_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&commit_context);
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url));

  // Simulate a post-commit error page reusing `commit_context`.
  commit_context.SetError([NSError errorWithDomain:NSURLErrorDomain
                                              code:NSURLErrorTimedOut
                                          userInfo:nil]);
  web_state_.OnNavigationFinished(&commit_context);
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url));

  client_.run_async_callbacks();
  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url));
}

// Tests that when a committed page with an in-flight async Safe Browsing check
// performs a renderer-initiated, same-origin cross-document navigation, the
// late unsafe verdict still reloads the flagged URL while keeping
// `GetRedirectChain()` and `IsUrlInCurrentOrPendingNavigation()` scoped to the
// newly committed document.
TEST_P(SafeBrowsingTabHelperTest,
       SameOriginRendererCrossDocumentNavigationRetainsLateAsyncVerdict) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL phishing_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/phishing.html");
  GURL innocent_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/innocent.html");

  auto commit_navigation = [&](const GURL& url, bool is_renderer_initiated) {
    EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
    ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(^() {
          client_.run_sync_callbacks();
        }));
    if (SafeBrowsingDecisionArrivesBeforeResponse()) {
      ASSERT_TRUE(base::test::RunUntil(
          [&] { return client_.sync_completion_callbacks_.empty(); }));
    }
    EXPECT_TRUE(ShouldAllowResponseUrl(url).ShouldAllowNavigation());

    navigation_manager_->AddItem(url, ui::PAGE_TRANSITION_LINK);
    web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
        navigation_manager_->GetItemCount() - 1);
    navigation_manager_->SetLastCommittedItem(item);

    web::FakeNavigationContext context;
    context.SetUrl(url);
    context.SetHasCommitted(true);
    context.SetIsRendererInitiated(is_renderer_initiated);
    web_state_.OnNavigationFinished(&context);
  };

  commit_navigation(phishing_url, /*is_renderer_initiated=*/false);
  ASSERT_EQ(client_.async_completion_callbacks_.size(), 1u);

  commit_navigation(innocent_url, /*is_renderer_initiated=*/true);
  ASSERT_EQ(client_.async_completion_callbacks_.size(), 2u);

  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({innocent_url}));
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(phishing_url));
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(innocent_url));
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());

  // Deliver only `phishing_url`'s late async verdict (unsafe).
  base::OnceClosure phishing_async_callback =
      std::move(client_.async_completion_callbacks_.front());
  client_.async_completion_callbacks_.erase(
      client_.async_completion_callbacks_.begin());
  std::move(phishing_async_callback).Run();

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return navigation_manager_->LoadURLWithParamsWasCalled(); }));
  EXPECT_TRUE(client_.main_frame_cancellation_decided_called());
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(phishing_url, last_params->url);
  EXPECT_EQ(static_cast<int>(ui::PAGE_TRANSITION_RELOAD),
            static_cast<int>(last_params->transition_type));

  auto reload_decision =
      ShouldAllowRequestUrl(phishing_url, /*for_main_frame=*/true,
                            ui::PageTransition::PAGE_TRANSITION_RELOAD);
  EXPECT_TRUE(reload_decision.ShouldCancelNavigation());
  EXPECT_TRUE(reload_decision.ShouldDisplayError());
}

// Tests that a retained in-flight async check survives multiple consecutive
// renderer-initiated, same-origin cross-document navigations.
TEST_P(SafeBrowsingTabHelperTest,
       MultiHopSameOriginRendererNavigationRetainsLateAsyncVerdict) {
  GURL phishing_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/phishing.html");
  GURL hop1_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                "/hop1.html");
  GURL hop2_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                "/hop2.html");

  auto commit_navigation = [&](const GURL& url, bool is_renderer_initiated) {
    EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
    client_.run_sync_callbacks();
    EXPECT_TRUE(ShouldAllowResponseUrl(url).ShouldAllowNavigation());
    navigation_manager_->AddItem(url, ui::PAGE_TRANSITION_LINK);
    navigation_manager_->SetLastCommittedItem(
        navigation_manager_->GetItemAtIndex(
            navigation_manager_->GetItemCount() - 1));
    web::FakeNavigationContext context;
    context.SetUrl(url);
    context.SetHasCommitted(true);
    context.SetIsRendererInitiated(is_renderer_initiated);
    web_state_.OnNavigationFinished(&context);
  };

  commit_navigation(phishing_url, /*is_renderer_initiated=*/false);
  commit_navigation(hop1_url, /*is_renderer_initiated=*/true);
  commit_navigation(hop2_url, /*is_renderer_initiated=*/true);
  ASSERT_EQ(client_.async_completion_callbacks_.size(), 3u);

  base::OnceClosure phishing_async_callback =
      std::move(client_.async_completion_callbacks_.front());
  client_.async_completion_callbacks_.erase(
      client_.async_completion_callbacks_.begin());
  std::move(phishing_async_callback).Run();

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return navigation_manager_->LoadURLWithParamsWasCalled(); }));
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(phishing_url, last_params->url);
}

// Tests that safe late async verdicts for retained same-origin navigations
// clear `HasPendingMainFrameChecks()` without reloading.
TEST_P(SafeBrowsingTabHelperTest,
       SafeSameOriginRendererNavigationClearsPendingChecks) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL first_url("http://safe.chromium.test/first.html");
  GURL second_url("http://safe.chromium.test/second.html");

  EXPECT_TRUE(ShouldAllowRequestUrl(first_url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(first_url).ShouldAllowNavigation());
  web::FakeNavigationContext first_context;
  first_context.SetUrl(first_url);
  first_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&first_context);

  EXPECT_TRUE(ShouldAllowRequestUrl(second_url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(second_url).ShouldAllowNavigation());
  web::FakeNavigationContext second_context;
  second_context.SetUrl(second_url);
  second_context.SetHasCommitted(true);
  second_context.SetIsRendererInitiated(true);
  web_state_.OnNavigationFinished(&second_context);

  ASSERT_EQ(client_.async_completion_callbacks_.size(), 2u);
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());

  // Complete `second_url` first; `first_url` should keep pending checks true.
  base::OnceClosure second_cb =
      std::move(client_.async_completion_callbacks_.back());
  client_.async_completion_callbacks_.pop_back();
  std::move(second_cb).Run();
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());

  // Complete `first_url`; pending checks should now clear with no reload.
  client_.run_async_callbacks();
  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
}

// Tests that a cross-origin renderer-initiated navigation clears retained
// superseded async checks so a late unsafe verdict does not reload over the
// new origin (while still recording the pending decision for the old origin).
TEST_P(SafeBrowsingTabHelperTest,
       CrossOriginRendererNavigationClearsSupersededAsyncQuery) {
  GURL phishing_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/phishing.html");
  GURL other_origin_url("http://safe.chromium.test/innocent.html");

  EXPECT_TRUE(ShouldAllowRequestUrl(phishing_url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(phishing_url).ShouldAllowNavigation());
  navigation_manager_->AddItem(phishing_url, ui::PAGE_TRANSITION_LINK);
  navigation_manager_->SetLastCommittedItem(navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1));
  web::FakeNavigationContext first_context;
  first_context.SetUrl(phishing_url);
  first_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&first_context);

  EXPECT_TRUE(ShouldAllowRequestUrl(other_origin_url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(other_origin_url).ShouldAllowNavigation());
  navigation_manager_->AddItem(other_origin_url, ui::PAGE_TRANSITION_LINK);
  navigation_manager_->SetLastCommittedItem(navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1));
  web::FakeNavigationContext second_context;
  second_context.SetUrl(other_origin_url);
  second_context.SetHasCommitted(true);
  second_context.SetIsRendererInitiated(true);
  web_state_.OnNavigationFinished(&second_context);

  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(phishing_url));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_FALSE(client_.main_frame_cancellation_decided_called());
}

// Tests that a browser-initiated same-origin navigation clears retained
// superseded async checks so a late unsafe verdict for the prior document does
// not reload over the new navigation.
TEST_P(SafeBrowsingTabHelperTest,
       BrowserInitiatedSameOriginNavigationClearsSupersededAsyncQuery) {
  GURL phishing_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/phishing.html");
  GURL innocent_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/innocent.html");

  EXPECT_TRUE(ShouldAllowRequestUrl(phishing_url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(phishing_url).ShouldAllowNavigation());
  navigation_manager_->AddItem(phishing_url, ui::PAGE_TRANSITION_LINK);
  navigation_manager_->SetLastCommittedItem(navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1));
  web::FakeNavigationContext first_context;
  first_context.SetUrl(phishing_url);
  first_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&first_context);

  EXPECT_TRUE(ShouldAllowRequestUrl(innocent_url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(innocent_url).ShouldAllowNavigation());
  navigation_manager_->AddItem(innocent_url, ui::PAGE_TRANSITION_TYPED);
  navigation_manager_->SetLastCommittedItem(navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1));
  web::FakeNavigationContext second_context;
  second_context.SetUrl(innocent_url);
  second_context.SetHasCommitted(true);
  second_context.SetIsRendererInitiated(false);
  web_state_.OnNavigationFinished(&second_context);

  ASSERT_EQ(client_.async_completion_callbacks_.size(), 2u);
  base::OnceClosure phishing_async_callback =
      std::move(client_.async_completion_callbacks_.front());
  client_.async_completion_callbacks_.erase(
      client_.async_completion_callbacks_.begin());
  std::move(phishing_async_callback).Run();

  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(phishing_url));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_FALSE(client_.main_frame_cancellation_decided_called());
}

// Tests that rapid same-URL navigations are disambiguated by `query_id` so a
// stale async completion from the first navigation does not complete the
// second committed navigation's pending check.
TEST_P(SafeBrowsingTabHelperTest, SameUrlRapidNavigationDisambiguatesQueryIds) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL url("http://safe.chromium.test/page.html");

  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(url).ShouldAllowNavigation());
  web::FakeNavigationContext first_context;
  first_context.SetUrl(url);
  first_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&first_context);

  EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(url).ShouldAllowNavigation());
  web::FakeNavigationContext second_context;
  second_context.SetUrl(url);
  second_context.SetHasCommitted(true);
  second_context.SetIsRendererInitiated(false);
  web_state_.OnNavigationFinished(&second_context);

  ASSERT_EQ(client_.async_completion_callbacks_.size(), 2u);
  base::OnceClosure first_cb =
      std::move(client_.async_completion_callbacks_.front());
  client_.async_completion_callbacks_.erase(
      client_.async_completion_callbacks_.begin());
  std::move(first_cb).Run();

  // First query was superseded by a browser-initiated commit, so the second
  // query must still be pending.
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());

  client_.run_async_callbacks();
  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
}

// Tests that committing a Safe Browsing error page clears retained superseded
// async checks.
TEST_P(SafeBrowsingTabHelperTest,
       SafeBrowsingErrorPageClearsSupersededAsyncQuery) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL first_url("http://safe.chromium.test/first.html");
  GURL second_url("http://safe.chromium.test/second.html");

  EXPECT_TRUE(ShouldAllowRequestUrl(first_url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(first_url).ShouldAllowNavigation());
  web::FakeNavigationContext first_context;
  first_context.SetUrl(first_url);
  first_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&first_context);

  EXPECT_TRUE(ShouldAllowRequestUrl(second_url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(second_url).ShouldAllowNavigation());
  web::FakeNavigationContext second_context;
  second_context.SetUrl(second_url);
  second_context.SetHasCommitted(true);
  second_context.SetIsRendererInitiated(true);
  web_state_.OnNavigationFinished(&second_context);
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());

  web::FakeNavigationContext error_context;
  error_context.SetUrl(second_url);
  error_context.SetHasCommitted(true);
  error_context.SetIsRendererInitiated(true);
  error_context.SetError([NSError
      errorWithDomain:kSafeBrowsingErrorDomain
                 code:static_cast<NSInteger>(
                          SafeBrowsingErrorCode::kUnsafeResource)
             userInfo:nil]);
  web_state_.OnNavigationFinished(&error_context);

  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_TRUE(tab_helper->GetRedirectChain().empty());
}

// Tests that disabling `kSafeBrowsingRetainSameOriginAsyncQueries` restores the
// prior behavior of clearing superseded async queries on same-origin commits.
TEST_P(SafeBrowsingTabHelperTest,
       SameOriginNavigationClearsSupersededAsyncQueryWhenFeatureDisabled) {
  base::test::ScopedFeatureList disabled_feature_list;
  disabled_feature_list.InitAndDisableFeature(
      safe_browsing::kSafeBrowsingRetainSameOriginAsyncQueries);

  GURL phishing_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/phishing.html");
  GURL innocent_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/innocent.html");

  EXPECT_TRUE(ShouldAllowRequestUrl(phishing_url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(phishing_url).ShouldAllowNavigation());
  navigation_manager_->AddItem(phishing_url, ui::PAGE_TRANSITION_LINK);
  navigation_manager_->SetLastCommittedItem(navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1));
  web::FakeNavigationContext first_context;
  first_context.SetUrl(phishing_url);
  first_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&first_context);

  EXPECT_TRUE(ShouldAllowRequestUrl(innocent_url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(innocent_url).ShouldAllowNavigation());
  navigation_manager_->AddItem(innocent_url, ui::PAGE_TRANSITION_LINK);
  navigation_manager_->SetLastCommittedItem(navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1));
  web::FakeNavigationContext second_context;
  second_context.SetUrl(innocent_url);
  second_context.SetHasCommitted(true);
  second_context.SetIsRendererInitiated(true);
  web_state_.OnNavigationFinished(&second_context);

  ASSERT_EQ(client_.async_completion_callbacks_.size(), 2u);
  base::OnceClosure phishing_async_callback =
      std::move(client_.async_completion_callbacks_.front());
  client_.async_completion_callbacks_.erase(
      client_.async_completion_callbacks_.begin());
  std::move(phishing_async_callback).Run();

  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(phishing_url));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_FALSE(client_.main_frame_cancellation_decided_called());
}

// Tests that a renderer-initiated navigation to a same-origin `blob:` URL
// retains the outgoing page's in-flight async Safe Browsing check even though
// `blob:` URLs themselves are not checked by Safe Browsing.
TEST_P(SafeBrowsingTabHelperTest,
       SameOriginBlobNavigationRetainsLateAsyncVerdict) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL phishing_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/phishing.html");
  GURL blob_url("blob:http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                "/00000000-0000-0000-0000-000000000001");

  EXPECT_TRUE(ShouldAllowRequestUrl(phishing_url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(phishing_url).ShouldAllowNavigation());
  navigation_manager_->AddItem(phishing_url, ui::PAGE_TRANSITION_LINK);
  navigation_manager_->SetLastCommittedItem(navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1));
  web::FakeNavigationContext first_context;
  first_context.SetUrl(phishing_url);
  first_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&first_context);
  ASSERT_EQ(client_.async_completion_callbacks_.size(), 1u);

  EXPECT_TRUE(ShouldAllowRequestUrl(blob_url).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowResponseUrl(blob_url).ShouldAllowNavigation());
  navigation_manager_->AddItem(blob_url, ui::PAGE_TRANSITION_LINK);
  navigation_manager_->SetLastCommittedItem(navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1));
  web::FakeNavigationContext blob_context;
  blob_context.SetUrl(blob_url);
  blob_context.SetHasCommitted(true);
  blob_context.SetIsRendererInitiated(true);
  web_state_.OnNavigationFinished(&blob_context);

  EXPECT_TRUE(tab_helper->GetRedirectChain().empty());
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());
  ASSERT_EQ(client_.async_completion_callbacks_.size(), 1u);

  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return navigation_manager_->LoadURLWithParamsWasCalled(); }));
  EXPECT_TRUE(client_.main_frame_cancellation_decided_called());
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(phishing_url, last_params->url);
  EXPECT_EQ(static_cast<int>(ui::PAGE_TRANSITION_RELOAD),
            static_cast<int>(last_params->transition_type));

  auto reload_decision =
      ShouldAllowRequestUrl(phishing_url, /*for_main_frame=*/true,
                            ui::PageTransition::PAGE_TRANSITION_RELOAD);
  EXPECT_TRUE(reload_decision.ShouldCancelNavigation());
  EXPECT_TRUE(reload_decision.ShouldDisplayError());
}

// Tests that a non-Safe-Browsing post-commit error page reusing the active
// committed navigation ID preserves retained superseded async checks.
TEST_P(SafeBrowsingTabHelperTest,
       NonSafeBrowsingPostCommitErrorPagePreservesSupersededAsyncQuery) {
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  GURL phishing_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/phishing.html");
  GURL innocent_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost +
                    "/innocent.html");

  EXPECT_TRUE(ShouldAllowRequestUrl(phishing_url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(phishing_url).ShouldAllowNavigation());
  navigation_manager_->AddItem(phishing_url, ui::PAGE_TRANSITION_LINK);
  navigation_manager_->SetLastCommittedItem(navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1));
  web::FakeNavigationContext first_context;
  first_context.SetUrl(phishing_url);
  first_context.SetHasCommitted(true);
  web_state_.OnNavigationFinished(&first_context);

  EXPECT_TRUE(ShouldAllowRequestUrl(innocent_url).ShouldAllowNavigation());
  client_.run_sync_callbacks();
  EXPECT_TRUE(ShouldAllowResponseUrl(innocent_url).ShouldAllowNavigation());
  navigation_manager_->AddItem(innocent_url, ui::PAGE_TRANSITION_LINK);
  navigation_manager_->SetLastCommittedItem(navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1));
  web::FakeNavigationContext second_context;
  second_context.SetUrl(innocent_url);
  second_context.SetHasCommitted(true);
  second_context.SetIsRendererInitiated(true);
  web_state_.OnNavigationFinished(&second_context);

  // Reuse `second_context` to simulate a non-Safe-Browsing post-commit error
  // page carrying the same navigation ID.
  second_context.SetError([NSError
      errorWithDomain:NSURLErrorDomain
                 code:NSURLErrorNetworkConnectionLost
             userInfo:nil]);
  web_state_.OnNavigationFinished(&second_context);

  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({innocent_url}));
  EXPECT_TRUE(tab_helper->HasPendingMainFrameChecks());
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  ASSERT_EQ(client_.async_completion_callbacks_.size(), 2u);
  base::OnceClosure phishing_async_callback =
      std::move(client_.async_completion_callbacks_.front());
  client_.async_completion_callbacks_.erase(
      client_.async_completion_callbacks_.begin());
  std::move(phishing_async_callback).Run();

  ASSERT_TRUE(base::test::RunUntil(
      [&] { return navigation_manager_->LoadURLWithParamsWasCalled(); }));
  EXPECT_TRUE(client_.main_frame_cancellation_decided_called());
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(phishing_url, last_params->url);
  EXPECT_EQ(static_cast<int>(ui::PAGE_TRANSITION_RELOAD),
            static_cast<int>(last_params->transition_type));
}

// Tests that when an async unsafe verdict arrives for an earlier redirect hop
// before response and before the redirect request, the reload-on-commit flag
// is preserved across the redirect and reloads the page with the unsafe URL
// once an error page commits.
TEST_P(SafeBrowsingTabHelperTest,
       AsyncUnsafeVerdictBeforeRedirectRequestReloadsOnCommit) {
  GURL url_1("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL url_2("http://chromium-2.test");

  EXPECT_TRUE(ShouldAllowRequestUrl(url_1).ShouldAllowNavigation());

  // Deliver async unsafe verdict for url_1 while pending pre-response.
  RunSyncCallbacksThenAsyncCallbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_1));

  // url_2 request and server redirect.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_2).ShouldAllowNavigation());
  SimulateMainFrameRedirect();

  // The navigation fails provisionally and commits an error page, which
  // bypasses ShouldAllowResponse(); the flag on the pending query is the only
  // thing that surfaces the interstitial.
  navigation_manager_->AddItem(url_2, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);

  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(url_2);
  commit_context.SetHasCommitted(true);
  commit_context.SetError([NSError errorWithDomain:NSURLErrorDomain
                                              code:NSURLErrorCannotFindHost
                                          userInfo:nil]);
  web_state_.OnNavigationFinished(&commit_context);

  EXPECT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(url_1, last_params->url);
  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_TRUE(tab_helper->GetRedirectChain().empty());
  EXPECT_FALSE(tab_helper->HasPendingMainFrameChecks());
}

// Tests that when an async unsafe verdict arrives for a pending query before
// response, but the client reports that no error page should be shown (as for
// a cancelled prerender), the navigation does not reload once an error page
// commits.
TEST_P(SafeBrowsingTabHelperTest,
       AsyncUnsafeVerdictBeforeRedirectRequestDoesNotReloadWhenClientDeclines) {
  GURL url_1("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL url_2("http://chromium-2.test");

  client_.set_should_display_error_on_cancellation(false);

  EXPECT_TRUE(ShouldAllowRequestUrl(url_1).ShouldAllowNavigation());

  // Deliver async unsafe verdict for `url_1` while pending pre-response.
  RunSyncCallbacksThenAsyncCallbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_1));
  EXPECT_TRUE(client_.main_frame_cancellation_decided_called());

  // `url_2` request and server redirect.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_2).ShouldAllowNavigation());
  SimulateMainFrameRedirect();

  // The navigation fails provisionally and commits an error page, which
  // bypasses `ShouldAllowResponse()`.
  navigation_manager_->AddItem(url_2, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);

  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(url_2);
  commit_context.SetHasCommitted(true);
  commit_context.SetError([NSError errorWithDomain:NSURLErrorDomain
                                              code:NSURLErrorCannotFindHost
                                          userInfo:nil]);
  web_state_.OnNavigationFinished(&commit_context);

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
}

// Tests that synchronously destroying the `WebState` inside
// `OnMainFrameUrlQueryCancellationDecided()` on the pending-query path does
// not crash or use freed memory even when the client returns `true`.
TEST_P(SafeBrowsingTabHelperTest,
       PendingAsyncUnsafeVerdictDestroyingWebStateWhenErrorAllowed) {
  std::unique_ptr<web::FakeWebState> local_web_state = CreateWebState();
  base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);

  client_.set_should_display_error_on_cancellation(true);
  client_.set_on_main_frame_cancellation_decided_callback(
      base::BindLambdaForTesting([&] { local_web_state.reset(); }));

  EXPECT_TRUE(
      ShouldAllowRequestUrlForWebState(local_web_state.get(), unsafe_url)
          .ShouldAllowNavigation());

  // Deliver the safe sync verdict and unsafe async verdict before any response.
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil([&] { return !weak_web_state; }));
  EXPECT_TRUE(client_.main_frame_cancellation_decided_called());
}

// Tests that synchronously destroying the `WebState` inside
// `OnMainFrameUrlQueryCancellationDecided()` on the pending-query path does
// not crash when the client declines displaying an error page (the prerender
// cancellation contract).
TEST_P(SafeBrowsingTabHelperTest,
       PendingAsyncUnsafeVerdictDestroyingWebStateWhenClientDeclines) {
  std::unique_ptr<web::FakeWebState> local_web_state = CreateWebState();
  base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);

  client_.set_should_display_error_on_cancellation(false);
  client_.set_on_main_frame_cancellation_decided_callback(
      base::BindLambdaForTesting([&] { local_web_state.reset(); }));

  EXPECT_TRUE(
      ShouldAllowRequestUrlForWebState(local_web_state.get(), unsafe_url)
          .ShouldAllowNavigation());

  // Deliver the safe sync verdict and unsafe async verdict before any response.
  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil([&] { return !weak_web_state; }));
  EXPECT_TRUE(client_.main_frame_cancellation_decided_called());
}

// Tests that synchronously destroying the `WebState` inside
// `OnMainFrameUrlQueryCancellationDecided()` on the to-be-committed path does
// not crash or use freed memory even when the client returns `true`.
TEST_P(SafeBrowsingTabHelperTest,
       ToBeCommittedAsyncUnsafeVerdictDestroyingWebStateWhenErrorAllowed) {
  std::unique_ptr<web::FakeWebState> local_web_state = CreateWebState();
  base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);

  client_.set_should_display_error_on_cancellation(true);
  client_.set_on_main_frame_cancellation_decided_callback(
      base::BindLambdaForTesting([&] { local_web_state.reset(); }));

  EXPECT_TRUE(
      ShouldAllowRequestUrlForWebState(local_web_state.get(), unsafe_url)
          .ShouldAllowNavigation());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(
      ShouldAllowResponseUrlForWebState(local_web_state.get(), unsafe_url)
          .ShouldAllowNavigation());

  ASSERT_FALSE(client_.async_completion_callbacks_.empty());
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil([&] { return !weak_web_state; }));
  EXPECT_TRUE(client_.main_frame_cancellation_decided_called());
}

// Tests that synchronously destroying the `WebState` inside
// `OnMainFrameUrlQueryCancellationDecided()` on the to-be-committed path does
// not crash when the client declines displaying an error page (the prerender
// cancellation contract).
TEST_P(SafeBrowsingTabHelperTest,
       ToBeCommittedAsyncUnsafeVerdictDestroyingWebStateWhenClientDeclines) {
  std::unique_ptr<web::FakeWebState> local_web_state = CreateWebState();
  base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);

  client_.set_should_display_error_on_cancellation(false);
  client_.set_on_main_frame_cancellation_decided_callback(
      base::BindLambdaForTesting([&] { local_web_state.reset(); }));

  EXPECT_TRUE(
      ShouldAllowRequestUrlForWebState(local_web_state.get(), unsafe_url)
          .ShouldAllowNavigation());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(
      ShouldAllowResponseUrlForWebState(local_web_state.get(), unsafe_url)
          .ShouldAllowNavigation());

  ASSERT_FALSE(client_.async_completion_callbacks_.empty());
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil([&] { return !weak_web_state; }));
  EXPECT_TRUE(client_.main_frame_cancellation_decided_called());
}

// Tests that clearing pending queries inside
// `OnMainFrameUrlQueryCancellationDecided()` on the pending-query path while
// `WebState` remains alive does not dereference freed query state.
TEST_P(SafeBrowsingTabHelperTest,
       PendingAsyncUnsafeVerdictClearingQueriesDuringClientCallback) {
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);

  client_.set_should_display_error_on_cancellation(true);
  client_.set_on_main_frame_cancellation_decided_callback(
      base::BindLambdaForTesting([&] {
        web::FakeNavigationContext error_context;
        error_context.SetUrl(unsafe_url);
        error_context.SetHasCommitted(true);
        error_context.SetError([NSError
            errorWithDomain:kSafeBrowsingErrorDomain
                       code:static_cast<NSInteger>(
                                SafeBrowsingErrorCode::kUnsafeResource)
                   userInfo:nil]);
        web_state_.OnNavigationFinished(&error_context);
      }));

  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url).ShouldAllowNavigation());

  client_.run_sync_callbacks();
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return client_.main_frame_cancellation_decided_called(); }));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_TRUE(SafeBrowsingTabHelper::FromWebState(&web_state_)
                  ->GetRedirectChain()
                  .empty());
}

// Tests that clearing `to_be_committed_redirect_chain_` inside
// `OnMainFrameUrlQueryCancellationDecided()` while `WebState` remains alive
// does not dereference freed query state.
TEST_P(SafeBrowsingTabHelperTest,
       ToBeCommittedAsyncUnsafeVerdictClearingQueriesDuringClientCallback) {
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);

  client_.set_should_display_error_on_cancellation(true);
  client_.set_on_main_frame_cancellation_decided_callback(
      base::BindLambdaForTesting([&] {
        web::FakeNavigationContext error_context;
        error_context.SetUrl(unsafe_url);
        error_context.SetHasCommitted(true);
        error_context.SetError([NSError
            errorWithDomain:kSafeBrowsingErrorDomain
                       code:static_cast<NSInteger>(
                                SafeBrowsingErrorCode::kUnsafeResource)
                   userInfo:nil]);
        web_state_.OnNavigationFinished(&error_context);
      }));

  EXPECT_TRUE(ShouldAllowRequestUrl(unsafe_url).ShouldAllowNavigation());
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(^() {
        client_.run_sync_callbacks();
      }));
  if (SafeBrowsingDecisionArrivesBeforeResponse()) {
    ASSERT_TRUE(base::test::RunUntil(
        [&] { return client_.sync_completion_callbacks_.empty(); }));
  }
  EXPECT_TRUE(ShouldAllowResponseUrl(unsafe_url).ShouldAllowNavigation());

  ASSERT_FALSE(client_.async_completion_callbacks_.empty());
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return client_.main_frame_cancellation_decided_called(); }));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_TRUE(SafeBrowsingTabHelper::FromWebState(&web_state_)
                  ->GetRedirectChain()
                  .empty());
}

// Tests that synchronously destroying the `WebState` inside
// `OnMainFrameUrlQueryCancellationDecided()` during `ShouldAllowResponse()`'s
// unannounced-redirect path invokes the response callback with `Cancel()` and
// does not use freed memory.
TEST_P(SafeBrowsingTabHelperTest,
       UnannouncedRedirectDestroyingWebStateCancelsResponse) {
  std::unique_ptr<PolicyDeciderCapturingFakeWebState> local_web_state =
      CreateWebState();
  base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kUnsafeHost);
  GURL redirect_target("http://chromium.test/redirect_target.html");

  EXPECT_TRUE(
      ShouldAllowRequestUrlForWebState(local_web_state.get(), unsafe_url)
          .ShouldAllowNavigation());

  // Deliver the unsafe sync verdict for `unsafe_url` so
  // `pending_main_frame_query_->decision` cancels navigation before the
  // unannounced-redirect response arrives.
  client_.run_sync_callbacks();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return client_.main_frame_cancellation_decided_called(); }));

  // Destroy `local_web_state` when `UpdateForMainFrameServerRedirect()` calls
  // `OnMainFrameUrlQueryCancellationDecided()` on the unannounced-redirect
  // path.
  client_.set_should_display_error_on_cancellation(false);
  client_.set_on_main_frame_cancellation_decided_callback(
      base::BindLambdaForTesting([&] { local_web_state.reset(); }));

  web::WebStatePolicyDecider* policy_decider =
      local_web_state->policy_decider();
  ASSERT_TRUE(policy_decider);
  NSURLResponse* response =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(redirect_target)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;
  policy_decider->ShouldAllowResponse(
      response,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      future.GetCallback());

  web::WebStatePolicyDecider::PolicyDecision response_decision = future.Take();
  EXPECT_FALSE(weak_web_state);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
  EXPECT_FALSE(response_decision.ShouldDisplayError());
}

// Tests that synchronously destroying the `WebState` inside a pending
// `response_callback` invoked by `OnMainFrameUrlAsyncQueryDecided()` returns
// before notifying `SafeBrowsingClient` and does not use freed memory.
TEST_P(SafeBrowsingTabHelperTest,
       PendingAsyncResponseCallbackDestroyingWebStateSkipsClientNotification) {
  std::unique_ptr<PolicyDeciderCapturingFakeWebState> local_web_state =
      CreateWebState();
  base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);

  EXPECT_TRUE(
      ShouldAllowRequestUrlForWebState(local_web_state.get(), unsafe_url)
          .ShouldAllowNavigation());

  // Store a pending `response_callback` while both sync and async checks are
  // incomplete.
  web::WebStatePolicyDecider* policy_decider =
      local_web_state->policy_decider();
  ASSERT_TRUE(policy_decider);
  NSURLResponse* response =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(unsafe_url)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  bool response_callback_called = false;
  web::WebStatePolicyDecider::PolicyDecision response_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  policy_decider->ShouldAllowResponse(
      response,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      base::BindLambdaForTesting(
          [&](web::WebStatePolicyDecider::PolicyDecision decision) {
            response_decision = decision;
            response_callback_called = true;
            local_web_state.reset();
          }));
  ASSERT_FALSE(response_callback_called);

  // Deliver the unsafe async verdict before the sync check finishes.
  ASSERT_FALSE(client_.async_completion_callbacks_.empty());
  client_.run_async_callbacks();
  ASSERT_TRUE(base::test::RunUntil([&] { return !weak_web_state; }));
  EXPECT_TRUE(response_callback_called);
  EXPECT_TRUE(response_decision.ShouldDisplayError());
  EXPECT_FALSE(client_.main_frame_cancellation_decided_called());
}

// Tests that synchronously destroying the `WebState` inside a pending
// `response_callback` invoked by `OnMainFrameUrlSyncQueryDecided()` returns
// before notifying `SafeBrowsingClient` and does not use freed memory.
TEST_P(SafeBrowsingTabHelperTest,
       PendingSyncResponseCallbackDestroyingWebStateSkipsClientNotification) {
  std::unique_ptr<PolicyDeciderCapturingFakeWebState> local_web_state =
      CreateWebState();
  base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();
  GURL unsafe_url("http://" + FakeSafeBrowsingService::kUnsafeHost);

  EXPECT_TRUE(
      ShouldAllowRequestUrlForWebState(local_web_state.get(), unsafe_url)
          .ShouldAllowNavigation());

  // Store a pending `response_callback` while the sync check is incomplete.
  web::WebStatePolicyDecider* policy_decider =
      local_web_state->policy_decider();
  ASSERT_TRUE(policy_decider);
  NSURLResponse* response =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(unsafe_url)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  bool response_callback_called = false;
  web::WebStatePolicyDecider::PolicyDecision response_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  policy_decider->ShouldAllowResponse(
      response,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      base::BindLambdaForTesting(
          [&](web::WebStatePolicyDecider::PolicyDecision decision) {
            response_decision = decision;
            response_callback_called = true;
            local_web_state.reset();
          }));
  ASSERT_FALSE(response_callback_called);

  // Deliver the unsafe sync verdict.
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  client_.run_sync_callbacks();
  ASSERT_TRUE(base::test::RunUntil([&] { return !weak_web_state; }));
  EXPECT_TRUE(response_callback_called);
  EXPECT_TRUE(response_decision.ShouldDisplayError());
  EXPECT_FALSE(client_.main_frame_cancellation_decided_called());
}

// Tests that synchronously destroying the `WebState` from a discarded
// `MainFrameUrlQuery`'s `response_callback` during
// `SetCommittedRedirectChain()` does not crash or use freed memory in
// `UpdateForMainFrameDocumentChange()`.
TEST_P(SafeBrowsingTabHelperTest,
       DiscardedQueryDestructorOnCommitDestroyingWebStateDoesNotCrash) {
  std::unique_ptr<PolicyDeciderCapturingFakeWebState> local_web_state =
      CreateWebState();
  base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();
  GURL pending_url("http://chromium-pending.test");
  GURL unrelated_url("about:blank");

  EXPECT_TRUE(
      ShouldAllowRequestUrlForWebState(local_web_state.get(), pending_url)
          .ShouldAllowNavigation());

  // Store a pending `response_callback` on `pending_main_frame_query_` while
  // its sync check is still incomplete.
  web::WebStatePolicyDecider* policy_decider =
      local_web_state->policy_decider();
  ASSERT_TRUE(policy_decider);
  NSURLResponse* response =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(pending_url)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  bool response_callback_called = false;
  web::WebStatePolicyDecider::PolicyDecision response_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  policy_decider->ShouldAllowResponse(
      response,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      base::BindLambdaForTesting(
          [&](web::WebStatePolicyDecider::PolicyDecision decision) {
            response_decision = decision;
            response_callback_called = true;
            local_web_state.reset();
          }));
  ASSERT_FALSE(response_callback_called);

  // Committing an unrelated uncheckable navigation discards
  // `pending_main_frame_query_` inside `SetCommittedRedirectChain()`, whose
  // destructor cancels the stored `response_callback` and destroys
  // `local_web_state`.
  web::WebStateObserver* observer = local_web_state->web_state_observer();
  ASSERT_TRUE(observer);
  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(unrelated_url);
  commit_context.SetHasCommitted(true);
  observer->DidFinishNavigation(local_web_state.get(), &commit_context);

  EXPECT_FALSE(weak_web_state);
  EXPECT_TRUE(response_callback_called);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
  EXPECT_FALSE(response_decision.ShouldDisplayError());
}

// Tests that synchronously destroying the `WebState` from a discarded
// `MainFrameUrlQuery`'s `response_callback` during `ShouldAllowResponse()` for
// an uncheckable URL (`about:blank`) cancels the response cleanly without
// using freed memory.
TEST_P(SafeBrowsingTabHelperTest,
       UncheckableResponseDiscardingQueryDestroyingWebStateCancelsResponse) {
  GURL pending_url("http://chromium-pending.test");
  GURL about_blank("about:blank");
  bool pending_response_callback_called = false;
  web::WebStatePolicyDecider::PolicyDecision pending_response_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> future;
  std::unique_ptr<PolicyDeciderCapturingFakeWebState> local_web_state =
      CreateWebState();
  base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();

  EXPECT_TRUE(
      ShouldAllowRequestUrlForWebState(local_web_state.get(), pending_url)
          .ShouldAllowNavigation());

  // Store a pending `response_callback` on `pending_main_frame_query_` while
  // its sync check is still incomplete.
  web::WebStatePolicyDecider* policy_decider =
      local_web_state->policy_decider();
  ASSERT_TRUE(policy_decider);
  NSURLResponse* pending_response =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(pending_url)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  policy_decider->ShouldAllowResponse(
      pending_response,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      base::BindLambdaForTesting(
          [&](web::WebStatePolicyDecider::PolicyDecision decision) {
            pending_response_decision = decision;
            pending_response_callback_called = true;
            local_web_state.reset();
          }));
  ASSERT_FALSE(pending_response_callback_called);

  // An uncheckable response clears `pending_main_frame_query_`, whose
  // destructor cancels the stored `response_callback` and destroys
  // `local_web_state`. `ShouldAllowResponse()` must cancel cleanly without
  // accessing freed member state.
  NSURLResponse* about_response =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(about_blank)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  policy_decider->ShouldAllowResponse(
      about_response,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      future.GetCallback());

  web::WebStatePolicyDecider::PolicyDecision about_decision = future.Take();
  EXPECT_FALSE(weak_web_state);
  EXPECT_TRUE(pending_response_callback_called);
  EXPECT_TRUE(pending_response_decision.ShouldCancelNavigation());
  EXPECT_FALSE(pending_response_decision.ShouldDisplayError());
  EXPECT_TRUE(about_decision.ShouldCancelNavigation());
  EXPECT_FALSE(about_decision.ShouldDisplayError());
}

// Tests that synchronously destroying the `WebState` from a replaced
// `to_be_committed_redirect_chain_` query's pending `response_callback` inside
// `UpdateToBeCommittedRedirectChain()` cancels the replacement response cleanly
// without using freed memory, both when the Safe Browsing decision arrives
// before and after `ShouldAllowResponse()`.
TEST_P(SafeBrowsingTabHelperTest,
       ReplacedToBeCommittedChainDestroyingWebStateCancelsResponse) {
  GURL url_a("http://chromium-a.test");
  GURL url_b("http://chromium-b.test");
  GURL url_c("http://chromium-c.test");
  bool a_callback_called = false;
  web::WebStatePolicyDecider::PolicyDecision a_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> c_future;
  std::unique_ptr<PolicyDeciderCapturingFakeWebState> local_web_state =
      CreateWebState();
  base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();

  web::WebStatePolicyDecider* policy_decider =
      local_web_state->policy_decider();
  ASSERT_TRUE(policy_decider);
  web::WebStateObserver* observer = local_web_state->web_state_observer();
  ASSERT_TRUE(observer);

  // Navigation A stores a pending `response_callback` on
  // `pending_main_frame_query_` while its sync check is still incomplete.
  EXPECT_TRUE(ShouldAllowRequestUrlForWebState(local_web_state.get(), url_a)
                  .ShouldAllowNavigation());
  NSURLResponse* response_a =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url_a)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  policy_decider->ShouldAllowResponse(
      response_a,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      base::BindLambdaForTesting(
          [&](web::WebStatePolicyDecider::PolicyDecision decision) {
            a_decision = decision;
            a_callback_called = true;
            local_web_state.reset();
          }));
  ASSERT_FALSE(a_callback_called);

  // Navigation B starts and redirects, moving `url_a` (with its live
  // `response_callback`) from `previous_main_frame_query_` into
  // `pending_main_frame_redirect_chain_`.
  EXPECT_TRUE(ShouldAllowRequestUrlForWebState(local_web_state.get(), url_b)
                  .ShouldAllowNavigation());
  web::FakeNavigationContext context_b;
  context_b.SetUrl(url_b);
  observer->DidRedirectNavigation(local_web_state.get(), &context_b);

  // Complete sync checks for A and B, then allow B's response so `[url_a,
  // url_b]` (including `url_a`'s live `response_callback`) moves into
  // `to_be_committed_redirect_chain_`.
  ASSERT_EQ(client_.sync_completion_callbacks_.size(), 2u);
  PostRunSyncCallbacks();
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return client_.sync_completion_callbacks_.empty(); }));
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(local_web_state.get(), url_b)
                  .ShouldAllowNavigation());
  ASSERT_TRUE(weak_web_state);
  ASSERT_FALSE(a_callback_called);

  // Navigation C replaces `to_be_committed_redirect_chain_` via
  // `UpdateToBeCommittedRedirectChain()`, destroying `url_a` and running its
  // `response_callback` (which destroys `local_web_state`). Depending on
  // `SafeBrowsingDecisionArrivesBeforeResponse()`, this exercises both
  // `ShouldAllowResponse()` and `OnMainFrameUrlSyncQueryDecided()`.
  EXPECT_TRUE(ShouldAllowRequestUrlForWebState(local_web_state.get(), url_c)
                  .ShouldAllowNavigation());
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());

  NSURLResponse* response_c =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url_c)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  policy_decider->ShouldAllowResponse(
      response_c,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      c_future.GetCallback());

  web::WebStatePolicyDecider::PolicyDecision c_decision = c_future.Take();
  EXPECT_FALSE(weak_web_state);
  EXPECT_TRUE(a_callback_called);
  EXPECT_TRUE(a_decision.ShouldCancelNavigation());
  EXPECT_FALSE(a_decision.ShouldDisplayError());
  EXPECT_TRUE(c_decision.ShouldCancelNavigation());
  EXPECT_FALSE(c_decision.ShouldDisplayError());
}

// Tests that synchronously destroying the `WebState` from a discarded
// `previous_main_frame_query_`'s pending `response_callback` during
// `ShouldAllowResponse()` cancels the new response cleanly without using freed
// memory.
TEST_P(SafeBrowsingTabHelperTest,
       DiscardedPreviousQueryDestroyingWebStateCancelsResponse) {
  GURL url_a("http://chromium-a.test");
  GURL url_b("http://chromium-b.test");
  bool a_callback_called = false;
  web::WebStatePolicyDecider::PolicyDecision a_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> b_future;
  std::unique_ptr<PolicyDeciderCapturingFakeWebState> local_web_state =
      CreateWebState();
  base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();

  web::WebStatePolicyDecider* policy_decider =
      local_web_state->policy_decider();
  ASSERT_TRUE(policy_decider);

  // Navigation A stores a pending `response_callback` on
  // `pending_main_frame_query_` while its sync check is still incomplete.
  EXPECT_TRUE(ShouldAllowRequestUrlForWebState(local_web_state.get(), url_a)
                  .ShouldAllowNavigation());
  NSURLResponse* response_a =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url_a)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  policy_decider->ShouldAllowResponse(
      response_a,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      base::BindLambdaForTesting(
          [&](web::WebStatePolicyDecider::PolicyDecision decision) {
            a_decision = decision;
            a_callback_called = true;
            local_web_state.reset();
          }));
  ASSERT_FALSE(a_callback_called);

  // Navigation B starts, shifting `url_a` (with its live `response_callback`)
  // into `previous_main_frame_query_`.
  EXPECT_TRUE(ShouldAllowRequestUrlForWebState(local_web_state.get(), url_b)
                  .ShouldAllowNavigation());
  ASSERT_TRUE(weak_web_state);
  ASSERT_FALSE(a_callback_called);

  // Navigation B's response discards `previous_main_frame_query_`, destroying
  // `url_a` and running its `response_callback` (which destroys
  // `local_web_state`). `ShouldAllowResponse()` must cancel cleanly without
  // accessing freed member state.
  NSURLResponse* response_b =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url_b)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  policy_decider->ShouldAllowResponse(
      response_b,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      b_future.GetCallback());

  web::WebStatePolicyDecider::PolicyDecision b_decision = b_future.Take();
  EXPECT_FALSE(weak_web_state);
  EXPECT_TRUE(a_callback_called);
  EXPECT_TRUE(a_decision.ShouldCancelNavigation());
  EXPECT_FALSE(a_decision.ShouldDisplayError());
  EXPECT_TRUE(b_decision.ShouldCancelNavigation());
  EXPECT_FALSE(b_decision.ShouldDisplayError());
}

// Tests that synchronously destroying the `WebState` from a discarded
// `pending_main_frame_redirect_chain_` query's pending `response_callback`
// during `OnMainFrameUrlAsyncQueryDecided()` cancels the waiting response
// callback cleanly instead of running it with an error decision or using freed
// memory.
TEST_P(
    SafeBrowsingTabHelperTest,
    AsyncUnsafeDecisionDestroyingWebStateDuringRedirectChainClearCancelsResponse) {
  GURL url_a("http://chromium-a.test");
  GURL url_b("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  bool a_callback_called = false;
  web::WebStatePolicyDecider::PolicyDecision a_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> b_future;
  std::unique_ptr<PolicyDeciderCapturingFakeWebState> local_web_state =
      CreateWebState();
  base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();

  web::WebStatePolicyDecider* policy_decider =
      local_web_state->policy_decider();
  ASSERT_TRUE(policy_decider);
  web::WebStateObserver* observer = local_web_state->web_state_observer();
  ASSERT_TRUE(observer);

  // Navigation A stores a pending `response_callback` on
  // `pending_main_frame_query_` while its sync check is still incomplete.
  EXPECT_TRUE(ShouldAllowRequestUrlForWebState(local_web_state.get(), url_a)
                  .ShouldAllowNavigation());
  NSURLResponse* response_a =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url_a)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  policy_decider->ShouldAllowResponse(
      response_a,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      base::BindLambdaForTesting(
          [&](web::WebStatePolicyDecider::PolicyDecision decision) {
            a_decision = decision;
            a_callback_called = true;
            local_web_state.reset();
          }));
  ASSERT_FALSE(a_callback_called);

  // Navigation B starts and redirects, moving `url_a` (with its live
  // `response_callback`) from `previous_main_frame_query_` into
  // `pending_main_frame_redirect_chain_`.
  EXPECT_TRUE(ShouldAllowRequestUrlForWebState(local_web_state.get(), url_b)
                  .ShouldAllowNavigation());
  web::FakeNavigationContext context_b;
  context_b.SetUrl(url_b);
  observer->DidRedirectNavigation(local_web_state.get(), &context_b);

  // Navigation B's response waits on the incomplete sync checks, storing its
  // `response_callback` on `pending_main_frame_query_`.
  NSURLResponse* response_b =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url_b)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  policy_decider->ShouldAllowResponse(
      response_b,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      b_future.GetCallback());
  ASSERT_FALSE(b_future.IsReady());
  ASSERT_TRUE(weak_web_state);
  ASSERT_FALSE(a_callback_called);

  // Deliver the async verdicts while sync checks remain pending. The unsafe
  // async verdict for `url_b` clears `pending_main_frame_redirect_chain_`,
  // destroying `url_a` and running its `response_callback` (which destroys
  // `local_web_state`). `b_future` must receive a plain cancellation rather
  // than an error decision.
  ASSERT_EQ(client_.async_completion_callbacks_.size(), 2u);
  client_.run_async_callbacks();

  web::WebStatePolicyDecider::PolicyDecision b_decision = b_future.Take();
  EXPECT_FALSE(weak_web_state);
  EXPECT_TRUE(a_callback_called);
  EXPECT_TRUE(a_decision.ShouldCancelNavigation());
  EXPECT_FALSE(a_decision.ShouldDisplayError());
  EXPECT_TRUE(b_decision.ShouldCancelNavigation());
  EXPECT_FALSE(b_decision.ShouldDisplayError());
  EXPECT_FALSE(client_.main_frame_cancellation_decided_called());
}

// Tests that `ShouldAllowResponse()` for an uncheckable URL (`about:blank`)
// allows the response and clears both pending and to-be-committed main frame
// state (including `to_be_committed_navigation_id_`), so a subsequent commit
// or late unsafe verdict for an earlier navigation does not reload.
TEST_P(SafeBrowsingTabHelperTest,
       UncheckableResponseClearsPendingAndToBeCommittedState) {
  GURL url_a("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL url_b("http://chromium-b.test");
  GURL about_blank("about:blank");

  // Navigation A populates `to_be_committed_redirect_chain_` and
  // `to_be_committed_navigation_id_`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  web_state_.OnNavigationStarted(&context_a);
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrl(url_a).ShouldAllowNavigation());

  // Navigation B populates `pending_main_frame_query_`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_b).ShouldAllowNavigation());

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  ASSERT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_a));
  ASSERT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_b));

  // An uncheckable response clears all uncommitted state and allows navigation.
  EXPECT_TRUE(ShouldAllowResponseUrl(about_blank).ShouldAllowNavigation());
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_a));
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_b));

  // A late unsafe verdict for A followed by A's commit must not adopt A's
  // cleared to-be-committed chain or trigger a reload.
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_a));

  navigation_manager_->AddItem(url_a, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_a = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_a);
  context_a.SetHasCommitted(true);
  context_a.SetError(nil);
  web_state_.OnNavigationFinished(&context_a);

  EXPECT_TRUE(tab_helper->GetRedirectChain().empty());
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
}

// Tests that an abandoned navigation finishing uncommitted does not clear the
// reload-on-commit flag on a newer pending query when the async unsafe verdict
// arrived pre-response and an error page commits.
TEST_P(SafeBrowsingTabHelperTest,
       AbandonedNavigationFinishKeepsNewerPendingReloadOnCommit) {
  GURL url_a("http://chromium-a.test");
  GURL url_c("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);

  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowRequestUrl(url_c).ShouldAllowNavigation());

  // Deliver async unsafe verdict for url_c while pending pre-response.
  RunSyncCallbacksThenAsyncCallbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_c));

  // Older navigation finishes uncommitted.
  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  context_a.SetHasCommitted(false);
  context_a.SetIsSameDocument(false);
  web_state_.OnNavigationFinished(&context_a);

  // The navigation fails provisionally and commits an error page, which
  // bypasses ShouldAllowResponse(); the flag on the pending query is the only
  // thing that surfaces the interstitial.
  navigation_manager_->AddItem(url_c, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item);

  web::FakeNavigationContext commit_context;
  commit_context.SetUrl(url_c);
  commit_context.SetHasCommitted(true);
  commit_context.SetError([NSError errorWithDomain:NSURLErrorDomain
                                              code:NSURLErrorCannotFindHost
                                          userInfo:nil]);
  web_state_.OnNavigationFinished(&commit_context);

  EXPECT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(url_c, last_params->url);
}

// Tests that committing a navigation whose response was allowed (populating
// `to_be_committed_redirect_chain_`) does not clear pending main frame query
// state belonging to a newer in-flight navigation, ensuring the newer
// navigation's response is blocked if it is unsafe. Intentionally omits
// `OnNavigationStarted()` to cover the unknown-owner fallback path
// (complementing
// `OverlappingNavigationCommitAdoptsOwnerChainAndKeepsNewerPendingQuery`).
TEST_P(SafeBrowsingTabHelperTest,
       ToBeCommittedChainCommitDoesNotClearNewerPendingQuery) {
  GURL url_a("http://chromium-a.test");
  GURL url_b("http://" + FakeSafeBrowsingService::kUnsafeHost);

  // Navigation A starts and response is allowed before async check completes,
  // moving `url_a` into `to_be_committed_redirect_chain_`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrl(url_a).ShouldAllowNavigation());

  // Navigation B starts, populating `pending_main_frame_query_` with `url_b`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_b).ShouldAllowNavigation());

  // Navigation A commits normally.
  navigation_manager_->AddItem(url_a, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_a = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_a);

  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  context_a.SetHasCommitted(true);
  context_a.SetError(nil);
  web_state_.OnNavigationFinished(&context_a);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_a}));

  // Run Safe Browsing checks for navigation B.
  RunSyncCallbacksThenAsyncCallbacks();

  // Navigation B's response must be cancelled and display an unsafe resource
  // error, rather than being erroneously allowed due to cleared pending state.
  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url_b);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());

  NSError* decision_error = response_decision.GetDisplayError();
  EXPECT_NSEQ(decision_error.domain, kSafeBrowsingErrorDomain);
  EXPECT_EQ(static_cast<SafeBrowsingErrorCode>(decision_error.code),
            SafeBrowsingErrorCode::kUnsafeResource);
}

// Tests that when a live unsafe verdict for a URL has already stored an unsafe
// resource in `SafeBrowsingUnsafeResourceContainer`, a subsequent stale async
// unsafe verdict for another URL records its pending decision in
// `SafeBrowsingUrlAllowList` but does not overwrite the container's stored
// resource.
TEST_P(SafeBrowsingTabHelperTest,
       StaleAsyncUnsafeVerdictDoesNotOverwritePendingUnsafeResource) {
  GURL url_x("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost + "/stale");
  GURL url_y("http://" + FakeSafeBrowsingService::kUnsafeHost + "/live");

  // Navigation to `url_x` starts; sync check passes while async check remains
  // in flight.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_x).ShouldAllowNavigation());
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrl(url_x).ShouldAllowNavigation());

  // `url_x` commits.
  navigation_manager_->AddItem(url_x, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_x = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_x);
  web::FakeNavigationContext context_x;
  context_x.SetUrl(url_x);
  context_x.SetHasCommitted(true);
  context_x.SetError(nil);
  web_state_.OnNavigationFinished(&context_x);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_x}));

  // Navigation to `url_y` starts and is identified as unsafe by sync checks.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_y).ShouldAllowNavigation());
  ASSERT_FALSE(client_.sync_completion_callbacks_.empty());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());

  // Fulfill `url_y`'s async check while leaving `url_x`'s async check pending.
  ASSERT_EQ(2u, client_.async_completion_callbacks_.size());
  auto y_async_callback = std::move(client_.async_completion_callbacks_.back());
  client_.async_completion_callbacks_.pop_back();
  std::move(y_async_callback).Run();

  // `url_y` response is blocked due to unsafe resource.
  web::WebStatePolicyDecider::PolicyDecision response_decision =
      ShouldAllowResponseUrl(url_y);
  EXPECT_TRUE(response_decision.ShouldCancelNavigation());
  EXPECT_TRUE(response_decision.ShouldDisplayError());

  // `url_y` commits an error page with a new navigation ID, clearing `url_x`
  // from the committed redirect chain and making `url_x`'s query stale.
  navigation_manager_->AddItem(url_y, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_y = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_y);
  web::FakeNavigationContext context_y;
  context_y.SetUrl(url_y);
  context_y.SetHasCommitted(true);
  context_y.SetError([NSError
      errorWithDomain:kSafeBrowsingErrorDomain
                 code:static_cast<NSInteger>(
                          SafeBrowsingErrorCode::kUnsafeResource)
             userInfo:nil]);
  ASSERT_NE(context_x.GetNavigationId(), context_y.GetNavigationId());
  web_state_.OnNavigationFinished(&context_y);

  EXPECT_TRUE(tab_helper->GetRedirectChain().empty());

  // Verify that `url_y` has stored a live main frame unsafe resource.
  SafeBrowsingUnsafeResourceContainer* container =
      SafeBrowsingUnsafeResourceContainer::FromWebState(&web_state_);
  ASSERT_TRUE(container);
  const security_interstitials::UnsafeResource* main_frame_resource =
      container->GetMainFrameUnsafeResource();
  ASSERT_TRUE(main_frame_resource);
  EXPECT_EQ(main_frame_resource->url, url_y);

  // Deliver the late async verdict for `url_x`. Because `url_x` is no longer in
  // any redirect chain or pending query, it is stale.
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_x));

  // The stored resource in the container must still refer to `url_y` and not be
  // overwritten by the stale verdict for `url_x`.
  main_frame_resource = container->GetMainFrameUnsafeResource();
  ASSERT_TRUE(main_frame_resource);
  EXPECT_EQ(main_frame_resource->url, url_y);

  // The allow list must still record the pending unsafe decision for `url_x`.
  SafeBrowsingUrlAllowList* allow_list =
      SafeBrowsingUrlAllowList::FromWebState(&web_state_);
  ASSERT_TRUE(allow_list);
  EXPECT_TRUE(allow_list->IsUnsafeNavigationDecisionPending(url_x));
}

// Tests that a bfcache back/forward navigation (which skips
// `ShouldAllowResponse()`) does not adopt a stale to-be-committed redirect
// chain left behind by an earlier uncommitted navigation whose finish was not
// observed (e.g. an opened Universal Link).
TEST_P(SafeBrowsingTabHelperTest,
       BfcacheNavigationDoesNotAdoptStaleToBeCommittedChain) {
  GURL url_x("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL url_y("http://chromium-safe.test");

  // Navigation X starts, is allowed at response time, and receives an async
  // unsafe verdict, but never finishes (e.g. an opened Universal Link).
  EXPECT_TRUE(ShouldAllowRequestUrl(url_x).ShouldAllowNavigation());
  web::FakeNavigationContext context_x;
  context_x.SetUrl(url_x);
  web_state_.OnNavigationStarted(&context_x);

  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrl(url_x).ShouldAllowNavigation());

  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_x));

  // A bfcache back navigation to Y issues `ShouldAllowRequest()` and starts,
  // then commits without calling `ShouldAllowResponse()`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_y, /*for_main_frame=*/true,
                                    ui::PAGE_TRANSITION_FORWARD_BACK)
                  .ShouldAllowNavigation());
  web::FakeNavigationContext context_y;
  context_y.SetUrl(url_y);
  context_y.SetPageTransition(ui::PAGE_TRANSITION_FORWARD_BACK);
  web_state_.OnNavigationStarted(&context_y);

  navigation_manager_->AddItem(url_y, ui::PAGE_TRANSITION_FORWARD_BACK);
  web::NavigationItem* item_y = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_y);

  context_y.SetHasCommitted(true);
  context_y.SetError(nil);
  web_state_.OnNavigationFinished(&context_y);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_y}));
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_x));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
}

// Tests that a navigation whose response was allowed and that subsequently
// fails provisionally before committing still adopts its own to-be-committed
// redirect chain and reloads when a late unsafe verdict arrives, even when a
// newer navigation has already started and populated
// `pending_main_frame_query_`.
TEST_P(SafeBrowsingTabHelperTest,
       AllowedResponseFailingBeforeCommitAdoptsOwnChainAndReloads) {
  GURL url_a("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL url_b("http://chromium-b.test");

  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  web_state_.OnNavigationStarted(&context_a);

  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrl(url_a).ShouldAllowNavigation());

  // A newer navigation B starts before A's provisional error page commits.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_b).ShouldAllowNavigation());
  web::FakeNavigationContext context_b;
  context_b.SetUrl(url_b);
  web_state_.OnNavigationStarted(&context_b);

  // Navigation A fails provisionally with the same navigation ID.
  navigation_manager_->AddItem(url_a, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_a = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_a);

  context_a.SetHasCommitted(true);
  context_a.SetError([NSError errorWithDomain:NSURLErrorDomain
                                         code:NSURLErrorNetworkConnectionLost
                                     userInfo:nil]);
  web_state_.OnNavigationFinished(&context_a);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_a}));
  // Navigation B's pending query must survive A's error page commit.
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_b));

  // A late async unsafe verdict for A arrives and triggers a reload, which
  // clears tracked queries (including B's pending query) before loading the
  // interstitial for A.
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_a));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return navigation_manager_->LoadURLWithParamsWasCalled(); }));
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(url_a, last_params->url);
  EXPECT_TRUE(tab_helper->GetRedirectChain().empty());
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_b));
}

// Tests that when navigation A's response is allowed and navigation B starts
// before A commits, A's commit adopts A's chain while preserving B's pending
// query so B can later commit its own chain.
TEST_P(SafeBrowsingTabHelperTest,
       OverlappingNavigationCommitAdoptsOwnerChainAndKeepsNewerPendingQuery) {
  GURL url_a("http://chromium-a.test");
  GURL url_b("http://chromium-b.test");

  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  web_state_.OnNavigationStarted(&context_a);

  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrl(url_a).ShouldAllowNavigation());

  // Navigation B starts while A is waiting to commit.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_b).ShouldAllowNavigation());
  web::FakeNavigationContext context_b;
  context_b.SetUrl(url_b);
  web_state_.OnNavigationStarted(&context_b);
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());

  // Navigation A commits.
  navigation_manager_->AddItem(url_a, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_a = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_a);

  context_a.SetHasCommitted(true);
  context_a.SetError(nil);
  web_state_.OnNavigationFinished(&context_a);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_a}));

  // Navigation B's response is allowed and B commits.
  EXPECT_TRUE(ShouldAllowResponseUrl(url_b).ShouldAllowNavigation());
  navigation_manager_->AddItem(url_b, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_b = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_b);

  context_b.SetHasCommitted(true);
  context_b.SetError(nil);
  web_state_.OnNavigationFinished(&context_b);

  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_b}));
  client_.run_async_callbacks();
}

// Tests that a superseded navigation finishing without committing does not
// discard the to-be-committed redirect chain owned by a newer navigation.
TEST_P(SafeBrowsingTabHelperTest,
       SupersededNonOwnerFinishDoesNotDiscardOwnerToBeCommittedChain) {
  GURL url_a("http://chromium-a.test");
  GURL url_b("http://chromium-b.test");

  // Navigation A starts.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  web_state_.OnNavigationStarted(&context_a);

  // Navigation B starts and its response is allowed.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_b).ShouldAllowNavigation());
  web::FakeNavigationContext context_b;
  context_b.SetUrl(url_b);
  web_state_.OnNavigationStarted(&context_b);

  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrl(url_b).ShouldAllowNavigation());

  // Superseded navigation A finishes without committing.
  context_a.SetHasCommitted(false);
  context_a.SetIsSameDocument(false);
  web_state_.OnNavigationFinished(&context_a);

  // Navigation B commits and should still have its to-be-committed chain.
  navigation_manager_->AddItem(url_b, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_b = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_b);

  context_b.SetHasCommitted(true);
  context_b.SetError(nil);
  web_state_.OnNavigationFinished(&context_b);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_b}));
}

// Tests that when navigation A redirects while another navigation B is in
// flight, A's response for the redirect target is attributed to A so A's commit
// adopts the full redirect chain including the redirect hop.
TEST_P(SafeBrowsingTabHelperTest,
       RedirectedNavigationAttributedToOwnerWhileOtherInFlight) {
  GURL url_a1("http://chromium-a1.test");
  GURL url_a2("http://chromium-a2.test");
  GURL url_b("http://chromium-b.test");

  // Navigation A starts at `url_a1` and redirects to `url_a2`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a1).ShouldAllowNavigation());
  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a1);
  web_state_.OnNavigationStarted(&context_a);
  RunSyncCallbacksThenAsyncCallbacks();

  EXPECT_TRUE(ShouldAllowRequestUrl(url_a2).ShouldAllowNavigation());
  context_a.SetUrl(url_a2);
  web_state_.OnNavigationRedirected(&context_a);
  RunSyncCallbacksThenAsyncCallbacks();

  // Another navigation B is in flight with a newer navigation ID.
  web::FakeNavigationContext context_b;
  context_b.SetUrl(url_b);
  web_state_.OnNavigationStarted(&context_b);

  // A's response for `url_a2` is attributed to A, and A's commit adopts
  // `{url_a1, url_a2}`.
  EXPECT_TRUE(ShouldAllowResponseUrl(url_a2).ShouldAllowNavigation());
  navigation_manager_->AddItem(url_a2, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_a = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_a);

  context_a.SetHasCommitted(true);
  context_a.SetError(nil);
  web_state_.OnNavigationFinished(&context_a);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(),
            std::vector<GURL>({url_a1, url_a2}));
}

// Tests that when `to_be_committed_redirect_chain_` has an unknown owner
// (e.g. `DidStartNavigation()` was not observed for navigation A), a newer
// navigation B that starts and finishes without committing does not discard
// A's to-be-committed chain, so A's commit still adopts it and reloads on a
// late unsafe verdict.
TEST_P(
    SafeBrowsingTabHelperTest,
    NewerInFlightNavigationFinishDoesNotDiscardUnknownOwnerToBeCommittedChain) {
  GURL url_a("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL url_b("http://chromium-b.test");

  // Navigation A's request and response are allowed without
  // `OnNavigationStarted()`, leaving `to_be_committed_navigation_id_` unset.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrl(url_a).ShouldAllowNavigation());

  // A newer navigation B starts (entering `in_flight_navigations_`) and
  // finishes without committing.
  web::FakeNavigationContext context_b;
  context_b.SetUrl(url_b);
  web_state_.OnNavigationStarted(&context_b);
  context_b.SetHasCommitted(false);
  context_b.SetIsSameDocument(false);
  web_state_.OnNavigationFinished(&context_b);

  // Navigation A commits and should still adopt its to-be-committed chain.
  navigation_manager_->AddItem(url_a, ui::PAGE_TRANSITION_LINK);
  web::NavigationItem* item_a = navigation_manager_->GetItemAtIndex(
      navigation_manager_->GetItemCount() - 1);
  navigation_manager_->SetLastCommittedItem(item_a);

  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  context_a.SetHasCommitted(true);
  context_a.SetError(nil);
  web_state_.OnNavigationFinished(&context_a);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_a}));

  // Deliver A's late async unsafe verdict and verify it triggers a reload for
  // `url_a`.
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_a));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return navigation_manager_->LoadURLWithParamsWasCalled(); }));
  auto last_params = navigation_manager_->GetLastLoadURLWithParams();
  ASSERT_TRUE(last_params.has_value());
  EXPECT_EQ(url_a, last_params->url);
}

// Tests that `in_flight_navigations_` evicts the oldest-started navigation
// once more than `kMaxInFlightNavigations` navigations have started, while
// retaining the surviving entries up to the limit.
TEST_P(SafeBrowsingTabHelperTest, EvictsOldestInFlightNavigationPastLimit) {
  std::vector<GURL> urls;
  std::vector<web::FakeNavigationContext> contexts(kMaxInFlightNavigations + 1);
  urls.reserve(kMaxInFlightNavigations + 1);
  for (size_t i = 0; i <= kMaxInFlightNavigations; ++i) {
    urls.emplace_back("http://chromium-" + base::NumberToString(i) + ".test");
    contexts[i].SetUrl(urls.back());
    web_state_.OnNavigationStarted(&contexts[i]);
  }

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  // `contexts[0]` was evicted when `contexts[kMaxInFlightNavigations]` started,
  // so allowing a response for `urls[0]` leaves
  // `to_be_committed_navigation_id_` unset and an untracked finish discards the
  // chain.
  EXPECT_TRUE(ShouldAllowRequestUrl(urls[0]).ShouldAllowNavigation());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, urls[0])
                  .ShouldAllowNavigation());
  web::FakeNavigationContext untracked_context_0;
  CancelNavigation(&untracked_context_0);
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(urls[0]));
  client_.run_async_callbacks();

  // `contexts[1]` is the oldest surviving entry and must remain tracked so
  // `urls[1]` is attributed to `contexts[1]` across an unrelated finish.
  EXPECT_TRUE(ShouldAllowRequestUrl(urls[1]).ShouldAllowNavigation());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, urls[1])
                  .ShouldAllowNavigation());
  web::FakeNavigationContext untracked_context_1;
  CancelNavigation(&untracked_context_1);
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(urls[1]));

  CommitNavigation(&contexts[1], urls[1]);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({urls[1]}));
  client_.run_async_callbacks();
}

// Tests that committing a navigation prunes earlier abandoned in-flight
// navigations from `in_flight_navigations_`.
TEST_P(SafeBrowsingTabHelperTest,
       CommitPrunesEarlierAbandonedInFlightNavigation) {
  GURL url_abandoned("http://chromium-abandoned.test");
  GURL url_committed("http://chromium-committed.test");

  web::FakeNavigationContext abandoned_context;
  abandoned_context.SetUrl(url_abandoned);
  web_state_.OnNavigationStarted(&abandoned_context);

  web::FakeNavigationContext committed_context;
  committed_context.SetUrl(url_committed);
  EXPECT_TRUE(ShouldAllowRequestUrl(url_committed).ShouldAllowNavigation());
  web_state_.OnNavigationStarted(&committed_context);
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, url_committed)
                  .ShouldAllowNavigation());
  CommitNavigation(&committed_context, url_committed);
  client_.run_async_callbacks();

  // `abandoned_context` was pruned when `committed_context` committed, so a
  // later unstarted response for `url_abandoned` has an unknown owner and is
  // discarded when an untracked navigation finishes.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_abandoned).ShouldAllowNavigation());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, url_abandoned)
                  .ShouldAllowNavigation());

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_abandoned));

  web::FakeNavigationContext untracked_context;
  CancelNavigation(&untracked_context);
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_abandoned));
  client_.run_async_callbacks();
}

// Tests that committing an earlier-started navigation preserves a later-started
// in-flight navigation in start order even when the later-started navigation
// has a smaller numeric navigation ID.
TEST_P(SafeBrowsingTabHelperTest,
       CommitPreservesLaterStartedInFlightNavigationWithSmallerId) {
  GURL url_older("http://chromium-older.test");
  GURL url_newer("http://chromium-newer.test");

  web::FakeNavigationContext context_newer;
  web::FakeNavigationContext context_older;
  ASSERT_LT(context_newer.GetNavigationId(), context_older.GetNavigationId());
  context_older.SetUrl(url_older);
  context_newer.SetUrl(url_newer);

  web_state_.OnNavigationStarted(&context_older);
  web_state_.OnNavigationStarted(&context_newer);

  EXPECT_TRUE(ShouldAllowRequestUrl(url_older).ShouldAllowNavigation());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, url_older)
                  .ShouldAllowNavigation());
  CommitNavigation(&context_older, url_older);
  client_.run_async_callbacks();

  // `context_newer` started after `context_older` and must still be tracked so
  // its response is attributed to `context_newer` despite its smaller ID.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_newer).ShouldAllowNavigation());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, url_newer)
                  .ShouldAllowNavigation());

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  web::FakeNavigationContext untracked_context;
  CancelNavigation(&untracked_context);
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_newer));

  CommitNavigation(&context_newer, url_newer);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_newer}));
  client_.run_async_callbacks();
}

// Tests that an unattributed response for a URL does not inherit an unrelated
// valid-URL in-flight navigation's ID, so that unrelated navigation finishing
// without committing does not discard the response's chain.
TEST_P(SafeBrowsingTabHelperTest,
       UnmatchedResponseDoesNotInheritUnrelatedInFlightNavigationId) {
  GURL url_a("http://chromium-a.test");
  GURL url_b("http://chromium-b.test");

  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a);
  web_state_.OnNavigationStarted(&context_a);

  EXPECT_TRUE(ShouldAllowRequestUrl(url_b).ShouldAllowNavigation());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, url_b)
                  .ShouldAllowNavigation());

  // `context_a` finishing without committing must not discard `url_b`'s
  // to-be-committed chain because `url_b` was not attributed to `context_a`.
  CancelNavigation(&context_a);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_b));

  web::FakeNavigationContext context_b;
  context_b.SetUrl(url_b);
  CommitNavigation(&context_b, url_b);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_b}));
  client_.run_async_callbacks();
}

// Tests that a response for an unannounced server redirect matches its earlier
// hop in `pending_main_frame_redirect_chain_` to attribute ownership to the
// redirecting navigation rather than a newer unrelated in-flight navigation.
TEST_P(SafeBrowsingTabHelperTest,
       UnannouncedServerRedirectResponseAttributedViaEarlierHop) {
  GURL url_a1("http://chromium-a1.test");
  GURL url_a2("http://chromium-a2.test");
  GURL url_b("http://chromium-b.test");

  EXPECT_TRUE(ShouldAllowRequestUrl(url_a1).ShouldAllowNavigation());
  web::FakeNavigationContext context_a;
  context_a.SetUrl(url_a1);
  web_state_.OnNavigationStarted(&context_a);
  client_.run_sync_callbacks();
  client_.run_async_callbacks();

  // Start an unrelated newer navigation so `in_flight_navigations_` has a newer
  // entry with a valid unrelated URL.
  web::FakeNavigationContext context_b;
  context_b.SetUrl(url_b);
  web_state_.OnNavigationStarted(&context_b);

  // Deliver a response for `url_a2` without a prior `ShouldAllowRequest()` or
  // `OnNavigationRedirected()` notification.
  NSURLResponse* response_a2 =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url_a2)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision>
      response_future;
  web_state_.ShouldAllowResponse(
      response_a2,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      response_future.GetCallback());
  ASSERT_FALSE(response_future.IsReady());
  client_.run_sync_callbacks();
  EXPECT_TRUE(response_future.Take().ShouldAllowNavigation());
  client_.run_async_callbacks();

  // Finishing `context_b` or an untracked navigation without committing must
  // not discard A's chain because `url_a2` was attributed to `context_a`.
  CancelNavigation(&context_b);
  web::FakeNavigationContext untracked_context;
  CancelNavigation(&untracked_context);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_a2));

  context_a.SetUrl(url_a2);
  CommitNavigation(&context_a, url_a2);

  EXPECT_EQ(tab_helper->GetRedirectChain(),
            std::vector<GURL>({url_a1, url_a2}));
}

// Tests that when `to_be_committed_redirect_chain_` has an unknown owner, a
// BFCache commit to a different URL does not adopt the stale chain or trigger a
// reload.
TEST_P(SafeBrowsingTabHelperTest,
       UnknownOwnerBfcacheCommitWithMismatchedUrlDropsStaleChain) {
  GURL url_a("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL url_b("http://chromium-safe.test");

  // Navigation A's request and response are allowed without
  // `OnNavigationStarted()`, leaving `to_be_committed_navigation_id_` unset.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, url_a)
                  .ShouldAllowNavigation());
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_a));

  // A BFCache back/forward commit to `url_b` skips both `ShouldAllowRequest()`
  // and `ShouldAllowResponse()`.
  web::FakeNavigationContext context_b;
  context_b.SetUrl(url_b);
  context_b.SetPageTransition(ui::PAGE_TRANSITION_FORWARD_BACK);
  web_state_.OnNavigationStarted(&context_b);
  context_b.SetError(nil);
  CommitNavigation(&context_b, url_b, ui::PAGE_TRANSITION_FORWARD_BACK);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_TRUE(tab_helper->GetRedirectChain().empty());
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_a));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
}

// Tests that when discarding `previous_main_frame_query_` in
// `ShouldAllowResponse()` re-entrantly replaces `pending_main_frame_query_`
// with a new request without destroying `WebState`, `ShouldAllowResponse()`
// cancels the stale response and leaves the new pending query intact.
TEST_P(SafeBrowsingTabHelperTest,
       DiscardedPreviousQueryReplacingPendingQueryCancelsResponse) {
  GURL url_a("http://chromium-a.test");
  GURL url_b("http://" + FakeSafeBrowsingService::kUnsafeHost);
  bool a_callback_called = false;
  web::WebStatePolicyDecider::PolicyDecision a_decision =
      web::WebStatePolicyDecider::PolicyDecision::Allow();
  base::test::TestFuture<web::WebStatePolicyDecider::PolicyDecision> b_future;
  std::unique_ptr<PolicyDeciderCapturingFakeWebState> local_web_state =
      CreateWebState();
  base::WeakPtr<web::WebState> weak_web_state = local_web_state->GetWeakPtr();

  web::WebStatePolicyDecider* policy_decider =
      local_web_state->policy_decider();
  ASSERT_TRUE(policy_decider);

  // Navigation A stores a pending `response_callback` on
  // `pending_main_frame_query_` that re-entrantly starts another request to
  // `url_b`.
  EXPECT_TRUE(ShouldAllowRequestUrlForWebState(local_web_state.get(), url_a)
                  .ShouldAllowNavigation());
  NSURLResponse* response_a =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url_a)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  policy_decider->ShouldAllowResponse(
      response_a,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      base::BindLambdaForTesting(
          [&](web::WebStatePolicyDecider::PolicyDecision decision) {
            a_decision = decision;
            a_callback_called = true;
            if (local_web_state) {
              EXPECT_TRUE(
                  ShouldAllowRequestUrlForWebState(local_web_state.get(), url_b)
                      .ShouldAllowNavigation());
            }
          }));
  ASSERT_FALSE(a_callback_called);

  // Navigation B starts, shifting `url_a` into `previous_main_frame_query_`.
  EXPECT_TRUE(ShouldAllowRequestUrlForWebState(local_web_state.get(), url_b)
                  .ShouldAllowNavigation());

  // Navigation B's response discards `previous_main_frame_query_`, running A's
  // callback which replaces `pending_main_frame_query_` with a new query for
  // `url_b` with a distinct `query_id`.
  NSURLResponse* response_b =
      [[NSURLResponse alloc] initWithURL:net::NSURLWithGURL(url_b)
                                MIMEType:@"text/html"
                   expectedContentLength:0
                        textEncodingName:nil];
  policy_decider->ShouldAllowResponse(
      response_b,
      web::WebStatePolicyDecider::ResponseInfo(/*for_main_frame=*/true),
      b_future.GetCallback());

  ASSERT_TRUE(b_future.IsReady());
  web::WebStatePolicyDecider::PolicyDecision b_decision = b_future.Take();
  EXPECT_TRUE(weak_web_state);
  EXPECT_TRUE(a_callback_called);
  EXPECT_TRUE(a_decision.ShouldCancelNavigation());
  EXPECT_FALSE(a_decision.ShouldDisplayError());
  EXPECT_TRUE(b_decision.ShouldCancelNavigation());
  EXPECT_FALSE(b_decision.ShouldDisplayError());

  // The re-entrant `url_b` pending query remains intact and receives its own
  // unsafe decision.
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  web::WebStatePolicyDecider::PolicyDecision second_b_decision =
      ShouldAllowResponseUrlForWebState(local_web_state.get(), url_b);
  EXPECT_TRUE(second_b_decision.ShouldCancelNavigation());
  EXPECT_TRUE(second_b_decision.ShouldDisplayError());
  client_.run_async_callbacks();
}

// Tests that when an untracked navigation commits,
// `OnMainFrameNavigationCommitted()` prunes in-flight entries with IDs
// smaller than or equal to the committed ID while preserving entries with
// strictly larger IDs.
TEST_P(SafeBrowsingTabHelperTest,
       UntrackedCommitPrunesOnlySmallerOrEqualInFlightNavigationIds) {
  GURL url_a("http://chromium-a.test");
  GURL url_c("http://chromium-c.test");
  GURL url_b("http://chromium-b.test");

  web::FakeNavigationContext context_a;
  web::FakeNavigationContext context_c;
  web::FakeNavigationContext context_b;
  ASSERT_LT(context_a.GetNavigationId(), context_c.GetNavigationId());
  ASSERT_LT(context_c.GetNavigationId(), context_b.GetNavigationId());
  context_a.SetUrl(url_a);
  context_c.SetUrl(url_c);
  context_b.SetUrl(url_b);

  web_state_.OnNavigationStarted(&context_a);
  web_state_.OnNavigationStarted(&context_b);

  // Commit `context_c` without calling `OnNavigationStarted(&context_c)`,
  // exercising the `entry.first <= navigation_id` pruning fallback.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_c).ShouldAllowNavigation());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, url_c)
                  .ShouldAllowNavigation());
  CommitNavigation(&context_c, url_c);
  client_.run_async_callbacks();

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);

  // `context_a` (ID < `context_c` ID) was pruned, so an unstarted response for
  // `url_a` has an unknown owner and is discarded on an untracked cancel.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a).ShouldAllowNavigation());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, url_a)
                  .ShouldAllowNavigation());
  web::FakeNavigationContext untracked_context_1;
  CancelNavigation(&untracked_context_1);
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_a));
  client_.run_async_callbacks();

  // `context_b` (ID > `context_c` ID) survived pruning, so `url_b` is still
  // attributed to `context_b` across an untracked cancel.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_b).ShouldAllowNavigation());
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, url_b)
                  .ShouldAllowNavigation());
  web::FakeNavigationContext untracked_context_2;
  CancelNavigation(&untracked_context_2);
  EXPECT_TRUE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_b));

  CommitNavigation(&context_b, url_b);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_b}));
  client_.run_async_callbacks();
}

// Tests that when `to_be_committed_redirect_chain_` has an unknown owner and
// its final URL matches a subsequent navigation's URL, a pre-response error
// page for that subsequent navigation still rejects the stale chain rather than
// adopting it and reloading the flagged earlier hop.
TEST_P(SafeBrowsingTabHelperTest,
       UnknownOwnerPreResponseErrorPageMatchingRedirectTargetDropsStaleChain) {
  GURL url_a1("http://" + FakeSafeBrowsingService::kAsyncUnsafeHost);
  GURL url_a2("http://chromium-a2.test");

  // Unstarted navigation A redirects `url_a1 -> url_a2` and is allowed at
  // response, leaving `to_be_committed_navigation_id_` unset and `url_a2` as
  // the chain's final URL.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a1).ShouldAllowNavigation());
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a2).ShouldAllowNavigation());
  SimulateMainFrameRedirect();
  ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
  EXPECT_TRUE(ShouldAllowResponseUrlForWebState(&web_state_, url_a2)
                  .ShouldAllowNavigation());
  client_.run_async_callbacks();
  ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url_a1));

  // Navigation B requests `url_a2` and commits a pre-response error page for
  // `url_a2`. Even though the URL matches `to_be_committed_redirect_chain_`'s
  // back entry, the pre-response error-page guard must commit only B's pending
  // query and discard A's chain without reloading `url_a1`.
  EXPECT_TRUE(ShouldAllowRequestUrl(url_a2).ShouldAllowNavigation());
  web::FakeNavigationContext error_context;
  error_context.SetUrl(url_a2);
  error_context.SetError([NSError errorWithDomain:NSURLErrorDomain
                                             code:NSURLErrorCannotFindHost
                                         userInfo:nil]);
  CommitNavigation(&error_context, url_a2);

  SafeBrowsingTabHelper* tab_helper =
      SafeBrowsingTabHelper::FromWebState(&web_state_);
  ASSERT_TRUE(tab_helper);
  EXPECT_EQ(tab_helper->GetRedirectChain(), std::vector<GURL>({url_a2}));
  EXPECT_FALSE(tab_helper->IsUrlInCurrentOrPendingNavigation(url_a1));
  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
}

// Tests that synchronously destroying the `WebState` from a discarded
// `pending_main_frame_redirect_chain_` query's pending `response_callback`
// during an immediate sync-unsafe `ShouldAllowResponse()` cancels the new
// response cleanly without using freed memory.
TEST_P(SafeBrowsingTabHelperTest,
       ImmediateSyncUnsafeResponseDestroyingWebStateCancelsResponse) {
  ASSERT_NO_FATAL_FAILURE(VerifySyncUnsafeRedirectClearDestroyingWebState(
      /*deliver_sync_before_response=*/true));
}

// Tests that synchronously destroying the `WebState` from a discarded
// `pending_main_frame_redirect_chain_` query's pending `response_callback`
// during `OnMainFrameUrlSyncQueryDecided()` cancels the waiting response
// callback cleanly without using freed memory.
TEST_P(SafeBrowsingTabHelperTest,
       DelayedSyncUnsafeDecisionDestroyingWebStateCancelsResponse) {
  ASSERT_NO_FATAL_FAILURE(VerifySyncUnsafeRedirectClearDestroyingWebState(
      /*deliver_sync_before_response=*/false));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SafeBrowsingTabHelperTest,
    testing::Combine(
        testing::Values(
            SafeBrowsingDecisionTimingWithAsync::kBeforeResponseAsyncDisabled,
            SafeBrowsingDecisionTimingWithAsync::kBeforeResponseAsyncEnabled,
            SafeBrowsingDecisionTimingWithAsync::kAfterResponseAsyncDisabled,
            SafeBrowsingDecisionTimingWithAsync::kAfterResponseAsyncEnabled),
        testing::Bool()));

// Fixture for the crbug.com/583175997 reproductions: an async check flags a
// main frame navigation that is then aborted without committing, and an
// unrelated navigation commits afterwards. The aborted navigation's verdict
// must not reload the unrelated document, and the unrelated document's
// redirect chain must be recorded.
class SafeBrowsingTabHelperStaleReloadTest : public SafeBrowsingTabHelperTest {
 protected:
  // Starts a main frame navigation to `url` tracked by `context`, and delivers
  // its safe sync verdict and its unsafe async verdict while no response has
  // been received, so that the flagged query is still the pending query.
  void StartNavigationFlaggedBeforeResponse(web::FakeNavigationContext* context,
                                            const GURL& url) {
    context->SetUrl(url);
    EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
    web_state_.OnNavigationStarted(context);
    client_.run_sync_callbacks();
    client_.run_async_callbacks();
    ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url));
  }

  // Starts a main frame navigation to `url` tracked by `context`, lets its
  // response be allowed by the safe sync verdict, and then delivers its unsafe
  // async verdict, so that the flagged query is in the to-be-committed
  // redirect chain.
  void StartNavigationFlaggedAfterResponse(web::FakeNavigationContext* context,
                                           const GURL& url) {
    context->SetUrl(url);
    EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
    web_state_.OnNavigationStarted(context);
    ASSERT_TRUE(PostRunSyncCallbacksAndWaitIfBeforeResponse());
    EXPECT_TRUE(ShouldAllowResponseUrl(url).ShouldAllowNavigation());
    client_.run_async_callbacks();
    ASSERT_TRUE(WaitForPendingUnsafeNavigationDecision(url));
  }

  // Simulates a main frame navigation to the safe `url` whose request and
  // response are allowed and which then commits. If `superseded_context` is
  // not null, the navigation it tracks is cancelled once the request for `url`
  // has been allowed, as happens when a new navigation supersedes a
  // provisional one.
  void LoadSafePage(const GURL& url,
                    web::FakeNavigationContext* superseded_context = nullptr) {
    web::FakeNavigationContext context;
    context.SetUrl(url);
    EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
    if (superseded_context) {
      CancelNavigation(superseded_context);
    }
    web_state_.OnNavigationStarted(&context);
    RunSyncCallbacksThenAsyncCallbacks();
    EXPECT_TRUE(ShouldAllowResponseUrl(url).ShouldAllowNavigation());
    CommitNavigation(&context, url);
  }

  // Simulates a main frame navigation to the safe `url` that fails before a
  // response is received (e.g. a DNS failure), so that the web layer commits
  // an error page for `url` reusing the failed navigation's context. If
  // `superseded_context` is not null, the navigation it tracks is cancelled
  // once the request for `url` has been allowed.
  void LoadPageFailingBeforeResponse(
      const GURL& url,
      web::FakeNavigationContext* superseded_context = nullptr) {
    web::FakeNavigationContext context;
    context.SetUrl(url);
    EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
    if (superseded_context) {
      CancelNavigation(superseded_context);
    }
    web_state_.OnNavigationStarted(&context);
    context.SetError([NSError errorWithDomain:NSURLErrorDomain
                                         code:NSURLErrorCannotFindHost
                                     userInfo:nil]);
    CommitNavigation(&context, url);
  }

  // Simulates a main frame navigation to the safe `url` whose request is
  // allowed and which then commits a document without `ShouldAllowResponse()`
  // being called for it. If `superseded_context` is not null, the navigation
  // it tracks is cancelled once the request for `url` has been allowed.
  void LoadSafePageWithoutResponse(
      const GURL& url,
      web::FakeNavigationContext* superseded_context = nullptr) {
    web::FakeNavigationContext context;
    context.SetUrl(url);
    EXPECT_TRUE(ShouldAllowRequestUrl(url).ShouldAllowNavigation());
    if (superseded_context) {
      CancelNavigation(superseded_context);
    }
    web_state_.OnNavigationStarted(&context);
    CommitNavigation(&context, url);
  }

  // Flushes any tasks already queued on the current sequence.
  void FlushPendingTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // Returns the URL of the last navigation forced through
  // `NavigationManager::LoadURLWithParams()`, or an empty URL if there was
  // none.
  GURL ForcedLoadUrl() {
    std::optional<web::NavigationManager::WebLoadParams> params =
        navigation_manager_->GetLastLoadURLWithParams();
    return params ? params->url : GURL();
  }

  SafeBrowsingTabHelper* tab_helper() {
    return SafeBrowsingTabHelper::FromWebState(&web_state_);
  }

  // The committed page that starts the navigation to `flagged_url_`.
  const GURL attacker_url_{"http://chromium.test/attacker.html"};
  // The URL flagged only by the async check, whose navigation never commits.
  const GURL flagged_url_{
      "http://" + FakeSafeBrowsingService::kAsyncUnsafeHost + "/flagged.html"};
  // The unrelated safe URL that commits after the flagged navigation was
  // aborted.
  const GURL victim_url_{"http://victim.chromium.test/bank.html"};
};

// Tests that the harness arms the designed reload: when the navigation flagged
// after its response was allowed commits, it is reloaded to show the
// interstitial. This is a control for the reproductions below.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       CommittedNavigationFlaggedAfterResponseReloads) {
  LoadSafePage(attacker_url_);
  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedAfterResponse(&flagged_context, flagged_url_));
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  CommitNavigation(&flagged_context, flagged_url_);

  EXPECT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_EQ(ForcedLoadUrl(), flagged_url_);
}

// Tests that the harness arms the designed reload: when the navigation flagged
// before any response fails and commits its own error page, it is reloaded to
// show the interstitial. This is a control for the reproductions below.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       FailedNavigationFlaggedBeforeResponseReloads) {
  LoadSafePage(attacker_url_);
  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedBeforeResponse(&flagged_context, flagged_url_));
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  flagged_context.SetError([NSError errorWithDomain:NSURLErrorDomain
                                               code:NSURLErrorCannotFindHost
                                           userInfo:nil]);
  CommitNavigation(&flagged_context, flagged_url_);

  EXPECT_TRUE(navigation_manager_->LoadURLWithParamsWasCalled());
  EXPECT_EQ(ForcedLoadUrl(), flagged_url_);
}

// Tests that when a query is flagged with `reload_on_commit` and a Safe
// Browsing error page commits, the flag is dropped and no reload occurs (even
// on a later commit).
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       SafeBrowsingErrorPageCommitDropsReloadOnCommitFlag) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedAfterResponse(&flagged_context, flagged_url_));
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  flagged_context.SetError([NSError
      errorWithDomain:kSafeBrowsingErrorDomain
                 code:static_cast<NSInteger>(
                          SafeBrowsingErrorCode::kUnsafeResource)
             userInfo:nil]);
  CommitNavigation(&flagged_context, flagged_url_);

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_TRUE(tab_helper()->GetRedirectChain().empty());

  // Verify the dropped flag does not trigger a reload on a subsequent commit.
  LoadPageFailingBeforeResponse(victim_url_);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_EQ(tab_helper()->GetRedirectChain(), std::vector<GURL>({victim_url_}));
}

// Tests that when a query is flagged with `reload_on_commit` and an
// uncheckable URL (`about:blank`) commits, the flag is dropped and no reload
// occurs (even on a later commit).
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       UncheckableUrlCommitDropsReloadOnCommitFlag) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedAfterResponse(&flagged_context, flagged_url_));
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  GURL about_blank("about:blank");
  web::FakeNavigationContext about_blank_context;
  about_blank_context.SetUrl(about_blank);
  EXPECT_TRUE(ShouldAllowRequestUrl(about_blank).ShouldAllowNavigation());
  web_state_.OnNavigationStarted(&about_blank_context);
  CommitNavigation(&about_blank_context, about_blank);

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_TRUE(tab_helper()->GetRedirectChain().empty());

  // Verify the dropped flag does not trigger a reload on a subsequent commit.
  LoadPageFailingBeforeResponse(victim_url_);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_EQ(tab_helper()->GetRedirectChain(), std::vector<GURL>({victim_url_}));
}

// Tests that when a navigation flagged before any response is stopped without
// committing, the next unrelated commit is not reloaded into the flagged URL
// and records its own redirect chain.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       StoppedNavigationFlaggedBeforeResponse) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  ASSERT_EQ(tab_helper()->GetRedirectChain(),
            std::vector<GURL>({attacker_url_}));

  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedBeforeResponse(&flagged_context, flagged_url_));
  CancelNavigation(&flagged_context);
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  LoadSafePage(victim_url_);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_EQ(tab_helper()->GetRedirectChain(), std::vector<GURL>({victim_url_}));
}

// Tests that when a navigation flagged after its response was allowed is
// stopped without committing, the next unrelated commit is not reloaded into
// the flagged URL and records its own redirect chain.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       StoppedNavigationFlaggedAfterResponse) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  ASSERT_EQ(tab_helper()->GetRedirectChain(),
            std::vector<GURL>({attacker_url_}));

  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedAfterResponse(&flagged_context, flagged_url_));
  CancelNavigation(&flagged_context);
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  LoadSafePage(victim_url_);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_EQ(tab_helper()->GetRedirectChain(), std::vector<GURL>({victim_url_}));
}

// Tests that when a navigation flagged before any response is superseded by an
// unrelated navigation, the unrelated commit is not reloaded into the flagged
// URL and records its own redirect chain.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       SupersededNavigationFlaggedBeforeResponse) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  ASSERT_EQ(tab_helper()->GetRedirectChain(),
            std::vector<GURL>({attacker_url_}));

  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedBeforeResponse(&flagged_context, flagged_url_));
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  LoadSafePage(victim_url_, &flagged_context);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_EQ(tab_helper()->GetRedirectChain(), std::vector<GURL>({victim_url_}));
}

// Tests that when a navigation flagged after its response was allowed is
// superseded by an unrelated navigation, the unrelated commit is not reloaded
// into the flagged URL and records its own redirect chain.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       SupersededNavigationFlaggedAfterResponse) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  ASSERT_EQ(tab_helper()->GetRedirectChain(),
            std::vector<GURL>({attacker_url_}));

  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedAfterResponse(&flagged_context, flagged_url_));
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  LoadSafePage(victim_url_, &flagged_context);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_EQ(tab_helper()->GetRedirectChain(), std::vector<GURL>({victim_url_}));
}

// Tests that when a navigation flagged before any response is stopped without
// committing, an unrelated navigation that fails before its response and
// commits an error page is not reloaded into the flagged URL and records its
// own redirect chain.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       StoppedNavigationFlaggedBeforeResponseThenErrorPage) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  ASSERT_EQ(tab_helper()->GetRedirectChain(),
            std::vector<GURL>({attacker_url_}));

  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedBeforeResponse(&flagged_context, flagged_url_));
  CancelNavigation(&flagged_context);
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  LoadPageFailingBeforeResponse(victim_url_);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_EQ(tab_helper()->GetRedirectChain(), std::vector<GURL>({victim_url_}));
}

// Tests that when a navigation flagged before any response is superseded by an
// unrelated navigation that fails before its response and commits an error
// page, that commit is not reloaded into the flagged URL and records its own
// redirect chain.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       SupersededNavigationFlaggedBeforeResponseThenErrorPage) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  ASSERT_EQ(tab_helper()->GetRedirectChain(),
            std::vector<GURL>({attacker_url_}));

  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedBeforeResponse(&flagged_context, flagged_url_));
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  LoadPageFailingBeforeResponse(victim_url_, &flagged_context);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_EQ(tab_helper()->GetRedirectChain(), std::vector<GURL>({victim_url_}));
}

// Tests that when a navigation flagged after its response was allowed is
// stopped without committing, an unrelated navigation that fails before its
// response and commits an error page is not reloaded into the flagged URL and
// records its own redirect chain.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       StoppedNavigationFlaggedAfterResponseThenErrorPage) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  ASSERT_EQ(tab_helper()->GetRedirectChain(),
            std::vector<GURL>({attacker_url_}));

  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedAfterResponse(&flagged_context, flagged_url_));
  CancelNavigation(&flagged_context);
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  LoadPageFailingBeforeResponse(victim_url_);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_EQ(tab_helper()->GetRedirectChain(), std::vector<GURL>({victim_url_}));
}

// Tests that when a navigation flagged after its response was allowed is
// superseded by an unrelated navigation that fails before its response and
// commits an error page, that commit is not reloaded into the flagged URL and
// records its own redirect chain.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       SupersededNavigationFlaggedAfterResponseThenErrorPage) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  ASSERT_EQ(tab_helper()->GetRedirectChain(),
            std::vector<GURL>({attacker_url_}));

  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedAfterResponse(&flagged_context, flagged_url_));
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  LoadPageFailingBeforeResponse(victim_url_, &flagged_context);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_EQ(tab_helper()->GetRedirectChain(), std::vector<GURL>({victim_url_}));
}

// Tests that when a navigation flagged after its response was allowed is
// stopped without committing, an unrelated navigation that commits without
// `ShouldAllowResponse()` being called is not reloaded into the flagged URL
// and records its own redirect chain.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       StoppedNavigationFlaggedAfterResponseThenCommitWithoutResponse) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  ASSERT_EQ(tab_helper()->GetRedirectChain(),
            std::vector<GURL>({attacker_url_}));

  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedAfterResponse(&flagged_context, flagged_url_));
  CancelNavigation(&flagged_context);
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  LoadSafePageWithoutResponse(victim_url_);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_EQ(tab_helper()->GetRedirectChain(), std::vector<GURL>({victim_url_}));
}

// Tests that when a navigation flagged after its response was allowed is
// superseded by an unrelated navigation that commits without
// `ShouldAllowResponse()` being called, that commit is not reloaded into the
// flagged URL and records its own redirect chain.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       SupersededNavigationFlaggedAfterResponseThenCommitWithoutResponse) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  ASSERT_EQ(tab_helper()->GetRedirectChain(),
            std::vector<GURL>({attacker_url_}));

  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedAfterResponse(&flagged_context, flagged_url_));
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  LoadSafePageWithoutResponse(victim_url_, &flagged_context);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_EQ(tab_helper()->GetRedirectChain(), std::vector<GURL>({victim_url_}));
}

// Tests that when a navigation flagged after its response was allowed is
// superseded by an unrelated navigation that commits without
// `ShouldAllowResponse()` being called, and the flagged navigation's
// cancellation is never reported, that commit is not reloaded into the flagged
// URL and records its own redirect chain.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       UnreportedSupersedeFlaggedAfterResponseThenCommitWithoutResponse) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  ASSERT_EQ(tab_helper()->GetRedirectChain(),
            std::vector<GURL>({attacker_url_}));

  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedAfterResponse(&flagged_context, flagged_url_));
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  LoadSafePageWithoutResponse(victim_url_);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_EQ(tab_helper()->GetRedirectChain(), std::vector<GURL>({victim_url_}));
}

// Tests that when a navigation flagged before any response is stopped without
// committing, a subsequent unrelated navigation that commits without reaching
// `ShouldAllowRequest()` (for example, an error page short-circuited by an
// earlier policy decider or a bfcache restore) does not adopt the stopped
// navigation's pending query or reload into it.
TEST_P(SafeBrowsingTabHelperStaleReloadTest,
       StoppedNavigationFlaggedBeforeResponseThenCommitWithoutRequest) {
  ASSERT_TRUE(tab_helper());
  LoadSafePage(attacker_url_);
  ASSERT_EQ(tab_helper()->GetRedirectChain(),
            std::vector<GURL>({attacker_url_}));

  web::FakeNavigationContext flagged_context;
  ASSERT_NO_FATAL_FAILURE(
      StartNavigationFlaggedBeforeResponse(&flagged_context, flagged_url_));
  CancelNavigation(&flagged_context);
  ASSERT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled());

  web::FakeNavigationContext victim_context;
  victim_context.SetUrl(victim_url_);
  victim_context.SetError([NSError errorWithDomain:NSURLErrorDomain
                                              code:NSURLErrorCannotFindHost
                                          userInfo:nil]);
  web_state_.OnNavigationStarted(&victim_context);
  CommitNavigation(&victim_context, victim_url_);
  FlushPendingTasks();

  EXPECT_FALSE(navigation_manager_->LoadURLWithParamsWasCalled())
      << "Forced navigation to " << ForcedLoadUrl();
  EXPECT_FALSE(navigation_manager_->ReloadWasCalled());
  EXPECT_TRUE(tab_helper()->GetRedirectChain().empty());
  EXPECT_FALSE(tab_helper()->IsUrlInCurrentOrPendingNavigation(flagged_url_));
}

INSTANTIATE_TEST_SUITE_P(
    All,
    SafeBrowsingTabHelperStaleReloadTest,
    testing::Combine(
        testing::Values(
            SafeBrowsingDecisionTimingWithAsync::kBeforeResponseAsyncDisabled,
            SafeBrowsingDecisionTimingWithAsync::kBeforeResponseAsyncEnabled,
            SafeBrowsingDecisionTimingWithAsync::kAfterResponseAsyncDisabled,
            SafeBrowsingDecisionTimingWithAsync::kAfterResponseAsyncEnabled),
        testing::Bool()));

using SafeBrowsingTabHelperGetCanonicalizedUrlTest = PlatformTest;

// Tests that `SafeBrowsingTabHelper::GetCanonicalizedUrl` strips trailing
// hostname dots, collapses consecutive slashes, clears fragments, and returns
// invalid URLs unchanged without crashing.
TEST_F(SafeBrowsingTabHelperGetCanonicalizedUrlTest,
       CanonicalizesValidAndInvalid) {
  EXPECT_EQ(SafeBrowsingTabHelper::GetCanonicalizedUrl(
                GURL("https://example.com.//a//b?q=1#frag")),
            GURL("https://example.com/a/b?q=1"));
  EXPECT_EQ(
      SafeBrowsingTabHelper::GetCanonicalizedUrl(GURL("https://example.com./")),
      GURL("https://example.com/"));
  EXPECT_FALSE(SafeBrowsingTabHelper::GetCanonicalizedUrl(GURL()).is_valid());
}
