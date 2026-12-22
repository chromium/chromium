// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAYMENTS_CONTENT_ANDROID_PAYMENT_MANIFEST_DOWNLOADER_ANDROID_H_
#define COMPONENTS_PAYMENTS_CONTENT_ANDROID_PAYMENT_MANIFEST_DOWNLOADER_ANDROID_H_

#include <jni.h>

#include <memory>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "components/payments/content/android/jni_headers/PaymentManifestDownloader_shared_jni.h"
#include "components/payments/content/payment_manifest_downloader.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WeakDocumentPtr;
}  // namespace content

namespace network {
class SharedURLLoaderFactory;
}

namespace payments {

class CSPChecker;
class ErrorLogger;

// Android wrapper for the payment manifest downloader.
class PaymentManifestDownloaderAndroid {
 public:
  PaymentManifestDownloaderAndroid(
      std::unique_ptr<ErrorLogger> log,
      base::WeakPtr<CSPChecker> csp_checker,
      scoped_refptr<network::SharedURLLoaderFactory> url_loader_factory,
      content::WeakDocumentPtr initiator_document);

  PaymentManifestDownloaderAndroid(const PaymentManifestDownloaderAndroid&) =
      delete;
  PaymentManifestDownloaderAndroid& operator=(
      const PaymentManifestDownloaderAndroid&) = delete;

  ~PaymentManifestDownloaderAndroid();

  void DownloadPaymentMethodManifest(
      JNIEnv* env,
      jni_zero::JavaRef<JOrigin> jmerchant_origin,
      jni_zero::JavaRef<JGURL> jurl,
      jni_zero::JavaRef<JPaymentManifestDownloader_ManifestDownloadCallback>
          jcallback);

  void DownloadWebAppManifest(
      JNIEnv* env,
      jni_zero::JavaRef<JOrigin> jpayment_method_manifest_origin,
      jni_zero::JavaRef<JGURL> jurl,
      jni_zero::JavaRef<JPaymentManifestDownloader_ManifestDownloadCallback>
          jcallback);

 private:
  PaymentManifestDownloader downloader_;
};

}  // namespace payments

#endif  // COMPONENTS_PAYMENTS_CONTENT_ANDROID_PAYMENT_MANIFEST_DOWNLOADER_ANDROID_H_
