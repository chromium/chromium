// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This is a "No Compile Test" suite.
// http://dev.chromium.org/developers/testing/no-compile-tests

#include <optional>
#include <utility>
#include <vector>

#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"

namespace jni_zero {

JavaRef<jobject> ReturnLocalScopedRef() {
  ScopedJavaLocalRef<jobject> local;
  return local;  // expected-error {{address of stack memory associated with local variable 'local' returned}}
}

JavaRef<jobject> ReturnUpcastLocalScopedRef() {
  ScopedJavaLocalRef<jstring> local;
  return local;  // expected-error {{address of stack memory associated with local variable 'local' returned}}
}

JavaRef<jobject> ReturnTemporaryScopedRef(JNIEnv* env, jobject raw) {
  return ScopedJavaLocalRef<jobject>::Adopt(env, raw);  // expected-error {{returning address of local temporary object}}
}

JavaRef<jstring> ReturnTemporaryScopedRefAs(JNIEnv* env, jobject raw) {
  return ScopedJavaLocalRef<jobject>::Adopt(env, raw).As<jstring>();  // expected-error {{returning address of local temporary object}}
}

JavaRef<jobject> ReturnJavaRefParam(JavaRef<jobject> param) {
  return param;  // expected-error {{address of stack memory associated with parameter 'param' returned}}
}

JavaRef<jstring> ReturnJavaRefAs(JavaRef<jobject> param) {
  return param.As<jstring>();  // expected-error {{address of stack memory associated with parameter 'param' returned}}
}

JavaRef<jobject> ReturnFromJniTypeNonOwning(JNIEnv* env, jobject raw) {
  return FromJniType<JavaRef<jobject>>(
      // expected-error@+2 {{returning address of local temporary object}}
      // expected-error@+1 0-1 {{stack memory associated with temporary object is returned}}
      env, ScopedJavaLocalRef<jobject>::Adopt(env, raw));
}

void BindDanglingLocalJavaRef(JNIEnv* env, jobject raw) {
  [[maybe_unused]] JavaRef<jobject> dangling =
      ScopedJavaLocalRef<jobject>::Adopt(env, raw);  // expected-error {{temporary whose address is used as value of local variable 'dangling' will be destroyed at the end of the full-expression}}
  [[maybe_unused]] const JavaRef<jobject>& dangling_ref =
      ScopedJavaLocalRef<jobject>::Adopt(env, raw);  // expected-error {{temporary bound to local reference 'dangling_ref' will be destroyed at the end of the full-expression}}
  [[maybe_unused]] JavaRef<jstring> dangling_as =
      ScopedJavaLocalRef<jobject>::Adopt(env, raw).As<jstring>();  // expected-error {{temporary whose address is used as value of local variable 'dangling_as' will be destroyed at the end of the full-expression}}
}

void AssignJavaRef(JavaRef<jobject> a, JavaRef<jobject> b) {
  a = b;  // expected-error {{overload resolution selected deleted operator '='}}
}

void ConvertOrGetNonOwningJavaRef(JNIEnv* env,
                                  JavaRef<jobject> obj,
                                  JavaRef<jobjectArray> obj_arr,
                                  JavaRef<JArray<jstring>> str_arr) {
  (void)obj.ConvertTo<JavaRef<jstring>>();  // expected-error {{no matching member function for call to 'ConvertTo'}}
  (void)obj_arr.GetAs<JavaRef<jstring>>(env, 0);  // expected-error@*:* {{no matching member function for call to 'ConvertTo'}}
  (void)str_arr.GetAs<JavaRef<jstring>>(env, 0);  // expected-error@*:* {{no matching member function for call to 'ConvertTo'}}
  (void)FromJniType<std::optional<JavaRef<jobject>>>(env, obj);  // expected-error@*:* {{Failed to find a FromJniType specialization for the given type}}
}

JavaRef<jstring> ReturnTemporaryScopedGlobalRefAs() {
  return ScopedJavaGlobalRef<jobject>().As<jstring>();  // expected-error {{returning address of local temporary object}}
}

JavaRef<jobject> ReturnMovedLocalScopedRef() {
  ScopedJavaLocalRef<jobject> local;
  return std::move(local);  // expected-error {{address of stack memory associated with local variable 'local' returned}}
}

void BindDanglingFromOptionalScopedLocalRef() {
  [[maybe_unused]] JavaRef<jobject> dangling =
      *std::optional<ScopedJavaLocalRef<jobject>>();  // expected-error {{object backing the pointer will be destroyed at the end of the full-expression}}
}

void FromJniTypeDeletedRvalueAndLeaked(JNIEnv* env,
                                       jobject raw,
                                       JavaRef<jobject> obj) {
  (void)FromJniType<JavaRef<jobject>>(AdoptRef(env, raw));  // expected-error {{call to deleted function 'FromJniType'}}
  (void)FromJniType<const JavaRef<jobject>&>(JavaRef<jobject>::CreateLeaky(env, raw));  // expected-error {{call to deleted function 'FromJniType'}}
  (void)FromJniType<LeakedJavaGlobalRef<jobject>>(obj);  // expected-error@*:* {{Cannot convert to LeakedJavaGlobalRef}}
}

class _JCustomElement : public _jobject {};
using JCustomElement = _JCustomElement*;

struct CustomOnlyWithClass {};

template <>
struct ToJniTrait<JArray<JCustomElement>, CustomOnlyWithClass> {
  static ScopedJavaLocalRef<JArray<JCustomElement>> Convert(
      JNIEnv* env,
      const CustomOnlyWithClass&,
      jclass clazz) {
    return nullptr;
  }
};

void ToJniTypeObjectArrayRequiresClass(
    const std::vector<ScopedJavaLocalRef<JCustomElement>>& vec,
    const std::vector<std::vector<ScopedJavaLocalRef<JCustomElement>>>& vec2d,
    const CustomOnlyWithClass& custom) {
  (void)ToJniType<JArray<JCustomElement>>(vec);  // expected-error@*:* {{ToJniType<JArray<T>> requires an explicit element jclass argument}}
  (void)ToJniType<JArray<JArray<JCustomElement>>>(vec2d);  // expected-error@*:* {{ToJniType<JArray<T>> requires an explicit element jclass argument}}
  (void)ToJniType<JArray<JCustomElement>>(custom);  // expected-error@*:* {{ToJniType<JArray<T>> requires an explicit element jclass argument}}
}

void WeakGlobalRefTypeSafety(JNIEnv* env, JavaRef<jstring> str) {
  [[maybe_unused]] ScopedJavaGlobalWeakRef<int> non_jobject;  // expected-error {{constraints not satisfied for class template 'ScopedJavaGlobalWeakRef'}}
  [[maybe_unused]] ScopedJavaGlobalWeakRef<JCustomElement> wrong_ctor(env, str);  // expected-error {{no matching constructor for initialization of 'ScopedJavaGlobalWeakRef<JCustomElement>'}}
  ScopedJavaGlobalWeakRef<JCustomElement> weak;
  [[maybe_unused]] ScopedJavaLocalRef<jstring> wrong_get = weak.get(env);  // expected-error {{no viable conversion from 'ScopedJavaLocalRef<jni_zero::_JCustomElement *>' to 'ScopedJavaLocalRef<jstring>'}}
}

}  // namespace jni_zero
