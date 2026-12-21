// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/side_panel/read_anything/read_anything_accessibility_bridge.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/run_loop.h"
#include "base/test/gmock_callback_support.h"
#include "base/test/metrics/histogram_tester.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/test_future.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "chrome/browser/ui/webui/side_panel/read_anything/mock_read_anything_untrusted_page.h"
#include "chrome/test/base/chrome_render_view_host_test_harness.h"
#include "components/pdf/common/constants.h"
#include "content/public/browser/browser_accessibility_state.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/scoped_accessibility_mode.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/test/browser_task_environment.h"
#include "content/public/test/browser_test_utils.h"
#include "content/public/test/navigation_simulator.h"
#include "content/public/test/test_renderer_host.h"
#include "content/public/test/web_contents_tester.h"
#include "extensions/browser/mime_handler/mime_handler_stream_manager.h"
#include "mojo/public/cpp/bindings/associated_receiver_set.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/scoped_interface_endpoint_handle.h"
#include "mojo/public/cpp/system/message_pipe.h"
#include "net/base/net_errors.h"
#include "pdf/buildflags.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/blink/public/mojom/image_downloader/image_downloader.mojom.h"
#include "third_party/blink/public/mojom/render_accessibility.mojom.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "third_party/skia/include/core/SkColor.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_action_handler_registry.h"
#include "ui/accessibility/ax_common.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_event.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/accessibility/ax_updates_and_events.h"
#include "ui/gfx/geometry/point.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_PDF)
#include <optional>

#include "base/check_op.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/strcat.h"
#include "base/test/scoped_feature_list.h"
#include "components/pdf/browser/pdf_document_helper.h"
#include "components/pdf/browser/pdf_document_helper_client.h"
#include "components/pdf/common/pdf_accessibility.mojom.h"
#include "content/public/test/mock_render_process_host.h"
#include "extensions/common/constants.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "ui/accessibility/accessibility_features.h"
#endif  // BUILDFLAG(ENABLE_PDF)

#if BUILDFLAG(IS_CHROMEOS)
#include "content/public/common/url_constants.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/common/webui_url_constants.h"
#endif

namespace {

using ::testing::_;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::SizeIs;

constexpr char kPageUrl[] = "https://example.test/";
constexpr char kSubframeUrl[] = "https://example.test/frame.html";
constexpr char kSameSiteCrossOriginUrl[] = "https://sub.example.test/";
constexpr char kCrossSiteUrl[] = "https://other.test/";
constexpr char kPdfUrl[] = "https://example.test/doc.pdf";
constexpr char kPdfContentUrl[] = "https://pdf-content.test/doc.pdf";
constexpr std::string_view kLinkClickHistogram =
    "Accessibility.ReadAnything.RendererRequestForLinkClick.Result";
constexpr std::string_view kImageRequestHistogram =
    "Accessibility.ReadAnything.RendererRequestForImageDataDownload.Result";
constexpr std::string_view kSelectionHistogram =
    "Accessibility.ReadAnything.RendererRequestForSelection.Result";
constexpr std::string_view kCopyHistogram =
    "Accessibility.ReadAnything.RendererRequestForCopy.Result";
constexpr std::string_view kCollapseSelectionHistogram =
    "Accessibility.ReadAnything.RendererRequestForCollapseSelection.Result";

constexpr uint32_t kExpectedReadAnythingAXModeFlags =
    (ui::kAXModeWebContentsOnly | ui::AXMode::kHTML).flags();

// Captures `PerformAction()` calls dispatched to any frame in a WebContents.
class FakeRenderAccessibility : public blink::mojom::RenderAccessibility,
                                public content::WebContentsObserver {
 public:
  explicit FakeRenderAccessibility(content::WebContents* web_contents)
      : content::WebContentsObserver(web_contents) {
    web_contents->ForEachRenderFrameHost(
        [this](content::RenderFrameHost* rfh) { OverrideOnFrame(rfh); });
  }
  ~FakeRenderAccessibility() override = default;

  // content::WebContentsObserver:
  void RenderFrameCreated(content::RenderFrameHost* rfh) override {
    OverrideOnFrame(rfh);
  }

  // blink::mojom::RenderAccessibility:
  void SetMode(const ui::AXMode& ax_mode, uint32_t reset_token) override {}
  void FatalError() override {}
  void HitTest(const gfx::Point& point,
               ax::mojom::Event event_to_fire,
               int32_t request_id,
               HitTestCallback callback) override {}
  void PerformAction(const ui::AXActionData& action_data) override {
    actions_.push_back(action_data);
  }
  void Reset(uint32_t reset_token) override {}

  const std::vector<ui::AXActionData>& actions() const { return actions_; }
  void ClearActions() { actions_.clear(); }

 private:
  void OverrideOnFrame(content::RenderFrameHost* rfh) {
    rfh->GetRemoteAssociatedInterfaces()->OverrideBinderForTesting(
        blink::mojom::RenderAccessibility::Name_,
        base::BindRepeating(&FakeRenderAccessibility::BindReceiver,
                            weak_factory_.GetWeakPtr()));
  }

  void BindReceiver(mojo::ScopedInterfaceEndpointHandle handle) {
    receivers_.Add(
        this,
        mojo::PendingAssociatedReceiver<blink::mojom::RenderAccessibility>(
            std::move(handle)));
  }

  std::vector<ui::AXActionData> actions_;
  mojo::AssociatedReceiverSet<blink::mojom::RenderAccessibility> receivers_;
  base::WeakPtrFactory<FakeRenderAccessibility> weak_factory_{this};
};

SkBitmap MakeValidBitmap() {
  SkBitmap bitmap;
  bitmap.allocN32Pixels(10, 10);
  bitmap.eraseColor(SK_ColorBLUE);
  return bitmap;
}

class FakeImageDownloader : public blink::mojom::ImageDownloader {
 public:
  FakeImageDownloader() = default;
  ~FakeImageDownloader() override = default;

  void OverrideOnFrame(content::RenderFrameHost* rfh) {
    service_manager::InterfaceProvider::TestApi test_api(
        rfh->GetRemoteInterfaces());
    test_api.SetBinderForName(blink::mojom::ImageDownloader::Name_,
                              base::BindRepeating(&FakeImageDownloader::Bind,
                                                  weak_factory_.GetWeakPtr()));
  }

  void DownloadImage(const GURL& url,
                     bool is_favicon,
                     const gfx::Size& preferred_size,
                     uint32_t max_bitmap_size,
                     bool bypass_cache,
                     DownloadImageCallback callback) override {}

  void DownloadImageFromAxNode(
      int32_t ax_node_id,
      const gfx::Size& preferred_size,
      uint32_t max_bitmap_size,
      bool bypass_cache,
      DownloadImageFromAxNodeCallback callback) override {
    requested_node_ids_.push_back(ax_node_id);
    pending_callback_ = std::move(callback);
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  void WaitForRequest() {
    if (pending_callback_) {
      return;
    }
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void Reply(int32_t http_status_code,
             std::vector<SkBitmap> images,
             std::vector<gfx::Size> sizes) {
    ASSERT_TRUE(pending_callback_);
    std::move(pending_callback_)
        .Run(http_status_code, std::move(images), std::move(sizes));
  }

  const std::vector<int32_t>& requested_node_ids() const {
    return requested_node_ids_;
  }

 private:
  void Bind(mojo::ScopedMessagePipeHandle handle) {
    receiver_.reset();
    receiver_.Bind(mojo::PendingReceiver<blink::mojom::ImageDownloader>(
        std::move(handle)));
  }

  std::vector<int32_t> requested_node_ids_;
  DownloadImageFromAxNodeCallback pending_callback_;
  base::OnceClosure quit_closure_;
  mojo::Receiver<blink::mojom::ImageDownloader> receiver_{this};
  base::WeakPtrFactory<FakeImageDownloader> weak_factory_{this};
};

#if BUILDFLAG(ENABLE_PDF)
class FakePdfAccessibility : public pdf::mojom::PdfAccessibility {
 public:
  FakePdfAccessibility() = default;
  ~FakePdfAccessibility() override = default;

  void AttachToFrame(content::RenderFrameHost* rfh) {
    rfh->GetRemoteAssociatedInterfaces()->OverrideBinderForTesting(
        pdf::mojom::PdfAccessibility::Name_,
        base::BindRepeating(&FakePdfAccessibility::BindReceiver,
                            weak_factory_.GetWeakPtr()));
    pdf::PDFDocumentHelper::CreateForCurrentDocument(
        rfh, std::make_unique<pdf::PDFDocumentHelperClient>());
    pdf::PDFDocumentHelper::GetForCurrentDocument(rfh)
        ->OnDocumentLoadComplete();
  }

  void GetImageForNode(int32_t ax_node_id,
                       GetImageForNodeCallback callback) override {
    last_ax_node_id_ = ax_node_id;
    pending_callback_ = std::move(callback);
    if (quit_closure_) {
      std::move(quit_closure_).Run();
    }
  }

  void SetBlockHighlight(int32_t anchor_node_id,
                         uint32_t anchor_offset,
                         int32_t focus_node_id,
                         uint32_t focus_offset) override {}

  void ClearBlockHighlight() override {}

  void WaitForRequest() {
    if (pending_callback_) {
      return;
    }
    base::RunLoop run_loop;
    quit_closure_ = run_loop.QuitClosure();
    run_loop.Run();
  }

  void Reply(const SkBitmap& bitmap) {
    ASSERT_TRUE(pending_callback_);
    std::move(pending_callback_).Run(bitmap);
  }

  std::optional<int32_t> last_ax_node_id() const { return last_ax_node_id_; }

 private:
  void BindReceiver(mojo::ScopedInterfaceEndpointHandle handle) {
    receiver_.reset();
    receiver_.Bind(
        mojo::PendingAssociatedReceiver<pdf::mojom::PdfAccessibility>(
            std::move(handle)));
  }

  std::optional<int32_t> last_ax_node_id_;
  GetImageForNodeCallback pending_callback_;
  base::OnceClosure quit_closure_;
  mojo::AssociatedReceiver<pdf::mojom::PdfAccessibility> receiver_{this};
  base::WeakPtrFactory<FakePdfAccessibility> weak_factory_{this};
};

// Matches the bridge's delay before re-checking whether a loaded page is a PDF.
constexpr base::TimeDelta kPdfLoadDelay = base::Seconds(1);

GURL PdfExtensionUrl() {
  return GURL(base::StrCat({extensions::kExtensionScheme, "://",
                            extension_misc::kPdfExtensionId, "/index.html"}));
}
#endif  // BUILDFLAG(ENABLE_PDF)

ui::AXNodeData MakeNode(ui::AXNodeID id,
                        ax::mojom::Role role,
                        std::string_view url = "") {
  ui::AXNodeData node;
  node.id = id;
  node.role = role;
  if (!url.empty()) {
    node.AddStringAttribute(ax::mojom::StringAttribute::kUrl, std::string(url));
  }
  return node;
}

// Returns an image node with `html_tag`, or no tag if empty (as in PDFs).
ui::AXNodeData MakeImageNode(ui::AXNodeID id,
                             std::string_view html_tag,
                             ax::mojom::Role role = ax::mojom::Role::kImage) {
  ui::AXNodeData node = MakeNode(id, role);
  if (!html_tag.empty()) {
    node.AddStringAttribute(ax::mojom::StringAttribute::kHtmlTag,
                            std::string(html_tag));
  }
  return node;
}

ui::AXTreeUpdate MakeTreeUpdate(const ui::AXTreeID& tree_id,
                                ui::AXNodeID root_id,
                                std::vector<ui::AXNodeData> nodes) {
  ui::AXTreeUpdate update;
  update.has_tree_data = true;
  update.tree_data.tree_id = tree_id;
  update.root_id = root_id;
  update.nodes = std::move(nodes);
  return update;
}

ui::AXUpdatesAndEvents MakeUpdatesAndEvents(
    const ui::AXTreeID& tree_id,
    std::vector<ui::AXTreeUpdate> updates = {},
    std::vector<ui::AXEvent> events = {}) {
  ui::AXUpdatesAndEvents details;
  details.ax_tree_id = tree_id;
  details.updates = std::move(updates);
  details.events = std::move(events);
  return details;
}

content::RenderFrameHost* AddSubframe(content::RenderFrameHost* parent,
                                      const std::string& name,
                                      const GURL& url) {
  content::RenderFrameHost* child =
      content::RenderFrameHostTester::For(parent)->AppendChild(name);
  return content::NavigationSimulator::NavigateAndCommitFromDocument(url,
                                                                     child);
}

class ReadAnythingAccessibilityBridgeTest
    : public ChromeRenderViewHostTestHarness {
 public:
  ReadAnythingAccessibilityBridgeTest()
      : ChromeRenderViewHostTestHarness(
            content::BrowserTaskEnvironment::TimeSource::MOCK_TIME) {}

  void SetUp() override {
    ChromeRenderViewHostTestHarness::SetUp();
    NavigateAndCommit(GURL(kPageUrl));
    fake_render_accessibility_ =
        std::make_unique<FakeRenderAccessibility>(web_contents());
    bridge_ = std::make_unique<ReadAnythingAccessibilityBridge>(page_);
  }

  void TearDown() override {
    bridge_.reset();
    fake_render_accessibility_.reset();
    ChromeRenderViewHostTestHarness::TearDown();
  }

 protected:
  void ExpectLinkClickResult(
      const ui::AXTreeID& tree_id,
      ui::AXNodeID node_id,
      ReadAnythingRendererRequestResult expected_result) {
    base::HistogramTester histogram_tester;
    fake_render_accessibility_->ClearActions();
    bridge_->OnLinkClicked(tree_id, node_id);
    task_environment()->RunUntilIdle();
    histogram_tester.ExpectUniqueSample(kLinkClickHistogram, expected_result,
                                        1);
    if (expected_result == ReadAnythingRendererRequestResult::kAllowed) {
      ASSERT_THAT(fake_render_accessibility_->actions(), SizeIs(1));
      const ui::AXActionData& action = fake_render_accessibility_->actions()[0];
      EXPECT_EQ(action.action, ax::mojom::Action::kDoDefault);
      EXPECT_EQ(action.target_tree_id, tree_id);
      EXPECT_EQ(action.target_node_id, node_id);
    } else {
      EXPECT_THAT(fake_render_accessibility_->actions(), IsEmpty());
    }
  }

  void ExpectSelectionResult(
      const ui::AXTreeID& tree_id,
      ReadAnythingRendererRequestResult expected_result) {
    base::HistogramTester histogram_tester;
    fake_render_accessibility_->ClearActions();
    EXPECT_EQ(bridge_->OnSelectionChange(tree_id, /*anchor_node_id=*/1,
                                         /*anchor_offset=*/0,
                                         /*focus_node_id=*/2,
                                         /*focus_offset=*/5),
              expected_result == ReadAnythingRendererRequestResult::kAllowed);
    task_environment()->RunUntilIdle();
    histogram_tester.ExpectUniqueSample(kSelectionHistogram, expected_result,
                                        1);
    if (expected_result == ReadAnythingRendererRequestResult::kAllowed) {
      ASSERT_THAT(fake_render_accessibility_->actions(), SizeIs(1));
      const ui::AXActionData& action = fake_render_accessibility_->actions()[0];
      EXPECT_EQ(action.action, ax::mojom::Action::kSetSelection);
      EXPECT_EQ(action.target_tree_id, tree_id);
      EXPECT_EQ(action.anchor_node_id, 1);
      EXPECT_EQ(action.anchor_offset, 0);
      EXPECT_EQ(action.focus_node_id, 2);
      EXPECT_EQ(action.focus_offset, 5);
    } else {
      EXPECT_THAT(fake_render_accessibility_->actions(), IsEmpty());
    }
  }

  void ExpectCopyResult(ReadAnythingRendererRequestResult expected_result) {
    base::HistogramTester histogram_tester;
    base::UserActionTester user_action_tester;
    bridge_->OnCopy();
    histogram_tester.ExpectUniqueSample(kCopyHistogram, expected_result, 1);
    EXPECT_EQ(
        user_action_tester.GetActionCount("Copy"),
        expected_result == ReadAnythingRendererRequestResult::kAllowed ? 1 : 0);
  }

  void ExpectCollapseSelectionResult(
      ReadAnythingRendererRequestResult expected_result) {
    base::HistogramTester histogram_tester;
    EXPECT_EQ(bridge_->OnCollapseSelection(),
              expected_result == ReadAnythingRendererRequestResult::kAllowed);
    histogram_tester.ExpectUniqueSample(kCollapseSelectionHistogram,
                                        expected_result, 1);
  }

  void ExpectAccessibilityEventForwarded(
      const ui::AXTreeID& tree_id,
      std::vector<ui::AXTreeUpdate> updates = {}) {
    EXPECT_CALL(page_, AccessibilityEventReceived(tree_id, _, _));
    bridge_->AccessibilityEventReceived(
        MakeUpdatesAndEvents(tree_id, std::move(updates)));
    testing::Mock::VerifyAndClearExpectations(&page_);
  }

  void ExpectAccessibilityEventDropped(const ui::AXTreeID& tree_id) {
    // `page_` is a StrictMock, so any unexpected forward fails the test.
    bridge_->AccessibilityEventReceived(MakeUpdatesAndEvents(tree_id));
  }

  // Forwards a full tree for `tree_id` with `children` under a root node with
  // ID 1, so node checks (e.g. for image data requests) can find them.
  void ForwardTreeWithChildren(const ui::AXTreeID& tree_id,
                               std::vector<ui::AXNodeData> children) {
    ui::AXNodeData root = MakeNode(1, ax::mojom::Role::kRootWebArea);
    for (const ui::AXNodeData& child : children) {
      root.child_ids.push_back(child.id);
    }
    children.insert(children.begin(), std::move(root));
    ExpectAccessibilityEventForwarded(
        tree_id, {MakeTreeUpdate(tree_id, /*root_id=*/1, std::move(children))});
  }

  void ExpectImageRequestResult(
      const ui::AXTreeID& tree_id,
      ui::AXNodeID node_id,
      ReadAnythingRendererRequestResult expected_result) {
    base::HistogramTester histogram_tester;
    bridge_->OnImageDataRequested(tree_id, node_id);
    histogram_tester.ExpectUniqueSample(kImageRequestHistogram, expected_result,
                                        1);
  }

  // Sends a follow-up request on the same ImageDownloader pipe and waits for
  // its reply so all earlier replies on `tree_id` are guaranteed to have been
  // processed.
  void FlushImageDownloaderReplies(const ui::AXTreeID& tree_id,
                                   FakeImageDownloader& downloader) {
    base::test::TestFuture<int, int, const GURL&, const std::vector<SkBitmap>&,
                           const std::vector<gfx::Size>&>
        fence;
    web_contents()->DownloadImageFromAxNode(
        tree_id, /*node_id=*/999, gfx::Size(), /*max_bitmap_size=*/0,
        /*bypass_cache=*/false, fence.GetCallback());
    downloader.WaitForRequest();
    downloader.Reply(/*http_status_code=*/200, {}, {});
    ASSERT_TRUE(fence.Wait());
  }

#if BUILDFLAG(ENABLE_PDF)
  // Sends a follow-up request on the same PdfAccessibility pipe and waits for
  // its reply so earlier replies have been processed.
  void FlushPdfAccessibilityReplies(content::RenderFrameHost* rfh,
                                    FakePdfAccessibility& pdf_accessibility) {
    base::test::TestFuture<const SkBitmap&> fence;
    pdf::PDFDocumentHelper::GetForCurrentDocument(rfh)->GetImageForNode(
        /*ax_node_id=*/999, fence.GetCallback());
    pdf_accessibility.WaitForRequest();
    pdf_accessibility.Reply(SkBitmap());
    ASSERT_TRUE(fence.Wait());
  }
#endif  // BUILDFLAG(ENABLE_PDF)

  void SimulateDidStopLoading(content::WebContents* contents) {
    // Starting and aborting a navigation transitions the loading state through
    // DidStartLoading -> DidStopLoading without committing or altering frames.
    auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
        contents->GetLastCommittedURL(), contents);
    navigation->Start();
    navigation->AbortCommit();
  }

  void NavigateToFullPagePdf(content::WebContents* contents,
                             bool attach_stream_manager = true,
                             std::string_view url = kPdfUrl) {
    auto navigation = content::NavigationSimulator::CreateBrowserInitiated(
        GURL(url), contents);
    navigation->SetContentsMimeType(pdf::kPDFMimeType);
    navigation->Commit();
    if (attach_stream_manager) {
      extensions::mime_handler::MimeHandlerStreamManager::Create(contents);
    }
  }

#if BUILDFLAG(ENABLE_PDF)
  struct PdfFrames {
    raw_ptr<content::RenderFrameHost> extension_host = nullptr;
    raw_ptr<content::RenderFrameHost> content_frame = nullptr;
  };

  content::RenderFrameHost* AddPdfExtensionFrame(
      content::RenderFrameHost* parent) {
    // Commit a non-HTTP(S) URL and override its origin to the PDF extension
    // origin, avoiding extension navigation throttles in unit tests.
    content::RenderFrameHost* extension_host =
        AddSubframe(parent, "pdf_extension", GURL("data:text/html,pdf"));
    content::OverrideLastCommittedOrigin(
        extension_host, url::Origin::Create(PdfExtensionUrl()));
    return extension_host;
  }

  std::unique_ptr<content::NavigationSimulator>
  PreparePdfContentFrameNavigation(content::RenderFrameHost* extension_host) {
    content::RenderFrameHost* child =
        content::RenderFrameHostTester::For(extension_host)
            ->AppendChild("pdf_content");
    // `child` inherits the overridden chrome-extension:// origin from
    // `extension_host`, which would fail initiator-origin checks for a
    // non-extension process. Reset to an opaque origin before navigating.
    content::OverrideLastCommittedOrigin(child, url::Origin());
    auto navigation = content::NavigationSimulator::CreateRendererInitiated(
        GURL(kPdfContentUrl), child);
    navigation->ReadyToCommit();
    content::RenderFrameHost* final_rfh = navigation->GetFinalRenderFrameHost();
    // Ensure marking the PDF process does not affect the main or extension
    // frames.
    CHECK_NE(final_rfh->GetProcess(), main_rfh()->GetProcess());
    CHECK_NE(final_rfh->GetProcess(), extension_host->GetProcess());
    static_cast<content::MockRenderProcessHost*>(final_rfh->GetProcess())
        ->SetIsPdf(true);
    return navigation;
  }

  content::RenderFrameHost* AddPdfContentFrame(
      content::RenderFrameHost* extension_host) {
    auto navigation = PreparePdfContentFrameNavigation(extension_host);
    navigation->Commit();
    return navigation->GetFinalRenderFrameHost();
  }

  PdfFrames SetUpFullPagePdf(bool attach_stream_manager = true) {
    NavigateToFullPagePdf(web_contents(), attach_stream_manager);
    content::RenderFrameHost* extension_host = AddPdfExtensionFrame(main_rfh());
    content::RenderFrameHost* content_frame =
        AddPdfContentFrame(extension_host);
    return {extension_host, content_frame};
  }
#endif  // BUILDFLAG(ENABLE_PDF)

  testing::StrictMock<MockReadAnythingUntrustedPage> page_;
  std::unique_ptr<FakeRenderAccessibility> fake_render_accessibility_;
  std::unique_ptr<ReadAnythingAccessibilityBridge> bridge_;
};

TEST_F(ReadAnythingAccessibilityBridgeTest,
       ObserveWebContents_EnablesAndReleasesAccessibilityMode) {
  EXPECT_FALSE(web_contents()->GetAccessibilityMode().has_mode(
      ui::AXMode::kWebContents));

  bridge_->ObserveWebContents(web_contents());
  EXPECT_TRUE(web_contents()->GetAccessibilityMode().has_mode(
      kExpectedReadAnythingAXModeFlags));

  bridge_->ObserveWebContents(nullptr);
  EXPECT_FALSE(web_contents()->GetAccessibilityMode().has_mode(
      ui::AXMode::kWebContents));
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       Destructor_ReleasesAccessibilityMode) {
  bridge_->ObserveWebContents(web_contents());
  ASSERT_TRUE(web_contents()->GetAccessibilityMode().has_mode(
      kExpectedReadAnythingAXModeFlags));

  bridge_.reset();
  EXPECT_FALSE(web_contents()->GetAccessibilityMode().has_mode(
      ui::AXMode::kWebContents));
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       ObserveWebContents_SwitchesObservedWebContents) {
  std::unique_ptr<content::WebContents> other_contents =
      CreateTestWebContents();
  content::WebContentsTester::For(other_contents.get())
      ->NavigateAndCommit(GURL(kPageUrl));

  bridge_->ObserveWebContents(web_contents());
  EXPECT_TRUE(web_contents()->GetAccessibilityMode().has_mode(
      kExpectedReadAnythingAXModeFlags));
  ExpectAccessibilityEventForwarded(main_rfh()->GetAXTreeID());

  bridge_->ObserveWebContents(other_contents.get());
  EXPECT_FALSE(web_contents()->GetAccessibilityMode().has_mode(
      ui::AXMode::kWebContents));
  EXPECT_TRUE(other_contents->GetAccessibilityMode().has_mode(
      kExpectedReadAnythingAXModeFlags));
  ExpectAccessibilityEventDropped(main_rfh()->GetAXTreeID());
  const ui::AXTreeID other_tree_id =
      other_contents->GetPrimaryMainFrame()->GetAXTreeID();
  ExpectAccessibilityEventForwarded(other_tree_id);

  // Destroying `other_contents` before `bridge_` tears down its forwarded tree.
  EXPECT_CALL(page_, OnAXTreeDestroyed(other_tree_id));
  other_contents.reset();
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       ObserveWebContents_AccessibilityAlreadyEnabled_KeepsMode) {
  std::unique_ptr<content::ScopedAccessibilityMode> existing_mode =
      content::BrowserAccessibilityState::GetInstance()
          ->CreateScopedModeForWebContents(web_contents(),
                                           ui::AXMode::kWebContents);
  ASSERT_TRUE(web_contents()->GetAccessibilityMode().has_mode(
      ui::AXMode::kWebContents));

  bridge_->ObserveWebContents(web_contents());
  existing_mode.reset();
  EXPECT_TRUE(web_contents()->GetAccessibilityMode().has_mode(
      kExpectedReadAnythingAXModeFlags));

  bridge_->ObserveWebContents(nullptr);
  EXPECT_FALSE(web_contents()->GetAccessibilityMode().has_mode(
      ui::AXMode::kWebContents));
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       SendActiveTree_NoWebContents_SendsUnknownTree) {
  EXPECT_CALL(page_,
              OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                      ukm::kInvalidSourceId, /*is_pdf=*/false));
  bridge_->SendActiveTree();
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       SendActiveTree_RegularPage_SendsMainFrameTree) {
  bridge_->ObserveWebContents(web_contents());

  EXPECT_CALL(page_, OnActiveAXTreeIDChanged(main_rfh()->GetAXTreeID(),
                                             main_rfh()->GetPageUkmSourceId(),
                                             /*is_pdf=*/false));
  bridge_->SendActiveTree();
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       SendActiveTree_WebUIPage_SendsUnknownTree) {
  NavigateAndCommit(GURL("chrome://version/"));
  bridge_->ObserveWebContents(web_contents());

  EXPECT_CALL(page_,
              OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(),
                                      ukm::kInvalidSourceId, /*is_pdf=*/false));
  bridge_->SendActiveTree();
}

TEST_F(ReadAnythingAccessibilityBridgeTest, IsPdf_NoWebContents_ReturnsFalse) {
  EXPECT_FALSE(bridge_->IsPdf());
}

TEST_F(ReadAnythingAccessibilityBridgeTest, IsPdf_HtmlPage_ReturnsFalse) {
  bridge_->ObserveWebContents(web_contents());
  EXPECT_FALSE(bridge_->IsPdf());

  // Embedded PDFs attach a MimeHandlerStreamManager to an HTML tab, which
  // should not be treated as a full-page PDF.
  extensions::mime_handler::MimeHandlerStreamManager::Create(web_contents());
  EXPECT_FALSE(bridge_->IsPdf());
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       IsPdf_RequiresPdfMimeTypeAndStreamManager) {
  NavigateToFullPagePdf(web_contents(), /*attach_stream_manager=*/false);
  bridge_->ObserveWebContents(web_contents());
  EXPECT_FALSE(bridge_->IsPdf());

  extensions::mime_handler::MimeHandlerStreamManager::Create(web_contents());
  EXPECT_TRUE(bridge_->IsPdf());
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       IsPdf_PrivilegedOrigin_ReturnsFalse) {
  NavigateToFullPagePdf(web_contents(), /*attach_stream_manager=*/true,
                        "chrome://version/");
  bridge_->ObserveWebContents(web_contents());
  EXPECT_FALSE(bridge_->IsPdf());
}

#if BUILDFLAG(ENABLE_PDF)
TEST_F(ReadAnythingAccessibilityBridgeTest,
       SendActiveTree_FullPagePdfWithContentFrame_SendsPdfTree) {
  PdfFrames pdf = SetUpFullPagePdf();
  bridge_->ObserveWebContents(web_contents());

  EXPECT_CALL(page_,
              OnActiveAXTreeIDChanged(pdf.content_frame->GetAXTreeID(),
                                      pdf.content_frame->GetPageUkmSourceId(),
                                      /*is_pdf=*/true))
      .Times(2);
  bridge_->SendActiveTree();
  // Calling SendActiveTree again resets the cached PDF frame state and resends.
  bridge_->SendActiveTree();
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       SendActiveTree_FullPagePdfWithoutContentFrame_DoesNothing) {
  NavigateToFullPagePdf(web_contents());
  AddPdfExtensionFrame(main_rfh());
  bridge_->ObserveWebContents(web_contents());

  bridge_->SendActiveTree();
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       DidFinishNavigation_CommittedSubframeOnPdf_SendsPdfTreeOnce) {
  NavigateToFullPagePdf(web_contents());
  content::RenderFrameHost* extension_host = AddPdfExtensionFrame(main_rfh());
  bridge_->ObserveWebContents(web_contents());

  // Keep loading after commit so DidStopLoading does not run, isolating
  // DidFinishNavigation as the trigger.
  auto navigation = PreparePdfContentFrameNavigation(extension_host);
  navigation->SetKeepLoading(true);
  content::RenderFrameHost* pdf_rfh = navigation->GetFinalRenderFrameHost();

  // The pending RenderFrameHost does not receive its AXTreeID until commit, so
  // capture the arguments and compare them after Commit().
  ui::AXTreeID sent_tree_id;
  int64_t sent_ukm_source_id;
  EXPECT_CALL(page_, OnActiveAXTreeIDChanged(_, _, /*is_pdf=*/true))
      .WillOnce(testing::DoAll(testing::SaveArg<0>(&sent_tree_id),
                               testing::SaveArg<1>(&sent_ukm_source_id)));
  navigation->Commit();
  ASSERT_TRUE(testing::Mock::VerifyAndClearExpectations(&page_));
  EXPECT_EQ(sent_tree_id, pdf_rfh->GetAXTreeID());
  EXPECT_EQ(sent_ukm_source_id, pdf_rfh->GetPageUkmSourceId());

  // Subsequent subframe commits do not re-send the PDF tree.
  AddSubframe(main_rfh(), "other_subframe", GURL(kCrossSiteUrl));
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       DidFinishNavigation_UncommittedSubframeOnPdf_DoesNotSendTree) {
  SetUpFullPagePdf();
  bridge_->ObserveWebContents(web_contents());

  // Keep another navigation in flight so aborting the subframe navigation does
  // not trigger DidStopLoading().
  auto keep_loading = content::NavigationSimulator::CreateBrowserInitiated(
      GURL(kPdfUrl), web_contents());
  keep_loading->Start();

  content::RenderFrameHost* child =
      content::RenderFrameHostTester::For(main_rfh())->AppendChild("subframe");
  auto navigation = content::NavigationSimulator::CreateRendererInitiated(
      GURL(kCrossSiteUrl), child);
  navigation->Start();
  navigation->AbortCommit();

  bridge_->ObserveWebContents(nullptr);
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       DidFinishNavigation_MainFrameOnPdf_DoesNotSendTree) {
  SetUpFullPagePdf();
  bridge_->ObserveWebContents(web_contents());

  auto navigation = content::NavigationSimulator::CreateRendererInitiated(
      GURL(base::StrCat({kPdfUrl, "#page=2"})), main_rfh());
  navigation->SetKeepLoading(true);
  navigation->CommitSameDocument();
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       DidStopLoading_PdfFramePresent_SendsPdfTreeOnce) {
  PdfFrames pdf = SetUpFullPagePdf();
  bridge_->ObserveWebContents(web_contents());

  EXPECT_CALL(page_,
              OnActiveAXTreeIDChanged(pdf.content_frame->GetAXTreeID(),
                                      pdf.content_frame->GetPageUkmSourceId(),
                                      /*is_pdf=*/true));
  SimulateDidStopLoading(web_contents());
  testing::Mock::VerifyAndClearExpectations(&page_);

  // A second load stop does not re-send while the PDF frame state is set.
  SimulateDidStopLoading(web_contents());
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       DidStopLoading_PdfNotReadyYet_RetriesAfterDelay) {
  PdfFrames pdf = SetUpFullPagePdf(/*attach_stream_manager=*/false);
  bridge_->ObserveWebContents(web_contents());

  // IsPdf() is false on the initial DidStopLoading, so the bridge schedules a
  // delayed retry.
  SimulateDidStopLoading(web_contents());

  extensions::mime_handler::MimeHandlerStreamManager::Create(web_contents());
  task_environment()->FastForwardBy(kPdfLoadDelay - base::Milliseconds(1));

  EXPECT_CALL(page_,
              OnActiveAXTreeIDChanged(pdf.content_frame->GetAXTreeID(),
                                      pdf.content_frame->GetPageUkmSourceId(),
                                      /*is_pdf=*/true));
  task_environment()->FastForwardBy(base::Milliseconds(1));
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       DidStopLoading_StopObservingBeforeTimerFires_DoesNotSend) {
  SetUpFullPagePdf(/*attach_stream_manager=*/false);
  bridge_->ObserveWebContents(web_contents());
  SimulateDidStopLoading(web_contents());

  extensions::mime_handler::MimeHandlerStreamManager::Create(web_contents());
  bridge_->ObserveWebContents(nullptr);
  task_environment()->FastForwardBy(kPdfLoadDelay);
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       DidStopLoading_ReobserveBeforeTimerFires_StopsPendingTimer) {
  SetUpFullPagePdf(/*attach_stream_manager=*/false);
  bridge_->ObserveWebContents(web_contents());
  SimulateDidStopLoading(web_contents());

  extensions::mime_handler::MimeHandlerStreamManager::Create(web_contents());
  bridge_->ObserveWebContents(web_contents());
  task_environment()->FastForwardBy(kPdfLoadDelay);
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       DidStopLoading_SendActiveTreeBeforeTimerFires_StopsPendingTimer) {
  SetUpFullPagePdf(/*attach_stream_manager=*/false);
  bridge_->ObserveWebContents(web_contents());
  SimulateDidStopLoading(web_contents());

  // IsPdf() is still false, so the main frame tree is sent.
  EXPECT_CALL(page_, OnActiveAXTreeIDChanged(main_rfh()->GetAXTreeID(), _,
                                             /*is_pdf=*/false));
  bridge_->SendActiveTree();
  testing::Mock::VerifyAndClearExpectations(&page_);

  extensions::mime_handler::MimeHandlerStreamManager::Create(web_contents());
  task_environment()->FastForwardBy(kPdfLoadDelay);
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       ObserveWebContents_ResetsPdfFrameState) {
  PdfFrames pdf = SetUpFullPagePdf();
  bridge_->ObserveWebContents(web_contents());

  EXPECT_CALL(page_,
              OnActiveAXTreeIDChanged(pdf.content_frame->GetAXTreeID(),
                                      pdf.content_frame->GetPageUkmSourceId(),
                                      /*is_pdf=*/true));
  bridge_->SendActiveTree();
  testing::Mock::VerifyAndClearExpectations(&page_);

  SimulateDidStopLoading(web_contents());

  bridge_->ObserveWebContents(nullptr);
  bridge_->ObserveWebContents(web_contents());
  EXPECT_CALL(page_,
              OnActiveAXTreeIDChanged(pdf.content_frame->GetAXTreeID(),
                                      pdf.content_frame->GetPageUkmSourceId(),
                                      /*is_pdf=*/true));
  SimulateDidStopLoading(web_contents());
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       RenderFrameDeleted_PdfContentFrameCrashed_ResetsPdfFrameState) {
  PdfFrames pdf = SetUpFullPagePdf();
  content::RenderFrameHost* unrelated_subframe =
      AddSubframe(main_rfh(), "other", GURL(kCrossSiteUrl));
  ASSERT_NE(unrelated_subframe->GetProcess(), pdf.content_frame->GetProcess());
  bridge_->ObserveWebContents(web_contents());

  EXPECT_CALL(page_,
              OnActiveAXTreeIDChanged(pdf.content_frame->GetAXTreeID(),
                                      pdf.content_frame->GetPageUkmSourceId(),
                                      /*is_pdf=*/true));
  bridge_->SendActiveTree();
  testing::Mock::VerifyAndClearExpectations(&page_);

  // Crashing an unrelated frame does not clear the cached PDF frame state.
  static_cast<content::MockRenderProcessHost*>(unrelated_subframe->GetProcess())
      ->SimulateCrash();
  SimulateDidStopLoading(web_contents());

  // Crashing the PDF content frame clears the cached state so the next load
  // stop sends the PDF tree again.
  static_cast<content::MockRenderProcessHost*>(pdf.content_frame->GetProcess())
      ->SimulateCrash();
  EXPECT_CALL(page_,
              OnActiveAXTreeIDChanged(pdf.content_frame->GetAXTreeID(),
                                      pdf.content_frame->GetPageUkmSourceId(),
                                      /*is_pdf=*/true));
  SimulateDidStopLoading(web_contents());
}
#endif  // BUILDFLAG(ENABLE_PDF)

TEST_F(ReadAnythingAccessibilityBridgeTest,
       AccessibilityEventReceived_ObservedTree_ForwardsUpdatesAndEvents) {
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID tree_id = main_rfh()->GetAXTreeID();

  ui::AXNodeData root = MakeNode(1, ax::mojom::Role::kRootWebArea);
  ui::AXTreeUpdate update = MakeTreeUpdate(tree_id, root.id, {root});

  ui::AXEvent event;
  event.id = root.id;
  event.event_type = ax::mojom::Event::kLoadComplete;

  EXPECT_CALL(page_, AccessibilityEventReceived(tree_id, SizeIs(1), SizeIs(1)));
  bridge_->AccessibilityEventReceived(
      MakeUpdatesAndEvents(tree_id, {std::move(update)}, {event}));
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       AccessibilityEventReceived_WebUIPage_Dropped) {
  NavigateAndCommit(GURL("chrome://version/"));
  bridge_->ObserveWebContents(web_contents());

  ExpectAccessibilityEventDropped(main_rfh()->GetAXTreeID());
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       AccessibilityEventReceived_PrivilegedOriginOrPrecursor_Dropped) {
  bridge_->ObserveWebContents(web_contents());

  NavigateAndCommit(GURL(url::kAboutBlankURL));
  content::OverrideLastCommittedOrigin(
      main_rfh(), url::Origin::Create(GURL("chrome://version/")));
  ExpectAccessibilityEventDropped(main_rfh()->GetAXTreeID());

  NavigateAndCommit(GURL("data:text/html,secret"));
  content::OverrideLastCommittedOrigin(
      main_rfh(),
      url::Origin::Create(
          GURL("chrome-extension://abcdefghijklmnopabcdefghijklmnop/"))
          .DeriveNewOpaqueOrigin());
  ASSERT_TRUE(main_rfh()->GetLastCommittedOrigin().opaque());
  ExpectAccessibilityEventDropped(main_rfh()->GetAXTreeID());
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       AccessibilityEventReceived_UnobservedAndUnknownTrees_Dropped) {
  // No WebContents observed yet.
  ExpectAccessibilityEventDropped(main_rfh()->GetAXTreeID());
  ExpectAccessibilityEventDropped(ui::AXTreeID::CreateNewAXTreeID());

  bridge_->ObserveWebContents(web_contents());
  ExpectAccessibilityEventDropped(ui::AXTreeID::CreateNewAXTreeID());
  ExpectAccessibilityEventDropped(ui::AXTreeIDUnknown());

  // Tree from a different WebContents.
  std::unique_ptr<content::WebContents> other_contents =
      CreateTestWebContents();
  content::WebContentsTester::For(other_contents.get())
      ->NavigateAndCommit(GURL(kPageUrl));
  ExpectAccessibilityEventDropped(
      other_contents->GetPrimaryMainFrame()->GetAXTreeID());
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       AccessibilityEventReceived_SameOriginAndCrossOriginSubframes) {
  content::RenderFrameHost* same_origin_child =
      AddSubframe(main_rfh(), "same_origin", GURL(kSubframeUrl));
  content::RenderFrameHost* same_origin_grandchild =
      AddSubframe(same_origin_child, "grandchild", GURL(kSubframeUrl));
  content::RenderFrameHost* same_site_cross_origin = AddSubframe(
      main_rfh(), "same_site_cross_origin", GURL(kSameSiteCrossOriginUrl));
  content::RenderFrameHost* cross_site =
      AddSubframe(main_rfh(), "cross_site", GURL(kCrossSiteUrl));
  bridge_->ObserveWebContents(web_contents());

  ExpectAccessibilityEventForwarded(main_rfh()->GetAXTreeID());
  ExpectAccessibilityEventForwarded(same_origin_child->GetAXTreeID());
  ExpectAccessibilityEventForwarded(same_origin_grandchild->GetAXTreeID());
  ExpectAccessibilityEventDropped(same_site_cross_origin->GetAXTreeID());
  ExpectAccessibilityEventDropped(cross_site->GetAXTreeID());
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       AccessibilityEventReceived_OpaqueMainFrameSubframe_Dropped) {
  NavigateAndCommit(GURL("data:text/html,main"));
  content::RenderFrameHost* child =
      AddSubframe(main_rfh(), "child", GURL(url::kAboutSrcdocURL));
  const url::Origin& main_origin = main_rfh()->GetLastCommittedOrigin();
  ASSERT_TRUE(main_origin.opaque());
  ASSERT_TRUE(child->GetLastCommittedOrigin().IsSameOriginWith(main_origin));
  bridge_->ObserveWebContents(web_contents());

  ExpectAccessibilityEventForwarded(main_rfh()->GetAXTreeID());
  ExpectAccessibilityEventDropped(child->GetAXTreeID());
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       AccessibilityEventReceived_FileSchemeSubframe_Dropped) {
  NavigateAndCommit(GURL("file:///tmp/main.html"));
  content::RenderFrameHost* child =
      AddSubframe(main_rfh(), "child", GURL("file:///tmp/child.html"));
  bridge_->ObserveWebContents(web_contents());

  ExpectAccessibilityEventForwarded(main_rfh()->GetAXTreeID());
  ExpectAccessibilityEventDropped(child->GetAXTreeID());
}

#if BUILDFLAG(IS_CHROMEOS)
TEST_F(ReadAnythingAccessibilityBridgeTest,
       AccessibilityEventReceived_ExternalFileSchemeSubframe_Dropped) {
  const GURL main_url("externalfile:provider/main.html");
  NavigateAndCommit(main_url);
  ASSERT_EQ(main_rfh()->GetLastCommittedURL(), main_url);
  // Use about:srcdoc (which inherits the externalfile: origin) to avoid a
  // renderer-initiated externalfile: navigation in unit tests.
  content::RenderFrameHost* child =
      AddSubframe(main_rfh(), "child", GURL(url::kAboutSrcdocURL));
  const url::Origin& main_origin = main_rfh()->GetLastCommittedOrigin();
  ASSERT_EQ(main_origin.scheme(), content::kExternalFileScheme);
  ASSERT_TRUE(child->GetLastCommittedOrigin().IsSameOriginWith(main_origin));
  bridge_->ObserveWebContents(web_contents());

  ExpectAccessibilityEventForwarded(main_rfh()->GetAXTreeID());
  ExpectAccessibilityEventDropped(child->GetAXTreeID());
}
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
TEST_F(ReadAnythingAccessibilityBridgeTest,
       AccessibilityEventReceived_WhatsNewEmbeddedContentFrame) {
  NavigateAndCommit(GURL(chrome::kChromeUIWhatsNewURL));
  content::RenderFrameHost* google_child =
      AddSubframe(main_rfh(), "whats_new_content",
                  GURL("https://www.google.com/chrome/whats-new/"));
  content::RenderFrameHost* google_grandchild =
      AddSubframe(google_child, "nested_google",
                  GURL("https://www.google.com/chrome/whats-new/nested"));
  content::RenderFrameHost* other_child =
      AddSubframe(main_rfh(), "other", GURL(kCrossSiteUrl));
  bridge_->ObserveWebContents(web_contents());

  const ui::AXTreeID whats_new_tree_id = main_rfh()->GetAXTreeID();
  const ui::AXTreeID google_child_tree_id = google_child->GetAXTreeID();
  ExpectAccessibilityEventForwarded(whats_new_tree_id);
  ExpectAccessibilityEventForwarded(google_child_tree_id);
  ExpectAccessibilityEventDropped(google_grandchild->GetAXTreeID());
  ExpectAccessibilityEventDropped(other_child->GetAXTreeID());

  // Navigating away destroys the forwarded chrome://whats-new frames.
  EXPECT_CALL(page_, OnAXTreeDestroyed(whats_new_tree_id));
  EXPECT_CALL(page_, OnAXTreeDestroyed(google_child_tree_id));
  NavigateAndCommit(GURL(kPageUrl));
  testing::Mock::VerifyAndClearExpectations(&page_);

  // A google.com child is not allowed under a non-WhatsNew main frame.
  content::RenderFrameHost* non_whats_new_google_child =
      AddSubframe(main_rfh(), "google", GURL("https://www.google.com/"));
  ExpectAccessibilityEventDropped(non_whats_new_google_child->GetAXTreeID());
}
#endif  // BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)

#if BUILDFLAG(ENABLE_PDF)
TEST_F(ReadAnythingAccessibilityBridgeTest,
       AccessibilityEventReceived_FullPagePdf_ForwardsPdfFramesOnly) {
  NavigateToFullPagePdf(web_contents());
  bridge_->ObserveWebContents(web_contents());
  ExpectAccessibilityEventDropped(main_rfh()->GetAXTreeID());

  bridge_->ObserveWebContents(nullptr);
  content::RenderFrameHost* extension_host = AddPdfExtensionFrame(main_rfh());
  content::RenderFrameHost* content_frame = AddPdfContentFrame(extension_host);
  content::RenderFrameHost* unrelated_child =
      AddSubframe(main_rfh(), "other", GURL(kCrossSiteUrl));
  bridge_->ObserveWebContents(web_contents());

  ExpectAccessibilityEventForwarded(extension_host->GetAXTreeID());
  ExpectAccessibilityEventForwarded(content_frame->GetAXTreeID());
  ExpectAccessibilityEventDropped(main_rfh()->GetAXTreeID());
  ExpectAccessibilityEventDropped(unrelated_child->GetAXTreeID());
}
#endif  // BUILDFLAG(ENABLE_PDF)

TEST_F(ReadAnythingAccessibilityBridgeTest,
       TreeRemoved_OnlyForwardsSentTreesOnce) {
  bridge_->ObserveWebContents(web_contents());
  auto* registry = ui::AXActionHandlerRegistry::GetInstance();

  // Unknown and dropped trees are not forwarded on removal.
  const ui::AXTreeID unknown_id = ui::AXTreeID::CreateNewAXTreeID();
  registry->RemoveAXTreeID(unknown_id);

  const ui::AXTreeID dropped_id = ui::AXTreeID::CreateNewAXTreeID();
  ExpectAccessibilityEventDropped(dropped_id);
  registry->RemoveAXTreeID(dropped_id);

  // Main frame sent via SendActiveTree is forwarded once.
  const ui::AXTreeID main_tree_id = main_rfh()->GetAXTreeID();
  EXPECT_CALL(page_,
              OnActiveAXTreeIDChanged(main_tree_id, _, /*is_pdf=*/false));
  bridge_->SendActiveTree();
  testing::Mock::VerifyAndClearExpectations(&page_);

  EXPECT_CALL(page_, OnAXTreeDestroyed(main_tree_id));
  registry->RemoveAXTreeID(main_tree_id);
  testing::Mock::VerifyAndClearExpectations(&page_);

  // Duplicate removal is ignored.
  registry->RemoveAXTreeID(main_tree_id);

  // Same-origin subframe sent via AccessibilityEventReceived is forwarded once.
  content::RenderFrameHost* subframe =
      AddSubframe(main_rfh(), "child", GURL(kSubframeUrl));
  const ui::AXTreeID subframe_tree_id = subframe->GetAXTreeID();
  ExpectAccessibilityEventForwarded(subframe_tree_id);

  EXPECT_CALL(page_, OnAXTreeDestroyed(subframe_tree_id));
  registry->RemoveAXTreeID(subframe_tree_id);
  testing::Mock::VerifyAndClearExpectations(&page_);

  registry->RemoveAXTreeID(subframe_tree_id);
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnSelectionChange_NotObservedTree_Rejected) {
  ExpectSelectionResult(main_rfh()->GetAXTreeID(),
                        ReadAnythingRendererRequestResult::kNotObservedTree);

  bridge_->ObserveWebContents(web_contents());
  ExpectSelectionResult(ui::AXTreeID::CreateNewAXTreeID(),
                        ReadAnythingRendererRequestResult::kNotObservedTree);

  content::RenderFrameHost* cross_site =
      AddSubframe(main_rfh(), "cross_site", GURL(kCrossSiteUrl));
  ExpectSelectionResult(cross_site->GetAXTreeID(),
                        ReadAnythingRendererRequestResult::kNotObservedTree);
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnSelectionChange_DisallowedPageTypes_Rejected) {
  bridge_->ObserveWebContents(web_contents());

  NavigateAndCommit(GURL("data:text/html,hello"));
  ExpectSelectionResult(
      main_rfh()->GetAXTreeID(),
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType);

  NavigateAndCommit(GURL("file:///tmp/page.html"));
  ExpectSelectionResult(
      main_rfh()->GetAXTreeID(),
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType);

  content::NavigationSimulator::NavigateAndFailFromBrowser(
      web_contents(), GURL(kPageUrl), net::ERR_CONNECTION_REFUSED);
  ASSERT_TRUE(main_rfh()->IsErrorDocument());
  ExpectSelectionResult(
      main_rfh()->GetAXTreeID(),
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType);
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnSelectionChange_AllowedPageTypes) {
  content::RenderFrameHost* same_origin =
      AddSubframe(main_rfh(), "same_origin", GURL(kSubframeUrl));
  bridge_->ObserveWebContents(web_contents());

  ExpectSelectionResult(main_rfh()->GetAXTreeID(),
                        ReadAnythingRendererRequestResult::kAllowed);
  ExpectSelectionResult(same_origin->GetAXTreeID(),
                        ReadAnythingRendererRequestResult::kAllowed);
}

#if BUILDFLAG(ENABLE_PDF)
TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnSelectionChange_FullPagePdfFrames_Allowed) {
  PdfFrames pdf = SetUpFullPagePdf();
  bridge_->ObserveWebContents(web_contents());

  ExpectSelectionResult(pdf.extension_host->GetAXTreeID(),
                        ReadAnythingRendererRequestResult::kAllowed);
  ExpectSelectionResult(pdf.content_frame->GetAXTreeID(),
                        ReadAnythingRendererRequestResult::kAllowed);
  ExpectSelectionResult(main_rfh()->GetAXTreeID(),
                        ReadAnythingRendererRequestResult::kNotObservedTree);
}
#endif  // BUILDFLAG(ENABLE_PDF)

TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnSelectionChange_InvalidNodeIds_Rejected) {
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID tree_id = main_rfh()->GetAXTreeID();

  fake_render_accessibility_->ClearActions();
  EXPECT_FALSE(bridge_->OnSelectionChange(
      tree_id, ui::kFirstGeneratedBrowserNodeID, 0, /*focus_node_id=*/2, 5));
  EXPECT_FALSE(bridge_->OnSelectionChange(
      tree_id, ui::kInitialEmptyDocumentRootNodeID, 0, /*focus_node_id=*/2, 5));
  EXPECT_FALSE(bridge_->OnSelectionChange(tree_id, /*anchor_node_id=*/1, 0,
                                          ui::kFirstGeneratedBrowserNodeID, 5));
  EXPECT_FALSE(bridge_->OnSelectionChange(tree_id, /*anchor_node_id=*/1, 0,
                                          ui::kLastGeneratedBrowserNodeID, 5));
  task_environment()->RunUntilIdle();
  EXPECT_THAT(fake_render_accessibility_->actions(), IsEmpty());
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnLinkClicked_NotObservedOrDisallowedPageType_Rejected) {
  ExpectLinkClickResult(main_rfh()->GetAXTreeID(), /*node_id=*/2,
                        ReadAnythingRendererRequestResult::kNotObservedTree);

  bridge_->ObserveWebContents(web_contents());
  content::RenderFrameHost* cross_site =
      AddSubframe(main_rfh(), "cross_site", GURL(kCrossSiteUrl));
  ExpectLinkClickResult(cross_site->GetAXTreeID(), /*node_id=*/2,
                        ReadAnythingRendererRequestResult::kNotObservedTree);

  NavigateAndCommit(GURL("data:text/html,hello"));
  ExpectLinkClickResult(
      main_rfh()->GetAXTreeID(), /*node_id=*/2,
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType);
}

TEST_F(ReadAnythingAccessibilityBridgeTest, OnLinkClicked_LinkNodeValidation) {
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID tree_id = main_rfh()->GetAXTreeID();

  // Rejected before any tree updates have been applied.
  ExpectLinkClickResult(
      tree_id, /*node_id=*/2,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode);

  ui::AXNodeData root = MakeNode(1, ax::mojom::Role::kRootWebArea);
  root.child_ids = {2, 3, 4, 5, 6};
  ExpectAccessibilityEventForwarded(
      tree_id,
      {MakeTreeUpdate(
          tree_id, root.id,
          {
              root,
              MakeNode(2, ax::mojom::Role::kLink, "https://example.test/"),
              MakeNode(3, ax::mojom::Role::kLink, "http://example.test/"),
              MakeNode(4, ax::mojom::Role::kButton, "https://example.test/"),
              MakeNode(5, ax::mojom::Role::kLink),
              MakeNode(6, ax::mojom::Role::kLink, "javascript:void(0)"),
          })});

  ExpectLinkClickResult(tree_id, /*node_id=*/2,
                        ReadAnythingRendererRequestResult::kAllowed);
  ExpectLinkClickResult(tree_id, /*node_id=*/3,
                        ReadAnythingRendererRequestResult::kAllowed);
  ExpectLinkClickResult(
      tree_id, /*node_id=*/4,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode);
  ExpectLinkClickResult(
      tree_id, /*node_id=*/5,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode);
  ExpectLinkClickResult(
      tree_id, /*node_id=*/6,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode);
  ExpectLinkClickResult(
      tree_id, /*node_id=*/99,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode);
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnLinkClicked_InvalidNodeId_DoesNotDispatch) {
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID tree_id = main_rfh()->GetAXTreeID();

  ui::AXNodeData root = MakeNode(1, ax::mojom::Role::kRootWebArea);
  root.child_ids = {ui::kFirstGeneratedBrowserNodeID};
  ExpectAccessibilityEventForwarded(
      tree_id, {MakeTreeUpdate(tree_id, root.id,
                               {root, MakeNode(ui::kFirstGeneratedBrowserNodeID,
                                               ax::mojom::Role::kLink,
                                               "https://example.test/")})});

  fake_render_accessibility_->ClearActions();
  bridge_->OnLinkClicked(tree_id, ui::kFirstGeneratedBrowserNodeID);
  task_environment()->RunUntilIdle();
  EXPECT_THAT(fake_render_accessibility_->actions(), IsEmpty());
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnLinkClicked_ClearedSubtreeAndRemovedTree) {
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID tree_id = main_rfh()->GetAXTreeID();

  ui::AXNodeData root = MakeNode(1, ax::mojom::Role::kRootWebArea);
  root.child_ids = {2, 4};
  ui::AXNodeData container = MakeNode(2, ax::mojom::Role::kParagraph);
  container.child_ids = {3};
  ExpectAccessibilityEventForwarded(
      tree_id,
      {MakeTreeUpdate(
          tree_id, root.id,
          {
              root,
              container,
              MakeNode(3, ax::mojom::Role::kLink, "https://example.test/1"),
              MakeNode(4, ax::mojom::Role::kLink, "https://example.test/2"),
          })});

  ExpectLinkClickResult(tree_id, /*node_id=*/3,
                        ReadAnythingRendererRequestResult::kAllowed);
  ExpectLinkClickResult(tree_id, /*node_id=*/4,
                        ReadAnythingRendererRequestResult::kAllowed);

  // Clearing the container removes its descendants, even though the update
  // only sends the container itself again.
  ui::AXTreeUpdate clear_update;
  clear_update.node_id_to_clear = 2;
  clear_update.nodes = {MakeNode(2, ax::mojom::Role::kParagraph)};
  ExpectAccessibilityEventForwarded(tree_id, {std::move(clear_update)});

  ExpectLinkClickResult(
      tree_id, /*node_id=*/3,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode);
  ExpectLinkClickResult(tree_id, /*node_id=*/4,
                        ReadAnythingRendererRequestResult::kAllowed);

  // TreeRemoved() drops the observed tree copy. Call directly so `tree_id`
  // remains registered with RenderFrameHost::FromAXTreeID() and the check
  // reaches IsAllowedLinkNode().
  EXPECT_CALL(page_, OnAXTreeDestroyed(tree_id));
  bridge_->TreeRemoved(tree_id);
  testing::Mock::VerifyAndClearExpectations(&page_);

  ExpectLinkClickResult(
      tree_id, /*node_id=*/4,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode);
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnLinkClicked_SkipsRootlessUpdateOnEmptyTree) {
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID tree_id = main_rfh()->GetAXTreeID();

  // Rootless incremental updates arriving before any full tree are skipped
  // without crashing or populating the tree.
  ui::AXTreeUpdate rootless_update;
  rootless_update.nodes = {
      MakeNode(2, ax::mojom::Role::kLink, "https://example.test/")};
  ExpectAccessibilityEventForwarded(tree_id, {rootless_update});
  ExpectLinkClickResult(
      tree_id, /*node_id=*/2,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode);

  // A later rooted update in the same batch still initializes the tree.
  ui::AXNodeData root = MakeNode(1, ax::mojom::Role::kRootWebArea);
  root.child_ids = {2};
  ExpectAccessibilityEventForwarded(
      tree_id, {rootless_update,
                MakeTreeUpdate(tree_id, root.id,
                               {root, MakeNode(2, ax::mojom::Role::kLink,
                                               "https://example.test/")})});
  ExpectLinkClickResult(tree_id, /*node_id=*/2,
                        ReadAnythingRendererRequestResult::kAllowed);

  // After TreeRemoved(), a late rootless update is also skipped.
  EXPECT_CALL(page_, OnAXTreeDestroyed(tree_id));
  bridge_->TreeRemoved(tree_id);
  testing::Mock::VerifyAndClearExpectations(&page_);

  ExpectAccessibilityEventForwarded(tree_id, {rootless_update});
  ExpectLinkClickResult(
      tree_id, /*node_id=*/2,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode);
}

#if !AX_FAIL_FAST_BUILD()
TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnLinkClicked_InvalidTreeUpdate_DropsTree) {
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID tree_id = main_rfh()->GetAXTreeID();

  ui::AXNodeData root = MakeNode(1, ax::mojom::Role::kRootWebArea);
  root.child_ids = {2};
  ExpectAccessibilityEventForwarded(
      tree_id, {MakeTreeUpdate(tree_id, root.id,
                               {root, MakeNode(2, ax::mojom::Role::kLink,
                                               "https://example.test/")})});
  ExpectLinkClickResult(tree_id, /*node_id=*/2,
                        ReadAnythingRendererRequestResult::kAllowed);

  // An update that fails to unserialize drops the tree until a full update
  // replaces it.
  ui::AXTreeUpdate bad_update;
  bad_update.nodes = {MakeNode(99, ax::mojom::Role::kParagraph)};
  ExpectAccessibilityEventForwarded(tree_id, {std::move(bad_update)});

  ExpectLinkClickResult(
      tree_id, /*node_id=*/2,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode);

  ExpectAccessibilityEventForwarded(
      tree_id, {MakeTreeUpdate(tree_id, root.id,
                               {root, MakeNode(2, ax::mojom::Role::kLink,
                                               "https://example.test/")})});
  ExpectLinkClickResult(tree_id, /*node_id=*/2,
                        ReadAnythingRendererRequestResult::kAllowed);
}
#endif  // !AX_FAIL_FAST_BUILD()

TEST_F(ReadAnythingAccessibilityBridgeTest, OnCopy_ValidatesFocusedFrame) {
  ExpectCopyResult(ReadAnythingRendererRequestResult::kNotObservedTree);

  content::RenderFrameHost* same_origin =
      AddSubframe(main_rfh(), "same_origin", GURL(kSubframeUrl));
  content::RenderFrameHost* cross_site =
      AddSubframe(main_rfh(), "cross_site", GURL(kCrossSiteUrl));
  bridge_->ObserveWebContents(web_contents());

  // Unfocused tab falls back to the primary main frame.
  ExpectCopyResult(ReadAnythingRendererRequestResult::kAllowed);

  FocusWebContentsOnFrame(same_origin);
  ExpectCopyResult(ReadAnythingRendererRequestResult::kAllowed);

  FocusWebContentsOnFrame(cross_site);
  ExpectCopyResult(ReadAnythingRendererRequestResult::kNotObservedTree);

  NavigateAndCommit(GURL("data:text/html,hello"));
  ExpectCopyResult(
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType);
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnCollapseSelection_ValidatesFocusedFrame) {
  ExpectCollapseSelectionResult(
      ReadAnythingRendererRequestResult::kNotObservedTree);

  content::RenderFrameHost* same_origin =
      AddSubframe(main_rfh(), "same_origin", GURL(kSubframeUrl));
  content::RenderFrameHost* cross_site =
      AddSubframe(main_rfh(), "cross_site", GURL(kCrossSiteUrl));
  bridge_->ObserveWebContents(web_contents());

  // Unfocused tab falls back to the primary main frame.
  ExpectCollapseSelectionResult(ReadAnythingRendererRequestResult::kAllowed);

  FocusWebContentsOnFrame(same_origin);
  ExpectCollapseSelectionResult(ReadAnythingRendererRequestResult::kAllowed);

  FocusWebContentsOnFrame(cross_site);
  ExpectCollapseSelectionResult(
      ReadAnythingRendererRequestResult::kNotObservedTree);

  NavigateAndCommit(GURL("data:text/html,hello"));
  ExpectCollapseSelectionResult(
      ReadAnythingRendererRequestResult::kDisallowedActionOnPageType);
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnImageDataRequested_RejectedOrInvalidNodeId) {
  FakeImageDownloader downloader;
  downloader.OverrideOnFrame(main_rfh());

  {
    base::HistogramTester histogram_tester;
    bridge_->OnImageDataRequested(main_rfh()->GetAXTreeID(),
                                  /*target_node_id=*/1);
    histogram_tester.ExpectUniqueSample(
        kImageRequestHistogram,
        ReadAnythingRendererRequestResult::kNotObservedTree, 1);
  }

  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID tree_id = main_rfh()->GetAXTreeID();
  ForwardTreeWithChildren(
      tree_id, {MakeImageNode(7, "img"),
                MakeImageNode(ui::kFirstGeneratedBrowserNodeID, "img")});
  bridge_->OnImageDataRequested(tree_id, ui::kFirstGeneratedBrowserNodeID);
  bridge_->OnImageDataRequested(tree_id, ui::kInitialEmptyDocumentRootNodeID);
  // A valid request on the same Mojo pipe confirms neither invalid ID was sent.
  bridge_->OnImageDataRequested(tree_id, /*target_node_id=*/7);
  downloader.WaitForRequest();
  EXPECT_THAT(downloader.requested_node_ids(), ElementsAre(7));
  downloader.Reply(/*http_status_code=*/200, {}, {});

  // Navigating away may destroy the forwarded tree.
  EXPECT_CALL(page_, OnAXTreeDestroyed(tree_id)).Times(testing::AtMost(1));
  NavigateAndCommit(GURL("data:text/html,hello"));
  {
    base::HistogramTester histogram_tester;
    bridge_->OnImageDataRequested(main_rfh()->GetAXTreeID(),
                                  /*target_node_id=*/1);
    histogram_tester.ExpectUniqueSample(
        kImageRequestHistogram,
        ReadAnythingRendererRequestResult::kDisallowedActionOnPageType, 1);
  }
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnImageDataRequested_ImageNodeValidation) {
  FakeImageDownloader downloader;
  downloader.OverrideOnFrame(main_rfh());
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID tree_id = main_rfh()->GetAXTreeID();

  // Rejected before any tree updates have been applied.
  ExpectImageRequestResult(
      tree_id, /*node_id=*/2,
      ReadAnythingRendererRequestResult::kDisallowedActionOnNode);

  ui::AXNodeData ignored_img = MakeImageNode(7, "img");
  ignored_img.AddState(ax::mojom::State::kIgnored);
  ui::AXNodeData invisible_img = MakeImageNode(8, "img");
  invisible_img.AddState(ax::mojom::State::kInvisible);
  ForwardTreeWithChildren(
      tree_id, {
                   MakeImageNode(2, "img"),
                   // <video>, <canvas> and other elements with role="img" are
                   // not downloadable images.
                   MakeImageNode(3, "video"),
                   MakeImageNode(4, "canvas"),
                   MakeImageNode(5, "div"),
                   // Untagged image nodes are only allowed in PDFs.
                   MakeImageNode(6, /*html_tag=*/""),
                   ignored_img,
                   invisible_img,
                   MakeImageNode(9, "video", ax::mojom::Role::kVideo),
               });

  for (ui::AXNodeID node_id : {3, 4, 5, 6, 7, 8, 9, 99}) {
    SCOPED_TRACE(node_id);
    ExpectImageRequestResult(
        tree_id, node_id,
        ReadAnythingRendererRequestResult::kDisallowedActionOnNode);
  }

  // Only the <img> request reaches the renderer.
  ExpectImageRequestResult(tree_id, /*node_id=*/2,
                           ReadAnythingRendererRequestResult::kAllowed);
  downloader.WaitForRequest();
  EXPECT_THAT(downloader.requested_node_ids(), ElementsAre(2));
  downloader.Reply(/*http_status_code=*/200, {}, {});
  FlushImageDownloaderReplies(tree_id, downloader);
}

#if BUILDFLAG(ENABLE_PDF)
TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnImageDataRequested_PdfDocument_ImageNodeValidation) {
  PdfFrames pdf = SetUpFullPagePdf();
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID pdf_tree_id = pdf.content_frame->GetAXTreeID();
  ForwardTreeWithChildren(
      pdf_tree_id,
      {MakeImageNode(2, "img"), MakeNode(3, ax::mojom::Role::kParagraph)});

  // PDF images have no HTML tag, so tagged nodes and non-images are rejected.
  for (ui::AXNodeID node_id : {2, 3}) {
    SCOPED_TRACE(node_id);
    ExpectImageRequestResult(
        pdf_tree_id, node_id,
        ReadAnythingRendererRequestResult::kDisallowedActionOnNode);
  }
}
#endif  // BUILDFLAG(ENABLE_PDF)

TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnImageDataRequested_DownloadSuccessAndFailures) {
  FakeImageDownloader downloader;
  downloader.OverrideOnFrame(main_rfh());
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID tree_id = main_rfh()->GetAXTreeID();
  ForwardTreeWithChildren(tree_id,
                          {MakeImageNode(7, "img"), MakeImageNode(8, "img"),
                           MakeImageNode(9, "img"), MakeImageNode(10, "img")});

  // HTTP 200 with a valid bitmap forwards to `page_`.
  {
    base::HistogramTester histogram_tester;
    bridge_->OnImageDataRequested(tree_id, /*target_node_id=*/7);
    histogram_tester.ExpectUniqueSample(
        kImageRequestHistogram, ReadAnythingRendererRequestResult::kAllowed, 1);
    downloader.WaitForRequest();
    EXPECT_THAT(downloader.requested_node_ids(), ElementsAre(7));

    base::RunLoop run_loop;
    EXPECT_CALL(page_, OnImageDataDownloaded(tree_id, 7, _))
        .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
    downloader.Reply(/*http_status_code=*/200, {MakeValidBitmap()},
                     {gfx::Size(10, 10)});
    run_loop.Run();
    testing::Mock::VerifyAndClearExpectations(&page_);
  }

  // Status 0 (data URL) with a valid bitmap also forwards.
  {
    bridge_->OnImageDataRequested(tree_id, /*target_node_id=*/8);
    downloader.WaitForRequest();
    base::RunLoop run_loop;
    EXPECT_CALL(page_, OnImageDataDownloaded(tree_id, 8, _))
        .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
    downloader.Reply(/*http_status_code=*/0, {MakeValidBitmap()},
                     {gfx::Size(10, 10)});
    run_loop.Run();
    testing::Mock::VerifyAndClearExpectations(&page_);
  }

  // Failed HTTP status and empty bitmaps are not forwarded.
  bridge_->OnImageDataRequested(tree_id, /*target_node_id=*/9);
  downloader.WaitForRequest();
  downloader.Reply(/*http_status_code=*/404, {MakeValidBitmap()},
                   {gfx::Size(10, 10)});

  bridge_->OnImageDataRequested(tree_id, /*target_node_id=*/10);
  downloader.WaitForRequest();
  downloader.Reply(/*http_status_code=*/200, {}, {});
  FlushImageDownloaderReplies(tree_id, downloader);
}

TEST_F(
    ReadAnythingAccessibilityBridgeTest,
    OnImageDataRequested_StoppedObservingBeforeDownloadCompletes_DoesNotForward) {
  content::RenderFrameHost* same_origin =
      AddSubframe(main_rfh(), "same_origin", GURL(kSubframeUrl));
  FakeImageDownloader downloader;
  downloader.OverrideOnFrame(same_origin);
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID subframe_tree_id = same_origin->GetAXTreeID();
  ForwardTreeWithChildren(subframe_tree_id, {MakeImageNode(2, "img")});

  bridge_->OnImageDataRequested(subframe_tree_id, /*target_node_id=*/2);
  downloader.WaitForRequest();

  bridge_->ObserveWebContents(nullptr);

  // Completing the download after observation stops must not forward.
  downloader.Reply(/*http_status_code=*/200, {MakeValidBitmap()},
                   {gfx::Size(10, 10)});
  FlushImageDownloaderReplies(subframe_tree_id, downloader);
}

TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnImageDataRequested_BridgeDestroyedBeforeDownloadCompletes_NoCrash) {
  FakeImageDownloader downloader;
  downloader.OverrideOnFrame(main_rfh());
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID tree_id = main_rfh()->GetAXTreeID();
  ForwardTreeWithChildren(tree_id, {MakeImageNode(2, "img")});

  bridge_->OnImageDataRequested(tree_id, /*target_node_id=*/2);
  downloader.WaitForRequest();

  bridge_.reset();
  downloader.Reply(/*http_status_code=*/200, {MakeValidBitmap()},
                   {gfx::Size(10, 10)});
  FlushImageDownloaderReplies(tree_id, downloader);
}

#if BUILDFLAG(ENABLE_PDF)
TEST_F(ReadAnythingAccessibilityBridgeTest,
       OnImageDataRequested_PdfDocument_ForwardsValidBitmapAndSkipsEmpty) {
  base::test::ScopedFeatureList feature_list(
      features::kPdfAccessibilityHeuristicEnhancements);
  PdfFrames pdf = SetUpFullPagePdf();
  FakePdfAccessibility pdf_accessibility;
  pdf_accessibility.AttachToFrame(pdf.content_frame);
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID pdf_tree_id = pdf.content_frame->GetAXTreeID();
  ForwardTreeWithChildren(pdf_tree_id, {MakeImageNode(42, /*html_tag=*/""),
                                        MakeImageNode(43, /*html_tag=*/"")});

  bridge_->OnImageDataRequested(pdf_tree_id, /*target_node_id=*/42);
  pdf_accessibility.WaitForRequest();
  EXPECT_EQ(pdf_accessibility.last_ax_node_id(), 42);
  {
    base::RunLoop run_loop;
    EXPECT_CALL(page_, OnImageDataDownloaded(pdf_tree_id, 42, _))
        .WillOnce(base::test::RunClosure(run_loop.QuitClosure()));
    pdf_accessibility.Reply(MakeValidBitmap());
    run_loop.Run();
    testing::Mock::VerifyAndClearExpectations(&page_);
  }

  // An empty bitmap must not be forwarded to `page_`.
  bridge_->OnImageDataRequested(pdf_tree_id, /*target_node_id=*/43);
  pdf_accessibility.WaitForRequest();
  pdf_accessibility.Reply(SkBitmap());
  FlushPdfAccessibilityReplies(pdf.content_frame, pdf_accessibility);
}

TEST_F(
    ReadAnythingAccessibilityBridgeTest,
    OnImageDataRequested_PdfDocument_StoppedObservingBeforeCallback_DoesNotForward) {
  base::test::ScopedFeatureList feature_list(
      features::kPdfAccessibilityHeuristicEnhancements);
  PdfFrames pdf = SetUpFullPagePdf();
  FakePdfAccessibility pdf_accessibility;
  pdf_accessibility.AttachToFrame(pdf.content_frame);
  bridge_->ObserveWebContents(web_contents());
  const ui::AXTreeID pdf_tree_id = pdf.content_frame->GetAXTreeID();
  ForwardTreeWithChildren(pdf_tree_id, {MakeImageNode(2, /*html_tag=*/"")});

  bridge_->OnImageDataRequested(pdf_tree_id, /*target_node_id=*/2);
  pdf_accessibility.WaitForRequest();

  bridge_->ObserveWebContents(nullptr);

  // Completing the fetch after observation stops must not forward.
  pdf_accessibility.Reply(MakeValidBitmap());
  FlushPdfAccessibilityReplies(pdf.content_frame, pdf_accessibility);
}
#endif  // BUILDFLAG(ENABLE_PDF)

}  // namespace
