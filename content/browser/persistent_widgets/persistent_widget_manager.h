// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_PERSISTENT_WIDGETS_PERSISTENT_WIDGET_MANAGER_H_
#define CONTENT_BROWSER_PERSISTENT_WIDGETS_PERSISTENT_WIDGET_MANAGER_H_

#include <memory>
#include <string>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/functional/function_ref.h"
#include "base/memory/weak_ptr.h"
#include "content/common/content_export.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "mojo/public/cpp/bindings/associated_receiver_set.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"
#include "third_party/blink/public/mojom/persistent_widgets/persistent_widgets.mojom.h"
#include "url/gurl.h"

namespace content {

class PersistentWidgetPageHolder;
class RenderFrameHostImpl;

class CONTENT_EXPORT PersistentWidgetManager
    : public WebContentsObserver,
      public WebContentsUserData<PersistentWidgetManager>,
      public blink::mojom::PersistentWidgetManager {
 public:
  ~PersistentWidgetManager() override;

  static void BindReceiver(
      RenderFrameHost* render_frame_host,
      mojo::PendingAssociatedReceiver<blink::mojom::PersistentWidgetManager>
          receiver);

  // Uniquely identifies a persistent widget within a WebContents by its URL and
  // ID. ID comes from the id attribute on the HTML <persistentwidget> element.
  // Multiple widgets can be attached within a WebContents, and each is keyed by
  // both its URL and ID.
  struct WidgetKey {
    // The URL of the persistent widget (from the src attribute of the
    // <persistentwidget> element).
    GURL url;
    // The identifier of the persistent widget (from the id attribute of the
    // <persistentwidget> element).
    std::string id;

    // Required for using WidgetKey as a key in base::flat_map.
    friend auto operator<=>(const WidgetKey&, const WidgetKey&) = default;
  };

  void RemoveAllWidgets();

  // Called when the outer delegate FrameTreeNode that `holder` is attached to
  // is being destroyed, e.g. because the <persistentwidget> element was
  // removed from its document. Detaches `holder` from that node and destroys
  // the widget.
  // TODO(crbug.com/537818859): Keep the widget alive when it should persist
  // across a navigation of its embedder.
  void DestroyWidget(PersistentWidgetPageHolder* holder);

  size_t GetWidgetCountForTesting() const { return widgets_.size(); }

  // blink::mojom::PersistentWidgetManager implementation.
  void GetOrCreatePersistentWidget(
      const GURL& url,
      const std::string& id,
      blink::mojom::RemoteFrameInterfacesFromRendererPtr
          remote_frame_interfaces,
      GetOrCreatePersistentWidgetCallback callback) override;

  // WebContentsObserver implementation.
  void RenderFrameDeleted(RenderFrameHost* render_frame_host) override;
  void FrameDeleted(FrameTreeNodeId frame_tree_node_id) override;
  void RenderFrameHostChanged(RenderFrameHost* old_host,
                              RenderFrameHost* new_host) override;
  void PrimaryPageChanged(Page& page) override;

 private:
  explicit PersistentWidgetManager(WebContents* web_contents);
  friend class WebContentsUserData<PersistentWidgetManager>;

  void DeletePendingWidgets();
  // Removes the holders matching `predicate` from `widgets_` and returns them
  // without destroying them.
  std::vector<std::unique_ptr<PersistentWidgetPageHolder>> ExtractWidgetsIf(
      base::FunctionRef<bool(PersistentWidgetPageHolder&)> predicate);
  void EraseWidgetsIf(
      base::FunctionRef<bool(PersistentWidgetPageHolder&)> predicate);
  void ErasePendingWidgetsIf(
      base::FunctionRef<bool(PersistentWidgetPageHolder&)> predicate);
  // Removes the holders matching `predicate` from `widgets_`. Those whose
  // widget process is still alive are destroyed synchronously. Those whose
  // widget process is dead may be in the middle of handling that process
  // death, so they are moved to `pending_deletion_widgets_` and destroyed in a
  // posted task.
  void DestroyOrDeferWidgetsIf(
      base::FunctionRef<bool(PersistentWidgetPageHolder&)> predicate);

  // Map of all persistent widgets owned by this WebContents, keyed by their
  // URL and ID (WidgetKey). Each entry owns the PersistentWidgetPageHolder that
  // manages the widget's inner FrameTree and lifetime. A WebContents typically
  // hosts only a small number of persistent widgets, so a flat_map is used.
  base::flat_map<WidgetKey, std::unique_ptr<PersistentWidgetPageHolder>>
      widgets_;

  // Widgets removed from `widgets_` that are awaiting destruction—either
  // temporarily while `DetachOuter()` runs during replacement (so re-entrant
  // teardown still finds and destroys them before `owner_web_contents_` or
  // `opener_rfh_` is gone) or asynchronously via `DeletePendingWidgets()` after
  // their backing RenderProcessHost has terminated.
  std::vector<std::unique_ptr<PersistentWidgetPageHolder>>
      pending_deletion_widgets_;

  // Frame-associated Mojo receivers for the PersistentWidgetManager interface
  // (associated with the embedder frame's navigation channel so attach requests
  // are ordered with PolicyContainerHost updates such as SetReferrerPolicy and
  // AddContentSecurityPolicies), bound to weak RenderFrameHostImpl contexts
  // within this WebContents so that destroying a frame (e.g. during widget
  // teardown or navigation) does not leave dangling pointers for in-flight
  // messages.
  mojo::AssociatedReceiverSet<blink::mojom::PersistentWidgetManager,
                              base::WeakPtr<RenderFrameHostImpl>>
      receivers_;

  base::WeakPtrFactory<PersistentWidgetManager> weak_factory_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace content

#endif  // CONTENT_BROWSER_PERSISTENT_WIDGETS_PERSISTENT_WIDGET_MANAGER_H_
