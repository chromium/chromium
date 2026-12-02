// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/extension/web_extension.h"

#import <Foundation/Foundation.h>
#import <WebKit/WebKit.h>

#import <utility>
#import <vector>

#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/logging.h"
#import "base/sequence_checker.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/bind_post_task.h"
#import "base/task/sequenced_task_runner.h"

namespace web {

WebExtension::WebExtension(NSURL* extension_url)
    : extension_url_(extension_url) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  CHECK(extension_url_);
}

WebExtension::~WebExtension() = default;

WKWebExtension* WebExtension::GetWKWebExtension() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return extension_;
}

void WebExtension::CreateWKWebExtension(
    base::OnceCallback<void(WKWebExtension*)> completion_handler) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (extension_ || loading_failed_) {
    std::move(completion_handler).Run(extension_);
    return;
  }

  // If `pending_callbacks_` is not empty, the extension is already being
  // loaded. Queue the callback and return early.
  bool extension_creation_in_progress = !pending_callbacks_.empty();

  pending_callbacks_.push_back(std::move(completion_handler));

  if (extension_creation_in_progress) {
    return;
  }

  __block auto post_callback =
      base::BindPostTask(base::SequencedTaskRunner::GetCurrentDefault(),
                         base::BindOnce(&WebExtension::OnExtensionLoaded,
                                        weak_factory_.GetWeakPtr()));

  [WKWebExtension extensionWithResourceBaseURL:extension_url_
                             completionHandler:^(WKWebExtension* extension,
                                                 NSError* error) {
                               std::move(post_callback).Run(extension, error);
                             }];
}

NSURL* WebExtension::GetExtensionURL() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return extension_url_;
}

void WebExtension::OnExtensionLoadComplete(bool success, NSError* error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  if (!success) {
    DLOG(ERROR) << "Failed to load web extension: "
                << (error ? base::SysNSStringToUTF8(error.localizedDescription)
                          : "unknown error");
  }
}

void WebExtension::OnExtensionLoaded(WKWebExtension* extension,
                                     NSError* error) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  extension_ = error ? nil : extension;
  loading_failed_ = !extension_;

  WKWebExtension* loaded_extension = extension_;
  std::vector<base::OnceCallback<void(WKWebExtension*)>> callbacks =
      std::move(pending_callbacks_);
  pending_callbacks_.clear();

  OnExtensionLoadComplete(!loading_failed_, error);

  for (auto& cb : callbacks) {
    std::move(cb).Run(loaded_extension);
  }
}

}  // namespace web
