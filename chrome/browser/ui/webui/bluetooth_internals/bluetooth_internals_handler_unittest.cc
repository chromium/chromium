// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/bluetooth_internals/bluetooth_internals_handler.h"

#include <memory>

#include "base/location.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/task/sequenced_task_runner.h"
#include "base/test/test_future.h"
#include "chrome/browser/ui/webui/bluetooth_internals/bluetooth_internals.mojom.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chromeos/ash/components/browser_context_helper/annotated_account_id.h"
#include "chromeos/ash/services/bluetooth_config/fake_adapter_state_controller.h"
#include "chromeos/ash/services/bluetooth_config/public/mojom/cros_bluetooth_config.mojom.h"
#include "chromeos/ash/services/bluetooth_config/scoped_bluetooth_config_test_helper.h"
#include "components/account_id/account_id.h"
#include "components/account_id/account_id_literal.h"
#include "components/prefs/testing_pref_service.h"
#include "components/session_manager/core/session_manager.h"
#include "components/session_manager/session_manager_types.h"
#include "components/session_manager/test/user_session_test_environment.h"
#include "device/bluetooth/bluetooth_adapter.h"
#include "device/bluetooth/bluetooth_adapter_factory.h"
#include "device/bluetooth/dbus/bluez_dbus_manager.h"
#include "device/bluetooth/floss/floss_dbus_manager.h"
#include "device/bluetooth/floss/floss_features.h"
#include "google_apis/gaia/gaia_id.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace {

using ash::bluetooth_config::mojom::BluetoothSystemState;

constexpr AccountId::Literal kPrimaryUserAccountId =
    AccountId::Literal::FromUserEmailGaiaId("primary@example.com",
                                            GaiaId::Literal("fakegaia1"));
constexpr AccountId::Literal kSecondaryUserAccountId =
    AccountId::Literal::FromUserEmailGaiaId("secondary@example.com",
                                            GaiaId::Literal("fakegaia2"));

class BluetoothInternalsHandlerTest : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    ash::test::UserSessionTestEnvironment::RegisterLocalStatePrefs(
        local_state_.registry());
    multi_user_environment_ =
        std::make_unique<ash::test::UserSessionTestEnvironment>(&local_state_);
    ASSERT_TRUE(multi_user_environment_->AddRegularUser(kPrimaryUserAccountId));
    ASSERT_TRUE(
        multi_user_environment_->AddRegularUser(kSecondaryUserAccountId));
    multi_user_environment_->LogIn(kPrimaryUserAccountId);
    multi_user_environment_->LogIn(kSecondaryUserAccountId);
    ash::AnnotatedAccountId::Set(profile(), GetProfileAccountId());

    if (floss::features::IsFlossEnabled()) {
      initialized_floss_dbus_manager_ =
          !floss::FlossDBusManager::IsInitialized();
    } else {
      initialized_bluez_dbus_manager_ =
          !bluez::BluezDBusManager::IsInitialized();
    }
    bluetooth_config_test_helper_ = std::make_unique<
        ash::bluetooth_config::ScopedBluetoothConfigTestHelper>();

    handler_ = std::make_unique<BluetoothInternalsHandler>(
        main_rfh(), handler_remote_.BindNewPipeAndPassReceiver());

    // Wait for `BindToInProcessInstance()`'s adapter callback and initial
    // `OnPropertiesUpdated()` delivery.
    base::test::TestFuture<scoped_refptr<device::BluetoothAdapter>>
        adapter_future;
    device::BluetoothAdapterFactory::Get()->GetAdapter(
        adapter_future.GetCallback());
    ASSERT_TRUE(adapter_future.Wait());
    handler_->FlushForTesting();
  }

  void TearDown() override {
    handler_remote_.reset();
    handler_.reset();
    bluetooth_config_test_helper_.reset();
    if (initialized_floss_dbus_manager_) {
      device::BluetoothAdapterFactory::Shutdown();
      floss::FlossDBusManager::Shutdown();
    }
    if (initialized_bluez_dbus_manager_) {
      device::BluetoothAdapterFactory::Shutdown();
      bluez::BluezDBusManager::Shutdown();
    }
    multi_user_environment_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  virtual AccountId GetProfileAccountId() const {
    return kPrimaryUserAccountId;
  }

  BluetoothSystemState GetAdapterState() const {
    return bluetooth_config_test_helper_->fake_adapter_state_controller()
        ->GetAdapterState();
  }

  void SetAdapterState(BluetoothSystemState state) {
    bluetooth_config_test_helper_->fake_adapter_state_controller()
        ->SetSystemState(state);
    handler_->FlushForTesting();
  }

  void StartRestart(base::test::TestFuture<void>& future) {
    handler_remote_->RestartSystemBluetooth(future.GetCallback());
    handler_remote_.FlushForTesting();
    handler_->FlushForTesting();
  }

  void SetSessionState(session_manager::SessionState state) {
    session_manager::SessionManager::Get()->SetSessionState(state);
    handler_->FlushForTesting();
  }

  TestingPrefServiceSimple local_state_;
  std::unique_ptr<ash::test::UserSessionTestEnvironment>
      multi_user_environment_;
  bool initialized_floss_dbus_manager_ = false;
  bool initialized_bluez_dbus_manager_ = false;
  std::unique_ptr<ash::bluetooth_config::ScopedBluetoothConfigTestHelper>
      bluetooth_config_test_helper_;
  mojo::Remote<mojom::BluetoothInternalsHandler> handler_remote_;
  std::unique_ptr<BluetoothInternalsHandler> handler_;
};

class BluetoothInternalsHandlerSecondaryProfileTest
    : public BluetoothInternalsHandlerTest {
 protected:
  AccountId GetProfileAccountId() const override {
    return kSecondaryUserAccountId;
  }
};

TEST_F(BluetoothInternalsHandlerTest,
       RestartSystemBluetoothSucceedsForPrimary) {
  ASSERT_EQ(BluetoothSystemState::kEnabled, GetAdapterState());

  base::test::TestFuture<void> restart_future;
  StartRestart(restart_future);
  EXPECT_EQ(BluetoothSystemState::kDisabling, GetAdapterState());
  EXPECT_FALSE(restart_future.IsReady());

  SetAdapterState(BluetoothSystemState::kDisabled);
  handler_->FlushForTesting();
  EXPECT_EQ(BluetoothSystemState::kEnabling, GetAdapterState());
  EXPECT_FALSE(restart_future.IsReady());

  SetAdapterState(BluetoothSystemState::kEnabled);
  EXPECT_TRUE(restart_future.Wait());
}

TEST_F(BluetoothInternalsHandlerTest,
       RestartSystemBluetoothNoOpForSecondaryUser) {
  session_manager::SessionManager::Get()->SwitchActiveSession(
      kSecondaryUserAccountId);
  handler_->FlushForTesting();

  base::test::TestFuture<void> restart_future;
  StartRestart(restart_future);
  EXPECT_TRUE(restart_future.IsReady());
  EXPECT_EQ(BluetoothSystemState::kEnabled, GetAdapterState());
}

TEST_F(BluetoothInternalsHandlerTest,
       RestartSystemBluetoothNoOpOnSynchronousLock) {
  // Locking rejects immediately before async `OnPropertiesUpdated()` delivery.
  session_manager::SessionManager::Get()->SetSessionState(
      session_manager::SessionState::LOCKED);
  base::test::TestFuture<void> locked_future;
  handler_remote_->RestartSystemBluetooth(locked_future.GetCallback());
  handler_remote_.FlushForTesting();
  EXPECT_TRUE(locked_future.IsReady());
  EXPECT_EQ(BluetoothSystemState::kEnabled, GetAdapterState());
}

TEST_F(BluetoothInternalsHandlerSecondaryProfileTest,
       RestartSystemBluetoothNoOpWhilePrimaryActive) {
  base::test::TestFuture<void> restart_future;
  handler_remote_->RestartSystemBluetooth(restart_future.GetCallback());
  handler_remote_.FlushForTesting();
  EXPECT_TRUE(restart_future.IsReady());
  EXPECT_EQ(BluetoothSystemState::kEnabled, GetAdapterState());
}

TEST_F(BluetoothInternalsHandlerTest,
       ConcurrentRestartSystemBluetoothPreservesFirstRestart) {
  base::test::TestFuture<void> first_future;
  StartRestart(first_future);
  ASSERT_EQ(BluetoothSystemState::kDisabling, GetAdapterState());

  // A concurrent restart request resolves immediately without clobbering the
  // in-flight callback or flipping the initial adapter state.
  base::test::TestFuture<void> second_future;
  handler_remote_->RestartSystemBluetooth(second_future.GetCallback());
  handler_remote_.FlushForTesting();
  EXPECT_TRUE(second_future.IsReady());
  EXPECT_FALSE(first_future.IsReady());

  SetAdapterState(BluetoothSystemState::kDisabled);
  handler_->FlushForTesting();
  EXPECT_EQ(BluetoothSystemState::kEnabling, GetAdapterState());
  SetAdapterState(BluetoothSystemState::kEnabled);
  EXPECT_TRUE(first_future.Wait());
}

TEST_F(BluetoothInternalsHandlerTest,
       RestartSystemBluetoothRestoresAfterUnmodifiableMidRestart) {
  base::test::TestFuture<void> restart_future;
  StartRestart(restart_future);
  ASSERT_EQ(BluetoothSystemState::kDisabling, GetAdapterState());
  ASSERT_FALSE(restart_future.IsReady());

  // Locking the screen mid-restart resolves the pending callback without
  // issuing another power request while locked.
  SetSessionState(session_manager::SessionState::LOCKED);
  EXPECT_TRUE(restart_future.Wait());

  SetAdapterState(BluetoothSystemState::kDisabled);
  EXPECT_EQ(BluetoothSystemState::kDisabled, GetAdapterState());

  // Unlocking restores the adapter back toward its initial enabled state.
  SetSessionState(session_manager::SessionState::ACTIVE);
  ASSERT_EQ(BluetoothSystemState::kEnabling, GetAdapterState());

  // Simulate a failed power-on so a second restart supersedes `kInFlight` and
  // keeps the original enabled initial state across another lock.
  SetAdapterState(BluetoothSystemState::kDisabled);
  base::test::TestFuture<void> second_future;
  StartRestart(second_future);
  SetSessionState(session_manager::SessionState::LOCKED);
  ASSERT_TRUE(second_future.Wait());
  SetAdapterState(BluetoothSystemState::kDisabled);
  SetSessionState(session_manager::SessionState::ACTIVE);
  EXPECT_EQ(BluetoothSystemState::kEnabling, GetAdapterState());
}

TEST_F(BluetoothInternalsHandlerTest,
       RestartSystemBluetoothDoesNotRestoreOnDestroyWhileLocked) {
  base::test::TestFuture<void> restart_future;
  StartRestart(restart_future);
  ASSERT_EQ(BluetoothSystemState::kDisabling, GetAdapterState());

  SetSessionState(session_manager::SessionState::LOCKED);
  EXPECT_TRUE(restart_future.Wait());

  SetAdapterState(BluetoothSystemState::kDisabled);
  handler_remote_.reset();
  handler_.reset();
  // Drain any asynchronous Mojo call `~BluetoothInternalsHandler()` would have
  // dispatched while locked.
  base::RunLoop run_loop;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, run_loop.QuitClosure());
  run_loop.Run();
  EXPECT_EQ(BluetoothSystemState::kDisabled, GetAdapterState());
}

TEST_F(BluetoothInternalsHandlerTest,
       RestartSystemBluetoothPreservesRestartAcrossTransientUnavailable) {
  base::test::TestFuture<void> restart_future;
  StartRestart(restart_future);
  ASSERT_EQ(BluetoothSystemState::kDisabling, GetAdapterState());
  ASSERT_FALSE(restart_future.IsReady());

  // Transient unavailability during the off phase must not abort the restart.
  SetAdapterState(BluetoothSystemState::kUnavailable);
  EXPECT_FALSE(restart_future.IsReady());

  SetAdapterState(BluetoothSystemState::kDisabled);
  handler_->FlushForTesting();
  EXPECT_EQ(BluetoothSystemState::kEnabling, GetAdapterState());
  EXPECT_FALSE(restart_future.IsReady());

  SetAdapterState(BluetoothSystemState::kEnabled);
  EXPECT_TRUE(restart_future.Wait());
}

TEST_F(BluetoothInternalsHandlerTest,
       RestartSystemBluetoothRetriesRestoreAfterUnavailableDuringEnable) {
  base::test::TestFuture<void> restart_future;
  StartRestart(restart_future);
  ASSERT_EQ(BluetoothSystemState::kDisabling, GetAdapterState());

  SetSessionState(session_manager::SessionState::LOCKED);
  EXPECT_TRUE(restart_future.Wait());

  SetAdapterState(BluetoothSystemState::kDisabled);

  // Unlocking issues the deferred enable request.
  SetSessionState(session_manager::SessionState::ACTIVE);
  ASSERT_EQ(BluetoothSystemState::kEnabling, GetAdapterState());

  // Transient unavailability cancels the in-progress enable in the service;
  // when the adapter returns disabled, the handler must retry restoration.
  SetAdapterState(BluetoothSystemState::kUnavailable);
  SetAdapterState(BluetoothSystemState::kDisabled);
  EXPECT_EQ(BluetoothSystemState::kEnabling, GetAdapterState());

  // Reaching the target clears restoration so a later manual disable does not
  // trigger another restore.
  SetAdapterState(BluetoothSystemState::kEnabled);
  SetAdapterState(BluetoothSystemState::kUnavailable);
  SetAdapterState(BluetoothSystemState::kDisabled);
  EXPECT_EQ(BluetoothSystemState::kDisabled, GetAdapterState());
}

}  // namespace
