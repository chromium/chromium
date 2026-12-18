// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/ukm_internals_ui.h"

#include <stddef.h>

#include <memory>
#include <string>
#include <utility>

#include "base/callback_list.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "components/grit/ukm_resources.h"
#include "components/grit/ukm_resources_map.h"
#include "components/ukm/debug/ukm_debug_data_extractor.h"
#include "components/ukm/ukm_service.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/content_browser_client.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/browser/web_ui_data_source.h"
#include "content/public/browser/web_ui_message_handler.h"
#include "content/public/common/content_client.h"
#include "content/public/common/url_constants.h"

namespace content {
namespace {

void CreateAndAddUkmHTMLSource(BrowserContext* browser_context) {
  WebUIDataSource* source =
      WebUIDataSource::CreateAndAdd(browser_context, kChromeUIUkmHost);

  source->AddResourcePaths(kUkmResources);
  source->SetDefaultResource(IDR_UKM_UKM_INTERNALS_HTML);
}

// This class receives javascript messages from the renderer.
// Note that the WebUI infrastructure runs on the UI thread, therefore all of
// this class's methods are expected to run on the UI thread.
class UkmMessageHandler : public WebUIMessageHandler {
 public:
  explicit UkmMessageHandler(base::WeakPtr<ukm::UkmService> ukm_service);

  UkmMessageHandler(const UkmMessageHandler&) = delete;
  UkmMessageHandler& operator=(const UkmMessageHandler&) = delete;

  ~UkmMessageHandler() override = default;

  // WebUIMessageHandler:
  void RegisterMessages() override;
  void OnJavascriptAllowed() override;
  void OnJavascriptDisallowed() override;

 private:
  void OnLogsCleared();
  void HandleRequestUkmData(const base::ListValue& args);

  base::WeakPtr<ukm::UkmService> ukm_service_;
  base::CallbackListSubscription logs_cleared_subscription_;
};

UkmMessageHandler::UkmMessageHandler(base::WeakPtr<ukm::UkmService> ukm_service)
    : ukm_service_(std::move(ukm_service)) {}

void UkmMessageHandler::OnJavascriptAllowed() {
  if (ukm_service_ && !logs_cleared_subscription_) {
    logs_cleared_subscription_ =
        ukm_service_->RegisterLogsClearedCallback(base::BindRepeating(
            &UkmMessageHandler::OnLogsCleared, base::Unretained(this)));
  }
}

void UkmMessageHandler::OnJavascriptDisallowed() {
  logs_cleared_subscription_ = {};
}

void UkmMessageHandler::OnLogsCleared() {
  if (IsJavascriptAllowed()) {
    FireWebUIListener("ukm-logs-cleared");
  }
}

void UkmMessageHandler::HandleRequestUkmData(const base::ListValue& args_list) {
  AllowJavascript();

  // Identifies the callback, used for when resolving.
  std::string callback_id;
  if (0u < args_list.size() && args_list[0].is_string())
    callback_id = args_list[0].GetString();

  base::Value ukm_debug_data =
      ukm::debug::UkmDebugDataExtractor::GetStructuredData(ukm_service_.get());

  ResolveJavascriptCallback(base::Value(callback_id),
                            std::move(ukm_debug_data));
}

void UkmMessageHandler::RegisterMessages() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M159);

  // We can use base::Unretained() here, as both the callback and this class are
  // owned by UkmInternalsUI.
  web_ui()->RegisterMessageCallback(
      "requestUkmData",
      base::BindRepeating(&UkmMessageHandler::HandleRequestUkmData,
                          base::Unretained(this)));
}

}  // namespace

bool UkmInternalsUIConfig::IsWebUIEnabled(BrowserContext* browser_context) {
  return browser_context && !browser_context->IsOffTheRecord();
}

// Changes to this class should be in sync with its iOS equivalent
// ios/chrome/browser/webui/ui_bundled/ukm_internals_ui.mm
UkmInternalsUI::UkmInternalsUI(WebUI* web_ui) : WebUIController(web_ui) {
  ukm::UkmService* ukm_service = GetContentClient()->browser()->GetUkmService();
  web_ui->AddMessageHandler(std::make_unique<UkmMessageHandler>(
      ukm_service ? ukm_service->GetWeakPtr() : nullptr));

  // Set up the chrome://ukm/ source.
  CreateAndAddUkmHTMLSource(web_ui->GetWebContents()->GetBrowserContext());
}

}  // namespace content
