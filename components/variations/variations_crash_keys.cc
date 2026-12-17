// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/variations/variations_crash_keys.h"

#include <set>
#include <string>
#include <utility>

#include "base/check.h"
#include "base/command_line.h"
#include "base/debug/leak_annotations.h"
#include "base/functional/bind.h"
#include "base/metrics/field_trial_list_including_low_anonymity.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/runtime_field_trial_overrides.h"
#include "base/sequence_checker.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/stringprintf.h"
#include "base/task/sequenced_task_runner.h"
#include "build/buildflag.h"
#include "components/crash/core/common/crash_key.h"
#include "components/variations/active_field_trials.h"
#include "components/variations/buildflags.h"
#include "components/variations/hashing.h"
#include "components/variations/synthetic_trials.h"
#include "components/variations/variations_switches.h"

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
#include "base/task/cancelable_task_tracker.h"
#include "base/task/thread_pool.h"
#endif

#if BUILDFLAG(IS_ANDROID)
#include "components/variations/variations_crash_keys_android.h"
#endif

#if BUILDFLAG(IS_CHROMEOS)
#include "components/variations/variations_crash_keys_chromeos.h"
#endif

namespace variations {

namespace {

// Size of the "variations" crash key (kExperimentListKey) in bytes.
// 1024*7 bytes should be able to hold about 398 entries, given each entry is
// 18 bytes long (due to being of the form "8e7abfb0-c16397b7,"). Cast builds
// use a larger key, since Cast creates a field trial for every server-side
// feature.
// Note: `kVariationsKeySize` uses plural "Variations", whereas the histogram
// name (`Variations.Limits.VariationKeySize.Default`) and
// `kVariationKeySizeHistogram` use singular "Variation".
#if BUILDFLAG(LARGE_VARIATION_KEY_SIZE)
constexpr size_t kVariationsKeySize = 1024 * 8;
#else
constexpr size_t kVariationsKeySize = 1024 * 7;
#endif
constexpr char kVariationKeySizeHistogram[] =
    "Variations.Limits.VariationKeySize.Default";
constexpr size_t kVariationsKeySizeNumBuckets = 16;

// Crash key reporting the number of experiments. 8 is the size of the crash key
// in bytes, which is used to hold an int as a string.
crash_reporter::CrashKeyString<8> g_num_variations_crash_key(
    kNumExperimentsKey);

// Crash key reporting the variations state.
crash_reporter::CrashKeyString<kVariationsKeySize> g_variations_crash_key(
    kExperimentListKey);

crash_reporter::CrashKeyString<64> g_variations_seed_version_crash_key(
    kVariationsSeedVersionKey);

// Crash key reporting the full history of runtime field trial overrides. Each
// override is at most 36 bytes (e.g. "FFFFFFFF-FFFFFFFF-FFFFFFFF-FFFFFFFF,"),
// so this can hold about 1024/36 ~= 28 overrides (we don't expect a large
// number of overrides).
constexpr size_t kRuntimeFieldTrialOverridesKeySize = 1024;
crash_reporter::CrashKeyString<kRuntimeFieldTrialOverridesKeySize>
    g_variations_runtime_field_trial_overrides_crash_key(
        kRuntimeFieldTrialOverridesKey);

// Crash key reporting the total number of runtime overrides. 8 is the size of
// the crash key in bytes, which is used to hold an int as a string. Useful
// for determining if the override crash key was truncated.
crash_reporter::CrashKeyString<8> g_num_runtime_field_trial_overrides_crash_key(
    kNumRuntimeFieldTrialOverridesKey);

// Truncates a crash key string down to the specified size, leaving no partial
// entries.
void TruncateToSize(std::string* list_string, size_t max_size) {
  if (list_string->size() > max_size) {
    // If size exceeded, truncate to the last full entry.
    size_t comma_index = list_string->rfind(',', max_size - 1);
    list_string->resize(comma_index + 1);
  }
}

}  // namespace

class VariationsCrashKeys final
    : public base::FieldTrialList::Observer,
      public base::RuntimeFieldTrialOverrides::Observer {
 public:
  explicit VariationsCrashKeys(ProcessType process_type);

  VariationsCrashKeys(const VariationsCrashKeys&) = delete;
  VariationsCrashKeys& operator=(const VariationsCrashKeys&) = delete;

  ~VariationsCrashKeys() override;

  // base::FieldTrialList::Observer:
  void OnFieldTrialGroupFinalized(const base::FieldTrial& trial,
                                  const std::string& group_name) override;

  // base::RuntimeFieldTrialOverrides::Observer:
  void OnRuntimeFieldTrialOverride(
      const base::RuntimeFieldTrialInfo& override_info,
      std::string_view previous_override_trial_name) override;
  void OnRuntimeFieldTrialOverrideActivated(
      const base::RuntimeFieldTrialInfo& override_info) override;
  void OnRuntimeFieldTrialOverridesApplied() override;

  // Notifies the object that the list of synthetic field trial groups has
  // changed. Note: This matches the SyntheticTrialObserver interface, but this
  // object isn't a direct observer, so doesn't implement it.
  void OnSyntheticTrialsChanged(const std::vector<SyntheticTrialGroup>& groups);

  // Gets the list of experiments and number of experiments in the format we
  // want to place it in the crash keys.
  ExperimentListInfo GetExperimentListInfo();

  // Returns whether this instance was initialized for the browser or a child
  // process. Used by RecreateCrashKeys() to preserve the process type.
  ProcessType process_type() const { return process_type_; }

 private:
  // Populates `active_trials_` with all the currently active trials.
  void InitializeWithActiveTrials();

  // Adds an entry for the specified field trial to internal state, without
  // updating crash keys. Returns true if it was successfully added. Returns
  // false otherwise (i.e., the trial was already added previously).
  bool AppendFieldTrial(const std::string& trial_name,
                        const std::string& group_name,
                        bool is_overridden);

  // Updates crash keys based on internal state.
  void UpdateCrashKeys();

  void OnFieldTrialGroupFinalizedOnUIThread(const std::string& trial_name,
                                            const std::string& group_name,
                                            bool is_overridden);

  void AppendFieldTrialAndUpdateCrashKeys(const std::string& trial_name,
                                          const std::string& group_name,
                                          bool is_overridden);

  // List of active trials, used to prevent duplicates from being appended to
  // |variations_string_|.
  std::set<std::string> active_trials_;

  // Task runner corresponding to the UI thread, used to reschedule synchronous
  // observer calls that happen on a different thread.
  scoped_refptr<base::SequencedTaskRunner> ui_thread_task_runner_;

  // Whether this instance was initialized in the browser process or a child
  // process.
  const ProcessType process_type_;

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
  // Task runner corresponding to a background thread, used for tasks that may
  // block. Null in child processes.
  scoped_refptr<base::SequencedTaskRunner> background_thread_task_runner_;

  // A task tracker that allows us to cancel any tasks that have been posted
  // but have not started to run.
  base::CancelableTaskTracker cancelable_task_tracker_;
#endif  // IS_CHROMEOS || IS_ANDROID

  // A serialized string containing the variations state.
  std::string variations_string_;

  // A serialized string containing the synthetic trials state.
  std::string synthetic_trials_string_;

  // Number of entries in |synthetic_trials_string_|.
  size_t num_synthetic_trials_ = 0;

  // A serialized string containing the whole history of runtime field trial
  // overrides.
  std::string runtime_field_trial_overrides_string_;

  // Total number of runtime field trial overrides.
  size_t num_total_runtime_field_trial_overrides_ = 0;

  // Whether the crash keys have been initialized.
  bool initialized_ = false;

  // Set when a runtime override mutation or activation runs inside an override
  // batch so interleaved regular and synthetic trial updates defer publishing
  // until `OnRuntimeFieldTrialOverridesApplied()` rebuilds once.
  bool batch_update_pending_ = false;

  SEQUENCE_CHECKER(sequence_checker_);
};

VariationsCrashKeys::VariationsCrashKeys(ProcessType process_type)
    : process_type_(process_type) {
  // Set |ui_thread_task_runner_| *before* observering field trials. Otherwise,
  // it would be possible for a field trial to be activated on a different
  // thread, calling OnFieldTrialGroupFinalized(), and accessing
  // |ui_thread_task_runner_| before it is set.
  ui_thread_task_runner_ = base::SequencedTaskRunner::GetCurrentDefault();

#if BUILDFLAG(IS_CHROMEOS) || BUILDFLAG(IS_ANDROID)
  if (process_type_ == ProcessType::kBrowser) {
    // Set |background_thread_task_runner_| before observering field trials for
    // the same reason mentioned above.
    background_thread_task_runner_ =
        base::ThreadPool::CreateSequencedTaskRunner(
            {base::TaskPriority::BEST_EFFORT, base::MayBlock()});
  }
#endif  // IS_CHROMEOS || IS_ANDROID

  // Observe field trials before filling the crash key with the currently
  // active field trials. Otherwise, there could be a race condition where a
  // trial is activated on a different thread before we started observing.
  // Similarly, it is possible a trial is added twice if it is activated on
  // a different thread after starting to observe, but before the call to
  // GetActiveFieldTrialGroups() below. However, this is addressed with the use
  // of |active_trials_|.
  // TODO(crbug.com/40266142): This would not be necessary to do assuming this
  // is called while Chrome is still in single-threaded mode. While this is true
  // for the browser process, child processes call this relatively late (and
  // possibly other platforms as well). Remove |active_trials_| when this is
  // fixed.
  base::FieldTrialListIncludingLowAnonymity::AddObserver(this);
  InitializeWithActiveTrials();

  base::RuntimeFieldTrialOverrides::GetInstance()->AddObserver(this);
  for (const auto& [override_trial_name, override_info] :
       base::RuntimeFieldTrialOverrides::GetInstance()->GetRuntimeOverrides()) {
    OnRuntimeFieldTrialOverride(*override_info,
                                /*previous_override_trial_name=*/"");
  }

  UpdateCrashKeys();
  initialized_ = true;
}

VariationsCrashKeys::~VariationsCrashKeys() {
  base::RuntimeFieldTrialOverrides::GetInstance()->RemoveObserver(this);
  base::FieldTrialListIncludingLowAnonymity::RemoveObserver(this);
  g_num_variations_crash_key.Clear();
  g_variations_crash_key.Clear();
  g_variations_seed_version_crash_key.Clear();
  g_variations_runtime_field_trial_overrides_crash_key.Clear();
  g_num_runtime_field_trial_overrides_crash_key.Clear();
}

void VariationsCrashKeys::OnFieldTrialGroupFinalized(
    const base::FieldTrial& trial,
    const std::string& group_name) {
  // If this is called on a different thread, post it back to the UI thread.
  // Note: This is safe to do because in production, this object is never
  // deleted and if this is called, it means the constructor has already run,
  // which is the only place that |ui_thread_task_runner_| is set.
  const bool is_overridden =
      ShouldReportTrialAsOverridden(trial.override_type());
  if (!ui_thread_task_runner_->RunsTasksInCurrentSequence()) {
    ui_thread_task_runner_->PostTask(
        FROM_HERE,
        BindOnce(&VariationsCrashKeys::OnFieldTrialGroupFinalizedOnUIThread,
                 // base::Unretained() is safe here because this object is
                 // never deleted in production.
                 base::Unretained(this), trial.trial_name(), group_name,
                 is_overridden));
    return;
  }

  OnFieldTrialGroupFinalizedOnUIThread(trial.trial_name(), group_name,
                                       is_overridden);
}

void VariationsCrashKeys::OnFieldTrialGroupFinalizedOnUIThread(
    const std::string& trial_name,
    const std::string& group_name,
    bool is_overridden) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Defer publishing while a runtime override batch is pending; the batch
  // completion rebuild will include any non-overridden active trials in a
  // single update.
  if (batch_update_pending_) {
    return;
  }

  // A base FieldTrial may activate after a runtime override has already
  // superseded it (for example, late activation in a child process or a queued
  // cross-thread task). Do not re-add it to the active trials crash key.
  auto* overrides = base::RuntimeFieldTrialOverrides::GetInstance();
  if (overrides->IsTrialNameOverridden(trial_name)) {
    return;
  }

  AppendFieldTrialAndUpdateCrashKeys(trial_name, group_name, is_overridden);
}

void VariationsCrashKeys::OnRuntimeFieldTrialOverride(
    const base::RuntimeFieldTrialInfo& override_info,
    std::string_view previous_override_trial_name) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  uint32_t overridden_trial_name_hash =
      override_info.overridden_trial() == nullptr
          ? 0
          : HashName(override_info.overridden_trial()->trial_name());
  uint32_t previous_override_trial_name_hash =
      previous_override_trial_name.empty()
          ? 0
          : HashName(previous_override_trial_name);

  runtime_field_trial_overrides_string_ += base::StringPrintf(
      "%x-%x-%x-%x,", HashName(override_info.trial_name()),
      HashName(override_info.group_name()), overridden_trial_name_hash,
      previous_override_trial_name_hash);

  ++num_total_runtime_field_trial_overrides_;

  // Defer rebuilding and publishing crash keys until
  // `OnRuntimeFieldTrialOverridesApplied()` fires at the end of the apply call
  // or batch.
  if (initialized_) {
    CHECK(
        base::RuntimeFieldTrialOverrides::GetInstance()->IsApplyingOverrides());
    batch_update_pending_ = true;
  }
}

void VariationsCrashKeys::OnRuntimeFieldTrialOverrideActivated(
    const base::RuntimeFieldTrialInfo& override_info) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!initialized_) {
    return;
  }
  // Defer publishing while a runtime override batch or apply call is active
  // (or its completion callback has not yet reached this observer): an
  // activation during an active batch guarantees
  // `OnRuntimeFieldTrialOverridesApplied()` will fire on batch exit, rebuild
  // `active_trials_` from scratch, and publish once. Standalone activations
  // outside a batch fall through and update immediately.
  if (batch_update_pending_ ||
      base::RuntimeFieldTrialOverrides::GetInstance()->IsApplyingOverrides()) {
    batch_update_pending_ = true;
    return;
  }
  AppendFieldTrialAndUpdateCrashKeys(override_info.trial_name(),
                                     override_info.group_name(),
                                     /*is_overridden=*/false);
}

void VariationsCrashKeys::OnRuntimeFieldTrialOverridesApplied() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!initialized_) {
    return;
  }
  batch_update_pending_ = false;
  // Recompute `active_trials_` from scratch so replacements, removals, and
  // deferred mid-batch activations are reflected in a single crash-key update.
  active_trials_.clear();
  variations_string_.clear();
  InitializeWithActiveTrials();
  UpdateCrashKeys();
}

void VariationsCrashKeys::InitializeWithActiveTrials() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  base::FieldTrial::ActiveGroups active_groups;
  base::FieldTrialListIncludingLowAnonymity::GetActiveFieldTrialGroups(
      &active_groups, /*include_runtime_overrides=*/true);
  for (const auto& entry : active_groups) {
    AppendFieldTrial(entry.trial_name, entry.group_name,
                     ShouldReportTrialAsOverridden(entry.override_type));
  }
}

bool VariationsCrashKeys::AppendFieldTrial(const std::string& trial_name,
                                           const std::string& group_name,
                                           bool is_overridden) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!active_trials_.insert(trial_name).second) {
    return false;
  }

  auto active_group_id =
      MakeActiveGroupId(trial_name, group_name, is_overridden);
  auto variation = ActiveGroupToString(active_group_id);

  variations_string_ += variation;

  return true;
}

void VariationsCrashKeys::AppendFieldTrialAndUpdateCrashKeys(
    const std::string& trial_name,
    const std::string& group_name,
    bool is_overridden) {
  if (AppendFieldTrial(trial_name, group_name, is_overridden)) {
    UpdateCrashKeys();
  }
}

ExperimentListInfo VariationsCrashKeys::GetExperimentListInfo() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ExperimentListInfo result;
  result.num_experiments = active_trials_.size() + num_synthetic_trials_;
  result.experiment_list.reserve(variations_string_.size() +
                                 synthetic_trials_string_.size());
  result.experiment_list.append(variations_string_);
  result.experiment_list.append(synthetic_trials_string_);
  return result;
}

void VariationsCrashKeys::UpdateCrashKeys() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  ExperimentListInfo info = GetExperimentListInfo();
  g_num_variations_crash_key.Set(base::NumberToString(info.num_experiments));

  const size_t count_of_kbs = info.experiment_list.size() / 1024;
  base::UmaHistogramExactLinear(kVariationKeySizeHistogram, count_of_kbs,
                                kVariationsKeySizeNumBuckets);
  TruncateToSize(&info.experiment_list, kVariationsKeySize);

  g_variations_crash_key.Set(info.experiment_list);

  // Update runtime field trial overrides crash keys.
  TruncateToSize(&runtime_field_trial_overrides_string_,
                 kRuntimeFieldTrialOverridesKeySize);
  g_variations_runtime_field_trial_overrides_crash_key.Set(
      runtime_field_trial_overrides_string_);
  g_num_runtime_field_trial_overrides_crash_key.Set(
      base::NumberToString(num_total_runtime_field_trial_overrides_));

  // If we're in the child process, set the variations seed version from the
  // command line, which is passed from the browser process. In the browser
  // process, SetVariationsSeedVersionCrashKey() gets called on startup.
  base::CommandLine* command_line = base::CommandLine::ForCurrentProcess();
  if (command_line->HasSwitch(variations::switches::kVariationsSeedVersion)) {
    SetVariationsSeedVersionCrashKey(command_line->GetSwitchValueASCII(
        variations::switches::kVariationsSeedVersion));
  }

#if BUILDFLAG(IS_ANDROID) || BUILDFLAG(IS_CHROMEOS)
  // Android and ChromeOS are the only platforms where VariationsCrashKeys
  // persists active variations to disk (for OS-level ANR and crash reporting).
  // Only write from the browser process: child processes have an incomplete
  // view of active variations (e.g. missing synthetic trials) and should not
  // overwrite the browser's file.
  if (process_type_ == ProcessType::kBrowser) {
#if BUILDFLAG(IS_ANDROID)
    SaveVariationsForAnrReporting(&cancelable_task_tracker_,
                                  background_thread_task_runner_,
                                  std::move(info));
#elif BUILDFLAG(IS_CHROMEOS)
    ReportVariationsToChromeOs(&cancelable_task_tracker_,
                               background_thread_task_runner_, std::move(info));
#endif
  }
#endif  // IS_ANDROID || IS_CHROMEOS
}

void VariationsCrashKeys::OnSyntheticTrialsChanged(
    const std::vector<SyntheticTrialGroup>& synthetic_trials) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Note: This part is inefficient as each time synthetic trials change, this
  // code recomputes all their name hashes. However, given that there should
  // not be too many synthetic trials, this is not too big of an issue.
  synthetic_trials_string_.clear();
  for (const auto& synthetic_trial : synthetic_trials) {
    synthetic_trials_string_ += ActiveGroupToString(synthetic_trial.id());
  }
  num_synthetic_trials_ = synthetic_trials.size();

  if (batch_update_pending_) {
    return;
  }

  UpdateCrashKeys();
}

// Singletone crash key manager. Allocated once at process start up and
// intentionally leaked since it needs to live for the duration of the process
// there's no benefit in cleaning it up at exit.
VariationsCrashKeys* g_variations_crash_keys = nullptr;

const char kNumExperimentsKey[] = "num-experiments";
const char kExperimentListKey[] = "variations";
const char kVariationsSeedVersionKey[] = "variations-seed-version";
const char kRuntimeFieldTrialOverridesKey[] = "variations-runtime-overrides";
const char kNumRuntimeFieldTrialOverridesKey[] =
    "num-variations-runtime-overrides";

void InitCrashKeys(ProcessType process_type) {
  DCHECK(!g_variations_crash_keys);
  g_variations_crash_keys = new VariationsCrashKeys(process_type);
  ANNOTATE_LEAKING_OBJECT_PTR(g_variations_crash_keys);
}

void RecreateCrashKeys() {
  DCHECK(g_variations_crash_keys);
  // Preserve the process type across recreation (e.g. in macOS app shims).
  const ProcessType process_type = g_variations_crash_keys->process_type();
  delete g_variations_crash_keys;
  g_variations_crash_keys = nullptr;
  InitCrashKeys(process_type);
}

void UpdateCrashKeysWithSyntheticTrials(
    const std::vector<SyntheticTrialGroup>& synthetic_trials) {
  DCHECK(g_variations_crash_keys);
  g_variations_crash_keys->OnSyntheticTrialsChanged(synthetic_trials);
}

void SetVariationsSeedVersionCrashKey(std::string_view seed_version) {
  g_variations_seed_version_crash_key.Set(seed_version);
}

base::ScopedClosureRunner InitCrashKeysForTesting() {
  variations::InitCrashKeys();
  return base::ScopedClosureRunner(
      base::BindOnce(&variations::ClearCrashKeysInstanceForTesting));
}

void ClearCrashKeysInstanceForTesting() {
  DCHECK(g_variations_crash_keys);
  delete g_variations_crash_keys;
  g_variations_crash_keys = nullptr;
}

ExperimentListInfo GetExperimentListInfo() {
  DCHECK(g_variations_crash_keys);
  return g_variations_crash_keys->GetExperimentListInfo();
}

std::string ActiveGroupToString(const ActiveGroupId& active_group) {
  return base::StringPrintf("%x-%x,", active_group.name, active_group.group);
}

}  // namespace variations
