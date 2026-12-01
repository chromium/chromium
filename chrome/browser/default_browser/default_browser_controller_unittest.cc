// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/default_browser/default_browser_controller.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/test/bind.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/test_future.h"
#include "chrome/browser/default_browser/default_browser_manager.h"
#include "chrome/browser/default_browser/default_browser_setter.h"
#include "chrome/browser/default_browser/test_support/fake_default_browser_monitor.h"
#include "chrome/browser/default_browser/test_support/fake_shell_delegate.h"
#include "chrome/browser/global_features.h"
#include "chrome/test/base/testing_browser_process.h"
#include "chrome/test/base/testing_profile.h"
#include "content/public/test/browser_task_environment.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/user_data_factory.h"

namespace default_browser {

namespace {

class MockDefaultBrowserSetter : public DefaultBrowserSetter {
 public:
  MockDefaultBrowserSetter() = default;
  ~MockDefaultBrowserSetter() override = default;

  MOCK_METHOD(DefaultBrowserSetterType, GetType, (), (const override));
  MOCK_METHOD(void,
              Execute,
              (DefaultBrowserSetterCompletionCallback, const ExecuteParams&),
              (override));
};

using StrictlyMockedDefaultBrowserSetter =
    testing::StrictMock<MockDefaultBrowserSetter>;

}  // namespace

class DefaultBrowserControllerTest : public testing::Test {
 protected:
  void SetUp() override {
    scoped_override_ =
        GlobalFeatures::GetUserDataFactoryForTesting().AddOverrideForTesting(
            base::BindLambdaForTesting([&](BrowserProcess& browser_process) {
              return std::make_unique<DefaultBrowserManager>(
                  &browser_process, std::make_unique<FakeShellDelegate>(),
                  base::BindLambdaForTesting(
                      [&]() { return static_cast<Profile*>(profile_.get()); }),
                  std::make_unique<FakeDefaultBrowserMonitor>(),
                  // Hands out the setters queued by `AddSetter()`, one per run.
                  base::BindLambdaForTesting([&](DefaultBrowserSetterType) {
                    CHECK(!pending_setters_.empty());
                    std::unique_ptr<DefaultBrowserSetter> setter =
                        std::move(pending_setters_.front());
                    pending_setters_.erase(pending_setters_.begin());
                    return setter;
                  }));
            }));
    TestingBrowserProcess::GetGlobal()->SetUpGlobalFeaturesForTesting(
        /*profile_manager=*/false);
    profile_ = std::make_unique<TestingProfile>();

    controller_ = std::make_unique<DefaultBrowserController>(
        manager(), DefaultBrowserSetterType::kShellIntegration,
        DefaultBrowserEntrypointType::kSettingsPage);
  }

  void TearDown() override {
    controller_.reset();
    TestingBrowserProcess::GetGlobal()->TearDownGlobalFeaturesForTesting();
    profile_.reset();
  }

  DefaultBrowserManager& manager() {
    return *DefaultBrowserManager::From(TestingBrowserProcess::GetGlobal());
  }

  StrictlyMockedDefaultBrowserSetter* AddSetter() {
    auto setter = std::make_unique<StrictlyMockedDefaultBrowserSetter>();
    StrictlyMockedDefaultBrowserSetter* setter_ptr = setter.get();
    EXPECT_CALL(*setter_ptr, GetType())
        .WillRepeatedly(
            testing::Return(DefaultBrowserSetterType::kShellIntegration));
    pending_setters_.push_back(std::move(setter));
    return setter_ptr;
  }

  content::BrowserTaskEnvironment task_environment_;
  std::unique_ptr<TestingProfile> profile_;
  ui::UserDataFactory::ScopedOverride scoped_override_;
  std::vector<std::unique_ptr<DefaultBrowserSetter>> pending_setters_;
  std::unique_ptr<DefaultBrowserController> controller_;
};

TEST_F(DefaultBrowserControllerTest, OnShown) {
  base::HistogramTester histogram_tester;
  controller_->OnShown();

  histogram_tester.ExpectTotalCount(
      "DefaultBrowser.SettingsPage.ShellIntegration.Shown", 1);
}

TEST_F(DefaultBrowserControllerTest, OnIgnored) {
  base::HistogramTester histogram_tester;
  controller_->OnIgnored();

  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.SettingsPage.ShellIntegration.Interaction",
      DefaultBrowserInteractionType::kIgnored, 1);
}

TEST_F(DefaultBrowserControllerTest, OnDismissed) {
  base::HistogramTester histogram_tester;
  controller_->OnDismissed();

  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.SettingsPage.ShellIntegration.Interaction",
      DefaultBrowserInteractionType::kDismissed, 1);
}

TEST_F(DefaultBrowserControllerTest, OnClosedOnDefaultRestored) {
  base::HistogramTester histogram_tester;
  controller_->OnClosedOnDefaultRestored();

  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.SettingsPage.ShellIntegration.Interaction",
      DefaultBrowserInteractionType::kClosedOnDefaultRestored, 1);
}

TEST_F(DefaultBrowserControllerTest, OnAcceptedSuccess) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<DefaultBrowserState> future;
  DefaultBrowserState state = DefaultBrowserState::IS_DEFAULT;

  EXPECT_CALL(*AddSetter(), Execute(testing::_, testing::_))
      .WillOnce([state](DefaultBrowserSetterCompletionCallback callback,
                        const DefaultBrowserSetter::ExecuteParams& params) {
        std::move(callback).Run(state);
      });

  controller_->OnAccepted(future.GetCallback());

  ASSERT_EQ(future.Get(), state);
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.SettingsPage.ShellIntegration.Interaction",
      DefaultBrowserInteractionType::kAccepted, 1);

  histogram_tester.ExpectUniqueSample("DefaultBrowser.ShellIntegration.Result",
                                      true, 1);
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.SettingsPage.ShellIntegration.OutcomeV2", true, 1);

  histogram_tester.ExpectTotalCount(
      "DefaultBrowser.ShellIntegration.SuccessDuration", 1);
}

TEST_F(DefaultBrowserControllerTest, OnAcceptedFailure) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<DefaultBrowserState> future;
  DefaultBrowserState state = DefaultBrowserState::NOT_DEFAULT;

  EXPECT_CALL(*AddSetter(), Execute(testing::_, testing::_))
      .WillOnce([state](DefaultBrowserSetterCompletionCallback callback,
                        const DefaultBrowserSetter::ExecuteParams& params) {
        std::move(callback).Run(state);
      });

  controller_->OnAccepted(future.GetCallback());

  ASSERT_EQ(future.Get(), state);
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.SettingsPage.ShellIntegration.Interaction",
      DefaultBrowserInteractionType::kAccepted, 1);

  histogram_tester.ExpectUniqueSample("DefaultBrowser.ShellIntegration.Result",
                                      false, 1);
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.SettingsPage.ShellIntegration.OutcomeV2", false, 1);

  histogram_tester.ExpectTotalCount(
      "DefaultBrowser.ShellIntegration.SuccessDuration", 0);
}

TEST_F(DefaultBrowserControllerTest, OutcomeV2ModalDialogNonSticky) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<DefaultBrowserState> future;

  EXPECT_CALL(*AddSetter(), Execute(testing::_, testing::_))
      .WillOnce([](DefaultBrowserSetterCompletionCallback callback,
                   const DefaultBrowserSetter::ExecuteParams&) {
        std::move(callback).Run(DefaultBrowserState::IS_DEFAULT);
      });

  DefaultBrowserController controller(
      manager(), DefaultBrowserSetterType::kShellIntegration,
      DefaultBrowserEntrypointType::kModalDialogWithoutSettingsIllustration);
  controller.OnAccepted(future.GetCallback());

  EXPECT_EQ(future.Get(), DefaultBrowserState::IS_DEFAULT);
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.ModalDialogWithoutSettingsIllustration.ShellIntegration."
      "OutcomeV2",
      true, 1);
}

TEST_F(DefaultBrowserControllerTest, OutcomeV2ModalDialogSticky) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<DefaultBrowserState> future;

  EXPECT_CALL(*AddSetter(), Execute(testing::_, testing::_))
      .WillOnce([](DefaultBrowserSetterCompletionCallback callback,
                   const DefaultBrowserSetter::ExecuteParams&) {
        std::move(callback).Run(DefaultBrowserState::IS_DEFAULT);
      });

  DefaultBrowserController controller(
      manager(), DefaultBrowserSetterType::kShellIntegration,
      DefaultBrowserEntrypointType::
          kStickyModalDialogWithoutSettingsIllustration);
  controller.OnAccepted(future.GetCallback());

  EXPECT_EQ(future.Get(), DefaultBrowserState::IS_DEFAULT);
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.StickyModalDialogWithoutSettingsIllustration."
      "ShellIntegration.OutcomeV2",
      true, 1);
}

// The setter's result is still recorded when its UI goes away first.
TEST_F(DefaultBrowserControllerTest, RecordsResultAfterControllerDestroyed) {
  base::HistogramTester histogram_tester;
  base::test::TestFuture<DefaultBrowserState> future;

  DefaultBrowserSetterCompletionCallback on_complete;
  EXPECT_CALL(*AddSetter(), Execute(testing::_, testing::_))
      .WillOnce([&on_complete](DefaultBrowserSetterCompletionCallback callback,
                               const DefaultBrowserSetter::ExecuteParams&) {
        on_complete = std::move(callback);
      });

  controller_->OnAccepted(future.GetCallback());
  controller_.reset();
  std::move(on_complete).Run(DefaultBrowserState::IS_DEFAULT);

  EXPECT_EQ(future.Get(), DefaultBrowserState::IS_DEFAULT);
  histogram_tester.ExpectUniqueSample(
      "DefaultBrowser.SettingsPage.ShellIntegration.OutcomeV2", true, 1);
}

TEST_F(DefaultBrowserControllerTest, OnAcceptedForwardsParams) {
  EXPECT_CALL(
      *AddSetter(),
      Execute(
          testing::_,
          testing::Field(
              &DefaultBrowserSetter::ExecuteParams::can_pin_to_taskbar, true)));

  controller_->OnAccepted(base::DoNothing(), {.can_pin_to_taskbar = true});
}

}  // namespace default_browser
