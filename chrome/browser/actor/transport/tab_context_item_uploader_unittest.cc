// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/transport/tab_context_item_uploader.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "base/uuid.h"
#include "build/build_config.h"
#include "components/actor/transport/proto/actuation_transport.pb.h"
#include "components/signin/public/base/consent_level.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "components/signin/public/identity_manager/identity_test_environment.h"
#include "components/sync/base/features.h"
#include "components/sync_tab_context/container_id.h"
#include "components/sync_tab_context/mock_tab_context_sync_service.h"
#include "components/sync_tab_context/upload_outcome.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace actor {
namespace {

using ::sync_tab_context::ContainerId;
using ::sync_tab_context::MockTabContextSyncService;
using ::sync_tab_context::UploadOutcome;
using ::testing::_;
using ::testing::Return;
using ::testing::StrictMock;

using Container = TabContextItemUploader::Container;
using UploadResult =
    base::expected<proto::TabContextItemRef, TabContextUploadError>;

class TabContextItemUploaderTest : public testing::Test {
 public:
  TabContextItemUploaderTest()
      : feature_list_(syncer::kSyncEncryptedTabContext) {
    primary_account_ = identity_test_env_.MakePrimaryAccountAvailable(
        "user@example.com", signin::ConsentLevel::kSignin);
  }

 protected:
  Container CreateTestContainer(TabContextItemUploader& uploader,
                                const ContainerId& container_id) {
    EXPECT_CALL(mock_sync_service_, CreateContainer())
        .WillOnce(Return(container_id));
    base::expected<Container, TabContextUploadError> container =
        uploader.CreateContainer();
    CHECK(container.has_value());
    return std::move(*container);
  }

  base::test::ScopedFeatureList feature_list_;
  base::test::TaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  signin::IdentityTestEnvironment identity_test_env_;
  AccountInfo primary_account_;
  StrictMock<MockTabContextSyncService> mock_sync_service_;
};

TEST_F(TabContextItemUploaderTest, CreateContainerSuccessAndErrors) {
  TabContextItemUploader uploader(&mock_sync_service_,
                                  identity_test_env_.identity_manager());
  EXPECT_TRUE(uploader.CanUpload());

  const ContainerId trusted_vault_id(base::Uuid::GenerateRandomV4());
  const ContainerId ephemeral_id(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(mock_sync_service_, CreateContainer())
      .WillOnce(Return(trusted_vault_id))
      .WillOnce(Return(std::nullopt))
      .WillOnce(Return(std::nullopt));
  EXPECT_CALL(mock_sync_service_, CreateContainerPossiblyUnencryptedEphemeral())
      .WillOnce(Return(ephemeral_id))
      .WillOnce(Return(std::nullopt));

  // Trusted Vault container succeeds directly -> not ephemeral.
  base::expected<Container, TabContextUploadError> trusted_vault_result =
      uploader.CreateContainer();
  ASSERT_TRUE(trusted_vault_result.has_value());
  EXPECT_EQ(trusted_vault_result->id(), trusted_vault_id);
  EXPECT_FALSE(trusted_vault_result->is_ephemeral());

  // Fallback to ephemeral container -> marked ephemeral.
  base::expected<Container, TabContextUploadError> ephemeral_result =
      uploader.CreateContainer();
  ASSERT_TRUE(ephemeral_result.has_value());
  EXPECT_EQ(ephemeral_result->id(), ephemeral_id);
  EXPECT_TRUE(ephemeral_result->is_ephemeral());

  // Both return nullopt -> kContainerCreationFailed.
  EXPECT_EQ(uploader.CreateContainer().error(),
            TabContextUploadError::kContainerCreationFailed);

  TabContextItemUploader null_service_uploader(
      /*tab_context_sync_service=*/nullptr,
      identity_test_env_.identity_manager());
  EXPECT_FALSE(null_service_uploader.CanUpload());
  EXPECT_EQ(null_service_uploader.CreateContainer().error(),
            TabContextUploadError::kUnavailable);

  TabContextItemUploader null_identity_uploader(&mock_sync_service_,
                                                /*identity_manager=*/nullptr);
  EXPECT_FALSE(null_identity_uploader.CanUpload());
  EXPECT_EQ(null_identity_uploader.CreateContainer().error(),
            TabContextUploadError::kUnavailable);

  signin::IdentityTestEnvironment signed_out_env;
  TabContextItemUploader signed_out_uploader(&mock_sync_service_,
                                             signed_out_env.identity_manager());
  EXPECT_FALSE(signed_out_uploader.CanUpload());
  EXPECT_EQ(signed_out_uploader.CreateContainer().error(),
            TabContextUploadError::kUnavailable);
}

TEST_F(TabContextItemUploaderTest, FeatureDisabledFailsCreateAndUpload) {
  TabContextItemUploader uploader(&mock_sync_service_,
                                  identity_test_env_.identity_manager());
  EXPECT_TRUE(TabContextItemUploader::IsFeatureEnabled());
  EXPECT_TRUE(uploader.CanUpload());
  const Container container = CreateTestContainer(
      uploader, ContainerId(base::Uuid::GenerateRandomV4()));

  // Sync feature disabled.
  {
    base::test::ScopedFeatureList disabled_feature;
    disabled_feature.InitAndDisableFeature(syncer::kSyncEncryptedTabContext);

    EXPECT_FALSE(TabContextItemUploader::IsFeatureEnabled());
    EXPECT_FALSE(uploader.CanUpload());
    EXPECT_EQ(uploader.CreateContainer().error(),
              TabContextUploadError::kUnavailable);

    base::test::TestFuture<UploadResult> future;
    uploader.Upload(container, "payload", future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Get().error(), TabContextUploadError::kUnavailable);
  }

  // Upload killswitch disabled.
  {
    base::test::ScopedFeatureList disabled_killswitch;
    disabled_killswitch.InitAndDisableFeature(kActorTabContextUpload);

    EXPECT_FALSE(TabContextItemUploader::IsFeatureEnabled());
    EXPECT_FALSE(uploader.CanUpload());
    EXPECT_EQ(uploader.CreateContainer().error(),
              TabContextUploadError::kUnavailable);

    base::test::TestFuture<UploadResult> future;
    uploader.Upload(container, "payload", future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Get().error(), TabContextUploadError::kUnavailable);
  }
}

TEST_F(TabContextItemUploaderTest, UploadSuccessPopulatesTabContextItemRef) {
  TabContextItemUploader uploader(&mock_sync_service_,
                                  identity_test_env_.identity_manager());
  const ContainerId container_id(base::Uuid::GenerateRandomV4());
  const Container container = CreateTestContainer(uploader, container_id);

  std::string captured_item_id;
  std::string captured_payload;
  base::OnceCallback<void(UploadOutcome)> captured_cb;
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _))
      .WillOnce([&](const ContainerId&, const std::string& item_id,
                    std::string payload,
                    base::OnceCallback<void(UploadOutcome)> cb) {
        captured_item_id = item_id;
        captured_payload = std::move(payload);
        captured_cb = std::move(cb);
      });

  base::test::TestFuture<UploadResult> future;
  uploader.Upload(container, "serialized-payload", future.GetCallback());

  ASSERT_TRUE(captured_cb);
  EXPECT_EQ(captured_payload, "serialized-payload");
  EXPECT_TRUE(base::Uuid::ParseLowercase(captured_item_id).is_valid());
  EXPECT_FALSE(future.IsReady());

  std::move(captured_cb).Run(UploadOutcome::kSucceeded);
  const UploadResult& result = future.Get();
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->encryption_scheme(),
            proto::TabContextItemRef::ENCRYPTION_SCHEME_TAB_CONTEXT);
  EXPECT_EQ(result->container_id(), container_id.value().AsLowercaseString());
  EXPECT_EQ(result->item_id(), captured_item_id);
  EXPECT_EQ(result->obfuscated_gaia_id(),
            primary_account_.GetGaiaId().ToString());
}

TEST_F(TabContextItemUploaderTest, ConcurrentUploadsShareContainer) {
  TabContextItemUploader uploader(&mock_sync_service_,
                                  identity_test_env_.identity_manager());
  const ContainerId container_id(base::Uuid::GenerateRandomV4());
  const Container container = CreateTestContainer(uploader, container_id);

  std::string first_item_id;
  std::string second_item_id;
  base::OnceCallback<void(UploadOutcome)> first_cb;
  base::OnceCallback<void(UploadOutcome)> second_cb;
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _))
      .WillOnce([&](const ContainerId&, const std::string& item_id, std::string,
                    base::OnceCallback<void(UploadOutcome)> cb) {
        first_item_id = item_id;
        first_cb = std::move(cb);
      })
      .WillOnce([&](const ContainerId&, const std::string& item_id, std::string,
                    base::OnceCallback<void(UploadOutcome)> cb) {
        second_item_id = item_id;
        second_cb = std::move(cb);
      });

  base::test::TestFuture<UploadResult> first_future;
  base::test::TestFuture<UploadResult> second_future;
  uploader.Upload(container, "first-payload", first_future.GetCallback());
  uploader.Upload(container, "second-payload", second_future.GetCallback());

  EXPECT_NE(first_item_id, second_item_id);

  std::move(second_cb).Run(UploadOutcome::kSucceeded);
  ASSERT_TRUE(second_future.Get().has_value());
  EXPECT_EQ(second_future.Get()->item_id(), second_item_id);
  EXPECT_FALSE(first_future.IsReady());

  std::move(first_cb).Run(UploadOutcome::kFailed);
  EXPECT_EQ(first_future.Get().error(), TabContextUploadError::kUploadFailed);
}

TEST_F(TabContextItemUploaderTest,
       EmptyAndOversizedPayloadsFailAsynchronously) {
  TabContextItemUploader uploader(&mock_sync_service_,
                                  identity_test_env_.identity_manager());
  const Container container = CreateTestContainer(
      uploader, ContainerId(base::Uuid::GenerateRandomV4()));

  // Empty payload posts failure rather than crashing.
  {
    base::test::TestFuture<UploadResult> future;
    uploader.Upload(container, "", future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Get().error(), TabContextUploadError::kEmptyPayload);
  }

  // Oversized payload fails asynchronously.
  {
    base::test::TestFuture<UploadResult> future;
    uploader.Upload(
        container,
        std::string(
            static_cast<size_t>(kActorTabContextMaxPayloadBytes.Get()) + 1,
            'a'),
        future.GetCallback());
    EXPECT_FALSE(future.IsReady());
    EXPECT_EQ(future.Get().error(), TabContextUploadError::kPayloadTooLarge);
  }
}

TEST_F(TabContextItemUploaderTest, FinchParamsConfigureLimitsAndFallback) {
  const ContainerId container_id(base::Uuid::GenerateRandomV4());

  // Custom Finch payload limit and upload timeout.
  {
    base::test::ScopedFeatureList finch_params;
    finch_params.InitAndEnableFeatureWithParameters(
        kActorTabContextUpload, {{kActorTabContextMaxPayloadBytes.name, "4"},
                                 {kActorTabContextUploadTimeout.name, "3s"}});

    TabContextItemUploader uploader(&mock_sync_service_,
                                    identity_test_env_.identity_manager());
    const Container container = CreateTestContainer(uploader, container_id);

    // 5-byte payload exceeds configured 4-byte limit.
    base::test::TestFuture<UploadResult> oversized_future;
    uploader.Upload(container, "12345", oversized_future.GetCallback());
    EXPECT_FALSE(oversized_future.IsReady());
    EXPECT_EQ(oversized_future.Get().error(),
              TabContextUploadError::kPayloadTooLarge);

    // 4-byte payload starts upload and times out at configured 3s.
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _));
    base::test::TestFuture<UploadResult> timeout_future;
    uploader.Upload(container, "1234", timeout_future.GetCallback());

    task_environment_.FastForwardBy(base::Seconds(2));
    EXPECT_FALSE(timeout_future.IsReady());
    task_environment_.FastForwardBy(base::Seconds(1));
    ASSERT_TRUE(timeout_future.IsReady());
    EXPECT_EQ(timeout_future.Get().error(), TabContextUploadError::kTimedOut);
  }

  // Non-positive Finch overrides safely fall back to defaults (1 MiB, 10s).
  {
    base::test::ScopedFeatureList invalid_params;
    invalid_params.InitAndEnableFeatureWithParameters(
        kActorTabContextUpload, {{kActorTabContextMaxPayloadBytes.name, "0"},
                                 {kActorTabContextUploadTimeout.name, "-1s"}});

    TabContextItemUploader uploader(&mock_sync_service_,
                                    identity_test_env_.identity_manager());
    const Container container = CreateTestContainer(uploader, container_id);
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _));
    base::test::TestFuture<UploadResult> fallback_future;
    uploader.Upload(container, "payload", fallback_future.GetCallback());

    task_environment_.FastForwardBy(base::Seconds(9));
    EXPECT_FALSE(fallback_future.IsReady());
    task_environment_.FastForwardBy(base::Seconds(1));
    ASSERT_TRUE(fallback_future.IsReady());
    EXPECT_EQ(fallback_future.Get().error(), TabContextUploadError::kTimedOut);
  }

  // Negative payload limit and infinite timeout fall back to defaults (1 MiB,
  // 10s) rather than underflowing size_t or disabling the timeout.
  {
    base::test::ScopedFeatureList invalid_params;
    invalid_params.InitAndEnableFeatureWithParameters(
        kActorTabContextUpload, {{kActorTabContextMaxPayloadBytes.name, "-1"},
                                 {kActorTabContextUploadTimeout.name, "inf"}});
    EXPECT_TRUE(TabContextItemUploader::IsFeatureEnabled());
    EXPECT_EQ(TabContextItemUploader::GetMaxPayloadBytes(),
              static_cast<size_t>(1024 * 1024));

    TabContextItemUploader uploader(&mock_sync_service_,
                                    identity_test_env_.identity_manager());
    const Container container = CreateTestContainer(uploader, container_id);

    base::test::TestFuture<UploadResult> oversized_future;
    uploader.Upload(container, std::string(1024 * 1024 + 1, 'a'),
                    oversized_future.GetCallback());
    EXPECT_FALSE(oversized_future.IsReady());
    EXPECT_EQ(oversized_future.Get().error(),
              TabContextUploadError::kPayloadTooLarge);

    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _));
    base::test::TestFuture<UploadResult> fallback_future;
    uploader.Upload(container, "payload", fallback_future.GetCallback());

    task_environment_.FastForwardBy(base::Seconds(9));
    EXPECT_FALSE(fallback_future.IsReady());
    task_environment_.FastForwardBy(base::Seconds(1));
    ASSERT_TRUE(fallback_future.IsReady());
    EXPECT_EQ(fallback_future.Get().error(), TabContextUploadError::kTimedOut);
  }
}

TEST_F(TabContextItemUploaderTest, SynchronousServiceCallbackIsPosted) {
  TabContextItemUploader uploader(&mock_sync_service_,
                                  identity_test_env_.identity_manager());
  const ContainerId container_id(base::Uuid::GenerateRandomV4());
  const Container container = CreateTestContainer(uploader, container_id);

  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _))
      .WillOnce([](const ContainerId&, const std::string&, std::string,
                   base::OnceCallback<void(UploadOutcome)> cb) {
        std::move(cb).Run(UploadOutcome::kFailed);
      })
      .WillOnce([](const ContainerId&, const std::string&, std::string,
                   base::OnceCallback<void(UploadOutcome)> cb) {
        std::move(cb).Run(UploadOutcome::kSucceeded);
      });

  base::test::TestFuture<UploadResult> fail_future;
  uploader.Upload(container, "payload", fail_future.GetCallback());
  EXPECT_FALSE(fail_future.IsReady());
  EXPECT_EQ(fail_future.Get().error(), TabContextUploadError::kUploadFailed);

  base::test::TestFuture<UploadResult> ok_future;
  uploader.Upload(container, "payload", ok_future.GetCallback());
  EXPECT_FALSE(ok_future.IsReady());
  ASSERT_TRUE(ok_future.Get().has_value());
  EXPECT_EQ(ok_future.Get()->container_id(),
            container_id.value().AsLowercaseString());
}

#if !BUILDFLAG(IS_CHROMEOS)
// Clearing or switching the primary account at runtime is not supported on
// ChromeOS.
TEST_F(TabContextItemUploaderTest,
       AccountChangeOrSignOutBeforeUploadFailsWithAccountChanged) {
  TabContextItemUploader uploader(&mock_sync_service_,
                                  identity_test_env_.identity_manager());
  const Container container = CreateTestContainer(
      uploader, ContainerId(base::Uuid::GenerateRandomV4()));

  identity_test_env_.ClearPrimaryAccount();
  {
    base::test::TestFuture<UploadResult> signed_out_future;
    uploader.Upload(container, "payload", signed_out_future.GetCallback());
    EXPECT_FALSE(signed_out_future.IsReady());
    EXPECT_EQ(signed_out_future.Get().error(),
              TabContextUploadError::kAccountChanged);
  }

  identity_test_env_.MakePrimaryAccountAvailable("other@example.com",
                                                 signin::ConsentLevel::kSignin);
  {
    base::test::TestFuture<UploadResult> switched_future;
    uploader.Upload(container, "payload", switched_future.GetCallback());
    EXPECT_FALSE(switched_future.IsReady());
    EXPECT_EQ(switched_future.Get().error(),
              TabContextUploadError::kAccountChanged);
  }
}

TEST_F(TabContextItemUploaderTest, AccountChangeInFlightFailsUpload) {
  TabContextItemUploader uploader(&mock_sync_service_,
                                  identity_test_env_.identity_manager());
  const ContainerId container_id(base::Uuid::GenerateRandomV4());
  const Container container = CreateTestContainer(uploader, container_id);

  base::OnceCallback<void(UploadOutcome)> succeeded_cb;
  base::OnceCallback<void(UploadOutcome)> failed_cb;
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _))
      .WillOnce([&](const ContainerId&, const std::string&, std::string,
                    base::OnceCallback<void(UploadOutcome)> cb) {
        succeeded_cb = std::move(cb);
      })
      .WillOnce([&](const ContainerId&, const std::string&, std::string,
                    base::OnceCallback<void(UploadOutcome)> cb) {
        failed_cb = std::move(cb);
      })
      .WillOnce(Return());

  base::test::TestFuture<UploadResult> succeeded_future;
  base::test::TestFuture<UploadResult> failed_future;
  base::test::TestFuture<UploadResult> timed_out_future;
  uploader.Upload(container, "payload-1", succeeded_future.GetCallback());
  uploader.Upload(container, "payload-2", failed_future.GetCallback());
  uploader.Upload(container, "payload-3", timed_out_future.GetCallback());

  identity_test_env_.ClearPrimaryAccount();
  identity_test_env_.MakePrimaryAccountAvailable("other@example.com",
                                                 signin::ConsentLevel::kSignin);

  std::move(succeeded_cb).Run(UploadOutcome::kSucceeded);
  EXPECT_EQ(succeeded_future.Get().error(),
            TabContextUploadError::kAccountChanged);

  std::move(failed_cb).Run(UploadOutcome::kFailed);
  EXPECT_EQ(failed_future.Get().error(),
            TabContextUploadError::kAccountChanged);

  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_TRUE(timed_out_future.IsReady());
  EXPECT_EQ(timed_out_future.Get().error(),
            TabContextUploadError::kAccountChanged);
}

TEST_F(TabContextItemUploaderTest, SameAccountReSignInFailsWithAccountChanged) {
  TabContextItemUploader uploader(&mock_sync_service_,
                                  identity_test_env_.identity_manager());
  const ContainerId container_id(base::Uuid::GenerateRandomV4());
  const Container container = CreateTestContainer(uploader, container_id);

  base::OnceCallback<void(UploadOutcome)> in_flight_cb;
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _))
      .WillOnce([&](const ContainerId&, const std::string&, std::string,
                    base::OnceCallback<void(UploadOutcome)> cb) {
        in_flight_cb = std::move(cb);
      })
      .WillOnce(Return());

  base::test::TestFuture<UploadResult> in_flight_future;
  base::test::TestFuture<UploadResult> timed_out_future;
  uploader.Upload(container, "payload-1", in_flight_future.GetCallback());
  uploader.Upload(container, "payload-2", timed_out_future.GetCallback());

  identity_test_env_.ClearPrimaryAccount();
  const AccountInfo re_signed_in =
      identity_test_env_.MakePrimaryAccountAvailable(
          "user@example.com", signin::ConsentLevel::kSignin);
  ASSERT_EQ(re_signed_in.GetGaiaId(), primary_account_.GetGaiaId());

  base::test::TestFuture<UploadResult> after_resignin_future;
  uploader.Upload(container, "payload-3", after_resignin_future.GetCallback());
  EXPECT_FALSE(after_resignin_future.IsReady());
  EXPECT_EQ(after_resignin_future.Get().error(),
            TabContextUploadError::kAccountChanged);

  std::move(in_flight_cb).Run(UploadOutcome::kSucceeded);
  EXPECT_EQ(in_flight_future.Get().error(),
            TabContextUploadError::kAccountChanged);

  task_environment_.FastForwardBy(base::Seconds(10));
  ASSERT_TRUE(timed_out_future.IsReady());
  EXPECT_EQ(timed_out_future.Get().error(),
            TabContextUploadError::kAccountChanged);

  const ContainerId fresh_container_id(base::Uuid::GenerateRandomV4());
  const Container fresh_container =
      CreateTestContainer(uploader, fresh_container_id);
  EXPECT_CALL(mock_sync_service_,
              UploadPageContext(fresh_container_id, _, _, _))
      .WillOnce([](const ContainerId&, const std::string&, std::string,
                   base::OnceCallback<void(UploadOutcome)> cb) {
        std::move(cb).Run(UploadOutcome::kSucceeded);
      });
  base::test::TestFuture<UploadResult> fresh_future;
  uploader.Upload(fresh_container, "payload-4", fresh_future.GetCallback());
  ASSERT_TRUE(fresh_future.Get().has_value());
  EXPECT_EQ(fresh_future.Get()->container_id(),
            fresh_container_id.value().AsLowercaseString());
}

TEST_F(TabContextItemUploaderTest,
       AccountChangeBeforePostedResultDeliveryFailsWithAccountChanged) {
  TabContextItemUploader uploader(&mock_sync_service_,
                                  identity_test_env_.identity_manager());

  // Switching to another account after `OnUploadComplete()` posts the result.
  {
    const ContainerId container_id(base::Uuid::GenerateRandomV4());
    const Container container = CreateTestContainer(uploader, container_id);
    base::OnceCallback<void(UploadOutcome)> captured_cb;
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _))
        .WillOnce([&](const ContainerId&, const std::string&, std::string,
                      base::OnceCallback<void(UploadOutcome)> cb) {
          captured_cb = std::move(cb);
        });

    base::test::TestFuture<UploadResult> future;
    uploader.Upload(container, "payload-1", future.GetCallback());
    std::move(captured_cb).Run(UploadOutcome::kSucceeded);
    EXPECT_FALSE(future.IsReady());

    identity_test_env_.ClearPrimaryAccount();
    identity_test_env_.MakePrimaryAccountAvailable(
        "other@example.com", signin::ConsentLevel::kSignin);
    EXPECT_EQ(future.Get().error(), TabContextUploadError::kAccountChanged);
  }

  // Clearing and re-signing into the same account after `OnUploadComplete()`
  // posts the result.
  {
    const GaiaId before_gaia =
        identity_test_env_.identity_manager()
            ->GetPrimaryAccountInfo(signin::ConsentLevel::kSignin)
            .gaia;
    const ContainerId container_id(base::Uuid::GenerateRandomV4());
    const Container container = CreateTestContainer(uploader, container_id);
    base::OnceCallback<void(UploadOutcome)> captured_cb;
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _))
        .WillOnce([&](const ContainerId&, const std::string&, std::string,
                      base::OnceCallback<void(UploadOutcome)> cb) {
          captured_cb = std::move(cb);
        });

    base::test::TestFuture<UploadResult> future;
    uploader.Upload(container, "payload-2", future.GetCallback());
    std::move(captured_cb).Run(UploadOutcome::kSucceeded);
    EXPECT_FALSE(future.IsReady());

    identity_test_env_.ClearPrimaryAccount();
    const AccountInfo re_signed_in =
        identity_test_env_.MakePrimaryAccountAvailable(
            "other@example.com", signin::ConsentLevel::kSignin);
    ASSERT_EQ(re_signed_in.GetGaiaId(), before_gaia);
    EXPECT_EQ(future.Get().error(), TabContextUploadError::kAccountChanged);
  }
}
#endif  // !BUILDFLAG(IS_CHROMEOS)

TEST(TabContextItemUploaderShutdownTest,
     IdentityManagerShutdownDetachesSafely) {
  base::test::ScopedFeatureList feature_list(syncer::kSyncEncryptedTabContext);
  base::test::TaskEnvironment task_environment(
      base::test::TaskEnvironment::TimeSource::MOCK_TIME);
  StrictMock<MockTabContextSyncService> mock_sync_service;
  auto local_identity_env = std::make_unique<signin::IdentityTestEnvironment>();
  local_identity_env->MakePrimaryAccountAvailable(
      "local@example.com", signin::ConsentLevel::kSignin);

  TabContextItemUploader uploader(&mock_sync_service,
                                  local_identity_env->identity_manager());
  EXPECT_TRUE(uploader.CanUpload());
  const ContainerId container_id(base::Uuid::GenerateRandomV4());
  EXPECT_CALL(mock_sync_service, CreateContainer())
      .WillOnce(Return(container_id));
  base::expected<Container, TabContextUploadError> container =
      uploader.CreateContainer();
  ASSERT_TRUE(container.has_value());

  base::OnceCallback<void(UploadOutcome)> posted_before_shutdown_cb;
  base::OnceCallback<void(UploadOutcome)> in_flight_cb;
  EXPECT_CALL(mock_sync_service, UploadPageContext(container_id, _, _, _))
      .WillOnce([&](const ContainerId&, const std::string&, std::string,
                    base::OnceCallback<void(UploadOutcome)> cb) {
        posted_before_shutdown_cb = std::move(cb);
      })
      .WillOnce([&](const ContainerId&, const std::string&, std::string,
                    base::OnceCallback<void(UploadOutcome)> cb) {
        in_flight_cb = std::move(cb);
      })
      .WillOnce(Return());

  base::test::TestFuture<UploadResult> posted_before_shutdown_future;
  base::test::TestFuture<UploadResult> complete_after_shutdown_future;
  base::test::TestFuture<UploadResult> timeout_after_shutdown_future;
  uploader.Upload(*container, "payload-0",
                  posted_before_shutdown_future.GetCallback());
  uploader.Upload(*container, "payload-1",
                  complete_after_shutdown_future.GetCallback());
  uploader.Upload(*container, "payload-2",
                  timeout_after_shutdown_future.GetCallback());

  std::move(posted_before_shutdown_cb).Run(UploadOutcome::kSucceeded);
  EXPECT_FALSE(posted_before_shutdown_future.IsReady());

  // Triggers `IdentityManager::Shutdown()` (Phase 1) and `~IdentityManager()`
  // (Phase 2) while `uploader` is still alive.
  local_identity_env.reset();

  EXPECT_EQ(posted_before_shutdown_future.Get().error(),
            TabContextUploadError::kAccountChanged);

  EXPECT_FALSE(uploader.CanUpload());
  EXPECT_EQ(uploader.CreateContainer().error(),
            TabContextUploadError::kUnavailable);

  base::test::TestFuture<UploadResult> upload_after_shutdown_future;
  uploader.Upload(*container, "payload-3",
                  upload_after_shutdown_future.GetCallback());
  EXPECT_FALSE(upload_after_shutdown_future.IsReady());
  EXPECT_EQ(upload_after_shutdown_future.Get().error(),
            TabContextUploadError::kUnavailable);

  std::move(in_flight_cb).Run(UploadOutcome::kSucceeded);
  EXPECT_EQ(complete_after_shutdown_future.Get().error(),
            TabContextUploadError::kAccountChanged);

  task_environment.FastForwardBy(base::Seconds(10));
  ASSERT_TRUE(timeout_after_shutdown_future.IsReady());
  EXPECT_EQ(timeout_after_shutdown_future.Get().error(),
            TabContextUploadError::kAccountChanged);
}

TEST_F(TabContextItemUploaderTest, UploadTimesOutAndIgnoresLateCompletion) {
  TabContextItemUploader uploader(&mock_sync_service_,
                                  identity_test_env_.identity_manager());
  const ContainerId container_id(base::Uuid::GenerateRandomV4());
  const Container container = CreateTestContainer(uploader, container_id);

  base::OnceCallback<void(UploadOutcome)> captured_cb;
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _))
      .WillOnce([&](const ContainerId&, const std::string&, std::string,
                    base::OnceCallback<void(UploadOutcome)> cb) {
        captured_cb = std::move(cb);
      });

  int callback_count = 0;
  std::optional<UploadResult> result;
  uploader.Upload(
      container, "payload",
      base::BindOnce(
          [](int* count, std::optional<UploadResult>* out, UploadResult r) {
            ++(*count);
            *out = std::move(r);
          },
          &callback_count, &result));

  task_environment_.FastForwardBy(base::Seconds(9));
  EXPECT_EQ(callback_count, 0);

  task_environment_.FastForwardBy(base::Seconds(1));
  ASSERT_EQ(callback_count, 1);
  ASSERT_TRUE(result.has_value());
  EXPECT_EQ(result->error(), TabContextUploadError::kTimedOut);

  // Late service callback must be safely ignored.
  std::move(captured_cb).Run(UploadOutcome::kSucceeded);
  task_environment_.FastForwardBy(base::Seconds(1));
  EXPECT_EQ(callback_count, 1);
}

TEST_F(TabContextItemUploaderTest, DestructionCancelsPendingCallbacks) {
  auto uploader = std::make_unique<TabContextItemUploader>(
      &mock_sync_service_, identity_test_env_.identity_manager());
  const ContainerId container_id(base::Uuid::GenerateRandomV4());
  const Container container = CreateTestContainer(*uploader, container_id);

  base::OnceCallback<void(UploadOutcome)> captured_cb;
  EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _))
      .WillOnce([&](const ContainerId&, const std::string&, std::string,
                    base::OnceCallback<void(UploadOutcome)> cb) {
        captured_cb = std::move(cb);
      });

  bool sync_upload_called = false;
  uploader->Upload(
      container, "payload",
      base::BindOnce([](bool* called, UploadResult) { *called = true; },
                     &sync_upload_called));

  bool early_error_called = false;
  uploader->Upload(
      container, "",
      base::BindOnce([](bool* called, UploadResult) { *called = true; },
                     &early_error_called));

  uploader.reset();
  std::move(captured_cb).Run(UploadOutcome::kSucceeded);
  task_environment_.FastForwardBy(base::Seconds(30));

  EXPECT_FALSE(sync_upload_called);
  EXPECT_FALSE(early_error_called);
}

TEST_F(TabContextItemUploaderTest,
       DestroyingUploaderInsideCompletionAndTimeoutCallbacksIsSafe) {
  const ContainerId container_id(base::Uuid::GenerateRandomV4());

  // Completion path.
  {
    auto uploader = std::make_unique<TabContextItemUploader>(
        &mock_sync_service_, identity_test_env_.identity_manager());
    const Container container = CreateTestContainer(*uploader, container_id);
    base::OnceCallback<void(UploadOutcome)> captured_cb;
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _))
        .WillOnce([&](const ContainerId&, const std::string&, std::string,
                      base::OnceCallback<void(UploadOutcome)> cb) {
          captured_cb = std::move(cb);
        });

    bool completed = false;
    uploader->Upload(
        container, "payload",
        base::BindOnce(
            [](std::unique_ptr<TabContextItemUploader>* uploader_ptr,
               bool* completed_ptr, UploadResult result) {
              EXPECT_TRUE(result.has_value());
              *completed_ptr = true;
              uploader_ptr->reset();
            },
            &uploader, &completed));

    std::move(captured_cb).Run(UploadOutcome::kSucceeded);
    task_environment_.FastForwardBy(base::Seconds(1));
    EXPECT_TRUE(completed);
    EXPECT_EQ(uploader, nullptr);
  }

  // Timeout path.
  {
    auto uploader = std::make_unique<TabContextItemUploader>(
        &mock_sync_service_, identity_test_env_.identity_manager());
    const Container container = CreateTestContainer(*uploader, container_id);
    EXPECT_CALL(mock_sync_service_, UploadPageContext(container_id, _, _, _));

    bool timed_out = false;
    uploader->Upload(
        container, "payload",
        base::BindOnce(
            [](std::unique_ptr<TabContextItemUploader>* uploader_ptr,
               bool* timed_out_ptr, UploadResult result) {
              EXPECT_EQ(result.error(), TabContextUploadError::kTimedOut);
              *timed_out_ptr = true;
              uploader_ptr->reset();
            },
            &uploader, &timed_out));

    task_environment_.FastForwardBy(base::Seconds(10));
    EXPECT_TRUE(timed_out);
    EXPECT_EQ(uploader, nullptr);
  }
}

}  // namespace
}  // namespace actor
