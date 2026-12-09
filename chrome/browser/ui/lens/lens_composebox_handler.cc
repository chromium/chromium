// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/lens/lens_composebox_handler.h"

#include <map>
#include <memory>
#include <optional>
#include <string>

#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/lens/lens_composebox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"
#include "components/lens/lens_features.h"
#include "components/lens/lens_url_utils.h"
#include "components/lens/proto/server/lens_overlay_response.pb.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/browser/searchbox.mojom.h"
#include "components/search_engines/template_url.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/message.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "net/base/url_util.h"
#include "third_party/metrics_proto/omnibox_event.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/page_transition_types.h"
#include "ui/base/window_open_disposition_utils.h"
#include "ui/webui/resources/cr_components/composebox/composebox.mojom.h"
#include "url/gurl.h"

namespace {

class LensComposeboxOmniboxClient final : public ContextualOmniboxClient {
 public:
  LensComposeboxOmniboxClient(
      Profile* profile,
      content::WebContents* web_contents,
      lens::LensComposeboxController* lens_composebox_controller);

  ~LensComposeboxOmniboxClient() override;

  // OmniboxClient:
  metrics::OmniboxEventProto::PageClassification GetPageClassification(
      bool is_prefetch) const override;

  void OnAutocompleteAccept(
      const GURL& destination_url,
      TemplateURLRef::PostContent* post_content,
      ui::mojom::WindowOpenDisposition disposition,
      ui::PageTransition transition,
      omnibox::AutocompleteMatchType match_type,
      base::TimeTicks match_selection_timestamp,
      bool destination_url_entered_without_scheme,
      bool destination_url_entered_with_http_scheme,
      const std::u16string& text,
      const AutocompleteMatch& match,
      const AutocompleteMatch& alternative_nav_match) override;

  std::optional<lens::proto::LensOverlaySuggestInputs>
  GetLensOverlaySuggestInputs() const override;

 private:
  raw_ptr<lens::LensComposeboxController> lens_composebox_controller_;
};

LensComposeboxOmniboxClient::LensComposeboxOmniboxClient(
    Profile* profile,
    content::WebContents* web_contents,
    lens::LensComposeboxController* lens_composebox_controller)
    : ContextualOmniboxClient(profile, web_contents),
      lens_composebox_controller_(lens_composebox_controller) {}

LensComposeboxOmniboxClient::~LensComposeboxOmniboxClient() = default;

metrics::OmniboxEventProto::PageClassification
LensComposeboxOmniboxClient::GetPageClassification(bool is_prefetch) const {
  return metrics::OmniboxEventProto::LENS_SIDE_PANEL_COMPOSEBOX;
}

void LensComposeboxOmniboxClient::OnAutocompleteAccept(
    const GURL& destination_url,
    TemplateURLRef::PostContent* post_content,
    ui::mojom::WindowOpenDisposition disposition,
    ui::PageTransition transition,
    omnibox::AutocompleteMatchType match_type,
    base::TimeTicks match_selection_timestamp,
    bool destination_url_entered_without_scheme,
    bool destination_url_entered_with_http_scheme,
    const std::u16string& text,
    const AutocompleteMatch& match,
    const AutocompleteMatch& alternative_nav_match) {
  std::string query_text;
  net::GetValueForKeyInQuery(destination_url, "q", &query_text);
  std::map<std::string, std::string> additional_query_params =
      lens::GetParametersMapWithoutQuery(destination_url);

  /* TODO(crbug.com/465154864): Add `aep` param value in lens AIM queries. */
  lens_composebox_controller_->IssueComposeboxQuery(
      query_text, additional_query_params, /*is_voice_search=*/false);
}

std::optional<lens::proto::LensOverlaySuggestInputs>
LensComposeboxOmniboxClient::GetLensOverlaySuggestInputs() const {
  return lens_composebox_controller_->GetLensSuggestInputs();
}

}  // namespace

namespace lens {

LensComposeboxHandler::LensComposeboxHandler(
    lens::LensComposeboxController* parent_controller,
    Profile* profile,
    content::WebContents* web_contents,
    mojo::PendingReceiver<composebox::mojom::PageHandler> pending_handler,
    mojo::PendingReceiver<searchbox::mojom::PageHandler>
        pending_searchbox_handler,
    mojo::PendingRemote<searchbox::mojom::Page> pending_searchbox_page)
    : SearchboxHandler(std::move(pending_searchbox_handler),
                       std::move(pending_searchbox_page),
                       profile,
                       web_contents,
                       std::make_unique<LensComposeboxOmniboxClient>(
                           profile,
                           web_contents,
                           /*lens_composebox_controller=*/parent_controller),
                       lens::features::GetLensAimSuggestionTimeout()),
      lens_composebox_controller_(parent_controller),
      handler_(this, std::move(pending_handler)) {
  autocomplete_controller_observation_.Observe(autocomplete_controller());
}

LensComposeboxHandler::~LensComposeboxHandler() = default;

void LensComposeboxHandler::SubmitQuery(const std::string& query_text,
                                        uint8_t mouse_button,
                                        bool alt_key,
                                        bool ctrl_key,
                                        bool meta_key,
                                        bool shift_key,
                                        bool is_voice_search) {
  lens_composebox_controller_->IssueComposeboxQuery(
      query_text, /*additional_query_params=*/{}, is_voice_search);
}

void LensComposeboxHandler::FocusChanged(bool focused) {
  lens_composebox_controller_->OnFocusChanged(focused);
}

void LensComposeboxHandler::HandleLensButtonClick() {
  lens_composebox_controller_->ShowLensSelectionOverlay();
}

void LensComposeboxHandler::HandleFileUpload(bool is_image) {
  mojo::ReportBadMessage("File upload is not implemented in Lens");
}

void LensComposeboxHandler::StartPlatformVoiceRecognition() {
  mojo::ReportBadMessage("Voice recognition is not implemented in Lens");
}

void LensComposeboxHandler::OnContextMenuOpened() {
  // Ignore, intentionally unimplemented for Lens.
}

void LensComposeboxHandler::NavigateUrl(const GURL& url) {
  // Intentionally unimplemented for Lens, URL navigation is not yet
  // implemented in Lens.
  mojo::ReportBadMessage("URL navigation is not implemented in Lens");
}

void LensComposeboxHandler::CloseLensOverlayFromWebUI(
    composebox::mojom::LensOverlayDismissalSource dismissal_source) {
  mojo::ReportBadMessage(
      "CloseLensOverlayFromWebUI is not implemented in Lens");
}

void LensComposeboxHandler::SetSmartTabSharingActive(bool active) {
  // No-op for Lens composebox.
}

void LensComposeboxHandler::GetSmartTabSharingActive(
    GetSmartTabSharingActiveCallback callback) {
  // No-op for Lens composebox.
  std::move(callback).Run(false);
}

void LensComposeboxHandler::NotifyComposeboxQuerySubmittedWithContext() {
  // No-op for Lens composebox.
}

void LensComposeboxHandler::CanShowNextboxAnimation(
    CanShowNextboxAnimationCallback callback) {
  std::move(callback).Run(false);
}

void LensComposeboxHandler::RecordNextboxAnimationImpression(bool shown) {
  // No-op for Lens composebox.
}

void LensComposeboxHandler::SetPopupSelection(
    searchbox::mojom::OmniboxPopupSelectionPtr selection) {
  mojo::ReportBadMessage("Popup selection not supported in lens composebox");
}

void LensComposeboxHandler::OpenPopupSelection(
    uint32_t result_sequence_id,
    searchbox::mojom::OmniboxPopupSelectionPtr selection,
    searchbox::mojom::ActionModifiersPtr modifiers) {
  mojo::ReportBadMessage("Popup selection not supported in lens composebox");
}

void LensComposeboxHandler::OpenPopupSelectionWithDisposition(
    uint32_t result_sequence_id,
    searchbox::mojom::OmniboxPopupSelectionPtr selection,
    ui::mojom::WindowOpenDisposition disposition) {
  mojo::ReportBadMessage("Popup selection not supported in lens composebox");
}

void LensComposeboxHandler::DeleteAutocompleteMatch(uint8_t line,
                                                    const GURL& url) {
  mojo::ReportBadMessage("Delete autocomplete match not implemented in lens");
}

void LensComposeboxHandler::ExecuteAction(
    uint8_t line,
    uint8_t action_index,
    const GURL& url,
    base::TimeTicks match_selection_timestamp,
    uint8_t mouse_button,
    bool alt_key,
    bool ctrl_key,
    bool meta_key,
    bool shift_key) {
  mojo::ReportBadMessage("No actions in lens composebox");
}

void LensComposeboxHandler::OnThumbnailRemoved() {
  mojo::ReportBadMessage("No thumbnails in lens composebox input");
}

void LensComposeboxHandler::DeleteContext(
    const base::UnguessableToken& file_token,
    bool from_automatic_chip) {
  lens_composebox_controller_->DeleteContext(file_token);
}

void LensComposeboxHandler::ClearFiles(bool should_block_auto_suggested_tabs) {
  lens_composebox_controller_->ClearFiles();
}

}  // namespace lens
