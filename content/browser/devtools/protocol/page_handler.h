// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DEVTOOLS_PROTOCOL_PAGE_HANDLER_H_
#define CONTENT_BROWSER_DEVTOOLS_PROTOCOL_PAGE_HANDLER_H_

#include <stddef.h>

#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "cc/trees/render_frame_metadata.h"
#include "content/browser/back_forward_cache/back_forward_cache_impl.h"
#include "content/browser/devtools/devtools_video_consumer.h"
#include "content/browser/devtools/protocol/devtools_domain_handler.h"
#include "content/browser/devtools/protocol/devtools_download_manager_delegate.h"
#include "content/browser/devtools/protocol/page.h"
#include "content/browser/preloading/prerender/prerender_final_status.h"
#include "content/browser/renderer_host/render_widget_host_impl.h"
#include "content/public/browser/devtools_manager_delegate.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/javascript_dialog_manager.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_observer.h"
#include "content/public/common/javascript_dialog_type.h"
#include "third_party/blink/public/mojom/manifest/manifest.mojom-forward.h"
#include "ui/shell_dialogs/select_file_dialog.h"
#include "url/gurl.h"
#include "url/origin.h"

class SkBitmap;

namespace base {
class UnguessableToken;
}

namespace gfx {
class Image;
}  // namespace gfx

namespace content {

class BackForwardCacheCanStoreDocumentResult;
class DevToolsAgentHostImpl;
class DevToolsIOContext;
class FrameTreeNode;
class NavigationRequest;
class RenderFrameHostImpl;
class WebContentsImpl;

namespace protocol {

class BrowserHandler;
class EmulationHandler;
class MediaRecorder;
class PendingFileChooser;

class PageHandler : public DevToolsDomainHandler,
                    public Page::Backend,
                    public RenderWidgetHostObserver,
                    public download::DownloadItem::Observer {
 public:
  PageHandler(
      DevToolsIOContext* io_context,
      EmulationHandler* emulation_handler,
      BrowserHandler* browser_handler,
      bool allow_unsafe_operations,
      bool is_trusted,
      std::optional<url::Origin> navigation_initiator_origin,
      bool may_read_local_files,
      base::RepeatingCallback<void(std::string)> prepare_for_reload_callback);

  PageHandler(const PageHandler&) = delete;
  PageHandler& operator=(const PageHandler&) = delete;

  ~PageHandler() override;

  static std::vector<PageHandler*> EnabledForWebContents(
      WebContentsImpl* contents);
  static std::vector<PageHandler*> ForAgentHost(DevToolsAgentHostImpl* host);

  void Wire(UberDispatcher* dispatcher) override;
  void SetRenderer(int process_host_id,
                   RenderFrameHostImpl* frame_host) override;
  // Instrumentation signals.
  void DidAttachInterstitialPage();
  void DidDetachInterstitialPage();
  using JavaScriptDialogCallback =
      content::JavaScriptDialogManager::DialogClosedCallback;
  void DidRunJavaScriptDialog(const GURL& url,
                              const base::UnguessableToken& frame_id,
                              const std::u16string& message,
                              const std::u16string& default_prompt,
                              JavaScriptDialogType dialog_type,
                              bool has_non_devtools_handlers,
                              JavaScriptDialogCallback callback);
  void DidRunBeforeUnloadConfirm(const GURL& url,
                                 const base::UnguessableToken& frame_id,
                                 bool has_non_devtools_handlers,
                                 JavaScriptDialogCallback callback);
  void DidCloseJavaScriptDialog(const base::UnguessableToken& frame_id,
                                bool success,
                                const std::u16string& user_input);
  void CancelPendingDialog();
  void DidStartPrimaryMainFrameNavigation();
  void NavigationReset(NavigationRequest* navigation_request);
  void DownloadWillBegin(FrameTreeNode* ftn, download::DownloadItem* item);
  void DidStartNavigating(FrameTreeNode& ftn,
                          const GURL& url,
                          const base::UnguessableToken& loader_id,
                          const blink::mojom::NavigationType& navigation_type);

  void OnFrameDetached(const base::UnguessableToken& frame_id);
  void DidChangeFrameLoadingState(const FrameTreeNode& ftn);

  bool ShouldBypassCSP();
  void BackForwardCacheNotUsed(
      const NavigationRequest* nav_request,
      const BackForwardCacheCanStoreDocumentResult* result,
      const BackForwardCacheCanStoreTreeResult* tree_result);

  void IsPrerenderingAllowed(bool& is_allowed);
  void ReadyToCommitNavigation(NavigationRequest* navigation_request);

  Response Enable(
      std::optional<bool> enable_file_chooser_opened_event) override;
  Response Disable() override;

  Response Crash() override;
  Response Close() override;
  void Reload(std::optional<bool> bypassCache,
              std::optional<std::string> script_to_evaluate_on_load,
              std::optional<std::string> loader_id,
              std::optional<bool> check_for_repost,
              std::unique_ptr<ReloadCallback> callback) override;
  void Navigate(const std::string& url,
                std::optional<std::string> referrer,
                std::optional<std::string> transition_type,
                std::optional<std::string> frame_id,
                std::optional<std::string> referrer_policy,
                std::unique_ptr<NavigateCallback> callback) override;
  Response StopLoading() override;

  using NavigationEntries = protocol::Array<Page::NavigationEntry>;
  Response GetNavigationHistory(
      int* current_index,
      std::unique_ptr<NavigationEntries>* entries) override;
  Response NavigateToHistoryEntry(int entry_id) override;
  Response ResetNavigationHistory() override;

  void CaptureScreenshot(
      std::optional<std::string> format,
      std::optional<int> quality,
      std::unique_ptr<Page::Viewport> clip,
      std::optional<bool> from_surface,
      std::optional<bool> capture_beyond_viewport,
      std::optional<bool> optimize_for_speed,
      std::unique_ptr<CaptureScreenshotCallback> callback) override;
  void CaptureSnapshot(
      std::optional<std::string> format,
      std::unique_ptr<CaptureSnapshotCallback> callback) override;
  Response StartScreencast(std::optional<std::string> format,
                           std::optional<int> quality,
                           std::optional<int> max_width,
                           std::optional<int> max_height,
                           std::optional<int> every_nth_frame,
                           std::optional<int> max_frames_in_flight,
                           std::optional<bool> send_last_frame) override;
  void StartScreenRecording(
      std::optional<bool> audio,
      std::optional<int> max_width,
      std::optional<int> max_height,
      std::optional<int> frame_rate,
      std::optional<std::string> capture_area,
      std::unique_ptr<StartScreenRecordingCallback> callback) override;
  void StopScreenRecording(
      std::unique_ptr<StopScreenRecordingCallback> callback) override;
  void OnMediaRecorderFlushed();
  Response StopScreencast() override;
  Response ScreencastFrameAck(int session_id) override;

  Response HandleJavaScriptDialog(
      bool accept,
      std::optional<std::string> prompt_text) override;

  Response SetInterceptFileChooserDialog(
      bool enabled,
      std::optional<bool> cancel,
      std::optional<std::string> mode) override;
  Response HandleFileChooser(
      const std::string& request_id,
      const std::string& action,
      std::unique_ptr<protocol::Array<std::string>> paths) override;

  using FileChooserCallback =
      base::OnceCallback<void(std::optional<std::vector<base::FilePath>>)>;
  bool IsInterceptingFileChooserInBrowser() const;
  // Intercepts a file chooser dialog across all `handlers` on a target that
  // have `IsInterceptingFileChooserInBrowser()` enabled. Returns a closure the
  // caller can invoke if the chooser is canceled externally (e.g. on tab close
  // or navigation) before `Page.handleFileChooser` arrives.
  static base::OnceClosure InterceptFileChooser(
      const std::vector<PageHandler*>& handlers,
      RenderFrameHostImpl* render_frame_host,
      ui::SelectFileDialog::Type type,
      FileChooserCallback callback);

  Response BringToFront() override;

  Response SetDownloadBehavior(
      const std::string& behavior,
      std::optional<std::string> download_path) override;

  void GetAppManifest(
      std::optional<std::string> manifest_id,
      std::unique_ptr<GetAppManifestCallback> callback) override;

  Response SetWebLifecycleState(const std::string& state) override;
  void GetInstallabilityErrors(
      std::unique_ptr<GetInstallabilityErrorsCallback> callback) override;

  void GetManifestIcons(
      std::unique_ptr<GetManifestIconsCallback> callback) override;

  void GetAppId(std::unique_ptr<GetAppIdCallback> callback) override;
  void GetSubApps(std::unique_ptr<GetSubAppsCallback> callback) override;
  void GetSiblingSubApps(
      std::unique_ptr<GetSiblingSubAppsCallback> callback) override;

  Response SetBypassCSP(bool enabled) override;
  Response AddCompilationCache(const std::string& url,
                               const Binary& data) override;

  Response SetPrerenderingAllowed(bool is_allowed) override;

  Response AddScriptToEvaluateOnNewDocument(
      const std::string& source,
      std::optional<std::string> world_name,
      std::optional<bool> include_command_line_api,
      std::optional<bool> run_immediately,
      std::string* identifier) override;
  Response RemoveScriptToEvaluateOnNewDocument(
      const std::string& identifier) override;
  Response AddScriptToEvaluateOnLoad(const std::string& source,
                                     std::string* identifier) override;
  Response RemoveScriptToEvaluateOnLoad(const std::string& identifier) override;

  Response AssureTopLevelActiveFrame();

 private:
  // Asks the embedder for the capture device of the browser window that shows
  // the target, and starts `media_recorder_` with it.
  void StartBrowserWindowRecording(
      bool audio,
      int max_width,
      int max_height,
      int frame_rate,
      std::unique_ptr<StartScreenRecordingCallback> callback);
  void OnBrowserWindowCaptureDevice(
      base::WeakPtr<MediaRecorder> recorder,
      bool audio,
      int max_width,
      int max_height,
      int frame_rate,
      std::unique_ptr<StartScreenRecordingCallback> callback,
      base::expected<DevToolsManagerDelegate::BrowserWindowCaptureDevice,
                     std::string> device);
  void OnBrowserWindowRecordingStarted(
      base::WeakPtr<MediaRecorder> recorder,
      std::unique_ptr<StartScreenRecordingCallback> callback,
      Response response);

  struct PendingScreenshotRequest;

  using BitmapEncoder =
      base::RepeatingCallback<std::optional<std::vector<uint8_t>>(
          const SkBitmap& bitmap)>;

  void CaptureFullPageScreenshot(
      std::optional<std::string> format,
      std::optional<int> quality,
      std::optional<bool> optimize_for_speed,
      std::unique_ptr<CaptureScreenshotCallback> callback,
      const gfx::Size& full_page_size);
  void CaptureScreenshotImpl(
      std::optional<std::string> format,
      std::optional<int> quality,
      std::unique_ptr<Page::Viewport> clip,
      std::optional<bool> from_surface,
      std::optional<bool> capture_beyond_viewport,
      std::optional<bool> optimize_for_speed,
      std::unique_ptr<CaptureScreenshotCallback> callback,
      bool is_full_page);
  bool EnoughScreencastFramesInFlight();
  void NotifyScreencastVisibility(bool visible);
  void OnFrameFromVideoConsumer(scoped_refptr<media::VideoFrame> frame);
  void MaybeSendLastScreencastFrame();
  void SendScreencastFrame(
      std::unique_ptr<Page::ScreencastFrameMetadata> metadata,
      const SkBitmap& bitmap);
  void ScreencastFrameEncoded(
      std::unique_ptr<Page::ScreencastFrameMetadata> metadata,
      std::optional<std::vector<uint8_t>> data);

  void ScreenshotCaptured(std::unique_ptr<PendingScreenshotRequest> request,
                          const gfx::Image& image);

  // RenderWidgetHostObserver overrides.
  void RenderWidgetHostVisibilityChanged(RenderWidgetHost* widget_host,
                                         bool became_visible) override;
  void RenderWidgetHostDestroyed(RenderWidgetHost* widget_host) override;

  // DownloadItem::Observer overrides
  void OnDownloadUpdated(download::DownloadItem* item) override;
  void OnDownloadDestroyed(download::DownloadItem* item) override;

  // Returns WebContents only if `host_` is a top level frame. Otherwise, it
  // returns Response with an error.
  using ResponseOrWebContents = std::variant<Response, WebContentsImpl*>;
  ResponseOrWebContents GetWebContentsForTopLevelActiveFrame();

  // Returns an error response if the client's trust level or local file access
  // permission does not allow it to navigate the page to `url`. `host_` must
  // not be null.
  Response CheckNavigationAllowed(const GURL& url);

  // Runs when the form repost check of Reload() is complete. If `proceed` is
  // true, prepares the reload of `outermost_main_frame`. If `proceed` is
  // false, the user cancelled the form repost dialog or the reload was
  // discarded.
  void OnReloadRepostCheckDone(
      base::WeakPtr<RenderFrameHostImpl> outermost_main_frame,
      std::string script_to_evaluate_on_load,
      std::unique_ptr<ReloadCallback> callback,
      bool proceed);

  enum class FileChooserInterceptionMode {
    kDisabled,
    kLegacy,
    kWaitForResponse,
    kCancel,
  };

  const bool allow_unsafe_operations_;
  const bool is_trusted_;
  const std::optional<url::Origin> navigation_initiator_origin_;
  const bool may_read_local_files_;

  bool enabled_;
  bool bypass_csp_ = false;

  BitmapEncoder screencast_encoder_;
  int screencast_max_width_ = -1;
  int screencast_max_height_ = -1;
  int capture_every_nth_frame_ = 1;
  int max_frames_in_flight_ = 1;
  bool send_last_frame_ = false;
  int session_id_ = 0;
  int frame_counter_ = 0;
  int frames_in_flight_ = 0;
  std::unique_ptr<Page::ScreencastFrameMetadata> last_frame_metadata_;
  SkBitmap last_frame_;

  // |video_consumer_| consumes video frames from FrameSinkVideoCapturerImpl,
  // and provides PageHandler with these frames via OnFrameFromVideoConsumer.
  // This is only used if Viz is enabled and if OS is not Android.
  std::unique_ptr<DevToolsVideoConsumer> video_consumer_;
  std::unique_ptr<MediaRecorder> media_recorder_;

  // The last surface size used to determine if frames with new sizes need
  // to be requested. This changes due to window resizing.
  gfx::Size last_surface_size_;

  raw_ptr<DevToolsIOContext> io_context_;
  raw_ptr<RenderFrameHostImpl> host_;
  raw_ptr<EmulationHandler> emulation_handler_;
  raw_ptr<BrowserHandler> browser_handler_;

  std::unique_ptr<Page::Frontend> frontend_;

  base::ScopedObservation<RenderWidgetHost, RenderWidgetHostObserver>
      observation_{this};
  JavaScriptDialogCallback pending_dialog_;
  bool pending_dialog_is_before_unload_ = false;
  bool pending_dialog_has_non_devtools_handler_ = false;
  FileChooserInterceptionMode file_chooser_interception_mode_ =
      FileChooserInterceptionMode::kDisabled;
  scoped_refptr<PendingFileChooser> pending_file_chooser_;
  // Maps DevTools navigation tokens to pending NavigateCallbacks.
  base::flat_map<base::UnguessableToken, std::unique_ptr<NavigateCallback>>
      navigate_callbacks_;
  base::flat_set<raw_ptr<download::DownloadItem>> pending_downloads_;

  bool is_prerendering_allowed_ = true;
  base::RepeatingCallback<void(std::string)> prepare_for_reload_callback_;
  bool have_pending_reload_ = false;
  // True while Reload() calls into the navigation controller.
  bool is_starting_reload_ = false;
  // The callback of a reload that started synchronously in Reload().
  std::unique_ptr<ReloadCallback> reload_success_callback_;
  std::string pending_script_to_evaluate_on_load_;
  url::Origin initiating_origin_;

  Response AddScriptToEvaluateOnNewDocumentInternal(
      const std::string& source,
      std::optional<std::string> world_name,
      std::optional<bool> include_command_line_api,
      std::string* identifier);

  base::WeakPtrFactory<PageHandler> weak_factory_{this};
};

}  // namespace protocol
}  // namespace content

#endif  // CONTENT_BROWSER_DEVTOOLS_PROTOCOL_PAGE_HANDLER_H_
