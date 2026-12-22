// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/components/sync_wifi/pending_network_configuration_tracker_impl.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/stringprintf.h"
#include "base/values.h"
#include "chromeos/ash/components/sync_wifi/test_data_generator.h"
#include "components/prefs/pref_registry_simple.h"
#include "components/prefs/pref_service.h"
#include "components/prefs/pref_service_factory.h"
#include "components/prefs/testing_pref_store.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/cros_system_api/dbus/shill/dbus-constants.h"

namespace ash::sync_wifi {

namespace {

const char kFredSsid[] = "Fred";
const char kMangoSsid[] = "Mango";

const char kPendingNetworkConfigurationsPref[] =
    "sync_wifi.pending_network_configuration_updates";
const char kChangeGuidKey[] = "ChangeGuid";

class DisallowSetValuePrefStore : public TestingPrefStore {
 public:
  void SetValue(std::string_view key,
                base::Value value,
                uint32_t flags) override {
    ++set_value_call_count_;
    TestingPrefStore::SetValue(key, std::move(value), flags);
  }

  int set_value_call_count() const { return set_value_call_count_; }

 protected:
  ~DisallowSetValuePrefStore() override = default;

 private:
  int set_value_call_count_ = 0;
};

}  // namespace

class PendingNetworkConfigurationTrackerImplTest : public testing::Test {
 public:
  PendingNetworkConfigurationTrackerImplTest() = default;

  PendingNetworkConfigurationTrackerImplTest(
      const PendingNetworkConfigurationTrackerImplTest&) = delete;
  PendingNetworkConfigurationTrackerImplTest& operator=(
      const PendingNetworkConfigurationTrackerImplTest&) = delete;

  void SetUp() override {
    test_pref_service_ =
        std::make_unique<sync_preferences::TestingPrefServiceSyncable>();

    PendingNetworkConfigurationTrackerImpl::RegisterProfilePrefs(
        test_pref_service_->registry());
    tracker_ = std::make_unique<PendingNetworkConfigurationTrackerImpl>(
        test_pref_service_.get());
  }

  PendingNetworkConfigurationTrackerImpl* tracker() { return tracker_.get(); }

  PrefService* pref_service() { return test_pref_service_.get(); }

  const base::DictValue* GetPref() const {
    return &test_pref_service_.get()
                ->GetUserPref(kPendingNetworkConfigurationsPref)
                ->GetDict();
  }

  bool DoesPrefContainPendingUpdate(const NetworkIdentifier& id,
                                    const std::string& update_guid) const {
    const base::DictValue* dict = GetPref()->FindDict(id.SerializeToString());
    if (!dict) {
      return false;
    }

    const std::string* found_guid = dict->FindString(kChangeGuidKey);
    return found_guid && *found_guid == update_guid;
  }

  void AssertTrackerHasMatchingUpdate(
      const std::string& update_guid,
      const NetworkIdentifier& id,
      int completed_attempts = 0,
      const std::optional<sync_pb::WifiConfigurationSpecifics> specifics =
          std::nullopt) {
    std::optional<PendingNetworkConfigurationUpdate> update =
        tracker()->GetPendingUpdate(update_guid, id);
    ASSERT_TRUE(update);
    ASSERT_EQ(id, update->id());
    ASSERT_EQ(completed_attempts, update->completed_attempts());
    std::string serialized_specifics_wants;
    std::string serialized_specifics_has;
    if (specifics)
      specifics->SerializeToString(&serialized_specifics_wants);
    if (update->specifics())
      update->specifics()->SerializeToString(&serialized_specifics_has);
    ASSERT_EQ(serialized_specifics_wants, serialized_specifics_has);
  }

  const NetworkIdentifier& fred_network_id() const { return fred_network_id_; }

  const NetworkIdentifier& mango_network_id() const {
    return mango_network_id_;
  }

 private:
  std::unique_ptr<sync_preferences::TestingPrefServiceSyncable>
      test_pref_service_;
  std::unique_ptr<PendingNetworkConfigurationTrackerImpl> tracker_;

  const NetworkIdentifier fred_network_id_ = GeneratePskNetworkId(kFredSsid);
  const NetworkIdentifier mango_network_id_ = GeneratePskNetworkId(kMangoSsid);
};

TEST_F(PendingNetworkConfigurationTrackerImplTest, TestMarkComplete) {
  std::string change_guid = tracker()->TrackPendingUpdate(
      fred_network_id(), /*specifics=*/std::nullopt);
  AssertTrackerHasMatchingUpdate(change_guid, fred_network_id());
  EXPECT_EQ(1u, GetPref()->size());
  EXPECT_TRUE(DoesPrefContainPendingUpdate(fred_network_id(), change_guid));
  tracker()->MarkComplete(change_guid, fred_network_id());
  EXPECT_FALSE(tracker()->GetPendingUpdate(change_guid, fred_network_id()));
  EXPECT_EQ(0u, GetPref()->size());
}

TEST_F(PendingNetworkConfigurationTrackerImplTest, TestTwoChangesSameNetwork) {
  std::string change_guid =
      tracker()->TrackPendingUpdate(fred_network_id(),
                                    /*specifics=*/std::nullopt);
  tracker()->IncrementCompletedAttempts(change_guid, fred_network_id());
  AssertTrackerHasMatchingUpdate(change_guid, fred_network_id(),
                                 /*completed_attempts=*/1);
  EXPECT_EQ(1u, GetPref()->size());
  EXPECT_EQ(1, tracker()
                   ->GetPendingUpdate(change_guid, fred_network_id())
                   ->completed_attempts());

  std::string second_change_guid =
      tracker()->TrackPendingUpdate(fred_network_id(),
                                    /*specifics=*/std::nullopt);
  EXPECT_FALSE(tracker()->GetPendingUpdate(change_guid, fred_network_id()));
  AssertTrackerHasMatchingUpdate(second_change_guid, fred_network_id());
  EXPECT_EQ(0, tracker()
                   ->GetPendingUpdate(second_change_guid, fred_network_id())
                   ->completed_attempts());
  EXPECT_EQ(1u, GetPref()->size());
}

TEST_F(PendingNetworkConfigurationTrackerImplTest,
       TestTwoChangesDifferentNetworks) {
  std::string change_guid =
      tracker()->TrackPendingUpdate(fred_network_id(),
                                    /*specifics=*/std::nullopt);
  AssertTrackerHasMatchingUpdate(change_guid, fred_network_id());
  EXPECT_TRUE(DoesPrefContainPendingUpdate(fred_network_id(), change_guid));
  EXPECT_EQ(1u, GetPref()->size());
  std::string second_change_guid =
      tracker()->TrackPendingUpdate(mango_network_id(),
                                    /*specifics=*/std::nullopt);
  AssertTrackerHasMatchingUpdate(change_guid, fred_network_id());
  AssertTrackerHasMatchingUpdate(second_change_guid, mango_network_id());
  EXPECT_TRUE(DoesPrefContainPendingUpdate(fred_network_id(), change_guid));
  EXPECT_TRUE(
      DoesPrefContainPendingUpdate(mango_network_id(), second_change_guid));
  EXPECT_EQ(2u, GetPref()->size());
}

TEST_F(PendingNetworkConfigurationTrackerImplTest, TestGetPendingUpdates) {
  std::string change_guid =
      tracker()->TrackPendingUpdate(fred_network_id(),
                                    /*specifics=*/std::nullopt);
  std::string second_change_guid =
      tracker()->TrackPendingUpdate(mango_network_id(),
                                    /*specifics=*/std::nullopt);
  std::vector<PendingNetworkConfigurationUpdate> list =
      tracker()->GetPendingUpdates();
  EXPECT_EQ(2u, list.size());
  EXPECT_EQ(change_guid, list[0].change_guid());
  EXPECT_EQ(fred_network_id(), list[0].id());
  EXPECT_EQ(second_change_guid, list[1].change_guid());
  EXPECT_EQ(mango_network_id(), list[1].id());

  tracker()->MarkComplete(change_guid, fred_network_id());
  list = tracker()->GetPendingUpdates();
  EXPECT_EQ(1u, list.size());
  EXPECT_EQ(second_change_guid, list[0].change_guid());
  EXPECT_EQ(mango_network_id(), list[0].id());
}

TEST_F(PendingNetworkConfigurationTrackerImplTest, TestGetPendingUpdate) {
  sync_pb::WifiConfigurationSpecifics specifics =
      GenerateTestWifiSpecifics(fred_network_id());
  std::string change_guid =
      tracker()->TrackPendingUpdate(fred_network_id(), specifics);

  AssertTrackerHasMatchingUpdate(change_guid, fred_network_id(),
                                 /*completed_attempts=*/0, specifics);
}

TEST_F(PendingNetworkConfigurationTrackerImplTest, TestRetryCounting) {
  std::string change_guid =
      tracker()->TrackPendingUpdate(fred_network_id(),
                                    /*specifics=*/std::nullopt);
  AssertTrackerHasMatchingUpdate(change_guid, fred_network_id());
  EXPECT_EQ(1u, GetPref()->size());
  EXPECT_EQ(0, tracker()
                   ->GetPendingUpdate(change_guid, fred_network_id())
                   ->completed_attempts());
  tracker()->IncrementCompletedAttempts(change_guid, fred_network_id());
  tracker()->IncrementCompletedAttempts(change_guid, fred_network_id());
  tracker()->IncrementCompletedAttempts(change_guid, fred_network_id());
  EXPECT_EQ(3, tracker()
                   ->GetPendingUpdate(change_guid, fred_network_id())
                   ->completed_attempts());
  tracker()->IncrementCompletedAttempts(change_guid, fred_network_id());
  tracker()->IncrementCompletedAttempts(change_guid, fred_network_id());
  EXPECT_EQ(5, tracker()
                   ->GetPendingUpdate(change_guid, fred_network_id())
                   ->completed_attempts());

  // Stale or unknown change_guid must not modify completed_attempts.
  tracker()->IncrementCompletedAttempts("stale-guid", fred_network_id());
  EXPECT_EQ(5, tracker()
                   ->GetPendingUpdate(change_guid, fred_network_id())
                   ->completed_attempts());
}

TEST_F(PendingNetworkConfigurationTrackerImplTest,
       TestRetryCountingPersistedAcrossTrackerRestart) {
  std::string change_guid =
      tracker()->TrackPendingUpdate(fred_network_id(),
                                    /*specifics=*/std::nullopt);
  tracker()->IncrementCompletedAttempts(change_guid, fred_network_id());
  tracker()->IncrementCompletedAttempts(change_guid, fred_network_id());

  // Verify persistence in PrefService and across a fresh tracker instance.
  const base::DictValue* dict =
      GetPref()->FindDict(fred_network_id().SerializeToString());
  ASSERT_TRUE(dict);
  EXPECT_EQ(2, dict->FindInt("CompletedAttempts"));
  PendingNetworkConfigurationTrackerImpl reloaded_tracker(pref_service());
  std::optional<PendingNetworkConfigurationUpdate> reloaded_update =
      reloaded_tracker.GetPendingUpdate(change_guid, fred_network_id());
  ASSERT_TRUE(reloaded_update);
  EXPECT_EQ(2, reloaded_update->completed_attempts());
}

TEST_F(PendingNetworkConfigurationTrackerImplTest,
       TestManyPendingUpdatesInPlace) {
  auto pref_store = base::MakeRefCounted<DisallowSetValuePrefStore>();
  auto registry = base::MakeRefCounted<PrefRegistrySimple>();
  PendingNetworkConfigurationTrackerImpl::RegisterProfilePrefs(registry.get());

  PrefServiceFactory factory;
  factory.set_user_prefs(pref_store);
  std::unique_ptr<PrefService> local_pref_service = factory.Create(registry);
  PendingNetworkConfigurationTrackerImpl local_tracker(
      local_pref_service.get());

  constexpr size_t kNumNetworks = 200;
  std::vector<std::pair<NetworkIdentifier, std::string>> tracked;
  tracked.reserve(kNumNetworks);

  for (size_t i = 0; i < kNumNetworks; ++i) {
    NetworkIdentifier id =
        GeneratePskNetworkId(base::StringPrintf("net_%05zu", i));
    sync_pb::WifiConfigurationSpecifics specifics =
        GenerateTestWifiSpecifics(id);
    std::string guid = local_tracker.TrackPendingUpdate(id, specifics);
    tracked.emplace_back(std::move(id), std::move(guid));
  }

  // Updates must mutate the pref dictionary in-place via ScopedDictPrefUpdate
  // rather than cloning and replacing the whole dictionary via SetValue().
  EXPECT_EQ(0, pref_store->set_value_call_count());
  EXPECT_EQ(
      kNumNetworks,
      local_pref_service->GetDict(kPendingNetworkConfigurationsPref).size());
  EXPECT_EQ(kNumNetworks, local_tracker.GetPendingUpdates().size());

  for (const auto& [id, guid] : tracked) {
    local_tracker.IncrementCompletedAttempts(guid, id);
  }
  EXPECT_EQ(0, pref_store->set_value_call_count());
  std::optional<PendingNetworkConfigurationUpdate> first_update =
      local_tracker.GetPendingUpdate(tracked[0].second, tracked[0].first);
  ASSERT_TRUE(first_update);
  EXPECT_EQ(1, first_update->completed_attempts());

  for (const auto& [id, guid] : tracked) {
    local_tracker.MarkComplete(guid, id);
  }
  EXPECT_EQ(0, pref_store->set_value_call_count());
  EXPECT_EQ(
      0u,
      local_pref_service->GetDict(kPendingNetworkConfigurationsPref).size());
  EXPECT_TRUE(local_tracker.GetPendingUpdates().empty());
}

}  // namespace ash::sync_wifi
