// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/trusted_vault/domain_state_handler_impl.h"

#include <memory>
#include <string>
#include <tuple>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/trusted_vault/domain_state_handler.h"
#include "components/trusted_vault/local_domains_storage.h"
#include "components/trusted_vault/proto/local_trusted_vault.pb.h"
#include "components/trusted_vault/proto_time_conversion.h"
#include "components/trusted_vault/standalone_trusted_vault_server_constants.h"
#include "components/trusted_vault/standalone_trusted_vault_storage.h"
#include "components/trusted_vault/test/fake_local_domains_storage_file_access.h"
#include "components/trusted_vault/test/mock_trusted_vault_throttling_connection.h"
#include "components/trusted_vault/trusted_vault_client.h"
#include "components/trusted_vault/trusted_vault_connection.h"
#include "components/trusted_vault/trusted_vault_histograms.h"
#include "components/trusted_vault/trusted_vault_key_and_version.h"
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

class MockDelegate : public DomainStateHandler::Delegate {
 public:
  MockDelegate() = default;
  ~MockDelegate() override = default;

  MOCK_METHOD(void,
              OnDegradedRecoverabilityChanged,
              (SecurityDomainId),
              (override));
  MOCK_METHOD(void,
              FetchKeys,
              (const CoreAccountInfo&,
               SecurityDomainId,
               DomainStateHandler::FetchKeysCallback),
              (override));
};

class DomainStateHandlerImplTest : public ::testing::Test {
 public:
  DomainStateHandlerImplTest() {
    auto file_access = std::make_unique<FakeLocalDomainsStorageFileAccess>();
    file_access_ = file_access.get();
    storage_ = LocalDomainsStorage::CreateForTesting(std::move(file_access));
    storage_->ReadDataFromDisk();
  }
  ~DomainStateHandlerImplTest() override = default;

  base::test::SingleThreadTaskEnvironment& task_environment() {
    return task_environment_;
  }

  base::TimeDelta short_refresh_period() const {
    return DomainStateHandlerImpl::kShortDegradedRecoverabilityRefreshPeriod;
  }

  base::TimeDelta long_refresh_period() const {
    return DomainStateHandlerImpl::kLongDegradedRecoverabilityRefreshPeriod;
  }

  StandaloneTrustedVaultStorage* storage() { return storage_.get(); }

  void FlushPostedTasks() {
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, run_loop.QuitClosure());
    run_loop.Run();
  }

  // TODO(crbug.com/597707930): Move a shared cancelable test `Request` helper
  // into `components/trusted_vault/test/` instead of posting callbacks via the
  // test fixture's `WeakPtrFactory`.
  auto RespondAsyncWithState(SecurityDomainState state) {
    base::WeakPtr<DomainStateHandlerImplTest> weak_this =
        weak_ptr_factory_.GetWeakPtr();
    return [weak_this, state](const CoreAccountInfo&, SecurityDomainId,
                              MockTrustedVaultThrottlingConnection::
                                  DownloadSecurityDomainStateCallback callback)
               -> std::unique_ptr<TrustedVaultConnection::Request> {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(&DomainStateHandlerImplTest::RunStateCallback,
                         weak_this, std::move(callback), state));
      return std::make_unique<TrustedVaultConnection::Request>();
    };
  }

  auto RespondAsyncWithStateAndQuit(SecurityDomainState state,
                                    base::OnceClosure quit_closure) {
    base::WeakPtr<DomainStateHandlerImplTest> weak_this =
        weak_ptr_factory_.GetWeakPtr();
    return [weak_this, state, quit_closure = std::move(quit_closure)](
               const CoreAccountInfo&, SecurityDomainId,
               MockTrustedVaultThrottlingConnection::
                   DownloadSecurityDomainStateCallback callback) mutable
               -> std::unique_ptr<TrustedVaultConnection::Request> {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE,
          base::BindOnce(
              &DomainStateHandlerImplTest::RunStateCallback, weak_this,
              std::move(callback).Then(std::move(quit_closure)), state));
      return std::make_unique<TrustedVaultConnection::Request>();
    };
  }

 protected:
  void RunStateCallback(
      MockTrustedVaultThrottlingConnection::DownloadSecurityDomainStateCallback
          callback,
      SecurityDomainState state) {
    std::move(callback).Run(state);
  }

  base::test::SingleThreadTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  std::unique_ptr<LocalDomainsStorage> storage_;
  raw_ptr<FakeLocalDomainsStorageFileAccess> file_access_ = nullptr;
  base::WeakPtrFactory<DomainStateHandlerImplTest> weak_ptr_factory_{this};
};

TEST_F(DomainStateHandlerImplTest,
       ShouldRecordTheDegradedRecoverabilityValueOnStart) {
  base::HistogramTester histogram_tester;
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState
      degraded_recoverability_state;
  degraded_recoverability_state.set_degraded_recoverability_value(
      trusted_vault_pb::DegradedRecoverabilityValue::kNotDegraded);
  storage()->SetDegradedRecoverabilityState(account_info.gaia,
                                            SecurityDomainId::kChromeSync,
                                            degraded_recoverability_state);

  std::unique_ptr<DomainStateHandlerImpl> scheduler =
      std::make_unique<DomainStateHandlerImpl>(
          &connection, &delegate, storage(), storage(), account_info,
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

TEST_F(DomainStateHandlerImplTest,
       ShouldPendTheCallbackUntilTheFirstRefreshIsCalled) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  // Empty state in storage indicates that this is the first initialization and
  // new state needs to be fetched immediately.
  std::unique_ptr<DomainStateHandlerImpl> scheduler =
      std::make_unique<DomainStateHandlerImpl>(
          &connection, &delegate, storage(), storage(), account_info,
          SecurityDomainId::kChromeSync);
  base::test::TestFuture<bool> future1;
  base::test::TestFuture<bool> future2;

  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce(RespondAsyncWithState(SecurityDomainState{
          .recoverability_status =
              TrustedVaultRecoverabilityStatus::kDegraded}));
  scheduler->GetIsRecoverabilityDegraded(future1.GetCallback());
  scheduler->GetIsRecoverabilityDegraded(future2.GetCallback());
  EXPECT_TRUE(future1.Get());
  EXPECT_TRUE(future2.Get());
}

TEST_F(DomainStateHandlerImplTest,
       ShouldInvokeTheCallbackImmediatelyWhenTheFirstRefreshIsAlreadyCalled) {
  // Note: The first Refresh() could already be happened on a previous handler
  // instance.
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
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

  std::unique_ptr<DomainStateHandlerImpl> scheduler =
      std::make_unique<DomainStateHandlerImpl>(
          &connection, &delegate, storage(), storage(), account_info,
          SecurityDomainId::kChromeSync);
  base::test::TestFuture<bool> future;

  EXPECT_CALL(connection, DownloadSecurityDomainState).Times(0);
  scheduler->GetIsRecoverabilityDegraded(future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_FALSE(future.Get());
}

TEST_F(DomainStateHandlerImplTest, ShouldRefreshImmediatelyAndRecordTheReason) {
  base::HistogramTester histogram_tester;
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  ON_CALL(connection,
          DownloadSecurityDomainState(Eq(account_info),
                                      Eq(SecurityDomainId::kChromeSync), _))
      .WillByDefault(RespondAsyncWithState(SecurityDomainState{
          .recoverability_status =
              TrustedVaultRecoverabilityStatus::kNotDegraded}));
  testing::NiceMock<MockDelegate> delegate;

  // Empty state in storage indicates that this is the first initialization and
  // new state needs to be fetched immediately.
  std::unique_ptr<DomainStateHandlerImpl> scheduler =
      std::make_unique<DomainStateHandlerImpl>(
          &connection, &delegate, storage(), storage(), account_info,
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

TEST_F(DomainStateHandlerImplTest, ShouldRefreshOncePerShortPeriod) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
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

  std::unique_ptr<DomainStateHandlerImpl> scheduler =
      std::make_unique<DomainStateHandlerImpl>(
          &connection, &delegate, storage(), storage(), account_info,
          SecurityDomainId::kChromeSync);
  // Start the scheduler.
  scheduler->GetIsRecoverabilityDegraded(base::DoNothing());

  EXPECT_CALL(connection, DownloadSecurityDomainState);
  task_environment().FastForwardBy(short_refresh_period() +
                                   base::Milliseconds(1));
}

TEST_F(DomainStateHandlerImplTest, ShouldRefreshOncePerLongPeriod) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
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

  std::unique_ptr<DomainStateHandlerImpl> scheduler =
      std::make_unique<DomainStateHandlerImpl>(
          &connection, &delegate, storage(), storage(), account_info,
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

TEST_F(DomainStateHandlerImplTest, ShouldSwitchToShortPeriod) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  // Passing empty LocalDegradedRecoverability state indicates that this is the
  // first initialization and new state needs to be fetched immediately.
  std::unique_ptr<DomainStateHandlerImpl> scheduler =
      std::make_unique<DomainStateHandlerImpl>(
          &connection, &delegate, storage(), storage(), account_info,
          SecurityDomainId::kChromeSync);

  // Make handler aware about degraded recoverability.
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce(RespondAsyncWithState(SecurityDomainState{
          .recoverability_status =
              TrustedVaultRecoverabilityStatus::kDegraded}));
  EXPECT_CALL(delegate,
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

TEST_F(DomainStateHandlerImplTest, ShouldSwitchToLongPeriod) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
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

  std::unique_ptr<DomainStateHandlerImpl> scheduler =
      std::make_unique<DomainStateHandlerImpl>(
          &connection, &delegate, storage(), storage(), account_info,
          SecurityDomainId::kChromeSync);
  // Start the scheduler.
  scheduler->GetIsRecoverabilityDegraded(base::DoNothing());

  // Make handler aware about degraded recoverability.
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce(RespondAsyncWithState(SecurityDomainState{
          .recoverability_status =
              TrustedVaultRecoverabilityStatus::kNotDegraded}));
  EXPECT_CALL(delegate,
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

TEST_F(DomainStateHandlerImplTest,
       ShouldWriteTheStateImmediatelyWithRecoverabilityDegradedAndCurrentTime) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  ON_CALL(connection,
          DownloadSecurityDomainState(Eq(account_info),
                                      Eq(SecurityDomainId::kChromeSync), _))
      .WillByDefault(RespondAsyncWithState(SecurityDomainState{
          .recoverability_status =
              TrustedVaultRecoverabilityStatus::kNotDegraded}));
  testing::NiceMock<MockDelegate> delegate;

  // Passing empty LocalDegradedRecoverability state indicates that this is the
  // first initialization and new state needs to be fetched immediately.
  std::unique_ptr<DomainStateHandlerImpl> scheduler =
      std::make_unique<DomainStateHandlerImpl>(
          &connection, &delegate, storage(), storage(), account_info,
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

  base::RunLoop run_loop;
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce(RespondAsyncWithStateAndQuit(
          SecurityDomainState{.recoverability_status =
                                  TrustedVaultRecoverabilityStatus::kDegraded},
          run_loop.QuitClosure()));
  scheduler->HintDegradedRecoverabilityChanged(
      TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA());
  run_loop.Run();

  EXPECT_THAT(storage()->GetDegradedRecoverabilityState(
                  account_info.gaia, SecurityDomainId::kChromeSync),
              DegradedRecoverabilityStateEq(expected_state));
}

TEST_F(
    DomainStateHandlerImplTest,
    ShouldWriteTheStateImmediatelyWithRecoverabilityNotDegradedAndCurrentTime) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  ON_CALL(connection,
          DownloadSecurityDomainState(Eq(account_info),
                                      Eq(SecurityDomainId::kChromeSync), _))
      .WillByDefault(RespondAsyncWithState(SecurityDomainState{
          .recoverability_status =
              TrustedVaultRecoverabilityStatus::kDegraded}));
  testing::NiceMock<MockDelegate> delegate;

  // Passing empty LocalDegradedRecoverability state indicates that this is the
  // first initialization and new state needs to be fetched immediately.
  std::unique_ptr<DomainStateHandlerImpl> scheduler =
      std::make_unique<DomainStateHandlerImpl>(
          &connection, &delegate, storage(), storage(), account_info,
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

  base::RunLoop run_loop;
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce(RespondAsyncWithStateAndQuit(
          SecurityDomainState{
              .recoverability_status =
                  TrustedVaultRecoverabilityStatus::kNotDegraded},
          run_loop.QuitClosure()));
  scheduler->HintDegradedRecoverabilityChanged(
      TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA());
  run_loop.Run();

  EXPECT_THAT(storage()->GetDegradedRecoverabilityState(
                  account_info.gaia, SecurityDomainId::kChromeSync),
              DegradedRecoverabilityStateEq(expected_state));
}

TEST_F(DomainStateHandlerImplTest,
       ShouldComputeTheNextRefreshTimeBasedOnTheStoredState) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState
      degraded_recoverability_state;
  degraded_recoverability_state.set_last_refresh_time_millis_since_unix_epoch(
      TimeToProtoTime(base::Time::Now() - base::Minutes(1)));
  storage()->SetDegradedRecoverabilityState(account_info.gaia,
                                            SecurityDomainId::kChromeSync,
                                            degraded_recoverability_state);

  EXPECT_CALL(connection, DownloadSecurityDomainState);
  std::unique_ptr<DomainStateHandlerImpl> scheduler =
      std::make_unique<DomainStateHandlerImpl>(
          &connection, &delegate, storage(), storage(), account_info,
          SecurityDomainId::kChromeSync);
  // Start the scheduler.
  scheduler->GetIsRecoverabilityDegraded(base::DoNothing());
  task_environment().FastForwardBy(long_refresh_period() - base::Minutes(1) +
                                   base::Milliseconds(1));
}

TEST_F(DomainStateHandlerImplTest,
       ShouldRecordDegradedRecoverabilityStatusOnRequestCompletion) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  // Start the handler, this will trigger the first request.
  std::unique_ptr<DomainStateHandlerImpl> handler =
      std::make_unique<DomainStateHandlerImpl>(
          &connection, &delegate, storage(), storage(), account_info,
          SecurityDomainId::kChromeSync);
  {
    ON_CALL(connection,
            DownloadSecurityDomainState(Eq(account_info),
                                        Eq(SecurityDomainId::kChromeSync), _))
        .WillByDefault(RespondAsyncWithState(SecurityDomainState{
            .recoverability_status =
                TrustedVaultRecoverabilityStatus::kNotDegraded}));

    base::HistogramTester histogram_tester;
    // This will start the handler and trigger the first request.
    handler->GetIsRecoverabilityDegraded(base::DoNothing());
    task_environment().FastForwardBy(base::Milliseconds(1));
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.RecoverabilityStatusOnRequestCompletion.ChromeSync",
        /*sample=*/
        TrustedVaultRecoverabilityStatus::kNotDegraded,
        /*expected_bucket_count=*/1);
  }

  {
    base::RunLoop run_loop;
    EXPECT_CALL(connection,
                DownloadSecurityDomainState(
                    Eq(account_info), Eq(SecurityDomainId::kChromeSync), _))
        .WillOnce(RespondAsyncWithStateAndQuit(
            SecurityDomainState{
                .recoverability_status =
                    TrustedVaultRecoverabilityStatus::kDegraded},
            run_loop.QuitClosure()));

    base::HistogramTester histogram_tester;
    // This will force a request.
    handler->HintDegradedRecoverabilityChanged(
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
    EXPECT_CALL(connection,
                DownloadSecurityDomainState(
                    Eq(account_info), Eq(SecurityDomainId::kChromeSync), _))
        .WillOnce(RespondAsyncWithStateAndQuit(
            SecurityDomainState{.recoverability_status =
                                    TrustedVaultRecoverabilityStatus::kError},
            run_loop.QuitClosure()));

    base::HistogramTester histogram_tester;
    // This will force a request.
    handler->HintDegradedRecoverabilityChanged(
        TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA());
    run_loop.Run();
    histogram_tester.ExpectUniqueSample(
        "TrustedVault.RecoverabilityStatusOnRequestCompletion.ChromeSync",
        /*sample=*/
        TrustedVaultRecoverabilityStatus::kError,
        /*expected_bucket_count=*/1);
  }
}

TEST_F(DomainStateHandlerImplTest,
       ShouldRecordHistogramsForPasskeysSecurityDomain) {
  base::HistogramTester histogram_tester;
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;

  ON_CALL(connection,
          DownloadSecurityDomainState(_, Eq(SecurityDomainId::kPasskeys), _))
      .WillByDefault(RespondAsyncWithState(SecurityDomainState{
          .recoverability_status =
              TrustedVaultRecoverabilityStatus::kNotDegraded}));

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 MakeAccountInfoWithGaiaId("user"),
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

TEST_F(DomainStateHandlerImplTest,
       ShouldResetCachedStateStopRefreshAndNotifyDelegate) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState degraded_state;
  degraded_state.set_degraded_recoverability_value(
      trusted_vault_pb::DegradedRecoverabilityValue::kDegraded);
  degraded_state.set_last_refresh_time_millis_since_unix_epoch(
      TimeToProtoTime(base::Time::Now()));
  storage()->SetDegradedRecoverabilityState(
      account_info.gaia, SecurityDomainId::kChromeSync, degraded_state);

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 account_info, SecurityDomainId::kChromeSync);

  // Start the handler so its periodic refresh timer is running.
  base::test::TestFuture<bool> initial_future;
  handler.GetIsRecoverabilityDegraded(initial_future.GetCallback());
  EXPECT_TRUE(initial_future.Get());

  // Resetting clears cached state, notifies the delegate, and stops scheduled
  // refreshes without triggering a network request on its own.
  EXPECT_CALL(delegate,
              OnDegradedRecoverabilityChanged(SecurityDomainId::kChromeSync));
  EXPECT_CALL(connection, DownloadSecurityDomainState).Times(0);
  handler.Reset();
  task_environment().FastForwardBy(long_refresh_period() +
                                   base::Milliseconds(1));
  testing::Mock::VerifyAndClearExpectations(&connection);
  testing::Mock::VerifyAndClearExpectations(&delegate);

  // A subsequent query fetches fresh state instead of returning cached `true`.
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce(RespondAsyncWithState(SecurityDomainState{
          .recoverability_status =
              TrustedVaultRecoverabilityStatus::kNotDegraded}));
  base::MockCallback<base::OnceCallback<void(bool)>> refreshed_cb;
  EXPECT_CALL(refreshed_cb, Run(false));
  handler.GetIsRecoverabilityDegraded(refreshed_cb.Get());
  task_environment().FastForwardBy(base::Milliseconds(1));
}

TEST_F(DomainStateHandlerImplTest, ShouldResolvePendingCallbackOnReset) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 account_info, SecurityDomainId::kChromeSync);

  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce([](const CoreAccountInfo&, SecurityDomainId,
                   MockTrustedVaultThrottlingConnection::
                       DownloadSecurityDomainStateCallback) {
        return std::make_unique<TrustedVaultConnection::Request>();
      });
  base::test::TestFuture<bool> pending_future;
  handler.GetIsRecoverabilityDegraded(pending_future.GetCallback());
  task_environment().FastForwardBy(base::Milliseconds(1));

  // Cached state was still unknown, so Reset() resolves the pending callback
  // with `false` without notifying the delegate.
  EXPECT_CALL(delegate, OnDegradedRecoverabilityChanged).Times(0);
  handler.Reset();
  EXPECT_FALSE(pending_future.Get());
}

TEST_F(DomainStateHandlerImplTest,
       ShouldReturnEnrolledFreshImmediatelyWhenLocalNonStaleKeyExists) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  storage()->SetVaultKeys(account_info.gaia, SecurityDomainId::kPasskeys,
                          {{1, 2, 3}}, /*last_key_version=*/1);

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 account_info, SecurityDomainId::kPasskeys);

  EXPECT_CALL(delegate, FetchKeys).Times(0);
  EXPECT_CALL(connection, DownloadSecurityDomainState).Times(0);
  base::test::TestFuture<bool, TrustedVaultClient::Staleness> future;
  handler.IsEnrolled(future.GetCallback());
  EXPECT_FALSE(future.IsReady());
  EXPECT_EQ(future.Get(),
            std::make_tuple(true, TrustedVaultClient::Staleness::kFresh));
}

TEST_F(DomainStateHandlerImplTest,
       ShouldNotShortCircuitIsEnrolledWhenOnlyConstantKeyExists) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  storage()->SetVaultKeys(account_info.gaia, SecurityDomainId::kChromeSync,
                          {GetConstantTrustedVaultKey()},
                          /*last_key_version=*/1);

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 account_info, SecurityDomainId::kChromeSync);

  EXPECT_CALL(delegate, FetchKeys).Times(0);
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce(RespondAsyncWithState(SecurityDomainState{
          .enrollment_status = TrustedVaultEnrollmentStatus::kNotEnrolled}));
  base::test::TestFuture<bool, TrustedVaultClient::Staleness> future;
  handler.IsEnrolled(future.GetCallback());
  EXPECT_EQ(future.Get(),
            std::make_tuple(false, TrustedVaultClient::Staleness::kFresh));
}

TEST_F(DomainStateHandlerImplTest,
       ShouldQueryServerForIsEnrolledWithoutStartingRecoverabilityPolling) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 account_info, SecurityDomainId::kPasskeys);

  struct TestCase {
    TrustedVaultEnrollmentStatus server_status;
    bool expected_is_enrolled;
    TrustedVaultClient::Staleness expected_staleness;
  };
  constexpr TestCase kTestCases[] = {
      {TrustedVaultEnrollmentStatus::kEnrolled, true,
       TrustedVaultClient::Staleness::kFresh},
      {TrustedVaultEnrollmentStatus::kNotEnrolled, false,
       TrustedVaultClient::Staleness::kFresh},
      {TrustedVaultEnrollmentStatus::kError, false,
       TrustedVaultClient::Staleness::kUnknown},
  };

  base::HistogramTester histogram_tester;
  // The first response transitions recoverability from unknown to degraded,
  // notifying the delegate immediately without starting periodic polling.
  EXPECT_CALL(delegate,
              OnDegradedRecoverabilityChanged(SecurityDomainId::kPasskeys))
      .Times(1);
  for (const TestCase& test_case : kTestCases) {
    EXPECT_CALL(connection,
                DownloadSecurityDomainState(Eq(account_info),
                                            Eq(SecurityDomainId::kPasskeys), _))
        .WillOnce(RespondAsyncWithState(SecurityDomainState{
            .enrollment_status = test_case.server_status,
            .recoverability_status =
                TrustedVaultRecoverabilityStatus::kDegraded}));
    base::test::TestFuture<bool, TrustedVaultClient::Staleness> future;
    handler.IsEnrolled(future.GetCallback());
    EXPECT_EQ(future.Get(), std::make_tuple(test_case.expected_is_enrolled,
                                            test_case.expected_staleness));
  }

  // `IsEnrolled()` updates persisted recoverability state without recording
  // recoverability UMA or starting periodic polling on its own.
  histogram_tester.ExpectTotalCount(
      "TrustedVault.RecoverabilityStatusOnRequestCompletion.HwProtected", 0);
  EXPECT_EQ(storage()
                ->GetDegradedRecoverabilityState(account_info.gaia,
                                                 SecurityDomainId::kPasskeys)
                .degraded_recoverability_value(),
            trusted_vault_pb::DegradedRecoverabilityValue::kDegraded);
  EXPECT_CALL(connection, DownloadSecurityDomainState).Times(0);
  task_environment().FastForwardBy(long_refresh_period() +
                                   base::Milliseconds(1));
}

TEST_F(DomainStateHandlerImplTest,
       ShouldReschedulePeriodicRefreshOnSpontaneousIsEnrolled) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState stored_state;
  stored_state.set_degraded_recoverability_value(
      trusted_vault_pb::DegradedRecoverabilityValue::kNotDegraded);
  stored_state.set_last_refresh_time_millis_since_unix_epoch(
      TimeToProtoTime(base::Time::Now()));
  storage()->SetDegradedRecoverabilityState(
      account_info.gaia, SecurityDomainId::kChromeSync, stored_state);

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 account_info, SecurityDomainId::kChromeSync);
  base::test::TestFuture<bool> initial_degraded;
  handler.GetIsRecoverabilityDegraded(initial_degraded.GetCallback());
  EXPECT_FALSE(initial_degraded.Get());

  // Advance almost to the end of the long refresh period, then trigger a
  // spontaneous `IsEnrolled()` fetch.
  EXPECT_CALL(connection, DownloadSecurityDomainState).Times(0);
  task_environment().FastForwardBy(long_refresh_period() - base::Minutes(5));
  testing::Mock::VerifyAndClearExpectations(&connection);

  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce(RespondAsyncWithState(SecurityDomainState{
          .enrollment_status = TrustedVaultEnrollmentStatus::kNotEnrolled,
          .recoverability_status =
              TrustedVaultRecoverabilityStatus::kNotDegraded}));
  base::test::TestFuture<bool, TrustedVaultClient::Staleness>
      is_enrolled_future;
  handler.IsEnrolled(is_enrolled_future.GetCallback());
  EXPECT_EQ(is_enrolled_future.Get(),
            std::make_tuple(false, TrustedVaultClient::Staleness::kFresh));
  testing::Mock::VerifyAndClearExpectations(&connection);

  // The periodic refresh timer should have been reset from the spontaneous
  // fetch rather than firing 5 minutes later.
  EXPECT_CALL(connection, DownloadSecurityDomainState).Times(0);
  task_environment().FastForwardBy(long_refresh_period() - base::Minutes(1));
  testing::Mock::VerifyAndClearExpectations(&connection);

  EXPECT_CALL(connection, DownloadSecurityDomainState);
  task_environment().FastForwardBy(base::Minutes(1) + base::Milliseconds(1));
}

TEST_F(DomainStateHandlerImplTest,
       ShouldFetchKeysAndReturnFreshWhenStaleLocalKeysRecovered) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  storage()->SetVaultKeys(account_info.gaia, SecurityDomainId::kPasskeys,
                          {{1, 2, 3}}, /*last_key_version=*/1);
  storage()->SetKeysMarkedAsStaleByConsumer(account_info.gaia,
                                            SecurityDomainId::kPasskeys, true);

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 account_info, SecurityDomainId::kPasskeys);

  DomainStateHandler::FetchKeysCallback fetch_keys_cb;
  EXPECT_CALL(delegate,
              FetchKeys(Eq(account_info), Eq(SecurityDomainId::kPasskeys), _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    DomainStateHandler::FetchKeysCallback cb) {
        fetch_keys_cb = std::move(cb);
      });
  EXPECT_CALL(connection, DownloadSecurityDomainState).Times(0);

  base::test::TestFuture<bool, TrustedVaultClient::Staleness> future1;
  base::test::TestFuture<bool, TrustedVaultClient::Staleness> future2;
  handler.IsEnrolled(future1.GetCallback());
  handler.IsEnrolled(future2.GetCallback());
  ASSERT_FALSE(fetch_keys_cb.is_null());

  // Simulate `FetchKeys()` succeeding and clearing the stale flag.
  storage()->SetKeysMarkedAsStaleByConsumer(account_info.gaia,
                                            SecurityDomainId::kPasskeys, false);
  std::move(fetch_keys_cb).Run({TrustedVaultKeyAndVersion({1, 2, 3}, 1)});
  EXPECT_EQ(future1.Get(),
            std::make_tuple(true, TrustedVaultClient::Staleness::kFresh));
  EXPECT_EQ(future2.Get(),
            std::make_tuple(true, TrustedVaultClient::Staleness::kFresh));
}

TEST_F(DomainStateHandlerImplTest,
       ShouldFallbackToServerWhenStaleLocalKeyRecoveryFails) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");
  storage()->SetVaultKeys(account_info.gaia, SecurityDomainId::kPasskeys,
                          {{1, 2, 3}}, /*last_key_version=*/1);
  storage()->SetKeysMarkedAsStaleByConsumer(account_info.gaia,
                                            SecurityDomainId::kPasskeys, true);

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 account_info, SecurityDomainId::kPasskeys);

  struct TestCase {
    TrustedVaultEnrollmentStatus server_status;
    bool expected_is_enrolled;
    TrustedVaultClient::Staleness expected_staleness;
  };
  constexpr TestCase kTestCases[] = {
      {TrustedVaultEnrollmentStatus::kEnrolled, true,
       TrustedVaultClient::Staleness::kFresh},
      {TrustedVaultEnrollmentStatus::kNotEnrolled, false,
       TrustedVaultClient::Staleness::kFresh},
      {TrustedVaultEnrollmentStatus::kError, true,
       TrustedVaultClient::Staleness::kStale},
  };

  for (const TestCase& test_case : kTestCases) {
    EXPECT_CALL(delegate,
                FetchKeys(Eq(account_info), Eq(SecurityDomainId::kPasskeys), _))
        .WillOnce([](const CoreAccountInfo&, SecurityDomainId,
                     DomainStateHandler::FetchKeysCallback cb) {
          // Leave keys marked stale to simulate recovery failure.
          std::move(cb).Run({TrustedVaultKeyAndVersion({1, 2, 3}, 1)});
        });
    EXPECT_CALL(connection,
                DownloadSecurityDomainState(Eq(account_info),
                                            Eq(SecurityDomainId::kPasskeys), _))
        .WillOnce(RespondAsyncWithState(
            SecurityDomainState{.enrollment_status = test_case.server_status}));

    base::test::TestFuture<bool, TrustedVaultClient::Staleness> future;
    handler.IsEnrolled(future.GetCallback());
    EXPECT_EQ(future.Get(), std::make_tuple(test_case.expected_is_enrolled,
                                            test_case.expected_staleness));
  }
}

TEST_F(DomainStateHandlerImplTest,
       ShouldCoalesceConcurrentIsEnrolledServerRequests) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 account_info, SecurityDomainId::kPasskeys);

  MockTrustedVaultThrottlingConnection::DownloadSecurityDomainStateCallback
      state_cb;
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kPasskeys), _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    MockTrustedVaultThrottlingConnection::
                        DownloadSecurityDomainStateCallback callback) {
        state_cb = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::test::TestFuture<bool, TrustedVaultClient::Staleness> future1;
  base::test::TestFuture<bool, TrustedVaultClient::Staleness> future2;
  handler.IsEnrolled(future1.GetCallback());
  handler.IsEnrolled(future2.GetCallback());
  ASSERT_FALSE(state_cb.is_null());

  std::move(state_cb).Run(SecurityDomainState{
      .enrollment_status = TrustedVaultEnrollmentStatus::kEnrolled});
  EXPECT_EQ(future1.Get(),
            std::make_tuple(true, TrustedVaultClient::Staleness::kFresh));
  EXPECT_EQ(future2.Get(),
            std::make_tuple(true, TrustedVaultClient::Staleness::kFresh));
}

TEST_F(DomainStateHandlerImplTest,
       ShouldShareDomainStateRequestBetweenRefreshAndIsEnrolled) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 account_info, SecurityDomainId::kChromeSync);

  MockTrustedVaultThrottlingConnection::DownloadSecurityDomainStateCallback
      state_cb;
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    MockTrustedVaultThrottlingConnection::
                        DownloadSecurityDomainStateCallback callback) {
        state_cb = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::test::TestFuture<bool> degraded_future;
  handler.GetIsRecoverabilityDegraded(degraded_future.GetCallback());
  task_environment().FastForwardBy(base::Milliseconds(1));
  ASSERT_FALSE(state_cb.is_null());

  // `IsEnrolled()` should coalesce onto the in-flight recoverability refresh.
  base::test::TestFuture<bool, TrustedVaultClient::Staleness> enrolled_future;
  handler.IsEnrolled(enrolled_future.GetCallback());

  EXPECT_CALL(delegate,
              OnDegradedRecoverabilityChanged(SecurityDomainId::kChromeSync));
  std::move(state_cb).Run(SecurityDomainState{
      .enrollment_status = TrustedVaultEnrollmentStatus::kEnrolled,
      .recoverability_status = TrustedVaultRecoverabilityStatus::kDegraded});
  EXPECT_TRUE(degraded_future.Get());
  EXPECT_EQ(enrolled_future.Get(),
            std::make_tuple(true, TrustedVaultClient::Staleness::kFresh));
}

TEST_F(DomainStateHandlerImplTest,
       ShouldRestartInFlightIsEnrolledRequestOnRecoverabilityHint) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  // Seed persisted state so periodic polling is active without an immediate
  // refresh.
  trusted_vault_pb::LocalTrustedVaultDegradedRecoverabilityState stored_state;
  stored_state.set_degraded_recoverability_value(
      trusted_vault_pb::DegradedRecoverabilityValue::kNotDegraded);
  stored_state.set_last_refresh_time_millis_since_unix_epoch(
      TimeToProtoTime(base::Time::Now()));
  storage()->SetDegradedRecoverabilityState(
      account_info.gaia, SecurityDomainId::kChromeSync, stored_state);

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 account_info, SecurityDomainId::kChromeSync);
  base::test::TestFuture<bool> initial_degraded;
  handler.GetIsRecoverabilityDegraded(initial_degraded.GetCallback());
  EXPECT_FALSE(initial_degraded.Get());

  MockTrustedVaultThrottlingConnection::DownloadSecurityDomainStateCallback
      first_state_cb;
  MockTrustedVaultThrottlingConnection::DownloadSecurityDomainStateCallback
      second_state_cb;
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    MockTrustedVaultThrottlingConnection::
                        DownloadSecurityDomainStateCallback callback) {
        first_state_cb = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      })
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    MockTrustedVaultThrottlingConnection::
                        DownloadSecurityDomainStateCallback callback) {
        second_state_cb = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::test::TestFuture<bool, TrustedVaultClient::Staleness> future1;
  base::test::TestFuture<bool, TrustedVaultClient::Staleness> future2;
  handler.IsEnrolled(future1.GetCallback());
  handler.IsEnrolled(future2.GetCallback());
  ASSERT_FALSE(first_state_cb.is_null());
  EXPECT_TRUE(second_state_cb.is_null());

  // A recoverability hint cancels the in-flight request and starts a fresh one
  // while keeping queued `IsEnrolled()` callbacks.
  handler.HintDegradedRecoverabilityChanged(
      TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA::kEnrolled);
  ASSERT_FALSE(second_state_cb.is_null());

  EXPECT_CALL(delegate,
              OnDegradedRecoverabilityChanged(SecurityDomainId::kChromeSync));
  std::move(second_state_cb)
      .Run(SecurityDomainState{
          .enrollment_status = TrustedVaultEnrollmentStatus::kEnrolled,
          .recoverability_status =
              TrustedVaultRecoverabilityStatus::kDegraded});
  EXPECT_EQ(future1.Get(),
            std::make_tuple(true, TrustedVaultClient::Staleness::kFresh));
  EXPECT_EQ(future2.Get(),
            std::make_tuple(true, TrustedVaultClient::Staleness::kFresh));
}

TEST_F(DomainStateHandlerImplTest,
       ShouldNotPersistRecoverabilityErrorFromStandaloneIsEnrolled) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 account_info, SecurityDomainId::kChromeSync);

  base::HistogramTester histogram_tester;
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce(RespondAsyncWithState(SecurityDomainState{
          .enrollment_status = TrustedVaultEnrollmentStatus::kNotEnrolled,
          .recoverability_status = TrustedVaultRecoverabilityStatus::kError}));
  base::test::TestFuture<bool, TrustedVaultClient::Staleness>
      is_enrolled_future;
  handler.IsEnrolled(is_enrolled_future.GetCallback());
  EXPECT_EQ(is_enrolled_future.Get(),
            std::make_tuple(false, TrustedVaultClient::Staleness::kFresh));

  // Standalone `IsEnrolled()` with `recoverability_status == kError` must not
  // persist recoverability state, emit recoverability UMA, or defer a
  // subsequent `GetIsRecoverabilityDegraded()` initial fetch.
  histogram_tester.ExpectTotalCount(
      "TrustedVault.RecoverabilityStatusOnRequestCompletion.ChromeSync", 0);
  EXPECT_FALSE(storage()
                   ->GetDegradedRecoverabilityState(
                       account_info.gaia, SecurityDomainId::kChromeSync)
                   .has_last_refresh_time_millis_since_unix_epoch());

  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce(RespondAsyncWithState(SecurityDomainState{
          .recoverability_status =
              TrustedVaultRecoverabilityStatus::kDegraded}));
  base::MockCallback<base::OnceCallback<void(bool)>> degraded_cb;
  EXPECT_CALL(degraded_cb, Run(true));
  handler.GetIsRecoverabilityDegraded(degraded_cb.Get());
  task_environment().FastForwardBy(base::Milliseconds(1));
}

TEST_F(DomainStateHandlerImplTest,
       ShouldRestartInFlightPeriodicRefreshOnRecoverabilityHint) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                 account_info, SecurityDomainId::kChromeSync);

  MockTrustedVaultThrottlingConnection::DownloadSecurityDomainStateCallback
      first_state_cb;
  MockTrustedVaultThrottlingConnection::DownloadSecurityDomainStateCallback
      second_state_cb;
  EXPECT_CALL(connection,
              DownloadSecurityDomainState(Eq(account_info),
                                          Eq(SecurityDomainId::kChromeSync), _))
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    MockTrustedVaultThrottlingConnection::
                        DownloadSecurityDomainStateCallback callback) {
        first_state_cb = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      })
      .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                    MockTrustedVaultThrottlingConnection::
                        DownloadSecurityDomainStateCallback callback) {
        second_state_cb = std::move(callback);
        return std::make_unique<TrustedVaultConnection::Request>();
      });

  base::test::TestFuture<bool> degraded_future;
  handler.GetIsRecoverabilityDegraded(degraded_future.GetCallback());
  task_environment().FastForwardBy(base::Milliseconds(1));
  ASSERT_FALSE(first_state_cb.is_null());
  EXPECT_TRUE(second_state_cb.is_null());

  // Hint while initial refresh is already in flight must cancel it and start a
  // fresh request rather than being ignored because the timer is stopped.
  handler.HintDegradedRecoverabilityChanged(
      TrustedVaultHintDegradedRecoverabilityChangedReasonForUMA::kEnrolled);
  ASSERT_FALSE(second_state_cb.is_null());

  std::move(second_state_cb)
      .Run(SecurityDomainState{
          .recoverability_status =
              TrustedVaultRecoverabilityStatus::kNotDegraded});
  EXPECT_FALSE(degraded_future.Get());
}

TEST_F(DomainStateHandlerImplTest,
       ShouldReevaluateOrRestartPendingIsEnrolledOnReset) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  // Pending on `DownloadSecurityDomainState()` with no fresh local keys:
  // `Reset()` cancels the pre-reset request and restarts `Refresh()` to fetch
  // post-reset server state.
  {
    DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                   account_info, SecurityDomainId::kPasskeys);
    MockTrustedVaultThrottlingConnection::DownloadSecurityDomainStateCallback
        first_state_cb;
    MockTrustedVaultThrottlingConnection::DownloadSecurityDomainStateCallback
        second_state_cb;
    EXPECT_CALL(connection, DownloadSecurityDomainState)
        .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                      MockTrustedVaultThrottlingConnection::
                          DownloadSecurityDomainStateCallback cb) {
          first_state_cb = std::move(cb);
          return std::make_unique<TrustedVaultConnection::Request>();
        })
        .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                      MockTrustedVaultThrottlingConnection::
                          DownloadSecurityDomainStateCallback cb) {
          second_state_cb = std::move(cb);
          return std::make_unique<TrustedVaultConnection::Request>();
        });
    base::test::TestFuture<bool, TrustedVaultClient::Staleness> future;
    handler.IsEnrolled(future.GetCallback());
    ASSERT_FALSE(first_state_cb.is_null());

    handler.Reset();
    EXPECT_FALSE(future.IsReady());
    ASSERT_FALSE(second_state_cb.is_null());

    std::move(second_state_cb)
        .Run(SecurityDomainState{
            .enrollment_status = TrustedVaultEnrollmentStatus::kNotEnrolled});
    EXPECT_EQ(future.Get(),
              std::make_tuple(false, TrustedVaultClient::Staleness::kFresh));
  }

  // Pending on `DownloadSecurityDomainState()` when fresh non-constant keys
  // were stored just before `Reset()` (e.g. disjoint external `StoreKeys()`):
  // `Reset()` resolves immediately with `(true, kFresh)` without restarting a
  // network request.
  {
    DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                   account_info, SecurityDomainId::kPasskeys);
    EXPECT_CALL(connection, DownloadSecurityDomainState)
        .WillOnce([](const CoreAccountInfo&, SecurityDomainId,
                     MockTrustedVaultThrottlingConnection::
                         DownloadSecurityDomainStateCallback) {
          return std::make_unique<TrustedVaultConnection::Request>();
        });
    base::test::TestFuture<bool, TrustedVaultClient::Staleness> future;
    handler.IsEnrolled(future.GetCallback());

    storage()->SetVaultKeys(account_info.gaia, SecurityDomainId::kPasskeys,
                            {{1, 2, 3}}, /*last_key_version=*/1);
    storage()->SetKeysMarkedAsStaleByConsumer(
        account_info.gaia, SecurityDomainId::kPasskeys, false);
    handler.Reset();
    EXPECT_EQ(future.Get(),
              std::make_tuple(true, TrustedVaultClient::Staleness::kFresh));
  }

  // Pending on `Delegate::FetchKeys()`: `Reset()` (e.g. from a confirmed reset
  // mid-recovery) leaves `IsEnrolled()` waiting on `FetchKeys()` so it can
  // either pick up recovered keys or fall back to `DownloadSecurityDomainState`
  // once `FetchKeys()` completes.
  {
    storage()->SetVaultKeys(account_info.gaia, SecurityDomainId::kPasskeys,
                            {{1, 2, 3}}, /*last_key_version=*/1);
    storage()->SetKeysMarkedAsStaleByConsumer(
        account_info.gaia, SecurityDomainId::kPasskeys, true);
    DomainStateHandlerImpl handler(&connection, &delegate, storage(), storage(),
                                   account_info, SecurityDomainId::kPasskeys);
    DomainStateHandler::FetchKeysCallback fetch_keys_cb;
    EXPECT_CALL(delegate, FetchKeys)
        .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                      DomainStateHandler::FetchKeysCallback cb) {
          fetch_keys_cb = std::move(cb);
        });
    base::test::TestFuture<bool, TrustedVaultClient::Staleness> future;
    handler.IsEnrolled(future.GetCallback());
    ASSERT_FALSE(fetch_keys_cb.is_null());

    // Simulate a remote reset clearing local storage mid-`FetchKeys()`.
    storage()->ClearDomainDataForUser(account_info.gaia,
                                      SecurityDomainId::kPasskeys);
    EXPECT_CALL(connection, DownloadSecurityDomainState).Times(0);
    handler.Reset();
    FlushPostedTasks();
    EXPECT_FALSE(future.IsReady());
    testing::Mock::VerifyAndClearExpectations(&connection);

    // Once `FetchKeys()` finishes without recovering keys, `IsEnrolled()`
    // falls back to querying the server for fresh post-reset state.
    EXPECT_CALL(connection,
                DownloadSecurityDomainState(Eq(account_info),
                                            Eq(SecurityDomainId::kPasskeys), _))
        .WillOnce(RespondAsyncWithState(SecurityDomainState{
            .enrollment_status = TrustedVaultEnrollmentStatus::kNotEnrolled}));
    std::move(fetch_keys_cb).Run({});
    EXPECT_EQ(future.Get(),
              std::make_tuple(false, TrustedVaultClient::Staleness::kFresh));
  }
}

TEST_F(DomainStateHandlerImplTest,
       ShouldNotInvokePendingIsEnrolledOnDestruction) {
  testing::NiceMock<MockTrustedVaultThrottlingConnection> connection;
  testing::NiceMock<MockDelegate> delegate;
  const CoreAccountInfo account_info = MakeAccountInfoWithGaiaId("user");

  // Pending on `DownloadSecurityDomainState()`.
  {
    auto handler = std::make_unique<DomainStateHandlerImpl>(
        &connection, &delegate, storage(), storage(), account_info,
        SecurityDomainId::kPasskeys);
    EXPECT_CALL(connection, DownloadSecurityDomainState)
        .WillOnce([](const CoreAccountInfo&, SecurityDomainId,
                     MockTrustedVaultThrottlingConnection::
                         DownloadSecurityDomainStateCallback) {
          return std::make_unique<TrustedVaultConnection::Request>();
        });

    base::MockCallback<DomainStateHandler::IsEnrolledCallback> cb;
    EXPECT_CALL(cb, Run).Times(0);
    handler->IsEnrolled(cb.Get());
    handler.reset();
    FlushPostedTasks();
  }

  // Pending on `Delegate::FetchKeys()`.
  {
    storage()->SetVaultKeys(account_info.gaia, SecurityDomainId::kPasskeys,
                            {{1, 2, 3}}, /*last_key_version=*/1);
    storage()->SetKeysMarkedAsStaleByConsumer(
        account_info.gaia, SecurityDomainId::kPasskeys, true);
    auto handler = std::make_unique<DomainStateHandlerImpl>(
        &connection, &delegate, storage(), storage(), account_info,
        SecurityDomainId::kPasskeys);
    DomainStateHandler::FetchKeysCallback fetch_keys_cb;
    EXPECT_CALL(delegate, FetchKeys)
        .WillOnce([&](const CoreAccountInfo&, SecurityDomainId,
                      DomainStateHandler::FetchKeysCallback cb) {
          fetch_keys_cb = std::move(cb);
        });

    base::MockCallback<DomainStateHandler::IsEnrolledCallback> cb;
    EXPECT_CALL(cb, Run).Times(0);
    handler->IsEnrolled(cb.Get());
    ASSERT_FALSE(fetch_keys_cb.is_null());
    handler.reset();

    EXPECT_CALL(connection, DownloadSecurityDomainState).Times(0);
    std::move(fetch_keys_cb).Run({});
    FlushPostedTasks();
  }
}

}  // namespace
}  // namespace trusted_vault
