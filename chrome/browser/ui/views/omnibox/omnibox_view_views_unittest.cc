// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/omnibox/omnibox_view_views.h"

#include <stddef.h>

#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/i18n/rtl.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/simple_test_tick_clock.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/autocomplete/autocomplete_classifier_factory.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_scheme_classifier.h"
#include "chrome/browser/command_updater.h"
#include "chrome/browser/command_updater_impl.h"
#include "chrome/browser/search_engines/template_url_service_factory_test_util.h"
#include "chrome/browser/signin/chrome_signin_client_factory.h"
#include "chrome/browser/signin/chrome_signin_client_test_util.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/chrome_omnibox_client.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_tab_helper.h"
#include "chrome/browser/ui/views/bubble_anchor_util_views.h"
#include "chrome/browser/ui/views/omnibox/test_location_bar.h"
#include "chrome/test/base/testing_profile.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "components/omnibox/browser/test_location_bar_model.h"
#include "components/viz/common/frame_timing_details.h"
#include "content/public/browser/browser_accessibility_state.h"
#include "content/public/browser/scoped_accessibility_mode.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "services/network/test/test_url_loader_factory.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"
#include "ui/base/dragdrop/drag_drop_types.h"
#include "ui/base/ime/input_method.h"
#include "ui/base/ime/text_edit_commands.h"
#include "ui/base/interaction/element_tracker.h"
#include "ui/compositor/compositor.h"
#include "ui/compositor/test/test_utils.h"
#include "ui/events/event_utils.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/render_text.h"
#include "ui/gfx/render_text_test_api.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/controls/textfield/textfield_test_api.h"

using gfx::Range;
using metrics::OmniboxEventProto;
using ::testing::_;
using ::testing::Return;

class TestingOmniboxView;

// TestingOmniboxView ---------------------------------------------------------

class TestingOmniboxView : public OmniboxViewViews {
 public:
  explicit TestingOmniboxView(bool popup_window_mode,
                              OmniboxController* controller);
  TestingOmniboxView(const TestingOmniboxView&) = delete;
  TestingOmniboxView& operator=(const TestingOmniboxView&) = delete;

  using views::Textfield::GetRenderText;

  void ResetEmphasisTestState();

  void CheckUpdatePopupCallInfo(size_t call_count,
                                std::u16string_view text,
                                const Range& selection_range);

  void CheckUpdatePopupNotCalled();

  Range scheme_range() const { return scheme_range_; }
  Range emphasis_range() const { return emphasis_range_; }
  bool base_text_emphasis() const { return base_text_emphasis_; }
  bool aim_page_action_icon_has_fake_focus() const {
    return aim_page_action_icon_has_fake_focus_;
  }
  void set_aim_page_action_icon_has_fake_focus(bool value) {
    aim_page_action_icon_has_fake_focus_ = value;
  }
  void ApplyFocusRingToAimButton(bool focus_aim) override {
    OmniboxViewViews::ApplyFocusRingToAimButton(focus_aim);
    aim_page_action_icon_has_fake_focus_ = focus_aim;
  }

  // Returns the latest color applied to |range| via ApplyColor(), or
  // std::nullopt if no color has been applied to |range|.
  std::optional<SkColor> GetLatestColorForRange(const gfx::Range& range);

  // Returns the latest style applied to |range| via ApplyStyle(), or
  // std::nullopt if no color has been applied to |range|.
  std::optional<std::pair<gfx::TextStyle, bool>> GetLatestStyleForRange(
      const gfx::Range& range) const;

  // Resets the captured styles.
  void ResetStyles();

  OmniboxEditModel* model() { return controller()->edit_model(); }

  void set_is_full_webui_omnibox(bool value) { is_full_webui_omnibox_ = value; }
  void set_is_full_webui_omnibox_ready(bool value) {
    is_full_webui_omnibox_ready_ = value;
  }
  bool IsFullWebUIOmnibox() const override { return is_full_webui_omnibox_; }
  bool IsFullWebUIOmniboxReady() const override {
    return is_full_webui_omnibox_ && is_full_webui_omnibox_ready_;
  }

  const std::u16string& additional_text() const { return additional_text_; }

  // OmniboxViewViews:
  void OnThemeChanged() override;
  void SetAdditionalText(const std::u16string& additional_text) override {
    additional_text_ = additional_text;
    OmniboxViewViews::SetAdditionalText(additional_text);
  }

  using OmniboxView::OnInlineAutocompleteTextMaybeChanged;

  using OmniboxViewViews::OnLatencyJourneyFramePresented;
  using OmniboxViewViews::RecordLatencyJourneyOnNextPresentation;
  using OmniboxViewViews::SetTextAndSelectedRange;
  using OmniboxViewViews::SkipDefaultKeyEventProcessing;
  using OmniboxViewViews::UpdateSelectionClipboard;

 protected:
  // OmniboxViewViews:
  void UpdateSchemeStyle(const Range& range) override;

 private:
  // OmniboxViewViews:
  // There is no popup and it doesn't actually matter whether we change the
  // visual style of the text, so these methods are all overridden merely to
  // capture relevant state at the time of the call, to be checked by test code.
  void UpdatePopup() override;
  void SetEmphasis(bool emphasize, const Range& range) override;
  void ApplyColor(SkColor color, const gfx::Range& range) override;
  void ApplyStyle(gfx::TextStyle style,
                  bool value,
                  const gfx::Range& range) override;

  size_t update_popup_call_count_ = 0;
  std::u16string update_popup_text_;
  Range update_popup_selection_range_;

  // Range of the last scheme logged by UpdateSchemeStyle().
  Range scheme_range_;

  // Range of the last text emphasized by SetEmphasis().
  Range emphasis_range_;

  // Stores the colors applied to ranges via ApplyColor(), in chronological
  // order.
  std::vector<std::pair<SkColor, gfx::Range>> range_colors_;

  // Stores the styles applied to ranges via ApplyStyle(), in chronological
  // order.
  std::vector<std::tuple<gfx::TextStyle, bool, gfx::Range>> range_styles_;

  // SetEmphasis() logs whether the base color of the text is emphasized.
  bool base_text_emphasis_;

  bool is_full_webui_omnibox_ = false;
  bool is_full_webui_omnibox_ready_ = false;

  // The latest text passed to `SetAdditionalText()`.
  std::u16string additional_text_;
};

TestingOmniboxView::TestingOmniboxView(bool popup_window_mode,
                                       OmniboxController* controller)
    : OmniboxViewViews(popup_window_mode,
                       controller,
                       nullptr,
                       gfx::FontList()) {}

void TestingOmniboxView::ResetEmphasisTestState() {
  base_text_emphasis_ = false;
  emphasis_range_ = Range::InvalidRange();
  scheme_range_ = Range::InvalidRange();
}

void TestingOmniboxView::CheckUpdatePopupCallInfo(
    size_t call_count,
    std::u16string_view text,
    const Range& selection_range) {
  EXPECT_EQ(call_count, update_popup_call_count_);
  EXPECT_EQ(text, update_popup_text_);
  EXPECT_EQ(selection_range, update_popup_selection_range_);
}

void TestingOmniboxView::CheckUpdatePopupNotCalled() {
  EXPECT_EQ(update_popup_call_count_, 0U);
}

std::optional<SkColor> TestingOmniboxView::GetLatestColorForRange(
    const gfx::Range& range) {
  // Iterate backwards to get the most recently applied color for |range|.
  for (const auto& [color, other_range] : std::views::reverse(range_colors_)) {
    if (range == other_range) {
      return color;
    }
  }
  return std::nullopt;
}

std::optional<std::pair<gfx::TextStyle, bool>>
TestingOmniboxView::GetLatestStyleForRange(const gfx::Range& range) const {
  // Iterate backwards to get the most recently applied style for |range|.
  for (const auto& [style, value, other_range] :
       std::views::reverse(range_styles_)) {
    if (range == other_range) {
      return std::make_pair(style, value);
    }
  }
  return std::nullopt;
}

void TestingOmniboxView::ResetStyles() {
  range_styles_.clear();
}

void TestingOmniboxView::OnThemeChanged() {
  // This method is overridden simply to expose this protected method for tests
  // to call.
  OmniboxViewViews::OnThemeChanged();
}

void TestingOmniboxView::UpdateSchemeStyle(const Range& range) {
  scheme_range_ = range;
  OmniboxViewViews::UpdateSchemeStyle(range);
}

void TestingOmniboxView::UpdatePopup() {
  ++update_popup_call_count_;
  update_popup_text_ = GetText();
  update_popup_selection_range_ = GetSelectedRange();

  // The real view calls OmniboxEditModel::UpdateInput(), which sets input in
  // progress and starts autocomplete.  Triggering autocomplete and the popup is
  // beyond the scope of this test, but setting input in progress is important
  // for making some sequences (e.g. uneliding on taking an action) behave
  // correctly.
  model()->SetInputInProgress(true);
}

void TestingOmniboxView::SetEmphasis(bool emphasize, const Range& range) {
  if (range == Range::InvalidRange()) {
    base_text_emphasis_ = emphasize;
    return;
  }

  EXPECT_TRUE(emphasize);
  emphasis_range_ = range;
}

void TestingOmniboxView::ApplyColor(SkColor color, const gfx::Range& range) {
  range_colors_.emplace_back(color, range);
  OmniboxViewViews::ApplyColor(color, range);
}

void TestingOmniboxView::ApplyStyle(gfx::TextStyle style,
                                    bool value,
                                    const gfx::Range& range) {
  range_styles_.emplace_back(style, value, range);
  OmniboxViewViews::ApplyStyle(style, value, range);
}

// OmniboxViewViewsTest -------------------------------------------------------

// Base class that ensures ScopedFeatureList is initialized first.
class OmniboxViewViewsTestBase : public ChromeViewsTestBase {
 public:
  OmniboxViewViewsTestBase(
      const std::vector<base::test::FeatureRefAndParams>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features,
      bool is_rtl_ui_test = false) {
    scoped_feature_list_.InitWithFeaturesAndParameters(enabled_features,
                                                       disabled_features);
    scoped_rtl_.emplace(is_rtl_ui_test);
  }

 protected:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::optional<base::i18n::ScopedRTLForTesting> scoped_rtl_;
};

class OmniboxViewViewsTest : public OmniboxViewViewsTestBase {
 public:
  OmniboxViewViewsTest(
      const std::vector<base::test::FeatureRefAndParams>& enabled_features,
      const std::vector<base::test::FeatureRef>& disabled_features,
      bool is_rtl_ui_test = false,
      bool is_popup_window_mode = false);

  OmniboxViewViewsTest()
      : OmniboxViewViewsTest(std::vector<base::test::FeatureRefAndParams>(),
                             std::vector<base::test::FeatureRef>()) {}
  OmniboxViewViewsTest(const OmniboxViewViewsTest&) = delete;
  OmniboxViewViewsTest& operator=(const OmniboxViewViewsTest&) = delete;

  TestLocationBarModel* location_bar_model() { return &location_bar_model_; }
  CommandUpdaterImpl* command_updater() { return &command_updater_; }
  TestingOmniboxView* omnibox_view() const { return omnibox_view_; }
  OmniboxController* omnibox_controller() const {
    return omnibox_controller_.get();
  }

  // TODO(tommycli): These base class accessors exist because Textfield and
  // OmniboxView both hide member functions that were public in base classes.
  // Remove these after we stop doing that.
  views::Textfield* omnibox_textfield() const { return omnibox_view(); }
  views::View* omnibox_textfield_view() const { return omnibox_view(); }

  views::TextfieldTestApi GetTextfieldTestApi() {
    return views::TextfieldTestApi(omnibox_view());
  }

  // Enables accessibiility for the test, while this is not necessary to set or
  // retrieve most accessible attributes (most are cached no matter what), it is
  // necessary to enable the behavior that is enabled by
  // view::OnAccessibilityInitializing(). See more info for that in the View
  // header file.
  void EnableDeferredLoadingAccessibility() {
    scoped_accessibility_mode_ =
        content::BrowserAccessibilityState::GetInstance()
            ->CreateScopedModeForProcess(ui::AXMode::kNativeAPIs);
  }

  // Sets |new_text| as the omnibox text, and emphasizes it appropriately.  If
  // |accept_input| is true, pretends that the user has accepted this input
  // (i.e. it's been navigated to).
  void SetAndEmphasizeText(const std::string& new_text, bool accept_input);

  bool IsCursorEnabled() {
    return GetTextfieldTestApi().GetRenderText()->cursor_enabled();
  }

  ui::MouseEvent CreateMouseEvent(ui::EventType type,
                                  const gfx::Point& point,
                                  int event_flags = ui::EF_LEFT_MOUSE_BUTTON) {
    return ui::MouseEvent(type, point, point, ui::EventTimeForNow(),
                          event_flags, event_flags);
  }

  // Simulates typing `user_text` and getting a default match that shows
  // `additional_text`, e.g. '123 - abc.com/123' for a rich autocompletion
  // match, or '123[ 456] - abc.com/123' with `inline_autocompletion`.
  void ShowAdditionalText(const std::u16string& user_text,
                          const std::u16string& additional_text,
                          const std::u16string& inline_autocompletion = u"") {
    omnibox_view()->SetUserText(user_text);
    AutocompleteMatch match;
    match.fill_into_edit = u"abc.com/123";
    match.additional_text = additional_text;
    match.inline_autocompletion = inline_autocompletion;
    omnibox_view()->model()->OnPopupDataChanged(
        std::u16string(), /*is_temporary_text=*/false, inline_autocompletion,
        std::u16string(), std::u16string(), KeywordState::kNone,
        additional_text, match);
  }

  void PressKey(ui::KeyboardCode key_code, int flags = ui::EF_NONE) {
    ui::KeyEvent event(ui::EventType::kKeyPressed, key_code, flags);
    omnibox_textfield()->OnKeyEvent(&event);
  }

 protected:
  Profile* profile() { return profile_.get(); }
  TestLocationBar* location_bar() { return &location_bar_; }

  // Updates the models' URL and display text to |new_url|.
  void UpdateDisplayURL(std::u16string_view new_url) {
    location_bar_model()->set_url(GURL(new_url));
    location_bar_model()->set_url_for_display(std::u16string(new_url));
    omnibox_controller()->edit_model()->ResetDisplayTexts();
    omnibox_view()->RevertAll();
  }

  // testing::Test:
  void SetUp() override;
  void TearDown() override;

  ui::MouseEvent CreateEvent(ui::EventType type, int flags) {
    return ui::MouseEvent(type, gfx::Point(0, 0), gfx::Point(),
                          ui::EventTimeForNow(), flags, 0);
  }

  bool is_popup_window_mode_ = false;

 private:
  network::TestURLLoaderFactory test_url_loader_factory_;
  std::unique_ptr<TestingProfile> profile_;
  std::unique_ptr<TemplateURLServiceFactoryTestUtil> util_;
  CommandUpdaterImpl command_updater_;
  TestLocationBarModel location_bar_model_;
  TestLocationBar location_bar_;
  content::RenderViewHostTestEnabler rvh_test_enabler_;

  std::unique_ptr<content::ScopedAccessibilityMode> scoped_accessibility_mode_;

  std::unique_ptr<OmniboxController> omnibox_controller_;
  std::unique_ptr<views::Widget> widget_;

  // Owned by |widget_|.
  raw_ptr<TestingOmniboxView> omnibox_view_ = nullptr;
};

OmniboxViewViewsTest::OmniboxViewViewsTest(
    const std::vector<base::test::FeatureRefAndParams>& enabled_features,
    const std::vector<base::test::FeatureRef>& disabled_features,
    bool is_rtl_ui_test,
    bool is_popup_window_mode)
    : OmniboxViewViewsTestBase(enabled_features,
                               disabled_features,
                               is_rtl_ui_test),
      is_popup_window_mode_(is_popup_window_mode),
      command_updater_(nullptr),
      location_bar_(&command_updater_, &location_bar_model_) {}

void OmniboxViewViewsTest::SetAndEmphasizeText(const std::string& new_text,
                                               bool accept_input) {
  omnibox_view()->ResetEmphasisTestState();
  omnibox_view()->SetUserText(base::ASCIIToUTF16(new_text));
  if (accept_input) {
    // We don't need to actually navigate in this case (and doing so in a test
    // would be difficult); it's sufficient to mark input as "no longer in
    // progress", and the edit model will assume the current text is a URL.
    omnibox_controller()->edit_model()->SetInputInProgress(false);
  }
  omnibox_view()->EmphasizeURLComponents();
}

void OmniboxViewViewsTest::SetUp() {
  ChromeViewsTestBase::SetUp();

  // We need the signin client initialized with a TestURLLoaderFactory.
  TestingProfile::Builder profile_builder;
  profile_builder.AddTestingFactory(
      ChromeSigninClientFactory::GetInstance(),
      base::BindRepeating(&BuildChromeSigninClientWithURLLoader,
                          &test_url_loader_factory_));
  profile_ = profile_builder.Build();
  location_bar_.set_profile(profile_.get());

  util_ = std::make_unique<TemplateURLServiceFactoryTestUtil>(profile_.get());

  // We need a widget so OmniboxView can be correctly focused and unfocused.
  widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget_->Show();

  AutocompleteClassifierFactory::GetInstance()->SetTestingFactoryAndUse(
      profile_.get(),
      base::BindRepeating(&AutocompleteClassifierFactory::BuildInstanceFor));

  // Create the controller and the view and wire them together.
  auto omnibox_client = std::make_unique<ChromeOmniboxClient>(
      &location_bar_, nullptr, profile());
  omnibox_controller_ =
      std::make_unique<OmniboxController>(std::move(omnibox_client));
  auto omnibox_view = std::make_unique<TestingOmniboxView>(
      is_popup_window_mode_, omnibox_controller_.get());

  omnibox_view->Init();
  omnibox_view_ = widget_->SetContentsView(std::move(omnibox_view));
}

void OmniboxViewViewsTest::TearDown() {
  // Clean ourselves up as the text input client.
  if (omnibox_view_->GetInputMethod()) {
    omnibox_view_->GetInputMethod()->DetachTextInputClient(omnibox_view_);
  }

  // Clear references to the omnibox view which would otherwise become dangling
  // when the view is destroyed. Then explicitly delete the omnibox view to
  // ensure it (owned by `widget_`) is destroyed before the omnibox controller
  // (a member variable), since it holds a raw_ptr to the omnibox controller.
  location_bar()->set_omnibox_view(nullptr);
  omnibox_view_ = nullptr;
  widget_.reset();
  omnibox_controller_.reset();

  util_.reset();
  location_bar()->set_profile(nullptr);
  profile_.reset();

  ChromeViewsTestBase::TearDown();
}

class OmniboxViewViewsTestIsPopupWindowMode : public OmniboxViewViewsTest {
 public:
  OmniboxViewViewsTestIsPopupWindowMode()
      : OmniboxViewViewsTest(/* enabled_features */ {},
                             /* disabled_features */ {},
                             /* is_rtl_ui_test */ false,
                             /* is_popup_window_mode */ true) {}
};

// Actual tests ---------------------------------------------------------------

// Checks that a single change of the text in the omnibox invokes
// only one call to OmniboxViewViews::UpdatePopup().
TEST_F(OmniboxViewViewsTest, UpdatePopupCall) {
  ui::KeyEvent char_event(ui::EventType::kKeyPressed, ui::VKEY_A,
                          ui::DomCode::US_A, 0, ui::DomKey::FromCharacter('a'),
                          ui::EventTimeForNow());
  omnibox_textfield()->InsertChar(char_event);
  omnibox_view()->CheckUpdatePopupCallInfo(1, u"a", Range(1));

  char_event =
      ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_B, ui::DomCode::US_B, 0,
                   ui::DomKey::FromCharacter('b'), ui::EventTimeForNow());
  omnibox_textfield()->InsertChar(char_event);
  omnibox_view()->CheckUpdatePopupCallInfo(2, u"ab", Range(2));

  ui::KeyEvent pressed(ui::EventType::kKeyPressed, ui::VKEY_BACK, 0);
  omnibox_textfield()->OnKeyEvent(&pressed);
  omnibox_view()->CheckUpdatePopupCallInfo(3, u"a", Range(1));
}

TEST_F(OmniboxViewViewsTest, AiModeSpaceDoesNotActivate) {
  omnibox_view()->set_aim_page_action_icon_has_fake_focus(true);
  ASSERT_TRUE(omnibox_view()->aim_page_action_icon_has_fake_focus());

  ui::KeyEvent space_pressed(
      ui::EventType::kKeyPressed, ui::VKEY_SPACE, ui::DomCode::SPACE, 0,
      ui::DomKey::FromCharacter(' '), ui::EventTimeForNow());
  omnibox_textfield()->OnKeyEvent(&space_pressed);

  EXPECT_FALSE(space_pressed.handled());
  EXPECT_FALSE(omnibox_view()->aim_page_action_icon_has_fake_focus());

  // Simulate the fallthrough insertion since `OnKeyEvent` might not do it in
  // unit tests.
  omnibox_textfield()->InsertChar(space_pressed);
  omnibox_view()->CheckUpdatePopupCallInfo(1, u" ", Range(1));
}

// Test that text cursor is shown in the omnibox after entering any single
// character in NTP 'Search box'. Test for crbug.com/41305472.
TEST_F(OmniboxViewViewsTest, EditTextfield) {
  omnibox_textfield()->SetCursorEnabled(false);
  ui::KeyEvent char_event(ui::EventType::kKeyPressed, ui::VKEY_A,
                          ui::DomCode::US_A, 0, ui::DomKey::FromCharacter('a'),
                          ui::EventTimeForNow());
  omnibox_textfield()->InsertChar(char_event);
  EXPECT_TRUE(IsCursorEnabled());
}

// Test that the scheduled text edit command is cleared when Textfield receives
// a key press event. This ensures that the scheduled text edit command property
// is always in the correct state. Test for http://crbug.com/41255127.
TEST_F(OmniboxViewViewsTest, ScheduledTextEditCommand) {
  omnibox_textfield()->SetTextEditCommandForNextKeyEvent(
      ui::TextEditCommand::MOVE_UP);
  EXPECT_EQ(ui::TextEditCommand::MOVE_UP,
            GetTextfieldTestApi().scheduled_text_edit_command());

  ui::KeyEvent up_pressed(ui::EventType::kKeyPressed, ui::VKEY_UP, 0);
  omnibox_textfield()->OnKeyEvent(&up_pressed);
  EXPECT_EQ(ui::TextEditCommand::INVALID_COMMAND,
            GetTextfieldTestApi().scheduled_text_edit_command());
}

// Test that Shift+Up and Shift+Down are not captured and let selection mode
// take over. Test for crbug.com/41401511 and crbug.com/40596677.
TEST_F(OmniboxViewViewsTest, SelectWithShift_863543) {
  location_bar_model()->set_url(GURL("http://www.example.com/?query=1"));
  const std::u16string text = u"http://www.example.com/?query=1";
  omnibox_view()->SetWindowTextAndCaretPos(text, 23U, false, false);

  ui::KeyEvent shift_up_pressed(ui::EventType::kKeyPressed, ui::VKEY_UP,
                                ui::EF_SHIFT_DOWN);
  omnibox_textfield()->OnKeyEvent(&shift_up_pressed);

  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(23U, selection.start());
  EXPECT_EQ(0U, selection.end());
  omnibox_view()->CheckUpdatePopupNotCalled();

  omnibox_view()->SetWindowTextAndCaretPos(text, 18U, false, false);

  ui::KeyEvent shift_down_pressed(ui::EventType::kKeyPressed, ui::VKEY_DOWN,
                                  ui::EF_SHIFT_DOWN);
  omnibox_textfield()->OnKeyEvent(&shift_down_pressed);

  selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(18U, selection.start());
  EXPECT_EQ(31U, selection.end());
  omnibox_view()->CheckUpdatePopupNotCalled();
}

TEST_F(OmniboxViewViewsTest, OnBlur) {
  // Make the Omnibox very narrow (so it couldn't fit the whole string).
  int kOmniboxWidth = 60;
  gfx::RenderText* render_text = omnibox_view()->GetRenderText();
  render_text->SetDisplayRect(gfx::Rect(0, 0, kOmniboxWidth, 10));
  render_text->SetHorizontalAlignment(gfx::ALIGN_LEFT);

  // (In this example, uppercase Latin letters represent Hebrew letters.)
  // The string |kContentsRtl| is equivalent to:
  //     RA.QWM/0123/abcd
  // This is displayed as:
  //     0123/MWQ.AR/abcd
  // Enter focused mode, where the text should *not* be elided, and we expect
  // SetWindowTextAndCaretPos to scroll such that the start of the string is
  // on-screen. Because the domain is RTL, this scrolls to an offset greater
  // than 0.
  omnibox_textfield()->OnFocus();
  static constexpr std::u16string_view kContentsRtl =
      u"\x05e8\x05e2.\x05e7\x05d5\x05dd/0123/abcd";
  omnibox_view()->SetWindowTextAndCaretPos(std::u16string(kContentsRtl), 0,
                                           false, false);
  EXPECT_EQ(gfx::NO_ELIDE, render_text->elide_behavior());

  // TODO(crbug.com/40699469): this assertion fails because
  // EmphasizeURLComponents() sets the textfield's directionality to
  // DIRECTIONALITY_AS_URL. This should be either fixed or the assertion
  // removed.
  //
  // NOTE: Technically (depending on the font), this expectation could fail if
  // the entire domain fits in 60 pixels. However, 60px is so small it should
  // never happen with any font.
  // EXPECT_GT(0, render_text->GetUpdatedDisplayOffset().x());

  omnibox_view()->SelectAll(false);
  EXPECT_TRUE(omnibox_view()->IsSelectAll());

  // Now enter blurred mode, where the text should be elided to 60px. This means
  // the string itself is truncated. Scrolling would therefore mean the text is
  // off-screen. Ensure that the horizontal scrolling has been reset to 0.
  omnibox_textfield()->OnBlur();
  EXPECT_EQ(gfx::ELIDE_TAIL, render_text->elide_behavior());
  EXPECT_EQ(0, render_text->GetUpdatedDisplayOffset().x());
  EXPECT_FALSE(omnibox_view()->IsSelectAll());
}

// Verifies that crbug.com/417895268 does not regress.
TEST_F(OmniboxViewViewsTest, EmojiPickerInsertion) {
  omnibox_view()->SetFocus(/*is_user_initiated=*/true);

  // Set "ab|c", where | is the caret position.
  omnibox_textfield()->InsertText(
      u"abc", OmniboxViewViews::InsertTextCursorBehavior::kMoveCursorAfterText);
  omnibox_textfield()->Scroll({2});
  {
    gfx::Range selection = omnibox_view()->GetSelectionBounds();
    EXPECT_EQ(2u, selection.start());
    EXPECT_EQ(2u, selection.end());
    EXPECT_EQ(2u, omnibox_view()->GetCursorPosition());
  }

  // Emulation of Emoji picker. Because emoji picker has the focus,
  // omnibox looses it.
  omnibox_textfield()->OnBlur();
  {
    gfx::Range selection = omnibox_view()->GetSelectionBounds();
    EXPECT_EQ(2u, selection.start());
    EXPECT_EQ(2u, selection.end());
    EXPECT_EQ(2u, omnibox_view()->GetCursorPosition());
  }

  // Then, insertion of an emoji. Uses 0x1F600 (smile mark) as an example.
  omnibox_textfield()->InsertText(
      u"\xD83D\xDE00",
      OmniboxViewViews::InsertTextCursorBehavior::kMoveCursorAfterText);

  // Now, emoji picker closes, and so omnibox will be re-focused.
  omnibox_textfield()->OnFocus();

  // Verify the result. Emoji is inserted between 'b' and 'c', then
  // the caret is placed between the emoji and 'c'.
  EXPECT_EQ(
      u"ab"
      u"\xD83D\xDE00"
      u"c",
      omnibox_view()->GetText());
  {
    gfx::Range selection = omnibox_view()->GetSelectionBounds();
    EXPECT_EQ(4u, selection.start());
    EXPECT_EQ(4u, selection.end());
    EXPECT_EQ(4u, omnibox_view()->GetCursorPosition());
  }
}

// Verifies that https://crbug.com/40402896 doesn't regress.
TEST_F(OmniboxViewViewsTest,
       RendererInitiatedFocusSelectsAllWhenStartingBlurred) {
  location_bar_model()->set_url(GURL("about:blank"));
  omnibox_controller()->edit_model()->ResetDisplayTexts();
  omnibox_view()->RevertAll();

  // Simulate a renderer-initated focus event. Expect that everything is
  // selected now.
  omnibox_view()->SetFocus(/*is_user_initiated=*/false);
  EXPECT_TRUE(omnibox_view()->IsSelectAll());
}

// Verifies that https://crbug.com/40610912 doesn't regress.
TEST_F(OmniboxViewViewsTest,
       RendererInitiatedFocusPreservesCursorWhenStartingFocused) {
  // Simulate the user focusing the omnibox and typing something. This is just
  // the test setup, not the actual focus event we are testing.
  omnibox_view()->SetFocus(/*is_user_initiated*/ true);
  omnibox_view()->SetTextAndSelectedRange(u"user text", gfx::Range(9, 9));
  ASSERT_FALSE(omnibox_view()->IsSelectAll());
  ASSERT_TRUE(omnibox_view()->GetSelectionAtEnd());

  // Simulate a renderer-initated focus event. Expect the cursor position to be
  // preserved, and that the omnibox did not select-all the text.
  omnibox_view()->SetFocus(/*is_user_initiated=*/false);
  EXPECT_FALSE(omnibox_view()->IsSelectAll());
  EXPECT_TRUE(omnibox_view()->GetSelectionAtEnd());
}

TEST_F(OmniboxViewViewsTest, Emphasis) {
  constexpr struct {
    const char* input;
    bool expected_base_text_emphasized;
    Range expected_emphasis_range;
    Range expected_scheme_range;
  } test_cases[] = {
      {"data:text/html,Hello%20World", false, Range(0, 4), Range(0, 4)},
      {"http://www.example.com/path/file.htm", false, Range(7, 22),
       Range(0, 4)},
      {"https://www.example.com/path/file.htm", false, Range(8, 23),
       Range(0, 5)},
      {"chrome-extension://ldfbacdbackkjhclmhnjabngnppnkagl", false,
       Range::InvalidRange(), Range(0, 16)},
      {"nosuchscheme://opaque/string", true, Range::InvalidRange(),
       Range(0, 12)},
      {"nosuchscheme:opaquestring", true, Range::InvalidRange(), Range(0, 12)},
      {"host.com/path/file", false, Range(0, 8), Range::InvalidRange()},
      {"This is plain text", true, Range::InvalidRange(),
       Range::InvalidRange()},
  };

  for (const auto& test_case : test_cases) {
    SCOPED_TRACE(test_case.input);

    SetAndEmphasizeText(test_case.input, false);
    EXPECT_EQ(test_case.expected_base_text_emphasized,
              omnibox_view()->base_text_emphasis());
    EXPECT_EQ(test_case.expected_emphasis_range,
              omnibox_view()->emphasis_range());
    EXPECT_FALSE(omnibox_view()->scheme_range().IsValid());

    if (test_case.expected_scheme_range.IsValid()) {
      SetAndEmphasizeText(test_case.input, true);
      EXPECT_EQ(test_case.expected_base_text_emphasized,
                omnibox_view()->base_text_emphasis());
      EXPECT_EQ(test_case.expected_emphasis_range,
                omnibox_view()->emphasis_range());
      EXPECT_EQ(test_case.expected_scheme_range,
                omnibox_view()->scheme_range());
    }
  }
}

TEST_F(OmniboxViewViewsTest, RevertOnBlur) {
  location_bar_model()->set_url(GURL("https://example.com/"));
  omnibox_controller()->edit_model()->ResetDisplayTexts();
  omnibox_view()->RevertAll();

  EXPECT_EQ(u"https://example.com/", omnibox_view()->GetText());
  EXPECT_FALSE(omnibox_controller()->edit_model()->user_input_in_progress());

  // Set the view text without updating the model's user text. This usually
  // occurs when the omnibox unapplies Steady State Elisions to temporarily show
  // the full URL to the user.
  omnibox_view()->SetWindowTextAndCaretPos(u"view text", 0, false, false);
  EXPECT_EQ(u"view text", omnibox_view()->GetText());
  EXPECT_FALSE(omnibox_controller()->edit_model()->user_input_in_progress());

  // Expect that on blur, we revert to the original text and are not in user
  // input mode.
  omnibox_textfield()->OnBlur();
  EXPECT_EQ(u"https://example.com/", omnibox_view()->GetText());
  EXPECT_FALSE(omnibox_controller()->edit_model()->user_input_in_progress());

  // Now set user text, which is reflected into the model as well.
  omnibox_view()->SetUserText(u"user text");
  EXPECT_EQ(u"user text", omnibox_view()->GetText());
  EXPECT_TRUE(omnibox_controller()->edit_model()->user_input_in_progress());

  // Expect that on blur, if the text has been edited, stay in user input mode.
  omnibox_textfield()->OnBlur();
  EXPECT_EQ(u"user text", omnibox_view()->GetText());
  EXPECT_TRUE(omnibox_controller()->edit_model()->user_input_in_progress());
}

TEST_F(OmniboxViewViewsTest, RevertOnEscape) {
  location_bar_model()->set_url(GURL("https://permanent-text.com/"));
  omnibox_controller()->edit_model()->ResetDisplayTexts();
  omnibox_view()->RevertAll();

  EXPECT_EQ(u"https://permanent-text.com/", omnibox_view()->GetText());
  EXPECT_FALSE(omnibox_controller()->edit_model()->user_input_in_progress());

  omnibox_view()->SetUserText(u"user text");
  EXPECT_EQ(u"user text", omnibox_view()->GetText());
  EXPECT_TRUE(omnibox_controller()->edit_model()->user_input_in_progress());

  // Expect that on Escape, the text is reverted to the permanent URL.
  ui::KeyEvent escape(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE, 0);
  omnibox_textfield()->OnKeyEvent(&escape);

  EXPECT_EQ(u"https://permanent-text.com/", omnibox_view()->GetText());
  EXPECT_FALSE(omnibox_controller()->edit_model()->user_input_in_progress());
}

TEST_F(OmniboxViewViewsTest, AccessibleTextSelectBoundTest) {
  ui::AXNodeData data;
  gfx::Range range(4, 10);

  omnibox_view()->SetTextAndSelectedRange(u"AccessibleTextSelectBoundTest",
                                          range);
  omnibox_view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetIntAttribute(ax::mojom::IntAttribute::kTextSelStart), 4);
  EXPECT_EQ(data.GetIntAttribute(ax::mojom::IntAttribute::kTextSelEnd), 10);

  omnibox_view()->SetUserText(u"Hello there", false);
  data = ui::AXNodeData();
  omnibox_view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetIntAttribute(ax::mojom::IntAttribute::kTextSelStart), 11);
  EXPECT_EQ(data.GetIntAttribute(ax::mojom::IntAttribute::kTextSelEnd), 11);

  omnibox_view()->RevertAll();
  data = ui::AXNodeData();
  omnibox_view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetIntAttribute(ax::mojom::IntAttribute::kTextSelStart), 0);
  EXPECT_EQ(data.GetIntAttribute(ax::mojom::IntAttribute::kTextSelEnd), 0);

  omnibox_view()->SetUserText(u"Testing selectAll", false);
  omnibox_view()->SelectAll(false);
  data = ui::AXNodeData();
  omnibox_view()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.GetIntAttribute(ax::mojom::IntAttribute::kTextSelStart), 0);
  EXPECT_EQ(data.GetIntAttribute(ax::mojom::IntAttribute::kTextSelEnd), 17);
}

TEST_F(OmniboxViewViewsTest, ShiftEscapeDoesNotSkipDefaultProcessing) {
  ui::KeyEvent shiftEscape(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE,
                           ui::EF_SHIFT_DOWN);
  EXPECT_EQ(omnibox_view()->SkipDefaultKeyEventProcessing(shiftEscape), false);
}

TEST_F(OmniboxViewViewsTest, EscapeSkipsDefaultProcessing) {
  ui::KeyEvent escape(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE, 0);
  EXPECT_EQ(omnibox_view()->SkipDefaultKeyEventProcessing(escape), true);
}

TEST_F(OmniboxViewViewsTest, BackspaceExitsKeywordMode) {
  omnibox_view()->SetUserText(u"user text");
  omnibox_controller()->edit_model()->EnterKeywordModeForDefaultSearchProvider(
      OmniboxEventProto::KEYBOARD_SHORTCUT);

  ASSERT_EQ(u"user text", omnibox_view()->GetText());
  ASSERT_TRUE(omnibox_view()->IsSelectAll());
  ASSERT_FALSE(omnibox_controller()->edit_model()->keyword().empty());

  // First backspace should clear the user text but not exit keyword mode.
  ui::KeyEvent backspace(ui::EventType::kKeyPressed, ui::VKEY_BACK, 0);
  omnibox_textfield()->OnKeyEvent(&backspace);
  EXPECT_TRUE(omnibox_view()->GetText().empty());
  EXPECT_FALSE(omnibox_controller()->edit_model()->keyword().empty());

  // Second backspace should exit keyword mode.
  omnibox_textfield()->OnKeyEvent(&backspace);
  EXPECT_TRUE(omnibox_view()->GetText().empty());
  EXPECT_TRUE(omnibox_controller()->edit_model()->keyword().empty());
}

TEST_F(OmniboxViewViewsTest, BlurNeverExitsKeywordMode) {
  location_bar_model()->set_url(GURL());
  omnibox_controller()->edit_model()->ResetDisplayTexts();
  omnibox_view()->RevertAll();

  // Enter keyword mode, but with no user text.
  omnibox_controller()->edit_model()->EnterKeywordModeForDefaultSearchProvider(
      OmniboxEventProto::KEYBOARD_SHORTCUT);
  EXPECT_TRUE(omnibox_view()->GetText().empty());
  EXPECT_FALSE(omnibox_controller()->edit_model()->keyword().empty());

  // Expect that on blur, stay in keyword mode.
  omnibox_textfield()->OnBlur();
  EXPECT_TRUE(omnibox_view()->GetText().empty());
  EXPECT_FALSE(omnibox_controller()->edit_model()->keyword().empty());
}

TEST_F(OmniboxViewViewsTest, PasteAndGoToUrlOrSearchCommand) {
  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  ui::ClipboardBuffer clipboard_buffer = ui::ClipboardBuffer::kCopyPaste;
  command_updater()->UpdateCommandEnabled(IDC_OPEN_CURRENT_URL, true);

  // Test command is disabled for an empty clipboard.
  clipboard->Clear(clipboard_buffer);
  EXPECT_FALSE(omnibox_view()->IsCommandIdEnabled(IDC_PASTE_AND_GO));

  // Test input that's a valid URL.
  std::u16string expected_text =
#if BUILDFLAG(IS_MAC)
      u"Pa&ste and Go to https://test.com";
#else
      u"Pa&ste and go to https://test.com";
#endif
  ui::ScopedClipboardWriter(clipboard_buffer).WriteText(u"https://test.com/");
  omnibox_view()->SetClipboardTextForTesting(u"https://test.com/");
  std::u16string returned_text =
      omnibox_view()->GetLabelForCommandId(IDC_PASTE_AND_GO);
  EXPECT_TRUE(omnibox_view()->IsCommandIdEnabled(IDC_PASTE_AND_GO));
  EXPECT_EQ(expected_text, returned_text);

  // Test input that's URL-like. (crbug.com/41468594).
  expected_text =
#if BUILDFLAG(IS_MAC)
      u"Pa&ste and Go to test.com";
#else
      u"Pa&ste and go to test.com";
#endif
  ui::ScopedClipboardWriter(clipboard_buffer).WriteText(u"test.com");
  omnibox_view()->SetClipboardTextForTesting(u"test.com");
  returned_text = omnibox_view()->GetLabelForCommandId(IDC_PASTE_AND_GO);
  EXPECT_TRUE(omnibox_view()->IsCommandIdEnabled(IDC_PASTE_AND_GO));
  EXPECT_EQ(expected_text, returned_text);

  // Test input that's search-like.
  expected_text =
#if BUILDFLAG(IS_MAC)
      u"Pa&ste and Search for \x201Cthis is a test sentence\x201D";
#else
      u"Pa&ste and search for \x201Cthis is a test sentence\x201D";
#endif
  ui::ScopedClipboardWriter(clipboard_buffer)
      .WriteText(u"this is a test sentence");
  omnibox_view()->SetClipboardTextForTesting(u"this is a test sentence");
  returned_text = omnibox_view()->GetLabelForCommandId(IDC_PASTE_AND_GO);
  EXPECT_TRUE(omnibox_view()->IsCommandIdEnabled(IDC_PASTE_AND_GO));
  EXPECT_EQ(expected_text, returned_text);
}

TEST_F(OmniboxViewViewsTest, SelectAllCommand) {
  omnibox_view()->SetUserText(u"user text");
  EXPECT_TRUE(omnibox_view()->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll)));

  omnibox_view()->ExecuteCommand(
      std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll), 0);
  EXPECT_TRUE(omnibox_view()->IsSelectAll());
  // Test command is disabled if text is already all selected.
  EXPECT_FALSE(omnibox_view()->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kSelectAll)));
}

// Verifies |OmniboxEditModel::State::needs_revert_and_select_all|, and verifies
// a recent regression in this logic (see https://crbug.com/41436341).
TEST_F(OmniboxViewViewsTest, SelectAllOnReactivateTabAfterDeleteAll) {
  location_bar()->set_omnibox_view(omnibox_view());

  auto web_contents1 =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);

  // Simulate a new tab with "about:blank".
  const GURL url_1("about:blank/");
  location_bar_model()->set_url(url_1);
  omnibox_controller()->edit_model()->ResetDisplayTexts();
  omnibox_view()->RevertAll();
  omnibox_view()->SaveStateToTab(web_contents1.get());

  // Simulate creating another tab at "chrome://history". The second url should
  // be longer than the first (to trigger the bug).
  auto web_contents2 =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  const GURL url_2("chrome://history/");
  EXPECT_GT(url_2.spec().size(), url_1.spec().size());
  // Notice the url is set before ResetDisplayTexts(), this matches what
  // actually happens in code.
  location_bar_model()->set_url(url_2);
  omnibox_controller()->edit_model()->ResetDisplayTexts();
  omnibox_view()->RevertAll();

  // Delete all the text.
  omnibox_view()->SetUserText(std::u16string());
  EXPECT_TRUE(omnibox_controller()->edit_model()->user_input_in_progress());

  // Switch back to the first url.
  location_bar_model()->set_url(url_1);
  omnibox_view()->SaveStateToTab(web_contents2.get());
  omnibox_view()->OnTabChanged(web_contents1.get());

  // Switch back to the second url. Even though the text was deleted earlier,
  // the previous text (|url_2|) should be restored *and* all the text selected.
  location_bar_model()->set_url(url_2);
  omnibox_view()->SaveStateToTab(web_contents1.get());
  omnibox_view()->OnTabChanged(web_contents2.get());
  EXPECT_EQ(url_2, GURL(base::UTF16ToUTF8(omnibox_view()->GetText())));
  EXPECT_TRUE(omnibox_view()->IsSelectAll());
}

// Regression test for b/592737697: verifies that OnTabChanged() does not UAF
// when an OmniboxTabHelper::Observer re-entrantly calls SaveStateToTab() during
// RestoreState() -> SetUserText() -> OnInputInProgress().
TEST_F(OmniboxViewViewsTest, OnTabChangedReentrantSaveStateToTab) {
  location_bar()->set_omnibox_view(omnibox_view());

  auto web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);
  OmniboxTabHelper::CreateForWebContents(web_contents.get(), profile());
  location_bar()->set_web_contents(web_contents.get());

  // Save a state with user input in progress and a non-trivial selection.
  const std::u16string kUserText =
      u"reentrant user text long enough to avoid SSO";
  omnibox_view()->SetUserText(kUserText);
  omnibox_view()->SetSelectedRange(gfx::Range(2, 10));
  omnibox_view()->SaveStateToTab(web_contents.get());

  // Clear the omnibox so OnTabChanged() transitions `user_input_in_progress_`
  // from false to true and notifies `OmniboxTabHelper::Observer`.
  omnibox_view()->RevertAll();
  ASSERT_FALSE(omnibox_controller()->edit_model()->user_input_in_progress());

  class ReentrantObserver : public OmniboxTabHelper::Observer {
   public:
    ReentrantObserver(OmniboxViewViews* view, content::WebContents* contents)
        : view_(view), contents_(contents) {}

    void OnOmniboxInputStateChanged() override {}
    void OnOmniboxInputInProgress(bool in_progress) override {
      if (in_progress && !triggered_) {
        triggered_ = true;
        // Re-entrantly replace the tab's saved OmniboxState while
        // OnTabChanged() -> RestoreState() -> SetUserText() is on the stack.
        view_->SaveStateToTab(contents_);
      }
    }
    void OnOmniboxFocusChanged(OmniboxFocusState state,
                               OmniboxFocusChangeReason reason) override {}
    void OnOmniboxPopupVisibilityChanged(bool popup_is_open) override {}

    bool triggered() const { return triggered_; }

   private:
    raw_ptr<OmniboxViewViews> view_;
    raw_ptr<content::WebContents> contents_;
    bool triggered_ = false;
  };

  auto* helper = OmniboxTabHelper::FromWebContents(web_contents.get());
  ASSERT_TRUE(helper);
  ReentrantObserver observer(omnibox_view(), web_contents.get());
  helper->AddObserver(&observer);

  omnibox_view()->OnTabChanged(web_contents.get());

  helper->RemoveObserver(&observer);
  location_bar()->set_web_contents(nullptr);

  EXPECT_TRUE(observer.triggered());
  EXPECT_EQ(kUserText, omnibox_view()->GetText());
  EXPECT_EQ(kUserText, omnibox_controller()->edit_model()->user_text());
  EXPECT_EQ(gfx::Range(2, 10), omnibox_view()->GetSelectedRange());
}

TEST_F(OmniboxViewViewsTest, SelectAllDuringMouseDown) {
  omnibox_textfield()->OnMousePressed(
      CreateMouseEvent(ui::EventType::kMousePressed, {0, 0}));
  omnibox_view()->SetUserText(u"abc");
  ui::KeyEvent event_a(ui::EventType::kKeyPressed, ui::VKEY_A, 0);
  EXPECT_FALSE(omnibox_view()->IsSelectAll());
  omnibox_textfield_view()->OnKeyPressed(event_a);
  // Normally SelectAll happens after OnMouseRelease. Verifying this happens
  // during OnKeyPress when the mouse is down.
  EXPECT_TRUE(omnibox_view()->IsSelectAll());
}

TEST_F(OmniboxViewViewsTest, SetWindowTextAndCaretPos) {
  // googl|e.com
  omnibox_view()->SetWindowTextAndCaretPos(u"google.com", 5, false, false);
  EXPECT_EQ(u"google.com", omnibox_view()->GetText());
  EXPECT_EQ(omnibox_view()->GetRenderText()->GetAllSelections(),
            (std::vector<Range>{{5, 5}}));
}

TEST_F(OmniboxViewViewsTest, OnInlineAutocompleteTextMaybeChanged) {
  // No selection, google.com|
  omnibox_view()->OnInlineAutocompleteTextMaybeChanged(u"google.com", u"");
  EXPECT_EQ(u"google.com", omnibox_view()->GetText());
  EXPECT_EQ(omnibox_view()->GetRenderText()->GetAllSelections(),
            (std::vector<Range>{{10, 10}}));

  // Single selection, gmai[l.com]
  omnibox_view()->OnInlineAutocompleteTextMaybeChanged(u"gmai", u"l.com");
  EXPECT_EQ(u"gmail.com", omnibox_view()->GetText());
  EXPECT_EQ(omnibox_view()->GetRenderText()->GetAllSelections(),
            (std::vector<Range>{{9, 4}}));
}

TEST_F(OmniboxViewViewsTest, RightAcceptsAdditionalText) {
  // In LTR text, Left moves the caret, so it shouldn't accept the additional
  // text.
  ShowAdditionalText(u"123", u"abc.com/123");
  ASSERT_EQ(base::i18n::LEFT_TO_RIGHT, omnibox_view()->GetTextDirection());
  PressKey(ui::VKEY_LEFT);
  EXPECT_EQ(u"123", omnibox_view()->GetText());
  EXPECT_EQ(Range(2), omnibox_view()->GetSelectedRange());

  ShowAdditionalText(u"123", u"abc.com/123");
  ASSERT_EQ(u"123", omnibox_view()->GetText());
  ASSERT_EQ(u"abc.com/123", omnibox_view()->additional_text());

  PressKey(ui::VKEY_RIGHT);
  EXPECT_EQ(u"abc.com/123", omnibox_view()->GetText());
  EXPECT_EQ(Range(11), omnibox_view()->GetSelectedRange());
  EXPECT_EQ(u"", omnibox_view()->additional_text());
  EXPECT_EQ(u"abc.com/123", omnibox_view()->model()->user_text());
  EXPECT_FALSE(omnibox_view()->model()->has_temporary_text());
}

TEST_F(OmniboxViewViewsTest, EndAcceptsAdditionalText) {
  ShowAdditionalText(u"123", u"abc.com/123");
  ASSERT_EQ(u"123", omnibox_view()->GetText());
  omnibox_view()->CheckUpdatePopupCallInfo(1, u"123", Range(3));

  PressKey(ui::VKEY_END);
  EXPECT_EQ(u"abc.com/123", omnibox_view()->GetText());
  EXPECT_EQ(Range(11), omnibox_view()->GetSelectedRange());
  EXPECT_EQ(u"", omnibox_view()->additional_text());
  EXPECT_EQ(u"abc.com/123", omnibox_view()->model()->user_text());
  // Accepting the additional text doesn't update the popup.
  omnibox_view()->CheckUpdatePopupCallInfo(1, u"123", Range(3));
}

TEST_F(OmniboxViewViewsTest, RightAndEndIgnoreAdditionalTextUnlessCaretAtEnd) {
  // Caret isn't at the end: Right and End move it.
  ShowAdditionalText(u"123", u"abc.com/123");
  omnibox_textfield()->SetSelectedRange(Range(1));
  PressKey(ui::VKEY_RIGHT);
  EXPECT_EQ(u"123", omnibox_view()->GetText());
  EXPECT_EQ(Range(2), omnibox_view()->GetSelectedRange());
  PressKey(ui::VKEY_END);
  EXPECT_EQ(u"123", omnibox_view()->GetText());
  EXPECT_EQ(Range(3), omnibox_view()->GetSelectedRange());

  // Text is selected: Right and End collapse the selection.
  ShowAdditionalText(u"123", u"abc.com/123");
  omnibox_view()->SelectAll(false);
  PressKey(ui::VKEY_RIGHT);
  EXPECT_EQ(u"123", omnibox_view()->GetText());
  EXPECT_EQ(Range(3), omnibox_view()->GetSelectedRange());

  ShowAdditionalText(u"123", u"abc.com/123");
  omnibox_view()->SelectAll(false);
  PressKey(ui::VKEY_END);
  EXPECT_EQ(u"123", omnibox_view()->GetText());
  EXPECT_EQ(Range(3), omnibox_view()->GetSelectedRange());
}

TEST_F(OmniboxViewViewsTest, RightAndEndWithModifiersIgnoreAdditionalText) {
  for (ui::KeyboardCode key_code : {ui::VKEY_RIGHT, ui::VKEY_END}) {
    for (int flags : {ui::EF_SHIFT_DOWN, ui::EF_CONTROL_DOWN, ui::EF_ALT_DOWN,
                      ui::EF_COMMAND_DOWN}) {
      SCOPED_TRACE(testing::Message()
                   << "key_code: " << key_code << ", flags: " << flags);
      ShowAdditionalText(u"123", u"abc.com/123");
      PressKey(key_code, flags);
      EXPECT_EQ(u"123", omnibox_view()->GetText());
      EXPECT_EQ(u"123", omnibox_view()->model()->user_text());
    }
  }
}

TEST_F(OmniboxViewViewsTest,
       RightAcceptsInlineAutocompletionNotAdditionalText) {
  // '123[ 456] - abc.com/123'
  ShowAdditionalText(u"123", u"abc.com/123", u" 456");
  ASSERT_EQ(u"123 456", omnibox_view()->GetText());

  PressKey(ui::VKEY_RIGHT);
  EXPECT_EQ(u"123 456", omnibox_view()->GetText());
  EXPECT_EQ(Range(7), omnibox_view()->GetSelectedRange());
  EXPECT_EQ(u"123 456", omnibox_view()->model()->user_text());
}

TEST_F(OmniboxViewViewsTest, RightAndEndWithoutAdditionalText) {
  ShowAdditionalText(u"123", u"");
  PressKey(ui::VKEY_RIGHT);
  EXPECT_EQ(u"123", omnibox_view()->GetText());
  PressKey(ui::VKEY_END);
  EXPECT_EQ(u"123", omnibox_view()->GetText());
  EXPECT_EQ(u"123", omnibox_view()->model()->user_text());
}

// In RTL text, End and Left (which would do nothing at the end) should accept
// the additional text, but Right (which moves the caret) shouldn't.
TEST_F(OmniboxViewViewsTest, EndAndLeftAcceptAdditionalTextInRtlText) {
  ShowAdditionalText(u"\u05e9\u05dc\u05d5\u05dd", u"abc.com/123");
  ASSERT_EQ(base::i18n::RIGHT_TO_LEFT, omnibox_view()->GetTextDirection());
  PressKey(ui::VKEY_RIGHT);
  EXPECT_EQ(u"\u05e9\u05dc\u05d5\u05dd", omnibox_view()->GetText());

  ShowAdditionalText(u"\u05e9\u05dc\u05d5\u05dd", u"abc.com/123");
  PressKey(ui::VKEY_LEFT);
  EXPECT_EQ(u"abc.com/123", omnibox_view()->GetText());

  ShowAdditionalText(u"\u05e9\u05dc\u05d5\u05dd", u"abc.com/123");
  PressKey(ui::VKEY_END);
  EXPECT_EQ(u"abc.com/123", omnibox_view()->GetText());
}

TEST_F(OmniboxViewViewsTest, OverflowingAutocompleteText) {
  // Make the Omnibox narrow so it can't fit the entire string (~650px), but
  // wide enough to fit the user text (~65px).
  int kOmniboxWidth = 100;
  gfx::RenderText* render_text = omnibox_view()->GetRenderText();
  render_text->SetDisplayRect(gfx::Rect(0, 0, kOmniboxWidth, 10));

  omnibox_textfield()->OnFocus();
  omnibox_view()->OnInlineAutocompleteTextMaybeChanged(
      u"user text.",
      u" Followed by very long autocompleted text that is unlikely to fit in "
      u"|kOmniboxWidth|");

  // NOTE: Technically (depending on the font), this expectation could fail if
  // 'user text' doesn't fit in 100px or the entire string fits in 100px.
  EXPECT_EQ(render_text->GetUpdatedDisplayOffset().x(), 0);
  EXPECT_FALSE(omnibox_view()->IsSelectAll());

  // On blur, the display should remain to the start of the text.
  omnibox_textfield()->OnBlur();
  EXPECT_EQ(render_text->GetUpdatedDisplayOffset().x(), 0);
  EXPECT_FALSE(omnibox_view()->IsSelectAll());
}

TEST_F(OmniboxViewViewsTest, SchemeStrikethrough) {
  constexpr gfx::Range kSchemeRange(0, 5);
  location_bar_model()->set_url(GURL("https://test.com/"));
  omnibox_controller()->edit_model()->ResetDisplayTexts();
  omnibox_view()->ResetStyles();

  // Strikethrough should not be keyed off the security state.
  location_bar_model()->set_security_level(security_state::DANGEROUS);
  omnibox_view()->RevertAll();
  auto style = omnibox_view()->GetLatestStyleForRange(kSchemeRange);
  EXPECT_FALSE(style.has_value());
  omnibox_view()->ResetStyles();

  // Rather, it should be keyed off the cert status.
  location_bar_model()->set_cert_status(net::CERT_STATUS_REVOKED);
  omnibox_view()->RevertAll();
  style = omnibox_view()->GetLatestStyleForRange(kSchemeRange);
  ASSERT_TRUE(style.has_value());
  EXPECT_EQ(style.value(), std::make_pair(gfx::TEXT_STYLE_STRIKE, true));
  omnibox_view()->ResetStyles();

  location_bar_model()->set_security_level(security_state::NONE);
  omnibox_view()->RevertAll();
  style = omnibox_view()->GetLatestStyleForRange(kSchemeRange);
  ASSERT_TRUE(style.has_value());
  EXPECT_EQ(style.value(), std::make_pair(gfx::TEXT_STYLE_STRIKE, true));
  omnibox_view()->ResetStyles();

  location_bar_model()->set_cert_status(0);
  omnibox_view()->RevertAll();
  style = omnibox_view()->GetLatestStyleForRange(kSchemeRange);
  EXPECT_FALSE(style.has_value());
}

#if BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)
TEST_F(OmniboxViewViewsTest,
       AccessibleTextOffsetsUpdatesAfterElideBehaviorChange) {
  EnableDeferredLoadingAccessibility();
  CHECK(omnibox_view()->GetViewAccessibility().is_initialized());

  // Make the Omnibox very narrow (so it couldn't fit the whole string).
  int kOmniboxWidth = 60;
  gfx::RenderText* render_text = omnibox_view()->GetRenderText();
  render_text->SetDisplayRect(gfx::Rect(0, 0, kOmniboxWidth, 10));
  render_text->SetHorizontalAlignment(gfx::ALIGN_LEFT);

  const std::u16string text = u"http://www.example.com/?query=1";
  omnibox_view()->SetWindowTextAndCaretPos(text, 23U, false, false);

  EXPECT_EQ(gfx::ELIDE_TAIL, render_text->elide_behavior());
  ui::AXNodeData node_data;
  omnibox_view()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  std::vector<int32_t> expected_offsets = {
      0,  6,  10, 14, 21, 24, 29, 33, 42, 52, 52, 52, 52, 52, 52, 52,
      52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52, 52};
  EXPECT_EQ(node_data.GetIntListAttribute(
                ax::mojom::IntListAttribute::kCharacterOffsets),
            expected_offsets);

  omnibox_textfield()->OnFocus();

  EXPECT_EQ(gfx::NO_ELIDE, render_text->elide_behavior());
  ui::AXNodeData node_data_2;
  omnibox_view()->GetViewAccessibility().GetAccessibleNodeData(&node_data_2);
  std::vector<int32_t> expected_offsets_2 = {
      0,   6,   10,  14,  21,  24,  29,  33,  42,  51,  59,
      62,  68,  74,  80,  90,  97,  100, 107, 109, 115, 122,
      132, 137, 142, 149, 156, 162, 166, 172, 180, 188};
  EXPECT_EQ(node_data_2.GetIntListAttribute(
                ax::mojom::IntListAttribute::kCharacterOffsets),
            expected_offsets_2);
}
#endif  // BUILDFLAG(SUPPORTS_AX_TEXT_OFFSETS)

TEST_F(OmniboxViewViewsTest, InitialAccessibilityProperties) {
  ui::AXNodeData node_data;
  omnibox_view()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_EQ(node_data.role, ax::mojom::Role::kTextField);
  EXPECT_EQ(node_data.GetStringAttribute(ax::mojom::StringAttribute::kName),
            "Address and search bar");
  EXPECT_EQ(node_data.GetRestriction(), ax::mojom::Restriction::kNone);
  EXPECT_TRUE(node_data.HasState(ax::mojom::State::kEditable));
  EXPECT_TRUE(omnibox_view()->GetViewAccessibility().IsLeaf());
}

TEST_F(OmniboxViewViewsTestIsPopupWindowMode, InitialAccessibilityProperties) {
  ui::AXNodeData node_data;
  omnibox_view()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_EQ(node_data.role, ax::mojom::Role::kTextField);
  EXPECT_EQ(node_data.GetStringAttribute(ax::mojom::StringAttribute::kName),
            "Address and search bar");
  EXPECT_EQ(node_data.GetRestriction(), ax::mojom::Restriction::kReadOnly);
  EXPECT_TRUE(omnibox_view()->GetViewAccessibility().IsLeaf());
}

TEST_F(OmniboxViewViewsTest, AccessibleValue) {
  // Initial value should be empty.
  ui::AXNodeData node_data;
  omnibox_view()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_EQ(std::string(""),
            node_data.GetStringAttribute(ax::mojom::StringAttribute::kValue));

  // Set a value and check that it's reflected in the accessibility tree.
  omnibox_view()->SetWindowTextAndCaretPos(u"google.com", 5, false, false);
  EXPECT_EQ(u"google.com", omnibox_view()->GetText());
  node_data = ui::AXNodeData();
  omnibox_view()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_EQ("google.com",
            node_data.GetStringAttribute(ax::mojom::StringAttribute::kValue));

  // Set a user value and check that it's reflected in the accessibility tree.
  location_bar_model()->set_url(GURL("https://permanent-text.com/"));
  omnibox_controller()->edit_model()->ResetDisplayTexts();
  omnibox_view()->RevertAll();

  EXPECT_EQ(u"https://permanent-text.com/", omnibox_view()->GetText());
  EXPECT_FALSE(omnibox_controller()->edit_model()->user_input_in_progress());

  omnibox_view()->SetUserText(u"user text");
  EXPECT_EQ(u"user text", omnibox_view()->GetText());
  EXPECT_TRUE(omnibox_controller()->edit_model()->user_input_in_progress());
  node_data = ui::AXNodeData();
  omnibox_view()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_EQ("user text",
            node_data.GetStringAttribute(ax::mojom::StringAttribute::kValue));

  // Expect that on Escape, the text is reverted to the permanent URL.
  ui::KeyEvent escape(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE, 0);
  omnibox_textfield()->OnKeyEvent(&escape);

  node_data = ui::AXNodeData();
  omnibox_view()->GetViewAccessibility().GetAccessibleNodeData(&node_data);
  EXPECT_EQ("https://permanent-text.com/",
            node_data.GetStringAttribute(ax::mojom::StringAttribute::kValue));
}

class OmniboxViewViewsClipboardTest
    : public OmniboxViewViewsTest,
      public ::testing::WithParamInterface<ui::TextEditCommand> {
 public:
  void SetUp() override {
    OmniboxViewViewsTest::SetUp();

    location_bar_model()->set_url(GURL("https://test.com/"));
    omnibox_controller()->edit_model()->ResetDisplayTexts();
    omnibox_view()->RevertAll();
  }
};

TEST_P(OmniboxViewViewsClipboardTest, ClipboardCopyOrCutURL) {
  omnibox_view()->SelectAll(false);
  ASSERT_TRUE(omnibox_view()->IsSelectAll());

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  ui::ClipboardBuffer clipboard_buffer = ui::ClipboardBuffer::kCopyPaste;

  clipboard->Clear(clipboard_buffer);
  ui::TextEditCommand clipboard_command = GetParam();
  GetTextfieldTestApi().ExecuteTextEditCommand(clipboard_command);

  std::u16string expected_text;
  if (clipboard_command == ui::TextEditCommand::COPY) {
    expected_text = u"https://test.com/";
  }
  EXPECT_EQ(expected_text, omnibox_view()->GetText());

  // Make sure the plain text format is available, but the HTML one isn't.
  EXPECT_TRUE(ui::clipboard_test_util::IsFormatAvailable(
      clipboard, ui::ClipboardFormatType::PlainTextType(), clipboard_buffer,
      /* data_dst = */ nullptr));
  EXPECT_FALSE(ui::clipboard_test_util::IsFormatAvailable(
      clipboard, ui::ClipboardFormatType::HtmlType(), clipboard_buffer,
      /* data_dst = */ nullptr));

  // Windows clipboard only supports text URLs.
  // Mac clipboard not reporting URL format available for some reason.
  // crbug.com/41337043
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  EXPECT_TRUE(ui::clipboard_test_util::IsFormatAvailable(
      clipboard, ui::ClipboardFormatType::UrlType(), clipboard_buffer,
      /* data_dst = */ nullptr));
#endif

  std::string read_from_clipboard = ui::clipboard_test_util::ReadAsciiText(
      clipboard, clipboard_buffer, /* data_dst = */ nullptr);
  EXPECT_EQ("https://test.com/", read_from_clipboard);
}

TEST_P(OmniboxViewViewsClipboardTest, ClipboardCopyOrCutUserText) {
  omnibox_view()->SetUserText(u"user text");
  omnibox_view()->SelectAll(false);
  ASSERT_TRUE(omnibox_view()->IsSelectAll());

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  ui::ClipboardBuffer clipboard_buffer = ui::ClipboardBuffer::kCopyPaste;

  clipboard->Clear(clipboard_buffer);
  ui::TextEditCommand clipboard_command = GetParam();
  GetTextfieldTestApi().ExecuteTextEditCommand(clipboard_command);

  if (clipboard_command == ui::TextEditCommand::CUT) {
    EXPECT_EQ(std::u16string(), omnibox_view()->GetText());
  }

  // Make sure HTML format isn't written. See
  // BookmarkNodeData::WriteToClipboard() for details.
  EXPECT_TRUE(ui::clipboard_test_util::IsFormatAvailable(
      clipboard, ui::ClipboardFormatType::PlainTextType(), clipboard_buffer,
      /* data_dst = */ nullptr));
  EXPECT_FALSE(ui::clipboard_test_util::IsFormatAvailable(
      clipboard, ui::ClipboardFormatType::HtmlType(), clipboard_buffer,
      /* data_dst = */ nullptr));

  std::string read_from_clipboard = ui::clipboard_test_util::ReadAsciiText(
      clipboard, clipboard_buffer, /* data_dst = */ nullptr);
  EXPECT_EQ("user text", read_from_clipboard);
}

TEST_P(OmniboxViewViewsClipboardTest,
       EmitsOmniboxUrlCopiedEventOnFullUrlCopyOrCut) {
  int event_count = 0;
  auto subscription =
      ui::ElementTracker::GetElementTracker()
          ->AddCustomEventInAnyContextCallback(
              kOmniboxUrlCopiedEventId,
              base::BindRepeating(
                  [](int* count, ui::TrackedElement*) { ++(*count); },
                  &event_count));

  omnibox_view()->SelectAll(false);
  ASSERT_TRUE(omnibox_view()->IsSelectAll());

  GetTextfieldTestApi().ExecuteTextEditCommand(GetParam());
  EXPECT_EQ(event_count, 1);
}

TEST_P(OmniboxViewViewsClipboardTest,
       DoesNotEmitOmniboxUrlCopiedEventOnSearchQuery) {
  int event_count = 0;
  auto subscription =
      ui::ElementTracker::GetElementTracker()
          ->AddCustomEventInAnyContextCallback(
              kOmniboxUrlCopiedEventId,
              base::BindRepeating(
                  [](int* count, ui::TrackedElement*) { ++(*count); },
                  &event_count));

  omnibox_view()->SetUserText(u"chrome search query");
  omnibox_view()->SelectAll(false);
  ASSERT_TRUE(omnibox_view()->IsSelectAll());

  GetTextfieldTestApi().ExecuteTextEditCommand(GetParam());
  EXPECT_EQ(event_count, 0);
}

TEST_P(OmniboxViewViewsClipboardTest,
       DoesNotEmitOmniboxUrlCopiedEventOnPartialSelection) {
  int event_count = 0;
  auto subscription =
      ui::ElementTracker::GetElementTracker()
          ->AddCustomEventInAnyContextCallback(
              kOmniboxUrlCopiedEventId,
              base::BindRepeating(
                  [](int* count, ui::TrackedElement*) { ++(*count); },
                  &event_count));

  omnibox_view()->SetSelectedRange(gfx::Range(0, 5));
  ASSERT_FALSE(omnibox_view()->IsSelectAll());

  GetTextfieldTestApi().ExecuteTextEditCommand(GetParam());
  EXPECT_EQ(event_count, 0);
}

TEST_F(OmniboxViewViewsTest,
       DoesNotEmitOmniboxUrlCopiedEventOnSelectionClipboard) {
  location_bar_model()->set_url(GURL("https://test.com/"));
  omnibox_controller()->edit_model()->ResetDisplayTexts();
  omnibox_view()->RevertAll();

  int event_count = 0;
  auto subscription =
      ui::ElementTracker::GetElementTracker()
          ->AddCustomEventInAnyContextCallback(
              kOmniboxUrlCopiedEventId,
              base::BindRepeating(
                  [](int* count, ui::TrackedElement*) { ++(*count); },
                  &event_count));

  omnibox_view()->SelectAll(false);
  ASSERT_TRUE(omnibox_view()->IsSelectAll());
  omnibox_view()->UpdateSelectionClipboard();

  EXPECT_EQ(event_count, 0);
}

INSTANTIATE_TEST_SUITE_P(OmniboxViewViewsClipboardTest,
                         OmniboxViewViewsClipboardTest,
                         ::testing::Values(ui::TextEditCommand::COPY,
                                           ui::TextEditCommand::CUT));

class OmniboxViewViewsSteadyStateElisionsTest : public OmniboxViewViewsTest {
 public:
  OmniboxViewViewsSteadyStateElisionsTest() : OmniboxViewViewsTest({}, {}) {}

 protected:
  const int kCharacterWidth = 10;
  const GURL kFullUrl = GURL("https://www.example.com/");

  void SetUp() override {
    OmniboxViewViewsTest::SetUp();

    // Advance 5 seconds from epoch so the time is not considered null.
    clock_.Advance(base::Seconds(5));
    ui::SetEventTickClockForTesting(&clock_);

    location_bar_model()->set_url(kFullUrl);
    location_bar_model()->set_url_for_display(u"example.com");

    gfx::test::RenderTextTestApi render_text_test_api(
        omnibox_view()->GetRenderText());
    render_text_test_api.SetGlyphWidth(kCharacterWidth);

    omnibox_controller()->edit_model()->ResetDisplayTexts();
    omnibox_view()->RevertAll();
  }

  void TearDown() override {
    ui::SetEventTickClockForTesting(nullptr);
    OmniboxViewViewsTest::TearDown();
  }

  void BlurOmnibox() {
    ASSERT_TRUE(omnibox_view()->HasFocus());
    omnibox_view()->GetFocusManager()->ClearFocus();
    ASSERT_FALSE(omnibox_view()->HasFocus());
  }

  void ExpectFullUrlDisplayed() {
    EXPECT_EQ(base::UTF8ToUTF16(kFullUrl.spec()), omnibox_view()->GetText());
    EXPECT_FALSE(omnibox_controller()->edit_model()->user_input_in_progress());
  }

  bool IsElidedUrlDisplayed() {
    return omnibox_view()->GetText() == u"example.com" &&
           !omnibox_controller()->edit_model()->user_input_in_progress();
  }

  // Gets a point at |x_offset| from the beginning of the RenderText.
  gfx::Point GetPointInTextAtXOffset(int x_offset) {
    gfx::Rect bounds = omnibox_view()->GetRenderText()->display_rect();
    return gfx::Point(bounds.x() + x_offset, bounds.y() + bounds.height() / 2);
  }

  // Sends a mouse down and mouse up event at |x_offset| pixels from the
  // beginning of the RenderText.
  void SendMouseClick(int x_offset) {
    gfx::Point point = GetPointInTextAtXOffset(x_offset);
    SendMouseClickAtPoint(point, 1);
  }

  // Sends a mouse down and mouse up event at a point
  // beginning of the RenderText.
  void SendMouseClickAtPoint(gfx::Point point,
                             int click_count,
                             int event_flags = ui::EF_LEFT_MOUSE_BUTTON) {
    auto mouse_pressed =
        CreateMouseEvent(ui::EventType::kMousePressed, point, event_flags);
    mouse_pressed.SetClickCount(click_count);
    omnibox_textfield()->OnMousePressed(mouse_pressed);
    auto mouse_released =
        CreateMouseEvent(ui::EventType::kMouseReleased, point, event_flags);
    mouse_released.SetClickCount(click_count);
    omnibox_textfield()->OnMouseReleased(mouse_released);
  }

  // Used to access members that are marked private in views::TextField.
  base::SimpleTestTickClock* clock() { return &clock_; }

 private:
  base::SimpleTestTickClock clock_;
};

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, UrlStartsInElidedState) {
  EXPECT_TRUE(IsElidedUrlDisplayed());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, UnelideOnArrowKey) {
  SendMouseClick(0);

  // Right key should unelide and move the cursor to the end.
  omnibox_textfield_view()->OnKeyPressed(
      ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_RIGHT, 0));
  ExpectFullUrlDisplayed();
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(23U, selection.start());
  EXPECT_EQ(23U, selection.end());

  // Blur to restore the elided URL, then click on the Omnibox again to refocus.
  BlurOmnibox();
  SendMouseClick(0);

  // Left key should unelide and move the cursor to the beginning of the elided
  // part.
  omnibox_textfield_view()->OnKeyPressed(
      ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_LEFT, 0));
  ExpectFullUrlDisplayed();
  selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(12U, selection.start());
  EXPECT_EQ(12U, selection.end());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, UnelideOnHomeKey) {
  SendMouseClick(0);

  // Home key should unelide and move the cursor to the beginning of the full
  // unelided URL.
  omnibox_textfield_view()->OnKeyPressed(
      ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_HOME, 0));
  ExpectFullUrlDisplayed();
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(0U, selection.start());
  EXPECT_EQ(0U, selection.end());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest,
       UnelideViaEndKeyWorksWithIntranetUrls) {
  location_bar_model()->set_url(GURL("https://foobar/"));
  location_bar_model()->set_formatted_full_url(u"https://foobar");
  location_bar_model()->set_url_for_display(u"foobar/");

  omnibox_controller()->edit_model()->ResetDisplayTexts();
  omnibox_view()->RevertAll();

  SendMouseClick(0);

  // End key should unelide and move the cursor to the end of the full URL.
  omnibox_textfield_view()->OnKeyPressed(
      ui::KeyEvent(ui::EventType::kKeyPressed, ui::VKEY_END, 0));

  EXPECT_EQ(u"https://foobar", omnibox_view()->GetText());
  EXPECT_FALSE(omnibox_controller()->edit_model()->user_input_in_progress());

  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(14U, selection.start());
  EXPECT_EQ(14U, selection.end());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, GestureTaps) {
  ui::GestureEvent tap_down(
      0, 0, 0, ui::EventTimeForNow(),
      ui::GestureEventDetails(ui::EventType::kGestureTapDown));
  omnibox_textfield()->OnGestureEvent(&tap_down);

  // Select all on first tap.
  ui::GestureEventDetails tap_details(ui::EventType::kGestureTap);
  tap_details.set_tap_count(1);
  ui::GestureEvent tap(0, 0, 0, ui::EventTimeForNow(), tap_details);
  omnibox_textfield()->OnGestureEvent(&tap);

  EXPECT_TRUE(omnibox_view()->IsSelectAll());
  EXPECT_TRUE(IsElidedUrlDisplayed());

  // Unelide on second tap (cursor placement).
  omnibox_textfield()->OnGestureEvent(&tap);
  ExpectFullUrlDisplayed();
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, FirstMouseClickFocusesOnly) {
  EXPECT_FALSE(omnibox_view()->IsSelectAll());

  SendMouseClick(0);

  EXPECT_TRUE(IsElidedUrlDisplayed());
  EXPECT_TRUE(omnibox_view()->IsSelectAll());
  EXPECT_TRUE(omnibox_view()->HasFocus());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, NegligibleDragKeepsElisions) {
  gfx::Point click_point = GetPointInTextAtXOffset(2 * kCharacterWidth);
  omnibox_textfield()->OnMousePressed(
      CreateMouseEvent(ui::EventType::kMousePressed, click_point));

  // Offset the drag and release point by an insignificant 2 px.
  gfx::Point drag_point = click_point;
  drag_point.Offset(2, 0);
  omnibox_textfield()->OnMouseDragged(
      CreateMouseEvent(ui::EventType::kMouseDragged, drag_point));
  omnibox_textfield()->OnMouseReleased(
      CreateMouseEvent(ui::EventType::kMouseReleased, drag_point));

  // Expect that after a negligible drag and release, everything is selected.
  EXPECT_TRUE(IsElidedUrlDisplayed());
  EXPECT_TRUE(omnibox_view()->IsSelectAll());
  EXPECT_TRUE(omnibox_view()->HasFocus());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, CaretPlacementByMouse) {
  SendMouseClick(0);

  // Advance the clock 5 seconds so the second click is not interpreted as a
  // double click.
  clock()->Advance(base::Seconds(5));

  // Second click should unelide only on mouse release.
  omnibox_textfield()->OnMousePressed(
      CreateMouseEvent(ui::EventType::kMousePressed,
                       GetPointInTextAtXOffset(2 * kCharacterWidth)));
  EXPECT_TRUE(IsElidedUrlDisplayed());
  omnibox_textfield()->OnMouseReleased(
      CreateMouseEvent(ui::EventType::kMouseReleased,
                       GetPointInTextAtXOffset(2 * kCharacterWidth)));
  ExpectFullUrlDisplayed();

  // Verify the cursor position is https://www.ex|ample.com. It should be
  // between 'x' and 'a', because the click was after the second character of
  // the unelided text "example.com".
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(14U, selection.start());
  EXPECT_EQ(14U, selection.end());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, MouseDoubleClick) {
  SendMouseClick(4 * kCharacterWidth);

  // Second click without advancing the clock should be a double-click, which
  // should do a single word selection and unelide the text on mousedown.
  omnibox_textfield()->OnMousePressed(
      CreateMouseEvent(ui::EventType::kMousePressed,
                       GetPointInTextAtXOffset(4 * kCharacterWidth)));
  ExpectFullUrlDisplayed();

  // Verify that the selection is https://www.|example|.com, since the
  // double-click after the fourth character of the unelided text "example.com".
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(12U, selection.start());
  EXPECT_EQ(19U, selection.end());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, MouseSingleThenDoubleClick) {
  EXPECT_TRUE(IsElidedUrlDisplayed());
  auto point = GetPointInTextAtXOffset(4 * kCharacterWidth);
  SendMouseClickAtPoint(point, 1);
  EXPECT_TRUE(IsElidedUrlDisplayed());
  EXPECT_EQ(u"example.com", omnibox_view()->GetText());

  // Verify that the whole full URL is selected.
  EXPECT_TRUE(omnibox_view()->IsSelectAll());

  // Advance the clock 5 seconds so the next click is not interpreted as a
  // double click.
  clock()->Advance(base::Seconds(5));

  // Double click
  SendMouseClickAtPoint(point, 1);
  ExpectFullUrlDisplayed();
  SendMouseClickAtPoint(point, 2);
  ExpectFullUrlDisplayed();

  // Verify that the selection is https://www.|example|.com, since the
  // double-click after the fourth character of the unelided text "example.com".
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(12U, selection.start());
  EXPECT_EQ(19U, selection.end());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest,
       MouseDoubleClickWithFocusBehaviorNever) {
  // Once the Full WebUI Omnibox is ready, LocationBarView hands focus over to
  // WebUI and drops the Views textfield to FocusBehavior::NEVER.
  omnibox_view()->set_is_full_webui_omnibox(true);
  omnibox_view()->set_is_full_webui_omnibox_ready(true);
  omnibox_view()->SetFocusBehavior(views::View::FocusBehavior::NEVER);
  EXPECT_TRUE(IsElidedUrlDisplayed());

  auto point = GetPointInTextAtXOffset(4 * kCharacterWidth);

  // First click unelides on mousedown or gained focus.
  SendMouseClickAtPoint(point, 1);
  EXPECT_FALSE(omnibox_view()->HasFocus());

  // Second click (double click) at the same point.
  SendMouseClickAtPoint(point, 2);

  // Selection should be "example" [12, 19], NOT select all!
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(12U, selection.start());
  EXPECT_EQ(19U, selection.end());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest,
       MouseDragSelectionWithFocusBehaviorNever) {
  omnibox_view()->set_is_full_webui_omnibox(true);
  omnibox_view()->set_is_full_webui_omnibox_ready(true);
  omnibox_view()->SetFocusBehavior(views::View::FocusBehavior::NEVER);
  EXPECT_TRUE(IsElidedUrlDisplayed());

  gfx::Point click_point = GetPointInTextAtXOffset(2 * kCharacterWidth);
  omnibox_textfield()->OnMousePressed(
      CreateMouseEvent(ui::EventType::kMousePressed, click_point));

  // Drag across by 5 characters
  gfx::Point drag_point = GetPointInTextAtXOffset(7 * kCharacterWidth);
  omnibox_textfield()->OnMouseDragged(
      CreateMouseEvent(ui::EventType::kMouseDragged, drag_point));
  omnibox_textfield()->OnMouseReleased(
      CreateMouseEvent(ui::EventType::kMouseReleased, drag_point));

  // Should have a valid partial selection despite FocusBehavior::NEVER
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_FALSE(selection.is_empty());
  EXPECT_FALSE(omnibox_view()->IsSelectAll());
}

// In Full WebUI mode the textfield never takes focus, so `OnFocus()` never
// stops eliding its text, and tail-elided text can't scroll. A left press stops
// eliding it instead, so a drag past its visible end scrolls the text and ends
// where the pointer is, rather than selecting to the end of the URL. The
// release elides the text again.
TEST_F(OmniboxViewViewsSteadyStateElisionsTest,
       MouseDragPastElidedEndWithFocusBehaviorNeverScrollsUntilRelease) {
  omnibox_view()->set_is_full_webui_omnibox(true);
  omnibox_view()->set_is_full_webui_omnibox_ready(true);
  omnibox_view()->SetFocusBehavior(views::View::FocusBehavior::NEVER);
  // Narrow enough that "example.com" is tail-elided.
  omnibox_view()->GetWidget()->SetBounds(gfx::Rect(0, 0, 80, 40));
  gfx::RenderText* render_text = omnibox_view()->GetRenderText();
  ASSERT_EQ(gfx::ELIDE_TAIL, render_text->elide_behavior());
  ASSERT_TRUE(IsElidedUrlDisplayed());
  ASSERT_NE(render_text->GetDisplayText(), render_text->text());

  // Press on ex|ample.com.
  omnibox_textfield()->OnMousePressed(
      CreateMouseEvent(ui::EventType::kMousePressed,
                       GetPointInTextAtXOffset(2 * kCharacterWidth)));
  EXPECT_FALSE(omnibox_view()->HasFocus());
  EXPECT_EQ(gfx::NO_ELIDE, render_text->elide_behavior());

  // Drag 2 characters past the right edge. The text scrolls to keep the caret
  // in view, and the selection ends there, not at the end of the text.
  const gfx::Rect display_rect = render_text->display_rect();
  const gfx::Point past_end(display_rect.right() + 2 * kCharacterWidth,
                            display_rect.CenterPoint().y());
  omnibox_textfield()->OnMouseDragged(
      CreateMouseEvent(ui::EventType::kMouseDragged, past_end));
  EXPECT_LT(render_text->GetUpdatedDisplayOffset().x(), 0);
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(2U, selection.start());
  EXPECT_GT(selection.end(), 2U);
  EXPECT_LT(selection.end(), omnibox_view()->GetText().length());

  // The release unelides the URL, as a drag always does, hands the selection
  // off to WebUI, and elides the text again.
  omnibox_textfield()->OnMouseReleased(
      CreateMouseEvent(ui::EventType::kMouseReleased, past_end));
  ExpectFullUrlDisplayed();
  EXPECT_EQ(gfx::ELIDE_TAIL, render_text->elide_behavior());
  EXPECT_EQ(0, render_text->GetUpdatedDisplayOffset().x());
  // The selection moved past the prepended "https://www." and stays partial.
  selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(14U, selection.start());
  EXPECT_LT(selection.end(), omnibox_view()->GetText().length());
  EXPECT_FALSE(omnibox_view()->IsSelectAll());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest,
       MouseClickWithFocusBehaviorNeverStopsElidingOnlyWhilePressed) {
  omnibox_view()->set_is_full_webui_omnibox(true);
  omnibox_view()->set_is_full_webui_omnibox_ready(true);
  omnibox_view()->SetFocusBehavior(views::View::FocusBehavior::NEVER);
  gfx::RenderText* render_text = omnibox_view()->GetRenderText();
  ASSERT_EQ(gfx::ELIDE_TAIL, render_text->elide_behavior());

  const gfx::Point point = GetPointInTextAtXOffset(2 * kCharacterWidth);
  omnibox_textfield()->OnMousePressed(
      CreateMouseEvent(ui::EventType::kMousePressed, point));
  EXPECT_EQ(gfx::NO_ELIDE, render_text->elide_behavior());

  omnibox_textfield()->OnMouseReleased(
      CreateMouseEvent(ui::EventType::kMouseReleased, point));
  EXPECT_EQ(gfx::ELIDE_TAIL, render_text->elide_behavior());
  // A click still selects all of the elided URL, as before.
  EXPECT_TRUE(IsElidedUrlDisplayed());
  EXPECT_TRUE(omnibox_view()->IsSelectAll());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest,
       MouseCaptureLostWithFocusBehaviorNeverElidesAgain) {
  omnibox_view()->set_is_full_webui_omnibox(true);
  omnibox_view()->set_is_full_webui_omnibox_ready(true);
  omnibox_view()->SetFocusBehavior(views::View::FocusBehavior::NEVER);
  gfx::RenderText* render_text = omnibox_view()->GetRenderText();

  omnibox_textfield()->OnMousePressed(
      CreateMouseEvent(ui::EventType::kMousePressed,
                       GetPointInTextAtXOffset(2 * kCharacterWidth)));
  EXPECT_EQ(gfx::NO_ELIDE, render_text->elide_behavior());

  // E.g. the user Alt+Tabbed away mid-drag, so there is no release.
  omnibox_textfield()->OnMouseCaptureLost();
  EXPECT_EQ(gfx::ELIDE_TAIL, render_text->elide_behavior());
  EXPECT_EQ(0, render_text->GetUpdatedDisplayOffset().x());
}

// Between browser creation and the WebUI popup handler coming up, the omnibox
// *is* a Full WebUI Omnibox but is not ready: the Views textfield still holds
// focus and must behave exactly as it does in classic mode. Regressing this
// leaves the omnibox stuck in a half-initialized state where neither stack
// handles input. See OmniboxViewViews::IsFullWebUIOmniboxReady().
TEST_F(OmniboxViewViewsSteadyStateElisionsTest,
       MouseClickBeforeFullWebUIReadyBehavesLikeClassic) {
  omnibox_view()->set_is_full_webui_omnibox(true);
  omnibox_view()->set_is_full_webui_omnibox_ready(false);
  ASSERT_TRUE(IsElidedUrlDisplayed());

  SendMouseClick(4 * kCharacterWidth);

  EXPECT_TRUE(IsElidedUrlDisplayed());
  EXPECT_EQ(u"example.com", omnibox_view()->GetText());
  EXPECT_TRUE(omnibox_view()->IsSelectAll());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, MouseSingleThenRightClick) {
  EXPECT_TRUE(IsElidedUrlDisplayed());
  auto point = GetPointInTextAtXOffset(4 * kCharacterWidth);
  SendMouseClickAtPoint(point, 1);
  EXPECT_TRUE(IsElidedUrlDisplayed());
  EXPECT_EQ(u"example.com", omnibox_view()->GetText());

  // Verify that the whole full URL is selected.
  EXPECT_TRUE(omnibox_view()->IsSelectAll());

  // Advance the clock 5 seconds so the next click is not interpreted as a
  // double click.
  clock()->Advance(base::Seconds(5));

  // Right click
  SendMouseClickAtPoint(point, 1, ui::EF_RIGHT_MOUSE_BUTTON);
  EXPECT_TRUE(IsElidedUrlDisplayed());
  EXPECT_TRUE(omnibox_view()->IsSelectAll());
  EXPECT_TRUE(omnibox_view()->HasFocus());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, MouseTripleClick) {
  auto point = GetPointInTextAtXOffset(4 * kCharacterWidth);
  SendMouseClickAtPoint(point, 1);
  SendMouseClickAtPoint(point, 2);
  SendMouseClickAtPoint(point, 3);

  ExpectFullUrlDisplayed();

  // Verify that the whole full URL is selected.
  EXPECT_TRUE(omnibox_view()->IsSelectAll());
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(0U, selection.start());
  EXPECT_EQ(24U, selection.end());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, MouseClickDrag) {
  omnibox_textfield()->OnMousePressed(
      CreateMouseEvent(ui::EventType::kMousePressed,
                       GetPointInTextAtXOffset(2 * kCharacterWidth)));
  EXPECT_TRUE(IsElidedUrlDisplayed());

  // Expect that during the drag, the URL is still elided.
  omnibox_textfield()->OnMouseDragged(
      CreateMouseEvent(ui::EventType::kMouseDragged,
                       GetPointInTextAtXOffset(4 * kCharacterWidth)));
  EXPECT_TRUE(IsElidedUrlDisplayed());

  // Expect that ex|am|ple.com is the drag selected portion while dragging.
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(2U, selection.start());
  EXPECT_EQ(4U, selection.end());

  omnibox_textfield()->OnMouseReleased(
      CreateMouseEvent(ui::EventType::kMouseReleased,
                       GetPointInTextAtXOffset(4 * kCharacterWidth)));
  ExpectFullUrlDisplayed();

  // Expect that https://www.ex|am|ple.com is the selected portion after the
  // user releases the mouse.
  selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(14U, selection.start());
  EXPECT_EQ(16U, selection.end());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest,
       MouseClickDragToBeginningSelectingText) {
  // Backwards drag-select this portion of the elided URL: |exam|ple.com
  omnibox_textfield()->OnMousePressed(
      CreateMouseEvent(ui::EventType::kMousePressed,
                       GetPointInTextAtXOffset(4 * kCharacterWidth)));
  omnibox_textfield()->OnMouseDragged(
      CreateMouseEvent(ui::EventType::kMouseDragged,
                       GetPointInTextAtXOffset(0 * kCharacterWidth)));
  omnibox_textfield()->OnMouseReleased(
      CreateMouseEvent(ui::EventType::kMouseReleased,
                       GetPointInTextAtXOffset(0 * kCharacterWidth)));
  ExpectFullUrlDisplayed();

  // Since the selection did not look like a URL, expect the following selected
  // selected portion after the user releases the mouse:
  // https://www.|exam|ple.com
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(16U, selection.start());
  EXPECT_EQ(12U, selection.end());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest,
       MouseClickDragToBeginningSelectingURL) {
  // Backwards drag-select this portion of the elided URL: |example.co|m
  omnibox_textfield()->OnMousePressed(
      CreateMouseEvent(ui::EventType::kMousePressed,
                       GetPointInTextAtXOffset(10 * kCharacterWidth)));
  omnibox_textfield()->OnMouseDragged(
      CreateMouseEvent(ui::EventType::kMouseDragged,
                       GetPointInTextAtXOffset(0 * kCharacterWidth)));
  omnibox_textfield()->OnMouseReleased(
      CreateMouseEvent(ui::EventType::kMouseReleased,
                       GetPointInTextAtXOffset(0 * kCharacterWidth)));
  ExpectFullUrlDisplayed();

  // Since the selection does look like a URL, expect the following selected
  // selected portion after the user releases the mouse:
  // |https://www.example.co|m
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(22U, selection.start());
  EXPECT_EQ(0U, selection.end());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, MouseDoubleClickDrag) {
  // Expect that after a double-click after the third character of the elided
  // text, the text is unelided, and https://www.|example|.com is selected.
  SendMouseClick(4 * kCharacterWidth);
  omnibox_textfield()->OnMousePressed(
      CreateMouseEvent(ui::EventType::kMousePressed,
                       GetPointInTextAtXOffset(4 * kCharacterWidth)));
  ExpectFullUrlDisplayed();
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(12U, selection.start());
  EXPECT_EQ(19U, selection.end());

  // Expect that negligible drags are ignored immediately after unelision, as
  // the text has likely shifted, and we don't want to accidentally change the
  // selection.
  gfx::Point drag_point = GetPointInTextAtXOffset(4 * kCharacterWidth);
  drag_point.Offset(1, 1);  // Offset test point one pixel in each dimension.
  omnibox_textfield()->OnMouseDragged(
      CreateMouseEvent(ui::EventType::kMouseDragged, drag_point));
  selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(12U, selection.start());
  EXPECT_EQ(19U, selection.end());

  // Expect that dragging to the fourth character of the full URL (between the
  // the 'p' and the 's' of https), will word-select the scheme, subdomain, and
  // domain, so the new selection will be |https://www.example|.com. The
  // expected selection is backwards, since we are dragging the mouse from the
  // domain to the scheme.
  omnibox_textfield()->OnMouseDragged(
      CreateMouseEvent(ui::EventType::kMouseDragged,
                       GetPointInTextAtXOffset(2 * kCharacterWidth)));
  ExpectFullUrlDisplayed();
  selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(19U, selection.start());
  EXPECT_EQ(0U, selection.end());

  // Expect the selection to stay the same after mouse-release.
  omnibox_textfield()->OnMouseReleased(
      CreateMouseEvent(ui::EventType::kMouseReleased,
                       GetPointInTextAtXOffset(2 * kCharacterWidth)));
  ExpectFullUrlDisplayed();
  selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(19U, selection.start());
  EXPECT_EQ(0U, selection.end());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, ReelideOnBlur) {
  // Double-click should unelide the URL by making a partial selection.
  SendMouseClick(4 * kCharacterWidth);
  SendMouseClick(4 * kCharacterWidth);
  ExpectFullUrlDisplayed();

  BlurOmnibox();
  EXPECT_TRUE(IsElidedUrlDisplayed());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, DontReelideOnBlurIfEdited) {
  // Double-click should unelide the URL by making a partial selection.
  SendMouseClick(4 * kCharacterWidth);
  SendMouseClick(4 * kCharacterWidth);
  ExpectFullUrlDisplayed();

  // Since the domain word is selected, pressing 'a' should replace the domain.
  ui::KeyEvent char_event(ui::EventType::kKeyPressed, ui::VKEY_A,
                          ui::DomCode::US_A, 0, ui::DomKey::FromCharacter('a'),
                          ui::EventTimeForNow());
  omnibox_textfield()->InsertChar(char_event);
  EXPECT_EQ(u"https://www.a.com/", omnibox_view()->GetText());
  EXPECT_TRUE(omnibox_controller()->edit_model()->user_input_in_progress());

  // Now that we've edited the text, blurring should not re-elide the URL.
  BlurOmnibox();
  EXPECT_EQ(u"https://www.a.com/", omnibox_view()->GetText());
  EXPECT_TRUE(omnibox_controller()->edit_model()->user_input_in_progress());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest,
       DontReelideOnBlurIfWidgetDeactivated) {
  SendMouseClick(0);
  SendMouseClick(0);
  ExpectFullUrlDisplayed();

  // Create a different Widget that will take focus away from the test widget
  // containing our test Omnibox.
  std::unique_ptr<views::Widget> other_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  other_widget->Show();
  ExpectFullUrlDisplayed();

  omnibox_view()->GetWidget()->Activate();
  ExpectFullUrlDisplayed();
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, SaveSelectAllOnBlurAndRefocus) {
  SendMouseClick(0);
  EXPECT_TRUE(IsElidedUrlDisplayed());
  EXPECT_TRUE(omnibox_view()->IsSelectAll());

  // Blurring and refocusing should preserve a select-all state.
  BlurOmnibox();
  omnibox_view()->RequestFocus();
  EXPECT_TRUE(omnibox_view()->HasFocus());
  EXPECT_TRUE(IsElidedUrlDisplayed());
  EXPECT_TRUE(omnibox_view()->IsSelectAll());
}

TEST_F(OmniboxViewViewsSteadyStateElisionsTest, UnelideFromModel) {
  EXPECT_TRUE(IsElidedUrlDisplayed());

  omnibox_controller()->edit_model()->Unelide();
  EXPECT_TRUE(omnibox_view()->IsSelectAll());
  gfx::Range selection = omnibox_view()->GetSelectionBounds();
  EXPECT_EQ(24U, selection.start());
  EXPECT_EQ(0U, selection.end());
  ExpectFullUrlDisplayed();
}

TEST_F(OmniboxViewViewsTest, SetUserTextForTab) {
  auto web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);

  // 1. Setup: Create an initial state for the tab.
  // Set some user text and save it to the tab.
  const std::u16string initial_text = u"initial text";
  omnibox_view()->SetUserText(initial_text);
  omnibox_view()->SaveStateToTab(web_contents.get());

  // Verify initial state is saved.
  auto* state1 = static_cast<OmniboxState*>(
      web_contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
  ASSERT_TRUE(state1);
  EXPECT_EQ(initial_text, state1->model_state->user_text);
  EXPECT_TRUE(state1->model_state->user_input_in_progress);

  // 2. Act: Call the static helper to inject new text into this tab's state.
  const std::u16string injected_text = u"typed in background";
  OmniboxViewViews::SetUserTextForTab(web_contents.get(), injected_text);

  // 3. Verify: Check that the stored state was updated correctly.
  auto* state2 = static_cast<OmniboxState*>(
      web_contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
  ASSERT_TRUE(state2);
  EXPECT_EQ(injected_text, state2->model_state->user_text);
  EXPECT_TRUE(state2->model_state->user_input_in_progress);
}

TEST_F(OmniboxViewViewsTest, SetUserTextForTab_NoExistingState) {
  auto web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);

  // Calling SetUserTextForTab on a WebContents without existing OmniboxState
  // should create a new state with expected default metadata.
  const std::u16string text = u"brand new query";
  OmniboxViewViews::SetUserTextForTab(web_contents.get(), text);

  auto* state = static_cast<OmniboxState*>(
      web_contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
  ASSERT_TRUE(state);
  EXPECT_EQ(text, state->model_state->user_text);
  EXPECT_TRUE(state->model_state->user_input_in_progress);
  EXPECT_EQ(text, state->model_state->autocomplete_input.text());
  EXPECT_EQ(text.length(),
            state->model_state->autocomplete_input.cursor_position());
  EXPECT_EQ(gfx::Range(text.length(), text.length()), state->selection);
  EXPECT_EQ(gfx::Range::InvalidRange(),
            state->saved_selection_for_focus_change);
  EXPECT_FALSE(state->show_full_url);
  EXPECT_EQ(OmniboxFocusState::OMNIBOX_FOCUS_NONE,
            state->model_state->focus_state);
  EXPECT_EQ(KeywordState::kNone, state->model_state->keyword_state);
}

TEST_F(OmniboxViewViewsTest, SetUserTextForTab_CustomCursorPosition) {
  auto web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);

  const std::u16string text = u"hello world";
  const size_t custom_cursor = 5;
  OmniboxViewViews::SetUserTextForTab(web_contents.get(), text, custom_cursor);

  auto* state = static_cast<OmniboxState*>(
      web_contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
  ASSERT_TRUE(state);
  EXPECT_EQ(text, state->model_state->user_text);
  EXPECT_EQ(custom_cursor,
            state->model_state->autocomplete_input.cursor_position());
  EXPECT_EQ(gfx::Range(custom_cursor, custom_cursor), state->selection);
}

TEST_F(OmniboxViewViewsTest, SetUserTextForTab_ClampsCursorPosition) {
  auto web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);

  const std::u16string text = u"hello";
  const size_t out_of_bounds_cursor = 100;
  OmniboxViewViews::SetUserTextForTab(web_contents.get(), text,
                                      out_of_bounds_cursor);

  auto* state = static_cast<OmniboxState*>(
      web_contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
  ASSERT_TRUE(state);
  EXPECT_EQ(text, state->model_state->user_text);
  EXPECT_EQ(text.length(),
            state->model_state->autocomplete_input.cursor_position());
  EXPECT_EQ(gfx::Range(text.length(), text.length()), state->selection);
}

TEST_F(OmniboxViewViewsTest, SetUserTextForTab_PreservesExistingStateMetadata) {
  auto web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);

  // Set up an initial state with non-default metadata.
  AutocompleteInput initial_input;
  url::Parsed parts;
  initial_input.UpdateText(u"initial", 7, parts);
  auto initial_model_state = base::MakeRefCounted<OmniboxEditModel::State>(
      /*user_input_in_progress=*/true,
      /*user_text=*/u"initial",
      /*keyword=*/u"google.com",
      /*keyword_placeholder=*/u"Search Google",
      /*keyword_state=*/KeywordState::kKeyword,
      /*keyword_mode_entry_method=*/
      metrics::OmniboxEventProto::KEYBOARD_SHORTCUT,
      /*focus_state=*/OmniboxFocusState::OMNIBOX_FOCUS_VISIBLE, initial_input);

  const gfx::Range saved_selection(1, 3);
  web_contents->SetUserData(
      OmniboxTabHelper::kOmniboxStateKey,
      std::make_unique<OmniboxState>(std::move(initial_model_state),
                                     gfx::Range(2, 2), saved_selection,
                                     /*show_full_url=*/true));

  // Act: Update user text in the background tab.
  const std::u16string new_text = u"updated query";
  OmniboxViewViews::SetUserTextForTab(web_contents.get(), new_text);

  // Verify: New text & autocomplete input are updated, while keyword,
  // focus state, full URL flag, and saved selection are preserved.
  auto* state = static_cast<OmniboxState*>(
      web_contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
  ASSERT_TRUE(state);
  EXPECT_EQ(new_text, state->model_state->user_text);
  EXPECT_TRUE(state->model_state->user_input_in_progress);
  EXPECT_EQ(u"google.com", state->model_state->keyword);
  EXPECT_EQ(u"Search Google", state->model_state->keyword_placeholder);
  EXPECT_EQ(KeywordState::kKeyword, state->model_state->keyword_state);
  EXPECT_EQ(metrics::OmniboxEventProto::KEYBOARD_SHORTCUT,
            state->model_state->keyword_mode_entry_method);
  EXPECT_EQ(OmniboxFocusState::OMNIBOX_FOCUS_VISIBLE,
            state->model_state->focus_state);
  EXPECT_TRUE(state->show_full_url);
  EXPECT_EQ(metrics::OmniboxInputType::EMPTY,
            state->model_state->autocomplete_input.type());
  EXPECT_EQ(saved_selection, state->saved_selection_for_focus_change);
}

TEST_F(OmniboxViewViewsTest,
       SetUserTextForTab_UnchangedTextPreservesAutocompleteInput) {
  auto web_contents =
      content::WebContentsTester::CreateTestWebContents(profile(), nullptr);

  // Set up an initial state with a non-empty AutocompleteInput and custom
  // selection.
  const std::u16string text = u"https://google.com";
  url::Parsed parts;
  parts.scheme = url::Component(0, 5);
  parts.host = url::Component(8, 10);
  AutocompleteInput initial_input;
  initial_input.UpdateText(text, text.length(), parts);

  auto initial_model_state = base::MakeRefCounted<OmniboxEditModel::State>(
      /*user_input_in_progress=*/true, text, /*keyword=*/u"",
      /*keyword_placeholder=*/u"", KeywordState::kNone,
      metrics::OmniboxEventProto_KeywordModeEntryMethod_INVALID,
      OmniboxFocusState::OMNIBOX_FOCUS_NONE, initial_input);

  const gfx::Range initial_selection(0, 5);
  web_contents->SetUserData(
      OmniboxTabHelper::kOmniboxStateKey,
      std::make_unique<OmniboxState>(
          std::move(initial_model_state), initial_selection,
          /*saved_selection_for_focus_change=*/gfx::Range::InvalidRange()));

  // Call SetUserTextForTab with the identical text and no cursor specified.
  OmniboxViewViews::SetUserTextForTab(web_contents.get(), text);

  // Verify the existing selection and parsed AutocompleteInput (including
  // parts) are preserved.
  auto* state = static_cast<OmniboxState*>(
      web_contents->GetUserData(OmniboxTabHelper::kOmniboxStateKey));
  ASSERT_TRUE(state);
  EXPECT_EQ(text, state->model_state->user_text);
  EXPECT_EQ(initial_selection, state->selection);
  EXPECT_EQ(parts.host.begin,
            state->model_state->autocomplete_input.parts().host.begin);
  EXPECT_EQ(parts.host.len,
            state->model_state->autocomplete_input.parts().host.len);
}

TEST_F(OmniboxViewViewsTest, DragAndDropTextWithinOmnibox) {
  // Setup: Set text to "abcdef" and select "bcd".
  omnibox_view()->SetText(u"abcdef");
  omnibox_view()->SetSelectedRange(gfx::Range(1, 4));
  EXPECT_EQ(omnibox_textfield()->GetSelectedText(), u"bcd");

  // Simulate dragging from the Omnibox itself.
  GetTextfieldTestApi().SetInitiatingDrag(true);

  // Perform a drag & drop.
  ui::OSExchangeData data;
  data.SetString(u"bcd");
  ui::DropTargetEvent event(data, {}, {}, ui::DragDropTypes::DRAG_MOVE);
  views::View::DropCallback drop_callback =
      omnibox_view()->GetDropCallback(event);
  ASSERT_FALSE(drop_callback.is_null());
  ui::mojom::DragOperation output_drag_op = ui::mojom::DragOperation::kNone;
  std::move(drop_callback)
      .Run(event, output_drag_op,
           /*drag_image_layer_owner=*/nullptr);

  // The text should be moved to the start instead of replacing all omnibox text
  // like dragging from outside the omnibox would.
  EXPECT_EQ(omnibox_view()->GetText(), u"bcdaef");
  EXPECT_EQ(output_drag_op, ui::mojom::DragOperation::kMove);
}

TEST_F(OmniboxViewViewsTest,
       UpdateInstallsPlaceholderWhenDisplayTextsUnchanged) {
  omnibox_view()->SetPlaceholderText(u"Placeholder");
  EXPECT_EQ(u"Placeholder", omnibox_view()->GetPlaceholderText());

  // Calling Update() when ResetDisplayTexts() returns false should still
  // install placeholder text (recomputing from the controller).
  EXPECT_FALSE(omnibox_controller()->edit_model()->ResetDisplayTexts());
  omnibox_view()->Update();
  // The omnibox is blurred, so that's the default search engine placeholder.
  EXPECT_EQ(u"Search Google or type a URL",
            omnibox_view()->GetPlaceholderText());
}

TEST_F(OmniboxViewViewsTest, OnBlurToAnotherViewClearsFocusDuringAimPopup) {
  omnibox_view()->RequestFocus();
  ASSERT_TRUE(omnibox_view()->HasFocus());
  ASSERT_TRUE(omnibox_controller()->edit_model()->has_focus());

  omnibox_controller()->popup_state_manager()->SetPopupState(
      OmniboxPopupState::kAim);

  // Moving focus to another view in the same widget while the AIM popup is
  // open should kill focus on the edit model so a restored draft does not
  // appear focused or block subsequent URL updates.
  views::View* other_view =
      omnibox_view()->parent()->AddChildView(std::make_unique<views::View>());
  other_view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
  other_view->RequestFocus();

  EXPECT_FALSE(omnibox_view()->HasFocus());
  EXPECT_FALSE(omnibox_controller()->edit_model()->has_focus());
}

TEST_F(OmniboxViewViewsTest,
       OnBlurWithoutTargetViewPreservesFocusDuringAimPopup) {
  omnibox_view()->RequestFocus();
  ASSERT_TRUE(omnibox_view()->HasFocus());
  ASSERT_TRUE(omnibox_controller()->edit_model()->has_focus());

  omnibox_controller()->popup_state_manager()->SetPopupState(
      OmniboxPopupState::kAim);

  // Clearing focus (e.g. widget deactivation when the AIM popup widget takes
  // activation) should keep the edit model focused.
  omnibox_view()->GetFocusManager()->ClearFocus();

  EXPECT_FALSE(omnibox_view()->HasFocus());
  EXPECT_TRUE(omnibox_controller()->edit_model()->has_focus());
}

TEST_F(OmniboxViewViewsTest,
       OnBlurToAnotherViewClearsFocusDuringNonFullWebUiPopup) {
  omnibox_view()->RequestFocus();
  ASSERT_TRUE(omnibox_view()->HasFocus());
  ASSERT_TRUE(omnibox_controller()->edit_model()->has_focus());

  omnibox_controller()->popup_state_manager()->SetPopupState(
      OmniboxPopupState::kFull);

  // When not in Full WebUI Omnibox mode, moving focus to another view while
  // popup state is `kFull` should also clear edit model focus.
  views::View* other_view =
      omnibox_view()->parent()->AddChildView(std::make_unique<views::View>());
  other_view->SetFocusBehavior(views::View::FocusBehavior::ALWAYS);
  other_view->RequestFocus();

  EXPECT_FALSE(omnibox_view()->HasFocus());
  EXPECT_FALSE(omnibox_controller()->edit_model()->has_focus());
}

namespace {

constexpr char kViewsActivationToReady[] =
    "Omnibox.Latency.ActivationToReady.Views";
constexpr char kViewsActivationToReadyOutcome[] =
    "Omnibox.Latency.ActivationToReady.Views.Outcome";
using JourneyOutcome = OmniboxLatencyTracker::JourneyOutcome;

// A Views journey that started a second ago.
OmniboxLatencyTracker::EndingJourney MakeViewsJourney() {
  return {.histogram_name = kViewsActivationToReady,
          .start_time = base::TimeTicks::Now() - base::Seconds(1)};
}

// A frame presented 25 ms after `journey` started.
viz::FrameTimingDetails MakePresentedFrame(
    const OmniboxLatencyTracker::EndingJourney& journey) {
  viz::FrameTimingDetails details;
  details.presentation_feedback.timestamp =
      journey.start_time + base::Milliseconds(25);
  return details;
}

}  // namespace

// Without a widget, there's no compositor to wait on, and a frame reported
// anyway records nothing.
TEST_F(OmniboxViewViewsTest, RecordLatencyJourneyDropsWithoutWidget) {
  // Arrange
  base::HistogramTester histograms;
  const OmniboxLatencyTracker::EndingJourney journey = MakeViewsJourney();
  OmniboxController detached_controller(std::make_unique<ChromeOmniboxClient>(
      location_bar(), nullptr, profile()));
  TestingOmniboxView detached_view(/*popup_window_mode=*/false,
                                   &detached_controller);
  detached_view.Init();

  // Act
  detached_view.RecordLatencyJourneyOnNextPresentation(journey);
  const bool pending = detached_view.HasPendingLatencyJourneyForTesting();
  detached_view.OnLatencyJourneyFramePresented(journey,
                                               MakePresentedFrame(journey));

  // Assert
  EXPECT_FALSE(pending);
  histograms.ExpectTotalCount(kViewsActivationToReady, 0);
  histograms.ExpectBucketCount(kViewsActivationToReadyOutcome,
                               JourneyOutcome::kNoCompositor, 1);
  histograms.ExpectBucketCount(kViewsActivationToReadyOutcome,
                               JourneyOutcome::kWindowNotShown, 1);
  histograms.ExpectTotalCount(kViewsActivationToReadyOutcome, 2);
}

// A frame presented while the window is hidden records nothing.
TEST_F(OmniboxViewViewsTest, RecordLatencyJourneyDropsWhenWidgetHidden) {
  // Arrange
  base::HistogramTester histograms;
  const OmniboxLatencyTracker::EndingJourney journey = MakeViewsJourney();
  views::Widget* widget = omnibox_view()->GetWidget();
  ASSERT_TRUE(widget);
  widget->Hide();
  ASSERT_FALSE(widget->IsVisible());

  // Act
  omnibox_view()->OnLatencyJourneyFramePresented(journey,
                                                 MakePresentedFrame(journey));

  // Assert
  histograms.ExpectTotalCount(kViewsActivationToReady, 0);
  histograms.ExpectUniqueSample(kViewsActivationToReadyOutcome,
                                JourneyOutcome::kWindowNotShown, 1);
}

// A frame presented while the window is minimized records nothing.
TEST_F(OmniboxViewViewsTest, RecordLatencyJourneyDropsWhenWidgetMinimized) {
#if BUILDFLAG(IS_MAC)
  GTEST_SKIP() << "Widget::Minimize() is asynchronous on macOS, a round trip "
                  "with the Dock. A minimized window isn't visible there, so "
                  "RecordLatencyJourneyDropsWhenWidgetHidden covers its drop.";
#else
  // Arrange
  base::HistogramTester histograms;
  const OmniboxLatencyTracker::EndingJourney journey = MakeViewsJourney();
  views::Widget* widget = omnibox_view()->GetWidget();
  ASSERT_TRUE(widget);
  widget->Minimize();
  ASSERT_TRUE(widget->IsMinimized());

  // Act
  omnibox_view()->OnLatencyJourneyFramePresented(journey,
                                                 MakePresentedFrame(journey));

  // Assert
  histograms.ExpectTotalCount(kViewsActivationToReady, 0);
  histograms.ExpectUniqueSample(kViewsActivationToReadyOutcome,
                                JourneyOutcome::kWindowNotShown, 1);
#endif
}

// A frame presented after the window is closed records nothing.
TEST_F(OmniboxViewViewsTest, RecordLatencyJourneyDropsWhenWidgetClosed) {
  // Arrange
  base::HistogramTester histograms;
  const OmniboxLatencyTracker::EndingJourney journey = MakeViewsJourney();
  views::Widget* widget = omnibox_view()->GetWidget();
  ASSERT_TRUE(widget);
  widget->Close();
  ASSERT_TRUE(widget->IsClosed());

  // Act
  omnibox_view()->OnLatencyJourneyFramePresented(journey,
                                                 MakePresentedFrame(journey));

  // Assert
  histograms.ExpectTotalCount(kViewsActivationToReady, 0);
  histograms.ExpectUniqueSample(kViewsActivationToReadyOutcome,
                                JourneyOutcome::kWindowNotShown, 1);
}

// A compositor that's hidden before the frame, as on macOS when the window's
// Space stops being visible, drops the journey rather than recording the wait
// until the compositor is shown again.
TEST_F(OmniboxViewViewsTest,
       RecordLatencyJourneyDropsWhenCompositorHiddenBeforeFrame) {
  // Arrange
  base::HistogramTester histograms;
  ui::Compositor* compositor = omnibox_view()->GetWidget()->GetCompositor();
  omnibox_view()->RecordLatencyJourneyOnNextPresentation(MakeViewsJourney());
  ASSERT_TRUE(omnibox_view()->HasPendingLatencyJourneyForTesting());

  // Act: hide the compositor before its next frame, then show it again and
  // present a frame. No timeout: with this fixture's mock time, a timeout's
  // timer would fire as soon as the main thread is idle.
  compositor->SetVisible(false);
  const bool pending_while_hidden =
      omnibox_view()->HasPendingLatencyJourneyForTesting();
  compositor->SetVisible(true);
  omnibox_view()->SchedulePaint();
  ASSERT_TRUE(ui::WaitForNextFrameToBePresented(compositor));

  // Assert
  EXPECT_FALSE(pending_while_hidden);
  histograms.ExpectTotalCount(kViewsActivationToReady, 0);
  histograms.ExpectUniqueSample(kViewsActivationToReadyOutcome,
                                JourneyOutcome::kCompositorHidden, 1);
}

// A journey that ends while the compositor is hidden doesn't wait for the
// frame after the compositor is shown again.
TEST_F(OmniboxViewViewsTest,
       RecordLatencyJourneyDropsWhenCompositorAlreadyHidden) {
  // Arrange
  base::HistogramTester histograms;
  ui::Compositor* compositor = omnibox_view()->GetWidget()->GetCompositor();
  compositor->SetVisible(false);

  // Act
  omnibox_view()->RecordLatencyJourneyOnNextPresentation(MakeViewsJourney());
  const bool pending = omnibox_view()->HasPendingLatencyJourneyForTesting();
  compositor->SetVisible(true);
  omnibox_view()->SchedulePaint();
  ASSERT_TRUE(ui::WaitForNextFrameToBePresented(compositor));

  // Assert
  EXPECT_FALSE(pending);
  histograms.ExpectTotalCount(kViewsActivationToReady, 0);
  histograms.ExpectUniqueSample(kViewsActivationToReadyOutcome,
                                JourneyOutcome::kCompositorHidden, 1);
}

// A blur before the frame, as when the window is deactivated, drops the
// journey, since that frame wouldn't show the omnibox focused.
TEST_F(OmniboxViewViewsTest, RecordLatencyJourneyDropsWhenBlurredBeforeFrame) {
  // Arrange
  base::HistogramTester histograms;
  omnibox_view()->RequestFocus();
  ASSERT_TRUE(omnibox_view()->HasFocus());
  omnibox_view()->RecordLatencyJourneyOnNextPresentation(MakeViewsJourney());
  ASSERT_TRUE(omnibox_view()->HasPendingLatencyJourneyForTesting());

  // Act: blur the omnibox, then present a frame. No timeout: with this
  // fixture's mock time, a timeout's timer would fire as soon as the main
  // thread is idle.
  omnibox_view()->GetFocusManager()->ClearFocus();
  const bool pending = omnibox_view()->HasPendingLatencyJourneyForTesting();
  omnibox_view()->SchedulePaint();
  ASSERT_TRUE(ui::WaitForNextFrameToBePresented(
      omnibox_view()->GetWidget()->GetCompositor()));

  // Assert
  EXPECT_FALSE(pending);
  histograms.ExpectTotalCount(kViewsActivationToReady, 0);
  histograms.ExpectUniqueSample(kViewsActivationToReadyOutcome,
                                JourneyOutcome::kFocusWithdrawn, 1);
}

// A dropped journey's frame callback is cancelled, so the next frame only
// records the journey that's pending then.
TEST_F(OmniboxViewViewsTest, RecordLatencyJourneyCancelsDroppedJourneysFrame) {
  // Arrange: a journey for another histogram is dropped by a blur before its
  // frame, and the omnibox is focused again with a new journey.
  constexpr char kDropped[] = "Omnibox.Latency.ActivationToReady.FullWebUI";
  constexpr char kDroppedOutcome[] =
      "Omnibox.Latency.ActivationToReady.FullWebUI.Outcome";
  base::HistogramTester histograms;
  omnibox_view()->RequestFocus();
  omnibox_view()->RecordLatencyJourneyOnNextPresentation(
      {.histogram_name = kDropped,
       .start_time = base::TimeTicks::Now() - base::Seconds(10)});
  omnibox_view()->GetFocusManager()->ClearFocus();
  omnibox_view()->RequestFocus();
  omnibox_view()->RecordLatencyJourneyOnNextPresentation(MakeViewsJourney());

  // Act: present a frame. No timeout, as in the tests above.
  omnibox_view()->SchedulePaint();
  ASSERT_TRUE(ui::WaitForNextFrameToBePresented(
      omnibox_view()->GetWidget()->GetCompositor()));

  // Assert
  histograms.ExpectTotalCount(kDropped, 0);
  histograms.ExpectUniqueSample(kDroppedOutcome,
                                JourneyOutcome::kFocusWithdrawn, 1);
  histograms.ExpectTotalCount(kViewsActivationToReady, 1);
  histograms.ExpectUniqueSample(kViewsActivationToReadyOutcome,
                                JourneyOutcome::kRecorded, 1);
  EXPECT_FALSE(omnibox_view()->HasPendingLatencyJourneyForTesting());
}

TEST_F(OmniboxViewViewsTest,
       RecordLatencyJourneyDropsWhenViewDestroyedBeforeFrame) {
  // Arrange
  constexpr char kHistogram[] = "Omnibox.Latency.ActivationToReady.Views";
  base::HistogramTester histograms;
  const OmniboxLatencyTracker::EndingJourney journey{
      .histogram_name = kHistogram,
      .start_time = base::TimeTicks::Now() - base::Seconds(1)};
  OmniboxController extra_controller(std::make_unique<ChromeOmniboxClient>(
      location_bar(), nullptr, profile()));
  std::unique_ptr<views::Widget> extra_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  extra_widget->Show();
  TestingOmniboxView* extra_view =
      extra_widget->SetContentsView(std::make_unique<TestingOmniboxView>(
          /*popup_window_mode=*/false, &extra_controller));
  extra_view->Init();
  extra_view->RecordLatencyJourneyOnNextPresentation(journey);
  ASSERT_TRUE(extra_view->HasPendingLatencyJourneyForTesting());

  // Act: destroy `extra_view` before `extra_widget` presents its next frame.
  if (extra_view->GetInputMethod()) {
    extra_view->GetInputMethod()->DetachTextInputClient(extra_view);
  }
  extra_widget->SetContentsView(std::make_unique<views::View>());
  extra_widget->GetContentsView()->SchedulePaint();
  ASSERT_TRUE(ui::WaitForNextFrameToBePresented(extra_widget->GetCompositor()));
  extra_widget.reset();

  // Assert: the journey goes away with the view, without an outcome.
  histograms.ExpectTotalCount(kHistogram, 0);
  histograms.ExpectTotalCount(kViewsActivationToReadyOutcome, 0);
}

TEST_F(OmniboxViewViewsTest,
       RecordLatencyJourneyUsesPresentationFeedbackTimestamp) {
  // Arrange
  constexpr char kHistogram[] = "Omnibox.Latency.ActivationToReady.Views";
  base::HistogramTester histograms;
  const base::TimeTicks start = base::TimeTicks::Now() - base::Seconds(10);
  const OmniboxLatencyTracker::EndingJourney journey{
      .histogram_name = kHistogram, .start_time = start};
  viz::FrameTimingDetails details;
  details.presentation_feedback.timestamp = start + base::Milliseconds(42);

  // Act
  omnibox_view()->OnLatencyJourneyFramePresented(journey, details);

  // Assert: records 42 ms from `presentation_feedback.timestamp`, not `Now()`.
  histograms.ExpectUniqueTimeSample(kHistogram, base::Milliseconds(42), 1);
  histograms.ExpectUniqueSample(kViewsActivationToReadyOutcome,
                                JourneyOutcome::kRecorded, 1);
}

TEST_F(OmniboxViewViewsTest,
       RecordLatencyJourneySchedulesPaintWhenCompositorIdle) {
  // Arrange: settle the initial widget show frame so the compositor is idle.
  constexpr char kHistogram[] = "Omnibox.Latency.ActivationToReady.Views";
  views::Widget* widget = omnibox_view()->GetWidget();
  ASSERT_TRUE(widget);
  widget->GetContentsView()->SchedulePaint();
  ASSERT_TRUE(ui::WaitForNextFrameToBePresented(widget->GetCompositor()));

  base::HistogramTester histograms;
  const OmniboxLatencyTracker::EndingJourney journey{
      .histogram_name = kHistogram,
      .start_time = base::TimeTicks::Now() - base::Seconds(1)};

  // Act: arm presentation recording without any external `SchedulePaint()`.
  // No timeout: with this fixture's mock time, a timeout's timer would fire as
  // soon as the main thread is idle, before the frame is presented.
  omnibox_view()->RecordLatencyJourneyOnNextPresentation(journey);
  ASSERT_TRUE(ui::WaitForNextFrameToBePresented(widget->GetCompositor()));

  // Assert
  histograms.ExpectTotalCount(kHistogram, 1);
  histograms.ExpectUniqueSample(kViewsActivationToReadyOutcome,
                                JourneyOutcome::kRecorded, 1);
  EXPECT_FALSE(omnibox_view()->HasPendingLatencyJourneyForTesting());
}
