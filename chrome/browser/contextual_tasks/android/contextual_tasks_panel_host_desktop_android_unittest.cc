// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/android/contextual_tasks_panel_host_desktop_android.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/run_loop.h"
#include "base/time/time.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_panel_host.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_permission_controller.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_panel_controller.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/side_panel/mock_side_panel_ui.h"
#include "chrome/browser/ui/side_panel/side_panel_entry.h"
#include "chrome/browser/ui/side_panel/side_panel_enums.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/test/base/testing_profile.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/permissions/test/permission_test_util.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "content/public/browser/file_select_listener.h"
#include "content/public/browser/media_stream_request.h"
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
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/choosers/file_chooser.mojom.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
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
       OpenURLFromTabDelegatesToBrowserWindow) {
  content::OpenURLParams params(
      GURL("https://example.com/"), content::Referrer(),
      ui::mojom::WindowOpenDisposition::kCurrentTab, ui::PAGE_TRANSITION_LINK,
      /*is_renderer_initiated=*/false);
  EXPECT_CALL(*browser_window_, OpenURL(_, _)).WillOnce(Return(nullptr));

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

}  // namespace
}  // namespace contextual_tasks
