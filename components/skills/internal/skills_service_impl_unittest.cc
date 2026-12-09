// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/skills/internal/skills_service_impl.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "components/optimization_guide/core/hints/mock_optimization_guide_decider.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/skills/features.h"
#include "components/skills/proto/skill.pb.h"
#include "components/skills/public/skill.h"
#include "components/skills/public/skills_prefs.h"
#include "components/skills/public/skills_service.h"
#include "components/sync/engine/data_type_activation_response.h"
#include "components/sync/model/data_type_activation_request.h"
#include "components/sync/model/data_type_controller_delegate.h"
#include "components/sync/model/data_type_local_change_processor.h"
#include "components/sync/protocol/skill_specifics.pb.h"
#include "components/sync/test/data_type_store_test_util.h"
#include "components/sync/test/mock_data_type_worker.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "net/http/http_status_code.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace skills {
namespace {

using ::testing::_;
using ::testing::AllOf;
using ::testing::AtLeast;
using ::testing::ElementsAre;
using ::testing::Exactly;
using ::testing::IsEmpty;
using ::testing::NiceMock;
using ::testing::Pointee;

// This must match kSkillsDownloaderGstaticUrl in skills_downloader.cc
inline constexpr char kSkillsDownloaderGstaticUrl[] =
    "https://www.gstatic.com/chrome/skills/first_party_skills_binary";
inline constexpr char kDefaultSkillIcon[] = "icon";
inline constexpr char kDefaultSkillPrompt[] = "prompt";
inline constexpr char kDefaultSourceSkillId[] = "source_skill_id";
inline constexpr char kEnterpriseSkillId[] = "enterprise_skill_id";
inline constexpr char kEnterpriseSkillName[] = "Enterprise Skill";
inline constexpr char kRemixName[] = "remix_name";
inline constexpr char kRemixIcon[] = "remix_icon";
inline constexpr char kRemixPrompt[] = "remix_prompt";

class MockSkillsServiceImpl : public SkillsServiceImpl {
 public:
  using SkillsServiceImpl::SkillsServiceImpl;

  MOCK_METHOD(void,
              Handle1pSkills,
              (std::unique_ptr<FirstPartySkillData> first_party_skill_data),
              (override));
};

class FakeSkillsProvider : public SkillsProvider {
 public:
  base::CallbackListSubscription RegisterSkillsChangedCallback(
      SkillsChangedCallback callback) override {
    return callbacks_.Add(std::move(callback));
  }
  const std::vector<std::unique_ptr<Skill>>& GetSkills() const override {
    return skills_;
  }
  void RefreshSkills() override { refresh_count_++; }

  void NotifySkillsChanged() { callbacks_.Notify(); }

  void AddSkill(std::unique_ptr<Skill> skill) {
    skills_.push_back(std::move(skill));
  }

  void ClearSkills() { skills_.clear(); }

  int refresh_count() const { return refresh_count_; }

 private:
  base::RepeatingCallbackList<void()> callbacks_;
  std::vector<std::unique_ptr<Skill>> skills_;
  int refresh_count_ = 0;
};

MATCHER_P4(HasSkill, name, icon, prompt, description, "") {
  return arg.name == name && arg.icon == icon && arg.prompt == prompt &&
         arg.description == description;
}

MATCHER_P5(HasSkillWithSource,
           source_skill_id,
           name,
           icon,
           prompt,
           description,
           "") {
  return arg.source_skill_id == source_skill_id && arg.name == name &&
         arg.icon == icon && arg.prompt == prompt &&
         arg.description == description;
}

MATCHER_P(HasCreationTime, creation_time, "") {
  return arg.creation_time == creation_time;
}

MATCHER_P(HasLastUpdateTime, last_update_time, "") {
  return arg.last_update_time == last_update_time;
}

class MockObserver : public SkillsService::Observer {
 public:
  MOCK_METHOD(void,
              OnSkillUpdated,
              (std::string_view skill_id,
               SkillsService::UpdateSource update_source,
               bool is_position_changed));
  MOCK_METHOD(void, OnLocalChangesCommitted, (), (override));
  MOCK_METHOD(void, OnStatusChanged, ());
  MOCK_METHOD(bool, Require1PSkillRefresh, (), (override));
  MOCK_METHOD(void, OnDiscoverySkillsUpdated, (const FirstPartySkillData*));
  MOCK_METHOD(void, OnProvidedSkillsChanged, (SkillsProvider*));
};

class SkillsServiceImplTest : public testing::Test {
 public:
  SkillsServiceImplTest()
      : local_store_(syncer::DataTypeStoreTestUtil::CreateInMemoryStoreForTest(
            syncer::SKILL)) {
    skills::prefs::RegisterProfilePrefs(pref_service_.registry());
  }

  // Initializes the service and connects to sync. Data is loaded from the
  // in-memory storage.
  void InitService() {
    InitServiceWithoutSync();

    // Connect to sync and wait for the service to be ready.
    ConnectSync();

    ASSERT_TRUE(WaitForServiceStatus(SkillsService::ServiceStatus::kReady));
  }

  // Waits for the service to be in the given status. Returns true if the
  // service is in the given status, false if the timeout is reached.
  bool WaitForServiceStatus(SkillsService::ServiceStatus status) {
    return base::test::RunUntil(
        [this, status]() { return service_->GetServiceStatus() == status; });
  }

  // Initializes the service without connecting to sync.
  void InitServiceWithoutSync() {
    CHECK(!service_) << "Service already initialized";

    service_ = std::make_unique<SkillsServiceImpl>(
        &pref_service_, &mock_optimization_guide_decider_,
        identity_test_env_.identity_manager(), version_info::Channel::UNKNOWN,
        syncer::DataTypeStoreTestUtil::FactoryForForwardingStore(
            local_store_.get()),
        test_url_loader_factory_.GetSafeWeakWrapper());
    observation_.Observe(service_.get());
    ASSERT_EQ(service_->GetServiceStatus(),
              SkillsService::ServiceStatus::kNotInitialized);

    // Wait for the service to be initialized, any status change is enough here.
    ASSERT_TRUE(base::test::RunUntil([this]() {
      return service_->GetServiceStatus() !=
             SkillsService::ServiceStatus::kNotInitialized;
    }));
  }

  void ResetService() {
    worker_.reset();
    observation_.Reset();
    service_.reset();
  }

  // Connects to sync and waits until the sync is activated and the initial
  // download is completed.
  void ConnectSync() {
    base::WeakPtr<syncer::DataTypeControllerDelegate> controller_delegate =
        service_->GetControllerDelegate();
    CHECK(controller_delegate);

    syncer::DataTypeActivationRequest request;
    request.error_handler = base::DoNothing();
    base::test::TestFuture<std::unique_ptr<syncer::DataTypeActivationResponse>>
        sync_starting_cb;
    controller_delegate->OnSyncStarting(request,
                                        sync_starting_cb.GetCallback());
    ASSERT_TRUE(sync_starting_cb.Wait());

    std::unique_ptr<syncer::DataTypeActivationResponse> response =
        sync_starting_cb.Take();
    ASSERT_TRUE(response);

    worker_ = syncer::MockDataTypeWorker::CreateWorkerAndConnectSync(
        std::move(response));

    // Simulate an empty update from the server for the initial sync. This is
    // no-op for the following updates.
    worker_->UpdateFromServer(/*updates=*/{});
  }

  ~SkillsServiceImplTest() override = default;

  SkillsServiceImpl& service() { return *service_; }

 protected:
  base::test::TaskEnvironment task_environment_;
  sync_preferences::TestingPrefServiceSyncable pref_service_;
  signin::IdentityTestEnvironment identity_test_env_;
  std::unique_ptr<syncer::DataTypeStore> local_store_;
  std::unique_ptr<SkillsServiceImpl> service_;
  std::unique_ptr<syncer::MockDataTypeWorker> worker_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  testing::NiceMock<MockObserver> mock_observer_;
  base::ScopedObservation<SkillsService, SkillsService::Observer> observation_{
      &mock_observer_};
  testing::NiceMock<optimization_guide::MockOptimizationGuideDecider>
      mock_optimization_guide_decider_;
  base::test::ScopedFeatureList scoped_feature_list_;
};

TEST_F(SkillsServiceImplTest,
       DoesNotRegisterSkillsOptimizationTypeWhenFeatureDisabled) {
  scoped_feature_list_.InitAndDisableFeature(features::kSkillsEnabled);

  EXPECT_CALL(mock_optimization_guide_decider_, RegisterOptimizationTypes)
      .Times(0);

  InitService();
}

TEST_F(SkillsServiceImplTest,
       RegistersSkillsOptimizationTypeWhenFeatureEnabled) {
  scoped_feature_list_.InitAndEnableFeature(features::kSkillsEnabled);

  EXPECT_CALL(
      mock_optimization_guide_decider_,
      RegisterOptimizationTypes(ElementsAre(optimization_guide::proto::SKILLS)))
      .Times(Exactly(1));

  InitService();
}

TEST_F(SkillsServiceImplTest,
       DoesNotRegisterSkillsOptimizationTypeWhenPrefDisabled) {
  scoped_feature_list_.InitAndEnableFeature(features::kSkillsEnabled);
  pref_service_.SetBoolean(skills::prefs::kChromeSkillsEnabled, false);

  EXPECT_CALL(mock_optimization_guide_decider_, RegisterOptimizationTypes)
      .Times(0);

  InitService();
}

TEST_F(SkillsServiceImplTest, RegistersSkillsOptimizationTypeOnPrefToggle) {
  scoped_feature_list_.InitAndEnableFeature(features::kSkillsEnabled);
  pref_service_.SetBoolean(skills::prefs::kChromeSkillsEnabled, false);

  // No registration during InitService.
  EXPECT_CALL(mock_optimization_guide_decider_, RegisterOptimizationTypes)
      .Times(0);
  InitService();

  // Expect registration when pref is toggled ON.
  EXPECT_CALL(
      mock_optimization_guide_decider_,
      RegisterOptimizationTypes(ElementsAre(optimization_guide::proto::SKILLS)))
      .Times(Exactly(1));

  pref_service_.SetBoolean(skills::prefs::kChromeSkillsEnabled, true);
}

TEST_F(SkillsServiceImplTest, LoadInitialSkills) {
  InitService();

  // Add some local skills which will be loaded after browser restart.
  service().AddSkill("source_skill_id", "name1", "icon1", "prompt1");
  service().AddSkill(/*source_skill_id=*/"", "name2", "icon2", "prompt2");
  ASSERT_THAT(
      service().GetSkills(),
      ElementsAre(
          Pointee(HasSkill("name2", "icon2", "prompt2", /*description=*/"")),
          Pointee(HasSkillWithSource("source_skill_id", "name1", "icon1",
                                     "prompt1", /*description=*/""))));

  // Simulate browser restart, it calls LoadInitialSkills() to load skills from
  // the disk implicitly.
  ResetService();
  InitService();

  EXPECT_THAT(
      service().GetSkills(),
      ElementsAre(
          Pointee(HasSkill("name2", "icon2", "prompt2", /*description=*/"")),
          Pointee(HasSkill("name1", "icon1", "prompt1", /*description=*/""))));
}

TEST_F(SkillsServiceImplTest, NotifyOnServiceStatusChange) {
  EXPECT_CALL(mock_observer_, OnStatusChanged).Times(AtLeast(1));
  InitServiceWithoutSync();
  testing::Mock::VerifyAndClearExpectations(&mock_observer_);

  EXPECT_EQ(service().GetServiceStatus(),
            SkillsService::ServiceStatus::kInitializedWaitingForSyncReady);

  EXPECT_CALL(mock_observer_, OnStatusChanged);
  ConnectSync();
  EXPECT_TRUE(WaitForServiceStatus(SkillsService::ServiceStatus::kReady));
  testing::Mock::VerifyAndClearExpectations(&mock_observer_);

  // The service should be ready on browser restart even when sync is not
  // connected yet.
  ResetService();

  EXPECT_CALL(mock_observer_, OnStatusChanged).Times(testing::AtLeast(1));
  InitServiceWithoutSync();
  EXPECT_TRUE(WaitForServiceStatus(SkillsService::ServiceStatus::kReady));
}

TEST_F(SkillsServiceImplTest, GetSkillById) {
  InitService();

  service().AddOrUpdateSkillFromSync("id", /*source_skill_id=*/"", "name",
                                     "icon", "prompt", "description",
                                     /*creation_time=*/base::Time::Now(),
                                     /*last_update_time=*/base::Time::Now(),
                                     sync_pb::SKILL_SOURCE_USER_CREATED);

  const Skill* skill = service().GetSkillById("id");
  ASSERT_NE(nullptr, skill);
  EXPECT_EQ("name", skill->name);

  const Skill* null_skill = service().GetSkillById("non_existent_id");
  EXPECT_EQ(nullptr, null_skill);
}

TEST_F(SkillsServiceImplTest, GetSkillById_FirstPartySkill) {
  InitService();

  skills::proto::Skill proto_skill;
  proto_skill.set_id("1p_skill_id");
  proto_skill.set_name("1P Skill Name");
  proto_skill.set_icon("1P Skill Icon");
  proto_skill.set_prompt("1P Skill Prompt");
  proto_skill.set_description("1P Skill Description");

  auto first_party_skill_data = std::make_unique<FirstPartySkillData>();
  first_party_skill_data->skills_list.push_back(proto_skill);

  service().Handle1pSkills(std::move(first_party_skill_data));

  const Skill* skill = service().GetSkillById("1p_skill_id");
  ASSERT_NE(nullptr, skill);
  EXPECT_EQ("1P Skill Name", skill->name);
  EXPECT_EQ("1P Skill Icon", skill->icon);
  EXPECT_EQ("1P Skill Prompt", skill->prompt);
  EXPECT_EQ("1P Skill Description", skill->description);
  EXPECT_EQ(sync_pb::SkillSource::SKILL_SOURCE_FIRST_PARTY, skill->source);
}

TEST_F(SkillsServiceImplTest, AddSkill) {
  base::HistogramTester histogram_tester;
  InitService();

  const Skill* added_skill = service().AddSkill(
      /*source_skill_id=*/"source_skill_id", "name", "icon", "prompt");

  ASSERT_NE(nullptr, added_skill);
  EXPECT_EQ("name", added_skill->name);
  EXPECT_EQ("icon", added_skill->icon);
  EXPECT_EQ("prompt", added_skill->prompt);
  EXPECT_EQ("source_skill_id", added_skill->source_skill_id);
  EXPECT_EQ(sync_pb::SkillSource::SKILL_SOURCE_DERIVED_FROM_FIRST_PARTY,
            added_skill->source);
  EXPECT_EQ(1u, service().GetSkills().size());
  EXPECT_FALSE(added_skill->id.empty());
  EXPECT_TRUE(base::Uuid::ParseLowercase(added_skill->id).is_valid());
  EXPECT_FALSE(added_skill->creation_time.is_null());
  EXPECT_EQ(added_skill->creation_time, added_skill->last_update_time);
  histogram_tester.ExpectUniqueSample(
      "Skills.Save.DerivedSource",
      sync_pb::SkillSource::SKILL_SOURCE_DERIVED_FROM_FIRST_PARTY,
      /*expected_bucket_count=*/1);
}

// Verifies that saving/adding an enterprise skill creates a new user skill
// with `SKILL_SOURCE_DERIVED_FROM_ENTERPRISE` source.
TEST_F(SkillsServiceImplTest, AddSkill_DerivedFromEnterprise) {
  base::HistogramTester histogram_tester;
  InitService();

  auto provider = std::make_unique<FakeSkillsProvider>();
  auto* provider_ptr = provider.get();
  service().AddProvider(std::move(provider));

  auto skill =
      std::make_unique<Skill>(kDefaultSourceSkillId, kEnterpriseSkillName,
                              kDefaultSkillIcon, kDefaultSkillPrompt);
  skill->source = sync_pb::SkillSource::SKILL_SOURCE_ENTERPRISE;
  provider_ptr->AddSkill(std::move(skill));
  provider_ptr->NotifySkillsChanged();

  const Skill* added_skill = service().AddSkill(
      /*source_skill_id=*/kDefaultSourceSkillId, kRemixName, kRemixIcon,
      kRemixPrompt);

  ASSERT_NE(nullptr, added_skill);
  EXPECT_EQ(kRemixName, added_skill->name);
  EXPECT_EQ(kRemixIcon, added_skill->icon);
  EXPECT_EQ(kRemixPrompt, added_skill->prompt);
  EXPECT_EQ(kDefaultSourceSkillId, added_skill->source_skill_id);
  EXPECT_EQ(sync_pb::SkillSource::SKILL_SOURCE_DERIVED_FROM_ENTERPRISE,
            added_skill->source);
  EXPECT_EQ(1u, service().GetSkills().size());
  EXPECT_EQ(1u, service().GetProvidedSkills().size());
  histogram_tester.ExpectUniqueSample(
      "Skills.Save.DerivedSource",
      sync_pb::SkillSource::SKILL_SOURCE_DERIVED_FROM_ENTERPRISE,
      /*expected_bucket_count=*/1);
}

// Verifies that saving/adding an already enterprise-derived skill preserves
// `SKILL_SOURCE_DERIVED_FROM_ENTERPRISE`.
TEST_F(SkillsServiceImplTest, AddSkill_DerivedFromDerivedEnterprise) {
  InitService();

  auto provider = std::make_unique<FakeSkillsProvider>();
  auto* provider_ptr = provider.get();
  service().AddProvider(std::move(provider));

  auto skill =
      std::make_unique<Skill>(kDefaultSourceSkillId, kEnterpriseSkillName,
                              kDefaultSkillIcon, kDefaultSkillPrompt);
  skill->source = sync_pb::SkillSource::SKILL_SOURCE_ENTERPRISE;
  provider_ptr->AddSkill(std::move(skill));
  provider_ptr->NotifySkillsChanged();

  const Skill* remix1 = service().AddSkill(
      /*source_skill_id=*/kDefaultSourceSkillId, kRemixName, kRemixIcon,
      kRemixPrompt);
  ASSERT_NE(nullptr, remix1);
  EXPECT_EQ(sync_pb::SkillSource::SKILL_SOURCE_DERIVED_FROM_ENTERPRISE,
            remix1->source);

  // Now copy/remix the derived skill (`remix1->id` as the source skill ID).
  const Skill* remix2 = service().AddSkill(
      /*source_skill_id=*/remix1->id, "Remix 2", "icon 2", "prompt 2");
  ASSERT_NE(nullptr, remix2);
  EXPECT_EQ(remix1->id, remix2->source_skill_id);
  EXPECT_EQ(sync_pb::SkillSource::SKILL_SOURCE_DERIVED_FROM_ENTERPRISE,
            remix2->source);
}

TEST_F(SkillsServiceImplTest, UpdateSkill) {
  InitService();

  const Skill* skill = service().AddSkill(/*source_skill_id=*/"source_id",
                                          "name", "icon", "prompt");
  ASSERT_NE(nullptr, skill);

  const base::Time initial_update_time = skill->last_update_time;

  const Skill* updated_skill =
      service().UpdateSkill(skill->id, "updated_name", "icon", "prompt");

  ASSERT_NE(nullptr, updated_skill);
  EXPECT_EQ("updated_name", updated_skill->name);
  EXPECT_EQ(1u, service().GetSkills().size());
  EXPECT_EQ(skill->id, updated_skill->id);
  EXPECT_GT(updated_skill->last_update_time, initial_update_time);
}

TEST_F(SkillsServiceImplTest, DeleteSkill) {
  InitService();

  const Skill* skill =
      service().AddSkill(/*source_skill_id=*/"", "name", "icon", "prompt");
  std::string skill_id(skill->id);
  ASSERT_NE(nullptr, skill);
  ASSERT_NE(nullptr, service().GetSkillById(skill_id));

  EXPECT_CALL(mock_observer_,
              OnSkillUpdated(skill_id, SkillsService::UpdateSource::kLocal,
                             /*is_position_changed=*/false));
  service().DeleteSkill(skill_id, SkillsService::UpdateSource::kLocal);
  EXPECT_EQ(nullptr, service().GetSkillById(skill_id));
}

TEST_F(SkillsServiceImplTest, DeleteSkillFromSync) {
  InitService();

  const Skill* skill =
      service().AddSkill(/*source_skill_id=*/"", "name", "icon", "prompt");
  ASSERT_NE(nullptr, skill);

  std::string skill_id(skill->id);
  ASSERT_NE(nullptr, service().GetSkillById(skill_id));

  EXPECT_CALL(mock_observer_,
              OnSkillUpdated(skill_id, SkillsService::UpdateSource::kSync,
                             /*is_position_changed=*/false));
  service().DeleteSkill(skill_id, SkillsService::UpdateSource::kSync);
  EXPECT_EQ(nullptr, service().GetSkillById(skill_id));
}

TEST_F(SkillsServiceImplTest, DeleteSkillsModifiedBetween) {
  InitService();

  const base::Time now = base::Time::Now();
  const base::Time delete_begin = now - base::Days(1);
  const base::Time delete_end = now - base::Minutes(1);

  auto add_skill = [this](const std::string& id, base::Time last_update_time) {
    ASSERT_NE(nullptr,
              service().AddOrUpdateSkillFromSync(
                  id, /*source_skill_id=*/"", "name", "icon", "prompt",
                  "description", /*creation_time=*/last_update_time,
                  last_update_time, sync_pb::SKILL_SOURCE_USER_CREATED));
  };
  add_skill("before_begin", delete_begin - base::Seconds(1));
  add_skill("at_begin", delete_begin);
  add_skill("in_range", now - base::Hours(1));
  add_skill("at_end", delete_end);
  add_skill("after_end", now);
  ASSERT_EQ(5u, service().GetSkills().size());

  EXPECT_CALL(mock_observer_,
              OnSkillUpdated("at_begin", SkillsService::UpdateSource::kLocal,
                             /*is_position_changed=*/false));
  EXPECT_CALL(mock_observer_,
              OnSkillUpdated("in_range", SkillsService::UpdateSource::kLocal,
                             /*is_position_changed=*/false));
  service().DeleteSkillsModifiedBetween(delete_begin, delete_end);

  EXPECT_EQ(nullptr, service().GetSkillById("at_begin"));
  EXPECT_EQ(nullptr, service().GetSkillById("in_range"));
  EXPECT_NE(nullptr, service().GetSkillById("before_begin"));
  EXPECT_NE(nullptr, service().GetSkillById("at_end"));
  EXPECT_NE(nullptr, service().GetSkillById("after_end"));
  EXPECT_EQ(3u, service().GetSkills().size());
}

TEST_F(SkillsServiceImplTest, DeleteSkillsModifiedBetween_AllTime) {
  InitService();

  service().AddSkill(/*source_skill_id=*/"", "name1", "icon1", "prompt1");
  service().AddSkill(/*source_skill_id=*/"", "name2", "icon2", "prompt2");
  ASSERT_EQ(2u, service().GetSkills().size());

  EXPECT_CALL(mock_observer_,
              OnSkillUpdated(_, SkillsService::UpdateSource::kLocal,
                             /*is_position_changed=*/false))
      .Times(2);
  service().DeleteSkillsModifiedBetween(base::Time(), base::Time::Max());

  EXPECT_THAT(service().GetSkills(), IsEmpty());
}

TEST_F(SkillsServiceImplTest, DeleteSkillsModifiedBetween_NoMatchingSkills) {
  InitService();

  const Skill* skill =
      service().AddSkill(/*source_skill_id=*/"", "name", "icon", "prompt");
  ASSERT_NE(nullptr, skill);
  const std::string skill_id = skill->id;
  const base::Time skill_update_time = skill->last_update_time;

  EXPECT_CALL(mock_observer_, OnSkillUpdated).Times(0);
  service().DeleteSkillsModifiedBetween(skill_update_time + base::Seconds(1),
                                        base::Time::Max());
  service().DeleteSkillsModifiedBetween(base::Time(), skill_update_time);

  EXPECT_NE(nullptr, service().GetSkillById(skill_id));
}

// Verifies that first-party and provided skills are not deleted since they are
// not user data.
TEST_F(SkillsServiceImplTest,
       DeleteSkillsModifiedBetween_DoesNotDeleteFirstPartyOrProvidedSkills) {
  InitService();

  skills::proto::Skill proto_skill;
  proto_skill.set_id("1p_skill_id");
  proto_skill.set_name("1P Skill Name");
  auto first_party_skill_data = std::make_unique<FirstPartySkillData>();
  first_party_skill_data->skills_list.push_back(proto_skill);
  service().Handle1pSkills(std::move(first_party_skill_data));

  auto provider = std::make_unique<FakeSkillsProvider>();
  FakeSkillsProvider* provider_ptr = provider.get();
  service().AddProvider(std::move(provider));
  auto enterprise_skill =
      std::make_unique<Skill>(kEnterpriseSkillId, kEnterpriseSkillName,
                              kDefaultSkillIcon, kDefaultSkillPrompt);
  enterprise_skill->source = sync_pb::SkillSource::SKILL_SOURCE_ENTERPRISE;
  provider_ptr->AddSkill(std::move(enterprise_skill));
  provider_ptr->NotifySkillsChanged();

  service().AddSkill(/*source_skill_id=*/"", "name", "icon", "prompt");
  ASSERT_EQ(1u, service().GetSkills().size());

  service().DeleteSkillsModifiedBetween(base::Time(), base::Time::Max());

  EXPECT_THAT(service().GetSkills(), IsEmpty());
  EXPECT_NE(nullptr, service().GetSkillById("1p_skill_id"));
  EXPECT_NE(nullptr, service().GetSkillById(kEnterpriseSkillId));
  EXPECT_EQ(1u, service().GetProvidedSkills().size());
}

TEST_F(
    SkillsServiceImplTest,
    DeleteSkillsModifiedBetween_NotifiesLocalChangesCommittedAfterSyncCommit) {
  InitService();

  // Add a skill and commit it to the mock sync server.
  const Skill* skill =
      service().AddSkill(/*source_skill_id=*/"", "name", "icon", "prompt");
  ASSERT_NE(nullptr, skill);
  ASSERT_EQ(1u, worker_->GetNumPendingCommits());
  EXPECT_CALL(mock_observer_, OnLocalChangesCommitted).Times(1);
  worker_->AckOnePendingCommit();
  testing::Mock::VerifyAndClearExpectations(&mock_observer_);

  // Delete the skill locally via `DeleteSkillsModifiedBetween()`.
  // `OnLocalChangesCommitted()` must not fire until the deletion is committed.
  EXPECT_CALL(mock_observer_, OnLocalChangesCommitted).Times(0);
  service().DeleteSkillsModifiedBetween(base::Time(), base::Time::Max());
  ASSERT_THAT(service().GetSkills(), IsEmpty());

  // A failed commit triggers `OnCommitCompleted()` with empty committed
  // responses; the deletion is still unsynced so `OnLocalChangesCommitted()`
  // must not fire.
  ASSERT_EQ(1u, worker_->GetNumPendingCommits());
  worker_->FailOneCommit();
  testing::Mock::VerifyAndClearExpectations(&mock_observer_);

  // Retrying and confirming the deletion commit should trigger
  // `OnLocalChangesCommitted()` once.
  worker_->NudgeForCommit();
  ASSERT_EQ(1u, worker_->GetNumPendingCommits());
  EXPECT_CALL(mock_observer_, OnLocalChangesCommitted).Times(1);
  worker_->AckOnePendingCommit();
}

TEST_F(SkillsServiceImplTest, Observer) {
  EXPECT_CALL(mock_observer_, OnStatusChanged).Times(AtLeast(1));
  InitService();

  EXPECT_CALL(mock_observer_,
              OnSkillUpdated(_, SkillsService::UpdateSource::kLocal,
                             /*is_position_changed=*/true));
  const Skill* skill =
      service().AddSkill(/*source_skill_id=*/"", "name", "icon", "prompt");

  EXPECT_CALL(mock_observer_,
              OnSkillUpdated(skill->id, SkillsService::UpdateSource::kLocal,
                             /*is_position_changed=*/false));
  service().UpdateSkill(skill->id, "updated_name", "icon", "prompt");

  EXPECT_CALL(mock_observer_,
              OnSkillUpdated(skill->id, SkillsService::UpdateSource::kLocal,
                             /*is_position_changed=*/false));
  service().DeleteSkill(skill->id, SkillsService::UpdateSource::kLocal);
}

TEST_F(SkillsServiceImplTest, ObserverNoNotificationForNoOps) {
  EXPECT_CALL(mock_observer_, OnStatusChanged).Times(AtLeast(1));
  InitService();
  testing::Mock::VerifyAndClearExpectations(&mock_observer_);

  // `UpdateSkill` and `DeleteSkill` on a non-existent skill should not
  // trigger notification.
  const std::string non_existent_skill_id = "non_existent_skill_id";
  EXPECT_CALL(mock_observer_, OnSkillUpdated).Times(0);
  service().UpdateSkill(non_existent_skill_id, "name", "icon", "prompt");
  service().DeleteSkill(non_existent_skill_id,
                        SkillsService::UpdateSource::kLocal);
  testing::Mock::VerifyAndClearExpectations(&mock_observer_);

  // `UpdateSkill` with the same values should not trigger notification.
  EXPECT_CALL(mock_observer_, OnSkillUpdated).Times(1);
  const Skill* skill =
      service().AddSkill(/*source_skill_id=*/"", "name", "icon", "prompt");
  std::string skill_id = skill->id;
  testing::Mock::VerifyAndClearExpectations(&mock_observer_);

  EXPECT_CALL(mock_observer_, OnSkillUpdated).Times(0);
  service().UpdateSkill(skill_id, "name", "icon", "prompt");
}

TEST_F(SkillsServiceImplTest, UpdateExistingSkillFromSync) {
  InitService();

  // Add an initial skill.
  const Skill* skill =
      service().AddSkill(/*source_skill_id=*/"", "name", "icon", "prompt");
  const base::Time initial_creation_time = skill->creation_time;

  const base::Time new_update_time = skill->last_update_time + base::Hours(1);
  EXPECT_CALL(mock_observer_,
              OnSkillUpdated(skill->id, SkillsService::UpdateSource::kSync,
                             /*is_position_changed=*/false));
  const Skill* updated_skill = service().AddOrUpdateSkillFromSync(
      skill->id, /*source_skill_id=*/"", "sync name", "sync icon",
      "sync prompt", "sync description", initial_creation_time,
      /*last_update_time=*/new_update_time, sync_pb::SKILL_SOURCE_USER_CREATED);

  // Only the last update time should be updated.
  ASSERT_EQ(skill, updated_skill);
  EXPECT_THAT(
      service().GetSkills(),
      ElementsAre(Pointee(AllOf(
          HasSkill("sync name", "sync icon", "sync prompt", "sync description"),
          HasCreationTime(initial_creation_time),
          HasLastUpdateTime(new_update_time)))));
}

TEST_F(SkillsServiceImplTest, AddSkillFromSync) {
  const base::Time creation_time = base::Time::Now() - base::Days(1);
  const base::Time update_time = creation_time + base::Hours(1);

  InitService();

  EXPECT_CALL(mock_observer_,
              OnSkillUpdated(_, SkillsService::UpdateSource::kSync,
                             /*is_position_changed=*/true));

  const Skill* skill = service().AddOrUpdateSkillFromSync(
      "id", "source_skill_id", "name", "icon", "prompt", "description",
      creation_time, update_time, sync_pb::SKILL_SOURCE_USER_CREATED);
  ASSERT_NE(nullptr, skill);

  EXPECT_THAT(
      service().GetSkills(),
      ElementsAre(Pointee(AllOf(
          HasSkillWithSource("source_skill_id", "name", "icon", "prompt",
                             "description"),
          HasCreationTime(creation_time), HasLastUpdateTime(update_time)))));
}

TEST_F(SkillsServiceImplTest,
       AddOrUpdateSkillFromSync_DoesNotOverwriteFirstPartySkillOnCollision) {
  InitService();

  // Populate a first-party skill.
  skills::proto::Skill proto_skill;
  proto_skill.set_id("1p_skill_id");
  proto_skill.set_name("1P Name");
  proto_skill.set_icon("1P Icon");
  proto_skill.set_prompt("1P Prompt");
  proto_skill.set_description("1P Description");

  auto first_party_skill_data = std::make_unique<FirstPartySkillData>();
  first_party_skill_data->skills_list.push_back(proto_skill);
  service().Handle1pSkills(std::move(first_party_skill_data));

  // Add from sync with a colliding 1P skill ID.
  const Skill* sync_skill = service().AddOrUpdateSkillFromSync(
      "1p_skill_id", /*source_skill_id=*/"", "User Name", "User Icon",
      "User Prompt", "User Description", base::Time::Now(), base::Time::Now(),
      sync_pb::SKILL_SOURCE_USER_CREATED);
  ASSERT_NE(nullptr, sync_skill);
  EXPECT_EQ("User Name", sync_skill->name);
  EXPECT_EQ(sync_pb::SkillSource::SKILL_SOURCE_USER_CREATED,
            sync_skill->source);
  EXPECT_THAT(
      service().GetSkills(),
      ElementsAre(Pointee(HasSkill("User Name", "User Icon", "User Prompt",
                                   "User Description"))));

  // The 1P skill must remain untouched and preferred by GetSkillById.
  const Skill* skill = service().GetSkillById("1p_skill_id");
  ASSERT_NE(nullptr, skill);
  EXPECT_EQ("1P Name", skill->name);
  EXPECT_EQ("1P Prompt", skill->prompt);
  EXPECT_EQ(sync_pb::SkillSource::SKILL_SOURCE_FIRST_PARTY, skill->source);
}

TEST_F(SkillsServiceImplTest, UpdateSkill_DoesNotMutateFirstPartySkill) {
  InitService();

  skills::proto::Skill proto_skill;
  proto_skill.set_id("1p_skill_id");
  proto_skill.set_name("1P Name");
  proto_skill.set_icon("1P Icon");
  proto_skill.set_prompt("1P Prompt");
  proto_skill.set_description("1P Description");

  auto first_party_skill_data = std::make_unique<FirstPartySkillData>();
  first_party_skill_data->skills_list.push_back(proto_skill);
  service().Handle1pSkills(std::move(first_party_skill_data));

  EXPECT_CALL(mock_observer_, OnSkillUpdated).Times(0);

  const Skill* updated_skill =
      service().UpdateSkill("1p_skill_id", "New Name", "New Icon", "New Prompt");
  EXPECT_EQ(nullptr, updated_skill);

  const Skill* skill = service().GetSkillById("1p_skill_id");
  ASSERT_NE(nullptr, skill);
  EXPECT_EQ("1P Name", skill->name);
  EXPECT_EQ("1P Prompt", skill->prompt);
  EXPECT_EQ(sync_pb::SkillSource::SKILL_SOURCE_FIRST_PARTY, skill->source);
}

TEST_F(SkillsServiceImplTest, FetchDiscoverySkills_Success) {
  scoped_feature_list_.InitAndEnableFeature(features::kSkillsEnabled);
  skills::proto::SkillsList skills_list;
  skills_list.add_skills()->set_name("/test-skill-only-name");
  test_url_loader_factory_.AddResponse(kSkillsDownloaderGstaticUrl,
                                       skills_list.SerializeAsString());
  MockSkillsServiceImpl mock_service(
      &pref_service_, &mock_optimization_guide_decider_,
      identity_test_env_.identity_manager(), version_info::Channel::UNKNOWN,
      syncer::DataTypeStoreTestUtil::FactoryForInMemoryStoreForTest(),
      test_url_loader_factory_.GetSafeWeakWrapper());

  base::RunLoop run_loop;
  EXPECT_CALL(mock_service, Handle1pSkills(_))
      .WillOnce(
          [&](std::unique_ptr<FirstPartySkillData> first_party_skill_data) {
            EXPECT_EQ(1u, first_party_skill_data->skills_list.size());
            run_loop.Quit();
          });

  mock_service.FetchDiscoverySkills();

  run_loop.Run();
}

TEST_F(SkillsServiceImplTest, FetchDiscoverySkills_Failure) {
  scoped_feature_list_.InitAndEnableFeature(features::kSkillsEnabled);
  test_url_loader_factory_.AddResponse(kSkillsDownloaderGstaticUrl, "",
                                       net::HTTP_NOT_FOUND);
  MockSkillsServiceImpl mock_service(
      &pref_service_, &mock_optimization_guide_decider_,
      identity_test_env_.identity_manager(), version_info::Channel::UNKNOWN,
      syncer::DataTypeStoreTestUtil::FactoryForInMemoryStoreForTest(),
      test_url_loader_factory_.GetSafeWeakWrapper());

  base::RunLoop run_loop;
  EXPECT_CALL(mock_service, Handle1pSkills(testing::IsNull()))
      .WillOnce(
          [&](std::unique_ptr<FirstPartySkillData> first_party_skill_data) {
            EXPECT_FALSE(first_party_skill_data);
            run_loop.Quit();
          });

  mock_service.FetchDiscoverySkills();

  run_loop.Run();
}

#if !BUILDFLAG(IS_ANDROID)
TEST_F(SkillsServiceImplTest, FetchDiscoverySkills_FromService_Success) {
  scoped_feature_list_.InitWithFeatures(
      {features::kSkillsEnabled, features::kSkillsServiceApi}, {});
  identity_test_env_.MakePrimaryAccountAvailable("test@gmail.com",
                                                 signin::ConsentLevel::kSignin);

  test_url_loader_factory_.AddResponse(
      features::kSkillsServiceApiUrl.Get(),
      R"({"skills": [{"name": "Service Skill"}]})");

  MockSkillsServiceImpl mock_service(
      &pref_service_, &mock_optimization_guide_decider_,
      identity_test_env_.identity_manager(), version_info::Channel::UNKNOWN,
      syncer::DataTypeStoreTestUtil::FactoryForInMemoryStoreForTest(),
      test_url_loader_factory_.GetSafeWeakWrapper());

  base::RunLoop run_loop;
  EXPECT_CALL(mock_service, Handle1pSkills(_))
      .WillOnce(
          [&](std::unique_ptr<FirstPartySkillData> first_party_skill_data) {
            ASSERT_TRUE(first_party_skill_data);
            ASSERT_EQ(1u, first_party_skill_data->skills_list.size());
            EXPECT_EQ("Service Skill",
                      first_party_skill_data->skills_list[0].name());
            run_loop.Quit();
          });

  mock_service.FetchDiscoverySkills();
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "token", base::Time::Max());

  run_loop.Run();
}

TEST_F(SkillsServiceImplTest, FetchDiscoverySkills_FromService_Fallback) {
  scoped_feature_list_.InitWithFeatures(
      {features::kSkillsEnabled, features::kSkillsServiceApi}, {});
  identity_test_env_.MakePrimaryAccountAvailable("test@gmail.com",
                                                 signin::ConsentLevel::kSignin);

  // Service API fails.
  test_url_loader_factory_.AddResponse(features::kSkillsServiceApiUrl.Get(), "",
                                       net::HTTP_INTERNAL_SERVER_ERROR);

  // Gstatic succeeds.
  skills::proto::SkillsList gstatic_list;
  gstatic_list.add_skills()->set_name("Gstatic Skill");
  test_url_loader_factory_.AddResponse(kSkillsDownloaderGstaticUrl,
                                       gstatic_list.SerializeAsString());

  MockSkillsServiceImpl mock_service(
      &pref_service_, &mock_optimization_guide_decider_,
      identity_test_env_.identity_manager(), version_info::Channel::UNKNOWN,
      syncer::DataTypeStoreTestUtil::FactoryForInMemoryStoreForTest(),
      test_url_loader_factory_.GetSafeWeakWrapper());

  base::RunLoop run_loop;
  EXPECT_CALL(mock_service, Handle1pSkills(_))
      .WillOnce(
          [&](std::unique_ptr<FirstPartySkillData> first_party_skill_data) {
            ASSERT_TRUE(first_party_skill_data);
            ASSERT_EQ(1u, first_party_skill_data->skills_list.size());
            EXPECT_EQ("Gstatic Skill",
                      first_party_skill_data->skills_list[0].name());
            run_loop.Quit();
          });

  mock_service.FetchDiscoverySkills();
  identity_test_env_.WaitForAccessTokenRequestIfNecessaryAndRespondWithToken(
      "token", base::Time::Max());

  run_loop.Run();
}
#endif  // !BUILDFLAG(IS_ANDROID)

TEST_F(SkillsServiceImplTest, AddSkillSortsByLastUpdateTime) {
  InitService();
  service().AddSkill("source_id", "Name B", "icon", "prompt");
  service().AddSkill("source_id", "Name A", "icon", "prompt");
  service().AddSkill("source_id", "Name C", "icon", "prompt");

  EXPECT_THAT(service().GetSkills(),
              ElementsAre(Pointee(HasSkill("Name C", "icon", "prompt", "")),
                          Pointee(HasSkill("Name A", "icon", "prompt", "")),
                          Pointee(HasSkill("Name B", "icon", "prompt", ""))));
}

TEST_F(SkillsServiceImplTest, UpdateSkillSortsByLastUpdateTime) {
  InitService();
  const Skill* skill1 =
      service().AddSkill("source_id", "Name A", "icon", "prompt");
  service().AddSkill("source_id", "Name B", "icon", "prompt");
  service().AddSkill("source_id", "Name C", "icon", "prompt");

  // Update "A" to "D". New order should be D, C, B.
  service().UpdateSkill(skill1->id, "Name D", "icon", "prompt");

  EXPECT_THAT(service().GetSkills(),
              ElementsAre(Pointee(HasSkill("Name D", "icon", "prompt", "")),
                          Pointee(HasSkill("Name C", "icon", "prompt", "")),
                          Pointee(HasSkill("Name B", "icon", "prompt", ""))));
}

TEST_F(SkillsServiceImplTest, AddSkillFromSyncSortsByLastUpdateTime) {
  InitService();
  service().AddSkill("source_id", "Name B", "icon", "prompt");

  service().AddOrUpdateSkillFromSync(
      "id_A", "source_id", "Name A", "icon", "prompt", "desc",
      base::Time::Now(), base::Time::Now(), sync_pb::SKILL_SOURCE_USER_CREATED);

  EXPECT_THAT(service().GetSkills(),
              ElementsAre(Pointee(HasSkill("Name A", "icon", "prompt", "desc")),
                          Pointee(HasSkill("Name B", "icon", "prompt", ""))));
}

TEST_F(SkillsServiceImplTest, UpdateSkillFromSyncSortsByLastUpdateTime) {
  InitService();
  const Skill* skill1 =
      service().AddSkill("source_id", "Name A", "icon", "prompt");
  service().AddSkill("source_id", "Name B", "icon", "prompt");

  // Update "A" to "C" via Sync. Order should become C, B.
  service().AddOrUpdateSkillFromSync(skill1->id, "source_id", "Name C", "icon",
                                     "prompt", "desc", base::Time::Now(),
                                     base::Time::Now() + base::Seconds(1),
                                     sync_pb::SKILL_SOURCE_USER_CREATED);

  EXPECT_THAT(service().GetSkills(),
              ElementsAre(Pointee(HasSkill("Name C", "icon", "prompt", "desc")),
                          Pointee(HasSkill("Name B", "icon", "prompt", ""))));
}

TEST_F(SkillsServiceImplTest, Handle1pSkills_OnlyAcceptsHttpsImageUrls) {
  InitService();
  auto first_party_skill_data = std::make_unique<FirstPartySkillData>();
  const std::vector<std::pair<std::string, std::string>> kCases = {
      {"invalid_https_id", "https://example.com/image.png"},
      {"https_id", "https://gstatic.com/image.png"},
      {"data_id", "data:image/png;base64,iVBORw0KGgo="},
      {"empty_id", ""},
  };
  for (const auto& [id, image_url] : kCases) {
    skills::proto::Skill proto_skill;
    proto_skill.set_id(id);
    proto_skill.set_name("name");
    proto_skill.set_image_url(image_url);
    first_party_skill_data->skills_list.push_back(proto_skill);
  }

  service().Handle1pSkills(std::move(first_party_skill_data));

  const Skill* https_skill = service().GetSkillById("https_id");
  EXPECT_EQ(GURL("https://gstatic.com/image.png"), https_skill->image_url);

  for (const char* id : {"invalid_https_id", "data_id", "empty_id"}) {
    const Skill* skill = service().GetSkillById(id);
    EXPECT_TRUE(skill->image_url.is_empty());
  }
}

TEST_F(SkillsServiceImplTest, ProvidersAreRefreshedAndNotified) {
  InitService();

  auto provider1 = std::make_unique<FakeSkillsProvider>();
  auto* provider1_ptr = provider1.get();
  service().AddProvider(std::move(provider1));

  // The service shouldn't notify yet.
  EXPECT_CALL(mock_observer_, OnProvidedSkillsChanged).Times(0);
  testing::Mock::VerifyAndClearExpectations(&mock_observer_);

  // When a provider notifies skills changed, the service notifies its
  // observers.
  EXPECT_CALL(mock_observer_, OnProvidedSkillsChanged(provider1_ptr)).Times(1);
  provider1_ptr->NotifySkillsChanged();
  testing::Mock::VerifyAndClearExpectations(&mock_observer_);
}

// Verifies that enterprise skills supplied by a `SkillsProvider` are stored in
// the service's provided skills collection and erased when cleared by the
// provider, without mutating user skills.
TEST_F(SkillsServiceImplTest, OnProviderSkillsChanged_StoresProvidedSkills) {
  InitService();

  auto provider = std::make_unique<FakeSkillsProvider>();
  auto* provider_ptr = provider.get();
  service().AddProvider(std::move(provider));

  // Provider supplies a new enterprise skill
  auto skill = std::make_unique<Skill>(kEnterpriseSkillId, kEnterpriseSkillName,
                                       kDefaultSkillIcon, kDefaultSkillPrompt);
  skill->source = sync_pb::SkillSource::SKILL_SOURCE_ENTERPRISE;
  provider_ptr->AddSkill(std::move(skill));

  EXPECT_CALL(mock_observer_, OnProvidedSkillsChanged(provider_ptr)).Times(1);
  provider_ptr->NotifySkillsChanged();
  testing::Mock::VerifyAndClearExpectations(&mock_observer_);

  // The skill should now be accessible via GetSkillById and GetProvidedSkills
  const Skill* merged = service().GetSkillById(kEnterpriseSkillId);
  ASSERT_TRUE(merged);
  EXPECT_EQ(merged->name, kEnterpriseSkillName);
  EXPECT_EQ(merged->source, sync_pb::SkillSource::SKILL_SOURCE_ENTERPRISE);
  EXPECT_EQ(1u, service().GetProvidedSkills().size());
  EXPECT_EQ(0u, service().GetSkills().size());

  // Refreshing provider with empty skills should erase the enterprise skill
  provider_ptr->ClearSkills();
  provider_ptr->NotifySkillsChanged();
  EXPECT_FALSE(service().GetSkillById(kEnterpriseSkillId));
  EXPECT_EQ(0u, service().GetProvidedSkills().size());
}

}  // namespace
}  // namespace skills
