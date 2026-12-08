// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/permissions/permission_prompt_bubble_base_view.h"

#include <algorithm>
#include <array>

#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/custom_handlers/protocol_handler_registry_factory.h"
#include "chrome/browser/download/download_permission_request.h"
#include "chrome/browser/permissions/quiet_notification_permission_ui_config.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_delegate.h"
#include "chrome/browser/ui/test/test_browser_dialog.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/permissions/chip/chip_controller.h"
#include "chrome/browser/ui/views/permissions/chip/permission_prompt_chip_model.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_bubble_base_view.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_bubble_one_origin_view.h"
#include "chrome/browser/ui/views/permissions/permission_prompt_chip.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/test/base/ui_test_utils.h"
#include "chrome/test/permissions/permission_request_manager_test_api.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/content_settings/core/common/features.h"
#include "components/custom_handlers/protocol_handler_registry.h"
#include "components/custom_handlers/register_protocol_handler_permission_request.h"
#include "components/permissions/constants.h"
#include "components/permissions/permission_prompt_observer.h"
#include "components/permissions/permission_request.h"
#include "components/permissions/permission_request_manager.h"
#include "components/permissions/permission_uma_constants.h"
#include "components/permissions/permission_util.h"
#include "components/permissions/prediction_service/permission_ui_selector.h"
#include "components/permissions/request_type.h"
#include "components/permissions/resolvers/permission_prompt_options.h"
#include "components/permissions/test/mock_permission_request.h"
#include "components/permissions/test/mock_permission_ui_selector.h"
#include "components/permissions/test/permission_request_observer.h"
#include "components/strings/grit/components_strings.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/render_process_host_observer.h"
#include "content/public/browser/render_view_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/cursor_utils.h"
#include "content/public/test/test_utils.h"
#include "extensions/buildflags/buildflags.h"
#include "net/dns/mock_host_resolver.h"
#include "services/device/public/cpp/test/scoped_geolocation_overrider.h"
#include "ui/base/accelerators/accelerator.h"
#include "ui/base/cursor/cursor.h"
#include "ui/base/cursor/mojom/cursor_type.mojom-shared.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/events/base_event_utils.h"
#include "ui/events/event.h"
#include "ui/events/event_constants.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/types/event_type.h"
#include "ui/gfx/animation/animation.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/button/radio_button.h"
#include "ui/views/controls/styled_label.h"
#include "ui/views/interaction/element_tracker_views.h"
#include "ui/views/metrics.h"
#include "ui/views/test/ax_event_counter.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/views_switches.h"
#include "ui/views/widget/any_widget_observer.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/window/dialog_client_view.h"
#include "ui/views/window/dialog_delegate.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
#include "chrome/browser/extensions/chrome_test_extension_loader.h"
#include "extensions/common/extension.h"
#include "extensions/test/test_extension_dir.h"
#endif

// To run the pixel tests of this file run: browser_tests
// --gtest_filter=BrowserUiTest.Invoke --test-launcher-interactive
// --enable-pixel-output-in-tests --ui=<test name e.g.
// PermissionPromptBubbleBaseViewBrowserTest>.*
//
// Check go/brapp-desktop-pixel-tests for more info.

class PermissionPromptBubbleBaseViewBrowserTest : public DialogBrowserTest {
 public:
  // DialogBrowserTest:
  void SetUpOnMainThread() override {
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
    ASSERT_TRUE(ui_test_utils::NavigateToURL(
        browser(), embedded_test_server()->GetURL("a.com", "/empty.html")));

    test_api_ =
        std::make_unique<test::PermissionRequestManagerTestApi>(browser());
  }

 protected:
  using QuietUiReason = permissions::PermissionUiSelector::QuietUiReason;
  using Decision = permissions::PermissionUiSelector::Decision;

  void SetCannedUiDecision(const Decision& decision) {
    GetTestApi().manager()->set_permission_ui_selector_for_testing(
        std::make_unique<MockPermissionUiSelector>(decision));
  }

  // DialogBrowserTest:
  void ShowUi(const std::string& name) override {
    const std::string& actual_name = name.substr(0, name.find("/"));
    AddRequestForContentSetting(actual_name);
    base::RunLoop().RunUntilIdle();

    // In WebUI Toolbar mode, permission chips use WebUIPermissionChip, which
    // drives expand animations via asynchronous Mojo IPCs instead of native
    // gfx::Animation. `base::RunLoop().RunUntilIdle()` alone does not wait for
    // the WebUI IPC callback to arrive. If the chip is still animating,
    // forcibly snap the chip to expanded and trigger `OnExpandAnimationEnded()`
    // to open the prompt bubble.
    ChipController* chip_controller = GetChipController();
    if (chip_controller && chip_controller->IsAnimating()) {
      chip_controller->chip()->ResetAnimation(
          PermissionChipInterface::AnimationState::kExpanded);
      chip_controller->OnExpandAnimationEnded();
    }

    // WebUIPermissionChip also resolves the bubble's anchor asynchronously,
    // once the WebUI has registered the chip element over Mojo. Wait for it so
    // that the prompt bubble widget is created before `ShowUi()` returns.
    if (chip_controller) {
      ASSERT_TRUE(base::test::RunUntil([chip_controller] {
        return !chip_controller->is_waiting_for_anchor_for_testing();
      }));
    }
  }

  GURL GetTestUrl() { return test_url_; }
  void SetTestUrl(GURL test_url) { test_url_ = test_url; }

  content::RenderFrameHost* GetActiveMainFrame() {
    return browser()
        ->GetTabStripModel()
        ->GetActiveWebContents()
        ->GetPrimaryMainFrame();
  }

  ChipController* GetChipController() {
    BrowserView* browser_view =
        BrowserView::GetBrowserViewForBrowser(browser());
    return browser_view->toolbar()->location_bar()->GetChipController();
  }

  ContentSettingImageView& GetContentSettingImageView(
      ContentSettingImageModel::ImageType image_type) {
    LocationBarView* location_bar_view =
        BrowserView::GetBrowserViewForBrowser(browser())->GetLocationBarView();
    return **std::ranges::find(
        location_bar_view->GetContentSettingViewsForTest(), image_type,
        &ContentSettingImageView::GetType);
  }

  test::PermissionRequestManagerTestApi& GetTestApi() { return *test_api_; }
  void SetEmbeddingOrigin(const GURL& origin) { embedding_origin_ = origin; }

 private:
  std::unique_ptr<custom_handlers::RegisterProtocolHandlerPermissionRequest>
  MakeRegisterProtocolHandlerRequest(const GURL& handler_url,
                                     const url::Origin& requesting_origin) {
    std::string protocol = "mailto";
    custom_handlers::ProtocolHandler handler =
        custom_handlers::ProtocolHandler::CreateProtocolHandler(protocol,
                                                                handler_url);
    custom_handlers::ProtocolHandlerRegistry* registry =
        ProtocolHandlerRegistryFactory::GetForBrowserContext(
            browser()->GetProfile());
    // Deleted in RegisterProtocolHandlerPermissionRequest::RequestFinished().
    return std::make_unique<
        custom_handlers::RegisterProtocolHandlerPermissionRequest>(
        registry, handler, requesting_origin, base::ScopedClosureRunner());
  }

  std::unique_ptr<custom_handlers::RegisterProtocolHandlerPermissionRequest>
  MakeRegisterProtocolHandlerRequest() {
    return MakeRegisterProtocolHandlerRequest(
        GetTestUrl(), url::Origin::Create(GetTestUrl()));
  }

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  url::Origin GetTestExtensionOrigin() {
    if (!test_extension_) {
      test_extension_dir_.WriteManifest(
          R"({
               "name": "Test Extension",
               "version": "0.1",
               "manifest_version": 3
             })");
      test_extension_ =
          extensions::ChromeTestExtensionLoader(browser()->GetProfile())
              .LoadExtension(test_extension_dir_.UnpackedPath());
    }
    return test_extension_ ? test_extension_->origin() : url::Origin();
  }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

  void AddRequestForContentSetting(const std::string& name) {
    constexpr const char* kMultipleName = "multiple";
    struct NameType {
      const char* name;
      ContentSettingsType type;
    };
    static constexpr auto kNameToType = std::to_array<NameType>(
        {{"geolocation", ContentSettingsType::GEOLOCATION},
         {"protected_media", ContentSettingsType::PROTECTED_MEDIA_IDENTIFIER},
         {"notifications", ContentSettingsType::NOTIFICATIONS},
         {"mic", ContentSettingsType::MEDIASTREAM_MIC},
         {"camera", ContentSettingsType::MEDIASTREAM_CAMERA},
         {"protocol_handlers", ContentSettingsType::PROTOCOL_HANDLERS},
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
         {"extension_protocol_handlers_cross_origin",
          ContentSettingsType::PROTOCOL_HANDLERS},
         {"extension_protocol_handlers_cross_origin_replace",
          ContentSettingsType::PROTOCOL_HANDLERS},
#endif
         {"midi", ContentSettingsType::MIDI_SYSEX},
         {"storage_access", ContentSettingsType::STORAGE_ACCESS},
         {"downloads", ContentSettingsType::AUTOMATIC_DOWNLOADS},
         {kMultipleName, ContentSettingsType::DEFAULT}});
    const auto it = std::ranges::find(kNameToType, name, &NameType::name);
    if (it == kNameToType.end()) {
      ADD_FAILURE() << "Unknown: " << name;
      return;
    }
    permissions::PermissionRequestManager* manager = test_api_->manager();
    content::RenderFrameHost* source_frame = GetActiveMainFrame();

    // Pixel verification for storage_access test checks a permission
    // request prompt that has an origin and port. Because these tests run
    // on localhost, the port changes, and the test pixel verification
    // fails. We need a fixed URL, so the Gold image used in the pixel test
    // always matches with the output of the test.
    if (it->type == ContentSettingsType::STORAGE_ACCESS) {
      test_api_->manager()->set_embedding_origin_for_testing(embedding_origin_);
    }

    switch (it->type) {
      case ContentSettingsType::PROTOCOL_HANDLERS:
#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
        if (name == "extension_protocol_handlers_cross_origin") {
          manager->AddRequest(source_frame,
                              MakeRegisterProtocolHandlerRequest(
                                  GURL("https://example.com/handler?q=%s"),
                                  GetTestExtensionOrigin()));
          break;
        }

        if (name == "extension_protocol_handlers_cross_origin_replace") {
          // Pre-register an existing handler for mailto.
          custom_handlers::ProtocolHandlerRegistry* registry =
              ProtocolHandlerRegistryFactory::GetForBrowserContext(
                  browser()->GetProfile());
          custom_handlers::ProtocolHandler old_handler =
              custom_handlers::ProtocolHandler::CreateProtocolHandler(
                  "mailto", GURL("https://old.com/handler?q=%s"));
          registry->OnAcceptRegisterProtocolHandler(old_handler);

          manager->AddRequest(source_frame,
                              MakeRegisterProtocolHandlerRequest(
                                  GURL("https://example.com/handler?q=%s"),
                                  GetTestExtensionOrigin()));
          break;
        }
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

        manager->AddRequest(source_frame, MakeRegisterProtocolHandlerRequest());
        break;
      case ContentSettingsType::AUTOMATIC_DOWNLOADS:
        manager->AddRequest(source_frame,
                            std::make_unique<DownloadPermissionRequest>(
                                nullptr, url::Origin::Create(GetTestUrl())));
        break;
      case ContentSettingsType::PERSISTENT_STORAGE:
        // TODO(tapted): Prompt for quota request.
        break;
      case ContentSettingsType::MEDIASTREAM_MIC:
      case ContentSettingsType::MEDIASTREAM_CAMERA:
      case ContentSettingsType::MIDI_SYSEX:
      case ContentSettingsType::NOTIFICATIONS:
      case ContentSettingsType::GEOLOCATION:
      case ContentSettingsType::PROTECTED_MEDIA_IDENTIFIER:  // ChromeOS only.
      case ContentSettingsType::STORAGE_ACCESS:
        test_api_->AddSimpleRequest(
            source_frame,
            permissions::ContentSettingsTypeToRequestType(it->type));
        break;
      case ContentSettingsType::DEFAULT:
        // Permissions to request for a "multiple" request. Only mic/camera
        // requests are grouped together.
        EXPECT_EQ(kMultipleName, name);
        test_api_->AddSimpleRequest(source_frame,
                                    permissions::RequestType::kMicStream);
        test_api_->AddSimpleRequest(source_frame,
                                    permissions::RequestType::kCameraStream);
        break;
      default:
        ADD_FAILURE() << "Not a permission type, or one that doesn't prompt.";
        return;
    }
  }

  // Disable chip animations so permission chips and prompts appear immediately.
  const gfx::AnimationTestApi::RenderModeResetter disable_rich_animations_ =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);

  std::unique_ptr<test::PermissionRequestManagerTestApi> test_api_;
  GURL embedding_origin_ = GURL("https://www.origin.test.com");
  GURL test_url_ = GURL("https://example.com");

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
  extensions::TestExtensionDir test_extension_dir_;
  scoped_refptr<const extensions::Extension> test_extension_;
#endif
};

// Flaky on Mac: http://crbug.com/40942996
#if BUILDFLAG(IS_MAC)
#define MAYBE_AlertAccessibleEvent DISABLED_AlertAccessibleEvent
#else
#define MAYBE_AlertAccessibleEvent AlertAccessibleEvent
#endif
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       MAYBE_AlertAccessibleEvent) {
  views::test::AXEventCounter counter(views::AXUpdateNotifier::Get());
  EXPECT_EQ(0, counter.GetCount(ax::mojom::Event::kAlert));
  ShowUi("geolocation");

  // Even though chip UI is used, only the event "permission prompt bubble is
  // opened" will be announced.
  EXPECT_EQ(1, counter.GetCount(ax::mojom::Event::kAlert));
}

// Test switching between PermissionChip and PermissionPromptBubbleBaseView and
// make sure no crashes.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       SwitchBetweenChipAndBubble) {
  // TODO(crbug.com/545160323): Support testing location bar hiding in WebUI
  // toolbar mode.
  if (features::IsWebUIToolbarEnabled()) {
    GTEST_SKIP() << "Test requires Views LocationBarView";
  }
  BrowserView* browser_view = BrowserView::GetBrowserViewForBrowser(browser());
  browser_view->GetLocationBarView()->SetVisible(false);
  ShowUi("geolocation");
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  permissions::PermissionRequestManager* permission_request_manager =
      permissions::PermissionRequestManager::FromWebContents(web_contents);
  permission_request_manager->UpdateAnchor();
  browser_view->GetLocationBarView()->SetVisible(true);
  permission_request_manager->UpdateAnchor();
  browser_view->GetLocationBarView()->SetVisible(false);
  permission_request_manager->UpdateAnchor();
}

// crbug.com/41474037
#if BUILDFLAG(IS_WIN)
#define MAYBE_ActiveTabClosedAfterRendererCrashesWithPendingPermissionRequest \
  DISABLED_ActiveTabClosedAfterRendererCrashesWithPendingPermissionRequest
#else
#define MAYBE_ActiveTabClosedAfterRendererCrashesWithPendingPermissionRequest \
  ActiveTabClosedAfterRendererCrashesWithPendingPermissionRequest
#endif
// Regression test for https://crbug.com/40614480.
IN_PROC_BROWSER_TEST_F(
    PermissionPromptBubbleBaseViewBrowserTest,
    MAYBE_ActiveTabClosedAfterRendererCrashesWithPendingPermissionRequest) {
  ShowUi("geolocation");
  ASSERT_TRUE(VerifyUi());

  // Simulate a render process crash while the permission prompt is pending.
  content::RenderViewHost* render_view_host = browser()
                                                  ->GetTabStripModel()
                                                  ->GetActiveWebContents()
                                                  ->GetPrimaryMainFrame()
                                                  ->GetRenderViewHost();
  content::RenderProcessHost* render_process_host =
      render_view_host->GetProcess();
  content::RenderProcessHostWatcher crash_observer(
      render_process_host,
      content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  ASSERT_TRUE(render_process_host->Shutdown(0));
  crash_observer.Wait();

  // The permission request is still pending, but the BrowserView's WebView is
  // now showing a crash overlay, so the permission prompt is hidden.
  //
  // Now close the tab. This will first detach the WebContents, causing the
  // WebView's crash overlay to be torn down, which, in turn, will temporarily
  // make the dying WebContents visible again, albeit without being attached to
  // any BrowserView.
  //
  // Wait until the WebContents, and with it, the PermissionRequestManager, is
  // gone, and make sure nothing crashes.
  content::WebContentsDestroyedWatcher web_contents_destroyed_watcher(
      browser()->GetTabStripModel()->GetActiveWebContents());
  browser()->GetTabStripModel()->CloseAllTabs();
  web_contents_destroyed_watcher.Wait();
}

// Host wants to know your location.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_geolocation) {
  ShowAndVerifyUi();
}

// Host wants to show notifications.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_notifications) {
  ShowAndVerifyUi();
}

// Host wants to use your microphone.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_mic) {
  ShowAndVerifyUi();
}

// Host wants to use your camera.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_camera) {
  ShowAndVerifyUi();
}

// Host wants to open email links.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_protocol_handlers) {
  ShowAndVerifyUi();
}

#if BUILDFLAG(ENABLE_EXTENSIONS_CORE)
// Host wants to open email links through an external handler URL.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_extension_protocol_handlers_cross_origin) {
  ShowAndVerifyUi();
}

// Host wants to open email links through an external handler URL, replacing an
// existing handler.
IN_PROC_BROWSER_TEST_F(
    PermissionPromptBubbleBaseViewBrowserTest,
    InvokeUi_extension_protocol_handlers_cross_origin_replace) {
  ShowAndVerifyUi();
}
#endif  // BUILDFLAG(ENABLE_EXTENSIONS_CORE)

// Host wants to use your MIDI devices.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_midi) {
  ShowAndVerifyUi();
}

// Host wants to access storage from the site in which it's embedded.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_storage_access) {
  ShowAndVerifyUi();
}

// Host wants to trigger multiple downloads.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_downloads) {
  ShowAndVerifyUi();
}

// Shows a permissions bubble with multiple requests.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_multiple) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       OpenHelpCenterLinkInNewTab) {
  ShowUi("storage_access");

  // Get link widget from the prompt.
  views::Widget* prompt = GetTestApi().GetPromptWindow();
  ASSERT_TRUE(prompt);
  auto* label_with_link =
      static_cast<views::StyledLabel*>(prompt->GetRootView()->GetViewByID(
          permissions::PermissionPromptViewID::VIEW_ID_PERMISSION_PROMPT_LINK));
  ASSERT_TRUE(label_with_link);

  // Click on the help center link and check that it opens on a new tab.
  content::WebContentsAddedObserver new_tab_observer;
  label_with_link->ClickFirstLinkForTesting();
  GURL url = GURL(permissions::kEmbeddedContentHelpCenterURL);

  EXPECT_EQ(new_tab_observer.GetWebContents()->GetVisibleURL(), url);
}

// ContentSettingsType::PROTECTED_MEDIA_IDENTIFIER is ChromeOS only.
#if BUILDFLAG(IS_CHROMEOS)
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_protected_media) {
  ShowAndVerifyUi();
}
#endif

// Test that the quiet prompt disposition returns the same value when permission
// is not considered abusive (currently only applicable for Notifications) vs.
// when permission is not considered abusive.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       DispositionNoAbusiveTest) {
  base::HistogramTester histograms;

  ShowUi("geolocation");

  EXPECT_EQ(
      GetTestApi().manager()->current_request_prompt_disposition_for_testing(),
      permissions::PermissionPromptDisposition::
          LOCATION_BAR_LEFT_CHIP_AUTO_BUBBLE);

  base::TimeDelta duration = base::Milliseconds(42);
  GetTestApi().manager()->set_time_to_decision_for_test(duration);

  GetTestApi().manager()->Accept(/*prompt_options=*/std::monostate());
  base::RunLoop().RunUntilIdle();

  histograms.ExpectBucketCount(
      "Permissions.Prompt.Geolocation.LocationBarLeftChipAutoBubble.Action",
      static_cast<int>(permissions::PermissionAction::GRANTED), 1);
  histograms.ExpectTimeBucketCount(
      "Permissions.Prompt.Geolocation.LocationBarLeftChipAutoBubble.Accepted."
      "TimeToAction",
      duration, 1);

  ShowUi("notifications");

  EXPECT_EQ(
      GetTestApi().manager()->current_request_prompt_disposition_for_testing(),
      permissions::PermissionPromptDisposition::
          LOCATION_BAR_LEFT_CHIP_AUTO_BUBBLE);

  duration = base::Milliseconds(42);
  GetTestApi().manager()->set_time_to_decision_for_test(duration);

  GetTestApi().manager()->Accept(/*prompt_options=*/std::monostate());
  base::RunLoop().RunUntilIdle();

  histograms.ExpectBucketCount(
      "Permissions.Prompt.Notifications.LocationBarLeftChipAutoBubble.Action",
      static_cast<int>(permissions::PermissionAction::GRANTED), 1);
  histograms.ExpectTimeBucketCount(
      "Permissions.Prompt.Notifications.LocationBarLeftChipAutoBubble."
      "Accepted."
      "TimeToAction",
      duration, 1);
}

IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       AcceptedOnceDispositionNoAbusiveTest) {
  base::HistogramTester histograms;

  ShowUi("geolocation");

  EXPECT_EQ(
      GetTestApi().manager()->current_request_prompt_disposition_for_testing(),
      permissions::PermissionPromptDisposition::
          LOCATION_BAR_LEFT_CHIP_AUTO_BUBBLE);

  base::TimeDelta duration = base::Milliseconds(42);
  GetTestApi().manager()->set_time_to_decision_for_test(duration);

  GetTestApi().manager()->AcceptThisTime(/*prompt_options=*/std::monostate());
  base::RunLoop().RunUntilIdle();

  histograms.ExpectBucketCount(
      "Permissions.Prompt.Geolocation.LocationBarLeftChipAutoBubble.Action",
      static_cast<int>(permissions::PermissionAction::GRANTED_ONCE), 1);
  histograms.ExpectTimeBucketCount(
      "Permissions.Prompt.Geolocation.LocationBarLeftChipAutoBubble."
      "AcceptedOnce."
      "TimeToAction",
      duration, 1);

  ShowUi("notifications");

  EXPECT_EQ(
      GetTestApi().manager()->current_request_prompt_disposition_for_testing(),
      permissions::PermissionPromptDisposition::
          LOCATION_BAR_LEFT_CHIP_AUTO_BUBBLE);

  duration = base::Milliseconds(42);
  GetTestApi().manager()->set_time_to_decision_for_test(duration);

  GetTestApi().manager()->AcceptThisTime(/*prompt_options=*/std::monostate());
  base::RunLoop().RunUntilIdle();

  histograms.ExpectBucketCount(
      "Permissions.Prompt.Notifications.LocationBarLeftChipAutoBubble.Action",
      static_cast<int>(permissions::PermissionAction::GRANTED_ONCE), 1);
  histograms.ExpectTimeBucketCount(
      "Permissions.Prompt.Notifications.LocationBarLeftChipAutoBubble."
      "AcceptedOnce."
      "TimeToAction",
      duration, 1);
}

IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       PermissionPromptBubbleDisallowsCustomCursors) {
  ui::Cursor custom_cursor(ui::mojom::CursorType::kCustom);

  content::RenderWidgetHost* widget_host = GetTestApi()
                                               .manager()
                                               ->GetAssociatedWebContents()
                                               ->GetRenderViewHost()
                                               ->GetWidget();

  // Initially custom cursors are allowed.
  widget_host->SetCursor(custom_cursor);
  EXPECT_EQ(content::CursorUtils::GetLastCursorForWebContents(
                GetTestApi().manager()->GetAssociatedWebContents()),
            ui::mojom::CursorType::kCustom);

  // While a permission prompt is active custom cursors are not allowed.
  ShowUi("geolocation");
  EXPECT_EQ(
      GetTestApi().manager()->current_request_prompt_disposition_for_testing(),
      permissions::PermissionPromptDisposition::
          LOCATION_BAR_LEFT_CHIP_AUTO_BUBBLE);

  widget_host->SetCursor(custom_cursor);
  EXPECT_EQ(content::CursorUtils::GetLastCursorForWebContents(
                GetTestApi().manager()->GetAssociatedWebContents()),
            ui::mojom::CursorType::kPointer);

  // After the prompt is resolved, custom cursors are allowed again.
  GetTestApi().manager()->Accept(/*prompt_options=*/std::monostate());
  base::RunLoop().RunUntilIdle();

  widget_host->SetCursor(custom_cursor);
  EXPECT_EQ(content::CursorUtils::GetLastCursorForWebContents(
                GetTestApi().manager()->GetAssociatedWebContents()),
            ui::mojom::CursorType::kCustom);
}

namespace {
class TestPermissionPromptObserver
    : public permissions::PermissionPromptObserver::Observer {
 public:
  TestPermissionPromptObserver() = default;
  ~TestPermissionPromptObserver() override = default;

  void OnPermissionPromptChanged(bool is_showing,
                                 const gfx::Size& prompt_size) override {
    is_showing_history_.push_back(is_showing);
    sizes_.push_back(prompt_size);
  }

  const std::vector<bool>& is_showing_history() const {
    return is_showing_history_;
  }
  const std::vector<gfx::Size>& sizes() const { return sizes_; }

 private:
  std::vector<bool> is_showing_history_;
  std::vector<gfx::Size> sizes_;
};
}  // namespace

IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       PermissionPromptBubbleNotifiesObserver) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  permissions::PermissionPromptObserver* observer =
      permissions::PermissionPromptObserver::FromWebContents(web_contents);
  if (!observer) {
    permissions::PermissionPromptObserver::CreateForWebContents(web_contents);
    observer =
        permissions::PermissionPromptObserver::FromWebContents(web_contents);
  }

  TestPermissionPromptObserver test_observer;
  observer->AddObserver(&test_observer);

  // Must use a request type that does not support the confirmation chip (like
  // "downloads") so that it immediately triggers a `PermissionPromptBubble`.
  // Using a request type like "mic" would show a Chip first and not immediately
  // instantiate the PermissionPromptBubble class under test.
  ShowUi("downloads");
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return test_observer.is_showing_history().size() >= 1u; }));

  // Verify that it notified is_showing = true, and empty size (0, 0) is ignored
  // because the size is unused in the PermissionPromptBubble` class and not
  // because the height/width should be 0.
  ASSERT_EQ(1u, test_observer.is_showing_history().size());
  EXPECT_TRUE(test_observer.is_showing_history()[0]);
  EXPECT_EQ(gfx::Size(0, 0), test_observer.sizes()[0]);

  // Accept/Dismiss the prompt to verify is_showing = false is dispatched.
  GetTestApi().manager()->Accept(/*prompt_options=*/std::monostate());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return test_observer.is_showing_history().size() >= 2u; }));

  ASSERT_EQ(2u, test_observer.is_showing_history().size());
  EXPECT_FALSE(test_observer.is_showing_history()[1]);
  EXPECT_EQ(gfx::Size(0, 0), test_observer.sizes()[1]);

  observer->RemoveObserver(&test_observer);
}

// The prompt bubble opened from the permission chip notifies the observer as
// well, e.g. so that composebox voice search can tell that it lost focus to the
// prompt.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       PermissionPromptChipNotifiesObserverWhenDismissed) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  permissions::PermissionPromptObserver::CreateForWebContents(web_contents);
  permissions::PermissionPromptObserver* observer =
      permissions::PermissionPromptObserver::FromWebContents(web_contents);

  TestPermissionPromptObserver test_observer;
  observer->AddObserver(&test_observer);

  // A microphone request made with a user gesture shows the chip, which opens
  // the prompt bubble.
  ShowUi("mic");
  EXPECT_EQ(
      GetTestApi().manager()->current_request_prompt_disposition_for_testing(),
      permissions::PermissionPromptDisposition::
          LOCATION_BAR_LEFT_CHIP_AUTO_BUBBLE);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return test_observer.is_showing_history().size() >= 1u; }));
  ASSERT_EQ(1u, test_observer.is_showing_history().size());
  EXPECT_TRUE(test_observer.is_showing_history()[0]);
  EXPECT_EQ(gfx::Size(0, 0), test_observer.sizes()[0]);

  // Closing the bubble dismisses the request; `ChipController` notifies
  // observers before resolving the request and destroying the chip prompt.
  views::Widget* prompt = GetTestApi().GetPromptWindow();
  ASSERT_TRUE(prompt);
  prompt->CloseWithReason(views::Widget::ClosedReason::kCloseButtonClicked);
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return test_observer.is_showing_history().size() >= 2u; }));
  ASSERT_EQ(2u, test_observer.is_showing_history().size());
  EXPECT_FALSE(test_observer.is_showing_history()[1]);
  EXPECT_EQ(gfx::Size(0, 0), test_observer.sizes()[1]);
  EXPECT_FALSE(GetTestApi().manager()->IsRequestInProgress());

  observer->RemoveObserver(&test_observer);
}

// Allowing from the bubble also notifies the observer once when the bubble
// closes.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       PermissionPromptChipNotifiesObserverWhenAllowed) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  permissions::PermissionPromptObserver::CreateForWebContents(web_contents);
  permissions::PermissionPromptObserver* observer =
      permissions::PermissionPromptObserver::FromWebContents(web_contents);

  TestPermissionPromptObserver test_observer;
  observer->AddObserver(&test_observer);

  ShowUi("mic");
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return test_observer.is_showing_history().size() >= 1u; }));
  ASSERT_EQ(1u, test_observer.is_showing_history().size());
  EXPECT_TRUE(test_observer.is_showing_history()[0]);

  PermissionPromptBubbleBaseView* bubble_view =
      GetChipController()->GetPromptBubbleView();
  ASSERT_TRUE(bubble_view);
  bubble_view->RunButtonCallback(static_cast<int>(
      PermissionPromptBubbleBaseView::PermissionDialogButton::kAccept));
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !GetTestApi().manager()->IsRequestInProgress(); }));
  ASSERT_EQ(2u, test_observer.is_showing_history().size());
  EXPECT_FALSE(test_observer.is_showing_history()[1]);
  EXPECT_EQ(gfx::Size(0, 0), test_observer.sizes()[1]);

  observer->RemoveObserver(&test_observer);
}

IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       LoudChipOrAnchoredBubbleIsShownForNonAbusiveRequests) {
  SetCannedUiDecision(Decision::UseNormalUiAndShowNoWarning());

  ShowUi("geolocation");

  EXPECT_EQ(
      GetTestApi().manager()->current_request_prompt_disposition_for_testing(),
      permissions::PermissionPromptDisposition::
          LOCATION_BAR_LEFT_CHIP_AUTO_BUBBLE);

  GetTestApi().manager()->Accept(/*prompt_options=*/std::monostate());
  base::RunLoop().RunUntilIdle();

  ShowUi("notifications");

  EXPECT_EQ(
      GetTestApi().manager()->current_request_prompt_disposition_for_testing(),
      permissions::PermissionPromptDisposition::
          LOCATION_BAR_LEFT_CHIP_AUTO_BUBBLE);
}

IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       QuietChipIsShownForAbusiveRequests) {
  for (QuietUiReason reason : {QuietUiReason::kTriggeredByCrowdDeny,
                               QuietUiReason::kTriggeredDueToAbusiveRequests,
                               QuietUiReason::kTriggeredDueToAbusiveContent}) {
    SetCannedUiDecision(
        Decision::UseQuietUi(reason, Decision::ShowNoWarning()));

    ShowUi("camera");

    EXPECT_EQ(GetTestApi()
                  .manager()
                  ->current_request_prompt_disposition_for_testing(),
              permissions::PermissionPromptDisposition::
                  LOCATION_BAR_LEFT_CHIP_AUTO_BUBBLE);

    GetTestApi().manager()->Accept(/*prompt_options=*/std::monostate());
    base::RunLoop().RunUntilIdle();

    ShowUi("geolocation");

    EXPECT_EQ(GetTestApi()
                  .manager()
                  ->current_request_prompt_disposition_for_testing(),
              permissions::PermissionPromptDisposition::
                  LOCATION_BAR_LEFT_QUIET_ABUSIVE_CHIP);

    GetTestApi().manager()->Accept(/*prompt_options=*/std::monostate());
    base::RunLoop().RunUntilIdle();

    ShowUi("notifications");

    // Quiet Chip is enabled, that means a quiet chip will be shown even if the
    // Chip experiment is disabled.
    EXPECT_EQ(GetTestApi()
                  .manager()
                  ->current_request_prompt_disposition_for_testing(),
              permissions::PermissionPromptDisposition::
                  LOCATION_BAR_LEFT_QUIET_ABUSIVE_CHIP);
  }
}

// Regression test for crbug.com/502721924: non-one-time permission prompts use
// standard `DialogDelegate` OK/Cancel buttons and must reject rapid or repeated
// key events during the input protection window while still allowing Escape
// dismissal.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       KeyEventsProtectedDuringInputProtectionWindow) {
  base::HistogramTester histograms;

  // First prompt: verify Cancel/Block rejects key activation during the initial
  // show-cooldown window, while Escape still dismisses immediately. Using a
  // timestamp captured before `ShowUi()` avoids flakes if `ShowUi()` is slow on
  // CI while still verifying that `DefaultInputProtectionPolicy` started.
  const base::TimeTicks first_before_show = ui::EventTimeForNow();
  ShowUi("notifications");

  views::Widget* first_prompt_widget = GetTestApi().GetPromptWindow();
  ASSERT_NE(first_prompt_widget, nullptr);
  ASSERT_TRUE(first_prompt_widget->IsVisible());

  views::DialogDelegate* first_dialog_delegate =
      first_prompt_widget->widget_delegate()->AsDialogDelegate();
  ASSERT_NE(first_dialog_delegate, nullptr);
  EXPECT_FALSE(
      first_dialog_delegate->ShouldAllowKeyEventsDuringInputProtection());

  views::MdTextButton* cancel_button = first_dialog_delegate->GetCancelButton();
  ASSERT_NE(cancel_button, nullptr);

  // Enter activates buttons on `kKeyPressed`; on a fresh prompt this directly
  // exercises the initial show-cooldown guard on Cancel/Block.
  views::test::ButtonTestApi(cancel_button)
      .NotifyClick(ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_RETURN,
                                ui::EF_NONE, first_before_show));
  ASSERT_FALSE(first_prompt_widget->IsClosed());

  // Escape dismissal must continue to work immediately during the cooldown.
  ui::KeyEvent escape_event(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE,
                            ui::EF_NONE, first_before_show);
  first_prompt_widget->OnKeyEvent(&escape_event);
  ASSERT_TRUE(first_prompt_widget->IsClosed());
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return !GetTestApi().manager()->IsRequestInProgress(); }));

  // Second prompt: verify Allow rejects initial show-cooldown and held-key
  // repeat events, then accepts a fresh key activation after the cooldown.
  const base::TimeTicks second_before_show = ui::EventTimeForNow();
  ShowUi("notifications");

  views::Widget* prompt_widget = GetTestApi().GetPromptWindow();
  ASSERT_NE(prompt_widget, nullptr);
  ASSERT_TRUE(prompt_widget->IsVisible());

  views::DialogDelegate* dialog_delegate =
      prompt_widget->widget_delegate()->AsDialogDelegate();
  ASSERT_NE(dialog_delegate, nullptr);

  views::MdTextButton* ok_button = dialog_delegate->GetOkButton();
  ASSERT_NE(ok_button, nullptr);

  const base::TimeTicks after_cooldown = ui::EventTimeForNow() +
                                         views::GetDoubleClickInterval() +
                                         base::Milliseconds(100);

  // Space activates buttons on `kKeyReleased`; within the initial show-cooldown
  // window it must be ignored on Allow.
  views::test::ButtonTestApi(ok_button).NotifyClick(
      ui::KeyEvent(ui::EventType::kKeyReleased, ui::VKEY_SPACE, ui::EF_NONE,
                   second_before_show));
  ASSERT_FALSE(prompt_widget->IsClosed());

  // Repeated Enter key events (held key) must still be ignored after the
  // cooldown window.
  views::test::ButtonTestApi(ok_button).NotifyClick(
      ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_RETURN,
                   ui::EF_IS_REPEAT, after_cooldown));
  ASSERT_FALSE(prompt_widget->IsClosed());

  // A fresh Space key release after the cooldown window must accept and grant.
  views::test::ButtonTestApi(ok_button).NotifyClick(
      ui::KeyEvent(ui::EventType::kKeyReleased, ui::VKEY_SPACE, ui::EF_NONE,
                   after_cooldown));
  EXPECT_TRUE(prompt_widget->IsClosed());
  EXPECT_TRUE(base::test::RunUntil(
      [&]() { return !GetTestApi().manager()->IsRequestInProgress(); }));

  histograms.ExpectBucketCount(
      "Permissions.Prompt.Notifications.LocationBarLeftChipAutoBubble.Action",
      static_cast<int>(permissions::PermissionAction::DISMISSED), 1);
  histograms.ExpectBucketCount(
      "Permissions.Prompt.Notifications.LocationBarLeftChipAutoBubble.Action",
      static_cast<int>(permissions::PermissionAction::GRANTED), 1);
  histograms.ExpectTotalCount(
      "Permissions.Prompt.Notifications.LocationBarLeftChipAutoBubble.Action",
      2);
}

class LongOriginPermissionPromptBubbleBaseViewBrowserTest
    : public PermissionPromptBubbleBaseViewBrowserTest {
 public:
  void SetUpOnMainThread() override {
    PermissionPromptBubbleBaseViewBrowserTest::SetUpOnMainThread();
    SetOrigin(long_origin_);
    SetTestUrl(long_origin_);
  }

  void SetOrigin(const GURL& origin) { GetTestApi().SetOrigin(origin); }

  GURL long_origin_ = GURL(
      "https://"
      "example.example.example.example.example.example.example.example."
      "example.example.example.example.example.example.example.example."
      "example.example.example.example.example.example.example.example."
      "example.example.example.example.example.example.example.example."
      "example.example.example.examp");
};

IN_PROC_BROWSER_TEST_F(LongOriginPermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_geolocation) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(LongOriginPermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_notifications) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(LongOriginPermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_mic) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(LongOriginPermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_camera) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(LongOriginPermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_protocol_handlers) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(LongOriginPermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_midi) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(LongOriginPermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_storage_access) {
  SetEmbeddingOrigin(long_origin_);
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(LongOriginPermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_downloads) {
  ShowAndVerifyUi();
}

IN_PROC_BROWSER_TEST_F(LongOriginPermissionPromptBubbleBaseViewBrowserTest,
                       InvokeUi_multiple) {
  ShowAndVerifyUi();
}

class ApproximateGeolocationPermissionPromptBrowserTest
    : public InProcessBrowserTest {
 public:
  ApproximateGeolocationPermissionPromptBrowserTest() {
    feature_list_.InitAndEnableFeature(
        content_settings::features::kApproximateGeolocationPermission);
  }

  void SetUpCommandLine(base::CommandLine* command_line) override {
    InProcessBrowserTest::SetUpCommandLine(command_line);
    command_line->AppendSwitch(
        views::switches::kDisableInputEventActivationProtectionForTesting);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    geolocation_overrider_ =
        std::make_unique<device::ScopedGeolocationOverrider>(6.66, 9.99);
    host_resolver()->AddRule("*", "127.0.0.1");
    ASSERT_TRUE(embedded_test_server()->Start());
  }

  void TearDownOnMainThread() override {
    geolocation_overrider_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 protected:
  content::WebContents* active_web_contents() {
    return browser()->GetTabStripModel()->GetActiveWebContents();
  }

  ChipController* GetChipController() {
    return BrowserView::GetBrowserViewForBrowser(browser())
        ->toolbar()
        ->location_bar()
        ->GetChipController();
  }

  HostContentSettingsMap* GetHostContentSettingsMap() {
    return HostContentSettingsMapFactory::GetForProfile(
        browser()->GetProfile());
  }

  GeolocationSetting GetStoredGeolocationSetting(const GURL& url) {
    return std::get<GeolocationSetting>(
        GetHostContentSettingsMap()->GetPermissionSetting(
            url, url, ContentSettingsType::GEOLOCATION_WITH_OPTIONS));
  }

  std::string QueryGeolocationPermissionState(
      content::WebContents* web_contents) {
    return content::EvalJs(web_contents,
                           "(async () => (await navigator.permissions.query("
                           "{name: 'geolocation'})).state)()")
        .ExtractString();
  }

  void WaitForChipBubbleToOpen() {
    ChipController* chip_controller = GetChipController();
    ASSERT_NE(chip_controller, nullptr);
    ASSERT_TRUE(base::test::RunUntil([chip_controller]() {
      if (chip_controller->IsAnimating()) {
        chip_controller->chip()->ResetAnimation(
            PermissionChipInterface::AnimationState::kExpanded);
        chip_controller->OnExpandAnimationEnded();
      }
      return !chip_controller->is_waiting_for_anchor_for_testing() &&
             chip_controller->IsBubbleShowing();
    }));
  }

  PermissionPromptBubbleOneOriginView* TriggerGeolocationPromptAndGetBubble(
      content::WebContents* web_contents) {
    permissions::PermissionRequestObserver observer(web_contents);
    EXPECT_EQ("requested",
              content::EvalJs(web_contents, "geoStartWithSyncResponse()"));
    observer.Wait();
    WaitForChipBubbleToOpen();
    return static_cast<PermissionPromptBubbleOneOriginView*>(
        GetChipController()->GetPromptBubbleView());
  }

  void ClickOptionRow(views::View* row) {
    ASSERT_NE(row, nullptr);
    const gfx::Point center = row->GetLocalBounds().CenterPoint();
    ui::MouseEvent press(ui::EventType::kMousePressed, center, center,
                         ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                         ui::EF_LEFT_MOUSE_BUTTON);
    ui::MouseEvent release(ui::EventType::kMouseReleased, center, center,
                           ui::EventTimeForNow(), ui::EF_LEFT_MOUSE_BUTTON,
                           ui::EF_LEFT_MOUSE_BUTTON);
    ASSERT_TRUE(row->OnMousePressed(press));
    row->OnMouseReleased(release);
  }

  void ClickDialogButton(PermissionPromptBubbleBaseView* bubble,
                         ui::ElementIdentifier element_id) {
    auto* button =
        views::ElementTrackerViews::GetInstance()
            ->GetFirstMatchingViewAs<views::Button>(
                element_id,
                views::ElementTrackerViews::GetContextForView(bubble));
    ASSERT_NE(button, nullptr);
    ui::MouseEvent click(ui::EventType::kMousePressed, gfx::Point(),
                         gfx::Point(), ui::EventTimeForNow(),
                         ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON);
    views::test::ButtonTestApi(button).NotifyClick(click);
  }

  void SelectApproximateOption(PermissionPromptBubbleOneOriginView* bubble) {
    ASSERT_NE(bubble, nullptr);
    auto* approx_radio = bubble->GetApproximateRadioButtonForTesting();
    ASSERT_NE(approx_radio, nullptr);
    ClickOptionRow(approx_radio->parent());
    ASSERT_TRUE(approx_radio->GetChecked());
  }

  void CloseActiveTabAndWaitForAskSetting(const GURL& url) {
    int geo_tab_index = browser()->GetTabStripModel()->active_index();
    ui_test_utils::NavigateToURLWithDisposition(
        browser(), GURL("about:blank"),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
    browser()->GetTabStripModel()->CloseWebContentsAt(
        geo_tab_index, TabCloseTypes::CLOSE_NONE);
    ASSERT_TRUE(base::test::RunUntil([&]() {
      return GetStoredGeolocationSetting(url) ==
             GeolocationSetting{PermissionOption::kAsk, PermissionOption::kAsk};
    }));
  }

  void WaitForRequestResolved(content::WebContents* web_contents) {
    auto* manager =
        permissions::PermissionRequestManager::FromWebContents(web_contents);
    ASSERT_NE(manager, nullptr);
    ASSERT_TRUE(base::test::RunUntil(
        [manager]() { return !manager->IsRequestInProgress(); }));
  }

  void WaitForGeolocationSuccess(content::WebContents* web_contents) {
    ASSERT_TRUE(base::test::RunUntil([web_contents]() {
      return content::EvalJs(web_contents, "Boolean(last_position)")
          .ExtractBool();
    }));
    EXPECT_EQ("6.66",
              content::EvalJs(web_contents, "geoGetLastPositionLatitude()"));
    EXPECT_EQ("9.99",
              content::EvalJs(web_contents, "geoGetLastPositionLongitude()"));
  }

  void WaitForGeolocationDeniedError(content::WebContents* web_contents) {
    ASSERT_TRUE(base::test::RunUntil([web_contents]() {
      return content::EvalJs(web_contents, "geoGetLastError()")
                 .ExtractString() == "1";
    }));
  }

 private:
  base::test::ScopedFeatureList feature_list_;
  const gfx::AnimationTestApi::RenderModeResetter disable_rich_animations_ =
      gfx::AnimationTestApi::SetRichAnimationRenderMode(
          gfx::Animation::RichAnimationRenderMode::FORCE_DISABLED);
  std::unique_ptr<device::ScopedGeolocationOverrider> geolocation_overrider_;
};

IN_PROC_BROWSER_TEST_F(ApproximateGeolocationPermissionPromptBrowserTest,
                       GrantPersistentPrecise_CUJ_1_1_1_And_1_1_2) {
  base::HistogramTester histograms;
  const GURL url = embedded_test_server()->GetURL("/geolocation/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  PermissionPromptBubbleOneOriginView* bubble =
      TriggerGeolocationPromptAndGetBubble(active_web_contents());
  ASSERT_NE(bubble, nullptr);
  EXPECT_EQ(GetChipController()->permission_prompt_model()->GetChipText(),
            l10n_util::GetStringUTF16(IDS_GEOLOCATION_PERMISSION_CHIP));

  auto* precise_radio = bubble->GetPreciseRadioButtonForTesting();
  auto* approx_radio = bubble->GetApproximateRadioButtonForTesting();
  ASSERT_NE(precise_radio, nullptr);
  ASSERT_NE(approx_radio, nullptr);
  EXPECT_TRUE(precise_radio->GetChecked());
  EXPECT_FALSE(approx_radio->GetChecked());

  // Toggle Approximate -> Precise through the option rows.
  ClickOptionRow(approx_radio->parent());
  EXPECT_TRUE(approx_radio->GetChecked());
  EXPECT_FALSE(precise_radio->GetChecked());
  ClickOptionRow(precise_radio->parent());
  EXPECT_TRUE(precise_radio->GetChecked());
  EXPECT_FALSE(approx_radio->GetChecked());

  ClickDialogButton(bubble,
                    PermissionPromptBubbleBaseView::kAllowButtonElementId);
  WaitForRequestResolved(active_web_contents());
  WaitForGeolocationSuccess(active_web_contents());

  EXPECT_EQ(GetStoredGeolocationSetting(url),
            (GeolocationSetting{PermissionOption::kAllowed,
                                PermissionOption::kAllowed}));
  histograms.ExpectUniqueSample(
      "Permissions.Prompt.Geolocation.Accepted.Accuracy",
      GeolocationAccuracy::kPrecise, 1);

  // Verify persistence across reload and new tab without re-prompting.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  EXPECT_EQ("granted", QueryGeolocationPermissionState(active_web_contents()));
  EXPECT_EQ("requested", content::EvalJs(active_web_contents(),
                                         "geoStartWithSyncResponse()"));
  WaitForGeolocationSuccess(active_web_contents());
  EXPECT_FALSE(permissions::PermissionRequestManager::FromWebContents(
                   active_web_contents())
                   ->IsRequestInProgress());

  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  EXPECT_EQ("granted", QueryGeolocationPermissionState(active_web_contents()));
  EXPECT_EQ("requested", content::EvalJs(active_web_contents(),
                                         "geoStartWithSyncResponse()"));
  WaitForGeolocationSuccess(active_web_contents());
  EXPECT_FALSE(permissions::PermissionRequestManager::FromWebContents(
                   active_web_contents())
                   ->IsRequestInProgress());
}

IN_PROC_BROWSER_TEST_F(ApproximateGeolocationPermissionPromptBrowserTest,
                       GrantOneTimePrecise_CUJ_1_1_3) {
  base::HistogramTester histograms;
  const GURL url = embedded_test_server()->GetURL("/geolocation/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  PermissionPromptBubbleOneOriginView* bubble =
      TriggerGeolocationPromptAndGetBubble(active_web_contents());
  ASSERT_NE(bubble, nullptr);
  ASSERT_TRUE(bubble->GetPreciseRadioButtonForTesting()->GetChecked());

  ClickDialogButton(bubble,
                    PermissionPromptBubbleBaseView::kAllowOnceButtonElementId);
  WaitForRequestResolved(active_web_contents());
  WaitForGeolocationSuccess(active_web_contents());

  EXPECT_EQ(GetStoredGeolocationSetting(url),
            (GeolocationSetting{PermissionOption::kAllowed,
                                PermissionOption::kAllowed}));
  histograms.ExpectUniqueSample(
      "Permissions.Prompt.Geolocation.AcceptedOnce.Accuracy",
      GeolocationAccuracy::kPrecise, 1);

  // Persists on same-tab reload.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  EXPECT_EQ(GetStoredGeolocationSetting(url),
            (GeolocationSetting{PermissionOption::kAllowed,
                                PermissionOption::kAllowed}));
  EXPECT_EQ("requested", content::EvalJs(active_web_contents(),
                                         "geoStartWithSyncResponse()"));
  WaitForGeolocationSuccess(active_web_contents());

  // Open a placeholder tab, close the granted tab, and verify re-prompt.
  CloseActiveTabAndWaitForAskSetting(url);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  PermissionPromptBubbleOneOriginView* reprompt =
      TriggerGeolocationPromptAndGetBubble(active_web_contents());
  ASSERT_NE(reprompt, nullptr);
  EXPECT_NE(reprompt->GetPreciseRadioButtonForTesting(), nullptr);
}

IN_PROC_BROWSER_TEST_F(
    ApproximateGeolocationPermissionPromptBrowserTest,
    GrantPersistentApproximateAndSuppressUpgradePrompt_CUJ_1_1_4) {
  base::HistogramTester histograms;
  const GURL url = embedded_test_server()->GetURL("/geolocation/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  PermissionPromptBubbleOneOriginView* bubble =
      TriggerGeolocationPromptAndGetBubble(active_web_contents());
  SelectApproximateOption(bubble);

  ClickDialogButton(bubble,
                    PermissionPromptBubbleBaseView::kAllowButtonElementId);
  WaitForRequestResolved(active_web_contents());
  WaitForGeolocationSuccess(active_web_contents());

  EXPECT_EQ(GetStoredGeolocationSetting(url),
            (GeolocationSetting{PermissionOption::kAllowed,
                                PermissionOption::kDenied}));
  EXPECT_EQ("granted", QueryGeolocationPermissionState(active_web_contents()));
  histograms.ExpectUniqueSample(
      "Permissions.Prompt.Geolocation.Accepted.Accuracy",
      GeolocationAccuracy::kApproximate, 1);

  // Reload and verify enableHighAccuracy: true resolves coordinates without
  // showing an upgrade prompt.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  EXPECT_EQ("6.66,9.99",
            content::EvalJs(
                active_web_contents(),
                "new Promise((resolve, reject) => "
                "navigator.geolocation.getCurrentPosition("
                "p => resolve(p.coords.latitude + ',' + p.coords.longitude), "
                "e => reject(e.code), {enableHighAccuracy: true}))"));
  EXPECT_FALSE(permissions::PermissionRequestManager::FromWebContents(
                   active_web_contents())
                   ->IsRequestInProgress());

  // Verify persistence across a new tab.
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), url, ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);
  EXPECT_EQ("granted", QueryGeolocationPermissionState(active_web_contents()));
  EXPECT_EQ("requested", content::EvalJs(active_web_contents(),
                                         "geoStartWithSyncResponse()"));
  WaitForGeolocationSuccess(active_web_contents());
  EXPECT_FALSE(permissions::PermissionRequestManager::FromWebContents(
                   active_web_contents())
                   ->IsRequestInProgress());
}

IN_PROC_BROWSER_TEST_F(ApproximateGeolocationPermissionPromptBrowserTest,
                       GrantOneTimeApproximate_CUJ_1_1_5) {
  base::HistogramTester histograms;
  const GURL url = embedded_test_server()->GetURL("/geolocation/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  PermissionPromptBubbleOneOriginView* bubble =
      TriggerGeolocationPromptAndGetBubble(active_web_contents());
  SelectApproximateOption(bubble);

  ClickDialogButton(bubble,
                    PermissionPromptBubbleBaseView::kAllowOnceButtonElementId);
  WaitForRequestResolved(active_web_contents());
  WaitForGeolocationSuccess(active_web_contents());

  EXPECT_EQ(GetStoredGeolocationSetting(url),
            (GeolocationSetting{PermissionOption::kAllowed,
                                PermissionOption::kDenied}));
  histograms.ExpectUniqueSample(
      "Permissions.Prompt.Geolocation.AcceptedOnce.Accuracy",
      GeolocationAccuracy::kApproximate, 1);

  // Persists on same-tab reload.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  EXPECT_EQ(GetStoredGeolocationSetting(url),
            (GeolocationSetting{PermissionOption::kAllowed,
                                PermissionOption::kDenied}));
  EXPECT_EQ("requested", content::EvalJs(active_web_contents(),
                                         "geoStartWithSyncResponse()"));
  WaitForGeolocationSuccess(active_web_contents());

  // Closing the tab revokes the one-time grant and re-prompts on revisit.
  CloseActiveTabAndWaitForAskSetting(url);

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  PermissionPromptBubbleOneOriginView* reprompt =
      TriggerGeolocationPromptAndGetBubble(active_web_contents());
  ASSERT_NE(reprompt, nullptr);
  EXPECT_NE(reprompt->GetApproximateRadioButtonForTesting(), nullptr);
}

IN_PROC_BROWSER_TEST_F(ApproximateGeolocationPermissionPromptBrowserTest,
                       NeverAllowBlocksLocation_CUJ_1_1_6) {
  base::HistogramTester histograms;
  const GURL url = embedded_test_server()->GetURL("/geolocation/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  PermissionPromptBubbleOneOriginView* bubble =
      TriggerGeolocationPromptAndGetBubble(active_web_contents());
  SelectApproximateOption(bubble);

  ClickDialogButton(bubble,
                    PermissionPromptBubbleBaseView::kBlockButtonElementId);
  WaitForRequestResolved(active_web_contents());
  WaitForGeolocationDeniedError(active_web_contents());

  EXPECT_EQ(GetStoredGeolocationSetting(url),
            (GeolocationSetting{PermissionOption::kDenied,
                                PermissionOption::kDenied}));
  EXPECT_EQ("denied", QueryGeolocationPermissionState(active_web_contents()));
  histograms.ExpectUniqueSample(
      "Permissions.Prompt.Geolocation.Denied.Accuracy",
      GeolocationAccuracy::kApproximate, 1);

  // No re-prompt on reload.
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));
  EXPECT_EQ("requested", content::EvalJs(active_web_contents(),
                                         "geoStartWithSyncResponse()"));
  WaitForGeolocationDeniedError(active_web_contents());
  EXPECT_FALSE(permissions::PermissionRequestManager::FromWebContents(
                   active_web_contents())
                   ->IsRequestInProgress());
}

IN_PROC_BROWSER_TEST_F(ApproximateGeolocationPermissionPromptBrowserTest,
                       DismissViaCloseAndEscapeKeepsAskState_CUJ_1_1_7) {
  base::HistogramTester histograms;
  const GURL url = embedded_test_server()->GetURL("/geolocation/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  // First dismiss via the close button ("X").
  PermissionPromptBubbleOneOriginView* bubble =
      TriggerGeolocationPromptAndGetBubble(active_web_contents());
  SelectApproximateOption(bubble);

  bubble->GetWidget()->CloseWithReason(
      views::Widget::ClosedReason::kCloseButtonClicked);
  WaitForRequestResolved(active_web_contents());
  WaitForGeolocationDeniedError(active_web_contents());

  EXPECT_EQ(
      GetStoredGeolocationSetting(url),
      (GeolocationSetting{PermissionOption::kAsk, PermissionOption::kAsk}));
  EXPECT_EQ("prompt", QueryGeolocationPermissionState(active_web_contents()));
  histograms.ExpectUniqueSample(
      "Permissions.Prompt.Geolocation.Dismissed.Accuracy",
      GeolocationAccuracy::kApproximate, 1);

  // Retry and dismiss via Escape key.
  PermissionPromptBubbleOneOriginView* second_bubble =
      TriggerGeolocationPromptAndGetBubble(active_web_contents());
  SelectApproximateOption(second_bubble);

  EXPECT_TRUE(second_bubble->GetDialogClientView()->AcceleratorPressed(
      ui::Accelerator(ui::VKEY_ESCAPE, ui::EF_NONE)));
  WaitForRequestResolved(active_web_contents());
  WaitForGeolocationDeniedError(active_web_contents());

  EXPECT_EQ(
      GetStoredGeolocationSetting(url),
      (GeolocationSetting{PermissionOption::kAsk, PermissionOption::kAsk}));
  EXPECT_EQ("prompt", QueryGeolocationPermissionState(active_web_contents()));
  histograms.ExpectUniqueSample(
      "Permissions.Prompt.Geolocation.Dismissed.Accuracy",
      GeolocationAccuracy::kApproximate, 2);
}

IN_PROC_BROWSER_TEST_F(ApproximateGeolocationPermissionPromptBrowserTest,
                       ChipResetOnTabSwitchAndBubbleOnlyFallback) {
  const GURL url = embedded_test_server()->GetURL("/geolocation/simple.html");
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), url));

  PermissionPromptBubbleOneOriginView* geo_bubble =
      TriggerGeolocationPromptAndGetBubble(active_web_contents());
  SelectApproximateOption(geo_bubble);

  // Initiate an asynchronous chip decision and immediately switch tabs so
  // ChipController resets prompt_decision_ and prompt_options_ before
  // OnWidgetDestroyed runs.
  ClickDialogButton(geo_bubble,
                    PermissionPromptBubbleBaseView::kAllowButtonElementId);
  const GURL second_url =
      embedded_test_server()->GetURL("localhost", "/geolocation/simple.html");
  ui_test_utils::NavigateToURLWithDisposition(
      browser(), second_url,
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP);

  // Trigger a non-geolocation (Notifications) prompt in the new tab and accept
  // it through ChipController to confirm no stale GeolocationPromptOptions
  // leak.
  test::PermissionRequestManagerTestApi test_api(browser());
  permissions::PermissionRequestObserver notif_observer(active_web_contents());
  test_api.AddSimpleRequest(active_web_contents()->GetPrimaryMainFrame(),
                            permissions::RequestType::kNotifications);
  notif_observer.Wait();
  WaitForChipBubbleToOpen();
  PermissionPromptBubbleBaseView* notif_bubble =
      GetChipController()->GetPromptBubbleView();
  ASSERT_NE(notif_bubble, nullptr);
  EXPECT_TRUE(
      std::holds_alternative<std::monostate>(notif_bubble->GetPromptOptions()));
  ClickDialogButton(notif_bubble,
                    PermissionPromptBubbleBaseView::kAllowButtonElementId);
  WaitForRequestResolved(active_web_contents());
  EXPECT_EQ(
      GetStoredGeolocationSetting(url),
      (GeolocationSetting{PermissionOption::kAsk, PermissionOption::kAsk}));

  // Verify kBubbleOnly fallback when LocationBarView is hidden.
  if (!features::IsWebUIToolbarEnabled()) {
    BrowserView* browser_view =
        BrowserView::GetBrowserViewForBrowser(browser());
    browser_view->GetLocationBarView()->SetVisible(false);

    permissions::PermissionRequestObserver bubble_only_observer(
        active_web_contents());
    EXPECT_EQ("requested", content::EvalJs(active_web_contents(),
                                           "geoStartWithSyncResponse()"));
    bubble_only_observer.Wait();

    views::Widget* prompt_widget = test_api.GetPromptWindow();
    ASSERT_NE(prompt_widget, nullptr);
    auto* bubble_only_view = static_cast<PermissionPromptBubbleOneOriginView*>(
        prompt_widget->widget_delegate()->AsBubbleDialogDelegate());
    SelectApproximateOption(bubble_only_view);

    ClickDialogButton(bubble_only_view,
                      PermissionPromptBubbleBaseView::kAllowButtonElementId);
    WaitForRequestResolved(active_web_contents());
    WaitForGeolocationSuccess(active_web_contents());
    EXPECT_EQ(GetStoredGeolocationSetting(second_url),
              (GeolocationSetting{PermissionOption::kAllowed,
                                  PermissionOption::kDenied}));

    browser_view->GetLocationBarView()->SetVisible(true);
  }
}

// Cross-platform regression test for crbug.com/589392169: if showing a delayed
// PermissionPromptBubble synchronously triggers a tab switch that destroys the
// PermissionPromptBubble while ShowBubble() is on the stack, ShowBubble() must
// not use-after-free `this`.
IN_PROC_BROWSER_TEST_F(PermissionPromptBubbleBaseViewBrowserTest,
                       ShowBubbleDoesNotUafWhenTabSwitchesDuringShow) {
  TabStripModel* const tab_strip_model = browser()->GetTabStripModel();

  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), embedded_test_server()->GetURL("b.com", "/empty.html"),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  ASSERT_EQ(2, tab_strip_model->count());
  ASSERT_EQ(1, tab_strip_model->active_index());

  // Deny a first permission request on Tab 1 so the confirmation chip delays
  // the next PermissionPromptBubble::ShowBubble() call via a timer.
  test::PermissionRequestManagerTestApi active_tab_api(browser());
  active_tab_api.manager()->set_permission_ui_selector_for_testing(
      std::make_unique<MockPermissionUiSelector>(
          Decision::UseNormalUiAndShowNoWarning()));
  active_tab_api.AddSimpleRequest(GetActiveMainFrame(),
                                  permissions::RequestType::kNotifications,
                                  /*user_gesture=*/false);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return active_tab_api.GetPromptWindow() != nullptr; }));
  active_tab_api.manager()->Deny(/*prompt_options=*/std::monostate());
  ChipController* const chip_controller = GetChipController();
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return chip_controller->is_confirmation_showing(); }));

  active_tab_api.AddSimpleRequest(GetActiveMainFrame(),
                                  permissions::RequestType::kMicStream,
                                  /*user_gesture=*/false);
  ASSERT_TRUE(base::test::RunUntil(
      [&]() { return active_tab_api.manager()->IsRequestInProgress(); }));
  ASSERT_EQ(permissions::PermissionPromptDisposition::ANCHORED_BUBBLE,
            active_tab_api.manager()
                ->current_request_prompt_disposition_for_testing());
  ASSERT_EQ(nullptr, active_tab_api.GetPromptWindow());

  // When the delayed PermissionPromptBubble widget is shown, synchronously
  // switch tabs to Tab 0 so PermissionRequestManager::OnTabActiveChanged()
  // deletes PermissionPromptBubble underneath ShowBubble().
  bool switched_tab_during_show = false;
  views::AnyWidgetObserver any_widget_observer(
      views::test::AnyWidgetTestPasskey{});
  any_widget_observer.set_shown_callback(
      base::BindLambdaForTesting([&](views::Widget* widget) {
        if (!switched_tab_during_show &&
            widget == active_tab_api.GetPromptWindow()) {
          switched_tab_during_show = true;
          tab_strip_model->ActivateTabAt(0);
          EXPECT_EQ(nullptr, active_tab_api.manager()->GetCurrentPrompt());
        }
      }));

  if (chip_controller->is_collapse_timer_running_for_testing()) {
    chip_controller->fire_collapse_timer_for_testing();
  }
  if (chip_controller->is_delay_prompt_timer_running_for_testing()) {
    chip_controller->fire_delay_prompt_timer_for_testing();
  }

  ASSERT_TRUE(base::test::RunUntil([&]() { return switched_tab_during_show; }));
  EXPECT_EQ(0, tab_strip_model->active_index());
}
