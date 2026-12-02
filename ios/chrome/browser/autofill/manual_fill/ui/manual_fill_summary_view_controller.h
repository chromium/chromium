// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_UI_MANUAL_FILL_SUMMARY_VIEW_CONTROLLER_H_
#define IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_UI_MANUAL_FILL_SUMMARY_VIEW_CONTROLLER_H_

#import "ios/chrome/browser/autofill/manual_fill/ui/manual_fill_summary_consumer.h"
#import "ios/chrome/browser/shared/ui/table_view/chrome_table_view_controller.h"

@protocol ManualFillSummaryMutator;

// View controller displaying the summary list and footer actions for a manual
// fill category.
@interface ManualFillSummaryViewController
    : ChromeTableViewController <ManualFillSummaryConsumer>

// Mutator notified when the user selects a summary or action row.
@property(nonatomic, weak) id<ManualFillSummaryMutator> mutator;

// Initializes the summary table view controller with Chrome's grouped style.
- (instancetype)init NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithStyle:(UITableViewStyle)style NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_BROWSER_AUTOFILL_MANUAL_FILL_UI_MANUAL_FILL_SUMMARY_VIEW_CONTROLLER_H_
