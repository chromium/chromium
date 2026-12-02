// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef EXTENSIONS_BROWSER_MIME_HANDLER_MIME_HANDLER_STREAM_MANAGER_H_
#define EXTENSIONS_BROWSER_MIME_HANDLER_MIME_HANDLER_STREAM_MANAGER_H_

#include <cstdint>
#include <map>
#include <memory>
#include <optional>

#include "base/containers/flat_map.h"
#include "base/gtest_prod_util.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "extensions/browser/extension_registry_observer.h"
#include "extensions/browser/mime_handler/stream_info.h"
#include "extensions/common/extension_id.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/system/data_pipe.h"
#include "services/network/public/mojom/url_response_head.mojom-forward.h"
#include "url/gurl.h"

namespace url {
class Origin;
}  // namespace url

namespace content {
struct GlobalRenderFrameHostId;
class NavigationHandle;
class RenderFrameHost;
class SiteInstance;
class WebContents;
}  // namespace content

namespace extensions {

namespace mime_handler {
class BeforeUnloadControl;
}
class MimeHandlerStreamDelegate;
class StreamContainer;

namespace mime_handler {

// `MimeHandlerStreamManager` is used for MIME handler navigation. It tracks all
// MIME handler navigation events in a `content::WebContents`. It handles
// multiple MIME handler instances in a single `content::WebContents`. It is
// responsible for:
// 1. Storing the `StreamContainer` stream data.
// 2. Observing for the MIME handler frames either navigating or closing
//    (including by crashing). This is necessary to ensure that streams that
//    aren't claimed are not leaked, by deleting the stream if any of those
//    events occur.
// 3. Observing for the RFH created by the embedder to load the MIME handler
//    extension URL.
// 4. Observing for content navigations and dispatching the content-frame
//    handling to the stream delegate.
// 5. Observing extension unload, so that streams never outlive their handler
//    extension, and so that the embedder frame of every stream of the handler
//    reloads its document for the next handler of the MIME type: the one a
//    new load of the document would pick, such as another handler extension
//    or the native handler. The embedder frame shows the document in a whole
//    tab, such as `http://site.test/file.pdf`, or in a frame of another page.
// `MimeHandlerStreamManager` is scoped to the `content::WebContents` it tracks,
// but it may also delete itself if all streams are no longer used.
// `StreamContainer` objects are stored from
// `PluginResponseInterceptorURLLoaderThrottle::WillProcessResponse()` until the
// MIME handler is no longer in use.
//
// Use `MimeHandlerStreamManager::Create()` to create an instance.
// Use `MimeHandlerStreamManager::FromWebContents()` to get an instance.
class MimeHandlerStreamManager
    : public content::WebContentsObserver,
      public content::WebContentsUserData<MimeHandlerStreamManager>,
      public ExtensionRegistryObserver {
 public:
  // A factory interface used to generate test stream managers.
  class Factory {
   public:
    // If MimeHandlerStreamManager has a factory set, then
    // `MimeHandlerStreamManager::Create()` will automatically use
    // `CreateMimeHandlerStreamManager()` to create the stream manager if
    // necessary for MIME handler navigations.
    virtual void CreateMimeHandlerStreamManager(
        content::WebContents* contents) = 0;

   protected:
    virtual ~Factory() = default;
  };

  // Information about the embedder RFH needed to store and retrieve stream
  // containers.
  struct EmbedderHostInfo {
    // Need this comparator since this struct is used as a key in the
    // `stream_infos_` map.
    bool operator<(const EmbedderHostInfo& other) const;

    // Using the frame tree node ID to identify the embedder RFH is necessary
    // because entries are added during
    // `PluginResponseInterceptorURLLoaderThrottle::WillProcessResponse()`,
    // before the embedder's frame tree node has swapped from its previous RFH
    // to the embedder RFH that will host the MIME handler.
    content::FrameTreeNodeId frame_tree_node_id;
    content::GlobalRenderFrameHostId global_id;
  };

  // Creates a `MimeHandlerStreamManager` for `contents`, if one doesn't already
  // exist.
  static void Create(content::WebContents* contents);

  // Use `Create()` to create an instance instead.
  static void CreateForWebContents(content::WebContents*) = delete;

  MimeHandlerStreamManager(const MimeHandlerStreamManager&) = delete;
  MimeHandlerStreamManager& operator=(const MimeHandlerStreamManager&) = delete;
  ~MimeHandlerStreamManager() override;

  // Returns a pointer to the `MimeHandlerStreamManager` instance associated
  // with the `content::WebContents` of `render_frame_host`.
  static MimeHandlerStreamManager* FromRenderFrameHost(
      content::RenderFrameHost* render_frame_host);

  // Overrides factory for testing. Default (nullptr) value indicates regular
  // (non-test) environment.
  static void SetFactoryForTesting(Factory* factory);

  // Starts tracking a `StreamContainer` in an embedder FrameTreeNode, before
  // the embedder host commits. The `StreamContainer` is considered unclaimed
  // until the embedder host commits, at which point the `StreamContainer` is
  // tracked by both the frame tree node ID and the render frame host ID.
  // Replaces existing unclaimed entries with the same `frame_tree_node_id`.
  // This can occur if an embedder frame navigating to a handled URL starts
  // navigating to another handled URL before the original `StreamContainer` is
  // claimed.
  // `delegate` must not be null.
  // `navigation_id` must identify the navigation whose intercepted response
  // created the stream.
  void AddStreamContainer(content::FrameTreeNodeId frame_tree_node_id,
                          const std::string& internal_id,
                          std::unique_ptr<StreamContainer> stream_container,
                          std::unique_ptr<MimeHandlerStreamDelegate> delegate,
                          int64_t navigation_id);

  // Returns a pointer to a stream container that `embedder_host` has claimed or
  // nullptr if `embedder_host` hasn't claimed any stream containers.
  base::WeakPtr<StreamContainer> GetStreamContainer(
      content::RenderFrameHost* embedder_host);

  // Returns the origin of the handler extension for the page that navigation
  // `navigation_id` in `frame_tree_node_id` generated, before that page
  // commits. Returns nullopt if the navigation's response was not intercepted,
  // the handler's delegate does not report an owner, or
  // kRestrictScriptInjectionInMimeHandlerHostDocument is off.
  std::optional<url::Origin> GetHandlerOriginForPendingCommit(
      content::FrameTreeNodeId frame_tree_node_id,
      int64_t navigation_id) const;

  // Returns true if `render_frame_host` is an extension host for a MIME
  // handler. During a load, the initial RFH for the extension frame commits to
  // the about:blank URL. Another RFH will then be chosen to host the extension.
  // This returns true for both hosts. Depending on what navigation step the
  // frame is on, callers can also check the last committed origin to
  // differentiate between the hosts.
  bool IsExtensionHost(const content::RenderFrameHost* render_frame_host) const;

  // Returns true if `render_frame_host` is an extension host (see
  // `IsExtensionHost()`) whose registered handler extension owns `url`.
  bool IsExtensionHostForUrl(const content::RenderFrameHost* render_frame_host,
                             const GURL& url) const;

  // Returns true if `frame_tree_node_id` is the frame tree node ID for the
  // extension frame under `embedder_host` and the `embedder_host`'s last
  // committed URL matches the stream's original URL, false otherwise.
  bool IsExtensionFrameTreeNodeId(
      const content::RenderFrameHost* embedder_host,
      content::FrameTreeNodeId frame_tree_node_id) const;

  // Returns true if `frame_tree_node_id` is the extension frame under
  // `embedder_host` (see `IsExtensionFrameTreeNodeId()`) whose registered
  // handler extension owns `url`.
  bool IsExtensionFrameTreeNodeIdForUrl(
      const content::RenderFrameHost* embedder_host,
      content::FrameTreeNodeId frame_tree_node_id,
      const GURL& url) const;

  // Returns true if `embedder_host` has an extension frame and it has already
  // finished its navigation, false otherwise.
  bool DidExtensionFrameFinishNavigation(
      const content::RenderFrameHost* embedder_host) const;

  // Returns true if `render_frame_host` is a content host for a MIME handler.
  // During a load, the initial RFH for the content frame attempts to navigate
  // to the stream URL. Another RFH will then be chosen to host the content
  // frame. This returns true for both hosts. Depending on what navigation step
  // the frame is on, callers can also check the last committed URL to
  // differentiate between the hosts.
  bool IsContentHost(const content::RenderFrameHost* render_frame_host) const;

  // Returns true if `frame_tree_node_id` is the frame tree node ID for the
  // content frame under `embedder_host` and the `embedder_host`'s last
  // committed URL matches the stream's original URL, false otherwise.
  bool IsContentFrameTreeNodeId(
      const content::RenderFrameHost* embedder_host,
      content::FrameTreeNodeId frame_tree_node_id) const;

  // Returns true if `embedder_host` has a content frame and it has already
  // finished its navigation, false otherwise.
  bool DidContentFrameFinishNavigation(
      const content::RenderFrameHost* embedder_host) const;

  // Aborts the stream claimed by `embedder_host` and triggers a
  // frame-scoped re-navigation of `embedder_host` to its original URL so
  // the response can be handed to a native handler. Only valid when
  // `embedder_host` has an active extension frame and no content frame.
  // Works for both primary-main-frame and iframe embedders -- the
  // navigation is scoped to `embedder_host`'s `FrameTreeNode`, so sibling
  // frames and the main frame (in the iframe case) are not disturbed.
  // The stream's buffered response body (if any) is captured against the
  // embedder's `FrameTreeNodeId` so the throttle can replay it on the
  // reload instead of refetching from the network. Capturing the body may
  // outlast this call, and a repeat call is ignored until the re-navigation
  // settles.
  void AbortAndFallbackToNativeHandler(content::RenderFrameHost* embedder_host);

  // Returns true iff `frame_tree_node_id` was previously marked for
  // native-handler fallback by `AbortAndFallbackToNativeHandler()` and
  // `response_url` matches (ignoring ref) the URL the fallback was registered
  // for. The fallback re-navigation may be redirected, so the registration only
  // applies when the final response is for the same resource the cached body
  // was buffered from. The registration means the handler gave the document up,
  // so it is made from the abort itself and can be true before any body is
  // available to replay.
  // If the handler unloads before the fallback navigation starts, the reload
  // for the next handler replaces the abort's registration, and then this
  // returns false.
  // Cleared in `DidFinishNavigation()` / `FrameDeleted()`.
  bool IsPendingNativeFallback(content::FrameTreeNodeId frame_tree_node_id,
                               const GURL& response_url) const;

  // Cached fallback body returned from `TakeCachedFallbackBody`.
  // `decoded_body_size` is the post-content-decoding byte count of the
  // bytes flowing through `pipe` - the value to report as
  // `URLLoaderCompletionStatus::decoded_body_length` when replaying.
  struct CachedFallbackBody {
    network::mojom::URLResponseHeadPtr head;
    mojo::ScopedDataPipeConsumerHandle pipe;
    size_t decoded_body_size = 0;
  };

  // Moves out the cached response body associated with the native-fallback
  // registration for `frame_tree_node_id`, if any. Returns `std::nullopt` when
  // the registration is absent, `response_url` does not match (ignoring ref)
  // the URL the body was buffered for, no body was buffered, or the body has
  // already been taken by a previous call. Single-use: the underlying mojo data
  // pipe consumer handle can only be drained once, so callers must invoke this
  // only after committing to splicing the body. The registration itself is left
  // in place; clearing happens in `DidFinishNavigation()` / `FrameDeleted()`.
  // Also returns `std::nullopt` if `navigation_id` is not the fallback
  // navigation's.
  std::optional<CachedFallbackBody> TakeCachedFallbackBody(
      content::FrameTreeNodeId frame_tree_node_id,
      int64_t navigation_id,
      const GURL& response_url);

  // Returns true if the handler that claimed `embedder_host`'s stream may
  // only see the CORS-safelisted response header names. Returns false when
  // there is no claimed stream.
  bool ShouldFilterResponseHeadersForHandler(
      const content::RenderFrameHost* embedder_host) const;

  // Returns whether the handler plugin should handle save events.
  bool PluginCanSave(const content::RenderFrameHost* embedder_host) const;

  // Set whether the handler plugin should handle save events.
  void SetPluginCanSave(content::RenderFrameHost* embedder_host,
                        bool plugin_can_save);

  // If the WebContents this manager is attached to is currently rendering a
  // top-level MIME-handled resource via a registered extension, returns that
  // extension's id. Returns nullopt otherwise.
  //
  // "Top-level" means the embedder for the claimed stream is the primary
  // main frame of the WebContents AND `StreamContainer::embedded() == false`.
  // Embedded `<embed>` / `<iframe>` MIME handlers do not satisfy this
  // predicate.
  std::optional<ExtensionId> GetTopLevelHandlerExtensionId() const;

  // Returns whether there's an unclaimed stream info with the default embedder
  // host info.
  bool ContainsUnclaimedStreamInfo(
      content::FrameTreeNodeId frame_tree_node_id) const;

  // Deletes the unclaimed stream info associated with `frame_tree_node_id`, and
  // deletes `this` if there are no remaining stream infos. Callers must ensure
  // such a stream info exists before calling this, otherwise crashes.
  void DeleteUnclaimedStreamInfo(content::FrameTreeNodeId frame_tree_node_id);

  // WebContentsObserver overrides.
  void RenderFrameDeleted(content::RenderFrameHost* render_frame_host) override;
  void RenderFrameHostChanged(content::RenderFrameHost* old_host,
                              content::RenderFrameHost* new_host) override;
  void FrameDeleted(content::FrameTreeNodeId frame_tree_node_id) override;
  void DidStartNavigation(
      content::NavigationHandle* navigation_handle) override;
  void ReadyToCommitNavigation(
      content::NavigationHandle* navigation_handle) override;
  void DidFinishNavigation(
      content::NavigationHandle* navigation_handle) override;

  // ExtensionRegistryObserver:
  void OnExtensionUnloaded(content::BrowserContext* browser_context,
                           const Extension* extension,
                           UnloadedExtensionReason reason) override;

  // For testing only. Mark an unclaimed stream info with the same frame tree
  // node ID as `embedder_host` as claimed by `embedder_host`. Callers must
  // ensure such a stream info exists before calling this.
  void ClaimStreamInfoForTesting(content::RenderFrameHost* embedder_host);

  // For testing only. Returns a pointer to the StreamInfo claimed by
  // `embedder_host`, or nullptr if there is no claimed stream.
  extensions::StreamInfo* GetClaimedStreamInfoForTesting(
      content::RenderFrameHost* embedder_host);

  // For testing only. Set `embedder_host`'s extension frame tree node ID as
  // `frame_tree_node_id`. This is needed to listen for extension host deletion.
  // Callers must ensure that `embedder_host` has a claimed stream info.
  void SetExtensionFrameTreeNodeIdForTesting(
      content::RenderFrameHost* embedder_host,
      content::FrameTreeNodeId frame_tree_node_id);

  // For testing only. Set `embedder_host`'s content frame tree node ID as
  // `frame_tree_node_id`. This is needed to listen for content host deletion.
  // Callers must ensure that `embedder_host` has a claimed stream info.
  void SetContentFrameTreeNodeIdForTesting(
      content::RenderFrameHost* embedder_host,
      content::FrameTreeNodeId frame_tree_node_id);

  // For testing only. Runs `callback` once the body of the next native
  // fallback is ready, after the manager has handled it, even if the stream
  // is gone by then.
  void SetOnFallbackDataPipeForTesting(base::OnceClosure callback);

 protected:
  // Use `Create()` to create an instance instead.
  explicit MimeHandlerStreamManager(content::WebContents* contents);

  // Returns the stream info claimed by `embedder_host`, or nullptr if there's
  // no existing stream.
  extensions::StreamInfo* GetClaimedStreamInfo(
      const content::RenderFrameHost* embedder_host);
  const extensions::StreamInfo* GetClaimedStreamInfo(
      const content::RenderFrameHost* embedder_host) const;

  // Returns the claimed StreamInfo whose delegate owns this navigation as its
  // content-frame navigation, or nullptr if no claimed stream owns it.
  extensions::StreamInfo* GetClaimedStreamInfoFromContentNavigation(
      content::NavigationHandle* navigation_handle);

  // Navigates the FrameTreeNode with ID `extension_host_frame_tree_node_id` to
  // the extension URL. Marks the extension as navigated in `stream_info`, which
  // must be non-null. `source_site_instance` should be the
  // `content::SiteInstance` of the embedder frame that will be initiating the
  // navigation.
  //
  // Subclasses may override this for use in callbacks. If so, `global_id`,
  // which is the ID for the intermediate about:blank host for the extension
  // frame, can be used to get the other parameters safely.
  virtual void NavigateToExtensionUrl(
      content::FrameTreeNodeId extension_host_frame_tree_node_id,
      extensions::StreamInfo* stream_info,
      content::SiteInstance* source_site_instance,
      content::GlobalRenderFrameHostId global_id);

 private:
  friend class content::WebContentsUserData<MimeHandlerStreamManager>;
  FRIEND_TEST_ALL_PREFIXES(
      MimeHandlerStreamManagerTest,
      UncommittedNavigationErasesOnlyItsOwnUnclaimedStream);
  FRIEND_TEST_ALL_PREFIXES(
      MimeHandlerStreamManagerTest,
      ReadyToCommitNavigationDoesNotClaimDifferentNavigationsStream);
  WEB_CONTENTS_USER_DATA_KEY_DECL();

  using StreamInfoMap =
      std::map<EmbedderHostInfo, std::unique_ptr<extensions::StreamInfo>>;

  // The handlers that may take the document of a fallback navigation.
  enum class AllowedHandlers {
    // Only the native handler, because the handler extension gave the
    // document up.
    kNativeOnly,
    // Any handler, picked as for a new navigation, because the handler
    // extension unloaded.
    kAny,
  };

  // `original_url` is the URL the cached body was buffered for; lookups must
  // match it so a redirected re-navigation does not replay the body under a
  // different committed URL.
  struct PendingNativeFallback {
    GURL original_url;
    std::optional<CachedFallbackBody> response;
    // The only navigation allowed to take `response` and clear the
    // registration. Unset until the fallback navigation is started.
    std::optional<int64_t> navigation_id;
    AllowedHandlers allowed_handlers = AllowedHandlers::kNativeOnly;
  };

  // While a `ScopedDeferSelfDelete` is alive, `DeleteSelfIfNoStreams()` does
  // not delete the manager; the last `ScopedDeferSelfDelete` to be destroyed
  // runs it. A navigation started inside `LoadURLWithParams()` can finish
  // before the call returns and leave nothing to track, but the manager must
  // outlive the call.
  class ScopedDeferSelfDelete {
   public:
    explicit ScopedDeferSelfDelete(MimeHandlerStreamManager& manager);
    ScopedDeferSelfDelete(const ScopedDeferSelfDelete&) = delete;
    ScopedDeferSelfDelete& operator=(const ScopedDeferSelfDelete&) = delete;
    ~ScopedDeferSelfDelete();

   private:
    const base::WeakPtr<MimeHandlerStreamManager> manager_;
  };

  // Mark an unclaimed stream info with the same frame tree node ID as
  // `embedder_host` as claimed by `embedder_host`. Returns a pointer to the
  // claimed stream info. Callers must ensure such a stream info exists with
  // `ContainsUnclaimedStreamInfo()` before calling this.
  extensions::StreamInfo* ClaimStreamInfo(
      content::RenderFrameHost* embedder_host);

  // Deletes the claimed stream info associated with `embedder_host`, and
  // deletes `this` if there are no remaining stream infos.
  void DeleteClaimedStreamInfo(content::RenderFrameHost* embedder_host);

  // Destroys `iter`'s frame container (if any) and erases the entry, with the
  // frame's native fallback if that still waits for the stream's body.
  // Returns the iterator to the next entry. Never deletes `this`; callers
  // that may empty the map must follow up with `DeleteSelfIfNoStreams()`.
  StreamInfoMap::iterator EraseStreamInfo(StreamInfoMap::iterator iter);

  // Deletes `this` if there are no remaining stream infos or pending
  // native-fallback registrations. Callers must not touch `this` afterwards.
  // Does nothing while a `ScopedDeferSelfDelete` is alive.
  void DeleteSelfIfNoStreams();

  // Continues `AbortAndFallbackToNativeHandler()` once the body cache is
  // ready. Does nothing if the stream was deleted while waiting, because
  // `EraseStreamInfo()` dropped the fallback with it.
  void OnGotFallbackDataPipe(EmbedderHostInfo embedder_info,
                             base::WeakPtr<StreamContainer> stream,
                             mojo::ScopedDataPipeConsumerHandle body);

  // Re-navigates the embedder frame to its current URL, `original_url` up to
  // the fragment, and registers the navigation as the frame's fallback.
  // `response` is the kept body the navigation replays; without one the
  // navigation loads from the network. Drops the frame's registration instead
  // if the frame left `original_url`, is no longer active, or the navigation
  // does not start. `allowed_handlers` says which handlers may take the
  // document. Callers must hold a `ScopedDeferSelfDelete`.
  void StartFallbackNavigation(EmbedderHostInfo embedder_info,
                               const GURL& original_url,
                               std::optional<CachedFallbackBody> response,
                               AllowedHandlers allowed_handlers);

  // Returns whether the embedder frame `embedder_host` should reload when the
  // handler extension `extension_id` of its stream unloads. The frame must
  // still show `original_url`.
  // `embedder_host` is null while no frame has claimed the stream.
  bool ShouldReloadEmbedderOnUnload(content::RenderFrameHost* embedder_host,
                                    const ExtensionId& extension_id,
                                    const GURL& original_url) const;

  // Called when a RenderFrameHost in the observed WebContents is replaced or
  // deleted. If `old_host` is an extension host, deletes the associated stream.
  // The extension host is a generic concept — all MIME handlers have one.
  // Deletes `this` if there are no remaining streams. Returns true if the
  // stream was deleted, false otherwise.
  [[nodiscard]] bool MaybeDeleteStreamOnExtensionHostChanged(
      content::RenderFrameHost* old_host);

  // Same as above, but for the content host. The content host is optional —
  // only some MIME handler types (e.g. OOPIF PDF) use a content frame.
  [[nodiscard]] bool MaybeDeleteStreamOnContentHostChanged(
      content::RenderFrameHost* old_host);

  // Intended to be called during the PDF content frame's
  // `ReadyToCommitNavigation()` event. Registers navigations occurring in a PDF
  // content frame as a subresource.
  bool MaybeRegisterPdfSubresourceOverride(
      content::NavigationHandle* navigation_handle);

  // Intended to be called during the PDF content frame's 'DidFinishNavigation'.
  // Sets up postMessage communication between the embedder frame and the PDF
  // extension frame after the PDF has finished loading.
  bool MaybeSetUpPostMessage(content::NavigationHandle* navigation_handle);

  // During the PDF content frame navigation, set the related PDF stream's
  // content host frame tree node ID.
  void SetStreamContentHostFrameTreeNodeId(
      content::NavigationHandle* navigation_handle);

  // Sets up beforeunload API support for full-page PDF viewers.
  // TODO(crbug.com/40268279): Currently a no-op. Support the beforeunload API.
  void SetUpBeforeUnloadControl(
      mojo::PendingRemote<BeforeUnloadControl> before_unload_control_remote);

  // Stores stream info by embedder host info.
  StreamInfoMap stream_infos_;

  // Embedder frames marked for native-handler fallback whose pending
  // re-navigation has not yet completed, mapped to the stream's cached response
  // body (empty when no body was buffered or the body has already been
  // taken). Keyed by `FrameTreeNodeId` so two concurrent iframes handling the
  // same URL are distinguished, and so the registration survives cross-process
  // RFH swaps during the scoped re-navigation (the FTN persists across
  // same-frame navigation; only RFHs within it are replaced). The reload of
  // the embedder frame of a stream whose handler unloaded is registered here
  // too, with `AllowedHandlers::kAny`, so that the manager stays until the
  // reload ends.
  base::flat_map<content::FrameTreeNodeId, PendingNativeFallback>
      pending_native_fallback_frames_;

  // Observes extension unload so that streams never outlive their handler
  // extension, and so that the embedder frames of the handler's streams reload
  // their documents for the next handler.
  base::ScopedObservation<ExtensionRegistry, ExtensionRegistryObserver>
      registry_observation_{this};

  base::OnceClosure on_fallback_data_pipe_for_testing_;

  // Number of `ScopedDeferSelfDelete` objects alive.
  size_t self_delete_deferrals_ = 0;

  // Needed to avoid use-after-free when setting up beforeunload API support.
  base::WeakPtrFactory<MimeHandlerStreamManager> weak_factory_{this};
};

}  // namespace mime_handler
}  // namespace extensions

#endif  // EXTENSIONS_BROWSER_MIME_HANDLER_MIME_HANDLER_STREAM_MANAGER_H_
