// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/views/accessibility/caption_bubble_context_views.h"

#include <memory>

#include "base/location.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/views/accessibility/caption_bubble_session_observer_views.h"
#include "components/live_caption/caption_util.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/views/widget/widget.h"

namespace captions {

// Static
std::unique_ptr<CaptionBubbleContextBrowser>
CaptionBubbleContextBrowser::Create(content::WebContents* web_contents) {
  return std::make_unique<CaptionBubbleContextViews>(web_contents);
}

CaptionBubbleContextViews::CaptionBubbleContextViews(
    content::WebContents* web_contents)
    : CaptionBubbleContextBrowser(web_contents),
      web_contents_(web_contents->GetWeakPtr()),
      session_id_(web_contents->GetBrowserContext()->UniqueId()),
      web_contents_observer_(
          std::make_unique<CaptionBubbleSessionObserverViews>(web_contents)) {}

CaptionBubbleContextViews::~CaptionBubbleContextViews() = default;

void CaptionBubbleContextViews::GetBounds(GetBoundsCallback callback) const {
  if (!web_contents_) {
    return;
  }

  views::Widget* context_widget = views::Widget::GetTopLevelWidgetForNativeView(
      web_contents_->GetNativeView());
  if (!context_widget) {
    return;
  }

  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(std::move(callback),
                                context_widget->GetClientAreaBoundsInScreen()));
}

const std::string CaptionBubbleContextViews::GetSessionId() const {
  return session_id_;
}

void CaptionBubbleContextViews::Activate() {
  if (!web_contents_) {
    return;
  }
  // Activate the web contents and the browser window that the web contents is
  // in. Order matters: web contents needs to be active in order for the widget
  // getter to work.
  BrowserWindowInterface* browser =
      GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
          web_contents_.get());
  if (!browser) {
    return;
  }
  TabStripModel* tab_strip_model = browser->GetTabStripModel();
  if (!tab_strip_model) {
    return;
  }
  int index = tab_strip_model->GetIndexOfWebContents(web_contents_.get());
  if (index == TabStripModel::kNoTab) {
    return;
  }
  base::WeakPtr<content::WebContents> web_contents = web_contents_;
  // Activating a tab marked for reload can synchronously swap out its
  // RenderFrameHost and destroy the DocumentService that owns `this`. Do not
  // access `this` after `ActivateTabAt()`.
  tab_strip_model->ActivateTabAt(index);
  if (!web_contents) {
    return;
  }
  views::Widget* context_widget = views::Widget::GetTopLevelWidgetForNativeView(
      web_contents->GetNativeView());
  if (context_widget) {
    context_widget->Activate();
  }
}

bool CaptionBubbleContextViews::IsActivatable() const {
  return true;
}

bool CaptionBubbleContextViews::ShouldAvoidOverlap() const {
  if (!web_contents_) {
    return false;
  }
  // Avoid overlap if web_contents_ doesn't belong to a tab.
  return !GlobalBrowserCollection::GetInstance()->FindBrowserWithTab(
      web_contents_.get());
}

std::unique_ptr<CaptionBubbleSessionObserver>
CaptionBubbleContextViews::GetCaptionBubbleSessionObserver() {
  if (web_contents_observer_) {
    return std::move(web_contents_observer_);
  }

  return nullptr;
}

OpenCaptionSettingsCallback
CaptionBubbleContextViews::GetOpenCaptionSettingsCallback() {
  // Unretained is safe because the caption bubble context outlives the caption
  // bubble that uses this callback.
  return base::BindRepeating(&CaptionBubbleContextViews::OpenCaptionSettings,
                             base::Unretained(this));
}

void CaptionBubbleContextViews::OpenCaptionSettings() {
  if (!web_contents_) {
    return;
  }
  content::OpenURLParams params =
      content::OpenURLParams::CreateBrowserInitiated(
          GURL(GetCaptionSettingsUrl()),
          ui::mojom::WindowOpenDisposition::kNewForegroundTab,
          ui::PAGE_TRANSITION_LINK);
  web_contents_->OpenURL(params, /*navigation_handle_callback=*/{});
}
}  // namespace captions
