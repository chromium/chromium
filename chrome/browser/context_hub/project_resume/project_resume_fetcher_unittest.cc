// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/project_resume/project_resume_fetcher.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/context_hub/features.h"
#include "chrome/browser/context_hub/project_resume/in_memory_project_resume_store.h"
#include "components/personal_context/core/context_memory_error.h"
#include "components/personal_context/core/mock_personal_context_service.h"
#include "components/personal_context/core/personal_context_types.h"
#include "components/personal_context/proto/context_memory_service.pb.h"
#include "components/personal_context/proto/features/project_resume.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace context_hub {
namespace {

using ::testing::_;

// Holds `GetCards()` results captured at call time until `RunPendingReads()`,
// so that tests can interleave `Reset()` or a forced refresh between an async
// read and its completion.
class DeferredProjectResumeStore : public InMemoryProjectResumeStore {
 public:
  void SetDeferWrites(bool defer_writes) { defer_writes_ = defer_writes; }

  void SetCards(std::vector<personal_context::proto::ProjectCard> cards,
                OperationCallback callback) override {
    if (!defer_writes_) {
      InMemoryProjectResumeStore::SetCards(std::move(cards),
                                           std::move(callback));
      return;
    }
    InMemoryProjectResumeStore::SetCards(std::move(cards), OperationCallback());
    pending_writes_.push_back(std::move(callback));
  }

  void GetCards(GetCardsCallback callback) override {
    std::optional<std::vector<personal_context::proto::ProjectCard>> snapshot;
    InMemoryProjectResumeStore::GetCards(base::BindLambdaForTesting(
        [&snapshot](
            std::optional<std::vector<personal_context::proto::ProjectCard>>
                cards) { snapshot = std::move(cards); }));
    pending_reads_.push_back({std::move(snapshot), std::move(callback)});
  }

  size_t pending_read_count() const { return pending_reads_.size(); }

  // Completes only the oldest read that is waiting.
  void RunOldestPendingRead() {
    PendingRead read = std::move(pending_reads_.front());
    pending_reads_.erase(pending_reads_.begin());
    std::move(read.callback).Run(std::move(read.snapshot));
  }

  // Completes only the newest read that is waiting.
  void RunNewestPendingRead() {
    PendingRead read = std::move(pending_reads_.back());
    pending_reads_.pop_back();
    std::move(read.callback).Run(std::move(read.snapshot));
  }

  // Completes every read that is waiting. A read's callback may destroy the
  // fetcher, and with it this store; the remaining reads are then dropped.
  void RunPendingReads() {
    base::WeakPtr<DeferredProjectResumeStore> self = weak_factory_.GetWeakPtr();
    for (PendingRead& read : std::exchange(pending_reads_, {})) {
      if (!self) {
        return;
      }
      std::move(read.callback).Run(std::move(read.snapshot));
    }
  }

  void RunPendingWrites() {
    base::WeakPtr<DeferredProjectResumeStore> self = weak_factory_.GetWeakPtr();
    for (OperationCallback& callback : std::exchange(pending_writes_, {})) {
      if (!self) {
        return;
      }
      if (callback) {
        std::move(callback).Run();
      }
    }
  }

 private:
  struct PendingRead {
    std::optional<std::vector<personal_context::proto::ProjectCard>> snapshot;
    GetCardsCallback callback;
  };

  bool defer_writes_ = false;
  std::vector<PendingRead> pending_reads_;
  std::vector<OperationCallback> pending_writes_;
  base::WeakPtrFactory<DeferredProjectResumeStore> weak_factory_{this};
};

class ProjectResumeFetcherTest : public testing::Test {
 protected:
  ProjectResumeFetcherTest() {
    // Each request to the Context Memory Service counts towards
    // `request_count_` and waits in `pending_requests_` for a reply.
    ON_CALL(personal_context_service_,
            FetchContext(
                personal_context::proto::CONTEXT_MEMORY_FEATURE_PROJECT_RESUME,
                _, _, _))
        .WillByDefault(
            [this](personal_context::proto::ContextMemoryFeature,
                   const google::protobuf::MessageLite& request_metadata,
                   const personal_context::ContextMemoryRequestOptions& options,
                   personal_context::FetchContextCallback callback) {
              ++request_count_;
              last_request_type_ = std::string(request_metadata.GetTypeName());
              last_request_options_ = options;
              pending_requests_.push_back(std::move(callback));
            });
  }

  static personal_context::FetchContextResult MakeResponse(
      const personal_context::proto::ProjectResumeResponse& response) {
    personal_context::proto::Any any_response;
    response.SerializeToString(any_response.mutable_value());
    return personal_context::FetchContextResult(base::ok(any_response));
  }

  static personal_context::FetchContextResult MakeResponseWithCard(
      const std::string& title) {
    personal_context::proto::ProjectResumeResponse response;
    response.add_cards()->set_title(title);
    return MakeResponse(response);
  }

  static personal_context::FetchContextResult MakeErrorResponse() {
    return personal_context::FetchContextResult(base::unexpected(
        personal_context::ContextMemoryError::FromExecutionError(
            personal_context::ContextMemoryError::ExecutionError::
                kPermissionDenied)));
  }

  // Makes each request to the Context Memory Service fail before
  // `FetchContext()` returns, as it does when no account is signed in, and
  // completes the read of the last snapshot in `store` within that call too.
  void FailRequestsSynchronously(DeferredProjectResumeStore* store) {
    ON_CALL(personal_context_service_,
            FetchContext(
                personal_context::proto::CONTEXT_MEMORY_FEATURE_PROJECT_RESUME,
                _, _, _))
        .WillByDefault(
            [this, store](personal_context::proto::ContextMemoryFeature,
                          const google::protobuf::MessageLite&,
                          const personal_context::ContextMemoryRequestOptions&,
                          personal_context::FetchContextCallback callback) {
              ++request_count_;
              std::move(callback).Run(MakeErrorResponse());
              store->RunPendingReads();
            });
  }

  // Replies to the oldest request that is waiting.
  void ReplyToRequest(personal_context::FetchContextResult result) {
    ASSERT_FALSE(pending_requests_.empty());
    personal_context::FetchContextCallback callback =
        std::move(pending_requests_.front());
    pending_requests_.erase(pending_requests_.begin());
    std::move(callback).Run(std::move(result));
  }

  // Fetches from `fetcher_` and replies to the request that this starts, if
  // any, with `reply`.
  ProjectResumeFetchResult FetchAndReply(
      bool force_refresh,
      personal_context::FetchContextResult reply) {
    base::test::TestFuture<ProjectResumeFetchResult> future;
    fetcher_->Fetch(force_refresh, future.GetCallback());
    if (!pending_requests_.empty()) {
      ReplyToRequest(std::move(reply));
    }
    return future.Take();
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  testing::NiceMock<personal_context::MockPersonalContextService>
      personal_context_service_;
  int request_count_ = 0;
  std::string last_request_type_;
  personal_context::ContextMemoryRequestOptions last_request_options_;
  std::vector<personal_context::FetchContextCallback> pending_requests_;
  std::unique_ptr<ProjectResumeFetcher> fetcher_ =
      std::make_unique<ProjectResumeFetcher>(
          &personal_context_service_,
          std::make_unique<InMemoryProjectResumeStore>());
};

TEST_F(ProjectResumeFetcherTest, RequestsAndSanitizesCards) {
  personal_context::proto::ProjectResumeResponse response;
  response.add_cards()->set_title("  Launch ");
  // Dropped by `SanitizeProjectCards()`.
  response.add_cards()->set_title("  ");

  ProjectResumeFetchResult result =
      FetchAndReply(/*force_refresh=*/false, MakeResponse(response));

  EXPECT_EQ(request_count_, 1);
  EXPECT_EQ(last_request_type_, "personal_context.proto.ProjectResumeRequest");
  EXPECT_EQ(last_request_options_.request_timeout, base::Minutes(10));
  EXPECT_FALSE(result.has_error);
  EXPECT_EQ(result.last_generation_time, base::Time::Now());
  ASSERT_EQ(result.cards.size(), 1u);
  EXPECT_EQ(result.cards[0].title(), "Launch");
}

TEST_F(ProjectResumeFetcherTest, ServesCachedCardsUntilForced) {
  ProjectResumeFetchResult first =
      FetchAndReply(/*force_refresh=*/false, MakeResponseWithCard("First"));
  ASSERT_EQ(first.cards.size(), 1u);
  EXPECT_EQ(request_count_, 1);

  // The cached cards are served without another request.
  task_environment_.FastForwardBy(base::Hours(1));
  ProjectResumeFetchResult cached =
      FetchAndReply(/*force_refresh=*/false, MakeResponseWithCard("Unused"));
  ASSERT_EQ(cached.cards.size(), 1u);
  EXPECT_EQ(cached.cards[0].title(), "First");
  EXPECT_EQ(cached.last_generation_time, first.last_generation_time);
  EXPECT_EQ(request_count_, 1);

  ProjectResumeFetchResult refreshed =
      FetchAndReply(/*force_refresh=*/true, MakeResponseWithCard("Second"));
  ASSERT_EQ(refreshed.cards.size(), 1u);
  EXPECT_EQ(refreshed.cards[0].title(), "Second");
  EXPECT_EQ(refreshed.last_generation_time, base::Time::Now());
  EXPECT_EQ(request_count_, 2);
}

TEST_F(ProjectResumeFetcherTest, ServesCachedSnapshotWithoutCards) {
  // The only card is dropped by `SanitizeProjectCards()`.
  ProjectResumeFetchResult first =
      FetchAndReply(/*force_refresh=*/false, MakeResponseWithCard("  "));
  EXPECT_TRUE(first.cards.empty());
  EXPECT_FALSE(first.has_error);

  // The empty snapshot is a cache hit, not a reason to generate again.
  ProjectResumeFetchResult cached =
      FetchAndReply(/*force_refresh=*/false, MakeResponseWithCard("Unused"));
  EXPECT_EQ(request_count_, 1);
  EXPECT_TRUE(cached.cards.empty());
  EXPECT_FALSE(cached.has_error);
  EXPECT_EQ(cached.last_generation_time, first.last_generation_time);
}

TEST_F(ProjectResumeFetcherTest, RequestsAgainAfterCacheExpires) {
  FetchAndReply(/*force_refresh=*/false, MakeResponseWithCard("First"));

  task_environment_.FastForwardBy(features::kProjectResumeCacheTtl.Get() +
                                  base::Seconds(1));
  ProjectResumeFetchResult result =
      FetchAndReply(/*force_refresh=*/false, MakeResponseWithCard("Second"));

  EXPECT_EQ(request_count_, 2);
  ASSERT_EQ(result.cards.size(), 1u);
  EXPECT_EQ(result.cards[0].title(), "Second");
}

TEST_F(ProjectResumeFetcherTest, SharesInFlightRequest) {
  base::test::TestFuture<ProjectResumeFetchResult> first;
  base::test::TestFuture<ProjectResumeFetchResult> second;
  base::test::TestFuture<ProjectResumeFetchResult> forced;
  fetcher_->Fetch(/*force_refresh=*/false, first.GetCallback());
  fetcher_->Fetch(/*force_refresh=*/false, second.GetCallback());
  fetcher_->Fetch(/*force_refresh=*/true, forced.GetCallback());
  EXPECT_EQ(request_count_, 1);
  EXPECT_FALSE(first.IsReady());

  ReplyToRequest(MakeResponseWithCard("Shared"));

  EXPECT_EQ(first.Take().cards.size(), 1u);
  EXPECT_EQ(second.Take().cards.size(), 1u);
  EXPECT_EQ(forced.Take().cards.size(), 1u);
  EXPECT_EQ(request_count_, 1);
}

TEST_F(ProjectResumeFetcherTest, NonForcedFetchWaitsForGenerationInProgress) {
  FetchAndReply(/*force_refresh=*/false, MakeResponseWithCard("First"));

  // Cards are cached, but a refresh is generating newer ones.
  base::test::TestFuture<ProjectResumeFetchResult> forced;
  base::test::TestFuture<ProjectResumeFetchResult> joined;
  fetcher_->Fetch(/*force_refresh=*/true, forced.GetCallback());
  fetcher_->Fetch(/*force_refresh=*/false, joined.GetCallback());
  EXPECT_FALSE(joined.IsReady());
  EXPECT_EQ(request_count_, 2);

  ReplyToRequest(MakeResponseWithCard("Second"));
  ProjectResumeFetchResult result = joined.Take();
  ASSERT_EQ(result.cards.size(), 1u);
  EXPECT_EQ(result.cards[0].title(), "Second");
  EXPECT_TRUE(forced.IsReady());
}

TEST_F(ProjectResumeFetcherTest, CallersShareCacheRead) {
  auto owned_store = std::make_unique<DeferredProjectResumeStore>();
  DeferredProjectResumeStore* store = owned_store.get();
  fetcher_ = std::make_unique<ProjectResumeFetcher>(&personal_context_service_,
                                                    std::move(owned_store));

  // Nothing cached: both callers of the one read share one generation.
  base::test::TestFuture<ProjectResumeFetchResult> first;
  base::test::TestFuture<ProjectResumeFetchResult> second;
  fetcher_->Fetch(/*force_refresh=*/false, first.GetCallback());
  fetcher_->Fetch(/*force_refresh=*/false, second.GetCallback());
  EXPECT_EQ(store->pending_read_count(), 1u);
  store->RunPendingReads();
  EXPECT_EQ(request_count_, 1);
  ReplyToRequest(MakeResponseWithCard("Shared"));
  store->RunPendingReads();
  EXPECT_EQ(first.Take().cards.size(), 1u);
  EXPECT_EQ(second.Take().cards.size(), 1u);

  // Cached: both callers of the one read are answered from it.
  base::test::TestFuture<ProjectResumeFetchResult> third;
  base::test::TestFuture<ProjectResumeFetchResult> fourth;
  fetcher_->Fetch(/*force_refresh=*/false, third.GetCallback());
  fetcher_->Fetch(/*force_refresh=*/false, fourth.GetCallback());
  EXPECT_EQ(store->pending_read_count(), 1u);
  store->RunPendingReads();
  EXPECT_EQ(third.Take().cards.size(), 1u);
  EXPECT_EQ(fourth.Take().cards.size(), 1u);
  EXPECT_EQ(request_count_, 1);
}

TEST_F(ProjectResumeFetcherTest, CallersOfCacheReadShareSynchronousReply) {
  auto owned_store = std::make_unique<DeferredProjectResumeStore>();
  DeferredProjectResumeStore* store = owned_store.get();
  fetcher_ = std::make_unique<ProjectResumeFetcher>(&personal_context_service_,
                                                    std::move(owned_store));
  FailRequestsSynchronously(store);

  base::test::TestFuture<ProjectResumeFetchResult> first;
  base::test::TestFuture<ProjectResumeFetchResult> second;
  fetcher_->Fetch(/*force_refresh=*/false, first.GetCallback());
  fetcher_->Fetch(/*force_refresh=*/false, second.GetCallback());
  store->RunPendingReads();

  EXPECT_EQ(request_count_, 1);
  EXPECT_TRUE(first.Take().has_error);
  EXPECT_TRUE(second.Take().has_error);
}

TEST_F(ProjectResumeFetcherTest, CallerMayDestroyFetcherOnSynchronousReply) {
  auto owned_store = std::make_unique<DeferredProjectResumeStore>();
  DeferredProjectResumeStore* store = owned_store.get();
  fetcher_ = std::make_unique<ProjectResumeFetcher>(&personal_context_service_,
                                                    std::move(owned_store));
  FailRequestsSynchronously(store);

  base::test::TestFuture<ProjectResumeFetchResult> first;
  base::test::TestFuture<ProjectResumeFetchResult> second;
  fetcher_->Fetch(/*force_refresh=*/false,
                  base::BindLambdaForTesting(
                      [this, &first](ProjectResumeFetchResult result) {
                        fetcher_.reset();
                        first.SetValue(std::move(result));
                      }));
  fetcher_->Fetch(/*force_refresh=*/false, second.GetCallback());
  store->RunPendingReads();

  EXPECT_TRUE(first.Take().has_error);
  EXPECT_TRUE(second.Take().has_error);
}

TEST_F(ProjectResumeFetcherTest, FreshResultMatchesStoredCards) {
  personal_context::proto::ProjectResumeResponse response;
  for (size_t i = 0; i < InMemoryProjectResumeStore::kMaxProjectCards + 1;
       ++i) {
    response.add_cards()->set_title(base::NumberToString(i));
  }

  ProjectResumeFetchResult fresh =
      FetchAndReply(/*force_refresh=*/false, MakeResponse(response));
  ProjectResumeFetchResult cached =
      FetchAndReply(/*force_refresh=*/false, MakeErrorResponse());

  // The store keeps a bounded number of cards, and the fetch that fills it
  // returns the same cards as later cached ones.
  EXPECT_EQ(fresh.cards.size(), InMemoryProjectResumeStore::kMaxProjectCards);
  EXPECT_EQ(cached.cards.size(), fresh.cards.size());
  EXPECT_EQ(request_count_, 1);
}

TEST_F(ProjectResumeFetcherTest, FailedRefreshKeepsCachedCards) {
  ProjectResumeFetchResult first =
      FetchAndReply(/*force_refresh=*/false, MakeResponseWithCard("First"));
  ASSERT_FALSE(first.has_error);

  task_environment_.FastForwardBy(base::Minutes(5));
  ProjectResumeFetchResult failed =
      FetchAndReply(/*force_refresh=*/true, MakeErrorResponse());

  EXPECT_TRUE(failed.has_error);
  ASSERT_EQ(failed.cards.size(), 1u);
  EXPECT_EQ(failed.cards[0].title(), "First");
  EXPECT_EQ(failed.last_generation_time, first.last_generation_time);

  // Cached cards are still reported with the error, and the next successful
  // refresh clears it.
  EXPECT_TRUE(
      FetchAndReply(/*force_refresh=*/false, MakeErrorResponse()).has_error);
  ProjectResumeFetchResult recovered =
      FetchAndReply(/*force_refresh=*/true, MakeResponseWithCard("Second"));
  EXPECT_FALSE(recovered.has_error);
  EXPECT_EQ(recovered.last_generation_time, base::Time::Now());
}

TEST_F(ProjectResumeFetcherTest, FailedRefreshAfterExpiryReturnsNoCards) {
  FetchAndReply(/*force_refresh=*/false, MakeResponseWithCard("First"));

  task_environment_.FastForwardBy(features::kProjectResumeCacheTtl.Get() +
                                  base::Seconds(1));
  ProjectResumeFetchResult failed =
      FetchAndReply(/*force_refresh=*/false, MakeErrorResponse());

  EXPECT_EQ(request_count_, 2);
  EXPECT_TRUE(failed.has_error);
  EXPECT_TRUE(failed.cards.empty());
}

TEST_F(ProjectResumeFetcherTest, FailedFetchWithoutCacheIsAnError) {
  ProjectResumeFetchResult failed =
      FetchAndReply(/*force_refresh=*/false, MakeErrorResponse());
  EXPECT_TRUE(failed.has_error);
  EXPECT_TRUE(failed.cards.empty());
  EXPECT_TRUE(failed.last_generation_time.is_null());

  // A response that is not a `ProjectResumeResponse` fails the same way: a
  // length-delimited field cut short.
  personal_context::proto::Any malformed;
  malformed.set_value("\x0a\x05");
  ProjectResumeFetchResult unparsable = FetchAndReply(
      /*force_refresh=*/false,
      personal_context::FetchContextResult(base::ok(malformed)));
  EXPECT_TRUE(unparsable.has_error);
  EXPECT_TRUE(unparsable.cards.empty());
  EXPECT_EQ(request_count_, 2);
}

TEST_F(ProjectResumeFetcherTest, ResetForgetsCardsAndLastGeneration) {
  FetchAndReply(/*force_refresh=*/false, MakeResponseWithCard("First"));
  task_environment_.FastForwardBy(base::Minutes(5));

  fetcher_->Reset();

  // Nothing is cached any more, so this fetch makes a new request. It fails,
  // and its result has nothing of what was generated before the reset.
  ProjectResumeFetchResult after_reset =
      FetchAndReply(/*force_refresh=*/false, MakeErrorResponse());
  EXPECT_EQ(request_count_, 2);
  EXPECT_TRUE(after_reset.has_error);
  EXPECT_TRUE(after_reset.cards.empty());
  EXPECT_TRUE(after_reset.last_generation_time.is_null());
}

TEST_F(ProjectResumeFetcherTest, ResetDiscardsInFlightResponse) {
  base::test::TestFuture<ProjectResumeFetchResult> in_flight;
  fetcher_->Fetch(/*force_refresh=*/false, in_flight.GetCallback());
  ASSERT_EQ(request_count_, 1);

  fetcher_->Reset();

  // The waiting caller is answered by the reset.
  ASSERT_TRUE(in_flight.IsReady());
  ProjectResumeFetchResult aborted = in_flight.Take();
  EXPECT_TRUE(aborted.has_error);
  EXPECT_TRUE(aborted.cards.empty());

  // A new request starts before the old response arrives.
  base::test::TestFuture<ProjectResumeFetchResult> next;
  fetcher_->Fetch(/*force_refresh=*/false, next.GetCallback());
  ASSERT_EQ(request_count_, 2);

  // The late response neither answers the new request nor is cached.
  ReplyToRequest(MakeResponseWithCard("Before reset"));
  EXPECT_FALSE(next.IsReady());

  ReplyToRequest(MakeResponseWithCard("Next"));
  ProjectResumeFetchResult result = next.Take();
  ASSERT_EQ(result.cards.size(), 1u);
  EXPECT_EQ(result.cards[0].title(), "Next");
}

TEST_F(ProjectResumeFetcherTest, ResponseAfterResetIsNotCached) {
  base::test::TestFuture<ProjectResumeFetchResult> in_flight;
  fetcher_->Fetch(/*force_refresh=*/false, in_flight.GetCallback());
  ASSERT_EQ(request_count_, 1);
  fetcher_->Reset();
  ASSERT_TRUE(in_flight.IsReady());

  // The response from before the reset arrives with nobody waiting.
  ReplyToRequest(MakeResponseWithCard("Before reset"));

  // It was not cached: the next fetch generates cards, and its failure
  // reports nothing of the discarded response.
  ProjectResumeFetchResult next =
      FetchAndReply(/*force_refresh=*/false, MakeErrorResponse());
  EXPECT_EQ(request_count_, 2);
  EXPECT_TRUE(next.has_error);
  EXPECT_TRUE(next.cards.empty());
  EXPECT_TRUE(next.last_generation_time.is_null());
}

TEST_F(ProjectResumeFetcherTest, FetchFromAbandonedCallbackStartsAfresh) {
  auto owned_store = std::make_unique<DeferredProjectResumeStore>();
  DeferredProjectResumeStore* store = owned_store.get();
  fetcher_ = std::make_unique<ProjectResumeFetcher>(&personal_context_service_,
                                                    std::move(owned_store));
  // A caller that fetches again as soon as its fetch is abandoned.
  base::test::TestFuture<ProjectResumeFetchResult> refetched;
  fetcher_->Fetch(/*force_refresh=*/false,
                  base::BindLambdaForTesting([&](ProjectResumeFetchResult) {
                    fetcher_->Fetch(/*force_refresh=*/true,
                                    refetched.GetCallback());
                  }));

  fetcher_->Reset();

  // The new fetch is not abandoned with the old one: it waits for the
  // generation that it started.
  EXPECT_EQ(request_count_, 1);
  EXPECT_FALSE(refetched.IsReady());
  ReplyToRequest(MakeResponseWithCard("Next"));
  store->RunPendingReads();
  EXPECT_EQ(refetched.Take().cards.size(), 1u);
}

TEST_F(ProjectResumeFetcherTest, ResetDuringCacheRead) {
  auto owned_store = std::make_unique<DeferredProjectResumeStore>();
  DeferredProjectResumeStore* store = owned_store.get();
  fetcher_ = std::make_unique<ProjectResumeFetcher>(&personal_context_service_,
                                                    std::move(owned_store));
  base::test::TestFuture<ProjectResumeFetchResult> reading_cache;
  fetcher_->Fetch(/*force_refresh=*/false, reading_cache.GetCallback());
  ASSERT_FALSE(reading_cache.IsReady());

  fetcher_->Reset();

  // The caller is answered by the reset.
  ASSERT_TRUE(reading_cache.IsReady());
  ProjectResumeFetchResult aborted = reading_cache.Take();
  EXPECT_TRUE(aborted.has_error);
  EXPECT_TRUE(aborted.cards.empty());

  // The read from before the reset completes first and is ignored. The fetch
  // made after the reset has its own read, which finds nothing cached and
  // starts a generation.
  base::test::TestFuture<ProjectResumeFetchResult> next;
  fetcher_->Fetch(/*force_refresh=*/false, next.GetCallback());
  store->RunOldestPendingRead();
  EXPECT_EQ(request_count_, 0);
  store->RunPendingReads();
  EXPECT_FALSE(next.IsReady());
  EXPECT_EQ(request_count_, 1);
}

TEST_F(ProjectResumeFetcherTest, ResetDuringReadBack) {
  auto owned_store = std::make_unique<DeferredProjectResumeStore>();
  DeferredProjectResumeStore* store = owned_store.get();
  fetcher_ = std::make_unique<ProjectResumeFetcher>(&personal_context_service_,
                                                    std::move(owned_store));
  base::test::TestFuture<ProjectResumeFetchResult> reading_back;
  fetcher_->Fetch(/*force_refresh=*/true, reading_back.GetCallback());
  ReplyToRequest(MakeResponseWithCard("First"));
  ASSERT_FALSE(reading_back.IsReady());

  fetcher_->Reset();

  // The caller is answered by the reset.
  ASSERT_TRUE(reading_back.IsReady());
  EXPECT_TRUE(reading_back.Take().cards.empty());

  // A generation is in progress again when the read-back from before the
  // reset completes: it neither answers nor ends that generation.
  base::test::TestFuture<ProjectResumeFetchResult> next;
  fetcher_->Fetch(/*force_refresh=*/true, next.GetCallback());
  ASSERT_EQ(request_count_, 2);
  store->RunPendingReads();
  EXPECT_FALSE(next.IsReady());

  ReplyToRequest(MakeResponseWithCard("Second"));
  store->RunPendingReads();
  ProjectResumeFetchResult result = next.Take();
  ASSERT_EQ(result.cards.size(), 1u);
  EXPECT_EQ(result.cards[0].title(), "Second");
  EXPECT_EQ(request_count_, 2);
}

TEST_F(ProjectResumeFetcherTest,
       ForcedRefreshSupersedesInFlightCacheReadOnSuccess) {
  auto owned_store = std::make_unique<DeferredProjectResumeStore>();
  DeferredProjectResumeStore* store = owned_store.get();
  fetcher_ = std::make_unique<ProjectResumeFetcher>(&personal_context_service_,
                                                    std::move(owned_store));

  // Populate the cache with an initial snapshot.
  base::test::TestFuture<ProjectResumeFetchResult> initial;
  fetcher_->Fetch(/*force_refresh=*/true, initial.GetCallback());
  ReplyToRequest(MakeResponseWithCard("First"));
  store->RunPendingReads();
  ASSERT_EQ(initial.Take().cards.size(), 1u);

  // Start a non-forced fetch whose async cache read captures the pre-refresh
  // snapshot, then start a forced refresh before that read finishes.
  task_environment_.FastForwardBy(base::Hours(1));
  const base::Time refresh_time = base::Time::Now();
  base::test::TestFuture<ProjectResumeFetchResult> cached;
  base::test::TestFuture<ProjectResumeFetchResult> forced;
  fetcher_->Fetch(/*force_refresh=*/false, cached.GetCallback());
  ASSERT_EQ(store->pending_read_count(), 1u);
  fetcher_->Fetch(/*force_refresh=*/true, forced.GetCallback());
  ASSERT_EQ(request_count_, 2);

  // Complete the forced refresh and its snapshot read before the earlier
  // pre-refresh cache read finishes.
  ReplyToRequest(MakeResponseWithCard("Second"));
  ASSERT_EQ(store->pending_read_count(), 2u);
  store->RunNewestPendingRead();

  ASSERT_TRUE(cached.IsReady());
  ASSERT_TRUE(forced.IsReady());
  ProjectResumeFetchResult cached_result = cached.Take();
  ProjectResumeFetchResult forced_result = forced.Take();
  EXPECT_FALSE(cached_result.has_error);
  EXPECT_EQ(cached_result.last_generation_time, refresh_time);
  ASSERT_EQ(cached_result.cards.size(), 1u);
  EXPECT_EQ(cached_result.cards[0].title(), "Second");
  EXPECT_FALSE(forced_result.has_error);
  EXPECT_EQ(forced_result.last_generation_time, refresh_time);
  ASSERT_EQ(forced_result.cards.size(), 1u);
  EXPECT_EQ(forced_result.cards[0].title(), "Second");

  // Start another cached fetch, then let the superseded pre-refresh read finish
  // first: it must be ignored and must not deliver pre-refresh cards with the
  // post-refresh timestamp.
  base::test::TestFuture<ProjectResumeFetchResult> after;
  fetcher_->Fetch(/*force_refresh=*/false, after.GetCallback());
  ASSERT_EQ(store->pending_read_count(), 2u);
  store->RunOldestPendingRead();
  EXPECT_FALSE(after.IsReady());

  store->RunPendingReads();
  ASSERT_TRUE(after.IsReady());
  ProjectResumeFetchResult after_result = after.Take();
  EXPECT_FALSE(after_result.has_error);
  EXPECT_EQ(after_result.last_generation_time, refresh_time);
  ASSERT_EQ(after_result.cards.size(), 1u);
  EXPECT_EQ(after_result.cards[0].title(), "Second");
  EXPECT_EQ(request_count_, 2);
}

TEST_F(ProjectResumeFetcherTest,
       ForcedRefreshSupersedesInFlightCacheReadOnFailure) {
  auto owned_store = std::make_unique<DeferredProjectResumeStore>();
  DeferredProjectResumeStore* store = owned_store.get();
  fetcher_ = std::make_unique<ProjectResumeFetcher>(&personal_context_service_,
                                                    std::move(owned_store));

  // Populate the cache with an initial snapshot.
  base::test::TestFuture<ProjectResumeFetchResult> initial;
  fetcher_->Fetch(/*force_refresh=*/true, initial.GetCallback());
  ReplyToRequest(MakeResponseWithCard("First"));
  store->RunPendingReads();
  const base::Time initial_time = initial.Take().last_generation_time;

  // Start a non-forced fetch whose async cache read captures `"First"`, then
  // force a refresh. Let the cached entry expire before the refresh fails so
  // the post-failure snapshot is empty.
  base::test::TestFuture<ProjectResumeFetchResult> cached;
  base::test::TestFuture<ProjectResumeFetchResult> forced;
  fetcher_->Fetch(/*force_refresh=*/false, cached.GetCallback());
  ASSERT_EQ(store->pending_read_count(), 1u);
  fetcher_->Fetch(/*force_refresh=*/true, forced.GetCallback());
  ASSERT_EQ(request_count_, 2);

  task_environment_.FastForwardBy(features::kProjectResumeCacheTtl.Get() +
                                  base::Seconds(1));
  ReplyToRequest(MakeErrorResponse());
  ASSERT_EQ(store->pending_read_count(), 2u);
  store->RunNewestPendingRead();

  ASSERT_TRUE(cached.IsReady());
  ASSERT_TRUE(forced.IsReady());
  ProjectResumeFetchResult cached_result = cached.Take();
  ProjectResumeFetchResult forced_result = forced.Take();
  EXPECT_TRUE(cached_result.has_error);
  EXPECT_TRUE(cached_result.cards.empty());
  EXPECT_EQ(cached_result.last_generation_time, initial_time);
  EXPECT_TRUE(forced_result.has_error);
  EXPECT_TRUE(forced_result.cards.empty());
  EXPECT_EQ(forced_result.last_generation_time, initial_time);

  // Start another cached fetch, then let the superseded pre-refresh read finish
  // first: it must be ignored rather than pairing stale `"First"` cards with
  // `last_generation_failed_`.
  base::test::TestFuture<ProjectResumeFetchResult> after;
  fetcher_->Fetch(/*force_refresh=*/false, after.GetCallback());
  ASSERT_EQ(store->pending_read_count(), 2u);
  store->RunOldestPendingRead();
  EXPECT_FALSE(after.IsReady());
  EXPECT_EQ(request_count_, 2);

  // `after`'s own read sees the expired cache and starts a new request.
  store->RunPendingReads();
  EXPECT_FALSE(after.IsReady());
  EXPECT_EQ(request_count_, 3);
}

TEST_F(ProjectResumeFetcherTest, ResetDuringSetCards) {
  auto owned_store = std::make_unique<DeferredProjectResumeStore>();
  DeferredProjectResumeStore* store = owned_store.get();
  store->SetDeferWrites(true);
  fetcher_ = std::make_unique<ProjectResumeFetcher>(&personal_context_service_,
                                                    std::move(owned_store));

  base::test::TestFuture<ProjectResumeFetchResult> writing;
  fetcher_->Fetch(/*force_refresh=*/true, writing.GetCallback());
  ReplyToRequest(MakeResponseWithCard("First"));
  ASSERT_FALSE(writing.IsReady());
  EXPECT_EQ(store->pending_read_count(), 0u);

  fetcher_->Reset();
  ASSERT_TRUE(writing.IsReady());
  EXPECT_TRUE(writing.Take().has_error);

  // When the pre-reset `SetCards()` finishes, the cancelled callback does not
  // issue a read-back.
  store->RunPendingWrites();
  EXPECT_EQ(store->pending_read_count(), 0u);
}

TEST_F(ProjectResumeFetcherTest, DestructionAnswersWaitingCallers) {
  // Waiting for an async cache read.
  fetcher_ = std::make_unique<ProjectResumeFetcher>(
      &personal_context_service_,
      std::make_unique<DeferredProjectResumeStore>());
  base::test::TestFuture<ProjectResumeFetchResult> reading_cache;
  fetcher_->Fetch(/*force_refresh=*/false, reading_cache.GetCallback());
  ASSERT_EQ(request_count_, 0);

  fetcher_.reset();

  ASSERT_TRUE(reading_cache.IsReady());
  ProjectResumeFetchResult aborted_read = reading_cache.Take();
  EXPECT_TRUE(aborted_read.has_error);
  EXPECT_TRUE(aborted_read.cards.empty());

  // Waiting for an in-flight generation (including a caller folded in from a
  // superseded cache read).
  fetcher_ = std::make_unique<ProjectResumeFetcher>(
      &personal_context_service_,
      std::make_unique<DeferredProjectResumeStore>());
  base::test::TestFuture<ProjectResumeFetchResult> superseded_read;
  base::test::TestFuture<ProjectResumeFetchResult> generating;
  fetcher_->Fetch(/*force_refresh=*/false, superseded_read.GetCallback());
  fetcher_->Fetch(/*force_refresh=*/true, generating.GetCallback());
  ASSERT_EQ(request_count_, 1);

  fetcher_.reset();

  ASSERT_TRUE(superseded_read.IsReady());
  ASSERT_TRUE(generating.IsReady());
  ProjectResumeFetchResult aborted_generation = generating.Take();
  EXPECT_TRUE(aborted_generation.has_error);
  EXPECT_TRUE(aborted_generation.cards.empty());
  EXPECT_TRUE(superseded_read.Take().has_error);
}

}  // namespace
}  // namespace context_hub
