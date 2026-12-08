// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/content_setting_bubble_contents.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/content_settings/content_setting_bubble_model.h"
#include "chrome/browser/ui/content_settings/primary_page_deactivation_helper.h"
#include "chrome/browser/ui/layout_constants.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "chrome/browser/ui/views/content_setting_site_row_view.h"
#include "chrome/browser/ui/views/controls/rich_hover_button.h"
#include "chrome/browser/ui/views/sub_apps_permission_explanation.h"
#include "chrome/grit/generated_resources.h"
#include "components/strings/grit/components_strings.h"
#include "components/url_formatter/elide_url.h"
#include "components/vector_icons/vector_icons.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/models/image_model.h"
#include "ui/base/mojom/dialog_button.mojom.h"
#include "ui/base/ui_base_features.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/text_utils.h"
#include "ui/gfx/vector_icon_types.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/bubble/bubble_frame_view.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/button/image_button_factory.h"
#include "ui/views/controls/button/md_text_button.h"
#include "ui/views/controls/button/radio_button.h"
#include "ui/views/controls/image_view.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/link.h"
#include "ui/views/controls/scroll_view.h"
#include "ui/views/controls/separator.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/table_layout.h"
#include "ui/views/view_class_properties.h"

namespace {

using ManageTextStyle = ContentSettingBubbleModel::ManageTextStyle;

// Helper functions to access BubbleContent attributes that depend on user
// modifiable state.
std::u16string GetDoneButtonText(
    const ContentSettingBubbleModel::BubbleContent& content) {
  if (!content.is_user_modifiable) {
    return l10n_util::GetStringUTF16(IDS_SETTINGS_GOT_IT);
  }
  return content.done_button_text.empty() ? l10n_util::GetStringUTF16(IDS_DONE)
                                          : content.done_button_text;
}

std::u16string GetCancelButtonText(
    const ContentSettingBubbleModel::BubbleContent& content) {
  return content.is_user_modifiable ? content.cancel_button_text
                                    : std::u16string();
}

ui::ImageModel GetSiteSettingsIcon() {
  return ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled()
          ? vector_icons::kSettingsIcon
          : vector_icons::kSettingsChromeRefreshOldIcon,
      ui::kColorIcon, GetLayoutConstant(LayoutConstant::kPageInfoIconSize));
}

ui::ImageModel GetLaunchIcon() {
  return ui::ImageModel::FromVectorIcon(
      features::IsRoundedIconsEnabled()
          ? vector_icons::kOpenInNewFlippableIcon
          : vector_icons::kLaunchChromeRefreshOldIcon,
      ui::kColorIcon, GetLayoutConstant(LayoutConstant::kPageInfoIconSize));
}

bool ShouldShowManageButton(
    const ContentSettingBubbleModel::BubbleContent& content) {
  return content.manage_text_style ==
             ContentSettingBubbleModel::ManageTextStyle::kButton &&
         content.is_user_modifiable;
}

enum class LayoutRowType {
  DEFAULT,
  INDENTED,
  FULL_WIDTH,
};

// Represents a row containing a single view in the layout. The type determines
// the view's horizontal margins.
struct LayoutRow {
  std::unique_ptr<views::View> view;
  LayoutRowType type;
};

// A views::Link subclass that displays a URL prefixed with a list bullet (e.g.,
// "• https://example.com/path"). It elides the URL to fit the available
// layout width, but always preserves the full registrable domain (TLD+1)
// at the front to mitigate URL spoofing attacks.
class BulletUrlLink : public views::Link {
  METADATA_HEADER(BulletUrlLink, views::Link)
 public:
  BulletUrlLink(const GURL& url, const std::u16string& full_text)
      : views::Link(full_text), url_(url), full_text_(full_text) {
    // Force LTR embedding layout direction for the URL text display.
    SetDirectionalityMode(gfx::DirectionalityMode::DIRECTIONALITY_AS_URL);
    // Screen readers and tooltips should receive the full, unelided URL.
    GetViewAccessibility().SetName(full_text);
  }
  BulletUrlLink(const BulletUrlLink&) = delete;
  BulletUrlLink& operator=(const BulletUrlLink&) = delete;
  ~BulletUrlLink() override = default;

  // views::View:
  void OnBoundsChanged(const gfx::Rect& previous) override {
    views::Link::OnBoundsChanged(previous);

    // Note: Dynamically updating the link text inside OnBoundsChanged() (which
    // can trigger a layout recalculation) is only safe because the containing
    // bubble has a fixed width. If the bubble had variable width, this could
    // easily trigger an infinite layout loop.
    std::u16string prefix =
        ContentSettingBubbleModel::FormatTitleWithBullet(std::u16string());
    float prefix_width = gfx::GetStringWidthF(prefix, font_list());
    float available_url_width = std::max(0.0f, width() - prefix_width);

    // Use localization to handle RTL/bi-di markers correctly.
    std::u16string elided_text =
        ContentSettingBubbleModel::FormatTitleWithBullet(
            url_formatter::ElideUrl(url_, font_list(), available_url_width));
    SetText(elided_text);

    SetCustomTooltipText(full_text_);
  }

 private:
  GURL url_;
  std::u16string full_text_;
};

BEGIN_METADATA(BulletUrlLink)
END_METADATA

}  // namespace

// ContentSettingBubbleContents::ListItemContainer -----------------------------

class ContentSettingBubbleContents::ListItemContainer : public views::View {
  METADATA_HEADER(ListItemContainer, views::View)

 public:
  explicit ListItemContainer(ContentSettingBubbleContents* parent);
  ListItemContainer(const ListItemContainer&) = delete;
  ListItemContainer& operator=(const ListItemContainer&) = delete;

  // Creates and adds child views representing |item|.
  void AddItem(const ContentSettingBubbleModel::ListItem& item);

  // Calling this will delete related children.
  void RemoveRowAtIndex(int index);

 private:
  using Row = std::pair<views::ImageView*, views::View*>;
  using NewRow = std::pair<std::unique_ptr<views::ImageView>,
                           std::unique_ptr<views::View>>;

  void ResetLayout();
  void AddRowToLayout(const Row& row);
  Row AddNewRowToLayout(NewRow row);
  void UpdateScrollHeight(const Row& row);

  raw_ptr<ContentSettingBubbleContents> parent_;

  // Our controls representing list items, so we can add or remove
  // these dynamically. Each pair represents one list item.
  std::vector<Row> list_item_views_;
};

ContentSettingBubbleContents::ListItemContainer::ListItemContainer(
    ContentSettingBubbleContents* parent)
    : parent_(parent) {
  ResetLayout();
}

void ContentSettingBubbleContents::ListItemContainer::AddItem(
    const ContentSettingBubbleModel::ListItem& item) {
  // Padding for list items and icons.
  static constexpr auto kTitleDescriptionListItemInset =
      gfx::Insets::TLBR(3, 0, 13, 0);

  auto item_icon = std::make_unique<views::ImageView>();
  if (item.image) {
    item_icon->SetBorder(
        views::CreateEmptyBorder(kTitleDescriptionListItemInset));
    item_icon->SetImage(ui::ImageModel::FromVectorIcon(
        *item.image, ui::kColorLabelForeground,
        GetLayoutConstant(LayoutConstant::kLocationBarIconSize),
        item.has_blocked_badge ? &vector_icons::kBlockedBadgeCustomIcon
                               : &gfx::VectorIcon::EmptyIcon()));
  }

  std::unique_ptr<views::View> item_contents;
  if (item.has_link) {
    std::unique_ptr<views::Link> link;
    if (item.url.is_valid()) {
      link = std::make_unique<BulletUrlLink>(item.url, item.title);
    } else {
      link = std::make_unique<views::Link>(item.title);
      link->SetElideBehavior(gfx::ELIDE_MIDDLE);
    }
    link->SetHorizontalAlignment(gfx::HorizontalAlignment::ALIGN_LEFT);
    link->SetCallback(base::BindRepeating(
        [](const std::vector<Row>* items, const views::Link* link,
           ContentSettingBubbleContents* parent, const ui::Event& event) {
          const auto it = std::ranges::find(*items, link, &Row::second);
          CHECK(it != items->cend(), base::NotFatalUntil::M162);
          parent->LinkClicked(std::distance(items->cbegin(), it), event);
        },
        base::Unretained(&list_item_views_), base::Unretained(link.get()),
        base::Unretained(parent_)));
    item_contents = std::move(link);
  } else {
    item_contents = std::make_unique<views::View>();
    item_contents->SetBorder(
        views::CreateEmptyBorder(kTitleDescriptionListItemInset));
    item_contents->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical));
    const auto add_label = [&item_contents](const std::u16string& string,
                                            int style) {
      if (!string.empty()) {
        auto label = std::make_unique<views::Label>(
            string, views::style::CONTEXT_LABEL, style);
        label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
        label->SetAllowCharacterBreak(true);
        item_contents->AddChildView(std::move(label));
      }
    };
    add_label(item.title, views::style::STYLE_PRIMARY);
    add_label(item.description, views::style::STYLE_DISABLED);
  }

  list_item_views_.push_back(AddNewRowToLayout(
      NewRow(std::move(item_icon), std::move(item_contents))));
}

void ContentSettingBubbleContents::ListItemContainer::RemoveRowAtIndex(
    int index) {
  auto& children = list_item_views_[index];
  delete children.first;
  delete children.second;
  list_item_views_.erase(list_item_views_.begin() + index);

  // As TableLayout can't remove rows, we have to rebuild it entirely.
  ResetLayout();
  for (auto& row : list_item_views_) {
    AddRowToLayout(row);
  }
}

void ContentSettingBubbleContents::ListItemContainer::ResetLayout() {
  SetLayoutManager(std::make_unique<views::TableLayout>())
      ->AddColumn(views::LayoutAlignment::kStart,
                  views::LayoutAlignment::kStretch,
                  views::TableLayout::kFixedSize,
                  views::TableLayout::ColumnSize::kUsePreferred, 0, 0)
      .AddPaddingColumn(views::TableLayout::kFixedSize,
                        ChromeLayoutProvider::Get()->GetDistanceMetric(
                            views::DISTANCE_RELATED_CONTROL_HORIZONTAL))
      .AddColumn(views::LayoutAlignment::kStretch,
                 views::LayoutAlignment::kStretch, 1.0,
                 views::TableLayout::ColumnSize::kUsePreferred, 0, 0);
  auto* scroll_view = views::ScrollView::GetScrollViewForContents(this);
  // When this function is called from the constructor, the view has not yet
  // been placed into a ScrollView.
  if (scroll_view) {
    scroll_view->ClipHeightTo(-1, -1);
  }
}

void ContentSettingBubbleContents::ListItemContainer::AddRowToLayout(
    const Row& row) {
  static_cast<views::TableLayout*>(GetLayoutManager())
      ->AddRows(1, views::TableLayout::kFixedSize, 0);
  UpdateScrollHeight(row);
}

ContentSettingBubbleContents::ListItemContainer::Row
ContentSettingBubbleContents::ListItemContainer::AddNewRowToLayout(NewRow row) {
  static_cast<views::TableLayout*>(GetLayoutManager())
      ->AddRows(1, views::TableLayout::kFixedSize);
  Row row_result;
  row_result.first = AddChildView(std::move(row.first));
  row_result.second = AddChildView(std::move(row.second));
  UpdateScrollHeight(row_result);
  return row_result;
}

void ContentSettingBubbleContents::ListItemContainer::UpdateScrollHeight(
    const Row& row) {
  auto* scroll_view = views::ScrollView::GetScrollViewForContents(this);
  CHECK(scroll_view, base::NotFatalUntil::M162);
  if (!scroll_view->is_bounded()) {
    // Display a maximum of 4 visible items in a list before scrolling.
    static constexpr int kMaxVisibleListItems = 4;
    scroll_view->ClipHeightTo(
        0, std::max(row.first->GetPreferredSize().height(),
                    row.second->GetPreferredSize().height()) *
               kMaxVisibleListItems);
  }
}

BEGIN_METADATA(ContentSettingBubbleContents, ListItemContainer)
END_METADATA

// ContentSettingBubbleContents -----------------------------------------------

DEFINE_CLASS_ELEMENT_IDENTIFIER_VALUE(ContentSettingBubbleContents,
                                      kMainElementId);

ContentSettingBubbleContents::ContentSettingBubbleContents(
    std::unique_ptr<ContentSettingBubbleModel> content_setting_bubble_model,
    content::WebContents* web_contents,
    views::BubbleAnchor anchor,
    views::BubbleBorder::Arrow arrow)
    : content::WebContentsObserver(web_contents),
      BubbleDialogDelegateView(anchor,
                               arrow,
                               views::BubbleBorder::DIALOG_SHADOW,
                               true),
      content_setting_bubble_model_(std::move(content_setting_bubble_model)),
      weak_factory_(this) {
  // Although other code in this class treats content_setting_bubble_model_ as
  // though it's optional, in fact it can only become null if
  // WebContentsDestroyed() is called, which can't happen until the constructor
  // has run - so it is never null here.
  CHECK(content_setting_bubble_model_, base::NotFatalUntil::M162);

  chrome::RegisterPrimaryPageDeactivationCallback(
      web_contents->GetPrimaryPage(),
      base::BindOnce(&ContentSettingBubbleContents::ResetBubbleModelAndClose,
                     weak_factory_.GetWeakPtr()));

  const std::u16string& cancel_text =
      GetCancelButtonText(content_setting_bubble_model_->bubble_content());
  SetButtons(cancel_text.empty()
                 ? static_cast<int>(ui::mojom::DialogButton::kOk)
                 : static_cast<int>(ui::mojom::DialogButton::kOk) |
                       static_cast<int>(ui::mojom::DialogButton::kCancel));
  SetButtonLabel(
      ui::mojom::DialogButton::kOk,
      GetDoneButtonText(content_setting_bubble_model_->bubble_content()));
  SetExtraView(CreateHelpAndManageView());
  SetAcceptCallback(
      base::BindOnce(&ContentSettingBubbleModel::OnDoneButtonClicked,
                     base::Unretained(content_setting_bubble_model_.get())));

  if (!cancel_text.empty()) {
    SetButtonLabel(ui::mojom::DialogButton::kCancel, cancel_text);
    SetCancelCallback(
        base::BindOnce(&ContentSettingBubbleModel::OnCancelButtonClicked,
                       base::Unretained(content_setting_bubble_model_.get())));
  }

  set_fixed_width(views::LayoutProvider::Get()->GetDistanceMetric(
      views::DISTANCE_BUBBLE_PREFERRED_WIDTH));

  SetProperty(views::kElementIdentifierKey, kMainElementId);
}

ContentSettingBubbleContents::~ContentSettingBubbleContents() {
  // Must remove the children here so the comboboxes get destroyed before
  // their associated models.
  RemoveAllChildViews();
}

void ContentSettingBubbleContents::WindowClosing() {
  if (content_setting_bubble_model_) {
    content_setting_bubble_model_->CommitChanges();
  }
}

void ContentSettingBubbleContents::OnListItemAdded(
    const ContentSettingBubbleModel::ListItem& item) {
  CHECK(list_item_container_, base::NotFatalUntil::M162);
  list_item_container_->AddItem(item);
}

void ContentSettingBubbleContents::OnListItemRemovedAt(int index) {
  CHECK(list_item_container_, base::NotFatalUntil::M162);
  list_item_container_->RemoveRowAtIndex(index);
}

int ContentSettingBubbleContents::GetSelectedRadioOption() {
  for (RadioGroup::const_iterator i(radio_group_.begin());
       i != radio_group_.end(); ++i) {
    if ((*i)->GetChecked()) {
      return i - radio_group_.begin();
    }
  }
  NOTREACHED();
}

void ContentSettingBubbleContents::CloseBubble() {
  if (GetWidget()) {
    GetWidget()->Close();
  }
}

void ContentSettingBubbleContents::AddedToWidget() {
  BubbleDialogDelegateView::AddedToWidget();
  if (views::BubbleFrameView* frame_view = GetBubbleFrameView()) {
    if (views::Label* title_label = frame_view->default_title()) {
      title_label->SetAllowCharacterBreak(true);
    }
  }
}

std::u16string ContentSettingBubbleContents::GetWindowTitle() const {
  if (!content_setting_bubble_model_) {
    return std::u16string();
  }
  return content_setting_bubble_model_->bubble_content().title;
}

bool ContentSettingBubbleContents::ShouldShowCloseButton() const {
  return true;
}

void ContentSettingBubbleContents::Init() {
  CHECK(content_setting_bubble_model_, base::NotFatalUntil::M162);
  const ChromeLayoutProvider* provider = ChromeLayoutProvider::Get();
  int vertical_spacing =
      provider->GetDistanceMetric(views::DISTANCE_RELATED_CONTROL_VERTICAL);
  SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kVertical, gfx::Insets(),
      vertical_spacing));
  std::vector<LayoutRow> rows;

  const ContentSettingBubbleModel::BubbleContent& bubble_content =
      content_setting_bubble_model_->bubble_content();

  if (!bubble_content.subtitle.empty()) {
    SetSubtitle(bubble_content.subtitle);
    SetSubtitleAllowCharacterBreak(true);
    auto separator = std::make_unique<views::Separator>();
    separator->SetProperty(views::kMarginsKey,
                           gfx::Insets::VH(vertical_spacing, 0));
    rows.push_back({std::move(separator), LayoutRowType::FULL_WIDTH});
  }

  if (!bubble_content.message.empty()) {
    auto message_label = std::make_unique<views::Label>(
        bubble_content.message, views::style::CONTEXT_LABEL,
        views::style::STYLE_BODY_3);
    message_label->SetEnabledColor(kColorActivityIndicatorForeground);
    message_label->SetMultiLine(true);
    message_label->SetAllowCharacterBreak(true);
    message_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    rows.push_back({std::move(message_label), LayoutRowType::DEFAULT});
  }

  // Layout for the item list (blocked plugins and popups).
  if (!bubble_content.list_items.empty()) {
    auto list_item_container = std::make_unique<ListItemContainer>(this);
    list_item_container->SetBorder(views::CreateEmptyBorder(
        gfx::Insets::TLBR(0, margins().left(), 0, margins().right())));
    auto scroll_view = std::make_unique<views::ScrollView>();
    list_item_container_ =
        scroll_view->SetContents(std::move(list_item_container));
    rows.push_back({std::move(scroll_view), LayoutRowType::FULL_WIDTH});

    for (const ContentSettingBubbleModel::ListItem& list_item :
         bubble_content.list_items) {
      list_item_container_->AddItem(list_item);
    }
  }

  const ContentSettingBubbleModel::RadioGroup& radio_group =
      bubble_content.radio_group;
  if (!radio_group.radio_items.empty()) {
    for (const auto& radio_item : radio_group.radio_items) {
      auto radio = std::make_unique<views::RadioButton>(radio_item, 0);
      radio->SetLabelStyle(views::style::STYLE_BODY_4);
      radio->SetEnabledTextColors(kColorActivityIndicatorSubtitleForeground);
      radio->SetVisible(bubble_content.is_user_modifiable);
      radio->SetMultiLine(true);
      radio->SetAllowCharacterBreak(true);
      radio_group_.push_back(radio.get());
      rows.push_back({std::move(radio), LayoutRowType::INDENTED});
    }
    CHECK(!radio_group_.empty(), base::NotFatalUntil::M162);
    // Now that the buttons have been added to the view hierarchy, it's safe
    // to call SetChecked() on them.
    radio_group_[radio_group.default_item]->SetChecked(true);
  }

  auto* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  auto* favicon_service = FaviconServiceFactory::GetForProfile(
      profile, ServiceAccessType::EXPLICIT_ACCESS);
  if (!bubble_content.site_list.empty()) {
    // Put site rows into a separate container to avoid additional space between
    // these rows.
    auto sites_container = std::make_unique<views::View>();
    sites_container->SetLayoutManager(std::make_unique<views::BoxLayout>(
        views::BoxLayout::Orientation::kVertical));
    for (const auto& entry : bubble_content.site_list) {
      auto site_row = std::make_unique<ContentSettingSiteRowView>(
          favicon_service, entry.first, entry.second,
          base::BindRepeating(
              &ContentSettingBubbleModel::OnSiteRowClicked,
              base::Unretained(content_setting_bubble_model_.get())));
      sites_container->AddChildView(std::move(site_row));
    }
    rows.push_back({std::move(sites_container), LayoutRowType::FULL_WIDTH});
  }

  if (!bubble_content.custom_link.empty()) {
    auto custom_link =
        std::make_unique<views::Link>(bubble_content.custom_link);
    custom_link->SetEnabled(bubble_content.custom_link_enabled);
    custom_link->SetMultiLine(true);
    custom_link->SetCallback(
        base::BindRepeating(&ContentSettingBubbleContents::CustomLinkClicked,
                            base::Unretained(this)));
    custom_link->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    rows.push_back({std::move(custom_link), LayoutRowType::DEFAULT});
  }

  if (bubble_content.manage_text_style == ManageTextStyle::kCheckbox) {
    auto manage_checkbox = std::make_unique<views::Checkbox>(
        bubble_content.manage_text,
        base::BindRepeating(
            [](ContentSettingBubbleContents* bubble) {
              bubble->content_setting_bubble_model_->OnManageCheckboxChecked(
                  bubble->manage_checkbox_->GetChecked());
              // Toggling the check state may change the dialog button text.
              bubble->SetButtonLabel(
                  ui::mojom::DialogButton::kOk,
                  GetDoneButtonText(
                      bubble->content_setting_bubble_model_->bubble_content()));
            },
            base::Unretained(this)));
    manage_checkbox_ = manage_checkbox.get();
    rows.push_back({std::move(manage_checkbox), LayoutRowType::DEFAULT});
  }

  if (std::optional<std::u16string> explanation =
          GetSubAppsPermissionExplanation(web_contents())) {
    auto custom_label = std::make_unique<views::Label>(
        *explanation, views::style::CONTEXT_DIALOG_BODY_TEXT,
        views::style::STYLE_BODY_4);
    custom_label->SetMultiLine(true);
    custom_label->SetHorizontalAlignment(gfx::ALIGN_LEFT);
    custom_label->SetProperty(
        views::kMarginsKey,
        gfx::Insets::VH(provider->GetDistanceMetric(
                            views::DISTANCE_RELATED_CONTROL_VERTICAL),
                        0));
    rows.push_back({std::move(custom_label), LayoutRowType::DEFAULT});
  }

  if (bubble_content.manage_text_style == ManageTextStyle::kHoverButton) {
    SetButtons(static_cast<int>(ui::mojom::DialogButton::kNone));
    auto separator = std::make_unique<views::Separator>();
    rows.push_back({std::move(separator), LayoutRowType::DEFAULT});

    auto site_settings_link = std::make_unique<RichHoverButton>(
        base::BindRepeating(
            [](ContentSettingBubbleContents* bubble) {
              bubble->GetWidget()->Close();
              bubble->content_setting_bubble_model_->OnManageButtonClicked();
            },
            this),
        GetSiteSettingsIcon(), bubble_content.manage_text,
        /*subtitle_text=*/std::u16string(), GetLaunchIcon());
    site_settings_link->SetTooltipText(bubble_content.manage_tooltip);
    rows.push_back({std::move(site_settings_link), LayoutRowType::FULL_WIDTH});
  }

  // We have to apply the left and right margins manually, because rows using
  // LayoutRowType::FULL_WIDTH need to not have them applied to look correct.
  const int left_margin = margins().left();
  const int right_margin = margins().right();

  int bottom_margin = margins().bottom();
  if (bubble_content.manage_text_style == ManageTextStyle::kHoverButton) {
    bottom_margin =
        provider->GetDistanceMetric(DISTANCE_CONTENT_LIST_VERTICAL_MULTI);
  }

  set_margins(gfx::Insets::TLBR(margins().top(), 0, bottom_margin, 0));

  for (LayoutRow& row : rows) {
    if (row.type != LayoutRowType::FULL_WIDTH) {
      const int row_left_margin =
          left_margin + (row.type == LayoutRowType::INDENTED
                             ? provider->GetDistanceMetric(
                                   DISTANCE_SUBSECTION_HORIZONTAL_INDENT)
                             : 0);
      row.view->SetBorder(views::CreateEmptyBorder(
          gfx::Insets::TLBR(0, row_left_margin, 0, right_margin)));
    }
    AddChildView(std::move(row.view));
  }

  content_setting_bubble_model_->set_owner(this);
}

std::unique_ptr<views::View>
ContentSettingBubbleContents::CreateHelpAndManageView() {
  CHECK(content_setting_bubble_model_, base::NotFatalUntil::M162);
  const auto& bubble_content = content_setting_bubble_model_->bubble_content();
  const auto* layout = ChromeLayoutProvider::Get();
  std::vector<std::unique_ptr<views::View>> extra_views;
  // Optionally add a help icon if the view wants to link to a help page.
  if (bubble_content.show_learn_more) {
    auto learn_more_button = views::CreateVectorImageButtonWithNativeTheme(
        base::BindRepeating(
            [](ContentSettingBubbleContents* bubble) {
              bubble->GetWidget()->Close();
              bubble->content_setting_bubble_model_->OnLearnMoreClicked();
            },
            base::Unretained(this)),
        features::IsRoundedIconsEnabled() ? vector_icons::kHelpIcon
                                          : vector_icons::kHelpOutlineOldIcon);
    learn_more_button->SetTooltipText(
        l10n_util::GetStringUTF16(IDS_LEARN_MORE));
    extra_views.push_back(std::move(learn_more_button));
  }
  // Optionally add a "Manage" button if the view wants to use a button to
  // invoke a separate management UI related to the dialog content.
  if (ShouldShowManageButton(bubble_content)) {
    std::u16string title = bubble_content.manage_text;
    if (title.empty()) {
      title = l10n_util::GetStringUTF16(IDS_MANAGE);
    }
    auto manage_button = std::make_unique<views::MdTextButton>(
        base::BindRepeating(
            [](ContentSettingBubbleContents* bubble) {
              bubble->GetWidget()->Close();
              bubble->content_setting_bubble_model_->OnManageButtonClicked();
            },
            base::Unretained(this)),
        title);
    manage_button->SetMinSize(gfx::Size(
        layout->GetDistanceMetric(views::DISTANCE_DIALOG_BUTTON_MINIMUM_WIDTH),
        0));
    manage_button->SetStyle(ui::ButtonStyle::kTonal);
    manage_button_ = manage_button.get();
    extra_views.push_back(std::move(manage_button));
  }
  if (extra_views.empty()) {
    return nullptr;
  }
  if (extra_views.size() == 1) {
    return std::move(extra_views.front());
  }
  auto container = std::make_unique<views::View>();
  container->SetLayoutManager(std::make_unique<views::BoxLayout>(
      views::BoxLayout::Orientation::kHorizontal, gfx::Insets(),
      layout->GetDistanceMetric(views::DISTANCE_RELATED_CONTROL_HORIZONTAL)));
  for (auto& extra_view : extra_views) {
    container->AddChildView(std::move(extra_view));
  }
  return container;
}

void ContentSettingBubbleContents::LinkClicked(int row,
                                               const ui::Event& event) {
  CHECK(content_setting_bubble_model_, base::NotFatalUntil::M162);
  CHECK_NE(row, -1, base::NotFatalUntil::M162);
  content_setting_bubble_model_->OnListItemClicked(row, event);
}

void ContentSettingBubbleContents::CustomLinkClicked() {
  CHECK(content_setting_bubble_model_, base::NotFatalUntil::M162);
  content_setting_bubble_model_->OnCustomLinkClicked();
  GetWidget()->Close();
}

void ContentSettingBubbleContents::OnVisibilityChanged(
    content::Visibility visibility) {
  if (visibility == content::Visibility::HIDDEN) {
    GetWidget()->Close();
  }
}

void ContentSettingBubbleContents::ResetBubbleModelAndClose() {
  // Destroy the bubble model to ensure that the underlying Page outlives it.
  content_setting_bubble_model_.reset();
  GetWidget()->Close();
}

BEGIN_METADATA(ContentSettingBubbleContents)
END_METADATA
