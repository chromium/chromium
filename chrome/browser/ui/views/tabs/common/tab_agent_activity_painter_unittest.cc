// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/tabs/common/tab_agent_activity_painter.h"

#include <algorithm>
#include <initializer_list>
#include <memory>
#include <utility>

#include "base/memory/raw_ptr.h"
#include "base/test/bind.h"
#include "base/time/time.h"
#include "chrome/browser/ui/color/chrome_color_id.h"
#include "chrome/browser/ui/tabs/tab_enums.h"
#include "chrome/browser/ui/views/tabs/common/tab_agent_activity_shader.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "third_party/skia/include/core/SkM44.h"
#include "ui/color/color_id.h"
#include "ui/color/color_mixer.h"
#include "ui/color/color_provider.h"
#include "ui/color/color_recipe.h"
#include "ui/compositor/compositor.h"
#include "ui/gfx/animation/animation_test_api.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/rounded_corners_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"

namespace {

int CountNonTransparentPixels(const SkBitmap& bitmap) {
  int count = 0;
  for (int y = 0; y < bitmap.height(); ++y) {
    for (int x = 0; x < bitmap.width(); ++x) {
      if (SkColorGetA(bitmap.getColor(x, y)) > 0) {
        ++count;
      }
    }
  }
  return count;
}

TabAgentActivityPaintParams DefaultOuterParams() {
  return TabAgentActivityPaintParams{
      .paint_bounds = gfx::RectF(6.0f, 0.0f, 188.0f, 40.0f),
      .shape_rect = gfx::RectF(12.0f, 6.0f, 176.0f, 28.0f),
      .shape_radii = gfx::RoundedCornersF(10.0f),
      .mode = TabAgentActivityPaintParams::RenderMode::kOuterGlow,
      .fade_left_edge = true,
      .fade_right_edge = true,
  };
}

TabAgentActivityPaintParams DefaultInnerParams() {
  return TabAgentActivityPaintParams{
      .paint_bounds = gfx::RectF(0.0f, 0.0f, 200.0f, 36.0f),
      .shape_rect = gfx::RectF(0.0f, 0.0f, 200.0f, 36.0f),
      .shape_radii = gfx::RoundedCornersF(8.0f),
      .mode = TabAgentActivityPaintParams::RenderMode::kInnerRim,
  };
}

TabAgentActivityPalette ResolvePaletteWithColors(
    std::initializer_list<std::pair<ui::ColorId, SkColor>> colors) {
  ui::ColorProvider provider;
  ui::ColorMixer& mixer = provider.AddMixer();
  for (const auto& [id, color] : colors) {
    mixer[id] = {color};
  }
  provider.GenerateColorMapForTesting();
  return TabAgentActivityPainter::ResolvePalette(&provider);
}

class ScopedReducedMotion {
 public:
  explicit ScopedReducedMotion(bool prefers_reduced_motion)
      : resetter_(gfx::AnimationTestApi::SetPrefersReducedMotionForTesting(
            prefers_reduced_motion)) {}
  ScopedReducedMotion(const ScopedReducedMotion&) = delete;
  ScopedReducedMotion& operator=(const ScopedReducedMotion&) = delete;
  ~ScopedReducedMotion() = default;

 private:
  gfx::AnimationTestApi::PrefersReducedMotionResetter resetter_;
};

class TabAgentActivityPainterTest : public views::ViewsTestBase {
 public:
  void SetUp() override {
    views::ViewsTestBase::SetUp();
    widget_ = CreateTestWidget(views::Widget::InitParams::CLIENT_OWNS_WIDGET);
    host_ = widget_->SetContentsView(std::make_unique<views::View>());
    host_->SetBounds(0, 0, 200, 40);
    widget_->Show();

    painter_ = std::make_unique<TabAgentActivityPainter>(
        host_, base::BindLambdaForTesting([this]() { ++fade_out_count_; }));
    painter_->OnAddedToWidget();
    painter_->SetHardwareAccelerationForTesting(true);
    now_ = base::TimeTicks::Now();
  }

  void TearDown() override {
    painter_.reset();
    host_ = nullptr;
    widget_.reset();
    views::ViewsTestBase::TearDown();
  }

  void Step(int delta_ms) {
    now_ += base::Milliseconds(delta_ms);
    painter_->OnAnimationStep(now_);
  }

  void FadeInToSteadyState(tabs::AgentActivityState state) {
    painter_->SetState(state);
    Step(0);
    Step(250);
  }

  SkBitmap PaintToBitmap(const TabAgentActivityPaintParams& params) {
    gfx::Canvas canvas(gfx::Size(200, 40), 1.0f, /*is_opaque=*/false);
    painter_->Paint(&canvas, params);
    return canvas.GetBitmap();
  }

  bool IsObservingCompositor(
      const TabAgentActivityPainter* painter = nullptr) const {
    return widget_->GetCompositor()->HasAnimationObserver(
        painter ? painter : painter_.get());
  }

 protected:
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<views::View> host_ = nullptr;
  std::unique_ptr<TabAgentActivityPainter> painter_;
  int fade_out_count_ = 0;
  base::TimeTicks now_;
};

TEST_F(TabAgentActivityPainterTest, FadeLifecycleAndReversal) {
  const ScopedReducedMotion reduced_motion_off(false);

  EXPECT_FALSE(painter_->IsShowing());
  EXPECT_FALSE(IsObservingCompositor());
  // Painting while inactive is a no-op.
  EXPECT_EQ(CountNonTransparentPixels(PaintToBitmap(DefaultOuterParams())), 0);

  // Toggling off before any animation step immediately clears showing state.
  painter_->SetState(tabs::AgentActivityState::kViewing);
  painter_->SetState(tabs::AgentActivityState::kNone);
  EXPECT_FALSE(painter_->IsShowing());
  EXPECT_FALSE(IsObservingCompositor());
  EXPECT_EQ(fade_out_count_, 1);

  // Fade in to 1.0f over 200ms and keep ticking in hardware mode.
  painter_->SetState(tabs::AgentActivityState::kViewing);
  EXPECT_TRUE(painter_->IsShowing());
  EXPECT_TRUE(IsObservingCompositor());
  Step(0);
  EXPECT_FLOAT_EQ(painter_->opacity(), 0.0f);
  Step(100);
  EXPECT_NEAR(painter_->opacity(), 0.5f, 0.05f);
  Step(150);
  EXPECT_FLOAT_EQ(painter_->opacity(), 1.0f);
  EXPECT_TRUE(IsObservingCompositor());
  EXPECT_EQ(fade_out_count_, 1);

  // Direct state-to-state transition at steady state holds opacity 1.0f.
  painter_->SetState(tabs::AgentActivityState::kWorking);
  Step(20);
  EXPECT_FLOAT_EQ(painter_->opacity(), 1.0f);
  EXPECT_GT(CountNonTransparentPixels(PaintToBitmap(DefaultOuterParams())), 0);

  // Mid-fade-out reversal back to active suppresses on_fade_out_complete_.
  painter_->SetState(tabs::AgentActivityState::kNone);
  Step(10);
  Step(100);
  EXPECT_NEAR(painter_->opacity(), 0.5f, 0.05f);
  EXPECT_EQ(fade_out_count_, 1);

  painter_->SetState(tabs::AgentActivityState::kPaused);
  Step(20);
  Step(230);
  EXPECT_FLOAT_EQ(painter_->opacity(), 1.0f);
  EXPECT_EQ(fade_out_count_, 1);

  // Full fade-out detaches compositor and fires callback once.
  painter_->SetState(tabs::AgentActivityState::kNone);
  Step(10);
  Step(200);
  EXPECT_FLOAT_EQ(painter_->opacity(), 0.0f);
  EXPECT_FALSE(painter_->IsShowing());
  EXPECT_FALSE(IsObservingCompositor());
  EXPECT_EQ(fade_out_count_, 2);
}

TEST_F(TabAgentActivityPainterTest, SoftwareFallbackAndHardwareToggle) {
  const ScopedReducedMotion reduced_motion_off(false);

  // In software mode, fade-in observes the compositor until opacity settles
  // at 1.0f, then automatically detaches (preventing a 60fps static tick).
  painter_->SetHardwareAccelerationForTesting(false);
  painter_->SetState(tabs::AgentActivityState::kWorking);
  EXPECT_TRUE(IsObservingCompositor());
  Step(0);
  Step(100);
  EXPECT_NEAR(painter_->opacity(), 0.5f, 0.05f);
  EXPECT_TRUE(IsObservingCompositor());
  Step(150);
  EXPECT_FLOAT_EQ(painter_->opacity(), 1.0f);
  EXPECT_FALSE(IsObservingCompositor());

  // Software fallback paints outer glow (top bevel y=0 clear, pill interior
  // cut out), bottom-only viewing line (y=3 clear), and inner rim cleanly.
  SkBitmap outer_working = PaintToBitmap(DefaultOuterParams());
  EXPECT_GT(CountNonTransparentPixels(outer_working), 0);
  EXPECT_EQ(SkColorGetA(outer_working.getColor(100, 0)), 0u);
  EXPECT_EQ(SkColorGetA(outer_working.getColor(100, 20)), 0u);

  painter_->SetState(tabs::AgentActivityState::kViewing);
  SkBitmap outer_viewing = PaintToBitmap(DefaultOuterParams());
  EXPECT_GT(CountNonTransparentPixels(outer_viewing), 0);
  EXPECT_EQ(SkColorGetA(outer_viewing.getColor(100, 0)), 0u);
  EXPECT_EQ(SkColorGetA(outer_viewing.getColor(100, 3)), 0u);

  painter_->SetState(tabs::AgentActivityState::kPaused);
  EXPECT_GT(CountNonTransparentPixels(PaintToBitmap(DefaultInnerParams())), 0);

  // Runtime toggle back to GPU re-attaches without flashing opacity; toggling
  // back to software detaches immediately while settled.
  painter_->SetHardwareAccelerationForTesting(true);
  EXPECT_TRUE(IsObservingCompositor());
  EXPECT_FLOAT_EQ(painter_->opacity(), 1.0f);

  painter_->SetHardwareAccelerationForTesting(false);
  EXPECT_FALSE(IsObservingCompositor());
  EXPECT_FLOAT_EQ(painter_->opacity(), 1.0f);
}

TEST_F(TabAgentActivityPainterTest, VisibilityReparentingAndTeardown) {
  const ScopedReducedMotion reduced_motion_off(false);

  // Setting state while hidden snaps opacity to 1.0f without flashing back to
  // 0.0f on the first animation step after becoming visible again.
  host_->SetVisible(false);
  painter_->OnVisibilityChanged();
  painter_->SetState(tabs::AgentActivityState::kWorking);
  EXPECT_FLOAT_EQ(painter_->opacity(), 1.0f);
  EXPECT_FALSE(IsObservingCompositor());
  host_->SetVisible(true);
  painter_->OnVisibilityChanged();
  EXPECT_TRUE(IsObservingCompositor());
  Step(0);
  EXPECT_FLOAT_EQ(painter_->opacity(), 1.0f);

  // Hiding the widget detaches the compositor even while IsDrawn() stays true;
  // showing again resumes at opacity 1.0f.
  widget_->Hide();
  painter_->OnVisibilityChanged();
  EXPECT_FALSE(IsObservingCompositor());
  widget_->Show();
  painter_->OnVisibilityChanged();
  EXPECT_TRUE(IsObservingCompositor());
  EXPECT_FLOAT_EQ(painter_->opacity(), 1.0f);

  // Hiding the widget mid-fade-out finalizes fade-out cleanly.
  painter_->SetState(tabs::AgentActivityState::kNone);
  Step(10);
  Step(100);
  EXPECT_GT(painter_->opacity(), 0.0f);
  widget_->Hide();
  painter_->OnVisibilityChanged();
  EXPECT_FALSE(painter_->IsShowing());
  EXPECT_FALSE(IsObservingCompositor());
  EXPECT_EQ(fade_out_count_, 1);

  // OnRemovedFromWidget() mid-fade-out finalizes fade-out cleanly.
  widget_->Show();
  painter_->OnVisibilityChanged();
  FadeInToSteadyState(tabs::AgentActivityState::kWorking);
  painter_->SetState(tabs::AgentActivityState::kNone);
  EXPECT_TRUE(painter_->IsShowing());
  painter_->OnRemovedFromWidget();
  EXPECT_FALSE(painter_->IsShowing());
  EXPECT_FALSE(IsObservingCompositor());
  EXPECT_FLOAT_EQ(painter_->opacity(), 0.0f);
  EXPECT_EQ(fade_out_count_, 2);

  // OnCompositingShuttingDown() mid-fade-out finalizes fade-out cleanly.
  painter_->OnAddedToWidget();
  FadeInToSteadyState(tabs::AgentActivityState::kWorking);
  painter_->SetState(tabs::AgentActivityState::kNone);
  EXPECT_TRUE(IsObservingCompositor());
  painter_->OnCompositingShuttingDown(widget_->GetCompositor());
  EXPECT_FALSE(painter_->IsShowing());
  EXPECT_FALSE(IsObservingCompositor());
  EXPECT_EQ(fade_out_count_, 3);

  // StopImmediately clears showing state without firing on_fade_out_complete_.
  painter_->OnAddedToWidget();
  painter_->SetState(tabs::AgentActivityState::kWorking);
  EXPECT_TRUE(IsObservingCompositor());
  painter_->StopImmediately();
  EXPECT_FALSE(painter_->IsShowing());
  EXPECT_FLOAT_EQ(painter_->opacity(), 0.0f);
  EXPECT_FALSE(IsObservingCompositor());
  EXPECT_EQ(fade_out_count_, 3);

  // Pre-widget SetState() followed by OnAddedToWidget() attaches cleanly, and
  // destroying the painter while observing the compositor detaches safely.
  {
    auto child_owner = std::make_unique<views::View>();
    views::View* child = child_owner.get();
    TabAgentActivityPainter pre_widget_painter(child);
    pre_widget_painter.SetHardwareAccelerationForTesting(true);
    pre_widget_painter.SetState(tabs::AgentActivityState::kWorking);
    EXPECT_FLOAT_EQ(pre_widget_painter.opacity(), 1.0f);
    EXPECT_FALSE(IsObservingCompositor(&pre_widget_painter));

    host_->AddChildView(std::move(child_owner));
    pre_widget_painter.OnAddedToWidget();
    EXPECT_TRUE(IsObservingCompositor(&pre_widget_painter));
    // Let pre_widget_painter destruct while actively observing the compositor.
  }
  host_->RemoveAllChildViews();

  // Re-entrantly destroying the painter from on_fade_out_complete_ must not
  // UAF on either synchronous SetState(kNone) or OnAnimationStep() fade-out.
  for (bool via_animation_step : {false, true}) {
    std::unique_ptr<TabAgentActivityPainter> self_destroying;
    bool destroyed_in_callback = false;
    self_destroying = std::make_unique<TabAgentActivityPainter>(
        host_, base::BindLambdaForTesting([&]() {
          destroyed_in_callback = true;
          self_destroying.reset();
        }));
    self_destroying->OnAddedToWidget();
    self_destroying->SetHardwareAccelerationForTesting(true);
    self_destroying->SetState(tabs::AgentActivityState::kWorking);
    if (via_animation_step) {
      base::TimeTicks t = base::TimeTicks::Now();
      self_destroying->OnAnimationStep(t);
      self_destroying->OnAnimationStep(t + base::Milliseconds(250));
      self_destroying->SetState(tabs::AgentActivityState::kNone);
      self_destroying->OnAnimationStep(t + base::Milliseconds(260));
      self_destroying->OnAnimationStep(t + base::Milliseconds(500));
    } else {
      self_destroying->SetState(tabs::AgentActivityState::kNone);
    }
    EXPECT_TRUE(destroyed_in_callback);
    EXPECT_EQ(self_destroying, nullptr);
  }
}

TEST_F(TabAgentActivityPainterTest, ReducedMotionRuntimeTransitions) {
  // Reduced motion ON from start snaps opacity without observing compositor
  // and still renders a visible static pose.
  {
    const ScopedReducedMotion reduced_motion_on(true);
    painter_->SetState(tabs::AgentActivityState::kWorking);
    EXPECT_TRUE(painter_->IsShowing());
    EXPECT_FLOAT_EQ(painter_->opacity(), 1.0f);
    EXPECT_FALSE(IsObservingCompositor());
    EXPECT_GT(CountNonTransparentPixels(PaintToBitmap(DefaultOuterParams())),
              0);

    painter_->SetState(tabs::AgentActivityState::kNone);
    EXPECT_FALSE(painter_->IsShowing());
    EXPECT_FLOAT_EQ(painter_->opacity(), 0.0f);
    EXPECT_EQ(fade_out_count_, 1);
  }

  // OFF -> ON mid-fade-in via OnThemeChanged snaps opacity to 1.0f and
  // detaches.
  {
    const ScopedReducedMotion reduced_motion_off(false);
    painter_->SetState(tabs::AgentActivityState::kWorking);
    EXPECT_FLOAT_EQ(painter_->opacity(), 0.0f);
    EXPECT_TRUE(IsObservingCompositor());
  }
  {
    const ScopedReducedMotion reduced_motion_on(true);
    painter_->OnThemeChanged();
    EXPECT_TRUE(painter_->IsShowing());
    EXPECT_FLOAT_EQ(painter_->opacity(), 1.0f);
    EXPECT_FALSE(IsObservingCompositor());
  }

  // ON -> OFF resumes compositor; OFF -> ON mid-fade-out finalizes via
  // OnThemeChanged rather than stranding.
  {
    const ScopedReducedMotion reduced_motion_off(false);
    painter_->OnThemeChanged();
    EXPECT_TRUE(IsObservingCompositor());
    painter_->SetState(tabs::AgentActivityState::kNone);
    EXPECT_TRUE(painter_->IsShowing());
  }
  {
    const ScopedReducedMotion reduced_motion_on(true);
    painter_->OnThemeChanged();
    EXPECT_FALSE(painter_->IsShowing());
    EXPECT_FLOAT_EQ(painter_->opacity(), 0.0f);
    EXPECT_FALSE(IsObservingCompositor());
    EXPECT_EQ(fade_out_count_, 2);
  }

  // OnAnimationStep() also finalizes when reduced motion turns ON mid-fade-out.
  {
    const ScopedReducedMotion reduced_motion_off(false);
    FadeInToSteadyState(tabs::AgentActivityState::kWorking);
    painter_->SetState(tabs::AgentActivityState::kNone);
    EXPECT_TRUE(IsObservingCompositor());
  }
  {
    const ScopedReducedMotion reduced_motion_on(true);
    Step(16);
    EXPECT_FALSE(painter_->IsShowing());
    EXPECT_FALSE(IsObservingCompositor());
    EXPECT_EQ(fade_out_count_, 3);
  }
}

TEST(TabAgentActivityPaletteTest, ResolvePaletteThemesAndFallbacks) {
  // Null or unpopulated ColorProvider falls back to default light palette.
  EXPECT_FALSE(TabAgentActivityPainter::ResolvePalette(nullptr).is_dark);
  ui::ColorProvider empty_provider;
  empty_provider.GenerateColorMapForTesting();
  EXPECT_FALSE(
      TabAgentActivityPainter::ResolvePalette(&empty_provider).is_dark);

  // Light Baseline.
  TabAgentActivityPalette light = ResolvePaletteWithColors({
      {ui::kColorSysHeader, SkColorSetRGB(0xD3, 0xE3, 0xFD)},
      {ui::kColorSysStateHeaderHover, SkColorSetRGB(0xA8, 0xC7, 0xFA)},
      {ui::kColorSysPrimary, SkColorSetRGB(0x0B, 0x57, 0xD0)},
      {ui::kColorSysHeaderContainer, SkColorSetRGB(0xEC, 0xF3, 0xFE)},
  });
  EXPECT_FALSE(light.is_dark);
  EXPECT_NEAR(light.accent.x, 0xA8 / 255.0f, 0.01f);
  EXPECT_GT(light.end.x, light.accent.x);
  EXPECT_LT(light.rim.x, light.accent.x);

  // Dark Baseline.
  TabAgentActivityPalette dark = ResolvePaletteWithColors({
      {ui::kColorSysHeader, SkColorSetRGB(0x1F, 0x20, 0x20)},
      {ui::kColorSysStateHeaderHover, SkColorSetRGB(0x00, 0x4A, 0x77)},
      {ui::kColorSysPrimary, SkColorSetRGB(0xA8, 0xC7, 0xFA)},
      {ui::kColorSysHeaderContainer, SkColorSetRGB(0x3C, 0x3C, 0x3C)},
  });
  EXPECT_TRUE(dark.is_dark);
  EXPECT_GT(dark.rim.z, dark.accent.z);

  // Low-chroma chromatic theme (spread 14 >= 12) stays on chromatic branch.
  TabAgentActivityPalette low_chroma = ResolvePaletteWithColors({
      {ui::kColorSysHeader, SkColorSetRGB(0x1E, 0x22, 0x20)},
      {ui::kColorSysStateHeaderHover, SkColorSetRGB(0x36, 0x44, 0x3E)},
      {ui::kColorSysPrimary, SkColorSetRGB(0x6D, 0xD5, 0x8C)},
      {ui::kColorSysHeaderContainer, SkColorSetRGB(0x2A, 0x33, 0x2F)},
  });
  EXPECT_TRUE(low_chroma.is_dark);
  EXPECT_GT(low_chroma.rim.y - low_chroma.rim.x, 20.0f / 255.0f);

  // Custom CWS / High Contrast themes override kColorTabBackgroundInactive*.
  TabAgentActivityPalette custom = ResolvePaletteWithColors({
      {ui::kColorSysHeader, SkColorSetRGB(0xD3, 0xE3, 0xFD)},
      {ui::kColorSysStateHeaderHover, SkColorSetRGB(0xA8, 0xC7, 0xFA)},
      {kColorTabBackgroundInactiveFrameActive, SkColorSetRGB(0x10, 0x10, 0x10)},
      {kColorTabBackgroundInactiveHoverFrameActive,
       SkColorSetRGB(0x80, 0x20, 0x20)},
      {ui::kColorSysPrimary, SkColorSetRGB(0xFF, 0x80, 0x80)},
  });
  EXPECT_TRUE(custom.is_dark);
  EXPECT_GT(custom.accent.x, custom.accent.z);

  // Neutral grey detection via RGB spread fallback (Light + Dark
  // kChromeDarkNeutrals26 #1C1E22/#42444D) without neutral ref tokens.
  auto expect_neutral_grey = [](const SkV4& c) {
    const float spread = std::max({c.x, c.y, c.z}) - std::min({c.x, c.y, c.z});
    EXPECT_LT(spread, 12.0f / 255.0f);
  };
  TabAgentActivityPalette light_grey = ResolvePaletteWithColors({
      {ui::kColorSysHeader, SkColorSetRGB(0xE3, 0xE3, 0xE3)},
      {ui::kColorSysStateHeaderHover, SkColorSetRGB(0xC7, 0xC7, 0xC7)},
      {ui::kColorSysPrimary, SkColorSetRGB(0x0B, 0x57, 0xD0)},
      // Chromatic header container must not tint light-grey `end`.
      {ui::kColorSysHeaderContainer, SkColorSetRGB(0xEC, 0xF3, 0xFE)},
  });
  EXPECT_FALSE(light_grey.is_dark);
  expect_neutral_grey(light_grey.comp);
  expect_neutral_grey(light_grey.end);
  expect_neutral_grey(light_grey.rim);

  TabAgentActivityPalette dark_grey = ResolvePaletteWithColors({
      {ui::kColorSysHeader, SkColorSetRGB(0x1C, 0x1E, 0x22)},
      {ui::kColorSysStateHeaderHover, SkColorSetRGB(0x42, 0x44, 0x4D)},
      {ui::kColorSysPrimary, SkColorSetRGB(0xA8, 0xC7, 0xFA)},
      {ui::kColorSysHeaderContainer, SkColorSetRGB(0x36, 0x38, 0x40)},
  });
  EXPECT_TRUE(dark_grey.is_dark);
  expect_neutral_grey(dark_grey.comp);
  expect_neutral_grey(dark_grey.end);
  expect_neutral_grey(dark_grey.rim);

  // Neutral token matching independently selects the grey branch even when the
  // ref neutral tokens have an RGB spread >= 12 (i.e. IsNeutralGrey is false):
  // dark grey mixes toward white instead of vivid green primary.
  constexpr SkColor kTintedNeutralHeader = SkColorSetRGB(0x18, 0x18, 0x28);
  constexpr SkColor kTintedNeutralHover = SkColorSetRGB(0x38, 0x38, 0x48);
  TabAgentActivityPalette token_matched = ResolvePaletteWithColors({
      {ui::kColorSysHeader, kTintedNeutralHeader},
      {ui::kColorSysStateHeaderHover, kTintedNeutralHover},
      {ui::kColorRefNeutral12, kTintedNeutralHeader},
      {ui::kColorRefNeutral30, kTintedNeutralHover},
      {ui::kColorSysPrimary, SkColorSetRGB(0x00, 0xFF, 0x00)},
      {ui::kColorSysHeaderContainer, SkColorSetRGB(0x28, 0x28, 0x38)},
  });
  EXPECT_TRUE(token_matched.is_dark);
  // Mixing hover (0x38,0x38,0x48) toward white keeps R == G, whereas mixing
  // toward green primary (0x00,0xFF,0x00) would push G far above R.
  EXPECT_NEAR(token_matched.rim.x, token_matched.rim.y, 0.01f);
}

}  // namespace
