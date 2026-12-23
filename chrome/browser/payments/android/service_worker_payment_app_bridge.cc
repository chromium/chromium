// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <set>
#include <string>
#include <utility>
#include <vector>

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/numerics/safe_conversions.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/webdata_services/web_data_service_factory.h"
#include "components/payments/content/android/payment_handler_host.h"
#include "components/payments/content/payment_event_response_util.h"
#include "components/payments/content/payment_handler_host.h"
#include "components/payments/content/service_worker_payment_app_finder.h"
#include "components/payments/core/web_payments_web_data_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/installed_payment_apps_finder.h"
#include "content/public/browser/payment_app_provider.h"
#include "content/public/browser/payment_app_provider_util.h"
#include "content/public/browser/web_contents.h"
#include "services/metrics/public/cpp/ukm_recorder.h"
#include "third_party/blink/public/mojom/payments/payment_app.mojom.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/android/java_bitmap.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"
#include "url/origin.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/android/chrome_jni_headers/ServiceWorkerPaymentAppBridge_jni.h"

namespace {

using ::jni_zero::AttachCurrentThread;
using ::jni_zero::JavaRef;
using ::jni_zero::ScopedJavaGlobalRef;
using ::jni_zero::ScopedJavaLocalRef;
using ::payments::mojom::BasicCardNetwork;
using ::payments::mojom::CanMakePaymentEventData;
using ::payments::mojom::CanMakePaymentEventDataPtr;
using ::payments::mojom::PaymentCurrencyAmount;
using ::payments::mojom::PaymentDetailsModifier;
using ::payments::mojom::PaymentDetailsModifierPtr;
using ::payments::mojom::PaymentItem;
using ::payments::mojom::PaymentMethodData;
using ::payments::mojom::PaymentMethodDataPtr;
using ::payments::mojom::PaymentOptions;
using ::payments::mojom::PaymentOptionsPtr;
using ::payments::mojom::PaymentRequestEventData;
using ::payments::mojom::PaymentRequestEventDataPtr;
using ::payments::mojom::PaymentShippingOption;
using ::payments::mojom::PaymentShippingOptionPtr;
using ::payments::mojom::PaymentShippingType;

using JHasPaymentAppsCallback =
    JServiceWorkerPaymentAppBridge_HasServiceWorkerPaymentAppsCallback;
using JGetPaymentAppsInfoCallback =
    JServiceWorkerPaymentAppBridge_GetServiceWorkerPaymentAppsInfoCallback;

void OnHasServiceWorkerPaymentAppsResponse(
    JavaRef<JHasPaymentAppsCallback> jcallback,
    content::InstalledPaymentAppsFinder::PaymentApps apps) {
  JNIEnv* env = AttachCurrentThread();

  ServiceWorkerPaymentAppBridgeJni::onHasServiceWorkerPaymentApps(
      env, jcallback, apps.size() > 0);
}

void OnGetServiceWorkerPaymentAppsInfo(
    JavaRef<JGetPaymentAppsInfoCallback> jcallback,
    content::InstalledPaymentAppsFinder::PaymentApps apps) {
  JNIEnv* env = AttachCurrentThread();

  ScopedJavaLocalRef<JMap<jstring, JPair<jstring, JBitmap>>> jappsInfo =
      ServiceWorkerPaymentAppBridgeJni::createPaymentAppsInfo(env);

  for (const auto& app_info : apps) {
    ServiceWorkerPaymentAppBridgeJni::addPaymentAppInfo(
        env, jappsInfo, app_info.second->scope.GetHost(), app_info.second->name,
        app_info.second->icon == nullptr
            ? nullptr
            : gfx::ConvertToJavaBitmap(*app_info.second->icon));
  }

  ServiceWorkerPaymentAppBridgeJni::onGetServiceWorkerPaymentAppsInfo(
      env, jcallback, jappsInfo);
}

}  // namespace

static void JNI_ServiceWorkerPaymentAppBridge_HasServiceWorkerPaymentApps(
    Profile* profile,
    JavaRef<JHasPaymentAppsCallback> jcallback) {
  // Checks whether there is a installed service worker payment app through
  // GetAllPaymentApps.
  content::InstalledPaymentAppsFinder::GetInstance(profile)->GetAllPaymentApps(
      base::BindOnce(&OnHasServiceWorkerPaymentAppsResponse,
                     ScopedJavaGlobalRef<JHasPaymentAppsCallback>(jcallback)));
}

static void JNI_ServiceWorkerPaymentAppBridge_GetServiceWorkerPaymentAppsInfo(
    Profile* profile,
    JavaRef<JGetPaymentAppsInfoCallback> jcallback) {
  content::InstalledPaymentAppsFinder::GetInstance(profile)->GetAllPaymentApps(
      base::BindOnce(
          &OnGetServiceWorkerPaymentAppsInfo,
          ScopedJavaGlobalRef<JGetPaymentAppsInfoCallback>(jcallback)));
}

static void JNI_ServiceWorkerPaymentAppBridge_OnClosingPaymentAppWindow(
    content::WebContents* payment_request_web_contents,
    int32_t reason) {
  CHECK(payment_request_web_contents,
        base::NotFatalUntil::M162);  // Verified in Java before invoking
                                     // this function.
  content::PaymentAppProvider::GetOrCreateForWebContents(
      payment_request_web_contents)
      ->OnClosingOpenedWindow(
          static_cast<payments::mojom::PaymentEventResponseType>(reason));
}

static void JNI_ServiceWorkerPaymentAppBridge_OnOpeningPaymentAppWindow(
    content::WebContents* payment_request_web_contents,
    content::WebContents* payment_handler_web_contents) {
  CHECK(payment_request_web_contents,
        base::NotFatalUntil::M162);  // Verified in Java before invoking
                                     // this function.
  CHECK(payment_handler_web_contents,
        base::NotFatalUntil::M162);  // Verified in Java before invoking
                                     // this function.
  content::PaymentAppProvider::GetOrCreateForWebContents(
      payment_request_web_contents)
      ->SetOpenedWindow(payment_handler_web_contents);
}

static int64_t
JNI_ServiceWorkerPaymentAppBridge_GetSourceIdForPaymentAppFromScope(
    const GURL& scope) {
  // At this point we know that the payment handler window is open for the
  // payment app associated with this scope. Since this getter is called inside
  // PaymentApp::getUkmSourceId() function which in turn gets called for the
  // invoked app inside
  // ChromePaymentRequestService::openPaymentHandlerWindowInternal.
  return content::PaymentAppProviderUtil::GetSourceIdForPaymentAppFromScope(
      scope.DeprecatedGetOriginAsURL());
}

DEFINE_JNI(ServiceWorkerPaymentAppBridge)
