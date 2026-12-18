// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/searchbox/realbox_handler.h"

#include <memory>
#include <optional>
#include <utility>

#include "base/functional/callback.h"
#include "build/build_config.h"
#include "chrome/browser/contextual_tasks/search_journey_tracker.h"
#include "chrome/browser/contextual_tasks/search_journey_tracker_factory.h"
#include "chrome/browser/page_load_metrics/chrome_navigation_initiator.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/omnibox/omnibox_controller.h"
#include "chrome/browser/ui/omnibox/omnibox_edit_model.h"
#include "chrome/browser/ui/omnibox/omnibox_pedal_implementations.h"
#include "chrome/browser/ui/omnibox/omnibox_view.h"
#include "chrome/browser/ui/webui/cr_components/searchbox/contextual_searchbox_handler.h"
#include "components/lens/lens_features.h"
#include "components/navigation_metrics/navigation_metrics.h"
#include "components/omnibox/browser/autocomplete_classifier.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_controller_emitter.h"
#include "components/omnibox/browser/autocomplete_match.h"
#include "components/omnibox/browser/omnibox_client.h"
#include "components/omnibox/browser/omnibox_event_global_tracker.h"
#include "components/omnibox/browser/omnibox_log.h"
#include "components/omnibox/browser/omnibox_prefs.h"
#include "components/omnibox/browser/search_suggestion_parser.h"
#include "components/omnibox/browser/vector_icons.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/page_load_metrics/browser/navigation_initiator.h"
#include "components/profile_metrics/browser_profile_type.h"
#include "components/search_engines/template_url_service.h"
#include "components/strings/grit/components_strings.h"
#include "net/cookies/cookie_util.h"
#include "third_party/metrics_proto/omnibox_focus_type.pb.h"
#include "third_party/omnibox_proto/types.pb.h"
#include "ui/base/mojom/window_open_disposition.mojom-shared.h"
#include "ui/base/ui_base_features.h"
#include "ui/base/webui/resource_path.h"
#include "ui/base/window_open_disposition_utils.h"

#if !BUILDFLAG(IS_ANDROID)
#include "base/functional/bind.h"
#include "chrome/browser/ui/bookmarks/bookmark_stats.h"
#include "chrome/browser/ui/tabs/search_cuj_controller.h"
#endif  // !BUILDFLAG(IS_ANDROID)

namespace {

class RealboxOmniboxClient final : public ContextualOmniboxClient {
 public:
  RealboxOmniboxClient(Profile* profile, content::WebContents* web_contents);
  ~RealboxOmniboxClient() override;

  // OmniboxClient:
  metrics::OmniboxEventProto::PageClassification GetPageClassification(
      bool is_prefetch) const override;
  void OnBookmarkLaunched() override;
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

 private:
  // SearchboxOmniboxClient:
  std::optional<page_load_metrics::NavigationInitiator> GetNavigationInitiator()
      const override;
  base::OnceCallback<void(content::NavigationHandle&)>
  GetAutocompleteAcceptNavigationCallback(
      ui::mojom::WindowOpenDisposition disposition,
      omnibox::AutocompleteMatchType match_type) const override;
};

RealboxOmniboxClient::RealboxOmniboxClient(Profile* profile,
                                           content::WebContents* web_contents)
    : ContextualOmniboxClient(profile, web_contents) {}

RealboxOmniboxClient::~RealboxOmniboxClient() = default;

metrics::OmniboxEventProto::PageClassification
RealboxOmniboxClient::GetPageClassification(bool is_prefetch) const {
  return metrics::OmniboxEventProto::NTP_REALBOX;
}

void RealboxOmniboxClient::OnBookmarkLaunched() {
#if !BUILDFLAG(IS_ANDROID)
  RecordBookmarkLaunch(BookmarkLaunchLocation::kOmnibox,
                       profile_metrics::GetBrowserProfileType(profile_));
#endif  // !BUILDFLAG(IS_ANDROID)
}

void RealboxOmniboxClient::OnAutocompleteAccept(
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
  // Tells Search when the query matches text the user recently copied, so it
  // can slice metrics by it.
  GURL url = destination_url;
  if (contextual_tasks::SearchJourneyTracker* tracker =
          contextual_tasks::SearchJourneyTrackerFactory::GetForProfile(
              profile_)) {
    url = tracker->MaybeAppendCopyMatchParam(destination_url);
  }
  ContextualOmniboxClient::OnAutocompleteAccept(
      url, post_content, disposition, transition, match_type,
      match_selection_timestamp, destination_url_entered_without_scheme,
      destination_url_entered_with_http_scheme, text, match,
      alternative_nav_match);
}

std::optional<page_load_metrics::NavigationInitiator>
RealboxOmniboxClient::GetNavigationInitiator() const {
  return chrome_navigation_initiator::kNewTabPageRealbox;
}

base::OnceCallback<void(content::NavigationHandle&)>
RealboxOmniboxClient::GetAutocompleteAcceptNavigationCallback(
    ui::mojom::WindowOpenDisposition disposition,
    omnibox::AutocompleteMatchType match_type) const {
#if !BUILDFLAG(IS_ANDROID)
  if (AutocompleteMatch::IsSearchType(match_type) &&
      SearchCujController::IsForegroundDisposition(disposition)) {
    return base::BindOnce([](content::NavigationHandle& navigation_handle) {
      SearchCujController::MaybeStartSearch(
          SearchCujController::EntryPoint::kNtpSearchbox, &navigation_handle);
    });
  }
#endif  // !BUILDFLAG(IS_ANDROID)
  return {};
}

}  // namespace

RealboxHandler::RealboxHandler(
    mojo::PendingReceiver<searchbox::mojom::PageHandler> pending_page_handler,
    mojo::PendingRemote<searchbox::mojom::Page> pending_page,
    Profile* profile,
    content::WebContents* web_contents,
    GetSessionHandleCallback get_session_callback)
    : ContextualSearchboxHandler(
          std::move(pending_page_handler),
          std::move(pending_page),
          profile,
          web_contents,
          std::make_unique<RealboxOmniboxClient>(profile, web_contents),
          std::move(get_session_callback)) {
  // Set the callback for getting suggest inputs from the session.
  // The session is owned by WebUI controller and accessed via callback.
  // It is safe to use Unretained because omnibox client is owned by `this`.
  static_cast<ContextualOmniboxClient*>(client())->SetSuggestInputsCallback(
      base::BindRepeating(&RealboxHandler::GetSuggestInputs,
                          base::Unretained(this)));
  autocomplete_controller_observation_.Observe(autocomplete_controller());
}

std::string RealboxHandler::AutocompleteIconToResourceName(
    const gfx::VectorIcon& icon) const {
  // The default icon for contextual suggestions is the subdirectory arrow right
  // icon. For the Lens composebox and realbox, we want to stay consistent with
  // the search spark loupe instead.
  if (icon.name == (features::IsRoundedIconsEnabled()
                        ? omnibox::kSubdirectoryArrowRightIcon.name
                        : omnibox::kSubdirectoryArrowRightOldIcon.name)) {
    return searchbox_internal::kSearchSparkIconResourceName;
  }

  return SearchboxHandler::AutocompleteIconToResourceName(icon);
}

RealboxHandler::~RealboxHandler() = default;
