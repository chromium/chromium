// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_ORIGIN_GATING_CORE_ORIGIN_GATING_CHECKER_H_
#define COMPONENTS_ORIGIN_GATING_CORE_ORIGIN_GATING_CHECKER_H_

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/callback.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/thread_annotations.h"
#include "base/types/pass_key.h"
#include "components/origin_gating/core/decision.h"
#include "components/origin_gating/core/decision_attribution.h"
#include "components/origin_gating/core/decision_source.h"
#include "components/origin_gating/core/gateable_event.h"
#include "components/origin_gating/core/gating_decision.h"
#include "components/origin_gating/core/origin_gating_cache.h"
#include "components/origin_gating/core/origin_gating_configuration.h"
#include "components/origin_gating/core/task_policy_config_slot.h"
#include "url/gurl.h"
#include "url/origin.h"

namespace origin_gating {

class OriginGatingService;

// Evaluates origin gating decisions for navigations and page actions against a
// configured pipeline of predicates and embedder delegate callbacks.
//
// NOTE: When configured with cache predicates (`kCacheWithUserConfirmation` or
// `kCacheWithoutUserConfirmation`), this is a stateful object that caches
// approved origins across evaluations. Its registration should therefore be
// scoped to a single logical "task" rather than shared globally across
// unrelated tasks.
class OriginGatingChecker {
 public:
  // Pure virtual interface for embedder-specific checks.
  class Delegate {
   public:
    virtual ~Delegate() = default;

    struct NoVerdictResult {
      bool is_allowed;
      bool did_prompt_user;
      // When true, the checker does not persist this allow decision to the
      // cache. Delegates set this for events whose result should not be
      // remembered (e.g. a provisional navigation request/redirect
      // destination). Ignored when `is_allowed` is false.
      bool bypass_cache = false;
    };

    using DoesOriginRequireUserConfirmationCallback =
        base::OnceCallback<void(bool)>;
    // Evaluates whether the given event requires confirmation from the user.
    // Invokes the callback with the result.
    virtual void DoesOriginRequireUserConfirmation(
        GatingDecisionContext* context,
        const GateableEvent& event,
        DoesOriginRequireUserConfirmationCallback callback) const = 0;

    struct DecisionWithMetadata {
      Decision decision;
      // When true, the checker does not persist this decision to the cache.
      bool bypass_cache = false;
    };

    using EvaluateEnterprisePolicyCallback =
        base::OnceCallback<void(DecisionWithMetadata)>;
    // Evaluates `destination` against an embedder-specific enterprise policy.
    // Invokes the callback with `kAllowed`/`kBlocked` when the policy
    // explicitly allows/blocks the destination, or `kNoDecision` otherwise.
    // Backs `DecisionSource::kEnterprisePolicy`.
    virtual void EvaluateEnterprisePolicy(
        const GURL& destination,
        EvaluateEnterprisePolicyCallback callback) const = 0;

    // Defers the final decision from the OriginGatingChecker to the delegate.
    virtual void OnNoVerdict(
        GatingDecisionContext* context,
        const GateableEvent& event,
        bool requires_user_confirmation,
        base::OnceCallback<void(NoVerdictResult)> callback) = 0;
  };

  static std::unique_ptr<OriginGatingChecker> CreateForTesting(
      base::WeakPtr<Delegate> delegate,
      OriginGatingConfiguration config);

  OriginGatingChecker(base::PassKey<OriginGatingChecker>,
                      base::WeakPtr<Delegate> delegate,
                      OriginGatingConfiguration config);
  OriginGatingChecker(base::PassKey<OriginGatingService>,
                      base::WeakPtr<Delegate> delegate,
                      OriginGatingConfiguration config);
  ~OriginGatingChecker();

  OriginGatingChecker(const OriginGatingChecker&) = delete;
  OriginGatingChecker& operator=(const OriginGatingChecker&) = delete;

  // Evaluates a navigation/actuation asynchronously on the current sequence.
  // `event` selects which predicates apply. Neither predicates, delegate
  // methods, nor `callback` are invoked synchronously during this call.
  void ComputeGatingDecision(std::unique_ptr<GatingDecisionContext> context,
                             GateableEvent event,
                             GatingDecisionCallback callback);

  // Exposes mutation methods to manage allowed origins in the cache. No-op if
  // `config_` does not include any predicates that consult the cache.
  void AllowNavigationTo(url::Origin origin, bool is_user_confirmed) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (cache_) {
      cache_->AllowNavigationTo(std::move(origin), is_user_confirmed);
    }
  }
  void AllowNavigationTo(const absl::flat_hash_set<url::Origin>& origins) {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (cache_) {
      cache_->AllowNavigationTo(origins);
    }
  }

  OriginGatingCache::SizeMetrics GetCacheSizeMetrics() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    if (cache_) {
      return cache_->GetSizeMetrics();
    }
    return {};
  }

  // Returns references to the task policy config slot.
  const TaskPolicyConfigSlot& task_policy_config_slot() const {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return task_policy_config_slot_;
  }
  TaskPolicyConfigSlot& task_policy_config_slot() {
    DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
    return task_policy_config_slot_;
  }

 private:
  OriginGatingChecker(base::WeakPtr<Delegate> delegate,
                      OriginGatingConfiguration config);

  // Holds state related to a particular invocation of `ComputeGatingDecision`.
  struct EvaluationState {
    // Provided by the caller.
    GateableEvent event;
    // Provided by the caller. Nullopt if no source GURL was provided.
    std::optional<url::Origin> source_origin;
    // Provided by the caller.
    url::Origin destination_origin;
    // Whether the event requires user confirmation. Nullopt if this has not
    // been computed yet.
    std::optional<bool> requires_user_confirmation;
    // The decision from the TaskPolicyConfig, or `kNoDecision` if there is
    // no config. This is `std::nullopt` until a predicate that involves the
    // TaskPolicyConfig is consulted.
    std::optional<Decision> task_policy_config_decision;
  };

  void EvaluatePredicates(
      std::unique_ptr<GatingDecisionContext> context,
      base::span<const PredicateConfiguration> pending_predicates,
      EvaluationState state,
      GatingDecisionCallback callback);

  // Evaluates a single DecisionSource predicate, if possible. Returns
  // std::nullopt if the predicate requires async work and control flow will
  // resume later. Otherwise, returns the outcome of the predicate.
  std::optional<Decision> EvaluateSinglePredicate(
      std::unique_ptr<GatingDecisionContext>& context,
      base::span<const PredicateConfiguration> current_and_rest,
      DecisionSource decision_source,
      EvaluationState& state,
      GatingDecisionCallback& callback)
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  // Evaluates a single CustomPredicate, if possible. Returns std::nullopt if
  // the predicate requires async work and control flow will resume later.
  // Otherwise, returns the outcome of the predicate.
  std::optional<Decision> EvaluateSinglePredicate(
      std::unique_ptr<GatingDecisionContext>& context,
      base::span<const PredicateConfiguration> current_and_rest,
      const CustomPredicate& custom_predicate,
      EvaluationState& state,
      GatingDecisionCallback& callback);

  void OnEvaluatedAsyncPredicate(
      std::unique_ptr<GatingDecisionContext> context,
      base::span<const PredicateConfiguration> pending_predicates,
      DecisionAttribution attribution,
      EvaluationState state,
      GatingDecisionCallback callback,
      Decision decision);

  void OnEnterprisePolicyVerdict(
      std::unique_ptr<GatingDecisionContext> context,
      base::span<const PredicateConfiguration> pending_predicates,
      DecisionAttribution attribution,
      EvaluationState state,
      GatingDecisionCallback callback,
      Delegate::DecisionWithMetadata verdict);

  void OnUserConfirmationRequiredAnswer(
      std::unique_ptr<GatingDecisionContext> context,
      base::span<const PredicateConfiguration> pending_predicates,
      EvaluationState state,
      GatingDecisionCallback callback,
      bool requires_user_confirmation);

  void OnNoVerdictAnswer(std::unique_ptr<GatingDecisionContext> context,
                         EvaluationState state,
                         GatingDecisionCallback callback,
                         Delegate::NoVerdictResult result);

  // Runs the given FunctionRef if the `input.requires_user_confirmation` field
  // is non-nullopt; otherwise queries the delegate and resumes via
  // `EvaluatePredicates`.
  void RunActionOrGetUserConfirmationInfo(
      std::unique_ptr<GatingDecisionContext>& context,
      base::span<const PredicateConfiguration> pending_predicates,
      EvaluationState& state,
      GatingDecisionCallback& callback,
      base::FunctionRef<void()> action);

  // Predicate that returns `kAllowed` if `destination` is in the cache with
  // user confirmation; `kNoDecision` otherwise.
  Decision IsCachedWithUserConfirmation(const url::Origin& origin) const
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  Decision EvaluateTaskPolicyConfigWithCache(EvaluationState& state) const
      VALID_CONTEXT_REQUIRED(sequence_checker_);

  SEQUENCE_CHECKER(sequence_checker_);
  const base::WeakPtr<Delegate> delegate_ GUARDED_BY_CONTEXT(sequence_checker_);
  OriginGatingConfiguration config_ GUARDED_BY_CONTEXT(sequence_checker_);
  // Cache for origin gating decisions. This is nullopt if the list of
  // predicates never consults the cache.
  std::optional<OriginGatingCache> cache_ GUARDED_BY_CONTEXT(sequence_checker_);
  TaskPolicyConfigSlot task_policy_config_slot_
      GUARDED_BY_CONTEXT(sequence_checker_);
  base::WeakPtrFactory<OriginGatingChecker> weak_ptr_factory_
      GUARDED_BY_CONTEXT(sequence_checker_){this};
};

}  // namespace origin_gating

#endif  // COMPONENTS_ORIGIN_GATING_CORE_ORIGIN_GATING_CHECKER_H_
