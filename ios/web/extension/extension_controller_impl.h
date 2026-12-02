// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_EXTENSION_EXTENSION_CONTROLLER_IMPL_H_
#define IOS_WEB_EXTENSION_EXTENSION_CONTROLLER_IMPL_H_

#import <Foundation/Foundation.h>

#import "base/functional/callback_forward.h"
#import "base/memory/weak_ptr.h"
#import "base/sequence_checker.h"
#import "ios/web/public/extension/extension_controller.h"

@class WKWebExtension;
@class WKWebExtensionController;

namespace web {

// Implementation of ExtensionController that manages a WKWebExtensionController
// (available on iOS 18.4+).
class API_AVAILABLE(ios(18.4)) ExtensionControllerImpl
    : public ExtensionController {
 public:
  ExtensionControllerImpl();
  ~ExtensionControllerImpl() override;

  ExtensionControllerImpl(const ExtensionControllerImpl&) = delete;
  ExtensionControllerImpl& operator=(const ExtensionControllerImpl&) = delete;

  // ExtensionController:
  void LoadBuiltInExtension(BuiltInExtension extension,
                            base::OnceCallback<void(bool)> callback) override;
  void UnloadBuiltInExtension(BuiltInExtension extension,
                              base::OnceCallback<void(bool)> callback) override;
  bool IsBuiltInExtensionLoaded(BuiltInExtension extension) const override;

  // Returns the underlying WKWebExtensionController if available.
  WKWebExtensionController* GetWKWebExtensionController() const;

 private:
  friend class ExtensionControllerImplTest;

  // Creates and configures a `WKWebExtensionContext` for a trusted
  // `wk_extension`, granting all requested permissions upfront without user
  // prompting, and loads it into `extension_controller_`. Must not be used for
  // untrusted or user-installable extensions. If `restrict_to_url_patterns` is
  // non-nil, it must be non-empty (`CHECK`ed), and grants only those
  // WebExtension match pattern strings (passed to `WKWebExtensionMatchPattern`,
  // e.g., `"https://example.com/*"`); every pattern string must be valid
  // (`CHECK`ed). If nil, grants all match patterns requested by
  // `wk_extension`'s manifest. Returns false if loading fails.
  bool LoadTrustedExtension(WKWebExtension* wk_extension,
                            NSArray<NSString*>* restrict_to_url_patterns,
                            bool allow_in_off_the_record);

  // Called when the WKWebExtension has been created.
  void OnBuiltInWebExtensionCreated(BuiltInExtension extension,
                                    base::OnceCallback<void(bool)> callback,
                                    WKWebExtension* wk_extension);

  SEQUENCE_CHECKER(sequence_checker_);

  WKWebExtensionController* extension_controller_ = nil;

  base::WeakPtrFactory<ExtensionControllerImpl> weak_ptr_factory_{this};
};

}  // namespace web

#endif  // IOS_WEB_EXTENSION_EXTENSION_CONTROLLER_IMPL_H_
