// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CONTENT_RELATIONSHIP_VERIFICATION_ORIGIN_VERIFIER_H_
#define COMPONENTS_CONTENT_RELATIONSHIP_VERIFICATION_ORIGIN_VERIFIER_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "components/content_relationship_verification/android/jni_headers/OriginVerifier_shared_jni.h"
#include "net/url_request/url_request_context_getter.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}  // namespace content

namespace content_relationship_verification {
enum class RelationshipCheckResult;
class DigitalAssetLinksHandler;
}  // namespace content_relationship_verification

// JNI bridge for OriginVerifier.java
class OriginVerifier {
 public:
  OriginVerifier(
      jni_zero::JavaRef<JOriginVerifier> obj,
      jni_zero::JavaRef<JBrowserContextHandle> jbrowser_context_handle);

  OriginVerifier(const OriginVerifier&) = delete;
  OriginVerifier& operator=(const OriginVerifier&) = delete;

  ~OriginVerifier();

  // Verify origin with the given parameters. No network requests can be made
  // if any string param is empty or `fingerprints` is nullopt.
  bool VerifyOrigin(const std::string& package_name,
                    std::optional<std::vector<std::string>>&& fingerprints,
                    std::string&& origin,
                    const std::string& relationship,
                    content::WebContents* web_contents);

  static jni_zero::JniUniquePtr<OriginVerifier> Init(
      jni_zero::JavaRef<JOriginVerifier> obj,
      jni_zero::JavaRef<JBrowserContextHandle> jbrowser_context_handle);

  static void ClearBrowsingData();

 private:
  void OnRelationshipCheckComplete(
      std::unique_ptr<
          content_relationship_verification::DigitalAssetLinksHandler> handler,
      const std::string& origin,
      content_relationship_verification::RelationshipCheckResult result);

  scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory_;

  jni_zero::ScopedJavaGlobalRef<JOriginVerifier> jobject_;

  base::WeakPtrFactory<OriginVerifier> weak_ptr_factory_{this};
};

#endif  // COMPONENTS_CONTENT_RELATIONSHIP_VERIFICATION_ORIGIN_VERIFIER_H_
