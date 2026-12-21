// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_CONTENT_SETTINGS_ANDROID_COOKIE_CONTROLS_BRIDGE_H_
#define COMPONENTS_CONTENT_SETTINGS_ANDROID_COOKIE_CONTROLS_BRIDGE_H_

#include <optional>

#include "base/scoped_observation.h"
#include "components/content_settings/browser/ui/cookie_controls_controller.h"
#include "components/content_settings/browser/ui/cookie_controls_view.h"
#include "components/content_settings/core/common/cookie_controls_state.h"
#include "content/public/android/content_public_browser_jni/BrowserContextHandle_shared_jni.h"
#include "content/public/android/content_public_browser_jni/WebContents_shared_jni.h"
#include "third_party/jni_zero/jni_zero.h"

namespace content_settings {

// Communicates between CookieControlsController (C++ backend) and PageInfoView
// (Java UI).
class CookieControlsBridge : public CookieControlsObserver {
 public:
  // Creates a CookeControlsBridge for interaction with a
  // CookieControlsController.
  CookieControlsBridge(
      JNIEnv* env,
      jni_zero::JavaRef<jobject> obj,
      jni_zero::JavaRef<JWebContents> jweb_contents_android,
      jni_zero::JavaRef<JBrowserContextHandle> joriginal_browser_context_handle,
      bool is_incognito_branded);

  CookieControlsBridge(const CookieControlsBridge&) = delete;
  CookieControlsBridge& operator=(const CookieControlsBridge&) = delete;

  ~CookieControlsBridge() override;

  void UpdateWebContents(
      JNIEnv* env,
      jni_zero::JavaRef<JWebContents> jweb_contents_android,
      jni_zero::JavaRef<JBrowserContextHandle> joriginal_browser_context_handle,
      bool is_incognito_branded);

  void SetThirdPartyCookieBlockingEnabledForSite(JNIEnv* env,
                                                 bool block_cookies);

  void OnUiClosing(JNIEnv* env);

  // CookieControlsObserver:
  void OnStatusChanged(CookieControlsState controls_state,
                       CookieControlsEnforcement enforcement,
                       base::Time expiration) override;

 private:
  jni_zero::ScopedJavaGlobalRef<jobject> jobject_;
  CookieControlsState controls_state_ = CookieControlsState::kHidden;
  CookieControlsEnforcement enforcement_ =
      CookieControlsEnforcement::kNoEnforcement;
  std::optional<base::Time> expiration_;
  std::unique_ptr<CookieControlsController> controller_;
  base::ScopedObservation<CookieControlsController, CookieControlsObserver>
      observation_{this};
};

}  // namespace content_settings

#endif  // COMPONENTS_CONTENT_SETTINGS_ANDROID_COOKIE_CONTROLS_BRIDGE_H_
