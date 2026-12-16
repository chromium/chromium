// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/pdf/browser/pdf_document_helper.h"

#include <stdint.h>

#include <optional>
#include <utility>

#include "base/callback_list.h"
#include "base/check.h"
#include "base/notreached.h"
#include "components/pdf/browser/pdf_document_helper_client.h"
#include "components/pdf/browser/pdf_first_content_paint_registry.h"
#include "components/pdf/browser/pdf_frame_util.h"
#include "components/pdf/common/constants.h"
#include "components/pdf/common/pdf_accessibility.mojom.h"
#include "content/public/browser/document_user_data.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_user_data.h"
#include "content/public/common/referrer_type_converters.h"
#include "mojo/public/cpp/bindings/callback_helpers.h"
#include "pdf/mojom/pdf.mojom.h"
#include "services/network/public/mojom/referrer_policy.mojom-shared.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_provider.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/mojom/menu_source_type.mojom.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/selection_bound.h"
#include "ui/touch_selection/touch_editing_controller.h"

namespace pdf {

namespace {

class PDFDocumentHelperCreationTracker
    : public content::WebContentsUserData<PDFDocumentHelperCreationTracker> {
 public:
  explicit PDFDocumentHelperCreationTracker(content::WebContents* contents)
      : content::WebContentsUserData<PDFDocumentHelperCreationTracker>(
            *contents) {}
  ~PDFDocumentHelperCreationTracker() override = default;

  base::CallbackListSubscription RegisterCallback(base::OnceClosure callback) {
    return callbacks_.Add(std::move(callback));
  }

  void NotifyCreated() { callbacks_.Notify(); }

 private:
  friend class content::WebContentsUserData<PDFDocumentHelperCreationTracker>;
  base::OnceClosureList callbacks_;
  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

WEB_CONTENTS_USER_DATA_KEY_IMPL(PDFDocumentHelperCreationTracker);

// Clamps a vertical selection edge (`edge_start` with `height`) to `view`'s
// local bounds, transforms it into root-view coordinates, and marks it visible
// only if the edge intersects those bounds.
gfx::SelectionBound BuildSelectionBound(content::RenderWidgetHostView& view,
                                        const gfx::PointF& edge_start,
                                        int32_t height,
                                        gfx::SelectionBound::Type type) {
  const gfx::RectF local_bounds(view.GetViewBounds().size());
  const float edge_bottom = edge_start.y() + height;
  const gfx::PointF root_start = view.TransformPointToRootCoordSpaceF(
      local_bounds.ClosestPoint(edge_start));
  const gfx::PointF root_end = view.TransformPointToRootCoordSpaceF(
      local_bounds.ClosestPoint(gfx::PointF(edge_start.x(), edge_bottom)));

  const bool is_visible = edge_start.x() >= local_bounds.x() &&
                          edge_start.x() <= local_bounds.right() &&
                          edge_start.y() < local_bounds.bottom() &&
                          edge_bottom > local_bounds.y();

  gfx::SelectionBound bound;
  bound.SetEdge(root_start, root_end);
  // TouchSelectionControllerClientAura needs these visible edges of selection
  // to show the quick menu and context menu.
  bound.SetVisibleEdge(root_start, root_end);
  bound.set_visible(is_visible);
  bound.set_type(type);
  return bound;
}

}  // namespace

// static
base::CallbackListSubscription PDFDocumentHelper::RegisterForCreate(
    content::WebContents& web_contents,
    base::OnceClosure callback) {
  // Disallow calling this if the helper already exists, as the caller is
  // expected to check this beforehand.
  DCHECK(!MaybeGetForWebContents(web_contents));

  return PDFDocumentHelperCreationTracker::GetOrCreateForWebContents(
             &web_contents)
      ->RegisterCallback(std::move(callback));
}

// static
void PDFDocumentHelper::BindPdfHost(
    mojo::PendingAssociatedReceiver<mojom::PdfHost> pdf_host,
    content::RenderFrameHost* rfh,
    std::unique_ptr<PDFDocumentHelperClient> client) {
  auto* pdf_helper = PDFDocumentHelper::GetForCurrentDocument(rfh);
  bool newly_created = false;
  if (!pdf_helper) {
    PDFDocumentHelper::CreateForCurrentDocument(rfh, std::move(client));
    pdf_helper = PDFDocumentHelper::GetForCurrentDocument(rfh);
    newly_created = true;
  }
  pdf_helper->pdf_host_receivers_.Bind(rfh, std::move(pdf_host));

  if (newly_created) {
    auto* web_contents = content::WebContents::FromRenderFrameHost(rfh);
    if (auto* tracker =
            PDFDocumentHelperCreationTracker::FromWebContents(web_contents)) {
      tracker->NotifyCreated();
    }
  }
}

// static
PDFDocumentHelper* PDFDocumentHelper::MaybeGetForWebContents(
    content::WebContents& contents) {
  PDFDocumentHelper* pdf_helper = nullptr;

  // Iterate through each of the render frame hosts, because the PDF content
  // frame associated with a PDFDocumentHelper can be at any depth > 1 in the
  // frame tree (under the embedder frame and the PDF extension frame).
  contents.ForEachRenderFrameHostWithAction(
      [&pdf_helper](content::RenderFrameHost* rfh) {
        auto* possible_pdf_helper =
            PDFDocumentHelper::GetForCurrentDocument(rfh);
        if (possible_pdf_helper) {
          pdf_helper = possible_pdf_helper;
          return content::RenderFrameHost::FrameIterationAction::kStop;
        }

        return content::RenderFrameHost::FrameIterationAction::kContinue;
      });

  return pdf_helper;
}

// static
PDFDocumentHelper* PDFDocumentHelper::MaybeGetForFullPagePdf(
    content::WebContents& contents) {
  if (contents.GetContentsMimeType() != pdf::kPDFMimeType) {
    return nullptr;
  }
  return MaybeGetForWebContents(contents);
}

PDFDocumentHelper::PDFDocumentHelper(
    content::RenderFrameHost* rfh,
    std::unique_ptr<PDFDocumentHelperClient> client)
    : content::DocumentUserData<PDFDocumentHelper>(rfh),
      pdf_host_receivers_(content::WebContents::FromRenderFrameHost(rfh), this),
      client_(std::move(client)) {}

PDFDocumentHelper::~PDFDocumentHelper() {
  if (!touch_selection_controller_client_manager_) {
    return;
  }

  ui::TouchSelectionController* touch_selection_controller =
      touch_selection_controller_client_manager_->GetTouchSelectionController();
  touch_selection_controller->HideAndDisallowShowingAutomatically();

  touch_selection_controller_client_manager_->InvalidateClient(this);
  touch_selection_controller_client_manager_->RemoveObserver(this);
}

void PDFDocumentHelper::SetListener(
    mojo::PendingRemote<mojom::PdfListener> listener) {
  remote_pdf_client_.reset();
  remote_pdf_client_.Bind(std::move(listener));
}

std::optional<gfx::PointF> PDFDocumentHelper::ConvertFromRoot(
    const gfx::PointF& point) const {
  content::RenderWidgetHostView* view = render_frame_host().GetView();
  if (!view) {
    return std::nullopt;
  }

  const gfx::RectF local_bounds(view->GetViewBounds().size());
  if (local_bounds.IsEmpty()) {
    return std::nullopt;
  }

  std::optional<gfx::PointF> transformed_point =
      view->TryTransformRootPointToViewCoordSpace(point);
  if (!transformed_point.has_value()) {
    return std::nullopt;
  }

  return local_bounds.ClosestPoint(transformed_point.value());
}

void PDFDocumentHelper::SelectionChanged(const gfx::PointF& left,
                                         int32_t left_height,
                                         const gfx::PointF& right,
                                         int32_t right_height) {
  if (!IsClientFocused()) {
    ClearUnfocusedSelection();
    return;
  }
  if (left_height < 0 || right_height < 0) {
    return;
  }
  selection_left_ = left;
  selection_left_height_ = left_height;
  selection_right_ = right;
  selection_right_height_ = right_height;

  DidScroll();
}

void PDFDocumentHelper::SetPluginCanSave(bool can_save) {
  client_->SetPluginCanSave(pdf_host_receivers_.CurrentTargetFrame(), can_save);
}

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
void PDFDocumentHelper::OnSearchifyStarted() {
  if (!searchify_started_) {
    searchify_started_ = true;
    client_->OnSearchifyStarted(render_frame_host());
  }
}
#endif

void PDFDocumentHelper::ClearUnfocusedSelection() {
  selection_left_ = gfx::PointF();
  selection_left_height_ = 0;
  selection_right_ = gfx::PointF();
  selection_right_height_ = 0;
  if (has_selection_) {
    has_selection_ = false;
    if (touch_selection_controller_client_manager_) {
      touch_selection_controller_client_manager_->UpdateClientSelectionBounds(
          gfx::SelectionBound(), gfx::SelectionBound(), this, this);
    }
  }
}

bool PDFDocumentHelper::IsClientFocused() {
  return IsFocused();
}

bool PDFDocumentHelper::IsFocused() const {
  if (!render_frame_host().IsActive()) {
    return false;
  }
  content::WebContents* web_contents =
      content::WebContents::FromRenderFrameHost(&render_frame_host());
  if (!web_contents) {
    return false;
  }
  content::RenderFrameHost* focused_frame = web_contents->GetFocusedFrame();
  if (!focused_frame &&
      web_contents == web_contents->GetOutermostWebContents()) {
    // Matches WebContentsImpl::GetFocusedRenderWidgetHost(), which treats the
    // outermost primary main frame as the active target when no frame has
    // explicit focus yet.
    focused_frame = web_contents->GetPrimaryMainFrame();
  }
  content::RenderWidgetHost* expected_rwh =
      render_frame_host().GetRenderWidgetHost();
  return focused_frame && expected_rwh &&
         focused_frame->GetRenderWidgetHost() == expected_rwh;
}

void PDFDocumentHelper::DidScroll() {
  if (!IsClientFocused()) {
    ClearUnfocusedSelection();
    return;
  }
  if (!touch_selection_controller_client_manager_) {
    InitTouchSelectionClientManager();
    if (!touch_selection_controller_client_manager_) {
      return;
    }
  }

  // Equal edges represent no selection since PDFium does not support text
  // editing.
  has_selection_ = selection_left_ != selection_right_ ||
                   selection_left_height_ != selection_right_height_;

  gfx::SelectionBound start;
  gfx::SelectionBound end;
  content::RenderWidgetHostView* view = render_frame_host().GetView();
  if (has_selection_ && view && !view->GetViewBounds().IsEmpty()) {
    start = BuildSelectionBound(*view, selection_left_, selection_left_height_,
                                gfx::SelectionBound::LEFT);
    end = BuildSelectionBound(*view, selection_right_, selection_right_height_,
                              gfx::SelectionBound::RIGHT);
    if (!start.visible() && !end.visible()) {
      start = gfx::SelectionBound();
      end = gfx::SelectionBound();
    }
  }

  touch_selection_controller_client_manager_->UpdateClientSelectionBounds(
      start, end, this, this);
  client_->OnDidScroll(start, end);
}

bool PDFDocumentHelper::SupportsAnimation() const {
  return false;
}

void PDFDocumentHelper::SetNeedsAnimate() {}

void PDFDocumentHelper::MoveCaret(const gfx::PointF& position) {
  if (!IsClientFocused()) {
    ClearUnfocusedSelection();
    return;
  }
  if (!remote_pdf_client_) {
    return;
  }
  std::optional<gfx::PointF> local_position = ConvertFromRoot(position);
  if (!local_position.has_value()) {
    return;
  }
  remote_pdf_client_->SetCaretPosition(local_position.value());
}

void PDFDocumentHelper::MoveRangeSelectionExtent(const gfx::PointF& extent) {
  if (!IsClientFocused()) {
    ClearUnfocusedSelection();
    return;
  }
  if (!remote_pdf_client_) {
    return;
  }
  std::optional<gfx::PointF> local_extent = ConvertFromRoot(extent);
  if (!local_extent.has_value()) {
    return;
  }
  remote_pdf_client_->MoveRangeSelectionExtent(local_extent.value());
}

void PDFDocumentHelper::SelectBetweenCoordinates(
    const gfx::PointF& base,
    const gfx::PointF& /*extent*/) {
  if (!IsClientFocused()) {
    ClearUnfocusedSelection();
    return;
  }
  if (!remote_pdf_client_) {
    return;
  }
  std::optional<gfx::PointF> local_base = ConvertFromRoot(base);
  if (!local_base.has_value()) {
    return;
  }
  // The PDF text is already selected, so only `base` is needed to anchor the
  // selection for subsequent extent movements.
  remote_pdf_client_->SetSelectionBase(local_base.value());
}

void PDFDocumentHelper::GetPdfBytes(
    uint32_t size_limit,
    pdf::mojom::PdfListener::GetPdfBytesCallback callback) {
  if (!remote_pdf_client_ || !is_document_load_complete_) {
    std::move(callback).Run(pdf::mojom::PdfListener::GetPdfBytesStatus::kFailed,
                            /*bytes=*/{}, /*page_count=*/0);
    return;
  }
  remote_pdf_client_->GetPdfBytes(size_limit, std::move(callback));
}

#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
void PDFDocumentHelper::GetSaveDataBufferHandlerForDrive(
    pdf::mojom::SaveRequestType request_type,
    pdf::mojom::PdfListener::GetSaveDataBufferHandlerForDriveCallback
        callback) {
  if (!remote_pdf_client_ || !is_document_load_complete_) {
    std::move(callback).Run(nullptr);
    return;
  }
  remote_pdf_client_->GetSaveDataBufferHandlerForDrive(request_type,
                                                       std::move(callback));
}
#endif  // BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)

void PDFDocumentHelper::GetPageText(
    int32_t page_index,
    pdf::mojom::PdfListener::GetPageTextCallback callback) {
  if (!remote_pdf_client_ || !is_document_load_complete_) {
    std::move(callback).Run(std::u16string());
    return;
  }
  remote_pdf_client_->GetPageText(page_index, std::move(callback));
}

void PDFDocumentHelper::GetImageForNode(
    int32_t ax_node_id,
    pdf::mojom::PdfAccessibility::GetImageForNodeCallback callback) {
  if (!is_document_load_complete_) {
    std::move(callback).Run(SkBitmap());
    return;
  }
  GetRemotePdfAccessibility().GetImageForNode(
      ax_node_id, mojo::WrapCallbackWithDefaultInvokeIfNotRun(
                      std::move(callback), SkBitmap()));
}

void PDFDocumentHelper::GetMostVisiblePageIndex(
    pdf::mojom::PdfListener::GetMostVisiblePageIndexCallback callback) {
  if (!remote_pdf_client_) {
    std::move(callback).Run(std::nullopt);
    return;
  }
  remote_pdf_client_->GetMostVisiblePageIndex(std::move(callback));
}

void PDFDocumentHelper::RegisterForDocumentLoadComplete(
    base::OnceClosure callback) {
  if (is_document_load_complete_) {
    std::move(callback).Run();
    return;
  }
  document_load_complete_callbacks_.push_back(std::move(callback));
}

void PDFDocumentHelper::HasMeaningfulText(
    pdf::mojom::PdfListener::HasMeaningfulTextCallback callback) {
  if (!remote_pdf_client_ || !is_document_load_complete_) {
    std::move(callback).Run(false);
    return;
  }
  remote_pdf_client_->HasMeaningfulText(std::move(callback));
}

void PDFDocumentHelper::HasJavaScript(
    pdf::mojom::PdfListener::HasJavaScriptCallback callback) {
  if (!remote_pdf_client_ || !is_document_load_complete_) {
    std::move(callback).Run(false);
    return;
  }
  remote_pdf_client_->HasJavaScript(std::move(callback));
}

void PDFDocumentHelper::IsPasswordProtected(
    pdf::mojom::PdfListener::IsPasswordProtectedCallback callback) {
  if (!remote_pdf_client_ || !is_document_load_complete_) {
    std::move(callback).Run(false);
    return;
  }
  remote_pdf_client_->IsPasswordProtected(std::move(callback));
}

void PDFDocumentHelper::SetBlockHighlight(int32_t anchor_node_id,
                                          uint32_t anchor_offset,
                                          int32_t focus_node_id,
                                          uint32_t focus_offset) {
  if (!is_document_load_complete_) {
    return;
  }
  GetRemotePdfAccessibility().SetBlockHighlight(anchor_node_id, anchor_offset,
                                                focus_node_id, focus_offset);
}

void PDFDocumentHelper::ClearBlockHighlight() {
  if (!remote_pdf_accessibility_) {
    return;
  }
  remote_pdf_accessibility_->ClearBlockHighlight();
}

mojom::PdfAccessibility& PDFDocumentHelper::GetRemotePdfAccessibility() {
  if (!remote_pdf_accessibility_) {
    render_frame_host().GetRemoteAssociatedInterfaces()->GetInterface(
        &remote_pdf_accessibility_);
  }
  return *remote_pdf_accessibility_;
}

void PDFDocumentHelper::OnSelectionEvent(ui::SelectionEventType event) {
  // Should be handled by `TouchSelectionControllerClientAura`.
  NOTREACHED();
}

void PDFDocumentHelper::OnDragUpdate(
    const ui::TouchSelectionDraggable::Type type,
    const gfx::PointF& position) {
  // Should be handled by `TouchSelectionControllerClientAura`.
  NOTREACHED();
}

std::unique_ptr<ui::TouchHandleDrawable> PDFDocumentHelper::CreateDrawable() {
  // We can return null here, as the manager will look after this.
  return nullptr;
}

void PDFDocumentHelper::OnManagerWillDestroy(
    content::TouchSelectionControllerClientManager* manager) {
  DCHECK_EQ(touch_selection_controller_client_manager_, manager);
  manager->RemoveObserver(this);
  touch_selection_controller_client_manager_ = nullptr;
}

bool PDFDocumentHelper::IsCommandIdEnabled(int command_id,
                                           bool can_paste) const {
  if (!IsFocused()) {
    return false;
  }
  // TODO(wjmaclean|dsinclair): Make PDFium send readability information in the
  // selection changed message?
  bool readable = true;

  switch (command_id) {
    case std::to_underlying(ui::TouchEditable::MenuCommands::kCopy):
      return readable && has_selection_;
      // TODO(wjmaclean): add logic for cut/paste as the information required
      // from PDFium becomes available.
  }
  return false;
}

void PDFDocumentHelper::ExecuteCommand(int command_id, int event_flags) {
  if (!IsClientFocused()) {
    return;
  }
  // TODO(wjmaclean, dsinclair): Need to communicate to PDFium to accept
  // cut/paste commands.
  switch (command_id) {
    case std::to_underlying(ui::TouchEditable::MenuCommands::kCopy):
      GetWebContents().Copy();
      break;
  }
}

void PDFDocumentHelper::RunContextMenu() {
  if (!IsClientFocused()) {
    return;
  }
  content::RenderWidgetHost* widget = render_frame_host().GetRenderWidgetHost();
  if (!widget || !widget->GetView()) {
    return;
  }

  if (!touch_selection_controller_client_manager_) {
    InitTouchSelectionClientManager();
  }

  if (!touch_selection_controller_client_manager_) {
    return;
  }

  ui::TouchSelectionController* touch_selection_controller =
      touch_selection_controller_client_manager_->GetTouchSelectionController();
  gfx::RectF anchor_rect =
      touch_selection_controller->GetVisibleRectBetweenBounds();
  gfx::PointF anchor_point =
      gfx::PointF(anchor_rect.CenterPoint().x(), anchor_rect.y());

  gfx::PointF origin =
      widget->GetView()->TransformPointToRootCoordSpaceF(gfx::PointF());
  anchor_point.Offset(-origin.x(), -origin.y());
  widget->ShowContextMenuAtPoint(gfx::ToRoundedPoint(anchor_point),
                                 ui::mojom::MenuSourceType::kTouchEditMenu);

  // Hide selection handles after getting rect-between-bounds from touch
  // selection controller; otherwise, rect would be empty and the above
  // calculations would be invalid.
  touch_selection_controller->HideAndDisallowShowingAutomatically();
}

bool PDFDocumentHelper::ShouldShowQuickMenu(bool can_paste) {
  return false;
}

std::u16string PDFDocumentHelper::GetSelectedText() {
  return std::u16string();
}

content::WebContents& PDFDocumentHelper::GetWebContents() {
  return *content::WebContents::FromRenderFrameHost(&render_frame_host());
}

void PDFDocumentHelper::InitTouchSelectionClientManager() {
  content::RenderWidgetHostView* view =
      GetWebContents().GetRenderWidgetHostView();
  if (!view) {
    return;
  }

  touch_selection_controller_client_manager_ =
      view->GetTouchSelectionControllerClientManager();
  if (!touch_selection_controller_client_manager_) {
    return;
  }

  touch_selection_controller_client_manager_->AddObserver(this);
}

void PDFDocumentHelper::OnDocumentLoadComplete() {
  // Only notify the consumers on first load complete.
  if (is_document_load_complete_) {
    return;
  }
  is_document_load_complete_ = true;
  for (auto& callback : document_load_complete_callbacks_) {
    std::move(callback).Run();
  }
  document_load_complete_callbacks_.clear();

  client_->OnDocumentLoadComplete(render_frame_host());
}

void PDFDocumentHelper::OnPdfFirstContentPainted(base::TimeTicks paint_time) {
  // A well-behaved renderer sends this exactly once per document. A repeat
  // means the renderer is not honoring the interface contract, so treat it as
  // compromised instead of silently dropping the message.
  if (did_report_first_content_paint_) {
    pdf_host_receivers_.ReportBadMessage(
        "OnPdfFirstContentPainted called more than once for a document.");
    return;
  }
  did_report_first_content_paint_ = true;

  NotifyPdfFirstContentPainted(&GetWebContents(), paint_time);
}

void PDFDocumentHelper::SavePdf() {
  client_->OnSaveURL();

  // Save using the PDF embedder host.
  content::RenderFrameHost* rfh =
      pdf_frame_util::GetEmbedderHost(&render_frame_host());
  if (!rfh) {
    return;
  }

  const GURL& url = rfh->GetLastCommittedURL();
  content::Referrer referrer(url, network::mojom::ReferrerPolicy::kDefault);
  referrer = content::Referrer::SanitizeForRequest(url, referrer);
  GetWebContents().SaveFrame(url, referrer, rfh);
}

void PDFDocumentHelper::UpdateContentRestrictions(
    int32_t content_restrictions) {
  client_->UpdateContentRestrictions(pdf_host_receivers_.CurrentTargetFrame(),
                                     content_restrictions);
}

DOCUMENT_USER_DATA_KEY_IMPL(PDFDocumentHelper);

}  // namespace pdf
