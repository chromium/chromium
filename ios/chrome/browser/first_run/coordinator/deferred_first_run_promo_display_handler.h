// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_FIRST_RUN_COORDINATOR_DEFERRED_FIRST_RUN_PROMO_DISPLAY_HANDLER_H_
#define IOS_CHROME_BROWSER_FIRST_RUN_COORDINATOR_DEFERRED_FIRST_RUN_PROMO_DISPLAY_HANDLER_H_

#import "ios/chrome/browser/promos_manager/coordinator/standard_promo_display_handler.h"

// Handler for displaying deferred First Run screens via the Promos Manager in
// the FRE Ablation experiment.
@interface DeferredFirstRunPromoDisplayHandler
    : NSObject <StandardPromoDisplayHandler>

// PromosManagerCommands handler.
@property(nonatomic, weak) id<PromosManagerCommands> handler;

@end

#endif  // IOS_CHROME_BROWSER_FIRST_RUN_COORDINATOR_DEFERRED_FIRST_RUN_PROMO_DISPLAY_HANDLER_H_
