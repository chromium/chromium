// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/public/common/memory_coordinator/predicate_memory_coordinator_policy.h"

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "base/hash/hash.h"
#include "base/memory_coordinator/memory_coordinator_features.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "content/common/memory_coordinator/memory_consumer_group_host.h"
#include "content/common/memory_coordinator/memory_coordinator_policy_manager.h"
#include "content/public/common/memory_consumer_update.h"
#include "content/public/common/memory_coordinator/memory_coordinator_policy.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace content {

namespace {

using ::testing::_;
using ::testing::Mock;
using ::testing::UnorderedElementsAre;

constexpr base::MemoryConsumerTraits kTestTraits(
    base::MemoryConsumerTraits::EstimatedMemoryUsage::kSmall,
    base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kReads,
    base::MemoryConsumerTraits::InformationRetention::kLossless,
    base::MemoryConsumerTraits::ExecutionType::kSynchronous);

class MockMemoryConsumerGroupHost : public MemoryConsumerGroupHost {
 public:
  MOCK_METHOD(void,
              UpdateConsumers,
              (std::vector<MemoryConsumerUpdate> updates),
              (override));
  MOCK_METHOD(void,
              SetOverrideLimit,
              (uint32_t, base::MemoryLimit),
              (override));
  MOCK_METHOD(void,
              ClearOverrideLimit,
              (uint32_t, base::MemoryLimit),
              (override));
  MOCK_METHOD(void,
              ReclaimMemory,
              (base::MemoryConsumerTraits::MemoryType, base::MemoryLimit),
              (override));
};

}  // namespace

class PredicateMemoryCoordinatorPolicyTest : public testing::Test {
 protected:
  MemoryCoordinatorPolicyManager& policy_manager() { return policy_manager_; }

 private:
  base::test::TaskEnvironment task_environment_;
  MemoryCoordinatorPolicyManager policy_manager_;
};

TEST_F(PredicateMemoryCoordinatorPolicyTest, Persistence) {
  MockMemoryConsumerGroupHost host;
  const ChildProcessId kChildId;
  const ChildProcessId kOtherChildId(1);

  policy_manager().AddMemoryConsumerGroupHost(PROCESS_TYPE_BROWSER, kChildId,
                                              &host);
  policy_manager().AddMemoryConsumerGroupHost(PROCESS_TYPE_BROWSER,
                                              kOtherChildId, &host);

  PredicateMemoryCoordinatorPolicy policy(
      policy_manager(),
      base::BindRepeating(
          [](uint32_t consumer_id, std::string_view consumer_name,
             base::MemoryConsumerTraits traits, ProcessType process_type,
             ChildProcessId child_process_id) {
            // Only match consumers in the primary process (kChildId).
            return child_process_id.is_null();
          }));
  MemoryCoordinatorPolicyRegistration registration(policy_manager(), policy);

  policy.SetLimit(base::MemoryLimit::FromPercent(50), true);

  // A consumer added AFTER the limit was set should immediately receive it if
  // it matches the predicate.
  const std::string kConsumerName1 = "consumer1";
  const uint32_t kConsumerId1 = base::PersistentHash(kConsumerName1);

  EXPECT_CALL(host,
              UpdateConsumers(UnorderedElementsAre(MemoryConsumerUpdate{
                  kConsumerId1, base::MemoryLimit::FromPercent(50), true})));
  policy_manager().OnConsumerGroupAdded(kConsumerId1, kConsumerName1,
                                        kTestTraits, kChildId);
  Mock::VerifyAndClearExpectations(&host);

  // A consumer added AFTER the limit was set should NOT receive it if it
  // doesn't match the predicate.
  const std::string kConsumerName2 = "consumer2";
  const uint32_t kConsumerId2 = base::PersistentHash(kConsumerName2);

  EXPECT_CALL(host, UpdateConsumers(_)).Times(0);
  policy_manager().OnConsumerGroupAdded(kConsumerId2, kConsumerName2,
                                        kTestTraits, kOtherChildId);
  Mock::VerifyAndClearExpectations(&host);

  policy_manager().OnConsumerGroupRemoved(kConsumerId1, kChildId);
  policy_manager().OnConsumerGroupRemoved(kConsumerId2, kOtherChildId);
  policy_manager().RemoveMemoryConsumerGroupHost(kChildId);
  policy_manager().RemoveMemoryConsumerGroupHost(kOtherChildId);
}

TEST_F(PredicateMemoryCoordinatorPolicyTest, SetLimit) {
  MockMemoryConsumerGroupHost host;
  const ChildProcessId kChildId;

  policy_manager().AddMemoryConsumerGroupHost(PROCESS_TYPE_BROWSER, kChildId,
                                              &host);

  const std::string kConsumerName1 = "consumer1";
  const uint32_t kConsumerId1 = base::PersistentHash(kConsumerName1);
  const std::string kConsumerName2 = "consumer2";
  const uint32_t kConsumerId2 = base::PersistentHash(kConsumerName2);

  policy_manager().OnConsumerGroupAdded(kConsumerId1, kConsumerName1,
                                        kTestTraits, kChildId);
  policy_manager().OnConsumerGroupAdded(kConsumerId2, kConsumerName2,
                                        kTestTraits, kChildId);

  PredicateMemoryCoordinatorPolicy policy(
      policy_manager(),
      base::BindRepeating(
          [](uint32_t consumer_id, std::string_view consumer_name,
             base::MemoryConsumerTraits traits, ProcessType process_type,
             ChildProcessId child_process_id) {
            return child_process_id.is_null();
          }));
  MemoryCoordinatorPolicyRegistration registration(policy_manager(), policy);

  // Updating the limit should update all matching existing consumers.
  EXPECT_CALL(
      host, UpdateConsumers(UnorderedElementsAre(
                MemoryConsumerUpdate{kConsumerId1,
                                     base::MemoryLimit::FromPercent(50), true},
                MemoryConsumerUpdate{
                    kConsumerId2, base::MemoryLimit::FromPercent(50), true})));
  policy.SetLimit(base::MemoryLimit::FromPercent(50), true);
  Mock::VerifyAndClearExpectations(&host);

  // Resetting the limit should update all matching existing consumers.
  EXPECT_CALL(
      host, UpdateConsumers(UnorderedElementsAre(
                MemoryConsumerUpdate{kConsumerId1, base::MemoryLimit::Default(),
                                     false},
                MemoryConsumerUpdate{kConsumerId2, base::MemoryLimit::Default(),
                                     false})));
  policy.SetLimit(base::MemoryLimit::Default(), false);
  Mock::VerifyAndClearExpectations(&host);

  policy_manager().OnConsumerGroupRemoved(kConsumerId1, kChildId);
  policy_manager().OnConsumerGroupRemoved(kConsumerId2, kChildId);
  policy_manager().RemoveMemoryConsumerGroupHost(kChildId);
}

TEST_F(PredicateMemoryCoordinatorPolicyTest, ChangeReleaseMemory) {
  MockMemoryConsumerGroupHost host;
  const ChildProcessId kChildId;

  policy_manager().AddMemoryConsumerGroupHost(PROCESS_TYPE_BROWSER, kChildId,
                                              &host);

  const std::string kConsumerName = "consumer1";
  const uint32_t kConsumerId = base::PersistentHash(kConsumerName);

  policy_manager().OnConsumerGroupAdded(kConsumerId, kConsumerName, kTestTraits,
                                        kChildId);

  PredicateMemoryCoordinatorPolicy policy(
      policy_manager(),
      base::BindRepeating(
          [](uint32_t consumer_id, std::string_view consumer_name,
             base::MemoryConsumerTraits traits, ProcessType process_type,
             ChildProcessId child_process_id) {
            return child_process_id.is_null();
          }));
  MemoryCoordinatorPolicyRegistration registration(policy_manager(), policy);

  // Initial set limit.
  EXPECT_CALL(host,
              UpdateConsumers(UnorderedElementsAre(MemoryConsumerUpdate{
                  kConsumerId, base::MemoryLimit::FromPercent(50), false})));
  policy.SetLimit(base::MemoryLimit::FromPercent(50), false);
  Mock::VerifyAndClearExpectations(&host);

  // If the limit is the same but release_memory changes, the limit update
  // should be std::nullopt.
  EXPECT_CALL(host, UpdateConsumers(UnorderedElementsAre(MemoryConsumerUpdate{
                        kConsumerId, std::nullopt, true})));
  policy.SetLimit(base::MemoryLimit::FromPercent(50), true);
  Mock::VerifyAndClearExpectations(&host);

  policy_manager().OnConsumerGroupRemoved(kConsumerId, kChildId);
  policy_manager().RemoveMemoryConsumerGroupHost(kChildId);
}

TEST_F(PredicateMemoryCoordinatorPolicyTest, ReleaseMemory) {
  MockMemoryConsumerGroupHost host;
  const ChildProcessId kChildId;
  const ChildProcessId kOtherChildId(1);

  policy_manager().AddMemoryConsumerGroupHost(PROCESS_TYPE_BROWSER, kChildId,
                                              &host);
  policy_manager().AddMemoryConsumerGroupHost(PROCESS_TYPE_RENDERER,
                                              kOtherChildId, &host);

  const std::string kConsumerName1 = "consumer1";
  const uint32_t kConsumerId1 = base::PersistentHash(kConsumerName1);
  const std::string kConsumerName2 = "consumer2";
  const uint32_t kConsumerId2 = base::PersistentHash(kConsumerName2);
  const std::string kConsumerName3 = "consumer3";
  const uint32_t kConsumerId3 = base::PersistentHash(kConsumerName3);

  policy_manager().OnConsumerGroupAdded(kConsumerId1, kConsumerName1,
                                        kTestTraits, kChildId);
  policy_manager().OnConsumerGroupAdded(kConsumerId2, kConsumerName2,
                                        kTestTraits, kChildId);
  // Doesn't match the predicate.
  policy_manager().OnConsumerGroupAdded(kConsumerId3, kConsumerName3,
                                        kTestTraits, kOtherChildId);

  PredicateMemoryCoordinatorPolicy policy(
      policy_manager(),
      base::BindRepeating(
          [](uint32_t consumer_id, std::string_view consumer_name,
             base::MemoryConsumerTraits traits, ProcessType process_type,
             ChildProcessId child_process_id) {
            return child_process_id.is_null();
          }));
  MemoryCoordinatorPolicyRegistration registration(policy_manager(), policy);

  // Only consumers that match both the predicate and the filter are asked to
  // release memory, and their limit doesn't change.
  EXPECT_CALL(host, UpdateConsumers(UnorderedElementsAre(MemoryConsumerUpdate{
                        kConsumerId1, std::nullopt, true})));
  policy.ReleaseMemory([&](uint32_t consumer_id, std::string_view consumer_name,
                           base::MemoryConsumerTraits traits,
                           ProcessType process_type,
                           ChildProcessId child_process_id) {
    return consumer_id == kConsumerId1 || consumer_id == kConsumerId3;
  });
  Mock::VerifyAndClearExpectations(&host);

  // The release request doesn't apply to consumers added later.
  const std::string kConsumerName4 = "consumer4";
  const uint32_t kConsumerId4 = base::PersistentHash(kConsumerName4);
  EXPECT_CALL(host, UpdateConsumers(_)).Times(0);
  policy_manager().OnConsumerGroupAdded(kConsumerId4, kConsumerName4,
                                        kTestTraits, kChildId);
  Mock::VerifyAndClearExpectations(&host);

  policy_manager().OnConsumerGroupRemoved(kConsumerId1, kChildId);
  policy_manager().OnConsumerGroupRemoved(kConsumerId2, kChildId);
  policy_manager().OnConsumerGroupRemoved(kConsumerId3, kOtherChildId);
  policy_manager().OnConsumerGroupRemoved(kConsumerId4, kChildId);
  policy_manager().RemoveMemoryConsumerGroupHost(kChildId);
  policy_manager().RemoveMemoryConsumerGroupHost(kOtherChildId);
}

TEST_F(PredicateMemoryCoordinatorPolicyTest, DefaultStatePersistence) {
  MockMemoryConsumerGroupHost host;
  const ChildProcessId kChildId;

  policy_manager().AddMemoryConsumerGroupHost(PROCESS_TYPE_BROWSER, kChildId,
                                              &host);

  PredicateMemoryCoordinatorPolicy policy(
      policy_manager(),
      base::BindRepeating(
          [](uint32_t consumer_id, std::string_view consumer_name,
             base::MemoryConsumerTraits traits, ProcessType process_type,
             ChildProcessId child_process_id) {
            return child_process_id.is_null();
          }));
  MemoryCoordinatorPolicyRegistration registration(policy_manager(), policy);

  // Adding a consumer when the policy is in its default state (100% limit,
  // no release) should NOT trigger an update.
  const std::string kConsumerName = "consumer1";
  const uint32_t kConsumerId = base::PersistentHash(kConsumerName);

  EXPECT_CALL(host, UpdateConsumers(_)).Times(0);
  policy_manager().OnConsumerGroupAdded(kConsumerId, kConsumerName, kTestTraits,
                                        kChildId);
  Mock::VerifyAndClearExpectations(&host);

  policy_manager().OnConsumerGroupRemoved(kConsumerId, kChildId);
  policy_manager().RemoveMemoryConsumerGroupHost(kChildId);
}

TEST_F(PredicateMemoryCoordinatorPolicyTest, ObserverLifecycle) {
  PredicateMemoryCoordinatorPolicy::ConsumerPredicate predicate =
      base::BindRepeating(
          [](uint32_t consumer_id, std::string_view consumer_name,
             base::MemoryConsumerTraits traits, ProcessType process_type,
             ChildProcessId child_process_id) { return true; });

  // When a consumer is added, it should only be notified if the policy state
  // hasn't been destroyed.
  MockMemoryConsumerGroupHost host;
  const ChildProcessId kChildId;
  policy_manager().AddMemoryConsumerGroupHost(PROCESS_TYPE_BROWSER, kChildId,
                                              &host);

  const std::string kConsumerName = "consumer1";
  const uint32_t kConsumerId = base::PersistentHash(kConsumerName);

  {
    PredicateMemoryCoordinatorPolicy policy(policy_manager(), predicate);
    MemoryCoordinatorPolicyRegistration registration(policy_manager(), policy);
    policy.SetLimit(base::MemoryLimit::FromPercent(50), false);

    EXPECT_CALL(host, UpdateConsumers(_)).Times(1);
    policy_manager().OnConsumerGroupAdded(kConsumerId, kConsumerName,
                                          kTestTraits, kChildId);
    Mock::VerifyAndClearExpectations(&host);
    policy_manager().OnConsumerGroupRemoved(kConsumerId, kChildId);
  }

  // After destruction, it should no longer be an observer.
  EXPECT_CALL(host, UpdateConsumers(_)).Times(0);
  policy_manager().OnConsumerGroupAdded(kConsumerId, kConsumerName, kTestTraits,
                                        kChildId);
  Mock::VerifyAndClearExpectations(&host);

  policy_manager().OnConsumerGroupRemoved(kConsumerId, kChildId);
  policy_manager().RemoveMemoryConsumerGroupHost(kChildId);
}

TEST_F(PredicateMemoryCoordinatorPolicyTest,
       RepeatedReleaseForStatelessConsumers) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndEnableFeature(base::kStatefulMemoryPressure);

  MockMemoryConsumerGroupHost host;
  const ChildProcessId kChildId;

  policy_manager().AddMemoryConsumerGroupHost(PROCESS_TYPE_BROWSER, kChildId,
                                              &host);

  // Define traits for stateful and stateless consumers.
  constexpr base::MemoryConsumerTraits kStatefulTraits(
      base::MemoryConsumerTraits::EstimatedMemoryUsage::kSmall,
      base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kReads,
      base::MemoryConsumerTraits::InformationRetention::kLossless,
      base::MemoryConsumerTraits::ExecutionType::
          kSynchronous);  // Default is stateful (kYes)

  constexpr base::MemoryConsumerTraits kStatelessTraits(
      base::MemoryConsumerTraits::EstimatedMemoryUsage::kSmall,
      base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kReads,
      base::MemoryConsumerTraits::InformationRetention::kLossless,
      base::MemoryConsumerTraits::ExecutionType::kSynchronous,
      base::MemoryConsumerTraits::IsStateful::kNo);

  const std::string kStatefulName = "stateful";
  const uint32_t kStatefulId = base::PersistentHash(kStatefulName);
  const std::string kStatelessName = "stateless";
  const uint32_t kStatelessId = base::PersistentHash(kStatelessName);

  policy_manager().OnConsumerGroupAdded(kStatefulId, kStatefulName,
                                        kStatefulTraits, kChildId);
  policy_manager().OnConsumerGroupAdded(kStatelessId, kStatelessName,
                                        kStatelessTraits, kChildId);

  PredicateMemoryCoordinatorPolicy policy(
      policy_manager(),
      base::BindRepeating(
          [](uint32_t consumer_id, std::string_view consumer_name,
             base::MemoryConsumerTraits traits, ProcessType process_type,
             ChildProcessId child_process_id) {
            return child_process_id.is_null();
          }));
  MemoryCoordinatorPolicyRegistration registration(policy_manager(), policy);

  // Critical pressure (limit 0, release true): all should be notified
  // initially.
  EXPECT_CALL(host,
              UpdateConsumers(UnorderedElementsAre(
                  MemoryConsumerUpdate{kStatefulId,
                                       base::MemoryLimit::FromPercent(0), true},
                  MemoryConsumerUpdate{
                      kStatelessId, base::MemoryLimit::FromPercent(0), true})));
  policy.SetLimit(base::MemoryLimit::FromPercent(0), true);
  Mock::VerifyAndClearExpectations(&host);

  // Simulate repeated critical pressure: stateless consumer notified.
  // Stateful is skipped.
  EXPECT_CALL(host, UpdateConsumers(UnorderedElementsAre(MemoryConsumerUpdate{
                        kStatelessId, std::nullopt, true})));
  policy.SetLimit(base::MemoryLimit::FromPercent(0), true);
  Mock::VerifyAndClearExpectations(&host);

  // Transition to Moderate pressure (limit 50, release true): all should be
  // notified.
  EXPECT_CALL(
      host, UpdateConsumers(UnorderedElementsAre(
                MemoryConsumerUpdate{kStatefulId,
                                     base::MemoryLimit::FromPercent(50), true},
                MemoryConsumerUpdate{
                    kStatelessId, base::MemoryLimit::FromPercent(50), true})));
  policy.SetLimit(base::MemoryLimit::FromPercent(50), true);
  Mock::VerifyAndClearExpectations(&host);

  // Simulate repeated moderate pressure: stateless consumer notified.
  // Stateful is skipped.
  EXPECT_CALL(host, UpdateConsumers(UnorderedElementsAre(MemoryConsumerUpdate{
                        kStatelessId, std::nullopt, true})));
  policy.SetLimit(base::MemoryLimit::FromPercent(50), true);
  Mock::VerifyAndClearExpectations(&host);

  // Stop pressure (limit 100, release true): all should be reset to 100%.
  EXPECT_CALL(
      host,
      UpdateConsumers(UnorderedElementsAre(
          MemoryConsumerUpdate{kStatefulId, base::MemoryLimit::Default(), true},
          MemoryConsumerUpdate{kStatelessId, base::MemoryLimit::Default(),
                               true})));
  policy.SetLimit(base::MemoryLimit::Default(), true);
  Mock::VerifyAndClearExpectations(&host);

  // Simulate repeated no pressure: should NOT notify because limit is 100 (not
  // under pressure).
  EXPECT_CALL(host, UpdateConsumers(_)).Times(0);
  policy.SetLimit(base::MemoryLimit::Default(), true);
  Mock::VerifyAndClearExpectations(&host);

  policy_manager().OnConsumerGroupRemoved(kStatefulId, kChildId);
  policy_manager().OnConsumerGroupRemoved(kStatelessId, kChildId);
  policy_manager().RemoveMemoryConsumerGroupHost(kChildId);
}

TEST_F(PredicateMemoryCoordinatorPolicyTest,
       RepeatedReleaseWithStatefulFeatureDisabled) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitAndDisableFeature(base::kStatefulMemoryPressure);

  MockMemoryConsumerGroupHost host;
  const ChildProcessId kChildId;

  policy_manager().AddMemoryConsumerGroupHost(PROCESS_TYPE_BROWSER, kChildId,
                                              &host);

  constexpr base::MemoryConsumerTraits kStatefulTraits(
      base::MemoryConsumerTraits::EstimatedMemoryUsage::kSmall,
      base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kReads,
      base::MemoryConsumerTraits::InformationRetention::kLossless,
      base::MemoryConsumerTraits::ExecutionType::kSynchronous);

  const std::string kStatefulName = "stateful";
  const uint32_t kStatefulId = base::PersistentHash(kStatefulName);

  policy_manager().OnConsumerGroupAdded(kStatefulId, kStatefulName,
                                        kStatefulTraits, kChildId);

  PredicateMemoryCoordinatorPolicy policy(
      policy_manager(),
      base::BindRepeating(
          [](uint32_t consumer_id, std::string_view consumer_name,
             base::MemoryConsumerTraits traits, ProcessType process_type,
             ChildProcessId child_process_id) {
            return child_process_id.is_null();
          }));
  MemoryCoordinatorPolicyRegistration registration(policy_manager(), policy);

  // Initial critical pressure.
  EXPECT_CALL(host,
              UpdateConsumers(UnorderedElementsAre(MemoryConsumerUpdate{
                  kStatefulId, base::MemoryLimit::FromPercent(0), true})));
  policy.SetLimit(base::MemoryLimit::FromPercent(0), true);
  Mock::VerifyAndClearExpectations(&host);

  // Because kStatefulMemoryPressure is disabled, even though traits say
  // IsStateful::kYes, the consumer operates in stateless mode and should
  // receive repeated release updates.
  EXPECT_CALL(host, UpdateConsumers(UnorderedElementsAre(MemoryConsumerUpdate{
                        kStatefulId, std::nullopt, true})));
  policy.SetLimit(base::MemoryLimit::FromPercent(0), true);
  Mock::VerifyAndClearExpectations(&host);

  policy_manager().OnConsumerGroupRemoved(kStatefulId, kChildId);
  policy_manager().RemoveMemoryConsumerGroupHost(kChildId);
}

TEST_F(PredicateMemoryCoordinatorPolicyTest,
       RepeatedReleaseWithStatelessOverride) {
  base::test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithFeaturesAndParameters(
      {{base::kStatefulMemoryPressure, {}},
       {base::kMemoryConsumerModeOverrides, {{"overridden", "stateless"}}}},
      {});

  MockMemoryConsumerGroupHost host;
  const ChildProcessId kChildId;

  policy_manager().AddMemoryConsumerGroupHost(PROCESS_TYPE_BROWSER, kChildId,
                                              &host);

  // Both consumers have stateful traits (IsStateful::kYes is the default).
  constexpr base::MemoryConsumerTraits kStatefulTraits(
      base::MemoryConsumerTraits::EstimatedMemoryUsage::kSmall,
      base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kReads,
      base::MemoryConsumerTraits::InformationRetention::kLossless,
      base::MemoryConsumerTraits::ExecutionType::kSynchronous);

  const std::string kOverriddenName = "overridden";
  const uint32_t kOverriddenId = base::PersistentHash(kOverriddenName);
  const std::string kStatefulName = "stateful";
  const uint32_t kStatefulId = base::PersistentHash(kStatefulName);

  policy_manager().OnConsumerGroupAdded(kOverriddenId, kOverriddenName,
                                        kStatefulTraits, kChildId);
  policy_manager().OnConsumerGroupAdded(kStatefulId, kStatefulName,
                                        kStatefulTraits, kChildId);

  PredicateMemoryCoordinatorPolicy policy(
      policy_manager(),
      base::BindRepeating(
          [](uint32_t consumer_id, std::string_view consumer_name,
             base::MemoryConsumerTraits traits, ProcessType process_type,
             ChildProcessId child_process_id) {
            return child_process_id.is_null();
          }));
  MemoryCoordinatorPolicyRegistration registration(policy_manager(), policy);

  // Initial critical pressure: both consumers are notified.
  EXPECT_CALL(host,
              UpdateConsumers(UnorderedElementsAre(
                  MemoryConsumerUpdate{kOverriddenId,
                                       base::MemoryLimit::FromPercent(0), true},
                  MemoryConsumerUpdate{
                      kStatefulId, base::MemoryLimit::FromPercent(0), true})));
  policy.SetLimit(base::MemoryLimit::FromPercent(0), true);
  Mock::VerifyAndClearExpectations(&host);

  // Repeated critical pressure: the consumer overridden to stateless mode is
  // notified despite its stateful traits and kStatefulMemoryPressure being
  // enabled. The other consumer is skipped.
  EXPECT_CALL(host, UpdateConsumers(UnorderedElementsAre(MemoryConsumerUpdate{
                        kOverriddenId, std::nullopt, true})));
  policy.SetLimit(base::MemoryLimit::FromPercent(0), true);
  Mock::VerifyAndClearExpectations(&host);

  policy_manager().OnConsumerGroupRemoved(kOverriddenId, kChildId);
  policy_manager().OnConsumerGroupRemoved(kStatefulId, kChildId);
  policy_manager().RemoveMemoryConsumerGroupHost(kChildId);
}

}  // namespace content
