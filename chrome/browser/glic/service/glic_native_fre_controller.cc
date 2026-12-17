// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/glic/service/glic_native_fre_controller.h"

#include <optional>
#include <string>

#include "build/build_config.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"

#if BUILDFLAG(IS_ANDROID)
#include <utility>
#include <variant>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/service/glic_ui_types.h"
#include "chrome/browser/glic/service/metrics/glic_instance_metrics.h"
#include "chrome/browser/profiles/profile.h"
#endif

namespace glic {

#if BUILDFLAG(IS_ANDROID)
namespace {

bool IsReshow(const ShowOptions& options) {
  return options.invocation_source ==
             mojom::InvocationSource::kReshowInactive ||
         options.is_reshow_from_inactive;
}

}  // namespace
#endif  // BUILDFLAG(IS_ANDROID)

GlicNativeFreController::GlicNativeFreController(
    Profile& profile,
    GlicEnabling& enabling,
    GlicInstanceMetrics& instance_metrics,
    Delegate& delegate)
#if BUILDFLAG(IS_ANDROID)
    : profile_(profile),
      enabling_(enabling),
      instance_metrics_(instance_metrics),
      delegate_(delegate)
#endif
{
}

GlicNativeFreController::~GlicNativeFreController() = default;

void GlicNativeFreController::OnShowInactiveSidePanel(ShowOptions& options) {
#if BUILDFLAG(IS_ANDROID)
  if (delegate_->HasActiveEmbedder()) {
    return;
  }
  const bool is_reshow = IsReshow(options);
  const bool is_unconsented = !GlicEnabling::HasConsentedForProfile(&*profile_);
  if (std::holds_alternative<Promoted>(state_) && is_reshow &&
      options.fre_override == mojom::FreOverride::kUnspecified) {
    if (!is_unconsented ||
        !GlicEnabling::IsProfileEligibleForNativeFre(&*profile_)) {
      DisarmPromotedInactive(options, mojom::FreOverride::kUnspecified);
    }
    return;
  }
  const bool was_promoted = std::holds_alternative<Promoted>(state_);
  const bool arm_waiting = ResolveForShow(options);
  if (arm_waiting) {
    if (was_promoted) {
      DisarmPromotedInactive(options, mojom::FreOverride::kUnspecified);
    }
    ArmWaiting(options);
  } else if (options.fre_override == mojom::FreOverride::kNativeFre &&
             is_unconsented && !std::holds_alternative<Active>(state_)) {
    PromoteInactive(options.invocation_source, options.prompt_suggestion);
  } else if (was_promoted && !std::holds_alternative<Promoted>(state_)) {
    DisarmPromotedInactive(options, is_unconsented
                                        ? options.fre_override
                                        : mojom::FreOverride::kUnspecified);
  }
#endif
}

bool GlicNativeFreController::OnShowAlreadyActive(ShowOptions& options) {
#if BUILDFLAG(IS_ANDROID)
  if (ResolveForShow(options)) {
    ArmWaiting(options);
    return false;
  }
  if (options.fre_override == mojom::FreOverride::kNativeFre &&
      !std::holds_alternative<Active>(state_) &&
      !GlicEnabling::HasConsentedForProfile(&*profile_) &&
      !delegate_->HasPrimaryWebClient()) {
    PromoteActive(options.invocation_source, options.prompt_suggestion);
    return true;
  }
#endif
  return false;
}

bool GlicNativeFreController::ResolveForShow(ShowOptions& options) {
#if BUILDFLAG(IS_ANDROID)
  const bool is_unconsented = !GlicEnabling::HasConsentedForProfile(&*profile_);
  const bool native_fre_active = std::holds_alternative<Active>(state_);
  const bool is_promoted = std::holds_alternative<Promoted>(state_);
  const bool is_reshow = IsReshow(options);
  const bool is_unspecified =
      options.fre_override == mojom::FreOverride::kUnspecified;
  if ((is_reshow && is_promoted && is_unspecified) ||
      (options.defer_native_fre_until_ready &&
       GlicEnabling::IsReadyForProfile(&*profile_))) {
    if (is_unconsented &&
        (is_promoted || native_fre_active ||
         !delegate_->HasPrimaryWebClient()) &&
        GlicEnabling::IsProfileEligibleForNativeFre(&*profile_)) {
      options.fre_override = mojom::FreOverride::kNativeFre;
    }
    if (!native_fre_active) {
      state_ = std::monostate{};
    }
  } else if (is_reshow && native_fre_active && is_unconsented &&
             is_unspecified) {
    options.fre_override = mojom::FreOverride::kNativeFre;
  } else if (options.defer_native_fre_until_ready) {
    return true;
  } else if (!is_reshow && !native_fre_active) {
    state_ = std::monostate{};
  }
#endif
  return false;
}

void GlicNativeFreController::OnShowingActive(const ShowOptions& options,
                                              bool arm_waiting) {
#if BUILDFLAG(IS_ANDROID)
  if (options.fre_override == mojom::FreOverride::kNativeFre &&
      !GlicEnabling::HasConsentedForProfile(&*profile_)) {
    state_ = Active{};
  } else if (arm_waiting) {
    ArmWaiting(options);
  } else if (!std::holds_alternative<Waiting>(state_)) {
    state_ = std::monostate{};
  }
#endif
}

void GlicNativeFreController::OnReshownActive() {
#if BUILDFLAG(IS_ANDROID)
  if (std::holds_alternative<Active>(state_)) {
    instance_metrics_->OnDeferredNativeFreShown();
  }
#endif
}

void GlicNativeFreController::Reset() {
#if BUILDFLAG(IS_ANDROID)
  state_ = std::monostate{};
#endif
}

void GlicNativeFreController::OnEmbedderClosed(bool is_active_embedder) {
#if BUILDFLAG(IS_ANDROID)
  if (is_active_embedder || !delegate_->HasActiveEmbedder()) {
    Reset();
  }
#endif
}

void GlicNativeFreController::OnNativeFreAccepted() {
#if BUILDFLAG(IS_ANDROID)
  Reset();
#endif
}

mojom::FreOverride GlicNativeFreController::ResolveFreOverride(
    mojom::FreOverride fre_override) const {
#if BUILDFLAG(IS_ANDROID)
  if (fre_override == mojom::FreOverride::kUnspecified &&
      (std::holds_alternative<Active>(state_) ||
       std::holds_alternative<Promoted>(state_)) &&
      !GlicEnabling::HasConsentedForProfile(&*profile_)) {
    return mojom::FreOverride::kNativeFre;
  }
#endif
  return fre_override;
}

#if BUILDFLAG(IS_ANDROID)
void GlicNativeFreController::ArmWaiting(const ShowOptions& options) {
  if (auto* waiting = std::get_if<Waiting>(&state_)) {
    waiting->source = options.invocation_source;
    waiting->prompt_suggestion = options.prompt_suggestion;
    return;
  }
  state_ =
      Waiting{options.invocation_source, options.prompt_suggestion,
              enabling_->RegisterProfileReadyStateChanged(base::BindRepeating(
                  &GlicNativeFreController::OnProfileReadyStateChanged,
                  weak_ptr_factory_.GetWeakPtr()))};
}

void GlicNativeFreController::OnProfileReadyStateChanged() {
  auto* waiting = std::get_if<Waiting>(&state_);
  if (!waiting || !GlicEnabling::IsReadyForProfile(&*profile_)) {
    return;
  }
  if (GlicEnabling::HasConsentedForProfile(&*profile_) ||
      delegate_->HasPrimaryWebClient() ||
      !GlicEnabling::IsProfileEligibleForNativeFre(&*profile_)) {
    state_ = std::monostate{};
    return;
  }
  mojom::InvocationSource source = waiting->source;
  std::optional<std::string> prompt = std::move(waiting->prompt_suggestion);
  if (delegate_->HasActiveEmbedder()) {
    PromoteActive(source, std::move(prompt));
  } else {
    PromoteInactive(source, std::move(prompt));
  }
}

void GlicNativeFreController::PromoteActive(
    mojom::InvocationSource invocation_source,
    std::optional<std::string> prompt_suggestion) {
  state_ = Active{};
  base::WeakPtr<GlicNativeFreController> weak_self =
      weak_ptr_factory_.GetWeakPtr();
  delegate_->PromoteActiveEmbedderToNativeFre(invocation_source,
                                              std::move(prompt_suggestion));
  if (!weak_self) {
    return;
  }
  if (!delegate_->HasActiveEmbedder()) {
    state_ = std::monostate{};
    return;
  }
  if (std::holds_alternative<Active>(state_)) {
    instance_metrics_->OnDeferredNativeFreShown();
  }
}

void GlicNativeFreController::PromoteInactive(
    mojom::InvocationSource invocation_source,
    std::optional<std::string> prompt_suggestion) {
  state_ = Promoted{};
  instance_metrics_->OnDeferredNativeFrePromotedWhileInactive();
  if (!delegate_->HasPrimaryWebClient()) {
    delegate_->UpdateInactivePendingFreOverride(invocation_source,
                                                std::move(prompt_suggestion),
                                                mojom::FreOverride::kNativeFre);
  }
}

void GlicNativeFreController::DisarmPromotedInactive(
    const ShowOptions& options,
    mojom::FreOverride fre_override) {
  state_ = std::monostate{};
  if (!delegate_->HasPrimaryWebClient()) {
    delegate_->UpdateInactivePendingFreOverride(
        options.invocation_source, options.prompt_suggestion, fre_override);
  }
}
#endif  // BUILDFLAG(IS_ANDROID)

}  // namespace glic
