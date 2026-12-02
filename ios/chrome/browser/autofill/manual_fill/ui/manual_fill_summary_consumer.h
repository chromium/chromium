// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_UI_MANUAL_FILL_SUMMARY_CONSUMER_H_
#define IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_UI_MANUAL_FILL_SUMMARY_CONSUMER_H_

#import <Foundation/Foundation.h>

@class ManualFillAction;
@class ManualFillSummaryItem;

// Consumer protocol for presenting summary rows and footer actions in the
// expanded manual fill view.
@protocol ManualFillSummaryConsumer <NSObject>

// Presents `items` in a single grouped section.
- (void)presentSummaryItems:(NSArray<ManualFillSummaryItem*>*)items;

// Presents `actions` in a separate bottom section.
- (void)presentActions:(NSArray<ManualFillAction*>*)actions;

// Sets the localized message shown above the actions section when not loading
// and no summary items exist. Passing nil or an empty string clears it.
- (void)setEmptyStateMessage:(NSString*)message;

// Sets whether content is loading. While `loading` is YES, a loading indicator
// replaces all sections, including actions. The caller owns any loading pacing
// to avoid flashing the spinner on fast loads.
- (void)setLoading:(BOOL)loading;

// Sets the accessibility identifier applied to the backing `UITableView`.
- (void)setTableViewAccessibilityIdentifier:(NSString*)identifier;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_UI_MANUAL_FILL_SUMMARY_CONSUMER_H_
