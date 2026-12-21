// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.


#include "services/device/generic_sensor/platform_sensor_android.h"

#include <utility>

#include "base/debug/dump_without_crashing.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "services/device/public/cpp/device_features.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "services/device/generic_sensor/jni_headers/PlatformSensor_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;

namespace device {

// Owns its own global ref to the Java PlatformSensor and runs blocking
// SensorManager calls on a MayBlock sequence, so queued start/stop tasks
// never copy a JNI global reference.
class PlatformSensorAndroid::JavaSensorController {
 public:
  explicit JavaSensorController(
      jni_zero::ScopedJavaGlobalRef<JPlatformSensor> j_object)
      : j_object_(std::move(j_object)) {}

  JavaSensorController(const JavaSensorController&) = delete;
  JavaSensorController& operator=(const JavaSensorController&) = delete;

  void Start(double frequency) {
    Java_PlatformSensor_startSensor(AttachCurrentThread(), j_object_,
                                    frequency);
  }

  void Stop() {
    Java_PlatformSensor_stopSensor(AttachCurrentThread(), j_object_);
  }

 private:
  const jni_zero::ScopedJavaGlobalRef<JPlatformSensor> j_object_;
};

// static
scoped_refptr<PlatformSensorAndroid> PlatformSensorAndroid::Create(
    mojom::SensorType type,
    SensorReadingSharedBuffer* reading_buffer,
    base::WeakPtr<PlatformSensorProvider> provider,
    JavaRef<JPlatformSensorProvider> java_provider) {
  auto sensor = base::MakeRefCounted<PlatformSensorAndroid>(
      type, reading_buffer, std::move(provider));
  JNIEnv* env = AttachCurrentThread();
  sensor->j_object_.Reset(
      Java_PlatformSensor_create(env, java_provider, static_cast<int32_t>(type),
                                 jni_zero::MakeRaw(sensor.get())));
  if (!sensor->j_object_) {
    return nullptr;
  }
  sensor->controller_.emplace(
      base::ThreadPool::CreateSequencedTaskRunner({base::MayBlock()}),
      sensor->j_object_);

  return sensor;
}

PlatformSensorAndroid::PlatformSensorAndroid(
    mojom::SensorType type,
    SensorReadingSharedBuffer* reading_buffer,
    base::WeakPtr<PlatformSensorProvider> provider)
    : PlatformSensor(type, reading_buffer, std::move(provider)) {}

PlatformSensorAndroid::~PlatformSensorAndroid() {
  if (j_object_) {
    StopSensor();
    Java_PlatformSensor_sensorDestroyed(AttachCurrentThread(), j_object_);
  }
}

mojom::ReportingMode PlatformSensorAndroid::GetReportingMode() {
  JNIEnv* env = AttachCurrentThread();
  return static_cast<mojom::ReportingMode>(
      Java_PlatformSensor_getReportingMode(env, j_object_));
}

PlatformSensorConfiguration PlatformSensorAndroid::GetDefaultConfiguration() {
  JNIEnv* env = AttachCurrentThread();
  double frequency =
      Java_PlatformSensor_getDefaultConfiguration(env, j_object_);
  return PlatformSensorConfiguration(frequency);
}

double PlatformSensorAndroid::GetMaximumSupportedFrequency() {
  JNIEnv* env = AttachCurrentThread();
  return Java_PlatformSensor_getMaximumSupportedFrequency(env, j_object_);
}

bool PlatformSensorAndroid::StartSensor(
    const PlatformSensorConfiguration& configuration) {
  controller_.AsyncCall(&JavaSensorController::Start)
      .WithArgs(configuration.frequency());
  return true;
}

// TODO(crbug.com/444059028): Basically j_object_ must not be nullptr.
// However, there are reports that a crash occurred because j_object_
// was nullptr. Add a TODO to track the issue.
void PlatformSensorAndroid::StopSensor() {
  if (j_object_) {
    controller_.AsyncCall(&JavaSensorController::Stop);
  } else {
    base::debug::DumpWithoutCrashing();
  }
}

bool PlatformSensorAndroid::CheckSensorConfiguration(
    const PlatformSensorConfiguration& configuration) {
  JNIEnv* env = AttachCurrentThread();
  return Java_PlatformSensor_checkSensorConfiguration(
      env, j_object_, configuration.frequency());
}

void PlatformSensorAndroid::NotifyPlatformSensorError(JNIEnv*) {
  // This function may be called from Java while this object's destructor is
  // being invoked, however we know that to reach this point we must be before
  // the completion of the call to Java_PlatformSensor_sensorDestroyed(). This
  // means that the WeakPtrFactory is still valid. The WeakPtr will detect
  // completion of the destructor.
  PostTaskToMainSequence(
      FROM_HERE,
      base::BindOnce(&PlatformSensorAndroid::NotifySensorError, AsWeakPtr()));
}

void PlatformSensorAndroid::UpdatePlatformSensorReading(JNIEnv*,
                                                        double timestamp,
                                                        double value1,
                                                        double value2,
                                                        double value3,
                                                        double value4) {
  SensorReading reading;
  reading.raw.timestamp = timestamp;
  reading.raw.values[0] = value1;
  reading.raw.values[1] = value2;
  reading.raw.values[2] = value3;
  reading.raw.values[3] = value4;

  if (base::FeatureList::IsEnabled(features::kSensorsOverMojo)) {
    PostNewReading(reading);
  } else {
    UpdateSharedBufferAndNotifyClients(reading);
  }
}

void PlatformSensorAndroid::SimulateSensorEventFromJavaForTesting(
    jni_zero::ScopedJavaGlobalRef<JPlatformSensor> j_object_,
    int32_t reading_values_length) {
  Java_PlatformSensor_simulateSensorEventForTesting(  // IN-TEST
      AttachCurrentThread(), j_object_, reading_values_length);
}

}  // namespace device

DEFINE_JNI(PlatformSensor)
