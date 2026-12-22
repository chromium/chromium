// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/midi/midi_device_android.h"

#include <memory>
#include <string>

#include "base/android/jni_string.h"
#include "media/midi/midi_output_port_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "media/midi/midi_jni_headers/MidiDeviceAndroid_jni.h"

using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace midi {

namespace {

std::string ConvertMaybeJavaString(JNIEnv* env, JavaRef<jstring> str) {
  if (!str.obj())
    return std::string();
  return base::android::ConvertJavaStringToUTF8(str);
}
}

MidiDeviceAndroid::MidiDeviceAndroid(JNIEnv* env,
                                     JavaRef<JMidiDeviceAndroid> raw_device,
                                     MidiInputPortAndroid::Delegate* delegate)
    : raw_device_(raw_device) {
  ScopedJavaLocalRef<JArray<JMidiInputPortAndroid>> raw_input_ports =
      raw_device->getInputPorts(env);
  for (ScopedJavaLocalRef<JMidiInputPortAndroid> j_port :
       raw_input_ports.CreateView(env)) {
    input_ports_.push_back(
        std::make_unique<MidiInputPortAndroid>(env, j_port, delegate));
  }

  ScopedJavaLocalRef<JArray<JMidiOutputPortAndroid>> raw_output_ports =
      raw_device->getOutputPorts(env);
  for (ScopedJavaLocalRef<JMidiOutputPortAndroid> j_port :
       raw_output_ports.CreateView(env)) {
    output_ports_.push_back(
        std::make_unique<MidiOutputPortAndroid>(env, j_port));
  }
}

MidiDeviceAndroid::~MidiDeviceAndroid() {}

std::string MidiDeviceAndroid::GetManufacturer() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return ConvertMaybeJavaString(env, raw_device_->getManufacturer(env));
}

std::string MidiDeviceAndroid::GetProductName() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return ConvertMaybeJavaString(env, raw_device_->getProduct(env));
}

std::string MidiDeviceAndroid::GetDeviceVersion() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return ConvertMaybeJavaString(env, raw_device_->getVersion(env));
}

}  // namespace midi

DEFINE_JNI(MidiDeviceAndroid)
