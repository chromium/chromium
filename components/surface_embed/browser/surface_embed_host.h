// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SURFACE_EMBED_BROWSER_SURFACE_EMBED_HOST_H_
#define COMPONENTS_SURFACE_EMBED_BROWSER_SURFACE_EMBED_HOST_H_

#include <string_view>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/unguessable_token.h"
#include "components/surface_embed/common/surface_embed.mojom.h"
#include "components/viz/common/surfaces/local_surface_id.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/surface_embed_connector.h"
#include "mojo/public/cpp/bindings/associated_receiver.h"
#include "mojo/public/cpp/bindings/associated_remote.h"
#include "mojo/public/cpp/bindings/pending_associated_receiver.h"

namespace content {
class RenderFrameHost;
class WebContents;
}

namespace surface_embed {

class SurfaceEmbedHostCollection;

// The browser process counterpart to the SurfaceEmbedWebPlugin. This class
// bridges the plugin in the parent document and the SurfaceEmbedConnector owned
// by the child WebContents. It provides the plugin with the surface of the
// child WebContents and synchronizes visual properties with the connector.
// SurfaceEmbedHost is owned by the parent RenderFrameHost, but will also go
// away if the embedded WebContents is destroyed. It is available on
// the RenderFrameHost that hosts certain WebUI (currently, only
// WebUIBrowserUI). A RenderFrameHost can have multiple SurfaceEmbedHost, each
// of which corresponds to an
// <embed type="application/x-chromium-surface-embed"> element.
class SurfaceEmbedHost : public mojom::SurfaceEmbedHost,
                         public content::SurfaceEmbedConnector::Delegate {
 public:
  ~SurfaceEmbedHost() override;

  SurfaceEmbedHost(const SurfaceEmbedHost&) = delete;
  SurfaceEmbedHost& operator=(const SurfaceEmbedHost&) = delete;

  // Optional predicate restricting which SurfaceEmbedHandle tokens this host
  // is allowed to attach. When null, any valid token may be attached.
  using ContentIdFilter =
      base::RepeatingCallback<bool(const base::UnguessableToken&)>;

  // Creates a new SurfaceEmbedHost. The host's lifetime is tied to the
  // RenderFrameHost and the mojo pipe, whichever is destroyed first. When
  // `validate_renderer_messages` is true, invalid renderer IPCs are rejected
  // via ReportBadMessage() instead of CHECK() and AttachConnector() requires
  // an active RenderFrameHost.
  static SurfaceEmbedHost* Create(
      content::RenderFrameHost* rfh,
      mojo::PendingAssociatedReceiver<mojom::SurfaceEmbedHost> receiver,
      ContentIdFilter content_id_filter = {},
      bool validate_renderer_messages = false);

  // mojom::SurfaceEmbedHost implementation:
  void SetSurfaceEmbed(mojo::PendingAssociatedRemote<mojom::SurfaceEmbed>
                           surface_embed) override;
  void AttachConnector(const base::UnguessableToken& content_id,
                       bool is_embed_element_focused,
                       bool allow_pinch_zoom) override;
  void SetAllowPinchZoom(bool allow_pinch_zoom) override;
  void DetachConnector() override;
  void SynchronizeVisualProperties(
      const blink::FrameVisualProperties& visual_properties,
      bool is_visible) override;
  void OnEmbedElementFocused(bool focused,
                             blink::mojom::FocusType focus_type) override;
  void OnEmbedElementThrottlingStatusChanged(
      mojom::RenderThrottlingStatusPtr status) override;
  void SetParentAccessibilityInfo(ui::AXNodeID ax_node_id) override;

  // content::SurfaceEmbedConnector::Delegate implementation:
  void SetFrameSinkId(const viz::FrameSinkId& frame_sink_id,
                      bool allow_paint_holding) override;
  void UpdateLocalSurfaceIdFromChild(
      const viz::LocalSurfaceId& local_surface_id) override;
  void ChildProcessGone() override;
  void DetachedByHost() override;
  void RequestFocusOnEmbedElement() override;
  void AdvanceFocusFromEmbedElement(bool reverse) override;
  bool IsAttachedForTesting() const override;

  void SetDestructionCallbackForTesting(base::OnceClosure callback);

  bool HasReceivedParentAccessibilityInfoForTesting() const {
    return container_accessibility_node_id_ != ui::kInvalidAXNodeID;
  }
  bool HasReceivedAttachConnectorForTesting() const {
    return has_received_attach_connector_for_testing_;
  }
  const viz::LocalSurfaceId& GetLastSynchronizedLocalSurfaceIdForTesting()
      const {
    return last_synchronized_local_surface_id_for_testing_;
  }

 private:
  friend class SurfaceEmbedHostCollection;

  SurfaceEmbedHost(SurfaceEmbedHostCollection* collection,
                   ContentIdFilter content_id_filter,
                   bool validate_renderer_messages);

  void Bind(mojo::PendingAssociatedReceiver<mojom::SurfaceEmbedHost> receiver);

  // Validates `condition` for incoming renderer IPCs. When
  // `validate_renderer_messages_` is true, reports `error_message` as a bad
  // message, disconnects, and returns false if `condition` is false. Otherwise,
  // CHECKs `condition`.
  bool Validate(bool condition, std::string_view error_message);

  void OnMojoDisconnect();
  void OnRequestFocusOnEmbedElementCompleted();
  void FocusChildWebContents();

  // May return null.
  content::SurfaceEmbedConnector* GetConnector() const;

  // Derives the parent AX tree token from the embedder RenderFrameHost and
  // forwards it, with the stored node id, to the connector.
  void ForwardParentAccessibilityInfo();

  raw_ref<SurfaceEmbedHostCollection> collection_;
  ContentIdFilter content_id_filter_;
  const bool validate_renderer_messages_ = false;
  base::OnceClosure destruction_callback_for_testing_;

  // The WebContents of the child document.
  base::WeakPtr<content::WebContents> child_contents_ = nullptr;

  bool pending_request_focus_on_embed_element_ = false;
  bool has_received_attach_connector_for_testing_ = false;
  viz::LocalSurfaceId last_synchronized_local_surface_id_for_testing_;

  ui::AXNodeID container_accessibility_node_id_ = ui::kInvalidAXNodeID;

  mojo::AssociatedRemote<mojom::SurfaceEmbed> surface_embed_;
  mojo::AssociatedReceiver<mojom::SurfaceEmbedHost> receiver_{this};
  base::WeakPtrFactory<SurfaceEmbedHost> weak_ptr_factory_{this};
};

}  // namespace surface_embed

#endif  // COMPONENTS_SURFACE_EMBED_BROWSER_SURFACE_EMBED_HOST_H_
