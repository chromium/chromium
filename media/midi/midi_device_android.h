// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_MIDI_MIDI_DEVICE_ANDROID_H_
#define MEDIA_MIDI_MIDI_DEVICE_ANDROID_H_

#include <jni.h>

#include <memory>
#include <string>
#include <vector>

#include "media/midi/midi_input_port_android.h"
#include "media/midi/midi_jni_headers/MidiDeviceAndroid_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace midi {

class MidiOutputPortAndroid;

class MidiDeviceAndroid final {
 public:
  MidiDeviceAndroid(JNIEnv* env,
                    jni_zero::JavaRef<JMidiDeviceAndroid> raw_device,
                    MidiInputPortAndroid::Delegate* delegate);
  ~MidiDeviceAndroid();

  std::string GetManufacturer();
  std::string GetProductName();
  std::string GetDeviceVersion();

  const std::vector<std::unique_ptr<MidiInputPortAndroid>>& input_ports()
      const {
    return input_ports_;
  }
  const std::vector<std::unique_ptr<MidiOutputPortAndroid>>& output_ports()
      const {
    return output_ports_;
  }
  bool HasRawDevice(JNIEnv* env,
                    jni_zero::JavaRef<JMidiDeviceAndroid> raw_device) const {
    return env->IsSameObject(raw_device_.obj(), raw_device.obj());
  }

 private:
  jni_zero::ScopedJavaGlobalRef<JMidiDeviceAndroid> raw_device_;
  std::vector<std::unique_ptr<MidiInputPortAndroid>> input_ports_;
  std::vector<std::unique_ptr<MidiOutputPortAndroid>> output_ports_;
};

}  // namespace midi

#endif  // MEDIA_MIDI_MIDI_DEVICE_ANDROID_H_
