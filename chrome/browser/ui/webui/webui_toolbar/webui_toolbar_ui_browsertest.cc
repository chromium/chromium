// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_ui.h"

#include <memory>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/json/json_reader.h"
#include "base/run_loop.h"
#include "base/values.h"
#include "build/build_config.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/ui/browser_command_controller.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/webui/theme_colors_source_manager.h"
#include "chrome/browser/ui/webui/theme_colors_source_manager_factory.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/browser/ui/webui/webui_toolbar/adapters/toolbar_state_fetcher_impl.h"
#include "chrome/browser/ui/webui/webui_toolbar/webui_toolbar_test_utils.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/testing_profile.h"
#include "components/browser_apis/browser_controls/browser_controls_api.mojom.h"
#include "components/browser_apis/ui_controllers/toolbar/toolbar_ui_api_data_model.mojom.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/common/content_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/test_web_ui.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/loader/local_resource_loader_config.mojom.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/geometry/rect_f.h"
#include "url/gurl.h"

namespace {

// Helper class to manage mojo remote to the WebUIToolbarUI.
class ToolbarUIServiceConnectionManager {
 public:
  explicit ToolbarUIServiceConnectionManager(WebUIToolbarUI* ui) {
    ui->BindInterface(service_remote_.BindNewPipeAndPassReceiver());
  }

  // Not movable or copyable.
  ToolbarUIServiceConnectionManager(const ToolbarUIServiceConnectionManager&) =
      delete;
  ToolbarUIServiceConnectionManager& operator=(
      const ToolbarUIServiceConnectionManager&) = delete;

  void RegisterObserver() {
    service_remote_->GetInitialState(base::BindOnce(
        [](ToolbarUIServiceConnectionManager* self,
           base::expected<toolbar_ui_api::mojom::InitialStatePtr,
                          mojo_base::mojom::ErrorPtr> result) {
          ASSERT_TRUE(result.has_value());
          self->mock_observer_.Bind(std::move(result.value()->update_stream));
        },
        base::Unretained(this)));
    service_remote_.FlushForTesting();
  }

  void FlushForTesting() { service_remote_.FlushForTesting(); }

  bool is_bound() { return service_remote_.is_bound(); }
  bool is_connected() { return service_remote_.is_connected(); }

  MockToolbarUIObserver& mock_observer() { return mock_observer_; }

 private:
  testing::StrictMock<MockToolbarUIObserver> mock_observer_;
  mojo::Remote<toolbar_ui_api::mojom::ToolbarUIService> service_remote_;
};

// Helper class to manage mojo remote to the WebUIToolbarUI.
class BrowserControlsServiceConnectionManager {
 public:
  explicit BrowserControlsServiceConnectionManager(WebUIToolbarUI* ui) {
    ui->BindInterface(service_remote_.BindNewPipeAndPassReceiver());
  }

  // Not movable or copyable.
  BrowserControlsServiceConnectionManager(
      const BrowserControlsServiceConnectionManager&) = delete;
  BrowserControlsServiceConnectionManager& operator=(
      const BrowserControlsServiceConnectionManager&) = delete;

  void FlushForTesting() { service_remote_.FlushForTesting(); }

  bool is_bound() { return service_remote_.is_bound(); }
  bool is_connected() { return service_remote_.is_connected(); }

 private:
  mojo::Remote<browser_controls_api::mojom::BrowserControlsService>
      service_remote_;
};

class BrowserControlsDelegate
    : public browser_controls_api::BrowserControlsService::
          BrowserControlsServiceDelegate {
 public:
  BrowserControlsDelegate() = default;
  ~BrowserControlsDelegate() override = default;

  void PermitLaunchUrl() override {}
  base::TimeTicks GetNavigationStartTicks() const override {
    return base::TimeTicks::Now();
  }
};

class MockToolbarUIDelegate
    : public toolbar_ui_api::ToolbarUIService::ToolbarUIServiceDelegate {
 public:
  MockToolbarUIDelegate() = default;
  ~MockToolbarUIDelegate() override = default;

  MOCK_METHOD(void,
              HandleContextMenu,
              (toolbar_ui_api::mojom::ContextMenuType menu_type,
               const gfx::RectF& bounds,
               ui::mojom::MenuSourceType source,
               std::optional<uint32_t> show_menu_token),
              (override));
  MOCK_METHOD(void,
              ShowOverflowMenu,
              (std::vector<toolbar_ui_api::mojom::OverflowMenuItemPtr> controls,
               const gfx::RectF& bounds,
               ui::mojom::MenuSourceType source,
               toolbar_ui_api::mojom::ToolbarUIService::ShowOverflowMenuCallback
                   callback),
              (override));
  MOCK_METHOD(void,
              ShowContentSettingsBubble,
              (::toolbar_ui_api::mojom::ContentSettingImageType type,
               bool is_pointer_interaction,
               ::toolbar_ui_api::mojom::ToolbarUIService::
                   ShowContentSettingsBubbleCallback callback),
              (override));
  MOCK_METHOD(void,
              OnContentSettingImagePointerDown,
              (::toolbar_ui_api::mojom::ContentSettingImageType type),
              (override));
  MOCK_METHOD(
      void,
      OnPageActionClick,
      (::toolbar_ui_api::mojom::PageActionId action_id,
       ::toolbar_ui_api::mojom::PageActionTrigger trigger,
       ::toolbar_ui_api::mojom::ToolbarUIService::OnPageActionClickCallback
           callback),
      (override));
  MOCK_METHOD(void,
              OnPageActionChipShowingChanged,
              (::toolbar_ui_api::mojom::PageActionId action_id,
               bool is_showing,
               ::toolbar_ui_api::mojom::ToolbarUIService::
                   OnPageActionChipShowingChangedCallback callback),
              (override));
  MOCK_METHOD(void, OnPageInitialized, (), (override));
  MOCK_METHOD(void,
              InvokePinnedToolbarAction,
              (toolbar_ui_api::mojom::PinnedToolbarAction),
              (override));
  MOCK_METHOD(void, OnLocationBarFocusWithinChanged, (bool), (override));
  MOCK_METHOD(void,
              MovePinnedToolbarAction,
              (toolbar_ui_api::mojom::PinnedToolbarAction, int32_t),
              (override));
  MOCK_METHOD(void,
              MovePinnedToolbarActionBy,
              (toolbar_ui_api::mojom::PinnedToolbarAction, int32_t),
              (override));
  MOCK_METHOD(void,
              MoveExtensionAction,
              (const std::string& extension_id, int32_t target_index),
              (override));
  MOCK_METHOD(void,
              MoveExtensionActionBy,
              (const std::string& extension_id, int32_t delta),
              (override));

  MOCK_METHOD(void,
              OnLhsChipMousePressed,
              (toolbar_ui_api::mojom::LhsChipIdentifier, bool),
              (override));
  MOCK_METHOD(void,
              OnLhsChipClicked,
              (toolbar_ui_api::mojom::LhsChipIdentifier, bool, uint32_t),
              (override));
  MOCK_METHOD(void,
              OnLhsChipPointerEntered,
              (toolbar_ui_api::mojom::LhsChipIdentifier),
              (override));
  MOCK_METHOD(void,
              OnLhsChipPointerExited,
              (toolbar_ui_api::mojom::LhsChipIdentifier),
              (override));
  MOCK_METHOD(void,
              OnLhsChipFocusChanged,
              (toolbar_ui_api::mojom::LhsChipIdentifier, bool),
              (override));
  MOCK_METHOD(void,
              OnLhsChipExpandAnimationEnded,
              (toolbar_ui_api::mojom::LhsChipIdentifier),
              (override));
  MOCK_METHOD(void,
              OnLhsChipCollapseAnimationEnded,
              (toolbar_ui_api::mojom::LhsChipIdentifier),
              (override));
  MOCK_METHOD(void,
              OnLhsChipDrag,
              (toolbar_ui_api::mojom::LhsChipIdentifier,
               ui::mojom::DragEventSource),
              (override));
  MOCK_METHOD(void, OnHomeButtonDropUrl, (), (override));
  MOCK_METHOD(void, OnHomeButtonDropFile, (const gfx::PointF&), (override));
  MOCK_METHOD(void, OnHomeButtonDropText, (const std::string&), (override));
  MOCK_METHOD(void, OnToolbarDropUrl, (), (override));
  MOCK_METHOD(void, OnToolbarDropText, (const std::string&), (override));
  MOCK_METHOD(void, OnToolbarDropFile, (const gfx::PointF&), (override));
  MOCK_METHOD(void, OnPerformanceInterventionButtonClicked, (), (override));
  MOCK_METHOD(void, OnMediaButtonClicked, (), (override));
  MOCK_METHOD(void, OnGlicButtonClicked, (), (override));
  MOCK_METHOD(void, OnGlicActorTaskIconClicked, (), (override));
  MOCK_METHOD((base::expected<std::monostate, mojo_base::mojom::ErrorPtr>),
              OnOmniboxAction,
              (toolbar_ui_api::mojom::OmniboxActionPtr action_ptr),
              (override));
  MOCK_METHOD(void, ShowAvatarMenu, ());
  MOCK_METHOD(void, SetAvatarButtonHovered, (bool));
  MOCK_METHOD(void, SetAvatarButtonFocused, (bool));
  MOCK_METHOD(void, SetAvatarButtonIPHPromoShowing, (bool));
  MOCK_METHOD(void, OnAppMenuFocusChanged, (bool), (override));
  MOCK_METHOD(void,
              ExecuteExtensionAction,
              (extensions_bar::mojom::ExtensionActionIdPtr id),
              (override));
  MOCK_METHOD(void,
              ShowExtensionContextMenu,
              (extensions_bar::mojom::ExtensionActionIdPtr id,
               ui::mojom::MenuSourceType source),
              (override));
  MOCK_METHOD(void,
              UpdateExtensionHoverCard,
              (const std::optional<std::string>& extension_id,
               toolbar_ui_api::mojom::ExtensionHoverCardUpdateType update_type),
              (override));
  MOCK_METHOD(
      (base::expected<toolbar_ui_api::mojom::AdjustOmniboxTextForCopyResultPtr,
                      mojo_base::mojom::ErrorPtr>),
      AdjustOmniboxTextForCopy,
      (const std::u16string&, int32_t),
      (override));
  MOCK_METHOD(void, FocusOut, (bool reverse), (override));
};

// Test fixture for WebUIToolbarUI. These tests test the connectivity between
// the components in the web ui toolbar component. It is not intended to deeply
// exercise each component. For example, it might test that data flows
// correctly from the browser controls service to some observer, but it will
// not validate the behaviours.
class WebUIToolbarUIBrowserTest : public InProcessBrowserTest,
                                  public WebUIToolbarUI::DependencyProvider {
 public:
  explicit WebUIToolbarUIBrowserTest(bool enable_location_bar = false) {
    std::vector<base::test::FeatureRef> enabled_features = {
        features::kInitialWebUI,
        features::kWebUIReloadButton,
        features::kWebUIInProcessResourceLoadingV2,
        features::kWebUIPinnedToolbarActions,
        features::kDebugTopChromeWebUI,
    };
    std::vector<base::test::FeatureRef> disabled_features;
    if (enable_location_bar) {
      enabled_features.push_back(features::kWebUILocationBar);
    } else {
      disabled_features.push_back(features::kWebUILocationBar);
    }
    feature_list_.InitWithFeatures(enabled_features, disabled_features);
  }
  ~WebUIToolbarUIBrowserTest() override = default;

  // Not movable or copyable.
  WebUIToolbarUIBrowserTest(const WebUIToolbarUIBrowserTest&) = delete;
  WebUIToolbarUIBrowserTest& operator=(const WebUIToolbarUIBrowserTest&) =
      delete;

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();

    ASSERT_TRUE(
        content::NavigateToURL(chrome_test_utils::GetActiveWebContents(this),
                               GURL("chrome://webui-toolbar.top-chrome/")));

    web_ui_ = std::make_unique<content::TestWebUI>();
    web_ui_->set_web_contents(chrome_test_utils::GetActiveWebContents(this));
    WebUIToolbarUIDependencyProviderUserData::CreateForWebContents(
        web_ui_->GetWebContents(), this);
    ui_ = std::make_unique<WebUIToolbarUI>(web_ui_.get());
    ui_->Init(this);
  }

  void TearDownOnMainThread() override {
    ui_.reset();
    web_ui_.reset();

    InProcessBrowserTest::TearDownOnMainThread();
  }

  // WebUIToolbarUI::DependencyProvider:
  base::WeakPtr<DependencyProvider> GetWeakPtr() override {
    return weak_factory_.GetWeakPtr();
  }
  browser_controls_api::BrowserControlsService::BrowserControlsServiceDelegate*
  GetBrowserControlsDelegate() override {
    return &browser_controls_delegate_;
  }
  toolbar_ui_api::ToolbarUIService::ToolbarUIServiceDelegate*
  GetToolbarUIServiceDelegate() override {
    return &toolbar_ui_delegate_;
  }
  std::unique_ptr<toolbar_ui_api::ToolbarStateFetcher> GetToolbarStateFetcher()
      override {
    return std::make_unique<toolbar_ui_api::ToolbarStateFetcherImpl>(
        base::BindRepeating([&] { return CreateValidToolbarState(); }));
  }
  std::unique_ptr<toolbar_ui_api::IconTableFetcher> GetIconTableFetcher()
      override {
    return std::make_unique<FakeIconTableFetcher>();
  }

  CommandUpdater* GetCommandUpdater() override {
    return reinterpret_cast<CommandUpdater*>(
        chrome::BrowserCommandController::From(
            webui::GetBrowserWindowInterface(web_ui()->GetWebContents())));
  }

  OmniboxController* GetOmniboxController() override { return nullptr; }

  content::TestWebUI* web_ui() { return web_ui_.get(); }
  WebUIToolbarUI* ui() { return ui_.get(); }
  MockToolbarUIDelegate& toolbar_ui_delegate() { return toolbar_ui_delegate_; }

 private:
  base::test::ScopedFeatureList feature_list_;
  BrowserControlsDelegate browser_controls_delegate_;
  testing::NiceMock<MockToolbarUIDelegate> toolbar_ui_delegate_;
  std::unique_ptr<content::TestWebUI> web_ui_;
  std::unique_ptr<WebUIToolbarUI> ui_;
  base::WeakPtrFactory<DependencyProvider> weak_factory_{this};
};

// Tests that calling InvokePinnedToolbarAction from Mojo calls the delegate.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest, InvokePinnedToolbarAction) {
  mojo::Remote<toolbar_ui_api::mojom::ToolbarUIService> service_remote;
  ui()->BindInterface(service_remote.BindNewPipeAndPassReceiver());

  EXPECT_CALL(toolbar_ui_delegate(),
              InvokePinnedToolbarAction(
                  toolbar_ui_api::mojom::PinnedToolbarAction::kPrint))
      .Times(1);

  service_remote->InvokePinnedToolbarAction(
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint);
  service_remote.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest, MovePinnedToolbarAction) {
  mojo::Remote<toolbar_ui_api::mojom::ToolbarUIService> service_remote;
  ui()->BindInterface(service_remote.BindNewPipeAndPassReceiver());

  EXPECT_CALL(toolbar_ui_delegate(),
              MovePinnedToolbarAction(
                  toolbar_ui_api::mojom::PinnedToolbarAction::kPrint, 0))
      .Times(1);

  service_remote->MovePinnedToolbarAction(
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint, 0);
  service_remote.FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest, MovePinnedToolbarActionBy) {
  mojo::Remote<toolbar_ui_api::mojom::ToolbarUIService> service_remote;
  ui()->BindInterface(service_remote.BindNewPipeAndPassReceiver());

  EXPECT_CALL(toolbar_ui_delegate(),
              MovePinnedToolbarActionBy(
                  toolbar_ui_api::mojom::PinnedToolbarAction::kPrint, -1))
      .Times(1);

  service_remote->MovePinnedToolbarActionBy(
      toolbar_ui_api::mojom::PinnedToolbarAction::kPrint, -1);
  service_remote.FlushForTesting();
}

// Tests that OnToolbarStateChanged calls the browser controls
// observer with the correct parameters.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest, SetReloadButtonState) {
  ToolbarUIServiceConnectionManager connection(ui());

  auto state = CreateValidToolbarState();
  state->reload_control_state->is_navigation_loading = true;
  connection.RegisterObserver();

  EXPECT_CALL(
      connection.mock_observer(),
      OnToolbarStateChanged(
          testing::_,
          testing::Pointee(testing::Field(
              &toolbar_ui_api::mojom::ToolbarState::reload_control_state,
              testing::Pointee(
                  testing::Field(&toolbar_ui_api::mojom::ReloadControlState::
                                     is_navigation_loading,
                                 true))))))
      .Times(1);
  ui()->OnToolbarStateChanged(*state);
  connection.mock_observer().FlushForTesting();
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest, SetMediaButtonState) {
  ToolbarUIServiceConnectionManager connection(ui());

  auto state = CreateValidToolbarState();
  state->media_control_state->should_be_shown = true;
  connection.RegisterObserver();

  EXPECT_CALL(
      connection.mock_observer(),
      OnToolbarStateChanged(
          testing::_,
          testing::Pointee(testing::Field(
              &toolbar_ui_api::mojom::ToolbarState::media_control_state,
              testing::Pointee(testing::Field(
                  &toolbar_ui_api::mojom::MediaControlState::should_be_shown,
                  true))))))
      .Times(1);
  ui()->OnToolbarStateChanged(*state);
  connection.mock_observer().FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest, OnMediaButtonClicked) {
  mojo::Remote<toolbar_ui_api::mojom::ToolbarUIService> service_remote;
  ui()->BindInterface(service_remote.BindNewPipeAndPassReceiver());

  EXPECT_CALL(toolbar_ui_delegate(), OnMediaButtonClicked()).Times(1);

  service_remote->OnMediaButtonClicked();
  service_remote.FlushForTesting();
}
#endif

IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest, SetGlicActorTaskIconState) {
  ToolbarUIServiceConnectionManager connection(ui());

  auto state = CreateValidToolbarState();
  state->glic_button_state->is_split = true;
  state->glic_actor_task_icon_state->should_show = true;
  state->glic_actor_task_icon_state->nudge_label = "Check task";
  state->glic_actor_task_icon_state->tooltip = "Check task";
  state->glic_actor_task_icon_state->is_pressed = true;
  connection.RegisterObserver();

  EXPECT_CALL(
      connection.mock_observer(),
      OnToolbarStateChanged(
          testing::_,
          testing::Pointee(testing::AllOf(
              testing::Field(
                  &toolbar_ui_api::mojom::ToolbarState::glic_button_state,
                  testing::Pointee(testing::Field(
                      &toolbar_ui_api::mojom::GlicButtonState::is_split,
                      true))),
              testing::Field(
                  &toolbar_ui_api::mojom::ToolbarState::
                      glic_actor_task_icon_state,
                  testing::Pointee(testing::AllOf(
                      testing::Field(&toolbar_ui_api::mojom::
                                         GlicActorTaskIconState::should_show,
                                     true),
                      testing::Field(&toolbar_ui_api::mojom::
                                         GlicActorTaskIconState::nudge_label,
                                     std::optional<std::string>("Check task")),
                      testing::Field(&toolbar_ui_api::mojom::
                                         GlicActorTaskIconState::tooltip,
                                     "Check task"),
                      testing::Field(&toolbar_ui_api::mojom::
                                         GlicActorTaskIconState::is_pressed,
                                     true))))))))
      .Times(1);
  ui()->OnToolbarStateChanged(*state);
  connection.mock_observer().FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest, OnGlicActorTaskIconClicked) {
  mojo::Remote<toolbar_ui_api::mojom::ToolbarUIService> service_remote;
  ui()->BindInterface(service_remote.BindNewPipeAndPassReceiver());

  EXPECT_CALL(toolbar_ui_delegate(), OnGlicActorTaskIconClicked()).Times(1);

  service_remote->OnGlicActorTaskIconClicked();
  service_remote.FlushForTesting();
}

// Tests that the BindInterface method for BrowserControlsService works
// correctly.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest, BindBrowserControlsService) {
  BrowserControlsServiceConnectionManager connection(ui());

  EXPECT_TRUE(connection.is_bound());
  EXPECT_TRUE(connection.is_connected());
}

// Tests that the BindInterface method for ToolbarUIService works
// correctly.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest, BindToolbarUIService) {
  ToolbarUIServiceConnectionManager connection(ui());

  EXPECT_TRUE(connection.is_bound());
  EXPECT_TRUE(connection.is_connected());
}

// Tests that connecting to the service instantiates the BrowserControlsService.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest,
                       CreateBrowserControlsService) {
  BrowserControlsServiceConnectionManager connection(ui());

  EXPECT_TRUE(connection.is_connected());
}

// Tests that connecting to the service instantiates the ToolbarUIService.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest, CreateToolbarUIService) {
  ToolbarUIServiceConnectionManager connection(ui());

  EXPECT_TRUE(connection.is_connected());
}

// Tests that a `SplitActiveTab()` request that arrives when the active tab is
// already split is rejected without splitting again. This happens on a fast
// double-click on the split tabs button, when the second click arrives before
// the renderer receives the updated split state. It used to crash in
// `TabStripModel`.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest,
                       SplitActiveTab_AlreadySplit_DoesNotSplitAgain) {
  TabStripModel* const tab_strip_model =
      webui::GetBrowserWindowInterface(web_ui()->GetWebContents())
          ->GetTabStripModel();
  ASSERT_EQ(1, tab_strip_model->count());

  mojo::Remote<browser_controls_api::mojom::BrowserControlsService>
      service_remote;
  ui()->BindInterface(service_remote.BindNewPipeAndPassReceiver());

  service_remote->SplitActiveTab(base::DoNothing());
  service_remote->SplitActiveTab(base::DoNothing());
  service_remote.FlushForTesting();

  EXPECT_EQ(2, tab_strip_model->count());
  EXPECT_TRUE(tab_strip_model->GetActiveTab()->IsSplit());
}

// Tests that out of order Init,Bind will not cause issues. This can happen
// because navigation owns the WebUI toolbar before it hands it over to views.
// A corner case could occur if the browser starts shutting down, at which
// point the WebUI controller enters a bad state while JS is starting up. When
// JS attempts to connect to WebUI toolbar services, this will cause a crash.
//
// Since this is difficult to synthesize in test, we simply test an out of
// order init. That is, we attempt to establish a connection to the controller
// before the controller has been initialized.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest, CreateService_DelayedInit) {
  auto web_ui = std::make_unique<content::TestWebUI>();
  web_ui->set_web_contents(chrome_test_utils::GetActiveWebContents(this));
  auto ui = std::make_unique<WebUIToolbarUI>(web_ui.get());

  BrowserControlsServiceConnectionManager connection(ui.get());

  // When the controller is not connected, one end of the pipe is left open.
  // Mojo has a bug where this is considered connected on the client side.
  EXPECT_TRUE(connection.is_connected());

  // Bonus check, we can actually support delayed Init. Note that our WebUI
  // does not require this. Once we initialize, the connection should be
  // complete the connection.
  ui->Init(this);

  // This only checks that the connection remains connected. A more meaningful
  // test would ensure that the service actually responds to requests.
  EXPECT_TRUE(connection.is_connected());
}

struct BoundToolbarServices {
  explicit BoundToolbarServices(WebUIToolbarUI* ui) {
    ui->BindInterface(toolbar.BindNewPipeAndPassReceiver());
    ui->BindInterface(controls.BindNewPipeAndPassReceiver());
  }

  void FlushForTesting() {
    toolbar.FlushForTesting();
    controls.FlushForTesting();
  }

  bool both_connected() const {
    return toolbar.is_connected() && controls.is_connected();
  }
  bool any_connected() const {
    return toolbar.is_connected() || controls.is_connected();
  }

  mojo::Remote<toolbar_ui_api::mojom::ToolbarUIService> toolbar;
  mojo::Remote<browser_controls_api::mojom::BrowserControlsService> controls;
};

// Verifies that real renderer exit (`RenderProcessGone -> RenderFrameDeleted`)
// detaches both Mojo services and later `BindInterface()` drops cleanly.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest,
                       DetachesMojoServicesOnRenderFrameDeleted) {
  content::RenderFrameHost* rfh =
      web_ui()->GetWebContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);
  web_ui()->set_render_frame_host(rfh);

  BoundToolbarServices services(ui());
  ASSERT_TRUE(services.both_connected());

  content::RenderProcessHostWatcher crash_observer(
      rfh->GetProcess(),
      content::RenderProcessHostWatcher::WATCH_FOR_PROCESS_EXIT);
  rfh->GetProcess()->Shutdown(/*exit_code=*/1);
  crash_observer.Wait();

  services.FlushForTesting();
  EXPECT_FALSE(services.any_connected());

  mojo::Remote<toolbar_ui_api::mojom::ToolbarUIService> late_remote;
  ui()->BindInterface(late_remote.BindNewPipeAndPassReceiver());
  late_remote.FlushForTesting();
  EXPECT_FALSE(late_remote.is_connected());
  web_ui()->set_render_frame_host(nullptr);
}

// Verifies that `kPendingDeletion` drops queued IPCs from the outgoing document
// and a real cross-RFH navigation disconnects both services.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest,
                       DetachesMojoServicesOnRenderFrameHostStateChanged) {
  content::WebContents* web_contents = web_ui()->GetWebContents();
  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  content::TestWebUI local_web_ui;
  local_web_ui.set_web_contents(web_contents);
  local_web_ui.set_render_frame_host(rfh);
  auto local_ui = std::make_unique<WebUIToolbarUI>(&local_web_ui);
  local_ui->Init(this);
  BoundToolbarServices local_services(local_ui.get());

  EXPECT_CALL(toolbar_ui_delegate(), OnPageInitialized()).Times(0);
  local_services.toolbar->OnPageInitialized();
  local_ui->RenderFrameHostStateChanged(
      rfh, content::RenderFrameHost::LifecycleState::kActive,
      content::RenderFrameHost::LifecycleState::kPendingDeletion);
  local_services.FlushForTesting();
  EXPECT_FALSE(local_services.any_connected());
  local_web_ui.set_render_frame_host(nullptr);

  web_ui()->set_render_frame_host(rfh);
  BoundToolbarServices services(ui());
  ASSERT_TRUE(services.both_connected());
  ASSERT_TRUE(content::NavigateToURL(web_contents, GURL("about:blank")));
  services.FlushForTesting();
  EXPECT_FALSE(services.any_connected());
  web_ui()->set_render_frame_host(nullptr);
}

// Verifies that `RenderFrameDeleted` on an uninitialized `WebUIToolbarUI`
// drops queued IPCs from unbound channels and ignores a later `Init()`.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest,
                       DetachesUnboundChannelsBeforeInitOnRenderFrameDeleted) {
  content::WebContents* web_contents = web_ui()->GetWebContents();
  content::RenderFrameHost* rfh = web_contents->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  content::TestWebUI delayed_web_ui;
  delayed_web_ui.set_web_contents(web_contents);
  delayed_web_ui.set_render_frame_host(rfh);
  auto delayed_ui = std::make_unique<WebUIToolbarUI>(&delayed_web_ui);
  BoundToolbarServices services(delayed_ui.get());

  EXPECT_CALL(toolbar_ui_delegate(), OnPageInitialized()).Times(0);
  services.toolbar->OnPageInitialized();
  delayed_ui->RenderFrameDeleted(rfh);
  delayed_ui->Init(this);
  EXPECT_FALSE(delayed_ui->is_initialized());

  services.FlushForTesting();
  EXPECT_FALSE(services.any_connected());
  delayed_web_ui.set_render_frame_host(nullptr);
}

// Tests that PopulateLocalResourceLoaderConfig provides the theme source.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest,
                       PopulateLocalResourceLoaderConfig) {
  // Create a mock ColorProvider.
  ui::ColorProvider color_provider;

  // Set the ColorProvider for testing via ThemeColorsSourceManager.
  auto* profile = chrome_test_utils::GetProfile(this);
  auto* theme_colors_manager =
      ThemeColorsSourceManagerFactory::GetForProfile(profile);
  ASSERT_THAT(theme_colors_manager, testing::NotNull());
  theme_colors_manager->SetColorProviderForTesting(&color_provider);

  blink::mojom::LocalResourceLoaderConfig config;
  ui()->PopulateLocalResourceLoaderConfig(
      &config, url::Origin::Create(GURL("chrome://webui-toolbar.top-chrome/")));

  // Verify that the color CSS is added.
  url::Origin theme_origin = url::Origin::Create(GURL("chrome://theme/"));
  auto source_it = config.sources.find(theme_origin);
  ASSERT_TRUE(source_it != config.sources.end());

  auto resource_it =
      source_it->second->path_to_resource_map.find("colors.css?sets=ui,chrome");
  ASSERT_TRUE(resource_it != source_it->second->path_to_resource_map.end());
  EXPECT_TRUE(resource_it->second->is_response_body());
}

// Verifies that `WebUIRenderFrameCreated()` populates all required JSON keys
// into `SetWebUIProperty("initialState", ...)`, including
// `initialWebUISurfaceSyncEnabled`.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest,
                       PopulateInitialState_ContainsAllRequiredKeys) {
  content::RenderFrameHost* rfh =
      web_ui()->GetWebContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  ui()->WebUIRenderFrameCreated(rfh);

  std::string initial_state_json =
      content::EvalJs(rfh, "chrome.getVariableValue('initialState')")
          .ExtractString();
  EXPECT_FALSE(initial_state_json.empty());

  std::optional<base::DictValue> dict = base::JSONReader::ReadDict(
      initial_state_json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  ASSERT_TRUE(dict.has_value());

  EXPECT_TRUE(dict->contains("isNavigationLoading"));
  EXPECT_TRUE(dict->contains("reloadCanShowMenu"));
  EXPECT_TRUE(dict->contains("backButtonEnabled"));
  EXPECT_TRUE(dict->contains("forwardButtonEnabled"));
  EXPECT_TRUE(dict->contains("homeButtonShouldBeShown"));
  EXPECT_TRUE(dict->contains("batterySaverButtonVisible"));
  EXPECT_TRUE(dict->contains("layoutConstantsVersion"));
  EXPECT_TRUE(dict->contains("touchUi"));
  EXPECT_TRUE(dict->contains("isFallbackPrewarming"));
  EXPECT_TRUE(dict->contains("isProfileEligibleForGlic"));
  EXPECT_TRUE(dict->contains("canShowAvatarForProfile"));

  EXPECT_TRUE(dict->contains("initialWebUISurfaceSyncEnabled"));
}

// Verifies that when `features::kWebUILocationBar` is disabled,
// `WebUIToolbarUI` does not populate Searchbox-specific `loadTimeData` keys.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUIBrowserTest,
                       LoadTimeData_LocationBarDisabled) {
  ASSERT_FALSE(features::IsWebUILocationBarEnabled());
  EXPECT_TRUE(ui()->is_initialized());

  content::RenderFrameHost* rfh =
      web_ui()->GetWebContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  EXPECT_EQ(
      false,
      content::EvalJs(
          rfh,
          "import('/strings.m.js').then(() => "
          "import('//resources/js/load_time_data.js')).then(({"
          "loadTimeData}) => loadTimeData.getBoolean('enableLocationBar'))"));
  EXPECT_EQ(
      false,
      content::EvalJs(
          rfh,
          "import('//resources/js/load_time_data.js').then(({"
          "loadTimeData}) => loadTimeData.valueExists('reportMetrics'))"));
  EXPECT_EQ(false, content::EvalJs(
                       rfh,
                       "import('//resources/js/load_time_data.js').then(({"
                       "loadTimeData}) => "
                       "loadTimeData.valueExists('isTopChromeSearchbox'))"));
  EXPECT_EQ(
      false,
      content::EvalJs(
          rfh,
          "import('//resources/js/load_time_data.js').then(({"
          "loadTimeData}) => loadTimeData.valueExists('searchBoxHint'))"));
}

class WebUIToolbarUILocationBarEnabledBrowserTest
    : public WebUIToolbarUIBrowserTest {
 public:
  WebUIToolbarUILocationBarEnabledBrowserTest()
      : WebUIToolbarUIBrowserTest(/*enable_location_bar=*/true) {}

  OmniboxController* GetOmniboxController() override {
    auto* browser_window = BrowserWindow::FromBrowser(browser());
    auto* location_bar =
        browser_window ? browser_window->GetLocationBar() : nullptr;
    return location_bar ? location_bar->GetOmniboxController() : nullptr;
  }
};

// Verifies that when `features::kWebUILocationBar` is enabled, Searchbox
// `loadTimeData` keys are populated as expected.
IN_PROC_BROWSER_TEST_F(WebUIToolbarUILocationBarEnabledBrowserTest,
                       LoadTimeData_LocationBarEnabled) {
  ASSERT_TRUE(features::IsWebUILocationBarEnabled());
  EXPECT_TRUE(ui()->is_initialized());

  content::RenderFrameHost* rfh =
      web_ui()->GetWebContents()->GetPrimaryMainFrame();
  ASSERT_TRUE(rfh);

  EXPECT_EQ(
      true,
      content::EvalJs(
          rfh,
          "import('/strings.m.js').then(() => "
          "import('//resources/js/load_time_data.js')).then(({"
          "loadTimeData}) => loadTimeData.getBoolean('enableLocationBar'))"));
  EXPECT_EQ(
      true,
      content::EvalJs(
          rfh,
          "import('//resources/js/load_time_data.js').then(({"
          "loadTimeData}) => loadTimeData.valueExists('reportMetrics'))"));
  EXPECT_EQ(
      true,
      content::EvalJs(
          rfh,
          "import('//resources/js/load_time_data.js').then(({"
          "loadTimeData}) => "
          "loadTimeData.getBoolean('isTopChromeSearchbox'))"));
  EXPECT_EQ(
      true,
      content::EvalJs(
          rfh,
          "import('//resources/js/load_time_data.js').then(({"
          "loadTimeData}) => loadTimeData.valueExists('searchBoxHint') && "
          "loadTimeData.getString('searchBoxHint').length > 0)"));
}

}  // namespace
