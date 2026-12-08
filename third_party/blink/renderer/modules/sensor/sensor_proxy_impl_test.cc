// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/modules/sensor/sensor_proxy_impl.h"

#include "base/test/test_future.h"
#include "base/test/with_feature_override.h"
#include "services/device/public/cpp/device_features.h"
#include "services/device/public/cpp/test/fake_sensor_and_provider.h"
#include "services/device/public/mojom/sensor.mojom-blink.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/core/frame/local_dom_window.h"
#include "third_party/blink/renderer/core/frame/local_frame.h"
#include "third_party/blink/renderer/core/page/focus_controller.h"
#include "third_party/blink/renderer/core/page/page.h"
#include "third_party/blink/renderer/modules/sensor/sensor_provider_proxy.h"
#include "third_party/blink/renderer/modules/sensor/sensor_proxy.h"
#include "third_party/blink/renderer/modules/sensor/sensor_test_utils.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"

namespace blink {

namespace {

class MockSensorProxyObserver final
    : public GarbageCollected<MockSensorProxyObserver>,
      public SensorProxy::Observer {
 public:
  MOCK_METHOD(void, OnSensorInitialized, (), (override));
  MOCK_METHOD(void, OnSensorReadingChanged, (), (override));
  MOCK_METHOD(void,
              OnSensorError,
              (DOMExceptionCode, const String&, const String&),
              (override));

  void Trace(Visitor* visitor) const override {
    SensorProxy::Observer::Trace(visitor);
  }
};

}  // namespace

class SensorProxyImplTest : public base::test::WithFeatureOverride,
                            public testing::Test {
 public:
  SensorProxyImplTest()
      : base::test::WithFeatureOverride(features::kSensorsOverMojo) {}

 private:
  test::TaskEnvironment task_environment_;
};

TEST_P(SensorProxyImplTest, OnChangeReadingDelivery) {
  SensorTestContext context;
  auto* window = To<LocalDOMWindow>(context.GetExecutionContext());
  auto* provider = SensorProviderProxy::From(window);
  SensorProxy* proxy = provider->CreateSensorProxy(
      device::mojom::blink::SensorType::AMBIENT_LIGHT,
      window->GetFrame()->GetPage());

  auto* observer = MakeGarbageCollected<MockSensorProxyObserver>();
  proxy->AddObserver(observer);

  base::test::TestFuture<void> init_future;
  EXPECT_CALL(*observer, OnSensorInitialized())
      .WillOnce(base::test::InvokeFuture(init_future));
  proxy->Initialize(/*user_gesture=*/true);
  ASSERT_TRUE(init_future.Wait());

  base::test::TestFuture<bool> config_future;
  auto config = device::mojom::blink::SensorConfiguration::New(5.0);
  proxy->AddConfiguration(std::move(config), config_future.GetCallback());
  ASSERT_TRUE(config_future.Get());

  base::test::TestFuture<void> reading_future;
  EXPECT_CALL(*observer, OnSensorReadingChanged())
      .WillOnce(base::test::InvokeFuture(reading_future));
  context.sensor_provider()->UpdateAmbientLightSensorData(120.0);
  ASSERT_TRUE(reading_future.Wait());

  EXPECT_DOUBLE_EQ(proxy->GetReading().als.value, 120.0);
  EXPECT_GT(proxy->GetReading().timestamp(), 0.0);
}

TEST_P(SensorProxyImplTest, ContinuousPollingAndSuspendClearsCachedReading) {
  SensorTestContext context;
  context.sensor_provider()->set_accelerometer_reporting_mode(
      device::mojom::blink::ReportingMode::CONTINUOUS);

  auto* window = To<LocalDOMWindow>(context.GetExecutionContext());
  auto* provider = SensorProviderProxy::From(window);
  SensorProxy* proxy = provider->CreateSensorProxy(
      device::mojom::blink::SensorType::ACCELEROMETER,
      window->GetFrame()->GetPage());

  auto* observer = MakeGarbageCollected<MockSensorProxyObserver>();
  proxy->AddObserver(observer);

  base::test::TestFuture<void> init_future;
  EXPECT_CALL(*observer, OnSensorInitialized())
      .WillOnce(base::test::InvokeFuture(init_future));
  proxy->Initialize(/*user_gesture=*/true);
  ASSERT_TRUE(init_future.Wait());

  base::test::TestFuture<bool> config_future;
  proxy->AddConfiguration(device::mojom::blink::SensorConfiguration::New(60.0),
                          config_future.GetCallback());
  ASSERT_TRUE(config_future.Get());

  base::test::TestFuture<void> reading_future;
  EXPECT_CALL(*observer, OnSensorReadingChanged())
      .WillOnce(base::test::InvokeFuture(reading_future));
  context.sensor_provider()->UpdateAccelerometerData(1.5, 2.5, 3.5);
  ASSERT_TRUE(reading_future.Wait());

  EXPECT_DOUBLE_EQ(proxy->GetReading().accel.x, 1.5);
  EXPECT_DOUBLE_EQ(proxy->GetReading().accel.y, 2.5);
  EXPECT_DOUBLE_EQ(proxy->GetReading().accel.z, 3.5);

  window->GetFrame()->GetPage()->GetFocusController().SetFocused(false);
  ASSERT_TRUE(context.sensor_provider()->WaitForAccelerometerSuspend(true));

  // Readings are preserved during suspension (W3C Generic Sensor §7.5), and
  // any in-flight reading sent while suspended is ignored.
  context.sensor_provider()->UpdateAccelerometerData(9.0, 9.0, 9.0);
  context.sensor_provider()->accelerometer()->FlushClientForTesting();
  EXPECT_DOUBLE_EQ(proxy->GetReading().accel.x, 1.5);
  EXPECT_GT(proxy->GetReading().timestamp(), 0.0);

  // Resume focus and verify reading updates resume (W3C Generic Sensor §7.6).
  base::test::TestFuture<void> resume_reading_future;
  EXPECT_CALL(*observer, OnSensorReadingChanged())
      .WillOnce(base::test::InvokeFuture(resume_reading_future));
  window->GetFrame()->GetPage()->GetFocusController().SetFocused(true);
  ASSERT_TRUE(context.sensor_provider()->WaitForAccelerometerSuspend(false));

  context.sensor_provider()->UpdateAccelerometerData(4.0, 5.0, 6.0);
  ASSERT_TRUE(resume_reading_future.Wait());
  EXPECT_DOUBLE_EQ(proxy->GetReading().accel.x, 4.0);

  proxy->RemoveConfiguration(
      device::mojom::blink::SensorConfiguration::New(60.0));
  EXPECT_DOUBLE_EQ(proxy->GetReading().timestamp(), 0.0);
}

INSTANTIATE_FEATURE_OVERRIDE_TEST_SUITE(SensorProxyImplTest);

}  // namespace blink
