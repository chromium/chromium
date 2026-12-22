// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_WEBUI_CRW_WEB_UI_SCHEME_HANDLER_H_
#define IOS_WEB_WEBUI_CRW_WEB_UI_SCHEME_HANDLER_H_

#import <WebKit/WebKit.h>

#include <string_view>

#include "base/memory/scoped_refptr.h"
#include "services/network/public/cpp/shared_url_loader_factory.h"

// This class allows handling the pages associated with a WebUI URL, using the
// custom scheme handling of the WKWebView.
@interface CRWWebUISchemeHandler : NSObject <WKURLSchemeHandler>

// Initializes a host-pinned handler serving only `<scheme>://<allowedHost>/*`
// and `<scheme>://resources/*`. `CHECK`s that `URLLoaderFactory` is non-null
// and that `allowedHost` is a non-empty, canonical RFC-compliant ASCII host
// (ASCII case-folded to lowercase) distinct from `web::kWebUIResourcesHost`.
- (instancetype)initWithURLLoaderFactory:
                    (scoped_refptr<network::SharedURLLoaderFactory>)
                        URLLoaderFactory
                             allowedHost:(std::string_view)allowedHost
    NS_DESIGNATED_INITIALIZER;

// Initializes the handler with the `URLLoaderFactory` used to load the URLs
// without pinning to a single host.
// TODO(crbug.com/598687617): Remove this initializer for non-host-pinned
// configurations.
- (instancetype)initWithURLLoaderFactory:
    (scoped_refptr<network::SharedURLLoaderFactory>)URLLoaderFactory
    NS_DESIGNATED_INITIALIZER;

- (instancetype)init NS_UNAVAILABLE;

@end

#endif  // IOS_WEB_WEBUI_CRW_WEB_UI_SCHEME_HANDLER_H_
