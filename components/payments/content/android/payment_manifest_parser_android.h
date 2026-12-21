// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAYMENTS_CONTENT_ANDROID_PAYMENT_MANIFEST_PARSER_ANDROID_H_
#define COMPONENTS_PAYMENTS_CONTENT_ANDROID_PAYMENT_MANIFEST_PARSER_ANDROID_H_

#include <jni.h>

#include <memory>

#include "components/payments/content/utility/payment_manifest_parser.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/url_jni_headers/GURL_shared_jni.h"

namespace payments {

class ErrorLogger;

// Android wrapper for parsing manifest contents.
class PaymentManifestParserAndroid {
 public:
  explicit PaymentManifestParserAndroid(std::unique_ptr<ErrorLogger> log);

  PaymentManifestParserAndroid(const PaymentManifestParserAndroid&) = delete;
  PaymentManifestParserAndroid& operator=(const PaymentManifestParserAndroid&) =
      delete;

  ~PaymentManifestParserAndroid();

  jni_zero::ScopedJavaLocalRef<jobject> ParsePaymentMethodManifest(
      JNIEnv* env,
      jni_zero::JavaRef<JGURL> jmanifest_url,
      jni_zero::JavaRef<jstring> jcontent);

  jni_zero::ScopedJavaLocalRef<jobjectArray> ParseWebAppManifest(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jcontent);

 private:
  PaymentManifestParser parser_;
};

}  // namespace payments

#endif  // COMPONENTS_PAYMENTS_CONTENT_ANDROID_PAYMENT_MANIFEST_PARSER_ANDROID_H_
