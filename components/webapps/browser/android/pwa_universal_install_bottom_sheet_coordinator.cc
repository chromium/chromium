// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <string>

#include "base/logging.h"
#include "components/webapps/browser/android/add_to_homescreen_data_fetcher.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/android/java_bitmap.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "components/webapps/browser/android/webapps_jni_headers/PwaUniversalInstallBottomSheetCoordinator_jni.h"

using jni_zero::JavaRef;

namespace {

// The length of time to allow the add to homescreen data fetcher to run before
// timing out and generating an icon.
const int kDataTimeoutInMilliseconds = 12000;

class AppDataFetcher : public webapps::AddToHomescreenDataFetcher::Observer {
 public:
  AppDataFetcher(content::WebContents* web_contents,
                 JNIEnv* env,
                 JavaRef<JPwaUniversalInstallBottomSheetCoordinator> jcaller) {
    java_watcher_.Reset(env, jcaller);

    data_fetcher_ = std::make_unique<webapps::AddToHomescreenDataFetcher>(
        web_contents, kDataTimeoutInMilliseconds, this);
  }

 private:
  void OnUserTitleAvailable(
      const std::u16string& title,
      const GURL& url,
      webapps::AddToHomescreenParams::AppType app_type) override {}

  void OnDataAvailable(
      const webapps::ShortcutInfo& info,
      const SkBitmap& primary_icon,
      webapps::AddToHomescreenParams::AppType app_type,
      const webapps::InstallableStatusCode installable_status) override {
    java_watcher_->onAppDataFetched(
        jni_zero::AttachCurrentThread(), (int)app_type,
        !primary_icon.isNull()
            ? gfx::ConvertToJavaBitmap(primary_icon,
                                       gfx::OomBehavior::kReturnNullOnOom)
            : nullptr,
        info.is_primary_icon_maskable);

    delete this;
  }

  // Fetches data required to add a shortcut.
  std::unique_ptr<webapps::AddToHomescreenDataFetcher> data_fetcher_;

  jni_zero::ScopedJavaGlobalRef<JPwaUniversalInstallBottomSheetCoordinator>
      java_watcher_;
};

}  // namespace

namespace webapps {

static void JNI_PwaUniversalInstallBottomSheetCoordinator_FetchAppData(
    JNIEnv* env,
    JavaRef<JPwaUniversalInstallBottomSheetCoordinator> jcaller,
    JavaRef<JWebContents> java_web_contents) {
  // This class manages its own lifetime:
  new AppDataFetcher(
      content::WebContents::FromJavaWebContents(java_web_contents), env,
      jcaller);
}

}  // namespace webapps

DEFINE_JNI(PwaUniversalInstallBottomSheetCoordinator)
