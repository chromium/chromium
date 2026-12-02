// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/tab_switcher/ui_bundled/test/drag_drop_test_util.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import "base/functional/callback_helpers.h"
#import "base/task/bind_post_task.h"
#import "base/test/test_future.h"

namespace {

using DataLoadCompletionBlock = void (^)(NSData* data, NSError* error);
using DataLoadHandlerBlock =
    NSProgress* (^)(DataLoadCompletionBlock completion_handler);

}  // namespace

bool ItemProviderLoadsURL(NSItemProvider* item_provider) {
  base::test::TestFuture<bool> loaded_url_future;
  auto on_loaded = base::CallbackToBlock(
      base::BindPostTaskToCurrentDefault(loaded_url_future.GetCallback()));

  auto completion_handler =
      ^(__kindof id<NSItemProviderReading> item, NSError* error) {
        const bool has_url = !error && [item isKindOfClass:[NSURL class]];
        on_loaded(has_url);
      };
  [item_provider loadObjectOfClass:[NSURL class]
                 completionHandler:completion_handler];

  return loaded_url_future.Get();
}

NSItemProvider* CreateFailingURLItemProvider() {
  DataLoadHandlerBlock load_handler =
      ^NSProgress*(DataLoadCompletionBlock completion_handler) {
        NSError* error = [NSError errorWithDomain:@"Test" code:1 userInfo:nil];
        completion_handler(nil, error);
        return nil;
      };

  const NSItemProviderRepresentationVisibility visibility =
      NSItemProviderRepresentationVisibilityAll;
  NSItemProvider* item_provider = [[NSItemProvider alloc] init];
  [item_provider
      registerDataRepresentationForTypeIdentifier:UTTypeURL.identifier
                                       visibility:visibility
                                      loadHandler:load_handler];
  return item_provider;
}
