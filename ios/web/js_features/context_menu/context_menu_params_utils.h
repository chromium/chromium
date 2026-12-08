// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_JS_FEATURES_CONTEXT_MENU_CONTEXT_MENU_PARAMS_UTILS_H_
#define IOS_WEB_JS_FEATURES_CONTEXT_MENU_CONTEXT_MENU_PARAMS_UTILS_H_

#import <optional>

#import "ios/web/public/ui/context_menu_params.h"

namespace web {
class ScriptMessageDictValue;

// Maximum allowed size for a screenshot. (CGSize.width * CGSize.height)
inline constexpr double kContextMenuMaxScreenshotSize = 1e7;

// Creates a `ContextMenuParams` from a `ScriptMessageDictValue` representing an
// HTML element. The fields "href", "src", "title", "referrerPolicy" and
// "innerText" will be used (if present) to generate the ContextMenuParams.
// If set, all these fields must have String values.
// This constructor does not set fields relative to the touch event (view and
// location).
std::optional<ContextMenuParams> ContextMenuParamsFromElementDictionary(
    const ScriptMessageDictValue& element);

}  // namespace web

#endif  // IOS_WEB_JS_FEATURES_CONTEXT_MENU_CONTEXT_MENU_PARAMS_UTILS_H_
