// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_GLIC_SUGGESTIONS_GLIC_CUE_TARGET_H_
#define CHROME_BROWSER_GLIC_SUGGESTIONS_GLIC_CUE_TARGET_H_

#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "chrome/browser/contextual_cueing/cue_target.h"
#include "components/page_content_annotations/core/page_content_annotations_common.h"

class OptimizationGuideKeyedService;
class Profile;

namespace syncer {
class SyncService;
}  // namespace syncer

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace glic {

class GlicEnabling;
class GlicKeyedService;

class GlicCueTarget : public contextual_cueing::CueTarget {
 public:
  static void Register(tabs::TabInterface& tab);

  // Returns whether at least one Glic contextual cue vertical (Shopping, Edu,
  // or Travel) is enabled.
  static bool IsAnyVerticalEnabled();

  // Returns whether `profile` meets Glic-target profile eligibility (History
  // Sync, Glic enablement, provider support, tabstrip pin state, and
  // active-user backoff). Both `profile` and `sync_service` may be nullptr
  // (`sync_service` is passed explicitly so callers can pass nullptr after
  // SyncService shutdown); returns false if `profile`, its PrefService, or
  // `sync_service` is nullptr. Does not check controller-owned contextual
  // cueing opt-out or enterprise policy prefs.
  static bool IsProfileEligible(Profile* profile,
                                const syncer::SyncService* sync_service,
                                GlicEnabling& enabling);

  explicit GlicCueTarget(
      GlicKeyedService& glic_keyed_service,
      OptimizationGuideKeyedService* optimization_guide_keyed_service,
      tabs::TabInterface& tab);
  ~GlicCueTarget() override;

  // contextual_cueing::CueTarget:
  contextual_cueing::CueTargetType GetType() const override;
  bool RequiresModelExecution() const override;
  bool IsEligible() const override;
  void CheckEligibility(base::WeakPtr<content::WebContents> web_contents,
                        contextual_cueing::CueIntrusiveness intrusiveness,
                        EligibilityCallback callback) override;
  void OnAnchoredMessageClicked(contextual_cueing::CueActionData data) override;
  bool SupportsEditPrompt() const override;
  void OnEditPrompt(contextual_cueing::CueActionData data) override;
  ui::ImageModel GetAnchoredMessageIcon() const override;
  ui::ImageModel GetOmniboxChipIcon() const override;
  contextual_cueing::CueActionData CueActionDataFromResponse(
      const optimization_guide::proto::ContextualCue& cue,
      std::vector<tabs::TabHandle> tabs_to_show) const override;
  optimization_guide::proto::ContextualCueingSurface GetSurface()
      const override;

  // Returns all eligible Glic vertical UCB target keys matched by `result`,
  // ordered by descending classifier score (preserving vertical precedence on
  // ties). Returns an empty vector if the page is ineligible.
  std::vector<contextual_cueing::UcbTargetKey> GetMatchedUcbTargetKeys(
      const page_content_annotations::PageContentAnnotationsResult& result,
      content::WebContents* active_web_contents) const;

  // Returns whether cached active-tab WebMCP script tools should be included
  // in ContextualCueingRequest when this target is selected.
  bool ShouldIncludeActiveTabScriptTools() const;

  // Returns whether the user is eligible for personal context cues (i.e., the
  // Glic provider supports Personal Context and at least one Personal
  // Intelligence source is connected).
  bool SupportsPersonalContext() const;

  base::WeakPtr<GlicCueTarget> GetWeakPtr() {
    return weak_ptr_factory_.GetWeakPtr();
  }

 private:
  friend class GlicCueTargetAsyncTest;

  void InvokeGlic(contextual_cueing::CueActionData data,
                  bool should_autosubmit);

  // Unowned and guaranteed to outlive this.
  raw_ref<GlicKeyedService> glic_keyed_service_;
  raw_ptr<OptimizationGuideKeyedService> optimization_guide_keyed_service_;
  raw_ref<tabs::TabInterface> tab_;

  base::WeakPtrFactory<GlicCueTarget> weak_ptr_factory_{this};
};

}  // namespace glic

#endif  // CHROME_BROWSER_GLIC_SUGGESTIONS_GLIC_CUE_TARGET_H_
