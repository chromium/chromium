// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/webauthn/content/browser/immediate_request_rate_limiter.h"

#include <map>
#include <string>
#include <vector>

#include "base/strings/string_number_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "content/public/test/test_renderer_host.h"
#include "device/fido/public/features.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace webauthn {

namespace {

constexpr int kTestMaxRequestsLong = 5;
constexpr int kTestWindowSecondsLong = 60;
constexpr int kTestMaxRequestsShort = 3;
constexpr int kTestWindowSecondsShort = 5;

class ImmediateRequestRateLimiterTest
    : public content::RenderViewHostTestHarness {
 protected:
  ImmediateRequestRateLimiterTest()
      : content::RenderViewHostTestHarness(
            base::test::TaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    content::RenderViewHostTestHarness::SetUp();
    ImmediateRequestRateLimiter::Limits limits;
    limits.max_requests_long = kTestMaxRequestsLong;
    limits.window_seconds_long = kTestWindowSecondsLong;
    limits.max_requests_short = kTestMaxRequestsShort;
    limits.window_seconds_short = kTestWindowSecondsShort;
    rate_limiter_ = std::make_unique<ImmediateRequestRateLimiter>(limits);
  }

  std::unique_ptr<ImmediateRequestRateLimiter> rate_limiter_;
};

TEST_F(ImmediateRequestRateLimiterTest, BasicLimitShort) {
  NavigateAndCommit(GURL("https://example.com"));

  // First kTestMaxRequestsShort should be allowed.
  for (int i = 0; i < kTestMaxRequestsShort; ++i) {
    EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()))
        << "Request should be allowed within limit (attempt " << i + 1 << ")";
  }

  // The next request should be denied.
  EXPECT_FALSE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request should be denied after exceeding limit";

  // Advance time slightly less than the window.
  task_environment()->FastForwardBy(base::Seconds(kTestWindowSecondsShort - 1));
  EXPECT_FALSE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request should still be denied before window expires";

  // Advance time past the window. This advances to the end of the long window
  // because the previous requests will exceed the long rate limiter as well.
  task_environment()->FastForwardBy(
      base::Seconds(kTestWindowSecondsLong - kTestWindowSecondsShort + 1));
  EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request should be allowed again after window expires";
}

TEST_F(ImmediateRequestRateLimiterTest, BasicLimitLong) {
  NavigateAndCommit(GURL("https://example.com"));

  // First kTestMaxRequestsShort should be allowed.
  for (int i = 0; i < kTestMaxRequestsShort; ++i) {
    EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()))
        << "Request should be allowed within limit (attempt " << i + 1 << ")";
  }

  // Advance to the end of the short time window, and use the rest of the
  // allowed requests on the long limiter.
  task_environment()->FastForwardBy(base::Seconds(kTestWindowSecondsShort));
  for (int i = 0; i < kTestMaxRequestsLong - kTestMaxRequestsShort; ++i) {
    EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()))
        << "Request should be allowed within long time limit (attempt " << i + 1
        << ")";
  }

  // The next request should be denied.
  EXPECT_FALSE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request should be denied after exceeding limit";

  // Advance time slightly less than the window.
  task_environment()->FastForwardBy(
      base::Seconds(kTestWindowSecondsLong - kTestWindowSecondsShort - 1));
  EXPECT_FALSE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request should still be denied before window expires";

  // Advance time past the window.
  task_environment()->FastForwardBy(base::Seconds(1));
  EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request should be allowed again after window expires";
}

TEST_F(ImmediateRequestRateLimiterTest, SubdomainsShareLimit) {
  GURL url1("https://a.example.com");
  GURL url2("https://b.example.com");
  GURL url3("https://example.com");

  // Use up the limit with origin1.
  NavigateAndCommit(url1);
  for (int i = 0; i < kTestMaxRequestsShort; ++i) {
    EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()))
        << "Request for origin1 should be allowed (attempt " << i + 1 << ")";
  }

  // Next request for origin1 should fail.
  EXPECT_FALSE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request for origin1 should be denied after exceeding limit";

  // Requests for origin2 and origin3 should also fail as they share the eTLD+1.
  NavigateAndCommit(url2);
  EXPECT_FALSE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request for origin2 should be denied (shared limit)";
  NavigateAndCommit(url3);
  EXPECT_FALSE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request for origin3 should be denied (shared limit)";

  // Advance time past the window.
  task_environment()->FastForwardBy(base::Seconds(kTestWindowSecondsLong));

  // All origins should now be allowed again (up to the limit).
  NavigateAndCommit(url1);
  EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request for origin1 should be allowed after window expires";
  NavigateAndCommit(url2);
  EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request for origin2 should be allowed after window expires";
  NavigateAndCommit(url3);
  EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request for origin3 should be allowed after window expires";
}

TEST_F(ImmediateRequestRateLimiterTest, DifferentDomains) {
  GURL url_com("https://example.com");
  GURL url_org("https://example.org");

  // Use up the limit for example.com.
  NavigateAndCommit(url_com);
  for (int i = 0; i < kTestMaxRequestsShort; ++i) {
    EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()));
  }
  EXPECT_FALSE(rate_limiter_->IsRequestAllowed(*main_rfh()));

  // example.org should still have its full quota.
  NavigateAndCommit(url_org);
  for (int i = 0; i < kTestMaxRequestsShort; ++i) {
    EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()))
        << "Request for origin_org should be allowed (attempt " << i + 1 << ")";
  }
  EXPECT_FALSE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request for origin_org should be denied after exceeding its limit";
}

TEST_F(ImmediateRequestRateLimiterTest, Localhost) {
  // Localhost requests are always allowed and bypass rate limiting.
  NavigateAndCommit(GURL("http://localhost:8080"));

  for (int i = 0; i < kTestMaxRequestsShort + 5; ++i) {
    EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()))
        << "Request for localhost should always be allowed (attempt " << i + 1
        << ")";
  }

  // Advance time past the window - should still be allowed.
  task_environment()->FastForwardBy(base::Seconds(kTestWindowSecondsLong));
  EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()))
      << "Request for localhost should still be allowed after window time";
}

TEST_F(ImmediateRequestRateLimiterTest, LocalhostVariants) {
  for (const char* url : {"http://localhost.:8000", "http://sub.localhost:8080",
                          "http://sub.localhost.:8080", "http://127.0.0.1:8000",
                          "http://[::1]:8000"}) {
    SCOPED_TRACE(url);
    NavigateAndCommit(GURL(url));
    for (int i = 0; i < kTestMaxRequestsShort + 2; ++i) {
      EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()));
    }
  }
}

TEST_F(ImmediateRequestRateLimiterTest, SingleLabelHosts) {
  for (const char* url : {"https://intranet", "https://other-intranet"}) {
    SCOPED_TRACE(url);
    NavigateAndCommit(GURL(url));
    for (int i = 0; i < kTestMaxRequestsShort; ++i) {
      EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()));
    }
    EXPECT_FALSE(rate_limiter_->IsRequestAllowed(*main_rfh()));
  }
}

TEST_F(ImmediateRequestRateLimiterTest, PublicSuffixListHosts) {
  for (const char* url : {"https://co.uk", "https://github.io",
                          "https://a.github.io", "https://b.github.io"}) {
    SCOPED_TRACE(url);
    NavigateAndCommit(GURL(url));
    for (int i = 0; i < kTestMaxRequestsShort; ++i) {
      EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()));
    }
    EXPECT_FALSE(rate_limiter_->IsRequestAllowed(*main_rfh()));
  }
}

TEST_F(ImmediateRequestRateLimiterTest, MultipleTrailingDots) {
  const GURL url("https://example.com..");
  ASSERT_TRUE(url.is_valid());
  NavigateAndCommit(url);
  for (int i = 0; i < kTestMaxRequestsShort; ++i) {
    EXPECT_TRUE(rate_limiter_->IsRequestAllowed(*main_rfh()));
  }
  EXPECT_FALSE(rate_limiter_->IsRequestAllowed(*main_rfh()));
}

TEST_F(ImmediateRequestRateLimiterTest, OpaqueOrigin) {
  NavigateAndCommit(GURL("data:text/html,"));
  ASSERT_TRUE(main_rfh()->GetLastCommittedOrigin().opaque());
  EXPECT_FALSE(rate_limiter_->IsRequestAllowed(*main_rfh()));
}

}  // namespace

}  // namespace webauthn
