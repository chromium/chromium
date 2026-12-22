// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef DEVICE_BLUETOOTH_ANDROID_OUTCOME_H_
#define DEVICE_BLUETOOTH_ANDROID_OUTCOME_H_

#include "device/bluetooth/bluetooth_export.h"
#include "device/bluetooth/jni_headers/Outcome_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace device {

// Bindings into org.chromium.device.bluetooth.Outcome.
class Outcome final {
 public:
  // Accepts any `JOutcome<T>` (invariant across result types), erasing `T`.
  template <typename T>
  explicit Outcome(jni_zero::ScopedJavaLocalRef<JOutcome<T>> j_outcome)
      : j_outcome_(j_outcome.template As<JOutcome<jobject>>()) {}

  Outcome(const Outcome&) = delete;
  Outcome& operator=(const Outcome&) = delete;

  ~Outcome();

  // Returns if this outcome is a successful outcome.
  bool IsSuccessful() const;

  // Returns if this outcome is a successful outcome.
  explicit operator bool() const;

  // Gets the result if this outcome is a successful one. Crashes if the outcome
  // is a failed one.
  jni_zero::ScopedJavaLocalRef<jobject> GetResult() const;

  // Gets the result as an int. Crashes if the outcome is a failed one.
  int GetIntResult() const;

  // Gets the exception message if the outcome is a failed one. Crashes if the
  // outcome is a successful one.
  std::string GetExceptionMessage() const;

 private:
  jni_zero::ScopedJavaGlobalRef<JOutcome<jobject>> j_outcome_;
};

}  // namespace device

#endif  // DEVICE_BLUETOOTH_ANDROID_OUTCOME_H_
