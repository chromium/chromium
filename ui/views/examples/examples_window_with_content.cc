// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/views/examples/examples_window_with_content.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/functional/callback.h"
#include "content/public/browser/browser_context.h"
#include "ui/views/examples/create_examples.h"
#include "ui/views/examples/example_base.h"
#include "ui/views/examples/example_descriptor.h"
#include "ui/views/examples/grit/views_examples_resources.h"
#include "ui/views/examples/webview_example.h"

namespace views::examples {

namespace {

std::unique_ptr<ExampleBase> CreateWebViewExample(
    content::BrowserContext* browser_context) {
  return std::make_unique<WebViewExample>(browser_context);
}

}  // namespace

void ShowExamplesWindowWithContent(base::OnceClosure on_close,
                                   content::BrowserContext* browser_context,
                                   gfx::NativeWindow window_context) {
  ExampleDescriptorVector examples = CreateExampleDescriptors();
  examples.push_back(MakeExampleDescriptor<WebViewExample>(
      IDS_WEBVIEW_SELECT_LABEL,
      base::BindRepeating(&CreateWebViewExample,
                          base::Unretained(browser_context))));
  ShowExamplesWindow(std::move(on_close), std::move(examples), window_context);
}

}  // namespace views::examples
