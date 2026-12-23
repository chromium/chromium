// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Represents the browser side of the browser <--> renderer communication
// channel. There will be one RenderProcessHost per renderer process.

#include "content/browser/renderer_host/render_process_host_impl.h"

#include <algorithm>
#include <atomic>
#include <limits>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <set>
#include <utility>
#include <vector>

#include "base/atomicops.h"
#include "base/base_switches.h"
#include "base/byte_size.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/clang_profiling_buildflags.h"
#include "base/command_line.h"
#include "base/containers/flat_map.h"
#include "base/containers/id_map.h"
#include "base/containers/map_util.h"
#include "base/debug/alias.h"
#include "base/debug/crash_logging.h"
#include "base/debug/dump_without_crashing.h"
#include "base/feature.h"
#include "base/feature_list.h"
#include "base/files/file.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/read_only_shared_memory_region.h"
#include "base/memory/structured_shared_memory.h"
#include "base/memory/unsafe_shared_memory_region.h"
#include "base/memory/weak_ptr.h"
#include "base/memory_coordinator/memory_pressure_source.h"
#include "base/message_loop/message_pump_type.h"
#include "base/metrics/histogram_base.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/metrics/histogram_shared_memory.h"
#include "base/metrics/persistent_histogram_allocator.h"
#include "base/metrics/persistent_memory_allocator.h"
#include "base/metrics/statistics_recorder.h"
#include "base/metrics/user_metrics.h"
#include "base/no_destructor.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/observer_list.h"
#include "base/process/process_handle.h"
#include "base/rand_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "base/supports_user_data.h"
#include "base/system/sys_info.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/threading/thread.h"
#include "base/threading/thread_restrictions.h"
#include "base/time/time.h"
#include "base/trace_event/memory_dump_manager.h"
#include "base/trace_event/trace_event.h"
#include "base/trace_event/typed_macros.h"
#include "base/tracing/protos/chrome_track_event.pbzero.h"
#include "build/build_config.h"
#include "cc/base/switches.h"
#include "components/embedder_support/switches.h"
#include "components/input/features.h"
#include "components/input/utils.h"
#include "components/metrics/histogram_controller.h"
#include "components/metrics/single_sample_metrics.h"
#include "components/services/storage/privileged/mojom/indexed_db_control.mojom.h"
#include "components/services/storage/public/cpp/buckets/bucket_id.h"
#include "components/services/storage/public/cpp/buckets/bucket_info.h"
#include "components/services/storage/public/cpp/buckets/constants.h"
#include "components/services/storage/public/cpp/quota_error_or.h"
#include "components/services/storage/public/mojom/cache_storage_control.mojom.h"
#include "components/tracing/common/tracing_switches.h"
#include "components/viz/common/features.h"
#include "components/viz/common/switches.h"
#include "components/viz/host/gpu_client.h"
#include "components/viz/host/host_frame_sink_manager.h"
#include "components/vrp_flags/buildflags.h"
#include "content/browser/bad_message.h"
#include "content/browser/blob_storage/blob_registry_wrapper.h"
#include "content/browser/blob_storage/file_backed_blob_factory_worker_impl.h"
#include "content/browser/browser_child_process_host_impl.h"
#include "content/browser/browser_context_impl.h"
#include "content/browser/browser_main_loop.h"
#include "content/browser/buckets/bucket_manager.h"
#include "content/browser/child_process_host_impl.h"
#include "content/browser/code_cache/generated_code_cache_context.h"
#include "content/browser/compositor/surface_utils.h"
#include "content/browser/cpu_performance/cpu_performance.h"
#include "content/browser/devtools/render_frame_devtools_agent_host.h"
#include "content/browser/field_trial_recorder.h"
#include "content/browser/field_trial_synchronizer.h"
#include "content/browser/file_system/file_system_manager_impl.h"
#include "content/browser/file_system_access/file_system_access_manager_impl.h"
#include "content/browser/gpu/browser_gpu_client_delegate.h"
#include "content/browser/gpu/compositor_util.h"
#include "content/browser/gpu/gpu_data_manager_impl.h"
#include "content/browser/gpu/gpu_disk_cache_factory.h"
#include "content/browser/gpu/gpu_process_host.h"
#include "content/browser/locks/lock_manager.h"
#include "content/browser/media/frameless_media_interface_proxy.h"
#include "content/browser/media/media_internals.h"
#include "content/browser/metrics/histogram_shared_memory_config.h"
#include "content/browser/network_service_instance_impl.h"
#include "content/browser/notifications/platform_notification_context_impl.h"
#include "content/browser/payments/payment_app_context_impl.h"
#include "content/browser/permissions/permission_service_context.h"
#include "content/browser/process_lock.h"
#include "content/browser/process_reuse_policy.h"
#include "content/browser/push_messaging/push_messaging_manager.h"
#include "content/browser/quota/quota_context.h"
#include "content/browser/renderer_host/embedded_frame_sink_provider_impl.h"
#include "content/browser/renderer_host/frame_tree.h"
#include "content/browser/renderer_host/media/media_stream_track_metrics_host.h"
#include "content/browser/renderer_host/recently_destroyed_hosts.h"
#include "content/browser/renderer_host/render_frame_host_delegate.h"
#include "content/browser/renderer_host/render_frame_host_impl.h"
#include "content/browser/renderer_host/render_message_filter.h"
#include "content/browser/renderer_host/render_widget_helper.h"
#include "content/browser/renderer_host/renderer_sandboxed_process_launcher_delegate.h"
#include "content/browser/renderer_host/spare_render_process_host_manager_impl.h"
#include "content/browser/security/cpsp/child_process_security_policy_impl.h"
#include "content/browser/service_worker/service_worker_context_wrapper.h"
#include "content/browser/site_info.h"
#include "content/browser/site_instance_impl.h"
#include "content/browser/site_shard.h"
#include "content/browser/storage_partition_impl.h"
#include "content/browser/theme_helper.h"
#include "content/browser/tracing/background_tracing_manager_impl.h"
#include "content/browser/websockets/websocket_connector_impl.h"
#include "content/browser/webui/web_ui_controller_factory_registry.h"
#include "content/common/child_process.mojom.h"
#include "content/common/content_constants_internal.h"
#include "content/common/content_switches_internal.h"
#include "content/common/features.h"
#include "content/common/in_process_child_thread_params.h"
#include "content/public/browser/browser_child_process_host.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/child_process_host.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/global_routing_id.h"
#include "content/public/browser/gpu_client.h"
#include "content/public/browser/isolated_context_util.h"
#include "content/public/browser/network_service_instance.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host_creation_observer.h"
#include "content/public/browser/render_process_host_factory.h"
#include "content/public/browser/render_process_host_observer.h"
#include "content/public/browser/render_process_host_priority_client.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_iterator.h"
#include "content/public/browser/resource_coordinator_service.h"
#include "content/public/browser/security_principal.h"
#include "content/public/browser/site_isolation_policy.h"
#include "content/public/browser/tracing_support.h"
#include "content/public/browser/weak_document_ptr.h"
#include "content/public/browser/webrtc_log.h"
#include "content/public/browser/webui_config_map.h"
#include "content/public/common/content_client.h"
#include "content/public/common/content_features.h"
#include "content/public/common/content_switches.h"
#include "content/public/common/process_type.h"
#include "content/public/common/result_codes.h"
#include "content/public/common/url_constants.h"
#include "content/public/common/zygote/zygote_buildflags.h"
#include "google_apis/gaia/gaia_config.h"
#include "google_apis/gaia/gaia_switches.h"
#include "gpu/command_buffer/client/gpu_switches.h"
#include "gpu/config/gpu_finch_features.h"
#include "gpu/config/gpu_switches.h"
#include "ipc/constants.mojom.h"
#include "ipc/ipc_channel_proxy.h"
#include "media/base/media_switches.h"
#include "media/capture/capture_switches.h"
#include "media/media_buildflags.h"
#include "media/mojo/services/mojo_video_encoder_metrics_provider_service.h"
#include "media/mojo/services/video_decode_perf_history.h"
#include "media/mojo/services/webrtc_video_perf_history.h"
#include "media/webrtc/webrtc_features.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/scoped_message_error_crash_key.h"
#include "net/cookies/cookie_setting_override.h"
#include "sandbox/policy/switches.h"
#include "services/device/public/mojom/power_monitor.mojom.h"
#include "services/device/public/mojom/screen_orientation.mojom.h"
#include "services/device/public/mojom/time_zone_monitor.mojom.h"
#include "services/network/public/cpp/network_service_buildflags.h"
#include "services/network/public/cpp/network_switches.h"
#include "services/network/public/mojom/network_service.mojom.h"
#include "services/network/public/mojom/restricted_cookie_manager.mojom-shared.h"
#include "services/resource_coordinator/public/mojom/memory_instrumentation/memory_instrumentation.mojom.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "services/tracing/public/cpp/trace_startup.h"
#include "services/viz/privileged/mojom/gl/gpu_client_type.mojom-shared.h"
#include "services/webnn/webnn_switches.h"
#include "skia/ext/switches.h"
#include "storage/browser/quota/quota_manager.h"
#include "third_party/blink/public/common/associated_interfaces/associated_interface_registry.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/page/launching_process_state.h"
#include "third_party/blink/public/common/renderer_process_security_state.h"
#include "third_party/blink/public/common/storage_key/storage_key.h"
#include "third_party/blink/public/common/switches.h"
#include "third_party/blink/public/common/tokens/tokens.h"
#include "third_party/blink/public/mojom/blob/file_backed_blob_factory.mojom.h"
#include "third_party/blink/public/mojom/crash/crash_memory_metrics_reporter.mojom.h"
#include "third_party/blink/public/mojom/disk_allocator.mojom.h"
#include "third_party/blink/public/mojom/frame/sudden_termination_disabler_type.mojom-shared.h"
#include "third_party/blink/public/mojom/origin_trials/origin_trials_settings.mojom.h"
#include "third_party/blink/public/mojom/plugins/plugin_registry.mojom.h"
#include "third_party/blink/public/public_buildflags.h"
#include "third_party/perfetto/include/perfetto/tracing/traced_proto.h"
#include "ui/accessibility/accessibility_switches.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/ui_base_switches.h"
#include "ui/display/display_switches.h"
#include "ui/gfx/switches.h"
#include "ui/gl/gl_switches.h"
#include "url/gurl.h"
#include "url/origin.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/child_process_binding_types.h"
#include "content/browser/font_unique_name_lookup/font_unique_name_lookup_service.h"
#include "media/audio/android/audio_manager_android.h"
#include "third_party/blink/public/mojom/android_font_lookup/android_font_lookup.mojom.h"
#endif

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
#include <sys/resource.h>

#include "components/services/font/public/mojom/font_service.mojom.h"  // nogncheck
#include "content/browser/child_thread_type_switcher_linux.h"
#include "content/browser/font_service.h"
#include "content/common/thread_type_switcher.mojom.h"
#include "third_party/blink/public/mojom/memory_usage_monitor_linux.mojom.h"  // nogncheck
#endif

#if BUILDFLAG(ENABLE_OOP_VIDEO_DECODER)
#include "content/public/browser/oop_video_decoder_factory.h"
#endif

#if BUILDFLAG(IS_APPLE) && !BUILDFLAG(IS_IOS_TVOS)
#include "content/browser/child_process_task_port_provider_mac.h"
#endif

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID)
#include "services/tracing/public/cpp/system_tracing_service.h"
#endif

#if !BUILDFLAG(IS_ANDROID)
#include "services/resource_coordinator/public/cpp/memory_instrumentation/os_metrics.h"
#endif

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC)
#include "content/browser/v8_snapshot_files.h"
#endif

#if BUILDFLAG(IS_WIN)
#include "base/win/scoped_com_initializer.h"
#include "base/win/windows_version.h"
#include "components/app_launch_prefetch/app_launch_prefetch.h"
#include "content/browser/renderer_host/dwrite_font_proxy_impl_win.h"
#include "content/public/common/font_cache_dispatcher_win.h"
#include "content/public/common/font_cache_win.mojom.h"
#include "ui/display/win/dpi.h"
#endif

#if BUILDFLAG(ENABLE_LIBRARY_CDMS) || BUILDFLAG(IS_WIN) || BUILDFLAG(IS_ANDROID)
#include "content/browser/media/key_system_support_impl.h"
#endif

#if BUILDFLAG(ENABLE_PLUGINS)
#include "content/browser/renderer_host/plugin_registry_impl.h"
#endif

#if BUILDFLAG(IS_OZONE)
#include "ui/ozone/public/ozone_switches.h"
#endif

#if BUILDFLAG(CLANG_PROFILING_INSIDE_SANDBOX)
#include "content/public/common/profiling_utils.h"
#endif

#if BUILDFLAG(IS_P2P_ENABLED)
#include "content/browser/renderer_host/p2p/socket_dispatcher_host.h"
#endif  // BUILDFLAG(IS_P2P_ENABLED)

#if BUILDFLAG(ENABLE_VRP_FLAGS) && !BUILDFLAG(IS_ANDROID)
#include "components/vrp_flags/vrp_flags.h"
#endif

// VLOG additional statements in Fuchsia release builds.
#if BUILDFLAG(IS_FUCHSIA)
#define MAYBEVLOG VLOG
#else
#define MAYBEVLOG DVLOG
#endif

namespace content {

// Killswitch for posting `FastShutdown()` from `Cleanup()` when only non-live
// `RenderFrameHost`s remain.
// TODO(crbug.com/595728446): Remove once this has baked sufficiently.
BASE_FEATURE(kPostFastShutdownForNonLiveRenderFrameHosts,
             base::FEATURE_ENABLED_BY_DEFAULT);

namespace {

using perfetto::protos::pbzero::ChromeTrackEvent;

// Stores the maximum number of renderer processes the content module can
// create. Only applies if it is set to a non-zero value.
size_t g_max_renderer_count_override = 0;

bool g_run_renderer_in_process = false;

RendererMainThreadFactoryFunction g_renderer_main_thread_factory = nullptr;

base::Thread* g_in_process_thread = nullptr;

RenderProcessHostFactory* g_render_process_host_factory_ = nullptr;
const char kSiteProcessMapKeyName[] = "content_site_process_map";

const void* const kProcessPerSiteUmaLoggedKey = &kProcessPerSiteUmaLoggedKey;
const void* const kSubframeProcessReuseOverLimitUmaLoggedKey =
    &kSubframeProcessReuseOverLimitUmaLoggedKey;

// Memory threshold for subframe process reuse, in bytes. A process may be
// reused for another subframe only if the process's memory footprint stays
// below this threshold. The default memory threshold is 512MB, for more details
// about how this was picked, see https://crbug.com/40259123 and
// https://crbug.com/4348963. Can be overridden in tests.
uint64_t g_subframe_process_reuse_memory_threshold = 512 * 1024 * 1024u;

// the global list of all renderer processes
base::IDMap<RenderProcessHost*, ChildProcessId>& GetAllHosts() {
  static base::NoDestructor<base::IDMap<RenderProcessHost*, ChildProcessId>>
      s_all_hosts;
  return *s_all_hosts;
}

// Returns the global list of RenderProcessHostCreationObserver objects. Uses
// std::list to ensure iterators remain valid if observers are created or
// removed during iteration.
std::list<RenderProcessHostCreationObserver*>& GetAllCreationObservers() {
  static base::NoDestructor<std::list<RenderProcessHostCreationObserver*>>
      s_all_creation_observers;
  return *s_all_creation_observers;
}

// Returns |host|'s PID if the process is valid and "no-process" otherwise.
std::string GetRendererPidAsString(RenderProcessHost* host) {
  if (host->GetProcess().IsValid()) {
    return base::NumberToString(host->GetProcess().Pid());
  }

  return "no-process";
}

std::ostream& operator<<(std::ostream& o,
                         const SiteInstanceProcessAssignment& assignment) {
  switch (assignment) {
    case SiteInstanceProcessAssignment::UNKNOWN:
      return o << "No renderer process has been assigned to the SiteInstance "
                  "yet.";
    case SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS:
      return o << "Reused some pre-existing process.";
    case SiteInstanceProcessAssignment::USED_SPARE_PROCESS:
      return o << "Used an existing spare process.";
    case SiteInstanceProcessAssignment::CREATED_NEW_PROCESS:
      return o << "No renderer could be reused, so a new one was created for "
                  "the SiteInstance.";
  }
}

// Map of site to process, to ensure we only have one RenderProcessHost per
// site in process-per-site mode.  Each map is specific to a BrowserContext.
class SiteProcessMap : public base::SupportsUserData::Data {
 public:
  typedef std::map<SiteInfo, raw_ptr<RenderProcessHost>> SiteToProcessMap;
  SiteProcessMap() = default;

  void RegisterProcess(const SiteInfo& site_info, RenderProcessHost* process) {
    // There could already exist a site to process mapping due to races between
    // two WebContents with blank SiteInstances. If that occurs, keeping the
    // existing entry and not overwriting it is a predictable behavior that is
    // safe.
    auto i = map_.find(site_info);
    if (i == map_.end())
      map_[site_info] = process;
  }

  RenderProcessHost* FindProcess(const SiteInfo& site_info) {
    return base::FindPtrOrNull(map_, site_info);
  }

  void RemoveProcess(RenderProcessHost* host) {
    // Find all instances of this process in the map, then separately remove
    // them.
    std::set<SiteInfo> site_info_set;
    for (SiteToProcessMap::const_iterator i = map_.begin(); i != map_.end();
         ++i) {
      if (i->second == host)
        site_info_set.insert(i->first);
    }
    for (const auto& i : site_info_set) {
      auto iter = map_.find(i);
      if (iter != map_.end()) {
        CHECK_EQ(iter->second, host, base::NotFatalUntil::M152);
        map_.erase(iter);
      }
    }
  }

 private:
  SiteToProcessMap map_;
};

// Find the SiteProcessMap specific to the given context.
SiteProcessMap* GetSiteProcessMapForBrowserContext(BrowserContext* context) {
  CHECK(context, base::NotFatalUntil::M152);
  SiteProcessMap* existing_map = static_cast<SiteProcessMap*>(
      context->GetUserData(kSiteProcessMapKeyName));
  if (existing_map)
    return existing_map;

  auto new_map = std::make_unique<SiteProcessMap>();
  auto* new_map_ptr = new_map.get();
  context->SetUserData(kSiteProcessMapKeyName, std::move(new_map));
  return new_map_ptr;
}

class RenderProcessHostIsReadyObserver : public RenderProcessHostObserver {
 public:
  RenderProcessHostIsReadyObserver(RenderProcessHost* render_process_host,
                                   base::OnceClosure task)
      : render_process_host_(render_process_host), task_(std::move(task)) {
    render_process_host_->AddObserver(this);
    if (render_process_host_->IsReady())
      PostTask();
  }

  ~RenderProcessHostIsReadyObserver() override {
    render_process_host_->RemoveObserver(this);
  }

  RenderProcessHostIsReadyObserver(
      const RenderProcessHostIsReadyObserver& other) = delete;
  RenderProcessHostIsReadyObserver& operator=(
      const RenderProcessHostIsReadyObserver& other) = delete;

  void RenderProcessReady(RenderProcessHost* host) override { PostTask(); }

  void RenderProcessHostDestroyed(RenderProcessHost* host) override {
    delete this;
  }

 private:
  void PostTask() {
    GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindOnce(&RenderProcessHostIsReadyObserver::CallTask,
                                  weak_factory_.GetWeakPtr()));
  }

  void CallTask() {
    CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
    // Destroy `this` before running `task_` so that if `task_` synchronously
    // triggers `RenderProcessHostDestroyed()`, this observer is already
    // unregistered and won't be deleted a second time.
    const bool is_ready = render_process_host_->IsReady();
    base::OnceClosure task = std::move(task_);
    delete this;

    if (is_ready) {
      std::move(task).Run();
    }
  }

  raw_ptr<RenderProcessHost> render_process_host_;
  base::OnceClosure task_;
  base::WeakPtrFactory<RenderProcessHostIsReadyObserver> weak_factory_{this};
};

// Context in which process reuse eligibility is being checked.
enum class ProcessReuseContext {
  // Evaluated during actual process allocation/reuse for navigation.
  kProcessAllocation,
  // Evaluated during warm process queries (e.g., checking if a warm process
  // exists for SiteInstance swap decisions) where side-effects like UMA logging
  // should be avoided.
  kWarmProcessQuery,
};

bool HasEnoughMemoryForAnotherMainFrame(RenderProcessHost* host,
                                        size_t main_frame_count,
                                        ProcessReuseContext context) {
  // Grab the current memory footprint and determine if we can fit the size
  // of another main frame into the memory space that is set as an upper limit.
  //
  // A few definitions:
  // PMF - the private memory footprint of the memory allocated by the
  //       process excluding any shared memory segments.
  // size_per_top_level_frame - the estimated size of each top level frame,
  //       assuming each top level frame is around the same size. This
  //       is calculated by dividing the PMF by the number of top level frames
  //       in the process. This algorithm treats any OOPIFs being equally
  //       divided amongst the number of top level frames as it is difficult to
  //       determine the cost of individual frames. This could be incorrect but
  //       is an overestimation on the size of a top level frame which should
  //       bias the algorithm to be more conservative.
  // frame_size_factor - A multiple of how much space should be available for
  //       allowing the top level main frame into the process. For example if
  //       the expected size of a top level frame was 100K, and the factor was
  //       1.5, the process must have 150K left in its allocation limit.
  // estimated_size - The expected size of the new frame. This value is
  //       calculated by multiplying the size_per_top_level_frame by the
  //       frame_size_factor.
  // process_memory_limit - The upper process memory limit that we wish to keep.
  //       We should try to keep the private memory less than this value.
  //
  // The algorithm:
  //    Has Enough Room = (PMF + estimated_size) < process_memory_limit
  uint64_t private_memory_footprint = host->GetPrivateMemoryFootprint();

  // Zero indicates we didn't obtain a PMF so we should just deny it, because
  // we cannot estimate the size of other frames currently assigned to a process
  // (e.g., after a crash).
  if (private_memory_footprint == 0) {
    return false;
  }
  uint64_t size_per_top_level_frame =
      private_memory_footprint /
      std::max(main_frame_count, static_cast<size_t>(1));
  uint64_t process_memory_limit = base::saturated_cast<uint64_t>(
      features::kProcessPerSiteMainFrameTotalMemoryLimit.Get());

  double frame_size_factor =
      features::kProcessPerSiteMainFrameSiteScalingFactor.Get();
  // Check that we have a factor of at least 1.
  if (frame_size_factor < 1.0f) {
    frame_size_factor = 1.0f;
  }

  // estimated_size = PMF + (size_per_top_level_frame * factor)
  base::ClampedNumeric<uint64_t> estimated_size = size_per_top_level_frame;
  estimated_size *= frame_size_factor;
  estimated_size += private_memory_footprint;

  if (estimated_size < process_memory_limit) {
    return true;
  }

  // Only log the histogram once per RenderProcessHost during actual allocation.
  // Speculative queries should not trigger UMA side-effects.
  if (context == ProcessReuseContext::kProcessAllocation &&
      !host->GetUserData(kProcessPerSiteUmaLoggedKey)) {
    base::UmaHistogramCounts1000(
        "BrowserRenderProcessHost.ProcessPerSiteMainFrameLimit",
        main_frame_count);
    host->SetUserData(kProcessPerSiteUmaLoggedKey,
                      std::make_unique<base::SupportsUserData::Data>());
  }
  return false;
}

bool IsBelowReuseResourceThresholds(RenderProcessHost* host,
                                    ProcessReusePolicy process_reuse_policy,
                                    ProcessReuseContext context) {
  if (process_reuse_policy !=
          ProcessReusePolicy::
              kReusePendingOrCommittedSiteWithMainFrameThreshold &&
      process_reuse_policy !=
          ProcessReusePolicy::kReusePendingOrCommittedSiteSubframe) {
    return true;
  }

  size_t main_frame_count = 0;
  size_t total_frame_count = 0;
  bool devtools_attached = false;
  host->ForEachRenderFrameHost(
      [&main_frame_count, &total_frame_count,
       &devtools_attached](RenderFrameHost* render_frame_host) {
        ++total_frame_count;
        auto* rfh_impl = static_cast<RenderFrameHostImpl*>(render_frame_host);
        if (rfh_impl->IsOutermostMainFrame()) {
          ++main_frame_count;
        }

        if (auto* agent_host = RenderFrameDevToolsAgentHost::GetFor(rfh_impl);
            agent_host && agent_host->IsAttached()) {
          devtools_attached = true;
        }
      });

  if (process_reuse_policy ==
      ProcessReusePolicy::kReusePendingOrCommittedSiteWithMainFrameThreshold) {
    // If a threshold is specified, don't reuse `host` if it already hosts more
    // main frames (including BFCached and prerendered) than the threshold.
    size_t main_frame_threshold = base::checked_cast<size_t>(
        features::kProcessPerSiteMainFrameThreshold.Get());
    if (main_frame_count >= main_frame_threshold) {
      return false;
    }

    // Don't reuse `host` if DevTools is attached to any frame in that process
    // since DevTools doesn't work well when a renderer has multiple main
    // frames.
    // TODO(crbug.com/40269649): This is just a heuristic and won't work if
    // DevTools is attached later, and hence this should be eventually removed
    // and fixed properly in the renderer process.
    if (devtools_attached) {
      return false;
    }

    return HasEnoughMemoryForAnotherMainFrame(host, main_frame_count, context);
  }

  CHECK_EQ(process_reuse_policy,
           ProcessReusePolicy::kReusePendingOrCommittedSiteSubframe,
           base::NotFatalUntil::M152);

  // For subframe process reuse, simply check if the `host` has already exceeded
  // the memory threshold to decide whether it should be reused for a new
  // subframe. This simple heuristic should suffice if the memory threshold is
  // already set conservatively (below the threshold that would actually lead to
  // OOMs), and avoids the complexity of trying to estimate the size of each
  // main frame and subframe in the process, how many extra same-site frames
  // would be necessarily added to `host` later if the current frame were
  // allowed to reuse it (e.g., as its subframes), etc.
  if (host->GetPrivateMemoryFootprint() <
      g_subframe_process_reuse_memory_threshold) {
    return true;
  }

  // Record the total number of frames at the time the subframe memory threshold
  // is exceeded. A process may enter and exit this condition multiple times,
  // so to avoid over-recording only record this the first time the threshold
  // is exceeded.
  if (!host->GetUserData(kSubframeProcessReuseOverLimitUmaLoggedKey)) {
    base::UmaHistogramCounts1000(
        "BrowserRenderProcessHost.SubframeProcessReuseThreshold."
        "TotalFrames",
        total_frame_count);
    host->SetUserData(kSubframeProcessReuseOverLimitUmaLoggedKey,
                      std::make_unique<base::SupportsUserData::Data>());
  }

  return false;
}

// The following class is used to track the sites each RenderProcessHost is
// hosting frames for and expecting navigations to. There are two of them per
// BrowserContext: one for frames and one for navigations.
//
// For each site, the SiteProcessCountTracker keeps a map of counts per
// RenderProcessHost, which represents the number of frames/navigations
// for this site that are associated with the RenderProcessHost. This allows to
// quickly lookup a list of RenderProcessHost that can be used by a particular
// SiteInstance. On the other hand, it does not allow to quickly lookup which
// sites are hosted by a RenderProcessHost. This class is meant to help reusing
// RenderProcessHosts among SiteInstances, not to perform security checks for a
// RenderProcessHost.
const void* const kCommittedSiteProcessCountTrackerKey =
    "CommittedSiteProcessCountTrackerKey";
const void* const kPendingSiteProcessCountTrackerKey =
    "PendingSiteProcessCountTrackerKey";
const void* const kDelayedShutdownSiteProcessCountTrackerKey =
    "DelayedShutdownSiteProcessCountTrackerKey";

// This tracker is used to implement empty process reuse for performance. By
// tracking processes that have become empty (no frames attached), we can avoid
// the overhead of creating new processes when a new SiteInstance needs a
// renderer.
//
// New processes are explicitly not added to this tracker upon initial creation
// when they are empty. This tracker is specifically for processes that have
// been used, have become empty (lost all frames), and are then eligible for
// reuse.
//
// TODO:(crbug.com/396105965): Unify DelayedShutdownSiteProcessCountTracker and
// EmptySiteProcessCountTracker. It's worth noting that the
// DelayedShutdownSiteProcessCountTracker similarly tracks processes that have
// become empty. However, it specifically manages empty processes for subframes,
// to support delayed shutdown scenarios. The reason for not unifying these two
// trackers immediately is to first evaluate the effectiveness of this empty
// process reuse experiment. Unification can be considered later if the
// experiment proves to be beneficial.
const void* const kEmptySiteProcessCountTrackerKey =
    "EmptySiteProcessCountTrackerKey";

// Returns true if empty renderer process reuse is allowed on the current
// platform.
//
// This feature, controlled by the kTrackEmptyRendererProcessesForReuse feature
// flag, enables the browser to track and reuse free and empty renderer
// processes to optimize process creation and navigation performance.
bool IsEmptyRendererProcessesReuseAllowed() {
  // In single-process mode (run_renderer_in_process()), there's no separate
  // renderer process to track for reuse. This logic is therefore skipped
  // to prevent issues and because reuse is not applicable.
  if (RenderProcessHost::run_renderer_in_process()) {
    return false;
  }
  return base::FeatureList::IsEnabled(
      features::kTrackEmptyRendererProcessesForReuse);
}

class SiteProcessCountTracker : public base::SupportsUserData::Data,
                                public RenderProcessHostObserver {
 public:
  SiteProcessCountTracker() = default;
  ~SiteProcessCountTracker() override { DCHECK(map_.empty()); }
  static SiteProcessCountTracker* GetInstance(BrowserContext* browser_context,
                                              const void* const tracker_key) {
    SiteProcessCountTracker* tracker = static_cast<SiteProcessCountTracker*>(
        browser_context->GetUserData(tracker_key));
    if (!tracker) {
      tracker = new SiteProcessCountTracker();
      browser_context->SetUserData(tracker_key, base::WrapUnique(tracker));
    }
    return tracker;
  }

  void IncrementSiteProcessCount(const SiteInfo& site_info,
                                 ChildProcessId render_process_host_id) {
    ChildProcessIdCountMap& counts_per_process = map_[site_info];
    ++counts_per_process[render_process_host_id];

#ifndef NDEBUG
    // In debug builds, observe the RenderProcessHost destruction, to check
    // that it is properly removed from the map.
    RenderProcessHost* host = RenderProcessHost::FromID(render_process_host_id);
    if (!HasProcess(host))
      host->AddObserver(this);
#endif
  }

  void DecrementSiteProcessCount(const SiteInfo& site_info,
                                 ChildProcessId render_process_host_id) {
    auto result = map_.find(site_info);
    CHECK(result != map_.end());
    ChildProcessIdCountMap& counts_per_process = result->second;

    --counts_per_process[render_process_host_id];
    CHECK_GE(counts_per_process[render_process_host_id], 0,
             base::NotFatalUntil::M152);

    if (counts_per_process[render_process_host_id] == 0)
      counts_per_process.erase(render_process_host_id);

    if (counts_per_process.empty())
      map_.erase(site_info);
  }

  void FindRenderProcessesForSiteInstance(
      SiteInstanceImpl* site_instance,
      ProcessReusePolicy process_reuse_policy,
      std::vector<RenderProcessHost*>* foreground_processes,
      std::vector<RenderProcessHost*>* background_processes) {
    auto result = map_.find(site_instance->GetSiteInfo());
    if (result == map_.end())
      return;

    ChildProcessIdCountMap& counts_per_process = result->second;
    foreground_processes->reserve(counts_per_process.size());
    background_processes->reserve(counts_per_process.size());
    for (auto iter : counts_per_process) {
      auto* host = RenderProcessHost::FromID(iter.first);
      if (!host) {
        // TODO(clamy): This shouldn't happen but we are getting reports from
        // the field that this is happening. We need to figure out why some
        // RenderProcessHosts are not taken out of the map when they're
        // destroyed.
        NOTREACHED();
      }

      if (!IsEligibleForProcessReuse(host, site_instance->GetIsolationContext(),
                                     site_instance->GetSiteInfo(),
                                     process_reuse_policy,
                                     ProcessReuseContext::kProcessAllocation)) {
        continue;
      }

      if (host->VisibleClientCount())
        foreground_processes->push_back(host);
      else
        background_processes->push_back(host);
    }

    // At this point, both foreground_processes and background_processes contain
    // eligible hosts in an arbitrary order. There are no duplicates in either
    // vector, because they are subsets of the keys of counts_per_process, which
    // is a map.
  }

  // Returns true if this tracker maps `site_info` to at least one process
  // locked to `site_info` and eligible for reuse.
  bool HasReusableLockedProcess(const IsolationContext& isolation_context,
                                const SiteInfo& site_info,
                                ProcessReusePolicy process_reuse_policy) const {
    auto result = map_.find(site_info);
    if (result == map_.end()) {
      return false;
    }

    for (const auto& [process_id, count] : result->second) {
      RenderProcessHost* host = RenderProcessHost::FromID(process_id);
      if (IsLockedProcessEligibleForReuse(host, isolation_context, site_info,
                                          process_reuse_policy)) {
        return true;
      }
    }
    return false;
  }

  static bool IsLockedProcessEligibleForReuse(
      RenderProcessHost* host,
      const IsolationContext& isolation_context,
      const SiteInfo& site_info,
      ProcessReusePolicy process_reuse_policy) {
    return host && host->GetProcessLock().IsLockedToSite() &&
           host->GetProcessLock() == ProcessLock::FromSiteInfo(site_info) &&
           IsEligibleForProcessReuse(host, isolation_context, site_info,
                                     process_reuse_policy,
                                     ProcessReuseContext::kWarmProcessQuery);
  }

  // Check whether |host| is associated with at least one URL for which
  // SiteInstance does not assign site URLs.  This is used to disqualify |host|
  // from being reused if it has pending navigations to such URLs.
  bool ContainsNonReusableSiteForHost(RenderProcessHost* host) {
    for (auto iter : map_) {
      // If SiteInstance doesn't assign a site URL for the current entry, check
      // whether |host| is on the list of processes the entry is associated
      // with.  Skip entries for about:blank, which is allowed anywhere.  Note
      // that about:blank could have an initiator origin, and a process with
      // such a pending navigation wouldn't be safe to reuse, but in that case
      // the site URL would reflect the initiator origin and wouldn't match
      // about:blank.
      //
      // TODO(alexmos): ShouldAssignSiteForURL() expects a full URL, whereas we
      // only have a site URL here.  For now, this mismatch is ok since
      // ShouldAssignSiteForURL() only cares about schemes in practice, but
      // this should be cleaned up.
      //
      // TODO(alexmos): Additionally, site URLs will never match the full
      // "about:blank" URL which has no host; a site URL could only be
      // "about:" in that case.  This looks like a bug that needs to be fixed!
      if (!SiteInstance::ShouldAssignSiteForURL(iter.first.site_url()) &&
          !iter.first.site_url().IsAboutBlank() &&
          iter.second.contains(host->GetID())) {
        return true;
      }
    }
    return false;
  }

  // Removes |render_process_host_id| from all sites in |map_|.
  void ClearProcessForAllSites(ChildProcessId render_process_host_id) {
    for (auto iter = map_.begin(); iter != map_.end();) {
      ChildProcessIdCountMap& counts_per_process = iter->second;
      counts_per_process.erase(render_process_host_id);
      // If the site is mapped to no more processes, remove it.
      iter = counts_per_process.empty() ? map_.erase(iter) : ++iter;
    }
  }

  // Returns a string containing formatted data from
  // GetHostIdToSiteMapForDebugging().
  std::string GetDebugString() const {
    HostIdToSiteMap rph_to_sites_map = GetHostIdToSiteMapForDebugging();
    std::string output;

    for (auto host_info : rph_to_sites_map) {
      RenderProcessHost* host = GetAllHosts().Lookup(host_info.first);
      CHECK(host, base::NotFatalUntil::M152);

      bool is_locked_to_site = host->GetProcessLock().IsLockedToSite();
      output += base::StringPrintf("\tProcess Host ID %d (PID %s, %s):\n",
                                   host_info.first.GetUnsafeValue(),
                                   GetRendererPidAsString(host).c_str(),
                                   is_locked_to_site ? "locked" : "not locked");

      for (auto site_string : host_info.second) {
        output += base::StringPrintf("\t\t%s\n", site_string.c_str());
      }
    }

    return output;
  }

  // Returns true if |site_info| is present in |map_| and has
  // |render_process_host_id| in its map of processes that it is hosted by.
  bool Contains(const SiteInfo& site_info,
                ChildProcessId render_process_host_id) const {
    auto site_info_found = map_.find(site_info);
    if (site_info_found == map_.end())
      return false;
    const auto& counts_per_process = site_info_found->second;
    return counts_per_process.find(render_process_host_id) !=
           counts_per_process.end();
  }

  // Returns true if |render_process_host_id| is present for any site in |map_|.
  bool ContainsHost(ChildProcessId render_process_host_id) {
    for (auto iter : map_) {
      const auto& counts_per_process = iter.second;
      if (counts_per_process.find(render_process_host_id) !=
          counts_per_process.end()) {
        return true;
      }
    }
    return false;
  }

 private:
  using Count = int;
  using HostIdToSiteMap =
      base::flat_map<ChildProcessId, std::vector<std::string>>;
  using ChildProcessIdCountMap = std::map<ChildProcessId, Count>;

  static bool IsEligibleForProcessReuse(
      RenderProcessHost* host,
      const IsolationContext& isolation_context,
      const SiteInfo& site_info,
      ProcessReusePolicy process_reuse_policy,
      ProcessReuseContext context) {
    // It's possible that |host| has become unsuitable for hosting
    // |site_info|, for example if it was reused by a navigation to a
    // different site, and |site_info| requires a dedicated process. Do
    // not allow such hosts to be reused. See https://crbug.com/780661.
    if (!RenderProcessHostImpl::MayReuseAndIsSuitable(host, isolation_context,
                                                      site_info)) {
      return false;
    }

    // Don't reuse processes that have high resource usage already.
    if (!IsBelowReuseResourceThresholds(host, process_reuse_policy, context)) {
      return false;
    }

    if (process_reuse_policy ==
        ProcessReusePolicy::kReusePrerenderingProcessForMainFrame) {
      if (!host->IsOnlyHostingPrerenderedFramesOrEmpty()) {
        return false;
      }
      if (base::FeatureList::IsEnabled(
              features::kPreferWarmRendererProcessAvoidPrewarmContention)) {
        // Once a navigation commits (`DidCommitNavigation`), the process moves
        // from `kPendingSiteProcessCountTrackerKey` into
        // `kCommittedSiteProcessCountTrackerKey`, while the page continues
        // parsing HTML, running scripts, and loading subresources until
        // `DidStopLoading()`. `HasLoadingFrames()` filters out processes in
        // `kCommittedSiteProcessCountTrackerKey` during this post-commit
        // loading phase.
        if (!host->IsReady() || host->HasLoadingFrames()) {
          return false;
        }
      }
    }

    return true;
  }

  // Creates a new mapping of the ProcessID to sites and their count based on
  // the current map_.
  HostIdToSiteMap GetHostIdToSiteMapForDebugging() const {
    HostIdToSiteMap rph_to_sites_map;

    // There may be process hosts without sites. To ensure all process hosts are
    // represented, start by adding entries for all hosts.
    rph_to_sites_map.reserve(RenderProcessHostImpl::GetCount());
    for (auto iter(RenderProcessHost::AllHostsIterator()); !iter.IsAtEnd();
         iter.Advance()) {
      rph_to_sites_map[iter.GetCurrentValue()->GetID()];
    }

    for (auto iter : map_) {
      std::string site = iter.first.GetDebugString();
      ChildProcessIdCountMap& counts_per_process = iter.second;
      for (auto iter_process : counts_per_process) {
        ChildProcessId id = iter_process.first;
        Count count = iter_process.second;

        rph_to_sites_map[id].push_back(
            base::StringPrintf("%s -- count: %d", site.c_str(), count));
      }
    }

    return rph_to_sites_map;
  }

  void RenderProcessHostDestroyed(RenderProcessHost* host) override {
#ifndef NDEBUG
    host->RemoveObserver(this);
    CHECK(!HasProcess(host), base::NotFatalUntil::M152);
#endif
  }

#ifndef NDEBUG
  // Used in debug builds to ensure that RenderProcessHosts don't persist in the
  // map after they've been destroyed.
  bool HasProcess(RenderProcessHost* process) {
    for (auto iter : map_) {
      ChildProcessIdCountMap& counts_per_process = iter.second;
      for (auto iter_process : counts_per_process) {
        if (iter_process.first == process->GetID()) {
          return true;
        }
      }
    }
    return false;
  }
#endif

  using CountPerProcessPerSiteMap = std::map<SiteInfo, ChildProcessIdCountMap>;
  CountPerProcessPerSiteMap map_;
};

// `kPendingSiteProcessCountTrackerKey` tracks uncommitted `NavigationRequest`s
// before `DidCommitNavigation` (cleared in `~NavigationRequest() ->
// ResetExpectedProcess()`). When
// `kPreferWarmRendererProcessAvoidPrewarmContention` is enabled for
// `kReusePrerenderingProcessForMainFrame`, skip pending navigations because
// they have not finished loading; `IsEligibleForProcessReuse()` additionally
// checks `HasLoadingFrames()` for committed processes that have not yet reached
// `DidStopLoading()`.
bool ShouldIncludePendingProcessTracker(
    ProcessReusePolicy process_reuse_policy) {
  return process_reuse_policy !=
             ProcessReusePolicy::kReusePrerenderingProcessForMainFrame ||
         !base::FeatureList::IsEnabled(
             features::kPreferWarmRendererProcessAvoidPrewarmContention);
}

// Returns the trackers holding existing ("warm") processes that can be queried
// for site-based process reuse under `process_reuse_policy`.
std::vector<SiteProcessCountTracker*> GetWarmProcessTrackers(
    BrowserContext* browser_context,
    ProcessReusePolicy process_reuse_policy) {
  std::vector<SiteProcessCountTracker*> trackers;
  trackers.reserve(3);
  auto add_tracker = [&](const void* key) {
    if (auto* tracker = static_cast<SiteProcessCountTracker*>(
            browser_context->GetUserData(key))) {
      trackers.push_back(tracker);
    }
  };
  add_tracker(kCommittedSiteProcessCountTrackerKey);
  if (ShouldIncludePendingProcessTracker(process_reuse_policy)) {
    add_tracker(kPendingSiteProcessCountTrackerKey);
  }
  if (RenderProcessHostImpl::ShouldDelayProcessShutdown()) {
    add_tracker(kDelayedShutdownSiteProcessCountTrackerKey);
  }
  return trackers;
}

bool ShouldTrackProcessForSite(const SiteInfo& site_info) {
  return !site_info.site_url().is_empty();
}

bool ShouldFindReusableProcessHostForSite(const SiteInfo& site_info) {
  return !site_info.site_url().is_empty();
}

std::string GetCurrentHostMapDebugString(
    const SiteProcessCountTracker* tracker) {
  std::string output =
      base::StringPrintf("There are now %zu RenderProcessHosts.",
                         RenderProcessHostImpl::GetCount());
  if (tracker) {
    output += base::StringPrintf("\nThe mappings are:\n%s",
                                 tracker->GetDebugString().c_str());
  }

  return output;
}

const void* const kUnmatchedServiceWorkerProcessTrackerKey =
    "UnmatchedServiceWorkerProcessTrackerKey";

// This class tracks 'unmatched' service worker processes. When a service worker
// is started after a navigation to the site, SiteProcessCountTracker that is
// implemented above is used to find the matching renderer process which is used
// for the navigation. But a service worker may be started before a navigation
// (ex: Push notification -> show the page of the notification).
// This class tracks processes with 'unmatched' service workers until the
// processes are reused for a navigation to a matching site. After a single
// matching navigation is put into the process, all service workers for that
// site in that process are considered 'matched.'
class UnmatchedServiceWorkerProcessTracker
    : public base::SupportsUserData::Data,
      public RenderProcessHostObserver {
 public:
  // Registers |render_process_host| as having an unmatched service worker for
  // |site_instance|.
  static void Register(RenderProcessHost* render_process_host,
                       SiteInstanceImpl* site_instance) {
    BrowserContext* browser_context = site_instance->GetBrowserContext();
    CHECK(!site_instance->GetSiteInfo().site_url().is_empty(),
          base::NotFatalUntil::M152);
    if (!ShouldTrackProcessForSite(site_instance->GetSiteInfo()))
      return;

    UnmatchedServiceWorkerProcessTracker* tracker =
        static_cast<UnmatchedServiceWorkerProcessTracker*>(
            browser_context->GetUserData(
                kUnmatchedServiceWorkerProcessTrackerKey));
    if (!tracker) {
      tracker = new UnmatchedServiceWorkerProcessTracker();
      browser_context->SetUserData(kUnmatchedServiceWorkerProcessTrackerKey,
                                   base::WrapUnique(tracker));
    }
    tracker->RegisterProcessForSite(render_process_host, site_instance);
  }

  // Find a process with an unmatched service worker for |site_instance| and
  // removes the process from the tracker if it exists.
  static RenderProcessHost* MatchWithSite(SiteInstanceImpl* site_instance) {
    BrowserContext* browser_context = site_instance->GetBrowserContext();
    if (!ShouldFindReusableProcessHostForSite(site_instance->GetSiteInfo()))
      return nullptr;

    UnmatchedServiceWorkerProcessTracker* tracker =
        static_cast<UnmatchedServiceWorkerProcessTracker*>(
            browser_context->GetUserData(
                kUnmatchedServiceWorkerProcessTrackerKey));
    if (!tracker)
      return nullptr;
    return tracker->TakeFreshestProcessForSite(site_instance);
  }

  UnmatchedServiceWorkerProcessTracker() = default;

  ~UnmatchedServiceWorkerProcessTracker() override {
    CHECK(site_process_set_.empty(), base::NotFatalUntil::M152);
  }

  // Implementation of RenderProcessHostObserver.
  void RenderProcessHostDestroyed(RenderProcessHost* host) override {
    CHECK(HasProcess(host), base::NotFatalUntil::M152);
    ChildProcessId process_id = host->GetID();
    for (auto it = site_process_set_.begin(); it != site_process_set_.end();) {
      if (it->second == process_id) {
        it = site_process_set_.erase(it);
      } else {
        ++it;
      }
    }
    host->RemoveObserver(this);
  }

 private:
  using SiteProcessIDPair = std::pair<SiteInfo, ChildProcessId>;
  using SiteProcessIDPairSet = std::set<SiteProcessIDPair>;

  void RegisterProcessForSite(RenderProcessHost* host,
                              SiteInstanceImpl* site_instance) {
    if (!HasProcess(host))
      host->AddObserver(this);

    site_process_set_.insert(
        SiteProcessIDPair(site_instance->GetSiteInfo(), host->GetID()));
  }

  RenderProcessHost* TakeFreshestProcessForSite(
      SiteInstanceImpl* site_instance) {
    std::optional<SiteProcessIDPair> site_process_pair =
        FindFreshestProcessForSite(site_instance);

    if (!site_process_pair)
      return nullptr;

    RenderProcessHost* host =
        RenderProcessHost::FromID(site_process_pair->second);

    if (!host)
      return nullptr;

    // It's possible that |host| is currently unsuitable for hosting
    // |site_instance|, for example if it was used for a ServiceWorker for a
    // nonexistent extension URL.  See https://crbug.com/782349 and
    // https://crbug.com/780661.
    if (!RenderProcessHostImpl::MayReuseAndIsSuitable(host, site_instance))
      return nullptr;

    site_process_set_.erase(site_process_pair.value());
    if (!HasProcess(host))
      host->RemoveObserver(this);
    return host;
  }

  std::optional<SiteProcessIDPair> FindFreshestProcessForSite(
      SiteInstanceImpl* site_instance) const {
    const auto reversed_site_process_set =
        std::views::reverse(site_process_set_);
    if (site_instance->IsDefaultSiteInstance()) {
      // See if we can find an entry that maps to a site associated with the
      // default SiteInstance. This allows the default SiteInstance to reuse a
      // service worker process for any site that has been associated with it.
      for (const auto& site_process_pair : reversed_site_process_set) {
        if (site_instance->IsSiteInDefaultSiteInstance(
                site_process_pair.first.site_url()))
          return site_process_pair;
      }
    } else {
      for (const auto& site_process_pair : reversed_site_process_set) {
        if (site_process_pair.first == site_instance->GetSiteInfo())
          return site_process_pair;
      }
    }
    return std::nullopt;
  }

  // Returns true if this tracker contains the process ID |host->GetID()|.
  bool HasProcess(RenderProcessHost* host) const {
    ChildProcessId process_id = host->GetID();
    for (const auto& site_process_id : site_process_set_) {
      if (site_process_id.second == process_id)
        return true;
    }
    return false;
  }

  // Use std::set because duplicates don't need to be tracked separately (eg.,
  // service workers for the same site in the same process). It is sorted in the
  // order of insertion.
  SiteProcessIDPairSet site_process_set_;
};

void CopyFeatureSwitch(const base::CommandLine& src,
                       base::CommandLine* dest,
                       const char* switch_name) {
  std::vector<std::string> features = FeaturesFromSwitch(src, switch_name);
  if (!features.empty())
    dest->AppendSwitchASCII(switch_name, base::JoinString(features, ","));
}

RenderProcessHostImpl::DomStorageBinder& GetDomStorageBinder() {
  static base::NoDestructor<RenderProcessHostImpl::DomStorageBinder> binder;
  return *binder;
}

#if !BUILDFLAG(IS_ANDROID)
static constexpr size_t kUnknownPlatformProcessLimit = 0;

// Returns the process limit from the system. Use |kUnknownPlatformProcessLimit|
// to indicate failure and std::numeric_limits<size_t>::max() to indicate
// unlimited.
size_t GetPlatformProcessLimit() {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  struct rlimit limit;
  if (getrlimit(RLIMIT_NPROC, &limit) != 0)
    return kUnknownPlatformProcessLimit;

  if (limit.rlim_cur == RLIM_INFINITY)
    return std::numeric_limits<size_t>::max();
  return base::saturated_cast<size_t>(limit.rlim_cur);
#else
  // TODO(crbug.com/40671068): Implement on other platforms.
  return kUnknownPlatformProcessLimit;
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
}
#endif  // !BUILDFLAG(IS_ANDROID)

RenderProcessHostImpl::BadMojoMessageCallbackForTesting&
GetBadMojoMessageCallbackForTesting() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  static base::NoDestructor<
      RenderProcessHostImpl::BadMojoMessageCallbackForTesting>
      s_callback;
  return *s_callback;
}

void InvokeBadMojoMessageCallbackForTesting(  // IN-TEST
    ChildProcessId render_process_id,
    const std::string& error) {
  if (!BrowserThread::CurrentlyOn(BrowserThread::UI)) {
    GetUIThreadTaskRunner({})->PostTask(
        FROM_HERE, base::BindOnce(&InvokeBadMojoMessageCallbackForTesting,
                                  render_process_id, error));
    return;
  }

  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  RenderProcessHostImpl::BadMojoMessageCallbackForTesting& callback =
      GetBadMojoMessageCallbackForTesting();
  if (!callback.is_null())
    callback.Run(render_process_id, error);
}

void LogDelayReasonForFastShutdown(
    const RenderProcessHostImpl::DelayShutdownReason& reason) {
  UMA_HISTOGRAM_ENUMERATION(
      "BrowserRenderProcessHost.FastShutdownIfPossible.DelayReason", reason);
}

#if BUILDFLAG(ENABLE_OOP_VIDEO_DECODER)
RenderProcessHostImpl::VideoDecoderFactoryCreationCB&
GetVideoDecoderFactoryCreationCB() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  static base::NoDestructor<
      RenderProcessHostImpl::VideoDecoderFactoryCreationCB>
      s_callback;
  return *s_callback;
}

RenderProcessHostImpl::VideoDecoderEventCB& GetVideoDecoderEventCB() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  static base::NoDestructor<RenderProcessHostImpl::VideoDecoderEventCB>
      s_callback;
  return *s_callback;
}

void InvokeVideoDecoderEventCB(RenderProcessHostImpl::VideoDecoderEvent event) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  RenderProcessHostImpl::VideoDecoderEventCB& callback =
      GetVideoDecoderEventCB();
  if (!callback.is_null()) {
    callback.Run(event);
  }
}
#endif  // BUILDFLAG(ENABLE_OOP_VIDEO_DECODER)

#if !BUILDFLAG(IS_ANDROID)
// Enables kUserVisible process priority. Otherwise when feature is disabled,
// Priority::kUserVisible has same behavior as Priority::kUserBlocking.
BASE_FEATURE(kUserVisibleProcessPriority, base::FEATURE_DISABLED_BY_DEFAULT);
#endif

// Please keep in sync with "RenderProcessHostBlockedURLReason" in
// tools/metrics/histograms/metadata/browser/enums.xml. These values are
// persisted to logs. Entries should not be renumbered and numeric values should
// never be reused.
enum class BlockedURLReason {
  kInvalidURL = 0,
  kFailedCanRequestURLCheck = 1,

  kMaxValue = kFailedCanRequestURLCheck
};

// Helper to evaluate whether `host` is an unused RenderProcessHost, and whether
// it's allowed to be reused by a WebUI navigation in a BrowsingContextGroup
// represented by `isolation_context`.
bool IsUnusedAndTiedToBrowsingInstance(
    RenderProcessHost* host,
    const IsolationContext& isolation_context) {
  if (!host->IsUnused()) {
    return false;
  }

  // Ideally, we want an unused RenderProcessHost created for one frame to be
  // reused only for subsequent navigations in the same frame.  A navigation in
  // one unrelated window shouldn't be able to grab a second window's unused
  // process, since that would likely lead to a process swap for a navigation in
  // that second window.
  //
  // There is not enough context to make this decision per-WebContents, but we
  // approximate it by comparing the target BrowsingInstance to
  // BrowsingInstances for `host`'s RenderFrameHosts.  For cases where the
  // initial RenderFrameHost is reused for a subsequent navigation, there will
  // be a match, since that navigation will stay in the same (unassigned)
  // SiteInstance.  For cases where a navigation is looking for processes to
  // reuse from unrelated windows (such as when over the process limit), this
  // will disqualify any initial processes in unrelated windows.
  //
  // This check is important for WebUIs that share a process lock host (see
  // `WebUIConfig::process_lock_host()`), which should only reuse existing
  // processes with the same lock, not an unused process from an unrelated blank
  // tab.
  bool stays_in_existing_browsing_instance = false;
  host->ForEachRenderFrameHost([&stays_in_existing_browsing_instance,
                                &isolation_context](RenderFrameHost* rfh) {
    if (isolation_context.browsing_instance_id() ==
        rfh->GetSiteInstance()->GetBrowsingInstanceId()) {
      stays_in_existing_browsing_instance = true;
    }
  });
  return stays_in_existing_browsing_instance;
}

// Returns true if `keep_alive_ref_count_` is allowed to be > 0.
// When both of the features are enabled, fetch keepalive requests are expected
// to be proxied via browser process, without increasing any
// `keep_alive_ref_count_`.
bool IsKeepAliveRefCountAllowed() {
  return !base::FeatureList::IsEnabled(
      blink::features::kKeepAliveInBrowserMigration);
}

static RenderProcessHost* FindEmptyBackgroundHostForReuse(
    BrowserContext* browser_context,
    SiteInstanceImpl* site_instance) {
  std::vector<RenderProcessHost*> eligible_foreground_hosts;
  std::vector<RenderProcessHost*> eligible_background_hosts;

  SiteProcessCountTracker* tracker = static_cast<SiteProcessCountTracker*>(
      browser_context->GetUserData(kEmptySiteProcessCountTrackerKey));
  if (!tracker) {
    return nullptr;
  }

  tracker->FindRenderProcessesForSiteInstance(
      site_instance, ProcessReusePolicy::kDefault, &eligible_foreground_hosts,
      &eligible_background_hosts);

  CHECK(eligible_foreground_hosts.empty());
  if (!eligible_background_hosts.empty()) {
    // Background hosts are prioritized for reuse due to lower risk. Foreground
    // hosts should be empty here, because empty processes never contain any
    // visible frames. However, even if foreground hosts were present, they
    // would pose a higher risk of residual state or incomplete cleanup,
    // increasing the potential for incorrect reuse.
    return *eligible_background_hosts.begin();
  }

  return nullptr;
}

bool IsRendererUnresponsive(RenderProcessHost* render_process_host) {
  bool is_unresponsive = false;
  render_process_host->ForEachRenderFrameHost(
      [&is_unresponsive](RenderFrameHost* render_frame_host) {
        if (render_frame_host->GetRenderWidgetHost()
                ->IsCurrentlyUnresponsive()) {
          is_unresponsive = true;
        }
      });
  return is_unresponsive;
}

void RecordMissedReuseOpportunityMetric(
    SiteInstanceImpl* site_instance,
    const ProcessAllocationContext& allocation_context) {
  // This metric is only relevant for navigations. In other contexts,
  // such as service worker creation, skip recording.
  if (!allocation_context.IsForNavigation()) {
    return;
  }

  // IsForNavigation() is true for all navigation-related allocations, but
  // navigation_context is not guaranteed to be populated. This can happen when
  // initializing a process for a newly created tab, which is treated as
  // IsForNavigation() if the kTreatRFHInitRootAsForNavigation feature is
  // turned on. In this case, we are creating a process for a main frame.
  auto context =
      (!allocation_context.navigation_context ||
       allocation_context.navigation_context->is_outermost_main_frame)
          ? RecentlyDestroyedHosts::Context::kMainFrame
          : RecentlyDestroyedHosts::Context::kSubframe;

  RecentlyDestroyedHosts::RecordMetricIfReusableHostRecentlyDestroyed(
      context, base::TimeTicks::Now(),
      ProcessLock::FromSiteInfo(site_instance->GetSiteInfo()),
      site_instance->GetBrowserContext());
}

// Appends a `new_value` to a command-line switch that holds a comma-separated
// list of values.
void AppendToCommaSeparatedSwitch(base::CommandLine* command_line,
                                  const std::string& switch_name,
                                  const std::string& new_value) {
  const std::string existing_values =
      command_line->GetSwitchValueASCII(switch_name);
  command_line->RemoveSwitch(switch_name);
  command_line->AppendSwitchASCII(
      switch_name, existing_values.empty()
                       ? new_value
                       : base::StrCat({existing_values, ",", new_value}));
}

size_t GetOutermostMainFrameCountForFastShutdown(RenderProcessHost* process) {
  std::set<RenderFrameHost*> outermost_main_frames;
  process->ForEachRenderFrameHost(
      [&outermost_main_frames](RenderFrameHost* rfh) {
        // Only consider active frames. Speculative and pending-commit frames
        // are handled by `pending_views_` and frames processing unload handlers
        // are checked by `HasSuddenTerminationDisabler()`.
        RenderFrameHostImpl* const outermost_rfh =
            static_cast<RenderFrameHostImpl*>(rfh)->GetOutermostMainFrame();
        if (outermost_rfh->lifecycle_state() ==
                RenderFrameHostLifecycleStateImpl::kActive &&
            !outermost_rfh->document_associated_data().is_discarded()) {
          outermost_main_frames.insert(outermost_rfh);
        }
      });
  return outermost_main_frames.size();
}

// Returns the priority to apply to the OS process and send to the renderer,
// given the calculated `priority`. With --disable-renderer-backgrounding, the
// process is kept visible and, on desktop, the priority override is ignored.
RenderProcessPriority ComputeAppliedPriority(
    const RenderProcessPriority& priority) {
  if (!base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableRendererBackgrounding)) {
    return priority;
  }
  RenderProcessPriority applied_priority = priority;
  applied_priority.visible = true;
#if !BUILDFLAG(IS_ANDROID)
  applied_priority.priority_override = std::nullopt;
#endif
  return applied_priority;
}

}  // namespace

RenderProcessHostImpl::IOThreadHostImpl::IOThreadHostImpl(
    ChildProcessId render_process_id,
    base::WeakPtr<RenderProcessHostImpl> weak_host,
    std::unique_ptr<service_manager::BinderRegistry> binders,
    mojo::PendingReceiver<mojom::ChildProcessHost> host_receiver,
    bool is_off_the_record)
    : render_process_id_(render_process_id),
      weak_host_(std::move(weak_host)),
      binders_(std::move(binders)),
      receiver_(this, std::move(host_receiver)),
      is_off_the_record_(is_off_the_record) {}

RenderProcessHostImpl::IOThreadHostImpl::~IOThreadHostImpl() = default;

void RenderProcessHostImpl::IOThreadHostImpl::SetPid(
    base::ProcessId child_pid) {
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  child_thread_type_switcher_.SetPid(child_pid);
#endif  // BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
}

void RenderProcessHostImpl::IOThreadHostImpl::GetInterfacesForTesting(
    std::vector<std::string>& out) {
  binders_->GetInterfacesForTesting(out);  // IN-TEST
}

void RenderProcessHostImpl::IOThreadHostImpl::Ping(PingCallback callback) {
  std::move(callback).Run();
}

// static
scoped_refptr<base::SingleThreadTaskRunner>
RenderProcessHostImpl::GetInProcessRendererThreadTaskRunnerForTesting() {
  return g_in_process_thread->task_runner();
}

#if !BUILDFLAG(IS_ANDROID)
// static
size_t RenderProcessHostImpl::GetPlatformMaxRendererProcessCount() {
  // Set the limit to half of the system limit to leave room for other programs.
  size_t limit = GetPlatformProcessLimit() / 2;

  // If the system limit is unavailable, use a fallback value instead.
  if (limit == kUnknownPlatformProcessLimit) {
    static constexpr size_t kMaxRendererProcessCount = 82;
    limit = kMaxRendererProcessCount;
  }
  return limit;
}

// static
bool RenderProcessHostImpl::IsPlatformProcessLimitUnknownForTesting() {
  return GetPlatformProcessLimit() == kUnknownPlatformProcessLimit;
}
#endif

// static
size_t RenderProcessHost::GetMaxRendererProcessCount() {
  if (g_max_renderer_count_override)
    return g_max_renderer_count_override;

  size_t client_override =
      GetContentClient()->browser()->GetMaxRendererProcessCountOverride();
  if (client_override)
    return client_override;

#if BUILDFLAG(IS_ANDROID)
  // On Android we don't maintain a limit of renderer process hosts - we are
  // happy with keeping a lot of these, as long as the number of live renderer
  // processes remains reasonable, and on Android the OS takes care of that.
  // This has shown to have adversarial effects, so we fall back to desktop
  // behavior for desktop-like form factors.
  if (base::FeatureList::IsEnabled(features::kRendererProcessLimitOnAndroid)) {
    if (base::SysInfo::HasLargeProcessCountSupport() &&
        base::FeatureList::IsEnabled(
            features::kHigherRendererProcessLimitOnAndroid)) {
      size_t memory_mib = base::SysInfo::AmountOfTotalPhysicalMemory().InMiB();
      // Arbitrary, 200 for a 16GiB machine is not implausible for actual
      // workloads.
      return std::max(memory_mib / 80,
                      features::kRendererProcessLimitOnAndroidCount.Get());
    }
    return features::kRendererProcessLimitOnAndroidCount.Get();
  } else {
    return std::numeric_limits<size_t>::max();
  }
#else

  // On other platforms, calculate the maximum number of renderer process hosts
  // according to the amount of installed memory as reported by the OS, along
  // with some hard-coded limits. The calculation assumes that the renderers
  // will use up to half of the installed RAM and assumes that each WebContents
  // uses |kEstimatedWebContentsMemoryUsage| MB. If this assumption changes, the
  // ThirtyFourTabs test needs to be adjusted to match the expected number of
  // processes.
  //
  // Using the above assumptions, with the given amounts of installed memory
  // below on a 64-bit CPU, the maximum renderer count based on available RAM
  // alone will be as follows:
  //
  //   128 MB -> 0
  //   512 MB -> 3
  //  1024 MB -> 6
  //  4096 MB -> 24
  // 16384 MB -> 96
  //
  // Then the calculated value will be clamped by |kMinRendererProcessCount| and
  // GetPlatformMaxRendererProcessCount().

  static size_t max_count = 0;
  if (!max_count) {
    static constexpr size_t kEstimatedWebContentsMemoryUsage =
#if defined(ARCH_CPU_64_BITS)
        85;  // In MB
#else
        60;  // In MB
#endif
    max_count = base::SysInfo::AmountOfTotalPhysicalMemory().InMiB() / 2;
    max_count /= kEstimatedWebContentsMemoryUsage;

    static constexpr size_t kMinRendererProcessCount = 3;
    static const size_t kMaxRendererProcessCount =
        RenderProcessHostImpl::GetPlatformMaxRendererProcessCount();
    CHECK_LE(kMinRendererProcessCount, kMaxRendererProcessCount,
             base::NotFatalUntil::M152);

    max_count = std::clamp(max_count, kMinRendererProcessCount,
                           kMaxRendererProcessCount);
    MAYBEVLOG(1) << __func__ << ": Calculated max " << max_count;
  }
  return max_count;
#endif
}

// static
void RenderProcessHost::SetMaxRendererProcessCount(size_t count) {
  MAYBEVLOG(1) << __func__ << ": Max override set to " << count;
  g_max_renderer_count_override = count;

  if (RenderProcessHostImpl::GetCount() > count) {
    // TODO(pmonette): Only cleanup n spares, where n is the count of processes
    // that is over the limit.
    SpareRenderProcessHostManagerImpl::Get().CleanupSpares(
        SpareRendererDispatchResult::kDestroyedProcessLimit);
  }
}

// static
size_t RenderProcessHostImpl::GetMaxRendererProcessCountPerShard(
    BrowserContext* browser_context) {
  if (g_max_renderer_count_override) {
    // As in GetMaxRendererProcessCount(), an explicit override takes
    // precedence over the embedder's limit.
    return 0u;
  }
  return GetContentClient()
      ->browser()
      ->GetMaxRendererProcessCountPerShardOverride(browser_context);
}

// static
int RenderProcessHost::GetCurrentRenderProcessCountForTesting(
    RenderProcessCountMode mode) {
  int count = 0;
  for (RenderProcessHost::iterator it = RenderProcessHost::AllHostsIterator();
       !it.IsAtEnd(); it.Advance()) {
    RenderProcessHost* host = it.GetCurrentValue();
    if (!host->IsInitializedAndNotDead()) {
      continue;
    }
    if (host->IsSpare()) {
      continue;
    }
    if (mode == RenderProcessCountMode::kExcludePrerenderOnlyOrEmptyProcess &&
        host->IsOnlyHostingPrerenderedFramesOrEmpty()) {
      continue;
    }
    count++;
  }
  return count;
}

// static
RenderProcessHost* RenderProcessHostImpl::CreateRenderProcessHost(
    BrowserContext* browser_context,
    SiteInstanceImpl* site_instance,
    bool is_spare_renderer,
    bool is_for_outermost_main_frame) {
  if (g_render_process_host_factory_) {
    return g_render_process_host_factory_->CreateRenderProcessHost(
        browser_context, site_instance);
  }

  StoragePartitionImpl* storage_partition_impl =
      static_cast<StoragePartitionImpl*>(
          browser_context->GetStoragePartition(site_instance));

  int flags = RenderProcessFlags::kNone;

  if (site_instance && site_instance->GetSecurityPrincipal().IsGuest()) {
    flags |= RenderProcessFlags::kForGuestsOnly;
  }

  if (site_instance) {
    if (site_instance->IsJitDisabled()) {
      flags |= RenderProcessFlags::kJitDisabled;
    }
    if (site_instance->IsPdf()) {
      flags |= RenderProcessFlags::kPdf;
    }
    if (site_instance->AreV8OptimizationsDisabled()) {
      flags |= RenderProcessFlags::kV8OptimizationsDisabled;
    }
  }

  if (site_instance &&
      GetContentClient()->browser()->DisallowV8FeatureFlagOverridesForSite(
          site_instance->GetSiteInfo().site_url())) {
    flags |= RenderProcessFlags::kDisallowV8FeatureFlagOverrides;
  }

  if (site_instance &&
      GetContentClient()->browser()->ShouldUseTopChromeWebUIProcess(
          site_instance->GetSiteInfo().site_url())) {
    flags |= RenderProcessFlags::kForTopChromeWebUI;
  }

  return new RenderProcessHostImpl(browser_context, storage_partition_impl,
                                   flags, is_spare_renderer,
                                   is_for_outermost_main_frame);
}

// static
RenderProcessHost* RenderProcessHostImpl::CreateRenderProcessHostForTesting(
    BrowserContext* browser_context,
    SiteInstanceImpl* site_instance) {
  return CreateRenderProcessHost(browser_context, site_instance,
                                 /* is_spare_renderer= */ false,
                                 /* is_for_outermost_main_frame= */ false);
}

// static
RenderProcessHost* RenderProcessHostImpl::CreateSpareRenderProcessHost(
    BrowserContext* browser_context,
    SiteInstanceImpl* site_instance) {
  return CreateRenderProcessHost(browser_context, site_instance,
                                 /* is_spare_renderer= */ true,
                                 /* is_for_outermost_main_frame= */ false);
}

// static
const unsigned int RenderProcessHostImpl::kMaxFrameDepthForPriority =
    std::numeric_limits<unsigned int>::max();

RenderProcessHostImpl::RenderProcessHostImpl(
    BrowserContext* browser_context,
    StoragePartitionImpl* storage_partition_impl,
    int flags,
    bool is_spare_renderer,
    bool is_for_outermost_main_frame)
    : priority_(!blink::kLaunchingProcessIsBackgrounded,
                false /* has_media_stream */,
                false /* has_immersive_xr_session */,
                false /* has_foreground_service_worker */,
                frame_depth_,
                false /* intersects_viewport */,
                true /* boost_for_pending_views */,
                false /*boost_for_loading*/,
                false /* boost_for_discard */,
                false /* boost_for_background_execution */,
#if BUILDFLAG(IS_ANDROID)
                is_spare_renderer,
                ChildProcessImportance::NORMAL
#else
                std::nullopt
#endif
                ),
      applied_priority_(priority_),
      id_(ChildProcessHostImpl::GenerateChildProcessUniqueId()),
      browser_context_(browser_context),
      storage_partition_impl_(storage_partition_impl),
      flags_(flags),
#if BUILDFLAG(IS_ANDROID)
      has_spare_renderer_priority_(is_spare_renderer),
      next_launch_for_initial_outermost_main_frame_(
          is_for_outermost_main_frame),
#endif
      tracing_track_(
          perfetto::NamedTrack::FromPointer("RenderProcessHostImpl",
                                            this,
                                            GetChildProcessTracingTrack(id_))) {

  CHECK(!browser_context->ShutdownStarted());
  TRACE_EVENT("shutdown", "RenderProcessHostImpl",
              ChromeTrackEvent::kRenderProcessHost, *this);
  TRACE_EVENT_BEGIN("shutdown", "Browser.RenderProcessHostImpl", tracing_track_,
                    ChromeTrackEvent::kRenderProcessHost, *this);

#if BUILDFLAG(ENABLE_OOP_VIDEO_DECODER)
  video_decoder_trackers_.set_disconnect_handler(
      base::BindRepeating(&RenderProcessHostImpl::OnVideoDecoderDisconnected,
                          instance_weak_factory_.GetWeakPtr()));
#endif  // BUILDFLAG(ENABLE_OOP_VIDEO_DECODER)

  widget_helper_ = new RenderWidgetHelper();

  ChildProcessSecurityPolicyImpl::GetInstance()->Add(GetID());

  CHECK(!BrowserMainRunner::ExitedMainMessageLoop());
  RegisterHost(GetID(), this);
  GetAllHosts().set_check_on_null_data(true);
  // Initialize |child_process_activity_time_| to a reasonable value.
  mark_child_process_activity_time();

  // This instance of PushMessagingManager is only used from clients
  // bound to service workers (i.e. PushProvider), since frame-bound
  // clients will rely on BrowserInterfaceBroker instead. Therefore,
  // pass an invalid frame ID here.
  push_messaging_manager_ = std::make_unique<PushMessagingManager>(
      *this,
      /* render_frame_id= */ ChildProcessHost::kInvalidUniqueID,
      base::WrapRefCounted(storage_partition_impl_->GetServiceWorkerContext()));

  InitializeChannelProxy();

  const content::ChildProcessId id = GetID();
  const uint64_t tracing_id =
      ChildProcessHostImpl::ChildProcessIdToTracingProcessId(id);
  // TODO(crbug.com/379869738): Remove GetUnsafeValue.
  gpu_client_ = std::make_unique<viz::GpuClient>(
      std::make_unique<BrowserGpuClientDelegate>(), id.GetUnsafeValue(),
      tracing_id, viz::mojom::GpuClientType::kRenderer,
      GetUIThreadTaskRunner({}));
}

// static
void RenderProcessHostImpl::ShutDownInProcessRenderer() {
  CHECK(g_run_renderer_in_process, base::NotFatalUntil::M152);

  switch (RenderProcessHostImpl::GetCount()) {
    case 0:
      return;
    case 1: {
      RenderProcessHostImpl* host = static_cast<RenderProcessHostImpl*>(
          AllHostsIterator().GetCurrentValue());
      for (auto& observer : host->observers_) {
        observer.InProcessRendererExiting(host);
      }
      for (auto& observer : host->observers_) {
        observer.RenderProcessHostDestroyed(host);
      }
#ifndef NDEBUG
      host->is_self_deleted_ = true;
#endif
      delete host;
      return;
    }
    default:
      NOTREACHED() << "There should be only one RenderProcessHost when running "
                   << "in-process.";
  }
}

void RenderProcessHostImpl::RegisterRendererMainThreadFactory(
    RendererMainThreadFactoryFunction create) {
  g_renderer_main_thread_factory = create;
}

void RenderProcessHostImpl::SetDomStorageBinderForTesting(
    DomStorageBinder binder) {
  GetDomStorageBinder() = std::move(binder);
}

bool RenderProcessHostImpl::HasDomStorageBinderForTesting() {
  return !GetDomStorageBinder().is_null();
}

// static
void RenderProcessHostImpl::SetBadMojoMessageCallbackForTesting(
    BadMojoMessageCallbackForTesting callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);

  // No support for setting the global callback twice.
  DCHECK_NE(callback.is_null(),
            GetBadMojoMessageCallbackForTesting().is_null());

  GetBadMojoMessageCallbackForTesting() = callback;
}

void RenderProcessHostImpl::SetForGuestsOnlyForTesting() {
  flags_ |= RenderProcessFlags::kForGuestsOnly;
}

RenderProcessHostImpl::~RenderProcessHostImpl() {
  TRACE_EVENT("shutdown", "~RenderProcessHostImpl",
              ChromeTrackEvent::kRenderProcessHost, *this);
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
#ifndef NDEBUG
  DCHECK(is_self_deleted_)
      << "RenderProcessHostImpl is destroyed by something other than itself";
#endif

  // No RenderFrameHost should be associated with a deleted RenderProcessHost.
  // Check here to avoid future use-after-free.
  CHECK(render_frame_host_id_set_.empty());

  // Make sure to clean up the in-process renderer before the channel, otherwise
  // it may still run and have its IPCs fail, causing asserts.
  in_process_renderer_.reset();
  g_in_process_thread = nullptr;

  ChildProcessSecurityPolicyImpl::GetInstance()->Remove(GetID());

  is_dead_ = true;

  UnregisterHost(GetID());

  // Remove the cache handles for the client at teardown if relevant.
  if (features::IsShaderDiskCacheEnabled(
          base::CommandLine::ForCurrentProcess())) {
    if (GetGpuDiskCacheFactorySingleton()) {
        gpu_client_->RemoveDiskCacheHandles();
    }
  }

  base::UmaHistogramCounts1000(
      "BrowserRenderProcessHost.MaxOutermostMainFrames",
      max_outermost_main_frames_);

  // "Cleanup in progress"
  TRACE_EVENT_END("shutdown", tracing_track_,
                  ChromeTrackEvent::kRenderProcessHost, *this);
  // "Browser.RenderProcessHostImpl"
  TRACE_EVENT_END("shutdown", tracing_track_,
                  ChromeTrackEvent::kRenderProcessHost, *this);

  ClearAllUserData();
}

bool RenderProcessHostImpl::IsMock() const {
  return false;
}

bool RenderProcessHostImpl::Init() {
  // calling Init() more than once does nothing, this makes it more convenient
  // for the view host which may not be sure in some cases
  if (IsInitializedAndNotDead())
    return true;

  auto renderer_process_security_state =
      blink::RendererProcessSecurityStateMemory::Create(
          granted_renderer_process_capabilities_);
  if (!renderer_process_security_state) {
    return false;
  }
  base::ReadOnlySharedMemoryRegion read_only_renderer_process_security_state =
      renderer_process_security_state->TakeReadOnlyRegion();
  renderer_process_security_state_ =
      std::move(*renderer_process_security_state);

#if !BUILDFLAG(IS_ANDROID)
  // The initial WebUI shares the process lock (e.g. `chrome://top-chrome/`)
  // with other Top Chrome WebUIs, so its process cannot be distinguished by
  // lock URL. Check if this is a Top Chrome WebUI process in general instead.
  if (IsForTopChromeWebUI()) {
    bool existing_found = false;
    auto* browser_context = GetBrowserContext();
    for (auto it = RenderProcessHost::AllHostsIterator(); !it.IsAtEnd();
         it.Advance()) {
      RenderProcessHost* host = it.GetCurrentValue();
      if (host != this && host->GetBrowserContext() == browser_context &&
          host->IsInitializedAndNotDead() &&
          host->GetProcessLock() == GetProcessLock()) {
        existing_found = true;
        break;
      }
    }
    base::UmaHistogramBoolean(
        "InitialWebUI.Toolbar.ProcessAlreadyExistsForTheSameProfileOnCreation",
        existing_found);
  }
#endif  // !BUILDFLAG(IS_ANDROID)

  base::CommandLine::StringType renderer_prefix;
  // A command prefix is something prepended to the command line of the spawned
  // process.
  const base::CommandLine& browser_command_line =
      *base::CommandLine::ForCurrentProcess();
  renderer_prefix =
      browser_command_line.GetSwitchValueNative(switches::kRendererCmdPrefix);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
  int flags = renderer_prefix.empty() ? (ChildProcessHost::CHILD_ALLOW_SELF |
                                         ChildProcessHost::CHILD_RENDERER)
                                      : ChildProcessHost::CHILD_RENDERER;
#elif BUILDFLAG(IS_MAC)
  int flags = ChildProcessHost::CHILD_RENDERER;
#else
  int flags = ChildProcessHost::CHILD_NORMAL;
#endif

  // Find the renderer before creating the channel so if this fails early we
  // return without creating the channel.
  base::FilePath renderer_path = ChildProcessHost::GetChildPath(flags, GetID());
  if (renderer_path.empty())
    return false;

  is_initialized_ = true;
  is_dead_ = false;
  sent_render_process_ready_ = false;
  process_launched_time_ = base::TimeTicks();
  startup_timings_ = StartupTimings{};

  // We may reach Init() during process death notification (e.g.
  // RenderProcessExited on some observer). In this case the Channel may be
  // null, so we re-initialize it here.
  if (!channel_) {
    InitializeChannelProxy();
  }

  // Create and send the shared memory regions here rather than when the host
  // is constructed: hosts that are never launched (e.g. for tabs restored in
  // the background) would otherwise each hold several file descriptors, which
  // can exhaust RLIMIT_NOFILE when restoring large sessions.
  InitializeSharedMemoryRegionsOnceChannelIsUp();

  base::TimeTicks gpu_channel_request_start_time;
  if (ShouldSendGpuChannelEarly()) {
    gpu_channel_request_start_time = base::TimeTicks::Now();
    // Pre-establish the GPU channel and send the renderer pipe at renderer
    // launch time.
    gpu_client_->InitializeGpuChannelForNewRenderer(
        mojo_invitation_.AttachMessagePipe(kGPUChannelAttachmentName));
  } else {
    gpu_client_->InitializeGpuChannelForNewRenderer(
        mojo::ScopedMessagePipeHandle());
  }

  // Set cache information after establishing a channel since the handles are
  // stored on the channels. Note that we also check if the factory is
  // initialized because in tests the factory may never have been initialized.
  if (std::optional<base::FilePath> cache_path =
          storage_partition_impl_->GetGpuShaderDiskCachePath();
      cache_path && features::IsShaderDiskCacheEnabled(
                        base::CommandLine::ForCurrentProcess())) {
    if (auto* cache_factory = GetGpuDiskCacheFactorySingleton()) {
      for (const gpu::GpuDiskCacheType type : gpu::kGpuDiskCacheTypes) {
        auto handle = cache_factory->GetCacheHandle(
            type, cache_path->Append(gpu::GetGpuDiskCacheSubdir(type)));
        gpu_client_->SetDiskCacheHandle(handle);
      }
    }
  }

  if (ShouldPauseChannelUntilProcessLaunched()) {
    // Unpause the Channel briefly. This will be paused again below if we launch
    // a real child process. Note that messages may be sent in the short window
    // between now and then (e.g. in response to RenderProcessWillLaunch) and we
    // depend on those messages being sent right away.
    //
    // |channel_| must always be non-null here: either it was initialized in
    // the constructor, or in the most recent call to ProcessDied().
    channel_->Unpause(false /* flush */);
  }

  // Call the embedder first so that their IPC filters have priority.
  GetContentClient()->browser()->RenderProcessWillLaunch(this);

  FieldTrialSynchronizer::UpdateRendererVariationsHeader(this);

#if BUILDFLAG(IS_ANDROID)
  // Eagerly initialize AudioManagerAndroid (originally added for media session
  // tests in https://crbug.com/620479, and now relied on in production). Obtain
  // it from BrowserMainLoop since AudioManager::Get() may return a test
  // instance created after the real AudioManager.
  static_cast<media::AudioManagerAndroid*>(BrowserMainLoop::GetAudioManager())
      ->InitializeIfNeeded();
#endif  // BUILDFLAG(IS_ANDROID)

  CreateMessageFilters();
  RegisterMojoInterfaces();
  CreateMetricsAllocator();
  CreateCrashMemoryMetricsBuffer();

  // Calculate the CPU performance tier, allowing for overrides.
  content::cpu_performance::Tier cpu_tier;
  if (std::optional<int> override =
          GetContentClient()->browser()->GetCpuPerformanceTierOverride(
              GetBrowserContext())) {
    cpu_tier = content::cpu_performance::TierFromInt(*override).value_or(
        content::cpu_performance::Tier::kUnknown);
  } else {
    cpu_tier = content::cpu_performance::GetTier();
  }

  // Call this now and not in OnProcessLaunched in case any mojo calls get
  // dispatched before this.
  uint64_t trace_id = base::Token::CreateRandom().high();
  TRACE_EVENT("navigation", "RenderProcessHostImpl::Init",
              perfetto::Flow::Global(trace_id));
  GetRendererInterface()->InitializeRenderer(
      GetContentClient()->browser()->GetUserAgent(),
      GetContentClient()->browser()->GetUserAgentMetadata(),
      storage_partition_impl_->cors_exempt_header_list(),
      GetContentClient()->browser()->GetOriginTrialsSettings(), cpu_tier,
      trace_id);

  if (run_renderer_in_process()) {
    CHECK(g_renderer_main_thread_factory, base::NotFatalUntil::M152);
    CHECK(!in_process_renderer_);
    // Crank up a thread and run the initialization there.  With the way that
    // messages flow between the browser and renderer, this thread is required
    // to prevent a deadlock in single-process mode.  Since the primordial
    // thread in the renderer process runs the WebKit code and can sometimes
    // make blocking calls to the UI thread (i.e. this thread), they need to run
    // on separate threads.
    in_process_renderer_.reset(g_renderer_main_thread_factory(
        InProcessChildThreadParams(GetIOThreadTaskRunner({}),
                                   &mojo_invitation_),
        base::checked_cast<int32_t>(id_.GetUnsafeValue()),
        std::move(read_only_renderer_process_security_state)));

    base::Thread::Options options;
#if BUILDFLAG(IS_WIN) && !BUILDFLAG(IS_MAC)
    // In-process plugins require this to be a UI message loop.
    options.message_pump_type = base::MessagePumpType::UI;
#else
    // We can't have multiple UI loops on Linux and Android, so we don't support
    // in-process plugins.
    options.message_pump_type = base::MessagePumpType::DEFAULT;
#endif
    // As for execution sequence, this callback should have no any dependency
    // on starting in-process-render-thread.
    // So put it here to trigger Channel initialization earlier to enable
    // in-process-render-thread using Channel there.
    startup_timings_.init_start = base::TimeTicks::Now();
    for (auto* observer : GetAllCreationObservers()) {
      observer->OnRenderProcessHostCreated(this);
    }
    OnProcessLaunched();  // Fake a callback that the process is ready.

    in_process_renderer_->StartWithOptions(std::move(options));

    g_in_process_thread = in_process_renderer_.get();

    if (ShouldPauseChannelUntilProcessLaunched()) {
      // Make sure any queued messages on the channel are flushed in the case
      // where we aren't launching a child process.
      channel_->Flush();
    }
  } else {
    // Build command line for renderer.  We call AppendRendererCommandLine()
    // first so the process type argument will appear first.
    std::unique_ptr<base::CommandLine> cmd_line =
        std::make_unique<base::CommandLine>(renderer_path);
    if (!renderer_prefix.empty())
      cmd_line->PrependWrapper(renderer_prefix);
    AppendRendererCommandLine(cmd_line.get());

    if (ShouldSendGpuChannelEarly()) {
      cmd_line->AppendSwitchASCII(
          switches::kGpuChannelRequestStartTimeTicks,
          base::NumberToString(
              gpu_channel_request_start_time.since_origin().InMicroseconds()));
    }

#if BUILDFLAG(IS_WIN)
    std::unique_ptr<SandboxedProcessLauncherDelegate> sandbox_delegate =
        std::make_unique<RendererSandboxedProcessLauncherDelegateWin>(
            *cmd_line, IsPdf(), IsJitDisabled(), GetID());
#else
    std::unique_ptr<SandboxedProcessLauncherDelegate> sandbox_delegate =
        std::make_unique<RendererSandboxedProcessLauncherDelegate>();
#endif

    tracing_config_memory_region_ =
        MakeRefCounted<base::RefCountedData<base::ReadOnlySharedMemoryRegion>>(
            tracing::CreateTracingConfigSharedMemory());
    tracing_output_memory_region_ =
        tracing_config_memory_region_->data.IsValid()
            ? MakeRefCounted<
                  base::RefCountedData<base::UnsafeSharedMemoryRegion>>(
                  tracing::CreateTracingOutputSharedMemory())
            : nullptr;

    auto file_data = std::make_unique<ChildProcessLauncherFileData>();
#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_MAC)
    file_data->files_to_preload = GetV8SnapshotFilesToPreload(*cmd_line);
#endif

    // Spawn the child process asynchronously to avoid blocking the UI thread.
    // As long as there's no renderer prefix, we can use the zygote process
    // at this stage.
    child_process_launcher_ = std::make_unique<ChildProcessLauncher>(
        std::move(sandbox_delegate), std::move(cmd_line), GetID(), this,
        std::move(mojo_invitation_),
        base::BindRepeating(&RenderProcessHostImpl::OnMojoError, id_),
        std::move(file_data),
        base::HistogramSharedMemory::PassOnCommandLineIsEnabled(
            PROCESS_TYPE_RENDERER)
            ? metrics_memory_region_
            : nullptr,
        tracing_config_memory_region_, tracing_output_memory_region_,
        std::move(read_only_renderer_process_security_state));
    startup_timings_.init_start = child_process_launcher_->init_start_time();

    // Send initialization messages to the renderer, before any other messages
    // that might need them (e.g. navigation commits).
    // Pass bits of global renderer state to the renderer.
    NotifyRendererOfLockedStateUpdate();
    // Send the initial system color info to the renderer.
    ThemeHelper::GetInstance()->SendSystemColorInfo(GetRendererInterface());

    if (ShouldPauseChannelUntilProcessLaunched()) {
      // We pause the mojo channel to the renderer when launching the process
      // until we get the OnProcessLaunched signal, where we flush and unpause
      // the channel. Note that this delays any message sent before the
      // OnProcessLaunched signal is run on the main thread.
      // TODO(crbug.com/448511116): Remove this path.
      TRACE_EVENT_BEGIN(
          "ipc", "RenderProcessHostImpl.Channel.ProcessLaunchPauseToUnpause",
          tracing_track_, ChromeTrackEvent::kRenderProcessHost, *this);
      TRACE_EVENT_BEGIN(
          "ipc", "RenderProcessHostImpl.Channel.ProcessLaunchPauseToFlush",
          tracing_track_, ChromeTrackEvent::kRenderProcessHost, *this);
      pause_channel_on_process_launch_time_ = base::TimeTicks::Now();
      channel_->Pause();
    } else {
      // Since we're not pausing the mojo channel, trigger
      // `OnRenderProcessHostCreated()` so that messages that need to be sent
      // early to a newly created renderer, before e.g. navigation commits,
      // get sent as soon as possible / not wait for `OnProcessLaunched()`.
      for (auto* observer : GetAllCreationObservers()) {
        observer->OnRenderProcessHostCreated(this);
      }
    }

    // In single process mode, browser-side tracing and memory will cover the
    // whole process including renderers.
    BackgroundTracingManagerImpl::ActivateForProcess(GetID(),
                                                     child_process_.get());

    fast_shutdown_started_ = false;
    shutdown_requested_ = false;
  }

  last_init_time_ = base::TimeTicks::Now();
  return true;
}

void RenderProcessHostImpl::EnableSendQueue() {
  if (!channel_)
    InitializeChannelProxy();
}

void RenderProcessHostImpl::MaybeNotifyVizOfRendererBlockStateChanged(
    bool blocked) {
  if (!input::InputUtils::IsTransferInputToVizSupported()) {
    return;
  }

  // Viz needs to know about block status when it could be handling input with
  // InputVizard.
  std::unique_ptr<RenderWidgetHostIterator> widgets(
      RenderWidgetHost::GetRenderWidgetHosts());

  std::vector<viz::FrameSinkId> in_process_render_input_routers;
  while (RenderWidgetHost* widget = widgets->GetNextHost()) {
    // Count only RenderWidgetHosts/RenderInputRouters in this process.
    if (widget->GetProcess() == this) {
      in_process_render_input_routers.emplace_back(widget->GetFrameSinkId());
    }
  }

  GetHostFrameSinkManager()->NotifyRendererBlockStateChanged(
      blocked, in_process_render_input_routers);
}

void RenderProcessHostImpl::InitializeChannelProxy() {
  scoped_refptr<base::SingleThreadTaskRunner> io_task_runner =
      GetIOThreadTaskRunner({});

  // Establish a ChildProcess interface connection to the new renderer. This is
  // connected as the primordial message pipe via a Mojo invitation to the
  // process.
  mojo_invitation_ = {};
  child_process_.reset();
  mojo::PendingRemote<mojom::ChildProcess> child_pending_remote(
      mojo_invitation_.AttachMessagePipe(kChildProcessReceiverAttachmentName),
      /*version=*/0);
  child_process_.Bind(std::move(child_pending_remote));

  // We'll bind this receiver to |io_thread_host_impl_| when it is created.
  child_host_pending_receiver_ = mojo::PendingReceiver<mojom::ChildProcessHost>(
      mojo_invitation_.AttachMessagePipe(
          kChildProcessHostRemoteAttachmentName));

  // Bootstrap the IPC Channel.
  mojo::ScopedMessagePipeHandle bootstrap =
      mojo_invitation_.AttachMessagePipe(kLegacyIpcBootstrapAttachmentName);

  ResetChannelProxy();

  CHECK(!channel_, base::NotFatalUntil::M152);
  channel_ = IPC::ChannelProxy::Create(
      std::move(bootstrap), IPC::Channel::MODE_SERVER, this,
      /*ipc_task_runner=*/io_task_runner.get(),
      /*listener_task_runner=*/
      base::SingleThreadTaskRunner::GetCurrentDefault());

  // Note that Channel send is effectively paused and unpaused at various points
  // during startup, and existing code relies on a fragile relative message
  // ordering resulting from some early messages being queued until process
  // launch while others are sent immediately. See https://goo.gl/REW75h for
  // details.
  //
  // We acquire a few associated interface proxies here -- before the channel is
  // paused -- to ensure that subsequent initialization messages on those
  // interfaces behave properly. Specifically, this avoids the risk of an
  // interface being requested while the Channel is paused, which could
  // effectively and undesirably block the transmission of a subsequent message
  // on that interface while the Channel is unpaused.
  //
  // See OnProcessLaunched() for some additional details of this somewhat
  // surprising behavior.
  renderer_interface_.reset();
  renderer_variations_configuration_.reset();
  channel_->GetRemoteAssociatedInterface(&renderer_interface_);

  if (ShouldPauseChannelUntilProcessLaunched()) {
    // We start the Channel in a paused state. It will be briefly unpaused again
    // in Init() if applicable, before process launch is initiated.
    TRACE_EVENT_BEGIN(
        "ipc", "RenderProcessHostImpl.Channel.InitPauseToUnpauseTime",
        tracing_track_, ChromeTrackEvent::kRenderProcessHost, *this);
    pause_channel_on_init_time_ = base::TimeTicks::Now();
    channel_->Pause();
  }

  // Must register after binding `child_process_`.
  if (!run_renderer_in_process()) {
    if (auto* memory_pressure_source = base::MemoryPressureSource::MaybeGet()) {
      memory_pressure_subscription_ =
          memory_pressure_source->AddCallback(base::BindRepeating(
              &RenderProcessHostImpl::OnMemoryPressureLevelUpdated,
              base::Unretained(this)));
    }
  }
}

void RenderProcessHostImpl::InitializeSharedMemoryRegionsOnceChannelIsUp() {
  // Init() can be called multiple times for the same host (e.g. to relaunch
  // the renderer after a crash). In that case, only the read-only memory region
  // needs to be resent.
  if (!last_foreground_time_region_.has_value()) {
    last_foreground_time_region_ =
        base::AtomicSharedMemory<base::TimeTicks>::Create(
            applied_priority_.is_background() ? base::TimeTicks()
                                              : base::TimeTicks::Now());
    if (!last_foreground_time_region_.has_value()) {
      // Creation can fail when the browser runs out of file descriptors (e.g.
      // while restoring a very large session). The region is only used to
      // label renderer metrics as best-effort, and the renderer treats a
      // missing region as "never backgrounded", so continue without it. The
      // next Init() tries again.
      return;
    }
  }

  // The RenderProcessHostImpl can be reused to host a new renderer process
  // (such as when recovering from a renderer crash). Need to transfer
  // duplicates of all handles in case this happens, so that the original
  // handles can be shared again with the new process.
  base::ReadOnlySharedMemoryRegion read_only_region =
      last_foreground_time_region_->DuplicateReadOnlyRegion();
  // Duplicating the handle can fail for the same reason as above.
  if (read_only_region.IsValid()) {
    renderer_interface_->TransferSharedLastForegroundTime(
        std::move(read_only_region));
  }
}

void RenderProcessHostImpl::ResetChannelProxy() {
  renderer_variations_configuration_.reset();
  if (!channel_)
    return;

  channel_.reset();
  channel_connected_ = false;
}

void RenderProcessHostImpl::CreateMessageFilters() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
#if BUILDFLAG(IS_P2P_ENABLED)
  // TODO(crbug.com/40169214): Move this initialization out of
  // CreateMessageFilters().
  p2p_socket_dispatcher_host_ =
      std::make_unique<P2PSocketDispatcherHost>(GetID());
#endif  // BUILDFLAG(IS_P2P_ENABLED)
}

void RenderProcessHostImpl::BindCacheStorage(
    const network::CrossOriginEmbedderPolicy& cross_origin_embedder_policy,
    mojo::PendingRemote<network::mojom::CrossOriginEmbedderPolicyReporter>
        coep_reporter_remote,
    const network::DocumentIsolationPolicy& document_isolation_policy,
    mojo::PendingRemote<network::mojom::DocumentIsolationPolicyReporter>
        dip_reporter_remote,
    const storage::BucketLocator& bucket_locator,
    mojo::PendingReceiver<blink::mojom::CacheStorage> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  if (bucket_locator.storage_key.origin().opaque()) {
    // Opaque origins aren't valid for CacheStorage access (and serializing an
    // opaque StorageKey in QuotaDatabase hits a DCHECK), so drop the receiver
    // matching BindIndexedDB() below.
    return;
  }

  storage_partition_impl_->GetCacheStorageControl()->AddReceiver(
      cross_origin_embedder_policy, std::move(coep_reporter_remote),
      document_isolation_policy, std::move(dip_reporter_remote), bucket_locator,
      storage::mojom::CacheStorageOwner::kCacheAPI, std::move(receiver));
}

bool RenderProcessHostImpl::HasSuddenTerminationDisabler(
    blink::mojom::SuddenTerminationDisablerType disabler_type) {
  for (auto rfh_id : render_frame_host_id_set_) {
    if (RenderFrameHostImpl* rfh = RenderFrameHostImpl::FromID(rfh_id)) {
      if (rfh->GetSuddenTerminationDisablerState(disabler_type)) {
        return true;
      }
    }
  }
  return false;
}

void RenderProcessHostImpl::BindIndexedDB(
    const blink::StorageKey& storage_key,
    BucketContext& bucket_context,
    mojo::PendingReceiver<blink::mojom::IDBFactory> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  if (storage_key.origin().opaque()) {
    // Opaque origins aren't valid for IndexedDB access, so we won't bind
    // |receiver| to |indexed_db_factory_|.  Return early here which
    // will cause |receiver| to be freed.  When |receiver| is
    // freed, we expect the pipe on the client will be closed.
    return;
  }

  storage_partition_impl_->BindIndexedDB(
      storage::BucketLocator::ForDefaultBucket(storage_key),
      bucket_context.GetBucketClientInfo(), std::move(receiver));
}

void RenderProcessHostImpl::BindBucketManagerHost(
    base::WeakPtr<BucketContext> bucket_context,
    mojo::PendingReceiver<blink::mojom::BucketManagerHost> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  storage_partition_impl_->GetBucketManager()->BindReceiver(
      std::move(bucket_context), std::move(receiver),
      mojo::GetBadMessageCallback());
}

void RenderProcessHostImpl::CrashHungProcess() {
  shutdown_exit_code_ = RESULT_CODE_HUNG;
  child_process_->CrashHungProcess();
}

void RenderProcessHostImpl::BindFileSystemManager(
    const blink::StorageKey& storage_key,
    mojo::PendingReceiver<blink::mojom::FileSystemManager> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  // Note, the base::Unretained() is safe because the target object has an IO
  // thread deleter and the callback is also targeting the IO thread.
  GetIOThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(&FileSystemManagerImpl::BindReceiver,
                     base::Unretained(file_system_manager_impl_.get()),
                     storage_key, std::move(receiver)));
}

void RenderProcessHostImpl::BindFileSystemAccessManager(
    const blink::StorageKey& storage_key,
    mojo::PendingReceiver<blink::mojom::FileSystemAccessManager> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  // This code path is only for workers, hence always pass in
  // IPC::mojom::kRoutingIdNone as frame ID. Frames themselves go through
  // RenderFrameHostImpl instead.
  auto* manager = storage_partition_impl_->GetFileSystemAccessManager();
  manager->BindReceiver(FileSystemAccessManagerImpl::BindingContext(
                            storage_key,
                            // TODO(crbug.com/41473757): Obtain and use a better
                            // URL for workers instead of the origin as source
                            // url. This URL will be used for SafeBrowsing
                            // checks and for the Quarantine Service.
                            storage_key.origin().GetURL(), GetDeprecatedID(),
                            storage_key.IsThirdPartyContext()),
                        std::move(receiver));
}

void RenderProcessHostImpl::BindFileBackedBlobFactory(
    const url::Origin& origin,
    mojo::PendingReceiver<blink::mojom::FileBackedBlobFactory> receiver) {
  if (!file_backed_blob_factory_) {
    file_backed_blob_factory_ =
        std::make_unique<FileBackedBlobFactoryWorkerImpl>(browser_context_,
                                                          GetID());
  }
  file_backed_blob_factory_->BindReceiver(std::move(receiver), origin.GetURL());
}

void RenderProcessHostImpl::GetSandboxedFileSystemForBucket(
    const storage::BucketLocator& bucket,
    const std::vector<std::string>& directory_path_components,
    blink::mojom::FileSystemAccessManager::GetSandboxedFileSystemCallback
        callback) {
  auto* manager = storage_partition_impl_->GetFileSystemAccessManager();
  manager->GetSandboxedFileSystem(
      FileSystemAccessManagerImpl::BindingContext(
          bucket.storage_key,
          // TODO(crbug.com/41473757): Obtain and use a better
          // URL for workers instead of the origin as source url.
          // This URL will be used for SafeBrowsing checks and for
          // the Quarantine Service.
          bucket.storage_key.origin().GetURL(), GetDeprecatedID(),
          bucket.storage_key.IsThirdPartyContext()),
      bucket, directory_path_components, std::move(callback));
}

void RenderProcessHostImpl::BindRestrictedCookieManagerForServiceWorker(
    const blink::StorageKey& storage_key,
    mojo::PendingReceiver<network::mojom::RestrictedCookieManager> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);

  // TODO(crbug.com/390003764): Consider whether/how to apply devtools cookies
  // setting overrides for a service worker
  // TODO(crbug.com/40247160): Consider whether/how to get cookie setting
  // overrides for a service worker.
  storage_partition_impl_->CreateRestrictedCookieManager(
      network::mojom::RestrictedCookieManagerRole::SCRIPT, storage_key.origin(),
      storage_key.ToPartialNetIsolationInfo(),
      /*is_service_worker=*/true, GetDeprecatedID(), IPC::mojom::kRoutingIdNone,
      /*prefer_bound_cookie_context=*/false,
      /*cookie_setting_overrides=*/net::CookieSettingOverrides(),
      /*devtools_cookie_setting_overrides=*/net::CookieSettingOverrides(),
      std::move(receiver),
      storage_partition_impl_->CreateCookieAccessObserverForServiceWorker());
}

void RenderProcessHostImpl::BindVideoDecodePerfHistory(
    mojo::PendingReceiver<media::mojom::VideoDecodePerfHistory> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  GetBrowserContext()->GetVideoDecodePerfHistory()->BindReceiver(
      std::move(receiver));
}

void RenderProcessHostImpl::BindWebrtcVideoPerfHistory(
    mojo::PendingReceiver<media::mojom::WebrtcVideoPerfHistory> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  BrowserContextImpl::From(GetBrowserContext())
      ->GetWebrtcVideoPerfHistory()
      ->BindReceiver(std::move(receiver));
}

void RenderProcessHostImpl::BindQuotaManagerHost(
    const blink::StorageKey& storage_key,
    mojo::PendingReceiver<blink::mojom::QuotaManagerHost> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  storage_partition_impl_->GetQuotaContext()->BindQuotaManagerHost(
      storage_key, std::move(receiver));
}

void RenderProcessHostImpl::CreateLockManager(
    const blink::StorageKey& storage_key,
    mojo::PendingReceiver<blink::mojom::LockManager> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);

  base::UnguessableToken token = base::UnguessableToken::Create();
  storage_partition_impl_->BindLockManager(storage_key, token,
                                           std::move(receiver));
}

void RenderProcessHostImpl::CreatePermissionService(
    const url::Origin& origin,
    mojo::PendingReceiver<blink::mojom::PermissionService> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);

  if (!permission_service_context_) {
    permission_service_context_ =
        std::make_unique<PermissionServiceContext>(this);
  }

  permission_service_context_->CreateServiceForWorker(origin,
                                                      std::move(receiver));
}

void RenderProcessHostImpl::CreatePaymentManagerForOrigin(
    const url::Origin& origin,
    mojo::PendingReceiver<payments::mojom::PaymentManager> receiver) {
  storage_partition_impl_->GetPaymentAppContext()
      ->CreatePaymentManagerForOrigin(origin, std::move(receiver));
}

void RenderProcessHostImpl::CreateNotificationService(
    GlobalRenderFrameHostId rfh_id,
    const RenderProcessHost::NotificationServiceCreatorType creator_type,
    const blink::StorageKey& storage_key,
    mojo::PendingReceiver<blink::mojom::NotificationService> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  RenderFrameHost* rfh = RenderFrameHost::FromID(rfh_id);
  WeakDocumentPtr weak_document_ptr =
      rfh ? rfh->GetWeakDocumentPtr() : WeakDocumentPtr();
  switch (creator_type) {
    case RenderProcessHost::NotificationServiceCreatorType::kServiceWorker:
    case RenderProcessHost::NotificationServiceCreatorType::kSharedWorker:
    case RenderProcessHost::NotificationServiceCreatorType::kDedicatedWorker: {
      storage_partition_impl_->GetPlatformNotificationContext()->CreateService(
          this, storage_key, /*document_url=*/GURL(), weak_document_ptr,
          creator_type, std::move(receiver));
      break;
    }
    case RenderProcessHost::NotificationServiceCreatorType::kDocument: {
      CHECK(rfh);

      storage_partition_impl_->GetPlatformNotificationContext()->CreateService(
          this, storage_key, rfh->GetLastCommittedURL(), weak_document_ptr,
          creator_type, std::move(receiver));
      break;
    }
  }
}

#if BUILDFLAG(IS_CHROMEOS)
void RenderProcessHostImpl::ReinitializeLogging(
    uint32_t logging_dest,
    base::ScopedFD log_file_descriptor) {
  auto logging_settings = mojom::LoggingSettings::New();
  logging_settings->logging_dest = logging_dest;
  logging_settings->log_file_descriptor =
      mojo::PlatformHandle(std::move(log_file_descriptor));
  child_process_->ReinitializeLogging(std::move(logging_settings));
}
#endif  // BUILDFLAG(IS_CHROMEOS)

void RenderProcessHostImpl::SetBatterySaverMode(
    bool battery_saver_mode_enabled) {
  child_process_->SetBatterySaverMode(battery_saver_mode_enabled);
}

#if BUILDFLAG(ENABLE_OOP_VIDEO_DECODER)
void RenderProcessHostImpl::CreateOOPVideoDecoder(
    mojo::PendingReceiver<media::mojom::VideoDecoder> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  if (!video_decoder_factory_remote_.is_bound()) {
    auto creation_cb = GetVideoDecoderFactoryCreationCB();
    if (creation_cb.is_null()) {
      mojo::PendingRemote<viz::mojom::Gpu> gpu_remote;
      if (!oop_video_decoder_gpu_client_) {
        mojo::PendingReceiver<viz::mojom::Gpu> gpu_receiver =
            gpu_remote.InitWithNewPipeAndPassReceiver();
        oop_video_decoder_gpu_client_ = content::CreateGpuClient(
            std::move(gpu_receiver), viz::mojom::GpuClientType::kOOPVD);
      } else {
        oop_video_decoder_gpu_client_->Add(
            gpu_remote.InitWithNewPipeAndPassReceiver());
      }
      LaunchOOPVideoDecoderFactory(
          video_decoder_factory_remote_.BindNewPipeAndPassReceiver(),
          std::move(gpu_remote));
    } else {
      creation_cb.Run(
          video_decoder_factory_remote_.BindNewPipeAndPassReceiver());
    }

    video_decoder_factory_remote_.set_disconnect_handler(
        base::BindOnce(&RenderProcessHostImpl::ResetVideoDecoderFactory,
                       instance_weak_factory_.GetWeakPtr()));
  }

  CHECK(video_decoder_factory_remote_.is_bound());

  mojo::PendingRemote<media::mojom::VideoDecoderTracker> tracker_remote;
  video_decoder_trackers_.Add(this,
                              tracker_remote.InitWithNewPipeAndPassReceiver());
  video_decoder_factory_remote_->CreateVideoDecoderWithTracker(
      std::move(receiver), std::move(tracker_remote));
  if (video_decoder_factory_reset_timer_.IsRunning()) {
    // |video_decoder_factory_reset_timer_| has been started to eventually
    // reset() the |video_decoder_factory_remote_|. Now that we got a request
    // to create a VideoDecoder before the timer triggered, we can stop it so
    // that the utility process associated with the
    // |video_decoder_factory_remote_| doesn't die.
    video_decoder_factory_reset_timer_.Stop();
    InvokeVideoDecoderEventCB(VideoDecoderEvent::kFactoryResetTimerStopped);
  }
}

void RenderProcessHostImpl::OnVideoDecoderDisconnected() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);

  if (video_decoder_trackers_.empty()) {
    // All VideoDecoders have disconnected. Let's reset() the
    // |video_decoder_factory_remote_| so that the corresponding utility process
    // gets terminated. Note that we don't reset() immediately. Instead, we wait
    // a little bit in case a request to create another VideoDecoder comes in.
    // That way, we don't unnecessarily tear down the video decoder process just
    // to create another one almost immediately. We chose 3 seconds because it
    // seemed "reasonable."
    constexpr base::TimeDelta kTimeToResetVideoDecoderFactory =
        base::Seconds(3);
    video_decoder_factory_reset_timer_.Start(
        FROM_HERE, kTimeToResetVideoDecoderFactory,
        base::BindOnce(&RenderProcessHostImpl::ResetVideoDecoderFactory,
                       instance_weak_factory_.GetWeakPtr()));
    InvokeVideoDecoderEventCB(VideoDecoderEvent::kAllDecodersDisconnected);
  }
}

void RenderProcessHostImpl::ResetVideoDecoderFactory() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);

  video_decoder_factory_remote_.reset();

  // Note that |video_decoder_trackers_| should be empty if
  // ResetVideoDecoderFactory() was called because
  // |video_decoder_factory_reset_timer_| fired. Otherwise, there's no
  // guarantee about its contents. For example, maybe
  // ResetVideoDecoderFactory() got called because the video decoder
  // process crashed and we got the disconnection notification for
  // |video_decoder_factory_remote_| before the disconnection
  // notification for any of the elements in |video_decoder_trackers_|.
  video_decoder_trackers_.Clear();

  if (video_decoder_factory_reset_timer_.IsRunning()) {
    video_decoder_factory_reset_timer_.Stop();
    InvokeVideoDecoderEventCB(VideoDecoderEvent::kFactoryResetTimerStopped);
  }
}

void RenderProcessHostImpl::SetVideoDecoderFactoryCreationCBForTesting(
    VideoDecoderFactoryCreationCB callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  GetVideoDecoderFactoryCreationCB() = callback;
}

void RenderProcessHostImpl::SetVideoDecoderEventCBForTesting(
    VideoDecoderEventCB callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  GetVideoDecoderEventCB() = callback;
}
#endif  // BUILDFLAG(ENABLE_OOP_VIDEO_DECODER)

base::ScopedClosureRunner RenderProcessHostImpl::DelayProcessShutdown(
    const base::TimeDelta& subframe_shutdown_timeout,
    const base::TimeDelta& unload_handler_timeout,
    const SiteInfo& site_info) {
  // No need to delay shutdown if the process is already shutting down.
  if (AreRefCountsDisabled() || deleting_soon_ || fast_shutdown_started_) {
    return base::ScopedClosureRunner();
  }

  shutdown_delay_ref_count_++;

  // Add to the delayed-shutdown tracker with the site that triggered the delay.
  if (ShouldDelayProcessShutdown() && ShouldTrackProcessForSite(site_info)) {
    SiteProcessCountTracker* delayed_shutdown_tracker =
        SiteProcessCountTracker::GetInstance(
            GetBrowserContext(),
            content::kDelayedShutdownSiteProcessCountTrackerKey);

    delayed_shutdown_tracker->IncrementSiteProcessCount(site_info, GetID());
  }

  // Create a callback shared between the delayed task and the returned
  // ScopedClosureRunner. Since callbacks are internally ref-counted, the
  // `base::OwnedRef` boolean is shared between both paths to ensure the
  // cancellation logic runs exactly once (whether triggered by the timeout or
  // the runner).
  auto callback = base::BindRepeating(
      &RenderProcessHostImpl::CancelProcessShutdownDelay,
      instance_weak_factory_.GetWeakPtr(), site_info, base::OwnedRef(false));

  // Don't delay shutdown longer than the maximum delay for renderer process,
  // enforced for security reasons (https://crbug.com/1177674).
  GetUIThreadTaskRunner({})->PostDelayedTask(
      FROM_HERE, callback,
      std::min(subframe_shutdown_timeout + unload_handler_timeout,
               kKeepAliveHandleFactoryTimeout));

  time_spent_running_unload_handlers_ = unload_handler_timeout;

  return base::ScopedClosureRunner(callback);
}

bool RenderProcessHostImpl::IsProcessShutdownDelayedForTesting() {
  SiteProcessCountTracker* delayed_shutdown_tracker =
      SiteProcessCountTracker::GetInstance(
          GetBrowserContext(),
          content::kDelayedShutdownSiteProcessCountTrackerKey);

  return delayed_shutdown_tracker->ContainsHost(GetID());
}

std::string
RenderProcessHostImpl::GetInfoForBrowserContextDestructionCrashReporting() {
  std::string ret = " pl='" + GetProcessLock().ToString() + "'";

  if (HostHasNotBeenUsed())
    ret += " hnbu";

  if (IsSpare()) {
    ret += " spr";
  }

  if (delayed_cleanup_needed_)
    ret += " dcn";

  if (keep_alive_ref_count_ != 0) {
    CHECK(IsKeepAliveRefCountAllowed());
    ret += " karc=" + base::NumberToString(keep_alive_ref_count_);
  }

  if (shutdown_delay_ref_count_ != 0)
    ret += " sdrc=" + base::NumberToString(shutdown_delay_ref_count_);

  if (worker_ref_count_ != 0)
    ret += " wrc=" + base::NumberToString(worker_ref_count_);

  if (pending_reuse_ref_count_ != 0) {
    ret += " prrc=" + base::NumberToString(pending_reuse_ref_count_);
  }

  if (!listeners_.IsEmpty()) {
    ret += " lsn=" + base::NumberToString(listeners_.size());

    base::IDMap<IPC::Listener*>::Iterator<IPC::Listener> it(&listeners_);
    IPC::Listener* example_listener = it.GetCurrentValue();
    ret += "[" + example_listener->ToDebugString() + "]";
  }

  if (deleting_soon_)
    ret += " ds";

  return ret;
}

#if BUILDFLAG(CLANG_PROFILING_INSIDE_SANDBOX)
void RenderProcessHostImpl::DumpProfilingData(base::OnceClosure callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  GetRendererInterface()->WriteClangProfilingProfile(std::move(callback));
}
#endif

void RenderProcessHostImpl::WriteIntoTrace(
    perfetto::TracedProto<perfetto::protos::pbzero::RenderProcessHost> proto)
    const {
  proto->set_id(GetDeprecatedID());
  proto->set_process_lock(GetProcessLock().ToString());
  proto.Set(TraceProto::kBrowserContext, browser_context_.get());

  // Pid() can be called only on valid process, so we should check for this
  // before accessing it. In addition, Pid() should only be read once the
  // process has finished starting.
  // TODO(ssid): Consider moving this to ChildProcessLauncher proto field.
  if (child_process_launcher_ && !child_process_launcher_->IsStarting()) {
    const base::Process& process = child_process_launcher_->GetProcess();
    if (process.IsValid())
      proto->set_child_process_id(process.Pid());
  }

  perfetto::TracedDictionary dict = std::move(proto).AddDebugAnnotations();
  // Can be null in the unittests.
  if (ChildProcessSecurityPolicyImpl::GetInstance())
    dict.Add("process_lock", GetProcessLock().ToString());
}

void RenderProcessHostImpl::CreateEmbeddedFrameSinkProvider(
    mojo::PendingReceiver<blink::mojom::EmbeddedFrameSinkProvider> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  if (!embedded_frame_sink_provider_) {
    // The client id gets converted to a uint32_t in FrameSinkId.
    uint32_t renderer_client_id =
        base::checked_cast<uint32_t>(id_.GetUnsafeValue());
    embedded_frame_sink_provider_ =
        std::make_unique<EmbeddedFrameSinkProviderImpl>(
            GetHostFrameSinkManager(), renderer_client_id);
  }
  embedded_frame_sink_provider_->Add(std::move(receiver));
}

void RenderProcessHostImpl::BindCompositingModeReporter(
    mojo::PendingReceiver<viz::mojom::CompositingModeReporter> receiver) {
  BrowserMainLoop::GetInstance()->GetCompositingModeReporter(
      std::move(receiver));
}

void RenderProcessHostImpl::CreateDomStorageProvider(
    mojo::PendingReceiver<blink::mojom::DomStorageProvider> receiver) {
  CHECK(!dom_storage_provider_receiver_.is_bound(), base::NotFatalUntil::M152);
  dom_storage_provider_receiver_.Bind(std::move(receiver));
}

void RenderProcessHostImpl::BindMediaInterfaceProxy(
    mojo::PendingReceiver<media::mojom::InterfaceFactory> receiver) {
  if (!media_interface_proxy_) {
    media_interface_proxy_ =
        std::make_unique<FramelessMediaInterfaceProxy>(this);
  }
  media_interface_proxy_->Add(std::move(receiver));
}

void RenderProcessHostImpl::BindVideoEncoderMetricsProvider(
    mojo::PendingReceiver<media::mojom::VideoEncoderMetricsProvider> receiver) {
  media::MojoVideoEncoderMetricsProviderService::Create(ukm::NoURLSourceId(),
                                                        std::move(receiver));
}

void RenderProcessHostImpl::BindAecDumpManager(
    mojo::PendingReceiver<blink::mojom::AecDumpManager> receiver) {
  aec_dump_manager_.AddReceiver(std::move(receiver));
}

void RenderProcessHostImpl::BindPushMessaging(
    const blink::StorageKey& storage_key,
    mojo::PendingReceiver<blink::mojom::PushMessaging> receiver) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  push_messaging_manager_->AddPushMessagingReceiver(std::move(receiver),
                                                    storage_key);
}

#if BUILDFLAG(IS_P2P_ENABLED)
void RenderProcessHostImpl::BindP2PSocketManager(
    net::NetworkAnonymizationKey anonymization_key,
    mojo::PendingReceiver<network::mojom::P2PSocketManager> receiver,
    GlobalRenderFrameHostId render_frame_host_id) {
  p2p_socket_dispatcher_host_->BindReceiver(
      *this, std::move(receiver), anonymization_key, render_frame_host_id);
}
#endif  // BUILDFLAG(IS_P2P_ENABLED)

void RenderProcessHostImpl::CreateMediaLogRecordHost(
    mojo::PendingReceiver<content::mojom::MediaInternalLogRecords> receiver) {
  content::MediaInternals::CreateMediaLogRecords(GetDeprecatedID(),
                                                 std::move(receiver));
}

#if BUILDFLAG(ENABLE_PLUGINS)
void RenderProcessHostImpl::BindPluginRegistry(
    mojo::PendingReceiver<blink::mojom::PluginRegistry> receiver) {
  if (!plugin_registry_) {
    plugin_registry_ = std::make_unique<PluginRegistryImpl>(GetID());
  }
  plugin_registry_->Bind(std::move(receiver));
}
#endif

#if BUILDFLAG(IS_FUCHSIA)
void RenderProcessHostImpl::BindMediaCodecProvider(
    mojo::PendingReceiver<media::mojom::FuchsiaMediaCodecProvider> receiver) {
  if (!media_codec_provider_) {
    media_codec_provider_ = std::make_unique<FuchsiaMediaCodecProviderImpl>();
  }
  media_codec_provider_->AddReceiver(std::move(receiver));
}
#endif

void RenderProcessHostImpl::BindDomStorage(
    mojo::PendingReceiver<blink::mojom::DomStorage> receiver,
    mojo::PendingRemote<blink::mojom::DomStorageClient> client) {
  const DomStorageBinder& binder = GetDomStorageBinder();
  if (binder) {
    binder.Run(this, std::move(receiver));
    return;
  }

  dom_storage_receiver_ids_.insert(storage_partition_impl_->BindDomStorage(
      id_.GetUnsafeValue(), std::move(receiver), std::move(client)));

  // Renderers only use this interface to send a single BindDomStorage message,
  // so we can tear down the receiver now.
  dom_storage_provider_receiver_.reset();
}

void RenderProcessHostImpl::RegisterCoordinatorClient(
    mojo::PendingReceiver<memory_instrumentation::mojom::Coordinator> receiver,
    mojo::PendingRemote<memory_instrumentation::mojom::ClientProcess>
        client_process) {
  // Intentionally disallow non-browser processes from getting a Coordinator.
  receiver.reset();

  if (!GetProcess().IsValid()) {
    // If the process dies before we get this message. we have no valid PID
    // and there's nothing to register.
    return;
  }

  base::trace_event::MemoryDumpManager::GetInstance()
      ->GetDumpThreadTaskRunner()
      ->PostTask(
          FROM_HERE,
          base::BindOnce(
              [](mojo::PendingReceiver<
                     memory_instrumentation::mojom::Coordinator> receiver,
                 mojo::PendingRemote<
                     memory_instrumentation::mojom::ClientProcess>
                     client_process,
                 base::ProcessId pid) {
                GetMemoryInstrumentationRegistry()->RegisterClientProcess(
                    std::move(receiver), std::move(client_process),
                    memory_instrumentation::mojom::ProcessType::RENDERER, pid,
                    /*service_name=*/std::nullopt);
              },
              std::move(receiver), std::move(client_process),
              GetProcess().Pid()));

  coordinator_connector_receiver_.reset();
}

void RenderProcessHostImpl::OnMemoryPressureLevelUpdated(
    base::MemoryPressureLevel memory_pressure_level) {
  // Match the existing behavior of only sending the memory pressure level on
  // select platforms.
  // TODO(pmonette): Enable for all platforms.
#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CASTOS) || BUILDFLAG(IS_FUCHSIA)
  child_process_->OnMemoryPressure(memory_pressure_level);
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CASTOS) ||
        // BUILDFLAG(IS_FUCHSIA)
}

void RenderProcessHostImpl::CreateRendererHost(
    mojo::PendingAssociatedReceiver<mojom::RendererHost> receiver) {
  renderer_host_receiver_.Bind(std::move(receiver));
}

int RenderProcessHostImpl::GetNextRoutingID() {
  return widget_helper_->GetNextRoutingID();
}

void RenderProcessHostImpl::BindReceiver(
    mojo::GenericPendingReceiver receiver) {
  child_process_->BindReceiver(std::move(receiver));
}

std::unique_ptr<base::PersistentMemoryAllocator>
RenderProcessHostImpl::TakeMetricsAllocator() {
  return std::move(metrics_allocator_);
}

const base::TimeTicks& RenderProcessHostImpl::GetLastInitTime() {
  return last_init_time_;
}

base::Process::Priority RenderProcessHostImpl::GetPriority() const {
  return priority_.GetProcessPriority();
}

void RenderProcessHostImpl::IncrementKeepAliveRefCount(uint64_t handle_id) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  CHECK(!are_ref_counts_disabled_);
  CHECK(!deleting_soon_);
  CHECK(IsKeepAliveRefCountAllowed());
  ++keep_alive_ref_count_;
  CHECK(!keep_alive_start_times_.contains(handle_id),
        base::NotFatalUntil::M152);
  keep_alive_start_times_[handle_id] = base::Time::Now();
}

bool RenderProcessHostImpl::AreAllRefCountsZero() {
  if (!IsKeepAliveRefCountAllowed()) {
    CHECK_EQ(keep_alive_ref_count_, 0);
  }
  return keep_alive_ref_count_ == 0 && worker_ref_count_ == 0 &&
         shutdown_delay_ref_count_ == 0 && pending_reuse_ref_count_ == 0 &&
         navigation_state_keepalive_count_ == 0;
}

void RenderProcessHostImpl::DecrementKeepAliveRefCount(uint64_t handle_id) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  CHECK(!are_ref_counts_disabled_);
  CHECK(IsKeepAliveRefCountAllowed());
  CHECK_GT(keep_alive_ref_count_, 0);
  --keep_alive_ref_count_;
  CHECK(keep_alive_start_times_.contains(handle_id), base::NotFatalUntil::M152);
  keep_alive_start_times_.erase(handle_id);
  if (AreAllRefCountsZero())
    Cleanup();
}

void RenderProcessHostImpl::IncrementPendingReuseRefCount() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  CHECK(!are_ref_counts_disabled_);
  CHECK(!deleting_soon_);
  ++pending_reuse_ref_count_;
}

void RenderProcessHostImpl::DecrementPendingReuseRefCount() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  CHECK(!are_ref_counts_disabled_);
  CHECK_GT(pending_reuse_ref_count_, 0);
  --pending_reuse_ref_count_;
  if (AreAllRefCountsZero()) {
    Cleanup();
  }
}

int RenderProcessHostImpl::GetPendingReuseRefCountForTesting() const {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  CHECK(!are_ref_counts_disabled_);
  CHECK(!deleting_soon_);
  return pending_reuse_ref_count_;
}

base::TimeTicks RenderProcessHostImpl::GetProcessLaunchedTime() const {
  return process_launched_time_;
}

const RenderProcessHost::StartupTimings&
RenderProcessHostImpl::GetStartupTimings() const {
  return startup_timings_;
}

std::string RenderProcessHostImpl::GetKeepAliveDurations() const {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  std::stringstream result;
  base::Time now = base::Time::Now();
  result << keep_alive_start_times_.size() << " uid/time-deltas:";
  for (auto entry : keep_alive_start_times_)
    result << " " << entry.first << "/" << (now - entry.second);
  result << ".";
  return result.str();
}

size_t RenderProcessHostImpl::GetShutdownDelayRefCount() const {
  return shutdown_delay_ref_count_;
}

void RenderProcessHostImpl::IncrementNavigationStateKeepAliveCount() {
  CHECK(!are_ref_counts_disabled_);
  navigation_state_keepalive_count_++;
}

void RenderProcessHostImpl::DecrementNavigationStateKeepAliveCount() {
  CHECK(!are_ref_counts_disabled_);
  CHECK_GT(navigation_state_keepalive_count_, 0);
  navigation_state_keepalive_count_--;
  if (navigation_state_keepalive_count_ == 0) {
    Cleanup();
  }
}

int RenderProcessHostImpl::GetRenderFrameHostCount() const {
  return render_frame_host_id_set_.size();
}

void RenderProcessHostImpl::ForEachRenderFrameHost(
    base::FunctionRef<void(RenderFrameHost*)> on_render_frame_host) {
  // TODO(crbug.com/40487508): This is also implemented in
  // MockRenderProcessHost. When changing something here, don't forget to
  // consider whether that change is also needed in
  // MockRenderProcessHost::ForEachRenderFrameHost().
  for (auto rfh_id : render_frame_host_id_set_) {
    RenderFrameHostImpl* rfh = RenderFrameHostImpl::FromID(rfh_id);
    // Note that some RenderFrameHosts in the set may not be found by FromID if
    // we get here during their destructor (e.g., while deleting their subframe
    // RenderFrameHosts).
    if (!rfh)
      continue;

    // Speculative RFHs are not exposed to //content embedders, so we have to
    // explicitly check them here to avoid leaks.
    if (rfh->lifecycle_state() ==
        RenderFrameHostLifecycleStateImpl::kSpeculative) {
      continue;
    }
    on_render_frame_host(rfh);
  }
}

void RenderProcessHostImpl::RegisterRenderFrameHost(
    const GlobalRenderFrameHostId& render_frame_host_id,
    bool is_outermost_main_frame) {
  CHECK(!render_frame_host_id_set_.contains(render_frame_host_id),
        base::NotFatalUntil::M152);

  if (is_outermost_main_frame) {
    ++outermost_main_frame_count_;
    max_outermost_main_frames_ =
        std::max(max_outermost_main_frames_, outermost_main_frame_count_);
  }

  render_frame_host_id_set_.insert(render_frame_host_id);
  RenderFrameHostImpl* rfh = RenderFrameHostImpl::FromID(render_frame_host_id);
  rfh->SetPrerenderStateChangedCallback(base::BindRepeating(
      &RenderProcessHostImpl::OnRenderFrameHostPrerenderStateChanged,
      instance_weak_factory_.GetWeakPtr()));
  rfh->SetPrewarmedSpeculativeStateChangedCallback(base::BindRepeating(
      &RenderProcessHostImpl::OnRenderFrameHostPrewarmedSpeculativeStateChanged,
      instance_weak_factory_.GetWeakPtr()));
}

void RenderProcessHostImpl::UnregisterRenderFrameHost(
    const GlobalRenderFrameHostId& render_frame_host_id,
    bool is_outermost_main_frame) {
  // TODO(crbug.com/544783227): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(render_frame_host_id_set_.contains(render_frame_host_id));
  render_frame_host_id_set_.erase(render_frame_host_id);
  prerendering_frame_host_id_set_.erase(render_frame_host_id);
  prewarmed_speculative_frame_host_id_set_.erase(render_frame_host_id);
  if (is_outermost_main_frame) {
    CHECK_NE(outermost_main_frame_count_, 0u);
    --outermost_main_frame_count_;
  }
}

void RenderProcessHostImpl::GrantRendererProcessCapability(
    blink::RendererProcessCapability capability) {
  CHECK(blink::IsValidRendererProcessCapability(capability));
  const uint32_t mask = blink::RendererProcessCapabilityMask(capability);
  granted_renderer_process_capabilities_ |= mask;
  if (renderer_process_security_state_) {
    renderer_process_security_state_->WritableRef().fetch_or(
        mask, std::memory_order_release);
  }
}

void RenderProcessHostImpl::OnRenderFrameHostPrerenderStateChanged(
    const GlobalRenderFrameHostId& render_frame_host_id,
    bool is_prerendering) {
  CHECK(render_frame_host_id_set_.contains(render_frame_host_id));
  if (is_prerendering) {
    CHECK(!prewarmed_speculative_frame_host_id_set_.contains(
        render_frame_host_id));
    prerendering_frame_host_id_set_.insert(render_frame_host_id);
  } else {
    prerendering_frame_host_id_set_.erase(render_frame_host_id);
  }
}

void RenderProcessHostImpl::OnRenderFrameHostPrewarmedSpeculativeStateChanged(
    const GlobalRenderFrameHostId& render_frame_host_id,
    bool is_prewarmed_speculative) {
  CHECK(render_frame_host_id_set_.contains(render_frame_host_id));
  if (is_prewarmed_speculative) {
    CHECK(!prerendering_frame_host_id_set_.contains(render_frame_host_id));
    prewarmed_speculative_frame_host_id_set_.insert(render_frame_host_id);
  } else {
    prewarmed_speculative_frame_host_id_set_.erase(render_frame_host_id);
  }
}

void RenderProcessHostImpl::IncrementWorkerRefCount() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  CHECK(!are_ref_counts_disabled_);
  CHECK(!deleting_soon_);
  ++worker_ref_count_;
}

void RenderProcessHostImpl::DecrementWorkerRefCount() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  CHECK(!are_ref_counts_disabled_);
  CHECK_GT(worker_ref_count_, 0);
  --worker_ref_count_;
  if (AreAllRefCountsZero())
    Cleanup();
}

void RenderProcessHostImpl::DisableRefCounts() {
  TRACE_EVENT("shutdown", "RenderProcessHostImpl::DisableRefCounts",
              ChromeTrackEvent::kRenderProcessHost, *this);

  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);

  if (are_ref_counts_disabled_)
    return;
  are_ref_counts_disabled_ = true;

  keep_alive_ref_count_ = 0;
  worker_ref_count_ = 0;
  shutdown_delay_ref_count_ = 0;
  pending_reuse_ref_count_ = 0;
  navigation_state_keepalive_count_ = 0;

  // Cleaning up will also remove this from the SpareRenderProcessHostManager.
  // (in this case |keep_alive_ref_count_| would be 0 even before).
  Cleanup();
}

bool RenderProcessHostImpl::AreRefCountsDisabled() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  return are_ref_counts_disabled_;
}

mojom::Renderer* RenderProcessHostImpl::GetRendererInterface() {
  return renderer_interface_.get();
}

mojom::RendererVariationsConfiguration*
RenderProcessHostImpl::GetRendererVariationsConfiguration() {
  if (!channel_) {
    return nullptr;
  }
  if (!renderer_variations_configuration_.is_bound()) {
    channel_->GetRemoteAssociatedInterface(&renderer_variations_configuration_);
  }
  return renderer_variations_configuration_.get();
}

blink::mojom::CallStackGenerator*
RenderProcessHostImpl::GetJavaScriptCallStackGeneratorInterface() {
  if (!javascript_call_stack_generator_interface_.is_bound()) {
    BindReceiver(javascript_call_stack_generator_interface_
                     .BindNewPipeAndPassReceiver());
    javascript_call_stack_generator_interface_.reset_on_disconnect();
  }
  return javascript_call_stack_generator_interface_.get();
}

ProcessLock RenderProcessHostImpl::GetProcessLock() const {
  return ChildProcessSecurityPolicyImpl::GetInstance()->GetProcessLock(GetID());
}

bool RenderProcessHostImpl::MayReuseHost() {
  return GetContentClient()->browser()->MayReuseHost(this);
}

bool RenderProcessHostImpl::IsUnused() {
  return GetProcessLock().is_unused();
}

void RenderProcessHostImpl::SetIsUsed() {
  ChildProcessSecurityPolicyImpl::GetInstance()->SetProcessIsUsed(GetID());
}

void RenderProcessHostImpl::AddRoute(int32_t routing_id,
                                     IPC::Listener* listener) {
  TRACE_EVENT("shutdown", "RenderProcessHostImpl::AddRoute",
              ChromeTrackEvent::kRenderProcessHost, *this,
              [&](perfetto::EventContext ctx) {
                auto* proto = ctx.event<ChromeTrackEvent>()
                                  ->set_render_process_host_listener_changed();
                proto->set_routing_id(routing_id);
              });
  CHECK(!deleting_soon_);
  CHECK(!listeners_.Lookup(routing_id))
      << "Found Routing ID Conflict: " << routing_id;
  listeners_.AddWithID(listener, routing_id);
}

void RenderProcessHostImpl::RemoveRoute(int32_t routing_id) {
  TRACE_EVENT("shutdown", "RenderProcessHostImpl::RemoveRoute",
              ChromeTrackEvent::kRenderProcessHost, *this,
              [&](perfetto::EventContext ctx) {
                auto* proto = ctx.event<ChromeTrackEvent>()
                                  ->set_render_process_host_listener_changed();
                proto->set_routing_id(routing_id);
              });
  // TODO(crbug.com/541475235): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK(listeners_.Lookup(routing_id) != nullptr);
  listeners_.Remove(routing_id);
  Cleanup();
}

bool RenderProcessHostImpl::TakeStoredDataForFrameToken(
    const blink::LocalFrameToken& frame_token,
    int32_t& new_routing_id,
    base::UnguessableToken& devtools_frame_token,
    blink::DocumentToken& document_token,
    base::UnguessableToken& devtools_navigation_token,
    std::unique_ptr<base::UnguessableToken>& sandbox_origin_token) {
  return widget_helper_->TakeStoredDataForFrameToken(
      frame_token, new_routing_id, devtools_frame_token, document_token,
      devtools_navigation_token, sandbox_origin_token);
}

bool RenderProcessHostImpl::HasStoredDevToolsFrameToken(
    const base::UnguessableToken& devtools_frame_token) const {
  return widget_helper_->HasStoredDevToolsFrameToken(devtools_frame_token);
}

void RenderProcessHostImpl::AddObserver(RenderProcessHostObserver* observer) {
  observers_.AddObserver(observer);
}

void RenderProcessHostImpl::RemoveObserver(
    RenderProcessHostObserver* observer) {
  observers_.RemoveObserver(observer);
}

void RenderProcessHostImpl::AddInternalObserver(
    RenderProcessHostInternalObserver* observer) {
  internal_observers_.AddObserver(observer);
}

void RenderProcessHostImpl::RemoveInternalObserver(
    RenderProcessHostInternalObserver* observer) {
  internal_observers_.RemoveObserver(observer);
}

void RenderProcessHostImpl::ShutdownForBadMessage(
    CrashReportMode crash_report_mode) {
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(switches::kDisableKillAfterBadIPC))
    return;

  if (run_renderer_in_process()) {
    // In single process mode it is better if we don't suicide but just
    // crash.
    NOTREACHED();
  }

  // We kill the renderer but don't include a NOTREACHED, because we want the
  // browser to try to survive when it gets illegal messages from the
  // renderer.
  Shutdown(RESULT_CODE_KILLED_BAD_MESSAGE);

  if (crash_report_mode == CrashReportMode::GENERATE_CRASH_DUMP) {
    // Set crash keys to understand renderer kills related to site isolation.
    ChildProcessSecurityPolicyImpl::GetInstance()->LogKilledProcessOriginLock(
        GetDeprecatedID());

    std::string site_isolation_mode;
    if (SiteIsolationPolicy::UseDedicatedProcessesForAllSites())
      site_isolation_mode += "spp ";
    if (SiteIsolationPolicy::UseDedicatedProcessesForAllSitesExceptAds()) {
      site_isolation_mode += "spp-ads ";
    }
    if (SiteIsolationPolicy::AreIsolatedOriginsEnabled())
      site_isolation_mode += "io ";
    if (SiteIsolationPolicy::IsStrictOriginIsolationEnabled())
      site_isolation_mode += "soi ";
    if (site_isolation_mode.empty())
      site_isolation_mode = "(none)";

    SCOPED_CRASH_KEY_STRING32("RPH.BadMessageKill", "isolation_mode",
                              site_isolation_mode);

    // Report a crash, since none will be generated by the killed renderer.
    base::debug::DumpWithoutCrashing();
  }
}

void RenderProcessHostImpl::UpdateClientPriority(
    RenderProcessHostPriorityClient* client) {
  CHECK(client, base::NotFatalUntil::M152);
  // CHECK-exclusion: This DCHECK has non-negligible performance impact in
  // production and better to not convert to a CHECK.
  DCHECK_EQ(1u, priority_clients_.count(client));
  UpdateProcessPriorityInputs();
}

int RenderProcessHostImpl::VisibleClientCount() {
  return visible_clients_;
}

unsigned int RenderProcessHostImpl::GetFrameDepth() {
  return frame_depth_;
}

bool RenderProcessHostImpl::GetIntersectsViewport() {
  return intersects_viewport_;
}

#if BUILDFLAG(IS_ANDROID)
void RenderProcessHostImpl::GraduateSpareToNormalRendererPriority() {
  if (has_spare_renderer_priority_) {
    has_spare_renderer_priority_ = false;
    UpdateProcessPriority();
  }
}

ChildProcessImportance RenderProcessHostImpl::GetEffectiveImportance() {
  return effective_importance_;
}

base::android::ChildBindingState
RenderProcessHostImpl::GetEffectiveChildBindingState() {
  if (child_process_launcher_) {
    return child_process_launcher_->GetEffectiveChildBindingState();
  }

  // If there is no ChildProcessLauncher this is the best default.
  return base::android::ChildBindingState::UNBOUND;
}

void RenderProcessHostImpl::DumpProcessStack() {
  if (child_process_launcher_)
    child_process_launcher_->DumpProcessStack();
}
#endif

void RenderProcessHostImpl::OnMediaStreamAdded() {
  CHECK_NE(media_stream_count_, std::numeric_limits<int>::max());
  ++media_stream_count_;

  if (media_stream_count_ == 1) {
    UpdateProcessPriority();
  }
}

void RenderProcessHostImpl::OnMediaStreamRemoved() {
  CHECK_GT(media_stream_count_, 0);
  --media_stream_count_;

  if (media_stream_count_ == 0) {
    UpdateProcessPriority();
  }
}

void RenderProcessHostImpl::OnForegroundServiceWorkerAdded() {
  CHECK_NE(foreground_service_worker_count_, std::numeric_limits<int>::max());
  foreground_service_worker_count_ += 1;

  if (foreground_service_worker_count_ == 1) {
    UpdateProcessPriority();
  }
}

void RenderProcessHostImpl::OnForegroundServiceWorkerRemoved() {
  CHECK_GT(foreground_service_worker_count_, 0);
  foreground_service_worker_count_ -= 1;

  if (foreground_service_worker_count_ == 0) {
    UpdateProcessPriority();
  }
}

void RenderProcessHostImpl::OnBoostForLoadingAdded() {
  CHECK_NE(boost_for_loading_count_, std::numeric_limits<int>::max());
  ++boost_for_loading_count_;
  if (boost_for_loading_count_ == 1) {
    UpdateProcessPriority();
  }
}

void RenderProcessHostImpl::OnBoostForLoadingRemoved() {
  CHECK_GT(boost_for_loading_count_, 0);
  --boost_for_loading_count_;
  if (boost_for_loading_count_ == 0) {
    UpdateProcessPriority();
  }
}

void RenderProcessHostImpl::OnBoostForBackgroundExecutionAdded() {
  ++boost_for_background_execution_count_;
  if (boost_for_background_execution_count_ == 1) {
    UpdateProcessPriority();
  }
}

void RenderProcessHostImpl::OnBoostForBackgroundExecutionRemoved() {
  CHECK_GT(boost_for_background_execution_count_, 0);
  --boost_for_background_execution_count_;
  if (boost_for_background_execution_count_ == 0) {
    UpdateProcessPriority();
  }
}

void RenderProcessHostImpl::OnImmersiveXrSessionStarted() {
  // TODO(https://crbug.com/397907158): Evaluate upgrading to CHECK.
  DUMP_WILL_BE_CHECK(!has_immersive_xr_session_);
  has_immersive_xr_session_ = true;
  UpdateProcessPriority();
}

void RenderProcessHostImpl::OnImmersiveXrSessionStopped() {
  // TODO(https://crbug.com/397907158): Evaluate upgrading to CHECK.
  DUMP_WILL_BE_CHECK(has_immersive_xr_session_);
  has_immersive_xr_session_ = false;
  UpdateProcessPriority();
}

bool RenderProcessHostImpl::HasImmersiveXrSessionForTesting() const {
  return has_immersive_xr_session_;
}

// static
void RenderProcessHostImpl::set_render_process_host_factory_for_testing(
    RenderProcessHostFactory* rph_factory) {
  g_render_process_host_factory_ = rph_factory;
}

// static
RenderProcessHostFactory*
RenderProcessHostImpl::get_render_process_host_factory_for_testing() {
  return g_render_process_host_factory_;
}

// static
void RenderProcessHostImpl::AddFrameWithSite(
    BrowserContext* browser_context,
    RenderProcessHost* render_process_host,
    const SiteInfo& site_info) {
  if (!ShouldTrackProcessForSite(site_info))
    return;

  {
    SiteProcessCountTracker* tracker = SiteProcessCountTracker::GetInstance(
        browser_context, kCommittedSiteProcessCountTrackerKey);
    tracker->IncrementSiteProcessCount(site_info, render_process_host->GetID());
    MAYBEVLOG(2) << __func__ << "(" << site_info
                 << "): Site added to process host "
                 << render_process_host->GetID() << "." << std::endl
                 << GetCurrentHostMapDebugString(tracker);
  }

  if (IsEmptyRendererProcessesReuseAllowed()) {
    // Remove process from the tracker of empty processes since it's no longer
    // empty.
    SiteProcessCountTracker::GetInstance(browser_context,
                                         kEmptySiteProcessCountTrackerKey)
        ->ClearProcessForAllSites(render_process_host->GetID());
  }
}

// static
void RenderProcessHostImpl::RemoveFrameWithSite(
    BrowserContext* browser_context,
    RenderProcessHost* render_process_host,
    const SiteInfo& site_info) {
  if (!ShouldTrackProcessForSite(site_info))
    return;

  SiteProcessCountTracker* tracker = SiteProcessCountTracker::GetInstance(
      browser_context, kCommittedSiteProcessCountTrackerKey);
  tracker->DecrementSiteProcessCount(site_info, render_process_host->GetID());

  if (IsEmptyRendererProcessesReuseAllowed()) {
    // If the last frame is being removed from the process, add it to the
    // tracker of empty processes.
    CHECK_NE(render_process_host->GetRenderFrameHostCount(), 0);
    if (render_process_host->GetRenderFrameHostCount() == 1) {
      SiteProcessCountTracker::GetInstance(browser_context,
                                           kEmptySiteProcessCountTrackerKey)
          ->IncrementSiteProcessCount(site_info, render_process_host->GetID());
    }
  }
}

// static
void RenderProcessHostImpl::AddExpectedNavigationToSite(
    BrowserContext* browser_context,
    RenderProcessHost* render_process_host,
    const SiteInfo& site_info) {
  if (!ShouldTrackProcessForSite(site_info))
    return;

  // If an RPH is being prepared for a new navigation, it should no longer be
  // considered an "empty" process available for general reuse. Remove it
  // from the empty tracker if it's there.
  if (IsEmptyRendererProcessesReuseAllowed()) {
    SiteProcessCountTracker::GetInstance(browser_context,
                                         kEmptySiteProcessCountTrackerKey)
        ->ClearProcessForAllSites(render_process_host->GetID());
  }

  SiteProcessCountTracker* tracker = SiteProcessCountTracker::GetInstance(
      browser_context, kPendingSiteProcessCountTrackerKey);
  tracker->IncrementSiteProcessCount(site_info, render_process_host->GetID());
}

// static
void RenderProcessHostImpl::RemoveExpectedNavigationToSite(
    BrowserContext* browser_context,
    RenderProcessHost* render_process_host,
    const SiteInfo& site_info) {
  if (!ShouldTrackProcessForSite(site_info))
    return;

  SiteProcessCountTracker* tracker = SiteProcessCountTracker::GetInstance(
      browser_context, kPendingSiteProcessCountTrackerKey);
  tracker->DecrementSiteProcessCount(site_info, render_process_host->GetID());
}

// static
void RenderProcessHostImpl::NotifySpareManagerAboutRecentlyUsedSiteInstance(
    SiteInstance* site_instance) {
  SpareRenderProcessHostManagerImpl::Get().PrepareForFutureRequests(
      site_instance->GetBrowserContext(),
      GetContentClient()->browser()->GetSpareRendererDelayForSiteURL(
          site_instance->GetSecurityPrincipal().GetDeprecatedSiteURL()));
}

// static
bool RenderProcessHostImpl::IsSpareProcessKeptAtAllTimes() {
  // Spare renderer actually hurts performance on low-memory devices.  See
  // https://crbug.com/843775 for more details.
  //
  // The comparison below is using 1077 rather than 1024 because this helps
  // ensure that devices with exactly 1GB of RAM won't get included because of
  // inaccuracies or off-by-one errors.
  if (base::SysInfo::AmountOfTotalPhysicalMemory() <= base::MiB(1077)) {
    return false;
  }

  if (!SiteIsolationPolicy::UseDedicatedProcessesForAllSites()) {
    return false;
  }

  if (!base::FeatureList::IsEnabled(
          features::kSpareRendererForSitePerProcess)) {
    return false;
  }

  return true;
}

// static
void RenderProcessHostImpl::ClearAllResourceCaches() {
  for (iterator iter(AllHostsIterator()); !iter.IsAtEnd(); iter.Advance()) {
    mojom::Renderer* renderer_interface =
        iter.GetCurrentValue()->GetRendererInterface();
    renderer_interface->PurgeResourceCache(base::DoNothing());
  }
}

bool RenderProcessHostImpl::HostHasNotBeenUsed() {
  return IsUnused() && listeners_.IsEmpty() && AreAllRefCountsZero() &&
         pending_views_ == 0;
}

bool RenderProcessHostImpl::IsSpare() const {
  return std::ranges::contains(
      SpareRenderProcessHostManagerImpl::Get().GetSpares(), this);
}

void RenderProcessHostImpl::SetProcessLock(const ProcessLock& process_lock) {
  TRACE_EVENT_BEGIN("shutdown", "Lock process", tracing_track_,
                    ChromeTrackEvent::kRenderProcessHost, *this);
  ChildProcessSecurityPolicyImpl::GetInstance()->LockProcess(GetID(),
                                                             process_lock);

  // Note that SetProcessLock is only called on ProcessLock state transitions.
  // (e.g. invalid -> allows_any_site and allows_any_site -> locked_to_site).
  // Therefore, the call to NotifyRendererOfLockedStateUpdate below is
  // insufficient for setting up renderers respawned after crashing - this is
  // handled by another call to NotifyRendererOfLockedStateUpdate from
  // OnProcessLaunched.
  NotifyRendererOfLockedStateUpdate();

  // "Lock process"
  TRACE_EVENT_END("shutdown", tracing_track_,
                  ChromeTrackEvent::kRenderProcessHost, *this);
}

bool RenderProcessHostImpl::IsProcessLockedToSiteForTesting() {
  return GetProcessLock().IsLockedToSite();
}

void RenderProcessHostImpl::NotifyRendererOfLockedStateUpdate() {
  ProcessLock process_lock = GetProcessLock();

  if (process_lock.is_invalid())
    return;

  GetRendererInterface()->SetIsIsolatedContext(IsIsolatedContext(this));

  GetRendererInterface()->SetIsWebSecurityDisabled(
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kDisableWebSecurity));

  if (process_lock.IsASiteOrOrigin()) {
    CHECK(process_lock.IsLockedToSite());
    GetRendererInterface()->SetIsLockedToSite();
  }

  // Only notify the renderer once to avoid reapplying static renderer
  // settings that are intended to be set once.
  // TODO(http://crbug.com/434735272): Handle other settings that
  // are also meant to be applied once but may currently be updated dynamically.
  if (!did_update_renderer_locked_state_) {
    GetContentClient()->browser()->OnRendererProcessLockedStateUpdated(
        this, process_lock.site_url());
    did_update_renderer_locked_state_ = true;
  }
}

bool RenderProcessHostImpl::IsForGuestsOnly() {
  return !!(flags_ & RenderProcessFlags::kForGuestsOnly);
}

bool RenderProcessHostImpl::IsPrivileged() {
  return GetProcessLock().is_privileged();
}

bool RenderProcessHostImpl::IsForTopChromeWebUI() const {
  return (flags_ & RenderProcessFlags::kForTopChromeWebUI) != 0;
}

bool RenderProcessHostImpl::ShouldSendGpuChannelEarly() const {
  return base::FeatureList::IsEnabled(features::kSendGPUChannelEarly) &&
         (!features::kSendGPUChannelEarlyTopChromeOnly.Get() ||
          IsForTopChromeWebUI());
}

bool RenderProcessHostImpl::IsJitDisabled() {
  return !!(flags_ & RenderProcessFlags::kJitDisabled);
}

bool RenderProcessHostImpl::AreV8OptimizationsDisabled() {
  return !!(flags_ & RenderProcessFlags::kV8OptimizationsDisabled);
}

bool RenderProcessHostImpl::DisallowV8FeatureFlagOverrides() {
  return !!(flags_ & RenderProcessFlags::kDisallowV8FeatureFlagOverrides);
}

bool RenderProcessHostImpl::IsPdf() {
  return !!(flags_ & RenderProcessFlags::kPdf);
}

bool RenderProcessHostImpl::ShouldPauseChannelUntilProcessLaunched() {
  if (IsForGuestsOnly()) {
    // GuestView initialization requires WebViewRendererState, which is created
    // when the speculative RenderFrameHost for the GuestView is created. This
    // is after OnRenderProcessHostCreated(), and since we need to ensure no
    // navigation is committeed before GuestView initialization, we still depend
    // on IPC Channel pausing.
    // TODO(crbug.com/448511116): Support earlier initialization for GuestViews,
    // so that we can skip pausing in this case too.
    return true;
  }

  if (base::FeatureList::IsEnabled(
          features::kSkipIPCChannelPausingForNonGuests)) {
    if (features::kSkipIPCChannelPausingForNonGuestsInternalWebUiOnly.Get()) {
      // Skip pausing if we're on initial WebUI, so return false in that case.
      return !IsForTopChromeWebUI();
    }
    // Skip pausing in all cases.
    return false;
  }
  // Don't skip pausing.
  return true;
}

StoragePartitionImpl* RenderProcessHostImpl::GetStoragePartition() {
  return storage_partition_impl_.get();
}

static void AppendCompositorCommandLineFlags(base::CommandLine* command_line) {
  command_line->AppendSwitchASCII(
      switches::kNumRasterThreads,
      base::NumberToString(NumberOfRendererRasterThreads()));

  int msaa_sample_count = GpuRasterizationMSAASampleCount();
  if (msaa_sample_count >= 0) {
    command_line->AppendSwitchASCII(
        blink::switches::kGpuRasterizationMSAASampleCount,
        base::NumberToString(msaa_sample_count));
  }

  if (IsZeroCopyUploadEnabled())
    command_line->AppendSwitch(blink::switches::kEnableZeroCopy);
  if (!IsPartialRasterEnabled())
    command_line->AppendSwitch(blink::switches::kDisablePartialRaster);

  if (features::ShouldEnableGpuMemoryBufferCompositorResources(
          /*is_for_ui=*/false)) {
    command_line->AppendSwitch(
        switches::kEnableGpuMemoryBufferCompositorResources);
  }

  if (IsMainFrameBeforeActivationEnabled())
    command_line->AppendSwitch(switches::kEnableMainFrameBeforeActivation);
}

void RenderProcessHostImpl::AppendRendererCommandLine(
    base::CommandLine* command_line) {
  // Pass the process type first, so it shows first in process listings.
  command_line->AppendSwitchASCII(switches::kProcessType,
                                  switches::kRendererProcess);

  if (IsForTopChromeWebUI()) {
    command_line->AppendSwitch(switches::kTopChromeWebUI);
  }

  if (ShouldSendGpuChannelEarly()) {
    command_line->AppendSwitchASCII(
        switches::kGpuClientId, base::NumberToString(gpu_client_->client_id()));
  }

  // Call this as early as possible so that --extension-process will show early
  // in process listings. See https://crbug.com/1211558 for details.
  GetContentClient()->browser()->AppendExtraCommandLineSwitches(
      command_line, GetDeprecatedID());

  if (IsPdf()) {
    command_line->AppendSwitch(switches::kPdfRenderer);
  }

#if BUILDFLAG(IS_WIN)
  command_line->AppendArgNative(app_launch_prefetch::GetPrefetchSwitch(
      GetContentClient()->browser()->GetRendererSubprocessType(*command_line)));
#endif  // BUILDFLAG(IS_WIN)

  // Now send any options from our own command line we want to propagate.
  const base::CommandLine& browser_command_line =
      *base::CommandLine::ForCurrentProcess();
  PropagateBrowserCommandLineToRenderer(browser_command_line, command_line);

  // Pass on the browser locale.
  const base::i18n::LanguageTag locale =
      GetContentClient()->browser()->GetApplicationLocale();
  command_line->AppendSwitchASCII(switches::kLang, locale.tag_string());

  // A non-empty RendererCmdPrefix implies that Zygote is disabled.
  if (!base::CommandLine::ForCurrentProcess()
           ->GetSwitchValueNative(switches::kRendererCmdPrefix)
           .empty()) {
    command_line->AppendSwitch(switches::kNoZygote);
  }

  if (IsJitDisabled()) {
    AppendToCommaSeparatedSwitch(
        command_line, blink::switches::kJavaScriptFlags, "--jitless");
  } else if (AreV8OptimizationsDisabled()) {
    AppendToCommaSeparatedSwitch(command_line,
                                 blink::switches::kJavaScriptFlags,
                                 "--disable-optimizing-compilers");
  }

  if (DisallowV8FeatureFlagOverrides()) {
    command_line->AppendSwitch(switches::kDisallowV8FeatureFlagOverrides);
  }

  if (features::IsTouchTextEditingRedesignEnabled()) {
    command_line->AppendSwitchASCII(
        blink::switches::kTouchTextSelectionStrategy,
        blink::switches::kTouchTextSelectionStrategy_Direction);
  }

#if BUILDFLAG(IS_WIN)
  command_line->AppendSwitchASCII(
      switches::kDeviceScaleFactor,
      base::NumberToString(display::win::GetDPIScale()));
#endif

  AppendCompositorCommandLineFlags(command_line);

  command_line->AppendSwitchASCII(switches::kRendererClientId,
                                  base::NumberToString(GetID().value()));

#if BUILDFLAG(IS_LINUX)
  // Append `kDisableVideoCaptureUseGpuMemoryBuffer` flag if there is no support
  // for NV12 GPU memory buffer.
  if (switches::IsVideoCaptureUseGpuMemoryBufferEnabled() &&
      !GpuDataManagerImpl::GetInstance()->IsGpuMemoryBufferNV12Supported()) {
    command_line->AppendSwitch(
        switches::kDisableVideoCaptureUseGpuMemoryBuffer);
  }
#endif  // BUILDFLAG(IS_LINUX)
}

void RenderProcessHostImpl::PropagateBrowserCommandLineToRenderer(
    const base::CommandLine& browser_cmd,
    base::CommandLine* renderer_cmd) {
  // Propagate the following switches to the renderer command line (along
  // with any associated values) if present in the browser command line.
  static const char* const kSwitchNames[] = {
      switches::kDisableInProcessStackTraces,
      sandbox::policy::switches::kDisableLandlockSandbox,
      sandbox::policy::switches::kDisableSeccompFilterSandbox,
      sandbox::policy::switches::kNoSandbox,
#if BUILDFLAG(IS_LINUX) && !BUILDFLAG(IS_CHROMEOS)
      switches::kDisableDevShmUsage,
#endif
#if BUILDFLAG(ENABLE_VRP_FLAGS) && !BUILDFLAG(IS_ANDROID)
      vrp_flags::switches::kVrpFlags,
#endif
#if BUILDFLAG(IS_MAC)
      // Allow this to be set when invoking the browser and relayed along.
      sandbox::policy::switches::kEnableSandboxLogging,
#endif
      switches::kAllowCommandLinePlugins,
      switches::kAllowFileAccessFromFiles,
      switches::kAllowLoopbackInPeerConnection,
      switches::kAudioBufferSize,
      switches::kAutoplayPolicy,
      switches::kBackgroundThreadPoolFieldTrial,
      switches::kDisableYUVImageDecoding,
      switches::kDisableAcceleratedVideoDecode,
      switches::kDisableAcceleratedVideoEncode,
      switches::kDisableBackForwardCache,
      switches::kDisableBackgroundTimerThrottling,
      switches::kDisableBestEffortTasks,
      switches::kDisableBreakpad,
      switches::kDisableFileSystem,
      switches::kDisableFrameRateLimit,
      switches::kDisableGpuMemoryBufferVideoFrames,
      switches::kDisableHistogramCustomizer,
      switches::kDisableLCDText,
      switches::kDisableBackgroundMediaSuspend,
      switches::kDisableNotifications,
      switches::kDisableOriginTrialControlledBlinkFeatures,
      switches::kDisablePresentationAPI,
      switches::kDisableRTCSmoothnessAlgorithm,
      switches::kDisableScrollToTextFragment,
      switches::kDisableSharedWorkers,
      switches::kDisableSkiaRuntimeOpts,
      switches::kDisableSpeechAPI,
      switches::kDisableThreadedCompositing,
      switches::kDisableV8IdleTasks,
      switches::kDisableVideoCaptureUseGpuMemoryBuffer,
      switches::kDomAutomationController,
      switches::kEnableAutomation,
      switches::kEnableExperimentalAccessibilityLabelsDebugging,
      switches::kEnableExperimentalWebPlatformFeatures,
      switches::kEnableBlinkTestFeatures,
      switches::kExposeInternalsForTesting,
      switches::kEnableGPUClientLogging,
      switches::kEnableGpuClientTracing,
      switches::kEnableGpuMemoryBufferVideoFrames,
      switches::kEnableGPUServiceLogging,
      switches::kEnableLCDText,
      switches::kEnableNetworkInformationDownlinkMax,
      switches::kEnablePluginPlaceholderTesting,
      switches::kEnablePreciseMemoryInfo,
      switches::kEnableSkiaBenchmarking,
      switches::kEnableUnsafeWebGPU,
      switches::kEnableViewport,
      switches::kEnableWebGLDeveloperExtensions,
      switches::kEnableWebGLDraftExtensions,
      switches::kEnableWebGPUDeveloperFeatures,
      switches::kFileUrlPathAlias,
      switches::kForceDeviceScaleFactor,
      switches::kForceDisplayColorProfile,
      switches::kForceHighContrast,
      switches::kForceRasterColorProfile,
      switches::kForceVideoOverlays,
      switches::kFullMemoryCrashReport,
      switches::kGaiaUrl,
      switches::kIPCConnectionTimeout,
      switches::kLogBestEffortTasks,
      switches::kMaxActiveWebGLContexts,
      switches::kMaxDecodedImageSizeMb,
      switches::kMaxWebMediaPlayerCount,
      switches::kMSEAudioBufferSizeLimitMb,
      switches::kMSEVideoBufferSizeLimitMb,
      switches::kNoZygote,
      switches::kOverrideLanguageDetection,
      switches::kPartitionAllocSchedulerLoopQuarantine,
      switches::kPerfettoDisableInterning,
      switches::kProfilingAtStart,
      switches::kProfilingFile,
      switches::kProfilingFlush,
      switches::kRemoteDebuggingPipe,
      switches::kRemoteDebuggingPort,
      switches::kRendererStartupDialog,
      switches::kReportVp9AsAnUnsupportedMimeType,
      switches::kStatsCollectionController,
      switches::kSkiaFontCacheLimitMb,
      switches::kSkiaResourceCacheLimitMb,
      switches::kTargetDeviceScaleForTesting,
      switches::kTestType,
      switches::kTouchEventFeatureDetection,
      switches::kUseCmdDecoder,
      switches::kUseFakeCodecForPeerConnection,
      switches::kUseFakeUIForMediaStream,
      embedder_support::kUseMobileUserAgent,
      switches::kVideoCaptureUseGpuMemoryBuffer,
      switches::kVideoThreads,
      switches::kWaitForDebuggerOnNavigation,
      switches::kWebAuthRemoteDesktopSupport,
      switches::kWebViewDrawFunctorUsesVulkan,
      switches::kWebglAntialiasingMode,
      switches::kWebglMSAASampleCount,
      switches::kWebSettingsForTesting,
      // Please keep these in alphabetical order.
      blink::switches::kAllowPreCommitInput,
      blink::switches::kDisableBackForwardCacheForWebSockets,
      blink::switches::kBlinkSettings,
      blink::switches::kDarkModeSettings,
      blink::switches::kDefaultTileWidth,
      blink::switches::kDefaultTileHeight,
      blink::switches::kDisableImageAnimationResync,
      blink::switches::kDisablePreferCompositingToLCDText,
      blink::switches::kDisableRGBA4444Textures,
      blink::switches::kEnableDesktopAndroidScrollbars,
      blink::switches::kEnableLeakDetectionHeapSnapshot,
      blink::switches::kEnablePreferCompositingToLCDText,
      blink::switches::kEnableRGBA4444Textures,
      blink::switches::kEnableRasterSideDarkModeForImages,
#if BUILDFLAG(IS_CHROMEOS)
      blink::switches::kEnableOverlaysAndLowLatencyUsageForWebGL,
#endif
      blink::switches::kForceGpuMemAvailableMb,
      blink::switches::
          kGpuMemoryBufferReadbackFromTextureForceDisabledForDebugging,
      blink::switches::kMinHeightForGpuRasterTile,
      blink::switches::kMaxUntiledLayerWidth,
      blink::switches::kMaxUntiledLayerHeight,
      blink::switches::kNetworkQuietTimeout,
      blink::switches::kShowContentfulPaintRects,
      blink::switches::kShowLayoutShiftRegions,
      blink::switches::kShowPaintRects,
#if BUILDFLAG(IS_WIN)
      blink::switches::kSuppressDebugUrlStackTraces,
#endif
      blink::switches::kTouchTextSelectionStrategy,
      blink::switches::kJavaScriptFlags,
      // Please keep these in alphabetical order. Compositor switches here
      // should also be added to
      // chrome/browser/ash/login/chrome_restart_request.cc.
      switches::kCCScrollAnimationDurationForTesting,
      switches::kCheckDamageEarly,
      switches::kDisableCheckerImaging,
      switches::kDisableCompositedAntialiasing,
      switches::kDisableThreadedAnimation,
      switches::kEnableGpuBenchmarking,
      switches::kEnableClippedImageScaling,
      switches::kDumpCompositorFrame,
      switches::kShowCompositedLayerBorders,
      switches::kShowFPSCounter,
      switches::kShowLayerAnimationBounds,
      switches::kShowPropertyChangedRects,
      switches::kShowScreenSpaceRects,
      switches::kShowSurfaceDamageRects,
      switches::kSlowDownRasterScaleFactor,
      switches::kBrowserControlsHideThreshold,
      switches::kBrowserControlsShowThreshold,
      switches::kRunAllCompositorStagesBeforeDraw,

      network::switches::kForcePermissionPolicyUnloadDefaultEnabled,
      network::switches::kLocalNetworkAccessPermissionsPolicyDefaultEnabled,

      switches::kWebRtcMaxCaptureFramerate,
      switches::kEnableLowEndDeviceMode,
      switches::kDisableLowEndDeviceMode,
      switches::kDisallowNonExactResourceReuse,
#if BUILDFLAG(IS_ANDROID)
      switches::kDisableMediaSessionAPI,
      switches::kRendererWaitForJavaDebugger,
#endif
#if BUILDFLAG(IS_WIN)
      switches::kDisableHighResTimer,
      switches::kTextContrast,
      switches::kTextGamma,
      switches::kTrySupportedChannelLayouts,
      switches::kRaiseTimerFrequency,
#endif
#if BUILDFLAG(IS_OZONE)
      switches::kOzonePlatform,
#endif
#if defined(ENABLE_IPC_FUZZER)
      switches::kIpcDumpDirectory,
      switches::kIpcFuzzerTestcase,
#endif
#if BUILDFLAG(IS_CHROMEOS)
      switches::kSchedulerBoostUrgent,
#endif
  };
  renderer_cmd->CopySwitchesFrom(browser_cmd, kSwitchNames);

  // Propagate WebNN switches needed by backends that run in the renderer.
  renderer_cmd->CopySwitchesFrom(
      browser_cmd, switches::GetWebNNSwitchesForRendererProcess());

  // |switches::kGaiaConfig| can be set via browser command-line arguments,
  // usually by developers working on signin code. The switch, however, cannot
  // be passed as is, because the renderer cannot read the file anyway. In those
  // cases (and only in those cases) GaiaConfig::GetInstance() returns non-null,
  // and it can be used to serialize its content (usually <2 KB) into a
  // command-line switch.
  if (GaiaConfig::GetInstance()) {
    GaiaConfig::GetInstance()->SerializeContentsToCommandLineSwitch(
        renderer_cmd);
  }

#if !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
  // If gpu compositing is not being used, tell the renderer at startup. This
  // is inherently racey, as it may change while the renderer is being
  // launched, but the renderer will hear about the correct state eventually.
  // This optimizes the common case to avoid wasted work.
  if (GpuDataManagerImpl::GetInstance()->IsGpuCompositingDisabled())
    renderer_cmd->AppendSwitch(switches::kDisableGpu);
#endif  // BUILDFLAG(IS_ANDROID)

  // Add kWaitForDebugger to let renderer process wait for a debugger.
  if (browser_cmd.HasSwitch(switches::kWaitForDebuggerChildren)) {
    // Look to pass-on the kWaitForDebugger flag.
    std::string value =
        browser_cmd.GetSwitchValueASCII(switches::kWaitForDebuggerChildren);
    if (value.empty() || value == switches::kRendererProcess) {
      renderer_cmd->AppendSwitch(switches::kWaitForDebugger);
    }
  }

#if BUILDFLAG(IS_WIN) && !defined(OFFICIAL_BUILD)
  // Needed because we can't show the dialog from the sandbox. Don't pass
  // --no-sandbox in official builds because that would bypass the bad_flgs
  // prompt.
  if (renderer_cmd->HasSwitch(switches::kRendererStartupDialog) &&
      !renderer_cmd->HasSwitch(sandbox::policy::switches::kNoSandbox)) {
    renderer_cmd->AppendSwitch(sandbox::policy::switches::kNoSandbox);
  }
#endif

  CopyFeatureSwitch(browser_cmd, renderer_cmd, switches::kEnableBlinkFeatures);
  CopyFeatureSwitch(browser_cmd, renderer_cmd, switches::kDisableBlinkFeatures);

#if BUILDFLAG(IS_WIN)
  if (media::IsMediaFoundationD3D11VideoCaptureEnabled()) {
    renderer_cmd->AppendSwitch(switches::kVideoCaptureUseGpuMemoryBuffer);
  }
#endif
}

const base::Process& RenderProcessHostImpl::GetProcess() {
  if (run_renderer_in_process()) {
    // This is a sentinel object used for this process in single process mode.
    static const base::NoDestructor<base::Process> self(
        base::Process::Current());
    return *self;
  }

  if (!child_process_launcher_.get() || child_process_launcher_->IsStarting()) {
    // This is a sentinel for "no process".
    static const base::NoDestructor<base::Process> null_process;
    return *null_process;
  }

  return child_process_launcher_->GetProcess();
}

bool RenderProcessHostImpl::IsReady() {
  // The process launch result (that sets GetHandle()) and the channel
  // connection (that sets channel_connected_) can happen in either order.
  return GetProcess().Handle() && channel_connected_;
}

const std::string&
RenderProcessHostImpl::GetUnresponsiveDocumentJavascriptCallStack() const {
  return unresponsive_document_javascript_call_stack_;
}

const blink::LocalFrameToken&
RenderProcessHostImpl::GetUnresponsiveDocumentToken() const {
  return unresponsive_document_token_;
}

std::optional<blink::OomInterventionMetrics>
RenderProcessHostImpl::GetCrashMemoryMetrics() const {
  if (!crash_memory_metrics_mapping_.IsValid()) {
    return std::nullopt;
  }
  blink::OomInterventionMetrics memory_metrics;
  base::subtle::RelaxedAtomicWriteMemcpy(
      base::byte_span_from_ref(memory_metrics),
      crash_memory_metrics_mapping_.GetMemoryAsSpan<uint8_t>());
  return memory_metrics;
}

void RenderProcessHostImpl::SetUnresponsiveDocumentJSCallStackAndToken(
    const std::string& untrusted_javascript_call_stack,
    const std::optional<blink::LocalFrameToken>& frame_token) {
  if (!frame_token) {
    return;
  }
  unresponsive_document_javascript_call_stack_ =
      untrusted_javascript_call_stack;
  unresponsive_document_token_ = frame_token.value();
  TRACE_EVENT1(
      "browser",
      "RenderProcessHostImpl::SetUnresponsiveDocumentJSCallStackAndToken",
      "UnresponsiveJavaScriptCallStack",
      unresponsive_document_javascript_call_stack_);
}

void RenderProcessHostImpl::InterruptJavaScriptIsolateAndCollectCallStack() {
  blink::mojom::CallStackGenerator* js_interface =
      GetJavaScriptCallStackGeneratorInterface();
  js_interface->CollectJavaScriptCallStack(base::BindOnce(
      &RenderProcessHostImpl::SetUnresponsiveDocumentJSCallStackAndToken,
      instance_weak_factory_.GetWeakPtr()));
  if (base::FeatureList::IsEnabled(
          input::features::kUnresponsiveMultipleStackCollection)) {
    for (size_t i = 1;
         i < input::features::kUnresponsiveMultipleStackCollectionCount.Get();
         i++) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
          FROM_HERE,
          base::BindOnce(
              &RenderProcessHostImpl::CollectDelayedJavaScriptCallStack,
              instance_weak_factory_.GetWeakPtr()),
          input::features::kUnresponsiveMultipleStackCollectionDelay.Get() * i);
    }
  }
}

void RenderProcessHostImpl::CollectDelayedJavaScriptCallStack() {
  blink::mojom::CallStackGenerator* js_interface =
      GetJavaScriptCallStackGeneratorInterface();
  js_interface->CollectJavaScriptCallStack(base::BindOnce(
      &RenderProcessHostImpl::SetUnresponsiveDocumentJSCallStackAndToken,
      instance_weak_factory_.GetWeakPtr()));
}

bool RenderProcessHostImpl::Shutdown(int exit_code) {
  if (run_renderer_in_process())
    return false;  // Single process mode never shuts down the renderer.

  if (!child_process_launcher_.get())
    return false;

  // If a shutdown is already in progress, don't restart the timer.
  if (!shutdown_requested_) {
    shutdown_start_time_ = base::TimeTicks::Now();
  }

  shutdown_exit_code_ = exit_code;
  shutdown_requested_ = true;
  return child_process_launcher_->Terminate(exit_code);
}

bool RenderProcessHostImpl::ShutdownRequested() {
  return shutdown_requested_;
}

bool RenderProcessHostImpl::FastShutdownIfPossible(
    size_t page_count,
    bool skip_unload_handlers,
    bool ignore_workers,
    bool ignore_keep_alive,
    bool ignore_pending_reuse,
    bool use_outermost_main_frame_check) {
  // TODO(crbug.com/463513005): When switching to checking outermost main frame
  // counts by default consider eliminating `pending_views_` - capturing these
  // in the count returned by the function instead (`pending_views_` covers
  // speculative and pending-commit RFHs, and this could be checked by RFH
  // lifecycle state instead).
  const size_t view_or_outermost_frame_count =
      use_outermost_main_frame_check
          ? GetOutermostMainFrameCountForFastShutdown(this)
          : GetActiveViewCount();

  // Do not shut down the process if there are active or pending views other
  // than the ones we're shutting down.
  if ((page_count || use_outermost_main_frame_check) &&
      page_count != (view_or_outermost_frame_count + pending_views_)) {
    LogDelayReasonForFastShutdown(
        DelayShutdownReason::kOtherActiveOrPendingViews);
    return false;
  }

  if (run_renderer_in_process()) {
    LogDelayReasonForFastShutdown(DelayShutdownReason::kSingleProcess);
    return false;  // Single process mode never shuts down the renderer.
  }

  if (!child_process_launcher_.get()) {
    LogDelayReasonForFastShutdown(DelayShutdownReason::kNoProcess);
    return false;  // Render process hasn't started or is probably crashed.
  }

  // Test if there's an unload listener.
  // NOTE: It's possible that an onunload listener may be installed
  // while we're shutting down, so there's a small race here.  Given that
  // the window is small, it's unlikely that the web page has much
  // state that will be lost by not calling its unload handlers properly.
  if (!skip_unload_handlers) {
    // Sudden termination disallowed a the process level.
    // TODO(crbug.com/432275395): This is gated by `!skip_unload_handlers` for
    // historical reasons, it shouldn't be like that.
    if (!sudden_termination_allowed_) {
      LogDelayReasonForFastShutdown(
          DelayShutdownReason::kFastShutdownDisallowedProcessLevel);
      return false;
    }

    constexpr struct {
      blink::mojom::SuddenTerminationDisablerType type;
      DelayShutdownReason delay_reason;
    } kDisablers[] = {
        {blink::mojom::SuddenTerminationDisablerType::kBeforeUnloadHandler,
         DelayShutdownReason::kBeforeUnloadHandler},
        {blink::mojom::SuddenTerminationDisablerType::kUnloadHandler,
         DelayShutdownReason::kUnloadHandler},
        {blink::mojom::SuddenTerminationDisablerType::kPageHideHandler,
         DelayShutdownReason::kPageHideHandler},
        {blink::mojom::SuddenTerminationDisablerType::kVisibilityChangeHandler,
         DelayShutdownReason::kVisibilityChangeHandler},
    };

    for (const auto& disabler : kDisablers) {
      if (HasSuddenTerminationDisabler(disabler.type)) {
        LogDelayReasonForFastShutdown(disabler.delay_reason);
        return false;
      }
    }
  }

  // TODO(crbug.com/40236167): Remove this block once the migration is launched.
  if (!ignore_keep_alive && keep_alive_ref_count_ != 0) {
    CHECK(IsKeepAliveRefCountAllowed());
    LogDelayReasonForFastShutdown(DelayShutdownReason::kFetchKeepAlive);
    return false;
  }

  if (!ignore_workers && worker_ref_count_ != 0) {
    LogDelayReasonForFastShutdown(DelayShutdownReason::kWorker);
    return false;
  }

  if (!ignore_pending_reuse && pending_reuse_ref_count_ != 0) {
    LogDelayReasonForFastShutdown(DelayShutdownReason::kPendingReuse);
    return false;
  }

  // TODO(wjmaclean): This is probably unnecessary, but let's remove it in a
  // separate CL to be safe.
  if (shutdown_delay_ref_count_ != 0) {
    LogDelayReasonForFastShutdown(DelayShutdownReason::kShutdownDelay);
    return false;
  }

  FastShutdown();
  LogDelayReasonForFastShutdown(DelayShutdownReason::kNoDelay);
  return true;
}

void RenderProcessHostImpl::OnAssociatedInterfaceRequest(
    const std::string& interface_name,
    mojo::ScopedInterfaceEndpointHandle handle) {
  if (associated_interfaces_ &&
      !associated_interfaces_->TryBindInterface(interface_name, &handle)) {
    LOG(ERROR) << "Request for unknown Channel-associated interface: "
               << interface_name;
  }
}

void RenderProcessHostImpl::OnChannelConnected(int32_t peer_pid) {
  channel_connected_ = true;

#if BUILDFLAG(IS_MAC)
  ChildProcessTaskPortProvider::GetInstance()->OnChildProcessLaunched(
      peer_pid, child_process_.get());
#endif

  if (IsReady()) {
    CHECK(!sent_render_process_ready_, base::NotFatalUntil::M152);
    sent_render_process_ready_ = true;
    // Send RenderProcessReady only if we already received the process handle.
    for (auto& observer : observers_)
      observer.RenderProcessReady(this);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
    // Provide /proc/{renderer pid}/status and statm files for
    // MemoryUsageMonitor in blink.
    ProvideStatusFileForRenderer();
#endif

    ProvideSwapFileForRenderer();
  }

#if BUILDFLAG(CLANG_PROFILING_INSIDE_SANDBOX)
  child_process_->SetProfilingFile(OpenProfilingFile());
#endif
}

void RenderProcessHostImpl::OnChannelError() {
  ChildProcessTerminationInfo info =
      GetChildTerminationInfo(true /* already_dead */);
  ProcessDied(info);
}


BrowserContext* RenderProcessHostImpl::GetBrowserContext() {
  return browser_context_;
}

bool RenderProcessHostImpl::InSameStoragePartition(
    StoragePartition* partition) {
  return GetStoragePartition() == partition;
}

int RenderProcessHostImpl::GetDeprecatedID() const {
  return id_.GetUnsafeValue();
}

ChildProcessId RenderProcessHostImpl::GetID() const {
  return id_;
}

base::SafeRef<RenderProcessHost> RenderProcessHostImpl::GetSafeRef() const {
  return safe_ref_factory_.GetSafeRef();
}

bool RenderProcessHostImpl::IsInitializedAndNotDead() {
  return is_initialized_ && !is_dead_;
}

bool RenderProcessHostImpl::IsDeletingSoon() {
  return deleting_soon_;
}

base::ScopedClosureRunner RenderProcessHostImpl::CreateBlockedHandle() {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  // Construct the handle before notifying observers so that a re-entrant
  // `ResetIPC()` during `Notify(true)` invalidates it cleanly.
  base::ScopedClosureRunner handle(
      base::BindOnce(&RenderProcessHostImpl::DecrementBlockedCount,
                     instance_weak_factory_.GetWeakPtr()));
  if (++blocked_count_ == 1) {
    MaybeNotifyVizOfRendererBlockStateChanged(true);
    blocked_state_changed_callback_list_.Notify(true);
  }
  return handle;
}

void RenderProcessHostImpl::DecrementBlockedCount() {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK_GT(blocked_count_, 0u);
  if (--blocked_count_ == 0) {
    MaybeNotifyVizOfRendererBlockStateChanged(false);
    blocked_state_changed_callback_list_.Notify(false);
  }
}

bool RenderProcessHostImpl::IsBlocked() {
  return blocked_count_ > 0;
}

void RenderProcessHostImpl::PauseSocketManagerForRenderFrameHost(
    const GlobalRenderFrameHostId& render_frame_host_id) {
#if BUILDFLAG(IS_P2P_ENABLED)
  p2p_socket_dispatcher_host_->PauseSocketManagerForRenderFrameHost(
      render_frame_host_id);
#endif  // BUILDFLAG(IS_P2P_ENABLED)
}

void RenderProcessHostImpl::ResumeSocketManagerForRenderFrameHost(
    const GlobalRenderFrameHostId& render_frame_host_id) {
#if BUILDFLAG(IS_P2P_ENABLED)
  p2p_socket_dispatcher_host_->ResumeSocketManagerForRenderFrameHost(
      render_frame_host_id);
#endif  // BUILDFLAG(IS_P2P_ENABLED)
}

base::CallbackListSubscription
RenderProcessHostImpl::RegisterBlockStateChangedCallback(
    const BlockStateChangedCallback& cb) {
  return blocked_state_changed_callback_list_.Add(cb);
}

bool RenderProcessHostImpl::HasOnlyNonLiveRenderFrameHosts() {
  if (GetRenderFrameHostCount() == 0)
    return false;

  // Iterate over the RenderFrameHosts in this process. While listeners_ may
  // also contain RenderViewHosts and RenderFrameProxyHosts, those on their own
  // do not need to keep a process alive.
  int found_rfh_count = 0;
  for (auto rfh_id : render_frame_host_id_set_) {
    // Note that some RenderFrameHosts in the set may not be found by FromID if
    // we get here during their destructor (e.g., while deleting their subframe
    // RenderFrameHosts).
    if (RenderFrameHostImpl* rfh = RenderFrameHostImpl::FromID(rfh_id)) {
      found_rfh_count++;
      if (rfh->IsRenderFrameLive()) {
        return false;
      }

      // A RenderFrameHost that is pending deletion can still be on the stack.
      // Do not shut down the process until its deletion is complete.
      if (rfh->IsPendingDeletion()) {
        return false;
      }

      // If this process contains a frame from an inner WebContents, skip the
      // process leak cleanup for now. Inner WebContents attachment can break
      // if the process it starts with goes away before it attaches.
      // TODO(crbug.com/40214326): Remove in favor of tracking pending
      // guest initializations instead.
      if (rfh->delegate()->IsInnerWebContentsForGuest())
        return false;
    }
  }

  // If we didn't find all the known RenderFrameHosts via FromID (because some
  // are in their destructor), consider them live until they finish destructing.
  if (found_rfh_count < GetRenderFrameHostCount())
    return false;

  // We should never find more than render_frame_host_count_.
  CHECK_EQ(GetRenderFrameHostCount(), found_rfh_count,
           base::NotFatalUntil::M152);

  // We accounted for all the RenderFrameHosts (at least one), and none were
  // live.
  return true;
}

void RenderProcessHostImpl::Cleanup() {
  TRACE_EVENT("shutdown", "RenderProcessHostImpl::Cleanup",
              ChromeTrackEvent::kRenderProcessHost, *this);
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  // Keep the one renderer thread around forever in single process mode.
  if (run_renderer_in_process()) {
    return;
  }

  // If within_process_died_observer_ is true, one of our observers performed
  // an action that caused us to die (e.g. http://crbug.com/339504).
  // Therefore, delay the destruction until all of the observer callbacks have
  // been made, and guarantee that the RenderProcessHostDestroyed observer
  // callback is always the last callback fired.
  if (within_process_died_observer_) {
    TRACE_EVENT("shutdown",
                "RenderProcessHostImpl::Cleanup : within_process_died_observer",
                ChromeTrackEvent::kRenderProcessHost, *this);
    delayed_cleanup_needed_ = true;
    return;
  }
  delayed_cleanup_needed_ = false;

  // Check whether there are only non-live RenderFrameHosts remaining (with at
  // least one). If so, it is safe for the process to exit even if we keep the
  // RenderProcessHost around for non-live listeners_. Allow embedders to skip
  // this check (e.g., Android WebView does not yet cleanly handle this exit for
  // its sole RenderProcessHost).
  // TODO(crbug.com/40803531): Support this on Android WebView as well and
  // remove the ContentBrowserClient method.
  bool has_only_non_live_rfhs =
      GetContentClient()->browser()->ShouldAllowNoLongerUsedProcessToExit() &&
      HasOnlyNonLiveRenderFrameHosts();

  // Until there are no other owners of this object, we can't delete
  // ourselves. Note that it may be safe for the renderer process to exit even
  // if some non-live listeners remain, though they still depend on this
  // RenderProcessHost object.
  if (!listeners_.IsEmpty() && !has_only_non_live_rfhs) {
    TRACE_EVENT(
        "shutdown", "RenderProcessHostImpl::Cleanup : Has listeners.",
        ChromeTrackEvent::kRenderProcessHost, *this,
        [&](perfetto::EventContext ctx) {
          auto* proto =
              ctx.event<ChromeTrackEvent>()->set_render_process_host_cleanup();
          proto->set_listener_count(listeners_.size());
        });
    return;
  }
  if (keep_alive_ref_count_ > 0) {
    CHECK(IsKeepAliveRefCountAllowed());
    TRACE_EVENT(
        "shutdown", "RenderProcessHostImpl::Cleanup : Have keep_alive_ref.",
        ChromeTrackEvent::kRenderProcessHost, *this,
        [&](perfetto::EventContext ctx) {
          auto* proto =
              ctx.event<ChromeTrackEvent>()->set_render_process_host_cleanup();
          proto->set_keep_alive_ref_count(keep_alive_ref_count_);
        });
    return;
  }
  if (shutdown_delay_ref_count_ > 0) {
    TRACE_EVENT(
        "shutdown", "RenderProcessHostImpl::Cleanup : Have shutdown_delay_ref.",
        ChromeTrackEvent::kRenderProcessHost, *this,
        [&](perfetto::EventContext ctx) {
          auto* proto =
              ctx.event<ChromeTrackEvent>()->set_render_process_host_cleanup();
          proto->set_shutdown_delay_ref_count(shutdown_delay_ref_count_);
        });
    return;
  }
  if (worker_ref_count_ > 0) {
    TRACE_EVENT(
        "shutdown", "RenderProcessHostImpl::Cleanup : Have worker_ref.",
        ChromeTrackEvent::kRenderProcessHost, *this,
        [&](perfetto::EventContext ctx) {
          auto* proto =
              ctx.event<ChromeTrackEvent>()->set_render_process_host_cleanup();
          proto->set_worker_ref_count(worker_ref_count_);
        });
    return;
  }
  if (pending_reuse_ref_count_ > 0) {
    TRACE_EVENT(
        "shutdown", "RenderProcessHostImpl::Cleanup : Have pending_reuse_ref.",
        ChromeTrackEvent::kRenderProcessHost, *this,
        [&](perfetto::EventContext ctx) {
          auto* proto =
              ctx.event<ChromeTrackEvent>()->set_render_process_host_cleanup();
          proto->set_pending_reuse_ref_count(pending_reuse_ref_count_);
        });
    return;
  }
  if (navigation_state_keepalive_count_ > 0) {
    TRACE_EVENT(
        "shutdown",
        "RenderProcessHostImpl::Cleanup : Have NavigationStateKeepAlive.",
        ChromeTrackEvent::kRenderProcessHost, *this,
        [&](perfetto::EventContext ctx) {
          auto* proto =
              ctx.event<ChromeTrackEvent>()->set_render_process_host_cleanup();
          proto->set_navigation_state_keepalive_count(
              navigation_state_keepalive_count_);
        });
    return;
  }

  // If there are listeners but they do not include any live RenderFrameHosts
  // (and there aren't other reasons to keep the process around), then it is
  // safe for the process to cleanly exit but not for the RenderProcessHost to
  // be deleted.
  if (has_only_non_live_rfhs) {
    CHECK(!listeners_.IsEmpty(), base::NotFatalUntil::M152);
    // Keep `Cleanup()`'s refcount and process-exit preconditions in sync with
    // `MaybeFastShutdownForNonLiveRenderFrameHosts()`.
    CHECK(AreAllRefCountsZero());

    // No need to terminate the renderer if it is already gone.
    if (!IsInitializedAndNotDead()) {
      return;
    }

    // Post `FastShutdown()` so `RenderProcessExited()` observers do not run
    // re-entrantly from destructors or ref drops.
    //
    // Keep `BrowserContext` teardown (`are_ref_counts_disabled_`) synchronous.
    // `BrowserContextImpl::NotifyWillBeDestroyed()` shuts down per-context
    // state right after `DisableRefCounts()`, so `ResetIPC()` needs to have run
    // by then. A posted task would be too late.
    //
    // Unlike full cleanup, this does not set `deleting_soon_`, since the
    // `RenderProcessHost` itself is not deleted here: it stays alive for its
    // non-live `RenderFrameHost`s and may be respawned via `Init()` after the
    // process exits (and `deleting_soon_` signals `DeleteSoon(this)` was
    // posted, which would trip `CHECK(!deleting_soon_)` in `ProcessDied()` and
    // refcount methods).
    if (!are_ref_counts_disabled_ &&
        base::FeatureList::IsEnabled(
            kPostFastShutdownForNonLiveRenderFrameHosts)) {
      TRACE_EVENT(
          "shutdown",
          "RenderProcessHostImpl::Cleanup : Defer FastShutdown without full "
          "cleanup.",
          ChromeTrackEvent::kRenderProcessHost, *this);
      // `Cleanup()` can run again (e.g., `RemoveRoute()`) before the task runs.
      if (!pending_fast_shutdown_for_non_live_rfhs_) {
        pending_fast_shutdown_for_non_live_rfhs_ = true;
        GetUIThreadTaskRunner({})->PostNonNestableTask(
            FROM_HERE,
            base::BindOnce(&RenderProcessHostImpl::
                               MaybeFastShutdownForNonLiveRenderFrameHosts,
                           instance_weak_factory_.GetWeakPtr()));
      }
      return;
    }

    TRACE_EVENT("shutdown",
                "RenderProcessHostImpl::Cleanup : Exit without full cleanup.",
                ChromeTrackEvent::kRenderProcessHost, *this);

    FastShutdown();
    return;
  }

  TRACE_EVENT("shutdown", "RenderProcessHostImpl::Cleanup : Starting cleanup.",
              ChromeTrackEvent::kRenderProcessHost, *this);
  TRACE_EVENT_BEGIN("shutdown", "Cleanup in progress", tracing_track_,
                    ChromeTrackEvent::kRenderProcessHost, *this);

  // We cannot delete `this` twice; if this fails, there is an issue with our
  // control flow.
  //
  // TODO(crbug.com/40761751): Revert this to a DCHECK after some investigation.
  CHECK(!deleting_soon_);

  // There are no `return` statements anywhere below - at this point we have
  // made a decision to destroy `this` `RenderProcessHostImpl` object and we
  // *will* post a `DeleteSoon` task a bit further down.
  deleting_soon_ = true;

  if (is_initialized_) {
    GetIOThreadTaskRunner({})->PostTask(
        FROM_HERE,
        base::BindOnce(&WebRtcLog::ClearLogMessageCallback, GetDeprecatedID()));
  }

  // TODO(crbug.com/540651680): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK_EQ(0, pending_views_);

  // If the process associated with this RenderProcessHost is still alive,
  // notify all observers that the process has exited cleanly, even though it
  // will be destroyed a bit later. Observers shouldn't rely on this process
  // anymore.
  if (IsInitializedAndNotDead()) {
    // Populates Android-only fields and closes the underlying base::Process.
    ChildProcessTerminationInfo info = GetChildTerminationInfo(false);
    info.status = base::TERMINATION_STATUS_NORMAL_TERMINATION;
    info.exit_code = 0;
    for (auto& observer : observers_) {
      observer.RenderProcessExited(this, info);
    }
  }
  for (auto& observer : observers_)
    observer.RenderProcessHostDestroyed(this);

  RecentlyDestroyedHosts::Add(this, time_spent_running_unload_handlers_,
                              browser_context_);
  // Remove this host from the delayed-shutdown tracker if present, as the
  // shutdown delay has now been cancelled.
  StopTrackingProcessForShutdownDelay();

  // Use `DeleteSoon` to delete `this` RenderProcessHost *after* the tasks
  // that are *already* queued on the UI thread have been given a chance to run
  // (this may include IPC handling tasks that depend on the existence of
  // RenderProcessHost and/or ChildProcessSecurityPolicyImpl::ProcessState).
#ifndef NDEBUG
  is_self_deleted_ = true;
#endif
  base::SingleThreadTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                                this);
  // Destroy all mojo bindings and IPC channels that can cause calls to this
  // object, to avoid method invocations that trigger usages of profile.
  ResetIPC();

  // Remove ourself from the list of renderer processes so that we can't be
  // reused in between now and when the Delete task runs.
  UnregisterHost(GetID());
  browser_context_ = nullptr;
  storage_partition_impl_ = nullptr;
}

#if BUILDFLAG(IS_ANDROID)
void RenderProcessHostImpl::PopulateTerminationInfoRendererFields(
    ChildProcessTerminationInfo* info) {
  info->renderer_has_visible_clients = VisibleClientCount() > 0;
  info->renderer_was_subframe = GetFrameDepth() > 0;
  info->has_spare_renderer =
      SpareRenderProcessHostManagerImpl::Get().HasSpareRenderer();
  info->last_spare_renderer_creation_info =
      SpareRenderProcessHostManagerImpl::Get()
          .GetLastSpareRendererCreationInfo();
}
#endif  // BUILDFLAG(IS_ANDROID)

void RenderProcessHostImpl::AddPendingView() {
  const bool had_pending_views = pending_views_++;
  if (!had_pending_views)
    UpdateProcessPriority();
}

void RenderProcessHostImpl::RemovePendingView() {
  CHECK(pending_views_, base::NotFatalUntil::M152);
  --pending_views_;
  if (!pending_views_)
    UpdateProcessPriority();
}

void RenderProcessHostImpl::AddPriorityClient(
    RenderProcessHostPriorityClient* priority_client) {
  const auto [_, inserted] = priority_clients_.insert(priority_client);
  CHECK(inserted, base::NotFatalUntil::M155);
  UpdateProcessPriorityInputs();
}

void RenderProcessHostImpl::RemovePriorityClient(
    RenderProcessHostPriorityClient* priority_client) {
  const size_t count = priority_clients_.erase(priority_client);
  CHECK_NE(count, 0u, base::NotFatalUntil::M152);
  UpdateProcessPriorityInputs();
}

void RenderProcessHostImpl::SetPriorityOverride(
    base::Process::Priority priority) {
  priority_override_ = priority;
#if !BUILDFLAG(IS_ANDROID)
  UpdateProcessPriority();
#else
  // On Android, the priority override might boost the effective importance,
  // which is calculated based on the client inputs.
  UpdateProcessPriorityInputs();
#endif
}

bool RenderProcessHostImpl::HasPriorityOverride() {
  return priority_override_.has_value();
}

void RenderProcessHostImpl::ClearPriorityOverride() {
  priority_override_.reset();
#if !BUILDFLAG(IS_ANDROID)
  UpdateProcessPriority();
#else
  // On Android, the priority override might boost the effective importance,
  // which is calculated based on the client inputs.
  UpdateProcessPriorityInputs();
#endif
}

void RenderProcessHostImpl::SetSuddenTerminationAllowed(bool allowed) {
  sudden_termination_allowed_ = allowed;
}

base::TimeDelta RenderProcessHostImpl::GetChildProcessIdleTime() {
  return base::TimeTicks::Now() - child_process_activity_time_;
}

viz::GpuClient* RenderProcessHostImpl::GetGpuClient() {
  return gpu_client_.get();
}

RenderProcessHost::FilterURLResult RenderProcessHostImpl::FilterURL(
    bool empty_allowed,
    GURL* url) {
  return FilterURL(this, empty_allowed, url);
}

void RenderProcessHostImpl::EnableAudioDebugRecordings(
    const base::FilePath& file_path) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);

  aec_dump_manager_.Start(file_path);
}

void RenderProcessHostImpl::DisableAudioDebugRecordings() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);

  aec_dump_manager_.Stop();
}

RenderProcessHostImpl::WebRtcStopRtpDumpCallback
RenderProcessHostImpl::StartRtpDump(bool incoming,
                                    bool outgoing,
                                    WebRtcRtpPacketCallback packet_callback) {
#if BUILDFLAG(IS_P2P_ENABLED)
  p2p_socket_dispatcher_host_->StartRtpDump(incoming, outgoing,
                                            std::move(packet_callback));

  return base::BindOnce(&P2PSocketDispatcherHost::StopRtpDump,
                        p2p_socket_dispatcher_host_->GetWeakPtr());
#else
  return base::DoNothing();
#endif  // BUILDFLAG(IS_P2P_ENABLED)
}

IPC::ChannelProxy* RenderProcessHostImpl::GetChannel() {
  return channel_.get();
}

bool RenderProcessHostImpl::FastShutdownStarted() {
  return fast_shutdown_started_;
}

// static
void RenderProcessHostImpl::RegisterHost(ChildProcessId host_id,
                                         RenderProcessHost* host) {
  TRACE_EVENT(
      "shutdown", "RenderProcessHostImpl::RegisterHost",
      [&](perfetto::EventContext ctx) {
        // TODO(crbug.com/379869738): Refactor to remove GetUnsafeValue.
        ctx.event<ChromeTrackEvent>()->set_render_process_host()->set_id(
            host_id.GetUnsafeValue());
      });
  GetAllHosts().AddWithID(host, host_id);
}

// static
void RenderProcessHostImpl::UnregisterHost(ChildProcessId host_id) {
  RenderProcessHost* host = GetAllHosts().Lookup(host_id);
  if (!host)
    return;
  TRACE_EVENT(
      "shutdown", "RenderProcessHostImpl::UnregisterHost",
      [&](perfetto::EventContext ctx) {
        // TODO(crbug.com/379869738): Refactor to remove GetUnsafeValue.
        ctx.event<ChromeTrackEvent>()->set_render_process_host()->set_id(
            host_id.GetUnsafeValue());
      });

  GetAllHosts().Remove(host_id);

  // Log after updating the GetAllHosts() list but before deleting the host.
  MAYBEVLOG(3) << __func__ << "(" << host_id << ")" << std::endl
               << GetCurrentHostMapDebugString(
                      static_cast<SiteProcessCountTracker*>(
                          host->GetBrowserContext()->GetUserData(
                              kCommittedSiteProcessCountTrackerKey)));

  if (IsEmptyRendererProcessesReuseAllowed()) {
    // Remove this host from the tracker of empty processes. This guarantees
    // the tracker is cleaned up if the process is destroyed if the standard
    // RenderProcessHostImpl::Cleanup() path is bypassed (e.g.
    // MockRenderProcessHost in unit tests).
    SiteProcessCountTracker::GetInstance(host->GetBrowserContext(),
                                         kEmptySiteProcessCountTrackerKey)
        ->ClearProcessForAllSites(host_id);
  }

  // Look up the map of site to process for the given browser_context,
  // in case we need to remove this process from it.  It will be registered
  // under any sites it rendered that use process-per-site mode.
  SiteProcessMap* map =
      GetSiteProcessMapForBrowserContext(host->GetBrowserContext());

  map->RemoveProcess(host);
}

// static
void RenderProcessHostImpl::RegisterCreationObserver(
    RenderProcessHostCreationObserver* observer) {
  CHECK(BrowserThread::CurrentlyOn(BrowserThread::UI) ||
            // Android unit tests trigger the thread uninitialized case.
            !BrowserThread::IsThreadInitialized(BrowserThread::UI),
        base::NotFatalUntil::M152);
  GetAllCreationObservers().push_back(observer);
}

// static
void RenderProcessHostImpl::UnregisterCreationObserver(
    RenderProcessHostCreationObserver* observer) {
  CHECK(BrowserThread::CurrentlyOn(BrowserThread::UI) ||
            // Chrome OS and Android unit tests trigger the thread uninitialized
            // case.
            !BrowserThread::IsThreadInitialized(BrowserThread::UI),
        base::NotFatalUntil::M152);
  auto iter = std::ranges::find(GetAllCreationObservers(), observer);
  CHECK(iter != GetAllCreationObservers().end());
  GetAllCreationObservers().erase(iter);
}

// static
RenderProcessHost::FilterURLResult RenderProcessHostImpl::FilterURL(
    RenderProcessHost* rph,
    bool empty_allowed,
    GURL* url) {
  if (empty_allowed && url->is_empty()) {
    return FilterURLResult::kAllowed;
  }

  if (!url->is_valid()) {
    // Have to use about:blank for the denied case, instead of an empty GURL.
    // This is because the browser treats navigation to an empty GURL as a
    // navigation to the home page. This is often a privileged page
    // (chrome://newtab/) which is exactly what we don't want.
    TRACE_EVENT1("navigation", "RenderProcessHost::FilterURL - invalid URL",
                 "process_id", rph->GetID().value());
    VLOG(1) << "Blocked invalid URL";
    base::UmaHistogramEnumeration("BrowserRenderProcessHost.BlockedByFilterURL",
                                  BlockedURLReason::kInvalidURL);

    *url = GURL(kBlockedURL);
    return FilterURLResult::kBlocked;
  }

  ChildProcessSecurityPolicyImpl* policy =
      ChildProcessSecurityPolicyImpl::GetInstance();
  if (!policy->CanRequestURL(rph->GetID(), *url)) {
    // If this renderer is not permitted to request this URL, we invalidate
    // the URL.  This prevents us from storing the blocked URL and becoming
    // confused later.
    TRACE_EVENT2("navigation",
                 "RenderProcessHost::FilterURL - failed CanRequestURL",
                 "process_id", rph->GetID().value(), "url", url->spec());
    VLOG(1) << "Blocked URL " << url->spec();
    base::UmaHistogramEnumeration("BrowserRenderProcessHost.BlockedByFilterURL",
                                  BlockedURLReason::kFailedCanRequestURLCheck);

    *url = GURL(kBlockedURL);
    return FilterURLResult::kBlocked;
  }
  return FilterURLResult::kAllowed;
}

// static
bool RenderProcessHostImpl::IsSuitableHost(
    RenderProcessHost* host,
    const IsolationContext& isolation_context,
    const SiteInfo& site_info) {
  TRACE_EVENT("navigation", "RenderProcessHostImpl::IsSuitableHost",
              ChromeTrackEvent::kRenderProcessHost, *host);
  BrowserContext* browser_context = isolation_context.browser_context();
  CHECK(browser_context, base::NotFatalUntil::M152);
  if (run_renderer_in_process()) {
    DCHECK_EQ(host->GetBrowserContext(), browser_context)
        << " Single-process mode does not support multiple browser contexts.";
    return true;
  }

  if (host->GetBrowserContext() != browser_context) {
    TRACE_EVENT_INSTANT(
        "navigation", "NotSuitableHost: BrowserContext diff",
        ChromeTrackEvent::kChromeBrowserContext, *host->GetBrowserContext(),
        ChromeTrackEvent::kChromeBrowserContext, *browser_context);
    return false;
  }

  // Do not allow sharing of guest and non-guest hosts.  Note that we also
  // enforce that `host` and `site_info` must belong to the same
  // StoragePartition via the InSameStoragePartition() check below.
  if (host->IsForGuestsOnly() != site_info.IsGuest()) {
    return false;
  }

  // If this process has a different JIT policy to the site then it can't be
  // reused.
  if (host->IsJitDisabled() != site_info.is_jit_disabled())
    return false;

  // If this process has a different v8 optimization policy to the site then it
  // can't be reused.
  if (host->AreV8OptimizationsDisabled() !=
      site_info.are_v8_optimizations_disabled()) {
    return false;
  }

  // PDF and non-PDF content cannot share processes.
  if (host->IsPdf() != site_info.is_pdf())
    return false;

  ProcessLock process_lock = host->GetProcessLock();

  // Check whether the given host and the intended site_info will be using the
  // same StoragePartition, since a RenderProcessHost can only support a
  // single StoragePartition.  This is relevant for packaged apps.
  StoragePartition* dest_partition = browser_context->GetStoragePartition(
      site_info.GetStoragePartitionConfig());
  if (!host->InSameStoragePartition(dest_partition)) {
    TRACE_EVENT_INSTANT("navigation", "NotSuitableHost: StoragePartition diff");
    return false;
  }

  // If this process has a different v8 feature flag override policy then it
  // can't be reused.
  if (host->DisallowV8FeatureFlagOverrides() !=
      GetContentClient()->browser()->DisallowV8FeatureFlagOverridesForSite(
          site_info.site_url())) {
    return false;
  }

  // Check WebUI bindings and origin locks.  Note that |lock_url| may differ
  // from |site_url| if an effective URL is used.
  bool host_has_web_ui_bindings =
      ChildProcessSecurityPolicyImpl::GetInstance()->HasWebUIBindings(
          host->GetID());
  if (host->HostHasNotBeenUsed()) {
    // If the host hasn't been used, it won't have the expected WebUI bindings
    // or origin locks just *yet* - skip the checks in this case.  One example
    // where this case can happen is when the spare RenderProcessHost gets
    // used.
    CHECK(!host_has_web_ui_bindings);
    // Unused processes should never have valid process locks.
    if (!process_lock.is_invalid()) {
      SCOPED_CRASH_KEY_STRING256("ISH.UnusedButValid", "process_lock",
                                 process_lock.ToString());
      SCOPED_CRASH_KEY_STRING256("ISH.UnusedButValid", "site_info",
                                 site_info.GetDebugString());
      NOTREACHED() << "IsSuitableHost found a process that is marked as unused "
                      "but has a valid process lock: "
                   << process_lock;
    }
  } else {
    // WebUI checks.
    bool url_is_for_web_ui =
        WebUIControllerFactoryRegistry::GetInstance()->UseWebUIForURL(
            browser_context, site_info.site_url());
    if (host_has_web_ui_bindings && !url_is_for_web_ui) {
      TRACE_EVENT_INSTANT(
          "navigation",
          "NotSuitableHost: has WebUI bindings, url is non-WebUI");
      return false;
    }
    // A host with no bindings is not necessarily unsuitable for a WebUI, but we
    // incorrectly return false here. For example, some WebUIs, like
    // chrome://process-internals, don't have bindings, so this method would
    // return false for a chrome://process-internals host and a
    // chrome://process-internals target URL.
    // TODO(crbug.com/40736874): Don't return false for suitable WebUI hosts
    // and WebUI target URLs.
    //
    // Note that an initial RenderFrameHost's unused process won't have
    // bindings, but it is ok to reuse it for a WebUI navigation in that same
    // frame.  This is accounted for by `IsUnusedAndTiedToBrowsingInstance()`;
    // see its implementation for more details.
    if (!host_has_web_ui_bindings && url_is_for_web_ui &&
        !IsUnusedAndTiedToBrowsingInstance(host, isolation_context)) {
      TRACE_EVENT_INSTANT("navigation",
                          "NotSuitableHost: no WebUI bindings, url is WebUI");
      return false;
    }

    // Hosts and destinations with different embedder-imposed isolation (e.g.
    // PDF vs non-PDF, privileged vs non-privileged or differing feature ids, or
    // differing unique-instance ids) cannot share a process. Note that the
    // explicit `IsPdf()` check above is still needed to disallow spare
    // processes from being used for PDF, because PDF processes (but not
    // unique-instance or privileged processes) require a custom command-line
    // flag that spare processes don't have.
    if (process_lock.embedder_isolation_info() !=
        site_info.embedder_isolation_info()) {
      return false;
    }

    if (process_lock.IsLockedToSite()) {
      // If this process is locked to a site, it cannot be reused for a
      // destination that doesn't require a dedicated process, even for the
      // same site. This can happen with dynamic isolated origins (see
      // https://crbug.com/950453).
      if (!site_info.ShouldLockProcessToSite(isolation_context)) {
        TRACE_EVENT_INSTANT("navigation",
                            "NotSuitableHost: locked, site should not lock");
        return false;
      }

      // If the destination requires a different process lock, this process
      // cannot be used.
      if (process_lock != ProcessLock::FromSiteInfo(site_info)) {
        TRACE_EVENT_INSTANT("navigation", "NotSuitableHost: ProcessLock diff");
        return false;
      }
    } else {
      // Even when this process is not locked to a site, it is still associated
      // with a particular isolation configuration.  Ensure that it cannot be
      // reused for destinations with incompatible isolation requirements.
      if (process_lock.AllowsAnySite() &&
          !process_lock.IsCompatibleWithWebExposedIsolation(site_info)) {
        TRACE_EVENT_INSTANT("navigation",
                            "NotSuitableHost: WebExposedIsolation diff");
        return false;
      }

      // Sites from different shards must never share a process (see
      // BrowserContext::SetSitesForEmbedderShard()). A used process's shard is
      // recorded on its ProcessLock (see ProcessLock::shard()), while an unused
      // process can still be used for any shard.
      if (!host->IsUnused() && process_lock.shard() != site_info.shard()) {
        TRACE_EVENT_INSTANT("navigation", "NotSuitableHost: shard diff");
        return false;
      }

      if (!host->IsUnused() &&
          site_info.ShouldLockProcessToSite(isolation_context)) {
        // If this process has been used to host any other content, it cannot
        // be reused if the destination site requires a dedicated process and
        // should use a process locked to just that site.
        TRACE_EVENT_INSTANT("navigation",
                            "NotSuitableHost: unused, site needs lock");
        return false;
      }
    }
  }

  // If this site_info is going to require a dedicated process, then check
  // whether this process has a pending navigation to a URL for which
  // SiteInstance does not assign site URLs.  If this is the case, it is not
  // safe to reuse this process for a navigation which itself assigns site
  // URLs, since in that case the latter navigation could lock this process
  // before the commit for the siteless URL arrives, resulting in a renderer
  // kill. See https://crbug.com/970046.
  if (SiteInstance::ShouldAssignSiteForURL(site_info.site_url()) &&
      site_info.RequiresDedicatedProcess(isolation_context)) {
    SiteProcessCountTracker* pending_tracker =
        static_cast<SiteProcessCountTracker*>(
            browser_context->GetUserData(kPendingSiteProcessCountTrackerKey));
    if (pending_tracker &&
        pending_tracker->ContainsNonReusableSiteForHost(host)) {
      TRACE_EVENT_INSTANT("navigation",
                          "NotSuitableHost: contains non-reusable site");
      return false;
    }
  }

  // Finally, let the embedder decide if there are any last reasons to consider
  // this process unsuitable. This check is last so that it cannot override any
  // of the earlier reasons.
  return GetContentClient()->browser()->IsSuitableHost(host, site_info);
}

// static
bool RenderProcessHostImpl::MayReuseAndIsSuitable(
    RenderProcessHost* host,
    const IsolationContext& isolation_context,
    const SiteInfo& site_info) {
  TRACE_EVENT("navigation", "RenderProcessHostImpl::MayReuseAndIsSuitable",
              ChromeTrackEvent::kRenderProcessHost, *host);
  // Don't check for renderer responsiveness in single-process mode - even if
  // it's unresponsive we can't create another one and trying will crash us.
  return host->MayReuseHost() &&
         IsSuitableHost(host, isolation_context, site_info) &&
         (run_renderer_in_process() || !IsRendererUnresponsive(host));
}

// static
bool RenderProcessHostImpl::MayReuseAndIsSuitable(
    RenderProcessHost* host,
    SiteInstanceImpl* site_instance) {
  return MayReuseAndIsSuitable(host, site_instance->GetIsolationContext(),
                               site_instance->GetSiteInfo());
}

// static
bool RenderProcessHostImpl::HasWarmLockedProcess(
    BrowserContext* browser_context,
    const IsolationContext& isolation_context,
    const SiteInfo& site_info,
    ProcessReusePolicy process_reuse_policy) {
  if (!ShouldTrackProcessForSite(site_info)) {
    return false;
  }

  for (SiteProcessCountTracker* tracker :
       GetWarmProcessTrackers(browser_context, process_reuse_policy)) {
    if (tracker->HasReusableLockedProcess(isolation_context, site_info,
                                          process_reuse_policy)) {
      return true;
    }
  }

  return false;
}

// static
bool RenderProcessHostImpl::IsReusableWarmLockedProcess(
    RenderProcessHost* host,
    const IsolationContext& isolation_context,
    const SiteInfo& site_info,
    ProcessReusePolicy process_reuse_policy) {
  CHECK(host);
  if (!ShouldTrackProcessForSite(site_info) ||
      !SiteProcessCountTracker::IsLockedProcessEligibleForReuse(
          host, isolation_context, site_info, process_reuse_policy)) {
    return false;
  }

  for (SiteProcessCountTracker* tracker : GetWarmProcessTrackers(
           host->GetBrowserContext(), process_reuse_policy)) {
    if (tracker->Contains(site_info, host->GetID())) {
      return true;
    }
  }

  return false;
}

// static
bool RenderProcessHostImpl::ShouldDelayProcessShutdown() {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  return true;
#else
  return false;
#endif
}

// static
bool RenderProcessHost::run_renderer_in_process() {
  return g_run_renderer_in_process;
}

// static
void RenderProcessHost::SetRunRendererInProcess(bool value) {
  g_run_renderer_in_process = value;

  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (value) {
    if (!command_line->HasSwitch(switches::kLang)) {
      // Modify the current process' command line to include the browser
      // locale, as the renderer expects this flag to be set.
      const base::i18n::LanguageTag locale =
          GetContentClient()->browser()->GetApplicationLocale();
      command_line->AppendSwitchASCII(switches::kLang, locale.tag_string());
    }
    // TODO(piman): we should really send configuration through bools rather
    // than by parsing strings, i.e. sending an IPC rather than command line
    // args. crbug.com/314909
    AppendCompositorCommandLineFlags(command_line);
  }
}

// static
void RenderProcessHost::ShutDownInProcessRenderer() {
  base::ScopedAllowBaseSyncPrimitivesOutsideBlockingScope
      allow_base_sync_primitives;
  RenderProcessHostImpl::ShutDownInProcessRenderer();
}

// static
RenderProcessHost::iterator RenderProcessHost::AllHostsIterator() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  return iterator(&GetAllHosts());
}

// static
RenderProcessHost* RenderProcessHost::FromID(int render_process_id) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  return GetAllHosts().Lookup(ChildProcessId(render_process_id));
}

RenderProcessHost* RenderProcessHost::FromID(ChildProcessId render_process_id) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  return GetAllHosts().Lookup(render_process_id);
}

// static
size_t RenderProcessHostImpl::GetCount() {
  return GetAllHosts().size();
}

// static
size_t RenderProcessHostImpl::GetLiveCount() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);

  size_t count = 0;
  for (auto iter = RenderProcessHost::AllHostsIterator(); !iter.IsAtEnd();
       iter.Advance()) {
    RenderProcessHost& render_process_host = *iter.GetCurrentValue();
    if (render_process_host.IsInitializedAndNotDead()) {
      count++;
    }
  }
  return count;
}

// static
size_t RenderProcessHostImpl::GetProcessCountForLimit() {
  // Let the embedder specify a number of processes to ignore when checking
  // against the process limit, to avoid forcing normal pages to reuse processes
  // too soon.
  size_t process_count_to_ignore =
      GetContentClient()->browser()->GetProcessCountToIgnoreForLimit();
  CHECK_LE(process_count_to_ignore, RenderProcessHostImpl::GetCount());
  return RenderProcessHostImpl::GetCount() - process_count_to_ignore;
}

// static
bool RenderProcessHost::IsProcessLimitReached() {
  if (run_renderer_in_process())
    return true;

  // NOTE: Sometimes it's necessary to create more render processes than
  //       GetMaxRendererProcessCount(), for instance when we want to create
  //       a renderer process for a browser context that has no existing
  //       renderers. This is OK in moderation, since the
  //       GetMaxRendererProcessCount() is conservative.
  size_t process_count = RenderProcessHostImpl::GetProcessCountForLimit();
  if (process_count >= GetMaxRendererProcessCount()) {
    MAYBEVLOG(4) << __func__
                 << ": process_count >= GetMaxRendererProcessCount() ("
                 << process_count << " >= " << GetMaxRendererProcessCount()
                 << ") - will try to reuse an existing process";
    // The Finch experiment is *only* for users who go over the process limit.
    // This ensures that the experiment only measures the impact on affected
    // users, as the experiment is configured with "starts_active" set to false
    // (meaning it only collects data from users who reach this code).
#if !BUILDFLAG(IS_ANDROID)
    if (base::FeatureList::IsEnabled(features::kRemoveRendererProcessLimit)) {
      // This is used for tests. To avoid changing test behaviors, don't
      // change the behavior when it is set.
      if (g_max_renderer_count_override) {
        return process_count >= g_max_renderer_count_override;
      }
      size_t sys_limit = GetPlatformProcessLimit();
      if (sys_limit == kUnknownPlatformProcessLimit) {
        return false;
      }
      return process_count >= sys_limit;
    }
#endif
    return true;
  }

  return false;
}

namespace {

// Returns the processes in `browser_context` that are used for `shard` and
// aren't locked to a site or spare. If `include_unused` is true, also returns
// unused processes, since those can still be used for any shard.
std::vector<RenderProcessHost*> GetProcessHostsForShard(
    BrowserContext* browser_context,
    SiteShard shard,
    bool include_unused) {
  std::vector<RenderProcessHost*> hosts;
  for (RenderProcessHost::iterator iter(RenderProcessHost::AllHostsIterator());
       !iter.IsAtEnd(); iter.Advance()) {
    RenderProcessHost* host = iter.GetCurrentValue();
    if (host->GetBrowserContext() != browser_context || host->IsSpare()) {
      continue;
    }
    const ProcessLock process_lock = host->GetProcessLock();
    if (process_lock.IsLockedToSite()) {
      continue;
    }
    if (host->IsUnused()) {
      if (include_unused) {
        hosts.push_back(host);
      }
    } else if (process_lock.shard() == shard) {
      hosts.push_back(host);
    }
  }
  return hosts;
}

}  // namespace

// static
bool RenderProcessHostImpl::IsPerShardProcessLimitReached(
    BrowserContext* browser_context,
    SiteShard shard) {
  const size_t limit = GetMaxRendererProcessCountPerShard(browser_context);
  if (limit == 0) {
    return false;
  }

  return GetProcessHostsForShard(browser_context, shard,
                                 /*include_unused=*/true)
             .size() >= limit;
}

// static
bool RenderProcessHostImpl::AreAllShardsAtProcessLimit(
    BrowserContext* browser_context) {
  // The shards of `browser_context` are the first GetShardCount() values of
  // SiteShard. For a BrowserContext without an embedder shard, that has to be
  // the default shard, which is why it must be the first value.
  static_assert(static_cast<size_t>(SiteShard::kDefault) == 0u);
  const size_t shard_count =
      BrowserContextImpl::From(browser_context)->GetShardCount();
  // TODO(crbug.com/590120856): Only check the shard that the spare is meant
  // for once spares can be warmed up for a specific shard.
  for (size_t i = 0; i < shard_count; ++i) {
    if (!IsPerShardProcessLimitReached(browser_context,
                                       static_cast<SiteShard>(i))) {
      return false;
    }
  }
  return true;
}

// static
RenderProcessHost* RenderProcessHostImpl::GetExistingProcessHost(
    SiteInstanceImpl* site_instance) {
  TRACE_EVENT("navigation", "RenderProcessHostImpl::GetExistingProcessHost",
              ChromeTrackEvent::kSiteInstance, site_instance);
  // First figure out which existing renderers we can use.
  std::vector<RenderProcessHost*> suitable_renderers;
  suitable_renderers.reserve(RenderProcessHostImpl::GetCount());

  for (iterator iter(AllHostsIterator()); !iter.IsAtEnd(); iter.Advance()) {
    // The spare RenderProcessHost will have been considered by this point.
    // Ensure it is not added to the collection of suitable renderers.
    if (iter.GetCurrentValue()->IsSpare()) {
      continue;
    }
    if (MayReuseAndIsSuitable(iter.GetCurrentValue(), site_instance))
      suitable_renderers.push_back(iter.GetCurrentValue());
  }

  MAYBEVLOG(4) << __func__ << ": Found " << suitable_renderers.size()
               << " suitable process hosts out of "
               << RenderProcessHostImpl::GetCount() << ".";

  // Now pick a random suitable renderer, if we have any.
  if (!suitable_renderers.empty()) {
    return base::RandomChoice(suitable_renderers);
  }

  return nullptr;
}

// static
bool RenderProcessHostImpl::HasExistingProcessHostForShardAtLimit(
    const IsolationContext& isolation_context,
    const SiteInfo& site_info) {
  return GetExistingProcessHostForShardAtLimit(isolation_context, site_info) !=
         nullptr;
}

// static
RenderProcessHost* RenderProcessHostImpl::GetExistingProcessHostForShardAtLimit(
    const IsolationContext& isolation_context,
    const SiteInfo& site_info) {
  BrowserContext* browser_context = isolation_context.browser_context();
  const size_t per_shard_limit =
      GetMaxRendererProcessCountPerShard(browser_context);
  auto is_global_limit_reached = [&]() {
    return BrowserContextImpl::From(browser_context)->HasShards() &&
           base::FeatureList::IsEnabled(features::kReuseShardProcessAtLimit) &&
           IsProcessLimitReached();
  };
  if (per_shard_limit == 0 && !is_global_limit_reached()) {
    return nullptr;
  }

  // Shards only apply to sites that don't require a dedicated process
  // (dedicated-process SiteInfos always have kDefault as their shard), so we
  // shouldn't match unlocked kDefault hosts for them or scan all hosts
  // unnecessarily.
  if (site_info.RequiresDedicatedProcess(isolation_context)) {
    return nullptr;
  }

  std::vector<RenderProcessHost*> hosts = GetProcessHostsForShard(
      browser_context, site_info.shard(), /*include_unused=*/false);
  if (hosts.empty() || (per_shard_limit > 0 && hosts.size() < per_shard_limit &&
                        !is_global_limit_reached())) {
    return nullptr;
  }
  std::erase_if(hosts, [&](RenderProcessHost* host) {
    return !MayReuseAndIsSuitable(host, isolation_context, site_info);
  });
  return hosts.empty() ? nullptr : base::RandomChoice(hosts);
}

// static
RenderProcessHost* RenderProcessHostImpl::GetSoleProcessHostForSite(
    const IsolationContext& isolation_context,
    const SiteInfo& site_info) {
  // Look up the map of site to process for the given browser_context.
  SiteProcessMap* map =
      GetSiteProcessMapForBrowserContext(isolation_context.browser_context());

  // See if we have an existing process with appropriate bindings for this
  // site. If not, the caller should create a new process and register it.
  // Note that MayReuseAndIsSuitable expects a SiteInfo rather than the full
  // |url|.
  RenderProcessHost* host = map->FindProcess(site_info);
  if (host && !MayReuseAndIsSuitable(host, isolation_context, site_info)) {
    // The registered process does not have an appropriate set of bindings for
    // the url.  Remove it from the map so we can register a better one.
    RecordAction(
        base::UserMetricsAction("BindingsMismatch_GetProcessHostPerSite"));
    map->RemoveProcess(host);
    host = nullptr;
  }

  return host;
}

void RenderProcessHostImpl::RegisterSoleProcessHostForSite(
    RenderProcessHost* process,
    SiteInstanceImpl* site_instance) {
  CHECK(process, base::NotFatalUntil::M152);
  CHECK(site_instance, base::NotFatalUntil::M152);

  // Look up the map of site to process for site_instance's BrowserContext.
  SiteProcessMap* map =
      GetSiteProcessMapForBrowserContext(site_instance->GetBrowserContext());

  // Only register valid, non-empty sites.  Empty or invalid sites will not
  // use process-per-site mode.  We cannot check whether the process has
  // appropriate bindings here, because the bindings have not yet been
  // granted.
  if (!site_instance->GetSiteInfo().is_empty())
    map->RegisterProcess(site_instance->GetSiteInfo(), process);
}

// static
RenderProcessHost* RenderProcessHostImpl::GetProcessHostForSiteInstance(
    SiteInstanceImpl* site_instance,
    const ProcessAllocationContext& allocation_context) {
  TRACE_EVENT("navigation",
              "RenderProcessHostImpl::GetProcessHostForSiteInstance",
              ChromeTrackEvent::kSiteInstance, site_instance);
  const SiteInfo& site_info = site_instance->GetSiteInfo();
  ProcessReusePolicy process_reuse_policy =
      site_instance->process_reuse_policy();
  RenderProcessHost* render_process_host = nullptr;

  bool is_unmatched_service_worker = site_instance->is_for_service_worker();
  BrowserContext* browser_context = site_instance->GetBrowserContext();
  // First, attempt to reuse an existing RenderProcessHost if necessary.
  switch (process_reuse_policy) {
    case ProcessReusePolicy::kProcessPerSite: {
      render_process_host = GetSoleProcessHostForSite(
          site_instance->GetIsolationContext(), site_info);
      break;
    }
    case ProcessReusePolicy::kReusePendingOrCommittedSiteSubframe:
    case ProcessReusePolicy::kReusePendingOrCommittedSiteWorker: {
      render_process_host = FindReusableProcessHostForSiteInstance(
          site_instance, process_reuse_policy);
      UMA_HISTOGRAM_BOOLEAN(
          "SiteIsolation.ReusePendingOrCommittedSite.CouldReuse2",
          render_process_host != nullptr);
      if (render_process_host) {
        is_unmatched_service_worker = false;
        render_process_host->StopTrackingProcessForShutdownDelay();
      }
      break;
    }
    case ProcessReusePolicy::
        kReusePendingOrCommittedSiteWithMainFrameThreshold: {
      CHECK(base::FeatureList::IsEnabled(
          features::kProcessPerSiteUpToMainFrameThreshold));
      [[fallthrough]];
    }
    case ProcessReusePolicy::kReusePrerenderingProcessForMainFrame: {
      render_process_host = FindReusableProcessHostForSiteInstance(
          site_instance, process_reuse_policy);
      if (render_process_host) {
        is_unmatched_service_worker = false;
        render_process_host->StopTrackingProcessForShutdownDelay();
      }
      break;
    }
    default: {
      break;
    }
  }

  // If not, attempt to reuse an existing process with an unmatched service
  // worker for this site. Exclude cases where the policy is DEFAULT and the
  // site instance is for a service worker. We use DEFAULT when we have failed
  // to start the service worker before and want to use a new process.
  if (!render_process_host &&
      !(process_reuse_policy == ProcessReusePolicy::kDefault &&
        site_instance->is_for_service_worker())) {
    render_process_host =
        UnmatchedServiceWorkerProcessTracker::MatchWithSite(site_instance);
  }

  if (!render_process_host && IsEmptyRendererProcessesReuseAllowed()) {
    // If not (or if none found), see if an empty host can be used.
    render_process_host =
        FindEmptyBackgroundHostForReuse(browser_context, site_instance);
  }

  // WebUIs that specify a shared process lock host should try to share an
  // existing RenderProcessHost with other WebUIs using the same lock host.
  if (!render_process_host && WebUIConfigMap::GetInstance()
                                  .GetProcessLockHost(site_info.site_url())
                                  .has_value()) {
    render_process_host = GetExistingProcessHost(site_instance);
  }

  // If this SiteInstance's shard has reached its per-shard process limit,
  // reuse a suitable existing process in that shard. This is done before
  // considering the spare, since the spare isn't tied to a shard and may be
  // meant for another shard.
  // TODO(crbug.com/590120856): Merge this into the IsProcessLimitReached()
  // check below once spares can be warmed up for a specific shard.
  if (!render_process_host &&
      IsPerShardProcessLimitReached(browser_context, site_info.shard())) {
    // Prefer a process that is already used for the shard. An unused process
    // would become another process of the shard.
    render_process_host = GetExistingProcessHostForShardAtLimit(
        site_instance->GetIsolationContext(), site_info);
    if (!render_process_host) {
      render_process_host = GetExistingProcessHost(site_instance);
    }
  }
  if (render_process_host) {
    site_instance->set_process_assignment(
        SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS);
  }

  // If not (or if none found), see if the spare RenderProcessHost can be used.
  auto& spare_process_manager = SpareRenderProcessHostManagerImpl::Get();
  bool spare_was_taken = false;
  if (!render_process_host) {
    render_process_host = spare_process_manager.MaybeTakeSpare(
        browser_context, site_instance, allocation_context);
    if (render_process_host) {
      // A spare process is being taken, which is a fallback from reusing an
      // existing live process. Record this as a potential missed opportunity to
      // have reused a recently destroyed process instead. This informs process
      // keep-alive strategies.
      RecordMissedReuseOpportunityMetric(site_instance, allocation_context);

      site_instance->set_process_assignment(
          SiteInstanceProcessAssignment::USED_SPARE_PROCESS);
      spare_was_taken = true;
    }
  }

  // If not (or if none found), see if the process limit was reached, in which
  // case an existing process should be used if possible."
  if (!render_process_host && IsProcessLimitReached()) {
    // Prefer a process that is already used for this SiteInstance's shard. An
    // unused process, such as the one that a navigation is leaving (see
    // RenderFrameHostManager::DetermineSiteInstanceForURL()), would become
    // another process of that shard.
    render_process_host = GetExistingProcessHostForShardAtLimit(
        site_instance->GetIsolationContext(), site_info);
    if (!render_process_host) {
      render_process_host = GetExistingProcessHost(site_instance);
    }
    if (render_process_host) {
      site_instance->set_process_assignment(
          SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS);
    }
  }

  if (render_process_host) {
    base::UmaHistogramBoolean(
        "BrowserRenderProcessHost.ExistingRendererIsInitializedAndNotDead",
        render_process_host->IsInitializedAndNotDead());
    if (base::FeatureList::IsEnabled(features::kEnsureExistingRendererAlive)) {
      render_process_host->Init();
    }
  }

  // If we found a process to reuse, double-check that it is suitable for
  // |site_instance|. For example, if the SiteInfo for |site_instance| requires
  // a dedicated process, we should never pick a process used by, or locked to,
  // a different site.
  if (render_process_host && !RenderProcessHostImpl::MayReuseAndIsSuitable(
                                 render_process_host, site_instance)) {
    base::debug::SetCrashKeyString(bad_message::GetRequestedSiteInfoKey(),
                                   site_info.GetDebugString());
    ChildProcessSecurityPolicyImpl::GetInstance()->LogKilledProcessOriginLock(
        render_process_host->GetDeprecatedID());
    NOTREACHED() << "Unsuitable process reused for site " << site_info;
  }

  // Otherwise, create a new RenderProcessHost.
  if (!render_process_host) {
    // All other process reuse strategies have failed. Before creating a new
    // process, which is the most expensive fallback, check if a suitable
    // process was recently destroyed. This metric helps evaluate the
    // effectiveness of process keep-alive heuristics.
    RecordMissedReuseOpportunityMetric(site_instance, allocation_context);

    // Pass a null StoragePartition. Tests with TestBrowserContext using a
    // RenderProcessHostFactory may not instantiate a StoragePartition, and
    // creating one here with GetStoragePartition() can run into cross-thread
    // issues as TestBrowserContext initialization is done on the main thread.
    bool is_for_outermost_main_frame =
        allocation_context.navigation_context.has_value() &&
        allocation_context.navigation_context->is_outermost_main_frame;
    render_process_host = CreateRenderProcessHost(
        browser_context, site_instance, /*is_spare_renderer=*/false,
        is_for_outermost_main_frame);

    site_instance->set_process_assignment(
        SiteInstanceProcessAssignment::CREATED_NEW_PROCESS);
  }

  // It is important to call PrepareForFutureRequests *after* potentially
  // creating a process a few statements earlier - doing this avoids violating
  // the process limit.
  //
  // We should not warm-up another spare if the spare was not taken, because
  // in this case we might have created a new process - we want to avoid
  // spawning two processes at the same time.  In this case the call to
  // PrepareForFutureRequests will be postponed until later (e.g. until the
  // navigation commits or a cross-site redirect happens).
  if (spare_was_taken) {
    spare_process_manager.PrepareForFutureRequests(
        browser_context,
        GetContentClient()->browser()->GetSpareRendererDelayForSiteURL(
            site_instance->GetSecurityPrincipal().GetDeprecatedSiteURL()));
  }

  if (is_unmatched_service_worker) {
    UnmatchedServiceWorkerProcessTracker::Register(render_process_host,
                                                   site_instance);
  }

  // Make sure the chosen process is in the correct StoragePartition for the
  // SiteInstance.
  CHECK(render_process_host->InSameStoragePartition(
      browser_context->GetStoragePartition(site_instance,
                                           false /* can_create */)));

  base::UmaHistogramEnumeration(
      "BrowserRenderProcessHost.SiteInstanceRenderProcessAssignment",
      site_instance->GetLastProcessAssignmentOutcome());
  if (site_instance->GetLastProcessAssignmentOutcome() ==
      SiteInstanceProcessAssignment::REUSED_EXISTING_PROCESS) {
    base::UmaHistogramEnumeration(
        "BrowserRenderProcessHost.ReuseExistingProcess.ReusePolicy",
        process_reuse_policy);
  }
  MAYBEVLOG(2) << __func__ << "(" << site_info << ") selected process host "
               << render_process_host->GetID().value() << " using assignment \""
               << site_instance->GetLastProcessAssignmentOutcome() << "\""
               << std::endl
               << GetCurrentHostMapDebugString(
                      static_cast<SiteProcessCountTracker*>(
                          browser_context->GetUserData(
                              kCommittedSiteProcessCountTrackerKey)));

  return render_process_host;
}

void RenderProcessHostImpl::CreateMetricsAllocator() {
  // Create a persistent memory segment for renderer histograms only if
  // they're active in the browser.
  if (!base::GlobalHistogramAllocator::Get()) {
    return;
  }

  // Get the renderer histogram shared memory configuration.
  auto shared_memory_config =
      GetHistogramSharedMemoryConfig(PROCESS_TYPE_RENDERER);
  CHECK(shared_memory_config.has_value());

  // Create the shared memory region and allocator.
  // TODO(crbug.com/379869738): Remove GetUnsafeValue.
  auto shared_memory = base::HistogramSharedMemory::Create(
      GetID().GetUnsafeValue(), shared_memory_config.value());
  if (shared_memory.has_value()) {
    metrics_memory_region_ =
        MakeRefCounted<base::RefCountedData<base::UnsafeSharedMemoryRegion>>(
            std::move(shared_memory->region));
    metrics_allocator_ = std::move(shared_memory->allocator);
  }
}

void RenderProcessHostImpl::CreateCrashMemoryMetricsBuffer() {
  base::UnsafeSharedMemoryRegion shared_metrics_buffer =
      base::UnsafeSharedMemoryRegion::Create(
          sizeof(blink::OomInterventionMetrics));
  if (shared_metrics_buffer.IsValid()) {
    crash_memory_metrics_mapping_ = shared_metrics_buffer.Map();
    if (crash_memory_metrics_mapping_.IsValid()) {
      std::ranges::fill(
          crash_memory_metrics_mapping_.GetMemoryAsSpan<uint8_t>(), 0);
      mojo::Remote<blink::mojom::CrashMemoryMetricsReporter> reporter;
      BindReceiver(reporter.BindNewPipeAndPassReceiver());
      reporter->SetSharedMemory(shared_metrics_buffer.Duplicate());
    }
  }
}

void RenderProcessHostImpl::ShareMetricsMemoryRegion() {
  // If passing the shared memory region on the command line is NOT enabled
  // then we pass it here via the renderer's HistogramController; otherwise,
  // give the HistogramController a default (invalid) region.
  // TODO(crbug.com/40818143): simplify to always pass an empty region or to
  // elide that param once passing the region via the command line if fully
  // launched.
  auto memory_region =
      metrics_memory_region_ &&
              !base::HistogramSharedMemory::PassOnCommandLineIsEnabled(
                  PROCESS_TYPE_RENDERER)
          ? std::move(metrics_memory_region_->data)
          : base::UnsafeSharedMemoryRegion();

  // Pass the shared memory region to use for future histogram transmission
  // (an invalid region if the region was already passed via the command line)
  // and ask the renderer to transmit any early histograms that did not get
  // stored in shared memory. This happens exactly once for each render process.
  metrics::HistogramController::GetInstance()->SetHistogramMemory(
      this, std::move(memory_region),
      metrics::HistogramController::ChildProcessMode::kGetHistogramData);

  // At this point the shared memory region has either been shared via command
  // line, or it has been given (moved) to the histogram controller. The render
  // process host no longer needs to track it. We can safely release the host's
  // reference.
  metrics_memory_region_.reset();
}

ChildProcessTerminationInfo RenderProcessHostImpl::GetChildTerminationInfo(
    bool already_dead) {
  CHECK(child_process_launcher_, base::NotFatalUntil::M152);

  ChildProcessTerminationInfo info;

  info = child_process_launcher_->GetChildTerminationInfo(already_dead);
  if (already_dead && info.status == base::TERMINATION_STATUS_STILL_RUNNING) {
    // May be in case of IPC error, if it takes long time for renderer
    // to exit. Child process will be killed in any case during
    // child_process_launcher_.reset(). Make sure we will not broadcast
    // RenderProcessExited with status TERMINATION_STATUS_STILL_RUNNING,
    // since this will break WebContentsImpl logic.
    info.status = base::TERMINATION_STATUS_PROCESS_CRASHED;
  }

#if BUILDFLAG(IS_ANDROID)
  PopulateTerminationInfoRendererFields(&info);
#endif  // BUILDFLAG(IS_ANDROID)

  return info;
}

void RenderProcessHostImpl::ProcessDied(
    const ChildProcessTerminationInfo& termination_info) {
  TRACE_EVENT0("content", "RenderProcessHostImpl::ProcessDied");
  // Our child process has died.  If we didn't expect it, it's a crash.
  // In any case, we need to let everyone know it's gone.
  // The OnChannelError notification can fire multiple times due to nested
  // sync calls to a renderer. If we don't have a valid channel here it means
  // we already handled the error.

  // If the shutdown was intentional, record the time it took.
  if (shutdown_requested_) {
    base::UmaHistogramMediumTimes(
        "Shutdown.Time.RenderProcess.Termination",
        base::TimeTicks::Now() - shutdown_start_time_);
  }

  // It should not be possible for us to be called re-entrantly.
  CHECK(!within_process_died_observer_, base::NotFatalUntil::M152);

  // It should not be possible for a process death notification to come in
  // while we are dying.
  CHECK(!deleting_soon_, base::NotFatalUntil::M152);

  child_process_launcher_.reset();
  renderer_process_security_state_.reset();
  metrics_memory_region_.reset();
  metrics_allocator_.reset();
  is_dead_ = true;
  // Make sure no IPCs or mojo calls from the old process get dispatched after
  // it has died.
  ResetIPC();

  // Make sure we can call update the setting for the renderer process
  // when the process is respawned after a crash.
  did_update_renderer_locked_state_ = false;

  UpdateProcessPriority();

  // RenderProcessExited relies on the exit code set during shutdown.
  ChildProcessTerminationInfo info = termination_info;
  if (shutdown_exit_code_ != -1)
    info.exit_code = shutdown_exit_code_;

  within_process_died_observer_ = true;
  for (auto& observer : observers_)
    observer.RenderProcessExited(this, info);

  within_process_died_observer_ = false;

#if BUILDFLAG(IS_ANDROID)
  if (!shutdown_requested_ && !fast_shutdown_started_ &&
      !info.was_killed_intentionally_by_browser && !info.clean_exit &&
      info.binding_state == base::android::ChildBindingState::WAIVED) {
    SpareRenderProcessHostManagerImpl::Get().OnUnexpectedWaivedRendererKill();
  }
#endif

  if (!sent_process_launched_) {
    // Observers who listen for process creation will not get the
    // RenderProcessExited event if the process fails to launch and dies
    // before creation, so we send a different event to the creation observers.
    for (auto* observer : GetAllCreationObservers()) {
      observer->OnRenderProcessHostCreationFailed(this, info);
    }
  }

  // Initialize a new ChannelProxy in case this host is reused for a new
  // process. This ensures that new messages can be sent on the host ASAP
  // (even before Init()) and they'll eventually reach the new process.
  //
  // Note that this may have already been called by one of the above observers
  EnableSendQueue();

  // It's possible that one of the calls out to the observers might have
  // caused this object to be no longer needed.
  if (delayed_cleanup_needed_)
    Cleanup();

  compositing_mode_reporter_.reset();

  metrics::HistogramController::GetInstance()->NotifyChildDied(
      GetProcessIdForHistogram());
  // This object is not deleted at this point and might be reused later.
  // TODO(darin): clean this up
}

void RenderProcessHostImpl::FastShutdown() {
  // Set this before ProcessDied() so observers can know that process died due
  // to fast shutdown.
  fast_shutdown_started_ = true;

  // Tell observers that the process exited cleanly, even though it will be
  // destroyed a little bit later. Observers shouldn't rely on this process
  // anymore.
  auto termination_info = GetChildTerminationInfo(/* already_dead=*/false);
  termination_info.status = base::TERMINATION_STATUS_NORMAL_TERMINATION;
  termination_info.exit_code = 0;

  ProcessDied(termination_info);
}

void RenderProcessHostImpl::MaybeFastShutdownForNonLiveRenderFrameHosts() {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  CHECK(pending_fast_shutdown_for_non_live_rfhs_);
  pending_fast_shutdown_for_non_live_rfhs_ = false;

  // `ProcessDied()` invalidates `instance_weak_factory_` before setting
  // `within_process_died_observer_`.
  CHECK(!within_process_died_observer_);

  // Re-check all preconditions from `Cleanup()`; keep these checks in sync
  // with the `has_only_non_live_rfhs` path in `Cleanup()`.
  if (run_renderer_in_process() || deleting_soon_ ||
      !IsInitializedAndNotDead()) {
    return;
  }

  if (!AreAllRefCountsZero()) {
    return;
  }

  if (!GetContentClient()->browser()->ShouldAllowNoLongerUsedProcessToExit() ||
      !HasOnlyNonLiveRenderFrameHosts()) {
    return;
  }

  CHECK(!listeners_.IsEmpty());

  TRACE_EVENT("shutdown",
              "RenderProcessHostImpl::"
              "MaybeFastShutdownForNonLiveRenderFrameHosts : Exit without "
              "full cleanup.",
              ChromeTrackEvent::kRenderProcessHost, *this);

  FastShutdown();
}

void RenderProcessHostImpl::ResetIPC() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  media_interface_proxy_.reset();
  renderer_host_receiver_.reset();
  io_thread_host_impl_.reset();
  associated_interfaces_.reset();
  coordinator_connector_receiver_.reset();
  tracing_registration_.reset();

#if BUILDFLAG(ENABLE_OOP_VIDEO_DECODER)
  ResetVideoDecoderFactory();
#endif  // BUILDFLAG(ENABLE_OOP_VIDEO_DECODER)

  // Destroy all embedded CompositorFrameSinks.
  embedded_frame_sink_provider_.reset();

  dom_storage_provider_receiver_.reset();
  for (auto receiver_id : dom_storage_receiver_ids_)
    storage_partition_impl_->UnbindDomStorage(receiver_id);

  instance_weak_factory_.InvalidateWeakPtrs();
  pending_fast_shutdown_for_non_live_rfhs_ = false;

  if (blocked_count_ > 0) {
    blocked_count_ = 0;
    MaybeNotifyVizOfRendererBlockStateChanged(false);
    blocked_state_changed_callback_list_.Notify(false);
  }

  // It's important not to wait for the DeleteTask to delete the channel
  // proxy. Kill it off now. That way, in case the profile is going away, the
  // rest of the objects attached to this RenderProcessHost start going
  // away first, since deleting the channel proxy will post a
  // OnChannelClosed() to IPC::ChannelProxy::Context on the IO thread.
  ResetChannelProxy();

  // The PermissionServiceContext holds PermissionSubscriptions originating
  // from service workers. These subscriptions observe the
  // PermissionControllerImpl that is owned by the Profile corresponding to
  // |this|. At this point, IPC are unbound so no new subscriptions can be
  // made. Existing subscriptions need to be released here, as the Profile,
  // and with it, the PermissionControllerImpl, can be destroyed anytime after
  // RenderProcessHostImpl::Cleanup() returns.
  permission_service_context_.reset();
}

size_t RenderProcessHost::GetActiveViewCount() {
  size_t num_active_views = 0;
  std::unique_ptr<RenderWidgetHostIterator> widgets(
      RenderWidgetHost::GetRenderWidgetHosts());
  while (RenderWidgetHost* widget = widgets->GetNextHost()) {
    // Count only RenderWidgetHosts in this process.
    if (widget->GetProcess()->GetID() == GetID()) {
      num_active_views++;
    }
  }
  return num_active_views;
}

WebExposedIsolationLevel RenderProcessHost::GetWebExposedIsolationLevel() {
  return GetProcessLock().GetWebExposedIsolationLevel();
}

void RenderProcessHost::PostTaskWhenProcessIsReady(base::OnceClosure task) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M152);
  CHECK(!task.is_null(), base::NotFatalUntil::M152);
  new RenderProcessHostIsReadyObserver(this, std::move(task));
}

void RenderProcessHostImpl::SuddenTerminationAllowedChanged(bool allowed) {
  SetSuddenTerminationAllowed(allowed);
}

void RenderProcessHostImpl::RecordUserMetricsAction(const std::string& action) {
  base::RecordComputedAction(action);
}

#if BUILDFLAG(IS_ANDROID)
void RenderProcessHostImpl::SetPrivateMemoryFootprint(
    uint64_t private_memory_footprint_bytes) {
  private_memory_footprint_bytes_ = private_memory_footprint_bytes;
}
#endif

void RenderProcessHostImpl::SetPrivateMemoryFootprintForTesting(
    uint64_t private_memory_footprint_bytes) {
  private_memory_footprint_bytes_ = private_memory_footprint_bytes;
#if !BUILDFLAG(IS_ANDROID)
  private_memory_footprint_valid_until_ =
      base::TimeTicks::Now() + base::Hours(1);
#endif
}

uint64_t RenderProcessHostImpl::GetPrivateMemoryFootprint() {
#if BUILDFLAG(IS_ANDROID)
  return private_memory_footprint_bytes_;
#else
  // If we don't have a process yet or have died, our memory footprint is 0.
  if (!GetProcess().IsValid()) {
    return 0;
  }

  base::TimeTicks now = base::TimeTicks::Now();
  if (now <= private_memory_footprint_valid_until_) {
    return private_memory_footprint_bytes_;
  }

  // Private memory footprint of a process is calculated using its private bytes
  // and swap bytes. ProcessMetrics::GetTotalsSummary() is more precise in
  // getting the private bytes but can be very slow under heavy memory pressure.
  // Instead, use anonymous RSS as a faster estimation of private bytes for the
  // process.
  auto dump = memory_instrumentation::mojom::RawOSMemDump::New();
  dump->platform_private_footprint =
      memory_instrumentation::mojom::PlatformPrivateFootprint::New();
#if BUILDFLAG(IS_APPLE) && !BUILDFLAG(IS_IOS_TVOS)
  bool success = memory_instrumentation::OSMetrics::FillOSMemoryDump(
      GetProcess().Handle(), {}, ChildProcessTaskPortProvider::GetInstance(),
      dump.get());
#else
  bool success = memory_instrumentation::OSMetrics::FillOSMemoryDump(
      GetProcess().Handle(), {}, dump.get());
#endif

  // Failed to get private memory for the process, e.g. the process has died.
  if (!success) {
    return 0;
  }

  // This code is the same as `CalculatePrivateFootprintKb` in the
  // ResourceCoordinator.
  // See design docs linked in the bugs for the rationale of the computation:
  // - Linux/Android: https://crbug.com/707019 .
  // - Mac OS: https://crbug.com/707021 .
  // - Win: https://crbug.com/707022 .
  uint64_t total_size = 0;
#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID) || \
    BUILDFLAG(IS_FUCHSIA)
  total_size = dump->platform_private_footprint->rss_anon_bytes +
               dump->platform_private_footprint->vm_swap_bytes;
#elif BUILDFLAG(IS_APPLE)
  total_size = dump->platform_private_footprint->phys_footprint_bytes;
#elif BUILDFLAG(IS_WIN)
  total_size = dump->platform_private_footprint->private_bytes;
#endif

  constexpr base::TimeDelta kPrivateMemoryFootprintCacheValidTime =
      base::Seconds(20);

  private_memory_footprint_bytes_ = total_size;
  private_memory_footprint_valid_until_ =
      now + kPrivateMemoryFootprintCacheValidTime;
  return total_size;
#endif
}

// static
void RenderProcessHostImpl::SetSubframeProcessReuseThresholdForTesting(
    uint64_t threshold) {
  g_subframe_process_reuse_memory_threshold = threshold;  // IN-TEST
}

void RenderProcessHostImpl::HasGpuProcess(HasGpuProcessCallback callback) {
  GpuProcessHost::GetHasGpuProcess(std::move(callback));
}

void RenderProcessHostImpl::UpdateProcessPriorityInputs() {
  int32_t new_visible_widgets_count = 0;
  unsigned int new_frame_depth = kMaxFrameDepthForPriority;
  bool new_intersects_viewport = false;
  bool new_is_discarding = false;
#if BUILDFLAG(IS_ANDROID)
  ChildProcessImportance new_effective_importance =
      priority_override_ ? PriorityToChildProcessImportance(*priority_override_)
                         : ChildProcessImportance::NORMAL;
#endif
  for (RenderProcessHostPriorityClient* client : priority_clients_) {
    RenderProcessHostPriorityClient::Priority priority = client->GetPriority();

    // Compute the lowest depth of widgets with highest visibility priority.
    // See comment on |frame_depth_| for more details.
    if (priority.is_hidden) {
      if (!new_visible_widgets_count) {
        new_frame_depth = std::min(new_frame_depth, priority.frame_depth);
        new_intersects_viewport =
            new_intersects_viewport || priority.intersects_viewport;
      }
    } else {
      if (new_visible_widgets_count) {
        new_frame_depth = std::min(new_frame_depth, priority.frame_depth);
        new_intersects_viewport =
            new_intersects_viewport || priority.intersects_viewport;
      } else {
        new_frame_depth = priority.frame_depth;
        new_intersects_viewport = priority.intersects_viewport;
      }
      new_visible_widgets_count++;
    }
    new_is_discarding = new_is_discarding || priority.is_discarding;

#if BUILDFLAG(IS_ANDROID)
    new_effective_importance =
        std::max(new_effective_importance, priority.importance);
#endif
  }

  bool inputs_changed = new_visible_widgets_count != visible_clients_ ||
                        frame_depth_ != new_frame_depth ||
                        intersects_viewport_ != new_intersects_viewport ||
                        new_is_discarding != is_discarding_;
  visible_clients_ = new_visible_widgets_count;
  frame_depth_ = new_frame_depth;
  intersects_viewport_ = new_intersects_viewport;
  is_discarding_ = new_is_discarding;
#if BUILDFLAG(IS_ANDROID)
  inputs_changed =
      inputs_changed || new_effective_importance != effective_importance_;
  effective_importance_ = new_effective_importance;
#endif
  if (inputs_changed)
    UpdateProcessPriority();
}

void RenderProcessHostImpl::UpdateProcessPriority() {
  if (!run_renderer_in_process() && (!child_process_launcher_.get() ||
                                     child_process_launcher_->IsStarting())) {
    // This path can be hit early (no-op) or on ProcessDied(). Reset
    // |priority_| and |applied_priority_| to defaults in case this
    // RenderProcessHostImpl is reused.
    priority_.visible = !blink::kLaunchingProcessIsBackgrounded;
    priority_.boost_for_pending_views = true;
    applied_priority_ = priority_;
    return;
  }

  const RenderProcessPriority previous_priority = priority_;
  priority_ = RenderProcessPriority(
      visible_clients_ > 0, media_stream_count_ > 0, has_immersive_xr_session_,
      foreground_service_worker_count_ > 0, frame_depth_, intersects_viewport_,
      pending_views_ > 0, /* boost_for_pending_views */
      boost_for_loading_count_ > 0, is_discarding_,
      boost_for_background_execution_count_ > 0,
#if BUILDFLAG(IS_ANDROID)
      has_spare_renderer_priority_, GetEffectiveImportance()
#else
      priority_override_
#endif
  );

  const RenderProcessPriority previous_applied_priority = applied_priority_;
  applied_priority_ = ComputeAppliedPriority(priority_);

  if (priority_ == previous_priority &&
      applied_priority_ == previous_applied_priority) {
    return;
  }
  TRACE_EVENT("renderer_host", "RenderProcessHostImpl::UpdateProcessPriority",
              ChromeTrackEvent::kRenderProcessHost, *this,
              ChromeTrackEvent::kChildProcessLauncherPriority,
              applied_priority_);

  if (applied_priority_ != previous_applied_priority) {
    // Control the background state from the browser process, otherwise the
    // task telling the renderer to "unbackground" itself may be preempted by
    // other tasks executing at lowered priority ahead of it or simply by not
    // being swiftly scheduled by the OS per the low process priority
    // (http://crbug.com/398103).
    if (!run_renderer_in_process() &&
        GetContentClient()->browser()->IsRendererProcessPriorityEnabled()) {
      CHECK(child_process_launcher_.get(), base::NotFatalUntil::M152);
      CHECK(!child_process_launcher_->IsStarting(), base::NotFatalUntil::M152);
#if BUILDFLAG(IS_ANDROID)
      // TODO(339097516): Remove the following CHECK when the issue is fixed.
      CHECK(child_process_launcher_->GetProcess().IsValid());
      child_process_launcher_->SetRenderProcessPriority(applied_priority_);
#else  // !BUILDFLAG(IS_ANDROID)
      auto process_priority = applied_priority_.GetProcessPriority();
      if (!base::FeatureList::IsEnabled(kUserVisibleProcessPriority) &&
          process_priority == base::Process::Priority::kUserVisible) {
        process_priority = base::Process::Priority::kUserBlocking;
      }
      child_process_launcher_->SetProcessPriority(process_priority);
#endif  // BUILDFLAG(IS_ANDROID)
    }

    // Notify the child process of the change in state.
    if (applied_priority_.GetProcessPriority() !=
            previous_applied_priority.GetProcessPriority() ||
        applied_priority_.visible != previous_applied_priority.visible) {
      SendProcessStateToRenderer();
    }
  }

  if (priority_ == previous_priority) {
    return;
  }
  for (auto& observer : internal_observers_)
    observer.RenderProcessPriorityChanged(this);

  // Update the priority of the process running the controller service worker
  // when client's background state changed. We can make the service worker
  // process backgrounded if all of its clients are backgrounded.
  if (priority_.GetProcessPriority() !=
      previous_priority.GetProcessPriority()) {
    UpdateControllerServiceWorkerProcessPriority();
  }
}

void RenderProcessHostImpl::UpdateControllerServiceWorkerProcessPriority() {
  ServiceWorkerContextWrapper* context =
      storage_partition_impl_->GetServiceWorkerContext();
  if (!context)
    return;

  for (const auto& kv : context->GetRunningServiceWorkerInfos()) {
    ServiceWorkerVersion* version = context->GetLiveVersion(kv.first);
    // TODO(crbug.com/40805534): It appears that some times `version` is
    // nullptr here, but we don't know why.  Once that is solved revert this
    // runtime check back to a DCHECK.
    if (version && version->IsControlleeProcessID(GetID())) {
      version->UpdateForegroundPriority();
      break;
    }
  }
}

void RenderProcessHostImpl::SendProcessStateToRenderer() {
  // The region is created in Init(), so it may not exist yet when the renderer
  // runs in-process, or at all if creating it failed.
  if (last_foreground_time_region_.has_value()) {
    // `std::memory_order_relaxed` is sufficient as the recipient only reads the
    // latest TimeTicks value it sees and doesn't depend on it reflecting
    // anything about the state of other memory.
    last_foreground_time_region_->WritableRef().store(
        applied_priority_.is_background() ? base::TimeTicks()
                                          : base::TimeTicks::Now(),
        std::memory_order_relaxed);
  }

  base::Process::Priority priority = applied_priority_.GetProcessPriority();
  mojom::RenderProcessVisibleState visible_state =
      applied_priority_.visible ? mojom::RenderProcessVisibleState::kVisible
                                : mojom::RenderProcessVisibleState::kHidden;
  GetRendererInterface()->SetProcessState(priority, visible_state);
}

void RenderProcessHostImpl::OnProcessLaunched() {
  // No point doing anything, since this object will be destructed soon.  We
  // especially don't want to send the OnRenderProcessHostCreated notification,
  // since some clients might expect a RenderProcessHostDestroyed() afterwards
  // to properly cleanup.
  if (deleting_soon_)
    return;

  process_launched_time_ = base::TimeTicks::Now();
  if (child_process_launcher_) {
    startup_timings_.launch_begin =
        child_process_launcher_->launch_begin_time();
    startup_timings_.launch_complete =
        child_process_launcher_->launch_complete_time();
  } else {
    startup_timings_.launch_begin = process_launched_time_;
    startup_timings_.launch_complete = process_launched_time_;
  }

#if BUILDFLAG(IS_ANDROID)
  next_launch_for_initial_outermost_main_frame_ = false;
#endif

  if (child_process_launcher_) {
    CHECK(child_process_launcher_->GetProcess().IsValid(),
          base::NotFatalUntil::M152);
    // TODO(crbug.com/40590142): This should be based on
    // |applied_priority_.GetProcessPriority()|, see similar check below.
    CHECK_EQ(blink::kLaunchingProcessIsBackgrounded, !applied_priority_.visible,
             base::NotFatalUntil::M152);

    // Unpause the channel now that the process is launched. We don't flush it
    // yet to ensure that any initialization messages sent here (e.g., things
    // done in response to OnRenderProcessHostCreated; see below) preempt
    // already queued messages.
    if (ShouldPauseChannelUntilProcessLaunched()) {
      base::UmaHistogramMediumTimes(
          "Mojo.Channel.ChannelInitPauseToUnpauseTime",
          base::TimeTicks::Now() - pause_channel_on_init_time_);
      base::UmaHistogramMediumTimes(
          "Mojo.Channel.ProcessLaunchPauseToUnpauseTime",
          base::TimeTicks::Now() - pause_channel_on_process_launch_time_);
      // "RenderProcessHostImpl.Channel.InitPauseToUnpauseTime"
      TRACE_EVENT_END("ipc", tracing_track_,
                      ChromeTrackEvent::kRenderProcessHost, *this);
      // "RenderProcessHostImpl.Channel.ProcessLaunchPauseToUnpauseTime"
      TRACE_EVENT_END("ipc", tracing_track_,
                      ChromeTrackEvent::kRenderProcessHost, *this);
      channel_->Unpause(false /* flush */);
    }

    gpu_client_->SetClientPid(GetProcess().Pid());

    if (coordinator_connector_receiver_.is_bound())
      coordinator_connector_receiver_.Resume();

    io_thread_host_impl_->AsyncCall(&IOThreadHostImpl::SetPid)
        .WithArgs(GetProcess().Pid());

    // Not all platforms launch processes in the same backgrounded state. Make
    // sure |applied_priority_.visible| reflects this platform's initial process
    // state.
#if BUILDFLAG(IS_APPLE) && !BUILDFLAG(IS_IOS_TVOS)
    applied_priority_.visible =
        child_process_launcher_->GetProcess().GetPriority(
            ChildProcessTaskPortProvider::GetInstance()) ==
        base::Process::Priority::kUserBlocking;
#elif BUILDFLAG(IS_ANDROID)
    // Android child process priority works differently and cannot be queried
    // directly from base::Process.
    // TODO(crbug.com/40590142): Fix initial priority on Android to
    // reflect |applied_priority_.GetProcessPriority()|.
    CHECK_EQ(blink::kLaunchingProcessIsBackgrounded, !applied_priority_.visible,
             base::NotFatalUntil::M152);
#else
    applied_priority_.visible =
        child_process_launcher_->GetProcess().GetPriority() !=
        base::Process::Priority::kBestEffort;
#endif

    // Only update the priority on startup if boosting is enabled (to avoid
    // reintroducing https://crbug.com/560446#c13 while pending views only
    // experimentally result in a boost).
    if (priority_.boost_for_pending_views)
      UpdateProcessPriority();

    // Share histograms between the renderer and this process.
    ShareMetricsMemoryRegion();
  }

  // Remember when we call the creation observers, so we know when to send
  // creation failed events to the observers.
  sent_process_launched_ = true;

  if (ShouldPauseChannelUntilProcessLaunched() && !run_renderer_in_process()) {
    // If we're pausing the mojo channel and the renderer does not run
    // in-process, OnRenderProcessHostCreated() is not triggered yet, so trigger
    // it now before we flush and unpause the channel.
    // NOTE: This needs to be before flushing queued messages, because
    // ExtensionService uses this notification to initialize the renderer
    // process with state that must be there before any JavaScript executes.
    //
    // The queued messages contain such things as "navigate". If this
    // notification was after, we can end up executing JavaScript before the
    // initialization happens.
    // TODO(crbug.com/448511116): Remove this path.
    for (auto* observer : GetAllCreationObservers()) {
      observer->OnRenderProcessHostCreated(this);
    }
  }
  for (auto* observer : GetAllCreationObservers()) {
    observer->OnRenderProcessLaunched(this);
  }

  if (child_process_launcher_ && ShouldPauseChannelUntilProcessLaunched()) {
    base::UmaHistogramMediumTimes(
        "Mojo.Channel.ChannelInitPauseToFlushTime",
        base::TimeTicks::Now() - pause_channel_on_init_time_);
    base::UmaHistogramMediumTimes(
        "Mojo.Channel.ProcessLaunchPauseToFlushTime",
        base::TimeTicks::Now() - pause_channel_on_process_launch_time_);
    // "RenderProcessHostImpl.Channel.ProcessLaunchPauseToFlush"
    TRACE_EVENT_END("ipc", tracing_track_, ChromeTrackEvent::kRenderProcessHost,
                    *this);
    channel_->Flush();
  }

  if (IsReady()) {
    CHECK(!sent_render_process_ready_, base::NotFatalUntil::M152);
    sent_render_process_ready_ = true;
    // Send RenderProcessReady only if the channel is already connected.
    for (auto& observer : observers_)
      observer.RenderProcessReady(this);

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
    // Provide /proc/{renderer pid}/status and statm files for
    // MemoryUsageMonitor in blink.
    ProvideStatusFileForRenderer();
#endif
  }

  aec_dump_manager_.set_pid(GetProcess().Pid());
  aec_dump_manager_.AutoStart();

  if (!run_renderer_in_process()) {
    tracing_registration_ = TracingServiceController::Get().RegisterClient(
        GetProcess().Pid(),
        base::BindRepeating(&RenderProcessHostImpl::BindTracedProcess,
                            instance_weak_factory_.GetWeakPtr()));
  }

#if BUILDFLAG(IS_POSIX) && !BUILDFLAG(IS_ANDROID)
  system_tracing_service_ = std::make_unique<tracing::SystemTracingService>();
  child_process_->EnableSystemTracingService(
      system_tracing_service_->BindAndPassPendingRemote());
#endif
}

void RenderProcessHostImpl::OnProcessLaunchFailed(int error_code) {
  // If this object will be destructed soon, then observers have already been
  // sent a RenderProcessHostDestroyed notification, and we must observe our
  // contract that says that will be the last call.
  if (deleting_soon_)
    return;

#if BUILDFLAG(IS_ANDROID)
  next_launch_for_initial_outermost_main_frame_ = false;
#endif

  ChildProcessTerminationInfo info;
  info.status = base::TERMINATION_STATUS_LAUNCH_FAILED;
  info.exit_code = error_code;
#if BUILDFLAG(IS_ANDROID)
  PopulateTerminationInfoRendererFields(&info);
#endif  // BUILDFLAG(IS_ANDROID)
  ProcessDied(info);
}

#if BUILDFLAG(IS_ANDROID)
bool RenderProcessHostImpl::HasSpareRendererPriority() {
  return has_spare_renderer_priority_;
}

bool RenderProcessHostImpl::IsForOutermostMainFrame() {
  return next_launch_for_initial_outermost_main_frame_;
}
#endif  // BUILDFLAG(IS_ANDROID)

void RenderProcessHostImpl::BindChildHistogramFetcherFactory(
    mojo::PendingReceiver<metrics::mojom::ChildHistogramFetcherFactory>
        factory) {
  BindReceiver(std::move(factory));
}

bool RenderProcessHostImpl::IsWebiumRenderer() const {
  return IsForTopChromeWebUI();
}

uint64_t RenderProcessHostImpl::GetProcessIdForHistogram() const {
  return GetID().value();
}

// static
RenderProcessHost*
RenderProcessHostImpl::FindReusableProcessHostForSiteInstance(
    SiteInstanceImpl* site_instance,
    ProcessReusePolicy process_reuse_policy) {
  BrowserContext* browser_context = site_instance->GetBrowserContext();
  if (!ShouldFindReusableProcessHostForSite(site_instance->GetSiteInfo()))
    return nullptr;

  std::vector<RenderProcessHost*> eligible_foreground_hosts;
  std::vector<RenderProcessHost*> eligible_background_hosts;

  // First, add the RenderProcessHosts expecting a navigation to |site_url| to
  // the list of eligible RenderProcessHosts. Skip pending (uncommitted)
  // navigations for `kReusePrerenderingProcessForMainFrame` when avoiding
  // prewarm contention, matching `HasWarmLockedProcess()`.
  if (ShouldIncludePendingProcessTracker(process_reuse_policy)) {
    SiteProcessCountTracker* pending_tracker =
        static_cast<SiteProcessCountTracker*>(
            browser_context->GetUserData(kPendingSiteProcessCountTrackerKey));
    if (pending_tracker) {
      pending_tracker->FindRenderProcessesForSiteInstance(
          site_instance, process_reuse_policy, &eligible_foreground_hosts,
          &eligible_background_hosts);
    }
  }

  if (eligible_foreground_hosts.empty()) {
    // If needed, add the RenderProcessHosts hosting a frame for |site_url| to
    // the list of eligible RenderProcessHosts.
    SiteProcessCountTracker* committed_tracker =
        static_cast<SiteProcessCountTracker*>(
            browser_context->GetUserData(kCommittedSiteProcessCountTrackerKey));
    if (committed_tracker) {
      committed_tracker->FindRenderProcessesForSiteInstance(
          site_instance, process_reuse_policy, &eligible_foreground_hosts,
          &eligible_background_hosts);
    }
  }

  // If there are no eligible existing RenderProcessHosts, add
  // RenderProcessHosts whose shutdown is pending that previously hosted a frame
  // for `site_url`.
  if (eligible_foreground_hosts.empty() && eligible_background_hosts.empty() &&
      RenderProcessHostImpl::ShouldDelayProcessShutdown()) {
    SiteProcessCountTracker* delayed_shutdown_tracker =
        static_cast<SiteProcessCountTracker*>(browser_context->GetUserData(
            kDelayedShutdownSiteProcessCountTrackerKey));
    if (delayed_shutdown_tracker) {
      delayed_shutdown_tracker->FindRenderProcessesForSiteInstance(
          site_instance, process_reuse_policy, &eligible_foreground_hosts,
          &eligible_background_hosts);
    }
  }

  if (!eligible_foreground_hosts.empty()) {
    return base::RandomChoice(eligible_foreground_hosts);
  }

  if (!eligible_background_hosts.empty()) {
    return base::RandomChoice(eligible_background_hosts);
  }

  return nullptr;
}

// static
void RenderProcessHostImpl::OnMojoError(ChildProcessId render_process_id,
                                        const std::string& error) {
  LOG(ERROR) << "Terminating render process for bad Mojo message: " << error;

  InvokeBadMojoMessageCallbackForTesting(render_process_id, error);

  // The ReceivedBadMessage call below will trigger a DumpWithoutCrashing.
  // Capture the error message in a crash key value.
  mojo::debug::ScopedMessageErrorCrashKey error_key_value(error);
  bad_message::ReceivedBadMessage(render_process_id,
                                  bad_message::RPH_MOJO_PROCESS_ERROR);
}

void RenderProcessHostImpl::GetBrowserHistogram(
    const std::string& name,
    BrowserHistogramCallback callback) {
  // Security: Only allow access to browser histograms when running in the
  // context of a test.
  bool using_stats_collection_controller =
      base::CommandLine::ForCurrentProcess()->HasSwitch(
          switches::kStatsCollectionController);
  if (!using_stats_collection_controller) {
    std::move(callback).Run(std::string());
    return;
  }
  base::HistogramBase* histogram =
      base::StatisticsRecorder::FindHistogram(name);
  std::string histogram_json;
  if (!histogram) {
    histogram_json = "{}";
  } else {
    histogram->WriteJSON(&histogram_json, base::JSON_VERBOSITY_LEVEL_FULL);
  }
  std::move(callback).Run(histogram_json);
}

void RenderProcessHostImpl::CancelProcessShutdownDelay(
    const SiteInfo& site_info,
    bool& did_run_cancel_process_shutdown_delay) {
  if (AreRefCountsDisabled()) {
    return;
  }

  // Early return if the shutdown delay has already been cancelled.
  if (did_run_cancel_process_shutdown_delay) {
    return;
  }
  did_run_cancel_process_shutdown_delay = true;

  // Remove from the delayed-shutdown tracker. This may have already been done
  // in StopTrackingProcessForShutdownDelay() if the process was reused before
  // this task executed.
  if (ShouldDelayProcessShutdown() && ShouldTrackProcessForSite(site_info)) {
    SiteProcessCountTracker* delayed_shutdown_tracker =
        SiteProcessCountTracker::GetInstance(
            GetBrowserContext(),
            content::kDelayedShutdownSiteProcessCountTrackerKey);
    if (delayed_shutdown_tracker->Contains(site_info, GetID())) {
      delayed_shutdown_tracker->DecrementSiteProcessCount(site_info, GetID());
    }
  }

  // Decrement shutdown delay ref count.
  CHECK(!are_ref_counts_disabled_);
  CHECK_GT(shutdown_delay_ref_count_, 0);
  shutdown_delay_ref_count_--;
  if (AreAllRefCountsZero())
    Cleanup();
}

void RenderProcessHostImpl::StopTrackingProcessForShutdownDelay() {
  if (!ShouldDelayProcessShutdown()) {
    return;
  }
  SiteProcessCountTracker* delayed_shutdown_tracker =
      SiteProcessCountTracker::GetInstance(
          GetBrowserContext(),
          content::kDelayedShutdownSiteProcessCountTrackerKey);

  delayed_shutdown_tracker->ClearProcessForAllSites(GetID());
}

void RenderProcessHostImpl::BindTracedProcess(
    mojo::PendingReceiver<tracing::mojom::TracedProcess> receiver) {
  BindReceiver(std::move(receiver));
}

#if BUILDFLAG(IS_LINUX) || BUILDFLAG(IS_CHROMEOS)
void RenderProcessHostImpl::ProvideStatusFileForRenderer() {
  // We use ScopedAllowBlocking, because opening /proc/{pid}/status and
  // /proc/{pid}/statm is not blocking call.
  base::ScopedAllowBlocking allow_blocking;
  base::FilePath proc_pid_dir =
      base::FilePath("/proc").Append(base::NumberToString(GetProcess().Pid()));

  base::File status_file(
      proc_pid_dir.Append("status"),
      base::File::Flags::FLAG_OPEN | base::File::Flags::FLAG_READ);
  base::File statm_file(
      proc_pid_dir.Append("statm"),
      base::File::Flags::FLAG_OPEN | base::File::Flags::FLAG_READ);
  if (!status_file.IsValid() || !statm_file.IsValid())
    return;

  mojo::Remote<blink::mojom::MemoryUsageMonitorLinux> monitor;
  BindReceiver(monitor.BindNewPipeAndPassReceiver());
  monitor->SetProcFiles(statm_file.Duplicate(), status_file.Duplicate());
}
#endif

void RenderProcessHostImpl::ProvideSwapFileForRenderer() {
  // In Incognito, nothing should be written to disk. Don't provide a file..
  if (GetBrowserContext()->IsOffTheRecord())
    return;

  mojo::Remote<blink::mojom::DiskAllocator> allocator;
  BindReceiver(allocator.BindNewPipeAndPassReceiver());

  // File creation done on a background thread. The renderer side will behave
  // correctly even if the file is provided later or never.
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock()}, base::BindOnce([]() {
        base::FilePath path;
        if (!base::CreateTemporaryFile(&path))
          return base::File();

        int flags = base::File::FLAG_CREATE_ALWAYS | base::File::FLAG_READ |
                    base::File::FLAG_WRITE | base::File::FLAG_DELETE_ON_CLOSE;
        // This File is being passed to an untrusted renderer process.
        flags = base::File::AddFlagsForPassingToUntrustedProcess(flags);
        return base::File(base::FilePath(path), flags);
      }),
      base::BindOnce(
          [](mojo::Remote<blink::mojom::DiskAllocator> allocator,
             base::File file) {
            // File creation failed in the background. In this case, don't
            // provide a file, the renderer will not wait for one (see the
            // incognito case above, the renderer deals with no file being
            // provided).
            if (file.IsValid())
              allocator->ProvideTemporaryFile(std::move(file));
          },
          std::move(allocator)));
}

void RenderProcessHostImpl::GetBoundInterfacesForTesting(
    std::vector<std::string>& out) {
  io_thread_host_impl_->AsyncCall(&IOThreadHostImpl::GetInterfacesForTesting)
      .WithArgs(std::ref(out));
  io_thread_host_impl_->FlushPostedTasksForTesting();  // IN-TEST
}

bool RenderProcessHostImpl::IsOnlyHostingPrerenderedFramesOrEmpty() {
  return prerendering_frame_host_id_set_.size() +
             prewarmed_speculative_frame_host_id_set_.size() ==
         render_frame_host_id_set_.size();
}

bool RenderProcessHostImpl::HasLoadingFrames() const {
  for (const auto& rfh_id : render_frame_host_id_set_) {
    if (prewarmed_speculative_frame_host_id_set_.contains(rfh_id)) {
      continue;
    }
    RenderFrameHostImpl* rfh = RenderFrameHostImpl::FromID(rfh_id);
    if (rfh && ((rfh->IsOutermostMainFrame() &&
                 !rfh->has_committed_any_navigation()) ||
                rfh->is_loading())) {
      return true;
    }
  }
  return false;
}

}  // namespace content
