// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ON_DEVICE_TRANSLATION_ON_DEVICE_TRANSLATION_PLATFORM_BROWSERTEST_H_
#define CHROME_BROWSER_ON_DEVICE_TRANSLATION_ON_DEVICE_TRANSLATION_PLATFORM_BROWSERTEST_H_

#include <memory>
#include <optional>
#include <string>
#include <string_view>

#include "base/files/file_path.h"
#include "base/files/scoped_temp_dir.h"
#include "base/metrics/field_trial_params.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/test/base/platform_browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/url_loader_interceptor.h"

class Profile;

namespace content {
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace url {
class Origin;
}  // namespace url

namespace on_device_translation {

class BrowserTestInstaller;
class ServiceControllerManager;
class TranslateKitLibrarySource;

// Runs the Translator API on a test page, with the production translation
// service and the mock TranslateKit library. Works on desktop and on Android.
class OnDeviceTranslationPlatformBrowserTest : public PlatformBrowserTest {
 public:
  // `params` are params of the TranslationAPI feature.
  explicit OnDeviceTranslationPlatformBrowserTest(
      base::FieldTrialParams params = {});
  ~OnDeviceTranslationPlatformBrowserTest() override;

  // PlatformBrowserTest:
  void SetUp() override;
  void SetUpOnMainThread() override;
  void TearDownOnMainThread() override;
  void PostRunTestOnMainThread() override;

 protected:
  // Returns the path of the mock TranslateKit library, in a form that the
  // sandboxed translation service can load.
  static base::FilePath GetTestLibraryPath();

  // Returns the library source of the installer. By default, a fixed path to
  // the mock library, so the library counts as installed from the start.
  virtual std::unique_ptr<TranslateKitLibrarySource> CreateLibrarySource();

  BrowserTestInstaller& installer() { return *installer_; }
  content::WebContents* GetWebContents();
  Profile* GetProfile();
  ServiceControllerManager* GetServiceControllerManager();
  // The origin of the test page in the main frame.
  url::Origin GetTestOrigin() const;

  // Sets the connection type that the browser reports.
  void SetOnline(bool online);

  // Runs `script` in an async function in `target`. Returns what the script
  // returns, or the string of the exception that it throws.
  std::string EvalJsCatchingError(
      const content::ToRenderFrameHost& target,
      std::string_view script,
      int options = content::EXECUTE_SCRIPT_DEFAULT_OPTIONS);

  // Returns the result of `Translator.availability()`.
  content::EvalJsResult GetAvailability(
      std::string_view source_language,
      std::string_view target_language,
      const content::ToRenderFrameHost& target);
  content::EvalJsResult GetAvailability(std::string_view source_language,
                                        std::string_view target_language);

  // Creates a translator, stores it in `window._translator`, and translates
  // `input`. Returns the translation, or the exception.
  std::string CreateAndTranslate(std::string_view source_language,
                                 std::string_view target_language,
                                 std::string_view input,
                                 const content::ToRenderFrameHost& target);
  std::string CreateAndTranslate(std::string_view source_language,
                                 std::string_view target_language,
                                 std::string_view input);

  // Calls `Translator.create()` without transient user activation.
  std::string CreateAndTranslateWithoutUserGesture(
      std::string_view source_language,
      std::string_view target_language,
      std::string_view input);

  // Calls `Translator.create()` in `target` without waiting for it.
  void StartCreate(std::string_view source_language,
                   std::string_view target_language,
                   const content::ToRenderFrameHost& target);
  void StartCreate(std::string_view source_language,
                   std::string_view target_language);
  // Returns whether the promise of `StartCreate()` is resolved or rejected.
  bool IsCreateSettled();
  // Waits for the translator of `StartCreate()`, and translates `input`.
  // Returns the translation, or the exception.
  std::string TranslateWithStartedCreate(std::string_view input);

  // Observes console messages of the main frame that match `pattern`.
  std::unique_ptr<content::WebContentsConsoleObserver> ObserveConsole(
      std::string_view pattern);

  // Adds a cross-origin iframe to the test page. `index` picks the origin and
  // is the index of the frame among the children of the main frame.
  content::RenderFrameHost* AddIframe(size_t index);
  // Removes the iframe that `AddIframe(index)` added.
  void RemoveIframe(size_t index);
  // The origin of the iframe that `AddIframe(index)` adds.
  static url::Origin GetIframeOrigin(size_t index);

 private:
  base::test::ScopedFeatureList feature_list_;
  std::optional<content::URLLoaderInterceptor> url_loader_interceptor_;
  base::ScopedTempDir language_pack_dir_;
  base::FilePath profile_path_;
  std::unique_ptr<BrowserTestInstaller> installer_;
};

}  // namespace on_device_translation

#endif  // CHROME_BROWSER_ON_DEVICE_TRANSLATION_ON_DEVICE_TRANSLATION_PLATFORM_BROWSERTEST_H_
