// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PDF_BROWSER_PDF_DOCUMENT_HELPER_H_
#define COMPONENTS_PDF_BROWSER_PDF_DOCUMENT_HELPER_H_

#include <stdint.h>

#include <memory>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "components/pdf/common/pdf_accessibility.mojom.h"
#include "content/public/browser/document_user_data.h"
#include "content/public/browser/render_frame_host_receiver_set.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/browser/touch_selection_controller_client_manager.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "pdf/buildflags.h"
#include "pdf/mojom/pdf.mojom.h"
#include "services/screen_ai/buildflags/buildflags.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/touch_selection/selection_event_type.h"
#include "ui/touch_selection/touch_selection_controller.h"
#include "ui/touch_selection/touch_selection_menu_runner.h"

namespace content {
class RenderWidgetHost;
class WebContents;
}  // namespace content

namespace pdf {

class PDFDocumentHelperClient;

// Per-Document class to handle PDF messages.
class PDFDocumentHelper
    : public content::DocumentUserData<PDFDocumentHelper>,
      public content::RenderWidgetHostObserver,
      public mojom::PdfHost,
      public ui::TouchSelectionControllerClient,
      public ui::TouchSelectionMenuClient,
      public content::TouchSelectionControllerClientManager::Observer {
 public:
  using PdfListener = ::pdf::mojom::PdfListener;

  // Registers a callback to be called when a `PDFDocumentHelper` is created
  // for `web_contents`. This should only be called if a `PDFDocumentHelper`
  // does not already exist for `web_contents`.
  static base::CallbackListSubscription RegisterForCreate(
      content::WebContents& web_contents,
      base::OnceClosure callback);

  PDFDocumentHelper(const PDFDocumentHelper&) = delete;
  PDFDocumentHelper& operator=(const PDFDocumentHelper&) = delete;

  ~PDFDocumentHelper() override;

  static void BindPdfHost(
      mojo::PendingAssociatedReceiver<mojom::PdfHost> pdf_host,
      content::RenderFrameHost* rfh,
      std::unique_ptr<PDFDocumentHelperClient> client);

  // Returns the PDFDocumentHelper associated with any frame in `contents`.
  // WARNING: This searches across all frames, including subframes/iframes. If
  // the caller only intends to operate on top-level full-page PDF documents,
  // use `MaybeGetForFullPagePdf()` instead to avoid cross-origin data leaks.
  static PDFDocumentHelper* MaybeGetForWebContents(
      content::WebContents& contents);

  // Returns the PDFDocumentHelper associated with `contents` for a full-page
  // PDF. Returns nullptr if the top-level document is not a PDF, or if no
  // PDFDocumentHelper exists.
  static PDFDocumentHelper* MaybeGetForFullPagePdf(
      content::WebContents& contents);

  // content::RenderWidgetHostObserver:
  void RenderWidgetHostDestroyed(
      content::RenderWidgetHost* widget_host) override;

  // ui::TouchSelectionControllerClient:
  bool SupportsAnimation() const override;
  void SetNeedsAnimate() override;
  void MoveCaret(const gfx::PointF& position) override;
  void MoveRangeSelectionExtent(const gfx::PointF& extent) override;
  void SelectBetweenCoordinates(const gfx::PointF& base,
                                const gfx::PointF& extent) override;
  void OnSelectionEvent(ui::SelectionEventType event) override;
  void OnDragUpdate(const ui::TouchSelectionDraggable::Type type,
                    const gfx::PointF& position) override;
  std::unique_ptr<ui::TouchHandleDrawable> CreateDrawable() override;
  void DidScroll() override;
  bool IsClientFocused() override;

  // ui::TouchSelectionMenuClient:
  bool IsCommandIdEnabled(int command_id, bool can_paste) const override;
  void ExecuteCommand(int command_id, int event_flags) override;
  void RunContextMenu() override;
  bool ShouldShowQuickMenu(bool can_paste) override;
  std::u16string GetSelectedText() override;

  // content::TouchSelectionControllerClientManager::Observer:
  void OnManagerWillDestroy(
      content::TouchSelectionControllerClientManager* manager) override;

  // pdf::mojom::PdfHost:
  void SetListener(mojo::PendingRemote<mojom::PdfListener> listener) override;
  void OnDocumentLoadComplete() override;
  void OnPdfFirstContentPainted(base::TimeTicks paint_time) override;
  void SavePdf() override;
  void UpdateContentRestrictions(int32_t content_restrictions) override;
  void SelectionChanged(const gfx::PointF& left,
                        int32_t left_height,
                        const gfx::PointF& right,
                        int32_t right_height) override;
  void SetPluginCanSave(bool can_save) override;
#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  void OnSearchifyStarted() override;
#endif

  // Returns whether document is loaded, at which point, the other calls to
  // document metadata such as `GetPdfBytes`, `GetPageText` can return data.
  bool IsDocumentLoadComplete() const { return is_document_load_complete_; }

  // Get PDF bytes, if they do not exceed the size limit. If called before
  // document is loaded, the callback will be invoked with an empty vector.
  void GetPdfBytes(uint32_t size_limit,
                   pdf::mojom::PdfListener::GetPdfBytesCallback callback);

#if BUILDFLAG(ENABLE_PDF_SAVE_TO_DRIVE)
  void GetSaveDataBufferHandlerForDrive(
      pdf::mojom::SaveRequestType request_type,
      pdf::mojom::PdfListener::GetSaveDataBufferHandlerForDriveCallback
          callback);
#endif

  // Returns text of the given page. If called before document is loaded, the
  // callback will be invoked with an empty string.
  void GetPageText(int32_t page_index,
                   pdf::mojom::PdfListener::GetPageTextCallback callback);

  // Requests the decoded bitmap for an accessibility image node. Runs
  // `callback` with an empty bitmap if the document isn't loaded yet, the
  // image can't be found, or the renderer goes away.
  void GetImageForNode(
      int32_t ax_node_id,
      pdf::mojom::PdfAccessibility::GetImageForNodeCallback callback);

  void GetMostVisiblePageIndex(
      pdf::mojom::PdfListener::GetMostVisiblePageIndexCallback callback);

  // Registers `callback` to be run when document load completes successfully.
  // When the PDF is already loaded, `callback` is invoked immediately. Will not
  // be invoked when the load fails. This is useful to wait for document
  // metadata to be loaded, before calls to `GetPdfBytes()`, `GetPageText()`,
  // `HasMeaningfulText()` and `HasJavaScript()` should be made.
  //
  // This `callback` will run before
  // `PDFDocumentHelperClient::OnDocumentLoadComplete()`.
  void RegisterForDocumentLoadComplete(base::OnceClosure callback);

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  // Returns whether document is searchified.
  bool SearchifyStarted() const { return searchify_started_; }
#endif

  // Queries whether the PDF document has meaningful text. If called before the
  // document is loaded, the callback will be invoked with false.
  void HasMeaningfulText(PdfListener::HasMeaningfulTextCallback callback);

  // Queries whether the PDF document has JavaScript actions. If called before
  // the document is loaded, the callback will be invoked with `false`.
  void HasJavaScript(PdfListener::HasJavaScriptCallback callback);

  // Queries whether the PDF document is password protected. If called before
  // the document is loaded, the callback will be invoked with `false`.
  void IsPasswordProtected(PdfListener::IsPasswordProtectedCallback callback);

  // Highlights the text between the given accessibility text node positions
  // in the selection color, without changing the selection. See
  // `pdf::mojom::PdfAccessibility::SetBlockHighlight()`. Does nothing if
  // called before the document is loaded.
  void SetBlockHighlight(int32_t anchor_node_id,
                         uint32_t anchor_offset,
                         int32_t focus_node_id,
                         uint32_t focus_offset);

  // Removes the highlight set by `SetBlockHighlight()`, if any. Does nothing if
  // called before the document is loaded.
  void ClearBlockHighlight();

 private:
  friend class content::DocumentUserData<PDFDocumentHelper>;

  PDFDocumentHelper(content::RenderFrameHost* rfh,
                    std::unique_ptr<PDFDocumentHelperClient> client);

  content::WebContents& GetWebContents();
  bool IsFocused() const;
  void ClearUnfocusedSelection();
  void InitTouchSelectionClientManager();
  gfx::PointF ConvertFromRoot(const gfx::PointF& point);
  gfx::PointF ConvertToRoot(const gfx::PointF& point);
  gfx::PointF ConvertHelper(const gfx::PointF& point, float scale);
  mojom::PdfAccessibility& GetRemotePdfAccessibility();

  content::RenderFrameHostReceiverSet<mojom::PdfHost> pdf_host_receivers_;
  std::unique_ptr<PDFDocumentHelperClient> const client_;
  raw_ptr<content::TouchSelectionControllerClientManager>
      touch_selection_controller_client_manager_ = nullptr;

  // The `RenderWidgetHost` associated to the frame containing the PDF plugin.
  // This should be null until the plugin is known to have been created; the
  // signal comes from `SetListener()`.
  raw_ptr<content::RenderWidgetHost> pdf_rwh_ = nullptr;

  // Latest selection bounds received from PDFium.
  gfx::PointF selection_left_;
  int32_t selection_left_height_ = 0;
  gfx::PointF selection_right_;
  int32_t selection_right_height_ = 0;
  bool has_selection_ = false;

  bool is_document_load_complete_ = false;

  // Whether the plugin has already reported its first content paint. A
  // renderer sending the report more than once is killed as compromised.
  bool did_report_first_content_paint_ = false;

  // Callbacks to invoke when document load is completed.
  std::vector<base::OnceClosure> document_load_complete_callbacks_;

#if BUILDFLAG(ENABLE_SCREEN_AI_SERVICE)
  bool searchify_started_ = false;
#endif

  mojo::Remote<mojom::PdfListener> remote_pdf_client_;
  mojo::AssociatedRemote<mojom::PdfAccessibility> remote_pdf_accessibility_;

  DOCUMENT_USER_DATA_KEY_DECL();
};

}  // namespace pdf

#endif  // COMPONENTS_PDF_BROWSER_PDF_DOCUMENT_HELPER_H_
