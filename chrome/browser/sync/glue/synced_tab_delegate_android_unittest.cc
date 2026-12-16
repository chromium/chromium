// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/sync/glue/synced_tab_delegate_android.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>

#include "base/android/jni_android.h"
#include "base/android/jni_bytebuffer.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/numerics/safe_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/token.h"
#include "base/uuid.h"
#include "chrome/browser/android/tab_android_data_provider.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/sync/glue/synced_window_delegates_getter_android.h"
#include "chrome/browser/tab_group_sync/tab_group_sync_service_factory.h"
#include "chrome/browser/ui/android/tab_model/tab_model.h"
#include "chrome/browser/ui/android/tab_model/tab_model_list.h"
#include "chrome/browser/ui/android/tab_model/tab_model_test_helper.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/saved_tab_groups/public/saved_tab_group.h"
#include "components/saved_tab_groups/public/saved_tab_group_tab.h"
#include "components/saved_tab_groups/public/types.h"
#include "components/saved_tab_groups/test_support/fake_tab_group_sync_service.h"
#include "components/sessions/core/session_id.h"
#include "components/sync/base/collaboration_id.h"
#include "components/sync/protocol/sync_enums.pb.h"
#include "components/sync_sessions/features.h"
#include "components/sync_sessions/mock_sync_sessions_client.h"
#include "components/sync_sessions/synced_window_delegate.h"
#include "components/tab_groups/tab_group_color.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

namespace {

using testing::_;

using testing::Mock;
using testing::Return;

class MockTabAndroidDataProvider : public TabAndroidDataProvider {
 public:
  MOCK_METHOD(SessionID, GetWindowId, (), (const override));
  MOCK_METHOD(int, GetAndroidId, (), (const override));
  MOCK_METHOD(Profile*, GetProfile, (), (const override));
  MOCK_METHOD(std::unique_ptr<WebContentsStateByteBuffer>,
              GetWebContentsByteBuffer,
              (),
              (const override));
};

class SessionIdTestTabModel : public TestTabModel {
 public:
  using TabModel::SetSessionId;
  using TestTabModel::TestTabModel;
};

class ScopedTabModel {
 public:
  ScopedTabModel(Profile* profile, SessionID session_id) : model_(profile) {
    model_.SetSessionId(session_id);
    TabModelList::AddTabModel(&model_);
  }

  ~ScopedTabModel() { TabModelList::RemoveTabModel(&model_); }

  SessionID session_id() const { return model_.GetSessionId(); }

 private:
  SessionIdTestTabModel model_;
};

const int kVersion = 2;

class SyncedTabDelegateAndroidTest : public testing::Test {
 protected:
  void SetUp() override {
    CHECK(profile_manager_.SetUp());
    profile_ = TestingProfile::Builder().Build();
    test_tab_model_ = std::make_unique<TestTabModel>(profile_.get());
    TabModelList::AddTabModel(test_tab_model_.get());

    Mock::VerifyAndClear(&mock_sync_sessions_client_);
    ON_CALL(mock_sync_sessions_client_, ShouldSyncURL(GURL(kInterestingUrl)))
        .WillByDefault(Return(true));
    ON_CALL(mock_sync_sessions_client_, ShouldSyncURL(GURL(kBoringUrl)))
        .WillByDefault(Return(false));
    ON_CALL(mock_tab_android_data_provider_, GetWindowId())
        .WillByDefault(Return(test_tab_model_->GetSessionId()));
    ON_CALL(mock_tab_android_data_provider_, GetProfile())
        .WillByDefault(Return(profile_.get()));
  }

  void TearDown() override {
    TabModelList::RemoveTabModel(test_tab_model_.get());
  }

  void MockBufferFromPickle(const base::Pickle& pickle) {
    JNIEnv* env = base::android::AttachCurrentThread();

    base::span<const uint8_t> bytes = pickle.AsBytes();
    auto jbuffer = jni_zero::ByteBufferAllocateDirect(
        env, base::checked_cast<int>(bytes.size()));
    ASSERT_TRUE(jbuffer);
    base::android::JavaByteBufferToMutableSpan(env, jbuffer).copy_from(bytes);

    std::unique_ptr<WebContentsStateByteBuffer> buffer =
        std::make_unique<WebContentsStateByteBuffer>(jbuffer, kVersion);
    EXPECT_CALL(mock_tab_android_data_provider_, GetWebContentsByteBuffer())
        .WillOnce(Return(std::move(buffer)));
  }

  struct CollidingProfileFixture {
    // Declared before `tab_model` so `~ScopedTabModel()` unregisters before
    // `profile` is destroyed.
    std::unique_ptr<TestingProfile> profile;
    std::unique_ptr<ScopedTabModel> tab_model;
  };

  tab_groups::FakeTabGroupSyncService* SetUpFakeTabGroupSyncService(
      Profile* profile) {
    return static_cast<tab_groups::FakeTabGroupSyncService*>(
        tab_groups::TabGroupSyncServiceFactory::GetInstance()
            ->SetTestingFactoryAndUse(
                profile,
                base::BindRepeating([](content::BrowserContext*)
                                        -> std::unique_ptr<KeyedService> {
                  return std::make_unique<
                      tab_groups::FakeTabGroupSyncService>();
                })));
  }

  CollidingProfileFixture SetUpCollidingProfileGroups(
      int android_tab_id,
      const base::Uuid& tab_guid,
      SessionID other_window_id) {
    tab_groups::FakeTabGroupSyncService* service =
        SetUpFakeTabGroupSyncService(profile_.get());
    service->AddGroup(MakeSavedTabGroup(tab_guid, android_tab_id,
                                        base::Token::CreateRandom()));
    auto other_profile = TestingProfile::Builder().Build();
    auto other_tab_model =
        std::make_unique<ScopedTabModel>(other_profile.get(), other_window_id);
    tab_groups::FakeTabGroupSyncService* other_service =
        SetUpFakeTabGroupSyncService(other_profile.get());
    other_service->AddGroup(MakeSavedTabGroup(base::Uuid::GenerateRandomV4(),
                                              android_tab_id,
                                              base::Token::CreateRandom()));
    ON_CALL(mock_tab_android_data_provider_, GetAndroidId())
        .WillByDefault(Return(android_tab_id));
    return {std::move(other_profile), std::move(other_tab_model)};
  }

  tab_groups::SavedTabGroup MakeSavedTabGroup(
      const base::Uuid& tab_guid,
      int android_tab_id,
      std::optional<tab_groups::LocalTabGroupID> local_group_id) {
    const base::Uuid group_guid = base::Uuid::GenerateRandomV4();
    tab_groups::SavedTabGroupTab tab(kInterestingUrl, kTitle, group_guid,
                                     /*position=*/0, tab_guid, android_tab_id);
    return tab_groups::SavedTabGroup(kTitle, tab_groups::TabGroupColorId::kBlue,
                                     {tab}, /*position=*/0, group_guid,
                                     local_group_id);
  }

  const url::Origin kInitiatorOrigin;
  const std::u16string kTitle = u"";
  const GURL kInterestingUrl = GURL("fake://interesting");
  const GURL kBoringUrl = GURL("fake://boring");
  const content::Referrer kReferrer =
      content::Referrer(GURL(""), network::mojom::ReferrerPolicy::kDefault);

  content::BrowserTaskEnvironment task_environment_;
  base::test::ScopedFeatureList feature_list_;
  TestingProfileManager profile_manager_ =
      TestingProfileManager(TestingBrowserProcess::GetGlobal());
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<TestTabModel> test_tab_model_;
  testing::NiceMock<sync_sessions::MockSyncSessionsClient>
      mock_sync_sessions_client_;
  testing::NiceMock<MockTabAndroidDataProvider> mock_tab_android_data_provider_;
  SyncedTabDelegateAndroid synced_tab_delegate_android_ =
      SyncedTabDelegateAndroid(&mock_tab_android_data_provider_);
};

TEST_F(SyncedTabDelegateAndroidTest, ReadPlaceholderNullBuffer) {
  EXPECT_CALL(mock_tab_android_data_provider_, GetWebContentsByteBuffer())
      .WillOnce(Return(nullptr));

  std::unique_ptr<sync_sessions::SyncedTabDelegate> placeholder =
      synced_tab_delegate_android_.ReadPlaceholderTabSnapshotIfItShouldSync(
          &mock_sync_sessions_client_);

  EXPECT_EQ(nullptr, placeholder.get());
}

TEST_F(SyncedTabDelegateAndroidTest, ReadPlaceholderBoring) {
  base::Pickle pickle = WebContentsState::CreateSingleNavigationStateAsPickle(
      &*profile_, kTitle, kBoringUrl, kReferrer, kInitiatorOrigin);
  MockBufferFromPickle(pickle);

  std::unique_ptr<sync_sessions::SyncedTabDelegate> placeholder =
      synced_tab_delegate_android_.ReadPlaceholderTabSnapshotIfItShouldSync(
          &mock_sync_sessions_client_);

  EXPECT_NE(nullptr, placeholder.get());
}

TEST_F(SyncedTabDelegateAndroidTest, ReadPlaceholderBoringWithOptimization) {
  feature_list_.InitAndEnableFeature(
      sync_sessions::kOptimizeAssociateWindowsAndroid);
  base::Pickle pickle = WebContentsState::CreateSingleNavigationStateAsPickle(
      &*profile_, kTitle, kBoringUrl, kReferrer, kInitiatorOrigin);
  MockBufferFromPickle(pickle);

  std::unique_ptr<sync_sessions::SyncedTabDelegate> placeholder =
      synced_tab_delegate_android_.ReadPlaceholderTabSnapshotIfItShouldSync(
          &mock_sync_sessions_client_);

  EXPECT_EQ(nullptr, placeholder.get());
}

TEST_F(SyncedTabDelegateAndroidTest,
       ReadPlaceholderInterestingWithOptimization) {
  feature_list_.InitAndEnableFeature(
      sync_sessions::kOptimizeAssociateWindowsAndroid);
  base::Pickle pickle = WebContentsState::CreateSingleNavigationStateAsPickle(
      &*profile_, kTitle, kInterestingUrl, kReferrer, kInitiatorOrigin);
  MockBufferFromPickle(pickle);

  std::unique_ptr<sync_sessions::SyncedTabDelegate> placeholder =
      synced_tab_delegate_android_.ReadPlaceholderTabSnapshotIfItShouldSync(
          &mock_sync_sessions_client_);

  EXPECT_NE(nullptr, placeholder.get());
}

TEST_F(SyncedTabDelegateAndroidTest,
       ReadPlaceholderReturnsNullptrWhenProfileIsNull) {
  TabModelList::RemoveTabModel(test_tab_model_.get());
  std::unique_ptr<TestingProfile> other_profile =
      TestingProfile::Builder().Build();
  ScopedTabModel other_unassociated_model(other_profile.get(),
                                          SessionID::InvalidValue());

  ON_CALL(mock_tab_android_data_provider_, GetProfile())
      .WillByDefault(Return(nullptr));
  ON_CALL(mock_tab_android_data_provider_, GetWindowId())
      .WillByDefault(Return(SessionID::InvalidValue()));
  EXPECT_CALL(mock_tab_android_data_provider_, GetWebContentsByteBuffer())
      .Times(0);

  EXPECT_EQ(
      nullptr,
      synced_tab_delegate_android_.ReadPlaceholderTabSnapshotIfItShouldSync(
          &mock_sync_sessions_client_));
}

TEST_F(SyncedTabDelegateAndroidTest,
       ReadPlaceholderUsesTabProfileWithoutMatchingTabModel) {
  constexpr int kAndroidTabId = 42;
  const base::Uuid tab_guid = base::Uuid::GenerateRandomV4();
  TabModelList::RemoveTabModel(test_tab_model_.get());
  CollidingProfileFixture other = SetUpCollidingProfileGroups(
      kAndroidTabId, tab_guid, SessionID::InvalidValue());

  ON_CALL(mock_tab_android_data_provider_, GetWindowId())
      .WillByDefault(Return(SessionID::InvalidValue()));

  base::Pickle pickle = WebContentsState::CreateSingleNavigationStateAsPickle(
      profile_.get(), kTitle, kInterestingUrl, kReferrer, kInitiatorOrigin);
  MockBufferFromPickle(pickle);

  std::unique_ptr<sync_sessions::SyncedTabDelegate> placeholder =
      synced_tab_delegate_android_.ReadPlaceholderTabSnapshotIfItShouldSync(
          &mock_sync_sessions_client_);
  ASSERT_NE(nullptr, placeholder);
  EXPECT_EQ(tab_guid, placeholder->GetSavedTabGuid());
}

TEST_F(SyncedTabDelegateAndroidTest,
       SyncedWindowDelegatesGetterAndroidIsScopedToProfile) {
  std::unique_ptr<TestingProfile> other_profile =
      TestingProfile::Builder().Build();
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);

  SessionIdTestTabModel profile_model_2(profile_.get());
  const SessionID profile_window_id_2 = SessionID::NewUnique();
  profile_model_2.SetSessionId(profile_window_id_2);
  TabModelList::AddTabModel(&profile_model_2);

  SessionIdTestTabModel other_model(other_profile.get());
  const SessionID other_window_id = SessionID::NewUnique();
  other_model.SetSessionId(other_window_id);
  TabModelList::AddTabModel(&other_model);

  SessionIdTestTabModel otr_model(otr_profile);
  const SessionID otr_window_id = SessionID::NewUnique();
  otr_model.SetSessionId(otr_window_id);
  TabModelList::AddTabModel(&otr_model);

  SyncedWindowDelegatesGetterAndroid profile_getter(profile_.get());
  const sync_sessions::SyncedWindowDelegatesGetter::SyncedWindowDelegateMap
      profile_delegates = profile_getter.GetSyncedWindowDelegates();
  EXPECT_EQ(2u, profile_delegates.size());
  EXPECT_EQ(test_tab_model_->GetSyncedWindowDelegate(),
            profile_delegates.at(test_tab_model_->GetSessionId()));
  EXPECT_EQ(profile_model_2.GetSyncedWindowDelegate(),
            profile_delegates.at(profile_window_id_2));
  EXPECT_FALSE(profile_delegates.contains(other_window_id));
  EXPECT_FALSE(profile_delegates.contains(otr_window_id));

  EXPECT_EQ(profile_model_2.GetSyncedWindowDelegate(),
            profile_getter.FindById(profile_window_id_2));
  EXPECT_EQ(nullptr, profile_getter.FindById(other_window_id));
  EXPECT_EQ(nullptr, profile_getter.FindById(otr_window_id));
  EXPECT_EQ(nullptr, profile_getter.FindById(SessionID::NewUnique()));

  SyncedWindowDelegatesGetterAndroid other_getter(other_profile.get());
  const sync_sessions::SyncedWindowDelegatesGetter::SyncedWindowDelegateMap
      other_delegates = other_getter.GetSyncedWindowDelegates();
  EXPECT_EQ(1u, other_delegates.size());
  EXPECT_EQ(other_model.GetSyncedWindowDelegate(),
            other_delegates.at(other_window_id));

  EXPECT_EQ(other_model.GetSyncedWindowDelegate(),
            other_getter.FindById(other_window_id));
  EXPECT_EQ(nullptr, other_getter.FindById(profile_window_id_2));
  EXPECT_EQ(nullptr, other_getter.FindById(otr_window_id));
}

TEST_F(SyncedTabDelegateAndroidTest, GetSavedTabGuidReturnsGuidForOpenGroup) {
  constexpr int kAndroidTabId = 0;
  const base::Uuid tab_guid = base::Uuid::GenerateRandomV4();
  ScopedTabModel valid_tab_model(profile_.get(), SessionID::NewUnique());
  tab_groups::FakeTabGroupSyncService* service =
      SetUpFakeTabGroupSyncService(profile_.get());

  tab_groups::SavedTabGroup shared_group = MakeSavedTabGroup(
      base::Uuid::GenerateRandomV4(), 10, base::Token::CreateRandom());
  shared_group.SetCollaborationId(syncer::CollaborationId("collab_id"));
  service->AddGroup(std::move(shared_group));
  service->AddGroup(
      MakeSavedTabGroup(base::Uuid::GenerateRandomV4(), 11, std::nullopt));
  tab_groups::SavedTabGroup archived_group = MakeSavedTabGroup(
      base::Uuid::GenerateRandomV4(), 12, base::Token::CreateRandom());
  archived_group.SetArchivalTime(base::Time::Now());
  service->AddGroup(std::move(archived_group));
  service->AddGroup(MakeSavedTabGroup(base::Uuid::GenerateRandomV4(), 13,
                                      base::Token::CreateRandom()));
  service->AddGroup(
      MakeSavedTabGroup(tab_guid, kAndroidTabId, base::Token::CreateRandom()));

  ON_CALL(mock_tab_android_data_provider_, GetWindowId())
      .WillByDefault(Return(valid_tab_model.session_id()));
  ON_CALL(mock_tab_android_data_provider_, GetAndroidId())
      .WillByDefault(Return(kAndroidTabId));

  EXPECT_EQ(tab_guid, synced_tab_delegate_android_.GetSavedTabGuid());
}

TEST_F(SyncedTabDelegateAndroidTest, GetSavedTabGuidIgnoresSharedTabGroup) {
  constexpr int kAndroidTabId = 42;
  ScopedTabModel valid_tab_model(profile_.get(), SessionID::NewUnique());
  tab_groups::FakeTabGroupSyncService* service =
      SetUpFakeTabGroupSyncService(profile_.get());
  tab_groups::SavedTabGroup shared_group =
      MakeSavedTabGroup(base::Uuid::GenerateRandomV4(), kAndroidTabId,
                        base::Token::CreateRandom());
  shared_group.SetCollaborationId(syncer::CollaborationId("collab_id"));
  service->AddGroup(std::move(shared_group));
  ON_CALL(mock_tab_android_data_provider_, GetWindowId())
      .WillByDefault(Return(valid_tab_model.session_id()));
  ON_CALL(mock_tab_android_data_provider_, GetAndroidId())
      .WillByDefault(Return(kAndroidTabId));

  EXPECT_EQ(std::nullopt, synced_tab_delegate_android_.GetSavedTabGuid());
}

TEST_F(SyncedTabDelegateAndroidTest, GetSavedTabGuidIgnoresClosedSavedGroup) {
  constexpr int kAndroidTabId = 42;
  ScopedTabModel valid_tab_model(profile_.get(), SessionID::NewUnique());
  tab_groups::FakeTabGroupSyncService* service =
      SetUpFakeTabGroupSyncService(profile_.get());
  service->AddGroup(MakeSavedTabGroup(base::Uuid::GenerateRandomV4(),
                                      kAndroidTabId, std::nullopt));
  ON_CALL(mock_tab_android_data_provider_, GetWindowId())
      .WillByDefault(Return(valid_tab_model.session_id()));
  ON_CALL(mock_tab_android_data_provider_, GetAndroidId())
      .WillByDefault(Return(kAndroidTabId));

  EXPECT_EQ(std::nullopt, synced_tab_delegate_android_.GetSavedTabGuid());
}

TEST_F(SyncedTabDelegateAndroidTest, GetSavedTabGuidIgnoresArchivedSavedGroup) {
  constexpr int kAndroidTabId = 42;
  ScopedTabModel valid_tab_model(profile_.get(), SessionID::NewUnique());
  tab_groups::FakeTabGroupSyncService* service =
      SetUpFakeTabGroupSyncService(profile_.get());
  tab_groups::SavedTabGroup archived_group =
      MakeSavedTabGroup(base::Uuid::GenerateRandomV4(), kAndroidTabId,
                        base::Token::CreateRandom());
  archived_group.SetArchivalTime(base::Time::Now());
  service->AddGroup(std::move(archived_group));
  ON_CALL(mock_tab_android_data_provider_, GetWindowId())
      .WillByDefault(Return(valid_tab_model.session_id()));
  ON_CALL(mock_tab_android_data_provider_, GetAndroidId())
      .WillByDefault(Return(kAndroidTabId));

  EXPECT_EQ(std::nullopt, synced_tab_delegate_android_.GetSavedTabGuid());
}

TEST_F(SyncedTabDelegateAndroidTest, GetSavedTabGuidIgnoresInvalidTabGuid) {
  constexpr int kAndroidTabId = 42;
  ScopedTabModel valid_tab_model(profile_.get(), SessionID::NewUnique());
  tab_groups::FakeTabGroupSyncService* service =
      SetUpFakeTabGroupSyncService(profile_.get());
  service->AddGroup(MakeSavedTabGroup(base::Uuid(), kAndroidTabId,
                                      base::Token::CreateRandom()));
  ON_CALL(mock_tab_android_data_provider_, GetWindowId())
      .WillByDefault(Return(valid_tab_model.session_id()));
  ON_CALL(mock_tab_android_data_provider_, GetAndroidId())
      .WillByDefault(Return(kAndroidTabId));

  EXPECT_EQ(std::nullopt, synced_tab_delegate_android_.GetSavedTabGuid());
}

TEST_F(SyncedTabDelegateAndroidTest,
       GetSavedTabGuidReturnsNulloptForUngroupedOrNegativeTabId) {
  ScopedTabModel valid_tab_model(profile_.get(), SessionID::NewUnique());
  tab_groups::FakeTabGroupSyncService* service =
      SetUpFakeTabGroupSyncService(profile_.get());
  service->AddGroup(MakeSavedTabGroup(base::Uuid::GenerateRandomV4(), 42,
                                      base::Token::CreateRandom()));
  service->AddGroup(MakeSavedTabGroup(base::Uuid::GenerateRandomV4(), -1,
                                      base::Token::CreateRandom()));
  ON_CALL(mock_tab_android_data_provider_, GetWindowId())
      .WillByDefault(Return(valid_tab_model.session_id()));

  ON_CALL(mock_tab_android_data_provider_, GetAndroidId())
      .WillByDefault(Return(99));
  EXPECT_EQ(std::nullopt, synced_tab_delegate_android_.GetSavedTabGuid());

  ON_CALL(mock_tab_android_data_provider_, GetAndroidId())
      .WillByDefault(Return(-1));
  EXPECT_EQ(std::nullopt, synced_tab_delegate_android_.GetSavedTabGuid());
}

TEST_F(SyncedTabDelegateAndroidTest,
       GetSavedTabGuidReturnsNulloptWhenProfileIsNull) {
  constexpr int kAndroidTabId = 42;
  ScopedTabModel valid_tab_model(profile_.get(), SessionID::NewUnique());
  tab_groups::FakeTabGroupSyncService* service =
      SetUpFakeTabGroupSyncService(profile_.get());
  service->AddGroup(MakeSavedTabGroup(base::Uuid::GenerateRandomV4(),
                                      kAndroidTabId,
                                      base::Token::CreateRandom()));
  ON_CALL(mock_tab_android_data_provider_, GetWindowId())
      .WillByDefault(Return(valid_tab_model.session_id()));
  ON_CALL(mock_tab_android_data_provider_, GetAndroidId())
      .WillByDefault(Return(kAndroidTabId));
  ON_CALL(mock_tab_android_data_provider_, GetProfile())
      .WillByDefault(Return(nullptr));

  EXPECT_EQ(std::nullopt, synced_tab_delegate_android_.GetSavedTabGuid());
}

TEST_F(SyncedTabDelegateAndroidTest,
       GetSavedTabGuidUsesTabProfileAndDoesNotLeakAcrossProfiles) {
  constexpr int kAndroidTabId = 42;
  const base::Uuid tab_guid = base::Uuid::GenerateRandomV4();
  CollidingProfileFixture other = SetUpCollidingProfileGroups(
      kAndroidTabId, tab_guid, SessionID::NewUnique());

  ON_CALL(mock_tab_android_data_provider_, GetWindowId())
      .WillByDefault(Return(SessionID::InvalidValue()));
  EXPECT_EQ(tab_guid, synced_tab_delegate_android_.GetSavedTabGuid());

  ON_CALL(mock_tab_android_data_provider_, GetWindowId())
      .WillByDefault(Return(other.tab_model->session_id()));
  EXPECT_EQ(tab_guid, synced_tab_delegate_android_.GetSavedTabGuid());
}

TEST_F(SyncedTabDelegateAndroidTest,
       GetSavedTabGuidReturnsNulloptWhenNoService) {
  constexpr int kAndroidTabId = 42;
  ScopedTabModel valid_tab_model(profile_.get(), SessionID::NewUnique());
  tab_groups::TabGroupSyncServiceFactory::GetInstance()->SetTestingFactory(
      profile_.get(),
      base::BindRepeating(
          [](content::BrowserContext*) -> std::unique_ptr<KeyedService> {
            return nullptr;
          }));
  ON_CALL(mock_tab_android_data_provider_, GetWindowId())
      .WillByDefault(Return(valid_tab_model.session_id()));
  ON_CALL(mock_tab_android_data_provider_, GetAndroidId())
      .WillByDefault(Return(kAndroidTabId));

  EXPECT_EQ(std::nullopt, synced_tab_delegate_android_.GetSavedTabGuid());
}

TEST_F(SyncedTabDelegateAndroidTest,
       GetSavedTabGuidReturnsNulloptForOffTheRecordProfile) {
  constexpr int kAndroidTabId = 42;
  tab_groups::FakeTabGroupSyncService* service =
      SetUpFakeTabGroupSyncService(profile_.get());
  service->AddGroup(MakeSavedTabGroup(base::Uuid::GenerateRandomV4(),
                                      kAndroidTabId,
                                      base::Token::CreateRandom()));
  Profile* otr_profile =
      profile_->GetPrimaryOTRProfile(/*create_if_needed=*/true);
  ScopedTabModel otr_tab_model(otr_profile, SessionID::NewUnique());
  ON_CALL(mock_tab_android_data_provider_, GetProfile())
      .WillByDefault(Return(otr_profile));
  ON_CALL(mock_tab_android_data_provider_, GetWindowId())
      .WillByDefault(Return(otr_tab_model.session_id()));
  ON_CALL(mock_tab_android_data_provider_, GetAndroidId())
      .WillByDefault(Return(kAndroidTabId));

  EXPECT_EQ(std::nullopt, synced_tab_delegate_android_.GetSavedTabGuid());
}

}  // namespace
