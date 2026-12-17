// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/webview_example.h"

#include <memory>

#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/examples/example_layout.h"
#include "ui/views/layout/box_layout.h"
#include "ui/views/metadata/view_factory.h"
#include "ui/views/view.h"
#include "ui/views/view_class_properties.h"

namespace views::examples {

WebViewExample::WebViewExample(content::BrowserContext* browser_context)
    : webview_(nullptr), browser_context_(browser_context) {}

WebViewExample::~WebViewExample() = default;

void WebViewExample::CreateExampleView(View* container) {
  Builder<View>(container)
      .AddChild(CreateFillingExampleLayout().AddChild(
          Builder<WebView>()
              .CopyAddressTo(&webview_)
              .SetBrowserContext(browser_context_)
              .SetAcceleratorHandling(WebContentsAcceleratorHandling::kEnabled)
              .SetProperty(kBoxLayoutFlexKey, BoxLayoutFlexSpecification())))
      .BuildChildren();
  webview_->LoadInitialURL(GURL("http://www.google.com/"));
  webview_->GetWebContents()->Focus();
}

}  // namespace views::examples
