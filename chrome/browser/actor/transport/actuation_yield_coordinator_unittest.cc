// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/actuation_yield_coordinator.h"

#include <stdint.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/uuid.h"
#include "components/actor/core/task_id.h"
#include "components/actor/public/mojom/actor_types.mojom.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

using ObservationPolicy = ActuationYieldCoordinator::ObservationPolicy;
using StartedAct = ActuationYieldCoordinator::StartedAct;
using TryStartActResult =
    base::expected<StartedAct, ActuationYieldCoordinator::ActCallback>;

class FakePendingYieldHandler
    : public ActuationYieldCoordinator::PendingYieldHandler {
 public:
  using ResolveCallback = base::RepeatingCallback<base::OnceClosure(
      const proto::ResolveYieldRequest&)>;

  explicit FakePendingYieldHandler(
      bool accept_resolve = true,
      int* resolve_count = nullptr,
      std::optional<proto::ResolveYieldRequest>* last_request = nullptr,
      bool* destroyed = nullptr,
      int* cancel_count = nullptr,
      base::OnceClosure on_cancel = base::OnceClosure())
      : accept_resolve_(accept_resolve),
        resolve_count_(resolve_count),
        last_request_(last_request),
        destroyed_(destroyed),
        cancel_count_(cancel_count),
        on_cancel_(std::move(on_cancel)) {}

  explicit FakePendingYieldHandler(ResolveCallback on_resolve,
                                   bool* destroyed = nullptr,
                                   int* cancel_count = nullptr)
      : on_resolve_(std::move(on_resolve)),
        destroyed_(destroyed),
        cancel_count_(cancel_count) {}

  ~FakePendingYieldHandler() override {
    if (destroyed_) {
      *destroyed_ = true;
    }
  }

  base::OnceClosure Resolve(
      const proto::ResolveYieldRequest& request) override {
    if (resolve_count_) {
      ++(*resolve_count_);
    }
    if (last_request_) {
      *last_request_ = request;
    }
    if (on_resolve_) {
      return on_resolve_.Run(request);
    }
    return accept_resolve_ ? base::DoNothing() : base::OnceClosure();
  }

  void Cancel() override {
    if (cancel_count_) {
      ++(*cancel_count_);
    }
    if (on_cancel_) {
      std::move(on_cancel_).Run();
    }
  }

 private:
  bool accept_resolve_ = true;
  ResolveCallback on_resolve_;
  raw_ptr<int> resolve_count_ = nullptr;
  raw_ptr<std::optional<proto::ResolveYieldRequest>> last_request_ = nullptr;
  raw_ptr<bool> destroyed_ = nullptr;
  raw_ptr<int> cancel_count_ = nullptr;
  base::OnceClosure on_cancel_;
};

class OnDestroyHandler final
    : public ActuationYieldCoordinator::PendingYieldHandler {
 public:
  explicit OnDestroyHandler(base::OnceClosure on_destroy)
      : on_destroy_(std::move(on_destroy)) {}
  ~OnDestroyHandler() override {
    if (on_destroy_) {
      std::move(on_destroy_).Run();
    }
  }
  base::OnceClosure Resolve(const proto::ResolveYieldRequest&) override {
    return base::OnceClosure();
  }
  void Cancel() override {}

 private:
  base::OnceClosure on_destroy_;
};

auto MakeOkResponseBuilder(
    std::optional<proto::ObservationConfig::ObservationLevel>* recorded_level =
        nullptr,
    int* build_count = nullptr) {
  return [recorded_level,
          build_count](const proto::ObservationConfig* observation_config) {
    if (build_count) {
      ++(*build_count);
    }
    if (recorded_level) {
      *recorded_level = observation_config
                            ? std::optional(observation_config->level())
                            : std::nullopt;
    }
    proto::PerformActionsResponse response;
    response.set_status(proto::PerformActionsResponse::STATUS_OK);
    return response;
  };
}

class ActuationYieldCoordinatorTest : public testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  ActuationYieldCoordinator coordinator_;
};

TEST_F(ActuationYieldCoordinatorTest, TryStartActTracksAndCompletesAct) {
  constexpr TaskId kTaskId(7);
  proto::ObservationConfig none_config;
  none_config.set_level(proto::ObservationConfig::OBSERVATION_LEVEL_NONE);

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, &none_config, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());
  EXPECT_EQ(coordinator_.GetActiveActGeneration(kTaskId),
            started->generation());

  ObservationPolicy policy =
      coordinator_.GetObservationPolicyForAct(kTaskId, started->generation());
  EXPECT_FALSE(policy.skip_observations);
  ASSERT_TRUE(policy.config.has_value());
  EXPECT_EQ(policy.config->level(),
            proto::ObservationConfig::OBSERVATION_LEVEL_NONE);

  std::optional<proto::ObservationConfig::ObservationLevel> recorded_level;
  coordinator_.CompleteAct(std::move(*started),
                           MakeOkResponseBuilder(&recorded_level));
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_EQ(recorded_level, proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  EXPECT_FALSE(coordinator_.GetActiveActGeneration(kTaskId).has_value());
}

TEST_F(ActuationYieldCoordinatorTest,
       TryStartActRejectsOverlapAndReturnsCallback) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> first_future;
  TryStartActResult first =
      coordinator_.TryStartAct(kTaskId, nullptr, first_future.GetCallback());
  ASSERT_TRUE(first.has_value());

  base::test::TestFuture<proto::PerformActionsResponse> overlap_future;
  TryStartActResult overlap =
      coordinator_.TryStartAct(kTaskId, nullptr, overlap_future.GetCallback());
  ASSERT_FALSE(overlap.has_value());
  EXPECT_TRUE(overlap.error());
  EXPECT_FALSE(overlap_future.IsReady());

  coordinator_.CompleteAct(std::move(*first), MakeOkResponseBuilder());
  EXPECT_EQ(first_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);

  TryStartActResult second =
      coordinator_.TryStartAct(kTaskId, nullptr, std::move(overlap.error()));
  ASSERT_TRUE(second.has_value());
  std::optional<proto::ObservationConfig::ObservationLevel> recorded_level;
  coordinator_.CompleteAct(std::move(*second),
                           MakeOkResponseBuilder(&recorded_level));
  EXPECT_EQ(overlap_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_FALSE(recorded_level.has_value());
}

TEST_F(ActuationYieldCoordinatorTest,
       DroppedStartedActFailsPendingActAndAllowsNewAct) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> first_future;
  {
    TryStartActResult first =
        coordinator_.TryStartAct(kTaskId, nullptr, first_future.GetCallback());
    ASSERT_TRUE(first.has_value());
  }

  ASSERT_TRUE(first_future.IsReady());
  EXPECT_EQ(first_future.Get().status(),
            proto::PerformActionsResponse::STATUS_TASK_CANCELLED);
  EXPECT_EQ(first_future.Get().action_status_code(),
            static_cast<int32_t>(mojom::ActionResultCode::kActionsCancelled));
  EXPECT_FALSE(coordinator_.GetActiveActGeneration(kTaskId).has_value());

  base::test::TestFuture<proto::PerformActionsResponse> second_future;
  TryStartActResult second =
      coordinator_.TryStartAct(kTaskId, nullptr, second_future.GetCallback());
  ASSERT_TRUE(second.has_value());
  coordinator_.CompleteAct(std::move(*second), MakeOkResponseBuilder());
  EXPECT_EQ(second_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(ActuationYieldCoordinatorTest,
       DroppedStartedActWhileResolvePendingFailsResolve) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  {
    TryStartActResult started =
        coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
    ASSERT_TRUE(started.has_value());
    ASSERT_TRUE(coordinator_.BeginYield(
        kTaskId, started->generation(), proto::UserYield(),
        base::Time::Now() + base::Minutes(5),
        std::make_unique<FakePendingYieldHandler>()));

    proto::ResolveYieldRequest request;
    request.set_yield_id(act_future.Get().user_yield().yield_id());
    coordinator_.ResolveYield(kTaskId, request, resolve_future.GetCallback());
    EXPECT_FALSE(resolve_future.IsReady());
  }

  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_TASK_CANCELLED);
  EXPECT_EQ(resolve_future.Get().perform_actions().action_status_code(),
            static_cast<int32_t>(mojom::ActionResultCode::kActionsCancelled));
  EXPECT_FALSE(coordinator_.GetActiveActGeneration(kTaskId).has_value());
}

TEST_F(ActuationYieldCoordinatorTest,
       StaleGenerationBeginYieldAndGetObservationPolicyAreNoOps) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> first_future;
  TryStartActResult first =
      coordinator_.TryStartAct(kTaskId, nullptr, first_future.GetCallback());
  ASSERT_TRUE(first.has_value());
  const uint64_t first_generation = first->generation();
  coordinator_.CompleteAct(std::move(*first), MakeOkResponseBuilder());

  base::test::TestFuture<proto::PerformActionsResponse> second_future;
  TryStartActResult second =
      coordinator_.TryStartAct(kTaskId, nullptr, second_future.GetCallback());
  ASSERT_TRUE(second.has_value());

  EXPECT_FALSE(
      coordinator_.BeginYield(kTaskId, first_generation, proto::UserYield(),
                              base::Time::Now() + base::Minutes(5),
                              std::make_unique<FakePendingYieldHandler>()));
  EXPECT_TRUE(coordinator_.GetObservationPolicyForAct(kTaskId, first_generation)
                  .skip_observations);
  EXPECT_FALSE(second_future.IsReady());
  EXPECT_EQ(coordinator_.GetActiveActGeneration(kTaskId), second->generation());

  coordinator_.CompleteAct(std::move(*second), MakeOkResponseBuilder());
  EXPECT_EQ(second_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(ActuationYieldCoordinatorTest, BeginYieldRejectsNullDeadline) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  EXPECT_FALSE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(), base::Time(),
      std::make_unique<FakePendingYieldHandler>()));
  EXPECT_FALSE(act_future.IsReady());

  coordinator_.CompleteAct(std::move(*started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest, BeginYieldRejectsMinDeadline) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  EXPECT_FALSE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(), base::Time::Min(),
      std::make_unique<FakePendingYieldHandler>()));
  EXPECT_FALSE(act_future.IsReady());

  coordinator_.CompleteAct(std::move(*started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest, BeginYieldRejectsAlreadyExpiredDeadline) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  EXPECT_FALSE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(), base::Time::Now(),
      std::make_unique<FakePendingYieldHandler>()));
  EXPECT_FALSE(act_future.IsReady());

  coordinator_.CompleteAct(std::move(*started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest, BeginYieldRejectsSubSecondDeadline) {
  constexpr TaskId kTaskId(7);
  const base::Time initial_now = base::Time::Now();
  const base::Time whole_sec = base::Time::FromSecondsSinceUnixEpoch(
      (initial_now - base::Time::UnixEpoch()).InSeconds());
  task_environment_.AdvanceClock(base::Seconds(1) - (initial_now - whole_sec) +
                                 base::Milliseconds(200));

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  EXPECT_FALSE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Milliseconds(500),
      std::make_unique<FakePendingYieldHandler>()));
  EXPECT_FALSE(act_future.IsReady());

  coordinator_.CompleteAct(std::move(*started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest, BeginYieldPreservesExactUncappedExpiry) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  const base::Time deadline = base::Time::Now() + base::Minutes(5);
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(), deadline,
      std::make_unique<FakePendingYieldHandler>()));
  EXPECT_EQ(act_future.Get().user_yield().expiration_timestamp_sec(),
            (deadline - base::Time::UnixEpoch()).InSeconds());

  coordinator_.CompleteAct(std::move(*started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest, BeginYieldCapsDeadlineAt24Hours) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  const base::Time now = base::Time::Now();
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(), now + base::Hours(48),
      std::make_unique<FakePendingYieldHandler>()));
  const int64_t expected_cap_sec =
      (now + base::Hours(24) - base::Time::UnixEpoch()).InSeconds();
  EXPECT_EQ(act_future.Get().user_yield().expiration_timestamp_sec(),
            expected_cap_sec);

  coordinator_.CompleteAct(std::move(*started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest, BeginYieldCapsMaxDeadlineAt24Hours) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  const base::Time now = base::Time::Now();
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(), base::Time::Max(),
      std::make_unique<FakePendingYieldHandler>()));
  const int64_t expected_cap_sec =
      (now + base::Hours(24) - base::Time::UnixEpoch()).InSeconds();
  EXPECT_EQ(act_future.Get().user_yield().expiration_timestamp_sec(),
            expected_cap_sec);

  coordinator_.CompleteAct(std::move(*started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest, YieldAndResolveUpdatesObservationConfig) {
  constexpr TaskId kTaskId(7);
  proto::ObservationConfig none_config;
  none_config.set_level(proto::ObservationConfig::OBSERVATION_LEVEL_NONE);

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, &none_config, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  int resolve_count = 0;
  std::optional<proto::ResolveYieldRequest> last_request;
  proto::UserYield user_yield;
  user_yield.mutable_credential_selection()
      ->mutable_tab_context_item()
      ->set_container_id("container-1");
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), std::move(user_yield),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/true, &resolve_count, &last_request)));

  ASSERT_TRUE(act_future.IsReady());
  const proto::PerformActionsResponse& yielded = act_future.Get();
  EXPECT_EQ(yielded.status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);
  const std::string yield_id = yielded.user_yield().yield_id();
  EXPECT_TRUE(base::Uuid::ParseLowercase(yield_id).is_valid());
  EXPECT_EQ(yielded.user_yield()
                .credential_selection()
                .tab_context_item()
                .container_id(),
            "container-1");
  EXPECT_FALSE(coordinator_.GetActiveActGeneration(kTaskId).has_value());
  EXPECT_TRUE(
      coordinator_.GetObservationPolicyForAct(kTaskId, started->generation())
          .skip_observations);

  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(yield_id);
  resolve_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
  resolve_request.mutable_credential_selection()->set_opaque_choice_id(
      "choice-1");
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator_.ResolveYield(kTaskId, resolve_request,
                            resolve_future.GetCallback());
  EXPECT_FALSE(resolve_future.IsReady());
  EXPECT_EQ(resolve_count, 1);
  ASSERT_TRUE(last_request.has_value());
  EXPECT_EQ(last_request->credential_selection().opaque_choice_id(),
            "choice-1");

  ObservationPolicy resolved_policy =
      coordinator_.GetObservationPolicyForAct(kTaskId, started->generation());
  EXPECT_FALSE(resolved_policy.skip_observations);
  ASSERT_TRUE(resolved_policy.config.has_value());
  EXPECT_EQ(resolved_policy.config->level(),
            proto::ObservationConfig::OBSERVATION_LEVEL_FULL);

  std::optional<proto::ObservationConfig::ObservationLevel> built_level;
  coordinator_.CompleteAct(std::move(*started),
                           MakeOkResponseBuilder(&built_level));
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_EQ(built_level, proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
}

TEST_F(ActuationYieldCoordinatorTest, ResolveYieldRejectsWhenNoActInFlight) {
  proto::ResolveYieldRequest request;
  request.set_yield_id("yield-1");
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator_.ResolveYield(TaskId(7), request, resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
}

TEST_F(ActuationYieldCoordinatorTest,
       ResolveYieldRejectsWrongYieldIdWithoutDisturbingPendingYield) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  int resolve_count = 0;
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(/*accept_resolve=*/true,
                                                &resolve_count)));
  const std::string yield_id = act_future.Get().user_yield().yield_id();

  proto::ResolveYieldRequest wrong_request;
  wrong_request.set_yield_id("wrong-yield-id");
  base::test::TestFuture<proto::ResolveYieldResponse> wrong_future;
  coordinator_.ResolveYield(kTaskId, wrong_request, wrong_future.GetCallback());
  ASSERT_TRUE(wrong_future.IsReady());
  EXPECT_EQ(wrong_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  EXPECT_EQ(resolve_count, 0);

  proto::ResolveYieldRequest valid_request;
  valid_request.set_yield_id(yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> valid_future;
  coordinator_.ResolveYield(kTaskId, valid_request, valid_future.GetCallback());
  EXPECT_EQ(resolve_count, 1);

  coordinator_.CompleteAct(std::move(*started), MakeOkResponseBuilder());
  EXPECT_EQ(valid_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
}

TEST_F(ActuationYieldCoordinatorTest,
       ExpiredResolveCancelsHandlerRepliesImmediatelyAndSkipsObservations) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  int resolve_count = 0;
  int cancel_count = 0;
  bool handler_destroyed = false;
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/true, &resolve_count, nullptr, &handler_destroyed,
          &cancel_count)));
  const std::string yield_id = act_future.Get().user_yield().yield_id();

  task_environment_.AdvanceClock(base::Minutes(5));

  proto::ResolveYieldRequest request;
  request.set_yield_id(yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator_.ResolveYield(kTaskId, request, resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  EXPECT_EQ(resolve_count, 0);
  EXPECT_EQ(cancel_count, 1);
  EXPECT_TRUE(handler_destroyed);
  EXPECT_FALSE(coordinator_.GetActiveActGeneration(kTaskId).has_value());
  EXPECT_TRUE(
      coordinator_.GetObservationPolicyForAct(kTaskId, started->generation())
          .skip_observations);

  // While the cancelled batch is still draining, overlapping TryStartAct()
  // calls for the same task continue to be rejected.
  base::test::TestFuture<proto::PerformActionsResponse> overlap_future;
  TryStartActResult overlap =
      coordinator_.TryStartAct(kTaskId, nullptr, overlap_future.GetCallback());
  ASSERT_FALSE(overlap.has_value());
  EXPECT_FALSE(overlap.error().is_null());

  int build_count = 0;
  coordinator_.CompleteAct(std::move(*started),
                           MakeOkResponseBuilder(nullptr, &build_count));
  EXPECT_EQ(build_count, 0);

  base::test::TestFuture<proto::PerformActionsResponse> next_act_future;
  TryStartActResult next_started =
      coordinator_.TryStartAct(kTaskId, nullptr, next_act_future.GetCallback());
  ASSERT_TRUE(next_started.has_value());
  coordinator_.CompleteAct(std::move(*next_started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest,
       RejectedResolvePreservesPendingYieldForRetry) {
  constexpr TaskId kTaskId(7);
  proto::ObservationConfig none_config;
  none_config.set_level(proto::ObservationConfig::OBSERVATION_LEVEL_NONE);

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, &none_config, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  int resolve_count = 0;
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(base::BindLambdaForTesting(
          [&resolve_count](
              const proto::ResolveYieldRequest& req) -> base::OnceClosure {
            ++resolve_count;
            return req.credential_selection().opaque_choice_id() ==
                           "valid-choice"
                       ? base::DoNothing()
                       : base::OnceClosure();
          }))));
  const std::string yield_id = act_future.Get().user_yield().yield_id();

  proto::ResolveYieldRequest bad_request;
  bad_request.set_yield_id(yield_id);
  bad_request.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_FULL);
  bad_request.mutable_credential_selection()->set_opaque_choice_id("bad");
  base::test::TestFuture<proto::ResolveYieldResponse> bad_future;
  coordinator_.ResolveYield(kTaskId, bad_request, bad_future.GetCallback());
  ASSERT_TRUE(bad_future.IsReady());
  EXPECT_EQ(resolve_count, 1);
  EXPECT_EQ(bad_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_INVALID_ANSWER);
  EXPECT_TRUE(
      coordinator_.GetObservationPolicyForAct(kTaskId, started->generation())
          .skip_observations);

  proto::ResolveYieldRequest good_request;
  good_request.set_yield_id(yield_id);
  good_request.mutable_credential_selection()->set_opaque_choice_id(
      "valid-choice");
  base::test::TestFuture<proto::ResolveYieldResponse> good_future;
  coordinator_.ResolveYield(kTaskId, good_request, good_future.GetCallback());
  EXPECT_FALSE(good_future.IsReady());
  EXPECT_EQ(resolve_count, 2);

  ObservationPolicy policy =
      coordinator_.GetObservationPolicyForAct(kTaskId, started->generation());
  EXPECT_FALSE(policy.skip_observations);
  EXPECT_FALSE(policy.config.has_value());

  coordinator_.CompleteAct(std::move(*started), MakeOkResponseBuilder());
  ASSERT_TRUE(good_future.IsReady());
  EXPECT_EQ(good_future.Get().status(), proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(good_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(ActuationYieldCoordinatorTest,
       NestedYieldCompletesFirstResolveWithYieldedStatus) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>()));
  const std::string first_yield_id = act_future.Get().user_yield().yield_id();

  proto::ResolveYieldRequest first_resolve;
  first_resolve.set_yield_id(first_yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> first_resolve_future;
  coordinator_.ResolveYield(kTaskId, first_resolve,
                            first_resolve_future.GetCallback());
  EXPECT_FALSE(first_resolve_future.IsReady());

  ObservationPolicy default_policy =
      coordinator_.GetObservationPolicyForAct(kTaskId, started->generation());
  EXPECT_FALSE(default_policy.skip_observations);
  EXPECT_FALSE(default_policy.config.has_value());

  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>()));
  ASSERT_TRUE(first_resolve_future.IsReady());
  EXPECT_EQ(first_resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(first_resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);
  const std::string second_yield_id =
      first_resolve_future.Get().perform_actions().user_yield().yield_id();
  EXPECT_NE(second_yield_id, first_yield_id);

  proto::ResolveYieldRequest second_resolve;
  second_resolve.set_yield_id(second_yield_id);
  second_resolve.mutable_observation_config()->set_level(
      proto::ObservationConfig::OBSERVATION_LEVEL_NONE);
  base::test::TestFuture<proto::ResolveYieldResponse> second_resolve_future;
  coordinator_.ResolveYield(kTaskId, second_resolve,
                            second_resolve_future.GetCallback());
  coordinator_.CompleteAct(std::move(*started), MakeOkResponseBuilder());
  ASSERT_TRUE(second_resolve_future.IsReady());
  EXPECT_EQ(second_resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(second_resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(ActuationYieldCoordinatorTest,
       CompleteActWhileYieldedDestroysHandlerWithoutBuildingResponse) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  bool destroyed = false;
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/true, nullptr, nullptr, &destroyed)));
  const std::string yield_id = act_future.Get().user_yield().yield_id();
  EXPECT_FALSE(destroyed);

  int build_count = 0;
  coordinator_.CompleteAct(std::move(*started),
                           MakeOkResponseBuilder(nullptr, &build_count));
  EXPECT_TRUE(destroyed);
  EXPECT_EQ(build_count, 0);

  proto::ResolveYieldRequest request;
  request.set_yield_id(yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator_.ResolveYield(kTaskId, request, resolve_future.GetCallback());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
}

TEST_F(ActuationYieldCoordinatorTest, ResolveSynchronouslyCallingCompleteAct) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(base::BindLambdaForTesting(
          [this,
           &started](const proto::ResolveYieldRequest&) -> base::OnceClosure {
            return base::BindLambdaForTesting([this, &started]() {
              coordinator_.CompleteAct(std::move(*started),
                                       MakeOkResponseBuilder());
            });
          }))));

  proto::ResolveYieldRequest request;
  request.set_yield_id(act_future.Get().user_yield().yield_id());
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator_.ResolveYield(kTaskId, request, resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_FALSE(coordinator_.GetActiveActGeneration(kTaskId).has_value());
}

TEST_F(ActuationYieldCoordinatorTest, ResolveSynchronouslyCallingBeginYield) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());
  const uint64_t generation = started->generation();

  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, generation, proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(base::BindLambdaForTesting(
          [this, kTaskId,
           generation](const proto::ResolveYieldRequest&) -> base::OnceClosure {
            return base::BindLambdaForTesting([this, kTaskId, generation]() {
              EXPECT_TRUE(coordinator_.BeginYield(
                  kTaskId, generation, proto::UserYield(),
                  base::Time::Now() + base::Minutes(5),
                  std::make_unique<FakePendingYieldHandler>()));
            });
          }))));

  proto::ResolveYieldRequest first_request;
  first_request.set_yield_id(act_future.Get().user_yield().yield_id());
  base::test::TestFuture<proto::ResolveYieldResponse> first_resolve_future;
  coordinator_.ResolveYield(kTaskId, first_request,
                            first_resolve_future.GetCallback());
  ASSERT_TRUE(first_resolve_future.IsReady());
  EXPECT_EQ(first_resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(first_resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);

  proto::ResolveYieldRequest second_request;
  second_request.set_yield_id(
      first_resolve_future.Get().perform_actions().user_yield().yield_id());
  base::test::TestFuture<proto::ResolveYieldResponse> second_resolve_future;
  coordinator_.ResolveYield(kTaskId, second_request,
                            second_resolve_future.GetCallback());
  coordinator_.CompleteAct(std::move(*started), MakeOkResponseBuilder());
  EXPECT_EQ(second_resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(second_resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
}

TEST_F(ActuationYieldCoordinatorTest, CoordinatorDestroyedInsideResolve) {
  constexpr TaskId kTaskId(7);
  auto local_coordinator = std::make_unique<ActuationYieldCoordinator>();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started = local_coordinator->TryStartAct(
      kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  bool handler_destroyed = false;
  ASSERT_TRUE(local_coordinator->BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(
          base::BindLambdaForTesting(
              [&local_coordinator](
                  const proto::ResolveYieldRequest&) -> base::OnceClosure {
                local_coordinator.reset();
                return base::OnceClosure();
              }),
          &handler_destroyed)));

  proto::ResolveYieldRequest request;
  request.set_yield_id(act_future.Get().user_yield().yield_id());
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  local_coordinator->ResolveYield(kTaskId, request,
                                  resolve_future.GetCallback());
  EXPECT_EQ(local_coordinator, nullptr);
  EXPECT_TRUE(handler_destroyed);
  EXPECT_FALSE(resolve_future.IsReady());
}

TEST_F(ActuationYieldCoordinatorTest,
       TimerExpiryCancelsHandlerAndSkipsObservations) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  int resolve_count = 0;
  int cancel_count = 0;
  bool handler_destroyed = false;
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Seconds(10),
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/true, &resolve_count, nullptr, &handler_destroyed,
          &cancel_count)));
  const std::string yield_id = act_future.Get().user_yield().yield_id();

  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(resolve_count, 0);
  EXPECT_EQ(cancel_count, 1);
  EXPECT_TRUE(handler_destroyed);
  EXPECT_TRUE(
      coordinator_.GetObservationPolicyForAct(kTaskId, started->generation())
          .skip_observations);

  proto::ResolveYieldRequest request;
  request.set_yield_id(yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator_.ResolveYield(kTaskId, request, resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);

  int build_count = 0;
  coordinator_.CompleteAct(std::move(*started),
                           MakeOkResponseBuilder(nullptr, &build_count));
  EXPECT_EQ(build_count, 0);
}

TEST_F(ActuationYieldCoordinatorTest,
       TimerExpiryHandlesSynchronousCompleteActInCancel) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());
  const uint64_t generation = started->generation();

  bool saw_skip_observations = false;
  int build_count = 0;
  bool handler_destroyed = false;
  int cancel_count = 0;
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, generation, proto::UserYield(),
      base::Time::Now() + base::Seconds(10),
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/true, nullptr, nullptr, &handler_destroyed,
          &cancel_count,
          base::BindLambdaForTesting([this, kTaskId, generation, &started,
                                      &saw_skip_observations, &build_count]() {
            saw_skip_observations =
                coordinator_.GetObservationPolicyForAct(kTaskId, generation)
                    .skip_observations;
            coordinator_.CompleteAct(
                std::move(*started),
                MakeOkResponseBuilder(nullptr, &build_count));
          }))));

  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(cancel_count, 1);
  EXPECT_TRUE(handler_destroyed);
  EXPECT_TRUE(saw_skip_observations);
  EXPECT_EQ(build_count, 0);

  base::test::TestFuture<proto::PerformActionsResponse> next_act_future;
  TryStartActResult next_started =
      coordinator_.TryStartAct(kTaskId, nullptr, next_act_future.GetCallback());
  ASSERT_TRUE(next_started.has_value());
  coordinator_.CompleteAct(std::move(*next_started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest,
       TimerExpiryHandlesSynchronousDropStartedActInCancel) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());
  std::optional<StartedAct> started_opt = std::move(*started);
  const uint64_t generation = started_opt->generation();

  bool handler_destroyed = false;
  int cancel_count = 0;
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, generation, proto::UserYield(),
      base::Time::Now() + base::Seconds(10),
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/true, nullptr, nullptr, &handler_destroyed,
          &cancel_count, base::BindLambdaForTesting([&started_opt]() {
            started_opt.reset();
          }))));

  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(cancel_count, 1);
  EXPECT_TRUE(handler_destroyed);

  base::test::TestFuture<proto::PerformActionsResponse> next_act_future;
  TryStartActResult next_started =
      coordinator_.TryStartAct(kTaskId, nullptr, next_act_future.GetCallback());
  ASSERT_TRUE(next_started.has_value());
  coordinator_.CompleteAct(std::move(*next_started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest,
       TimerExpiryHandlesCoordinatorDestructionInCancel) {
  constexpr TaskId kTaskId(7);
  auto local_coordinator = std::make_unique<ActuationYieldCoordinator>();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started = local_coordinator->TryStartAct(
      kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  bool handler_destroyed = false;
  int cancel_count = 0;
  ASSERT_TRUE(local_coordinator->BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Seconds(10),
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/true, nullptr, nullptr, &handler_destroyed,
          &cancel_count, base::BindLambdaForTesting([&local_coordinator]() {
            local_coordinator.reset();
          }))));

  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(local_coordinator, nullptr);
  EXPECT_EQ(cancel_count, 1);
  EXPECT_TRUE(handler_destroyed);
}

TEST_F(ActuationYieldCoordinatorTest,
       ExpiredResolveHandlesSynchronousCompleteActInCancel) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());
  const uint64_t generation = started->generation();

  bool saw_skip_observations = false;
  int build_count = 0;
  bool handler_destroyed = false;
  int cancel_count = 0;
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, generation, proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/true, nullptr, nullptr, &handler_destroyed,
          &cancel_count,
          base::BindLambdaForTesting([this, kTaskId, generation, &started,
                                      &saw_skip_observations, &build_count]() {
            saw_skip_observations =
                coordinator_.GetObservationPolicyForAct(kTaskId, generation)
                    .skip_observations;
            coordinator_.CompleteAct(
                std::move(*started),
                MakeOkResponseBuilder(nullptr, &build_count));
          }))));
  task_environment_.AdvanceClock(base::Minutes(5));

  proto::ResolveYieldRequest request;
  request.set_yield_id(act_future.Get().user_yield().yield_id());
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator_.ResolveYield(kTaskId, request, resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  EXPECT_EQ(cancel_count, 1);
  EXPECT_TRUE(handler_destroyed);
  EXPECT_TRUE(saw_skip_observations);
  EXPECT_EQ(build_count, 0);

  base::test::TestFuture<proto::PerformActionsResponse> next_act_future;
  TryStartActResult next_started =
      coordinator_.TryStartAct(kTaskId, nullptr, next_act_future.GetCallback());
  ASSERT_TRUE(next_started.has_value());
  coordinator_.CompleteAct(std::move(*next_started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest,
       ExpiredResolveHandlesSynchronousDropStartedActInCancel) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());
  std::optional<StartedAct> started_opt = std::move(*started);
  const uint64_t generation = started_opt->generation();

  bool handler_destroyed = false;
  int cancel_count = 0;
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, generation, proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/true, nullptr, nullptr, &handler_destroyed,
          &cancel_count, base::BindLambdaForTesting([&started_opt]() {
            started_opt.reset();
          }))));
  task_environment_.AdvanceClock(base::Minutes(5));

  proto::ResolveYieldRequest request;
  request.set_yield_id(act_future.Get().user_yield().yield_id());
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator_.ResolveYield(kTaskId, request, resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  EXPECT_EQ(cancel_count, 1);
  EXPECT_TRUE(handler_destroyed);

  base::test::TestFuture<proto::PerformActionsResponse> next_act_future;
  TryStartActResult next_started =
      coordinator_.TryStartAct(kTaskId, nullptr, next_act_future.GetCallback());
  ASSERT_TRUE(next_started.has_value());
  coordinator_.CompleteAct(std::move(*next_started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest,
       ExpiredResolveDoesNotInvokeCallbackWhenCancelDestroysCoordinator) {
  constexpr TaskId kTaskId(7);
  auto local_coordinator = std::make_unique<ActuationYieldCoordinator>();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started = local_coordinator->TryStartAct(
      kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  bool handler_destroyed = false;
  ASSERT_TRUE(local_coordinator->BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/true, nullptr, nullptr, &handler_destroyed,
          nullptr, base::BindLambdaForTesting([&local_coordinator]() {
            local_coordinator.reset();
          }))));
  task_environment_.AdvanceClock(base::Minutes(5));

  proto::ResolveYieldRequest request;
  request.set_yield_id(act_future.Get().user_yield().yield_id());
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  local_coordinator->ResolveYield(kTaskId, request,
                                  resolve_future.GetCallback());
  EXPECT_EQ(local_coordinator, nullptr);
  EXPECT_TRUE(handler_destroyed);
  EXPECT_FALSE(resolve_future.IsReady());
}

TEST_F(ActuationYieldCoordinatorTest, RejectedResolvePreservesExpiryTimer) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  int cancel_count = 0;
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Seconds(10),
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/false, nullptr, nullptr, nullptr, &cancel_count)));
  const std::string yield_id = act_future.Get().user_yield().yield_id();

  proto::ResolveYieldRequest request;
  request.set_yield_id(yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator_.ResolveYield(kTaskId, request, resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_INVALID_ANSWER);
  EXPECT_EQ(cancel_count, 0);

  task_environment_.FastForwardBy(base::Seconds(10));
  EXPECT_EQ(cancel_count, 1);

  coordinator_.CompleteAct(std::move(*started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest,
       InvalidatePendingYieldDropsPendingYieldWithoutCallingCancel) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  int resolve_count = 0;
  int cancel_count = 0;
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/true, &resolve_count, nullptr, nullptr,
          &cancel_count)));
  const std::string yield_id = act_future.Get().user_yield().yield_id();

  coordinator_.InvalidatePendingYield(kTaskId);
  proto::ResolveYieldRequest request;
  request.set_yield_id(yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator_.ResolveYield(kTaskId, request, resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  EXPECT_EQ(resolve_count, 0);
  EXPECT_EQ(cancel_count, 0);

  coordinator_.CompleteAct(std::move(*started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest,
       InvalidatePendingYieldDoesNotDisturbLiveResponder) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  coordinator_.InvalidatePendingYield(kTaskId);
  EXPECT_FALSE(
      coordinator_.GetObservationPolicyForAct(kTaskId, started->generation())
          .skip_observations);

  int build_count = 0;
  coordinator_.CompleteAct(std::move(*started),
                           MakeOkResponseBuilder(nullptr, &build_count));
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_EQ(build_count, 1);
}

TEST_F(ActuationYieldCoordinatorTest,
       InvalidatePendingYieldHandlesSynchronousCompleteActInHandlerDestructor) {
  constexpr TaskId kTaskId(7);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());
  const uint64_t generation = started->generation();

  bool saw_skip_observations = false;
  int build_count = 0;
  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, generation, proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<OnDestroyHandler>(
          base::BindLambdaForTesting([this, kTaskId, generation, &started,
                                      &saw_skip_observations, &build_count]() {
            saw_skip_observations =
                coordinator_.GetObservationPolicyForAct(kTaskId, generation)
                    .skip_observations;
            coordinator_.CompleteAct(
                std::move(*started),
                MakeOkResponseBuilder(nullptr, &build_count));
          }))));

  coordinator_.InvalidatePendingYield(kTaskId);
  EXPECT_TRUE(saw_skip_observations);
  EXPECT_EQ(build_count, 0);

  base::test::TestFuture<proto::PerformActionsResponse> next_act_future;
  TryStartActResult next_started =
      coordinator_.TryStartAct(kTaskId, nullptr, next_act_future.GetCallback());
  ASSERT_TRUE(next_started.has_value());
  coordinator_.CompleteAct(std::move(*next_started), MakeOkResponseBuilder());
}

TEST_F(
    ActuationYieldCoordinatorTest,
    InvalidatePendingYieldHandlesSynchronousDropStartedActInHandlerDestructor) {
  constexpr TaskId kTaskId(8);
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator_.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());
  std::optional<StartedAct> started_opt = std::move(*started);
  const uint64_t generation = started_opt->generation();

  ASSERT_TRUE(coordinator_.BeginYield(
      kTaskId, generation, proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<OnDestroyHandler>(base::BindLambdaForTesting(
          [&started_opt]() { started_opt.reset(); }))));

  coordinator_.InvalidatePendingYield(kTaskId);

  base::test::TestFuture<proto::PerformActionsResponse> next_act_future;
  TryStartActResult next_started =
      coordinator_.TryStartAct(kTaskId, nullptr, next_act_future.GetCallback());
  ASSERT_TRUE(next_started.has_value());
  coordinator_.CompleteAct(std::move(*next_started), MakeOkResponseBuilder());
}

TEST_F(ActuationYieldCoordinatorTest,
       DestructionWhilePendingDoesNotFireExpiryTimer) {
  constexpr TaskId kTaskId(7);
  auto local = std::make_unique<ActuationYieldCoordinator>();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      local->TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  int resolve_count = 0;
  int cancel_count = 0;
  ASSERT_TRUE(local->BeginYield(kTaskId, started->generation(),
                                proto::UserYield(),
                                base::Time::Now() + base::Seconds(10),
                                std::make_unique<FakePendingYieldHandler>(
                                    /*accept_resolve=*/true, &resolve_count,
                                    nullptr, nullptr, &cancel_count)));
  local.reset();
  task_environment_.FastForwardBy(base::Seconds(15));
  EXPECT_EQ(resolve_count, 0);
  EXPECT_EQ(cancel_count, 0);
}

TEST_F(ActuationYieldCoordinatorTest,
       DestructionWhileResolvingDoesNotInvokeResolveCallback) {
  constexpr TaskId kTaskId(7);
  auto local = std::make_unique<ActuationYieldCoordinator>();
  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      local->TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  ASSERT_TRUE(local->BeginYield(kTaskId, started->generation(),
                                proto::UserYield(),
                                base::Time::Now() + base::Seconds(10),
                                std::make_unique<FakePendingYieldHandler>()));
  bool resolve_cb_called = false;
  proto::ResolveYieldRequest request;
  request.set_yield_id(act_future.Get().user_yield().yield_id());
  local->ResolveYield(kTaskId, request,
                      base::BindLambdaForTesting(
                          [&resolve_cb_called](proto::ResolveYieldResponse) {
                            resolve_cb_called = true;
                          }));
  local.reset();
  task_environment_.FastForwardBy(base::Seconds(15));
  EXPECT_FALSE(resolve_cb_called);
}

TEST_F(ActuationYieldCoordinatorTest,
       YieldCallbacksFireOnlyOnAcceptedBeginAndAcceptedResolve) {
  constexpr TaskId kTaskId(7);
  std::vector<TaskId> began_tasks;
  std::vector<TaskId> resolved_tasks;
  std::vector<TaskId> cancelled_tasks;
  ActuationYieldCoordinator coordinator(
      base::BindLambdaForTesting([&](TaskId id) { began_tasks.push_back(id); }),
      base::BindLambdaForTesting(
          [&](TaskId id) { resolved_tasks.push_back(id); }),
      base::BindLambdaForTesting(
          [&](TaskId id) { cancelled_tasks.push_back(id); }));

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  // Rejected BeginYield (expired deadline) fires no callback.
  EXPECT_FALSE(coordinator.BeginYield(
      kTaskId, started->generation(), proto::UserYield(), base::Time::Now(),
      std::make_unique<FakePendingYieldHandler>()));
  EXPECT_TRUE(began_tasks.empty());

  // Accepted BeginYield fires on_user_yield_began once.
  int attempt = 0;
  ASSERT_TRUE(coordinator.BeginYield(
      kTaskId, started->generation(), proto::UserYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(base::BindLambdaForTesting(
          [&attempt](const proto::ResolveYieldRequest&) -> base::OnceClosure {
            return ++attempt == 1 ? base::OnceClosure() : base::DoNothing();
          }))));
  EXPECT_THAT(began_tasks, testing::ElementsAre(kTaskId));
  EXPECT_TRUE(resolved_tasks.empty());

  const std::string yield_id = act_future.Get().user_yield().yield_id();

  // Unknown yield_id and handler-rejected answers do not fire
  // on_user_yield_resolved.
  {
    proto::ResolveYieldRequest wrong_id;
    wrong_id.set_yield_id("other-yield");
    base::test::TestFuture<proto::ResolveYieldResponse> future;
    coordinator.ResolveYield(kTaskId, wrong_id, future.GetCallback());
    EXPECT_EQ(future.Get().status(),
              proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
  }
  {
    proto::ResolveYieldRequest rejected;
    rejected.set_yield_id(yield_id);
    base::test::TestFuture<proto::ResolveYieldResponse> future;
    coordinator.ResolveYield(kTaskId, rejected, future.GetCallback());
    EXPECT_EQ(future.Get().status(),
              proto::ResolveYieldResponse::STATUS_INVALID_ANSWER);
  }
  EXPECT_TRUE(resolved_tasks.empty());
  EXPECT_TRUE(cancelled_tasks.empty());

  // Accepted ResolveYield fires on_user_yield_resolved once.
  proto::ResolveYieldRequest accepted;
  accepted.set_yield_id(yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator.ResolveYield(kTaskId, accepted, resolve_future.GetCallback());
  EXPECT_THAT(resolved_tasks, testing::ElementsAre(kTaskId));
  EXPECT_TRUE(cancelled_tasks.empty());

  coordinator.CompleteAct(std::move(*started), MakeOkResponseBuilder());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
}

TEST_F(ActuationYieldCoordinatorTest,
       YieldCancelledCallbackFiresOnExpiryAndInvalidationAndGuardsDestruction) {
  constexpr TaskId kTaskId(7);

  // Lazy expiry in ResolveYield fires on_user_yield_cancelled, not
  // on_user_yield_resolved.
  {
    int resolved = 0;
    int cancelled = 0;
    ActuationYieldCoordinator coordinator(
        base::DoNothing(),
        base::BindLambdaForTesting([&](TaskId) { ++resolved; }),
        base::BindLambdaForTesting([&](TaskId) { ++cancelled; }));
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    TryStartActResult started =
        coordinator.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
    ASSERT_TRUE(started.has_value());
    ASSERT_TRUE(coordinator.BeginYield(
        kTaskId, started->generation(), proto::UserYield(),
        base::Time::Now() + base::Seconds(10),
        std::make_unique<FakePendingYieldHandler>()));
    task_environment_.AdvanceClock(base::Seconds(10));

    proto::ResolveYieldRequest request;
    request.set_yield_id(act_future.Get().user_yield().yield_id());
    base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
    coordinator.ResolveYield(kTaskId, request, resolve_future.GetCallback());
    EXPECT_EQ(resolve_future.Get().status(),
              proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
    EXPECT_EQ(resolved, 0);
    EXPECT_EQ(cancelled, 1);
    coordinator.CompleteAct(std::move(*started), MakeOkResponseBuilder());
  }

  // Timer expiry and InvalidatePendingYield each fire on_user_yield_cancelled.
  {
    int cancelled = 0;
    ActuationYieldCoordinator coordinator(
        base::DoNothing(), base::DoNothing(),
        base::BindLambdaForTesting([&](TaskId) { ++cancelled; }));
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    TryStartActResult started =
        coordinator.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
    ASSERT_TRUE(started.has_value());
    ASSERT_TRUE(coordinator.BeginYield(
        kTaskId, started->generation(), proto::UserYield(),
        base::Time::Now() + base::Seconds(10),
        std::make_unique<FakePendingYieldHandler>()));
    task_environment_.FastForwardBy(base::Seconds(10));
    EXPECT_EQ(cancelled, 1);
    coordinator.CompleteAct(std::move(*started), MakeOkResponseBuilder());

    base::test::TestFuture<proto::PerformActionsResponse> act_future2;
    TryStartActResult started2 =
        coordinator.TryStartAct(kTaskId, nullptr, act_future2.GetCallback());
    ASSERT_TRUE(started2.has_value());
    ASSERT_TRUE(coordinator.BeginYield(
        kTaskId, started2->generation(), proto::UserYield(),
        base::Time::Now() + base::Minutes(5),
        std::make_unique<FakePendingYieldHandler>()));
    coordinator.InvalidatePendingYield(kTaskId);
    EXPECT_EQ(cancelled, 2);
    coordinator.CompleteAct(std::move(*started2), MakeOkResponseBuilder());
  }

  // Coordinator destroyed inside on_user_yield_began does not invoke responder.
  {
    std::unique_ptr<ActuationYieldCoordinator> local;
    local = std::make_unique<ActuationYieldCoordinator>(
        base::BindLambdaForTesting([&](TaskId) { local.reset(); }));
    bool act_responded = false;
    TryStartActResult started = local->TryStartAct(
        kTaskId, nullptr,
        base::BindLambdaForTesting(
            [&](proto::PerformActionsResponse) { act_responded = true; }));
    ASSERT_TRUE(started.has_value());
    EXPECT_TRUE(local->BeginYield(kTaskId, started->generation(),
                                  proto::UserYield(),
                                  base::Time::Now() + base::Minutes(5),
                                  std::make_unique<FakePendingYieldHandler>()));
    EXPECT_EQ(local, nullptr);
    EXPECT_FALSE(act_responded);
  }

  // Coordinator destroyed inside on_user_yield_resolved does not run
  // continuation.
  {
    std::unique_ptr<ActuationYieldCoordinator> local;
    local = std::make_unique<ActuationYieldCoordinator>(
        base::DoNothing(),
        base::BindLambdaForTesting([&](TaskId) { local.reset(); }));
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    TryStartActResult started =
        local->TryStartAct(kTaskId, nullptr, act_future.GetCallback());
    ASSERT_TRUE(started.has_value());
    bool continuation_ran = false;
    ASSERT_TRUE(local->BeginYield(
        kTaskId, started->generation(), proto::UserYield(),
        base::Time::Now() + base::Minutes(5),
        std::make_unique<FakePendingYieldHandler>(base::BindLambdaForTesting(
            [&](const proto::ResolveYieldRequest&) -> base::OnceClosure {
              return base::BindLambdaForTesting(
                  [&]() { continuation_ran = true; });
            }))));
    proto::ResolveYieldRequest request;
    request.set_yield_id(act_future.Get().user_yield().yield_id());
    bool resolve_responded = false;
    local->ResolveYield(
        kTaskId, request,
        base::BindLambdaForTesting(
            [&](proto::ResolveYieldResponse) { resolve_responded = true; }));
    EXPECT_EQ(local, nullptr);
    EXPECT_FALSE(continuation_ran);
    EXPECT_FALSE(resolve_responded);
  }
}

TEST_F(ActuationYieldCoordinatorTest,
       OnYieldResolvedRunsBeforeSynchronousCompleteActAndNestedBeginYield) {
  constexpr TaskId kTaskId(7);

  // Case 1: synchronous CompleteAct inside resolution continuation.
  {
    std::vector<std::string> events;
    ActuationYieldCoordinator coordinator(
        base::BindLambdaForTesting([&](TaskId) { events.push_back("began"); }),
        base::BindLambdaForTesting(
            [&](TaskId) { events.push_back("resolved"); }));
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    TryStartActResult started =
        coordinator.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
    ASSERT_TRUE(started.has_value());

    ASSERT_TRUE(coordinator.BeginYield(
        kTaskId, started->generation(), proto::UserYield(),
        base::Time::Now() + base::Minutes(5),
        std::make_unique<FakePendingYieldHandler>(base::BindLambdaForTesting(
            [&](const proto::ResolveYieldRequest&) -> base::OnceClosure {
              return base::BindLambdaForTesting([&]() {
                coordinator.CompleteAct(
                    std::move(*started), [&](const proto::ObservationConfig*) {
                      events.push_back("build_response");
                      proto::PerformActionsResponse resp;
                      resp.set_status(proto::PerformActionsResponse::STATUS_OK);
                      return resp;
                    });
              });
            }))));

    proto::ResolveYieldRequest request;
    request.set_yield_id(act_future.Get().user_yield().yield_id());
    coordinator.ResolveYield(
        kTaskId, request,
        base::BindLambdaForTesting([&](proto::ResolveYieldResponse response) {
          EXPECT_EQ(response.status(), proto::ResolveYieldResponse::STATUS_OK);
          events.push_back("resolve_callback");
        }));
    EXPECT_THAT(events,
                testing::ElementsAre("began", "resolved", "build_response",
                                     "resolve_callback"));
  }

  // Case 2: synchronous nested BeginYield inside resolution continuation.
  {
    std::vector<std::string> events;
    ActuationYieldCoordinator coordinator(
        base::BindLambdaForTesting([&](TaskId) { events.push_back("began"); }),
        base::BindLambdaForTesting(
            [&](TaskId) { events.push_back("resolved"); }));
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    TryStartActResult started =
        coordinator.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
    ASSERT_TRUE(started.has_value());
    const uint64_t generation = started->generation();

    ASSERT_TRUE(coordinator.BeginYield(
        kTaskId, generation, proto::UserYield(),
        base::Time::Now() + base::Minutes(5),
        std::make_unique<FakePendingYieldHandler>(base::BindLambdaForTesting(
            [&](const proto::ResolveYieldRequest&) -> base::OnceClosure {
              return base::BindLambdaForTesting([&]() {
                EXPECT_TRUE(coordinator.BeginYield(
                    kTaskId, generation, proto::UserYield(),
                    base::Time::Now() + base::Minutes(5),
                    std::make_unique<FakePendingYieldHandler>()));
              });
            }))));

    proto::ResolveYieldRequest request;
    request.set_yield_id(act_future.Get().user_yield().yield_id());
    coordinator.ResolveYield(
        kTaskId, request,
        base::BindLambdaForTesting([&](proto::ResolveYieldResponse response) {
          EXPECT_EQ(response.status(), proto::ResolveYieldResponse::STATUS_OK);
          EXPECT_EQ(response.perform_actions().status(),
                    proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);
          events.push_back("resolve_callback_1");
        }));
    EXPECT_THAT(events, testing::ElementsAre("began", "resolved", "began",
                                             "resolve_callback_1"));
    coordinator.CompleteAct(std::move(*started), MakeOkResponseBuilder());
  }
}

TEST_F(ActuationYieldCoordinatorTest,
       CompleteActAndDropActFireYieldCancelledBeforeHandlerDestruction) {
  constexpr TaskId kTaskId(7);

  // Case 1: CompleteAct fires on_user_yield_cancelled before
  // ~PendingYieldHandler, even when ~PendingYieldHandler synchronously starts
  // a new yield.
  {
    std::vector<std::string> events;
    ActuationYieldCoordinator coordinator(
        base::BindLambdaForTesting([&](TaskId) { events.push_back("began"); }),
        base::DoNothing(), base::BindLambdaForTesting([&](TaskId) {
          events.push_back("cancelled");
        }));
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    TryStartActResult started =
        coordinator.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
    ASSERT_TRUE(started.has_value());

    std::optional<TryStartActResult> nested_started;
    base::test::TestFuture<proto::PerformActionsResponse> nested_act_future;
    ASSERT_TRUE(coordinator.BeginYield(
        kTaskId, started->generation(), proto::UserYield(),
        base::Time::Now() + base::Minutes(5),
        std::make_unique<OnDestroyHandler>(base::BindLambdaForTesting([&]() {
          events.push_back("destroyed");
          nested_started = coordinator.TryStartAct(
              kTaskId, nullptr, nested_act_future.GetCallback());
          ASSERT_TRUE(nested_started->has_value());
          EXPECT_TRUE(coordinator.BeginYield(
              kTaskId, (*nested_started)->generation(), proto::UserYield(),
              base::Time::Now() + base::Minutes(5),
              std::make_unique<FakePendingYieldHandler>()));
        }))));

    coordinator.CompleteAct(std::move(*started), MakeOkResponseBuilder());
    EXPECT_THAT(events, testing::ElementsAre("began", "cancelled", "destroyed",
                                             "began"));
    coordinator.CompleteAct(std::move(**nested_started),
                            MakeOkResponseBuilder());
  }

  // Case 2: Coordinator destroyed inside ~PendingYieldHandler during
  // CompleteAct is safe and does not UAF.
  {
    int cancelled = 0;
    std::unique_ptr<ActuationYieldCoordinator> local;
    local = std::make_unique<ActuationYieldCoordinator>(
        base::DoNothing(), base::DoNothing(),
        base::BindLambdaForTesting([&](TaskId) { ++cancelled; }));
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    TryStartActResult started =
        local->TryStartAct(kTaskId, nullptr, act_future.GetCallback());
    ASSERT_TRUE(started.has_value());
    ASSERT_TRUE(local->BeginYield(
        kTaskId, started->generation(), proto::UserYield(),
        base::Time::Now() + base::Minutes(5),
        std::make_unique<OnDestroyHandler>(
            base::BindLambdaForTesting([&]() { local.reset(); }))));

    local->CompleteAct(std::move(*started), MakeOkResponseBuilder());
    EXPECT_EQ(local, nullptr);
    EXPECT_EQ(cancelled, 1);
  }

  // Case 3: Dropping StartedAct while yielded fires on_user_yield_cancelled
  // before ~PendingYieldHandler and guards coordinator destruction.
  {
    std::vector<std::string> events;
    std::unique_ptr<ActuationYieldCoordinator> local;
    local = std::make_unique<ActuationYieldCoordinator>(
        base::BindLambdaForTesting([&](TaskId) { events.push_back("began"); }),
        base::DoNothing(), base::BindLambdaForTesting([&](TaskId) {
          events.push_back("cancelled");
        }));
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    {
      TryStartActResult started =
          local->TryStartAct(kTaskId, nullptr, act_future.GetCallback());
      ASSERT_TRUE(started.has_value());
      ASSERT_TRUE(local->BeginYield(
          kTaskId, started->generation(), proto::UserYield(),
          base::Time::Now() + base::Minutes(5),
          std::make_unique<OnDestroyHandler>(base::BindLambdaForTesting([&]() {
            events.push_back("destroyed");
            local.reset();
          }))));
    }
    EXPECT_EQ(local, nullptr);
    EXPECT_THAT(events,
                testing::ElementsAre("began", "cancelled", "destroyed"));
  }

  // Case 4: Coordinator destroyed inside on_user_yield_cancelled during timer
  // expiry and lazy expiry does not invoke Cancel() or resolve callback.
  {
    std::unique_ptr<ActuationYieldCoordinator> local;
    local = std::make_unique<ActuationYieldCoordinator>(
        base::DoNothing(), base::DoNothing(),
        base::BindLambdaForTesting([&](TaskId) { local.reset(); }));
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    TryStartActResult started =
        local->TryStartAct(kTaskId, nullptr, act_future.GetCallback());
    ASSERT_TRUE(started.has_value());
    int cancel_count = 0;
    ASSERT_TRUE(local->BeginYield(kTaskId, started->generation(),
                                  proto::UserYield(),
                                  base::Time::Now() + base::Seconds(10),
                                  std::make_unique<FakePendingYieldHandler>(
                                      /*accept_resolve=*/true,
                                      /*resolve_count=*/nullptr,
                                      /*last_request=*/nullptr,
                                      /*destroyed=*/nullptr, &cancel_count)));
    task_environment_.FastForwardBy(base::Seconds(10));
    EXPECT_EQ(local, nullptr);
    EXPECT_EQ(cancel_count, 0);
  }
  {
    std::unique_ptr<ActuationYieldCoordinator> local;
    local = std::make_unique<ActuationYieldCoordinator>(
        base::DoNothing(), base::DoNothing(),
        base::BindLambdaForTesting([&](TaskId) { local.reset(); }));
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    TryStartActResult started =
        local->TryStartAct(kTaskId, nullptr, act_future.GetCallback());
    ASSERT_TRUE(started.has_value());
    int cancel_count = 0;
    ASSERT_TRUE(local->BeginYield(kTaskId, started->generation(),
                                  proto::UserYield(),
                                  base::Time::Now() + base::Seconds(10),
                                  std::make_unique<FakePendingYieldHandler>(
                                      /*accept_resolve=*/true,
                                      /*resolve_count=*/nullptr,
                                      /*last_request=*/nullptr,
                                      /*destroyed=*/nullptr, &cancel_count)));
    task_environment_.AdvanceClock(base::Seconds(10));
    proto::ResolveYieldRequest request;
    request.set_yield_id(act_future.Get().user_yield().yield_id());
    bool resolve_responded = false;
    local->ResolveYield(
        kTaskId, request,
        base::BindLambdaForTesting(
            [&](proto::ResolveYieldResponse) { resolve_responded = true; }));
    EXPECT_EQ(local, nullptr);
    EXPECT_EQ(cancel_count, 0);
    EXPECT_FALSE(resolve_responded);
  }
}

TEST_F(ActuationYieldCoordinatorTest,
       BeginAgentYieldEmitsStatusAndDoesNotFireUserYieldCallbacks) {
  constexpr TaskId kTaskId(7);
  std::vector<TaskId> began_tasks;
  std::vector<TaskId> resolved_tasks;
  std::vector<TaskId> cancelled_tasks;
  ActuationYieldCoordinator coordinator(
      base::BindLambdaForTesting([&](TaskId id) { began_tasks.push_back(id); }),
      base::BindLambdaForTesting(
          [&](TaskId id) { resolved_tasks.push_back(id); }),
      base::BindLambdaForTesting(
          [&](TaskId id) { cancelled_tasks.push_back(id); }));

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());

  int resolve_count = 0;
  std::optional<proto::ResolveYieldRequest> last_request;
  const base::Time deadline = base::Time::Now() + base::Minutes(5);
  proto::AgentYield agent_yield;
  agent_yield.mutable_navigation_confirmation()->set_navigation_origin(
      "https://example.com");
  ASSERT_TRUE(coordinator.BeginYield(
      kTaskId, started->generation(), std::move(agent_yield), deadline,
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/true, &resolve_count, &last_request)));

  ASSERT_TRUE(act_future.IsReady());
  const proto::PerformActionsResponse& yielded = act_future.Get();
  EXPECT_EQ(yielded.status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_AGENT);
  EXPECT_FALSE(yielded.has_user_yield());
  ASSERT_TRUE(yielded.has_agent_yield());
  const std::string yield_id = yielded.agent_yield().yield_id();
  EXPECT_TRUE(base::Uuid::ParseLowercase(yield_id).is_valid());
  EXPECT_EQ(yielded.agent_yield().expiration_timestamp_sec(),
            (deadline - base::Time::UnixEpoch()).InSeconds());
  EXPECT_EQ(yielded.agent_yield().navigation_confirmation().navigation_origin(),
            "https://example.com");
  EXPECT_TRUE(began_tasks.empty());
  EXPECT_TRUE(resolved_tasks.empty());
  EXPECT_TRUE(cancelled_tasks.empty());

  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(yield_id);
  resolve_request.mutable_navigation_confirmation()->set_permission_granted(
      true);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator.ResolveYield(kTaskId, resolve_request,
                           resolve_future.GetCallback());
  EXPECT_FALSE(resolve_future.IsReady());
  EXPECT_EQ(resolve_count, 1);
  ASSERT_TRUE(last_request.has_value());
  EXPECT_TRUE(last_request->navigation_confirmation().permission_granted());
  EXPECT_TRUE(began_tasks.empty());
  EXPECT_TRUE(resolved_tasks.empty());
  EXPECT_TRUE(cancelled_tasks.empty());

  coordinator.CompleteAct(std::move(*started), MakeOkResponseBuilder());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_TRUE(began_tasks.empty());
  EXPECT_TRUE(resolved_tasks.empty());
  EXPECT_TRUE(cancelled_tasks.empty());
}

TEST_F(ActuationYieldCoordinatorTest,
       AgentYieldInvalidAnswerRetriesAndExpiryCancelsWithoutUserCallbacks) {
  constexpr TaskId kTaskId(7);
  int began_count = 0;
  int resolved_count = 0;
  int cancelled_count = 0;
  ActuationYieldCoordinator coordinator(
      base::BindLambdaForTesting([&](TaskId) { ++began_count; }),
      base::BindLambdaForTesting([&](TaskId) { ++resolved_count; }),
      base::BindLambdaForTesting([&](TaskId) { ++cancelled_count; }));

  // Case 1: Invalid answer preserves yield for retry, and timer expiry cancels
  // without firing `on_user_yield_cancelled`.
  {
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    TryStartActResult started =
        coordinator.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
    ASSERT_TRUE(started.has_value());

    int resolve_count = 0;
    int cancel_count = 0;
    bool handler_destroyed = false;
    ASSERT_TRUE(coordinator.BeginYield(
        kTaskId, started->generation(), proto::AgentYield(),
        base::Time::Now() + base::Seconds(10),
        std::make_unique<FakePendingYieldHandler>(
            /*accept_resolve=*/false, &resolve_count, nullptr,
            &handler_destroyed, &cancel_count)));
    const std::string yield_id = act_future.Get().agent_yield().yield_id();

    proto::ResolveYieldRequest invalid_request;
    invalid_request.set_yield_id(yield_id);
    base::test::TestFuture<proto::ResolveYieldResponse> invalid_future;
    coordinator.ResolveYield(kTaskId, invalid_request,
                             invalid_future.GetCallback());
    ASSERT_TRUE(invalid_future.IsReady());
    EXPECT_EQ(invalid_future.Get().status(),
              proto::ResolveYieldResponse::STATUS_INVALID_ANSWER);
    EXPECT_EQ(resolve_count, 1);
    EXPECT_EQ(cancel_count, 0);
    EXPECT_FALSE(handler_destroyed);

    task_environment_.FastForwardBy(base::Seconds(10));
    EXPECT_EQ(cancel_count, 1);
    EXPECT_TRUE(handler_destroyed);

    base::test::TestFuture<proto::ResolveYieldResponse> expired_future;
    coordinator.ResolveYield(kTaskId, invalid_request,
                             expired_future.GetCallback());
    ASSERT_TRUE(expired_future.IsReady());
    EXPECT_EQ(expired_future.Get().status(),
              proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);

    coordinator.CompleteAct(std::move(*started), MakeOkResponseBuilder());
  }

  // Case 2: Lazy expiry in `ResolveYield` cancels without firing
  // `on_user_yield_cancelled`.
  {
    base::test::TestFuture<proto::PerformActionsResponse> act_future;
    TryStartActResult started =
        coordinator.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
    ASSERT_TRUE(started.has_value());

    int cancel_count = 0;
    ASSERT_TRUE(coordinator.BeginYield(
        kTaskId, started->generation(), proto::AgentYield(),
        base::Time::Now() + base::Seconds(10),
        std::make_unique<FakePendingYieldHandler>(
            /*accept_resolve=*/true, nullptr, nullptr, nullptr,
            &cancel_count)));
    task_environment_.AdvanceClock(base::Seconds(10));

    proto::ResolveYieldRequest request;
    request.set_yield_id(act_future.Get().agent_yield().yield_id());
    base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
    coordinator.ResolveYield(kTaskId, request, resolve_future.GetCallback());
    ASSERT_TRUE(resolve_future.IsReady());
    EXPECT_EQ(resolve_future.Get().status(),
              proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);
    EXPECT_EQ(cancel_count, 1);

    coordinator.CompleteAct(std::move(*started), MakeOkResponseBuilder());
  }

  EXPECT_EQ(began_count, 0);
  EXPECT_EQ(resolved_count, 0);
  EXPECT_EQ(cancelled_count, 0);
}

TEST_F(ActuationYieldCoordinatorTest, AgentYieldNestedAndMixedWithUserYield) {
  constexpr TaskId kTaskId(7);
  std::vector<TaskId> began_tasks;
  std::vector<TaskId> resolved_tasks;
  std::vector<TaskId> cancelled_tasks;
  ActuationYieldCoordinator coordinator(
      base::BindLambdaForTesting([&](TaskId id) { began_tasks.push_back(id); }),
      base::BindLambdaForTesting(
          [&](TaskId id) { resolved_tasks.push_back(id); }),
      base::BindLambdaForTesting(
          [&](TaskId id) { cancelled_tasks.push_back(id); }));

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  TryStartActResult started =
      coordinator.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started.has_value());
  const uint64_t generation = started->generation();

  // First yield: AgentYield.
  ASSERT_TRUE(
      coordinator.BeginYield(kTaskId, generation, proto::AgentYield(),
                             base::Time::Now() + base::Minutes(5),
                             std::make_unique<FakePendingYieldHandler>()));
  ASSERT_TRUE(act_future.IsReady());
  EXPECT_EQ(act_future.Get().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_AGENT);
  const std::string first_yield_id = act_future.Get().agent_yield().yield_id();
  EXPECT_TRUE(began_tasks.empty());

  proto::ResolveYieldRequest first_resolve;
  first_resolve.set_yield_id(first_yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> first_resolve_future;
  coordinator.ResolveYield(kTaskId, first_resolve,
                           first_resolve_future.GetCallback());
  EXPECT_FALSE(first_resolve_future.IsReady());
  EXPECT_TRUE(resolved_tasks.empty());

  // Nested yield 1: another AgentYield.
  ASSERT_TRUE(
      coordinator.BeginYield(kTaskId, generation, proto::AgentYield(),
                             base::Time::Now() + base::Minutes(5),
                             std::make_unique<FakePendingYieldHandler>()));
  ASSERT_TRUE(first_resolve_future.IsReady());
  EXPECT_EQ(first_resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(first_resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_AGENT);
  const std::string second_yield_id =
      first_resolve_future.Get().perform_actions().agent_yield().yield_id();
  EXPECT_NE(second_yield_id, first_yield_id);
  EXPECT_TRUE(began_tasks.empty());

  proto::ResolveYieldRequest second_resolve;
  second_resolve.set_yield_id(second_yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> second_resolve_future;
  coordinator.ResolveYield(kTaskId, second_resolve,
                           second_resolve_future.GetCallback());
  EXPECT_FALSE(second_resolve_future.IsReady());
  EXPECT_TRUE(resolved_tasks.empty());

  // Nested yield 2: UserYield, which fires user yield callbacks.
  ASSERT_TRUE(
      coordinator.BeginYield(kTaskId, generation, proto::UserYield(),
                             base::Time::Now() + base::Minutes(5),
                             std::make_unique<FakePendingYieldHandler>()));
  ASSERT_TRUE(second_resolve_future.IsReady());
  EXPECT_EQ(second_resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(second_resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_YIELDED_TO_USER);
  const std::string third_yield_id =
      second_resolve_future.Get().perform_actions().user_yield().yield_id();
  EXPECT_NE(third_yield_id, second_yield_id);
  EXPECT_THAT(began_tasks, testing::ElementsAre(kTaskId));
  EXPECT_TRUE(resolved_tasks.empty());

  proto::ResolveYieldRequest third_resolve;
  third_resolve.set_yield_id(third_yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> third_resolve_future;
  coordinator.ResolveYield(kTaskId, third_resolve,
                           third_resolve_future.GetCallback());
  EXPECT_THAT(resolved_tasks, testing::ElementsAre(kTaskId));

  coordinator.CompleteAct(std::move(*started), MakeOkResponseBuilder());
  ASSERT_TRUE(third_resolve_future.IsReady());
  EXPECT_EQ(third_resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_OK);
  EXPECT_EQ(third_resolve_future.Get().perform_actions().status(),
            proto::PerformActionsResponse::STATUS_OK);
  EXPECT_THAT(began_tasks, testing::ElementsAre(kTaskId));
  EXPECT_THAT(resolved_tasks, testing::ElementsAre(kTaskId));
  EXPECT_TRUE(cancelled_tasks.empty());
}

enum class AgentYieldCancelPath {
  kInvalidatePendingYield,
  kCompleteActWhileYielded,
  kDropStartedActWhileYielded,
};

class ActuationYieldCoordinatorAgentCancelTest
    : public ActuationYieldCoordinatorTest,
      public testing::WithParamInterface<AgentYieldCancelPath> {};

TEST_P(ActuationYieldCoordinatorAgentCancelTest,
       DoesNotFireUserYieldCallbacks) {
  constexpr TaskId kTaskId(7);
  int began_count = 0;
  int resolved_count = 0;
  int cancelled_count = 0;
  ActuationYieldCoordinator coordinator(
      base::BindLambdaForTesting([&](TaskId) { ++began_count; }),
      base::BindLambdaForTesting([&](TaskId) { ++resolved_count; }),
      base::BindLambdaForTesting([&](TaskId) { ++cancelled_count; }));

  base::test::TestFuture<proto::PerformActionsResponse> act_future;
  std::optional<TryStartActResult> started =
      coordinator.TryStartAct(kTaskId, nullptr, act_future.GetCallback());
  ASSERT_TRUE(started->has_value());

  bool handler_destroyed = false;
  int cancel_count = 0;
  ASSERT_TRUE(coordinator.BeginYield(
      kTaskId, (*started)->generation(), proto::AgentYield(),
      base::Time::Now() + base::Minutes(5),
      std::make_unique<FakePendingYieldHandler>(
          /*accept_resolve=*/true, nullptr, nullptr, &handler_destroyed,
          &cancel_count)));
  const std::string yield_id = act_future.Get().agent_yield().yield_id();

  switch (GetParam()) {
    case AgentYieldCancelPath::kInvalidatePendingYield:
      coordinator.InvalidatePendingYield(kTaskId);
      break;
    case AgentYieldCancelPath::kCompleteActWhileYielded:
      coordinator.CompleteAct(std::move(**started), MakeOkResponseBuilder());
      break;
    case AgentYieldCancelPath::kDropStartedActWhileYielded:
      started.reset();
      break;
  }

  EXPECT_TRUE(handler_destroyed);
  EXPECT_EQ(cancel_count, 0);
  EXPECT_EQ(began_count, 0);
  EXPECT_EQ(resolved_count, 0);
  EXPECT_EQ(cancelled_count, 0);

  proto::ResolveYieldRequest resolve_request;
  resolve_request.set_yield_id(yield_id);
  base::test::TestFuture<proto::ResolveYieldResponse> resolve_future;
  coordinator.ResolveYield(kTaskId, resolve_request,
                           resolve_future.GetCallback());
  ASSERT_TRUE(resolve_future.IsReady());
  EXPECT_EQ(resolve_future.Get().status(),
            proto::ResolveYieldResponse::STATUS_YIELD_NOT_FOUND_OR_EXPIRED);

  if (GetParam() == AgentYieldCancelPath::kInvalidatePendingYield) {
    coordinator.CompleteAct(std::move(**started), MakeOkResponseBuilder());
  }

  // The in-flight slot is released so a subsequent act can start.
  base::test::TestFuture<proto::PerformActionsResponse> next_act_future;
  TryStartActResult next_started =
      coordinator.TryStartAct(kTaskId, nullptr, next_act_future.GetCallback());
  ASSERT_TRUE(next_started.has_value());
  coordinator.CompleteAct(std::move(*next_started), MakeOkResponseBuilder());
  EXPECT_EQ(began_count, 0);
  EXPECT_EQ(resolved_count, 0);
  EXPECT_EQ(cancelled_count, 0);
}

INSTANTIATE_TEST_SUITE_P(
    All,
    ActuationYieldCoordinatorAgentCancelTest,
    testing::Values(AgentYieldCancelPath::kInvalidatePendingYield,
                    AgentYieldCancelPath::kCompleteActWhileYielded,
                    AgentYieldCancelPath::kDropStartedActWhileYielded),
    [](const testing::TestParamInfo<AgentYieldCancelPath>& info) {
      switch (info.param) {
        case AgentYieldCancelPath::kInvalidatePendingYield:
          return "InvalidatePendingYield";
        case AgentYieldCancelPath::kCompleteActWhileYielded:
          return "CompleteActWhileYielded";
        case AgentYieldCancelPath::kDropStartedActWhileYielded:
          return "DropStartedActWhileYielded";
      }
    });

}  // namespace
}  // namespace actor
