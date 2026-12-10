// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DIALOGS_UI_BUNDLED_JAVA_SCRIPT_BLOCKING_FAKE_WEB_STATE_H_
#define IOS_CHROME_BROWSER_DIALOGS_UI_BUNDLED_JAVA_SCRIPT_BLOCKING_FAKE_WEB_STATE_H_

#import "base/memory/raw_ptr.h"
#import "ios/web/public/test/fakes/fake_web_state.h"
#import "ui/base/page_transition_types.h"

namespace web {
class FakeNavigationManager;
}  // namespace web

// FakeWebState subclass that allows simulating page loads.
class JavaScriptBlockingFakeWebState : public web::FakeWebState {
 public:
  JavaScriptBlockingFakeWebState();
  ~JavaScriptBlockingFakeWebState() override;

  // Simulates a committed navigation finishing by sending
  // `DidFinishNavigation()`. If `change_last_committed_item` is true, commits a
  // new `NavigationItem` before sending the callback.
  void SimulateCommittedNavigation(bool renderer_initiated,
                                   bool same_document,
                                   ui::PageTransition transition,
                                   bool change_last_committed_item);

  // Simulates an uncommitted navigation finishing by sending
  // `DidFinishNavigation()` with `HasCommitted() == false`.
  void SimulateUncommittedNavigation(bool renderer_initiated,
                                     bool same_document,
                                     ui::PageTransition transition);

 private:
  void FinishNavigation(bool renderer_initiated,
                        bool same_document,
                        ui::PageTransition transition,
                        bool has_committed);

  raw_ptr<web::FakeNavigationManager> manager_ = nullptr;
};

#endif  // IOS_CHROME_BROWSER_DIALOGS_UI_BUNDLED_JAVA_SCRIPT_BLOCKING_FAKE_WEB_STATE_H_
