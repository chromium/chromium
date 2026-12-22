// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/feature_showcase/default_browser_handler.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/check_deref.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/raw_ref.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "build/build_config.h"
#include "chrome/browser/default_browser/default_browser_controller.h"
#include "chrome/browser/default_browser/default_browser_features.h"
#include "chrome/browser/default_browser/default_browser_manager.h"
#include "chrome/browser/default_browser/default_browser_setter.h"
#include "chrome/browser/default_browser/test_support/fake_default_browser_monitor.h"
#include "chrome/browser/default_browser/test_support/fake_shell_delegate.h"
#include "chrome/browser/ui/views/profiles/feature_showcase/feature_showcase_metrics.h"
#include "chrome/browser/ui/webui/intro/intro_ui.h"
#include "chrome/test/base/testing_browser_process.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include "base/test/scoped_os_info_override_win.h"
#include "base/test/test_future.h"
#endif

namespace {

class RecordingDefaultBrowserSetter
    : public default_browser::DefaultBrowserSetter {
 public:
  // `recorded_params` must be non-null and outlive this setter.
  explicit RecordingDefaultBrowserSetter(
      default_browser::DefaultBrowserSetterType type,
      std::optional<ExecuteParams>* recorded_params)
      : type_(type), recorded_params_(CHECK_DEREF(recorded_params)) {}

  ~RecordingDefaultBrowserSetter() override = default;

  default_browser::DefaultBrowserSetterType GetType() const override {
    return type_;
  }

  void Execute(
      default_browser::DefaultBrowserSetterCompletionCallback on_complete,
      const ExecuteParams& params) override {
    *recorded_params_ = params;
    std::move(on_complete)
        .Run(default_browser::DefaultBrowserState::IS_DEFAULT);
  }

 private:
  const default_browser::DefaultBrowserSetterType type_;
  const raw_ref<std::optional<ExecuteParams>> recorded_params_;
};

class FeatureShowcaseDefaultBrowserHandlerTest : public testing::Test {
 public:
  FeatureShowcaseDefaultBrowserHandlerTest()
      : default_browser_manager_(
            TestingBrowserProcess::GetGlobal(),
            std::make_unique<default_browser::FakeShellDelegate>(),
            base::BindRepeating([]() -> Profile* { return nullptr; }),
            std::make_unique<default_browser::FakeDefaultBrowserMonitor>(),
            // `default_browser_manager_` is destroyed before the recorded
            // fields below.
            base::BindLambdaForTesting(
                [this](default_browser::DefaultBrowserSetterType type)
                    -> std::unique_ptr<default_browser::DefaultBrowserSetter> {
                  last_setter_type_ = type;
                  return std::make_unique<RecordingDefaultBrowserSetter>(
                      type, &last_execute_params_);
                })) {}

  void TearDown() override { handler_.reset(); }

  void CreateHandler() {
    handler_remote_.reset();
    handler_ = std::make_unique<DefaultBrowserHandler>(
        handler_remote_.BindNewPipeAndPassReceiver());
  }

  void CreateHandlerForTesting(
      base::OnceClosure on_set_as_default
#if BUILDFLAG(IS_WIN)
      ,
      DefaultBrowserHandler::PinToTaskbarCallbackForTesting on_pin =
          base::NullCallback()
#endif
  ) {
    handler_remote_.reset();
    handler_ = std::make_unique<DefaultBrowserHandler>(
        handler_remote_.BindNewPipeAndPassReceiver(),
        std::move(on_set_as_default)
#if BUILDFLAG(IS_WIN)
            ,
        std::move(on_pin)
#endif
    );
  }

 protected:
  content::BrowserTaskEnvironment task_environment_;
  std::optional<default_browser::DefaultBrowserSetterType> last_setter_type_;
  std::optional<default_browser::DefaultBrowserSetter::ExecuteParams>
      last_execute_params_;
  default_browser::DefaultBrowserManager default_browser_manager_;
  mojo::Remote<feature_showcase::mojom::DefaultBrowserPageHandler>
      handler_remote_;
  std::unique_ptr<DefaultBrowserHandler> handler_;
};

TEST_F(FeatureShowcaseDefaultBrowserHandlerTest,
       SetAsDefaultBrowserLogsMetrics) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      default_browser::kDefaultBrowserSetterSelection);
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  CreateHandlerForTesting(run_loop.QuitClosure());

  handler_remote_->SetAsDefaultBrowser();
  handler_remote_.FlushForTesting();
  run_loop.Run();

  EXPECT_EQ(last_setter_type_,
            default_browser::DefaultBrowserSetterType::kShellIntegration);
  ASSERT_TRUE(last_execute_params_.has_value());
  EXPECT_FALSE(last_execute_params_->can_pin_to_taskbar);
  histogram_tester.ExpectBucketCount("ProfilePicker.FirstRun.DefaultBrowser",
                                     DefaultBrowserChoice::kClickSetAsDefault,
                                     1);
  histogram_tester.ExpectBucketCount(
      "ProfilePicker.FirstRun.DefaultBrowser",
      DefaultBrowserChoice::kSuccessfullySetAsDefault, 1);
  histogram_tester.ExpectUniqueSample(
      "ProfilePicker.FREFlow.FeatureShowcase.StepUserAction.DefaultBrowser",
      FeatureShowcaseStepUserAction::kAccepted, 1);
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.FirstRunFeatureShowcase.ShellIntegration.Interaction",
      default_browser::DefaultBrowserInteractionType::kAccepted, 1);
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.FirstRunFeatureShowcase.ShellIntegration.OutcomeV2", true,
      1);
#if BUILDFLAG(IS_WIN)
  histogram_tester.ExpectTotalCount("Windows.TaskbarPinResult", 0);
  histogram_tester.ExpectTotalCount("Windows.TaskbarPinFromFRESucceeded", 0);
#endif
}

TEST_F(FeatureShowcaseDefaultBrowserHandlerTest,
       SkipSetAsDefaultBrowserLogsMetrics) {
  base::HistogramTester histogram_tester;
  CreateHandler();

  handler_remote_->SkipSetAsDefaultBrowser();
  handler_remote_.FlushForTesting();

  EXPECT_FALSE(last_setter_type_.has_value());
  histogram_tester.ExpectBucketCount("ProfilePicker.FirstRun.DefaultBrowser",
                                     DefaultBrowserChoice::kSkip, 1);
  histogram_tester.ExpectUniqueSample(
      "ProfilePicker.FREFlow.FeatureShowcase.StepUserAction.DefaultBrowser",
      FeatureShowcaseStepUserAction::kDeclined, 1);
}

TEST_F(FeatureShowcaseDefaultBrowserHandlerTest,
       SetAsDefaultBrowserUsesConfiguredSetter) {
#if BUILDFLAG(IS_WIN)
  base::test::ScopedOSInfoOverride win11_os(
      base::test::ScopedOSInfoOverride::Type::kWin11Pro);
  constexpr default_browser::DefaultBrowserSetterType kExpectedSetterType =
      default_browser::DefaultBrowserSetterType::kAnnotatedShellIntegration;
  constexpr char kExpectedSetterName[] = "AnnotatedShellIntegration";
#else
  constexpr default_browser::DefaultBrowserSetterType kExpectedSetterType =
      default_browser::DefaultBrowserSetterType::kShellIntegration;
  constexpr char kExpectedSetterName[] = "ShellIntegration";
#endif
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      default_browser::kDefaultBrowserSetterSelection,
      {{"setter_option", "annotated_shell_integration"}});
  base::HistogramTester histogram_tester;
  base::RunLoop run_loop;
  CreateHandlerForTesting(run_loop.QuitClosure());

  handler_remote_->SetAsDefaultBrowser();
  handler_remote_.FlushForTesting();
  run_loop.Run();

  EXPECT_EQ(last_setter_type_, kExpectedSetterType);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"DefaultBrowser.FirstRunFeatureShowcase.",
                    kExpectedSetterName, ".Interaction"}),
      default_browser::DefaultBrowserInteractionType::kAccepted, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"DefaultBrowser.FirstRunFeatureShowcase.",
                    kExpectedSetterName, ".OutcomeV2"}),
      true, 1);
}

#if BUILDFLAG(IS_WIN)
TEST_F(FeatureShowcaseDefaultBrowserHandlerTest,
       SetAsDefaultBrowserWithCanPin) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<bool> pin_result;
  CreateHandlerForTesting(base::NullCallback(), pin_result.GetCallback());

  handler_->SetCanPin(true);
  handler_remote_->SetAsDefaultBrowser();
  handler_remote_.FlushForTesting();
  const bool result = pin_result.Get();

  ASSERT_TRUE(last_execute_params_.has_value());
  EXPECT_TRUE(last_execute_params_->can_pin_to_taskbar);
  histogram_tester.ExpectTotalCount("Windows.TaskbarPinResult", 1);
  histogram_tester.ExpectUniqueSample("Windows.TaskbarPinFromFRESucceeded",
                                      result, 1);
}
#endif

}  // namespace
