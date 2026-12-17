// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_CREDENTIAL_PROVIDER_EXTENSION_UI_CREDENTIAL_LIST_VIEW_CONTROLLER_H_
#define IOS_CHROME_CREDENTIAL_PROVIDER_EXTENSION_UI_CREDENTIAL_LIST_VIEW_CONTROLLER_H_

#import <UIKit/UIKit.h>

#import "ios/chrome/credential_provider_extension/ui/credential_list_consumer.h"

@interface CredentialListViewController
    : UITableViewController <CredentialListConsumer>

// When `YES`, rows display a disclosure indicator instead of the info button
// and selecting a row does not record a credential fill metric.
@property(nonatomic, assign, readonly) BOOL forTextToInsert;

// Initializes the view controller. When `forTextToInsert` is `YES`, rows
// display a disclosure indicator instead of the info button and selecting a row
// does not record a credential fill metric.
- (instancetype)initForTextToInsert:(BOOL)forTextToInsert
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;
- (instancetype)initWithStyle:(UITableViewStyle)style NS_UNAVAILABLE;
- (instancetype)initWithNibName:(NSString*)nibNameOrNil
                         bundle:(NSBundle*)nibBundleOrNil NS_UNAVAILABLE;
- (instancetype)initWithCoder:(NSCoder*)coder NS_UNAVAILABLE;

@end

#endif  // IOS_CHROME_CREDENTIAL_PROVIDER_EXTENSION_UI_CREDENTIAL_LIST_VIEW_CONTROLLER_H_
