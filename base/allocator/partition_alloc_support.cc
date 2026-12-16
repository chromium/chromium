// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/allocator/partition_alloc_support.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cinttypes>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "base/allocator/partition_alloc_features.h"
#include "base/allocator/scheduler_loop_quarantine_config.h"
#include "base/at_exit.h"
#include "base/base_switches.h"
#include "base/check.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/cpu.h"
#include "base/debug/crash_logging.h"
#include "base/debug/dump_without_crashing.h"
#include "base/debug/stack_trace.h"
#include "base/debug/task_trace.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "base/immediate_crash.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/post_delayed_memory_reduction_task.h"
#include "base/memory/raw_ptr_asan_service.h"
#include "base/memory_coordinator/memory_pressure_source.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/histogram_macros.h"
#include "base/no_destructor.h"
#include "base/pending_task.h"
#include "base/rand_util.h"
#include "base/strings/string_split.h"
#include "base/strings/stringprintf.h"
#include "base/synchronization/lock_impl.h"
#include "base/synchronization/lock_metrics_recorder.h"
#include "base/synchronization/lock_metrics_recorder_tags.h"
#include "base/system/sys_info.h"
#include "base/task/common/task_annotator.h"
#include "base/task/single_thread_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/thread_annotations.h"
#include "base/threading/platform_thread.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/trace_event/trace_event.h"
#include "build/build_config.h"
#include "partition_alloc/address_pool_manager.h"

#if PA_BUILDFLAG(HAS_64_BIT_POINTERS) && BUILDFLAG(IS_POSIX)
#include <unistd.h>

#include <cerrno>

#include "base/files/file_descriptor_watcher_posix.h"
#include "base/files/file_util.h"
#include "base/files/scoped_file.h"
#include "base/posix/eintr_wrapper.h"
#endif
#include "partition_alloc/allocation_guard.h"
#include "partition_alloc/allocator_config.h"
#include "partition_alloc/buildflags.h"
#include "partition_alloc/dangling_raw_ptr_checks.h"
#include "partition_alloc/in_slot_metadata.h"
#include "partition_alloc/memory_reclaimer.h"
#include "partition_alloc/page_allocator.h"
#include "partition_alloc/partition_alloc_base/debug/alias.h"
#include "partition_alloc/partition_alloc_base/immediate_crash.h"
#include "partition_alloc/partition_alloc_base/threading/platform_thread.h"
#include "partition_alloc/partition_alloc_check.h"
#include "partition_alloc/partition_alloc_config.h"
#include "partition_alloc/partition_alloc_constants.h"
#include "partition_alloc/partition_lock.h"
#include "partition_alloc/partition_root.h"
#include "partition_alloc/pointers/instance_tracer.h"
#include "partition_alloc/pointers/raw_ptr.h"
#include "partition_alloc/random.h"
#include "partition_alloc/scheduler_loop_quarantine.h"
#include "partition_alloc/shim/allocator_shim.h"
#include "partition_alloc/shim/allocator_shim_default_dispatch_to_partition_alloc.h"
#include "partition_alloc/shim/allocator_shim_dispatch_to_noop_on_free.h"
#include "partition_alloc/spinning_mutex.h"
#include "partition_alloc/stack/stack.h"
#include "partition_alloc/thread_cache.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/background_thread_pool_field_trial.h"
#include "base/android/library_loader/library_loader_hooks.h"
#include "base/system/sys_info.h"
#include "partition_alloc/partition_alloc.h"
#endif

#if BUILDFLAG(IS_IOS)
#include "base/ios/ios_util.h"
#endif

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
#include "partition_alloc/memory_reclaimer.h"
#include "partition_alloc/shim/allocator_shim_default_dispatch_to_partition_alloc.h"
#endif

#if BUILDFLAG(IS_ANDROID) && PA_BUILDFLAG(HAS_MEMORY_TAGGING)
#include <sys/system_properties.h>
#endif

namespace base::allocator {

namespace {

#if BUILDFLAG(IS_ANDROID) && PA_BUILDFLAG(HAS_MEMORY_TAGGING)
enum class BootloaderOverride {
  kDefault,
  kForceOn,
  kForceOff,
};

BootloaderOverride GetBootloaderOverride() {
  char bootloader_override_str[PROP_VALUE_MAX];
  __system_property_get(
      "persist.device_config.runtime_native_boot.bootloader_override",
      bootloader_override_str);

  if (UNSAFE_TODO(strcmp(bootloader_override_str, "force_on")) == 0) {
    return BootloaderOverride::kForceOn;
  }
  if (UNSAFE_TODO(strcmp(bootloader_override_str, "force_off")) == 0) {
    return BootloaderOverride::kForceOff;
  }
  return BootloaderOverride::kDefault;
}
#endif

// Avoid running periodic purging or reclaim for the first minute after the
// first attempt. This is based on the insight that processes often don't live
// paste this minute.
constexpr base::TimeDelta kFirstPAPurgeOrReclaimDelay = base::Minutes(1);

DEFINE_LOCK_METRIC_TAG(kPartitionAllocLockMetricTag, "PartitionAllocLock");

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
// Only tolerate up to |total_size_of_committed_pages >>
// k***MaxEmptySlotSpansDirtyBytesShift| dirty bytes in empty slot
// spans.
constexpr int kForegroundMaxEmptySlotSpansDirtyBytesShift = 2;
constexpr int kBackgroundMaxEmptySlotSpansDirtyBytesShift = 3;
constexpr int kDefaultMaxEmptySlotSpansDirtyBytesShift = 3;
#endif

// This is defined in content/public/common/content_switches.h, which is not
// accessible in ::base. They must be kept in sync.
namespace switches {
constexpr char kGpuProcess[] = "gpu-process";
constexpr char kProcessType[] = "type";
[[maybe_unused]] constexpr char kRendererProcess[] = "renderer";
const char kUtilitySubType[] = "utility-sub-type";
constexpr char kZygoteProcess[] = "zygote";
}  // namespace switches

[[maybe_unused]] std::string GetProcessType() {
  const CommandLine* command_line = CommandLine::ForCurrentProcess();
  return command_line->GetSwitchValueASCII(switches::kProcessType);
}

}  // namespace

std::string GetProcessTypeIdentifier() {
  const CommandLine* command_line = CommandLine::ForCurrentProcess();
  std::string process_type =
      command_line->GetSwitchValueASCII(switches::kProcessType);
  if (process_type.empty()) {
    return "browser";
  }
  if (process_type == "utility") {
    std::string utility_subtype =
        command_line->GetSwitchValueASCII(switches::kUtilitySubType);
    if (!utility_subtype.empty()) {
      return "utility." + utility_subtype;
    }
  }
  return process_type;
}

namespace {

class LockMetricsRecorderSupport
    : public partition_alloc::internal::LockMetricsRecorderInterface {
 public:
  LockMetricsRecorderSupport() = default;

  static LockMetricsRecorderSupport* Instance() {
    static LockMetricsRecorderSupport instance;
    return &instance;
  }

  bool ShouldRecordLockAcquisitionTime() const override {
    auto* recorder = base::LockMetricsRecorder::GetForCurrentThread();
    return recorder && recorder->ShouldRecordLockAcquisitionTime();
  }

  void RecordLockAcquisitionTime(
      partition_alloc::internal::base::TimeDelta sample) override {
    auto* recorder = base::LockMetricsRecorder::GetForCurrentThread();
    if (recorder) {
      recorder->RecordLockAcquisitionTime(
          base::LockMetricsRecorder::LockMetricSample{
              Microseconds(sample.InMicroseconds()),
              GetPartitionAllocLockMetricTagList()});
    }
  }
};

void RunThreadCachePeriodicPurge() {
  // Micros, since periodic purge should typically take at most a few ms.
  SCOPED_UMA_HISTOGRAM_TIMER_MICROS_SUBSAMPLED(
      "Memory.PartitionAlloc.PeriodicPurge.Subsampled",
      base::ShouldRecordSubsampledMetric(0.01));
  TRACE_EVENT0("memory", "PeriodicPurge");
  ::partition_alloc::ThreadCache::RunPeriodicPurge();
  TimeDelta delay =
      Microseconds(::partition_alloc::ThreadCache::
                       GetPeriodicPurgeNextIntervalInMicroseconds());
  SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, BindOnce(RunThreadCachePeriodicPurge), delay);
}

}  // namespace

// static
MemoryReclaimerSupport& MemoryReclaimerSupport::Instance() {
  static base::NoDestructor<MemoryReclaimerSupport> instance;
  return *instance.get();
}
MemoryReclaimerSupport::~MemoryReclaimerSupport() = default;

MemoryReclaimerSupport::MemoryReclaimerSupport() = default;

void MemoryReclaimerSupport::Start(scoped_refptr<TaskRunner> task_runner) {
  if (!base::FeatureList::IsEnabled(
          base::features::kPartitionAllocMemoryReclaimer)) {
    return;
  }

  // Can be called several times.
  if (has_pending_task_) {
    return;
  }

  task_runner_ = task_runner;

  // The caller of the API fully controls where running the reclaim.
  // However there are a few reasons to recommend that the caller runs
  // it on the main thread:
  // - Most of PartitionAlloc's usage is on the main thread, hence PA's metadata
  //   is more likely in cache when executing on the main thread.
  // - Memory reclaim takes the partition lock for each partition. As a
  //   consequence, while reclaim is running, the main thread is unlikely to be
  //   able to make progress, as it would be waiting on the lock.
  // - Finally, this runs in idle time only, so there should be no visible
  //   impact.
  //
  // From local testing, time to reclaim is 100us-1ms, and reclaiming every few
  // seconds is useful. Since this is meant to run during idle time only, it is
  // a reasonable starting point balancing effectivenes vs cost. See
  // crbug.com/942512 for details and experimental results.
  MaybeScheduleTask(kFirstPAPurgeOrReclaimDelay);
}

void MemoryReclaimerSupport::SetForegrounded(bool in_foreground) {
  in_foreground_ = in_foreground;
  if (in_foreground_) {
    MaybeScheduleTask();
  }
}

void MemoryReclaimerSupport::ResetForTesting() {
  task_runner_ = nullptr;
  has_pending_task_ = false;
  in_foreground_ = true;
}

void MemoryReclaimerSupport::Run() {
  TRACE_EVENT0("base", "partition_alloc::MemoryReclaimer::Reclaim()");
  has_pending_task_ = false;

  ::partition_alloc::MemoryReclaimer::Instance()->ReclaimFast();
  MaybeScheduleTask();
}

// static
TimeDelta MemoryReclaimerSupport::GetInterval() {
  TimeDelta delay = features::kPartitionAllocMemoryReclaimerInterval.Get();
  if (delay.is_positive()) {
    return delay;
  }

  return Microseconds(::partition_alloc::MemoryReclaimer::Instance()
                          ->GetRecommendedReclaimIntervalInMicroseconds());
}

void MemoryReclaimerSupport::MaybeScheduleTask(TimeDelta delay) {
  if (has_pending_task_ || !in_foreground_ || !task_runner_) {
    return;
  }

  has_pending_task_ = true;
  TimeDelta actual_delay = std::max(delay, GetInterval());
  task_runner_->PostDelayedTask(
      FROM_HERE, BindOnce(&MemoryReclaimerSupport::Run, base::Unretained(this)),
      actual_delay);
}

const LockMetricTagList& GetPartitionAllocLockMetricTagList() {
  static constexpr LockMetricTagList tags{kPartitionAllocLockMetricTag};
  return tags;
}

void StartThreadCachePeriodicPurge() {
  TimeDelta delay =
      std::max(Microseconds(::partition_alloc::ThreadCache::
                                GetPeriodicPurgeNextIntervalInMicroseconds()),
               kFirstPAPurgeOrReclaimDelay);

  SingleThreadTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE, BindOnce(RunThreadCachePeriodicPurge), delay);
}

void StartMemoryReclaimer(scoped_refptr<SequencedTaskRunner> task_runner) {
  MemoryReclaimerSupport::Instance().Start(task_runner);
}

std::map<std::string, std::string> ProposeSyntheticFinchTrials() {
  std::map<std::string, std::string> trials;

#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
  trials.emplace("DanglingPointerDetector", "Enabled");
#else
  trials.emplace("DanglingPointerDetector", "Disabled");
#endif

  // This value is not surrounded by build flags as it is meant to be updated
  // manually in binary experiment patches.
  trials.emplace("VectorRawPtrExperiment", "Disabled");

#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  if (base::FeatureList::IsEnabled(
          base::features::kPartitionAllocMemoryTagging)) {
    bool has_mte = base::CPU::GetInstanceNoAllocation().has_mte();
    if (has_mte) {
      trials.emplace("MemoryTaggingDogfood", "Enabled");
    } else {
      trials.emplace("MemoryTaggingDogfood", "Disabled");
    }
#if BUILDFLAG(IS_ANDROID)
    BootloaderOverride bootloader_override = GetBootloaderOverride();
    partition_alloc::TagViolationReportingMode reporting_mode =
        partition_alloc::TagViolationReportingMode::kUndefined;
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
    reporting_mode = allocator_shim::internal::PartitionAllocMalloc::Allocator(
                         allocator_shim::kDefaultPartitionIndex)
                         ->memory_tagging_reporting_mode();
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
    switch (bootloader_override) {
      case BootloaderOverride::kDefault:
        trials.emplace("MemoryTaggingBootloaderOverride", "Default");
        break;
      case BootloaderOverride::kForceOn:
        if (has_mte) {
          switch (reporting_mode) {
            case partition_alloc::TagViolationReportingMode::kAsynchronous:
              trials.emplace("MemoryTaggingBootloaderOverride", "ForceOnAsync");
              break;
            case partition_alloc::TagViolationReportingMode::kSynchronous:
              // This should not happen unless user forces it.
              trials.emplace("MemoryTaggingBootloaderOverride", "ForceOnSync");
              break;
            default:
              // This should not happen unless user forces it.
              trials.emplace("MemoryTaggingBootloaderOverride",
                             "ForceOnDisabled");
          }
        } else {
          // This should not happen unless user forces it.
          trials.emplace("MemoryTaggingBootloaderOverride",
                         "ForceOnWithoutMte");
        }
        break;
      case BootloaderOverride::kForceOff:
        if (!has_mte) {
          trials.emplace("MemoryTaggingBootloaderOverride", "ForceOff");
        } else {
          // This should not happen unless user forces it.
          trials.emplace("MemoryTaggingBootloaderOverride", "ForceOffWithMte");
        }
        break;
    }
#endif  // BUILDFLAG(IS_ANDROID)
  }
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)

#if PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE) && \
    PA_BUILDFLAG(ENABLE_MOVE_METADATA_OUT_OF_GIGACAGE_TRIAL)
  switch (partition_alloc::GetExternalMetadataTrialGroup()) {
    case partition_alloc::ExternalMetadataTrialGroup::kEnabled:
      trials.emplace(partition_alloc::kExternalMetadataTrialName,
                     partition_alloc::kExternalMetadataTrialGroup_Enabled);
      break;
    case partition_alloc::ExternalMetadataTrialGroup::kDisabled:
      trials.emplace(partition_alloc::kExternalMetadataTrialName,
                     partition_alloc::kExternalMetadataTrialGroup_Disabled);
      break;
    default:
      break;
  }
#endif  // PA_CONFIG(MOVE_METADATA_OUT_OF_GIGACAGE) &&
        // PA_BUILDFLAG(ENABLE_MOVE_METADATA_OUT_OF_GIGACAGE_TRIAL)

  return trials;
}

namespace {

bool ShouldEnableFeatureOnProcess(
    features::internal::PAFeatureEnabledProcesses enabled_processes,
    std::string_view process_type) {
  switch (enabled_processes) {
    case features::internal::PAFeatureEnabledProcesses::kBrowserOnly:
      return process_type.empty();
    case features::internal::PAFeatureEnabledProcesses::kNonRenderer:
      return process_type != switches::kRendererProcess;
    case features::internal::PAFeatureEnabledProcesses::kGPUOnly:
      return process_type == switches::kGpuProcess;
    case features::internal::PAFeatureEnabledProcesses::kBrowserAndGPU:
      return process_type.empty() || process_type == switches::kGpuProcess;
    case features::internal::PAFeatureEnabledProcesses::kBrowserAndRenderer:
      return process_type.empty() || process_type == switches::kRendererProcess;
    case features::internal::PAFeatureEnabledProcesses::kRendererOnly:
      return process_type == switches::kRendererProcess;
    case features::internal::PAFeatureEnabledProcesses::kAllChildProcesses:
      return !process_type.empty() && process_type != switches::kZygoteProcess;
    case features::internal::PAFeatureEnabledProcesses::kAllProcesses:
      return true;
  }
}

}  // namespace

#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)

namespace {

internal::PartitionLock g_stack_trace_buffer_lock;

constexpr size_t kDanglingPtrStackTraceSize =
    PA_BUILDFLAG(IS_DEBUG)
        ? 32  // Symbolizing large stack traces can be expensive in debug
              // builds. We prefer displaying a reasonably sized one instead
              // of timing out.
        : base::debug::StackTrace::kMaxTraces;

struct DanglingPointerFreeInfo {
  debug::StackTrace stack_trace;
  debug::TaskTrace task_trace;
  uintptr_t id = 0;
};
using DanglingRawPtrBuffer =
    std::array<std::optional<DanglingPointerFreeInfo>, 32>;
DanglingRawPtrBuffer g_stack_trace_buffer GUARDED_BY(g_stack_trace_buffer_lock);

void DanglingRawPtrDetected(uintptr_t id) {
  // This is called from inside the allocator. No allocation is allowed.

  internal::PartitionAutoLock guard(g_stack_trace_buffer_lock);

#if DCHECK_IS_ON()
  for (std::optional<DanglingPointerFreeInfo>& entry : g_stack_trace_buffer) {
    PA_DCHECK(!entry || entry->id != id);
  }
#endif  // DCHECK_IS_ON()

  for (std::optional<DanglingPointerFreeInfo>& entry : g_stack_trace_buffer) {
    if (!entry) {
      entry = {
          debug::StackTrace(kDanglingPtrStackTraceSize),
          debug::TaskTrace(),
          id,
      };
      return;
    }
  }

  // The StackTrace hasn't been recorded, because the buffer isn't large
  // enough.
}

// From the traces recorded in |DanglingRawPtrDetected|, extract the one
// whose id match |id|. Return nullopt if not found.
std::optional<DanglingPointerFreeInfo> TakeDanglingPointerFreeInfo(
    uintptr_t id) {
  internal::PartitionAutoLock guard(g_stack_trace_buffer_lock);
  for (std::optional<DanglingPointerFreeInfo>& entry : g_stack_trace_buffer) {
    if (entry && entry->id == id) {
      std::optional<DanglingPointerFreeInfo> result(entry);
      entry = std::nullopt;
      return result;
    }
  }
  return std::nullopt;
}

// Extract from the StackTrace output, the signature of the pertinent caller.
// This function is meant to be used only by Chromium developers, to list what
// are all the dangling raw_ptr occurrences in a table.
std::string ExtractDanglingPtrSignature(std::string_view stacktrace) {
  std::vector<std::string_view> lines = SplitStringPiece(
      stacktrace, "\r\n", KEEP_WHITESPACE, SPLIT_WANT_NONEMPTY);

  // We are looking for the callers of the function releasing the raw_ptr and
  // freeing memory. This lists potential matching patterns. A pattern is a list
  // of substrings that are all required to match.
  const std::vector<std::string_view> callee_patterns[] = {
      // Common signature patters:
      {"internal::PartitionFree"},
      {"base::", "::FreeFn"},
      {"internal::RawPtrBackupRefImpl", "::ReleaseInternal"},

      // Linux specific:
      {"base::RefCountedThreadSafe<>::Release"},

      // Windows specific:
      {"_free_base"},

      // Task traces are prefixed with "Task trace:" in
      // |TaskTrace::OutputToStream|
      {"Task trace:"},
  };
  size_t caller_index = 0;
  for (size_t i = 0; i < lines.size(); ++i) {
    for (const auto& patterns : callee_patterns) {
      if (std::ranges::all_of(patterns, [&](std::string_view pattern) {
            return lines[i].find(pattern) != std::string_view::npos;
          })) {
        caller_index = i + 1;
      }
    }
  }
  if (caller_index >= lines.size()) {
    return "no_callee_match";
  }
  std::string_view caller = lines[caller_index];

  if (caller.empty()) {
    return "invalid_format";
  }

  // On Posix platforms |callers| follows the following format:
  //
  // #<index> <address> <symbol>
  //
  // See https://crsrc.org/c/base/debug/stack_trace_posix.cc
  if (caller[0] == '#') {
    const size_t address_start = caller.find(' ');
    const size_t function_start = caller.find(' ', address_start + 1);

    if (address_start == caller.npos || function_start == caller.npos) {
      return "invalid_format";
    }

    return std::string(caller.substr(function_start + 1));
  }

  // On Windows platforms |callers| follows the following format:
  //
  // \t<symbol> [0x<address>]+<displacement>(<filename>:<line>)
  //
  // See https://crsrc.org/c/base/debug/stack_trace_win.cc
  if (caller[0] == '\t') {
    const size_t symbol_start = 1;
    const size_t symbol_end = caller.find(' ');
    if (symbol_end == caller.npos) {
      return "invalid_format";
    }
    return std::string(caller.substr(symbol_start, symbol_end - symbol_start));
  }

  // On Mac platforms |callers| follows the following format:
  //
  // <index> <library> 0x<address> <symbol> + <line>
  //
  // See https://crsrc.org/c/base/debug/stack_trace_posix.cc
  if (caller[0] >= '0' && caller[0] <= '9') {
    const size_t address_start = caller.find("0x");
    const size_t symbol_start = caller.find(' ', address_start + 1) + 1;
    const size_t symbol_end = caller.find(' ', symbol_start);
    if (symbol_start == caller.npos || symbol_end == caller.npos) {
      return "invalid_format";
    }
    return std::string(caller.substr(symbol_start, symbol_end - symbol_start));
  }

  return "invalid_format";
}

std::string ExtractDanglingPtrTaskSignature(std::string_view task_trace) {
  if (task_trace.empty()) {
    return "No active task";
  }
  return ExtractDanglingPtrSignature(task_trace);
}

std::string ExtractDanglingPtrSignature(
    std::optional<std::string_view> free_stack_trace,
    std::optional<std::string_view> free_task_trace,
    std::string_view release_stack_trace,
    std::string_view release_task_trace) {
  return StringPrintf(
      "[DanglingSignature]\t%s\t%s\t%s\t%s",
      free_stack_trace ? ExtractDanglingPtrSignature(*free_stack_trace).c_str()
                       : "missing",
      free_task_trace
          ? ExtractDanglingPtrTaskSignature(*free_task_trace).c_str()
          : "missing",
      ExtractDanglingPtrSignature(release_stack_trace).c_str(),
      ExtractDanglingPtrTaskSignature(release_task_trace).c_str());
}

bool operator==(const debug::TaskTrace& lhs, const debug::TaskTrace& rhs) {
  // Compare the addresses contained in the task traces.
  // The task traces are at most |PendingTask::kTaskBacktraceLength| long.
  std::array<const void*, PendingTask::kTaskBacktraceLength> addresses_lhs = {};
  std::array<const void*, PendingTask::kTaskBacktraceLength> addresses_rhs = {};
  lhs.GetAddresses(addresses_lhs);
  rhs.GetAddresses(addresses_rhs);
  return addresses_lhs == addresses_rhs;
}

// See `SetDanglingRawPtrReleaseExemptFn()`.
std::atomic<DanglingRawPtrReleaseExemptFn*> g_release_exempt_fn = nullptr;

bool IsReleaseExempt() {
  DanglingRawPtrReleaseExemptFn* fn =
      g_release_exempt_fn.load(std::memory_order_acquire);
  return fn && fn();
}

template <features::DanglingPtrMode dangling_pointer_mode,
          features::DanglingPtrType dangling_pointer_type>
void DanglingRawPtrReleased(uintptr_t id) {
  // This is called from raw_ptr<>'s release operation. Making allocations is
  // allowed. In particular, symbolizing and printing the StackTraces may
  // allocate memory.

  // Consume the free record even when skipping the report below, so exempt
  // releases don't leave stale entries in the free-info buffer.
  std::optional<DanglingPointerFreeInfo> free_info =
      TakeDanglingPointerFreeInfo(id);

  if (IsReleaseExempt()) {
    return;
  }

  debug::StackTrace stack_trace_release(kDanglingPtrStackTraceSize);
  debug::TaskTrace task_trace_release;

  if constexpr (dangling_pointer_type ==
                features::DanglingPtrType::kCrossTask) {
    if (!free_info) {
      return;
    }
    if (task_trace_release == free_info->task_trace) {
      return;
    }
  }

  // Symbolize each trace only once, because this is costly.
  std::optional<std::string> free_stack_str;
  std::optional<std::string> free_task_str;
  if (free_info) {
    free_stack_str = free_info->stack_trace.ToString();
    free_task_str = free_info->task_trace.empty()
                        ? std::string()
                        : free_info->task_trace.ToString();
  }
  const std::string release_stack_str = stack_trace_release.ToString();
  const std::string release_task_str = task_trace_release.empty()
                                           ? std::string()
                                           : task_trace_release.ToString();

  {
    // Log the full error in a single LogMessage. Printing StackTrace is
    // expensive, so we want to avoid interleaving the output with other logs.
    logging::LogMessage log_message(__FILE__, __LINE__, logging::LOGGING_ERROR);
    std::ostream& error = log_message.stream();

    // The dangling signature can be used by script to locate the origin of
    // every dangling pointers.
    error << "\n\n"
          << ExtractDanglingPtrSignature(free_stack_str, free_task_str,
                                         release_stack_str, release_task_str)
          << "\n\n";

    error << "[DanglingPtr](1/3) A raw_ptr/raw_ref is dangling.\n\n";

    auto print_traces = [](std::string_view stack_trace,
                           std::string_view task_trace, std::ostream& error) {
      error << "Stack trace:\n" << stack_trace << "\n";
      // Printing "Task trace:" is implied by the TaskTrace itself.
      if (!task_trace.empty()) {
        error << task_trace << "\n";
      }
    };

    error << "[DanglingPtr](2/3) ";
    if (free_info) {
      error << "First, the memory was freed at:\n\n";
      print_traces(*free_stack_str, *free_task_str, error);
    } else {
      error << "It was not recorded where the memory was freed.\n";
    }

    error << "[DanglingPtr](3/3) Later, the dangling raw_ptr was released "
             "at:\n\n";
    print_traces(release_stack_str, release_task_str, error);

    error << "Please check for more information on:\n";
    error << "https://chromium.googlesource.com/chromium/src/+/main/docs/";
    error << "dangling_ptr_guide.md\n";
    error << "\n";
  }

  if constexpr (dangling_pointer_mode == features::DanglingPtrMode::kCrash) {
    // We use `PA_IMMEDIATE_CRASH()` instead of base's ImmediateCrash() to avoid
    // printing the raw_ptr release stack trace twice.
    PA_IMMEDIATE_CRASH();
  }
}

void CheckDanglingRawPtrBufferEmpty() {
  // Move entries out under the lock so we don't hold g_stack_trace_buffer_lock
  // while allocating/symbolizing/logging (which could re-enter the allocator
  // and deadlock).
  DanglingRawPtrBuffer leaked_entries;
  {
    internal::PartitionAutoLock guard(g_stack_trace_buffer_lock);
    leaked_entries = std::exchange(g_stack_trace_buffer, {});
  }

  // TODO(crbug.com/40260713): Check for leaked refcount on Android.
#if !BUILDFLAG(IS_ANDROID)
  bool errors = false;
  for (const auto& entry : leaked_entries) {
    if (!entry) {
      continue;
    }
    errors = true;
    LOG(ERROR) << "A freed allocation is still referenced by a dangling "
                  "pointer at exit, or at test end. Leaked raw_ptr/raw_ref "
                  "could cause PartitionAlloc's quarantine memory bloat."
                  "\n\n"
                  "Memory was released on:\n"
               << entry->task_trace << "\n"
               << entry->stack_trace << "\n";
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_INSTANCE_TRACER)
    auto is_frame_ptr_not_null = [](const void* frame_ptr) {
      return frame_ptr != nullptr;
    };
    std::vector<std::array<const void*, 32>> stack_traces =
        internal::InstanceTracer::GetStackTracesForDanglingRefs(entry->id);
    for (const auto& raw_stack_trace : stack_traces) {
      CHECK(std::ranges::is_partitioned(raw_stack_trace, is_frame_ptr_not_null))
          << "`raw_stack_trace` is expected to be partitioned: non-null values "
             "at the begining followed by `nullptr`s.";
      LOG(ERROR) << "Dangling reference from:\n";
      LOG(ERROR) << debug::StackTrace(
                        // This call truncates the `nullptr` tail of the stack
                        // trace (see the `is_partitioned` CHECK above).
                        UNSAFE_TODO(
                            span(raw_stack_trace.begin(),
                                 std::ranges::partition_point(
                                     raw_stack_trace, is_frame_ptr_not_null))))
                 << "\n";
    }
#else
    LOG(ERROR) << "Building with enable_backup_ref_ptr_instance_tracer will "
                  "print out stack traces of any live but dangling references.";
#endif
  }
  CHECK(!errors);
#endif
}

}  // namespace

void InstallDanglingRawPtrChecks() {
  // Multiple tests can run within the same executable's execution. This line
  // ensures problems detected from the previous test are causing error before
  // entering the next one...
  CheckDanglingRawPtrBufferEmpty();

  // ... similarly, some allocation may stay forever in the quarantine and we
  // might ignore them if the executable exists. This line makes sure dangling
  // pointers errors are never ignored, by crashing at exit, as a last resort.
  // This makes quarantine memory bloat more likely to be detected.
  static bool first_run_in_process = true;
  if (first_run_in_process) {
    first_run_in_process = false;
    AtExitManager::RegisterTask(base::BindOnce(CheckDanglingRawPtrBufferEmpty));
  }

  if (!FeatureList::IsEnabled(features::kPartitionAllocDanglingPtr)) {
    partition_alloc::SetDanglingRawPtrDetectedFn([](uintptr_t) {});
    partition_alloc::SetDanglingRawPtrReleasedFn([](uintptr_t) {});
    return;
  }

  partition_alloc::SetDanglingRawPtrDetectedFn(&DanglingRawPtrDetected);
  switch (features::kDanglingPtrModeParam.Get()) {
    case features::DanglingPtrMode::kCrash:
      switch (features::kDanglingPtrTypeParam.Get()) {
        case features::DanglingPtrType::kAll:
          partition_alloc::SetDanglingRawPtrReleasedFn(
              &DanglingRawPtrReleased<features::DanglingPtrMode::kCrash,
                                      features::DanglingPtrType::kAll>);
          break;
        case features::DanglingPtrType::kCrossTask:
          partition_alloc::SetDanglingRawPtrReleasedFn(
              &DanglingRawPtrReleased<features::DanglingPtrMode::kCrash,
                                      features::DanglingPtrType::kCrossTask>);
          break;
      }
      break;
    case features::DanglingPtrMode::kLogOnly:
      switch (features::kDanglingPtrTypeParam.Get()) {
        case features::DanglingPtrType::kAll:
          partition_alloc::SetDanglingRawPtrReleasedFn(
              &DanglingRawPtrReleased<features::DanglingPtrMode::kLogOnly,
                                      features::DanglingPtrType::kAll>);
          break;
        case features::DanglingPtrType::kCrossTask:
          partition_alloc::SetDanglingRawPtrReleasedFn(
              &DanglingRawPtrReleased<features::DanglingPtrMode::kLogOnly,
                                      features::DanglingPtrType::kCrossTask>);
          break;
      }
      break;
  }
}

// TODO(arthursonzogni): There might exist long lived dangling raw_ptr. If there
// is a dangling pointer, we should crash at some point. Consider providing an
// API to periodically check the buffer.

void SetDanglingRawPtrReleaseExemptFn(
    DanglingRawPtrReleaseExemptFn* is_release_exempt) {
  g_release_exempt_fn.store(is_release_exempt, std::memory_order_release);
}

DanglingRawPtrReleaseExemptFn* GetDanglingRawPtrReleaseExemptFn() {
  return g_release_exempt_fn.load(std::memory_order_acquire);
}

#else   // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
void InstallDanglingRawPtrChecks() {}
void SetDanglingRawPtrReleaseExemptFn(DanglingRawPtrReleaseExemptFn*) {}
DanglingRawPtrReleaseExemptFn* GetDanglingRawPtrReleaseExemptFn() {
  return nullptr;
}
#endif  // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)

void UnretainedDanglingRawPtrDetectedDumpWithoutCrashing(uintptr_t id) {
  PA_NO_CODE_FOLDING();
  debug::DumpWithoutCrashing();
}

void UnretainedDanglingRawPtrDetectedCrash(uintptr_t id) {
  static const char unretained_dangling_ptr_footer[] =
      "\n"
      "\n"
      "Please check for more information on:\n"
      "https://chromium.googlesource.com/chromium/src/+/main/docs/"
      "unretained_dangling_ptr_guide.md\n";
  debug::TaskTrace task_trace;
  debug::StackTrace stack_trace;
  LOG(FATAL) << "Detected dangling raw_ptr in unretained with id="
             << StringPrintf("0x%016" PRIxPTR, id) << ":\n\n"
             << task_trace << '\n'
             << "Stack trace:\n"
             << stack_trace << unretained_dangling_ptr_footer;
}

void InstallUnretainedDanglingRawPtrChecks() {
  if (!FeatureList::IsEnabled(features::kPartitionAllocUnretainedDanglingPtr)) {
    partition_alloc::SetUnretainedDanglingRawPtrDetectedFn([](uintptr_t) {});
    partition_alloc::SetUnretainedDanglingRawPtrCheckEnabled(/*enabled=*/false);
    return;
  }

  partition_alloc::SetUnretainedDanglingRawPtrCheckEnabled(/*enabled=*/true);
  switch (features::kUnretainedDanglingPtrModeParam.Get()) {
    case features::UnretainedDanglingPtrMode::kCrash:
      partition_alloc::SetUnretainedDanglingRawPtrDetectedFn(
          &UnretainedDanglingRawPtrDetectedCrash);
      break;

    case features::UnretainedDanglingPtrMode::kDumpWithoutCrashing:
      partition_alloc::SetUnretainedDanglingRawPtrDetectedFn(
          &UnretainedDanglingRawPtrDetectedDumpWithoutCrashing);
      break;
  }
}

namespace {

#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
void HighBrpRefCountDetectedDumpWithoutCrashing() {
  PA_NO_CODE_FOLDING();
  // TODO(crbug.com/572999423): Remove once high BRP refcounts are investigated.
  SCOPED_CRASH_KEY_BOOL("PartitionAlloc", "high_brp_ref_count", true);
  debug::DumpWithoutCrashing();
}
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)

void ConfigureHighBrpRefCountDump([[maybe_unused]] bool enable_brp) {
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  const bool enable =
      enable_brp &&
      FeatureList::IsEnabled(features::kPartitionAllocDumpOnHighBrpRefCount);
  partition_alloc::SetHighBrpRefCountDetectedFn(
      enable ? &HighBrpRefCountDetectedDumpWithoutCrashing : nullptr);
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
}

}  // namespace

void ConfigureHighBrpRefCountDumpForTesting(bool enable_brp) {
  ConfigureHighBrpRefCountDump(enable_brp);
}

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
namespace {
bool IsSchedulerLoopQuarantineConfigured() {
  return (base::CommandLine::InitializedForCurrentProcess() &&
          base::CommandLine::ForCurrentProcess()->HasSwitch(
              ::switches::kPartitionAllocSchedulerLoopQuarantine)) ||
         base::FeatureList::IsEnabled(
             base::features::kPartitionAllocSchedulerLoopQuarantine);
}
}  // namespace
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

bool IsSchedulerLoopQuarantineEnabled(std::string_view process_type) {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  return base::allocator::PartitionAllocSupport::
             ShouldEnablePartitionAllocWithAdvancedChecks(process_type) &&
         IsSchedulerLoopQuarantineConfigured();
#else
  return false;
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
}

void ReconfigurePartitionForKnownProcess(std::string_view process_type) {
  DCHECK_NE(process_type, switches::kZygoteProcess);
  // TODO(keishi): Move the code to enable BRP back here after Finch
  // experiments.
}

void MakeFreeNoOp() {
  // Ignoring `free()` during Shutdown would allow developers to introduce new
  // dangling pointers. So we want to avoid ignoring free when it is enabled.
  // Note: For now, the DanglingPointerDetector is only enabled on 5 bots, and
  // on linux non-official configuration.
#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
  CHECK(base::FeatureList::GetInstance());
  if (base::FeatureList::IsEnabled(features::kPartitionAllocDanglingPtr)) {
    return;
  }
#endif  // PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)

#if PA_BUILDFLAG(USE_ALLOCATOR_SHIM)
  allocator_shim::InsertNoOpOnFreeAllocatorShimOnShutDown();
#endif  // PA_BUILDFLAG(USE_ALLOCATOR_SHIM)

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  partition_alloc::internal::ThreadBoundSchedulerLoopQuarantineBranch::
      DangerouslyDisablePurge();
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
}

// Apply specialized configuration to the quarantine branch for the current
// thread.
void ReconfigureSchedulerLoopQuarantineBranch(
    SchedulerLoopQuarantineBranchType branch_type) {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  if (!IsSchedulerLoopQuarantineConfigured()) {
    return;
  }
  std::string process_type_identifier = GetProcessTypeIdentifier();
  partition_alloc::internal::SchedulerLoopQuarantineConfig config =
      GetSchedulerLoopQuarantineConfiguration(process_type_identifier,
                                              branch_type);
  for (size_t partition_index = 0;
       partition_index < allocator_shim::kNumPartitions; partition_index++) {
    allocator_shim::internal::PartitionAllocMalloc::Allocator(partition_index)
        ->ReconfigureSchedulerLoopQuarantineForCurrentThread(config);
  }
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
}

void ActivateMiracleObject() {
  PartitionAllocSupport::Get()->ActivateMiracleObjectInternal();
}

PartitionAllocSupport* PartitionAllocSupport::Get() {
  static auto* singleton = new PartitionAllocSupport();
  return singleton;
}

PartitionAllocSupport::PartitionAllocSupport() = default;

void PartitionAllocSupport::ReconfigureForTests() {
  ReconfigureEarlyish("");
  base::AutoLock scoped_lock(lock_);
  called_for_tests_ = true;
}

// static
bool PartitionAllocSupport::ShouldEnableMemoryTagging(
    std::string_view process_type) {
  // Check kPartitionAllocMemoryTagging first so the Feature is activated even
  // when mte bootloader flag is disabled.
  if (!base::FeatureList::IsEnabled(
          base::features::kPartitionAllocMemoryTagging)) {
    return false;
  }
  if (!base::CPU::GetInstanceNoAllocation().has_mte()) {
    return false;
  }

  if (base::FeatureList::IsEnabled(
          base::features::kKillPartitionAllocMemoryTagging)) {
    return false;
  }
  return ShouldEnableFeatureOnProcess(
      base::features::kMemoryTaggingEnabledProcessesParam.Get(), process_type);
}

// static
bool PartitionAllocSupport::ShouldEnableMemoryTaggingInRendererProcess() {
  return ShouldEnableMemoryTagging(switches::kRendererProcess);
}

// static
bool PartitionAllocSupport::ShouldEnablePartitionAllocWithAdvancedChecks(
    std::string_view process_type) {
#if !PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  return false;
#else
  if (!base::FeatureList::IsEnabled(
          base::features::kPartitionAllocWithAdvancedChecks)) {
    return false;
  }
  return ShouldEnableFeatureOnProcess(
      base::features::kPartitionAllocWithAdvancedChecksEnabledProcessesParam
          .Get(),
      process_type);
#endif  // !PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
}

// static
PartitionAllocSupport::BrpConfiguration
PartitionAllocSupport::GetBrpConfiguration(std::string_view process_type) {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC) && \
    PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT) && \
    !PA_BUILDFLAG(FORCE_DISABLE_BACKUP_REF_PTR_FEATURE)
#if BUILDFLAG(IS_IOS)
  // Disable BackupRefPtr on iOS < 26.5 due to a XNU memory corruption
  // bug (crbug.com/416518940).
  if (!base::ios::IsRunningOnOrLater(26, 5, 0)) {
    return {
        .enable_brp = false,
        .extra_extras_size = 0,
        .suppress_double_free_detected_crash = false,
        .suppress_corruption_detected_crash = false,
    };
  }
#endif  // BUILDFLAG(IS_IOS)

  if (base::FeatureList::IsEnabled(
          base::features::kPartitionAllocBackupRefPtr) &&
      base::features::kBackupRefPtrModeParam.Get() !=
          base::features::BackupRefPtrMode::kDisabled &&
      ShouldEnableFeatureOnProcess(
          base::features::kBackupRefPtrEnabledProcessesParam.Get(),
          process_type)) {
    return {
        .enable_brp = true,
        .extra_extras_size = static_cast<size_t>(
            base::features::kBackupRefPtrExtraExtrasSizeParam.Get()),
        .suppress_double_free_detected_crash = static_cast<bool>(
            base::features::kBackupRefPtrSuppressDoubleFreeDetectedCrash.Get()),
        .suppress_corruption_detected_crash = static_cast<bool>(
            base::features::kBackupRefPtrSuppressCorruptionDetectedCrash.Get()),
    };
  }
#endif

  return {
      .enable_brp = false,
      .extra_extras_size = 0,
      .suppress_double_free_detected_crash = false,
      .suppress_corruption_detected_crash = false,
  };
}

void PartitionAllocSupport::ReconfigureEarlyish(std::string_view process_type) {
  {
    base::AutoLock scoped_lock(lock_);

    // In tests, ReconfigureEarlyish() is called by ReconfigureForTest(), which
    // is earlier than ContentMain().
    if (called_for_tests_) {
      DCHECK(called_earlyish_);
      established_process_type_ = process_type;
      return;
    }

    // TODO(bartekn): Switch to DCHECK once confirmed there are no issues.
    CHECK(!called_earlyish_)
        << "ReconfigureEarlyish was already called for process '"
        << established_process_type_ << "'; current process: '" << process_type
        << "'";

    called_earlyish_ = true;
    established_process_type_ = process_type;
  }

  if (process_type != switches::kZygoteProcess) {
    ReconfigurePartitionForKnownProcess(process_type);
  }

#if PA_BUILDFLAG(ENABLE_PARTITION_LOCK_PRIORITY_INHERITANCE) && \
    PA_BUILDFLAG(IS_ANDROID)
  if (base::android::BackgroundThreadPoolFieldTrial::
          ShouldUsePriorityInheritanceLocks()) {
    partition_alloc::internal::SpinningMutex::EnableUsePriorityInheritance();
  }
#endif  // PA_BUILDFLAG(ENABLE_PARTITION_LOCK_PRIORITY_INHERITANCE) &&
        // PA_BUILDFLAG(IS_ANDROID)

  // These initializations are only relevant for PartitionAlloc-Everywhere
  // builds.
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  allocator_shim::EnablePartitionAllocMemoryReclaimer();
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

  partition_alloc::internal::SpinningMutex::SetLockMetricsRecorder(
      LockMetricsRecorderSupport::Instance());
}

void PartitionAllocSupport::ReconfigureAfterZygoteFork(
    std::string_view process_type) {
  {
    base::AutoLock scoped_lock(lock_);
    // TODO(bartekn): Switch to DCHECK once confirmed there are no issues.
    CHECK(!called_after_zygote_fork_)
        << "ReconfigureAfterZygoteFork was already called for process '"
        << established_process_type_ << "'; current process: '" << process_type
        << "'";
    DCHECK(called_earlyish_)
        << "Attempt to call ReconfigureAfterZygoteFork without calling "
           "ReconfigureEarlyish; current process: '"
        << process_type << "'";
    DCHECK_EQ(established_process_type_, switches::kZygoteProcess)
        << "Attempt to call ReconfigureAfterZygoteFork while "
           "ReconfigureEarlyish was called on non-zygote process '"
        << established_process_type_ << "'; current process: '" << process_type
        << "'";

    called_after_zygote_fork_ = true;
    established_process_type_ = process_type;
  }

  // The generator backing GetRandomPageBase() is seeded once and its state is
  // inherited across fork(). Reinitialize it so that each child process
  // derives its own address-space-randomization hints.
  partition_alloc::internal::ReinitializeRandomGenerator();

  if (process_type != switches::kZygoteProcess) {
    ReconfigurePartitionForKnownProcess(process_type);
  }
}

void PartitionAllocSupport::ReconfigureAfterFeatureListInit(
    std::string_view process_type,
    FeatureListConfiguration config) {
#if !BUILDFLAG(IS_WIN)
  // TODO(mikt): Fix failure on `DelayloadsTest.ChromeElfDllLoadSanityTest`.
  CHECK(process_type == GetProcessType());
#endif  // !BUILDFLAG(IS_WIN)

  // In Death Tests, `FeatureList` is never initialized. Even in these cases
  // we call this method to finalize the allocator configuration.
  // TODO(https://crbug.com/432019338): Remove this param once fixed.
  if (!config.is_in_death_test_child) {
    CHECK(base::FeatureList::GetInstance());
  }

  if (config.configure_dangling_pointer_detector) {
    base::allocator::InstallDanglingRawPtrChecks();
  }
  base::allocator::InstallUnretainedDanglingRawPtrChecks();

  {
    base::AutoLock scoped_lock(lock_);
    // Avoid initializing more than once.
    if (called_after_feature_list_init_) {
      DCHECK_EQ(established_process_type_, process_type)
          << "ReconfigureAfterFeatureListInit was already called for process '"
          << established_process_type_ << "'; current process: '"
          << process_type << "'";
      return;
    }
    DCHECK(called_earlyish_)
        << "Attempt to call ReconfigureAfterFeatureListInit without calling "
           "ReconfigureEarlyish; current process: '"
        << process_type << "'";
    DCHECK_NE(established_process_type_, switches::kZygoteProcess)
        << "Attempt to call ReconfigureAfterFeatureListInit without calling "
           "ReconfigureAfterZygoteFork; current process: '"
        << process_type << "'";
    DCHECK_EQ(established_process_type_, process_type)
        << "ReconfigureAfterFeatureListInit wasn't called for an already "
           "established process '"
        << established_process_type_ << "'; current process: '" << process_type
        << "'";

    called_after_feature_list_init_ = true;
  }

  DCHECK_NE(process_type, switches::kZygoteProcess);
  [[maybe_unused]] BrpConfiguration brp_config =
      GetBrpConfiguration(process_type);
#if PA_BUILDFLAG(IS_IOS) && PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  if (brp_config.suppress_double_free_detected_crash) {
    partition_alloc::internal::SuppressDoubleFreeDetectedCrash();
  }
  if (brp_config.suppress_corruption_detected_crash) {
    partition_alloc::internal::SuppressCorruptionDetectedCrash();
  }
#endif  // PA_BUILDFLAG(IS_IOS) && PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  ConfigureHighBrpRefCountDump(brp_config.enable_brp);

  // Configure ASAN hooks to report the `MiraclePtr status`. This is enabled
  // only if BackupRefPtr is normally enabled in the current process for the
  // current platform.
#if PA_BUILDFLAG(USE_ASAN_BACKUP_REF_PTR)
#if PA_BUILDFLAG(USE_ASAN_BACKUP_REF_PTR_V2)
  base::RawPtrAsanService::GetInstance().Configure(
      ShouldEnableFeatureOnProcess(
          base::features::kBackupRefPtrEnabledProcessesParam.Get(),
          process_type),
      {.enable_data_race_check = RawPtrAsanServiceOptions::kDisabled,
       .enable_free_after_quarantined_check =
           RawPtrAsanServiceOptions::kDisabled});
#else
  if (ShouldEnableFeatureOnProcess(
          base::features::kBackupRefPtrEnabledProcessesParam.Get(),
          process_type)) {
    RawPtrAsanService::GetInstance().Configure(
        EnableDereferenceCheck(
            FeatureList::IsEnabled(features::kAsanBrpDereferenceCheck)),
        EnableExtractionCheck(
            FeatureList::IsEnabled(features::kAsanBrpExtractionCheck)),
        EnableInstantiationCheck(
            FeatureList::IsEnabled(features::kAsanBrpInstantiationCheck)));
  } else {
    RawPtrAsanService::GetInstance().Configure(EnableDereferenceCheck(false),
                                               EnableExtractionCheck(false),
                                               EnableInstantiationCheck(false));
  }
#endif  // PA_BUILDFLAG(USE_ASAN_BACKUP_REF_PTR_V2)
#endif  // PA_BUILDFLAG(USE_ASAN_BACKUP_REF_PTR)

#if BUILDFLAG(IS_ANDROID)
  // Bionic's TLS_SLOT_APP is a process-wide resource. A WebView host process
  // belongs to the embedding app, whose other native code may use the slot
  // (the Go runtime does); only opt in for process types Chrome owns, and guard
  // behind a feature flag as a killswitch in case external native code loaded
  // in Chrome-owned processes claims the slot.
  switch (base::android::GetLibraryProcessType()) {
    case base::android::PROCESS_BROWSER:
    case base::android::PROCESS_CHILD:
    case base::android::PROCESS_WEBVIEW_CHILD:
    case base::android::PROCESS_WEBVIEW_NONEMBEDDED:
      if (base::FeatureList::IsEnabled(
              base::features::kPartitionAllocAndroidFastTls)) {
        partition_alloc::EnableAndroidFastTls();
      }
      break;
    case base::android::PROCESS_WEBVIEW:
    case base::android::PROCESS_UNINITIALIZED:
      break;
  }
#endif  // BUILDFLAG(IS_ANDROID)

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  auto bucket_distribution = allocator_shim::BucketDistribution::kNeutral;
  // No specified type means we are in the browser.
  switch (process_type == ""
              ? base::features::kPartitionAllocBucketDistributionParam.Get()
              : base::features::BucketDistributionMode::kDefault) {
    case base::features::BucketDistributionMode::kDefault:
      break;
    case base::features::BucketDistributionMode::kDenser:
      bucket_distribution = allocator_shim::BucketDistribution::kDenser;
      break;
  }

  std::string process_type_identifier = GetProcessTypeIdentifier();
  const auto scheduler_loop_quarantine_global_config =
      GetSchedulerLoopQuarantineConfiguration(
          process_type_identifier, SchedulerLoopQuarantineBranchType::kGlobal);
  const auto scheduler_loop_quarantine_thread_local_config =
      GetSchedulerLoopQuarantineConfiguration(
          process_type_identifier,
          SchedulerLoopQuarantineBranchType::kThreadLocalDefault);
  const auto scheduler_loop_quarantine_for_sanitized_object_config =
      GetSchedulerLoopQuarantineConfiguration(
          process_type_identifier,
          SchedulerLoopQuarantineBranchType::kSanitizedObject);

  if (HasSchedulerLoopQuarantineTaskControl(process_type_identifier)) {
    base::EnableSchedulerLoopQuarantineTaskControlledPurge();
  }

  const bool eventually_zero_freed_memory = base::FeatureList::IsEnabled(
      base::features::kPartitionAllocEventuallyZeroFreedMemory);

  bool enable_memory_tagging = false;
  partition_alloc::TagViolationReportingMode memory_tagging_reporting_mode =
      partition_alloc::TagViolationReportingMode::kUndefined;


#if PA_BUILDFLAG(HAS_MEMORY_TAGGING)
  // ShouldEnableMemoryTagging() checks kKillPartitionAllocMemoryTagging but
  // check here too to wrap the GetMemoryTaggingModeForCurrentThread() call.
  if (!base::FeatureList::IsEnabled(
          base::features::kKillPartitionAllocMemoryTagging)) {
#if BUILDFLAG(IS_APPLE)
    // On Apple platforms, XNU enables MTE for the whole process at exec time
    // based on its entitlements, always in synchronous mode, and it can't be
    // changed afterwards. So unlike below, the startup mode doesn't indicate a
    // forced configuration: only tag PartitionAlloc memory if the feature (and
    // its process type configuration) says so.
    enable_memory_tagging = ShouldEnableMemoryTagging(process_type);
    memory_tagging_reporting_mode =
        enable_memory_tagging
            ? partition_alloc::internal::GetMemoryTaggingModeForCurrentThread()
            : partition_alloc::TagViolationReportingMode::kDisabled;
    if (enable_memory_tagging) {
      VLOG(1) << "PartitionAlloc: Memory tagging enabled (Process: "
              << process_type << ")";
    }
#else
    // If synchronous mode is enabled from startup it means this is a test or it
    // was force enabled in Chrome some how so honor that choice.
    partition_alloc::TagViolationReportingMode
        startup_memory_tagging_reporting_mode =
            partition_alloc::internal::GetMemoryTaggingModeForCurrentThread();
    if (startup_memory_tagging_reporting_mode ==
        partition_alloc::TagViolationReportingMode::kSynchronous) {
      enable_memory_tagging = true;
      memory_tagging_reporting_mode =
          partition_alloc::TagViolationReportingMode::kSynchronous;
      // Not enabling permissive mode as this config is used to crash and detect
      // bugs.
      VLOG(1) << "PartitionAlloc: Memory tagging enabled in SYNC mode at "
                 "startup (Process: "
              << process_type << ")";
    } else {
      enable_memory_tagging = ShouldEnableMemoryTagging(process_type);
#if BUILDFLAG(IS_ANDROID)
      // Android Scudo does not allow MTE to be re-enabled if MTE was disabled.
      if (enable_memory_tagging &&
          startup_memory_tagging_reporting_mode ==
              partition_alloc::TagViolationReportingMode::kDisabled) {
        LOG(ERROR) << "PartitionAlloc: Failed to enable memory tagging due to "
                      "MTE disabled at startup (Process: "
                   << process_type << ")";
        debug::DumpWithoutCrashing();
        enable_memory_tagging = false;
      }

      if (enable_memory_tagging) {
        // Configure MTE.
        switch (base::features::kMemtagModeParam.Get()) {
          case base::features::MemtagMode::kSync:
            memory_tagging_reporting_mode =
                partition_alloc::TagViolationReportingMode::kSynchronous;
            break;
          case base::features::MemtagMode::kAsync:
            memory_tagging_reporting_mode =
                partition_alloc::TagViolationReportingMode::kAsynchronous;
            break;
        }
        bool enable_permissive_mte = base::FeatureList::IsEnabled(
            base::features::kPartitionAllocPermissiveMte);
        partition_alloc::PermissiveMte::SetEnabled(enable_permissive_mte);
        CHECK(partition_alloc::internal::
                  ChangeMemoryTaggingModeForAllThreadsPerProcess(
                      memory_tagging_reporting_mode));
        CHECK_EQ(
            partition_alloc::internal::GetMemoryTaggingModeForCurrentThread(),
            memory_tagging_reporting_mode);
        VLOG(1)
            << "PartitionAlloc: Memory tagging enabled in "
            << (memory_tagging_reporting_mode ==
                        partition_alloc::TagViolationReportingMode::kSynchronous
                    ? "SYNC"
                    : "ASYNC")
            << " mode (Process: " << process_type << ")";
        if (enable_permissive_mte) {
          VLOG(1) << "PartitionAlloc: Permissive MTE enabled (Process: "
                  << process_type << ")";
        }
      } else if (base::CPU::GetInstanceNoAllocation().has_mte()) {
        // Disable MTE.
        memory_tagging_reporting_mode =
            partition_alloc::TagViolationReportingMode::kDisabled;
        CHECK(partition_alloc::internal::
                  ChangeMemoryTaggingModeForAllThreadsPerProcess(
                      memory_tagging_reporting_mode));
        CHECK_EQ(
            partition_alloc::internal::GetMemoryTaggingModeForCurrentThread(),
            memory_tagging_reporting_mode);
        VLOG(1) << "PartitionAlloc: Memory tagging disabled (Process: "
                << process_type << ")";
      }
#endif  // BUILDFLAG(IS_ANDROID)
    }
#endif  // BUILDFLAG(IS_APPLE)
  }
#endif  // PA_BUILDFLAG(HAS_MEMORY_TAGGING)

  allocator_shim::ConfigurePartitions(
      allocator_shim::EnableBrp(brp_config.enable_brp),
      brp_config.extra_extras_size,
      allocator_shim::EnableMemoryTagging(enable_memory_tagging),
      memory_tagging_reporting_mode, bucket_distribution,
      scheduler_loop_quarantine_global_config,
      scheduler_loop_quarantine_thread_local_config,
      scheduler_loop_quarantine_for_sanitized_object_config,
      allocator_shim::EventuallyZeroFreedMemory(eventually_zero_freed_memory));

  const uint32_t extras_size = allocator_shim::GetMainPartitionRootExtrasSize();
  // As per description, extras are optional and are expected not to
  // exceed (cookie + max(BRP ref-count)) == 16 + 16 == 32 bytes.
  // 100 is a reasonable cap for this value.
  UmaHistogramCounts100("Memory.PartitionAlloc.PartitionRoot.ExtrasSize",
                        int(extras_size));

#if PA_CONFIG(DYNAMICALLY_SELECT_POOL_SIZE)
  if (partition_alloc::internal::PartitionAddressSpace::
          IsCorePoolSizeReduced()) {
    // This in theory should almost never happen, but once in iOS beta we had
    // some reports of this. See crbug.com/489679627.
    // We set a crash key so if later we OOM we can tell this happened, and
    // also add a DumpWithoutCrashing() to get some stats about how
    // many times this has happened, if it becomes frequent enough to trip
    // automatic alerting.
    static auto* const crash_key = base::debug::AllocateCrashKeyString(
        "pa_core_pool_reduced", base::debug::CrashKeySize::Size32);
    base::debug::SetCrashKeyString(crash_key, process_type);
    base::debug::DumpWithoutCrashing();
  }
#endif

#if !BUILDFLAG(IS_ANDROID)
  // Android uses a different way to set the stack top to the top of the Chrome
  // portion of the stack while ignoring the Android Framework portion.
  // See `MessagePumpAndroid::MaybeUpdatePseudoStackTop()` in
  // base/message_loop/message_pump_android.cc for more details. This is done to
  // improve startup performance and reduce ANRs, see crbug.com/518605818.
  partition_alloc::internal::StackTopRegistry::Get().NotifyThreadCreated();
#endif  // !BUILDFLAG(IS_ANDROID)

  for (size_t partition_index = 0;
       partition_index < allocator_shim::kNumPartitions; partition_index++) {
    allocator_shim::internal::PartitionAllocMalloc::Allocator(partition_index)
        ->EnableThreadCacheIfSupported();
  }

  if (base::FeatureList::IsEnabled(
          base::features::kPartitionAllocLargeEmptySlotSpanRing)) {
    int16_t size = static_cast<int16_t>(
        features::kPartitionAllocLargeEmptySlotSpanRingSize.Get());
    for (size_t partition_index = 0;
         partition_index < allocator_shim::kNumPartitions; partition_index++) {
      allocator_shim::internal::PartitionAllocMalloc::Allocator(partition_index)
          ->AdjustSlotSpanRing(size, kDefaultMaxEmptySlotSpansDirtyBytesShift);
    }
  }

  if (base::FeatureList::IsEnabled(
          base::features::kPartitionAllocMinProvisioningSize)) {
    partition_alloc::PartitionRoot::SetMinProvisioningSize(
        features::kPartitionAllocMinProvisioningSizeInBytes.Get());
  }

  // Configure the main thread's SchedulerLoopQuarantine branch and
  // MiracleObject activation state. If `kMain` has `"activate-lazily": true`
  // (the default for `browser/main`), `Configure()` keeps the branch disabled
  // on creation until `ActivateMiracleObject()` is called on the main thread,
  // and `InstallPartitionAllocWithAdvancedChecks()` is also deferred when all
  // enabled MiracleObject branches (excluding `SANITIZED_OBJECT()` / "amsc")
  // are lazy.
  ConfigureMiracleObject(process_type, process_type_identifier);
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

#if BUILDFLAG(IS_WIN)
  // Browser process only, since this is the one we want to prevent from
  // crashing the most (as it takes down all the tabs).
  if (process_type.empty()) {
    partition_alloc::SetRetryOnCommitFailure(true);
  }
#endif
}

void PartitionAllocSupport::ReconfigureAfterTaskRunnerInit(
    std::string_view process_type) {
  {
    base::AutoLock scoped_lock(lock_);

    // Init only once.
    if (called_after_thread_pool_init_) {
      return;
    }

    DCHECK_EQ(established_process_type_, process_type);
    // Enforce ordering.
    DCHECK(called_earlyish_);
    DCHECK(called_after_feature_list_init_);

    called_after_thread_pool_init_ = true;
  }

#if PA_CONFIG(THREAD_CACHE_SUPPORTED) && \
    PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  // This should be called in specific processes, as the main thread is
  // initialized later.
  DCHECK(process_type != switches::kZygoteProcess);

  base::allocator::StartThreadCachePeriodicPurge();

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)
  // Lower thread cache limits to avoid stranding too much memory in the caches.
  if (SysInfo::IsLowEndDeviceOrPartialLowEndModeEnabled(
          features::kPartialLowEndModeExcludePartitionAllocSupport)) {
    ::partition_alloc::ThreadCache::SetThreadCacheMultiplier(
        ::partition_alloc::ThreadCache::kDefaultMultiplier / 2.);
  }
#endif  // BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)

  // Renderer processes are more performance-sensitive, increase thread cache
  // limits.
  if (process_type == switches::kRendererProcess &&
      base::FeatureList::IsEnabled(
          base::features::kPartitionAllocLargeThreadCacheSize)) {
    largest_cached_size_ = ::partition_alloc::kThreadCacheLargeSizeThreshold;

#if BUILDFLAG(IS_ANDROID)
    // Use appropriately lower amount for Android devices with 3GB or less.
    // Devices almost always report less physical memory than what they actually
    // have, so use 3.2GB (a threshold commonly uses throughout code) to avoid
    // accidentally catching devices advertised as 4GB.
    if (base::SysInfo::AmountOfTotalPhysicalMemory().InGiBF() < 3.2) {
      largest_cached_size_ = ::partition_alloc::kThreadCacheDefaultSizeThreshold;
    }
#endif  // BUILDFLAG(IS_ANDROID)

    ::partition_alloc::ThreadCache::SetLargestCachedSize(largest_cached_size_);
  }
#endif  // PA_CONFIG(THREAD_CACHE_SUPPORTED) &&
        // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)

#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  if (base::FeatureList::IsEnabled(
          base::features::kPartitionAllocAdaptiveMemoryReclaimInterval)) {
    // Push the back-off configuration into the reclaimer before it is
    // scheduled. The field trial params are base::TimeDelta while
    // PartitionAlloc uses its own internal::base::TimeDelta, so convert them
    // through microseconds.
    auto to_pa_delta = [](TimeDelta delta) {
      return ::partition_alloc::internal::base::Microseconds(
          delta.InMicroseconds());
    };
    ::partition_alloc::MemoryReclaimer::AdaptiveIntervalConfig config;
    config.enabled = true;
    config.min_interval = to_pa_delta(
        features::kPartitionAllocAdaptiveMemoryReclaimMinInterval.Get());
    config.max_interval = to_pa_delta(
        features::kPartitionAllocAdaptiveMemoryReclaimMaxInterval.Get());
    config.default_interval = to_pa_delta(
        features::kPartitionAllocAdaptiveMemoryReclaimDefaultInterval.Get());
    config.min_decommittable_bytes = static_cast<size_t>(std::max(
        0, features::kPartitionAllocAdaptiveMemoryReclaimMinDecommittableBytes
               .Get()));
    ::partition_alloc::MemoryReclaimer::Instance()->SetAdaptiveIntervalConfig(
        config);
  }
  base::allocator::StartMemoryReclaimer(
      base::SingleThreadTaskRunner::GetCurrentDefault());
#if PA_BUILDFLAG(HAS_64_BIT_POINTERS) && BUILDFLAG(IS_POSIX)
  if (base::FeatureList::IsEnabled(
          base::features::kPartitionAllocMemoryPressureMonitor)) {
    PartitionAllocMemoryPressureMonitor::Instance().Start(
        base::SingleThreadTaskRunner::GetCurrentDefault());
  }
#endif
#endif

  partition_alloc::PartitionRoot::SetSortActiveSlotSpansEnabled(
      base::FeatureList::IsEnabled(
          base::features::kPartitionAllocSortActiveSlotSpans));
}

void PartitionAllocSupport::OnForegrounded() {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  // Other changes are renderer-only, not this one.
  MemoryReclaimerSupport::Instance().SetForegrounded(true);

  {
    base::AutoLock scoped_lock(lock_);
    if (established_process_type_ != switches::kRendererProcess) {
      return;
    }
  }
#if PA_CONFIG(THREAD_CACHE_SUPPORTED)
  ::partition_alloc::ThreadCache::SetLargestCachedSize(largest_cached_size_);
#endif  // PA_CONFIG(THREAD_CACHE_SUPPORTED)
  if (features::ShouldAdjustPartitionAllocSizeWhenInForeground()) {
    int16_t size = static_cast<int16_t>(
        features::kPartitionAllocForegroundEmptySlotSpanRingSize.Get());
    for (size_t partition_index = 0;
         partition_index < allocator_shim::kNumPartitions; partition_index++) {
      allocator_shim::internal::PartitionAllocMalloc::Allocator(partition_index)
          ->AdjustSlotSpanRing(size,
                               kForegroundMaxEmptySlotSpansDirtyBytesShift);
    }
  }
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
}

void PartitionAllocSupport::OnBackgrounded() {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  // Other changes are renderer-only, not this one.
  MemoryReclaimerSupport::Instance().SetForegrounded(false);

  {
    base::AutoLock scoped_lock(lock_);
    if (established_process_type_ != switches::kRendererProcess) {
      return;
    }
  }
#if PA_CONFIG(THREAD_CACHE_SUPPORTED)
  // Performance matters less for background renderers, don't pay the memory
  // cost.
  ::partition_alloc::ThreadCache::SetLargestCachedSize(
      ::partition_alloc::kThreadCacheDefaultSizeThreshold);

  // In renderers, memory reclaim uses the "idle time" task runner to run
  // periodic reclaim. This does not always run when the renderer is idle, and
  // in particular after the renderer gets backgrounded. As a result, empty slot
  // spans are potentially never decommitted. To mitigate that, run a one-off
  // reclaim a few seconds later. Even if the renderer comes back to foreground
  // in the meantime, the worst case is a few more system calls.
  //
  // TODO(lizeb): Remove once/if the behavior of idle tasks changes.
  base::PostDelayedMemoryReductionTask(
      base::SingleThreadTaskRunner::GetCurrentDefault(), FROM_HERE,
      base::BindOnce(
          [] { ::partition_alloc::MemoryReclaimer::Instance()->ReclaimAll(); }),
      base::Seconds(10));

#endif  // PA_CONFIG(THREAD_CACHE_SUPPORTED)
  if (features::ShouldAdjustPartitionAllocSizeWhenInForeground()) {
    int16_t size = static_cast<int16_t>(
        features::kPartitionAllocBackgroundEmptySlotSpanRingSize.Get());
    for (size_t partition_index = 0;
         partition_index < allocator_shim::kNumPartitions; partition_index++) {
      allocator_shim::internal::PartitionAllocMalloc::Allocator(partition_index)
          ->AdjustSlotSpanRing(size,
                               kBackgroundMaxEmptySlotSpansDirtyBytesShift);
    }
  }
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
}

void PartitionAllocSupport::ReconfigureMiracleObjectForTesting(
    std::string_view process_type) {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  ConfigureMiracleObject(process_type, GetProcessTypeIdentifier());
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
}

void PartitionAllocSupport::ConfigureMiracleObject(
    std::string_view process_type,
    std::string_view process_type_identifier) {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  ReconfigureSchedulerLoopQuarantineBranch(
      SchedulerLoopQuarantineBranchType::kMain);

  const bool enable_pa_with_advanced_checks =
      ShouldEnablePartitionAllocWithAdvancedChecks(process_type);
  const MiracleObjectActivationConfig miracle_object_config =
      GetMiracleObjectActivationConfig(process_type_identifier);
  const bool has_lazy_miracle_object =
      enable_pa_with_advanced_checks && miracle_object_config.has_lazy_branch;
  const bool defer_advanced_checks =
      has_lazy_miracle_object && !miracle_object_config.has_eager_branch;

  deferred_advanced_checks_.store(defer_advanced_checks,
                                  std::memory_order_release);
  has_lazy_miracle_object_.store(has_lazy_miracle_object,
                                 std::memory_order_release);

  if (enable_pa_with_advanced_checks && !defer_advanced_checks) {
    allocator_shim::InstallPartitionAllocWithAdvancedChecks();
  }
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
}

void PartitionAllocSupport::ActivateMiracleObjectInternal() {
#if PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
  if (!has_lazy_miracle_object_.load(std::memory_order_acquire)) {
    return;
  }

  for (size_t partition_index = 0;
       partition_index < allocator_shim::kNumPartitions; ++partition_index) {
    allocator_shim::internal::PartitionAllocMalloc::Allocator(partition_index)
        ->ActivateSchedulerLoopQuarantineForCurrentThread();
  }

  if (deferred_advanced_checks_.load(std::memory_order_acquire)) {
    base::AutoLock scoped_lock(lock_);
    if (deferred_advanced_checks_.load(std::memory_order_relaxed)) {
      allocator_shim::InstallPartitionAllocWithAdvancedChecks();
      deferred_advanced_checks_.store(false, std::memory_order_release);
    }
  }
#endif  // PA_BUILDFLAG(USE_PARTITION_ALLOC_AS_MALLOC)
}

#if PA_BUILDFLAG(ENABLE_DANGLING_RAW_PTR_CHECKS)
std::string PartitionAllocSupport::ExtractDanglingPtrSignatureForTests(
    std::string_view stacktrace) {
  return ExtractDanglingPtrSignature(stacktrace);
}
#endif

#if PA_BUILDFLAG(HAS_64_BIT_POINTERS)
// static
void PartitionAllocSupport::SetAsyncSafeMemoryPressureNotification(
    AsyncSafeMemoryPressureNotification notification) {
  ::partition_alloc::internal::AddressPoolManager::GetInstance()
      .SetAsyncSafeMemoryPressureNotification(notification);
}

// static
PartitionAllocSupport::MemoryPressureLevel
PartitionAllocSupport::GetMemoryPressureLevel() {
  if (::partition_alloc::internal::AddressPoolManager::GetInstance()
          .IsAlmostFull()) {
    return MemoryPressureLevel::kCriticalPressure;
  }
  return MemoryPressureLevel::kNoPressure;
}
#endif  // PA_BUILDFLAG(HAS_64_BIT_POINTERS)

#if PA_BUILDFLAG(HAS_64_BIT_POINTERS) && BUILDFLAG(IS_POSIX)
namespace {
std::atomic<int> g_pipe_write_fd{-1};
}  // namespace

struct PartitionAllocMemoryPressureMonitor::WatcherState {
  WatcherState(base::ScopedFD read_fd, base::ScopedFD write_fd)
      : read_fd(std::move(read_fd)), write_fd(std::move(write_fd)) {}
  ~WatcherState() = default;

  base::ScopedFD read_fd;
  base::ScopedFD write_fd;
  std::unique_ptr<base::FileDescriptorWatcher::Controller> controller;
};

// static
PartitionAllocMemoryPressureMonitor&
PartitionAllocMemoryPressureMonitor::Instance() {
  static base::NoDestructor<PartitionAllocMemoryPressureMonitor> instance;
  return *instance;
}

PartitionAllocMemoryPressureMonitor::PartitionAllocMemoryPressureMonitor() =
    default;

PartitionAllocMemoryPressureMonitor::~PartitionAllocMemoryPressureMonitor() =
    default;

// static
void PartitionAllocMemoryPressureMonitor::OnPartitionAllocPressureFromMalloc() {
  int fd = g_pipe_write_fd.load(std::memory_order_acquire);
  if (fd < 0) {
    return;
  }
  const int saved_errno = errno;
  char byte = 1;
  HANDLE_EINTR(write(fd, &byte, sizeof(byte)));
  errno = saved_errno;
}

void PartitionAllocMemoryPressureMonitor::Start(
    scoped_refptr<SingleThreadTaskRunner> main_thread_task_runner) {
  CHECK(!watcher_state_);

  int fds[2];
  if (!base::CreateLocalNonBlockingPipe(fds)) {
    return;
  }
  watcher_state_ = std::make_unique<WatcherState>(base::ScopedFD(fds[0]),
                                                  base::ScopedFD(fds[1]));
  g_pipe_write_fd.store(watcher_state_->write_fd.get(),
                        std::memory_order_release);

  watcher_task_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
      {base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN});
  WatcherState* raw_state = watcher_state_.get();
  watcher_task_runner_->PostTask(
      FROM_HERE,
      base::BindOnce(
          &PartitionAllocMemoryPressureMonitor::StartWatchingOnThreadPool,
          raw_state, std::move(main_thread_task_runner),
          weak_factory_.GetWeakPtr()));

  PartitionAllocSupport::SetAsyncSafeMemoryPressureNotification(
      &OnPartitionAllocPressureFromMalloc);
  if (PartitionAllocSupport::GetMemoryPressureLevel() ==
      PartitionAllocSupport::MemoryPressureLevel::kCriticalPressure) {
    OnPartitionAllocPressureFromMalloc();
  }
}

void PartitionAllocMemoryPressureMonitor::ResetForTesting() {
  PartitionAllocSupport::SetAsyncSafeMemoryPressureNotification(nullptr);
  g_pipe_write_fd.store(-1, std::memory_order_release);
  weak_factory_.InvalidateWeakPtrs();
  last_notified_level_ =
      PartitionAllocSupport::MemoryPressureLevel::kNoPressure;

  if (watcher_task_runner_ && watcher_state_) {
    watcher_task_runner_->DeleteSoon(FROM_HERE, std::move(watcher_state_));
  } else {
    watcher_state_.reset();
  }
  watcher_task_runner_.reset();
}

void PartitionAllocMemoryPressureMonitor::
    MaybeNotifyMemoryPressureOnMainThread() {
  const auto level = PartitionAllocSupport::GetMemoryPressureLevel();
  if (level == last_notified_level_) {
    return;
  }
  last_notified_level_ = level;
  if (level == PartitionAllocSupport::MemoryPressureLevel::kCriticalPressure) {
    base::SetMemoryPressureLevel(base::MEMORY_PRESSURE_LEVEL_CRITICAL);
  } else {
    // This is not necessarily the right thing to do, since memory pressure may
    // exist otherwise.
    base::SetMemoryPressureLevel(base::MEMORY_PRESSURE_LEVEL_NONE);
  }
}

// static
void PartitionAllocMemoryPressureMonitor::StartWatchingOnThreadPool(
    WatcherState* state,
    scoped_refptr<SingleThreadTaskRunner> main_thread_task_runner,
    base::WeakPtr<PartitionAllocMemoryPressureMonitor> weak_this) {
  int read_fd = state->read_fd.get();
  state->controller = base::FileDescriptorWatcher::WatchReadable(
      read_fd,
      base::BindRepeating(&PartitionAllocMemoryPressureMonitor::OnPipeReadable,
                          read_fd, std::move(main_thread_task_runner),
                          std::move(weak_this)));
}

// static
void PartitionAllocMemoryPressureMonitor::OnPipeReadable(
    int read_fd,
    scoped_refptr<SingleThreadTaskRunner> main_thread_task_runner,
    base::WeakPtr<PartitionAllocMemoryPressureMonitor> weak_this) {
  char buffer[16];
  ssize_t total_read = 0;
  while (true) {
    ssize_t bytes_read = HANDLE_EINTR(read(read_fd, buffer, sizeof(buffer)));
    if (bytes_read > 0) {
      total_read += bytes_read;
    } else {
      break;
    }
  }
  if (total_read <= 0) {
    return;
  }

  if (main_thread_task_runner) {
    main_thread_task_runner->PostTask(
        FROM_HERE, base::BindOnce(&PartitionAllocMemoryPressureMonitor::
                                      MaybeNotifyMemoryPressureOnMainThread,
                                  weak_this));
  }
}
#endif  // PA_BUILDFLAG(HAS_64_BIT_POINTERS) && BUILDFLAG(IS_POSIX)

// The function here is called right before crashing with
// `DoubleFreeOrCorruptionDetected()`. We provide an address for the slot start
// to the function, and it may use that for debugging purpose.
void SetDoubleFreeOrCorruptionDetectedFn(void (*fn)(uintptr_t)) {
#if PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
  partition_alloc::internal::InSlotMetadata::SetCorruptionDetectedFn(fn);
#endif  // PA_BUILDFLAG(ENABLE_BACKUP_REF_PTR_SUPPORT)
}

}  // namespace base::allocator
