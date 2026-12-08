// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/create_examples.h"

#include "ui/views/examples/actions_example.h"
#include "ui/views/examples/animated_image_view_example.h"
#include "ui/views/examples/animation_example.h"
#include "ui/views/examples/ax_example.h"
#include "ui/views/examples/badge_example.h"
#include "ui/views/examples/box_layout_example.h"
#include "ui/views/examples/bubble_example.h"
#include "ui/views/examples/button_example.h"
#include "ui/views/examples/button_sticker_sheet.h"
#include "ui/views/examples/checkbox_example.h"
#include "ui/views/examples/colored_dialog_example.h"
#include "ui/views/examples/colors_example.h"
#include "ui/views/examples/combobox_example.h"
#include "ui/views/examples/designer_example.h"
#include "ui/views/examples/dialog_example.h"
#include "ui/views/examples/dialog_model_example.h"
#include "ui/views/examples/example_descriptor.h"
#include "ui/views/examples/fade_animation.h"
#include "ui/views/examples/flex_layout_example.h"
#include "ui/views/examples/flex_layout_multiple_order_example.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/examples/ink_drop_example.h"
#include "ui/views/examples/label_example.h"
#include "ui/views/examples/link_example.h"
#include "ui/views/examples/login_bubble_dialog_example.h"
#include "ui/views/examples/menu_example.h"
#include "ui/views/examples/message_box_example.h"
#include "ui/views/examples/multiline_example.h"
#include "ui/views/examples/notification_example.h"
#include "ui/views/examples/progress_bar_example.h"
#include "ui/views/examples/radio_button_example.h"
#include "ui/views/examples/render_text_example.h"
#include "ui/views/examples/scroll_view_example.h"
#include "ui/views/examples/slider_example.h"
#include "ui/views/examples/square_ink_drop_example.h"
#include "ui/views/examples/tabbed_pane_example.h"
#include "ui/views/examples/table_example.h"
#include "ui/views/examples/text_example.h"
#include "ui/views/examples/textarea_example.h"
#include "ui/views/examples/textfield_example.h"
#include "ui/views/examples/throbber_example.h"
#include "ui/views/examples/toggle_button_example.h"
#include "ui/views/examples/tree_view_example.h"
#include "ui/views/examples/typography_example.h"
#include "ui/views/examples/vector_example.h"
#include "ui/views/examples/widget_example.h"

namespace views::examples {

ExampleDescriptorVector CreateExampleDescriptors() {
  return {
      MakeExampleDescriptor<ActionsExample>(IDS_ACTIONS_SELECT_LABEL),
      MakeExampleDescriptor<AnimatedImageViewExample>(
          IDS_ANIMATED_IMAGE_VIEW_SELECT_LABEL),
      MakeExampleDescriptor<AnimationExample>(IDS_ANIMATION_SELECT_LABEL),
      MakeExampleDescriptor<AxExample>(IDS_ACCESSIBILITY_SELECT_LABEL),
      MakeExampleDescriptor<BadgeExample>(IDS_BADGE_SELECT_LABEL),
      MakeExampleDescriptor<BoxLayoutExample>(IDS_BOX_LAYOUT_SELECT_LABEL),
      MakeExampleDescriptor<BubbleExample>(IDS_BUBBLE_SELECT_LABEL),
      MakeExampleDescriptor<ButtonExample>(IDS_BUTTON_SELECT_LABEL),
      MakeExampleDescriptor<ButtonStickerSheet>(
          IDS_BUTTON_STICKER_SHEET_SELECT_LABEL),
      MakeExampleDescriptor<CheckboxExample>(IDS_CHECKBOX_SELECT_LABEL),
      MakeExampleDescriptor<ColoredDialogExample>(
          IDS_COLORED_DIALOG_SELECT_LABEL),
      MakeExampleDescriptor<ColorsExample>(IDS_THEME_SELECT_LABEL),
      MakeExampleDescriptor<ComboboxExample>(IDS_COMBOBOX_SELECT_LABEL),
      MakeExampleDescriptor<DesignerExample>(IDS_DESIGNER_SELECT_LABEL),
      MakeExampleDescriptor<DialogExample>(IDS_DIALOG_SELECT_LABEL),
      MakeExampleDescriptor<DialogModelExample>(IDS_DIALOG_MODEL_SELECT_LABEL),
      MakeExampleDescriptor<FadeAnimationExample>(
          IDS_FADE_ANIMATION_SELECT_LABEL),
      MakeExampleDescriptor<FlexLayoutExample>(IDS_FLEX_LAYOUT_SELECT_LABEL),
      MakeExampleDescriptor<FlexLayoutMultipleOrderExample>(
          IDS_FLEX_LAYOUT_MULTIPLE_ORDER_SELECT_LABEL),
      MakeExampleDescriptor<InkDropExample>(IDS_INK_DROP_SELECT_LABEL),
      MakeExampleDescriptor<LabelExample>(IDS_LABEL_SELECT_LABEL),
      MakeExampleDescriptor<LinkExample>(IDS_LINK_SELECT_LABEL),
      MakeExampleDescriptor<LoginBubbleDialogExample>(IDS_LOGIN_SELECT_LABEL),
      MakeExampleDescriptor<MenuExample>(IDS_MENU_SELECT_LABEL),
      MakeExampleDescriptor<MessageBoxExample>(IDS_MESSAGE_SELECT_LABEL),
      MakeExampleDescriptor<MultilineExample>(IDS_MULTILINE_SELECT_LABEL),
      MakeExampleDescriptor<NotificationExample>(IDS_NOTIFICATION_SELECT_LABEL),
      MakeExampleDescriptor<ProgressBarExample>(IDS_PROGRESS_SELECT_LABEL),
      MakeExampleDescriptor<RadioButtonExample>(IDS_RADIO_BUTTON_SELECT_LABEL),
      MakeExampleDescriptor<RenderTextExample>(IDS_RENDER_TEXT_SELECT_LABEL),
      MakeExampleDescriptor<ScrollViewExample>(IDS_SCROLL_VIEW_SELECT_LABEL),
      MakeExampleDescriptor<SliderExample>(IDS_SLIDER_SELECT_LABEL),
      MakeExampleDescriptor<SquareInkDropExample>(
          IDS_SQUARE_INK_DROP_SELECT_LABEL),
      MakeExampleDescriptor<TabbedPaneExample>(IDS_TABBED_PANE_SELECT_LABEL),
      MakeExampleDescriptor<TableExample>(IDS_TABLE_SELECT_LABEL),
      MakeExampleDescriptor<TextExample>(IDS_TEXT_STYLE_LABEL),
      MakeExampleDescriptor<TextareaExample>(IDS_TEXTAREA_SELECT_LABEL),
      MakeExampleDescriptor<TextfieldExample>(IDS_TEXTFIELD_SELECT_LABEL),
      MakeExampleDescriptor<ToggleButtonExample>(
          IDS_TOGGLE_BUTTON_SELECT_LABEL),
      MakeExampleDescriptor<ThrobberExample>(IDS_THROBBER_SELECT_LABEL),
      MakeExampleDescriptor<TreeViewExample>(IDS_TREE_VIEW_SELECT_LABEL),
      MakeExampleDescriptor<TypographyExample>(IDS_TYPOGRAPHY_SELECT_LABEL),
      MakeExampleDescriptor<VectorExample>(IDS_VECTOR_SELECT_LABEL),
      MakeExampleDescriptor<WidgetExample>(IDS_WIDGET_SELECT_LABEL),
  };
}

}  // namespace views::examples
