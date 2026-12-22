// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "media/midi/midi_output_port_android.h"

#include "base/android/jni_array.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "media/midi/midi_jni_headers/MidiOutputPortAndroid_jni.h"

using jni_zero::ScopedJavaLocalRef;

namespace midi {

MidiOutputPortAndroid::MidiOutputPortAndroid(
    JNIEnv* env,
    jni_zero::JavaRef<JMidiOutputPortAndroid> raw)
    : raw_port_(env, raw) {}
MidiOutputPortAndroid::~MidiOutputPortAndroid() {
  Close();
}

bool MidiOutputPortAndroid::Open() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  return raw_port_->open(env);
}

void MidiOutputPortAndroid::Close() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  raw_port_->close(env);
}

void MidiOutputPortAndroid::Send(const std::vector<uint8_t>& data) {
  if (data.size() == 0) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  ScopedJavaLocalRef<JArray<int8_t>> data_to_pass =
      base::android::ToJavaByteArray(env, data);

  raw_port_->send(env, data_to_pass);
}

}  // namespace midi

DEFINE_JNI(MidiOutputPortAndroid)
