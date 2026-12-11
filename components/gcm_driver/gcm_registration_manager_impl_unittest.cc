// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/gcm_driver/gcm_registration_manager_impl.h"

#include <memory>
#include <optional>
#include <string>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_clock.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/fcm/engine/checkin_info.h"
#include "components/fcm/engine/chrome_build_info.h"
#include "components/fcm/engine/fcm_stats_recorder_impl.h"
#include "components/gcm_driver/fake_gcm_client.h"
#include "components/gcm_driver/registration_info.h"
#include "google_apis/gcm/base/gcm_features.h"
#include "google_apis/gcm/engine/fake_gcm_store.h"
#include "google_apis/gcm/engine/gservices_settings.h"
#include "google_apis/gcm/engine/registration_request.h"
#include "services/network/public/cpp/weak_wrapper_shared_url_loader_factory.h"
#include "services/network/test/test_url_loader_factory.h"
#include "services/network/test/test_utils.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace gcm {
namespace {

using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;
using ::testing::Not;
using ::testing::Optional;
using ::testing::Pair;
using ::testing::UnorderedElementsAre;

constexpr uint64_t kDeviceAndroidId = 54321;
constexpr uint64_t kDeviceSecurityToken = 12345;
constexpr char kChromeVersion[] = "45.0.0.1";
constexpr char kProductCategoryForSubtypes[] = "com.chrome.macosx";
// Valid 32-character [a-p] Chrome extension ID (passes
// `crx_file::id_util::IdIsValid()`, which skips subtypes for Instance ID).
constexpr char kExtensionAppId[] = "abcdefghijklmnopabcdefghijklmnop";
constexpr char kTestAppId[] = "test_app_id";
constexpr char kTestAppId2[] = "test_app_id_2";
constexpr char kDeprecatedAppId[] = "com.google.android.gms";
constexpr char kSenderId[] = "sender_1";
constexpr char kSenderId2[] = "sender_2";
constexpr char kScope[] = "GCM";
constexpr char kRegistrationId[] = "reg_id_1";
constexpr char kInstanceId[] = "iid_1";
constexpr char kExtraData[] = "extra_1";
constexpr char kRegisterUrl[] =
    "https://android.clients.google.com/c2dm/register3";

fcm::ChromeBuildInfo CreateChromeBuildInfo() {
  fcm::ChromeBuildInfo info;
  info.version = kChromeVersion;
  info.product_category_for_subtypes = kProductCategoryForSubtypes;
  return info;
}

scoped_refptr<GCMRegistrationInfo> CreateGCMRegistrationInfo(
    const std::string& app_id,
    const std::vector<std::string>& sender_ids) {
  auto info = base::MakeRefCounted<GCMRegistrationInfo>();
  info->app_id = app_id;
  info->sender_ids = sender_ids;
  return info;
}

scoped_refptr<InstanceIDTokenInfo> CreateInstanceIDTokenInfo(
    const std::string& app_id,
    const std::string& authorized_entity,
    const std::string& scope) {
  auto info = base::MakeRefCounted<InstanceIDTokenInfo>();
  info->app_id = app_id;
  info->authorized_entity = authorized_entity;
  info->scope = scope;
  return info;
}

class GCMRegistrationManagerImplTest : public testing::Test {
 public:
  GCMRegistrationManagerImplTest() {
    clock_.SetNow(base::Time::Now());
    gcm_client_.set_device_checkin_info(
        fcm::CheckinInfo(kDeviceAndroidId, kDeviceSecurityToken));
    registration_manager_ = CreateRegistrationManager();
    registration_manager_->OnStoreLoaded(GCMStore::LoadResult());
  }

  FakeGCMClient& gcm_client() { return gcm_client_; }
  FakeGCMStore& gcm_store() { return gcm_store_; }
  base::SimpleTestClock& clock() { return clock_; }
  network::TestURLLoaderFactory& url_loader_factory() {
    return test_url_loader_factory_;
  }
  GCMRegistrationManagerImpl& registration_manager() {
    return *registration_manager_;
  }

  std::unique_ptr<GCMRegistrationManagerImpl> CreateRegistrationManager() {
    return std::make_unique<GCMRegistrationManagerImpl>(
        gcm_client_, gcm_store_, clock_, CreateChromeBuildInfo(),
        base::MakeRefCounted<network::WeakWrapperSharedURLLoaderFactory>(
            &test_url_loader_factory_),
        base::SingleThreadTaskRunner::GetCurrentDefault(), recorder_);
  }

  void RegisterToken(scoped_refptr<InstanceIDTokenInfo> token_info,
                     const std::string& token) {
    base::test::TestFuture<const std::string&, GCMClient::Result> future;
    registration_manager_->GetToken(std::move(token_info),
                                    future.GetCallback());
    ASSERT_TRUE(test_url_loader_factory_.SimulateResponseForPendingRequest(
        kRegisterUrl, base::StrCat({"token=", token})));
    const auto& [returned_token, result] = future.Get();
    ASSERT_EQ(result, GCMClient::SUCCESS);
    ASSERT_EQ(returned_token, token);
  }

 private:
  base::test::SingleThreadTaskEnvironment task_environment_;
  FakeGCMClient gcm_client_{base::SingleThreadTaskRunner::GetCurrentDefault(),
                            base::SingleThreadTaskRunner::GetCurrentDefault()};
  FakeGCMStore gcm_store_;
  base::SimpleTestClock clock_;
  fcm::FcmStatsRecorderImpl recorder_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<GCMRegistrationManagerImpl> registration_manager_;
};

TEST_F(GCMRegistrationManagerImplTest, AddAndGetInstanceIDData) {
  registration_manager().AddInstanceIDData(kTestAppId, kInstanceId, kExtraData);

  EXPECT_THAT(registration_manager().GetInstanceIDData(kTestAppId),
              Pair(kInstanceId, kExtraData));
  EXPECT_THAT(gcm_store().instance_id_data(),
              UnorderedElementsAre(Pair(kTestAppId, "iid_1,extra_1")));
}

TEST_F(GCMRegistrationManagerImplTest, RemoveInstanceIDData) {
  registration_manager().AddInstanceIDData(kTestAppId, kInstanceId, kExtraData);
  registration_manager().AddInstanceIDData(kTestAppId2, "iid_2", "extra_2");

  ASSERT_THAT(registration_manager().GetInstanceIDData(kTestAppId),
              Pair(kInstanceId, kExtraData));

  registration_manager().RemoveInstanceIDData(kTestAppId);
  registration_manager().RemoveInstanceIDData("non_existent_app");

  EXPECT_THAT(registration_manager().GetInstanceIDData(kTestAppId),
              Pair(IsEmpty(), IsEmpty()));
  EXPECT_THAT(registration_manager().GetInstanceIDData(kTestAppId2),
              Pair("iid_2", "extra_2"));
  EXPECT_THAT(gcm_store().instance_id_data(),
              UnorderedElementsAre(Pair(kTestAppId2, "iid_2,extra_2")));
}

TEST_F(GCMRegistrationManagerImplTest, OnStoreLoaded) {
  registration_manager().AddInstanceIDData(kTestAppId, "old_iid", "old_extra");
  registration_manager().AddInstanceIDData("stale_app_id", "stale_iid",
                                           "stale_extra");

  scoped_refptr<GCMRegistrationInfo> gcm_info =
      CreateGCMRegistrationInfo(kTestAppId, {kSenderId});
  GCMStore::LoadResult load_result;
  load_result.device_android_id = kDeviceAndroidId;
  load_result.device_security_token = kDeviceSecurityToken;
  load_result.registrations[gcm_info->GetSerializedKey()] =
      gcm_info->GetSerializedValue(kRegistrationId);
  load_result.instance_id_data[kTestAppId] = "iid_1,extra,with,comma";
  load_result.instance_id_data[kTestAppId2] = "iid_2,extra_2";
  // Malformed entries without a comma or with empty fields should be ignored.
  load_result.instance_id_data["malformed"] = "malformed_without_comma";
  load_result.instance_id_data["empty_iid"] = ",extra";
  load_result.instance_id_data["empty_extra"] = "iid,";
  load_result.instance_id_data["both_empty"] = ",";
  load_result.instance_id_data["empty_string"] = "";

  ASSERT_FALSE(gcm_client().started());
  ASSERT_THAT(registration_manager().GetRegisteredAppIds(), IsEmpty());

  registration_manager().OnStoreLoaded(load_result);

  EXPECT_TRUE(gcm_client().started());
  EXPECT_THAT(registration_manager().GetRegisteredAppIds(),
              ElementsAre(kTestAppId));

  EXPECT_THAT(registration_manager().GetInstanceIDData(kTestAppId),
              Pair(kInstanceId, "extra,with,comma"));
  EXPECT_THAT(registration_manager().GetInstanceIDData(kTestAppId2),
              Pair("iid_2", "extra_2"));
  EXPECT_THAT(registration_manager().GetInstanceIDData("stale_app_id"),
              Pair(IsEmpty(), IsEmpty()));
  EXPECT_THAT(registration_manager().GetInstanceIDData("malformed"),
              Pair(IsEmpty(), IsEmpty()));
  EXPECT_THAT(registration_manager().GetInstanceIDData("empty_iid"),
              Pair(IsEmpty(), IsEmpty()));
  EXPECT_THAT(registration_manager().GetInstanceIDData("empty_extra"),
              Pair(IsEmpty(), IsEmpty()));
  EXPECT_THAT(registration_manager().GetInstanceIDData("both_empty"),
              Pair(IsEmpty(), IsEmpty()));
  EXPECT_THAT(registration_manager().GetInstanceIDData("empty_string"),
              Pair(IsEmpty(), IsEmpty()));
}

TEST_F(GCMRegistrationManagerImplTest,
       OnStoreLoadedWithoutRegistrationsDoesNotStartClient) {
  GCMStore::LoadResult load_result;
  load_result.device_android_id = kDeviceAndroidId;
  load_result.device_security_token = kDeviceSecurityToken;
  load_result.instance_id_data[kTestAppId] = "iid_1,extra_1";

  registration_manager().OnStoreLoaded(load_result);

  EXPECT_FALSE(gcm_client().started());
  EXPECT_THAT(registration_manager().GetRegisteredAppIds(), IsEmpty());
}

TEST_F(GCMRegistrationManagerImplTest, ValidateRegistration) {
  scoped_refptr<GCMRegistrationInfo> gcm_info =
      CreateGCMRegistrationInfo(kTestAppId, {kSenderId});
  GCMStore::LoadResult load_result;
  load_result.registrations[gcm_info->GetSerializedKey()] =
      gcm_info->GetSerializedValue(kRegistrationId);
  registration_manager().OnStoreLoaded(load_result);

  EXPECT_TRUE(
      registration_manager().ValidateRegistration(gcm_info, kRegistrationId));
  EXPECT_FALSE(registration_manager().ValidateRegistration(gcm_info, "wrong"));
  EXPECT_FALSE(registration_manager().ValidateRegistration(
      CreateGCMRegistrationInfo(kTestAppId, {kSenderId2}), kRegistrationId));
  EXPECT_FALSE(registration_manager().ValidateRegistration(
      CreateGCMRegistrationInfo(kTestAppId2, {kSenderId}), kRegistrationId));
}

TEST_F(GCMRegistrationManagerImplTest, OnStoreLoadedRemovesDeprecatedData) {
  base::test::ScopedFeatureList feature_list(
      features::kGCMRemoveDeprecatedStoreData);
  scoped_refptr<GCMRegistrationInfo> deprecated_info =
      CreateGCMRegistrationInfo(kDeprecatedAppId, {kSenderId});
  gcm_store().AddRegistration(
      deprecated_info->GetSerializedKey(),
      deprecated_info->GetSerializedValue(kRegistrationId), base::DoNothing());

  GCMStore::LoadResult load_result;
  load_result.registrations = gcm_store().registrations();
  registration_manager().OnStoreLoaded(load_result);

  EXPECT_FALSE(gcm_client().started());
  EXPECT_THAT(registration_manager().GetRegisteredAppIds(), IsEmpty());
  EXPECT_THAT(gcm_store().registrations(), IsEmpty());
}

TEST_F(GCMRegistrationManagerImplTest,
       OnStoreLoadedRetainsDeprecatedDataWhenFeatureDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kGCMRemoveDeprecatedStoreData);
  scoped_refptr<GCMRegistrationInfo> deprecated_info =
      CreateGCMRegistrationInfo(kDeprecatedAppId, {kSenderId});
  gcm_store().AddRegistration(
      deprecated_info->GetSerializedKey(),
      deprecated_info->GetSerializedValue(kRegistrationId), base::DoNothing());

  GCMStore::LoadResult load_result;
  load_result.registrations = gcm_store().registrations();
  registration_manager().OnStoreLoaded(load_result);

  EXPECT_TRUE(gcm_client().started());
  EXPECT_THAT(registration_manager().GetRegisteredAppIds(),
              ElementsAre(kDeprecatedAppId));
  EXPECT_THAT(gcm_store().registrations(),
              UnorderedElementsAre(
                  Pair(deprecated_info->GetSerializedKey(),
                       deprecated_info->GetSerializedValue(kRegistrationId))));
}

TEST(RegistrationInfoTest, SerializeAndDeserializeGCMRegistrationInfo) {
  scoped_refptr<GCMRegistrationInfo> gcm_info =
      CreateGCMRegistrationInfo(kExtensionAppId, {kSenderId, kSenderId2});
  gcm_info->last_validated = base::Time::FromSecondsSinceUnixEpoch(1700000000);

  auto deserialized_info = base::MakeRefCounted<GCMRegistrationInfo>();
  std::string deserialized_registration_id;
  ASSERT_TRUE(deserialized_info->Deserialize(
      gcm_info->GetSerializedKey(),
      gcm_info->GetSerializedValue(kRegistrationId),
      &deserialized_registration_id));

  EXPECT_EQ(deserialized_info->app_id, gcm_info->app_id);
  EXPECT_EQ(deserialized_info->sender_ids, gcm_info->sender_ids);
  EXPECT_EQ(deserialized_info->last_validated, gcm_info->last_validated);
  EXPECT_EQ(deserialized_registration_id, kRegistrationId);
}

TEST(RegistrationInfoTest, SerializeAndDeserializeInstanceIDTokenInfo) {
  scoped_refptr<InstanceIDTokenInfo> instance_id_info =
      CreateInstanceIDTokenInfo(kExtensionAppId, kSenderId2, kScope);
  instance_id_info->last_validated =
      base::Time::FromSecondsSinceUnixEpoch(1700000123);

  auto deserialized_info = base::MakeRefCounted<InstanceIDTokenInfo>();
  std::string deserialized_registration_id;
  ASSERT_TRUE(deserialized_info->Deserialize(
      instance_id_info->GetSerializedKey(),
      instance_id_info->GetSerializedValue(kRegistrationId),
      &deserialized_registration_id));

  EXPECT_EQ(deserialized_info->app_id, instance_id_info->app_id);
  EXPECT_EQ(deserialized_info->last_validated,
            instance_id_info->last_validated);
  EXPECT_EQ(deserialized_info->authorized_entity,
            instance_id_info->authorized_entity);
  EXPECT_EQ(deserialized_info->scope, instance_id_info->scope);
  EXPECT_EQ(deserialized_registration_id, kRegistrationId);
}

TEST_F(GCMRegistrationManagerImplTest, GetCachedRegistrationId) {
  scoped_refptr<GCMRegistrationInfo> gcm_info =
      CreateGCMRegistrationInfo(kTestAppId, {kSenderId});
  gcm_info->last_validated = clock().Now();

  EXPECT_EQ(std::nullopt,
            registration_manager().GetCachedRegistrationId(gcm_info));

  GCMStore::LoadResult load_result;
  load_result.registrations[gcm_info->GetSerializedKey()] =
      gcm_info->GetSerializedValue(kRegistrationId);
  registration_manager().OnStoreLoaded(load_result);

  clock().Advance(base::Days(1));
  EXPECT_THAT(registration_manager().GetCachedRegistrationId(gcm_info),
              Optional(std::string(kRegistrationId)));

  // Mismatched sender IDs should not return the cached registration ID.
  EXPECT_EQ(std::nullopt,
            registration_manager().GetCachedRegistrationId(
                CreateGCMRegistrationInfo(kTestAppId, {kSenderId2})));

  // Stale registration (>= 7 days old) should return nullopt.
  clock().Advance(base::Days(7));
  EXPECT_EQ(std::nullopt,
            registration_manager().GetCachedRegistrationId(gcm_info));
}

TEST_F(GCMRegistrationManagerImplTest, OnRegisterCompletedSuccess) {
  scoped_refptr<GCMRegistrationInfo> gcm_info =
      CreateGCMRegistrationInfo(kTestAppId, {kSenderId});
  registration_manager().AddPendingRegistrationRequest(gcm_info,
                                                       /*request=*/nullptr);

  base::test::TestFuture<const std::string&, GCMClient::Result> future;
  registration_manager().OnRegisterCompleted(gcm_info, future.GetCallback(),
                                             RegistrationRequest::SUCCESS,
                                             kRegistrationId);

  const auto& [registration_id, result] = future.Get();
  EXPECT_EQ(registration_id, kRegistrationId);
  EXPECT_EQ(result, GCMClient::SUCCESS);
  EXPECT_TRUE(
      registration_manager().ValidateRegistration(gcm_info, kRegistrationId));
  EXPECT_THAT(registration_manager().GetCachedRegistrationId(gcm_info),
              Optional(std::string(kRegistrationId)));
  EXPECT_THAT(gcm_store().registrations(),
              UnorderedElementsAre(
                  Pair(gcm_info->GetSerializedKey(),
                       gcm_info->GetSerializedValue(kRegistrationId))));
}

TEST_F(GCMRegistrationManagerImplTest, OnRegisterCompletedReplacesSenderIds) {
  scoped_refptr<GCMRegistrationInfo> initial_info =
      CreateGCMRegistrationInfo(kTestAppId, {kSenderId});
  registration_manager().AddPendingRegistrationRequest(initial_info,
                                                       /*request=*/nullptr);
  base::test::TestFuture<const std::string&, GCMClient::Result> initial_future;
  registration_manager().OnRegisterCompleted(
      initial_info, initial_future.GetCallback(), RegistrationRequest::SUCCESS,
      kRegistrationId);
  const auto& [initial_id, initial_result] = initial_future.Get();
  ASSERT_EQ(initial_result, GCMClient::SUCCESS);

  // Re-registering the same `app_id` with a new sender list must replace the
  // cached map key so `sender_ids` is updated.
  scoped_refptr<GCMRegistrationInfo> updated_info =
      CreateGCMRegistrationInfo(kTestAppId, {kSenderId2});
  registration_manager().AddPendingRegistrationRequest(updated_info,
                                                       /*request=*/nullptr);
  base::test::TestFuture<const std::string&, GCMClient::Result> updated_future;
  registration_manager().OnRegisterCompleted(
      updated_info, updated_future.GetCallback(), RegistrationRequest::SUCCESS,
      "reg_id_2");

  const auto& [registration_id, result] = updated_future.Get();
  EXPECT_EQ(registration_id, "reg_id_2");
  EXPECT_EQ(result, GCMClient::SUCCESS);
  EXPECT_FALSE(registration_manager().ValidateRegistration(initial_info,
                                                           kRegistrationId));
  EXPECT_EQ(std::nullopt,
            registration_manager().GetCachedRegistrationId(initial_info));
  EXPECT_TRUE(
      registration_manager().ValidateRegistration(updated_info, "reg_id_2"));
  EXPECT_THAT(registration_manager().GetCachedRegistrationId(updated_info),
              Optional(std::string("reg_id_2")));
}

TEST_F(GCMRegistrationManagerImplTest, OnRegisterCompletedInvalidSender) {
  scoped_refptr<GCMRegistrationInfo> gcm_info =
      CreateGCMRegistrationInfo(kTestAppId, {kSenderId});
  registration_manager().AddPendingRegistrationRequest(gcm_info,
                                                       /*request=*/nullptr);

  base::test::TestFuture<const std::string&, GCMClient::Result> future;
  registration_manager().OnRegisterCompleted(
      gcm_info, future.GetCallback(), RegistrationRequest::INVALID_SENDER,
      std::string());

  const auto& [registration_id, result] = future.Get();
  EXPECT_THAT(registration_id, IsEmpty());
  EXPECT_EQ(result, GCMClient::INVALID_PARAMETER);
  EXPECT_THAT(registration_manager().GetRegisteredAppIds(), IsEmpty());
  EXPECT_THAT(gcm_store().registrations(), IsEmpty());
}

TEST_F(GCMRegistrationManagerImplTest, OnRegisterCompletedServerError) {
  scoped_refptr<GCMRegistrationInfo> gcm_info =
      CreateGCMRegistrationInfo(kTestAppId, {kSenderId});
  registration_manager().AddPendingRegistrationRequest(gcm_info,
                                                       /*request=*/nullptr);

  base::test::TestFuture<const std::string&, GCMClient::Result> future;
  registration_manager().OnRegisterCompleted(
      gcm_info, future.GetCallback(),
      RegistrationRequest::INTERNAL_SERVER_ERROR, std::string());

  const auto& [registration_id, result] = future.Get();
  EXPECT_THAT(registration_id, IsEmpty());
  EXPECT_EQ(result, GCMClient::SERVER_ERROR);
  EXPECT_THAT(registration_manager().GetRegisteredAppIds(), IsEmpty());
  EXPECT_THAT(gcm_store().registrations(), IsEmpty());
}

TEST_F(GCMRegistrationManagerImplTest,
       OnClientStoppedCancelsPendingRegistration) {
  scoped_refptr<GCMRegistrationInfo> gcm_info =
      CreateGCMRegistrationInfo(kTestAppId, {kSenderId});
  registration_manager().AddPendingRegistrationRequest(gcm_info,
                                                       /*request=*/nullptr);

  base::test::TestFuture<const std::string&, GCMClient::Result> future;
  RegistrationRequest::RegistrationCallback request_callback =
      base::BindOnce(&GCMRegistrationManagerImpl::OnRegisterCompleted,
                     registration_manager().GetPendingRequestWeakPtr(),
                     gcm_info, future.GetCallback());

  registration_manager().OnClientStopped();
  std::move(request_callback)
      .Run(RegistrationRequest::SUCCESS, kRegistrationId);

  EXPECT_FALSE(future.IsReady());
  EXPECT_THAT(registration_manager().GetRegisteredAppIds(), IsEmpty());
  EXPECT_THAT(gcm_store().registrations(), IsEmpty());
}

TEST_F(GCMRegistrationManagerImplTest, OnRegisterCompletedUntrackedRequest) {
  scoped_refptr<GCMRegistrationInfo> gcm_info =
      CreateGCMRegistrationInfo(kTestAppId, {kSenderId});

  base::test::TestFuture<const std::string&, GCMClient::Result> future;
  registration_manager().OnRegisterCompleted(gcm_info, future.GetCallback(),
                                             RegistrationRequest::SUCCESS,
                                             kRegistrationId);

  const auto& [registration_id, result] = future.Get();
  EXPECT_THAT(registration_id, IsEmpty());
  EXPECT_EQ(result, GCMClient::UNKNOWN_ERROR);
  EXPECT_THAT(registration_manager().GetRegisteredAppIds(), IsEmpty());
  EXPECT_THAT(gcm_store().registrations(), IsEmpty());
}

TEST_F(GCMRegistrationManagerImplTest, Register) {
  scoped_refptr<GCMRegistrationInfo> gcm_info_1 =
      CreateGCMRegistrationInfo(kExtensionAppId, {kSenderId, kSenderId2});

  // Initial registration sends a network request with comma-joined senders.
  base::test::TestFuture<const std::string&, GCMClient::Result> future_1;
  registration_manager().Register(gcm_info_1, future_1.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  std::string upload_body = network::GetUploadData(
      url_loader_factory().GetPendingRequest(0)->request);
  EXPECT_THAT(upload_body, HasSubstr(base::StrCat({"app=", kExtensionAppId})));
  EXPECT_THAT(upload_body,
              HasSubstr(base::StrCat({"sender=", kSenderId, ",", kSenderId2})));
  EXPECT_THAT(upload_body, Not(HasSubstr("X-subtype=")));
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=reg_id_1"));

  const auto& [reg_id_1, result_1] = future_1.Get();
  EXPECT_EQ(reg_id_1, "reg_id_1");
  EXPECT_EQ(result_1, GCMClient::SUCCESS);
  EXPECT_TRUE(
      registration_manager().ValidateRegistration(gcm_info_1, "reg_id_1"));
  EXPECT_THAT(
      gcm_store().registrations(),
      UnorderedElementsAre(Pair(gcm_info_1->GetSerializedKey(),
                                gcm_info_1->GetSerializedValue("reg_id_1"))));

  // Subsequent registration while fresh returns the cached registration ID
  // without issuing a network request.
  clock().Advance(base::Days(1));
  base::test::TestFuture<const std::string&, GCMClient::Result> cached_future;
  registration_manager().Register(gcm_info_1, cached_future.GetCallback());
  EXPECT_EQ(0, url_loader_factory().NumPending());
  const auto& [cached_reg_id, cached_result] = cached_future.Get();
  EXPECT_EQ(cached_reg_id, "reg_id_1");
  EXPECT_EQ(cached_result, GCMClient::SUCCESS);

  // Advancing past the 7-day freshness window causes a new registration
  // request.
  clock().Advance(base::Days(7));
  base::test::TestFuture<const std::string&, GCMClient::Result> stale_future;
  registration_manager().Register(gcm_info_1, stale_future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=reg_id_2"));
  const auto& [stale_reg_id, stale_result] = stale_future.Get();
  EXPECT_EQ(stale_reg_id, "reg_id_2");
  EXPECT_EQ(stale_result, GCMClient::SUCCESS);

  // Registering with a different sender list replaces the cached registration.
  scoped_refptr<GCMRegistrationInfo> gcm_info_2 =
      CreateGCMRegistrationInfo(kExtensionAppId, {kSenderId});
  base::test::TestFuture<const std::string&, GCMClient::Result> future_2;
  registration_manager().Register(gcm_info_2, future_2.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=reg_id_3"));
  const auto& [reg_id_3, result_3] = future_2.Get();
  EXPECT_EQ(reg_id_3, "reg_id_3");
  EXPECT_EQ(result_3, GCMClient::SUCCESS);
  EXPECT_FALSE(
      registration_manager().ValidateRegistration(gcm_info_1, "reg_id_2"));
  EXPECT_TRUE(
      registration_manager().ValidateRegistration(gcm_info_2, "reg_id_3"));
}

TEST_F(GCMRegistrationManagerImplTest, RegisterPersistsAndReloadsFromStore) {
  scoped_refptr<GCMRegistrationInfo> gcm_info =
      CreateGCMRegistrationInfo(kExtensionAppId, {kSenderId});

  // Register the app and persist the registration to `gcm_store()`.
  base::test::TestFuture<const std::string&, GCMClient::Result> reg_future;
  registration_manager().Register(gcm_info, reg_future.GetCallback());
  ASSERT_EQ(url_loader_factory().NumPending(), 1);
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, base::StrCat({"token=", kRegistrationId})));
  const auto& [reg_id, reg_result] = reg_future.Get();
  ASSERT_EQ(reg_result, GCMClient::SUCCESS);
  ASSERT_EQ(reg_id, kRegistrationId);

  // Reload the persisted registration into a fresh manager instance.
  std::unique_ptr<GCMRegistrationManagerImpl> reloaded_manager =
      CreateRegistrationManager();
  ASSERT_THAT(reloaded_manager->GetRegisteredAppIds(), IsEmpty());

  GCMStore::LoadResult load_result;
  load_result.registrations = gcm_store().registrations();
  reloaded_manager->OnStoreLoaded(load_result);

  // Use a fresh `GCMRegistrationInfo` without the mutated `last_validated`.
  scoped_refptr<GCMRegistrationInfo> query_info =
      CreateGCMRegistrationInfo(kExtensionAppId, {kSenderId});
  EXPECT_THAT(reloaded_manager->GetRegisteredAppIds(),
              ElementsAre(kExtensionAppId));
  EXPECT_TRUE(
      reloaded_manager->ValidateRegistration(query_info, kRegistrationId));

  // Subsequent `Register()` while fresh should return the reloaded cached ID
  // without issuing a network request.
  base::test::TestFuture<const std::string&, GCMClient::Result> cached_future;
  reloaded_manager->Register(query_info, cached_future.GetCallback());
  EXPECT_EQ(url_loader_factory().NumPending(), 0);
  const auto& [cached_reg_id, cached_result] = cached_future.Get();
  EXPECT_EQ(cached_result, GCMClient::SUCCESS);
  EXPECT_EQ(cached_reg_id, kRegistrationId);
}

TEST_F(GCMRegistrationManagerImplTest, Unregister) {
  scoped_refptr<GCMRegistrationInfo> gcm_info =
      CreateGCMRegistrationInfo(kExtensionAppId, {kSenderId});

  base::test::TestFuture<const std::string&, GCMClient::Result> reg_future;
  registration_manager().Register(gcm_info, reg_future.GetCallback());
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=reg_id_1"));
  const auto& [reg_id, reg_result] = reg_future.Get();
  ASSERT_EQ(reg_result, GCMClient::SUCCESS);

  // Unregistering removes the registration from cache and store and sends an
  // unregistration request.
  base::test::TestFuture<GCMClient::Result> unreg_future;
  registration_manager().Unregister(gcm_info, unreg_future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  std::string upload_body = network::GetUploadData(
      url_loader_factory().GetPendingRequest(0)->request);
  EXPECT_THAT(upload_body, HasSubstr("delete=true"));
  EXPECT_THAT(upload_body, HasSubstr(base::StrCat({"app=", kExtensionAppId})));
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, base::StrCat({"deleted=", kExtensionAppId})));

  EXPECT_EQ(unreg_future.Get(), GCMClient::SUCCESS);
  EXPECT_THAT(registration_manager().GetRegisteredAppIds(), IsEmpty());
  EXPECT_THAT(gcm_store().registrations(), IsEmpty());

  // Unregistering when not registered returns INVALID_PARAMETER without
  // issuing a network request.
  base::test::TestFuture<GCMClient::Result> repeat_unreg_future;
  registration_manager().Unregister(gcm_info,
                                    repeat_unreg_future.GetCallback());
  EXPECT_EQ(0, url_loader_factory().NumPending());
  EXPECT_EQ(repeat_unreg_future.Get(), GCMClient::INVALID_PARAMETER);
}

TEST_F(GCMRegistrationManagerImplTest, GetToken) {
  registration_manager().AddInstanceIDData(kTestAppId, kInstanceId, kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kTestAppId, kSenderId, kScope);

  base::test::TestFuture<const std::string&, GCMClient::Result> future;
  registration_manager().GetToken(token_info, future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=token_1"));

  const auto& [token, result] = future.Get();
  EXPECT_EQ(token, "token_1");
  EXPECT_EQ(result, GCMClient::SUCCESS);
  EXPECT_TRUE(
      registration_manager().ValidateRegistration(token_info, "token_1"));
  EXPECT_THAT(
      gcm_store().registrations(),
      UnorderedElementsAre(Pair(token_info->GetSerializedKey(),
                                token_info->GetSerializedValue("token_1"))));
}

TEST_F(GCMRegistrationManagerImplTest, GetTokenFromCache) {
  registration_manager().AddInstanceIDData(kTestAppId, kInstanceId, kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kTestAppId, kSenderId, kScope);

  base::test::TestFuture<const std::string&, GCMClient::Result> future;
  registration_manager().GetToken(token_info, future.GetCallback());
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=token_1"));
  const auto& [initial_token, initial_result] = future.Get();
  ASSERT_EQ(initial_result, GCMClient::SUCCESS);

  // Subsequent `GetToken()` while fresh returns the cached token without a
  // network request.
  clock().Advance(base::Days(3));
  base::test::TestFuture<const std::string&, GCMClient::Result> cached_future;
  registration_manager().GetToken(token_info, cached_future.GetCallback());
  EXPECT_EQ(0, url_loader_factory().NumPending());
  const auto& [cached_token, cached_result] = cached_future.Get();
  EXPECT_EQ(cached_token, "token_1");
  EXPECT_EQ(cached_result, GCMClient::SUCCESS);
}

TEST_F(GCMRegistrationManagerImplTest, GetTokenMultipleSenders) {
  registration_manager().AddInstanceIDData(kTestAppId, kInstanceId, kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info_1 =
      CreateInstanceIDTokenInfo(kTestAppId, kSenderId, kScope);
  scoped_refptr<InstanceIDTokenInfo> token_info_2 =
      CreateInstanceIDTokenInfo(kTestAppId, kSenderId2, kScope);

  base::test::TestFuture<const std::string&, GCMClient::Result> future_1;
  registration_manager().GetToken(token_info_1, future_1.GetCallback());
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=token_1"));
  const auto& [token_1, result_1] = future_1.Get();
  ASSERT_EQ(result_1, GCMClient::SUCCESS);

  // Acquiring a token for a second sender keeps the first token intact.
  base::test::TestFuture<const std::string&, GCMClient::Result> future_2;
  registration_manager().GetToken(token_info_2, future_2.GetCallback());
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=token_2"));

  const auto& [token_2, result_2] = future_2.Get();
  EXPECT_EQ(token_2, "token_2");
  EXPECT_EQ(result_2, GCMClient::SUCCESS);
  EXPECT_TRUE(
      registration_manager().ValidateRegistration(token_info_1, "token_1"));
  EXPECT_TRUE(
      registration_manager().ValidateRegistration(token_info_2, "token_2"));
  EXPECT_THAT(
      gcm_store().registrations(),
      UnorderedElementsAre(Pair(token_info_1->GetSerializedKey(),
                                token_info_1->GetSerializedValue("token_1")),
                           Pair(token_info_2->GetSerializedKey(),
                                token_info_2->GetSerializedValue("token_2"))));
}

TEST_F(GCMRegistrationManagerImplTest, GetTokenError) {
  registration_manager().AddInstanceIDData(kTestAppId, kInstanceId, kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kTestAppId, kSenderId, kScope);

  base::test::TestFuture<const std::string&, GCMClient::Result> future;
  registration_manager().GetToken(token_info, future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "Error=INVALID_SENDER"));

  const auto& [token, result] = future.Get();
  EXPECT_THAT(token, IsEmpty());
  EXPECT_EQ(result, GCMClient::INVALID_PARAMETER);
  EXPECT_THAT(registration_manager().GetRegisteredAppIds(), IsEmpty());
  EXPECT_THAT(gcm_store().registrations(), IsEmpty());
}

TEST_F(GCMRegistrationManagerImplTest, GetTokenUsesSubtypeForNonExtensionApp) {
  registration_manager().AddInstanceIDData(kTestAppId, kInstanceId, kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kTestAppId, kSenderId, kScope);

  base::test::TestFuture<const std::string&, GCMClient::Result> future;
  registration_manager().GetToken(token_info, future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  std::string upload_body = network::GetUploadData(
      url_loader_factory().GetPendingRequest(0)->request);
  EXPECT_THAT(upload_body,
              HasSubstr(base::StrCat({"app=", kProductCategoryForSubtypes})));
  EXPECT_THAT(upload_body, HasSubstr(base::StrCat({"X-subtype=", kTestAppId})));
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=token_subtype"));

  const auto& [token, result] = future.Get();
  EXPECT_EQ(token, "token_subtype");
  EXPECT_EQ(result, GCMClient::SUCCESS);
  EXPECT_TRUE(
      registration_manager().ValidateRegistration(token_info, "token_subtype"));
}

TEST_F(GCMRegistrationManagerImplTest, GetTokenOmitsSubtypeForExtensionApp) {
  registration_manager().AddInstanceIDData(kExtensionAppId, kInstanceId,
                                           kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kExtensionAppId, kSenderId, kScope);

  base::test::TestFuture<const std::string&, GCMClient::Result> future;
  registration_manager().GetToken(token_info, future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  std::string upload_body = network::GetUploadData(
      url_loader_factory().GetPendingRequest(0)->request);
  EXPECT_THAT(upload_body, HasSubstr(base::StrCat({"app=", kExtensionAppId})));
  EXPECT_THAT(upload_body, Not(HasSubstr("X-subtype=")));
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=token_ext"));

  const auto& [token, result] = future.Get();
  EXPECT_EQ(token, "token_ext");
  EXPECT_EQ(result, GCMClient::SUCCESS);
  EXPECT_TRUE(
      registration_manager().ValidateRegistration(token_info, "token_ext"));
}

TEST_F(GCMRegistrationManagerImplTest,
       GetTokenUsesRegistrationUrlFromGServicesSettings) {
  constexpr char kCustomRegisterUrl[] = "http://alternative.url/registration";
  GCMStore::LoadResult load_result;
  load_result.gservices_settings["gcm_registration_url"] = kCustomRegisterUrl;
  load_result.gservices_digest =
      GServicesSettings::CalculateDigest(load_result.gservices_settings);
  GServicesSettings gservices_settings;
  gservices_settings.UpdateFromLoadResult(load_result);
  gcm_client().set_gservices_settings(gservices_settings);

  registration_manager().AddInstanceIDData(kTestAppId, kInstanceId, kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kTestAppId, kSenderId, kScope);

  base::test::TestFuture<const std::string&, GCMClient::Result> future;
  registration_manager().GetToken(token_info, future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kCustomRegisterUrl, "token=token_custom"));

  const auto& [token, result] = future.Get();
  EXPECT_EQ(token, "token_custom");
  EXPECT_EQ(result, GCMClient::SUCCESS);
}

TEST_F(GCMRegistrationManagerImplTest, DeleteSingleToken) {
  registration_manager().AddInstanceIDData(kTestAppId, kInstanceId, kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info_1 =
      CreateInstanceIDTokenInfo(kTestAppId, kSenderId, kScope);
  scoped_refptr<InstanceIDTokenInfo> token_info_2 =
      CreateInstanceIDTokenInfo(kTestAppId, kSenderId2, kScope);

  ASSERT_NO_FATAL_FAILURE(RegisterToken(token_info_1, "token_1"));
  ASSERT_NO_FATAL_FAILURE(RegisterToken(token_info_2, "token_2"));

  base::test::TestFuture<GCMClient::Result> delete_future;
  registration_manager().DeleteToken(token_info_2, delete_future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  std::string upload_body = network::GetUploadData(
      url_loader_factory().GetPendingRequest(0)->request);
  EXPECT_THAT(upload_body, HasSubstr("delete=true"));
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=foo"));

  EXPECT_EQ(delete_future.Get(), GCMClient::SUCCESS);
  EXPECT_TRUE(
      registration_manager().ValidateRegistration(token_info_1, "token_1"));
  EXPECT_FALSE(
      registration_manager().ValidateRegistration(token_info_2, "token_2"));
  EXPECT_THAT(
      gcm_store().registrations(),
      UnorderedElementsAre(Pair(token_info_1->GetSerializedKey(),
                                token_info_1->GetSerializedValue("token_1"))));

  // Deleting the remaining token leaves the cache and store empty.
  base::test::TestFuture<GCMClient::Result> delete_future_1;
  registration_manager().DeleteToken(token_info_1,
                                     delete_future_1.GetCallback());
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=foo"));
  EXPECT_EQ(delete_future_1.Get(), GCMClient::SUCCESS);
  EXPECT_FALSE(
      registration_manager().ValidateRegistration(token_info_1, "token_1"));
  EXPECT_THAT(gcm_store().registrations(), IsEmpty());

  // Deleting an already-removed token returns INVALID_PARAMETER without
  // issuing a network request.
  base::test::TestFuture<GCMClient::Result> repeat_delete_future;
  registration_manager().DeleteToken(token_info_1,
                                     repeat_delete_future.GetCallback());
  EXPECT_EQ(0, url_loader_factory().NumPending());
  EXPECT_EQ(repeat_delete_future.Get(), GCMClient::INVALID_PARAMETER);
}

TEST_F(GCMRegistrationManagerImplTest,
       DeleteTokenUsesSubtypeForNonExtensionApp) {
  registration_manager().AddInstanceIDData(kTestAppId, kInstanceId, kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kTestAppId, kSenderId, kScope);
  ASSERT_NO_FATAL_FAILURE(RegisterToken(token_info, "token_subtype"));

  base::test::TestFuture<GCMClient::Result> delete_future;
  registration_manager().DeleteToken(token_info, delete_future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  std::string upload_body = network::GetUploadData(
      url_loader_factory().GetPendingRequest(0)->request);
  EXPECT_THAT(upload_body, HasSubstr("delete=true"));
  EXPECT_THAT(upload_body,
              HasSubstr(base::StrCat({"app=", kProductCategoryForSubtypes})));
  EXPECT_THAT(upload_body, HasSubstr(base::StrCat({"X-subtype=", kTestAppId})));
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=foo"));

  EXPECT_EQ(delete_future.Get(), GCMClient::SUCCESS);
  EXPECT_FALSE(
      registration_manager().ValidateRegistration(token_info, "token_subtype"));
  EXPECT_THAT(gcm_store().registrations(), IsEmpty());
}

TEST_F(GCMRegistrationManagerImplTest, DeleteTokenOmitsSubtypeForExtensionApp) {
  registration_manager().AddInstanceIDData(kExtensionAppId, kInstanceId,
                                           kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kExtensionAppId, kSenderId, kScope);
  ASSERT_NO_FATAL_FAILURE(RegisterToken(token_info, "token_ext"));

  base::test::TestFuture<GCMClient::Result> delete_future;
  registration_manager().DeleteToken(token_info, delete_future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  std::string upload_body = network::GetUploadData(
      url_loader_factory().GetPendingRequest(0)->request);
  EXPECT_THAT(upload_body, HasSubstr("delete=true"));
  EXPECT_THAT(upload_body, HasSubstr(base::StrCat({"app=", kExtensionAppId})));
  EXPECT_THAT(upload_body, Not(HasSubstr("X-subtype=")));
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=foo"));

  EXPECT_EQ(delete_future.Get(), GCMClient::SUCCESS);
  EXPECT_FALSE(
      registration_manager().ValidateRegistration(token_info, "token_ext"));
  EXPECT_THAT(gcm_store().registrations(), IsEmpty());
}

TEST_F(GCMRegistrationManagerImplTest, DeleteNonExistingToken) {
  registration_manager().AddInstanceIDData(kExtensionAppId, kInstanceId,
                                           kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kExtensionAppId, kSenderId, kScope);

  base::test::TestFuture<GCMClient::Result> delete_future;
  registration_manager().DeleteToken(token_info, delete_future.GetCallback());
  EXPECT_EQ(0, url_loader_factory().NumPending());
  EXPECT_EQ(delete_future.Get(), GCMClient::INVALID_PARAMETER);
}

TEST_F(GCMRegistrationManagerImplTest, DeleteTokenWithPartialWildcard) {
  registration_manager().AddInstanceIDData(kExtensionAppId, kInstanceId,
                                           kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kExtensionAppId, kSenderId, kScope);
  ASSERT_NO_FATAL_FAILURE(RegisterToken(token_info, "token_1"));

  // Partial wildcards fall through to single-token deletion and fail without
  // issuing a network request or removing the existing token.
  base::test::TestFuture<GCMClient::Result> wildcard_entity_future;
  registration_manager().DeleteToken(
      CreateInstanceIDTokenInfo(kExtensionAppId, /*authorized_entity=*/"*",
                                kScope),
      wildcard_entity_future.GetCallback());
  EXPECT_EQ(0, url_loader_factory().NumPending());
  EXPECT_EQ(wildcard_entity_future.Get(), GCMClient::INVALID_PARAMETER);

  base::test::TestFuture<GCMClient::Result> wildcard_scope_future;
  registration_manager().DeleteToken(
      CreateInstanceIDTokenInfo(kExtensionAppId, kSenderId, /*scope=*/"*"),
      wildcard_scope_future.GetCallback());
  EXPECT_EQ(0, url_loader_factory().NumPending());
  EXPECT_EQ(wildcard_scope_future.Get(), GCMClient::INVALID_PARAMETER);

  EXPECT_TRUE(
      registration_manager().ValidateRegistration(token_info, "token_1"));
}

TEST_F(GCMRegistrationManagerImplTest, DeleteAllTokens) {
  registration_manager().AddInstanceIDData(kExtensionAppId, kInstanceId,
                                           kExtraData);
  registration_manager().AddInstanceIDData(kTestAppId, "iid_2", kExtraData);

  // Seed a non-InstanceID GCM registration for the same app to verify wildcard
  // token deletion leaves non-InstanceID registrations untouched.
  scoped_refptr<GCMRegistrationInfo> gcm_info =
      CreateGCMRegistrationInfo(kExtensionAppId, {kSenderId});
  registration_manager().AddPendingRegistrationRequest(gcm_info,
                                                       /*request=*/nullptr);
  base::test::TestFuture<const std::string&, GCMClient::Result> reg_future;
  registration_manager().OnRegisterCompleted(gcm_info, reg_future.GetCallback(),
                                             RegistrationRequest::SUCCESS,
                                             kRegistrationId);
  const auto& [reg_id, reg_result] = reg_future.Get();
  ASSERT_EQ(reg_result, GCMClient::SUCCESS);

  // Register multiple tokens for the target app and one for a separate app.
  scoped_refptr<InstanceIDTokenInfo> token_info_1 =
      CreateInstanceIDTokenInfo(kExtensionAppId, kSenderId, kScope);
  scoped_refptr<InstanceIDTokenInfo> token_info_2 =
      CreateInstanceIDTokenInfo(kExtensionAppId, kSenderId2, kScope);
  scoped_refptr<InstanceIDTokenInfo> other_app_token_info =
      CreateInstanceIDTokenInfo(kTestAppId, kSenderId, kScope);

  ASSERT_NO_FATAL_FAILURE(RegisterToken(token_info_1, "tok"));
  ASSERT_NO_FATAL_FAILURE(RegisterToken(token_info_2, "tok"));
  ASSERT_NO_FATAL_FAILURE(RegisterToken(other_app_token_info, "tok"));

  // Delete all tokens for `kExtensionAppId` using wildcard entity and scope.
  base::test::TestFuture<GCMClient::Result> delete_future;
  registration_manager().DeleteToken(
      CreateInstanceIDTokenInfo(kExtensionAppId, /*authorized_entity=*/"*",
                                /*scope=*/"*"),
      delete_future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  std::string upload_body = network::GetUploadData(
      url_loader_factory().GetPendingRequest(0)->request);
  EXPECT_THAT(upload_body, HasSubstr("delete=true"));
  EXPECT_THAT(upload_body, HasSubstr("sender=*"));
  EXPECT_THAT(upload_body, HasSubstr("scope=*"));
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "token=foo"));

  // Only `kExtensionAppId`'s Instance ID tokens should be removed; its GCM
  // registration and the other app's token should remain intact.
  EXPECT_EQ(delete_future.Get(), GCMClient::SUCCESS);
  EXPECT_FALSE(
      registration_manager().ValidateRegistration(token_info_1, "tok"));
  EXPECT_FALSE(
      registration_manager().ValidateRegistration(token_info_2, "tok"));
  EXPECT_TRUE(
      registration_manager().ValidateRegistration(gcm_info, kRegistrationId));
  EXPECT_TRUE(
      registration_manager().ValidateRegistration(other_app_token_info, "tok"));
  EXPECT_THAT(gcm_store().registrations(),
              UnorderedElementsAre(
                  Pair(gcm_info->GetSerializedKey(),
                       gcm_info->GetSerializedValue(kRegistrationId)),
                  Pair(other_app_token_info->GetSerializedKey(),
                       other_app_token_info->GetSerializedValue("tok"))));
}

TEST_F(GCMRegistrationManagerImplTest, DeleteAllTokensWhenNoneExist) {
  registration_manager().AddInstanceIDData(kExtensionAppId, kInstanceId,
                                           kExtraData);

  base::test::TestFuture<GCMClient::Result> delete_future;
  registration_manager().DeleteToken(
      CreateInstanceIDTokenInfo(kExtensionAppId, /*authorized_entity=*/"*",
                                /*scope=*/"*"),
      delete_future.GetCallback());
  EXPECT_EQ(0, url_loader_factory().NumPending());
  EXPECT_EQ(delete_future.Get(), GCMClient::SUCCESS);
}

TEST_F(GCMRegistrationManagerImplTest, DeleteTokenInvalidParametersError) {
  registration_manager().AddInstanceIDData(kExtensionAppId, kInstanceId,
                                           kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kExtensionAppId, kSenderId, kScope);
  ASSERT_NO_FATAL_FAILURE(RegisterToken(token_info, "token_1"));

  base::test::TestFuture<GCMClient::Result> delete_future;
  registration_manager().DeleteToken(token_info, delete_future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "Error=INVALID_PARAMETERS"));

  EXPECT_EQ(delete_future.Get(), GCMClient::INVALID_PARAMETER);
}

TEST_F(GCMRegistrationManagerImplTest, DeleteTokenServerError) {
  registration_manager().AddInstanceIDData(kExtensionAppId, kInstanceId,
                                           kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kExtensionAppId, kSenderId, kScope);
  ASSERT_NO_FATAL_FAILURE(RegisterToken(token_info, "token_1"));

  base::test::TestFuture<GCMClient::Result> delete_future;
  registration_manager().DeleteToken(token_info, delete_future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());
  ASSERT_TRUE(url_loader_factory().SimulateResponseForPendingRequest(
      kRegisterUrl, "Error=PHONE_REGISTRATION_ERROR"));

  EXPECT_EQ(delete_future.Get(), GCMClient::SERVER_ERROR);
}

TEST_F(GCMRegistrationManagerImplTest, OnClientStoppedCancelsPendingGetToken) {
  registration_manager().AddInstanceIDData(kExtensionAppId, kInstanceId,
                                           kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kExtensionAppId, kSenderId, kScope);

  base::test::TestFuture<const std::string&, GCMClient::Result> future;
  registration_manager().GetToken(token_info, future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());

  registration_manager().OnClientStopped();
  EXPECT_EQ(0, url_loader_factory().NumPending());
  EXPECT_FALSE(future.IsReady());
}

TEST_F(GCMRegistrationManagerImplTest,
       OnClientStoppedCancelsPendingDeleteToken) {
  registration_manager().AddInstanceIDData(kExtensionAppId, kInstanceId,
                                           kExtraData);
  scoped_refptr<InstanceIDTokenInfo> token_info =
      CreateInstanceIDTokenInfo(kExtensionAppId, kSenderId, kScope);
  ASSERT_NO_FATAL_FAILURE(RegisterToken(token_info, "token_1"));

  base::test::TestFuture<GCMClient::Result> delete_future;
  registration_manager().DeleteToken(token_info, delete_future.GetCallback());
  ASSERT_EQ(1, url_loader_factory().NumPending());

  registration_manager().OnClientStopped();
  EXPECT_EQ(0, url_loader_factory().NumPending());
  EXPECT_FALSE(delete_future.IsReady());
}

TEST_F(GCMRegistrationManagerImplTest, OnClientStoppedAndReload) {
  // Seed a prior registration and Instance ID entry for another app to verify
  // that reloading replaces cached state rather than leaving stale entries.
  scoped_refptr<GCMRegistrationInfo> stale_info =
      CreateGCMRegistrationInfo(kTestAppId2, {kSenderId2});
  GCMStore::LoadResult initial_load_result;
  initial_load_result.registrations[stale_info->GetSerializedKey()] =
      stale_info->GetSerializedValue("stale_reg_id");
  initial_load_result.instance_id_data[kTestAppId2] = "stale_iid,stale_extra";
  registration_manager().OnStoreLoaded(initial_load_result);
  ASSERT_TRUE(
      registration_manager().ValidateRegistration(stale_info, "stale_reg_id"));
  ASSERT_THAT(registration_manager().GetInstanceIDData(kTestAppId2),
              Pair("stale_iid", "stale_extra"));

  registration_manager().OnClientStopped();

  scoped_refptr<GCMRegistrationInfo> gcm_info =
      CreateGCMRegistrationInfo(kTestAppId, {kSenderId});
  GCMStore::LoadResult load_result;
  load_result.registrations[gcm_info->GetSerializedKey()] =
      gcm_info->GetSerializedValue(kRegistrationId);
  load_result.instance_id_data[kTestAppId] = "iid_1,extra_1";

  registration_manager().OnStoreLoaded(load_result);

  EXPECT_THAT(registration_manager().GetRegisteredAppIds(),
              ElementsAre(kTestAppId));
  EXPECT_TRUE(
      registration_manager().ValidateRegistration(gcm_info, kRegistrationId));
  EXPECT_FALSE(
      registration_manager().ValidateRegistration(stale_info, "stale_reg_id"));
  EXPECT_THAT(registration_manager().GetInstanceIDData(kTestAppId),
              Pair(kInstanceId, kExtraData));
  EXPECT_THAT(registration_manager().GetInstanceIDData(kTestAppId2),
              Pair(IsEmpty(), IsEmpty()));
}

}  // namespace
}  // namespace gcm
