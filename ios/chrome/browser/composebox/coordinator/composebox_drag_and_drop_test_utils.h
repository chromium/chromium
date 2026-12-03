// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_DRAG_AND_DROP_TEST_UTILS_H_
#define IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_DRAG_AND_DROP_TEST_UTILS_H_

#import <Foundation/Foundation.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

// Registers a file representation for `content_type` on `provider`.
void RegisterComposeboxTestFileRepresentation(
    NSItemProvider* provider,
    UTType* content_type,
    NSProgress* (^load_handler)(void (^)(NSURL*, BOOL, NSError*)));

// Creates an `NSItemProvider` backed by `file_url` for `content_type`.
NSItemProvider* MakeComposeboxTestFileItemProvider(NSURL* file_url,
                                                   UTType* content_type);

#endif  // IOS_CHROME_BROWSER_COMPOSEBOX_COORDINATOR_COMPOSEBOX_DRAG_AND_DROP_TEST_UTILS_H_
