// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_LOCATION_BAR_MODEL_WEB_LOCATION_BAR_IMPL_H_
#define IOS_CHROME_BROWSER_LOCATION_BAR_MODEL_WEB_LOCATION_BAR_IMPL_H_

#import "ios/chrome/browser/location_bar/model/web_location_bar.h"

@protocol WebLocationBarDelegate;

// A minimal implementation of WebLocationBar.
class WebLocationBarImpl : public WebLocationBar {
 public:
  explicit WebLocationBarImpl(id<WebLocationBarDelegate> delegate);
  ~WebLocationBarImpl() override;

  // WebLocationBar methods.
  web::WebState* GetWebState() override;
  LocationBarModel* GetLocationBarModel() override;

 private:
  __weak id<WebLocationBarDelegate> delegate_;
};

#endif  // IOS_CHROME_BROWSER_LOCATION_BAR_MODEL_WEB_LOCATION_BAR_IMPL_H_
