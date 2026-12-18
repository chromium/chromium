// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/metrics/field_trial.h"

#include <stddef.h>
#include <stdint.h>

#include <atomic>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

#include "base/base_switches.h"
#include "base/build_time.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/memory/ptr_util.h"
#include "base/metrics/field_trial_entry.h"
#include "base/metrics/field_trial_list_including_low_anonymity.h"
#include "base/metrics/field_trial_param_associator.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/runtime_field_trial_overrides.h"
#include "base/pickle.h"
#include "base/rand_util.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/gtest_util.h"
#include "base/test/mock_entropy_provider.h"
#include "base/test/multiprocess_test.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_shared_memory_util.h"
#include "base/test/test_timeouts.h"
#include "base/threading/simple_thread.h"
#include "build/build_config.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "testing/multiprocess_func_list.h"

#if BUILDFLAG(USE_BLINK)
#include "base/memory/shared_memory_switch.h"
#include "base/process/launch.h"
#endif

// A dummy class to create a PassKey for applying runtime overrides in tests.
namespace variations {
class VariationsService {
 public:
  static base::PassKey<VariationsService> CreatePassKeyForTesting() {
    return base::PassKey<VariationsService>();
  }
};
}  // namespace variations

namespace base {

namespace {

// Default group name used by several tests.
const char kDefaultGroupName[] = "DefaultGroup";

// Call FieldTrialList::FactoryGetFieldTrial().
scoped_refptr<FieldTrial> CreateFieldTrial(
    const std::string& trial_name,
    int total_probability,
    const std::string& default_group_name,
    bool is_low_anonymity = false) {
  MockEntropyProvider entropy_provider(0.9);
  return FieldTrialList::FactoryGetFieldTrial(
      trial_name, total_probability, default_group_name, entropy_provider, 0,
      is_low_anonymity);
}

// A FieldTrialList::Observer implementation which stores the trial name and
// group name received via OnFieldTrialGroupFinalized() for later inspection.
class TestFieldTrialObserver : public FieldTrialList::Observer {
 public:
  TestFieldTrialObserver() { FieldTrialList::AddObserver(this); }
  TestFieldTrialObserver(const TestFieldTrialObserver&) = delete;
  TestFieldTrialObserver& operator=(const TestFieldTrialObserver&) = delete;

  ~TestFieldTrialObserver() override { FieldTrialList::RemoveObserver(this); }

  void OnFieldTrialGroupFinalized(const FieldTrial& trial,
                                  const std::string& group) override {
    trial_name_ = trial.trial_name();
    group_name_ = group;
  }

  const std::string& trial_name() const LIFETIME_BOUND { return trial_name_; }
  const std::string& group_name() const LIFETIME_BOUND { return group_name_; }

 private:
  std::string trial_name_;
  std::string group_name_;
};

// A FieldTrialList::Observer implementation which accesses the group of a
// FieldTrial from OnFieldTrialGroupFinalized(). Used to test reentrancy.
class FieldTrialObserverAccessingGroup : public FieldTrialList::Observer {
 public:
  // |trial_to_access| is the FieldTrial on which to invoke Activate() when
  // receiving an OnFieldTrialGroupFinalized() notification.
  explicit FieldTrialObserverAccessingGroup(
      scoped_refptr<FieldTrial> trial_to_access)
      : trial_to_access_(trial_to_access) {
    FieldTrialList::AddObserver(this);
  }
  FieldTrialObserverAccessingGroup(const FieldTrialObserverAccessingGroup&) =
      delete;
  FieldTrialObserverAccessingGroup& operator=(
      const FieldTrialObserverAccessingGroup&) = delete;

  ~FieldTrialObserverAccessingGroup() override {
    FieldTrialList::RemoveObserver(this);
  }

  void OnFieldTrialGroupFinalized(const base::FieldTrial& trial,
                                  const std::string& group) override {
    trial_to_access_->Activate();
  }

 private:
  scoped_refptr<FieldTrial> trial_to_access_;
};

std::string MockEscapeQueryParamValue(const std::string& input) {
  return input;
}

}  // namespace

// Same as |TestFieldTrialObserver|, but registers for low anonymity field
// trials too.
class TestFieldTrialObserverIncludingLowAnonymity
    : public FieldTrialList::Observer {
 public:
  TestFieldTrialObserverIncludingLowAnonymity() {
    FieldTrialListIncludingLowAnonymity::AddObserver(this);
  }
  TestFieldTrialObserverIncludingLowAnonymity(
      const TestFieldTrialObserverIncludingLowAnonymity&) = delete;
  TestFieldTrialObserverIncludingLowAnonymity& operator=(
      const TestFieldTrialObserverIncludingLowAnonymity&) = delete;

  ~TestFieldTrialObserverIncludingLowAnonymity() override {
    FieldTrialListIncludingLowAnonymity::RemoveObserver(this);
  }

  void OnFieldTrialGroupFinalized(const base::FieldTrial& trial,
                                  const std::string& group) override {
    trial_name_ = trial.trial_name();
    group_name_ = group;
  }

  const std::string& trial_name() const LIFETIME_BOUND { return trial_name_; }
  const std::string& group_name() const LIFETIME_BOUND { return group_name_; }

 private:
  std::string trial_name_;
  std::string group_name_;
};

class FieldTrialTest : public ::testing::Test {
 public:
  FieldTrialTest() {
    // The test suite instantiates a FieldTrialList but for the purpose of these
    // tests it's cleaner to start from scratch.
    scoped_feature_list_.InitWithEmptyFeatureAndFieldTrialLists();
  }
  FieldTrialTest(const FieldTrialTest&) = delete;
  FieldTrialTest& operator=(const FieldTrialTest&) = delete;

 private:
  test::TaskEnvironment task_environment_;
  test::ScopedFeatureList scoped_feature_list_;
};

MATCHER(CompareActiveGroupToFieldTrial, "") {
  const base::FieldTrial::ActiveGroup& lhs = ::testing::get<0>(arg);
  const base::FieldTrial* rhs = ::testing::get<1>(arg).get();
  return lhs.trial_name == rhs->trial_name() &&
         lhs.group_name == rhs->group_name_internal();
}

// Test registration, and also check that destructors are called for trials.
TEST_F(FieldTrialTest, Registration) {
  const char name1[] = "name 1 test";
  const char name2[] = "name 2 test";
  EXPECT_FALSE(FieldTrialList::Find(name1));
  EXPECT_FALSE(FieldTrialList::Find(name2));

  scoped_refptr<FieldTrial> trial1 =
      CreateFieldTrial(name1, 10, "default name 1 test");
  EXPECT_EQ(FieldTrial::kNotFinalized, trial1->group_);
  EXPECT_EQ(name1, trial1->trial_name());
  EXPECT_EQ("", trial1->group_name_internal());

  trial1->AppendGroup(std::string(), 7);

  EXPECT_EQ(trial1.get(), FieldTrialList::Find(name1));
  EXPECT_FALSE(FieldTrialList::Find(name2));

  scoped_refptr<FieldTrial> trial2 =
      CreateFieldTrial(name2, 10, "default name 2 test");
  EXPECT_EQ(FieldTrial::kNotFinalized, trial2->group_);
  EXPECT_EQ(name2, trial2->trial_name());
  EXPECT_EQ("", trial2->group_name_internal());

  trial2->AppendGroup("a first group", 7);

  EXPECT_EQ(trial1.get(), FieldTrialList::Find(name1));
  EXPECT_EQ(trial2.get(), FieldTrialList::Find(name2));
  // Note: FieldTrialList should delete the objects at shutdown.
}

TEST_F(FieldTrialTest, AbsoluteProbabilities) {
  MockEntropyProvider entropy_provider(0.51);
  scoped_refptr<FieldTrial> trial = FieldTrialList::FactoryGetFieldTrial(
      "trial name", 100, "Default", entropy_provider);
  trial->AppendGroup("LoserA", 0);
  trial->AppendGroup("Winner", 100);
  trial->AppendGroup("LoserB", 0);
  EXPECT_EQ(trial->group_name(), "Winner");
}

TEST_F(FieldTrialTest, SmallProbabilities_49) {
  MockEntropyProvider entropy_provider(0.49);
  scoped_refptr<FieldTrial> trial = FieldTrialList::FactoryGetFieldTrial(
      "trial name", 2, "Default", entropy_provider);
  trial->AppendGroup("first", 1);
  trial->AppendGroup("second", 1);
  EXPECT_EQ(trial->group_name(), "first");
}

TEST_F(FieldTrialTest, SmallProbabilities_51) {
  MockEntropyProvider entropy_provider(0.51);
  scoped_refptr<FieldTrial> trial = FieldTrialList::FactoryGetFieldTrial(
      "trial name", 2, "Default", entropy_provider);
  trial->AppendGroup("first", 1);
  trial->AppendGroup("second", 1);
  EXPECT_EQ(trial->group_name(), "second");
}

TEST_F(FieldTrialTest, MiddleProbabilities_49) {
  MockEntropyProvider entropy_provider(0.49);
  scoped_refptr<FieldTrial> trial = FieldTrialList::FactoryGetFieldTrial(
      "trial name", 10, "Default", entropy_provider);
  trial->AppendGroup("NotDefault", 5);
  EXPECT_EQ(trial->group_name(), "NotDefault");
}

TEST_F(FieldTrialTest, MiddleProbabilities_51) {
  MockEntropyProvider entropy_provider(0.51);
  scoped_refptr<FieldTrial> trial = FieldTrialList::FactoryGetFieldTrial(
      "trial name", 10, "Default", entropy_provider);
  trial->AppendGroup("NotDefault", 5);
  EXPECT_EQ(trial->group_name(), "Default");
}

// AppendGroup after finalization should not change the winner.
TEST_F(FieldTrialTest, OneWinner) {
  MockEntropyProvider entropy_provider(0.51);
  scoped_refptr<FieldTrial> trial = FieldTrialList::FactoryGetFieldTrial(
      "trial name", 10, "Default", entropy_provider);

  for (int i = 0; i < 5; ++i) {
    trial->AppendGroup(StringPrintf("%d", i), 1);
  }

  // Entropy 0.51 should assign to the 6th group.
  // It should be declared the winner and stay that way.
  trial->AppendGroup("Winner", 1);
  EXPECT_EQ("Winner", trial->group_name());

  // Note: appending groups after calling group_name() is probably not really
  // valid usage, since it will DCHECK if the default group won.
  for (int i = 7; i < 10; ++i) {
    trial->AppendGroup(StringPrintf("%d", i), 1);
    EXPECT_EQ("Winner", trial->group_name());
  }
}

TEST_F(FieldTrialTest, ActiveGroups) {
  std::string no_group("No Group");
  scoped_refptr<FieldTrial> trial = CreateFieldTrial(no_group, 10, "Default");

  // There is no winner yet, so no NameGroupId should be returned.
  FieldTrial::ActiveGroup active_group;
  EXPECT_FALSE(trial->GetActiveGroup(&active_group));

  // Create a single winning group.
  std::string one_winner("One Winner");
  trial = CreateFieldTrial(one_winner, 10, "Default");
  std::string winner("Winner");
  trial->AppendGroup(winner, 10);
  EXPECT_FALSE(trial->GetActiveGroup(&active_group));
  trial->Activate();
  EXPECT_TRUE(trial->GetActiveGroup(&active_group));
  EXPECT_EQ(one_winner, active_group.trial_name);
  EXPECT_EQ(winner, active_group.group_name);

  std::string multi_group("MultiGroup");
  scoped_refptr<FieldTrial> multi_group_trial =
      CreateFieldTrial(multi_group, 9, "Default");

  multi_group_trial->AppendGroup("Me", 3);
  multi_group_trial->AppendGroup("You", 3);
  multi_group_trial->AppendGroup("Them", 3);
  EXPECT_FALSE(multi_group_trial->GetActiveGroup(&active_group));
  multi_group_trial->Activate();
  EXPECT_TRUE(multi_group_trial->GetActiveGroup(&active_group));
  EXPECT_EQ(multi_group, active_group.trial_name);
  EXPECT_EQ(multi_group_trial->group_name(), active_group.group_name);

  // Now check if the list is built properly...
  FieldTrial::ActiveGroups active_groups;
  FieldTrialList::GetActiveFieldTrialGroups(&active_groups);
  EXPECT_EQ(2U, active_groups.size());
  for (auto& group : active_groups) {
    // Order is not guaranteed, so check all values.
    EXPECT_NE(no_group, group.trial_name);
    EXPECT_TRUE(one_winner != group.trial_name || winner == group.group_name);
    EXPECT_TRUE(multi_group != group.trial_name ||
                multi_group_trial->group_name() == group.group_name);
  }
}

TEST_F(FieldTrialTest, ActiveGroupsNotFinalized) {
  const char kTrialName[] = "TestTrial";
  const char kSecondaryGroupName[] = "SecondaryGroup";

  scoped_refptr<FieldTrial> trial =
      CreateFieldTrial(kTrialName, 100, kDefaultGroupName);
  trial->AppendGroup(kSecondaryGroupName, 50);

  // Before |Activate()| is called, |GetActiveGroup()| should return false.
  FieldTrial::ActiveGroup active_group;
  EXPECT_FALSE(trial->GetActiveGroup(&active_group));

  // |GetActiveFieldTrialGroups()| should also not include the trial.
  FieldTrial::ActiveGroups active_groups;
  FieldTrialList::GetActiveFieldTrialGroups(&active_groups);
  EXPECT_TRUE(active_groups.empty());

  // After |Activate()| has been called, both APIs should succeed.
  trial->Activate();

  EXPECT_TRUE(trial->GetActiveGroup(&active_group));
  EXPECT_EQ(kTrialName, active_group.trial_name);
  EXPECT_TRUE(kDefaultGroupName == active_group.group_name ||
              kSecondaryGroupName == active_group.group_name);

  FieldTrialList::GetActiveFieldTrialGroups(&active_groups);
  ASSERT_EQ(1U, active_groups.size());
  EXPECT_EQ(kTrialName, active_groups[0].trial_name);
  EXPECT_EQ(active_group.group_name, active_groups[0].group_name);
}

TEST_F(FieldTrialTest, GetGroupNameWithoutActivation) {
  const char kTrialName[] = "TestTrial";
  const char kSecondaryGroupName[] = "SecondaryGroup";

  scoped_refptr<FieldTrial> trial =
      CreateFieldTrial(kTrialName, 100, kDefaultGroupName);
  trial->AppendGroup(kSecondaryGroupName, 50);

  // The trial should start inactive.
  EXPECT_FALSE(FieldTrialList::IsTrialActive(kTrialName));

  // Calling |GetGroupNameWithoutActivation()| should not activate the trial.
  std::string group_name = trial->GetGroupNameWithoutActivation();
  EXPECT_FALSE(group_name.empty());
  EXPECT_FALSE(FieldTrialList::IsTrialActive(kTrialName));

  // Calling |group_name()| should activate it and return the same group name.
  EXPECT_EQ(group_name, trial->group_name());
  EXPECT_TRUE(FieldTrialList::IsTrialActive(kTrialName));
}

TEST_F(FieldTrialTest, SaveAll) {
  std::string save_string;

  scoped_refptr<FieldTrial> trial =
      CreateFieldTrial("Some name", 10, "Default some name");
  EXPECT_EQ("", trial->group_name_internal());
  FieldTrialList::AllStatesToString(&save_string);
  EXPECT_EQ("Some name/Default some name", save_string);
  // Getting all states should have finalized the trial.
  EXPECT_EQ("Default some name", trial->group_name_internal());
  save_string.clear();

  // Create a winning group.
  trial = CreateFieldTrial("trial2", 10, "Default some name");
  trial->AppendGroup("Winner", 10);
  trial->Activate();
  FieldTrialList::AllStatesToString(&save_string);
  EXPECT_EQ("Some name/Default some name/*trial2/Winner", save_string);
  save_string.clear();

  // Create a second trial and winning group.
  scoped_refptr<FieldTrial> trial2 = CreateFieldTrial("xxx", 10, "Default xxx");
  trial2->AppendGroup("yyyy", 10);
  trial2->Activate();

  FieldTrialList::AllStatesToString(&save_string);
  // We assume names are alphabetized... though this is not critical.
  EXPECT_EQ("Some name/Default some name/*trial2/Winner/*xxx/yyyy",
            save_string);
  save_string.clear();

  // Create a third trial with only the default group.
  scoped_refptr<FieldTrial> trial3 = CreateFieldTrial("zzz", 10, "default");

  FieldTrialList::AllStatesToString(&save_string);
  EXPECT_EQ("Some name/Default some name/*trial2/Winner/*xxx/yyyy/zzz/default",
            save_string);

  save_string.clear();
  FieldTrialList::AllStatesToString(&save_string);
  EXPECT_EQ("Some name/Default some name/*trial2/Winner/*xxx/yyyy/zzz/default",
            save_string);
}

TEST_F(FieldTrialTest, Restore) {
  ASSERT_FALSE(FieldTrialList::TrialExists("Some_name"));
  ASSERT_FALSE(FieldTrialList::TrialExists("xxx"));

  FieldTrialList::CreateTrialsFromString("Some_name/Winner/xxx/yyyy/");

  FieldTrial* trial = FieldTrialList::Find("Some_name");
  ASSERT_NE(static_cast<FieldTrial*>(nullptr), trial);
  EXPECT_EQ("Winner", trial->group_name());
  EXPECT_EQ("Some_name", trial->trial_name());
  EXPECT_FALSE(trial->IsOverridden());

  trial = FieldTrialList::Find("xxx");
  ASSERT_NE(static_cast<FieldTrial*>(nullptr), trial);
  EXPECT_EQ("yyyy", trial->group_name());
  EXPECT_EQ("xxx", trial->trial_name());
  EXPECT_FALSE(trial->IsOverridden());
}

TEST_F(FieldTrialTest, RestoreNotEndingWithSlash) {
  EXPECT_TRUE(FieldTrialList::CreateTrialsFromString("tname/gname"));

  FieldTrial* trial = FieldTrialList::Find("tname");
  ASSERT_NE(static_cast<FieldTrial*>(nullptr), trial);
  EXPECT_EQ("gname", trial->group_name());
  EXPECT_EQ("tname", trial->trial_name());
}

TEST_F(FieldTrialTest, BogusRestore) {
  EXPECT_FALSE(FieldTrialList::CreateTrialsFromString("MissingSlash"));
  EXPECT_FALSE(FieldTrialList::CreateTrialsFromString("MissingGroupName/"));
  EXPECT_FALSE(FieldTrialList::CreateTrialsFromString("noname, only group/"));
  EXPECT_FALSE(FieldTrialList::CreateTrialsFromString("/emptyname"));
  EXPECT_FALSE(FieldTrialList::CreateTrialsFromString("*/emptyname"));
}

TEST_F(FieldTrialTest, DuplicateRestore) {
  scoped_refptr<FieldTrial> trial =
      CreateFieldTrial("Some name", 10, "Default");
  trial->AppendGroup("Winner", 10);
  trial->Activate();
  std::string save_string;
  FieldTrialList::AllStatesToString(&save_string);
  // * prefix since it is activated.
  EXPECT_EQ("*Some name/Winner", save_string);

  // It is OK if we redundantly specify a winner.
  EXPECT_TRUE(FieldTrialList::CreateTrialsFromString(save_string));

  // But it is an error to try to change to a different winner.
  EXPECT_FALSE(FieldTrialList::CreateTrialsFromString("Some name/Loser/"));
}

TEST_F(FieldTrialTest, CreateTrialsFromStringNotActive) {
  ASSERT_FALSE(FieldTrialList::TrialExists("Abc"));
  ASSERT_FALSE(FieldTrialList::TrialExists("Xyz"));
  ASSERT_TRUE(FieldTrialList::CreateTrialsFromString("Abc/def/Xyz/zyx/"));

  FieldTrial::ActiveGroups active_groups;
  FieldTrialList::GetActiveFieldTrialGroups(&active_groups);
  ASSERT_TRUE(active_groups.empty());

  // Check that the values still get returned and querying them activates them.
  EXPECT_EQ("def", FieldTrialList::FindFullName("Abc"));
  EXPECT_EQ("zyx", FieldTrialList::FindFullName("Xyz"));

  FieldTrialList::GetActiveFieldTrialGroups(&active_groups);
  ASSERT_EQ(2U, active_groups.size());
  EXPECT_EQ("Abc", active_groups[0].trial_name);
  EXPECT_EQ("def", active_groups[0].group_name);
  EXPECT_EQ("Xyz", active_groups[1].trial_name);
  EXPECT_EQ("zyx", active_groups[1].group_name);
}

TEST_F(FieldTrialTest, CreateTrialsFromStringForceActivation) {
  ASSERT_FALSE(FieldTrialList::TrialExists("Abc"));
  ASSERT_FALSE(FieldTrialList::TrialExists("def"));
  ASSERT_FALSE(FieldTrialList::TrialExists("Xyz"));
  ASSERT_TRUE(
      FieldTrialList::CreateTrialsFromString("*Abc/cba/def/fed/*Xyz/zyx/"));

  FieldTrial::ActiveGroups active_groups;
  FieldTrialList::GetActiveFieldTrialGroups(&active_groups);
  ASSERT_EQ(2U, active_groups.size());
  EXPECT_EQ("Abc", active_groups[0].trial_name);
  EXPECT_EQ("cba", active_groups[0].group_name);
  EXPECT_EQ("Xyz", active_groups[1].trial_name);
  EXPECT_EQ("zyx", active_groups[1].group_name);
}

TEST_F(FieldTrialTest, CreateTrialsFromStringNotActiveObserver) {
  ASSERT_FALSE(FieldTrialList::TrialExists("Abc"));

  TestFieldTrialObserver observer;
  ASSERT_TRUE(FieldTrialList::CreateTrialsFromString("Abc/def/"));
  RunLoop().RunUntilIdle();
  // Observer shouldn't be notified.
  EXPECT_TRUE(observer.trial_name().empty());

  // Check that the values still get returned and querying them activates them.
  EXPECT_EQ("def", FieldTrialList::FindFullName("Abc"));

  EXPECT_EQ("Abc", observer.trial_name());
  EXPECT_EQ("def", observer.group_name());
}

TEST_F(FieldTrialTest, CreateFieldTrial) {
  ASSERT_FALSE(FieldTrialList::TrialExists("Some_name"));

  FieldTrialList::CreateFieldTrial("Some_name", "Winner");

  FieldTrial* trial = FieldTrialList::Find("Some_name");
  ASSERT_NE(static_cast<FieldTrial*>(nullptr), trial);
  EXPECT_EQ("Winner", trial->group_name());
  EXPECT_EQ("Some_name", trial->trial_name());
}

TEST_F(FieldTrialTest, CreateFieldTrialIsNotActive) {
  const char kTrialName[] = "CreateFieldTrialIsActiveTrial";
  const char kWinnerGroup[] = "Winner";
  ASSERT_FALSE(FieldTrialList::TrialExists(kTrialName));
  FieldTrialList::CreateFieldTrial(kTrialName, kWinnerGroup);

  FieldTrial::ActiveGroups active_groups;
  FieldTrialList::GetActiveFieldTrialGroups(&active_groups);
  EXPECT_TRUE(active_groups.empty());
}

TEST_F(FieldTrialTest, DuplicateFieldTrial) {
  scoped_refptr<FieldTrial> trial =
      CreateFieldTrial("Some_name", 10, "Default");
  trial->AppendGroup("Winner", 10);

  // It is OK if we redundantly specify a winner.
  FieldTrial* trial1 = FieldTrialList::CreateFieldTrial("Some_name", "Winner");
  EXPECT_TRUE(trial1 != nullptr);

  // But it is an error to try to change to a different winner.
  FieldTrial* trial2 = FieldTrialList::CreateFieldTrial("Some_name", "Loser");
  EXPECT_TRUE(trial2 == nullptr);
}

TEST_F(FieldTrialTest, ForcedFieldTrials) {
  // Validate we keep the forced choice.
  FieldTrial* forced_trial =
      FieldTrialList::CreateFieldTrial("Use the", "Force");
  EXPECT_STREQ("Force", forced_trial->group_name().c_str());

  scoped_refptr<FieldTrial> factory_trial =
      CreateFieldTrial("Use the", 1000, "default");
  EXPECT_EQ(factory_trial.get(), forced_trial);

  factory_trial->AppendGroup("Force", 100);
  EXPECT_EQ("Force", factory_trial->group_name());
  factory_trial->AppendGroup("Dark Side", 100);
  EXPECT_EQ("Force", factory_trial->group_name());
  factory_trial->AppendGroup("Duck Tape", 800);
  EXPECT_EQ("Force", factory_trial->group_name());
}

TEST_F(FieldTrialTest, ForcedFieldTrialsDefaultGroup) {
  // Forcing the default should use the proper group ID.
  FieldTrial* forced_trial =
      FieldTrialList::CreateFieldTrial("Trial Name", "Default");
  scoped_refptr<FieldTrial> factory_trial =
      CreateFieldTrial("Trial Name", 1000, "Default");
  EXPECT_EQ(forced_trial, factory_trial.get());

  factory_trial->AppendGroup("Not Default", 100);
  EXPECT_STREQ("Default", factory_trial->group_name().c_str());

  factory_trial->AppendGroup("Not Default Either", 800);
  EXPECT_STREQ("Default", factory_trial->group_name().c_str());
}

TEST_F(FieldTrialTest, SetForced) {
  // Start by setting a trial for which we ensure a winner...
  scoped_refptr<FieldTrial> forced_trial =
      CreateFieldTrial("Use the", 1, "default");
  EXPECT_EQ(forced_trial, forced_trial);

  forced_trial->AppendGroup("Force", 1);
  EXPECT_EQ("Force", forced_trial->group_name());

  // Now force it.
  forced_trial->SetForced();

  // Now try to set it up differently as a hard coded registration would.
  scoped_refptr<FieldTrial> hard_coded_trial =
      CreateFieldTrial("Use the", 1, "default");
  EXPECT_EQ(hard_coded_trial, forced_trial);

  hard_coded_trial->AppendGroup("Force", 0);
  EXPECT_EQ("Force", hard_coded_trial->group_name());

  // Same thing if we would have done it to win again.
  scoped_refptr<FieldTrial> other_hard_coded_trial =
      CreateFieldTrial("Use the", 1, "default");
  EXPECT_EQ(other_hard_coded_trial, forced_trial);

  other_hard_coded_trial->AppendGroup("Force", 1);
  EXPECT_EQ("Force", other_hard_coded_trial->group_name());
}

TEST_F(FieldTrialTest, SetForcedDefaultOnly) {
  const char kTrialName[] = "SetForcedDefaultOnly";
  ASSERT_FALSE(FieldTrialList::TrialExists(kTrialName));

  scoped_refptr<FieldTrial> trial =
      CreateFieldTrial(kTrialName, 100, kDefaultGroupName);
  trial->SetForced();

  trial = CreateFieldTrial(kTrialName, 100, kDefaultGroupName);
  EXPECT_EQ(kDefaultGroupName, trial->group_name());
}

TEST_F(FieldTrialTest, SetForcedDefaultWithExtraGroup) {
  const char kTrialName[] = "SetForcedDefaultWithExtraGroup";
  ASSERT_FALSE(FieldTrialList::TrialExists(kTrialName));

  scoped_refptr<FieldTrial> trial =
      CreateFieldTrial(kTrialName, 100, kDefaultGroupName);
  trial->SetForced();

  trial = CreateFieldTrial(kTrialName, 100, kDefaultGroupName);
  trial->AppendGroup("Extra", 100);
  EXPECT_EQ(kDefaultGroupName, trial->group_name());
}

TEST_F(FieldTrialTest, SetForcedTurnFeatureOn) {
  const char kTrialName[] = "SetForcedTurnFeatureOn";
  const char kExtraGroupName[] = "Extra";
  ASSERT_FALSE(FieldTrialList::TrialExists(kTrialName));

  // Simulate a server-side (forced) config that turns the feature on when the
  // original hard-coded config had it disabled.
  scoped_refptr<FieldTrial> forced_trial =
      CreateFieldTrial(kTrialName, 100, kDefaultGroupName);
  forced_trial->AppendGroup(kExtraGroupName, 100);
  forced_trial->SetForced();

  scoped_refptr<FieldTrial> client_trial =
      CreateFieldTrial(kTrialName, 100, kDefaultGroupName);
  client_trial->AppendGroup(kExtraGroupName, 0);

  EXPECT_FALSE(client_trial->group_reported_);
  EXPECT_EQ(kExtraGroupName, client_trial->group_name());
  EXPECT_TRUE(client_trial->group_reported_);
  EXPECT_EQ(kExtraGroupName, client_trial->group_name());
}

TEST_F(FieldTrialTest, SetForcedTurnFeatureOff) {
  const char kTrialName[] = "SetForcedTurnFeatureOff";
  const char kExtraGroupName[] = "Extra";
  ASSERT_FALSE(FieldTrialList::TrialExists(kTrialName));

  // Simulate a server-side (forced) config that turns the feature off when the
  // original hard-coded config had it enabled.
  scoped_refptr<FieldTrial> forced_trial =
      CreateFieldTrial(kTrialName, 100, kDefaultGroupName);
  forced_trial->AppendGroup(kExtraGroupName, 0);
  forced_trial->SetForced();

  scoped_refptr<FieldTrial> client_trial =
      CreateFieldTrial(kTrialName, 100, kDefaultGroupName);
  client_trial->AppendGroup(kExtraGroupName, 100);

  EXPECT_FALSE(client_trial->group_reported_);
  EXPECT_EQ(kDefaultGroupName, client_trial->group_name());
  EXPECT_TRUE(client_trial->group_reported_);
  EXPECT_EQ(kDefaultGroupName, client_trial->group_name());
}

TEST_F(FieldTrialTest, SetForcedChangeDefault_Default) {
  const char kTrialName[] = "SetForcedDefaultGroupChange";
  const char kGroupAName[] = "A";
  const char kGroupBName[] = "B";
  ASSERT_FALSE(FieldTrialList::TrialExists(kTrialName));

  // Simulate a server-side (forced) config that switches which group is default
  // and ensures that the non-forced code receives the correct group numbers.
  scoped_refptr<FieldTrial> forced_trial =
      CreateFieldTrial(kTrialName, 100, kGroupAName);
  forced_trial->AppendGroup(kGroupBName, 100);
  forced_trial->SetForced();

  scoped_refptr<FieldTrial> client_trial =
      CreateFieldTrial(kTrialName, 100, kGroupBName);
  client_trial->AppendGroup(kGroupAName, 50);

  EXPECT_FALSE(client_trial->group_reported_);
  EXPECT_NE(kGroupAName, client_trial->group_name());
  EXPECT_TRUE(client_trial->group_reported_);
  EXPECT_EQ(kGroupBName, client_trial->group_name());
}

TEST_F(FieldTrialTest, SetForcedChangeDefault_NonDefault) {
  const char kTrialName[] = "SetForcedDefaultGroupChange";
  const char kGroupAName[] = "A";
  const char kGroupBName[] = "B";
  ASSERT_FALSE(FieldTrialList::TrialExists(kTrialName));

  // Simulate a server-side (forced) config that switches which group is default
  // and ensures that the non-forced code receives the correct group numbers.
  scoped_refptr<FieldTrial> forced_trial =
      CreateFieldTrial(kTrialName, 100, kGroupAName);
  forced_trial->AppendGroup(kGroupBName, 0);
  forced_trial->SetForced();

  scoped_refptr<FieldTrial> client_trial =
      CreateFieldTrial(kTrialName, 100, kGroupBName);
  client_trial->AppendGroup(kGroupAName, 50);

  EXPECT_FALSE(client_trial->group_reported_);
  EXPECT_EQ(kGroupAName, client_trial->group_name());
  EXPECT_TRUE(client_trial->group_reported_);
  EXPECT_EQ(kGroupAName, client_trial->group_name());
}

TEST_F(FieldTrialTest, Observe) {
  const char kTrialName[] = "TrialToObserve1";
  const char kSecondaryGroupName[] = "SecondaryGroup";

  TestFieldTrialObserver observer;
  scoped_refptr<FieldTrial> trial =
      CreateFieldTrial(kTrialName, 100, kDefaultGroupName);
  trial->AppendGroup(kSecondaryGroupName, 50);
  const std::string chosen_group_name = trial->group_name();
  EXPECT_TRUE(chosen_group_name == kDefaultGroupName ||
              chosen_group_name == kSecondaryGroupName);

  // The observer should be notified synchronously by the group_name() call.
  EXPECT_EQ(kTrialName, observer.trial_name());
  EXPECT_EQ(chosen_group_name, observer.group_name());
}

// Verify that no hang occurs when a FieldTrial group is selected from a
// FieldTrialList::Observer::OnFieldTrialGroupFinalized() notification. If the
// FieldTrialList's lock is held when observers are notified, this test will
// hang due to reentrant lock acquisition when selecting the FieldTrial group.
TEST_F(FieldTrialTest, ObserveReentrancy) {
  const char kTrialName1[] = "TrialToObserve1";
  const char kTrialName2[] = "TrialToObserve2";

  scoped_refptr<FieldTrial> trial_1 =
      CreateFieldTrial(kTrialName1, 100, kDefaultGroupName);

  FieldTrialObserverAccessingGroup observer(trial_1);

  scoped_refptr<FieldTrial> trial_2 =
      CreateFieldTrial(kTrialName2, 100, kDefaultGroupName);

  // No group should be selected for |trial_1| yet.
  EXPECT_EQ(FieldTrial::kNotFinalized, trial_1->group_);

  // Force selection of a group for |trial_2|. This will notify |observer| which
  // will force the selection of a group for |trial_1|. This should not hang.
  trial_2->Activate();

  // The above call should have selected a group for |trial_1|.
  EXPECT_NE(FieldTrial::kNotFinalized, trial_1->group_);
}

TEST_F(FieldTrialTest, NotDisabled) {
  const char kTrialName[] = "NotDisabled";
  const char kGroupName[] = "Group2";
  const int kProbability = 100;
  ASSERT_FALSE(FieldTrialList::TrialExists(kTrialName));

  scoped_refptr<FieldTrial> trial =
      CreateFieldTrial(kTrialName, kProbability, kDefaultGroupName);
  trial->AppendGroup(kGroupName, kProbability);
  EXPECT_EQ(kGroupName, trial->group_name());
}

TEST_F(FieldTrialTest, FloatBoundariesGiveEqualGroupSizes) {
  const int kBucketCount = 100;

  // Try each boundary value |i / 100.0| as the entropy value.
  for (int i = 0; i < kBucketCount; ++i) {
    const double entropy = i / static_cast<double>(kBucketCount);

    scoped_refptr<FieldTrial> trial(
        new FieldTrial("test", kBucketCount, "default", entropy,
                       /*is_low_anonymity=*/false,
                       FieldTrial::OverrideType::kNone));
    for (int j = 0; j < kBucketCount; ++j) {
      trial->AppendGroup(NumberToString(j), 1);
    }

    EXPECT_EQ(NumberToString(i), trial->group_name());
  }
}

TEST_F(FieldTrialTest, DoesNotSurpassTotalProbability) {
  const double kEntropyValue = 1.0 - 1e-9;
  ASSERT_LT(kEntropyValue, 1.0);

  scoped_refptr<FieldTrial> trial(
      new FieldTrial("test", 2, "default", kEntropyValue,
                     /*is_low_anonymity=*/false,
                     FieldTrial::OverrideType::kNone));
  trial->AppendGroup("1", 1);
  trial->AppendGroup("2", 1);

  EXPECT_EQ("2", trial->group_name());
}

TEST_F(FieldTrialTest, CreateSimulatedFieldTrial) {
  const char kTrialName[] = "CreateSimulatedFieldTrial";
  ASSERT_FALSE(FieldTrialList::TrialExists(kTrialName));

  // Different cases to test, e.g. default vs. non default group being chosen.
  struct {
    double entropy_value;
    const char* expected_group;
  } test_cases[] = {
      {0.4, "A"},
      {0.85, "B"},
      {0.95, kDefaultGroupName},
  };

  for (auto& test_case : test_cases) {
    TestFieldTrialObserver observer;
    scoped_refptr<FieldTrial> trial(FieldTrial::CreateSimulatedFieldTrial(
        kTrialName, 100, kDefaultGroupName, test_case.entropy_value));
    trial->AppendGroup("A", 80);
    trial->AppendGroup("B", 10);
    EXPECT_EQ(test_case.expected_group, trial->group_name());

    // Field trial shouldn't have been registered with the list.
    EXPECT_FALSE(FieldTrialList::TrialExists(kTrialName));
    EXPECT_EQ(0u, FieldTrialList::GetFieldTrialCount());

    // Observer shouldn't have been notified.
    RunLoop().RunUntilIdle();
    EXPECT_TRUE(observer.trial_name().empty());

    // The trial shouldn't be in the active set of trials.
    FieldTrial::ActiveGroups active_groups;
    FieldTrialList::GetActiveFieldTrialGroups(&active_groups);
    EXPECT_TRUE(active_groups.empty());

    // The trial shouldn't be listed in the |AllStatesToString()| result.
    std::string states;
    FieldTrialList::AllStatesToString(&states);
    EXPECT_TRUE(states.empty());
  }
}

TEST(FieldTrialTestWithoutList, StatesStringFormat) {
  std::string save_string;

  test::ScopedFeatureList scoped_feature_list;
  // The test suite instantiates a FieldTrialList but for the purpose of these
  // tests it's cleaner to start from scratch.
  scoped_feature_list.InitWithEmptyFeatureAndFieldTrialLists();

  // Scoping the first FieldTrialList, as we need another one to test the
  // importing function.
  {
    test::ScopedFeatureList scoped_feature_list1;
    scoped_feature_list1.InitWithNullFeatureAndFieldTrialLists();
    FieldTrialList field_trial_list;

    scoped_refptr<FieldTrial> trial =
        CreateFieldTrial("Abc", 10, "Default some name");
    trial->AppendGroup("cba", 10);
    trial->Activate();
    scoped_refptr<FieldTrial> trial2 =
        CreateFieldTrial("Xyz", 10, "Default xxx");
    trial2->AppendGroup("zyx", 10);
    trial2->Activate();
    scoped_refptr<FieldTrial> trial3 = CreateFieldTrial("zzz", 10, "default");

    FieldTrialList::AllStatesToString(&save_string);
  }

  // Starting with a new blank FieldTrialList.
  test::ScopedFeatureList scoped_feature_list2;
  scoped_feature_list2.InitWithNullFeatureAndFieldTrialLists();
  FieldTrialList field_trial_list;
  ASSERT_TRUE(field_trial_list.CreateTrialsFromString(save_string));

  FieldTrial::ActiveGroups active_groups;
  field_trial_list.GetActiveFieldTrialGroups(&active_groups);
  ASSERT_EQ(2U, active_groups.size());
  EXPECT_EQ("Abc", active_groups[0].trial_name);
  EXPECT_EQ("cba", active_groups[0].group_name);
  EXPECT_EQ("Xyz", active_groups[1].trial_name);
  EXPECT_EQ("zyx", active_groups[1].group_name);
  EXPECT_TRUE(field_trial_list.TrialExists("zzz"));
}

class FieldTrialListTest : public ::testing::Test {
 public:
  FieldTrialListTest() {
    // The test suite instantiates a FieldTrialList but for the purpose of these
    // tests it's cleaner to start from scratch.
    scoped_feature_list_.InitWithEmptyFeatureAndFieldTrialLists();
  }

 private:
  test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(FieldTrialListTest, InstantiateAllocator) {
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithEmptyFeatureAndFieldTrialLists();

  FieldTrialList* field_trial_list = FieldTrialList::GetInstance();

  FieldTrialList::CreateFieldTrial("Trial1", "Group1");

  FieldTrialList::InstantiateFieldTrialAllocatorIfNeeded();
  const void* memory = field_trial_list->field_trial_allocator_->data();
  size_t used = field_trial_list->field_trial_allocator_->used();

  // Ensure that the function is idempotent.
  FieldTrialList::InstantiateFieldTrialAllocatorIfNeeded();
  const void* new_memory = field_trial_list->field_trial_allocator_->data();
  size_t new_used = field_trial_list->field_trial_allocator_->used();
  EXPECT_EQ(memory, new_memory);
  EXPECT_EQ(used, new_used);
}

TEST_F(FieldTrialListTest, AddTrialsToAllocator) {
  std::string save_string;
  base::ReadOnlySharedMemoryRegion shm_region;

  // Scoping the first FieldTrialList, as we need another one to test that it
  // matches.
  {
    test::ScopedFeatureList scoped_feature_list1;
    scoped_feature_list1.InitWithEmptyFeatureAndFieldTrialLists();

    FieldTrialList::CreateFieldTrial("Trial1", "Group1");
    FieldTrialList::InstantiateFieldTrialAllocatorIfNeeded();
    FieldTrialList::AllStatesToString(&save_string);
    shm_region = FieldTrialList::DuplicateFieldTrialSharedMemoryForTesting();
    ASSERT_TRUE(shm_region.IsValid());
  }

  test::ScopedFeatureList scoped_feature_list2;
  scoped_feature_list2.InitWithEmptyFeatureAndFieldTrialLists();

  // 4 KiB is enough to hold the trials only created for this test.
  base::ReadOnlySharedMemoryMapping shm_mapping = shm_region.MapAt(0, 4 << 10);
  ASSERT_TRUE(shm_mapping.IsValid());
  FieldTrialList::CreateTrialsFromSharedMemoryMapping(std::move(shm_mapping));
  std::string check_string;
  FieldTrialList::AllStatesToString(&check_string);
  EXPECT_EQ(save_string, check_string);
}

TEST_F(FieldTrialListTest, GenerationId) {
  base::ReadOnlySharedMemoryRegion shm_region;
  {
    test::ScopedFeatureList scoped_feature_list1;
    scoped_feature_list1.InitWithEmptyFeatureAndFieldTrialLists();

    EXPECT_EQ(0U, FieldTrialList::GetGenerationId());

    // `FieldTrialList::SetGenerationId()` tracks the logical runtime generation
    // monotonically without modifying Gen-0 shared memory.
    FieldTrialList::SetGenerationId(7U);
    EXPECT_EQ(7U, FieldTrialList::GetGenerationId());

    FieldTrialList::CreateFieldTrial("Trial1", "Group1");
    FieldTrialList::InstantiateFieldTrialAllocatorIfNeeded();
    EXPECT_EQ(7U, FieldTrialList::GetGenerationId());

    FieldTrialList::SetGenerationId(19U);
    EXPECT_EQ(19U, FieldTrialList::GetGenerationId());

    // Decreasing the generation ID is disallowed.
    EXPECT_CHECK_DEATH(FieldTrialList::SetGenerationId(18U));

    shm_region = FieldTrialList::DuplicateFieldTrialSharedMemoryForTesting();
    ASSERT_TRUE(shm_region.IsValid());
  }

  test::ScopedFeatureList scoped_feature_list2;
  scoped_feature_list2.InitWithEmptyFeatureAndFieldTrialLists();
  EXPECT_EQ(0U, FieldTrialList::GetGenerationId());

  base::ReadOnlySharedMemoryMapping shm_mapping = shm_region.Map();
  ASSERT_TRUE(shm_mapping.IsValid());
  ASSERT_TRUE(FieldTrialList::CreateTrialsFromSharedMemoryMapping(
      std::move(shm_mapping)));
  // Gen-0 startup shared memory leaves the child's runtime generation at 0;
  // runtime overlay hydration or Mojo updates advance it.
  EXPECT_EQ(0U, FieldTrialList::GetGenerationId());

  FieldTrialList::ResetGenerationIdForTesting();
  EXPECT_EQ(0U, FieldTrialList::GetGenerationId());
}

TEST_F(FieldTrialListTest,
       RuntimeOverlaySharedMemory_PublishDuplicateAndReset) {
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithEmptyFeatureAndFieldTrialLists();

  EXPECT_EQ(0U, FieldTrialList::GetGenerationId());
  const FieldTrialList::RuntimeOverlayRegion initial_overlay =
      FieldTrialList::DuplicateRuntimeOverlayRegion();
  EXPECT_EQ(0U, initial_overlay.generation_id);
  EXPECT_FALSE(initial_overlay.region.IsValid());

  // Empty blobs are disallowed.
  EXPECT_CHECK_DEATH(FieldTrialList::PublishRuntimeOverlayBlob(1U, {}));
  EXPECT_EQ(0U, FieldTrialList::GetGenerationId());
  EXPECT_EQ(0U, FieldTrialList::DuplicateRuntimeOverlayRegion().generation_id);

  // Publish generation 1 into an exact-sized immutable region.
  const std::vector<uint8_t> blob_v1 = {'v', '1', '-', 'b', 'l', 'o', 'b'};
  EXPECT_TRUE(FieldTrialList::PublishRuntimeOverlayBlob(1U, blob_v1));
  EXPECT_EQ(1U, FieldTrialList::GetGenerationId());

  FieldTrialList::RuntimeOverlayRegion dup_v1 =
      FieldTrialList::DuplicateRuntimeOverlayRegion();
  EXPECT_EQ(1U, dup_v1.generation_id);
  ASSERT_TRUE(dup_v1.region.IsValid());
  EXPECT_EQ(blob_v1.size(), dup_v1.region.GetSize());

  // Non-increasing generation IDs are disallowed.
  EXPECT_CHECK_DEATH(FieldTrialList::PublishRuntimeOverlayBlob(1U, blob_v1));

  // Publishing generation 2 replaces the stored region while any previously
  // duplicated generation-1 handle remains valid and intact.
  const std::vector<uint8_t> blob_v2(128, 0xAB);
  EXPECT_TRUE(FieldTrialList::PublishRuntimeOverlayBlob(2U, blob_v2));
  EXPECT_EQ(2U, FieldTrialList::GetGenerationId());

  ReadOnlySharedMemoryMapping map_v1 = dup_v1.region.Map();
  ASSERT_TRUE(map_v1.IsValid());
  EXPECT_EQ(base::span(blob_v1), map_v1.GetMemoryAsSpan<const uint8_t>());

  FieldTrialList::RuntimeOverlayRegion dup_v2 =
      FieldTrialList::DuplicateRuntimeOverlayRegion();
  EXPECT_EQ(2U, dup_v2.generation_id);
  ASSERT_TRUE(dup_v2.region.IsValid());
  ReadOnlySharedMemoryMapping map_v2 = dup_v2.region.Map();
  ASSERT_TRUE(map_v2.IsValid());
  EXPECT_EQ(base::span(blob_v2), map_v2.GetMemoryAsSpan<const uint8_t>());

  // Advancing logical generation via `SetGenerationId()` leaves the overlay
  // shared-memory generation unchanged.
  FieldTrialList::SetGenerationId(3U);
  EXPECT_EQ(3U, FieldTrialList::GetGenerationId());
  EXPECT_EQ(2U, FieldTrialList::DuplicateRuntimeOverlayRegion().generation_id);

  // An oversized blob (> 8 MiB) advances logical generation and returns false
  // while keeping the previous SHM region intact for Mojo catch-up.
  std::vector<uint8_t> huge_blob((8 << 20) + 1, 0x5A);
  EXPECT_FALSE(FieldTrialList::PublishRuntimeOverlayBlob(4U, huge_blob));
  EXPECT_EQ(4U, FieldTrialList::GetGenerationId());
  FieldTrialList::RuntimeOverlayRegion still_v2 =
      FieldTrialList::DuplicateRuntimeOverlayRegion();
  EXPECT_EQ(2U, still_v2.generation_id);
  ASSERT_TRUE(still_v2.region.IsValid());
  EXPECT_EQ(blob_v2.size(), still_v2.region.GetSize());

  // Resetting for testing clears both generation counters and the region.
  FieldTrialList::ResetGenerationIdForTesting();
  EXPECT_EQ(0U, FieldTrialList::GetGenerationId());
  const FieldTrialList::RuntimeOverlayRegion reset_overlay =
      FieldTrialList::DuplicateRuntimeOverlayRegion();
  EXPECT_EQ(0U, reset_overlay.generation_id);
  EXPECT_FALSE(reset_overlay.region.IsValid());
}

TEST_F(FieldTrialListTest, RuntimeOverlaySharedMemory_ConcurrentPublish) {
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithEmptyFeatureAndFieldTrialLists();

  class ReaderDelegate : public DelegateSimpleThread::Delegate {
   public:
    void Stop() { done_.store(true, std::memory_order_release); }

    void Run() override {
      while (!done_.load(std::memory_order_acquire)) {
        FieldTrialList::RuntimeOverlayRegion overlay =
            FieldTrialList::DuplicateRuntimeOverlayRegion();
        if (!overlay.region.IsValid()) {
          EXPECT_EQ(0U, overlay.generation_id);
          continue;
        }
        ReadOnlySharedMemoryMapping map = overlay.region.Map();
        ASSERT_TRUE(map.IsValid());
        auto bytes = map.GetMemoryAsSpan<const uint8_t>();
        ASSERT_FALSE(bytes.empty());
        const uint8_t expected = bytes[0];
        EXPECT_EQ(static_cast<uint64_t>(expected), overlay.generation_id);
        for (uint8_t b : bytes) {
          EXPECT_EQ(expected, b);
        }
      }
    }

   private:
    std::atomic<bool> done_{false};
  };

  ReaderDelegate reader;
  DelegateSimpleThread t1(&reader, "OverlayReader1");
  DelegateSimpleThread t2(&reader, "OverlayReader2");
  t1.Start();
  t2.Start();
  for (uint64_t gen = 1; gen <= 40; ++gen) {
    std::vector<uint8_t> payload(64 + static_cast<size_t>(gen),
                                 static_cast<uint8_t>(gen));
    EXPECT_TRUE(FieldTrialList::PublishRuntimeOverlayBlob(gen, payload));
  }
  reader.Stop();
  t1.Join();
  t2.Join();
  EXPECT_EQ(40U, FieldTrialList::GetGenerationId());
  EXPECT_EQ(40U, FieldTrialList::DuplicateRuntimeOverlayRegion().generation_id);
}

TEST_F(FieldTrialListTest, DoNotAddSimulatedFieldTrialsToAllocator) {
  constexpr char kTrialName[] = "trial";
  base::ReadOnlySharedMemoryRegion shm_region;
  {
    test::ScopedFeatureList scoped_feature_list1;
    scoped_feature_list1.InitWithEmptyFeatureAndFieldTrialLists();

    // Create a simulated trial and a real trial and call Activate() on them,
    // which should only add the real trial to the field trial allocator.
    FieldTrialList::InstantiateFieldTrialAllocatorIfNeeded();

    // This shouldn't add to the allocator.
    scoped_refptr<FieldTrial> simulated_trial =
        FieldTrial::CreateSimulatedFieldTrial(kTrialName, 100, "Simulated",
                                              0.95);
    simulated_trial->Activate();

    // This should add to the allocator.
    FieldTrial* real_trial =
        FieldTrialList::CreateFieldTrial(kTrialName, "Real");
    real_trial->Activate();

    shm_region = FieldTrialList::DuplicateFieldTrialSharedMemoryForTesting();
    ASSERT_TRUE(shm_region.IsValid());
  }

  // Check that there's only one entry in the allocator.
  test::ScopedFeatureList scoped_feature_list2;
  scoped_feature_list2.InitWithEmptyFeatureAndFieldTrialLists();
  // 4 KiB is enough to hold the trials only created for this test.
  base::ReadOnlySharedMemoryMapping shm_mapping = shm_region.MapAt(0, 4 << 10);
  ASSERT_TRUE(shm_mapping.IsValid());
  FieldTrialList::CreateTrialsFromSharedMemoryMapping(std::move(shm_mapping));
  std::string check_string;
  FieldTrialList::AllStatesToString(&check_string);
  ASSERT_EQ(check_string.find("Simulated"), std::string::npos);
}

TEST_F(FieldTrialListTest, AssociateFieldTrialParams) {
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithEmptyFeatureAndFieldTrialLists();

  std::string trial_name("Trial1");
  std::string group_name("Group1");

  // Create a field trial with some params.
  FieldTrialList::CreateFieldTrial(trial_name, group_name);
  FieldTrialParams params;
  params["key1"] = "value1";
  params["key2"] = "value2";
  FieldTrialParamAssociator::GetInstance()->AssociateFieldTrialParams(
      trial_name, group_name, params);
  FieldTrialList::InstantiateFieldTrialAllocatorIfNeeded();

  // Clear all cached params from the associator.
  FieldTrialParamAssociator::GetInstance()->ClearAllCachedParamsForTesting();
  // Check that the params have been cleared from the cache.
  FieldTrialParams cached_params;
  FieldTrialParamAssociator::GetInstance()->GetFieldTrialParamsWithoutFallback(
      trial_name, group_name, &cached_params);
  EXPECT_EQ(0U, cached_params.size());

  // Check that we fetch the param from shared memory properly.
  FieldTrialParams new_params;
  GetFieldTrialParams(trial_name, &new_params);
  EXPECT_EQ("value1", new_params["key1"]);
  EXPECT_EQ("value2", new_params["key2"]);
  EXPECT_EQ(2U, new_params.size());
}

TEST_F(FieldTrialListTest, ClearParamsFromSharedMemory) {
  std::string trial_name("Trial1");
  std::string group_name("Group1");

  base::ReadOnlySharedMemoryRegion shm_region;
  {
    test::ScopedFeatureList scoped_feature_list1;
    scoped_feature_list1.InitWithEmptyFeatureAndFieldTrialLists();

    // Create a field trial with some params.
    FieldTrial* trial =
        FieldTrialList::CreateFieldTrial(trial_name, group_name);
    FieldTrialParams params;
    params["key1"] = "value1";
    params["key2"] = "value2";
    FieldTrialParamAssociator::GetInstance()->AssociateFieldTrialParams(
        trial_name, group_name, params);
    FieldTrialList::InstantiateFieldTrialAllocatorIfNeeded();

    // Clear all params from the associator AND shared memory. The allocated
    // segments should be different.
    FieldTrial::FieldTrialRef old_ref = trial->ref_;
    FieldTrialParamAssociator::GetInstance()->ClearAllParamsForTesting();
    FieldTrial::FieldTrialRef new_ref = trial->ref_;
    EXPECT_NE(old_ref, new_ref);

    // Check that there are no params associated with the field trial anymore.
    FieldTrialParams new_params;
    GetFieldTrialParams(trial_name, &new_params);
    EXPECT_EQ(0U, new_params.size());
    EXPECT_EQ(std::nullopt,
              FieldTrialParamAssociator::GetInstance()->GetFieldTrialParamValue(
                  trial, "key1"));

    // Now duplicate the handle so we can easily check that the trial is still
    // in shared memory via AllStatesToString.
    shm_region = FieldTrialList::DuplicateFieldTrialSharedMemoryForTesting();
    ASSERT_TRUE(shm_region.IsValid());
  }

  // Check that we have the trial.
  test::ScopedFeatureList scoped_feature_list2;
  scoped_feature_list2.InitWithEmptyFeatureAndFieldTrialLists();
  // 4 KiB is enough to hold the trials only created for this test.
  base::ReadOnlySharedMemoryMapping shm_mapping = shm_region.MapAt(0, 4 << 10);
  ASSERT_TRUE(shm_mapping.IsValid());
  FieldTrialList::CreateTrialsFromSharedMemoryMapping(std::move(shm_mapping));
  std::string check_string;
  FieldTrialList::AllStatesToString(&check_string);
  EXPECT_EQ("*Trial1/Group1", check_string);
}

TEST_F(FieldTrialListTest, DumpAndFetchFromSharedMemory) {
  std::string trial_name("Trial1");
  std::string group_name("Group1");

  // Create a field trial with some params.
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithEmptyFeatureAndFieldTrialLists();

  FieldTrialList::CreateFieldTrial(trial_name, group_name);
  FieldTrialList::CreateFieldTrial("Trial2", "Group2", false,
                                   FieldTrial::OverrideType::kMetricsInternals);
  FieldTrialList::CreateFieldTrial("Trial3", "Group3", false,
                                   FieldTrial::OverrideType::kCommandLine);
  FieldTrialList::CreateFieldTrial("Trial4", "Group4", false,
                                   FieldTrial::OverrideType::kAboutFlags);
  FieldTrialParams params;
  params["key1"] = "value1";
  params["key2"] = "value2";
  FieldTrialParamAssociator::GetInstance()->AssociateFieldTrialParams(
      trial_name, group_name, params);

  // 4 KiB is enough to hold the trials only created for this test.
  base::MappedReadOnlyRegion shm =
      base::ReadOnlySharedMemoryRegion::Create(4 << 10);
  ASSERT_TRUE(shm.IsValid());
  // We _could_ use PersistentMemoryAllocator, this just has less params.
  WritableSharedPersistentMemoryAllocator allocator(std::move(shm.mapping), 1,
                                                    "");

  // Dump and subsequently retrieve the field trial to |allocator|.
  FieldTrialList::DumpAllFieldTrialsToPersistentAllocator(&allocator);
  std::vector<const internal::FieldTrialEntry*> entries =
      internal::FieldTrialEntry::GetAllFieldTrialsFromPersistentAllocator(
          allocator);

  // Check that we have the entry we put in.
  EXPECT_EQ(4u, entries.size());
  const internal::FieldTrialEntry* entry1 = entries[0];
  const internal::FieldTrialEntry* entry2 = entries[1];
  const internal::FieldTrialEntry* entry3 = entries[2];
  const internal::FieldTrialEntry* entry4 = entries[3];

  // Check that the trial information matches.
  std::string_view shm_trial_name;
  std::string_view shm_group_name;
  FieldTrial::OverrideType override_type;
  ASSERT_TRUE(entry1->GetState(shm_trial_name, shm_group_name, override_type));
  EXPECT_EQ(trial_name, shm_trial_name);
  EXPECT_EQ(group_name, shm_group_name);
  EXPECT_EQ(FieldTrial::OverrideType::kNone, override_type);

  // Check that the params match.
  FieldTrialParams shm_params;
  entry1->GetParams(&shm_params);
  EXPECT_EQ(2u, shm_params.size());
  EXPECT_EQ("value1", shm_params["key1"]);
  EXPECT_EQ("value2", shm_params["key2"]);
  EXPECT_EQ(std::optional<std::string>("value1"),
            entry1->GetParamValue("key1"));
  EXPECT_EQ(std::optional<std::string>("value2"),
            entry1->GetParamValue("key2"));
  EXPECT_EQ(std::nullopt, entry1->GetParamValue("missing"));
  EXPECT_EQ(std::nullopt, entry2->GetParamValue("key1"));

  ASSERT_TRUE(entry2->GetState(shm_trial_name, shm_group_name, override_type));
  EXPECT_EQ("Trial2", shm_trial_name);
  EXPECT_EQ("Group2", shm_group_name);
  EXPECT_EQ(FieldTrial::OverrideType::kMetricsInternals, override_type);

  ASSERT_TRUE(entry3->GetState(shm_trial_name, shm_group_name, override_type));
  EXPECT_EQ("Trial3", shm_trial_name);
  EXPECT_EQ("Group3", shm_group_name);
  EXPECT_EQ(FieldTrial::OverrideType::kCommandLine, override_type);

  ASSERT_TRUE(entry4->GetState(shm_trial_name, shm_group_name, override_type));
  EXPECT_EQ("Trial4", shm_trial_name);
  EXPECT_EQ("Group4", shm_group_name);
  EXPECT_EQ(FieldTrial::OverrideType::kAboutFlags, override_type);
}

TEST_F(FieldTrialListTest, FieldTrialEntryRejectsOutOfRangeOverrideType) {
  for (int invalid_override_type :
       {-1, static_cast<int>(FieldTrial::OverrideType::kMaxValue) + 1}) {
    SCOPED_TRACE(invalid_override_type);

    Pickle pickle;
    pickle.WriteString("Trial");
    pickle.WriteString("Group");
    pickle.WriteInt(invalid_override_type);

    base::MappedReadOnlyRegion shm =
        base::ReadOnlySharedMemoryRegion::Create(4 << 10);
    ASSERT_TRUE(shm.IsValid());
    WritableSharedPersistentMemoryAllocator allocator(std::move(shm.mapping), 1,
                                                      "");

    size_t total_size = sizeof(internal::FieldTrialEntry) + pickle.size();
    internal::FieldTrialEntry* entry =
        allocator.New<internal::FieldTrialEntry>(total_size);
    ASSERT_TRUE(entry);
    entry->activated.store(true, std::memory_order_relaxed);
    entry->pickle_size = pickle.size();
    entry->GetPickledDataAsSpan().copy_from(base::span(pickle));

    std::string_view trial_name;
    std::string_view group_name;
    FieldTrial::OverrideType override_type = FieldTrial::OverrideType::kNone;
    EXPECT_FALSE(entry->GetState(trial_name, group_name, override_type));

    FieldTrialParams params;
    EXPECT_FALSE(entry->GetParams(&params));
  }
}

#if BUILDFLAG(USE_BLINK)

#if !BUILDFLAG(IS_IOS)
constexpr shared_memory::SharedMemorySwitch::DescriptorKey kFDKey = 42;
#endif

BASE_FEATURE(kTestFeatureA, base::FEATURE_DISABLED_BY_DEFAULT);
BASE_FEATURE(kTestFeatureB, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE(kTestFeatureC, base::FEATURE_ENABLED_BY_DEFAULT);
BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kTestCountryDisabledFeature,
                                       FEATURE_DISABLED_FOR_COUNTRIES,
                                       "us");
BASE_FEATURE_WITH_COUNTRY_RESTRICTIONS(kTestCountryEnabledFeature,
                                       FEATURE_ENABLED_FOR_COUNTRIES,
                                       "us");

MULTIPROCESS_TEST_MAIN(CreateTrialsInChildProcess) {
#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_APPLE) && !BUILDFLAG(IS_ANDROID)
  // Since the fd value will be mapped from the global descriptors singleton,
  // set it there. We use the same value both for the key and the actual fd for
  // simplicity.
  // Note: On Android, the launch service already sets up the mapping.
  base::GlobalDescriptors::GetInstance()->Set(kFDKey, kFDKey);
#endif

  // Create and populate the field trial list singleton.
  FieldTrialList field_trial_list;
  FieldTrialList::CreateTrialsInChildProcess(*CommandLine::ForCurrentProcess());

  // Create and populate the feature list singleton.
  auto feature_list = std::make_unique<FeatureList>();
  base::FieldTrialList::ApplyFeatureOverridesInChildProcess(feature_list.get());
  FeatureList::SetInstance(std::move(feature_list));

  // Validate the expected field trial and feature state.
  CHECK_EQ("Group1", FieldTrialList::FindFullName("Trial1"));
  CHECK(FeatureList::IsEnabled(kTestFeatureA));
  CHECK(!FeatureList::IsEnabled(kTestFeatureB));
  CHECK(!FeatureList::IsEnabled(kTestFeatureC));
  CHECK(!FeatureList::IsEnabled(kTestCountryDisabledFeature));
  CHECK(FeatureList::IsEnabled(kTestCountryEnabledFeature));
  return 0;
}

#if !BUILDFLAG(IS_IOS)
TEST_F(FieldTrialListTest, PassFieldTrialSharedMemoryOnCommandLine) {
  // Setup some field trial state.
  test::ScopedFeatureList scoped_feature_list1;
  scoped_feature_list1.InitWithEmptyFeatureAndFieldTrialLists();
  auto feature_list = std::make_unique<FeatureList>();
  feature_list->InitFromCommandLine(kTestFeatureA.name, kTestFeatureB.name);
  FieldTrial* trial = FieldTrialList::CreateFieldTrial("Trial1", "Group1");
  feature_list->RegisterFieldTrialOverride(
      kTestFeatureC.name, FeatureList::OVERRIDE_DISABLE_FEATURE, trial);
  feature_list->SetVariationCountry("us");
  test::ScopedFeatureList scoped_feature_list2;
  scoped_feature_list2.InitWithFeatureList(std::move(feature_list));

  // Prepare to launch a child process.
  CommandLine command_line = GetMultiProcessTestChildBaseCommandLine();
  LaunchOptions launch_options;

  base::shared_memory::SharedMemorySwitch shared_memory_switch(
      switches::kFieldTrialHandle, 'fldt', kFDKey);

  FieldTrialList::PopulateLaunchOptionsWithFieldTrialState(
      &shared_memory_switch, &command_line, &launch_options);
#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_APPLE)
  launch_options.fds_to_remap.emplace_back(
      shared_memory_switch.out_descriptor_to_share.get(), kFDKey);
#endif  // BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_APPLE)

  // The shared memory handle should be specified.
  EXPECT_TRUE(command_line.HasSwitch(switches::kFieldTrialHandle));

  // Explicitly specified enabled/disabled features should be specified.
  EXPECT_EQ(kTestFeatureA.name,
            command_line.GetSwitchValueASCII(switches::kEnableFeatures));
  EXPECT_EQ(kTestFeatureB.name,
            command_line.GetSwitchValueASCII(switches::kDisableFeatures));

  // Run the child.
  Process process = SpawnMultiProcessTestChild("CreateTrialsInChildProcess",
                                               command_line, launch_options);
  int exit_code = -1;
  EXPECT_TRUE(WaitForMultiprocessTestChildExit(
      process, TestTimeouts::action_timeout(), &exit_code));
  EXPECT_EQ(0, exit_code);
}
#endif

// Verify that the field trial shared memory handle is really read-only, and
// does not allow writable mappings.
TEST_F(FieldTrialListTest, CheckReadOnlySharedMemoryRegion) {
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithEmptyFeatureAndFieldTrialLists();

  FieldTrialList::CreateFieldTrial("Trial1", "Group1");

  FieldTrialList::InstantiateFieldTrialAllocatorIfNeeded();

  base::ReadOnlySharedMemoryRegion region =
      FieldTrialList::DuplicateFieldTrialSharedMemoryForTesting();
  ASSERT_TRUE(region.IsValid());

  ASSERT_TRUE(CheckReadOnlyPlatformSharedMemoryRegionForTesting(
      base::ReadOnlySharedMemoryRegion::TakeHandleForSerialization(
          std::move(region))));
}
#endif  // BUILDFLAG(USE_BLINK)

TEST_F(FieldTrialListTest, TestGetRandomizedFieldTrialCount) {
  EXPECT_EQ(0u, FieldTrialList::GetFieldTrialCount());
  EXPECT_EQ(0u, FieldTrialList::GetRandomizedFieldTrialCount());

  const char name1[] = "name 1 test";
  const char name2[] = "name 2 test";
  const char name3[] = "name 3 test";
  const char group1[] = "group 1";

  // Create a field trial with a single group.
  scoped_refptr<FieldTrial> trial1 =
      FieldTrialList::CreateFieldTrial(name1, group1);
  EXPECT_NE(FieldTrial::kNotFinalized, trial1->group_);
  EXPECT_EQ(group1, trial1->group_name_internal());

  EXPECT_EQ(1u, FieldTrialList::GetFieldTrialCount());
  EXPECT_EQ(0u, FieldTrialList::GetRandomizedFieldTrialCount());

  // Create a randomized field trial.
  scoped_refptr<FieldTrial> trial2 =
      CreateFieldTrial(name2, 10, "default name 2 test");
  EXPECT_EQ(FieldTrial::kNotFinalized, trial2->group_);
  EXPECT_EQ(name2, trial2->trial_name());
  EXPECT_EQ("", trial2->group_name_internal());

  EXPECT_EQ(2u, FieldTrialList::GetFieldTrialCount());
  EXPECT_EQ(1u, FieldTrialList::GetRandomizedFieldTrialCount());

  // Append a first group to trial 2. This doesn't affect GetFieldTrialCount()
  // and GetRandomizedFieldTrialCount().
  trial2->AppendGroup("a first group", 7);

  EXPECT_EQ(2u, FieldTrialList::GetFieldTrialCount());
  EXPECT_EQ(1u, FieldTrialList::GetRandomizedFieldTrialCount());

  // Create another randomized field trial.
  scoped_refptr<FieldTrial> trial3 =
      CreateFieldTrial(name3, 10, "default name 3 test");
  EXPECT_EQ(FieldTrial::kNotFinalized, trial3->group_);
  EXPECT_EQ(name3, trial3->trial_name());
  EXPECT_EQ("", trial3->group_name_internal());

  EXPECT_EQ(3u, FieldTrialList::GetFieldTrialCount());
  EXPECT_EQ(2u, FieldTrialList::GetRandomizedFieldTrialCount());

  // Note: FieldTrialList should delete the objects at shutdown.
}

TEST_F(FieldTrialListTest, GetActiveFieldTrialGroups_RuntimeOverrides) {
  // Clear any existing overrides.
  base::RuntimeFieldTrialOverrides::GetInstance()->ResetForTesting();

  // Create an active trial that will be overridden.
  scoped_refptr<FieldTrial> overridden_trial =
      FieldTrialList::CreateFieldTrial("OverriddenTrial", "GroupA");
  overridden_trial->Activate();
  // Create another active trial that will NOT be overridden.
  scoped_refptr<FieldTrial> active_trial =
      FieldTrialList::CreateFieldTrial("ActiveTrial", "GroupB");
  active_trial->Activate();

  // Apply a runtime override. Here "OverrideTrial" overrides "OverriddenTrial".
  auto pass_key = variations::VariationsService::CreatePassKeyForTesting();
  auto* overrides = base::RuntimeFieldTrialOverrides::GetInstance();
  auto override1 = std::make_unique<base::RuntimeFieldTrialInfo>(
      "OverrideTrial", "OverrideGroup", base::FieldTrialParams(),
      overridden_trial.get());
  auto* override1_ptr = override1.get();
  ASSERT_TRUE(
      overrides->ApplyRuntimeOverride(pass_key, std::move(override1), ""));
  override1_ptr->Activate();

  // Apply a runtime override that does not override any existing trial.
  auto override2 = std::make_unique<base::RuntimeFieldTrialInfo>(
      "StandaloneOverrideTrial", "OverrideGroup2", base::FieldTrialParams(),
      nullptr);
  auto* override2_ptr = override2.get();
  ASSERT_TRUE(
      overrides->ApplyRuntimeOverride(pass_key, std::move(override2), ""));
  override2_ptr->Activate();

  // 1. Check with |include_runtime_overrides| = false.
  {
    FieldTrial::ActiveGroups active_groups;
    FieldTrialList::GetActiveFieldTrialGroupsInternal(
        &active_groups, /*include_low_anonymity=*/false,
        /*include_runtime_overrides=*/false);

    std::set<std::pair<std::string, std::string>> active_pairs;
    for (const auto& group : active_groups) {
      active_pairs.insert({group.trial_name, group.group_name});
    }
    EXPECT_TRUE(active_pairs.contains({"ActiveTrial", "GroupB"}));
    EXPECT_TRUE(active_pairs.contains({"OverriddenTrial", "GroupA"}));
    EXPECT_FALSE(active_pairs.contains({"OverrideTrial", "OverrideGroup"}));
    EXPECT_FALSE(
        active_pairs.contains({"StandaloneOverrideTrial", "OverrideGroup2"}));
  }

  // 2. Check with |include_runtime_overrides| = true.
  {
    FieldTrial::ActiveGroups active_groups;
    FieldTrialList::GetActiveFieldTrialGroupsInternal(
        &active_groups, /*include_low_anonymity=*/false,
        /*include_runtime_overrides=*/true);

    std::set<std::pair<std::string, std::string>> active_pairs;
    for (const auto& group : active_groups) {
      active_pairs.insert({group.trial_name, group.group_name});
    }
    EXPECT_TRUE(active_pairs.contains({"ActiveTrial", "GroupB"}));
    EXPECT_FALSE(active_pairs.contains({"OverriddenTrial", "GroupA"}));
    EXPECT_TRUE(active_pairs.contains({"OverrideTrial", "OverrideGroup"}));
    EXPECT_TRUE(
        active_pairs.contains({"StandaloneOverrideTrial", "OverrideGroup2"}));
  }

  // 3. Check with an inactive runtime override (starts inactive).
  {
    scoped_refptr<FieldTrial> trial3 =
        FieldTrialList::CreateFieldTrial("OverriddenTrial3", "Group3");
    trial3->Activate();

    auto override3 = std::make_unique<base::RuntimeFieldTrialInfo>(
        "InactiveOverrideTrial", "InactiveGroup", base::FieldTrialParams(),
        trial3.get());
    auto* override3_ptr = override3.get();
    ASSERT_TRUE(
        overrides->ApplyRuntimeOverride(pass_key, std::move(override3), ""));

    // When is_active = false, neither the overridden trial nor the override
    // should be included in active groups.
    FieldTrial::ActiveGroups active_groups;
    FieldTrialList::GetActiveFieldTrialGroupsInternal(
        &active_groups, /*include_low_anonymity=*/false,
        /*include_runtime_overrides=*/true);

    std::set<std::pair<std::string, std::string>> active_pairs;
    for (const auto& group : active_groups) {
      active_pairs.insert({group.trial_name, group.group_name});
    }
    EXPECT_FALSE(active_pairs.contains({"OverriddenTrial3", "Group3"}));
    EXPECT_FALSE(
        active_pairs.contains({"InactiveOverrideTrial", "InactiveGroup"}));

    // Once activated, the override should appear in active groups.
    override3_ptr->Activate();

    active_groups.clear();
    FieldTrialList::GetActiveFieldTrialGroupsInternal(
        &active_groups, /*include_low_anonymity=*/false,
        /*include_runtime_overrides=*/true);

    active_pairs.clear();
    for (const auto& group : active_groups) {
      active_pairs.insert({group.trial_name, group.group_name});
    }
    EXPECT_FALSE(active_pairs.contains({"OverriddenTrial3", "Group3"}));
    EXPECT_TRUE(
        active_pairs.contains({"InactiveOverrideTrial", "InactiveGroup"}));
  }

  // Clean up.
  base::RuntimeFieldTrialOverrides::GetInstance()->ResetForTesting();
}

TEST_F(FieldTrialListTest, GetParamsFromSharedMemory_Overflow) {
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithEmptyFeatureAndFieldTrialLists();

  const char* trial_name = "Trial";
  const char* group_name = "Group";
  scoped_refptr<FieldTrial> trial =
      FieldTrialList::CreateFieldTrial(trial_name, group_name);
  ASSERT_TRUE(trial);

  FieldTrialList::InstantiateFieldTrialAllocatorIfNeeded();
  FieldTrialList::FieldTrialAllocator* allocator =
      FieldTrialList::GetInstance()->field_trial_allocator_.get();
  ASSERT_TRUE(allocator);

  FieldTrial::FieldTrialRef ref = trial->ref_;
  ASSERT_NE(ref, FieldTrialList::FieldTrialAllocator::kReferenceNull);

  internal::FieldTrialEntry* entry =
      allocator->GetAsObject<internal::FieldTrialEntry>(ref);
  ASSERT_TRUE(entry);

  auto* associator = FieldTrialParamAssociator::GetInstance();
  FieldTrialParams params;
  // Non-wrapping size exceeding the allocated block must be rejected.
  entry->pickle_size = 4 << 10;
  EXPECT_FALSE(associator->GetFieldTrialParams(trial.get(), &params));
  EXPECT_EQ(std::nullopt,
            associator->GetFieldTrialParamValue(trial.get(), "x"));

  // Size exceeding UINT32_MAX (relevant for 32-bit size_t conversion).
  entry->pickle_size = uint64_t{1} << 32;
  EXPECT_FALSE(associator->GetFieldTrialParams(trial.get(), &params));
  EXPECT_EQ(std::nullopt,
            associator->GetFieldTrialParamValue(trial.get(), "x"));

  // Set pickle_size to a value that will overflow when added to
  // sizeof(FieldTrialEntry).
  entry->pickle_size = std::numeric_limits<uint64_t>::max() - 8;

  // This should return false and not crash.
  EXPECT_FALSE(associator->GetFieldTrialParams(trial.get(), &params));
  EXPECT_EQ(std::nullopt,
            associator->GetFieldTrialParamValue(trial.get(), "x"));
}

TEST_F(FieldTrialListTest, FieldTrialParamValueFromSharedMemoryInChildProcess) {
  base::ReadOnlySharedMemoryRegion shm_region;
  {
    test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithEmptyFeatureAndFieldTrialLists();
    auto* associator = FieldTrialParamAssociator::GetInstance();

    FieldTrial* trial = FieldTrialList::CreateFieldTrial("Trial1", "Group1");
    ASSERT_TRUE(trial);
    ASSERT_TRUE(associator->AssociateFieldTrialParams(
        "Trial1", "Group1",
        {{"key1", "value1"}, {"empty_key", ""}, {"key2", "value2"}}));

    FieldTrial* empty_trial =
        FieldTrialList::CreateFieldTrial("TrialEmpty", "Group1");
    ASSERT_TRUE(empty_trial);
    ASSERT_TRUE(
        associator->AssociateFieldTrialParams("TrialEmpty", "Group1", {}));

    // Keep an inactive trial in shared memory to verify child activation.
    scoped_refptr<FieldTrial> inactive_trial =
        CreateFieldTrial("TrialInactive", 100, "Group1");
    ASSERT_TRUE(inactive_trial);
    ASSERT_TRUE(associator->AssociateFieldTrialParams("TrialInactive", "Group1",
                                                      {{"k", "7"}}));

    FieldTrialList::InstantiateFieldTrialAllocatorIfNeeded();

    shm_region = FieldTrialList::DuplicateFieldTrialSharedMemoryForTesting();
    ASSERT_TRUE(shm_region.IsValid());

    // Clearing only cached params forces single-param lookups to fall back to
    // shared memory.
    associator->ClearAllCachedParamsForTesting();
    FieldTrialParams cached;
    EXPECT_FALSE(associator->GetFieldTrialParamsWithoutFallback(
        "Trial1", "Group1", &cached));
    EXPECT_EQ(std::optional<std::string>("value1"),
              associator->GetFieldTrialParamValue(trial, "key1"));
    EXPECT_EQ(std::optional<std::string>(""),
              associator->GetFieldTrialParamValue(trial, "empty_key"));
    EXPECT_EQ(std::nullopt,
              associator->GetFieldTrialParamValue(trial, "missing"));
    EXPECT_EQ(std::nullopt,
              associator->GetFieldTrialParamValue(empty_trial, "key1"));
    EXPECT_FALSE(FieldTrialList::IsTrialActive("TrialInactive"));
  }

  // Simulate a child process mapping the read-only shared memory segment with
  // no locally cached entries in FieldTrialParamAssociator.
  test::ScopedFeatureList child_scoped_feature_list;
  child_scoped_feature_list.InitWithEmptyFeatureAndFieldTrialLists();
  FieldTrialParamAssociator::GetInstance()->ClearAllCachedParamsForTesting();

  base::ReadOnlySharedMemoryMapping shm_mapping = shm_region.Map();
  ASSERT_TRUE(shm_mapping.IsValid());
  ASSERT_TRUE(FieldTrialList::CreateTrialsFromSharedMemoryMapping(
      std::move(shm_mapping)));

  FieldTrialParams cached;
  EXPECT_FALSE(
      FieldTrialParamAssociator::GetInstance()
          ->GetFieldTrialParamsWithoutFallback("Trial1", "Group1", &cached));
  EXPECT_EQ("value1", GetFieldTrialParamValue("Trial1", "key1"));
  EXPECT_EQ("", GetFieldTrialParamValue("Trial1", "empty_key"));
  EXPECT_EQ("value2", GetFieldTrialParamValue("Trial1", "key2"));
  EXPECT_EQ("", GetFieldTrialParamValue("Trial1", "missing"));
  EXPECT_EQ("", GetFieldTrialParamValue("TrialEmpty", "key1"));

  // Reading a param for an unactivated trial activates it in the child.
  ASSERT_FALSE(FieldTrialList::IsTrialActive("TrialInactive"));
  EXPECT_EQ("7", GetFieldTrialParamValue("TrialInactive", "k"));
  EXPECT_TRUE(FieldTrialList::IsTrialActive("TrialInactive"));

  static BASE_FEATURE(kChildSharedMemoryParamFeature,
                      FEATURE_DISABLED_BY_DEFAULT);
  FieldTrial* child_trial = FieldTrialList::Find("Trial1");
  ASSERT_TRUE(child_trial);
  auto feature_list = std::make_unique<FeatureList>();
  feature_list->RegisterFieldTrialOverride(kChildSharedMemoryParamFeature.name,
                                           FeatureList::OVERRIDE_ENABLE_FEATURE,
                                           child_trial);
  // Replace the active FeatureList directly under `child_scoped_feature_list`
  // rather than using a nested ScopedFeatureList: at teardown,
  // `child_scoped_feature_list` destroys the active FeatureList first, then
  // destroys the read-only child FieldTrialList before calling
  // ClearAllParamsForTesting(), and finally restores the saved original
  // FeatureList and FieldTrialList.
  FeatureList::ClearInstanceForTesting();
  FeatureList::SetInstance(std::move(feature_list));

  EXPECT_EQ("value1", GetFieldTrialParamByFeatureAsString(
                          kChildSharedMemoryParamFeature, "key1", "default"));
  EXPECT_EQ("", GetFieldTrialParamByFeatureAsString(
                    kChildSharedMemoryParamFeature, "empty_key", "default"));
  EXPECT_EQ("default",
            GetFieldTrialParamByFeatureAsString(kChildSharedMemoryParamFeature,
                                                "missing", "default"));
}

TEST_F(FieldTrialListTest,
       FieldTrialParamValue_CacheHitDoesNotFallbackToSharedMemory) {
  test::ScopedFeatureList scoped_feature_list;
  scoped_feature_list.InitWithEmptyFeatureAndFieldTrialLists();
  auto* associator = FieldTrialParamAssociator::GetInstance();

  scoped_refptr<FieldTrial> trial_cached =
      CreateFieldTrial("TrialCached", 100, "Group1");
  ASSERT_TRUE(associator->AssociateFieldTrialParams("TrialCached", "Group1",
                                                    {{"shm_key", "from_shm"}}));

  scoped_refptr<FieldTrial> trial_empty =
      CreateFieldTrial("TrialCachedEmpty", 100, "Group1");
  ASSERT_TRUE(associator->AssociateFieldTrialParams(
      "TrialCachedEmpty", "Group1", {{"shm_key", "from_shm"}}));

  // Persist both trials' parameters to shared memory while still inactive.
  FieldTrialList::InstantiateFieldTrialAllocatorIfNeeded();

  // Clear only the local cache, then re-associate different cached entries.
  associator->ClearAllCachedParamsForTesting();
  ASSERT_TRUE(associator->AssociateFieldTrialParams(
      "TrialCached", "Group1", {{"cached_key", "from_cache"}}));
  ASSERT_TRUE(
      associator->AssociateFieldTrialParams("TrialCachedEmpty", "Group1", {}));

  // Missing keys on cached (trial, group) entries must not fall back to shared
  // memory.
  EXPECT_EQ(
      std::optional<std::string>("from_cache"),
      associator->GetFieldTrialParamValue(trial_cached.get(), "cached_key"));
  EXPECT_EQ(std::nullopt,
            associator->GetFieldTrialParamValue(trial_cached.get(), "shm_key"));
  EXPECT_EQ(std::nullopt,
            associator->GetFieldTrialParamValue(trial_empty.get(), "shm_key"));
}

TEST_F(FieldTrialTest, FieldTrialParamEntry_EdgeCasesAndMalformedPickles) {
  LocalPersistentMemoryAllocator allocator(16 << 10, 0, "");
  auto make_entry = [&](span<const uint8_t> pickled_bytes) {
    const size_t total_size =
        sizeof(internal::FieldTrialEntry) + pickled_bytes.size();
    internal::FieldTrialEntry* entry =
        allocator.New<internal::FieldTrialEntry>(total_size);
    CHECK(entry);
    entry->activated.store(0, std::memory_order_relaxed);
    entry->pickle_size = pickled_bytes.size();
    entry->GetPickledDataAsSpan().copy_from(pickled_bytes);
    return entry;
  };
  auto make_base_pickle = [] {
    Pickle pickle;
    pickle.WriteString("Trial");
    pickle.WriteString("Group");
    pickle.WriteInt(static_cast<int>(FieldTrial::OverrideType::kNone));
    pickle.WriteString("k1");
    pickle.WriteString("v1");
    return pickle;
  };
  auto expect_malformed = [&](span<const uint8_t> bytes,
                              std::string_view extra_key = {}) {
    const internal::FieldTrialEntry* entry = make_entry(bytes);
    FieldTrialParams params;
    EXPECT_FALSE(entry->GetParams(&params));
    EXPECT_TRUE(params.empty());
    EXPECT_EQ(std::nullopt, entry->GetParamValue("k1"));
    EXPECT_EQ(std::nullopt, entry->GetParamValue(extra_key));
  };

  // Valid empty key, empty value, and duplicate keys (last-write-wins).
  {
    Pickle pickle;
    pickle.WriteString("Trial");
    pickle.WriteString("Group");
    pickle.WriteInt(static_cast<int>(FieldTrial::OverrideType::kNone));
    pickle.WriteString("");
    pickle.WriteString("empty_key_val");
    pickle.WriteString("dup");
    pickle.WriteString("first");
    pickle.WriteString("dup");
    pickle.WriteString("second");
    pickle.WriteString("to_empty");
    pickle.WriteString("initial");
    pickle.WriteString("to_empty");
    pickle.WriteString("");

    const internal::FieldTrialEntry* entry = make_entry(pickle.AsBytes());
    FieldTrialParams params;
    EXPECT_TRUE(entry->GetParams(&params));
    EXPECT_EQ("empty_key_val", params[""]);
    EXPECT_EQ("second", params["dup"]);
    EXPECT_EQ("", params["to_empty"]);
    EXPECT_EQ(std::optional<std::string>("empty_key_val"),
              entry->GetParamValue(""));
    EXPECT_EQ(std::optional<std::string>("second"),
              entry->GetParamValue("dup"));
    EXPECT_EQ(std::optional<std::string>(""), entry->GetParamValue("to_empty"));
    EXPECT_EQ(std::nullopt, entry->GetParamValue("missing"));
  }

  // Dangling non-empty key without a value.
  {
    Pickle pickle = make_base_pickle();
    pickle.WriteString("dangling_key");
    expect_malformed(pickle.AsBytes(), "dangling_key");
  }

  // Dangling empty key without a value.
  {
    Pickle pickle = make_base_pickle();
    pickle.WriteString("");
    expect_malformed(pickle.AsBytes(), "");
  }

  // Truncated key record (oversized string length claiming unread bytes).
  {
    Pickle pickle = make_base_pickle();
    pickle.WriteInt(1000);
    expect_malformed(pickle.AsBytes());
  }

  // Truncated value record after an empty key (negative length prefix).
  {
    Pickle pickle = make_base_pickle();
    pickle.WriteString("");
    pickle.WriteInt(-1);
    expect_malformed(pickle.AsBytes(), "");
  }

  // Empty pickle (pickle_size == 0) and header missing `override_type`.
  expect_malformed({});
  {
    Pickle partial_header;
    partial_header.WriteString("Trial");
    partial_header.WriteString("Group");
    expect_malformed(partial_header.AsBytes());
  }

  // Out-of-range `override_type` values must be rejected.
  for (int invalid_override_type :
       {-1, static_cast<int>(FieldTrial::OverrideType::kMaxValue) + 1}) {
    Pickle pickle;
    pickle.WriteString("Trial");
    pickle.WriteString("Group");
    pickle.WriteInt(invalid_override_type);
    pickle.WriteString("k1");
    pickle.WriteString("v1");
    expect_malformed(pickle.AsBytes());
  }
}

TEST_F(FieldTrialTest, TestAllParamsToString) {
  std::string exptected_output = "t1.g1:p1/v1/p2/v2";

  // Create study with one group and two params.
  FieldTrialParams params;
  params["p1"] = "v1";
  params["p2"] = "v2";
  FieldTrialParamAssociator::GetInstance()->AssociateFieldTrialParams(
      "t1", "g1", params);
  EXPECT_EQ("", FieldTrialList::AllParamsToString(&MockEscapeQueryParamValue));

  scoped_refptr<FieldTrial> trial1 = CreateFieldTrial("t1", 100, "Default");
  trial1->AppendGroup("g1", 100);
  trial1->Activate();
  EXPECT_EQ(exptected_output,
            FieldTrialList::AllParamsToString(&MockEscapeQueryParamValue));

  // Create study with two groups and params that don't belog to the assigned
  // group. This should be in the output.
  FieldTrialParamAssociator::GetInstance()->AssociateFieldTrialParams(
      "t2", "g2", params);
  scoped_refptr<FieldTrial> trial2 = CreateFieldTrial("t2", 100, "Default");
  trial2->AppendGroup("g1", 100);
  trial2->AppendGroup("g2", 0);
  trial2->Activate();
  EXPECT_EQ(exptected_output,
            FieldTrialList::AllParamsToString(&MockEscapeQueryParamValue));
}

TEST_F(FieldTrialTest, GetActiveFieldTrialGroups_LowAnonymity) {
  // Create a field trial with a single winning group.
  scoped_refptr<FieldTrial> trial_1 = CreateFieldTrial("Normal", 10, "Default");
  trial_1->AppendGroup("Winner 1", 10);
  trial_1->Activate();

  // Create a second field trial with a single winning group, marked as
  // low-anonymity.
  scoped_refptr<FieldTrial> trial_2 = CreateFieldTrial(
      "Low anonymity", 10, "Default", /*is_low_anonymity=*/true);
  trial_2->AppendGroup("Winner 2", 10);
  trial_2->Activate();

  // Check that |FieldTrialList::GetActiveFieldTrialGroups()| does not include
  // the low-anonymity trial.
  FieldTrial::ActiveGroups active_groups_for_metrics;
  FieldTrialList::GetActiveFieldTrialGroups(&active_groups_for_metrics);
  EXPECT_THAT(
      active_groups_for_metrics,
      testing::UnorderedPointwise(CompareActiveGroupToFieldTrial(), {trial_1}));

  // Check that
  // |FieldTrialListIncludingLowAnonymity::GetActiveFieldTrialGroups()| includes
  // both trials.
  FieldTrial::ActiveGroups active_groups;
  FieldTrialListIncludingLowAnonymity::GetActiveFieldTrialGroupsForTesting(
      &active_groups);
  EXPECT_THAT(active_groups,
              testing::UnorderedPointwise(CompareActiveGroupToFieldTrial(),
                                          {trial_1, trial_2}));
}

TEST_F(FieldTrialTest, ObserveIncludingLowAnonymity) {
  TestFieldTrialObserver observer;
  TestFieldTrialObserverIncludingLowAnonymity low_anonymity_observer;

  // Create a low-anonymity trial with one active group.
  const char kTrialName[] = "TrialToObserve1";
  scoped_refptr<FieldTrial> trial = CreateFieldTrial(
      kTrialName, 100, kDefaultGroupName, /*is_low_anonymity=*/true);
  trial->Activate();

  // Only the low_anonymity_observer should be notified.
  EXPECT_EQ("", observer.trial_name());
  EXPECT_EQ("", observer.group_name());
  EXPECT_EQ(kTrialName, low_anonymity_observer.trial_name());
  EXPECT_EQ(kDefaultGroupName, low_anonymity_observer.group_name());
}

TEST_F(FieldTrialTest, ParseFieldTrialsString) {
  std::vector<FieldTrial::State> entries;
  ASSERT_TRUE(FieldTrial::ParseFieldTrialsString(
      "Trial1/Group1", FieldTrial::OverrideType::kNone, entries));

  ASSERT_EQ(entries.size(), 1ul);
  const FieldTrial::State& entry = entries[0];
  EXPECT_EQ("Trial1", entry.trial_name);
  EXPECT_EQ("Group1", entry.group_name);
  EXPECT_EQ(false, entry.activated);
  EXPECT_EQ(FieldTrial::OverrideType::kNone, entry.override_type);
}

TEST_F(FieldTrialTest, ParseFieldTrialsStringTwoStudies) {
  std::vector<FieldTrial::State> entries;
  ASSERT_TRUE(FieldTrial::ParseFieldTrialsString(
      "Trial1/Group1/*Trial2/Group2/", FieldTrial::OverrideType::kCommandLine,
      entries));

  ASSERT_EQ(entries.size(), 2ul);
  const FieldTrial::State& entry1 = entries[0];
  EXPECT_EQ("Trial1", entry1.trial_name);
  EXPECT_EQ("Group1", entry1.group_name);
  EXPECT_EQ(false, entry1.activated);
  EXPECT_EQ(FieldTrial::OverrideType::kCommandLine, entry1.override_type);

  const FieldTrial::State& entry2 = entries[1];
  EXPECT_EQ("Trial2", entry2.trial_name);
  EXPECT_EQ("Group2", entry2.group_name);
  EXPECT_EQ(true, entry2.activated);
  EXPECT_EQ(FieldTrial::OverrideType::kCommandLine, entry2.override_type);
}

TEST_F(FieldTrialTest, ParseFieldTrialsStringEmpty) {
  std::vector<FieldTrial::State> entries;
  ASSERT_TRUE(FieldTrial::ParseFieldTrialsString(
      "", FieldTrial::OverrideType::kNone, entries));

  ASSERT_EQ(entries.size(), 0ul);
}

TEST_F(FieldTrialTest, ParseFieldTrialsStringInvalid) {
  std::vector<FieldTrial::State> entries;
  EXPECT_FALSE(FieldTrial::ParseFieldTrialsString(
      "A/", FieldTrial::OverrideType::kNone, entries));
  EXPECT_FALSE(FieldTrial::ParseFieldTrialsString(
      "/A", FieldTrial::OverrideType::kNone, entries));
  EXPECT_FALSE(FieldTrial::ParseFieldTrialsString(
      "//", FieldTrial::OverrideType::kNone, entries));
  EXPECT_FALSE(FieldTrial::ParseFieldTrialsString(
      "///", FieldTrial::OverrideType::kNone, entries));
}

TEST_F(FieldTrialTest, BuildFieldTrialStateString) {
  FieldTrial::State state1;
  state1.trial_name = "Trial";
  state1.group_name = "Group";
  state1.activated = false;

  FieldTrial::State state2;
  state2.trial_name = "Foo";
  state2.group_name = "Bar";
  state2.activated = true;

  EXPECT_EQ("Trial/Group", FieldTrial::BuildFieldTrialStateString({state1}));
  EXPECT_EQ("Trial/Group/*Foo/Bar",
            FieldTrial::BuildFieldTrialStateString({state1, state2}));
}

TEST_F(FieldTrialTest, GetAllFieldTrialStatesPreservesOverrideType) {
  FieldTrialList::CreateFieldTrial("NormalTrial", "Group1",
                                   /*is_low_anonymity=*/false,
                                   FieldTrial::OverrideType::kNone);
  FieldTrialList::CreateFieldTrial("InternalsOverriddenTrial", "Group2",
                                   /*is_low_anonymity=*/false,
                                   FieldTrial::OverrideType::kMetricsInternals)
      ->Activate();
  FieldTrialList::CreateFieldTrial("CommandLineOverriddenTrial", "Group3",
                                   /*is_low_anonymity=*/false,
                                   FieldTrial::OverrideType::kCommandLine)
      ->Activate();
  FieldTrialList::CreateFieldTrial("AboutFlagsOverriddenTrial", "Group4",
                                   /*is_low_anonymity=*/false,
                                   FieldTrial::OverrideType::kAboutFlags)
      ->Activate();

  {
    test::ScopedFeatureList scoped_feature_list;
    scoped_feature_list.InitWithEmptyFeatureAndFieldTrialLists();
  }

  FieldTrial* normal_trial = FieldTrialList::Find("NormalTrial");
  ASSERT_TRUE(normal_trial);
  EXPECT_EQ("Group1", normal_trial->GetGroupNameWithoutActivation());
  EXPECT_EQ(FieldTrial::OverrideType::kNone, normal_trial->override_type());
  EXPECT_FALSE(normal_trial->IsOverridden());

  FieldTrial* internals_trial =
      FieldTrialList::Find("InternalsOverriddenTrial");
  ASSERT_TRUE(internals_trial);
  EXPECT_EQ("Group2", internals_trial->group_name());
  EXPECT_EQ(FieldTrial::OverrideType::kMetricsInternals,
            internals_trial->override_type());
  EXPECT_TRUE(internals_trial->IsOverridden());

  FieldTrial* cmdline_trial =
      FieldTrialList::Find("CommandLineOverriddenTrial");
  ASSERT_TRUE(cmdline_trial);
  EXPECT_EQ("Group3", cmdline_trial->group_name());
  EXPECT_EQ(FieldTrial::OverrideType::kCommandLine,
            cmdline_trial->override_type());
  EXPECT_TRUE(cmdline_trial->IsOverridden());

  FieldTrial* about_flags_trial =
      FieldTrialList::Find("AboutFlagsOverriddenTrial");
  ASSERT_TRUE(about_flags_trial);
  EXPECT_EQ("Group4", about_flags_trial->group_name());
  EXPECT_EQ(FieldTrial::OverrideType::kAboutFlags,
            about_flags_trial->override_type());
  EXPECT_TRUE(about_flags_trial->IsOverridden());
}

}  // namespace base
