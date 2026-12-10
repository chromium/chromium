// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/prerender/model/prerender_browser_agent.h"

#import <utility>

#import "base/check_deref.h"
#import "base/functional/callback.h"
#import "base/memory/raw_ptr.h"
#import "base/scoped_observation.h"
#import "base/test/metrics/histogram_tester.h"
#import "base/test/scoped_feature_list.h"
#import "base/test/scoped_run_loop_timeout.h"
#import "base/test/test_future.h"
#import "base/values.h"
#import "components/enterprise/net/core/features.h"
#import "components/enterprise/net/core/prefs.h"
#import "components/prefs/pref_service.h"
#import "components/signin/ios/browser/fake_signin_enabled_datasource.h"
#import "components/signin/public/base/consent_level.h"
#import "components/signin/public/identity_manager/account_info.h"
#import "components/signin/public/identity_manager/identity_test_utils.h"
#import "components/supervised_user/test_support/supervised_user_signin_test_utils.h"
#import "components/sync/test/test_sync_service.h"
#import "ios/chrome/browser/intelligence/actor/model/actor_tab_helper.h"
#import "ios/chrome/browser/intelligence/actor/public/actor_control_state.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/chrome/browser/shared/model/web_state_list/web_state_list.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/signin/model/identity_test_environment_browser_state_adaptor.h"
#import "ios/chrome/browser/sync/model/sync_service_factory.h"
#import "ios/chrome/browser/sync/model/test_sync_service_utils.h"
#import "ios/chrome/test/ios_chrome_scoped_testing_local_state.h"
#import "ios/web/public/test/fakes/fake_navigation_context.h"
#import "ios/web/public/test/fakes/fake_navigation_manager.h"
#import "ios/web/public/test/fakes/fake_web_frames_manager.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ios/web/public/test/web_task_environment.h"
#import "ios/web/public/web_state_delegate.h"
#import "ios/web/public/web_state_observer.h"
#import "net/base/mock_network_change_notifier.h"
#import "net/base/network_change_notifier.h"
#import "testing/gtest/include/gtest/gtest.h"
#import "testing/platform_test.h"

namespace {

// `PrerenderBrowserAgent::PrerenderFinalStatus::kCancelled` histogram bucket.
constexpr int kPrerenderFinalStatusCancelled = 32;

// `ActorControlState` values representing tabs controlled by an active actor
// task.
constexpr actor::ActorControlState kControlledStates[] = {
    actor::ActorControlState::kActorControlled,
    actor::ActorControlState::kUserControlled,
};

// List all content world for which a TestWebFramesManager should be installed.
static const web::ContentWorld kAllContentWorlds[] = {
    web::ContentWorld::kAllContentWorlds,
    web::ContentWorld::kPageContentWorld,
    web::ContentWorld::kIsolatedWorld,
};

// Test double implementation of NavigationManager.
class TestNavigationManager : public web::FakeNavigationManager {
 public:
  explicit TestNavigationManager(web::FakeWebState* web_state)
      : web::FakeNavigationManager(), web_state_(CHECK_DEREF(web_state)) {
    SetBrowserState(web_state_->GetBrowserState());
  }

  // web::NavigationManager implementation.
  void LoadURLWithParams(const WebLoadParams& load_params) override {
    web::FakeNavigationManager::LoadURLWithParams(load_params);
    web_state_->SetVisibleURL(load_params.url);
  }

 private:
  const raw_ref<web::FakeWebState> web_state_;
};

// Test double implementation of WebState.
class TestWebState : public web::FakeWebState {
 public:
  explicit TestWebState(ProfileIOS* profile)
      : FakeWebState(web::WebStateID::NewUnique()) {
    SetBrowserState(profile);
    SetNavigationManager(std::make_unique<TestNavigationManager>(this));

    SetWebFramesManager(std::make_unique<web::FakeWebFramesManager>());
    for (auto content_world : kAllContentWorlds) {
      SetWebFramesManager(content_world,
                          std::make_unique<web::FakeWebFramesManager>());
    }
  }

  // web::WebState implementation.
  std::unique_ptr<web::WebState> Clone() const override {
    ++clone_count_;
    return std::make_unique<TestWebState>(
        ProfileIOS::FromBrowserState(GetBrowserState()));
  }

  int clone_count() const { return clone_count_; }

  web::WebStateDelegate* GetDelegate() override { return delegate_; }

  void SetDelegate(web::WebStateDelegate* delegate) override {
    delegate_ = delegate;
  }

 private:
  raw_ptr<web::WebStateDelegate> delegate_ = nullptr;
  mutable int clone_count_ = 0;
};

// NetworkChangeObserver that invoke a callback when the connection type
// changes.
class ScopedNetworkChangeObserver
    : public net::NetworkChangeNotifier::NetworkChangeObserver {
 public:
  explicit ScopedNetworkChangeObserver(base::RepeatingClosure closure)
      : closure_(std::move(closure)) {
    net::NetworkChangeNotifier::AddNetworkChangeObserver(this);
  }

  ~ScopedNetworkChangeObserver() override {
    net::NetworkChangeNotifier::RemoveNetworkChangeObserver(this);
  }

  // net::NetworkChangeNotifier::NetworkChangeObserver implementation.
  void OnNetworkChanged(
      net::NetworkChangeNotifier::ConnectionType type) override {
    closure_.Run();
  }

 private:
  base::RepeatingClosure closure_;
};

// WebStateObserver that invokes a callback when the WebState is destroyed.
class WebStateDestroyedObserver : public web::WebStateObserver {
 public:
  WebStateDestroyedObserver(web::WebState* web_state, base::OnceClosure closure)
      : closure_(std::move(closure)) {
    observation_.Observe(web_state);
  }

  // web::WebStateObserver implementation.
  void WebStateDestroyed(web::WebState* web_state) override {
    observation_.Reset();
    std::move(closure_).Run();
  }

 private:
  base::OnceClosure closure_;
  base::ScopedObservation<web::WebState, web::WebStateObserver> observation_{
      this};
};

// Converts NetworkPredictionSetting to a string.
std::string_view ToString(prerender_prefs::NetworkPredictionSetting value) {
  switch (value) {
    case prerender_prefs::NetworkPredictionSetting::kDisabled:
      return "Disabled";

    case prerender_prefs::NetworkPredictionSetting::kEnabledWifiOnly:
      return "WiFi only";

    case prerender_prefs::NetworkPredictionSetting::kEnabledWifiAndCellular:
      return "Always";
  }
}

// Converts net::NetworkChangeNotifier::ConnectionType to a string.
std::string_view ToString(net::NetworkChangeNotifier::ConnectionType value) {
  switch (value) {
    case net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI:
      return "WiFi";

    case net::NetworkChangeNotifier::ConnectionType::CONNECTION_2G:
    case net::NetworkChangeNotifier::ConnectionType::CONNECTION_3G:
    case net::NetworkChangeNotifier::ConnectionType::CONNECTION_4G:
    case net::NetworkChangeNotifier::ConnectionType::CONNECTION_5G:
      return "Cellular";

    default:
      return "Unknown";
  }
}

}  // namespace

class PrerenderBrowserAgentTest : public PlatformTest {
 public:
  PrerenderBrowserAgentTest()
      : task_environment_(web::WebTaskEnvironment::TimeSource::MOCK_TIME) {
    // Setup a mock NetworkChangeNotifier to simulate different network
    // connection types.
    network_change_notifier_ = net::test::MockNetworkChangeNotifier::Create();

    TestProfileIOS::Builder builder;
    builder.AddTestingFactory(
        IdentityManagerFactory::GetInstance(),
        base::BindOnce(&IdentityTestEnvironmentBrowserStateAdaptor::
                           BuildIdentityManagerForTests));
    builder.AddTestingFactory(SyncServiceFactory::GetInstance(),
                              base::BindOnce(&CreateTestSyncService));
    profile_ = std::move(builder).Build();

    browser_ = std::make_unique<TestBrowser>(profile_.get());
    PrerenderBrowserAgent::CreateForBrowser(browser_.get(),
                                            &signin_enabled_data_source);

    // Prerendering clones the active WebState from the Browser's WebStateList
    // or fail if there is none. Insert a WebState to avoid this failure state.
    browser_->GetWebStateList()->InsertWebState(
        std::make_unique<TestWebState>(profile_.get()),
        WebStateList::InsertionParams::Automatic().Activate());
  }

  // Returns the PrerenderBrowserAgent instance.
  PrerenderBrowserAgent* agent() {
    return PrerenderBrowserAgent::FromBrowser(browser_.get());
  }

  // Returns the WebStateList.
  WebStateList* web_state_list() { return browser_->GetWebStateList(); }

  // Returns the ProfileIOS.
  ProfileIOS* profile() { return profile_.get(); }

  // Helper that starts prerender and waits until the PrerenderBrowserAgent
  // has processed the request (with `kNoDelay`, the request is processed on
  // the next run of the RunLoop when no matching pre-cloned WebState is ready).
  void StartPrerender(const GURL& url, ui::PageTransition transition) {
    agent()->StartPrerender(url, web::Referrer(), transition,
                            PrerenderBrowserAgent::PrerenderPolicy::kNoDelay);

    // Give some time to PrerenderBrowserAgent to start the prerendering.
    base::RunLoop run_loop;
    base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
        FROM_HERE, run_loop.QuitClosure(), base::TimeDelta());

    run_loop.Run();
  }

  // Set "NetworkPredictionSetting" preference.
  void SetNetworkPredictionSetting(
      prerender_prefs::NetworkPredictionSetting value) {
    profile_->GetPrefs()->SetInteger(prefs::kNetworkPredictionSetting,
                                     std::to_underlying(value));
  }

  // Set "NetworkPredictionSetting" to "Enabled on WiFi & Cellular"
  void PrerenderEnabledOnWiFiAndCellular() {
    SetNetworkPredictionSetting(
        prerender_prefs::NetworkPredictionSetting::kEnabledWifiAndCellular);
  }

  // Set "NetworkPredictionSetting" to "Enabled on WiFi Only"
  void PrerenderEnabledOnWiFiOnly() {
    SetNetworkPredictionSetting(
        prerender_prefs::NetworkPredictionSetting::kEnabledWifiOnly);
  }

  // Set "NetworkPredictionSetting" to "Disabled"
  void PrerenderDisabled() {
    SetNetworkPredictionSetting(
        prerender_prefs::NetworkPredictionSetting::kDisabled);
  }

  // Enables Secure Gateway by setting its "ProxyProvisioningDomains" policy
  // pref.
  void EnableSecureGateway() {
    base::ListValue domains;
    domains.Append("pvd.example.com");
    profile_->GetPrefs()->SetList(enterprise_net::kProxyProvisioningDomains,
                                  std::move(domains));
  }

  // Simulate network connection type.
  void SimulateNetworkConnectionType(
      net::NetworkChangeNotifier::ConnectionType type) {
    if (network_change_notifier_->GetCurrentConnectionType() == type) {
      return;
    }

    base::RunLoop run_loop;
    ScopedNetworkChangeObserver observer(run_loop.QuitClosure());
    network_change_notifier_->SetConnectionTypeAndNotifyObservers(type);
    run_loop.Run();
  }

  // Simulate a "WiFi" network connection.
  void SimulateWiFiConnection() {
    SimulateNetworkConnectionType(
        net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI);
  }

  // Simulate a "Cellular" network connection.
  void SimulateCellularConnection() {
    SimulateNetworkConnectionType(
        net::NetworkChangeNotifier::ConnectionType::CONNECTION_5G);
  }

  // Simulate an offline network connection.
  void SimulateOffline() {
    SimulateNetworkConnectionType(
        net::NetworkChangeNotifier::ConnectionType::CONNECTION_NONE);
  }

  // Fast-forwards the task environment's clock by the given duration.
  void FastForwardBy(base::TimeDelta duration) {
    task_environment_.FastForwardBy(duration);
  }

  // Sets the `ActorControlState` on `web_state`, attaching `ActorTabHelper` if
  // needed.
  void SetActorControlState(web::WebState* web_state,
                            actor::ActorControlState state) {
    ActorTabHelper::CreateForWebState(web_state);
    ActorTabHelper::FromWebState(web_state)->SetControlState(state);
  }

  // Replaces the active WebState with a fresh `TestWebState` and returns it.
  TestWebState* ResetActiveWebState() {
    WebStateList* list = web_state_list();
    const int active_index = list->active_index();
    auto web_state = std::make_unique<TestWebState>(profile());
    TestWebState* web_state_ptr = web_state.get();
    list->ReplaceWebStateAt(active_index, std::move(web_state));

    return web_state_ptr;
  }

 private:
  // Enables the feature that Secure Gateway requires, so that tests can enable
  // Secure Gateway with its policy pref alone. Declared first so that it is
  // initialized before the task environment starts its threads.
  base::test::ScopedFeatureList scoped_feature_list_{
      enterprise_net::kEnableDynamicRouteFetching};
  web::WebTaskEnvironment task_environment_;
  IOSChromeScopedTestingLocalState scoped_testing_local_state_;
  std::unique_ptr<net::test::MockNetworkChangeNotifier>
      network_change_notifier_;
  signin::FakeSigninEnabledDataSource signin_enabled_data_source;

  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
};

// Check that StartPrerender works as expect.
TEST_F(PrerenderBrowserAgentTest, StartPrerender) {
  constexpr struct TestCase {
    std::string_view url;
    prerender_prefs::NetworkPredictionSetting pref;
    net::NetworkChangeNotifier::ConnectionType type;
    bool expected;
  } kTestCases[] = {
      // HTTPS, Prerender enabled on WiFi & Cellular.
      {
          "https://www.google.com/",
          prerender_prefs::NetworkPredictionSetting::kEnabledWifiAndCellular,
          net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI,
          true,
      },
      {
          "https://www.google.com/",
          prerender_prefs::NetworkPredictionSetting::kEnabledWifiAndCellular,
          net::NetworkChangeNotifier::ConnectionType::CONNECTION_5G,
          true,
      },
      {
          "https://www.google.com/",
          prerender_prefs::NetworkPredictionSetting::kEnabledWifiAndCellular,
          net::NetworkChangeNotifier::ConnectionType::CONNECTION_NONE,
          false,
      },
      // HTTPS, Prerender enabled on WiFi Only.
      {
          "https://www.google.com/",
          prerender_prefs::NetworkPredictionSetting::kEnabledWifiOnly,
          net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI,
          true,
      },
      {
          "https://www.google.com/",
          prerender_prefs::NetworkPredictionSetting::kEnabledWifiOnly,
          net::NetworkChangeNotifier::ConnectionType::CONNECTION_5G,
          false,
      },
      {
          "https://www.google.com/",
          prerender_prefs::NetworkPredictionSetting::kEnabledWifiOnly,
          net::NetworkChangeNotifier::ConnectionType::CONNECTION_NONE,
          false,
      },
      // HTTPS, Prerender disabled.
      {
          "https://www.google.com/",
          prerender_prefs::NetworkPredictionSetting::kDisabled,
          net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI,
          false,
      },
      {
          "https://www.google.com/",
          prerender_prefs::NetworkPredictionSetting::kDisabled,
          net::NetworkChangeNotifier::ConnectionType::CONNECTION_5G,
          false,
      },
      {
          "https://www.google.com/",
          prerender_prefs::NetworkPredictionSetting::kDisabled,
          net::NetworkChangeNotifier::ConnectionType::CONNECTION_NONE,
          false,
      },
      // Do not pre-render non-HTTP & non-HTTPS URLs.
      {
          "",
          prerender_prefs::NetworkPredictionSetting::kEnabledWifiAndCellular,
          net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI,
          false,
      },
      {
          "chrome://newtab",
          prerender_prefs::NetworkPredictionSetting::kEnabledWifiAndCellular,
          net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI,
          false,
      },
      {
          "about:flags",
          prerender_prefs::NetworkPredictionSetting::kEnabledWifiAndCellular,
          net::NetworkChangeNotifier::ConnectionType::CONNECTION_WIFI,
          false,
      },
  };

  const auto transition = ui::PageTransition::PAGE_TRANSITION_TYPED;
  for (const auto& test_case : kTestCases) {
    SetNetworkPredictionSetting(test_case.pref);
    SimulateNetworkConnectionType(test_case.type);

    // Replace the active WebState with a new WebState (since prerender
    // is not enabled if the current WebState is already displaying the
    // requested url).
    WebStateList* list = web_state_list();
    const int active_index = list->active_index();
    list->ReplaceWebStateAt(active_index,
                            std::make_unique<TestWebState>(profile()));

    StartPrerender(GURL(test_case.url), transition);
    EXPECT_EQ(test_case.expected,
              agent()->ValidatePrerender(GURL(test_case.url), transition))
        << "    Where url = \"" << test_case.url << "\", pref = \""
        << ToString(test_case.pref) << "\", connection = \""
        << ToString(test_case.type) << "\"";
  }
}

// Check that prerender is cancelled if enabled only on WiFi and the
// connection type changes from WiFi to Cellular.
TEST_F(PrerenderBrowserAgentTest, Cancel_ConnectionWiFiToCellular) {
  PrerenderEnabledOnWiFiOnly();
  SimulateWiFiConnection();

  const GURL url("https://www.google.com/");
  const auto transition = ui::PageTransition::PAGE_TRANSITION_TYPED;
  StartPrerender(url, transition);

  // Change connection from WiFi to Cellular. This should cancel prerender.
  SimulateCellularConnection();
  EXPECT_FALSE(agent()->ValidatePrerender(url, transition));
}

// Check that prerender is cancelled if enabled only on WiFi and the
// connection type changes from WiFi to no connection.
TEST_F(PrerenderBrowserAgentTest, Cancel_ConnectionWiFiToOffline) {
  PrerenderEnabledOnWiFiOnly();
  SimulateWiFiConnection();

  const GURL url("https://www.google.com/");
  const auto transition = ui::PageTransition::PAGE_TRANSITION_TYPED;
  StartPrerender(url, transition);

  // Change connection from WiFi to none. This should cancel prerender.
  SimulateOffline();
  EXPECT_FALSE(agent()->ValidatePrerender(url, transition));
}

// Check that prerender is cancelled if the connection is ceullular and the
// connection settings is changed from "WiFi & Cellular" to "WiFi only".
TEST_F(PrerenderBrowserAgentTest, Cancel_EnabledWifiAndCellularToWiFiOnly) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateCellularConnection();

  const GURL url("https://www.google.com/");
  const auto transition = ui::PageTransition::PAGE_TRANSITION_TYPED;
  StartPrerender(url, transition);

  // Change setting from "Wifi & Cellular" to "WiFi Only". This should cancel
  // the prerender.
  PrerenderEnabledOnWiFiOnly();
  EXPECT_FALSE(agent()->ValidatePrerender(url, transition));
}

// Check that prerender is cancelled if the connection is ceullular and the
// connection settings is changed from "WiFi & Cellular" to "Never".
TEST_F(PrerenderBrowserAgentTest, Cancel_EnabledWifiAndCellularToDisabled) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateCellularConnection();

  const GURL url("https://www.google.com/");
  const auto transition = ui::PageTransition::PAGE_TRANSITION_TYPED;
  StartPrerender(url, transition);

  // Change setting from "Wifi & Cellular" to "Never". This should cancel
  // the prerender.
  PrerenderDisabled();
  EXPECT_FALSE(agent()->ValidatePrerender(url, transition));
}

// Tests that proxy authentication challenges are cancelled with an error and
// that they cancel the prerender.
TEST_F(PrerenderBrowserAgentTest, Cancel_ProxyAuthChallenge) {
  if (@available(iOS 18.1, *)) {
    PrerenderEnabledOnWiFiAndCellular();
    SimulateWiFiConnection();

    // Pre-clone the WebState used for prerendering to access its delegate.
    agent()->SetWebStatePrecloningNeeded(true);
    web::WebState* prerender_web_state =
        agent()->precloned_web_state_for_testing();
    ASSERT_TRUE(prerender_web_state);

    // Cancelling the prerender destroys its WebState.
    base::test::TestFuture<void> prerender_cancelled;
    WebStateDestroyedObserver observer(prerender_web_state,
                                       prerender_cancelled.GetCallback());

    const GURL url("https://www.google.com/");
    const auto transition = ui::PageTransition::PAGE_TRANSITION_TYPED;
    StartPrerender(url, transition);

    // Check that the pre-cloned WebState is used for prerendering.
    ASSERT_FALSE(prerender_cancelled.IsReady());
    ASSERT_EQ(url, prerender_web_state->GetVisibleURL());

    web::WebStateDelegate* delegate = prerender_web_state->GetDelegate();
    ASSERT_TRUE(delegate);

    base::test::TestFuture<NSString*, NSString*, NSError*> auth_result;
    delegate->OnProxyAuthChallenge(
        prerender_web_state, /*protection_space=*/nil,
        /*proposed_credential=*/nil, /*failure_response=*/nil,
        auth_result.GetCallback());

    // The challenge is answered right away, but the prerender is only
    // cancelled asynchronously.
    ASSERT_TRUE(auth_result.IsReady());
    EXPECT_FALSE(prerender_cancelled.IsReady());

    const auto& [username, password, error] = auth_result.Get();
    EXPECT_FALSE(username);
    EXPECT_FALSE(password);
    EXPECT_TRUE(error);

    // `MOCK_TIME` disables the default `RunLoop` timeout. Set one so that the
    // test fails instead of hanging if the prerender is never cancelled.
    base::test::ScopedRunLoopTimeout run_loop_timeout(FROM_HERE,
                                                      base::Seconds(1));
    ASSERT_TRUE(prerender_cancelled.Wait());
    EXPECT_FALSE(agent()->ValidatePrerender(url, transition));
  } else {
    GTEST_SKIP() << "Proxy auth challenges require iOS 18.1+.";
  }
}

// Check that prerender is disabled if the WebStateList has no active WebState.
TEST_F(PrerenderBrowserAgentTest, DisabledIfNoActiveWebState) {
  WebStateList* list = web_state_list();
  CloseAllWebStates(CHECK_DEREF(list), WebStateList::ClosingReason::kDefault);
  ASSERT_TRUE(list->empty());

  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  const GURL url("https://www.google.com/");
  const auto transition = ui::PageTransition::PAGE_TRANSITION_TYPED;

  StartPrerender(url, transition);
  EXPECT_FALSE(agent()->ValidatePrerender(url, transition));
}

// Check that prerender is disabled for supervised users.
TEST_F(PrerenderBrowserAgentTest, DisabledForSupervisedUsers) {
  auto* identity_manager = IdentityManagerFactory::GetForProfile(profile());
  AccountInfo account = signin::MakePrimaryAccountAvailable(
      identity_manager, "test@gmail.com", signin::ConsentLevel::kSignin);
  supervised_user::UpdateSupervisionStatusForAccount(
      account, identity_manager, /*is_subject_to_parental_controls=*/true);

  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  const GURL url("https://www.google.com/");
  const auto transition = ui::PageTransition::PAGE_TRANSITION_TYPED;

  StartPrerender(url, transition);
  EXPECT_FALSE(agent()->ValidatePrerender(url, transition));
}

// Tests that prerendering is disabled when Secure Gateway is enabled.
TEST_F(PrerenderBrowserAgentTest, DisabledIfSecureGatewayEnabled) {
  EnableSecureGateway();
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  const GURL url("https://www.google.com/");
  const auto transition = ui::PageTransition::PAGE_TRANSITION_TYPED;

  StartPrerender(url, transition);
  EXPECT_FALSE(agent()->ValidatePrerender(url, transition));
}

// Tests that no WebState is pre-cloned when Secure Gateway is enabled.
TEST_F(PrerenderBrowserAgentTest, PrecloningDisabledIfSecureGatewayEnabled) {
  EnableSecureGateway();
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  agent()->SetWebStatePrecloningNeeded(true);
  EXPECT_EQ(agent()->precloned_web_state_for_testing(), nullptr);
}

// Check that PrepareWebStateInAdvance pre-clones the active WebState and it is
// successfully used when starting a prerender.
TEST_F(PrerenderBrowserAgentTest, PrepareWebStateInAdvance) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  const GURL url("https://www.google.com/");
  const auto transition = ui::PageTransition::PAGE_TRANSITION_TYPED;

  agent()->SetWebStatePrecloningNeeded(true);
  StartPrerender(url, transition);

  EXPECT_TRUE(agent()->ValidatePrerender(url, transition));
}

// Check that after a pre-cloned WebState is consumed, a new one is prepared
// automatically after a 500ms delay.
TEST_F(PrerenderBrowserAgentTest, AutoReprepareWebStateAfterUse) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  const GURL url1("https://www.google.com/");
  const GURL url2("https://www.youtube.com/");
  const auto transition = ui::PageTransition::PAGE_TRANSITION_TYPED;

  agent()->SetWebStatePrecloningNeeded(true);
  StartPrerender(url1, transition);

  // Fast-forward the task environment's clock by 500ms to allow the
  // auto-repreparation task to run.
  FastForwardBy(base::Milliseconds(500));

  StartPrerender(url2, transition);
  EXPECT_TRUE(agent()->ValidatePrerender(url2, transition));
}

// Check that CancelPrerender does not clear the pre-cloned WebState, but
// ClearPreclonedWebState does clear it.
TEST_F(PrerenderBrowserAgentTest, CancelPrerenderLifecycleWithPreclonedState) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  EXPECT_EQ(agent()->precloned_web_state_for_testing(), nullptr);

  agent()->SetWebStatePrecloningNeeded(true);
  EXPECT_NE(agent()->precloned_web_state_for_testing(), nullptr);

  // CancelPrerender should not clear the precloned state.
  agent()->CancelPrerender();
  EXPECT_NE(agent()->precloned_web_state_for_testing(), nullptr);

  // ClearPreclonedWebState should clear the precloned state.
  agent()->SetWebStatePrecloningNeeded(false);
  EXPECT_EQ(agent()->precloned_web_state_for_testing(), nullptr);
}

// Tests that `PrerenderPolicy::kNoDelay` starts synchronously when a matching
// pre-cloned WebState is ready, and falls back to async scheduling without
// cloning synchronously otherwise.
TEST_F(PrerenderBrowserAgentTest, StartPrerenderNoDelayWithPreclonedState) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  const auto transition = ui::PageTransition::PAGE_TRANSITION_GENERATED;
  TestWebState* first_web_state =
      static_cast<TestWebState*>(web_state_list()->GetActiveWebState());

  // Without a pre-cloned WebState, `kNoDelay` stays async so it does not clone
  // synchronously.
  const GURL url1("https://www.google.com/search?q=fallback");
  agent()->StartPrerender(url1, web::Referrer(), transition,
                          PrerenderBrowserAgent::PrerenderPolicy::kNoDelay);
  EXPECT_EQ(first_web_state->clone_count(), 0);
  FastForwardBy(base::TimeDelta());
  EXPECT_EQ(first_web_state->clone_count(), 1);
  EXPECT_TRUE(agent()->ValidatePrerender(url1, transition));

  // With a matching pre-cloned WebState, `kNoDelay` starts synchronously.
  agent()->SetWebStatePrecloningNeeded(true);
  ASSERT_NE(agent()->precloned_web_state_for_testing(), nullptr);
  const GURL url2("https://www.google.com/search?q=immediate");
  agent()->StartPrerender(url2, web::Referrer(), transition,
                          PrerenderBrowserAgent::PrerenderPolicy::kNoDelay);
  EXPECT_TRUE(agent()->ValidatePrerender(url2, transition));

  // When the active WebState changes so the pre-cloned WebState no longer
  // matches, `kNoDelay` falls back to async scheduling.
  agent()->SetWebStatePrecloningNeeded(true);
  auto second_web_state = std::make_unique<TestWebState>(profile());
  TestWebState* second_web_state_ptr = second_web_state.get();
  web_state_list()->InsertWebState(
      std::move(second_web_state),
      WebStateList::InsertionParams::Automatic().Activate());
  const GURL url3("https://www.google.com/search?q=different_source");
  agent()->StartPrerender(url3, web::Referrer(), transition,
                          PrerenderBrowserAgent::PrerenderPolicy::kNoDelay);
  EXPECT_EQ(second_web_state_ptr->clone_count(), 0);
  FastForwardBy(base::TimeDelta());
  EXPECT_EQ(second_web_state_ptr->clone_count(), 1);
  EXPECT_TRUE(agent()->ValidatePrerender(url3, transition));
}

// Tests that restore and cloned-tab navigations (idle restore, late
// renderer-initiated restore, same-document JS navigation, and uncommitted
// navigations) do not corrupt `Prerender.PrerenderLoadComplete` or
// `Prerender.PrerenderTimeSaved`.
TEST_F(PrerenderBrowserAgentTest,
       PreclonedWebStateRestoreDoesNotCorruptMetrics) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  agent()->SetWebStatePrecloningNeeded(true);
  TestWebState* precloned_web_state =
      static_cast<TestWebState*>(agent()->precloned_web_state_for_testing());
  ASSERT_TRUE(precloned_web_state);

  // Idle source-tab restore completing before prerendering starts.
  FastForwardBy(base::Milliseconds(250));
  precloned_web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  FastForwardBy(base::Seconds(1));
  const GURL url("https://www.google.com/search?q=prerender");
  const auto transition = ui::PageTransition::PAGE_TRANSITION_GENERATED;
  agent()->StartPrerender(url, web::Referrer(), transition,
                          PrerenderBrowserAgent::PrerenderPolicy::kNoDelay);

  // Late renderer-initiated restore navigation starting and finishing after
  // `StartPrerender` (as WebKit delivers for native session restore).
  FastForwardBy(base::Milliseconds(10));
  web::FakeNavigationContext restore_context;
  restore_context.SetUrl(GURL("https://source.example.com/"));
  restore_context.SetIsRendererInitiated(true);
  restore_context.SetHasCommitted(true);
  precloned_web_state->OnNavigationStarted(&restore_context);
  precloned_web_state->OnNavigationFinished(&restore_context);
  precloned_web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  // Same-document navigation on the cloned tab before the prerender commits.
  FastForwardBy(base::Milliseconds(10));
  web::FakeNavigationContext same_doc_context;
  same_doc_context.SetUrl(GURL("https://source.example.com/#section"));
  same_doc_context.SetIsSameDocument(true);
  same_doc_context.SetHasCommitted(true);
  precloned_web_state->OnNavigationStarted(&same_doc_context);
  precloned_web_state->OnNavigationFinished(&same_doc_context);
  precloned_web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  // Browser-initiated prerender starts, but an uncommitted navigation finishes
  // before the prerender commits.
  FastForwardBy(base::Milliseconds(10));
  web::FakeNavigationContext prerender_start_context;
  prerender_start_context.SetUrl(url);
  prerender_start_context.SetHasCommitted(false);
  precloned_web_state->OnNavigationStarted(&prerender_start_context);
  precloned_web_state->OnNavigationFinished(&prerender_start_context);
  precloned_web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  // Promote 30ms later (60ms total) while the prerendered URL has still not
  // committed.
  FastForwardBy(base::Milliseconds(30));
  base::HistogramTester histogram_tester;
  EXPECT_TRUE(agent()->ValidatePrerender(url, transition));

  histogram_tester.ExpectUniqueSample("Prerender.PrerenderLoadComplete", false,
                                      1);
  histogram_tester.ExpectUniqueTimeSample("Prerender.PrerenderTimeSaved",
                                          base::Milliseconds(60), 1);
}

// Tests that `Prerender.PrerenderLoadComplete` and
// `Prerender.PrerenderTimeSaved` accurately reflect a completed prerender on a
// pre-cloned WebState.
TEST_F(PrerenderBrowserAgentTest,
       PreclonedWebStateRecordsMetricsWhenPrerenderCompletes) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  agent()->SetWebStatePrecloningNeeded(true);
  TestWebState* precloned_web_state =
      static_cast<TestWebState*>(agent()->precloned_web_state_for_testing());
  ASSERT_TRUE(precloned_web_state);

  FastForwardBy(base::Milliseconds(250));
  precloned_web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);

  FastForwardBy(base::Seconds(1));
  const GURL url("https://www.google.com/search?q=complete");
  const auto transition = ui::PageTransition::PAGE_TRANSITION_GENERATED;
  agent()->StartPrerender(url, web::Referrer(), transition,
                          PrerenderBrowserAgent::PrerenderPolicy::kNoDelay);

  web::FakeNavigationContext navigation_context;
  navigation_context.SetUrl(url);
  navigation_context.SetHasCommitted(true);
  precloned_web_state->OnNavigationStarted(&navigation_context);
  precloned_web_state->OnNavigationFinished(&navigation_context);
  FastForwardBy(base::Milliseconds(120));
  precloned_web_state->OnPageLoaded(web::PageLoadCompletionStatus::SUCCESS);
  FastForwardBy(base::Milliseconds(80));

  base::HistogramTester histogram_tester;
  EXPECT_TRUE(agent()->ValidatePrerender(url, transition));

  histogram_tester.ExpectUniqueSample("Prerender.PrerenderLoadComplete", true,
                                      1);
  histogram_tester.ExpectUniqueTimeSample("Prerender.PrerenderTimeSaved",
                                          base::Milliseconds(120), 1);
}

// Tests that prerendering succeeds when `ActorTabHelper` is attached in
// `kInactive`.
TEST_F(PrerenderBrowserAgentTest, StartPrerenderAllowedWhenActorInactive) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  SetActorControlState(web_state_list()->GetActiveWebState(),
                       actor::ActorControlState::kInactive);

  const GURL url("https://www.google.com/");
  const ui::PageTransition transition = ui::PAGE_TRANSITION_TYPED;
  StartPrerender(url, transition);
  EXPECT_TRUE(agent()->ValidatePrerender(url, transition));
}

// Tests that `StartPrerender` is blocked for both `kActorControlled` and
// `kUserControlled` tabs without cloning or replacing the active WebState.
TEST_F(PrerenderBrowserAgentTest,
       StartPrerenderBlockedWhenControlledByActiveActorTask) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  const GURL url("https://www.google.com/");
  const ui::PageTransition transition = ui::PAGE_TRANSITION_TYPED;

  for (actor::ActorControlState state : kControlledStates) {
    SCOPED_TRACE(state);
    TestWebState* active_web_state = ResetActiveWebState();
    const web::WebStateID original_id = active_web_state->GetUniqueIdentifier();
    SetActorControlState(active_web_state, state);

    StartPrerender(url, transition);

    EXPECT_EQ(active_web_state->clone_count(), 0);
    EXPECT_FALSE(agent()->ValidatePrerender(url, transition));
    EXPECT_EQ(web_state_list()->GetActiveWebState(), active_web_state);
    EXPECT_EQ(web_state_list()->GetActiveWebState()->GetUniqueIdentifier(),
              original_id);
  }
}

// Tests that calling `StartPrerender` for a new URL cancels an existing
// prerender without starting a new one when the active tab has become
// controlled by an actor task.
TEST_F(PrerenderBrowserAgentTest,
       StartPrerenderCancelsExistingPrerenderWhenTabBecomesControlled) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  const GURL url1("https://www.google.com/");
  const GURL url2("https://www.chromium.org/");
  const ui::PageTransition transition = ui::PAGE_TRANSITION_TYPED;

  for (actor::ActorControlState state : kControlledStates) {
    SCOPED_TRACE(state);
    TestWebState* active_web_state = ResetActiveWebState();
    SetActorControlState(active_web_state, actor::ActorControlState::kInactive);

    StartPrerender(url1, transition);
    ASSERT_EQ(active_web_state->clone_count(), 1);

    SetActorControlState(active_web_state, state);
    base::HistogramTester histogram_tester;
    StartPrerender(url2, transition);

    histogram_tester.ExpectUniqueSample("Prerender.FinalStatus",
                                        kPrerenderFinalStatusCancelled, 1);
    EXPECT_EQ(active_web_state->clone_count(), 1);

    // Returning to `kInactive` confirms the prior prerender was cancelled.
    SetActorControlState(active_web_state, actor::ActorControlState::kInactive);
    EXPECT_FALSE(agent()->ValidatePrerender(url1, transition));
  }
}

// Tests that a pending delayed prerender is cancelled and does not start if
// the tab becomes controlled by an active actor task before the delay elapses.
TEST_F(PrerenderBrowserAgentTest,
       PendingDelayedPrerenderBlockedWhenTabBecomesControlled) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  const GURL url("https://www.google.com/");
  const ui::PageTransition transition = ui::PAGE_TRANSITION_TYPED;

  for (actor::ActorControlState state : kControlledStates) {
    SCOPED_TRACE(state);
    TestWebState* active_web_state = ResetActiveWebState();
    SetActorControlState(active_web_state, actor::ActorControlState::kInactive);

    agent()->StartPrerender(
        url, web::Referrer(), transition,
        PrerenderBrowserAgent::PrerenderPolicy::kDefaultDelay);
    FastForwardBy(base::Milliseconds(100));
    ASSERT_EQ(active_web_state->clone_count(), 0);

    SetActorControlState(active_web_state, state);
    FastForwardBy(base::Milliseconds(500));

    EXPECT_EQ(active_web_state->clone_count(), 0);
    EXPECT_EQ(web_state_list()->GetActiveWebState(), active_web_state);

    // Returning to `kInactive` confirms no prerender was started when the
    // delayed timer fired.
    SetActorControlState(active_web_state, actor::ActorControlState::kInactive);
    EXPECT_FALSE(agent()->ValidatePrerender(url, transition));
  }
}

// Tests that a pending delayed prerender scheduled on an uncontrolled tab is
// aborted if the user switches to an actor-controlled tab before it starts.
TEST_F(PrerenderBrowserAgentTest,
       PendingDelayedPrerenderBlockedWhenSwitchingToControlledTab) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  TestWebState* first_web_state =
      static_cast<TestWebState*>(web_state_list()->GetActiveWebState());
  SetActorControlState(first_web_state, actor::ActorControlState::kInactive);

  const GURL url("https://www.google.com/");
  const ui::PageTransition transition = ui::PAGE_TRANSITION_TYPED;
  agent()->StartPrerender(
      url, web::Referrer(), transition,
      PrerenderBrowserAgent::PrerenderPolicy::kDefaultDelay);
  FastForwardBy(base::Milliseconds(100));

  auto controlled_web_state = std::make_unique<TestWebState>(profile());
  TestWebState* controlled_web_state_ptr = controlled_web_state.get();
  SetActorControlState(controlled_web_state_ptr,
                       actor::ActorControlState::kActorControlled);
  web_state_list()->InsertWebState(
      std::move(controlled_web_state),
      WebStateList::InsertionParams::Automatic().Activate());

  FastForwardBy(base::Milliseconds(500));

  EXPECT_EQ(first_web_state->clone_count(), 0);
  EXPECT_EQ(controlled_web_state_ptr->clone_count(), 0);
  EXPECT_FALSE(agent()->ValidatePrerender(url, transition));
  EXPECT_EQ(web_state_list()->GetActiveWebState(), controlled_web_state_ptr);
}

// Tests that `ValidatePrerender` rejects and cancels an already-running
// prerender without replacing the active WebState when the tab becomes
// controlled by an active actor task.
TEST_F(PrerenderBrowserAgentTest,
       ValidatePrerenderRejectedAndCancelledWhenTabBecomesControlled) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  const GURL url("https://www.google.com/");
  const ui::PageTransition transition = ui::PAGE_TRANSITION_TYPED;

  for (actor::ActorControlState state : kControlledStates) {
    SCOPED_TRACE(state);
    TestWebState* active_web_state = ResetActiveWebState();
    const web::WebStateID original_id = active_web_state->GetUniqueIdentifier();
    SetActorControlState(active_web_state, actor::ActorControlState::kInactive);

    // Pre-clone first so we can observe destruction of the prerender WebState.
    agent()->SetWebStatePrecloningNeeded(true);
    web::WebState* prerender_web_state =
        agent()->precloned_web_state_for_testing();
    ASSERT_TRUE(prerender_web_state);
    base::test::TestFuture<void> prerender_destroyed;
    WebStateDestroyedObserver observer(prerender_web_state,
                                       prerender_destroyed.GetCallback());

    agent()->StartPrerender(url, web::Referrer(), transition,
                            PrerenderBrowserAgent::PrerenderPolicy::kNoDelay);
    ASSERT_FALSE(prerender_destroyed.IsReady());
    ASSERT_EQ(url, prerender_web_state->GetVisibleURL());

    SetActorControlState(active_web_state, state);

    base::HistogramTester histogram_tester;
    EXPECT_FALSE(agent()->ValidatePrerender(url, transition));
    EXPECT_TRUE(prerender_destroyed.IsReady());
    EXPECT_EQ(web_state_list()->GetActiveWebState(), active_web_state);
    EXPECT_EQ(web_state_list()->GetActiveWebState()->GetUniqueIdentifier(),
              original_id);
    histogram_tester.ExpectUniqueSample("Prerender.FinalStatus",
                                        kPrerenderFinalStatusCancelled, 1);

    // Ensure the 500ms auto-reprepare task scheduled by `GetWebStateToUse()`
    // does not pre-clone the tab while it remains controlled.
    FastForwardBy(base::Milliseconds(500));
    EXPECT_EQ(agent()->precloned_web_state_for_testing(), nullptr);

    // Verify the stale prerender does not linger once control returns to
    // `kInactive`.
    SetActorControlState(active_web_state, actor::ActorControlState::kInactive);
    EXPECT_FALSE(agent()->ValidatePrerender(url, transition));

    agent()->SetWebStatePrecloningNeeded(false);
  }
}

// Tests that WebState pre-cloning and synchronous `kNoDelay` prerendering are
// blocked for both `kActorControlled` and `kUserControlled` tabs.
TEST_F(PrerenderBrowserAgentTest,
       PrecloningAndNoDelayBlockedWhenControlledByActiveActorTask) {
  PrerenderEnabledOnWiFiAndCellular();
  SimulateWiFiConnection();

  const GURL url("https://www.google.com/search?q=immediate");
  const ui::PageTransition transition = ui::PAGE_TRANSITION_GENERATED;

  for (actor::ActorControlState state : kControlledStates) {
    SCOPED_TRACE(state);
    TestWebState* active_web_state = ResetActiveWebState();
    SetActorControlState(active_web_state, state);

    // Pre-cloning is skipped when already controlled.
    agent()->SetWebStatePrecloningNeeded(true);
    EXPECT_EQ(agent()->precloned_web_state_for_testing(), nullptr);
    EXPECT_EQ(active_web_state->clone_count(), 0);

    // If a pre-cloned WebState was created while `kInactive` and the tab then
    // becomes controlled, `kNoDelay` must not start synchronously or load
    // `url` into the pre-cloned WebState.
    SetActorControlState(active_web_state, actor::ActorControlState::kInactive);
    agent()->SetWebStatePrecloningNeeded(true);
    web::WebState* precloned_web_state =
        agent()->precloned_web_state_for_testing();
    ASSERT_NE(precloned_web_state, nullptr);
    ASSERT_EQ(active_web_state->clone_count(), 1);

    SetActorControlState(active_web_state, state);
    agent()->StartPrerender(url, web::Referrer(), transition,
                            PrerenderBrowserAgent::PrerenderPolicy::kNoDelay);

    EXPECT_NE(precloned_web_state->GetVisibleURL(), url);
    EXPECT_EQ(active_web_state->clone_count(), 1);
    EXPECT_FALSE(agent()->ValidatePrerender(url, transition));
    EXPECT_EQ(web_state_list()->GetActiveWebState(), active_web_state);

    // Re-requesting pre-cloning while controlled clears the stale pre-cloned
    // WebState without cloning again.
    agent()->SetWebStatePrecloningNeeded(true);
    EXPECT_EQ(agent()->precloned_web_state_for_testing(), nullptr);
    EXPECT_EQ(active_web_state->clone_count(), 1);

    agent()->SetWebStatePrecloningNeeded(false);
  }
}
