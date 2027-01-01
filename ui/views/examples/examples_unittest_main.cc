// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <memory>

#include "base/base_paths.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/path_service.h"
#include "base/test/launcher/unit_test_launcher.h"
#include "base/test/test_suite.h"
#include "mojo/core/embedder/embedder.h"
#include "ui/base/resource/resource_bundle.h"
#include "ui/base/resource/resource_scale_factor.h"
#include "ui/color/color_provider_manager.h"
#include "ui/gfx/font_util.h"
#include "ui/views/examples/examples_color_mixer.h"
#include "ui/views/views_test_suite.h"

namespace {

class ExamplesTestSuite : public views::ViewsTestSuite {
 public:
  using views::ViewsTestSuite::ViewsTestSuite;

 protected:
  void Initialize() override {
    views::ViewsTestSuite::Initialize();
    gfx::InitializeFonts();

    // ViewsTestSuite initializes the ResourceBundle with ui_test.pak; add the
    // views examples resources and color mixers once per test process so tests
    // run in the same process do not load them multiple times.
    base::FilePath assets_path;
    CHECK(base::PathService::Get(base::DIR_ASSETS, &assets_path));
    ui::ResourceBundle::GetSharedInstance().AddDataPackFromPath(
        assets_path.AppendASCII("views_examples_resources.pak"),
        ui::k100Percent);
    ui::ColorProviderManager::Get().AppendColorProviderInitializer(
        base::BindRepeating(&views::examples::AddExamplesColorMixers));
  }
};

}  // namespace

int main(int argc, char** argv) {
  base::CommandLine::SetDuplicateSwitchHandler(
      std::make_unique<base::MergeTestFilterSwitchHandler>());
  mojo::core::Init();
  ExamplesTestSuite test_suite(argc, argv);
  // Run each test serially in its own process: pixel tests open top-level
  // windows and initialize Viz/DirectComposition/DirectWrite, which produce
  // subpixel glyph diffs on Windows 11 when run batched or in parallel.
  return base::LaunchUnitTestsWithOptions(
      argc, argv, /*parallel_jobs=*/1, /*default_batch_limit=*/1,
      /*use_job_objects=*/true, base::DoNothing(),
      base::BindOnce(&base::TestSuite::Run, base::Unretained(&test_suite)));
}
