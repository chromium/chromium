// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/app_menu_search_bar_view.h"

#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/i18n/language_tag.h"
#include "base/i18n/rtl.h"
#include "base/i18n/test/scoped_icu_locale.h"
#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/ui_features.h"
#include "chrome/browser/ui/views/app_menu/app_menu_focus_controller.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/grit/generated_resources.h"
#include "chrome/test/views/chrome_views_test_base.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/ime/composition_text.h"
#include "ui/base/ime/text_input_client.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/event_generator.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/separator.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/focus/focus_manager.h"
#include "ui/views/test/button_test_api.h"
#include "ui/views/view_utils.h"

namespace {

class AppMenuSearchBarViewTest : public ChromeViewsTestBase {
 public:
  AppMenuSearchBarViewTest() = default;
  ~AppMenuSearchBarViewTest() override = default;

 protected:
  // Finds the search bar's child views by their element identifiers.
  views::Textfield* GetSearchField(AppMenuSearchBarView* search_bar) {
    return views::AsViewClass<views::Textfield>(search_bar->GetViewByElementId(
        AppMenuSearchBarView::kSearchFieldElementId));
  }

  views::View* GetSearchIcon(AppMenuSearchBarView* search_bar) {
    return search_bar->GetViewByElementId(
        AppMenuSearchBarView::kSearchIconElementId);
  }

  views::Button* GetClearButton(AppMenuSearchBarView* search_bar) {
    return views::Button::AsButton(search_bar->GetViewByElementId(
        AppMenuSearchBarView::kClearButtonElementId));
  }

  views::Separator* GetSeparator(AppMenuSearchBarView* search_bar) {
    return views::AsViewClass<views::Separator>(search_bar->GetViewByElementId(
        AppMenuSearchBarView::kSeparatorElementId));
  }

  struct ShownSearchBar {
    std::unique_ptr<views::Widget> widget;
    raw_ptr<AppMenuSearchBarView> search_bar = nullptr;
    raw_ptr<views::Textfield> search_field = nullptr;

    void Close() {
      search_field = nullptr;
      search_bar = nullptr;
      widget.reset();
    }
  };

  ShownSearchBar ShowSearchBar() {
    auto widget =
        CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    auto* search_bar =
        widget->SetContentsView(std::make_unique<AppMenuSearchBarView>());
    widget->Show();
    return {std::move(widget), search_bar, GetSearchField(search_bar)};
  }

  bool SendLeftMousePress(views::Textfield* search_field) {
    return search_field->OnMousePressed(ui::MouseEvent(
        ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
        base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON));
  }

  bool SendKeyPress(views::Textfield* search_field, ui::KeyboardCode key_code) {
    ui::KeyEvent event(ui::EventType::kKeyPressed, key_code, ui::EF_NONE);
    return static_cast<views::View*>(search_field)->OnKeyPressed(event);
  }
};

TEST_F(AppMenuSearchBarViewTest, InitialProperties) {
  auto search_bar = std::make_unique<AppMenuSearchBarView>();
  views::Textfield* search_field = GetSearchField(search_bar.get());

  views::View* icon = GetSearchIcon(search_bar.get());
  ASSERT_NE(icon, nullptr);
  views::Separator* separator = GetSeparator(search_bar.get());
  ASSERT_NE(separator, nullptr);
  EXPECT_EQ(separator->GetColorId(), kColorAppMenuSeparator);

  EXPECT_TRUE(search_bar->GetText().empty());
  EXPECT_EQ(search_field->GetPlaceholderText(),
            l10n_util::GetStringUTF16(IDS_APP_MENU_SEARCH_PLACEHOLDER));
  EXPECT_EQ(search_field->GetPlaceholderText(),
            u"Search Chrome features and actions");
  EXPECT_EQ(search_field->placeholder_text_color_id(),
            ui::kColorTextfieldForegroundPlaceholder);
  EXPECT_TRUE(icon->GetVisible());

  // Verify border with insets and background is transparent.
  ASSERT_NE(search_field->GetBorder(), nullptr);
  const auto* provider = ChromeLayoutProvider::Get();
  int icon_size =
      provider->GetDistanceMetric(DISTANCE_ACTION_APP_MENU_DEFAULT_ICON_SIZE);
  int icon_padding = 12;
  int icon_text_spacing = provider->GetDistanceMetric(
      DISTANCE_ACTION_APP_MENU_SEARCH_ICON_TEXT_SPACING);
  int horizontal_inset = icon_padding + icon_size + icon_text_spacing;
  EXPECT_EQ(icon_text_spacing, 8);
  EXPECT_EQ(search_field->GetBorder()->GetInsets(),
            gfx::Insets::VH(6, horizontal_inset));
  EXPECT_EQ(search_field->GetPreferredSize().height(), 28);
  EXPECT_EQ(search_field->GetBackgroundColor(), SK_ColorTRANSPARENT);

  // Verify inkdrop is enabled.
  EXPECT_EQ(views::InkDrop::Get(search_field)->GetMode(),
            views::InkDropHost::InkDropMode::ON);
}

TEST_F(AppMenuSearchBarViewTest, MouseAndKeyboardInteractions) {
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* search_bar =
      widget->SetContentsView(std::make_unique<AppMenuSearchBarView>());
  widget->Show();

  views::Textfield* search_field = GetSearchField(search_bar);
  views::View* icon = GetSearchIcon(search_bar);

  // Starts unfocused when added to a widget so menu mnemonics remain active.
  EXPECT_FALSE(search_field->HasFocus());

  // Mouse press focuses the search field.
  EXPECT_TRUE(search_field->OnMousePressed(ui::MouseEvent(
      ui::EventType::kMousePressed, gfx::Point(), gfx::Point(),
      base::TimeTicks(), ui::EF_LEFT_MOUSE_BUTTON, ui::EF_LEFT_MOUSE_BUTTON)));
  EXPECT_TRUE(search_field->HasFocus());

  // Insert text and verify Backspace deletes the previous character.
  search_field->InsertOrReplaceText(u"ab");
  EXPECT_EQ(search_bar->GetText(), u"ab");
  EXPECT_TRUE(icon->GetVisible());

  ui::KeyEvent backspace_event(ui::EventType::kKeyPressed, ui::VKEY_BACK,
                               ui::EF_NONE);
  EXPECT_TRUE(
      static_cast<views::View*>(search_field)->OnKeyPressed(backspace_event));
  EXPECT_EQ(search_bar->GetText(), u"a");

  // Pressing Escape when text is non-empty clears the text and consumes the key
  // so the hosting menu stays open.
  ui::KeyEvent escape_event(ui::EventType::kKeyPressed, ui::VKEY_ESCAPE,
                            ui::EF_NONE);
  EXPECT_TRUE(
      static_cast<views::View*>(search_field)->OnKeyPressed(escape_event));
  EXPECT_TRUE(search_bar->GetText().empty());

  // Pressing Escape when text is already empty is not consumed so the hosting
  // menu can close.
  EXPECT_FALSE(
      static_cast<views::View*>(search_field)->OnKeyPressed(escape_event));
}

TEST_F(AppMenuSearchBarViewTest, SearchIconStaysVisibleWithQuery) {
  auto search_bar = std::make_unique<AppMenuSearchBarView>();
  views::View* icon = GetSearchIcon(search_bar.get());
  ASSERT_NE(icon, nullptr);
  EXPECT_TRUE(icon->GetVisible());

  search_bar->SetText(u"downloads");
  EXPECT_TRUE(icon->GetVisible());

  search_bar->SetText(u"");
  EXPECT_TRUE(icon->GetVisible());
}

TEST_F(AppMenuSearchBarViewTest, ClearButtonClearsText) {
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* search_bar =
      widget->SetContentsView(std::make_unique<AppMenuSearchBarView>());
  widget->Show();
  views::Button* clear_button = GetClearButton(search_bar);
  ASSERT_NE(clear_button, nullptr);
  EXPECT_FALSE(clear_button->GetVisible());
  EXPECT_EQ(clear_button->GetFocusBehavior(),
            views::View::FocusBehavior::NEVER);
  EXPECT_EQ(clear_button->GetTooltipText(),
            l10n_util::GetStringUTF16(IDS_CLEAR_SEARCH));
  EXPECT_EQ(clear_button->GetViewAccessibility().GetCachedName(),
            l10n_util::GetStringUTF16(IDS_CLEAR_SEARCH));

  search_bar->SetText(u"downloads");
  EXPECT_TRUE(clear_button->GetVisible());

  int query_changed_count = 0;
  base::CallbackListSubscription query_sub = search_bar->AddQueryChangedCallback(
      base::BindLambdaForTesting([&]() { ++query_changed_count; }));

  views::test::ButtonTestApi(clear_button).NotifyDefaultMouseClick();
  EXPECT_TRUE(search_bar->GetText().empty());
  EXPECT_FALSE(clear_button->GetVisible());
  EXPECT_TRUE(GetSearchField(search_bar)->HasFocus());
  EXPECT_TRUE(GetSearchIcon(search_bar)->GetVisible());
  EXPECT_EQ(query_changed_count, 1);
}

// Regression test: replacing an IME composition is one change of the query,
// and committing it unchanged is none. The query changed callback must not run
// for the empty text the textfield passes through while it removes the old
// composition, which looks like a cleared query. Programmatic changes and the
// accessibility kSetValue action count as changes too, but only when the text
// differs.
TEST_F(AppMenuSearchBarViewTest,
       ImeCompositionChangeNotifiesOnceWithFinalText) {
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* search_bar =
      widget->SetContentsView(std::make_unique<AppMenuSearchBarView>());
  widget->Show();
  views::Textfield* search_field = GetSearchField(search_bar);
  views::Button* clear_button = GetClearButton(search_bar);
  search_field->RequestFocus();

  std::vector<std::u16string> notified_texts;
  base::CallbackListSubscription subscription =
      search_bar->AddQueryChangedCallback(base::BindLambdaForTesting(
          [&]() { notified_texts.emplace_back(search_bar->GetText()); }));

  ui::CompositionText composition;
  composition.text = u"你和";
  search_field->SetCompositionText(composition);
  composition.text = u"你好";
  search_field->SetCompositionText(composition);
  EXPECT_THAT(notified_texts, testing::ElementsAre(u"你和", u"你好"));
  EXPECT_TRUE(clear_button->GetVisible());

  // Committing the composition unchanged is not a change of the query.
  search_field->InsertText(
      u"你好",
      ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  EXPECT_FALSE(search_field->HasCompositionText());
  EXPECT_THAT(notified_texts, testing::ElementsAre(u"你和", u"你好"));

  // Programmatic changes notify too, but only when the text changes.
  search_bar->SetText(u"你好");
  EXPECT_THAT(notified_texts, testing::ElementsAre(u"你和", u"你好"));
  search_bar->SetText(u"");
  EXPECT_THAT(notified_texts, testing::ElementsAre(u"你和", u"你好", u""));
  EXPECT_FALSE(clear_button->GetVisible());

  // Setting the value through the accessibility API changes the text without
  // a user edit, and still counts as a change of the query.
  ui::AXActionData action_data;
  action_data.action = ax::mojom::Action::kSetValue;
  action_data.value = "downloads";
  EXPECT_TRUE(search_field->HandleAccessibleAction(action_data));
  EXPECT_THAT(notified_texts,
              testing::ElementsAre(u"你和", u"你好", u"", u"downloads"));
  EXPECT_TRUE(clear_button->GetVisible());
}

TEST_F(AppMenuSearchBarViewTest, HoverHighlightHiddenWhileFocused) {
  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  widget->SetBounds(gfx::Rect(0, 0, 300, 100));
  auto* search_bar =
      widget->SetContentsView(std::make_unique<AppMenuSearchBarView>());
  widget->Show();
  widget->LayoutRootViewIfNecessary();

  views::Textfield* search_field = GetSearchField(search_bar);
  views::InkDropHost* ink_drop = views::InkDrop::Get(search_field);
  ui::test::EventGenerator generator(GetContext(), widget->GetNativeWindow());
  const gfx::Point inside = search_field->GetBoundsInScreen().CenterPoint();
  // Below the search bar, still inside the widget.
  const gfx::Point outside =
      widget->GetWindowBoundsInScreen().bottom_center() - gfx::Vector2d(0, 5);

  generator.MoveMouseTo(inside);
  EXPECT_TRUE(ink_drop->GetHighlighted());
  search_field->RequestFocus();
  ASSERT_TRUE(search_field->HasFocus());
  EXPECT_FALSE(ink_drop->GetHighlighted());
  search_field->GetFocusManager()->ClearFocus();
  ASSERT_FALSE(search_field->HasFocus());
  EXPECT_FALSE(ink_drop->GetHighlighted());
  generator.MoveMouseTo(outside);
  generator.MoveMouseTo(inside);
  EXPECT_TRUE(ink_drop->GetHighlighted());

  // Focus -> hover while focused -> blur: entering a focused field shows no
  // highlight, and blurring with the pointer still inside keeps it hidden
  // until the pointer exits and re-enters.
  generator.MoveMouseTo(outside);
  EXPECT_FALSE(ink_drop->GetHighlighted());
  search_field->RequestFocus();
  generator.MoveMouseTo(inside);
  EXPECT_FALSE(ink_drop->GetHighlighted());
  search_field->GetFocusManager()->ClearFocus();
  EXPECT_FALSE(ink_drop->GetHighlighted());
  generator.MoveMouseTo(outside);
  generator.MoveMouseTo(inside);
  EXPECT_TRUE(ink_drop->GetHighlighted());
}

TEST_F(AppMenuSearchBarViewTest, RtlLayoutMirrorsIcons) {
  base::i18n::ScopedDefaultIcuLocale scoped_locale(
      base::i18n::GetKnownLanguageTag("ar"));
  ASSERT_TRUE(base::i18n::IsRTL());

  auto widget = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  auto* search_bar =
      widget->SetContentsView(std::make_unique<AppMenuSearchBarView>());
  widget->SetBounds(gfx::Rect(0, 0, 200, 40));
  widget->LayoutRootViewIfNecessary();

  views::Textfield* search_field = GetSearchField(search_bar);
  views::View* search_icon = GetSearchIcon(search_bar);
  views::Button* clear_button = GetClearButton(search_bar);

  EXPECT_GT(search_icon->GetMirroredBounds().x(), search_field->width() / 2);
  EXPECT_LT(clear_button->GetMirroredBounds().right(),
            search_field->width() / 2);
}

TEST_F(AppMenuSearchBarViewTest, FocusSourceLogsMouseOrTouchOnMousePress) {
  base::HistogramTester histogram_tester;
  ShownSearchBar bar = ShowSearchBar();
  ASSERT_FALSE(bar.search_field->HasFocus());

  EXPECT_TRUE(SendLeftMousePress(bar.search_field));
  EXPECT_TRUE(bar.search_field->HasFocus());

  histogram_tester.ExpectUniqueSample(
      "WrenchMenu.Search.FocusSource",
      WrenchMenuSearchFocusSource::kMouseOrTouch, 1);
}

TEST_F(AppMenuSearchBarViewTest, FocusSourceLogsMouseOrTouchOnGestureTap) {
  base::HistogramTester histogram_tester;
  ShownSearchBar bar = ShowSearchBar();
  ASSERT_FALSE(bar.search_field->HasFocus());

  ui::GestureEvent tap_event(
      0, 0, ui::EF_NONE, base::TimeTicks(),
      ui::GestureEventDetails(ui::EventType::kGestureTap));
  bar.search_field->OnGestureEvent(&tap_event);
  EXPECT_TRUE(bar.search_field->HasFocus());

  histogram_tester.ExpectUniqueSample(
      "WrenchMenu.Search.FocusSource",
      WrenchMenuSearchFocusSource::kMouseOrTouch, 1);
}

TEST_F(AppMenuSearchBarViewTest, FocusSourceLogsKeyboardAndResetsFailedPress) {
  base::HistogramTester histogram_tester;
  ShownSearchBar bar = ShowSearchBar();
  ASSERT_FALSE(bar.search_field->HasFocus());

  // A mouse press that does not focus must not leak pointer state into a
  // subsequent keyboard focus.
  bar.search_field->SetEnabled(false);
  SendLeftMousePress(bar.search_field);
  ASSERT_FALSE(bar.search_field->HasFocus());
  bar.search_field->SetEnabled(true);

  bar.widget->GetFocusManager()->AdvanceFocus(/*reverse=*/false);
  ASSERT_TRUE(bar.search_field->HasFocus());

  histogram_tester.ExpectUniqueSample("WrenchMenu.Search.FocusSource",
                                      WrenchMenuSearchFocusSource::kKeyboard,
                                      1);
}

TEST_F(AppMenuSearchBarViewTest,
       FocusSourceNotDoubleLoggedOnPreserveSearchBarFocusRebuild) {
  base::HistogramTester histogram_tester;
  auto owner_widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
  owner_widget->Show();
  ShownSearchBar bar = ShowSearchBar();

  AppMenuFocusController focus_controller(owner_widget.get(), bar.search_bar);

  EXPECT_TRUE(SendLeftMousePress(bar.search_field));
  ASSERT_TRUE(bar.search_field->HasFocus());

  // Simulate two search result menu rebuilds preserving focus.
  for (int i = 0; i < 2; ++i) {
    base::ScopedClosureRunner preserve_focus =
        focus_controller.PreserveSearchBarFocus();
    bar.widget->GetFocusManager()->ClearFocus();
    ASSERT_FALSE(bar.search_field->HasFocus());
  }
  EXPECT_TRUE(bar.search_field->HasFocus());

  histogram_tester.ExpectUniqueSample(
      "WrenchMenu.Search.FocusSource",
      WrenchMenuSearchFocusSource::kMouseOrTouch, 1);
}

TEST_F(AppMenuSearchBarViewTest, ClearMethodLogsClearButtonOnce) {
  base::HistogramTester histogram_tester;
  ShownSearchBar bar = ShowSearchBar();
  bar.search_field->RequestFocus();
  bar.search_field->InsertOrReplaceText(u"downloads");

  views::Button* clear_button = GetClearButton(bar.search_bar);
  ASSERT_TRUE(clear_button->GetVisible());
  views::test::ButtonTestApi(clear_button).NotifyDefaultMouseClick();

  EXPECT_TRUE(bar.search_bar->GetText().empty());
  histogram_tester.ExpectUniqueSample("WrenchMenu.Search.ClearMethod",
                                      WrenchMenuSearchClearMethod::kClearButton,
                                      1);
}

TEST_F(AppMenuSearchBarViewTest, ClearMethodLogsEscapeKeyOnce) {
  base::HistogramTester histogram_tester;
  ShownSearchBar bar = ShowSearchBar();
  bar.search_field->RequestFocus();
  bar.search_field->InsertOrReplaceText(u"downloads");

  EXPECT_TRUE(SendKeyPress(bar.search_field, ui::VKEY_ESCAPE));
  EXPECT_TRUE(bar.search_bar->GetText().empty());

  // A second Escape on an already-empty query must not log another clear.
  EXPECT_FALSE(SendKeyPress(bar.search_field, ui::VKEY_ESCAPE));
  histogram_tester.ExpectUniqueSample("WrenchMenu.Search.ClearMethod",
                                      WrenchMenuSearchClearMethod::kEscapeKey,
                                      1);
}

TEST_F(AppMenuSearchBarViewTest, ClearMethodLogsBackspaceOrEditWhenEmpty) {
  base::HistogramTester histogram_tester;
  ShownSearchBar bar = ShowSearchBar();
  bar.search_field->RequestFocus();
  bar.search_field->InsertOrReplaceText(u"ab");

  EXPECT_TRUE(SendKeyPress(bar.search_field, ui::VKEY_BACK));
  EXPECT_EQ(bar.search_bar->GetText(), u"a");
  histogram_tester.ExpectTotalCount("WrenchMenu.Search.ClearMethod", 0);

  EXPECT_TRUE(SendKeyPress(bar.search_field, ui::VKEY_BACK));
  EXPECT_TRUE(bar.search_bar->GetText().empty());
  histogram_tester.ExpectUniqueSample(
      "WrenchMenu.Search.ClearMethod",
      WrenchMenuSearchClearMethod::kBackspaceOrEdit, 1);
}

TEST_F(AppMenuSearchBarViewTest,
       QueryRefinementCountNotEmittedWithoutMinLengthQuery) {
  base::HistogramTester histogram_tester;
  ShownSearchBar bar = ShowSearchBar();
  bar.search_field->RequestFocus();
  bar.search_field->InsertOrReplaceText(u"a");
  bar.search_bar->SetText(u"   ");
  bar.Close();

  histogram_tester.ExpectTotalCount("WrenchMenu.Search.QueryRefinementCount",
                                    0);
}

TEST_F(AppMenuSearchBarViewTest, QueryRefinementCountLogsZeroForPrefixTyping) {
  base::HistogramTester histogram_tester;
  ShownSearchBar bar = ShowSearchBar();
  bar.search_field->RequestFocus();
  for (const char16_t* ch : {u"b", u"o", u"o", u"k", u" "}) {
    bar.search_field->InsertOrReplaceText(ch);
  }
  bar.Close();

  histogram_tester.ExpectUniqueSample("WrenchMenu.Search.QueryRefinementCount",
                                      0, 1);
}

TEST_F(AppMenuSearchBarViewTest,
       QueryRefinementCountCountsNonPrefixEditsAndIgnoresClear) {
  base::HistogramTester histogram_tester;
  ShownSearchBar bar = ShowSearchBar();
  bar.search_field->RequestFocus();
  for (std::u16string_view query : {u"b", u"bo", u"boo", u"book"}) {
    bar.search_bar->SetText(query);
  }

  // Three non-prefix edits via backspace: "book"->"boo", "boo"->"bo",
  // "bo"->"b".
  for (int i = 0; i < 3; ++i) {
    EXPECT_TRUE(SendKeyPress(bar.search_field, ui::VKEY_BACK));
  }
  ASSERT_EQ(bar.search_bar->GetText(), u"b");

  // Re-typing from a 1-char query does not count as a refinement.
  bar.search_bar->SetText(u"ba");
  bar.search_bar->SetText(u"bar");

  // Direct replacement of a >=2-char query with a non-prefix query counts (+1).
  bar.search_bar->SetText(u"hist");

  // Clearing to empty does not count as a refinement.
  EXPECT_TRUE(SendKeyPress(bar.search_field, ui::VKEY_ESCAPE));
  ASSERT_TRUE(bar.search_bar->GetText().empty());

  // Subsequent pure prefix typing does not add refinements.
  for (std::u16string_view query : {u"s", u"se", u"set"}) {
    bar.search_bar->SetText(query);
  }

  bar.Close();

  histogram_tester.ExpectUniqueSample("WrenchMenu.Search.QueryRefinementCount",
                                      4, 1);
}

TEST_F(AppMenuSearchBarViewTest,
       ImeCompositionIgnoredForRefinementsUntilCommitted) {
  base::HistogramTester histogram_tester;
  ShownSearchBar bar = ShowSearchBar();
  bar.search_field->RequestFocus();

  ui::CompositionText composition;
  composition.text = u"ni";
  bar.search_field->SetCompositionText(composition);
  composition.text = u"你和";
  bar.search_field->SetCompositionText(composition);
  composition.text = u"你好";
  bar.search_field->SetCompositionText(composition);

  // Committing the composition unchanged starts tracking without counting the
  // intermediate candidate switches as refinements.
  bar.search_field->InsertText(
      u"你好",
      ui::TextInputClient::InsertTextCursorBehavior::kMoveCursorAfterText);
  ASSERT_FALSE(bar.search_field->HasCompositionText());
  ASSERT_EQ(bar.search_bar->GetText(), u"你好");

  // Replacing the committed query via a new IME composition counts as a single
  // refinement once committed, regardless of intermediate candidates.
  bar.search_field->SelectAll(/*reversed=*/false);
  composition.text = u"li";
  bar.search_field->SetCompositionText(composition);
  composition.text = u"力时";
  bar.search_field->SetCompositionText(composition);
  composition.text = u"历史";
  bar.search_field->SetCompositionText(composition);
  bar.search_field->ConfirmCompositionText(/*keep_selection=*/false);
  ASSERT_FALSE(bar.search_field->HasCompositionText());
  ASSERT_EQ(bar.search_bar->GetText(), u"历史");

  bar.Close();

  histogram_tester.ExpectUniqueSample("WrenchMenu.Search.QueryRefinementCount",
                                      1, 1);
  histogram_tester.ExpectTotalCount("WrenchMenu.Search.ClearMethod", 0);
}

TEST_F(AppMenuSearchBarViewTest,
       CanceledImeCompositionDoesNotLogClearOrRefinement) {
  base::HistogramTester histogram_tester;
  ShownSearchBar bar = ShowSearchBar();
  bar.search_field->RequestFocus();

  ui::CompositionText composition;
  composition.text = u"nih";
  bar.search_field->SetCompositionText(composition);
  ASSERT_TRUE(bar.search_field->HasCompositionText());

  bar.search_field->ClearCompositionText();
  ASSERT_FALSE(bar.search_field->HasCompositionText());
  ASSERT_TRUE(bar.search_bar->GetText().empty());

  bar.Close();

  histogram_tester.ExpectTotalCount("WrenchMenu.Search.ClearMethod", 0);
  histogram_tester.ExpectTotalCount("WrenchMenu.Search.QueryRefinementCount",
                                    0);
}

TEST_F(AppMenuSearchBarViewTest,
       TextChangeAfterRecordSessionMetricsDoesNotCrashOrDoubleLog) {
  base::HistogramTester histogram_tester;
  ShownSearchBar bar = ShowSearchBar();
  bar.search_field->RequestFocus();
  bar.search_bar->SetText(u"book");

  // Simulate ActionAppMenu::OnMenuClosed() recording session metrics while the
  // search bar remains alive in the detached submenu container.
  bar.search_bar->RecordSessionMetrics();
  histogram_tester.ExpectUniqueSample("WrenchMenu.Search.QueryRefinementCount",
                                      0, 1);

  // A subsequent text update to a 1-character query (e.g. via accessibility
  // kSetValue) must not hit CHECK(query_refinement_count_.has_value()).
  ui::AXActionData action_data;
  action_data.action = ax::mojom::Action::kSetValue;
  action_data.value = "a";
  EXPECT_TRUE(bar.search_field->HandleAccessibleAction(action_data));

  bar.Close();
  histogram_tester.ExpectUniqueSample("WrenchMenu.Search.QueryRefinementCount",
                                      0, 1);
}

TEST_F(AppMenuSearchBarViewTest, TruncatesQueryAtMaxLength) {
  ShownSearchBar bar = ShowSearchBar();
  bar.search_field->RequestFocus();

  constexpr size_t kMax = AppMenuSearchBarView::kMaxQueryLength;
  const std::u16string at_limit(kMax, u'a');
  const std::u16string over_limit = at_limit + u"xyz";

  // Programmatic SetText() truncates at kMaxQueryLength.
  bar.search_bar->SetText(over_limit);
  EXPECT_EQ(bar.search_bar->GetText(), at_limit);

  // User edits beyond kMaxQueryLength are truncated and do not fire redundant
  // query-changed notifications when the truncated text is unchanged.
  int query_changed_count = 0;
  base::CallbackListSubscription subscription =
      bar.search_bar->AddQueryChangedCallback(
          base::BindLambdaForTesting([&]() { ++query_changed_count; }));
  bar.search_field->InsertOrReplaceText(u"z");
  EXPECT_EQ(bar.search_bar->GetText(), at_limit);
  EXPECT_EQ(query_changed_count, 0);

  // Truncation does not split a UTF-16 surrogate pair at the boundary.
  const std::u16string prefix(kMax - 1, u'b');
  bar.search_bar->SetText(prefix + u"\U0001F600");
  EXPECT_EQ(bar.search_bar->GetText(), prefix);
  EXPECT_EQ(query_changed_count, 1);

  // Accessibility kSetValue is also truncated.
  ui::AXActionData action_data;
  action_data.action = ax::mojom::Action::kSetValue;
  action_data.value = std::string(kMax + 10, 'c');
  EXPECT_TRUE(bar.search_field->HandleAccessibleAction(action_data));
  EXPECT_EQ(bar.search_bar->GetText(), std::u16string(kMax, u'c'));
  EXPECT_EQ(query_changed_count, 2);

  // Inserting near the start when already at the cap preserves the cursor
  // position instead of jumping to the end.
  bar.search_bar->SetText(at_limit);
  bar.search_field->SetSelectedRange(gfx::Range(2));
  bar.search_field->InsertOrReplaceText(u"xy");
  EXPECT_EQ(bar.search_bar->GetText(),
            u"aaxy" + std::u16string(kMax - 4, u'a'));
  EXPECT_EQ(bar.search_field->GetCursorPosition(), 4u);

  // Active IME composition past kMaxQueryLength is not prematurely cancelled
  // and is truncated once confirmed.
  bar.search_bar->SetText(std::u16string(kMax - 1, u'd'));
  ui::CompositionText composition;
  composition.text = u"pinyin";
  bar.search_field->SetCompositionText(composition);
  EXPECT_TRUE(bar.search_field->HasCompositionText());
  EXPECT_EQ(bar.search_bar->GetText().size(), kMax - 1 + 6);
  bar.search_field->ConfirmCompositionText(/*keep_selection=*/false);
  EXPECT_FALSE(bar.search_field->HasCompositionText());
  EXPECT_EQ(bar.search_bar->GetText(), std::u16string(kMax - 1, u'd') + u"p");
}

}  // namespace
