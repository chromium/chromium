// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "components/shared_highlighting/ios/parsing_utils.h"

#import "ios/web/public/js_messaging/script_message_dict_value.h"
#import "ios/web/public/ui/crw_web_view_proxy.h"
#import "ios/web/public/ui/crw_web_view_scroll_view_proxy.h"
#import "ios/web/public/web_state.h"

namespace {
const CGFloat kCaretWidth = 4.0;

template <typename DictType>
std::optional<CGRect> ParseRectImpl(const DictType& dict) {
  if (dict.empty()) {
    return std::nullopt;
  }

  std::optional<double> x_value = dict.FindDouble("x");
  std::optional<double> y_value = dict.FindDouble("y");
  std::optional<double> width_value = dict.FindDouble("width");
  std::optional<double> height_value = dict.FindDouble("height");

  if (!x_value || !y_value || !width_value || !height_value) {
    return std::nullopt;
  }

  return CGRectMake(*x_value, *y_value, *width_value, *height_value);
}
}  // namespace

namespace shared_highlighting {

BOOL IsValidDictValue(const base::Value* value) {
  return value && value->is_dict() && !value->GetDict().empty();
}

std::optional<CGRect> ParseRect(const base::DictValue* dict) {
  if (!dict) {
    return std::nullopt;
  }
  return ParseRectImpl(*dict);
}

std::optional<CGRect> ParseRect(const web::ScriptMessageDictValue& dict) {
  return ParseRectImpl(dict);
}

std::optional<GURL> ParseURL(const std::string* url_value) {
  if (!url_value) {
    return std::nullopt;
  }

  GURL url(*url_value);
  if (!url.is_empty() && url.is_valid()) {
    return url;
  }

  return std::nullopt;
}

CGRect ConvertToBrowserRect(CGRect web_view_rect, web::WebState* web_state) {
  if (CGRectEqualToRect(web_view_rect, CGRectZero) || !web_state) {
    return web_view_rect;
  }

  id<CRWWebViewProxy> web_view_proxy = web_state->GetWebViewProxy();
  CGFloat zoom_scale = web_view_proxy.scrollViewProxy.zoomScale;
  UIEdgeInsets inset = web_view_proxy.scrollViewProxy.contentInset;

  return CGRectMake((web_view_rect.origin.x * zoom_scale) + inset.left,
                    (web_view_rect.origin.y * zoom_scale) + inset.top,
                    (web_view_rect.size.width * zoom_scale) + kCaretWidth,
                    web_view_rect.size.height * zoom_scale);
}

}  // namespace shared_highlighting
