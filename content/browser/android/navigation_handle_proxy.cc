// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/android/navigation_handle_proxy.h"

#include "base/android/jni_android.h"
#include "base/android/jni_string.h"
#include "base/android/scoped_java_ref.h"
#include "base/containers/flat_map.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_client.h"
#include "net/http/http_response_headers.h"
#include "third_party/blink/public/mojom/loader/referrer.mojom.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "content/public/android/content_jni_headers/NavigationHandle_jni.h"

using base::android::AttachCurrentThread;
using base::android::JavaRef;

namespace content {

namespace {

// Flattens the response headers of `navigation_handle` into a map. Headers
// that appear multiple times are combined into a single comma separated
// value. Returns an empty map if the response headers haven't been received
// yet.
//
// Note: `Set-Cookie` headers are handled directly by the network service and
// are not present in NavigationHandle's response headers, so we do not need to
// worry about comma-separating multiple cookie headers.
base::flat_map<std::string, std::string> GetResponseHeadersMap(
    NavigationHandle* navigation_handle) {
  base::flat_map<std::string, std::string> response_headers;
  const net::HttpResponseHeaders* headers =
      navigation_handle->GetResponseHeaders();
  if (!headers) {
    return response_headers;
  }

  size_t headers_iterator = 0;
  std::string header_name, header_value;
  while (headers->EnumerateHeaderLines(&headers_iterator, &header_name,
                                       &header_value)) {
    auto it = response_headers.find(header_name);
    if (it == response_headers.end()) {
      response_headers[header_name] = header_value;
    } else if (!header_value.empty()) {
      if (!it->second.empty()) {
        it->second += ", ";
      }
      it->second += header_value;
    }
  }
  return response_headers;
}

// Returns the HTTP status code of the response of `navigation_handle`, or 0 if
// the response headers haven't been received yet.
int GetResponseCode(NavigationHandle* navigation_handle) {
  const net::HttpResponseHeaders* headers =
      navigation_handle->GetResponseHeaders();
  return headers ? headers->response_code() : 0;
}

}  // namespace

NavigationHandleProxy::NavigationHandleProxy(
    NavigationHandle* cpp_navigation_handle)
    : cpp_navigation_handle_(cpp_navigation_handle) {
  JNIEnv* env = AttachCurrentThread();

  java_navigation_handle_ = Java_NavigationHandle_Constructor(
      env, jni_zero::MakeRaw(cpp_navigation_handle),
      url::GURLAndroid::FromNativeGURL(env, cpp_navigation_handle_->GetURL()),
      cpp_navigation_handle_->IsRendererInitiated(),
      cpp_navigation_handle_->GetReloadType() != content::ReloadType::NONE,
      cpp_navigation_handle_->IsHistory(),
      cpp_navigation_handle_->IsHistory() &&
          cpp_navigation_handle_->GetNavigationEntryOffset() < 0,
      cpp_navigation_handle_->IsHistory() &&
          cpp_navigation_handle_->GetNavigationEntryOffset() > 0,
      cpp_navigation_handle_->GetRestoreType() ==
          content::RestoreType::kRestored);
}

void NavigationHandleProxy::DidStart() {
  JNIEnv* env = AttachCurrentThread();

  // Set all these methods on the Java side over JNI with a new JNI method.
  Java_NavigationHandle_didStart(
      env, java_navigation_handle_,
      url::GURLAndroid::FromNativeGURL(
          env, cpp_navigation_handle_->GetReferrer().url),
      static_cast<jint>(cpp_navigation_handle_->GetReferrer().policy),
      url::GURLAndroid::FromNativeGURL(
          env, cpp_navigation_handle_->GetBaseURLForDataURL()),
      cpp_navigation_handle_->IsInPrimaryMainFrame(),
      cpp_navigation_handle_->IsSameDocument(),
      cpp_navigation_handle_->GetInitiatorOrigin()
          ? cpp_navigation_handle_->GetInitiatorOrigin()->ToJavaObject(env)
          : nullptr,
      cpp_navigation_handle_->GetPageTransition(),
      cpp_navigation_handle_->IsPost(),
      cpp_navigation_handle_->HasUserGesture(),
      cpp_navigation_handle_->WasServerRedirect(),
      cpp_navigation_handle_->IsExternalProtocol(),
      cpp_navigation_handle_->GetNavigationId(),
      cpp_navigation_handle_->IsPageActivation(),
      cpp_navigation_handle_->IsPdf(),
      base::android::ConvertUTF8ToJavaString(env, GetMimeType()),
      cpp_navigation_handle_->NavigationStart().ToUptimeMillis(),
      cpp_navigation_handle_->GetWebContents()->GetJavaWebContents());
}

void NavigationHandleProxy::DidRedirect() {
  JNIEnv* env = AttachCurrentThread();
  Java_NavigationHandle_didRedirect(
      env, java_navigation_handle_, cpp_navigation_handle_->GetURL(),
      cpp_navigation_handle_->IsExternalProtocol(),
      cpp_navigation_handle_->GetReferrer().url,
      static_cast<jint>(cpp_navigation_handle_->GetReferrer().policy),
      GetResponseHeadersMap(cpp_navigation_handle_),
      GetResponseCode(cpp_navigation_handle_));
}

void NavigationHandleProxy::DidFinish() {
  JNIEnv* env = AttachCurrentThread();
  // Matches logic in
  // components/navigation_interception/navigation_params_android.cc
  const GURL& gurl = cpp_navigation_handle_->GetBaseURLForDataURL().is_empty()
                         ? cpp_navigation_handle_->GetURL()
                         : cpp_navigation_handle_->GetBaseURLForDataURL();

  bool is_primary_main_frame_fragment_navigation =
      cpp_navigation_handle_->IsInPrimaryMainFrame() &&
      cpp_navigation_handle_->IsSameDocument();

  if (is_primary_main_frame_fragment_navigation &&
      cpp_navigation_handle_->HasCommitted()) {
    // See http://crbug.com/251330 for why it's determined this way.
    bool urls_same_ignoring_fragment =
        cpp_navigation_handle_->GetURL().EqualsIgnoringRef(
            cpp_navigation_handle_->GetPreviousPrimaryMainFrameURL());
    is_primary_main_frame_fragment_navigation = urls_same_ignoring_fragment;
  }

  bool is_valid_search_form_url =
      cpp_navigation_handle_->GetSearchableFormURL() != ""
          ? cpp_navigation_handle_->GetSearchableFormURL().is_valid()
          : false;

  bool is_same_origin = cpp_navigation_handle_->HasCommitted()
                            ? cpp_navigation_handle_->IsSameOrigin()
                            : false;

  Java_NavigationHandle_didFinish(
      env, java_navigation_handle_, gurl, cpp_navigation_handle_->IsErrorPage(),
      cpp_navigation_handle_->HasCommitted(),
      is_primary_main_frame_fragment_navigation,
      cpp_navigation_handle_->IsDownload(), is_valid_search_form_url,
      cpp_navigation_handle_->GetPageTransition(),
      cpp_navigation_handle_->GetNetErrorCode(),
      net::ErrorToString(cpp_navigation_handle_->GetNetErrorCode()),
      GetResponseCode(cpp_navigation_handle_),
      cpp_navigation_handle_->IsExternalProtocol(),
      cpp_navigation_handle_->IsPdf(), GetMimeType(),
      cpp_navigation_handle_->GetWebContents()->GetPrimaryPage().GetJavaPage(),
      is_same_origin, GetResponseHeadersMap(cpp_navigation_handle_),
      cpp_navigation_handle_->GetIgnoredDuplicateNavigationCount());
}

NavigationHandleProxy::~NavigationHandleProxy() {
  JNIEnv* env = AttachCurrentThread();
  Java_NavigationHandle_release(env, java_navigation_handle_);
}

std::string NavigationHandleProxy::GetMimeType() const {
  std::string mime_type;
  if (cpp_navigation_handle_->GetResponseHeaders()) {
    cpp_navigation_handle_->GetResponseHeaders()->GetMimeType(&mime_type);
  }
  return mime_type;
}

}  // namespace content

DEFINE_JNI(NavigationHandle)
