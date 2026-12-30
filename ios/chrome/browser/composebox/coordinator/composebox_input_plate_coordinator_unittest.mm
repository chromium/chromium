// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/coordinator/composebox_input_plate_coordinator.h"

#import <UIKit/UIKit.h>

#import <memory>

#import "ios/chrome/browser/composebox/coordinator/composebox_input_plate_coordinator+testing.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_input_plate_mediator.h"
#import "ios/chrome/browser/composebox/coordinator/composebox_url_loader.h"
#import "ios/chrome/browser/composebox/public/composebox_entrypoint.h"
#import "ios/chrome/browser/composebox/public/composebox_focus_params.h"
#import "ios/chrome/browser/composebox/public/composebox_input_plate_position.h"
#import "ios/chrome/browser/composebox/public/composebox_theme.h"
#import "ios/chrome/browser/omnibox/coordinator/omnibox_coordinator.h"
#import "ios/chrome/browser/shared/model/browser/test/test_browser.h"
#import "ios/chrome/browser/shared/model/profile/test/test_profile_ios.h"
#import "ios/web/public/test/web_task_environment.h"
#import "testing/platform_test.h"
#import "third_party/ocmock/OCMock/OCMock.h"
#import "third_party/ocmock/gtest_support.h"

class ComposeboxInputPlateCoordinatorTest : public PlatformTest {
 protected:
  void SetUp() override {
    PlatformTest::SetUp();
    profile_ = TestProfileIOS::Builder().Build();
    browser_ = std::make_unique<TestBrowser>(profile_.get());
    base_view_controller_ = [[UIViewController alloc] init];
    url_loader_ = OCMProtocolMock(@protocol(ComposeboxURLLoader));
    omnibox_coordinator_ = OCMStrictClassMock([OmniboxCoordinator class]);
    OCMStub([omnibox_coordinator_ editView]).andReturn(nil);
    mediator_ = OCMStrictClassMock([ComposeboxInputPlateMediator class]);

    ComposeboxFocusParams* focus_params = [[ComposeboxFocusParams alloc]
        initWithEntrypoint:ComposeboxEntrypoint::kNTPFakebox];
    coordinator_ = CreateCoordinator(focus_params);
  }

  ComposeboxInputPlateCoordinator* CreateCoordinator(
      ComposeboxFocusParams* focus_params) {
    ComposeboxTheme* theme = [[ComposeboxTheme alloc]
        initWithInputPlatePosition:ComposeboxInputPlatePosition::kBottom
                         incognito:NO
                             isNTP:YES];
    ComposeboxInputPlateCoordinator* coordinator =
        [[ComposeboxInputPlateCoordinator alloc]
            initWithBaseViewController:base_view_controller_
                               browser:browser_.get()
                           focusParams:focus_params
                             URLLoader:url_loader_
                                 theme:theme];
    [coordinator setOmniboxCoordinatorForTesting:omnibox_coordinator_];
    [coordinator setMediatorForTesting:mediator_];
    return coordinator;
  }

  ChromeCoordinator* InstallMockVoiceSearchCoordinator(
      ComposeboxInputPlateCoordinator* coordinator) {
    ChromeCoordinator* voice_search_coordinator =
        OCMStrictClassMock([ChromeCoordinator class]);
    [coordinator setVoiceSearchCoordinatorForTesting:voice_search_coordinator];
    return voice_search_coordinator;
  }

  // Seeds a pending deferred edit query by simulating an active Voice Search
  // coordinator requesting to edit `query` while the omnibox is not yet first
  // responder.
  void SeedPendingDeferredEditQuery(NSString* query) {
    ChromeCoordinator* voice_search_coordinator =
        InstallMockVoiceSearchCoordinator(coordinator_);
    OCMExpect([voice_search_coordinator stop]);
    OCMExpect([omnibox_coordinator_ focusOmnibox]);
    OCMExpect([omnibox_coordinator_ isOmniboxFirstResponder]).andReturn(NO);
    [coordinator_ voiceSearchCoordinator:voice_search_coordinator
                  didRequestEditingQuery:query];
    EXPECT_OCMOCK_VERIFY((id)voice_search_coordinator);
    EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  }

  web::WebTaskEnvironment task_environment_;
  std::unique_ptr<TestProfileIOS> profile_;
  std::unique_ptr<TestBrowser> browser_;
  UIViewController* base_view_controller_ = nil;
  id<ComposeboxURLLoader> url_loader_ = nil;
  OmniboxCoordinator* omnibox_coordinator_ = nil;
  ComposeboxInputPlateMediator* mediator_ = nil;
  ComposeboxInputPlateCoordinator* coordinator_ = nil;
};

// Tests that an empty transcript clears any pending edit query and focuses the
// composebox without injecting a query into the omnibox.
TEST_F(ComposeboxInputPlateCoordinatorTest,
       VoiceSearchDidRequestEditingEmptyQueryFocusesWithoutRefining) {
  // Seed a pending edit query on deferred focus first.
  SeedPendingDeferredEditQuery(@"stale query");

  // An empty edit request stops the active Voice Search coordinator and clears
  // the pending query so a later focus does not refine with stale text.
  ChromeCoordinator* second_voice_coordinator =
      InstallMockVoiceSearchCoordinator(coordinator_);
  OCMExpect([second_voice_coordinator stop]);
  OCMExpect([omnibox_coordinator_ focusOmnibox]);
  [coordinator_ voiceSearchCoordinator:second_voice_coordinator
                didRequestEditingQuery:@""];
  EXPECT_OCMOCK_VERIFY((id)second_voice_coordinator);
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);

  OCMExpect([mediator_ setOmniboxFocused:YES]);
  [coordinator_ omniboxDidBecomeFirstResponder];
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);
}

// Tests that a non-empty transcript stops the active Voice Search coordinator
// and refines the omnibox once when `-focusOmnibox` synchronously focuses it.
TEST_F(ComposeboxInputPlateCoordinatorTest,
       VoiceSearchDidRequestEditingQueryRefinesSynchronouslyOnFocus) {
  ChromeCoordinator* voice_search_coordinator =
      InstallMockVoiceSearchCoordinator(coordinator_);
  OCMExpect([voice_search_coordinator stop]);
  __weak ComposeboxInputPlateCoordinator* weak_coordinator = coordinator_;
  OCMExpect([omnibox_coordinator_ focusOmnibox]).andDo(^(NSInvocation*) {
    [weak_coordinator omniboxDidBecomeFirstResponder];
  });
  OCMExpect([omnibox_coordinator_ refineWithText:@"weather"]);
  OCMExpect(
      [mediator_ notifyVoiceSearchTranscriptForEditingInserted:@"weather"]);
  OCMExpect([mediator_ setOmniboxFocused:YES]);

  [coordinator_ voiceSearchCoordinator:voice_search_coordinator
                didRequestEditingQuery:@"weather"];
  EXPECT_OCMOCK_VERIFY((id)voice_search_coordinator);
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);
}

// Tests that a non-empty transcript still refines when the omnibox is already
// first responder so `-omniboxDidBecomeFirstResponder` is not re-fired.
TEST_F(ComposeboxInputPlateCoordinatorTest,
       VoiceSearchDidRequestEditingQueryRefinesWhenAlreadyFirstResponder) {
  ChromeCoordinator* voice_search_coordinator =
      InstallMockVoiceSearchCoordinator(coordinator_);
  OCMExpect([voice_search_coordinator stop]);
  OCMExpect([omnibox_coordinator_ focusOmnibox]);
  OCMExpect([omnibox_coordinator_ isOmniboxFirstResponder]).andReturn(YES);
  OCMExpect([omnibox_coordinator_ refineWithText:@"weather in zurich"]);
  OCMExpect([mediator_
      notifyVoiceSearchTranscriptForEditingInserted:@"weather in zurich"]);

  [coordinator_ voiceSearchCoordinator:voice_search_coordinator
                didRequestEditingQuery:@"weather in zurich"];
  EXPECT_OCMOCK_VERIFY((id)voice_search_coordinator);
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);
}

// Tests that recognizing a query or finishing Voice Search stops the active
// Voice Search coordinator and clears any pending edit query so a later focus
// does not refine with stale text.
TEST_F(ComposeboxInputPlateCoordinatorTest,
       VoiceSearchRecognizeAndFinishClearPendingQuery) {
  // 1. Seed a pending query without firing `-omniboxDidBecomeFirstResponder`.
  SeedPendingDeferredEditQuery(@"stale one");

  // Submitting a recognized query clears the pending query before next focus.
  ChromeCoordinator* recognize_coordinator =
      InstallMockVoiceSearchCoordinator(coordinator_);
  OCMExpect([recognize_coordinator stop]);
  OCMExpect([mediator_ sendVoiceSearchQuery:@"fresh query"]);
  [coordinator_ voiceSearchCoordinator:recognize_coordinator
                     didRecognizeQuery:@"fresh query"];
  OCMExpect([mediator_ setOmniboxFocused:YES]);
  [coordinator_ omniboxDidBecomeFirstResponder];
  EXPECT_OCMOCK_VERIFY((id)recognize_coordinator);
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);

  // 2. Seed another pending query, then finish Voice Search without editing.
  SeedPendingDeferredEditQuery(@"stale two");

  ChromeCoordinator* finish_coordinator =
      InstallMockVoiceSearchCoordinator(coordinator_);
  OCMExpect([finish_coordinator stop]);
  [coordinator_ voiceSearchCoordinatorDidFinish:finish_coordinator];
  OCMExpect([mediator_ setOmniboxFocused:YES]);
  [coordinator_ omniboxDidBecomeFirstResponder];
  EXPECT_OCMOCK_VERIFY((id)finish_coordinator);
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);
}

// Tests that retrying Voice Search or stopping the composebox clears a pending
// deferred edit query so a later focus does not apply stale text.
TEST_F(ComposeboxInputPlateCoordinatorTest,
       StopAndRetryClearPendingDeferredQuery) {
  SeedPendingDeferredEditQuery(@"stale retry");

  [coordinator_ voiceSearchCoordinatorDidRequestRetry:nil];
  OCMExpect([mediator_ setOmniboxFocused:YES]);
  [coordinator_ omniboxDidBecomeFirstResponder];
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);

  SeedPendingDeferredEditQuery(@"stale stop");

  OCMExpect([mediator_ disconnect]);
  OCMExpect([omnibox_coordinator_ endEditing]);
  OCMExpect([omnibox_coordinator_ stop]);
  [coordinator_ stop];
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);

  // Re-attach collaborators and confirm a subsequent focus does not apply the
  // cleared query.
  [coordinator_ setOmniboxCoordinatorForTesting:omnibox_coordinator_];
  [coordinator_ setMediatorForTesting:mediator_];
  OCMExpect([mediator_ setOmniboxFocused:YES]);
  [coordinator_ omniboxDidBecomeFirstResponder];
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);
}

// Tests that an empty non-nil initial query does not insert or refine text on
// focus.
TEST_F(ComposeboxInputPlateCoordinatorTest,
       EmptyInitialFocusParamsQueryDoesNotRefineOnFocus) {
  ComposeboxFocusParams* focus_params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kNTPFakebox
                   query:@""
                toolMode:omnibox::ToolMode::TOOL_MODE_UNSPECIFIED
               modelMode:omnibox::ModelMode::MODEL_MODE_UNSPECIFIED
          attachmentList:nil];
  ComposeboxInputPlateCoordinator* coordinator =
      CreateCoordinator(focus_params);

  OCMExpect([mediator_ setOmniboxFocused:YES]);
  [coordinator omniboxDidBecomeFirstResponder];
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);
}

// Tests that non-Voice-Search initial queries (such as QR scanner handoffs)
// still insert text without triggering autocomplete, while Voice Search
// Stop-to-Edit initial queries refine text.
TEST_F(ComposeboxInputPlateCoordinatorTest,
       InitialFocusParamsQueryUsesInsertForNonVoiceAndRefineForVoiceSearch) {
  ComposeboxFocusParams* qr_params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kOther
                   query:@"https://example.com"
                toolMode:omnibox::ToolMode::TOOL_MODE_UNSPECIFIED
               modelMode:omnibox::ModelMode::MODEL_MODE_UNSPECIFIED
          attachmentList:nil];
  ComposeboxInputPlateCoordinator* qr_coordinator =
      CreateCoordinator(qr_params);

  OCMExpect([omnibox_coordinator_ insertTextToOmnibox:@"https://example.com"]);
  OCMExpect([mediator_ setOmniboxFocused:YES]);
  [qr_coordinator omniboxDidBecomeFirstResponder];
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);

  ComposeboxFocusParams* voice_params = [[ComposeboxFocusParams alloc]
      initWithEntrypoint:ComposeboxEntrypoint::kVoiceSearch
                   query:@"weather"
                toolMode:omnibox::ToolMode::TOOL_MODE_UNSPECIFIED
               modelMode:omnibox::ModelMode::MODEL_MODE_UNSPECIFIED
          attachmentList:nil];
  ComposeboxInputPlateCoordinator* voice_coordinator =
      CreateCoordinator(voice_params);

  OCMExpect([omnibox_coordinator_ refineWithText:@"weather"]);
  OCMExpect(
      [mediator_ notifyVoiceSearchTranscriptForEditingInserted:@"weather"]);
  OCMExpect([mediator_ setOmniboxFocused:YES]);
  [voice_coordinator omniboxDidBecomeFirstResponder];
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);
}

// Tests that `-stopVoiceSearch` stops an active Voice Search coordinator once
// so a subsequent `-stopVoiceSearch` is a no-op.
TEST_F(ComposeboxInputPlateCoordinatorTest,
       StopVoiceSearchStopsAndClearsActiveCoordinator) {
  ChromeCoordinator* voice_search_coordinator =
      InstallMockVoiceSearchCoordinator(coordinator_);

  OCMExpect([voice_search_coordinator stop]);
  [coordinator_ stopVoiceSearch];
  EXPECT_OCMOCK_VERIFY((id)voice_search_coordinator);

  // Calling `-stopVoiceSearch` again must not invoke `-stop` a second time.
  [coordinator_ stopVoiceSearch];
  EXPECT_OCMOCK_VERIFY((id)voice_search_coordinator);
}

// Tests that a non-empty transcript is refined once on a deferred focus
// callback when `-focusOmnibox` does not focus synchronously, and is not
// re-applied on subsequent focus.
TEST_F(ComposeboxInputPlateCoordinatorTest,
       VoiceSearchDidRequestEditingQueryRefinesOnDeferredFocus) {
  NSMutableString* mutable_query = [NSMutableString stringWithString:@"alpine"];
  SeedPendingDeferredEditQuery(mutable_query);
  [mutable_query appendString:@" mutated"];

  OCMExpect([omnibox_coordinator_ refineWithText:@"alpine"]);
  OCMExpect(
      [mediator_ notifyVoiceSearchTranscriptForEditingInserted:@"alpine"]);
  OCMExpect([mediator_ setOmniboxFocused:YES]);
  [coordinator_ omniboxDidBecomeFirstResponder];
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);

  // A subsequent focus must not re-refine the consumed query.
  OCMExpect([mediator_ setOmniboxFocused:YES]);
  [coordinator_ omniboxDidBecomeFirstResponder];
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);
}

// Tests that `-voiceSearchCoordinator:willRequestEditingQuery:` clears any
// stale pending query and suggestions, pre-populates the omnibox without taking
// first responder, and leaves dismissal completion to focus and refine.
TEST_F(ComposeboxInputPlateCoordinatorTest,
       VoiceSearchWillRequestEditingQueryPrepopulatesAndRefinesOnCompletion) {
  SeedPendingDeferredEditQuery(@"stale query");

  ChromeCoordinator* voice_search_coordinator =
      InstallMockVoiceSearchCoordinator(coordinator_);
  OCMExpect([omnibox_coordinator_ clearSuggestionsWithRestartAutocomplete:NO]);
  OCMExpect([omnibox_coordinator_ refineWithText:@"weather"
                            becomeFirstResponder:NO]);
  [coordinator_ voiceSearchCoordinator:voice_search_coordinator
               willRequestEditingQuery:@"weather"];
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);

  // A focus callback before dismissal completes must not apply the stale query.
  OCMExpect([mediator_ setOmniboxFocused:true]);
  [coordinator_ omniboxDidBecomeFirstResponder];
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);

  OCMExpect([voice_search_coordinator stop]);
  __weak ComposeboxInputPlateCoordinator* weak_coordinator = coordinator_;
  OCMExpect([omnibox_coordinator_ focusOmnibox]).andDo(^(NSInvocation*) {
    [weak_coordinator omniboxDidBecomeFirstResponder];
  });
  OCMExpect([omnibox_coordinator_ refineWithText:@"weather"]);
  OCMExpect(
      [mediator_ notifyVoiceSearchTranscriptForEditingInserted:@"weather"]);
  OCMExpect([mediator_ setOmniboxFocused:true]);
  [coordinator_ voiceSearchCoordinator:voice_search_coordinator
                didRequestEditingQuery:@"weather"];
  EXPECT_OCMOCK_VERIFY((id)voice_search_coordinator);
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
  EXPECT_OCMOCK_VERIFY((id)mediator_);
}

// Tests that an empty query in
// `-voiceSearchCoordinator:willRequestEditingQuery:` skips pre-population and
// leaves dismissal completion to focus without refining.
TEST_F(ComposeboxInputPlateCoordinatorTest,
       VoiceSearchWillRequestEditingEmptyQuerySkipsPrepopulate) {
  ChromeCoordinator* voice_search_coordinator =
      InstallMockVoiceSearchCoordinator(coordinator_);
  [coordinator_ voiceSearchCoordinator:voice_search_coordinator
               willRequestEditingQuery:@""];
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);

  OCMExpect([voice_search_coordinator stop]);
  OCMExpect([omnibox_coordinator_ focusOmnibox]);
  [coordinator_ voiceSearchCoordinator:voice_search_coordinator
                didRequestEditingQuery:@""];
  EXPECT_OCMOCK_VERIFY((id)voice_search_coordinator);
  EXPECT_OCMOCK_VERIFY((id)omnibox_coordinator_);
}
