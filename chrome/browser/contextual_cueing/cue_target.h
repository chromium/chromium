// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_CONTEXTUAL_CUEING_CUE_TARGET_H_
#define CHROME_BROWSER_CONTEXTUAL_CUEING_CUE_TARGET_H_

#include <optional>
#include <string>
#include <variant>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/ui/actions/chrome_action_id.h"
#include "components/optimization_guide/proto/features/contextual_cueing.pb.h"
#include "components/tabs/public/tab_interface.h"
#include "ui/base/models/image_model.h"

namespace content {
class WebContents;
}  // namespace content

namespace page_actions {
enum class PageActionPriorityCategory;
}  // namespace page_actions

namespace contextual_cueing {

// LINT.IfChange(CueTargetType)
enum class CueTargetType {
  kGlic = 0,
  kTestSource = 1,
  kIndigo = 2,
  // kContextualSearch = 3 (obsolete)
  kAbaSearchJourney = 4,
  kMaxValue = kAbaSearchJourney
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/contextual_cueing/enums.xml:CueTargetType)

// Key for per-target UCB scoring and persisted interaction statistics.
// Most CueTargetTypes map 1:1 to a UcbTargetKey, while kGlic splits its UCB
// state by matched classifier vertical (e.g., Edu, Shopping, Travel).
// Integer values are not persisted (pref names use GetName()) and must remain
// contiguous [0, kMaxValue] because callers iterate over this range.
enum class UcbTargetKey {
  kTestSource = 0,
  kIndigo = 1,
  kAbaSearchJourney = 2,
  kGlicEdu = 3,
  kGlicShopping = 4,
  kGlicTravel = 5,
  kMaxValue = kGlicTravel,
};

// Level of UI prominence the orchestrator is willing to grant for this page
// load. Determined by the controller based on global quotas and backoff state.
enum class CueIntrusiveness {
  kLoud,   // Anchored message (subject to quiet loads constraint).
  kQuiet,  // Chip/icon (bypasses quiet loads constraint).
};

const char* GetName(CueTargetType type);
const char* GetName(UcbTargetKey key);
const char* GetName(CueIntrusiveness intrusiveness);
// Returns the default UcbTargetKey for `type` (`kGlicShopping` for `kGlic`).
UcbTargetKey GetDefaultUcbTargetKey(CueTargetType type);

// Glic-specific click data. Conceptually this struct should carry everything
// needed for invoking Glic from a contextual cue.
struct GlicCueActionData {
  // Optional prompt to be filled in to glic upon opening.
  std::string prompt;
  // Tabs that should be used as context ("pinned") by glic.
  std::vector<tabs::TabHandle> tabs_to_share;

  GlicCueActionData();
  ~GlicCueActionData();
  GlicCueActionData(const GlicCueActionData&);
  GlicCueActionData(GlicCueActionData&&);
  GlicCueActionData& operator=(const GlicCueActionData&);
};

using CueActionData = std::variant<std::monostate, GlicCueActionData>;

struct CueAction {
  CueActionData data;
  std::vector<tabs::TabHandle> tabs_to_show;
};

// A feature that can show contextual cues to the user.
class CueTarget {
 public:
  virtual ~CueTarget() = default;

  // Returns the unique identifier for this target. Used for target lookup,
  // backoff tracking, and metrics attribution.
  virtual CueTargetType GetType() const = 0;

  // Whether this target relies on the backend Model Execution Service (MES)
  // to generate cue content rather than generating content locally.
  virtual bool RequiresModelExecution() const = 0;

  // Whether this target should bypass UCB scoring and take absolute precedence
  // when eligible. NOTE: This is a highly privileged override that is strictly
  // intended for Indigo temporarily to ensure it always wins. It should not be
  // used by other targets.
  virtual bool OverridesUcbScoring() const;

  // Whether this target should fall back to a suggestion chip instead of fully
  // disappearing when the anchored message is dismissed.
  virtual bool DowngradesToQuietOnDismiss() const;

  // Whether the cue is persistent across UI interactions. If true, the cue
  // remains visible when clicked or when a side panel is opened, and can also
  // be initially shown even if a side panel is already open.
  virtual bool IsPersistent() const;

  // Returns true if this target supports the given intrusiveness level.
  // Targets requiring MES are restricted to kLoud only. Non-MES targets
  // can override SupportsIntrusivenessImpl() to declare supported levels.
  bool SupportsIntrusiveness(CueIntrusiveness intrusiveness) const;

  // Synchronous profile-level gate (e.g., feature disabled, panel already
  // open). Called by the controller before constructing the async barrier and
  // after model execution completes.
  virtual bool IsEligible() const = 0;

  // Callback invoked when content generation completes (successfully or not).
  using GenerateCallback = base::OnceCallback<void(
      std::optional<optimization_guide::proto::ContextualCue>)>;

  // A generator closure provided by targets that produce content locally
  // (without MES). When run, it executes the target's local generation logic
  // and returns the result via GenerateCallback.
  using ContentGenerator = base::OnceCallback<void(GenerateCallback)>;

  // Result of a target's page-level eligibility check.
  struct EligibilityCheckResult {
    // True if this target has relevant content for the page at the requested
    // prominence level.
    bool eligible = false;

    // Optional generator closure. If non-null, the controller will invoke it to
    // produce content if the framework decides to show the cue for this target.
    // If null (and `eligible` is true), the controller will centrally generate
    // content.
    ContentGenerator generator;

    // Optional UCB scoring/stats keys matched during eligibility checking
    // (e.g., kGlicShopping, kGlicEdu), ordered by descending target-local
    // preference (such as classifier score) for tie-breaking when UCB scores
    // are equal. When empty for an eligible target, the controller falls back
    // to {GetDefaultUcbTargetKey(GetType())}.
    std::vector<UcbTargetKey> ucb_keys;

    // Whether to opportunistically attach cached active-tab WebMCP script
    // tools (name and description only) to the MES request if this target wins.
    bool include_active_tab_script_tools = false;

    // Whether the user is eligible for personal context cues (i.e., has at
    // least one Personal Intelligence source connected).
    bool supports_personal_context = false;
  };
  using EligibilityCallback = base::OnceCallback<void(EligibilityCheckResult)>;

  // Evaluates whether this target can show a cue on the current page.
  //
  // Called at page navigation/load for all non-backed-off targets in
  // parallel via base::BarrierCallback, or for a single target through
  // `ContextualCueingController::EvaluateCueForTarget()`. The controller
  // passes in the highest UI prominence tier currently allowed by global
  // quotas, and the target reports its result via `callback` (see
  // `EligibilityCheckResult` fields for semantics).
  //
  // May be asynchronous (e.g., waiting for page content annotations).
  // Implementations must safely handle `web_contents` being destroyed during
  // async execution.
  virtual void CheckEligibility(
      base::WeakPtr<content::WebContents> web_contents,
      CueIntrusiveness intrusiveness,
      EligibilityCallback callback) = 0;

  // Called when the cue's omnibox suggestion chip is shown to the user.
  virtual void OnChipShown() {}

  // Called when the user clicks the cue's omnibox suggestion chip.
  virtual void OnChipClicked() {}

  // Called when the cue's anchored message is shown to the user.
  virtual void OnAnchoredMessageShown(
      page_actions::PageActionPriorityCategory priority) {}

  // Called when the user clicks the anchored message's action button.
  virtual void OnAnchoredMessageClicked(CueActionData data) = 0;

  // Whether this target supports editing prompt via the menu.
  virtual bool SupportsEditPrompt() const;

  // Called when the user clicks the "edit prompt" menu item.
  virtual void OnEditPrompt(CueActionData data) = 0;

  // Called when the user clicks the "dismiss" menu item, after the cue has been
  // hidden. For targets that `DowngradesToQuietOnDismiss()`, only the anchored
  // message is hidden, so the user can reopen it from the chip and dismiss it
  // again; this may then be called more than once per cue.
  virtual void OnDismissed();

  // Called when the user clicks the menu item that opens the suggestions
  // settings, after the cue has been hidden and before the settings page opens.
  virtual void OnSuggestionsSettingsOpened();

  // Icon to be shown in the anchored message.
  virtual ui::ImageModel GetAnchoredMessageIcon() const = 0;

  // Icon to be shown in the omnibox chip.
  virtual ui::ImageModel GetOmniboxChipIcon() const = 0;

  // Extract this feature's click data from a contextual cue.
  virtual CueActionData CueActionDataFromResponse(
      const optimization_guide::proto::ContextualCue& cue,
      std::vector<tabs::TabHandle> tabs_to_show) const = 0;

  virtual optimization_guide::proto::ContextualCueingSurface GetSurface()
      const = 0;

 protected:
  // Default for non-MES targets is to allow both kLoud and kQuiet.
  // Subclasses may override to customize.
  virtual bool SupportsIntrusivenessImpl(CueIntrusiveness intrusiveness) const;
};

}  // namespace contextual_cueing

#endif  // CHROME_BROWSER_CONTEXTUAL_CUEING_CUE_TARGET_H_
