// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Browser tests for the Translator API that run on desktop and on Android.
//
// The tests use the production translation service, launched in its own
// process with the mock TranslateKit library. Language packs come from
// `BrowserTestInstaller`. By default, the library source is a fixed path to the
// mock library so the library counts as installed from the start; on Android
// builds that bundle the mock library,
// `OnDeviceTranslationBundledLibraryBrowserTest` also exercises
// `BundledLibrarySource` resolving the bundled `libtranslatekit.so` from the
// APK.

#include "chrome/browser/on_device_translation/on_device_translation_platform_browsertest.h"

#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/check.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/no_destructor.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "base/values.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/data_saver/data_saver.h"
#include "chrome/browser/on_device_translation/library_source.h"
#include "chrome/browser/on_device_translation/service_controller_manager_factory.h"
#include "chrome/browser/on_device_translation/test/browser_test_installer.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "components/language/core/browser/pref_names.h"
#include "components/metrics/content/subprocess_metrics_provider.h"
#include "components/on_device_translation/features.h"
#include "components/on_device_translation/installer.h"
#include "components/on_device_translation/public/language_pack.h"
#include "components/on_device_translation/service/test/test_util.h"
#include "components/on_device_translation/service_controller_manager.h"
#include "components/policy/core/browser/browser_policy_connector.h"
#include "components/policy/core/common/mock_configuration_policy_provider.h"
#include "components/policy/core/common/policy_map.h"
#include "components/policy/policy_constants.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "net/base/mock_network_change_notifier.h"
#include "net/base/network_change_notifier.h"
#include "services/network/test/test_network_connection_tracker.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/on_device_translation/translation_manager.mojom-shared.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/bundle_utils.h"
#include "base/android/device_info.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace on_device_translation {

namespace {

using ::content::EvalJsResult;
using ::content::JsReplace;
using ::testing::ElementsAre;
using ::testing::HasSubstr;
using ::testing::IsEmpty;

using LanguagePackBehavior = BrowserTestInstaller::LanguagePackBehavior;

constexpr char kTestPageUrl[] = "https://translator.test/index.html";
constexpr char kTestPage[] = "<html><body></body></html>";

// The errors of a rejected `Translator.create()`.
constexpr char kNotSupportedCreateError[] =
    "NotSupportedError: Unable to create translator for the given source and "
    "target language.";
constexpr char kNetworkCreateError[] =
    "NetworkError: Failed to download the translation model.";

bool ServeTestPage(content::URLLoaderInterceptor::RequestParams* params) {
  if (!params->url_request.url.SchemeIs(url::kHttpsScheme)) {
    return false;
  }
  content::URLLoaderInterceptor::WriteResponse(
      "HTTP/1.1 200 OK\nContent-Type: text/html; charset=utf-8\n\n", kTestPage,
      params->client.get(), /*ssl_info=*/std::nullopt, params->url_request.url);
  return true;
}

// Returns the network connection tracker that the tests control. The browser
// uses it from startup. Browser objects keep observing it until the process
// ends, which on Android comes without a browser shutdown, so it is never
// deleted.
network::TestNetworkConnectionTracker& GetTestNetworkConnectionTracker() {
  static base::NoDestructor<
      std::unique_ptr<network::TestNetworkConnectionTracker>>
      tracker(network::TestNetworkConnectionTracker::CreateInstance());
  return **tracker;
}

GURL GetIframeUrl(size_t index) {
  return GURL(base::StringPrintf("https://frame-%zu.test/frame.html", index));
}

}  // namespace

OnDeviceTranslationPlatformBrowserTest::OnDeviceTranslationPlatformBrowserTest(
    base::FieldTrialParams params) {
  // Some test devices have less RAM or free disk space than the production
  // defaults. Tests that check the limits set them explicitly.
  params.emplace(kTranslationAPIMinPhysicalMemoryMB.name, "0");
  params.emplace(kTranslationAPILanguagePackMinFreeDiskSpaceMB.name, "0");
  feature_list_.InitWithFeaturesAndParameters(
      {{blink::features::kTranslationAPI, params}}, {});
}

OnDeviceTranslationPlatformBrowserTest::
    ~OnDeviceTranslationPlatformBrowserTest() = default;

void OnDeviceTranslationPlatformBrowserTest::SetUp() {
#if BUILDFLAG(IS_ANDROID)
  if (base::android::device_info::is_automotive()) {
    GTEST_SKIP() << "On-device translation is disabled on Android Automotive.";
  }
#endif  // BUILDFLAG(IS_ANDROID)
  // Replace the network connection tracker before the browser starts, so that
  // every browser object uses the one that the tests control.
  content::SetNetworkConnectionTrackerForTesting(nullptr);
  content::SetNetworkConnectionTrackerForTesting(
      &GetTestNetworkConnectionTracker());
  SetOnline(true);
  PlatformBrowserTest::SetUp();
}

void OnDeviceTranslationPlatformBrowserTest::SetUpOnMainThread() {
  PlatformBrowserTest::SetUpOnMainThread();
  url_loader_interceptor_.emplace(base::BindRepeating(&ServeTestPage));

  // Translations between English and the accepted languages report
  // "available" without an earlier `create()`. On every platform,
  // `language::LanguagePrefs` writes the accepted languages from the languages
  // that the user selected, each time it is created (for example for a new
  // tab). Set both prefs, so that the accepted languages stay as set.
  GetProfile()->GetPrefs()->SetString(language::prefs::kSelectedLanguages,
                                      "en,es,ja");
  GetProfile()->GetPrefs()->SetString(language::prefs::kAcceptLanguages,
                                      "en,es,ja");

  {
    base::ScopedAllowBlockingForTesting allow_blocking;
    ASSERT_TRUE(language_pack_dir_.CreateUniqueTempDir());
  }
  profile_path_ = GetProfile()->GetPath();
  installer_ = std::make_unique<BrowserTestInstaller>(
      CreateLibrarySource(), language_pack_dir_.GetPath());
  GetServiceControllerManager()->SetInstallerForTesting(installer_.get());

  ASSERT_TRUE(content::NavigateToURL(GetWebContents(), GURL(kTestPageUrl)));
}

void OnDeviceTranslationPlatformBrowserTest::TearDownOnMainThread() {
  data_saver::ResetIsDataSaverEnabledForTesting();
  url_loader_interceptor_.reset();
  PlatformBrowserTest::TearDownOnMainThread();
}

void OnDeviceTranslationPlatformBrowserTest::PostRunTestOnMainThread() {
  // Closes the tabs. The `TranslationManagerImpl` of a page points to the
  // `ServiceControllerManager`, so this must come first.
  PlatformBrowserTest::PostRunTestOnMainThread();
  // The service controllers observe the installer, so destroy them before the
  // installer. The profile may be gone already, and its controllers with it.
  if (Profile* profile = g_browser_process->profile_manager()->GetProfileByPath(
          profile_path_)) {
    ServiceControllerManagerFactory::GetInstance()->SetTestingFactory(
        profile, BrowserContextKeyedServiceFactory::TestingFactory());
  }
  installer_.reset();
  base::ScopedAllowBlockingForTesting allow_blocking;
  // On Windows the service process can still hold mapped pack files briefly.
  // `ScopedTempDir` tries again when the fixture goes away.
  std::ignore = language_pack_dir_.Delete();
}

// static
base::FilePath OnDeviceTranslationPlatformBrowserTest::GetTestLibraryPath() {
#if BUILDFLAG(IS_ANDROID)
  // The test APK stores the mock library uncompressed, so the sandboxed
  // service loads it directly from the APK with an "apk!/lib/<abi>/" path.
  const std::string path = base::android::BundleUtils::ResolveLibraryPath(
      "mock_translate_kit_lib", /*split_name=*/"");
  CHECK(!path.empty());
  return base::FilePath(path);
#else
  return GetMockLibraryPath();
#endif  // BUILDFLAG(IS_ANDROID)
}

std::unique_ptr<TranslateKitLibrarySource>
OnDeviceTranslationPlatformBrowserTest::CreateLibrarySource() {
  return std::make_unique<FixedPathLibrarySource>(GetTestLibraryPath());
}

content::WebContents* OnDeviceTranslationPlatformBrowserTest::GetWebContents() {
  return chrome_test_utils::GetActiveWebContents(this);
}

Profile* OnDeviceTranslationPlatformBrowserTest::GetProfile() {
  return chrome_test_utils::GetProfile(this);
}

ServiceControllerManager*
OnDeviceTranslationPlatformBrowserTest::GetServiceControllerManager() {
  return ServiceControllerManagerFactory::GetInstance()->Get(GetProfile());
}

url::Origin OnDeviceTranslationPlatformBrowserTest::GetTestOrigin() const {
  return url::Origin::Create(GURL(kTestPageUrl));
}

void OnDeviceTranslationPlatformBrowserTest::SetOnline(bool online) {
  GetTestNetworkConnectionTracker().SetConnectionType(
      online ? net::NetworkChangeNotifier::CONNECTION_WIFI
             : net::NetworkChangeNotifier::CONNECTION_NONE);
}

content::EvalJsResult OnDeviceTranslationPlatformBrowserTest::GetAvailability(
    std::string_view source_language,
    std::string_view target_language,
    const content::ToRenderFrameHost& target) {
  return content::EvalJs(
      target,
      JsReplace("Translator.availability({"
                "  sourceLanguage: $1, targetLanguage: $2})",
                source_language, target_language),
      content::EXECUTE_SCRIPT_NO_USER_GESTURE);
}

content::EvalJsResult OnDeviceTranslationPlatformBrowserTest::GetAvailability(
    std::string_view source_language,
    std::string_view target_language) {
  return GetAvailability(source_language, target_language, GetWebContents());
}

content::EvalJsResult
OnDeviceTranslationPlatformBrowserTest::CreateAndTranslate(
    std::string_view source_language,
    std::string_view target_language,
    std::string_view input,
    const content::ToRenderFrameHost& target) {
  return content::EvalJs(
      target, JsReplace("(async () => {"
                        "  window._translator = await Translator.create({"
                        "    sourceLanguage: $1, targetLanguage: $2});"
                        "  return await window._translator.translate($3);"
                        "})();",
                        source_language, target_language, input));
}

content::EvalJsResult
OnDeviceTranslationPlatformBrowserTest::CreateAndTranslate(
    std::string_view source_language,
    std::string_view target_language,
    std::string_view input) {
  return CreateAndTranslate(source_language, target_language, input,
                            GetWebContents());
}

content::EvalJsResult
OnDeviceTranslationPlatformBrowserTest::CreateAndTranslateWithoutUserGesture(
    std::string_view source_language,
    std::string_view target_language,
    std::string_view input) {
  return content::EvalJs(
      GetWebContents(),
      JsReplace("(async () => {"
                "  window._translator = await Translator.create({"
                "    sourceLanguage: $1, targetLanguage: $2});"
                "  return await window._translator.translate($3);"
                "})();",
                source_language, target_language, input),
      content::EXECUTE_SCRIPT_NO_USER_GESTURE);
}

void OnDeviceTranslationPlatformBrowserTest::StartCreate(
    std::string_view source_language,
    std::string_view target_language,
    const content::ToRenderFrameHost& target) {
  ASSERT_TRUE(content::ExecJs(
      target,
      JsReplace("window._createSettled = false;"
                "window._createPromise = Translator.create({"
                "  sourceLanguage: $1, targetLanguage: $2});"
                "window._createPromise.then("
                "    () => { window._createSettled = true; },"
                "    () => { window._createSettled = true; });",
                source_language, target_language),
      content::EXECUTE_SCRIPT_NO_RESOLVE_PROMISES));
}

void OnDeviceTranslationPlatformBrowserTest::StartCreate(
    std::string_view source_language,
    std::string_view target_language) {
  StartCreate(source_language, target_language, GetWebContents());
}

bool OnDeviceTranslationPlatformBrowserTest::IsCreateSettled() {
  return content::EvalJs(GetWebContents(), "window._createSettled")
      .ExtractBool();
}

content::EvalJsResult
OnDeviceTranslationPlatformBrowserTest::TranslateWithStartedCreate(
    std::string_view input) {
  return content::EvalJs(
      GetWebContents(),
      JsReplace("window._createPromise.then(t => t.translate($1))", input));
}

std::unique_ptr<content::WebContentsConsoleObserver>
OnDeviceTranslationPlatformBrowserTest::ObserveConsole(
    std::string_view pattern) {
  auto observer =
      std::make_unique<content::WebContentsConsoleObserver>(GetWebContents());
  observer->SetPattern(std::string(pattern));
  return observer;
}

content::RenderFrameHost* OnDeviceTranslationPlatformBrowserTest::AddIframe(
    size_t index) {
  EXPECT_TRUE(
      content::ExecJs(GetWebContents(), JsReplace(R"(
        new Promise(resolve => {
          window._frames = window._frames || {};
          const frame = document.createElement('iframe');
          window._frames[$1] = frame;
          frame.setAttribute('allow', 'translator');
          frame.addEventListener('load', () => resolve());
          frame.src = $1;
          document.body.appendChild(frame);
        });
      )",
                                                  GetIframeUrl(index))));
  return content::ChildFrameAt(GetWebContents(), index);
}

void OnDeviceTranslationPlatformBrowserTest::RemoveIframe(size_t index) {
  EXPECT_TRUE(
      content::ExecJs(GetWebContents(),
                      JsReplace("document.body.removeChild(window._frames[$1]);"
                                "delete window._frames[$1];",
                                GetIframeUrl(index))));
}

// static
url::Origin OnDeviceTranslationPlatformBrowserTest::GetIframeOrigin(
    size_t index) {
  return url::Origin::Create(GetIframeUrl(index));
}

namespace {

// Tests `availability()` before and after the language pack is installed.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       AvailabilityStates) {
  EXPECT_EQ(GetAvailability("en", "es"), "downloadable");
  EXPECT_EQ(GetAvailability("en", "abcxyz"), "unavailable");

  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  EXPECT_EQ(GetAvailability("en", "es"), "available");
  // Other language pairs still need their language pack.
  EXPECT_EQ(GetAvailability("en", "ja"), "downloadable");

  // `availability()` never starts a download.
  EXPECT_THAT(installer().requested_language_packs(), IsEmpty());
}

// Tests that `availability()` hides an installed language pack for a language
// that the user doesn't accept, until the origin creates a translator for the
// pair. Otherwise a site could learn which language packs are installed.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       AvailabilityMasksLanguagesNotAccepted) {
  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Fr);
  EXPECT_EQ(GetAvailability("en", "fr"), "downloadable");

  EXPECT_EQ(CreateAndTranslate("en", "fr", "hello"), "en to fr: hello");
  // The language pack was installed, so `create()` didn't download it.
  EXPECT_THAT(installer().requested_language_packs(), IsEmpty());
  EXPECT_EQ(GetAvailability("en", "fr"), "available");
}

// Tests that `create()` downloads the language pack, and that the translator
// translates with the mock library in the translation service.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       CreateAndTranslate) {
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
  EXPECT_THAT(installer().requested_language_packs(),
              ElementsAre(LanguagePackKey::kEn_Es));
  EXPECT_TRUE(GetServiceControllerManager()->IsServiceRunning(GetTestOrigin()));
  EXPECT_EQ(GetAvailability("en", "es"), "available");

  // The same translator translates again.
  EXPECT_EQ(content::EvalJs(GetWebContents(),
                            "window._translator.translate('world')"),
            "en to es: world");
}

// Tests that `create()` waits until the language pack is installed.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       CreateWaitsForLanguagePack) {
  installer().set_language_pack_behavior(LanguagePackBehavior::kWait);
  StartCreate("en", "es");
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !installer().requested_language_packs().empty(); }));
  EXPECT_FALSE(IsCreateSettled());
  EXPECT_EQ(GetAvailability("en", "es"), "downloadable");

  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  EXPECT_EQ(TranslateWithStartedCreate("hello"), "en to es: hello");
}

// Tests a language pack that lands while the service runs for another
// language pair. The running service gets the new language pack.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       LanguagePackLandsWhileServiceRuns) {
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");

  installer().set_language_pack_behavior(LanguagePackBehavior::kWait);
  StartCreate("en", "ja");
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return installer().requested_language_packs().size() == 2u; }));
  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Ja);
  EXPECT_EQ(TranslateWithStartedCreate("hello"), "en to ja: hello");

  // The first translator still works.
  EXPECT_EQ(content::EvalJs(GetWebContents(),
                            "window._translator.translate('again')"),
            "en to es: again");
}

// Tests `translateStreaming()`. The mock library splits the input into
// sentences at ".", and the translator streams one chunk per sentence.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       TranslateStreaming) {
  EXPECT_EQ(content::EvalJs(GetWebContents(), R"(
      (async () => {
        const translator = await Translator.create({
          sourceLanguage: 'en',
          targetLanguage: 'es',
        });
        const chunks = [];
        for await (const chunk of translator.translateStreaming(
                       'Sentence one. Sentence two.')) {
          chunks.push(chunk);
        }
        return chunks.join('|');
      })();
  )"),
            "en to es: Sentence one| en to es: Sentence two");
}

// Tests parallel `translateStreaming()` calls on one translator.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       ParallelStreamingCalls) {
  EXPECT_EQ(content::EvalJs(GetWebContents(), R"(
      (async () => {
        const translator = await Translator.create({
          sourceLanguage: 'en',
          targetLanguage: 'es',
        });
        async function collect(input) {
          let result = '';
          for await (const chunk of translator.translateStreaming(input)) {
            result += chunk;
          }
          return result;
        }
        const results = await Promise.all([
          collect('First call. Sentence one.'),
          collect('Second call. Sentence two.'),
        ]);
        return results.join('|');
      })();
  )"),
            "en to es: First call en to es: Sentence one|"
            "en to es: Second call en to es: Sentence two");
}

// Tests a translation that fails in the library.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       TranslationFailure) {
  // "SIMULATE_ERROR" makes the mock library fail the translation.
  EXPECT_THAT(CreateAndTranslate("en", "es", "SIMULATE_ERROR"),
              EvalJsResult::ErrorIs(
                  HasSubstr("UnknownError: Other generic failures occurred.")));
  // The translator still works.
  EXPECT_EQ(content::EvalJs(GetWebContents(),
                            "window._translator.translate('hello')"),
            "en to es: hello");
}

// Tests that an existing translator transparently restarts the service after
// the translation service crashes.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       ServiceCrashWhileTranslating) {
  // "CAUSE_CRASH" makes the mock library crash the service process.
  EXPECT_THAT(CreateAndTranslate("en", "es", "CAUSE_CRASH"),
              EvalJsResult::ErrorIs(
                  HasSubstr("UnknownError: Other generic failures occurred.")));
  EXPECT_EQ(content::EvalJs(GetWebContents(),
                            "window._translator.translate('hello')"),
            "en to es: hello");

  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
}

// Tests a failed language pack download, and a retry that succeeds.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       LanguagePackInstallFails) {
  installer().set_language_pack_behavior(LanguagePackBehavior::kFail);
  std::unique_ptr<content::WebContentsConsoleObserver> console_observer =
      ObserveConsole("Failed to download the language pack.");
  EXPECT_THAT(CreateAndTranslate("en", "es", "hello"),
              EvalJsResult::ErrorIs(HasSubstr(kNetworkCreateError)));
  EXPECT_TRUE(console_observer->Wait());
  EXPECT_EQ(GetAvailability("en", "es"), "downloadable");

  // The next `create()` asks for the language pack again.
  installer().set_language_pack_behavior(LanguagePackBehavior::kInstall);
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
  EXPECT_THAT(installer().requested_language_packs(),
              ElementsAre(LanguagePackKey::kEn_Es, LanguagePackKey::kEn_Es));
}

// Tests that `create()` fails without a download when the device is offline.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       LanguagePackOffline) {
  SetOnline(false);
  std::unique_ptr<content::WebContentsConsoleObserver> console_observer =
      ObserveConsole(
          "The translation model must be downloaded, but the device is "
          "offline.");
  EXPECT_THAT(CreateAndTranslate("en", "es", "hello"),
              EvalJsResult::ErrorIs(HasSubstr(kNetworkCreateError)));
  EXPECT_TRUE(console_observer->Wait());
  EXPECT_THAT(installer().requested_language_packs(), IsEmpty());
}

// Tests that a translator works with an installed language pack while the
// device is offline.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       InstalledLanguagePackWorksOffline) {
  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  SetOnline(false);
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
  EXPECT_THAT(installer().requested_language_packs(), IsEmpty());
}

// Tests Data Saver parity across `availability()` and `create()`.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       DataSaverBlocksMissingLanguagePackDownload) {
  base::HistogramTester histogram_tester;
  // Install `en-fr` and initialize it on `frame0` before turning on Data Saver.
  // French is outside Accept-Language ("en,es,ja"), so the main frame has not
  // initialized `en-fr` while `frame0` has.
  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Fr);
  content::RenderFrameHost* frame0 = AddIframe(0);
  EXPECT_EQ(CreateAndTranslate("en", "fr", "hello", frame0), "en to fr: hello");

  data_saver::OverrideIsDataSaverEnabledForTesting(true);
  base::ScopedClosureRunner reset_data_saver(
      base::BindOnce(&data_saver::ResetIsDataSaverEnabledForTesting));

  // Uninstalled pairs and uninitialized pairs both report "unavailable".
  EXPECT_EQ(GetAvailability("en", "es"), "unavailable");
  EXPECT_EQ(GetAvailability("en", "fr"), "unavailable");

  // Without a user gesture, `create()` rejects both pairs in Blink without
  // probing browser install state.
  EXPECT_THAT(CreateAndTranslateWithoutUserGesture("en", "es", "hello"),
              EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
  EXPECT_THAT(CreateAndTranslateWithoutUserGesture("en", "fr", "hello"),
              EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
  histogram_tester.ExpectTotalCount(
      "Translate.TranslatorApi.CreateTranslatorError", 0);

  // With a user gesture, `create()` also rejects both missing pairs and
  // uninitialized installed pairs identically in Blink from the unavailable
  // availability result so sites cannot probe installed packs while downloads
  // are blocked.
  constexpr char kDataSaverWarning[] =
      "The translation model must be downloaded, but Data Saver is enabled.";
  {
    std::unique_ptr<content::WebContentsConsoleObserver> console_observer =
        ObserveConsole(kDataSaverWarning);
    EXPECT_THAT(CreateAndTranslate("en", "es", "hello"),
                EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
    EXPECT_TRUE(console_observer->Wait());
  }
  {
    std::unique_ptr<content::WebContentsConsoleObserver> console_observer =
        ObserveConsole(kDataSaverWarning);
    EXPECT_THAT(CreateAndTranslate("en", "fr", "hello"),
                EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
    EXPECT_TRUE(console_observer->Wait());
  }
  EXPECT_THAT(installer().requested_language_packs(), IsEmpty());
  EXPECT_EQ(GetAvailability("en", "fr"), "unavailable");
  histogram_tester.ExpectTotalCount(
      "Translate.TranslatorApi.CreateTranslatorError", 0);

  // Already-initialized origins still open installed packs from disk.
  EXPECT_EQ(GetAvailability("en", "fr", frame0), "available");
  EXPECT_EQ(CreateAndTranslate("en", "fr", "hello", frame0), "en to fr: hello");
  EXPECT_THAT(installer().requested_language_packs(), IsEmpty());

  // Installed Accept-Language pairs need no download and stay usable.
  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  EXPECT_EQ(GetAvailability("en", "es"), "available");
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
  EXPECT_THAT(installer().requested_language_packs(), IsEmpty());
}

// Tests that metered connections allow language pack downloads by default when
// Data Saver and `kTranslationAPIBlockDownloadsOnMeteredNetwork` is disabled.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       MeteredNetworkAllowsDownloadByDefault) {
  net::test::ScopedMockNetworkChangeNotifier mock_network_change_notifier;
  mock_network_change_notifier.mock_network_change_notifier()
      ->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_4G);
  mock_network_change_notifier.mock_network_change_notifier()
      ->SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_METERED);

  EXPECT_EQ(GetAvailability("en", "es"), "downloadable");
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
  EXPECT_THAT(installer().requested_language_packs(),
              ElementsAre(LanguagePackKey::kEn_Es));
}

// Tests that if an iframe is removed while `create()` is waiting for a
// language pack to download, the pack still finishes installing and can be
// used by another origin without downloading again.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       FrameRemovedWhileCreateWaitsForLanguagePack) {
  installer().set_language_pack_behavior(LanguagePackBehavior::kWait);
  StartCreate("en", "es", AddIframe(0));
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return !installer().requested_language_packs().empty(); }));
  RemoveIframe(0);

  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
  EXPECT_THAT(installer().requested_language_packs(),
              ElementsAre(LanguagePackKey::kEn_Es));
}

// Tests that two `create()` calls for one language pair share one download.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       ConcurrentCreatesShareOneDownload) {
  installer().set_language_pack_behavior(LanguagePackBehavior::kWait);
  content::RenderFrameHost* frame = AddIframe(0);
  StartCreate("en", "es");
  // `create()` consumes the frame tree's transient user activation after an
  // async availability check, and the `LocalFrameHost` consume IPC is
  // unordered with respect to `TranslationManager::CreateTranslator()`. Wait
  // for both to reach the browser before granting a fresh activation to
  // `frame`.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !installer().requested_language_packs().empty() &&
           !GetWebContents()
                ->GetPrimaryMainFrame()
                ->HasTransientUserActivation();
  }));
  StartCreate("en", "es", frame);
  ASSERT_TRUE(base::test::RunUntil(
      [&] { return installer().install_request_count() >= 2u; }));

  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  EXPECT_EQ(TranslateWithStartedCreate("hello"), "en to es: hello");
  EXPECT_EQ(content::EvalJs(
                frame, "window._createPromise.then(t => t.translate('world'))"),
            "en to es: world");
  EXPECT_THAT(installer().requested_language_packs(),
              ElementsAre(LanguagePackKey::kEn_Es));
}

// Tests the Translator API with the TranslatorAPIAllowed policy.
class OnDeviceTranslationPolicyBrowserTest
    : public OnDeviceTranslationPlatformBrowserTest {
 public:
  void SetUpInProcessBrowserTestFixture() override {
    OnDeviceTranslationPlatformBrowserTest::SetUpInProcessBrowserTestFixture();
    policy_provider_.SetDefaultReturns(
        /*is_initialization_complete_return=*/true,
        /*is_first_policy_load_complete_return=*/true);
    policy::BrowserPolicyConnector::SetPolicyProviderForTesting(
        &policy_provider_);
  }

 protected:
  void SetTranslatorApiAllowed(bool allowed) {
    policy::PolicyMap policies;
    // Android lists the policy as future_on, so it only applies when it is
    // listed in EnableExperimentalPolicies.
    base::ListValue experimental_policies;
    experimental_policies.Append(policy::key::kTranslatorAPIAllowed);
    policies.Set(policy::key::kEnableExperimentalPolicies,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_MACHINE,
                 policy::POLICY_SOURCE_PLATFORM,
                 base::Value(std::move(experimental_policies)), nullptr);
    policies.Set(policy::key::kTranslatorAPIAllowed,
                 policy::POLICY_LEVEL_MANDATORY, policy::POLICY_SCOPE_USER,
                 policy::POLICY_SOURCE_CLOUD, base::Value(allowed), nullptr);
    policy_provider_.UpdateChromePolicy(policies);
  }

 private:
  testing::NiceMock<policy::MockConfigurationPolicyProvider> policy_provider_;
};

IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPolicyBrowserTest,
                       DisallowedByPolicy) {
  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  SetTranslatorApiAllowed(false);
  EXPECT_EQ(GetAvailability("en", "es"), "unavailable");

  std::unique_ptr<content::WebContentsConsoleObserver> console_observer =
      ObserveConsole("The translation is disallowed by policy.");
  EXPECT_THAT(CreateAndTranslate("en", "es", "hello"),
              EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
  EXPECT_TRUE(console_observer->Wait());
  EXPECT_FALSE(
      GetServiceControllerManager()->IsServiceRunning(GetTestOrigin()));

  // The policy applies without a restart.
  SetTranslatorApiAllowed(true);
  EXPECT_EQ(GetAvailability("en", "es"), "available");
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
}

// Tests a device with less RAM than TranslationAPIMinPhysicalMemoryMB.
class OnDeviceTranslationLowMemoryDeviceBrowserTest
    : public OnDeviceTranslationPlatformBrowserTest {
 public:
  OnDeviceTranslationLowMemoryDeviceBrowserTest()
      : OnDeviceTranslationPlatformBrowserTest(
            {{kTranslationAPIMinPhysicalMemoryMB.name, "2147483647"}}) {}
};

IN_PROC_BROWSER_TEST_F(OnDeviceTranslationLowMemoryDeviceBrowserTest,
                       Unavailable) {
  EXPECT_EQ(GetAvailability("en", "es"), "unavailable");

  std::unique_ptr<content::WebContentsConsoleObserver> console_observer =
      ObserveConsole("Translation is not supported on this device.");
  EXPECT_THAT(CreateAndTranslate("en", "es", "hello"),
              EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
  EXPECT_TRUE(console_observer->Wait());
  // No language pack is downloaded for a device that can't use it.
  EXPECT_THAT(installer().requested_language_packs(), IsEmpty());
}
// Tests the free disk space check across `availability()` and `create()`.
class OnDeviceTranslationLowDiskSpaceBrowserTest
    : public OnDeviceTranslationPlatformBrowserTest {
 public:
  OnDeviceTranslationLowDiskSpaceBrowserTest()
      : OnDeviceTranslationPlatformBrowserTest(
            // INT_MAX MiB (~2 PB) guarantees the free-disk check fails.
            {{kTranslationAPILanguagePackMinFreeDiskSpaceMB.name,
              base::NumberToString(std::numeric_limits<int>::max())}}) {}
};

IN_PROC_BROWSER_TEST_F(OnDeviceTranslationLowDiskSpaceBrowserTest,
                       CreateFails) {
  base::HistogramTester histogram_tester;
  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Fr);

  // Both uninstalled and uninitialized pairs report "unavailable" without
  // recording the install-time free-disk histogram.
  EXPECT_EQ(GetAvailability("en", "es"), "unavailable");
  EXPECT_EQ(GetAvailability("en", "fr"), "unavailable");
  histogram_tester.ExpectTotalCount(
      "Translate.OnDeviceTranslation.FreeDiskSpaceAtInstall", 0);

  // Without a user gesture, `create()` rejects both pairs in Blink.
  EXPECT_THAT(CreateAndTranslateWithoutUserGesture("en", "es", "hello"),
              EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
  EXPECT_THAT(CreateAndTranslateWithoutUserGesture("en", "fr", "hello"),
              EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
  histogram_tester.ExpectTotalCount(
      "Translate.TranslatorApi.CreateTranslatorError", 0);
  histogram_tester.ExpectTotalCount(
      "Translate.OnDeviceTranslation.FreeDiskSpaceAtInstall", 0);

  // With a user gesture, `create()` still rejects both missing pairs and
  // uninitialized installed pairs identically in Blink from the unavailable
  // availability result without calling into the browser installer.
  constexpr char kLowDiskWarning[] =
      "There is not enough free disk space to download the translation model.";
  {
    std::unique_ptr<content::WebContentsConsoleObserver> console_observer =
        ObserveConsole(kLowDiskWarning);
    EXPECT_THAT(CreateAndTranslate("en", "es", "hello"),
                EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
    EXPECT_TRUE(console_observer->Wait());
  }
  {
    std::unique_ptr<content::WebContentsConsoleObserver> console_observer =
        ObserveConsole(kLowDiskWarning);
    EXPECT_THAT(CreateAndTranslate("en", "fr", "hello"),
                EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
    EXPECT_TRUE(console_observer->Wait());
  }
  EXPECT_THAT(installer().requested_language_packs(), IsEmpty());
  EXPECT_EQ(GetAvailability("en", "fr"), "unavailable");
  histogram_tester.ExpectTotalCount(
      "Translate.TranslatorApi.CreateTranslatorError", 0);
  histogram_tester.ExpectTotalCount(
      "Translate.OnDeviceTranslation.FreeDiskSpaceAtInstall", 0);

  // Installed Accept-Language pairs need no download and stay usable.
  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  EXPECT_EQ(GetAvailability("en", "es"), "available");
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
  EXPECT_THAT(installer().requested_language_packs(), IsEmpty());
  histogram_tester.ExpectTotalCount(
      "Translate.OnDeviceTranslation.FreeDiskSpaceAtInstall", 0);
}

// Tests the installed language pack count cap in `create()`.
class OnDeviceTranslationLanguagePackLimitBrowserTest
    : public OnDeviceTranslationPlatformBrowserTest {
 public:
  OnDeviceTranslationLanguagePackLimitBrowserTest()
      : OnDeviceTranslationPlatformBrowserTest(
            {{"TranslationAPIMaxInstalledLanguagePacks", "3"}}) {}
};

IN_PROC_BROWSER_TEST_F(OnDeviceTranslationLanguagePackLimitBrowserTest,
                       EnforcesLimitInCreateOnly) {
  static constexpr char kOperationCreateError[] =
      "OperationError: Failed to initialize the translation service.";
  base::HistogramTester histogram_tester;
  installer().InstallLanguagePackNow(LanguagePackKey::kDe_En);
  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Fr);

  // `es -> ja` needs 2 missing packs (`en-es` and `en-ja`), which would raise
  // the total from 2 to 4. Reject up front without downloading 1 pack.
  std::unique_ptr<content::WebContentsConsoleObserver> pivot_console =
      ObserveConsole(
          "The number of installed translation language packs exceeded the "
          "limitation.");
  EXPECT_THAT(CreateAndTranslate("es", "ja", "hello"),
              EvalJsResult::ErrorIs(HasSubstr(kOperationCreateError)));
  EXPECT_TRUE(pivot_console->Wait());
  EXPECT_THAT(installer().requested_language_packs(), IsEmpty());
  histogram_tester.ExpectUniqueSample(
      "Translate.TranslatorApi.CreateTranslatorError",
      blink::mojom::CreateTranslatorError::kExceedsLanguagePackCountLimitation,
      1);
  histogram_tester.ExpectTotalCount(
      "Translate.OnDeviceTranslation.DownloadExceedLimit.LanguagePair", 1);

  // Downloading a 3rd pack (`en-es`) fits within the 3-pack cap.
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
  EXPECT_THAT(installer().requested_language_packs(),
              ElementsAre(LanguagePackKey::kEn_Es));

  // At the 3-pack cap, `availability()` stays "downloadable" for both
  // uninstalled pairs and uninitialized installed pairs.
  EXPECT_EQ(GetAvailability("en", "ja"), "downloadable");
  EXPECT_EQ(GetAvailability("en", "fr"), "downloadable");

  // Downloading a 4th pack (`en-ja`) fails in `create()`.
  std::unique_ptr<content::WebContentsConsoleObserver> fourth_console =
      ObserveConsole(
          "The number of installed translation language packs exceeded the "
          "limitation.");
  EXPECT_THAT(CreateAndTranslate("en", "ja", "hello"),
              EvalJsResult::ErrorIs(HasSubstr(kOperationCreateError)));
  EXPECT_TRUE(fourth_console->Wait());
  EXPECT_THAT(installer().requested_language_packs(),
              ElementsAre(LanguagePackKey::kEn_Es));
  histogram_tester.ExpectBucketCount(
      "Translate.TranslatorApi.CreateTranslatorError",
      blink::mojom::CreateTranslatorError::kExceedsLanguagePackCountLimitation,
      2);

  // Installed packs stay usable on this origin and on a new cross-origin frame.
  EXPECT_EQ(CreateAndTranslate("en", "fr", "hello"), "en to fr: hello");
  EXPECT_EQ(CreateAndTranslate("de", "en", "world", AddIframe(0)),
            "de to en: world");
  EXPECT_THAT(installer().requested_language_packs(),
              ElementsAre(LanguagePackKey::kEn_Es));
}

// Tests `kTranslationAPIBlockDownloadsOnMeteredNetwork` across `availability()`
// and `create()`.
class OnDeviceTranslationMeteredKillswitchBrowserTest
    : public OnDeviceTranslationPlatformBrowserTest {
 public:
  OnDeviceTranslationMeteredKillswitchBrowserTest() {
    metered_feature_list_.InitAndEnableFeature(
        kTranslationAPIBlockDownloadsOnMeteredNetwork);
  }

 private:
  base::test::ScopedFeatureList metered_feature_list_;
};

IN_PROC_BROWSER_TEST_F(OnDeviceTranslationMeteredKillswitchBrowserTest,
                       BlocksDownloadsOnMeteredConnection) {
  base::HistogramTester histogram_tester;
  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Fr);

  net::test::ScopedMockNetworkChangeNotifier mock_network_change_notifier;
  mock_network_change_notifier.mock_network_change_notifier()
      ->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_WIFI);
  mock_network_change_notifier.mock_network_change_notifier()
      ->SetConnectionCost(
          net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);

  // Initialize `en-fr` on `frame0` before switching to a metered connection.
  content::RenderFrameHost* frame0 = AddIframe(0);
  EXPECT_EQ(CreateAndTranslate("en", "fr", "hello", frame0), "en to fr: hello");

  mock_network_change_notifier.mock_network_change_notifier()
      ->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_4G);
  mock_network_change_notifier.mock_network_change_notifier()
      ->SetConnectionCost(net::NetworkChangeNotifier::CONNECTION_COST_METERED);

  EXPECT_EQ(GetAvailability("en", "es"), "unavailable");
  EXPECT_EQ(GetAvailability("en", "fr"), "unavailable");

  EXPECT_THAT(CreateAndTranslateWithoutUserGesture("en", "es", "hello"),
              EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
  EXPECT_THAT(CreateAndTranslateWithoutUserGesture("en", "fr", "hello"),
              EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
  histogram_tester.ExpectTotalCount(
      "Translate.TranslatorApi.CreateTranslatorError", 0);

  constexpr char kMeteredWarning[] =
      "The translation model must be downloaded, but downloads on metered "
      "connections are disabled.";
  {
    std::unique_ptr<content::WebContentsConsoleObserver> console_observer =
        ObserveConsole(kMeteredWarning);
    EXPECT_THAT(CreateAndTranslate("en", "es", "hello"),
                EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
    EXPECT_TRUE(console_observer->Wait());
  }
  {
    std::unique_ptr<content::WebContentsConsoleObserver> console_observer =
        ObserveConsole(kMeteredWarning);
    EXPECT_THAT(CreateAndTranslate("en", "fr", "hello"),
                EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
    EXPECT_TRUE(console_observer->Wait());
  }
  EXPECT_THAT(installer().requested_language_packs(), IsEmpty());
  EXPECT_EQ(GetAvailability("en", "fr"), "unavailable");
  histogram_tester.ExpectTotalCount(
      "Translate.TranslatorApi.CreateTranslatorError", 0);

  // Already-initialized origins still open installed packs from disk.
  EXPECT_EQ(GetAvailability("en", "fr", frame0), "available");
  EXPECT_EQ(CreateAndTranslate("en", "fr", "hello", frame0), "en to fr: hello");
  EXPECT_THAT(installer().requested_language_packs(), IsEmpty());

  // Switching to an unmetered connection unblocks downloads and masked pairs.
  mock_network_change_notifier.mock_network_change_notifier()
      ->SetConnectionType(net::NetworkChangeNotifier::CONNECTION_WIFI);
  mock_network_change_notifier.mock_network_change_notifier()
      ->SetConnectionCost(
          net::NetworkChangeNotifier::CONNECTION_COST_UNMETERED);
  EXPECT_EQ(GetAvailability("en", "es"), "downloadable");
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
  EXPECT_THAT(installer().requested_language_packs(),
              ElementsAre(LanguagePackKey::kEn_Es));
  EXPECT_EQ(GetAvailability("en", "fr"), "downloadable");
  EXPECT_EQ(CreateAndTranslate("en", "fr", "hello"), "en to fr: hello");
  EXPECT_THAT(installer().requested_language_packs(),
              ElementsAre(LanguagePackKey::kEn_Es));
}

// Tests the input size limit of `translate()` and `translateStreaming()`.
// Android has a limit by default. The test sets the same limit elsewhere.
class OnDeviceTranslationInputLimitBrowserTest
    : public OnDeviceTranslationPlatformBrowserTest {
 public:
  OnDeviceTranslationInputLimitBrowserTest()
      : OnDeviceTranslationPlatformBrowserTest(
#if BUILDFLAG(IS_ANDROID)
            {}
#else
            {{kTranslationAPIMaxInputSizeBytes.name, "262144"}}
#endif
        ) {
  }
};

IN_PROC_BROWSER_TEST_F(OnDeviceTranslationInputLimitBrowserTest,
                       LargeInputFails) {
  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  EXPECT_EQ(content::EvalJs(GetWebContents(), R"(
      (async () => {
        const translator = await Translator.create({
          sourceLanguage: 'en',
          targetLanguage: 'es',
        });
        const limit = 256 * 1024;
        if (translator.inputQuota !== limit) {
          return 'Unexpected inputQuota: ' + translator.inputQuota;
        }
        const emptyUsage = await translator.measureInputUsage('');
        if (emptyUsage !== 0) {
          return 'Unexpected empty usage: ' + emptyUsage;
        }
        const multibyteUsage =
            await translator.measureInputUsage('\u00e9'.repeat(10));
        if (multibyteUsage !== 20) {
          return 'Unexpected multibyte usage: ' + multibyteUsage;
        }
        const result = await translator.translate('a'.repeat(limit));
        if (result.length !== 'en to es: '.length + limit) {
          return `Unexpected length: ${result.length}`;
        }
        const errors = [];
        try {
          await translator.translate('a'.repeat(limit + 1));
        } catch (e) {
          if (e.quota !== translator.inputQuota) {
            return 'translate quota mismatch: ' + e.quota;
          }
          errors.push(`${e.name} ${e.requested} ${e.quota}`);
        }
        try {
          for await (const chunk of
                     translator.translateStreaming('a'.repeat(limit + 1))) {
          }
        } catch (e) {
          if (e.quota !== translator.inputQuota) {
            return 'stream quota mismatch: ' + e.quota;
          }
          errors.push(`${e.name} ${e.requested} ${e.quota}`);
        }
        return errors.join('|');
      })();
  )"),
            "QuotaExceededError 262145 262144|QuotaExceededError 262145 "
            "262144");
}

// Tests the limit on translation services per profile, using a long idle
// timeout so the test covers evicting a running-but-idle service.
class OnDeviceTranslationServiceLimitBrowserTest
    : public OnDeviceTranslationPlatformBrowserTest {
 public:
  OnDeviceTranslationServiceLimitBrowserTest()
      : OnDeviceTranslationPlatformBrowserTest({
            {kTranslationAPIServiceIdleTimeout.name, "10m"},
            {"TranslationAPIMaxServiceCount", "2"},
        }) {}
};

IN_PROC_BROWSER_TEST_F(OnDeviceTranslationServiceLimitBrowserTest,
                       ExceedServiceCountLimit) {
  ASSERT_EQ(GetTranslationAPIMaxServiceCount(), 2u);
  installer().set_language_pack_behavior(LanguagePackBehavior::kWait);

  // Start pending downloads sequentially so each iframe consumes its own
  // transient user activation before the next iframe grants one. Wait for the
  // frame-tree activation consume IPC as well as the install request so a
  // late consume IPC cannot clear the next iframe's activation.
  content::RenderFrameHost* frame0 = AddIframe(0);
  StartCreate("en", "es", frame0);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return installer().requested_language_packs().size() == 1u &&
           !frame0->HasTransientUserActivation();
  }));

  content::RenderFrameHost* frame1 = AddIframe(1);
  StartCreate("en", "ja", frame1);
  ASSERT_TRUE(base::test::RunUntil([&] {
    return installer().requested_language_packs().size() == 2u &&
           !frame1->HasTransientUserActivation();
  }));

  // While both service slots are busy waiting on downloads, a third origin
  // cannot get a service.
  content::RenderFrameHost* frame2 = AddIframe(2);
  std::unique_ptr<content::WebContentsConsoleObserver> console_observer =
      ObserveConsole("The translation service count exceeded the limitation.");
  EXPECT_EQ(GetAvailability("en", "es", frame2), "unavailable");
  EXPECT_THAT(CreateAndTranslate("en", "es", "hello", frame2),
              EvalJsResult::ErrorIs(HasSubstr(kNotSupportedCreateError)));
  EXPECT_TRUE(console_observer->Wait());

  // Finish the pending downloads and translate in both iframes so both
  // services start running and then become idle.
  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Es);
  installer().InstallLanguagePackNow(LanguagePackKey::kEn_Ja);
  EXPECT_EQ(content::EvalJs(frame0,
                            "window._createPromise.then(t => {"
                            "  window._translator = t;"
                            "  return t.translate('hello');"
                            "})"),
            "en to es: hello");
  EXPECT_EQ(content::EvalJs(frame1,
                            "window._createPromise.then(t => {"
                            "  window._translator = t;"
                            "  return t.translate('hello');"
                            "})"),
            "en to ja: hello");

  // Both services are warm and idle (10m timeout). `availability()` reports
  // available while keeping origin 0's service running; `create()` then evicts
  // the least-recently-used idle service (origin 0) on demand.
  EXPECT_TRUE(
      GetServiceControllerManager()->IsServiceRunning(GetIframeOrigin(0)));
  EXPECT_TRUE(
      GetServiceControllerManager()->IsServiceRunning(GetIframeOrigin(1)));
  EXPECT_EQ(GetAvailability("en", "es", frame2), "available");
  EXPECT_TRUE(
      GetServiceControllerManager()->IsServiceRunning(GetIframeOrigin(0)));
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello", frame2), "en to es: hello");
  EXPECT_FALSE(
      GetServiceControllerManager()->IsServiceRunning(GetIframeOrigin(0)));
  EXPECT_TRUE(
      GetServiceControllerManager()->IsServiceRunning(GetIframeOrigin(1)));
  EXPECT_TRUE(
      GetServiceControllerManager()->IsServiceRunning(GetIframeOrigin(2)));

  // Origin 0's existing JS translator restarts its service transparently,
  // evicting the now-LRU idle service (origin 1).
  EXPECT_EQ(content::EvalJs(frame0, "window._translator.translate('again')"),
            "en to es: again");
  EXPECT_TRUE(
      GetServiceControllerManager()->IsServiceRunning(GetIframeOrigin(0)));
  EXPECT_FALSE(
      GetServiceControllerManager()->IsServiceRunning(GetIframeOrigin(1)));
}

// Tests that a service stops after its idle timeout even while a JS translator
// remains alive, and transparently restarts on the next translation.
class OnDeviceTranslationServiceIdleTimeoutBrowserTest
    : public OnDeviceTranslationPlatformBrowserTest {
 public:
  OnDeviceTranslationServiceIdleTimeoutBrowserTest()
      : OnDeviceTranslationPlatformBrowserTest({
            {kTranslationAPIServiceIdleTimeout.name, "1s"},
        }) {}
};

IN_PROC_BROWSER_TEST_F(OnDeviceTranslationServiceIdleTimeoutBrowserTest,
                       ServiceEndsWhenIdle) {
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");

  // The service shuts down once idle even though `window._translator` is still
  // alive.
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !GetServiceControllerManager()->IsServiceRunning(GetTestOrigin());
  }));

  // Calling `translate()` on the existing translator restarts the service.
  EXPECT_EQ(content::EvalJs(GetWebContents(),
                            "window._translator.translate('world')"),
            "en to es: world");
  ASSERT_TRUE(base::test::RunUntil([&] {
    return !GetServiceControllerManager()->IsServiceRunning(GetTestOrigin());
  }));
}

// Tests that the service unloads the model of an idle translator, and loads it
// again on the next translation.
class OnDeviceTranslationModelIdleUnloadBrowserTest
    : public OnDeviceTranslationPlatformBrowserTest {
 public:
  // Short, so that the test doesn't wait long. The test doesn't depend on the
  // model staying loaded between two translations.
  OnDeviceTranslationModelIdleUnloadBrowserTest()
      : OnDeviceTranslationPlatformBrowserTest(
            {{kTranslationAPIModelIdleUnloadTimeout.name, "500ms"}}) {}

 protected:
  // Replaces the dictionary of the fake language pack after the model unloads.
  // A loaded model keeps the old file mapped (and on Windows blocks replacing
  // it), whereas reloading reads the new file.
  void ReplaceDictionary(LanguagePackKey language_pack,
                         std::string_view content) {
    base::ScopedAllowBlockingForTesting allow_blocking;
    const base::FilePath pack_dir =
        installer().GetLanguagePackPath(language_pack);
    const base::FilePath new_file = pack_dir.AppendASCII("dict.dat.new");
    ASSERT_TRUE(base::WriteFile(new_file, content));
    // Wait until the service unmaps the old dictionary file on Windows.
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return base::ReplaceFile(new_file, pack_dir.AppendASCII("dict.dat"),
                               nullptr);
    }));
  }

  content::EvalJsResult TranslateAgain(std::string_view input) {
    return content::EvalJs(
        GetWebContents(), JsReplace("window._translator.translate($1)", input));
  }
};

IN_PROC_BROWSER_TEST_F(OnDeviceTranslationModelIdleUnloadBrowserTest,
                       UnloadAndReload) {
  base::HistogramTester histogram_tester;
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");

  // Wait until the model is unloaded: it unloaded more often than it loaded
  // again. On a slow device, it can also unload before the first translation,
  // which then loads it again. Nothing else unloads the model in this test.
  auto total_count = [&](const char* name) {
    return histogram_tester.GetHistogramSamplesSinceCreation(name)
        ->TotalCount();
  };
  ASSERT_TRUE(base::test::RunUntil([&]() {
    content::FetchHistogramsFromChildProcesses();
    // The service process records into shared memory, which this merges.
    metrics::SubprocessMetricsProvider::MergeHistogramDeltasForTesting();
    return total_count("AI.Translation.ModelUnloadReason") >
           total_count("AI.Translation.ModelReloadSuccess");
  }));

  // Replace the dictionary once the model is unloaded so the next translation
  // proves it reloaded from disk.
  ReplaceDictionary(LanguagePackKey::kEn_Es, "reloaded: ");
  EXPECT_EQ(TranslateAgain("two"), "reloaded: two");
  EXPECT_TRUE(GetServiceControllerManager()->IsServiceRunning(GetTestOrigin()));
}

#if defined(TRANSLATE_KIT_ANDROID_BUNDLED_MOCK_LIBRARY)
// Tests `BundledLibrarySource` resolving the bundled `libtranslatekit.so` from
// the APK and running end-to-end translation in the sandboxed service.
class OnDeviceTranslationBundledLibraryBrowserTest
    : public OnDeviceTranslationPlatformBrowserTest {
 protected:
  std::unique_ptr<TranslateKitLibrarySource> CreateLibrarySource() override {
    return TranslateKitLibrarySource::Create();
  }
};

IN_PROC_BROWSER_TEST_F(OnDeviceTranslationBundledLibraryBrowserTest,
                       CreateAndTranslate) {
  EXPECT_EQ(GetAvailability("en", "es"), "downloadable");
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
  EXPECT_EQ(GetAvailability("en", "es"), "available");
}
#endif  // defined(TRANSLATE_KIT_ANDROID_BUNDLED_MOCK_LIBRARY)

}  // namespace

}  // namespace on_device_translation
