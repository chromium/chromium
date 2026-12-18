// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/host/glic_web_contents_manager_impl.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "base/command_line.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock.h"
#include "base/test/bind.h"
#include "base/test/gmock_expected_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "base/thread_annotations.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/glic/actor/glic_actor_task_manager.h"
#include "chrome/browser/glic/gemini_enterprise/geic_enabling.h"
#include "chrome/browser/glic/glic_enums.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic_web_contents_warming_pool.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_provider.h"
#include "chrome/browser/glic/public/glic_provider_latch.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_tab_added_waiter.h"
#include "chrome/browser/glic/test_support/initiator_capturing_navigation_observer.h"
#include "chrome/browser/glic/test_support/structured_metrics_test_util.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_switches.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/base/browser_created_waiter.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/metrics/structured/buildflags/buildflags.h"
#include "components/metrics/structured/structured_events.h"
#include "components/metrics/structured/test/test_structured_metrics_recorder.h"
#include "components/optimization_guide/core/feature_registry/feature_registration.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/no_renderer_crashes_assertion.h"
#include "content/public/test/test_navigation_observer.h"
#include "content/public/test/test_navigation_throttle.h"
#include "content/public/test/test_navigation_throttle_inserter.h"
#include "net/base/net_errors.h"
#include "net/dns/mock_host_resolver.h"
#include "net/http/http_status_code.h"
#include "net/test/embedded_test_server/http_request.h"
#include "net/test/embedded_test_server/http_response.h"
#include "services/network/public/cpp/network_switches.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "url/gurl.h"
#include "url/origin.h"

#if !BUILDFLAG(IS_ANDROID)
#include "chrome/browser/glic/widget/glic_floating_ui.h"
#endif

namespace glic {

namespace {

#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
using StructuredErrorReason =
    metrics::structured::events::v2::glic::GlicClientLoadErrorReason;

std::vector<StructuredErrorReason> GetRecordedClientLoadErrors(
    metrics::structured::TestStructuredMetricsRecorder& recorder) {
  std::vector<StructuredErrorReason> reasons;
  const std::string expected_name =
      metrics::structured::events::v2::glic::ClientLoadError().event_name();
  for (const auto& event : recorder.GetEvents()) {
    if (event.event_name() == expected_name) {
      reasons.push_back(static_cast<StructuredErrorReason>(
          event.metric_values().at("Reason").value.GetInt()));
    }
  }
  return reasons;
}

std::vector<std::optional<int64_t>> GetRecordedClientLoadErrorIntMetrics(
    metrics::structured::TestStructuredMetricsRecorder& recorder,
    std::string_view metric_name) {
  std::vector<std::optional<int64_t>> values;
  const std::string expected_name =
      metrics::structured::events::v2::glic::ClientLoadError().event_name();
  for (const auto& event : recorder.GetEvents()) {
    if (event.event_name() == expected_name) {
      values.push_back(GetIntMetric(event, metric_name));
    }
  }
  return values;
}
#endif  // BUILDFLAG(STRUCTURED_METRICS_ENABLED)

// Serves /sorry/ like the production sorry server: the CAPTCHA challenge
// document is an HTTP 429 response with a body. `/sorry/empty` is a bodiless
// 429, which commits as an error page instead of a challenge document, and
// `/sorry/forbidden` is a 403 with a body, which is not a challenge.
std::unique_ptr<net::test_server::HttpResponse> SorryPageRequestHandler(
    const net::test_server::HttpRequest& request) {
  if (request.method != net::test_server::METHOD_GET ||
      !base::StartsWith(request.relative_url, "/sorry/")) {
    return nullptr;
  }
  auto result = std::make_unique<net::test_server::BasicHttpResponse>();
  result->set_code(net::HTTP_TOO_MANY_REQUESTS);
  if (request.relative_url == "/sorry/empty") {
    return result;
  }
  if (request.relative_url == "/sorry/forbidden") {
    result->set_code(net::HTTP_FORBIDDEN);
  }
  result->set_content_type("text/html");
  result->set_content("<html><body>Sorry CAPTCHA</body></html>");
  return result;
}
GlicWebContentsManagerImpl* GetContentsManager(GlicInstanceImpl* instance) {
  if (!instance) {
    return nullptr;
  }
  return static_cast<GlicWebContentsManagerImpl*>(
      instance->host().contents_manager());
}

void SetDisabledByAdmin(Profile* profile, bool disabled) {
  profile->GetPrefs()->SetInteger(
      optimization_guide::prefs::kGeminiSettings,
      std::to_underlying(
          disabled
              ? optimization_guide::prefs::GeminiSettingsPolicyState::kDisabled
              : optimization_guide::prefs::GeminiSettingsPolicyState::
                    kEnabled));
}

testing::AssertionResult WaitForOverlayElementVisible(
    content::WebContents* overlay_contents,
    std::string_view query_selector) {
  if (!overlay_contents) {
    return testing::AssertionFailure() << "overlay_contents is null";
  }
  if (!content::WaitForLoadStop(overlay_contents)) {
    return testing::AssertionFailure() << "WaitForLoadStop failed";
  }
  const content::EvalJsResult result = content::EvalJs(
      overlay_contents, base::StringPrintf(
                            R"js(
        (async () => {
          const start = Date.now();
          while (Date.now() - start <= 10000) {
            const el = document.querySelector('%s');
            if (el && !el.hidden && !el.closest('.panel')?.hidden) {
              return true;
            }
            await new Promise(r => setTimeout(r, 50));
          }
          return false;
        })()
      )js",
                            std::string(query_selector).c_str()));
  if (!result.is_ok()) {
    return testing::AssertionFailure() << result.ExtractError();
  }
  if (!result.ExtractBool()) {
    return testing::AssertionFailure()
           << "Timed out waiting for visible overlay element "
           << query_selector;
  }
  return testing::AssertionSuccess();
}

void ClickOverlayElement(content::WebContents* overlay_contents,
                         std::string_view query_selector) {
  ASSERT_TRUE(WaitForOverlayElementVisible(overlay_contents, query_selector));
  content::ExecuteScriptAsync(
      overlay_contents,
      base::StringPrintf("document.querySelector('%s').click();",
                         std::string(query_selector).c_str()));
}

class TestHostObserver : public Host::Observer {
 public:
  explicit TestHostObserver(Host& host) { observation_.Observe(&host); }

  void ClientLoadErrorOccurred(const ClientLoadError& error) override {
    reasons_.push_back(error.reason);
    ++error_count_;
  }
  void PanelUserInteraction() override { ++panel_interaction_count_; }

  void WebClientStateChanged(mojom::WebClientState state) override {
    if (on_web_client_state_changed_) {
      on_web_client_state_changed_.Run(state);
    }
  }

  void SetOnWebClientStateChanged(
      base::RepeatingCallback<void(mojom::WebClientState)> callback) {
    on_web_client_state_changed_ = std::move(callback);
  }

  std::optional<ClientLoadErrorReason> last_error_reason() const {
    return reasons_.empty() ? std::nullopt
                            : std::make_optional(reasons_.back());
  }
  int error_count() const { return error_count_; }
  int panel_interaction_count() const { return panel_interaction_count_; }

  const std::vector<ClientLoadErrorReason>& reasons() const { return reasons_; }

 private:
  base::ScopedObservation<Host, Host::Observer> observation_{this};
  std::vector<ClientLoadErrorReason> reasons_;
  int error_count_ = 0;
  int panel_interaction_count_ = 0;
  base::RepeatingCallback<void(mojom::WebClientState)>
      on_web_client_state_changed_;
};
}  // namespace

class GlicWebContentsManagerImplBrowserTest : public GlicBrowserTest {
 public:
  GlicWebContentsManagerImplBrowserTest() {
    // Disable background warming backfill so tests asserting exact guest load
    // counts or hanging reloads do not race with a refilled warmed container.
    warming_feature_list_.InitWithFeaturesAndParameters(
        /*enabled_features=*/
        {{features::kGlicWebContentsWarming,
          {{features::kGlicWebContentsWarmingDelay.name, "7d"}}}},
        /*disabled_features=*/{});
    // Must be configured before `GlicBrowserTest::SetUpCommandLine()` binds the
    // HTTPS test server.
    embedded_https_test_server().SetCertHostnames(
        {"login.corp.google.com", "b.com", "127.0.0.1"});
    embedded_https_test_server().RegisterRequestHandler(
        base::BindRepeating(&SorryPageRequestHandler));
  }

  void SetUpOnMainThread() override {
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        [](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (request.relative_url == "/_up/500") {
            auto http_response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            http_response->set_code(net::HTTP_INTERNAL_SERVER_ERROR);
            http_response->set_content_type("text/html");
            http_response->set_content(
                "<html><body>500 Login Error</body></html>");
            return http_response;
          }
          if (request.relative_url == "/_up" ||
              request.relative_url.starts_with("/_up/")) {
            auto http_response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            http_response->set_code(net::HTTP_OK);
            http_response->set_content_type("text/html");
            http_response->set_content("<html><body>Proxy Auth</body></html>");
            return http_response;
          }
          if (request.relative_url == "/status/404") {
            auto http_response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            http_response->set_code(net::HTTP_NOT_FOUND);
            http_response->set_content_type("text/html");
            http_response->set_content(
                "<html><body>404 Not Found</body></html>");
            return http_response;
          }
          if (request.relative_url == "/status/500") {
            auto http_response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            http_response->set_code(net::HTTP_INTERNAL_SERVER_ERROR);
            http_response->set_content_type("text/html");
            http_response->set_content(
                "<html><body>500 Internal Error</body></html>");
            return http_response;
          }
          if (request.relative_url == "/status/500-empty") {
            auto http_response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            http_response->set_code(net::HTTP_INTERNAL_SERVER_ERROR);
            return http_response;
          }
          if (request.relative_url == "/timeout/204") {
            auto http_response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            http_response->set_code(net::HTTP_NO_CONTENT);
            return http_response;
          }
          if (request.relative_url == "/timeout/hung") {
            return std::make_unique<net::test_server::HungResponse>();
          }
          if (request.relative_url == "/timeout/hung-subresource") {
            auto http_response =
                std::make_unique<net::test_server::BasicHttpResponse>();
            http_response->set_code(net::HTTP_OK);
            http_response->set_content_type("text/html");
            http_response->set_content(
                "<html><body><img src='/timeout/hung'></body></html>");
            return http_response;
          }
          return nullptr;
        }));
    embedded_https_test_server().ServeFilesFromSourceDirectory(
        "chrome/test/data");
    GlicBrowserTest::SetUpOnMainThread();
    host_resolver()->AddRule("login.corp.google.com", "127.0.0.1");
    host_resolver()->AddRule("b.com", "127.0.0.1");
  }

 private:
  base::test::ScopedFeatureList warming_feature_list_;
};

// Test fixture specifically for tests that interact with the overlay WebUI
// (error panels and loading panel). Uses a static page without Glic client
// scripts so the guest does not bootstrap into a client and trigger premature
// overlay deletion while the test interacts with the overlay.
class GlicWebContentsManagerOverlayBrowserTest
    : public GlicWebContentsManagerImplBrowserTest {
 public:
  GlicWebContentsManagerOverlayBrowserTest() {
    // Disable kGlicSsr and kGlicFreSsr so the static page's onload does not
    // dismiss the loading panel / native placeholder while tests inspect
    // overlay state.
    ssr_feature_list_.InitWithFeatures(
        {}, {features::kGlicSsr, features::kGlicFreSsr});
    // Setting a static HTML page prevents the guest from bootstrapping a
    // GlicWebClient, avoiding race conditions where the guest loads quickly
    // and prematurely dismisses the loading panel or deletes the overlay.
    SetGlicPagePath("/title1.html");
  }

 private:
  base::test::ScopedFeatureList ssr_feature_list_;
};

// For tests of the WebUI loading panel, which the native loading placeholder
// replaces.
class GlicWebContentsManagerWebUiLoaderOverlayBrowserTest
    : public GlicWebContentsManagerOverlayBrowserTest {
 public:
  GlicWebContentsManagerWebUiLoaderOverlayBrowserTest() {
    placeholder_feature_list_.InitAndDisableFeature(
        features::kGlicNativeLoadingPlaceholder);
  }

 private:
  base::test::ScopedFeatureList placeholder_feature_list_;
};

// Runs `Base` tests with the native loading placeholder disabled (the overlay
// shows the WebUI loading panel) and enabled (the overlay is only created once
// an error or another state needs it).
template <typename Base>
class WithNativePlaceholderParam : public Base,
                                   public testing::WithParamInterface<bool> {
 public:
  WithNativePlaceholderParam() {
    placeholder_feature_list_.InitWithFeatureState(
        features::kGlicNativeLoadingPlaceholder, GetParam());
  }

 protected:
  // The display state of a visible panel while the guest is loading.
  static GlicWebContentsManagerImpl::DisplayState LoadingDisplayState() {
    return GetParam()
               ? GlicWebContentsManagerImpl::DisplayState::kShowingNativeLoading
               : GlicWebContentsManagerImpl::DisplayState::kShowingOverlay;
  }

 private:
  base::test::ScopedFeatureList placeholder_feature_list_;
};

namespace {
std::string NativePlaceholderParamName(
    const testing::TestParamInfo<bool>& info) {
  return info.param ? "NativePlaceholder" : "WebUiLoader";
}
}  // namespace

using GlicWebContentsManagerImplParamBrowserTest =
    WithNativePlaceholderParam<GlicWebContentsManagerImplBrowserTest>;
INSTANTIATE_TEST_SUITE_P(,
                         GlicWebContentsManagerImplParamBrowserTest,
                         testing::Bool(),
                         &NativePlaceholderParamName);

using GlicWebContentsManagerOverlayParamBrowserTest =
    WithNativePlaceholderParam<GlicWebContentsManagerOverlayBrowserTest>;
INSTANTIATE_TEST_SUITE_P(,
                         GlicWebContentsManagerOverlayParamBrowserTest,
                         testing::Bool(),
                         &NativePlaceholderParamName);

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       IneligibleAccountHelpOpensTab) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/false);
  GlicTestTabAddedWaiter waiter(GetProfile());
  manager.GetOverlayPageHandlerForTesting()->OnIneligibleAccountHelpClicked();

  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(new_tab->GetContents()->GetVisibleURL(),
            GURL(features::kGlicIneligibleAccountHelpUrl.Get()));
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       LocationMismatchHelpOpensTab) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/false);
  GlicTestTabAddedWaiter waiter(GetProfile());
  manager.GetOverlayPageHandlerForTesting()->OnLocationMismatchHelpClicked();

  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(new_tab->GetContents()->GetVisibleURL(),
            GURL(features::kGlicLocationMismatchHelpUrl.Get()));
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       DisabledByAdminLinkOpensTabAndRecordsMetric) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/false);
  base::UserActionTester user_action_tester;
  GlicTestTabAddedWaiter waiter(GetProfile());
  manager.GetOverlayPageHandlerForTesting()->OnDisabledByAdminLinkClicked();

  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(new_tab->GetContents()->GetVisibleURL(),
            GURL(features::kGlicCaaLinkUrl.Get()));
  EXPECT_EQ(
      user_action_tester.GetActionCount("Glic.DisabledByAdminPanelLinkClicked"),
      1);
}

#if BUILDFLAG(STRUCTURED_METRICS_ENABLED)
// Several of these paths render the same generic error panel, so the panel
// type alone cannot tell them apart. Each one must report its own cause.
IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerOverlayBrowserTest,
                       ErrorPathsReportDistinctCauses) {
  metrics::structured::TestStructuredMetricsRecorder recorder;
  recorder.Initialize();

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_THAT(GetRecordedClientLoadErrors(recorder), testing::IsEmpty());

  // An error occurring while warming (before AttachToHost) is stashed and
  // logged once attached.
  {
    GlicWebContentsManagerImpl warming_manager(GetProfile(),
                                               &service()->enabling(),
                                               /*initially_hidden=*/true);
    warming_manager.guest_contents_manager()
        .HandleGuestNavigationOutcomeForTesting({
            .url = GURL("https://example.com/"),
            .is_api_allowed = true,
            .page_type = mojom::GuestPageType::kLoadError,
            .net_error = net::ERR_NAME_NOT_RESOLVED,
        });
    EXPECT_THAT(GetRecordedClientLoadErrors(recorder), testing::IsEmpty());
    warming_manager.AttachToHost(&instance->host());
    EXPECT_THAT(GetRecordedClientLoadErrors(recorder),
                testing::ElementsAre(StructuredErrorReason::GUEST_LOAD_FAILED));
    EXPECT_THAT(GetRecordedClientLoadErrorIntMetrics(recorder, "NetError"),
                testing::ElementsAre(std::optional<int64_t>(
                    -static_cast<int>(net::ERR_NAME_NOT_RESOLVED))));
    EXPECT_THAT(
        GetRecordedClientLoadErrorIntMetrics(recorder, "HttpResponseCode"),
        testing::ElementsAre(std::nullopt));
  }

  // An HTTP status code from a failure while warming is likewise preserved
  // until AttachToHost.
  {
    GlicWebContentsManagerImpl warming_http_manager(GetProfile(),
                                                    &service()->enabling(),
                                                    /*initially_hidden=*/true);
    warming_http_manager.guest_contents_manager()
        .HandleGuestNavigationOutcomeForTesting({
            .url = GURL("https://example.com/"),
            .is_api_allowed = true,
            .page_type = mojom::GuestPageType::kHttpClientError,
            .http_response_code = 403,
        });
    warming_http_manager.AttachToHost(&instance->host());
    EXPECT_THAT(
        GetRecordedClientLoadErrors(recorder),
        testing::ElementsAre(StructuredErrorReason::GUEST_LOAD_FAILED,
                             StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR));
    EXPECT_THAT(
        GetRecordedClientLoadErrorIntMetrics(recorder, "HttpResponseCode"),
        testing::ElementsAre(std::nullopt, std::optional<int64_t>(403)));
  }

  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kError);
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(StructuredErrorReason::GUEST_LOAD_FAILED,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::CLIENT_ERROR));

  manager->guest_contents_manager().SetGuestError(
      mojom::ErrorPanelType::kError,
      {.reason = GlicGuestContentsManager::ReasonForGuestProcessGoneForTesting(
           base::TERMINATION_STATUS_PROCESS_CRASHED)});
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(StructuredErrorReason::GUEST_LOAD_FAILED,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::CLIENT_ERROR,
                           StructuredErrorReason::GUEST_PROCESS_CRASHED));

  manager->guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://example.com/"),
      .is_api_allowed = true,
      .page_type = mojom::GuestPageType::kLogin,
      .http_response_code = 200,
  });
  // A web login page is shown to the user directly rather than as an error, so
  // it is not reported.
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(StructuredErrorReason::GUEST_LOAD_FAILED,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::CLIENT_ERROR,
                           StructuredErrorReason::GUEST_PROCESS_CRASHED));

  manager->guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://example.com/"),
      .is_api_allowed = false,
      .page_type = mojom::GuestPageType::kSecurityInterstitial,
      .net_error = net::ERR_CERT_COMMON_NAME_INVALID,
  });
  // A security interstitial page is shown to the user directly rather than as
  // an error, so it is not reported.
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(StructuredErrorReason::GUEST_LOAD_FAILED,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::CLIENT_ERROR,
                           StructuredErrorReason::GUEST_PROCESS_CRASHED));

  manager->guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://example.com/"),
      .is_api_allowed = true,
      .page_type = mojom::GuestPageType::kDisabledByAdmin,
  });
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(StructuredErrorReason::GUEST_LOAD_FAILED,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::CLIENT_ERROR,
                           StructuredErrorReason::GUEST_PROCESS_CRASHED,
                           StructuredErrorReason::DISABLED_BY_ADMIN));
  EXPECT_THAT(
      GetRecordedClientLoadErrorIntMetrics(recorder, "NetError"),
      testing::ElementsAre(
          std::optional<int64_t>(-static_cast<int>(net::ERR_NAME_NOT_RESOLVED)),
          std::nullopt, std::nullopt, std::nullopt, std::nullopt));
  EXPECT_THAT(
      GetRecordedClientLoadErrorIntMetrics(recorder, "HttpResponseCode"),
      testing::ElementsAre(std::nullopt, std::optional<int64_t>(403),
                           std::nullopt, std::nullopt, std::nullopt));

  // A transient error does not replace a policy error, so it is not reported.
  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kError);
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(StructuredErrorReason::GUEST_LOAD_FAILED,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::CLIENT_ERROR,
                           StructuredErrorReason::GUEST_PROCESS_CRASHED,
                           StructuredErrorReason::DISABLED_BY_ADMIN));
}

// The ways a guest can fail to come up all show the generic error panel but
// are reported apart: offline, another network error page, HTTP 4xx/5xx status
// responses, a navigation blocked for its origin, and a page on an origin the
// Glic API is not allowed on.
IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerOverlayBrowserTest,
                       GuestFailuresReportDistinctCauses) {
  metrics::structured::TestStructuredMetricsRecorder recorder;
  recorder.Initialize();

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  auto navigate_with_net_error = [&](net::Error net_error) {
    content::TestNavigationThrottleInserter throttle_inserter(
        manager->guest_contents(),
        base::BindLambdaForTesting(
            [net_error](content::NavigationThrottleRegistry& registry) {
              auto throttle =
                  std::make_unique<content::TestNavigationThrottle>(registry);
              throttle->SetResponse(
                  content::TestNavigationThrottle::WILL_START_REQUEST,
                  content::TestNavigationThrottle::SYNCHRONOUS,
                  content::NavigationThrottle::ThrottleCheckResult(
                      content::NavigationThrottle::CANCEL, net_error));
              registry.AddThrottle(std::move(throttle));
            }));
    EXPECT_FALSE(content::NavigateToURL(
        manager->guest_contents(),
        embedded_https_test_server().GetURL("/title1.html")));
  };

  navigate_with_net_error(net::ERR_INTERNET_DISCONNECTED);
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kError);
  EXPECT_THAT(GetRecordedClientLoadErrors(recorder),
              testing::ElementsAre(StructuredErrorReason::OFFLINE));

  manager->ClearErrorState();
  navigate_with_net_error(net::ERR_CONNECTION_RESET);
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kError);
  EXPECT_THAT(GetRecordedClientLoadErrors(recorder),
              testing::ElementsAre(StructuredErrorReason::OFFLINE,
                                   StructuredErrorReason::GUEST_LOAD_FAILED));

  manager->ClearErrorState();
  ASSERT_TRUE(content::NavigateToURL(
      manager->guest_contents(),
      embedded_https_test_server().GetURL("/status/404")));
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kError);
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(StructuredErrorReason::OFFLINE,
                           StructuredErrorReason::GUEST_LOAD_FAILED,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR));

  // An empty-body 404 is converted into an error page by
  // HttpErrorNavigationThrottle (ERR_HTTP_RESPONSE_CODE_FAILURE) and must also
  // be reported as GUEST_HTTP_CLIENT_ERROR rather than GUEST_LOAD_FAILED.
  manager->ClearErrorState();
  EXPECT_FALSE(content::NavigateToURL(
      manager->guest_contents(),
      embedded_https_test_server().GetURL("/nonexistent-404")));
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kError);
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(StructuredErrorReason::OFFLINE,
                           StructuredErrorReason::GUEST_LOAD_FAILED,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR));

  manager->ClearErrorState();
  ASSERT_TRUE(content::NavigateToURL(
      manager->guest_contents(),
      embedded_https_test_server().GetURL("/status/500")));
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kError);
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(StructuredErrorReason::OFFLINE,
                           StructuredErrorReason::GUEST_LOAD_FAILED,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::GUEST_HTTP_SERVER_ERROR));

  // An empty-body 500 is also reported as GUEST_HTTP_SERVER_ERROR.
  manager->ClearErrorState();
  EXPECT_FALSE(content::NavigateToURL(
      manager->guest_contents(),
      embedded_https_test_server().GetURL("/status/500-empty")));
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kError);
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(StructuredErrorReason::OFFLINE,
                           StructuredErrorReason::GUEST_LOAD_FAILED,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::GUEST_HTTP_SERVER_ERROR,
                           StructuredErrorReason::GUEST_HTTP_SERVER_ERROR));

  // An HTTP 500 with a body on a kLogin URL (/_up/...) must also report
  // GUEST_HTTP_SERVER_ERROR rather than staying in kLogin.
  manager->ClearErrorState();
  ASSERT_TRUE(content::NavigateToURL(
      manager->guest_contents(),
      embedded_https_test_server().GetURL("127.0.0.1", "/_up/500")));
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kError);
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(StructuredErrorReason::OFFLINE,
                           StructuredErrorReason::GUEST_LOAD_FAILED,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::GUEST_HTTP_SERVER_ERROR,
                           StructuredErrorReason::GUEST_HTTP_SERVER_ERROR,
                           StructuredErrorReason::GUEST_HTTP_SERVER_ERROR));

  manager->guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .is_api_allowed = false,
      .page_type = mojom::GuestPageType::kOriginBlocked,
  });
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kError);
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(StructuredErrorReason::OFFLINE,
                           StructuredErrorReason::GUEST_LOAD_FAILED,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                           StructuredErrorReason::GUEST_HTTP_SERVER_ERROR,
                           StructuredErrorReason::GUEST_HTTP_SERVER_ERROR,
                           StructuredErrorReason::GUEST_HTTP_SERVER_ERROR,
                           StructuredErrorReason::GUEST_ORIGIN_BLOCKED));

  // The blocked URL selects a more specific reason (see
  // `GetGuestOriginBlockedReason()`).
  manager->ClearErrorState();
  manager->guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .url = GURL("about:blank"),
      .is_api_allowed = false,
      .page_type = mojom::GuestPageType::kOriginBlocked,
  });
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kError);

  manager->ClearErrorState();
  manager->guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://enterprise.gemini.google.com/side-panel"),
      .is_api_allowed = false,
      .page_type = mojom::GuestPageType::kOriginBlocked,
  });
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kError);

  manager->guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .url = GURL("https://example.com/"),
      .is_api_allowed = false,
      .page_type = mojom::GuestPageType::kRegular,
      .http_response_code = 200,
  });
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kError);
  EXPECT_THAT(GetRecordedClientLoadErrors(recorder),
              testing::ElementsAre(
                  StructuredErrorReason::OFFLINE,
                  StructuredErrorReason::GUEST_LOAD_FAILED,
                  StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                  StructuredErrorReason::GUEST_HTTP_CLIENT_ERROR,
                  StructuredErrorReason::GUEST_HTTP_SERVER_ERROR,
                  StructuredErrorReason::GUEST_HTTP_SERVER_ERROR,
                  StructuredErrorReason::GUEST_HTTP_SERVER_ERROR,
                  StructuredErrorReason::GUEST_ORIGIN_BLOCKED,
                  StructuredErrorReason::GUEST_ORIGIN_BLOCKED_NON_HTTP,
                  StructuredErrorReason::GUEST_ORIGIN_BLOCKED_GOOGLE_DOMAIN,
                  StructuredErrorReason::GUEST_API_NOT_ALLOWED));
  EXPECT_THAT(
      GetRecordedClientLoadErrorIntMetrics(recorder, "NetError"),
      testing::ElementsAre(
          std::optional<int64_t>(
              -static_cast<int>(net::ERR_INTERNET_DISCONNECTED)),
          std::optional<int64_t>(-static_cast<int>(net::ERR_CONNECTION_RESET)),
          std::nullopt,
          std::optional<int64_t>(
              -static_cast<int>(net::ERR_HTTP_RESPONSE_CODE_FAILURE)),
          std::nullopt,
          std::optional<int64_t>(
              -static_cast<int>(net::ERR_HTTP_RESPONSE_CODE_FAILURE)),
          std::nullopt, std::nullopt, std::nullopt, std::nullopt,
          std::nullopt));
  EXPECT_THAT(
      GetRecordedClientLoadErrorIntMetrics(recorder, "HttpResponseCode"),
      testing::ElementsAre(
          std::nullopt, std::nullopt, std::optional<int64_t>(404),
          std::optional<int64_t>(404), std::optional<int64_t>(500),
          std::optional<int64_t>(500), std::optional<int64_t>(500),
          std::nullopt, std::nullopt, std::nullopt, std::nullopt));
  EXPECT_THAT(
      GetRecordedClientLoadErrorIntMetrics(recorder, "BlockedGoogleDomain"),
      testing::ElementsAre(
          std::nullopt, std::nullopt, std::nullopt, std::nullopt, std::nullopt,
          std::nullopt, std::nullopt, std::nullopt, std::nullopt,
          std::optional<int64_t>(static_cast<int>(
              metrics::structured::events::v2::glic::GlicBlockedGoogleDomain::
                  GEMINI_ENTERPRISE_HOST)),
          std::nullopt));
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerOverlayBrowserTest,
                       LoadingTimeoutStagesReportDistinctCauses) {
  metrics::structured::TestStructuredMetricsRecorder recorder;
  recorder.Initialize();

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  // 1. Committed regular page that completed onload without connecting a web
  // client.
  ASSERT_TRUE(manager->loading_timer_for_testing().IsRunning());
  manager->loading_timer_for_testing().FireNow();
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kClientLoadTimeoutAfterOnload);
  EXPECT_THAT(GetRecordedClientLoadErrors(recorder),
              testing::ElementsAre(
                  StructuredErrorReason::CLIENT_LOAD_TIMEOUT_AFTER_ONLOAD));

  // 2. Primary-main-frame navigation still in progress (both visible and while
  // hidden, where OnLoadingTimeout() stops the guest navigation).
  const GURL title_url = embedded_https_test_server().GetURL("/title1.html");
  {
    manager->ClearErrorState();
    content::TestNavigationManager in_progress_nav(manager->guest_contents(),
                                                   title_url);
    manager->guest_contents()->GetController().LoadURLWithParams(
        content::NavigationController::LoadURLParams(title_url));
    ASSERT_TRUE(in_progress_nav.WaitForRequestStart());
    ASSERT_TRUE(manager->loading_timer_for_testing().IsRunning());
    manager->loading_timer_for_testing().FireNow();
    manager->guest_contents()->Stop();
    EXPECT_EQ(instance->host().client_load_error_reason(),
              ClientLoadErrorReason::kClientLoadTimeoutNavigationInProgress);
  }
  {
    manager->ClearErrorState();
    manager->SetVisibility(content::Visibility::HIDDEN);
    content::TestNavigationManager hidden_nav(manager->guest_contents(),
                                              title_url);
    manager->guest_contents()->GetController().LoadURLWithParams(
        content::NavigationController::LoadURLParams(title_url));
    ASSERT_TRUE(hidden_nav.WaitForRequestStart());
    ASSERT_TRUE(manager->loading_timer_for_testing().IsRunning());
    manager->loading_timer_for_testing().FireNow();
    EXPECT_EQ(instance->host().client_load_error_reason(),
              ClientLoadErrorReason::kClientLoadTimeoutNavigationInProgress);
    manager->SetVisibility(content::Visibility::VISIBLE);
  }
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(
          StructuredErrorReason::CLIENT_LOAD_TIMEOUT_AFTER_ONLOAD,
          StructuredErrorReason::CLIENT_LOAD_TIMEOUT_NAVIGATION_IN_PROGRESS,
          StructuredErrorReason::CLIENT_LOAD_TIMEOUT_NAVIGATION_IN_PROGRESS));

  // 3. Primary-main-frame navigation that finished without committing (HTTP
  // 204).
  {
    manager->ClearErrorState();
    const GURL no_content_url =
        embedded_https_test_server().GetURL("/timeout/204");
    content::TestNavigationManager uncommitted_nav(manager->guest_contents(),
                                                   no_content_url);
    manager->guest_contents()->GetController().LoadURLWithParams(
        content::NavigationController::LoadURLParams(no_content_url));
    ASSERT_TRUE(uncommitted_nav.WaitForNavigationFinished());
    EXPECT_FALSE(uncommitted_nav.was_committed());
    EXPECT_NE(
        manager->guest_contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
        no_content_url);
    ASSERT_TRUE(manager->loading_timer_for_testing().IsRunning());
    manager->loading_timer_for_testing().FireNow();
    EXPECT_EQ(instance->host().client_load_error_reason(),
              ClientLoadErrorReason::kClientLoadTimeoutNavigationNotCommitted);
  }
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(
          StructuredErrorReason::CLIENT_LOAD_TIMEOUT_AFTER_ONLOAD,
          StructuredErrorReason::CLIENT_LOAD_TIMEOUT_NAVIGATION_IN_PROGRESS,
          StructuredErrorReason::CLIENT_LOAD_TIMEOUT_NAVIGATION_IN_PROGRESS,
          StructuredErrorReason::CLIENT_LOAD_TIMEOUT_NAVIGATION_NOT_COMMITTED));

  // 4. Committed regular page whose primary main frame has not completed onload
  // (subresource still loading).
  {
    manager->ClearErrorState();
    const GURL hung_subresource_url =
        embedded_https_test_server().GetURL("/timeout/hung-subresource");
    content::TestNavigationObserver commit_observer(manager->guest_contents());
    manager->guest_contents()->GetController().LoadURLWithParams(
        content::NavigationController::LoadURLParams(hung_subresource_url));
    commit_observer.WaitForNavigationFinished();
    ASSERT_EQ(
        manager->guest_contents()->GetPrimaryMainFrame()->GetLastCommittedURL(),
        hung_subresource_url);
    ASSERT_TRUE(manager->guest_contents()->IsLoading());
    ASSERT_TRUE(manager->loading_timer_for_testing().IsRunning());
    manager->loading_timer_for_testing().FireNow();
    manager->guest_contents()->Stop();
    EXPECT_EQ(instance->host().client_load_error_reason(),
              ClientLoadErrorReason::kClientLoadTimeoutBeforeOnload);
  }
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));
  EXPECT_THAT(
      GetRecordedClientLoadErrors(recorder),
      testing::ElementsAre(
          StructuredErrorReason::CLIENT_LOAD_TIMEOUT_AFTER_ONLOAD,
          StructuredErrorReason::CLIENT_LOAD_TIMEOUT_NAVIGATION_IN_PROGRESS,
          StructuredErrorReason::CLIENT_LOAD_TIMEOUT_NAVIGATION_IN_PROGRESS,
          StructuredErrorReason::CLIENT_LOAD_TIMEOUT_NAVIGATION_NOT_COMMITTED,
          StructuredErrorReason::CLIENT_LOAD_TIMEOUT_BEFORE_ONLOAD));
}
#endif  // BUILDFLAG(STRUCTURED_METRICS_ENABLED)

// An error that occurs while warming but is resolved before AttachToHost() is
// not reported, since the user never sees it.
IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerOverlayBrowserTest,
                       WarmingErrorResolvedBeforeAttachIsNotReported) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  InvalidateAccount(GetProfile());
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kSignInRequired);
  GlicWebContentsManagerImpl warming_manager(GetProfile(),
                                             &service()->enabling(),
                                             /*initially_hidden=*/true);
  ASSERT_EQ(warming_manager.error_type(), mojom::ErrorPanelType::kSignIn);

  ReauthAccount(GetProfile());
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kReady);
  ASSERT_EQ(warming_manager.error_type(), std::nullopt);

  TestHostObserver observer(instance->host());
  warming_manager.AttachToHost(&instance->host());
  EXPECT_EQ(observer.error_count(), 0);
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       OverlayNotCreatedOnWarming) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/true);
  EXPECT_NE(manager.guest_contents(), nullptr);
  EXPECT_EQ(manager.overlay_contents(), nullptr);
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       OverlayNotCreatedOnErrorDuringWarming) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/true);
  EXPECT_EQ(manager.state(),
            GlicWebContentsManagerImpl::DisplayState::kWarming);
  EXPECT_FALSE(manager.ShouldReloadOnShow());
  manager.SetErrorState(mojom::ErrorPanelType::kError,
                        {.reason = ClientLoadErrorReason::kClientError});
  EXPECT_TRUE(manager.ShouldReloadOnShow());
  EXPECT_EQ(manager.overlay_contents(), nullptr);
  EXPECT_EQ(manager.state(),
            GlicWebContentsManagerImpl::DisplayState::kWarming);

  // Deterministic error panels (like sign-in) should not trigger a reload.
  manager.SetErrorState(mojom::ErrorPanelType::kSignIn,
                        {.reason = ClientLoadErrorReason::kSignIn});
  EXPECT_FALSE(manager.ShouldReloadOnShow());

  // Becoming visible transitions to kShowingOverlay and creates overlay.
  manager.SetVisibility(content::Visibility::VISIBLE);
  EXPECT_EQ(manager.state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
  EXPECT_NE(manager.overlay_contents(), nullptr);
  EXPECT_EQ(manager.active_web_contents(), manager.overlay_contents());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerWebUiLoaderOverlayBrowserTest,
                       OverlayCreatedOnlyWhenShown) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/true);
  EXPECT_EQ(manager.state(),
            GlicWebContentsManagerImpl::DisplayState::kWarming);
  EXPECT_EQ(manager.overlay_contents(), nullptr);
  EXPECT_EQ(manager.active_web_contents(), nullptr);

  // Hidden visibility does not create the overlay.
  manager.SetVisibility(content::Visibility::HIDDEN);
  EXPECT_EQ(manager.overlay_contents(), nullptr);
  EXPECT_EQ(manager.active_web_contents(), nullptr);

  // Visible visibility creates the overlay and transitions to kShowingOverlay.
  manager.SetVisibility(content::Visibility::VISIBLE);
  EXPECT_EQ(manager.state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
  EXPECT_NE(manager.overlay_contents(), nullptr);
  EXPECT_EQ(manager.active_web_contents(), manager.overlay_contents());

  // Transitioning back to hidden starts the 100ms deletion timer.
  manager.SetVisibility(content::Visibility::HIDDEN);
  EXPECT_EQ(manager.state(),
            GlicWebContentsManagerImpl::DisplayState::kWarming);
  EXPECT_EQ(manager.active_web_contents(), nullptr);
  EXPECT_TRUE(manager.overlay_deletion_timer_for_testing().IsRunning());
  EXPECT_NE(manager.overlay_contents(), nullptr);

  // Becoming visible again cancels the deletion timer and preserves the
  // overlay.
  manager.SetVisibility(content::Visibility::VISIBLE);
  EXPECT_FALSE(manager.overlay_deletion_timer_for_testing().IsRunning());
  EXPECT_NE(manager.overlay_contents(), nullptr);
  EXPECT_EQ(manager.active_web_contents(), manager.overlay_contents());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       GuestRespectsInitiallyHidden) {
  GlicWebContentsManagerImpl hidden_manager(
      GetProfile(), &service()->enabling(), /*initially_hidden=*/true);
  ASSERT_TRUE(hidden_manager.guest_contents());
  EXPECT_EQ(hidden_manager.guest_contents()->GetVisibility(),
            content::Visibility::HIDDEN);

  GlicWebContentsManagerImpl visible_manager(
      GetProfile(), &service()->enabling(), /*initially_hidden=*/false);
  ASSERT_TRUE(visible_manager.guest_contents());
  EXPECT_EQ(visible_manager.guest_contents()->GetVisibility(),
            content::Visibility::VISIBLE);
}

// A guest navigation while attached but hidden must not force the guest
// visible when it was created hidden.
IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerOverlayParamBrowserTest,
                       GuestNavigationWhileHiddenKeepsGuestHidden) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  // Wait for a non-empty panel size (populated asynchronously after layout on
  // Android) so `ApplySizeToGuest()` doesn't early-return before reaching the
  // visibility update.
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !instance->host().instance().GetPanelSize().IsEmpty(); }));
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/true);
  ASSERT_TRUE(content::WaitForLoadStop(manager.guest_contents()));
  manager.AttachToHost(&instance->host());
  ASSERT_EQ(manager.state(),
            GlicWebContentsManagerImpl::DisplayState::kAttachedHidden);

  manager.guest_contents_manager().HandleGuestNavigationOutcomeForTesting({
      .url = manager.guest_contents()->GetLastCommittedURL(),
      .is_api_allowed = true,
      .page_type = mojom::GuestPageType::kRegular,
      .http_response_code = 200,
  });
  EXPECT_EQ(manager.guest_contents()->GetVisibility(),
            content::Visibility::HIDDEN);

  // Showing Glic makes the guest visible, along with the newly created loading
  // overlay when the native placeholder is off.
  manager.SetVisibility(content::Visibility::VISIBLE);
  ASSERT_EQ(manager.state(), LoadingDisplayState());
  EXPECT_EQ(manager.guest_contents()->GetVisibility(),
            content::Visibility::VISIBLE);
  if (!GetParam()) {
    ASSERT_TRUE(manager.overlay_contents());
    EXPECT_EQ(manager.overlay_contents()->GetVisibility(),
              content::Visibility::VISIBLE);
  }
}

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerImplParamBrowserTest,
                       GuestErrorShowsGuestAndReloadsOnShow) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/false);
  manager.SetVisibility(content::Visibility::VISIBLE);
  EXPECT_EQ(manager.state(), LoadingDisplayState());

  // Navigate guest to a /sorry/ CAPTCHA or error page.
  ASSERT_TRUE(content::NavigateToURL(
      manager.guest_contents(),
      embedded_https_test_server().GetURL("/sorry/index")));

  // Guest contents should be shown so user can view/solve the CAPTCHA.
  ASSERT_OK(
      RunUntilEqual([&]() { return manager.state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_EQ(manager.active_web_contents(), manager.guest_contents());
  EXPECT_EQ(manager.guest_state(),
            GlicWebContentsManagerImpl::GuestState::kGuestError);
  EXPECT_FALSE(manager.loading_timer_for_testing().IsRunning());
  // Should reload on next show to recover from error state.
  EXPECT_TRUE(manager.ShouldReloadOnShow());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       GuestLoginShowsGuestAndRecoversOnRegularNavigation) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  PreventDeletionOnClose(instance);

  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kReady);

  // Navigating the guest to a web login or proxy interstitial page swaps to
  // the guest WebContents in kLogin state instead of latching
  // ErrorPanelType::kSignIn.
  const GURL login_url = embedded_https_test_server().GetURL(
      "login.corp.google.com", "/title1.html");
  ASSERT_TRUE(content::NavigateToURL(manager->guest_contents(), login_url));

  EXPECT_EQ(manager->error_type(), std::nullopt);
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kLogin);
  EXPECT_FALSE(manager->loading_timer_for_testing().IsRunning());
  // Switching tabs/windows during login should not destroy the login session.
  EXPECT_FALSE(manager->ShouldReloadOnShow());

  // Completing login in the guest navigates back to the regular Glic client
  // page and reconnects the web client.
  ASSERT_TRUE(content::NavigateToURL(manager->guest_contents(),
                                     ::glic::GetGuestURL(GetProfile())));
  ASSERT_OK(WaitForGlicClient(instance));

  EXPECT_EQ(manager->error_type(), std::nullopt);
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kReady);
  EXPECT_FALSE(manager->ShouldReloadOnShow());

  // Invalidate account credentials to transition GlicEnabling to
  // ProfileReadyState::kSignInRequired. A non-transient profile sign-in
  // requirement takes precedence over background guest navigations.
  InvalidateAccount(GetProfile());
  ASSERT_EQ(manager->error_type(), mojom::ErrorPanelType::kSignIn);

  ASSERT_TRUE(content::NavigateToURL(manager->guest_contents(), login_url));
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kSignIn);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
  EXPECT_FALSE(manager->ShouldReloadOnShow());

  // Re-authenticating clears the profile sign-in requirement, which reloads
  // the guest to fetch the authenticated client page.
  ReauthAccount(GetProfile());
  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_EQ(manager->error_type(), std::nullopt);
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kReady);
  EXPECT_FALSE(manager->ShouldReloadOnShow());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       PanelOpenRetriesLoadingWhenInErrorState) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  PreventDeletionOnClose(instance);
  ASSERT_TRUE(instance->host().web_client_contents());
  base::WeakPtr<content::WebContents> initial_guest =
      instance->host().web_client_contents()->GetWeakPtr();

  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  EXPECT_FALSE(manager->ShouldReloadOnShow());

  // Normal close and re-open should not trigger a reload.
  ASSERT_OK(CloseGlicForTabAndWait(GetTabListInterface()->GetActiveTab()));
  GlicInstanceImpl* reopened_instance = nullptr;
  ASSERT_OK_AND_ASSIGN(reopened_instance, OpenGlicForActiveTab());
  EXPECT_EQ(instance, reopened_instance);
  EXPECT_EQ(initial_guest.get(), instance->host().web_client_contents());

  // Put the manager into a transient error state that requires reload on show.
  manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  manager->SetErrorState(mojom::ErrorPanelType::kOffline,
                         {.reason = ClientLoadErrorReason::kOffline});
  EXPECT_TRUE(manager->ShouldReloadOnShow());

  // Close the panel while in the error state.
  ASSERT_OK(CloseGlicForTabAndWait(GetTabListInterface()->GetActiveTab()));

  // Re-opening the panel should detect ShouldReloadOnShow() and reload the
  // host.
  ASSERT_OK_AND_ASSIGN(reopened_instance, OpenGlicForActiveTab());
  EXPECT_EQ(instance, reopened_instance);
  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_OK(
      WaitForActiveContentsVisibility(instance, content::Visibility::VISIBLE));
  EXPECT_FALSE(initial_guest);
  content::WebContents* new_guest = instance->host().web_client_contents();
  EXPECT_TRUE(new_guest);

  auto* new_manager = GetContentsManager(instance);
  ASSERT_TRUE(new_manager);
  EXPECT_FALSE(new_manager->ShouldReloadOnShow());
}

IN_PROC_BROWSER_TEST_F(
    GlicWebContentsManagerImplBrowserTest,
    ReactivatingWindowAfterBackgroundRendererKillReloadsHost) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  RegisterConversation(instance, "test_conversation");
  ASSERT_TRUE(instance->host().web_client_contents());
  base::WeakPtr<content::WebContents> initial_guest =
      instance->host().web_client_contents()->GetWeakPtr();

  // Healthy deactivation and reactivation must not reload the host.
  instance->OnEmbedderWindowActivationChanged(true);
  instance->OnEmbedderWindowActivationChanged(false);
  instance->OnEmbedderWindowActivationChanged(true);
  EXPECT_EQ(initial_guest.get(), instance->host().web_client_contents());

  // Simulate backgrounding the window/app and Android killing the background
  // renderer process.
  instance->OnEmbedderWindowActivationChanged(false);
  EXPECT_FALSE(instance->IsActive());
  {
    content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;
    content::CrashTab(initial_guest.get());
  }
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_OK(
      RunUntilEqual([&]() { return instance->host().client_load_state(); },
                    ClientLoadState::kError));
  EXPECT_TRUE(manager->ShouldReloadOnShow());
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);

  // Returning to the window/app must reload the host and restore the
  // conversation.
  instance->OnEmbedderWindowActivationChanged(true);
  EXPECT_TRUE(instance->IsActive());
  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_OK(
      WaitForActiveContentsVisibility(instance, content::Visibility::VISIBLE));
  EXPECT_FALSE(initial_guest);
  EXPECT_TRUE(instance->host().web_client_contents());
  EXPECT_EQ(instance->conversation_id(), "test_conversation");

  auto* new_manager = GetContentsManager(instance);
  ASSERT_TRUE(new_manager);
  EXPECT_FALSE(new_manager->ShouldReloadOnShow());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       ReactivatingWindowDoesNotReloadForNonTransientError) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  content::WebContents* initial_guest = manager->guest_contents();
  ASSERT_TRUE(initial_guest);

  instance->OnEmbedderWindowActivationChanged(true);
  instance->OnEmbedderWindowActivationChanged(false);
  InvalidateAccount(GetProfile());
  ASSERT_EQ(manager->error_type(), mojom::ErrorPanelType::kSignIn);
  EXPECT_FALSE(manager->ShouldReloadOnShow());

  instance->OnEmbedderWindowActivationChanged(true);
  EXPECT_EQ(GetContentsManager(instance), manager);
  EXPECT_EQ(manager->guest_contents(), initial_guest);
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kSignIn);
}

#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(
    GlicWebContentsManagerImplBrowserTest,
    ReactivatingFloatingWindowAfterBackgroundRendererKillReloadsHost) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_TRUE(instance->host().web_client_contents());
  base::WeakPtr<content::WebContents> initial_guest =
      instance->host().web_client_contents()->GetWeakPtr();

  GlicFloatingUi* floating_ui = instance->GetFloatingUiForTesting();
  ASSERT_TRUE(floating_ui);
  floating_ui->OnWidgetActivationChanged(/*widget=*/nullptr, true);
  floating_ui->OnWidgetActivationChanged(/*widget=*/nullptr, false);
  {
    content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;
    content::CrashTab(initial_guest.get());
  }
  ASSERT_OK(
      RunUntilEqual([&]() { return instance->host().client_load_state(); },
                    ClientLoadState::kError));

  floating_ui->OnWidgetActivationChanged(/*widget=*/nullptr, true);
  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_FALSE(initial_guest);
  EXPECT_TRUE(instance->host().web_client_contents());
}
#endif  // !BUILDFLAG(IS_ANDROID)

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerOverlayParamBrowserTest,
                       IneligibleAccountHelpClickOpensTab) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  manager->SetErrorState(mojom::ErrorPanelType::kIneligibleAccount,
                         {.reason = ClientLoadErrorReason::kIneligibleAccount});
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));

  GlicTestTabAddedWaiter waiter(GetProfile());
  ClickOverlayElement(manager->overlay_contents(),
                      "#ineligibleAccountHelpButton");

  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(new_tab->GetContents()->GetVisibleURL(),
            GURL(features::kGlicIneligibleAccountHelpUrl.Get()));
  EXPECT_OK(WaitForGlicClose(instance));
}

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerOverlayParamBrowserTest,
                       LocationMismatchHelpClickOpensTab) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  manager->SetErrorState(mojom::ErrorPanelType::kLocationMismatch,
                         {.reason = ClientLoadErrorReason::kLocationMismatch});
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));

  GlicTestTabAddedWaiter waiter(GetProfile());
  ClickOverlayElement(manager->overlay_contents(),
                      "#locationMismatchHelpButton");

  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(new_tab->GetContents()->GetVisibleURL(),
            GURL(features::kGlicLocationMismatchHelpUrl.Get()));
  EXPECT_OK(WaitForGlicClose(instance));
}

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerOverlayParamBrowserTest,
                       DisabledByAdminLinkClickOpensTabAndRecordsMetric) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  manager->SetErrorState(mojom::ErrorPanelType::kDisabledByAdminWithLink,
                         {.reason = ClientLoadErrorReason::kDisabledByAdmin});
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));

  base::UserActionTester user_action_tester;
  GlicTestTabAddedWaiter waiter(GetProfile());
  ClickOverlayElement(manager->overlay_contents(), "#disabledByAdminPanel a");

  tabs::TabInterface* new_tab = waiter.Wait();
  ASSERT_TRUE(new_tab);
  EXPECT_EQ(new_tab->GetContents()->GetVisibleURL(),
            GURL(features::kGlicCaaLinkUrl.Get()));
  EXPECT_EQ(
      user_action_tester.GetActionCount("Glic.DisabledByAdminPanelLinkClicked"),
      1);
  EXPECT_OK(WaitForGlicClose(instance));
}

// The loading panel's close button only exists in the WebUI loader.
IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerWebUiLoaderOverlayBrowserTest,
                       CloseButtonClickClosesPanel) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_TRUE(manager->overlay_contents());

  ClickOverlayElement(manager->overlay_contents(),
                      "#loadingPanel .close-button");
  EXPECT_OK(WaitForGlicClose(instance));
}

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerOverlayParamBrowserTest,
                       DisabledByAdminCloseButtonClickClosesPanel) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  manager->SetErrorState(mojom::ErrorPanelType::kDisabledByAdmin,
                         {.reason = ClientLoadErrorReason::kDisabledByAdmin});
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));

  ClickOverlayElement(manager->overlay_contents(),
                      "#disabledByAdminCloseButton");
  EXPECT_OK(WaitForGlicClose(instance));
}

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerOverlayParamBrowserTest,
                       RetryButtonClickTriggersReload) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  manager->SetErrorState(mojom::ErrorPanelType::kOffline,
                         {.reason = ClientLoadErrorReason::kOffline});
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kOffline));
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));

  ClickOverlayElement(manager->overlay_contents(), "#retry");
  ASSERT_OK(WaitForErrorPanelType(std::nullopt));
}

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerOverlayParamBrowserTest,
                       ShowErrorButtonClickSwapsToGuest) {
  GetProfile()->GetPrefs()->SetBoolean(prefs::kGlicShowErrorAllowed, true);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  manager->SetErrorState(mojom::ErrorPanelType::kError,
                         {.reason = ClientLoadErrorReason::kClientError});
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kError));
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));
  ASSERT_TRUE(content::WaitForLoadStop(manager->overlay_contents()));

  base::test::TestFuture<content::WebContents*> web_contents_future;
  auto subscription = manager->RegisterWebContentsChangedCallback(
      web_contents_future.GetRepeatingCallback());

  ClickOverlayElement(manager->overlay_contents(), "#showError");
  EXPECT_EQ(web_contents_future.Take(), manager->guest_contents());

  EXPECT_EQ(manager->error_type(), std::nullopt);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingGuest);
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kGuestError);
  EXPECT_TRUE(manager->ShouldReloadOnShow());
}

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerOverlayParamBrowserTest,
                       ShowErrorDisallowedWhenDisabledByAdmin) {
  GetProfile()->GetPrefs()->SetBoolean(prefs::kGlicShowErrorAllowed, true);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  SetDisabledByAdmin(GetProfile(), /*disabled=*/true);
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kDisabledByAdmin);
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kDisabledByAdmin));
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));

  // Browser-side guard: OnShowErrorClicked must not dismiss non-kError panels
  // such as kDisabledByAdmin.
  manager->GetOverlayPageHandlerForTesting()->OnShowErrorClicked();
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kDisabledByAdmin);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
}

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerOverlayParamBrowserTest,
                       ShowErrorIgnoredWhenDisallowed) {
  GetProfile()->GetPrefs()->SetBoolean(prefs::kGlicShowErrorAllowed, false);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  // The guest's commit clears transient errors, so let it finish first.
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  manager->SetErrorState(mojom::ErrorPanelType::kError,
                         {.reason = ClientLoadErrorReason::kClientError});
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kError));
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));

  // Browser-side guard: OnShowErrorClicked is a no-op when disallowed.
  manager->GetOverlayPageHandlerForTesting()->OnShowErrorClicked();
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kError);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerOverlayBrowserTest,
                       SignInRequiredShowsSignInPanelAndRecoversOnReauth) {
  // Invalidate account credentials to transition to kSignInRequired.
  InvalidateAccount(GetProfile());
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kSignInRequired);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_TRUE(manager->overlay_contents());

  // Manager must display the consumer kSignIn error panel.
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kSignIn, instance));
  ASSERT_TRUE(WaitForOverlayElementVisible(manager->overlay_contents(),
                                           "#signInPanel"));
  EXPECT_EQ(true, content::EvalJs(
                      manager->overlay_contents(),
                      "document.getElementById('geicSignInPanel').hidden"));
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_GLIC_SIGN_IN_NOTICE_HEADER),
            content::EvalJs(
                manager->overlay_contents(),
                "document.querySelector('#signInPanel .headline').textContent."
                "trim()"));

  // Clicking the "Verify it's you" button triggers the sign-in flow. Flush the
  // overlay page handler pipe so `OnSignInClicked` runs before the test exits
  // (otherwise an in-flight `OnSignInClicked` IPC arriving during browser
  // teardown can open a new browser window after `chrome::AttemptExit()`).
  ClickOverlayElement(manager->overlay_contents(), "#signInButton");
  ASSERT_TRUE(content::ExecJs(
      manager->overlay_contents(),
      "document.querySelector('glic-overlay').browserProxy.handler.$."
      "flushForTesting()"));

  // User re-authenticates.
  ReauthAccount(GetProfile());
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kReady);

  // The error state must be cleared and the manager recovers to loading state.
  ASSERT_OK(WaitForErrorPanelType(std::nullopt));
}

IN_PROC_BROWSER_TEST_P(
    GlicWebContentsManagerOverlayParamBrowserTest,
    DisabledByAdminShowsDisabledByAdminPanelAndRecoversOnEnable) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  // Disable Glic policy while open.
  SetDisabledByAdmin(GetProfile(), /*disabled=*/true);
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kDisabledByAdmin);

  // Manager must display the kDisabledByAdmin error panel.
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kDisabledByAdmin));
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));

  // Re-enable Glic policy.
  SetDisabledByAdmin(GetProfile(), /*disabled=*/false);
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kReady);

  // The error state must be cleared and the manager recovers to loading state.
  ASSERT_OK(WaitForErrorPanelType(std::nullopt));
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       DetermineOverlayStateInputs) {
  using OverlayContentsManager = GlicOverlayContentsManager;
  using GuestState = GlicWebContentsManagerImpl::GuestState;
  // Input 1: Active error state takes precedence over loading/guest readiness.
  auto error_state = OverlayContentsManager::DetermineOverlayState(
      mojom::ErrorPanelType::kSignIn, GuestState::kLoading,
      mojom::PanelStateKind::kDetached, GetProfile(),
      /*guest_main_page_loaded=*/false);
  ASSERT_TRUE(error_state && error_state->is_error());
  EXPECT_EQ(error_state->get_error(), mojom::ErrorPanelType::kSignIn);

  // Error also takes precedence even if guest is ready.
  auto error_ready_state = OverlayContentsManager::DetermineOverlayState(
      mojom::ErrorPanelType::kDisabledByAdmin, GuestState::kReady,
      mojom::PanelStateKind::kAttached, GetProfile(),
      /*guest_main_page_loaded=*/false);
  ASSERT_TRUE(error_ready_state && error_ready_state->is_error());
  EXPECT_EQ(error_ready_state->get_error(),
            mojom::ErrorPanelType::kDisabledByAdmin);

  // Input 2: Guest presentation. When guest is ready, login, or guest error,
  // returns null (no overlay needed).
  EXPECT_FALSE(OverlayContentsManager::DetermineOverlayState(
      /*error_type=*/std::nullopt, GuestState::kReady,
      mojom::PanelStateKind::kAttached, GetProfile(),
      /*guest_main_page_loaded=*/false));
  EXPECT_FALSE(OverlayContentsManager::DetermineOverlayState(
      /*error_type=*/std::nullopt, GuestState::kLogin,
      mojom::PanelStateKind::kAttached, GetProfile(),
      /*guest_main_page_loaded=*/false));
  EXPECT_FALSE(OverlayContentsManager::DetermineOverlayState(
      /*error_type=*/std::nullopt, GuestState::kSecurityInterstitial,
      mojom::PanelStateKind::kAttached, GetProfile(),
      /*guest_main_page_loaded=*/false));
  EXPECT_FALSE(OverlayContentsManager::DetermineOverlayState(
      /*error_type=*/std::nullopt, GuestState::kGuestError,
      mojom::PanelStateKind::kAttached, GetProfile(),
      /*guest_main_page_loaded=*/false));

  // Input 3: Panel state. When loading and detached, returns kFloating style.
  auto floating_state = OverlayContentsManager::DetermineOverlayState(
      /*error_type=*/std::nullopt, GuestState::kLoading,
      mojom::PanelStateKind::kDetached, GetProfile(),
      /*guest_main_page_loaded=*/false);
  ASSERT_TRUE(floating_state && floating_state->is_loading());
  EXPECT_EQ(floating_state->get_loading(), mojom::LoadingStyle::kFloating);

  // When loading and attached to side panel or unattached, returns kSidePanel
  // style.
  auto attached_state = OverlayContentsManager::DetermineOverlayState(
      /*error_type=*/std::nullopt, GuestState::kLoading,
      mojom::PanelStateKind::kAttached, GetProfile(),
      /*guest_main_page_loaded=*/false);
  ASSERT_TRUE(attached_state && attached_state->is_loading());
  EXPECT_EQ(attached_state->get_loading(), mojom::LoadingStyle::kSidePanel);

  auto unattached_state = OverlayContentsManager::DetermineOverlayState(
      /*error_type=*/std::nullopt, GuestState::kLoading,
      /*panel_state_kind=*/std::nullopt, GetProfile(),
      /*guest_main_page_loaded=*/false);
  ASSERT_TRUE(unattached_state && unattached_state->is_loading());
  EXPECT_EQ(unattached_state->get_loading(), mojom::LoadingStyle::kSidePanel);
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerOverlayBrowserTest,
                       LoadingStyleMatchesPanelState) {
  {
    // Unattached manager defaults to kSidePanel loading style.
    GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                       /*initially_hidden=*/false);
    auto overlay_state = manager.GetOverlayStateForTesting();
    ASSERT_TRUE(overlay_state && overlay_state->is_loading());
    EXPECT_EQ(overlay_state->get_loading(), mojom::LoadingStyle::kSidePanel);
    EXPECT_EQ(manager.GetLoadingStyleForTesting(),
              mojom::LoadingStyle::kSidePanel);
  }

  // Attached to an active side panel instance.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* attached_manager = GetContentsManager(instance);
  ASSERT_TRUE(attached_manager);
  auto attached_overlay_state = attached_manager->GetOverlayStateForTesting();
  ASSERT_TRUE(attached_overlay_state && attached_overlay_state->is_loading());
  EXPECT_EQ(attached_overlay_state->get_loading(),
            mojom::LoadingStyle::kSidePanel);
  EXPECT_EQ(attached_manager->GetLoadingStyleForTesting(),
            mojom::LoadingStyle::kSidePanel);

#if !BUILDFLAG(IS_ANDROID)
  // Attached to an active detached instance.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * detached_instance,
                       OpenGlicForActiveTabAndDetach());
  auto* detached_manager = GetContentsManager(detached_instance);
  ASSERT_TRUE(detached_manager);
  auto detached_overlay_state = detached_manager->GetOverlayStateForTesting();
  ASSERT_TRUE(detached_overlay_state && detached_overlay_state->is_loading());
  EXPECT_EQ(detached_overlay_state->get_loading(),
            mojom::LoadingStyle::kFloating);
  EXPECT_EQ(detached_manager->GetLoadingStyleForTesting(),
            mojom::LoadingStyle::kFloating);
#endif
}

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerImplParamBrowserTest,
                       TransientErrorClearedWhenGuestBecomesResponsive) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/false);
  manager.SetVisibility(content::Visibility::VISIBLE);
  EXPECT_EQ(manager.state(), LoadingDisplayState());

  // Set a transient error (e.g. generic failure or offline).
  manager.SetErrorState(mojom::ErrorPanelType::kError,
                        {.reason = ClientLoadErrorReason::kGuestLoadFailed});
  EXPECT_EQ(manager.error_type(), mojom::ErrorPanelType::kError);
  EXPECT_EQ(manager.state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);

  // When guest becomes responsive, stale transient error must be cleared and
  // the container swaps to the guest.
  manager.guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  EXPECT_EQ(manager.error_type(), std::nullopt);
  EXPECT_EQ(manager.guest_state(),
            GlicWebContentsManagerImpl::GuestState::kReady);
  EXPECT_EQ(manager.state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingGuest);
  EXPECT_EQ(manager.active_web_contents(), manager.guest_contents());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       PolicyErrorNotClearedWhenGuestBecomesResponsive) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/false);
  manager.SetVisibility(content::Visibility::VISIBLE);

  // Set a policy error (e.g. sign-in required).
  manager.SetErrorState(mojom::ErrorPanelType::kSignIn,
                        {.reason = ClientLoadErrorReason::kSignIn});
  EXPECT_EQ(manager.error_type(), mojom::ErrorPanelType::kSignIn);

  // Guest client connects in background; policy error must not be cleared.
  manager.guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  EXPECT_EQ(manager.error_type(), mojom::ErrorPanelType::kSignIn);
  EXPECT_EQ(manager.state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
  EXPECT_EQ(manager.active_web_contents(), manager.overlay_contents());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       TransientErrorClearedOnGuestNavigation) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/false);
  manager.SetVisibility(content::Visibility::VISIBLE);

  manager.SetErrorState(mojom::ErrorPanelType::kOffline,
                        {.reason = ClientLoadErrorReason::kOffline});
  EXPECT_EQ(manager.error_type(), mojom::ErrorPanelType::kOffline);

  // Starting a new guest navigation clears the transient error and displays
  // loading.
  manager.guest_contents_manager().Load();
  EXPECT_EQ(manager.error_type(), std::nullopt);
  auto overlay_state = manager.GetOverlayStateForTesting();
  ASSERT_TRUE(overlay_state && overlay_state->is_loading());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       TransientErrorClearedOnGuestErrorPage) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/false);
  manager.SetVisibility(content::Visibility::VISIBLE);

  manager.SetErrorState(mojom::ErrorPanelType::kError,
                        {.reason = ClientLoadErrorReason::kGuestLoadFailed});
  EXPECT_EQ(manager.error_type(), mojom::ErrorPanelType::kError);

  // Guest navigates to /sorry/ CAPTCHA page; transient error is cleared to show
  // CAPTCHA.
  ASSERT_TRUE(content::NavigateToURL(
      manager.guest_contents(),
      embedded_https_test_server().GetURL("/sorry/index")));
  EXPECT_EQ(manager.error_type(), std::nullopt);
  ASSERT_OK(
      RunUntilEqual([&]() { return manager.state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_EQ(manager.active_web_contents(), manager.guest_contents());
}

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerOverlayParamBrowserTest,
                       LoadingTimesOutWhenGuestDoesNotConnect) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/false);
  manager.SetVisibility(content::Visibility::VISIBLE);
  EXPECT_EQ(manager.state(), LoadingDisplayState());
  EXPECT_TRUE(manager.loading_timer_for_testing().IsRunning());

  // Fire loading timeout.
  manager.loading_timer_for_testing().FireNow();

  EXPECT_EQ(manager.error_type(), mojom::ErrorPanelType::kError);
  EXPECT_EQ(manager.state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
  auto overlay_state = manager.GetOverlayStateForTesting();
  ASSERT_TRUE(overlay_state && overlay_state->is_error());
  EXPECT_EQ(overlay_state->get_error(), mojom::ErrorPanelType::kError);
  EXPECT_FALSE(manager.loading_timer_for_testing().IsRunning());
  EXPECT_TRUE(manager.ShouldReloadOnShow());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       HttpStatusErrorsTreatedAsLoadError) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/false);
  manager.SetVisibility(content::Visibility::VISIBLE);

  // Navigate to a 404 URL. Should be treated as a load error immediately.
  ASSERT_TRUE(content::NavigateToURL(
      manager.guest_contents(),
      embedded_https_test_server().GetURL("/status/404")));
  EXPECT_EQ(manager.error_type(), mojom::ErrorPanelType::kError);

  manager.ClearErrorState();

  // Navigate to a 500 URL. Should be treated as a load error immediately.
  ASSERT_TRUE(content::NavigateToURL(
      manager.guest_contents(),
      embedded_https_test_server().GetURL("/status/500")));
  EXPECT_EQ(manager.error_type(), mojom::ErrorPanelType::kError);

  manager.ClearErrorState();

  // A /sorry/ CAPTCHA challenge is served with HTTP 429 but is not a load
  // error: the guest is shown so the user can solve it.
  ASSERT_TRUE(content::NavigateToURL(
      manager.guest_contents(),
      embedded_https_test_server().GetURL("/sorry/index")));
  EXPECT_EQ(manager.error_type(), std::nullopt);
  EXPECT_EQ(manager.guest_state(),
            GlicWebContentsManagerImpl::GuestState::kGuestError);
  ASSERT_OK(
      RunUntilEqual([&]() { return manager.state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));

  // A bodiless 429 on /sorry/ commits as an error page with nothing to solve,
  // so it is still a load error.
  EXPECT_FALSE(content::NavigateToURL(
      manager.guest_contents(),
      embedded_https_test_server().GetURL("/sorry/empty")));
  EXPECT_EQ(manager.error_type(), mojom::ErrorPanelType::kError);
  EXPECT_EQ(manager.guest_state(),
            GlicWebContentsManagerImpl::GuestState::kLoading);

  manager.ClearErrorState();

  // Only the 429 challenge is exempt: any other 4xx on /sorry/ is still a load
  // error, even though it commits a document with a body.
  ASSERT_TRUE(content::NavigateToURL(
      manager.guest_contents(),
      embedded_https_test_server().GetURL("/sorry/forbidden")));
  EXPECT_EQ(manager.error_type(), mojom::ErrorPanelType::kError);
  EXPECT_EQ(manager.guest_state(),
            GlicWebContentsManagerImpl::GuestState::kLoading);

  manager.ClearErrorState();

  // Navigate to a 200 URL. Should clear the error state and continue loading
  // normally.
  ASSERT_TRUE(content::NavigateToURL(
      manager.guest_contents(),
      embedded_https_test_server().GetURL("/title1.html")));
  EXPECT_EQ(manager.error_type(), std::nullopt);
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       LoadingTimerCancelledWhenGuestBecomesReady) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/false);
  manager.SetVisibility(content::Visibility::VISIBLE);
  EXPECT_TRUE(manager.loading_timer_for_testing().IsRunning());

  // Wait for guest client to connect and dismiss loading timer.
  ASSERT_OK(
      RunUntilEqual([&]() { return manager.state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_FALSE(manager.loading_timer_for_testing().IsRunning());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerOverlayBrowserTest,
                       LoadingTimerContinuesWhenPanelHidden) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/false);
  manager.SetVisibility(content::Visibility::VISIBLE);
  EXPECT_TRUE(manager.loading_timer_for_testing().IsRunning());

  // Hiding the panel keeps the loading timer running.
  manager.SetVisibility(content::Visibility::HIDDEN);
  EXPECT_TRUE(manager.loading_timer_for_testing().IsRunning());

  // Firing the loading timeout while hidden sets error and requires reload on
  // show.
  manager.loading_timer_for_testing().FireNow();
  EXPECT_EQ(manager.error_type(), mojom::ErrorPanelType::kError);
  EXPECT_TRUE(manager.ShouldReloadOnShow());
}

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerOverlayParamBrowserTest,
                       LoadingTimeoutShowsErrorPanelAndNotifiesHost) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  // The guest's commit clears transient errors, so let it finish first.
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  TestHostObserver observer(instance->host());
  EXPECT_FALSE(observer.last_error_reason().has_value());

  ASSERT_TRUE(manager->loading_timer_for_testing().IsRunning());
  manager->loading_timer_for_testing().FireNow();

  EXPECT_EQ(observer.last_error_reason(),
            ClientLoadErrorReason::kClientLoadTimeoutAfterOnload);
  EXPECT_EQ(observer.error_count(), 1);
  EXPECT_EQ(manager->error_type(), mojom::ErrorPanelType::kError);
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kError));
  ASSERT_OK(WaitForDisplayState(
      GlicWebContentsManagerImpl::DisplayState::kShowingOverlay, instance));
}

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerOverlayParamBrowserTest,
                       ProxyAuthPathShowsGuestDirectly) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));

  // Navigating the guest to a proxy auth path (/_up/auth) classifies as
  // kLogin and swaps directly to the guest WebContents so the user can
  // authenticate, without waiting for the loading timeout.
  const GURL proxy_auth_url =
      embedded_https_test_server().GetURL("127.0.0.1", "/_up/auth");
  ASSERT_TRUE(
      content::NavigateToURL(manager->guest_contents(), proxy_auth_url));

  EXPECT_EQ(manager->error_type(), std::nullopt);
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kLogin);
  EXPECT_FALSE(manager->loading_timer_for_testing().IsRunning());
  EXPECT_FALSE(manager->ShouldReloadOnShow());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerOverlayBrowserTest,
                       WarmingContentsTimesOutAndReloadsOnShow) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/true);
  EXPECT_EQ(manager.state(),
            GlicWebContentsManagerImpl::DisplayState::kWarming);
  EXPECT_TRUE(manager.loading_timer_for_testing().IsRunning());
  EXPECT_FALSE(manager.ShouldReloadOnShow());

  // Fire the loading timeout while warming in the background.
  manager.loading_timer_for_testing().FireNow();

  EXPECT_FALSE(manager.guest_contents()->IsLoading());
  EXPECT_EQ(manager.error_type(), mojom::ErrorPanelType::kError);
  EXPECT_TRUE(manager.ShouldReloadOnShow());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerOverlayBrowserTest,
                       TakeContainerDiscardsTimedOutWarmingContainer) {
  base::HistogramTester histogram_tester;
  auto& warming_pool = coordinator().GetWebContentsWarmingPoolForTesting();
  ASSERT_TRUE(warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup));
  ASSERT_TRUE(warming_pool.HasWarmedContainerForTesting());

  auto* manager = static_cast<GlicWebContentsManagerImpl*>(
      warming_pool.GetWarmedContainerForTesting());
  ASSERT_TRUE(manager);
  EXPECT_TRUE(manager->loading_timer_for_testing().IsRunning());

  base::WeakPtr<content::WebContents> old_guest =
      manager->guest_contents()->GetWeakPtr();
  ASSERT_TRUE(old_guest);

  // Fire timeout on background container.
  manager->loading_timer_for_testing().FireNow();
  ASSERT_OK(RunUntilEqual(
      [&]() { return warming_pool.HasWarmedContainerForTesting(); }, false));

  // Failed background container is discarded immediately.
  EXPECT_FALSE(old_guest);
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.WarmedContainerFate",
      GlicWebContentsWarmingPool::WarmedContainerFate::kLoadError, 1);

  // TakeContainer creates and returns a fresh container and records miss status
  // as kLoadError.
  std::unique_ptr<GlicWebContentsManager> taken = warming_pool.TakeContainer();
  ASSERT_TRUE(taken);
  EXPECT_NE(taken->guest_contents(), nullptr);
  EXPECT_FALSE(taken->ShouldReloadOnShow());
  histogram_tester.ExpectBucketCount(
      "Glic.WarmingPool.HitStatus",
      GlicWebContentsWarmingPool::WarmingPoolStatus::kLoadError, 1);
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       RecordsOverlayDisplayDuration) {
  base::HistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_OK(RunUntilEqual([&]() { return manager->IsShowingNativeLoading(); },
                          false));

  // On cold start, the guest finished loading successfully.
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration", 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.LoadingAndCompleted", 1);
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Loading", 0);
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       RecordsOverlayDisplayDurationForIncompleteLoading) {
  base::HistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  // Close the panel before the guest finishes loading.
  manager->SetVisibility(content::Visibility::HIDDEN);

  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration", 1);
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Loading", 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.LoadingAndCompleted", 0);
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       RecordsOverlayDisplayDurationForErrorPanels) {
  base::HistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_OK(RunUntilEqual([&]() { return manager->IsShowingNativeLoading(); },
                          false));

  // Invalidate account credentials to show the sign-in error panel while
  // visible.
  InvalidateAccount(GetProfile());
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kSignIn));

  // Reauth clears the sign-in error panel and starts loading the guest again.
  ReauthAccount(GetProfile());
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));

  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.SignIn", 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.LoadingAndCompleted", 2);
}

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerOverlayParamBrowserTest,
                       RecordsOverlayDisplayDurationForErrorToGuestTransition) {
  GetProfile()->GetPrefs()->SetBoolean(prefs::kGlicShowErrorAllowed, true);
  base::HistogramTester histogram_tester;
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));
  // The native placeholder records the same loading duration as the WebUI
  // loading panel.
  EXPECT_EQ(manager->state(), LoadingDisplayState());

  // Transition to a transient error while visible.
  manager->SetErrorState(mojom::ErrorPanelType::kError,
                         {.reason = ClientLoadErrorReason::kGuestLoadFailed});

  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Loading", 1);
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration", 0);

  // Dismissing the error panel directly into the guest (via ShowGuestDirectly)
  // records the error duration and total overlay duration without emitting a
  // synthetic LoadingAndCompleted sample.
  manager->GetOverlayPageHandlerForTesting()->OnShowErrorClicked();
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingGuest);

  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration", 1);
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Loading", 1);
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Error", 1);
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.LoadingAndCompleted", 0);
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       RecordsOverlayUserActions) {
  GlicWebContentsManagerImpl manager(GetProfile(), &service()->enabling(),
                                     /*initially_hidden=*/false);
  base::UserActionTester user_action_tester;
  auto* page_handler = manager.GetOverlayPageHandlerForTesting();

  page_handler->OnRetryClicked();
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Overlay.RetryClicked"), 1);

  page_handler->OnSignInClicked();
  EXPECT_EQ(user_action_tester.GetActionCount("Glic.Overlay.SignInClicked"), 1);

  page_handler->OnProfilePickerClicked();
  EXPECT_EQ(
      user_action_tester.GetActionCount("Glic.Overlay.ProfilePickerClicked"),
      1);

  page_handler->OnIneligibleAccountHelpClicked();
  EXPECT_EQ(user_action_tester.GetActionCount(
                "Glic.Overlay.IneligibleAccountHelpClicked"),
            1);

  page_handler->OnLocationMismatchHelpClicked();
  EXPECT_EQ(user_action_tester.GetActionCount(
                "Glic.Overlay.LocationMismatchHelpClicked"),
            1);
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       NotifiesClientLoadErrorOccurredOnHost) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());

  TestHostObserver observer(instance->host());
  InvalidateAccount(GetProfile());
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return std::ranges::contains(observer.reasons(),
                                 ClientLoadErrorReason::kSignIn);
  }));

  ReauthAccount(GetProfile());
  ASSERT_OK(WaitForErrorPanelType(std::nullopt));
  ASSERT_OK(WaitForGlicClient(instance));

  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  // Verify that while disconnect is deferred before process-gone arrives, the
  // host leaves `kReady`, and `Invoke()` / `StopMicrophone()` do not strand
  // callbacks on the dead pipe.
  bool saw_uninitialized_on_crash = false;
  bool invoke_ran = false;
  bool stop_mic_ran = false;
  observer.SetOnWebClientStateChanged(
      base::BindLambdaForTesting([&](mojom::WebClientState state) {
        if (state != mojom::WebClientState::kUninitialized ||
            saw_uninitialized_on_crash) {
          return;
        }
        saw_uninitialized_on_crash = true;
        EXPECT_FALSE(instance->host().IsWebClientConnected());
        EXPECT_FALSE(instance->host().IsPrimaryClientOpen());
        EXPECT_EQ(instance->host().client_load_state(),
                  ClientLoadState::kLoading);
        instance->host().Invoke(
            mojom::InvokeOptions::New(),
            base::BindLambdaForTesting([&]() { invoke_ran = true; }));
        EXPECT_TRUE(invoke_ran);
        instance->host().StopMicrophone(
            base::BindLambdaForTesting([&]() { stop_mic_ran = true; }));
        EXPECT_TRUE(stop_mic_ran);
      }));

  content::ScopedAllowRendererCrashes scoped_allow_renderer_crashes;
  content::CrashTab(instance->host().web_client_contents());
#if BUILDFLAG(IS_ANDROID)
  constexpr auto kExpectedCrashReason =
      ClientLoadErrorReason::kGuestProcessGone;
#else
  constexpr auto kExpectedCrashReason =
      ClientLoadErrorReason::kGuestProcessKilled;
#endif
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return std::ranges::contains(observer.reasons(), kExpectedCrashReason);
  }));
  observer.SetOnWebClientStateChanged({});
  EXPECT_TRUE(saw_uninitialized_on_crash);
  EXPECT_FALSE(std::ranges::contains(observer.reasons(),
                                     ClientLoadErrorReason::kClientError));
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  EXPECT_EQ(instance->host().client_load_error_reason(), kExpectedCrashReason);

  // Navigating to an in-page guest error (/sorry/) enters `kGuestError`, keeps
  // the host in `ClientLoadState::kError` with `kGuestErrorPage` as the active
  // cause, and does not emit an additional `ClientLoadErrorOccurred` event.
  const int error_count_before_guest_error = observer.error_count();
  ASSERT_TRUE(content::NavigateToURL(
      manager->guest_contents(),
      embedded_https_test_server().GetURL("/sorry/index")));
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kGuestError);
  EXPECT_EQ(instance->host().client_load_state(), ClientLoadState::kError);
  EXPECT_EQ(instance->host().client_load_error_reason(),
            ClientLoadErrorReason::kGuestErrorPage);
  EXPECT_EQ(observer.error_count(), error_count_before_guest_error);
}
IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       RecordsNavigationCommitAndLoadCompleteMetricsOnce) {
  base::HistogramTester histogram_tester;

  ASSERT_OK_AND_ASSIGN(auto* instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  // The client can report ready before the guest's onload completes (e.g.
  // with the native loading placeholder), so wait for the load-complete sample.
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return histogram_tester.GetAllSamples("Glic.Contents.LoadCompleteTime")
               .size() > 0;
  }));

  histogram_tester.ExpectTotalCount("Glic.Contents.NavigationCommitTime", 1);
  histogram_tester.ExpectTotalCount("Glic.Contents.LoadCompleteTime", 1);

  // Trigger a second navigation on the guest WebContents.
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  content::WebContents* guest_contents = manager->guest_contents();
  ASSERT_TRUE(guest_contents);
  guest_contents->GetController().Reload(content::ReloadType::NORMAL,
                                         /*check_for_repost=*/false);
  EXPECT_TRUE(content::WaitForLoadStop(guest_contents));

  // The metrics must not be recorded again for subsequent navigations.
  histogram_tester.ExpectTotalCount("Glic.Contents.NavigationCommitTime", 1);
  histogram_tester.ExpectTotalCount("Glic.Contents.LoadCompleteTime", 1);
}

class GlicWebContentsManagerSsrOverlayBrowserTest
    : public GlicWebContentsManagerOverlayBrowserTest {
 public:
  GlicWebContentsManagerSsrOverlayBrowserTest() {
    ssr_feature_list_.InitAndEnableFeature(features::kGlicSsr);
  }

 private:
  base::test::ScopedFeatureList ssr_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerSsrOverlayBrowserTest,
                       BypassesLoadingOverlayButShowsErrorPanels) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  // Even while the guest is still loading (/title1.html does not bootstrap the
  // Glic client), kGlicSsr mounts the guest WebContents directly without
  // showing the loading overlay.
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kLoading);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingGuest);
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
  EXPECT_FALSE(manager->GetOverlayStateForTesting());

  // Error overlays still take precedence when an error occurs.
  InvalidateAccount(GetProfile());
  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kSignIn));
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
  EXPECT_EQ(manager->active_web_contents(), manager->overlay_contents());
}

using GlicWebContentsManagerSsrOverlayParamBrowserTest =
    WithNativePlaceholderParam<GlicWebContentsManagerSsrOverlayBrowserTest>;
INSTANTIATE_TEST_SUITE_P(,
                         GlicWebContentsManagerSsrOverlayParamBrowserTest,
                         testing::Bool(),
                         &NativePlaceholderParamName);

IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerSsrOverlayParamBrowserTest,
                       KeepsLoadingOverlayForUnconsentedProfileUntilReady) {
  service()->enabling().SetCompletedFre(prefs::FreStatus::kNotStarted);
  ASSERT_FALSE(GlicEnabling::HasConsentedForProfile(GetProfile()));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return manager->guest_contents_manager()
            .ReasonForClientLoadTimeoutForTesting();
      },
      ClientLoadErrorReason::kClientLoadTimeoutAfterOnload));

  // Unconsented profiles do not receive SSR input-area HTML, so kGlicSsr must
  // keep the loading overlay / native loading placeholder visible until the
  // guest web client connects.
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kLoading);
  EXPECT_EQ(manager->state(), LoadingDisplayState());
  EXPECT_EQ(manager->IsShowingNativeLoading(), GetParam());
  EXPECT_EQ(instance->host().IsShowingNativeLoading(), GetParam());
  if (GetParam()) {
    EXPECT_EQ(manager->active_web_contents(), nullptr);
  } else {
    EXPECT_EQ(manager->active_web_contents(), manager->overlay_contents());
  }
  mojom::OverlayStatePtr overlay_state = manager->GetOverlayStateForTesting();
  ASSERT_TRUE(overlay_state && overlay_state->is_loading());

  // Once the guest web client connects, the panel transitions to the guest.
  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_FALSE(manager->IsShowingNativeLoading());
  EXPECT_FALSE(instance->host().IsShowingNativeLoading());
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
  EXPECT_FALSE(manager->GetOverlayStateForTesting());
}

// Same as `GlicWebContentsManagerSsrOverlayBrowserTest`, but the profile is
// latched to Gemini Enterprise, which doesn't support SSR.
class GlicWebContentsManagerGeicSsrOverlayBrowserTest
    : public GlicWebContentsManagerSsrOverlayBrowserTest {
 public:
  GlicWebContentsManagerGeicSsrOverlayBrowserTest() {
    // Disables the native loading placeholder, which would replace the loading
    // overlay this fixture checks for.
    geic_feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGeic},
        /*disabled_features=*/{features::kGlicNativeLoadingPlaceholder});
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicWebContentsManagerSsrOverlayBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitchASCII(geic::kGeicGuestURLSwitch,
                                    GetGuestURL().spec());
    // Allows the non-allowlisted test server guest URL.
    command_line->AppendSwitch(geic::kGeicAllowAnyGuestURLSwitch);
  }

 private:
  base::test::ScopedFeatureList geic_feature_list_;
};

// kGlicSsr only skips the loading overlay for providers that support SSR (see
// `GlicProviderSpec::SupportsSsr()`).
IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerGeicSsrOverlayBrowserTest,
                       KeepsLoadingOverlayWithoutSsrSupport) {
  ASSERT_EQ(GlicProviderLatch::GetProviderForTesting(*GetProfile()),
            GlicProvider::kGeminiEnterprise);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kLoading);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
  EXPECT_EQ(manager->active_web_contents(), manager->overlay_contents());
  mojom::OverlayStatePtr overlay_state = manager->GetOverlayStateForTesting();
  ASSERT_TRUE(overlay_state && overlay_state->is_loading());
}

class GlicWebContentsManagerShowLoaderUntilMainPageOnloadBaseBrowserTest
    : public GlicWebContentsManagerOverlayBrowserTest {
 public:
  GlicWebContentsManagerShowLoaderUntilMainPageOnloadBaseBrowserTest() {
    ssr_onload_feature_list_.InitAndEnableFeatureWithParameters(
        features::kGlicSsr,
        {{features::kGlicShowLoaderUntilMainPageOnload.name, "true"}});
  }

 private:
  base::test::ScopedFeatureList ssr_onload_feature_list_;
};

class GlicWebContentsManagerShowLoaderUntilMainPageOnloadBrowserTest
    : public GlicWebContentsManagerShowLoaderUntilMainPageOnloadBaseBrowserTest {
 public:
  GlicWebContentsManagerShowLoaderUntilMainPageOnloadBrowserTest() {
    // Disables the native loading placeholder, which would replace the loading
    // overlay this fixture checks for.
    placeholder_feature_list_.InitAndDisableFeature(
        features::kGlicNativeLoadingPlaceholder);
  }

 private:
  base::test::ScopedFeatureList placeholder_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicWebContentsManagerShowLoaderUntilMainPageOnloadBrowserTest,
    ShowsLoadingOverlayUntilMainPageOnloadThenShowsGuest) {
  // Before the guest main page completes its onload event, the loading overlay
  // must be shown even though kGlicSsr is enabled.
  GlicWebContentsManagerImpl direct_manager(
      GetProfile(), &service()->enabling(), /*initially_hidden=*/false);
  direct_manager.SetVisibility(content::Visibility::VISIBLE);
  direct_manager.guest_contents_manager().Load();
  EXPECT_EQ(direct_manager.state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
  auto initial_overlay_state = direct_manager.GetOverlayStateForTesting();
  ASSERT_TRUE(initial_overlay_state && initial_overlay_state->is_loading());

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  // Wait for the static /title1.html guest page to finish loading and fire
  // DocumentOnLoadCompletedInPrimaryMainFrame.
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manager->state() ==
           GlicWebContentsManagerImpl::DisplayState::kShowingGuest;
  }));

  // Once the regular guest page onload event completes, the loading overlay is
  // dismissed and the guest WebContents is shown, while guest_state remains
  // kLoading and the loading timeout timer stays active until client ready.
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kLoading);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingGuest);
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
  EXPECT_FALSE(manager->GetOverlayStateForTesting());
  EXPECT_TRUE(manager->loading_timer_for_testing().IsRunning());

  // Starting a new navigation resets the main page loaded state and restores
  // the loading overlay until the new navigation completes its onload event.
  manager->guest_contents_manager().Load();
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
  auto overlay_state = manager->GetOverlayStateForTesting();
  ASSERT_TRUE(overlay_state && overlay_state->is_loading());

  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manager->state() ==
           GlicWebContentsManagerImpl::DisplayState::kShowingGuest;
  }));
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
  EXPECT_FALSE(manager->GetOverlayStateForTesting());
}

using GlicWebContentsManagerShowLoaderUntilMainPageOnloadParamBrowserTest =
    WithNativePlaceholderParam<
        GlicWebContentsManagerShowLoaderUntilMainPageOnloadBaseBrowserTest>;
INSTANTIATE_TEST_SUITE_P(
    ,
    GlicWebContentsManagerShowLoaderUntilMainPageOnloadParamBrowserTest,
    testing::Bool(),
    &NativePlaceholderParamName);

IN_PROC_BROWSER_TEST_P(
    GlicWebContentsManagerShowLoaderUntilMainPageOnloadParamBrowserTest,
    KeepsLoadingOverlayAfterMainPageOnloadForUnconsentedProfile) {
  service()->enabling().SetCompletedFre(prefs::FreStatus::kNotStarted);
  ASSERT_FALSE(GlicEnabling::HasConsentedForProfile(GetProfile()));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  // Wait for the static /title1.html guest page to finish loading and fire
  // DocumentOnLoadCompletedInPrimaryMainFrame.
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return manager->guest_contents_manager()
            .ReasonForClientLoadTimeoutForTesting();
      },
      ClientLoadErrorReason::kClientLoadTimeoutAfterOnload));

  // For unconsented profiles, guest main-page onload must not mark
  // `guest_status()->main_page_loaded` or dismiss the loading overlay /
  // placeholder.
  EXPECT_FALSE(
      manager->guest_contents_manager().guest_status()->main_page_loaded);
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kLoading);
  EXPECT_EQ(manager->state(), LoadingDisplayState());
  EXPECT_EQ(manager->IsShowingNativeLoading(), GetParam());
  EXPECT_EQ(instance->host().IsShowingNativeLoading(), GetParam());
  if (GetParam()) {
    EXPECT_EQ(manager->active_web_contents(), nullptr);
  } else {
    EXPECT_EQ(manager->active_web_contents(), manager->overlay_contents());
  }
  mojom::OverlayStatePtr overlay_state = manager->GetOverlayStateForTesting();
  ASSERT_TRUE(overlay_state && overlay_state->is_loading());

  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_FALSE(manager->IsShowingNativeLoading());
  EXPECT_FALSE(instance->host().IsShowingNativeLoading());
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
  EXPECT_FALSE(manager->GetOverlayStateForTesting());
}

class GlicWebContentsManagerFreSsrOverlayBaseBrowserTest
    : public GlicWebContentsManagerOverlayBrowserTest {
 public:
  GlicWebContentsManagerFreSsrOverlayBaseBrowserTest() {
    // Enable kGlicFreSsr alone (default show_loader_until_main_page_onload is
    // true) while kGlicSsr remains disabled by the base fixture.
    fre_ssr_feature_list_.InitAndEnableFeature(features::kGlicFreSsr);
  }

 private:
  base::test::ScopedFeatureList fre_ssr_feature_list_;
};

using GlicWebContentsManagerFreSsrOverlayParamBrowserTest =
    WithNativePlaceholderParam<
        GlicWebContentsManagerFreSsrOverlayBaseBrowserTest>;
INSTANTIATE_TEST_SUITE_P(,
                         GlicWebContentsManagerFreSsrOverlayParamBrowserTest,
                         testing::Bool(),
                         &NativePlaceholderParamName);

IN_PROC_BROWSER_TEST_P(
    GlicWebContentsManagerFreSsrOverlayParamBrowserTest,
    ShowsLoadingOverlayUntilMainPageOnloadForUnconsentedProfile) {
  service()->enabling().SetCompletedFre(prefs::FreStatus::kNotStarted);
  ASSERT_FALSE(GlicEnabling::HasConsentedForProfile(GetProfile()));

  // Before the guest main page completes its onload event, the loading overlay
  // / native loading placeholder must be shown under default kGlicFreSsr.
  {
    GlicWebContentsManagerImpl direct_manager(
        GetProfile(), &service()->enabling(), /*initially_hidden=*/false);
    direct_manager.SetVisibility(content::Visibility::VISIBLE);
    direct_manager.guest_contents_manager().Load();
    EXPECT_EQ(direct_manager.state(), LoadingDisplayState());
    EXPECT_EQ(direct_manager.IsShowingNativeLoading(), GetParam());
    auto initial_overlay_state = direct_manager.GetOverlayStateForTesting();
    ASSERT_TRUE(initial_overlay_state && initial_overlay_state->is_loading());
  }

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  // Wait for the static /title1.html guest page to finish loading and fire
  // DocumentOnLoadCompletedInPrimaryMainFrame.
  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));

  EXPECT_TRUE(
      manager->guest_contents_manager().guest_status()->main_page_loaded);
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kLoading);
  EXPECT_FALSE(manager->IsShowingNativeLoading());
  EXPECT_FALSE(instance->host().IsShowingNativeLoading());
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
  EXPECT_FALSE(manager->GetOverlayStateForTesting());
  EXPECT_TRUE(manager->loading_timer_for_testing().IsRunning());

  // Starting a new navigation restores the loading state until onload.
  manager->guest_contents_manager().Load();
  EXPECT_EQ(manager->state(), LoadingDisplayState());
  EXPECT_EQ(manager->IsShowingNativeLoading(), GetParam());
  auto overlay_state = manager->GetOverlayStateForTesting();
  ASSERT_TRUE(overlay_state && overlay_state->is_loading());

  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_FALSE(manager->IsShowingNativeLoading());
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
  EXPECT_FALSE(manager->GetOverlayStateForTesting());
}

IN_PROC_BROWSER_TEST_P(
    GlicWebContentsManagerFreSsrOverlayParamBrowserTest,
    KeepsLoadingOverlayAfterMainPageOnloadForConsentedProfile) {
  ASSERT_TRUE(GlicEnabling::HasConsentedForProfile(GetProfile()));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  ASSERT_TRUE(content::WaitForLoadStop(manager->guest_contents()));
  ASSERT_OK(RunUntilEqual(
      [&]() {
        return manager->guest_contents_manager()
            .ReasonForClientLoadTimeoutForTesting();
      },
      ClientLoadErrorReason::kClientLoadTimeoutAfterOnload));

  // With kGlicSsr disabled and only kGlicFreSsr enabled, consented profiles
  // keep the loading overlay / placeholder visible until the client connects.
  EXPECT_FALSE(
      manager->guest_contents_manager().guest_status()->main_page_loaded);
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kLoading);
  EXPECT_EQ(manager->state(), LoadingDisplayState());
  EXPECT_EQ(manager->IsShowingNativeLoading(), GetParam());
  EXPECT_EQ(instance->host().IsShowingNativeLoading(), GetParam());
  if (GetParam()) {
    EXPECT_EQ(manager->active_web_contents(), nullptr);
  } else {
    EXPECT_EQ(manager->active_web_contents(), manager->overlay_contents());
  }
  mojom::OverlayStatePtr overlay_state = manager->GetOverlayStateForTesting();
  ASSERT_TRUE(overlay_state && overlay_state->is_loading());

  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kResponsive);
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_FALSE(manager->IsShowingNativeLoading());
  EXPECT_FALSE(instance->host().IsShowingNativeLoading());
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
  EXPECT_FALSE(manager->GetOverlayStateForTesting());
}

class GlicWebContentsManagerGuestInitialSizeBrowserTest
    : public GlicWebContentsManagerImplBrowserTest {
 public:
  GlicWebContentsManagerGuestInitialSizeBrowserTest() {
    initial_size_feature_list_.InitAndEnableFeature(
        features::kGlicGuestInitialSize);
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        [](const net::test_server::HttpRequest& request)
            -> std::unique_ptr<net::test_server::HttpResponse> {
          if (!request.relative_url.starts_with(
                  "/glic/browser_tests/viewport_tracking_client.html")) {
            return nullptr;
          }
          auto response =
              std::make_unique<net::test_server::BasicHttpResponse>();
          response->set_code(net::HTTP_OK);
          response->set_content_type("text/html");
          // Serve with `Cross-Origin-Opener-Policy: same-origin` (matching
          // production gemini.google.com/glic) so `OnResponseStarted` forces a
          // cross-BrowsingInstance speculative `RenderFrameHost` swap.
          response->AddCustomHeader("Cross-Origin-Opener-Policy",
                                    "same-origin");
          response->set_content(R"html(<!DOCTYPE html>
<html>
<head>
  <script id="glic-api-script" async src="chrome__glic_api.js"></script>
  <script>
    window.__glicViewportHistory = [];
    const recordViewport = (phase) => {
      window.__glicViewportHistory.push(
          `${phase}:${window.innerWidth}x${window.innerHeight}`);
    };
    recordViewport('script-start');
    window.addEventListener('resize', () => recordViewport('resize'));
    new ResizeObserver(() => recordViewport('resize-observer'))
        .observe(document.documentElement);
  </script>
  <script type="module" src="./minimal_client.js"></script>
</head>
<body></body>
</html>)html");
          return response;
        }));
    SetGlicPagePath("/glic/browser_tests/viewport_tracking_client.html");
  }

 private:
  base::test::ScopedFeatureList initial_size_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerGuestInitialSizeBrowserTest,
                       AppliesInitialSizeWhileWarming) {
  auto& warming_pool = coordinator().GetWebContentsWarmingPoolForTesting();
  warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup);
  content::WebContents* warmed_contents = warming_pool.GetWarmedWebContents();
  ASSERT_TRUE(warmed_contents);
  EXPECT_TRUE(content::WaitForLoadStop(warmed_contents));

  auto actual_size =
      warmed_contents->GetRenderWidgetHostView()->GetVisibleViewportSize();
  // Don't check exact size, it may round to a different value than the one
  // that's specified.
  EXPECT_GT(actual_size.width(), 0);
  EXPECT_GT(actual_size.height(), 0);

  EXPECT_EQ(true, content::EvalJs(warmed_contents,
                                  "window.innerWidth > 0 && "
                                  "window.innerHeight > 0"));
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerGuestInitialSizeBrowserTest,
                       PreservesNonEmptySizeWhenOpeningSidePanel) {
  auto& warming_pool = coordinator().GetWebContentsWarmingPoolForTesting();
  warming_pool.MaybeStartWarming(GlicWarmingTrigger::kStartup);
  ASSERT_TRUE(base::test::RunUntil([&]() {
    auto* container = warming_pool.GetWarmedContainerForTesting();
    return container && container->guest_contents_manager()
                            .has_pending_web_client_receiver_for_testing();
  }));
  content::WebContents* warmed_contents = warming_pool.GetWarmedWebContents();
  ASSERT_TRUE(warmed_contents);
  EXPECT_TRUE(content::WaitForLoadStop(warmed_contents));

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !instance->GetPanelSize().IsEmpty(); }));

  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  ASSERT_TRUE(manager->guest_contents());
  ASSERT_TRUE(manager->guest_contents()->GetRenderWidgetHostView());
  auto actual_size = manager->guest_contents()
                         ->GetRenderWidgetHostView()
                         ->GetVisibleViewportSize();
  EXPECT_GT(actual_size.width(), 0);
  EXPECT_GT(actual_size.height(), 0);

  // Confirm that the guest renderer never observed a 0x0 viewport at any point
  // during warmup, client initialization, resize events, or panel open.
  std::string viewport_history =
      content::EvalJs(
          manager->guest_contents(),
          "(window.__glicViewportHistory || []).concat(["
          "  'post-open:' + window.innerWidth + 'x' + window.innerHeight"
          "]).join(', ')")
          .ExtractString();
  EXPECT_THAT(viewport_history, testing::Not(testing::HasSubstr(":0x")))
      << "Guest observed zero width in viewport history: " << viewport_history;
  EXPECT_THAT(viewport_history, testing::Not(testing::HasSubstr("x0")))
      << "Guest observed zero height in viewport history: " << viewport_history;
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerOverlayBrowserTest,
                       UnconnectedHiddenManagerHibernatesAfterTimeout) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  PreventDeletionOnClose(instance, "test_conversation");
  ASSERT_OK(CloseGlicForTabAndWait(tab));
  EXPECT_FALSE(instance->IsHibernated());
  EXPECT_FALSE(instance->host().IsWebClientConnected());

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manager->unconnected_hibernation_timer_for_testing().IsRunning();
  }));

  manager->unconnected_hibernation_timer_for_testing().FireNow();
  EXPECT_TRUE(instance->IsHibernated());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       ConnectedHiddenManagerDoesNotHibernate) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_TRUE(instance->host().IsWebClientConnected());

  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  PreventDeletionOnClose(instance, "test_conversation");
  ASSERT_OK(CloseGlicForTabAndWait(tab));
  EXPECT_FALSE(instance->IsHibernated());

  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manager->unconnected_hibernation_timer_for_testing().IsRunning();
  }));

  manager->unconnected_hibernation_timer_for_testing().FireNow();
  EXPECT_FALSE(instance->IsHibernated());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerOverlayBrowserTest,
                       ReshownManagerDoesNotHibernateOnTimerExpiry) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  tabs::TabInterface* tab = GetTabListInterface()->GetActiveTab();
  PreventDeletionOnClose(instance, "test_conversation");
  ASSERT_OK(CloseGlicForTabAndWait(tab));
  ASSERT_TRUE(base::test::RunUntil([&]() {
    return manager->unconnected_hibernation_timer_for_testing().IsRunning();
  }));

  ASSERT_OK(OpenGlicForActiveTab());
  EXPECT_FALSE(
      manager->unconnected_hibernation_timer_for_testing().IsRunning());
  EXPECT_FALSE(instance->IsHibernated());
}

class GlicWebContentsManagerNativeLoadingPlaceholderOverlayBrowserTest
    : public GlicWebContentsManagerOverlayBrowserTest {
 public:
  GlicWebContentsManagerNativeLoadingPlaceholderOverlayBrowserTest() {
    native_loading_feature_list_.InitAndEnableFeature(
        features::kGlicNativeLoadingPlaceholder);
  }

 private:
  base::test::ScopedFeatureList native_loading_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicWebContentsManagerNativeLoadingPlaceholderOverlayBrowserTest,
    ShowsNativePlaceholderWithoutAllocatingOverlayAndLazyCreatesOnError) {
  base::HistogramTester histogram_tester;

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingNativeLoading);
  EXPECT_TRUE(manager->IsShowingNativeLoading());
  EXPECT_TRUE(instance->host().IsShowingNativeLoading());
  EXPECT_EQ(manager->overlay_contents(), nullptr);
  EXPECT_EQ(manager->active_web_contents(), nullptr);

  // Triggering a client error lazily creates the WebUI overlay WebContents and
  // dismisses the native loading placeholder.
  manager->guest_contents_manager().OnWebClientStateChangedForTesting(
      mojom::WebClientState::kError);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
  EXPECT_FALSE(manager->IsShowingNativeLoading());
  EXPECT_FALSE(instance->host().IsShowingNativeLoading());
  ASSERT_NE(manager->overlay_contents(), nullptr);
  EXPECT_EQ(manager->active_web_contents(), manager->overlay_contents());
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration.Loading", 1);

  // Clearing the error returns to kShowingNativeLoading and schedules cleanup
  // of the previously allocated error overlay WebContents.
  manager->ClearErrorState();
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingNativeLoading);
  EXPECT_TRUE(instance->host().IsShowingNativeLoading());
  EXPECT_EQ(manager->active_web_contents(), nullptr);
  ASSERT_OK(RunUntilNull([&]() { return manager->overlay_contents(); }));
}

class GlicWebContentsManagerNativeLoadingPlaceholderBrowserTest
    : public GlicWebContentsManagerImplBrowserTest {
 public:
  GlicWebContentsManagerNativeLoadingPlaceholderBrowserTest() {
    native_loading_feature_list_.InitAndEnableFeature(
        features::kGlicNativeLoadingPlaceholder);
  }

 private:
  base::test::ScopedFeatureList native_loading_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicWebContentsManagerNativeLoadingPlaceholderBrowserTest,
    TransitionsFromNativeLoadingToGuestWithoutOverlay) {
  base::HistogramTester histogram_tester;

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  EXPECT_EQ(manager->overlay_contents(), nullptr);

  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_FALSE(manager->IsShowingNativeLoading());
  EXPECT_FALSE(instance->host().IsShowingNativeLoading());
  EXPECT_EQ(manager->overlay_contents(), nullptr);
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
  histogram_tester.ExpectTotalCount(
      "Glic.Overlay.DisplayDuration.LoadingAndCompleted", 1);
  histogram_tester.ExpectTotalCount("Glic.Overlay.DisplayDuration", 1);
}

class GlicWebContentsManagerNativeLoadingWithoutGuestInitialSizeBrowserTest
    : public GlicWebContentsManagerImplBrowserTest {
 public:
  GlicWebContentsManagerNativeLoadingWithoutGuestInitialSizeBrowserTest() {
    feature_list_.InitWithFeatures({features::kGlicNativeLoadingPlaceholder},
                                   {features::kGlicGuestInitialSize});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicWebContentsManagerNativeLoadingWithoutGuestInitialSizeBrowserTest,
    SizesAndShowsGuestWhenGuestInitialSizeFeatureDisabled) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  EXPECT_EQ(manager->overlay_contents(), nullptr);

  ASSERT_OK(WaitForGlicClient(instance));
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_FALSE(instance->host().IsShowingNativeLoading());
  EXPECT_EQ(manager->overlay_contents(), nullptr);
  EXPECT_EQ(manager->active_web_contents(), manager->guest_contents());
}

class GlicWebContentsManagerNoWebUiLoaderOverridesNativeLoadingBrowserTest
    : public GlicWebContentsManagerOverlayBrowserTest {
 public:
  GlicWebContentsManagerNoWebUiLoaderOverridesNativeLoadingBrowserTest() {
    override_feature_list_.InitWithFeatures(
        {features::kGlicNativeLoadingPlaceholder, features::kGlicNoWebUiLoader},
        {});
  }

 private:
  base::test::ScopedFeatureList override_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicWebContentsManagerNoWebUiLoaderOverridesNativeLoadingBrowserTest,
    NoWebUiLoaderTakesPrecedenceOverNativeLoadingPlaceholder) {
  EXPECT_FALSE(features::IsGlicNativeLoadingPlaceholderEnabled());

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  EXPECT_EQ(manager->state(),
            GlicWebContentsManagerImpl::DisplayState::kShowingOverlay);
  EXPECT_FALSE(manager->IsShowingNativeLoading());
  EXPECT_FALSE(instance->host().IsShowingNativeLoading());
  ASSERT_NE(manager->overlay_contents(), nullptr);
  EXPECT_EQ(manager->active_web_contents(), manager->overlay_contents());
}

// Loading flags used in dogfood, and whether the profile is latched to GEiC.
struct ReloadFromErrorParams {
  std::string_view name;
  bool geic = false;
  // Enables `features::kGlicSsr`, with its
  // `show_loader_until_main_page_onload` param.
  bool glic_ssr_show_loader_until_onload = false;
  // Enables `features::kGeicSsr` (only applies to GEiC). Its loader param is
  // the `features::kGlicSsr` param above.
  bool geic_ssr = false;
  bool native_loading_placeholder = false;
};

// Reloads the panel from its error state while the guest's response is slow.
class GlicWebContentsManagerReloadFromErrorBrowserTest
    : public GlicWebContentsManagerImplBrowserTest,
      public testing::WithParamInterface<ReloadFromErrorParams> {
 public:
  GlicWebContentsManagerReloadFromErrorBrowserTest() {
    std::vector<base::test::FeatureRefAndParams> enabled_features;
    std::vector<base::test::FeatureRef> disabled_features;
    if (GetParam().geic) {
      enabled_features.push_back({features::kGeic, {}});
    }
    if (GetParam().glic_ssr_show_loader_until_onload) {
      enabled_features.push_back(
          {features::kGlicSsr,
           {{features::kGlicShowLoaderUntilMainPageOnload.name, "true"}}});
    } else {
      disabled_features.push_back(features::kGlicSsr);
    }
    if (GetParam().geic_ssr) {
      enabled_features.push_back({features::kGeicSsr, {}});
    } else {
      disabled_features.push_back(features::kGeicSsr);
    }
    if (GetParam().native_loading_placeholder) {
      enabled_features.push_back({features::kGlicNativeLoadingPlaceholder, {}});
    } else {
      disabled_features.push_back(features::kGlicNativeLoadingPlaceholder);
    }
    loading_feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                        disabled_features);
    // Registered before the default handlers, so it can hang guest loads.
    embedded_https_test_server().RegisterRequestHandler(
        base::BindRepeating(&GlicWebContentsManagerReloadFromErrorBrowserTest::
                                MaybeHangGuestRequest,
                            base::Unretained(this)));
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicWebContentsManagerImplBrowserTest::SetUpCommandLine(command_line);
    if (GetParam().geic) {
      command_line->AppendSwitchASCII(geic::kGeicGuestURLSwitch,
                                      GetGuestURL().spec());
      // Allows the non-allowlisted test server guest URL.
      command_line->AppendSwitch(geic::kGeicAllowAnyGuestURLSwitch);
    }
  }

  void SetUpOnMainThread() override {
    guest_path_ = GetGuestURL().path();
    GlicWebContentsManagerImplBrowserTest::SetUpOnMainThread();
  }

 protected:
  // Checks that `instance` shows a loading indicator, and not a blank guest,
  // while its web client isn't connected.
  void ExpectLoadingIndicator(GlicInstanceImpl* instance) {
    auto* manager = GetContentsManager(instance);
    ASSERT_TRUE(manager);
    ASSERT_FALSE(instance->host().IsWebClientConnected());
    EXPECT_EQ(manager->guest_state(),
              GlicWebContentsManagerImpl::GuestState::kLoading);
    switch (manager->state()) {
      case GlicWebContentsManagerImpl::DisplayState::kShowingOverlay: {
        EXPECT_EQ(manager->active_web_contents(), manager->overlay_contents());
        mojom::OverlayStatePtr overlay_state =
            manager->GetOverlayStateForTesting();
        ASSERT_TRUE(overlay_state);
        EXPECT_TRUE(overlay_state->is_loading());
        break;
      }
      case GlicWebContentsManagerImpl::DisplayState::kShowingNativeLoading:
      case GlicWebContentsManagerImpl::DisplayState::kRevealingGuest:
        EXPECT_TRUE(instance->host().IsShowingNativeLoading());
        break;
      case GlicWebContentsManagerImpl::DisplayState::kShowingGuest:
        ADD_FAILURE() << "The guest is shown before its client connected, so "
                         "the panel is blank until the response arrives.";
        break;
      case GlicWebContentsManagerImpl::DisplayState::kWarming:
      case GlicWebContentsManagerImpl::DisplayState::kAttachedHidden:
        ADD_FAILURE() << "The panel is not visible.";
        break;
    }
  }

  std::atomic<bool> hang_guest_requests_{false};
  std::atomic<int> hung_guest_request_count_{0};

 private:
  std::unique_ptr<net::test_server::HttpResponse> MaybeHangGuestRequest(
      const net::test_server::HttpRequest& request) {
    if (!hang_guest_requests_ || request.GetURL().path() != guest_path_) {
      return nullptr;
    }
    ++hung_guest_request_count_;
    return std::make_unique<net::test_server::HungResponse>();
  }

  // Written before `hang_guest_requests_` is first set, and only read once it
  // is.
  std::string guest_path_;
  base::test::ScopedFeatureList loading_feature_list_;
};

// After right-click > Reload from the error panel, GEiC dogfooders saw a blank
// panel for many seconds. While the reloaded guest's response is pending, the
// panel must show a loading indicator instead of the blank guest.
IN_PROC_BROWSER_TEST_P(GlicWebContentsManagerReloadFromErrorBrowserTest,
                       ReloadFromErrorStateShowsLoadingIndicator) {
  ASSERT_EQ(GlicProviderLatch::GetProviderForTesting(*GetProfile()),
            GetParam().geic ? GlicProvider::kGeminiEnterprise
                            : GlicProvider::kGemini);
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  {
    auto* manager = GetContentsManager(instance);
    ASSERT_TRUE(manager);

    // Enter the error state.
    manager->guest_contents_manager().OnWebClientStateChangedForTesting(
        mojom::WebClientState::kError);
    ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kError));
    content::WebContents* error_contents = manager->active_web_contents();
    ASSERT_TRUE(error_contents);
    ASSERT_EQ(error_contents, manager->overlay_contents());

    // Right-click > Reload on the error panel, with a guest that doesn't
    // respond. This replaces the contents manager, destroying `manager` and
    // `error_contents`.
    hang_guest_requests_ = true;
    service()->Reload(error_contents->GetPrimaryMainFrame());
  }
  {
    SCOPED_TRACE("Immediately after reload");
    ExpectLoadingIndicator(instance);
  }

  ASSERT_TRUE(
      base::test::RunUntil([&]() { return hung_guest_request_count_ > 0; }));
  {
    SCOPED_TRACE("While the guest response is pending");
    ExpectLoadingIndicator(instance);
  }
}

INSTANTIATE_TEST_SUITE_P(
    ,
    GlicWebContentsManagerReloadFromErrorBrowserTest,
    testing::Values(
        ReloadFromErrorParams{.name = "Gemini"},
        ReloadFromErrorParams{.name = "GeminiSsrShowLoaderUntilOnload",
                              .glic_ssr_show_loader_until_onload = true},
        ReloadFromErrorParams{.name = "GeminiNativeLoadingPlaceholder",
                              .native_loading_placeholder = true},
        ReloadFromErrorParams{
            .name = "GeminiSsrShowLoaderUntilOnloadNativeLoadingPlaceholder",
            .glic_ssr_show_loader_until_onload = true,
            .native_loading_placeholder = true},
        ReloadFromErrorParams{.name = "Geic", .geic = true},
        // Checks that kGlicSsr alone doesn't affect GEiC, which only inspects
        // kGeicSsr.
        ReloadFromErrorParams{.name = "GeicGlicSsrShowLoaderUntilOnload",
                              .geic = true,
                              .glic_ssr_show_loader_until_onload = true},
        ReloadFromErrorParams{.name = "GeicSsrShowLoaderUntilOnload",
                              .geic = true,
                              .glic_ssr_show_loader_until_onload = true,
                              .geic_ssr = true},
        ReloadFromErrorParams{.name = "GeicNativeLoadingPlaceholder",
                              .geic = true,
                              .native_loading_placeholder = true}),
    [](const testing::TestParamInfo<ReloadFromErrorParams>& info) {
      return std::string(info.param.name);
    });

class GlicWebContentsManagerGeicSignInOverlayBrowserTest
    : public GlicBrowserTest {
 public:
  explicit GlicWebContentsManagerGeicSignInOverlayBrowserTest(
      std::optional<std::string> product_name = std::nullopt) {
    base::FieldTrialParams geic_params = {
        {features::kGeicGuestURL.name,
         "https://auth.cloud.google/signin/locations/global/workforcePools/"
         "pool-1/providers/idp-1?continueUrl=https%3A%2F%2F"
         "vertexaisearch.cloud.google%2Fhome%2Fcid%2Fcfg-1"}};
    if (product_name.has_value()) {
      geic_params[features::kGeicProductName.name] = *product_name;
    }
    scoped_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGeic, std::move(geic_params)}}, {});
    embedded_https_test_server().SetCertHostnames(
        {"vertexaisearch.cloud.google", "auth.cloud.google", "127.0.0.1"});
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        &GlicWebContentsManagerGeicSignInOverlayBrowserTest::HandleRequest,
        base::Unretained(this)));
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    GlicBrowserTest::SetUpCommandLine(command_line);
    const int port = embedded_https_test_server().port();
    command_line->AppendSwitchASCII(
        network::switches::kHostResolverRules,
        base::StringPrintf("MAP vertexaisearch.cloud.google 127.0.0.1:%d, "
                           "MAP auth.cloud.google 127.0.0.1:%d",
                           port, port));
  }

 private:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    auto host_it = request.headers.find("Host");
    const GURL url =
        (host_it != request.headers.end() && !host_it->second.empty())
            ? GURL(base::StrCat(
                  {"https://", host_it->second, request.relative_url}))
            : request.GetURL();
    if (url.host() == "vertexaisearch.cloud.google" &&
        url.path() == "/side-panel" &&
        url.query().find("csesidx=") == std::string::npos) {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_FOUND);
      response->AddCustomHeader(
          "Location",
          "https://auth.cloud.google/select-session?continueUrl="
          "https%3A%2F%2Fvertexaisearch.cloud.google%2Fside-panel");
      return response;
    }
    if (url.host() == "auth.cloud.google" && url.path() == "/select-session") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content("<html><body>Workforce Auth Portal</body></html>");
      return response;
    }
    if (url.host() == "vertexaisearch.cloud.google" &&
        url.path() == "/side-panel" &&
        url.query().find("csesidx=") != std::string::npos) {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content(
          "<!DOCTYPE html><html><body>"
          "<script type=\"module\" "
          "src=\"/glic/browser_tests/minimal_client.js\"></script>"
          "</body></html>");
      return response;
    }
    return nullptr;
  }

  base::test::ScopedFeatureList scoped_feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicWebContentsManagerGeicSignInOverlayBrowserTest,
    GeicSignInOverlayOpensAuthTabAndReloadsSidePanelWithCsesIdxOnCompletion) {
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_EQ(tab_list->GetTabCount(), 1);
  tabs::TabInterface* initial_tab = tab_list->GetActiveTab();
  ASSERT_TRUE(initial_tab);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  // Opening Glic navigates to `/side-panel`, which redirects to
  // `auth.cloud.google/select-session` (returning `200 OK`), and
  // `GlicGuestNavigationThrottle::WillProcessResponse` cancels the response and
  // shows the GEiC-styled native Sign-In overlay.
  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kSignIn, instance));
  ASSERT_TRUE(WaitForOverlayElementVisible(manager->overlay_contents(),
                                           "#geicSignInPanel"));
  EXPECT_EQ(true,
            content::EvalJs(manager->overlay_contents(),
                            "document.getElementById('signInPanel').hidden"));
  EXPECT_EQ(l10n_util::GetStringFUTF8(IDS_GEIC_SIGN_IN_NOTICE_HEADER,
                                      u"Gemini Enterprise"),
            content::EvalJs(
                manager->overlay_contents(),
                "document.getElementById('geicSignInHeadline').textContent."
                "trim()"));
  EXPECT_EQ(
      l10n_util::GetStringUTF8(IDS_GEIC_SIGN_IN_NOTICE_ACTION_BUTTON),
      content::EvalJs(manager->overlay_contents(),
                      "document.getElementById('geicSignInButton').textContent."
                      "trim()"));

  // Click Sign-In on the overlay: opens a foreground sign-in tab with
  // `auth_popout=1` and `provider_name` attached.
  tabs::TabInterface* signin_tab = nullptr;
  {
    GlicTestTabAddedWaiter waiter(GetProfile());
    ClickOverlayElement(manager->overlay_contents(), "#geicSignInButton");
    signin_tab = waiter.Wait();
  }
  ASSERT_TRUE(signin_tab);
  EXPECT_EQ(tab_list->GetTabCount(), 2);
  EXPECT_EQ(tab_list->GetActiveTab(), signin_tab);
  ASSERT_TRUE(content::WaitForLoadStop(signin_tab->GetContents()));

  const GURL opened_url = signin_tab->GetContents()->GetLastCommittedURL();
  EXPECT_EQ(opened_url.host(), "auth.cloud.google");
  EXPECT_EQ(opened_url.path(), "/select-session");
  EXPECT_NE(opened_url.query().find("provider_name=locations%2Fglobal%2F"
                                    "workforcePools%2Fpool-1%2Fproviders%2F"
                                    "idp-1"),
            std::string::npos);
  EXPECT_NE(opened_url.query().find("auth_popout%3D1"), std::string::npos);

  // Simulate the user completing sign-in in the tab, which redirects back to
  // `vertexaisearch.cloud.google/side-panel?...&csesidx=7&auth_popout=1`.
  const GURL completed_url(
      "https://vertexaisearch.cloud.google/side-panel?"
      "configId=cfg-1&csesidx=7&auth_popout=1");
  signin_tab->GetContents()->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(completed_url));

  // `GeicSignInController::SignInObserver` detects `csesidx=7`, closes the
  // sign-in tab, restores focus to `initial_tab`, clears the sign-in error
  // state, and reloads the side-panel guest with `&csesidx=7`.
  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_EQ(tab_list->GetTabCount(), 1);
  EXPECT_EQ(tab_list->GetActiveTab(), initial_tab);
  EXPECT_EQ(manager->error_type(), std::nullopt);
  EXPECT_EQ(manager->guest_state(),
            GlicWebContentsManagerImpl::GuestState::kReady);
  if (auto* side_panel = GlicSidePanelCoordinator::GetForTab(initial_tab);
      side_panel && side_panel->SupportsPeek()) {
    // On non-desktop Android (`SupportsPeek()`), switching away to the sign-in
    // tab and returning to `initial_tab` restores the bottom sheet in peek mode
    // (`kAttachedHidden`); expand the side panel to display the guest.
    instance->Show(ShowOptions::ForSidePanel(*initial_tab));
  }
  ASSERT_OK(
      RunUntilEqual([&]() { return manager->state(); },
                    GlicWebContentsManagerImpl::DisplayState::kShowingGuest));
  EXPECT_NE(manager->guest_contents()->GetLastCommittedURL().query().find(
                "csesidx=7"),
            std::string::npos);
}

IN_PROC_BROWSER_TEST_F(
    GlicWebContentsManagerGeicSignInOverlayBrowserTest,
    GeicSignInOverlayReusesExistingSignInTabOnRepeatedClick) {
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_EQ(tab_list->GetTabCount(), 1);
  tabs::TabInterface* initial_tab = tab_list->GetActiveTab();
  ASSERT_TRUE(initial_tab);

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kSignIn, instance));

  tabs::TabInterface* signin_tab = nullptr;
  {
    GlicTestTabAddedWaiter waiter(GetProfile());
    manager->GetOverlayPageHandlerForTesting()->OnSignInClicked();
    signin_tab = waiter.Wait();
  }
  ASSERT_TRUE(signin_tab);
  ASSERT_TRUE(content::WaitForLoadStop(signin_tab->GetContents()));
  EXPECT_EQ(tab_list->GetTabCount(), 2);
  EXPECT_EQ(tab_list->GetActiveTab(), signin_tab);

  // Switch back to the original tab and click Sign-In again: must reactivate
  // the existing sign-in tab without opening a duplicate.
  tab_list->ActivateTab(initial_tab->GetHandle());
  ASSERT_EQ(tab_list->GetActiveTab(), initial_tab);

  manager->GetOverlayPageHandlerForTesting()->OnSignInClicked();
  EXPECT_EQ(tab_list->GetTabCount(), 2);
  EXPECT_EQ(tab_list->GetActiveTab(), signin_tab);

  // Because `GeicSignInController` is Profile-scoped, the sign-in tab and its
  // observer survive `Host::Hibernate()` (e.g. during a slow >20s SSO flow),
  // and completing sign-in wakes the host and loads the guest with `csesidx`.
  instance->host().Hibernate();
  EXPECT_FALSE(instance->host().IsAwake());

  const GURL completed_url(
      "https://vertexaisearch.cloud.google/side-panel?"
      "configId=cfg-1&csesidx=9&auth_popout=1");
  signin_tab->GetContents()->GetController().LoadURLWithParams(
      content::NavigationController::LoadURLParams(completed_url));

  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_TRUE(instance->host().IsAwake());
  EXPECT_EQ(tab_list->GetTabCount(), 1);
  EXPECT_EQ(tab_list->GetActiveTab(), initial_tab);
  auto* awakened_manager = GetContentsManager(instance);
  ASSERT_TRUE(awakened_manager);
  EXPECT_NE(
      awakened_manager->guest_contents()->GetLastCommittedURL().query().find(
          "csesidx=9"),
      std::string::npos);
}

class GlicWebContentsManagerGeicCustomProductNameSignInOverlayBrowserTest
    : public GlicWebContentsManagerGeicSignInOverlayBrowserTest {
 public:
  GlicWebContentsManagerGeicCustomProductNameSignInOverlayBrowserTest()
      : GlicWebContentsManagerGeicSignInOverlayBrowserTest("Gemini") {}
};

IN_PROC_BROWSER_TEST_F(
    GlicWebContentsManagerGeicCustomProductNameSignInOverlayBrowserTest,
    InterpolatesConfiguredGeicProductNameInSignInOverlay) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);

  ASSERT_OK(WaitForOverlayErrorPanel(mojom::ErrorPanelType::kSignIn, instance));
  ASSERT_TRUE(WaitForOverlayElementVisible(manager->overlay_contents(),
                                           "#geicSignInPanel"));
  EXPECT_EQ(
      l10n_util::GetStringFUTF8(IDS_GEIC_SIGN_IN_NOTICE_HEADER, u"Gemini"),
      content::EvalJs(
          manager->overlay_contents(),
          "document.getElementById('geicSignInHeadline').textContent."
          "trim()"));
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       NavigatingToUntrustedOriginRevokesApi) {
  // Allow b.com to load in the guest, but do not grant it Glic API access.
  base::CommandLine::ForCurrentProcess()->AppendSwitchASCII(
      ::switches::kGlicAllowedOrigins,
      "https://gemini.google.com " +
          embedded_https_test_server().GetOrigin("b.com").Serialize());

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  EXPECT_TRUE(instance->host().IsWebClientConnected());

  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_TRUE(guest_contents);

  TestHostObserver observer(instance->host());
  const GURL untrusted_guest_url = embedded_https_test_server().GetURL(
      "b.com", "/glic/browser_tests/minimal_client.html");
  ASSERT_TRUE(content::NavigateToURL(guest_contents, untrusted_guest_url));

  ASSERT_OK(WaitForErrorPanelType(mojom::ErrorPanelType::kError, instance));
  EXPECT_EQ(observer.last_error_reason(),
            ClientLoadErrorReason::kGuestApiNotAllowed);
  EXPECT_FALSE(instance->host().IsWebClientConnected());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerWebUiLoaderOverlayBrowserTest,
                       OverlayUserInteractionNotifiesHostObservers) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_TRUE(manager);
  content::WebContents* overlay = manager->overlay_contents();
  ASSERT_NE(nullptr, overlay);
  ASSERT_TRUE(content::WaitForLoadStop(overlay));
  content::SimulateEndOfPaintHoldingOnPrimaryMainFrame(overlay);

  content::RenderWidgetHost* rwh =
      overlay->GetPrimaryMainFrame()->GetRenderWidgetHost();
  ASSERT_NE(nullptr, rwh);

  TestHostObserver observer(instance->host());

  auto send_key = [&](ui::KeyboardCode key_code, int modifiers) {
    input::NativeWebKeyboardEvent key_event(
        blink::WebInputEvent::Type::kRawKeyDown, modifiers,
        base::TimeTicks::Now());
    key_event.windows_key_code = key_code;
    rwh->ForwardKeyboardEvent(key_event);
  };

  // Bare modifier keys do not count as direct panel interaction.
  send_key(ui::VKEY_SHIFT, blink::WebInputEvent::kShiftKey);
  send_key(ui::VKEY_CONTROL, blink::WebInputEvent::kControlKey);
  EXPECT_EQ(observer.panel_interaction_count(), 0);

  // Direct click on the WebUI loading overlay notifies host observers.
  blink::WebMouseEvent mouse_event(blink::WebInputEvent::Type::kMouseDown,
                                   blink::WebInputEvent::kNoModifiers,
                                   base::TimeTicks::Now());
  mouse_event.button = blink::WebMouseEvent::Button::kLeft;
  mouse_event.SetPositionInWidget(10, 10);
  mouse_event.click_count = 1;
  rwh->ForwardMouseEvent(mouse_event);
  mouse_event.SetType(blink::WebInputEvent::Type::kMouseUp);
  rwh->ForwardMouseEvent(mouse_event);
  EXPECT_EQ(observer.panel_interaction_count(), 1);

  // Regular typing and platform paste chords on the overlay also count.
  send_key(ui::VKEY_A, blink::WebInputEvent::kNoModifiers);
  EXPECT_EQ(observer.panel_interaction_count(), 2);

#if BUILDFLAG(IS_MAC)
  constexpr int kPasteModifier = blink::WebInputEvent::kMetaKey;
#else
  constexpr int kPasteModifier = blink::WebInputEvent::kControlKey;
#endif
  send_key(ui::VKEY_V, kPasteModifier);
  EXPECT_EQ(observer.panel_interaction_count(), 3);
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       GuestCaptureHoldPersistsWhileAwaitingResponse) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);
  auto* actor_task_manager = instance->GetActorTaskManager();
  ASSERT_NE(actor_task_manager, nullptr);
  content::WebContents* guest = manager->guest_contents();
  ASSERT_NE(guest, nullptr);

  EXPECT_FALSE(guest->IsBeingCaptured());

  // Prompt submitted and actuation starts: guest is held awake.
  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponding(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kExplicit);
  actor_task_manager->NotifyActuatingChangedForTesting(true);
  EXPECT_TRUE(guest->IsBeingCaptured());

  // Actuation stops while trailing final response is still in flight: hold
  // must stay active so hidden guest WebContents does not freeze.
  actor_task_manager->NotifyActuatingChangedForTesting(false);
  EXPECT_TRUE(guest->IsBeingCaptured());

  // Response completes: hold is released.
  instance->OnConversationStatusChanged(
      mojom::ConversationStatus::NewResponseReady(std::monostate{}),
      Host::InstanceDelegate::ConversationStatusSource::kExplicit);
  EXPECT_FALSE(guest->IsBeingCaptured());
}

IN_PROC_BROWSER_TEST_F(GlicWebContentsManagerImplBrowserTest,
                       GuestCaptureHoldReappliedAcrossReload) {
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  auto* manager = GetContentsManager(instance);
  ASSERT_NE(manager, nullptr);
  auto* actor_task_manager = instance->GetActorTaskManager();
  ASSERT_NE(actor_task_manager, nullptr);
  ASSERT_NE(manager->guest_contents(), nullptr);
  base::WeakPtr<content::WebContents> initial_guest =
      manager->guest_contents()->GetWeakPtr();

  actor_task_manager->NotifyActuatingChangedForTesting(true);
  EXPECT_TRUE(initial_guest->IsBeingCaptured());

  // Reloading recreates the GlicGuestContentsManager and guest WebContents; the
  // new manager subscribes on attach and re-applies the active actuation hold.
  instance->host().Reload();
  auto* reloaded_manager = GetContentsManager(instance);
  ASSERT_NE(reloaded_manager, nullptr);
  EXPECT_FALSE(initial_guest);
  content::WebContents* reloaded_guest = reloaded_manager->guest_contents();
  ASSERT_NE(reloaded_guest, nullptr);
  EXPECT_TRUE(reloaded_guest->IsBeingCaptured());

  actor_task_manager->NotifyActuatingChangedForTesting(false);
  EXPECT_FALSE(reloaded_guest->IsBeingCaptured());
}

class GlicWindowCreationBrowserTest
    : public GlicWebContentsManagerImplBrowserTest {
 public:
  void SetUpOnMainThread() override {
    embedded_https_test_server().RegisterRequestHandler(base::BindRepeating(
        &GlicWindowCreationBrowserTest::HandleRequest, base::Unretained(this)));
    GlicWebContentsManagerImplBrowserTest::SetUpOnMainThread();
  }

 protected:
  std::unique_ptr<net::test_server::HttpResponse> HandleRequest(
      const net::test_server::HttpRequest& request) {
    if (request.relative_url == "/window-creation/set-cookies") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->AddCustomHeader(
          "Set-Cookie", "strict_cookie=1; Path=/; Secure; SameSite=Strict");
      response->AddCustomHeader("Set-Cookie",
                                "lax_cookie=1; Path=/; Secure; SameSite=Lax");
      response->set_content("<html><body>cookies set</body></html>");
      return response;
    }
    if (request.relative_url == "/window-creation/iframe") {
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content("<html><body>canvas iframe</body></html>");
      return response;
    }
    if (base::StartsWith(request.relative_url, "/window-creation/target")) {
      {
        base::AutoLock auto_lock(lock_);
        auto find_header = [&](std::string_view name) {
          auto it = request.headers.find(std::string(name));
          return it != request.headers.end() ? it->second : std::string();
        };
        last_cookie_header_ = find_header("Cookie");
        last_sec_fetch_site_ = find_header("Sec-Fetch-Site");
        last_sec_fetch_user_ = find_header("Sec-Fetch-User");
      }
      auto response = std::make_unique<net::test_server::BasicHttpResponse>();
      response->set_code(net::HTTP_OK);
      response->set_content_type("text/html");
      response->set_content("<html><body>target</body></html>");
      return response;
    }
    return nullptr;
  }

  void ClearCapturedHeaders() {
    base::AutoLock auto_lock(lock_);
    last_cookie_header_.clear();
    last_sec_fetch_site_.clear();
    last_sec_fetch_user_.clear();
  }

  std::string last_cookie_header() {
    base::AutoLock auto_lock(lock_);
    return last_cookie_header_;
  }
  std::string last_sec_fetch_site() {
    base::AutoLock auto_lock(lock_);
    return last_sec_fetch_site_;
  }
  std::string last_sec_fetch_user() {
    base::AutoLock auto_lock(lock_);
    return last_sec_fetch_user_;
  }

  int GetPopupCount() {
    int popup_count = 0;
    ProfileBrowserCollection::GetForProfile(GetProfile())
        ->ForEach([&popup_count](BrowserWindowInterface* browser) {
          if (browser->GetType() == BrowserWindowInterface::TYPE_POPUP) {
            popup_count++;
          }
          return true;
        });
    return popup_count;
  }

  void SetSameSiteCookiesForOrigin(std::string_view hostname) {
    const GURL set_cookies_url = embedded_https_test_server().GetURL(
        hostname, "/window-creation/set-cookies");
    ASSERT_TRUE(content::NavigateToURL(
        GetTabListInterface()->GetActiveTab()->GetContents(), set_cookies_url));
  }

 private:
  base::Lock lock_;
  std::string last_cookie_header_ GUARDED_BY(lock_);
  std::string last_sec_fetch_site_ GUARDED_BY(lock_);
  std::string last_sec_fetch_user_ GUARDED_BY(lock_);
};

IN_PROC_BROWSER_TEST_F(GlicWindowCreationBrowserTest,
                       MaybeHandleGlicWindowCreation_PreservesInitiator) {
  SetSameSiteCookiesForOrigin("127.0.0.1");
  SetSameSiteCookiesForOrigin("b.com");

  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance, OpenGlicForActiveTab());
  ASSERT_OK(WaitForGlicClient(instance));
  content::RenderFrameHost* guest_rfh = instance->host().GetGuestMainFrame();
  ASSERT_NE(guest_rfh, nullptr);
  ASSERT_FALSE(guest_rfh->GetLastCommittedOrigin().opaque());

  blink::mojom::WindowFeatures default_features;
  const GURL cross_site_tab_url =
      embedded_https_test_server().GetURL("b.com", "/window-creation/target?1");

  // Rejects null opener, missing user_gesture, non-Glic opener, invalid URL,
  // and non-HTTP(S) URL.
  const url::Origin guest_origin = guest_rfh->GetLastCommittedOrigin();
  EXPECT_FALSE(glic::MaybeHandleGlicWindowCreation(
      nullptr, cross_site_tab_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab, default_features,
      /*user_gesture=*/true, guest_origin));
  EXPECT_FALSE(glic::MaybeHandleGlicWindowCreation(
      guest_rfh, cross_site_tab_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab, default_features,
      /*user_gesture=*/false, guest_origin));
  content::RenderFrameHost* non_glic_rfh = GetTabListInterface()
                                               ->GetActiveTab()
                                               ->GetContents()
                                               ->GetPrimaryMainFrame();
  ASSERT_NE(non_glic_rfh, nullptr);
  EXPECT_FALSE(glic::MaybeHandleGlicWindowCreation(
      non_glic_rfh, cross_site_tab_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab, default_features,
      /*user_gesture=*/true, non_glic_rfh->GetLastCommittedOrigin()));
  EXPECT_FALSE(glic::MaybeHandleGlicWindowCreation(
      guest_rfh, GURL(), ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      default_features, /*user_gesture=*/true, guest_origin));
  EXPECT_FALSE(glic::MaybeHandleGlicWindowCreation(
      guest_rfh, GURL("chrome://settings"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab, default_features,
      /*user_gesture=*/true, guest_origin));

  // Cross-site new tab from guest: Sec-Fetch-Site=cross-site, no
  // SameSite=Strict cookies, initiator matches guest_rfh.
  {
    ClearCapturedHeaders();
    InitiatorCapturingNavigationObserver observer(cross_site_tab_url);
    observer.WatchExistingWebContents();
    observer.StartWatchingNewWebContents();

    EXPECT_TRUE(glic::MaybeHandleGlicWindowCreation(
        guest_rfh, cross_site_tab_url,
        ui::mojom::WindowOpenDisposition::kNewForegroundTab, default_features,
        /*user_gesture=*/true, guest_origin));
    observer.Wait();

    EXPECT_TRUE(observer.last_navigation_succeeded());
    EXPECT_TRUE(observer.last_is_renderer_initiated());
    EXPECT_EQ(observer.last_initiator_origin(), guest_origin);
    EXPECT_EQ(observer.last_initiator_frame_token(),
              guest_rfh->GetFrameToken());
    EXPECT_EQ(observer.last_initiator_process_id(),
              guest_rfh->GetProcess()->GetID());
    EXPECT_TRUE(observer.last_has_initiator_navigation_state());
    content::WebContents* new_contents = observer.last_navigated_web_contents();
    ASSERT_NE(new_contents, nullptr);
    EXPECT_FALSE(new_contents->HasOpener());
    EXPECT_FALSE(guest_rfh->GetSiteInstance()->IsRelatedSiteInstance(
        new_contents->GetPrimaryMainFrame()->GetSiteInstance()));

    EXPECT_EQ(last_sec_fetch_site(), "cross-site");
    EXPECT_EQ(last_sec_fetch_user(), "?1");
    EXPECT_EQ(last_cookie_header().find("strict_cookie=1"), std::string::npos);
    EXPECT_NE(last_cookie_header().find("lax_cookie=1"), std::string::npos);
  }

  // Cross-site popup from guest: Sec-Fetch-Site=cross-site, no SameSite=Strict.
  {
    const GURL popup_url = embedded_https_test_server().GetURL(
        "b.com", "/window-creation/target?popup");
    ClearCapturedHeaders();
    InitiatorCapturingNavigationObserver observer(popup_url);
    observer.WatchExistingWebContents();
    observer.StartWatchingNewWebContents();
    BrowserCreatedWaiter popup_waiter;

    blink::mojom::WindowFeatures popup_features;
    popup_features.is_popup = true;
    popup_features.has_width = true;
    popup_features.has_height = true;
    popup_features.bounds = gfx::Rect(0, 0, 400, 400);
    EXPECT_TRUE(glic::MaybeHandleGlicWindowCreation(
        guest_rfh, popup_url, ui::mojom::WindowOpenDisposition::kNewPopup,
        popup_features,
        /*user_gesture=*/true, guest_origin));
    BrowserWindowInterface* popup = popup_waiter.Wait();
    ASSERT_TRUE(popup);
    EXPECT_EQ(popup->GetType(), BrowserWindowInterface::TYPE_POPUP);
    observer.Wait();

    EXPECT_TRUE(observer.last_navigation_succeeded());
    EXPECT_TRUE(observer.last_is_renderer_initiated());
    EXPECT_EQ(observer.last_initiator_origin(), guest_origin);
    content::WebContents* popup_contents =
        observer.last_navigated_web_contents();
    ASSERT_NE(popup_contents, nullptr);
    EXPECT_FALSE(popup_contents->HasOpener());
    EXPECT_FALSE(guest_rfh->GetSiteInstance()->IsRelatedSiteInstance(
        popup_contents->GetPrimaryMainFrame()->GetSiteInstance()));

    EXPECT_EQ(last_sec_fetch_site(), "cross-site");
    EXPECT_EQ(last_sec_fetch_user(), "?1");
    EXPECT_EQ(last_cookie_header().find("strict_cookie=1"), std::string::npos);
    EXPECT_NE(last_cookie_header().find("lax_cookie=1"), std::string::npos);
  }

  // Same-origin new tab from guest: Sec-Fetch-Site=same-origin and
  // SameSite=Strict IS sent.
  {
    const GURL same_origin_url = embedded_https_test_server().GetURL(
        "127.0.0.1", "/window-creation/target?same_origin");
    ClearCapturedHeaders();
    InitiatorCapturingNavigationObserver observer(same_origin_url);
    observer.WatchExistingWebContents();
    observer.StartWatchingNewWebContents();

    EXPECT_TRUE(glic::MaybeHandleGlicWindowCreation(
        guest_rfh, same_origin_url,
        ui::mojom::WindowOpenDisposition::kNewForegroundTab, default_features,
        /*user_gesture=*/true, guest_origin));
    observer.Wait();

    EXPECT_TRUE(observer.last_navigation_succeeded());
    EXPECT_TRUE(observer.last_is_renderer_initiated());
    EXPECT_EQ(observer.last_initiator_origin(), guest_origin);
    EXPECT_EQ(last_sec_fetch_site(), "same-origin");
    EXPECT_NE(last_cookie_header().find("strict_cookie=1"), std::string::npos);
  }

  // Explicit opaque initiator_origin prevents attributing the navigation to
  // guest_rfh.
  {
    const GURL guest_origin_url = embedded_https_test_server().GetURL(
        "127.0.0.1", "/window-creation/target?opaque");
    ClearCapturedHeaders();
    InitiatorCapturingNavigationObserver observer(guest_origin_url);
    observer.WatchExistingWebContents();
    observer.StartWatchingNewWebContents();

    EXPECT_TRUE(glic::MaybeHandleGlicWindowCreation(
        guest_rfh, guest_origin_url,
        ui::mojom::WindowOpenDisposition::kNewForegroundTab, default_features,
        /*user_gesture=*/true, url::Origin()));
    observer.Wait();

    EXPECT_TRUE(observer.last_navigation_succeeded());
    EXPECT_TRUE(observer.last_is_renderer_initiated());
    ASSERT_TRUE(observer.last_initiator_origin().has_value());
    EXPECT_TRUE(observer.last_initiator_origin()->opaque());
    EXPECT_FALSE(observer.last_has_initiator_navigation_state());
    EXPECT_EQ(last_sec_fetch_site(), "cross-site");
    EXPECT_EQ(last_cookie_header().find("strict_cookie=1"), std::string::npos);
    EXPECT_NE(last_cookie_header().find("lax_cookie=1"), std::string::npos);
  }
}

// Android does not support detached floating Glic windows.
#if !BUILDFLAG(IS_ANDROID)
IN_PROC_BROWSER_TEST_F(
    GlicWindowCreationBrowserTest,
    WindowOpenFromGuestAndCanvasSubframe_EnforcesInitiatorAndUserGesture) {
  SetSameSiteCookiesForOrigin("127.0.0.1");
  SetSameSiteCookiesForOrigin("b.com");

  // Use a detached floating Glic window so opening foreground tabs does not
  // hide the side panel and detach GlicView from the guest WebContents.
  ASSERT_OK_AND_ASSIGN(GlicInstanceImpl * instance,
                       OpenGlicForActiveTabAndDetach());
  ASSERT_OK(WaitForGlicClient(instance));
  content::WebContents* guest_contents = instance->host().web_client_contents();
  ASSERT_NE(guest_contents, nullptr);
  content::RenderFrameHost* guest_rfh = instance->host().GetGuestMainFrame();
  ASSERT_NE(guest_rfh, nullptr);

  // 1. Guest main frame window.open() (cross-site) with user gesture.
  {
    const GURL target_url = embedded_https_test_server().GetURL(
        "b.com", "/window-creation/target?guest_open");
    ClearCapturedHeaders();
    InitiatorCapturingNavigationObserver observer(target_url);
    observer.WatchExistingWebContents();
    observer.StartWatchingNewWebContents();

    EXPECT_EQ(false, content::EvalJs(guest_rfh,
                                     content::JsReplace(
                                         R"js(!!window.open($1, '_blank'))js",
                                         target_url)));
    observer.Wait();

    EXPECT_TRUE(observer.last_navigation_succeeded());
    EXPECT_TRUE(observer.last_is_renderer_initiated());
    EXPECT_EQ(observer.last_initiator_origin(),
              guest_rfh->GetLastCommittedOrigin());
    EXPECT_EQ(last_sec_fetch_site(), "cross-site");
    EXPECT_EQ(last_sec_fetch_user(), "?1");
    EXPECT_EQ(last_cookie_header().find("strict_cookie=1"), std::string::npos);
    EXPECT_NE(last_cookie_header().find("lax_cookie=1"), std::string::npos);
  }

  // 2. Embed a cross-origin iframe (simulating a Canvas subframe) inside the
  // guest and verify its window.open() targeting the guest's own origin is
  // attributed to the iframe's origin (cross-site), not the guest's or browser.
  const GURL iframe_url =
      embedded_https_test_server().GetURL("b.com", "/window-creation/iframe");
  ASSERT_TRUE(content::ExecJs(guest_rfh, content::JsReplace(R"js(
          new Promise((resolve, reject) => {
            const f = document.createElement('iframe');
            f.src = $1;
            f.onload = () => resolve(true);
            f.onerror = () => reject('iframe load failed');
            document.body.appendChild(f);
          })
      )js",
                                                            iframe_url)));
  content::RenderFrameHost* canvas_rfh = content::ChildFrameAt(guest_rfh, 0);
  ASSERT_NE(canvas_rfh, nullptr);
  ASSERT_EQ(canvas_rfh->GetLastCommittedOrigin(),
            url::Origin::Create(iframe_url));

  {
    const GURL guest_origin_target = embedded_https_test_server().GetURL(
        "127.0.0.1", "/window-creation/target?from_canvas");
    ClearCapturedHeaders();
    InitiatorCapturingNavigationObserver observer(guest_origin_target);
    observer.WatchExistingWebContents();
    observer.StartWatchingNewWebContents();

    EXPECT_EQ(false, content::EvalJs(canvas_rfh,
                                     content::JsReplace(
                                         R"js(!!window.open($1, '_blank'))js",
                                         guest_origin_target)));
    observer.Wait();

    EXPECT_TRUE(observer.last_navigation_succeeded());
    EXPECT_TRUE(observer.last_is_renderer_initiated());
    EXPECT_EQ(observer.last_initiator_origin(),
              canvas_rfh->GetLastCommittedOrigin());
    EXPECT_EQ(observer.last_initiator_frame_token(),
              canvas_rfh->GetFrameToken());
    EXPECT_EQ(observer.last_initiator_process_id(),
              canvas_rfh->GetProcess()->GetID());
    EXPECT_EQ(last_sec_fetch_site(), "cross-site");
    EXPECT_EQ(last_cookie_header().find("strict_cookie=1"), std::string::npos);
    EXPECT_NE(last_cookie_header().find("lax_cookie=1"), std::string::npos);
  }

  // 2b. <a target="_blank" rel="noopener"> from the Canvas iframe
  // (OpenURLFromTab path) is also attributed to the iframe's origin, not the
  // guest's or browser.
  {
    const GURL guest_origin_link_target = embedded_https_test_server().GetURL(
        "127.0.0.1", "/window-creation/target?from_canvas_link");
    ClearCapturedHeaders();
    InitiatorCapturingNavigationObserver observer(guest_origin_link_target);
    observer.WatchExistingWebContents();
    observer.StartWatchingNewWebContents();

    ASSERT_TRUE(content::ExecJs(canvas_rfh,
                                content::JsReplace(R"js(
            const a = document.createElement('a');
            a.href = $1;
            a.target = '_blank';
            a.rel = 'noopener';
            document.body.appendChild(a);
            a.click();
        )js",
                                                   guest_origin_link_target)));
    observer.Wait();

    EXPECT_TRUE(observer.last_navigation_succeeded());
    EXPECT_TRUE(observer.last_is_renderer_initiated());
    EXPECT_EQ(observer.last_initiator_origin(),
              canvas_rfh->GetLastCommittedOrigin());
    EXPECT_FALSE(canvas_rfh->HasTransientUserActivation());
    EXPECT_EQ(last_sec_fetch_site(), "cross-site");
    EXPECT_EQ(last_cookie_header().find("strict_cookie=1"), std::string::npos);
    EXPECT_NE(last_cookie_header().find("lax_cookie=1"), std::string::npos);
  }

  // 2c. A single user gesture can only spawn one window: a second window.open()
  // in the same activation is blocked.
  {
    const int tab_count_before = GetTabListInterface()->GetTabCount();
    const GURL first_url = embedded_https_test_server().GetURL(
        "b.com", "/window-creation/target?first_of_two");
    const GURL second_url = embedded_https_test_server().GetURL(
        "b.com", "/window-creation/target?second_blocked");
    InitiatorCapturingNavigationObserver observer(first_url);
    observer.WatchExistingWebContents();
    observer.StartWatchingNewWebContents();

    ASSERT_TRUE(
        content::ExecJs(canvas_rfh, content::JsReplace(R"js(
            window.open($1, '_blank');
            window.open($2, '_blank');
        )js",
                                                       first_url, second_url)));
    observer.Wait();
    EXPECT_FALSE(canvas_rfh->HasTransientUserActivation());
    EXPECT_EQ(GetTabListInterface()->GetTabCount(), tab_count_before + 1);
  }

  // 3. window.open() without user gesture from guest or Canvas iframe is
  // blocked and does not open any tab or popup.
  {
    const int tab_count_before = GetTabListInterface()->GetTabCount();
    const int popup_count_before = GetPopupCount();
    const GURL blocked_url = embedded_https_test_server().GetURL(
        "b.com", "/window-creation/target?blocked");

    EXPECT_EQ(false, content::EvalJs(
                         canvas_rfh,
                         content::JsReplace(
                             R"js(!!window.open($1, '_blank'))js", blocked_url),
                         content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    EXPECT_EQ(
        false,
        content::EvalJs(
            canvas_rfh,
            content::JsReplace(
                R"js(!!window.open($1, 'popup', 'width=400,height=400'))js",
                blocked_url),
            content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    EXPECT_EQ(false, content::EvalJs(
                         guest_rfh,
                         content::JsReplace(
                             R"js(!!window.open($1, '_blank'))js", blocked_url),
                         content::EXECUTE_SCRIPT_NO_USER_GESTURE));
    EXPECT_EQ(GetTabListInterface()->GetTabCount(), tab_count_before);
    EXPECT_EQ(GetPopupCount(), popup_count_before);
  }
}
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace glic
