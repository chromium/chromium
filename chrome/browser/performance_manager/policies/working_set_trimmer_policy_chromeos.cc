// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/performance_manager/policies/working_set_trimmer_policy_chromeos.h"

#include "base/functional/bind.h"
#include "base/location.h"
#include "base/memory_coordinator/utils.h"
#include "base/metrics/histogram_functions.h"
#include "base/rand_util.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/synchronization/lock.h"
#include "chrome/browser/ash/arc/arc_util.h"
#include "chrome/browser/ash/arc/session/arc_session_manager.h"
#include "chrome/browser/performance_manager/policies/policy_features.h"
#include "chrome/browser/performance_manager/policies/working_set_trimmer_policy_arcvm.h"
#include "chromeos/ash/experiences/arc/arc_util.h"
#include "chromeos/ash/experiences/arc/process/arc_process.h"
#include "chromeos/dbus/power/power_manager_client.h"
#include "components/performance_manager/performance_manager_impl.h"
#include "components/performance_manager/public/decorators/page_live_state_decorator.h"
#include "components/performance_manager/public/graph/frame_node.h"
#include "components/performance_manager/public/graph/graph.h"
#include "components/performance_manager/public/graph/node_attached_data.h"
#include "components/performance_manager/public/graph/node_data_describer_registry.h"
#include "components/performance_manager/public/graph/page_node.h"
#include "components/performance_manager/public/graph/process_node.h"
#include "components/performance_manager/public/performance_manager.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "third_party/blink/public/mojom/permissions/permission_status.mojom.h"
#include "url/gurl.h"

namespace performance_manager {
namespace policies {

namespace {

class WorkingSetTrimData : public NodeAttachedDataImpl<WorkingSetTrimData> {
 public:
  explicit WorkingSetTrimData(const ProcessNode* node) {}
  ~WorkingSetTrimData() override = default;

  base::TimeTicks last_trim_;
};

const char kDescriberName[] = "WorkingSetTrimmerPolicyChromeOS";

// TODO(crbug.com/40755583): Remove the global static variable and make it
// GraphOwned once performance_manager code is migrated to UI thread.
WorkingSetTrimmerPolicyChromeOS::ArcVmDelegate* g_arcvm_delegate_for_testing =
    nullptr;

enum ArcProcessType { kApp, kSystem };
void GetArcProcessList(
    ArcProcessType type,
    base::WeakPtr<
        performance_manager::policies::WorkingSetTrimmerPolicyChromeOS> ptr,
    int processes_per_trim) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  arc::ArcProcessService* arc_process_service = arc::ArcProcessService::Get();
  if (!arc_process_service) {
    return;
  }

  auto callback =
      base::BindOnce(&WorkingSetTrimmerPolicyChromeOS::TrimReceivedArcProcesses,
                     ptr, processes_per_trim);
  if (type == kApp) {
    arc_process_service->RequestAppProcessList(std::move(callback));
  } else if (type == kSystem) {
    arc_process_service->RequestSystemProcessList(std::move(callback));
  }
}

// This is similar to DiscardEligibilityPolicy::CanDiscard(), but more focusing
// on user perception.
bool IsPagePerceptible(const PageNode* page_node) {
  if (page_node->IsVisible() || page_node->IsAudible() ||
      page_node->HasPictureInPicture()) {
    return true;
  }

  const auto* live_state_data =
      PageLiveStateDecorator::Data::FromPageNode(page_node);
  if (live_state_data) {
    if (live_state_data->IsCapturingVideo() ||
        live_state_data->IsCapturingAudio() ||
        live_state_data->IsBeingMirrored() ||
        live_state_data->IsCapturingWindow() ||
        live_state_data->IsCapturingDisplay() ||
        live_state_data->IsConnectedToBluetoothDevice() ||
        live_state_data->IsConnectedToUSBDevice()) {
      return true;
    }
  }

  return false;
}

}  // namespace

WorkingSetTrimmerPolicyChromeOS::WorkingSetTrimmerPolicyChromeOS() {
  trim_arc_on_memory_pressure_ =
      base::FeatureList::IsEnabled(features::kTrimArcOnMemoryPressure);
  trim_imperceptible_process_ =
      base::FeatureList::IsEnabled(features::kTrimImperceptibleProcess);
  disable_trim_while_suspended_ =
      base::FeatureList::IsEnabled(features::kDisableTrimmingWhileSuspended);

  params_ = features::TrimOnMemoryPressureParams::GetParams();

  if (trim_arc_on_memory_pressure_) {
    // Validate ARC parameters.
    if (!params_.trim_arc_app_processes && !params_.trim_arc_system_processes) {
      LOG(ERROR)
          << "Misconfiguration ARC trimming on memory pressure is enabled "
             "but both app and system process trimming are disabled.";
      trim_arc_on_memory_pressure_ = false;
    } else if (!arc::IsArcAvailable()) {
      DLOG(ERROR) << "ARC is not available";
      trim_arc_on_memory_pressure_ = false;
    } else if (arc::IsArcVmEnabled()) {
      // ARCVM is handled separately.
      trim_arc_on_memory_pressure_ = false;
    }
  }

  trim_arcvm_on_memory_pressure_ =
      arc::IsArcAvailable() && arc::IsArcVmEnabled();
  if (!trim_arcvm_on_memory_pressure_) {
    DLOG(ERROR) << "ARCVM is not available";
  }

  if (disable_trim_while_suspended_) {
    power_manager_observation_.Observe(chromeos::PowerManagerClient::Get());
  }
}

WorkingSetTrimmerPolicyChromeOS::~WorkingSetTrimmerPolicyChromeOS() = default;

// On MemoryPressure we will try to trim the working set of some renders if they
// have been backgrounded for some period of time and have not been trimmed for
// at least the backoff period.
void WorkingSetTrimmerPolicyChromeOS::OnReleaseMemory() {
  if (memory_limit() >= base::MemoryLimit::NoPressureThreshold()) {
    return;
  }

  bool skip_trimming_due_to_suspend = false;
  if (disable_trim_while_suspended_) {
    base::TimeTicks now = base::TimeTicks::Now();
    base::AutoLock lock(mutex_);
    skip_trimming_due_to_suspend =
        is_system_suspended_ ||
        (last_suspend_done_time_ &&
         now - *last_suspend_done_time_ < params_.suspend_backoff_time);
  }
  // We define idle as the last visible time be greater than some threshold.
  // Since the monotonic clock can keep on ticking during suspend (by dark
  // resume) when we resume it can look like the tab has not been used in some
  // huge amount of time. In reality, the user hasn't been doing anything.
  // Waiting for kSuspendBackoffTimeSec after resuming ensures that enough time
  // has elapsed so that inappropriately added time from dark resume can no
  // longer affect whether or not a tab has been invisible for long enough to be
  // eligible for trimming.
  if (skip_trimming_due_to_suspend) {
    return;
  }

  // Try not to walk the graph too frequently because we can receive moderate
  // memory pressure notifications every 10s.

  if (!last_graph_walk_ || (base::TimeTicks::Now() - *last_graph_walk_ >
                            params_.graph_walk_backoff_time)) {
    TrimNodesOnGraph();
  }

  if (trim_arc_on_memory_pressure_) {
    if (!last_arc_process_fetch_ ||
        (base::TimeTicks::Now() - *last_arc_process_fetch_ >
         params_.arc_process_list_fetch_backoff_time)) {
      TrimArcProcesses();
    }
  }

  if (trim_arcvm_on_memory_pressure_) {
    if (!last_arcvm_trim_ || (base::TimeTicks::Now() - *last_arcvm_trim_ >
                              params_.arcvm_trim_backoff_time)) {
      TrimArcVmProcesses();
    }
  }
}

void WorkingSetTrimmerPolicyChromeOS::OnUpdateMemoryLimit() {}

void WorkingSetTrimmerPolicyChromeOS::set_arcvm_delegate_for_testing(
    ArcVmDelegate* delegate) {
  CHECK(!g_arcvm_delegate_for_testing || !delegate, base::NotFatalUntil::M163);
  g_arcvm_delegate_for_testing = delegate;
}

void WorkingSetTrimmerPolicyChromeOS::TrimNodesOnGraph() {
  const base::TimeTicks now_ticks = base::TimeTicks::Now();
  if (!trim_imperceptible_process_) {
    for (const PageNode* page_node : GetOwningGraph()->GetAllPageNodes()) {
      auto [is_visible, last_visibility_change_time] =
          page_node->GetVisibilityState();
      if (!is_visible &&
          (now_ticks - last_visibility_change_time) >
              params_.node_invisible_time) {
        // Get the process node and if it has not been
        // trimmed within the backoff period, we will do that
        // now.

        // Check that we have a main frame.
        const FrameNode* frame_node = page_node->GetPrimaryMainFrameNode();
        if (!frame_node) {
          continue;
        }

        const ProcessNode* process_node = frame_node->GetProcessNode();
        if (process_node && process_node->GetProcess().IsValid()) {
          base::TimeTicks last_trim = GetLastTrimTime(process_node);
          if (now_ticks - last_trim > params_.node_trim_backoff_time) {
            TrimWorkingSet(process_node);
          }
        }
      }
    }
  } else {
    for (const ProcessNode* process_node :
         GetOwningGraph()->GetAllProcessNodes()) {
      if (process_node->GetProcessType() != content::PROCESS_TYPE_RENDERER ||
          !process_node->GetProcess().IsValid()) {
        continue;
      }

      auto frames = process_node->GetFrameNodes();
      if (frames.empty()) {
        continue;
      }

      base::TimeTicks last_trim = GetLastTrimTime(process_node);
      if ((now_ticks - last_trim) <= params_.node_trim_backoff_time) {
        continue;
      }

      bool all_frames_imperceptible = true;
      for (const FrameNode* frame_node : frames) {
        const PageNode* page_node = frame_node->GetPageNode();
        if (page_node &&
            (IsPagePerceptible(page_node) ||
             (now_ticks - page_node->GetVisibilityState().last_change_time) <=
                 params_.node_invisible_time)) {
          all_frames_imperceptible = false;
          break;
        }
      }

      if (all_frames_imperceptible) {
        TrimWorkingSet(process_node);
      }
    }
  }
  last_graph_walk_ = now_ticks;
}

base::TimeDelta WorkingSetTrimmerPolicyChromeOS::GetTimeSinceLastArcProcessTrim(
    base::ProcessId pid) const {
  base::TimeDelta delta(base::TimeDelta::Max());
  const auto it = arc_processes_last_trim_.find(pid);
  if (it != arc_processes_last_trim_.end()) {
    delta = base::TimeTicks::Now() - it->second;
  }
  return delta;
}

void WorkingSetTrimmerPolicyChromeOS::SetArcProcessLastTrimTime(
    base::ProcessId pid,
    base::TimeTicks time) {
  arc_processes_last_trim_[pid] = time;
}

bool WorkingSetTrimmerPolicyChromeOS::IsArcProcessEligibleForReclaim(
    const arc::ArcProcess& arc_process) {
  // Focused apps will never be reclaimed.
  if (arc_process.is_focused()) {
    return false;
  }

  if (!params_.trim_arc_aggressive) {
    // By default (non-aggressive) we will only trim unimportant apps
    // non-background protected apps.
    if (arc_process.IsImportant() || arc_process.IsBackgroundProtected()) {
      return false;
    }
  }

  // Next we need to check if it's been reclaimed too recently, if configured.
  if (params_.arc_process_trim_backoff_time != base::TimeDelta::Min()) {
    if (GetTimeSinceLastArcProcessTrim(arc_process.pid()) <
        params_.arc_process_trim_backoff_time) {
      return false;
    }
  }

  // Finally we check if the last activity time was longer than the configured
  // threshold, if configured.
  if (params_.arc_process_inactivity_time != base::TimeDelta::Min()) {
    // Are we within the threshold?
    if ((base::TimeTicks::Now() -
         base::TimeTicks::FromUptimeMillis(arc_process.last_activity_time())) <
        params_.arc_process_inactivity_time) {
      return false;
    }
  }

  return true;
}

mechanism::WorkingSetTrimmerChromeOS*
WorkingSetTrimmerPolicyChromeOS::GetTrimmer() {
  return mechanism::WorkingSetTrimmerChromeOS::GetInstance();
}

base::TimeTicks WorkingSetTrimmerPolicyChromeOS::GetLastTrimTime(
    const ProcessNode* process_node) {
  auto* data = WorkingSetTrimData::GetOrCreate(process_node);
  return data->last_trim_;
}

void WorkingSetTrimmerPolicyChromeOS::SetLastTrimTimeNow(
    const ProcessNode* process_node) {
  SetLastTrimTime(process_node, base::TimeTicks::Now());
}

void WorkingSetTrimmerPolicyChromeOS::SetLastTrimTime(
    const ProcessNode* process_node,
    base::TimeTicks time) {
  auto* data = WorkingSetTrimData::GetOrCreate(process_node);
  data->last_trim_ = time;
}

void WorkingSetTrimmerPolicyChromeOS::TrimWorkingSet(
    const ProcessNode* process_node) {
  auto* trimmer = GetTrimmer();
  CHECK(trimmer, base::NotFatalUntil::M163);

  if (process_node->GetProcess().IsValid()) {
    SetLastTrimTimeNow(process_node);
    trimmer->TrimWorkingSet(process_node);
  }
}

base::DictValue WorkingSetTrimmerPolicyChromeOS::DescribeProcessNodeData(
    const ProcessNode* node) const {
  auto* data = WorkingSetTrimData::Get(node);
  if (data == nullptr) {
    return base::DictValue();
  }

  base::DictValue ret;
  auto last_trim_age = base::TimeTicks::Now() - data->last_trim_;

  ret.Set(
      "last_trim",
      base::Value(base::StrCat(
          {base::NumberToString(last_trim_age.InSeconds()), " seconds ago"})));

  return ret;
}

void WorkingSetTrimmerPolicyChromeOS::TrimArcProcess(base::ProcessId pid) {
  SetArcProcessLastTrimTime(pid, base::TimeTicks::Now());

  GetTrimmer()->TrimWorkingSet(pid);
}

void WorkingSetTrimmerPolicyChromeOS::TrimReceivedArcProcesses(
    int allowed_to_trim,
    arc::ArcProcessService::OptionalArcProcessList arc_processes) {
  if (!arc_processes.has_value()) {
    return;
  }

  // Because ARC may return the same list in order, we shuffle them each time in
  // case we have a small number of arc_available_processes_to_trim_ we don't
  // want to retrim the same ones every time.
  auto& procs = arc_processes.value();
  base::RandomShuffle(procs.begin(), procs.end());

  for (const auto& proc : procs) {
    // If we've already reclaimed too much, we bail.
    if (!allowed_to_trim) {
      break;
    }

    if (IsArcProcessEligibleForReclaim(proc)) {
      TrimArcProcess(proc.pid());

      if (allowed_to_trim > 0) {
        allowed_to_trim--;
      }
    }
  }
}

// TrimArcProcesses will be called on the PM Sequence, we'll need to bounce to
// the UI thread to get the Arc process list and we'll bounce back to the PM
// sequence to do the actual trimming and book keeping.
void WorkingSetTrimmerPolicyChromeOS::TrimArcProcesses() {
  last_arc_process_fetch_ = base::TimeTicks::Now();

  // The fetching of the ARC process list must happen on the UI thread.
  if (params_.trim_arc_system_processes) {
    GetArcProcessList(ArcProcessType::kSystem, weak_ptr_factory_.GetWeakPtr(),
                      params_.arc_max_number_processes_per_trim);
  }

  if (params_.trim_arc_app_processes) {
    GetArcProcessList(ArcProcessType::kApp, weak_ptr_factory_.GetWeakPtr(),
                      params_.arc_max_number_processes_per_trim);
  }
}

void WorkingSetTrimmerPolicyChromeOS::TrimArcVmProcesses() {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);
  // TODO(crbug.com/40755583): Let the policy own WorkingSetTrimmerPolicyArcVm
  // instance once performance_manager code is migrated to UI thread.
  auto* arcvm_delegate = g_arcvm_delegate_for_testing
                             ? g_arcvm_delegate_for_testing
                             : WorkingSetTrimmerPolicyArcVm::Get();

  bool is_first_trim_post_boot =
      WorkingSetTrimmerPolicyArcVm::kNotFirstReclaimPostBoot;
  const mechanism::ArcVmReclaimType reclaim_type =
      arcvm_delegate->IsEligibleForReclaim(params_.arcvm_inactivity_time,
                                           &is_first_trim_post_boot);

  // NOTE: To ease unit test, we invoke OnTrimArcVmProcesses even
  // reclaim_type is kReclaimNone.
  OnTrimArcVmProcesses(reclaim_type, is_first_trim_post_boot);
}

void WorkingSetTrimmerPolicyChromeOS::OnTrimArcVmProcesses(
    mechanism::ArcVmReclaimType reclaim_type,
    bool is_first_trim_post_boot) {
  // If there's nothing to do, cut it short.
  if (reclaim_type == mechanism::ArcVmReclaimType::kReclaimNone)
    return;

  // Computing the page limit requires touching the "this" pointer,
  // so it must be done in the PM thread.
  // Checking that "this" has not yet been deleted is done by BindOnce()
  // at invocation time.
  int page_limit = arc::ArcSession::kNoPageLimit;
  if (!is_first_trim_post_boot) {
    bool per_minute_limit_applied = false;
    if (params_.trim_arcvm_pages_per_minute != arc::ArcSession::kNoPageLimit &&
        last_arcvm_trim_success_) {
      auto elapsed_mins =
          (base::TimeTicks::Now() - *last_arcvm_trim_success_).InMinutes();
      if (elapsed_mins > 0) {
        page_limit = elapsed_mins * params_.trim_arcvm_pages_per_minute;
        per_minute_limit_applied = true;
      }  // else, let the per-iteration limit prevail.
    }

    if (params_.trim_arcvm_max_pages_per_iteration !=
        arc::ArcSession::kNoPageLimit) {
      // If set, the per-iteration max overrides the per-minute value.
      if (!per_minute_limit_applied ||
          params_.trim_arcvm_max_pages_per_iteration < page_limit) {
        page_limit = params_.trim_arcvm_max_pages_per_iteration;
      }
    }
  }

  DoTrimArcVm(GetTrimmer(), reclaim_type, page_limit);
  if (reclaim_type == mechanism::ArcVmReclaimType::kReclaimAll)
    OnArcVmTrimStarting();
}

void WorkingSetTrimmerPolicyChromeOS::DoTrimArcVm(
    mechanism::WorkingSetTrimmerChromeOS* trimmer,
    mechanism::ArcVmReclaimType reclaim_type,
    int page_limit) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);

  trimmer->TrimArcVmWorkingSet(
      base::BindOnce(&WorkingSetTrimmerPolicyChromeOS::OnTrimArcVmWorkingSet,
                     weak_ptr_factory_.GetWeakPtr(), reclaim_type),
      reclaim_type, page_limit);
}

void WorkingSetTrimmerPolicyChromeOS::OnTrimArcVmWorkingSet(
    mechanism::ArcVmReclaimType reclaim_type,
    bool success,
    const std::string& failure_reason) {
  CHECK_CURRENTLY_ON(content::BrowserThread::UI, base::NotFatalUntil::M163);

  // NOTE: To ease unit test, we invoke OnArcVmTrimEnded even when
  // |reclaim_type| is not kReclaimAll.
  OnArcVmTrimEnded(reclaim_type, success);

  if (success) {
    VLOG(2) << "Reclaimed ARCVM memory";
    return;
  }
  LOG(WARNING) << "Failed to reclaim ARCVM memory: " << failure_reason;
}

void WorkingSetTrimmerPolicyChromeOS::OnArcVmTrimStarting() {
  last_arcvm_trim_ = base::TimeTicks::Now();
}

void WorkingSetTrimmerPolicyChromeOS::OnArcVmTrimEnded(
    mechanism::ArcVmReclaimType reclaim_type,
    bool success) {
  if (reclaim_type != mechanism::ArcVmReclaimType::kReclaimAll)
    return;
  if (success)
    last_arcvm_trim_success_ = base::TimeTicks::Now();
}

void WorkingSetTrimmerPolicyChromeOS::OnTakenFromGraph(Graph* graph) {
  memory_consumer_registration_.reset();
  graph->GetNodeDataDescriberRegistry()->UnregisterDescriber(this);
}

void WorkingSetTrimmerPolicyChromeOS::SuspendImminent(
    power_manager::SuspendImminent::Reason reason) {
  base::AutoLock lock(mutex_);
  is_system_suspended_ = true;
}

void WorkingSetTrimmerPolicyChromeOS::SuspendDone(base::TimeDelta duration) {
  base::TimeTicks now = base::TimeTicks::Now();
  base::AutoLock lock(mutex_);
  is_system_suspended_ = false;
  last_suspend_done_time_ = now;
}

void WorkingSetTrimmerPolicyChromeOS::OnPassedToGraph(Graph* graph) {
  // We wait to register the memory pressure listener so we're on the
  // right sequence.
  params_ = features::TrimOnMemoryPressureParams::GetParams();

  constexpr base::MemoryConsumerTraits traits(
      // Trimming renderers and ARCVM can save hundreds of MBs.
      base::MemoryConsumerTraits::EstimatedMemoryUsage::kLarge,
      // The trimmed memory isn't read. Only the performance manager graph is
      // walked to pick which processes to trim, and many components access it
      // frequently, so it's unlikely to be swapped out.
      base::MemoryConsumerTraits::ReleaseMemoryDataAccess::kNone,
      // Trimming working sets does not lose user state.
      base::MemoryConsumerTraits::InformationRetention::kLossless,
      // Trimming processes is an asynchronous OS/VM operation.
      base::MemoryConsumerTraits::ExecutionType::kAsynchronous,
      // Does not maintain a lasting limit; requires repeated calls if pressure
      // persists.
      base::MemoryConsumerTraits::IsStateful::kNo,
      // Frees memory in external processes, not in the Browser process.
      base::MemoryConsumerTraits::InProcess::kNo,
      // The OS compresses the trimmed pages into zram.
      base::MemoryConsumerTraits::ReleaseMemoryCpuCost::kExpensive);

  memory_consumer_registration_.emplace("WorkingSetTrimmerPolicyChromeOS",
                                        traits, this);

  graph->GetNodeDataDescriberRegistry()->RegisterDescriber(this,
                                                           kDescriberName);
}

// static
bool WorkingSetTrimmerPolicyChromeOS::PlatformSupportsWorkingSetTrim() {
  return mechanism::WorkingSetTrimmerChromeOS::PlatformSupportsWorkingSetTrim();
}

}  // namespace policies
}  // namespace performance_manager
