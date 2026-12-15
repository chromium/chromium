// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_APPLE_TEST_SWIFT_TEST_BRIDGE_H_
#define BASE_APPLE_TEST_SWIFT_TEST_BRIDGE_H_

// Pure Objective-C bridging header for swift_test_helper.swift.
#import <Foundation/Foundation.h>

@protocol BaseAppleSwiftTestValueProvider <NSObject>
- (NSInteger)providedValue;
@end

#endif  // BASE_APPLE_TEST_SWIFT_TEST_BRIDGE_H_
