// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/service_tab_launcher.h"

#include <memory>

#include "base/android/jni_string.h"
#include "base/functional/callback.h"
#include "base/memory/singleton.h"
#include "base/notimplemented.h"
#include "chrome/browser/profiles/profile.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "url/android/gurl_android.h"
#include "url/origin.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/ServiceTabLauncher_jni.h"

using jni_zero::AttachCurrentThread;

// Called by Java when the WebContents instance for a request Id is available.
static void JNI_ServiceTabLauncher_OnWebContentsForRequestAvailable(
    int32_t request_id,
    content::WebContents* web_contents) {
  ServiceTabLauncher::GetInstance()->OnTabLaunched(request_id, web_contents);
}

// static
ServiceTabLauncher* ServiceTabLauncher::GetInstance() {
  return base::Singleton<ServiceTabLauncher>::get();
}

ServiceTabLauncher::ServiceTabLauncher() = default;

ServiceTabLauncher::~ServiceTabLauncher() = default;

void ServiceTabLauncher::LaunchTab(content::BrowserContext* browser_context,
                                   const content::OpenURLParams& params,
                                   TabLaunchedCallback callback) {
  ui::mojom::WindowOpenDisposition disposition = params.disposition;
  if (disposition != ui::mojom::WindowOpenDisposition::kNewWindow &&
      disposition != ui::mojom::WindowOpenDisposition::kNewPopup &&
      disposition != ui::mojom::WindowOpenDisposition::kNewForegroundTab &&
      disposition != ui::mojom::WindowOpenDisposition::kNewBackgroundTab) {
    // ServiceTabLauncher can currently only launch new tabs.
    NOTIMPLEMENTED();
    return;
  }

  JNIEnv* env = AttachCurrentThread();

  // IDMap requires a pointer, so we move |callback| into a heap pointer.
  int request_id = tab_launched_callbacks_.Add(
      std::make_unique<TabLaunchedCallback>(std::move(callback)));
  CHECK_GE(request_id, 1, base::NotFatalUntil::M161);

  Java_ServiceTabLauncher_launchTab(
      env, request_id, Profile::FromBrowserContext(browser_context), params.url,
      static_cast<int32_t>(disposition), params.referrer.url.spec(),
      static_cast<int32_t>(params.referrer.policy), params.extra_headers,
      nullptr, params.initiator_origin, params.is_renderer_initiated);
}

void ServiceTabLauncher::OnTabLaunched(int request_id,
                                       content::WebContents* web_contents) {
  TabLaunchedCallback* callback = tab_launched_callbacks_.Lookup(request_id);
  // TODO(crbug.com/41458698): The Lookup() can fail though we don't expect that
  // it should be able to. It would be nice if this was a DCHECK() instead.
  if (callback)
    std::move(*callback).Run(web_contents);
  tab_launched_callbacks_.Remove(request_id);
}

DEFINE_JNI(ServiceTabLauncher)
