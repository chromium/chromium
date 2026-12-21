// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/threading/platform_thread.h"

#include <errno.h>
#include <pthread.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <iterator>
#include <optional>
#include <vector>

#include "base/android/android_info.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/containers/span.h"
#include "base/feature_list.h"
#include "base/logging.h"
#include "base/metrics/field_trial_params.h"
#include "base/system/sys_info.h"
#include "base/threading/platform_thread_internal_posix.h"
#include "base/threading/thread_id_name_manager.h"
#include "base/trace_event/trace_event.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "base/tasks_jni/ThreadUtils_jni.h"

namespace base {

// Allows fine-grained control of thread priorities on Android.
// Enable with e.g.
// --enable-features=AndroidThreadPriority:presentation/-8/default/-1
BASE_FEATURE(kAndroidThreadPriority, base::FEATURE_DISABLED_BY_DEFAULT);
constexpr FeatureParam<int> kBackgroundThreadPriority{&kAndroidThreadPriority,
                                                      "background", 10};
constexpr FeatureParam<int> kUtilityThreadPriority{&kAndroidThreadPriority,
                                                   "utility", 1};
constexpr FeatureParam<int> kDefaultThreadPriority{&kAndroidThreadPriority,
                                                   "default", 0};
constexpr FeatureParam<int> kPresentationThreadPriority{&kAndroidThreadPriority,
                                                        "presentation", -4};
constexpr FeatureParam<int> kInteractiveThreadPriority{&kAndroidThreadPriority,
                                                       "interactive", -4};
constexpr FeatureParam<bool> kObeySocRestrictions{
    &kAndroidThreadPriority, "obey_soc_restrictions", true};
// kRealtimeAudio cannot be configured on the command line and should be the
// effective maximum.

// When enabled, do not run threads with a less important ThreadType than
// kDisplayCritical on the big core cluster, for configurations with at least 3
// clusters. This is based on observations that this cluster is both
// power-hungry and contended.
BASE_FEATURE(kRestrictBigCoreThreadAffinity, base::FEATURE_DISABLED_BY_DEFAULT);

namespace {

constexpr int kRealtimeAudioNice = -16;
// ADPF-equipped Google Pixels can suffer input jank if the presentation nice
// value is lowered below -4.
constexpr int kGoogleSocMinPresentationNice = -4;

// Use atomics to access FeatureList values when setting up a thread, since
// there are cases when FeatureList initialization is not synchronized with
// PlatformThread creation (including ScopedFeatureList in tests).
constinit std::atomic<int> g_background_nice{
    kBackgroundThreadPriority.default_value};
constinit std::atomic<int> g_utility_nice{kUtilityThreadPriority.default_value};
constinit std::atomic<int> g_default_nice{kDefaultThreadPriority.default_value};
constinit std::atomic<int> g_presentation_nice{
    kPresentationThreadPriority.default_value};
constinit std::atomic<int> g_audio_processing_nice{
    kInteractiveThreadPriority.default_value};
constinit std::atomic<bool> g_restrict_big_core_thread_affinity{false};

std::vector<uint64_t>* g_max_frequency_per_processor_override = nullptr;

// Set once `CoreAffinityPolicy::kMidAndBigCores` is requested in this process.
// From then on, `internal::ResetInheritedCoreAffinityPolicy()` resets the
// affinity of new threads that inherit a mask restricted to `kMidAndBigCores`.
constinit std::atomic<bool> g_mid_and_big_cores_requested{false};

struct SetAffinityMask {
  // Only set when the current CPU configuration is eligible for the requested
  // `CoreAffinityPolicy`.
  std::optional<cpu_set_t> mask;
  size_t count = 0;
  int allowed_count = 0;
};

// Get the CPU affinity mask for `policy`, given the maximum frequency of all
// cores, for configurations with at least 3 clusters.
//
// Returns a value where `mask.mask` is not set if the device is not eligible,
// that is it does not have at least 3 different CPU types, or `policy` excludes
// the little core cluster and fewer than 4 cores remain.
SetAffinityMask GetAffinityMask(const std::vector<uint64_t>& max_frequencies,
                                CoreAffinityPolicy policy) {
  if (max_frequencies.empty()) {
    return {};
  }

  auto sorted = max_frequencies;
  std::sort(sorted.begin(), sorted.end());
  uint64_t min_frequency = sorted[0];
  uint64_t max_frequency = sorted[sorted.size() - 1];
  auto last = std::unique(sorted.begin(), sorted.end());
  ssize_t distinct_count = std::distance(sorted.begin(), last);

  // Don't want to move entirely from big cores on big.LITTLE, only on
  // little-mid-big designs.
  if (distinct_count < 3) {
    return {};
  }

  auto is_allowed = [&](uint64_t frequency) {
    switch (policy) {
      case CoreAffinityPolicy::kLittleAndMidCores:
        return frequency < max_frequency;
      case CoreAffinityPolicy::kAllCores:
        return true;
      case CoreAffinityPolicy::kMidAndBigCores:
        return frequency > min_frequency;
    }
  };

  int allowed_cpus_count = 0;
  cpu_set_t cpu_set;
  // SAFETY: Here and below, these are macros that we don't control, and hence
  // we cannot safely replace. However, CPU_ZERO() is safe, and CPU_SET() has a
  // check internally to not overflow the bitset, which we repeat in the loop to
  // be clearer.
  UNSAFE_BUFFERS(CPU_ZERO(&cpu_set));
  for (size_t i = 0; i < max_frequencies.size(); i++) {
    if (i < CPU_SETSIZE) {
      if (is_allowed(max_frequencies[i])) {
        allowed_cpus_count++;
        UNSAFE_BUFFERS(CPU_SET(i, &cpu_set));
      }
    }
  }

  // A thread that cannot use the little core cluster competes for the other
  // cores with the threads that the system places there, which are typically
  // the most latency-sensitive ones. Only allow this when enough cores remain.
  if (policy == CoreAffinityPolicy::kMidAndBigCores && allowed_cpus_count < 4) {
    return {};
  }

  return {cpu_set, max_frequencies.size(), allowed_cpus_count};
}

// Returns the result of `GetAffinityMask()` for `policy` on this device. It is
// computed once per policy, unless a testing override is defined.
SetAffinityMask GetCachedAffinityMask(CoreAffinityPolicy policy) {
  if (g_max_frequency_per_processor_override) {
    return GetAffinityMask(*g_max_frequency_per_processor_override, policy);
  }
  switch (policy) {
    case CoreAffinityPolicy::kLittleAndMidCores: {
      static const SetAffinityMask mask =
          GetAffinityMask(SysInfo::MaxFrequencyPerProcessor(), policy);
      return mask;
    }
    case CoreAffinityPolicy::kAllCores: {
      static const SetAffinityMask mask =
          GetAffinityMask(SysInfo::MaxFrequencyPerProcessor(), policy);
      return mask;
    }
    case CoreAffinityPolicy::kMidAndBigCores: {
      static const SetAffinityMask mask =
          GetAffinityMask(SysInfo::MaxFrequencyPerProcessor(), policy);
      return mask;
    }
  }
}

bool ApplyCoreAffinityPolicy(PlatformThreadId thread_id,
                             CoreAffinityPolicy policy) {
  SetAffinityMask mask = GetCachedAffinityMask(policy);

  if (!mask.mask) {
    return false;
  }

  if (policy == CoreAffinityPolicy::kMidAndBigCores) {
    // Set before the affinity changes, as the thread can create other threads
    // right after that.
    g_mid_and_big_cores_requested.store(true, std::memory_order_relaxed);
  }

  TRACE_EVENT("base", "SetAffinity", "count", mask.count, "allowed",
              mask.allowed_count);
  // If the call fails, it's not a correctness issue.
  int retval =
      sched_setaffinity(thread_id.raw(), sizeof(*mask.mask), &*mask.mask);
  DPCHECK(!retval || internal::IsExpectedSetAffinityError(errno, policy));
  return !retval;
}

// Returns true if `cpuset` allows at least one CPU and every allowed CPU is
// present in `allowed_mask`.
bool AreAllAllowedCpusInMask(const cpu_set_t& cpuset,
                             const cpu_set_t& allowed_mask) {
  const auto current_bytes = byte_span_from_ref(cpuset);
  const auto allowed_bytes = byte_span_from_ref(allowed_mask);
  bool has_allowed_cpu = false;
  for (size_t i = 0; i < current_bytes.size(); ++i) {
    const uint8_t cpus_outside_mask = current_bytes[i] & ~allowed_bytes[i];
    if (cpus_outside_mask != 0) {
      // `cpuset` allows a CPU outside of `allowed_mask`.
      return false;
    }
    has_allowed_cpu |= current_bytes[i] != 0;
  }
  // Every CPU in `cpuset` is in `allowed_mask`; return true unless `cpuset` is
  // empty.
  return has_allowed_cpu;
}

}  // namespace

void SetMaxFrequencyPerProcessorOverrideForTesting(
    std::vector<uint64_t>* value) {
  g_max_frequency_per_processor_override = value;
}

bool IsEligibleForBigCoreAffinityChange() {
  return GetCachedAffinityMask(CoreAffinityPolicy::kLittleAndMidCores)
      .mask.has_value();
}

void SetCanRunOnBigCore(PlatformThreadId thread_id, bool can_run) {
  TRACE_EVENT("base", __PRETTY_FUNCTION__, "thread_id", thread_id, "can_run",
              can_run);
  ApplyCoreAffinityPolicy(thread_id,
                          can_run ? CoreAffinityPolicy::kAllCores
                                  : CoreAffinityPolicy::kLittleAndMidCores);
}

bool IsEligibleForCoreAffinityPolicy(CoreAffinityPolicy policy) {
  return GetCachedAffinityMask(policy).mask.has_value();
}

bool SetThreadCoreAffinityPolicy(PlatformThreadId thread_id,
                                 CoreAffinityPolicy policy) {
  // `SetCurrentThreadTypeImpl()` calls `SetCanRunOnBigCore()` when
  // `kRestrictBigCoreThreadAffinity` is enabled, which writes the same thread
  // affinity mask and would silently overwrite this policy (and vice versa).
  CHECK(!g_restrict_big_core_thread_affinity.load(std::memory_order_relaxed));
  TRACE_EVENT("base", __PRETTY_FUNCTION__, "thread_id", thread_id, "policy",
              static_cast<int>(policy));
  return ApplyCoreAffinityPolicy(thread_id, policy);
}

namespace internal {

// - kRealtimeAudio corresponds to Android's PRIORITY_AUDIO = -16 value.
// - kPresentation corresponds to Android's PRIORITY_DISPLAY = -4 value.
// - kUtility corresponds to Android's THREAD_PRIORITY_LESS_FAVORABLE = 1 value.
// - kBackground corresponds to Android's PRIORITY_BACKGROUND = 10
//   value. Contrary to the matching Java APi in Android <13, this does not
//   restrict the thread to (subset of) little cores.
const ThreadTypeToNiceValuePairForTest kThreadTypeToNiceValueMapForTest[7] = {
    {ThreadType::kRealtimeAudio, -16}, {ThreadType::kPresentation, -4},
    {ThreadType::kDefault, 0},         {ThreadType::kUtility, 1},
    {ThreadType::kBackground, 10},
};

// Returns the cached nice value for `thread_type`. Before InitializeFeatures()
// runs or when kAndroidThreadPriority is disabled, the defaults are:
//    - kBackground: Android's PRIORITY_BACKGROUND = 10.
//    - kUtility: Android's THREAD_PRIORITY_LESS_FAVORABLE = 1.
//    - kDefault: 0.
//    - kPresentation and kAudioProcessing: Android's PRIORITY_DISPLAY = -4.
//    - kRealtimeAudio: Android's PRIORITY_AUDIO = -16.
int ThreadTypeToNiceValue(const ThreadType thread_type) {
  switch (thread_type) {
    case ThreadType::kBackground:
      return g_background_nice.load(std::memory_order_relaxed);
    case ThreadType::kUtility:
      return g_utility_nice.load(std::memory_order_relaxed);
    case ThreadType::kDefault:
      return g_default_nice.load(std::memory_order_relaxed);
    case ThreadType::kPresentation:
      return g_presentation_nice.load(std::memory_order_relaxed);
    case ThreadType::kAudioProcessing:
      return g_audio_processing_nice.load(std::memory_order_relaxed);
    case ThreadType::kRealtimeAudio:
      return kRealtimeAudioNice;
  }
}

bool CanSetThreadTypeToRealtimeAudio() {
  return true;
}

void SetCurrentThreadTypeImpl(ThreadType thread_type,
                              MessagePumpType pump_type_hint) {
  // We set the Audio priority through JNI as the Java setThreadPriority will
  // put it into a preferable cgroup, whereas the "normal" C++ call wouldn't.
  // However, with
  // https://android-review.googlesource.com/c/platform/system/core/+/1975808
  // this becomes obsolete and we can avoid this starting in API level 33.
  if (thread_type == ThreadType::kRealtimeAudio &&
      base::android::android_info::sdk_int() <
          base::android::android_info::SDK_VERSION_T) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    Java_ThreadUtils_setThreadPriorityAudio(env,
                                            PlatformThread::CurrentId().raw());
  } else if (thread_type == ThreadType::kPresentation &&
             pump_type_hint == MessagePumpType::UI &&
             GetCurrentThreadNiceValue() <=
                 ThreadTypeToNiceValue(ThreadType::kPresentation)) {
    // Recent versions of Android (O+) up the priority of the UI thread
    // automatically.
  } else {
    SetThreadNiceFromType(PlatformThread::CurrentId(), thread_type);
  }

  if (g_restrict_big_core_thread_affinity.load(std::memory_order_relaxed)) {
    SetCanRunOnBigCore(PlatformThread::CurrentId(),
                       thread_type >= ThreadType::kPresentation);
  }
}

bool IsExpectedSetAffinityError(int error, CoreAffinityPolicy policy) {
  // EPERM can occur even in unsandboxed processes when Android power-management
  // policies temporarily block `sched_setaffinity()` (for example during app
  // launch). Android seccomp sandbox coverage for `sched_setaffinity()` is
  // verified separately by `BaselinePolicyAndroid` tests.
  //
  // EINVAL is expected with `kMidAndBigCores`: the mask may not contain any CPU
  // that the thread can currently use, for instance while the process is in a
  // cpuset limited to the little core cluster. The affinity is then left
  // unchanged, and the caller can try again later.
  return error == EPERM ||
         (error == EINVAL && policy == CoreAffinityPolicy::kMidAndBigCores);
}

void ResetInheritedCoreAffinityPolicy() {
  if (!g_mid_and_big_cores_requested.load(std::memory_order_relaxed)) {
    return;
  }

  const SetAffinityMask mid_and_big_mask =
      GetCachedAffinityMask(CoreAffinityPolicy::kMidAndBigCores);
  if (!mid_and_big_mask.mask) {
    return;
  }

  cpu_set_t current_cpuset{};
  if (sched_getaffinity(0, sizeof(current_cpuset), &current_cpuset) != 0) {
    return;
  }

  // Only reset when every CPU allowed to this thread belongs to
  // `kMidAndBigCores`, keeping inherited `kLittleAndMidCores` and `kAllCores`
  // affinity untouched while avoiding an extra `sched_setaffinity()` syscall.
  // TODO(crbug.com/587132733): Always reset the affinity mask when any thread
  // affinity policy has been set in the process.
  if (AreAllAllowedCpusInMask(current_cpuset, *mid_and_big_mask.mask)) {
    ApplyCoreAffinityPolicy(PlatformThread::CurrentId(),
                            CoreAffinityPolicy::kAllCores);
  }
}

std::optional<ThreadType> GetCurrentEffectiveThreadTypeForPlatformForTest() {
  JNIEnv* env = jni_zero::AttachCurrentThread();
  if (Java_ThreadUtils_isThreadPriorityAudio(
          env, PlatformThread::CurrentId().raw())) {
    return std::make_optional(ThreadType::kRealtimeAudio);
  }
  return std::nullopt;
}

PlatformPriorityOverride SetThreadTypeOverride(
    PlatformThreadHandle thread_handle,
    ThreadType thread_type) {
  PlatformThreadId thread_id(
      pthread_gettid_np(thread_handle.platform_handle()));
  if (GetThreadNiceValue(thread_id) <= ThreadTypeToNiceValue(thread_type)) {
    return false;
  }
  return SetThreadNiceFromType(thread_id, thread_type);
}

void RemoveThreadTypeOverride(
    PlatformThreadHandle thread_handle,
    const PlatformPriorityOverride& priority_override_handle,
    ThreadType initial_thread_type) {
  if (!priority_override_handle) {
    return;
  }

  PlatformThreadId thread_id(
      pthread_gettid_np(thread_handle.platform_handle()));
  SetThreadNiceFromType(thread_id, initial_thread_type);
}

}  // namespace internal

void PlatformThreadBase::SetName(const std::string& name) {
  SetNameCommon(name);

  // Like linux, on android we can get the thread names to show up in the
  // debugger by setting the process name for the LWP.
  // We don't want to do this for the main thread because that would rename
  // the process, causing tools like killall to stop working.
  if (PlatformThread::CurrentId().raw() == getpid()) {
    return;
  }

  // Set the name for the LWP (which gets truncated to 15 characters).
  int err = prctl(PR_SET_NAME, name.c_str());
  if (err < 0 && errno != EPERM) {
    DPLOG(ERROR) << "prctl(PR_SET_NAME)";
  }
}

// static
void PlatformThreadAndroid::InitializeFeatures() {
  int background = kBackgroundThreadPriority.default_value;
  int utility = kUtilityThreadPriority.default_value;
  int default_prio = kDefaultThreadPriority.default_value;
  int presentation = kPresentationThreadPriority.default_value;
  int audio_processing = kInteractiveThreadPriority.default_value;
  if (FeatureList::IsEnabled(kAndroidThreadPriority)) {
    background = kBackgroundThreadPriority.Get();
    utility = kUtilityThreadPriority.Get();
    default_prio = kDefaultThreadPriority.Get();
    static const bool is_google_soc = SysInfo::SocManufacturer() == "Google";
    presentation = kPresentationThreadPriority.Get();
    if (is_google_soc && kObeySocRestrictions.Get()) {
      presentation = std::max(kGoogleSocMinPresentationNice, presentation);
    }
    audio_processing = kInteractiveThreadPriority.Get();

    // Establish weak partial ordering from high to low.
    DCHECK_LE(utility, background);
    DCHECK_LE(default_prio, utility);
    DCHECK_LE(presentation, default_prio);
    DCHECK_LE(audio_processing, presentation);
    // Check that -16 is the highest priority in the system.
    DCHECK_LT(kRealtimeAudioNice, audio_processing);
  }
  g_background_nice.store(background, std::memory_order_relaxed);
  g_utility_nice.store(utility, std::memory_order_relaxed);
  g_default_nice.store(default_prio, std::memory_order_relaxed);
  g_presentation_nice.store(presentation, std::memory_order_relaxed);
  g_audio_processing_nice.store(audio_processing, std::memory_order_relaxed);

  // Only query `kRestrictBigCoreThreadAffinity` on eligible devices so
  // ineligible devices are not included in the experiment.
  g_restrict_big_core_thread_affinity.store(
      IsEligibleForBigCoreAffinityChange() &&
          FeatureList::IsEnabled(kRestrictBigCoreThreadAffinity),
      std::memory_order_relaxed);
}

void InitThreading() {}

void TerminateOnThread() {
  jni_zero::DetachCurrentThread();
}

size_t GetDefaultThreadStackSize(const pthread_attr_t& attributes) {
#if !defined(ADDRESS_SANITIZER)
  return 0;
#else
  // AddressSanitizer bloats the stack approximately 2x. Default stack size of
  // 1Mb is not enough for some tests (see http://crbug.com/263749 for example).
  return 2 * (1 << 20);  // 2Mb
#endif
}

}  // namespace base

DEFINE_JNI(ThreadUtils)
