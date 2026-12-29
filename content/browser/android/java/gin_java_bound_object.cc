// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/android/java/gin_java_bound_object.h"

#include <algorithm>
#include <utility>

#include "base/check.h"
#include "content/browser/android/java/jni_reflect.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/origin.h"

using jni_zero::AttachCurrentThread;
using jni_zero::ScopedJavaLocalRef;

namespace content {

// static
GinJavaBoundObject* GinJavaBoundObject::CreateNamed(
    const jni_zero::ScopedJavaGlobalWeakRef<jobject>& ref,
    jni_zero::JavaRef<jclass> safe_annotation_clazz,
    OriginMatcherRef matcher) {
  return new GinJavaBoundObject(ref, safe_annotation_clazz, std::move(matcher));
}

// static
GinJavaBoundObject* GinJavaBoundObject::CreateTransient(
    const jni_zero::ScopedJavaGlobalWeakRef<jobject>& ref,
    jni_zero::JavaRef<jclass> safe_annotation_clazz,
    const blink::DocumentToken& holder,
    url::Origin origin) {
  std::set<blink::DocumentToken> holders;
  holders.insert(holder);
  return new GinJavaBoundObject(ref, safe_annotation_clazz, holders,
                                std::move(origin));
}

GinJavaBoundObject::GinJavaBoundObject(
    const jni_zero::ScopedJavaGlobalWeakRef<jobject>& ref,
    jni_zero::JavaRef<jclass> safe_annotation_clazz,
    OriginMatcherRef matcher)
    : ref_(ref),
      are_methods_set_up_(false),
      safe_annotation_clazz_(safe_annotation_clazz) {
  CHECK(matcher);
  named_matchers_.push_back(std::move(matcher));
}

GinJavaBoundObject::GinJavaBoundObject(
    const jni_zero::ScopedJavaGlobalWeakRef<jobject>& ref,
    jni_zero::JavaRef<jclass> safe_annotation_clazz,
    const std::set<blink::DocumentToken>& holders,
    url::Origin transient_origin)
    : ref_(ref),
      holders_(holders),
      transient_origins_{std::move(transient_origin)},
      are_methods_set_up_(false),
      safe_annotation_clazz_(safe_annotation_clazz) {}

GinJavaBoundObject::~GinJavaBoundObject() {
}

void GinJavaBoundObject::AddName(OriginMatcherRef matcher) {
  CHECK(matcher);
  named_matchers_.push_back(std::move(matcher));
}

void GinJavaBoundObject::RemoveName(const OriginMatcherRef& matcher) {
  CHECK(matcher);
  auto it = std::ranges::find(named_matchers_, matcher);
  if (it != named_matchers_.end()) {
    named_matchers_.erase(it);
  }
  removed_named_matchers_.insert(matcher);
}

void GinJavaBoundObject::RemoveHolder(const blink::DocumentToken& holder) {
  holders_.erase(holder);
  if (holders_.empty()) {
    transient_origins_.clear();
  }
}

void GinJavaBoundObject::AddTransientOrigin(const url::Origin& origin) {
  transient_origins_.insert(origin);
}

void GinJavaBoundObject::ReplaceTransientOrigin(const url::Origin& old_origin,
                                                const url::Origin& new_origin) {
  CHECK(old_origin.opaque() &&
        !old_origin.GetTupleOrPrecursorTupleIfOpaque().IsValid());
  if (transient_origins_.erase(old_origin) > 0) {
    transient_origins_.insert(new_origin);
  }
}

bool GinJavaBoundObject::IsAllowedForOrigin(const url::Origin& origin,
                                            bool include_removed) const {
  if (transient_origins_.contains(origin)) {
    return true;
  }
  auto matches_origin = [&origin](const OriginMatcherRef& matcher_ref) {
    return matcher_ref->data.Matches(origin);
  };
  return std::ranges::any_of(named_matchers_, matches_origin) ||
         (include_removed &&
          std::ranges::any_of(removed_named_matchers_, matches_origin));
}

std::set<std::string> GinJavaBoundObject::GetMethodNames() {
  EnsureMethodsAreSetUp();
  std::set<std::string> result;
  for (JavaMethodMap::const_iterator it = methods_.begin();
       it != methods_.end(); ++it) {
    result.insert(it->first);
  }
  return result;
}

bool GinJavaBoundObject::HasMethod(const std::string& method_name) {
  EnsureMethodsAreSetUp();
  return methods_.contains(method_name);
}

const JavaMethod* GinJavaBoundObject::FindMethod(const std::string& method_name,
                                                 size_t num_parameters) {
  EnsureMethodsAreSetUp();

  // Get all methods with the correct name.
  std::pair<JavaMethodMap::const_iterator, JavaMethodMap::const_iterator>
      iters = methods_.equal_range(method_name);
  if (iters.first == iters.second) {
    return NULL;
  }

  // LIVECONNECT_COMPLIANCE: We just take the first method with the correct
  // number of arguments, while the spec proposes using cost-based algorithm:
  // https://jdk6.java.net/plugin2/liveconnect/#OVERLOADED_METHODS
  for (JavaMethodMap::const_iterator iter = iters.first; iter != iters.second;
       ++iter) {
    if (iter->second->num_parameters() == num_parameters) {
      return iter->second.get();
    }
  }

  return NULL;
}

bool GinJavaBoundObject::IsObjectGetClassMethod(const JavaMethod* method) {
  static std::atomic<jmethodID> cached_method_id(nullptr);
  EnsureMethodsAreSetUp();
  // As java.lang.Object.getClass is declared to be final, it is sufficient to
  // compare methodIDs.
  JNIEnv* env = AttachCurrentThread();
  jmethodID get_class_method_id =
      jni_zero::MethodID::LazyGet<jni_zero::MethodID::TYPE_INSTANCE>(
          env, jni_zero::g_object_class, "getClass", "()Ljava/lang/Class;",
          &cached_method_id);
  return method->id() == get_class_method_id;
}

const jni_zero::JavaRef<jclass>& GinJavaBoundObject::GetSafeAnnotationClass() {
  return safe_annotation_clazz_;
}

ScopedJavaLocalRef<jclass> GinJavaBoundObject::GetLocalClassRef(JNIEnv* env) {
  ScopedJavaLocalRef<jobject> obj = GetLocalRef(env);
  if (obj.obj()) {
    // JavaRefBase<jobject> does not provide operator->(), so call JNI's
    // GetObjectClass() directly instead of Object.getClass().
    return jni_zero::AdoptRef(env, env->GetObjectClass(obj.obj()));
  } else {
    return ScopedJavaLocalRef<jclass>();
  }
}

void GinJavaBoundObject::EnsureMethodsAreSetUp() {
  if (are_methods_set_up_)
    return;
  are_methods_set_up_ = true;

  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<jclass> clazz = GetLocalClassRef(env);
  if (clazz.is_null()) {
    return;
  }

  ScopedJavaLocalRef<JArray<JMethod>> class_methods =
      GetClassMethods(env, clazz);
  jni_zero::JArrayView<JMethod> methods = class_methods.CreateView(env);
  // Java objects always have public methods.
  CHECK_GT(methods.length(), 0, base::NotFatalUntil::M159);

  for (ScopedJavaLocalRef<JMethod> java_method : methods) {
    if (!safe_annotation_clazz_.is_null()) {
      // JNI mirror types have a flat hierarchy, and `Method` extends
      // `AccessibleObject`.
      if (!IsAnnotationPresent(env, java_method.As<JAccessibleObject>(),
                               safe_annotation_clazz_)) {
        continue;
      }
    }

    std::unique_ptr<JavaMethod> method(new JavaMethod(java_method));
    methods_.insert(std::make_pair(method->name(), std::move(method)));
  }
}

}  // namespace content
