// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/side_panel/read_anything/read_anything_accessibility_bridge.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/check.h"
#include "base/containers/map_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/pdf/common/constants.h"
#include "content/public/browser/browser_accessibility_state.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "extensions/browser/mime_handler/mime_handler_stream_manager.h"
#include "pdf/buildflags.h"
#include "services/metrics/public/cpp/ukm_source_id.h"
#include "services/network/public/cpp/header_util.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/accessibility/ax_action_data.h"
#include "ui/accessibility/ax_action_handler_base.h"
#include "ui/accessibility/ax_action_handler_registry.h"
#include "ui/accessibility/ax_enums.mojom-shared.h"
#include "ui/accessibility/ax_mode.h"
#include "ui/accessibility/ax_node.h"
#include "ui/accessibility/ax_node_data.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_role_properties.h"
#include "ui/accessibility/ax_tree_id.h"
#include "ui/accessibility/ax_tree_update.h"
#include "ui/accessibility/ax_updates_and_events.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"
#include "url/url_constants.h"

#if BUILDFLAG(ENABLE_PDF)
#include "components/pdf/browser/pdf_document_helper.h"
#include "components/pdf/browser/pdf_frame_util.h"
#include "ui/accessibility/accessibility_features.h"
#endif  // BUILDFLAG(ENABLE_PDF)

#if BUILDFLAG(IS_CHROMEOS)
#include "content/public/common/url_constants.h"
#endif

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
#include "chrome/common/webui_url_constants.h"
#endif

namespace {

// All AXMode flags of kAXModeWebContentsOnly are needed. |ui::AXMode::kHTML| is
// needed for retrieving the `aria-expanded` attribute.
// |ui::AXMode::kExtendedProperties| is needed for HTML tag, and heading level
// information. |ui::AXMode::kInlineTextBoxes| is needed for complete screen2x
// output -- if excluded, some nodes from the tree will not be identified as
// content nodes.
// TODO(crbug.com/366000250): kHTML is a heavy-handed approach as it copies all
// HTML attributes into the accessibility tree. It should be removed ASAP.
constexpr ui::AXMode kReadAnythingAXMode =
    ui::kAXModeWebContentsOnly | ui::AXMode::kHTML;

// The amount of time reading mode should wait after getting the DidStopLoading
// callback before checking if the current page is a pdf. It's possible to
// receive the callback for the page before the pdf has finished loading, which
// results in the last committed origin being invalid.
constexpr base::TimeDelta kPdfLoadDelay = base::Seconds(1);

constexpr std::string_view kRendererLinkRequestHistogram =
    "Accessibility.ReadAnything.RendererRequestForLinkClick.Result";
constexpr std::string_view kRendererImageRequestHistogram =
    "Accessibility.ReadAnything.RendererRequestForImageDataDownload.Result";
constexpr std::string_view kRendererSelectionRequestHistogram =
    "Accessibility.ReadAnything.RendererRequestForSelection.Result";
constexpr std::string_view kRendererCopyRequestHistogram =
    "Accessibility.ReadAnything.RendererRequestForCopy.Result";
constexpr std::string_view kRendererCollapseSelectionRequestHistogram =
    "Accessibility.ReadAnything.RendererRequestForCollapseSelection.Result";

// Returns whether `scheme` is an unprivileged origin scheme allowed for
// Reading Mode content frames.
bool IsAllowedScheme(std::string_view scheme) {
  bool allowed = scheme == url::kHttpScheme || scheme == url::kHttpsScheme ||
                 scheme == url::kFileScheme;
#if BUILDFLAG(IS_CHROMEOS)
  allowed = allowed || scheme == content::kExternalFileScheme;
#endif
  return allowed;
}

// Returns whether `rfh` is an unprivileged frame whose content may be
// forwarded to the untrusted Reading Mode WebUI (returns false if null).
// Allowlists http(s), file, data, blob, about:blank/srcdoc, empty initial
// frames, and (on ChromeOS) externalfile:, and rejects privileged
// schemes/bindings (chrome://, chrome-untrusted://, chrome-extension://,
// devtools://, isolated-app://).
bool IsAllowedContentFrame(content::RenderFrameHost* rfh) {
  if (!rfh || rfh->GetWebUI() || !rfh->GetEnabledBindings().empty()) {
    return false;
  }
  const GURL& url = rfh->GetLastCommittedURL();
  const bool allowed_url = IsAllowedScheme(url.scheme()) || url.is_empty() ||
                           url.IsAboutBlank() || url.IsAboutSrcdoc() ||
                           url.SchemeIsBlob() || url.SchemeIs(url::kDataScheme);
  if (!allowed_url) {
    return false;
  }
  // Check the origin (or precursor origin if opaque) so about:blank, srcdoc,
  // blob:, and data: frames inherited from privileged pages stay blocked.
  const url::Origin& origin = rfh->GetLastCommittedOrigin();
  const url::SchemeHostPort& tuple = origin.GetTupleOrPrecursorTupleIfOpaque();
  if (!tuple.IsValid()) {
    return origin.opaque();
  }
  return IsAllowedScheme(tuple.scheme());
}

// Returns whether `main_frame` may be forwarded to Reading Mode (returns false
// if null). Allows unprivileged content frames and, on Windows, Mac, and Linux,
// chrome://whats-new.
bool IsAllowedMainFrame(content::RenderFrameHost* main_frame) {
  if (IsAllowedContentFrame(main_frame)) {
    return true;
  }
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  // Desktop chrome://whats-new is the one allowed WebUI main frame; its
  // distillable article lives in an embedded https://www.google.com iframe.
  return main_frame && main_frame->GetLastCommittedOrigin().IsSameOriginWith(
                           GURL(chrome::kChromeUIWhatsNewURL));
#else
  return false;
#endif
}

// The contents MIME type is fixed when the main frame commits, so this reliably
// identifies full-page PDFs before their content frame exists. Only allow
// unprivileged origins so extension/WebUI PDFs aren't treated as allowed PDFs.
bool IsFullPagePdf(content::WebContents* contents) {
  return contents && contents->GetContentsMimeType() == pdf::kPDFMimeType &&
         IsAllowedContentFrame(contents->GetPrimaryMainFrame());
}

// Returns the frame hosting the PDF's contents, or nullptr if `contents` is
// not displaying a PDF or the frame does not exist yet. This is the frame that
// `PdfAccessibilityTree` serializes the PDF's accessibility nodes into, so its
// tree is the one holding the PDF text.
//
// The content frame is a child of the PDF extension host, which is itself a
// child of the primary main frame. This mirrors the resolution used by printing
// (printing::GetRenderFrameHostToUse) and Mahi (mahi::GetPDFRenderFrameHost).
content::RenderFrameHost* FindPdfContentFrame(content::WebContents* contents) {
#if BUILDFLAG(ENABLE_PDF)
  content::RenderFrameHost* extension_host =
      pdf_frame_util::FindFullPagePdfExtensionHost(contents);
  return extension_host ? pdf_frame_util::FindPdfChildFrame(extension_host)
                        : nullptr;
#else
  return nullptr;
#endif  // BUILDFLAG(ENABLE_PDF)
}

// Returns whether `rfh` is a subframe of the primary page that the primary main
// frame can already script, i.e. it is same-origin with it. Opaque main frame
// origins are excluded because opaque-origin frames cannot script each other.
// file:// and ChromeOS externalfile: main frame origins are excluded because
// all URLs of each scheme share one url::Origin even though Blink isolates
// local files from each other.
bool IsSameOriginSubframe(content::RenderFrameHost* rfh,
                          content::RenderFrameHost* main_frame) {
  const url::Origin& main_origin = main_frame->GetLastCommittedOrigin();
  return rfh->GetMainFrame() == main_frame && !main_origin.opaque() &&
         main_origin.scheme() != url::kFileScheme &&
#if BUILDFLAG(IS_CHROMEOS)
         main_origin.scheme() != content::kExternalFileScheme &&
#endif
         rfh->GetLastCommittedOrigin().IsSameOriginWith(main_origin);
}

#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
// chrome://whats-new renders its content in a single https://www.google.com
// child frame (see the frame-src CSP in WhatsNewUI). Reading mode distills that
// frame directly.
constexpr char kWhatsNewEmbeddedContentOrigin[] = "https://www.google.com";
#endif

// chrome://whats-new only exists on Windows, Mac and Linux.
bool IsWhatsNewEmbeddedContentFrame(content::RenderFrameHost* rfh,
                                    content::RenderFrameHost* main_frame) {
#if BUILDFLAG(IS_WIN) || BUILDFLAG(IS_MAC) || BUILDFLAG(IS_LINUX)
  return rfh->GetParent() == main_frame &&
         main_frame->GetLastCommittedOrigin().IsSameOriginWith(
             GURL(chrome::kChromeUIWhatsNewURL)) &&
         rfh->GetLastCommittedOrigin().IsSameOriginWith(
             GURL(kWhatsNewEmbeddedContentOrigin));
#else
  return false;
#endif
}

// Returns the tree ID of the focused frame of `contents`, its primary main
// frame if no frame has focus, or an unknown ID if `contents` is null.
ui::AXTreeID GetFocusedFrameTreeId(content::WebContents* contents) {
  if (!contents) {
    return ui::AXTreeIDUnknown();
  }
  content::RenderFrameHost* frame = contents->GetFocusedFrame();
  if (!frame) {
    frame = contents->GetPrimaryMainFrame();
  }
  return frame->GetAXTreeID();
}

// Returns whether `node` is a link that Reading Mode may click. Requiring an
// HTTP(S) URL excludes non-anchor ARIA links (e.g. <div role="link">) and
// javascript: URLs, matching ReadAnythingAppController::GetUrl().
bool IsClickableLinkNode(const ui::AXNode& node) {
  return ui::IsLink(node.GetRole()) &&
         GURL(node.GetStringAttribute(ax::mojom::StringAttribute::kUrl))
             .SchemeIsHTTPOrHTTPS();
}

// Returns whether `node` is an image that Reading Mode may request pixel data
// for. Requiring an <img> HTML tag (or an untagged PDF image node) excludes
// <video> and <canvas> elements regardless of ARIA role. Ignored nodes are
// rejected because Reading Mode doesn't display them, and the tag check alone
// doesn't catch them: AXObject::Serialize() still sends kHtmlTag for focusable
// ignored nodes. Invisible nodes are rejected because the page doesn't show
// them, so their pixels aren't content Reading Mode should read.
bool IsDownloadableImageNode(const ui::AXNode& node, bool is_pdf) {
  if (node.IsIgnored() || node.data().IsInvisible()) {
    return false;
  }
  const std::string& html_tag =
      node.GetStringAttribute(ax::mojom::StringAttribute::kHtmlTag);
  if (is_pdf) {
    return node.GetRole() == ax::mojom::Role::kImage && html_tag.empty();
  }
  return base::EqualsCaseInsensitiveASCII(html_tag, "img");
}

}  // namespace

ReadAnythingAccessibilityBridge::ReadAnythingAccessibilityBridge(
    read_anything::mojom::UntrustedPage& page)
    : page_(page) {
  ax_action_handler_observer_.Observe(
      ui::AXActionHandlerRegistry::GetInstance());
}

ReadAnythingAccessibilityBridge::~ReadAnythingAccessibilityBridge() {
  ObserveWebContents(nullptr);
}

void ReadAnythingAccessibilityBridge::ObserveWebContents(
    content::WebContents* web_contents) {
  timer_.Stop();
  is_pdf_with_frame_ = false;
  Observe(web_contents);
  if (!web_contents) {
    scoped_accessibility_mode_.reset();
    return;
  }

  // Enable accessibility for the top level render frame and all descendants.
  // This causes AXTreeSerializer to reset and send accessibility events of the
  // AXTree when it is re-serialized.

  // Force a reset if web accessibility is already enabled to ensure that new
  // observers of accessibility events get the full accessibility tree from
  // scratch.
  const bool need_reset =
      web_contents->GetAccessibilityMode().has_mode(ui::AXMode::kWebContents);

  scoped_accessibility_mode_ =
      content::BrowserAccessibilityState::GetInstance()
          ->CreateScopedModeForWebContents(web_contents, kReadAnythingAXMode);

  if (need_reset) {
    web_contents->ResetAccessibility();
  }
}

///////////////////////////////////////////////////////////////////////////////
// ui::AXActionHandlerObserver:
///////////////////////////////////////////////////////////////////////////////

void ReadAnythingAccessibilityBridge::TreeRemoved(ui::AXTreeID ax_tree_id) {
  // The registry reports removals for every tree in the browser; only tell the
  // renderer about trees it was sent.
  if (forwarded_tree_ids_.erase(ax_tree_id)) {
    observed_trees_.erase(ax_tree_id);
    page_->OnAXTreeDestroyed(ax_tree_id);
  }
}

///////////////////////////////////////////////////////////////////////////////
// content::WebContentsObserver:
///////////////////////////////////////////////////////////////////////////////

void ReadAnythingAccessibilityBridge::DidStopLoading() {
  // It's possible for the value of GetLastCommittedOrigin to be invalid when
  // DidStopLoading is first received, but because of how rapidly the last
  // committed origin changes, reading mode would never receive the correct
  // callback from WebContentsObserver, even if it listened for
  // LastCommittedOrigin change events. Therefore, if the main page is not
  // recognized as a pdf after the page finishes loading, check again after
  // a small delay. This will allow PDFs to be more reliably distilled when
  // they're opened while reading mode is already opened.
  if (!CheckForPdfContentFrame()) {
    timer_.Start(
        FROM_HERE, kPdfLoadDelay,
        base::BindOnce(
            base::IgnoreResult(
                &ReadAnythingAccessibilityBridge::CheckForPdfContentFrame),
            base::Unretained(this)));
  }
}

void ReadAnythingAccessibilityBridge::RenderFrameDeleted(
    content::RenderFrameHost* render_frame_host) {
  // `is_pdf_with_frame_` is otherwise only cleared when a caller invokes
  // ObserveWebContents() or SendActiveTree() (e.g. on a primary page change),
  // so clear it here to resume looking for a PDF content frame if the current
  // one goes away without a navigation, such as when the plugin crashes.
  content::WebContents* contents = web_contents();
  if (is_pdf_with_frame_ && contents &&
      render_frame_host == FindPdfContentFrame(contents)) {
    is_pdf_with_frame_ = false;
  }
}

void ReadAnythingAccessibilityBridge::DidFinishNavigation(
    content::NavigationHandle* navigation_handle) {
  if (!navigation_handle->HasCommitted()) {
    return;
  }
  if (!navigation_handle->IsInPrimaryMainFrame() &&
      IsFullPagePdf(web_contents())) {
    CheckForPdfContentFrame();
  }
}

void ReadAnythingAccessibilityBridge::AccessibilityEventReceived(
    const ui::AXUpdatesAndEvents& details) {
  // Only forward accessibility data for frames that Reading Mode distills.
  if (!IsObservingTree(details.ax_tree_id)) {
    DVLOG(2) << "Dropping accessibility event for tree " << details.ax_tree_id;
    return;
  }
  forwarded_tree_ids_.insert(details.ax_tree_id);
  UpdateObservedTree(details);
  page_->AccessibilityEventReceived(details.ax_tree_id, details.updates,
                                    details.events);
}

///////////////////////////////////////////////////////////////////////////////
// ReadAnythingAccessibilityBridge:
///////////////////////////////////////////////////////////////////////////////

bool ReadAnythingAccessibilityBridge::IsAllowedPage() const {
  return web_contents() &&
         IsAllowedMainFrame(web_contents()->GetPrimaryMainFrame());
}

void ReadAnythingAccessibilityBridge::SendActiveTree() {
  timer_.Stop();
  is_pdf_with_frame_ = false;
  if (!IsAllowedPage()) {
    VLOG(1) << "Sending unknown tree because contents unavailable or not "
               "allowed";
    page_->OnActiveAXTreeIDChanged(ui::AXTreeIDUnknown(), ukm::kInvalidSourceId,
                                   /*is_pdf=*/false);
    return;
  }

  if (IsPdf()) {
    CheckForPdfContentFrame();
    return;
  }

  content::RenderFrameHost* rfh = web_contents()->GetPrimaryMainFrame();
  VLOG(1) << "Sending non-pdf tree with id " << rfh->GetAXTreeID();
  forwarded_tree_ids_.insert(rfh->GetAXTreeID());
  page_->OnActiveAXTreeIDChanged(rfh->GetAXTreeID(), rfh->GetPageUkmSourceId(),
                                 /*is_pdf=*/false);
}

void ReadAnythingAccessibilityBridge::OnCopy() {
  content::WebContents* contents = web_contents();
  if (!CheckAndRecordRendererRequestAllowed(GetFocusedFrameTreeId(contents),
                                            kRendererCopyRequestHistogram,
                                            "copy")) {
    return;
  }
  contents->Copy();
}

void ReadAnythingAccessibilityBridge::OnLinkClicked(
    const ui::AXTreeID& target_tree_id,
    ui::AXNodeID target_node_id) {
  if (!CheckAndRecordRendererRequestAllowed(
          target_tree_id, kRendererLinkRequestHistogram, "link click",
          IsAllowedLinkNode(target_tree_id, target_node_id))) {
    return;
  }

  if (!ui::IsValidAXNodeIDFromRenderer(target_node_id)) {
    VLOG(1) << "Received link click request with invalid target_node_id "
            << target_node_id;
    return;
  }
  ui::AXActionData action_data;
  action_data.target_tree_id = target_tree_id;
  action_data.action = ax::mojom::Action::kDoDefault;
  action_data.target_node_id = target_node_id;

  PerformActionInTargetTree(action_data);
}

void ReadAnythingAccessibilityBridge::OnImageDataRequested(
    const ui::AXTreeID& target_tree_id,
    ui::AXNodeID target_node_id) {
  if (!CheckAndRecordRendererRequestAllowed(
          target_tree_id, kRendererImageRequestHistogram, "image data",
          IsAllowedImageNode(target_tree_id, target_node_id))) {
    return;
  }

  if (!ui::IsValidAXNodeIDFromRenderer(target_node_id)) {
    VLOG(1) << "Received image data request with invalid target_node_id "
            << target_node_id;
    return;
  }

#if BUILDFLAG(ENABLE_PDF)
  if (features::IsPdfAccessibilityHeuristicEnhancementsEnabled()) {
    if (auto* rfh = content::RenderFrameHost::FromAXTreeID(target_tree_id)) {
      if (auto* pdf_helper =
              pdf::PDFDocumentHelper::GetForCurrentDocument(rfh)) {
        pdf_helper->GetImageForNode(
            target_node_id,
            base::BindOnce(
                &ReadAnythingAccessibilityBridge::OnPdfImageDataReceived,
                weak_factory_.GetWeakPtr(), target_tree_id, target_node_id));
        return;
      }
    }
  }
#endif  // BUILDFLAG(ENABLE_PDF)

  web_contents()->DownloadImageFromAxNode(
      target_tree_id, target_node_id,
      /*preferred_size=*/gfx::Size(),
      /*max_bitmap_size=*/0, /*bypass_cache=*/false,
      base::BindOnce(&ReadAnythingAccessibilityBridge::OnImageDataDownloaded,
                     weak_factory_.GetWeakPtr(), target_tree_id,
                     target_node_id));
}

bool ReadAnythingAccessibilityBridge::OnSelectionChange(
    const ui::AXTreeID& target_tree_id,
    ui::AXNodeID anchor_node_id,
    int anchor_offset,
    ui::AXNodeID focus_node_id,
    int focus_offset) {
  if (!CheckAndRecordRendererRequestAllowed(
          target_tree_id, kRendererSelectionRequestHistogram, "selection")) {
    return false;
  }

  if (!ui::IsValidAXNodeIDFromRenderer(anchor_node_id)) {
    VLOG(1) << "Received selection request with invalid anchor_node_id "
            << anchor_node_id;
    return false;
  }
  if (!ui::IsValidAXNodeIDFromRenderer(focus_node_id)) {
    VLOG(1) << "Received selection request with invalid focus_node_id "
            << focus_node_id;
    return false;
  }
  ui::AXActionData action_data;
  action_data.target_tree_id = target_tree_id;
  action_data.action = ax::mojom::Action::kSetSelection;
  action_data.anchor_node_id = anchor_node_id;
  action_data.anchor_offset = anchor_offset;
  action_data.focus_node_id = focus_node_id;
  action_data.focus_offset = focus_offset;

  return PerformActionInTargetTree(action_data);
}

bool ReadAnythingAccessibilityBridge::OnCollapseSelection() {
  content::WebContents* contents = web_contents();
  if (!CheckAndRecordRendererRequestAllowed(
          GetFocusedFrameTreeId(contents),
          kRendererCollapseSelectionRequestHistogram, "collapse selection")) {
    return false;
  }

  contents->CollapseSelection();
  return true;
}

void ReadAnythingAccessibilityBridge::OnImageDataDownloaded(
    const ui::AXTreeID& target_tree_id,
    ui::AXNodeID node_id,
    int id,
    int http_status_code,
    const GURL& image_url,
    const std::vector<SkBitmap>& bitmaps,
    const std::vector<gfx::Size>& sizes) {
  // The target frame may have been removed or navigated while the image was
  // downloading.
  if (!IsObservingTree(target_tree_id)) {
    return;
  }
  if (!ui::IsValidAXNodeIDFromRenderer(node_id)) {
    VLOG(1) << "Received image data download notification with invalid node_id "
            << node_id;
    return;
  }

  bool download_was_successful =
      network::IsSuccessfulStatus(http_status_code) || http_status_code == 0;

  if (!download_was_successful || bitmaps.empty()) {
    // If there was a failure, leave the canvas empty.
    return;
  }
  // There should be at least one image.
  const auto& bitmap = bitmaps[0];
  if (bitmap.isNull()) {
    // If there was a failure, leave the canvas empty.
    return;
  }
  page_->OnImageDataDownloaded(target_tree_id, node_id, bitmap);
}

bool ReadAnythingAccessibilityBridge::PerformActionInTargetTree(
    const ui::AXActionData& data) {
  CHECK(IsObservingTree(data.target_tree_id));
  ui::AXActionHandlerBase* handler =
      ui::AXActionHandlerRegistry::GetInstance()->GetActionHandler(
          data.target_tree_id);
  if (!handler) {
    return false;
  }
  handler->PerformAction(data);
  return true;
}

#if BUILDFLAG(ENABLE_PDF)
void ReadAnythingAccessibilityBridge::OnPdfImageDataReceived(
    const ui::AXTreeID& target_tree_id,
    ui::AXNodeID node_id,
    const SkBitmap& bitmap) {
  CHECK(features::IsPdfAccessibilityHeuristicEnhancementsEnabled());
  // The target frame may have been removed or navigated while the image was
  // being fetched.
  if (!IsObservingTree(target_tree_id) ||
      !ui::IsValidAXNodeIDFromRenderer(node_id) || bitmap.drawsNothing()) {
    return;
  }
  page_->OnImageDataDownloaded(target_tree_id, node_id, bitmap);
}
#endif  // BUILDFLAG(ENABLE_PDF)

bool ReadAnythingAccessibilityBridge::IsPdf() const {
  // Embedded PDFs also attach a `MimeHandlerStreamManager`, so also check that
  // the tab itself is a PDF.
  return IsFullPagePdf(web_contents()) &&
         !!extensions::mime_handler::MimeHandlerStreamManager::FromWebContents(
             web_contents());
}

bool ReadAnythingAccessibilityBridge::CheckForPdfContentFrame() {
  // The PDF content frame may not exist yet when SendActiveTree() runs.
  // If it has since appeared, notify the page of the PDF tree.
  if (is_pdf_with_frame_ || !IsPdf()) {
    return is_pdf_with_frame_;
  }

  if (content::RenderFrameHost* pdf_rfh = FindPdfContentFrame(web_contents())) {
    timer_.Stop();
    is_pdf_with_frame_ = true;
    VLOG(1) << "Sending pdf tree with id " << pdf_rfh->GetAXTreeID();
    forwarded_tree_ids_.insert(pdf_rfh->GetAXTreeID());
    page_->OnActiveAXTreeIDChanged(
        pdf_rfh->GetAXTreeID(), pdf_rfh->GetPageUkmSourceId(), /*is_pdf=*/true);
  } else {
    VLOG(1) << "Page is a pdf, but has no pdf frame yet";
  }
  return is_pdf_with_frame_;
}

bool ReadAnythingAccessibilityBridge::IsObservingTree(
    const ui::AXTreeID& tree_id) const {
  content::RenderFrameHost* rfh =
      content::RenderFrameHost::FromAXTreeID(tree_id);
  if (!rfh) {
    return false;
  }

  content::WebContents* contents = web_contents();
  if (!IsAllowedPage()) {
    return false;
  }

  if (!IsPdf()) {
    // `contents`' main frame was already allowed above. Allow that main frame
    // itself, or an unprivileged subframe that is same-origin with it (or the
    // chrome://whats-new article iframe).
    content::RenderFrameHost* main_frame = contents->GetPrimaryMainFrame();
    if (rfh == main_frame) {
      return true;
    }
    return IsAllowedContentFrame(rfh) &&
           (IsSameOriginSubframe(rfh, main_frame) ||
            IsWhatsNewEmbeddedContentFrame(rfh, main_frame));
  }

#if BUILDFLAG(ENABLE_PDF)
  content::RenderFrameHost* pdf_rfh =
      pdf_frame_util::FindFullPagePdfExtensionHost(contents);
  if (!pdf_rfh) {
    return false;
  }
  if (rfh == pdf_rfh) {
    return true;
  }

  // `pdf_rfh` is the extension host, while PDF content lives
  // in its child frame. Accept both so requests targeting either the extension
  // host or the content frame succeed.
  return rfh == pdf_frame_util::FindPdfChildFrame(pdf_rfh);
#else
  return false;
#endif  // BUILDFLAG(ENABLE_PDF)
}

bool ReadAnythingAccessibilityBridge::AreActionsAllowedInTree(
    const ui::AXTreeID& tree_id) const {
  content::RenderFrameHost* rfh =
      content::RenderFrameHost::FromAXTreeID(tree_id);
  if (!rfh || rfh->IsErrorDocument()) {
    return false;
  }

  return IsPdf() || rfh->GetLastCommittedURL().SchemeIsHTTPOrHTTPS();
}

void ReadAnythingAccessibilityBridge::UpdateObservedTree(
    const ui::AXUpdatesAndEvents& details) {
  auto tree_entry = observed_trees_.find(details.ax_tree_id);
  for (const ui::AXTreeUpdate& update : details.updates) {
    if (tree_entry == observed_trees_.end()) {
      if (update.root_id == ui::kInvalidAXNodeID) {
        // Wait for an update with a root before unserializing into an empty
        // tree, e.g. after TreeRemoved() or an earlier unserialize failure.
        continue;
      }
      // Start tracking this tree now that an update with a root arrived.
      tree_entry =
          observed_trees_
              .emplace(details.ax_tree_id, std::make_unique<ui::AXTree>())
              .first;
    }
    ui::AXTree& tree = *tree_entry->second;
    if (!tree.Unserialize(update)) {
      // Node actions in this tree are rejected until it is sent again in full.
      VLOG(1) << "Failed to apply accessibility update: " << tree.error();
      observed_trees_.erase(tree_entry);
      // Reset the entry and continue the loop in case a later rooted update in
      // this batch reinitializes the tree.
      tree_entry = observed_trees_.end();
    }
  }
}

bool ReadAnythingAccessibilityBridge::CheckAndRecordRendererRequestAllowed(
    const ui::AXTreeID& tree_id,
    std::string_view histogram_name,
    std::string_view request_name,
    bool is_allowed_node) const {
  if (!IsObservingTree(tree_id)) {
    base::UmaHistogramEnumeration(
        histogram_name, ReadAnythingRendererRequestResult::kNotObservedTree);
    VLOG(1) << "Received " << request_name << " request for tree_id " << tree_id
            << " which is not currently being observed";
    return false;
  }

  if (!AreActionsAllowedInTree(tree_id)) {
    base::UmaHistogramEnumeration(
        histogram_name,
        ReadAnythingRendererRequestResult::kDisallowedActionOnPageType);
    VLOG(1) << "Ignoring " << request_name
            << " request on non-HTTP/HTTPS frame";
    return false;
  }

  if (!is_allowed_node) {
    base::UmaHistogramEnumeration(
        histogram_name,
        ReadAnythingRendererRequestResult::kDisallowedActionOnNode);
    VLOG(1) << "Ignoring " << request_name << " request on disallowed node";
    return false;
  }

  base::UmaHistogramEnumeration(histogram_name,
                                ReadAnythingRendererRequestResult::kAllowed);
  return true;
}

const ui::AXNode* ReadAnythingAccessibilityBridge::GetObservedNode(
    const ui::AXTreeID& tree_id,
    ui::AXNodeID node_id) const {
  const std::unique_ptr<ui::AXTree>* tree =
      base::FindOrNull(observed_trees_, tree_id);
  return tree ? (*tree)->GetFromId(node_id) : nullptr;
}

bool ReadAnythingAccessibilityBridge::IsAllowedLinkNode(
    const ui::AXTreeID& tree_id,
    ui::AXNodeID node_id) const {
  const ui::AXNode* node = GetObservedNode(tree_id, node_id);
  return node && IsClickableLinkNode(*node);
}

bool ReadAnythingAccessibilityBridge::IsAllowedImageNode(
    const ui::AXTreeID& tree_id,
    ui::AXNodeID node_id) const {
  const ui::AXNode* node = GetObservedNode(tree_id, node_id);
  return node && IsDownloadableImageNode(*node, IsPdf());
}
