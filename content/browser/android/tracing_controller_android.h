// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_ANDROID_TRACING_CONTROLLER_ANDROID_H_
#define CONTENT_BROWSER_ANDROID_TRACING_CONTROLLER_ANDROID_H_

#include <set>
#include <string>
#include <string_view>

#include "base/memory/weak_ptr.h"
#include "third_party/jni_zero/jni_zero.h"

namespace base {
class FilePath;
}  // namespace base

namespace content {

// This class implements the native methods of TracingControllerAndroid.java
class TracingControllerAndroid {
 public:
  TracingControllerAndroid(JNIEnv* env, jni_zero::JavaRef<jobject> obj);

  TracingControllerAndroid(const TracingControllerAndroid&) = delete;
  TracingControllerAndroid& operator=(const TracingControllerAndroid&) = delete;

  ~TracingControllerAndroid();

  bool StartTracing(JNIEnv* env,
                    jni_zero::JavaRef<jstring> categories,
                    jni_zero::JavaRef<jstring> trace_options,
                    bool use_protobuf);
  void StopTracing(JNIEnv* env,
                   jni_zero::JavaRef<jstring> jfilepath,
                   bool compress_file,
                   bool use_protobuf,
                   jni_zero::JavaRef<jobject> callback);
  bool GetKnownCategoriesAsync(JNIEnv* env,
                               jni_zero::JavaRef<jobject> callback);
  bool GetTraceBufferUsageAsync(JNIEnv* env,
                                jni_zero::JavaRef<jobject> callback);

  // Locate the appropriate directory to write the trace to and use it to
  // generate the path. |basename| might be empty, then TracingControllerAndroid
  // will generate an appropriate one as well.
  static base::FilePath GenerateTracingFilePath(std::string_view basename);

 private:
  void OnTracingStopped(const jni_zero::ScopedJavaGlobalRef<jobject>& callback);
  void OnKnownCategoriesReceived(
      const jni_zero::ScopedJavaGlobalRef<jobject>& callback,
      const std::set<std::string>& categories_received);
  void OnTraceBufferUsageReceived(
      const jni_zero::ScopedJavaGlobalRef<jobject>& callback,
      float percent_full,
      size_t approximate_event_count);

  jni_zero::ScopedJavaGlobalWeakRef weak_java_object_;
  base::WeakPtrFactory<TracingControllerAndroid> weak_factory_{this};
};

}  // namespace content

#endif  // CONTENT_BROWSER_ANDROID_TRACING_CONTROLLER_ANDROID_H_
