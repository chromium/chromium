// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/web/model/print/print_tab_helper.h"

#import <algorithm>

#import "base/check.h"
#import "base/check_op.h"
#import "base/time/time.h"
#import "components/prefs/pref_service.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/tabs/model/tab_title_util.h"
#import "ios/chrome/browser/web/model/print/print_handler.h"
#import "ios/web/public/navigation/navigation_context.h"
#import "ios/web/public/web_state.h"

namespace {
// Minimum and maximum cooldowns between ungestured script-initiated print
// requests, matching `PrintRenderFrameHelper::ScriptingThrottler`:
// [2, 2, 2, 4, 8, 16, 32, 32, ...] seconds after the first allowed print.
constexpr base::TimeDelta kMinUngesturedPrintInterval = base::Seconds(2);
constexpr base::TimeDelta kMaxUngesturedPrintInterval = base::Seconds(32);
// Number of consecutive ungestured prints that use the constant minimum
// interval before switching to exponential backoff.
constexpr int kConstantIntervalPrintCount = 3;
// Maximum bit shift applied to `kMinUngesturedPrintInterval` to reach
// `kMaxUngesturedPrintInterval` without signed integer overflow.
constexpr int kMaxBackoffShift = 4;
static_assert(kMinUngesturedPrintInterval * (1 << kMaxBackoffShift) ==
              kMaxUngesturedPrintInterval);
}  // namespace

PrintTabHelper::PrintTabHelper(web::WebState* web_state)
    : web_state_(web_state) {
  CHECK(web_state_);
  web_state_observation_.Observe(web_state_);
}

PrintTabHelper::~PrintTabHelper() = default;

void PrintTabHelper::set_printer(id<PrintHandler> printer) {
  printer_ = printer;
}

void PrintTabHelper::Print(bool is_user_initiated) {
  CHECK(web_state_);

  if (!printer_) {
    // A `WebState` may not have a printer attached (for example while detached
    // from a browser); ignore the request without advancing throttle state.
    return;
  }

  BOOL printingEnabled =
      ProfileIOS::FromBrowserState(web_state_->GetBrowserState())
          ->GetPrefs()
          ->GetBoolean(prefs::kPrintingEnabled);

  if (!printingEnabled) {
    // Ignore window.print() if the PrintingEnabled pref is set to NO.
    return;
  }

  // Allow user-initiated prints to bypass throttling without resetting the
  // backoff, matching `PrintRenderFrameHelper::IsScriptInitiatedPrintAllowed`.
  // On iOS, `ScriptMessage::is_user_interacting()` remains true across the
  // WebView for 2 seconds after any touch, so resetting here would let a stray
  // tap clear an active backoff.
  if (!is_user_initiated && !TryRecordUngesturedPrint()) {
    return;
  }

  [printer_ printView:web_state_->GetView()
            withTitle:tab_util::GetTabTitle(web_state_)];
}

void PrintTabHelper::DidFinishNavigation(
    web::WebState* web_state,
    web::NavigationContext* navigation_context) {
  CHECK_EQ(web_state_, web_state);
  if (!navigation_context->HasCommitted() ||
      navigation_context->IsSameDocument()) {
    return;
  }
  // Ignore ungestured renderer-initiated navigations (such as
  // `location.reload()` or script redirects) so a page cannot reset its own
  // throttle.
  if (navigation_context->IsRendererInitiated() &&
      !navigation_context->HasUserGesture()) {
    return;
  }
  ungestured_print_count_ = 0;
  last_ungestured_print_ = base::TimeTicks();
}

void PrintTabHelper::WebStateDestroyed(web::WebState* web_state) {
  CHECK_EQ(web_state_, web_state);
  web_state_observation_.Reset();
  web_state_ = nullptr;
}

bool PrintTabHelper::TryRecordUngesturedPrint() {
  const base::TimeTicks now = base::TimeTicks::Now();
  if (ungestured_print_count_ > 0) {
    base::TimeDelta min_wait = kMinUngesturedPrintInterval;
    if (ungestured_print_count_ > kConstantIntervalPrintCount) {
      const int shift =
          std::min(ungestured_print_count_ - kConstantIntervalPrintCount,
                   kMaxBackoffShift);
      min_wait = kMinUngesturedPrintInterval * (1 << shift);
    }
    if (now - last_ungestured_print_ < min_wait) {
      return false;
    }
  }

  if (ungestured_print_count_ <
      kConstantIntervalPrintCount + kMaxBackoffShift) {
    ++ungestured_print_count_;
  }
  last_ungestured_print_ = now;
  return true;
}
