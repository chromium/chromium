// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SERVICE_GLIC_NATIVE_FRE_CONTROLLER_H_
#define CHROME_BROWSER_GLIC_SERVICE_GLIC_NATIVE_FRE_CONTROLLER_H_

#include <optional>
#include <string>

#include "build/build_config.h"
#include "chrome/browser/glic/host/glic.mojom-shared.h"

#if BUILDFLAG(IS_ANDROID)
#include <variant>

#include "base/callback_list.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#endif

class Profile;

namespace glic {

class GlicEnabling;
class GlicInstanceMetrics;
struct ShowOptions;

// Coordinates deferred Android native FRE promotion and override preservation.
// Does nothing on other platforms.
class GlicNativeFreController {
 public:
  class Delegate {
   public:
    virtual ~Delegate() = default;

    // Returns true if the instance currently has an active UI embedder.
    virtual bool HasActiveEmbedder() const = 0;

    // Returns true if a primary web client is currently attached to the host.
    virtual bool HasPrimaryWebClient() const = 0;

    // Re-shows the active embedder with native FRE and mounts its native UI.
    virtual void PromoteActiveEmbedderToNativeFre(
        mojom::InvocationSource invocation_source,
        std::optional<std::string> prompt_suggestion) = 0;

    // Updates pending FRE override when no embedder or web client is active.
    virtual void UpdateInactivePendingFreOverride(
        mojom::InvocationSource invocation_source,
        std::optional<std::string> prompt_suggestion,
        mojom::FreOverride fre_override) = 0;
  };

  // All arguments must outlive this controller.
  GlicNativeFreController(Profile& profile,
                          GlicEnabling& enabling,
                          GlicInstanceMetrics& instance_metrics,
                          Delegate& delegate);
  GlicNativeFreController(const GlicNativeFreController&) = delete;
  GlicNativeFreController& operator=(const GlicNativeFreController&) = delete;
  ~GlicNativeFreController();

  // Updates deferred native FRE state for an inactive side panel. May update
  // `options.fre_override`.
  void OnShowInactiveSidePanel(ShowOptions& options);

  // Resolves native FRE state for an already-active embedder. May update
  // `options.fre_override`; returns true if promoted.
  bool OnShowAlreadyActive(ShowOptions& options);

  // Resolves `options.fre_override` and returns true to wait for readiness.
  bool ResolveForShow(ShowOptions& options);

  // Updates controller state for an active embedder show.
  void OnShowingActive(const ShowOptions& options, bool arm_waiting);

  // Records deferred native FRE metrics when an existing embedder is reshown.
  void OnReshownActive();

  // Clears all pending or active deferred native FRE state.
  void Reset();

  // Resets state when closing the active embedder or when none is active.
  void OnEmbedderClosed(bool is_active_embedder);

  // Clears active native FRE tracking when the user accepts onboarding.
  void OnNativeFreAccepted();

  // Returns `kNativeFre` when preserving an unconsented unspecified override.
  mojom::FreOverride ResolveFreOverride(mojom::FreOverride fre_override) const;

 private:
#if BUILDFLAG(IS_ANDROID)
  struct Waiting {
    mojom::InvocationSource source;
    std::optional<std::string> prompt_suggestion;
    base::CallbackListSubscription ready_sub;
  };
  struct Promoted {};
  struct Active {};

  void ArmWaiting(const ShowOptions& options);
  void OnProfileReadyStateChanged();
  void PromoteActive(mojom::InvocationSource invocation_source,
                     std::optional<std::string> prompt_suggestion);
  void PromoteInactive(mojom::InvocationSource invocation_source,
                       std::optional<std::string> prompt_suggestion);
  void DisarmPromotedInactive(const ShowOptions& options,
                              mojom::FreOverride fre_override);

  const raw_ref<Profile> profile_;
  const raw_ref<GlicEnabling> enabling_;
  const raw_ref<GlicInstanceMetrics> instance_metrics_;
  const raw_ref<Delegate> delegate_;
  // Declared after the raw_refs so any readiness subscription is torn down
  // while referenced objects are still valid.
  std::variant<std::monostate, Waiting, Promoted, Active> state_;
  base::WeakPtrFactory<GlicNativeFreController> weak_ptr_factory_{this};
#endif  // BUILDFLAG(IS_ANDROID)
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SERVICE_GLIC_NATIVE_FRE_CONTROLLER_H_
