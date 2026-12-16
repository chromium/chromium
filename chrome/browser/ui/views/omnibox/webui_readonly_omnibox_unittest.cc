// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/webui_readonly_omnibox.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/interaction/browser_elements.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"
#include "chrome/browser/ui/views/omnibox/test_location_bar.h"
#include "chrome/browser/ui/views/toolbar/mock_webui_toolbar_control_delegate.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/omnibox/browser/mock_aim_eligibility_service.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/browser/test_omnibox_client.h"
#include "components/sync_preferences/testing_pref_service_syncable.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/test_web_contents_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/interaction/element_test_util.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace {

using testing::ElementsAre;
using testing::IsEmpty;

MATCHER_P2(IsSpan, expect_text, expect_color, "") {
  EXPECT_EQ(arg->text, base::UTF8ToUTF16(expect_text));
  EXPECT_EQ(arg->color, expect_color);
  EXPECT_FALSE(arg->strikethrough);
  return true;
}

MATCHER_P2(IsStrikethrough, expect_text, expect_color, "") {
  EXPECT_EQ(arg->text, base::UTF8ToUTF16(expect_text));
  EXPECT_EQ(arg->color, expect_color);
  EXPECT_TRUE(arg->strikethrough);
  return true;
}

using toolbar_ui_api::mojom::OmniboxTextColor;

class TestUpdatePropagator : public WebUIReadOnlyOmnibox::UpdatePropagator {
 public:
  ~TestUpdatePropagator() override = default;

  void set_toolbar_delegate(WebUIToolbarControlDelegate* toolbar_delegate) {
    toolbar_delegate_ = toolbar_delegate;
  }

  void PropagateOmniboxUpdate(
      toolbar_ui_api::mojom::OmniboxViewStatePtr update) override {
    state_ = std::move(update);
  }

  void PropagateApplyFocusRingToAimButton(bool force_focus) override {}

  // Mirrors WebUILocationBar::PropagateFocusRequest() without the full popup:
  // the request is forwarded to the toolbar delegate, which synchronously
  // focuses the toolbar's WebView.
  void PropagateFocusRequest(
      toolbar_ui_api::mojom::FocusRequestTarget target) override {
    last_focus_request_target_ = target;
    if (toolbar_delegate_) {
      toolbar_delegate_->OnFocusRequested(target);
    }
  }

  void OpenOmniboxIfFullPopup(bool query_zps) override {}

  void OnOmniboxFocusChanged(bool focused) override {
    focus_changed_values_.push_back(focused);
  }

  std::vector<bool> TakeFocusChangedValues() {
    return std::exchange(focus_changed_values_, {});
  }

  toolbar_ui_api::mojom::OmniboxViewStatePtr TakeState() {
    return std::move(state_);
  }

  std::optional<toolbar_ui_api::mojom::FocusRequestTarget>
  TakeLastFocusRequestTarget() {
    return std::exchange(last_focus_request_target_, std::nullopt);
  }

 private:
  raw_ptr<WebUIToolbarControlDelegate> toolbar_delegate_ = nullptr;
  toolbar_ui_api::mojom::OmniboxViewStatePtr state_;
  std::optional<toolbar_ui_api::mojom::FocusRequestTarget>
      last_focus_request_target_;
  std::vector<bool> focus_changed_values_;
};

class WebUIReadOnlyOmniboxTest : public ChromeViewsTestBase {
 protected:
  TestLocationBarModel* location_bar_model() {
    return omnibox_client_->location_bar_model();
  }

  // Gives the (stand-in) toolbar WebView views focus, as it would have while
  // the user interacts with the WebUI. Text input from the WebUI is only
  // honored in that state.
  void FocusWebView() { widget_->GetContentsView()->RequestFocus(); }

  void FocusOmnibox(uint32_t browser_version = 0) {
    FocusWebView();
    EXPECT_TRUE(
        omnibox_view_
            ->OnOmniboxAction(
                toolbar_ui_api::mojom::OmniboxAction::NewFocusChange(
                    toolbar_ui_api::mojom::OmniboxActionFocusChange::New(
                        /*has_focus=*/true,
                        /*request_clear_keyword=*/false,
                        /*activate_default_search=*/false,
                        /*start_zero_suggest=*/false,
                        /*browser_version=*/browser_version,
                        /*selection=*/gfx::Range(0))))
            .has_value());
  }

  void BlurOmnibox(uint32_t browser_version = 0) {
    widget_->GetFocusManager()->ClearFocus();
    EXPECT_TRUE(
        omnibox_view_
            ->OnOmniboxAction(
                toolbar_ui_api::mojom::OmniboxAction::NewFocusChange(
                    toolbar_ui_api::mojom::OmniboxActionFocusChange::New(
                        /*has_focus=*/false,
                        /*request_clear_keyword=*/false,
                        /*activate_default_search=*/false,
                        /*start_zero_suggest=*/false,
                        /*browser_version=*/browser_version,
                        /*selection=*/gfx::Range(0))))
            .has_value());
  }

  void ResetOmnibox(LocationBar* location_bar) {
    omnibox_view_.reset();
    omnibox_client_ = nullptr;
    auto omnibox_client = std::make_unique<TestOmniboxClient>();
    omnibox_client_ = omnibox_client.get();
    omnibox_controller_ =
        std::make_unique<OmniboxController>(std::move(omnibox_client));

    EXPECT_CALL(*omnibox_client_, GetPrefs())
        .WillRepeatedly(testing::Return(profile_->GetPrefs()));

    omnibox::RegisterProfilePrefs(
        static_cast<sync_preferences::TestingPrefServiceSyncable*>(
            omnibox_controller_->autocomplete_controller()
                ->autocomplete_provider_client()
                ->GetPrefs())
            ->registry());

    // Computing the omnibox's placeholder checks whether AIM is eligible.
    EXPECT_CALL(*static_cast<MockAimEligibilityService*>(
                    omnibox_controller_->autocomplete_controller()
                        ->autocomplete_provider_client()
                        ->GetAimEligibilityService()),
                IsAimEligible())
        .WillRepeatedly(testing::Return(false));

    omnibox_view_ = std::make_unique<WebUIReadOnlyOmnibox>(
        location_bar, &mock_toolbar_delegate_, omnibox_controller_.get(),
        update_propagator_);
  }

  // ChromeViewsTestBase:
  void SetUp() override;
  void TearDown() override;

  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<OmniboxController> omnibox_controller_;
  raw_ptr<TestOmniboxClient> omnibox_client_;
  TestUpdatePropagator update_propagator_;
  std::unique_ptr<views::Widget> widget_;
  testing::NiceMock<MockWebUIToolbarControlDelegate> mock_toolbar_delegate_;
  std::unique_ptr<WebUIReadOnlyOmnibox> omnibox_view_;

  content::TestWebContentsFactory web_contents_factory_;
  raw_ptr<content::WebContents> wc1_;
  raw_ptr<content::WebContents> wc2_;
};

void WebUIReadOnlyOmniboxTest::SetUp() {
  ChromeViewsTestBase::SetUp();

  profile_ = TestingProfile::Builder().Build();

  widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto contents_view = std::make_unique<views::View>();
  contents_view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
  widget_->SetContentsView(std::move(contents_view));
  widget_->Show();
  widget_->Activate();

  ON_CALL(mock_toolbar_delegate_, GetView())
      .WillByDefault(testing::Return(widget_->GetContentsView()));
  ON_CALL(mock_toolbar_delegate_, GetInternalWebView())
      .WillByDefault(testing::Return(widget_->GetContentsView()));
  // Mirrors WebUIToolbarWebView::OnFocusRequested(), which focuses the
  // toolbar's WebView in addition to forwarding the request to the WebUI.
  ON_CALL(mock_toolbar_delegate_, OnFocusRequested(testing::_))
      .WillByDefault([this](toolbar_ui_api::mojom::FocusRequestTarget) {
        widget_->GetContentsView()->RequestFocus();
      });
  update_propagator_.set_toolbar_delegate(&mock_toolbar_delegate_);

  ResetOmnibox(/*location_bar=*/nullptr);

  wc1_ = web_contents_factory_.CreateWebContents(profile_.get());
  wc2_ = web_contents_factory_.CreateWebContents(profile_.get());
}

void WebUIReadOnlyOmniboxTest::TearDown() {
  web_contents_factory_.DestroyWebContents(wc1_.ExtractAsDangling());
  web_contents_factory_.DestroyWebContents(wc2_.ExtractAsDangling());
  widget_.reset();
  ChromeViewsTestBase::TearDown();
}

TEST_F(WebUIReadOnlyOmniboxTest, StateManagement) {
  std::u16string partial = u"https://uk.wikipe";
  omnibox_view_->SetUserText(partial);
  omnibox_view_->SetCaretPos(partial.size());
  EXPECT_FALSE(omnibox_view_->IsSelectAll());
  EXPECT_EQ(partial, omnibox_view_->GetText());
  omnibox_view_->SaveStateToTab(wc1_);

  auto mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  ASSERT_EQ(2u, mojo_state->text_pieces.size());
  EXPECT_TRUE(mojo_state->text_is_url);
  EXPECT_THAT(
      mojo_state->text_pieces,
      ElementsAre(IsSpan("https://", OmniboxTextColor::kOmniboxTextDimmed),
                  IsSpan("uk.wikipe", OmniboxTextColor::kOmniboxText)));
  EXPECT_EQ(gfx::Range(partial.size()), mojo_state->selection);

  std::u16string complete = u"https://chromium.org";
  omnibox_view_->SetUserText(complete);
  omnibox_view_->SelectAll(/*reversed=*/false);
  EXPECT_TRUE(omnibox_view_->IsSelectAll());
  EXPECT_EQ(complete, omnibox_view_->GetText());
  omnibox_view_->SaveStateToTab(wc2_);

  mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(
      mojo_state->text_pieces,
      ElementsAre(IsSpan("https://", OmniboxTextColor::kOmniboxTextDimmed),
                  IsSpan("chromium.org", OmniboxTextColor::kOmniboxText)));
  ASSERT_EQ(2u, mojo_state->text_pieces.size());
  EXPECT_EQ(gfx::Range(0, complete.size()), mojo_state->selection);
  EXPECT_TRUE(mojo_state->text_is_url);

  // Emulate switching back to wc1.
  omnibox_view_->OnTabChanged(wc1_);
  EXPECT_FALSE(omnibox_view_->IsSelectAll());
  EXPECT_EQ(partial, omnibox_view_->GetText());
  EXPECT_EQ(omnibox_view_->GetSelectionBounds(), gfx::Range(partial.size()));

  mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(
      mojo_state->text_pieces,
      ElementsAre(IsSpan("https://", OmniboxTextColor::kOmniboxTextDimmed),
                  IsSpan("uk.wikipe", OmniboxTextColor::kOmniboxText)));
  EXPECT_EQ(gfx::Range(partial.size()), mojo_state->selection);
  EXPECT_TRUE(mojo_state->text_is_url);

  // Switch back to wc2.
  omnibox_view_->OnTabChanged(wc2_);
  EXPECT_TRUE(omnibox_view_->IsSelectAll());
  EXPECT_EQ(complete, omnibox_view_->GetText());
  EXPECT_EQ(omnibox_view_->GetSelectionBounds(),
            gfx::Range(0, complete.size()));

  mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(
      mojo_state->text_pieces,
      ElementsAre(IsSpan("https://", OmniboxTextColor::kOmniboxTextDimmed),
                  IsSpan("chromium.org", OmniboxTextColor::kOmniboxText)));
  EXPECT_EQ(gfx::Range(0, complete.size()), mojo_state->selection);
  EXPECT_TRUE(mojo_state->text_is_url);

  // If no saved state, pulls from the location bar model.
  std::u16string navigated_to = u"https://developer.mozilla.org/";
  location_bar_model()->set_url_for_display(navigated_to);
  omnibox_view_->ResetTabState(wc2_);
  omnibox_view_->OnTabChanged(wc2_);
  EXPECT_EQ(navigated_to, omnibox_view_->GetText());
  EXPECT_EQ(gfx::Range(), omnibox_view_->GetSelectionBounds());

  mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(
      mojo_state->text_pieces,
      ElementsAre(
          IsSpan("https://", OmniboxTextColor::kOmniboxTextDimmed),
          IsSpan("developer.mozilla.org", OmniboxTextColor::kOmniboxText),
          IsSpan("/", OmniboxTextColor::kOmniboxTextDimmed)));
  EXPECT_EQ(gfx::Range(0, 0), mojo_state->selection);
  EXPECT_TRUE(mojo_state->text_is_url);

  // Update() can pull further changes.
  std::u16string navigated_to2 = u"https://developer.mozilla.org/en-US";
  location_bar_model()->set_url_for_display(navigated_to2);
  omnibox_view_->Update();
  EXPECT_EQ(navigated_to2, omnibox_view_->GetText());

  mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(
      mojo_state->text_pieces,
      ElementsAre(
          IsSpan("https://", OmniboxTextColor::kOmniboxTextDimmed),
          IsSpan("developer.mozilla.org", OmniboxTextColor::kOmniboxText),
          IsSpan("/en-US", OmniboxTextColor::kOmniboxTextDimmed)));
  EXPECT_EQ(gfx::Range(0, 0), mojo_state->selection);
  EXPECT_TRUE(mojo_state->text_is_url);

  // Can also specify user-entered stuff (which is not a URL).
  omnibox_view_->SetUserText(u"Searching for stuff");
  mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(mojo_state->text_pieces,
              ElementsAre(IsSpan("Searching for stuff",
                                 OmniboxTextColor::kOmniboxText)));
  EXPECT_EQ(gfx::Range(19, 19), mojo_state->selection);
  EXPECT_FALSE(mojo_state->text_is_url);
}

TEST_F(WebUIReadOnlyOmniboxTest, GetOmniboxTextLength) {
  std::u16string partial = u"https://uk.wikipe";
  omnibox_view_->SetUserText(partial);
  EXPECT_EQ(partial.size(),
            static_cast<size_t>(omnibox_view_->GetOmniboxTextLength()));
}

TEST_F(WebUIReadOnlyOmniboxTest, SSLError) {
  location_bar_model()->set_cert_status(net::CERT_STATUS_REVOKED);

  // https + dangerous: red, crossed out.
  location_bar_model()->set_url(GURL("https://broken.example.org/"));
  location_bar_model()->set_security_level(security_state::DANGEROUS);
  omnibox_view_->Update();
  auto mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(
      mojo_state->text_pieces,
      ElementsAre(IsStrikethrough(
                      "https", OmniboxTextColor::kOmniboxSecurityChipDangerous),
                  IsSpan("://", OmniboxTextColor::kOmniboxTextDimmed),
                  IsSpan("broken.example.org", OmniboxTextColor::kOmniboxText),
                  IsSpan("/", OmniboxTextColor::kOmniboxTextDimmed)));
  EXPECT_TRUE(mojo_state->text_is_url);

  // No dangerous loses the red.
  location_bar_model()->set_security_level(security_state::WARNING);
  omnibox_view_->RevertAll();
  mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(
      mojo_state->text_pieces,
      ElementsAre(IsStrikethrough("https", OmniboxTextColor::kOmniboxText),
                  IsSpan("://", OmniboxTextColor::kOmniboxTextDimmed),
                  IsSpan("broken.example.org", OmniboxTextColor::kOmniboxText),
                  IsSpan("/", OmniboxTextColor::kOmniboxTextDimmed)));
  EXPECT_TRUE(mojo_state->text_is_url);

  // Weird scheme + dangerous doesn't get anything special.
  // I wonder how we would get a certificate error in that case?
  location_bar_model()->set_url(GURL("chrome://version"));
  location_bar_model()->set_security_level(security_state::DANGEROUS);
  omnibox_view_->Update();
  mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(
      mojo_state->text_pieces,
      ElementsAre(IsSpan("chrome://", OmniboxTextColor::kOmniboxTextDimmed),
                  IsSpan("version", OmniboxTextColor::kOmniboxText),
                  IsSpan("/", OmniboxTextColor::kOmniboxTextDimmed)));
  EXPECT_TRUE(mojo_state->text_is_url);
}

TEST_F(WebUIReadOnlyOmniboxTest, InputVersion) {
  location_bar_model()->set_url(GURL("https://www.example.org/"));
  omnibox_view_->Update();
  FocusWebView();

  // Send some input as if from the WebUI.
  EXPECT_TRUE(
      omnibox_view_
          ->OnOmniboxAction(toolbar_ui_api::mojom::OmniboxAction::NewTextInput(
              toolbar_ui_api::mojom::OmniboxActionTextInput::New(
                  /*text=*/u"https://en.wikiped", /*inline_completion=*/u"",
                  /*browser_version=*/1, /*ui_version=*/10, /*unelision=*/false,
                  /*paste=*/false, gfx::Range(18))))
          .has_value());

  // State will reflect it, including the version.
  auto mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  // Views omnibox would highlight in this case, but we can't render that
  // when editable anyway, so might as well not spend the cycles.
  EXPECT_THAT(mojo_state->text_pieces,
              ElementsAre(IsSpan("https://en.wikiped",
                                 OmniboxTextColor::kOmniboxText)));
  EXPECT_EQ(1u, mojo_state->browser_version);
  EXPECT_EQ(10u, mojo_state->ui_version);

  // Resetting the URL should bump the browser version and send the new URL.
  omnibox_view_->RevertAll();
  mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(
      mojo_state->text_pieces,
      ElementsAre(IsSpan("https://", OmniboxTextColor::kOmniboxTextDimmed),
                  IsSpan("www.example.org", OmniboxTextColor::kOmniboxText),
                  IsSpan("/", OmniboxTextColor::kOmniboxTextDimmed)));
  EXPECT_EQ(2u, mojo_state->browser_version);
  EXPECT_EQ(0u, mojo_state->ui_version);

  // Racing input gets ignored.
  EXPECT_TRUE(
      omnibox_view_
          ->OnOmniboxAction(toolbar_ui_api::mojom::OmniboxAction::NewTextInput(
              toolbar_ui_api::mojom::OmniboxActionTextInput::New(
                  /*text=*/u"https://en.wikipedi", /*inline_completion=*/u"",
                  /*browser_version=*/1, /*ui_version=*/11, /*unelision=*/false,
                  /*paste=*/false, gfx::Range(19))))
          .has_value());
  mojo_state = update_propagator_.TakeState();
  // Nothing got updated, so update_propagator_ didn't see anything.
  EXPECT_FALSE(mojo_state);
  // We can ask to compute the state explicitly to verify it, however.
  mojo_state = omnibox_view_->ComputeMojoState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(
      mojo_state->text_pieces,
      ElementsAre(IsSpan("https://", OmniboxTextColor::kOmniboxTextDimmed),
                  IsSpan("www.example.org", OmniboxTextColor::kOmniboxText),
                  IsSpan("/", OmniboxTextColor::kOmniboxTextDimmed)));
  EXPECT_EQ(2u, mojo_state->browser_version);
  EXPECT_EQ(0u, mojo_state->ui_version);

  // Now an update with appropriate browser version will work.
  EXPECT_TRUE(
      omnibox_view_
          ->OnOmniboxAction(toolbar_ui_api::mojom::OmniboxAction::NewTextInput(
              toolbar_ui_api::mojom::OmniboxActionTextInput::New(
                  /*text=*/u"https://www.example.org/a",
                  /*inline_completion=*/u"",
                  /*browser_version=*/2, /*ui_version=*/1, /*unelision=*/false,
                  /*paste=*/false, gfx::Range(25))))
          .has_value());
  mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  // Views omnibox would highlight in this case, but we can't render that
  // when editable anyway, so might as well not spend the cycles.
  EXPECT_THAT(mojo_state->text_pieces,
              ElementsAre(IsSpan("https://www.example.org/a",
                                 OmniboxTextColor::kOmniboxText)));
  EXPECT_EQ(2u, mojo_state->browser_version);
  EXPECT_EQ(1u, mojo_state->ui_version);
}

TEST_F(WebUIReadOnlyOmniboxTest, ClearInputFromWebUI) {
  std::u16string initial_text = u"https://www.example.org/";
  location_bar_model()->set_url(GURL(initial_text));
  omnibox_view_->Update();

  // Verify initial state.
  EXPECT_EQ(initial_text, omnibox_view_->GetText());
  FocusWebView();

  // Simulate WebUI clearing the text.
  // This sends an empty text with updated UI version.
  EXPECT_TRUE(
      omnibox_view_
          ->OnOmniboxAction(toolbar_ui_api::mojom::OmniboxAction::NewTextInput(
              toolbar_ui_api::mojom::OmniboxActionTextInput::New(
                  /*text=*/u"", /*inline_completion=*/u"",
                  /*browser_version=*/1, /*ui_version=*/10, /*unelision=*/false,
                  /*paste=*/false, gfx::Range(0))))
          .has_value());

  // State will reflect it.
  auto mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(mojo_state->text_pieces, ElementsAre());  // Empty text pieces
  EXPECT_EQ(1u, mojo_state->browser_version);
  EXPECT_EQ(10u, mojo_state->ui_version);
  EXPECT_EQ(u"", omnibox_view_->GetText());
}

TEST_F(WebUIReadOnlyOmniboxTest, UnelideUserInputBit) {
  location_bar_model()->set_url(GURL("https://www.example.org/"));
  location_bar_model()->set_url_for_display(u"www.example.org");
  omnibox_view_->Update();

  auto mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(
      mojo_state->text_pieces,
      ElementsAre(IsSpan("www.example.org", OmniboxTextColor::kOmniboxText)));
  EXPECT_FALSE(omnibox_controller_->edit_model()->user_input_in_progress());
  EXPECT_EQ(1u, mojo_state->browser_version);
  EXPECT_EQ(0u, mojo_state->ui_version);
  FocusWebView();

  EXPECT_TRUE(
      omnibox_view_
          ->OnOmniboxAction(toolbar_ui_api::mojom::OmniboxAction::NewTextInput(
              toolbar_ui_api::mojom::OmniboxActionTextInput::New(
                  /*text=*/u"https://www.example.org/",
                  /*inline_completion=*/u"",
                  /*browser_version=*/1, /*ui_version=*/1, /*unelision=*/true,
                  /*paste=*/false, gfx::Range(6))))
          .has_value());
  mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_THAT(
      mojo_state->text_pieces,
      ElementsAre(IsSpan("https://", OmniboxTextColor::kOmniboxTextDimmed),
                  IsSpan("www.example.org", OmniboxTextColor::kOmniboxText),
                  IsSpan("/", OmniboxTextColor::kOmniboxTextDimmed)));
  EXPECT_FALSE(omnibox_controller_->edit_model()->user_input_in_progress());
  EXPECT_EQ(1u, mojo_state->browser_version);
  EXPECT_EQ(1u, mojo_state->ui_version);

  EXPECT_TRUE(
      omnibox_view_
          ->OnOmniboxAction(toolbar_ui_api::mojom::OmniboxAction::NewTextInput(
              toolbar_ui_api::mojom::OmniboxActionTextInput::New(
                  /*text=*/u"https://awww.example.org/",
                  /*inline_completion=*/u"",
                  /*browser_version=*/1, /*ui_version=*/2, /*unelision=*/false,
                  /*paste=*/false, gfx::Range(7))))
          .has_value());
  mojo_state = update_propagator_.TakeState();
  EXPECT_THAT(mojo_state->text_pieces,
              ElementsAre(IsSpan("https://awww.example.org/",
                                 OmniboxTextColor::kOmniboxText)));
  EXPECT_TRUE(omnibox_controller_->edit_model()->user_input_in_progress());
  EXPECT_EQ(1u, mojo_state->browser_version);
  EXPECT_EQ(2u, mojo_state->ui_version);
}

TEST_F(WebUIReadOnlyOmniboxTest, ContextualTasksFocusBlur) {
  // Set up contextual tasks page.
  location_bar_model()->set_is_contextual_tasks_page(true);
  std::u16string display_url = u"chrome://google.com/search?q=test";
  location_bar_model()->set_url_for_display(display_url);
  omnibox_view_->Update();  // Pull initial state

  // Initially not focused, should show display URL, but input NOT in progress.
  toolbar_ui_api::mojom::OmniboxViewStatePtr mojo_state;
  EXPECT_EQ(display_url, omnibox_view_->GetText());
  {
    mojo_state = update_propagator_.TakeState();
    ASSERT_TRUE(mojo_state);
    EXPECT_FALSE(mojo_state->user_input_in_progress);
  }

  // Focus the omnibox.
  FocusOmnibox(mojo_state->browser_version);

  // Should still show display URL, and user input is NOT in progress.
  EXPECT_EQ(display_url, omnibox_view_->GetText());
  {
    mojo_state = update_propagator_.TakeState();
    ASSERT_TRUE(mojo_state);
    EXPECT_FALSE(mojo_state->user_input_in_progress);
  }

  // Blur the omnibox.
  BlurOmnibox(mojo_state->browser_version);

  // Should still show display URL, and user input is NOT in progress again.
  EXPECT_EQ(display_url, omnibox_view_->GetText());
  {
    mojo_state = update_propagator_.TakeState();
    ASSERT_TRUE(mojo_state);
    EXPECT_FALSE(mojo_state->user_input_in_progress);
  }
}

TEST_F(WebUIReadOnlyOmniboxTest, OnPointer) {
  // Sending pointer down action should succeed.
  EXPECT_TRUE(
      omnibox_view_
          ->OnOmniboxAction(toolbar_ui_api::mojom::OmniboxAction::NewPointer(
              toolbar_ui_api::mojom::OmniboxActionPointer::New(
                  /*is_pointer_down=*/true, /*start_zero_suggest=*/false,
                  gfx::Range(0))))
          .has_value());

  // Sending pointer up action with start_zero_suggest=true should succeed.
  EXPECT_TRUE(
      omnibox_view_
          ->OnOmniboxAction(toolbar_ui_api::mojom::OmniboxAction::NewPointer(
              toolbar_ui_api::mojom::OmniboxActionPointer::New(
                  /*is_pointer_down=*/false, /*start_zero_suggest=*/true,
                  gfx::Range(0))))
          .has_value());
}

TEST_F(WebUIReadOnlyOmniboxTest, SetUserTextBumpsBrowserVersion) {
  location_bar_model()->set_url(GURL("https://www.example.org/"));
  location_bar_model()->set_url_for_display(u"www.example.org");
  omnibox_view_->Update();

  auto mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_EQ(1u, mojo_state->browser_version);
  EXPECT_EQ(0u, mojo_state->ui_version);

  // Setting user text from the browser should bump browser_version and reset
  // ui_version.
  omnibox_view_->SetUserText(u"Typing in the Omnibox...");
  mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_EQ(2u, mojo_state->browser_version);
  EXPECT_EQ(0u, mojo_state->ui_version);
  EXPECT_EQ(u"Typing in the Omnibox...", omnibox_view_->GetText());

  // A racing unelision input with stale browser_version (e.g. triggered by a
  // focus request in flight before SetUserText) should be ignored. Focus the
  // WebView so that it's the version check doing the rejecting.
  FocusWebView();
  EXPECT_TRUE(
      omnibox_view_
          ->OnOmniboxAction(toolbar_ui_api::mojom::OmniboxAction::NewTextInput(
              toolbar_ui_api::mojom::OmniboxActionTextInput::New(
                  /*text=*/u"https://www.example.org/",
                  /*inline_completion=*/u"",
                  /*browser_version=*/1, /*ui_version=*/1, /*unelision=*/true,
                  /*paste=*/false, gfx::Range(0, 24))))
          .has_value());
  EXPECT_FALSE(update_propagator_.TakeState());
  EXPECT_EQ(u"Typing in the Omnibox...", omnibox_view_->GetText());
}

TEST_F(WebUIReadOnlyOmniboxTest, RevertOnBlur) {
  location_bar_model()->set_url(GURL("https://example.com/"));
  location_bar_model()->set_url_for_display(u"example.com");
  omnibox_view_->Update();

  EXPECT_EQ(u"example.com", omnibox_view_->GetText());
  EXPECT_FALSE(omnibox_controller_->edit_model()->user_input_in_progress());

  FocusOmnibox();

  // Unelide the URL. This changes the view text to the full URL without
  // putting the model into user input mode.
  EXPECT_TRUE(omnibox_controller_->edit_model()->Unelide());
  EXPECT_EQ(u"https://example.com/", omnibox_view_->GetText());
  EXPECT_FALSE(omnibox_controller_->edit_model()->user_input_in_progress());

  // Expect that on blur, we revert to the elided display text.
  BlurOmnibox();
  EXPECT_EQ(u"example.com", omnibox_view_->GetText());
  EXPECT_FALSE(omnibox_controller_->edit_model()->user_input_in_progress());

  // Now focus and set user text that matches permanent display text.
  FocusOmnibox();
  omnibox_view_->SetUserText(u"example.com");
  EXPECT_EQ(u"example.com", omnibox_view_->GetText());
  EXPECT_TRUE(omnibox_controller_->edit_model()->user_input_in_progress());

  // On blur, since text matches permanent text, user input mode is reset via
  // RevertAll().
  BlurOmnibox();
  EXPECT_EQ(u"example.com", omnibox_view_->GetText());
  EXPECT_FALSE(omnibox_controller_->edit_model()->user_input_in_progress());
}

TEST_F(WebUIReadOnlyOmniboxTest, OnBlurPreservesSelection) {
  location_bar_model()->set_url(GURL("https://example.com/"));
  location_bar_model()->set_url_for_display(u"example.com");
  omnibox_view_->Update();

  FocusOmnibox();

  std::u16string url = u"about:blank";
  omnibox_view_->SetUserText(url);
  omnibox_view_->SelectAll(/*reversed=*/false);
  EXPECT_TRUE(omnibox_view_->IsSelectAll());
  EXPECT_EQ(gfx::Range(0, url.size()), omnibox_view_->GetSelectionBounds());
  EXPECT_TRUE(omnibox_controller_->edit_model()->user_input_in_progress());

  // Blur the omnibox. Since user input is in progress and differs from
  // permanent text, RevertAll() is not called and selection is preserved.
  BlurOmnibox();
  EXPECT_TRUE(omnibox_view_->IsSelectAll());
  EXPECT_EQ(gfx::Range(0, url.size()), omnibox_view_->GetSelectionBounds());
  EXPECT_EQ(url, omnibox_view_->GetText());
  EXPECT_TRUE(omnibox_controller_->edit_model()->user_input_in_progress());
}

TEST_F(WebUIReadOnlyOmniboxTest, SaveStateToTabFocusState) {
  // If focus state is OMNIBOX_FOCUS_INVISIBLE (e.g. fakebox focus on NTP),
  // saving state to tab should preserve OMNIBOX_FOCUS_INVISIBLE.
  omnibox_controller_->edit_model()->OnSetFocus(/*control_down=*/false);
  omnibox_controller_->edit_model()->SetCaretVisibility(false);
  EXPECT_EQ(OMNIBOX_FOCUS_INVISIBLE,
            omnibox_controller_->edit_model()->focus_state());

  omnibox_view_->SaveStateToTab(wc1_);

  const OmniboxState* state1 = static_cast<OmniboxState*>(
      wc1_->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
  ASSERT_TRUE(state1);
  EXPECT_EQ(OMNIBOX_FOCUS_INVISIBLE, state1->model_state->focus_state);

  // If focus state is OMNIBOX_FOCUS_VISIBLE, saving state should preserve it.
  omnibox_controller_->edit_model()->SetCaretVisibility(true);
  EXPECT_EQ(OMNIBOX_FOCUS_VISIBLE,
            omnibox_controller_->edit_model()->focus_state());

  omnibox_view_->SaveStateToTab(wc2_);

  const OmniboxState* state2 = static_cast<OmniboxState*>(
      wc2_->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
  ASSERT_TRUE(state2);
  EXPECT_EQ(OMNIBOX_FOCUS_VISIBLE, state2->model_state->focus_state);
}

TEST_F(WebUIReadOnlyOmniboxTest, SetFocusUpdatesEditModelSynchronously) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::internal::kWebUIOmniboxFullPopup);

  EXPECT_FALSE(omnibox_controller_->edit_model()->has_focus());

  // If the focus request can't land on the web view (e.g. it isn't focusable
  // because the toolbar is hidden), SetFocus() must not synchronously mark the
  // edit model focused.
  views::View* web_view = widget_->GetContentsView();
  web_view->SetFocusBehavior(views::View::FocusBehavior::NEVER);
  omnibox_view_->SetFocus(/*is_user_initiated=*/false);
  EXPECT_FALSE(web_view->HasFocus());
  EXPECT_FALSE(omnibox_controller_->edit_model()->has_focus());
  web_view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);

  // Normally, SetFocus() synchronously focuses the web view via
  // PropagateFocusRequest() and should update the edit model's focus state
  // before the asynchronous Mojo OnFocusChange notification arrives (e.g.
  // during tab switch focus restoration).
  omnibox_view_->SetFocus(/*is_user_initiated=*/false);
  EXPECT_TRUE(web_view->HasFocus());
  EXPECT_TRUE(omnibox_controller_->edit_model()->has_focus());

  // When the WebUI subsequently reports OnFocusChange(has_focus=true), the edit
  // model remains focused without redundant focus state transitions.
  EXPECT_TRUE(omnibox_view_
                  ->OnOmniboxAction(
                      toolbar_ui_api::mojom::OmniboxAction::NewFocusChange(
                          toolbar_ui_api::mojom::OmniboxActionFocusChange::New(
                              /*has_focus=*/true,
                              /*request_clear_keyword=*/false,
                              /*activate_default_search=*/false,
                              /*start_zero_suggest=*/false,
                              /*browser_version=*/0,
                              /*selection=*/gfx::Range(0))))
                  .has_value());
  EXPECT_TRUE(omnibox_controller_->edit_model()->has_focus());

  // Blurring resets the focus state.
  widget_->GetFocusManager()->ClearFocus();
  EXPECT_TRUE(omnibox_view_
                  ->OnOmniboxAction(
                      toolbar_ui_api::mojom::OmniboxAction::NewFocusChange(
                          toolbar_ui_api::mojom::OmniboxActionFocusChange::New(
                              /*has_focus=*/false,
                              /*request_clear_keyword=*/false,
                              /*activate_default_search=*/false,
                              /*start_zero_suggest=*/false,
                              /*browser_version=*/0,
                              /*selection=*/gfx::Range(0))))
                  .has_value());
  EXPECT_FALSE(omnibox_controller_->edit_model()->has_focus());
}

TEST_F(WebUIReadOnlyOmniboxTest, SetFocusRestoresCaretVisibility) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::internal::kWebUIOmniboxFullPopup);

  // Ensure the internal web view is not focused so OnTabChanged() doesn't
  // itself request focus.
  widget_->GetFocusManager()->ClearFocus();

  // Save invisible focus state (e.g. fakebox focus on NTP) to wc1_.
  omnibox_controller_->edit_model()->OnSetFocus(/*control_down=*/false);
  omnibox_controller_->edit_model()->SetCaretVisibility(false);
  EXPECT_EQ(OMNIBOX_FOCUS_INVISIBLE,
            omnibox_controller_->edit_model()->focus_state());
  omnibox_view_->SaveStateToTab(wc1_);

  // Simulate a tab switch away so the current focus state is cleared.
  omnibox_controller_->edit_model()->OnKillFocus();
  EXPECT_EQ(OMNIBOX_FOCUS_NONE,
            omnibox_controller_->edit_model()->focus_state());

  // Tab switch to a tab with invisible focus.
  omnibox_view_->OnTabChanged(wc1_);
  EXPECT_EQ(OMNIBOX_FOCUS_INVISIBLE,
            omnibox_controller_->edit_model()->focus_state());

  // Explicitly requesting focus restores caret visibility.
  omnibox_view_->SetFocus(/*is_user_initiated=*/false);
  EXPECT_EQ(OMNIBOX_FOCUS_VISIBLE,
            omnibox_controller_->edit_model()->focus_state());
}

TEST_F(WebUIReadOnlyOmniboxTest, OnTabChangedFocusState) {
  // SetFocusWithTarget() only updates the edit model's focus state
  // synchronously when the full WebUI popup is disabled.
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(omnibox::internal::kWebUIOmniboxFullPopup);

  // Ensure the internal web view is not focused initially.
  widget_->GetFocusManager()->ClearFocus();

  // Save invisible focus state to wc1_.
  omnibox_controller_->edit_model()->OnSetFocus(/*control_down=*/false);
  omnibox_controller_->edit_model()->SetCaretVisibility(false);
  EXPECT_EQ(OMNIBOX_FOCUS_INVISIBLE,
            omnibox_controller_->edit_model()->focus_state());
  omnibox_view_->SaveStateToTab(wc1_);

  // Make focus state visible on current model.
  omnibox_controller_->edit_model()->SetCaretVisibility(true);
  EXPECT_EQ(OMNIBOX_FOCUS_VISIBLE,
            omnibox_controller_->edit_model()->focus_state());

  // Switching to wc1_ when the web view is not focused should restore
  // OMNIBOX_FOCUS_INVISIBLE via edit_model_->RestoreState() without
  // requesting focus.
  omnibox_view_->OnTabChanged(wc1_);
  EXPECT_EQ(OMNIBOX_FOCUS_INVISIBLE,
            omnibox_controller_->edit_model()->focus_state());
  EXPECT_EQ(std::nullopt, update_propagator_.TakeLastFocusRequestTarget());

  // Blur / kill focus on the current tab.
  omnibox_controller_->edit_model()->OnKillFocus();
  EXPECT_EQ(OMNIBOX_FOCUS_NONE,
            omnibox_controller_->edit_model()->focus_state());

  // Switching to a tab with no saved state (null) when the web view is not
  // focused keeps focus state as OMNIBOX_FOCUS_NONE and does not request
  // focus.
  omnibox_view_->OnTabChanged(wc2_);
  EXPECT_EQ(OMNIBOX_FOCUS_NONE,
            omnibox_controller_->edit_model()->focus_state());
  EXPECT_EQ(std::nullopt, update_propagator_.TakeLastFocusRequestTarget());

  // If the web view has focus (e.g. restored by
  // ChromeWebContentsViewFocusHelper), OnTabChanged should restore
  // OMNIBOX_FOCUS_VISIBLE and request location bar focus.
  widget_->GetContentsView()->RequestFocus();
  omnibox_view_->OnTabChanged(wc2_);
  EXPECT_EQ(OMNIBOX_FOCUS_VISIBLE,
            omnibox_controller_->edit_model()->focus_state());
  EXPECT_EQ(toolbar_ui_api::mojom::FocusRequestTarget::kLocationBar,
            update_propagator_.TakeLastFocusRequestTarget());

  // Switching back to wc1_ when the web view is not focused restores
  // OMNIBOX_FOCUS_INVISIBLE without requesting focus.
  widget_->GetFocusManager()->ClearFocus();
  omnibox_controller_->edit_model()->OnKillFocus();
  omnibox_view_->OnTabChanged(wc1_);
  EXPECT_EQ(OMNIBOX_FOCUS_INVISIBLE,
            omnibox_controller_->edit_model()->focus_state());
  EXPECT_EQ(std::nullopt, update_propagator_.TakeLastFocusRequestTarget());
}

// A "has focus" report from the WebUI, and the text/selection update the WebUI
// sends right before it when handling a focus request, are only honored when
// the toolbar's WebView actually holds views focus. Otherwise (e.g. a focus
// request queued before page init and flushed after focus moved on, or while
// the widget is inactive) the edit model would be stuck believing it's
// focused, since no `Blur()` would ever arrive to clear it.
TEST_F(WebUIReadOnlyOmniboxTest, IgnoresFocusClaimWithoutViewsFocus) {
  const std::u16string url = u"https://www.example.org/";
  location_bar_model()->set_url(GURL(url));
  omnibox_view_->Update();
  auto mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  const uint32_t browser_version = mojo_state->browser_version;

  ASSERT_EQ(OMNIBOX_FOCUS_NONE,
            omnibox_controller_->edit_model()->focus_state());
  widget_->GetFocusManager()->ClearFocus();
  ASSERT_FALSE(widget_->GetContentsView()->HasFocus());

  // Stale select-all text input (what the WebUI sends along with a focus
  // request): views focus is elsewhere, so it must not reach
  // `OnAfterPossibleChange()` and flip the model to focused via
  // OMNIBOX_FOCUS_CHANGE_TYPING.
  EXPECT_TRUE(
      omnibox_view_
          ->OnOmniboxAction(toolbar_ui_api::mojom::OmniboxAction::NewTextInput(
              toolbar_ui_api::mojom::OmniboxActionTextInput::New(
                  /*text=*/url, /*inline_completion=*/u"",
                  /*browser_version=*/browser_version, /*ui_version=*/1,
                  /*unelision=*/false, /*paste=*/false,
                  gfx::Range(url.size(), 0))))
          .has_value());
  EXPECT_EQ(OMNIBOX_FOCUS_NONE,
            omnibox_controller_->edit_model()->focus_state());
  EXPECT_FALSE(update_propagator_.TakeState());

  // Stale focus claim that follows it.
  EXPECT_TRUE(omnibox_view_
                  ->OnOmniboxAction(
                      toolbar_ui_api::mojom::OmniboxAction::NewFocusChange(
                          toolbar_ui_api::mojom::OmniboxActionFocusChange::New(
                              /*has_focus=*/true,
                              /*request_clear_keyword=*/false,
                              /*activate_default_search=*/false,
                              /*start_zero_suggest=*/false,
                              /*browser_version=*/browser_version,
                              /*selection=*/gfx::Range(url.size(), 0))))
                  .has_value());
  EXPECT_EQ(OMNIBOX_FOCUS_NONE,
            omnibox_controller_->edit_model()->focus_state());

  // A genuine focus (views focus in the WebView) is accepted, and a subsequent
  // `SetFocus()` round-trip still produces a NONE -> VISIBLE transition.
  FocusOmnibox(browser_version);
  EXPECT_EQ(OMNIBOX_FOCUS_VISIBLE,
            omnibox_controller_->edit_model()->focus_state());
  BlurOmnibox(browser_version);
  EXPECT_EQ(OMNIBOX_FOCUS_NONE,
            omnibox_controller_->edit_model()->focus_state());
}

TEST_F(WebUIReadOnlyOmniboxTest,
       UpdateWithoutDisplayTextChangePropagatesState) {
  const std::u16string url = u"https://www.example.org/";
  location_bar_model()->set_url(GURL(url));
  omnibox_view_->Update();
  auto mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);

  // Calling Update() when ResetDisplayTexts() returns false should still
  // propagate an update to the WebUI so placeholder and security state are
  // refreshed.
  EXPECT_FALSE(omnibox_controller_->edit_model()->ResetDisplayTexts());
  omnibox_view_->Update();
  mojo_state = update_propagator_.TakeState();
  EXPECT_TRUE(mojo_state);
}

TEST_F(WebUIReadOnlyOmniboxTest, ApplyCaretVisibilityPropagatesState) {
  omnibox_view_->ApplyCaretVisibility();
  auto mojo_state = update_propagator_.TakeState();
  EXPECT_TRUE(mojo_state);
}

TEST_F(WebUIReadOnlyOmniboxTest, OnFocusChangedNotifiesPropagator) {
  update_propagator_.TakeFocusChangedValues();

  omnibox_controller_->edit_model()->OnSetFocus(/*control_down=*/false);
  EXPECT_THAT(update_propagator_.TakeFocusChangedValues(), ElementsAre(true));

  // Hiding the caret while focused should not report a focus change.
  omnibox_controller_->edit_model()->SetCaretVisibility(/*visible=*/false);
  EXPECT_THAT(update_propagator_.TakeFocusChangedValues(), IsEmpty());

  omnibox_controller_->edit_model()->OnKillFocus();
  EXPECT_THAT(update_propagator_.TakeFocusChangedValues(), ElementsAre(false));
}

class TestBrowserElementsForReadOnlyOmnibox : public BrowserElements {
 public:
  DECLARE_SAFE_CAST_TARGET()
  TestBrowserElementsForReadOnlyOmnibox(BrowserWindowInterface& browser,
                                        ui::ElementContext context)
      : BrowserElements(browser), context_(context) {}
  ~TestBrowserElementsForReadOnlyOmnibox() override = default;

  ui::ElementContext GetContext() override { return context_; }

 private:
  const ui::ElementContext context_;
};

DEFINE_SAFE_CAST_TARGET(TestBrowserElementsForReadOnlyOmnibox)

class BrowserBackedTestLocationBar : public TestLocationBar {
 public:
  explicit BrowserBackedTestLocationBar(BrowserWindowInterface* browser)
      : browser_(browser) {}
  ~BrowserBackedTestLocationBar() override = default;

  BrowserWindowInterface* GetBrowser() override { return browser_; }

 private:
  raw_ptr<BrowserWindowInterface> browser_;
};

TEST_F(WebUIReadOnlyOmniboxTest,
       OnCopyOrCutAllEmitsUrlCopiedEventOnlyForValidUrl) {
  constexpr ui::ElementContext kTestContext =
      ui::ElementContext::CreateFakeContextForTesting(1);
  ui::UnownedUserDataHost user_data_host;
  testing::NiceMock<MockBrowserWindowInterface> mock_browser;
  ON_CALL(std::as_const(mock_browser), GetUnownedUserDataHost())
      .WillByDefault(testing::ReturnRef(user_data_host));

  TestBrowserElementsForReadOnlyOmnibox browser_elements(mock_browser,
                                                         kTestContext);
  ui::test::TestElement browser_view_element(kBrowserViewElementId,
                                             kTestContext);
  browser_view_element.Show();

  BrowserBackedTestLocationBar location_bar(&mock_browser);
  ResetOmnibox(&location_bar);
  base::ScopedClosureRunner reset_omnibox(base::BindOnce(
      [](std::unique_ptr<WebUIReadOnlyOmnibox>* view) { view->reset(); },
      &omnibox_view_));

  location_bar_model()->set_url(GURL("https://example.com/path"));
  omnibox_controller_->edit_model()->ResetDisplayTexts();
  omnibox_view_->RevertAll();
  auto mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  const uint32_t url_browser_version = mojo_state->browser_version;
  ASSERT_GT(url_browser_version, 0u);

  std::vector<ui::ElementIdentifier> emitted_ids;
  auto subscription =
      ui::ElementTracker::GetElementTracker()
          ->AddCustomEventInAnyContextCallback(
              kOmniboxUrlCopiedEventId,
              base::BindRepeating(
                  [](std::vector<ui::ElementIdentifier>* ids,
                     ui::ElementContext expected_context,
                     ui::TrackedElement* element) {
                    EXPECT_EQ(element->context(), expected_context);
                    ids->push_back(element->identifier());
                  },
                  &emitted_ids, kTestContext));

  // A stale `browser_version` (e.g. from before a navigation/tab switch) is
  // ignored.
  EXPECT_TRUE(omnibox_view_
                  ->OnOmniboxAction(
                      toolbar_ui_api::mojom::OmniboxAction::NewCopyOrCutAll(
                          url_browser_version - 1))
                  .has_value());
  EXPECT_THAT(emitted_ids, IsEmpty());

  // Copying or cutting all text of the current-tab URL emits the event.
  EXPECT_TRUE(omnibox_view_
                  ->OnOmniboxAction(
                      toolbar_ui_api::mojom::OmniboxAction::NewCopyOrCutAll(
                          url_browser_version))
                  .has_value());
  EXPECT_THAT(emitted_ids, ElementsAre(kBrowserViewElementId));

  // Copying or cutting a typed search query does not emit the event.
  omnibox_view_->SetUserText(u"how to bake bread", /*update_popup=*/false);
  mojo_state = update_propagator_.TakeState();
  ASSERT_TRUE(mojo_state);
  EXPECT_TRUE(omnibox_view_
                  ->OnOmniboxAction(
                      toolbar_ui_api::mojom::OmniboxAction::NewCopyOrCutAll(
                          mojo_state->browser_version))
                  .has_value());
  EXPECT_EQ(emitted_ids.size(), 1u);
}

}  // namespace
