// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_WEBAPK_WEBAPK_HANDLER_DELEGATE_H_
#define CHROME_BROWSER_ANDROID_WEBAPK_WEBAPK_HANDLER_DELEGATE_H_

#include <stdint.h>

#include "base/functional/callback.h"
#include "chrome/android/chrome_jni_headers/WebApkHandlerDelegate_shared_jni.h"
#include "chrome/browser/android/webapk/webapk_info.h"
#include "third_party/jni_zero/jni_zero.h"

// Delegate for retrieving installed WebAPKs for display in WebUI.
class WebApkHandlerDelegate {
 public:
  using WebApkInfoCallback = base::RepeatingCallback<void(const WebApkInfo&)>;

  explicit WebApkHandlerDelegate(const WebApkInfoCallback& callback);

  WebApkHandlerDelegate(const WebApkHandlerDelegate&) = delete;
  WebApkHandlerDelegate& operator=(const WebApkHandlerDelegate&) = delete;

  ~WebApkHandlerDelegate();

  // Fetches information about each WebAPK.
  void RetrieveWebApks();

  // Called once for each installed WebAPK when RetrieveWebApks() is called.
  void OnWebApkInfoRetrieved(const std::string& jname,
                             const std::string& jshort_name,
                             const std::string& jpackage_name,
                             const std::string& jid,
                             const int32_t jshell_apk_version,
                             const int32_t jversion_code,
                             const std::string& juri,
                             const std::string& jscope,
                             const std::string& jmanifest_url,
                             const std::string& jmanifest_start_url,
                             const std::string& jmanifest_id,
                             const int32_t jdisplay_mode,
                             const int32_t jorientation,
                             const int64_t jtheme_color,
                             const int64_t jbackground_color,
                             const int64_t jdark_theme_color,
                             const int64_t jdark_background_color,
                             const int64_t jlast_update_check_time_ms,
                             const int64_t jlast_update_completion_time_ms,
                             const bool jrelax_updates,
                             const std::string& jbacking_browser_package_name,
                             const bool jis_backing_browser,
                             const std::string& jupdate_status);

 private:
  WebApkInfoCallback callback_;

  jni_zero::ScopedJavaGlobalRef<JWebApkHandlerDelegate> j_obj_;
};

#endif  // CHROME_BROWSER_ANDROID_WEBAPK_WEBAPK_HANDLER_DELEGATE_H_
