// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_VIEW_INTERNAL_CWV_GLOBAL_STATE_INTERNAL_H_
#define IOS_WEB_VIEW_INTERNAL_CWV_GLOBAL_STATE_INTERNAL_H_

#import "ios/web_view/public/cwv_global_state.h"

NS_ASSUME_NONNULL_BEGIN

@interface CWVGlobalState ()

// Whether the matching `kAutofillSubmissionDetection*Ios` feature is enabled,
// as set by `CWVEarlyInitFlags`.
@property(nonatomic,
          readonly,
          getter=isAutofillSubmissionDetectionFormSnapshotEnabled)
    BOOL autofillSubmissionDetectionFormSnapshotEnabled;
@property(nonatomic,
          readonly,
          getter=isAutofillSubmissionDetectionHiddenFormsEnabled)
    BOOL autofillSubmissionDetectionHiddenFormsEnabled;
@property(nonatomic,
          readonly,
          getter=isAutofillSubmissionDetectionIframesEnabled)
    BOOL autofillSubmissionDetectionIframesEnabled;
@property(nonatomic,
          readonly,
          getter=isAutofillSubmissionDetectionNavigationEnabled)
    BOOL autofillSubmissionDetectionNavigationEnabled;

- (instancetype)init NS_DESIGNATED_INITIALIZER;

@end

NS_ASSUME_NONNULL_END

#endif  // IOS_WEB_VIEW_INTERNAL_CWV_GLOBAL_STATE_INTERNAL_H_
