// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/feature_list.h"

#include <stddef.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/base_switches.h"
#include "base/check.h"
#include "base/check_is_test.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/dcheck_is_on.h"
#include "base/debug/crash_logging.h"
#include "base/debug/dump_without_crashing.h"
#if DCHECK_IS_ON()
#include "base/debug/stack_trace.h"
#endif
#include "base/feature_list_internal.h"
#include "base/feature_visitor.h"
#include "base/functional/callback.h"
#include "base/functional/function_ref.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/memory/ptr_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/metrics/field_trial.h"
#include "base/metrics/field_trial_param_associator.h"
#include "base/metrics/field_trial_params.h"
#include "base/metrics/histogram_functions.h"
#include "base/metrics/metrics_hashes.h"
#include "base/metrics/persistent_memory_allocator.h"
#include "base/metrics/runtime_field_trial_overrides.h"
#include "base/no_destructor.h"
#include "base/not_fatal_until.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/pickle.h"
#include "base/sequence_checker_impl.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/stringprintf.h"
#include "build/build_config.h"

namespace base {

namespace {

// Pointer to the FeatureList instance singleton that was set via
// FeatureList::SetInstance(). Does not use base/memory/singleton.h in order to
// have more control over initialization timing. Leaky.
FeatureList* g_feature_list_instance = nullptr;

using FeatureStateCache = base::Feature::FeatureStateCache;
using base::internal::RuntimeMutabilityResult;

void CheckSequence(const base::SequenceCheckerImpl& sequence_checker) {
#if DCHECK_IS_ON()
  std::unique_ptr<base::debug::StackTrace> bound_at;
  CHECK(sequence_checker.CalledOnValidSequence(&bound_at))
      << (bound_at ? "\nWas attached to sequence at:\n" + bound_at->ToString()
                   : "");
#else
  CHECK(sequence_checker.CalledOnValidSequence());
#endif
}
using enum base::FeatureList::OverrideState;

// Logs the result of a runtime feature update attempt to UMA.
void LogRuntimeMutabilityResult(std::string_view feature_name,
                                RuntimeMutabilityResult result) {
  if (result != RuntimeMutabilityResult::kSuccess) {
    base::UmaHistogramSparse(
        "Variations.RuntimeMutability.Error.FeatureName",
        static_cast<int>(base::HashFieldTrialName(feature_name)));
  }
  base::UmaHistogramEnumeration("Variations.RuntimeMutability.Result", result);
}

// Returns true if all of the bits in `flags_mask` are set in
// `feature_cached_value`.
inline constexpr bool HasFlags(FeatureStateCache feature_cached_value,
                               FeatureStateCache flags_mask) {
  return (feature_cached_value & flags_mask) == flags_mask;
}

// Unpacks the override state and caching context from the packed cache value.
// Bits 24 and 25 store the resolved enabled state and whether the feature was
// explicitly overridden. The caching context is stored in bits 0 to 15.
std::pair<FeatureList::OverrideState, uint16_t> UnpackFeatureState(
    Feature::FeatureStateCache packed_cache_value) {
  if ((packed_cache_value & internal::kCachedExplicitOverrideMask) == 0) {
    return {FeatureList::OVERRIDE_USE_DEFAULT,
            static_cast<uint16_t>(packed_cache_value &
                                  internal::kCachingContextMask)};
  }
  return {(packed_cache_value & internal::kCachedResolvedEnabledMask)
              ? FeatureList::OVERRIDE_ENABLE_FEATURE
              : FeatureList::OVERRIDE_DISABLE_FEATURE,
          static_cast<uint16_t>(packed_cache_value &
                                internal::kCachingContextMask)};
}

// Packs the override state, resolved enabled state, and caching context into
// the packed cache value.
Feature::FeatureStateCache PackFeatureState(
    FeatureList::OverrideState override_state,
    bool resolved_enabled,
    uint32_t caching_context) {
  return (resolved_enabled ? internal::kCachedResolvedEnabledMask : 0) |
         (override_state != FeatureList::OVERRIDE_USE_DEFAULT
              ? internal::kCachedExplicitOverrideMask
              : 0) |
         (caching_context & internal::kCachingContextMask);
}

// Atomically sets the override state and caching context in the packed cache
// value. The resolved state and explicit-override marker are updated together,
// while the flags in the packed cache value are preserved.
void AtomicSetFeatureState(std::atomic_ref<FeatureStateCache> state,
                           FeatureList::OverrideState override_state,
                           bool resolved_enabled,
                           uint32_t caching_context) {
  // The new value to store, with the override, resolved state, and caching
  // context but no flags.
  const FeatureStateCache new_value =
      PackFeatureState(override_state, resolved_enabled, caching_context);

  // When updating the currently cached value, we need to preserve all of its
  // flag bits (bits 16 through 23). A simple store could clear those bits.
  Feature::FeatureStateCache current_value =
      state.load(std::memory_order_relaxed);
  Feature::FeatureStateCache value_to_store;
  do {
    // Combine the new value with the flags from the current value.
    value_to_store = new_value | (current_value & internal::kAllFlagsMask);
    // Note that compare_exchange_weak() will update `current_value` if the
    // `current_value` doesn't match `state`.
  } while (!state.compare_exchange_weak(current_value, value_to_store,
                                        std::memory_order_relaxed,
                                        std::memory_order_relaxed));
}

// Returns true if the feature is runtime mutable, i.e. if its enabled/disabled
// state can be changed after initialization.
bool FeatureIsRuntimeMutable(FeatureStateCache feature_cached_value) {
  return HasFlags(feature_cached_value, internal::kRuntimeMutabilityMask);
}

// Tracks access to Feature state before FeatureList registration.
class EarlyFeatureAccessTracker {
 public:
  static EarlyFeatureAccessTracker* GetInstance() {
    static NoDestructor<EarlyFeatureAccessTracker> instance;
    return instance.get();
  }

  // Invoked when `feature` is accessed before FeatureList registration.
  void AccessedFeature(const Feature& feature,
                       bool with_feature_allow_list = false) {
    AutoLock lock(lock_);
    if (fail_instantly_) {
      Fail(&feature, with_feature_allow_list);
    } else if (!feature_) {
      feature_ = &feature;
      feature_had_feature_allow_list_ = with_feature_allow_list;
    }
  }

  // Asserts that no feature was accessed before FeatureList registration.
  void AssertNoAccess() {
    AutoLock lock(lock_);
    if (feature_) {
      Fail(feature_, feature_had_feature_allow_list_);
    }
  }

  // Makes calls to AccessedFeature() fail instantly.
  void FailOnFeatureAccessWithoutFeatureList() {
    AutoLock lock(lock_);
    if (feature_) {
      Fail(feature_, feature_had_feature_allow_list_);
    }
    fail_instantly_ = true;
  }

  // Resets the state of this tracker.
  void Reset() {
    AutoLock lock(lock_);
    feature_ = nullptr;
    fail_instantly_ = false;
  }

  const Feature* GetFeature() {
    AutoLock lock(lock_);
    return feature_.get();
  }

 private:
  void Fail(const Feature* feature, bool with_feature_allow_list) {
    // TODO(crbug.com/40237050): Enable this check on all platforms.
#if !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID) && !BUILDFLAG(IS_CHROMEOS)
    // Create a crash key with the name of the feature accessed too early, to
    // facilitate crash triage.
    SCOPED_CRASH_KEY_STRING256("FeatureList", "feature-accessed-too-early",
                               feature->name);
    SCOPED_CRASH_KEY_BOOL("FeatureList", "early-access-allow-list",
                          with_feature_allow_list);
    CHECK(!feature) << "Accessed feature " << feature->name
                    << (with_feature_allow_list
                            ? " which is not on the allow list passed to "
                              "SetEarlyAccessInstance()."
                            : " before FeatureList registration.");
#endif  // !BUILDFLAG(IS_IOS) && !BUILDFLAG(IS_ANDROID) &&
        // !BUILDFLAG(IS_CHROMEOS)
  }

  friend class NoDestructor<EarlyFeatureAccessTracker>;

  EarlyFeatureAccessTracker() = default;
  ~EarlyFeatureAccessTracker() = default;

  Lock lock_;

  // First feature to be accessed before FeatureList registration.
  raw_ptr<const Feature> feature_ GUARDED_BY(lock_) = nullptr;
  bool feature_had_feature_allow_list_ GUARDED_BY(lock_) = false;

  // Whether AccessedFeature() should fail instantly.
  bool fail_instantly_ GUARDED_BY(lock_) = false;
};

#if DCHECK_IS_ON()
const char* g_reason_overrides_disallowed = nullptr;

void DCheckOverridesAllowed() {
  const bool feature_overrides_allowed = !g_reason_overrides_disallowed;
  DCHECK(feature_overrides_allowed) << g_reason_overrides_disallowed;
}
#else
void DCheckOverridesAllowed() {}
#endif

// An allocator entry for a feature in shared memory. The FeatureEntry is
// followed by a base::Pickle object that contains the feature and trial name.
class FeatureEntry {
 public:
  // SHA1(FeatureEntry): Increment this if structure changes!
  static constexpr uint32_t kPersistentTypeId = 0x06567CA6 + 2;

  // Expected size for 32/64-bit check.
  static constexpr size_t kExpectedInstanceSize = 16;

  static FeatureEntry* Create(PersistentMemoryAllocator* allocator,
                              uint32_t override_state,
                              const Pickle& pickle) {
    size_t total_size = sizeof(FeatureEntry) + pickle.size();
    FeatureEntry* entry = allocator->New<FeatureEntry>(total_size);
    if (entry) {
      entry->override_state_ = override_state;
      entry->pickle_size_ = pickle.size();
      entry->GetPickleData().copy_from(span(pickle));
    }
    return entry;
  }

  static FeatureEntry* Create(PersistentMemoryAllocator* allocator,
                              uint32_t override_state,
                              std::string_view feature_name,
                              std::string_view trial_name) {
    Pickle pickle;
    pickle.WriteString(feature_name);
    if (!trial_name.empty()) {
      pickle.WriteString(trial_name);
    }
    return Create(allocator, override_state, pickle);
  }

  FeatureEntry(const FeatureEntry&) = delete;
  FeatureEntry& operator=(const FeatureEntry&) = delete;

  FeatureList::OverrideState override_state() const {
    return static_cast<FeatureList::OverrideState>(override_state_);
  }

  // Reads the feature and trial name from the pickle. Calling this is only
  // valid on an initialized entry that's in shared memory.
  bool GetFeatureAndTrialName(std::string_view* feature_name,
                              std::string_view* trial_name) const {
    PickleIterator pickle_iter = PickleIterator::WithData(GetPickleData());
    if (!pickle_iter.ReadStringPiece(feature_name)) {
      return false;
    }
    // Return true because we are not guaranteed to have a trial name anyways.
    std::ignore = pickle_iter.ReadStringPiece(trial_name);
    return true;
  }

 private:
  friend class ::base::PersistentMemoryAllocator;

  FeatureEntry() = default;

  // Return a span to the pickled data area immediately following the entry.
  span<uint8_t> GetPickleData() {
    // SAFETY: `Create()` guarantees that `pickle_size_` bytes are allocated for
    // Pickle data immediately following FeatureEntry data.
    return UNSAFE_BUFFERS(span(reinterpret_cast<uint8_t*>(this + 1),
                               checked_cast<size_t>(pickle_size_)));
  }
  span<const uint8_t> GetPickleData() const {
    // SAFETY: `Create()` guarantees that `pickle_size_` bytes are allocated for
    // Pickle data immediately following FeatureEntry data.
    return UNSAFE_BUFFERS(span(reinterpret_cast<const uint8_t*>(this + 1),
                               checked_cast<size_t>(pickle_size_)));
  }

  // Specifies whether a feature override enables or disables the feature. Same
  // values as the OverrideState enum in feature_list.h
  uint32_t override_state_;

  // On e.g. x86, alignof(uint64_t) is 4.  Ensure consistent size and alignment
  // of `pickle_size` across platforms.
  uint32_t padding_;

  // Size of the pickled structure, NOT the total size of this entry.
  uint64_t pickle_size_;
};

// An allocator entry for the variations country in shared memory.
// Country codes in `FeatureWithCountryRestriction` are strictly two-letter
// lowercase ASCII codes (enforced at compile time), so a small fixed-size
// entry avoids variable-length pointer arithmetic in shared memory.
struct VariationCountryEntry {
  // SHA1(VariationCountryEntry): Increment this if structure changes!
  static constexpr uint32_t kPersistentTypeId = 0x592CA88D + 1;

  // Expected size for 32/64-bit check.
  static constexpr size_t kExpectedInstanceSize = 8;

  static constexpr size_t kMaxCountryLength = 7;

  uint8_t length = 0;
  std::array<char, kMaxCountryLength> country = {};
};
static_assert(sizeof(VariationCountryEntry) ==
              VariationCountryEntry::kExpectedInstanceSize);
static_assert(std::is_standard_layout_v<VariationCountryEntry>);

// Splits |text| into two parts by the |separator| where the first part will be
// returned updated in |first| and the second part will be returned as |second|.
// This function returns false if there is more than one |separator| in |first|.
// If there is no |separator| presented in |first|, this function will not
// modify |first| and |second|. It's used for splitting the |enable_features|
// flag into feature name, field trial name and feature parameters.
bool SplitIntoTwo(std::string_view text,
                  std::string_view separator,
                  std::string_view* first,
                  std::string* second) {
  std::vector<std::string_view> parts =
      SplitStringPiece(text, separator, TRIM_WHITESPACE, SPLIT_WANT_ALL);
  if (parts.empty()) {
    DLOG(ERROR) << "Using '" << separator << "' to split '" << text
                << "' failed.";
    return false;
  }
  if (parts.size() > 2) {
    DLOG(ERROR) << "Only one '" << separator
                << "' is allowed but got: " << text;
    return false;
  }
  if (parts.size() == 2) {
    *second = std::string(parts[1]);
  }
  *first = parts[0];
  return true;
}

// Checks and parses the |enable_features| flag and sets
// |parsed_enable_features| to be a comma-separated list of features,
// |force_fieldtrials| to be a comma-separated list of field trials that each
// feature want to associate with and |force_fieldtrial_params| to be the field
// trial parameters for each field trial.
// Returns true if |enable_features| is parsable, otherwise false.
bool ParseEnableFeatures(const std::string& enable_features,
                         std::string* parsed_enable_features,
                         std::string* force_fieldtrials,
                         std::string* force_fieldtrial_params) {
  std::vector<std::string> enable_features_list;
  std::vector<std::string> force_fieldtrials_list;
  std::vector<std::string> force_fieldtrial_params_list;
  for (const auto& enable_feature :
       FeatureList::SplitFeatureListString(enable_features)) {
    std::string feature_name;
    std::string study;
    std::string group;
    std::string feature_params;
    if (!FeatureList::ParseEnableFeatureString(
            enable_feature, &feature_name, &study, &group, &feature_params)) {
      return false;
    }

    // If feature params were set but group and study weren't, associate the
    // feature and its feature params to a synthetic field trial as the
    // feature params only make sense when it's combined with a field trial.
    if (!feature_params.empty()) {
      force_fieldtrials_list.push_back(study + "/" + group);
      force_fieldtrial_params_list.push_back(study + "." + group + ":" +
                                             feature_params);
    }
    enable_features_list.push_back(study.empty() ? std::move(feature_name)
                                                 : feature_name + "<" + study);
  }

  *parsed_enable_features = JoinString(enable_features_list, ",");
  // Field trial separator is currently a slash. See
  // |kPersistentStringSeparator| in base/metrics/field_trial.cc.
  *force_fieldtrials = JoinString(force_fieldtrials_list, "/");
  *force_fieldtrial_params = JoinString(force_fieldtrial_params_list, ",");
  return true;
}

// A monotonically increasing id, passed to `FeatureList`s as they are created
// to invalidate the state cached for `base::Feature` objects that were queried
// with a different `FeatureList` installed. Wraps around to 1, never to 0: a
// caching context of 0 marks a feature whose state has never been cached.
uint16_t g_current_caching_context = 1;

}  // namespace

bool Feature::IsRuntimeMutable() const {
  return FeatureIsRuntimeMutable(internal::GetFeatureStateCache(tagged_state)
                                     .load(std::memory_order_relaxed));
}

bool Feature::WasAccessedEarlyForTesting() const {
  return HasFlags(internal::GetFeatureStateCache(tagged_state)
                      .load(std::memory_order_relaxed),
                  internal::kCachedLogEarlyMask);
}

FeatureState Feature::GetDefaultState() const {
  return static_cast<FeatureState>(
      internal::GetFeatureDefaultStateTag(tagged_state));
}

#if BUILDFLAG(DCHECK_IS_CONFIGURABLE)
BASE_FEATURE(kDCheckIsFatalFeature,
             "DcheckIsFatal",
             FEATURE_DISABLED_BY_DEFAULT);
#endif  // BUILDFLAG(DCHECK_IS_CONFIGURABLE)

FeatureList::FeatureList()
    : caching_context_(
          internal::NextCachingContext(g_current_caching_context)) {}

FeatureList::~FeatureList() = default;

FeatureList::ScopedDisallowOverrides::ScopedDisallowOverrides(
    const char* reason)
#if DCHECK_IS_ON()
    : previous_reason_(g_reason_overrides_disallowed) {
  g_reason_overrides_disallowed = reason;
}
#else
{
}
#endif

FeatureList::ScopedDisallowOverrides::~ScopedDisallowOverrides() {
#if DCHECK_IS_ON()
  g_reason_overrides_disallowed = previous_reason_;
#endif
}

void FeatureList::InitFromCommandLine(const std::string& enable_features,
                                      const std::string& disable_features) {
  DCHECK(!initialized_);

  std::string parsed_enable_features;
  std::string force_fieldtrials;
  std::string force_fieldtrial_params;
  bool parse_enable_features_result =
      ParseEnableFeatures(enable_features, &parsed_enable_features,
                          &force_fieldtrials, &force_fieldtrial_params);
  DCHECK(parse_enable_features_result) << StringPrintf(
      "The --%s list is unparsable or invalid, please check the format.",
      ::switches::kEnableFeatures);

  // Only create field trials when field_trial_list is available. Some tests
  // don't have field trial list available.
  if (FieldTrialList::GetInstance()) {
    bool associate_params_result = AssociateFieldTrialParamsFromString(
        force_fieldtrial_params, &UnescapeValue);
    DCHECK(associate_params_result) << StringPrintf(
        "The field trial parameters part of the --%s list is invalid. Make "
        "sure "
        "you %%-encode the following characters in param values: %%:/.,",
        ::switches::kEnableFeatures);

    // Note: `ScopedFeatureList::InitWithFeaturesAndParameters()` and
    // `about://flags` entries that emit `:params` into `--enable-features` also
    // pass through here and get tagged `kCommandLine` (see crbug.com/438734773
    // before changing reporting behavior for `kCommandLine`).
    bool create_trials_result = FieldTrialList::CreateTrialsFromString(
        force_fieldtrials, FieldTrial::OverrideType::kCommandLine);
    DCHECK(create_trials_result)
        << StringPrintf("Invalid field trials are specified in --%s.",
                        ::switches::kEnableFeatures);
  }

  // Process disabled features first, so that disabled ones take precedence over
  // enabled ones (since RegisterOverride() uses emplace()).
  RegisterOverridesFromCommandLine(disable_features, OVERRIDE_DISABLE_FEATURE);
  RegisterOverridesFromCommandLine(parsed_enable_features,
                                   OVERRIDE_ENABLE_FEATURE);

  initialized_from_command_line_ = true;
}

void FeatureList::InitFromSharedMemory(PersistentMemoryAllocator* allocator) {
  DCHECK(!initialized_);

  PersistentMemoryAllocator::Iterator iter(allocator);
  uint32_t type_id = 0;
  bool seen_variation_country = false;
  while (PersistentMemoryAllocator::Reference ref = iter.GetNext(&type_id)) {
    if (type_id == FeatureEntry::kPersistentTypeId) {
      const FeatureEntry* entry = iter.GetAsObject<FeatureEntry>(ref);
      if (!entry) {
        continue;
      }
      OverrideState override_state = entry->override_state();

      std::string_view feature_name;
      std::string_view trial_name;
      if (!entry->GetFeatureAndTrialName(&feature_name, &trial_name)) {
        continue;
      }

      FieldTrial* trial = FieldTrialList::Find(trial_name);
      RegisterOverride(feature_name, override_state, trial);
    } else if (type_id == VariationCountryEntry::kPersistentTypeId) {
      CHECK(!seen_variation_country);
      seen_variation_country = true;
      const VariationCountryEntry* entry =
          iter.GetAsObject<VariationCountryEntry>(ref);
      if (!entry) {
        continue;
      }
      const size_t length = entry->length;
      if (length > 0 && length <= entry->country.size()) {
        SetVariationCountry(as_string_view(span(entry->country).first(length)));
      }
    }
  }
}

void FeatureList::SetVariationCountry(std::string_view variation_country) {
  CHECK(!initialized_, base::NotFatalUntil::M163);
  if (initialized_) {
    return;
  }
  variation_country_ = ToLowerASCII(variation_country);
}

std::string FeatureList::GetVariationCountry(
    PassKey<test::ScopedFeatureList, variations::VariationsCommandLine>) const {
  return variation_country_;
}

void FeatureList::EnableRuntimeMutability(
    const base::Feature& feature,
    OnRuntimeMutableFeatureStateChangedCallback pre_mutation_callback,
    OnRuntimeMutableFeatureStateChangedCallback post_mutation_callback) {
  CheckCalledOnValidSequence();

  // EnableRuntimeMutability() may only be called during initialization and on
  // the main sequence.
  CHECK(!initialized_);

  DCHECK(IsValidFeatureOrFieldTrialName(feature.name)) << feature.name;
  DCHECK(CheckFeatureIdentity(feature))
      << feature.name
      << " has multiple definitions. Either it is defined more than once in "
         "code or (for component builds) the code is built into multiple "
         "components (shared libraries) without a corresponding export "
         "statement";

  // Feature was not declared as runtime mutable. This is a programming error.
  CHECK(feature.IsRuntimeMutable());

  // Runtime mutable features must be registered at most once per FeatureList
  // initialization.
  bool inserted =
      runtime_mutable_overrides_
          .try_emplace(feature.name, feature, std::move(pre_mutation_callback),
                       std::move(post_mutation_callback))
          .second;
  CHECK(inserted);
}

void FeatureList::EnableRuntimeMutability(
    const base::Feature& feature,
    OnRuntimeMutableFeatureStateChangedCallback post_mutation_callback) {
  EnableRuntimeMutability(feature,
                          /*pre_mutation_callback=*/
                          OnRuntimeMutableFeatureStateChangedCallback(),
                          /*post_mutation_callback=*/
                          std::move(post_mutation_callback));
}

const base::flat_map<std::string, internal::RuntimeMutableFeatureState>&
FeatureList::GetRuntimeMutableFeatureState(
    PassKey<metrics::RuntimeMutableFeaturesHandlerBase> pass_key) const {
  CheckCalledOnValidSequence();
  return runtime_mutable_overrides_;
}

FeatureList::RuntimeMutableFeatureUpdate::RuntimeMutableFeatureUpdate(
    internal::RuntimeMutableFeatureState& state_entry,
    RuntimeFieldTrialInfo* override_info,
    OverrideState override_state,
    bool old_is_enabled,
    bool new_is_enabled,
    const SequenceCheckerImpl* sequence_checker,
    bool log_metrics,
    bool run_callbacks)
    : state_entry_(&state_entry),
      override_info_(override_info),
      override_state_(override_state),
      old_is_enabled_(old_is_enabled),
      new_is_enabled_(new_is_enabled),
      log_metrics_(log_metrics),
      run_callbacks_(run_callbacks),
      sequence_checker_(
          raw_ref<const SequenceCheckerImpl>::from_ptr(sequence_checker)) {
  CHECK(override_info_);
}

FeatureList::RuntimeMutableFeatureUpdate::RuntimeMutableFeatureUpdate(
    RuntimeMutableFeatureUpdate&& other) noexcept
    : state_entry_(other.state_entry_),
      override_info_(std::move(other.override_info_)),
      override_state_(other.override_state_),
      old_is_enabled_(other.old_is_enabled_),
      new_is_enabled_(other.new_is_enabled_),
      log_metrics_(other.log_metrics_),
      run_callbacks_(other.run_callbacks_),
      stage_(std::exchange(other.stage_, Stage::kMovedFrom)),
      sequence_checker_(std::move(other.sequence_checker_)) {}

FeatureList::RuntimeMutableFeatureUpdate&
FeatureList::RuntimeMutableFeatureUpdate::operator=(
    RuntimeMutableFeatureUpdate&& other) noexcept {
  if (this != &other) {
    CHECK(stage_ == Stage::kInitial || stage_ == Stage::kPostMutationRun ||
          stage_ == Stage::kMovedFrom);
    state_entry_ = other.state_entry_;
    override_info_ = std::move(other.override_info_);
    override_state_ = other.override_state_;
    old_is_enabled_ = other.old_is_enabled_;
    new_is_enabled_ = other.new_is_enabled_;
    log_metrics_ = other.log_metrics_;
    run_callbacks_ = other.run_callbacks_;
    stage_ = std::exchange(other.stage_, Stage::kMovedFrom);
    sequence_checker_ = std::move(other.sequence_checker_);
  }
  return *this;
}

FeatureList::RuntimeMutableFeatureUpdate::~RuntimeMutableFeatureUpdate() {
  CHECK(stage_ == Stage::kInitial || stage_ == Stage::kPostMutationRun ||
        stage_ == Stage::kMovedFrom);
}

void FeatureList::RuntimeMutableFeatureUpdate::RunPreMutationCallback() {
  CheckSequence(*sequence_checker_);
  CHECK_EQ(stage_, Stage::kInitial);
  stage_ = Stage::kPreMutationRun;
  if (run_callbacks_ && !state_entry_->pre_mutation_callback.is_null()) {
    state_entry_->pre_mutation_callback.Run(
        state_entry_->feature.get(), override_info_->trial_name(),
        override_info_->group_name(), old_is_enabled_, new_is_enabled_);
  }
}

void FeatureList::RuntimeMutableFeatureUpdate::UpdateState() {
  CheckSequence(*sequence_checker_);
  CHECK_EQ(stage_, Stage::kPreMutationRun);
  stage_ = Stage::kStateUpdated;
  state_entry_->override_state = override_state_;
  state_entry_->override_info = override_info_;
  if (log_metrics_) {
    LogRuntimeMutabilityResult(state_entry_->feature.get().name,
                               internal::RuntimeMutabilityResult::kSuccess);
  }
}

void FeatureList::RuntimeMutableFeatureUpdate::RunPostMutationCallback() {
  CheckSequence(*sequence_checker_);
  CHECK_EQ(stage_, Stage::kStateUpdated);
  stage_ = Stage::kPostMutationRun;
  if (run_callbacks_ && !state_entry_->post_mutation_callback.is_null()) {
    state_entry_->post_mutation_callback.Run(
        state_entry_->feature.get(), override_info_->trial_name(),
        override_info_->group_name(), old_is_enabled_, new_is_enabled_);
  }
}

std::optional<FeatureList::RuntimeMutableFeatureUpdate>
FeatureList::PrepareRuntimeMutableFeatureStateUpdate(
    base::PassKey<variations::VariationsService>,
    RuntimeFieldTrialInfo* override_info,
    std::string_view feature_name,
    OverrideState override_state) {
  return PrepareRuntimeMutableFeatureStateUpdateImpl(
      override_info, feature_name, override_state);
}

std::optional<FeatureList::RuntimeMutableFeatureUpdate>
FeatureList::PrepareRuntimeMutableFeatureStateUpdate(
    base::PassKey<variations::ChildProcessFieldTrialSyncer>,
    RuntimeFieldTrialInfo* override_info,
    std::string_view feature_name,
    OverrideState override_state,
    bool run_callbacks) {
  return PrepareRuntimeMutableFeatureStateUpdateImpl(
      override_info, feature_name, override_state, /*log_metrics=*/false,
      run_callbacks, /*skip_if_unchanged=*/true);
}

void FeatureList::ForEachRuntimeMutableFeatureOverride(
    FunctionRef<void(std::string_view feature_name,
                     const RuntimeFieldTrialInfo& override_info,
                     OverrideState override_state)> visitor) const {
  CheckCalledOnValidSequence();
  CHECK(initialized_);
  for (const auto& [feature_name, state] : runtime_mutable_overrides_) {
    if (state.override_info && state.override_state.has_value()) {
      visitor(feature_name, *state.override_info, *state.override_state);
    }
  }
}

std::optional<FeatureList::RuntimeMutableFeatureUpdate>
FeatureList::PrepareRuntimeMutableFeatureStateUpdateForTesting(
    base::PassKey<base::test::ScopedFeatureList, FeatureListTest>,
    RuntimeFieldTrialInfo* override_info,
    std::string_view feature_name,
    OverrideState override_state) {
  return PrepareRuntimeMutableFeatureStateUpdateImpl(
      override_info, feature_name, override_state);
}

std::optional<FeatureList::RuntimeMutableFeatureUpdate>
FeatureList::PrepareRuntimeMutableFeatureStateUpdateImpl(
    RuntimeFieldTrialInfo* override_info,
    std::string_view feature_name,
    OverrideState override_state,
    bool log_metrics,
    bool run_callbacks,
    bool skip_if_unchanged) {
  CheckCalledOnValidSequence();
  CHECK(override_info);

  // Don't allow runtime mutability to override a feature that is already
  // overridden from the command line.
  if (IsFeatureOverriddenFromCommandLine(feature_name)) {
    if (log_metrics) {
      LogRuntimeMutabilityResult(
          feature_name,
          internal::RuntimeMutabilityResult::kFailure_CommandLineOverride);
    }
    return std::nullopt;
  }

  // Find the runtime override entry for the feature.
  auto it = runtime_mutable_overrides_.find(feature_name);
  if (it == runtime_mutable_overrides_.end()) {
    // The feature is not enabled for runtime mutability. This could be because
    // the feature is not runtime mutable, or because EnableRuntimeMutability()
    // has not been called for the feature.
    if (log_metrics) {
      LogRuntimeMutabilityResult(feature_name,
                                 internal::RuntimeMutabilityResult::kFailure);
    }
    return std::nullopt;
  }

  if (skip_if_unchanged && it->second.override_info == override_info &&
      it->second.override_state == override_state) {
    return std::nullopt;
  }

  // If we get here, the feature is registered for runtime mutability. The
  // feature pointer in the entry is guaranteed to be non-null and the feature
  // has its runtime mutability bits properly set.
  const Feature& feature = it->second.feature.get();
  // Compute the effective enabled states before and after the update, without
  // activating any field trial.
  const bool old_is_enabled = IsFeatureEnabledForOverrideState(
      feature, GetOverrideStateImpl(feature, /*activate_trial=*/false));
  const bool new_is_enabled =
      IsFeatureEnabledForOverrideState(feature, override_state);
  return RuntimeMutableFeatureUpdate(
      it->second, override_info, override_state, old_is_enabled, new_is_enabled,
      &sequence_checker_, log_metrics, run_callbacks);
}

void FeatureList::CheckCalledOnValidSequence() const {
  CheckSequence(sequence_checker_);
}

bool FeatureList::HasRuntimeMutabilityEnabledByFeatureName(
    std::string_view feature_name) const {
  CheckCalledOnValidSequence();
  CHECK(initialized_);
  DCHECK(IsValidFeatureOrFieldTrialName(feature_name)) << feature_name;

  return runtime_mutable_overrides_.contains(feature_name);
}

std::optional<const RuntimeFieldTrialInfo*>
FeatureList::GetAssociatedRuntimeFieldTrialOverrideInfoByFeatureName(
    std::string_view feature_name) const {
  CheckCalledOnValidSequence();
  CHECK(initialized_);
  DCHECK(IsValidFeatureOrFieldTrialName(feature_name)) << feature_name;

  auto it = runtime_mutable_overrides_.find(feature_name);
  if (it == runtime_mutable_overrides_.end()) {
    return std::nullopt;
  }
  return it->second.override_info.get();
}

FeatureList::ControllingTrialInfo
FeatureList::GetControllingTrialInfoByFeatureName(
    std::string_view feature_name) const {
  CheckCalledOnValidSequence();
  CHECK(initialized_);
  DCHECK(IsValidFeatureOrFieldTrialName(feature_name)) << feature_name;

  auto override_info =
      GetAssociatedRuntimeFieldTrialOverrideInfoByFeatureName(feature_name);
  if (override_info.has_value() && override_info.value()) {
    return ControllingTrialInfo{
        .trial_name = override_info.value()->trial_name(),
        .is_runtime_override = true};
  }

  base::FieldTrial* trial = GetAssociatedFieldTrialByFeatureName(feature_name);
  if (trial) {
    return ControllingTrialInfo{.trial_name = trial->trial_name(),
                                .is_runtime_override = false};
  }

  return ControllingTrialInfo();
}

base::flat_set<std::string> FeatureList::GetFeaturesAssociatedWithTrial(
    const ControllingTrialInfo& controlling_trial_info) const {
  // The non-runtime lookup is served by `trial_to_features_`, which is only
  // built once initialization is complete.
  CHECK(initialized_);

  if (controlling_trial_info.is_runtime_override) {
    CheckCalledOnValidSequence();
    // TODO(crbug.com/482450632): Optimize this code path. This iterates over
    // every runtime mutable features, so may become slow as more and more
    // features are enabled for runtime mutability.
    std::vector<std::string> associated_features;
    for (const auto& [feature_name, runtime_override_info] :
         runtime_mutable_overrides_) {
      if (runtime_override_info.override_info &&
          runtime_override_info.override_info->trial_name() ==
              controlling_trial_info.trial_name) {
        associated_features.push_back(feature_name);
      }
    }
    // `runtime_mutable_overrides_` is a `base::flat_map` keyed by feature name
    // under `std::less<>`, so matching names are already strictly sorted and
    // unique.
    return base::flat_set<std::string>(base::sorted_unique,
                                       std::move(associated_features));
  }

  // `trial_to_features_` holds views into the keys of `overrides_`, so verify
  // that `overrides_` has not been mutated since the index was built.
  CHECK_EQ(overrides_.size(), overrides_size_when_indexed_);

  auto it = trial_to_features_.find(controlling_trial_info.trial_name);
  if (it == trial_to_features_.end()) {
    return {};
  }
  // Each `trial_to_features_` vector is populated by iterating `overrides_` (a
  // `base::flat_map` keyed by feature name under `std::less<>`), so its entries
  // are already strictly sorted and unique.
  return base::flat_set<std::string>(base::sorted_unique, it->second.begin(),
                                     it->second.end());
}

bool FeatureList::IsFeatureOverridden(std::string_view feature_name) const {
  return GetOverrideEntryByFeatureName(feature_name);
}

bool FeatureList::IsFeatureOverriddenFromCommandLine(
    std::string_view feature_name) const {
  const OverrideEntry* entry = GetOverrideEntryByFeatureName(feature_name);
  return entry && !entry->overridden_by_field_trial;
}

bool FeatureList::IsFeatureOverriddenFromCommandLine(
    std::string_view feature_name,
    OverrideState state) const {
  const OverrideEntry* entry = GetOverrideEntryByFeatureName(feature_name);
  return entry && !entry->overridden_by_field_trial &&
         entry->overridden_state == state;
}

void FeatureList::AssociateReportingFieldTrial(
    const std::string& feature_name,
    OverrideState for_overridden_state,
    FieldTrial* field_trial) {
  // Mutating an entry's field trial after initialization would make
  // `trial_to_features_` stale.
  CHECK(!initialized_);

  DCHECK(
      IsFeatureOverriddenFromCommandLine(feature_name, for_overridden_state));

  // Only one associated field trial is supported per feature. This is generally
  // enforced server-side.
  OverrideEntry* entry = &overrides_.find(feature_name)->second;
  if (entry->field_trial) {
    NOTREACHED() << "Feature " << feature_name
                 << " already has trial: " << entry->field_trial->trial_name()
                 << ", associating trial: " << field_trial->trial_name();
  }

  entry->field_trial = field_trial;
}

void FeatureList::RegisterFieldTrialOverride(const std::string& feature_name,
                                             OverrideState override_state,
                                             FieldTrial* field_trial) {
  DCHECK(field_trial);
  DCHECK(!HasAssociatedFieldTrialByFeatureName(feature_name))
      << "Feature " << feature_name << " is overridden multiple times in these "
      << "trials: "
      << overrides_.find(feature_name)->second.field_trial->trial_name()
      << " and " << field_trial->trial_name() << ". "
      << "Check the trial (study) in (1) the server config, "
      << "(2) fieldtrial_testing_config.json, (3) about_flags.cc, and "
      << "(4) client-side field trials.";

  RegisterOverride(feature_name, override_state, field_trial);
}

void FeatureList::RegisterExtraFeatureOverrides(
    const std::vector<FeatureOverrideInfo>& extra_overrides,
    bool replace_use_default_overrides) {
  for (const FeatureOverrideInfo& override_info : extra_overrides) {
    RegisterOverride(override_info.first.get().name, override_info.second,
                     /*field_trial=*/nullptr, replace_use_default_overrides);
  }
}

void FeatureList::AddFeaturesToAllocator(PersistentMemoryAllocator* allocator) {
  DCHECK(initialized_);

  if (!variation_country_.empty() &&
      variation_country_.size() <= VariationCountryEntry::kMaxCountryLength) {
    VariationCountryEntry* country_entry =
        allocator->New<VariationCountryEntry>();
    if (!country_entry) {
      return;
    }
    country_entry->length = checked_cast<uint8_t>(variation_country_.size());
    span(country_entry->country)
        .first(country_entry->length)
        .copy_from(span(variation_country_));
    allocator->MakeIterable(country_entry);
  }

  for (const auto& override : overrides_) {
    const std::string_view feature_name = override.first;
    const std::string_view trial_name =
        override.second.field_trial
            ? std::string_view(override.second.field_trial->trial_name())
            : std::string_view();
    FeatureEntry* entry = FeatureEntry::Create(
        allocator, override.second.overridden_state, feature_name, trial_name);
    if (!entry) {
      return;
    }

    allocator->MakeIterable(entry);
  }
}

void FeatureList::GetFeatureOverrides(std::string* enable_overrides,
                                      std::string* disable_overrides,
                                      bool include_group_name) const {
  GetFeatureOverridesImpl(enable_overrides, disable_overrides, false,
                          include_group_name);
}

void FeatureList::GetCommandLineFeatureOverrides(
    std::string* enable_overrides,
    std::string* disable_overrides) const {
  GetFeatureOverridesImpl(enable_overrides, disable_overrides, true);
}

// static
bool FeatureList::IsEnabled(const Feature& feature) {
  RegisterFeatureAccess(feature, internal::kCachedLogGeneralMask);

  if (!g_feature_list_instance ||
      !g_feature_list_instance->AllowFeatureAccess(feature)) {
    RegisterFeatureAccess(feature, internal::kCachedLogEarlyMask);
    EarlyFeatureAccessTracker::GetInstance()->AccessedFeature(
        feature, g_feature_list_instance &&
                     g_feature_list_instance->IsEarlyAccessInstance());
    const FeatureState default_state = feature.GetDefaultState();
    return default_state == FEATURE_ENABLED_BY_DEFAULT ||
           default_state == FEATURE_DISABLED_FOR_COUNTRIES;
  }
  return g_feature_list_instance->IsFeatureEnabled(feature);
}

// static
bool FeatureList::IsValidFeatureOrFieldTrialName(std::string_view name) {
  return IsStringASCII(name) && name.find_first_of(",<*") == std::string::npos;
}

// static
std::optional<bool> FeatureList::GetStateIfOverridden(const Feature& feature) {
  if (!g_feature_list_instance ||
      !g_feature_list_instance->AllowFeatureAccess(feature)) {
    EarlyFeatureAccessTracker::GetInstance()->AccessedFeature(
        feature, g_feature_list_instance &&
                     g_feature_list_instance->IsEarlyAccessInstance());
    // If there is no feature list, there can be no overrides.
    return std::nullopt;
  }
  return g_feature_list_instance->IsFeatureEnabledIfOverridden(feature);
}

// static
FieldTrial* FeatureList::GetFieldTrial(const Feature& feature) {
  if (!g_feature_list_instance ||
      !g_feature_list_instance->AllowFeatureAccess(feature)) {
    EarlyFeatureAccessTracker::GetInstance()->AccessedFeature(
        feature, g_feature_list_instance &&
                     g_feature_list_instance->IsEarlyAccessInstance());
    return nullptr;
  }
  return g_feature_list_instance->GetAssociatedFieldTrial(feature);
}

// static
std::vector<std::string_view> FeatureList::SplitFeatureListString(
    std::string_view input) {
  return SplitStringPiece(input, ",", TRIM_WHITESPACE, SPLIT_WANT_NONEMPTY);
}

// static
bool FeatureList::ParseEnableFeatureString(std::string_view enable_feature,
                                           std::string* feature_name,
                                           std::string* study_name,
                                           std::string* group_name,
                                           std::string* params) {
  std::string_view first;
  // First, check whether ":" is present. If true, feature parameters were
  // set for this feature.
  std::string feature_params;
  if (!SplitIntoTwo(enable_feature, ":", &first, &feature_params)) {
    return false;
  }
  // Then, check whether "." is present. If true, a group was specified for
  // this feature.
  std::string group;
  if (!SplitIntoTwo(first, ".", &first, &group)) {
    return false;
  }
  // Finally, check whether "<" is present. If true, a study was specified for
  // this feature.
  std::string study;
  if (!SplitIntoTwo(first, "<", &first, &study)) {
    return false;
  }

  std::string enable_feature_name(first);
  // If feature params were set but group and study weren't, associate the
  // feature and its feature params to a synthetic field trial as the
  // feature params only make sense when it's combined with a field trial.
  if (!feature_params.empty()) {
    study = study.empty() ? "Study" + enable_feature_name : std::move(study);
    group = group.empty() ? "Group" + enable_feature_name : std::move(group);
  }

  feature_name->swap(enable_feature_name);
  study_name->swap(study);
  group_name->swap(group);
  params->swap(feature_params);
  return true;
}

// static
bool FeatureList::InitInstance(const std::string& enable_features,
                               const std::string& disable_features) {
  return InitInstance(enable_features, disable_features,
                      std::vector<FeatureOverrideInfo>());
}

// static
bool FeatureList::InitInstance(
    const std::string& enable_features,
    const std::string& disable_features,
    const std::vector<FeatureOverrideInfo>& extra_overrides) {
  // We want to initialize a new instance here to support command-line features
  // in testing better. For example, we initialize a dummy instance in
  // base/test/test_suite.cc, and override it in content/browser/
  // browser_main_loop.cc.
  // On the other hand, we want to avoid re-initialization from command line.
  // For example, we initialize an instance in chrome/browser/
  // chrome_browser_main.cc and do not override it in content/browser/
  // browser_main_loop.cc.
  // If the singleton was previously initialized from within an accessor, we
  // want to prevent callers from reinitializing the singleton and masking the
  // accessor call(s) which likely returned incorrect information.
  EarlyFeatureAccessTracker::GetInstance()->AssertNoAccess();
  bool instance_existed_before = false;
  if (g_feature_list_instance) {
    if (g_feature_list_instance->initialized_from_command_line_) {
      return false;
    }

    delete g_feature_list_instance;
    g_feature_list_instance = nullptr;
    instance_existed_before = true;
  }

  auto feature_list = std::make_unique<FeatureList>();
  feature_list->InitFromCommandLine(enable_features, disable_features);
  feature_list->RegisterExtraFeatureOverrides(extra_overrides);
  FeatureList::SetInstance(std::move(feature_list));
  return !instance_existed_before;
}

// static
FeatureList* FeatureList::GetInstance() {
  return g_feature_list_instance;
}

// static
void FeatureList::SetInstance(std::unique_ptr<FeatureList> instance) {
  DCHECK(!g_feature_list_instance ||
         g_feature_list_instance->IsEarlyAccessInstance());
  // If there is an existing early-access instance, release it.
  if (g_feature_list_instance) {
    std::unique_ptr<FeatureList> old_instance =
        WrapUnique(g_feature_list_instance);
    g_feature_list_instance = nullptr;
  }
  instance->FinalizeInitialization();

  // Note: Intentional leak of global singleton.
  g_feature_list_instance = instance.release();

  // Eagerly initialize `RuntimeFieldTrialOverrides` so its sequence checker
  // binds to the main sequence during single-threaded startup rather than
  // lazily on the first caller.
  RuntimeFieldTrialOverrides::GetInstance();

  EarlyFeatureAccessTracker::GetInstance()->AssertNoAccess();

#if BUILDFLAG(DCHECK_IS_CONFIGURABLE)
  // Update the behaviour of LOGGING_DCHECK to match the Feature configuration.
  // DCHECK is also forced to be FATAL if we are running a death-test.
  // TODO(crbug.com/1057995#c11): --gtest_internal_run_death_test doesn't
  // currently run through this codepath, mitigated in
  // base::TestSuite::Initialize() for now.
  // TODO(asvitkine): If we find other use-cases that need integrating here
  // then define a proper API/hook for the purpose.
  if (FeatureList::IsEnabled(kDCheckIsFatalFeature) ||
      CommandLine::ForCurrentProcess()->HasSwitch(
          "gtest_internal_run_death_test")) {
    logging::LOGGING_DCHECK = logging::LOGGING_FATAL;
  } else {
    logging::LOGGING_DCHECK = logging::LOGGING_ERROR;
  }
#endif  // BUILDFLAG(DCHECK_IS_CONFIGURABLE)
}

// static
void FeatureList::SetEarlyAccessInstance(
    std::unique_ptr<FeatureList> instance,
    base::flat_set<std::string> allowed_feature_names) {
  CHECK(!g_feature_list_instance);
  CHECK(!allowed_feature_names.empty());
  instance->allowed_feature_names_ = std::move(allowed_feature_names);
  SetInstance(std::move(instance));
}

// static
std::unique_ptr<FeatureList> FeatureList::ClearInstanceForTesting() {
  FeatureList* old_instance = g_feature_list_instance;
  g_feature_list_instance = nullptr;
  EarlyFeatureAccessTracker::GetInstance()->Reset();
  return WrapUnique(old_instance);
}

// static
void FeatureList::RestoreInstanceForTesting(
    std::unique_ptr<FeatureList> instance) {
  DCHECK(!g_feature_list_instance);
  // Note: Intentional leak of global singleton.
  g_feature_list_instance = instance.release();
}

// static
void FeatureList::FailOnFeatureAccessWithoutFeatureList() {
  EarlyFeatureAccessTracker::GetInstance()
      ->FailOnFeatureAccessWithoutFeatureList();
}

// static
const Feature* FeatureList::GetEarlyAccessedFeatureForTesting() {
  return EarlyFeatureAccessTracker::GetInstance()->GetFeature();
}

// static
void FeatureList::ResetEarlyFeatureAccessTrackerForTesting() {
  EarlyFeatureAccessTracker::GetInstance()->Reset();
}

// static
void FeatureList::ClearFeatureCachedValueForTesting(const Feature& feature) {
  // Keep the bits that are fixed when the feature is defined.
  internal::GetFeatureStateCache(feature.tagged_state)
      .fetch_and(internal::kFeatureImmutableStateMask,
                 std::memory_order_relaxed);
}

bool FeatureList::IsRuntimeMutabilityEnabledForTesting(
    const Feature& feature) const {
  CheckCalledOnValidSequence();
  return runtime_mutable_overrides_.contains(feature.name);
}

// static
uint16_t FeatureList::GetCachingContext() {
  if (!g_feature_list_instance ||
      g_feature_list_instance->IsEarlyAccessInstance()) {
    return 0;
  }
  return g_feature_list_instance->caching_context_;
}

void FeatureList::AddEarlyAllowedFeatureForTesting(std::string feature_name) {
  CHECK(IsEarlyAccessInstance());
  allowed_feature_names_.insert(std::move(feature_name));
}

// static
void FeatureList::VisitFeaturesAndParams(FeatureVisitor& visitor,
                                         std::string_view filter_prefix) {
  // If there is no feature list, there are no overrides. This should only
  // happen in tests.
  // TODO(leszeks): Add a CHECK_IS_TEST() to verify the above.
  if (!g_feature_list_instance) {
    return;
  }

  FieldTrialParamAssociator* params_associator =
      FieldTrialParamAssociator::GetInstance();

  using FeatureOverride = std::pair<std::string, OverrideEntry>;
  base::span<FeatureOverride> filtered_overrides(
      g_feature_list_instance->overrides_);
  if (!filter_prefix.empty()) {
    // If there is a filter prefix, then change the begin/end range to be the
    // range where the values are prefixed with the given prefix (overrides are
    // lexically sorted, so this will be a continuous range). This is
    // implemented as a binary search of the upper and lower bounds of the
    // override iterator, projecting each iterator value to just the
    // key, trimmed to the length of the prefix.
    DCHECK(std::ranges::is_sorted(
        filtered_overrides, std::less<>(),
        [](const FeatureOverride& entry) { return entry.first; }));
    filtered_overrides = std::ranges::equal_range(
        filtered_overrides, filter_prefix, std::less<>(),
        [filter_prefix](const FeatureOverride& entry) {
          return std::string_view(entry.first).substr(0, filter_prefix.size());
        });
  }
  for (const FeatureOverride& feature_override : filtered_overrides) {
    FieldTrial* field_trial = feature_override.second.field_trial;

    std::string trial_name;
    std::string group_name;
    FieldTrialParams params;
    if (field_trial) {
      trial_name = field_trial->trial_name();
      group_name = field_trial->group_name();
      params_associator->GetFieldTrialParams(field_trial, &params);
    }

    visitor.Visit(feature_override.first,
                  feature_override.second.overridden_state, params, trial_name,
                  group_name);
  }
}

// static
void FeatureList::RegisterFeatureAccess(
    const Feature& feature,
    Feature::FeatureStateCache logging_mask) {
  std::atomic_ref<Feature::FeatureStateCache> state =
      internal::GetFeatureStateCache(feature.tagged_state);
  Feature::FeatureStateCache expected = state.load(std::memory_order_relaxed);

  while ((expected & logging_mask) != logging_mask) {
    Feature::FeatureStateCache new_value = expected | logging_mask;
    // Note that compare_exchange_weak() will update `expected` if the value
    // doesn't match.
    if (state.compare_exchange_weak(expected, new_value,
                                    std::memory_order_relaxed,
                                    std::memory_order_relaxed)) {
      if ((logging_mask & internal::kCachedLogGeneralMask) &&
          (expected & internal::kCachedLogGeneralMask) == 0) {
        base::UmaHistogramSparse(
            "Variations.FeatureAccess",
            static_cast<int>(base::HashFieldTrialName(feature.name)));
      }
      if ((logging_mask & internal::kCachedLogEarlyMask) &&
          (expected & internal::kCachedLogEarlyMask) == 0) {
        base::UmaHistogramSparse(
            "Variations.FeatureAccessEarly",
            static_cast<int>(base::HashFieldTrialName(feature.name)));
      }
      return;
    }
  }
}

void FeatureList::FinalizeInitialization() {
  DCHECK(!initialized_);
  // Store the field trial list pointer for DCHECKing.
  field_trial_list_ = FieldTrialList::GetInstance();
  BuildTrialToFeaturesIndex();
  initialized_ = true;
}

void FeatureList::BuildTrialToFeaturesIndex() {
  // The index is built exactly once, from the final contents of `overrides_`.
  CHECK(!initialized_);
  CHECK(trial_to_features_.empty());

  for (const auto& [feature_name, override_entry] : overrides_) {
    if (!override_entry.field_trial) {
      continue;
    }
    trial_to_features_[override_entry.field_trial->trial_name()].push_back(
        feature_name);
  }

  overrides_size_when_indexed_ = overrides_.size();
}

bool FeatureList::IsFeatureEnabled(const Feature& feature) const {
  const Feature::FeatureStateCache cached_value =
      internal::GetFeatureStateCache(feature.tagged_state)
          .load(std::memory_order_relaxed);
  if (!FeatureIsRuntimeMutable(cached_value) &&
      (cached_value & internal::kCachingContextMask) == caching_context_) {
    return (cached_value & internal::kCachedResolvedEnabledMask) != 0;
  }
  return ResolveFeatureEnabledState(feature);
}

bool FeatureList::ResolveFeatureEnabledState(const Feature& feature) const {
  return IsFeatureEnabledForOverrideState(
      feature, GetOverrideStateImpl(feature, /*activate_trial=*/true));
}

bool FeatureList::IsFeatureEnabledForOverrideState(
    const Feature& feature,
    OverrideState overridden_state) const {
  // If marked as OVERRIDE_USE_DEFAULT, simply return the default state below.
  if (overridden_state != OVERRIDE_USE_DEFAULT) {
    return overridden_state == OVERRIDE_ENABLE_FEATURE;
  }

  const FeatureState default_state = feature.GetDefaultState();
  if (IsCountrySpecificFeatureState(default_state)) [[unlikely]] {
    const auto& restricted_feature =
        static_cast<const FeatureWithCountryRestriction&>(feature);
    switch (default_state) {
      case FEATURE_DISABLED_FOR_COUNTRIES:
        return !std::ranges::contains(restricted_feature.countries,
                                      variation_country_);
      case FEATURE_ENABLED_FOR_COUNTRIES:
        return std::ranges::contains(restricted_feature.countries,
                                     variation_country_);
      default:
        NOTREACHED();
    }
  }

  return default_state == FEATURE_ENABLED_BY_DEFAULT;
}

std::optional<bool> FeatureList::IsFeatureEnabledIfOverridden(
    const Feature& feature) const {
  OverrideState overridden_state = GetOverrideState(feature);

  // If marked as OVERRIDE_USE_DEFAULT, fall through to returning empty.
  if (overridden_state != OVERRIDE_USE_DEFAULT) {
    return overridden_state == OVERRIDE_ENABLE_FEATURE;
  }

  return std::nullopt;
}

FeatureList::OverrideState FeatureList::GetOverrideState(
    const Feature& feature) const {
  return GetOverrideStateImpl(feature, /*activate_trial=*/true);
}

FeatureList::OverrideState FeatureList::GetOverrideStateWithoutActivation(
    const Feature& feature,
    PassKey<metrics::RuntimeMutableFeaturesHandlerBase> pass_key) const {
  return GetOverrideStateImpl(feature, /*activate_trial=*/false);
}

FeatureList::OverrideState FeatureList::GetOverrideStateImpl(
    const Feature& feature,
    bool activate_trial) const {
  DCHECK(initialized_);
  Feature::FeatureStateCache current_cached_value =
      internal::GetFeatureStateCache(feature.tagged_state)
          .load(std::memory_order_relaxed);

  // If the feature is runtime mutable, then we need to check if there is a
  // runtime override state and use that if it exists.
  auto optional_runtime_override = MaybeGetRuntimeOverrideState(
      feature, current_cached_value, activate_trial);
  if (optional_runtime_override.has_value()) {
    return *optional_runtime_override;
  }

  // Fall through to using the static override state. We can use this, including
  // the cached state, because if a runtime-override does eventually get set,
  // it will be picked up by the logic above.
  const auto [cached_state, caching_context] =
      UnpackFeatureState(current_cached_value);

  // If the cached state is valid, use it.
  if (caching_context == caching_context_) {
    return cached_state;
  }

  // It is safe to defer these checks until after the cache check above:
  // `feature.tagged_state` points to storage unique to this `Feature` instance
  // and only gets populated with `caching_context_` after passing the checks
  // below on a cache miss. Any duplicate `Feature` definition with the same
  // `name` at a different address has its own state storage (initially
  // uncached), so its first query will also miss the cache and fail
  // `CheckFeatureIdentity()` below.
  DCHECK(IsValidFeatureOrFieldTrialName(feature.name)) << feature.name;
  DCHECK(CheckFeatureIdentity(feature))
      << feature.name
      << " has multiple definitions. Either it is defined more than once in "
         "code or (for component builds) the code is built into multiple "
         "components (shared libraries) without a corresponding export "
         "statement";

  // Otherwise, look up the static override state by feature name.
  const OverrideState state =
      GetOverrideStateByFeatureNameImpl(feature.name, activate_trial);

  // Update the cache with the override state ONLY if we are performing an
  // activating query.
  if (activate_trial) {
    const bool resolved_enabled =
        IsFeatureEnabledForOverrideState(feature, state);
    AtomicSetFeatureState(internal::GetFeatureStateCache(feature.tagged_state),
                          state, resolved_enabled, caching_context_);
  }

  return state;
}

std::optional<FeatureList::OverrideState>
FeatureList::MaybeGetRuntimeOverrideState(
    const Feature& feature,
    Feature::FeatureStateCache current_cached_value,
    bool activate_trial) const {
  const bool is_runtime_mutable = FeatureIsRuntimeMutable(current_cached_value);
  if (is_runtime_mutable) {
    CheckCalledOnValidSequence();
    // The feature is runtime-mutable, so we should use the override state if
    // it is set.
    auto it = runtime_mutable_overrides_.find(feature.name);
    CHECK(it != runtime_mutable_overrides_.end())
        << "Feature " << feature.name
        << " is marked as runtime-mutable but "
           "has no runtime override state. Has the runtime-mutability of the "
           "feature been enabled in this process using "
           "EnableRuntimeMutability(...)?";
    const auto& override_entry = it->second;
    DCHECK_EQ(&override_entry.feature.get(), &feature);
    if (override_entry.override_state.has_value()) {
      CHECK(override_entry.override_info);
      if (activate_trial) {
        override_entry.override_info->Activate();
      }
      return override_entry.override_state;
    }
  }

  return std::nullopt;
}

FeatureList::OverrideState FeatureList::GetOverrideStateByFeatureName(
    std::string_view feature_name) const {
  return GetOverrideStateByFeatureNameImpl(feature_name,
                                           /*activate_trial=*/true);
}

FeatureList::OverrideState FeatureList::GetOverrideStateByFeatureNameImpl(
    std::string_view feature_name,
    bool activate_trial) const {
  DCHECK(initialized_);
  DCHECK(IsValidFeatureOrFieldTrialName(feature_name)) << feature_name;

  // TODO: http://crbug.com/482450776 - This function is used for non-runtime-
  // mutable features and runtime-mutable features that have not yet had a
  // runtime-mutable override applied. We should consider removing the by-name
  // lookup for non-runtime-mutable features to simplify the logic and force all
  // clients to use the by-feature lookup, where the identity of the feature and
  // its runtime mutability state are checked.

  if (const OverrideEntry* entry =
          GetOverrideEntryByFeatureName(feature_name)) {
    // Activate the corresponding field trial, if necessary and requested.
    if (activate_trial && entry->field_trial) {
      entry->field_trial->Activate();
    }

    // TODO(asvitkine) Expand this section as more support is added.

    return entry->overridden_state;
  }
  // Otherwise, report that we want to use the default state.
  return OVERRIDE_USE_DEFAULT;
}

FieldTrial* FeatureList::GetAssociatedFieldTrial(const Feature& feature) const {
  DCHECK(initialized_);
  DCHECK(CheckFeatureIdentity(feature)) << feature.name;

  return GetAssociatedFieldTrialByFeatureName(feature.name);
}

const base::FeatureList::OverrideEntry*
FeatureList::GetOverrideEntryByFeatureName(std::string_view name) const {
  DCHECK(IsValidFeatureOrFieldTrialName(name)) << name;

  auto it = overrides_.find(name);
  if (it != overrides_.end()) {
    const OverrideEntry& entry = it->second;
    return &entry;
  }
  return nullptr;
}

FieldTrial* FeatureList::GetAssociatedFieldTrialByFeatureName(
    std::string_view name) const {
  DCHECK(initialized_);

  // TODO: http://crbug.com/482450776 - Add support for updated field trial
  // associations for runtime-mutable features

  if (const OverrideEntry* entry = GetOverrideEntryByFeatureName(name)) {
    return entry->field_trial;
  }
  return nullptr;
}

bool FeatureList::HasAssociatedFieldTrialByFeatureName(
    std::string_view name) const {
  DCHECK(!initialized_);

  const OverrideEntry* entry = GetOverrideEntryByFeatureName(name);
  return entry && entry->field_trial;
}

FieldTrial* FeatureList::GetEnabledFieldTrialByFeatureName(
    std::string_view name) const {
  DCHECK(initialized_);

  const base::FeatureList::OverrideEntry* entry =
      GetOverrideEntryByFeatureName(name);
  if (entry && entry->overridden_state == OVERRIDE_ENABLE_FEATURE) {
    return entry->field_trial;
  }
  return nullptr;
}

std::unique_ptr<FeatureList::Accessor> FeatureList::ConstructAccessor() {
  if (initialized_) {
    // This function shouldn't be called after initialization.
    NOTREACHED();
  }
  // Use new and WrapUnique because we want to restrict access to the Accessor's
  // constructor.
  return base::WrapUnique(new Accessor(this));
}

void FeatureList::RegisterOverridesFromCommandLine(
    const std::string& feature_list,
    OverrideState overridden_state) {
  for (const auto& value : SplitFeatureListString(feature_list)) {
    std::string_view feature_name = value;
    FieldTrial* trial = nullptr;

    // The entry may be of the form FeatureName<FieldTrialName - in which case,
    // this splits off the field trial name and associates it with the override.
    std::string::size_type pos = feature_name.find('<');
    if (pos != std::string::npos) {
      feature_name = std::string_view(value.data(), pos);
      trial = FieldTrialList::Find(value.substr(pos + 1));
      // If the below DCHECK fires, it means a non-existent trial name was
      // specified via the "Feature<Trial" command-line syntax.
      DCHECK(trial) << "trial='" << value.substr(pos + 1) << "' does not exist";
    }

    RegisterOverride(feature_name, overridden_state, trial);
  }
}

void FeatureList::RegisterOverride(std::string_view feature_name,
                                   OverrideState overridden_state,
                                   FieldTrial* field_trial,
                                   bool replace_use_default_overrides) {
  // Registering an override after initialization would make
  // `trial_to_features_` stale.
  CHECK(!initialized_);

  DCheckOverridesAllowed();
  if (field_trial) {
    DCHECK(IsValidFeatureOrFieldTrialName(field_trial->trial_name()))
        << field_trial->trial_name();
  }
  if (StartsWith(feature_name, "*")) {
    feature_name = feature_name.substr(1);
    overridden_state = OVERRIDE_USE_DEFAULT;
  }

  // When `replace_use_default_overrides` is true, if an `OVERRIDE_USE_DEFAULT`
  // entry exists, it should be replaced.
  if (replace_use_default_overrides) {
    auto found = overrides_.find(feature_name);
    if (found != overrides_.end() &&
        found->second.overridden_state == OVERRIDE_USE_DEFAULT) {
      // Also, keep the existing trial if a null trial was passed.
      auto* trial = field_trial ? field_trial : found->second.field_trial.get();
      found->second = OverrideEntry(overridden_state, trial);
      return;
    }
  }

  // Note: The semantics of try_emplace() is that it does not overwrite the
  // entry if one already exists for the key. Thus, only the first override for
  // a given feature name takes effect.
  overrides_.try_emplace(feature_name, overridden_state, field_trial);
}

void FeatureList::GetFeatureOverridesImpl(std::string* enable_overrides,
                                          std::string* disable_overrides,
                                          bool command_line_only,
                                          bool include_group_name) const {
  DCHECK(initialized_);

  // Check that the FieldTrialList this is associated with, if any, is the
  // active one. If not, it likely indicates that this FeatureList has override
  // entries from a freed FieldTrial, which may be caused by an incorrect test
  // set up.
  if (field_trial_list_) {
    DCHECK_EQ(field_trial_list_, FieldTrialList::GetInstance());
  }

  enable_overrides->clear();
  disable_overrides->clear();

  // Note: Since |overrides_| is a std::map, iteration will be in alphabetical
  // order. This is not guaranteed to users of this function, but is useful for
  // tests to assume the order.
  for (const auto& entry : overrides_) {
    if (command_line_only &&
        (entry.second.field_trial != nullptr ||
         entry.second.overridden_state == OVERRIDE_USE_DEFAULT)) {
      continue;
    }

    std::string* target_list = nullptr;
    switch (entry.second.overridden_state) {
      case OVERRIDE_USE_DEFAULT:
      case OVERRIDE_ENABLE_FEATURE:
        target_list = enable_overrides;
        break;
      case OVERRIDE_DISABLE_FEATURE:
        target_list = disable_overrides;
        break;
    }

    if (!target_list->empty()) {
      target_list->push_back(',');
    }
    if (entry.second.overridden_state == OVERRIDE_USE_DEFAULT) {
      target_list->push_back('*');
    }
    target_list->append(entry.first);
    if (entry.second.field_trial) {
      auto* const field_trial = entry.second.field_trial.get();
      target_list->push_back('<');
      target_list->append(field_trial->trial_name());
      if (include_group_name) {
        target_list->push_back('.');
        target_list->append(field_trial->GetGroupNameWithoutActivation());
      }
    }
  }
}

bool FeatureList::CheckFeatureIdentity(const Feature& feature) const {
  AutoLock auto_lock(feature_identity_tracker_lock_);

  auto [it, inserted] =
      feature_identity_tracker_.try_emplace(feature.name, &feature);
  // If it wasn't tracked yet, it is now registered; otherwise compare the
  // address of `feature` to the existing tracked entry.
  return inserted || it->second == &feature;
}

bool FeatureList::IsEarlyAccessInstance() const {
  return !allowed_feature_names_.empty();
}

bool FeatureList::AllowFeatureAccess(const Feature& feature) const {
  DCHECK(initialized_);
  // If this isn't an instance set with SetEarlyAccessInstance all features are
  // allowed to be checked.
  if (!IsEarlyAccessInstance()) {
    return true;
  }
  return allowed_feature_names_.contains(feature.name);
}

FeatureList::OverrideEntry::OverrideEntry(OverrideState overridden_state,
                                          FieldTrial* field_trial)
    : overridden_state(overridden_state),
      field_trial(field_trial),
      overridden_by_field_trial(field_trial != nullptr) {}

FeatureList::Accessor::Accessor(FeatureList* feature_list)
    : feature_list_(feature_list) {}

FeatureList::OverrideState FeatureList::Accessor::GetOverrideStateByFeatureName(
    std::string_view feature_name) {
  return feature_list_->GetOverrideStateByFeatureName(feature_name);
}

bool FeatureList::Accessor::GetParamsByFeatureName(
    std::string_view feature_name,
    FieldTrialParams* params) {
  base::FieldTrial* trial =
      feature_list_->GetAssociatedFieldTrialByFeatureName(feature_name);
  return FieldTrialParamAssociator::GetInstance()->GetFieldTrialParams(trial,
                                                                       params);
}

}  // namespace base
