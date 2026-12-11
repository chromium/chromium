// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/android/contextual_tasks_panel_host_desktop_android.h"

#include <memory>
#include <optional>

#include "base/functional/bind.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_permission_controller.h"
#include "chrome/browser/contextual_tasks/mock_contextual_tasks_panel_controller.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/side_panel/mock_side_panel_ui.h"
#include "chrome/browser/ui/side_panel/side_panel_registry.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/browser/media_stream_request.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/mediastream/media_stream_request.h"
#include "third_party/blink/public/mojom/mediastream/media_stream.mojom.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace contextual_tasks {
namespace {

using ::testing::_;
using ::testing::NiceMock;
using ::testing::Return;
using ::testing::ReturnRef;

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

    side_panel_registry_ =
        std::make_unique<SidePanelRegistry>(browser_window_.get());
    panel_host_ = std::make_unique<ContextualTasksPanelHostDesktopAndroid>(
        browser_window_.get());
  }

  void TearDown() override {
    panel_host_.reset();
    side_panel_registry_.reset();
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

  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  ui::UnownedUserDataHost unowned_user_data_host_;
  NiceMock<MockTabListInterface> mock_tab_list_;
  std::optional<ui::ScopedUnownedUserData<TabListInterface>>
      tab_list_registration_;
  NiceMock<MockSidePanelUI> mock_side_panel_ui_{unowned_user_data_host_};
  std::unique_ptr<NiceMock<MockBrowserWindowInterface>> browser_window_;
  std::unique_ptr<SidePanelRegistry> side_panel_registry_;
  std::unique_ptr<ContextualTasksPanelHostDesktopAndroid> panel_host_;
};

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       BlocksMediaAccessWhenPanelClosed) {
  std::unique_ptr<content::WebContents> web_contents =
      CreateSearchWebContents();
  panel_host_->SetWebContents(web_contents.get());
  ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);

  ON_CALL(mock_side_panel_ui_, IsSidePanelEntryShowing(_))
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
  ON_CALL(mock_side_panel_ui_, IsSidePanelEntryShowing(_))
      .WillByDefault(Return(true));

  // Without a panel permission controller, media access fails closed.
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  NiceMock<MockContextualTasksPanelController> panel_controller(
      browser_window_.get());
  ContextualTasksPermissionController permission_controller(nullptr);
  ON_CALL(panel_controller, permission_controller())
      .WillByDefault(Return(&permission_controller));
  permission_controller.RegisterWebContents(web_contents.get(),
                                            /*start_inactive=*/false);
  permission_controller.SetActiveWebContents(web_contents.get());

  web_contents->WasHidden();
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  web_contents->WasShown();
  EXPECT_EQ(SendMediaAccessRequest(web_contents.get(),
                                   blink::mojom::MediaStreamType::NO_SERVICE),
            blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);

  permission_controller.UnregisterWebContents(web_contents.get());
  panel_host_->SetWebContents(nullptr);
}

TEST_F(ContextualTasksPanelHostDesktopAndroidTest,
       GatesMediaAccessOnPermissionControllerActiveState) {
  std::unique_ptr<content::WebContents> web_contents =
      CreateSearchWebContents();
  panel_host_->SetWebContents(web_contents.get());
  ON_CALL(mock_side_panel_ui_, IsSidePanelEntryShowing(_))
      .WillByDefault(Return(true));
  ASSERT_EQ(web_contents->GetVisibility(), content::Visibility::VISIBLE);

  NiceMock<MockContextualTasksPanelController> panel_controller(
      browser_window_.get());
  ContextualTasksPermissionController permission_controller(nullptr);
  ON_CALL(panel_controller, permission_controller())
      .WillByDefault(Return(&permission_controller));

  permission_controller.RegisterWebContents(web_contents.get(),
                                            /*start_inactive=*/true);
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  permission_controller.SetActiveWebContents(web_contents.get());
  EXPECT_EQ(SendMediaAccessRequest(web_contents.get(),
                                   blink::mojom::MediaStreamType::NO_SERVICE),
            blink::mojom::MediaStreamRequestResult::NOT_SUPPORTED);

  permission_controller.SetActiveWebContents(nullptr);
  EXPECT_EQ(SendMediaAccessRequest(
                web_contents.get(),
                blink::mojom::MediaStreamType::DEVICE_AUDIO_CAPTURE),
            blink::mojom::MediaStreamRequestResult::INVALID_STATE);

  permission_controller.UnregisterWebContents(web_contents.get());
  panel_host_->SetWebContents(nullptr);
}

}  // namespace
}  // namespace contextual_tasks
