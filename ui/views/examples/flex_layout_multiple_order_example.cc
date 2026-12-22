// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/flex_layout_multiple_order_example.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/strings/stringprintf.h"
#include "base/strings/utf_string_conversions.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/gfx/color_palette.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/background.h"
#include "ui/views/border.h"
#include "ui/views/controls/label.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/layout/flex_layout.h"
#include "ui/views/layout/flex_layout_view.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"

namespace views::examples {

namespace {

// Predicate that defines when a FlexSpecification should use a higher order.
bool EnableHighOrderRule(const SizeBounds& size_bounds) {
  return size_bounds.width().is_bounded() && size_bounds.width().value() >= 200;
}

// Explains what the example shows.
constexpr char16_t kInstructions[] =
    u"Resize the window to resize the flex container.\n"
    u"• View 1 (blue border) has nested View A (order 1) & View B (order "
    u"3).\n"
    u"• View 2 (red border) has nested View C (order 2) & View D (order 4).\n"
    u"• A green Spacer (minimum 300 DIP) sits between View 1 and View 2.\n"
    u"• Subviews (A, B, C, D) have weight 0 and snap to zero or take "
    u"preferred width (100 DIP).\n"
    u"As container shrinks below 708 DIP, the Spacer drops to its minimum "
    u"300 DIP and stops.\n"
    u"At smaller widths, views snap to zero:\n"
    u"- View D snaps to zero first (Order 4: highest active order).\n"
    u"- View B snaps to zero second (Order 3: highest active after Order 4).\n"
    u"- View C snaps to zero third (Order 2: highest active after Order 3).\n"
    u"- View A snaps to zero last (Order 1: last active order).\n"
    u"The green Spacer expands to occupy any remaining space when views "
    u"snap.";

// Returns the flex behavior of the inner views A-D: they keep their preferred
// width until their `order` is reached, then snap to zero.
FlexSpecification SnapToZeroSpec(int order) {
  return FlexSpecification(LayoutOrientation::kHorizontal,
                           MinimumFlexSizeRule::kPreferredSnapToZero,
                           MaximumFlexSizeRule::kPreferred)
      .WithOrder(order)
      .WithWeight(0);
}

// Returns the flex behavior of View 1 and View 2: `rule` (the default rule of
// the view's own FlexLayout) applies with `high_order` while the view is at
// least 200 DIP wide, and with `low_order` otherwise.
FlexSpecification MultiOrderSpec(const FlexRule& rule,
                                 int high_order,
                                 int low_order) {
  std::vector<RuleAndPredicate> rules_and_predicates;
  rules_and_predicates.reserve(2);
  rules_and_predicates.emplace_back(high_order, rule,
                                    base::BindRepeating(&EnableHighOrderRule));
  rules_and_predicates.emplace_back(low_order, rule, RuleEnabledPredicate());
  return FlexSpecification(std::move(rules_and_predicates)).WithWeight(0);
}

// Returns a colored box with a label, `preferred_width` DIP wide.
Builder<View> CreateBox(SkColor background_color,
                        SkColor text_color,
                        const std::u16string& text,
                        int preferred_width,
                        raw_ptr<View>* view,
                        raw_ptr<Label>* label) {
  return Builder<View>()
      .CopyAddressTo(view)
      .SetBackground(CreateSolidBackground(background_color))
      .SetUseDefaultFillLayout(true)
      .SetPreferredSize(gfx::Size(preferred_width, 30))
      .AddChild(
          Builder<Label>().CopyAddressTo(label).SetText(text).SetEnabledColor(
              text_color));
}

}  // namespace

FlexLayoutMultipleOrderExample::UpdateChildrenOnLayoutView::
    UpdateChildrenOnLayoutView(
        base::WeakPtr<FlexLayoutMultipleOrderExample> parent)
    : parent_(parent) {}

FlexLayoutMultipleOrderExample::UpdateChildrenOnLayoutView::
    ~UpdateChildrenOnLayoutView() = default;

void FlexLayoutMultipleOrderExample::UpdateChildrenOnLayoutView::Layout(
    PassKey) {
  // Call super implementation to ensure layout manager and child layouts
  // happen.
  LayoutSuperclass<View>(this);
  if (parent_) {
    parent_->UpdateViews();
  }
}

BEGIN_METADATA(FlexLayoutMultipleOrderExample, UpdateChildrenOnLayoutView)
END_METADATA

FlexLayoutMultipleOrderExample::FlexLayoutMultipleOrderExample() = default;

FlexLayoutMultipleOrderExample::~FlexLayoutMultipleOrderExample() = default;

void FlexLayoutMultipleOrderExample::CreateExampleView(View* container) {
  // View 1 and View 2 use the default rule of their own FlexLayout, so their
  // layouts are created before their flex behavior.
  auto view1_layout = std::make_unique<FlexLayout>();
  view1_layout->SetOrientation(LayoutOrientation::kHorizontal);
  const FlexRule view1_rule = view1_layout->GetDefaultFlexRule();
  auto view2_layout = std::make_unique<FlexLayout>();
  view2_layout->SetOrientation(LayoutOrientation::kHorizontal);
  const FlexRule view2_rule = view2_layout->GetDefaultFlexRule();

  // View 1 (orders={3,1}, preferred=200, intermediate min=100, final min=0)
  // with View A (order=1) and View B (order=3).
  Builder<View> view1 =
      Builder<View>(std::make_unique<UpdateChildrenOnLayoutView>(
                        weak_ptr_factory_.GetWeakPtr()))
          .CopyAddressTo(&view1_)
          .SetBorder(CreateSolidBorder(2, gfx::kGoogleBlue500))
          .SetLayoutManager(std::move(view1_layout))
          .SetProperty(kFlexBehaviorKey, MultiOrderSpec(view1_rule, 3, 1))
          .AddChildren(CreateBox(SK_ColorBLUE, SK_ColorWHITE, u"A", 100,
                                 &view_a_, &view_a_label_)
                           .SetProperty(kFlexBehaviorKey, SnapToZeroSpec(1)),
                       CreateBox(SK_ColorCYAN, SK_ColorBLACK, u"B", 100,
                                 &view_b_, &view_b_label_)
                           .SetProperty(kFlexBehaviorKey, SnapToZeroSpec(3)));

  // View 2 (orders={4,2}, preferred=200, intermediate min=100, final min=0)
  // with View C (order=2) and View D (order=4).
  Builder<View> view2 =
      Builder<View>()
          .CopyAddressTo(&view2_)
          .SetBorder(CreateSolidBorder(2, gfx::kGoogleRed500))
          .SetLayoutManager(std::move(view2_layout))
          .SetProperty(kFlexBehaviorKey, MultiOrderSpec(view2_rule, 4, 2))
          .AddChildren(CreateBox(SK_ColorRED, SK_ColorWHITE, u"C", 100,
                                 &view_c_, &view_c_label_)
                           .SetProperty(kFlexBehaviorKey, SnapToZeroSpec(2)),
                       CreateBox(SK_ColorYELLOW, SK_ColorBLACK, u"D", 100,
                                 &view_d_, &view_d_label_)
                           .SetProperty(kFlexBehaviorKey, SnapToZeroSpec(4)));

  Builder<View>(container)
      .AddChild(
          CreateFillingExampleLayout().SetBetweenChildSpacing(10).AddChildren(
              // Status label.
              Builder<Label>()
                  .CopyAddressTo(&status_label_)
                  .SetHorizontalAlignment(gfx::ALIGN_LEFT),
              // Borders & containment panel. The flex container keeps its
              // preferred width unless the window is narrower.
              Builder<BoxLayoutView>()
                  .SetOrientation(BoxLayout::Orientation::kVertical)
                  .SetInsideBorderInsets(gfx::Insets(5))
                  .SetCrossAxisAlignment(BoxLayout::CrossAxisAlignment::kStart)
                  .AddChild(
                      // The actual flex container view.
                      Builder<FlexLayoutView>()
                          .CopyAddressTo(&flex_container_)
                          .SetOrientation(LayoutOrientation::kHorizontal)
                          .SetBorder(CreateSolidBorder(1, gfx::kGoogleGrey300))
                          .SetBackground(
                              CreateSolidBackground(gfx::kGoogleGrey100))
                          .SetPreferredSize(gfx::Size(800, 40))
                          .AddChildren(
                              std::move(view1),
                              // Spacer (order=1, weight=1, takes the remaining
                              // width).
                              CreateBox(gfx::kGoogleGreen300, SK_ColorWHITE,
                                        u"Spacer", 300, &spacer_,
                                        &spacer_label_)
                                  .SetProperty(
                                      kFlexBehaviorKey,
                                      FlexSpecification(
                                          MinimumFlexSizeRule::kScaleToMinimum,
                                          MaximumFlexSizeRule::kUnbounded)
                                          .WithWeight(1)
                                          .WithOrder(1)),
                              std::move(view2))),
              // Instructions label.
              Builder<Label>()
                  .SetMultiLine(true)
                  .SetHorizontalAlignment(gfx::ALIGN_LEFT)
                  .SetText(kInstructions)))
      .BuildChildren();

  UpdateViews();
}

void FlexLayoutMultipleOrderExample::UpdateViews() {
  // Draw status update
  int width = flex_container_->width();
  int w1 = view1_->width();
  int w2 = view2_->width();
  int wsp = spacer_->width();
  int wa = view_a_->width();
  int wb = view_b_->width();
  int wc = view_c_->width();
  int wd = view_d_->width();

  status_label_->SetText(base::ASCIIToUTF16(base::StringPrintf(
      "Width: %d | V1: %d (A=%d, B=%d) | Spacer: %d | V2: %d (C=%d, D=%d)",
      width, w1, wa, wb, wsp, w2, wc, wd)));

  view_a_label_->SetText(
      base::ASCIIToUTF16(base::StringPrintf("A (w=%d)", wa)));
  view_b_label_->SetText(
      base::ASCIIToUTF16(base::StringPrintf("B (w=%d)", wb)));
  spacer_label_->SetText(
      base::ASCIIToUTF16(base::StringPrintf("Spacer (w=%d)", wsp)));
  view_c_label_->SetText(
      base::ASCIIToUTF16(base::StringPrintf("C (w=%d)", wc)));
  view_d_label_->SetText(
      base::ASCIIToUTF16(base::StringPrintf("D (w=%d)", wd)));
}

}  // namespace views::examples
