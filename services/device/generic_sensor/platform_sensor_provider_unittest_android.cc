// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <jni.h>

#include <memory>

#include "base/functional/bind.h"
#include "base/run_loop.h"
#include "base/task/thread_pool.h"
#include "base/test/bind.h"
#include "base/test/task_environment.h"
#include "base/test/test_future.h"
#include "base/threading/platform_thread.h"
#include "services/device/generic_sensor/platform_sensor_android.h"
#include "services/device/generic_sensor/platform_sensor_provider_android.h"
#include "services/device/public/cpp/generic_sensor/platform_sensor_configuration.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"

namespace device {

namespace {

int g_global_refs = 0;
const JNINativeInterface* g_previous_functions = nullptr;

jobject CountingNewGlobalRef(JNIEnv* env, jobject obj) {
  ++g_global_refs;
  return g_previous_functions->NewGlobalRef(env, obj);
}

class StubSensorClient : public PlatformSensor::Client {
 public:
  void OnSensorReadingChanged(mojom::SensorType type) override {}
  void OnSensorError() override {}
  bool IsSuspended() override { return false; }
};

}  // namespace

class PlatformSensorProviderTestAndroid : public testing::Test {
 public:
  PlatformSensorProviderTestAndroid() = default;
  PlatformSensorProviderTestAndroid(PlatformSensorProviderTestAndroid&) =
      delete;
  PlatformSensorProviderTestAndroid& operator=(
      PlatformSensorProviderTestAndroid&) = delete;

  void SetUp() override {
    provider_ = std::make_unique<PlatformSensorProviderAndroid>();
  }

  void CreateSensorCallback(scoped_refptr<PlatformSensor> sensor) {
    EXPECT_FALSE(sensor);
  }

 protected:
  base::test::TaskEnvironment& task_environment() { return task_environment_; }

  std::unique_ptr<PlatformSensorProviderAndroid> provider_;

 private:
  base::test::TaskEnvironment task_environment_;
};

TEST_F(PlatformSensorProviderTestAndroid, SensorManagerIsNull) {
  provider_->SetSensorManagerToNullForTesting();
  provider_->CreateSensor(
      device::mojom::SensorType::AMBIENT_LIGHT,
      base::BindOnce(&PlatformSensorProviderTestAndroid::CreateSensorCallback,
                     base::Unretained(this)));
}

TEST_F(PlatformSensorProviderTestAndroid, SensorErrorDuringSensorDestruction) {
  base::test::TestFuture<scoped_refptr<PlatformSensor>> future;
  provider_->CreateSensor(device::mojom::SensorType::AMBIENT_LIGHT,
                          future.GetCallback());
  auto sensor = future.Take();
  EXPECT_TRUE(sensor);
  PlatformSensorAndroid* android_sensor =
      static_cast<PlatformSensorAndroid*>(sensor.get());

  base::RunLoop run_loop_for_error;
  auto sensor_java_object = android_sensor->GetJavaObjectForTesting();

  // Simulate a 0 length SensorEvent which will trigger
  // PlatformSensor::sensorError().
  base::ThreadPool::PostTask(
      FROM_HERE, {}, base::BindLambdaForTesting([&]() {
        PlatformSensorAndroid::SimulateSensorEventFromJavaForTesting(
            sensor_java_object, 0);
        run_loop_for_error.Quit();
      }));
  // Sleep 1ms to yield the thread for the other thread a chance to run.
  base::PlatformThread::Sleep(base::Milliseconds(1));
  sensor.reset();
  run_loop_for_error.Run();
}

TEST_F(PlatformSensorProviderTestAndroid, StartStopDoesNotCreateGlobalRefs) {
  base::test::TestFuture<scoped_refptr<PlatformSensor>> future;
  provider_->CreateSensor(device::mojom::SensorType::AMBIENT_LIGHT,
                          future.GetCallback());
  auto sensor = future.Take();
  ASSERT_TRUE(sensor);

  StubSensorClient client;
  sensor->AddClient(&client);
  PlatformSensorConfiguration config = sensor->GetDefaultConfiguration();

  // Per-task copies of the Java global ref previously overflowed ART's global
  // reference table (b/597612836).
  g_global_refs = 0;
  JNIEnv* env = jni_zero::AttachCurrentThread();
  g_previous_functions = env->functions;
  JNINativeInterface hooked = *g_previous_functions;
  hooked.NewGlobalRef = &CountingNewGlobalRef;
  env->functions = &hooked;

  bool started = sensor->StartListening(&client, config);
  bool stopped = sensor->StopListening(&client, config);

  env->functions = g_previous_functions;
  g_previous_functions = nullptr;

  EXPECT_TRUE(started);
  EXPECT_TRUE(stopped);
  EXPECT_EQ(0, g_global_refs);

  sensor->RemoveClient(&client);
  task_environment().RunUntilIdle();
}

}  // namespace device
