// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/origin_gating/core/origin_gating_checker.h"

#include <optional>
#include <utility>
#include <variant>

#include "base/check.h"
#include "base/containers/map_util.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "base/functional/function_ref.h"
#include "base/notreached.h"
#include "base/task/bind_post_task.h"
#include "base/task/sequenced_task_runner.h"
#include "base/thread_annotations.h"
#include "base/types/expected_macros.h"
#include "base/types/pass_key.h"
#include "components/origin_gating/core/decision.h"
#include "components/origin_gating/core/decision_attribution.h"
#include "components/origin_gating/core/decision_source.h"
#include "components/origin_gating/core/gateable_event.h"
#include "components/origin_gating/core/gating_decision.h"
#include "components/origin_gating/core/origin_gating_cache.h"
#include "components/origin_gating/core/origin_gating_configuration.h"
#include "components/origin_gating/core/task_policy_config_slot.h"
#include "net/base/url_util.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/url_constants.h"

namespace origin_gating {

namespace {

void PostTask(base::OnceClosure closure) {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE,
                                                           std::move(closure));
}

// Wraps `callback` with `base::BindPostTaskToCurrentDefault` and runs
// `on_dropped` synchronously if the returned callback is destroyed without
// being invoked.
template <typename T>
base::OnceCallback<void(T)> WrapContinuationWithDropGuard(
    base::OnceCallback<void(T)> callback,
    base::OnceClosure on_dropped) {
  base::OnceCallback<void(T)> posted =
      base::BindPostTaskToCurrentDefault(std::move(callback));
  return base::BindOnce(
      [](base::OnceCallback<void(T)> posted,
         base::ScopedClosureRunner drop_guard, T arg) {
        drop_guard.ReplaceClosure(base::DoNothing());
        std::move(posted).Run(std::move(arg));
      },
      std::move(posted), base::ScopedClosureRunner(std::move(on_dropped)));
}

Decision EvaluateAllowSameOrigin(const url::Origin& source,
                                 const url::Origin& destination) {
  return source.IsSameOriginWith(destination) ? Decision::kAllowed
                                              : Decision::kNoDecision;
}

Decision EvaluateAllowHttpLocalhost(const GURL& destination) {
  return destination.is_valid() && net::IsLocalhost(destination) &&
                 destination.SchemeIsHTTPOrHTTPS()
             ? Decision::kAllowed
             : Decision::kNoDecision;
}

Decision EvaluateAllowAboutBlank(const GURL& destination) {
  return destination.is_valid() && destination.IsAboutBlank()
             ? Decision::kAllowed
             : Decision::kNoDecision;
}

Decision EvaluateForbidNonLocalhostIpAddress(const GURL& destination) {
  return destination.HostIsIPAddress() && !net::IsLocalhost(destination)
             ? Decision::kBlocked
             : Decision::kNoDecision;
}

Decision EvaluateRequireHttpsOrLocalhost(const GURL& destination) {
  if (!destination.is_valid()) {
    return Decision::kBlocked;
  }
  if (destination.SchemeIs(url::kHttpsScheme)) {
    return Decision::kNoDecision;
  }
  return net::IsLocalhost(destination) && destination.SchemeIs(url::kHttpScheme)
             ? Decision::kNoDecision
             : Decision::kBlocked;
}

Decision EvaluateRequireHttpsOrHttp(const GURL& destination) {
  return destination.is_valid() && destination.SchemeIsHTTPOrHTTPS()
             ? Decision::kNoDecision
             : Decision::kBlocked;
}

DecisionAttribution MakeAttribution(DecisionSource source) {
  return DecisionAttribution(source);
}

DecisionAttribution MakeAttribution(const CustomPredicate& predicate) {
  return DecisionAttribution(predicate.attribution());
}

Decision EvaluateTaskPolicyConfig(
    const TaskPolicyConfigSlot& config_slot,
    const GateableEvent& event,
    const std::optional<url::Origin>& source_origin,
    const url::Origin& destination_origin) {
  if (!config_slot.has_value()) {
    return Decision::kNoDecision;
  }
  const TaskPolicyConfig& config = config_slot.value();
  if (const PageActionEvent* page_action = event.GetIfPageAction()) {
    return config.IsActuationAllowed(destination_origin, page_action->tool)
               ? Decision::kAllowed
               : Decision::kBlocked;
  }

  CHECK(source_origin.has_value());
  return config.IsNavigationAllowed(*source_origin, destination_origin)
             ? Decision::kAllowed
             : Decision::kBlocked;
}

}  // namespace

OriginGatingChecker::ActiveEvaluation::ActiveEvaluation(
    std::unique_ptr<GatingDecisionContext> context,
    GateableEvent event,
    std::optional<url::Origin> source_origin,
    url::Origin destination_origin,
    GatingDecisionCallback callback)
    : context(std::move(context)),
      event(std::move(event)),
      source_origin(std::move(source_origin)),
      destination_origin(std::move(destination_origin)),
      callback(std::move(callback)) {}

OriginGatingChecker::ActiveEvaluation::ActiveEvaluation(ActiveEvaluation&&) =
    default;

OriginGatingChecker::ActiveEvaluation&
OriginGatingChecker::ActiveEvaluation::operator=(ActiveEvaluation&&) = default;

OriginGatingChecker::ActiveEvaluation::~ActiveEvaluation() = default;

// static
std::unique_ptr<OriginGatingChecker> OriginGatingChecker::CreateForTesting(
    base::WeakPtr<Delegate> delegate,
    OriginGatingConfiguration config) {
  return std::make_unique<OriginGatingChecker>(
      base::PassKey<OriginGatingChecker>(), delegate, std::move(config));
}

OriginGatingChecker::OriginGatingChecker(base::PassKey<OriginGatingChecker>,
                                         base::WeakPtr<Delegate> delegate,
                                         OriginGatingConfiguration config)
    : OriginGatingChecker(delegate, std::move(config)) {}

OriginGatingChecker::OriginGatingChecker(base::PassKey<OriginGatingService>,
                                         base::WeakPtr<Delegate> delegate,
                                         OriginGatingConfiguration config)
    : OriginGatingChecker(delegate, std::move(config)) {}

OriginGatingChecker::OriginGatingChecker(base::WeakPtr<Delegate> delegate,
                                         OriginGatingConfiguration config)
    : delegate_(delegate),
      config_(std::move(config)),
      cache_(config_.cache_scope().transform(
          [](OriginGatingCache::CacheScope scope) {
            return OriginGatingCache(scope);
          })) {}

OriginGatingChecker::~OriginGatingChecker() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  weak_ptr_factory_.InvalidateWeakPtrs();
  // Move out before destroying so evaluation destructors observe an empty map
  // if they reenter.
  auto evaluations = std::move(active_evaluations_);
}

base::OnceClosure OriginGatingChecker::ComputeGatingDecision(
    std::unique_ptr<GatingDecisionContext> context,
    GateableEvent event,
    GatingDecisionCallback callback) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  std::optional<url::Origin> source_origin =
      event.source() ? std::make_optional(url::Origin::Create(*event.source()))
                     : std::nullopt;
  url::Origin destination_origin = url::Origin::Create(event.destination());
  const EvaluationId id = evaluation_id_generator_.GenerateNextId();
  auto [it, inserted] = active_evaluations_.try_emplace(
      id, std::move(context), std::move(event), std::move(source_origin),
      std::move(destination_origin), std::move(callback));
  CHECK(inserted);

  // Bind a span explicitly rather than `config_.predicates()` directly, which
  // would copy the vector into the callback's bind state and leave a dangling
  // span once `EvaluatePredicates` returns across async hops.
  PostTask(base::BindOnce(&OriginGatingChecker::EvaluatePredicates,
                          weak_ptr_factory_.GetWeakPtr(), id,
                          base::span(config_.predicates())));
  return base::BindOnce(&OriginGatingChecker::CancelEvaluation,
                        weak_ptr_factory_.GetWeakPtr(), id);
}

void OriginGatingChecker::EvaluatePredicates(
    EvaluationId id,
    base::span<const PredicateConfiguration> pending_predicates) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!active_evaluations_.contains(id)) {
    return;
  }
  if (!delegate_) {
    CancelEvaluation(id);
    return;
  }

  base::WeakPtr<OriginGatingChecker> weak_this = weak_ptr_factory_.GetWeakPtr();
  for (size_t i = 0; i < pending_predicates.size(); ++i) {
    const PredicateConfiguration& predicate_config = pending_predicates[i];
    if (!predicate_config.AppliesTo(active_evaluations_.at(id).event.type())) {
      continue;
    }

    ASSIGN_OR_RETURN(
        Decision decision,
        std::visit(
            [&](auto&& predicate) VALID_CONTEXT_REQUIRED(sequence_checker_) {
              return EvaluateSinglePredicate(id, pending_predicates.subspan(i),
                                             predicate);
            },
            predicate_config.predicate()),
        [] {});

    // A synchronous predicate may destroy this checker (invalidating
    // `pending_predicates`), cancel `id`, or invalidate `delegate_`.
    if (!weak_this || !active_evaluations_.contains(id)) {
      return;
    }
    if (!delegate_) {
      CancelEvaluation(id);
      return;
    }

    DecisionAttribution attribution =
        std::visit([](auto&& predicate) { return MakeAttribution(predicate); },
                   predicate_config.predicate());
    if (ProcessDecision(id, std::move(attribution), decision)) {
      return;
    }
  }

  RunActionOrGetUserConfirmationInfo(
      id, /*pending_predicates=*/{},
      [&]() VALID_CONTEXT_REQUIRED(sequence_checker_) {
        if (!delegate_) {
          CancelEvaluation(id);
          return;
        }
        ActiveEvaluation& evaluation = active_evaluations_.at(id);
        GatingDecisionContext* raw_context = evaluation.context.get();
        GateableEvent event = evaluation.event;
        bool requires_user_confirmation =
            evaluation.requires_user_confirmation.value();
        delegate_->OnNoVerdict(
            raw_context, event, requires_user_confirmation,
            WrapContinuationWithDropGuard(
                base::BindOnce(&OriginGatingChecker::OnNoVerdictAnswer,
                               weak_ptr_factory_.GetWeakPtr(), id),
                base::BindOnce(&OriginGatingChecker::CancelEvaluation,
                               weak_ptr_factory_.GetWeakPtr(), id)));
      });
}

std::optional<Decision> OriginGatingChecker::EvaluateSinglePredicate(
    EvaluationId id,
    base::span<const PredicateConfiguration> current_and_rest,
    DecisionSource decision_source) {
  ActiveEvaluation& evaluation = active_evaluations_.at(id);
  switch (decision_source) {
    case DecisionSource::kAllowSameOrigin:
      CHECK(evaluation.source_origin.has_value());
      return EvaluateAllowSameOrigin(*evaluation.source_origin,
                                     evaluation.destination_origin);
    case DecisionSource::kAllowHttpLocalhost:
      return EvaluateAllowHttpLocalhost(evaluation.event.destination());
    case DecisionSource::kAllowAboutBlank:
      return EvaluateAllowAboutBlank(evaluation.event.destination());
    case DecisionSource::kCacheWithUserConfirmation:
      return IsCachedWithUserConfirmation(evaluation.destination_origin);
    case DecisionSource::kCacheWithoutUserConfirmation: {
      std::optional<Decision> decision;
      RunActionOrGetUserConfirmationInfo(
          id, current_and_rest,
          [&]() VALID_CONTEXT_REQUIRED(sequence_checker_) {
            ActiveEvaluation& eval = active_evaluations_.at(id);
            decision = !eval.requires_user_confirmation.value() && cache_ &&
                               cache_->IsNavigationAllowed(
                                   eval.source_origin.value_or(url::Origin()),
                                   eval.destination_origin)
                           ? Decision::kAllowed
                           : Decision::kNoDecision;
          });
      return decision;
    }
    case DecisionSource::kEnterprisePolicy: {
      CHECK(delegate_);
      GURL destination = evaluation.event.destination();
      delegate_->EvaluateEnterprisePolicy(
          destination,
          WrapContinuationWithDropGuard(
              base::BindOnce(&OriginGatingChecker::OnEnterprisePolicyVerdict,
                             weak_ptr_factory_.GetWeakPtr(), id,
                             current_and_rest.subspan(1U),
                             DecisionAttribution(decision_source)),
              base::BindOnce(&OriginGatingChecker::CancelEvaluation,
                             weak_ptr_factory_.GetWeakPtr(), id)));
      return std::nullopt;
    }
    case DecisionSource::kForbidNonLocalhostIpAddress:
      return EvaluateForbidNonLocalhostIpAddress(
          evaluation.event.destination());
    case DecisionSource::kRequireHttpsOrLocalhost:
      return EvaluateRequireHttpsOrLocalhost(evaluation.event.destination());
    case DecisionSource::kRequireHttpsOrHttp:
      return EvaluateRequireHttpsOrHttp(evaluation.event.destination());
    case DecisionSource::kBlockByTaskPolicyConfig:
      return EvaluateTaskPolicyConfigWithCache(evaluation) == Decision::kBlocked
                 ? Decision::kBlocked
                 : Decision::kNoDecision;
    case DecisionSource::kAllowByTaskPolicyConfig:
      return EvaluateTaskPolicyConfigWithCache(evaluation) == Decision::kAllowed
                 ? Decision::kAllowed
                 : Decision::kNoDecision;
    case DecisionSource::kNoVerdict:
      // This is an internal/fallback decision source and is not an
      // executable predicate. OriginGatingConfiguration's
      // constructor guarantees that this is never present in the
      // predicates list, making this block unreachable.
      NOTREACHED();
  }
  NOTREACHED();
}

std::optional<Decision> OriginGatingChecker::EvaluateSinglePredicate(
    EvaluationId id,
    base::span<const PredicateConfiguration> current_and_rest,
    const CustomPredicate& custom_predicate) {
  ActiveEvaluation& evaluation = active_evaluations_.at(id);
  GatingDecisionContext* raw_context = evaluation.context.get();
  GateableEvent event = evaluation.event;
  return std::visit(
      absl::Overload{
          [&](const CustomPredicate::AsyncPredicate& predicate)
              VALID_CONTEXT_REQUIRED(
                  sequence_checker_) -> std::optional<Decision> {
                predicate.Run(
                    raw_context, event,
                    WrapContinuationWithDropGuard(
                        base::BindOnce(
                            &OriginGatingChecker::OnEvaluatedAsyncPredicate,
                            weak_ptr_factory_.GetWeakPtr(), id,
                            current_and_rest.subspan(1U),
                            MakeAttribution(custom_predicate)),
                        base::BindOnce(&OriginGatingChecker::CancelEvaluation,
                                       weak_ptr_factory_.GetWeakPtr(), id)));
                return std::nullopt;
              },
          [&](const CustomPredicate::SyncPredicate& predicate)
              -> std::optional<Decision> {
            return predicate.Run(raw_context, event);
          },
      },
      custom_predicate.predicate());
}

void OriginGatingChecker::OnEvaluatedAsyncPredicate(
    EvaluationId id,
    base::span<const PredicateConfiguration> pending_predicates,
    DecisionAttribution attribution,
    Decision decision) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  if (!active_evaluations_.contains(id)) {
    return;
  }

  if (ProcessDecision(id, std::move(attribution), decision)) {
    return;
  }

  EvaluatePredicates(id, pending_predicates);
}

void OriginGatingChecker::OnEnterprisePolicyVerdict(
    EvaluationId id,
    base::span<const PredicateConfiguration> pending_predicates,
    DecisionAttribution attribution,
    Delegate::DecisionWithMetadata verdict) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ActiveEvaluation* evaluation = base::FindOrNull(active_evaluations_, id);
  if (!evaluation) {
    return;
  }
  if (verdict.decision == Decision::kAllowed && !verdict.bypass_cache) {
    AllowNavigationTo(evaluation->destination_origin,
                      /*is_user_confirmed=*/false);
  }
  OnEvaluatedAsyncPredicate(id, pending_predicates, std::move(attribution),
                            verdict.decision);
}

bool OriginGatingChecker::ProcessDecision(EvaluationId id,
                                          DecisionAttribution attribution,
                                          Decision decision) {
  switch (decision) {
    case Decision::kAllowed:
      FinishEvaluation(id, GatingDecision{
                               .is_allowed = true,
                               .attribution = std::move(attribution),
                           });
      return true;
    case Decision::kBlocked:
      FinishEvaluation(id, GatingDecision{
                               .is_allowed = false,
                               .attribution = std::move(attribution),
                           });
      return true;
    case Decision::kNoDecision:
      return false;
  }
  NOTREACHED();
}

void OriginGatingChecker::OnUserConfirmationRequiredAnswer(
    EvaluationId id,
    base::span<const PredicateConfiguration> pending_predicates,
    bool requires_user_confirmation) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ActiveEvaluation* evaluation = base::FindOrNull(active_evaluations_, id);
  if (!evaluation) {
    return;
  }
  evaluation->requires_user_confirmation = requires_user_confirmation;
  EvaluatePredicates(id, pending_predicates);
}

void OriginGatingChecker::OnNoVerdictAnswer(EvaluationId id,
                                            Delegate::NoVerdictResult result) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  ActiveEvaluation* evaluation = base::FindOrNull(active_evaluations_, id);
  if (!evaluation) {
    return;
  }

  if (result.is_allowed && !result.bypass_cache) {
    AllowNavigationTo(evaluation->destination_origin, result.did_prompt_user);
  }

  FinishEvaluation(
      id, GatingDecision{
              .is_allowed = result.is_allowed,
              .attribution = DecisionAttribution(DecisionSource::kNoVerdict),
          });
}

void OriginGatingChecker::RunActionOrGetUserConfirmationInfo(
    EvaluationId id,
    base::span<const PredicateConfiguration> pending_predicates,
    base::FunctionRef<void()> action) {
  ActiveEvaluation& evaluation = active_evaluations_.at(id);
  if (evaluation.requires_user_confirmation.has_value()) {
    return action();
  }
  if (!delegate_) {
    CancelEvaluation(id);
    return;
  }
  GatingDecisionContext* raw_context = evaluation.context.get();
  GateableEvent event = evaluation.event;
  delegate_->DoesOriginRequireUserConfirmation(
      raw_context, event,
      WrapContinuationWithDropGuard(
          base::BindOnce(&OriginGatingChecker::OnUserConfirmationRequiredAnswer,
                         weak_ptr_factory_.GetWeakPtr(), id,
                         pending_predicates),
          base::BindOnce(&OriginGatingChecker::CancelEvaluation,
                         weak_ptr_factory_.GetWeakPtr(), id)));
}

std::optional<OriginGatingChecker::ActiveEvaluation>
OriginGatingChecker::TakeEvaluation(EvaluationId id) {
  auto it = active_evaluations_.find(id);
  if (it == active_evaluations_.end()) {
    return std::nullopt;
  }
  // Extract before erasing so destroying `context` or running `callback` cannot
  // observe a partially erased map entry if it reenters `this`.
  ActiveEvaluation evaluation = std::move(it->second);
  active_evaluations_.erase(it);
  return evaluation;
}

void OriginGatingChecker::FinishEvaluation(EvaluationId id,
                                           GatingDecision decision) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (std::optional<ActiveEvaluation> evaluation = TakeEvaluation(id)) {
    std::move(evaluation->callback)
        .Run(std::move(evaluation->context), std::move(decision));
  }
}

void OriginGatingChecker::CancelEvaluation(EvaluationId id) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  TakeEvaluation(id);
}

Decision OriginGatingChecker::IsCachedWithUserConfirmation(
    const url::Origin& origin) const {
  return cache_ && cache_->IsNavigationConfirmedByUser(origin)
             ? Decision::kAllowed
             : Decision::kNoDecision;
}

Decision OriginGatingChecker::EvaluateTaskPolicyConfigWithCache(
    ActiveEvaluation& evaluation) const {
  if (!evaluation.task_policy_config_decision.has_value()) {
    evaluation.task_policy_config_decision = EvaluateTaskPolicyConfig(
        task_policy_config_slot_, evaluation.event, evaluation.source_origin,
        evaluation.destination_origin);
  }
  return evaluation.task_policy_config_decision.value();
}

}  // namespace origin_gating
