// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CONTENT_RELATIONSHIP_VERIFICATION_ORIGIN_VERIFIER_H_
#define COMPONENTS_CONTENT_RELATIONSHIP_VERIFICATION_ORIGIN_VERIFIER_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "content/public/android/content_public_browser_jni/BrowserContextHandle_shared_jni.h"
#include "content/public/android/content_public_browser_jni/WebContents_shared_jni.h"
#include "net/url_request/url_request_context_getter.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content_relationship_verification {
enum class RelationshipCheckResult;
class DigitalAssetLinksHandler;
}  // namespace content_relationship_verification

// JNI bridge for OriginVerifier.java
class OriginVerifier {
 public:
  OriginVerifier(
      JNIEnv* env,
      jni_zero::JavaRef<jobject> obj,
      jni_zero::JavaRef<JBrowserContextHandle> jbrowser_context_handle);

  OriginVerifier(const OriginVerifier&) = delete;
  OriginVerifier& operator=(const OriginVerifier&) = delete;

  ~OriginVerifier();

  // Verify origin with the given parameters. No network requests can be made
  // if the params are null.
  bool VerifyOrigin(JNIEnv* env,
                    jni_zero::JavaRef<jstring> j_package_name,
                    jni_zero::JavaRef<JArray<jstring>> j_fingerprints,
                    jni_zero::JavaRef<jstring> j_origin,
                    jni_zero::JavaRef<jstring> j_relationship,
                    jni_zero::JavaRef<JWebContents> jweb_contents);

  static jni_zero::JniUniquePtr<OriginVerifier> Init(
      JNIEnv* env,
      jni_zero::JavaRef<jobject> obj,
      jni_zero::JavaRef<JBrowserContextHandle> jbrowser_context_handle);

  static void ClearBrowsingData();

 private:
  void OnRelationshipCheckComplete(
      std::unique_ptr<
          content_relationship_verification::DigitalAssetLinksHandler> handler,
      const std::string& origin,
      content_relationship_verification::RelationshipCheckResult result);

  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;

  jni_zero::ScopedJavaGlobalRef<jobject> jobject_;

  base::WeakPtrFactory<OriginVerifier> weak_ptr_factory_{this};
};

#endif  // COMPONENTS_CONTENT_RELATIONSHIP_VERIFICATION_ORIGIN_VERIFIER_H_
