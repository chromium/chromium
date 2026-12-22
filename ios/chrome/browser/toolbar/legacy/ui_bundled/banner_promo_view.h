// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_TOOLBAR_LEGACY_UI_BUNDLED_BANNER_PROMO_VIEW_H_
#define IOS_CHROME_BROWSER_TOOLBAR_LEGACY_UI_BUNDLED_BANNER_PROMO_VIEW_H_

#import <UIKit/UIKit.h>

// Name of the asset color used for the banner promo background.
extern NSString* const kBannerPromoBackgroundColor;

@class BannerPromoView;

@protocol BannerPromoViewDelegate

// Alerts the delegate that the banner was tapped.
- (void)bannerPromoWasTapped:(BannerPromoView*)bannerPromoView;

// Alerts the delegate that the banner's close button was tapped.
- (void)bannerPromoCloseButtonWasTapped:(BannerPromoView*)bannerPromoView;

@end

// View to display a banner promo in the toolbar.
@interface BannerPromoView : UIView

// Returns the height that the banner needs to show its text on its maximum
// number of lines for `category`, excluding safe area insets.
+ (CGFloat)heightForContentSizeCategory:(UIContentSizeCategory)category;

- (instancetype)init NS_DESIGNATED_INITIALIZER;

- (instancetype)initWithFrame:(CGRect)frame NS_UNAVAILABLE;
- (instancetype)initWithCoder:(NSCoder*)aDecoder NS_UNAVAILABLE;

// Delegate for this view.
@property(nonatomic, weak) id<BannerPromoViewDelegate> delegate;

@end

#endif  // IOS_CHROME_BROWSER_TOOLBAR_LEGACY_UI_BUNDLED_BANNER_PROMO_VIEW_H_
