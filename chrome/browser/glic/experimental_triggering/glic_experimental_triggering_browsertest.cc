// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <cstdint>
#include <string>

#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_converters.h"
#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_coordinator.h"
#include "chrome/browser/glic/experimental_triggering/glic_experimental_triggering_metrics.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_instance.h"
#include "chrome/browser/glic/public/glic_keyed_service.h"
#include "chrome/browser/glic/public/glic_keyed_service_factory.h"
#include "chrome/browser/glic/public/glic_provider_metrics.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/glic_test_util.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/common/chrome_features.h"
#include "components/prefs/pref_service.h"
#include "components/sharing_message/proto/glic_experimental_triggering.pb.h"
#include "content/public/test/browser_test.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/functional/callback_helpers.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/glic/host/glic_ui.h"
#include "chrome/browser/glic/public/service/glic_instance_coordinator.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/create_browser_window.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "ui/gfx/geometry/rect.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "ash/wm/window_pin_util.h"
#include "base/test/metrics/histogram_tester.h"
#include "chrome/browser/glic/browser_ui/glic_modal.h"
#include "chrome/browser/glic/experimental_opt_in/glic_experimental_opt_in_controller.h"
#include "chrome/common/webui_url_constants.h"
#include "ui/aura/window.h"
#endif

namespace glic {

#if !BUILDFLAG(IS_ANDROID)
using GlicExperimentalTriggeringBrowserTest = GlicBrowserTest;

IN_PROC_BROWSER_TEST_F(
    GlicExperimentalTriggeringBrowserTest,
    ExperimentalTriggeringWithFocusedPwaDoesNotCreateNewWindow) {
  GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass;
  auto* glic_service = GlicKeyedServiceFactory::GetGlicKeyedService(
      GetProfile(), /*create=*/true);
  ASSERT_TRUE(glic_service);
  glic_service->enabling().SetCompletedFre(glic::prefs::FreStatus::kCompleted);
  glic_service->enabling().SetUserEnabledActuationOnWeb(true);
  glic_service->enabling().SetExperimentalTriggeringEnabled(true);

  // 1. Create and show a PWA app window.
  BrowserWindowInterface* app_browser =
      CreateBrowserWindow(BrowserWindowCreateParams::CreateForApp(
          "test_app", /*trusted_source=*/true, gfx::Rect(), GetProfile(),
          /*user_gesture=*/true));
  app_browser->GetWindow()->Show();

  // 2. Experimental triggering request fires while PWA window is focused.
  GlicExperimentalTriggeringCoordinator coordinator(GetProfile());
  ExperimentalTriggeringRequest request;
  request.version = 1;
  request.context_id = "test_context";
  request.task_metadata = TaskMetadata{.conversation_id = "conv_123"};
  request.payload = TriggerActuationRequest{.initial_prompt = "hello"};

  coordinator.OnRequest(
      "test_context", request,
      ScopedIncomingMessageResultLogger(
          GlicMetricReporter(GetProfile()),
          ScopedIncomingMessageResultLogger::Channel::kSharingMessage),
      base::DoNothing(), nullptr);

  // 3. Verify no new normal browser window was created.
  size_t normal_browser_count = 0;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* b) {
        if (b->GetProfile() == GetProfile() &&
            b->GetType() == BrowserWindowInterface::Type::TYPE_NORMAL) {
          normal_browser_count++;
        }
        return true;
      });
  EXPECT_EQ(1u, normal_browser_count);

  CloseBrowserSynchronously(app_browser);
}
#endif  // !BUILDFLAG(IS_ANDROID)

namespace {

using ::testing::Contains;
using ::testing::IsEmpty;
using ::testing::IsSupersetOf;
using ::testing::Key;
using ::testing::Not;
using ::testing::Pair;

void OptInProfileForExperimentalTriggering(Profile* profile) {
  auto* glic_service =
      GlicKeyedServiceFactory::GetGlicKeyedService(profile, /*create=*/true);
  ASSERT_TRUE(glic_service);
  profile->GetPrefs()->SetInteger(
      glic::prefs::kGlicSparkPolicySettings,
      static_cast<int>(glic::prefs::GlicSparkPolicyState::kEnabled));
  glic_service->enabling().SetCompletedFre(glic::prefs::FreStatus::kCompleted);
  glic_service->enabling().SetUserEnabledActuationOnWeb(true);
  glic_service->enabling().SetExperimentalTriggeringEnabled(true);
}

components_sharing_message::GlicExperimentalTriggering
CreateTriggerActuationProto(const std::string& context_id) {
  components_sharing_message::GlicExperimentalTriggering proto;
  proto.set_context_id(context_id);
  proto.set_glic_experimental_triggering_version(
      GlicEnabling::kExperimentalTriggeringProtocolVersion);
  proto.mutable_task_metadata()->set_sender_sequence_number(1);
  proto.mutable_task_metadata()->set_conversation_id("conv_123");
  proto.mutable_request()
      ->mutable_trigger_actuation_request()
      ->set_initial_prompt("hello");
  return proto;
}

}  // namespace

#if !BUILDFLAG(IS_ANDROID)
// End-to-end integration test driving `GlicExperimentalTriggeringCoordinator`
// through the real `GlicKeyedService`, `GlicInvokeHandler`, `Host`, and
// `chrome://glic` WebUI (`glic_app_controller.ts`) when offline.
class GlicExperimentalTriggeringOfflineWebUiBrowserTest
    : public GlicBrowserTest {
 public:
  GlicExperimentalTriggeringOfflineWebUiBrowserTest() {
    GlicUI::simulate_no_connection_for_testing();
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlicActor,
                              features::kGlicExperimentalTriggering,
                              features::kGlicActorPolicyControlExemption},
        /*disabled_features=*/{::features::kGlicIgnoreOfflineState,
                               features::kGlicNoWebview});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicExperimentalTriggeringOfflineWebUiBrowserTest,
    ForegroundPreparedTabOfflineFailurePopulatesPanelOpenAndLoadErrorMetadata) {
  GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass;
  OptInProfileForExperimentalTriggering(GetProfile());

  tabs::TabInterface* active_tab = GetTabListInterface()->GetActiveTab();
  ASSERT_TRUE(active_tab);

  GlicExperimentalTriggeringCoordinator coordinator(GetProfile());
  base::test::TestFuture<ExperimentalTriggeringResponse> update_future;
  ExperimentalTriggeringRequest domain_request =
      ProtoToRequest(CreateTriggerActuationProto("test_context"));
  domain_request.context_id = "test_context";
  auto start_response = coordinator.OnRequest(
      "test_context", domain_request,
      ScopedIncomingMessageResultLogger(
          GlicMetricReporter(GetProfile()),
          ScopedIncomingMessageResultLogger::Channel::kSharingMessage),
      update_future.GetRepeatingCallback(), active_tab);
  ASSERT_TRUE(start_response.has_value());
  ASSERT_TRUE(start_response->task_update.has_value());
  EXPECT_EQ(start_response->task_update->state, TaskUpdate::State::kStarting);
  EXPECT_TRUE(start_response->task_update->metadata.empty());

  ExperimentalTriggeringResponse failure = update_future.Take();
  ASSERT_TRUE(failure.task_update.has_value());
  EXPECT_EQ(failure.task_update->state, TaskUpdate::State::kFailed);
  EXPECT_EQ(failure.task_update->data,
            "Glic invocation failed: Client load error");

  const auto& metadata = failure.task_update->metadata;
  EXPECT_THAT(metadata, IsSupersetOf({
                            Pair("chrome_error_code", "GLIC_CLIENT_LOAD_ERROR"),
                            Pair("panel_opened", "1"),
                            Pair("client_connected", "0"),
                        }));
  EXPECT_THAT(metadata,
              Contains(Pair("chrome_invoke_diagnostics", Not(IsEmpty()))));
  EXPECT_THAT(metadata, Not(Contains(Key("t_to_client_connected_ms"))));
  EXPECT_THAT(metadata, Not(Contains(Key("t_to_first_response_ms"))));

  ASSERT_THAT(metadata, Contains(Key("t_to_panel_open_ms")));
  ASSERT_THAT(metadata, Contains(Key("t_to_terminal_ms")));
  int64_t panel_open_ms = -1;
  int64_t terminal_ms = -1;
  EXPECT_TRUE(
      base::StringToInt64(metadata.at("t_to_panel_open_ms"), &panel_open_ms));
  EXPECT_TRUE(
      base::StringToInt64(metadata.at("t_to_terminal_ms"), &terminal_ms));
  EXPECT_GE(panel_open_ms, 0);
  EXPECT_GE(terminal_ms, panel_open_ms);
}
#endif  // !BUILDFLAG(IS_ANDROID)

// End-to-end integration test driving `GlicExperimentalTriggeringCoordinator`
// through the real `GlicInvokeHandler` on a background tab whose panel is
// hidden (`!instance->IsShowing()`), verifying that a hidden sign-in load
// failure fails immediately with `GLIC_CLIENT_LOAD_ERROR` and
// `panel_opened = "0"` rather than stalling on the 5-minute invocation timeout.
class GlicExperimentalTriggeringSignInWebUiBrowserTest
    : public GlicBrowserTest {
 public:
  GlicExperimentalTriggeringSignInWebUiBrowserTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlicActor,
                              features::kGlicExperimentalTriggering,
                              features::kGlicActorPolicyControlExemption},
        /*disabled_features=*/{
#if !BUILDFLAG(IS_ANDROID)
            features::kGlicNoWebview,
#endif
            ::features::kGlicBackgroundTriggering});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(
    GlicExperimentalTriggeringSignInWebUiBrowserTest,
    BackgroundTabHiddenSignInFailureFailsImmediatelyWithPanelClosedMetadata) {
  OptInProfileForExperimentalTriggering(GetProfile());
  InvalidateAccount(GetProfile());
  ASSERT_EQ(GlicEnabling::GetProfileReadyState(GetProfile()),
            mojom::ProfileReadyState::kSignInRequired);

  auto* tab_list = GetTabListInterface();
  const int initial_tab_count = tab_list->GetTabCount();

  GlicExperimentalTriggeringCoordinator coordinator(GetProfile());
  base::test::TestFuture<ExperimentalTriggeringResponse> update_future;
  base::test::TestFuture<std::optional<ExperimentalTriggeringResponse>>
      start_response_future;
  coordinator.OnProtoMessage(
      "test_context", CreateTriggerActuationProto("test_context"),
      ScopedIncomingMessageResultLogger(
          GlicMetricReporter(GetProfile()),
          ScopedIncomingMessageResultLogger::Channel::kSharingMessage),
      update_future.GetRepeatingCallback(),
      start_response_future.GetCallback());
  std::optional<ExperimentalTriggeringResponse> start_response =
      start_response_future.Take();
  ASSERT_TRUE(start_response.has_value());
  ASSERT_TRUE(start_response->task_update.has_value());
  EXPECT_EQ(start_response->task_update->state, TaskUpdate::State::kStarting);

  ExperimentalTriggeringResponse failure = update_future.Take();
  ASSERT_TRUE(failure.task_update.has_value());
  EXPECT_EQ(failure.task_update->state, TaskUpdate::State::kFailed);
  EXPECT_EQ(failure.task_update->data,
            "Glic invocation failed: Client load error");

  ASSERT_EQ(tab_list->GetTabCount(), initial_tab_count + 1);
  tabs::TabInterface* background_tab = tab_list->GetTab(initial_tab_count);
  ASSERT_TRUE(background_tab);
  EXPECT_FALSE(background_tab->IsActivated());

  GlicInstance* instance =
      GlicKeyedService::Get(GetProfile())->GetInstanceForTab(background_tab);
  ASSERT_TRUE(instance);
  EXPECT_FALSE(instance->IsShowing());

  const auto& metadata = failure.task_update->metadata;
  EXPECT_THAT(metadata, IsSupersetOf({
                            Pair("chrome_error_code", "GLIC_CLIENT_LOAD_ERROR"),
                            Pair("panel_opened", "0"),
                            Pair("client_connected", "0"),
                        }));
  EXPECT_THAT(metadata,
              Contains(Pair("chrome_invoke_diagnostics", Not(IsEmpty()))));
  EXPECT_THAT(metadata, Not(Contains(Key("t_to_panel_open_ms"))));
  EXPECT_THAT(metadata, Not(Contains(Key("t_to_client_connected_ms"))));
  EXPECT_THAT(metadata, Contains(Key("t_to_terminal_ms")));
}

#if !BUILDFLAG(IS_ANDROID)
class GlicExperimentalTriggeringLockedFullscreenBrowserTest
    : public GlicBrowserTest {
 public:
  GlicExperimentalTriggeringLockedFullscreenBrowserTest() {
    feature_list_.InitWithFeatures(
        /*enabled_features=*/{features::kGlicActor,
                              features::kGlicExperimentalTriggering,
                              features::kGlicActorPolicyControlExemption},
        /*disabled_features=*/{});
  }

 private:
  base::test::ScopedFeatureList feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicExperimentalTriggeringLockedFullscreenBrowserTest,
                       CancelsActiveSessionOnLockedFullscreenNotification) {
  GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass;
  OptInProfileForExperimentalTriggering(GetProfile());

  GlicExperimentalTriggeringCoordinator coordinator(GetProfile());
  base::test::TestFuture<ExperimentalTriggeringResponse> update_future;
  ExperimentalTriggeringRequest request;
  request.version = 1;
  request.context_id = "locked_fullscreen_active_session";
  request.task_metadata = TaskMetadata{
      .conversation_id = "conv_1",
      .sender_sequence_number = 0,
  };
  request.payload = TriggerActuationRequest{.initial_prompt = "hello"};

  std::optional<ExperimentalTriggeringResponse> start_response =
      coordinator.OnRequest(
          "locked_fullscreen_active_session", request,
          ScopedIncomingMessageResultLogger(
              GlicMetricReporter(GetProfile()),
              ScopedIncomingMessageResultLogger::Channel::kSharingMessage),
          update_future.GetRepeatingCallback(), /*prepared_tab=*/nullptr);
  ASSERT_TRUE(start_response.has_value());
  ASSERT_TRUE(start_response->task_update.has_value());
  EXPECT_EQ(start_response->task_update->state, TaskUpdate::State::kStarting);
  ASSERT_EQ(coordinator.GetUpdatesHandlerMapSizeForTesting(), 1u);

  service()->CloseAllForLockedFullscreen();

  ASSERT_TRUE(update_future.IsReady());
  ExperimentalTriggeringResponse update = update_future.Take();
  ASSERT_TRUE(update.task_update.has_value());
  EXPECT_EQ(update.task_update->state, TaskUpdate::State::kFailed);
  EXPECT_EQ(update.task_update->data,
            "Browser entered locked fullscreen mode.");
  ASSERT_OK(RunUntilEqual(
      [&]() { return coordinator.GetUpdatesHandlerMapSizeForTesting(); },
      size_t{0}));
  EXPECT_FALSE(update_future.IsReady());
  EXPECT_FALSE(service()->instance_coordinator().IsAnyPanelShowing());
}

#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(GlicExperimentalTriggeringLockedFullscreenBrowserTest,
                       ExperimentalOptInAndTriggeringRefusedWhenLocked) {
  GlicEnabling::ScopedBypassEnablementChecksForTesting scoped_glic_bypass;
  service()->enabling().SetCompletedFre(glic::prefs::FreStatus::kCompleted);
  service()->enabling().SetExperimentalTriggeringEnabled(false);

  // Open a background Gemini tab matching the experimental opt-in focus hosts,
  // then keep a separate exam tab active before entering locked fullscreen.
  TabListInterface* tab_list = GetTabListInterface();
  ASSERT_TRUE(tab_list);
  tabs::TabInterface* gemini_tab =
      tab_list->OpenTab(GURL("https://gemini.google.com/app"), /*index=*/-1,
                        /*foreground=*/false);
  ASSERT_TRUE(gemini_tab);
  content::WebContents* gemini_contents = gemini_tab->GetContents();
  ASSERT_TRUE(gemini_contents);
  tabs::TabInterface* exam_tab = tab_list->GetActiveTab();
  ASSERT_TRUE(exam_tab);
  ASSERT_NE(exam_tab, gemini_tab);
  const int tab_count_before_lock = tab_list->GetTabCount();

  aura::Window* native_window = GetBrowser()->GetWindow()->GetNativeWindow();
  ash::PinWindow(native_window, /*trusted=*/true);

  // Opt-in WebContents discovery must not pick the background Gemini tab or
  // open a fallback tab while locked fullscreen.
  EXPECT_EQ(service()->opt_in_controller().GetOrCreateSuitableWebContents(),
            nullptr);
  EXPECT_EQ(tab_list->GetTabCount(), tab_count_before_lock);

  // Direct ShowDialog() targeting the background Gemini tab must not switch
  // tabs or open a dialog.
  base::test::TestFuture<bool> opt_in_result;
  service()->opt_in_controller().ShowDialog(gemini_contents,
                                            opt_in_result.GetCallback());
  EXPECT_FALSE(opt_in_result.Get());
  EXPECT_EQ(tab_list->GetActiveTab(), exam_tab);
  EXPECT_EQ(service()->opt_in_controller().GetDialogWidgetForTesting(),
            nullptr);

  // Shared GlicModal::Show() must also refuse while locked fullscreen.
  GlicModal::Params modal_params;
  modal_params.content_url = GURL(chrome::kChromeUIVersionURL);
  EXPECT_EQ(GlicModal::Show(*exam_tab, std::move(modal_params)), nullptr);

  // Cross-device DeviceOptInRequest arriving through the triggering
  // coordinator must fail immediately without switching tabs or showing UI.
  base::HistogramTester histogram_tester;
  GlicExperimentalTriggeringCoordinator coordinator(GetProfile());
  ExperimentalTriggeringRequest request;
  request.version = 1;
  request.context_id = "locked_fullscreen_opt_in";
  request.task_metadata = TaskMetadata{.sender_sequence_number = 0};
  request.payload = DeviceOptInRequest{.triggering_source = "ChromeOS"};

  std::optional<ExperimentalTriggeringResponse> response =
      coordinator.OnRequest(
          "locked_fullscreen_opt_in", request,
          ScopedIncomingMessageResultLogger(
              GlicMetricReporter(GetProfile()),
              ScopedIncomingMessageResultLogger::Channel::kSharingMessage),
          base::DoNothing(), /*prepared_tab=*/nullptr);

  ASSERT_TRUE(response.has_value());
  ASSERT_TRUE(response->device_opt_in_result.has_value());
  EXPECT_EQ(*response->device_opt_in_result, DeviceOptInResult::kFailed);
  EXPECT_EQ(tab_list->GetActiveTab(), exam_tab);
  EXPECT_EQ(service()->opt_in_controller().GetDialogWidgetForTesting(),
            nullptr);
  histogram_tester.ExpectUniqueSample(
      "Glic.ExperimentalTriggering.IncomingMessageResult.SharingMessage",
      GlicExperimentalTriggeringIncomingMessageResult::kLockedFullscreen, 1);

  ash::UnpinWindow(native_window);
}
#endif  // BUILDFLAG(IS_CHROMEOS)
#endif  // !BUILDFLAG(IS_ANDROID)

}  // namespace glic
