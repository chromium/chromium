// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_FEEDBACK_ANDROID_PROCESS_ID_FEEDBACK_SOURCE_H_
#define CHROME_BROWSER_FEEDBACK_ANDROID_PROCESS_ID_FEEDBACK_SOURCE_H_

#include <stdint.h>

#include <map>

#include "base/memory/ref_counted.h"
#include "base/process/process_handle.h"
#include "chrome/browser/feedback/android/jni_headers/ProcessIdFeedbackSource_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace chrome {
namespace android {

// Native class for Java counterpart. List up child process ID's by their type.
// Destroys itself when process id map building is completed, which is initiated
// by ctor.
class ProcessIdFeedbackSource
    : public base::RefCountedThreadSafe<ProcessIdFeedbackSource> {
 public:
  ProcessIdFeedbackSource(JNIEnv* env,
                          jni_zero::JavaRef<JProcessIdFeedbackSource> obj);

  ProcessIdFeedbackSource(const ProcessIdFeedbackSource&) = delete;
  ProcessIdFeedbackSource& operator=(const ProcessIdFeedbackSource&) = delete;

  jni_zero::ScopedJavaLocalRef<JArray<int64_t>> GetProcessIdsForType(
      JNIEnv* env,
      int32_t process_type);
  void PrepareProcessIds();

 private:
  friend base::RefCountedThreadSafe<ProcessIdFeedbackSource>;
  ~ProcessIdFeedbackSource();

  std::map<int, std::vector<base::ProcessHandle>> process_ids_;
  jni_zero::ScopedJavaGlobalWeakRef<JProcessIdFeedbackSource> java_ref_;
};

}  // namespace android
}  // namespace chrome

#endif  // CHROME_BROWSER_FEEDBACK_ANDROID_PROCESS_ID_FEEDBACK_SOURCE_H_
