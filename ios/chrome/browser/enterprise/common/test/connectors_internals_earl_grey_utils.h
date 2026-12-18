// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_ENTERPRISE_COMMON_TEST_CONNECTORS_INTERNALS_EARL_GREY_UTILS_H_
#define IOS_CHROME_BROWSER_ENTERPRISE_COMMON_TEST_CONNECTORS_INTERNALS_EARL_GREY_UTILS_H_

#import <Foundation/Foundation.h>

#import <string_view>

#import "base/test/ios/wait_util.h"
#import "base/time/time.h"

class GURL;

// Returns the chrome://connectors-internals URL, optionally targeting a tab
// fragment (e.g. "managed-client-certificate").
GURL ConnectorsInternalsURL(std::string_view tab_fragment = {});

// Returns the `innerText` of `css_selector` inside `tab_element` (e.g.
// "signals-reporting" or "managed-client-certificate") on
// chrome://connectors-internals, or an empty string if the element is not
// rendered yet.
NSString* ConnectorsInternalsFieldText(std::string_view tab_element,
                                       std::string_view css_selector);

// Waits until `css_selector` inside `tab_element` on
// chrome://connectors-internals has non-empty `innerText`, and returns it.
// Fails the test if `timeout` elapses.
NSString* WaitForConnectorsInternalsFieldText(
    std::string_view tab_element,
    std::string_view css_selector,
    base::TimeDelta timeout = base::test::ios::kWaitForActionTimeout);

#endif  // IOS_CHROME_BROWSER_ENTERPRISE_COMMON_TEST_CONNECTORS_INTERNALS_EARL_GREY_UTILS_H_
