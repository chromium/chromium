// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/app_menu/app_menu_search_bar_view.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "base/auto_reset.h"
#include "base/check.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/i18n/char_iterator.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/fuzzy_search/fuzzy_finder.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/grit/generated_resources.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/events/event.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/range/range.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/animation/ink_drop.h"
#include "ui/views/animation/ink_drop_host.h"
#include "ui/views/border.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/highlight_path_generator.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/separator.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/textfield/textfield_controller.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/view_class_properties.h"

namespace {

constexpr int kVerticalPadding = 6;
constexpr int kCornerRadius = 8;
constexpr int kIconPadding = 12;

constexpr char kFocusSourceHistogram[] = "WrenchMenu.Search.FocusSource";
constexpr char kClearMethodHistogram[] = "WrenchMenu.Search.ClearMethod";
constexpr char kQueryRefinementCountHistogram[] =
    "WrenchMenu.Search.QueryRefinementCount";

}  // namespace

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(AppMenuSearchBarView,
                                      kSearchIconElementId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(AppMenuSearchBarView,
                                      kClearButtonElementId);
DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(AppMenuSearchBarView,
                                      kSeparatorElementId);

class AppMenuSearchBarView::SearchField : public views::Textfield,
                                          public views::TextfieldController {
  METADATA_HEADER(SearchField, views::Textfield)

 public:
  SearchField();
  SearchField(const SearchField&) = delete;
  SearchField& operator=(const SearchField&) = delete;
  ~SearchField() override;

  // views::Textfield:
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  void Layout(PassKey) override;
  bool OnMousePressed(const ui::MouseEvent& event) override;
  void OnGestureEvent(ui::GestureEvent* event) override;
  void OnFocus() override;
  void OnBlur() override;
  bool HandleAccessibleAction(const ui::AXActionData& action_data) override;

  // views::TextfieldController:
  void ContentsChanged(views::Textfield* sender,
                       const std::u16string& new_contents) override;
  void OnAfterUserAction(views::Textfield* sender) override;
  bool HandleKeyEvent(views::Textfield* sender,
                      const ui::KeyEvent& key_event) override;

  // Sets the query programmatically. Runs the query changed callbacks, which
  // ContentsChanged() only runs for user edits.
  void SetQuery(std::u16string_view text);

  bool was_focused() const { return focus_history_ != FocusHistory::kNone; }
  bool was_focused_by_pointer() const {
    return focus_history_ == FocusHistory::kPointer;
  }

  // Runs `callback` once per change of the query, with the final text. The
  // textfield's own text changed callbacks also run for the intermediate
  // states of an edit, such as the empty text an IME composition update
  // passes through between removing the old composition and inserting the
  // new one.
  [[nodiscard]] base::CallbackListSubscription AddQueryChangedCallback(
      base::RepeatingClosure callback);

  // Records end-of-session UMA metrics and resets their state so later
  // destruction does not double-log.
  void RecordSessionMetrics();

 private:
  enum class FocusHistory {
    kNone,
    kNonPointer,
    kPointer,
  };

  // Empties the query and keeps the search bar focused.
  void ClearQuery(WrenchMenuSearchClearMethod method);

  // Runs the query changed callbacks if the text differs from the one they
  // last saw. An edit that leaves the text as it was, such as committing a
  // composition unchanged, is not a change of the query.
  void NotifyIfQueryChanged(
      std::optional<WrenchMenuSearchClearMethod> clear_method = std::nullopt);

  // Enforces `kMaxQueryLength` without splitting a UTF-16 surrogate pair.
  void TruncateIfNeeded();

  // Tracks clear and refinement metrics against committed text only, ignoring
  // uncommitted IME compositions.
  void UpdateMetricsForCommittedText(
      std::optional<WrenchMenuSearchClearMethod> clear_method);

  // Shows the clear button only while there is a query.
  void UpdateClearButtonVisibility();

  raw_ptr<views::ImageView> search_icon_ = nullptr;
  raw_ptr<views::ImageButton> clear_button_ = nullptr;
  base::RepeatingClosureList query_changed_callbacks_;
  // The text the query changed callbacks last ran for.
  std::u16string notified_query_;
  FocusHistory focus_history_ = FocusHistory::kNone;
  // Last committed text seen by UMA metric tracking.
  std::u16string committed_query_;
  // Preserving focus across search-result rebuilds calls RequestFocus() again;
  // log FocusSource only on the first focus.
  bool initial_focus_logged_ = false;
  // True while handling a mouse press or gesture so OnFocus() classifies
  // pointer focus without leaking into later keyboard focus.
  bool pending_pointer_focus_ = false;
  // True after RecordSessionMetrics() ends the session; suppresses late
  // metric updates before view teardown.
  bool session_metrics_recorded_ = false;
  // Initialized once a trimmed committed query meets
  // FuzzyFinder::HasMinQueryLength(); emitted on menu close or teardown.
  std::optional<int> query_refinement_count_;
};

AppMenuSearchBarView::SearchField::SearchField() {
  set_controller(this);

  const auto* provider = ChromeLayoutProvider::Get();
  int icon_size =
      provider->GetDistanceMetric(DISTANCE_ACTION_APP_MENU_DEFAULT_ICON_SIZE);
  int icon_text_spacing = provider->GetDistanceMetric(
      DISTANCE_ACTION_APP_MENU_SEARCH_ICON_TEXT_SPACING);
  // Leaves room for the leading icon and the clear button.
  int horizontal_inset = kIconPadding + icon_size + icon_text_spacing;

  SetPlaceholderText(
      l10n_util::GetStringUTF16(IDS_APP_MENU_SEARCH_PLACEHOLDER));
  GetViewAccessibility().SetName(
      l10n_util::GetStringUTF16(IDS_APP_MENU_SEARCH_PLACEHOLDER));
  SetPlaceholderTextColorId(ui::kColorTextfieldForegroundPlaceholder);
  SetBorder(views::CreateEmptyBorder(
      gfx::Insets::VH(kVerticalPadding, horizontal_inset)));
  SetBackgroundColor(SK_ColorTRANSPARENT);

  auto search_icon =
      std::make_unique<views::ImageView>(ui::ImageModel::FromVectorIcon(
          features::IsRoundedIconsEnabled()
              ? vector_icons::kSearchIcon
              : vector_icons::kSearchChromeRefreshOldIcon,
          ui::kColorIcon, icon_size));
  search_icon->SetCanProcessEventsWithinSubtree(false);
  search_icon->SetProperty(views::kElementIdentifierKey, kSearchIconElementId);
  search_icon_ = AddChildView(std::move(search_icon));

  auto clear_button = views::CreateVectorImageButtonWithNativeTheme(
      base::BindRepeating(&SearchField::ClearQuery, base::Unretained(this),
                          WrenchMenuSearchClearMethod::kClearButton),
      features::IsRoundedIconsEnabled()
          ? vector_icons::kCloseIcon
          : vector_icons::kCloseChromeRefreshOldIcon,
      icon_size);
  clear_button->GetViewAccessibility().SetName(
      l10n_util::GetStringUTF16(IDS_CLEAR_SEARCH));
  clear_button->SetTooltipText(l10n_util::GetStringUTF16(IDS_CLEAR_SEARCH));
  clear_button->SetVisible(false);
  clear_button->SetFocusBehavior(FocusBehavior::NEVER);
  clear_button->SetProperty(views::kElementIdentifierKey,
                            kClearButtonElementId);
  views::InstallCircleHighlightPathGenerator(clear_button.get());
  clear_button_ = AddChildView(std::move(clear_button));

  views::InkDrop::Get(this)->SetBaseColor(ui::kColorSysStateHoverOnSubtle);
  views::InstallRoundRectHighlightPathGenerator(this, gfx::Insets(),
                                                kCornerRadius);
}

AppMenuSearchBarView::SearchField::~SearchField() {
  RecordSessionMetrics();
}

gfx::Size AppMenuSearchBarView::SearchField::CalculatePreferredSize(
    const views::SizeBounds& available_size) const {
  gfx::Size size = views::Textfield::CalculatePreferredSize(available_size);
  const int icon_size = ChromeLayoutProvider::Get()->GetDistanceMetric(
      DISTANCE_ACTION_APP_MENU_DEFAULT_ICON_SIZE);
  size.set_height(std::max(icon_size, GetFontList().GetHeight()) +
                  GetInsets().height());
  return size;
}

void AppMenuSearchBarView::SearchField::Layout(PassKey) {
  LayoutSuperclass<views::Textfield>(this);
  const int icon_size = ChromeLayoutProvider::Get()->GetDistanceMetric(
      DISTANCE_ACTION_APP_MENU_DEFAULT_ICON_SIZE);
  const gfx::Rect leading_bounds(kIconPadding, (height() - icon_size) / 2,
                                 icon_size, icon_size);

  search_icon_->SetBoundsRect(leading_bounds);
  clear_button_->SetBoundsRect(gfx::Rect(width() - kIconPadding - icon_size,
                                         leading_bounds.y(), icon_size,
                                         icon_size));
}

bool AppMenuSearchBarView::SearchField::OnMousePressed(
    const ui::MouseEvent& event) {
  base::AutoReset<bool> pointer_focus(&pending_pointer_focus_, true);
  const bool handled = views::Textfield::OnMousePressed(event);
  if (HasFocus()) {
    focus_history_ = FocusHistory::kPointer;
  }
  return handled;
}

void AppMenuSearchBarView::SearchField::OnGestureEvent(
    ui::GestureEvent* event) {
  base::AutoReset<bool> pointer_focus(&pending_pointer_focus_, true);
  views::Textfield::OnGestureEvent(event);
  if (event->type() == ui::EventType::kGestureTap && HasFocus()) {
    focus_history_ = FocusHistory::kPointer;
  }
}

void AppMenuSearchBarView::SearchField::OnFocus() {
  views::Textfield::OnFocus();
  if (pending_pointer_focus_) {
    focus_history_ = FocusHistory::kPointer;
  } else if (focus_history_ == FocusHistory::kNone) {
    focus_history_ = FocusHistory::kNonPointer;
  }
  if (!session_metrics_recorded_ && !initial_focus_logged_) {
    initial_focus_logged_ = true;
    base::UmaHistogramEnumeration(
        kFocusSourceHistogram, pending_pointer_focus_
                                   ? WrenchMenuSearchFocusSource::kMouseOrTouch
                                   : WrenchMenuSearchFocusSource::kKeyboard);
  }
  if (auto* ink_drop = views::InkDrop::Get(this)) {
    ink_drop->SetMode(views::InkDropHost::InkDropMode::OFF);
  }
}

void AppMenuSearchBarView::SearchField::OnBlur() {
  views::Textfield::OnBlur();
  if (auto* ink_drop = views::InkDrop::Get(this)) {
    ink_drop->SetMode(views::InkDropHost::InkDropMode::ON);
  }
}

bool AppMenuSearchBarView::SearchField::HandleAccessibleAction(
    const ui::AXActionData& action_data) {
  if (action_data.action == ax::mojom::Action::kSetValue && !GetReadOnly()) {
    // Handle kSetValue up front so we truncate before setting text (avoiding
    // shaping or announcing an untruncated string) and notify query callbacks,
    // which SetText() alone does not trigger.
    SetQuery(base::UTF8ToUTF16(action_data.value));
    ClearSelection();
    return true;
  }
  return views::Textfield::HandleAccessibleAction(action_data);
}

void AppMenuSearchBarView::SearchField::ContentsChanged(
    views::Textfield* sender,
    const std::u16string& new_contents) {
  TruncateIfNeeded();
  NotifyIfQueryChanged();
}

void AppMenuSearchBarView::SearchField::OnAfterUserAction(
    views::Textfield* sender) {
  // Mouse clicks can confirm an active IME composition via
  // OnBeforePointerAction() without firing ContentsChanged().
  if (HasCompositionText() || GetText().size() <= kMaxQueryLength) {
    return;
  }
  TruncateIfNeeded();
  NotifyIfQueryChanged();
}

void AppMenuSearchBarView::SearchField::SetQuery(std::u16string_view text) {
  SetText(TruncateQuery(text));
  NotifyIfQueryChanged();
}

base::CallbackListSubscription
AppMenuSearchBarView::SearchField::AddQueryChangedCallback(
    base::RepeatingClosure callback) {
  return query_changed_callbacks_.Add(std::move(callback));
}

void AppMenuSearchBarView::SearchField::RecordSessionMetrics() {
  if (session_metrics_recorded_) {
    return;
  }
  session_metrics_recorded_ = true;
  if (query_refinement_count_.has_value()) {
    base::UmaHistogramCounts100(kQueryRefinementCountHistogram,
                                *query_refinement_count_);
    query_refinement_count_.reset();
  }
}

void AppMenuSearchBarView::SearchField::ClearQuery(
    WrenchMenuSearchClearMethod method) {
  SetText(std::u16string_view());
  NotifyIfQueryChanged(method);
  RequestFocus();
}

void AppMenuSearchBarView::SearchField::NotifyIfQueryChanged(
    std::optional<WrenchMenuSearchClearMethod> clear_method) {
  UpdateMetricsForCommittedText(clear_method);

  const std::u16string_view current_text = GetText();
  if (current_text == notified_query_) {
    return;
  }
  notified_query_ = std::u16string(current_text);
  UpdateClearButtonVisibility();
  query_changed_callbacks_.Notify();
}

void AppMenuSearchBarView::SearchField::TruncateIfNeeded() {
  // Do not interrupt an active IME composition; AppMenuSearchController still
  // caps queries during live composition, and truncation will run once the
  // composition is confirmed.
  if (HasCompositionText()) {
    return;
  }
  const std::u16string_view text = GetText();
  if (text.size() <= kMaxQueryLength) {
    return;
  }
  const std::u16string truncated(TruncateQuery(text));
  const size_t cursor_position =
      std::min(GetCursorPosition(), truncated.size());
  SetTextWithoutCaretBoundsChangeNotification(truncated, cursor_position);
  SetSelectedRange(gfx::Range(cursor_position));
}

void AppMenuSearchBarView::SearchField::UpdateMetricsForCommittedText(
    std::optional<WrenchMenuSearchClearMethod> clear_method) {
  if (session_metrics_recorded_ || HasCompositionText()) {
    return;
  }
  const std::u16string_view current_text = GetText();
  if (current_text == committed_query_) {
    return;
  }
  const std::u16string previous_query = std::move(committed_query_);
  committed_query_ = std::u16string(current_text);

  if (!previous_query.empty() && committed_query_.empty()) {
    base::UmaHistogramEnumeration(
        kClearMethodHistogram,
        clear_method.value_or(WrenchMenuSearchClearMethod::kBackspaceOrEdit));
  }

  const std::u16string_view prev_trimmed =
      base::TrimWhitespace(previous_query, base::TRIM_ALL);
  const std::u16string_view new_trimmed =
      base::TrimWhitespace(committed_query_, base::TRIM_ALL);
  if (FuzzyFinder::HasMinQueryLength(new_trimmed) &&
      !query_refinement_count_.has_value()) {
    query_refinement_count_ = 0;
  }
  if (FuzzyFinder::HasMinQueryLength(prev_trimmed) && !new_trimmed.empty() &&
      new_trimmed != prev_trimmed && !new_trimmed.starts_with(prev_trimmed)) {
    CHECK(query_refinement_count_.has_value());
    ++(*query_refinement_count_);
  }
}

void AppMenuSearchBarView::SearchField::UpdateClearButtonVisibility() {
  clear_button_->SetVisible(!GetText().empty());
}

bool AppMenuSearchBarView::SearchField::HandleKeyEvent(
    views::Textfield* sender,
    const ui::KeyEvent& key_event) {
  if (key_event.type() == ui::EventType::kKeyPressed &&
      key_event.key_code() == ui::VKEY_ESCAPE && !key_event.IsShiftDown() &&
      !key_event.IsControlDown() && !key_event.IsAltDown() &&
      !key_event.IsCommandDown() && !GetText().empty()) {
    ClearQuery(WrenchMenuSearchClearMethod::kEscapeKey);
    return true;
  }
  return false;
}

BEGIN_METADATA(AppMenuSearchBarView, SearchField)
END_METADATA

// static
std::u16string_view AppMenuSearchBarView::TruncateQuery(
    std::u16string_view text) {
  if (text.size() <= kMaxQueryLength) {
    return text;
  }
  const size_t cut =
      base::i18n::UTF16CharIterator::LowerBound(text, kMaxQueryLength)
          .array_pos();
  return text.substr(0, cut);
}

AppMenuSearchBarView::AppMenuSearchBarView() {
  const auto* provider = ChromeLayoutProvider::Get();
  SetOrientation(views::BoxLayout::Orientation::kVertical);

  search_field_ = AddChildView(std::make_unique<SearchField>());
  search_field_->SetProperty(views::kElementIdentifierKey,
                             kSearchFieldElementId);
  search_field_->SetProperty(
      views::kMarginsKey,
      provider->GetInsetsMetric(INSETS_ACTION_APP_MENU_SEARCH_BAR_MARGIN));

  // The separator spans the full width of the menu.
  auto* separator = AddChildView(std::make_unique<views::Separator>());
  separator->SetProperty(views::kElementIdentifierKey, kSeparatorElementId);
  separator->SetOrientation(views::Separator::Orientation::kHorizontal);
  separator->SetColorId(kColorAppMenuSeparator);
  separator->SetProperty(
      views::kMarginsKey,
      gfx::Insets::TLBR(
          0, 0,
          provider->GetDistanceMetric(
              DISTANCE_ACTION_APP_MENU_SEARCH_SEPARATOR_BOTTOM_MARGIN),
          0));
}

AppMenuSearchBarView::~AppMenuSearchBarView() = default;

std::u16string_view AppMenuSearchBarView::GetText() const {
  return search_field_->GetText();
}

void AppMenuSearchBarView::SetText(std::u16string_view text) {
  search_field_->SetQuery(text);
}

bool AppMenuSearchBarView::was_focused() const {
  return search_field_->was_focused();
}

bool AppMenuSearchBarView::was_focused_by_pointer() const {
  return search_field_->was_focused_by_pointer();
}

base::CallbackListSubscription AppMenuSearchBarView::AddQueryChangedCallback(
    base::RepeatingClosure callback) {
  return search_field_->AddQueryChangedCallback(std::move(callback));
}

void AppMenuSearchBarView::RecordSessionMetrics() {
  search_field_->RecordSessionMetrics();
}

BEGIN_METADATA(AppMenuSearchBarView)
END_METADATA
