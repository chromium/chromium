// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/intro/welcome_handler.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/callback_helpers.h"
#include "base/strings/strcat.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/mock_callback.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "chrome/browser/default_browser/default_browser_controller.h"
#include "chrome/browser/default_browser/default_browser_features.h"
#include "chrome/browser/default_browser/test_support/scoped_fake_default_browser_manager.h"
#include "chrome/browser/ui/webui/intro/welcome.mojom.h"
#include "content/public/test/browser_task_environment.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

#if BUILDFLAG(IS_WIN)
#include "base/test/scoped_os_info_override_win.h"
#endif

namespace {

using ::testing::NiceMock;

class WelcomeHandlerTest : public testing::Test {
 public:
  WelcomeHandlerTest() = default;
  ~WelcomeHandlerTest() override = default;

  void CreateHandler() {
    remote_.reset();
    handler_ = std::make_unique<WelcomeHandler>(
        mock_continue_callback_.Get(), remote_.BindNewPipeAndPassReceiver(),
        mock_set_as_default_callback_.Get(), mock_metrics_callback_.Get());
  }

  mojo::Remote<intro::mojom::WelcomePageHandler>& remote() { return remote_; }
  base::MockCallback<base::OnceClosure>& mock_continue_callback() {
    return mock_continue_callback_;
  }
  base::MockCallback<base::OnceCallback<void(bool)>>& mock_metrics_callback() {
    return mock_metrics_callback_;
  }
  base::MockCallback<base::OnceClosure>& mock_set_as_default_callback() {
    return mock_set_as_default_callback_;
  }

 private:
  content::BrowserTaskEnvironment task_environment_;
  default_browser::ScopedFakeDefaultBrowserManager default_browser_manager_;
  NiceMock<base::MockCallback<base::OnceClosure>> mock_continue_callback_;
  NiceMock<base::MockCallback<base::OnceCallback<void(bool)>>>
      mock_metrics_callback_;
  NiceMock<base::MockCallback<base::OnceClosure>>
      mock_set_as_default_callback_;
  mojo::Remote<intro::mojom::WelcomePageHandler> remote_;
  std::unique_ptr<WelcomeHandler> handler_;
};

TEST_F(WelcomeHandlerTest, ContinueWithDefaultBrowserTrue) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(
      default_browser::kDefaultBrowserSetterSelection);
  base::HistogramTester histogram_tester;
  CreateHandler();

  base::test::TestFuture<void> future;
  EXPECT_CALL(mock_set_as_default_callback(), Run())
      .WillOnce(base::test::InvokeFuture(future));

  remote()->Continue(/*is_uma_opt_in=*/std::nullopt,
                     /*is_default_browser=*/true);
  remote().FlushForTesting();
  EXPECT_TRUE(future.Wait());

  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.FirstRunWelcome.ShellIntegration.Interaction",
      default_browser::DefaultBrowserInteractionType::kAccepted, 1);
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.FirstRunWelcome.ShellIntegration.OutcomeV2", true, 1);
}

TEST_F(WelcomeHandlerTest, ContinueWithDefaultBrowserTrueUsesConfiguredSetter) {
#if BUILDFLAG(IS_WIN)
  base::test::ScopedOSInfoOverride win11_os(
      base::test::ScopedOSInfoOverride::Type::kWin11Pro);
  constexpr char kExpectedSetterName[] = "AnnotatedShellIntegration";
#else
  constexpr char kExpectedSetterName[] = "ShellIntegration";
#endif
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndEnableFeatureWithParameters(
      default_browser::kDefaultBrowserSetterSelection,
      {{"setter_option", "annotated_shell_integration"}});
  base::HistogramTester histogram_tester;
  CreateHandler();

  base::test::TestFuture<void> future;
  EXPECT_CALL(mock_set_as_default_callback(), Run())
      .WillOnce(base::test::InvokeFuture(future));

  remote()->Continue(/*is_uma_opt_in=*/std::nullopt,
                     /*is_default_browser=*/true);
  remote().FlushForTesting();
  EXPECT_TRUE(future.Wait());

  histogram_tester.ExpectUniqueSample(
      base::StrCat({"DefaultBrowser.FirstRunWelcome.", kExpectedSetterName,
                    ".Interaction"}),
      default_browser::DefaultBrowserInteractionType::kAccepted, 1);
  histogram_tester.ExpectUniqueSample(
      base::StrCat({"DefaultBrowser.FirstRunWelcome.", kExpectedSetterName,
                    ".OutcomeV2"}),
      true, 1);
}

TEST_F(WelcomeHandlerTest, ContinueWithDefaultBrowserFalse) {
  CreateHandler();

  EXPECT_CALL(mock_set_as_default_callback(), Run()).Times(0);

  remote()->Continue(/*is_uma_opt_in=*/std::nullopt,
                     /*is_default_browser=*/false);
  remote().FlushForTesting();
}

TEST_F(WelcomeHandlerTest, ContinueWithDefaultBrowserNullopt) {
  CreateHandler();

  EXPECT_CALL(mock_set_as_default_callback(), Run()).Times(0);

  remote()->Continue(/*is_uma_opt_in=*/std::nullopt,
                     /*is_default_browser=*/std::nullopt);
  remote().FlushForTesting();
}

TEST_F(WelcomeHandlerTest, ContinueWithUmaOptInTrue) {
  CreateHandler();

  EXPECT_CALL(mock_metrics_callback(), Run(true));

  remote()->Continue(/*is_uma_opt_in=*/true,
                     /*is_default_browser=*/std::nullopt);
  remote().FlushForTesting();
}

TEST_F(WelcomeHandlerTest, ContinueWithUmaOptInFalse) {
  CreateHandler();

  EXPECT_CALL(mock_metrics_callback(), Run(false));

  remote()->Continue(/*is_uma_opt_in=*/false,
                     /*is_default_browser=*/std::nullopt);
  remote().FlushForTesting();
}

TEST_F(WelcomeHandlerTest, ContinueWithUmaOptInNullopt) {
  CreateHandler();

  EXPECT_CALL(mock_metrics_callback(), Run).Times(0);

  remote()->Continue(/*is_uma_opt_in=*/std::nullopt,
                     /*is_default_browser=*/std::nullopt);
  remote().FlushForTesting();
}

TEST_F(WelcomeHandlerTest, ContinueCalledMultipleTimes) {
  CreateHandler();

  EXPECT_CALL(mock_continue_callback(), Run()).Times(1);

  remote()->Continue(/*is_uma_opt_in=*/std::nullopt,
                     /*is_default_browser=*/std::nullopt);
  remote()->Continue(/*is_uma_opt_in=*/std::nullopt,
                     /*is_default_browser=*/std::nullopt);
  remote().FlushForTesting();
}

}  // namespace
