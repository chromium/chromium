// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_guest_contents_manager.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/check.h"
#include "base/check_deref.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/notreached.h"
#include "base/process/kill.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/task_runner.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/gemini_enterprise/geic_guest_url.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/host/context/glic_delegating_sharing_manager.h"
#include "chrome/browser/glic/host/context/glic_sharing_manager_provider.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/glic_skills_manager.h"
#include "chrome/browser/glic/host/glic_web_client_access.h"
#include "chrome/browser/glic/host/glic_web_contents_manager.h"
#include "chrome/browser/glic/host/glic_webui.mojom.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/glic/test_support/fake_web_contents_manager.h"
#include "chrome/browser/glic/test_support/mock_glic_instance.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/metrics/profile_metrics_service.h"
#include "components/prefs/pref_service.h"
#include "components/skills/public/skill.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/mock_render_process_host.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_navigation_throttle.h"
#include "content/public/test/test_navigation_throttle_inserter.h"
#include "content/public/test/test_renderer_host.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "net/base/net_errors.h"
#include "net/http/http_response_headers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "url/gurl.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/common/observable_value.h"
#include "chrome/browser/glic/host/glic_overlay_contents_manager.h"
#include "chrome/browser/glic/host/glic_theme_util.h"
#include "chrome/browser/themes/theme_service.h"
#include "chrome/browser/themes/theme_service_factory.h"
#include "ui/color/color_provider_key.h"
#include "ui/native_theme/mock_os_settings_provider.h"
#include "ui/native_theme/native_theme.h"
#endif  // !BUILDFLAG(IS_ANDROID)

#if BUILDFLAG(IS_CHROMEOS)
#include "components/account_id/account_id.h"
#include "google_apis/gaia/gaia_id.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace glic {
namespace {

class GlicGuestContentsManagerNavigationTest
    : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicURLConfig,
          {{features::kGlicGuestURL.name, "https://gemini.google.com"}}},
         {features::kGlicCSPConfig,
          {{features::kGlicAllowedOriginsOverride.name, ""},
           {features::kGlicApiAllowedOrigins.name, ""}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class GlicGuestContentsManagerHostTest
    : public ChromeRenderViewHostTestHarness {
 public:
#if BUILDFLAG(IS_CHROMEOS)
  // On ChromeOS, `MockGlicKeyedService` needs `profile_manager()`, which
  // `ChromeRenderViewHostTestHarness` creates only when `LogInParams` is set.
  GlicGuestContentsManagerHostTest()
      : ChromeRenderViewHostTestHarness(
            LogInParams{.account_id = AccountId::FromUserEmailGaiaId(
                            "user@example.com",
                            GaiaId("1234567890"))}) {}
#endif  // BUILDFLAG(IS_CHROMEOS)

  void SetUp() override {
    scoped_bypass_.emplace();
#if !BUILDFLAG(IS_CHROMEOS)
    if (!TestingBrowserProcess::GetGlobal()->profile_manager()) {
      testing_profile_manager_ = std::make_unique<TestingProfileManager>(
          TestingBrowserProcess::GetGlobal());
      CHECK(testing_profile_manager_->SetUp());
    }
#endif  // !BUILDFLAG(IS_CHROMEOS)
    ChromeRenderViewHostTestHarness::SetUp();
  }

  void TearDown() override {
    ChromeRenderViewHostTestHarness::TearDown();
#if !BUILDFLAG(IS_CHROMEOS)
    testing_profile_manager_.reset();
#endif  // !BUILDFLAG(IS_CHROMEOS)
    scoped_bypass_.reset();
  }

 protected:
  TestingProfile::TestingFactories GetTestingFactories() const override {
    TestingProfile::TestingFactories factories;
    factories.emplace_back(
        GlicKeyedServiceFactory::GetInstance(),
        base::BindRepeating(
            &GlicGuestContentsManagerHostTest::CreateMockGlicKeyedService,
            base::Unretained(this)));
    return factories;
  }

 private:
  std::unique_ptr<KeyedService> CreateMockGlicKeyedService(
      content::BrowserContext* context) const {
    Profile* profile = Profile::FromBrowserContext(context);
    return std::make_unique<testing::NiceMock<MockGlicKeyedService>>(
        profile, IdentityManagerFactory::GetForProfile(profile),
        TestingBrowserProcess::GetGlobal()->profile_manager(),
        &glic_profile_manager_,
        /*contextual_cueing_service=*/nullptr,
        /*actor_keyed_service=*/nullptr);
  }

  std::optional<GlicEnabling::ScopedBypassEnablementChecksForTesting>
      scoped_bypass_;
  mutable glic::GlicProfileManager glic_profile_manager_;
#if !BUILDFLAG(IS_CHROMEOS)
  std::unique_ptr<TestingProfileManager> testing_profile_manager_;
#endif  // !BUILDFLAG(IS_CHROMEOS)
};

class GlicGuestContentsManagerConsumerNavigationTest
    : public GlicGuestContentsManagerHostTest {
 public:
  void SetUp() override {
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicURLConfig,
          {{features::kGlicGuestURL.name, "https://gemini.google.com"}}},
         {features::kGlicCSPConfig,
          {{features::kGlicAllowedOriginsOverride.name, ""},
           {features::kGlicApiAllowedOrigins.name, ""}}}},
        {});
    GlicGuestContentsManagerHostTest::SetUp();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class GlicGuestContentsManagerGeicNavigationTest
    : public GlicGuestContentsManagerHostTest {
 public:
  void SetUp() override {
    // Configure GEiC through `features::kGeic` rather than overriding only the
    // latch so the live resolved provider matches the latched provider and
    // `GlicEnabling::GetPendingProviderChange()` stays `kNone`.
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGeic,
          {{features::kGeicGuestURL.name,
            std::string(ConfiguredGuestUrlSpec())}}},
         {features::kGlicCSPConfig,
          {{features::kGlicAllowedOriginsOverride.name, ""},
           {features::kGlicApiAllowedOrigins.name, ""}}}},
        {});
    GlicGuestContentsManagerHostTest::SetUp();
  }

 protected:
  virtual std::string_view ConfiguredGuestUrlSpec() const {
    return "https://business.gemini.google/side-panel?configId=test";
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

class GlicGuestContentsManagerGeicGeminiAgentNavigationTest
    : public GlicGuestContentsManagerGeicNavigationTest {
 protected:
  std::string_view ConfiguredGuestUrlSpec() const override {
    return "https://business.gemini.google/gemini-enterprise/cid/abc123/"
           "side-panel";
  }
};

class GlicGuestContentsManagerGeicUnrecognizedNavigationTest
    : public GlicGuestContentsManagerGeicNavigationTest {
 protected:
  std::string_view ConfiguredGuestUrlSpec() const override {
    return "https://business.gemini.google/not-side-panel";
  }
};

class GlicGuestContentsManagerGeicBareRootNavigationTest
    : public GlicGuestContentsManagerGeicNavigationTest {
 protected:
  std::string_view ConfiguredGuestUrlSpec() const override {
    return "https://business.gemini.google";
  }
};

// Commits `url` served with `status` and a non-empty body in the primary main
// frame. The body lets `HttpErrorNavigationThrottle` commit the server's
// document for HTTP >= 400 instead of an error page.
void CommitWithResponseStatus(content::WebContents* web_contents,
                              const GURL& url,
                              std::string_view status) {
  auto navigation =
      content::NavigationSimulator::CreateBrowserInitiated(url, web_contents);
  navigation->SetResponseHeaders(net::HttpResponseHeaders::TryToCreate(
      base::StrCat({"HTTP/1.1 ", status, "\r\n\r\n"})));
  constexpr std::string_view kBody = "<html><body>Response</body></html>";
  mojo::ScopedDataPipeProducerHandle producer;
  mojo::ScopedDataPipeConsumerHandle consumer;
  CHECK_EQ(mojo::CreateDataPipe(/*capacity_num_bytes=*/uint32_t{0}, producer,
                                consumer),
           MOJO_RESULT_OK);
  size_t bytes_written = 0;
  CHECK_EQ(producer->WriteData(base::as_byte_span(kBody),
                               MOJO_WRITE_DATA_FLAG_NONE, bytes_written),
           MOJO_RESULT_OK);
  CHECK_EQ(bytes_written, kBody.size());
  navigation->SetResponseBody(std::move(consumer));
  navigation->Commit();
}

class DidFinishNavigationWaiter : public content::WebContentsObserver {
 public:
  DidFinishNavigationWaiter(content::WebContents* web_contents,
                            const GURL& target_url)
      : content::WebContentsObserver(web_contents), target_url_(target_url) {}

  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override {
    if (navigation_handle->GetURL() == target_url_) {
      run_loop_.Quit();
    }
  }

  void Wait() { run_loop_.Run(); }

 private:
  const GURL target_url_;
  base::RunLoop run_loop_;
};

class FakeGlicSkillsManager : public GlicSkillsManager {
 public:
  void Bind(mojo::PendingReceiver<mojom::SkillsHandler> receiver,
            mojo::PendingRemote<mojom::SkillsClient> client) override {}
  void UpdateSkillPreviews(
      std::optional<tabs::TabInterface*> updated_tab) override {}
  void LaunchSkillsDialog(Profile* profile,
                          skills::Skill skill,
                          skills::mojom::SkillsDialogType dialog_type,
                          base::OnceCallback<void(bool)> callback) override {}
  void ShowManageSkillsUi() override {}
  void ShowBrowseSkillsUi() override {}
  void NotifyPanelOpenedOrActivated() override {}
  void NotifyContextualSkillsChanged(
      std::vector<mojom::SkillPreviewPtr> contextual_skill_previews) override {}
};

class FakeHostInstanceDelegate : public Host::InstanceDelegate {
 public:
  explicit FakeHostInstanceDelegate(Profile* profile)
      : instance_metrics_(&profile_metrics_service_, profile) {}

  void CreateTab(const ::GURL& url,
                 bool open_in_background,
                 const std::optional<int32_t>& window_id,
                 glic::mojom::WebClientHandler::CreateTabCallback callback,
                 bool show_side_panel) override {}
  void FetchZeroStateSuggestions(
      bool is_first_run,
      std::optional<std::vector<std::string>> supported_tools,
      glic::mojom::WebClientHandler::
          GetZeroStateSuggestionsForFocusedTabCallback callback) override {}
  void CreateZeroStateSuggestionsHandler(
      mojo::PendingReceiver<mojom::ZeroStateSuggestionsHandler> receiver)
      override {}
  void CreateGeminiEnterpriseHandler(
      mojo::PendingReceiver<mojom::GeminiEnterpriseHandler> receiver) override {
  }
  void RegisterConversation(
      glic::mojom::ConversationInfoPtr info,
      mojom::WebClientHandler::RegisterConversationCallback callback) override {
  }
  void OnConversationStatusChanged(
      mojom::ConversationStatusPtr status,
      Host::InstanceDelegate::ConversationStatusSource source) override {
    if (status) {
      conversation_status_events_.push_back({status->which(), source});
    }
  }
  void OnWebClientCleared() override {}
  void PrepareForOpen() override {}
  void OnUserInputSubmitted(mojom::WebClientMode mode,
                            mojom::PromptType prompt_type) override {}
  void OnResponseStarted() override {}
  void OnResponseStopped(mojom::ResponseStopCause cause) override {}
  void OnInteractionModeChange(mojom::WebClientMode new_mode) override {}
  GlicInstanceMetrics& instance_metrics() override { return instance_metrics_; }
  GlicInstanceMetricsBackwardsCompatibility&
  instance_metrics_backwards_compatibility() override {
    return instance_metrics_;
  }
  GlicSkillsManager& skills_manager() override { return skills_manager_; }
  std::unique_ptr<GlicWebContentsManager> CreateWebContentsManager() override {
    if (!guest_contents_) {
      return nullptr;
    }
    return std::make_unique<FakeWebContentsManager>(guest_contents_);
  }
  void set_guest_contents(content::WebContents* guest_contents) {
    guest_contents_ = guest_contents;
  }
  GlicExperimentalTriggeringManager* GetExperimentalTriggeringManager()
      override {
    return nullptr;
  }
  GlicActuationLocalityTracker& actuation_locality_tracker() override {
    NOTREACHED();
  }
  bool HibernateIfEligible() override { return false; }
  ObservableValueView<bool>& awaiting_response() override {
    return awaiting_response_;
  }

  struct ConversationStatusEvent {
    mojom::ConversationStatus::Tag tag;
    Host::InstanceDelegate::ConversationStatusSource source;
    bool operator==(const ConversationStatusEvent&) const = default;
  };

  const std::vector<ConversationStatusEvent>& conversation_status_events()
      const {
    return conversation_status_events_;
  }
  void ClearConversationStatusEvents() { conversation_status_events_.clear(); }

 private:
  raw_ptr<content::WebContents> guest_contents_ = nullptr;
  metrics::ProfileMetricsService profile_metrics_service_;
  GlicInstanceMetrics instance_metrics_;
  FakeGlicSkillsManager skills_manager_;
  ObservableValue<bool> awaiting_response_{false};
  std::vector<ConversationStatusEvent> conversation_status_events_;
};

class FakeSharingManagerProvider : public GlicSharingManagerProvider {
 public:
  // GlicSharingManagerProvider:
  GlicSharingManagerInternal& GetSharingManagerInternal() override {
    return sharing_manager_;
  }
  GlicPinCandidateProvider& pin_candidate_provider() override { NOTREACHED(); }

 private:
  GlicDelegatingSharingManager sharing_manager_;
};

class TestGlicHost {
 public:
  explicit TestGlicHost(Profile* profile)
      : instance_delegate_(profile),
        host_(profile,
              &sharing_manager_provider_,
              &instance_,
              &instance_delegate_) {}

  Host* host() { return &host_; }
  FakeHostInstanceDelegate& instance_delegate() { return instance_delegate_; }

  mojo::PendingReceiver<mojom::WebClientHandler> NewReceiver() {
    mojo::PendingRemote<mojom::WebClientHandler> remote;
    auto receiver = remote.InitWithNewPipeAndPassReceiver();
    remotes_.push_back(std::move(remote));
    return receiver;
  }

  void InitializeWebClient(GlicGuestContentsManager& manager) {
    manager.BindWebClient(NewReceiver());
    manager.WebClientInitialized();
  }

  GlicGuestContentsManager& AwakenWithGuestContents(
      content::WebContents* guest_contents) {
    instance_delegate_.set_guest_contents(guest_contents);
    host_.Awaken();
    auto* manager = host_.GetGuestContentsManagerForTesting();
    CHECK(manager);
    manager->AttachGuestContentsForTesting(guest_contents);
    return *manager;
  }

 private:
  testing::NiceMock<MockGlicInstance> instance_;
  FakeSharingManagerProvider sharing_manager_provider_;
  FakeHostInstanceDelegate instance_delegate_;
  Host host_;
  std::vector<mojo::PendingRemote<mojom::WebClientHandler>> remotes_;
};

class MainPageLoadedCounter {
 public:
  explicit MainPageLoadedCounter(GlicGuestContentsManager& manager)
      : subscription_(manager.guest_status().AddObserver(
            base::BindRepeating(&MainPageLoadedCounter::OnGuestStatusChanged,
                                base::Unretained(this)))) {}

  int count() const { return count_; }

 private:
  void OnGuestStatusChanged(const GuestStatus& status) {
    if (status.main_page_loaded && !was_main_page_loaded_) {
      ++count_;
    }
    was_main_page_loaded_ = status.main_page_loaded;
  }

  int count_ = 0;
  bool was_main_page_loaded_ = false;
  base::CallbackListSubscription subscription_;
};

}  // namespace

TEST(GlicGuestContentsManagerTest,
     ReasonForGuestProcessGoneMapsTerminationStatus) {
  EXPECT_EQ(GlicGuestContentsManager::ReasonForGuestProcessGoneForTesting(
                base::TERMINATION_STATUS_PROCESS_CRASHED),
            ClientLoadErrorReason::kGuestProcessCrashed);
  EXPECT_EQ(GlicGuestContentsManager::ReasonForGuestProcessGoneForTesting(
                base::TERMINATION_STATUS_PROCESS_WAS_KILLED),
            ClientLoadErrorReason::kGuestProcessKilled);
  EXPECT_EQ(GlicGuestContentsManager::ReasonForGuestProcessGoneForTesting(
                base::TERMINATION_STATUS_OOM),
            ClientLoadErrorReason::kGuestProcessOom);
  EXPECT_EQ(GlicGuestContentsManager::ReasonForGuestProcessGoneForTesting(
                base::TERMINATION_STATUS_EVICTED_FOR_MEMORY),
            ClientLoadErrorReason::kGuestProcessOom);
#if BUILDFLAG(IS_CHROMEOS)
  EXPECT_EQ(GlicGuestContentsManager::ReasonForGuestProcessGoneForTesting(
                base::TERMINATION_STATUS_PROCESS_WAS_KILLED_BY_OOM),
            ClientLoadErrorReason::kGuestProcessOom);
#endif
#if BUILDFLAG(IS_ANDROID)
  EXPECT_EQ(GlicGuestContentsManager::ReasonForGuestProcessGoneForTesting(
                base::TERMINATION_STATUS_OOM_PROTECTED),
            ClientLoadErrorReason::kGuestProcessGone);
#endif
  EXPECT_EQ(GlicGuestContentsManager::ReasonForGuestProcessGoneForTesting(
                base::TERMINATION_STATUS_LAUNCH_FAILED),
            ClientLoadErrorReason::kGuestProcessLaunchFailed);
#if BUILDFLAG(IS_WIN)
  EXPECT_EQ(GlicGuestContentsManager::ReasonForGuestProcessGoneForTesting(
                base::TERMINATION_STATUS_INTEGRITY_FAILURE),
            ClientLoadErrorReason::kGuestProcessIntegrityFailure);
#endif
  EXPECT_EQ(GlicGuestContentsManager::ReasonForGuestProcessGoneForTesting(
                base::TERMINATION_STATUS_NORMAL_TERMINATION),
            ClientLoadErrorReason::kGuestProcessGone);
  EXPECT_EQ(GlicGuestContentsManager::ReasonForGuestProcessGoneForTesting(
                base::TERMINATION_STATUS_ABNORMAL_TERMINATION),
            ClientLoadErrorReason::kGuestProcessGone);
}

TEST_F(GlicGuestContentsManagerNavigationTest,
       ReasonForClientLoadTimeoutTracksStages) {
  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());

  // 1. Before any primary-main-frame navigation starts.
  EXPECT_FALSE(manager.has_in_flight_navigation_for_testing());
  EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
            ClientLoadErrorReason::kClientLoadTimeout);

  // 2. Initial primary-main-frame navigation finishes without committing.
  {
    auto uncommitted = content::NavigationSimulator::CreateBrowserInitiated(
        GURL("https://gemini.google.com/204"), web_contents());
    uncommitted->Start();
    EXPECT_TRUE(manager.has_in_flight_navigation_for_testing());
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutNavigationInProgress);
    uncommitted->AbortCommit();
    EXPECT_FALSE(manager.has_in_flight_navigation_for_testing());
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutNavigationNotCommitted);
  }

  // 3. Overlapping in-flight navigations keep the stage in-progress when an
  // earlier pending-commit navigation aborts while the newer one continues.
  {
    auto nav_a = content::NavigationSimulator::CreateBrowserInitiated(
        GURL("https://gemini.google.com/a"), web_contents());
    nav_a->Start();
    nav_a->ReadyToCommit();
    auto nav_b = content::NavigationSimulator::CreateBrowserInitiated(
        GURL("https://gemini.google.com/b"), web_contents());
    nav_b->Start();
    nav_a->AbortCommit();
    EXPECT_TRUE(manager.has_in_flight_navigation_for_testing());
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutNavigationInProgress);

    // 4. Committed regular API-allowed page before and after onload.
    nav_b->SetKeepLoading(true);
    nav_b->Commit();
    EXPECT_FALSE(manager.has_in_flight_navigation_for_testing());
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutBeforeOnload);
    nav_b->StopLoading();
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutAfterOnload);

    // Same-document navigations are ignored by
    // `PrimaryMainFrameNavigationTracker`.
    auto same_doc = content::NavigationSimulator::CreateRendererInitiated(
        GURL("https://gemini.google.com/b#section"), main_rfh());
    same_doc->CommitSameDocument();
    EXPECT_FALSE(manager.has_in_flight_navigation_for_testing());
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutAfterOnload);
  }

  // 5. Subsequent uncommitted navigation after a committed regular page.
  {
    auto uncommitted = content::NavigationSimulator::CreateBrowserInitiated(
        GURL("https://gemini.google.com/204"), web_contents());
    uncommitted->Start();
    uncommitted->AbortCommit();
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutNavigationNotCommitted);
  }

  // 6. Non-regular (login) and disallowed-origin commits fall back to generic
  // kClientLoadTimeout, and AttachGuestContents() resets prior load state.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://accounts.google.com/ServiceLogin"));
  EXPECT_EQ(manager.last_committed_page_type_for_testing(),
            mojom::GuestPageType::kLogin);
  EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
            ClientLoadErrorReason::kClientLoadTimeout);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://example.com/"));
  EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
            ClientLoadErrorReason::kClientLoadTimeout);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://gemini.google.com/app"));
  EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
            ClientLoadErrorReason::kClientLoadTimeoutAfterOnload);
  manager.AttachGuestContentsForTesting(web_contents());
  EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
            ClientLoadErrorReason::kClientLoadTimeout);
}

// A committed HTTP >= 400 response overrides the URL-based `GuestPageType`,
// except for the sorry server's CAPTCHA challenge: a /sorry/ document served
// with exactly 429 stays `kGuestError` so the guest is shown and the user can
// solve it. (A bodiless 429 commits as an error page instead, which the
// browser tests cover.)
TEST_F(GlicGuestContentsManagerNavigationTest,
       SorryPageKeepsGuestErrorOnlyForHttp429) {
  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());

  auto commit_with_status = [&](const GURL& url, std::string_view status) {
    CommitWithResponseStatus(web_contents(), url, status);
    return manager.last_committed_page_type_for_testing();
  };

  const GURL sorry_url("https://gemini.google.com/sorry/index");
  EXPECT_EQ(commit_with_status(sorry_url, "429 Too Many Requests"),
            mojom::GuestPageType::kGuestError);
  EXPECT_EQ(commit_with_status(sorry_url, "403 Forbidden"),
            mojom::GuestPageType::kHttpClientError);
  EXPECT_EQ(commit_with_status(sorry_url, "500 Internal Server Error"),
            mojom::GuestPageType::kHttpServerError);
  // The exemption is specific to /sorry/: a 429 elsewhere is a client error.
  EXPECT_EQ(commit_with_status(GURL("https://gemini.google.com/app"),
                               "429 Too Many Requests"),
            mojom::GuestPageType::kHttpClientError);
}

TEST_F(GlicGuestContentsManagerNavigationTest,
       RecordsNetErrorAndHttpResponseCodeInGuestStatus) {
  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());

  const GURL guest_url("https://gemini.google.com/app");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             guest_url);
  EXPECT_EQ(manager.last_committed_page_type_for_testing(),
            mojom::GuestPageType::kRegular);
  EXPECT_EQ(manager.guest_status()->error, std::nullopt);

  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents(), guest_url, net::ERR_NAME_NOT_RESOLVED);
  EXPECT_EQ(manager.last_committed_page_type_for_testing(),
            mojom::GuestPageType::kLoadError);
  EXPECT_EQ(manager.guest_status()->error,
            (GuestError{mojom::ErrorPanelType::kError,
                        {.reason = ClientLoadErrorReason::kGuestLoadFailed,
                         .net_error = net::ERR_NAME_NOT_RESOLVED}}));

  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents(), guest_url, net::ERR_INTERNET_DISCONNECTED);
  EXPECT_EQ(manager.last_committed_page_type_for_testing(),
            mojom::GuestPageType::kOffline);
  EXPECT_EQ(manager.guest_status()->error,
            (GuestError{mojom::ErrorPanelType::kError,
                        {.reason = ClientLoadErrorReason::kOffline,
                         .net_error = net::ERR_INTERNET_DISCONNECTED}}));

  CommitWithResponseStatus(web_contents(), guest_url, "403 Forbidden");
  EXPECT_EQ(manager.last_committed_page_type_for_testing(),
            mojom::GuestPageType::kHttpClientError);
  EXPECT_EQ(manager.guest_status()->error,
            (GuestError{mojom::ErrorPanelType::kError,
                        {.reason = ClientLoadErrorReason::kGuestHttpClientError,
                         .http_response_code = 403}}));

  CommitWithResponseStatus(web_contents(), guest_url,
                           "503 Service Unavailable");
  EXPECT_EQ(manager.last_committed_page_type_for_testing(),
            mojom::GuestPageType::kHttpServerError);
  EXPECT_EQ(manager.guest_status()->error,
            (GuestError{mojom::ErrorPanelType::kError,
                        {.reason = ClientLoadErrorReason::kGuestHttpServerError,
                         .http_response_code = 503}}));
}

TEST_F(GlicGuestContentsManagerNavigationTest,
       DidStartNavigationResetsLastCommittedPageTypeAndIgnoresLateOnload) {
  base::test::ScopedFeatureList ssr_loader;
  ssr_loader.InitAndEnableFeatureWithParameters(
      features::kGlicSsr,
      {{features::kGlicShowLoaderUntilMainPageOnload.name, "true"}});
  profile()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));

  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());

  // Navigating away from a login page clears `last_committed_page_type()`
  // immediately so `Host::ComputeIsShowingNativeLoading()` is not suppressed.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://accounts.google.com/ServiceLogin"));
  ASSERT_EQ(manager.last_committed_page_type_for_testing(),
            mojom::GuestPageType::kLogin);

  auto regular_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://gemini.google.com/app"), web_contents());
  regular_nav->SetKeepLoading(true);
  regular_nav->Start();
  EXPECT_EQ(manager.last_committed_page_type_for_testing(), std::nullopt);

  regular_nav->Commit();
  ASSERT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
            ClientLoadErrorReason::kClientLoadTimeoutBeforeOnload);
  ASSERT_FALSE(manager.guest_status()->main_page_loaded);

  // Starting a new cross-document navigation prevents a late onload from the
  // outgoing document from marking the main page loaded or changing the stage.
  auto next_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://accounts.google.com/ServiceLogin"), web_contents());
  next_nav->Start();
  EXPECT_EQ(manager.last_committed_page_type_for_testing(), std::nullopt);
  EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
            ClientLoadErrorReason::kClientLoadTimeoutNavigationInProgress);

  manager.DocumentOnLoadCompletedForTesting();
  EXPECT_FALSE(manager.guest_status()->main_page_loaded);
  EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
            ClientLoadErrorReason::kClientLoadTimeoutNavigationInProgress);
  next_nav->AbortCommit();
}

TEST_F(GlicGuestContentsManagerNavigationTest,
       BlockedNavigationPreservesOverlappingAndPreOnloadStages) {
  base::test::ScopedFeatureList ssr_loader;
  ssr_loader.InitAndEnableFeatureWithParameters(
      features::kGlicSsr,
      {{features::kGlicShowLoaderUntilMainPageOnload.name, "true"}});
  profile()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));

  GlicGuestContentsManager manager;
  MainPageLoadedCounter loaded_counter(manager);
  manager.AttachGuestContentsForTesting(web_contents());

  content::TestNavigationThrottleInserter throttle_inserter(
      web_contents(),
      base::BindLambdaForTesting(
          [&](content::NavigationThrottleRegistry& registry) {
            content::NavigationHandle& handle = registry.GetNavigationHandle();
            const GURL url = handle.GetURL();
            std::optional<mojom::GuestPageType> blocked_type;
            if (url.path().starts_with("/blocked")) {
              blocked_type = mojom::GuestPageType::kDisabledByAdmin;
            } else if (url.host() == "blocked.example.com") {
              blocked_type = mojom::GuestPageType::kOriginBlocked;
            }
            if (!blocked_type) {
              return;
            }
            auto throttle =
                std::make_unique<content::TestNavigationThrottle>(registry);
            const int64_t nav_id = handle.GetNavigationId();
            throttle->SetCallback(
                content::TestNavigationThrottle::WILL_START_REQUEST,
                base::BindLambdaForTesting([&, nav_id, blocked_type, url]() {
                  manager.OnGuestNavigationBlocked(nav_id, *blocked_type, url);
                }));
            throttle->SetResponse(
                content::TestNavigationThrottle::WILL_START_REQUEST,
                content::TestNavigationThrottle::SYNCHRONOUS,
                content::NavigationThrottle::CANCEL_AND_IGNORE);
            registry.AddThrottle(std::move(throttle));
          }));

  // Commit an initial `gemini.google.com` document so same-site navigations
  // commit in the active `RenderFrameHost` rather than a speculative one that
  // `OnRequestFailedInternal` tears down when another navigation fails.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://gemini.google.com/initial"));

  // 1. A blocked navigation cancelled while an earlier pending-commit
  // navigation is still in flight leaves the stage in-progress and does not
  // carry its blocked status over if the earlier navigation later aborts.
  {
    auto nav_a = content::NavigationSimulator::CreateBrowserInitiated(
        GURL("https://gemini.google.com/pending"), web_contents());
    nav_a->Start();
    nav_a->ReadyToCommit();

    const GURL blocked_url("https://gemini.google.com/blocked");
    DidFinishNavigationWaiter finish_waiter(web_contents(), blocked_url);
    auto blocked_b = content::NavigationSimulator::CreateBrowserInitiated(
        blocked_url, web_contents());
    blocked_b->Start();
    // `WillStartRequest` cancellation posts `OnRequestFailedInternal` to
    // dispatch `DidFinishNavigation` asynchronously.
    finish_waiter.Wait();
    EXPECT_TRUE(blocked_b->HasFailed());
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutNavigationInProgress);

    nav_a->AbortCommit();
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutNavigationNotCommitted);
  }

  // 2. A standalone blocked navigation with no active client falls back to
  // generic `kClientLoadTimeout`.
  {
    const GURL blocked_url("https://gemini.google.com/blocked_initial");
    DidFinishNavigationWaiter finish_waiter(web_contents(), blocked_url);
    auto blocked = content::NavigationSimulator::CreateBrowserInitiated(
        blocked_url, web_contents());
    blocked->Start();
    finish_waiter.Wait();
    EXPECT_TRUE(blocked->HasFailed());
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeout);
    manager.ClearGuestError();
  }

  // 3. When a warmed client binds before `onload` and a disallowed navigation
  // is cancelled, the pre-onload stage is preserved so `onload` still
  // completes normally afterward.
  {
    const int baseline_loaded_count = loaded_counter.count();
    auto regular_nav = content::NavigationSimulator::CreateBrowserInitiated(
        GURL("https://gemini.google.com/app"), web_contents());
    regular_nav->SetKeepLoading(true);
    regular_nav->Start();
    regular_nav->Commit();
    ASSERT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutBeforeOnload);

    mojo::PendingRemote<mojom::WebClientHandler> client_remote;
    manager.BindWebClient(client_remote.InitWithNewPipeAndPassReceiver());

    const GURL blocked_url("https://blocked.example.com/subframe_top");
    DidFinishNavigationWaiter finish_waiter(web_contents(), blocked_url);
    auto blocked = content::NavigationSimulator::CreateRendererInitiated(
        blocked_url, main_rfh());
    blocked->Start();
    finish_waiter.Wait();
    EXPECT_TRUE(blocked->HasFailed());
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutBeforeOnload);
    EXPECT_FALSE(manager.guest_status()->main_page_loaded);
    EXPECT_EQ(loaded_counter.count(), baseline_loaded_count);

    regular_nav->StopLoading();
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutAfterOnload);
    EXPECT_TRUE(manager.guest_status()->main_page_loaded);
    EXPECT_EQ(loaded_counter.count(), baseline_loaded_count + 1);

    // 4. Cancelling a disallowed navigation after `onload` restores both
    // `kClientLoadTimeoutAfterOnload` and `guest_status()->main_page_loaded`
    // (and re-notifies observers after `DidStartNavigation()` cleared it).
    const GURL post_onload_blocked_url(
        "https://blocked.example.com/after_onload");
    DidFinishNavigationWaiter post_onload_waiter(web_contents(),
                                                 post_onload_blocked_url);
    auto blocked_after_onload =
        content::NavigationSimulator::CreateRendererInitiated(
            post_onload_blocked_url, main_rfh());
    blocked_after_onload->Start();
    post_onload_waiter.Wait();
    EXPECT_TRUE(blocked_after_onload->HasFailed());
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutAfterOnload);
    EXPECT_TRUE(manager.guest_status()->main_page_loaded);
    EXPECT_EQ(loaded_counter.count(), baseline_loaded_count + 2);
  }
}

TEST_F(GlicGuestContentsManagerNavigationTest,
       MainPageOnloadIgnoredWhenUnconsented) {
  base::test::ScopedFeatureList ssr_loader;
  ssr_loader.InitWithFeaturesAndParameters(
      {{features::kGlicSsr,
        {{features::kGlicShowLoaderUntilMainPageOnload.name, "true"}}}},
      {features::kGlicFreSsr});

  GlicGuestContentsManager manager;
  MainPageLoadedCounter loaded_counter(manager);
  manager.AttachGuestContentsForTesting(web_contents());

  // Unconsented profiles still advance timeout load stages on onload, but must
  // not mark `guest_status()->main_page_loaded` or notify observers.
  for (prefs::FreStatus fre_status :
       {prefs::FreStatus::kNotStarted, prefs::FreStatus::kIncomplete}) {
    profile()->GetPrefs()->SetInteger(prefs::kGlicCompletedFre,
                                      static_cast<int>(fre_status));
    ASSERT_FALSE(GlicEnabling::HasConsentedForProfile(profile()));

    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("https://gemini.google.com/app"));
    EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
              ClientLoadErrorReason::kClientLoadTimeoutAfterOnload);
    EXPECT_FALSE(manager.guest_status()->main_page_loaded);
    EXPECT_EQ(loaded_counter.count(), 0);
  }

  // Once the profile consents, main-page onload updates `guest_status()`.
  profile()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));
  ASSERT_TRUE(GlicEnabling::HasConsentedForProfile(profile()));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://gemini.google.com/app"));
  EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
            ClientLoadErrorReason::kClientLoadTimeoutAfterOnload);
  EXPECT_TRUE(manager.guest_status()->main_page_loaded);
  EXPECT_EQ(loaded_counter.count(), 1);
}

TEST_F(GlicGuestContentsManagerNavigationTest,
       MainPageOnloadHandledWhenFreSsrEnabledForUnconsented) {
  GlicGuestContentsManager manager;
  MainPageLoadedCounter loaded_counter(manager);
  manager.AttachGuestContentsForTesting(web_contents());

  // kGlicFreSsr defaults to show_loader_until_main_page_onload=true, so
  // unconsented profiles mark `guest_status()->main_page_loaded` and notify
  // observers, while consented profiles do not when kGlicSsr is disabled.
  {
    base::test::ScopedFeatureList fre_ssr_default;
    fre_ssr_default.InitWithFeatures({features::kGlicFreSsr},
                                     {features::kGlicSsr});

    profile()->GetPrefs()->SetInteger(
        prefs::kGlicCompletedFre,
        static_cast<int>(prefs::FreStatus::kCompleted));
    ASSERT_TRUE(GlicEnabling::HasConsentedForProfile(profile()));
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("https://gemini.google.com/app"));
    EXPECT_FALSE(manager.guest_status()->main_page_loaded);
    EXPECT_EQ(loaded_counter.count(), 0);

    int expected_count = 0;
    for (prefs::FreStatus fre_status :
         {prefs::FreStatus::kNotStarted, prefs::FreStatus::kIncomplete}) {
      profile()->GetPrefs()->SetInteger(prefs::kGlicCompletedFre,
                                        static_cast<int>(fre_status));
      ASSERT_FALSE(GlicEnabling::HasConsentedForProfile(profile()));

      content::NavigationSimulator::NavigateAndCommitFromBrowser(
          web_contents(), GURL("https://gemini.google.com/app"));
      EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
                ClientLoadErrorReason::kClientLoadTimeoutAfterOnload);
      EXPECT_TRUE(manager.guest_status()->main_page_loaded);
      EXPECT_EQ(loaded_counter.count(), ++expected_count);
    }
  }

  // When kGlicFreSsr overrides show_loader_until_main_page_onload=false, the
  // loader is disabled immediately so onload does not mark `main_page_loaded`.
  {
    base::test::ScopedFeatureList fre_ssr_immediate;
    fre_ssr_immediate.InitWithFeaturesAndParameters(
        {{features::kGlicFreSsr,
          {{features::kGlicFreSsrShowLoaderUntilMainPageOnload.name,
            "false"}}}},
        {features::kGlicSsr});

    profile()->GetPrefs()->SetInteger(
        prefs::kGlicCompletedFre,
        static_cast<int>(prefs::FreStatus::kNotStarted));
    ASSERT_FALSE(GlicEnabling::HasConsentedForProfile(profile()));

    const int count_before = loaded_counter.count();
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("https://gemini.google.com/app"));
    EXPECT_FALSE(manager.guest_status()->main_page_loaded);
    EXPECT_EQ(loaded_counter.count(), count_before);
  }
}

TEST_F(GlicGuestContentsManagerConsumerNavigationTest,
       GuestClientHistogramNotEmittedForConsumerProfile) {
  ASSERT_EQ(GetGlicProviderSpec(profile()).GetGeicSpec(), nullptr);

  base::HistogramTester histogram_tester;
  TestGlicHost test_host(profile());
  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());
  manager.AttachToHost(test_host.host());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://gemini.google.com/app"));
  // Prove `is_api_allowed` was true so execution reached the `GetGeicSpec()`
  // gate before `WebClientInitialized()`.
  EXPECT_EQ(manager.last_committed_page_type_for_testing(),
            mojom::GuestPageType::kRegular);
  EXPECT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
            ClientLoadErrorReason::kClientLoadTimeoutAfterOnload);
  test_host.InitializeWebClient(manager);

  histogram_tester.ExpectTotalCount("Geic.GuestClient", 0);
}

TEST_F(GlicGuestContentsManagerGeicNavigationTest,
       GuestClientHistogramEmitsOnceOnlyWhenWebClientInitializes) {
  ASSERT_NE(GetGlicProviderSpec(profile()).GetGeicSpec(), nullptr);

  base::HistogramTester histogram_tester;
  TestGlicHost test_host(profile());
  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());
  manager.AttachToHost(test_host.host());

  // Regular API-allowed commit without WebClientInitialized() must not record.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("https://business.gemini.google/side-panel?configId=test&hl=en"));
  histogram_tester.ExpectTotalCount("Geic.GuestClient", 0);

  // First initialization records once.
  test_host.InitializeWebClient(manager);
  histogram_tester.ExpectUniqueSample("Geic.GuestClient",
                                      geic::GeicGuestClientType::kClassic, 1);

  // Initializing again without a new cross-document commit must not re-emit.
  manager.WebClientInitialized();
  histogram_tester.ExpectUniqueSample("Geic.GuestClient",
                                      geic::GeicGuestClientType::kClassic, 1);

  // A cross-document reload records again only once it initializes.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("https://business.gemini.google/side-panel?configId=test&hl=en"));
  histogram_tester.ExpectTotalCount("Geic.GuestClient", 1);
  test_host.InitializeWebClient(manager);
  histogram_tester.ExpectUniqueSample("Geic.GuestClient",
                                      geic::GeicGuestClientType::kClassic, 2);

  // Reattaching guest contents clears stored state so init emits nothing.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("https://business.gemini.google/side-panel?configId=test"));
  manager.AttachGuestContentsForTesting(web_contents());
  test_host.InitializeWebClient(manager);
  histogram_tester.ExpectTotalCount("Geic.GuestClient", 2);
}

TEST_F(GlicGuestContentsManagerGeicNavigationTest,
       GuestClientHistogramEmitsForWarmedGuestClassic) {
  ASSERT_NE(GetGlicProviderSpec(profile()).GetGeicSpec(), nullptr);

  base::HistogramTester histogram_tester;
  TestGlicHost test_host(profile());
  GlicGuestContentsManager manager;
  // Start unattached (`host_ == nullptr`) to exercise warmed preloading.
  manager.AttachGuestContentsForTesting(web_contents());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("https://business.gemini.google/side-panel?configId=test&hl=en"));
  manager.BindWebClient(test_host.NewReceiver());
  EXPECT_TRUE(manager.has_pending_web_client_receiver_for_testing());
  histogram_tester.ExpectTotalCount("Geic.GuestClient", 0);

  // Attaching to a host binds the pending receiver without recording yet.
  manager.AttachToHost(test_host.host());
  EXPECT_FALSE(manager.has_pending_web_client_receiver_for_testing());
  histogram_tester.ExpectTotalCount("Geic.GuestClient", 0);

  // Initialization records once, and same-document navs do not re-emit.
  manager.WebClientInitialized();
  histogram_tester.ExpectUniqueSample("Geic.GuestClient",
                                      geic::GeicGuestClientType::kClassic, 1);
  histogram_tester.ExpectBucketCount(
      "Geic.GuestClient", geic::GeicGuestClientType::kUnspecified, 0);

  auto same_doc = content::NavigationSimulator::CreateRendererInitiated(
      GURL("https://business.gemini.google/side-panel?configId=test&hl=en#s"),
      main_rfh());
  same_doc->CommitSameDocument();
  manager.WebClientInitialized();
  histogram_tester.ExpectTotalCount("Geic.GuestClient", 1);

  // Subsequent cross-document commits on an API-allowed origin continue to
  // record the configured client type once initialized regardless of path.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://business.gemini.google/"));
  test_host.InitializeWebClient(manager);
  histogram_tester.ExpectUniqueSample("Geic.GuestClient",
                                      geic::GeicGuestClientType::kClassic, 2);
}

TEST_F(GlicGuestContentsManagerGeicGeminiAgentNavigationTest,
       GuestClientHistogramPreservesGeminiAgentAcrossReloadAndRedirects) {
  ASSERT_NE(GetGlicProviderSpec(profile()).GetGeicSpec(), nullptr);

  base::HistogramTester histogram_tester;
  TestGlicHost test_host(profile());
  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());
  manager.AttachToHost(test_host.host());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("https://business.gemini.google/gemini-enterprise/cid/abc123/"
           "side-panel"));
  test_host.InitializeWebClient(manager);
  histogram_tester.ExpectUniqueSample(
      "Geic.GuestClient", geic::GeicGuestClientType::kGeminiAgent, 1);
  histogram_tester.ExpectBucketCount(
      "Geic.GuestClient", geic::GeicGuestClientType::kUnspecified, 0);

  // Client-side redirects followed by a cross-document reload commit
  // `/sessions/x` or `/`; classification uses the configured guest URL so it
  // continues to record GeminiAgent.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://business.gemini.google/sessions/x"));
  test_host.InitializeWebClient(manager);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://business.gemini.google/"));
  test_host.InitializeWebClient(manager);
  histogram_tester.ExpectUniqueSample(
      "Geic.GuestClient", geic::GeicGuestClientType::kGeminiAgent, 3);
}

TEST_F(GlicGuestContentsManagerGeicUnrecognizedNavigationTest,
       GuestClientHistogramIgnoresCommittedUrlForNonRootUnrecognizedConfig) {
  ASSERT_NE(GetGlicProviderSpec(profile()).GetGeicSpec(), nullptr);

  base::HistogramTester histogram_tester;
  TestGlicHost test_host(profile());
  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());
  manager.AttachToHost(test_host.host());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("https://business.gemini.google/side-panel?configId=test"));
  test_host.InitializeWebClient(manager);
  histogram_tester.ExpectUniqueSample(
      "Geic.GuestClient", geic::GeicGuestClientType::kUnrecognized, 1);
  histogram_tester.ExpectBucketCount("Geic.GuestClient", 3, 1);
  histogram_tester.ExpectBucketCount(
      "Geic.GuestClient", geic::GeicGuestClientType::kUnspecified, 0);
}

TEST_F(GlicGuestContentsManagerGeicBareRootNavigationTest,
       GuestClientHistogramClassifiesCommittedUrlForBareRootConfig) {
  ASSERT_NE(GetGlicProviderSpec(profile()).GetGeicSpec(), nullptr);

  {
    base::HistogramTester histogram_tester;
    TestGlicHost test_host(profile());
    GlicGuestContentsManager manager;
    manager.AttachGuestContentsForTesting(web_contents());
    manager.AttachToHost(test_host.host());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(),
        GURL("https://business.gemini.google/side-panel?configId=test"));
    test_host.InitializeWebClient(manager);
    histogram_tester.ExpectUniqueSample("Geic.GuestClient",
                                        geic::GeicGuestClientType::kClassic, 1);
  }
  {
    base::HistogramTester histogram_tester;
    TestGlicHost test_host(profile());
    GlicGuestContentsManager manager;
    manager.AttachGuestContentsForTesting(web_contents());
    manager.AttachToHost(test_host.host());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(),
        GURL("https://business.gemini.google/work/cid/abc123/side-panel"));
    // Client-side same-document router rewrite strips `/side-panel` before
    // `WebClientInitialized()`; commit-time classification preserves
    // GeminiAgent.
    auto same_doc = content::NavigationSimulator::CreateRendererInitiated(
        GURL("https://business.gemini.google/work/cid/abc123/"), main_rfh());
    same_doc->CommitSameDocument();
    test_host.InitializeWebClient(manager);
    // Once GeminiAgent is latched in this guest, subsequent reloads whose
    // client-side router stripped `/side-panel` still record GeminiAgent.
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(),
        GURL("https://business.gemini.google/work/cid/abc123/?hl=en-US"));
    test_host.InitializeWebClient(manager);
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("https://business.gemini.google/sessions/42"));
    test_host.InitializeWebClient(manager);
    histogram_tester.ExpectUniqueSample(
        "Geic.GuestClient", geic::GeicGuestClientType::kGeminiAgent, 3);
  }
  {
    base::HistogramTester histogram_tester;
    TestGlicHost test_host(profile());
    GlicGuestContentsManager manager;
    manager.AttachGuestContentsForTesting(web_contents());
    manager.AttachToHost(test_host.host());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(), GURL("https://business.gemini.google/sessions/42"));
    test_host.InitializeWebClient(manager);
    histogram_tester.ExpectUniqueSample(
        "Geic.GuestClient", geic::GeicGuestClientType::kUnrecognized, 1);
    histogram_tester.ExpectBucketCount(
        "Geic.GuestClient", geic::GeicGuestClientType::kUnspecified, 0);

    // An initial Unrecognized commit does not prevent latching Classic later,
    // and reattaching guest contents clears the per-guest latch.
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(),
        GURL("https://business.gemini.google/side-panel?configId=test"));
    test_host.InitializeWebClient(manager);
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(),
        GURL("https://business.gemini.google/work/cid/abc123/"));
    test_host.InitializeWebClient(manager);
    histogram_tester.ExpectBucketCount("Geic.GuestClient",
                                       geic::GeicGuestClientType::kClassic, 2);

    manager.AttachGuestContentsForTesting(web_contents());
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents(),
        GURL("https://business.gemini.google/work/cid/abc123/"));
    test_host.InitializeWebClient(manager);
    histogram_tester.ExpectBucketCount(
        "Geic.GuestClient", geic::GeicGuestClientType::kUnrecognized, 2);
  }
}

TEST_F(GlicGuestContentsManagerGeicBareRootNavigationTest,
       GuestClientHistogramPreservesLatchAcrossRenderProcessGone) {
  ASSERT_NE(GetGlicProviderSpec(profile()).GetGeicSpec(), nullptr);

  base::HistogramTester histogram_tester;
  TestGlicHost test_host(profile());
  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());
  manager.AttachToHost(test_host.host());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("https://business.gemini.google/work/cid/abc123/side-panel"));
  test_host.InitializeWebClient(manager);
  histogram_tester.ExpectUniqueSample(
      "Geic.GuestClient", geic::GeicGuestClientType::kGeminiAgent, 1);

  // Renderer crash preserves the per-guest latch so the post-crash reload
  // committing the client-side-rewritten path keeps `GeminiAgent`.
  static_cast<content::MockRenderProcessHost*>(main_rfh()->GetProcess())
      ->SimulateCrash();

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://business.gemini.google/work/cid/abc123/"));
  test_host.InitializeWebClient(manager);
  histogram_tester.ExpectUniqueSample(
      "Geic.GuestClient", geic::GeicGuestClientType::kGeminiAgent, 2);
  histogram_tester.ExpectBucketCount(
      "Geic.GuestClient", geic::GeicGuestClientType::kUnrecognized, 0);
}

TEST_F(GlicGuestContentsManagerGeicBareRootNavigationTest,
       GuestClientHistogramLatchUsesMostRecentRecognizedClient) {
  ASSERT_NE(GetGlicProviderSpec(profile()).GetGeicSpec(), nullptr);

  base::HistogramTester histogram_tester;
  TestGlicHost test_host(profile());
  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());
  manager.AttachToHost(test_host.host());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("https://business.gemini.google/side-panel?configId=test"));
  test_host.InitializeWebClient(manager);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(),
      GURL("https://business.gemini.google/work/cid/abc123/side-panel"));
  test_host.InitializeWebClient(manager);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://business.gemini.google/sessions/42"));
  test_host.InitializeWebClient(manager);

  histogram_tester.ExpectBucketCount("Geic.GuestClient",
                                     geic::GeicGuestClientType::kClassic, 1);
  histogram_tester.ExpectBucketCount(
      "Geic.GuestClient", geic::GeicGuestClientType::kGeminiAgent, 2);
  histogram_tester.ExpectBucketCount(
      "Geic.GuestClient", geic::GeicGuestClientType::kUnrecognized, 0);
  histogram_tester.ExpectTotalCount("Geic.GuestClient", 3);
}

TEST_F(
    GlicGuestContentsManagerGeicNavigationTest,
    GuestClientHistogramIgnoresNonRegularDisallowedAndUncommittedNavigations) {
  ASSERT_NE(GetGlicProviderSpec(profile()).GetGeicSpec(), nullptr);

  base::HistogramTester histogram_tester;
  TestGlicHost test_host(profile());
  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());
  manager.AttachToHost(test_host.host());

  // Regular commit followed by a non-regular commit on an API-allowed origin
  // (`/_up/login` or HTTP 403) clears stored type so init emits nothing.
  const GURL regular_url(
      "https://business.gemini.google/side-panel?configId=test");
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             regular_url);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://business.gemini.google/_up/login"));
  test_host.InitializeWebClient(manager);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             regular_url);
  CommitWithResponseStatus(web_contents(),
                           GURL("https://business.gemini.google/side-panel"),
                           "403 Forbidden");
  test_host.InitializeWebClient(manager);

  // Regular commit followed by a disallowed-origin commit also emits nothing.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                             regular_url);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://gemini.cloud.google/side-panel"));
  ASSERT_EQ(manager.last_committed_page_type_for_testing(),
            mojom::GuestPageType::kRegular);
  ASSERT_EQ(manager.ReasonForClientLoadTimeoutForTesting(),
            ClientLoadErrorReason::kClientLoadTimeout);
  test_host.InitializeWebClient(manager);

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://accounts.google.com/ServiceLogin"));
  test_host.InitializeWebClient(manager);
  CommitWithResponseStatus(web_contents(),
                           GURL("https://business.gemini.google/sorry/index"),
                           "429 Too Many Requests");
  test_host.InitializeWebClient(manager);
  CommitWithResponseStatus(web_contents(),
                           GURL("https://business.gemini.google/side-panel"),
                           "500 Internal Server Error");
  test_host.InitializeWebClient(manager);

  auto error_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://business.gemini.google/side-panel"), web_contents());
  error_nav->Fail(net::ERR_INTERNET_DISCONNECTED);
  error_nav->CommitErrorPage();
  test_host.InitializeWebClient(manager);

  auto aborted_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://business.gemini.google/side-panel"), web_contents());
  aborted_nav->Start();
  aborted_nav->AbortCommit();
  test_host.InitializeWebClient(manager);

  histogram_tester.ExpectTotalCount("Geic.GuestClient", 0);
}

TEST_F(GlicGuestContentsManagerGeicNavigationTest,
       GuestClientHistogramBlockedNavigationHandling) {
  ASSERT_NE(GetGlicProviderSpec(profile()).GetGeicSpec(), nullptr);

  base::HistogramTester histogram_tester;
  TestGlicHost test_host(profile());
  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());
  manager.AttachToHost(test_host.host());

  const GURL regular_url(
      "https://business.gemini.google/side-panel?configId=test");
  auto commit_and_block = [&](int64_t nav_id, mojom::GuestPageType type) {
    content::NavigationSimulator::NavigateAndCommitFromBrowser(web_contents(),
                                                               regular_url);
    ASSERT_FALSE(manager.HasActiveOrPendingWebClient());
    manager.OnGuestNavigationBlocked(nav_id, type, regular_url);
    test_host.InitializeWebClient(manager);
  };

  // Pre-connect `kOriginBlocked` cancels the blocked navigation without tearing
  // down the live GE document, so recovering and initializing still records 1.
  commit_and_block(1, mojom::GuestPageType::kOriginBlocked);
  histogram_tester.ExpectUniqueSample("Geic.GuestClient",
                                      geic::GeicGuestClientType::kClassic, 1);

  // Terminal blocks clear stored state so later initialization emits nothing.
  commit_and_block(2, mojom::GuestPageType::kDisabledByAdmin);
  histogram_tester.ExpectTotalCount("Geic.GuestClient", 1);
  commit_and_block(3, mojom::GuestPageType::kSignInRequired);
  histogram_tester.ExpectTotalCount("Geic.GuestClient", 1);
}

TEST_F(GlicGuestContentsManagerHostTest,
       DidGetUserInteractionNotifiesHostObservers) {
  class GuestInteractionObserver : public Host::Observer {
   public:
    explicit GuestInteractionObserver(Host* host) {
      observation_.Observe(host);
    }

    void PanelUserInteraction() override { ++interaction_count_; }
    int interaction_count() const { return interaction_count_; }

   private:
    int interaction_count_ = 0;
    base::ScopedObservation<Host, Host::Observer> observation_{this};
  };

  TestGlicHost test_host(profile());
  GuestInteractionObserver observer(test_host.host());

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://gemini.google.com/app"));
  content::RenderFrameHostTester::For(web_contents()->GetPrimaryMainFrame())
      ->InitializeRenderFrameIfNeeded();
  // Flush post-navigation paint-holding so ForwardMouseEvent() dispatches
  // immediately in unit tests without a real compositor frame.
  web_contents()->WasHidden();
  web_contents()->WasShown();

  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());

  content::RenderWidgetHost* rwh =
      web_contents()->GetPrimaryMainFrame()->GetRenderWidgetHost();
  ASSERT_NE(nullptr, rwh);

  blink::WebMouseEvent mouse_down(blink::WebInputEvent::Type::kMouseDown,
                                  blink::WebInputEvent::kNoModifiers,
                                  base::TimeTicks::Now());
  mouse_down.button = blink::WebMouseEvent::Button::kLeft;
  mouse_down.SetPositionInWidget(1, 1);
  mouse_down.click_count = 1;

  // User interaction before AttachToHost() is ignored safely.
  rwh->ForwardMouseEvent(mouse_down);
  EXPECT_EQ(observer.interaction_count(), 0);

  manager.AttachToHost(test_host.host());

  // Non-interaction mouse movement does not notify host observers.
  blink::WebMouseEvent mouse_move(blink::WebInputEvent::Type::kMouseMove,
                                  blink::WebInputEvent::kNoModifiers,
                                  base::TimeTicks::Now());
  mouse_move.SetPositionInWidget(2, 2);
  rwh->ForwardMouseEvent(mouse_move);
  EXPECT_EQ(observer.interaction_count(), 0);

  // Direct user interaction notifies host observers.
  rwh->ForwardMouseEvent(mouse_down);
  EXPECT_EQ(observer.interaction_count(), 1);

  class ScopedShortcutWebContentsDelegate
      : public content::WebContentsDelegate {
   public:
    // `web_contents` must be non-null and outlive this object.
    explicit ScopedShortcutWebContentsDelegate(
        content::WebContents* web_contents)
        : web_contents_(CHECK_DEREF(web_contents)),
          previous_delegate_(web_contents_->GetDelegate()) {
      web_contents_->SetDelegate(this);
    }
    ~ScopedShortcutWebContentsDelegate() override {
      web_contents_->SetDelegate(previous_delegate_);
    }

    void set_mark_as_shortcut(bool value) { mark_as_shortcut_ = value; }

    content::KeyboardEventProcessingResult PreHandleKeyboardEvent(
        content::WebContents* source,
        const input::NativeWebKeyboardEvent& event) override {
      return mark_as_shortcut_
                 ? content::KeyboardEventProcessingResult::
                       NOT_HANDLED_IS_SHORTCUT
                 : content::KeyboardEventProcessingResult::NOT_HANDLED;
    }

   private:
    const raw_ref<content::WebContents> web_contents_;
    raw_ptr<content::WebContentsDelegate> previous_delegate_;
    bool mark_as_shortcut_ = false;
  };

  ScopedShortcutWebContentsDelegate shortcut_delegate(web_contents());
  auto send_key = [&](ui::KeyboardCode key_code, int modifiers,
                      bool is_browser_shortcut = false) {
    shortcut_delegate.set_mark_as_shortcut(is_browser_shortcut);
    input::NativeWebKeyboardEvent key_event(
        blink::WebInputEvent::Type::kRawKeyDown, modifiers,
        base::TimeTicks::Now());
    key_event.windows_key_code = key_code;
    rwh->ForwardKeyboardEvent(key_event);
  };

  // Bare modifier keys, focus/dismissal keys, and browser shortcut chords do
  // not count as direct panel interaction.
  send_key(ui::VKEY_CONTROL, blink::WebInputEvent::kControlKey);
  send_key(ui::VKEY_MENU, blink::WebInputEvent::kAltKey);
  send_key(ui::VKEY_LWIN, blink::WebInputEvent::kMetaKey);
  send_key(ui::VKEY_SHIFT, blink::WebInputEvent::kShiftKey);
  send_key(ui::VKEY_ALTGR, blink::WebInputEvent::kAltGrKey);
  send_key(ui::VKEY_ESCAPE, blink::WebInputEvent::kNoModifiers);
  send_key(ui::VKEY_TAB, blink::WebInputEvent::kNoModifiers);
  send_key(ui::VKEY_F6, blink::WebInputEvent::kNoModifiers);
  send_key(ui::VKEY_T, blink::WebInputEvent::kControlKey);
  send_key(ui::VKEY_T, blink::WebInputEvent::kMetaKey);
  send_key(ui::VKEY_V,
           blink::WebInputEvent::kControlKey | blink::WebInputEvent::kAltKey);
#if BUILDFLAG(IS_MAC)
  send_key(ui::VKEY_V, blink::WebInputEvent::kControlKey);
  send_key(ui::VKEY_V,
           blink::WebInputEvent::kMetaKey | blink::WebInputEvent::kAltKey);
#else
  send_key(ui::VKEY_A, blink::WebInputEvent::kAltKey);
  send_key(ui::VKEY_V, blink::WebInputEvent::kMetaKey);
#endif
  send_key(ui::VKEY_A, blink::WebInputEvent::kNoModifiers,
           /*is_browser_shortcut=*/true);
  EXPECT_EQ(observer.interaction_count(), 1);

  // Regular character input and AltGr / macOS Option character input notify
  // host observers.
  send_key(ui::VKEY_A, blink::WebInputEvent::kNoModifiers);
  EXPECT_EQ(observer.interaction_count(), 2);

  send_key(ui::VKEY_E,
           blink::WebInputEvent::kAltKey | blink::WebInputEvent::kAltGrKey);
  EXPECT_EQ(observer.interaction_count(), 3);

  int expected_count = 3;
#if BUILDFLAG(IS_MAC)
  // On macOS, Option maps strictly to kAltKey and is used for composed text
  // (e.g. Option+3) and word editing (e.g. Option+Backspace).
  send_key(ui::VKEY_3, blink::WebInputEvent::kAltKey);
  EXPECT_EQ(observer.interaction_count(), ++expected_count);

  send_key(ui::VKEY_BACK, blink::WebInputEvent::kAltKey);
  EXPECT_EQ(observer.interaction_count(), ++expected_count);
#endif

  // Keyboard paste shortcuts notify host observers, even when marked as a
  // browser shortcut (e.g. Cmd+V / IDC_PASTE on macOS).
#if BUILDFLAG(IS_MAC)
  constexpr int kPasteModifier = blink::WebInputEvent::kMetaKey;
#else
  constexpr int kPasteModifier = blink::WebInputEvent::kControlKey;
#endif
  send_key(ui::VKEY_V, kPasteModifier, /*is_browser_shortcut=*/false);
  EXPECT_EQ(observer.interaction_count(), ++expected_count);

  send_key(ui::VKEY_V, kPasteModifier, /*is_browser_shortcut=*/true);
  EXPECT_EQ(observer.interaction_count(), ++expected_count);

  send_key(ui::VKEY_V, kPasteModifier | blink::WebInputEvent::kShiftKey,
           /*is_browser_shortcut=*/true);
  EXPECT_EQ(observer.interaction_count(), ++expected_count);

#if BUILDFLAG(IS_MAC)
  send_key(ui::VKEY_V,
           blink::WebInputEvent::kMetaKey | blink::WebInputEvent::kAltKey |
               blink::WebInputEvent::kShiftKey,
           /*is_browser_shortcut=*/true);
  EXPECT_EQ(observer.interaction_count(), ++expected_count);
#endif

  send_key(ui::VKEY_PASTE, blink::WebInputEvent::kNoModifiers,
           /*is_browser_shortcut=*/true);
  EXPECT_EQ(observer.interaction_count(), ++expected_count);
}

namespace {

void PostAfterTwoIoHops(base::OnceClosure callback) {
  auto post_to_ui =
      base::BindOnce(base::IgnoreResult(&base::TaskRunner::PostTask),
                     base::SingleThreadTaskRunner::GetCurrentDefault(),
                     FROM_HERE, std::move(callback));
  scoped_refptr<base::SingleThreadTaskRunner> io_runner =
      content::GetIOThreadTaskRunner({});
  io_runner->PostTask(
      FROM_HERE, base::BindOnce(base::IgnoreResult(&base::TaskRunner::PostTask),
                                io_runner, FROM_HERE, std::move(post_to_ui)));
}

void FlushTwoIoHops() {
  base::RunLoop flush_loop;
  PostAfterTwoIoHops(flush_loop.QuitClosure());
  flush_loop.Run();
}

class RecordingGuestContentsManagerObserver : public Host::Observer {
 public:
  // Host::Observer:
  void WebClientStateChanged(mojom::WebClientState state) override {
    states_.push_back(state);
    if (state == mojom::WebClientState::kUninitialized &&
        on_uninitialized_state_) {
      std::move(on_uninitialized_state_).Run();
    } else if (state == mojom::WebClientState::kError && on_error_state_) {
      std::move(on_error_state_).Run();
    }
  }

  void OnGuestStatusChanged(const GuestStatus& status) {
    if (!status.error) {
      return;
    }
    error_reasons_.push_back(status.error->error.reason);
    if (on_guest_error_) {
      std::move(on_guest_error_).Run();
    }
  }

  void SetOnUninitializedState(base::OnceClosure callback) {
    on_uninitialized_state_ = std::move(callback);
  }

  void SetOnErrorState(base::OnceClosure callback) {
    on_error_state_ = std::move(callback);
  }

  void SetOnGuestError(base::OnceClosure callback) {
    on_guest_error_ = std::move(callback);
  }

  const std::vector<mojom::WebClientState>& states() const { return states_; }
  const std::vector<ClientLoadErrorReason>& error_reasons() const {
    return error_reasons_;
  }

 private:
  std::vector<mojom::WebClientState> states_;
  std::vector<ClientLoadErrorReason> error_reasons_;
  base::OnceClosure on_uninitialized_state_;
  base::OnceClosure on_error_state_;
  base::OnceClosure on_guest_error_;
};

struct InitializedDisconnectSetup {
  InitializedDisconnectSetup(Profile* profile,
                             content::WebContents* web_contents)
      : test_host(profile) {
    host_observation.Observe(test_host.host());
    GlicGuestContentsManager& client_manager =
        test_host.AwakenWithGuestContents(web_contents);
    guest_status_subscription = client_manager.guest_status().AddObserver(
        &delegate,
        &RecordingGuestContentsManagerObserver::OnGuestStatusChanged);
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents, GURL("https://gemini.google.com/"));
    client_manager.BindWebClient(handler_remote.BindNewPipeAndPassReceiver());
    handler_remote->WebClientInitialized();
    handler_remote.FlushForTesting();
  }

  Host* host() { return test_host.host(); }
  GlicGuestContentsManager& manager() {
    return CHECK_DEREF(test_host.host()->GetGuestContentsManagerForTesting());
  }

  void DisconnectAndWaitForUninitialized() {
    base::RunLoop uninitialized_loop;
    delegate.SetOnUninitializedState(uninitialized_loop.QuitClosure());
    handler_remote.reset();
    uninitialized_loop.Run();
  }

  RecordingGuestContentsManagerObserver delegate;
  TestGlicHost test_host;
  base::ScopedObservation<Host, Host::Observer> host_observation{&delegate};
  base::CallbackListSubscription guest_status_subscription;
  mojo::Remote<mojom::WebClientHandler> handler_remote;
};

}  // namespace

TEST_F(GlicGuestContentsManagerConsumerNavigationTest,
       DisconnectBeforeRenderProcessGoneDoesNotReportClientError) {
  base::HistogramTester histogram_tester;
  InitializedDisconnectSetup setup(profile(), web_contents());

  ASSERT_TRUE(setup.host()->IsWebClientConnected());
  ASSERT_EQ(setup.host()->client_load_state(), ClientLoadState::kReady);
  ASSERT_THAT(setup.delegate.states(),
              testing::ElementsAre(mojom::WebClientState::kResponsive));

  // Mirror the real renderer-crash race: the unassociated Mojo pipe disconnects
  // on the UI thread first, while `NodeLink` teardown on IO queues
  // `IPC::ChannelProxy::OnPipeError()` on IO (two IO hops) before posting
  // `PrimaryMainFrameRenderProcessGone` back to the UI thread.
  base::RunLoop uninitialized_loop;
  base::RunLoop process_gone_loop;
  setup.delegate.SetOnGuestError(process_gone_loop.QuitClosure());

  bool saw_uninitialized_before_crash = false;
  setup.delegate.SetOnUninitializedState(base::BindLambdaForTesting([&]() {
    saw_uninitialized_before_crash = true;
    EXPECT_THAT(setup.delegate.error_reasons(), testing::IsEmpty());
    EXPECT_THAT(setup.delegate.states(),
                testing::ElementsAre(mojom::WebClientState::kResponsive,
                                     mojom::WebClientState::kUninitialized));
    EXPECT_FALSE(setup.host()->IsWebClientConnected());
    EXPECT_EQ(setup.manager().web_client_access(), nullptr);
    histogram_tester.ExpectBucketCount(
        "Glic.Host.WebClientLifecycleEvent",
        GlicWebClientLifecycleEvent::kDisconnectedOnProcessGone, 0);
    histogram_tester.ExpectBucketCount(
        "Glic.Host.WebClientLifecycleEvent",
        GlicWebClientLifecycleEvent::kDisconnectedAfterInitialization, 0);

    // Schedule the crash from inside the `kUninitialized` notification so it is
    // strictly ordered after `OnDisconnected()` and before `manager`'s deferred
    // `kError` notification (which is posted after `ClearWebClient()`).
    PostAfterTwoIoHops(base::BindOnce(
        [](base::WeakPtr<content::WebContents> contents) {
          ASSERT_TRUE(contents);
          static_cast<content::MockRenderProcessHost*>(
              contents->GetPrimaryMainFrame()->GetProcess())
              ->SimulateCrash();
        },
        web_contents()->GetWeakPtr()));
    uninitialized_loop.Quit();
  }));

  setup.handler_remote.reset();
  uninitialized_loop.Run();

  // After `OnWebClientStateChanged(kUninitialized)` finishes notifying `host`,
  // `Host` has left `kReady` before the crash arrives.
  EXPECT_TRUE(saw_uninitialized_before_crash);
  EXPECT_THAT(setup.delegate.error_reasons(), testing::IsEmpty());
  EXPECT_FALSE(setup.host()->IsWebClientConnected());
  EXPECT_EQ(setup.host()->client_load_state(), ClientLoadState::kLoading);

  process_gone_loop.Run();

  // Flush the two IO-thread hops back to the UI thread so any uncancelled
  // deferred disconnect callback would have executed.
  FlushTwoIoHops();

  EXPECT_TRUE(saw_uninitialized_before_crash);
  EXPECT_THAT(
      setup.delegate.error_reasons(),
      testing::ElementsAre(ClientLoadErrorReason::kGuestProcessCrashed));
  EXPECT_THAT(setup.delegate.states(),
              testing::ElementsAre(mojom::WebClientState::kResponsive,
                                   mojom::WebClientState::kUninitialized));
  histogram_tester.ExpectBucketCount(
      "Glic.Host.WebClientLifecycleEvent",
      GlicWebClientLifecycleEvent::kDisconnectedOnProcessGone, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.Host.WebClientLifecycleEvent",
      GlicWebClientLifecycleEvent::kDisconnectedAfterInitialization, 0);
  histogram_tester.ExpectBucketCount(
      "Glic.Host.WebClientLifecycleEvent",
      GlicWebClientLifecycleEvent::kDisconnectedBeforeInitialization, 0);
}

TEST_F(GlicGuestContentsManagerConsumerNavigationTest,
       DisconnectWithoutRenderProcessGoneReportsClientError) {
  base::HistogramTester histogram_tester;
  InitializedDisconnectSetup setup(profile(), web_contents());

  base::RunLoop error_loop;
  setup.delegate.SetOnErrorState(error_loop.QuitClosure());
  setup.handler_remote.reset();
  error_loop.Run();

  EXPECT_EQ(setup.manager().web_client_state(),
            mojom::WebClientState::kUninitialized);
  EXPECT_FALSE(setup.host()->IsWebClientConnected());
  EXPECT_THAT(setup.delegate.error_reasons(),
              testing::ElementsAre(ClientLoadErrorReason::kClientError));
  EXPECT_THAT(setup.delegate.states(),
              testing::ElementsAre(mojom::WebClientState::kResponsive,
                                   mojom::WebClientState::kUninitialized,
                                   mojom::WebClientState::kError));
  histogram_tester.ExpectBucketCount(
      "Glic.Host.WebClientLifecycleEvent",
      GlicWebClientLifecycleEvent::kDisconnectedAfterInitialization, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.Host.WebClientLifecycleEvent",
      GlicWebClientLifecycleEvent::kDisconnectedOnProcessGone, 0);
}

TEST_F(GlicGuestContentsManagerConsumerNavigationTest,
       DisconnectBeforeNavigationCancelsDeferredClientError) {
  base::HistogramTester histogram_tester;
  InitializedDisconnectSetup setup(profile(), web_contents());

  setup.DisconnectAndWaitForUninitialized();

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://gemini.google.com/app"));
  FlushTwoIoHops();

  EXPECT_THAT(setup.delegate.states(),
              testing::ElementsAre(mojom::WebClientState::kResponsive,
                                   mojom::WebClientState::kUninitialized));
  histogram_tester.ExpectBucketCount(
      "Glic.Host.WebClientLifecycleEvent",
      GlicWebClientLifecycleEvent::kDisconnectedOnNavigation, 1);
  histogram_tester.ExpectBucketCount(
      "Glic.Host.WebClientLifecycleEvent",
      GlicWebClientLifecycleEvent::kDisconnectedAfterInitialization, 0);
}

TEST_F(GlicGuestContentsManagerConsumerNavigationTest,
       DisconnectBeforeNewClientCancelsDeferredClientError) {
  base::HistogramTester histogram_tester;
  InitializedDisconnectSetup setup(profile(), web_contents());

  setup.DisconnectAndWaitForUninitialized();

  mojo::Remote<mojom::WebClientHandler> replacement_remote;
  setup.manager().BindWebClient(
      replacement_remote.BindNewPipeAndPassReceiver());
  replacement_remote->WebClientInitialized();
  replacement_remote.FlushForTesting();
  FlushTwoIoHops();

  EXPECT_TRUE(setup.host()->IsWebClientConnected());
  EXPECT_THAT(setup.delegate.states(),
              testing::ElementsAre(mojom::WebClientState::kResponsive,
                                   mojom::WebClientState::kUninitialized,
                                   mojom::WebClientState::kResponsive));
  histogram_tester.ExpectBucketCount(
      "Glic.Host.WebClientLifecycleEvent",
      GlicWebClientLifecycleEvent::kDisconnectedAfterInitialization, 1);
}

TEST_F(GlicGuestContentsManagerConsumerNavigationTest,
       DisconnectObserverHibernatingHostDoesNotCrash) {
  InitializedDisconnectSetup setup(profile(), web_contents());

  base::RunLoop hibernated_loop;
  setup.delegate.SetOnUninitializedState(base::BindLambdaForTesting([&]() {
    setup.host()->Hibernate();
    hibernated_loop.Quit();
  }));
  setup.handler_remote.reset();
  hibernated_loop.Run();
  FlushTwoIoHops();

  EXPECT_EQ(setup.host()->GetGuestContentsManagerForTesting(), nullptr);
  EXPECT_THAT(setup.delegate.states(),
              testing::ElementsAre(mojom::WebClientState::kResponsive,
                                   mojom::WebClientState::kUninitialized));
}

TEST_F(GlicGuestContentsManagerConsumerNavigationTest,
       SynthesizesConversationStatusUntilExplicitUpdate) {
  using Source = Host::InstanceDelegate::ConversationStatusSource;
  using Tag = mojom::ConversationStatus::Tag;
  using Event = FakeHostInstanceDelegate::ConversationStatusEvent;

  InitializedDisconnectSetup setup(profile(), web_contents());
  FakeHostInstanceDelegate& delegate = setup.test_host.instance_delegate();

  // Audio-mode user input must not synthesize kResponding.
  setup.handler_remote->OnUserInputSubmitted(mojom::WebClientMode::kAudio,
                                             mojom::PromptType::kUnspecified);
  setup.handler_remote.FlushForTesting();
  EXPECT_TRUE(delegate.conversation_status_events().empty());

  // Legacy metrics callbacks synthesize conversation status until the first
  // explicit UpdateConversationStatus() arrives.
  setup.handler_remote->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                             mojom::PromptType::kUnspecified);
  setup.handler_remote->OnResponseStopped(
      mojom::OnResponseStoppedDetails::New(mojom::ResponseStopCause::kUser));
  setup.handler_remote->OnResponseStarted();
  setup.handler_remote->OnResponseStopped(
      mojom::OnResponseStoppedDetails::New(mojom::ResponseStopCause::kOther));
  setup.handler_remote->OnActionSubmitted(/*is_retry=*/false);
  setup.handler_remote->OnResponseStopped(
      mojom::OnResponseStoppedDetails::New(mojom::ResponseStopCause::kUnknown));
  setup.handler_remote.FlushForTesting();

  EXPECT_THAT(
      delegate.conversation_status_events(),
      testing::ElementsAre(Event{Tag::kResponding, Source::kSynthesized},
                           Event{Tag::kIdle, Source::kSynthesized},
                           Event{Tag::kResponding, Source::kSynthesized},
                           Event{Tag::kError, Source::kSynthesized},
                           Event{Tag::kResponding, Source::kSynthesized},
                           Event{Tag::kResponseReady, Source::kSynthesized}));

  // First explicit status latches the handler and suppresses further synthesis.
  delegate.ClearConversationStatusEvents();
  setup.handler_remote->UpdateConversationStatus(
      mojom::ConversationStatus::NewResponding(std::monostate{}));
  setup.handler_remote->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                             mojom::PromptType::kUnspecified);
  setup.handler_remote->OnResponseStarted();
  setup.handler_remote->OnActionSubmitted(/*is_retry=*/false);
  setup.handler_remote->OnResponseStopped(
      mojom::OnResponseStoppedDetails::New(mojom::ResponseStopCause::kUnknown));
  setup.handler_remote.FlushForTesting();

  EXPECT_THAT(delegate.conversation_status_events(),
              testing::ElementsAre(Event{Tag::kResponding, Source::kExplicit}));
}

TEST_F(GlicGuestContentsManagerConsumerNavigationTest,
       GuestStatusTracksNavigationAndWebClientLifecycle) {
  TestGlicHost test_host(profile());
  GlicGuestContentsManager& manager =
      test_host.AwakenWithGuestContents(web_contents());

  std::vector<GuestStatus> observed;
  auto subscription =
      manager.guest_status().AddObserver(base::BindLambdaForTesting(
          [&](const GuestStatus& status) { observed.push_back(status); }));

  EXPECT_EQ(*manager.guest_status(), GuestStatus::Loading());

  // Regular guest navigation stays Loading until the web client connects.
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://gemini.google.com/"));
  EXPECT_EQ(*manager.guest_status(), GuestStatus::Loading());
  EXPECT_TRUE(observed.empty());

  // Binding the web client transitions atomically to Ready.
  mojo::Remote<mojom::WebClientHandler> handler_remote;
  manager.BindWebClient(handler_remote.BindNewPipeAndPassReceiver());
  handler_remote->WebClientInitialized();
  handler_remote.FlushForTesting();
  EXPECT_EQ(*manager.guest_status(), GuestStatus::Ready());

  // Client error transitions atomically to Failed without an intermediate
  // Loading state.
  manager.OnWebClientStateChangedForTesting(mojom::WebClientState::kError);
  EXPECT_EQ(
      *manager.guest_status(),
      GuestStatus::Failed(mojom::ErrorPanelType::kError,
                          {.reason = ClientLoadErrorReason::kClientError}));

  // Overlay "Show Error" and owner blocking transitions.
  manager.ShowGuestForError();
  EXPECT_EQ(*manager.guest_status(),
            GuestStatus::Direct(GuestState::kGuestError));
  manager.SetBlocked(true);
  EXPECT_EQ(*manager.guest_status(), GuestStatus::Loading());
  // Direct guest page outcomes do not overwrite `guest_status_` while blocked.
  manager.HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://accounts.google.com/"),
      .is_api_allowed = false,
      .page_type = mojom::GuestPageType::kLogin,
  });
  manager.HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://gemini.google.com/sorry/index"),
      .is_api_allowed = false,
      .page_type = mojom::GuestPageType::kGuestError,
  });
  manager.HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://gemini.google.com/"),
      .is_api_allowed = false,
      .page_type = mojom::GuestPageType::kSecurityInterstitial,
  });
  EXPECT_EQ(*manager.guest_status(), GuestStatus::Loading());
  manager.SetBlocked(false);

  // Non-client guest page outcomes update guest_status directly.
  manager.HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://accounts.google.com/"),
      .is_api_allowed = false,
      .page_type = mojom::GuestPageType::kLogin,
  });
  EXPECT_EQ(*manager.guest_status(), GuestStatus::Direct(GuestState::kLogin));

  manager.HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://gemini.google.com/sorry/index"),
      .is_api_allowed = false,
      .page_type = mojom::GuestPageType::kGuestError,
  });
  EXPECT_EQ(*manager.guest_status(),
            GuestStatus::Direct(GuestState::kGuestError));

  manager.HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://gemini.google.com/"),
      .is_api_allowed = false,
      .page_type = mojom::GuestPageType::kSecurityInterstitial,
  });
  EXPECT_EQ(*manager.guest_status(),
            GuestStatus::Direct(GuestState::kSecurityInterstitial));

  // Non-transient guest errors ignore subsequent transient errors and progress
  // transitions until explicitly cleared.
  manager.HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://gemini.google.com/"),
      .is_api_allowed = false,
      .page_type = mojom::GuestPageType::kDisabledByAdmin,
  });
  const GuestStatus admin_error =
      GuestStatus::Failed(mojom::ErrorPanelType::kDisabledByAdminWithLink,
                          {.reason = ClientLoadErrorReason::kDisabledByAdmin});
  EXPECT_EQ(*manager.guest_status(), admin_error);
  manager.OnWebClientStateChangedForTesting(mojom::WebClientState::kError);
  manager.OnWebClientStateChangedForTesting(mojom::WebClientState::kResponsive);
  manager.HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://accounts.google.com/"),
      .is_api_allowed = false,
      .page_type = mojom::GuestPageType::kLogin,
  });
  manager.HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://gemini.google.com/"),
      .is_api_allowed = true,
      .page_type = mojom::GuestPageType::kRegular,
  });
  EXPECT_EQ(*manager.guest_status(), admin_error);

  manager.ClearGuestError();
  EXPECT_EQ(*manager.guest_status(), GuestStatus::Loading());

  EXPECT_THAT(
      observed,
      testing::ElementsAre(
          GuestStatus::Ready(),
          GuestStatus::Failed(mojom::ErrorPanelType::kError,
                              {.reason = ClientLoadErrorReason::kClientError}),
          GuestStatus::Direct(GuestState::kGuestError), GuestStatus::Loading(),
          GuestStatus::Direct(GuestState::kLogin),
          GuestStatus::Direct(GuestState::kGuestError),
          GuestStatus::Direct(GuestState::kSecurityInterstitial), admin_error,
          GuestStatus::Loading()));
}

TEST_F(GlicGuestContentsManagerConsumerNavigationTest,
       SsrOnloadToGuestErrorIsAtomicAndLateOnloadIgnoredOnError) {
  base::test::ScopedFeatureList ssr_loader;
  ssr_loader.InitAndEnableFeatureWithParameters(
      features::kGlicSsr,
      {{features::kGlicShowLoaderUntilMainPageOnload.name, "true"}});
  profile()->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre, static_cast<int>(prefs::FreStatus::kCompleted));

  GlicGuestContentsManager manager;
  manager.AttachGuestContentsForTesting(web_contents());

  std::vector<GuestStatus> observed;
  auto subscription =
      manager.guest_status().AddObserver(base::BindLambdaForTesting(
          [&](const GuestStatus& status) { observed.push_back(status); }));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      web_contents(), GURL("https://gemini.google.com/app"));
  const GuestStatus loaded_status{GuestState::kLoading, std::nullopt,
                                  /*main_page_loaded=*/true};
  EXPECT_EQ(*manager.guest_status(), loaded_status);
  EXPECT_THAT(observed, testing::ElementsAre(loaded_status));

  // Transitioning from SSR post-onload to an error clears `main_page_loaded`
  // and latches the error in a single atomic notification.
  observed.clear();
  const GuestStatus timeout_error = GuestStatus::Failed(
      mojom::ErrorPanelType::kError,
      {.reason = ClientLoadErrorReason::kClientLoadTimeoutAfterOnload});
  manager.SetGuestError(
      mojom::ErrorPanelType::kError,
      {.reason = ClientLoadErrorReason::kClientLoadTimeoutAfterOnload});
  EXPECT_EQ(*manager.guest_status(), timeout_error);
  EXPECT_THAT(observed, testing::ElementsAre(timeout_error));

  // If an error occurs before onload completes, a late onload must not mutate
  // the failed `GuestStatus` or re-notify observers.
  auto regular_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("https://gemini.google.com/app"), web_contents());
  regular_nav->SetKeepLoading(true);
  regular_nav->Start();
  regular_nav->Commit();
  manager.SetGuestError(
      mojom::ErrorPanelType::kError,
      {.reason = ClientLoadErrorReason::kClientLoadTimeoutBeforeOnload});
  observed.clear();
  regular_nav->StopLoading();
  EXPECT_FALSE(manager.guest_status()->main_page_loaded);
  EXPECT_TRUE(observed.empty());
}

#if !BUILDFLAG(IS_ANDROID)
namespace {

class ColorProviderChangeCounter : public content::WebContentsObserver {
 public:
  explicit ColorProviderChangeCounter(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents) {}

  void OnColorProviderChanged() override { ++change_count_; }

  int change_count() const { return change_count_; }

 private:
  int change_count_ = 0;
};

class StubOverlayDelegate : public GlicOverlayContentsManager::Delegate {
 public:
  void OnOverlayResized(const gfx::Size& size) override {}
  void OnOverlayUserInteraction() override {}
  void OnOverlayRetryClicked() override {}
  void OnOverlaySignInClicked() override {}
  void OnOverlayClosePanelClicked() override {}
  void OnOverlayShowErrorClicked() override {}
  void OnOverlayProviderSwitchNoticeContinueClicked() override {}
  void OnOverlayAssistantChoiceAcceptClicked() override {}
  void OnOverlayAssistantChoiceDeclineClicked() override {}
};

}  // namespace

class GlicProfileColorProviderSourceTest
    : public ChromeRenderViewHostTestHarness {
 protected:
  ThemeService* theme_service() {
    return ThemeServiceFactory::GetForProfile(profile());
  }

  ui::MockOsSettingsProvider os_settings_;
};

TEST_F(GlicProfileColorProviderSourceTest,
       ResolvesColorModeAndNotifiesObservers) {
  os_settings_.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kLight);
  theme_service()->UseDefaultTheme();
  theme_service()->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kSystem);
  // Flush any deferred NativeTheme UpdateNotificationDelayScoper posted during
  // first-time LinuxUi initialization so subsequent OS changes notify inline.
  base::RunLoop().RunUntilIdle();

  SetProfileColorProviderSource(profile(), web_contents());
  ColorProviderChangeCounter counter(web_contents());
  EXPECT_EQ(web_contents()->GetColorMode(),
            ui::ColorProviderKey::ColorMode::kLight);

  // In system mode, OS theme changes update color mode and notify observers.
  os_settings_.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kDark);
  EXPECT_EQ(web_contents()->GetColorMode(),
            ui::ColorProviderKey::ColorMode::kDark);
  EXPECT_GT(counter.change_count(), 0);

  // Explicit light profile theme overrides dark OS theme.
  const int changes_before_light = counter.change_count();
  theme_service()->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);
  EXPECT_EQ(web_contents()->GetColorMode(),
            ui::ColorProviderKey::ColorMode::kLight);
  EXPECT_GT(counter.change_count(), changes_before_light);

  // Explicit dark profile theme overrides light OS theme.
  os_settings_.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kLight);
  const int changes_before_dark = counter.change_count();
  theme_service()->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kDark);
  EXPECT_EQ(web_contents()->GetColorMode(),
            ui::ColorProviderKey::ColorMode::kDark);
  EXPECT_GT(counter.change_count(), changes_before_dark);
}

TEST_F(GlicProfileColorProviderSourceTest,
       DetachedGuestAndOverlayUseProfileColorMode) {
  os_settings_.SetPreferredColorScheme(
      ui::NativeTheme::PreferredColorScheme::kDark);
  theme_service()->SetBrowserColorScheme(
      ThemeService::BrowserColorScheme::kLight);

  FakeWebContentsManager owner;
  GlicGuestContentsManager guest_manager(profile(), /*initially_hidden=*/true,
                                         owner);
  ASSERT_TRUE(guest_manager.web_client_contents());
  EXPECT_EQ(guest_manager.web_client_contents()->GetColorMode(),
            ui::ColorProviderKey::ColorMode::kLight);

  ObservableValue<std::optional<GuestError>> blocking_error(std::nullopt);
  ObservableValue<GuestStatus> guest_status(GuestStatus::Loading());
  StubOverlayDelegate overlay_delegate;
  GlicOverlayContentsManager overlay_manager(
      profile(), &overlay_delegate, blocking_error.view(), guest_status.view());
  content::WebContents* overlay = overlay_manager.EnsureWebContents();
  ASSERT_TRUE(overlay);
  EXPECT_EQ(overlay->GetColorMode(), ui::ColorProviderKey::ColorMode::kLight);
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace glic
