// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/webview_example.h"

#include <memory>

#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/layout/fill_layout.h"

namespace views::examples {

WebViewExample::WebViewExample(content::BrowserContext* browser_context)
    : webview_(nullptr), browser_context_(browser_context) {}

WebViewExample::~WebViewExample() = default;

void WebViewExample::CreateExampleView(View* container) {
  webview_ =
      container->AddChildView(std::make_unique<WebView>(browser_context_));
  webview_->SetAcceleratorHandling(WebContentsAcceleratorHandling::kEnabled);
  container->SetLayoutManager(std::make_unique<FillLayout>());
  webview_->LoadInitialURL(GURL("http://www.google.com/"));
  webview_->GetWebContents()->Focus();
}

}  // namespace views::examples
