// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_VIEWS_CONTROLS_HOVER_BUTTON_H_
#define CHROME_BROWSER_UI_VIEWS_CONTROLS_HOVER_BUTTON_H_

#include <string>
#include <vector>

#include "base/callback_list.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/types/pass_key.h"
#include "chrome/browser/ui/views/chrome_layout_provider.h"
#include "ui/base/metadata/metadata_header_macros.h"
#include "ui/color/color_variant.h"
#include "ui/menus/simple_menu_model.h"
#include "ui/views/controls/button/button.h"
#include "ui/views/controls/button/menu_button.h"
#include "ui/views/metadata/view_factory.h"

namespace media_router {
FORWARD_DECLARE_TEST(CastDialogSinkButtonTest, SetTitleLabel);
FORWARD_DECLARE_TEST(CastDialogSinkButtonTest, SetStatusLabel);
}  // namespace media_router

namespace webid {
class AccountSelectionViewTestBase;
}

namespace ui {
class ImageModel;
}

namespace views {
class Label;
class View;
}  // namespace views

class HoverButtonTest;
class HoverButtonController;
class PageInfoBubbleViewBrowserTest;

// A button taking the full width of its parent that shows a background color
// when hovered over.
class HoverButton : public views::LabelButton {
  METADATA_HEADER(HoverButton, views::LabelButton)

 public:
  HoverButton();

  // Creates a single line hover button with no icon.
  HoverButton(PressedCallback callback, const std::u16string& text);

  // Creates a single line hover button with an icon.
  HoverButton(PressedCallback callback,
              const ui::ImageModel& icon,
              const std::u16string& text);

  // Configuration options for creating a HoverButton with custom subviews.
  // Warning: `icon_view` must have a fixed size and be correctly set during
  // its constructor for the HoverButton to layout correctly.
  struct Params {
    Params();
    ~Params();
    Params(Params&&);
    Params& operator=(Params&&);

    // LabelButton icon.
    std::unique_ptr<views::View> icon_view;

    // Title text. Appears on a separate row.
    std::u16string title;

    // Subtitle text. An empty `subtitle` and `footer` will vertically center
    // `title`.
    std::u16string subtitle;

    // When truthy, `title` is rendered as a `user_education::NewBadgeLabel`
    // with a "New" badge immediately after the text (in both LTR and RTL).
    // Only user_education code can produce a truthy value, which is what
    // guarantees that the badge eventually expires.
    //
    // This is spelled `ui::IsNewFeatureAtValue` rather than the equivalent
    // `user_education::DisplayNewBadge` alias so that this widely-included
    // header does not have to pull in the user_education dependency graph.
    ui::IsNewFeatureAtValue display_new_badge;

    // Shown on the opposite side of the button from `icon_view`.
    std::unique_ptr<views::View> secondary_view;

    // When false, does not add vertical spacing to the label wrapper.
    bool add_vertical_label_spacing = true;

    // Vertical offset applied to the top and bottom spacing of the icon
    // wrapper.
    int icon_vertical_offset = 0;

    // Shown below `title` and `subtitle`.
    std::u16string footer;

    // Horizontal spacing between icon and labels.
    int icon_label_spacing = ChromeLayoutProvider::Get()->GetDistanceMetric(
        views::DISTANCE_RELATED_LABEL_HORIZONTAL);

    bool multiline_subtitle = false;
  };

  // Creates a HoverButton with custom subviews described by `params`.
  HoverButton(PressedCallback callback, Params params);

  // Legacy constructor for HoverButton. Prefer using the Params struct instead.
  HoverButton(
      PressedCallback callback,
      std::unique_ptr<views::View> icon_view,
      const std::u16string& title,
      const std::u16string& subtitle = std::u16string(),
      std::unique_ptr<views::View> secondary_view = nullptr,
      bool add_vertical_label_spacing = true,
      const std::u16string& footer = std::u16string(),
      int icon_label_spacing = ChromeLayoutProvider::Get()->GetDistanceMetric(
          views::DISTANCE_RELATED_LABEL_HORIZONTAL),
      bool multiline_subtitle = false);

  HoverButton(const HoverButton&) = delete;
  HoverButton& operator=(const HoverButton&) = delete;
  ~HoverButton() override;

  // views::LabelButton:
  void SetCallback(PressedCallback callback) override;
  gfx::Size CalculatePreferredSize(
      const views::SizeBounds& available_size) const override;
  void SetBorder(std::unique_ptr<views::Border> b) override;
  void PreferredSizeChanged() override;
  void OnViewBoundsChanged(View* observed_view) override;

  // Sets the text style of the title considering the color of the background.
  // Passing |background_color| makes sure that the text color will not be
  // changed to a color that is not readable on the specified background.
  // Sets the title's enabled color to |color_id|, if present.
  void SetTitleTextStyle(views::style::TextStyle text_style,
                         ui::ColorVariant background_color,
                         std::optional<ui::ColorId> color_id);

  // Set the text context and style of the subtitle.
  void SetSubtitleTextStyle(int text_context,
                            views::style::TextStyle text_style);

  // Set the text context and style of the footer.
  void SetFooterTextStyle(int text_context, views::style::TextStyle text_style);

  // Adds a11y text to the button, which will be read out when the button is
  // focused.
  void AddExtraAccessibleText(const std::u16string& text);

  void SetIconHorizontalMargins(int left, int right);

  PressedCallback& callback(base::PassKey<HoverButtonController>) {
    return callback_;
  }

  views::Label* title() { return title_; }
  const views::Label* title() const { return title_; }

 protected:
  // views::MenuButton:
  KeyClickAction GetKeyClickActionForEvent(const ui::KeyEvent& event) override;
  void StateChanged(ButtonState old_state) override;
  views::View* GetTooltipHandlerForPoint(const gfx::Point& point) override;

  views::Label* subtitle() const { return subtitle_; }
  views::Label* footer() const { return footer_; }
  views::View* icon_view() const { return icon_view_; }
  views::View* secondary_view() const { return secondary_view_; }

 private:
  FRIEND_TEST_ALL_PREFIXES(media_router::CastDialogSinkButtonTest,
                           SetTitleLabel);
  FRIEND_TEST_ALL_PREFIXES(media_router::CastDialogSinkButtonTest,
                           SetStatusLabel);
  friend class webid::AccountSelectionViewTestBase;
  friend class HoverButtonTest;
  friend class PageInfoBubbleViewBrowserTest;

  // Updates the accessible name and tooltip of the button if necessary based on
  // `title_` and `subtitle_` labels.
  void UpdateTooltipAndAccessibleName();

  void OnPressed(const ui::Event& event);
  void UpdateFocusForHoverState(bool request_focus);

  // Create the label for subtitle or footer.
  std::unique_ptr<views::Label> CreateSecondaryLabel(
      const std::u16string& text);

  PressedCallback callback_;

  raw_ptr<views::Label> title_ = nullptr;
  raw_ptr<views::View> icon_wrapper_ = nullptr;
  raw_ptr<views::View> label_wrapper_ = nullptr;
  raw_ptr<views::Label> subtitle_ = nullptr;
  raw_ptr<views::Label> footer_ = nullptr;
  raw_ptr<views::View> icon_view_ = nullptr;
  raw_ptr<views::View> secondary_view_ = nullptr;

  std::u16string additional_accessible_text_;

  std::vector<base::CallbackListSubscription> text_changed_subscriptions_;

  base::ScopedObservation<views::View, views::ViewObserver> label_observation_{
      this};

  base::WeakPtrFactory<HoverButton> weak_ptr_factory_{this};
};

BEGIN_VIEW_BUILDER(, HoverButton, views::LabelButton)
VIEW_BUILDER_METHOD(SetTitleTextStyle,
                    views::style::TextStyle,
                    ui::ColorVariant,
                    std::optional<ui::ColorId>)
END_VIEW_BUILDER

DEFINE_VIEW_BUILDER(, HoverButton)

#endif  // CHROME_BROWSER_UI_VIEWS_CONTROLS_HOVER_BUTTON_H_
