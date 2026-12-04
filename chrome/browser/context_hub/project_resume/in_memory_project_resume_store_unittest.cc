// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/context_hub/project_resume/in_memory_project_resume_store.h"

#include <stddef.h>

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/protobuf_matchers.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/time/time_override.h"
#include "chrome/browser/context_hub/features.h"
#include "chrome/browser/ui/webui/context_hub/context_hub.mojom-features.h"
#include "components/personal_context/proto/features/project_resume.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace context_hub {
namespace {

using personal_context::proto::ProjectCard;

ProjectCard MakeCard(const std::string& card_id) {
  ProjectCard card;
  card.set_card_id(card_id);
  card.set_title(card_id);
  return card;
}

// Returns the snapshot that `store` passes to its `GetCards()` callback.
std::optional<std::vector<ProjectCard>> GetCards(
    InMemoryProjectResumeStore& store) {
  base::test::TestFuture<std::optional<std::vector<ProjectCard>>> future;
  store.GetCards(future.GetCallback());
  return future.Take();
}

class InMemoryProjectResumeStoreTest : public ::testing::Test {
 protected:
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
};

TEST_F(InMemoryProjectResumeStoreTest, EmptyInitially) {
  InMemoryProjectResumeStore store;

  EXPECT_FALSE(GetCards(store).has_value());
}

TEST_F(InMemoryProjectResumeStoreTest, SetAndGetCards) {
  InMemoryProjectResumeStore store;
  ProjectCard card = MakeCard("kitchen_remodel");
  card.set_summary("Waiting on final cabinet quote.");
  card.set_status(ProjectCard::STATUS_WAITING);
  ProjectCard::PendingAction* action = card.add_pending_actions();
  action->set_text("Reply to contractor");
  action->set_type(ProjectCard::PendingAction::TYPE_REPLY);
  ProjectCard::Resource* resource = card.add_resources();
  resource->set_reason("Floor plan");
  resource->mutable_source_reference()->mutable_drive()->set_name("Floor plan");
  resource->mutable_source_reference()->mutable_drive()->set_url(
      "https://docs.google.com/document/d/1");

  store.SetCards({card}, base::DoNothing());

  std::optional<std::vector<ProjectCard>> cached = GetCards(store);
  ASSERT_TRUE(cached.has_value());
  ASSERT_EQ(cached->size(), 1u);
  EXPECT_THAT((*cached)[0], base::test::EqualsProto(card));
}

TEST_F(InMemoryProjectResumeStoreTest, SetCardsReplacesPreviousSnapshot) {
  InMemoryProjectResumeStore store;
  store.SetCards({MakeCard("old_1"), MakeCard("old_2")}, base::DoNothing());

  store.SetCards({MakeCard("new")}, base::DoNothing());

  std::optional<std::vector<ProjectCard>> cached = GetCards(store);
  ASSERT_TRUE(cached.has_value());
  ASSERT_EQ(cached->size(), 1u);
  EXPECT_EQ((*cached)[0].card_id(), "new");
}

TEST_F(InMemoryProjectResumeStoreTest, EmptySnapshotStillCachedWithinTtl) {
  InMemoryProjectResumeStore store;

  store.SetCards({}, base::DoNothing());

  std::optional<std::vector<ProjectCard>> cached = GetCards(store);
  ASSERT_TRUE(cached.has_value());
  EXPECT_TRUE(cached->empty());
}

TEST_F(InMemoryProjectResumeStoreTest, SetCardsKeepsFirstMaxProjectCards) {
  InMemoryProjectResumeStore store;
  std::vector<ProjectCard> cards;
  for (size_t i = 0; i < InMemoryProjectResumeStore::kMaxProjectCards + 1;
       ++i) {
    cards.push_back(MakeCard(base::NumberToString(i)));
  }

  store.SetCards(std::move(cards), base::DoNothing());

  std::optional<std::vector<ProjectCard>> cached = GetCards(store);
  ASSERT_TRUE(cached.has_value());
  ASSERT_EQ(cached->size(), InMemoryProjectResumeStore::kMaxProjectCards);
  EXPECT_EQ(cached->front().card_id(), "0");
  EXPECT_EQ(
      cached->back().card_id(),
      base::NumberToString(InMemoryProjectResumeStore::kMaxProjectCards - 1));
}

TEST_F(InMemoryProjectResumeStoreTest, ExpiresAfterDefaultTtl) {
  InMemoryProjectResumeStore store;
  store.SetCards({MakeCard("launch")}, base::DoNothing());

  task_environment_.FastForwardBy(base::Hours(24));
  EXPECT_TRUE(GetCards(store).has_value());

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(GetCards(store).has_value());
}

TEST_F(InMemoryProjectResumeStoreTest, ExpiresAfterTtlFromFeatureParam) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeatureWithParameters(
      browser::context_hub::mojom::kProjectResume,
      {{features::kProjectResumeCacheTtl.name, "1h"}});
  InMemoryProjectResumeStore store;
  store.SetCards({MakeCard("launch")}, base::DoNothing());

  task_environment_.FastForwardBy(base::Hours(1));
  EXPECT_TRUE(GetCards(store).has_value());

  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_FALSE(GetCards(store).has_value());
}

TEST_F(InMemoryProjectResumeStoreTest, SetCardsRestartsTtl) {
  InMemoryProjectResumeStore store;
  store.SetCards({MakeCard("launch")}, base::DoNothing());
  task_environment_.FastForwardBy(base::Hours(23));

  store.SetCards({MakeCard("launch")}, base::DoNothing());
  task_environment_.FastForwardBy(base::Hours(2));

  EXPECT_TRUE(GetCards(store).has_value());
}

TEST_F(InMemoryProjectResumeStoreTest, SetCardsAndClearRunCallbacks) {
  InMemoryProjectResumeStore store;

  base::test::TestFuture<void> set_future;
  store.SetCards({MakeCard("launch")}, set_future.GetCallback());
  EXPECT_TRUE(set_future.Wait());

  base::test::TestFuture<void> clear_future;
  store.Clear(clear_future.GetCallback());
  EXPECT_TRUE(clear_future.Wait());
}

TEST_F(InMemoryProjectResumeStoreTest, SetCardsAndClearAcceptNullCallbacks) {
  InMemoryProjectResumeStore store;

  store.SetCards({MakeCard("launch")}, ProjectResumeStore::OperationCallback());
  EXPECT_TRUE(GetCards(store).has_value());

  store.Clear(ProjectResumeStore::OperationCallback());
  EXPECT_FALSE(GetCards(store).has_value());
}

TEST_F(InMemoryProjectResumeStoreTest, ClearRemovesSnapshot) {
  InMemoryProjectResumeStore store;
  store.SetCards({MakeCard("oncall")}, base::DoNothing());

  store.Clear(base::DoNothing());

  EXPECT_FALSE(GetCards(store).has_value());
}

// Wall clock returned by `base::Time::Now()` in the test below. Mock time in
// `TaskEnvironment` can only move forward, so this test overrides the clock
// directly instead of using the fixture.
base::Time g_wall_clock_now;

base::Time WallClockNow() {
  return g_wall_clock_now;
}

TEST(InMemoryProjectResumeStoreClockTest, ExpiresWhenWallClockMovesBackward) {
  g_wall_clock_now = base::Time::FromSecondsSinceUnixEpoch(1'000'000);
  base::subtle::ScopedTimeClockOverrides clock_overrides(
      &WallClockNow, /*time_ticks_override=*/nullptr,
      /*thread_ticks_override=*/nullptr);
  InMemoryProjectResumeStore store;
  store.SetCards({MakeCard("launch")}, base::DoNothing());
  ASSERT_TRUE(GetCards(store).has_value());

  g_wall_clock_now -= base::Minutes(1);
  EXPECT_FALSE(GetCards(store).has_value());

  // The expired snapshot was discarded, so it does not reappear once the wall
  // clock is past the stored update time again.
  g_wall_clock_now += base::Minutes(2);
  EXPECT_FALSE(GetCards(store).has_value());
}

}  // namespace
}  // namespace context_hub
