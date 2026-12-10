// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>

#include "base/barrier_closure.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/shared_memory_mapping.h"
#include "base/run_loop.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/device/device_service.h"
#include "services/device/device_service_test_base.h"
#include "services/device/generic_sensor/fake_platform_sensor_and_provider.h"
#include "services/device/generic_sensor/platform_sensor.h"
#include "services/device/generic_sensor/platform_sensor_provider.h"
#include "services/device/generic_sensor/sensor_provider_impl.h"
#include "services/device/generic_sensor/virtual_platform_sensor.h"
#include "services/device/generic_sensor/virtual_platform_sensor_provider.h"
#include "services/device/public/cpp/device_features.h"
#include "services/device/public/cpp/generic_sensor/platform_sensor_configuration.h"
#include "services/device/public/cpp/generic_sensor/sensor_reading.h"
#include "services/device/public/cpp/generic_sensor/sensor_reading_shared_buffer_reader.h"
#include "services/device/public/cpp/generic_sensor/sensor_traits.h"

using ::testing::_;

namespace device {

using mojom::SensorType;

namespace {

// These values match what FakePlatformSensor reports and are somewhat
// arbitrary.
constexpr double kMinimumPlatformFrequency = 1.0;
constexpr double kMaximumPlatformFrequency = 50.0;

class TestSensorClient : public mojom::SensorClient {
 public:
  TestSensorClient(SensorType type) : type_(type) {}

  TestSensorClient(const TestSensorClient&) = delete;
  TestSensorClient& operator=(const TestSensorClient&) = delete;

  bool FetchSensorReading(SensorReading* out_reading) {
    if (base::FeatureList::IsEnabled(features::kSensorsOverMojo)) {
      *out_reading = reading_data_;
      return true;
    }
    return shared_buffer_reader_->GetReading(out_reading);
  }

  // Implements mojom::SensorClient:
  void SensorReadingChanged(const SensorReading& reading) override {
    if (base::FeatureList::IsEnabled(features::kSensorsOverMojo)) {
      reading_data_ = reading;
    } else if (!shared_buffer_reader_->GetReading(&reading_data_)) {
      ADD_FAILURE() << "Failed to get readings from shared buffer";
      return;
    }
    if (on_reading_changed_callback_) {
      switch (type_) {
        case SensorType::AMBIENT_LIGHT:
          std::move(on_reading_changed_callback_).Run(reading_data_.als.value);
          break;
        case SensorType::ACCELEROMETER:
          std::move(on_reading_changed_callback_).Run(reading_data_.accel.x);
          break;
        default:
          NOTREACHED() << "Unsupported sensor type in test " << type_;
      }
    }
  }
  void RaiseError() override {
    if (on_error_callback_) {
      std::move(on_error_callback_).Run();
    }
  }

  double WaitForReading() {
    base::test::TestFuture<double> future;
    SetOnReadingChangedCallback(future.GetCallback());
    return future.Get();
  }

  bool AddConfigurationSync(const PlatformSensorConfiguration& configuration) {
    base::test::TestFuture<bool> future;
    sensor()->AddConfiguration(configuration, future.GetCallback());
    return future.Get();
  }

  // Sensor mojo interfaces callbacks:
  void OnSensorCreated(base::OnceClosure quit_closure,
                       mojom::SensorCreationResult result,
                       mojom::SensorInitParamsPtr params) {
    ASSERT_TRUE(params);
    EXPECT_EQ(mojom::SensorCreationResult::SUCCESS, result);
    if (base::FeatureList::IsEnabled(features::kSensorsOverMojo)) {
      EXPECT_FALSE(params->shared_buffer);
    } else {
      ASSERT_TRUE(params->shared_buffer);
      EXPECT_TRUE(params->shared_buffer->memory.IsValid());
    }

    const double expected_maximum_frequency = std::min(
        kMaximumPlatformFrequency, GetSensorMaxAllowedFrequency(type_));
    EXPECT_DOUBLE_EQ(expected_maximum_frequency, params->maximum_frequency);
    EXPECT_DOUBLE_EQ(kMinimumPlatformFrequency, params->minimum_frequency);

    const double expected_default_frequency =
        std::clamp(params->default_configuration.frequency(),
                   kMinimumPlatformFrequency, expected_maximum_frequency);
    EXPECT_DOUBLE_EQ(expected_default_frequency,
                     params->default_configuration.frequency());

    if (!base::FeatureList::IsEnabled(features::kSensorsOverMojo)) {
      shared_buffer_reader_ = device::SensorReadingSharedBufferReader::Create(
          std::move(params->shared_buffer->memory),
          params->shared_buffer->buffer_offset);
      ASSERT_TRUE(shared_buffer_reader_);
    }

    sensor_.Bind(std::move(params->sensor));
    client_receiver_.Bind(std::move(params->client_receiver));
    std::move(quit_closure).Run();
  }

  // For SensorReadingChanged().
  void SetOnReadingChangedCallback(base::OnceCallback<void(double)> callback) {
    on_reading_changed_callback_ = std::move(callback);
  }

  // For RaiseError().
  void SetOnErrorCallback(base::OnceClosure callback) {
    on_error_callback_ = std::move(callback);
  }

  mojom::Sensor* sensor() { return sensor_.get(); }
  void ResetSensor() { sensor_.reset(); }
  void FlushForTesting() { client_receiver_.FlushForTesting(); }
  void FlushSensorForTesting() { sensor_.FlushForTesting(); }

 private:
  mojo::Remote<mojom::Sensor> sensor_;
  mojo::Receiver<mojom::SensorClient> client_receiver_{this};
  std::unique_ptr<device::SensorReadingSharedBufferReader>
      shared_buffer_reader_;
  SensorReading reading_data_;

  // |on_reading_changed_callback_| is called to verify the data is same as we
  // expected in SensorReadingChanged().
  base::OnceCallback<void(double)> on_reading_changed_callback_;

  base::OnceClosure on_error_callback_;

  SensorType type_;
};

}  //  namespace

class GenericSensorServiceTest : public base::test::WithFeatureOverride,
                                 public DeviceServiceTestBase {
 public:
  GenericSensorServiceTest()
      : base::test::WithFeatureOverride(features::kSensorsOverMojo) {}

  GenericSensorServiceTest(const GenericSensorServiceTest&) = delete;
  GenericSensorServiceTest& operator=(const GenericSensorServiceTest&) = delete;

  void SetUp() override {
    scoped_feature_list_.InitWithFeatures(
        {features::kGenericSensorExtraClasses}, {});
    DeviceServiceTestBase::SetUp();

    fake_platform_sensor_provider_ = new FakePlatformSensorProvider();
    sensor_provider_impl_ = new SensorProviderImpl(
        base::WrapUnique(fake_platform_sensor_provider_.get()));
    device_service_impl()->SetSensorProviderImplForTesting(
        base::WrapUnique(sensor_provider_impl_.get()));
    device_service()->BindSensorProvider(
        sensor_provider_.BindNewPipeAndPassReceiver());
  }

 protected:
  mojom::CreateVirtualSensorResult CreateVirtualSensorSync(
      SensorType type,
      mojom::ReportingMode reporting_mode = mojom::ReportingMode::ON_CHANGE) {
    auto metadata = mojom::VirtualSensorMetadata::New();
    metadata->maximum_frequency = kMaximumPlatformFrequency;
    metadata->minimum_frequency = kMinimumPlatformFrequency;

    // Make all sensor types have the same reporting mode by default for the
    // existing tests to work as expected here (i.e.
    // TestSensorClient::SensorReadingChanged() works reliably).
    metadata->reporting_mode = reporting_mode;

    base::test::TestFuture<mojom::CreateVirtualSensorResult> future;
    sensor_provider_->CreateVirtualSensor(type, std::move(metadata),
                                          future.GetCallback());
    return future.Get();
  }

  mojom::VirtualSensorInformationPtr GetVirtualSensorInformationSync(
      SensorType type) {
    base::test::TestFuture<mojom::GetVirtualSensorInformationResultPtr>
        info_future;
    sensor_provider_->GetVirtualSensorInformation(type,
                                                  info_future.GetCallback());
    EXPECT_EQ(info_future.Get()->which(),
              mojom::GetVirtualSensorInformationResult::Tag::kInfo);
    return std::move(info_future.Take()->get_info());
  }

  mojom::UpdateVirtualSensorResult UpdateVirtualSensorSync(
      SensorType type,
      double single_value,
      double timestamp = 0.0) {
    // SensorReading is a union, so we can always use reading.als here
    // regardless of |type|.
    SensorReading reading;
    switch (type) {
      case SensorType::AMBIENT_LIGHT:
        reading.als.value = single_value;
        reading.als.timestamp = timestamp;
        break;
      case SensorType::ACCELEROMETER:
        reading.accel.x = single_value;
        reading.accel.timestamp = timestamp;
        break;
      default:
        NOTREACHED() << "Unsupported sensor type in test " << type;
    }

    base::test::TestFuture<mojom::UpdateVirtualSensorResult> future;
    sensor_provider_->UpdateVirtualSensor(type, reading, future.GetCallback());
    return future.Get();
  }

  void AddReadingWithFrequency(SensorType type) {
    const auto sensor_info = GetVirtualSensorInformationSync(type);
    ASSERT_TRUE(sensor_info);
    EXPECT_EQ(UpdateVirtualSensorSync(type, sensor_info->sampling_frequency),
              mojom::UpdateVirtualSensorResult::kSuccess);
  }

  void GetSensorSync(SensorType type, TestSensorClient* client) {
    base::test::TestFuture<void> future;
    sensor_provider_->GetSensor(
        type, mojo::NullReceiver(), /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client), future.GetCallback()));
    EXPECT_TRUE(future.Wait());
  }

  mojo::Remote<mojom::SensorProvider> sensor_provider_;
  base::test::ScopedFeatureList scoped_feature_list_;

  raw_ptr<FakePlatformSensorProvider>
      fake_platform_sensor_provider_;  // Owned by |sensor_provider_impl_|.
  raw_ptr<SensorProviderImpl>
      sensor_provider_impl_;  // Owned by the DeviceService instance.
};

// Requests the SensorProvider to create a sensor.
TEST_P(GenericSensorServiceTest, GetSensorTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  base::RunLoop run_loop;
  sensor_provider_->GetSensor(
      SensorType::ACCELEROMETER, mojo::NullReceiver(),
      /*initially_suspended=*/false,
      base::BindOnce(&TestSensorClient::OnSensorCreated,
                     base::Unretained(client.get()), run_loop.QuitClosure()));
  run_loop.Run();
}

// Tests GetDefaultConfiguration.
TEST_P(GenericSensorServiceTest, GetDefaultConfigurationTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client.get()), run_loop.QuitClosure()));
    run_loop.Run();
  }

  // TODO(crbug.com/40274069): this test is not very meaningful. It could be
  // better to check if the default configuration is always clamped between the
  // minimum and maximum allowed frequencies (it currently is not), for example.
  base::test::TestFuture<const PlatformSensorConfiguration&> future;
  client->sensor()->GetDefaultConfiguration(future.GetCallback());
  EXPECT_DOUBLE_EQ(GetSensorDefaultFrequency(SensorType::ACCELEROMETER),
                   future.Get().frequency());
}

// Tests adding a valid configuration. Client should be notified by
// SensorClient::SensorReadingChanged().
TEST_P(GenericSensorServiceTest, ValidAddConfigurationTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::AMBIENT_LIGHT),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client = std::make_unique<TestSensorClient>(SensorType::AMBIENT_LIGHT);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::AMBIENT_LIGHT, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client.get()), run_loop.QuitClosure()));
    run_loop.Run();
  }

  EXPECT_TRUE(client->AddConfigurationSync(PlatformSensorConfiguration(50.0)));
  AddReadingWithFrequency(SensorType::AMBIENT_LIGHT);
  EXPECT_DOUBLE_EQ(client->WaitForReading(), 50.0);
}

// Tests adding an invalid configuation, the max allowed frequency is 50.0 in
// the mocked SensorImpl, while we add one with 60.0.
TEST_P(GenericSensorServiceTest, InvalidAddConfigurationTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::LINEAR_ACCELERATION),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client =
      std::make_unique<TestSensorClient>(SensorType::LINEAR_ACCELERATION);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::LINEAR_ACCELERATION, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client.get()), run_loop.QuitClosure()));
    run_loop.Run();
  }

  // Invalid configuration that exceeds the max allowed frequency.
  EXPECT_FALSE(client->AddConfigurationSync(PlatformSensorConfiguration(60.0)));
}

// Tests adding more than one clients. Sensor should send notification to all
// its clients.
TEST_P(GenericSensorServiceTest, MultipleClientsTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client_1 = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  auto client_2 = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  {
    base::RunLoop run_loop;
    auto barrier_closure = base::BarrierClosure(2, run_loop.QuitClosure());
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client_1.get()), barrier_closure));
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client_2.get()), barrier_closure));
    run_loop.Run();
  }

  EXPECT_TRUE(
      client_1->AddConfigurationSync(PlatformSensorConfiguration(48.0)));

  if (IsParamFeatureEnabled()) {
    // client_2 has no active configuration, so it must not receive readings
    // triggered by client_1.
    client_2->SetOnReadingChangedCallback(base::BindOnce([](double) {
      ADD_FAILURE() << "Unexpected reading on unconfigured client.";
    }));
    AddReadingWithFrequency(SensorType::ACCELEROMETER);
    EXPECT_DOUBLE_EQ(client_1->WaitForReading(), 48.0);
    client_2->FlushForTesting();

    // Once client_2 adds an active configuration, it receives the cached
    // reading. Register the callback before AddConfigurationSync() because
    // Sensor and SensorClient use separate Mojo pipes.
    base::test::TestFuture<double> client_2_reading;
    client_2->SetOnReadingChangedCallback(client_2_reading.GetCallback());
    EXPECT_TRUE(
        client_2->AddConfigurationSync(PlatformSensorConfiguration(48.0)));
    EXPECT_DOUBLE_EQ(client_2_reading.Get(), 48.0);
  } else {
    // Expect the SensorReadingChanged() will be called for both clients.
    AddReadingWithFrequency(SensorType::ACCELEROMETER);
    EXPECT_DOUBLE_EQ(client_1->WaitForReading(), 48.0);
    EXPECT_DOUBLE_EQ(client_2->WaitForReading(), 48.0);
  }
}

// Tests adding more than one clients. If mojo connection is broken on one
// client, other clients should not be affected.
TEST_P(GenericSensorServiceTest, ClientMojoConnectionBrokenTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client_1 = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  auto client_2 = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  {
    base::RunLoop run_loop;
    auto barrier_closure = base::BarrierClosure(2, run_loop.QuitClosure());
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client_1.get()), barrier_closure));
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client_2.get()), barrier_closure));
    run_loop.Run();
  }

  // Breaks mojo connection of client_1.
  client_1->ResetSensor();

  // Expect the SensorReadingChanged() will be called on client_2.
  EXPECT_TRUE(
      client_2->AddConfigurationSync(PlatformSensorConfiguration(48.0)));
  AddReadingWithFrequency(SensorType::ACCELEROMETER);
  EXPECT_DOUBLE_EQ(client_2->WaitForReading(), 48.0);
}

// Test add and remove configuration operations.
TEST_P(GenericSensorServiceTest, AddAndRemoveConfigurationTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client.get()), run_loop.QuitClosure()));
    run_loop.Run();
  }

  // Expect the SensorReadingChanged() will be called. The frequency value
  // should be 10.0.
  EXPECT_TRUE(client->AddConfigurationSync(PlatformSensorConfiguration(10.0)));
  AddReadingWithFrequency(SensorType::ACCELEROMETER);
  EXPECT_DOUBLE_EQ(client->WaitForReading(), 10.0);

  // Expect the SensorReadingChanged() will be called. The frequency value
  // should be 40.0.
  PlatformSensorConfiguration configuration_40(40.0);
  EXPECT_TRUE(client->AddConfigurationSync(PlatformSensorConfiguration(40.0)));
  AddReadingWithFrequency(SensorType::ACCELEROMETER);
  EXPECT_DOUBLE_EQ(client->WaitForReading(), 40.0);

  // After |configuration_40| is removed, expect the SensorReadingChanged() will
  // be called. The frequency value should be 10.0.
  client->sensor()->RemoveConfiguration(configuration_40);
  AddReadingWithFrequency(SensorType::ACCELEROMETER);
  EXPECT_DOUBLE_EQ(client->WaitForReading(), 10.0);
}

// Test suspend. After suspending, the client won't be notified by
// SensorReadingChanged() after calling AddConfiguration.
// Call the AddConfiguration() twice, if the SensorReadingChanged() was
// called, it should happen before the callback triggerred by the second
// AddConfiguration(). In this way we make sure it won't be missed by the
// early quit of main thread (when there is an unexpected notification by
// SensorReadingChanged()).
TEST_P(GenericSensorServiceTest, SuspendTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::AMBIENT_LIGHT),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client = std::make_unique<TestSensorClient>(SensorType::AMBIENT_LIGHT);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::AMBIENT_LIGHT, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client.get()), run_loop.QuitClosure()));
    run_loop.Run();
  }

  client->sensor()->Suspend();

  // Expect the SensorReadingChanged() won't be called. Pass a bad value(123.0)
  // to |check_value_| to guarantee SensorReadingChanged() really doesn't be
  // called. Otherwise the CheckValue() will complain on the bad value.
  client->SetOnReadingChangedCallback(
      base::BindOnce([](double) { ADD_FAILURE() << "Unexpected reading."; }));

  EXPECT_TRUE(client->AddConfigurationSync(PlatformSensorConfiguration(30.0)));
  EXPECT_TRUE(client->AddConfigurationSync(PlatformSensorConfiguration(31.0)));

  const auto sensor_info =
      GetVirtualSensorInformationSync(SensorType::AMBIENT_LIGHT);
  ASSERT_TRUE(sensor_info);
  EXPECT_DOUBLE_EQ(sensor_info->sampling_frequency, 0.0);
}

// Tests that error notifications are delivered even if a sensor is suspended.
TEST_P(GenericSensorServiceTest, ErrorWhileSuspendedTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::AMBIENT_LIGHT),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client = std::make_unique<TestSensorClient>(SensorType::AMBIENT_LIGHT);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::AMBIENT_LIGHT, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client.get()), run_loop.QuitClosure()));
    run_loop.Run();
  }

  client->sensor()->Suspend();

  // Expect that SensorReadingChanged() will not be called.
  client->SetOnReadingChangedCallback(
      base::BindOnce([](double) { ADD_FAILURE() << "Unexpected reading."; }));
  EXPECT_TRUE(client->AddConfigurationSync(PlatformSensorConfiguration(30.0)));

  // Expect that RaiseError() will be called.
  base::test::TestFuture<void> error_future;
  client->SetOnErrorCallback(error_future.GetCallback());

  base::test::TestFuture<void> future;
  sensor_provider_->RemoveVirtualSensor(SensorType::AMBIENT_LIGHT,
                                        future.GetCallback());
  EXPECT_TRUE(error_future.Wait());
}

// Test suspend and resume. After resuming, client can add configuration and
// be notified by SensorReadingChanged() as usual.
TEST_P(GenericSensorServiceTest, SuspendThenResumeTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client.get()), run_loop.QuitClosure()));
    run_loop.Run();
  }

  // Expect the SensorReadingChanged() will be called. The frequency should
  // be 10.0 after AddConfiguration.
  EXPECT_TRUE(client->AddConfigurationSync(PlatformSensorConfiguration(10.0)));
  AddReadingWithFrequency(SensorType::ACCELEROMETER);
  EXPECT_DOUBLE_EQ(client->WaitForReading(), 10.0);

  client->sensor()->Suspend();
  {
    const auto sensor_info =
        GetVirtualSensorInformationSync(SensorType::ACCELEROMETER);
    ASSERT_TRUE(sensor_info);
    EXPECT_DOUBLE_EQ(sensor_info->sampling_frequency, 0.0);
  }
  client->sensor()->Resume();
  {
    const auto sensor_info =
        GetVirtualSensorInformationSync(SensorType::ACCELEROMETER);
    ASSERT_TRUE(sensor_info);
    EXPECT_DOUBLE_EQ(sensor_info->sampling_frequency, 10.0);
  }

  // Expect the SensorReadingChanged() will be called. The frequency should
  // be 50.0 after new configuration is added.
  EXPECT_TRUE(client->AddConfigurationSync(PlatformSensorConfiguration(50.0)));
  AddReadingWithFrequency(SensorType::ACCELEROMETER);
  EXPECT_DOUBLE_EQ(client->WaitForReading(), 50.0);
}

// Test suspend when there are more than one client. The suspended client won't
// receive SensorReadingChanged() notification.
TEST_P(GenericSensorServiceTest, MultipleClientsSuspendAndResumeTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client_1 = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  auto client_2 = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  {
    base::RunLoop run_loop;
    auto barrier_closure = base::BarrierClosure(2, run_loop.QuitClosure());
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client_1.get()), barrier_closure));
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client_2.get()), barrier_closure));
    run_loop.Run();
  }

  client_1->sensor()->Suspend();

  // Expect the sensor_2 will receive SensorReadingChanged() notification while
  // sensor_1 won't.
  EXPECT_TRUE(
      client_2->AddConfigurationSync(PlatformSensorConfiguration(46.0)));
  AddReadingWithFrequency(SensorType::ACCELEROMETER);
  EXPECT_DOUBLE_EQ(client_2->WaitForReading(), 46.0);
}

TEST_P(GenericSensorServiceTest, MojoReceiverDisconnectionTest) {
  EXPECT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 0U);
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);
  EXPECT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 1U);

  auto client = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client.get()), run_loop.QuitClosure()));
    run_loop.Run();
  }

  EXPECT_TRUE(client->AddConfigurationSync(PlatformSensorConfiguration(50.0)));
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::ACCELEROMETER, 42.0),
            mojom::UpdateVirtualSensorResult::kSuccess);
  if (IsParamFeatureEnabled()) {
    EXPECT_DOUBLE_EQ(client->WaitForReading(), 42.0);
  }

  // Break the Mojo connection to SensorProviderImpl. The corresponding
  // VirtualPlatformSensorProvider still has a connected accelerometer, so it
  // is not deleted.
  sensor_provider_.reset();
  task_environment_.RunUntilIdle();
  EXPECT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 1U);
  {
    SensorReading reading;
    client->FetchSensorReading(&reading);
    EXPECT_DOUBLE_EQ(reading.als.value, 42.0);
  }

  // Now simulate a new connection to SensorProviderImpl (a new page, for
  // example).
  device_service()->BindSensorProvider(
      sensor_provider_.BindNewPipeAndPassReceiver());

  // Repeat the whole setup process.
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);
  EXPECT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 2U);

  auto new_client =
      std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(new_client.get()),
                       run_loop.QuitClosure()));
    run_loop.Run();
  }

  EXPECT_TRUE(
      new_client->AddConfigurationSync(PlatformSensorConfiguration(1.0)));
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::ACCELEROMETER, 2.0),
            mojom::UpdateVirtualSensorResult::kSuccess);
  if (IsParamFeatureEnabled()) {
    EXPECT_DOUBLE_EQ(new_client->WaitForReading(), 2.0);
  }

  // Check that the existing VirtualPlatformSensorProvider and
  // VirtualPlatformSensor instances do not interfere with one another.
  // |client| and |new_client| are connected to different
  // VirtualPlatformSensorProviders.
  {
    SensorReading reading;
    client->FetchSensorReading(&reading);
    EXPECT_DOUBLE_EQ(reading.als.value, 42.0);
    new_client->FetchSensorReading(&reading);
    EXPECT_DOUBLE_EQ(reading.als.value, 2.0);
  }

  // Now disconnect from the new pressure sensor and the new
  // VirtualPlatformSensorProvider. This one should be deleted.
  new_client->ResetSensor();
  sensor_provider_.reset();
  task_environment_.RunUntilIdle();
  EXPECT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 1U);

  if (!IsParamFeatureEnabled()) {
    // The newer Mojo connection to SensorProviderImpl was broken and the
    // corresponding VirtualPlatformSensorProvider has been deleted. All
    // readings in shared memory have been zeroed.
    SensorReading reading;
    client->FetchSensorReading(&reading);
    EXPECT_DOUBLE_EQ(reading.als.value, 42.0);
    new_client->FetchSensorReading(&reading);
    EXPECT_DOUBLE_EQ(reading.als.value, 0.0);
  }
}

TEST_P(GenericSensorServiceTest,
       DifferentVirtualAndNonVirtualPlatformSensorsTest) {
  EXPECT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 0U);
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);
  EXPECT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 1U);

  // Create a non-virtual sensor, make sure creation works as expected.
  auto client = std::make_unique<TestSensorClient>(SensorType::AMBIENT_LIGHT);
  EXPECT_CALL(*fake_platform_sensor_provider_, CreateSensorInternal).Times(1);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::AMBIENT_LIGHT, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client.get()), run_loop.QuitClosure()));
    run_loop.Run();
  }

  ASSERT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 1U);
  // This only works and makes sense because of the assertion above.
  auto* provider =
      sensor_provider_impl_->GetLastVirtualSensorProviderForTesting();
  ASSERT_TRUE(provider);
  EXPECT_TRUE(provider->IsOverridingSensor(SensorType::ACCELEROMETER));
  EXPECT_FALSE(provider->IsOverridingSensor(SensorType::AMBIENT_LIGHT));
}

TEST_P(GenericSensorServiceTest, SameVirtualAndNonVirtualPlatformSensorsTest) {
  EXPECT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 0U);
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);
  EXPECT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 1U);

  // Create a sensor. Its type is the one we created a virtual sensor for
  // above, so the non-virtual code path (i.e. the FakePlatformSensorProvider
  // in this case) should not be called.
  auto client = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  EXPECT_CALL(*fake_platform_sensor_provider_, CreateSensorInternal).Times(0);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client.get()), run_loop.QuitClosure()));
    run_loop.Run();
  }

  ASSERT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 1U);
  // This only works and makes sense because of the assertion above.
  auto* provider =
      sensor_provider_impl_->GetLastVirtualSensorProviderForTesting();
  ASSERT_TRUE(provider);
  EXPECT_TRUE(provider->IsOverridingSensor(SensorType::ACCELEROMETER));
}

TEST_P(GenericSensorServiceTest,
       QuaternionSensorsOverrideEulerAngleSensorsTest) {
  EXPECT_EQ(
      CreateVirtualSensorSync(SensorType::RELATIVE_ORIENTATION_QUATERNION),
      mojom::CreateVirtualSensorResult::kSuccess);

  ASSERT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 1U);
  // This only works and makes sense because of the assertion above.
  auto* provider =
      sensor_provider_impl_->GetLastVirtualSensorProviderForTesting();
  ASSERT_TRUE(provider);
  EXPECT_FALSE(provider->IsOverridingSensor(
      SensorType::ABSOLUTE_ORIENTATION_EULER_ANGLES));
  EXPECT_FALSE(provider->IsOverridingSensor(
      SensorType::ABSOLUTE_ORIENTATION_QUATERNION));
  EXPECT_TRUE(provider->IsOverridingSensor(
      SensorType::RELATIVE_ORIENTATION_EULER_ANGLES));
  EXPECT_TRUE(provider->IsOverridingSensor(
      SensorType::RELATIVE_ORIENTATION_QUATERNION));

  EXPECT_EQ(
      CreateVirtualSensorSync(SensorType::ABSOLUTE_ORIENTATION_QUATERNION),
      mojom::CreateVirtualSensorResult::kSuccess);
  EXPECT_TRUE(provider->IsOverridingSensor(
      SensorType::ABSOLUTE_ORIENTATION_EULER_ANGLES));
  EXPECT_TRUE(provider->IsOverridingSensor(
      SensorType::ABSOLUTE_ORIENTATION_QUATERNION));
}

TEST_P(GenericSensorServiceTest, VirtualEulerAngleSensorCreationTest) {
  EXPECT_EQ(
      CreateVirtualSensorSync(SensorType::RELATIVE_ORIENTATION_QUATERNION),
      mojom::CreateVirtualSensorResult::kSuccess);
  EXPECT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 1U);

  // Create a sensor. Its type is the one we created a virtual sensor for
  // above, so the non-virtual code path (i.e. the FakePlatformSensorProvider
  // in this case) should not be called.
  auto client = std::make_unique<TestSensorClient>(
      SensorType::RELATIVE_ORIENTATION_EULER_ANGLES);
  EXPECT_CALL(*fake_platform_sensor_provider_, CreateSensorInternal).Times(0);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::RELATIVE_ORIENTATION_EULER_ANGLES, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client.get()), run_loop.QuitClosure()));
    run_loop.Run();
  }

  ASSERT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 1U);
  // This only works and makes sense because of the assertion above.
  auto* provider =
      sensor_provider_impl_->GetLastVirtualSensorProviderForTesting();
  ASSERT_TRUE(provider);
  EXPECT_TRUE(provider->IsOverridingSensor(
      SensorType::RELATIVE_ORIENTATION_EULER_ANGLES));
}

TEST_P(GenericSensorServiceTest, VirtualPlatformOverridesNonVirtualTest) {
  // Create a non-virtual sensor first.
  EXPECT_CALL(*fake_platform_sensor_provider_, CreateSensorInternal).Times(1);
  auto client1 = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client1.get()),
                       run_loop.QuitClosure()));
    run_loop.Run();
  }

  // Now start overriding sensors of this type.
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);
  EXPECT_EQ(sensor_provider_impl_->GetVirtualProviderCountForTesting(), 1U);
  auto client2 = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  {
    base::RunLoop run_loop;
    sensor_provider_->GetSensor(
        SensorType::ACCELEROMETER, mojo::NullReceiver(),
        /*initially_suspended=*/false,
        base::BindOnce(&TestSensorClient::OnSensorCreated,
                       base::Unretained(client2.get()),
                       run_loop.QuitClosure()));
    run_loop.Run();
  }

  // Existing non-virtual sensors must continue to work.
  EXPECT_TRUE(client1->AddConfigurationSync(PlatformSensorConfiguration(46.0)));
  EXPECT_DOUBLE_EQ(client1->WaitForReading(), 46.0);

  EXPECT_TRUE(client2->AddConfigurationSync(PlatformSensorConfiguration(23.0)));

  // Updating virtual sensor does not change the non-virtual one.
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::ACCELEROMETER, 1.0),
            mojom::UpdateVirtualSensorResult::kSuccess);
  EXPECT_DOUBLE_EQ(client2->WaitForReading(), 1.0);
  SensorReading reading;
  client1->FetchSensorReading(&reading);
  EXPECT_DOUBLE_EQ(reading.als.value, 46.0);
  client2->FetchSensorReading(&reading);
  EXPECT_DOUBLE_EQ(reading.als.value, 1.0);
}

TEST_P(GenericSensorServiceTest, DoubleVirtualPlatformSensorCreationTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSensorTypeAlreadyOverridden);
}

TEST_P(GenericSensorServiceTest, GetNonOverriddenSensorTest) {
  base::test::TestFuture<mojom::GetVirtualSensorInformationResultPtr> future;
  sensor_provider_->GetVirtualSensorInformation(SensorType::ACCELEROMETER,
                                                future.GetCallback());
  EXPECT_EQ(future.Get()->which(),
            mojom::GetVirtualSensorInformationResult::Tag::kError);
  EXPECT_EQ(future.Get()->get_error(),
            mojom::GetVirtualSensorInformationError::kSensorTypeNotOverridden);
}

TEST_P(GenericSensorServiceTest, UpdateNonOverriddenSensorTest) {
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::ACCELEROMETER, 42.0),
            mojom::UpdateVirtualSensorResult::kSensorTypeNotOverridden);
}

TEST_P(GenericSensorServiceTest,
       VirtualSensorImmuneToControllerSuspensionTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER),
            mojom::CreateVirtualSensorResult::kSuccess);

  mojo::Remote<mojom::SensorClientController> controller;
  auto client = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  base::test::TestFuture<mojom::SensorCreationResult,
                         mojom::SensorInitParamsPtr>
      future;
  sensor_provider_->GetSensor(
      SensorType::ACCELEROMETER, controller.BindNewPipeAndPassReceiver(),
      /*initially_suspended=*/false, future.GetCallback());
  auto [result, params] = future.Take();
  EXPECT_EQ(mojom::SensorCreationResult::SUCCESS, result);
  client->OnSensorCreated(base::DoNothing(), result, std::move(params));

  EXPECT_TRUE(client->AddConfigurationSync(PlatformSensorConfiguration(20.0)));

  // Suspend via controller (simulating FrameSensorProviderProxy suspending on
  // tab visibility loss).
  controller->Suspend();

  // Virtual sensors are immune to controller suspension, so updates are still
  // processed and received by the client.
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::ACCELEROMETER, 15.0),
            mojom::UpdateVirtualSensorResult::kSuccess);
  EXPECT_DOUBLE_EQ(client->WaitForReading(), 15.0);

  // But client-side suspension (simulating Blink page visibility suspension)
  // must still take effect and reset the shared buffer.
  client->sensor()->Suspend();

  base::test::TestFuture<void> flush_future;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_future.GetCallback());
  EXPECT_TRUE(flush_future.Wait());
  if (!IsParamFeatureEnabled()) {
    SensorReading reading;
    client->FetchSensorReading(&reading);
    EXPECT_DOUBLE_EQ(reading.accel.x, 0.0);
  } else {
    const auto sensor_info =
        GetVirtualSensorInformationSync(SensorType::ACCELEROMETER);
    ASSERT_TRUE(sensor_info);
    EXPECT_DOUBLE_EQ(sensor_info->sampling_frequency, 0.0);
  }

  // Resuming client-side restarts the virtual sensor (re-emitting its current
  // reading) and allows updates again.
  client->sensor()->Resume();
  EXPECT_DOUBLE_EQ(client->WaitForReading(), 15.0);
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::ACCELEROMETER, 30.0),
            mojom::UpdateVirtualSensorResult::kSuccess);
  EXPECT_DOUBLE_EQ(client->WaitForReading(), 30.0);
}

TEST_P(GenericSensorServiceTest,
       NonVirtualSensorSuspendsOnControllerSuspendTest) {
  EXPECT_CALL(*fake_platform_sensor_provider_, CreateSensorInternal).Times(1);
  mojo::Remote<mojom::SensorClientController> controller;
  auto client = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  base::test::TestFuture<mojom::SensorCreationResult,
                         mojom::SensorInitParamsPtr>
      future;
  sensor_provider_->GetSensor(
      SensorType::ACCELEROMETER, controller.BindNewPipeAndPassReceiver(),
      /*initially_suspended=*/false, future.GetCallback());
  auto [result, params] = future.Take();
  EXPECT_EQ(mojom::SensorCreationResult::SUCCESS, result);
  client->OnSensorCreated(base::DoNothing(), result, std::move(params));

  EXPECT_TRUE(client->AddConfigurationSync(PlatformSensorConfiguration(46.0)));
  EXPECT_DOUBLE_EQ(client->WaitForReading(), 46.0);

  // Suspend via controller.
  controller->Suspend();

  // For a non-virtual sensor, controller suspension stops the sensor and
  // resets the shared buffer.
  base::test::TestFuture<void> flush_future;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, flush_future.GetCallback());
  EXPECT_TRUE(flush_future.Wait());

  if (!IsParamFeatureEnabled()) {
    SensorReading reading;
    client->FetchSensorReading(&reading);
    EXPECT_DOUBLE_EQ(reading.accel.x, 0.0);
  }

  // Resume via controller and verify that a new reading is received.
  controller->Resume();
  EXPECT_DOUBLE_EQ(client->WaitForReading(), 46.0);
}

// Tests per-client rate regulation, the 10% jitter margin, and dropping of
// non-monotonic timestamps for CONTINUOUS sensors when kSensorsOverMojo is
// enabled.
TEST_P(GenericSensorServiceTest,
       ContinuousSensorRateLimitingAndJitterMarginTest) {
  if (!IsParamFeatureEnabled()) {
    return;
  }

  // Use a non-virtual FakePlatformSensor to verify hardware rate-limit
  // enforcement (virtual sensors intentionally relax resume throttling).
  scoped_refptr<testing::NiceMock<FakePlatformSensor>> fake_sensor;
  EXPECT_CALL(*fake_platform_sensor_provider_,
              CreateSensorInternal(SensorType::ACCELEROMETER, _))
      .WillOnce([&](mojom::SensorType type,
                    PlatformSensorProvider::CreateSensorCallback callback) {
        fake_sensor =
            base::MakeRefCounted<testing::NiceMock<FakePlatformSensor>>(
                type,
                fake_platform_sensor_provider_->GetSensorReadingBuffer(type),
                fake_platform_sensor_provider_->AsWeakPtr());
        fake_sensor->set_reporting_mode(mojom::ReportingMode::CONTINUOUS);
        ON_CALL(*fake_sensor, StartSensor(_))
            .WillByDefault(testing::Return(true));
        std::move(callback).Run(fake_sensor);
      });

  auto add_reading = [&](double value, double timestamp) {
    SensorReading reading;
    reading.accel.x = value;
    reading.accel.timestamp = timestamp;
    fake_sensor->AddNewReading(reading);
  };

  auto client_fast =
      std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  auto client_slow =
      std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  GetSensorSync(SensorType::ACCELEROMETER, client_fast.get());
  GetSensorSync(SensorType::ACCELEROMETER, client_slow.get());
  ASSERT_TRUE(fake_sensor);

  // client_fast requests 50 Hz (nominal 20ms, 10% margin = 18ms).
  // client_slow requests 10 Hz (nominal 100ms, 10% margin = 90ms).
  EXPECT_TRUE(
      client_fast->AddConfigurationSync(PlatformSensorConfiguration(50.0)));
  EXPECT_TRUE(
      client_slow->AddConfigurationSync(PlatformSensorConfiguration(10.0)));

  // First reading at t = 1.0s: delivered to both clients.
  add_reading(10.0, 1.0);
  EXPECT_DOUBLE_EQ(client_fast->WaitForReading(), 10.0);
  EXPECT_DOUBLE_EQ(client_slow->WaitForReading(), 10.0);

  // Reading at t = 1.05s (50ms delta): delivered to client_fast (>= 18ms),
  // throttled for client_slow (< 90ms).
  client_slow->SetOnReadingChangedCallback(base::BindOnce(
      [](double) { ADD_FAILURE() << "Unexpected reading on slow client."; }));
  add_reading(20.0, 1.05);
  EXPECT_DOUBLE_EQ(client_fast->WaitForReading(), 20.0);
  client_slow->FlushForTesting();

  // Reading at t = 1.095s (95ms delta from 1.0s for client_slow, within the
  // 10% jitter margin >= 90ms; 45ms delta from 1.05s for client_fast):
  // delivered to both clients.
  add_reading(30.0, 1.095);
  EXPECT_DOUBLE_EQ(client_fast->WaitForReading(), 30.0);
  EXPECT_DOUBLE_EQ(client_slow->WaitForReading(), 30.0);

  // Non-monotonic reading at t = 1.08s (< 1.095s): dropped for both clients.
  client_fast->SetOnReadingChangedCallback(base::BindOnce(
      [](double) { ADD_FAILURE() << "Unexpected non-monotonic reading."; }));
  client_slow->SetOnReadingChangedCallback(base::BindOnce(
      [](double) { ADD_FAILURE() << "Unexpected non-monotonic reading."; }));
  add_reading(40.0, 1.08);
  client_fast->FlushForTesting();
  client_slow->FlushForTesting();

  // Suspending and resuming client_slow must not reset its rate limit.
  client_slow->sensor()->Suspend();
  client_slow->sensor()->Resume();
  client_slow->FlushSensorForTesting();
  client_slow->SetOnReadingChangedCallback(base::BindOnce([](double) {
    ADD_FAILURE() << "Suspend/Resume must not bypass rate limit.";
  }));
  // Reading at t = 1.12s (25ms delta from 1.095s): delivered to client_fast,
  // throttled for client_slow (< 90ms).
  add_reading(50.0, 1.12);
  EXPECT_DOUBLE_EQ(client_fast->WaitForReading(), 50.0);
  client_slow->FlushForTesting();

  // Removing and re-adding a configuration must not reset the rate limit.
  client_slow->sensor()->RemoveConfiguration(PlatformSensorConfiguration(10.0));
  EXPECT_TRUE(
      client_slow->AddConfigurationSync(PlatformSensorConfiguration(10.0)));
  client_slow->SetOnReadingChangedCallback(base::BindOnce([](double) {
    ADD_FAILURE() << "Remove/AddConfiguration must not bypass rate limit.";
  }));
  // Reading at t = 1.15s (55ms delta from 1.095s): still throttled (< 90ms).
  add_reading(60.0, 1.15);
  EXPECT_DOUBLE_EQ(client_fast->WaitForReading(), 60.0);
  client_slow->FlushForTesting();

  // Reading at t = 1.20s (105ms delta from 1.095s >= 90ms): delivered to both.
  add_reading(70.0, 1.20);
  EXPECT_DOUBLE_EQ(client_fast->WaitForReading(), 70.0);
  EXPECT_DOUBLE_EQ(client_slow->WaitForReading(), 70.0);
}

// Tests that sensors immediately send the latest cached reading to a newly
// added or resumed client when kSensorsOverMojo is enabled.
TEST_P(GenericSensorServiceTest, InitialReadingOnAddConfigAndResumeTest) {
  if (!IsParamFeatureEnabled()) {
    return;
  }

  // 1. ON_CHANGE sensor (AMBIENT_LIGHT).
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::AMBIENT_LIGHT,
                                    mojom::ReportingMode::ON_CHANGE),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client1 = std::make_unique<TestSensorClient>(SensorType::AMBIENT_LIGHT);
  GetSensorSync(SensorType::AMBIENT_LIGHT, client1.get());
  EXPECT_TRUE(client1->AddConfigurationSync(PlatformSensorConfiguration(10.0)));
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::AMBIENT_LIGHT, 100.0, 1.0),
            mojom::UpdateVirtualSensorResult::kSuccess);
  EXPECT_DOUBLE_EQ(client1->WaitForReading(), 100.0);

  // A second client joining an active ON_CHANGE sensor receives the cached
  // rounded reading immediately upon AddConfiguration(). Register the callback
  // before AddConfigurationSync() because Sensor and SensorClient use separate
  // Mojo pipes.
  auto client2 = std::make_unique<TestSensorClient>(SensorType::AMBIENT_LIGHT);
  GetSensorSync(SensorType::AMBIENT_LIGHT, client2.get());
  base::test::TestFuture<double> client2_initial_reading;
  client2->SetOnReadingChangedCallback(client2_initial_reading.GetCallback());
  EXPECT_TRUE(client2->AddConfigurationSync(PlatformSensorConfiguration(10.0)));
  EXPECT_DOUBLE_EQ(client2_initial_reading.Get(), 100.0);

  // Suspending client2 while a new reading arrives, then resuming client2,
  // immediately delivers the latest reading upon Resume().
  client2->sensor()->Suspend();
  client2->FlushSensorForTesting();
  client2->FlushForTesting();
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::AMBIENT_LIGHT, 200.0, 2.0),
            mojom::UpdateVirtualSensorResult::kSuccess);
  EXPECT_DOUBLE_EQ(client1->WaitForReading(), 200.0);

  base::test::TestFuture<double> client2_resumed_reading;
  client2->SetOnReadingChangedCallback(client2_resumed_reading.GetCallback());
  client2->sensor()->Resume();
  EXPECT_DOUBLE_EQ(client2_resumed_reading.Get(), 200.0);

  // Suspending and resuming client2 while the sensor is stationary still
  // re-transmits the cached reading so clients that cleared local state on
  // suspend receive the current value upon Resume().
  client2->sensor()->Suspend();
  client2->FlushSensorForTesting();
  client2->FlushForTesting();

  base::test::TestFuture<double> client2_unchanged_resumed_reading;
  client2->SetOnReadingChangedCallback(
      client2_unchanged_resumed_reading.GetCallback());
  client2->sensor()->Resume();
  EXPECT_DOUBLE_EQ(client2_unchanged_resumed_reading.Get(), 200.0);

  // 2. CONTINUOUS sensor (ACCELEROMETER) also delivers the latest cached
  // reading to a newly added client.
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER,
                                    mojom::ReportingMode::CONTINUOUS),
            mojom::CreateVirtualSensorResult::kSuccess);
  auto accel_client1 =
      std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  GetSensorSync(SensorType::ACCELEROMETER, accel_client1.get());
  EXPECT_TRUE(
      accel_client1->AddConfigurationSync(PlatformSensorConfiguration(10.0)));
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::ACCELEROMETER, 15.0, 1.0),
            mojom::UpdateVirtualSensorResult::kSuccess);
  EXPECT_DOUBLE_EQ(accel_client1->WaitForReading(), 15.0);

  auto accel_client2 =
      std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  GetSensorSync(SensorType::ACCELEROMETER, accel_client2.get());
  base::test::TestFuture<double> accel_client2_initial_reading;
  accel_client2->SetOnReadingChangedCallback(
      accel_client2_initial_reading.GetCallback());
  EXPECT_TRUE(
      accel_client2->AddConfigurationSync(PlatformSensorConfiguration(10.0)));
  EXPECT_DOUBLE_EQ(accel_client2_initial_reading.Get(), 15.0);
}

// Tests that suspending and immediately resuming a CONTINUOUS virtual sensor
// re-delivers the already-sent reading both when the sensor stops and restarts
// (single client) and when another client keeps it active (multi-client).
TEST_P(GenericSensorServiceTest,
       ContinuousVirtualSensorSuspendResumeRedeliversReadingTest) {
  if (!IsParamFeatureEnabled()) {
    return;
  }

  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER,
                                    mojom::ReportingMode::CONTINUOUS),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client1 = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  GetSensorSync(SensorType::ACCELEROMETER, client1.get());
  EXPECT_TRUE(client1->AddConfigurationSync(PlatformSensorConfiguration(20.0)));
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::ACCELEROMETER, 15.0, 1.0),
            mojom::UpdateVirtualSensorResult::kSuccess);
  EXPECT_DOUBLE_EQ(client1->WaitForReading(), 15.0);

  // Single-client Suspend() stops VirtualPlatformSensor; immediate Resume()
  // replays the saved reading and re-delivers it to client1.
  client1->sensor()->Suspend();
  client1->FlushSensorForTesting();
  base::test::TestFuture<double> single_client_resumed;
  client1->SetOnReadingChangedCallback(single_client_resumed.GetCallback());
  client1->sensor()->Resume();
  EXPECT_DOUBLE_EQ(single_client_resumed.Get(), 15.0);

  // Multi-client: a second client keeps the underlying sensor running so
  // StopSensor() is not called when client1 suspends. Resuming client1 still
  // re-delivers the cached reading.
  auto client2 = std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  GetSensorSync(SensorType::ACCELEROMETER, client2.get());
  base::test::TestFuture<double> client2_initial;
  client2->SetOnReadingChangedCallback(client2_initial.GetCallback());
  EXPECT_TRUE(client2->AddConfigurationSync(PlatformSensorConfiguration(20.0)));
  EXPECT_DOUBLE_EQ(client2_initial.Get(), 15.0);

  client1->sensor()->Suspend();
  client1->FlushSensorForTesting();
  base::test::TestFuture<double> multi_client_resumed;
  client1->SetOnReadingChangedCallback(multi_client_resumed.GetCallback());
  client1->sensor()->Resume();
  EXPECT_DOUBLE_EQ(multi_client_resumed.Get(), 15.0);

  // Updating the virtual sensor while suspended with a newer timestamp within
  // the polling interval (5ms < 45ms) still delivers the reading on Resume().
  client1->sensor()->Suspend();
  client1->FlushSensorForTesting();
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::ACCELEROMETER, 25.0, 1.005),
            mojom::UpdateVirtualSensorResult::kSuccess);
  base::test::TestFuture<double> updated_while_suspended;
  client1->SetOnReadingChangedCallback(updated_while_suspended.GetCallback());
  client1->sensor()->Resume();
  EXPECT_DOUBLE_EQ(updated_while_suspended.Get(), 25.0);
}

// Tests that removing the last configuration and immediately re-adding one
// delivers the cached or updated reading for both ON_CHANGE and CONTINUOUS
// virtual sensors.
TEST_P(GenericSensorServiceTest,
       RemoveAndReaddConfigurationRedeliversReadingTest) {
  if (!IsParamFeatureEnabled()) {
    return;
  }

  // 1. ON_CHANGE sensor (AMBIENT_LIGHT).
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::AMBIENT_LIGHT,
                                    mojom::ReportingMode::ON_CHANGE),
            mojom::CreateVirtualSensorResult::kSuccess);
  auto als_client =
      std::make_unique<TestSensorClient>(SensorType::AMBIENT_LIGHT);
  GetSensorSync(SensorType::AMBIENT_LIGHT, als_client.get());
  EXPECT_TRUE(
      als_client->AddConfigurationSync(PlatformSensorConfiguration(10.0)));
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::AMBIENT_LIGHT, 100.0, 1.0),
            mojom::UpdateVirtualSensorResult::kSuccess);
  EXPECT_DOUBLE_EQ(als_client->WaitForReading(), 100.0);

  als_client->sensor()->RemoveConfiguration(PlatformSensorConfiguration(10.0));
  als_client->FlushSensorForTesting();
  base::test::TestFuture<double> als_restarted;
  als_client->SetOnReadingChangedCallback(als_restarted.GetCallback());
  EXPECT_TRUE(
      als_client->AddConfigurationSync(PlatformSensorConfiguration(10.0)));
  EXPECT_DOUBLE_EQ(als_restarted.Get(), 100.0);

  // 2. CONTINUOUS sensor (ACCELEROMETER) with an auto-stamped (timestamp 0.0)
  // reading updated within the polling interval.
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::ACCELEROMETER,
                                    mojom::ReportingMode::CONTINUOUS),
            mojom::CreateVirtualSensorResult::kSuccess);
  auto accel_client =
      std::make_unique<TestSensorClient>(SensorType::ACCELEROMETER);
  GetSensorSync(SensorType::ACCELEROMETER, accel_client.get());
  EXPECT_TRUE(
      accel_client->AddConfigurationSync(PlatformSensorConfiguration(10.0)));
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::ACCELEROMETER, 15.0),
            mojom::UpdateVirtualSensorResult::kSuccess);
  EXPECT_DOUBLE_EQ(accel_client->WaitForReading(), 15.0);

  accel_client->sensor()->RemoveConfiguration(
      PlatformSensorConfiguration(10.0));
  accel_client->FlushSensorForTesting();
  base::test::TestFuture<double> accel_restarted;
  accel_client->SetOnReadingChangedCallback(accel_restarted.GetCallback());
  EXPECT_TRUE(
      accel_client->AddConfigurationSync(PlatformSensorConfiguration(10.0)));
  EXPECT_DOUBLE_EQ(accel_restarted.Get(), 15.0);
}

TEST_P(GenericSensorServiceTest,
       RemoveDuplicateConfigurationKeepsSensorActiveTest) {
  EXPECT_EQ(CreateVirtualSensorSync(SensorType::AMBIENT_LIGHT,
                                    mojom::ReportingMode::ON_CHANGE),
            mojom::CreateVirtualSensorResult::kSuccess);

  auto client = std::make_unique<TestSensorClient>(SensorType::AMBIENT_LIGHT);
  GetSensorSync(SensorType::AMBIENT_LIGHT, client.get());
  EXPECT_TRUE(client->AddConfigurationSync(PlatformSensorConfiguration(10.0)));
  EXPECT_TRUE(client->AddConfigurationSync(PlatformSensorConfiguration(10.0)));

  // Removing one of two identical configurations leaves the sensor active.
  client->sensor()->RemoveConfiguration(PlatformSensorConfiguration(10.0));
  client->FlushSensorForTesting();

  base::test::TestFuture<double> reading_future;
  client->SetOnReadingChangedCallback(reading_future.GetCallback());
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::AMBIENT_LIGHT, 100.0, 1.0),
            mojom::UpdateVirtualSensorResult::kSuccess);
  EXPECT_DOUBLE_EQ(reading_future.Get(), 100.0);

  // Removing the second configuration stops the sensor.
  client->sensor()->RemoveConfiguration(PlatformSensorConfiguration(10.0));
  client->FlushSensorForTesting();

  client->SetOnReadingChangedCallback(base::BindOnce(
      [](double) { ADD_FAILURE() << "Unexpected reading after stop."; }));
  EXPECT_EQ(UpdateVirtualSensorSync(SensorType::AMBIENT_LIGHT, 200.0, 2.0),
            mojom::UpdateVirtualSensorResult::kSuccess);
  client->FlushForTesting();
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(GenericSensorServiceTest);
}  //  namespace device
