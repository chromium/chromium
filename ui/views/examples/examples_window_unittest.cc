// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/examples_window.h"

#include <memory>
#include <set>
#include <string>
#include <utility>

#include "base/base_paths.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/path_service.h"
#include "base/test/bind.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/resource/resource_scale_factor.h"
#include "ui/color/color_provider_manager.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"
#include "ui/gfx/scoped_animation_duration_scale_mode.h"
#include "ui/views/controls/tabbed_pane/tabbed_pane.h"
#include "ui/views/examples/create_examples.h"
#include "ui/views/examples/example_base.h"
#include "ui/views/examples/example_descriptor.h"
#include "ui/views/examples/examples_color_mixer.h"
#include "ui/views/examples/examples_window_internal.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/examples/label_example.h"
#include "ui/views/test/views_test_base.h"
#include "ui/views/view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "ui/views/widget/widget_delegate.h"

namespace views::examples::internal {

TEST(ExamplesWindowTest, InitialWindowSizeLandscape) {
  // Height is 60% of the work area height, width keeps a 4:3 ratio.
  EXPECT_EQ(gfx::Size(825, 619),
            GetInitialWindowSize(gfx::Rect(0, 0, 1920, 1032)));
  EXPECT_EQ(gfx::Size(1280, 960),
            GetInitialWindowSize(gfx::Rect(0, 0, 2560, 1600)));
}

TEST(ExamplesWindowTest, InitialWindowSizeUltraWide) {
  EXPECT_EQ(gfx::Size(1120, 840),
            GetInitialWindowSize(gfx::Rect(0, 0, 3440, 1400)));
}

TEST(ExamplesWindowTest, InitialWindowSizePortrait) {
  // Width is 60% of the work area width, height keeps a 4:3 ratio.
  EXPECT_EQ(gfx::Size(1296, 972),
            GetInitialWindowSize(gfx::Rect(0, 0, 2160, 3840)));
}

TEST(ExamplesWindowTest, InitialWindowSizeSquareIsTreatedAsPortrait) {
  EXPECT_EQ(gfx::Size(900, 675),
            GetInitialWindowSize(gfx::Rect(0, 0, 1500, 1500)));
}

TEST(ExamplesWindowTest, InitialWindowSizeIsNeverSmallerThanMinimum) {
  // Landscape: 60% of 700 = 420 high, 560 wide.
  EXPECT_EQ(kMinimumInitialSize,
            GetInitialWindowSize(gfx::Rect(0, 0, 1024, 700)));
  // Portrait: 60% of 1080 = 648 wide, 486 high.
  EXPECT_EQ(kMinimumInitialSize,
            GetInitialWindowSize(gfx::Rect(0, 0, 1080, 1872)));
}

TEST(ExamplesWindowTest, InitialWindowSizeIgnoresWorkAreaOrigin) {
  EXPECT_EQ(GetInitialWindowSize(gfx::Rect(0, 0, 1920, 1032)),
            GetInitialWindowSize(gfx::Rect(1920, 48, 1920, 1032)));
}

}  // namespace views::examples::internal

namespace views::examples {

// Fixture for tests that create examples. Examples need the views examples
// resources (e.g. for their titles) and color mixers.
class ExamplesTestBase : public ViewsTestBase {
 public:
  void SetUp() override {
    ViewsTestBase::SetUp();
    // The ResourceBundle and the ColorProviderManager are process-wide and are
    // not reset between tests, so only register the examples resources and
    // color mixers once per process.
    static bool initialized = false;
    if (!initialized) {
      // ViewsTestSuite already initializes the ResourceBundle with
      // ui_test.pak; only add the views examples resources.
      base::FilePath assets_path;
      ASSERT_TRUE(base::PathService::Get(base::DIR_ASSETS, &assets_path));
      ui::ResourceBundle::GetSharedInstance().AddDataPackFromPath(
          assets_path.AppendASCII("views_examples_resources.pak"),
          ui::k100Percent);
      ui::ColorProviderManager::Get().AppendColorProviderInitializer(
          base::BindRepeating(&AddExamplesColorMixers));
      initialized = true;
    }
  }
};

using ExampleDescriptorsTest = ExamplesTestBase;

// A minimal example for tests.
class TestExample : public ExampleBase {
 public:
  TestExample() : ExampleBase("Test Example") {}

  // ExampleBase:
  void CreateExampleView(View* container) override {}
};

// The name of each descriptor must match the title of the example it creates,
// and must be unique.
TEST_F(ExampleDescriptorsTest, NamesMatchExampleTitles) {
  std::set<std::string> names;
  for (const ExampleDescriptor& descriptor : CreateExampleDescriptors()) {
    const std::string name = descriptor.title.Get();
    EXPECT_FALSE(name.empty());
    EXPECT_TRUE(names.insert(name).second)
        << "Duplicate example name: " << name;
    // Destroy each example before creating the next one; some examples (e.g.
    // NotificationExample) don't support multiple instances.
    std::unique_ptr<ExampleBase> example = descriptor.create_fn.Run();
    ASSERT_TRUE(example) << name;
    EXPECT_EQ(example->example_title(), name);
  }
}

// MakeExampleDescriptor() accepts the message ID of the title.
TEST_F(ExampleDescriptorsTest, MakeExampleDescriptorUsesMessageId) {
  const ExampleDescriptor descriptor =
      MakeExampleDescriptor<LabelExample>(IDS_LABEL_SELECT_LABEL);
  EXPECT_EQ(l10n_util::GetStringUTF8(IDS_LABEL_SELECT_LABEL),
            descriptor.title.Get());
  std::unique_ptr<ExampleBase> example = descriptor.create_fn.Run();
  ASSERT_TRUE(example);
  EXPECT_EQ(example->example_title(), descriptor.title.Get());
}

// MakeExampleDescriptor() accepts the title itself.
TEST_F(ExampleDescriptorsTest, MakeExampleDescriptorUsesString) {
  const ExampleDescriptor descriptor =
      MakeExampleDescriptor<TestExample>("Test Example");
  EXPECT_EQ("Test Example", descriptor.title.Get());
  std::unique_ptr<ExampleBase> example = descriptor.create_fn.Run();
  ASSERT_TRUE(example);
  EXPECT_EQ(example->example_title(), descriptor.title.Get());
}

// MakeExampleDescriptor() uses the given factory instead of the default one.
TEST_F(ExampleDescriptorsTest, MakeExampleDescriptorUsesCustomFactory) {
  int calls = 0;
  const ExampleDescriptor descriptor = MakeExampleDescriptor<TestExample>(
      "Test Example",
      base::BindLambdaForTesting([&]() -> std::unique_ptr<ExampleBase> {
        ++calls;
        return std::make_unique<TestExample>();
      }));
  EXPECT_TRUE(descriptor.create_fn.Run());
  EXPECT_EQ(1, calls);
}

// Examples must be able to be created again after being destroyed (e.g. to
// reset them).
TEST_F(ExampleDescriptorsTest, ExamplesCanBeCreatedAgain) {
  for (const ExampleDescriptor& descriptor : CreateExampleDescriptors()) {
    SCOPED_TRACE(descriptor.title.Get());
    std::unique_ptr<ExampleBase> example = descriptor.create_fn.Run();
    ASSERT_TRUE(example);
    // Never keep two instances of the same example alive at once.
    example.reset();
    example = descriptor.create_fn.Run();
    ASSERT_TRUE(example);
  }
}

class ExamplesWindowLazyLoadTest : public ExamplesTestBase {
 public:
  void SetUp() override {
    ExamplesTestBase::SetUp();
    // The test environment uses zero-duration animations, but some examples
    // (e.g. AnimationExample) start repeating animations, which aren't
    // supported with a zero duration.
    normal_duration_mode_ =
        std::make_unique<gfx::ScopedAnimationDurationScaleMode>(
            gfx::ScopedAnimationDurationScaleMode::NORMAL_DURATION);
  }

  void TearDown() override {
    // The examples window is a singleton; close it so that later tests don't
    // just reactivate it.
    if (Widget* widget = GetExamplesWidget()) {
      widget->CloseNow();
    }
    normal_duration_mode_.reset();
    ExamplesTestBase::TearDown();
  }

 protected:
  void ShowWindow(ExampleVector examples) {
    ShowExamplesWindow(base::DoNothing(), std::move(examples), GetContext(),
                       /*under_test=*/true);
    ASSERT_TRUE(GetExamplesWidget());
  }

  TabbedPane* GetTabbedPane() {
    // Widget::GetContentsView() returns the NonClientView for a window with a
    // frame, so use the delegate's contents view.
    View* contents_view =
        GetExamplesWidget()->widget_delegate()->GetContentsView();
    for (View* child : contents_view->children()) {
      if (auto* tabbed_pane = AsViewClass<TabbedPane>(child)) {
        return tabbed_pane;
      }
    }
    return nullptr;
  }

  // Returns whether the example in tab `index` has been created. The tab
  // contents only have a child while the example is realized.
  bool IsRealized(size_t index) {
    return !GetTabbedPane()->GetTabContents(index)->children().empty();
  }

 private:
  std::unique_ptr<gfx::ScopedAnimationDurationScaleMode> normal_duration_mode_;
};

// Only the initially selected example is created when the window is shown;
// the other examples are created when their tab is selected.
TEST_F(ExamplesWindowLazyLoadTest, ExamplesAreCreatedWhenSelected) {
  ASSERT_NO_FATAL_FAILURE(ShowWindow(CreateExampleDescriptors()));
  TabbedPane* tabbed_pane = GetTabbedPane();
  ASSERT_TRUE(tabbed_pane);
  const size_t tab_count = tabbed_pane->GetTabCount();
  ASSERT_GT(tab_count, 2u);
  ASSERT_EQ(0u, tabbed_pane->GetSelectedTabIndex());

  auto expect_realized = [&](size_t realized_count) {
    for (size_t i = 0; i < tab_count; ++i) {
      EXPECT_EQ(i < realized_count, IsRealized(i)) << "Tab " << i;
    }
  };
  expect_realized(1);

  // Selecting a couple of other tabs is enough to verify laziness; creating
  // every example is covered by ExamplesCanBeCreatedAgain.
  tabbed_pane->SelectTabAt(1, /*animate=*/false);
  expect_realized(2);
  tabbed_pane->SelectTabAt(2, /*animate=*/false);
  expect_realized(3);
  // The tab contents hold exactly one container with the example.
  EXPECT_EQ(1u, tabbed_pane->GetTabContents(2)->children().size());
}

TEST_F(ExamplesWindowLazyLoadTest, EmptyExampleList) {
  ASSERT_NO_FATAL_FAILURE(ShowWindow(ExampleVector()));
  TabbedPane* tabbed_pane = GetTabbedPane();
  ASSERT_TRUE(tabbed_pane);
  EXPECT_EQ(0u, tabbed_pane->GetTabCount());
}

}  // namespace views::examples
