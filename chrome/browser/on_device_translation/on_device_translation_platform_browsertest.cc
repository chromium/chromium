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

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/test/run_until.h"
#include "base/threading/thread_restrictions.h"
#include "build/android_buildflags.h"
#include "build/build_config.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/on_device_translation/library_source.h"
#include "chrome/browser/on_device_translation/service_controller_manager_factory.h"
#include "chrome/browser/on_device_translation/test/browser_test_installer.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_manager.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "components/keyed_service/content/browser_context_keyed_service_factory.h"
#include "components/language/core/browser/pref_names.h"
#include "components/on_device_translation/features.h"
#include "components/on_device_translation/installer.h"
#include "components/on_device_translation/public/language_pack.h"
#include "components/on_device_translation/service/test/test_util.h"
#include "components/on_device_translation/service_controller_manager.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/url_loader_interceptor.h"
#include "net/base/network_change_notifier.h"
#include "services/network/test/test_network_connection_tracker.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "third_party/blink/public/common/features_generated.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/bundle_utils.h"
#include "base/android/device_info.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace on_device_translation {

namespace {

using ::content::JsReplace;
using ::testing::ElementsAre;
using ::testing::IsEmpty;

using LanguagePackBehavior = BrowserTestInstaller::LanguagePackBehavior;

constexpr char kTestPageUrl[] = "https://translator.test/index.html";
constexpr char kTestPage[] = "<html><body></body></html>";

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

std::string OnDeviceTranslationPlatformBrowserTest::EvalJsCatchingError(
    const content::ToRenderFrameHost& target,
    std::string_view script,
    int options) {
  return content::EvalJs(target,
                         base::StrCat({R"(
      (async () => {
        try {
          )",
                                       script, R"(
        } catch (e) {
          return e.toString();
        }
      })();
    )"}),
                         options)
      .ExtractString();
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

std::string OnDeviceTranslationPlatformBrowserTest::CreateAndTranslate(
    std::string_view source_language,
    std::string_view target_language,
    std::string_view input,
    const content::ToRenderFrameHost& target) {
  return EvalJsCatchingError(
      target, JsReplace("window._translator = await Translator.create({"
                        "  sourceLanguage: $1, targetLanguage: $2});"
                        "return await window._translator.translate($3);",
                        source_language, target_language, input));
}

std::string OnDeviceTranslationPlatformBrowserTest::CreateAndTranslate(
    std::string_view source_language,
    std::string_view target_language,
    std::string_view input) {
  return CreateAndTranslate(source_language, target_language, input,
                            GetWebContents());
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

std::string OnDeviceTranslationPlatformBrowserTest::TranslateWithStartedCreate(
    std::string_view input) {
  return EvalJsCatchingError(
      GetWebContents(),
      JsReplace("return await (await window._createPromise).translate($1);",
                input));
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
  EXPECT_EQ(
      EvalJsCatchingError(GetWebContents(), JsReplace(R"(
        window._frames = window._frames || {};
        const frame = document.createElement('iframe');
        window._frames[$1] = frame;
        frame.setAttribute('allow', 'translator');
        const loaded = new Promise(resolve => {
          frame.addEventListener('load', () => resolve('loaded'));
        });
        frame.src = $1;
        document.body.appendChild(frame);
        return await loaded;
      )",
                                                      GetIframeUrl(index))),
      "loaded");
  return content::ChildFrameAt(GetWebContents(), index);
}

void OnDeviceTranslationPlatformBrowserTest::RemoveIframe(size_t index) {
  EXPECT_EQ(
      EvalJsCatchingError(GetWebContents(), JsReplace(R"(
        document.body.removeChild(window._frames[$1]);
        return 'removed';
      )",
                                                      GetIframeUrl(index))),
      "removed");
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
  EXPECT_EQ(EvalJsCatchingError(
                GetWebContents(),
                "return await window._translator.translate('world');"),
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
  EXPECT_EQ(EvalJsCatchingError(
                GetWebContents(),
                "return await window._translator.translate('again');"),
            "en to es: again");
}

// Tests `translateStreaming()`. The mock library splits the input into
// sentences at ".", and the translator streams one chunk per sentence.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       TranslateStreaming) {
  EXPECT_EQ(EvalJsCatchingError(GetWebContents(), R"(
      const translator = await Translator.create({
        sourceLanguage: 'en',
        targetLanguage: 'es',
      });
      const chunks = [];
      for await (const chunk of
                 translator.translateStreaming('Sentence one. Sentence two.')) {
        chunks.push(chunk);
      }
      return chunks.join('|');
  )"),
            "en to es: Sentence one| en to es: Sentence two");
}

// Tests parallel `translateStreaming()` calls on one translator.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       ParallelStreamingCalls) {
  EXPECT_EQ(EvalJsCatchingError(GetWebContents(), R"(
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
  )"),
            "en to es: First call en to es: Sentence one|"
            "en to es: Second call en to es: Sentence two");
}

// Tests a translation that fails in the library.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       TranslationFailure) {
  // "SIMULATE_ERROR" makes the mock library fail the translation.
  EXPECT_EQ(CreateAndTranslate("en", "es", "SIMULATE_ERROR"),
            "UnknownError: Other generic failures occurred.");
  // The translator still works.
  EXPECT_EQ(EvalJsCatchingError(
                GetWebContents(),
                "return await window._translator.translate('hello');"),
            "en to es: hello");
}

// Tests that a new translator works after the translation service crashes.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       ServiceCrashWhileTranslating) {
  // "CAUSE_CRASH" makes the mock library crash the service process.
  EXPECT_EQ(CreateAndTranslate("en", "es", "CAUSE_CRASH"),
            "UnknownError: Other generic failures occurred.");
  EXPECT_EQ(EvalJsCatchingError(
                GetWebContents(),
                "return await window._translator.translate('hello');"),
            "UnknownError: Other generic failures occurred.");

  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
}

// Tests a failed language pack download, and a retry that succeeds.
IN_PROC_BROWSER_TEST_F(OnDeviceTranslationPlatformBrowserTest,
                       LanguagePackInstallFails) {
  static constexpr char kCreateError[] =
      "NotSupportedError: Unable to create translator for the given source and "
      "target language.";
  installer().set_language_pack_behavior(LanguagePackBehavior::kFail);
  std::unique_ptr<content::WebContentsConsoleObserver> console_observer =
      ObserveConsole("Failed to download the language pack.");
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), kCreateError);
  EXPECT_TRUE(console_observer->Wait());
  EXPECT_EQ(GetAvailability("en", "es"), "downloadable");

  // The next `create()` asks for the language pack again.
  installer().set_language_pack_behavior(LanguagePackBehavior::kInstall);
  EXPECT_EQ(CreateAndTranslate("en", "es", "hello"), "en to es: hello");
  EXPECT_THAT(installer().requested_language_packs(),
              ElementsAre(LanguagePackKey::kEn_Es, LanguagePackKey::kEn_Es));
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
  EXPECT_EQ(EvalJsCatchingError(frame,
                                "return await (await window._createPromise)"
                                ".translate('world');"),
            "en to es: world");
  EXPECT_THAT(installer().requested_language_packs(),
              ElementsAre(LanguagePackKey::kEn_Es));
}

#if defined(TRANSLATE_KIT_ANDROID_USE_MOCK_LIBRARY)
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
#endif  // defined(TRANSLATE_KIT_ANDROID_USE_MOCK_LIBRARY)

}  // namespace

}  // namespace on_device_translation
