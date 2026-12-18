// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/enterprise/common/test/connectors_internals_earl_grey_utils.h"

#import <string>

#import "base/strings/strcat.h"
#import "base/strings/sys_string_conversions.h"
#import "base/test/ios/wait_util.h"
#import "base/values.h"
#import "ios/chrome/browser/shared/model/url/chrome_url_constants.h"
#import "ios/chrome/test/earl_grey/chrome_earl_grey.h"
#import "ios/testing/earl_grey/earl_grey_test.h"
#import "ios/web/public/test/element_selector.h"
#import "url/gurl.h"

namespace {

// Returns a selector targeting `css_selector` inside `tab_element` in the
// shadow DOM of chrome://connectors-internals.
ElementSelector* ConnectorsInternalsElementSelector(
    std::string_view tab_element,
    std::string_view css_selector) {
  return [ElementSelector
      selectorWithCSSSelector:base::StrCat({"connectors-internals-app",
                                            kElementSelectorShadowDelimiter,
                                            "connectors-tabs",
                                            kElementSelectorShadowDelimiter,
                                            tab_element,
                                            kElementSelectorShadowDelimiter,
                                            css_selector})];
}

// Returns JavaScript evaluating to the `innerText` of `css_selector` inside
// `tab_element`, or an empty string if the element is not rendered yet.
NSString* ConnectorsInternalsFieldTextScript(std::string_view tab_element,
                                             std::string_view css_selector) {
  return
      [NSString stringWithFormat:@"(function() {"
                                  "  const element = %@;"
                                  "  return element ? element.innerText : '';"
                                  "})()",
                                 ConnectorsInternalsElementSelector(
                                     tab_element, css_selector)
                                     .selectorScript];
}

// Evaluates `script` in the current web state and returns its string result, or
// an empty string if it did not evaluate to a string.
NSString* EvaluateStringScript(NSString* script) {
  base::Value value = [ChromeEarlGrey evaluateJavaScript:script];
  return value.is_string() ? base::SysUTF8ToNSString(value.GetString()) : @"";
}

}  // namespace

GURL ConnectorsInternalsURL(std::string_view tab_fragment) {
  return GURL(base::StrCat({"chrome://", kChromeUIConnectorsInternalsHost,
                            tab_fragment.empty() ? "" : "#", tab_fragment}));
}

NSString* ConnectorsInternalsFieldText(std::string_view tab_element,
                                       std::string_view css_selector) {
  return EvaluateStringScript(
      ConnectorsInternalsFieldTextScript(tab_element, css_selector));
}

NSString* WaitForConnectorsInternalsFieldText(std::string_view tab_element,
                                              std::string_view css_selector,
                                              base::TimeDelta timeout) {
  NSString* script =
      ConnectorsInternalsFieldTextScript(tab_element, css_selector);
  __block NSString* field_text = @"";
  GREYAssert(
      base::test::ios::WaitUntilConditionOrTimeout(
          timeout,
          ^{
            field_text = EvaluateStringScript(script);
            return field_text.length > 0;
          }),
      @"Timed out waiting for %@ in %@ on chrome://connectors-internals.",
      base::SysUTF8ToNSString(css_selector),
      base::SysUTF8ToNSString(tab_element));
  return field_text;
}
