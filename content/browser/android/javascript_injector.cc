// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/android/javascript_injector.h"

#include <string>
#include <vector>

#include "base/android/jni_string.h"
#include "base/memory/ptr_util.h"
#include "base/memory/scoped_refptr.h"
#include "components/origin_matcher/origin_matcher.h"
#include "content/browser/android/java/gin_java_bridge_dispatcher_host.h"
#include "content/browser/preloading/prerender/prerender_final_status.h"
#include "content/browser/preloading/prerender/prerender_host_registry.h"
#include "content/browser/web_contents/web_contents_impl.h"
#include "content/public/browser/web_contents.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/android/content_jni_headers/JavascriptInjectorImpl_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaLocalRef;

namespace content {

JavascriptInjector::JavascriptInjector(JNIEnv* env,
                                       JavaRef<JJavascriptInjectorImpl> obj,
                                       JavaRef<jobject> retained_objects,
                                       WebContents* web_contents)
    : WebContentsUserData<JavascriptInjector>(*web_contents),
      java_ref_(env, obj) {
  java_bridge_dispatcher_host_ =
      base::MakeRefCounted<GinJavaBridgeDispatcherHost>(web_contents,
                                                        retained_objects);
  web_contents->SetUserData(UserDataKey(), base::WrapUnique(this));
}

JavascriptInjector::~JavascriptInjector() {
  JNIEnv* env = AttachCurrentThread();
  ScopedJavaLocalRef<JJavascriptInjectorImpl> j_obj = java_ref_.get(env);
  if (j_obj.is_null())
    return;
  j_obj->onDestroy(env);
}

void JavascriptInjector::SetAllowInspection(bool allow) {
  CHECK(java_bridge_dispatcher_host_, base::NotFatalUntil::M159);
  java_bridge_dispatcher_host_->SetAllowObjectContentsInspection(allow);
}

void JavascriptInjector::AddInterface(JavaRef<jobject> object,
                                      const std::string& name,
                                      JavaRef<jclass> safe_annotation_clazz,
                                      origin_matcher::OriginMatcher matcher) {
  CHECK(java_bridge_dispatcher_host_, base::NotFatalUntil::M159);

  // If a new js object is added or removed when a page is in BFCache or
  // prerendered, the change won't apply after activating the page. To avoid
  // this behavior difference when these features are involved vs not,
  // evict all BFCached and prerendered pages so that we won't activate any
  // pages that don't have this object modified.
  // Same for RemoveInterface below.
  GetWebContents().GetController().GetBackForwardCache().Flush(
      content::BackForwardCache::NotRestoredReason::
          kWebViewJavaScriptObjectChanged);
  GetWebContentsImpl().GetPrerenderHostRegistry()->CancelAllHosts(
      PrerenderFinalStatus::kJavaScriptInterfaceAdded);

  java_bridge_dispatcher_host_->AddNamedObject(
      name, object, safe_annotation_clazz, std::move(matcher));
}

void JavascriptInjector::RemoveInterface(const std::string& name) {
  CHECK(java_bridge_dispatcher_host_, base::NotFatalUntil::M159);

  GetWebContents().GetController().GetBackForwardCache().Flush(
      content::BackForwardCache::NotRestoredReason::
          kWebViewJavaScriptObjectChanged);
  GetWebContentsImpl().GetPrerenderHostRegistry()->CancelAllHosts(
      PrerenderFinalStatus::kJavaScriptInterfaceRemoved);

  java_bridge_dispatcher_host_->RemoveNamedObject(name);
}

WebContentsImpl& JavascriptInjector::GetWebContentsImpl() {
  return static_cast<WebContentsImpl&>(GetWebContents());
}

static void JNI_JavascriptInjectorImpl_Init(
    JNIEnv* env,
    JavaRef<JJavascriptInjectorImpl> obj,
    WebContents* web_contents,
    JavaRef<jobject> retained_objects) {
  CHECK(web_contents) << "Should be created with a valid WebContents.";
  CHECK(!JavascriptInjector::FromWebContents(web_contents),
        base::NotFatalUntil::M159);

  // Owned by |web_contents|.
  new JavascriptInjector(env, obj, retained_objects, web_contents);
}

static void JNI_JavascriptInjectorImpl_SetAllowInspection(
    WebContents* web_contents,
    bool allow) {
  if (!web_contents) {
    return;
  }
  if (auto* injector = JavascriptInjector::FromWebContents(web_contents)) {
    injector->SetAllowInspection(allow);
  }
}

static void JNI_JavascriptInjectorImpl_AddInterface(
    WebContents* web_contents,
    JavaRef<jobject> object,
    const std::string& name,
    JavaRef<jclass> safe_annotation_clazz,
    origin_matcher::OriginMatcher matcher) {
  if (!web_contents) {
    return;
  }
  if (auto* injector = JavascriptInjector::FromWebContents(web_contents)) {
    injector->AddInterface(object, name, safe_annotation_clazz,
                           std::move(matcher));
  }
}

static void JNI_JavascriptInjectorImpl_RemoveInterface(
    WebContents* web_contents,
    const std::string& name) {
  if (!web_contents) {
    return;
  }
  if (auto* injector = JavascriptInjector::FromWebContents(web_contents)) {
    injector->RemoveInterface(name);
  }
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(JavascriptInjector);

}  // namespace content

DEFINE_JNI(JavascriptInjectorImpl)
