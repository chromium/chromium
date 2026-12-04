// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <utility>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/jni_zero/jni_zero.h"

namespace jni_zero {
namespace {

int g_delete_local_ref_calls = 0;

jobjectRefType FakeGetObjectRefType(JNIEnv*, jobject) {
  return JNILocalRefType;
}

void FakeDeleteLocalRef(JNIEnv*, jobject) {
  ++g_delete_local_ref_calls;
}

struct ScopedEnvFunctions {
  JNIEnv* env;
  decltype(env->functions) orig_funcs;

  ScopedEnvFunctions(JNIEnv* env, decltype(env->functions) new_funcs)
      : env(env), orig_funcs(env->functions) {
    env->functions = new_funcs;
  }
  ~ScopedEnvFunctions() { env->functions = orig_funcs; }
};

}  // namespace

TEST(JavaRefsTest, NullRefsWithoutJvm) {
  ScopedJavaLocalRef<jstring> empty_local;
  ScopedJavaLocalRef<jstring> copied_local(empty_local);
  ScopedJavaLocalRef<jobject> upcast_local(copied_local);
  copied_local = empty_local;
  upcast_local = std::move(copied_local);
  upcast_local.Reset(empty_local);
  upcast_local.Reset();
  EXPECT_FALSE(upcast_local);

  ScopedJavaGlobalRef<jstring> empty_global;
  ScopedJavaGlobalRef<jstring> copied_global(empty_global);
  ScopedJavaGlobalRef<jobject> upcast_global(copied_global);
  copied_global = empty_global;
  upcast_global = std::move(copied_global);
  upcast_global.Reset(empty_global);
  upcast_global.Reset();
  EXPECT_FALSE(upcast_global);
}

TEST(JavaRefsTest, AdoptMoveReleaseAndDeleteLocalRef) {
  if (!GetVM()) {
    GTEST_SKIP() << "Requires an initialized JVM";
  }

  g_delete_local_ref_calls = 0;
  JNIEnv* env = AttachCurrentThread();
  auto funcs = *env->functions;
  funcs.GetObjectRefType = &FakeGetObjectRefType;
  funcs.DeleteLocalRef = &FakeDeleteLocalRef;
  ScopedEnvFunctions restore_funcs(env, &funcs);

  ScopedJavaLocalRef<jstring> empty_local;
  ScopedJavaGlobalRef<jstring> empty_global;
  ScopedJavaLocalRef<jobject> env_empty_local(env, empty_local);
  ScopedJavaGlobalRef<jobject> env_empty_global(env, empty_global);
  env_empty_global.Reset(env, empty_global);
  EXPECT_FALSE(env_empty_local);
  EXPECT_FALSE(env_empty_global);

  _jobject fake_storage;
  jobject fake_obj = &fake_storage;

  {
    auto adopted = ScopedJavaLocalRef<jobject>::Adopt(env, fake_obj);
    ScopedJavaLocalRef<jobject> moved(std::move(adopted));
    adopted = nullptr;
    EXPECT_FALSE(adopted);
    EXPECT_EQ(fake_obj, moved.Release());
    EXPECT_FALSE(moved);
  }
  EXPECT_EQ(0, g_delete_local_ref_calls);

  {
    auto adopted = ScopedJavaLocalRef<jobject>::Adopt(env, fake_obj);
    EXPECT_TRUE(adopted);
  }
  EXPECT_EQ(1, g_delete_local_ref_calls);
}

}  // namespace jni_zero
