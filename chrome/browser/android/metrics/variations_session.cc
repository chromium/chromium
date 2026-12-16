// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/metrics/variations_session.h"

#include <utility>

#include "base/android/jni_string.h"
#include "base/functional/callback.h"
#include "base/no_destructor.h"
#include "chrome/browser/browser_process.h"
#include "components/variations/service/variations_service.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/VariationsSession_jni.h"

using base::android::JavaRef;

namespace {

// Tracks whether VariationsService::OnAppEnterForeground() has been called
// previously, in order to set the restrict mode param before the first call.
bool g_on_app_enter_foreground_called = false;

base::RepeatingClosureList& GetVariationsSessionStartedCallbacks() {
  static base::NoDestructor<base::RepeatingClosureList> callbacks;
  return *callbacks;
}

}  // namespace

namespace chrome::android {

bool IsVariationsSessionStarted() {
  return g_on_app_enter_foreground_called;
}

base::CallbackListSubscription RegisterVariationsSessionStartedCallback(
    base::RepeatingClosure callback) {
  return GetVariationsSessionStartedCallbacks().Add(std::move(callback));
}

void SetVariationsSessionStartedForTesting(bool started) {
  g_on_app_enter_foreground_called = started;
}

void NotifyVariationsSessionStartedForTesting() {
  g_on_app_enter_foreground_called = true;
  GetVariationsSessionStartedCallbacks().Notify();
}

}  // namespace chrome::android

static void JNI_VariationsSession_StartVariationsSession(
    JNIEnv* env,
    const std::string& restrict_mode) {
  CHECK(g_browser_process, base::NotFatalUntil::M161);

  variations::VariationsService* variations_service =
      g_browser_process->variations_service();
  // Triggers an OnAppEnterForeground on the VariationsService. This may fetch
  // a new seed.
  if (variations_service) {
    if (!restrict_mode.empty() && !g_on_app_enter_foreground_called)
      variations_service->SetRestrictMode(restrict_mode);
    variations_service->OnAppEnterForeground();
    const bool first_start = !g_on_app_enter_foreground_called;
    g_on_app_enter_foreground_called = true;
    if (first_start) {
      GetVariationsSessionStartedCallbacks().Notify();
    }
  }
}

static std::string JNI_VariationsSession_GetLatestCountry(JNIEnv* env) {
  std::string latest_country;

  variations::VariationsService* variations_service =
      g_browser_process->variations_service();
  if (variations_service) {
    latest_country = variations_service->GetLatestCountry();
  }

  return latest_country;
}

DEFINE_JNI(VariationsSession)
