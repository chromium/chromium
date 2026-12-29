// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/updater/win/ui/webview2_progress_model.h"

#include <optional>

#include "base/command_line.h"
#include "base/functional/callback_helpers.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/bind.h"
#include "base/test/scoped_command_line.h"
#include "base/time/time.h"
#include "base/version.h"
#include "chrome/updater/app/app_install_progress.h"
#include "chrome/updater/constants.h"
#include "chrome/updater/win/ui/l10n_util.h"
#include "chrome/updater/win/ui/resources/updater_installer_strings.h"
#include "chrome/updater/win/ui/ui_util.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace updater::ui {

class WebView2ProgressModelTest : public testing::Test {
 protected:
  void SetUp() override {
    command_line_.GetProcessCommandLine()->AppendSwitchASCII(kInstallSwitch,
                                                             "lang=en-US");
  }

 private:
  base::test::ScopedCommandLine command_line_;
};

TEST_F(WebView2ProgressModelTest, InitialPresentation) {
  WebView2ProgressModel model(base::DoNothing());
  const WebView2Presentation presentation = model.GetPresentation();
  EXPECT_EQ(presentation.status_text, base::WideToUTF8(GetLocalizedString(
                                          IDS_INITIALIZING_BASE, L"en-US")));
  EXPECT_EQ(presentation.title,
            base::WideToUTF8(GetInstallerDisplayName(u"", L"en-US")));
  EXPECT_FALSE(presentation.language.empty());
  EXPECT_FALSE(presentation.cancel_text.empty());
  EXPECT_FALSE(presentation.canceling_text.empty());
  EXPECT_FALSE(presentation.close_text.empty());
  EXPECT_TRUE(presentation.app_name.empty());
  EXPECT_EQ(presentation.progress, 0);
  EXPECT_TRUE(presentation.is_marquee);
  EXPECT_FALSE(presentation.is_complete);
  EXPECT_FALSE(model.is_complete());
}

TEST_F(WebView2ProgressModelTest, NotifiesAfterEveryChange) {
  int changes = 0;
  WebView2ProgressModel model(
      base::BindLambdaForTesting([&changes] { ++changes; }));
  EXPECT_EQ(changes, 0);

  model.set_bundle_name(u"Bundle");
  EXPECT_EQ(changes, 0);
  const auto before = model.GetPresentation();
  model.OnUpdateAvailable("app-id", u"App", base::Version("1.0"));
  model.OnWaitingRetryDownload("app-id", u"App", base::Time());
  model.OnPause();
  EXPECT_EQ(changes, 0);
  EXPECT_EQ(model.GetPresentation(), before);

  model.OnCheckingForUpdate();
  EXPECT_EQ(changes, 1);

  model.OnWaitingToDownload("app-id", u"App");
  EXPECT_EQ(changes, 2);
  EXPECT_EQ(model.GetPresentation().app_name, "App");
  EXPECT_EQ(model.GetPresentation().status_text,
            base::WideToUTF8(
                GetLocalizedString(IDS_WAITING_TO_CONNECT_BASE, L"en-US")));

  model.OnDownloading("app-id", u"App", std::nullopt, 42);
  EXPECT_EQ(changes, 3);
  WebView2Presentation presentation = model.GetPresentation();
  EXPECT_EQ(presentation.status_text, base::WideToUTF8(GetLocalizedString(
                                          IDS_DOWNLOADING_BASE, L"en-US")));
  EXPECT_EQ(presentation.app_name, "App");
  EXPECT_EQ(presentation.progress, 42);
  EXPECT_FALSE(presentation.is_marquee);

  // A download with no time left has completed.
  model.OnDownloading("app-id", u"App", base::Seconds(0), 100);
  EXPECT_EQ(changes, 4);
  EXPECT_EQ(model.GetPresentation().status_text,
            base::WideToUTF8(
                GetLocalizedString(IDS_DOWNLOADING_COMPLETED_BASE, L"en-US")));

  model.OnWaitingToInstall("app-id", u"App");
  EXPECT_EQ(changes, 5);
  EXPECT_TRUE(model.GetPresentation().is_marquee);

  model.OnInstalling("app-id", u"App", std::nullopt, 0);
  EXPECT_EQ(changes, 6);
  presentation = model.GetPresentation();
  EXPECT_EQ(presentation.status_text, base::WideToUTF8(GetLocalizedString(
                                          IDS_INSTALLING_BASE, L"en-US")));
  EXPECT_TRUE(presentation.is_marquee);
  EXPECT_FALSE(presentation.is_complete);
}

TEST_F(WebView2ProgressModelTest, CancellationPersistsUntilCompletion) {
  int changes = 0;
  WebView2ProgressModel model(base::BindLambdaForTesting([&] { ++changes; }));

  EXPECT_FALSE(model.is_canceling());
  model.SetCanceling();
  EXPECT_TRUE(model.is_canceling());
  EXPECT_EQ(changes, 1);
  model.SetCanceling();
  EXPECT_EQ(changes, 1);

  model.OnDownloading("app-id", u"App", std::nullopt, 42);
  const WebView2Presentation downloading = model.GetPresentation();
  EXPECT_TRUE(downloading.is_canceling);
  EXPECT_EQ(downloading.status_text, downloading.canceling_text);
  EXPECT_EQ(downloading.progress, 42);
  EXPECT_EQ(changes, 2);

  model.OnComplete({.completion_code = CompletionCodes::COMPLETION_CODE_SUCCESS,
                    .completion_text = u"Installed"});
  EXPECT_FALSE(model.is_canceling());
  const WebView2Presentation completed = model.GetPresentation();
  EXPECT_FALSE(completed.is_canceling);
  EXPECT_EQ(completed.status_text, "Installed");
  EXPECT_EQ(changes, 3);
  model.SetCanceling();
  EXPECT_EQ(changes, 3);
  EXPECT_EQ(model.GetPresentation(), completed);
}

TEST_F(WebView2ProgressModelTest, IgnoresFirstCancellationAfterCompletion) {
  int changes = 0;
  WebView2ProgressModel model(base::BindLambdaForTesting([&] { ++changes; }));
  model.OnComplete({.completion_code = CompletionCodes::COMPLETION_CODE_SUCCESS,
                    .completion_text = u"Installed"});
  const WebView2Presentation completed = model.GetPresentation();
  model.SetCanceling();
  EXPECT_EQ(changes, 1);
  EXPECT_FALSE(model.is_canceling());
  EXPECT_EQ(model.GetPresentation(), completed);
}

TEST_F(WebView2ProgressModelTest, CompletionShowsNormalizedText) {
  WebView2ProgressModel model(base::DoNothing());

  ObserverCompletionInfo info;
  info.completion_code = CompletionCodes::COMPLETION_CODE_SUCCESS;
  info.completion_text = u"Line one\r\nLine two\rLine three\r\r\nLine four";
  model.OnComplete(info);

  EXPECT_TRUE(model.is_complete());
  const WebView2Presentation presentation = model.GetPresentation();
  EXPECT_EQ(presentation.status_text,
            "Line one\nLine two\nLine three\n\nLine four");
  EXPECT_EQ(presentation.progress, 100);
  EXPECT_FALSE(presentation.is_marquee);
  EXPECT_TRUE(presentation.is_complete);
}

TEST_F(WebView2ProgressModelTest, CompletionShowsDetailedAppError) {
  int changes = 0;
  WebView2ProgressModel model(base::BindLambdaForTesting([&] { ++changes; }));
  model.OnComplete(
      {.completion_code = CompletionCodes::COMPLETION_CODE_ERROR,
       .completion_text = u"Generic error",
       .apps_info = {{.completion_message = u"App-specific error"}}});
  EXPECT_EQ(changes, 1);
  EXPECT_TRUE(model.is_complete());
  EXPECT_EQ(model.GetPresentation().status_text, "App-specific error");
}

}  // namespace updater::ui
