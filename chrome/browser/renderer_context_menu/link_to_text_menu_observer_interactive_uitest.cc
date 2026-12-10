// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/renderer_context_menu/link_to_text_menu_observer.h"

#include "base/strings/utf_string_conversions.h"
#include "base/test/metrics/histogram_tester.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/enterprise/data_controls/desktop_data_controls_dialog_test_helper.h"
#include "chrome/browser/extensions/extension_browsertest.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/renderer_context_menu/mock_render_view_context_menu.h"
#include "chrome/browser/ui/browser_window/public/browser_window_features.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/toasts/toast_controller.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/in_process_browser_test.h"
#include "chrome/test/base/ui_test_utils.h"
#include "components/enterprise/data_controls/core/browser/test_utils.h"
#include "components/shared_highlighting/core/common/shared_highlighting_features.h"
#include "components/shared_highlighting/core/common/shared_highlighting_metrics.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "extensions/browser/process_manager.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "net/dns/mock_host_resolver.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/mojom/annotation/annotation.mojom-shared.h"
#include "third_party/blink/public/mojom/annotation/annotation.mojom-test-utils.h"
#include "third_party/blink/public/mojom/link_to_text/link_to_text.mojom-test-utils.h"
#include "ui/base/clipboard/clipboard.h"
#include "ui/base/clipboard/test/clipboard_test_util.h"

class MockLinkToTextMenuObserver : public LinkToTextMenuObserver {
 public:
  static std::unique_ptr<MockLinkToTextMenuObserver> Create(
      RenderViewContextMenuProxy* proxy,
      content::GlobalRenderFrameHostId render_frame_host_id,
      ToastController* toast_controller) {
    // WebContents can be null in tests.
    content::WebContents* web_contents = proxy->GetWebContents();
    if (web_contents && extensions::ProcessManager::Get(
                            proxy->GetWebContents()->GetBrowserContext())
                            ->GetExtensionForWebContents(web_contents)) {
      // Do not show menu item for extensions, such as the PDF viewer.
      return nullptr;
    }

    return base::WrapUnique(new MockLinkToTextMenuObserver(
        proxy, render_frame_host_id, toast_controller));
  }
  MockLinkToTextMenuObserver(
      RenderViewContextMenuProxy* proxy,
      content::GlobalRenderFrameHostId render_frame_host_id,
      ToastController* toast_controller)
      : LinkToTextMenuObserver(proxy, render_frame_host_id, toast_controller) {}

  void SetGenerationResults(
      std::string selector,
      shared_highlighting::LinkGenerationError error,
      shared_highlighting::LinkGenerationReadyStatus ready_status) {
    selector_ = selector;
    error_ = error;
    ready_status_ = ready_status;
  }

  void SetReshareSelector(std::string selectors) {
    reshare_selectors_.push_back(selectors);
  }

  // Makes ReshareLink() request the selectors from the renderer, as in
  // production, instead of using the ones given to SetReshareSelector().
  void UseRealReshareLink() { use_real_reshare_link_ = true; }

  // Returns once the reply to a request made by the real ReshareLink() has
  // been handled.
  void FlushRemoteForTesting() { GetRemote().FlushForTesting(); }

 private:
  std::string selector_;
  shared_highlighting::LinkGenerationError error_;
  shared_highlighting::LinkGenerationReadyStatus ready_status_;

  std::vector<std::string> reshare_selectors_;
  bool use_real_reshare_link_ = false;

  void StartLinkGenerationRequestWithTimeout() override {
    OnRequestLinkGenerationCompleted(selector_, error_, ready_status_);
  }

  void ReshareLink() override {
    if (use_real_reshare_link_) {
      LinkToTextMenuObserver::ReshareLink();
      return;
    }
    OnGetExistingSelectorsComplete(reshare_selectors_);
  }
};

class MockAnnotationAgentContainer
    : public blink::mojom::AnnotationAgentContainerInterceptorForTesting {
 public:
  MockAnnotationAgentContainer() : receiver_(this) {}

  // Creates and returns a MockAnnotationAgentContainer instance and installs a
  // binder to the new instance in `rfh`'s InterfaceProvider (overwriting the
  // previous binder).
  static std::unique_ptr<MockAnnotationAgentContainer>
  InstallMockAnnotationAgentContainer(content::RenderFrameHost* rfh) {
    service_manager::InterfaceProvider::TestApi test_api(
        rfh->GetRemoteInterfaces());
    auto mock = std::make_unique<MockAnnotationAgentContainer>();
    test_api.SetBinderForName(
        blink::mojom::AnnotationAgentContainer::Name_,
        base::BindRepeating(&MockAnnotationAgentContainer::Bind,
                            base::Unretained(mock.get())));
    return mock;
  }

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.Bind(
        mojo::PendingReceiver<blink::mojom::AnnotationAgentContainer>(
            std::move(handle)));
  }

  void FlushForTesting() { receiver_.FlushForTesting(); }

  // blink::mojom::AnnotationAgentContainer overrides
  MOCK_METHOD(void, RemoveAgentsOfType, (blink::mojom::AnnotationType));

  // blink::mojom::AnnotationAgentContainerInterceptorForTesting overrides
  blink::mojom::AnnotationAgentContainer* GetForwardingInterface() override {
    NOTREACHED();
  }

 private:
  mojo::Receiver<blink::mojom::AnnotationAgentContainer> receiver_;
};

namespace {

// Replaces the TextFragmentReceiver of a frame with one that reports
// `selectors` as the frame's existing highlights.
class FakeTextFragmentReceiver
    : public blink::mojom::TextFragmentReceiverInterceptorForTesting {
 public:
  FakeTextFragmentReceiver(content::RenderFrameHost* rfh,
                           std::vector<std::string> selectors)
      : selectors_(std::move(selectors)) {
    service_manager::InterfaceProvider::TestApi test_api(
        rfh->GetRemoteInterfaces());
    test_api.SetBinderForName(
        blink::mojom::TextFragmentReceiver::Name_,
        base::BindRepeating(&FakeTextFragmentReceiver::Bind,
                            base::Unretained(this)));
  }

  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.reset();
    receiver_.Bind(mojo::PendingReceiver<blink::mojom::TextFragmentReceiver>(
        std::move(handle)));
  }

  // blink::mojom::TextFragmentReceiverInterceptorForTesting:
  blink::mojom::TextFragmentReceiver* GetForwardingInterface() override {
    NOTREACHED();
  }
  void GetExistingSelectors(GetExistingSelectorsCallback callback) override {
    std::move(callback).Run(selectors_);
  }

 private:
  const std::vector<std::string> selectors_;
  mojo::Receiver<blink::mojom::TextFragmentReceiver> receiver_{this};
};

class LinkToTextMenuObserverTest : public extensions::ExtensionBrowserTest {
 public:
  LinkToTextMenuObserverTest() = default;

  void SetUpOnMainThread() override {
    extensions::ExtensionBrowserTest::SetUpOnMainThread();
    Reset(false);

    host_resolver()->AddRule("*", "127.0.0.1");

    // Add content/test/data for cross_site_iframe_factory.html
    embedded_test_server()->ServeFilesFromSourceDirectory("content/test/data");

    ASSERT_TRUE(embedded_test_server()->Start());

    auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
    menu()->set_web_contents(web_contents);
    content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
    EXPECT_TRUE(ExecJs(main_frame, "window.focus();"));
  }
  void TearDownOnMainThread() override {
    observer_.reset();
    menu_.reset();
  }

  void Reset(bool incognito) {
    menu_ = std::make_unique<MockRenderViewContextMenu>(incognito);
    observer_ = MockLinkToTextMenuObserver::Create(
        menu_.get(), getRenderFrameHostId(), ToastController::From(browser()));
    menu_->SetObserver(observer_.get());
  }

  // Recreates the menu and observer as if the context menu had been opened in
  // `rfh`.
  void ResetForFrame(content::RenderFrameHost* rfh) {
    observer_.reset();
    menu_ = std::make_unique<MockRenderViewContextMenu>(/*incognito=*/false);
    menu_->set_web_contents(
        browser()->GetTabStripModel()->GetActiveWebContents());
    observer_ = MockLinkToTextMenuObserver::Create(
        menu_.get(), rfh->GetGlobalId(), ToastController::From(browser()));
    menu_->SetObserver(observer_.get());
  }

  void InitMenu(content::ContextMenuParams params) {
    observer_->InitMenu(params);
  }

  LinkToTextMenuObserverTest(const LinkToTextMenuObserverTest&) = delete;
  LinkToTextMenuObserverTest& operator=(const LinkToTextMenuObserverTest&) =
      delete;

  ~LinkToTextMenuObserverTest() override;
  MockRenderViewContextMenu* menu() { return menu_.get(); }
  MockLinkToTextMenuObserver* observer() { return observer_.get(); }

  content::GlobalRenderFrameHostId getRenderFrameHostId() {
    auto* web_contents = browser()->GetTabStripModel()->GetActiveWebContents();
    return web_contents->GetPrimaryMainFrame()->GetGlobalId();
  }

 private:
  std::unique_ptr<MockLinkToTextMenuObserver> observer_;
  std::unique_ptr<MockRenderViewContextMenu> menu_;
};

LinkToTextMenuObserverTest::~LinkToTextMenuObserverTest() = default;

}  // namespace

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest, AddsCopyMenuItem) {
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      std::string(), shared_highlighting::LinkGenerationError::kEmptySelection,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  EXPECT_EQ(1u, menu()->GetMenuSize());
  MockRenderViewContextMenu::MockMenuItem item;
  menu()->GetMenuItem(0, &item);
  EXPECT_EQ(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, item.command_id);
  EXPECT_FALSE(item.checked);
  EXPECT_FALSE(item.hidden);
  EXPECT_FALSE(item.enabled);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest, AddsCopyAndRemoveMenuItems) {
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.annotation_type = blink::mojom::AnnotationType::kSharedHighlight;
  observer()->SetGenerationResults(
      std::string(), shared_highlighting::LinkGenerationError::kEmptySelection,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  EXPECT_EQ(2u, menu()->GetMenuSize());
  MockRenderViewContextMenu::MockMenuItem item;

  // Check Reshare item.
  menu()->GetMenuItem(0, &item);
  EXPECT_EQ(IDC_CONTENT_CONTEXT_RESHARELINKTOTEXT, item.command_id);
  EXPECT_FALSE(item.checked);
  EXPECT_FALSE(item.hidden);
  EXPECT_TRUE(item.enabled);

  // Check Remove item.
  menu()->GetMenuItem(1, &item);
  EXPECT_EQ(IDC_CONTENT_CONTEXT_REMOVELINKTOTEXT, item.command_id);
  EXPECT_FALSE(item.checked);
  EXPECT_FALSE(item.hidden);
  EXPECT_TRUE(item.enabled);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest, CopiesLinkToText) {
  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 0);

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_EQ(u"http://foo.com/#:~:text=hello%20world", text);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest, CopiesLinkForEmptySelector) {
  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      std::string(), shared_highlighting::LinkGenerationError::kEmptySelection,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);

  EXPECT_FALSE(menu()->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT));
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest, ReplacesRefInURL) {
  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/#:~:text=hello%20world");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 0);

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_EQ(u"http://foo.com/#:~:text=hello", text);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest, InvalidSelectorForIframe) {
  GURL main_url(
      embedded_test_server()->GetURL("a.com", "/page_with_iframe.html"));

  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::RenderFrameHost* main_frame_a = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame_b = ChildFrameAt(main_frame_a, 0);
  EXPECT_TRUE(ExecJs(child_frame_b, "window.focus();"));
  EXPECT_EQ(child_frame_b, web_contents->GetFocusedFrame());

  menu()->set_web_contents(web_contents);

  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = main_url;
  params.selection_text = u"hello world";
  InitMenu(params);

  EXPECT_FALSE(menu()->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT));
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest, HiddenForExtensions) {
  const extensions::Extension* extension =
      LoadExtension(test_data_dir_.AppendASCII("simple_with_file"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(
      browser(), extension->GetResourceURL("file.html")));
  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  menu()->set_web_contents(web_contents);

  std::unique_ptr<MockLinkToTextMenuObserver> observer =
      MockLinkToTextMenuObserver::Create(menu(), getRenderFrameHostId(),
                                         ToastController::From(browser()));
  EXPECT_EQ(nullptr, observer);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest, Blocklist) {
  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://facebook.com/my-profile");
  params.selection_text = u"hello world";
  InitMenu(params);

  EXPECT_FALSE(menu()->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT));
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       SelectionOverlappingHighlightCopiesNewLinkToText) {
  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  params.annotation_type = blink::mojom::AnnotationType::kSharedHighlight;
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 0);

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_EQ(u"http://foo.com/#:~:text=hello%20world", text);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       LinkGenerationCopiedLinkTypeMetric_NewGeneration) {
  base::HistogramTester histogram_tester;

  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 0);

  // Verify that the copy type metric was correctly set
  histogram_tester.ExpectTotalCount("SharedHighlights.Desktop.CopiedLinkType",
                                    1);
  histogram_tester.ExpectBucketCount(
      "SharedHighlights.Desktop.CopiedLinkType",
      shared_highlighting::LinkGenerationCopiedLinkType::
          kCopiedFromNewGeneration,
      1);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       LinkGenerationCopiedLinkTypeMetric_ReShare) {
  base::HistogramTester histogram_tester;

  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/#:~:text=hello%20world");
  params.selection_text = u"";
  params.annotation_type = blink::mojom::AnnotationType::kSharedHighlight;
  observer()->SetReshareSelector("hello%20world");
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_RESHARELINKTOTEXT, 0);

  // Verify that the copy type metric was correctly set
  histogram_tester.ExpectTotalCount("SharedHighlights.Desktop.CopiedLinkType",
                                    1);
  histogram_tester.ExpectBucketCount(
      "SharedHighlights.Desktop.CopiedLinkType",
      shared_highlighting::LinkGenerationCopiedLinkType::
          kCopiedFromExistingHighlight,
      1);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       LinkGenerationRequestedMetric_Success_NoDelay) {
  base::HistogramTester histogram_tester;

  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);

  histogram_tester.ExpectBucketCount("SharedHighlights.LinkGenerated.Requested",
                                     true, 1);
  histogram_tester.ExpectTotalCount("SharedHighlights.LinkGenerated.Requested",
                                    1);

  histogram_tester.ExpectBucketCount(
      "SharedHighlights.LinkGenerated.RequestedAfterReady", true, 1);
  histogram_tester.ExpectTotalCount(
      "SharedHighlights.LinkGenerated.RequestedAfterReady", 1);
  histogram_tester.ExpectTotalCount(
      "SharedHighlights.LinkGenerated.RequestedBeforeReady", 0);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       LinkGenerationRequestedMetric_Success_WithDelay) {
  base::HistogramTester histogram_tester;

  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedBeforeReady);
  InitMenu(params);

  histogram_tester.ExpectBucketCount("SharedHighlights.LinkGenerated.Requested",
                                     true, 1);
  histogram_tester.ExpectTotalCount("SharedHighlights.LinkGenerated.Requested",
                                    1);

  histogram_tester.ExpectBucketCount(
      "SharedHighlights.LinkGenerated.RequestedBeforeReady", true, 1);
  histogram_tester.ExpectTotalCount(
      "SharedHighlights.LinkGenerated.RequestedBeforeReady", 1);
  histogram_tester.ExpectTotalCount(
      "SharedHighlights.LinkGenerated.RequestedAfterReady", 0);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       LinkGenerationRequestedMetric_Failure_NoDelay) {
  base::HistogramTester histogram_tester;

  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "", shared_highlighting::LinkGenerationError::kEmptySelection,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);

  histogram_tester.ExpectBucketCount("SharedHighlights.LinkGenerated.Requested",
                                     false, 1);
  histogram_tester.ExpectTotalCount("SharedHighlights.LinkGenerated.Requested",
                                    1);

  histogram_tester.ExpectBucketCount(
      "SharedHighlights.LinkGenerated.RequestedAfterReady", false, 1);
  histogram_tester.ExpectTotalCount(
      "SharedHighlights.LinkGenerated.RequestedAfterReady", 1);
  histogram_tester.ExpectTotalCount(
      "SharedHighlights.LinkGenerated.RequestedBeforeReady", 0);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       LinkGenerationRequestedMetric_Failure_WithDelay) {
  base::HistogramTester histogram_tester;

  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "", shared_highlighting::LinkGenerationError::kEmptySelection,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedBeforeReady);
  InitMenu(params);

  histogram_tester.ExpectBucketCount("SharedHighlights.LinkGenerated.Requested",
                                     false, 1);
  histogram_tester.ExpectTotalCount("SharedHighlights.LinkGenerated.Requested",
                                    1);

  histogram_tester.ExpectBucketCount(
      "SharedHighlights.LinkGenerated.RequestedBeforeReady", false, 1);
  histogram_tester.ExpectTotalCount(
      "SharedHighlights.LinkGenerated.RequestedBeforeReady", 1);
  histogram_tester.ExpectTotalCount(
      "SharedHighlights.LinkGenerated.RequestedAfterReady", 0);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       CopiesLinkToTextWithExistingFragments) {
  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/#bar");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 0);

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_EQ(u"http://foo.com/#bar:~:text=hello%20world", text);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       CopiesLinkToTextWithExistingFragmentsWithTextSelection) {
  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/#bar:~:text=baz");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 0);

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_EQ(u"http://foo.com/#bar:~:text=hello%20world", text);
}

IN_PROC_BROWSER_TEST_F(
    LinkToTextMenuObserverTest,
    CopiesLinkToTextWithExistingFragmentsWithMultipleTextSelections) {
  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/#bar:~:text=baz&text=qux");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 0);

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_EQ(u"http://foo.com/#bar:~:text=hello%20world", text);
}

IN_PROC_BROWSER_TEST_F(
    LinkToTextMenuObserverTest,
    CopiesLinkToTextWithExistingFragmentsWithExistingRefAndTextSelections) {
  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url =
      GURL("http://foo.com/#bar:~:baz=keep&text=remove&baz=keep2");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 0);

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_EQ(u"http://foo.com/#bar:~:baz=keep&baz=keep2&text=hello%20world",
            text);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest, BlocksCopyingLinkToText) {
  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "rule_name",
                                   "rule_id": "rule_id",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })"});
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardCopyBlock);

  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 0);

  helper.WaitForDialogToInitialize();
  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_TRUE(text.empty());
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       WarnsCopyingLinkToTextAndCancel) {
  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "rule_name",
                                   "rule_id": "rule_id",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"});
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardCopyWarn);

  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 0);

  helper.WaitForDialogToInitialize();
  helper.CloseDialogWithoutBypass();
  helper.WaitForDialogToClose();

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_TRUE(text.empty());
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       WarnsCopyingLinkToTextAndBypass) {
  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "rule_name",
                                   "rule_id": "rule_id",
                                   "sources": {
                                     "urls": ["*"]
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "WARN"}
                                   ]
                                 })"});
  data_controls::DesktopDataControlsDialogTestHelper helper(
      data_controls::DataControlsDialog::Type::kClipboardCopyWarn);

  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 0);

  helper.WaitForDialogToInitialize();
  helper.BypassWarning();
  helper.WaitForDialogToClose();

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_EQ(u"http://foo.com/#:~:text=hello%20world", text);
  EXPECT_TRUE(ToastController::From(browser())->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest, ReplacesCopyingLinkToText) {
  data_controls::SetDataControls(browser()->GetProfile()->GetPrefs(), {R"({
                                   "name": "rule_name",
                                   "rule_id": "rule_id",
                                   "destinations": {
                                     "os_clipboard": true
                                   },
                                   "restrictions": [
                                     {"class": "CLIPBOARD", "level": "BLOCK"}
                                   ]
                                 })"});

  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 0);

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_EQ(u"Pasting this content here is blocked by your administrator.",
            text);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest, ShowsToastOnCopyingLink) {
  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.selection_text = u"hello world";
  params.annotation_type = blink::mojom::AnnotationType::kSharedHighlight;
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT, 0);

  EXPECT_TRUE(ToastController::From(browser())->IsShowingToast());
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       AddsRemoveMenuItemForGlicHighlight) {
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.annotation_type = blink::mojom::AnnotationType::kGlic;
  InitMenu(params);
  EXPECT_EQ(1u, menu()->GetMenuSize());
  MockRenderViewContextMenu::MockMenuItem item;

  // Check Remove item.
  menu()->GetMenuItem(0, &item);
  EXPECT_EQ(IDC_CONTENT_CONTEXT_REMOVELINKTOTEXT, item.command_id);
  EXPECT_FALSE(item.checked);
  EXPECT_FALSE(item.hidden);
  EXPECT_TRUE(item.enabled);
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest, RemovesGlicHighlight) {
  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = GURL("http://foo.com/");
  params.annotation_type = blink::mojom::AnnotationType::kGlic;
  InitMenu(params);
  std::unique_ptr<MockAnnotationAgentContainer>
      mock_annotation_agent_container =
          MockAnnotationAgentContainer::InstallMockAnnotationAgentContainer(
              browser()
                  ->GetTabStripModel()
                  ->GetActiveWebContents()
                  ->GetPrimaryMainFrame());
  EXPECT_CALL(*mock_annotation_agent_container,
              RemoveAgentsOfType(blink::mojom::AnnotationType::kGlic));
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_REMOVELINKTOTEXT, 0);
  mock_annotation_agent_container->FlushForTesting();
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       ReshareNotOfferedInSubframe) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b)"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url));

  content::RenderFrameHost* main_frame = browser()
                                             ->GetTabStripModel()
                                             ->GetActiveWebContents()
                                             ->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);
  ResetForFrame(child_frame);

  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = main_url;
  params.annotation_type = blink::mojom::AnnotationType::kSharedHighlight;
  observer()->SetReshareSelector("hello%20world");
  InitMenu(params);

  // Only the remove item is offered.
  ASSERT_EQ(1u, menu()->GetMenuSize());
  MockRenderViewContextMenu::MockMenuItem item;
  menu()->GetMenuItem(0, &item);
  EXPECT_EQ(IDC_CONTENT_CONTEXT_REMOVELINKTOTEXT, item.command_id);

  // Running the command anyway must not copy the main frame's URL.
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_RESHARELINKTOTEXT, 0);
  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_TRUE(text.empty());
}

IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       ReshareCopiesOnlyMainFrameSelectors) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b)"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url));

  content::RenderFrameHost* main_frame = browser()
                                             ->GetTabStripModel()
                                             ->GetActiveWebContents()
                                             ->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);
  FakeTextFragmentReceiver main_receiver(main_frame, {"main%20text"});
  FakeTextFragmentReceiver child_receiver(child_frame, {"child%20text"});
  ResetForFrame(main_frame);
  observer()->UseRealReshareLink();

  content::BrowserTestClipboardScope test_clipboard_scope;
  content::ContextMenuParams params;
  params.page_url = main_url;
  params.annotation_type = blink::mojom::AnnotationType::kSharedHighlight;
  InitMenu(params);
  menu()->ExecuteCommand(IDC_CONTENT_CONTEXT_RESHARELINKTOTEXT, 0);
  observer()->FlushRemoteForTesting();

  ui::Clipboard* clipboard = ui::Clipboard::GetForCurrentThread();
  std::u16string text = ui::clipboard_test_util::ReadText(
      clipboard, ui::ClipboardBuffer::kCopyPaste, nullptr);
  EXPECT_EQ(base::UTF8ToUTF16(main_url.spec() + "#:~:text=main%20text"), text);
}

// The frame that opened the menu decides whether a link can be generated, even
// when the main frame is the focused frame.
IN_PROC_BROWSER_TEST_F(LinkToTextMenuObserverTest,
                       CopyDisabledInSubframeWhenMainFrameFocused) {
  GURL main_url(embedded_test_server()->GetURL(
      "a.com", "/cross_site_iframe_factory.html?a(b)"));
  ASSERT_TRUE(ui_test_utils::NavigateToURL(browser(), main_url));

  content::WebContents* web_contents =
      browser()->GetTabStripModel()->GetActiveWebContents();
  content::RenderFrameHost* main_frame = web_contents->GetPrimaryMainFrame();
  content::RenderFrameHost* child_frame = ChildFrameAt(main_frame, 0);
  ASSERT_TRUE(child_frame);
  ASSERT_TRUE(ExecJs(main_frame, "window.focus();"));
  ASSERT_EQ(main_frame, web_contents->GetFocusedFrame());
  ResetForFrame(child_frame);

  content::ContextMenuParams params;
  params.page_url = main_url;
  params.selection_text = u"hello world";
  observer()->SetGenerationResults(
      "hello%20world", shared_highlighting::LinkGenerationError::kNone,
      shared_highlighting::LinkGenerationReadyStatus::kRequestedAfterReady);
  InitMenu(params);

  EXPECT_FALSE(menu()->IsCommandIdEnabled(IDC_CONTENT_CONTEXT_COPYLINKTOTEXT));
}
