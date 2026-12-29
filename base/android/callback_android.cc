// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/android/callback_android.h"

#include <memory>
#include <utility>
#include <variant>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/check.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "base/callback_jni/Callback2_jni.h"
#include "base/callback_jni/Callback_jni.h"
#include "base/jni_callback_jni/JniCallbackImpl_jni.h"

namespace base {
namespace android {

namespace {

// All four callback types share one native pointer in JniCallbackImpl, and
// OnceCallback and RepeatingCallback specializations have no common base class.
// Storing them in a variant lets Destroy() delete through the active type and
// catches arity or once/repeating mismatches on invocation.
using JniWrappedCallback = std::variant<JniOnceWrappedCallbackType,
                                        JniRepeatingWrappedCallbackType,
                                        JniOnceWrappedCallback2Type,
                                        JniRepeatingWrappedCallback2Type>;

jni_zero::ScopedJavaLocalRef<jobject> TransferCallbackToJava(
    JNIEnv* env,
    JniWrappedCallback callback) {
  CHECK(!std::visit([](const auto& cb) { return cb.is_null(); }, callback));
  bool is_repeating =
      std::holds_alternative<JniRepeatingWrappedCallbackType>(callback) ||
      std::holds_alternative<JniRepeatingWrappedCallback2Type>(callback);
  auto wrapped = std::make_unique<JniWrappedCallback>(std::move(callback));
  return JniCallbackImplJni::New(env, is_repeating,
                                 reinterpret_cast<int64_t>(wrapped.release()));
}

}  // namespace

namespace internal {

void RunObjectCallbackAndroidImpl(jni_zero::JavaRef<jobject> callback,
                                  jni_zero::JavaRef<jobject> arg) {
  // Type-erased shim; JCallback<T> is invariant so callers erase to jobject.
  Callback_HelperJni::onObjectResultFromNative(
      jni_zero::AttachCurrentThread(), callback.As<JCallback<jobject>>(), arg);
}

void RunObjectCallbackAndroid2Impl(jni_zero::JavaRef<jobject> callback,
                                   jni_zero::JavaRef<jobject> arg1,
                                   jni_zero::JavaRef<jobject> arg2) {
  Callback2_JniHelperJni::onResultFromNative(
      jni_zero::AttachCurrentThread(),
      callback.As<JCallback2<jobject, jobject>>(), arg1, arg2);
}

}  // namespace internal

void RunBooleanCallbackAndroid(jni_zero::JavaRef<JCallback<JBoolean>> callback,
                               bool arg) {
  Callback_HelperJni::onBooleanResultFromNative(jni_zero::AttachCurrentThread(),
                                                callback, arg);
}

void RunIntCallbackAndroid(jni_zero::JavaRef<JCallback<JInteger>> callback,
                           int32_t arg) {
  Callback_HelperJni::onIntResultFromNative(jni_zero::AttachCurrentThread(),
                                            callback, arg);
}

void RunLongCallbackAndroid(jni_zero::JavaRef<JCallback<JLong>> callback,
                            int64_t arg) {
  Callback_HelperJni::onLongResultFromNative(jni_zero::AttachCurrentThread(),
                                             callback, arg);
}

void RunTimeCallbackAndroid(jni_zero::JavaRef<JCallback<JLong>> callback,
                            base::Time time) {
  RunLongCallbackAndroid(callback, time.InMillisecondsSinceUnixEpoch());
}

void RunStringCallbackAndroid(jni_zero::JavaRef<JCallback<jstring>> callback,
                              const std::string& arg) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jni_zero::ScopedJavaLocalRef<jstring> java_string =
      ConvertUTF8ToJavaString(env, arg);
  RunObjectCallbackAndroid(callback, java_string);
}

void RunOptionalStringCallbackAndroid(
    jni_zero::JavaRef<JCallback<jstring>> callback,
    base::optional_ref<const std::string> optional_string_arg) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  RunObjectCallbackAndroid(
      callback, optional_string_arg
                    ? ConvertUTF8ToJavaString(env, optional_string_arg.value())
                    : nullptr);
}

void RunByteArrayCallbackAndroid(
    jni_zero::JavaRef<JCallback<JArray<int8_t>>> callback,
    const std::vector<uint8_t>& arg) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  RunObjectCallbackAndroid(callback, ToJavaByteArray(env, arg));
}

jni_zero::ScopedJavaLocalRef<JJniOnceRunnable> ToJniCallback(
    JNIEnv* env,
    base::OnceClosure&& callback) {
  if (callback.is_null()) {
    return nullptr;
  }
  return TransferCallbackToJava(env, base::BindOnce(
                                         [](base::OnceClosure captured_callback,
                                            jni_zero::JavaRef<jobject> j_null) {
                                           // For callbacks with no parameters,
                                           // the parameter from Java should be
                                           // null.
                                           CHECK(!j_null);
                                           std::move(captured_callback).Run();
                                         },
                                         std::move(callback)));
}

jni_zero::ScopedJavaLocalRef<JJniRepeatingRunnable> ToJniCallback(
    JNIEnv* env,
    const base::RepeatingClosure& callback) {
  if (callback.is_null()) {
    return nullptr;
  }
  return TransferCallbackToJava(
      env, base::BindRepeating(
               [](const base::RepeatingClosure& captured_callback,
                  jni_zero::JavaRef<jobject> j_null) {
                 // For callbacks with no parameters, the parameter from Java
                 // should be null.
                 CHECK(!j_null);
                 captured_callback.Run();
               },
               callback));
}

jni_zero::ScopedJavaLocalRef<JJniRepeatingRunnable> ToJniCallback(
    JNIEnv* env,
    base::RepeatingClosure&& callback) {
  if (callback.is_null()) {
    return nullptr;
  }
  return TransferCallbackToJava(env,
                                base::BindRepeating(
                                    [](base::RepeatingClosure captured_callback,
                                       jni_zero::JavaRef<jobject> j_null) {
                                      // For callbacks with no parameters, the
                                      // parameter from Java should be null.
                                      CHECK(!j_null);
                                      captured_callback.Run();
                                    },
                                    std::move(callback)));
}

jni_zero::ScopedJavaLocalRef<JJniOnceCallback<jobject>> ToJniCallback(
    JNIEnv* env,
    JniOnceWrappedCallbackType&& callback) {
  return TransferCallbackToJava(env, std::move(callback));
}

jni_zero::ScopedJavaLocalRef<JJniRepeatingCallback<jobject>> ToJniCallback(
    JNIEnv* env,
    JniRepeatingWrappedCallbackType&& callback) {
  return TransferCallbackToJava(env, std::move(callback));
}

jni_zero::ScopedJavaLocalRef<JJniRepeatingCallback<jobject>> ToJniCallback(
    JNIEnv* env,
    const JniRepeatingWrappedCallbackType& callback) {
  return TransferCallbackToJava(env, callback);
}

jni_zero::ScopedJavaLocalRef<JJniOnceCallback2<jobject, jobject>> ToJniCallback(
    JNIEnv* env,
    JniOnceWrappedCallback2Type&& callback) {
  return TransferCallbackToJava(env, std::move(callback));
}

jni_zero::ScopedJavaLocalRef<JJniRepeatingCallback2<jobject, jobject>>
ToJniCallback(JNIEnv* env, JniRepeatingWrappedCallback2Type&& callback) {
  return TransferCallbackToJava(env, std::move(callback));
}

jni_zero::ScopedJavaLocalRef<JJniRepeatingCallback2<jobject, jobject>>
ToJniCallback(JNIEnv* env, const JniRepeatingWrappedCallback2Type& callback) {
  return TransferCallbackToJava(env, callback);
}

static void JNI_JniCallbackImpl_OnResult(bool isRepeating,
                                         int64_t callbackPtr,
                                         jni_zero::JavaRef<jobject> j_result) {
  auto* wrapped = reinterpret_cast<JniWrappedCallback*>(callbackPtr);
  if (isRepeating) {
    std::get<JniRepeatingWrappedCallbackType>(*wrapped).Run(j_result);
  } else {
    std::move(std::get<JniOnceWrappedCallbackType>(*wrapped)).Run(j_result);
    delete wrapped;
  }
}

static void JNI_JniCallbackImpl_OnResult2(
    bool isRepeating,
    int64_t callbackPtr,
    jni_zero::JavaRef<jobject> j_result1,
    jni_zero::JavaRef<jobject> j_result2) {
  auto* wrapped = reinterpret_cast<JniWrappedCallback*>(callbackPtr);
  if (isRepeating) {
    std::get<JniRepeatingWrappedCallback2Type>(*wrapped).Run(j_result1,
                                                             j_result2);
  } else {
    std::move(std::get<JniOnceWrappedCallback2Type>(*wrapped))
        .Run(j_result1, j_result2);
    delete wrapped;
  }
}

static void JNI_JniCallbackImpl_Destroy(bool /*isRepeating*/,
                                        int64_t callbackPtr) {
  auto* wrapped = reinterpret_cast<JniWrappedCallback*>(callbackPtr);
  // Call Reset to ensure all accidental use-after-frees fail loudly.
  std::visit([](auto& callback) { callback.Reset(); }, *wrapped);
  delete wrapped;
}

}  // namespace android
}  // namespace base

DEFINE_JNI(Callback)
DEFINE_JNI(JniCallbackImpl)
