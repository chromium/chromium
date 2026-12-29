// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/settings/import_data_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/files/scoped_temp_dir.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/scoped_refptr.h"
#include "base/path_service.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/scoped_path_override.h"
#include "base/test/test_future.h"
#include "base/values.h"
#include "chrome/browser/ui/webui/settings/safari_export_importer.h"
#include "chrome/browser/ui/webui/settings/test/fake_safari_export_backend.h"
#include "chrome/common/chrome_features.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/test/base/testing_profile.h"
#include "components/password_manager/core/browser/import/import_results.h"
#include "components/user_data_importer/utility/safari_data_import_client.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/test_web_ui.h"
#include "content/public/test/web_contents_tester.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/select_file_dialog_factory.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "ui/shell_dialogs/selected_file_info.h"

namespace settings {

namespace {

using testing::ElementsAre;

// The bucket of "Import.ImporterType.ImportDataHandler" which counts imports
// from Safari.
constexpr int kSafariImporterTypeBucket = 4;

// A file selection dialog which records how it was opened, and lets the test
// choose its outcome.
class TestSelectFileDialog : public ui::SelectFileDialog {
 public:
  // How the dialogs were opened, and the dialog which is open, if any.
  struct State {
    int open_count = 0;
    Type type = SELECT_NONE;
    base::FilePath default_path;
    std::vector<std::vector<base::FilePath::StringType>> extensions;
    raw_ptr<TestSelectFileDialog> open_dialog = nullptr;
  };

  // `state` must outlive this object.
  TestSelectFileDialog(State& state,
                       Listener* listener,
                       std::unique_ptr<ui::SelectFilePolicy> policy)
      : ui::SelectFileDialog(listener, std::move(policy)), state_(state) {}

  // Closes the dialog with `path` selected.
  void Accept(const base::FilePath& path) {
    // The listener may release the dialog.
    scoped_refptr<TestSelectFileDialog> keep_alive(this);
    state_->open_dialog = nullptr;
    listener_->FileSelected(ui::SelectedFileInfo(path), /*index=*/0);
  }

  // Closes the dialog with no file selected.
  void Cancel() {
    // The listener may release the dialog.
    scoped_refptr<TestSelectFileDialog> keep_alive(this);
    state_->open_dialog = nullptr;
    listener_->FileSelectionCanceled();
  }

 protected:
  // ui::SelectFileDialog:
  void SelectFileImpl(Type type,
                      const std::u16string& title,
                      const base::FilePath& default_path,
                      const FileTypeInfo* file_types,
                      int file_type_index,
                      const base::FilePath::StringType& default_extension,
                      gfx::NativeWindow owning_window,
                      const GURL* caller) override {
    ++state_->open_count;
    state_->type = type;
    state_->default_path = default_path;
    state_->extensions.clear();
    if (file_types) {
      state_->extensions = file_types->extensions;
    }
    state_->open_dialog = this;
  }

  bool IsRunning(gfx::NativeWindow owning_window) const override {
    return state_->open_dialog == this;
  }

  void ListenerDestroyed() override {
    listener_ = nullptr;
    if (state_->open_dialog == this) {
      state_->open_dialog = nullptr;
    }
  }

  bool HasMultipleFileTypeChoicesImpl() override { return false; }

 private:
  ~TestSelectFileDialog() override {
    if (state_->open_dialog == this) {
      state_->open_dialog = nullptr;
    }
  }

  const raw_ref<State> state_;
};

class TestSelectFileDialogFactory : public ui::SelectFileDialogFactory {
 public:
  // `state` must outlive this object and the dialogs which it creates.
  explicit TestSelectFileDialogFactory(TestSelectFileDialog::State& state)
      : state_(state) {}

  ui::SelectFileDialog* Create(
      ui::SelectFileDialog::Listener* listener,
      std::unique_ptr<ui::SelectFilePolicy> policy) override {
    return new TestSelectFileDialog(*state_, listener, std::move(policy));
  }

 private:
  const raw_ref<TestSelectFileDialog::State> state_;
};

// Exposes the members of the handler which the tests need.
class TestImportDataHandler : public ImportDataHandler {
 public:
  using ImportDataHandler::set_web_ui;
};

class ImportDataHandlerSafariExportTest : public testing::Test {
 protected:
  // The id of the callback which the page passes with each message.
  static constexpr char kCallbackId[] = "callback-id";

  void SetUp() override {
    ASSERT_TRUE(temp_dir_.CreateUniqueTempDir());
    CreateHandler(&profile_);
  }

  void TearDown() override {
    handler_.reset();
    web_ui_storage_.reset();
    web_contents_.reset();
  }

  content::TestWebUI& web_ui() { return *web_ui_storage_; }

  // Creates the handler under test, in a tab of `profile`. Replaces the
  // previous handler, if any.
  void CreateHandler(Profile* profile) {
    handler_.reset();
    web_contents_ =
        content::WebContentsTester::CreateTestWebContents(profile, nullptr);
    // A new `TestWebUI` is needed, as it keeps the message callbacks of the
    // previous handler.
    web_ui_storage_ = std::make_unique<content::TestWebUI>();
    web_ui_storage_->set_web_contents(web_contents_.get());

    handler_ = std::make_unique<TestImportDataHandler>();
    handler_->set_web_ui(web_ui_storage_.get());
    handler_->SetSafariExportImporterFactoryForTesting(
        base::BindRepeating(&ImportDataHandlerSafariExportTest::CreateImporter,
                            base::Unretained(this)));
    handler_->SetSafariLibraryDirForTesting(library_dir());
    handler_->RegisterMessages();
  }

  std::unique_ptr<SafariExportImporter> CreateImporter(Profile* profile) {
    importer_profile_ = profile;
    return std::make_unique<SafariExportImporter>(
        profile->GetPrefs(), FakeSafariExportBackend::MakeFactory(&calls_));
  }

  // Sends `message` to the handler with the callback id followed by `args`.
  void SendWebUIMessage(const std::string& message,
                        base::ListValue args = base::ListValue()) {
    base::ListValue all_args;
    all_args.Append(kCallbackId);
    for (base::Value& arg : args) {
      all_args.Append(std::move(arg));
    }
    web_ui().HandleReceivedMessage(message, all_args);
  }

  // Returns the value which the handler resolved the callback with, or
  // nullptr if it did not resolve it since the last call to this method.
  const base::Value* TakeResolvedValue() { return TakeResponse(true); }

  // Returns whether the handler rejected the callback since the last call to
  // this method.
  bool TakeRejection() { return TakeResponse(false) != nullptr; }

  // Returns the "status" of the dictionary which the handler resolved the
  // callback with, or an empty string if there is none.
  std::string TakeResolvedStatus() {
    const base::Value* value = TakeResolvedValue();
    if (!value || !value->is_dict()) {
      return std::string();
    }
    return std::string(value->GetDict().FindStr("status").value_or(""));
  }

  user_data_importer::SafariDataImportClient* client() { return calls_.client; }

  // Makes the fake backend report a file holding 5 bookmarks, 6 Reading List
  // entries, about 13 history entries, 3 passwords plus 2 conflicting ones,
  // and 4 payment cards.
  void ReportDataReady() {
    password_manager::ImportResults password_results;
    password_results.status = password_manager::ImportResults::CONFLICTS;
    password_results.number_to_import = 3u;
    password_results.displayed_entries.resize(2u);

    client()->OnBookmarksReady(5u);
    client()->OnReadingListReady(6u);
    client()->OnHistoryReady(13u);
    client()->OnPasswordsReady(password_results);
    client()->OnPaymentCardsReady(4u);
  }

  // Makes the fake backend report that it imported the data above.
  void ReportDataImported() {
    password_manager::ImportResults password_results;
    password_results.number_imported = 3u;

    client()->OnBookmarksImported(5u);
    client()->OnReadingListImported(6u);
    client()->OnHistoryImported(7u);
    client()->OnPasswordsImported(password_results);
    client()->OnPaymentCardsImported(4u);
  }

  // Selects `path` in a dialog opened by "chooseSafariExportFile", and makes
  // the fake backend report what the file holds.
  void ChooseAndPrepare(const base::FilePath& path) {
    SendWebUIMessage("chooseSafariExportFile");
    ASSERT_TRUE(dialog_state_.open_dialog);
    dialog_state_.open_dialog->Accept(path);
    ASSERT_TRUE(client());
    ReportDataReady();
    ASSERT_EQ(TakeResolvedStatus(), "prepared");
  }

  // Returns a selection of every data type, as sent by the page.
  static base::ListValue SelectEverything() {
    return base::ListValue().Append(base::DictValue()
                                        .Set("bookmarks", true)
                                        .Set("readingList", true)
                                        .Set("history", true)
                                        .Set("passwords", true)
                                        .Set("paymentCards", true));
  }

  // The standin for ~/Library, which holds the folders where Safari stores
  // its data.
  base::FilePath library_dir() const {
    return temp_dir_.GetPath().AppendASCII("Library");
  }

  // Creates a file standing for a file exported by Safari.
  base::FilePath CreateExportFile() {
    base::FilePath path = temp_dir_.GetPath().AppendASCII("export.zip");
    EXPECT_TRUE(base::WriteFile(path, "export"));
    return path;
  }

  base::test::ScopedFeatureList feature_list_{
      features::kSafariMigrationAssistant};
  content::BrowserTaskEnvironment task_environment_;
  content::RenderViewHostTestEnabler render_view_host_test_enabler_;
  base::ScopedTempDir temp_dir_;
  TestingProfile profile_;

  TestSelectFileDialog::State dialog_state_;
  ui::ScopedSetSelectFileDialogFactory dialog_factory_{
      std::make_unique<TestSelectFileDialogFactory>(dialog_state_)};

  FakeSafariExportBackend::Calls calls_;
  // The profile which the handler asked to import into.
  raw_ptr<Profile> importer_profile_ = nullptr;

  std::unique_ptr<content::WebContents> web_contents_;
  std::unique_ptr<content::TestWebUI> web_ui_storage_;
  std::unique_ptr<TestImportDataHandler> handler_;

 private:
  // Returns the value of the response to the callback, if the handler
  // responded since the last call and the response has the given outcome.
  const base::Value* TakeResponse(bool resolved) {
    if (web_ui().call_data().empty()) {
      return nullptr;
    }
    // Keep the response alive after it is forgotten by `web_ui_`.
    const content::TestWebUI::CallData& call = *web_ui().call_data().back();
    if (call.function_name() != "cr.webUIResponse" ||
        call.arg1()->GetString() != kCallbackId ||
        call.arg2()->GetBool() != resolved) {
      return nullptr;
    }
    last_response_ = call.arg3()->Clone();
    web_ui().ClearTrackedCalls();
    return &last_response_;
  }

  base::Value last_response_;
};

// Tests that the messages are ignored when the feature is disabled.
TEST_F(ImportDataHandlerSafariExportTest, IgnoredWhenFeatureIsDisabled) {
  base::test::ScopedFeatureList feature_list;
  feature_list.InitAndDisableFeature(features::kSafariMigrationAssistant);
  CreateHandler(&profile_);

  SendWebUIMessage("chooseSafariExportFile");
  SendWebUIMessage("importSafariExport", SelectEverything());
  SendWebUIMessage("deleteSafariExportFile");
  SendWebUIMessage("cancelSafariExport");

  EXPECT_EQ(dialog_state_.open_count, 0);
  EXPECT_TRUE(web_ui().call_data().empty());
}

// Tests that the messages are ignored in a guest session, which doesn't keep
// the data it would import.
TEST_F(ImportDataHandlerSafariExportTest, IgnoredInGuestSession) {
  std::unique_ptr<TestingProfile> guest_profile =
      TestingProfile::Builder().SetGuestSession().Build();
  CreateHandler(guest_profile.get());

  SendWebUIMessage("chooseSafariExportFile");

  EXPECT_EQ(dialog_state_.open_count, 0);
  EXPECT_TRUE(web_ui().call_data().empty());

  // The handler must not outlive `guest_profile`.
  handler_.reset();
  web_ui_storage_.reset();
  web_contents_.reset();
}

// Tests that the file is chosen among the .zip files of the Documents folder,
// which is where Safari saves it by default.
TEST_F(ImportDataHandlerSafariExportTest, OpensDialogInDocumentsFolder) {
  base::ScopedPathOverride documents_override(chrome::DIR_USER_DOCUMENTS,
                                              temp_dir_.GetPath());
  // The override resolves symbolic links in the path it is given.
  base::FilePath documents_dir;
  ASSERT_TRUE(
      base::PathService::Get(chrome::DIR_USER_DOCUMENTS, &documents_dir));
  ASSERT_EQ(documents_dir, base::MakeAbsoluteFilePath(temp_dir_.GetPath()));

  SendWebUIMessage("chooseSafariExportFile");

  EXPECT_EQ(dialog_state_.open_count, 1);
  EXPECT_EQ(dialog_state_.type, ui::SelectFileDialog::SELECT_OPEN_FILE);
  EXPECT_EQ(dialog_state_.default_path, documents_dir);
  EXPECT_THAT(dialog_state_.extensions,
              ElementsAre(ElementsAre(FILE_PATH_LITERAL("zip"))));
  // The callback is pending until a file is selected and read.
  EXPECT_TRUE(web_ui().call_data().empty());
}

TEST_F(ImportDataHandlerSafariExportTest, ReportsWhatTheSelectedFileHolds) {
  const base::FilePath path = CreateExportFile();

  SendWebUIMessage("chooseSafariExportFile");
  ASSERT_TRUE(dialog_state_.open_dialog);
  dialog_state_.open_dialog->Accept(path);

  // The file is read into the profile of the tab.
  EXPECT_EQ(importer_profile_, &profile_);
  EXPECT_EQ(calls_.prepared_path, path);
  EXPECT_TRUE(web_ui().call_data().empty());

  ReportDataReady();

  const base::Value* value = TakeResolvedValue();
  ASSERT_TRUE(value);
  EXPECT_EQ(
      *value,
      base::DictValue()
          .Set("status", "prepared")
          .Set("bookmarks",
               base::DictValue().Set("count", 5).Set("blockedByPolicy", false))
          .Set("readingList",
               base::DictValue().Set("count", 6).Set("blockedByPolicy", false))
          .Set("history",
               base::DictValue().Set("count", 13).Set("blockedByPolicy", false))
          .Set("passwords", base::DictValue()
                                .Set("count", 3)
                                .Set("blockedByPolicy", false)
                                .Set("conflicts", 2))
          .Set(
              "paymentCards",
              base::DictValue().Set("count", 4).Set("blockedByPolicy", false)));
}

// Tests that data is imported into the profile's own storage from an Incognito
// tab.
TEST_F(ImportDataHandlerSafariExportTest, ImportsIntoOriginalProfile) {
  CreateHandler(profile_.GetPrimaryOTRProfile(/*create_if_needed=*/true));

  SendWebUIMessage("chooseSafariExportFile");
  ASSERT_TRUE(dialog_state_.open_dialog);
  dialog_state_.open_dialog->Accept(CreateExportFile());

  EXPECT_EQ(importer_profile_, &profile_);
}

TEST_F(ImportDataHandlerSafariExportTest, ReportsThatNoFileWasSelected) {
  SendWebUIMessage("chooseSafariExportFile");
  ASSERT_TRUE(dialog_state_.open_dialog);
  dialog_state_.open_dialog->Cancel();

  EXPECT_EQ(TakeResolvedStatus(), "canceled");
  EXPECT_FALSE(client());

  // Nothing can be imported.
  SendWebUIMessage("importSafariExport", SelectEverything());
  EXPECT_TRUE(TakeRejection());
}

TEST_F(ImportDataHandlerSafariExportTest, ReportsThatTheFileCouldNotBeRead) {
  SendWebUIMessage("chooseSafariExportFile");
  ASSERT_TRUE(dialog_state_.open_dialog);
  dialog_state_.open_dialog->Accept(CreateExportFile());
  ASSERT_TRUE(client());
  client()->OnTotalFailure();

  EXPECT_EQ(TakeResolvedStatus(), "failed");

  // Nothing can be imported.
  SendWebUIMessage("importSafariExport", SelectEverything());
  EXPECT_TRUE(TakeRejection());
}

// Tests that a second dialog is not opened while a file is being selected.
TEST_F(ImportDataHandlerSafariExportTest, OpensOneDialogAtATime) {
  SendWebUIMessage("chooseSafariExportFile");
  ASSERT_EQ(dialog_state_.open_count, 1);

  SendWebUIMessage("chooseSafariExportFile");

  EXPECT_EQ(dialog_state_.open_count, 1);
  EXPECT_EQ(TakeResolvedStatus(), "canceled");
}

TEST_F(ImportDataHandlerSafariExportTest, ImportsTheSelectedDataTypes) {
  base::HistogramTester histogram_tester;
  ChooseAndPrepare(CreateExportFile());

  // A data type which the page doesn't mention is not imported.
  SendWebUIMessage("importSafariExport",
                   base::ListValue().Append(base::DictValue()
                                                .Set("bookmarks", true)
                                                .Set("readingList", false)
                                                .Set("history", false)
                                                .Set("passwords", true)));

  ASSERT_TRUE(calls_.completed_selection.has_value());
  EXPECT_TRUE(calls_.completed_selection->bookmarks);
  EXPECT_FALSE(calls_.completed_selection->reading_list);
  EXPECT_FALSE(calls_.completed_selection->history);
  EXPECT_TRUE(calls_.completed_selection->passwords);
  EXPECT_FALSE(calls_.completed_selection->payment_cards);
  EXPECT_TRUE(web_ui().call_data().empty());
  histogram_tester.ExpectUniqueSample("Import.ImporterType.ImportDataHandler",
                                      kSafariImporterTypeBucket, 1);

  ReportDataImported();

  const base::Value* value = TakeResolvedValue();
  ASSERT_TRUE(value);
  EXPECT_EQ(*value, base::DictValue()
                        .Set("bookmarks", 5)
                        .Set("readingList", 6)
                        .Set("history", 7)
                        .Set("passwords", 3)
                        .Set("paymentCards", 4));
}

// Tests that the Reading List is selected separately from the bookmarks,
// although Safari exports them together.
TEST_F(ImportDataHandlerSafariExportTest, ImportsReadingListWithoutBookmarks) {
  ChooseAndPrepare(CreateExportFile());

  SendWebUIMessage(
      "importSafariExport",
      base::ListValue().Append(
          base::DictValue().Set("bookmarks", false).Set("readingList", true)));

  ASSERT_TRUE(calls_.completed_selection.has_value());
  EXPECT_FALSE(calls_.completed_selection->bookmarks);
  EXPECT_TRUE(calls_.completed_selection->reading_list);
}

TEST_F(ImportDataHandlerSafariExportTest, RejectsImportWithoutPreparedFile) {
  base::HistogramTester histogram_tester;

  // No file was selected.
  SendWebUIMessage("importSafariExport", SelectEverything());
  EXPECT_TRUE(TakeRejection());

  // The selected file is still being read.
  SendWebUIMessage("chooseSafariExportFile");
  ASSERT_TRUE(dialog_state_.open_dialog);
  dialog_state_.open_dialog->Accept(CreateExportFile());
  SendWebUIMessage("importSafariExport", SelectEverything());
  EXPECT_TRUE(TakeRejection());

  EXPECT_FALSE(calls_.completed_selection.has_value());
  histogram_tester.ExpectTotalCount("Import.ImporterType.ImportDataHandler", 0);
}

// Tests that the data of a file is only imported once.
TEST_F(ImportDataHandlerSafariExportTest, RejectsSecondImport) {
  ChooseAndPrepare(CreateExportFile());

  SendWebUIMessage("importSafariExport", SelectEverything());
  SendWebUIMessage("importSafariExport", SelectEverything());
  EXPECT_TRUE(TakeRejection());

  ReportDataImported();
  EXPECT_TRUE(TakeResolvedValue());

  SendWebUIMessage("importSafariExport", SelectEverything());
  EXPECT_TRUE(TakeRejection());
}

TEST_F(ImportDataHandlerSafariExportTest, CancelAbandonsTheImport) {
  ChooseAndPrepare(CreateExportFile());

  web_ui().HandleReceivedMessage("cancelSafariExport", base::ListValue());

  EXPECT_TRUE(calls_.cancelled);
  EXPECT_FALSE(client());
  SendWebUIMessage("importSafariExport", SelectEverything());
  EXPECT_TRUE(TakeRejection());
}

// Tests that abandoning the import while the file is being read tells the page
// that the file won't be read.
TEST_F(ImportDataHandlerSafariExportTest, CancelWhileReadingTheFile) {
  SendWebUIMessage("chooseSafariExportFile");
  ASSERT_TRUE(dialog_state_.open_dialog);
  dialog_state_.open_dialog->Accept(CreateExportFile());
  ASSERT_TRUE(client());

  web_ui().HandleReceivedMessage("cancelSafariExport", base::ListValue());

  EXPECT_TRUE(calls_.cancelled);
  EXPECT_EQ(TakeResolvedStatus(), "canceled");
}

// Tests that abandoning the import while data is being imported tells the page
// that the import won't complete.
TEST_F(ImportDataHandlerSafariExportTest, CancelWhileImporting) {
  ChooseAndPrepare(CreateExportFile());
  SendWebUIMessage("importSafariExport", SelectEverything());
  ASSERT_TRUE(web_ui().call_data().empty());

  web_ui().HandleReceivedMessage("cancelSafariExport", base::ListValue());

  EXPECT_TRUE(calls_.cancelled);
  EXPECT_FALSE(client());
  EXPECT_TRUE(TakeRejection());
}

// Same as above, when the import is abandoned to select another file.
TEST_F(ImportDataHandlerSafariExportTest, ChooseAnotherFileWhileImporting) {
  ChooseAndPrepare(CreateExportFile());
  SendWebUIMessage("importSafariExport", SelectEverything());
  ASSERT_TRUE(web_ui().call_data().empty());

  SendWebUIMessage("chooseSafariExportFile");

  EXPECT_TRUE(calls_.cancelled);
  EXPECT_TRUE(TakeRejection());
  EXPECT_EQ(dialog_state_.open_count, 2);
}

// Tests that a file selected after the import was abandoned is not read.
TEST_F(ImportDataHandlerSafariExportTest, CancelWhileSelectingTheFile) {
  SendWebUIMessage("chooseSafariExportFile");
  ASSERT_TRUE(dialog_state_.open_dialog);

  web_ui().HandleReceivedMessage("cancelSafariExport", base::ListValue());
  EXPECT_EQ(TakeResolvedStatus(), "canceled");

  dialog_state_.open_dialog->Accept(CreateExportFile());

  EXPECT_FALSE(client());
  EXPECT_TRUE(web_ui().call_data().empty());
}

// Tests that the page is not called once it can no longer be.
TEST_F(ImportDataHandlerSafariExportTest, AbandonsTheImportWhenPageIsGone) {
  SendWebUIMessage("chooseSafariExportFile");
  ASSERT_TRUE(dialog_state_.open_dialog);
  dialog_state_.open_dialog->Accept(CreateExportFile());
  ASSERT_TRUE(client());

  handler_->DisallowJavascript();

  EXPECT_TRUE(calls_.cancelled);
  EXPECT_FALSE(client());
  EXPECT_TRUE(web_ui().call_data().empty());
}

// Same as above, while data is being imported.
TEST_F(ImportDataHandlerSafariExportTest,
       AbandonsTheImportWhenPageIsGoneWhileImporting) {
  ChooseAndPrepare(CreateExportFile());
  SendWebUIMessage("importSafariExport", SelectEverything());

  handler_->DisallowJavascript();

  EXPECT_TRUE(calls_.cancelled);
  EXPECT_FALSE(client());
  EXPECT_TRUE(web_ui().call_data().empty());
}

TEST_F(ImportDataHandlerSafariExportTest, DeletesTheImportedFile) {
  const base::FilePath path = CreateExportFile();
  ChooseAndPrepare(path);
  SendWebUIMessage("importSafariExport", SelectEverything());
  ReportDataImported();
  ASSERT_TRUE(TakeResolvedValue());

  SendWebUIMessage("deleteSafariExportFile");
  // The file is deleted off the UI thread.
  ASSERT_TRUE(
      base::test::RunUntil([&]() { return !web_ui().call_data().empty(); }));

  const base::Value* value = TakeResolvedValue();
  ASSERT_TRUE(value);
  EXPECT_EQ(*value, base::Value(true));
  EXPECT_FALSE(base::PathExists(path));

  // The file is only deleted once.
  SendWebUIMessage("deleteSafariExportFile");
  value = TakeResolvedValue();
  ASSERT_TRUE(value);
  EXPECT_EQ(*value, base::Value(false));
}

// Tests that a file is not deleted unless its data was imported.
TEST_F(ImportDataHandlerSafariExportTest, KeepsFileWhichWasNotImported) {
  const base::FilePath path = CreateExportFile();

  // No file was selected.
  SendWebUIMessage("deleteSafariExportFile");
  const base::Value* value = TakeResolvedValue();
  ASSERT_TRUE(value);
  EXPECT_EQ(*value, base::Value(false));

  // The data of the selected file was not imported.
  ChooseAndPrepare(path);
  SendWebUIMessage("deleteSafariExportFile");
  value = TakeResolvedValue();
  ASSERT_TRUE(value);
  EXPECT_EQ(*value, base::Value(false));

  // The data of the selected file is being imported.
  SendWebUIMessage("importSafariExport", SelectEverything());
  SendWebUIMessage("deleteSafariExportFile");
  value = TakeResolvedValue();
  ASSERT_TRUE(value);
  EXPECT_EQ(*value, base::Value(false));

  EXPECT_TRUE(base::PathExists(path));
}

// Tests that the messages about the folders where Safari stores its data are
// ignored unless they are enabled for testing.
TEST_F(ImportDataHandlerSafariExportTest, FolderAccessIgnoredByDefault) {
  SendWebUIMessage("getSafariFolderAccess");
  SendWebUIMessage("chooseSafariFolder", base::ListValue().Append("safari"));

  EXPECT_EQ(dialog_state_.open_count, 0);
  EXPECT_TRUE(web_ui().call_data().empty());
}

// Tests the messages about the folders where Safari stores its data.
class ImportDataHandlerSafariFolderAccessTest
    : public ImportDataHandlerSafariExportTest {
 protected:
  ImportDataHandlerSafariFolderAccessTest() {
    folder_pickers_feature_list_.InitAndEnableFeatureWithParameters(
        features::kSafariMigrationAssistant,
        {{"SafariMigrationAssistantFolderPickersForTesting", "true"}});
  }

  void SetUp() override {
    ImportDataHandlerSafariExportTest::SetUp();

    // The files where Safari stores bookmarks and open tabs.
    safari_dir_ = library_dir().AppendASCII("Safari");
    ASSERT_TRUE(base::CreateDirectory(safari_dir_));
    ASSERT_TRUE(
        base::WriteFile(safari_dir_.AppendASCII("Bookmarks.plist"), "data"));
    container_dir_ = library_dir()
                         .AppendASCII("Containers")
                         .AppendASCII("com.apple.Safari")
                         .AppendASCII("Data")
                         .AppendASCII("Library");
    tabs_dir_ = container_dir_.AppendASCII("Safari");
    ASSERT_TRUE(base::CreateDirectory(tabs_dir_));
    ASSERT_TRUE(
        base::WriteFile(tabs_dir_.AppendASCII("SafariTabs.db"), "data"));
  }

  // Waits for the handler to resolve the callback, and returns the value it
  // resolved it with.
  const base::Value* WaitForResolvedValue() {
    EXPECT_TRUE(
        base::test::RunUntil([&]() { return !web_ui().call_data().empty(); }));
    return TakeResolvedValue();
  }

  base::FilePath BookmarksFile() const {
    return safari_dir_.AppendASCII("Bookmarks.plist");
  }
  base::FilePath OpenTabsFile() const {
    return tabs_dir_.AppendASCII("SafariTabs.db");
  }

  // Makes the file at `path` inaccessible, as if macOS denied access to it, or
  // accessible again.
  void DenyAccess(const base::FilePath& path) {
    ASSERT_TRUE(base::SetPosixFilePermissions(path, 0));
  }
  void GiveAccess(const base::FilePath& path) {
    ASSERT_TRUE(
        base::SetPosixFilePermissions(path, base::FILE_PERMISSION_USER_MASK));
  }

  // Asks for access to `folder`, in which `blocked_file` can't be read, and
  // waits for the dialog to open.
  void OpenDialog(const char* folder, const base::FilePath& blocked_file) {
    DenyAccess(blocked_file);
    SendWebUIMessage("chooseSafariFolder", base::ListValue().Append(folder));
    ASSERT_TRUE(base::test::RunUntil(
        [&]() { return dialog_state_.open_dialog != nullptr; }));
  }

  // Runs the checks which were started off the UI thread, and their replies.
  void RunPendingChecks() {
    base::ThreadPoolInstance::Get()->FlushForTesting();
    base::test::TestFuture<void> replies_run;
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, replies_run.GetCallback());
    ASSERT_TRUE(replies_run.Wait());
  }

  // Waits for the reply to "chooseSafariFolder", which must hold `status` and
  // the folders.
  void ExpectReply(const char* status,
                   const char* bookmarks_state = "readable") {
    const base::Value* value = WaitForResolvedValue();
    ASSERT_TRUE(value);
    EXPECT_EQ(*value, base::DictValue()
                          .Set("status", status)
                          .Set("folders", ExpectedFolders(bookmarks_state)));
  }

  // Returns what the handler reports about the folders, given the `state` of
  // the bookmarks.
  base::ListValue ExpectedFolders(const char* bookmarks_state) {
    return base::ListValue()
        .Append(
            base::DictValue()
                .Set("folder", "safari")
                .Set("path", safari_dir_.AsUTF8Unsafe())
                .Set("dataTypes",
                     base::ListValue()
                         .Append(base::DictValue()
                                     .Set("dataType", "bookmarksAndReadingList")
                                     .Set("state", bookmarks_state))
                         .Append(base::DictValue()
                                     .Set("dataType", "history")
                                     .Set("state", "missing"))))
        .Append(base::DictValue()
                    .Set("folder", "container")
                    .Set("path", container_dir_.AsUTF8Unsafe())
                    .Set("dataTypes", base::ListValue().Append(
                                          base::DictValue()
                                              .Set("dataType", "cookies")
                                              .Set("state", "missing"))))
        .Append(
            base::DictValue()
                .Set("folder", "tabs")
                .Set("path", tabs_dir_.AsUTF8Unsafe())
                .Set("dataTypes", base::ListValue()
                                      .Append(base::DictValue()
                                                  .Set("dataType", "openTabs")
                                                  .Set("state", "readable"))
                                      .Append(base::DictValue()
                                                  .Set("dataType", "cloudTabs")
                                                  .Set("state", "missing"))));
  }

  base::FilePath safari_dir_;
  base::FilePath container_dir_;
  base::FilePath tabs_dir_;

 private:
  base::test::ScopedFeatureList folder_pickers_feature_list_;
};

TEST_F(ImportDataHandlerSafariFolderAccessTest, ReportsFolderAccess) {
  SendWebUIMessage("getSafariFolderAccess");

  const base::Value* value = WaitForResolvedValue();
  ASSERT_TRUE(value);
  EXPECT_EQ(*value, ExpectedFolders("readable"));
}

// Tests that data which exists but can't be read is told apart from data
// which doesn't exist.
TEST_F(ImportDataHandlerSafariFolderAccessTest, ReportsBlockedData) {
  const base::FilePath bookmarks = safari_dir_.AppendASCII("Bookmarks.plist");
  ASSERT_TRUE(base::SetPosixFilePermissions(bookmarks, 0));

  SendWebUIMessage("getSafariFolderAccess");

  const base::Value* value = WaitForResolvedValue();
  ASSERT_TRUE(value);
  EXPECT_EQ(*value, ExpectedFolders("blocked"));
}

// Tests that the dialog opens on the folder to give access to.
TEST_F(ImportDataHandlerSafariFolderAccessTest, OpensDialogOnFolder) {
  const base::FilePath cookies =
      container_dir_.AppendASCII("Cookies").AppendASCII(
          "Cookies.binarycookies");
  ASSERT_TRUE(base::CreateDirectory(cookies.DirName()));
  ASSERT_TRUE(base::WriteFile(cookies, "data"));
  OpenDialog("container", cookies);

  EXPECT_EQ(dialog_state_.open_count, 1);
  EXPECT_EQ(dialog_state_.type, ui::SelectFileDialog::SELECT_FOLDER);
  EXPECT_EQ(dialog_state_.default_path, container_dir_);
  // The callback is pending until a folder is selected.
  EXPECT_TRUE(web_ui().call_data().empty());
}

// Tests that access to the tabs is asked for without the rest of the
// container.
TEST_F(ImportDataHandlerSafariFolderAccessTest, OpensDialogOnTabsFolder) {
  OpenDialog("tabs", OpenTabsFile());
  EXPECT_EQ(dialog_state_.open_count, 1);
  EXPECT_EQ(dialog_state_.default_path, tabs_dir_);

  GiveAccess(OpenTabsFile());
  dialog_state_.open_dialog->Accept(tabs_dir_);
  ExpectReply("selected");
}

// Tests that no dialog is opened when the data can already be read.
TEST_F(ImportDataHandlerSafariFolderAccessTest, OpensNoDialogIfReadable) {
  SendWebUIMessage("chooseSafariFolder", base::ListValue().Append("safari"));

  ExpectReply("notNeeded");
  EXPECT_EQ(dialog_state_.open_count, 0);

  // Data which is blocked in another folder makes no difference.
  DenyAccess(BookmarksFile());
  SendWebUIMessage("chooseSafariFolder", base::ListValue().Append("tabs"));

  ExpectReply("notNeeded", /*bookmarks_state=*/"blocked");
  EXPECT_EQ(dialog_state_.open_count, 0);
}

// Tests that no dialog is opened for a folder which holds no data.
TEST_F(ImportDataHandlerSafariFolderAccessTest, OpensNoDialogIfMissing) {
  SendWebUIMessage("chooseSafariFolder", base::ListValue().Append("container"));

  ExpectReply("notNeeded");
  EXPECT_EQ(dialog_state_.open_count, 0);
}

TEST_F(ImportDataHandlerSafariFolderAccessTest, ReportsAccessAfterSelection) {
  OpenDialog("safari", BookmarksFile());
  GiveAccess(BookmarksFile());
  dialog_state_.open_dialog->Accept(safari_dir_);

  ExpectReply("selected");
}

// Tests that selecting another folder than the one asked for is reported, as
// it doesn't give access to the data.
TEST_F(ImportDataHandlerSafariFolderAccessTest, ReportsWrongFolder) {
  OpenDialog("safari", BookmarksFile());
  dialog_state_.open_dialog->Accept(container_dir_);

  const base::Value* value = WaitForResolvedValue();
  ASSERT_TRUE(value);
  EXPECT_EQ(*value, base::DictValue().Set("status", "wrongFolder"));
}

TEST_F(ImportDataHandlerSafariFolderAccessTest,
       ReportsThatNoFolderWasSelected) {
  OpenDialog("safari", BookmarksFile());
  dialog_state_.open_dialog->Cancel();

  EXPECT_EQ(TakeResolvedStatus(), "canceled");
}

TEST_F(ImportDataHandlerSafariFolderAccessTest, RejectsUnknownFolder) {
  SendWebUIMessage("chooseSafariFolder", base::ListValue().Append("documents"));

  EXPECT_EQ(dialog_state_.open_count, 0);
  EXPECT_TRUE(TakeRejection());
}

// Tests that a second dialog is not opened while a folder is being selected.
TEST_F(ImportDataHandlerSafariFolderAccessTest, OpensOneDialogAtATime) {
  OpenDialog("safari", BookmarksFile());
  ASSERT_EQ(dialog_state_.open_count, 1);

  SendWebUIMessage("chooseSafariFolder", base::ListValue().Append("container"));
  EXPECT_EQ(dialog_state_.open_count, 1);
  EXPECT_EQ(TakeResolvedStatus(), "canceled");

  // The first request is still answered.
  GiveAccess(BookmarksFile());
  dialog_state_.open_dialog->Accept(safari_dir_);
  ExpectReply("selected");
}

// Tests that a folder is not selected while the user selects a file exported by
// Safari, if that dialog was opened while the handler checked whether access to
// the folder is needed.
TEST_F(ImportDataHandlerSafariFolderAccessTest,
       OpensNoDialogIfAnotherOneWasOpened) {
  DenyAccess(BookmarksFile());
  SendWebUIMessage("chooseSafariFolder", base::ListValue().Append("safari"));
  SendWebUIMessage("chooseSafariExportFile");
  ASSERT_EQ(dialog_state_.open_count, 1);

  RunPendingChecks();
  EXPECT_EQ(TakeResolvedStatus(), "canceled");
  EXPECT_EQ(dialog_state_.open_count, 1);
}

// Tests that a second dialog is not opened while the handler checks what can be
// read after the first selection, and that the first request is still answered.
TEST_F(ImportDataHandlerSafariFolderAccessTest,
       OpensNoDialogWhileCheckingSelection) {
  OpenDialog("safari", BookmarksFile());
  GiveAccess(BookmarksFile());
  // The folder is checked off the UI thread.
  dialog_state_.open_dialog->Accept(safari_dir_);
  ASSERT_TRUE(web_ui().call_data().empty());

  SendWebUIMessage("chooseSafariFolder", base::ListValue().Append("container"));
  EXPECT_EQ(dialog_state_.open_count, 1);
  EXPECT_EQ(TakeResolvedStatus(), "canceled");

  ExpectReply("selected");
}

// Tests that the page is not called once it can no longer be.
TEST_F(ImportDataHandlerSafariFolderAccessTest,
       IgnoresSelectionWhenPageIsGone) {
  OpenDialog("safari", BookmarksFile());

  handler_->DisallowJavascript();
  dialog_state_.open_dialog->Accept(safari_dir_);

  EXPECT_TRUE(web_ui().call_data().empty());
}

// Tests that no dialog is opened if the page goes away while the handler checks
// whether access is needed.
TEST_F(ImportDataHandlerSafariFolderAccessTest, OpensNoDialogWhenPageIsGone) {
  DenyAccess(BookmarksFile());
  SendWebUIMessage("chooseSafariFolder", base::ListValue().Append("safari"));
  handler_->DisallowJavascript();

  RunPendingChecks();
  EXPECT_EQ(dialog_state_.open_count, 0);
  EXPECT_TRUE(web_ui().call_data().empty());
}

// Tests that a check made for a page which was reloaded doesn't reply to a
// message from the new page.
TEST_F(ImportDataHandlerSafariFolderAccessTest,
       IgnoresSelectionOfPreviousPage) {
  OpenDialog("safari", BookmarksFile());
  dialog_state_.open_dialog->Accept(safari_dir_);
  handler_->DisallowJavascript();

  // The new page asks for a folder before that selection is checked.
  DenyAccess(OpenTabsFile());
  SendWebUIMessage("chooseSafariFolder", base::ListValue().Append("tabs"));
  RunPendingChecks();

  // The new request is still pending, with its own dialog.
  EXPECT_TRUE(web_ui().call_data().empty());
  EXPECT_EQ(dialog_state_.open_count, 2);
  EXPECT_EQ(dialog_state_.default_path, tabs_dir_);
}

}  // namespace

}  // namespace settings
