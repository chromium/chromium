// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef SERVICES_DEVICE_GENERIC_SENSOR_PLATFORM_SENSOR_ANDROID_H_
#define SERVICES_DEVICE_GENERIC_SENSOR_PLATFORM_SENSOR_ANDROID_H_

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/threading/sequence_bound.h"
#include "services/device/generic_sensor/jni_headers/PlatformSensor_shared_jni.h"
#include "services/device/generic_sensor/platform_sensor.h"
#include "third_party/jni_zero/jni_zero.h"

namespace device {

class PlatformSensorAndroid : public PlatformSensor {
 public:
  // Creates a new PlatformSensorAndroid for the given sensor type, returning
  // nullptr if it is not supported by the platform.
  static scoped_refptr<PlatformSensorAndroid> Create(
      mojom::SensorType type,
      SensorReadingSharedBuffer* reading_buffer,
      base::WeakPtr<PlatformSensorProvider> provider,
      jni_zero::JavaRef<JPlatformSensorProvider> java_provider);

  PlatformSensorAndroid(mojom::SensorType type,
                        SensorReadingSharedBuffer* reading_buffer,
                        base::WeakPtr<PlatformSensorProvider> provider);

  PlatformSensorAndroid(const PlatformSensorAndroid&) = delete;
  PlatformSensorAndroid& operator=(const PlatformSensorAndroid&) = delete;

  mojom::ReportingMode GetReportingMode() override;
  PlatformSensorConfiguration GetDefaultConfiguration() override;
  double GetMaximumSupportedFrequency() override;

  void NotifyPlatformSensorError(JNIEnv*);

  void UpdatePlatformSensorReading(JNIEnv*,
                                   double timestamp,
                                   double value1,
                                   double value2,
                                   double value3,
                                   double value4);

  jni_zero::ScopedJavaGlobalRef<JPlatformSensor> GetJavaObjectForTesting() {
    return j_object_;
  }

  // Simulate a `SensorEvent` from
  // android.hardware.Sensor. The simulated event is created
  // with length of |reading_values_length| and filled with readings with
  // (reading_index + 0.1).
  static void SimulateSensorEventFromJavaForTesting(
      jni_zero::ScopedJavaGlobalRef<JPlatformSensor> j_object_,
      int32_t reading_values_length);

 protected:
  ~PlatformSensorAndroid() override;
  bool StartSensor(const PlatformSensorConfiguration& configuration) override;
  void StopSensor() override;
  bool CheckSensorConfiguration(
      const PlatformSensorConfiguration& configuration) override;

 private:
  class JavaSensorController;

  // Java object org.chromium.device.sensors.PlatformSensor
  jni_zero::ScopedJavaGlobalRef<JPlatformSensor> j_object_;
  base::SequenceBound<JavaSensorController> controller_;
};

}  // namespace device

#endif  // SERVICES_DEVICE_GENERIC_SENSOR_PLATFORM_SENSOR_ANDROID_H_
