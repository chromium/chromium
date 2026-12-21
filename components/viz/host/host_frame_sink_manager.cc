// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/viz/host/host_frame_sink_manager.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

#include "base/containers/flat_set.h"
#include "base/debug/crash_logging.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/memory/writable_shared_memory_region.h"
#include "base/observer_list.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/time/time.h"
#include "components/input/utils.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "components/viz/common/input/viz_touch_state.h"
#include "components/viz/common/performance_hint_utils.h"
#include "components/viz/common/surfaces/surface_info.h"
#include "components/viz/host/renderer_settings_creation.h"
#include "mojo/public/cpp/bindings/sync_call_restrictions.h"
#include "services/viz/privileged/mojom/compositing/frame_sink_manager_test_api.mojom-forward.h"
#include "services/viz/privileged/mojom/compositing/frame_sinks_metrics_recorder.mojom.h"
#include "services/viz/privileged/mojom/compositing/renderer_settings.mojom.h"

namespace viz {

HostFrameSinkManager::HostFrameSinkManager()
    : debug_renderer_settings_(CreateDefaultDebugRendererSettings()) {}

HostFrameSinkManager::~HostFrameSinkManager() {
  viz_touch_state_ro_mapping_ = base::ReadOnlySharedMemoryMapping();
}

void HostFrameSinkManager::SetLocalManager(
    mojom::FrameSinkManager* frame_sink_manager) {
  DCHECK(!frame_sink_manager_remote_);
  frame_sink_manager_ = frame_sink_manager;
}

void HostFrameSinkManager::BindAndSetManager(
    mojo::PendingReceiver<mojom::FrameSinkManagerClient> receiver,
    scoped_refptr<base::SingleThreadTaskRunner> task_runner,
    mojo::PendingRemote<mojom::FrameSinkManager> remote) {
  DCHECK(!frame_sink_manager_client_receiver_.is_bound());

  frame_sink_manager_client_receiver_.Bind(std::move(receiver),
                                           std::move(task_runner));
  frame_sink_manager_remote_.Bind(std::move(remote));
  frame_sink_manager_ = frame_sink_manager_remote_.get();

  frame_sink_manager_remote_.set_disconnect_handler(base::BindOnce(
      &HostFrameSinkManager::OnConnectionLost, base::Unretained(this)));

  if (input::InputUtils::IsTransferInputToVizSupported()) {
    frame_sink_manager_->SetupRendererInputRouterDelegateRegistry(
        rir_delegate_registry_.BindNewPipeAndPassReceiver());
  }

  if (connection_was_lost_) {
    RegisterAfterConnectionLoss();
    connection_was_lost_ = false;
  }

  RestoreThrottling();
}

void HostFrameSinkManager::SetConnectionLostCallback(
    base::RepeatingClosure callback) {
  connection_lost_callback_ = std::move(callback);
}

void HostFrameSinkManager::SetViewTransitionResourcesCapturedCallback(
    const blink::ViewTransitionToken& token,
    base::OnceClosure callback) {
  view_transition_callbacks_[token] = std::move(callback);
}

void HostFrameSinkManager::RegisterFrameSinkId(
    const FrameSinkId& frame_sink_id,
    HostFrameSinkClient* client,
    ReportFirstSurfaceActivation report_activation,
    std::optional<FrameSinkId> unbounded_owner_frame_sink_id) {
  DCHECK(frame_sink_id.is_valid());
  DCHECK(client);

  FrameSinkData& data = frame_sink_data_map_[frame_sink_id];
  if (data.IsFrameSinkRegistered()) {
    // Note that `report_activation` causes dispatch of OnFirstSurfaceActivation
    // for the first frame associated with each SurfaceId. This means the new
    // client will receive this notification (if `report_activation` is set)
    // the next time a new SurfaceId is submitted for this `frame_sink_id`.
    CHECK_EQ(data.report_activation, report_activation);
    // Viz keeps the unbounded owner from the first registration.
    CHECK(data.unbounded_owner_frame_sink_id == unbounded_owner_frame_sink_id);
    data.client = client;
    return;
  }

  DCHECK(!data.has_created_compositor_frame_sink);
  data.client = client;
  data.report_activation = report_activation;
  data.unbounded_owner_frame_sink_id = unbounded_owner_frame_sink_id;
  frame_sink_manager_->RegisterFrameSinkId(
      frame_sink_id, report_activation == ReportFirstSurfaceActivation::kYes,
      unbounded_owner_frame_sink_id);
  // A request made before the frame sink was registered has not reached viz.
  if (data.undrawn_frame_throttle_disable_count > 0) {
    frame_sink_manager_->SetUndrawnFrameThrottleDisabled(frame_sink_id, true);
  }
}

bool HostFrameSinkManager::IsFrameSinkIdRegistered(
    const FrameSinkId& frame_sink_id) const {
  auto iter = frame_sink_data_map_.find(frame_sink_id);
  return iter != frame_sink_data_map_.end() && iter->second.client != nullptr;
}

void HostFrameSinkManager::RequestNonEmptyFrameNotification(
    const FrameSinkId& frame_sink_id,
    base::OnceClosure on_non_empty_frame) {
  DCHECK(frame_sink_id.is_valid());
  CHECK(IsFrameSinkIdRegistered(frame_sink_id));
  DCHECK(on_non_empty_frame);

  // Any previously requested callback is simply dropped. It is never run, so
  // there is no re-entrancy to worry about here.
  non_empty_frame_callbacks_[frame_sink_id] = std::move(on_non_empty_frame);

  if (frame_sink_manager_) {
    frame_sink_manager_->RequestNonEmptyFrameNotification(frame_sink_id);
  }
}

void HostFrameSinkManager::CancelNonEmptyFrameNotification(
    const FrameSinkId& frame_sink_id) {
  if (!non_empty_frame_callbacks_.erase(frame_sink_id)) {
    return;
  }
  if (frame_sink_manager_) {
    frame_sink_manager_->CancelNonEmptyFrameNotification(frame_sink_id);
  }
}

void HostFrameSinkManager::InvalidateFrameSinkId(
    const FrameSinkId& frame_sink_id,
    HostFrameSinkClient* client,
    base::OnceClosure callback) {
  DCHECK(frame_sink_id.is_valid());

  // Viz drops its own request as part of invalidation, so there is no need to
  // send CancelNonEmptyFrameNotification() here.
  non_empty_frame_callbacks_.erase(frame_sink_id);

  FrameSinkData& data = frame_sink_data_map_[frame_sink_id];
  CHECK(data.IsFrameSinkRegistered());
  CHECK_EQ(data.client, client);

  const bool destroy_synchronously =
      data.has_created_compositor_frame_sink && data.wait_on_destruction;

  data.has_created_compositor_frame_sink = false;
  data.client = nullptr;
  data.unbounded_owner_frame_sink_id.reset();

  // There may be frame sink hierarchy information left in FrameSinkData.
  if (data.IsEmpty()) {
    frame_sink_data_map_.erase(frame_sink_id);
  }

  display_hit_test_query_.erase(frame_sink_id);

  if (destroy_synchronously) {
    // This synchronous call ensures that the GL context/surface that draw to
    // the platform window (eg. XWindow or HWND) get destroyed before the
    // platform window is destroyed.
    mojo::SyncCallRestrictions::ScopedAllowSyncCall allow_sync_call;
    frame_sink_manager_->DestroyCompositorFrameSink(frame_sink_id);

    // Other synchronous IPCs continue to get processed while
    // DestroyCompositorFrameSink() is happening, so it's possible
    // HostFrameSinkManager has been mutated. |data| might not be a valid
    // reference at this point.
  }

  base::OnceClosure invalidate_callback;
  if (callback) {
    DCHECK(!frame_sink_invalidate_callbacks_.contains(frame_sink_id));
    frame_sink_invalidate_callbacks_.emplace(frame_sink_id,
                                             std::move(callback));
    invalidate_callback =
        base::BindOnce(&HostFrameSinkManager::InvalidateFrameSinkCallback,
                       base::Unretained(this), frame_sink_id);
  }

  frame_sink_manager_->InvalidateFrameSinkId(frame_sink_id,
                                             std::move(invalidate_callback));
}

void HostFrameSinkManager::InvalidateFrameSinkCallback(
    const FrameSinkId& frame_sink_id) {
  frame_sink_invalidate_callbacks_.erase(frame_sink_id);
}

void HostFrameSinkManager::SetFrameSinkDebugLabel(
    const FrameSinkId& frame_sink_id,
    const std::string& debug_label) {
  DCHECK(frame_sink_id.is_valid());

  FrameSinkData& data = frame_sink_data_map_[frame_sink_id];
  DCHECK(data.IsFrameSinkRegistered());

  if (data.debug_label == debug_label) {
    return;
  }

  data.debug_label = debug_label;
  frame_sink_manager_->SetFrameSinkDebugLabel(frame_sink_id, debug_label);
}

base::ScopedClosureRunner HostFrameSinkManager::DisableUndrawnFrameThrottle(
    const FrameSinkId& frame_sink_id) {
  CHECK(frame_sink_id.is_valid());

  FrameSinkData& data = frame_sink_data_map_[frame_sink_id];
  // Viz only keeps the request for a registered frame sink. Otherwise only the
  // count is updated: RegisterFrameSinkId() sends the request with the
  // registration, and RegisterAfterConnectionLoss() once viz is back.
  if (++data.undrawn_frame_throttle_disable_count == 1 &&
      data.IsFrameSinkRegistered() && frame_sink_manager_) {
    frame_sink_manager_->SetUndrawnFrameThrottleDisabled(frame_sink_id, true);
  }

  return base::ScopedClosureRunner(
      base::BindOnce(&HostFrameSinkManager::EnableUndrawnFrameThrottle,
                     weak_ptr_factory_.GetWeakPtr(), frame_sink_id));
}

void HostFrameSinkManager::EnableUndrawnFrameThrottle(
    const FrameSinkId& frame_sink_id) {
  auto it = frame_sink_data_map_.find(frame_sink_id);
  CHECK(it != frame_sink_data_map_.end());
  FrameSinkData& data = it->second;
  CHECK_GT(data.undrawn_frame_throttle_disable_count, 0u);
  if (--data.undrawn_frame_throttle_disable_count == 0) {
    // Viz drops the request itself when the frame sink is invalidated.
    if (data.IsFrameSinkRegistered() && frame_sink_manager_) {
      frame_sink_manager_->SetUndrawnFrameThrottleDisabled(frame_sink_id,
                                                           false);
    }
    if (data.IsEmpty()) {
      frame_sink_data_map_.erase(it);
    }
  }
}

void HostFrameSinkManager::CreateRootCompositorFrameSink(
    mojom::RootCompositorFrameSinkParamsPtr params,
    bool maybe_wait_on_destruction /*=true*/) {
  // Should only be used with an out-of-process display compositor.
  DCHECK(frame_sink_manager_remote_);

  FrameSinkId frame_sink_id = params->frame_sink_id;
  FrameSinkData& data = frame_sink_data_map_[frame_sink_id];
  DCHECK(data.IsFrameSinkRegistered());

  // If GL context is lost a new CompositorFrameSink will be created. Destroy
  // the old CompositorFrameSink first.
  if (data.has_created_compositor_frame_sink) {
    frame_sink_manager_->DestroyCompositorFrameSink(frame_sink_id,
                                                    base::DoNothing());
  }

  data.is_root = true;
  data.has_created_compositor_frame_sink = true;

  // Only wait on destruction if using GPU compositing for the window.
  data.wait_on_destruction =
      maybe_wait_on_destruction && params->gpu_compositing;

  frame_sink_manager_->CreateRootCompositorFrameSink(std::move(params));
  display_hit_test_query_[frame_sink_id] =
      std::make_unique<HitTestQuery>(std::nullopt);
}

#if BUILDFLAG(IS_MAC)
void HostFrameSinkManager::CreateCompositorDisplayLink(
    mojom::CompositorDisplayLinkParamsPtr params) {
  frame_sink_manager_->CreateCompositorDisplayLink(std::move(params));
}
#endif

void HostFrameSinkManager::CreateCompositorFrameSink(
    const FrameSinkId& frame_sink_id,
    mojo::PendingReceiver<mojom::CompositorFrameSink> receiver,
    mojo::PendingRemote<mojom::CompositorFrameSinkClient> client,
    input::mojom::RenderInputRouterConfigPtr render_input_router_config) {
  CreateFrameSink(frame_sink_id, /*bundle_id=*/std::nullopt,
                  std::move(receiver), std::move(client),
                  std::move(render_input_router_config));
}

void HostFrameSinkManager::CreateFrameSinkBundle(
    const FrameSinkBundleId& bundle_id,
    mojo::PendingReceiver<mojom::FrameSinkBundle> receiver,
    mojo::PendingRemote<mojom::FrameSinkBundleClient> client) {
  frame_sink_manager_->CreateFrameSinkBundle(bundle_id, std::move(receiver),
                                             std::move(client));
}

void HostFrameSinkManager::CreateBundledCompositorFrameSink(
    const FrameSinkId& frame_sink_id,
    const FrameSinkBundleId& bundle_id,
    mojo::PendingReceiver<mojom::CompositorFrameSink> receiver,
    mojo::PendingRemote<mojom::CompositorFrameSinkClient> client) {
  CreateFrameSink(frame_sink_id, bundle_id, std::move(receiver),
                  std::move(client), /* render_input_router_config= */ nullptr);
}

void HostFrameSinkManager::CreateFrameSink(
    const FrameSinkId& frame_sink_id,
    std::optional<FrameSinkBundleId> bundle_id,
    mojo::PendingReceiver<mojom::CompositorFrameSink> receiver,
    mojo::PendingRemote<mojom::CompositorFrameSinkClient> client,
    input::mojom::RenderInputRouterConfigPtr render_input_router_config) {
  FrameSinkData& data = frame_sink_data_map_[frame_sink_id];
  DCHECK(data.IsFrameSinkRegistered());

  // If GL context is lost a new CompositorFrameSink will be created. Destroy
  // the old CompositorFrameSink first.
  if (data.has_created_compositor_frame_sink) {
    frame_sink_manager_->DestroyCompositorFrameSink(frame_sink_id,
                                                    base::DoNothing());
  }

  data.is_root = false;
  data.has_created_compositor_frame_sink = true;
  frame_sink_manager_->CreateCompositorFrameSink(
      frame_sink_id, bundle_id, std::move(receiver), std::move(client),
      std::move(render_input_router_config));
}

void HostFrameSinkManager::OnFrameTokenChanged(
    const FrameSinkId& frame_sink_id,
    uint32_t frame_token,
    base::TimeTicks activation_time) {
  DCHECK(frame_sink_id.is_valid());
  auto iter = frame_sink_data_map_.find(frame_sink_id);
  if (iter == frame_sink_data_map_.end()) {
    return;
  }

  const FrameSinkData& data = iter->second;
  if (data.client) {
    // TODO(crbug.com/431761865): Remove after the bug is fixed.
    SCOPED_CRASH_KEY_STRING32("content", "debug_label", data.debug_label);
    data.client->OnFrameTokenChanged(frame_token, activation_time);
  }
}

bool HostFrameSinkManager::RegisterFrameSinkHierarchy(
    const FrameSinkId& parent_frame_sink_id,
    const FrameSinkId& child_frame_sink_id) {
  auto iter = frame_sink_data_map_.find(parent_frame_sink_id);
  // |parent_frame_sink_id| isn't registered so it can't embed anything.
  if (iter == frame_sink_data_map_.end() ||
      !iter->second.IsFrameSinkRegistered()) {
    return false;
  }

  // Adding this edge would create a cycle if the parent is the child itself or
  // is already reachable from the child. Viz treats cycles as a fatal error,
  // and some callers (e.g. EmbeddedFrameSinkProviderImpl) forward FrameSinkIds
  // chosen by an untrusted renderer, so reject the edge here instead.
  if (IsSameOrDescendant(child_frame_sink_id, parent_frame_sink_id)) {
    return false;
  }

  FrameSinkData& parent_data = iter->second;
  CHECK(!std::ranges::contains(parent_data.children, child_frame_sink_id));
  parent_data.children.push_back(child_frame_sink_id);

  // Register and store the parent.
  frame_sink_manager_->RegisterFrameSinkHierarchy(parent_frame_sink_id,
                                                  child_frame_sink_id);

  return true;
}

bool HostFrameSinkManager::IsSameOrDescendant(
    const FrameSinkId& frame_sink_id,
    const FrameSinkId& search_frame_sink_id) const {
  // Iterative DFS over parent -> children edges. A frame sink can have multiple
  // parents, so track visited ids to visit each frame sink only once.
  std::vector<FrameSinkId> to_visit = {frame_sink_id};
  base::flat_set<FrameSinkId> visited = {frame_sink_id};
  while (!to_visit.empty()) {
    const FrameSinkId current = to_visit.back();
    to_visit.pop_back();
    if (current == search_frame_sink_id) {
      return true;
    }
    // Frame sinks without an entry have no children.
    auto iter = frame_sink_data_map_.find(current);
    if (iter == frame_sink_data_map_.end()) {
      continue;
    }
    for (const FrameSinkId& child : iter->second.children) {
      if (visited.insert(child).second) {
        to_visit.push_back(child);
      }
    }
  }
  return false;
}

void HostFrameSinkManager::UnregisterFrameSinkHierarchy(
    const FrameSinkId& parent_frame_sink_id,
    const FrameSinkId& child_frame_sink_id) {
  // Unregister and clear the stored parent.
  FrameSinkData& parent_data = frame_sink_data_map_[parent_frame_sink_id];
  size_t num_erased = std::erase(parent_data.children, child_frame_sink_id);
  CHECK_EQ(num_erased, 1u);

  if (parent_data.IsEmpty()) {
    frame_sink_data_map_.erase(parent_frame_sink_id);
  }

  frame_sink_manager_->UnregisterFrameSinkHierarchy(parent_frame_sink_id,
                                                    child_frame_sink_id);
}

void HostFrameSinkManager::AddVideoDetectorObserver(
    mojo::PendingRemote<mojom::VideoDetectorObserver> observer) {
  frame_sink_manager_->AddVideoDetectorObserver(std::move(observer));
}

void HostFrameSinkManager::CreateVideoCapturer(
    mojo::PendingReceiver<mojom::FrameSinkVideoCapturer> receiver,
    uint32_t capture_version_source) {
  frame_sink_manager_->CreateVideoCapturer(std::move(receiver),
                                           capture_version_source);
}

std::unique_ptr<ClientFrameSinkVideoCapturer>
HostFrameSinkManager::CreateVideoCapturer(uint32_t capture_version_source) {
  return std::make_unique<ClientFrameSinkVideoCapturer>(base::BindRepeating(
      [](base::WeakPtr<HostFrameSinkManager> self,
         uint32_t capture_version_source,
         mojo::PendingReceiver<mojom::FrameSinkVideoCapturer> receiver) {
        self->CreateVideoCapturer(std::move(receiver), capture_version_source);
      },
      weak_ptr_factory_.GetWeakPtr(), capture_version_source));
}

void HostFrameSinkManager::EvictSurfaces(
    const std::vector<SurfaceId>& surface_ids) {
  frame_sink_manager_->EvictSurfaces(surface_ids);
}

void HostFrameSinkManager::RequestCopyOfOutput(
    const SurfaceId& surface_id,
    std::unique_ptr<CopyOutputRequest> request,
    bool capture_exact_surface_id,
    base::TimeDelta timeout) {
  frame_sink_manager_->RequestCopyOfOutput(surface_id, std::move(request),
                                           capture_exact_surface_id, timeout);
}

void HostFrameSinkManager::SetupRenderInputRouterDelegateConnection(
    const FrameSinkId& frame_sink_id,
    mojo::PendingAssociatedRemote<input::mojom::RenderInputRouterDelegateClient>
        rir_delegate_client_remote,
    mojo::PendingAssociatedReceiver<input::mojom::RenderInputRouterDelegate>
        rir_delegate_receiver) {
  CHECK(input::InputUtils::IsTransferInputToVizSupported());

  rir_delegate_registry_->SetupRenderInputRouterDelegateConnection(
      frame_sink_id, std::move(rir_delegate_client_remote),
      std::move(rir_delegate_receiver));
}

void HostFrameSinkManager::NotifyRendererBlockStateChanged(
    bool blocked,
    const std::vector<FrameSinkId>& render_input_routers) {
  frame_sink_manager_->NotifyRendererBlockStateChanged(blocked,
                                                       render_input_routers);
}

void HostFrameSinkManager::RequestInputBack() {
  frame_sink_manager_->RequestInputBack();
}

const VizTouchState* HostFrameSinkManager::GetVizTouchStatePtr() const {
  if (viz_touch_state_ro_mapping_.IsValid()) {
    return viz_touch_state_ro_mapping_.GetMemoryAs<const VizTouchState>();
  }
  return nullptr;
}

void HostFrameSinkManager::SetOnCopyOutputReadyCallback(
    const blink::SameDocNavigationScreenshotDestinationToken& destination_token,
    ScreenshotDestinationReadyCallback callback) {
  CHECK(screenshot_destinations_.find(destination_token) ==
        screenshot_destinations_.end());
  screenshot_destinations_[destination_token] = std::move(callback);
}

void HostFrameSinkManager::InvalidateCopyOutputReadyCallback(
    const blink::SameDocNavigationScreenshotDestinationToken&
        destination_token) {
  auto it = screenshot_destinations_.find(destination_token);
  if (it == screenshot_destinations_.end()) {
    return;
  }
  screenshot_destinations_.erase(it);
}

void HostFrameSinkManager::Throttle(const std::vector<FrameSinkId>& ids,
                                    base::TimeDelta interval) {
  throttled_frame_sink_ids_ = ids;
  throttle_interval_ = interval;
  if (frame_sink_manager_) {
    frame_sink_manager_->Throttle(ids, interval);
  }
}

void HostFrameSinkManager::StartThrottlingAllFrameSinks(
    base::TimeDelta interval) {
  global_throttle_interval_ = interval;
  if (frame_sink_manager_) {
    frame_sink_manager_->StartThrottlingAllFrameSinks(interval);
  }
}

void HostFrameSinkManager::StopThrottlingAllFrameSinks() {
  global_throttle_interval_.reset();
  if (frame_sink_manager_) {
    frame_sink_manager_->StopThrottlingAllFrameSinks();
  }
}

void HostFrameSinkManager::RestoreThrottling() {
  if (global_throttle_interval_) {
    frame_sink_manager_->StartThrottlingAllFrameSinks(
        *global_throttle_interval_);
  }
  if (!throttled_frame_sink_ids_.empty()) {
    frame_sink_manager_->Throttle(throttled_frame_sink_ids_,
                                  throttle_interval_);
  }
}

void HostFrameSinkManager::AddHitTestRegionObserver(
    HitTestRegionObserver* observer) {
  observers_.AddObserver(observer);
}

void HostFrameSinkManager::RemoveHitTestRegionObserver(
    HitTestRegionObserver* observer) {
  observers_.RemoveObserver(observer);
}

const DisplayHitTestQueryMap& HostFrameSinkManager::GetDisplayHitTestQuery()
    const {
  return display_hit_test_query_;
}

void HostFrameSinkManager::OnConnectionLost() {
  connection_was_lost_ = true;

  frame_sink_manager_client_receiver_.reset();

  // `frame_sink_manager_` points to `frame_sink_manager_remote_` if using mojo.
  // Set `frame_sink_manager_` to nullptr before
  // frame_sink_manager_remote_.reset() to avoid dangling ptr.
  frame_sink_manager_ = nullptr;
  frame_sink_manager_remote_.reset();
  rir_delegate_registry_.reset();

  metrics_recorder_remote_.reset();

  // Clear the shared memory mapping
  viz_touch_state_ro_mapping_ = base::ReadOnlySharedMemoryMapping();

#if BUILDFLAG(IS_ANDROID)
  // Any cached back buffers are invalid once the connection to the
  // FrameSinkManager is lost.
  min_valid_cache_back_buffer_id_ = next_cache_back_buffer_id_;
#endif

  // CompositorFrameSinks are lost along with the connection to
  // mojom::FrameSinkManager.
  for (auto& map_entry : frame_sink_data_map_) {
    map_entry.second.has_created_compositor_frame_sink = false;
    map_entry.second.wait_on_destruction = false;
  }

  frame_sink_invalidate_callbacks_.clear();

  if (!connection_lost_callback_.is_null()) {
    connection_lost_callback_.Run();
  }
}

void HostFrameSinkManager::RegisterAfterConnectionLoss() {
  // Register FrameSinkIds first.
  for (auto& map_entry : frame_sink_data_map_) {
    const FrameSinkId& frame_sink_id = map_entry.first;
    FrameSinkData& data = map_entry.second;
    if (data.client) {
      frame_sink_manager_->RegisterFrameSinkId(
          frame_sink_id,
          data.report_activation == ReportFirstSurfaceActivation::kYes,
          data.unbounded_owner_frame_sink_id);
      if (data.undrawn_frame_throttle_disable_count > 0) {
        frame_sink_manager_->SetUndrawnFrameThrottleDisabled(frame_sink_id,
                                                             true);
      }
    }
    if (!data.debug_label.empty()) {
      frame_sink_manager_->SetFrameSinkDebugLabel(frame_sink_id,
                                                  data.debug_label);
    }
  }

  // Register FrameSink hierarchy second.
  for (auto& map_entry : frame_sink_data_map_) {
    const FrameSinkId& frame_sink_id = map_entry.first;
    FrameSinkData& data = map_entry.second;
    for (auto& child_frame_sink_id : data.children) {
      frame_sink_manager_->RegisterFrameSinkHierarchy(frame_sink_id,
                                                      child_frame_sink_id);
    }
  }

  // Re-arm pending non-empty frame notifications, since the new Viz instance
  // has no knowledge of them. This happens before any CompositorFrameSink is
  // recreated, so the client still cannot paint before Viz is armed.
  for (const auto& map_entry : non_empty_frame_callbacks_) {
    frame_sink_manager_->RequestNonEmptyFrameNotification(map_entry.first);
  }
}

void HostFrameSinkManager::OnFirstSurfaceActivation(
    const SurfaceInfo& surface_info) {
  auto it = frame_sink_data_map_.find(surface_info.id().frame_sink_id());

  // If we've received a bogus or stale SurfaceId from Viz then just ignore it.
  if (it == frame_sink_data_map_.end()) {
    return;
  }

  FrameSinkData& frame_sink_data = it->second;
  if (frame_sink_data.client) {
    frame_sink_data.client->OnFirstSurfaceActivation(surface_info);
  }
}

void HostFrameSinkManager::OnFirstNonEmptyFrame(
    const FrameSinkId& frame_sink_id) {
  auto it = non_empty_frame_callbacks_.find(frame_sink_id);
  if (it == non_empty_frame_callbacks_.end()) {
    return;
  }

  // Move the callback out and erase the entry before running it, so that a
  // callback which re-enters HostFrameSinkManager cannot invalidate `it`.
  base::OnceClosure callback = std::move(it->second);
  non_empty_frame_callbacks_.erase(it);

  // Run synchronously. In production this is an asynchronous Mojo message in
  // all configurations (out-of-process Viz, single process, and Android
  // WebView), so Viz is not on the stack and a consumer that tears down the
  // widget or the surface in response cannot re-enter surface activation. Only
  // tests connect directly via FrameSinkManagerImpl::SetLocalClient(), where
  // FrameSinkManagerImpl calls its client from Surface::ActivateFrame().
  std::move(callback).Run();
}

void HostFrameSinkManager::OnAggregatedHitTestRegionListUpdated(
    const FrameSinkId& frame_sink_id,
    const std::vector<AggregatedHitTestRegion>& hit_test_data) {
  auto iter = display_hit_test_query_.find(frame_sink_id);
  // The corresponding HitTestQuery has already been deleted, so drop the
  // in-flight hit-test data.
  if (iter == display_hit_test_query_.end()) {
    return;
  }

  iter->second->OnAggregatedHitTestRegionListUpdated(hit_test_data);

  // Ensure that HitTestQuery are updated so that observers are not working with
  // stale data.
  for (HitTestRegionObserver& observer : observers_) {
    observer.OnAggregatedHitTestRegionListUpdated(frame_sink_id, hit_test_data);
  }
}

#if BUILDFLAG(IS_ANDROID)
void HostFrameSinkManager::VerifyThreadIdsDoNotBelongToHost(
    const std::vector<int32_t>& thread_ids,
    VerifyThreadIdsDoNotBelongToHostCallback callback) {
  static_assert(
      std::is_same_v<int32_t, base::PlatformThreadId::UnderlyingType>);
  base::flat_set<base::PlatformThreadId> tids(thread_ids.begin(),
                                              thread_ids.end());
  std::move(callback).Run(CheckThreadIdsDoNotBelongToCurrentProcess(tids));
}
#endif

void HostFrameSinkManager::OnScreenshotCaptured(
    const blink::SameDocNavigationScreenshotDestinationToken& destination_token,
    std::unique_ptr<CopyOutputResult> copy_output_result) {
  auto it = screenshot_destinations_.find(destination_token);
  if (it == screenshot_destinations_.end()) {
    return;
  }
  auto callback = std::move(it->second);
  screenshot_destinations_.erase(it);
  std::move(callback).Run(std::move(copy_output_result));
}

void HostFrameSinkManager::OnVizTouchStateAvailable(
    base::ReadOnlySharedMemoryRegion region) {
  DCHECK(!viz_touch_state_ro_mapping_.IsValid());
  if (!region.IsValid()) {
    DLOG(ERROR) << "Received invalid ReadOnlySharedMemoryRegion from Viz.";
    return;
  }

  viz_touch_state_ro_mapping_ = region.Map();
  if (!viz_touch_state_ro_mapping_.IsValid()) {
    DLOG(ERROR) << "Failed to map VizTouchState shared memory.";
    return;
  }
}

void HostFrameSinkManager::OnViewTransitionResourcesCaptured(
    const blink::ViewTransitionToken& transition_token) {
  auto it = view_transition_callbacks_.find(transition_token);
  if (it == view_transition_callbacks_.end()) {
    return;
  }

  auto closure = std::move(it->second);
  view_transition_callbacks_.erase(it);
  std::move(closure).Run();
}

#if BUILDFLAG(IS_ANDROID)
uint32_t HostFrameSinkManager::CacheBackBufferForRootSink(
    const FrameSinkId& root_sink_id) {
  auto it = frame_sink_data_map_.find(root_sink_id);
  CHECK(it != frame_sink_data_map_.end());
  DCHECK(it->second.is_root);
  DCHECK(it->second.IsFrameSinkRegistered());
  DCHECK(frame_sink_manager_remote_);

  uint32_t cache_id = next_cache_back_buffer_id_++;
  frame_sink_manager_remote_->CacheBackBuffer(cache_id, root_sink_id);
  return cache_id;
}

void HostFrameSinkManager::EvictCachedBackBuffer(uint32_t cache_id) {
  DCHECK(frame_sink_manager_remote_);

  if (cache_id < min_valid_cache_back_buffer_id_) {
    return;
  }

  // This synchronous call ensures that the GL context/surface that draw to
  // the platform window (eg. XWindow or HWND) get destroyed before the
  // platform window is destroyed.
  mojo::SyncCallRestrictions::ScopedAllowSyncCall allow_sync_call;
  frame_sink_manager_remote_->EvictBackBuffer(cache_id);
}
#endif

void HostFrameSinkManager::CreateHitTestQueryForSynchronousCompositor(
    const FrameSinkId& frame_sink_id) {
  display_hit_test_query_[frame_sink_id] =
      std::make_unique<HitTestQuery>(std::nullopt);
}
void HostFrameSinkManager::EraseHitTestQueryForSynchronousCompositor(
    const FrameSinkId& frame_sink_id) {
  display_hit_test_query_.erase(frame_sink_id);
}

void HostFrameSinkManager::UpdateDebugRendererSettings(
    const DebugRendererSettings& debug_settings) {
  debug_renderer_settings_ = debug_settings;
  frame_sink_manager_->UpdateDebugRendererSettings(debug_settings);
}

mojom::FrameSinksMetricsRecorder&
HostFrameSinkManager::GetFrameSinksMetricsRecorderForTest() {
  if (metrics_recorder_remote_) {
    return *metrics_recorder_remote_.get();
  }

  CHECK(frame_sink_manager_);
  mojo::PendingRemote<mojom::FrameSinksMetricsRecorder> metric_recorder;
  frame_sink_manager_->CreateMetricsRecorderForTest(  // IN-TEST
      metric_recorder.InitWithNewPipeAndPassReceiver());
  metrics_recorder_remote_.Bind(std::move(metric_recorder));

  return *metrics_recorder_remote_.get();
}

mojom::FrameSinkManagerTestApi&
HostFrameSinkManager::GetFrameSinkManagerTestApi() {
  if (test_api_remote_) {
    return *test_api_remote_.get();
  }

  CHECK(frame_sink_manager_);
  mojo::PendingRemote<mojom::FrameSinkManagerTestApi> test_api_recorder;
  frame_sink_manager_->EnableFrameSinkManagerTestApi(  // IN-TEST
      test_api_recorder.InitWithNewPipeAndPassReceiver());
  test_api_remote_.Bind(std::move(test_api_recorder));

  return *test_api_remote_.get();
}

void HostFrameSinkManager::ClearUnclaimedViewTransitionResources(
    const blink::ViewTransitionToken& transition_token) {
  view_transition_callbacks_.erase(transition_token);
  frame_sink_manager_->ClearUnclaimedViewTransitionResources(transition_token);
}

HostFrameSinkManager::FrameSinkData::FrameSinkData() = default;

HostFrameSinkManager::FrameSinkData::FrameSinkData(FrameSinkData&& other) =
    default;

HostFrameSinkManager::FrameSinkData::~FrameSinkData() = default;

HostFrameSinkManager::FrameSinkData&
HostFrameSinkManager::FrameSinkData::operator=(FrameSinkData&& other) = default;

}  // namespace viz
