// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/content_relationship_verification/origin_verifier.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "components/content_relationship_verification/digital_asset_links_handler.h"
#include "content/public/browser/android/browser_context_handle.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/web_contents.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "third_party/jni_zero/default_conversions.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"
#include "url/origin.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/content_relationship_verification/android/jni_headers/OriginVerifier_jni.h"

using content_relationship_verification::RelationshipCheckResult;
using jni_zero::JavaRef;

OriginVerifier::OriginVerifier(
    JavaRef<JOriginVerifier> obj,
    JavaRef<JBrowserContextHandle> jbrowser_context_handle) {
  jobject_.Reset(obj);
  content::BrowserContext* context =
      content::BrowserContextFromJavaHandle(jbrowser_context_handle);
  DCHECK(context);
  url_loader_factory_ = context->GetDefaultStoragePartition()
                            ->GetURLLoaderFactoryForBrowserProcess();
}

OriginVerifier::~OriginVerifier() = default;

bool OriginVerifier::VerifyOrigin(
    const std::string& package_name,
    std::optional<std::vector<std::string>>&& fingerprints,
    std::string&& origin,
    const std::string& relationship,
    content::WebContents* web_contents) {
  // Java null strings convert to "" (e.g. an invalid relation in non-assert
  // builds), and none of these fields can validly be empty. `fingerprints`
  // remains optional so a null Java array is rejected instead of becoming an
  // empty vector, preserving the existing null-vs-empty distinction.
  if (package_name.empty() || !fingerprints || origin.empty() ||
      relationship.empty()) {
    return false;
  }

  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);

  auto asset_link_handler = std::make_unique<
      content_relationship_verification::DigitalAssetLinksHandler>(
      url_loader_factory_, web_contents);

  auto* asset_link_handler_ptr = asset_link_handler.get();

  // Compute `web_domain` before moving `origin` into the callback.
  url::Origin web_domain = url::Origin::Create(GURL(origin));
  return asset_link_handler_ptr->CheckDigitalAssetLinkRelationshipForAndroidApp(
      web_domain, relationship, std::move(*fingerprints), package_name,
      base::BindOnce(&OriginVerifier::OnRelationshipCheckComplete,
                     weak_ptr_factory_.GetWeakPtr(),
                     std::move(asset_link_handler), std::move(origin)));
}

void OriginVerifier::OnRelationshipCheckComplete(
    std::unique_ptr<content_relationship_verification::DigitalAssetLinksHandler>
        handler,
    const std::string& origin,
    RelationshipCheckResult result) {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  jobject_->onOriginVerificationResult(env, origin,
                                       static_cast<int32_t>(result));
}

// static
jni_zero::JniUniquePtr<OriginVerifier> OriginVerifier::Init(
    JavaRef<JOriginVerifier> obj,
    JavaRef<JBrowserContextHandle> jbrowser_context_handle) {
  return jni_zero::MakeUnique<OriginVerifier>(obj, jbrowser_context_handle);
}

static jni_zero::JniUniquePtr<OriginVerifier> JNI_OriginVerifier_Init(
    JavaRef<JOriginVerifier> obj,
    JavaRef<JBrowserContextHandle> jbrowser_context_handle) {
  return OriginVerifier::Init(obj, jbrowser_context_handle);
}

DEFINE_JNI(OriginVerifier)
