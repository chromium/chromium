// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SERVICE_GLIC_INVOKE_PREPARATION_H_
#define CHROME_BROWSER_GLIC_SERVICE_GLIC_INVOKE_PREPARATION_H_

#include <optional>

#include "base/types/expected.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/browser/glic/service/glic_invoke_handler.h"

class Profile;

namespace glic {

class GlicSharingManagerInternal;

// Validates static caller configuration on `options` before resolving surfaces
// or instances. Returns the matching `GlicInvokeError` if invalid, or
// `std::nullopt` if valid.
std::optional<GlicInvokeError> ValidateInvokeOptions(
    const GlicInvokeOptions& options);

// Resolves whether an invocation landing on an instance should stay on or move
// to the floating surface (`true`), open in the target tab's side panel
// (`false`), or fail (`GlicInvokeError::kLiveModeActive`).
base::expected<bool, GlicInvokeError> ResolveFloatyPreservation(
    bool is_showing_live_mode,
    bool is_floating,
    const GlicInvokeOptions& options);

// Returns whether `profile` has not yet completed FRE consent and an inline
// trust-first FRE experiment (`kGlicMessageFirstFre` or `kGlicActionFirstFRE`)
// is enabled.
bool ShouldUseTrustFirstInlineFre(Profile* profile);

// Returns whether `options` uses a special-case web FRE where native FRE must
// be skipped even when `options.fre_override` is `kUnspecified`.
bool HasSpecialCaseWebFre(const GlicInvokeOptions& options);

// Routing decision for whether an Android invocation uses the native FRE.
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
// LINT.IfChange(GlicNativeFreSelection)
enum class NativeFreSelectionOutcome {
  kNative = 0,
  kWebFreOverride = 1,
  kWebSpecialCase = 2,
  kWebIneligibleOrDisabled = 3,
  kAlreadyConsented = 4,
  kWebSignedOut = 5,
  kWebSignInError = 6,
  kWebNotReadyOther = 7,
  kMaxValue = kWebNotReadyOther,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/glic/enums.xml:GlicNativeFreSelection)

// Returns the Android native FRE routing outcome for an invocation.
NativeFreSelectionOutcome GetNativeFreSelectionOutcome(
    const GlicInvokeOptions& options,
    Profile* profile);

// Expands `options.tab_sharing` to pin all multi-selected tabs (plus the active
// target tab) with `GlicPinTrigger::kInstanceCreation` when `options` describes
// a default show/toggle invocation targeting the active tab.
void MaybePopulateSelectedTabsToPin(
    Profile* profile,
    const GlicSharingManagerInternal& sharing_manager,
    const GlicInvokeHandler::ResolvedTarget& resolved_target,
    bool has_auto_submit_passkey,
    GlicInvokeOptions& options);

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SERVICE_GLIC_INVOKE_PREPARATION_H_
