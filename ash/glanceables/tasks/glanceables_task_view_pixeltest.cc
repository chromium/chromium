// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "ash/api/tasks/tasks_types.h"
#include "ash/glanceables/common/glanceables_util.h"
#include "ash/glanceables/common/glanceables_view_id.h"
#include "ash/glanceables/tasks/glanceables_task_view.h"
#include "ash/test/pixel/ash_pixel_differ.h"
#include "ash/test/pixel/ash_pixel_test_base.h"
#include "ash/test/pixel/ash_pixel_test_variant_builder.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/test/gtest_tags.h"
#include "base/time/time.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/views/controls/button/image_button.h"
#include "ui/views/controls/label.h"
#include "ui/views/controls/textfield/textfield.h"
#include "ui/views/controls/textfield/textfield_test_api.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/layout/box_layout_view.h"
#include "ui/views/view_utils.h"
#include "ui/views/widget/widget.h"
#include "url/gurl.h"

namespace ash {

struct GlanceablesTaskViewPixelTestParams {
  bool has_due_date = false;
  bool has_subtasks = false;
  bool has_notes = false;
  bool completed = false;
  bool is_in_edit_state = false;
};

// Pixel tests for `GlanceablesTaskView` that covers all possible permutations
// of UI states.
class GlanceablesTaskViewPixelTest
    : public AshPixelTestWithParamsBase<GlanceablesTaskViewPixelTestParams> {
 public:
  void SetUp() override {
    AshPixelTestWithParamsBase::SetUp();

    glanceables_util::SetIsNetworkConnectedForTest(true);

    base::Time due_date;
    ASSERT_TRUE(base::Time::FromString("2022-12-21T00:00:00.000Z", &due_date));

    const GlanceablesTaskViewPixelTestParams& params = GetExtraParam();
    task_ = std::make_unique<api::Task>(
        "task-id", "Task title",
        params.has_due_date ? std::make_optional(due_date) : std::nullopt,
        /*completed=*/false, params.has_subtasks,
        /*has_email_link=*/false,
        /*has_notes=*/params.has_notes, /*updated=*/base::Time(),
        /*web_view_link=*/GURL(), api::Task::OriginSurfaceType::kRegular);

    widget_ = CreateFramelessTestWidget();
    widget_->SetFullscreen(true);

    auto* const container =
        widget_->SetContentsView(std::make_unique<views::BoxLayoutView>());
    container->SetCrossAxisAlignment(
        views::BoxLayout::CrossAxisAlignment::kStart);
    view_ = container->AddChildView(std::make_unique<GlanceablesTaskView>(
        task_.get(), /*mark_as_completed_callback=*/base::DoNothing(),
        /*save_callback=*/base::DoNothing(),
        /*edit_in_browser_callback=*/base::DoNothing(),
        /*show_error_message_callback=*/base::DoNothing()));

    widget_->LayoutRootViewIfNecessary();
  }

  views::Widget* widget() const { return widget_.get(); }
  GlanceablesTaskView* view() const { return view_; }

 private:
  std::unique_ptr<api::Task> task_;
  std::unique_ptr<views::Widget> widget_;
  raw_ptr<GlanceablesTaskView> view_;
};

INSTANTIATE_ASH_PIXEL_TEST_SUITE_WITH_PARAMS_P(
    GlanceablesTaskViewPixelTest,
    pixel_test::CombineVariants(
        pixel_test::VariantBuilder().WithSystemBlur().WithRtl().Build(),
        pixel_test::ParamBuilder<GlanceablesTaskViewPixelTestParams>()
            .WithBool(&GlanceablesTaskViewPixelTestParams::has_due_date)
            .WithBool(&GlanceablesTaskViewPixelTestParams::has_subtasks)
            .WithBool(&GlanceablesTaskViewPixelTestParams::has_notes)
            .WithBool(&GlanceablesTaskViewPixelTestParams::completed)
            .WithBool(&GlanceablesTaskViewPixelTestParams::is_in_edit_state)
            .Build()),
    [](const GlanceablesTaskViewPixelTestParams& params) {
      return base::StrCat({
          params.has_due_date ? "DueDate" : "NoDueDate",
          params.has_subtasks ? "_Subtasks" : "_NoSubtasks",
          params.has_notes ? "_Notes" : "_NoNotes",
          params.completed ? "_Completed" : "_Incomplete",
          params.is_in_edit_state ? "_Edit" : "_View",
      });
    });

TEST_P(GlanceablesTaskViewPixelTest, GlanceablesTaskView) {
  base::AddFeatureIdTagToTestResult(
      "screenplay-c5b9a047-dd51-4ccd-8f47-50c0fdfae7d1");  // due date +
                                                           // description
  base::AddFeatureIdTagToTestResult(
      "screenplay-c67b5acd-d0e8-41e8-a921-8060756cd807");  // subtasks

  ASSERT_TRUE(widget());

  const GlanceablesTaskViewPixelTestParams& params = GetExtraParam();
  ASSERT_FALSE(view()->GetCompletedForTest());
  if (params.completed) {
    const auto* const checkbox = view()->GetCheckButtonForTest();
    ASSERT_TRUE(checkbox);
    LeftClickOn(checkbox);
    ASSERT_TRUE(view()->GetCompletedForTest());
  }

  if (params.is_in_edit_state) {
    const auto* const title_label =
        views::AsViewClass<views::Label>(view()->GetViewByID(
            std::to_underlying(GlanceablesViewId::kTaskItemTitleLabel)));
    ASSERT_TRUE(title_label);
    LeftClickOn(title_label);

    auto* const title_text_field =
        views::AsViewClass<views::Textfield>(view()->GetViewByID(
            std::to_underlying(GlanceablesViewId::kTaskItemTitleTextField)));
    ASSERT_TRUE(title_text_field);
    views::TextfieldTestApi(title_text_field).SetCursorLayerOpacity(0.f);
  }

  widget()->LayoutRootViewIfNecessary();

  EXPECT_TRUE(GetPixelDiffer()->CompareUiComponentsOnPrimaryScreen(
      "glanceables_task_view", /*revision_number=*/0, widget()));
}

}  // namespace ash
