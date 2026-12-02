// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/extension/gpc_web_extension/gpc_web_extension.h"

#import "base/apple/bundle_locations.h"
#import "base/debug/dump_without_crashing.h"
#import "base/no_destructor.h"

namespace web {

namespace {

// Returns the URL to the bundled GPC web extension resources directory.
NSURL* GetGPCExtensionURL() {
  NSString* resource_path = base::apple::FrameworkBundle().resourcePath;
  NSString* path = [resource_path
      stringByAppendingPathComponent:@"web_extensions/gpc_web_extension"];
  return [NSURL fileURLWithPath:path isDirectory:YES];
}

}  // namespace

// static
GPCWebExtension* GPCWebExtension::GetInstance() {
  static base::NoDestructor<GPCWebExtension> instance;
  return instance.get();
}

GPCWebExtension::GPCWebExtension() : WebExtension(GetGPCExtensionURL()) {}

GPCWebExtension::~GPCWebExtension() = default;

void GPCWebExtension::OnExtensionLoadComplete(bool success, NSError* error) {
  if (!success) {
    base::debug::DumpWithoutCrashing();
  }
  WebExtension::OnExtensionLoadComplete(success, error);
}

}  // namespace web
