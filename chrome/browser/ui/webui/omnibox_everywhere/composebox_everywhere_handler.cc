// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/omnibox_everywhere/composebox_everywhere_handler.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/feature_list.h"
#include "base/task/single_thread_task_runner.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/profile_browser_collection.h"
#include "chrome/browser/ui/omnibox/omnibox_context_menu_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service.h"
#include "chrome/browser/ui/omnibox/omnibox_everywhere_service_factory.h"
#include "chrome/browser/ui/omnibox/omnibox_next_features.h"
#include "chrome/browser/ui/webui/omnibox_everywhere/omnibox_everywhere_ui.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "components/contextual_search/contextual_search_session_handle.h"
#include "components/page_load_metrics/browser/navigation_initiator.h"
#include "content/public/browser/web_contents.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"

namespace {

class ComposeboxEverywhereClient final : public ComposeboxOmniboxClient {
 public:
  ComposeboxEverywhereClient(Profile* profile,
                             content::WebContents* web_contents,
                             ComposeboxEverywhereHandler* composebox_handler)
      : ComposeboxOmniboxClient(profile, web_contents, composebox_handler) {}

  ~ComposeboxEverywhereClient() override = default;

  metrics::OmniboxEventProto::PageClassification GetPageClassification(
      bool is_prefetch) const override {
    return metrics::OmniboxEventProto::COMPOSEBOX_EVERYWHERE;
  }

  // Override ComposeboxOmniboxClient so Omnibox Everywhere does not inherit
  // the NTP initiator; Omnibox Everywhere opens navigations through
  // OmniboxEverywhereService.
  std::optional<page_load_metrics::NavigationInitiator> GetNavigationInitiator()
      const override {
    return std::nullopt;
  }
};

}  // namespace

ComposeboxEverywhereHandler::ComposeboxEverywhereHandler(
    mojo::PendingReceiver<composebox::mojom::PageHandler> pending_handler,
    mojo::PendingReceiver<searchbox::mojom::PageHandler>
        pending_searchbox_handler,
    mojo::PendingRemote<searchbox::mojom::Page> pending_searchbox_page,
    Profile* profile,
    content::WebContents* web_contents,
    GetSessionHandleCallback get_session_callback,
    ClearSessionHandleCallback clear_session_callback,
    ContextualSearchboxScreenshareController::Delegate* screenshare_delegate)
    : ComposeboxHandler(
          std::move(pending_handler),
          std::move(pending_searchbox_handler),
          std::move(pending_searchbox_page),
          profile,
          web_contents,
          std::make_unique<ComposeboxEverywhereClient>(profile,
                                                       web_contents,
                                                       this),
          std::move(get_session_callback),
          std::move(clear_session_callback),
          screenshare_delegate),
      service_(OmniboxEverywhereServiceFactory::GetForProfile(profile)) {}

ComposeboxEverywhereHandler::~ComposeboxEverywhereHandler() = default;

void ComposeboxEverywhereHandler::OnDriveUploadClicked(
    OnDriveUploadClickedCallback callback) {
  // Notify the service that the Google Drive picker is being opened so it can
  // suppress auto-dismissal of the standalone Omnibox Everywhere widget.
  if (service_) {
    service_->OnDrivePickerOpened();
  }

  // Since the Omnibox Everywhere widget is a standalone popup without a native
  // embedding browser window, we must dynamically associate the WebContents
  // with the latest active browser window interface. Doing this on each click
  // ensures that even if the previously associated browser tab/window was
  // closed, the flow can still resolve a valid BrowserWindowInterface and
  // successfully reopen the modal picker dialog. If no active browser window
  // exists (e.g. Chrome is running in the background), we pass nullptr and
  // let the DrivePickerHostController handle the top-level dialog.
  ProfileBrowserCollection* profile_collection =
      ProfileBrowserCollection::GetForProfile(profile_);
  CHECK(profile_collection);
  BrowserWindowInterface* active_bwi =
      profile_collection->GetLastActiveBrowser();
  webui::SetBrowserWindowInterface(web_contents_, active_bwi);

  ComposeboxHandler::OnDriveUploadClicked(std::move(callback));
}

void ComposeboxEverywhereHandler::StartScreenshare(
    bool prefer_entire_screen,
    StartScreenshareCallback callback) {
  if (auto* omnibox_everywhere_ui =
          OmniboxContextMenuController::GetOmniboxEverywhereUI(web_contents_)) {
    omnibox_everywhere_ui->ExecuteScreenshotOption(
        prefer_entire_screen ? OmniboxEverywhereUI::kScreenshotEntireScreen
                             : OmniboxEverywhereUI::kScreenshotWindow,
        screenshare_controller_ ? screenshare_controller_->GetWeakPtr()
                                : nullptr);
  }
  std::move(callback).Run(std::nullopt);
}

void ComposeboxEverywhereHandler::CaptureRegionScreenshot(
    CaptureRegionScreenshotCallback callback) {
  if (auto* omnibox_everywhere_ui =
          OmniboxContextMenuController::GetOmniboxEverywhereUI(web_contents_)) {
    omnibox_everywhere_ui->ExecuteScreenshotOption(
        OmniboxEverywhereUI::kScreenshotRegion,
        screenshare_controller_ ? screenshare_controller_->GetWeakPtr()
                                : nullptr);
  }
  std::move(callback).Run(std::nullopt);
}

void ComposeboxEverywhereHandler::CleanupDrivePicker() {
  ComposeboxHandler::CleanupDrivePicker();
  // Notify the service that the Drive picker has closed (either via success,
  // cancel, or error) so that the widget can regain focus and restore standard
  // auto-dismissal.
  if (service_) {
    service_->OnDrivePickerClosed();
  }
}

void ComposeboxEverywhereHandler::AddFileContextToPage(
    const base::UnguessableToken& token,
    searchbox::mojom::SelectedFileInfoPtr file_info) {
  AddScreenshotContextToken(token);
  ComposeboxHandler::AddFileContextToPage(token, std::move(file_info));
}

void ComposeboxEverywhereHandler::AddScreenshotContextToken(
    const base::UnguessableToken& token) {
  screenshot_context_tokens_.insert(token);
}

void ComposeboxEverywhereHandler::ClearScreenshotContextTokens() {
  screenshot_context_tokens_.clear();
}

void ComposeboxEverywhereHandler::ProcessContextAndOpenUrl(
    GURL url,
    const ui::mojom::WindowOpenDisposition disposition) {
  const ui::mojom::WindowOpenDisposition effective_disposition =
      ShouldOpenInNewWindow(disposition)
          ? ui::mojom::WindowOpenDisposition::kNewWindow
          : disposition;
  ComposeboxHandler::ProcessContextAndOpenUrl(std::move(url),
                                              effective_disposition);
}

void ComposeboxEverywhereHandler::OpenUrl(
    GURL url,
    const ui::mojom::WindowOpenDisposition disposition,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  if (!service_) {
    return;
  }
  if (ShouldOpenInNewWindow(disposition)) {
    service_->OpenUrlInNewWindow(url, ui::PAGE_TRANSITION_GENERATED,
                                 /*extra_headers=*/"",
                                 std::move(navigation_handle_callback));
    return;
  }
  service_->OpenUrl(url, disposition, ui::PAGE_TRANSITION_GENERATED,
                    /*extra_headers=*/"",
                    std::move(navigation_handle_callback));
}

void ComposeboxEverywhereHandler::OnEscapePressed() {
  if (service_) {
    base::SingleThreadTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&OmniboxEverywhereService::HidePopup,
                                  base::Unretained(service_)));
  }
}

bool ComposeboxEverywhereHandler::ShouldOpenInNewWindow(
    ui::mojom::WindowOpenDisposition disposition) {
  if (!OmniboxEverywhereService::CanOpenInNewWindow(disposition)) {
    return false;
  }
  if (OmniboxEverywhereService::ShouldOpenQueryInNewWindow(disposition)) {
    return true;
  }
  if (!base::FeatureList::IsEnabled(
          omnibox::kOmniboxEverywhereScreenshotNewWindow)) {
    return false;
  }
  const auto* session_handle = GetContextualSessionHandle();
  if (!session_handle) {
    return false;
  }
  auto is_screenshot_token = [this](const base::UnguessableToken& token) {
    return screenshot_context_tokens_.contains(token);
  };
  return std::ranges::any_of(session_handle->GetSubmittedContextTokens(),
                             is_screenshot_token) ||
         std::ranges::any_of(session_handle->GetUploadedContextTokens(),
                             is_screenshot_token);
}
