// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MEDIA_MIDI_MIDI_INPUT_PORT_ANDROID_H_
#define MEDIA_MIDI_MIDI_INPUT_PORT_ANDROID_H_

#include <jni.h>
#include <stddef.h>
#include <stdint.h>

#include "base/containers/span.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "media/midi/midi_jni_headers/MidiInputPortAndroid_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace midi {

class MidiInputPortAndroid final {
 public:
  class Delegate {
   public:
    virtual ~Delegate() {}
    virtual void OnReceivedData(MidiInputPortAndroid* port,
                                base::span<const uint8_t> data,
                                base::TimeTicks time) = 0;
  };
  MidiInputPortAndroid(JNIEnv* env,
                       jni_zero::JavaRef<JMidiInputPortAndroid> raw,
                       Delegate* delegate);
  ~MidiInputPortAndroid();

  // Returns true when the operation succeeds.
  bool Open();
  void Close();

  // Called by the Java world.
  void OnData(JNIEnv* env,
              jni_zero::JavaRef<JArray<int8_t>> data,
              int32_t offset,
              int32_t size,
              int64_t timestamp);

 private:
  jni_zero::ScopedJavaGlobalRef<JMidiInputPortAndroid> raw_port_;
  const raw_ptr<Delegate> delegate_;
};

}  // namespace midi

#endif  // MEDIA_MIDI_MIDI_INPUT_PORT_ANDROID_H_
