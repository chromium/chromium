// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <utility>

#include "build/build_config.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/views/examples/ax_example.h"
#include "ui/views/examples/example_descriptor.h"
#include "ui/views/examples/examples_exit_code.h"
#include "ui/views/examples/examples_main_proc.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/examples/render_text_showcase_example.h"

namespace views::examples {

namespace {

void RunRenderTextShowcasePane(RenderTextShowcaseExample::Pane pane) {
  ExampleDescriptorVector examples;
  examples.push_back(RenderTextShowcaseExample::MakeDescriptor(pane));
  const ExamplesExitCode exit_code =
      ExamplesMainProc(/*under_test=*/true, std::move(examples));
  EXPECT_THAT(exit_code, testing::AnyOf(ExamplesExitCode::kSucceeded,
                                        ExamplesExitCode::kNone));
}

}  // namespace

TEST(ExamplesTest, TestViewsExamplesLaunches) {
  const ExamplesExitCode exit_code = ExamplesMainProc(/*under_test=*/true);
  // Check the status of the Skia Gold comparison.
  EXPECT_THAT(exit_code, testing::AnyOf(ExamplesExitCode::kSucceeded,
                                        ExamplesExitCode::kNone));
}

TEST(ExamplesTest, TestViewsExamplesLaunchesWithArgs) {
  ExampleDescriptorVector examples;
  examples.push_back(
      MakeExampleDescriptor<AxExample>(IDS_ACCESSIBILITY_SELECT_LABEL));
  const ExamplesExitCode exit_code =
      ExamplesMainProc(/*under_test=*/true, std::move(examples));
  // Check the status of the Skia Gold comparison.
  EXPECT_THAT(exit_code, testing::AnyOf(ExamplesExitCode::kSucceeded,
                                        ExamplesExitCode::kNone));
}

TEST(ExamplesTest, RenderTextFontsAndStyles) {
  RunRenderTextShowcasePane(RenderTextShowcaseExample::Pane::kFontsAndStyles);
}

TEST(ExamplesTest, RenderTextColorsStrokeShadowsFade) {
  RunRenderTextShowcasePane(
      RenderTextShowcaseExample::Pane::kColorsStrokeShadowsFade);
}

TEST(ExamplesTest, RenderTextBidiAndDirectionality) {
  RunRenderTextShowcasePane(
      RenderTextShowcaseExample::Pane::kBidiAndDirectionality);
}

TEST(ExamplesTest, RenderTextSelectionObscuredOffset) {
  RunRenderTextShowcasePane(
      RenderTextShowcaseExample::Pane::kSelectionObscuredOffset);
}

TEST(ExamplesTest, RenderTextElidingAndTruncation) {
  RunRenderTextShowcasePane(
      RenderTextShowcaseExample::Pane::kElidingAndTruncation);
}

TEST(ExamplesTest, RenderTextMultilineAndWrapping) {
  RunRenderTextShowcasePane(
      RenderTextShowcaseExample::Pane::kMultilineAndWrapping);
}

TEST(ExamplesTest, RenderTextComplexScriptsAndEmoji) {
  RunRenderTextShowcasePane(
      RenderTextShowcaseExample::Pane::kComplexScriptsAndEmoji);
}

}  // namespace views::examples
