// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/plugins/plugin_observer_android.h"

#include <utility>

#include "chrome/browser/plugins/plugin_observer_common.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/site_instance.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "ui/base/mojom/window_open_disposition.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/origin.h"

DEFINE_USER_DATA(PluginObserverAndroid);

void PluginObserverAndroid::BindPluginHost(
    mojo::PendingAssociatedReceiver<chrome::mojom::PluginHost> receiver,
    content::RenderFrameHost* rfh) {
  auto* web_contents = content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents)
    return;
  auto* tab = tabs::TabInterface::MaybeGetFromContents(web_contents);
  auto* plugin_helper = tab ? PluginObserverAndroid::From(tab) : nullptr;
  if (!plugin_helper)
    return;
  plugin_helper->plugin_host_receivers_.Bind(rfh, std::move(receiver));
}

// static
PluginObserverAndroid* PluginObserverAndroid::From(tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

PluginObserverAndroid::PluginObserverAndroid(tabs::TabInterface& tab,
                                             content::WebContents* web_contents)
    : web_contents_(*web_contents),
      plugin_host_receivers_(web_contents, this),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {}

PluginObserverAndroid::~PluginObserverAndroid() = default;

void PluginObserverAndroid::OpenPDF(const GURL& url) {
  content::RenderFrameHost& render_frame_host =
      plugin_host_receivers_.CurrentTargetFrame();

  content::Referrer referrer;
  if (!CanOpenPdfUrl(render_frame_host, url, &referrer)) {
    return;
  }

  // OpenPDF() is triggered by a renderer IPC with a document-supplied URL, so
  // treat the navigation as renderer-initiated to attribute it to the
  // requesting frame rather than the browser.
  content::OpenURLParams open_url_params =
      content::OpenURLParams::CreateRendererInitiated(
          url, ui::mojom::WindowOpenDisposition::kCurrentTab,
          ui::PAGE_TRANSITION_LINK, referrer,
          render_frame_host.GetCurrentInitiatorNavigationState());
  open_url_params.initiator_origin = render_frame_host.GetLastCommittedOrigin();
  open_url_params.initiator_frame_token = render_frame_host.GetFrameToken();
  open_url_params.initiator_process_id =
      render_frame_host.GetProcess()->GetDeprecatedID();
  open_url_params.source_site_instance = render_frame_host.GetSiteInstance();
  // On Android, PDFs downloaded with a user gesture are auto-opened.
  open_url_params.user_gesture =
      render_frame_host.ConsumeTransientUserActivation();
  web_contents_->OpenURL(open_url_params, /*navigation_handle_callback=*/{});
}
