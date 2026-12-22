// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAYMENTS_CONTENT_ANDROID_CSP_CHECKER_ANDROID_H_
#define COMPONENTS_PAYMENTS_CONTENT_ANDROID_CSP_CHECKER_ANDROID_H_

#include <stdint.h>

#include <map>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "components/payments/content/android/jni_headers/CSPCheckerBridge_shared_jni.h"
#include "components/payments/core/csp_checker.h"
#include "third_party/jni_zero/jni_zero.h"

namespace payments {

// Forwarding calls to a Java implementation.
class CSPCheckerAndroid : public CSPChecker {
 public:
  explicit CSPCheckerAndroid(jni_zero::JavaRef<JCSPCheckerBridge> jbridge);
  ~CSPCheckerAndroid() override;

  CSPCheckerAndroid(const CSPCheckerAndroid&) = delete;
  CSPCheckerAndroid& operator=(const CSPCheckerAndroid&) = delete;

  // Message from Java to destroy this object.
  void Destroy();

  // Message from Java to return the result.
  void OnResult(int32_t result_id, bool result);

  // Convert a Java-owned CSPCheckerAndroid* pointer into a weak pointer.
  static base::WeakPtr<CSPCheckerAndroid> GetWeakPtr(
      int64_t native_csp_checker_android);

 private:
  // CSPChecker implementation.
  void AllowConnectToSource(
      const GURL& url,
      const GURL& url_before_redirects,
      bool did_follow_redirect,
      base::OnceCallback<void(bool)> result_callback) override;

  jni_zero::ScopedJavaGlobalRef<JCSPCheckerBridge> jbridge_;
  std::map<int, base::OnceCallback<void(bool)>> result_callbacks_;
  int callback_counter_ = 0;

  base::WeakPtrFactory<CSPCheckerAndroid> weak_ptr_factory_{this};
};

}  // namespace payments

#endif  // COMPONENTS_PAYMENTS_CONTENT_ANDROID_CSP_CHECKER_ANDROID_H_
