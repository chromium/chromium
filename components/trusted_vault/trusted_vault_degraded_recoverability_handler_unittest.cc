// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/trusted_vault_degraded_recoverability_handler.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "base/time/time.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/local_domains_storage.h"
#include "components/trusted_vault/proto/local_trusted_vault.pb.h"
#include "components/trusted_vault/proto_time_conversion.h"
#include "components/trusted_vault/securebox.h"
#include "components/trusted_vault/standalone_trusted_vault_storage.h"
#include "components/trusted_vault/test/fake_local_domains_storage_file_access.h"
#include "components/trusted_vault/test/mock_trusted_vault_throttling_connection.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_server_constants.h"
#include "google_apis/gaia/gaia_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace trusted_vault {
namespace {

using testing::_;
using testing::Eq;

CoreAccountInfo MakeAccountInfoWithGaiaId(const std::string& gaia_id) {
  CoreAccountInfo account_info;
  account_info.gaia = GaiaId(gaia_id);
  return account_info;
}

MATCHER_P(DegradedRecoverabilityStateEq, expected_state, "") {
  const trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState&
      given_state = arg;
  return given_state.degraded_recoverability_value() ==
             expected_state.degraded_recoverability_value() &&
         given_state.last_refresh_time_millis_since_unix_epoch() ==
             expected_state.last_refresh_time_millis_since_unix_epoch();
}

class MockObserver
    : public TrustedVaultDegradedRecoverabilityHandler::Observer {
 public:
  MockObserver() = default;
  ~MockObserver() override = default;

  MOCK_METHOD(void,
              OnDegradedRecoverabilityChanged,
              (SecurityDomainId),
              (override));
};

class TrustedVaultDegradedRecoverabilityHandlerTest : public ::testing::Test {
 public:
  TrustedVaultDegradedRecoverabilityHandlerTest() {
    auto file_access = std::make_unique<FakeLocalDomainsStorageFileAccess>();
    file_access_ = file_access.get();
    storage_ = LocalDomainsStorage::CreateForTesting(std::move(file_access));
    storage_->ReadDataFromDisk();
  }
  ~TrustedVaultDegradedRecoverabilityHandlerTest() override = default;

  base::test::SingleThreadTaskEnvironment& task_environment() {
    return task_environment_;
  }

  base::TimeDelta short_refresh_period() const {
    return TrustedVaultDegradedRecoverabilityHandler::
        kShortDegradedRecoverabilityRefreshPeriod;
  }

  base::TimeDelta long_refresh_period() const {
    return TrustedVaultDegradedRecoverabilityHandler::
        kLongDegradedRecoverabilityRefreshPeriod;
  }

  DegradedRecoverabilityStorage* storage() { return storage_.get(); }

 protected:
  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<LocalDomainsStorage> storage_;
  raw_ptr<FakeLocalDomainsStorageFileAccess> file_access_ = nullptr;
};

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldRecordTheDegradedRecoverabilityValueOnStart) {
  base::HistogramTester histogram_tester;
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockObserver> observer;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState
      degraded_recoverability_state;
  degraded_recoverability_state.set_degraded_recoverability_value(
      trusted_vault_pb::DegradedRecoverabilityValue::kNotDegraded);
  storage()->SetDegradedRecoverabilityState(account_info.gaia,
                                            SecurityDomainId::kChromeSync,
                                            degraded_recoverability_state);

  std::unique_ptr<TrustedVaultDegradedRecoverabilityHandler> scheduler =
      std::make_unique<TrustedVaultDegradedRecoverabilityHandler>(
          &connection, &observer, storage(), account_info,
          SecurityDomainId::kChromeSync);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.TrustedVaultDegradedRecoverabilityValue.ChromeSync",
      /*sample=*/trusted_vault_pb::DegradedRecoverabilityValue::kNotDegraded,
      /*expected_bucket_count=*/0);

  // Start the scheduler.
  scheduler->GetIsRecoverabilityDegraded(base::DoNothing());
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.TrustedVaultDegradedRecoverabilityValue.ChromeSync",
      /*sample=*/trusted_vault_pb::DegradedRecoverabilityValue::kNotDegraded,
      /*expected_bucket_count=*/1);
}

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldPendTheCallbackUntilTheFirstRefreshIsCalled) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockObserver> observer;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  // Empty state in storage indicates that this is the first initialization and
  // new state needs to be fetched immediately.
  std::unique_ptr<TrustedVaultDegradedRecoverabilityHandler> scheduler =
      std::make_unique<TrustedVaultDegradedRecoverabilityHandler>(
          &connection, &observer, storage(), account_info,
          SecurityDomainId::kChromeSync);
  base::MockCallback<base::OnceCallback<void(bool)>> completion_callback;

  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce([](const CoreAccountInfo&, SecurityDomainId,
                   MockTrustedVaultThrottlingConnection::
                       DownloadSecurityDomainStateCallback callback) {
        std::move(callback).Run(SecurityDomainState{
            .recoverability_status =
                TrustedVaultRecoverabilityStatus::kDegraded});
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  EXPECT_CALL(completion_callback, Run(true));
  scheduler->GetIsRecoverabilityDegraded(completion_callback.Get());
  task_environment().FastForwardBy(base::Milliseconds(1));
}

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldInvokeTheCallbackImmediatelyWhenTheFirstRefreshIsAlreadyCalled) {
  // Note: The first Refresh() could already be happened on a previous handler
  // instance.
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockObserver> observer;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState
      degraded_recoverability_state;
  degraded_recoverability_state.set_degraded_recoverability_value(
      trusted_vault_pb::DegradedRecoverabilityValue::kNotDegraded);
  degraded_recoverability_state.set_last_refresh_time_millis_since_unix_epoch(
      TimeToProtoTime(base::Time::Now()));
  storage()->SetDegradedRecoverabilityState(account_info.gaia,
                                            SecurityDomainId::kChromeSync,
                                            degraded_recoverability_state);

  std::unique_ptr<TrustedVaultDegradedRecoverabilityHandler> scheduler =
      std::make_unique<TrustedVaultDegradedRecoverabilityHandler>(
          &connection, &observer, storage(), account_info,
          SecurityDomainId::kChromeSync);
  base::MockCallback<base::OnceCallback<void(bool)>> completion_callback;

  EXPECT_CALL(connection, DownloadSecurityDomainState).Times(0);
  EXPECT_CALL(completion_callback, Run(false));
  scheduler->GetIsRecoverabilityDegraded(completion_callback.Get());
}

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldRefreshImmediatelyAndRecordTheReason) {
  base::HistogramTester histogram_tester;
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  ON_CALL(connection,
          DownloadSecurityDomainState(Eq(account_info),
                                      Eq(SecurityDomainId::kChromeSync), _))
      .WillByDefault([](const CoreAccountInfo&, SecurityDomainId,
                        MockTrustedVaultThrottlingConnection::
                            DownloadSecurityDomainStateCallback callback) {
        std::move(callback).Run(SecurityDomainState{
            .recoverability_status =
                TrustedVaultRecoverabilityStatus::kNotDegraded});
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  testing::NiceMock<MockObserver> observer;

  // Empty state in storage indicates that this is the first initialization and
  // new state needs to be fetched immediately.
  std::unique_ptr<TrustedVaultDegradedRecoverabilityHandler> scheduler =
      std::make_unique<TrustedVaultDegradedRecoverabilityHandler>(
          &connection, &observer, storage(), account_info,
          SecurityDomainId::kChromeSync);
  // Start the scheduler.
  scheduler->GetIsRecoverabilityDegraded(base::DoNothing());
  // Moving the time forward by one millisecond to make sure that the first
  // refresh had called.
  task_environment().FastForwardBy(base::Milliseconds(1));

  EXPECT_CALL(connection, DownloadSecurityDomainState);
  scheduler->HintDegradedRecoverabilityChanged(
      TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA::
          kPersistentAuthErrorResolved);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.TrustedVaultHintDegradedRecoverabilityChangedReason."
      "ChromeSync",
      /*sample=*/
      TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA::
          kPersistentAuthErrorResolved,
      /*expected_bucket_count=*/1);
}

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldRefreshOncePerShortPeriod) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockObserver> observer;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState
      degraded_recoverability_state;
  degraded_recoverability_state.set_degraded_recoverability_value(
      trusted_vault_pb::DegradedRecoverabilityValue::kDegraded);
  degraded_recoverability_state.set_last_refresh_time_millis_since_unix_epoch(
      TimeToProtoTime(base::Time::Now()));
  storage()->SetDegradedRecoverabilityState(account_info.gaia,
                                            SecurityDomainId::kChromeSync,
                                            degraded_recoverability_state);

  std::unique_ptr<TrustedVaultDegradedRecoverabilityHandler> scheduler =
      std::make_unique<TrustedVaultDegradedRecoverabilityHandler>(
          &connection, &observer, storage(), account_info,
          SecurityDomainId::kChromeSync);
  // Start the scheduler.
  scheduler->GetIsRecoverabilityDegraded(base::DoNothing());

  EXPECT_CALL(connection, DownloadSecurityDomainState);
  task_environment().FastForwardBy(short_refresh_period() +
                                   base::Milliseconds(1));
}

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldRefreshOncePerLongPeriod) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockObserver> observer;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState
      degraded_recoverability_state;
  degraded_recoverability_state.set_degraded_recoverability_value(
      trusted_vault_pb::DegradedRecoverabilityValue::kNotDegraded);
  degraded_recoverability_state.set_last_refresh_time_millis_since_unix_epoch(
      TimeToProtoTime(base::Time::Now()));
  storage()->SetDegradedRecoverabilityState(account_info.gaia,
                                            SecurityDomainId::kChromeSync,
                                            degraded_recoverability_state);

  std::unique_ptr<TrustedVaultDegradedRecoverabilityHandler> scheduler =
      std::make_unique<TrustedVaultDegradedRecoverabilityHandler>(
          &connection, &observer, storage(), account_info,
          SecurityDomainId::kChromeSync);
  // Start the scheduler.
  scheduler->GetIsRecoverabilityDegraded(base::DoNothing());

  EXPECT_CALL(connection, DownloadSecurityDomainState).Times(0);
  task_environment().FastForwardBy(short_refresh_period() +
                                   base::Milliseconds(1));
  testing::Mock::VerifyAndClearExpectations(&connection);

  EXPECT_CALL(connection, DownloadSecurityDomainState);
  task_environment().FastForwardBy(long_refresh_period() -
                                   short_refresh_period());
}

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldSwitchToShortPeriod) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockObserver> observer;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  // Passing empty LocalDegradedRecoverability state indicates that this is the
  // first initialization and new state needs to be fetched immediately.
  std::unique_ptr<TrustedVaultDegradedRecoverabilityHandler> scheduler =
      std::make_unique<TrustedVaultDegradedRecoverabilityHandler>(
          &connection, &observer, storage(), account_info,
          SecurityDomainId::kChromeSync);

  // Make handler aware about degraded recoverability.
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce([](const CoreAccountInfo&, SecurityDomainId,
                   MockTrustedVaultThrottlingConnection::
                       DownloadSecurityDomainStateCallback callback) {
        std::move(callback).Run(SecurityDomainState{
            .recoverability_status =
                TrustedVaultRecoverabilityStatus::kDegraded});
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  EXPECT_CALL(observer,
              OnDegradedRecoverabilityChanged(SecurityDomainId::kChromeSync));
  // Start the scheduler.
  scheduler->GetIsRecoverabilityDegraded(base::DoNothing());
  task_environment().FastForwardBy(base::Milliseconds(1));
  testing::Mock::VerifyAndClearExpectations(&connection);

  // Verify that handler switches to short polling period.
  EXPECT_CALL(connection, DownloadSecurityDomainState);
  task_environment().FastForwardBy(short_refresh_period() +
                                   base::Milliseconds(1));
}

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldSwitchToLongPeriod) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockObserver> observer;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState
      degraded_recoverability_state;
  degraded_recoverability_state.set_degraded_recoverability_value(
      trusted_vault_pb::DegradedRecoverabilityValue::kDegraded);
  degraded_recoverability_state.set_last_refresh_time_millis_since_unix_epoch(
      TimeToProtoTime(base::Time::Now()));
  storage()->SetDegradedRecoverabilityState(account_info.gaia,
                                            SecurityDomainId::kChromeSync,
                                            degraded_recoverability_state);

  std::unique_ptr<TrustedVaultDegradedRecoverabilityHandler> scheduler =
      std::make_unique<TrustedVaultDegradedRecoverabilityHandler>(
          &connection, &observer, storage(), account_info,
          SecurityDomainId::kChromeSync);
  // Start the scheduler.
  scheduler->GetIsRecoverabilityDegraded(base::DoNothing());

  // Make handler aware about degraded recoverability.
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce([](const CoreAccountInfo&, SecurityDomainId,
                   MockTrustedVaultThrottlingConnection::
                       DownloadSecurityDomainStateCallback callback) {
        std::move(callback).Run(SecurityDomainState{
            .recoverability_status =
                TrustedVaultRecoverabilityStatus::kNotDegraded});
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  EXPECT_CALL(observer,
              OnDegradedRecoverabilityChanged(SecurityDomainId::kChromeSync));
  task_environment().FastForwardBy(short_refresh_period() +
                                   base::Milliseconds(1));
  testing::Mock::VerifyAndClearExpectations(&connection);

  // Verify that handler switches to long polling period.

  EXPECT_CALL(connection, DownloadSecurityDomainState).Times(0);
  task_environment().FastForwardBy(short_refresh_period() +
                                   base::Milliseconds(1));
  testing::Mock::VerifyAndClearExpectations(&connection);

  EXPECT_CALL(connection, DownloadSecurityDomainState);
  task_environment().FastForwardBy(long_refresh_period() -
                                   short_refresh_period());
}

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldWriteTheStateImmediatelyWithRecoverabilityDegradedAndCurrentTime) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  ON_CALL(connection,
          DownloadSecurityDomainState(Eq(account_info),
                                      Eq(SecurityDomainId::kChromeSync), _))
      .WillByDefault([](const CoreAccountInfo&, SecurityDomainId,
                        MockTrustedVaultThrottlingConnection::
                            DownloadSecurityDomainStateCallback callback) {
        std::move(callback).Run(SecurityDomainState{
            .recoverability_status =
                TrustedVaultRecoverabilityStatus::kNotDegraded});
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  testing::NiceMock<MockObserver> observer;

  // Passing empty LocalDegradedRecoverability state indicates that this is the
  // first initialization and new state needs to be fetched immediately.
  std::unique_ptr<TrustedVaultDegradedRecoverabilityHandler> scheduler =
      std::make_unique<TrustedVaultDegradedRecoverabilityHandler>(
          &connection, &observer, storage(), account_info,
          SecurityDomainId::kChromeSync);
  // Start the scheduler.
  scheduler->GetIsRecoverabilityDegraded(base::DoNothing());
  // Moving the time forward by one millisecond to make sure that the first
  // refresh had called.
  task_environment().FastForwardBy(base::Milliseconds(1));

  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState expected_state;
  expected_state.set_degraded_recoverability_value(
      trusted_vault_pb::DegradedRecoverabilityValue::kDegraded);
  // Since the time is not moving, the `Time::Now()` is expected to be written.
  expected_state.set_last_refresh_time_millis_since_unix_epoch(
      TimeToProtoTime(base::Time::Now()));

  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce([](const CoreAccountInfo&, SecurityDomainId,
                   MockTrustedVaultThrottlingConnection::
                       DownloadSecurityDomainStateCallback callback) {
        std::move(callback).Run(SecurityDomainState{
            .recoverability_status =
                TrustedVaultRecoverabilityStatus::kDegraded});
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  scheduler->HintDegradedRecoverabilityChanged(
      TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA());

  EXPECT_THAT(storage()->GetDegradedRecoverabilityState(
                  account_info.gaia, SecurityDomainId::kChromeSync),
              DegradedRecoverabilityStateEq(expected_state));
}

TEST_F(
    TrustedVaultDegradedRecoverabilityHandlerTest,
    ShouldWriteTheStateImmediatelyWithRecoverabilityNotDegradedAndCurrentTime) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  ON_CALL(connection,
          DownloadSecurityDomainState(Eq(account_info),
                                      Eq(SecurityDomainId::kChromeSync), _))
      .WillByDefault([](const CoreAccountInfo&, SecurityDomainId,
                        MockTrustedVaultThrottlingConnection::
                            DownloadSecurityDomainStateCallback callback) {
        std::move(callback).Run(SecurityDomainState{
            .recoverability_status =
                TrustedVaultRecoverabilityStatus::kDegraded});
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  testing::NiceMock<MockObserver> observer;

  // Passing empty LocalDegradedRecoverability state indicates that this is the
  // first initialization and new state needs to be fetched immediately.
  std::unique_ptr<TrustedVaultDegradedRecoverabilityHandler> scheduler =
      std::make_unique<TrustedVaultDegradedRecoverabilityHandler>(
          &connection, &observer, storage(), account_info,
          SecurityDomainId::kChromeSync);
  // Start the scheduler.
  scheduler->GetIsRecoverabilityDegraded(base::DoNothing());
  // Moving the time forward by one millisecond to make sure that the first
  // refresh had called.
  task_environment().FastForwardBy(base::Milliseconds(1));

  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState expected_state;
  expected_state.set_degraded_recoverability_value(
      trusted_vault_pb::DegradedRecoverabilityValue::kNotDegraded);
  // Since the time is not moving, the `Time::Now()` is expected to be written.
  expected_state.set_last_refresh_time_millis_since_unix_epoch(
      TimeToProtoTime(base::Time::Now()));

  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce([](const CoreAccountInfo&, SecurityDomainId,
                   MockTrustedVaultThrottlingConnection::
                       DownloadSecurityDomainStateCallback callback) {
        std::move(callback).Run(SecurityDomainState{
            .recoverability_status =
                TrustedVaultRecoverabilityStatus::kNotDegraded});
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  scheduler->HintDegradedRecoverabilityChanged(
      TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA());

  EXPECT_THAT(storage()->GetDegradedRecoverabilityState(
                  account_info.gaia, SecurityDomainId::kChromeSync),
              DegradedRecoverabilityStateEq(expected_state));
}

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldComputeTheNextRefreshTimeBasedOnTheStoredState) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockObserver> observer;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState
      degraded_recoverability_state;
  degraded_recoverability_state.set_last_refresh_time_millis_since_unix_epoch(
      TimeToProtoTime(base::Time::Now() - base::Minutes(1)));
  storage()->SetDegradedRecoverabilityState(account_info.gaia,
                                            SecurityDomainId::kChromeSync,
                                            degraded_recoverability_state);

  EXPECT_CALL(connection, DownloadSecurityDomainState);
  std::unique_ptr<TrustedVaultDegradedRecoverabilityHandler> scheduler =
      std::make_unique<TrustedVaultDegradedRecoverabilityHandler>(
          &connection, &observer, storage(), account_info,
          SecurityDomainId::kChromeSync);
  // Start the scheduler.
  scheduler->GetIsRecoverabilityDegraded(base::DoNothing());
  task_environment().FastForwardBy(long_refresh_period() - base::Minutes(1) +
                                   base::Milliseconds(1));
}

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldRecordDegradedRecoverabilityStatusOnRequestCompletion) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockObserver> observer;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  // Start the handler, this will trigger the first request.
  std::unique_ptr<TrustedVaultDegradedRecoverabilityHandler>
      degraded_recoverability_handler =
          std::make_unique<TrustedVaultDegradedRecoverabilityHandler>(
              &connection, &observer, storage(), account_info,
              SecurityDomainId::kChromeSync);
  {
    base::RunLoop run_loop;
    ON_CALL(connection,
            DownloadSecurityDomainState(Eq(account_info),
                                        Eq(SecurityDomainId::kChromeSync), _))
        .WillByDefault([&](const CoreAccountInfo&, SecurityDomainId,
                           MockTrustedVaultThrottlingConnection::
                               DownloadSecurityDomainStateCallback callback) {
          std::move(callback).Run(SecurityDomainState{
              .recoverability_status =
                  TrustedVaultRecoverabilityStatus::kNotDegraded});
          run_loop.Quit();
          return std::make_unique<TrustedVaultConnection::Request>();
        });

    base::HistogramTester histogram_tester;
    // This will start the handler and trigger the first request.
    degraded_recoverability_handler->GetIsRecoverabilityDegraded(
        base::DoNothing());
    run_loop.Run();
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.RecoverabilityStatusOnRequestCompletion.ChromeSync",
        /*sample=*/
        TrustedVaultRecoverabilityStatus::kNotDegraded,
        /*expected_bucket_count=*/1);
  }

  {
    base::RunLoop run_loop;
    ON_CALL(connection,
            DownloadSecurityDomainState(Eq(account_info),
                                        Eq(SecurityDomainId::kChromeSync), _))
        .WillByDefault([&](const CoreAccountInfo&, SecurityDomainId,
                           MockTrustedVaultThrottlingConnection::
                               DownloadSecurityDomainStateCallback callback) {
          std::move(callback).Run(SecurityDomainState{
              .recoverability_status =
                  TrustedVaultRecoverabilityStatus::kDegraded});
          run_loop.Quit();
          return std::make_unique<TrustedVaultConnection::Request>();
        });

    base::HistogramTester histogram_tester;
    // This will force a request.
    degraded_recoverability_handler->HintDegradedRecoverabilityChanged(
        TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA());
    run_loop.Run();
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.RecoverabilityStatusOnRequestCompletion.ChromeSync",
        /*sample=*/
        TrustedVaultRecoverabilityStatus::kDegraded,
        /*expected_bucket_count=*/1);
  }

  {
    base::RunLoop run_loop;
    ON_CALL(connection,
            DownloadSecurityDomainState(Eq(account_info),
                                        Eq(SecurityDomainId::kChromeSync), _))
        .WillByDefault([&](const CoreAccountInfo&, SecurityDomainId,
                           MockTrustedVaultThrottlingConnection::
                               DownloadSecurityDomainStateCallback callback) {
          std::move(callback).Run(SecurityDomainState{
              .recoverability_status =
                  TrustedVaultRecoverabilityStatus::kError});
          run_loop.Quit();
          return std::make_unique<TrustedVaultConnection::Request>();
        });

    base::HistogramTester histogram_tester;
    // This will force a request.
    degraded_recoverability_handler->HintDegradedRecoverabilityChanged(
        TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA());
    run_loop.Run();
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.RecoverabilityStatusOnRequestCompletion.ChromeSync",
        /*sample=*/
        TrustedVaultRecoverabilityStatus::kError,
        /*expected_bucket_count=*/1);
  }
}

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldRecordHistogramsForPasskeysSecurityDomain) {
  base::HistogramTester histogram_tester;
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockObserver> observer;

  ON_CALL(connection,
          DownloadSecurityDomainState(_, Eq(SecurityDomainId::kPasskeys), _))
      .WillByDefault([](const CoreAccountInfo&, SecurityDomainId,
                        MockTrustedVaultThrottlingConnection::
                            DownloadSecurityDomainStateCallback callback) {
        std::move(callback).Run(SecurityDomainState{
            .recoverability_status =
                TrustedVaultRecoverabilityStatus::kNotDegraded});
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  TrustedVaultDegradedRecoverabilityHandler handler(
      &connection, &observer, storage(), MakeAccountInfoWithGaiaId("user"),
      SecurityDomainId::kPasskeys);

  handler.GetIsRecoverabilityDegraded(base::DoNothing());
  task_environment().FastForwardBy(base::Milliseconds(1));
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.TrustedVaultDegradedRecoverabilityValue.HwProtected",
      trusted_vault_pb::DegradedRecoverabilityValue::kUnknown, 1);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.RecoverabilityStatusOnRequestCompletion.HwProtected",
      TrustedVaultRecoverabilityStatus::kNotDegraded, 1);

  handler.HintDegradedRecoverabilityChanged(
      TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA::
          kPersistentAuthErrorResolved);
  histogram_tester.ExpectUniqueSample(
      "TrustedVault.TrustedVaultHintDegradedRecoverabilityChangedReason."
      "HwProtected",
      TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA::
          kPersistentAuthErrorResolved,
      1);
}

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldResetCachedStateStopRefreshAndNotifyObserver) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockObserver> observer;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState degraded_state;
  degraded_state.set_degraded_recoverability_value(
      trusted_vault_pb::DegradedRecoverabilityValue::kDegraded);
  degraded_state.set_last_refresh_time_millis_since_unix_epoch(
      TimeToProtoTime(base::Time::Now()));
  storage()->SetDegradedRecoverabilityState(
      account_info.gaia, SecurityDomainId::kChromeSync, degraded_state);

  TrustedVaultDegradedRecoverabilityHandler handler(
      &connection, &observer, storage(), account_info,
      SecurityDomainId::kChromeSync);

  // Start the handler so its periodic refresh timer is running.
  base::MockCallback<base::OnceCallback<void(bool)>> initial_cb;
  EXPECT_CALL(initial_cb, Run(true));
  handler.GetIsRecoverabilityDegraded(initial_cb.Get());

  // Resetting clears cached state, notifies the observer, and stops scheduled
  // refreshes without triggering a network request on its own.
  EXPECT_CALL(observer,
              OnDegradedRecoverabilityChanged(SecurityDomainId::kChromeSync));
  EXPECT_CALL(connection, DownloadSecurityDomainState).Times(0);
  handler.Reset();
  task_environment().FastForwardBy(long_refresh_period() +
                                   base::Milliseconds(1));
  testing::Mock::VerifyAndClearExpectations(&connection);
  testing::Mock::VerifyAndClearExpectations(&observer);

  // A subsequent query fetches fresh state instead of returning cached `true`.
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce([](const CoreAccountInfo&, SecurityDomainId,
                   MockTrustedVaultThrottlingConnection::
                       DownloadSecurityDomainStateCallback callback) {
        std::move(callback).Run(SecurityDomainState{
            .recoverability_status =
                TrustedVaultRecoverabilityStatus::kNotDegraded});
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  base::MockCallback<base::OnceCallback<void(bool)>> refreshed_cb;
  EXPECT_CALL(refreshed_cb, Run(false));
  handler.GetIsRecoverabilityDegraded(refreshed_cb.Get());
  task_environment().FastForwardBy(base::Milliseconds(1));
}

TEST_F(TrustedVaultDegradedRecoverabilityHandlerTest,
       ShouldResolvePendingCallbackOnReset) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockObserver> observer;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  TrustedVaultDegradedRecoverabilityHandler handler(
      &connection, &observer, storage(), account_info,
      SecurityDomainId::kChromeSync);

  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce([](const CoreAccountInfo&, SecurityDomainId,
                   MockTrustedVaultThrottlingConnection::
                       DownloadSecurityDomainStateCallback) {
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  base::MockCallback<base::OnceCallback<void(bool)>> pending_cb;
  handler.GetIsRecoverabilityDegraded(pending_cb.Get());
  task_environment().FastForwardBy(base::Milliseconds(1));

  // Cached state was still unknown, so Reset() resolves the pending callback
  // with `false` without notifying the observer.
  EXPECT_CALL(pending_cb, Run(false));
  EXPECT_CALL(observer, OnDegradedRecoverabilityChanged).Times(0);
  handler.Reset();
}

}  // namespace
}  // namespace trusted_vault
