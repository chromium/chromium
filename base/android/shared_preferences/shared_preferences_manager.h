// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_ANDROID_SHARED_PREFERENCES_SHARED_PREFERENCES_MANAGER_H_
#define BASE_ANDROID_SHARED_PREFERENCES_SHARED_PREFERENCES_MANAGER_H_

#include <cstdint>
#include <string>
#include <vector>

#include "base/base_export.h"
#include "base/base_shared_preferences_jni/SharedPreferencesManager_shared_jni.h"
#include "base/memory/raw_ptr.h"
#include "third_party/jni_zero/jni_zero.h"

namespace base::android {

// A SharedPreferencesManager that provides access to Android SharedPreferences
// with uniqueness key checking.
class BASE_EXPORT SharedPreferencesManager {
 public:
  SharedPreferencesManager(jni_zero::JavaRef<JSharedPreferencesManager> jobj,
                           JNIEnv* env);
  SharedPreferencesManager(const SharedPreferencesManager&);
  SharedPreferencesManager& operator=(const SharedPreferencesManager&) = delete;
  ~SharedPreferencesManager();

  void RemoveKey(const std::string& shared_preference_key);
  bool ContainsKey(const std::string& shared_preference_key);
  // Returns the keys that start with `prefix`, which must be a registered
  // KeyPrefix without the trailing '*'.
  std::vector<std::string> ReadKeysWithPrefix(const std::string& prefix);
  bool ReadBoolean(const std::string& shared_preference_key,
                   bool default_value);
  int ReadInt(const std::string& shared_preference_key, int default_value);
  int64_t ReadLong(const std::string& shared_preference_key,
                   int64_t default_value);
  std::string ReadString(const std::string& shared_preference_key,
                         const std::string& default_value);
  void WriteString(const std::string& shared_preference_key,
                   const std::string& value);
  void WriteBoolean(const std::string& shared_preference_key, bool value);
  void WriteInt(const std::string& shared_preference_key, int value);
  void WriteLong(const std::string& shared_preference_key, int64_t value);

 private:
  jni_zero::ScopedJavaLocalRef<JSharedPreferencesManager> java_obj_;
  raw_ptr<JNIEnv> env_;
};

}  // namespace base::android

#endif  // BASE_ANDROID_SHARED_PREFERENCES_SHARED_PREFERENCES_MANAGER_H_
