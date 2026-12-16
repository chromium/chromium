// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/agents/agent_task_permission_dialog.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/grit/generated_resources.h"
#include "components/constrained_window/constrained_window_views.h"
#include "components/strings/grit/components_strings.h"
#include "components/tabs/public/tab_interface.h"
#include "components/url_formatter/elide_url.h"
#include "components/vector_icons/vector_icons.h"
#include "ui/base/base_window.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/models/dialog_model.h"
#include "ui/base/models/image_model.h"
#include "ui/base/models/simple_combobox_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/color/color_id.h"
#include "ui/compositor/layer.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/text_constants.h"
#include "ui/gfx/text_elider.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/bubble/bubble_dialog_model_host.h"
#include "ui/views/controls/button/checkbox.h"
#include "ui/views/controls/combobox/combobox.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/separator.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/style/typography.h"
#include "url/origin.h"

namespace agents {

namespace {

AgentTaskPermissionPromptCallback& GetPermissionPromptCallbackOverride() {
  static base::NoDestructor<AgentTaskPermissionPromptCallback> callback;
  return *callback;
}

constexpr int kCardCornerRadius = 12;
constexpr int kCardBorderThickness = 1;
constexpr int kMaxTabListHeight = 212;
constexpr int kTabFaviconSize = 16;
constexpr int kTabRowPaddingVertical = 6;
constexpr int kTabRowPaddingHorizontal = 12;
constexpr int kTabRowSpacing = 10;
constexpr int kSectionHeaderBottomSpacing = 6;
constexpr int kSummaryTopSpacing = 8;

constexpr size_t kReadOnlyIndex = 0;
constexpr size_t kReadWriteIndex = 1;

struct TabSelectionState {
  tabs::TabHandle handle;
  bool selected = true;
  bool allow_write = false;
};

using SharedTabStates = base::RefCountedData<std::vector<TabSelectionState>>;

std::u16string Truncate(std::u16string_view text, size_t max_length) {
  return gfx::TruncateString(
      base::CollapseWhitespace(text, /*trim_sequences_with_line_breaks=*/false),
      max_length, gfx::WORD_BREAK);
}

std::u16string BuildSelectionSummary(
    const std::vector<TabSelectionState>& states) {
  int selected_count = 0;
  bool has_read_only = false;
  bool has_read_write = false;
  for (const TabSelectionState& state : states) {
    if (!state.selected) {
      continue;
    }
    ++selected_count;
    if (state.allow_write) {
      has_read_write = true;
    } else {
      has_read_only = true;
    }
  }
  if (selected_count == 0) {
    return l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_SUMMARY_NONE);
  }
  int access_string_id = IDS_AGENTS_TASK_PERMISSION_ACCESS_READ_ONLY;
  if (has_read_only && has_read_write) {
    access_string_id = IDS_AGENTS_TASK_PERMISSION_ACCESS_MIXED;
  } else if (has_read_write) {
    access_string_id = IDS_AGENTS_TASK_PERMISSION_ACCESS_READ_WRITE;
  }
  return l10n_util::GetStringFUTF16(
      IDS_AGENTS_TASK_PERMISSION_SUMMARY_WITH_ACCESS,
      l10n_util::GetPluralStringFUTF16(IDS_AGENTS_TASK_PERMISSION_SELECTED_TABS,
                                       selected_count),
      l10n_util::GetStringUTF16(access_string_id));
}

// Owns the callback and runs it at most once, whichever way the dialog ends.
class AgentTaskPermissionDialogDelegate : public ui::DialogModelDelegate {
 public:
  AgentTaskPermissionDialogDelegate(AgentTaskPermissionCallback callback,
                                    scoped_refptr<SharedTabStates> tab_states)
      : callback_(std::move(callback)), tab_states_(std::move(tab_states)) {}
  AgentTaskPermissionDialogDelegate(const AgentTaskPermissionDialogDelegate&) =
      delete;
  AgentTaskPermissionDialogDelegate& operator=(
      const AgentTaskPermissionDialogDelegate&) = delete;
  ~AgentTaskPermissionDialogDelegate() override {
    Resolve(AgentTaskPermissionDecision::kDismissed);
  }

  void Resolve(AgentTaskPermissionDecision decision) {
    if (!callback_) {
      return;
    }
    AgentTaskPermissionResult result;
    result.decision = decision;
    if (decision == AgentTaskPermissionDecision::kAllowed && tab_states_) {
      for (const TabSelectionState& state : tab_states_->data) {
        if (!state.selected) {
          continue;
        }
        if (state.allow_write) {
          result.allowed_write_tabs.insert(state.handle);
        } else {
          result.allowed_read_tabs.insert(state.handle);
        }
      }
    }
    std::move(callback_).Run(std::move(result));
  }

 private:
  AgentTaskPermissionCallback callback_;
  scoped_refptr<SharedTabStates> tab_states_;
};

// Displays the "Your open tabs" rounded card with per-tab checkboxes, favicons,
// 2-line title/origin labels, Read only / Read & write comboboxes, and a live
// selection summary footer.
class TabPermissionsSectionView final : public views::BoxLayoutView {
 public:
  TabPermissionsSectionView(
      const std::vector<AgentTaskPermissionTab>& write_tabs,
      const std::vector<AgentTaskPermissionTab>& read_tabs,
      scoped_refptr<SharedTabStates> tab_states)
      : tab_states_(std::move(tab_states)) {
    SetOrientation(views::BoxLayout::Orientation::kVertical);

    auto header = std::make_unique<views::Label>(
        l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_TABS_HEADER),
        views::style::CONTEXT_DIALOG_BODY_TEXT,
        views::style::STYLE_BODY_4_MEDIUM);
    header->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    header->SetBorder(views::CreateEmptyBorder(
        gfx::Insets::TLBR(0, 0, kSectionHeaderBottomSpacing, 0)));
    AddChildView(std::move(header));

    auto card = std::make_unique<views::BoxLayoutView>();
    card->SetOrientation(views::BoxLayout::Orientation::kVertical);
    card->SetBackground(views::CreateRoundedRectBackground(ui::kColorSysSurface,
                                                           kCardCornerRadius));
    card->SetBorder(views::CreateRoundedRectBorder(
        kCardBorderThickness, kCardCornerRadius, ui::kColorSysNeutralOutline));

    auto scroll_view = std::make_unique<views::ScrollView>();
    scroll_view->ClipHeightTo(0, kMaxTabListHeight);
    // Paint an opaque card surface so subpixel-rendered row labels never hit a
    // transparent viewport or contents layer during painting.
    scroll_view->SetBackgroundColor(ui::kColorSysSurface);
    // Back the scroll view with a layer so rounded corners clip its opaque
    // background, scrolled rows, and scrollbar inside the card's border.
    scroll_view->SetPaintToLayer();
    // Inset the radius by the border width to follow the card's inner edge.
    scroll_view->layer()->SetRoundedCornerRadius(
        gfx::RoundedCornersF(kCardCornerRadius - kCardBorderThickness));
    scroll_view->SetHorizontalScrollBarMode(
        views::ScrollView::ScrollBarMode::kDisabled);
    // Keep ScrollView's default platform vertical scrollbar so overlay and
    // Cocoa themes receive the scrollbar implementation they expect.

    auto rows_container = std::make_unique<views::BoxLayoutView>();
    rows_container->SetOrientation(views::BoxLayout::Orientation::kVertical);

    auto add_row = [&](const AgentTaskPermissionTab& tab, bool allow_write) {
      const size_t row_index = tab_states_->data.size();
      tab_states_->data.push_back(TabSelectionState{
          .handle = tab.handle,
          .selected = true,
          .allow_write = allow_write,
      });

      if (row_index > 0) {
        rows_container->AddChildView(std::make_unique<views::Separator>());
      }

      auto row = std::make_unique<views::BoxLayoutView>();
      row->SetOrientation(views::BoxLayout::Orientation::kHorizontal);
      row->SetCrossAxisAlignment(views::BoxLayout::CrossAxisAlignment::kCenter);
      row->SetInsideBorderInsets(
          gfx::Insets::VH(kTabRowPaddingVertical, kTabRowPaddingHorizontal));
      row->SetBetweenChildSpacing(kTabRowSpacing);

      // Format the origin up front so untitled tabs can reuse it as a title.
      const std::u16string origin_text =
          url_formatter::FormatOriginForSecurityDisplay(
              tab.origin, url_formatter::SchemeDisplay::OMIT_CRYPTOGRAPHIC);
      // Collapse and bound the title before checking whether it is blank.
      std::u16string display_title = Truncate(tab.title, kMaxTabTitleLength);
      // Track origin reuse so the row avoids printing the same string twice.
      const bool used_origin_as_title =
          display_title.empty() && !origin_text.empty();
      // Prefer the origin when the tab has no title yet (e.g., while loading).
      if (used_origin_as_title) {
        display_title = origin_text;
      } else if (display_title.empty()) {
        // Fall back to a localized label when the tab origin is also opaque.
        display_title = l10n_util::GetStringUTF16(IDS_DEFAULT_TAB_TITLE);
      }

      auto checkbox = std::make_unique<views::Checkbox>();
      checkbox->SetChecked(true);
      checkbox->GetViewAccessibility().SetName(display_title);
      checkbox->SetCallback(
          base::BindRepeating(&TabPermissionsSectionView::OnCheckboxToggled,
                              base::Unretained(this), row_index));
      views::Checkbox* checkbox_ptr = row->AddChildView(std::move(checkbox));

      ui::ImageModel icon =
          tab.favicon.IsEmpty()
              ? ui::ImageModel::FromVectorIcon(vector_icons::kGlobeIcon,
                                               ui::kColorSysOnSurfaceSubtle,
                                               kTabFaviconSize)
              : tab.favicon;
      auto favicon_view = std::make_unique<views::ImageView>(icon);
      favicon_view->SetImageSize(gfx::Size(kTabFaviconSize, kTabFaviconSize));
      row->AddChildView(std::move(favicon_view));

      auto text_column = std::make_unique<views::BoxLayoutView>();
      text_column->SetOrientation(views::BoxLayout::Orientation::kVertical);

      auto title_label = std::make_unique<views::Label>(
          display_title, views::style::CONTEXT_DIALOG_BODY_TEXT,
          views::style::STYLE_BODY_3_MEDIUM);
      title_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
      title_label->SetElideBehavior(gfx::ELIDE_TAIL);
      text_column->AddChildView(std::move(title_label));

      // Omit the secondary origin line when it already serves as the title.
      if (!origin_text.empty() && !used_origin_as_title) {
        auto origin_label = std::make_unique<views::Label>(
            origin_text, views::style::CONTEXT_DIALOG_BODY_TEXT,
            views::style::STYLE_BODY_4);
        origin_label->SetEnabledColor(ui::kColorLabelForegroundSecondary);
        origin_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
        origin_label->SetElideBehavior(gfx::ELIDE_TAIL);
        text_column->AddChildView(std::move(origin_label));
      }

      views::View* text_column_ptr = row->AddChildView(std::move(text_column));
      row->SetFlexForView(text_column_ptr, 1);

      std::vector<ui::SimpleComboboxModel::Item> access_items;
      access_items.emplace_back(l10n_util::GetStringUTF16(
          IDS_AGENTS_TASK_PERMISSION_ACCESS_READ_ONLY));
      access_items.emplace_back(l10n_util::GetStringUTF16(
          IDS_AGENTS_TASK_PERMISSION_ACCESS_READ_WRITE));
      auto combobox = std::make_unique<views::Combobox>(
          std::make_unique<ui::SimpleComboboxModel>(std::move(access_items)));
      combobox->SetSelectedIndex(allow_write ? kReadWriteIndex
                                             : kReadOnlyIndex);
      combobox->GetViewAccessibility().SetName(l10n_util::GetStringFUTF16(
          IDS_AGENTS_TASK_PERMISSION_ACCESS_COMBOBOX_NAME, display_title));
      combobox->SetCallback(
          base::BindRepeating(&TabPermissionsSectionView::OnAccessLevelChanged,
                              base::Unretained(this), row_index));
      views::Combobox* combobox_ptr = row->AddChildView(std::move(combobox));

      rows_.push_back(RowControls{
          .checkbox = checkbox_ptr,
          .combobox = combobox_ptr,
      });
      rows_container->AddChildView(std::move(row));
    };

    for (const AgentTaskPermissionTab& tab : write_tabs) {
      add_row(tab, /*allow_write=*/true);
    }
    for (const AgentTaskPermissionTab& tab : read_tabs) {
      add_row(tab, /*allow_write=*/false);
    }

    scroll_view->SetContents(std::move(rows_container));
    card->AddChildView(std::move(scroll_view));
    AddChildView(std::move(card));

    auto summary = std::make_unique<views::Label>(
        BuildSelectionSummary(tab_states_->data),
        views::style::CONTEXT_DIALOG_BODY_TEXT, views::style::STYLE_BODY_4);
    summary->SetEnabledColor(ui::kColorLabelForegroundSecondary);
    summary->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    summary->SetBorder(views::CreateEmptyBorder(
        gfx::Insets::TLBR(kSummaryTopSpacing, 0, 0, 0)));
    summary_label_ = AddChildView(std::move(summary));
  }

  TabPermissionsSectionView(const TabPermissionsSectionView&) = delete;
  TabPermissionsSectionView& operator=(const TabPermissionsSectionView&) =
      delete;
  ~TabPermissionsSectionView() override = default;

 private:
  struct RowControls {
    raw_ptr<views::Checkbox> checkbox = nullptr;
    raw_ptr<views::Combobox> combobox = nullptr;
  };

  void OnCheckboxToggled(size_t row_index) {
    const bool checked = rows_[row_index].checkbox->GetChecked();
    tab_states_->data[row_index].selected = checked;
    rows_[row_index].combobox->SetEnabled(checked);
    UpdateSummary();
  }

  void OnAccessLevelChanged(size_t row_index) {
    std::optional<size_t> selected =
        rows_[row_index].combobox->GetSelectedIndex();
    tab_states_->data[row_index].allow_write =
        selected.has_value() && *selected == kReadWriteIndex;
    UpdateSummary();
  }

  void UpdateSummary() {
    summary_label_->SetText(BuildSelectionSummary(tab_states_->data));
  }

  scoped_refptr<SharedTabStates> tab_states_;
  std::vector<RowControls> rows_;
  raw_ptr<views::Label> summary_label_ = nullptr;
};

std::u16string FormatOrigins(const std::vector<url::Origin>& origins) {
  std::vector<std::u16string> lines;
  lines.reserve(origins.size());
  for (const url::Origin& origin : origins) {
    lines.push_back(url_formatter::FormatOriginForSecurityDisplay(origin));
  }
  return base::JoinString(lines, u"\n");
}

}  // namespace

std::unique_ptr<ui::DialogModel> CreateAgentTaskPermissionDialogModel(
    AgentTaskPermissionRequest request,
    AgentTaskPermissionCallback callback) {
  const bool has_tabs =
      !request.write_tabs.empty() || !request.read_tabs.empty();
  auto tab_states = base::MakeRefCounted<SharedTabStates>();

  auto delegate = std::make_unique<AgentTaskPermissionDialogDelegate>(
      std::move(callback), tab_states);
  // The model owns both the delegate and the callbacks bound to it.
  AgentTaskPermissionDialogDelegate* const delegate_ptr = delegate.get();
  auto resolve_with = [delegate_ptr](AgentTaskPermissionDecision decision) {
    return base::BindOnce(&AgentTaskPermissionDialogDelegate::Resolve,
                          base::Unretained(delegate_ptr), decision);
  };

  ui::DialogModel::Builder builder(std::move(delegate));
  builder.SetInternalName("AgentTaskPermissionDialog")
      .SetTitle(l10n_util::GetStringFUTF16(
          has_tabs ? IDS_AGENTS_TASK_PERMISSION_TABS_TITLE
                   : IDS_AGENTS_TASK_PERMISSION_TITLE,
          Truncate(request.agent_title, kMaxAgentTitleLength)));
  if (!request.agent_icon.IsEmpty()) {
    builder.SetIcon(request.agent_icon);
  }
  if (has_tabs) {
    builder.AddParagraph(
        ui::DialogModelLabel(
            l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_TABS_SUBTITLE))
            .set_is_secondary());
  }

  std::u16string task_body = Truncate(request.task_title, kMaxTaskTitleLength);
  if (!request.task_description.empty()) {
    task_body +=
        u"\n" + Truncate(request.task_description, kMaxTaskDescriptionLength);
  }
  builder.AddParagraph(
      ui::DialogModelLabel(task_body),
      l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_TASK_HEADER));
  if (has_tabs) {
    builder.AddCustomField(
        std::make_unique<views::BubbleDialogModelHost::CustomView>(
            std::make_unique<TabPermissionsSectionView>(
                request.write_tabs, request.read_tabs, std::move(tab_states)),
            views::BubbleDialogModelHost::FieldType::kControl));
  }
  if (!request.allowed_origins.empty()) {
    builder.AddParagraph(
        ui::DialogModelLabel(FormatOrigins(request.allowed_origins)),
        l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_ORIGINS_HEADER));
  }
  builder.SetFootnote(
      ui::DialogModelLabel(
          l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_FOOTNOTE))
          .set_is_secondary());

  builder
      .AddOkButton(
          resolve_with(AgentTaskPermissionDecision::kAllowed),
          ui::DialogModel::Button::Params().SetLabel(
              l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_ALLOW)))
      .AddCancelButton(
          resolve_with(AgentTaskPermissionDecision::kDenied),
          ui::DialogModel::Button::Params().SetLabel(
              l10n_util::GetStringUTF16(IDS_AGENTS_TASK_PERMISSION_DENY)))
      .OverrideDefaultButton(ui::mojom::DialogButton::kCancel)
      .OverrideShowCloseButton(true)
      .SetEnableInputProtection(true)
      .SetCloseActionCallback(
          resolve_with(AgentTaskPermissionDecision::kDismissed))
      // Fail closed if the dialog goes away without a choice, e.g. when its
      // window closes.
      .SetDialogDestroyingCallback(
          resolve_with(AgentTaskPermissionDecision::kDismissed));
  return builder.Build();
}

void ShowAgentTaskPermissionDialog(BrowserWindowInterface& browser,
                                   AgentTaskPermissionRequest request,
                                   AgentTaskPermissionCallback callback) {
  if (AgentTaskPermissionPromptCallback& override_callback =
          GetPermissionPromptCallbackOverride();
      override_callback) {
    override_callback.Run(std::move(request), std::move(callback));
    return;
  }
  constrained_window::ShowBrowserModal(
      CreateAgentTaskPermissionDialogModel(std::move(request),
                                           std::move(callback)),
      browser.GetWindow()->GetNativeWindow());
}

base::AutoReset<AgentTaskPermissionPromptCallback>
SetPermissionPromptCallbackForTesting(
    AgentTaskPermissionPromptCallback callback) {
  return base::AutoReset<AgentTaskPermissionPromptCallback>(
      &GetPermissionPromptCallbackOverride(), std::move(callback));
}

}  // namespace agents
