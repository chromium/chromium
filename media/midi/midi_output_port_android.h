// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_MIDI_MIDI_OUTPUT_PORT_ANDROID_H_
#define MEDIA_MIDI_MIDI_OUTPUT_PORT_ANDROID_H_

#include <jni.h>
#include <stdint.h>

#include <vector>

#include "media/midi/midi_jni_headers/MidiOutputPortAndroid_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace midi {

class MidiOutputPortAndroid final {
 public:
  MidiOutputPortAndroid(JNIEnv* env,
                        jni_zero::JavaRef<JMidiOutputPortAndroid> raw);
  ~MidiOutputPortAndroid();

  // Returns the when the operation succeeds or the port is already open.
  bool Open();
  void Close();
  void Send(const std::vector<uint8_t>& data);

 private:
  jni_zero::ScopedJavaGlobalRef<JMidiOutputPortAndroid> raw_port_;
};

}  // namespace midi

#endif  // MEDIA_MIDI_MIDI_OUTPUT_PORT_ANDROID_H_
