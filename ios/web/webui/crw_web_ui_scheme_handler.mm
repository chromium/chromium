// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/web/webui/crw_web_ui_scheme_handler.h"

#import <map>
#import <optional>
#import <string>
#import <string_view>
#import <utility>

#import "base/check.h"
#import "base/check_op.h"
#import "base/files/file_path.h"
#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "ios/web/js_messaging/web_view_web_state_map.h"
#import "ios/web/public/web_client.h"
#import "ios/web/public/web_state.h"
#import "ios/web/util/nsurl_util.h"
#import "ios/web/webui/url_fetcher_block_adapter.h"
#import "ios/web/webui/web_ui_constants.h"
#import "ios/web/webui/web_ui_ios_controller_factory_registry.h"
#import "net/base/apple/url_conversions.h"
#import "net/base/url_util.h"
#import "url/gurl.h"
#import "url/origin.h"
#import "url/scheme_host_port.h"
#import "url/url_canon.h"

namespace {

NSString* const kContentTypeHeader = @"Content-Type";

// Returns the error code associated with `URL`.
NSInteger GetErrorCodeForUrl(const GURL& URL) {
  web::WebUIIOSControllerFactory* factory =
      web::WebUIIOSControllerFactoryRegistry::GetInstance();
  return factory ? factory->GetErrorCodeForWebUIURL(URL)
                 : NSURLErrorUnsupportedURL;
}

// Creates an `NSURLErrorDomain` error with `code`, attaching `failing_url` when
// non-nil.
NSError* CreateSchemeTaskError(NSInteger code, NSURL* failing_url) {
  NSDictionary* user_info =
      failing_url ? @{NSURLErrorFailingURLErrorKey : failing_url} : nil;
  return [NSError errorWithDomain:NSURLErrorDomain
                             code:code
                         userInfo:user_info];
}

// Derives a MIME type for `url` based on its file extension, defaulting to
// `text/html`.
NSString* DeriveContentTypeForURL(const GURL& url) {
  std::string extension = base::FilePath(url.ExtractFileName()).Extension();
  if (extension == ".js") {
    return @"text/javascript; charset=UTF-8";
  }
  if (extension == ".css") {
    return @"text/css; charset=UTF-8";
  }
  if (extension == ".svg") {
    return @"image/svg+xml";
  }
  return @"text/html";
}

// Validates `request` (whose parsed URL is `url`) against `web_view`'s state
// and returns an `NSURLErrorDomain` error code, or `0` if the request is
// allowed.
NSInteger GetErrorCodeForRequest(NSURLRequest* request,
                                 const GURL& url,
                                 WKWebView* web_view) {
  // Check the mainDocumentURL as the URL might be one of the subresource, so
  // not a WebUI URL itself.
  GURL web_ui_url = net::GURLWithNSURL(request.mainDocumentURL);
  NSInteger error_code = GetErrorCodeForUrl(web_ui_url);
  if (error_code != 0) {
    return error_code;
  }

  if (!url.is_valid()) {
    return NSURLErrorNoPermissionsToReadFile;
  }

  // The "Access-Control-Allow-Origin" header is required below to allow
  // requests from any WebUI page to load chrome://resources URLs. However,
  // requests between different WebUI pages are blocked directly instead.

  // Allow the main-frame navigation request itself (its URL matches the
  // provisional webView.URL).
  // Subresource requests are gated on the WebState's last committed URL
  // because both `webView.URL` and `backForwardList.currentItem.URL` may
  // already point at the destination of an in-progress navigation. The main
  // document request itself is loaded before commit and is identified by
  // matching `webView.URL`.
  GURL web_view_url = net::GURLWithNSURL(web_view.URL);
  web::WebState* web_state = web::GetWebStateForWebView(web_view);
  GURL committed_url = web_state ? web_state->GetLastCommittedURL() : GURL();
  bool is_main_document_request = url.EqualsIgnoringRef(web_view_url);
  bool is_shared_resource_request = url.host() == web::kWebUIResourcesHost &&
                                    GetErrorCodeForUrl(committed_url) == 0;
  if (!web_state || !web_view_url.is_valid() ||
      (!is_main_document_request && !is_shared_resource_request &&
       url::SchemeHostPort(url) != url::SchemeHostPort(committed_url))) {
    return NSURLErrorNoPermissionsToReadFile;
  }

  return 0;
}

// Validates `request_nsurl` (whose parsed URL is `url`) against `allowed_host`,
// returning `0` if allowed or an `NSURLErrorDomain` error code otherwise.
NSInteger GetErrorCodeForPinnedRequest(NSURL* request_nsurl,
                                       const GURL& url,
                                       std::string_view allowed_host) {
  CHECK(!allowed_host.empty());
  // Host-pinned mode performs zero `mainDocumentURL`, provisional
  // `webView.URL`, or `GetLastCommittedURL()` heuristics. Also verify
  // `NSURL`/`GURL` authority agreement to close `url::SCHEME_WITH_HOST`,
  // percent-encoded host, and `NSURL`/`GURL` parser differentials.
  const bool is_allowed_host =
      url.is_valid() && web::GetWebClient()->IsAppSpecificURL(url) &&
      (url.host() == allowed_host || url.host() == web::kWebUIResourcesHost) &&
      web::NSURLMatchesGURLAuthority(request_nsurl, url);
  if (!is_allowed_host) {
    return NSURLErrorNoPermissionsToReadFile;
  }

  GURL::Replacements replacements;
  replacements.SetHostStr(allowed_host);
  url::Origin origin = url::Origin::Create(url.ReplaceComponents(replacements));
  if (origin.opaque()) {
    return NSURLErrorNoPermissionsToReadFile;
  }

  return GetErrorCodeForUrl(origin.GetURL());
}

}  // namespace

@implementation CRWWebUISchemeHandler {
  scoped_refptr<network::SharedURLLoaderFactory> _URLLoaderFactory;

  // Canonical lowercase non-empty host this handler is pinned to, or
  // `std::nullopt` in legacy unpinned mode.
  std::optional<std::string> _allowedHost;

  // Set of live WebUI fetchers for retrieving data.
  std::map<id<WKURLSchemeTask>, std::unique_ptr<web::URLFetcherBlockAdapter>>
      _map;
}

- (instancetype)initWithURLLoaderFactory:
                    (scoped_refptr<network::SharedURLLoaderFactory>)
                        URLLoaderFactory
                             allowedHost:(std::string_view)allowedHost {
  self = [super init];
  if (self) {
    CHECK(URLLoaderFactory);
    CHECK(!allowedHost.empty());
    _URLLoaderFactory = std::move(URLLoaderFactory);
    url::CanonHostInfo hostInfo;
    std::string canonicalHost = net::CanonicalizeHost(allowedHost, &hostInfo);
    const BOOL isValidHost = base::IsStringASCII(allowedHost) &&
                             !canonicalHost.empty() &&
                             canonicalHost == base::ToLowerASCII(allowedHost) &&
                             net::IsCanonicalizedHostCompliant(canonicalHost);
    CHECK(isValidHost);
    CHECK_NE(canonicalHost, web::kWebUIResourcesHost);
    _allowedHost = std::move(canonicalHost);
  }
  return self;
}

- (instancetype)initWithURLLoaderFactory:
    (scoped_refptr<network::SharedURLLoaderFactory>)URLLoaderFactory {
  self = [super init];
  if (self) {
    _URLLoaderFactory = std::move(URLLoaderFactory);
  }
  return self;
}

- (void)webView:(WKWebView*)webView
    startURLSchemeTask:(id<WKURLSchemeTask>)urlSchemeTask {
  NSURLRequest* request = urlSchemeTask.request;
  NSURL* requestNSURL = request.URL;
  GURL URL = net::GURLWithNSURL(requestNSURL);

  NSInteger errorCode =
      _allowedHost.has_value()
          ? GetErrorCodeForPinnedRequest(requestNSURL, URL, *_allowedHost)
          : GetErrorCodeForRequest(request, URL, webView);
  if (errorCode != 0) {
    [urlSchemeTask
        didFailWithError:CreateSchemeTaskError(errorCode, requestNSURL)];
    return;
  }

  __weak CRWWebUISchemeHandler* weakSelf = self;
  auto adapter = std::make_unique<web::URLFetcherBlockAdapter>(
      URL, _URLLoaderFactory,
      ^(NSData* data, NSDictionary* headers,
        web::URLFetcherBlockAdapter* fetcher) {
        [weakSelf didFetchData:data
                       headers:headers
                       fetcher:fetcher
                 URLSchemeTask:urlSchemeTask];
      });
  _map.insert(std::make_pair(urlSchemeTask, std::move(adapter)));
  _map.find(urlSchemeTask)->second->Start();
}

- (void)webView:(WKWebView*)webView
    stopURLSchemeTask:(id<WKURLSchemeTask>)urlSchemeTask {
  auto result = _map.find(urlSchemeTask);
  if (result != _map.end()) {
    _map.erase(result);
  }
}

#pragma mark - Private

// Delivers fetched WebUI `data` and `headers` to `URLSchemeTask` if the task is
// still active, deriving `Content-Type` when absent.
- (void)didFetchData:(NSData*)data
             headers:(NSDictionary*)headers
             fetcher:(web::URLFetcherBlockAdapter*)fetcher
       URLSchemeTask:(id<WKURLSchemeTask>)URLSchemeTask {
  if (_map.find(URLSchemeTask) == _map.end()) {
    return;
  }
  // Content type must be set. Derive it from the file extension if it was not
  // already provided in the headers.
  if (!headers[kContentTypeHeader]) {
    NSMutableDictionary* mutableHeaders =
        [[NSMutableDictionary alloc] initWithDictionary:headers];
    mutableHeaders[kContentTypeHeader] =
        DeriveContentTypeForURL(fetcher->getUrl());
    headers = mutableHeaders;
  }

  NSHTTPURLResponse* response =
      [[NSHTTPURLResponse alloc] initWithURL:URLSchemeTask.request.URL
                                  statusCode:200
                                 HTTPVersion:@"HTTP/1.1"
                                headerFields:headers];
  [URLSchemeTask didReceiveResponse:response];
  [URLSchemeTask didReceiveData:data];
  [URLSchemeTask didFinish];
  _map.erase(URLSchemeTask);
}

@end
