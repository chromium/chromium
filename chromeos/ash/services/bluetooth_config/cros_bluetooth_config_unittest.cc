// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chromeos/ash/services/bluetooth_config/cros_bluetooth_config.h"

#include <memory>
#include <optional>
#include <string>

#include "base/memory/scoped_refptr.h"
#include "base/test/bind.h"
#include "base/test/run_until.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "chromeos/ash/services/bluetooth_config/bluetooth_power_controller_impl.h"
#include "chromeos/ash/services/bluetooth_config/device_name_manager_impl.h"
#include "chromeos/ash/services/bluetooth_config/fake_adapter_state_controller.h"
#include "chromeos/ash/services/bluetooth_config/fake_bluetooth_device_status_observer.h"
#include "chromeos/ash/services/bluetooth_config/fake_bluetooth_discovery_delegate.h"
#include "chromeos/ash/services/bluetooth_config/fake_device_name_manager.h"
#include "chromeos/ash/services/bluetooth_config/fake_device_operation_handler.h"
#include "chromeos/ash/services/bluetooth_config/fake_discovery_session_manager.h"
#include "chromeos/ash/services/bluetooth_config/fake_discovery_session_status_observer.h"
#include "chromeos/ash/services/bluetooth_config/fake_fast_pair_delegate.h"
#include "chromeos/ash/services/bluetooth_config/fake_system_properties_observer.h"
#include "chromeos/ash/services/bluetooth_config/in_process_instance.h"
#include "chromeos/ash/services/bluetooth_config/initializer_impl.h"
#include "chromeos/ash/services/bluetooth_config/public/cpp/modification_scope.h"
#include "chromeos/ash/services/bluetooth_config/scoped_bluetooth_config_test_helper.h"
#include "chromeos/dbus/power/fake_power_manager_client.h"
#include "components/account_id/account_id.h"
#include "components/account_id/account_id_literal.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/session_manager_types.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "device/bluetooth/bluetooth_adapter.h"
#include "device/bluetooth/bluetooth_adapter_factory.h"
#include "device/bluetooth/dbus/bluez_dbus_manager.h"
#include "device/bluetooth/floss/floss_dbus_manager.h"
#include "device/bluetooth/floss/floss_features.h"
#include "device/bluetooth/test/mock_bluetooth_adapter.h"
#include "google_apis/gaia/gaia_id.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace ash::bluetooth_config {

namespace {

constexpr AccountId::Literal kPrimaryUserAccountId =
    AccountId::Literal::FromUserEmailGaiaId("primary@example.com",
                                            GaiaId::Literal("fakegaia1"));
constexpr AccountId::Literal kSecondaryUserAccountId =
    AccountId::Literal::FromUserEmailGaiaId("secondary@example.com",
                                            GaiaId::Literal("fakegaia2"));

}  // namespace

// Tests initialization and bindings in for CrosBluetoothConfig. Note that this
// test is not meant to be exhaustive of the API, since these details are tested
// within the unit tests for the other classes owned by CrosBluetoothConfig.
class CrosBluetoothConfigTest : public testing::Test {
 protected:
  CrosBluetoothConfigTest() = default;
  CrosBluetoothConfigTest(const CrosBluetoothConfigTest&) = delete;
  CrosBluetoothConfigTest& operator=(const CrosBluetoothConfigTest&) = delete;
  ~CrosBluetoothConfigTest() override = default;

  // testing::Test:
  void SetUp() override {
    DeviceNameManagerImpl::RegisterLocalStatePrefs(
        test_pref_service_.registry());
    BluetoothPowerControllerImpl::RegisterLocalStatePrefs(
        test_pref_service_.registry());
    ash::test::UserSessionTestEnvironment::RegisterLocalStatePrefs(
        test_pref_service_.registry());

    chromeos::PowerManagerClient::InitializeFake();
    user_session_test_environment_ =
        std::make_unique<ash::test::UserSessionTestEnvironment>(
            &test_pref_service_);

    mock_adapter_ =
        base::MakeRefCounted<testing::NiceMock<device::MockBluetoothAdapter>>();
    fake_fast_pair_delegate_ = std::make_unique<FakeFastPairDelegate>();
    InitializerImpl initializer;
    cros_bluetooth_config_ = std::make_unique<CrosBluetoothConfig>(
        initializer, mock_adapter_, fake_fast_pair_delegate_.get());
    cros_bluetooth_config_->SetPrefs(/*logged_in_profile_prefs=*/nullptr,
                                     &test_pref_service_);

    // CrosBluetoothConfig ctor should set the device name manager for the
    // delegate.
    EXPECT_TRUE(fake_fast_pair_delegate_->device_name_manager() != nullptr);
  }

  void TearDown() override {
    // Destroy |cros_bluetooth_config_| before the fake power manager client in
    // order to remove observers correctly.
    cros_bluetooth_config_.reset();
    fake_fast_pair_delegate_.reset();
    mock_adapter_.reset();
    user_session_test_environment_.reset();
    chromeos::PowerManagerClient::Shutdown();
  }

  mojo::Remote<mojom::CrosBluetoothConfig> BindToInterface() {
    mojo::Remote<mojom::CrosBluetoothConfig> remote;
    cros_bluetooth_config_->BindPendingReceiver(
        remote.BindNewPipeAndPassReceiver(), ModificationScope::kCanModify);
    return remote;
  }

 private:
  base::test::TaskEnvironment task_environment_;
  sync_preferences::TestingPrefServiceSyncable test_pref_service_;
  std::unique_ptr<ash::test::UserSessionTestEnvironment>
      user_session_test_environment_;
  scoped_refptr<testing::NiceMock<device::MockBluetoothAdapter>> mock_adapter_;
  std::unique_ptr<FakeFastPairDelegate> fake_fast_pair_delegate_;
  std::unique_ptr<CrosBluetoothConfig> cros_bluetooth_config_;
};

TEST_F(CrosBluetoothConfigTest, BindMultipleClients) {
  mojo::Remote<mojom::CrosBluetoothConfig> remote1 = BindToInterface();
  mojo::Remote<mojom::CrosBluetoothConfig> remote2 = BindToInterface();
  base::RunLoop().RunUntilIdle();
}

TEST_F(CrosBluetoothConfigTest, CallApiFunction) {
  mojo::Remote<mojom::CrosBluetoothConfig> remote = BindToInterface();
  FakeSystemPropertiesObserver fake_observer;
  remote->ObserveSystemProperties(fake_observer.GeneratePendingRemote());
  base::RunLoop().RunUntilIdle();
}

TEST_F(CrosBluetoothConfigTest, CallPowerFunctions) {
  mojo::Remote<mojom::CrosBluetoothConfig> remote = BindToInterface();
  remote->SetBluetoothEnabledState(true);
  base::RunLoop().RunUntilIdle();

  remote->SetBluetoothEnabledWithoutPersistence();
  base::RunLoop().RunUntilIdle();

  remote->SetBluetoothHidDetectionInactive(/*is_using_bluetooth=*/false);
  base::RunLoop().RunUntilIdle();
}

TEST_F(CrosBluetoothConfigTest, CallPairingFunction) {
  mojo::Remote<mojom::CrosBluetoothConfig> remote = BindToInterface();
  auto delegate = std::make_unique<FakeBluetoothDiscoveryDelegate>();
  remote->StartDiscovery(delegate->GeneratePendingRemote());
  base::RunLoop().RunUntilIdle();
}

TEST_F(CrosBluetoothConfigTest, CallDeviceManagementFunctions) {
  mojo::Remote<mojom::CrosBluetoothConfig> remote = BindToInterface();
  const std::string device_id = "device_id";
  std::optional<bool> result;

  remote->Connect(device_id,
                  base::BindLambdaForTesting(
                      [&result](bool success) { result = success; }));
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(result.value());
  result.reset();

  remote->Disconnect(device_id,
                     base::BindLambdaForTesting(
                         [&result](bool success) { result = success; }));
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(result.value());
  result.reset();

  remote->Forget(device_id, base::BindLambdaForTesting(
                                [&result](bool success) { result = success; }));
  base::RunLoop().RunUntilIdle();
  EXPECT_FALSE(result.value());
}

TEST_F(CrosBluetoothConfigTest, CallNamingFunction) {
  mojo::Remote<mojom::CrosBluetoothConfig> remote = BindToInterface();
  remote->SetDeviceNickname("device_id", "nickname");
  base::RunLoop().RunUntilIdle();
}

TEST_F(CrosBluetoothConfigTest, CallBluetoothDeviceStatusApiFunction) {
  mojo::Remote<mojom::CrosBluetoothConfig> remote = BindToInterface();
  FakeBluetoothDeviceStatusObserver fake_observer;
  remote->ObserveDeviceStatusChanges(fake_observer.GeneratePendingRemote());
  base::RunLoop().RunUntilIdle();
}

TEST_F(CrosBluetoothConfigTest, CallDiscoverySessionStatusApiFunction) {
  mojo::Remote<mojom::CrosBluetoothConfig> remote = BindToInterface();
  FakeDiscoverySessionStatusObserver fake_observer;
  remote->ObserveDiscoverySessionStatusChanges(
      fake_observer.GeneratePendingRemote());
  base::RunLoop().RunUntilIdle();
}

class CrosBluetoothConfigModificationStateTest : public testing::Test {
 protected:
  void SetUp() override {
    test::UserSessionTestEnvironment::RegisterLocalStatePrefs(
        test_pref_service_.registry());
    user_session_test_environment_ =
        std::make_unique<test::UserSessionTestEnvironment>(&test_pref_service_);
    ASSERT_TRUE(
        user_session_test_environment_->AddRegularUser(kPrimaryUserAccountId));
    ASSERT_TRUE(user_session_test_environment_->AddRegularUser(
        kSecondaryUserAccountId));

    if (floss::features::IsFlossEnabled()) {
      initialized_floss_dbus_manager_ =
          !floss::FlossDBusManager::IsInitialized();
    } else {
      initialized_bluez_dbus_manager_ =
          !bluez::BluezDBusManager::IsInitialized();
    }
    bluetooth_config_test_helper_ =
        std::make_unique<ScopedBluetoothConfigTestHelper>();
  }

  void TearDown() override {
    bluetooth_config_test_helper_.reset();
    if (initialized_floss_dbus_manager_) {
      device::BluetoothAdapterFactory::Shutdown();
      floss::FlossDBusManager::Shutdown();
    }
    if (initialized_bluez_dbus_manager_) {
      device::BluetoothAdapterFactory::Shutdown();
      bluez::BluezDBusManager::Shutdown();
    }
    user_session_test_environment_.reset();
  }

  void LogInUsers() {
    user_session_test_environment_->LogIn(kPrimaryUserAccountId);
    user_session_test_environment_->LogIn(kSecondaryUserAccountId);
  }

  FakeAdapterStateController* adapter() {
    return bluetooth_config_test_helper_->fake_adapter_state_controller();
  }
  FakeDeviceNameManager* name_manager() {
    return bluetooth_config_test_helper_->fake_device_name_manager();
  }
  FakeDiscoverySessionManager* discovery() {
    return bluetooth_config_test_helper_->fake_discovery_session_manager();
  }
  FakeDeviceOperationHandler* ops() {
    return bluetooth_config_test_helper_->fake_device_operation_handler();
  }

  mojo::Remote<mojom::CrosBluetoothConfig> BindToInterface(
      ModificationScope scope = ModificationScope::kCanModify) {
    mojo::Remote<mojom::CrosBluetoothConfig> remote;
    BindToInProcessInstance(remote.BindNewPipeAndPassReceiver(), scope);
    base::test::TestFuture<scoped_refptr<device::BluetoothAdapter>>
        adapter_future;
    device::BluetoothAdapterFactory::Get()->GetAdapter(
        adapter_future.GetCallback());
    EXPECT_TRUE(adapter_future.Wait());
    return remote;
  }

  void ExpectAllMutationsRejected(
      mojo::Remote<mojom::CrosBluetoothConfig>& remote) {
    ASSERT_EQ(mojom::BluetoothSystemState::kEnabled,
              adapter()->GetAdapterState());

    remote->SetBluetoothEnabledState(/*enabled=*/false);
    remote.FlushForTesting();
    EXPECT_EQ(mojom::BluetoothSystemState::kEnabled,
              adapter()->GetAdapterState());

    adapter()->SetSystemState(mojom::BluetoothSystemState::kDisabled);
    remote->SetBluetoothEnabledWithoutPersistence();
    remote->SetBluetoothHidDetectionInactive(/*is_using_bluetooth=*/false);
    remote->SetBluetoothHidDetectionInactive(/*is_using_bluetooth=*/true);
    remote.FlushForTesting();
    EXPECT_EQ(mojom::BluetoothSystemState::kDisabled,
              adapter()->GetAdapterState());
    adapter()->SetSystemState(mojom::BluetoothSystemState::kEnabled);

    FakeBluetoothDiscoveryDelegate delegate;
    remote->StartDiscovery(delegate.GeneratePendingRemote());
    remote.FlushForTesting();
    EXPECT_TRUE(base::test::RunUntil(
        [&delegate]() { return delegate.num_stop_callbacks() == 1u; }));
    EXPECT_EQ(0u, delegate.num_start_callbacks());
    EXPECT_FALSE(discovery()->HasAtLeastOneDiscoveryClient());

    base::test::TestFuture<bool> connect_future;
    remote->Connect("device_id", connect_future.GetCallback());
    remote.FlushForTesting();
    ASSERT_TRUE(connect_future.IsReady());
    EXPECT_FALSE(connect_future.Get());
    EXPECT_EQ(0u, ops()->perform_connect_call_count());

    base::test::TestFuture<bool> disconnect_future;
    remote->Disconnect("device_id", disconnect_future.GetCallback());
    remote.FlushForTesting();
    ASSERT_TRUE(disconnect_future.IsReady());
    EXPECT_FALSE(disconnect_future.Get());

    base::test::TestFuture<bool> forget_future;
    remote->Forget("device_id", forget_future.GetCallback());
    remote.FlushForTesting();
    ASSERT_TRUE(forget_future.IsReady());
    EXPECT_FALSE(forget_future.Get());

    remote->SetDeviceNickname("device_id", "nickname");
    remote.FlushForTesting();
    EXPECT_EQ(std::nullopt, name_manager()->GetDeviceNickname("device_id"));
  }

  base::test::TaskEnvironment task_environment_;
  sync_preferences::TestingPrefServiceSyncable test_pref_service_;
  std::unique_ptr<test::UserSessionTestEnvironment>
      user_session_test_environment_;
  bool initialized_floss_dbus_manager_ = false;
  bool initialized_bluez_dbus_manager_ = false;
  std::unique_ptr<ScopedBluetoothConfigTestHelper>
      bluetooth_config_test_helper_;
};

TEST_F(CrosBluetoothConfigModificationStateTest,
       RejectsMutationsForSecondaryUser) {
  LogInUsers();
  mojo::Remote<mojom::CrosBluetoothConfig> remote = BindToInterface();

  auto* session_manager = session_manager::SessionManager::Get();
  session_manager->SwitchActiveSession(kSecondaryUserAccountId);
  ExpectAllMutationsRejected(remote);

  // Switching back to the primary user restores all mutations except
  // `SetBluetoothHidDetectionInactive()`, which is only valid pre-session.
  session_manager->SwitchActiveSession(kPrimaryUserAccountId);

  adapter()->SetSystemState(mojom::BluetoothSystemState::kDisabled);
  remote->SetBluetoothHidDetectionInactive(/*is_using_bluetooth=*/false);
  remote.FlushForTesting();
  EXPECT_EQ(mojom::BluetoothSystemState::kDisabled,
            adapter()->GetAdapterState());

  remote->SetBluetoothEnabledWithoutPersistence();
  remote.FlushForTesting();
  EXPECT_EQ(mojom::BluetoothSystemState::kEnabling,
            adapter()->GetAdapterState());
  adapter()->SetSystemState(mojom::BluetoothSystemState::kEnabled);

  remote->SetBluetoothEnabledState(/*enabled=*/false);
  remote.FlushForTesting();
  EXPECT_EQ(mojom::BluetoothSystemState::kDisabling,
            adapter()->GetAdapterState());
  adapter()->SetSystemState(mojom::BluetoothSystemState::kEnabled);

  FakeBluetoothDiscoveryDelegate delegate;
  remote->StartDiscovery(delegate.GeneratePendingRemote());
  remote.FlushForTesting();
  EXPECT_EQ(0u, delegate.num_stop_callbacks());
  EXPECT_TRUE(discovery()->HasAtLeastOneDiscoveryClient());

  base::test::TestFuture<bool> connect_future;
  remote->Connect("device_id", connect_future.GetCallback());
  remote.FlushForTesting();
  EXPECT_EQ(1u, ops()->perform_connect_call_count());
  ops()->CompleteCurrentOperation(true);
  EXPECT_TRUE(connect_future.Get());

  base::test::TestFuture<bool> disconnect_future;
  remote->Disconnect("device_id", disconnect_future.GetCallback());
  remote.FlushForTesting();
  ops()->CompleteCurrentOperation(true);
  EXPECT_TRUE(disconnect_future.Get());

  base::test::TestFuture<bool> forget_future;
  remote->Forget("device_id", forget_future.GetCallback());
  remote.FlushForTesting();
  ops()->CompleteCurrentOperation(true);
  EXPECT_TRUE(forget_future.Get());

  remote->SetDeviceNickname("device_id", "nickname");
  remote.FlushForTesting();
  EXPECT_EQ("nickname", name_manager()->GetDeviceNickname("device_id"));
}

TEST_F(CrosBluetoothConfigModificationStateTest,
       RejectsMutationsWhileScreenLocked) {
  LogInUsers();
  mojo::Remote<mojom::CrosBluetoothConfig> remote = BindToInterface();

  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::LOCKED);
  ExpectAllMutationsRejected(remote);
}

TEST_F(CrosBluetoothConfigModificationStateTest,
       RejectsMutationsForReadOnlyCallerEvenWhenPrimaryActive) {
  LogInUsers();
  mojo::Remote<mojom::CrosBluetoothConfig> read_only_remote =
      BindToInterface(ModificationScope::kReadOnly);
  ExpectAllMutationsRejected(read_only_remote);
}

TEST_F(CrosBluetoothConfigModificationStateTest,
       EnforcesPreSessionScopeBeforeLogin) {
  mojo::Remote<mojom::CrosBluetoothConfig> read_only_remote =
      BindToInterface(ModificationScope::kReadOnly);
  mojo::Remote<mojom::CrosBluetoothConfig> pre_session_remote =
      BindToInterface(ModificationScope::kPreSessionOnly);
  mojo::Remote<mojom::CrosBluetoothConfig> writable_remote =
      BindToInterface(ModificationScope::kCanModify);

  adapter()->SetSystemState(mojom::BluetoothSystemState::kDisabled);
  read_only_remote->SetBluetoothHidDetectionInactive(
      /*is_using_bluetooth=*/false);
  read_only_remote.FlushForTesting();
  EXPECT_EQ(mojom::BluetoothSystemState::kDisabled,
            adapter()->GetAdapterState());

  pre_session_remote->SetBluetoothHidDetectionInactive(
      /*is_using_bluetooth=*/false);
  pre_session_remote.FlushForTesting();
  EXPECT_EQ(mojom::BluetoothSystemState::kEnabling,
            adapter()->GetAdapterState());

  adapter()->SetSystemState(mojom::BluetoothSystemState::kEnabled);
  pre_session_remote->SetBluetoothEnabledState(/*enabled=*/false);
  pre_session_remote.FlushForTesting();
  EXPECT_EQ(mojom::BluetoothSystemState::kDisabling,
            adapter()->GetAdapterState());

  // Creating a session without starting it already blocks HID detection and
  // `kPreSessionOnly` callers.
  adapter()->SetSystemState(mojom::BluetoothSystemState::kDisabled);
  user_session_test_environment_->CreateSession(kPrimaryUserAccountId);
  writable_remote->SetBluetoothHidDetectionInactive(
      /*is_using_bluetooth=*/false);
  writable_remote.FlushForTesting();
  EXPECT_EQ(mojom::BluetoothSystemState::kDisabled,
            adapter()->GetAdapterState());
  adapter()->SetSystemState(mojom::BluetoothSystemState::kEnabled);
  ExpectAllMutationsRejected(pre_session_remote);

  user_session_test_environment_->StartSession();
  ExpectAllMutationsRejected(pre_session_remote);
  writable_remote->SetBluetoothEnabledState(/*enabled=*/false);
  writable_remote.FlushForTesting();
  EXPECT_EQ(mojom::BluetoothSystemState::kDisabling,
            adapter()->GetAdapterState());
}

TEST_F(CrosBluetoothConfigModificationStateTest,
       RejectsMutationsWhenSessionStartedWithoutActiveSession) {
  session_manager::SessionManager::Get()->SessionStarted();
  mojo::Remote<mojom::CrosBluetoothConfig> writable_remote =
      BindToInterface(ModificationScope::kCanModify);

  writable_remote->SetBluetoothEnabledState(/*enabled=*/false);
  writable_remote.FlushForTesting();
  EXPECT_EQ(mojom::BluetoothSystemState::kEnabled,
            adapter()->GetAdapterState());
}

TEST_F(CrosBluetoothConfigModificationStateTest,
       RevokesLiveDiscoveryAndPairingHandlerOnSecondaryUserSwitch) {
  LogInUsers();
  mojo::Remote<mojom::CrosBluetoothConfig> remote = BindToInterface();

  FakeBluetoothDiscoveryDelegate delegate;
  remote->StartDiscovery(delegate.GeneratePendingRemote());
  remote.FlushForTesting();
  ASSERT_TRUE(base::test::RunUntil(
      [&delegate]() { return delegate.num_start_callbacks() == 1u; }));
  ASSERT_TRUE(delegate.pairing_handler().is_bound());
  ASSERT_TRUE(delegate.pairing_handler().is_connected());

  session_manager::SessionManager::Get()->SwitchActiveSession(
      kSecondaryUserAccountId);
  EXPECT_FALSE(discovery()->HasAtLeastOneDiscoveryClient());
  EXPECT_TRUE(base::test::RunUntil(
      [&delegate]() { return delegate.num_stop_callbacks() == 1u; }));
  EXPECT_TRUE(base::test::RunUntil(
      [&delegate]() { return !delegate.pairing_handler().is_connected(); }));
}

TEST_F(CrosBluetoothConfigModificationStateTest,
       RevokesLiveDiscoveryAndPairingHandlerOnScreenLock) {
  LogInUsers();
  mojo::Remote<mojom::CrosBluetoothConfig> remote = BindToInterface();

  FakeBluetoothDiscoveryDelegate delegate;
  remote->StartDiscovery(delegate.GeneratePendingRemote());
  remote.FlushForTesting();
  ASSERT_TRUE(base::test::RunUntil(
      [&delegate]() { return delegate.num_start_callbacks() == 1u; }));
  ASSERT_TRUE(delegate.pairing_handler().is_connected());

  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::LOCKED);
  EXPECT_FALSE(discovery()->HasAtLeastOneDiscoveryClient());
  EXPECT_TRUE(base::test::RunUntil(
      [&delegate]() { return delegate.num_stop_callbacks() == 1u; }));
  EXPECT_TRUE(base::test::RunUntil(
      [&delegate]() { return !delegate.pairing_handler().is_connected(); }));
}

TEST_F(CrosBluetoothConfigModificationStateTest,
       CancelsQueuedDeviceOperationsWhenUnmodifiable) {
  LogInUsers();
  mojo::Remote<mojom::CrosBluetoothConfig> remote = BindToInterface();

  base::test::TestFuture<bool> first_future;
  base::test::TestFuture<bool> queued_future;
  remote->Connect("device_1", first_future.GetCallback());
  remote->Connect("device_2", queued_future.GetCallback());
  remote.FlushForTesting();
  ASSERT_EQ(1u, ops()->perform_connect_call_count());
  ASSERT_FALSE(queued_future.IsReady());

  session_manager::SessionManager::Get()->SwitchActiveSession(
      kSecondaryUserAccountId);
  EXPECT_TRUE(queued_future.Wait());
  EXPECT_FALSE(queued_future.Get());

  // Completing the already-started first operation must not start the canceled
  // queued operation.
  ops()->CompleteCurrentOperation(/*success=*/true);
  EXPECT_TRUE(first_future.Get());
  EXPECT_EQ(1u, ops()->perform_connect_call_count());
}

}  // namespace ash::bluetooth_config
