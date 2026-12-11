// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/actor/headless_page_host.h"

#include <utility>

#include "build/build_config.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/check_is_test.h"
#include "ui/views/views_delegate.h"
#endif

#if defined(USE_AURA)
#include "ui/views/controls/webview/webview.h"
#include "ui/views/widget/widget.h"
#endif

namespace actor {

HeadlessPageHost::HeadlessPageHost(content::WebContents* contents,
                                   const gfx::Size& size) {
  contents->Resize(gfx::Rect(size));
  // TODO(b/592774117): Wire Android to OffscreenRenderingManager for offscreen
  // rendering.
#if !BUILDFLAG(IS_ANDROID)
  // Without a views environment, e.g. in unit tests, skip offscreen hosting
  // and capture.
  if (!views::ViewsDelegate::GetInstance()) {
    CHECK_IS_TEST();
    return;
  }
#if defined(USE_AURA)
  widget_ = std::make_unique<views::Widget>();
  views::Widget::InitParams params(
      views::Widget::InitParams::Ownership::CLIENT_OWNS_WIDGET,
      views::Widget::InitParams::TYPE_WINDOW_FRAMELESS);
  params.bounds = gfx::Rect(size);
  params.name = "HeadlessActorPage";
  widget_->Init(std::move(params));
  auto web_view =
      std::make_unique<views::WebView>(contents->GetBrowserContext());
  // Keep hidden so layout doesn't flip WebContents visibility back to VISIBLE.
  web_view->SetVisible(false);
  web_view->SetWebContents(contents);
  widget_->SetContentsView(std::move(web_view));
#endif  // defined(USE_AURA)
  capturer_ = contents->IncrementCapturerCount(size, /*stay_hidden=*/false,
                                               /*stay_awake=*/true,
                                               /*is_activity=*/true);
#endif  // !BUILDFLAG(IS_ANDROID)
}

HeadlessPageHost::~HeadlessPageHost() = default;

}  // namespace actor
