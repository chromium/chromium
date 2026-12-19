// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ash/style/system_decoration.h"

#include <memory>

#include "ash/public/cpp/style/dark_light_mode_controller.h"
#include "ash/test/ash_test_base.h"
#include "ui/aura/window.h"
#include "ui/chromeos/styles/cros_tokens_color_mappings.h"
#include "ui/color/color_id.h"
#include "ui/color/color_provider.h"
#include "ui/compositor/layer.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace ash {

namespace {

// Different types of SystemDecoration implementations.
enum class SystemDecorationType {
  kDecoration,           // Instance of standard `SystemDecoration`.
  kViewDecoration,       // Instance of `SystemViewDecoration` (kRegionLayers).
  kViewLayerDecoration,  // Instance of `SystemViewDecoration` (kViewLayer).
  kWindowDecoration,     // Instance of `SystemWindowDecoration`.
};

// Gets the key and ambient shadow colors from a shadow.
std::pair<SkColor, SkColor> GetShadowColors(SystemDecoration* shadow) {
  gfx::ShadowValues values = shadow->GetShadowValuesForTesting();
  return std::make_pair(values[0].color(), values[1].color());
}

// Add a shadow to the bottom of the native window of a widget and make the
// shadow observe the theme change of the widget.
void AddShadowToWidget(SystemDecoration* shadow, views::Widget* widget) {
  auto* window_layer = widget->GetNativeWindow()->layer();
  auto* shadow_layer = shadow->GetLayer();
  window_layer->Add(shadow_layer);
  window_layer->StackAtBottom(shadow_layer);
  shadow->SetContentBounds(gfx::Rect(window_layer->bounds().size()));
  shadow->ObserveColorProviderSource(widget);
}

}  // namespace

// The parameterized test class for dynamic system shadow and highlight border
// colors.
class SystemDecorationColorTest
    : public AshTestBase,
      public testing::WithParamInterface<SystemDecorationType> {
 public:
  SystemDecorationColorTest() = default;
  SystemDecorationColorTest(const SystemDecorationColorTest&) = delete;
  SystemDecorationColorTest& operator=(const SystemDecorationColorTest&) =
      delete;
  ~SystemDecorationColorTest() override = default;

  // AshTestBase:
  void SetUp() override {
    AshTestBase::SetUp();
    // Create a test widget as the owner of the shadow instances.
    widget_ = CreateTestWidget(
        views::Widget::InitParams::WIDGET_OWNS_NATIVE_WIDGET,
        /*delegate=*/nullptr,
        /*container_id=*/desks_util::GetActiveDeskContainerId(),
        /*bounds=*/gfx::Rect(100, 100, 320, 200));
  }

 protected:
  // Gets the dynamic color resolved by the color provider according to the
  // theme of the `widget_`.
  SkColor GetColor(ui::ColorId color_id) {
    return widget_->GetColorProvider()->GetColor(color_id);
  }

  // Creates a certain type of SystemDecoration instance according to the test
  // parameter.
  std::unique_ptr<SystemDecoration> MakeDecorationAccordingToParam(
      SystemDecoration::ShadowType shadow_type,
      SystemDecoration::HighlightBorderMode border_mode =
          SystemDecoration::HighlightBorderMode::kNone) {
    switch (GetParam()) {
      case SystemDecorationType::kDecoration: {
        auto decoration = SystemDecoration::Create(shadow_type, border_mode);
        AddShadowToWidget(decoration.get(), widget_.get());
        return decoration;
      }
      case SystemDecorationType::kViewDecoration:
        return SystemDecoration::CreateForView(widget_->GetContentsView(),
                                               shadow_type, border_mode);
      case SystemDecorationType::kViewLayerDecoration:
        return SystemDecoration::CreateForView(
            widget_->GetContentsView(), shadow_type, border_mode,
            SystemDecoration::LayerParent::kViewLayer);
      case SystemDecorationType::kWindowDecoration:
        return SystemDecoration::CreateForWindow(widget_->GetNativeWindow(),
                                                 shadow_type, border_mode);
    }
  }

 private:
  // The test widget used as a shadow owner.
  std::unique_ptr<views::Widget> widget_;
};

INSTANTIATE_TEST_SUITE_P(
    MaterialNext,
    SystemDecorationColorTest,
    testing::Values(SystemDecorationType::kDecoration,
                    SystemDecorationType::kViewDecoration,
                    SystemDecorationType::kViewLayerDecoration,
                    SystemDecorationType::kWindowDecoration),
    [](const testing::TestParamInfo<SystemDecorationColorTest::ParamType>&
           info) {
      switch (info.param) {
        case SystemDecorationType::kDecoration:
          return "Decoration";
        case SystemDecorationType::kViewDecoration:
          return "ViewDecoration";
        case SystemDecorationType::kViewLayerDecoration:
          return "ViewLayerDecoration";
        case SystemDecorationType::kWindowDecoration:
          return "WindowDecoration";
      }
    });

// Tests if the colors of system shadow change with shadow types.
TEST_P(SystemDecorationColorTest, UpdateShadowColorsWithType) {
  auto shadow =
      MakeDecorationAccordingToParam(SystemDecoration::ShadowType::kElevation4);
  EXPECT_EQ(GetShadowColors(shadow.get()),
            std::make_pair(
                GetColor(ui::kColorShadowValueKeyShadowElevationFour),
                GetColor(ui::kColorShadowValueAmbientShadowElevationFour)));

  // Change type to kElevation12.
  shadow->SetShadow(SystemDecoration::ShadowType::kElevation12);
  EXPECT_EQ(GetShadowColors(shadow.get()),
            std::make_pair(
                GetColor(ui::kColorShadowValueKeyShadowElevationTwelve),
                GetColor(ui::kColorShadowValueAmbientShadowElevationTwelve)));

  // Change type to kElevation24;
  shadow->SetShadow(SystemDecoration::ShadowType::kElevation24);
  EXPECT_EQ(
      GetShadowColors(shadow.get()),
      std::make_pair(
          GetColor(ui::kColorShadowValueKeyShadowElevationTwentyFour),
          GetColor(ui::kColorShadowValueAmbientShadowElevationTwentyFour)));
}

// Tests if the colors of system shadow change with the themes.
TEST_P(SystemDecorationColorTest, UpdateShadowColorsWithTheme) {
  auto shadow =
      MakeDecorationAccordingToParam(SystemDecoration::ShadowType::kElevation4);

  // Set light mode.
  DarkLightModeController::Get()->SetDarkModeEnabledForTest(false);
  EXPECT_EQ(GetShadowColors(shadow.get()),
            std::make_pair(
                GetColor(ui::kColorShadowValueKeyShadowElevationFour),
                GetColor(ui::kColorShadowValueAmbientShadowElevationFour)));

  // Set dark mode.
  DarkLightModeController::Get()->SetDarkModeEnabledForTest(true);
  EXPECT_EQ(GetShadowColors(shadow.get()),
            std::make_pair(
                GetColor(ui::kColorShadowValueKeyShadowElevationFour),
                GetColor(ui::kColorShadowValueAmbientShadowElevationFour)));
}

// Tests highlight border configuration and dynamic color updates across types
// and themes.
TEST_P(SystemDecorationColorTest, HighlightBorderAndShadow) {
  auto decoration =
      MakeDecorationAccordingToParam(SystemDecoration::ShadowType::kElevation4);
  EXPECT_TRUE(decoration->HasShadow());
  EXPECT_FALSE(decoration->HasHighlightBorder());
  EXPECT_FALSE(decoration->GetHighlightBorderValueForTesting().has_value());

  decoration->SetHighlightBorder(
      SystemDecoration::HighlightBorderMode::kHighlightBorder);
  EXPECT_TRUE(decoration->HasHighlightBorder());

  DarkLightModeController::Get()->SetDarkModeEnabledForTest(false);
  auto border_value = decoration->GetHighlightBorderValueForTesting();
  ASSERT_TRUE(border_value.has_value());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlight),
            border_value->highlight_color());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlightBorder1),
            border_value->border_color());

  // Switch theme to dark mode and verify highlight border colors update.
  DarkLightModeController::Get()->SetDarkModeEnabledForTest(true);
  border_value = decoration->GetHighlightBorderValueForTesting();
  ASSERT_TRUE(border_value.has_value());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlight),
            border_value->highlight_color());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlightBorder1),
            border_value->border_color());

  // Clear shadow: the highlight border automatically switches to
  // kHighlightBorderNoShadow.
  decoration->SetShadow(SystemDecoration::ShadowType::kNone);
  EXPECT_FALSE(decoration->HasShadow());
  border_value = decoration->GetHighlightBorderValueForTesting();
  ASSERT_TRUE(border_value.has_value());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlight),
            border_value->highlight_color());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlightBorder),
            border_value->border_color());

  // Restore shadow: the highlight border automatically switches back to
  // kHighlightBorderOnShadow.
  decoration->SetShadow(SystemDecoration::ShadowType::kElevation4);
  EXPECT_TRUE(decoration->HasShadow());
  border_value = decoration->GetHighlightBorderValueForTesting();
  ASSERT_TRUE(border_value.has_value());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlight),
            border_value->highlight_color());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlightBorder1),
            border_value->border_color());

  decoration->SetHighlightBorder(SystemDecoration::HighlightBorderMode::kNone);
  EXPECT_FALSE(decoration->HasHighlightBorder());
  EXPECT_FALSE(decoration->GetHighlightBorderValueForTesting().has_value());
}

// Tests creating a highlight-border-only decoration via the factory methods.
TEST_P(SystemDecorationColorTest, CreateHighlightBorder) {
  auto decoration = MakeDecorationAccordingToParam(
      SystemDecoration::ShadowType::kNone,
      SystemDecoration::HighlightBorderMode::kHighlightBorder);
  EXPECT_FALSE(decoration->HasShadow());
  EXPECT_TRUE(decoration->HasHighlightBorder());

  DarkLightModeController::Get()->SetDarkModeEnabledForTest(false);
  auto border_value = decoration->GetHighlightBorderValueForTesting();
  ASSERT_TRUE(border_value.has_value());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlight),
            border_value->highlight_color());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlightBorder),
            border_value->border_color());

  DarkLightModeController::Get()->SetDarkModeEnabledForTest(true);
  border_value = decoration->GetHighlightBorderValueForTesting();
  ASSERT_TRUE(border_value.has_value());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlight),
            border_value->highlight_color());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlightBorder),
            border_value->border_color());
}

// Tests creating a combined shadow and highlight border decoration via the
// factory methods.
TEST_P(SystemDecorationColorTest, CreateShadowWithHighlightBorder) {
  auto decoration = MakeDecorationAccordingToParam(
      SystemDecoration::ShadowType::kElevation12,
      SystemDecoration::HighlightBorderMode::kHighlightBorder);
  EXPECT_TRUE(decoration->HasShadow());
  EXPECT_TRUE(decoration->HasHighlightBorder());

  DarkLightModeController::Get()->SetDarkModeEnabledForTest(false);
  EXPECT_EQ(GetShadowColors(decoration.get()),
            std::make_pair(
                GetColor(ui::kColorShadowValueKeyShadowElevationTwelve),
                GetColor(ui::kColorShadowValueAmbientShadowElevationTwelve)));
  auto border_value = decoration->GetHighlightBorderValueForTesting();
  ASSERT_TRUE(border_value.has_value());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlight),
            border_value->highlight_color());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlightBorder1),
            border_value->border_color());

  DarkLightModeController::Get()->SetDarkModeEnabledForTest(true);
  EXPECT_EQ(GetShadowColors(decoration.get()),
            std::make_pair(
                GetColor(ui::kColorShadowValueKeyShadowElevationTwelve),
                GetColor(ui::kColorShadowValueAmbientShadowElevationTwelve)));
  border_value = decoration->GetHighlightBorderValueForTesting();
  ASSERT_TRUE(border_value.has_value());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlight),
            border_value->highlight_color());
  EXPECT_EQ(GetColor(ui::kColorCrosSystemHighlightBorder1),
            border_value->border_color());
}

using SystemDecorationTest = AshTestBase;

// Tests that SystemWindowDecoration layers are stacked at the top when a
// highlight border is present and at the bottom when borderless.
TEST_F(SystemDecorationTest, WindowDecorationLayerStacking) {
  auto widget =
      CreateTestWidget(views::Widget::InitParams::WIDGET_OWNS_NATIVE_WIDGET,
                       /*delegate=*/nullptr,
                       /*container_id=*/desks_util::GetActiveDeskContainerId(),
                       /*bounds=*/gfx::Rect(100, 100, 320, 200));
  aura::Window* window = widget->GetNativeWindow();

  auto decoration = SystemDecoration::CreateForWindow(
      window, SystemDecoration::ShadowType::kElevation4);
  ui::Layer* decoration_layer = decoration->GetLayer();

  // Initially, shadow-only decoration layer is stacked at the bottom.
  EXPECT_EQ(window->layer()->children().front(), decoration_layer);
  EXPECT_NE(window->layer()->children().back(), decoration_layer);

  // After setting highlight border, decoration layer is stacked at the top.
  decoration->SetHighlightBorder(
      SystemDecoration::HighlightBorderMode::kHighlightBorder);
  EXPECT_EQ(window->layer()->children().back(), decoration_layer);
  EXPECT_NE(window->layer()->children().front(), decoration_layer);

  // After clearing highlight border, decoration layer returns to the bottom.
  decoration->SetHighlightBorder(SystemDecoration::HighlightBorderMode::kNone);
  EXPECT_EQ(window->layer()->children().front(), decoration_layer);
  EXPECT_NE(window->layer()->children().back(), decoration_layer);

  // Creating directly with a highlight border stacks the layer at the top.
  decoration = SystemDecoration::CreateForWindow(
      window, SystemDecoration::ShadowType::kElevation4,
      SystemDecoration::HighlightBorderMode::kHighlightBorder);
  EXPECT_EQ(window->layer()->children().back(), decoration->GetLayer());
  EXPECT_NE(window->layer()->children().front(), decoration->GetLayer());
}

// Tests that SystemViewDecoration layers are placed in LayerRegion::kAbove when
// a highlight border is present and LayerRegion::kBelow when borderless.
TEST_F(SystemDecorationTest, ViewDecorationLayerStacking) {
  auto widget =
      CreateTestWidget(views::Widget::InitParams::WIDGET_OWNS_NATIVE_WIDGET,
                       /*delegate=*/nullptr,
                       /*container_id=*/desks_util::GetActiveDeskContainerId(),
                       /*bounds=*/gfx::Rect(100, 100, 320, 200));
  views::View* contents_view = widget->GetContentsView();
  contents_view->SetPaintToLayer();

  auto decoration = SystemDecoration::CreateForView(
      contents_view, SystemDecoration::ShadowType::kElevation4);
  ui::Layer* decoration_layer = decoration->GetLayer();
  ui::Layer* view_layer = contents_view->layer();

  // Initially, shadow-only decoration layer is in LayerRegion::kBelow.
  std::vector<ui::Layer*> layers = contents_view->GetLayersInOrder();
  ASSERT_EQ(layers.size(), 2u);
  EXPECT_EQ(layers[0], decoration_layer);
  EXPECT_EQ(layers[1], view_layer);

  // After setting highlight border, decoration layer moves to
  // LayerRegion::kAbove.
  decoration->SetHighlightBorder(
      SystemDecoration::HighlightBorderMode::kHighlightBorder);
  layers = contents_view->GetLayersInOrder();
  ASSERT_EQ(layers.size(), 2u);
  EXPECT_EQ(layers[0], view_layer);
  EXPECT_EQ(layers[1], decoration_layer);

  // After clearing highlight border, decoration layer returns to
  // LayerRegion::kBelow.
  decoration->SetHighlightBorder(SystemDecoration::HighlightBorderMode::kNone);
  layers = contents_view->GetLayersInOrder();
  ASSERT_EQ(layers.size(), 2u);
  EXPECT_EQ(layers[0], decoration_layer);
  EXPECT_EQ(layers[1], view_layer);

  // Creating directly with a highlight border places the layer in
  // LayerRegion::kAbove.
  decoration = SystemDecoration::CreateForView(
      contents_view, SystemDecoration::ShadowType::kElevation4,
      SystemDecoration::HighlightBorderMode::kHighlightBorder);
  layers = contents_view->GetLayersInOrder();
  ASSERT_EQ(layers.size(), 2u);
  EXPECT_EQ(layers[0], view_layer);
  EXPECT_EQ(layers[1], decoration->GetLayer());
}

// Tests that creating a decoration without a color provider source defers
// highlight border creation until a color provider source is observed.
TEST_F(SystemDecorationTest, DeferHighlightBorderUntilColorProviderObserved) {
  auto widget =
      CreateTestWidget(views::Widget::InitParams::WIDGET_OWNS_NATIVE_WIDGET,
                       /*delegate=*/nullptr,
                       /*container_id=*/desks_util::GetActiveDeskContainerId(),
                       /*bounds=*/gfx::Rect(100, 100, 320, 200));

  auto decoration = SystemDecoration::Create(
      SystemDecoration::ShadowType::kElevation4,
      SystemDecoration::HighlightBorderMode::kHighlightBorder);
  decoration->SetContentBounds(gfx::Rect(100, 100));
  EXPECT_TRUE(decoration->HasShadow());
  EXPECT_TRUE(decoration->HasHighlightBorder());
  // The border is not created yet because there is no color provider source.
  EXPECT_FALSE(decoration->GetHighlightBorderValueForTesting().has_value());

  // Observe the widget's color provider source.
  decoration->ObserveColorProviderSource(widget.get());
  auto border_value = decoration->GetHighlightBorderValueForTesting();
  ASSERT_TRUE(border_value.has_value());
  EXPECT_EQ(widget->GetColorProvider()->GetColor(ui::kColorCrosSystemHighlight),
            border_value->highlight_color());
  EXPECT_EQ(widget->GetColorProvider()->GetColor(
                ui::kColorCrosSystemHighlightBorder1),
            border_value->border_color());
}

// Tests that destroying a SystemViewDecoration removes its layer from the
// view's layer regions.
TEST_F(SystemDecorationTest, ViewDecorationDestruction) {
  auto widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       /*delegate=*/nullptr,
                       /*container_id=*/desks_util::GetActiveDeskContainerId(),
                       /*bounds=*/gfx::Rect(100, 100, 320, 200));
  views::View* contents_view = widget->GetContentsView();
  contents_view->SetPaintToLayer();

  auto decoration = SystemDecoration::CreateForView(
      contents_view, SystemDecoration::ShadowType::kElevation4);
  EXPECT_EQ(contents_view->GetLayersInOrder().size(), 2u);

  decoration.reset();
  EXPECT_EQ(contents_view->GetLayersInOrder().size(), 1u);
  EXPECT_EQ(contents_view->GetLayersInOrder()[0], contents_view->layer());
}

// Tests that destroying the view before the decoration detaches the
// decoration's layer and does not crash on subsequent decoration destruction.
TEST_F(SystemDecorationTest, ViewDecorationViewDeletion) {
  auto widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       /*delegate=*/nullptr,
                       /*container_id=*/desks_util::GetActiveDeskContainerId(),
                       /*bounds=*/gfx::Rect(100, 100, 320, 200));
  views::View* contents_view = widget->GetContentsView();
  auto* child_view =
      contents_view->AddChildView(std::make_unique<views::View>());
  child_view->SetPaintToLayer();

  auto decoration = SystemDecoration::CreateForView(
      child_view, SystemDecoration::ShadowType::kElevation4);
  EXPECT_EQ(child_view->GetLayersInOrder().size(), 2u);

  // Deleting child_view invokes OnViewIsDeleting() on the decoration.
  contents_view->RemoveChildViewT(child_view);
  EXPECT_EQ(decoration->GetLayer()->parent(), nullptr);

  // Resetting the decoration afterwards should be safe and clean.
  decoration.reset();
}

// Tests that SystemViewDecoration with LayerParent::kViewLayer parents the
// decoration layer directly under the view's layer, stacks it at the top when
// a highlight border is present and at the bottom when borderless, and tracks
// the view's local bounds.
TEST_F(SystemDecorationTest, ViewLayerDecorationStackingAndBounds) {
  auto widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       /*delegate=*/nullptr,
                       /*container_id=*/desks_util::GetActiveDeskContainerId(),
                       /*bounds=*/gfx::Rect(100, 100, 320, 200));
  views::View* contents_view = widget->GetContentsView();
  auto* child_view =
      contents_view->AddChildView(std::make_unique<views::View>());
  child_view->SetBounds(20, 30, 150, 80);

  auto* sub_child = child_view->AddChildView(std::make_unique<views::View>());
  sub_child->SetPaintToLayer();

  auto decoration = SystemDecoration::CreateForView(
      child_view, SystemDecoration::ShadowType::kElevation4,
      SystemDecoration::HighlightBorderMode::kNone,
      SystemDecoration::LayerParent::kViewLayer);
  ASSERT_TRUE(child_view->layer());
  ui::Layer* decoration_layer = decoration->GetLayer();
  EXPECT_EQ(child_view->layer(), decoration_layer->parent());
  EXPECT_EQ(gfx::Rect(150, 80), decoration->GetContentBounds());

  // Initially, shadow-only decoration layer is stacked at the bottom of
  // child_view->layer().
  EXPECT_EQ(child_view->layer()->children().front(), decoration_layer);
  EXPECT_EQ(child_view->layer()->children().back(), sub_child->layer());

  // After setting highlight border, decoration layer is stacked at the top.
  decoration->SetHighlightBorder(
      SystemDecoration::HighlightBorderMode::kHighlightBorder);
  EXPECT_EQ(child_view->layer()->children().back(), decoration_layer);
  EXPECT_EQ(child_view->layer()->children().front(), sub_child->layer());

  // After clearing highlight border, decoration layer returns to the bottom.
  decoration->SetHighlightBorder(SystemDecoration::HighlightBorderMode::kNone);
  EXPECT_EQ(child_view->layer()->children().front(), decoration_layer);
  EXPECT_EQ(child_view->layer()->children().back(), sub_child->layer());

  // Updating the view's bounds updates the decoration's content bounds to the
  // view's local bounds (origin 0, 0).
  child_view->SetBounds(40, 50, 200, 100);
  EXPECT_EQ(gfx::Rect(200, 100), decoration->GetContentBounds());

  // Creating directly with a highlight border stacks the layer at the top.
  decoration = SystemDecoration::CreateForView(
      child_view, SystemDecoration::ShadowType::kNone,
      SystemDecoration::HighlightBorderMode::kHighlightBorder,
      SystemDecoration::LayerParent::kViewLayer);
  EXPECT_EQ(child_view->layer(), decoration->GetLayer()->parent());
  EXPECT_EQ(child_view->layer()->children().back(), decoration->GetLayer());
  EXPECT_EQ(gfx::Rect(200, 100), decoration->GetContentBounds());

  // Destroying the decoration detaches its layer from child_view->layer().
  decoration.reset();
  EXPECT_EQ(child_view->layer()->children().size(), 1u);
  EXPECT_EQ(child_view->layer()->children()[0], sub_child->layer());
}

// Tests that destroying the view before a LayerParent::kViewLayer decoration
// detaches the decoration's layer and does not crash on subsequent decoration
// destruction.
TEST_F(SystemDecorationTest, ViewLayerDecorationViewDeletion) {
  auto widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       /*delegate=*/nullptr,
                       /*container_id=*/desks_util::GetActiveDeskContainerId(),
                       /*bounds=*/gfx::Rect(100, 100, 320, 200));
  views::View* contents_view = widget->GetContentsView();
  auto* child_view =
      contents_view->AddChildView(std::make_unique<views::View>());

  auto decoration = SystemDecoration::CreateForView(
      child_view, SystemDecoration::ShadowType::kNone,
      SystemDecoration::HighlightBorderMode::kHighlightBorder,
      SystemDecoration::LayerParent::kViewLayer);
  EXPECT_EQ(child_view->layer(), decoration->GetLayer()->parent());

  // Deleting child_view invokes OnViewIsDeleting() on the decoration.
  contents_view->RemoveChildViewT(child_view);
  EXPECT_EQ(decoration->GetLayer()->parent(), nullptr);

  // Resetting the decoration afterwards should be safe and clean.
  decoration.reset();
}

// Tests that SystemViewDecoration marks newly created layers non-opaque while
// preserving the opaqueness hint on views that already paint to a layer.
TEST_F(SystemDecorationTest, ViewDecorationPreservesExplicitLayerOpaqueness) {
  auto widget =
      CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET,
                       /*delegate=*/nullptr,
                       /*container_id=*/desks_util::GetActiveDeskContainerId(),
                       /*bounds=*/gfx::Rect(100, 100, 320, 200));
  views::View* contents_view = widget->GetContentsView();

  // Layerless view gets a non-opaque layer created by SystemViewDecoration.
  auto* implicit_view =
      contents_view->AddChildView(std::make_unique<views::View>());
  auto implicit_decoration = SystemDecoration::CreateForView(
      implicit_view, SystemDecoration::ShadowType::kElevation4);
  ASSERT_TRUE(implicit_view->layer());
  EXPECT_FALSE(implicit_view->layer()->fills_bounds_opaquely());

  // View with an explicit opaque layer preserves opaqueness across highlight
  // border toggles (which move the decoration layer between regions).
  auto* opaque_view =
      contents_view->AddChildView(std::make_unique<views::View>());
  opaque_view->SetPaintToLayer();
  ASSERT_TRUE(opaque_view->layer()->fills_bounds_opaquely());
  auto opaque_decoration = SystemDecoration::CreateForView(
      opaque_view, SystemDecoration::ShadowType::kElevation4);
  EXPECT_TRUE(opaque_view->layer()->fills_bounds_opaquely());
  opaque_decoration->SetHighlightBorder(
      SystemDecoration::HighlightBorderMode::kHighlightBorder);
  EXPECT_TRUE(opaque_view->layer()->fills_bounds_opaquely());
  opaque_decoration->SetHighlightBorder(
      SystemDecoration::HighlightBorderMode::kNone);
  EXPECT_TRUE(opaque_view->layer()->fills_bounds_opaquely());
}

}  // namespace ash
