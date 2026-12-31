// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/password_manager/remote_actor/remote_actor_rate_limiter.h"

#include <string>
#include <string_view>

#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/test/base/testing_profile.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_credential_sharing_policy.h"
#include "components/password_manager/core/common/remote_actor/remote_actor_features.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace password_manager {

namespace {

using ApiType = RemoteActorRateLimiter::ApiType;

void ConfigureRateLimit(base::test::ScopedFeatureList& scoped_feature_list,
                        std::string_view max_requests,
                        std::string_view window) {
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      features::kRemoteActorCredentialSharingRateLimiting,
      {{features::kRemoteActorCredentialSharingRateLimitMaxRequests.name,
        std::string(max_requests)},
       {features::kRemoteActorCredentialSharingRateLimitWindow.name,
        std::string(window)}});
}

class RemoteActorRateLimiterTest : public testing::Test {
 protected:
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

class RemoteActorRateLimiterProfileTest : public testing::Test {
 protected:
  content::BrowserTaskEnvironment task_environment_;
};

TEST_F(RemoteActorRateLimiterTest, AllowsFirstRequestAndBlocksUntilBoundary) {
  constexpr base::TimeDelta kWindow = base::Seconds(30);
  base::test::ScopedFeatureList feature_list;
  ConfigureRateLimit(feature_list, "1", "30s");
  RemoteActorRateLimiter limiter;

  EXPECT_TRUE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
  EXPECT_FALSE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));

  // Just before the window boundary, still blocked.
  task_environment_.FastForwardBy(kWindow - base::Milliseconds(1));
  EXPECT_FALSE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));

  // At the exact window boundary (`now - timestamp == window`), allowed again.
  task_environment_.FastForwardBy(base::Milliseconds(1));
  EXPECT_TRUE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
  EXPECT_FALSE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
}

TEST_F(RemoteActorRateLimiterTest, DefaultSlidingWindowWithMultipleRequests) {
  RemoteActorRateLimiter limiter;

  // Default limit is 2 requests per minute.
  // t=0s: request 1 accepted.
  EXPECT_TRUE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
  // t=20s: request 2 accepted.
  task_environment_.FastForwardBy(base::Seconds(20));
  EXPECT_TRUE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
  // t=30s: request 3 rejected (must not extend the window).
  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_FALSE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));

  // t=60s: request 1 expires, so one slot opens; request 2 still occupies the
  // other slot until t=80s.
  task_environment_.FastForwardBy(base::Seconds(30));
  EXPECT_TRUE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
  EXPECT_FALSE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));

  // t=80s: request 2 expires, opening one slot again.
  task_environment_.FastForwardBy(base::Seconds(20));
  EXPECT_TRUE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
}

TEST_F(RemoteActorRateLimiterTest, SeparateBucketsPerApiType) {
  base::test::ScopedFeatureList feature_list;
  ConfigureRateLimit(feature_list, "1", "1m");
  RemoteActorRateLimiter limiter;

  EXPECT_TRUE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
  EXPECT_FALSE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));

  // Manual authentication for the same actor uses an independent bucket.
  EXPECT_TRUE(limiter.TryAcquire(ApiType::kManualAuthentication,
                                 RemoteActorType::kGemini));
  EXPECT_FALSE(limiter.TryAcquire(ApiType::kManualAuthentication,
                                  RemoteActorType::kGemini));
}

TEST_F(RemoteActorRateLimiterTest, SeparateBucketsPerActorType) {
  base::test::ScopedFeatureList feature_list;
  ConfigureRateLimit(feature_list, "1", "1m");
  RemoteActorRateLimiter limiter;

  EXPECT_TRUE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
  EXPECT_FALSE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));

  EXPECT_TRUE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kSearch));
}

TEST_F(RemoteActorRateLimiterTest,
       DisabledFeatureAllowsAllWithoutRecordingOrClearing) {
  RemoteActorRateLimiter limiter;

  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(
        features::kRemoteActorCredentialSharingRateLimiting);
    EXPECT_TRUE(
        limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
    EXPECT_TRUE(
        limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
  }

  base::test::ScopedFeatureList one_per_minute;
  ConfigureRateLimit(one_per_minute, "1", "1m");
  EXPECT_TRUE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
  EXPECT_FALSE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));

  // Disabling on an already-exhausted bucket still allows without clearing the
  // existing timestamp.
  {
    base::test::ScopedFeatureList disabled;
    disabled.InitAndDisableFeature(
        features::kRemoteActorCredentialSharingRateLimiting);
    EXPECT_TRUE(
        limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
  }
  EXPECT_FALSE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
}

TEST_F(RemoteActorRateLimiterTest,
       NonPositiveLimitsAllowAllWithoutRecordingOrClearing) {
  RemoteActorRateLimiter limiter;
  auto try_acquire_with = [&](std::string_view max_requests,
                              std::string_view window) {
    base::test::ScopedFeatureList feature_list;
    ConfigureRateLimit(feature_list, max_requests, window);
    return limiter.TryAcquire(ApiType::kAuthentication,
                              RemoteActorType::kGemini);
  };

  EXPECT_TRUE(try_acquire_with("0", "1m"));
  EXPECT_TRUE(try_acquire_with("-5", "1m"));
  EXPECT_TRUE(try_acquire_with("1", "0s"));
  EXPECT_TRUE(try_acquire_with("1", "-10s"));

  // None of the disabled calls recorded a timestamp, so a real call succeeds.
  base::test::ScopedFeatureList one_per_minute;
  ConfigureRateLimit(one_per_minute, "1", "1m");
  EXPECT_TRUE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
  EXPECT_FALSE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));

  // Non-positive limits on an already-exhausted bucket still return true
  // without clearing the existing timestamp.
  EXPECT_TRUE(try_acquire_with("0", "1m"));
  EXPECT_TRUE(try_acquire_with("-1", "1m"));
  EXPECT_TRUE(try_acquire_with("1", "0s"));
  EXPECT_TRUE(try_acquire_with("1", "-1s"));
  EXPECT_FALSE(
      limiter.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
}

TEST_F(RemoteActorRateLimiterProfileTest, SharesStateWithinSameProfile) {
  base::test::ScopedFeatureList feature_list;
  ConfigureRateLimit(feature_list, "1", "1m");
  TestingProfile profile;

  RemoteActorRateLimiter& limiter_a =
      RemoteActorRateLimiter::GetForProfile(&profile);
  RemoteActorRateLimiter& limiter_b =
      RemoteActorRateLimiter::GetForProfile(&profile);
  EXPECT_EQ(&limiter_a, &limiter_b);

  EXPECT_TRUE(
      limiter_a.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
  EXPECT_FALSE(
      limiter_b.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
}

TEST_F(RemoteActorRateLimiterProfileTest, IsolatesSeparateProfiles) {
  base::test::ScopedFeatureList feature_list;
  ConfigureRateLimit(feature_list, "1", "1m");
  TestingProfile profile_1;
  TestingProfile profile_2;

  RemoteActorRateLimiter& limiter_1 =
      RemoteActorRateLimiter::GetForProfile(&profile_1);
  RemoteActorRateLimiter& limiter_2 =
      RemoteActorRateLimiter::GetForProfile(&profile_2);
  EXPECT_NE(&limiter_1, &limiter_2);

  EXPECT_TRUE(
      limiter_1.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
  EXPECT_TRUE(
      limiter_2.TryAcquire(ApiType::kAuthentication, RemoteActorType::kGemini));
}

TEST_F(RemoteActorRateLimiterProfileTest,
       IsolatesOffTheRecordProfileBidirectionally) {
  base::test::ScopedFeatureList feature_list;
  ConfigureRateLimit(feature_list, "1", "1m");
  TestingProfile profile;
  Profile* otr_profile =
      profile.GetPrimaryOTRProfile(/*create_if_needed=*/true);

  RemoteActorRateLimiter& regular_limiter =
      RemoteActorRateLimiter::GetForProfile(&profile);
  RemoteActorRateLimiter& otr_limiter =
      RemoteActorRateLimiter::GetForProfile(otr_profile);
  EXPECT_NE(&regular_limiter, &otr_limiter);

  // Exhausting regular profile does not affect OTR.
  EXPECT_TRUE(regular_limiter.TryAcquire(ApiType::kAuthentication,
                                         RemoteActorType::kGemini));
  EXPECT_TRUE(otr_limiter.TryAcquire(ApiType::kAuthentication,
                                     RemoteActorType::kGemini));

  // Exhausting OTR does not affect regular profile.
  EXPECT_TRUE(otr_limiter.TryAcquire(ApiType::kAuthentication,
                                     RemoteActorType::kSearch));
  EXPECT_TRUE(regular_limiter.TryAcquire(ApiType::kAuthentication,
                                         RemoteActorType::kSearch));
}

}  // namespace

}  // namespace password_manager
