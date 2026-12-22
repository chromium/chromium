// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_ANDROID_JAVA_JNI_REFLECT_H_
#define CONTENT_BROWSER_ANDROID_JAVA_JNI_REFLECT_H_

#include <jni.h>

#include <string>

#include "content/browser/reflection_jni_headers/AccessibleObject_shared_jni.h"
#include "content/browser/reflection_jni_headers/Method_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {

// Return the class's name.
std::string GetClassName(JNIEnv* env, jni_zero::JavaRef<jclass> clazz);

// Return an array of Method objects for the public methods of clazz.
jni_zero::ScopedJavaLocalRef<JArray<JMethod>> GetClassMethods(
    JNIEnv* env,
    jni_zero::JavaRef<jclass> clazz);

// Return the method's name.
std::string GetMethodName(JNIEnv* env, jni_zero::JavaRef<JMethod> method);

// Return an array listing the method's parameter types.
jni_zero::ScopedJavaLocalRef<JArray<jclass>> GetMethodParameterTypes(
    JNIEnv* env,
    jni_zero::JavaRef<JMethod> method);

// Return the method's return type.
jni_zero::ScopedJavaLocalRef<jclass> GetMethodReturnType(
    JNIEnv* env,
    jni_zero::JavaRef<JMethod> method);

// Return the method's declaring class.
jni_zero::ScopedJavaLocalRef<jclass> GetMethodDeclaringClass(
    JNIEnv* env,
    jni_zero::JavaRef<JMethod> method);

// Check if the method is static.
bool IsMethodStatic(JNIEnv* env, jni_zero::JavaRef<JMethod> method);

// Check if the annotation identified by annotation_clazz is present on the
// object obj.
bool IsAnnotationPresent(JNIEnv* env,
                         jni_zero::JavaRef<JAccessibleObject> obj,
                         jni_zero::JavaRef<jclass> annotation_clazz);

}  // namespace content

#endif  // CONTENT_BROWSER_ANDROID_JAVA_JNI_REFLECT_H_
