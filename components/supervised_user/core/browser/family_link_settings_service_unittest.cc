// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/supervised_user/core/browser/family_link_settings_service.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/json/json_reader.h"
#include "base/strings/string_util.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "build/build_config.h"
#include "components/prefs/testing_pref_store.h"
#include "components/signin/public/base/signin_pref_names.h"
#include "components/supervised_user/core/browser/device_parental_controls_noop_impl.h"
#include "components/supervised_user/core/browser/supervised_user_pref_store.h"
#include "components/supervised_user/core/browser/supervised_user_url_filtering_service.h"
#include "components/supervised_user/core/common/pref_names.h"
#include "components/supervised_user/core/common/supervised_user_constants.h"
#include "components/sync/model/sync_change.h"
#include "components/sync/protocol/entity_specifics.pb.h"
#include "components/sync/protocol/managed_user_setting_specifics.pb.h"
#include "components/sync/test/fake_sync_change_processor.h"
#include "components/sync/test/sync_change_processor_wrapper_for_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace supervised_user {
namespace {

const char kAtomicItemName[] = "X-Wombat";
const char kSettingsName[] = "TestingSetting";
const char kSettingsValue[] = "SettingsValue";
const char kSplitItemName[] = "X-SuperMoosePowers";

struct ValuePropagationTestParam {
  std::string test_name;
  std::string setting_name;
  std::string pref_name;
  // Params of tests must be copyable but base::Value is only movable.
  base::Value (*value_factory)();
};

class MockSubscriber {
 public:
  MOCK_METHOD(void,
              OnNewSettingsAvailable,
              (const base::DictValue& settings),
              ());
};

class FamilyLinkSettingsServiceTest : public ::testing::Test {
 protected:
  FamilyLinkSettingsServiceTest() = default;
  ~FamilyLinkSettingsServiceTest() override = default;

  std::unique_ptr<syncer::SyncChangeProcessor> CreateSyncProcessor() {
    sync_processor_ = std::make_unique<syncer::FakeSyncChangeProcessor>();
    return std::unique_ptr<syncer::SyncChangeProcessor>(
        new syncer::SyncChangeProcessorWrapperForTest(sync_processor_.get()));
  }

  void StartSyncing(const syncer::SyncDataList& initial_sync_data) {
    std::optional<syncer::ModelError> error =
        settings_service_.MergeDataAndStartSyncing(
            syncer::SUPERVISED_USER_SETTINGS, initial_sync_data,
            CreateSyncProcessor());
    EXPECT_FALSE(error.has_value());
  }

  void UploadSplitItem(const std::string& key, const std::string& value) {
    split_items_.Set(key, value);
    settings_service_.SaveItem(
        FamilyLinkSettingsService::MakeSplitSettingKey(kSplitItemName, key),
        base::Value(value));
  }

  void UploadAtomicItem(const std::string& value) {
    atomic_setting_value_ = base::Value(value);
    settings_service_.SaveItem(kAtomicItemName, base::Value(value));
  }

  void VerifySyncDataItem(syncer::SyncData sync_data) {
    const sync_pb::ManagedUserSettingSpecifics& supervised_user_setting =
        sync_data.GetSpecifics().managed_user_setting();
    base::Value* expected_value = nullptr;
    if (supervised_user_setting.name() == kAtomicItemName) {
      expected_value = &atomic_setting_value_.value();
    } else {
      EXPECT_TRUE(base::StartsWith(supervised_user_setting.name(),
                                   std::string(kSplitItemName) + ':',
                                   base::CompareCase::SENSITIVE));
      std::string key =
          supervised_user_setting.name().substr(strlen(kSplitItemName) + 1);
      expected_value = split_items_.Find(key);
      EXPECT_TRUE(expected_value);
    }
    ASSERT_TRUE(expected_value);
    EXPECT_EQ(*expected_value,
              base::JSONReader::Read(supervised_user_setting.value(),
                                     base::JSON_PARSE_CHROMIUM_EXTENSIONS));
  }

  void OnNewSettingsAvailable(const base::DictValue& settings) {
    if (settings.empty()) {
      settings_.reset();
    } else {
      settings_ = settings.Clone();
    }
  }

  // Check that a single website approval has been added correctly.
  void CheckWebsiteApproval(
      syncer::SyncChange::SyncChangeType expected_sync_change_type,
      const std::string& expected_key) {
    // Check that we are uploading sync data.
    ASSERT_EQ(1u, sync_processor_->changes().size());
    syncer::SyncChange sync_change = sync_processor_->changes()[0];
    EXPECT_EQ(expected_sync_change_type, sync_change.change_type());
    EXPECT_EQ(
        sync_change.sync_data().GetSpecifics().managed_user_setting().name(),
        expected_key);
    EXPECT_EQ(std::optional<base::Value>(true),
              base::JSONReader::Read(sync_change.sync_data()
                                         .GetSpecifics()
                                         .managed_user_setting()
                                         .value(),
                                     base::JSON_PARSE_CHROMIUM_EXTENSIONS));

    // It should also show up in local Sync data.
    syncer::SyncDataList sync_data = settings_service_.GetAllSyncDataForTesting(
        syncer::SUPERVISED_USER_SETTINGS);
    for (const syncer::SyncData& sync_data_item : sync_data) {
      if (sync_data_item.GetSpecifics().managed_user_setting().name().compare(
              expected_key) == 0) {
        EXPECT_EQ(
            std::optional<base::Value>(true),
            base::JSONReader::Read(
                sync_data_item.GetSpecifics().managed_user_setting().value(),
                base::JSON_PARSE_CHROMIUM_EXTENSIONS));
        return;
      }
    }
    FAIL() << "Expected key not found in local sync data";
  }

  // testing::Test overrides:
  void SetUp() override {
    TestingPrefStore* pref_store = new TestingPrefStore;
    settings_service_.Init(pref_store);
    user_settings_subscription_ =
        settings_service_.SubscribeForSettingsChange(base::BindRepeating(
            &FamilyLinkSettingsServiceTest::OnNewSettingsAvailable,
            base::Unretained(this)));
    pref_store->SetInitializationCompleted();
    ASSERT_FALSE(settings_);
    settings_service_.SetActive(true);
    ASSERT_TRUE(settings_);
  }

  void TearDown() override { settings_service_.Shutdown(); }

  base::test::TaskEnvironment task_environment_;
  base::DictValue split_items_;
  std::optional<base::Value> atomic_setting_value_;
  FamilyLinkSettingsService settings_service_;
  std::optional<base::DictValue> settings_;
  base::CallbackListSubscription user_settings_subscription_;

  std::unique_ptr<syncer::FakeSyncChangeProcessor> sync_processor_;
};

TEST_F(FamilyLinkSettingsServiceTest, ProcessAtomicSetting) {
  StartSyncing(syncer::SyncDataList());
  ASSERT_TRUE(settings_);
  const base::Value* value = settings_->Find(kSettingsName);
  EXPECT_FALSE(value);

  settings_.reset();
  syncer::SyncData data = FamilyLinkSettingsService::CreateSyncDataForSetting(
      kSettingsName, base::Value(kSettingsValue));
  syncer::SyncChangeList change_list;
  change_list.push_back(
      syncer::SyncChange(FROM_HERE, syncer::SyncChange::ACTION_ADD, data));
  std::optional<syncer::ModelError> error =
      settings_service_.ProcessSyncChanges(FROM_HERE, change_list);
  EXPECT_FALSE(error.has_value()) << error.value().ToString();
  ASSERT_TRUE(settings_);

  value = settings_->Find(kSettingsName);
  ASSERT_TRUE(value);
  std::string string_value;
  EXPECT_TRUE(value->is_string());
  if (value->is_string()) {
    string_value = value->GetString();
  }
  EXPECT_EQ(kSettingsValue, string_value);
}

TEST_F(FamilyLinkSettingsServiceTest, ProcessSplitSetting) {
  StartSyncing(syncer::SyncDataList());
  ASSERT_TRUE(settings_);
  const base::Value* value = nullptr;
  value = settings_->Find(kSettingsName);
  EXPECT_FALSE(value);

  base::DictValue dict;
  dict.Set("foo", "bar");
  dict.Set("awesomesauce", true);
  dict.Set("eaudecologne", 4711);

  settings_.reset();
  syncer::SyncChangeList change_list;
  for (const auto item : dict) {
    syncer::SyncData data = FamilyLinkSettingsService::CreateSyncDataForSetting(
        FamilyLinkSettingsService::MakeSplitSettingKey(kSettingsName,
                                                       item.first),
        item.second);
    change_list.emplace_back(FROM_HERE, syncer::SyncChange::ACTION_ADD, data);
  }
  std::optional<syncer::ModelError> error =
      settings_service_.ProcessSyncChanges(FROM_HERE, change_list);
  EXPECT_FALSE(error.has_value()) << error.value().ToString();
  ASSERT_TRUE(settings_);
  const base::DictValue* settings_dict = settings_->FindDict(kSettingsName);
  ASSERT_TRUE(settings_dict);
  EXPECT_EQ(*settings_dict, dict);
}

TEST_F(FamilyLinkSettingsServiceTest, NotifyForWebsiteApprovals) {
  base::MockCallback<FamilyLinkSettingsService::WebsiteApprovalCallback>
      mock_callback;
  auto subscription =
      settings_service_.SubscribeForNewWebsiteApproval(mock_callback.Get());

  StartSyncing(syncer::SyncDataList());
  ASSERT_TRUE(settings_);
  settings_.reset();

  syncer::SyncData dataForAllowedHost =
      FamilyLinkSettingsService::CreateSyncDataForSetting(
          FamilyLinkSettingsService::MakeSplitSettingKey(
              supervised_user::kContentPackManualBehaviorHosts, "allowedhost"),
          base::Value(true));
  syncer::SyncData dataForBlockedHost =
      FamilyLinkSettingsService::CreateSyncDataForSetting(
          FamilyLinkSettingsService::MakeSplitSettingKey(
              supervised_user::kContentPackManualBehaviorHosts, "blockedhost"),
          base::Value(false));

  syncer::SyncChangeList change_list;
  change_list.push_back(syncer::SyncChange(
      FROM_HERE, syncer::SyncChange::ACTION_ADD, dataForAllowedHost));
  change_list.push_back(syncer::SyncChange(
      FROM_HERE, syncer::SyncChange::ACTION_ADD, dataForBlockedHost));
  // Expect subscribers to be notified for the newly allowed host and NOT the
  // newly blocked host.
  EXPECT_CALL(mock_callback, Run("allowedhost")).Times(1);
  EXPECT_CALL(mock_callback, Run("blockedhost")).Times(0);
  settings_service_.ProcessSyncChanges(FROM_HERE, change_list);

  change_list.clear();
  change_list.push_back(syncer::SyncChange(
      FROM_HERE, syncer::SyncChange::ACTION_DELETE, dataForAllowedHost));
  change_list.push_back(syncer::SyncChange(
      FROM_HERE, syncer::SyncChange::ACTION_DELETE, dataForBlockedHost));
  // Expect subscribers to be notified for the previously blocked host and NOT
  // the previously allowed host.
  EXPECT_CALL(mock_callback, Run("allowedhost")).Times(0);
  EXPECT_CALL(mock_callback, Run("blockedhost")).Times(1);
  settings_service_.ProcessSyncChanges(FROM_HERE, change_list);
}

TEST_F(FamilyLinkSettingsServiceTest, Merge) {
  StartSyncing(syncer::SyncDataList());
  EXPECT_TRUE(settings_service_
                  .GetAllSyncDataForTesting(syncer::SUPERVISED_USER_SETTINGS)
                  .empty());

  ASSERT_TRUE(settings_);
  EXPECT_FALSE(settings_->Find(kSettingsName));

  settings_.reset();

  {
    syncer::SyncDataList sync_data;
    // Adding 1 Atomic entry.
    sync_data.push_back(FamilyLinkSettingsService::CreateSyncDataForSetting(
        kSettingsName, base::Value(kSettingsValue)));
    // Adding 2 SplitSettings from dictionary.
    base::DictValue dict;
    dict.Set("foo", "bar");
    dict.Set("eaudecologne", 4711);
    for (const auto item : dict) {
      sync_data.push_back(FamilyLinkSettingsService::CreateSyncDataForSetting(
          FamilyLinkSettingsService::MakeSplitSettingKey(kSplitItemName,
                                                         item.first),
          item.second));
    }
    StartSyncing(sync_data);
    EXPECT_EQ(3u,
              settings_service_
                  .GetAllSyncDataForTesting(syncer::SUPERVISED_USER_SETTINGS)
                  .size());
    settings_service_.StopSyncing(syncer::SUPERVISED_USER_SETTINGS);
  }

  {
    // Here we are carry over the preference state that was set earlier.
    syncer::SyncDataList sync_data;
    // Adding 1 atomic Item in the queue.
    UploadAtomicItem("hurdle");
    // Adding 2 split Item in the queue.
    UploadSplitItem("burp", "baz");
    UploadSplitItem("item", "second");

    base::DictValue dict;
    dict.Set("foo", "burp");
    dict.Set("item", "first");
    // Adding 2 SplitSettings from dictionary.
    for (const auto item : dict) {
      sync_data.push_back(FamilyLinkSettingsService::CreateSyncDataForSetting(
          FamilyLinkSettingsService::MakeSplitSettingKey(kSplitItemName,
                                                         item.first),
          item.second));
    }
    StartSyncing(sync_data);
    EXPECT_EQ(4u,
              settings_service_
                  .GetAllSyncDataForTesting(syncer::SUPERVISED_USER_SETTINGS)
                  .size());
  }
}

TEST_F(FamilyLinkSettingsServiceTest, SetLocalSetting) {
  const base::Value* value = nullptr;
  value = settings_->Find(kSettingsName);
  EXPECT_FALSE(value);

  settings_.reset();
  settings_service_.SetLocalSetting(kSettingsName, base::Value(kSettingsValue));
  ASSERT_TRUE(settings_);
  value = settings_->Find(kSettingsName);
  ASSERT_TRUE(value);
  std::string string_value;
  EXPECT_TRUE(value->is_string());
  if (value->is_string()) {
    string_value = value->GetString();
  }
  EXPECT_EQ(kSettingsValue, string_value);
}

TEST_F(FamilyLinkSettingsServiceTest, SetLocalSettings) {
  settings_service_.SetLocalSetting(kSettingsName, base::Value(kSettingsValue));
  settings_service_.SetLocalSetting(kSafeSitesEnabled, base::Value(true));

  MockSubscriber mock_subscriber;
  std::optional<base::DictValue> notified_settings;

  // Expect the initial notification upon subscription.
  EXPECT_CALL(mock_subscriber, OnNewSettingsAvailable(testing::_)).Times(1);
  base::CallbackListSubscription subscription =
      settings_service_.SubscribeForSettingsChange(
          base::BindRepeating(&MockSubscriber::OnNewSettingsAvailable,
                              base::Unretained(&mock_subscriber)));
  testing::Mock::VerifyAndClearExpectations(&mock_subscriber);

  // Updating multiple local settings at once should invoke subscribers once
  // with all updated values while preserving existing keys.
  EXPECT_CALL(mock_subscriber, OnNewSettingsAvailable(testing::_))
      .Times(1)
      .WillOnce([&notified_settings](const base::DictValue& settings) {
        notified_settings = settings.Clone();
      });

  base::DictValue new_settings;
  new_settings.Set(kContentPackDefaultFilteringBehavior,
                   static_cast<int>(FilteringBehavior::kAllow));
  new_settings.Set(kSafeSitesEnabled, false);
  settings_service_.SetLocalSettings(std::move(new_settings));

  ASSERT_TRUE(notified_settings.has_value());
  EXPECT_EQ(notified_settings->FindStr(kSettingsName), kSettingsValue);
  EXPECT_EQ(notified_settings->FindInt(kContentPackDefaultFilteringBehavior),
            static_cast<int>(FilteringBehavior::kAllow));
  EXPECT_EQ(notified_settings->FindBool(kSafeSitesEnabled), false);
}

TEST_F(FamilyLinkSettingsServiceTest, UploadItem) {
  UploadSplitItem("foo", "bar");
  UploadSplitItem("blurp", "baz");
  UploadAtomicItem("hurdle");

  // Uploading should produce changes when we start syncing.
  StartSyncing(syncer::SyncDataList());
  ASSERT_EQ(3u, sync_processor_->changes().size());
  for (const syncer::SyncChange& sync_change : sync_processor_->changes()) {
    EXPECT_EQ(syncer::SyncChange::ACTION_ADD, sync_change.change_type());
    VerifySyncDataItem(sync_change.sync_data());
  }

  // It should also show up in local Sync data.
  syncer::SyncDataList sync_data = settings_service_.GetAllSyncDataForTesting(
      syncer::SUPERVISED_USER_SETTINGS);
  EXPECT_EQ(3u, sync_data.size());
  for (const syncer::SyncData& sync_data_item : sync_data) {
    VerifySyncDataItem(sync_data_item);
  }

  // Uploading after we have started syncing should work too.
  sync_processor_->changes().clear();
  UploadSplitItem("froodle", "narf");
  ASSERT_EQ(1u, sync_processor_->changes().size());
  syncer::SyncChange change = sync_processor_->changes()[0];
  EXPECT_EQ(syncer::SyncChange::ACTION_ADD, change.change_type());
  VerifySyncDataItem(change.sync_data());

  sync_data = settings_service_.GetAllSyncDataForTesting(
      syncer::SUPERVISED_USER_SETTINGS);
  EXPECT_EQ(4u, sync_data.size());
  for (const syncer::SyncData& sync_data_item : sync_data) {
    VerifySyncDataItem(sync_data_item);
  }

  // Uploading an item with a previously seen key should create an UPDATE
  // action.
  sync_processor_->changes().clear();
  UploadSplitItem("blurp", "snarl");
  ASSERT_EQ(1u, sync_processor_->changes().size());
  change = sync_processor_->changes()[0];
  EXPECT_EQ(syncer::SyncChange::ACTION_UPDATE, change.change_type());
  VerifySyncDataItem(change.sync_data());

  sync_data = settings_service_.GetAllSyncDataForTesting(
      syncer::SUPERVISED_USER_SETTINGS);
  EXPECT_EQ(4u, sync_data.size());
  for (const syncer::SyncData& sync_data_item : sync_data) {
    VerifySyncDataItem(sync_data_item);
  }

  sync_processor_->changes().clear();
  UploadAtomicItem("fjord");
  ASSERT_EQ(1u, sync_processor_->changes().size());
  change = sync_processor_->changes()[0];
  EXPECT_EQ(syncer::SyncChange::ACTION_UPDATE, change.change_type());
  VerifySyncDataItem(change.sync_data());

  sync_data = settings_service_.GetAllSyncDataForTesting(
      syncer::SUPERVISED_USER_SETTINGS);
  EXPECT_EQ(4u, sync_data.size());
  for (const syncer::SyncData& sync_data_item : sync_data) {
    VerifySyncDataItem(sync_data_item);
  }

  // The uploaded items should not show up as settings.
  EXPECT_FALSE(settings_->Find(kAtomicItemName));
  EXPECT_FALSE(settings_->Find(kSplitItemName));

  // Restarting sync should not create any new changes.
  settings_service_.StopSyncing(syncer::SUPERVISED_USER_SETTINGS);
  StartSyncing(sync_data);
  ASSERT_EQ(0u, sync_processor_->changes().size());
}

TEST_F(FamilyLinkSettingsServiceTest, RecordLocalWebsiteApproval) {
  // Record a website approval before sync is enabled.
  settings_service_.RecordLocalWebsiteApproval("youtube.com");

  // Uploading should produce changes when we start syncing.
  StartSyncing(syncer::SyncDataList());
  CheckWebsiteApproval(syncer::SyncChange::ACTION_ADD,
                       "ContentPackManualBehaviorHosts:youtube.com");

  // Uploading after we have started syncing should work too.
  sync_processor_->changes().clear();
  settings_service_.RecordLocalWebsiteApproval("photos.google.com");
  CheckWebsiteApproval(syncer::SyncChange::ACTION_ADD,
                       "ContentPackManualBehaviorHosts:photos.google.com");

  // Uploading an item with a previously seen key should create an UPDATE
  // action.
  sync_processor_->changes().clear();
  settings_service_.RecordLocalWebsiteApproval("youtube.com");
  CheckWebsiteApproval(syncer::SyncChange::ACTION_UPDATE,
                       "ContentPackManualBehaviorHosts:youtube.com");
}

TEST_F(FamilyLinkSettingsServiceTest, CheckDefaultValues) {
  // Asserts that initialized pref store writes default values when pref store
  // dependencies are not initialized.
  DeviceParentalControlsNoOpImpl device_parental_controls;
  scoped_refptr<SupervisedUserPrefStore> pref_store =
      new SupervisedUserPrefStore(&settings_service_, device_parental_controls);
  StartSyncing(syncer::SyncDataList());

  settings_service_.SetActive(true);

  // Verify that the pref store is initialized with default values.
  const base::Value* value = nullptr;
  EXPECT_TRUE(pref_store->GetValue(prefs::kSigninAllowed, &value));
  ASSERT_TRUE(value->is_bool());
  EXPECT_TRUE(value->GetBool());

  EXPECT_TRUE(pref_store->GetValue(prefs::kSigninAllowedOnNextStartup, &value));
  ASSERT_TRUE(value->is_bool());
  EXPECT_TRUE(value->GetBool());

  // These prefs are written to the pref store, but have no default values set
  // at settings service initialization.
  EXPECT_FALSE(pref_store->GetValue(
      prefs::kSkipParentApprovalToInstallExtensions, &value));
}

class FamilyLinkSettingsServiceValuePropagationTest
    : public FamilyLinkSettingsServiceTest,
      public ::testing::WithParamInterface<ValuePropagationTestParam> {};

TEST_P(FamilyLinkSettingsServiceValuePropagationTest, CheckValuePropagation) {
  // Asserts that values are propagated to the pref store (simply copied).
  DeviceParentalControlsNoOpImpl device_parental_controls;
  scoped_refptr<SupervisedUserPrefStore> pref_store =
      new SupervisedUserPrefStore(&settings_service_, device_parental_controls);
  StartSyncing(syncer::SyncDataList());

  settings_service_.SetActive(true);

  syncer::SyncChangeList change_list;
  change_list.emplace_back(
      FROM_HERE, syncer::SyncChange::ACTION_ADD,
      FamilyLinkSettingsService::CreateSyncDataForSetting(
          GetParam().setting_name, GetParam().value_factory()));
  settings_service_.ProcessSyncChanges(FROM_HERE, change_list);

  const base::Value* value = nullptr;
  ASSERT_TRUE(pref_store->GetValue(GetParam().pref_name, &value));
  EXPECT_EQ(*value, GetParam().value_factory());
}

INSTANTIATE_TEST_SUITE_P(
    ,
    FamilyLinkSettingsServiceValuePropagationTest,
    testing::ValuesIn<ValuePropagationTestParam>({
        {"kSigninAllowed", supervised_user::kSigninAllowed,
         prefs::kSigninAllowed, []() { return base::Value(true); }},
        {"kSigninAllowedOnNextStartup",
         supervised_user::kSigninAllowedOnNextStartup,
         prefs::kSigninAllowedOnNextStartup,
         []() { return base::Value(true); }},
        {"kSkipParentApprovalToInstallExtensions",
         supervised_user::kSkipParentApprovalToInstallExtensions,
         prefs::kSkipParentApprovalToInstallExtensions,
         []() { return base::Value(true); }},
    }),
    [](const testing::TestParamInfo<
        FamilyLinkSettingsServiceValuePropagationTest::ParamType>& info) {
      return info.param.test_name;
    });

// Tests that `SetActive(true)` emits a single settings notification.
TEST_F(FamilyLinkSettingsServiceTest, ActivationEmitsNotificationOnce) {
  settings_service_.SetActive(false);

  base::DictValue empty_settings;

  MockSubscriber mock_subscriber;
  // Notification sent on subscription while inactive.
  EXPECT_CALL(mock_subscriber,
              OnNewSettingsAvailable(testing::Eq(std::ref(empty_settings))))
      .Times(1);
  // Single notification sent on activation despite multiple local settings
  // being updated.
  EXPECT_CALL(mock_subscriber,
              OnNewSettingsAvailable(testing::Ne(std::ref(empty_settings))))
      .Times(1);

  base::CallbackListSubscription subscription =
      settings_service_.SubscribeForSettingsChange(
          base::BindRepeating(&MockSubscriber::OnNewSettingsAvailable,
                              base::Unretained(&mock_subscriber)));

  // Activate several times to verify that a single notification is emitted.
  settings_service_.SetActive(true);
  EXPECT_TRUE(settings_service_.IsActive());

  settings_service_.SetActive(true);
}

TEST_F(FamilyLinkSettingsServiceTest, DeactivationEmitsEmptyNotificationOnce) {
  base::DictValue empty_settings;

  MockSubscriber mock_subscriber;
  // Notification sent on subscription.
  EXPECT_CALL(mock_subscriber,
              OnNewSettingsAvailable(testing::Ne(std::ref(empty_settings))))
      .Times(1);
  // Notification sent on deactivation.
  EXPECT_CALL(mock_subscriber,
              OnNewSettingsAvailable(testing::Eq(std::ref(empty_settings))))
      .Times(1);

  base::CallbackListSubscription subscription =
      settings_service_.SubscribeForSettingsChange(
          base::BindRepeating(&MockSubscriber::OnNewSettingsAvailable,
                              base::Unretained(&mock_subscriber)));

  // Deactivate several times to prove the point about single empty
  // notification.
  settings_service_.SetActive(false);
  EXPECT_FALSE(settings_service_.IsActive());

  settings_service_.SetActive(false);
}

TEST_F(FamilyLinkSettingsServiceTest,
       InactiveServiceEmitsOneEmptyNotificationOnSubscription) {
  settings_service_.SetActive(false);

  MockSubscriber mock_subscriber;
  base::DictValue empty_settings;

  EXPECT_CALL(mock_subscriber,
              OnNewSettingsAvailable(testing::Ne(std::ref(empty_settings))))
      .Times(0);
  // Only for the initial subscription.
  EXPECT_CALL(mock_subscriber,
              OnNewSettingsAvailable(testing::Eq(std::ref(empty_settings))))
      .Times(1);

  base::CallbackListSubscription subscription =
      settings_service_.SubscribeForSettingsChange(
          base::BindRepeating(&MockSubscriber::OnNewSettingsAvailable,
                              base::Unretained(&mock_subscriber)));

  // Despite multiple incoming settings, only one notification was sent on
  // subscription.
  settings_service_.SetLocalSetting(kGeolocationDisabled, base::Value(true));
  settings_service_.SetLocalSetting(kSigninAllowed, base::Value(true));
}

TEST_F(FamilyLinkSettingsServiceTest, UpdatesAreSentForEachSettingUpdate) {
  MockSubscriber mock_subscriber;
  base::DictValue empty_settings;

  EXPECT_CALL(mock_subscriber,
              OnNewSettingsAvailable(testing::Eq(std::ref(empty_settings))))
      .Times(0);
  // One for the initial subscription, one for the update.
  EXPECT_CALL(mock_subscriber,
              OnNewSettingsAvailable(testing::Ne(std::ref(empty_settings))))
      .Times(2);

  base::CallbackListSubscription subscription =
      settings_service_.SubscribeForSettingsChange(
          base::BindRepeating(&MockSubscriber::OnNewSettingsAvailable,
                              base::Unretained(&mock_subscriber)));

  // Subscriber is called back each time a local setting is updated. Note: this
  // specific setting is chosen because it is not one of the initial settings
  // that are always set by the service upon subscribing.
  settings_service_.SetLocalSetting(kGeolocationDisabled, base::Value(true));
}

TEST_F(FamilyLinkSettingsServiceTest, StripOnDefaultFilteringBehaviour) {
  EXPECT_EQ(GURL("http://example.com"),
            settings_service_.GetEffectiveUrlToUnblock(
                {.url = GURL("http://www.example.com"),
                 .behavior = FilteringBehavior::kBlock,
                 .reason = FilteringBehaviorReason::DEFAULT}));
}

TEST_F(FamilyLinkSettingsServiceTest,
       StripOnManualFilteringBehaviourWithoutConflict) {
  EXPECT_EQ(GURL("http://example.com"),
            settings_service_.GetEffectiveUrlToUnblock(
                {.url = GURL("http://www.example.com"),
                 .behavior = FilteringBehavior::kBlock,
                 .reason = FilteringBehaviorReason::MANUAL}));
}

TEST_F(FamilyLinkSettingsServiceTest,
       SkipStripOnManualFilteringBehaviourWithConflict) {
  GURL full_url("http://www.example.com");

  // Add a conflicting entry in the blocklist.
  base::DictValue hosts;
  hosts.Set(full_url.GetHost(), false);
  settings_service_.SetLocalSetting(kContentPackManualBehaviorHosts,
                                    std::move(hosts));

  EXPECT_EQ(full_url, settings_service_.GetEffectiveUrlToUnblock(
                          {.url = full_url,
                           .behavior = FilteringBehavior::kBlock,
                           .reason = FilteringBehaviorReason::MANUAL}));
}

#if !BUILDFLAG(IS_CHROMEOS)
TEST_F(FamilyLinkSettingsServiceTest, NormalizesUnblockingUrls) {
  GURL full_spec_url("http://admin:password@www.example.com/path?query#ref");

  // First the url has normalized trivial domain, username, password, query and
  // ref.
  ASSERT_EQ(GURL("http://example.com/path"),
            settings_service_.GetEffectiveUrlToUnblock(
                {.url = full_spec_url,
                 .behavior = FilteringBehavior::kBlock,
                 .reason = FilteringBehaviorReason::MANUAL}));

  // Now add it to the manual blocklist.
  base::DictValue hosts;
  hosts.Set(full_spec_url.GetHost(), false);
  settings_service_.SetLocalSetting(kContentPackManualBehaviorHosts,
                                    std::move(hosts));

  // This time the url is normalized without trivial domain prefixes because it
  // was added to the manual host blocklist.
  EXPECT_EQ(GURL("http://www.example.com/path"),
            settings_service_.GetEffectiveUrlToUnblock(
                {.url = full_spec_url,
                 .behavior = FilteringBehavior::kBlock,
                 .reason = FilteringBehaviorReason::MANUAL}));
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

}  // namespace
}  // namespace supervised_user
