// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PREFS_ANDROID_PREF_SERVICE_ANDROID_H_
#define COMPONENTS_PREFS_ANDROID_PREF_SERVICE_ANDROID_H_

#include <stdint.h>

#include <string>

#include "base/component_export.h"
#include "base/memory/raw_ptr.h"
#include "components/prefs/android/pref_service_jni/PrefService_shared_jni.h"
#include "components/prefs/prefs_export.h"
#include "third_party/jni_zero/jni_zero.h"

class PrefService;

// The native side of the PrefServiceAndroid is created and destroyed by the
// Java.
class COMPONENTS_PREFS_EXPORT PrefServiceAndroid {
 public:
  explicit PrefServiceAndroid(PrefService* pref_service);
  PrefServiceAndroid(const PrefServiceAndroid& other) = delete;
  PrefServiceAndroid& operator=(const PrefServiceAndroid& other) = delete;
  ~PrefServiceAndroid();

  // Returns the native counterpart of a Java `PrefService`.
  static PrefService* FromPrefServiceAndroid(
      jni_zero::JavaRef<JPrefService> obj);

  jni_zero::ScopedJavaLocalRef<JPrefService> GetJavaObject();

  void ClearPref(const std::string& preference);
  bool HasPrefPath(const std::string& preference) const;
  bool GetBoolean(const std::string& preference) const;
  void SetBoolean(const std::string& preference, bool value);
  int32_t GetInteger(const std::string& preference) const;
  void SetInteger(const std::string& preference, int32_t value);
  double GetDouble(const std::string& preference) const;
  void SetDouble(const std::string& preference, double value);
  int64_t GetLong(const std::string& preference) const;
  void SetLong(const std::string& preference, int64_t value);
  std::string GetString(const std::string& preference) const;
  void SetString(const std::string& preference, const std::string& value);
  // Missing keys read as 0. Longs are stored with base::Int64ToValue().
  int32_t GetDictionaryInteger(const std::string& preference,
                               const std::string& key) const;
  void SetDictionaryInteger(const std::string& preference,
                            const std::string& key,
                            int32_t value);
  int64_t GetDictionaryLong(const std::string& preference,
                            const std::string& key) const;
  void SetDictionaryLong(const std::string& preference,
                         const std::string& key,
                         int64_t value);
  bool IsManagedPreference(const std::string& preference) const;
  bool HasRecommendation(const std::string& preference) const;
  bool IsFollowingRecommendation(const std::string& preference) const;
  bool IsRecommendedPreference(const std::string& preference) const;
  bool IsDefaultValuePreference(const std::string& preference) const;

 private:
  raw_ptr<PrefService> pref_service_;
  jni_zero::ScopedJavaGlobalRef<JPrefService> java_ref_;
};

namespace jni_zero {
template <>
struct FromJniTrait<PrefService*, JPrefService> {
  static PrefService* Convert(JavaRef<JPrefService> obj) {
    return PrefServiceAndroid::FromPrefServiceAndroid(obj);
  }
};

template <>
struct COMPONENTS_PREFS_EXPORT ToJniTrait<JPrefService, PrefService*> {
  static ScopedJavaLocalRef<JPrefService> Convert(PrefService* pref_service);
};
}  // namespace jni_zero

#endif  // COMPONENTS_PREFS_ANDROID_PREF_SERVICE_ANDROID_H_
