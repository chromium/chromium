// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_ANDROID_JAVA_GIN_JAVA_BOUND_OBJECT_H_
#define CONTENT_BROWSER_ANDROID_JAVA_GIN_JAVA_BOUND_OBJECT_H_

#include <stddef.h>
#include <stdint.h>

#include <map>
#include <memory>
#include <set>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/memory/ref_counted.h"
#include "components/origin_matcher/origin_matcher.h"
#include "content/browser/android/java/java_method.h"
#include "content/common/content_export.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/origin.h"

namespace content {

class CONTENT_EXPORT GinJavaBoundObject
    : public base::RefCountedThreadSafe<GinJavaBoundObject> {
 public:
  typedef int32_t ObjectID;
  using OriginMatcherRef =
      scoped_refptr<const base::RefCountedData<origin_matcher::OriginMatcher>>;
  using OriginMatcherSet = base::flat_set<OriginMatcherRef>;

  // Create a bound object for an object injected as a bound global variable.
  static GinJavaBoundObject* CreateNamed(
      const jni_zero::ScopedJavaGlobalWeakRef<jobject>& ref,
      jni_zero::JavaRef<jclass> safe_annotation_clazz,
      OriginMatcherRef matcher);
  // Create a bound object for a function return value.
  static GinJavaBoundObject* CreateTransient(
      const jni_zero::ScopedJavaGlobalWeakRef<jobject>& ref,
      jni_zero::JavaRef<jclass> safe_annotation_clazz,
      const blink::DocumentToken& holder,
      url::Origin origin);

  // The following methods can be called on any thread.
  jni_zero::ScopedJavaGlobalWeakRef<jobject>& GetWeakRef() { return ref_; }
  jni_zero::ScopedJavaLocalRef<jobject> GetLocalRef(JNIEnv* env) const {
    return ref_.get(env);
  }

  // The following methods access reference-count and origin-matcher state
  // shared between the UI thread and the background thread, and must only be
  // called while holding GinJavaBridgeDispatcherHost::objects_lock_.

  // Returns true if this object is currently registered under at least one
  // name.
  bool IsNamed() const { return !named_matchers_.empty(); }
  void AddName(OriginMatcherRef matcher);
  void RemoveName(const OriginMatcherRef& matcher);
  bool HasHolders() const { return !holders_.empty(); }
  void AddHolder(const blink::DocumentToken& holder) {
    holders_.insert(holder);
  }
  void RemoveHolder(const blink::DocumentToken& holder);
  // Authorize `origin` to access this object when returned by a Java method
  // without a registered global name.
  void AddTransientOrigin(const url::Origin& origin);
  // Replaces `old_origin` with `new_origin` in the transient origin set if
  // present. `old_origin` must be a unique opaque origin with no precursor
  // tuple so replacing it cannot affect any other surviving context. Used for
  // legacy SDK <= M WebViews (`reuse_global_for_unowned_main_frame`) when an
  // initial empty main frame's DOMWindow is reused across its first navigation.
  void ReplaceTransientOrigin(const url::Origin& old_origin,
                              const url::Origin& new_origin);
  // Returns true if `origin` matches any active origin matcher on this object,
  // is an authorized transient origin, or (when `include_removed` is true)
  // matches any matcher that was previously removed via RemoveName().
  bool IsAllowedForOrigin(const url::Origin& origin,
                          bool include_removed = false) const;

  // The following methods are called on the background thread.
  std::set<std::string> GetMethodNames();
  bool HasMethod(const std::string& method_name);
  const JavaMethod* FindMethod(const std::string& method_name,
                               size_t num_parameters);
  bool IsObjectGetClassMethod(const JavaMethod* method);
  const jni_zero::JavaRef<jclass>& GetSafeAnnotationClass();
  jni_zero::ScopedJavaLocalRef<jclass> GetLocalClassRef(JNIEnv* env);

 private:
  friend class base::RefCountedThreadSafe<GinJavaBoundObject>;

  GinJavaBoundObject(const jni_zero::ScopedJavaGlobalWeakRef<jobject>& ref,
                     jni_zero::JavaRef<jclass> safe_annotation_clazz,
                     OriginMatcherRef matcher);
  GinJavaBoundObject(const jni_zero::ScopedJavaGlobalWeakRef<jobject>& ref,
                     jni_zero::JavaRef<jclass> safe_annotation_clazz,
                     const std::set<blink::DocumentToken>& holders,
                     url::Origin transient_origin);
  ~GinJavaBoundObject();

  // The following methods are called on the background thread.
  void EnsureMethodsAreSetUp();

  jni_zero::ScopedJavaGlobalWeakRef<jobject> ref_;

  // An object must be kept in retained_object_set_ either if it has
  // names (`!named_matchers_.empty()`) or if it has a non-empty `holders_` set.
  std::set<blink::DocumentToken> holders_;
  // One entry per active name under which this Java object is registered (the
  // same Java object may be registered under multiple names).
  std::vector<OriginMatcherRef> named_matchers_;
  std::set<url::Origin> transient_origins_;
  OriginMatcherSet removed_named_matchers_;

  // The following fields are accessed on the background thread.
  using JavaMethodMap = std::multimap<std::string, std::unique_ptr<JavaMethod>>;
  JavaMethodMap methods_;
  bool are_methods_set_up_;
  jni_zero::ScopedJavaGlobalRef<jclass> safe_annotation_clazz_;
};

}  // namespace content

#endif  // CONTENT_BROWSER_ANDROID_JAVA_GIN_JAVA_BOUND_OBJECT_H_
