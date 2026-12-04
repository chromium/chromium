// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_READER_MODE_READER_MODE_ELIGIBILITY_TAB_HELPER_H_
#define CHROME_BROWSER_READER_MODE_READER_MODE_ELIGIBILITY_TAB_HELPER_H_

#include <optional>
#include <string>

#include "base/functional/callback_forward.h"
#include "base/time/time.h"
#include "components/web_distiller/core/eligibility/eligibility_decider.h"
#include "components/web_distiller/core/eligibility/reader_mode_eligibility.h"
#include "content/public/browser/web_contents_observer.h"
#include "url/gurl.h"

namespace base {
class Value;
}  // namespace base

namespace content {
class Page;
class RenderFrameHost;
class WebContents;
}  // namespace content

namespace optimization_guide {
class OptimizationGuideDecider;
}  // namespace optimization_guide

// Decides Reading Mode eligibility for a tab with the shared Readability +
// Optimization Guide decider, and reports the result through the tab's
// web_distiller::DistillabilityDriver. Used on Android when
// kReaderModeEligibilityDecider replaces the renderer distillability
// service.
class ReaderModeEligibilityTabHelper final
    : public content::WebContentsObserver,
      public web_distiller::EligibilityDecider::Delegate {
 public:
  // `optimization_guide_decider` may be null, in which case the Readability
  // heuristic alone decides. Otherwise this registers READER_MODE_ELIGIBLE
  // with it, and it must outlive this object.
  ReaderModeEligibilityTabHelper(
      content::WebContents* web_contents,
      optimization_guide::OptimizationGuideDecider* optimization_guide_decider);
  ReaderModeEligibilityTabHelper(const ReaderModeEligibilityTabHelper&) =
      delete;
  ReaderModeEligibilityTabHelper& operator=(
      const ReaderModeEligibilityTabHelper&) = delete;
  ~ReaderModeEligibilityTabHelper() override;

  // content::WebContentsObserver:
  void DOMContentLoaded(content::RenderFrameHost* render_frame_host) override;
  void PrimaryPageChanged(content::Page& page) override;

 private:
  // web_distiller::EligibilityDecider::Delegate:
  GURL GetLastCommittedURL() const override;
  bool IsContentHTML() const override;
  void ExecuteScript(
      const std::string& script,
      base::OnceCallback<void(const base::Value*)> callback) override;

  // Starts a decision for the primary page, unless --reader-mode-heuristics
  // forces the result.
  void StartDecision();

  void OnEligibilityResult(
      const GURL& url,
      std::optional<web_distiller::ReaderModeEligibility> result,
      bool is_current_url);

  // When the current decision started, for the latency histogram.
  base::TimeTicks decision_start_time_;

  // Declared last so it's destroyed first, since it calls back into this
  // object.
  web_distiller::EligibilityDecider decider_;
};

#endif  // CHROME_BROWSER_READER_MODE_READER_MODE_ELIGIBILITY_TAB_HELPER_H_
