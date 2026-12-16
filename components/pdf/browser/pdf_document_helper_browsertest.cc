// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/pdf/browser/pdf_document_helper.h"

#include <stdint.h>

#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/weak_ptr.h"
#include "base/test/metrics/user_action_tester.h"
#include "base/test/test_future.h"
#include "build/build_config.h"
#include "components/pdf/browser/pdf_document_helper_client.h"
#include "components/pdf/common/pdf_accessibility.mojom.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/touch_selection_controller_client_manager.h"
#include "content/public/browser/web_contents.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/content_browser_test.h"
#include "content/public/test/content_browser_test_utils.h"
#include "content/shell/browser/shell.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/scoped_interface_endpoint_handle.h"
#include "pdf/mojom/pdf.mojom.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size_f.h"
#include "ui/gfx/geometry/vector2d_f.h"
#include "ui/gfx/selection_bound.h"
#include "ui/touch_selection/touch_editing_controller.h"

namespace pdf {

namespace {

using ::testing::NiceMock;

class FakePdfListener : public pdf::mojom::PdfListener {
 public:
  FakePdfListener() = default;
  FakePdfListener(const FakePdfListener&) = delete;
  FakePdfListener& operator=(const FakePdfListener&) = delete;
  ~FakePdfListener() override = default;

  MOCK_METHOD(void, SetCaretPosition, (const gfx::PointF&), (override));
  MOCK_METHOD(void, MoveRangeSelectionExtent, (const gfx::PointF&), (override));
  MOCK_METHOD(void, SetSelectionBase, (const gfx::PointF&), (override));
  MOCK_METHOD(void,
              GetPdfBytes,
              (uint32_t, GetPdfBytesCallback callback),
              (override));
  MOCK_METHOD(void,
              GetPageText,
              (int32_t, GetPageTextCallback callback),
              (override));
  MOCK_METHOD(void,
              GetMostVisiblePageIndex,
              (GetMostVisiblePageIndexCallback callback),
              (override));
  MOCK_METHOD(void,
              HasMeaningfulText,
              (HasMeaningfulTextCallback callback),
              (override));
  MOCK_METHOD(void,
              HasJavaScript,
              (HasJavaScriptCallback callback),
              (override));
  MOCK_METHOD(void,
              IsPasswordProtected,
              (IsPasswordProtectedCallback callback),
              (override));
#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
  MOCK_METHOD(void,
              GetSaveDataBufferHandlerForDrive,
              (pdf::mojom::SaveRequestType,
               GetSaveDataBufferHandlerForDriveCallback callback),
              (override));
#endif  // BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
};

class FakePdfAccessibility : public pdf::mojom::PdfAccessibility {
 public:
  FakePdfAccessibility() = default;
  FakePdfAccessibility(const FakePdfAccessibility&) = delete;
  FakePdfAccessibility& operator=(const FakePdfAccessibility&) = delete;
  ~FakePdfAccessibility() override = default;

  void BindReceiver(mojo::ScopedInterfaceEndpointHandle handle) {
    receiver_.reset();
    receiver_.Bind(mojo::PendingAssociatedReceiver<
                   pdf::mojom::PdfAccessibility>(std::move(handle)));
    if (!bound_future_.IsReady()) {
      bound_future_.SetValue();
    }
  }

  void ResetReceiver() { receiver_.reset(); }

  void WaitUntilBoundAndFlush() {
    if (!receiver_.is_bound()) {
      ASSERT_TRUE(bound_future_.Wait());
    }
    receiver_.FlushForTesting();
  }

  base::WeakPtr<FakePdfAccessibility> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

  MOCK_METHOD(void,
              GetImageForNode,
              (int32_t, GetImageForNodeCallback callback),
              (override));
  MOCK_METHOD(void,
              SetBlockHighlight,
              (int32_t, uint32_t, int32_t, uint32_t),
              (override));
  MOCK_METHOD(void, ClearBlockHighlight, (), (override));

 private:
  mojo::AssociatedReceiver<pdf::mojom::PdfAccessibility> receiver_{this};
  base::test::TestFuture<void> bound_future_;
  base::WeakPtrFactory<FakePdfAccessibility> weak_ptr_factory_{this};
};

class TestPDFDocumentHelperClient : public PDFDocumentHelperClient {
 public:
  TestPDFDocumentHelperClient() = default;
  TestPDFDocumentHelperClient(const TestPDFDocumentHelperClient&) = delete;
  TestPDFDocumentHelperClient& operator=(const TestPDFDocumentHelperClient&) =
      delete;
  ~TestPDFDocumentHelperClient() override = default;

  const gfx::SelectionBound& GetSelectionBoundStart() const { return start_; }
  const gfx::SelectionBound& GetSelectionBoundEnd() const { return end_; }

 private:
  // PDFDocumentHelperClient:
  void OnDidScroll(const gfx::SelectionBound& start,
                   const gfx::SelectionBound& end) override {
    start_ = start;
    end_ = end;
  }

 private:
  // The last bounds reported by PDFDocumentHelper.
  gfx::SelectionBound start_;
  gfx::SelectionBound end_;
};

}  // namespace

class PDFDocumentHelperTest : public content::ContentBrowserTest {
 public:
  PDFDocumentHelperTest() = default;
  ~PDFDocumentHelperTest() override = default;

 protected:
  void SelectionChanged(const gfx::PointF& left,
                        int32_t left_height,
                        const gfx::PointF& right,
                        int32_t right_height) {
    pdf_document_helper()->SelectionChanged(left, left_height, right,
                                            right_height);
  }

  content::RenderFrameHost* GetPrimaryMainFrame() {
    return shell()->web_contents()->GetPrimaryMainFrame();
  }

  PDFDocumentHelper* pdf_document_helper() {
    return PDFDocumentHelper::GetForCurrentDocument(GetPrimaryMainFrame());
  }

  content::RenderWidgetHostView* GetRenderWidgetHostView() {
    return shell()->web_contents()->GetRenderWidgetHostView();
  }

  TestPDFDocumentHelperClient* client() { return client_; }

  void SetAccessibility(FakePdfAccessibility& accessibility) {
    GetPrimaryMainFrame()
        ->GetRemoteAssociatedInterfaces()
        ->OverrideBinderForTesting(
            pdf::mojom::PdfAccessibility::Name_,
            base::BindRepeating(&FakePdfAccessibility::BindReceiver,
                                accessibility.GetWeakPtr()));
  }

  // content::ContentBrowserTest:
  void SetUpOnMainThread() override {
    content::ContentBrowserTest::SetUpOnMainThread();

    ASSERT_TRUE(content::NavigateToURL(shell(), GURL("about:blank")));
    auto client = std::make_unique<TestPDFDocumentHelperClient>();
    client_ = client.get();
    PDFDocumentHelper::CreateForCurrentDocument(GetPrimaryMainFrame(),
                                                std::move(client));
  }

  void TearDownOnMainThread() override {
    GetPrimaryMainFrame()
        ->GetRemoteAssociatedInterfaces()
        ->OverrideBinderForTesting(pdf::mojom::PdfAccessibility::Name_,
                                   base::NullCallback());
    client_ = nullptr;
    content::ContentBrowserTest::TearDownOnMainThread();
  }

 private:
  raw_ptr<TestPDFDocumentHelperClient> client_ = nullptr;
};

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest, SetListenerTwice) {
  NiceMock<FakePdfListener> listener;

  {
    mojo::Receiver<pdf::mojom::PdfListener> receiver(&listener);
    pdf_document_helper()->SetListener(receiver.BindNewPipeAndPassRemote());
  }

  {
    mojo::Receiver<pdf::mojom::PdfListener> receiver(&listener);
    pdf_document_helper()->SetListener(receiver.BindNewPipeAndPassRemote());
  }
}

// Tests that select-changed on a pdf text brings up selection handles and the
// quick menu in the reasonable position.
IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest, SelectionChanged) {
  gfx::SelectionBound initial_start = client()->GetSelectionBoundStart();
  gfx::SelectionBound initial_end = client()->GetSelectionBoundEnd();

  EXPECT_EQ(gfx::RectF(),
            gfx::RectFBetweenSelectionBounds(initial_start, initial_end));
  EXPECT_EQ(gfx::RectF(), gfx::RectFBetweenVisibleSelectionBounds(initial_start,
                                                                  initial_end));

  constexpr gfx::PointF kLeft(1.0f, 1.0f);
  constexpr gfx::PointF kRight(5.0f, 5.0f);
  constexpr int32_t kLeftHeight = 2;
  constexpr int32_t kRightHeight = 2;
  SelectionChanged(kLeft, kLeftHeight, kRight, kRightHeight);

  gfx::SelectionBound start = client()->GetSelectionBoundStart();
  gfx::SelectionBound end = client()->GetSelectionBoundEnd();

#if BUILDFLAG(IS_MAC)
  // Since macOS does not support Touch Selection Editing, the
  // SelectionChanged() call does not affect the selection bounds.
  EXPECT_EQ(start, initial_start);
  EXPECT_EQ(end, initial_end);
#else
  gfx::PointF origin_f;
  content::RenderWidgetHostView* view = GetRenderWidgetHostView();
  if (view) {
    origin_f = view->TransformPointToRootCoordSpaceF(gfx::PointF());
  }

  gfx::SelectionBound expected_start;
  {
    gfx::PointF edge_start(kLeft.x() + origin_f.x(), kLeft.y() + origin_f.y());
    gfx::PointF edge_end(kLeft.x() + origin_f.x(),
                         kLeft.y() + origin_f.y() + kLeftHeight);
    expected_start.SetEdge(edge_start, edge_end);
    expected_start.SetVisibleEdge(edge_start, edge_end);
  }

  gfx::SelectionBound expected_end;
  {
    gfx::PointF edge_start(kRight.x() + origin_f.x(),
                           kRight.y() + origin_f.y());
    gfx::PointF edge_end(kRight.x() + origin_f.x(),
                         kRight.y() + origin_f.y() + kRightHeight);
    expected_end.SetEdge(edge_start, edge_end);
    expected_end.SetVisibleEdge(edge_start, edge_end);
  }

  ASSERT_NE(expected_start, expected_end);

  expected_start.set_visible(true);
  expected_start.set_type(gfx::SelectionBound::LEFT);
  EXPECT_EQ(expected_start, start);

  expected_end.set_visible(true);
  expected_end.set_type(gfx::SelectionBound::RIGHT);
  EXPECT_EQ(expected_end, end);

  gfx::RectF expected_rect(
      expected_start.edge_start().x(), expected_start.edge_start().y(),
      expected_end.edge_start().x() - expected_start.edge_start().x(),
      expected_end.edge_end().y() - expected_start.edge_start().y());

  // The rect between the visible selection bounds determines the position of
  // the quick menu.
  EXPECT_EQ(expected_rect, gfx::RectFBetweenSelectionBounds(start, end));
  EXPECT_EQ(expected_rect, gfx::RectFBetweenVisibleSelectionBounds(start, end));
#endif  // BUILDFLAG(IS_MAC)
}

// macOS has no TouchSelectionControllerClientManager, so DidScroll() does not
// update selection bounds there.
#if !BUILDFLAG(IS_MAC)
// Selection bounds reported by the PDF renderer are clamped to the PDF view's
// local bounds before being transformed to root coordinates.
IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest, SelectionChangedClampedToView) {
  content::RenderWidgetHostView* view = GetRenderWidgetHostView();
  ASSERT_TRUE(view);
  const gfx::SizeF view_size(view->GetViewBounds().size());
  ASSERT_FALSE(view_size.IsEmpty());

  // Partially visible start edge and horizontally offscreen end edge.
  SelectionChanged(
      gfx::PointF(10.0f, -20.0f), 30,
      gfx::PointF(view_size.width() + 100.0f, view_size.height() - 10.0f), 100);

  const gfx::SelectionBound start = client()->GetSelectionBoundStart();
  const gfx::PointF expected_start_top =
      view->TransformPointToRootCoordSpaceF(gfx::PointF(10.0f, 0.0f));
  const gfx::PointF expected_start_bottom =
      view->TransformPointToRootCoordSpaceF(gfx::PointF(10.0f, 10.0f));

  EXPECT_EQ(gfx::SelectionBound::LEFT, start.type());
  EXPECT_TRUE(start.visible());
  EXPECT_EQ(expected_start_top, start.edge_start());
  EXPECT_EQ(expected_start_bottom, start.edge_end());
  EXPECT_EQ(expected_start_top, start.visible_edge_start());
  EXPECT_EQ(expected_start_bottom, start.visible_edge_end());

  const gfx::SelectionBound end = client()->GetSelectionBoundEnd();
  const gfx::PointF expected_end_top = view->TransformPointToRootCoordSpaceF(
      gfx::PointF(view_size.width(), view_size.height() - 10.0f));
  const gfx::PointF expected_end_bottom = view->TransformPointToRootCoordSpaceF(
      gfx::PointF(view_size.width(), view_size.height()));

  EXPECT_EQ(gfx::SelectionBound::RIGHT, end.type());
  EXPECT_FALSE(end.visible());
  EXPECT_EQ(expected_end_top, end.edge_start());
  EXPECT_EQ(expected_end_bottom, end.edge_end());
  EXPECT_EQ(expected_end_top, end.visible_edge_start());
  EXPECT_EQ(expected_end_bottom, end.visible_edge_end());
}

// Scrolling the entire selection offscreen resets bounds to empty so neither
// handles nor the quick menu appear, while keeping Copy enabled.
IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest,
                       SelectionChangedOffscreenResetsBounds) {
  content::RenderWidgetHostView* view = GetRenderWidgetHostView();
  ASSERT_TRUE(view);
  const gfx::SizeF view_size(view->GetViewBounds().size());
  ASSERT_FALSE(view_size.IsEmpty());

  // Start with an active in-bounds selection so the test verifies resetting it.
  SelectionChanged(gfx::PointF(10.0f, 10.0f), 10, gfx::PointF(20.0f, 10.0f),
                   10);
  ASSERT_TRUE(client()->GetSelectionBoundStart().visible());

  SelectionChanged(gfx::PointF(10.0f, -30.0f), 10,
                   gfx::PointF(20.0f, view_size.height() + 10.0f), 10);
  EXPECT_EQ(gfx::SelectionBound::EMPTY,
            client()->GetSelectionBoundStart().type());
  EXPECT_FALSE(client()->GetSelectionBoundStart().visible());
  EXPECT_EQ(gfx::SelectionBound::EMPTY,
            client()->GetSelectionBoundEnd().type());
  EXPECT_FALSE(client()->GetSelectionBoundEnd().visible());
  EXPECT_TRUE(pdf_document_helper()->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kCopy),
      /*can_paste=*/false));
}
#endif  // !BUILDFLAG(IS_MAC)

// Root-space touch drag coordinates outside the PDF view are clamped to the
// view's local bounds before being forwarded to the PDF listener.
IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest,
                       MoveRangeSelectionExtentClampedToView) {
  content::RenderWidgetHostView* view = GetRenderWidgetHostView();
  ASSERT_TRUE(view);
  const gfx::SizeF view_size(view->GetViewBounds().size());
  ASSERT_FALSE(view_size.IsEmpty());

  constexpr gfx::PointF kLocalOrigin;
  const gfx::PointF local_bottom_right(view_size.width(), view_size.height());
  const gfx::PointF root_origin =
      view->TransformPointToRootCoordSpaceF(kLocalOrigin);
  const gfx::PointF root_bottom_right =
      view->TransformPointToRootCoordSpaceF(local_bottom_right);

  NiceMock<FakePdfListener> listener;
  mojo::Receiver<pdf::mojom::PdfListener> receiver(&listener);
  pdf_document_helper()->SetListener(receiver.BindNewPipeAndPassRemote());

  testing::InSequence s;
  EXPECT_CALL(listener, MoveRangeSelectionExtent(kLocalOrigin));
  EXPECT_CALL(listener, MoveRangeSelectionExtent(local_bottom_right));
  pdf_document_helper()->MoveRangeSelectionExtent(root_origin -
                                                  gfx::Vector2dF(50.0f, 50.0f));
  pdf_document_helper()->MoveRangeSelectionExtent(
      root_bottom_right + gfx::Vector2dF(100.0f, 200.0f));
  receiver.FlushForTesting();
}

// When selecting something, only the copy command id should be enabled.
IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest, IsCommandIdEnabledCopyEnabled) {
  EXPECT_FALSE(pdf_document_helper()->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kCut),
      /*can_paste=*/true));
  EXPECT_FALSE(pdf_document_helper()->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kCopy),
      /*can_paste=*/true));

  constexpr gfx::PointF kLeft(1.0f, 1.0f);
  constexpr gfx::PointF kRight(5.0f, 5.0f);
  constexpr int32_t kLeftHeight = 2;
  constexpr int32_t kRightHeight = 2;
  SelectionChanged(kLeft, kLeftHeight, kRight, kRightHeight);

  EXPECT_FALSE(pdf_document_helper()->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kCut),
      /*can_paste=*/true));

#if BUILDFLAG(IS_MAC)
  // Since macOS does not support Touch Selection Editing, the copy command is
  // not enabled.
  EXPECT_FALSE(pdf_document_helper()->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kCopy),
      /*can_paste=*/true));
#else
  EXPECT_TRUE(pdf_document_helper()->IsCommandIdEnabled(
      std::to_underlying(ui::TouchEditable::MenuCommands::kCopy),
      /*can_paste=*/true));
#endif  // BUILDFLAG(IS_MAC)
}

// Test that the copy command executes.
IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest, ExecuteCommandCopy) {
  base::UserActionTester action_tester;
  EXPECT_EQ(0, action_tester.GetActionCount("Copy"));

  pdf_document_helper()->ExecuteCommand(
      std::to_underlying(ui::TouchEditable::MenuCommands::kCopy), 0);

  EXPECT_EQ(1, action_tester.GetActionCount("Copy"));
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest, DefaultImplementation) {
  EXPECT_FALSE(pdf_document_helper()->SupportsAnimation());
  EXPECT_FALSE(pdf_document_helper()->CreateDrawable());
  EXPECT_FALSE(pdf_document_helper()->ShouldShowQuickMenu(/*can_paste=*/true));
  EXPECT_TRUE(pdf_document_helper()->GetSelectedText().empty());
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest, DocumentLoadComplete) {
  base::test::TestFuture<void> load_complete_future;
  EXPECT_FALSE(pdf_document_helper()->IsDocumentLoadComplete());
  pdf_document_helper()->RegisterForDocumentLoadComplete(
      load_complete_future.GetCallback());
  pdf_document_helper()->OnDocumentLoadComplete();
  EXPECT_TRUE(load_complete_future.WaitAndClear());
  EXPECT_TRUE(pdf_document_helper()->IsDocumentLoadComplete());

  // Immediately called when document is already load complete.
  pdf_document_helper()->RegisterForDocumentLoadComplete(
      load_complete_future.GetCallback());
  EXPECT_TRUE(load_complete_future.WaitAndClear());
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest, SetBlockHighlight) {
  NiceMock<FakePdfAccessibility> accessibility;
  SetAccessibility(accessibility);
  pdf_document_helper()->OnDocumentLoadComplete();

  EXPECT_CALL(accessibility, SetBlockHighlight(10, 2, 20, 3));
  pdf_document_helper()->SetBlockHighlight(/*anchor_node_id=*/10,
                                           /*anchor_offset=*/2,
                                           /*focus_node_id=*/20,
                                           /*focus_offset=*/3);
  accessibility.WaitUntilBoundAndFlush();
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest, ClearBlockHighlight) {
  NiceMock<FakePdfAccessibility> accessibility;
  SetAccessibility(accessibility);
  pdf_document_helper()->OnDocumentLoadComplete();

  // Clearing before the remote is bound is ignored; `InSequence` ensures no
  // leaked `ClearBlockHighlight()` arrives before `SetBlockHighlight()`.
  testing::InSequence seq;
  EXPECT_CALL(accessibility, SetBlockHighlight(10, 2, 20, 3));
  EXPECT_CALL(accessibility, ClearBlockHighlight);

  pdf_document_helper()->ClearBlockHighlight();
  pdf_document_helper()->SetBlockHighlight(/*anchor_node_id=*/10,
                                           /*anchor_offset=*/2,
                                           /*focus_node_id=*/20,
                                           /*focus_offset=*/3);
  pdf_document_helper()->ClearBlockHighlight();
  accessibility.WaitUntilBoundAndFlush();
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest,
                       BlockHighlightIgnoredBeforeLoad) {
  NiceMock<FakePdfAccessibility> accessibility;
  SetAccessibility(accessibility);

  EXPECT_CALL(accessibility, SetBlockHighlight(10, 2, 20, 3)).Times(0);
  EXPECT_CALL(accessibility, ClearBlockHighlight).Times(0);
  pdf_document_helper()->SetBlockHighlight(/*anchor_node_id=*/10,
                                           /*anchor_offset=*/2,
                                           /*focus_node_id=*/20,
                                           /*focus_offset=*/3);
  pdf_document_helper()->ClearBlockHighlight();

  // A subsequent post-load call binds and flushes the interface, so any leaked
  // pre-load calls would arrive first and fail the expectations above.
  EXPECT_CALL(accessibility, SetBlockHighlight(30, 4, 40, 5));
  pdf_document_helper()->OnDocumentLoadComplete();
  pdf_document_helper()->SetBlockHighlight(/*anchor_node_id=*/30,
                                           /*anchor_offset=*/4,
                                           /*focus_node_id=*/40,
                                           /*focus_offset=*/5);
  accessibility.WaitUntilBoundAndFlush();
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest,
                       HasMeaningfulTextReturnsFalseBeforeLoad) {
  base::test::TestFuture<bool> future;
  pdf_document_helper()->HasMeaningfulText(future.GetCallback());
  EXPECT_FALSE(future.Get());
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest,
                       HasMeaningfulTextReturnsFalseWhenNoText) {
  NiceMock<FakePdfListener> listener;
  mojo::Receiver<pdf::mojom::PdfListener> receiver(&listener);
  pdf_document_helper()->SetListener(receiver.BindNewPipeAndPassRemote());

  EXPECT_CALL(listener, HasMeaningfulText)
      .WillOnce([](FakePdfListener::HasMeaningfulTextCallback callback) {
        std::move(callback).Run(false);
      });

  pdf_document_helper()->OnDocumentLoadComplete();

  base::test::TestFuture<bool> future;
  pdf_document_helper()->HasMeaningfulText(future.GetCallback());
  EXPECT_FALSE(future.Get());
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest,
                       HasMeaningfulTextReturnsTrueWhenNonEmptyText) {
  NiceMock<FakePdfListener> listener;
  mojo::Receiver<pdf::mojom::PdfListener> receiver(&listener);
  pdf_document_helper()->SetListener(receiver.BindNewPipeAndPassRemote());

  EXPECT_CALL(listener, HasMeaningfulText)
      .WillOnce([](FakePdfListener::HasMeaningfulTextCallback callback) {
        std::move(callback).Run(true);
      });

  pdf_document_helper()->OnDocumentLoadComplete();

  base::test::TestFuture<bool> future;
  pdf_document_helper()->HasMeaningfulText(future.GetCallback());
  EXPECT_TRUE(future.Get());
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest,
                       HasJavaScriptReturnsFalseBeforeLoad) {
  base::test::TestFuture<bool> future;
  pdf_document_helper()->HasJavaScript(future.GetCallback());
  EXPECT_FALSE(future.Get());
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest,
                       HasJavaScriptReturnsTrueWhenHasJavaScript) {
  NiceMock<FakePdfListener> listener;
  mojo::Receiver<pdf::mojom::PdfListener> receiver(&listener);
  pdf_document_helper()->SetListener(receiver.BindNewPipeAndPassRemote());

  EXPECT_CALL(listener, HasJavaScript)
      .WillOnce([](FakePdfListener::HasJavaScriptCallback callback) {
        std::move(callback).Run(true);
      });

  pdf_document_helper()->OnDocumentLoadComplete();

  base::test::TestFuture<bool> future;
  pdf_document_helper()->HasJavaScript(future.GetCallback());
  EXPECT_TRUE(future.Get());
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest,
                       IsPasswordProtectedReturnsFalseBeforeLoad) {
  base::test::TestFuture<bool> future;
  pdf_document_helper()->IsPasswordProtected(future.GetCallback());
  EXPECT_FALSE(future.Get());
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest,
                       IsPasswordProtectedReturnsTrueWhenPasswordProtected) {
  NiceMock<FakePdfListener> listener;
  mojo::Receiver<pdf::mojom::PdfListener> receiver(&listener);
  pdf_document_helper()->SetListener(receiver.BindNewPipeAndPassRemote());

  EXPECT_CALL(listener, IsPasswordProtected)
      .WillOnce([](FakePdfListener::IsPasswordProtectedCallback callback) {
        std::move(callback).Run(true);
      });

  pdf_document_helper()->OnDocumentLoadComplete();

  base::test::TestFuture<bool> future;
  pdf_document_helper()->IsPasswordProtected(future.GetCallback());
  EXPECT_TRUE(future.Get());
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest,
                       GetImageForNodeReturnsEmptyBeforeLoad) {
  base::test::TestFuture<const SkBitmap&> future;
  pdf_document_helper()->GetImageForNode(/*ax_node_id=*/42,
                                         future.GetCallback());
  EXPECT_TRUE(future.Get().drawsNothing());
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest, GetImageForNodeAfterLoad) {
  NiceMock<FakePdfAccessibility> accessibility;
  SetAccessibility(accessibility);

  EXPECT_CALL(accessibility, GetImageForNode(42, testing::_))
      .WillOnce([](int32_t ax_node_id,
                   FakePdfAccessibility::GetImageForNodeCallback callback) {
        SkBitmap bitmap;
        bitmap.allocN32Pixels(10, 20);
        std::move(callback).Run(bitmap);
      });

  pdf_document_helper()->OnDocumentLoadComplete();

  base::test::TestFuture<const SkBitmap&> future;
  pdf_document_helper()->GetImageForNode(/*ax_node_id=*/42,
                                         future.GetCallback());
  const SkBitmap& result = future.Get();
  EXPECT_FALSE(result.drawsNothing());
  EXPECT_EQ(10, result.width());
  EXPECT_EQ(20, result.height());
}

IN_PROC_BROWSER_TEST_F(PDFDocumentHelperTest,
                       GetImageForNodeReturnsEmptyWhenDisconnected) {
  NiceMock<FakePdfAccessibility> accessibility;
  SetAccessibility(accessibility);

  EXPECT_CALL(accessibility, GetImageForNode(42, testing::_))
      .WillOnce([&accessibility](
                    int32_t ax_node_id,
                    FakePdfAccessibility::GetImageForNodeCallback callback) {
        accessibility.ResetReceiver();
      });

  pdf_document_helper()->OnDocumentLoadComplete();

  base::test::TestFuture<const SkBitmap&> future;
  pdf_document_helper()->GetImageForNode(/*ax_node_id=*/42,
                                         future.GetCallback());
  EXPECT_TRUE(future.Get().drawsNothing());
}

}  // namespace pdf
