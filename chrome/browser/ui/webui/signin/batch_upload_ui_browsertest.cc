// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/signin/batch_upload_ui.h"

#include <memory>
#include <utility>

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/signin/batch_upload/batch_upload.mojom.h"
#include "chrome/common/webui_url_constants.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace {

class StubBatchUploadPage : public batch_upload::mojom::Page {
 public:
  mojo::PendingRemote<batch_upload::mojom::Page> BindAndGetRemote() {
    receiver_.reset();
    return receiver_.BindNewPipeAndPassRemote();
  }

  // batch_upload::mojom::Page:
  void SendBatchUploadData(
      batch_upload::mojom::BatchUploadDataPtr data) override {
    ++received_data_count_;
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  int received_data_count() const { return received_data_count_; }

 private:
  int received_data_count_ = 0;
  mojo::Receiver<batch_upload::mojom::Page> receiver_{this};
};

class BatchUploadUIBrowserTest : public InProcessBrowserTest {
 protected:
  BatchUploadUI* NavigateToBatchUploadAndWaitForInitialHandshake(
      content::WebContents* web_contents) {
    EXPECT_TRUE(content::NavigateToURL(web_contents,
                                       GURL(chrome::kChromeUIBatchUploadURL)));
    BatchUploadUI* batch_upload_ui = BatchUploadUI::GetForTesting(web_contents);
    if (!batch_upload_ui) {
      return nullptr;
    }

    constexpr char kWaitForSampleDataScript[] = R"(
      (async () => {
        await customElements.whenDefined('batch-upload-app');
        const {browserProxyFactory} = await import('./batch_upload.js');
        const app = document.querySelector('batch-upload-app');
        await app.updateComplete;
        const email = app.shadowRoot.querySelector('#email');
        if (email.textContent.trim() === '') {
          await new Promise(resolve => {
            const router = browserProxyFactory.getInstance().callbackRouter;
            const id = router.sendBatchUploadData.addListener(() => {
              router.removeListener(id);
              resolve();
            });
          });
          await app.updateComplete;
        }
        return email.textContent.trim();
      })()
    )";
    EXPECT_EQ("sample@gmail.com",
              content::EvalJs(web_contents, kWaitForSampleDataScript));
    return batch_upload_ui;
  }
};

IN_PROC_BROWSER_TEST_F(BatchUploadUIBrowserTest,
                       DirectNavigationInitializesSampleDataAndShowsDialog) {
  BatchUploadUIConfig config;
  EXPECT_TRUE(config.IsWebUIEnabled(GetProfile()));
  EXPECT_FALSE(config.IsWebUIEnabled(
      GetProfile()->GetPrimaryOTRProfile(/*create_if_needed=*/true)));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  BatchUploadUI* batch_upload_ui =
      NavigateToBatchUploadAndWaitForInitialHandshake(web_contents);
  ASSERT_TRUE(batch_upload_ui);
  EXPECT_TRUE(batch_upload_ui->IsHandlerReadyForTesting());

  EXPECT_EQ(false,
            content::EvalJs(
                web_contents,
                "document.querySelector('batch-upload-app')"
                "    .shadowRoot.querySelector('#batchUploadDialog').hidden;"));
  EXPECT_EQ(false,
            content::EvalJs(
                web_contents,
                "document.querySelector('batch-upload-app')"
                "    .shadowRoot.querySelector('#saveButton').disabled;"));
  EXPECT_EQ("sample@gmail.com",
            content::EvalJs(
                web_contents,
                "document.querySelector('batch-upload-app')"
                "    .shadowRoot.querySelector('#email').textContent.trim();"));
}

IN_PROC_BROWSER_TEST_F(BatchUploadUIBrowserTest,
                       DirectNavigationMovedToNewWindowClosesTabWithoutCrash) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  BatchUploadUI* batch_upload_ui =
      NavigateToBatchUploadAndWaitForInitialHandshake(web_contents);
  ASSERT_TRUE(batch_upload_ui);
  ASSERT_TRUE(batch_upload_ui->IsHandlerReadyForTesting());

  // Keep the original window alive with another tab while moving the
  // chrome://batch-upload tab into a second window.
  ASSERT_TRUE(ui_test_utils::NavigateToURLWithDisposition(
      browser(), GURL(url::kAboutBlankURL),
      ui::mojom::WindowOpenDisposition::kNewBackgroundTab,
      ui_test_utils::BROWSER_TEST_WAIT_FOR_LOAD_STOP));
  ASSERT_EQ(2, browser()->GetTabStripModel()->count());

  BrowserWindowInterface* second_browser = CreateBrowser(GetProfile());
  ASSERT_EQ(1, second_browser->GetTabStripModel()->count());
  std::unique_ptr<tabs::TabModel> moved_tab =
      browser()->GetTabStripModel()->DetachTabAtForInsertion(0);
  second_browser->GetTabStripModel()->AppendTab(std::move(moved_tab),
                                                /*foreground=*/true);
  ASSERT_EQ(2, second_browser->GetTabStripModel()->count());

  // Close the original browser window before interacting with the moved tab.
  CloseBrowserSynchronously(browser());

  // Clicking cancel after the original browser has been destroyed must not
  // dereference the closed window and should close only the moved tab.
  content::WebContentsDestroyedWatcher destroyed_watcher(web_contents);
  content::ExecuteScriptAsync(
      web_contents,
      "document.querySelector('batch-upload-app').$.cancelButton.click();");
  destroyed_watcher.Wait();

  EXPECT_EQ(1, second_browser->GetTabStripModel()->count());
}

IN_PROC_BROWSER_TEST_F(BatchUploadUIBrowserTest,
                       DuplicateFactoryCallsIgnoredAndClearDisconnectsFactory) {
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  // Wait for the page's initial PageHandlerFactory handshake to complete so it
  // does not race with the explicit `BindInterface()` call below.
  BatchUploadUI* batch_upload_ui =
      NavigateToBatchUploadAndWaitForInitialHandshake(web_contents);
  ASSERT_TRUE(batch_upload_ui);
  ASSERT_TRUE(batch_upload_ui->IsHandlerReadyForTesting());

  mojo::Remote<batch_upload::mojom::PageHandlerFactory> factory;
  batch_upload_ui->BindInterface(factory.BindNewPipeAndPassReceiver());

  // A repeated CreateBatchUploadHandler request while a handler already exists
  // must be ignored safely.
  StubBatchUploadPage duplicate_page;
  mojo::Remote<batch_upload::mojom::PageHandler> duplicate_handler;
  factory->CreateBatchUploadHandler(
      duplicate_page.BindAndGetRemote(),
      duplicate_handler.BindNewPipeAndPassReceiver());
  factory.FlushForTesting();
  duplicate_handler.FlushForTesting();
  duplicate_page.FlushForTesting();
  EXPECT_TRUE(batch_upload_ui->IsHandlerReadyForTesting());
  EXPECT_FALSE(duplicate_handler.is_connected());
  EXPECT_EQ(0, duplicate_page.received_data_count());

  // Clear() tears down the handler and disconnects the factory receiver so late
  // calls on the bound factory pipe are dropped.
  batch_upload_ui->Clear();
  EXPECT_FALSE(batch_upload_ui->IsHandlerReadyForTesting());

  StubBatchUploadPage post_clear_page;
  mojo::Remote<batch_upload::mojom::PageHandler> post_clear_handler;
  factory->CreateBatchUploadHandler(
      post_clear_page.BindAndGetRemote(),
      post_clear_handler.BindNewPipeAndPassReceiver());
  factory.FlushForTesting();
  post_clear_handler.FlushForTesting();
  post_clear_page.FlushForTesting();
  EXPECT_FALSE(batch_upload_ui->IsHandlerReadyForTesting());
  EXPECT_FALSE(factory.is_connected());
  EXPECT_FALSE(post_clear_handler.is_connected());
  EXPECT_EQ(0, post_clear_page.received_data_count());
}

}  // namespace
