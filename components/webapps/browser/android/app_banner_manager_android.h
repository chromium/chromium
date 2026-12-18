// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_WEBAPPS_BROWSER_ANDROID_APP_BANNER_MANAGER_ANDROID_H_
#define COMPONENTS_WEBAPPS_BROWSER_ANDROID_APP_BANNER_MANAGER_ANDROID_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/types/expected.h"
#include "components/webapps/browser/android/add_to_homescreen_installer.h"
#include "components/webapps/browser/android/installable/installable_ambient_badge_client.h"
#include "components/webapps/browser/android/installable/installable_ambient_badge_message_controller.h"
#include "components/webapps/browser/banners/app_banner_manager.h"
#include "components/webapps/browser/installable/installable_data.h"
#include "components/webapps/browser/installable/installable_metrics.h"
#include "components/webapps/browser/pwa_install_path_tracker.h"
#include "components/webapps/common/web_app_id.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "url/gurl.h"

class SkBitmap;
class PrefService;

namespace segmentation_platform {
class SegmentationPlatformService;
}

namespace tabs {
class TabInterface;
}

namespace webapps {

class AmbientBadgeManager;
struct AddToHomescreenParams;
struct InstallBannerConfig;

// Extends the AppBannerManager to support native Android apps. This class owns
// a Java-side AppBannerManager which interfaces with the Java runtime to fetch
// native app data and install them when requested.
//
// A site requests a native app banner by setting "prefer_related_applications"
// to true in its manifest, and providing at least one related application for
// the "play" platform with a Play Store ID.
//
// This class uses that information to request the app's metadata, including an
// icon. If successful, the icon is downloaded and the native app banner shown.
// Otherwise, if no related applications were detected, or their manifest
// entries were invalid, this class falls back to trying to verify if a web app
// banner is suitable.
//
// The code path forks in PerformInstallableCheck(); for a native app, it will
// eventually call to OnAppIconFetched(), while a web app calls through to
// OnDidPerformInstallableCheck(). Each of these methods then calls
// SendBannerPromptRequest(), which combines the forked code paths back
// together.
//
// TODO(crbug.com/40730613): remove remaining Chrome-specific functionality and
// move to //components/webapps.
class AppBannerManagerAndroid : public AppBannerManager::Delegate {
 public:
  DECLARE_USER_DATA(AppBannerManagerAndroid);

  class ChromeDelegate {
   public:
    virtual ~ChromeDelegate() = default;

    // Called when the current page completed the installable web app check and
    // there were no errors. Note: This does not mean that the site is
    // installable.
    virtual void OnInstallableCheckedNoErrors(
        const ManifestId& manifest_id) const = 0;

    virtual segmentation_platform::SegmentationPlatformService*
    GetSegmentationPlatformService() = 0;

    virtual PrefService* GetPrefService() = 0;

    // Called when an install event occurs, allowing specializations to record
    // additional metrics.
    virtual void RecordExtraMetricsForInstallEvent(
        AddToHomescreenEvent event,
        const AddToHomescreenParams& a2hs_params) = 0;
  };

  static AppBannerManagerAndroid* From(tabs::TabInterface* tab);
  static AppBannerManagerAndroid* FromWebContents(
      content::WebContents* web_contents);

  AppBannerManagerAndroid(tabs::TabInterface& tab,
                          content::WebContents* web_contents,
                          std::unique_ptr<ChromeDelegate> delegate);
  AppBannerManagerAndroid(const AppBannerManagerAndroid&) = delete;
  AppBannerManagerAndroid& operator=(const AppBannerManagerAndroid&) = delete;
  virtual ~AppBannerManagerAndroid();

  // TODO(b/323192242): Remove this in favor of an optional getter in
  // AppBannerManager later in the refactor.
  InstallBannerConfig GetCurrentInstallBannerConfig();

  // Returns the ID of the Java AppBannerManager for this object, creating it on
  // first use. Java keeps the AppBannerManager in a static map keyed by this ID
  // so native does not hold a JNI global ref per WebContents. IDs are monotonic
  // and never reused, unlike native pointers.
  int64_t GetOrCreateJavaObjectId(JNIEnv* env);

  // Returns the name of the installable web app, if the name has been
  // determined (and blank if not).
  jni_zero::ScopedJavaLocalRef<jstring> GetInstallableWebAppName(
      JNIEnv* env,
      jni_zero::JavaRef<jobject> java_web_contents);
  jni_zero::ScopedJavaLocalRef<jstring> GetInstallableWebAppManifestId(
      JNIEnv* env,
      jni_zero::JavaRef<jobject> java_web_contents);

  // Returns true if the banner pipeline is currently running.
  bool IsRunningForTesting(JNIEnv* env);
  void RecheckInstallability(JNIEnv* env);

  // Returns the state of the processing pipeline for testing purposes.
  int GetPipelineStatusForTesting(JNIEnv* env);

  int GetBadgeStatusForTesting(JNIEnv* env);

  // Called when the Java-side has retrieved information for the app.
  // Returns |false| if an icon fetch couldn't be kicked off.
  void OnAppDetailsRetrieved(JNIEnv* env,
                             int request_id,
                             jni_zero::JavaRef<jobject> japp_data,
                             std::u16string&& app_title,
                             std::string&& app_package,
                             std::string&& icon_url);

  void ShowBannerFromBadge(const InstallBannerConfig& config);

  // Returns false if the bottom sheet can't be shown. In that case an
  // alternative UI should be shown.
  bool MaybeShowPwaBottomSheetController(bool expand_sheet,
                                         WebappInstallSource install_source,
                                         const InstallBannerConfig& data);

  std::optional<InstallBannerConfig> GetCurrentBannerConfig() const {
    return app_banner_manager_->GetCurrentBannerConfig();
  }

  // AppBannerManager::Delegate override:
  void OnMlInstallPrediction(std::string result_label) override;

  AppBannerManager* app_banner_manager() const {
    return app_banner_manager_.get();
  }

 protected:
  // Creates the AddToHomescreenParams for a given install source and
  // configuration.
  // TODO(b/320681613): Wrap this configuration in a struct.
  static std::unique_ptr<AddToHomescreenParams> CreateAddToHomescreenParams(
      const InstallBannerConfig& config,
      const jni_zero::ScopedJavaGlobalRef<jobject>& native_java_app_data,
      WebappInstallSource install_source);

  // For testing only (TestAppBannerManager in
  // ambient_badge_manager_browsertest.cc), which creates a standalone test
  // instance alongside the tab's production manager without registering on
  // UnownedUserDataHost.
  // TODO(crbug.com/570628166): Migrate AmbientBadgeManagerBrowserTest to
  // TabFeatures factory overrides and remove this constructor.
  AppBannerManagerAndroid(content::WebContents* web_contents,
                          std::unique_ptr<ChromeDelegate> delegate);

  // AppBannerManager::Delegate overrides.
  bool CanRequestAppBanner() const override;
  InstallableParams ParamsToPerformInstallableWebAppCheck() override;
  bool ShouldDoNativeAppCheck(const blink::Manifest& manifest) const override;
  void DoNativeAppInstallableCheck(content::WebContents* web_contents,
                                   const GURL& validated_url,
                                   const blink::Manifest& manifest,
                                   NativeCheckCallback callback) override;
  void OnWebAppInstallableCheckedNoErrors(
      const ManifestId& manifest_id) override;
  base::expected<void, InstallableStatusCode> CanRunWebAppInstallableChecks(
      const blink::Manifest& manifest) override;
  bool IsSupportedNonWebAppPlatform(
      const std::u16string& platform) const override;
  bool IsRelatedNonWebAppInstalled(
      const blink::Manifest::RelatedApplication& related_app) const override;
  void MaybeShowAmbientBadge(const InstallBannerConfig& config) override;
  AppBannerManager::ShowBannerUiResult ShowBannerUi(
      WebappInstallSource install_source,
      const InstallBannerConfig& config) override;
  void InvalidateWeakPtrsForThisNavigation() override;
  void ResetCurrentPageData() override;
  void ResetCurrentPipelineData() override;
  void InstallableWebAppStatusUpdate() override;

  // Use as a callback to notify |this| after an install event such as a dialog
  // being cancelled or an app being installed has occurred.
  void OnInstallEvent(GURL validated_url,
                      AddToHomescreenEvent event,
                      const AddToHomescreenParams& a2hs_params);

  base::WeakPtr<AppBannerManagerAndroid> GetAndroidWeakPtr();

  // TODO(b/323192242): Remove.
  const jni_zero::ScopedJavaGlobalRef<jobject>&
  native_java_app_data_for_testing() const {
    return native_java_app_data_;
  }

 private:
  struct QueryNativeAppConfig {
    QueryNativeAppConfig(const std::string& url,
                         const std::string& package,
                         const std::string& referrer);
    QueryNativeAppConfig(const QueryNativeAppConfig& config);
    ~QueryNativeAppConfig();

    std::string url;
    std::string package;
    std::string referrer;
  };

  // Returns the `QueryNativeAppConfig` if |platform|, |url|, and |id| are
  // consistent and can be used to query the Play Store for a native app.
  // Otherwise returns the error which prevents querying from taking place. The
  // query may not necessarily succeed (e.g. |id| doesn't map to anything), but
  // if this method returns the expected struct, only a native app banner
  // may be shown, and the web app banner flow will not be run.
  base::expected<QueryNativeAppConfig, InstallableStatusCode>
  GetNativeAppFetchRequestConfig(
      const GURL& validated_url,
      const blink::Manifest::RelatedApplication& related_application) const;

  // Called when the download of a native app's icon is complete, as native
  // banners use an icon provided from the Play Store rather than the web
  // manifest. `japp_data` is stored only if the icon is valid.
  void OnNativeAppIconFetched(jni_zero::ScopedJavaGlobalRef<jobject> japp_data,
                              std::string app_package,
                              std::u16string app_title,
                              GURL primary_icon_url,
                              const SkBitmap& bitmap);

  std::unique_ptr<AppBannerManager> app_banner_manager_;

  const std::unique_ptr<ChromeDelegate> delegate_;

  // Key into Java's AppBannerManager.sBannerManagers map. 0 until the Java
  // AppBannerManager object is lazily created.
  int64_t java_object_id_ = 0;

  // Java-side object containing data about a native app.
  jni_zero::ScopedJavaGlobalRef<jobject> native_java_app_data_;

  int next_native_request_id_ = 0;
  std::optional<int> current_native_request_id_;
  // This can turn into a raw pointer passed to Android and sent back in
  // OnAppDetailsRetrieved, however this adds leak risk.
  NativeCheckCallback native_check_callback_storage_;

  std::unique_ptr<AmbientBadgeManager> ambient_badge_manager_;

  // This is std::optional for testing only (TestAppBannerManager in
  // ambient_badge_manager_browsertest.cc), which creates a standalone test
  // instance alongside the tab's production manager without registering on
  // UnownedUserDataHost.
  // TODO(crbug.com/570628166): Migrate AmbientBadgeManagerBrowserTest to
  // TabFeatures factory overrides.
  std::optional<ui::ScopedUnownedUserData<AppBannerManagerAndroid>>
      scoped_unowned_user_data_;

  base::WeakPtrFactory<AppBannerManagerAndroid> weak_factory_{this};
};

}  // namespace webapps

#endif  // COMPONENTS_WEBAPPS_BROWSER_ANDROID_APP_BANNER_MANAGER_ANDROID_H_
