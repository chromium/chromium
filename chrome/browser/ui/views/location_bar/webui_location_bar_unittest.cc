// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/location_bar/webui_location_bar.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/process/kill.h"
#include "base/scoped_observation.h"
#include "base/test/bind.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/views/permissions/chip/webui_permission_chip.h"
#include "chrome/browser/ui/views/permissions/chip/webui_permission_dashboard.h"
#include "chrome/browser/ui/views/toolbar/webui_toolbar_web_view.h"
#include "chrome/browser/ui/webui/top_chrome/top_chrome_webui_profile.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/omnibox/browser/test_location_bar_model.h"
#include "components/omnibox/browser/test_omnibox_client.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/test/mock_base_window.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/gfx/paint_vector_icon.h"
#include "ui/views/bubble/bubble_anchor.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/widget/widget.h"

namespace {

DEFINE_LOCAL_ELEMENT_IDENTIFIER_VALUE(kTestPermissionChipElementId);

class TestLocationBarViewDelegate : public LocationBarView::Delegate {
 public:
  explicit TestLocationBarViewDelegate(LocationBarModel* model)
      : model_(model) {}

  content::WebContents* GetWebContents() override { return nullptr; }
  LocationBarModel* GetLocationBarModel() override { return model_; }
  const LocationBarModel* GetLocationBarModel() const override {
    return model_;
  }
  ContentSettingBubbleModelDelegate* GetContentSettingBubbleModelDelegate()
      override {
    return nullptr;
  }

 private:
  raw_ptr<LocationBarModel> model_;
};

class TestLocationBarObserver : public LocationBar::Observer {
 public:
  void OnLocationBarFocusChanged() override { focus_change_count_++; }
  int focus_change_count() const { return focus_change_count_; }

 private:
  int focus_change_count_ = 0;
};

}  // namespace

class WebUILocationBarTest : public testing::Test {
 protected:
  void SetUp() override {
    ON_CALL(mock_browser_, GetProfile())
        .WillByDefault(testing::Return(&profile_));
    ON_CALL(mock_browser_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(user_data_host_));

    location_bar_model_ = std::make_unique<TestLocationBarModel>();
    delegate_ = std::make_unique<TestLocationBarViewDelegate>(
        location_bar_model_.get());

    auto location_bar =
        std::make_unique<WebUILocationBar>(nullptr, delegate_.get());
    location_bar_ = location_bar.get();

    toolbar_view_ = std::make_unique<WebUIToolbarWebView>(
        &mock_browser_, nullptr, std::move(location_bar), /*pane=*/nullptr);

    // Assign directly instead of calling Init() to avoid initializing heavy
    // web UI popups that require fully attached widgets and profiles.
    location_bar_->toolbar_delegate_ = toolbar_view_.get();

    fetcher_ = toolbar_view_->GetToolbarStateFetcher();
  }

  toolbar_ui_api::mojom::ToolbarStatePtr GetState() {
    return fetcher_->GetToolbarState();
  }

  bool WillNextBubbleShowBeSuppressed() const {
    return location_bar_->page_info_reopen_suppressor_
        .is_suppress_next_show_for_testing();
  }

  void SimulatePageInfoBubbleClosed() {
    location_bar_->page_info_reopen_suppressor_.CloseForTesting();
  }

  WebUIPermissionDashboard* permission_dashboard() {
    return location_bar_->permission_dashboard_.get();
  }

  // Returns the token pushed to the WebUI for the given permission chip, i.e.
  // the token a click on that chip echoes back.
  uint32_t GetPushedChipStateToken(
      toolbar_ui_api::mojom::LhsChipIdentifier identifier) {
    toolbar_ui_api::mojom::ToolbarStatePtr state = GetState();
    const toolbar_ui_api::mojom::PermissionDashboardStatePtr& dashboard =
        state->location_bar_state->lhs_chips_state->permission_dashboard;
    return identifier ==
                   toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionRequest
               ? dashboard->request_chip->state_token
               : dashboard->indicator_chip->state_token;
  }

  content::BrowserTaskEnvironment browser_threads_;
  TestingProfile profile_;
  // For WebUIToolbarWebView, which creates its WebContents in it with
  // features::kTopChromeWebUISharedRenderer.
  webui::ScopedTopChromeWebUIProfileForTesting scoped_top_chrome_webui_profile_;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_;
  ui::UnownedUserDataHost user_data_host_;
  std::unique_ptr<TestLocationBarModel> location_bar_model_;
  std::unique_ptr<TestLocationBarViewDelegate> delegate_;
  std::unique_ptr<WebUIToolbarWebView> toolbar_view_;
  raw_ptr<WebUILocationBar> location_bar_ = nullptr;
  std::unique_ptr<toolbar_ui_api::ToolbarStateFetcher> fetcher_;
};

TEST_F(WebUILocationBarTest, StateManagement_SecurityChip) {
  const struct {
    std::string_view name;
    security_state::SecurityLevel security_level;
    std::u16string display_text;
    std::u16string accessibility_text;
    toolbar_ui_api::mojom::SecurityLevel expected_mojo_level;
  } kTestCases[] = {
      {"Secure", security_state::SECURE, std::u16string(),
       u"Connection is secure", toolbar_ui_api::mojom::SecurityLevel::kSecure},
      {"Dangerous", security_state::DANGEROUS, u"Dangerous",
       u"Site is dangerous", toolbar_ui_api::mojom::SecurityLevel::kDangerous},
      {"Warning", security_state::WARNING, u"Not secure", u"Site is not secure",
       toolbar_ui_api::mojom::SecurityLevel::kWarning},
      {"None", security_state::NONE, std::u16string(), u"Site info",
       toolbar_ui_api::mojom::SecurityLevel::kNone},
  };

  for (const auto& test_case : kTestCases) {
    SCOPED_TRACE(test_case.name);

    location_bar_model_->set_security_level(test_case.security_level);
    location_bar_model_->set_secure_display_text(test_case.display_text);
    location_bar_model_->set_secure_accessibility_text(
        test_case.accessibility_text);

    // Force update
    location_bar_->OnChanged();

    auto state = GetState();
    ASSERT_TRUE(state);
    ASSERT_TRUE(state->location_bar_state);
    ASSERT_TRUE(state->location_bar_state->lhs_chips_state);
    ASSERT_TRUE(state->location_bar_state->lhs_chips_state->security_chip);

    const auto& chip =
        state->location_bar_state->lhs_chips_state->security_chip;
    EXPECT_EQ(chip->security_level, test_case.expected_mojo_level);
    EXPECT_EQ(chip->text, test_case.display_text);

    // To keep screen reader announcements concise, "name" and "description"
    // are mutually exclusive for the security chip. If the visual text is
    // present, it's used as the name and the description is kept empty.
    // If there's no visual text, the descriptive accessibility string is
    // passed as the description.
    if (test_case.display_text.empty()) {
      EXPECT_EQ(chip->accessibility_state->description,
                test_case.accessibility_text);
      EXPECT_TRUE(chip->accessibility_state->label.empty());
    } else {
      EXPECT_EQ(chip->accessibility_state->label, test_case.display_text);
      EXPECT_TRUE(chip->accessibility_state->description.empty());
    }
    EXPECT_TRUE(chip->is_clickable);
  }
}

TEST_F(WebUILocationBarTest, StateManagement_PermissionChip) {
  WebUIPermissionChip chip(location_bar_, kTestPermissionChipElementId);

  chip.SetVisible(true);
  chip.SetChipIcon(features::IsRoundedIconsEnabled()
                       ? vector_icons::kVideocamIcon
                       : vector_icons::kVideocamChromeRefreshOldIcon);
  chip.SetMessage(u"Camera in use");
  chip.SetTooltipText(u"Tooltip");
  chip.SetTheme(PermissionChipTheme::kInUseActivityIndicator);
  chip.SetUserDecision(permissions::PermissionAction::GRANTED);
  chip.SetBlockedIconShowing(false);
  chip.SetPermissionPromptStyle(PermissionPromptStyle::kChip);
  chip.SetAccessibilityName(u"Camera");
  chip.AnimateExpand(base::Milliseconds(100));

  auto state = chip.GetState();
  EXPECT_TRUE(state->is_visible);
  EXPECT_EQ(state->icon_name, "webui-toolbar-shared:videocam");
  EXPECT_EQ(state->message, u"Camera in use");
  EXPECT_EQ(state->tooltip, u"Tooltip");
  EXPECT_EQ(
      state->theme,
      toolbar_ui_api::mojom::PermissionChipTheme::kInUseActivityIndicator);
  EXPECT_EQ(state->user_decision,
            toolbar_ui_api::mojom::PermissionAction::kGranted);
  EXPECT_FALSE(state->should_show_blocked_icon);
  EXPECT_EQ(state->prompt_style,
            toolbar_ui_api::mojom::PermissionPromptStyle::kChip);
  EXPECT_FALSE(state->is_fully_collapsed);
  EXPECT_EQ(state->accessibility_name, u"Camera");
}

TEST_F(WebUILocationBarTest, HasSecurityStateChanged) {
  // Start with SECURE state.
  location_bar_model_->set_security_level(security_state::SECURE);
  location_bar_->OnChanged();
  EXPECT_FALSE(location_bar_->HasSecurityStateChanged());

  // Mutate the model directly without telling the location bar.
  location_bar_model_->set_security_level(security_state::DANGEROUS);

  // The location bar should detect that its internal state is now out of sync.
  EXPECT_TRUE(location_bar_->HasSecurityStateChanged());

  // Force an update to sync them back up.
  location_bar_->OnChanged();
  EXPECT_FALSE(location_bar_->HasSecurityStateChanged());
}

TEST_F(WebUILocationBarTest, MouseClickSuppression) {
  // By default, suppression is false.
  EXPECT_FALSE(WillNextBubbleShowBeSuppressed());

  // A mouse press on the chip should NOT suppress if the bubble wasn't just
  // closed.
  location_bar_->OnLhsChipMousePressed(
      toolbar_ui_api::mojom::LhsChipIdentifier::kLocationIcon,
      /*is_middle_click=*/false);
  EXPECT_FALSE(WillNextBubbleShowBeSuppressed());

  // Simulate the bubble being closed right now.
  SimulatePageInfoBubbleClosed();

  // A mouse press immediately after closing should trigger suppression.
  location_bar_->OnLhsChipMousePressed(
      toolbar_ui_api::mojom::LhsChipIdentifier::kLocationIcon,
      /*is_middle_click=*/false);
  EXPECT_TRUE(WillNextBubbleShowBeSuppressed());

  // A non-mouse click (e.g., keyboard Enter) will bypass suppression and
  // consume the flag.
  location_bar_->OnLhsChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kLocationIcon,
      /*is_mouse_interaction=*/false,
      /*state_token=*/0);
  EXPECT_FALSE(WillNextBubbleShowBeSuppressed());

  // Re-arm suppression immediately.
  location_bar_->OnLhsChipMousePressed(
      toolbar_ui_api::mojom::LhsChipIdentifier::kLocationIcon,
      /*is_middle_click=*/false);
  EXPECT_TRUE(WillNextBubbleShowBeSuppressed());

  // A true mouse click SHOULD consume the suppression flag and return early.
  location_bar_->OnLhsChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kLocationIcon,
      /*is_mouse_interaction=*/true,
      /*state_token=*/0);
  EXPECT_FALSE(WillNextBubbleShowBeSuppressed());
}

class MockPermissionChipObserver : public PermissionChipInterface::Observer {
 public:
  MOCK_METHOD(void, OnMousePressed, (), (override));
};

TEST_F(WebUILocationBarTest, PermissionChipMouseEvents) {
  // Ensure the permission dashboard is initialized.
  ASSERT_TRUE(permission_dashboard());

  bool request_chip_clicked = false;
  bool indicator_chip_clicked = false;

  permission_dashboard()->request_chip()->SetPressedCallback(
      base::BindLambdaForTesting([&](bool) { request_chip_clicked = true; }));
  permission_dashboard()->indicator_chip()->SetPressedCallback(
      base::BindLambdaForTesting([&](bool) { indicator_chip_clicked = true; }));

  testing::StrictMock<MockPermissionChipObserver> request_observer;
  testing::StrictMock<MockPermissionChipObserver> indicator_observer;
  permission_dashboard()->request_chip()->AddObserver(&request_observer);
  permission_dashboard()->indicator_chip()->AddObserver(&indicator_observer);

  // Test Mouse Pressed events are forwarded.
  EXPECT_CALL(request_observer, OnMousePressed());
  location_bar_->OnLhsChipMousePressed(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionRequest,
      /*is_middle_click=*/false);
  testing::Mock::VerifyAndClearExpectations(&request_observer);

  EXPECT_CALL(indicator_observer, OnMousePressed());
  location_bar_->OnLhsChipMousePressed(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator,
      /*is_middle_click=*/false);
  testing::Mock::VerifyAndClearExpectations(&indicator_observer);

  // Test Click events are forwarded.
  location_bar_->OnLhsChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionRequest,
      /*is_mouse_interaction=*/true,
      permission_dashboard()->request_chip()->state_token());
  EXPECT_TRUE(request_chip_clicked);
  EXPECT_FALSE(indicator_chip_clicked);

  request_chip_clicked = false;

  location_bar_->OnLhsChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator,
      /*is_mouse_interaction=*/false,
      permission_dashboard()->indicator_chip()->state_token());
  EXPECT_TRUE(indicator_chip_clicked);
  EXPECT_FALSE(request_chip_clicked);

  indicator_chip_clicked = false;

  // Stale click events with mismatched state tokens should be dropped.
  location_bar_->OnLhsChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionRequest,
      /*is_mouse_interaction=*/true,
      permission_dashboard()->request_chip()->state_token() - 1);
  EXPECT_FALSE(request_chip_clicked);

  location_bar_->OnLhsChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionRequest,
      /*is_mouse_interaction=*/true,
      permission_dashboard()->request_chip()->state_token() + 1);
  EXPECT_FALSE(request_chip_clicked);

  location_bar_->OnLhsChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator,
      /*is_mouse_interaction=*/false,
      permission_dashboard()->indicator_chip()->state_token() - 1);
  EXPECT_FALSE(indicator_chip_clicked);

  location_bar_->OnLhsChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator,
      /*is_mouse_interaction=*/false,
      permission_dashboard()->indicator_chip()->state_token() + 1);
  EXPECT_FALSE(indicator_chip_clicked);

  permission_dashboard()->request_chip()->RemoveObserver(&request_observer);
  permission_dashboard()->indicator_chip()->RemoveObserver(&indicator_observer);
}

TEST_F(WebUILocationBarTest, TeardownWithActivePermissionChip) {
  ASSERT_TRUE(permission_dashboard());
  // Leave a permission chip visible to verify that WebUILocationBar teardown
  // correctly handles chip hiding without accessing an already destroyed
  // `weak_ptr_factory_`.
  permission_dashboard()->request_chip()->SetVisible(true);
}

TEST_F(WebUILocationBarTest, StaleClickDroppedAfterChipRecreated) {
  ASSERT_TRUE(permission_dashboard());

  bool request_chip_clicked = false;
  permission_dashboard()->request_chip()->SetPressedCallback(
      base::BindLambdaForTesting([&](bool) { request_chip_clicked = true; }));

  // Tab A displays an active permission chip with token A.
  permission_dashboard()->request_chip()->SetVisible(true);
  uint32_t tab_a_token = permission_dashboard()->request_chip()->state_token();

  // User switches to Tab B: Tab A's chip is hidden; Tab B's chip is shown.
  permission_dashboard()->request_chip()->SetVisible(false);
  permission_dashboard()->request_chip()->SetVisible(true);

  // Delayed click IPC from Tab A arrives with Tab A's token.
  location_bar_->OnLhsChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionRequest,
      /*is_mouse_interaction=*/true, tab_a_token);

  // Stale click from Tab A should be dropped and not execute on Tab B.
  EXPECT_FALSE(request_chip_clicked);

  // Positive control: clicking with the current active token succeeds.
  location_bar_->OnLhsChipClicked(
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionRequest,
      /*is_mouse_interaction=*/true,
      permission_dashboard()->request_chip()->state_token());
  EXPECT_TRUE(request_chip_clicked);
}

TEST_F(WebUILocationBarTest,
       StaleClickDroppedAfterTabSwitchWithPersistentIndicator) {
  ASSERT_TRUE(permission_dashboard());
  constexpr auto kIndicator =
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator;

  bool indicator_chip_clicked = false;
  permission_dashboard()->indicator_chip()->SetPressedCallback(
      base::BindLambdaForTesting(
          [&indicator_chip_clicked](bool) { indicator_chip_clicked = true; }));

  // Tab A displays an active indicator chip.
  permission_dashboard()->indicator_chip()->SetVisible(true);
  const uint32_t tab_a_token = GetPushedChipStateToken(kIndicator);

  // Tab switch occurs where the indicator remains active on Tab B.
  // `WebUILocationBar::Update()` invalidates the chip tokens via
  // `WebUIPermissionDashboard::InvalidateStateTokens()`, then pushes them with
  // `OnChanged()`.
  permission_dashboard()->InvalidateStateTokens();
  location_bar_->OnChanged();

  // The indicator chip remains visible on Tab B, and the WebUI was sent an
  // updated token.
  EXPECT_TRUE(permission_dashboard()->indicator_chip()->GetVisible());
  EXPECT_NE(tab_a_token, GetPushedChipStateToken(kIndicator));

  // Stale click IPC from Tab A with old token should be dropped.
  location_bar_->OnLhsChipClicked(kIndicator, /*is_mouse_interaction=*/false,
                                  tab_a_token);
  EXPECT_FALSE(indicator_chip_clicked);

  // Positive control: clicking with the token the WebUI now has succeeds.
  location_bar_->OnLhsChipClicked(kIndicator, /*is_mouse_interaction=*/false,
                                  GetPushedChipStateToken(kIndicator));
  EXPECT_TRUE(indicator_chip_clicked);
}

// `LocationBar::ResetTabState()` is called when a background tab's URL changes.
// It must not invalidate the active tab's chip tokens, or clicks already in
// flight for the active tab would be dropped.
TEST_F(WebUILocationBarTest, BackgroundTabResetKeepsChipClicksWorking) {
  ASSERT_TRUE(permission_dashboard());
  constexpr auto kRequest =
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionRequest;
  constexpr auto kIndicator =
      toolbar_ui_api::mojom::LhsChipIdentifier::kPermissionIndicator;

  bool request_chip_clicked = false;
  bool indicator_chip_clicked = false;
  permission_dashboard()->request_chip()->SetPressedCallback(
      base::BindLambdaForTesting(
          [&request_chip_clicked](bool) { request_chip_clicked = true; }));
  permission_dashboard()->indicator_chip()->SetPressedCallback(
      base::BindLambdaForTesting(
          [&indicator_chip_clicked](bool) { indicator_chip_clicked = true; }));

  // The active tab shows both chips. These are the tokens the WebUI rendered.
  permission_dashboard()->request_chip()->SetVisible(true);
  permission_dashboard()->indicator_chip()->SetVisible(true);
  const uint32_t request_token = GetPushedChipStateToken(kRequest);
  const uint32_t indicator_token = GetPushedChipStateToken(kIndicator);

  // A background tab's URL changes.
  location_bar_->ResetTabState(nullptr);

  EXPECT_EQ(request_token,
            permission_dashboard()->request_chip()->state_token());
  EXPECT_EQ(indicator_token,
            permission_dashboard()->indicator_chip()->state_token());

  // Clicks on the active tab's chips, echoing the rendered tokens, still run.
  location_bar_->OnLhsChipClicked(kRequest, /*is_mouse_interaction=*/true,
                                  request_token);
  EXPECT_TRUE(request_chip_clicked);

  location_bar_->OnLhsChipClicked(kIndicator, /*is_mouse_interaction=*/true,
                                  indicator_token);
  EXPECT_TRUE(indicator_chip_clicked);
}

TEST_F(WebUILocationBarTest, SetFocusWithinDeduplication) {
  TestLocationBarObserver observer;
  base::ScopedObservation<LocationBar, LocationBar::Observer> observation(
      &observer);
  observation.Observe(location_bar_);

  EXPECT_FALSE(location_bar_->IsFocusWithin());
  EXPECT_EQ(0, observer.focus_change_count());

  // First call to SetFocusWithin(true) notifies observer and sets
  // focus_within_.
  location_bar_->SetFocusWithinForTesting(/*focused=*/true);
  EXPECT_TRUE(location_bar_->IsFocusWithin());
  EXPECT_EQ(1, observer.focus_change_count());

  // Duplicate call to SetFocusWithin(true) short-circuits and does not
  // re-notify.
  location_bar_->SetFocusWithinForTesting(/*focused=*/true);
  EXPECT_TRUE(location_bar_->IsFocusWithin());
  EXPECT_EQ(1, observer.focus_change_count());

  // Call to SetFocusWithin(false) notifies observer and resets focus_within_.
  location_bar_->SetFocusWithinForTesting(/*focused=*/false);
  EXPECT_FALSE(location_bar_->IsFocusWithin());
  EXPECT_EQ(2, observer.focus_change_count());

  // Duplicate call to SetFocusWithin(false) short-circuits.
  location_bar_->SetFocusWithinForTesting(/*focused=*/false);
  EXPECT_FALSE(location_bar_->IsFocusWithin());
  EXPECT_EQ(2, observer.focus_change_count());
}

TEST_F(WebUILocationBarTest,
       OnLocationBarFocusWithinChangedDeferredUntilWebViewFocused) {
  // `toolbar_view_`'s web_view_ does not have focus.
  EXPECT_FALSE(location_bar_->IsFocusWithin());

  // Reporting DOM focus while web_view_ is not focused remembers it but keeps
  // effective focus false until Views focus lands.
  toolbar_view_->OnLocationBarFocusWithinChanged(
      toolbar_ui_api::mojom::LocationBarFocusWithin::kOther);
  EXPECT_FALSE(location_bar_->IsFocusWithin());

  // Blur IPC should still be processed.
  location_bar_->SetFocusWithinForTesting(/*focused=*/true);
  EXPECT_TRUE(location_bar_->IsFocusWithin());
  toolbar_view_->OnLocationBarFocusWithinChanged(
      toolbar_ui_api::mojom::LocationBarFocusWithin::kNone);
  EXPECT_FALSE(location_bar_->IsFocusWithin());
}

class WebUILocationBarViewsFocusTest : public ChromeViewsTestBase {
 protected:
  void SetUp() override {
    ChromeViewsTestBase::SetUp();
    profile_ = std::make_unique<TestingProfile>();
    ON_CALL(mock_browser_, GetProfile())
        .WillByDefault(testing::Return(profile_.get()));
    ON_CALL(mock_browser_, GetUnownedUserDataHost())
        .WillByDefault(testing::ReturnRef(user_data_host_));

    location_bar_model_ = std::make_unique<TestLocationBarModel>();
    delegate_ = std::make_unique<TestLocationBarViewDelegate>(
        location_bar_model_.get());

    auto location_bar = std::make_unique<WebUILocationBar>(/*browser=*/nullptr,
                                                           delegate_.get());
    location_bar_ = location_bar.get();

    auto toolbar_view = std::make_unique<WebUIToolbarWebView>(
        &mock_browser_, /*controller=*/nullptr, std::move(location_bar),
        /*pane=*/nullptr);
    toolbar_view_ = toolbar_view.get();
    location_bar_->toolbar_delegate_ = toolbar_view_;

    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    widget_->SetContentsView(std::move(toolbar_view));
    widget_->Show();
    widget_->Activate();
  }

  void TearDown() override {
    location_bar_ = nullptr;
    toolbar_view_ = nullptr;
    widget_.reset();
    delegate_.reset();
    location_bar_model_.reset();
    profile_.reset();
    ChromeViewsTestBase::TearDown();
  }

  void FocusToolbarWebView() {
    toolbar_view_->GetWebViewForTesting()->RequestFocus();
  }

  void ClearViewsFocus() { widget_->GetFocusManager()->ClearFocus(); }

  void SetBrowser(BrowserWindowInterface* browser) {
    location_bar_->browser_ = browser;
  }

  void SetOmniboxController(std::unique_ptr<OmniboxController> controller) {
    location_bar_->omnibox_controller_ = std::move(controller);
  }

  content::RenderViewHostTestEnabler rvh_test_enabler_;
  std::unique_ptr<TestingProfile> profile_;
  webui::ScopedTopChromeWebUIProfileForTesting scoped_top_chrome_webui_profile_;
  testing::NiceMock<ui::MockBaseWindow> mock_window_;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser_;
  ui::UnownedUserDataHost user_data_host_;
  std::unique_ptr<TestLocationBarModel> location_bar_model_;
  std::unique_ptr<TestLocationBarViewDelegate> delegate_;
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<WebUIToolbarWebView> toolbar_view_ = nullptr;
  raw_ptr<WebUILocationBar> location_bar_ = nullptr;
};

TEST_F(WebUILocationBarViewsFocusTest,
       DomFocusRestoresSynchronouslyWhenViewsFocusReturns) {
  TestLocationBarObserver observer;
  base::ScopedObservation<LocationBar, LocationBar::Observer> observation(
      &observer);
  observation.Observe(location_bar_);

  // Reporting DOM focus while the toolbar WebView lacks Views focus keeps
  // effective focus false, but remembers DOM focus for when Views focus lands.
  toolbar_view_->OnLocationBarFocusWithinChanged(
      toolbar_ui_api::mojom::LocationBarFocusWithin::kOther);
  EXPECT_FALSE(location_bar_->IsFocusWithin());
  EXPECT_EQ(0, observer.focus_change_count());

  FocusToolbarWebView();
  EXPECT_TRUE(location_bar_->IsFocusWithin());
  EXPECT_EQ(1, observer.focus_change_count());

  // Losing Views focus clears effective focus synchronously without clearing
  // remembered DOM focus.
  ClearViewsFocus();
  EXPECT_FALSE(location_bar_->IsFocusWithin());
  EXPECT_EQ(2, observer.focus_change_count());

  // Regaining Views focus restores effective focus synchronously without
  // requiring another Mojo notification.
  FocusToolbarWebView();
  EXPECT_TRUE(location_bar_->IsFocusWithin());
  EXPECT_EQ(3, observer.focus_change_count());
}

TEST_F(WebUILocationBarViewsFocusTest, DomFocusClearedWhileWebViewUnfocused) {
  FocusToolbarWebView();
  toolbar_view_->OnLocationBarFocusWithinChanged(
      toolbar_ui_api::mojom::LocationBarFocusWithin::kOther);
  EXPECT_TRUE(location_bar_->IsFocusWithin());

  ClearViewsFocus();
  EXPECT_FALSE(location_bar_->IsFocusWithin());

  toolbar_view_->OnLocationBarFocusWithinChanged(
      toolbar_ui_api::mojom::LocationBarFocusWithin::kNone);
  FocusToolbarWebView();
  EXPECT_FALSE(location_bar_->IsFocusWithin());
}

TEST_F(WebUILocationBarViewsFocusTest,
       NonLocationBarPendingTargetDoesNotRestoreFocusWithin) {
  TestLocationBarObserver observer;
  base::ScopedObservation<LocationBar, LocationBar::Observer> observation(
      &observer);
  observation.Observe(location_bar_);

  toolbar_view_->OnLocationBarFocusWithinChanged(
      toolbar_ui_api::mojom::LocationBarFocusWithin::kOther);
  EXPECT_FALSE(location_bar_->IsFocusWithin());

  auto* control_delegate =
      static_cast<WebUIToolbarControlDelegate*>(toolbar_view_.get());
  control_delegate->OnFocusRequested(
      toolbar_ui_api::mojom::FocusRequestTarget::kAppMenu);
  EXPECT_FALSE(location_bar_->IsFocusWithin());
  EXPECT_EQ(0, observer.focus_change_count());

  ClearViewsFocus();
  control_delegate->OnFocusRequested(
      toolbar_ui_api::mojom::FocusRequestTarget::kLocationBar);
  EXPECT_TRUE(location_bar_->IsFocusWithin());
  EXPECT_EQ(1, observer.focus_change_count());
}

TEST_F(WebUILocationBarViewsFocusTest,
       FocusFirstFocusableDoesNotRestoreFocusWithin) {
  TestLocationBarObserver observer;
  base::ScopedObservation<LocationBar, LocationBar::Observer> observation(
      &observer);
  observation.Observe(location_bar_);

  toolbar_view_->OnLocationBarFocusWithinChanged(
      toolbar_ui_api::mojom::LocationBarFocusWithin::kOther);
  EXPECT_FALSE(location_bar_->IsFocusWithin());

  toolbar_view_->FocusFirstFocusable();
  EXPECT_TRUE(toolbar_view_->GetWebViewForTesting()->HasFocus());
  EXPECT_FALSE(location_bar_->IsFocusWithin());
  EXPECT_EQ(0, observer.focus_change_count());
}

TEST_F(WebUILocationBarViewsFocusTest,
       NativeClickAndTabTraversalDoNotEagerlyRestoreFocusWithin) {
  toolbar_view_->OnLocationBarFocusWithinChanged(
      toolbar_ui_api::mojom::LocationBarFocusWithin::kOther);
  EXPECT_FALSE(location_bar_->IsFocusWithin());

  auto* focus_manager = widget_->GetFocusManager();
  auto* web_view = toolbar_view_->GetWebViewForTesting();

  focus_manager->SetFocusedViewWithReason(
      web_view, views::FocusManager::FocusChangeReason::kFocusNativeView);
  EXPECT_FALSE(location_bar_->IsFocusWithin());

  ClearViewsFocus();
  focus_manager->SetFocusedViewWithReason(
      web_view, views::FocusManager::FocusChangeReason::kFocusTraversal);
  EXPECT_FALSE(location_bar_->IsFocusWithin());

  ClearViewsFocus();
  focus_manager->SetFocusedViewWithReason(
      web_view, views::FocusManager::FocusChangeReason::kFocusRestore);
  EXPECT_TRUE(location_bar_->IsFocusWithin());
}

TEST_F(WebUILocationBarViewsFocusTest,
       OnInternalWebViewFocusedPreservesSynchronousFocusWithin) {
  TestLocationBarObserver observer;
  base::ScopedObservation<LocationBar, LocationBar::Observer> observation(
      &observer);
  observation.Observe(location_bar_);

  FocusToolbarWebView();
  location_bar_->SetFocusWithinForTesting(/*focused=*/true);
  EXPECT_TRUE(location_bar_->IsFocusWithin());
  EXPECT_EQ(1, observer.focus_change_count());

  // Re-entering OnInternalWebViewFocused() (e.g. via WebView::SetUpNewMainFrame
  // before async DOM focus arrives) must not downgrade synchronous
  // focus_within_.
  toolbar_view_->OnInternalWebViewFocused();
  EXPECT_TRUE(location_bar_->IsFocusWithin());
  EXPECT_EQ(1, observer.focus_change_count());
}

TEST_F(WebUILocationBarViewsFocusTest,
       RendererProcessGoneClearsDomFocusWithin) {
  FocusToolbarWebView();
  toolbar_view_->OnLocationBarFocusWithinChanged(
      toolbar_ui_api::mojom::LocationBarFocusWithin::kOther);
  EXPECT_TRUE(location_bar_->IsFocusWithin());

  ClearViewsFocus();
  EXPECT_FALSE(location_bar_->IsFocusWithin());

  static_cast<content::WebContentsObserver*>(toolbar_view_.get())
      ->PrimaryMainFrameRenderProcessGone(
          base::TERMINATION_STATUS_NORMAL_TERMINATION);
  FocusToolbarWebView();
  EXPECT_FALSE(location_bar_->IsFocusWithin());
}

TEST_F(WebUILocationBarViewsFocusTest,
       CanShowPermissionPromptBubbleRequiresBrowser) {
  EXPECT_FALSE(location_bar_->CanShowPermissionPromptBubble());

  SetBrowser(&mock_browser_);
  EXPECT_TRUE(location_bar_->CanShowPermissionPromptBubble());

  SetBrowser(nullptr);
}

TEST_F(WebUILocationBarViewsFocusTest,
       FallbackBubbleAnchorReturnsWindowContentsView) {
  EXPECT_TRUE(location_bar_->GetFallbackBubbleAnchor().IsNull());

  SetBrowser(&mock_browser_);
  ON_CALL(mock_browser_, GetWindow()).WillByDefault(testing::Return(nullptr));
  EXPECT_TRUE(location_bar_->GetFallbackBubbleAnchor().IsNull());

  ON_CALL(mock_window_, GetNativeWindow())
      .WillByDefault(testing::Return(widget_->GetNativeWindow()));
  ON_CALL(mock_browser_, GetWindow())
      .WillByDefault(testing::Return(&mock_window_));
  EXPECT_EQ(location_bar_->GetFallbackBubbleAnchor().GetIfView(),
            widget_->GetContentsView());

  SetBrowser(nullptr);
}

TEST_F(WebUILocationBarViewsFocusTest,
       IsUserInputInProgressTracksOmniboxEditModel) {
  EXPECT_FALSE(location_bar_->IsUserInputInProgress());

  SetOmniboxController(std::make_unique<OmniboxController>(
      std::make_unique<TestOmniboxClient>()));
  EXPECT_FALSE(location_bar_->IsUserInputInProgress());

  location_bar_->GetOmniboxController()->edit_model()->SetInputInProgress(true);
  EXPECT_TRUE(location_bar_->IsUserInputInProgress());

  location_bar_->GetOmniboxController()->edit_model()->SetInputInProgress(
      false);
  EXPECT_FALSE(location_bar_->IsUserInputInProgress());

  SetOmniboxController(nullptr);
}
