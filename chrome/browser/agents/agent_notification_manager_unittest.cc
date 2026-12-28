// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/agents/agent_notification_manager.h"

#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/functional/bind.h"
#include "base/scoped_observation.h"
#include "base/strings/string_number_conversions.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace agents {

namespace {

using ::base::test::ErrorIs;
using ::base::test::ValueIs;
using ::testing::HasSubstr;
using ::testing::InSequence;
using ::testing::StrictMock;

constexpr char kAgentA[] = "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
constexpr char kAgentB[] = "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";
constexpr char kUnregisteredAgent[] = "cccccccccccccccccccccccccccccccc";

class MockObserver : public AgentNotificationManager::Observer {
 public:
  MOCK_METHOD(void,
              OnNotificationsChanged,
              (const extensions::ExtensionId& extension_id),
              (override));
  MOCK_METHOD(void,
              OnNotificationClicked,
              (const extensions::ExtensionId& extension_id,
               const std::string& notification_id),
              (override));
  MOCK_METHOD(void,
              OnNotificationDismissed,
              (const extensions::ExtensionId& extension_id,
               const std::string& notification_id),
              (override));
};

AgentNotificationContent MakeContent(std::optional<std::string> id,
                                     std::u16string title) {
  AgentNotificationContent content;
  content.id = std::move(id);
  content.title = std::move(title);
  return content;
}

}  // namespace

class AgentNotificationManagerTest : public testing::Test {
 protected:
  AgentNotificationManagerTest()
      : registered_agents_({kAgentA, kAgentB}),
        manager_(base::BindRepeating(
            &AgentNotificationManagerTest::IsAgentRegistered,
            base::Unretained(this))) {}

  bool IsAgentRegistered(const extensions::ExtensionId& extension_id) const {
    return registered_agents_.contains(extension_id);
  }

  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::flat_set<extensions::ExtensionId> registered_agents_;
  AgentNotificationManager manager_;
};

TEST_F(AgentNotificationManagerTest, DeliverMintsIdAndUpsertsInPlace) {
  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentNotificationManager,
                          AgentNotificationManager::Observer>
      observation(&observer);
  observation.Observe(&manager_);

  // Deliver two notifications; first uses a minted ID and optional fields.
  AgentNotificationContent first = MakeContent(std::nullopt, u"First title");
  first.body = u"Initial details";
  first.type = AgentNotificationIndicatorType::kDone;

  ASSERT_OK_AND_ASSIGN(std::string first_id,
                       manager_.Deliver(kAgentA, std::move(first)));
  EXPECT_FALSE(first_id.empty());
  const base::Time first_time = base::Time::Now();

  ASSERT_OK_AND_ASSIGN(
      std::string second_id,
      manager_.Deliver(kAgentA, MakeContent("n2", u"Second title")));
  EXPECT_EQ(second_id, "n2");

  // Upserting the first notification keeps it in place (index 0), updates its
  // timestamp, and clears omitted optional fields.
  task_environment_.AdvanceClock(base::Seconds(5));
  ASSERT_OK_AND_ASSIGN(
      std::string updated_id,
      manager_.Deliver(kAgentA, MakeContent(first_id, u"Updated title")));
  EXPECT_EQ(updated_id, first_id);

  EXPECT_CALL(observer, OnNotificationsChanged(kAgentA)).Times(3);
  task_environment_.RunUntilIdle();

  std::vector<AgentDeliveredNotification> delivered =
      manager_.GetDelivered(kAgentA);
  ASSERT_EQ(delivered.size(), 2u);
  EXPECT_EQ(delivered[0].id, first_id);
  EXPECT_EQ(delivered[0].content.id, first_id);
  EXPECT_EQ(delivered[0].content.title, u"Updated title");
  EXPECT_TRUE(delivered[0].content.body.empty());
  EXPECT_EQ(delivered[0].content.type, std::nullopt);
  EXPECT_GT(delivered[0].timestamp, first_time);
  EXPECT_EQ(delivered[1].id, "n2");
}

TEST_F(AgentNotificationManagerTest, RejectsInvalidContentWithoutNotifying) {
  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentNotificationManager,
                          AgentNotificationManager::Observer>
      observation(&observer);
  observation.Observe(&manager_);

  // Empty or unregistered extension ID is rejected.
  EXPECT_THAT(manager_.Deliver("", MakeContent("n1", u"Title")),
              ErrorIs(HasSubstr("Extension ID")));
  EXPECT_THAT(manager_.Deliver(kUnregisteredAgent, MakeContent("n1", u"Title")),
              ErrorIs(HasSubstr("not registered")));

  // Empty title is rejected.
  EXPECT_THAT(manager_.Deliver(kAgentA, MakeContent("n1", u"")),
              ErrorIs(HasSubstr("title")));

  // Explicit empty ID is rejected (distinct from std::nullopt).
  EXPECT_THAT(manager_.Deliver(kAgentA, MakeContent("", u"Title")),
              ErrorIs(HasSubstr("Notification ID")));

  task_environment_.RunUntilIdle();
  EXPECT_TRUE(manager_.GetDelivered(kAgentA).empty());
}

TEST_F(AgentNotificationManagerTest, EnforcesPerAgentCapWhileAllowingUpsert) {
  for (int i = 0; i < 50; ++i) {
    EXPECT_TRUE(
        manager_
            .Deliver(kAgentA,
                     MakeContent("id-" + base::NumberToString(i), u"Title"))
            .has_value());
  }
  task_environment_.RunUntilIdle();

  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentNotificationManager,
                          AgentNotificationManager::Observer>
      observation(&observer);
  observation.Observe(&manager_);

  // Inserting a 51st distinct notification (explicit or minted ID) fails with a
  // limit error and does not notify observers.
  EXPECT_THAT(manager_.Deliver(kAgentA, MakeContent("id-50", u"Overflow")),
              ErrorIs(HasSubstr("50")));
  EXPECT_THAT(manager_.Deliver(kAgentA, MakeContent(std::nullopt, u"Overflow")),
              ErrorIs(HasSubstr("50")));
  // Explicit empty ID still fails validation rather than silently minting.
  EXPECT_THAT(manager_.Deliver(kAgentA, MakeContent("", u"Overflow")),
              ErrorIs(HasSubstr("Notification ID")));
  task_environment_.RunUntilIdle();

  // Updating an existing ID at the cap still succeeds.
  EXPECT_CALL(observer, OnNotificationsChanged(kAgentA));
  EXPECT_THAT(manager_.Deliver(kAgentA, MakeContent("id-0", u"Replaced")),
              ValueIs("id-0"));

  // Another agent has an independent 50-notification quota.
  EXPECT_CALL(observer, OnNotificationsChanged(kAgentB));
  EXPECT_TRUE(manager_.Deliver(kAgentB, MakeContent("b-0", u"Other agent"))
                  .has_value());
  task_environment_.RunUntilIdle();
}

TEST_F(AgentNotificationManagerTest, RemoveDeliveredAndRemoveAll) {
  ASSERT_TRUE(manager_.Deliver(kAgentA, MakeContent("n1", u"One")).has_value());
  ASSERT_TRUE(manager_.Deliver(kAgentA, MakeContent("n2", u"Two")).has_value());
  ASSERT_TRUE(
      manager_.Deliver(kAgentB, MakeContent("b1", u"Other")).has_value());
  task_environment_.RunUntilIdle();

  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentNotificationManager,
                          AgentNotificationManager::Observer>
      observation(&observer);
  observation.Observe(&manager_);

  // No-op removals (empty list or missing ID) remove nothing and do not notify.
  EXPECT_FALSE(manager_.RemoveDelivered(kAgentA, {}));
  EXPECT_FALSE(manager_.RemoveDelivered(kAgentA, {"missing"}));
  task_environment_.RunUntilIdle();
  EXPECT_EQ(manager_.GetDelivered(kAgentA).size(), 2u);

  // Removing notifications fires OnNotificationsChanged (never
  // OnNotificationDismissed).
  EXPECT_CALL(observer, OnNotificationsChanged(kAgentA)).Times(2);
  EXPECT_TRUE(manager_.RemoveDelivered(kAgentA, {"n1", "missing"}));

  std::vector<AgentDeliveredNotification> remaining =
      manager_.GetDelivered(kAgentA);
  ASSERT_EQ(remaining.size(), 1u);
  EXPECT_EQ(remaining[0].id, "n2");

  EXPECT_TRUE(manager_.RemoveAllDelivered(kAgentA));
  EXPECT_FALSE(manager_.RemoveAllDelivered(kAgentA));
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(manager_.GetDelivered(kAgentA).empty());
  EXPECT_EQ(manager_.GetDelivered(kAgentB).size(), 1u);
}

TEST_F(AgentNotificationManagerTest, DismissNotificationNotifiesObservers) {
  ASSERT_TRUE(manager_.Deliver(kAgentA, MakeContent("n1", u"One")).has_value());
  task_environment_.RunUntilIdle();

  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentNotificationManager,
                          AgentNotificationManager::Observer>
      observation(&observer);
  observation.Observe(&manager_);

  {
    InSequence seq;
    EXPECT_CALL(observer, OnNotificationDismissed(kAgentA, "n1"));
    EXPECT_CALL(observer, OnNotificationsChanged(kAgentA));
  }

  EXPECT_TRUE(manager_.DismissNotification(kAgentA, "n1"));
  EXPECT_FALSE(manager_.DismissNotification(kAgentA, "n1"));
  task_environment_.RunUntilIdle();
  EXPECT_TRUE(manager_.GetDelivered(kAgentA).empty());
}

TEST_F(AgentNotificationManagerTest, ClearAllEmptiesStoreAndCancelsCallbacks) {
  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentNotificationManager,
                          AgentNotificationManager::Observer>
      observation(&observer);
  observation.Observe(&manager_);

  ASSERT_TRUE(manager_.Deliver(kAgentA, MakeContent("n1", u"One")).has_value());
  ASSERT_TRUE(manager_.Deliver(kAgentB, MakeContent("b1", u"Two")).has_value());

  // ClearAll() invalidates queued async notifications and does not notify.
  manager_.ClearAll();
  task_environment_.RunUntilIdle();

  EXPECT_TRUE(manager_.GetDelivered(kAgentA).empty());
  EXPECT_TRUE(manager_.GetDelivered(kAgentB).empty());
}

TEST_F(AgentNotificationManagerTest, ClickNotifiesWithoutRemoving) {
  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentNotificationManager,
                          AgentNotificationManager::Observer>
      observation(&observer);
  observation.Observe(&manager_);

  EXPECT_CALL(observer, OnNotificationsChanged(kAgentA));
  ASSERT_TRUE(manager_.Deliver(kAgentA, MakeContent("n1", u"Hi")).has_value());
  task_environment_.RunUntilIdle();

  EXPECT_CALL(observer, OnNotificationClicked(kAgentA, "n1"));
  EXPECT_TRUE(manager_.ClickNotification(kAgentA, "n1"));
  EXPECT_FALSE(manager_.ClickNotification(kAgentA, "missing"));
  task_environment_.RunUntilIdle();

  ASSERT_EQ(1u, manager_.GetDelivered(kAgentA).size());
  EXPECT_EQ("n1", manager_.GetDelivered(kAgentA)[0].id);
}

TEST_F(AgentNotificationManagerTest,
       UnregisteredAgentSkipsPendingClickAndDismissCallbacks) {
  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentNotificationManager,
                          AgentNotificationManager::Observer>
      observation(&observer);
  observation.Observe(&manager_);

  EXPECT_CALL(observer, OnNotificationsChanged(kAgentA));
  ASSERT_TRUE(manager_.Deliver(kAgentA, MakeContent("n1", u"Hi")).has_value());
  task_environment_.RunUntilIdle();

  EXPECT_CALL(observer, OnNotificationsChanged(kAgentA));
  ASSERT_TRUE(manager_.ClickNotification(kAgentA, "n1"));
  ASSERT_TRUE(manager_.DismissNotification(kAgentA, "n1"));
  registered_agents_.erase(kAgentA);
  EXPECT_FALSE(manager_.RemoveAllDelivered(kAgentA));
  task_environment_.RunUntilIdle();
}

TEST_F(AgentNotificationManagerTest,
       RemoveAllDeliveredPreservesPendingClickAndDismissCallbacks) {
  StrictMock<MockObserver> observer;
  base::ScopedObservation<AgentNotificationManager,
                          AgentNotificationManager::Observer>
      observation(&observer);
  observation.Observe(&manager_);

  EXPECT_CALL(observer, OnNotificationsChanged(kAgentA)).Times(2);
  ASSERT_TRUE(manager_.Deliver(kAgentA, MakeContent("n1", u"One")).has_value());
  ASSERT_TRUE(manager_.Deliver(kAgentA, MakeContent("n2", u"Two")).has_value());
  task_environment_.RunUntilIdle();

  EXPECT_CALL(observer, OnNotificationClicked(kAgentA, "n1"));
  EXPECT_CALL(observer, OnNotificationDismissed(kAgentA, "n2"));
  EXPECT_CALL(observer, OnNotificationsChanged(kAgentA)).Times(2);
  ASSERT_TRUE(manager_.ClickNotification(kAgentA, "n1"));
  ASSERT_TRUE(manager_.DismissNotification(kAgentA, "n2"));
  EXPECT_TRUE(manager_.RemoveAllDelivered(kAgentA));
  EXPECT_TRUE(manager_.GetDelivered(kAgentA).empty());
  task_environment_.RunUntilIdle();
}

}  // namespace agents
