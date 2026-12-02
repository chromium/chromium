// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_UI_MANUAL_FILL_SUMMARY_MUTATOR_H_
#define IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_UI_MANUAL_FILL_SUMMARY_MUTATOR_H_

#import <Foundation/Foundation.h>

// Mutator protocol for handling user interactions from the manual fill summary
// view.
@protocol ManualFillSummaryMutator <NSObject>

// Called when the user selects the summary row matching `identifier`.
- (void)didSelectSummaryItemWithIdentifier:(NSString*)identifier;

// Called when the user selects the footer action row matching `identifier`.
- (void)didSelectActionWithIdentifier:(NSString*)identifier;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_UI_MANUAL_FILL_SUMMARY_MUTATOR_H_
