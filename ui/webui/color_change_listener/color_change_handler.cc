// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/webui/color_change_listener/color_change_handler.h"

#include <string>
#include <utility>

#include "base/feature_list.h"
#include "base/strings/string_number_conversions.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui_data_source.h"
#include "mojo/public/cpp/bindings/message.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/webui/resource_path.h"
#include "ui/color/color_provider.h"

namespace ui {

ColorChangeHandler::ColorChangeHandler(
    content::RenderFrameHost* render_frame_host)
    : WebContentsObserver(
          content::WebContents::FromRenderFrameHost(render_frame_host)),
      content::DocumentUserData<ColorChangeHandler>(render_frame_host) {}

ColorChangeHandler::~ColorChangeHandler() = default;

void ColorChangeHandler::Bind(
    mojo::PendingReceiver<color_change_listener::mojom::PageHandler>
        pending_receiver,
    bool allow_non_webui) {
  // Note: This binder is registered for all renderers, as its exposed via
  // RegisterWebUIControllerInterfaceBinder as well as
  // WebUIBrowserInterfaceBrokerRegistry. Once its only exposed via
  // WebUIBrowserInterfaceBrokerRegistry we can remove this check.
  // TODO(crbug.com/452983498): Remove this check once we have migrated all
  // RegisterWebUIControllerInterfaceBinder calls to registry.ForWebUI().Add()
  // calls.
  if (!allow_non_webui && !render_frame_host().GetWebUI()) {
    mojo::ReportBadMessage(
        "Attempted to bind ColorChangeHandler to a non-WebUI frame");
    return;
  }
  receiver_.Bind(std::move(pending_receiver));
}

void ColorChangeHandler::SetPage(
    mojo::PendingRemote<color_change_listener::mojom::Page> pending_page) {
  page_.Bind(std::move(pending_page));
  // Fire an event immediately to ensure the page has the most up-to-date color.
  // This handles the race condition where the WebContents' ColorProvider
  // changes before the WebUI Javascript has finished loading and bound the
  // page.
  // TODO(crbug.com/532226039): Investigate whether we can improve the
  // performance, such as creating ColorChangeHandler earlier than the mojo
  // binding.
  page_->OnColorProviderChanged(GetColorProviderVersion());
}

void ColorChangeHandler::OnColorProviderChanged() {
  if (page_.is_bound()) {
    page_->OnColorProviderChanged(GetColorProviderVersion());
  }
}

std::string ColorChangeHandler::GetColorProviderVersion() const {
  if (!base::FeatureList::IsEnabled(features::kWebUIVersionedColorsCss) ||
      !web_contents()) {
    return std::string();
  }
  return base::NumberToString(web_contents()->GetColorProvider().unique_id());
}

DOCUMENT_USER_DATA_KEY_IMPL(ColorChangeHandler);

}  // namespace ui
