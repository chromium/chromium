// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DOWNLOAD_MODEL_VCARD_TAB_HELPER_DELEGATE_H_
#define IOS_CHROME_BROWSER_DOWNLOAD_MODEL_VCARD_TAB_HELPER_DELEGATE_H_

@class CNContact;

namespace web {
class WebState;
}  // namespace web

// TabHelper which manages vcard files.
@protocol VcardTabHelperDelegate

// Called to open a parsed vCard `contact` originating from `webState`.
// Neither `contact` nor `webState` may be nil/null.
- (void)openVcardContact:(CNContact*)contact
             forWebState:(web::WebState*)webState;

@end

#endif  // IOS_CHROME_BROWSER_DOWNLOAD_MODEL_VCARD_TAB_HELPER_DELEGATE_H_
