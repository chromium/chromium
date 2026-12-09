// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_PUBLIC_WEB_CLIENT_H_
#define IOS_WEB_PUBLIC_WEB_CLIENT_H_

#import <Foundation/Foundation.h>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/scoped_refptr.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "ios/web/common/user_agent.h"
#include "mojo/public/cpp/bindings/generic_pending_receiver.h"
#include "ui/base/resource/resource_scale_factor.h"

namespace base {
class RefCountedMemory;
}

class GURL;

@protocol CRWFindSession;
@protocol UITraitEnvironment;
@class NSString;
@class NSData;
@protocol UIMenuBuilder;
@class UIView;
@class WKOpenPanelParameters;

namespace net {
class SSLInfo;
}

namespace url {
class Origin;
}

namespace web {

class BrowserState;
class BrowserURLRewriter;
class CobaltController;
class ExtensionController;
class JavaScriptFeature;
class WebClient;
class WebMainParts;
class WebState;

// Enum type specifying the JavaScript Error logging level.
enum class JSErrorReportLoggingLevel : short {
  // No logging.
  NONE = 0,

  // A report without the webpage URL.
  REPORT_WITHOUT_URL,

  // A full report may be sent, including webpage URL.
  FULL
};

// Represents the Universal Opt Out state for a browser state.
enum class UniversalOptOutState {
  kNotEligible,
  kEligible,
  kEnabled,
};

// Setter and getter for the client.  The client should be set early, before any
// web code is called.
void SetWebClient(WebClient* client);
WebClient* GetWebClient();

// Interface that the embedder of the web layer implements.
class WebClient {
 public:
  WebClient();
  virtual ~WebClient();

  // Allows the embedder to set a custom WebMainParts implementation for the
  // browser startup code.
  virtual std::unique_ptr<WebMainParts> CreateWebMainParts();

  // Allows the embedder to initialize the field trial and features list
  // early.
  virtual void InitializeFieldTrialAndFeatureList() {}

  // Gives the embedder a chance to perform tasks before a web view is created.
  virtual void PreWebViewCreation() const {}

  // An embedder may support schemes that are otherwise unknown to lower-level
  // components. To control how /net/url and other components interpret urls of
  // such schemes, the embedder overrides `AddAdditionalSchemes` and adds to the
  // vectors inside the `Schemes` structure.
  struct Schemes {
    Schemes();
    ~Schemes();
    // "Standard" (RFC3986 syntax) schemes.
    std::vector<std::string> standard_schemes;
    // See https://www.w3.org/TR/powerful-features/#is-origin-trustworthy.
    std::vector<std::string> secure_schemes;
  };

  // Gives the embedder a chance to register its own standard and secure url
  // schemes early on in the startup sequence.
  virtual void AddAdditionalSchemes(Schemes* schemes) const {}

  // Returns the embedding application locale string.
  virtual std::string GetApplicationLocale() const;

  // Returns true if URL has application specific schema. Embedder must return
  // true for every custom app specific schema it supports. For example Chromium
  // browser would return true for "chrome://about" URL.
  virtual bool IsAppSpecificURL(const GURL& url) const;

  // Returns the user agent string for the specified type.
  virtual std::string GetUserAgent(UserAgentType type) const;

  // Returns the name of the main thread. If the returned string is empty,
  // the main thread name will not be set. The default implementation returns
  // an empty string and does not rename the main thread.
  virtual std::string GetMainThreadName() const;

  // Returns a string resource given its id.
  virtual std::u16string GetLocalizedString(int message_id) const;

  // Returns the contents of a resource in a std::string_view given the resource
  // id.
  virtual std::string_view GetDataResource(
      int resource_id,
      ui::ResourceScaleFactor scale_factor) const;

  // Returns the raw bytes of a scale independent data resource.
  virtual scoped_refptr<base::RefCountedMemory> GetDataResourceBytes(
      int resource_id) const;

  // Returns a list of additional WebUI schemes, if any. These additional
  // schemes act as aliases to the about: scheme. The additional schemes may or
  // may not serve specific WebUI pages depending on the particular
  // URLDataSourceIOS and its override of
  // URLDataSourceIOS::ShouldServiceRequest. For all schemes returned here,
  // view-source is allowed.
  virtual void GetAdditionalWebUISchemes(
      std::vector<std::string>* additional_schemes) {}

  // Gives the embedder a chance to add url rewriters to the BrowserURLRewriter
  // singleton.
  virtual void PostBrowserURLRewriterCreation(BrowserURLRewriter* rewriter) {}

  // Gives the embedder a chance to provide custom JavaScriptFeatures.
  virtual std::vector<JavaScriptFeature*> GetJavaScriptFeatures(
      BrowserState* browser_state) const;

  // Allows the embedder to bind an interface request for a WebState-scoped
  // interface that originated from the main frame of `web_state`. Called if
  // `web_state` could not bind the receiver itself.
  virtual void BindInterfaceReceiverFromMainFrame(
      WebState* web_state,
      mojo::GenericPendingReceiver receiver) {}

  // Calls the given `callback` with the contents of an error page to display
  // when a navigation error occurs. `error` is always a valid pointer. The
  // string passed to `callback` will be nil if no error page should be
  // displayed. Otherwise, this string will contain the details of the error
  // and maybe links to more info. `info` will have a value for SSL cert errors
  // and otherwise be nullopt. `navigation_id` is passed into this method so
  // that in the case of an SSL cert error, the blocking page can be associated
  // with the tab.
  virtual void PrepareErrorPage(WebState* web_state,
                                const GURL& url,
                                NSError* error,
                                bool is_post,
                                bool is_off_the_record,
                                const std::optional<net::SSLInfo>& info,
                                int64_t navigation_id,
                                base::OnceCallback<void(NSString*)> callback);

  // Instructs the embedder to return a container that is attached to a window.
  virtual UIView* GetWindowedContainer();

  // Enables the web-exposed Fullscreen API.
  virtual bool EnableFullscreenAPI() const;

  // Enables the logic to handle long press context menu with UIContextMenu.
  virtual bool EnableLongPressUIContextMenu() const;

  // Allows WKWebViews to be inspected using Safari's Web Inspector.
  virtual bool EnableWebInspector(web::BrowserState* browser_state) const;

  // Returns the UserAgentType that should be used by default for the web
  // content, based on the `web_state`.
  virtual UserAgentType GetDefaultUserAgent(web::WebState* web_state,
                                            const GURL& url) const;

  // Logs the default mode used (Mobile or Desktop). This is supposed to be
  // called only if the user didn't force the mode.
  virtual void LogDefaultUserAgent(web::WebState* web_state,
                                   const GURL& url) const;

  // Correct missing NTP and reading list virtualURLs and titles. Native session
  // restoration may not properly restore these items.
  virtual void CleanupNativeRestoreURLs(web::WebState* web_state) const;

  // Notify the embedder that `web_state` will display a prompt for the user.
  // Note that the implementation of this method may destroy `web state`.
  virtual void WillDisplayMediaCapturePermissionPrompt(
      web::WebState* web_state) const;

  // Returns whether `url1` and `url2` are actually pointing to the same page.
  virtual bool IsPointingToSameDocument(const GURL& url1,
                                        const GURL& url2) const;

  // Returns true if browser lockdown mode is enabled. Default return value is
  // false.
  virtual bool IsBrowserLockdownModeEnabled();

  // Sets OS lockdown mode preference value. By default, no preference value is
  // set.
  virtual void SetOSLockdownModeEnabled(bool enabled);

  virtual bool IsInsecureFormWarningEnabled(
      web::BrowserState* browser_state) const;

  virtual void BuildEditMenu(web::WebState* web_state, id<UIMenuBuilder>) const;

  // Whether the embedder implements `RunOpenPanel()` for `web_state`.
  // If this returns `false`, then the native open panel will run instead.
  // The value returned for a `web_state` cannot change during its lifetime.
  virtual bool CanRunOpenPanel(web::WebState* web_state) const
      API_AVAILABLE(ios(18.4));
  // Displays a file upload panel and calls `completion` with file URLs selected
  // by the user. `parameters` describe the file upload control which initiated
  // the call from the frame identified by `frame_origin` and `is_main_frame`.
  // This is not called if `CanRunOpenPanel()` returns false for `web_state`.
  virtual void RunOpenPanel(
      web::WebState* web_state,
      WKOpenPanelParameters* parameters,
      const url::Origin& frame_origin,
      bool is_main_frame,
      base::OnceCallback<void(NSArray<NSURL*>*)> completion) const
      API_AVAILABLE(ios(18.4));

  virtual JSErrorReportLoggingLevel GetJSErrorReportLoggingLevel(
      BrowserState* browser_state) const;

  // Returns the Cobalt controller for the given `browser_state`.
  virtual CobaltController* GetCobaltController(
      BrowserState* browser_state) const;

  // Returns the ExtensionController for `browser_state`, or nullptr if not
  // supported or enabled.
  virtual ExtensionController* GetExtensionController(
      BrowserState* browser_state) const API_AVAILABLE(ios(18.4));

  // Returns whether smooth scrolling is supported.
  virtual bool IsSmoothScrollingSupported() const;

  // Returns the Universal Opt Out state for `browser_state`.
  virtual UniversalOptOutState GetUniversalOptOutState(
      BrowserState* browser_state) const;

  // Returns true if Universal Links should be blocked for `url` in `web_state`.
  virtual bool ShouldBlockUniversalLinksForURL(WebState* web_state,
                                               const GURL& url) const;
};

}  // namespace web

#endif  // IOS_WEB_PUBLIC_WEB_CLIENT_H_
