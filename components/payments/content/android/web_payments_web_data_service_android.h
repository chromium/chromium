// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAYMENTS_CONTENT_ANDROID_WEB_PAYMENTS_WEB_DATA_SERVICE_ANDROID_H_
#define COMPONENTS_PAYMENTS_CONTENT_ANDROID_WEB_PAYMENTS_WEB_DATA_SERVICE_ANDROID_H_

#include <map>
#include <memory>

#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "components/payments/content/android/jni_headers/WebPaymentsWebDataService_shared_jni.h"
#include "components/payments/core/web_payments_web_data_service.h"
#include "components/webdata/common/web_data_results.h"
#include "components/webdata/common/web_data_service_base.h"
#include "components/webdata/common/web_data_service_consumer.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content {
class WebContents;
}

namespace payments {

// Android wrapper of the WebPaymentsWebDataService which provides access
// from the Java layer.
class WebPaymentsWebDataServiceAndroid {
 public:
  WebPaymentsWebDataServiceAndroid(
      JNIEnv* env,
      jni_zero::JavaRef<JWebPaymentsWebDataService> obj,
      content::WebContents* web_contents);

  WebPaymentsWebDataServiceAndroid(const WebPaymentsWebDataServiceAndroid&) =
      delete;
  WebPaymentsWebDataServiceAndroid& operator=(
      const WebPaymentsWebDataServiceAndroid&) = delete;

  ~WebPaymentsWebDataServiceAndroid();

  // Destroys this object.
  void Destroy();

  // Adds the supported |japp_package_names| of the |jmethod_name| to the
  // cache.
  void AddPaymentMethodManifest(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jmethod_name,
      jni_zero::JavaRef<JArray<jstring>> japp_package_names);

  // Adds the web app |jmanifest_sections| for |jmethod_name|.
  void AddPaymentWebAppManifest(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jmethod_name,
      jni_zero::JavaRef<JArray<JWebAppManifestSection>> jmanifest_sections);

  // Gets the payment |jmethod_name|'s manifest asynchronously from the web data
  // service. Return true if the result will be returned through |jcallback|.
  bool GetPaymentMethodManifest(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jmethod_name,
      jni_zero::JavaRef<
          JWebPaymentsWebDataService_WebPaymentsWebDataServiceCallback>
          jcallback);

  // Gets the payment |japp_package_name|'s manifest for |jmethod_name|
  // asynchronously from the web data service. Return true if the result will be
  // returned through |jcallback|.
  bool GetPaymentWebAppManifest(
      JNIEnv* env,
      jni_zero::JavaRef<jstring> jmethod_name,
      jni_zero::JavaRef<jstring> japp_package_name,
      jni_zero::JavaRef<
          JWebPaymentsWebDataService_WebPaymentsWebDataServiceCallback>
          jcallback);

 private:
  void OnWebAppManifestRequestDone(
      jni_zero::ScopedJavaGlobalRef<
          JWebPaymentsWebDataService_WebPaymentsWebDataServiceCallback>
          jcallback,
      WebDataServiceBase::Handle h,
      std::unique_ptr<WDTypedResult> result);
  void OnPaymentMethodManifestRequestDone(
      jni_zero::ScopedJavaGlobalRef<
          JWebPaymentsWebDataService_WebPaymentsWebDataServiceCallback>
          jcallback,
      WebDataServiceBase::Handle h,
      std::unique_ptr<WDTypedResult> result);
  scoped_refptr<WebPaymentsWebDataService> GetWebPaymentsWebDataService();

  base::WeakPtr<content::WebContents> web_contents_;

  // Pointer to the java counterpart.
  jni_zero::ScopedJavaGlobalWeakRef<JWebPaymentsWebDataService> weak_java_obj_;

  base::WeakPtrFactory<WebPaymentsWebDataServiceAndroid> weak_ptr_factory_{
      this};
};

}  // namespace payments

#endif  // COMPONENTS_PAYMENTS_CONTENT_ANDROID_WEB_PAYMENTS_WEB_DATA_SERVICE_ANDROID_H_
