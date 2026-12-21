// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_ANDROID_CALLBACK_ANDROID_H_
#define BASE_ANDROID_CALLBACK_ANDROID_H_

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/base_export.h"
#include "base/callback_jni/Callback2_shared_jni.h"
#include "base/callback_jni/Callback_shared_jni.h"
#include "base/functional/callback.h"
#include "base/jni_callback_jni/JniOnceCallback2_shared_jni.h"
#include "base/jni_callback_jni/JniOnceCallback_shared_jni.h"
#include "base/jni_callback_jni/JniOnceRunnable_shared_jni.h"
#include "base/jni_callback_jni/JniRepeatingCallback2_shared_jni.h"
#include "base/jni_callback_jni/JniRepeatingCallback_shared_jni.h"
#include "base/jni_callback_jni/JniRepeatingRunnable_shared_jni.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/jni_zero/system_jni/Runnable_shared_jni.h"
#include "third_party/jni_zero/system_jni/Void_shared_jni.h"

// Provides helper utility methods that run the given callback with the
// specified argument.
namespace base::android {

using JniOnceWrappedCallbackType =
    base::OnceCallback<void(jni_zero::JavaRef<jobject>)>;
using JniRepeatingWrappedCallbackType =
    base::RepeatingCallback<void(jni_zero::JavaRef<jobject>)>;
using JniOnceWrappedCallback2Type =
    base::OnceCallback<void(jni_zero::JavaRef<jobject>,
                            jni_zero::JavaRef<jobject>)>;
using JniRepeatingWrappedCallback2Type =
    base::RepeatingCallback<void(jni_zero::JavaRef<jobject>,
                                 jni_zero::JavaRef<jobject>)>;

namespace internal {

BASE_EXPORT void RunObjectCallbackAndroidImpl(
    jni_zero::JavaRef<jobject> callback,
    jni_zero::JavaRef<jobject> arg);

BASE_EXPORT void RunObjectCallbackAndroid2Impl(
    jni_zero::JavaRef<jobject> callback,
    jni_zero::JavaRef<jobject> arg1,
    jni_zero::JavaRef<jobject> arg2);

template <typename J>
struct JCallbackInfo;

// SFINAE-safe extraction of a 1-arg callback's Java argument type, avoiding a
// hard error from std::tuple_element_t on 0-arg or non-callback types and
// rejecting 2-arg callbacks.
template <typename Tuple>
struct JCallbackArg {};

template <typename T>
struct JCallbackArg<std::tuple<T>> {
  using type = T;
};

}  // namespace internal

// Constrained on IsJavaRef rather than taking JavaRef<JCallback<T>> so
// ScopedJava{Local,Global}Ref arguments deduce cleanly (their conversion to
// JavaRef does not participate in template argument deduction), and keyed on
// JCallbackInfo so Jni{Once,Repeating}Callback are accepted alongside Callback
// despite the flat JNI mirror hierarchy.
template <jni_zero::IsJavaRef RefType>
void RunObjectCallbackAndroid(
    const RefType& callback,
    jni_zero::JavaRef<
        typename internal::JCallbackArg<typename internal::JCallbackInfo<
            typename RefType::JavaType>::JArgs>::type> arg) {
  internal::RunObjectCallbackAndroidImpl(callback, arg);
}

BASE_EXPORT void RunBooleanCallbackAndroid(
    jni_zero::JavaRef<JCallback<JBoolean>> callback,
    bool arg);

BASE_EXPORT void RunIntCallbackAndroid(
    jni_zero::JavaRef<JCallback<JInteger>> callback,
    int32_t arg);

BASE_EXPORT void RunLongCallbackAndroid(
    jni_zero::JavaRef<JCallback<JLong>> callback,
    int64_t arg);

BASE_EXPORT void RunTimeCallbackAndroid(
    jni_zero::JavaRef<JCallback<JLong>> callback,
    base::Time time);

BASE_EXPORT void RunStringCallbackAndroid(
    jni_zero::JavaRef<JCallback<jstring>> callback,
    const std::string& arg);

BASE_EXPORT void RunOptionalStringCallbackAndroid(
    jni_zero::JavaRef<JCallback<jstring>> callback,
    base::optional_ref<const std::string> optional_string_arg);

BASE_EXPORT void RunByteArrayCallbackAndroid(
    jni_zero::JavaRef<JCallback<JArray<int8_t>>> callback,
    const std::vector<uint8_t>& arg);

BASE_EXPORT jni_zero::ScopedJavaLocalRef<JJniOnceRunnable> ToJniCallback(
    JNIEnv* env,
    base::OnceClosure&& callback);
BASE_EXPORT jni_zero::ScopedJavaLocalRef<JJniRepeatingRunnable> ToJniCallback(
    JNIEnv* env,
    const base::RepeatingClosure& callback);
BASE_EXPORT jni_zero::ScopedJavaLocalRef<JJniRepeatingRunnable> ToJniCallback(
    JNIEnv* env,
    base::RepeatingClosure&& callback);
BASE_EXPORT jni_zero::ScopedJavaLocalRef<JJniOnceCallback<jobject>>
ToJniCallback(JNIEnv* env, JniOnceWrappedCallbackType&& callback);
BASE_EXPORT jni_zero::ScopedJavaLocalRef<JJniRepeatingCallback<jobject>>
ToJniCallback(JNIEnv* env, JniRepeatingWrappedCallbackType&& callback);
BASE_EXPORT jni_zero::ScopedJavaLocalRef<JJniRepeatingCallback<jobject>>
ToJniCallback(JNIEnv* env, const JniRepeatingWrappedCallbackType& callback);
BASE_EXPORT jni_zero::ScopedJavaLocalRef<JJniOnceCallback2<jobject, jobject>>
ToJniCallback(JNIEnv* env, JniOnceWrappedCallback2Type&& callback);
BASE_EXPORT
jni_zero::ScopedJavaLocalRef<JJniRepeatingCallback2<jobject, jobject>>
ToJniCallback(JNIEnv* env, JniRepeatingWrappedCallback2Type&& callback);
BASE_EXPORT
jni_zero::ScopedJavaLocalRef<JJniRepeatingCallback2<jobject, jobject>>
ToJniCallback(JNIEnv* env, const JniRepeatingWrappedCallback2Type& callback);

namespace internal {

// Helper alias to expand a parameter pack of Java types (JArgs...) into an
// equal-length pack of `jni_zero::JavaRef<jobject>` parameters, matching the
// type-erased Java callback wrapper signatures (JniOnceWrappedCallback*Type).
template <typename>
using JObjectRef = jni_zero::JavaRef<jobject>;

// Adapts a typed C++ OnceCallback<R(Args...)> into a type-erased
// JniOnceWrappedCallback*Type that downcasts each incoming JavaRef<jobject> to
// its concrete JArg type and converts it via FromJniType<Args>.
// |std::type_identity<std::tuple<JArgs...>>| carries the target Java parameter
// types explicitly without constructing a tuple.
template <typename... JArgs, typename R, typename... Args>
jni_zero::ScopedJavaLocalRef<jobject> ToJniCallbackWithJArgs(
    JNIEnv* env,
    base::OnceCallback<R(Args...)>&& callback,
    std::type_identity<std::tuple<JArgs...>>) {
  return ToJniCallback(env,
                       base::BindOnce(
                           [](base::OnceCallback<R(Args...)> captured_callback,
                              JObjectRef<JArgs>... j_results) {
                             std::move(captured_callback)
                                 .Run(jni_zero::FromJniType<Args>(
                                     j_results.template As<JArgs>())...);
                           },
                           std::move(callback)));
}

// Same as above, for RepeatingCallback<R(Args...)>.
template <typename... JArgs, typename R, typename... Args>
jni_zero::ScopedJavaLocalRef<jobject> ToJniCallbackWithJArgs(
    JNIEnv* env,
    base::RepeatingCallback<R(Args...)> callback,
    std::type_identity<std::tuple<JArgs...>>) {
  return ToJniCallback(
      env, base::BindRepeating(
               [](const base::RepeatingCallback<R(Args...)>& captured_callback,
                  JObjectRef<JArgs>... j_results) {
                 captured_callback.Run(jni_zero::FromJniType<Args>(
                     j_results.template As<JArgs>())...);
               },
               std::move(callback)));
}

// Metadata describing a Java Runnable / Callback / Callback2 JNI mirror type:
// whether it accepts OnceCallback and/or RepeatingCallback, the tuple of its
// generic Java parameter types (JArgs), and whether 0-arg invocation uses
// RunRunnable() rather than Callback.onResult(null).
template <bool AllowOnce, bool AllowRepeating, typename... JArgTypes>
struct JCallbackSpec {
  static constexpr bool allow_once = AllowOnce;
  static constexpr bool allow_repeating = AllowRepeating;
  static constexpr bool is_runnable = sizeof...(JArgTypes) == 0;
  using JArgs = std::tuple<JArgTypes...>;
};

// Primary template (incompatible by default). Specializations below enumerate
// every supported Java callback mirror type.
template <typename J>
struct JCallbackInfo : JCallbackSpec<false, false> {};

template <>
struct JCallbackInfo<JRunnable> : JCallbackSpec<true, true> {};

template <>
struct JCallbackInfo<JJniOnceRunnable> : JCallbackSpec<true, false> {};

template <>
struct JCallbackInfo<JJniRepeatingRunnable> : JCallbackSpec<false, true> {};

template <typename T>
struct JCallbackInfo<JCallback<T>> : JCallbackSpec<true, true, T> {};

template <typename T>
struct JCallbackInfo<JJniOnceCallback<T>> : JCallbackSpec<true, false, T> {};

template <typename T>
struct JCallbackInfo<JJniRepeatingCallback<T>> : JCallbackSpec<false, true, T> {
};

template <typename T1, typename T2>
struct JCallbackInfo<JCallback2<T1, T2>> : JCallbackSpec<true, true, T1, T2> {};

template <typename T1, typename T2>
struct JCallbackInfo<JJniOnceCallback2<T1, T2>>
    : JCallbackSpec<true, false, T1, T2> {};

template <typename T1, typename T2>
struct JCallbackInfo<JJniRepeatingCallback2<T1, T2>>
    : JCallbackSpec<false, true, T1, T2> {};

// Invocation shims bound into the base::Once/RepeatingCallback returned by
// FromJniTrait. Each shim converts C++ arguments to the Java callback's generic
// JArg types via internal::ToJniArg (avoiding extra local refs when already a
// JavaRef) before invoking Callback.onResult().
inline void RunVoidJavaCallback(
    const jni_zero::ScopedJavaGlobalRef<jobject>& callback) {
  RunObjectCallbackAndroidImpl(callback, nullptr);
}

template <typename JArg, typename T>
void RunJavaCallback(const jni_zero::ScopedJavaGlobalRef<jobject>& callback,
                     T arg) {
  // Call the type-erased helper because FromJniTrait stores a jobject ref and
  // ToJniArg returns JavaRef<jobject> for JavaRef inputs.
  RunObjectCallbackAndroidImpl(
      callback, jni_zero::internal::ToJniArg<JArg>(std::forward<T>(arg)));
}

template <typename JArg1, typename JArg2, typename T1, typename T2>
void RunJavaCallback2(const jni_zero::ScopedJavaGlobalRef<jobject>& callback,
                      T1 arg1,
                      T2 arg2) {
  RunObjectCallbackAndroid2Impl(
      callback, jni_zero::internal::ToJniArg<JArg1>(std::forward<T1>(arg1)),
      jni_zero::internal::ToJniArg<JArg2>(std::forward<T2>(arg2)));
}

// Constrains FromJniTrait / ToJniTrait to valid (CallbackT, JType, Arity)
// combinations (e.g. rejects converting a OnceCallback to JniRepeatingCallback
// or a 1-arg callback to Runnable). Callback<Void> also accepts 0-arg C++
// callbacks.
template <template <typename> class CallbackT, typename JType, size_t Arity>
concept IsCompatibleJCallback =
    ((std::same_as<CallbackT<void()>, base::OnceCallback<void()>> &&
      JCallbackInfo<JType>::allow_once) ||
     (std::same_as<CallbackT<void()>, base::RepeatingCallback<void()>> &&
      JCallbackInfo<JType>::allow_repeating)) &&
    (Arity == std::tuple_size_v<typename JCallbackInfo<JType>::JArgs> ||
     (Arity == 0 &&
      std::same_as<typename JCallbackInfo<JType>::JArgs, std::tuple<JVoid>>));

}  // namespace internal
}  // namespace base::android

namespace jni_zero {

// Java Runnable / Callback / Callback2 -> base::OnceCallback /
// base::RepeatingCallback.
// Captures the Java callback in a ScopedJavaGlobalRef and binds the matching
// invocation shim (RunRunnable, RunVoidJavaCallback, or RunJavaCallback{,2}).
template <template <typename> class CallbackT, typename... Args, typename JType>
  requires base::android::internal::
      IsCompatibleJCallback<CallbackT, JType, sizeof...(Args)>
    struct FromJniTrait<CallbackT<void(Args...)>, JType> {
  static CallbackT<void(Args...)> Convert(JNIEnv* env, JavaRef<JType> obj) {
    using Info = base::android::internal::JCallbackInfo<JType>;
    constexpr bool kIsOnce = std::same_as<CallbackT<void(Args...)>,
                                          base::OnceCallback<void(Args...)>>;
    auto bind = [&](auto fn) {
      // Jni{Once,Repeating}Runnable mirror classes inherit _jobject directly
      // rather than _JRunnable, so cast explicitly for RunRunnable().
      using StoredJType =
          std::conditional_t<Info::is_runnable, JRunnable, jobject>;
      ScopedJavaGlobalRef<StoredJType> global_ref(
          env, obj.template As<StoredJType>());
      if constexpr (kIsOnce) {
        return base::BindOnce(fn, std::move(global_ref));
      } else {
        return base::BindRepeating(fn, std::move(global_ref));
      }
    };
    if constexpr (sizeof...(Args) == 0) {
      if constexpr (Info::is_runnable) {
        return bind(&jni_zero::RunRunnable);
      } else {
        return bind(&base::android::internal::RunVoidJavaCallback);
      }
    } else if constexpr (sizeof...(Args) == 1) {
      using JArg = std::tuple_element_t<0, typename Info::JArgs>;
      return bind(&base::android::internal::RunJavaCallback<JArg, Args...>);
    } else {
      using JArg1 = std::tuple_element_t<0, typename Info::JArgs>;
      using JArg2 = std::tuple_element_t<1, typename Info::JArgs>;
      return bind(
          &base::android::internal::RunJavaCallback2<JArg1, JArg2, Args...>);
    }
  }
};

// base::OnceCallback / base::RepeatingCallback -> Java Runnable / Callback /
// Callback2.
// Rejects lvalue OnceCallbacks at compile time (must be std::move'd). For
// void-returning 0-arg callbacks or void-returning callbacks already taking
// JavaRef<jobject>, forwards directly to the non-templated ToJniCallback
// overloads; otherwise wraps the callback via ToJniCallbackWithJArgs using the
// target JType's generic JArgs.
template <typename JType,
          template <typename> class CallbackT,
          typename R,
          typename... Args>
  requires base::android::internal::
      IsCompatibleJCallback<CallbackT, JType, sizeof...(Args)>
    struct ToJniTrait<JType, CallbackT<R(Args...)>> {
  static ScopedJavaLocalRef<JType> Convert(JNIEnv* env,
                                           CallbackT<R(Args...)> callback) {
    using Info = base::android::internal::JCallbackInfo<JType>;
    if constexpr (std::same_as<R, void> &&
                  (std::same_as<Args, JavaRef<jobject>> && ...)) {
      return base::android::ToJniCallback(env, std::move(callback))
          .template As<JType>();
    } else {
      using JArgsTuple = std::conditional_t<sizeof...(Args) == 0, std::tuple<>,
                                            typename Info::JArgs>;
      return base::android::internal::ToJniCallbackWithJArgs(
                 env, std::move(callback), std::type_identity<JArgsTuple>{})
          .template As<JType>();
    }
  }
};

}  // namespace jni_zero

namespace base::android {

// Typed convenience wrappers around jni_zero::ToJniType for wrapping C++
// callbacks into Java JniOnceCallback / JniRepeatingCallback objects without
// spelling the outer callback mirror type.
template <typename JArg, typename R, typename Arg>
  requires jni_zero::internal::IsJobject<JArg>
jni_zero::ScopedJavaLocalRef<JJniOnceCallback<JArg>> ToJniCallback(
    base::OnceCallback<R(Arg)>&& callback) {
  return jni_zero::ToJniType<JJniOnceCallback<JArg>>(std::move(callback));
}

template <typename JArg, typename R, typename Arg>
  requires jni_zero::internal::IsJobject<JArg>
jni_zero::ScopedJavaLocalRef<JJniRepeatingCallback<JArg>> ToJniCallback(
    base::RepeatingCallback<R(Arg)> callback) {
  return jni_zero::ToJniType<JJniRepeatingCallback<JArg>>(std::move(callback));
}

template <typename JArg1,
          typename JArg2,
          typename R,
          typename Arg1,
          typename Arg2>
  requires(jni_zero::internal::IsJobject<JArg1> &&
           jni_zero::internal::IsJobject<JArg2>)
jni_zero::ScopedJavaLocalRef<JJniOnceCallback2<JArg1, JArg2>> ToJniCallback(
    base::OnceCallback<R(Arg1, Arg2)>&& callback) {
  return jni_zero::ToJniType<JJniOnceCallback2<JArg1, JArg2>>(
      std::move(callback));
}

template <typename JArg1,
          typename JArg2,
          typename R,
          typename Arg1,
          typename Arg2>
  requires(jni_zero::internal::IsJobject<JArg1> &&
           jni_zero::internal::IsJobject<JArg2>)
jni_zero::ScopedJavaLocalRef<JJniRepeatingCallback2<JArg1, JArg2>>
ToJniCallback(base::RepeatingCallback<R(Arg1, Arg2)> callback) {
  return jni_zero::ToJniType<JJniRepeatingCallback2<JArg1, JArg2>>(
      std::move(callback));
}

}  // namespace base::android

#endif  // BASE_ANDROID_CALLBACK_ANDROID_H_
