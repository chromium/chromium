// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/contextual_tasks/contextual_tasks_scrim_view.h"

#include <string>

#include "base/strings/strcat.h"
#include "chrome/browser/ui/browser_element_identifiers.h"
#include "chrome/common/webui_url_constants.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "ui/base/metadata/metadata_impl_macros.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/view_class_properties.h"
#include "url/gurl.h"

#if defined(USE_AURA)
#include <memory>
#include <utility>

#include "ui/aura/env.h"
#include "ui/aura/window.h"
#include "ui/aura/window_occlusion_tracker.h"
#endif

namespace contextual_tasks {

ContextualTasksScrimView::ContextualTasksScrimView(
    content::BrowserContext* browser_context)
    : views::WebView(browser_context) {
  SetProperty(views::kElementIdentifierKey, kContextualTasksScrimViewElementId);
}

ContextualTasksScrimView::~ContextualTasksScrimView() {
  // Detach the WebContents before releasing `occlusion_tracker_exclude_` so
  // the native view is hidden and unparented before it is unexcluded.
  SetWebContents(nullptr);
}

void ContextualTasksScrimView::SetWebContents(
    content::WebContents* web_contents) {
  is_showing_error_page_ =
      web_contents && web_contents->GetVisibleURL().ref() == "error";
#if defined(USE_AURA)
  aura::Window* const new_window =
      web_contents ? web_contents->GetNativeView() : nullptr;
  std::unique_ptr<aura::WindowOcclusionTracker::ScopedExclude> old_exclude;
  if (occlusion_tracker_exclude_ &&
      (!new_window || occlusion_tracker_exclude_->window() != new_window)) {
    // Keep the previous window excluded until `views::WebView::SetWebContents`
    // detaches and hides it so it cannot transiently occlude siblings.
    old_exclude = std::move(occlusion_tracker_exclude_);
  }
  if (new_window && !new_window->is_destroying() &&
      !occlusion_tracker_exclude_ && aura::Env::HasInstance()) {
    occlusion_tracker_exclude_ =
        std::make_unique<aura::WindowOcclusionTracker::ScopedExclude>(
            new_window);
  }
#endif
  views::WebView::SetWebContents(web_contents);
}

void ContextualTasksScrimView::SetShowErrorPage(bool show_error_page) {
  if (is_showing_error_page_ == show_error_page || !web_contents()) {
    return;
  }
  is_showing_error_page_ = show_error_page;
  const GURL target_url(
      base::StrCat({chrome::kChromeUIContextualTasksGhostLoaderURL,
                    show_error_page ? "#error" : "#ghost-loader"}));
  web_contents()->GetController().LoadURL(target_url, content::Referrer(),
                                          ui::PAGE_TRANSITION_AUTO_TOPLEVEL,
                                          std::string());
}

BEGIN_METADATA(ContextualTasksScrimView)
END_METADATA

}  // namespace contextual_tasks
