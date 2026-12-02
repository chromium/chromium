// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_EXTENSION_WEB_EXTENSION_H_
#define IOS_WEB_EXTENSION_WEB_EXTENSION_H_

#import <Foundation/Foundation.h>

#import <vector>

#import "base/functional/callback_forward.h"
#import "base/memory/weak_ptr.h"
#import "base/sequence_checker.h"

@class WKWebExtension;

namespace web {

// Manages loading and caching of a `WKWebExtension` instance from a resource
// base URL.
class API_AVAILABLE(ios(18.4)) WebExtension {
 public:
  // Creates a web extension backed by the resources at `extension_url`, which
  // must be non-nil.
  explicit WebExtension(NSURL* extension_url);

  WebExtension(const WebExtension&) = delete;
  WebExtension& operator=(const WebExtension&) = delete;

  virtual ~WebExtension();

  // Returns the cached `WKWebExtension` instance if ready, or nil.
  WKWebExtension* GetWKWebExtension() const;

  // Asynchronously creates and returns the `WKWebExtension` instance.
  // Multiple concurrent calls queue their completion handlers.
  void CreateWKWebExtension(
      base::OnceCallback<void(WKWebExtension*)> completion_handler);

  // Returns the URL of the extension resources directory.
  NSURL* GetExtensionURL() const;

 protected:
  // Invoked when loading the `WKWebExtension` finishes, whether it succeeded
  // or failed. `error` may be nil even when `success` is false.
  virtual void OnExtensionLoadComplete(bool success, NSError* error);

 private:
  // Invoked when `[WKWebExtension extensionWithResourceBaseURL:...]` finishes.
  void OnExtensionLoaded(WKWebExtension* extension, NSError* error);

  SEQUENCE_CHECKER(sequence_checker_);

  // URL of the extension resources directory.
  NSURL* extension_url_ = nil;

  // Cached `WKWebExtension` instance, or nil if not loaded.
  WKWebExtension* extension_ = nil;

  // Whether the extension failed to load.
  bool loading_failed_ = false;

  // Callbacks waiting for the extension to finish loading.
  std::vector<base::OnceCallback<void(WKWebExtension*)>> pending_callbacks_;

  // Weak pointer factory for asynchronous completion callbacks.
  base::WeakPtrFactory<WebExtension> weak_factory_{this};
};

}  // namespace web

#endif  // IOS_WEB_EXTENSION_WEB_EXTENSION_H_
