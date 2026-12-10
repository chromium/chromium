// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_composebox_handler.h"

#include <memory>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/lens/lens_features.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/test/test_web_ui.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/shell_dialogs/fake_select_file_dialog.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "ui/shell_dialogs/select_file_dialog_factory.h"
#include "ui/shell_dialogs/select_file_policy.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "chromeos/ash/components/network/network_handler_test_helper.h"
#endif  // BUILDFLAG(IS_CHROMEOS)

namespace contextual_tasks {
namespace {

using testing::NiceMock;
using testing::Return;
using testing::ReturnRefOfCopy;

class MockContextualTasksUI : public ContextualTasksUI {
 public:
  explicit MockContextualTasksUI(content::WebUI* web_ui)
      : ContextualTasksUI(web_ui) {}
  ~MockContextualTasksUI() override = default;

  MOCK_METHOD(content::WebContents*, GetWebUIWebContents, (), (override));
  MOCK_METHOD(BrowserWindowInterface*, GetBrowser, (), (override));
  MOCK_METHOD(const GURL&, GetInnerFrameUrl, (), (const, override));
  MOCK_METHOD(const std::vector<int32_t>&, GetRestoredTabIds, (), (override));
};

class NullSelectFileDialogFactory : public ui::SelectFileDialogFactory {
 public:
  ui::SelectFileDialog* Create(
      ui::SelectFileDialog::Listener* listener,
      std::unique_ptr<ui::SelectFilePolicy> policy) override {
    ++create_calls_;
    return nullptr;
  }

  int create_calls() const { return create_calls_; }

 private:
  int create_calls_ = 0;
};

class ContextualTasksComposeboxHandlerUnitTest
    : public ChromeRenderViewHostTestHarness {
 public:
  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();

    web_ui_.set_web_contents(web_contents());
    mock_ui_ = std::make_unique<NiceMock<MockContextualTasksUI>>(&web_ui_);
    ON_CALL(*mock_ui_, GetWebUIWebContents())
        .WillByDefault(Return(web_contents()));
    ON_CALL(*mock_ui_, GetBrowser()).WillByDefault(Return(nullptr));
    ON_CALL(*mock_ui_, GetInnerFrameUrl())
        .WillByDefault(ReturnRefOfCopy(GURL()));
    ON_CALL(*mock_ui_, GetRestoredTabIds())
        .WillByDefault(ReturnRefOfCopy(std::vector<int32_t>()));

    handler_ = std::make_unique<ContextualTasksComposeboxHandler>(
        mock_ui_.get(), profile(), web_contents(),
        mojo::PendingReceiver<composebox::mojom::PageHandler>(),
        mojo::PendingReceiver<searchbox::mojom::PageHandler>(),
        mock_searchbox_page_.BindAndGetRemote(),
        base::BindRepeating(
            []() -> contextual_search::ContextualSearchSessionHandle* {
              return nullptr;
            }),
        base::DoNothing(),
        base::BindRepeating(
            []() -> std::unique_ptr<contextual_search::InputStateModel> {
              return nullptr;
            }));
    mock_searchbox_page_.FlushForTesting();
  }

  void TearDown() override {
    handler_.reset();
    mock_ui_.reset();
    web_ui_.set_web_contents(nullptr);
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
#if BUILDFLAG(IS_CHROMEOS)
  ash::NetworkHandlerTestHelper network_handler_test_helper_;
#endif  // BUILDFLAG(IS_CHROMEOS)
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  content::TestWebUI web_ui_;
  NiceMock<MockSearchboxPage> mock_searchbox_page_;
  std::unique_ptr<NiceMock<MockContextualTasksUI>> mock_ui_;
  std::unique_ptr<ContextualTasksComposeboxHandler> handler_;
};

TEST_F(ContextualTasksComposeboxHandlerUnitTest,
       DestructionWhileSelectFileDialogActiveNotifiesDialog) {
  ui::FakeSelectFileDialog::ScopedFactory dialog_factory;
  dialog_factory.SetOpenCallback(base::DoNothing());

  handler_->HandleFileUpload(/*is_image=*/true);

  // Hold a reference to simulate an asynchronous dialog outliving the handler.
  scoped_refptr<ui::FakeSelectFileDialog> dialog =
      dialog_factory.GetLastDialog();
  ASSERT_NE(dialog, nullptr);
  EXPECT_EQ(dialog->listener(), handler_.get());

  // The caller URL passed to SelectFile must remain live after HandleFileUpload
  // returns.
  ASSERT_NE(dialog->caller(), nullptr);
  EXPECT_TRUE(dialog->caller()->is_valid());
  EXPECT_EQ(*dialog->caller(),
            GURL(lens::features::GetLensComposeboxEndpointUrl()));

  handler_.reset();
  EXPECT_EQ(dialog->listener(), nullptr);

  // Late dialog callbacks after handler destruction must be safe no-ops.
  EXPECT_FALSE(dialog->CallFileSelected(
      base::FilePath(FILE_PATH_LITERAL("example.png")), "png"));
  dialog->CallMultiFilesSelected(
      {base::FilePath(FILE_PATH_LITERAL("example.pdf"))});
  dialog->CallFileSelectionCanceled();
}

TEST_F(ContextualTasksComposeboxHandlerUnitTest,
       HandleFileUploadIgnoresReentrantCallAndDetachesOnCompletion) {
  int open_count = 0;
  ui::FakeSelectFileDialog::ScopedFactory dialog_factory;
  dialog_factory.SetOpenCallback(
      base::BindRepeating([](int* count) { ++(*count); }, &open_count));

  handler_->HandleFileUpload(/*is_image=*/false);
  scoped_refptr<ui::FakeSelectFileDialog> first_dialog =
      dialog_factory.GetLastDialog();
  ASSERT_NE(first_dialog, nullptr);
  EXPECT_EQ(open_count, 1);

  // A second request while the first dialog is active must be ignored.
  handler_->HandleFileUpload(/*is_image=*/true);
  EXPECT_EQ(open_count, 1);
  EXPECT_EQ(dialog_factory.GetLastDialog(), first_dialog.get());

  // Canceling detaches the listener so a lingering dialog reference cannot
  // invoke callbacks after teardown, and allows opening a new dialog.
  first_dialog->CallFileSelectionCanceled();
  EXPECT_EQ(first_dialog->listener(), nullptr);

  handler_->HandleFileUpload(/*is_image=*/false);
  scoped_refptr<ui::FakeSelectFileDialog> second_dialog =
      dialog_factory.GetLastDialog();
  ASSERT_NE(second_dialog, nullptr);
  EXPECT_NE(second_dialog.get(), first_dialog.get());
  EXPECT_EQ(open_count, 2);

  // Completing file selection also detaches the listener.
  second_dialog->CallMultiFilesSelected({});
  EXPECT_EQ(second_dialog->listener(), nullptr);
}

TEST_F(ContextualTasksComposeboxHandlerUnitTest,
       HandleFileUploadHandlesNullDialogCreation) {
  auto null_factory = std::make_unique<NullSelectFileDialogFactory>();
  NullSelectFileDialogFactory* factory_ptr = null_factory.get();
  ui::ScopedSetSelectFileDialogFactory scoped_factory(std::move(null_factory));

  handler_->HandleFileUpload(/*is_image=*/false);
  EXPECT_EQ(factory_ptr->create_calls(), 1);

  // Calling HandleFileUpload again must still attempt dialog creation rather
  // than treating a null dialog as active.
  handler_->HandleFileUpload(/*is_image=*/true);
  EXPECT_EQ(factory_ptr->create_calls(), 2);
}

}  // namespace
}  // namespace contextual_tasks
