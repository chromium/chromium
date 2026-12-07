// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/browser_actuator/colocation/colocation_proof_service.h"

#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/apple/foundation_util.h"
#include "base/apple/scoped_cftyperef.h"
#include "base/callback_list.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/string_view_util.h"
#include "base/strings/sys_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_clock.h"
#include "base/test/simple_test_tick_clock.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "chrome/browser/browser_actuator/colocation/colocation_proof_keychain_store_mac.h"
#include "chrome/browser/browser_actuator/colocation/colocation_proof_signer.h"
#include "chrome/browser/browser_actuator/colocation/test_support/fake_colocation_proof_signer.h"
#include "chrome/browser/browser_actuator/local_actuation/local_actuation_names.h"
#include "components/browser_actuator/colocation/colocation_proof_builder.h"
#include "components/browser_actuator/colocation/proto/chrome_colocation_proof.pb.h"
#include "components/network_time/network_time_tracker.h"
#include "components/prefs/testing_pref_service.h"
#include "components/sync/model/data_type_controller_delegate.h"
#include "components/sync_device_info/device_info.h"
#include "components/sync_device_info/device_info_sync_service.h"
#include "components/sync_device_info/fake_device_info_tracker.h"
#include "components/sync_device_info/local_device_info_provider.h"
#include "components/sync_device_info/test_device_info_builder.h"
#include "components/version_info/channel.h"
#include "content/public/test/browser_task_environment.h"
#include "crypto/apple/fake_keychain_v2.h"
#include "crypto/apple/scoped_fake_keychain_v2.h"
#include "google/protobuf/any.pb.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace browser_actuator {
namespace {

using ::testing::ElementsAreArray;

constexpr std::string_view kClientId = "client-id-1";
constexpr std::string_view kOtherClientId = "client-id-2";
constexpr std::string_view kKeychainAccount =
    "test.local-actuation.0123abcd/Default";
constexpr auto kKeyset1 = std::to_array<uint8_t>({0x08, 0x01, 0x02, 0x03});
constexpr auto kKeyset2 = std::to_array<uint8_t>({0x08, 0x09, 0x0a, 0x0b});
constexpr auto kSignature1 = std::to_array<uint8_t>({0x30, 0x06, 0xaa, 0xbb});
constexpr auto kSignature2 = std::to_array<uint8_t>({0x30, 0x06, 0xcc, 0xdd});

std::unique_ptr<syncer::DeviceInfo> MakeDeviceInfo(
    std::string_view guid,
    base::span<const uint8_t> keyset = {}) {
  syncer::TestDeviceInfoBuilder builder(syncer::DeviceInfo::OsType::kMac);
  builder.WithGuid(std::string(guid));
  if (!keyset.empty()) {
    builder.WithBrowserActuatorInfo(syncer::DeviceInfo::BrowserActuatorInfo{
        .colocation_serialized_tink_keyset = base::ToVector(keyset)});
  }
  return builder.Build();
}

class TestLocalDeviceInfoProvider : public syncer::LocalDeviceInfoProvider {
 public:
  TestLocalDeviceInfoProvider() = default;
  ~TestLocalDeviceInfoProvider() override = default;

  version_info::Channel GetChannel() const override {
    return version_info::Channel::UNKNOWN;
  }

  const syncer::DeviceInfo* GetLocalDeviceInfo() const override {
    return device_info_.get();
  }

  base::CallbackListSubscription RegisterOnInitializedCallback(
      const base::RepeatingClosure& callback) override {
    return initialized_callbacks_.Add(callback);
  }

  void SetReady(std::string_view guid,
                base::span<const uint8_t> keyset = kKeyset1) {
    const bool was_ready = device_info_ != nullptr;
    device_info_ = MakeDeviceInfo(guid, keyset);
    if (!was_ready) {
      initialized_callbacks_.Notify();
    }
  }

  void SetDeviceState(std::string_view guid, base::span<const uint8_t> keyset) {
    device_info_ = MakeDeviceInfo(guid, keyset);
  }

  void ClearLocalDeviceInfo() { device_info_.reset(); }

 private:
  std::unique_ptr<syncer::DeviceInfo> device_info_;
  base::RepeatingClosureList initialized_callbacks_;
};

class TestDeviceInfoSyncService : public syncer::DeviceInfoSyncService {
 public:
  TestDeviceInfoSyncService() = default;
  ~TestDeviceInfoSyncService() override = default;

  syncer::LocalDeviceInfoProvider* GetLocalDeviceInfoProvider() override {
    return &local_provider_;
  }

  syncer::DeviceInfoTracker* GetDeviceInfoTracker() override {
    return &tracker_;
  }

  base::WeakPtr<syncer::DataTypeControllerDelegate> GetControllerDelegate()
      override {
    return nullptr;
  }

  void RefreshLocalDeviceInfo() override { NotifyDeviceInfoChange(); }

  TestLocalDeviceInfoProvider& local_provider() { return local_provider_; }

  // `SetIsSyncingOverride()` notifies the tracker's observers.
  void NotifyDeviceInfoChange() { tracker_.SetIsSyncingOverride(true); }

 private:
  TestLocalDeviceInfoProvider local_provider_;
  syncer::FakeDeviceInfoTracker tracker_;
};

class ColocationProofServiceTest : public testing::Test {
 protected:
  ColocationProofServiceTest() {
    scoped_feature_list_.InitAndDisableFeature(
        network_time::kNetworkTimeServiceQuerying);

    network_time::NetworkTimeTracker::RegisterPrefs(
        local_state_prefs_.registry());

    auto tracker_clock = std::make_unique<base::SimpleTestClock>();
    tracker_clock->SetNow(task_environment_.GetMockClock()->Now());
    auto tracker_tick_clock = std::make_unique<base::SimpleTestTickClock>();
    network_time_tracker_ = std::make_unique<network_time::NetworkTimeTracker>(
        std::move(tracker_clock), std::move(tracker_tick_clock),
        &local_state_prefs_,
        /*url_loader_factory=*/nullptr,
        network_time::NetworkTimeTracker::FETCHES_ON_DEMAND_ONLY);
  }

  ~ColocationProofServiceTest() override {
    if (service_) {
      service_->Shutdown();
    }
  }

  FakeColocationProofSigner* CreateServiceWithDefaultKeys() {
    auto signer = std::make_unique<FakeColocationProofSigner>();
    signer->SetSigningKey(kKeyset1, kSignature1);
    return CreateService(std::move(signer));
  }

  FakeColocationProofSigner* CreateService(
      std::unique_ptr<FakeColocationProofSigner> signer) {
    FakeColocationProofSigner* raw_signer = signer.get();
    service_ = std::make_unique<ColocationProofService>(
        std::string(kKeychainAccount), &device_info_sync_service_,
        network_time_tracker_.get(), std::move(signer),
        task_environment_.GetMockClock());
    return raw_signer;
  }

  crypto::apple::FakeKeychainV2& keychain() {
    return *fake_keychain_.keychain();
  }

  // Returns the bytes of the proof stored under `kKeychainAccount`, if any.
  std::optional<std::string> ReadStoredProofBytes() {
    base::apple::ScopedCFTypeRef<CFStringRef> expected_account =
        base::SysUTF8ToCFStringRef(kKeychainAccount);
    base::apple::ScopedCFTypeRef<CFStringRef> expected_service =
        base::SysUTF8ToCFStringRef(kColocationProofKeychainService);

    for (const auto& item : keychain().items()) {
      CFDictionaryRef dict = item.get();
      CFStringRef account = base::apple::GetValueFromDictionary<CFStringRef>(
          dict, kSecAttrAccount);
      CFStringRef service = base::apple::GetValueFromDictionary<CFStringRef>(
          dict, kSecAttrService);
      if (account && service && CFEqual(account, expected_account.get()) &&
          CFEqual(service, expected_service.get())) {
        CFDataRef data =
            base::apple::GetValueFromDictionary<CFDataRef>(dict, kSecValueData);
        if (!data) {
          return std::nullopt;
        }
        return std::string(
            base::as_string_view(base::apple::CFDataToSpan(data)));
      }
    }
    return std::nullopt;
  }

  std::optional<ChromeColocationProof> ReadUnpackedProof() {
    std::optional<std::string> serialized_any = ReadStoredProofBytes();
    if (!serialized_any.has_value()) {
      return std::nullopt;
    }
    google::protobuf::Any any_proto;
    if (!any_proto.ParseFromString(*serialized_any) ||
        any_proto.type_url() !=
            "type.googleapis.com/browser_actuator.ChromeColocationProof") {
      return std::nullopt;
    }
    ChromeColocationProof proof;
    if (!proof.ParseFromString(any_proto.value())) {
      return std::nullopt;
    }
    return proof;
  }

  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  base::test::ScopedFeatureList scoped_feature_list_;
  crypto::apple::ScopedFakeKeychainV2 fake_keychain_{
      kLocalActuationKeychainAccessGroup};
  TestingPrefServiceSimple local_state_prefs_;
  std::unique_ptr<network_time::NetworkTimeTracker> network_time_tracker_;
  TestDeviceInfoSyncService device_info_sync_service_;
  std::unique_ptr<ColocationProofService> service_;
};

TEST_F(ColocationProofServiceTest, WritesNothingBeforeLocalDeviceInfoIsReady) {
  FakeColocationProofSigner* signer = CreateServiceWithDefaultKeys();
  task_environment_.RunUntilIdle();

  EXPECT_EQ(signer->ensure_key_published_call_count(), 0);
  EXPECT_EQ(signer->sign_call_count(), 0);
  EXPECT_TRUE(keychain().items().empty());

  const int64_t expected_seconds =
      task_environment_.GetMockClock()->Now().ToTimeT();
  device_info_sync_service_.local_provider().SetReady(kClientId);
  task_environment_.RunUntilIdle();

  EXPECT_EQ(signer->sign_call_count(), 1);
  EXPECT_EQ(signer->last_signed_payload(),
            base::ToVector(ColocationProofPayload(expected_seconds)));

  std::optional<ChromeColocationProof> proof = ReadUnpackedProof();
  ASSERT_TRUE(proof.has_value());
  EXPECT_EQ(proof->timestamp_seconds(), expected_seconds);
  EXPECT_THAT(base::as_byte_span(proof->signature()),
              ElementsAreArray(kSignature1));
}

TEST_F(ColocationProofServiceTest,
       WritesImmediatelyWhenLocalDeviceInfoAlreadyReadyAtStartup) {
  device_info_sync_service_.local_provider().SetReady(kClientId);
  FakeColocationProofSigner* signer = CreateServiceWithDefaultKeys();
  task_environment_.RunUntilIdle();

  EXPECT_EQ(signer->sign_call_count(), 1);
  ASSERT_TRUE(ReadUnpackedProof().has_value());
}

TEST_F(ColocationProofServiceTest,
       PublishesKeyAndWritesAfterDeviceInfoRefresh) {
  FakeColocationProofSigner* signer =
      CreateService(std::make_unique<FakeColocationProofSigner>());
  task_environment_.RunUntilIdle();

  // Without local `DeviceInfo`, nothing is signed and no key is requested.
  EXPECT_EQ(signer->ensure_key_published_call_count(), 0);
  EXPECT_EQ(signer->sign_call_count(), 0);

  // Becoming ready with no published keyset asks the signer to publish one
  // without signing.
  device_info_sync_service_.local_provider().SetReady(kClientId,
                                                      /*keyset=*/{});
  task_environment_.RunUntilIdle();
  EXPECT_EQ(signer->ensure_key_published_call_count(), 1);
  EXPECT_EQ(signer->sign_call_count(), 0);
  EXPECT_TRUE(keychain().items().empty());

  // Once the keyset is published in `DeviceInfo` and `OnDeviceInfoChange()`
  // fires, the proof is signed and written.
  signer->SetSigningKey(kKeyset1, kSignature1);
  device_info_sync_service_.local_provider().SetDeviceState(kClientId,
                                                            kKeyset1);
  device_info_sync_service_.NotifyDeviceInfoChange();
  task_environment_.RunUntilIdle();

  EXPECT_EQ(signer->sign_call_count(), 1);
  std::optional<ChromeColocationProof> proof = ReadUnpackedProof();
  ASSERT_TRUE(proof.has_value());
  EXPECT_THAT(base::as_byte_span(proof->signature()),
              ElementsAreArray(kSignature1));
}

TEST_F(ColocationProofServiceTest,
       HandlesSynchronousPublishInsideEnsureKeyPublished) {
  auto owned_signer = std::make_unique<FakeColocationProofSigner>();
  FakeColocationProofSigner* signer = owned_signer.get();
  signer->SetOnEnsureKeyPublished(base::BindLambdaForTesting([&] {
    signer->SetSigningKey(kKeyset1, kSignature1);
    device_info_sync_service_.local_provider().SetDeviceState(kClientId,
                                                              kKeyset1);
    device_info_sync_service_.RefreshLocalDeviceInfo();
  }));
  CreateService(std::move(owned_signer));

  device_info_sync_service_.local_provider().SetReady(kClientId,
                                                      /*keyset=*/{});
  task_environment_.RunUntilIdle();

  EXPECT_EQ(signer->ensure_key_published_call_count(), 1);
  EXPECT_EQ(signer->sign_call_count(), 1);
  ASSERT_TRUE(ReadUnpackedProof().has_value());
}

TEST_F(ColocationProofServiceTest, ClientIdChangeRewritesProofInPlace) {
  device_info_sync_service_.local_provider().SetReady(kClientId);
  FakeColocationProofSigner* signer = CreateServiceWithDefaultKeys();
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(ReadUnpackedProof().has_value());

  signer->SetSigningKey(kKeyset1, kSignature2);
  device_info_sync_service_.local_provider().SetDeviceState(kOtherClientId,
                                                            kKeyset1);
  device_info_sync_service_.NotifyDeviceInfoChange();
  task_environment_.RunUntilIdle();

  EXPECT_EQ(signer->sign_call_count(), 2);
  EXPECT_EQ(keychain().items().size(), 1u);
  std::optional<ChromeColocationProof> proof = ReadUnpackedProof();
  ASSERT_TRUE(proof.has_value());
  EXPECT_THAT(base::as_byte_span(proof->signature()),
              ElementsAreArray(kSignature2));
}

TEST_F(ColocationProofServiceTest,
       FailedWriteKeepsProofAndIsRedoneOnNextChange) {
  device_info_sync_service_.local_provider().SetReady(kClientId);
  FakeColocationProofSigner* signer = CreateServiceWithDefaultKeys();
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(ReadUnpackedProof().has_value());

  // The rewrite for the new client ID fails and leaves the first proof.
  keychain().set_item_update_result(errSecMissingEntitlement);
  signer->SetSigningKey(kKeyset1, kSignature2);
  device_info_sync_service_.local_provider().SetDeviceState(kOtherClientId,
                                                            kKeyset1);
  device_info_sync_service_.NotifyDeviceInfoChange();
  task_environment_.RunUntilIdle();
  ASSERT_EQ(signer->sign_call_count(), 2);
  std::optional<ChromeColocationProof> proof = ReadUnpackedProof();
  ASSERT_TRUE(proof.has_value());
  EXPECT_THAT(base::as_byte_span(proof->signature()),
              ElementsAreArray(kSignature1));

  // The failed write isn't recorded as written, so the next notification
  // writes again.
  keychain().set_item_update_result(noErr);
  device_info_sync_service_.NotifyDeviceInfoChange();
  task_environment_.RunUntilIdle();
  EXPECT_EQ(signer->sign_call_count(), 3);
  proof = ReadUnpackedProof();
  ASSERT_TRUE(proof.has_value());
  EXPECT_THAT(base::as_byte_span(proof->signature()),
              ElementsAreArray(kSignature2));
}

TEST_F(ColocationProofServiceTest, OlderFailedWriteDoesNotHideNewerProof) {
  auto owned_signer = std::make_unique<FakeColocationProofSigner>();
  owned_signer->SetDeferSign(true);
  FakeColocationProofSigner* signer = CreateService(std::move(owned_signer));
  device_info_sync_service_.local_provider().SetReady(kClientId);
  signer->ResolvePendingSign(0,
                             ColocationSignature(base::ToVector(kKeyset1),
                                                 base::ToVector(kSignature1)));
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(ReadUnpackedProof().has_value());

  // Write 1, for the new client ID, is queued and will fail.
  keychain().set_item_update_result(errSecMissingEntitlement);
  device_info_sync_service_.local_provider().SetDeviceState(kOtherClientId,
                                                            kKeyset1);
  device_info_sync_service_.NotifyDeviceInfoChange();
  signer->ResolvePendingSign(1,
                             ColocationSignature(base::ToVector(kKeyset1),
                                                 base::ToVector(kSignature1)));

  // Write 2, for the same client ID with a new key, is queued behind it and
  // succeeds.
  device_info_sync_service_.local_provider().SetDeviceState(kOtherClientId,
                                                            kKeyset2);
  device_info_sync_service_.NotifyDeviceInfoChange();
  service_->PostKeychainTaskForTesting(base::BindLambdaForTesting(
      [&] { keychain().set_item_update_result(noErr); }));
  signer->ResolvePendingSign(2,
                             ColocationSignature(base::ToVector(kKeyset2),
                                                 base::ToVector(kSignature2)));
  task_environment_.RunUntilIdle();

  std::optional<ChromeColocationProof> proof = ReadUnpackedProof();
  ASSERT_TRUE(proof.has_value());
  EXPECT_THAT(base::as_byte_span(proof->signature()),
              ElementsAreArray(kSignature2));

  // Write 2 is recorded as written, so an unchanged notification doesn't sign
  // again.
  device_info_sync_service_.NotifyDeviceInfoChange();
  EXPECT_EQ(signer->deferred_sign_count(), 3u);
}

TEST_F(ColocationProofServiceTest, HandlesNetworkTimeTrackerDestroyedFirst) {
  device_info_sync_service_.local_provider().SetReady(kClientId);
  FakeColocationProofSigner* signer = CreateServiceWithDefaultKeys();
  task_environment_.RunUntilIdle();

  // At browser shutdown the tracker is destroyed before profile services.
  network_time_tracker_.reset();
  signer->SetSigningKey(kKeyset2, kSignature2);
  device_info_sync_service_.local_provider().SetDeviceState(kClientId,
                                                            kKeyset2);
  device_info_sync_service_.NotifyDeviceInfoChange();
  task_environment_.RunUntilIdle();

  std::optional<ChromeColocationProof> proof = ReadUnpackedProof();
  ASSERT_TRUE(proof.has_value());
  EXPECT_EQ(proof->timestamp_seconds(),
            task_environment_.GetMockClock()->Now().ToTimeT());
}

TEST_F(ColocationProofServiceTest, PublishedKeyChangeRewritesProof) {
  device_info_sync_service_.local_provider().SetReady(kClientId);
  FakeColocationProofSigner* signer = CreateServiceWithDefaultKeys();
  task_environment_.RunUntilIdle();
  ASSERT_EQ(signer->sign_call_count(), 1);

  // Unchanged (guid, key) notifications do not rewrite.
  device_info_sync_service_.NotifyDeviceInfoChange();
  task_environment_.RunUntilIdle();
  EXPECT_EQ(signer->sign_call_count(), 1);

  // Changing the published key triggers a rewrite with the new key's signature.
  signer->SetSigningKey(kKeyset2, kSignature2);
  device_info_sync_service_.local_provider().SetDeviceState(kClientId,
                                                            kKeyset2);
  device_info_sync_service_.NotifyDeviceInfoChange();
  task_environment_.RunUntilIdle();

  EXPECT_EQ(signer->sign_call_count(), 2);
  std::optional<ChromeColocationProof> proof = ReadUnpackedProof();
  ASSERT_TRUE(proof.has_value());
  EXPECT_THAT(base::as_byte_span(proof->signature()),
              ElementsAreArray(kSignature2));
}

TEST_F(ColocationProofServiceTest,
       DoesNotWriteWhenSigningKeyDiffersFromPublishedKey) {
  auto signer = std::make_unique<FakeColocationProofSigner>();
  signer->SetSigningKey(kKeyset2, kSignature2);
  FakeColocationProofSigner* raw_signer = CreateService(std::move(signer));

  device_info_sync_service_.local_provider().SetReady(kClientId, kKeyset1);
  task_environment_.RunUntilIdle();

  EXPECT_EQ(raw_signer->sign_call_count(), 1);
  EXPECT_TRUE(keychain().items().empty());
}

TEST_F(ColocationProofServiceTest,
       DoesNotWriteOrCrashWhenSignerReturnsNullopt) {
  auto signer = std::make_unique<FakeColocationProofSigner>();
  signer->SetReturnNullopt(true);
  FakeColocationProofSigner* raw_signer = CreateService(std::move(signer));

  device_info_sync_service_.local_provider().SetReady(kClientId, kKeyset1);
  task_environment_.RunUntilIdle();

  EXPECT_EQ(raw_signer->sign_call_count(), 1);
  EXPECT_TRUE(keychain().items().empty());
}

TEST_F(ColocationProofServiceTest, DropsStaleInFlightSignCallback) {
  auto signer = std::make_unique<FakeColocationProofSigner>();
  signer->SetDeferSign(true);
  FakeColocationProofSigner* raw_signer = CreateService(std::move(signer));

  device_info_sync_service_.local_provider().SetReady(kClientId, kKeyset1);
  ASSERT_EQ(raw_signer->deferred_sign_count(), 1u);

  // Switch to `kKeyset2` and back to `kKeyset1` while sign 0 is still pending,
  // so sign 0 and sign 2 have the same `(guid, published_at_start)` and only
  // `sign_generation_` distinguishes them.
  device_info_sync_service_.local_provider().SetDeviceState(kClientId,
                                                            kKeyset2);
  device_info_sync_service_.NotifyDeviceInfoChange();
  device_info_sync_service_.local_provider().SetDeviceState(kClientId,
                                                            kKeyset1);
  device_info_sync_service_.NotifyDeviceInfoChange();
  ASSERT_EQ(raw_signer->deferred_sign_count(), 3u);

  // Resolving sign 2 first writes `kSignature2`, and resolving stale sign 0
  // afterwards does not overwrite it with `kSignature1`.
  raw_signer->ResolvePendingSign(
      2, ColocationSignature(base::ToVector(kKeyset1),
                             base::ToVector(kSignature2)));
  task_environment_.RunUntilIdle();
  raw_signer->ResolvePendingSign(
      0, ColocationSignature(base::ToVector(kKeyset1),
                             base::ToVector(kSignature1)));
  task_environment_.RunUntilIdle();

  std::optional<ChromeColocationProof> proof = ReadUnpackedProof();
  ASSERT_TRUE(proof.has_value());
  EXPECT_THAT(base::as_byte_span(proof->signature()),
              ElementsAreArray(kSignature2));
}

TEST_F(ColocationProofServiceTest, RevertWhileWriteIsPendingRewritesProof) {
  auto owned_signer = std::make_unique<FakeColocationProofSigner>();
  owned_signer->SetDeferSign(true);
  FakeColocationProofSigner* signer = CreateService(std::move(owned_signer));
  device_info_sync_service_.local_provider().SetReady(kClientId);
  signer->ResolvePendingSign(0,
                             ColocationSignature(base::ToVector(kKeyset1),
                                                 base::ToVector(kSignature1)));
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(ReadUnpackedProof().has_value());

  // Switch to a new client ID and post its write.
  device_info_sync_service_.local_provider().SetDeviceState(kOtherClientId,
                                                            kKeyset1);
  device_info_sync_service_.NotifyDeviceInfoChange();
  signer->ResolvePendingSign(1,
                             ColocationSignature(base::ToVector(kKeyset1),
                                                 base::ToVector(kSignature1)));

  // Switch back before that write replies. The first client ID is signed
  // again.
  device_info_sync_service_.local_provider().SetDeviceState(kClientId,
                                                            kKeyset1);
  device_info_sync_service_.NotifyDeviceInfoChange();
  ASSERT_EQ(signer->deferred_sign_count(), 3u);
  signer->ResolvePendingSign(2,
                             ColocationSignature(base::ToVector(kKeyset1),
                                                 base::ToVector(kSignature2)));
  task_environment_.RunUntilIdle();

  std::optional<ChromeColocationProof> proof = ReadUnpackedProof();
  ASSERT_TRUE(proof.has_value());
  EXPECT_THAT(base::as_byte_span(proof->signature()),
              ElementsAreArray(kSignature2));
}

TEST_F(ColocationProofServiceTest, FailedRevertKeepsEarlierSuccessfulWrite) {
  auto owned_signer = std::make_unique<FakeColocationProofSigner>();
  owned_signer->SetDeferSign(true);
  FakeColocationProofSigner* signer = CreateService(std::move(owned_signer));
  device_info_sync_service_.local_provider().SetReady(kClientId);
  signer->ResolvePendingSign(0,
                             ColocationSignature(base::ToVector(kKeyset1),
                                                 base::ToVector(kSignature1)));
  task_environment_.RunUntilIdle();
  ASSERT_TRUE(ReadUnpackedProof().has_value());

  // Write 1, for a new client ID, is queued and will succeed.
  device_info_sync_service_.local_provider().SetDeviceState(kOtherClientId,
                                                            kKeyset1);
  device_info_sync_service_.NotifyDeviceInfoChange();
  signer->ResolvePendingSign(1,
                             ColocationSignature(base::ToVector(kKeyset1),
                                                 base::ToVector(kSignature2)));

  // Write 2, back to the first client ID, is queued behind it and fails.
  service_->PostKeychainTaskForTesting(base::BindLambdaForTesting(
      [&] { keychain().set_item_update_result(errSecMissingEntitlement); }));
  device_info_sync_service_.local_provider().SetDeviceState(kClientId,
                                                            kKeyset1);
  device_info_sync_service_.NotifyDeviceInfoChange();
  ASSERT_EQ(signer->deferred_sign_count(), 3u);
  signer->ResolvePendingSign(2,
                             ColocationSignature(base::ToVector(kKeyset1),
                                                 base::ToVector(kSignature1)));
  task_environment_.RunUntilIdle();
  keychain().set_item_update_result(noErr);

  // The Keychain holds write 1's proof, so the first client ID is not
  // considered written and the next notification signs for it again.
  std::optional<ChromeColocationProof> proof = ReadUnpackedProof();
  ASSERT_TRUE(proof.has_value());
  EXPECT_THAT(base::as_byte_span(proof->signature()),
              ElementsAreArray(kSignature2));
  device_info_sync_service_.NotifyDeviceInfoChange();
  EXPECT_EQ(signer->deferred_sign_count(), 4u);
}

TEST_F(ColocationProofServiceTest, LosingLocalDeviceInfoDropsPendingSign) {
  auto owned_signer = std::make_unique<FakeColocationProofSigner>();
  owned_signer->SetDeferSign(true);
  FakeColocationProofSigner* signer = CreateService(std::move(owned_signer));
  device_info_sync_service_.local_provider().SetReady(kClientId, kKeyset1);
  ASSERT_EQ(signer->deferred_sign_count(), 1u);

  device_info_sync_service_.local_provider().ClearLocalDeviceInfo();
  device_info_sync_service_.NotifyDeviceInfoChange();

  // The same device info coming back starts a new sign instead of waiting on
  // the dropped one.
  device_info_sync_service_.local_provider().SetDeviceState(kClientId,
                                                            kKeyset1);
  device_info_sync_service_.NotifyDeviceInfoChange();
  ASSERT_EQ(signer->deferred_sign_count(), 2u);

  signer->ResolvePendingSign(0,
                             ColocationSignature(base::ToVector(kKeyset1),
                                                 base::ToVector(kSignature1)));
  task_environment_.RunUntilIdle();
  EXPECT_FALSE(ReadUnpackedProof().has_value());

  signer->ResolvePendingSign(1,
                             ColocationSignature(base::ToVector(kKeyset1),
                                                 base::ToVector(kSignature2)));
  task_environment_.RunUntilIdle();
  std::optional<ChromeColocationProof> proof = ReadUnpackedProof();
  ASSERT_TRUE(proof.has_value());
  EXPECT_THAT(base::as_byte_span(proof->signature()),
              ElementsAreArray(kSignature2));
}

TEST_F(ColocationProofServiceTest,
       SerializesKeychainWritesAcrossProfileReload) {
  device_info_sync_service_.local_provider().SetReady(kClientId, kKeyset1);
  CreateServiceWithDefaultKeys();

  std::vector<int> execution_order;
  service_->PostKeychainTaskForTesting(
      base::BindLambdaForTesting([&] { execution_order.push_back(1); }));

  // Unload the profile before queued Keychain tasks run, then reload it with a
  // new service instance for the same `kKeychainAccount`.
  service_->Shutdown();
  service_.reset();

  auto reloaded_signer = std::make_unique<FakeColocationProofSigner>();
  reloaded_signer->SetSigningKey(kKeyset2, kSignature2);
  device_info_sync_service_.local_provider().SetDeviceState(kClientId,
                                                            kKeyset2);
  CreateService(std::move(reloaded_signer));
  service_->PostKeychainTaskForTesting(
      base::BindLambdaForTesting([&] { execution_order.push_back(2); }));
  task_environment_.RunUntilIdle();

  EXPECT_THAT(execution_order, ElementsAreArray({1, 2}));
  std::optional<ChromeColocationProof> proof = ReadUnpackedProof();
  ASSERT_TRUE(proof.has_value());
  EXPECT_THAT(base::as_byte_span(proof->signature()),
              ElementsAreArray(kSignature2));
}

}  // namespace
}  // namespace browser_actuator
