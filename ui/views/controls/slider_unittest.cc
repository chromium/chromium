// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/controls/slider.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/rtl.h"
#include "base/i18n/tag_converters.h"
#include "base/i18n/test/scoped_rtl_for_testing.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/accessibility/ax_enums.mojom.h"
#include "ui/events/event.h"
#include "ui/events/gesture_event_details.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/events/test/event_generator.h"
#include "ui/views/accessibility/view_accessibility.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/test/ax_event_counter.h"
#include "ui/views/test/slider_test_api.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"
#include "ui/views/widget/widget_utils.h"

namespace {

// A views::SliderListener that tracks simple event call history.
class TestSliderListener : public views::SliderListener {
 public:
  TestSliderListener() = default;

  TestSliderListener(const TestSliderListener&) = delete;
  TestSliderListener& operator=(const TestSliderListener&) = delete;

  ~TestSliderListener() override = default;

  int value_changed_count() const { return value_changed_count_; }

  views::Slider* last_sender() const { return last_sender_; }

  float last_value() const { return last_value_; }

  views::SliderChangeReason last_reason() const { return last_reason_; }

  // views::SliderListener:
  void SliderValueChanged(views::Slider* sender,
                          float value,
                          float old_value,
                          views::SliderChangeReason reason) override;

 private:
  int value_changed_count_ = 0;
  raw_ptr<views::Slider> last_sender_ = nullptr;
  float last_value_ = 0.f;
  views::SliderChangeReason last_reason_ = views::SliderChangeReason::kByApi;
};

void TestSliderListener::SliderValueChanged(views::Slider* sender,
                                            float value,
                                            float old_value,
                                            views::SliderChangeReason reason) {
  ++value_changed_count_;
  last_sender_ = sender;
  last_value_ = value;
  last_reason_ = reason;
}

}  // namespace

namespace views {

// Base test fixture for Slider tests.
enum class TestSliderType {
  kContinuousTest,       // ContinuousSlider
  kDiscreteEnd2EndTest,  // DiscreteSlider with 0 and 1 in the list of values.
  kDiscreteInnerTest,    // DiscreteSlider excluding 0 and 1.
};

// Parameter specifies whether to test ContinuousSlider (true) or
// DiscreteSlider(false).
class SliderTest : public views::ViewsTestBase,
                   public testing::WithParamInterface<TestSliderType> {
 public:
  SliderTest() = default;

  SliderTest(const SliderTest&) = delete;
  SliderTest& operator=(const SliderTest&) = delete;

  ~SliderTest() override = default;

 protected:
  Slider* slider() { return static_cast<Slider*>(widget_->GetContentsView()); }

  int max_x() { return max_x_; }

  int max_y() { return max_y_; }

  virtual void ClickAt(int x, int y);

  // testing::Test:
  void SetUp() override;
  void TearDown() override;

  ui::test::EventGenerator* event_generator() { return event_generator_.get(); }

  const base::flat_set<float>& values() const { return values_; }

  // Returns minimum and maximum possible slider values with respect to test
  // param.
  float GetMinValue() const;
  float GetMaxValue() const;

 private:
  // Populated values for discrete slider.
  base::flat_set<float> values_;
  // The maximum x value within the bounds of the slider.
  int max_x_ = 0;
  // The maximum y value within the bounds of the slider.
  int max_y_ = 0;
  // The widget container for the slider being tested.
  std::unique_ptr<Widget> widget_;
  // An event generator.
  std::unique_ptr<ui::test::EventGenerator> event_generator_;
};

void SliderTest::ClickAt(int x, int y) {
  gfx::Point point =
      slider()->GetBoundsInScreen().origin() + gfx::Vector2d(x, y);
  event_generator_->MoveMouseTo(point);
  event_generator_->ClickLeftButton();
}

void SliderTest::SetUp() {
  views::ViewsTestBase::SetUp();

  auto slider = std::make_unique<Slider>();
  switch (GetParam()) {
    case TestSliderType::kContinuousTest:
      break;
    case TestSliderType::kDiscreteEnd2EndTest:
      values_ = {0, 0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1};
      slider->SetAllowedValues(&values_);
      break;
    case TestSliderType::kDiscreteInnerTest:
      values_ = {0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9};
      slider->SetAllowedValues(&values_);
      break;
    default:
      NOTREACHED();
  }
  gfx::Size size = slider->GetPreferredSize({});
  slider->SetSize(size);
  max_x_ = size.width() - 1;
  max_y_ = size.height() - 1;

  views::Widget::InitParams init_params(
      CreateParams(Widget::InitParams::CLIENT_OWNS_WIDGET,
                   views::Widget::InitParams::TYPE_WINDOW_FRAMELESS));
  init_params.bounds = gfx::Rect(size);

  widget_ = std::make_unique<Widget>();
  widget_->Init(std::move(init_params));
  widget_->SetContentsView(std::move(slider));
  widget_->Show();

  event_generator_ =
      std::make_unique<ui::test::EventGenerator>(GetRootWindow(widget_.get()));
}

void SliderTest::TearDown() {
  widget_.reset();
  views::ViewsTestBase::TearDown();
}

float SliderTest::GetMinValue() const {
  if (GetParam() == TestSliderType::kContinuousTest) {
    return 0.0f;
  }

  return *values().cbegin();
}

float SliderTest::GetMaxValue() const {
  if (GetParam() == TestSliderType::kContinuousTest) {
    return 1.0f;
  }

  return *values().crbegin();
}

TEST_P(SliderTest, UpdateFromClickHorizontal) {
  ClickAt(0, 0);
  EXPECT_EQ(GetMinValue(), slider()->GetValue());

  ClickAt(max_x(), 0);
  EXPECT_EQ(GetMaxValue(), slider()->GetValue());
}

TEST_P(SliderTest, UpdateFromClickRTLHorizontal) {
  base::i18n::ScopedRTLForTesting scoped_rtl(true);

  ClickAt(0, 0);
  EXPECT_EQ(GetMaxValue(), slider()->GetValue());

  ClickAt(max_x(), 0);
  EXPECT_EQ(GetMinValue(), slider()->GetValue());
}

// Verifies the correct SliderListener events are raised for a mouse drag.
TEST_P(SliderTest, SliderListenerEventsForMouseDrag) {
  TestSliderListener slider_listener;
  test::SliderTestApi(slider()).SetListener(&slider_listener);

  const gfx::Point origin = slider()->GetBoundsInScreen().origin();
  event_generator()->MoveMouseTo(origin + gfx::Vector2d(0, max_y() / 2));
  event_generator()->PressLeftButton();
  event_generator()->MoveMouseTo(origin +
                                 gfx::Vector2d(max_x() / 2, max_y() / 2));
  event_generator()->MoveMouseTo(origin + gfx::Vector2d(max_x(), max_y() / 2));
  event_generator()->ReleaseLeftButton();

  EXPECT_GT(slider_listener.value_changed_count(), 0);
  EXPECT_EQ(slider(), slider_listener.last_sender());
  EXPECT_FLOAT_EQ(GetMaxValue(), slider_listener.last_value());
  EXPECT_EQ(SliderChangeReason::kByUser, slider_listener.last_reason());
  test::SliderTestApi(slider()).SetListener(nullptr);
}

TEST_P(SliderTest, NukeAllowedValues) {
  //  No more Allowed Values.
  slider()->SetAllowedValues(nullptr);
  // Verify that slider is now able to take full scale despite the original
  // configuration.
  ClickAt(0, 0);
  EXPECT_EQ(0, slider()->GetValue());

  ClickAt(max_x(), 0);
  EXPECT_EQ(1, slider()->GetValue());

  const int position = max_x() / 18.0f;
  ClickAt(position, 0);

  // These values were copied from the slider source.
  constexpr float kThumbRadius = 4.f;
  constexpr float kThumbWidth = 2 * kThumbRadius;
  // This formula is copied here from Slider::MoveButtonTo() to verify that
  // slider does use full scale and previous Allowed Values no longer affect
  // calculations.
  EXPECT_FLOAT_EQ(
      static_cast<float>(
          position - test::SliderTestApi(slider()).initial_button_offset()) /
          (slider()->width() - kThumbWidth),
      slider()->GetValue());
}

TEST_P(SliderTest, AccessibleRole) {
  ui::AXNodeData data;
  slider()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kSlider);

  slider()->GetViewAccessibility().SetRole(ax::mojom::Role::kMeter);

  data = ui::AXNodeData();
  slider()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(data.role, ax::mojom::Role::kMeter);
}

TEST_P(SliderTest, AccessibleValue) {
  slider()->SetAllowedValues(nullptr);
  // Initial test where slider is at 0 by default.
  ui::AXNodeData data;
  slider()->GetViewAccessibility().GetAccessibleNodeData(&data);
  if (GetParam() == TestSliderType::kContinuousTest) {
    EXPECT_EQ(std::string(""),
              data.GetStringAttribute(ax::mojom::StringAttribute::kValue));
  } else if (GetParam() == TestSliderType::kDiscreteEnd2EndTest) {
    EXPECT_EQ(std::string(""),
              data.GetStringAttribute(ax::mojom::StringAttribute::kValue));
  } else {
    EXPECT_EQ(std::string("10%"),
              data.GetStringAttribute(ax::mojom::StringAttribute::kValue));
  }

  slider()->SetValue(0.1);
  data = ui::AXNodeData();
  slider()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(std::string("10%"),
            data.GetStringAttribute(ax::mojom::StringAttribute::kValue));

  slider()->SetValue(0.5);
  data = ui::AXNodeData();
  slider()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(std::string("50%"),
            data.GetStringAttribute(ax::mojom::StringAttribute::kValue));
}

TEST_P(SliderTest, AccessibleRangeAttributes) {
  // Range attributes reflect the slider's actual range: [0, 1] for continuous
  // sliders, or the bounds of the allowed values for discrete sliders.
  ui::AXNodeData data;
  slider()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(GetMinValue(),
            data.GetFloatAttribute(ax::mojom::FloatAttribute::kMinValueForRange));
  EXPECT_EQ(GetMaxValue(),
            data.GetFloatAttribute(ax::mojom::FloatAttribute::kMaxValueForRange));
  EXPECT_EQ(slider()->GetValue(),
            data.GetFloatAttribute(ax::mojom::FloatAttribute::kValueForRange));

  // After setting the value, kValueForRange should update.
  slider()->SetValue(0.5f);
  data = ui::AXNodeData();
  slider()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(0.5f,
            data.GetFloatAttribute(ax::mojom::FloatAttribute::kValueForRange));
  EXPECT_EQ(GetMinValue(),
            data.GetFloatAttribute(ax::mojom::FloatAttribute::kMinValueForRange));
  EXPECT_EQ(GetMaxValue(),
            data.GetFloatAttribute(ax::mojom::FloatAttribute::kMaxValueForRange));

  // Setting to a value at the boundary. For discrete sliders that exclude 1
  // from the allowed set, the value is snapped to the largest allowed value.
  slider()->SetValue(1.0f);
  data = ui::AXNodeData();
  slider()->GetViewAccessibility().GetAccessibleNodeData(&data);
  EXPECT_EQ(slider()->GetValue(),
            data.GetFloatAttribute(ax::mojom::FloatAttribute::kValueForRange));
}

// Checks the pending value update when the slider is invisible and becomes
// visible again.
TEST_P(SliderTest, SliderPendingValueUpdate) {
  test::AXEventCounter ax_counter(views::AXUpdateNotifier::Get());
  EXPECT_EQ(0, ax_counter.GetCount(ax::mojom::Event::kValueChanged));

  // Initially, the slider should be visible.
  EXPECT_TRUE(slider()->GetVisible());
  slider()->SetValue(0.5);
  EXPECT_EQ(1, ax_counter.GetCount(ax::mojom::Event::kValueChanged));

  // Set the slider to invisible.
  slider()->SetVisible(false);
  EXPECT_FALSE(slider()->GetVisible());

  // Set a pending value update while the slider is invisible.
  slider()->SetValue(0.8);
  EXPECT_EQ(1, ax_counter.GetCount(ax::mojom::Event::kValueChanged));

  // Make the slider visible again.
  slider()->SetVisible(true);

  // Verify that the pending value update triggers the accessibility event.
  EXPECT_EQ(2, ax_counter.GetCount(ax::mojom::Event::kValueChanged));
}

// No touch on desktop Mac. Tracked in http://crbug.com/445520.
#if !BUILDFLAG(IS_MAC) || defined(USE_AURA)

// Test the slider location after a tap gesture.
TEST_P(SliderTest, SliderValueForTapGesture) {
  // Tap below the minimum.
  slider()->SetValue(0.5);
  event_generator()->GestureTapAt(gfx::Point(0, 0));
  EXPECT_FLOAT_EQ(GetMinValue(), slider()->GetValue());

  // Tap above the maximum.
  slider()->SetValue(0.5);
  event_generator()->GestureTapAt(gfx::Point(max_x(), max_y()));
  EXPECT_FLOAT_EQ(GetMaxValue(), slider()->GetValue());

  // Tap somewhere in the middle.
  // 0.76 is closer to 0.8 which is important for discrete slider.
  slider()->SetValue(0.5);
  event_generator()->GestureTapAt(gfx::Point(0.76 * max_x(), 0.76 * max_y()));
  if (GetParam() == TestSliderType::kContinuousTest) {
    EXPECT_NEAR(0.76, slider()->GetValue(), 0.03);
  } else {
    // Discrete slider has 0.1 steps.
    EXPECT_NEAR(0.8, slider()->GetValue(), 0.01);
  }
}

// Test the slider location after a scroll gesture.
TEST_P(SliderTest, SliderValueForScrollGesture) {
  // Scroll below the minimum.
  slider()->SetValue(0.5);
  event_generator()->GestureScrollSequence(
      gfx::Point(0.5 * max_x(), 0.5 * max_y()), gfx::Point(0, 0),
      base::Milliseconds(10), 5 /* steps */);
  EXPECT_EQ(GetMinValue(), slider()->GetValue());

  // Scroll above the maximum.
  slider()->SetValue(0.5);
  event_generator()->GestureScrollSequence(
      gfx::Point(0.5 * max_x(), 0.5 * max_y()), gfx::Point(max_x(), max_y()),
      base::Milliseconds(10), 5 /* steps */);
  EXPECT_EQ(GetMaxValue(), slider()->GetValue());

  // Scroll somewhere in the middle.
  // 0.78 is closer to 0.8 which is important for discrete slider.
  slider()->SetValue(0.25);
  event_generator()->GestureScrollSequence(
      gfx::Point(0.25 * max_x(), 0.25 * max_y()),
      gfx::Point(0.78 * max_x(), 0.78 * max_y()), base::Milliseconds(10),
      5 /* steps */);
  if (GetParam() == TestSliderType::kContinuousTest) {
    // Continuous slider.
    EXPECT_NEAR(0.78, slider()->GetValue(), 0.03);
  } else {
    // Discrete slider has 0.1 steps.
    EXPECT_NEAR(0.8, slider()->GetValue(), 0.01);
  }
}

// Test the slider location by adjusting it using keyboard.
TEST_P(SliderTest, SliderValueForKeyboard) {
  float value = 0.5;
  slider()->SetValue(value);
  slider()->RequestFocus();
  event_generator()->PressKey(ui::VKEY_RIGHT, 0);
  EXPECT_GT(slider()->GetValue(), value);

  slider()->SetValue(value);
  event_generator()->PressKey(ui::VKEY_LEFT, 0);
  EXPECT_LT(slider()->GetValue(), value);

  slider()->SetValue(value);
  event_generator()->PressKey(ui::VKEY_UP, 0);
  EXPECT_GT(slider()->GetValue(), value);

  slider()->SetValue(value);
  event_generator()->PressKey(ui::VKEY_DOWN, 0);
  EXPECT_LT(slider()->GetValue(), value);

  // RTL reverse left/right but not up/down.
  base::i18n::ScopedRTLForTesting scoped_rtl(true);
  EXPECT_TRUE(base::i18n::IsRTL());

  event_generator()->PressKey(ui::VKEY_RIGHT, 0);
  EXPECT_LT(slider()->GetValue(), value);

  slider()->SetValue(value);
  event_generator()->PressKey(ui::VKEY_LEFT, 0);
  EXPECT_GT(slider()->GetValue(), value);

  slider()->SetValue(value);
  event_generator()->PressKey(ui::VKEY_UP, 0);
  EXPECT_GT(slider()->GetValue(), value);

  slider()->SetValue(value);
  event_generator()->PressKey(ui::VKEY_DOWN, 0);
  EXPECT_LT(slider()->GetValue(), value);
}

// Verifies the correct SliderListener events are raised for a tap gesture.
TEST_P(SliderTest, SliderListenerEventsForTapGesture) {
  TestSliderListener slider_listener;
  test::SliderTestApi(slider()).SetListener(&slider_listener);

  event_generator()->GestureTapAt(gfx::Point(max_x(), max_y()));
  EXPECT_EQ(1, slider_listener.value_changed_count());
  EXPECT_EQ(slider(), slider_listener.last_sender());
  EXPECT_FLOAT_EQ(GetMaxValue(), slider_listener.last_value());
  EXPECT_EQ(SliderChangeReason::kByUser, slider_listener.last_reason());
  test::SliderTestApi(slider()).SetListener(nullptr);
}

// Verifies the correct SliderListener events are raised for a scroll gesture.
TEST_P(SliderTest, SliderListenerEventsForScrollGesture) {
  TestSliderListener slider_listener;
  test::SliderTestApi(slider()).SetListener(&slider_listener);

  event_generator()->GestureScrollSequence(
      gfx::Point(0.25 * max_x(), 0.25 * max_y()),
      gfx::Point(0.75 * max_x(), 0.75 * max_y()), base::Milliseconds(0),
      5 /* steps */);

  EXPECT_GT(slider_listener.value_changed_count(), 0);
  EXPECT_EQ(slider(), slider_listener.last_sender());
  EXPECT_FLOAT_EQ(slider()->GetValue(), slider_listener.last_value());
  EXPECT_GT(slider()->GetValue(), GetMinValue());
  EXPECT_EQ(SliderChangeReason::kByUser, slider_listener.last_reason());
  test::SliderTestApi(slider()).SetListener(nullptr);
}

// Verifies the correct SliderListener events are raised for a multi
// finger scroll gesture.
TEST_P(SliderTest, SliderListenerEventsForMultiFingerScrollGesture) {
  TestSliderListener slider_listener;
  test::SliderTestApi(slider()).SetListener(&slider_listener);

  gfx::Point points[] = {gfx::Point(0, 0.1 * max_y()),
                         gfx::Point(0, 0.2 * max_y())};
  event_generator()->GestureMultiFingerScroll(
      points, 0 /* event_separation_time_ms */, 5 /* steps */,
      max_x() / 5 /* move_x */, 0 /* move_y */);

  EXPECT_GT(slider_listener.value_changed_count(), 0);
  EXPECT_EQ(slider(), slider_listener.last_sender());
  EXPECT_FLOAT_EQ(slider()->GetValue(), slider_listener.last_value());
  EXPECT_GT(slider()->GetValue(), GetMinValue());
  EXPECT_EQ(SliderChangeReason::kByUser, slider_listener.last_reason());
  test::SliderTestApi(slider()).SetListener(nullptr);
}

// Verifies the correct SliderListener events are raised for an accessible
// slider.
TEST_P(SliderTest, SliderRaisesA11yEvents) {
  test::AXEventCounter ax_counter(views::AXUpdateNotifier::Get());
  EXPECT_EQ(0, ax_counter.GetCount(ax::mojom::Event::kValueChanged));

  // First, detach/reattach the slider without setting value.
  // Temporarily detach the slider.
  View* root_view = slider()->parent();
  auto owning_slider = root_view->RemoveChildViewT(slider());

  // Re-attachment should cause nothing to get fired.
  root_view->AddChildView(std::move(owning_slider));
  EXPECT_EQ(0, ax_counter.GetCount(ax::mojom::Event::kValueChanged));

  // Now, set value before reattaching.
  owning_slider = root_view->RemoveChildViewT(slider());

  // Value changes won't trigger accessibility events before re-attachment.
  owning_slider->SetValue(22);
  EXPECT_EQ(0, ax_counter.GetCount(ax::mojom::Event::kValueChanged));

  // Re-attachment should trigger the value change.
  root_view->AddChildView(std::move(owning_slider));
  EXPECT_EQ(1, ax_counter.GetCount(ax::mojom::Event::kValueChanged));
}

// Verifies that a slider can have its value set before being added to a
// widget hierarchy.
TEST_P(SliderTest, SetValueBeforeHostedByWidget) {
  auto slider_unique = std::make_unique<views::Slider>();
  views::Slider* slider = slider_unique.get();

  // Set value on the slider before it is visible/parented
  slider->SetValue(0.1f);

  auto widget = std::make_unique<views::Widget>();
  views::Widget::InitParams params =
      CreateParams(views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.ownership = views::Widget::InitParams::CLIENT_OWNS_WIDGET;
  widget->Init(std::move(params));
  widget->SetBounds(gfx::Rect(0, 0, 100, 40));
  widget->Show();

  widget->SetContentsView(std::move(slider_unique));
  ui::test::EventGenerator generator(GetContext(), widget->GetNativeWindow());
  generator.MoveMouseTo(slider->GetBoundsInScreen().CenterPoint());

  generator.ClickLeftButton();
}

#endif  // !BUILDFLAG(IS_MAC) || defined(USE_AURA)

INSTANTIATE_TEST_SUITE_P(All,
                         SliderTest,
                         ::testing::Values(TestSliderType::kContinuousTest,
                                           TestSliderType::kDiscreteEnd2EndTest,
                                           TestSliderType::kDiscreteInnerTest));

using SliderBuilderTest = ViewsTestBase;

// Verifies that the properties set through Builder<Slider> are applied.
TEST_F(SliderBuilderTest, SetsProperties) {
  std::unique_ptr<Slider> slider =
      Builder<Slider>()
          .SetValue(0.5f)
          .SetValueIndicatorRadius(6.f)
          .SetEnableAccessibilityEvents(false)
          .SetRenderingStyle(Slider::RenderingStyle::kMinimalStyle)
          .Build();

  EXPECT_FLOAT_EQ(0.5f, slider->GetValue());
  EXPECT_FLOAT_EQ(6.f, slider->GetValueIndicatorRadius());
  EXPECT_FALSE(slider->GetEnableAccessibilityEvents());
  EXPECT_EQ(Slider::RenderingStyle::kMinimalStyle, slider->style());
}

}  // namespace views
