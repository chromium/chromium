// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/location_bar/omnibox_popup_file_selector.h"

#include <memory>
#include <optional>

#include "base/auto_reset.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/callback_helpers.h"
#include "base/run_loop.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/scoped_feature_list.h"
#include "base/threading/thread_restrictions.h"
#include "chrome/browser/ui/browser_window.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/contextual_search/searchbox_context_data.h"
#include "chrome/browser/ui/location_bar/location_bar.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_state_manager.h"
#include "chrome/browser/ui/omnibox/omnibox_popup_webui_creation.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/frame/browser_view.h"
#include "chrome/browser/ui/views/location_bar/location_bar_view.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_aim_presenter.h"
#include "chrome/browser/ui/views/omnibox/omnibox_popup_presenter_base.h"
#include "chrome/browser/ui/views/toolbar/toolbar_view.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/common/composebox_features.h"
#include "components/omnibox/common/omnibox_features.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/file_system_chooser_test_helpers.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "ui/shell_dialogs/fake_select_file_dialog.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/selected_file_info.h"
#include "url/gurl.h"

class OmniboxPopupFileSelectorBrowserTest : public InProcessBrowserTest {
 public:
  OmniboxPopupFileSelectorBrowserTest() {
    scoped_feature_list_.InitAndDisableFeature(
        lens::features::kLensSendRawFileMediaTypes);
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    dialog_factory_.emplace();
    dialog_factory_->SetOpenCallback(base::DoNothing());
  }

  void TearDownOnMainThread() override {
    dialog_factory_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 private:
  // These tests read the AI Mode popup's page, which production creates ahead
  // of time but browser tests otherwise create only when it is shown (see
  // `InProcessBrowserTest`).
  base::AutoReset<bool> create_popup_webui_on_demand_ =
      omnibox::SetCreatePopupWebUIOnDemandForTesting(false);
  base::test::ScopedFeatureList scoped_feature_list_;
  std::optional<ui::FakeSelectFileDialog::ScopedFactory> dialog_factory_;
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorBrowserTest,
                       ReopensAiModeOnCancelIfPreviouslyOpen) {
  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());

  file_selector.OpenFileUploadDialog(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      /*is_image=*/true, &mock_edit_model, std::nullopt,
      /*was_ai_mode_open=*/true);

  EXPECT_CALL(mock_edit_model,
              OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu));
  file_selector.FileSelectionCanceled();
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorBrowserTest,
                       DoesNotReopenAiModeOnCancelIfPreviouslyClosed) {
  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());

  file_selector.OpenFileUploadDialog(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      /*is_image=*/true, &mock_edit_model, std::nullopt,
      /*was_ai_mode_open=*/false);

  EXPECT_CALL(mock_edit_model, OpenAiMode(testing::_)).Times(0);
  file_selector.FileSelectionCanceled();
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorBrowserTest,
                       OpenFileUploadDialogPassesUploadDestinationCaller) {
  content::SelectFileDialogParams dialog_params;
  ui::ScopedSetSelectFileDialogFactory scoped_factory(
      std::make_unique<content::CancellingSelectFileDialogFactory>(
          &dialog_params));

  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());

  file_selector.OpenFileUploadDialog(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      /*is_image=*/false, &mock_edit_model, std::nullopt,
      /*was_ai_mode_open=*/false);

  EXPECT_EQ(dialog_params.type, ui::SelectFileDialog::SELECT_OPEN_MULTI_FILE);
  ASSERT_TRUE(dialog_params.caller.has_value());
  EXPECT_TRUE(dialog_params.caller->is_valid());
  EXPECT_EQ(*dialog_params.caller,
            GURL(lens::features::GetLensComposeboxEndpointUrl()));
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorBrowserTest,
                       DestructionWithOpenDialogCallsListenerDestroyed) {
  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  auto file_selector = std::make_unique<OmniboxPopupFileSelector>(
      browser()->GetWindow()->GetNativeWindow());

  file_selector->OpenFileUploadDialog(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      /*is_image=*/true, &mock_edit_model, std::nullopt,
      /*was_ai_mode_open=*/true);

  // Destroy the file selector while the dialog is open.
  // This must call ListenerDestroyed() on the dialog and not crash.
  file_selector.reset();
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorBrowserTest,
                       CancelFileSelectionNotifiesClosedAndDetachesListener) {
  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());
  int opened_count = 0;
  int closed_count = 0;
  file_selector.set_file_chooser_opened_callback(
      base::BindRepeating([](int* count) { ++(*count); }, &opened_count));
  file_selector.set_file_chooser_closed_callback(
      base::BindRepeating([](int* count) { ++(*count); }, &closed_count));

  file_selector.OpenFileUploadDialog(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      /*is_image=*/true, &mock_edit_model, std::nullopt,
      /*was_ai_mode_open=*/true);
  EXPECT_EQ(1, opened_count);
  EXPECT_EQ(0, closed_count);

  // Canceling an active file selection must close the chooser without
  // reopening AI mode, and a subsequent cancel must be a no-op.
  EXPECT_CALL(mock_edit_model, OpenAiMode(testing::_)).Times(0);
  file_selector.CancelFileSelection();
  EXPECT_EQ(1, closed_count);

  file_selector.CancelFileSelection();
  EXPECT_EQ(1, closed_count);
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorBrowserTest,
                       UploadUnsupportedTextFileUpdatesContextData) {
  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  file_selector.OpenFileUploadDialog(web_contents,
                                     /*is_image=*/false, &mock_edit_model,
                                     std::nullopt,
                                     /*was_ai_mode_open=*/true);

  // Create a real temporary file.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath text_file_path = temp_dir.GetPath().AppendASCII("test.txt");
  ASSERT_TRUE(base::WriteFile(text_file_path, "dummy data"));

  base::RunLoop run_loop;
  EXPECT_CALL(mock_edit_model,
              OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu))
      .WillOnce([&run_loop]() { run_loop.Quit(); });

  // Trigger the file selection.
  file_selector.FileSelected(
      ui::SelectedFileInfo(text_file_path, text_file_path), 0);

  run_loop.Run();

  // Verify that the unsupported "text/plain" file information was successfully
  // injected into the SearchboxContextData for the frontend to handle.
  SearchboxContextData* searchbox_context_data =
      SearchboxContextData::From(browser());
  ASSERT_TRUE(searchbox_context_data);

  auto context = searchbox_context_data->TakePendingContext();
  ASSERT_TRUE(context);
  ASSERT_EQ(context->file_infos.size(), 1u);

  const auto& file_attachment = context->file_infos[0]->get_file_attachment();
  EXPECT_EQ(file_attachment->name, "test.txt");
  EXPECT_EQ(file_attachment->mime_type, "text/plain");
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorBrowserTest,
                       ImageDialogIncludesHeifExtensions) {
  ui::FakeSelectFileDialog::ScopedFactory factory;
  factory.SetOpenCallback(base::DoNothing());
  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);
  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());

  file_selector.OpenFileUploadDialog(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      /*is_image=*/true, &mock_edit_model, std::nullopt,
      /*was_ai_mode_open=*/false);

  ui::FakeSelectFileDialog* dialog = factory.GetLastDialog();
  ASSERT_TRUE(dialog);
  ASSERT_EQ(dialog->file_types().extensions.size(), 1u);
  const auto& extensions = dialog->file_types().extensions[0];
  EXPECT_THAT(extensions, testing::Contains(FILE_PATH_LITERAL("heic")));
  EXPECT_THAT(extensions, testing::Contains(FILE_PATH_LITERAL("heif")));
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorBrowserTest,
                       RecordHistogramOnFileSelected) {
  base::HistogramTester histogram_tester;

  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  file_selector.OpenFileUploadDialog(web_contents,
                                     /*is_image=*/false, &mock_edit_model,
                                     std::nullopt,
                                     /*was_ai_mode_open=*/true);

  // Create a real temporary file.
  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath text_file_path = temp_dir.GetPath().AppendASCII("test.txt");
  ASSERT_TRUE(base::WriteFile(text_file_path, "dummy data"));

  base::RunLoop run_loop;
  EXPECT_CALL(mock_edit_model,
              OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu))
      .WillOnce([&run_loop]() { run_loop.Quit(); });

  // Trigger the file selection.
  file_selector.FileSelected(
      ui::SelectedFileInfo(text_file_path, text_file_path), 0);

  run_loop.Run();

  histogram_tester.ExpectUniqueSample(
      "ContextualSearch.ContextAdded.ContextAddedMethod.Omnibox", 0, 1);
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorBrowserTest,
                       UploadLimitExceededTriggersMaxImagesError) {
  // Arrange.
  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();

  file_selector.OpenFileUploadDialog(web_contents,
                                     /*is_image=*/true, &mock_edit_model,
                                     std::nullopt,
                                     /*was_ai_mode_open=*/false);

  std::vector<ui::SelectedFileInfo> files;
  for (int i = 0; i < 11; ++i) {
    base::FilePath path(FILE_PATH_LITERAL("image.png"));
    files.emplace_back(path, path);
  }

  EXPECT_CALL(mock_edit_model, OpenAiMode(testing::_)).Times(0);

  // Act.
  file_selector.MultiFilesSelected(files);

  // Assert.
  SearchboxContextData* searchbox_context_data =
      SearchboxContextData::From(browser());
  ASSERT_TRUE(searchbox_context_data);

  auto context = searchbox_context_data->TakePendingContext();
  ASSERT_TRUE(context);
  ASSERT_EQ(context->file_infos.size(), 1u);

  const auto& file_attachment = context->file_infos[0]->get_file_attachment();
  EXPECT_EQ(file_attachment->error_type.value(),
            contextual_search::ContextUploadErrorType::
                kBrowserProcessingMaxImagesExceededError);
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorBrowserTest,
                       UploadLimitExceededForHeicTriggersMaxImagesError) {
  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();

  // Open as a generic file upload (`is_image = false`) so `IsImageFile` is
  // exercised on the `.HEIC` extension.
  file_selector.OpenFileUploadDialog(web_contents,
                                     /*is_image=*/false, &mock_edit_model,
                                     std::nullopt,
                                     /*was_ai_mode_open=*/false);

  std::vector<ui::SelectedFileInfo> files;
  for (int i = 0; i < 11; ++i) {
    base::FilePath path(FILE_PATH_LITERAL("IMG_1234.HEIC"));
    files.emplace_back(path, path);
  }

  EXPECT_CALL(mock_edit_model, OpenAiMode(testing::_)).Times(0);

  file_selector.MultiFilesSelected(files);

  SearchboxContextData* searchbox_context_data =
      SearchboxContextData::From(browser());
  ASSERT_TRUE(searchbox_context_data);

  auto context = searchbox_context_data->TakePendingContext();
  ASSERT_TRUE(context);
  ASSERT_EQ(context->file_infos.size(), 1u);

  const auto& file_attachment = context->file_infos[0]->get_file_attachment();
  EXPECT_EQ(file_attachment->error_type.value(),
            contextual_search::ContextUploadErrorType::
                kBrowserProcessingMaxImagesExceededError);
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorBrowserTest,
                       UploadLimitExceededTriggersMaxPdfsError) {
  // Arrange.
  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();

  file_selector.OpenFileUploadDialog(web_contents,
                                     /*is_image=*/false, &mock_edit_model,
                                     std::nullopt,
                                     /*was_ai_mode_open=*/false);

  std::vector<ui::SelectedFileInfo> files;
  for (int i = 0; i < 11; ++i) {
    base::FilePath path(FILE_PATH_LITERAL("document.pdf"));
    files.emplace_back(path, path);
  }

  EXPECT_CALL(mock_edit_model, OpenAiMode(testing::_)).Times(0);

  // Act.
  file_selector.MultiFilesSelected(files);

  // Assert.
  SearchboxContextData* searchbox_context_data =
      SearchboxContextData::From(browser());
  ASSERT_TRUE(searchbox_context_data);

  auto context = searchbox_context_data->TakePendingContext();
  ASSERT_TRUE(context);
  ASSERT_EQ(context->file_infos.size(), 1u);

  const auto& file_attachment = context->file_infos[0]->get_file_attachment();
  EXPECT_EQ(file_attachment->error_type.value(),
            contextual_search::ContextUploadErrorType::
                kBrowserProcessingMaxPdfsExceededError);
}

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorBrowserTest,
                       UploadLimitExceededTriggersMaxFilesError) {
  // Arrange.
  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();

  file_selector.OpenFileUploadDialog(web_contents,
                                     /*is_image=*/false, &mock_edit_model,
                                     std::nullopt,
                                     /*was_ai_mode_open=*/false);

  std::vector<ui::SelectedFileInfo> files;
  for (int i = 0; i < 11; ++i) {
    base::FilePath path(FILE_PATH_LITERAL("file.txt"));
    files.emplace_back(path, path);
  }

  EXPECT_CALL(mock_edit_model, OpenAiMode(testing::_)).Times(0);

  // Act.
  file_selector.MultiFilesSelected(files);

  // Assert.
  SearchboxContextData* searchbox_context_data =
      SearchboxContextData::From(browser());
  ASSERT_TRUE(searchbox_context_data);

  auto context = searchbox_context_data->TakePendingContext();
  ASSERT_TRUE(context);
  ASSERT_EQ(context->file_infos.size(), 1u);

  const auto& file_attachment = context->file_infos[0]->get_file_attachment();
  EXPECT_EQ(file_attachment->error_type.value(),
            contextual_search::ContextUploadErrorType::
                kBrowserProcessingMaxFilesExceededError);
}

class OmniboxPopupFileSelectorImageSizeLimitBrowserTest
    : public OmniboxPopupFileSelectorBrowserTest {
 public:
  OmniboxPopupFileSelectorImageSizeLimitBrowserTest() {
    image_limit_feature_list_.InitAndEnableFeatureWithParameters(
        omnibox::kComposeboxImageFileSizeLimit,
        {{"max_image_size_bytes", "5"}, {"limit_all_images", "true"}});
  }

 private:
  base::test::ScopedFeatureList image_limit_feature_list_;
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorImageSizeLimitBrowserTest,
                       ImageExceedingImageSizeLimitTriggersFileTooLargeError) {
  auto* omnibox_controller = BrowserWindow::FromBrowser(browser())
                                 ->GetLocationBar()
                                 ->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());

  auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
  file_selector.OpenFileUploadDialog(web_contents,
                                     /*is_image=*/true, &mock_edit_model,
                                     std::nullopt,
                                     /*was_ai_mode_open=*/true);

  base::ScopedAllowBlockingForTesting allow_blocking;
  base::ScopedTempDir temp_dir;
  ASSERT_TRUE(temp_dir.CreateUniqueTempDir());
  base::FilePath heic_file_path =
      temp_dir.GetPath().AppendASCII("oversized.heic");
  ASSERT_TRUE(base::WriteFile(heic_file_path, "0123456789"));

  base::RunLoop run_loop;
  EXPECT_CALL(mock_edit_model,
              OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu))
      .WillOnce([&run_loop]() { run_loop.Quit(); });

  file_selector.FileSelected(
      ui::SelectedFileInfo(heic_file_path, heic_file_path), 0);

  run_loop.Run();

  SearchboxContextData* searchbox_context_data =
      SearchboxContextData::From(browser());
  ASSERT_TRUE(searchbox_context_data);

  auto context = searchbox_context_data->TakePendingContext();
  ASSERT_TRUE(context);
  ASSERT_EQ(context->file_infos.size(), 1u);

  const auto& file_attachment = context->file_infos[0]->get_file_attachment();
  EXPECT_EQ(file_attachment->name, "oversized.heic");
  EXPECT_THAT(file_attachment->mime_type,
              testing::AnyOf("image/heic", "image/heif"));
  ASSERT_TRUE(file_attachment->error_type.has_value());
  EXPECT_EQ(file_attachment->error_type.value(),
            contextual_search::ContextUploadErrorType::
                kBrowserProcessingFileTooLargeError);
}

class OmniboxPopupFileSelectorAimBrowserTest : public InProcessBrowserTest {
 public:
  OmniboxPopupFileSelectorAimBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {omnibox::internal::kWebUIOmniboxAimPopup,
         omnibox::internal::kWebUIOmniboxPopup,
         omnibox::kOmniboxKeepOpenOnFileSelection},
        {lens::features::kLensSendRawFileMediaTypes,
         features::kWebUILocationBar,
         // Drives the AIM popup directly, without an AIM-eligible profile.
         omnibox::kOmniboxAimPopupRequireEligibility});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    dialog_factory_.emplace();
    dialog_factory_->SetOpenCallback(base::DoNothing());
  }

  void TearDownOnMainThread() override {
    dialog_factory_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::optional<ui::FakeSelectFileDialog::ScopedFactory> dialog_factory_;
};

IN_PROC_BROWSER_TEST_F(OmniboxPopupFileSelectorAimBrowserTest,
                       CreatesAndReleasesDeactivationBlockerWhenAimPopupOpen) {
  auto* location_bar_view = BrowserView::GetBrowserViewForBrowser(browser())
                                ->toolbar()
                                ->location_bar_view();
  location_bar_view->GetOmniboxController()
      ->popup_state_manager()
      ->SetPopupState(OmniboxPopupState::kAim);

  auto* presenter = location_bar_view->GetOmniboxPopupAimPresenter();
  ASSERT_TRUE(presenter);
  presenter->Show();

  auto* omnibox_controller = location_bar_view->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());

  EXPECT_FALSE(presenter->has_active_blockers());

  file_selector.OpenFileUploadDialog(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      /*is_image=*/true, &mock_edit_model, std::nullopt,
      /*was_ai_mode_open=*/true);

  EXPECT_TRUE(presenter->has_active_blockers());

  EXPECT_CALL(mock_edit_model,
              OpenAiMode(OmniboxEditModel::AimActivation::kContextMenu));
  file_selector.FileSelectionCanceled();

  EXPECT_FALSE(presenter->has_active_blockers());
}

class OmniboxPopupFileSelectorClassicWebuiBrowserTest
    : public InProcessBrowserTest {
 public:
  OmniboxPopupFileSelectorClassicWebuiBrowserTest() {
    scoped_feature_list_.InitWithFeatures(
        {omnibox::internal::kWebUIOmniboxPopup,
         omnibox::kOmniboxKeepOpenOnFileSelection},
        {omnibox::internal::kWebUIOmniboxAimPopup,
         lens::features::kLensSendRawFileMediaTypes,
         features::kWebUILocationBar});
  }

  void SetUpOnMainThread() override {
    InProcessBrowserTest::SetUpOnMainThread();
    dialog_factory_.emplace();
    dialog_factory_->SetOpenCallback(base::DoNothing());
  }

  void TearDownOnMainThread() override {
    dialog_factory_.reset();
    InProcessBrowserTest::TearDownOnMainThread();
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
  std::optional<ui::FakeSelectFileDialog::ScopedFactory> dialog_factory_;
};

IN_PROC_BROWSER_TEST_F(
    OmniboxPopupFileSelectorClassicWebuiBrowserTest,
    CreatesAndReleasesDeactivationBlockerWhenClassicPopupOpen) {
  auto* location_bar_view = BrowserView::GetBrowserViewForBrowser(browser())
                                ->toolbar()
                                ->location_bar_view();
  auto* presenter = location_bar_view->GetOmniboxPopupPresenterForTesting();
  ASSERT_TRUE(presenter);

  auto* omnibox_controller = location_bar_view->GetOmniboxController();
  MockOmniboxEditModel mock_edit_model(omnibox_controller);

  OmniboxPopupFileSelector file_selector(
      browser()->GetWindow()->GetNativeWindow());

  EXPECT_FALSE(presenter->has_active_blockers());

  file_selector.OpenFileUploadDialog(
      browser()->GetTabStripModel()->GetActiveWebContents(),
      /*is_image=*/true, &mock_edit_model, std::nullopt,
      /*was_ai_mode_open=*/false);

  EXPECT_TRUE(presenter->has_active_blockers());

  file_selector.FileSelectionCanceled();

  EXPECT_FALSE(presenter->has_active_blockers());
}
