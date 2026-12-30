// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/android/contextual_tasks_panel_host_desktop_android.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/android/device_info.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/test/bind.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/contextual_search/contextual_search_web_contents_helper.h"
// Required for std::unique_ptr<ContextualTasksEligibilityManager> destruction
// when constructing MockContextualTasksUiService with nullptr.
#include "chrome/browser/contextual_tasks/contextual_tasks_eligibility_manager.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_host.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_permission_controller.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_base.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui_service_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_web_contents_user_data.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_panel_controller.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_ui_service.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/side_panel/mock_side_panel_ui.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/testing_profile.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/contextual_tasks/public/features.h"
#include "components/contextual_tasks/public/mock_contextual_tasks_service.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/permissions/test/permission_test_util.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "components/variations/variations_ids_provider.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/common/referrer.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "third_party/blink/public/mojom/window_features/window_features.mojom.h"
#include "third_party/lens_server_proto/search_communication.pb.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/shell_dialogs/fake_select_file_dialog.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace contextual_tasks {
namespace {

using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;

class MockContextualTasksPanelHostObserver
    : public ContextualTasksPanelHost::Observer {
 public:
  MOCK_METHOD(void,
              OnSurfaceStateChanged,
              (ContextualTasksPanelHost::SurfaceState state,
               ContextualTasksPanelHost::StateChangeReason reason),
              (override));
};

class MockWebContentsDelegate : public content::WebContentsDelegate {
 public:
  MOCK_METHOD(bool,
              HandleKeyboardEvent,
              (content::WebContents*, const input::NativeWebKeyboardEvent&),
              (override));
};

blink::mojom::MediaStreamRequestResult SendMediaAccessRequest(
    content::WebContents* web_contents,
    blink::mojom::MediaStreamType audio_type) {
  blink::mojom::MediaStreamRequestResult out_result =
      blink::mojom::MediaStreamRequestResult::OK;
  bool callback_called = false;
  content::MediaStreamRequest request(
      web_contents->GetPrimaryMainFrame()
          ->GetProcess()
          ->GetID()
          .GetUnsafeValue(),
      web_contents->GetPrimaryMainFrame()->GetRoutingID(),
      /*page_request_id=*/0,
      url::Origin::Create(GURL("https://www.google.com")),
      /*user_gesture=*/true, blink::MEDIA_GENERATE_STREAM,
      /*requested_audio_device_ids=*/{}, /*requested_video_device_ids=*/{},
      audio_type, blink::mojom::MediaStreamType::NO_SERVICE,
      /*disable_local_echo=*/false,
      /*request_pan_tilt_zoom_permission=*/false,
      /*captured_surface_control_active=*/false);
  web_contents->GetDelegate()->RequestMediaAccessPermission(
      web_contents, request,
      base::BindOnce(
          [](bool* called, blink::mojom::MediaStreamRequestResult* result_out,
             const blink::mojom::StreamDevicesSet& devices,
             blink::mojom::MediaStreamRequestResult result,
             std::unique_ptr<content::MediaStreamUI> ui) {
            *called = true;
            *result_out = result;
            EXPECT_TRUE(devices.stream_devices.empty());
            EXPECT_EQ(ui, nullptr);
          },
          &callback_called, &out_result));
  EXPECT_TRUE(callback_called);
  return out_result;
}

bool CheckMicPermission(content::WebContents* web_contents) {
  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  return web_contents->GetDelegate()->CheckMediaAccessPermission(
      rfh, rfh->GetLastCommittedOrigin(),
      blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE);
}

class ContextualTasksPanelHostDesktopAndroidTest : public testing::Test {
 public:
  void SetUp() override {
    profile_ = std::make_unique<TestingProfile>();
    browser_window_ = std::make_unique<NiceMock<MockBrowserWindowInterface>>();
    ON_CALL(*browser_window_, GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(*browser_window_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(unowned_user_data_host_));

    tab_list_registration_.emplace(unowned_user_data_host_, mock_tab_list_);
    ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(nullptr));

    mock_side_panel_ui_.emplace(unowned_user_data_host_);
    side_panel_registry_ =
        std::make_unique<SidePanelRegistry>(browser_window_.get());
    panel_host_ = std::make_unique<ContextualTasksPanelHostDesktopAndroid>(
        browser_window_.get());
  }

  void TearDown() override {
    permission_controller_.reset();
    panel_controller_.reset();
    panel_host_.reset();
    side_panel_registry_.reset();
    mock_side_panel_ui_.reset();
    tab_list_registration_.reset();
    browser_window_.reset();
    profile_.reset();
  }

 protected:
  std::unique_ptr<content::WebContents> CreateSearchWebContents() {
    std::unique_ptr<content::WebContents> web_contents =
        content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                          nullptr);
    content::NavigationSimulator::NavigateAndCommitFromBrowser(
        web_contents.get(), GURL("https://www.google.com/search?q=test"));
    return web_contents;
  }

  void SetUpPermissionController(content::WebContents* web_contents,
                                 bool start_inactive = false) {
    panel_controller_.emplace(browser_window_.get());
    permission_controller_.emplace(nullptr);
    ON_CALL(*panel_controller_, permission_controller())
        .WillByDefault(Return(&*permission_controller_));
    permission_controller_->RegisterWebContents(web_contents, start_inactive);
    if (!start_inactive) {
      permission_controller_->SetActiveWebContents(web_contents);
    }
  }

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  NiceMock<MockTabListInterface> mock_tab_list_;
  std::optional<ui::ScopedUnownedUserData<TabListInterface>>
      tab_list_registration_;
  std::optional<NiceMock<MockSidePanelUI>> mock_side_panel_ui_;
  std::unique_ptr<NiceMock<MockBrowserWindowInterface>> browser_window_;
  std::unique_ptr<SidePanelRegistry> side_panel_registry_;
  std::unique_ptr<ContextualTasksPanelHostDesktopAndroid> panel_host_;
  std::optional<NiceMock<MockContextualTasksPanelController>> panel_controller_;
  std::optional<ContextualTasksPermissionController> permission_controller_;
};

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       BlocksMediaAccessWhenPanelClosed) {
  std::unique_ptr<content::WebContents> web_contents =
      CreateSearchWebContents();
  panel_host_->SetWebContents(web_contents.get());
  ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);

  ON_CALL(*mock_side_panel_ui_, IsSidePanelEntryShowing(_))
      .WillByDefault(Return(false));
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  panel_host_->SetWebContents(nullptr);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       BlocksMediaAccessWhenWebContentsHidden) {
  std::unique_ptr<content::WebContents> web_contents =
      CreateSearchWebContents();
  panel_host_->SetWebContents(web_contents.get());
  ON_CALL(*mock_side_panel_ui_, IsSidePanelEntryShowing(_))
      .WillByDefault(Return(true));

  // Without a panel permission controller, media access fails closed.
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  SetUpPermissionController(web_contents.get());

  web_contents->WasHidden();
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  web_contents->WasShown();
  EXPECT_EQ(SendMediaAccessRequest(web_contents.get(),
                                   blink::mojom::MediaStreamType::NO_SERVICE),
            blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);

  permission_controller_->UnregisterWebContents(web_contents.get());
  panel_host_->SetWebContents(nullptr);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       GatesMediaAccessOnPermissionControllerActiveState) {
  std::unique_ptr<content::WebContents> web_contents =
      CreateSearchWebContents();
  panel_host_->SetWebContents(web_contents.get());
  ON_CALL(*mock_side_panel_ui_, IsSidePanelEntryShowing(_))
      .WillByDefault(Return(true));
  ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);

  SetUpPermissionController(web_contents.get(), /*start_inactive=*/true);
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  permission_controller_->SetActiveWebContents(web_contents.get());
  EXPECT_EQ(SendMediaAccessRequest(web_contents.get(),
                                   blink::mojom::MediaStreamType::NO_SERVICE),
            blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);

  permission_controller_->SetActiveWebContents(nullptr);
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  permission_controller_->UnregisterWebContents(web_contents.get());
  panel_host_->SetWebContents(nullptr);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       CheckMediaAccessPermissionGatesOnPanelStateAndGrant) {
  profile_->SetPermissionControllerDelegate(
      permissions::GetPermissionControllerDelegate(profile_.get()));
  std::unique_ptr<content::WebContents> web_contents =
      CreateSearchWebContents();
  panel_host_->SetWebContents(web_contents.get());
  ON_CALL(*mock_side_panel_ui_, IsSidePanelEntryShowing(_))
      .WillByDefault(Return(true));
  ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);

  SetUpPermissionController(web_contents.get());

  // Without a microphone grant, CheckMediaAccessPermission returns false.
  EXPECT_FALSE(CheckMicPermission(web_contents.get()));

  // Grant microphone permission for the origin.
  const GURL origin_url =
      web_contents->GetPrimaryMainFrame()->GetLastCommittedOrigin().GetURL();
  HostContentSettingsMapFactory::GetForProfile(profile_.get())
      ->SetContentSettingDefaultScope(origin_url, origin_url,
                                      ContentSettingsType::MEDIASTREAM_MIC,
                                      CONTENT_SETTING_ALLOW);

  // With panel open, visible, active, and permission granted, returns true.
  EXPECT_TRUE(CheckMicPermission(web_contents.get()));

  // Closed side panel fails closed even when permission is granted.
  ON_CALL(*mock_side_panel_ui_, IsSidePanelEntryShowing(_))
      .WillByDefault(Return(false));
  EXPECT_FALSE(CheckMicPermission(web_contents.get()));

  permission_controller_->UnregisterWebContents(web_contents.get());
  panel_host_->SetWebContents(nullptr);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest, RegistersSidePanelEntry) {
  SidePanelEntry* entry = side_panel_registry_->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks));
  ASSERT_NE(entry, nullptr);
  EXPECT_EQ(entry->type(), SidePanelType::kToolbar);
  EXPECT_FALSE(entry->should_show_header());
  EXPECT_FALSE(entry->should_show_ephemerally_in_toolbar());
  EXPECT_EQ(entry->GetDefaultContentWidth(), 440);
  const std::u16string* title = entry->GetProperty(kSidePanelTitleKey);
  ASSERT_NE(title, nullptr);
  EXPECT_EQ(*title,
            l10n_util::GetStringUTF16(IDS_CONTEXTUAL_TASKS_AI_MODE_TITLE));
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest, ShowCallsSidePanelUI) {
  EXPECT_CALL(*mock_side_panel_ui_,
              Show(SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks),
                   std::optional<SidePanelOpenTrigger>(
                       SidePanelOpenTrigger::kContextualTasks),
                   /*suppress_animations=*/false))
      .Times(1);

  panel_host_->Show(ContextualTasksPanelHost::AnimationStyle::kStandard);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest, ShowNoAnimation) {
  EXPECT_CALL(*mock_side_panel_ui_,
              Show(SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks),
                   std::optional<SidePanelOpenTrigger>(
                       SidePanelOpenTrigger::kTabChanged),
                   /*suppress_animations=*/true))
      .Times(1);

  panel_host_->Show(ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       CloseCallsSidePanelUIWhenShowing) {
  EXPECT_CALL(*mock_side_panel_ui_, IsSidePanelShowing())
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_side_panel_ui_,
              Close(SidePanelEntryHideReason::kSidePanelClosed,
                    /*suppress_animations=*/false))
      .Times(1);

  panel_host_->Close(ContextualTasksPanelHost::AnimationStyle::kStandard);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest, CloseNoAnimation) {
  EXPECT_CALL(*mock_side_panel_ui_, IsSidePanelShowing())
      .WillOnce(Return(true));
  EXPECT_CALL(*mock_side_panel_ui_,
              Close(SidePanelEntryHideReason::kSidePanelClosed,
                    /*suppress_animations=*/true))
      .Times(1);

  panel_host_->Close(ContextualTasksPanelHost::AnimationStyle::kNoAnimation);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       CloseIsNoOpWhenSidePanelNotShowing) {
  EXPECT_CALL(*mock_side_panel_ui_, IsSidePanelShowing())
      .WillOnce(Return(false));
  EXPECT_CALL(*mock_side_panel_ui_, Close(_, _)).Times(0);

  panel_host_->Close(ContextualTasksPanelHost::AnimationStyle::kStandard);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest, IsPanelInitialized) {
  EXPECT_TRUE(panel_host_->IsPanelInitialized());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       IsPanelOpenForContextualTask) {
  EXPECT_CALL(*mock_side_panel_ui_, IsSidePanelEntryShowing(SidePanelEntry::Key(
                                        SidePanelEntry::Id::kContextualTasks)))
      .WillOnce(Return(true))
      .WillOnce(Return(false));

  EXPECT_TRUE(panel_host_->IsPanelOpenForContextualTask());
  EXPECT_FALSE(panel_host_->IsPanelOpenForContextualTask());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       IsPanelSuppressedWhenGlicIsShowing) {
  EXPECT_CALL(
      *mock_side_panel_ui_,
      IsSidePanelEntryShowing(SidePanelEntry::Key(SidePanelEntry::Id::kGlic)))
      .WillOnce(Return(true))
      .WillOnce(Return(false));

  EXPECT_TRUE(panel_host_->IsPanelSuppressed());
  EXPECT_FALSE(panel_host_->IsPanelSuppressed());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       SetPanelSuppressedForTestingOverridesSuppressedState) {
  panel_host_->SetPanelSuppressedForTesting(true);
  EXPECT_TRUE(panel_host_->IsPanelSuppressed());

  panel_host_->SetPanelSuppressedForTesting(false);
  EXPECT_CALL(
      *mock_side_panel_ui_,
      IsSidePanelEntryShowing(SidePanelEntry::Key(SidePanelEntry::Id::kGlic)))
      .WillOnce(Return(false));
  EXPECT_FALSE(panel_host_->IsPanelSuppressed());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest, NullSidePanelUiIsSafeNoOp) {
  mock_side_panel_ui_.reset();

  panel_host_->Show(ContextualTasksPanelHost::AnimationStyle::kStandard);
  panel_host_->Close(ContextualTasksPanelHost::AnimationStyle::kStandard);
  EXPECT_FALSE(panel_host_->IsPanelOpenForContextualTask());
  EXPECT_FALSE(panel_host_->IsPanelSuppressed());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       NotifyObserversOnEntryShownAndHidden) {
  NiceMock<MockContextualTasksPanelHostObserver> observer;
  panel_host_->AddObserver(&observer);

  SidePanelEntry* entry = side_panel_registry_->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks));
  ASSERT_NE(entry, nullptr);

  {
    testing::InSequence seq;
    EXPECT_CALL(observer,
                OnSurfaceStateChanged(
                    ContextualTasksPanelHost::SurfaceState::kVisible,
                    ContextualTasksPanelHost::StateChangeReason::kUserAction));
    EXPECT_CALL(observer,
                OnSurfaceStateChanged(
                    ContextualTasksPanelHost::SurfaceState::kClosed,
                    ContextualTasksPanelHost::StateChangeReason::kUserAction));
    EXPECT_CALL(
        observer,
        OnSurfaceStateChanged(
            ContextualTasksPanelHost::SurfaceState::kClosed,
            ContextualTasksPanelHost::StateChangeReason::kSystemAction));
    // Window-resized hide with no active tab should not crash.
    EXPECT_CALL(observer,
                OnSurfaceStateChanged(
                    ContextualTasksPanelHost::SurfaceState::kClosed,
                    ContextualTasksPanelHost::StateChangeReason::kUserAction));
  }

  panel_host_->OnEntryShown(entry);
  panel_host_->OnEntryHidden(entry, SidePanelEntryHideReason::kSidePanelClosed);
  panel_host_->OnEntryHidden(entry, SidePanelEntryHideReason::kReplaced);
  panel_host_->OnEntryHidden(entry, SidePanelEntryHideReason::kWindowResized);

  panel_host_->RemoveObserver(&observer);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       CreateViewReturnsNullWhenNoActiveTab) {
  SidePanelEntry* entry = side_panel_registry_->GetEntryForKey(
      SidePanelEntry::Key(SidePanelEntry::Id::kContextualTasks));
  ASSERT_NE(entry, nullptr);

  EXPECT_EQ(entry->GetContent(), nullptr);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       OpenURLFromTabRejectsNullSource) {
  content::OpenURLParams params(
      GURL("https://example.com/"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kCurrentTab, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/false);
  EXPECT_CALL(*browser_window_, OpenURL(_, _)).Times(0);

  EXPECT_EQ(panel_host_->OpenURLFromTab(/*source=*/nullptr, params,
                                        base::NullCallback()),
            nullptr);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       HandleKeyboardEventReturnsFalseWhenNoActiveTab) {
  input::NativeWebKeyboardEvent event(blink::WebInputEvent::Type::kRawKeyDown,
                                      blink::WebInputEvent::kNoModifiers,
                                      base::TimeTicks::Now());
  EXPECT_FALSE(panel_host_->HandleKeyboardEvent(/*source=*/nullptr, event));
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       HandleKeyboardEventForwardsToActiveTabDelegate) {
  MockWebContentsDelegate delegate;
  std::unique_ptr<content::WebContents> active_tab_wc =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  std::unique_ptr<content::WebContents> source_wc =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  active_tab_wc->SetDelegate(&delegate);

  tabs::MockTabInterface mock_tab;
  ON_CALL(mock_tab, GetContents()).WillByDefault(Return(active_tab_wc.get()));
  ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(&mock_tab));

  input::NativeWebKeyboardEvent event(blink::WebInputEvent::Type::kRawKeyDown,
                                      blink::WebInputEvent::kNoModifiers,
                                      base::TimeTicks::Now());
  EXPECT_CALL(delegate, HandleKeyboardEvent(source_wc.get(), _))
      .WillOnce(Return(true));
  EXPECT_TRUE(panel_host_->HandleKeyboardEvent(source_wc.get(), event));

  active_tab_wc->SetDelegate(nullptr);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       SetWebContentsManagesDelegateAndToolbarWebContents) {
  std::unique_ptr<content::WebContents> wc1 =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  std::unique_ptr<content::WebContents> wc2 =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);

  EXPECT_EQ(panel_host_->GetWebContents(), nullptr);
  EXPECT_EQ(panel_host_->GetToolbarWebContents(), nullptr);

  panel_host_->SetWebContents(wc1.get());
  EXPECT_EQ(panel_host_->GetWebContents(), wc1.get());
  EXPECT_EQ(panel_host_->GetToolbarWebContents(), wc1.get());
  EXPECT_EQ(wc1->GetDelegate(), panel_host_.get());

  // Setting the same WebContents is a no-op.
  panel_host_->SetWebContents(wc1.get());
  EXPECT_EQ(wc1->GetDelegate(), panel_host_.get());

  // Switching WebContents clears delegate on previous and attaches to new.
  panel_host_->SetWebContents(wc2.get());
  EXPECT_EQ(wc1->GetDelegate(), nullptr);
  EXPECT_EQ(panel_host_->GetWebContents(), wc2.get());
  EXPECT_EQ(panel_host_->GetToolbarWebContents(), wc2.get());
  EXPECT_EQ(wc2->GetDelegate(), panel_host_.get());

  // Detaching via nullptr clears the delegate.
  panel_host_->SetWebContents(nullptr);
  EXPECT_EQ(wc2->GetDelegate(), nullptr);
  EXPECT_EQ(panel_host_->GetWebContents(), nullptr);

  // Re-attaching and destroying the host clears the delegate on destruction.
  panel_host_->SetWebContents(wc2.get());
  EXPECT_EQ(wc2->GetDelegate(), panel_host_.get());
  panel_host_.reset();
  EXPECT_EQ(wc2->GetDelegate(), nullptr);
}

class TestFileSelectListener : public content::FileSelectListener {
 public:
  explicit TestFileSelectListener(base::OnceClosure on_canceled)
      : on_canceled_(std::move(on_canceled)) {}

  // content::FileSelectListener:
  void FileSelected(std::vector<blink::mojom::FileChooserFileInfoPtr> files,
                    const base::FilePath& base_dir,
                    blink::mojom::FileChooserParams::Mode mode) override {}
  void FileSelectionCanceled() override {
    canceled_ = true;
    if (on_canceled_) {
      std::move(on_canceled_).Run();
    }
  }

  bool canceled() const { return canceled_; }

 private:
  ~TestFileSelectListener() override = default;

  base::OnceClosure on_canceled_;
  bool canceled_ = false;
};

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       RunFileChooser_OpensFileDialogWhenPanelOpen) {
  base::RunLoop run_loop;
  ui::FakeSelectFileDialog::ScopedFactory factory;
  factory.SetOpenCallback(run_loop.QuitClosure());

  std::unique_ptr<content::WebContents> web_contents =
      CreateSearchWebContents();
  panel_host_->SetWebContents(web_contents.get());
  ON_CALL(*mock_side_panel_ui_, IsSidePanelEntryShowing(_))
      .WillByDefault(Return(true));

  auto listener =
      base::MakeRefCounted<TestFileSelectListener>(run_loop.QuitClosure());
  blink::mojom::FileChooserParams params;
  params.mode = blink::mojom::FileChooserParams::Mode::kOpen;
  web_contents->GetDelegate()->RunFileChooser(
      web_contents->GetPrimaryMainFrame(), listener, params);
  run_loop.Run();

  EXPECT_FALSE(listener->canceled());
  ui::FakeSelectFileDialog* dialog = factory.GetLastDialog();
  ASSERT_NE(dialog, nullptr);

  // Close the dialog so FileSelectHelper releases its self-reference.
  dialog->CallFileSelectionCanceled();
  EXPECT_TRUE(listener->canceled());
  panel_host_->SetWebContents(nullptr);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       RunFileChooser_CancelsWhenPanelClosed) {
  ui::FakeSelectFileDialog::ScopedFactory factory;

  std::unique_ptr<content::WebContents> web_contents =
      CreateSearchWebContents();
  panel_host_->SetWebContents(web_contents.get());
  ON_CALL(*mock_side_panel_ui_, IsSidePanelEntryShowing(_))
      .WillByDefault(Return(false));

  auto listener = base::MakeRefCounted<TestFileSelectListener>(
      base::OnceClosure());
  blink::mojom::FileChooserParams params;
  params.mode = blink::mojom::FileChooserParams::Mode::kOpen;
  web_contents->GetDelegate()->RunFileChooser(
      web_contents->GetPrimaryMainFrame(), listener, params);

  EXPECT_TRUE(listener->canceled());
  EXPECT_EQ(factory.GetLastDialog(), nullptr);
  panel_host_->SetWebContents(nullptr);
}

class RecordingWebContentsDelegate : public content::WebContentsDelegate {
 public:
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)>
          navigation_handle_callback) override {
    last_source_ = source;
    last_params_.emplace(params);
    ++open_url_call_count_;
    return nullptr;
  }

  void Reset() {
    last_source_ = nullptr;
    last_params_.reset();
    open_url_call_count_ = 0;
  }

  int open_url_call_count() const { return open_url_call_count_; }
  const content::WebContents* last_source() const { return last_source_; }
  const std::optional<content::OpenURLParams>& last_params() const {
    return last_params_;
  }

 private:
  int open_url_call_count_ = 0;
  raw_ptr<content::WebContents> last_source_ = nullptr;
  std::optional<content::OpenURLParams> last_params_;
};

class TestContextualTasksUiService : public MockContextualTasksUiService {
 public:
  using MockContextualTasksUiService::MockContextualTasksUiService;

  MOCK_METHOD(bool,
              HandleNavigation,
              (content::OpenURLParams url_params,
               content::WebContents* source_contents,
               bool is_from_embedded_page,
               bool from_can_create_window,
               bool is_same_site_or_from_ui,
               const std::optional<url::Origin>& initiator_origin,
               const std::optional<content::GlobalRenderFrameHostToken>&
                   initiator_frame_token,
               const blink::mojom::WindowFeatures& window_features),
              (override));
};

std::unique_ptr<KeyedService> BuildMockContextualTasksService(
    content::BrowserContext* context) {
  return std::make_unique<NiceMock<MockContextualTasksService>>();
}

class ContextualTasksPanelHostDesktopAndroidOpenURLTest : public testing::Test {
 public:
  void SetUp() override {
    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactory(
        ContextualTasksServiceFactory::GetInstance(),
        base::BindRepeating(&BuildMockContextualTasksService));
    profile_ = profile_builder.Build();

    auto* contextual_tasks_service =
        ContextualTasksServiceFactory::GetForProfile(profile_.get());
    auto ui_service = std::make_unique<NiceMock<TestContextualTasksUiService>>(
        profile_.get(), contextual_tasks_service,
        /*identity_manager=*/nullptr,
        /*aim_eligibility_service=*/nullptr,
        /*eligibility_manager=*/nullptr,
        /*cookie_synchronizer=*/nullptr);
    ui_service_ = ui_service.get();
    ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindLambdaForTesting([ui_service = std::move(ui_service)](
                                       content::BrowserContext*) mutable
                                       -> std::unique_ptr<KeyedService> {
          return std::move(ui_service);
        }));

    ON_CALL(mock_browser_, GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(mock_browser_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(unowned_user_data_host_));
    ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(nullptr));
    tab_list_registration_.emplace(unowned_user_data_host_, mock_tab_list_);

    active_tab_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    active_tab_contents_->SetDelegate(&active_tab_delegate_);
    ON_CALL(mock_active_tab_, GetContents())
        .WillByDefault(Return(active_tab_contents_.get()));

    panel_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    host_ =
        std::make_unique<ContextualTasksPanelHostDesktopAndroid>(&mock_browser_);
    host_->SetWebContents(panel_contents_.get());
  }

  void TearDown() override {
    host_.reset();
    panel_contents_.reset();
    active_tab_delegate_.Reset();
    active_tab_contents_->SetDelegate(nullptr);
    active_tab_contents_.reset();
    tab_list_registration_.reset();
    ui_service_ = nullptr;
    profile_.reset();
  }

  void EnableActiveTab() {
    ON_CALL(mock_tab_list_, GetActiveTab())
        .WillByDefault(Return(&mock_active_tab_));
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<TestContextualTasksUiService> ui_service_ = nullptr;
  ui::UnownedUserDataHost unowned_user_data_host_;
  NiceMock<MockBrowserWindowInterface> mock_browser_;
  NiceMock<MockTabListInterface> mock_tab_list_;
  std::optional<ui::ScopedUnownedUserData<TabListInterface>>
      tab_list_registration_;
  tabs::MockTabInterface mock_active_tab_;
  RecordingWebContentsDelegate active_tab_delegate_;
  std::unique_ptr<content::WebContents> active_tab_contents_;
  std::unique_ptr<content::WebContents> panel_contents_;
  std::unique_ptr<ContextualTasksPanelHostDesktopAndroid> host_;
};

TEST_F(ContextualTasksPanelHostDesktopAndroidOpenURLTest,
       OpenURLFromTab_RejectsMismatchedSource) {
  EnableActiveTab();
  std::unique_ptr<content::WebContents> other_contents =
      content::WebContentsTester::CreateTestWebContents(profile_.get(),
                                                        nullptr);
  content::OpenURLParams params(
      GURL("https://example.com"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);

  EXPECT_EQ(nullptr, host_->OpenURLFromTab(other_contents.get(), params,
                                           base::NullCallback()));
  EXPECT_EQ(nullptr,
            host_->OpenURLFromTab(nullptr, params, base::NullCallback()));
  EXPECT_EQ(0, active_tab_delegate_.open_url_call_count());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidOpenURLTest,
       OpenURLFromTab_RejectsInvalidAndNonHttpSchemes) {
  EnableActiveTab();
  for (const char* url_str :
       {"", "javascript:alert(1)", "file:///etc/passwd", "chrome://settings"}) {
    content::OpenURLParams params(
        GURL(url_str), content::Referrer(),
        ui::mojom::WindowOpenDisposition::kNewForegroundTab,
        ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);
    EXPECT_EQ(nullptr, host_->OpenURLFromTab(panel_contents_.get(), params,
                                             base::NullCallback()));
  }
  EXPECT_EQ(0, active_tab_delegate_.open_url_call_count());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidOpenURLTest,
       OpenURLFromTab_AllowsContextualTasksUrlInCurrentTab) {
  EnableActiveTab();
  content::OpenURLParams params(
      GURL(chrome::kChromeUIContextualTasksURL), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kCurrentTab, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/false);

  EXPECT_EQ(panel_contents_.get(),
            host_->OpenURLFromTab(panel_contents_.get(), params,
                                  base::NullCallback()));
  EXPECT_EQ(0, active_tab_delegate_.open_url_call_count());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidOpenURLTest,
       OpenURLFromTab_StripsUnactivatedUserGestureAndClampsDisposition) {
  EnableActiveTab();
  content::OpenURLParams params(
      GURL("https://example.com/article"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kCurrentTab, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  params.user_gesture = true;
  params.frame_tree_node_id = content::FrameTreeNodeId(42);

  host_->OpenURLFromTab(panel_contents_.get(), params, base::NullCallback());

  ASSERT_EQ(1, active_tab_delegate_.open_url_call_count());
  EXPECT_EQ(active_tab_contents_.get(), active_tab_delegate_.last_source());
  ASSERT_TRUE(active_tab_delegate_.last_params().has_value());
  EXPECT_FALSE(active_tab_delegate_.last_params()->user_gesture);
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kNewForegroundTab,
            active_tab_delegate_.last_params()->disposition);
  EXPECT_FALSE(active_tab_delegate_.last_params()->frame_tree_node_id);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidOpenURLTest,
       OpenURLFromTab_RoutesVerifiedUserActivationThroughHandleNavigation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelRearchitecture}, {});
  EnableActiveTab();

  // Simulate transient user activation on the side panel's main frame.
  content::RenderFrameHost* main_frame = panel_contents_->GetPrimaryMainFrame();
  content::RenderFrameHostTester::For(main_frame)->SimulateUserActivation();

  content::OpenURLParams params(
      GURL("https://example.com/citation"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);
  params.user_gesture = true;
  params.initiator_frame_token = main_frame->GetFrameToken();
  params.initiator_process_id = main_frame->GetProcess()->GetDeprecatedID();

  EXPECT_CALL(*ui_service_, HandleNavigation(_, panel_contents_.get(), false,
                                             false, false, _, _, _))
      .WillOnce(Return(true));

  EXPECT_EQ(nullptr, host_->OpenURLFromTab(panel_contents_.get(), params,
                                           base::NullCallback()));
  EXPECT_EQ(0, active_tab_delegate_.open_url_call_count());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidOpenURLTest,
       OpenURLFromTab_RejectsCrossWebContentsInitiatorAndClearsMetadata) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitWithFeatures(
      {kContextualTasks, kContextualTasksSidePanelRearchitecture}, {});
  EnableActiveTab();

  // Give transient user activation to the active tab's frame, not the panel.
  content::RenderFrameHost* active_tab_frame =
      active_tab_contents_->GetPrimaryMainFrame();
  content::RenderFrameHostTester::For(active_tab_frame)
      ->SimulateUserActivation();

  content::OpenURLParams params(
      GURL("https://example.com/spoof"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewForegroundTab,
      ui::PAGE_TRANSITION_LINK, /*is_renderer_initiated=*/true);
  params.user_gesture = true;
  params.initiator_frame_token = active_tab_frame->GetFrameToken();
  params.initiator_process_id =
      active_tab_frame->GetProcess()->GetDeprecatedID();
  params.initiator_origin = url::Origin::Create(GURL("https://evil.example"));

  EXPECT_CALL(*ui_service_, HandleNavigation(_, _, _, _, _, _, _, _)).Times(0);

  host_->OpenURLFromTab(panel_contents_.get(), params, base::NullCallback());

  ASSERT_EQ(1, active_tab_delegate_.open_url_call_count());
  ASSERT_TRUE(active_tab_delegate_.last_params().has_value());
  EXPECT_FALSE(active_tab_delegate_.last_params()->user_gesture);
  EXPECT_FALSE(
      active_tab_delegate_.last_params()->initiator_frame_token.has_value());
  EXPECT_TRUE(
      active_tab_delegate_.last_params()->initiator_origin->opaque());
  // Active tab's activation must not have been consumed.
  EXPECT_TRUE(active_tab_frame->HasTransientUserActivation());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidOpenURLTest,
       OpenURLFromTab_PreservesContextMenuDisposition) {
  EnableActiveTab();
  content::OpenURLParams params(
      GURL("https://example.com/incognito"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kOffTheRecord, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/false);
  params.started_from_context_menu = true;
  params.user_gesture = true;

  host_->OpenURLFromTab(panel_contents_.get(), params, base::NullCallback());

  ASSERT_EQ(1, active_tab_delegate_.open_url_call_count());
  ASSERT_TRUE(active_tab_delegate_.last_params().has_value());
  EXPECT_EQ(ui::mojom::WindowOpenDisposition::kOffTheRecord,
            active_tab_delegate_.last_params()->disposition);
  EXPECT_TRUE(active_tab_delegate_.last_params()->user_gesture);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidOpenURLTest,
       OpenURLFromTab_UnactivatedRearchRequestBypassesHandleNavigation) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeature(kContextualTasksSidePanelRearchitecture);
  EnableActiveTab();

  content::OpenURLParams params(
      GURL("https://example.com/popup"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kNewPopup, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/true);
  params.user_gesture = false;

  EXPECT_CALL(*ui_service_, HandleNavigation(_, _, _, _, _, _, _, _)).Times(0);

  host_->OpenURLFromTab(panel_contents_.get(), params, base::NullCallback());
  EXPECT_EQ(1, active_tab_delegate_.open_url_call_count());
}

class ContextualTasksPanelHostDesktopAndroidToolbarScrimTest
    : public testing::Test {
 public:
  void TearDown() override {
    host_.reset();
    second_panel_contents_.reset();
    panel_contents_.reset();
    tab_list_registration_.reset();
    ui_service_ = nullptr;
    profile_.reset();
    scoped_variations_ids_provider_.reset();
    rvh_test_enabler_.reset();
    task_environment_.reset();
  }

  void InitHost(bool enable_rearchitecture) {
    if (enable_rearchitecture) {
      feature_list_.InitWithFeatures(
          {kContextualTasks, kContextualTasksSidePanelRearchitecture}, {});
    } else {
      feature_list_.InitAndDisableFeature(
          kContextualTasksSidePanelRearchitecture);
    }
    // Initialize BrowserTaskEnvironment after ScopedFeatureList to avoid TSAN
    // races with ThreadPool worker threads.
    task_environment_.emplace();
    rvh_test_enabler_.emplace();

    scoped_variations_ids_provider_.emplace(
        variations::VariationsIdsProvider::Mode::kUseSignedInState);

    TestingProfile::Builder profile_builder;
    profile_builder.AddTestingFactory(
        ChromeSigninClientFactory::GetInstance(),
        base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                            &test_url_loader_factory_));
    profile_builder.AddTestingFactory(
        ContextualTasksServiceFactory::GetInstance(),
        base::BindRepeating(&BuildMockContextualTasksService));
    profile_ = profile_builder.Build();

    auto* contextual_tasks_service =
        ContextualTasksServiceFactory::GetForProfile(profile_.get());
    auto ui_service =
        std::make_unique<NiceMock<MockContextualTasksUiService>>(
            profile_.get(), contextual_tasks_service,
            /*identity_manager=*/nullptr,
            /*aim_eligibility_service=*/nullptr,
            /*eligibility_manager=*/nullptr,
            /*cookie_synchronizer=*/nullptr);
    ui_service_ = ui_service.get();
    ContextualTasksUiServiceFactory::GetInstance()->SetTestingFactory(
        profile_.get(),
        base::BindLambdaForTesting([service = std::move(ui_service)](
                                       content::BrowserContext*) mutable
                                       -> std::unique_ptr<KeyedService> {
          return std::move(service);
        }));

    ON_CALL(mock_browser_, GetProfile())
        .WillByDefault(Return(profile_.get()));
    ON_CALL(mock_browser_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(unowned_user_data_host_));
    ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(nullptr));
    tab_list_registration_.emplace(unowned_user_data_host_, mock_tab_list_);

    panel_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    second_panel_contents_ = content::WebContentsTester::CreateTestWebContents(
        profile_.get(), nullptr);
    host_ =
        std::make_unique<ContextualTasksPanelHostDesktopAndroid>(&mock_browser_);
  }

 protected:
  base::test::ScopedFeatureList feature_list_;
  std::optional<content::BrowserTaskEnvironment> task_environment_;
  std::optional<content::RenderViewHostTestEnabler> rvh_test_enabler_;
  std::optional<variations::test::ScopedVariationsIdsProvider>
      scoped_variations_ids_provider_;
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestingProfile> profile_;
  raw_ptr<MockContextualTasksUiService> ui_service_ = nullptr;
  ui::UnownedUserDataHost unowned_user_data_host_;
  NiceMock<MockBrowserWindowInterface> mock_browser_;
  NiceMock<MockTabListInterface> mock_tab_list_;
  std::optional<ui::ScopedUnownedUserData<TabListInterface>>
      tab_list_registration_;
  std::unique_ptr<content::WebContents> panel_contents_;
  std::unique_ptr<content::WebContents> second_panel_contents_;
  std::unique_ptr<ContextualTasksPanelHostDesktopAndroid> host_;
};

TEST_F(ContextualTasksPanelHostDesktopAndroidToolbarScrimTest,
       GetToolbarWebContents_ReturnsContentWhenRearchDisabled) {
  InitHost(/*enable_rearchitecture=*/false);
  host_->SetWebContents(panel_contents_.get());

  EXPECT_EQ(panel_contents_.get(), host_->GetToolbarWebContents());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidToolbarScrimTest,
       GetToolbarWebContents_LazilyCreatedAndPersistentWhenRearchOn) {
  InitHost(/*enable_rearchitecture=*/true);

  // Toolbar WebContents is not eagerly created at construction time.
  EXPECT_EQ(nullptr, host_->GetToolbarWebContents());

  host_->SetWebContents(panel_contents_.get());

  content::WebContents* toolbar_wc = host_->GetToolbarWebContents();
  ASSERT_NE(nullptr, toolbar_wc);
  EXPECT_NE(panel_contents_.get(), toolbar_wc);
  EXPECT_EQ(&mock_browser_, webui::GetBrowserWindowInterface(toolbar_wc));
  EXPECT_EQ(GURL(chrome::kChromeUIContextualTasksToolbarURL),
            toolbar_wc->GetVisibleURL());

  // Toolbar WebContents persists across detach and task swap.
  host_->SetWebContents(nullptr);
  EXPECT_EQ(toolbar_wc, host_->GetToolbarWebContents());
  EXPECT_EQ(&mock_browser_, webui::GetBrowserWindowInterface(toolbar_wc));

  host_->SetWebContents(second_panel_contents_.get());
  EXPECT_EQ(toolbar_wc, host_->GetToolbarWebContents());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidToolbarScrimTest,
       SetErrorPageVisible_PrecedenceOverGhostLoader) {
  InitHost(/*enable_rearchitecture=*/true);
  host_->SetWebContents(panel_contents_.get());

  EXPECT_FALSE(host_->IsGhostLoaderVisible());
  EXPECT_FALSE(host_->IsErrorPageVisible());

  host_->SetGhostLoaderVisible(true);
  EXPECT_TRUE(host_->IsGhostLoaderVisible());
  EXPECT_FALSE(host_->IsErrorPageVisible());

  // Error scrim takes precedence over ghost loader.
  host_->SetErrorPageVisible(true);
  EXPECT_TRUE(host_->IsErrorPageVisible());
  EXPECT_FALSE(host_->IsGhostLoaderVisible());

  // Clearing error scrim reveals the ghost loader again.
  host_->SetErrorPageVisible(false);
  EXPECT_FALSE(host_->IsErrorPageVisible());
  EXPECT_TRUE(host_->IsGhostLoaderVisible());

  host_->SetGhostLoaderVisible(false);
  EXPECT_FALSE(host_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidToolbarScrimTest,
       ScrimVisibility_IgnoredWhenRearchitectureDisabled) {
  InitHost(/*enable_rearchitecture=*/false);

  host_->SetErrorPageVisible(true);
  host_->SetGhostLoaderVisible(true);
  EXPECT_FALSE(host_->IsErrorPageVisible());
  EXPECT_FALSE(host_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidToolbarScrimTest,
       SetErrorPageVisible_BeforeAttachPersistsAcrossAttach) {
  InitHost(/*enable_rearchitecture=*/true);

  host_->SetErrorPageVisible(true);
  EXPECT_TRUE(host_->IsErrorPageVisible());
  host_->SetWebContents(panel_contents_.get());
  EXPECT_TRUE(host_->IsErrorPageVisible());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidToolbarScrimTest,
       NavigationObserver_TogglesGhostLoaderOnNonAiAndDismissesOnPaint) {
  InitHost(/*enable_rearchitecture=*/true);
  host_->SetWebContents(panel_contents_.get());

  const GURL non_ai_url("https://www.google.com/search?q=test");
  const GURL ai_url("https://www.google.com/search?udm=50");
  ON_CALL(*ui_service_, IsAiUrl(non_ai_url)).WillByDefault(Return(false));
  ON_CALL(*ui_service_, IsSearchResultsUrl(non_ai_url))
      .WillByDefault(Return(true));
  ON_CALL(*ui_service_, IsAiUrl(ai_url)).WillByDefault(Return(true));

  // Starting a non-AI navigation shows the ghost loader.
  auto non_ai_nav = content::NavigationSimulator::CreateBrowserInitiated(
      non_ai_url, panel_contents_.get());
  non_ai_nav->Start();
  EXPECT_TRUE(host_->IsGhostLoaderVisible());

  // Keep loading after Commit() so DidStopLoading() does not dismiss early,
  // ensuring DidFirstVisuallyNonEmptyPaint() drives dismissal.
  non_ai_nav->SetKeepLoading(true);
  non_ai_nav->Commit();
  EXPECT_TRUE(host_->IsGhostLoaderVisible());
  host_->navigation_observer_for_testing().DidFirstVisuallyNonEmptyPaint();
  EXPECT_FALSE(host_->IsGhostLoaderVisible());

  // Starting an AI navigation keeps the ghost loader hidden.
  auto ai_nav = content::NavigationSimulator::CreateBrowserInitiated(
      ai_url, panel_contents_.get());
  ai_nav->Start();
  EXPECT_FALSE(host_->IsGhostLoaderVisible());

  // Starting a non-committable external navigation does not flash the ghost
  // loader.
  const GURL external_url("https://example.com/page");
  ON_CALL(*ui_service_, IsAiUrl(external_url)).WillByDefault(Return(false));
  auto external_nav = content::NavigationSimulator::CreateBrowserInitiated(
      external_url, panel_contents_.get());
  external_nav->Start();
  EXPECT_FALSE(host_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidToolbarScrimTest,
       WebContentsDestroyed_ClearsObservedWebContentsAndGhostLoader) {
  InitHost(/*enable_rearchitecture=*/true);
  host_->SetWebContents(panel_contents_.get());
  host_->SetGhostLoaderVisible(true);
  EXPECT_TRUE(host_->IsGhostLoaderVisible());

  // Destroying the attached WebContents must not leave web_contents_ dangling.
  panel_contents_.reset();
  EXPECT_EQ(nullptr, host_->GetWebContents());
  EXPECT_FALSE(host_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidToolbarScrimTest,
       NavigationObserver_RedirectAndStopLoadingAndAboutBlank) {
  InitHost(/*enable_rearchitecture=*/true);
  host_->SetWebContents(panel_contents_.get());

  const GURL non_ai_url("https://www.google.com/search?q=test");
  const GURL ai_url("https://www.google.com/search?udm=50");
  ON_CALL(*ui_service_, IsAiUrl(non_ai_url)).WillByDefault(Return(false));
  ON_CALL(*ui_service_, IsSearchResultsUrl(non_ai_url))
      .WillByDefault(Return(true));
  ON_CALL(*ui_service_, IsAiUrl(ai_url)).WillByDefault(Return(true));

  // Redirect from AI URL to committable non-AI URL shows ghost loader, and
  // committing + DidStopLoading dismisses it.
  auto nav = content::NavigationSimulator::CreateBrowserInitiated(
      ai_url, panel_contents_.get());
  nav->Start();
  EXPECT_FALSE(host_->IsGhostLoaderVisible());
  nav->Redirect(non_ai_url);
  EXPECT_TRUE(host_->IsGhostLoaderVisible());
  nav->Commit();
  EXPECT_FALSE(host_->IsGhostLoaderVisible());

  // Starting about:blank sets ignore_next_stop_loading_for_about_blank_ so the
  // subsequent DidStopLoading does not dismiss an active ghost loader.
  host_->SetGhostLoaderVisible(true);
  auto blank_nav = content::NavigationSimulator::CreateBrowserInitiated(
      GURL("about:blank"), panel_contents_.get());
  blank_nav->Start();
  blank_nav->Commit();
  EXPECT_TRUE(host_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidToolbarScrimTest,
       ToolbarCommitAndThreadTitleChangeSyncSafely) {
  // Ensure `ContextualTasksUIConfig::IsWebUIEnabled()` returns true even on
  // non-desktop Android bots so the toolbar WebUI controller is created.
  base::android::device_info::set_is_desktop_for_testing(true);
  base::ScopedClosureRunner reset_form_factor(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));

  InitHost(/*enable_rearchitecture=*/true);
  host_->SetWebContents(panel_contents_.get());

  const GURL ai_url("https://www.google.com/search?udm=50");
  ON_CALL(*ui_service_, IsAiUrl(ai_url)).WillByDefault(Return(true));
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      panel_contents_.get(), ai_url);

  // Committing the toolbar WebContents triggers ToolbarWebContentsObserver and
  // syncs toolbar state from the attached panel WebContents.
  content::WebContents* toolbar_wc = host_->GetToolbarWebContents();
  ASSERT_NE(nullptr, toolbar_wc);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      toolbar_wc, GURL(chrome::kChromeUIContextualTasksToolbarURL));
  ContextualTasksUIBase* toolbar_ui =
      ContextualTasksUIBase::FromWebContents(toolbar_wc);
  ASSERT_NE(nullptr, toolbar_ui);
  EXPECT_TRUE(toolbar_ui->IsAiPage());
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);

  // Updating the thread title on user data triggers OnThreadTitleChanged().
  lens::SearchToClientMessage message;
  message.mutable_update_thread_title()->set_title("Test Thread");
  std::vector<uint8_t> bytes(message.ByteSizeLong());
  ASSERT_TRUE(message.SerializeToArray(bytes.data(), bytes.size()));
  auto* user_data =
      ContextualTasksWebContentsUserData::GetOrCreateForWebContents(
          panel_contents_.get());
  ASSERT_TRUE(user_data->OnSearchMessageReceived(bytes));
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "Test Thread");
  EXPECT_EQ(panel_contents_.get(), host_->GetWebContents());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidToolbarScrimTest,
       SetWebContents_ShowsGhostLoaderWhenAttachingLoadingNonAiContents) {
  InitHost(/*enable_rearchitecture=*/true);

  const GURL non_ai_url("https://www.google.com/search?q=loading");
  ON_CALL(*ui_service_, IsAiUrl(non_ai_url)).WillByDefault(Return(false));
  ON_CALL(*ui_service_, IsSearchResultsUrl(non_ai_url))
      .WillByDefault(Return(true));

  auto nav = content::NavigationSimulator::CreateBrowserInitiated(
      non_ai_url, panel_contents_.get());
  nav->Start();
  ASSERT_TRUE(panel_contents_->IsLoading());

  host_->SetWebContents(panel_contents_.get());
  EXPECT_TRUE(host_->IsGhostLoaderVisible());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidToolbarScrimTest,
       NavigationObserver_PendingNonAiNavigationClearsThreadTitle) {
  // Ensure `ContextualTasksUIConfig::IsWebUIEnabled()` returns true even on
  // non-desktop Android bots so the toolbar WebUI controller is created.
  base::android::device_info::set_is_desktop_for_testing(true);
  base::ScopedClosureRunner reset_form_factor(base::BindOnce(
      &base::android::device_info::reset_is_desktop_for_testing));

  InitHost(/*enable_rearchitecture=*/true);
  host_->SetWebContents(panel_contents_.get());

  content::WebContents* toolbar_wc = host_->GetToolbarWebContents();
  ASSERT_NE(nullptr, toolbar_wc);
  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      toolbar_wc, GURL(chrome::kChromeUIContextualTasksToolbarURL));
  auto* toolbar_ui = ContextualTasksUIBase::FromWebContents(toolbar_wc);
  ASSERT_NE(nullptr, toolbar_ui);

  const GURL ai_url("https://www.google.com/search?udm=50&q=hello+world");
  const GURL non_ai_url("https://www.google.com/search?q=test");
  ON_CALL(*ui_service_, IsAiUrl(ai_url)).WillByDefault(Return(true));
  ON_CALL(*ui_service_, IsAiUrl(non_ai_url)).WillByDefault(Return(false));
  ON_CALL(*ui_service_, IsSearchResultsUrl(non_ai_url))
      .WillByDefault(Return(true));

  content::NavigationSimulator::NavigateAndCommitFromBrowser(
      panel_contents_.get(), ai_url);
  toolbar_ui->SetThreadTitle("Test Thread");
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), "Test Thread");

  // Starting a committable non-AI navigation clears the thread title before
  // commit and marks the toolbar as non-AI.
  auto non_ai_nav = content::NavigationSimulator::CreateBrowserInitiated(
      non_ai_url, panel_contents_.get());
  non_ai_nav->Start();
  EXPECT_EQ(toolbar_ui->GetThreadTitle(), std::nullopt);
  EXPECT_FALSE(toolbar_ui->IsAiPage());
}

TEST_F(ContextualTasksPanelHostDesktopAndroidToolbarScrimTest,
       NavigationObserver_FirstPaintWhileWaitingForUrlKeepsGhostLoader) {
  InitHost(/*enable_rearchitecture=*/true);

  base::Uuid task_id = base::Uuid::GenerateRandomV4();
  ContextualSearchWebContentsHelper::CreateForWebContents(
      panel_contents_.get());
  auto* helper =
      ContextualSearchWebContentsHelper::FromWebContents(panel_contents_.get());
  helper->SetTaskSession(task_id, nullptr, nullptr);
  ui_service_->AddPendingUrlCallback(task_id, base::NullCallback());

  const GURL non_ai_url("https://www.google.com/search?q=test");
  ON_CALL(*ui_service_, IsAiUrl(non_ai_url)).WillByDefault(Return(false));
  ON_CALL(*ui_service_, IsSearchResultsUrl(non_ai_url))
      .WillByDefault(Return(true));

  host_->SetWebContents(panel_contents_.get());
  EXPECT_TRUE(host_->IsGhostLoaderVisible());

  // Even after a navigation to a non-blank URL starts, first paint while the
  // task is still waiting for its URL must keep the ghost loader visible.
  auto nav = content::NavigationSimulator::CreateBrowserInitiated(
      non_ai_url, panel_contents_.get());
  nav->Start();
  EXPECT_TRUE(host_->IsGhostLoaderVisible());
  host_->navigation_observer_for_testing().DidFirstVisuallyNonEmptyPaint();
  EXPECT_TRUE(host_->IsGhostLoaderVisible());
}

}  // namespace
}  // namespace contextual_tasks
