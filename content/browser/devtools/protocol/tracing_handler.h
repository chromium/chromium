// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CONTENT_BROWSER_DEVTOOLS_PROTOCOL_TRACING_HANDLER_H_
#define CONTENT_BROWSER_DEVTOOLS_PROTOCOL_TRACING_HANDLER_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <unordered_set>
#include <vector>

#include "base/containers/circular_deque.h"
#include "base/gtest_prod_util.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/timer/timer.h"
#include "content/browser/devtools/protocol/devtools_domain_handler.h"
#include "content/browser/devtools/protocol/tracing.h"
#include "content/common/content_export.h"
#include "content/public/browser/frame_tree_node_id.h"
#include "content/public/browser/tracing_controller.h"
#include "content/services/devtools_media_encoding_service/public/mojom/devtools_media_encoding_service.mojom.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/resource_coordinator/public/mojom/memory_instrumentation/memory_instrumentation.mojom-forward.h"
#include "services/tracing/public/cpp/perfetto/perfetto_config.h"
#include "third_party/perfetto/include/perfetto/tracing/tracing.h"
#include "ui/gfx/geometry/size.h"

namespace base {

namespace trace_event {
class TraceConfig;
}
class RepeatingTimer;
}  // namespace base

namespace media {
class VideoFrame;
}

namespace content {

class FrameTreeNode;
class DevToolsAgentHostImpl;
class DevToolsVideoConsumer;
class DevToolsIOContext;
class DevToolsStreamFile;
class DevToolsSession;
class NavigationRequest;
class TracingProcessSetMonitor;

namespace protocol {

class TracingHandler : public DevToolsDomainHandler,
                       public Tracing::Backend,
                       public devtools_media_encoding_service::mojom::
                           DevToolsMediaEncodingServiceClient {
 public:
  CONTENT_EXPORT TracingHandler(DevToolsAgentHostImpl* host,
                                DevToolsIOContext* io_context,
                                DevToolsSession* root_session,
                                bool is_trusted);

  TracingHandler(const TracingHandler&) = delete;
  TracingHandler& operator=(const TracingHandler&) = delete;

  CONTENT_EXPORT ~TracingHandler() override;

  CONTENT_EXPORT static std::vector<TracingHandler*> ForAgentHost(
      DevToolsAgentHostImpl* host);

  gfx::Size last_video_frame_size_for_testing() const {
    return last_video_frame_size_for_testing_;
  }
  bool is_video_encoding_active_for_testing() const {
    return video_encoding_service_.is_bound();
  }

  // DevToolsDomainHandler implementation.
  void WillInitiatePrerender(FrameTreeNode* ftn);

  void Wire(UberDispatcher* dispatcher) override;
  Response Disable() override;

  void OnTraceDataCollected(std::unique_ptr<std::string> trace_fragment);
  void OnTraceComplete();
  CONTENT_EXPORT void OnTraceToStreamComplete(std::string stream_handle);

  // Protocol methods.
  void Start(std::optional<std::string> categories,
             std::optional<std::string> options,
             std::optional<double> buffer_usage_reporting_interval,
             std::optional<std::string> transfer_mode,
             std::optional<std::string> transfer_format,
             std::optional<std::string> transfer_compression,
             std::unique_ptr<Tracing::TraceConfig> config,
             std::optional<Binary> perfetto_config,
             std::optional<std::string> tracing_backend,
             std::optional<int> screenshot_max_size,
             std::optional<int> screenshot_max_count,
             std::unique_ptr<StartCallback> callback) override;
  Response End() override;
  void Clone(std::unique_ptr<CloneCallback> callback) override;
  void Flush(std::unique_ptr<FlushCallback> callback) override;
  void GetCategories(std::unique_ptr<GetCategoriesCallback> callback) override;
  void GetTrackEventDescriptor(
      std::unique_ptr<GetTrackEventDescriptorCallback> callback) override;
  void RequestMemoryDump(
      std::optional<bool> deterministic,
      std::optional<std::string> level_of_detail,
      std::unique_ptr<RequestMemoryDumpCallback> callback) override;
  Response RecordClockSyncMarker(const std::string& sync_id) override;

  bool did_initiate_recording() { return did_initiate_recording_; }
  void ReadyToCommitNavigation(NavigationRequest* navigation_request);
  void FrameDeleted(FrameTreeNodeId frame_tree_node_id);

 private:
  friend class TracingHandlerTest;

  class PerfettoTracingSession;

  struct TraceDataBufferState {
   public:
    std::string data;
    size_t pos = 0;
    int open_braces = 0;
    bool in_string = false;
    bool slashed = false;
    size_t offset = 0;
  };

  void OnRecordingEnabled(std::unique_ptr<StartCallback> callback,
                          const std::string& error_msg);
  void OnBufferUsage(bool success,
                     float percent_full,
                     size_t approximate_event_count);
  void OnCategoriesReceived(std::unique_ptr<GetCategoriesCallback> callback,
                            const std::set<std::string>& category_set);
  void OnMemoryDumpFinished(
      std::unique_ptr<RequestMemoryDumpCallback> callback,
      memory_instrumentation::mojom::RequestOutcome outcome,
      uint64_t dump_id);
  // Returns an error unless a tracing session is recording.
  Response CheckIsRecording() const;
  void OnTraceCloned(std::unique_ptr<CloneCallback> callback,
                     scoped_refptr<DevToolsStreamFile> stream,
                     std::optional<std::string> error);
  void OnFrameFromVideoConsumer(scoped_refptr<media::VideoFrame> frame);
  struct PendingFrameMetadata {
    base::TimeDelta timestamp;
    base::TimeTicks capture_time;
    base::TimeTicks expected_display_time;
    uint64_t frame_sequence = 0;
    uint64_t source_id = 0;
    scoped_refptr<media::VideoFrame> frame;
  };

  // devtools_media_encoding_service::mojom::DevToolsMediaEncodingServiceClient:
  void OnData(const std::vector<uint8_t>& data) override {}
  void OnEncodedVideoFrame(const std::vector<uint8_t>& data,
                           bool key_frame,
                           base::TimeDelta timestamp) override;
  void OnClosed() override;

  bool EncodeVideoScreenshot(scoped_refptr<media::VideoFrame> frame);
  void ResetVideoEncodingService();
  // Assuming that the input is a potentially incomplete string representation
  // of a comma separated list of JSON objects, return the longest prefix that
  // is a valid list and store the rest to be used in subsequent calls.
  CONTENT_EXPORT std::string UpdateTraceDataBuffer(
      const std::string& trace_fragment);

  void SetupTimer(double usage_reporting_interval);
  void UpdateBufferUsage();
  void StopTracing(
      const scoped_refptr<TracingController::TraceDataEndpoint>& endpoint);
  bool IsTracing() const;
  void EmitFrameTree();
  static bool IsStartupTracingActive();
  CONTENT_EXPORT static base::trace_event::TraceConfig
  GetTraceConfigFromDevToolsConfig(const base::Value& devtools_config);
  CONTENT_EXPORT static void AddPidsToProcessFilter(
      const std::unordered_set<base::ProcessId>& included_process_ids,
      perfetto::TraceConfig& trace_config);
  CONTENT_EXPORT static void FilterUntrustedDataSources(
      perfetto::TraceConfig& trace_config);
  // Resolves the screenshot-capture parameters supplied to `Tracing.start`,
  // applying defaults when unset and validating that the combined memory
  // budget (`size * size * 4 * count`) does not exceed the per-session cap.
  // Returns Response::Success() and populates `resolved_max_frame_size` /
  // `resolved_max_count` on success; otherwise returns Response::InvalidParams
  // and leaves the outputs untouched.
  CONTENT_EXPORT static Response ResolveScreenshotParams(
      std::optional<int> requested_max_size,
      std::optional<int> requested_max_count,
      gfx::Size* resolved_max_frame_size,
      int* resolved_max_count);
  perfetto::TraceConfig CreatePerfettoConfiguration(
      const base::trace_event::TraceConfig& browser_config,
      bool return_as_stream,
      bool proto_format);
  void AttemptAdoptStartupSession(bool return_as_stream,
                                  bool gzip_compression,
                                  bool proto_format,
                                  perfetto::BackendType tracing_backend);

  // Adds an additional process to tracing configuration, if tracing is active.
  void AddProcessToFilter(base::ProcessId pid);

  std::unique_ptr<base::RepeatingTimer> buffer_usage_poll_timer_;

  std::unique_ptr<Tracing::Frontend> frontend_;
  const raw_ptr<DevToolsIOContext> io_context_;
  const raw_ptr<DevToolsAgentHostImpl> host_;  // Only null in unit tests.

  // Session is for use in process filter and is null in browser.
  const raw_ptr<DevToolsSession> session_for_process_filter_;
  const bool is_trusted_;
  bool did_initiate_recording_;
  bool return_as_stream_;
  bool gzip_compression_;
  bool proto_format_;
  double buffer_usage_reporting_interval_;
  TraceDataBufferState trace_data_buffer_state_;
  std::unique_ptr<DevToolsVideoConsumer> video_consumer_;
  int number_of_screenshots_from_video_consumer_ = 0;
  // Resolved per-session screenshot capture settings. Populated from the
  // optional `screenshotMaxSize` / `screenshotMaxCount` parameters on
  // `Tracing.start` (or their defaults), after clamping.
  gfx::Size screenshot_max_frame_size_;
  int screenshot_max_count_ = 0;
  bool bitmap_screenshot_enabled_ = false;
  mojo::Remote<
      devtools_media_encoding_service::mojom::DevToolsMediaEncodingService>
      video_encoding_service_;
  scoped_refptr<TracingController::TraceDataEndpoint>
      pending_disable_tracing_endpoint_;
  base::circular_deque<PendingFrameMetadata> pending_video_frames_;
  gfx::Size last_video_frame_size_for_testing_;
  mojo::Receiver<devtools_media_encoding_service::mojom::
                     DevToolsMediaEncodingServiceClient>
      video_encoding_client_receiver_{this};
  base::OneShotTimer video_encoding_stop_timer_;
  perfetto::TraceConfig trace_config_;
  std::unique_ptr<PerfettoTracingSession> session_;
  std::unique_ptr<TracingProcessSetMonitor> process_set_monitor_;
  base::WeakPtrFactory<TracingHandler> weak_factory_{this};

  FRIEND_TEST_ALL_PREFIXES(TracingHandlerTest,
                           GetTraceConfigFromDevToolsConfig);
  FRIEND_TEST_ALL_PREFIXES(TracingHandlerTest, ProcessFilterClearsRegex);
  FRIEND_TEST_ALL_PREFIXES(TracingHandlerTest, ProcessFilterAppendsPids);
  FRIEND_TEST_ALL_PREFIXES(TracingHandlerTest, ResolveScreenshotParams);
  FRIEND_TEST_ALL_PREFIXES(TracingHandlerTest, FilterUntrustedDataSources);
};

}  // namespace protocol
}  // namespace content

#endif  // CONTENT_BROWSER_DEVTOOLS_PROTOCOL_TRACING_HANDLER_H_
