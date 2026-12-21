// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/jni_utils.h"

#include "base/android/jni_string.h"
#include "base/containers/flat_map.h"
#include "base/no_destructor.h"
#include "base/synchronization/lock.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "base/jni_utils_jni/JNIUtils_jni.h"

namespace base {
namespace android {

namespace {
struct LockAndMap {
  base::Lock lock;
  base::flat_map<const char*, jni_zero::ScopedJavaGlobalRef<JClassLoader>> map
      GUARDED_BY(lock);
};
LockAndMap* GetLockAndMap() {
  static base::NoDestructor<LockAndMap> lock_and_map;
  return lock_and_map.get();
}
}  // namespace

JClassLoader GetSplitClassLoader(JNIEnv* env, const char* split_name) {
  LockAndMap* lock_and_map = GetLockAndMap();
  base::AutoLock guard(lock_and_map->lock);
  auto it = lock_and_map->map.find(split_name);
  if (it != lock_and_map->map.end()) {
    return it->second.obj();
  }

  jni_zero::ScopedJavaGlobalRef<JClassLoader> class_loader(
      env, Java_JNIUtils_getSplitClassLoader(env, split_name));
  JClassLoader class_loader_obj = class_loader.obj();
  lock_and_map->map.try_emplace(split_name, std::move(class_loader));
  return class_loader_obj;
}

}  // namespace android
}  // namespace base

DEFINE_JNI(JNIUtils)
