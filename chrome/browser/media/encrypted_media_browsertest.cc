// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <tuple>
#include <utility>

#include "base/command_line.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/media/clear_key_cdm_test_helper.h"
#include "chrome/browser/media/media_browsertest.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/common/pref_names.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/prefs/pref_service.h"
#include "components/ukm/test_ukm_recorder.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "media/base/key_system_names.h"
#include "media/base/media_switches.h"
#include "media/base/test_data_util.h"
#include "media/cdm/clear_key_cdm_common.h"
#include "media/cdm/supported_cdm_versions.h"
#include "media/media_buildflags.h"
#include "net/test/embedded_test_server/embedded_test_server.h"
#include "services/metrics/public/cpp/ukm_builders.h"
#include "third_party/widevine/cdm/buildflags.h"
#include "third_party/widevine/cdm/widevine_cdm_common.h"
#include "ui/gfx/geometry/size.h"

#if BUILDFLAG(ENABLE_LIBRARY_CDMS)
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/service_process_host.h"
#include "content/public/browser/service_process_info.h"
#include "media/mojo/mojom/cdm_service.mojom.h"
#include "services/metrics/public/cpp/ukm_source.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "testing/gmock/include/gmock/gmock.h"
#endif  // BUILDFLAG(ENABLE_LIBRARY_CDMS)

#if BUILDFLAG(IS_WIN)
#include <mfapi.h>

#include "base/win/scoped_co_mem.h"
#include "base/win/windows_version.h"
#include "chrome/browser/media/media_foundation_service_monitor.h"
#include "content/public/browser/gpu_data_manager.h"
#include "gpu/config/gpu_info.h"
#include "media/audio/win/core_audio_util_win.h"
#include "media/base/win/mf_feature_checks.h"
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(ENABLE_LIBRARY_CDMS)
const char kExternalClearKeyInitializeFailKeySystem[] =
    "org.chromium.externalclearkey.initializefail";
#endif  // BUILDFLAG(ENABLE_LIBRARY_CDMS)

// Sessions to load.
const char kNoSessionToLoad[] = "";
#if BUILDFLAG(ENABLE_LIBRARY_CDMS)
const char kPersistentLicense[] = "PersistentLicense";
const char kUnknownSession[] = "UnknownSession";
#endif

// EME-specific test results and errors.
const char kUnitTestSuccess[] = "UNIT_TEST_SUCCESS";
const char16_t kEmeUnitTestFailure16[] = u"UNIT_TEST_FAILURE";
const char kEmeNotSupportedError[] = "NOTSUPPORTEDERROR";
const char16_t kEmeNotSupportedError16[] = u"NOTSUPPORTEDERROR";
const char16_t kEmeGenerateRequestFailed[] = u"EME_GENERATEREQUEST_FAILED";
const char16_t kEmeSessionNotFound16[] = u"EME_SESSION_NOT_FOUND";
const char16_t kEmeLoadFailed[] = u"EME_LOAD_FAILED";
const char kEmeUpdateFailed[] = "EME_UPDATE_FAILED";
const char16_t kEmeUpdateFailed16[] = u"EME_UPDATE_FAILED";
const char16_t kEmeErrorEvent[] = u"EME_ERROR_EVENT";
const char16_t kEmeMessageUnexpectedType[] = u"EME_MESSAGE_UNEXPECTED_TYPE";
const char16_t kEmeRenewalMissingHeader[] = u"EME_RENEWAL_MISSING_HEADER";
#if BUILDFLAG(ENABLE_LIBRARY_CDMS)
const char kEmeSessionClosedAndError[] = "EME_SESSION_CLOSED_AND_ERROR";
const char kEmeSessionNotFound[] = "EME_SESSION_NOT_FOUND";
#if BUILDFLAG(IS_CHROMEOS)
const char kEmeUnitTestFailure[] = "UNIT_TEST_FAILURE";
#endif
#endif

const char kDefaultEmePlayer[] = "eme_player.html";
const char kDefaultMseOnlyEmePlayer[] = "mse_different_containers.html";

#if BUILDFLAG(IS_WIN) && BUILDFLAG(USE_PROPRIETARY_CODECS) && \
    BUILDFLAG(ENABLE_PLATFORM_ENCRYPTED_DOLBY_VISION)
static constexpr wchar_t kDolbyVisionProfile5[] = L"dvhe.05";
static constexpr wchar_t kDolbyVisionProfile8[] = L"dvhe.08";
#endif

#if BUILDFLAG(IS_WIN) && BUILDFLAG(USE_PROPRIETARY_CODECS)
const char kProtectedContentIdPrefPath[] =
    "profile.default_content_setting_values.protected_media_identifier";
const char kProtectedContentIdExceptionPrefPath[] =
    "profile.content_settings.exceptions.protected_media_identifier";
const int kAllowProtectedContentId = 1;
const int kDisallowProtectedContentId = 2;
#endif  // BUILDFLAG(IS_WIN) && BUILDFLAG(USE_PROPRIETARY_CODECS)

// The type of video src used to load media.
enum class SrcType { SRC, MSE };

// Must be in sync with CONFIG_CHANGE_TYPE in eme_player_js/global.js
enum class ConfigChangeType {
  CLEAR_TO_CLEAR = 0,
  CLEAR_TO_ENCRYPTED = 1,
  ENCRYPTED_TO_CLEAR = 2,
  ENCRYPTED_TO_ENCRYPTED = 3,
};

// Whether the video should be not played or played once or twice.
enum class PlayCount { ZERO = 0, ONCE = 1, TWICE = 2 };

using testing::Bool;
using testing::Combine;
using testing::Pair;
using testing::UnitTest;
using testing::UnorderedElementsAre;
using testing::Values;
using testing::WithParamInterface;
using ukm::builders::Media_EME_CdmMetrics;
using ukm::builders::Media_WebMediaPlayerState;

// Base class for encrypted media tests.
class EncryptedMediaTestBase : public MediaBrowserTest {
 public:
  // Occasionally these tests are timing out (see crbug.com/40911995).
  // Overriding the setup/run/teardown methods so that the failures will log
  // when these happen to see if we can get a better understanding of what
  // causes the timeout.
  void SetUp() override {
    LOG(INFO) << __func__;
    MediaBrowserTest::SetUp();
  }

  void TearDown() override {
    LOG(INFO) << __func__;
    MediaBrowserTest::TearDown();
  }

  void SetUpOnMainThread() override {
    LOG(INFO) << __func__;
    MediaBrowserTest::SetUpOnMainThread();
  }

  void TearDownOnMainThread() override {
    LOG(INFO) << __func__;
    MediaBrowserTest::TearDownOnMainThread();
  }

  bool RequiresClearKeyCdm(const std::string& key_system) {
    if (key_system == media::kExternalClearKeyKeySystem) {
      return true;
    }
    // Treat `media::kMediaFoundationClearKeyKeySystem` as a separate key system
    // only for Windows
#if BUILDFLAG(IS_WIN)
    if (key_system == media::kMediaFoundationClearKeyKeySystem) {
      return false;
    }
#endif  // BUILDFLAG(IS_WIN)
    std::string prefix = std::string(media::kExternalClearKeyKeySystem) + '.';
    return key_system.starts_with(prefix);
  }

#if BUILDFLAG(IS_WIN)
  bool IsMediaFoundationClearKey(const std::string& key_system) {
    return (key_system == media::kMediaFoundationClearKeyKeySystem);
  }
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(ENABLE_WIDEVINE)
  bool IsWidevine(const std::string& key_system) {
    return key_system == kWidevineKeySystem;
  }
#endif  // BUILDFLAG(ENABLE_WIDEVINE)

  void RunEncryptedMediaTestPage(const std::string& html_page,
                                 const std::string& key_system,
                                 const base::StringPairs& query_params,
                                 const std::string& expected_title) {
    RunMediaTestPage(html_page, query_params, expected_title, true);
  }

  // Tests |html_page| using |media_file| and |key_system|.
  // When |session_to_load| is not empty, the test will try to load
  // |session_to_load| with stored keys, instead of creating a new session
  // and trying to update it with licenses.
  // When |force_invalid_response| is true, the test will provide invalid
  // responses, which should trigger errors.
  // TODO(xhwang): Find an easier way to pass multiple configuration test
  // options.
  void RunEncryptedMediaTest(const std::string& html_page,
                             const std::string& media_file,
                             const std::string& key_system,
                             SrcType src_type,
                             const std::string& session_to_load,
                             bool force_invalid_response,
                             PlayCount play_count,
                             const std::string& expected_title) {
    base::StringPairs query_params;
    query_params.emplace_back("mediaFile", media_file);
    query_params.emplace_back("mediaType",
                              media::GetMimeTypeForFile(media_file));
    query_params.emplace_back("keySystem", key_system);
    if (src_type == SrcType::MSE) {
      query_params.emplace_back("useMSE", "1");
    }
    if (force_invalid_response) {
      query_params.emplace_back("forceInvalidResponse", "1");
    }
    if (!session_to_load.empty()) {
      query_params.emplace_back("sessionToLoad", session_to_load);
    }
    query_params.emplace_back(
        "playCount", base::NumberToString(static_cast<int>(play_count)));
    RunEncryptedMediaTestPage(html_page, key_system, query_params,
                              expected_title);
  }

  void RunSimpleEncryptedMediaTest(const std::string& media_file,
                                   const std::string& key_system,
                                   SrcType src_type,
                                   PlayCount play_count) {
    std::string expected_title = media::kEndedTitle;
    if (!IsPlayBackPossible(key_system)) {
      expected_title = kEmeUpdateFailed;
    }

    RunEncryptedMediaTest(kDefaultEmePlayer, media_file, key_system, src_type,
                          kNoSessionToLoad, false, play_count, expected_title);
    // Check KeyMessage received for all key systems.
    EXPECT_EQ(true, content::EvalJs(
                        browser()->GetTabStripModel()->GetActiveWebContents(),
                        "document.querySelector('video').receivedKeyMessage;"));
  }

  void RunEncryptedMediaMultipleFileTest(const std::string& key_system,
                                         const std::string& video_file,
                                         const std::string& audio_file,
                                         const std::string& expected_title) {
    if (!IsPlayBackPossible(key_system)) {
      LOG(INFO) << "Skipping test - Test requires video playback.";
      return;
    }

    base::StringPairs query_params;
    query_params.emplace_back("keySystem", key_system);
    query_params.emplace_back("runEncrypted", "1");
    if (!video_file.empty()) {
      query_params.emplace_back("videoFile", video_file);
      query_params.emplace_back("videoFormat",
                                media::GetMimeTypeForFile(video_file));
    }
    if (!audio_file.empty()) {
      query_params.emplace_back("audioFile", audio_file);
      query_params.emplace_back("audioFormat",
                                media::GetMimeTypeForFile(audio_file));
    }

    RunEncryptedMediaTestPage(kDefaultMseOnlyEmePlayer, key_system,
                              query_params, expected_title);
  }

  bool IsPlayBackPossible(const std::string& key_system) {
#if BUILDFLAG(ENABLE_WIDEVINE)
    if (IsWidevine(key_system)) {
      return false;
    }
#endif  // BUILDFLAG(ENABLE_WIDEVINE)
    return true;
  }

 protected:
  // We want to fail quickly when a test fails because an error is encountered.
  void AddWaitForTitles(content::TitleWatcher* title_watcher) override {
    MediaBrowserTest::AddWaitForTitles(title_watcher);
    title_watcher->AlsoWaitForTitle(kEmeUnitTestFailure16);
    title_watcher->AlsoWaitForTitle(kEmeNotSupportedError16);
    title_watcher->AlsoWaitForTitle(kEmeGenerateRequestFailed);
    title_watcher->AlsoWaitForTitle(kEmeSessionNotFound16);
    title_watcher->AlsoWaitForTitle(kEmeLoadFailed);
    title_watcher->AlsoWaitForTitle(kEmeUpdateFailed16);
    title_watcher->AlsoWaitForTitle(kEmeErrorEvent);
    title_watcher->AlsoWaitForTitle(kEmeMessageUnexpectedType);
    title_watcher->AlsoWaitForTitle(kEmeRenewalMissingHeader);
  }

#if BUILDFLAG(IS_CHROMEOS)
  void SetUpCommandLine(base::CommandLine* command_line) override {
    MediaBrowserTest::SetUpCommandLine(command_line);

    // Persistent license is supported on ChromeOS when protected media
    // identifier is allowed which involves a user action. Use this switch to
    // always allow the identifier for testing purpose. Note that the test page
    // is hosted on "127.0.0.1". See net::EmbeddedTestServer for details.
    command_line->AppendSwitchASCII(
        switches::kUnsafelyAllowProtectedMediaIdentifierForDomain, "127.0.0.1");
  }
#endif  // BUILDFLAG(IS_CHROMEOS)

#if BUILDFLAG(ENABLE_LIBRARY_CDMS)
  void SetUpDefaultCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpDefaultCommandLine(command_line);
    command_line->RemoveSwitch(switches::kDisableComponentUpdate);
  }
#endif  // BUILDFLAG(ENABLE_LIBRARY_CDMS)

  void SetUpCommandLineForKeySystem(
      const std::string& key_system,
      base::CommandLine* command_line,
      const std::vector<base::test::FeatureRefAndParams>&
          enable_additional_features = {}) {
    // TODO(crbug.com/40787541): WhatsNewUI might be causing timeouts.
    command_line->AppendSwitch(switches::kNoFirstRun);

    std::vector<base::test::FeatureRefAndParams> enabled_features;

    for (auto feature : enable_additional_features) {
      enabled_features.emplace_back(feature);
    }

#if BUILDFLAG(ENABLE_LIBRARY_CDMS)
    if (RequiresClearKeyCdm(key_system)) {
      RegisterClearKeyCdm(command_line);
      enabled_features.push_back({media::kExternalClearKeyForTesting, {}});
    }
#endif  // BUILDFLAG(ENABLE_LIBRARY_CDMS)

#if BUILDFLAG(IS_WIN)
    if (IsMediaFoundationClearKey(key_system)) {
      RegisterMediaFoundationClearKeyCdm(enabled_features);

      base::FieldTrialParams fallback_params;
      fallback_params["per_site"] = "true";
      enabled_features.emplace_back(media::kHardwareSecureDecryptionFallback,
                                    fallback_params);

      // To enable MediaFoundation playback, tests should run on a hardware GPU
      // other than use a software OpenGL implementation. This can be configured
      // via `switches::kUseGpuInTests` or `--use-gpu-in-tests`.
      if (command_line->HasSwitch(switches::kUseGpuInTests)) {
        // TODO(crbug.com/40896253): Investigate why the video playback doesn't
        // work with `switches::kDisableGpu` and remove this line if possible.
        // For now, `switches::kDisableGpu` should not be set. Otherwise,
        // the video playback will not work with software rendering. Note that
        // this switch is appended to browser_tests.exe by force as a workaround
        // of http://crbug.com/40504416.
        command_line->RemoveSwitch(switches::kDisableGpu);
      }
    }
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(ENABLE_PLATFORM_ENCRYPTED_DOLBY_VISION)
    enabled_features.push_back({media::kPlatformEncryptedDolbyVision, {}});
#endif  // BUILDFLAG(ENABLE_PLATFORM_ENCRYPTED_DOLBY_VISION)

    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features, {});
  }

  base::test::ScopedFeatureList scoped_feature_list_;
};

#if BUILDFLAG(ENABLE_LIBRARY_CDMS)
// Tests encrypted media playback using ExternalClearKey key system with a
// specific library CDM interface version as test parameter:
// - int: CDM interface version to test
class ECKEncryptedMediaTest : public EncryptedMediaTestBase,
                              public WithParamInterface<int> {
 public:
  int GetCdmInterfaceVersion() { return GetParam(); }

  // We use special |key_system| names to do non-playback related tests,
  // e.g. media::kExternalClearKeyPlatformVerificationTestKeySystem is used to
  // test the platform verification.
  void TestNonPlaybackCases(const std::string& key_system,
                            const std::string& expected_title) {
    // Since we do not test playback, arbitrarily choose a test file and source
    // type.
    RunEncryptedMediaTest(kDefaultEmePlayer, "bear-a_enc-a.webm", key_system,
                          SrcType::SRC, kNoSessionToLoad, false,
                          PlayCount::ONCE, expected_title);
  }

  void TestPlaybackCase(const std::string& key_system,
                        const std::string& session_to_load,
                        const std::string& expected_title) {
    RunEncryptedMediaTest(kDefaultEmePlayer, "bear-320x240-v_enc-v.webm",
                          key_system, SrcType::MSE, session_to_load, false,
                          PlayCount::ONCE, expected_title);
  }

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    EncryptedMediaTestBase::SetUpCommandLine(command_line);

    SetUpCommandLineForKeySystem(media::kExternalClearKeyKeySystem,
                                 command_line);
    // Override enabled CDM interface version for testing.
    command_line->AppendSwitchASCII(
        switches::kOverrideEnabledCdmInterfaceVersion,
        base::NumberToString(GetCdmInterfaceVersion()));
  }
};

// Tests FileIO capabilities in Encrypted Media with the following test
// parameters:
// - int: CDM interface version to test
class ECKEncryptedMediaFileIOTest : public EncryptedMediaTestBase,
                                    public WithParamInterface<int> {
 public:
  int GetCdmInterfaceVersion() { return GetParam(); }

  void TestPlaybackCase(const std::string& key_system,
                        const std::string& session_to_load,
                        const std::string& expected_title) {
    RunEncryptedMediaTest(kDefaultEmePlayer, "bear-320x240-v_enc-v.webm",
                          key_system, SrcType::MSE, session_to_load, false,
                          PlayCount::ONCE, expected_title);
  }
  // We use special |key_system| names to do non-playback related tests,
  // e.g. media::kExternalClearKeyFileIOTestKeySystem is used to test file IO.
  void TestNonPlaybackCases(const std::string& key_system,
                            const std::string& expected_title) {
    // Since we do not test playback, arbitrarily choose a test file and source
    // type.
    RunEncryptedMediaTest(kDefaultEmePlayer, "bear-a_enc-a.webm", key_system,
                          SrcType::SRC, kNoSessionToLoad, false,
                          PlayCount::ONCE, expected_title);
  }

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    EncryptedMediaTestBase::SetUpCommandLine(command_line);

    SetUpCommandLineForKeySystem(media::kExternalClearKeyKeySystem,
                                 command_line);

    // Override enabled CDM interface version for testing.
    command_line->AppendSwitchASCII(
        switches::kOverrideEnabledCdmInterfaceVersion,
        base::NumberToString(GetCdmInterfaceVersion()));
  }
};

class ECKEncryptedMediaReportMetricsTest : public EncryptedMediaTestBase,
                                           public WithParamInterface<int> {
 public:
  int GetCdmInterfaceVersion() { return GetParam(); }

  void SetUpOnMainThread() override {
    ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  }

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    EncryptedMediaTestBase::SetUpCommandLine(command_line);

    SetUpCommandLineForKeySystem(media::kExternalClearKeyKeySystem,
                                 command_line);
    // Override enabled CDM interface version for testing.
    command_line->AppendSwitchASCII(
        switches::kOverrideEnabledCdmInterfaceVersion,
        base::NumberToString(GetCdmInterfaceVersion()));
  }

  std::unique_ptr<ukm::TestAutoSetUkmRecorder> ukm_recorder_;
};

// Separate fixture instantiated only for CDM 11, where `ReportMetrics()` is
// supported (avoiding a vacuous idle-timeout wait on CDM 10 and duplicate
// CDM 12 runtime).
class ECKEncryptedMediaIncognitoReportMetricsTest
    : public ECKEncryptedMediaReportMetricsTest {};

namespace {

// Waits for any `CdmServiceBroker` process launched during the test to exit
// cleanly so `~CdmAdapter()` has run before asserting on recorded UKM.
class CdmServiceTerminationWaiter
    : public content::ServiceProcessHost::Observer {
 public:
  CdmServiceTerminationWaiter() {
    content::ServiceProcessHost::AddObserver(this);
  }
  CdmServiceTerminationWaiter(const CdmServiceTerminationWaiter&) = delete;
  CdmServiceTerminationWaiter& operator=(const CdmServiceTerminationWaiter&) =
      delete;
  ~CdmServiceTerminationWaiter() override {
    content::ServiceProcessHost::RemoveObserver(this);
  }

  void WaitForTermination() {
    launch_loop_.Run();
    terminate_loop_.Run();
    EXPECT_FALSE(crashed_);
  }

 private:
  void OnServiceProcessLaunched(
      const content::ServiceProcessInfo& info) override {
    if (info.IsService<media::mojom::CdmServiceBroker>()) {
      ++active_count_;
      launch_loop_.Quit();
    }
  }

  void OnServiceProcessTerminatedNormally(
      const content::ServiceProcessInfo& info) override {
    if (info.IsService<media::mojom::CdmServiceBroker>() && active_count_ > 0 &&
        --active_count_ == 0) {
      terminate_loop_.Quit();
    }
  }

  void OnServiceProcessCrashed(
      const content::ServiceProcessInfo& info) override {
    if (info.IsService<media::mojom::CdmServiceBroker>() && active_count_ > 0) {
      --active_count_;
      crashed_ = true;
      terminate_loop_.Quit();
    }
  }

  int active_count_ = 0;
  bool crashed_ = false;
  base::RunLoop launch_loop_;
  base::RunLoop terminate_loop_;
};

}  // namespace

class EncryptedMediaVisibilityRatioReportTest : public EncryptedMediaTestBase {
 public:
  void SetUpOnMainThread() override {
    EncryptedMediaTestBase::SetUpOnMainThread();
    ukm_recorder_ = std::make_unique<ukm::TestAutoSetUkmRecorder>();
  }

 protected:
  enum class Expectation {
    kZero,
    kGreaterThanZero,
    kPartial,
  };

  void SetUpCommandLine(base::CommandLine* command_line) override {
    EncryptedMediaTestBase::SetUpCommandLine(command_line);
    SetUpCommandLineForKeySystem(
        media::kExternalClearKeyKeySystem, command_line,
        {{media::kEncryptedMediaOcclusionTracking, {}}});
  }

  void TestVisibility(const std::pair<std::string, std::string>& param,
                      Expectation expectation) {
    base::StringPairs query_params;
    query_params.emplace_back("mediaFile", "bear-320x240-av_enc-av.webm");
    query_params.emplace_back("mediaType",
                              "video/webm; codecs=\"vorbis, vp8\"");
    query_params.emplace_back("keySystem", media::kExternalClearKeyKeySystem);
    query_params.emplace_back("useMSE", "1");
    query_params.emplace_back("playCount", "1");
    query_params.emplace_back("stopAfterPlaybackStart", "1");

    if (!param.first.empty()) {
      query_params.push_back(param);
    }

    RunEncryptedMediaTestPage(kDefaultEmePlayer,
                              media::kExternalClearKeyKeySystem, query_params,
                              media::kEndedTitle);

    base::RunLoop run_loop;
    ukm_recorder_->SetOnAddEntryCallback(Media_WebMediaPlayerState::kEntryName,
                                         run_loop.QuitClosure());

    browser()->GetTabStripModel()->CloseWebContentsAt(
        0, TabCloseTypes::CLOSE_USER_GESTURE);
    run_loop.Run();

    auto wmps_entries = ukm_recorder_->GetEntries(
        Media_WebMediaPlayerState::kEntryName,
        {Media_WebMediaPlayerState::kIsEMEName,
         Media_WebMediaPlayerState::kVisibilityRatioAtPlaybackStartName});

    ASSERT_EQ(1u, wmps_entries.size());

    const auto& metrics = wmps_entries[0].metrics;
    auto is_eme_it = metrics.find(Media_WebMediaPlayerState::kIsEMEName);

    ASSERT_NE(is_eme_it, metrics.end());
    EXPECT_EQ(is_eme_it->second, 1);

    auto playback_start_it = metrics.find(
        Media_WebMediaPlayerState::kVisibilityRatioAtPlaybackStartName);
    ASSERT_NE(playback_start_it, metrics.end());

    if (expectation == Expectation::kZero) {
      EXPECT_EQ(playback_start_it->second, 0);
    } else if (expectation == Expectation::kGreaterThanZero) {
      EXPECT_GT(playback_start_it->second, 0);
    } else if (expectation == Expectation::kPartial) {
      EXPECT_GT(playback_start_it->second, 0);
      EXPECT_LT(playback_start_it->second, 100);
    }
  }

  std::unique_ptr<ukm::TestAutoSetUkmRecorder> ukm_recorder_;
};

// Tests encrypted media playback with output protection using ExternalClearKey
// key system with a specific display surface to be captured specified as the
// test parameter.
class ECKEncryptedMediaOutputProtectionTest
    : public EncryptedMediaTestBase,
      public WithParamInterface<const char*> {
 public:
  void TestOutputProtection(bool create_recorder_before_media_keys) {
#if BUILDFLAG(IS_CHROMEOS)
    // QueryOutputProtectionStatus() is known to fail on Linux Chrome OS builds.
    std::string expected_title = kEmeUnitTestFailure;
#else
    std::string expected_title = kUnitTestSuccess;
#endif

    base::StringPairs query_params;
    if (create_recorder_before_media_keys) {
      query_params.emplace_back("createMediaRecorderBeforeMediaKeys", "1");
    }
    RunMediaTestPage("eme_and_get_display_media.html", query_params,
                     expected_title, /*http=*/true,
                     /*with_transient_activation=*/true);

    // Stop display capture and wait for ScreenCaptureNotificationUIViews to
    // close before QuitBrowsers() tears down the browser window.
    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    ASSERT_TRUE(web_contents);
    scoped_refptr<MediaStreamCaptureIndicator> indicator =
        MediaCaptureDevicesDispatcher::GetInstance()
            ->GetMediaStreamCaptureIndicator();
    indicator->StopMediaCapturing(web_contents,
                                  MediaStreamCaptureIndicator::kDisplayMedia);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return !indicator->IsCapturingTab(web_contents) &&
             !indicator->IsCapturingWindow(web_contents) &&
             !indicator->IsCapturingDisplay(web_contents);
    }));
  }

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    EncryptedMediaTestBase::SetUpCommandLine(command_line);
    SetUpCommandLineForKeySystem(media::kExternalClearKeyKeySystem,
                                 command_line);
    // The output protection tests create a MediaRecorder on a MediaStream,
    // so this allows for a fake stream to be created.
    command_line->AppendSwitch(switches::kUseFakeUIForMediaStream);
    command_line->AppendSwitchASCII(
        switches::kUseFakeDeviceForMediaStream,
        base::StringPrintf("display-media-type=%s", GetParam()));
  }
};

class ECKIncognitoEncryptedMediaTest : public EncryptedMediaTestBase {
 public:
  void TestNonPlaybackCases(const std::string& key_system,
                            const std::string& expected_title) {
    // Since we do not test playback, arbitrarily choose a test file and source
    // type.
    RunEncryptedMediaTest(kDefaultEmePlayer, "bear-a_enc-a.webm", key_system,
                          SrcType::SRC, kNoSessionToLoad, false,
                          PlayCount::ONCE, expected_title);
  }

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    EncryptedMediaTestBase::SetUpCommandLine(command_line);
    SetUpCommandLineForKeySystem(media::kExternalClearKeyKeySystem,
                                 command_line);
    command_line->AppendSwitch(switches::kIncognito);
  }
};

class ECKIncognitoEncryptedMediaFileIOTest : public EncryptedMediaTestBase {
 public:
  // We use special |key_system| names to do non-playback related tests,
  // e.g. media::kExternalClearKeyFileIOTestKeySystem is used to test file IO.
  void TestNonPlaybackCases(const std::string& key_system,
                            const std::string& expected_title) {
    // Since we do not test playback, arbitrarily choose a test file and source
    // type.
    RunEncryptedMediaTest(kDefaultEmePlayer, "bear-a_enc-a.webm", key_system,
                          SrcType::SRC, kNoSessionToLoad, false,
                          PlayCount::ONCE, expected_title);
  }

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    EncryptedMediaTestBase::SetUpCommandLine(command_line);
    SetUpCommandLineForKeySystem(media::kExternalClearKeyKeySystem,
                                 command_line);
    command_line->AppendSwitch(switches::kIncognito);
  }
};
#endif  // BUILDFLAG(ENABLE_LIBRARY_CDMS)

#if BUILDFLAG(IS_WIN)
// Tests encrypted media playback using ClearKey key system while
// the MediaFoundationForClear feature is enabled. This ensures
// proper renderer selection occurs when Media Foundation Renderer
// is set as the default but the playback requires another (e.g.
// default) renderer.
// TODO(crbug.com/40267198): We should create a browser test suite
// intended explicitly for Media Foundation scenarios and move
// the MFClearEncryptedMediaTest tests there.
class MFClearEncryptedMediaTest : public EncryptedMediaTestBase {
 public:
  void TestSimplePlayback(const std::string& encrypted_media) {
    RunSimpleEncryptedMediaTest(encrypted_media, media::kClearKeyKeySystem,
                                SrcType::SRC, PlayCount::ONCE);
  }

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    EncryptedMediaTestBase::SetUpCommandLine(command_line);
    // Add MediaFoundationClearPlayback feature to enablement list.
    std::vector<base::test::FeatureRefAndParams> mf_clear;
    mf_clear.push_back({media::kMediaFoundationClearPlayback, {}});
    SetUpCommandLineForKeySystem(media::kExternalClearKeyKeySystem,
                                 command_line, mf_clear);
  }
};
#endif  // BUILDFLAG(IS_WIN)

// A base class for parameterized encrypted media tests. Subclasses must
// override `CurrentKeySystem()` and `CurrentSourceType()`.
class ParameterizedEncryptedMediaTestBase : public EncryptedMediaTestBase {
 public:
  virtual std::string CurrentKeySystem() = 0;
  virtual SrcType CurrentSourceType() = 0;

  void TestSimplePlayback(const std::string& encrypted_media) {
    RunSimpleEncryptedMediaTest(encrypted_media, CurrentKeySystem(),
                                CurrentSourceType(), PlayCount::ONCE);
  }

  void TestMultiplePlayback(const std::string& encrypted_media) {
    DCHECK(IsPlayBackPossible(CurrentKeySystem()));
    RunEncryptedMediaTest(kDefaultEmePlayer, encrypted_media,
                          CurrentKeySystem(), CurrentSourceType(),
                          kNoSessionToLoad, false, PlayCount::TWICE,
                          media::kEndedTitle);
  }

  void RunInvalidResponseTest() {
    RunEncryptedMediaTest(kDefaultEmePlayer, "bear-320x240-opus-av_enc-av.webm",
                          CurrentKeySystem(), CurrentSourceType(),
                          kNoSessionToLoad, true, PlayCount::ONCE,
                          kEmeUpdateFailed);
  }

  void TestFrameSizeChange() {
    RunEncryptedMediaTest("encrypted_frame_size_change.html",
                          "frame_size_change-av_enc-v.webm", CurrentKeySystem(),
                          CurrentSourceType(), kNoSessionToLoad, false,
                          PlayCount::ONCE, media::kEndedTitle);
  }

  void TestConfigChange(ConfigChangeType config_change_type) {
    DCHECK_EQ(CurrentSourceType(), SrcType::MSE)
        << "Config change only happens when using MSE.";
    DCHECK(IsPlayBackPossible(CurrentKeySystem()))
        << "ConfigChange test requires video playback.";

    base::StringPairs query_params;
    query_params.emplace_back("keySystem", CurrentKeySystem());
    query_params.emplace_back(
        "configChangeType",
        base::NumberToString(static_cast<int>(config_change_type)));
    RunEncryptedMediaTestPage("mse_config_change.html", CurrentKeySystem(),
                              query_params, media::kEndedTitle);
  }

  void TestPolicyCheck() {
    base::StringPairs query_params;
    // We do not care about playback so choose an arbitrary media file.
    std::string media_file = "bear-a_enc-a.webm";
    query_params.emplace_back("mediaFile", media_file);
    query_params.emplace_back("mediaType",
                              media::GetMimeTypeForFile(media_file));
    if (CurrentSourceType() == SrcType::MSE) {
      query_params.emplace_back("useMSE", "1");
    }
    query_params.emplace_back("keySystem", CurrentKeySystem());
    query_params.emplace_back("policyCheck", "1");

    RunEncryptedMediaTestPage(kDefaultEmePlayer, CurrentKeySystem(),
                              query_params, kUnitTestSuccess);
  }

  void TestDifferentContainers(const std::string& video_media_file,
                               const std::string& audio_media_file) {
    DCHECK_EQ(CurrentSourceType(), SrcType::MSE);
    RunEncryptedMediaMultipleFileTest(CurrentKeySystem(), video_media_file,
                                      audio_media_file, media::kEndedTitle);
  }

  void DisableEncryptedMedia() {
    PrefService* pref_service = browser()->GetProfile()->GetPrefs();
    pref_service->SetBoolean(prefs::kEnableEncryptedMedia, false);
  }

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    EncryptedMediaTestBase::SetUpCommandLine(command_line);
    SetUpCommandLineForKeySystem(CurrentKeySystem(), command_line);
  }
};

// Tests encrypted media playback with a combination of parameters:
// - char*: Key system name.
// - SrcType: Use MSE or SRC.
//
// Note:
// 1. Only parameterized (*_P) tests can be used. Non-parameterized (*_F)
// tests will crash at GetParam().
// 2. For key systems backed by library CDMs, the latest CDM interface version
// supported by both the CDM and Chromium will be used.
class EncryptedMediaTest
    : public ParameterizedEncryptedMediaTestBase,
      public WithParamInterface<std::tuple<const char*, SrcType>> {
 public:
  std::string CurrentKeySystem() override { return std::get<0>(GetParam()); }
  SrcType CurrentSourceType() override { return std::get<1>(GetParam()); }
};

// Similar to EncryptedMediaTest, but the source type is always MSE. This is
// needed because many tests can only work with MSE (not with SRC), e.g.
// encrypted MP4, see http://crbug.com/40960332. Use this class for those tests
// so we don't have to start the test and then skip it.
class MseEncryptedMediaTest : public ParameterizedEncryptedMediaTestBase,
                              public WithParamInterface<const char*> {
 public:
  std::string CurrentKeySystem() override { return GetParam(); }
  SrcType CurrentSourceType() override { return SrcType::MSE; }
};

INSTANTIATE_TEST_SUITE_P(MSE_ClearKey,
                         EncryptedMediaTest,
                         Combine(Values(media::kClearKeyKeySystem),
                                 Values(SrcType::MSE)));

INSTANTIATE_TEST_SUITE_P(MSE_ClearKey,
                         MseEncryptedMediaTest,
                         Values(media::kClearKeyKeySystem));

// External Clear Key is currently only used on platforms that use library CDMs.
#if BUILDFLAG(ENABLE_LIBRARY_CDMS)
INSTANTIATE_TEST_SUITE_P(SRC_ExternalClearKey,
                         EncryptedMediaTest,
                         Combine(Values(media::kExternalClearKeyKeySystem),
                                 Values(SrcType::SRC)));

INSTANTIATE_TEST_SUITE_P(MSE_ExternalClearKey,
                         EncryptedMediaTest,
                         Combine(Values(media::kExternalClearKeyKeySystem),
                                 Values(SrcType::MSE)));

INSTANTIATE_TEST_SUITE_P(MSE_ExternalClearKey,
                         MseEncryptedMediaTest,
                         Values(media::kExternalClearKeyKeySystem));
#else   // BUILDFLAG(ENABLE_LIBRARY_CDMS)
// To reduce test time, only run ClearKey SRC tests when we are not running
// ExternalClearKey SRC tests.
INSTANTIATE_TEST_SUITE_P(SRC_ClearKey,
                         EncryptedMediaTest,
                         Combine(Values(media::kClearKeyKeySystem),
                                 Values(SrcType::SRC)));
#endif  // BUILDFLAG(ENABLE_LIBRARY_CDMS)

#if BUILDFLAG(BUNDLE_WIDEVINE_CDM)
INSTANTIATE_TEST_SUITE_P(MSE_Widevine,
                         EncryptedMediaTest,
                         Combine(Values(kWidevineKeySystem),
                                 Values(SrcType::MSE)));

INSTANTIATE_TEST_SUITE_P(MSE_Widevine,
                         MseEncryptedMediaTest,
                         Values(kWidevineKeySystem));
#endif  // BUILDFLAG(BUNDLE_WIDEVINE_CDM)

IN_PROC_BROWSER_TEST_P(EncryptedMediaTest, Playback_WebM_VP8) {
#if BUILDFLAG(ENABLE_WIDEVINE)
  if (IsWidevine(CurrentKeySystem())) {
    GTEST_SKIP() << "VP8 is disabled for Widevine.";
  }
#endif  // BUILDFLAG(ENABLE_WIDEVINE)
  static constexpr const char* kMediaFiles[] = {
      "bear-320x240-av_enc-a.webm",
      "bear-320x240-av_enc-av.webm",
      "bear-320x240-av_enc-v.webm",
  };
  for (const char* media_file : kMediaFiles) {
    SCOPED_TRACE(media_file);
    TestSimplePlayback(media_file);
  }
}

IN_PROC_BROWSER_TEST_P(EncryptedMediaTest, Playback_WebM) {
  static constexpr const char* kMediaFiles[] = {
      "bear-320x240-v-vp9_fullsample_enc-v.webm",
      "bear-320x240-v-vp9_subsample_enc-v.webm",
      "bear-320x240-opus-av_enc-av.webm",
      "bear-320x240-opus-av_enc-v.webm",
#if BUILDFLAG(ENABLE_AV1_DECODER)
      "bear-av1-cenc.webm",
      "bear-av1-320x180-10bit-cenc.webm",
#endif  // BUILDFLAG(ENABLE_AV1_DECODER)
  };
  for (const char* media_file : kMediaFiles) {
    SCOPED_TRACE(media_file);
    TestSimplePlayback(media_file);
  }
}

IN_PROC_BROWSER_TEST_P(EncryptedMediaTest, Playback_Multiple_VideoAudio_WebM) {
  if (!IsPlayBackPossible(CurrentKeySystem())) {
    GTEST_SKIP() << "Playback_Multiple test requires playback.";
  }

  TestMultiplePlayback("bear-320x240-av_enc-av.webm");
}

IN_PROC_BROWSER_TEST_P(MseEncryptedMediaTest, Playback_MP4) {
  static constexpr const char* kMediaFiles[] = {
      "bear-flac-cenc.mp4",
      "bear-opus-cenc.mp4",
#if BUILDFLAG(ENABLE_AV1_DECODER)
      "bear-av1-cenc.mp4",
      "bear-av1-320x180-10bit-cenc.mp4",
#endif  // BUILDFLAG(ENABLE_AV1_DECODER)
#if BUILDFLAG(USE_PROPRIETARY_CODECS)
      "bear-640x360-v_frag-cenc.mp4",
      "bear-640x360-v_frag-cenc-mdat.mp4",
      "bear-640x360-v_frag-cbcs.mp4",
#endif  // BUILDFLAG(USE_PROPRIETARY_CODECS)
  };
  for (const char* media_file : kMediaFiles) {
    SCOPED_TRACE(media_file);
    TestSimplePlayback(media_file);
  }
}

// TODO(crbug.com/40116010): Flaky on multiple platforms.
IN_PROC_BROWSER_TEST_P(MseEncryptedMediaTest,
                       DISABLED_Playback_VideoOnly_MP4_VP9) {
  TestSimplePlayback("bear-320x240-v_frag-vp9-cenc.mp4");
}

#if BUILDFLAG(IS_MAC)
// TODO(crbug.com/40197943): Fails on dcheck-enabled builds on 11.0.
#define MAYBE_Playback_VideoOnly_WebM_VP9Profile2 \
  DISABLED_Playback_VideoOnly_WebM_VP9Profile2
#else
#define MAYBE_Playback_VideoOnly_WebM_VP9Profile2 \
  Playback_VideoOnly_WebM_VP9Profile2
#endif
IN_PROC_BROWSER_TEST_P(EncryptedMediaTest,
                       MAYBE_Playback_VideoOnly_WebM_VP9Profile2) {
  TestSimplePlayback("bear-320x240-v-vp9_profile2_subsample_cenc-v.webm");
}

#if BUILDFLAG(IS_MAC)
// TODO(crbug.com/40197943): Fails on dcheck-enabled builds on 11.0.
#define MAYBE_Playback_VideoOnly_MP4_VP9Profile2 \
  DISABLED_Playback_VideoOnly_MP4_VP9Profile2
#else
#define MAYBE_Playback_VideoOnly_MP4_VP9Profile2 \
  Playback_VideoOnly_MP4_VP9Profile2
#endif
IN_PROC_BROWSER_TEST_P(MseEncryptedMediaTest,
                       MAYBE_Playback_VideoOnly_MP4_VP9Profile2) {
  TestSimplePlayback("bear-320x240-v-vp9_profile2_subsample_cenc-v.mp4");
}

IN_PROC_BROWSER_TEST_P(EncryptedMediaTest, InvalidResponseKeyError) {
  RunInvalidResponseTest();
}

// This is not really an "encrypted" media test. Keep it here for completeness.
IN_PROC_BROWSER_TEST_P(MseEncryptedMediaTest, ConfigChangeVideo) {
  LOG(INFO) << UnitTest::GetInstance()->current_test_info()->name();
  if (!IsPlayBackPossible(CurrentKeySystem())) {
    GTEST_SKIP() << "ConfigChange test requires video playback.";
  }

  struct ConfigChangeCase {
    const char* name;
    ConfigChangeType type;
  };
  static constexpr ConfigChangeCase kCases[] = {
      {"CLEAR_TO_CLEAR", ConfigChangeType::CLEAR_TO_CLEAR},
      {"CLEAR_TO_ENCRYPTED", ConfigChangeType::CLEAR_TO_ENCRYPTED},
      {"ENCRYPTED_TO_CLEAR", ConfigChangeType::ENCRYPTED_TO_CLEAR},
      {"ENCRYPTED_TO_ENCRYPTED", ConfigChangeType::ENCRYPTED_TO_ENCRYPTED},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    TestConfigChange(test_case.type);
  }
}

IN_PROC_BROWSER_TEST_P(EncryptedMediaTest, FrameSizeChangeVideo) {
  LOG(INFO) << UnitTest::GetInstance()->current_test_info()->name();
  if (!IsPlayBackPossible(CurrentKeySystem())) {
    GTEST_SKIP() << "FrameSizeChange test requires video playback.";
  }

  TestFrameSizeChange();
}

// Only use MSE since this is independent to the demuxer.
IN_PROC_BROWSER_TEST_P(MseEncryptedMediaTest, PolicyCheck) {
  TestPolicyCheck();
}

// Only use MSE since this is independent to the demuxer.
IN_PROC_BROWSER_TEST_P(MseEncryptedMediaTest, RemoveTemporarySession) {
  if (!IsPlayBackPossible(CurrentKeySystem())) {
    GTEST_SKIP() << "RemoveTemporarySession test requires license server.";
  }

  base::StringPairs query_params{{"keySystem", CurrentKeySystem()}};
  RunEncryptedMediaTestPage("eme_remove_session_test.html", CurrentKeySystem(),
                            query_params, media::kEndedTitle);
}

// Only use MSE since this is independent to the demuxer.
IN_PROC_BROWSER_TEST_P(MseEncryptedMediaTest, EncryptedMediaDisabled) {
  DisableEncryptedMedia();

  // Clear Key key system is always supported.
  std::string expected_title = media::IsClearKey(CurrentKeySystem())
                                   ? media::kEndedTitle
                                   : kEmeNotSupportedError;

  RunEncryptedMediaTest(kDefaultEmePlayer, "bear-a_enc-a.webm",
                        CurrentKeySystem(), CurrentSourceType(),
                        kNoSessionToLoad, false, PlayCount::ONCE,
                        expected_title);
}

#if BUILDFLAG(USE_PROPRIETARY_CODECS)

IN_PROC_BROWSER_TEST_P(MseEncryptedMediaTest,
                       Playback_MixedContainersAndSchemes) {
  struct ContainerPair {
    const char* video_file;
    const char* audio_file;
  };
  static constexpr ContainerPair kPairs[] = {
      {"bear-640x360-v_frag-cenc.mp4", "bear-320x240-audio-only.webm"},
      {"bear-320x240-video-only.webm", "bear-640x360-a_frag-cenc.mp4"},
      {"bear-320x240-v_enc-v.webm", "bear-640x360-a_frag-cenc.mp4"},
      {"bear-640x360-v_frag-cbcs.mp4", "bear-640x360-a_frag-cenc.mp4"},
      {"bear-640x360-v_frag-cenc.mp4", "bear-640x360-a_frag-cbcs.mp4"},
  };
  for (const auto& pair : kPairs) {
    SCOPED_TRACE(testing::Message()
                 << pair.video_file << " + " << pair.audio_file);
    TestDifferentContainers(pair.video_file, pair.audio_file);
  }
}

#endif  // BUILDFLAG(USE_PROPRIETARY_CODECS)

#if BUILDFLAG(ENABLE_LIBRARY_CDMS)

// Test CDM_10 through CDM_12.
static_assert(media::CheckSupportedCdmInterfaceVersions(10, 12),
              "Mismatch between implementation and test coverage");
INSTANTIATE_TEST_SUITE_P(CDM_10, ECKEncryptedMediaTest, Values(10));
INSTANTIATE_TEST_SUITE_P(CDM_11, ECKEncryptedMediaTest, Values(11));
INSTANTIATE_TEST_SUITE_P(CDM_12, ECKEncryptedMediaTest, Values(12));
INSTANTIATE_TEST_SUITE_P(CDM_10, ECKEncryptedMediaFileIOTest, Values(10));
INSTANTIATE_TEST_SUITE_P(CDM_11, ECKEncryptedMediaFileIOTest, Values(11));
INSTANTIATE_TEST_SUITE_P(CDM_12, ECKEncryptedMediaFileIOTest, Values(12));

INSTANTIATE_TEST_SUITE_P(CDM_10,
                         ECKEncryptedMediaReportMetricsTest,
                         Values(10));
INSTANTIATE_TEST_SUITE_P(CDM_11,
                         ECKEncryptedMediaReportMetricsTest,
                         Values(11));
INSTANTIATE_TEST_SUITE_P(CDM_12,
                         ECKEncryptedMediaReportMetricsTest,
                         Values(12));

IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaReportMetricsTest, RecordUkmTest) {
  base::RunLoop run_loop;

  // The ReportMetrics functionality only works in v11 and onwards, so verify
  // that in v10, RecordUkm is not called and the Cdm Metrics UKM is not set.
  if (GetCdmInterfaceVersion() > 10) {
    ukm_recorder_->SetOnAddEntryCallback(Media_EME_CdmMetrics::kEntryName,
                                         run_loop.QuitClosure());
    RunSimpleEncryptedMediaTest("bear-320x240-av_enc-a.webm",
                                media::kExternalClearKeyKeySystem, SrcType::SRC,
                                PlayCount::ONCE);
    browser()->GetTabStripModel()->CloseWebContentsAt(
        0, TabCloseTypes::CLOSE_USER_GESTURE);
    run_loop.Run();

    auto report_metric_entries = ukm_recorder_->GetEntries(
        Media_EME_CdmMetrics::kEntryName,
        {
            Media_EME_CdmMetrics::kCertificateSerialNumberName,
            Media_EME_CdmMetrics::kDecoderBypassBlockCountName,
            Media_EME_CdmMetrics::kDecoderCheck1SuccessCountName,
            Media_EME_CdmMetrics::kDecoderCheck1WarningCountName,
            Media_EME_CdmMetrics::kDecoderCheck1ErrorCountName,
            Media_EME_CdmMetrics::kKeySystemDataTime1Name,
            Media_EME_CdmMetrics::kKeySystemDataTime2Name,
            Media_EME_CdmMetrics::kKeySystemDataTime3Name,
            Media_EME_CdmMetrics::kKeySystemDataBool1Name,
            Media_EME_CdmMetrics::kLicenseSdkVersionName,
            Media_EME_CdmMetrics::kNumberOfOnMessageEventsName,
            Media_EME_CdmMetrics::kNumberOfUpdateCallsName,
        });

    ASSERT_EQ(report_metric_entries.size(), 1u);

    EXPECT_EQ(ukm::GetSourceIdType(report_metric_entries[0].source_id),
              ukm::SourceIdType::CDM_ID);

    // The ClearKey cdm does not report kCertificateSerialNumber or
    // kDecoderBypassBlockCount, so the entries should not even be set in the
    // ukm data.
    EXPECT_THAT(
        report_metric_entries[0].metrics,
        UnorderedElementsAre(
            Pair(Media_EME_CdmMetrics::kLicenseSdkVersionName, 12345),
            Pair(Media_EME_CdmMetrics::kNumberOfOnMessageEventsName, 1),
            Pair(Media_EME_CdmMetrics::kNumberOfUpdateCallsName, 1),
            Pair(Media_EME_CdmMetrics::kDecoderCheck1SuccessCountName, 1),
            Pair(Media_EME_CdmMetrics::kKeySystemDataTime1Name, 111),
            Pair(Media_EME_CdmMetrics::kKeySystemDataTime2Name, 222),
            Pair(Media_EME_CdmMetrics::kKeySystemDataTime3Name, 333),
            Pair(Media_EME_CdmMetrics::kKeySystemDataBool1Name, 1)));
  } else {
    // Wait for a standard media metric to ensure the reporting pipeline has
    // flushed.
    ukm_recorder_->SetOnAddEntryCallback(Media_WebMediaPlayerState::kEntryName,
                                         run_loop.QuitClosure());
    RunSimpleEncryptedMediaTest("bear-320x240-av_enc-a.webm",
                                media::kExternalClearKeyKeySystem, SrcType::SRC,
                                PlayCount::ONCE);
    browser()->GetTabStripModel()->CloseWebContentsAt(
        0, TabCloseTypes::CLOSE_USER_GESTURE);
    run_loop.Run();

    auto report_metric_entries =
        ukm_recorder_->GetEntries(Media_EME_CdmMetrics::kEntryName, {});
    EXPECT_EQ(report_metric_entries.size(), 0u);
  }
}

INSTANTIATE_TEST_SUITE_P(CDM_11,
                         ECKEncryptedMediaIncognitoReportMetricsTest,
                         Values(11));

IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaIncognitoReportMetricsTest,
                       DoesNotRecordUkmAfterIncognitoClose) {
  BrowserWindowInterface* regular_browser = browser();
  ASSERT_FALSE(regular_browser->GetProfile()->IsOffTheRecord());

  CdmServiceTerminationWaiter cdm_waiter;
  BrowserWindowInterface* incognito_browser = CreateIncognitoBrowser();
  ASSERT_TRUE(incognito_browser);
  ASSERT_TRUE(incognito_browser->GetProfile()->IsOffTheRecord());

  SetBrowser(incognito_browser);
  RunSimpleEncryptedMediaTest("bear-320x240-av_enc-a.webm",
                              media::kExternalClearKeyKeySystem, SrcType::SRC,
                              PlayCount::ONCE);
  SetBrowser(regular_browser);
  ASSERT_FALSE(HasFailure());

  CloseBrowserSynchronously(incognito_browser);
  cdm_waiter.WaitForTermination();

  for (const auto& [id, source] : ukm_recorder_->GetSources()) {
    EXPECT_NE(ukm::SourceIdType::CDM_ID, ukm::GetSourceIdType(id))
        << "Leaked Incognito CDM_ID source URL: " << source->url();
  }
  EXPECT_THAT(ukm_recorder_->GetEntriesByName(Media_EME_CdmMetrics::kEntryName),
              testing::IsEmpty());
}

IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaTest, InitializeCDMFail) {
  TestNonPlaybackCases(kExternalClearKeyInitializeFailKeySystem,
                       kEmeNotSupportedError);
}

// When CDM crashes, we should still get a decode error and all sessions should
// be closed.
IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaTest, CDMCrashDuringDecode) {
  TestNonPlaybackCases(media::kExternalClearKeyCrashKeySystem,
                       kEmeSessionClosedAndError);
}

IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaTest, PlatformVerificationTest) {
  TestNonPlaybackCases(
      media::kExternalClearKeyPlatformVerificationTestKeySystem,
      kUnitTestSuccess);
}

IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaFileIOTest, FileIOTest) {
  TestNonPlaybackCases(media::kExternalClearKeyFileIOTestKeySystem,
                       kUnitTestSuccess);
}

IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaTest, MessageTypeTest) {
  TestPlaybackCase(media::kExternalClearKeyMessageTypeTestKeySystem,
                   kNoSessionToLoad, media::kEndedTitle);
  // Expects 3 message types: 'license-request', 'license-renewal' and
  // 'individualization-request'.
  EXPECT_EQ(3,
            content::EvalJs(
                browser()->GetTabStripModel()->GetActiveWebContents(),
                "document.querySelector('video').receivedMessageTypes.size;"));
}

// Exercises Storage Path, so use ECKEncryptedMediaFileIOTest
IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaFileIOTest, LoadPersistentLicense) {
  TestPlaybackCase(media::kExternalClearKeyKeySystem, kPersistentLicense,
                   media::kEndedTitle);
}

// Exercises Storage Path, so use ECKEncryptedMediaFileIOTest
IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaFileIOTest, LoadUnknownSession) {
  TestPlaybackCase(media::kExternalClearKeyKeySystem, kUnknownSession,
                   kEmeSessionNotFound);
}

IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaTest, LoadSessionAfterClose) {
  base::StringPairs query_params{
      {"keySystem", media::kExternalClearKeyKeySystem}};
  RunEncryptedMediaTestPage("eme_load_session_after_close_test.html",
                            media::kExternalClearKeyKeySystem, query_params,
                            media::kEndedTitle);
}

IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaTest, DecryptOnly) {
  static constexpr const char* kMediaFiles[] = {
      "bear-320x240-av_enc-av.webm",
      "bear-320x240-v_frag-vp9-cenc.mp4",
#if BUILDFLAG(USE_PROPRIETARY_CODECS)
      // 'cbcs' decryption is supported on CDM 10 or later as long as the
      // appropriate buildflag is enabled.
      "bear-640x360-v_frag-cbcs.mp4",
#endif  // BUILDFLAG(USE_PROPRIETARY_CODECS)
  };
  for (const char* media_file : kMediaFiles) {
    SCOPED_TRACE(media_file);
    RunSimpleEncryptedMediaTest(media_file,
                                media::kExternalClearKeyDecryptOnlyKeySystem,
                                SrcType::MSE, PlayCount::ONCE);
  }
}

#if BUILDFLAG(USE_PROPRIETARY_CODECS)

// Encryption Scheme tests. ClearKey key system is covered in
// content/browser/media/encrypted_media_browsertest.cc.
IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaTest, Playback_EncryptionSchemes) {
  struct EncryptionSchemeCase {
    const char* name;
    const char* video_file;
    const char* audio_file;
    const char* expected_title;
  };
  static constexpr EncryptionSchemeCase kCases[] = {
      {"CENC", "bear-640x360-v_frag-cenc.mp4", "bear-640x360-a_frag-cenc.mp4",
       media::kEndedTitle},
      {"CBC1", "bear-640x360-v_frag-cbc1.mp4", "", media::kErrorTitle},
      {"CENS", "bear-640x360-v_frag-cens.mp4", "", media::kErrorTitle},
      // 'cbcs' decryption is supported on CDM 10 or later as long as the
      // appropriate buildflag is enabled.
      {"CBCS", "bear-640x360-v_frag-cbcs.mp4", "bear-640x360-a_frag-cbcs.mp4",
       media::kEndedTitle},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    RunEncryptedMediaMultipleFileTest(
        media::kExternalClearKeyKeySystem, test_case.video_file,
        test_case.audio_file, test_case.expected_title);
  }
}

#endif  // BUILDFLAG(USE_PROPRIETARY_CODECS)

#if BUILDFLAG(ENABLE_CDM_HOST_VERIFICATION)
IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaTest, VerifyCdmHostTest) {
  TestNonPlaybackCases(media::kExternalClearKeyVerifyCdmHostTestKeySystem,
                       kUnitTestSuccess);
}
#endif  // BUILDFLAG(ENABLE_CDM_HOST_VERIFICATION)

IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaTest, StorageIdTest) {
  TestNonPlaybackCases(media::kExternalClearKeyStorageIdTestKeySystem,
                       kUnitTestSuccess);
}

IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaTest, MultipleCdmTypes) {
  base::StringPairs empty_query_params;
  RunMediaTestPage("multiple_cdm_types.html", empty_query_params,
                   media::kEndedTitle, true);
}

// Output Protection Tests. Run with different capture inputs. "monitor"
// simulates the whole screen being captured. "window" simulates the Chrome
// window being captured. "browser" simulates the current Chrome tab being
// captured.

INSTANTIATE_TEST_SUITE_P(Capture_Monitor,
                         ECKEncryptedMediaOutputProtectionTest,
                         Values("monitor"));
INSTANTIATE_TEST_SUITE_P(Capture_Window,
                         ECKEncryptedMediaOutputProtectionTest,
                         Values("window"));
INSTANTIATE_TEST_SUITE_P(Capture_Browser,
                         ECKEncryptedMediaOutputProtectionTest,
                         Values("browser"));

// TODO(crbug.com/40671674): Failing on Win.
#if BUILDFLAG(IS_WIN)
#define MAYBE_BeforeMediaKeys DISABLED_BeforeMediaKeys
#else
#define MAYBE_BeforeMediaKeys BeforeMediaKeys
#endif
IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaOutputProtectionTest,
                       MAYBE_BeforeMediaKeys) {
  TestOutputProtection(/*create_recorder_before_media_keys=*/true);
}

// TODO(crbug.com/40671674): Failing on Win.
#if BUILDFLAG(IS_WIN)
#define MAYBE_AfterMediaKeys DISABLED_AfterMediaKeys
#else
#define MAYBE_AfterMediaKeys AfterMediaKeys
#endif
IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaOutputProtectionTest,
                       MAYBE_AfterMediaKeys) {
  TestOutputProtection(/*create_recorder_before_media_keys=*/false);
}

IN_PROC_BROWSER_TEST_P(ECKEncryptedMediaTest,
                       CrossOriginIframeOutputProtection) {
  ASSERT_TRUE(embedded_test_server()->Start());
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), embedded_test_server()->GetURL("127.0.0.1", "/empty.html")));

  // 127.0.0.1 and a.localhost are distinct sites and loopback secure contexts.
  ASSERT_TRUE(content::ExecJs(
      web_contents, content::JsReplace(R"(
  new Promise((resolve, reject) => {
    const f = document.createElement('iframe');
    f.allow = 'encrypted-media';
    f.onload = () => resolve(true);
    f.onerror = () => reject('iframe load failed');
    f.src = $1;
    document.body.appendChild(f);
  });)",
                                       embedded_test_server()->GetURL(
                                           "a.localhost", "/empty.html"))));

  content::RenderFrameHost* child =
      content::ChildFrameAt(web_contents->GetPrimaryMainFrame(), 0);
  ASSERT_TRUE(child);
  ASSERT_TRUE(child->IsCrossProcessSubframe());
  ASSERT_FALSE(child->GetNativeView());

  const std::string status =
      content::EvalJs(
          child, content::JsReplace(
                     R"(
  (async () => {
    const cfg = [{
      initDataTypes: ['webm'],
      videoCapabilities: [{contentType: 'video/webm; codecs="vp8"'}],
    }];
    const access = await navigator.requestMediaKeySystemAccess($1, cfg);
    const session = (await access.createMediaKeys()).createSession();
    const ready = new Promise(r => session.addEventListener(
        'keystatuseschange',
        () => r(session.keyStatuses.values().next().value)));
    await session.generateRequest('webm', new Uint8Array(16));
    return ready;
  })();)",
                     media::kExternalClearKeyOutputProtectionTestKeySystem))
          .ExtractString();
#if BUILDFLAG(IS_CHROMEOS)
  // QueryOutputProtectionStatus() is known to fail on Linux Chrome OS builds.
  EXPECT_EQ("internal-error", status);
#else
  EXPECT_EQ("usable", status);
#endif
}

// Incognito tests. Ideally we would run all above tests in incognito mode to
// ensure that everything works. However, that would add a lot of extra tests
// that aren't really testing anything different, as normal playback does not
// save anything to disk. Instead we are only running the tests that actually
// have the CDM do file access.

IN_PROC_BROWSER_TEST_F(ECKIncognitoEncryptedMediaFileIOTest, FileIO) {
  // Try the FileIO test using the default CDM API while running in incognito.
  TestNonPlaybackCases(media::kExternalClearKeyFileIOTestKeySystem,
                       kUnitTestSuccess);
}

IN_PROC_BROWSER_TEST_F(ECKIncognitoEncryptedMediaTest, LoadSessionAfterClose) {
  // Loading a session should work in incognito mode.
  base::StringPairs query_params{
      {"keySystem", media::kExternalClearKeyKeySystem}};
  RunEncryptedMediaTestPage("eme_load_session_after_close_test.html",
                            media::kExternalClearKeyKeySystem, query_params,
                            media::kEndedTitle);
}
#endif  // BUILDFLAG(ENABLE_LIBRARY_CDMS)

#if BUILDFLAG(IS_WIN)
IN_PROC_BROWSER_TEST_F(MFClearEncryptedMediaTest, Playback_AudioClearVideo) {
  TestSimplePlayback("bear-320x240-av_enc-a.webm");
}

IN_PROC_BROWSER_TEST_F(MFClearEncryptedMediaTest, Playback_VideoAudio) {
  TestSimplePlayback("bear-320x240-av_enc-av.webm");
}

IN_PROC_BROWSER_TEST_F(MFClearEncryptedMediaTest, Playback_VideoClearAudio) {
  TestSimplePlayback("bear-320x240-av_enc-v.webm");
}
#endif  // BUILDFLAG(IS_WIN)

#if BUILDFLAG(IS_WIN) && BUILDFLAG(USE_PROPRIETARY_CODECS)
// MediaFoundation Clear Key Key System uses Windows Media Foundation's decoders
// and H264 is always supported.
class MediaFoundationEncryptedMediaTest : public EncryptedMediaTestBase {
 public:
  void TestMediaFoundationPlayback(const std::string& encrypted_media) {
    RunSimpleEncryptedMediaTest(encrypted_media,
                                media::kMediaFoundationClearKeyKeySystem,
                                SrcType::MSE, PlayCount::ONCE);
  }

  void TestMediaFoundationTrackSwitchPlayback(const std::string& video_file_0,
                                              const gfx::Size& video_size_0,
                                              const std::string& video_file_1,
                                              const gfx::Size& video_size_1,
                                              const std::string& audio_file) {
    ASSERT_TRUE(IsPlayBackPossible(media::kMediaFoundationClearKeyKeySystem));

    base::StringPairs query_params;
    const auto video_format_0 = media::GetMimeTypeForFile(video_file_0);
    const auto video_format_1 = media::GetMimeTypeForFile(video_file_1);
    const auto audio_format = media::GetMimeTypeForFile(audio_file);
    const auto media_type =
        media::GetMimeTypeForFile(audio_file + ";" + video_file_0);
    query_params.emplace_back("keySystem",
                              media::kMediaFoundationClearKeyKeySystem);
    query_params.emplace_back("runEncrypted", "1");
    query_params.emplace_back("useMSE", "1");
    query_params.emplace_back("playCount", "1");
    query_params.emplace_back("videoFile", video_file_0);
    query_params.emplace_back("videoFormat", video_format_0);
    query_params.emplace_back("secondVideoFile", video_file_1);
    query_params.emplace_back("secondVideoFormat", video_format_1);
    query_params.emplace_back("audioFile", audio_file);
    query_params.emplace_back("audioFormat", audio_format);
    query_params.emplace_back("mediaType", media_type);

    net::EmbeddedTestServer http_test_server;
    http_test_server.ServeFilesFromSourceDirectory(media::GetTestDataPath());
    ASSERT_TRUE(http_test_server.Start());

    content::WebContents* web_contents =
        browser()->GetTabStripModel()->GetActiveWebContents();
    content::TitleWatcher title_watcher(web_contents,
                                        base::ASCIIToUTF16(media::kEndedTitle));
    AddWaitForTitles(&title_watcher);

    GURL gurl =
        http_test_server.GetURL("/" + std::string(kDefaultEmePlayer) + "?" +
                                media::GetURLQueryString(query_params));
    ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), gurl));

    // In MediaFoundationRenderer:
    // - WebMediaPlayerImpl::SelectedVideoTrackChanged does not update
    //   video.videoWidth or video.videoHeight.
    // - MediaFoundationH264VideoStream::AreFormatChangesEnabled() returns
    //   false, so DemuxerStream::Status::kConfigChanged does not send a format
    //   change event to IMFMediaEngine.
    // Therefore, video.videoWidth and video.videoHeight only change when
    // IMFMediaEngine's H.264 decoder actually decodes the newly selected video
    // track's bitstream and fires MF_MEDIA_ENGINE_EVENT_FORMATCHANGE ->
    // MediaFoundationRenderer::OnVideoNaturalSizeChange().
    //
    // This helper waits for:
    // 1. video.videoWidth and video.videoHeight to match `expected_size`, and
    // 2. video.webkitDecodedFrameCount to increase across two subsequent
    //    pipeline statistics updates while at `expected_size`.
    auto wait_for_track_decoding = [&](int baseline_frames,
                                       const gfx::Size& expected_size) -> int {
      static constexpr char kWaitForTrackDecodingScript[] = R"(
        new Promise((resolve, reject) => {
          const minBaseline = $1;
          const expectedWidth = $2;
          const expectedHeight = $3;
          let sizeMatchedBaseline = null;
          let firstIncreaseSeen = null;
          const check = () => {
            const video = document.querySelector('video');
            if (!video) {
              setTimeout(check, 50);
              return;
            }
            video.loop = true;
            if (video.error) {
              reject('Video error: ' + video.error.message);
              return;
            }
            if (Utils.titleChanged && document.title !== 'ENDED') {
              reject('Test failed with title: ' + document.title);
              return;
            }
            if (!video.videoTracks || video.videoTracks.length < 2) {
              setTimeout(check, 50);
              return;
            }
            if (video.videoWidth !== expectedWidth ||
                video.videoHeight !== expectedHeight) {
              sizeMatchedBaseline = null;
              firstIncreaseSeen = null;
              setTimeout(check, 50);
              return;
            }
            const count = video.webkitDecodedFrameCount;
            if (sizeMatchedBaseline === null) {
              sizeMatchedBaseline = Math.max(minBaseline, count);
            } else if (firstIncreaseSeen === null) {
              if (count > sizeMatchedBaseline) {
                firstIncreaseSeen = count;
              }
            } else if (count > firstIncreaseSeen) {
              resolve(count);
              return;
            }
            setTimeout(check, 50);
          };
          check();
        });
      )";
      return content::EvalJs(web_contents,
                             content::JsReplace(
                                 kWaitForTrackDecodingScript, baseline_frames,
                                 expected_size.width(), expected_size.height()))
          .ExtractInt();
    };

    // Rewind to t=0 before each track switch so OnTracksChanged runs during
    // active playback rather than colliding with EOS on the 2.74s clip.
    auto rewind_for_track_switch = [&]() {
      return content::ExecJs(web_contents, R"(
        new Promise((resolve, reject) => {
          const video = document.querySelector('video');
          if (!video) {
            reject('video element not found');
            return;
          }
          if (video.error) {
            reject(video.error.message || 'video error');
            return;
          }
          const controller = new AbortController();
          video.addEventListener('seeked', () => {
            controller.abort();
            resolve();
          }, {signal: controller.signal});
          video.addEventListener('error', () => {
            controller.abort();
            reject(video.error?.message || 'video error');
          }, {signal: controller.signal});
          video.currentTime = 0;
        })
      )");
    };

    // 1. Wait for initial playback to decode frames on video track 0
    // (640x360).
    int frames_on_track_0 = wait_for_track_decoding(0, video_size_0);
    ASSERT_GT(frames_on_track_0, 0);
    EXPECT_EQ(2, content::EvalJs(
                     web_contents,
                     "document.querySelector('video').videoTracks.length;"));
    EXPECT_EQ(true,
              content::EvalJs(
                  web_contents,
                  "document.querySelector('video').videoTracks[0].selected;"));
    EXPECT_EQ(video_size_0.width(),
              content::EvalJs(web_contents,
                              "document.querySelector('video').videoWidth;"));
    EXPECT_EQ(video_size_0.height(),
              content::EvalJs(web_contents,
                              "document.querySelector('video').videoHeight;"));

    // 2. Switch to video track 1 (1280x720) and verify that the decoded video
    // resolution changes to 1280x720 and decoded frames keep increasing.
    // Note: Because each video track is loaded in its own MSE SourceBuffer,
    // SourceBuffer::InitializationSegmentReceived initially sets
    // VideoTrack::selected to true on the first video track of each
    // SourceBuffer before attaching it to HTMLMediaElement (while ChunkDemuxer
    // only enables video track 0). Clear videoTracks[1].selected to false first
    // so that setting it to true transitions its state and triggers
    // HTMLMediaElement::SelectedVideoTrackChanged.
    ASSERT_TRUE(rewind_for_track_switch());
    ASSERT_TRUE(content::ExecJs(web_contents,
                                "const video = document.querySelector('video');"
                                "video.videoTracks[1].selected = false;"
                                "video.videoTracks[1].selected = true;"));
    EXPECT_EQ(false,
              content::EvalJs(
                  web_contents,
                  "document.querySelector('video').videoTracks[0].selected;"));
    EXPECT_EQ(true,
              content::EvalJs(
                  web_contents,
                  "document.querySelector('video').videoTracks[1].selected;"));

    int frames_after_switch_to_track_1 =
        wait_for_track_decoding(frames_on_track_0, video_size_1);
    EXPECT_GT(frames_after_switch_to_track_1, frames_on_track_0);
    EXPECT_EQ(video_size_1.width(),
              content::EvalJs(web_contents,
                              "document.querySelector('video').videoWidth;"));
    EXPECT_EQ(video_size_1.height(),
              content::EvalJs(web_contents,
                              "document.querySelector('video').videoHeight;"));

    // 3. Switch back to video track 0 (640x360) and verify that the decoded
    // video resolution returns to 640x360 and decoded frames keep increasing.
    ASSERT_TRUE(rewind_for_track_switch());
    ASSERT_TRUE(content::ExecJs(
        web_contents,
        "document.querySelector('video').videoTracks[0].selected = true;"));
    EXPECT_EQ(true,
              content::EvalJs(
                  web_contents,
                  "document.querySelector('video').videoTracks[0].selected;"));
    EXPECT_EQ(false,
              content::EvalJs(
                  web_contents,
                  "document.querySelector('video').videoTracks[1].selected;"));

    int frames_after_switch_back_to_track_0 =
        wait_for_track_decoding(frames_after_switch_to_track_1, video_size_0);
    EXPECT_GT(frames_after_switch_back_to_track_0,
              frames_after_switch_to_track_1);
    EXPECT_EQ(video_size_0.width(),
              content::EvalJs(web_contents,
                              "document.querySelector('video').videoWidth;"));
    EXPECT_EQ(video_size_0.height(),
              content::EvalJs(web_contents,
                              "document.querySelector('video').videoHeight;"));

    // 4. Disable looping, wait for playback to finish cleanly, and verify EME
    // key exchange occurred.
    ASSERT_TRUE(content::ExecJs(
        web_contents, "document.querySelector('video').loop = false;"));
    EXPECT_EQ(base::ASCIIToUTF16(media::kEndedTitle),
              title_watcher.WaitAndGetTitle());
    EXPECT_EQ(true, content::EvalJs(
                        web_contents,
                        "document.querySelector('video').receivedKeyMessage;"));
  }

  void TestMediaFoundationMultipleFilePlayback(const std::string& video_file,
                                               const std::string& audio_file) {
    std::string expected_title = media::kEndedTitle;
    if (!IsPlayBackPossible(media::kMediaFoundationClearKeyKeySystem)) {
      expected_title = kEmeUpdateFailed;
    }

    base::StringPairs query_params;
    const auto video_format = media::GetMimeTypeForFile(video_file);
    const auto audio_format = media::GetMimeTypeForFile(audio_file);
    const auto media_type =
        media::GetMimeTypeForFile(audio_file + ";" + video_file);
    query_params.emplace_back("keySystem",
                              media::kMediaFoundationClearKeyKeySystem);
    query_params.emplace_back("runEncrypted", "1");
    query_params.emplace_back("useMSE", "1");
    query_params.emplace_back("playCount", "1");
    query_params.emplace_back("videoFile", video_file);
    query_params.emplace_back("videoFormat", video_format);
    query_params.emplace_back("audioFile", audio_file);
    query_params.emplace_back("audioFormat", audio_format);
    query_params.emplace_back("mediaType", media_type);
    RunEncryptedMediaTestPage(kDefaultEmePlayer,
                              media::kMediaFoundationClearKeyKeySystem,
                              query_params, media::kEndedTitle);

    // Check KeyMessage received for all key systems.
    EXPECT_EQ(true, content::EvalJs(
                        browser()->GetTabStripModel()->GetActiveWebContents(),
                        "document.querySelector('video').receivedKeyMessage;"));
  }

 protected:
  void SetUpCommandLine(base::CommandLine* command_line) override {
    EncryptedMediaTestBase::SetUpCommandLine(command_line);
    SetUpCommandLineForKeySystem(media::kMediaFoundationClearKeyKeySystem,
                                 command_line);
    command_line->AppendSwitchASCII(switches::kEnableBlinkFeatures,
                                    "AudioVideoTracks");
  }

  bool IsMediaFoundationEncryptedPlaybackSupported() {
    bool is_mediafoundation_encrypted_playback_supported =
        media::SupportMediaFoundationEncryptedPlayback();
    bool use_gpu_in_tests = base::CommandLine::ForCurrentProcess()->HasSwitch(
        switches::kUseGpuInTests);
    bool disable_gpu = base::CommandLine::ForCurrentProcess()->HasSwitch(
        switches::kDisableGpu);

    const auto& gpu_info = content::GpuDataManager::GetInstance()->GetGPUInfo();
    const auto& active_gpu = gpu_info.active_gpu();
    LOG(INFO) << "active_gpu.vendor_id=" << active_gpu.vendor_id;
    LOG(INFO) << "active_gpu.device_id=" << active_gpu.device_id;
    LOG(INFO) << "active_gpu.driver_version=" << active_gpu.driver_version;
    LOG(INFO) << "gpu_info.gl_vendor=" << gpu_info.gl_vendor;
    LOG(INFO) << "gpu_info.gl_renderer=" << gpu_info.gl_renderer;
    LOG(INFO) << "switches::kDisableGpuDriverBugWorkarounds="
              << base::CommandLine::ForCurrentProcess()->HasSwitch(
                     switches::kDisableGpuDriverBugWorkarounds);

    bool is_playback_supported =
        is_mediafoundation_encrypted_playback_supported && use_gpu_in_tests &&
        !disable_gpu;
    LOG(INFO) << "is_mediafoundation_encrypted_playback_supported="
              << is_mediafoundation_encrypted_playback_supported
              << ", use_gpu_in_tests=" << use_gpu_in_tests
              << ", disable_gpu=" << disable_gpu;

    // Run test only if the test machine supports MediaFoundation playback.
    // Otherwise, NotSupportedError or the failure to create D3D11 device is
    // expected.
    if (!is_playback_supported) {
      LOG(INFO) << "Test method "
                << UnitTest::GetInstance()->current_test_info()->name()
                << " is inconclusive since MediaFoundation playback is not "
                   "supported.";

      if (!is_mediafoundation_encrypted_playback_supported) {
        auto os_version = static_cast<int>(base::win::GetVersion());
        LOG(INFO) << "os_version=" << os_version;
      }

      if (!use_gpu_in_tests) {
        LOG(INFO) << "MediaFoundation playback will not work without a "
                     "hardware GPU. Use `--use-gpu-in-tests` flag.";
      }
    }

    return is_playback_supported;
  }

  bool IsDefaultAudioOutputDeviceAvailable() {
    auto default_audio_output_device_id =
        media::CoreAudioUtil::GetDefaultOutputDeviceID();
    LOG(INFO) << "default_audio_output_device_id="
              << default_audio_output_device_id;

    if (default_audio_output_device_id.empty()) {
      LOG(INFO) << "No default audio output device available!";
      return false;
    }

    return true;
  }

#if BUILDFLAG(ENABLE_PLATFORM_ENCRYPTED_DOLBY_VISION)
  bool IsVideoDecoderSupported(const GUID& video_decoder_guid) {
    MFT_REGISTER_TYPE_INFO inputInfo{MFMediaType_Video, video_decoder_guid};
    base::win::ScopedCoMem<IMFActivate*> activates;
    unsigned int numActivates = 0;
    auto result = MFTEnumEx(MFT_CATEGORY_VIDEO_DECODER, MFT_ENUM_FLAG_SYNCMFT,
                            &inputInfo, nullptr, &activates, &numActivates);
    if (result != S_OK || numActivates == 0) {
      LOG(INFO) << "No decoders found!";
      return false;
    }

    // Clean up the activates
    for (unsigned int i = 0; i < numActivates; ++i) {
      UNSAFE_TODO(activates[i]->Release());
    }

    return true;
  }

  bool IsVideoRendererEffectSupported(const wchar_t* profile) {
    bool supported = false;
    base::win::ScopedCoMem<IMFActivate*> activates;
    unsigned int numActivates = 0;
    auto result = MFTEnumEx(MFT_CATEGORY_VIDEO_RENDERER_EFFECT,
                            MFT_ENUM_FLAG_SORTANDFILTER, nullptr, nullptr,
                            &activates, &numActivates);
    if (result != S_OK || numActivates == 0) {
      LOG(INFO) << "No video renderer effect found!";
      return false;
    }

    for (unsigned int i = 0; i < numActivates && !supported; i++) {
      PROPVARIANT var;
      PropVariantInit(&var);
      auto hr = UNSAFE_TODO(activates[i]->GetItem(
          MFT_ENUM_VIDEO_RENDERER_EXTENSION_PROFILE, &var));
      if (hr == S_OK && var.vt == VARTYPE(VT_VECTOR | VT_LPWSTR)) {
        for (unsigned long j = 0; j < var.calpwstr.cElems; j++) {
          auto elem = *(UNSAFE_TODO(var.calpwstr.pElems + j));
          if (_wcsicmp(elem, profile) == 0) {
            supported = true;
            break;
          }
        }
      }

      PropVariantClear(&var);
    }

    // Clean up the activates
    for (unsigned int i = 0; i < numActivates; ++i) {
      UNSAFE_TODO(activates[i]->Release());
    }

    return supported;
  }

  // |profile| is a Dolby Vision renderer profile string which has always 7
  // characters in MediaFoundation. For HEVC based profiles, it's either
  // "dvhe.xx" or "dvh1.xx" where "xx" is a two-digit profile number. Note the
  // DolbyVision level is ignored. See "Table 1: Dolby Vision bitstream
  // profiles" at
  // `https://professionalsupport.dolby.com/s/article/What-is-Dolby-Vision-Profile`.
  bool IsDolbyVisionEncryptedPlaybackSupported(const wchar_t* profile) {
    // Dolby Vision video playback requires both HEVC and Dolby Vision extension
    // codecs.
    bool is_hevc_decoder_supported =
        IsVideoDecoderSupported(MFVideoFormat_HEVC);
    bool is_dolbyvision_supported = IsVideoRendererEffectSupported(profile);
    LOG(INFO) << "is_hevc_decoder_supported=" << is_hevc_decoder_supported;
    LOG(INFO) << "is_dolbyvision_supported=" << is_dolbyvision_supported;

    if (!is_hevc_decoder_supported || !is_dolbyvision_supported) {
      LOG(INFO)
          << "Test method "
          << UnitTest::GetInstance()->current_test_info()->name()
          << " is inconclusive since DolbyVisionEncrypted playback is not "
             "supported.";
      return false;
    }

    return true;
  }
#endif  // BUILDFLAG(ENABLE_PLATFORM_ENCRYPTED_DOLBY_VISION)
};

IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       Playback_ClearLeadEncryptedCencVideo_Success) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  TestMediaFoundationPlayback("bear-640x360-v_frag-cenc.mp4");  // H.264
}

IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       Playback_ClearLeadEncryptedCbcsVideo_Success) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  TestMediaFoundationPlayback("bear-640x360-v_frag-cbcs.mp4");  // H.264
}

IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       Playback_EncryptedCencVideoAudio_Success) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  TestMediaFoundationMultipleFilePlayback(
      "bear-640x360-v_frag-cenc.mp4",   // H.264
      "bear-640x360-a_frag-cenc.mp4");  // MP4 AAC
}

IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       Playback_EncryptedCencVideoAudio_TrackSwitch) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  TestMediaFoundationTrackSwitchPlayback(
      "bear-640x360-v_frag-cenc.mp4", gfx::Size(640, 360),    // H.264 640x360
      "bear-1280x720-v_frag-cenc.mp4", gfx::Size(1280, 720),  // H.264 1280x720
      "bear-640x360-a_frag-cenc.mp4");                        // MP4 AAC
}

IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       Playback_EncryptedCencAudio_Success) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  std::string expected_title = media::kEndedTitle;

  // TODO(crbug.com/40270855): "Activate failed to create mediasink
  // (0xC00D36FA)" kPlaybackError is expected when playing encrypted audio only
  // content if no audio device. Remove this temporary fix for test machines
  // once the permenent solution is implemented (i.e., a null sink for no audio
  // device).
  if (!IsDefaultAudioOutputDeviceAvailable()) {
    LOG(INFO)
        << "Test method "
        << UnitTest::GetInstance()->current_test_info()->name()
        << " is expected to receive an error since there is no default audio "
           "output device.";
    expected_title = media::kErrorTitle;
  }

  RunEncryptedMediaTest(
      kDefaultEmePlayer, "bear-640x360-a_frag-cenc.mp4",  // MP4 AAC audio only
      media::kMediaFoundationClearKeyKeySystem, SrcType::MSE, kNoSessionToLoad,
      false, PlayCount::ONCE, expected_title);
}

IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       Playback_EncryptedAv1CencAudio_MediaTypeUnsupported) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  // MediaFoundation Clear Key Key System doesn't support AV1 videos
  // (codecs-"av01.0.04M.08"). See AddMediaFoundationClearKey() in
  // components/cdm/renderer/key_system_support_update.cc
  RunEncryptedMediaTest(
      kDefaultEmePlayer, "bear-av1-cenc.mp4", /*codecs="av01.0.04M.08"*/
      media::kMediaFoundationClearKeyKeySystem, SrcType::MSE, kNoSessionToLoad,
      false, PlayCount::ONCE, kEmeNotSupportedError);
}

IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       FallbackTest_KeySystemNotSupported) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  // MediaFoundationServiceMonitor gets lazily initialized which is not call by
  // the browser tests. Lazily initialize it here.
  MediaFoundationServiceMonitor::GetInstance();

  const char* fallback_expected_title = media::kEndedTitle;

  RunMediaTestPage("media_foundation_fallback.html",
                   {{"keySystem", media::kMediaFoundationClearKeyKeySystem}},
                   fallback_expected_title, /*http=*/true);
}

IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       ProtectedContentIdSettingAllowed) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  ASSERT_TRUE(prefs);

  prefs->SetInteger(kProtectedContentIdPrefPath, kAllowProtectedContentId);

  RunEncryptedMediaTest(kDefaultEmePlayer, "bear-640x360-v_frag-cbcs.mp4",
                        media::kMediaFoundationClearKeyKeySystem, SrcType::MSE,
                        kNoSessionToLoad, false, PlayCount::ONCE,
                        media::kEndedTitle);
}

IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       ProtectedContentIdSettingDisallowed) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  ASSERT_TRUE(prefs);


  prefs->SetInteger(kProtectedContentIdPrefPath, kDisallowProtectedContentId);

  RunEncryptedMediaTest(kDefaultEmePlayer, "bear-640x360-v_frag-cbcs.mp4",
                        media::kMediaFoundationClearKeyKeySystem, SrcType::MSE,
                        kNoSessionToLoad, false, PlayCount::ONCE,
                        kEmeNotSupportedError);
}

IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       ProtectedContentIdCustomSettingAllowed) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  ASSERT_TRUE(prefs);

  // Disable protected media identifier by default.
  prefs->SetInteger(kProtectedContentIdPrefPath, kDisallowProtectedContentId);

  // Enable 127.0.0.1 as an exception.
  prefs->SetDict(
      kProtectedContentIdExceptionPrefPath,
      base::DictValue().Set(
          "http://127.0.0.1,*",
          base::DictValue().Set("setting", kAllowProtectedContentId)));

  RunEncryptedMediaTest(kDefaultEmePlayer, "bear-640x360-v_frag-cbcs.mp4",
                        media::kMediaFoundationClearKeyKeySystem, SrcType::MSE,
                        kNoSessionToLoad, false, PlayCount::ONCE,
                        media::kEndedTitle);
}

IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       ProtectedContentIdCustomSettingDisallowed) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  PrefService* prefs = browser()->GetProfile()->GetPrefs();
  ASSERT_TRUE(prefs);

  // Enable protected media identifier by default.
  prefs->SetInteger(kProtectedContentIdPrefPath, kAllowProtectedContentId);

  // Disable 127.0.0.1 as an exception.
  prefs->SetDict(
      kProtectedContentIdExceptionPrefPath,
      base::DictValue().Set(
          "http://127.0.0.1,*",
          base::DictValue().Set("setting", kDisallowProtectedContentId)));

  RunEncryptedMediaTest(kDefaultEmePlayer, "bear-640x360-v_frag-cbcs.mp4",
                        media::kMediaFoundationClearKeyKeySystem, SrcType::MSE,
                        kNoSessionToLoad, false, PlayCount::ONCE,
                        kEmeNotSupportedError);
}

#if BUILDFLAG(ENABLE_PLATFORM_ENCRYPTED_DOLBY_VISION)
IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       Playback_DolbyVisionProfile5CencVideo_Success) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  if (!IsDolbyVisionEncryptedPlaybackSupported(kDolbyVisionProfile5)) {
    GTEST_SKIP() << "DolbyVisionEncryptedPlayback not supported on device.";
  }

  // DolbyVision Profile 5
  TestMediaFoundationPlayback(
      "color_pattern_24_dvhe_05_1920x1080-3sec-frag-cenc.mp4");
}

IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       Playback_DolbyVisionProfile81CencVideo_Success) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  if (!IsDolbyVisionEncryptedPlaybackSupported(kDolbyVisionProfile8)) {
    GTEST_SKIP() << "DolbyVisionEncryptedPlayback not supported on device.";
  }

  // DolbyVision Profile 8.1
  TestMediaFoundationPlayback(
      "color_pattern_24_dvhe_081_1920x1080-3sec-frag-cenc.mp4");
}

IN_PROC_BROWSER_TEST_F(MediaFoundationEncryptedMediaTest,
                       Playback_DolbyVisionProfile5CencClearLeadVideo_Success) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  if (!IsDolbyVisionEncryptedPlaybackSupported(kDolbyVisionProfile5)) {
    GTEST_SKIP() << "DolbyVisionEncryptedPlayback not supported on device.";
  }

  // DolbyVision Profile 5
  TestMediaFoundationPlayback(
      "color_pattern_24_dvhe_05_1920x1080-3sec-frag-cenc-clearlead-2sec.mp4");
}

IN_PROC_BROWSER_TEST_F(
    MediaFoundationEncryptedMediaTest,
    Playback_DolbyVisionProfile81CencClearLeadVideo_Success) {
  if (!IsMediaFoundationEncryptedPlaybackSupported()) {
    GTEST_SKIP() << "MediaFoundationEncryptedPlayback not supported on device.";
  }

  if (!IsDolbyVisionEncryptedPlaybackSupported(kDolbyVisionProfile8)) {
    GTEST_SKIP() << "DolbyVisionEncryptedPlayback not supported on device.";
  }

  // DolbyVision Profile 8.1
  TestMediaFoundationPlayback(
      "color_pattern_24_dvhe_081_1920x1080-3sec-frag-cenc-clearlead-2sec.mp4");
}

#endif  // BUILDFLAG(ENABLE_PLATFORM_ENCRYPTED_DOLBY_VISION)

#endif  // BUILDFLAG(IS_WIN) && BUILDFLAG(USE_PROPRIETARY_CODECS)

IN_PROC_BROWSER_TEST_F(EncryptedMediaVisibilityRatioReportTest,
                       VisibilityRatio) {
  TestVisibility({}, Expectation::kGreaterThanZero);
}

IN_PROC_BROWSER_TEST_F(EncryptedMediaVisibilityRatioReportTest,
                       VisibilityRatio_Hidden) {
  TestVisibility({"hidden", "true"}, Expectation::kZero);
}

IN_PROC_BROWSER_TEST_F(EncryptedMediaVisibilityRatioReportTest,
                       VisibilityRatio_Occluded) {
  TestVisibility({"occluded", "true"}, Expectation::kZero);
}

IN_PROC_BROWSER_TEST_F(EncryptedMediaVisibilityRatioReportTest,
                       VisibilityRatio_PartiallyOccluded) {
  TestVisibility({"partial_occlusion", "true"}, Expectation::kPartial);
}

IN_PROC_BROWSER_TEST_F(EncryptedMediaVisibilityRatioReportTest,
                       VisibilityRatio_OpacityZero) {
  TestVisibility({"opacity", "0"}, Expectation::kZero);
}
