// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_WEB_MODEL_PRINT_PRINT_TAB_HELPER_H_
#define IOS_CHROME_BROWSER_WEB_MODEL_PRINT_PRINT_TAB_HELPER_H_

#import "base/memory/raw_ptr.h"
#import "base/scoped_observation.h"
#import "base/time/time.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/web_state_user_data.h"

@protocol PrintHandler;

namespace web {
class NavigationContext;
class WebState;
}  // namespace web

// Handles print requests from JavaScript window.print.
class PrintTabHelper : public web::WebStateObserver,
                       public web::WebStateUserData<PrintTabHelper> {
 public:
  explicit PrintTabHelper(web::WebState* web_state);

  PrintTabHelper(const PrintTabHelper&) = delete;
  PrintTabHelper& operator=(const PrintTabHelper&) = delete;

  ~PrintTabHelper() override;

  // Sets the `printer`, which is held weakly by this object.
  void set_printer(id<PrintHandler> printer);

  // Prints `web_state_` using `printer_`. Does nothing if printing is disabled
  // (for example by policy) or if no `printer_` is set. Repeated calls with
  // `is_user_initiated` set to false are throttled with exponential backoff;
  // user-initiated calls bypass throttling without resetting the backoff.
  void Print(bool is_user_initiated);

  // web::WebStateObserver implementation.
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;
  void WebStateDestroyed(web::WebState* web_state) override;

 private:
  friend class web::WebStateUserData<PrintTabHelper>;

  // Checks whether an ungestured print request is allowed at the current time.
  // If allowed, records its timestamp, advances the backoff counter, and
  // returns true; otherwise returns false without modifying throttle state.
  bool TryRecordUngesturedPrint();

  // Non-owning pointer to the observed `WebState`, reset to `nullptr` in
  // `WebStateDestroyed()`.
  raw_ptr<web::WebState> web_state_ = nullptr;
  __weak id<PrintHandler> printer_ = nil;

  // Number of allowed ungestured print requests since the last reset, capped
  // once the maximum backoff interval is reached.
  int ungestured_print_count_ = 0;
  // Timestamp of the last allowed ungestured print request.
  base::TimeTicks last_ungestured_print_;

  // Observes `web_state_` to reset print throttling on user- or
  // browser-initiated cross-document navigations.
  base::ScopedObservation<web::WebState, web::WebStateObserver>
      web_state_observation_{this};
};

#endif  // IOS_CHROME_BROWSER_WEB_MODEL_PRINT_PRINT_TAB_HELPER_H_
