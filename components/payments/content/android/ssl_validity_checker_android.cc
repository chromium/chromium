// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/payments/content/ssl_validity_checker.h"

#include <string>

#include "base/android/jni_string.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/payments/content/android/jni_headers/SslValidityChecker_jni.h"

namespace payments {

// static
static std::string JNI_SslValidityChecker_GetInvalidSslCertificateErrorMessage(
    content::WebContents* web_contents) {
  // SslValidityChecker checks for null `web_contents` parameter.
  return SslValidityChecker::GetInvalidSslCertificateErrorMessage(web_contents);
}

// static
static bool JNI_SslValidityChecker_IsValidPageInPaymentHandlerWindow(
    content::WebContents* web_contents) {
  // SslValidityChecker checks for null `web_contents` parameter.
  return SslValidityChecker::IsValidPageInPaymentHandlerWindow(web_contents);
}

}  // namespace payments

DEFINE_JNI(SslValidityChecker)
