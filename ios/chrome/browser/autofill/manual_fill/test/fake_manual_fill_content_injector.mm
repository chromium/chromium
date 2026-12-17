// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/autofill/manual_fill/test/fake_manual_fill_content_injector.h"

@implementation FakeManualFillContentInjector

- (instancetype)init {
  self = [super init];
  if (self) {
    _canInjectResult = YES;
    _activeFormIsPasswordForm = YES;
  }
  return self;
}

#pragma mark - ManualFillContentInjector

- (BOOL)canUserInjectInPasswordField:(BOOL)passwordField
                       requiresHTTPS:(BOOL)requiresHTTPS {
  self.canInjectCheckCount++;
  self.lastCanInjectPasswordField = passwordField;
  self.lastCanInjectRequiresHTTPS = requiresHTTPS;
  return self.canInjectResult;
}

- (void)userDidPickContent:(NSString*)content
             passwordField:(BOOL)passwordField
             requiresHTTPS:(BOOL)requiresHTTPS
           jumpToNextField:(BOOL)jumpToNextField
         requiresSameFrame:(BOOL)requiresSameFrame {
  self.didPickContentCount++;
  self.lastPickedContent = content;
  self.lastPickedPasswordField = passwordField;
  self.lastPickedRequiresHTTPS = requiresHTTPS;
  self.lastPickedJumpToNextField = jumpToNextField;
  self.lastPickedRequiresSameFrame = requiresSameFrame;
}

- (void)autofillFormWithCredential:(ManualFillCredential*)credential
                      shouldReauth:(BOOL)shouldReauth
                 requiresSameFrame:(BOOL)requiresSameFrame {
  self.autofillFormCount++;
  self.lastAutofillCredential = credential;
  self.lastShouldReauth = shouldReauth;
  self.lastAutofillRequiresSameFrame = requiresSameFrame;
}

- (void)autofillFormWithSuggestion:(FormSuggestion*)formSuggestion
                           atIndex:(NSInteger)index {
  // No-op.
}

- (BOOL)isActiveFormAPasswordForm {
  return self.activeFormIsPasswordForm;
}

- (url::Origin)activeWebFrameOrigin {
  return self.activeOrigin;
}

- (std::string)activeWebFrameID {
  return self.activeFrameID;
}

@end
