// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "cc/input/browser_controls_offset_manager_synchronous.h"

#include "cc/input/browser_controls_offset_manager_client.h"
#include "cc/input/browser_controls_snap_hint.h"
#include "cc/metrics/begin_main_frame_metrics.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/vector2d_f.h"

namespace cc {
namespace {

using ::testing::NiceMock;

class MockClient : public BrowserControlsOffsetManagerClient {
 public:
  float TopControlsHeight() const override { return top_controls_height_; }
  float TopControlsMinHeight() const override { return 0.0f; }
  float BottomControlsHeight() const override {
    return bottom_controls_height_;
  }
  float BottomControlsMinHeight() const override { return 0.0f; }
  void SetCurrentBrowserControlsShownRatio(float top_ratio,
                                           float bottom_ratio) override {
    if (top_ratio == top_ratio_ && bottom_ratio == bottom_ratio_) {
      return;
    }
    top_ratio_ = top_ratio;
    bottom_ratio_ = bottom_ratio;
    DidChangeBrowserControlsPosition();
  }
  float CurrentTopControlsShownRatio() const override { return top_ratio_; }
  float CurrentBottomControlsShownRatio() const override {
    return bottom_ratio_;
  }
  // The real client can only answer these two with a root scroll node.
  gfx::PointF ViewportScrollOffset() const override {
    EXPECT_TRUE(have_root_scroll_node_);
    return gfx::PointF(0.0f, viewport_scroll_offset_y_);
  }
  float MaxViewportScrollOffsetY() const override {
    EXPECT_TRUE(have_root_scroll_node_);
    return 1000.0f;
  }
  MOCK_METHOD(void, DidChangeBrowserControlsPosition, (), (override));
  bool OnlyExpandTopControlsAtPageTop() const override { return false; }
  bool HaveRootScrollNode() const override { return have_root_scroll_node_; }
  MOCK_METHOD(void, SetNeedsCommit, (BeginMainFrameReason), (override));
  float DeviceScaleFactor() const override { return 1.0f; }
  MOCK_METHOD(void,
              ReportBrowserControlsSnapHint,
              (const BrowserControlsSnapHint&),
              (override));

  void set_heights(float top, float bottom) {
    top_controls_height_ = top;
    bottom_controls_height_ = bottom;
  }
  void set_viewport_scroll_offset_y(float y) { viewport_scroll_offset_y_ = y; }
  void set_have_root_scroll_node(bool have_root_scroll_node) {
    have_root_scroll_node_ = have_root_scroll_node;
  }

 private:
  float top_controls_height_ = 100.0f;
  float bottom_controls_height_ = 50.0f;
  float top_ratio_ = 1.0f;
  float bottom_ratio_ = 1.0f;
  float viewport_scroll_offset_y_ = 0.0f;
  bool have_root_scroll_node_ = true;
};

class BrowserControlsOffsetManagerSynchronousTest : public ::testing::Test {
 protected:
  NiceMock<MockClient> client_;
  BrowserControlsOffsetManagerSynchronous manager_{&client_};
};

TEST_F(BrowserControlsOffsetManagerSynchronousTest,
       ScrollIsNotConsumedAndReportsNoSnapHint) {
  EXPECT_CALL(client_, ReportBrowserControlsSnapHint).Times(0);

  manager_.ScrollBegin();
  const gfx::Vector2dF delta(0.0f, 30.0f);
  EXPECT_EQ(delta, manager_.ScrollBy(delta, /*is_inertial=*/false));
  manager_.ScrollEnd(delta);
  EXPECT_FLOAT_EQ(1.0f, manager_.TopControlsShownRatio());
  EXPECT_FALSE(manager_.HasAnimation());
  EXPECT_TRUE(manager_.GetOffsetTagValues().empty());
}

TEST_F(BrowserControlsOffsetManagerSynchronousTest,
       SetTopControlsVisibleHeightCounterScrollsAfterFirstHeight) {
  // The first height places the controls without a counter-scroll.
  EXPECT_EQ(gfx::Vector2dF(), manager_.SetTopControlsVisibleHeight(25));
  EXPECT_FLOAT_EQ(0.25f, manager_.TopControlsShownRatio());
  EXPECT_FALSE(manager_.HasAnimation());
  // The bottom controls stay where they are.
  EXPECT_FLOAT_EQ(1.0f, manager_.BottomControlsShownRatio());

  // Subsequent heights return the counter-scroll delta.
  EXPECT_EQ(gfx::Vector2dF(0, 75), manager_.SetTopControlsVisibleHeight(100));
  EXPECT_FLOAT_EQ(1.0f, manager_.TopControlsShownRatio());
  EXPECT_EQ(gfx::Vector2dF(), manager_.SetTopControlsVisibleHeight(100));

  // Heights outside [0, TopControlsHeight()] are clamped.
  EXPECT_EQ(gfx::Vector2dF(0, -100), manager_.SetTopControlsVisibleHeight(-10));
  EXPECT_FLOAT_EQ(0.0f, manager_.TopControlsShownRatio());
  EXPECT_EQ(gfx::Vector2dF(0, 100), manager_.SetTopControlsVisibleHeight(250));
  EXPECT_FLOAT_EQ(1.0f, manager_.TopControlsShownRatio());
}

TEST_F(BrowserControlsOffsetManagerSynchronousTest,
       SetTopControlsVisibleHeightStartsOverWithoutControls) {
  manager_.SetTopControlsVisibleHeight(100);
  EXPECT_EQ(gfx::Vector2dF(0, -100), manager_.SetTopControlsVisibleHeight(0));

  // Without top controls a height is ignored.
  client_.set_heights(/*top=*/0.0f, /*bottom=*/50.0f);
  manager_.OnBrowserControlsParamsChanged(/*animate_changes=*/false);
  EXPECT_EQ(gfx::Vector2dF(), manager_.SetTopControlsVisibleHeight(50));
  EXPECT_FLOAT_EQ(0.0f, manager_.TopControlsShownRatio());

  // New top controls are placed by their first height, without a
  // counter-scroll.
  client_.set_heights(/*top=*/100.0f, /*bottom=*/50.0f);
  manager_.OnBrowserControlsParamsChanged(/*animate_changes=*/false);
  EXPECT_EQ(gfx::Vector2dF(), manager_.SetTopControlsVisibleHeight(100));
  EXPECT_FLOAT_EQ(1.0f, manager_.TopControlsShownRatio());
  EXPECT_EQ(gfx::Vector2dF(0, -50), manager_.SetTopControlsVisibleHeight(50));
}

TEST_F(BrowserControlsOffsetManagerSynchronousTest,
       SetTopControlsVisibleHeightHandlesHeightResize) {
  // Start with 50px visible out of 100px.
  EXPECT_EQ(gfx::Vector2dF(), manager_.SetTopControlsVisibleHeight(50));
  EXPECT_FLOAT_EQ(0.5f, manager_.TopControlsShownRatio());

  // Growing max height to 200px while visible height stays 50px rescales the
  // ratio and produces no spurious counter-scroll.
  client_.set_heights(/*top=*/200.0f, /*bottom=*/50.0f);
  manager_.OnBrowserControlsParamsChanged(/*animate_changes=*/false);
  EXPECT_FLOAT_EQ(0.25f, manager_.TopControlsShownRatio());
  EXPECT_EQ(gfx::Vector2dF(), manager_.SetTopControlsVisibleHeight(50));
  EXPECT_FLOAT_EQ(0.25f, manager_.TopControlsShownRatio());

  // Growing from 100/100 to 150/150 counter-scrolls by +50.
  client_.set_heights(/*top=*/100.0f, /*bottom=*/50.0f);
  manager_.OnBrowserControlsParamsChanged(/*animate_changes=*/false);
  EXPECT_EQ(gfx::Vector2dF(0.0f, 50.0f),
            manager_.SetTopControlsVisibleHeight(100));
  EXPECT_FLOAT_EQ(1.0f, manager_.TopControlsShownRatio());

  client_.set_heights(/*top=*/150.0f, /*bottom=*/50.0f);
  manager_.OnBrowserControlsParamsChanged(/*animate_changes=*/false);
  EXPECT_FLOAT_EQ(100.0f / 150.0f, manager_.TopControlsShownRatio());
  EXPECT_EQ(gfx::Vector2dF(0.0f, 50.0f),
            manager_.SetTopControlsVisibleHeight(150));
  EXPECT_FLOAT_EQ(1.0f, manager_.TopControlsShownRatio());

  // Shrinking from 150/150 to 100/100 counter-scrolls by -50.
  client_.set_heights(/*top=*/100.0f, /*bottom=*/50.0f);
  manager_.OnBrowserControlsParamsChanged(/*animate_changes=*/false);
  EXPECT_FLOAT_EQ(1.0f, manager_.TopControlsShownRatio());
  EXPECT_EQ(gfx::Vector2dF(0.0f, -50.0f),
            manager_.SetTopControlsVisibleHeight(100));
  EXPECT_FLOAT_EQ(1.0f, manager_.TopControlsShownRatio());

  // Shrinking and growing back before a draw leaves the controls where they
  // were drawn.
  client_.set_heights(/*top=*/50.0f, /*bottom=*/50.0f);
  manager_.OnBrowserControlsParamsChanged(/*animate_changes=*/false);
  client_.set_heights(/*top=*/100.0f, /*bottom=*/50.0f);
  manager_.OnBrowserControlsParamsChanged(/*animate_changes=*/false);
  EXPECT_EQ(gfx::Vector2dF(), manager_.SetTopControlsVisibleHeight(100));
  EXPECT_FLOAT_EQ(1.0f, manager_.TopControlsShownRatio());
}

// At the bottom of the page the viewport that grows with shorter controls has
// already moved the page when the new height arrives. The next draw must not
// move it a second time.
TEST_F(BrowserControlsOffsetManagerSynchronousTest,
       SetTopControlsVisibleHeightAfterShorterControlsAtPageBottom) {
  EXPECT_EQ(gfx::Vector2dF(), manager_.SetTopControlsVisibleHeight(100));

  client_.set_viewport_scroll_offset_y(client_.MaxViewportScrollOffsetY());
  client_.set_heights(/*top=*/50.0f, /*bottom=*/50.0f);
  manager_.OnBrowserControlsParamsChanged(/*animate_changes=*/false);
  EXPECT_FLOAT_EQ(1.0f, manager_.TopControlsShownRatio());
  EXPECT_EQ(gfx::Vector2dF(), manager_.SetTopControlsVisibleHeight(50));

  // Later heights counter-scroll from the shorter controls.
  EXPECT_EQ(gfx::Vector2dF(0.0f, -25.0f),
            manager_.SetTopControlsVisibleHeight(25));
  EXPECT_FLOAT_EQ(0.5f, manager_.TopControlsShownRatio());
}

// Only a page at its bottom, give or take a rounding error, counts as moved by
// the viewport.
TEST_F(BrowserControlsOffsetManagerSynchronousTest,
       SetTopControlsVisibleHeightAfterShorterControlsNearPageBottom) {
  EXPECT_EQ(gfx::Vector2dF(), manager_.SetTopControlsVisibleHeight(100));

  client_.set_viewport_scroll_offset_y(client_.MaxViewportScrollOffsetY() -
                                       1.0f);
  client_.set_heights(/*top=*/50.0f, /*bottom=*/50.0f);
  manager_.OnBrowserControlsParamsChanged(/*animate_changes=*/false);
  EXPECT_EQ(gfx::Vector2dF(0.0f, -50.0f),
            manager_.SetTopControlsVisibleHeight(50));

  client_.set_viewport_scroll_offset_y(client_.MaxViewportScrollOffsetY() -
                                       0.05f);
  client_.set_heights(/*top=*/25.0f, /*bottom=*/50.0f);
  manager_.OnBrowserControlsParamsChanged(/*animate_changes=*/false);
  EXPECT_EQ(gfx::Vector2dF(), manager_.SetTopControlsVisibleHeight(25));
}

// Without a root scroll node there is no viewport to ask, and the next draw
// counter-scrolls as usual.
TEST_F(BrowserControlsOffsetManagerSynchronousTest,
       SetTopControlsVisibleHeightAfterShorterControlsWithoutRootScrollNode) {
  EXPECT_EQ(gfx::Vector2dF(), manager_.SetTopControlsVisibleHeight(100));

  client_.set_have_root_scroll_node(false);
  client_.set_heights(/*top=*/50.0f, /*bottom=*/50.0f);
  manager_.OnBrowserControlsParamsChanged(/*animate_changes=*/false);
  EXPECT_EQ(gfx::Vector2dF(0.0f, -50.0f),
            manager_.SetTopControlsVisibleHeight(50));
}

}  // namespace
}  // namespace cc
