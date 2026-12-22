// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/android/java/jni_reflect.h"

#include "base/android/jni_string.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/browser/reflection_jni_headers/AccessibleObject_jni.h"
#include "content/browser/reflection_jni_headers/Class_jni.h"
#include "content/browser/reflection_jni_headers/Method_jni.h"
#include "content/browser/reflection_jni_headers/Modifier_jni.h"

using base::android::ConvertJavaStringToUTF8;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace content {

std::string GetClassName(JNIEnv* env, JavaRef<jclass> clazz) {
  return ConvertJavaStringToUTF8(clazz->getName(env));
}

ScopedJavaLocalRef<JArray<JMethod>> GetClassMethods(JNIEnv* env,
                                                    JavaRef<jclass> clazz) {
  return clazz->getMethods(env);
}

std::string GetMethodName(JNIEnv* env, JavaRef<JMethod> method) {
  return ConvertJavaStringToUTF8(method->getName(env));
}

ScopedJavaLocalRef<JArray<jclass>> GetMethodParameterTypes(
    JNIEnv* env,
    JavaRef<JMethod> method) {
  return method->getParameterTypes(env);
}

ScopedJavaLocalRef<jclass> GetMethodReturnType(JNIEnv* env,
                                               JavaRef<JMethod> method) {
  return method->getReturnType(env);
}

ScopedJavaLocalRef<jclass> GetMethodDeclaringClass(JNIEnv* env,
                                                   JavaRef<JMethod> method) {
  return method->getDeclaringClass(env);
}

bool IsMethodStatic(JNIEnv* env, JavaRef<JMethod> method) {
  int32_t modifiers = method->getModifiers(env);
  return ModifierJni::isStatic(env, modifiers);
}

bool IsAnnotationPresent(JNIEnv* env,
                         JavaRef<JAccessibleObject> obj,
                         JavaRef<jclass> annotation_clazz) {
  return obj->isAnnotationPresent(env, annotation_clazz);
}

}  // namespace content
