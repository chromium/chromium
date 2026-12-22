// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/payments/content/android/payment_manifest_downloader_android.h"

#include <memory>
#include <utility>

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "components/payments/content/android/csp_checker_android.h"
#include "components/payments/content/developer_console_logger.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/storage_partition.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/web_contents.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"
#include "url/origin.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/payments/content/android/jni_headers/PaymentManifestDownloader_jni.h"

namespace payments {
namespace {

class DownloadCallback {
 public:
  explicit DownloadCallback(
      jni_zero::JavaRef<JPaymentManifestDownloader_ManifestDownloadCallback>
          jcallback)
      : jcallback_(jcallback) {}

  DownloadCallback(const DownloadCallback&) = delete;
  DownloadCallback& operator=(const DownloadCallback&) = delete;

  ~DownloadCallback() = default;

  void OnPaymentMethodManifestDownload(const GURL& url_after_redirects,
                                       const std::string& content,
                                       const std::string& error_message) {
    JNIEnv* env = jni_zero::AttachCurrentThread();

    if (content.empty()) {
      jcallback_->onManifestDownloadFailure(
          env, base::android::ConvertUTF8ToJavaString(env, error_message));
    } else {
      jcallback_->onPaymentMethodManifestDownloadSuccess(
          env, url::GURLAndroid::FromNativeGURL(env, url_after_redirects),
          url::Origin::Create(url_after_redirects).ToJavaObject(env),
          base::android::ConvertUTF8ToJavaString(env, content));
    }
  }

  void OnWebAppManifestDownload(const GURL& url_after_redirects,
                                const std::string& content,
                                const std::string& error_message) {
    JNIEnv* env = jni_zero::AttachCurrentThread();

    if (content.empty()) {
      jcallback_->onManifestDownloadFailure(
          env, base::android::ConvertUTF8ToJavaString(env, error_message));
    } else {
      jcallback_->onWebAppManifestDownloadSuccess(
          env, base::android::ConvertUTF8ToJavaString(env, content));
    }
  }

 private:
  jni_zero::ScopedJavaGlobalRef<
      JPaymentManifestDownloader_ManifestDownloadCallback>
      jcallback_;
};

}  // namespace

PaymentManifestDownloaderAndroid::PaymentManifestDownloaderAndroid(
    std::unique_ptr<ErrorLogger> log,
    base::WeakPtr<CSPChecker> csp_checker,
    scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
    content::WeakDocumentPtr initiator_document)
    : downloader_(std::move(log),
                  csp_checker,
                  url_loader_factory,
                  std::move(initiator_document)) {}

PaymentManifestDownloaderAndroid::~PaymentManifestDownloaderAndroid() = default;

void PaymentManifestDownloaderAndroid::DownloadPaymentMethodManifest(
    JNIEnv* env,
    jni_zero::JavaRef<JOrigin> jmerchant_origin,
    jni_zero::JavaRef<JGURL> jurl,
    jni_zero::JavaRef<JPaymentManifestDownloader_ManifestDownloadCallback>
        jcallback) {
  downloader_.DownloadPaymentMethodManifest(
      url::Origin::FromJavaObject(env, jmerchant_origin),
      url::GURLAndroid::ToNativeGURL(env, jurl),
      base::BindOnce(&DownloadCallback::OnPaymentMethodManifestDownload,
                     std::make_unique<DownloadCallback>(jcallback)));
}

void PaymentManifestDownloaderAndroid::DownloadWebAppManifest(
    JNIEnv* env,
    jni_zero::JavaRef<JOrigin> jpayment_method_manifest_origin,
    jni_zero::JavaRef<JGURL> jurl,
    jni_zero::JavaRef<JPaymentManifestDownloader_ManifestDownloadCallback>
        jcallback) {
  downloader_.DownloadWebAppManifest(
      url::Origin::FromJavaObject(env, jpayment_method_manifest_origin),
      url::GURLAndroid::ToNativeGURL(env, jurl),
      base::BindOnce(&DownloadCallback::OnWebAppManifestDownload,
                     std::make_unique<DownloadCallback>(jcallback)));
}

// Static free function declared and called directly from java.
// Caller owns the result. Returns nullptr on error.
static jni_zero::JniUniquePtr<PaymentManifestDownloaderAndroid>
JNI_PaymentManifestDownloader_Init(
    jni_zero::JavaRef<JWebContents> jweb_contents,
    jni_zero::JavaRef<JRenderFrameHost> jrender_frame_host,
    int64_t native_csp_checker_android) {
  if (!jweb_contents || !jrender_frame_host || !native_csp_checker_android) {
    return nullptr;
  }

  content::WebContents* web_contents =
      content::WebContents::FromJavaWebContents(jweb_contents);
  if (!web_contents) {
    return nullptr;
  }

  content::RenderFrameHost* render_frame_host =
      content::RenderFrameHost::FromJavaRenderFrameHost(jrender_frame_host);
  if (!render_frame_host) {
    return nullptr;
  }

  return jni_zero::MakeUnique<PaymentManifestDownloaderAndroid>(
      std::make_unique<DeveloperConsoleLogger>(web_contents),
      payments::CSPCheckerAndroid::GetWeakPtr(native_csp_checker_android),
      web_contents->GetBrowserContext()
          ->GetDefaultStoragePartition()
          ->GetURLLoaderFactoryForBrowserProcess(),
      render_frame_host->GetWeakDocumentPtr());
}

// Static free function declared and called directly from java.
static jni_zero::ScopedJavaLocalRef<JOrigin>
JNI_PaymentManifestDownloader_CreateOpaqueOriginForTest(JNIEnv* env) {
  return url::Origin().ToJavaObject(env);
}

}  // namespace payments

DEFINE_JNI(PaymentManifestDownloader)
