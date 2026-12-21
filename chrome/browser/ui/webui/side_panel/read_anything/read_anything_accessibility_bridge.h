// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_READ_ANYTHING_READ_ANYTHING_ACCESSIBILITY_BRIDGE_H_
#define CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_READ_ANYTHING_READ_ANYTHING_ACCESSIBILITY_BRIDGE_H_

#include <memory>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/timer/timer.h"
#include "chrome/common/read_anything/read_anything.mojom.h"
#include "content/public/browser/scoped_accessibility_mode.h"
#include "content/public/browser/web_contents_observer.h"
#include "pdf/buildflags.h"
#include "ui/accessibility/ax_action_handler_registry.h"
#include "ui/accessibility/ax_node_id_forward.h"
#include "ui/accessibility/ax_tree.h"
#include "ui/accessibility/ax_tree_id.h"

class GURL;
class SkBitmap;

namespace content {
class NavigationHandle;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace gfx {
class Size;
}  // namespace gfx

namespace ui {
class AXNode;
struct AXActionData;
struct AXUpdatesAndEvents;
}  // namespace ui

// LINT.IfChange(ReadAnythingRendererRequestResult)
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class ReadAnythingRendererRequestResult {
  kAllowed = 0,
  kNotObservedTree = 1,
  kDisallowedActionOnPageType = 2,
  kDisallowedActionOnNode = 3,
  kMaxValue = kDisallowedActionOnNode,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/accessibility/enums.xml:ReadAnythingRendererRequestResult)

// Observes a tab's WebContents to enable accessibility, forward updates and
// tree removals for allowed frames to the Reading Mode page, and perform
// validated renderer actions and image fetches against the observed trees.
class ReadAnythingAccessibilityBridge : public ui::AXActionHandlerObserver,
                                        public content::WebContentsObserver {
 public:
  explicit ReadAnythingAccessibilityBridge(
      read_anything::mojom::UntrustedPage& page);
  ReadAnythingAccessibilityBridge(const ReadAnythingAccessibilityBridge&) =
      delete;
  ReadAnythingAccessibilityBridge& operator=(
      const ReadAnythingAccessibilityBridge&) = delete;
  ~ReadAnythingAccessibilityBridge() override;

  // ui::AXActionHandlerObserver:
  void TreeRemoved(ui::AXTreeID ax_tree_id) override;

  // content::WebContentsObserver:
  void AccessibilityEventReceived(
      const ui::AXUpdatesAndEvents& details) override;
  void DidStopLoading() override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;
  void RenderFrameDeleted(content::RenderFrameHost* render_frame_host) override;

  // Observes `web_contents` and enables accessibility on it, resetting
  // accessibility if already enabled so the full tree is sent. Passing null
  // stops observing and releases the accessibility mode.
  void ObserveWebContents(content::WebContents* web_contents);

  // Returns whether the observed WebContents' primary main frame is allowed to
  // be forwarded to the Reading Mode page. Allows unprivileged web/local pages
  // (http(s), file, data, blob, about:blank/srcdoc, or empty initial frames
  // with non-privileged origins) plus desktop chrome://whats-new, and blocks
  // privileged schemes such as chrome://, chrome-untrusted://,
  // chrome-extension://, devtools://, and isolated-app://.
  bool IsAllowedPage() const;

  // Resets cached PDF frame state and stops any pending PDF retry timer, then
  // sends the active accessibility tree ID for the observed WebContents to the
  // page (the PDF content frame for a full-page PDF, the primary main frame
  // otherwise, or an unknown tree ID if no WebContents is observed or the page
  // is not allowed). Does not notify the page if a PDF's content frame
  // hasn't loaded yet.
  void SendActiveTree();

  // Returns whether the observed WebContents is displaying a full-page PDF.
  bool IsPdf() const;

  // Copies the current selection in the observed tab if actions are allowed in
  // its focused frame. Callers must verify transient user activation on the
  // Reading Mode WebUI frame first.
  void OnCopy();

  // Clicks `target_node_id` in `target_tree_id` if it is a known clickable link
  // in an observed tree where actions are allowed. Callers must verify
  // transient user activation on the Reading Mode WebUI frame first.
  void OnLinkClicked(const ui::AXTreeID& target_tree_id,
                     ui::AXNodeID target_node_id);

  // Fetches image data for `target_node_id` in `target_tree_id` if it is a
  // known downloadable image in an observed tree where actions are allowed,
  // and forwards it to `page_` if the tree is still observed when the fetch
  // completes.
  void OnImageDataRequested(const ui::AXTreeID& target_tree_id,
                            ui::AXNodeID target_node_id);

  // Sets the selection in `target_tree_id` if actions are allowed in it.
  // Returns whether the action was dispatched. Callers must verify transient
  // user activation on the Reading Mode WebUI frame first.
  bool OnSelectionChange(const ui::AXTreeID& target_tree_id,
                         ui::AXNodeID anchor_node_id,
                         int anchor_offset,
                         ui::AXNodeID focus_node_id,
                         int focus_offset);

  // Collapses the selection in the observed tab if actions are allowed in its
  // focused frame. Returns whether the request was allowed. Callers must verify
  // transient user activation on the Reading Mode WebUI frame first.
  bool OnCollapseSelection();

 private:
  // Returns whether `tree_id` belongs to a frame whose accessibility data may
  // be sent to, and whose nodes may be acted on by, the Reading Mode page.
  // Requires IsAllowedPage() to be true. Allowed frames are:
  //  - the primary main frame of the observed tab;
  //  - unprivileged subframes of the primary page that are same-origin with
  //    the main frame (excluding opaque, file://, and ChromeOS externalfile:);
  //  - the direct https://www.google.com child of chrome://whats-new;
  //  - for full-page PDFs, the PDF extension host and PDF content frame.
  bool IsObservingTree(const ui::AXTreeID& tree_id) const;

  // Returns whether a renderer request (e.g. a link click or image download)
  // targeting `tree_id` may be acted on, i.e. the tree is observed, actions
  // are allowed in it, and `is_allowed_node` is true. Records the result to
  // `histogram_name`. `request_name` describes the request in logs.
  bool CheckAndRecordRendererRequestAllowed(const ui::AXTreeID& tree_id,
                                            std::string_view histogram_name,
                                            std::string_view request_name,
                                            bool is_allowed_node = true) const;

  // Returns false if the target tree has no action handler.
  bool PerformActionInTargetTree(const ui::AXActionData& data);

  // Applies `details` to the copy of its tree in `observed_trees_`, so node
  // actions only act on nodes that currently match the expected type.
  void UpdateObservedTree(const ui::AXUpdatesAndEvents& details);

  // Used to verify if an incoming action request (e.g. clicking a link or
  // downloading an image) is allowed on the current tree. Actions are allowed
  // if the page is HTTP/HTTPS or a PDF.
  bool AreActionsAllowedInTree(const ui::AXTreeID& tree_id) const;

  // Returns `node_id` in the copy of `tree_id` in `observed_trees_`, or null if
  // either is unknown.
  const ui::AXNode* GetObservedNode(const ui::AXTreeID& tree_id,
                                    ui::AXNodeID node_id) const;
  bool IsAllowedLinkNode(const ui::AXTreeID& tree_id,
                         ui::AXNodeID node_id) const;
  bool IsAllowedImageNode(const ui::AXTreeID& tree_id,
                          ui::AXNodeID node_id) const;

  void OnImageDataDownloaded(const ui::AXTreeID& target_tree_id,
                             ui::AXNodeID node_id,
                             int id,
                             int http_status_code,
                             const GURL& image_url,
                             const std::vector<SkBitmap>& bitmaps,
                             const std::vector<gfx::Size>& sizes);

#if BUILDFLAG(ENABLE_PDF)
  void OnPdfImageDataReceived(const ui::AXTreeID& target_tree_id,
                              ui::AXNodeID node_id,
                              const SkBitmap& bitmap);
#endif  // BUILDFLAG(ENABLE_PDF)

  // Sends the PDF content frame's tree if it now exists. Returns whether the
  // frame has been found.
  bool CheckForPdfContentFrame();

  // The Reading Mode WebUI page that receives forwarded accessibility updates.
  // Owned by ReadAnythingUntrustedPageHandler and must outlive this bridge.
  // Declared before observers and timers so it stays valid until they stop.
  raw_ref<read_anything::mojom::UntrustedPage> page_;

  // Whether the observed page is a PDF whose content frame has been sent.
  // Allows re-checking after load or frame events until the frame appears.
  bool is_pdf_with_frame_ = false;

  // Enables the kReadAnythingAXMode accessibility mode flags for the
  // WebContents.
  std::unique_ptr<content::ScopedAccessibilityMode> scoped_accessibility_mode_;

  // IDs of trees whose data has been sent to `page_`, either through
  // AccessibilityEventReceived() or SendActiveTree(). Used to forward
  // only removals of those trees, because AXActionHandlerRegistry reports tree
  // removals for every tree in the browser.
  base::flat_set<ui::AXTreeID> forwarded_tree_ids_;

  // Copies of forwarded accessibility trees, used to check that link clicks
  // and image data requests target a current link or image node. A tree is
  // dropped when it is removed or an update fails to apply.
  base::flat_map<ui::AXTreeID, std::unique_ptr<ui::AXTree>> observed_trees_;

  // Observes the AXActionHandlerRegistry for AXTree removals.
  base::ScopedObservation<ui::AXActionHandlerRegistry,
                          ui::AXActionHandlerObserver>
      ax_action_handler_observer_{this};

  // Timer used for checking for pdf contents after the page has loaded.
  // Otherwise, it may incorrectly return that the page is not a pdf if
  // reading mode checks if a page is a pdf immediately after loading.
  base::OneShotTimer timer_;

  base::WeakPtrFactory<ReadAnythingAccessibilityBridge> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_SIDE_PANEL_READ_ANYTHING_READ_ANYTHING_ACCESSIBILITY_BRIDGE_H_
