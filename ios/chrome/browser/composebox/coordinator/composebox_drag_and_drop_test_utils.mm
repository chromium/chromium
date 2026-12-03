// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/composebox/coordinator/composebox_drag_and_drop_test_utils.h"

void RegisterComposeboxTestFileRepresentation(
    NSItemProvider* provider,
    UTType* content_type,
    NSProgress* (^load_handler)(void (^)(NSURL*, BOOL, NSError*))) {
  const NSItemProviderRepresentationVisibility visibility =
      NSItemProviderRepresentationVisibilityAll;
  [provider registerFileRepresentationForTypeIdentifier:content_type.identifier
                                            fileOptions:0
                                             visibility:visibility
                                            loadHandler:load_handler];
}

NSItemProvider* MakeComposeboxTestFileItemProvider(NSURL* file_url,
                                                   UTType* content_type) {
  NSItemProvider* provider = [[NSItemProvider alloc] init];
  RegisterComposeboxTestFileRepresentation(
      provider, content_type,
      ^NSProgress*(void (^completion_handler)(NSURL*, BOOL, NSError*)) {
        completion_handler(file_url, NO, nil);
        return nil;
      });
  return provider;
}
