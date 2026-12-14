// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_PROMOS_MANAGER_COORDINATOR_PROMO_PROTOCOL_H_
#define IOS_CHROME_BROWSER_PROMOS_MANAGER_COORDINATOR_PROMO_PROTOCOL_H_

#import <Foundation/Foundation.h>

struct PromoConfig;

// `PromoProtocol` defines the minimum set of data required to create a
// promo maintained by the `PromosManager`. A promo object must have a
// unique mapping to a promo enum (`promos_manager::Promo`).
@protocol PromoProtocol <NSObject>

@required

// Which `promos_manager::Promo` the object is uniquely associated with.
- (PromoConfig)config;

@optional

// A generic callback that's invoked immediately after the promo, `identifier`,
// is displayed.
- (void)promoWasDisplayed;

@end

#endif  // IOS_CHROME_BROWSER_PROMOS_MANAGER_COORDINATOR_PROMO_PROTOCOL_H_
