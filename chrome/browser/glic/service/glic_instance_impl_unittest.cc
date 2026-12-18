// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_instance_impl.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/notreached.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "chrome/browser/actor/actor_keyed_service_factory.h"
#include "chrome/browser/actor/actor_keyed_service_fake.h"
#include "chrome/browser/glic/actor/glic_actor_task_manager.h"
#include "chrome/browser/glic/common/glic_instance_observer.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_profile_manager.h"
#include "chrome/browser/glic/host/glic.mojom-test-utils.h"
#include "chrome/browser/glic/host/glic.mojom.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/service/glic_instance_coordinator_impl.h"
#include "chrome/browser/glic/service/glic_instance_helper.h"
#include "chrome/browser/glic/service/glic_native_fre_controller.h"
#include "chrome/browser/glic/service/glic_ui_types.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/glic/suggestions/contextual_cueing_service_factory.h"
#include "chrome/browser/glic/test_support/fake_web_contents_manager.h"
#include "chrome/browser/glic/test_support/glic_api_test_passkeys.h"
#include "chrome/browser/glic/test_support/mock_glic_keyed_service.h"
#include "chrome/browser/glic/test_support/structured_metrics_test_util.h"
#include "chrome/browser/signin/identity_manager_factory.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/base/testing_profile_manager.h"
#include "components/metrics/structured/buildflags/buildflags.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_web_contents_factory.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace glic {
namespace {

TEST(GlicInstanceImplTest, IsTutorialMarketingUrl_PromotionPage) {
  auto spec = CreateGlicProviderSpec(GlicProvider::kGemini, {});

  EXPECT_TRUE(GlicInstanceImpl::IsTutorialMarketingUrl(
      GURL("https://www.google.com/chrome/ai-innovations/gemini-in-chrome/"
           "?source=zss#gemini"),
      *spec));
  EXPECT_TRUE(GlicInstanceImpl::IsTutorialMarketingUrl(
      GURL("https://www.google.com/chrome/ai-innovations/gemini-in-chrome"
           "?source=zss"),
      *spec));
  EXPECT_TRUE(GlicInstanceImpl::IsTutorialMarketingUrl(
      GURL("https://www.google.com/chrome/ai-innovations/gemini-in-chrome/"
           "?utm_medium=cta&source=zss#gemini"),
      *spec));

  // Missing or mismatched source query parameter.
  EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
      GURL("https://www.google.com/chrome/ai-innovations/gemini-in-chrome/"),
      *spec));
  EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
      GURL("https://www.google.com/chrome/ai-innovations/gemini-in-chrome/"
           "?source=other"),
      *spec));

  // Requires HTTPS scheme.
  EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
      GURL("http://www.google.com/chrome/ai-innovations/gemini-in-chrome/"
           "?source=zss"),
      *spec));

  // Requires exact www.google.com host and exact path.
  EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
      GURL("https://sites.google.com/view/foo/chrome/ai-innovations/"
           "gemini-in-chrome?source=zss"),
      *spec));
  EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
      GURL("https://www.google.com/intl/en/chrome/ai-innovations/"
           "gemini-in-chrome/?source=zss"),
      *spec));
  EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
      GURL("https://www.google.com/chrome/ai-innovations/gemini-in-chrome/"
           "extra/?source=zss"),
      *spec));

  // Invalid and non-HTTP(S) URLs.
  EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(GURL(), *spec));
  EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
      GURL("chrome://settings/?source=zss"), *spec));
}

TEST(GlicInstanceImplTest, IsTutorialMarketingUrl_ProviderSpecAllowlist) {
  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndEnableFeatureWithParameters(
        features::kGlicMarketingAutoOpen,
        {{features::kGlicMarketingAutoOpenAllowlistedUrlsParam,
          "https://example.com/tutorial/, http://127.0.0.1:8080/title1.html"}});
    auto spec = CreateGlicProviderSpec(GlicProvider::kGemini, {});

    EXPECT_TRUE(GlicInstanceImpl::IsTutorialMarketingUrl(
        GURL("https://example.com/tutorial?source=zss#section"), *spec));
    EXPECT_TRUE(GlicInstanceImpl::IsTutorialMarketingUrl(
        GURL("http://127.0.0.1:8080/title1.html/?utm_source=x&source=zss"),
        *spec));

    EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
        GURL("https://example.com/tutorial"), *spec));
    EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
        GURL("http://example.com/tutorial?source=zss"), *spec));
    EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
        GURL("http://127.0.0.1:9090/title1.html?source=zss"), *spec));
    EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
        GURL("https://example.com/other?source=zss"), *spec));
  }

  {
    base::test::ScopedFeatureList feature_list;
    feature_list.InitAndDisableFeature(features::kGlicMarketingAutoOpen);
    auto spec = CreateGlicProviderSpec(GlicProvider::kGemini, {});

    EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
        GURL("https://example.com/tutorial?source=zss"), *spec));
    EXPECT_TRUE(GlicInstanceImpl::IsTutorialMarketingUrl(
        GURL("https://www.google.com/chrome/ai-innovations/gemini-in-chrome/"
             "?source=zss#gemini"),
        *spec));
  }
}

TEST(GlicInstanceImplTest,
     IsTutorialMarketingUrl_DisabledWithoutGeminiAccountEligibility) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      features::kGlicMarketingAutoOpen,
      {{features::kGlicMarketingAutoOpenAllowlistedUrlsParam,
        "https://example.com/tutorial"}});
  auto geic_spec = CreateGlicProviderSpec(GlicProvider::kGeminiEnterprise, {});

  EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
      GURL("https://www.google.com/chrome/ai-innovations/gemini-in-chrome/"
           "?source=zss#gemini"),
      *geic_spec));
  EXPECT_FALSE(GlicInstanceImpl::IsTutorialMarketingUrl(
      GURL("https://example.com/tutorial?source=zss"), *geic_spec));
}

class TestGlicInstanceCoordinatorImpl : public GlicInstanceCoordinatorImpl {
 public:
  TestGlicInstanceCoordinatorImpl(Profile* profile,
                                  GlicKeyedService* service,
                                  content::TestWebContentsFactory* factory)
      : GlicInstanceCoordinatorImpl(profile,
                                    /*identity_manager=*/nullptr,
                                    service,
                                    &service->enabling(),
                                    /*contextual_cueing_service=*/nullptr),
        factory_(factory) {
    SetWarmingEnabledForTesting(false);
  }

  // GlicInstanceCoordinatorImpl:
  std::unique_ptr<GlicWebContentsManager> CreateWebContentsManager() override {
    return std::make_unique<FakeWebContentsManager>(
        factory_->CreateWebContents(GetProfile()));
  }

 private:
  raw_ptr<content::TestWebContentsFactory> factory_;
};

class GlicInstanceImplTestBase : public testing::Test {
 protected:
  struct ScopedFeatureInit {
    ScopedFeatureInit() = default;
    ScopedFeatureInit(
        const std::vector<base::test::FeatureRef>& enabled_features,
        const std::vector<base::test::FeatureRef>& disabled_features) {
      if (!enabled_features.empty() || !disabled_features.empty()) {
        feature_list.InitWithFeatures(enabled_features, disabled_features);
      }
    }
    explicit ScopedFeatureInit(
        const std::vector<base::test::FeatureRefAndParams>& enabled_features) {
      if (!enabled_features.empty()) {
        feature_list.InitWithFeaturesAndParameters(enabled_features, {});
      }
    }

    base::test::ScopedFeatureList feature_list;
  };

  GlicInstanceImplTestBase() = default;
  GlicInstanceImplTestBase(
      const std::vector<base::test::FeatureRef>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features)
      : feature_init_(enabled_features, disabled_features) {}
  explicit GlicInstanceImplTestBase(
      const std::vector<base::test::FeatureRefAndParams>& enabled_features)
      : feature_init_(enabled_features) {}

  struct TestTab {
    TestTab(TestingProfile* profile, content::TestWebContentsFactory* factory)
        : contents(factory->CreateWebContents(profile)),
          helper(std::in_place, &tab) {
      ON_CALL(tab, GetContents()).WillByDefault(testing::Return(contents));
      ON_CALL(tab, GetProfile()).WillByDefault(testing::Return(profile));
    }

    tabs::MockTabInterface tab;
    raw_ptr<content::WebContents> contents = nullptr;
    std::optional<GlicInstanceHelper> helper;
  };

  void SetUp() override {
    ASSERT_TRUE(profile_manager_.SetUp());
    TestingProfile::TestingFactories testing_factories;
    testing_factories.emplace_back(
        actor::ActorKeyedServiceFactory::GetInstance(),
        base::BindRepeating([](content::BrowserContext* context)
                                -> std::unique_ptr<KeyedService> {
          return std::make_unique<actor::ActorKeyedServiceFake>(
              Profile::FromBrowserContext(context));
        }));
    testing_factories.emplace_back(
        GlicKeyedServiceFactory::GetInstance(),
        base::BindRepeating(&GlicInstanceImplTestBase::CreateGlicKeyedService,
                            base::Unretained(this)));
    profile_ = profile_manager_.CreateTestingProfile(
        "test", std::move(testing_factories));
    web_contents_factory_ = std::make_unique<content::TestWebContentsFactory>();
    GlicKeyedService* service =
        GlicKeyedServiceFactory::GetGlicKeyedService(profile_, /*create=*/true);
    ASSERT_TRUE(service);
    coordinator_ = std::make_unique<TestGlicInstanceCoordinatorImpl>(
        profile_, service, web_contents_factory_.get());
  }

  std::unique_ptr<KeyedService> CreateGlicKeyedService(
      content::BrowserContext* context) {
    Profile* profile = Profile::FromBrowserContext(context);
    return std::make_unique<testing::NiceMock<MockGlicKeyedService>>(
        profile, IdentityManagerFactory::GetForProfile(profile),
        TestingBrowserProcess::GetGlobal()->profile_manager(),
        &glic_profile_manager_,
        ContextualCueingServiceFactory::GetForProfile(profile),
        actor::ActorKeyedServiceFactory::GetActorKeyedService(profile));
  }

  void TearDown() override {
    if (coordinator_) {
      coordinator_->Shutdown();
      coordinator_.reset();
    }
    web_contents_factory_.reset();
    profile_ = nullptr;
    profile_manager_.DeleteAllTestingProfiles();
  }

  // Must be initialized before `task_environment_` to avoid mutating the global
  // `FeatureList` while ThreadPool workers are running.
  ScopedFeatureInit feature_init_;
  content::BrowserTaskEnvironment task_environment_{
      base::test::TaskEnvironment::TimeSource::MOCK_TIME};
  GlicEnabling::ScopedBypassEnablementChecksForTesting bypass_enablement_;
  GlicProfileManager glic_profile_manager_;
  TestingProfileManager profile_manager_{TestingBrowserProcess::GetGlobal()};
  raw_ptr<TestingProfile> profile_ = nullptr;
  std::unique_ptr<content::TestWebContentsFactory> web_contents_factory_;
  std::unique_ptr<TestGlicInstanceCoordinatorImpl> coordinator_;
};

class GlicInvocationHandleTest : public GlicInstanceImplTestBase {
 protected:
  GlicInvocationHandleTest() = default;
  explicit GlicInvocationHandleTest(
      const std::vector<base::test::FeatureRef>& enabled_features)
      : GlicInstanceImplTestBase(enabled_features, /*disabled_features=*/{}) {}

  using ConversationTarget = std::
      variant<DefaultConversation, NewConversation, ConversationId, InstanceId>;

  void SetUp() override {
    GlicInstanceImplTestBase::SetUp();
    primary_tab_ =
        std::make_unique<TestTab>(profile_, web_contents_factory_.get());
    secondary_tab_ =
        std::make_unique<TestTab>(profile_, web_contents_factory_.get());
  }

  void TearDown() override {
    secondary_tab_.reset();
    primary_tab_.reset();
    GlicInstanceImplTestBase::TearDown();
  }

  GlicInvocationHandle StartHiddenClientInvoke(
      tabs::TabInterface& tab,
      ConversationTarget conversation,
      bool supersede_if_in_progress,
      base::OnceCallback<void(GlicInvokeError)> on_error) {
    GlicInvokeOptions options(mojom::InvocationSource::kActorTaskIcon);
    options.target = Target(tab, std::move(conversation));
    options.target.actuation_target = mojom::ActuationTarget::kTargetSurface;
    options.prompts = {"test prompt"};
    options.supersede_if_in_progress = supersede_if_in_progress;
    options.on_error = std::move(on_error);

    GlicInvokeWithAutoSubmitOptions auto_submit_options;
    auto_submit_options.show_panel = false;

    return coordinator_->InvokeWithAutoSubmit(GlicApiTestPasskeys::GetPassKey(),
                                              std::move(options),
                                              std::move(auto_submit_options));
  }

  GlicInstanceImpl* CreateHiddenInstanceForAwaitingResponseTest() {
    base::test::TestFuture<GlicInvokeError> error_future;
    GlicInvocationHandle handle = StartHiddenClientInvoke(
        primary_tab_->tab, NewConversation{},
        /*supersede_if_in_progress=*/false, error_future.GetCallback());
    EXPECT_TRUE(handle);
    auto* instance = static_cast<GlicInstanceImpl*>(handle.instance().get());
    EXPECT_TRUE(instance);
    handle.Cancel();
    EXPECT_EQ(error_future.Get(), GlicInvokeError::kCancelled);
    EXPECT_FALSE(instance->IsInvoking());
    return instance;
  }

  std::unique_ptr<TestTab> primary_tab_;
  std::unique_ptr<TestTab> secondary_tab_;
};

TEST_F(GlicInvocationHandleTest, CancelCancelsActiveInvocationAndRepeatIsNoOp) {
  base::test::TestFuture<GlicInvokeError> error_future;

  GlicInvocationHandle handle = StartHiddenClientInvoke(
      primary_tab_->tab, NewConversation{},
      /*supersede_if_in_progress=*/false, error_future.GetCallback());
  ASSERT_TRUE(handle);
  ASSERT_TRUE(handle.instance());
  EXPECT_TRUE(handle.instance()->IsInvoking());

  GlicInvocationHandle copied_handle = handle;
  handle.Cancel();
  EXPECT_FALSE(handle.instance()->IsInvoking());
  EXPECT_EQ(error_future.Get(), GlicInvokeError::kCancelled);

  // Repeating `Cancel()` on the same handle or a copy after cancellation is a
  // safe no-op.
  handle.Cancel();
  copied_handle.Cancel();
  EXPECT_FALSE(handle.instance()->IsInvoking());
}

TEST_F(GlicInvocationHandleTest,
       CancellingOrDestroyingHandleDoesNotAffectOtherInvocations) {
  base::test::TestFuture<GlicInvokeError> first_error;
  base::test::TestFuture<GlicInvokeError> second_error;

  GlicInvocationHandle first_handle = StartHiddenClientInvoke(
      primary_tab_->tab, NewConversation{},
      /*supersede_if_in_progress=*/false, first_error.GetCallback());
  ASSERT_TRUE(first_handle);
  EXPECT_TRUE(first_handle.instance()->IsInvoking());

  base::WeakPtr<GlicInstance> second_instance;
  {
    GlicInvocationHandle second_handle = StartHiddenClientInvoke(
        secondary_tab_->tab, NewConversation{},
        /*supersede_if_in_progress=*/false, second_error.GetCallback());
    ASSERT_TRUE(second_handle);
    second_instance = second_handle.instance();
    EXPECT_TRUE(second_instance->IsInvoking());
    // Leaving scope destroys `second_handle` without cancelling its invocation.
  }

  GlicInvocationHandle empty_handle;
  GlicInvocationHandle null_handle = nullptr;
  GlicInvocationHandle mock_style_handle = second_instance;
  EXPECT_FALSE(empty_handle);
  EXPECT_FALSE(null_handle);
  EXPECT_TRUE(mock_style_handle);
  empty_handle.Cancel();
  null_handle.Cancel();
  mock_style_handle.Cancel();
  first_handle.Cancel();

  EXPECT_EQ(first_error.Get(), GlicInvokeError::kCancelled);
  ASSERT_TRUE(second_instance);
  EXPECT_TRUE(second_instance->IsInvoking());
  EXPECT_FALSE(second_error.IsReady());

  second_instance->CancelInvoke();
  EXPECT_FALSE(second_instance->IsInvoking());
  EXPECT_EQ(second_error.Get(), GlicInvokeError::kCancelled);
}

TEST_F(GlicInvocationHandleTest,
       SupersededHandleDoesNotCancelReplacementInvocation) {
  base::test::TestFuture<GlicInvokeError> first_error;
  base::test::TestFuture<GlicInvokeError> second_error;

  GlicInvocationHandle first_handle = StartHiddenClientInvoke(
      primary_tab_->tab, ConversationId{"conv-1"},
      /*supersede_if_in_progress=*/false, first_error.GetCallback());
  ASSERT_TRUE(first_handle);
  EXPECT_TRUE(first_handle.instance()->IsInvoking());

  GlicInvocationHandle second_handle = StartHiddenClientInvoke(
      primary_tab_->tab, ConversationId{"conv-1"},
      /*supersede_if_in_progress=*/true, second_error.GetCallback());
  ASSERT_TRUE(second_handle);
  EXPECT_EQ(first_handle.instance().get(), second_handle.instance().get());
  EXPECT_TRUE(second_handle.instance()->IsInvoking());
  EXPECT_EQ(first_error.Get(), GlicInvokeError::kSuperseded);
  EXPECT_FALSE(second_error.IsReady());

  // Late teardown from the superseded caller must not cancel the replacement.
  first_handle.Cancel();
  EXPECT_TRUE(second_handle.instance()->IsInvoking());
  EXPECT_FALSE(second_error.IsReady());

  // Cancelling with the replacement's own handle succeeds.
  second_handle.Cancel();
  EXPECT_FALSE(second_handle.instance()->IsInvoking());
  EXPECT_EQ(second_error.Get(), GlicInvokeError::kCancelled);
}

TEST_F(GlicInvocationHandleTest, RejectedInvocationReturnsEmptyHandle) {
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvocationHandle handle = StartHiddenClientInvoke(
      primary_tab_->tab, ConversationId{""},
      /*supersede_if_in_progress=*/false, error_future.GetCallback());
  EXPECT_FALSE(handle);
  EXPECT_FALSE(handle.instance());

  handle.Cancel();
  EXPECT_EQ(error_future.Get(), GlicInvokeError::kInvalidConversationId);
}

#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
// A started invocation records the state of a client that was created but
// never finished initializing, behind a guest login page.
TEST_F(GlicInvocationHandleTest, InvokeTerminatedCapturesHostState) {
  ScopedStructuredEventCapture capture;
  base::test::TestFuture<GlicInvokeError> error_future;
  GlicInvocationHandle handle = StartHiddenClientInvoke(
      primary_tab_->tab, NewConversation{},
      /*supersede_if_in_progress=*/false, error_future.GetCallback());
  ASSERT_TRUE(handle);
  auto* instance = static_cast<GlicInstanceImpl*>(handle.instance().get());
  ASSERT_TRUE(instance);
  Host& host = instance->host();
  static_cast<FakeWebContentsManager*>(host.contents_manager())
      ->set_guest_state(GuestState::kLogin);

  mojo::Remote<mojom::WebClientHandler> handler_remote;
  host.GetGuestContentsManagerForTesting()->BindWebClient(
      handler_remote.BindNewPipeAndPassReceiver());
  mojo::PendingReceiver<mojom::WebClient> client_receiver;
  base::test::TestFuture<mojom::WebClientInitialStatePtr> created_future;
  handler_remote->WebClientCreated(
      client_receiver.InitWithNewPipeAndPassRemote(),
      created_future.GetCallback());
  ASSERT_TRUE(created_future.Wait());

  // The client is created but has not completed the initialize() handshake.
  EXPECT_EQ(host.web_client_state(), mojom::WebClientState::kWarmed);
  EXPECT_FALSE(host.IsWebClientConnected());

  handle.Cancel();
  EXPECT_EQ(error_future.Get(), GlicInvokeError::kCancelled);

  auto terminated = capture.GetEvents("InvokeTerminated");
  ASSERT_EQ(terminated.size(), 1u);
  EXPECT_EQ(GetIntMetric(*terminated[0], "ClientLoadState"), 0);  // LOADING
  EXPECT_EQ(GetIntMetric(*terminated[0], "WebClientState"), 1);   // WARMED
  EXPECT_EQ(GetIntMetric(*terminated[0], "GuestState"), 2);       // LOGIN
  EXPECT_EQ(GetIntMetric(*terminated[0], "PanelVisible"), 0);
}
#endif  // BUILDFLAG(STRUCTURED_METRICS_ENABLED)

class RecordingConversationStatusObserver : public GlicInstanceObserver {
 public:
  // GlicInstanceObserver:
  void OnInstanceConversationStatusChanged(
      const GlicInstance& instance,
      const mojom::ConversationStatus& status) override {
    observed_statuses_.push_back(status.which());
  }

  const std::vector<mojom::ConversationStatus::Tag>& observed_statuses() const {
    return observed_statuses_;
  }

 private:
  std::vector<mojom::ConversationStatus::Tag> observed_statuses_;
};

TEST_F(GlicInvocationHandleTest,
       AwaitingResponseTracksConversationStatusAndHibernationGuard) {
  GlicInstanceImpl* instance = CreateHiddenInstanceForAwaitingResponseTest();
  ASSERT_TRUE(instance);

  RecordingConversationStatusObserver observer;
  instance->AddObserver(&observer);

  EXPECT_FALSE(*instance->awaiting_response());
  EXPECT_TRUE(instance->IsEligibleForHibernation());

  // Register a conversation ID (as PreventDeletionOnClose() does) so direct
  // OnUserInputSubmitted() does not block hibernation via the missing
  // conversation ID guard, and verify it does not enter awaiting-response.
  auto conv_info = mojom::ConversationInfo::New();
  conv_info->conversation_id = "conv-awaiting-response";
  instance->RegisterConversation(std::move(conv_info), base::DoNothing());
  instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                 mojom::PromptType::kUnspecified);
  EXPECT_FALSE(*instance->awaiting_response());
  EXPECT_TRUE(instance->IsEligibleForHibernation());

  // Synthesized kResponding activates the keep-awake hold and blocks
  // hibernation without firing GlicInstanceObserver notifications.
  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponding(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kSynthesized);
  EXPECT_TRUE(*instance->awaiting_response());
  EXPECT_FALSE(instance->IsEligibleForHibernation());
  EXPECT_TRUE(observer.observed_statuses().empty());

  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponseReady(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kSynthesized);
  EXPECT_FALSE(*instance->awaiting_response());
  EXPECT_TRUE(instance->IsEligibleForHibernation());
  EXPECT_TRUE(observer.observed_statuses().empty());

  // Explicit updates drive both the hold and GlicInstanceObserver.
  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponding(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kExplicit);
  EXPECT_TRUE(*instance->awaiting_response());
  EXPECT_FALSE(instance->IsEligibleForHibernation());

  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewNeedsAttention(
          mojom::ConversationNeedsAttention::New()),
      Host::InstanceDelegate::ConversationStatusSource::kExplicit);
  EXPECT_FALSE(*instance->awaiting_response());
  EXPECT_TRUE(instance->IsEligibleForHibernation());
  EXPECT_EQ(observer.observed_statuses(),
            (std::vector<mojom::ConversationStatus::Tag>{
                mojom::ConversationStatus::Tag::kResponding,
                mojom::ConversationStatus::Tag::kNeedsAttention}));

  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponding(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kExplicit);
  EXPECT_TRUE(*instance->awaiting_response());

  instance->OnWebClientCleared();
  EXPECT_FALSE(*instance->awaiting_response());
  EXPECT_TRUE(instance->IsEligibleForHibernation());
  instance->RemoveObserver(&observer);
}

TEST_F(GlicInvocationHandleTest, AwaitingResponseClearsAfterSafetyTimeout) {
  GlicInstanceImpl* instance = CreateHiddenInstanceForAwaitingResponseTest();
  ASSERT_TRUE(instance);

  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponding(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kExplicit);
  EXPECT_TRUE(*instance->awaiting_response());
  EXPECT_FALSE(instance->IsEligibleForHibernation());

  task_environment_.FastForwardBy(base::Seconds(119));
  EXPECT_TRUE(*instance->awaiting_response());

  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_FALSE(*instance->awaiting_response());
  EXPECT_TRUE(instance->IsEligibleForHibernation());
}

class GlicInvocationHandleActuationTest : public GlicInvocationHandleTest {
 protected:
  GlicInvocationHandleActuationTest()
      : GlicInvocationHandleTest({features::kGlicActor,
                                  features::kGlicActorPolicyControlExemption}) {
  }
};

TEST_F(GlicInvocationHandleActuationTest,
       AwaitingResponseTimeoutPausedDuringActuation) {
  GlicInstanceImpl* instance = CreateHiddenInstanceForAwaitingResponseTest();
  ASSERT_TRUE(instance);
  ASSERT_TRUE(instance->GetActorTaskManager());

  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponding(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kSynthesized);

  mojo::Remote<mojom::ActorHandler> actor_handler;
  mojo::PendingReceiver<mojom::ActorClient> actor_client_receiver;
  instance->GetActorTaskManager()->Bind(
      actor_handler.BindNewPipeAndPassReceiver(),
      actor_client_receiver.InitWithNewPipeAndPassRemote());
  base::ScopedClosureRunner unbind_session(
      base::BindOnce(&GlicActorTaskManager::UnbindSession,
                     base::Unretained(instance->GetActorTaskManager())));

  base::test::TestFuture<base::expected<int32_t, mojom::CreateTaskErrorReason>>
      create_future;
  actor_handler->CreateTask(/*task_options=*/nullptr,
                            create_future.GetCallback());
  ASSERT_TRUE(create_future.Get().has_value());
  ASSERT_TRUE(instance->IsActuating());

  // Safety timeout must remain paused while actuating, even past 2 minutes and
  // across another kResponding update.
  task_environment_.FastForwardBy(base::Minutes(3));
  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponding(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kSynthesized);
  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_TRUE(*instance->awaiting_response());

  // Stopping actuation restarts the 2-minute safety timeout.
  actor_handler->StopActorTask(create_future.Get().value(),
                               mojom::ActorTaskStopReason::kTaskComplete);
  actor_handler.FlushForTesting();
  ASSERT_FALSE(instance->IsActuating());
  EXPECT_TRUE(*instance->awaiting_response());
  EXPECT_FALSE(instance->IsEligibleForHibernation());

  task_environment_.FastForwardBy(base::Seconds(119));
  EXPECT_TRUE(*instance->awaiting_response());

  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_FALSE(*instance->awaiting_response());
  EXPECT_TRUE(instance->IsEligibleForHibernation());
}

class GlicInstanceHibernationEligibilityTest : public GlicInstanceImplTestBase {
 protected:
  GlicInstanceHibernationEligibilityTest() = default;
  explicit GlicInstanceHibernationEligibilityTest(
      const std::vector<base::test::FeatureRef>& disabled_features)
      : GlicInstanceImplTestBase(/*enabled_features=*/{}, disabled_features) {}
  explicit GlicInstanceHibernationEligibilityTest(
      const std::vector<base::test::FeatureRefAndParams>& enabled_features)
      : GlicInstanceImplTestBase(enabled_features) {}

  std::unique_ptr<GlicInstanceImpl> CreateAwakeHiddenInstance() {
    auto instance = std::make_unique<GlicInstanceImpl>(
        profile_, InstanceId("test-instance"), coordinator_->GetWeakPtr(),
        /*contextual_cueing_service=*/nullptr);
    instance->host().Awaken();
    return instance;
  }

  static void RegisterConversation(GlicInstanceImpl& instance,
                                   const std::string& conversation_id) {
    auto info = mojom::ConversationInfo::New();
    info->conversation_id = conversation_id;
    instance.RegisterConversation(std::move(info), base::DoNothing());
  }
};

class GlicInstanceHibernationEligibilityKillswitchDisabledTest
    : public GlicInstanceHibernationEligibilityTest {
 protected:
  GlicInstanceHibernationEligibilityKillswitchDisabledTest()
      : GlicInstanceHibernationEligibilityTest(
            /*disabled_features=*/{
                kGlicPreventHibernationBeforeConversationId}) {}
};

TEST_F(GlicInstanceHibernationEligibilityTest,
       InputSubmittedWithoutConversationIdPreventsHibernationUntilRegistered) {
  auto instance = CreateAwakeHiddenInstance();
  EXPECT_TRUE(instance->IsEligibleForHibernation());

  instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                 mojom::PromptType::kUnspecified);
  EXPECT_FALSE(instance->IsEligibleForHibernation());
  EXPECT_FALSE(
      instance->HibernateIfEligible(GlicHibernationReason::kDisconnectedClient));
  EXPECT_FALSE(instance->IsHibernated());

  // Registering an empty conversation ID must not clear protection.
  RegisterConversation(*instance, "");
  EXPECT_FALSE(instance->IsEligibleForHibernation());

  // Once a conversation ID is registered, the instance is hibernatable again.
  RegisterConversation(*instance, "conv-1");
  EXPECT_TRUE(instance->IsEligibleForHibernation());
  EXPECT_TRUE(
      instance->HibernateIfEligible(GlicHibernationReason::kDisconnectedClient));
  EXPECT_TRUE(instance->IsHibernated());
}

TEST_F(GlicInstanceHibernationEligibilityTest,
       InputSubmittedWithExistingConversationIdRemainsHibernatable) {
  auto instance = CreateAwakeHiddenInstance();
  RegisterConversation(*instance, "conv-1");

  instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                 mojom::PromptType::kUnspecified);
  EXPECT_TRUE(instance->IsEligibleForHibernation());
  EXPECT_TRUE(
      instance->HibernateIfEligible(GlicHibernationReason::kDisconnectedClient));
  EXPECT_TRUE(instance->IsHibernated());
}

TEST_F(GlicInstanceHibernationEligibilityTest,
       WebClientClearedResetsPendingInputHibernationProtection) {
  auto instance = CreateAwakeHiddenInstance();
  instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                 mojom::PromptType::kUnspecified);
  ASSERT_FALSE(instance->IsEligibleForHibernation());

  instance->OnWebClientCleared();
  EXPECT_TRUE(instance->IsEligibleForHibernation());
}

TEST_F(GlicInstanceHibernationEligibilityTest,
       WebClientDisconnectedResetsPendingInputHibernationProtection) {
  auto instance = CreateAwakeHiddenInstance();
  instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                 mojom::PromptType::kUnspecified);
  ASSERT_FALSE(instance->IsEligibleForHibernation());

  instance->WebClientDisconnected();
  EXPECT_TRUE(instance->IsEligibleForHibernation());
}

TEST_F(GlicInstanceHibernationEligibilityTest,
       HostReloadResetsPendingInputHibernationProtection) {
  auto instance = CreateAwakeHiddenInstance();
  instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                 mojom::PromptType::kUnspecified);
  ASSERT_FALSE(instance->IsEligibleForHibernation());

  instance->host().Reload();
  EXPECT_TRUE(instance->IsEligibleForHibernation());
}

TEST_F(GlicInstanceHibernationEligibilityTest,
       ForcedHibernateResetsPendingInputHibernationProtection) {
  auto instance = CreateAwakeHiddenInstance();
  instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                 mojom::PromptType::kUnspecified);
  ASSERT_FALSE(instance->IsEligibleForHibernation());

  instance->Hibernate(GlicHibernationReason::kAwakeLimit);
  instance->host().Awaken();
  EXPECT_TRUE(instance->IsEligibleForHibernation());
}

TEST_F(GlicInstanceHibernationEligibilityTest,
       SwitchToBlankConversationResetsPendingInputHibernationProtection) {
  auto instance = CreateAwakeHiddenInstance();
  instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                 mojom::PromptType::kUnspecified);
  ASSERT_FALSE(instance->IsEligibleForHibernation());

  instance->MaybeInitializeHiddenClient(
      mojom::InvocationSource::kConversationSwitch,
      mojom::FreOverride::kUnspecified, /*turn_id=*/std::nullopt);
  EXPECT_TRUE(instance->IsEligibleForHibernation());
}

TEST_F(GlicInstanceHibernationEligibilityKillswitchDisabledTest,
       AllowsHibernationBeforeConversationId) {
  auto instance = CreateAwakeHiddenInstance();
  instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                 mojom::PromptType::kUnspecified);
  EXPECT_TRUE(instance->IsEligibleForHibernation());
  EXPECT_TRUE(
      instance->HibernateIfEligible(GlicHibernationReason::kDisconnectedClient));
  EXPECT_TRUE(instance->IsHibernated());
}

TEST_F(GlicInstanceImplTestBase, IsBlankAndUncommittedReflectsClientData) {
  auto instance = std::make_unique<GlicInstanceImpl>(
      profile_, InstanceId("test-instance"), coordinator_->GetWeakPtr(),
      /*contextual_cueing_service=*/nullptr);
  EXPECT_TRUE(instance->IsBlankAndUncommitted());

  // Empty client_data with an empty conversation_id is still blank.
  auto empty_client_data_info = mojom::ConversationInfo::New();
  empty_client_data_info->client_data = "";
  instance->RegisterConversation(std::move(empty_client_data_info),
                                 base::DoNothing());
  EXPECT_TRUE(instance->IsBlankAndUncommitted());

  // Non-empty client_data with an empty conversation_id is not blank.
  auto client_data_info = mojom::ConversationInfo::New();
  client_data_info->client_data = "canned_turn_1";
  instance->RegisterConversation(std::move(client_data_info),
                                 base::DoNothing());
  EXPECT_FALSE(instance->IsBlankAndUncommitted());

  // Clearing client_data returns the uncommitted instance to blank.
  auto cleared_info = mojom::ConversationInfo::New();
  instance->RegisterConversation(std::move(cleared_info), base::DoNothing());
  EXPECT_TRUE(instance->IsBlankAndUncommitted());
}

TEST_F(GlicInstanceImplTestBase, AcceptNativeFreReloadsIfNeeded) {
  auto instance = std::make_unique<GlicInstanceImpl>(
      profile_, InstanceId("test-instance"), coordinator_->GetWeakPtr(),
      /*contextual_cueing_service=*/nullptr);
  instance->host().Awaken();
  ASSERT_TRUE(instance->host().contents_manager());
  static_cast<FakeWebContentsManager*>(instance->host().contents_manager())
      ->set_should_reload_on_show(true);
  ASSERT_TRUE(instance->host().contents_manager()->ShouldReloadOnShow());

  instance->AcceptNativeFre();

  ASSERT_TRUE(instance->host().contents_manager());
  EXPECT_FALSE(instance->host().contents_manager()->ShouldReloadOnShow());
}

class RecordingPanelWillOpenWebClient
    : public mojom::WebClientInterceptorForTesting {
 public:
  mojo::PendingRemote<mojom::WebClient> BindNewPipeAndPassRemote() {
    return receiver_.BindNewPipeAndPassRemote();
  }

  mojom::PanelOpeningDataPtr WaitForPanelWillOpen() {
    return panel_opening_data_future_.Take();
  }

  // mojom::WebClientInterceptorForTesting:
  mojom::WebClient* GetForwardingInterface() override { NOTREACHED(); }
  void CheckResponsive(CheckResponsiveCallback callback) override {
    std::move(callback).Run();
  }
  void NotifyPanelWillOpen(mojom::PanelOpeningDataPtr panel_opening_data,
                           NotifyPanelWillOpenCallback callback) override {
    panel_opening_data_future_.SetValue(std::move(panel_opening_data));
    std::move(callback).Run(mojom::OpenPanelInfo::New());
  }
  void NotifyPanelWasClosed(NotifyPanelWasClosedCallback callback) override {
    std::move(callback).Run();
  }
  void NotifyPanelStateChange(mojom::PanelStatePtr) override {}
  void NotifyPanelActiveChange(bool) override {}
  void NotifyPanelCanAttachChange(bool) override {}
  void NotifyBrowserIsOpenChanged(bool) override {}
  void NotifyInstanceActivationChanged(bool) override {}
  void NotifyFocusedTabChanged(mojom::FocusedTabDataPtr) override {}
  void NotifyPinnedTabsChanged(std::vector<mojom::TabDataPtr>) override {}
  void NotifyActOnWebCapabilityChanged(bool) override {}
  void NotifyActuationLocalityChanged(
      mojom::ActuationLocalityStatePtr) override {}

 private:
  mojo::Receiver<mojom::WebClient> receiver_{this};
  base::test::TestFuture<mojom::PanelOpeningDataPtr> panel_opening_data_future_;
};

class HostTryCoalescePendingPanelOpenTurnIdTest
    : public GlicInstanceHibernationEligibilityTest {
 protected:
  struct ConnectedWebClient {
    mojo::Remote<mojom::WebClientHandler> handler_remote;
    RecordingPanelWillOpenWebClient web_client;
  };

  static std::unique_ptr<ConnectedWebClient> ConnectAndInitializeWebClient(
      Host& host) {
    auto connected = std::make_unique<ConnectedWebClient>();
    host.GetGuestContentsManagerForTesting()->BindWebClient(
        connected->handler_remote.BindNewPipeAndPassReceiver());
    base::test::TestFuture<mojom::WebClientInitialStatePtr> created_future;
    connected->handler_remote->WebClientCreated(
        connected->web_client.BindNewPipeAndPassRemote(),
        created_future.GetCallback());
    EXPECT_TRUE(created_future.Wait());
    connected->handler_remote->WebClientInitialized();
    connected->handler_remote.FlushForTesting();
    return connected;
  }
};

TEST_F(HostTryCoalescePendingPanelOpenTurnIdTest,
       CoalescesMatchingSourceAndRejectsMismatchedOrConnected) {
  auto instance = CreateAwakeHiddenInstance();
  Host& host = instance->host();

  ASSERT_TRUE(instance->MaybeInitializeHiddenClient(
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout,
      mojom::FreOverride::kUnspecified, "turn-1"));
  ASSERT_FALSE(host.IsWebClientConnected());

  // Mismatched invocation source must not coalesce.
  EXPECT_FALSE(host.TryCoalescePendingPanelOpenTurnId(
      mojom::InvocationSource::kOsButton, "turn-wrong-source"));
  // Empty turn_id must not coalesce.
  EXPECT_FALSE(host.TryCoalescePendingPanelOpenTurnId(
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout, ""));

  // Matching invocation source replaces the pending turn_id in place.
  EXPECT_TRUE(host.TryCoalescePendingPanelOpenTurnId(
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout,
      "turn-2"));

  auto connected = ConnectAndInitializeWebClient(host);
  ASSERT_TRUE(host.IsWebClientConnected());

  mojom::PanelOpeningDataPtr opening_data =
      connected->web_client.WaitForPanelWillOpen();
  ASSERT_TRUE(opening_data);
  EXPECT_EQ(opening_data->invocation_source,
            mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout);
  ASSERT_TRUE(opening_data->conversation_info);
  EXPECT_EQ(opening_data->conversation_info->turn_id, "turn-2");

  // Once the web client is connected, coalescing must return false.
  EXPECT_FALSE(host.TryCoalescePendingPanelOpenTurnId(
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout,
      "turn-3"));
}

TEST_F(HostTryCoalescePendingPanelOpenTurnIdTest,
       ReturnsFalseWhenPendingOpenHasNoTurnId) {
  auto instance = CreateAwakeHiddenInstance();
  Host& host = instance->host();

  ASSERT_FALSE(instance->MaybeInitializeHiddenClient(
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout,
      mojom::FreOverride::kUnspecified, /*turn_id=*/std::nullopt));
  EXPECT_FALSE(host.TryCoalescePendingPanelOpenTurnId(
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout,
      "turn-2"));

  auto connected = ConnectAndInitializeWebClient(host);
  mojom::PanelOpeningDataPtr opening_data =
      connected->web_client.WaitForPanelWillOpen();
  ASSERT_TRUE(opening_data);
  ASSERT_TRUE(opening_data->conversation_info);
  EXPECT_EQ(opening_data->conversation_info->turn_id, std::nullopt);
}

TEST_F(HostTryCoalescePendingPanelOpenTurnIdTest,
       ReturnsFalseWhenPendingOpenHasEmptyTurnId) {
  auto instance = CreateAwakeHiddenInstance();
  Host& host = instance->host();

  Host::PanelWillOpenOptions options;
  options.conversation_info->turn_id = "";
  host.PanelWillOpen(
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout,
      std::move(options));
  EXPECT_FALSE(host.TryCoalescePendingPanelOpenTurnId(
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout,
      "turn-2"));

  auto connected = ConnectAndInitializeWebClient(host);
  mojom::PanelOpeningDataPtr opening_data =
      connected->web_client.WaitForPanelWillOpen();
  ASSERT_TRUE(opening_data);
  ASSERT_TRUE(opening_data->conversation_info);
  EXPECT_EQ(opening_data->conversation_info->turn_id, "");
}

TEST_F(HostTryCoalescePendingPanelOpenTurnIdTest,
       UpdateInactivePendingFreOverridePreservesMatchingTurnId) {
  auto instance = CreateAwakeHiddenInstance();
  Host& host = instance->host();
  constexpr auto kSource =
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout;

  ASSERT_TRUE(instance->MaybeInitializeHiddenClient(
      kSource, mojom::FreOverride::kUnspecified, "turn-1"));

  auto* delegate =
      static_cast<GlicNativeFreController::Delegate*>(instance.get());
  delegate->UpdateInactivePendingFreOverride(kSource, std::nullopt,
                                             mojom::FreOverride::kNativeFre);
  // UpdateInactivePendingFreOverride() closes the panel via PanelWasClosed(),
  // so GetPendingPanelOpenTurnId() must still read the pending turn ID while
  // panel_open_ is false.
  EXPECT_EQ(host.GetPendingPanelOpenTurnId(kSource), "turn-1");

  // A subsequent update while still closed preserves the pending turn ID.
  delegate->UpdateInactivePendingFreOverride(kSource, std::nullopt,
                                             mojom::FreOverride::kNativeFre);

  auto connected = ConnectAndInitializeWebClient(host);
  mojom::PanelOpeningDataPtr opening_data =
      connected->web_client.WaitForPanelWillOpen();
  ASSERT_TRUE(opening_data);
  EXPECT_EQ(opening_data->fre_override, mojom::FreOverride::kNativeFre);
  ASSERT_TRUE(opening_data->conversation_info);
  EXPECT_EQ(opening_data->conversation_info->turn_id, "turn-1");
  EXPECT_EQ(host.GetPendingPanelOpenTurnId(kSource), std::nullopt);
}

TEST_F(HostTryCoalescePendingPanelOpenTurnIdTest,
       UpdateInactivePendingFreOverrideDropsMismatchedAndEmptyTurnId) {
  auto instance = CreateAwakeHiddenInstance();
  Host& host = instance->host();
  constexpr auto kSource =
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout;

  EXPECT_EQ(host.GetPendingPanelOpenTurnId(kSource), std::nullopt);

  Host::PanelWillOpenOptions empty_turn_options;
  empty_turn_options.conversation_info->turn_id = "";
  host.PanelWillOpen(kSource, std::move(empty_turn_options));
  EXPECT_EQ(host.GetPendingPanelOpenTurnId(kSource), std::nullopt);

  ASSERT_TRUE(instance->MaybeInitializeHiddenClient(
      kSource, mojom::FreOverride::kUnspecified, "turn-1"));

  static_cast<GlicNativeFreController::Delegate*>(instance.get())
      ->UpdateInactivePendingFreOverride(mojom::InvocationSource::kOsButton,
                                         std::nullopt,
                                         mojom::FreOverride::kNativeFre);

  auto connected = ConnectAndInitializeWebClient(host);
  mojom::PanelOpeningDataPtr opening_data =
      connected->web_client.WaitForPanelWillOpen();
  ASSERT_TRUE(opening_data);
  EXPECT_EQ(opening_data->invocation_source,
            mojom::InvocationSource::kOsButton);
  EXPECT_EQ(opening_data->fre_override, mojom::FreOverride::kNativeFre);
  ASSERT_TRUE(opening_data->conversation_info);
  EXPECT_EQ(opening_data->conversation_info->turn_id, std::nullopt);
}

TEST_F(HostTryCoalescePendingPanelOpenTurnIdTest,
       PromoteActiveEmbedderToNativeFrePreservesMatchingTurnId) {
  auto instance = std::make_unique<GlicInstanceImpl>(
      profile_, InstanceId("test-instance"), coordinator_->GetWeakPtr(),
      /*contextual_cueing_service=*/nullptr);
  tabs::MockTabInterface tab;
  content::WebContents* contents =
      web_contents_factory_->CreateWebContents(profile_);
  GlicInstanceHelper helper(&tab);
  ON_CALL(tab, IsActivated()).WillByDefault(testing::Return(true));
  ON_CALL(tab, GetContents()).WillByDefault(testing::Return(contents));
  ON_CALL(tab, GetProfile()).WillByDefault(testing::Return(profile_));

  constexpr auto kSource =
      mojom::InvocationSource::kHistoryPageCriticalActionChatLinkout;
  ShowOptions show_options = ShowOptions::ForSidePanel(tab);
  show_options.invocation_source = kSource;
  show_options.turn_id = "turn-1";
  ASSERT_TRUE(
      instance->ShowWithResult(std::move(show_options)).turn_id_delivered);

  static_cast<GlicNativeFreController::Delegate*>(instance.get())
      ->PromoteActiveEmbedderToNativeFre(kSource, std::nullopt);

  auto connected = ConnectAndInitializeWebClient(instance->host());
  mojom::PanelOpeningDataPtr opening_data =
      connected->web_client.WaitForPanelWillOpen();
  ASSERT_TRUE(opening_data);
  EXPECT_EQ(opening_data->fre_override, mojom::FreOverride::kNativeFre);
  ASSERT_TRUE(opening_data->conversation_info);
  EXPECT_EQ(opening_data->conversation_info->turn_id, "turn-1");
}

TEST_F(GlicInstanceHibernationEligibilityTest,
       HibernateRecordsLatestConversationStatusOnceWhenAwake) {
  base::HistogramTester histogram_tester;
  auto instance = CreateAwakeHiddenInstance();

  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponding(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kSynthesized);

  // Expiring the awaiting-response guard does not clear the latest status.
  task_environment_.FastForwardBy(base::Minutes(3));
  EXPECT_FALSE(*instance->awaiting_response());

  instance->Hibernate(GlicHibernationReason::kInactivity);
  histogram_tester.ExpectUniqueSample("Glic.Instance.Hibernation.Inactivity",
                                      GlicHibernationTaskStatus::kResponding,
                                      1);

  // Hibernating an already-hibernated instance does not record again.
  instance->Hibernate(GlicHibernationReason::kInactivity);
  histogram_tester.ExpectTotalCount("Glic.Instance.Hibernation.Inactivity", 1);

  // After awakening, status was cleared by the prior hibernation.
  instance->host().Awaken();
  instance->Hibernate(GlicHibernationReason::kLockedFullscreen);
  histogram_tester.ExpectUniqueSample(
      "Glic.Instance.Hibernation.LockedFullscreen",
      GlicHibernationTaskStatus::kNone, 1);
}

class GlicInstanceEmbedderlessHibernationTest
    : public GlicInstanceHibernationEligibilityTest {
 protected:
  GlicInstanceEmbedderlessHibernationTest()
      : GlicInstanceHibernationEligibilityTest(
            /*enabled_features=*/{
                {kGlicHibernateEmbedderlessInstances, {}},
                {kGlicPreventHibernationBeforeConversationId, {}}}) {}
};

class GlicInstanceEmbedderlessHibernationKillswitchDisabledTest
    : public GlicInstanceHibernationEligibilityTest {
 protected:
  GlicInstanceEmbedderlessHibernationKillswitchDisabledTest()
      : GlicInstanceHibernationEligibilityTest(
            /*disabled_features=*/{kGlicHibernateEmbedderlessInstances}) {}
};

class GlicInstanceEmbedderlessHibernationCustomGracePeriodTest
    : public GlicInstanceHibernationEligibilityTest {
 protected:
  GlicInstanceEmbedderlessHibernationCustomGracePeriodTest()
      : GlicInstanceHibernationEligibilityTest(
            /*enabled_features=*/{
                {kGlicHibernateEmbedderlessInstances,
                 {{kGlicHibernateEmbedderlessGracePeriod.name, "30s"}}}}) {}
};

TEST_F(GlicInstanceEmbedderlessHibernationTest,
       UnbindingLastEmbedderHibernatesAfterGraceDelay) {
  base::HistogramTester histogram_tester;
  TestTab test_tab(profile_, web_contents_factory_.get());

  auto instance = CreateAwakeHiddenInstance();
  instance->BindTabWithoutShowing(&test_tab.tab, GlicPinTrigger::kContextMenu,
                                  /*pin_on_bind=*/false);

  // Bound instances must not hibernate on the embedderless timer.
  task_environment_.FastForwardBy(base::Minutes(5));
  EXPECT_FALSE(instance->IsHibernated());

  instance->UnbindEmbedder(SidePanelEmbedderKey(&test_tab.tab));

  task_environment_.FastForwardBy(base::Seconds(119));
  EXPECT_FALSE(instance->IsHibernated());

  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(instance->IsHibernated());
  histogram_tester.ExpectUniqueSample("Glic.Instance.Hibernation.Embedderless",
                                      GlicHibernationTaskStatus::kNone, 1);
}

TEST_F(GlicInstanceEmbedderlessHibernationTest,
       UnbindingOneOfTwoEmbeddersDoesNotHibernateUntilLastUnbound) {
  TestTab first_tab(profile_, web_contents_factory_.get());
  TestTab second_tab(profile_, web_contents_factory_.get());

  auto instance = CreateAwakeHiddenInstance();
  instance->BindTabWithoutShowing(&first_tab.tab, GlicPinTrigger::kContextMenu,
                                  /*pin_on_bind=*/false);
  instance->BindTabWithoutShowing(&second_tab.tab, GlicPinTrigger::kContextMenu,
                                  /*pin_on_bind=*/false);

  instance->UnbindEmbedder(SidePanelEmbedderKey(&first_tab.tab));
  ASSERT_TRUE(instance->HasEmbedders());

  task_environment_.FastForwardBy(base::Minutes(5));
  EXPECT_FALSE(instance->IsHibernated());

  instance->UnbindEmbedder(SidePanelEmbedderKey(&second_tab.tab));
  ASSERT_FALSE(instance->HasEmbedders());

  task_environment_.FastForwardBy(base::Seconds(119));
  EXPECT_FALSE(instance->IsHibernated());

  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(instance->IsHibernated());
}

TEST_F(GlicInstanceEmbedderlessHibernationTest,
       DestroyingLastBoundTabHibernatesAfterGraceDelay) {
  TestTab test_tab(profile_, web_contents_factory_.get());

  auto instance = CreateAwakeHiddenInstance();
  instance->BindTabWithoutShowing(&test_tab.tab, GlicPinTrigger::kContextMenu,
                                  /*pin_on_bind=*/false);

  // Destroying the tab's helper triggers `OnBoundTabDestroyed()`.
  test_tab.helper.reset();
  ASSERT_FALSE(instance->HasEmbedders());

  task_environment_.FastForwardBy(base::Seconds(119));
  EXPECT_FALSE(instance->IsHibernated());

  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(instance->IsHibernated());
}

TEST_F(GlicInstanceEmbedderlessHibernationTest,
       RebindingEmbedderPreventsEmbedderlessHibernation) {
  TestTab test_tab(profile_, web_contents_factory_.get());

  auto instance = CreateAwakeHiddenInstance();
  instance->BindTabWithoutShowing(&test_tab.tab, GlicPinTrigger::kContextMenu,
                                  /*pin_on_bind=*/false);
  instance->UnbindEmbedder(SidePanelEmbedderKey(&test_tab.tab));

  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_FALSE(instance->IsHibernated());

  instance->BindTabWithoutShowing(&test_tab.tab, GlicPinTrigger::kContextMenu,
                                  /*pin_on_bind=*/false);
  task_environment_.FastForwardBy(base::Minutes(5));
  EXPECT_FALSE(instance->IsHibernated());
}

TEST_F(GlicInstanceEmbedderlessHibernationTest,
       RebindingAndUnbindingAgainRestartsEmbedderlessGracePeriod) {
  TestTab test_tab(profile_, web_contents_factory_.get());

  auto instance = CreateAwakeHiddenInstance();
  instance->BindTabWithoutShowing(&test_tab.tab, GlicPinTrigger::kContextMenu,
                                  /*pin_on_bind=*/false);
  instance->UnbindEmbedder(SidePanelEmbedderKey(&test_tab.tab));

  task_environment_.FastForwardBy(base::Minutes(1));
  instance->BindTabWithoutShowing(&test_tab.tab, GlicPinTrigger::kContextMenu,
                                  /*pin_on_bind=*/false);
  task_environment_.FastForwardBy(base::Seconds(50));
  instance->UnbindEmbedder(SidePanelEmbedderKey(&test_tab.tab));

  // Unbinding a second time must grant a full fresh grace period rather than
  // firing when the original timer would have elapsed.
  task_environment_.FastForwardBy(base::Seconds(119));
  EXPECT_FALSE(instance->IsHibernated());

  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(instance->IsHibernated());
}

TEST_F(GlicInstanceEmbedderlessHibernationTest,
       HibernateStopsEmbedderlessHibernationTimer) {
  TestTab test_tab(profile_, web_contents_factory_.get());

  auto instance = CreateAwakeHiddenInstance();
  instance->BindTabWithoutShowing(&test_tab.tab, GlicPinTrigger::kContextMenu,
                                  /*pin_on_bind=*/false);
  instance->UnbindEmbedder(SidePanelEmbedderKey(&test_tab.tab));

  task_environment_.FastForwardBy(base::Minutes(1));
  instance->Hibernate(GlicHibernationReason::kAwakeLimit);
  ASSERT_TRUE(instance->IsHibernated());

  // Re-awakening without an embedder must not be hibernated by the stale timer
  // from before `Hibernate()`.
  instance->host().Awaken();
  ASSERT_FALSE(instance->IsHibernated());

  task_environment_.FastForwardBy(base::Minutes(5));
  EXPECT_FALSE(instance->IsHibernated());
}

TEST_F(GlicInstanceEmbedderlessHibernationTest,
       EmbedderlessHibernationSkipsIneligibleInstanceAtGracePeriodExpiry) {
  TestTab test_tab(profile_, web_contents_factory_.get());

  auto instance = CreateAwakeHiddenInstance();
  instance->BindTabWithoutShowing(&test_tab.tab, GlicPinTrigger::kContextMenu,
                                  /*pin_on_bind=*/false);
  instance->OnUserInputSubmitted(mojom::WebClientMode::kText,
                                 mojom::PromptType::kUnspecified);
  instance->UnbindEmbedder(SidePanelEmbedderKey(&test_tab.tab));
  ASSERT_FALSE(instance->IsEligibleForHibernation());

  // Grace period expires while ineligible; instance stays awake and does not
  // schedule a retry.
  task_environment_.FastForwardBy(base::Minutes(2));
  EXPECT_FALSE(instance->IsHibernated());

  RegisterConversation(*instance, "conv-1");
  ASSERT_TRUE(instance->IsEligibleForHibernation());

  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_FALSE(instance->IsHibernated());
}

TEST_F(GlicInstanceEmbedderlessHibernationTest,
       EmbedderlessHibernationSucceedsIfBlockerClearsBeforeGracePeriodExpires) {
  TestTab test_tab(profile_, web_contents_factory_.get());

  auto instance = CreateAwakeHiddenInstance();
  instance->BindTabWithoutShowing(&test_tab.tab, GlicPinTrigger::kContextMenu,
                                  /*pin_on_bind=*/false);
  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponding(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kExplicit);
  instance->UnbindEmbedder(SidePanelEmbedderKey(&test_tab.tab));
  ASSERT_FALSE(instance->IsEligibleForHibernation());

  task_environment_.FastForwardBy(base::Minutes(1));
  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponseReady(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kExplicit);
  ASSERT_TRUE(instance->IsEligibleForHibernation());
  EXPECT_FALSE(instance->IsHibernated());

  task_environment_.FastForwardBy(base::Minutes(1));
  EXPECT_TRUE(instance->IsHibernated());
}

TEST_F(GlicInstanceEmbedderlessHibernationKillswitchDisabledTest,
       DoesNotHibernateWhenKillswitchDisabled) {
  TestTab test_tab(profile_, web_contents_factory_.get());

  auto instance = CreateAwakeHiddenInstance();
  instance->BindTabWithoutShowing(&test_tab.tab, GlicPinTrigger::kContextMenu,
                                  /*pin_on_bind=*/false);
  instance->UnbindEmbedder(SidePanelEmbedderKey(&test_tab.tab));

  task_environment_.FastForwardBy(base::Minutes(10));
  EXPECT_FALSE(instance->IsHibernated());
}

TEST_F(GlicInstanceEmbedderlessHibernationCustomGracePeriodTest,
       RespectsGracePeriodFeatureParam) {
  TestTab test_tab(profile_, web_contents_factory_.get());

  auto instance = CreateAwakeHiddenInstance();
  instance->BindTabWithoutShowing(&test_tab.tab, GlicPinTrigger::kContextMenu,
                                  /*pin_on_bind=*/false);
  instance->UnbindEmbedder(SidePanelEmbedderKey(&test_tab.tab));

  task_environment_.FastForwardBy(base::Seconds(29));
  EXPECT_FALSE(instance->IsHibernated());

  task_environment_.FastForwardBy(base::Seconds(2));
  EXPECT_TRUE(instance->IsHibernated());
}
}  // namespace
}  // namespace glic
