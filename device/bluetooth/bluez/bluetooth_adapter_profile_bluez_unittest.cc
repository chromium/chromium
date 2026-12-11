// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "device/bluetooth/bluez/bluetooth_adapter_profile_bluez.h"

#include <memory>
#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/run_loop.h"
#include "base/task/single_thread_task_runner.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "device/bluetooth/bluetooth_adapter.h"
#include "device/bluetooth/bluetooth_adapter_factory.h"
#include "device/bluetooth/bluez/bluetooth_adapter_bluez.h"
#include "device/bluetooth/dbus/bluetooth_profile_service_provider.h"
#include "device/bluetooth/dbus/bluez_dbus_manager.h"
#include "device/bluetooth/dbus/fake_bluetooth_adapter_client.h"
#include "device/bluetooth/dbus/fake_bluetooth_agent_manager_client.h"
#include "device/bluetooth/dbus/fake_bluetooth_device_client.h"
#include "device/bluetooth/dbus/fake_bluetooth_profile_manager_client.h"
#include "device/bluetooth/floss/floss_features.h"
#include "device/bluetooth/public/cpp/bluetooth_uuid.h"
#include "testing/gtest/include/gtest/gtest.h"

using device::BluetoothAdapter;
using device::BluetoothUUID;

namespace bluez {

namespace {

// Retains the success callback while reporting a synchronous failure, as the
// production D-Bus client can do. That callback owns the failed provider.
class TestProfileManagerClient : public FakeBluetoothProfileManagerClient {
 public:
  void FailNextRegistration() {
    fail_next_registration_ = true;
    error_callback_returned_ = false;
  }

  bool error_callback_returned() const { return error_callback_returned_; }

  void RegisterProfile(const dbus::ObjectPath& profile_path,
                       const std::string& uuid,
                       const Options& options,
                       base::OnceClosure callback,
                       ErrorCallback error_callback) override {
    if (std::exchange(fail_next_registration_, false)) {
      std::move(error_callback)
          .Run("org.bluez.Error.Failed", "Forced registration failure");
      error_callback_returned_ = true;
      return;
    }
    FakeBluetoothProfileManagerClient::RegisterProfile(
        profile_path, uuid, options, std::move(callback),
        std::move(error_callback));
  }

 private:
  bool fail_next_registration_ = false;
  bool error_callback_returned_ = false;
};

}  // namespace

class BluetoothAdapterProfileBlueZTest : public testing::Test {
 public:
  BluetoothAdapterProfileBlueZTest()
      : success_callback_count_(0),
        error_callback_count_(0),
        fake_delegate_paired_(
            bluez::FakeBluetoothDeviceClient::kPairedDevicePath),
        fake_delegate_autopair_(
            bluez::FakeBluetoothDeviceClient::kLegacyAutopairPath),
        fake_delegate_listen_(""),
        profile_user_ptr_(nullptr) {}

  void SetUp() override {
    // TODO(b/266989920) Remove when Floss fake implementation is completed.
    if (floss::features::IsFlossEnabled()) {
      GTEST_SKIP();
    }
    std::unique_ptr<bluez::BluezDBusManagerSetter> dbus_setter =
        bluez::BluezDBusManager::GetSetterForTesting();

    dbus_setter->SetBluetoothAdapterClient(
        std::make_unique<bluez::FakeBluetoothAdapterClient>());
    dbus_setter->SetBluetoothAgentManagerClient(
        std::make_unique<bluez::FakeBluetoothAgentManagerClient>());
    dbus_setter->SetBluetoothDeviceClient(
        std::make_unique<bluez::FakeBluetoothDeviceClient>());
    dbus_setter->SetBluetoothProfileManagerClient(
        std::make_unique<TestProfileManagerClient>());

    // Grab a pointer to the adapter.
    base::RunLoop run_loop;
    device::BluetoothAdapterFactory::Get()->GetAdapter(
        base::BindLambdaForTesting(
            [&](scoped_refptr<BluetoothAdapter> adapter) {
              adapter_ = std::move(adapter);
              run_loop.Quit();
            }));
    run_loop.Run();
    ASSERT_TRUE(adapter_);
    ASSERT_TRUE(adapter_->IsInitialized());
    ASSERT_TRUE(adapter_->IsPresent());

    // Turn on the adapter.
    adapter_->SetPowered(true, base::DoNothing(), base::DoNothing());
    ASSERT_TRUE(adapter_->IsPowered());
  }

  void TearDown() override {
    if (floss::features::IsFlossEnabled()) {
      return;
    }
    profile_.reset();
    adapter_ = nullptr;
    bluez::BluezDBusManager::Shutdown();
  }

  class FakeDelegate : public bluez::BluetoothProfileServiceProvider::Delegate {
   public:
    FakeDelegate(const std::string& device_path) : connections_(0) {
      device_path_ = dbus::ObjectPath(device_path);
    }

    // bluez::BluetoothProfileServiceProvider::Delegate:
    void Released() override {
      // noop
    }

    void NewConnection(
        const dbus::ObjectPath& device_path,
        base::ScopedFD fd,
        const bluez::BluetoothProfileServiceProvider::Delegate::Options&
            options,
        ConfirmationCallback callback) override {
      ++connections_;
      fd.reset();
      std::move(callback).Run(SUCCESS);
      if (device_path_.value() != "")
        ASSERT_EQ(device_path_, device_path);
    }

    void RequestDisconnection(const dbus::ObjectPath& device_path,
                              ConfirmationCallback callback) override {
      ++disconnections_;
    }

    void Cancel() override {
      // noop
    }

    unsigned int connections_;
    unsigned int disconnections_;
    dbus::ObjectPath device_path_;
  };

  void ProfileSuccessCallback(
      std::unique_ptr<BluetoothAdapterProfileBlueZ> profile) {
    profile_.swap(profile);
    ++success_callback_count_;
  }

  void ProfileUserSuccessCallback(BluetoothAdapterProfileBlueZ* profile) {
    profile_user_ptr_ = profile;
    ++success_callback_count_;
  }

  void MatchedProfileCallback(BluetoothAdapterProfileBlueZ* profile) {
    ASSERT_EQ(profile_user_ptr_, profile);
    ++success_callback_count_;
  }

  void DBusConnectSuccessCallback() { ++success_callback_count_; }

  void DBusErrorCallback(const std::string& error_name,
                         const std::string& error_message) {
    ++error_callback_count_;
  }

  void BasicErrorCallback(const std::string& error_message) {
    ++error_callback_count_;
  }

 protected:
  enum class RegistrationState { kPending, kRegistered };

  void ExpectIncompatibleOptionsRejected(RegistrationState state) {
    BluetoothProfileManagerClient::Options first_options;
    first_options.require_authentication = std::make_unique<bool>(false);
    BluetoothProfileManagerClient::Options second_options;
    second_options.require_authentication = std::make_unique<bool>(true);
    ExpectProfileSharing(state, first_options, second_options,
                         /*expect_shared=*/false);
  }

  void ExpectProfileSharing(
      RegistrationState state,
      const BluetoothProfileManagerClient::Options& first_options,
      const BluetoothProfileManagerClient::Options& second_options,
      bool expect_shared,
      base::OnceClosure before_second_request = {}) {
    BluetoothUUID uuid(bluez::FakeBluetoothProfileManagerClient::kRfcommUuid);
    auto* adapter = static_cast<BluetoothAdapterBlueZ*>(adapter_.get());

    base::test::TestFuture<BluetoothAdapterProfileBlueZ*> first_registration;
    adapter->UseProfile(
        uuid, fake_delegate_paired_.device_path_, first_options,
        &fake_delegate_paired_, first_registration.GetCallback(),
        base::BindLambdaForTesting([&](const std::string& error) {
          ADD_FAILURE() << error;
          first_registration.SetValue(nullptr);
        }));
    if (state == RegistrationState::kRegistered) {
      ASSERT_TRUE(first_registration.Get());
    }
    if (before_second_request) {
      std::move(before_second_request).Run();
    }

    base::test::TestFuture<bool> second_registration;
    std::string second_error;
    adapter->UseProfile(
        uuid, fake_delegate_autopair_.device_path_, second_options,
        &fake_delegate_autopair_,
        base::BindLambdaForTesting([&](BluetoothAdapterProfileBlueZ*) {
          second_registration.SetValue(true);
        }),
        base::BindLambdaForTesting([&](const std::string& error) {
          second_error = error;
          second_registration.SetValue(false);
        }));

    auto* profile = first_registration.Get();
    ASSERT_TRUE(profile);
    const bool second_registered = second_registration.Get();
    EXPECT_EQ(second_registered, expect_shared);
    if (!second_registered) {
      EXPECT_EQ(second_error, "Incompatible profile options");
    }

    if (second_registered) {
      profile->RemoveDelegate(fake_delegate_autopair_.device_path_,
                              base::DoNothing());
    }
    adapter->ReleaseProfile(fake_delegate_paired_.device_path_, profile);
    base::RunLoop cleanup;
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, cleanup.QuitClosure());
    cleanup.Run();
  }

  base::test::TaskEnvironment task_environment_;

  scoped_refptr<BluetoothAdapter> adapter_;

  unsigned int success_callback_count_;
  unsigned int error_callback_count_;

  FakeDelegate fake_delegate_paired_;
  FakeDelegate fake_delegate_autopair_;
  FakeDelegate fake_delegate_listen_;

  std::unique_ptr<BluetoothAdapterProfileBlueZ> profile_;

  // unowned pointer as expected to be used by clients of
  // BluetoothAdapterBlueZ::UseProfile like BluetoothSocketBlueZ
  raw_ptr<BluetoothAdapterProfileBlueZ, DanglingUntriaged> profile_user_ptr_;
};

TEST_F(BluetoothAdapterProfileBlueZTest, DelegateCount) {
  BluetoothUUID uuid(bluez::FakeBluetoothProfileManagerClient::kRfcommUuid);
  bluez::BluetoothProfileManagerClient::Options options;

  options.require_authentication = std::make_unique<bool>(false);

  BluetoothAdapterProfileBlueZ::Register(
      uuid, options,
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::ProfileSuccessCallback,
                     base::Unretained(this)),
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::DBusErrorCallback,
                     base::Unretained(this)));

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(profile_);
  EXPECT_EQ(1U, success_callback_count_);
  EXPECT_EQ(0U, error_callback_count_);

  EXPECT_EQ(0U, profile_->DelegateCount());

  profile_->SetDelegate(fake_delegate_paired_.device_path_,
                        &fake_delegate_paired_);

  EXPECT_EQ(1U, profile_->DelegateCount());

  profile_->RemoveDelegate(fake_delegate_autopair_.device_path_,
                           base::DoNothing());

  EXPECT_EQ(1U, profile_->DelegateCount());

  profile_->RemoveDelegate(fake_delegate_paired_.device_path_,
                           base::DoNothing());

  EXPECT_EQ(0U, profile_->DelegateCount());
}

TEST_F(BluetoothAdapterProfileBlueZTest, BlackHole) {
  BluetoothUUID uuid(bluez::FakeBluetoothProfileManagerClient::kRfcommUuid);
  bluez::BluetoothProfileManagerClient::Options options;

  options.require_authentication = std::make_unique<bool>(false);

  BluetoothAdapterProfileBlueZ::Register(
      uuid, options,
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::ProfileSuccessCallback,
                     base::Unretained(this)),
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::DBusErrorCallback,
                     base::Unretained(this)));

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(profile_);
  EXPECT_EQ(1U, success_callback_count_);
  EXPECT_EQ(0U, error_callback_count_);

  bluez::BluezDBusManager::Get()->GetBluetoothDeviceClient()->ConnectProfile(
      dbus::ObjectPath(bluez::FakeBluetoothDeviceClient::kPairedDevicePath),
      bluez::FakeBluetoothProfileManagerClient::kRfcommUuid,
      base::BindOnce(
          &BluetoothAdapterProfileBlueZTest::DBusConnectSuccessCallback,
          base::Unretained(this)),
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::DBusErrorCallback,
                     base::Unretained(this)));

  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(1U, success_callback_count_);
  EXPECT_EQ(1U, error_callback_count_);

  EXPECT_EQ(0U, fake_delegate_paired_.connections_);
}

TEST_F(BluetoothAdapterProfileBlueZTest, Routing) {
  BluetoothUUID uuid(bluez::FakeBluetoothProfileManagerClient::kRfcommUuid);
  bluez::BluetoothProfileManagerClient::Options options;

  options.require_authentication = std::make_unique<bool>(false);

  BluetoothAdapterProfileBlueZ::Register(
      uuid, options,
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::ProfileSuccessCallback,
                     base::Unretained(this)),
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::DBusErrorCallback,
                     base::Unretained(this)));

  base::RunLoop().RunUntilIdle();

  ASSERT_TRUE(profile_);
  ASSERT_EQ(1U, success_callback_count_);
  ASSERT_EQ(0U, error_callback_count_);

  profile_->SetDelegate(fake_delegate_paired_.device_path_,
                        &fake_delegate_paired_);
  profile_->SetDelegate(fake_delegate_autopair_.device_path_,
                        &fake_delegate_autopair_);
  profile_->SetDelegate(fake_delegate_listen_.device_path_,
                        &fake_delegate_listen_);

  bluez::BluezDBusManager::Get()->GetBluetoothDeviceClient()->ConnectProfile(
      dbus::ObjectPath(bluez::FakeBluetoothDeviceClient::kPairedDevicePath),
      bluez::FakeBluetoothProfileManagerClient::kRfcommUuid,
      base::BindOnce(
          &BluetoothAdapterProfileBlueZTest::DBusConnectSuccessCallback,
          base::Unretained(this)),
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::DBusErrorCallback,
                     base::Unretained(this)));

  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(2U, success_callback_count_);
  EXPECT_EQ(0U, error_callback_count_);

  EXPECT_EQ(1U, fake_delegate_paired_.connections_);

  bluez::BluezDBusManager::Get()->GetBluetoothDeviceClient()->ConnectProfile(
      dbus::ObjectPath(bluez::FakeBluetoothDeviceClient::kLegacyAutopairPath),
      bluez::FakeBluetoothProfileManagerClient::kRfcommUuid,
      base::BindOnce(
          &BluetoothAdapterProfileBlueZTest::DBusConnectSuccessCallback,
          base::Unretained(this)),
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::DBusErrorCallback,
                     base::Unretained(this)));

  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(3U, success_callback_count_);
  EXPECT_EQ(0U, error_callback_count_);

  EXPECT_EQ(1U, fake_delegate_autopair_.connections_);

  // Incoming connections look the same from BlueZ.
  bluez::BluezDBusManager::Get()->GetBluetoothDeviceClient()->ConnectProfile(
      dbus::ObjectPath(bluez::FakeBluetoothDeviceClient::kDisplayPinCodePath),
      bluez::FakeBluetoothProfileManagerClient::kRfcommUuid,
      base::BindOnce(
          &BluetoothAdapterProfileBlueZTest::DBusConnectSuccessCallback,
          base::Unretained(this)),
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::DBusErrorCallback,
                     base::Unretained(this)));

  base::RunLoop().RunUntilIdle();

  EXPECT_EQ(4U, success_callback_count_);
  EXPECT_EQ(0U, error_callback_count_);

  EXPECT_EQ(1U, fake_delegate_listen_.connections_);
}

TEST_F(BluetoothAdapterProfileBlueZTest, SimultaneousRegister) {
  BluetoothUUID uuid(bluez::FakeBluetoothProfileManagerClient::kRfcommUuid);
  bluez::BluetoothProfileManagerClient::Options options;
  BluetoothAdapterBlueZ* adapter =
      static_cast<BluetoothAdapterBlueZ*>(adapter_.get());

  options.require_authentication = std::make_unique<bool>(false);

  success_callback_count_ = 0;
  error_callback_count_ = 0;

  adapter->UseProfile(
      uuid, fake_delegate_paired_.device_path_, options, &fake_delegate_paired_,
      base::BindOnce(
          &BluetoothAdapterProfileBlueZTest::ProfileUserSuccessCallback,
          base::Unretained(this)),
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::BasicErrorCallback,
                     base::Unretained(this)));

  adapter->UseProfile(
      uuid, fake_delegate_autopair_.device_path_, options,
      &fake_delegate_autopair_,
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::MatchedProfileCallback,
                     base::Unretained(this)),
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::BasicErrorCallback,
                     base::Unretained(this)));

  base::RunLoop().RunUntilIdle();

  EXPECT_TRUE(profile_user_ptr_);
  EXPECT_EQ(2U, success_callback_count_);
  EXPECT_EQ(0U, error_callback_count_);

  adapter->ReleaseProfile(fake_delegate_paired_.device_path_,
                          profile_user_ptr_);
  adapter->ReleaseProfile(fake_delegate_autopair_.device_path_,
                          profile_user_ptr_);

  base::RunLoop().RunUntilIdle();
}

TEST_F(BluetoothAdapterProfileBlueZTest,
       RejectsIncompatibleOptionsAfterRegistration) {
  ExpectIncompatibleOptionsRejected(RegistrationState::kRegistered);
}

TEST_F(BluetoothAdapterProfileBlueZTest,
       RejectsIncompatibleOptionsDuringRegistration) {
  ExpectIncompatibleOptionsRejected(RegistrationState::kPending);
}

namespace {

using ProfileOptions = BluetoothProfileManagerClient::Options;

std::unique_ptr<ProfileOptions> CreateProfileOptions() {
  auto options = std::make_unique<ProfileOptions>();
  options->name = std::make_unique<std::string>("Profile");
  options->service = std::make_unique<std::string>(
      FakeBluetoothProfileManagerClient::kRfcommUuid);
  options->role = BluetoothProfileManagerClient::CLIENT;
  options->channel = std::make_unique<uint16_t>(7);
  options->psm = std::make_unique<uint16_t>(9);
  options->require_authentication = std::make_unique<bool>(false);
  options->require_authorization = std::make_unique<bool>(false);
  options->auto_connect = std::make_unique<bool>(false);
  options->service_record = std::make_unique<std::string>("<record/>");
  options->version = std::make_unique<uint16_t>(1);
  options->features = std::make_unique<uint16_t>(1);
  return options;
}

struct ProfileOptionCase {
  const char* name;
  void (*change)(ProfileOptions& options);
};

constexpr ProfileOptionCase kProfileOptionCases[] = {
    {"Name",
     [](ProfileOptions& o) {
       o.name = std::make_unique<std::string>("Other profile");
     }},
    {"Service",
     [](ProfileOptions& o) {
       o.service = std::make_unique<std::string>(
           FakeBluetoothProfileManagerClient::kL2capUuid);
     }},
    {"Role",
     [](ProfileOptions& o) { o.role = BluetoothProfileManagerClient::SERVER; }},
    {"Channel",
     [](ProfileOptions& o) { o.channel = std::make_unique<uint16_t>(8); }},
    {"Psm", [](ProfileOptions& o) { o.psm = std::make_unique<uint16_t>(11); }},
    {"Authentication",
     [](ProfileOptions& o) {
       o.require_authentication = std::make_unique<bool>(true);
     }},
    {"Authorization",
     [](ProfileOptions& o) {
       o.require_authorization = std::make_unique<bool>(true);
     }},
    {"AutoConnect",
     [](ProfileOptions& o) { o.auto_connect = std::make_unique<bool>(true); }},
    {"ServiceRecord",
     [](ProfileOptions& o) {
       o.service_record = std::make_unique<std::string>("<record></record>");
     }},
    {"Version",
     [](ProfileOptions& o) { o.version = std::make_unique<uint16_t>(2); }},
    {"Features",
     [](ProfileOptions& o) { o.features = std::make_unique<uint16_t>(2); }},
};

}  // namespace

// Each parameter changes one option in the second request. Both registration
// phases must reject it without disturbing the first request.
class BluetoothProfileOptionsTest
    : public BluetoothAdapterProfileBlueZTest,
      public testing::WithParamInterface<ProfileOptionCase> {};

TEST_P(BluetoothProfileOptionsTest, RejectsDifferentOption) {
  for (RegistrationState state :
       {RegistrationState::kPending, RegistrationState::kRegistered}) {
    SCOPED_TRACE(state == RegistrationState::kPending ? "pending"
                                                      : "registered");
    auto first = CreateProfileOptions();
    auto second = CreateProfileOptions();
    GetParam().change(*second);
    ExpectProfileSharing(state, *first, *second, /*expect_shared=*/false);
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    BluetoothProfileOptionsTest,
    testing::ValuesIn(kProfileOptionCases),
    [](const testing::TestParamInfo<ProfileOptionCase>& info) {
      return info.param.name;
    });

TEST_F(BluetoothAdapterProfileBlueZTest, SharesEqualOptionValues) {
  for (RegistrationState state :
       {RegistrationState::kPending, RegistrationState::kRegistered}) {
    SCOPED_TRACE(state == RegistrationState::kPending ? "pending"
                                                      : "registered");
    auto first = CreateProfileOptions();
    auto second = CreateProfileOptions();
    ExpectProfileSharing(state, *first, *second, /*expect_shared=*/true);
  }
}

TEST_F(BluetoothAdapterProfileBlueZTest, DistinguishesAbsentAndFalseOptions) {
  for (RegistrationState state :
       {RegistrationState::kPending, RegistrationState::kRegistered}) {
    SCOPED_TRACE(state == RegistrationState::kPending ? "pending"
                                                      : "registered");
    ProfileOptions first;
    ProfileOptions second;
    second.require_authentication = std::make_unique<bool>(false);
    ExpectProfileSharing(state, first, second, /*expect_shared=*/false);
  }
}

TEST_F(BluetoothAdapterProfileBlueZTest, RetainsOriginalOptionValues) {
  for (RegistrationState state :
       {RegistrationState::kPending, RegistrationState::kRegistered}) {
    SCOPED_TRACE(state == RegistrationState::kPending ? "pending"
                                                      : "registered");
    ProfileOptions first;
    first.require_authentication = std::make_unique<bool>(false);
    ProfileOptions second;
    second.require_authentication = std::make_unique<bool>(true);
    ExpectProfileSharing(state, first, second, /*expect_shared=*/false,
                         base::BindLambdaForTesting(
                             [&] { *first.require_authentication = true; }));
  }
}

TEST_F(BluetoothAdapterProfileBlueZTest,
       RetryAfterSynchronousRegistrationError) {
  BluetoothUUID uuid(FakeBluetoothProfileManagerClient::kRfcommUuid);
  auto* adapter = static_cast<BluetoothAdapterBlueZ*>(adapter_.get());
  auto* manager = static_cast<TestProfileManagerClient*>(
      BluezDBusManager::Get()->GetBluetoothProfileManagerClient());
  ProfileOptions first;
  ProfileOptions second;
  second.require_authentication = std::make_unique<bool>(false);
  manager->FailNextRegistration();
  bool error_received = false;
  base::test::TestFuture<BluetoothAdapterProfileBlueZ*> registered;
  adapter->UseProfile(
      uuid, fake_delegate_paired_.device_path_, first, &fake_delegate_paired_,
      registered.GetCallback(),
      base::BindLambdaForTesting([&](const std::string& error) {
        error_received = true;
        EXPECT_EQ(error, "Forced registration failure");
        EXPECT_TRUE(manager->error_callback_returned());
        adapter->UseProfile(
            uuid, fake_delegate_paired_.device_path_, second,
            &fake_delegate_paired_, registered.GetCallback(),
            base::BindLambdaForTesting([&](const std::string& retry_error) {
              ADD_FAILURE() << retry_error;
              registered.SetValue(nullptr);
            }));
      }));
  auto* profile = registered.Get();
  ASSERT_TRUE(profile);
  EXPECT_TRUE(error_received);
  EXPECT_TRUE(manager->GetProfileServiceProvider(uuid.canonical_value()));
  adapter->ReleaseProfile(fake_delegate_paired_.device_path_, profile);
  base::RunLoop cleanup;
  base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, cleanup.QuitClosure());
  cleanup.Run();
}

TEST_F(BluetoothAdapterProfileBlueZTest, RetryFromRegistrationError) {
  BluetoothUUID uuid(FakeBluetoothProfileManagerClient::kUnregisterableUuid);
  auto* adapter = static_cast<BluetoothAdapterBlueZ*>(adapter_.get());
  ProfileOptions first;
  ProfileOptions second;
  second.require_authentication = std::make_unique<bool>(false);
  base::test::TestFuture<std::string> retry_error;
  adapter->UseProfile(
      uuid, fake_delegate_paired_.device_path_, first, &fake_delegate_paired_,
      base::BindLambdaForTesting(
          [](BluetoothAdapterProfileBlueZ*) { ADD_FAILURE(); }),
      base::BindLambdaForTesting([&](const std::string& error) {
        EXPECT_EQ(error, "Can't register this UUID");
        adapter->UseProfile(
            uuid, fake_delegate_paired_.device_path_, second,
            &fake_delegate_paired_,
            base::BindLambdaForTesting(
                [](BluetoothAdapterProfileBlueZ*) { ADD_FAILURE(); }),
            retry_error.GetCallback<const std::string&>());
      }));
  EXPECT_EQ(retry_error.Get(), "Can't register this UUID");
}

TEST_F(BluetoothAdapterProfileBlueZTest, SimultaneousRegisterFail) {
  BluetoothUUID uuid(
      bluez::FakeBluetoothProfileManagerClient::kUnregisterableUuid);
  bluez::BluetoothProfileManagerClient::Options options;
  BluetoothAdapterBlueZ* adapter =
      static_cast<BluetoothAdapterBlueZ*>(adapter_.get());

  options.require_authentication = std::make_unique<bool>(false);

  success_callback_count_ = 0;
  error_callback_count_ = 0;

  adapter->UseProfile(
      uuid, fake_delegate_paired_.device_path_, options, &fake_delegate_paired_,
      base::BindOnce(
          &BluetoothAdapterProfileBlueZTest::ProfileUserSuccessCallback,
          base::Unretained(this)),
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::BasicErrorCallback,
                     base::Unretained(this)));

  adapter->UseProfile(
      uuid, fake_delegate_autopair_.device_path_, options,
      &fake_delegate_autopair_,
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::MatchedProfileCallback,
                     base::Unretained(this)),
      base::BindOnce(&BluetoothAdapterProfileBlueZTest::BasicErrorCallback,
                     base::Unretained(this)));

  base::RunLoop().RunUntilIdle();

  EXPECT_FALSE(profile_user_ptr_);
  EXPECT_EQ(0U, success_callback_count_);
  EXPECT_EQ(2U, error_callback_count_);
}

}  // namespace bluez
