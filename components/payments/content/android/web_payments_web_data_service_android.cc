// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/payments/content/android/web_payments_web_data_service_android.h"

#include <string>
#include <utility>

#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/check_op.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/webdata/common/web_data_results.h"
#include "components/webdata_services/web_data_service_wrapper_factory.h"
#include "content/public/browser/web_contents.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/payments/content/android/jni_headers/WebPaymentsWebDataService_jni.h"

namespace payments {

WebPaymentsWebDataServiceAndroid::WebPaymentsWebDataServiceAndroid(
    JNIEnv* env,
    jni_zero::JavaRef<JWebPaymentsWebDataService> obj,
    content::WebContents* web_contents)
    : web_contents_(web_contents->GetWeakPtr()), weak_java_obj_(env, obj) {}

WebPaymentsWebDataServiceAndroid::~WebPaymentsWebDataServiceAndroid() = default;

void WebPaymentsWebDataServiceAndroid::Destroy() {
  delete this;
}

void WebPaymentsWebDataServiceAndroid::AddPaymentMethodManifest(
    JNIEnv* env,
    jni_zero::JavaRef<jstring> jmethod_name,
    jni_zero::JavaRef<JArray<jstring>> japps_package_names) {
  std::vector<std::string> apps_package_names;
  base::android::AppendJavaStringArrayToStringVector(env, japps_package_names,
                                                     &apps_package_names);

  scoped_refptr<payments::WebPaymentsWebDataService> web_data_service =
      GetWebPaymentsWebDataService();
  if (web_data_service == nullptr) {
    return;
  }

  web_data_service->AddPaymentMethodManifest(
      base::android::ConvertJavaStringToUTF8(jmethod_name),
      std::move(apps_package_names));
}

void WebPaymentsWebDataServiceAndroid::AddPaymentWebAppManifest(
    JNIEnv* env,
    jni_zero::JavaRef<jstring> jmethod_name,
    jni_zero::JavaRef<JArray<JWebAppManifestSection>> jmanifest_sections) {
  scoped_refptr<payments::WebPaymentsWebDataService> web_data_service =
      GetWebPaymentsWebDataService();
  if (web_data_service == nullptr) {
    return;
  }

  std::vector<WebAppManifestSection> manifest;

  for (auto jsection : jmanifest_sections.CreateView(env)) {
    WebAppManifestSection section;

    section.id = base::android::ConvertJavaStringToUTF8(
        WebPaymentsWebDataServiceJni::getIdFromSection(env, jsection));
    section.min_version = static_cast<int64_t>(
        WebPaymentsWebDataServiceJni::getMinVersionFromSection(env, jsection));

    jni_zero::ScopedJavaLocalRef<JArray<JArray<int8_t>>> jsection_fingerprints(
        WebPaymentsWebDataServiceJni::getFingerprintsFromSection(env,
                                                                 jsection));
    for (auto jfingerprint : jsection_fingerprints.CreateView(env)) {
      auto jfingerprint_view = jfingerprint.CreateViewCritical(env);
      section.fingerprints.emplace_back(jfingerprint_view.begin(),
                                        jfingerprint_view.end());
    }

    manifest.emplace_back(std::move(section));
  }

  web_data_service->AddPaymentWebAppManifest(
      base::android::ConvertJavaStringToUTF8(env, jmethod_name),
      std::move(manifest));
}

bool WebPaymentsWebDataServiceAndroid::GetPaymentMethodManifest(
    JNIEnv* env,
    jni_zero::JavaRef<jstring> jmethod_name,
    jni_zero::JavaRef<
        JWebPaymentsWebDataService_WebPaymentsWebDataServiceCallback>
        jcallback) {
  CHECK(jcallback);
  scoped_refptr<payments::WebPaymentsWebDataService> web_data_service =
      GetWebPaymentsWebDataService();
  if (web_data_service == nullptr) {
    return false;
  }

  web_data_service->GetPaymentMethodManifest(
      base::android::ConvertJavaStringToUTF8(env, jmethod_name),
      base::BindOnce(
          &WebPaymentsWebDataServiceAndroid::OnPaymentMethodManifestRequestDone,
          weak_ptr_factory_.GetWeakPtr(),
          jni_zero::ScopedJavaGlobalRef<
              JWebPaymentsWebDataService_WebPaymentsWebDataServiceCallback>(
              env, jcallback)));

  return true;
}

bool WebPaymentsWebDataServiceAndroid::GetPaymentWebAppManifest(
    JNIEnv* env,
    jni_zero::JavaRef<jstring> jmethod_name,
    jni_zero::JavaRef<jstring> japp_package_name,
    jni_zero::JavaRef<
        JWebPaymentsWebDataService_WebPaymentsWebDataServiceCallback>
        jcallback) {
  DCHECK(jcallback);
  scoped_refptr<payments::WebPaymentsWebDataService> web_data_service =
      GetWebPaymentsWebDataService();
  if (web_data_service == nullptr) {
    return false;
  }

  web_data_service->GetPaymentWebAppManifest(
      base::android::ConvertJavaStringToUTF8(env, jmethod_name),
      base::android::ConvertJavaStringToUTF8(env, japp_package_name),
      base::BindOnce(
          &WebPaymentsWebDataServiceAndroid::OnWebAppManifestRequestDone,
          weak_ptr_factory_.GetWeakPtr(),
          jni_zero::ScopedJavaGlobalRef<
              JWebPaymentsWebDataService_WebPaymentsWebDataServiceCallback>(
              env, jcallback)));

  return true;
}

void WebPaymentsWebDataServiceAndroid::OnWebAppManifestRequestDone(
    jni_zero::ScopedJavaGlobalRef<
        JWebPaymentsWebDataService_WebPaymentsWebDataServiceCallback> jcallback,
    WebDataServiceBase::Handle h,
    std::unique_ptr<WDTypedResult> result) {
  if (!result) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  if (weak_java_obj_.get(env).is_null()) {
    return;
  }

  DCHECK_EQ(result->GetType(), PAYMENT_WEB_APP_MANIFEST);
  const WDResult<std::vector<WebAppManifestSection>>* typed_result =
      static_cast<const WDResult<std::vector<WebAppManifestSection>>*>(
          result.get());
  const std::vector<WebAppManifestSection>* manifest =
      &(typed_result->GetValue());

  jni_zero::ScopedJavaLocalRef<JArray<JWebAppManifestSection>> jmanifest =
      WebPaymentsWebDataServiceJni::createManifest(env, manifest->size());

  for (size_t i = 0; i < manifest->size(); ++i) {
    const WebAppManifestSection& section = manifest->at(i);
    DCHECK_GE(100U, section.fingerprints.size());

    WebPaymentsWebDataServiceJni::addSectionToManifest(
        env, jmanifest, base::checked_cast<int>(i),
        base::android::ConvertUTF8ToJavaString(env, section.id),
        section.min_version,
        base::checked_cast<int>(section.fingerprints.size()));

    for (size_t j = 0; j < section.fingerprints.size(); ++j) {
      const std::vector<uint8_t>& fingerprint = section.fingerprints[j];
      WebPaymentsWebDataServiceJni::addFingerprintToSection(
          env, jmanifest, base::checked_cast<int>(i),
          base::checked_cast<int>(j),
          base::android::ToJavaByteArray(env, fingerprint));
    }
  }

  jcallback->onPaymentWebAppManifestFetched(env, jmanifest);
  // `this` is owned by Java (see `Destroy()`) and may be synchronously deleted.
}

void WebPaymentsWebDataServiceAndroid::OnPaymentMethodManifestRequestDone(
    jni_zero::ScopedJavaGlobalRef<
        JWebPaymentsWebDataService_WebPaymentsWebDataServiceCallback> jcallback,
    WebDataServiceBase::Handle h,
    std::unique_ptr<WDTypedResult> result) {
  if (!result) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  if (weak_java_obj_.get(env).is_null()) {
    return;
  }

  DCHECK_EQ(result->GetType(), PAYMENT_METHOD_MANIFEST);
  const WDResult<std::vector<std::string>>* typed_result =
      static_cast<const WDResult<std::vector<std::string>>*>(result.get());
  const std::vector<std::string>* web_apps_ids = &(typed_result->GetValue());

  jcallback->onPaymentMethodManifestFetched(
      env, base::android::ToJavaArrayOfStrings(env, *web_apps_ids));
  // `this` is owned by Java (see `Destroy()`) and may be synchronously deleted.
}

static int64_t JNI_WebPaymentsWebDataService_Init(
    JNIEnv* env,
    jni_zero::JavaRef<JWebPaymentsWebDataService> obj,
    jni_zero::JavaRef<JWebContents> jweb_contents) {
  auto* web_contents = content::WebContents::FromJavaWebContents(jweb_contents);
  if (!web_contents) {
    return 0;
  }

  WebPaymentsWebDataServiceAndroid* manifest_web_data_service_android =
      new WebPaymentsWebDataServiceAndroid(env, obj, web_contents);
  return reinterpret_cast<intptr_t>(manifest_web_data_service_android);
}

scoped_refptr<WebPaymentsWebDataService>
WebPaymentsWebDataServiceAndroid::GetWebPaymentsWebDataService() {
  if (!web_contents_ || !web_contents_->GetBrowserContext()) {
    return nullptr;
  }

  return webdata_services::WebDataServiceWrapperFactory::
      GetWebPaymentsWebDataServiceForBrowserContext(
          web_contents_->GetBrowserContext(),
          ServiceAccessType::EXPLICIT_ACCESS);
}

}  // namespace payments

DEFINE_JNI(WebPaymentsWebDataService)
