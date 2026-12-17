// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_composebox_handler.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/unguessable_token.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_tasks/contextual_tasks_ui.h"
#include "chrome/browser/tab_list/mock_tab_list_interface.h"
#include "chrome/browser/tab_list/tab_list_interface.h"
#include "chrome/browser/ui/browser_window/test/mock_browser_window_interface.h"
#include "chrome/browser/ui/lens/lens_overlay_gen204_controller.h"
#include "chrome/browser/ui/lens/lens_query_flow_router.h"
#include "chrome/browser/ui/lens/lens_search_controller.h"
#include "chrome/browser/ui/webui/searchbox/searchbox_test_utils.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/contextual_search/contextual_search_types.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/tabs/public/mock_tab_interface.h"
#include "components/variations/scoped_variations_ids_provider.h"
#include "content/public/test/test_web_ui.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"
#include "ui/base/unowned_user_data/unowned_user_data_host.h"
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

using testing::_;
using testing::NiceMock;
using testing::Return;
using testing::ReturnRef;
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

class MockLensQueryFlowRouter : public lens::LensQueryFlowRouter {
 public:
  explicit MockLensQueryFlowRouter(LensSearchController* controller)
      : lens::LensQueryFlowRouter(controller) {}
  ~MockLensQueryFlowRouter() override = default;

  MOCK_METHOD(std::optional<base::UnguessableToken>,
              overlay_tab_context_file_token,
              (),
              (const, override));
};

class FakeLensSearchController : public LensSearchController {
 public:
  explicit FakeLensSearchController(tabs::TabInterface* tab)
      : LensSearchController(tab) {}
  ~FakeLensSearchController() override = default;

  MockLensQueryFlowRouter* CreateMockQueryRouter() {
    auto router = std::make_unique<NiceMock<MockLensQueryFlowRouter>>(this);
    MockLensQueryFlowRouter* ptr = router.get();
    query_router_ = std::move(router);
    return ptr;
  }

  lens::LensQueryFlowRouter* query_router() override {
    return query_router_.get();
  }

  lens::LensOverlayGen204Controller* gen204_controller() override {
    return &gen204_controller_;
  }

  bool IsShowingUI() override { return false; }

  void OpenLensOverlay(lens::LensOverlayInvocationSource invocation_source,
                       bool should_show_csb) override {}

  void SetThumbnailCreatedCallback(
      base::RepeatingCallback<void(const std::string&)> callback) override {
    thumbnail_created_callback_ = std::move(callback);
  }

  const base::RepeatingCallback<void(const std::string&)>&
  thumbnail_created_callback() const {
    return thumbnail_created_callback_;
  }

 private:
  // Declared before `query_router_` because `~LensQueryFlowRouter()` calls
  // `gen204_controller()->OnQueryFlowEnd()`.
  lens::LensOverlayGen204Controller gen204_controller_;
  std::unique_ptr<lens::LensQueryFlowRouter> query_router_;
  base::RepeatingCallback<void(const std::string&)> thumbnail_created_callback_;
};

class TestContextualTasksComposeboxHandler
    : public ContextualTasksComposeboxHandler {
 public:
  using ContextualTasksComposeboxHandler::ContextualTasksComposeboxHandler;
  using ContextualTasksComposeboxHandler::GetLensOverlayToken;
  using ContextualTasksComposeboxHandler::GetLensSearchController;
  using ContextualTasksComposeboxHandler::ShouldForceAllowTabSuggestion;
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

    handler_ = std::make_unique<TestContextualTasksComposeboxHandler>(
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
    tab_list_registration_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  void AttachBrowser() {
    ON_CALL(mock_browser_, GetUnownedUserDataHost())
        .WillByDefault(ReturnRef(browser_user_data_host_));
    ON_CALL(*mock_ui_, GetBrowser()).WillByDefault(Return(&mock_browser_));
  }

  void AttachBrowserWithTabList() {
    AttachBrowser();
    tab_list_registration_.emplace(browser_user_data_host_, mock_tab_list_);
  }

  void ConfigureMockTab(tabs::MockTabInterface& tab,
                        ui::UnownedUserDataHost& host) {
    ON_CALL(tab, GetUnownedUserDataHost()).WillByDefault(ReturnRef(host));
    ON_CALL(tab, GetContents()).WillByDefault(Return(web_contents()));
  }

  // Triggers an initial thumbnail on the active tab and verifies the emitted
  // file context token and upload status match.
  void SeedVisualSelection(const std::string& thumbnail_data) {
    base::UnguessableToken added_token;
    EXPECT_CALL(mock_searchbox_page_, AddFileContext(_, _))
        .WillOnce([&](const base::UnguessableToken& token,
                      searchbox::mojom::SelectedFileInfoPtr file_info) {
          added_token = token;
          ASSERT_TRUE(file_info);
          EXPECT_EQ(file_info->image_data_url, thumbnail_data);
        });
    EXPECT_CALL(
        mock_searchbox_page_,
        OnContextualInputStatusChanged(
            _, contextual_search::ContextUploadStatus::kUploadSuccessful, _))
        .WillOnce(
            [&](const base::UnguessableToken& token,
                contextual_search::ContextUploadStatus,
                std::optional<contextual_search::ContextUploadErrorType>) {
              EXPECT_EQ(token, added_token);
            });
    handler_->OnLensThumbnailCreated(thumbnail_data);
    mock_searchbox_page_.FlushForTesting();
    testing::Mock::VerifyAndClearExpectations(&mock_searchbox_page_);
    ASSERT_FALSE(added_token.is_empty());
    EXPECT_TRUE(handler_->HasUnsubmittedQuery());
  }

#if BUILDFLAG(IS_CHROMEOS)
  ash::NetworkHandlerTestHelper network_handler_test_helper_;
#endif  // BUILDFLAG(IS_CHROMEOS)
  variations::test::ScopedVariationsIdsProvider scoped_variations_ids_provider_{
      variations::VariationsIdsProvider::Mode::kUseSignedInState};
  ui::UnownedUserDataHost browser_user_data_host_;
  NiceMock<MockBrowserWindowInterface> mock_browser_;
  NiceMock<MockTabListInterface> mock_tab_list_;
  std::optional<ui::ScopedUnownedUserData<TabListInterface>>
      tab_list_registration_;
  content::TestWebUI web_ui_;
  NiceMock<MockSearchboxPage> mock_searchbox_page_;
  std::unique_ptr<NiceMock<MockContextualTasksUI>> mock_ui_;
  std::unique_ptr<TestContextualTasksComposeboxHandler> handler_;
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

TEST_F(ContextualTasksComposeboxHandlerUnitTest,
       GetLensSearchControllerReturnsNullWhenBrowserIsNull) {
  ON_CALL(*mock_ui_, GetBrowser()).WillByDefault(Return(nullptr));
  EXPECT_EQ(handler_->GetLensSearchController(), nullptr);
}

TEST_F(ContextualTasksComposeboxHandlerUnitTest,
       GetLensSearchControllerReturnsNullWhenTabListIsNull) {
  AttachBrowser();
  EXPECT_EQ(handler_->GetLensSearchController(), nullptr);
}

TEST_F(ContextualTasksComposeboxHandlerUnitTest,
       ShouldForceAllowTabSuggestionReturnsFalseWhenTabListIsNull) {
  AttachBrowser();
  EXPECT_FALSE(handler_->ShouldForceAllowTabSuggestion(/*tab_id=*/1));
}

TEST_F(ContextualTasksComposeboxHandlerUnitTest,
       GetLensSearchControllerReturnsNullWhenActiveTabIsNull) {
  AttachBrowserWithTabList();
  ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(nullptr));
  EXPECT_EQ(handler_->GetLensSearchController(), nullptr);
}

TEST_F(ContextualTasksComposeboxHandlerUnitTest,
       GetLensSearchControllerFollowsActiveTabSwitch) {
  AttachBrowserWithTabList();

  tabs::MockTabInterface tab_with_lens;
  ui::UnownedUserDataHost tab_with_lens_host;
  ConfigureMockTab(tab_with_lens, tab_with_lens_host);
  FakeLensSearchController lens_controller(&tab_with_lens);

  tabs::MockTabInterface tab_without_lens;
  ui::UnownedUserDataHost tab_without_lens_host;
  ConfigureMockTab(tab_without_lens, tab_without_lens_host);

  ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(&tab_with_lens));
  EXPECT_EQ(handler_->GetLensSearchController(), &lens_controller);

  ON_CALL(mock_tab_list_, GetActiveTab())
      .WillByDefault(Return(&tab_without_lens));
  EXPECT_EQ(handler_->GetLensSearchController(), nullptr);
}

TEST_F(ContextualTasksComposeboxHandlerUnitTest,
       OnLensThumbnailCreatedNoOpsWhenActiveTabIsNullAndEmpty) {
  AttachBrowserWithTabList();
  ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(nullptr));

  EXPECT_CALL(mock_searchbox_page_, AddFileContext(_, _)).Times(0);
  EXPECT_CALL(mock_searchbox_page_, OnContextualInputStatusChanged(_, _, _))
      .Times(0);

  handler_->OnLensThumbnailCreated("data:image/png;base64,DATA");
  mock_searchbox_page_.FlushForTesting();
  EXPECT_FALSE(handler_->HasUnsubmittedQuery());
}

TEST_F(ContextualTasksComposeboxHandlerUnitTest,
       OnLensThumbnailCreatedPreservesSelectionWhenActiveTabIsNull) {
  AttachBrowserWithTabList();

  tabs::MockTabInterface tab_a;
  ui::UnownedUserDataHost tab_a_host;
  ConfigureMockTab(tab_a, tab_a_host);
  FakeLensSearchController controller_a(&tab_a);
  MockLensQueryFlowRouter* router_a = controller_a.CreateMockQueryRouter();
  const base::UnguessableToken overlay_token = base::UnguessableToken::Create();
  ON_CALL(*router_a, overlay_tab_context_file_token())
      .WillByDefault(Return(overlay_token));

  ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(&tab_a));
  SeedVisualSelection("data:image/png;base64,INITIAL");

  ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(nullptr));
  EXPECT_CALL(mock_searchbox_page_, AddFileContext(_, _)).Times(0);
  EXPECT_CALL(mock_searchbox_page_, OnContextualInputStatusChanged(_, _, _))
      .Times(0);
  handler_->OnLensThumbnailCreated("data:image/png;base64,LATE");
  mock_searchbox_page_.FlushForTesting();
  EXPECT_EQ(handler_->GetLensOverlayToken(), overlay_token);
}

TEST_F(ContextualTasksComposeboxHandlerUnitTest,
       OnLensThumbnailCreatedPreservesSelectionOnTabSwitchWithNullQueryRouter) {
  AttachBrowserWithTabList();

  tabs::MockTabInterface tab_a;
  ui::UnownedUserDataHost tab_a_host;
  ConfigureMockTab(tab_a, tab_a_host);
  FakeLensSearchController controller_a(&tab_a);
  MockLensQueryFlowRouter* router_a = controller_a.CreateMockQueryRouter();
  const base::UnguessableToken overlay_token = base::UnguessableToken::Create();
  ON_CALL(*router_a, overlay_tab_context_file_token())
      .WillByDefault(Return(overlay_token));

  tabs::MockTabInterface tab_b;
  ui::UnownedUserDataHost tab_b_host;
  ConfigureMockTab(tab_b, tab_b_host);
  FakeLensSearchController controller_b(&tab_b);

  ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(&tab_a));
  SeedVisualSelection("data:image/png;base64,INITIAL");

  // Switch to a tab whose LensSearchController has no query router and verify
  // a late thumbnail callback does not crash or replace the existing selection.
  ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(&tab_b));
  EXPECT_CALL(mock_searchbox_page_, AddFileContext(_, _)).Times(0);
  EXPECT_CALL(mock_searchbox_page_, OnContextualInputStatusChanged(_, _, _))
      .Times(0);
  handler_->OnLensThumbnailCreated("data:image/png;base64,LATE");
  mock_searchbox_page_.FlushForTesting();
  EXPECT_EQ(handler_->GetLensOverlayToken(), overlay_token);
}

TEST_F(ContextualTasksComposeboxHandlerUnitTest,
       OnLensThumbnailCreatedPreservesSelectionWhenOverlayTokenIsMissing) {
  AttachBrowserWithTabList();

  tabs::MockTabInterface tab;
  ui::UnownedUserDataHost tab_host;
  ConfigureMockTab(tab, tab_host);
  FakeLensSearchController controller(&tab);
  MockLensQueryFlowRouter* router = controller.CreateMockQueryRouter();
  const base::UnguessableToken overlay_token = base::UnguessableToken::Create();
  ON_CALL(*router, overlay_tab_context_file_token())
      .WillByDefault(Return(overlay_token));

  ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(&tab));
  SeedVisualSelection("data:image/png;base64,INITIAL");

  ON_CALL(*router, overlay_tab_context_file_token())
      .WillByDefault(Return(std::nullopt));
  EXPECT_CALL(mock_searchbox_page_, AddFileContext(_, _)).Times(0);
  EXPECT_CALL(mock_searchbox_page_, OnContextualInputStatusChanged(_, _, _))
      .Times(0);

  handler_->OnLensThumbnailCreated("data:image/png;base64,LATE");
  mock_searchbox_page_.FlushForTesting();
  EXPECT_EQ(handler_->GetLensOverlayToken(), overlay_token);
}

TEST_F(ContextualTasksComposeboxHandlerUnitTest,
       OnLensThumbnailCreatedForControllerValidatesOriginatingTab) {
  AttachBrowserWithTabList();

  tabs::MockTabInterface tab_a;
  ui::UnownedUserDataHost tab_a_host;
  ConfigureMockTab(tab_a, tab_a_host);
  auto controller_a = std::make_unique<FakeLensSearchController>(&tab_a);
  MockLensQueryFlowRouter* router_a = controller_a->CreateMockQueryRouter();
  const base::UnguessableToken token_a = base::UnguessableToken::Create();
  ON_CALL(*router_a, overlay_tab_context_file_token())
      .WillByDefault(Return(token_a));

  tabs::MockTabInterface tab_b;
  ui::UnownedUserDataHost tab_b_host;
  ConfigureMockTab(tab_b, tab_b_host);
  FakeLensSearchController controller_b(&tab_b);
  MockLensQueryFlowRouter* router_b = controller_b.CreateMockQueryRouter();
  const base::UnguessableToken token_b = base::UnguessableToken::Create();
  ON_CALL(*router_b, overlay_tab_context_file_token())
      .WillByDefault(Return(token_b));

  // Bind thumbnail callbacks through HandleLensButtonClick() on tab A and
  // tab B.
  ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(&tab_a));
  handler_->HandleLensButtonClick();
  auto callback_a = controller_a->thumbnail_created_callback();
  ASSERT_TRUE(callback_a);

  ON_CALL(mock_tab_list_, GetActiveTab()).WillByDefault(Return(&tab_b));
  handler_->HandleLensButtonClick();
  auto callback_b = controller_b.thumbnail_created_callback();
  ASSERT_TRUE(callback_b);

  // Establish an active visual selection on tab B through its bound callback.
  EXPECT_CALL(mock_searchbox_page_, AddFileContext(_, _)).Times(1);
  EXPECT_CALL(
      mock_searchbox_page_,
      OnContextualInputStatusChanged(
          _, contextual_search::ContextUploadStatus::kUploadSuccessful, _))
      .Times(1);
  callback_b.Run("data:image/png;base64,TAB_B");
  mock_searchbox_page_.FlushForTesting();
  testing::Mock::VerifyAndClearExpectations(&mock_searchbox_page_);

  // A late callback from backgrounded tab A must not pair tab A's thumbnail
  // with tab B's active overlay token.
  base::WeakPtr<LensSearchController> weak_a = controller_a->GetWeakPtr();
  EXPECT_CALL(mock_searchbox_page_, AddFileContext(_, _)).Times(0);
  EXPECT_CALL(mock_searchbox_page_, OnContextualInputStatusChanged(_, _, _))
      .Times(0);
  callback_a.Run("data:image/png;base64,TAB_A");
  mock_searchbox_page_.FlushForTesting();

  // A late callback after the originating controller is destroyed must also be
  // ignored cleanly.
  controller_a.reset();
  EXPECT_FALSE(weak_a);
  callback_a.Run("data:image/png;base64,TAB_A_DEAD");
  mock_searchbox_page_.FlushForTesting();

  EXPECT_EQ(handler_->GetLensOverlayToken(), token_b);
}

}  // namespace
}  // namespace contextual_tasks
