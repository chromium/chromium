// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/shared_preferences/shared_preferences_manager.h"

#include "base/android/jni_string.h"
#include "base/check.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "base/base_shared_preferences_jni/SharedPreferencesManager_jni.h"

namespace base::android {

SharedPreferencesManager::SharedPreferencesManager(
    jni_zero::JavaRef<JSharedPreferencesManager> jobj,
    JNIEnv* env)
    : java_obj_(jobj), env_(env) {}

SharedPreferencesManager::SharedPreferencesManager(
    const SharedPreferencesManager& other)
    : java_obj_(other.java_obj_), env_(other.env_) {}

SharedPreferencesManager::~SharedPreferencesManager() = default;

void SharedPreferencesManager::RemoveKey(
    const std::string& shared_preference_key) {
  java_obj_->removeKey(env_, shared_preference_key);
}

bool SharedPreferencesManager::ContainsKey(
    const std::string& shared_preference_key) {
  return java_obj_->contains(env_, shared_preference_key);
}

bool SharedPreferencesManager::ReadBoolean(
    const std::string& shared_preference_key,
    bool default_value) {
  return java_obj_->readBoolean(env_, shared_preference_key, default_value);
}

int SharedPreferencesManager::ReadInt(const std::string& shared_preference_key,
                                      int default_value) {
  return java_obj_->readInt(env_, shared_preference_key, default_value);
}

int64_t SharedPreferencesManager::ReadLong(
    const std::string& shared_preference_key,
    int64_t default_value) {
  return java_obj_->readLong(env_, shared_preference_key, default_value);
}

std::string SharedPreferencesManager::ReadString(
    const std::string& shared_preference_key,
    const std::string& default_value) {
  return java_obj_->readString(env_, shared_preference_key, default_value);
}

void SharedPreferencesManager::WriteString(
    const std::string& shared_preference_key,
    const std::string& value) {
  java_obj_->writeString(env_, shared_preference_key, value);
}

void SharedPreferencesManager::WriteBoolean(
    const std::string& shared_preference_key,
    bool value) {
  java_obj_->writeBoolean(env_, shared_preference_key, value);
}

void SharedPreferencesManager::WriteInt(
    const std::string& shared_preference_key,
    int value) {
  java_obj_->writeInt(env_, shared_preference_key, value);
}

void SharedPreferencesManager::WriteLong(
    const std::string& shared_preference_key,
    int64_t value) {
  java_obj_->writeLong(env_, shared_preference_key, value);
}

std::vector<std::string> SharedPreferencesManager::ReadKeysWithPrefix(
    const std::string& prefix) {
  return java_obj_->readKeysWithPrefix(env_, prefix);
}

}  // namespace base::android

DEFINE_JNI(SharedPreferencesManager)
