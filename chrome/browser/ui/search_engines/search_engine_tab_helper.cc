// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/search_engines/search_engine_tab_helper.h"

#include <memory>
#include <utility>

#include "base/memory/self_deleting.h"
#include "base/threading/thread_checker.h"
#include "chrome/browser/favicon/favicon_utils.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/search_engines/template_url_fetcher_factory.h"
#include "chrome/browser/search_engines/template_url_service_factory.h"
#include "chrome/browser/ui/search_engines/edit_search_engine_controller.h"
#include "chrome/common/open_search_description_document_handler.mojom.h"
#include "chrome/common/url_constants.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_fetcher.h"
#include "components/search_engines/template_url_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/document_service.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/network/public/mojom/url_loader_factory.mojom.h"
#include "third_party/blink/public/mojom/loader/referrer.mojom.h"
#include "ui/base/page_transition_types.h"
#include "url/gurl.h"

using content::NavigationController;
using content::NavigationEntry;
using content::WebContents;

namespace {

// Returns true if the entry's transition type is FORM_SUBMIT.
bool IsFormSubmit(NavigationEntry* entry) {
  return ui::PageTransitionCoreTypeIs(entry->GetTransitionType(),
                                      ui::PAGE_TRANSITION_FORM_SUBMIT);
}

// Returns true if `rfh` is an active, non-error, outermost primary main frame.
bool IsEligiblePrimaryMainDocument(content::RenderFrameHost* rfh) {
  // Check `IsActive()` before `IsErrorDocument()`: `IsErrorDocument()` CHECKs
  // that the frame is not speculative (and DCHECKs that it is not
  // pending-commit).
  return rfh && rfh->IsActive() && rfh->IsInPrimaryMainFrame() &&
         !rfh->GetParentOrOuterDocumentOrEmbedder() && !rfh->IsErrorDocument();
}

}  // namespace

DEFINE_USER_DATA(SearchEngineTabHelper);

// Document-scoped receiver for `OpenSearchDescriptionDocumentHandler`. Because
// it inherits from `content::DocumentService`, it is automatically destroyed
// (closing the Mojo pipe) when the document's `RenderFrameHost` is deleted or
// commits a cross-document navigation.
class SearchEngineTabHelper::OpenSearchDescriptionDocumentHandlerImpl final
    : public content::DocumentService<
          chrome::mojom::OpenSearchDescriptionDocumentHandler> {
 public:
  OpenSearchDescriptionDocumentHandlerImpl(
      content::RenderFrameHost& render_frame_host,
      mojo::PendingReceiver<chrome::mojom::OpenSearchDescriptionDocumentHandler>
          receiver,
      base::SelfDeletingPassKey key)
      : DocumentService(render_frame_host, std::move(receiver), key) {}

  OpenSearchDescriptionDocumentHandlerImpl(
      const OpenSearchDescriptionDocumentHandlerImpl&) = delete;
  OpenSearchDescriptionDocumentHandlerImpl& operator=(
      const OpenSearchDescriptionDocumentHandlerImpl&) = delete;

 private:
  ~OpenSearchDescriptionDocumentHandlerImpl() override = default;

  // chrome::mojom::OpenSearchDescriptionDocumentHandler:
  void PageHasOpenSearchDescriptionDocument(const GURL& page_url,
                                            const GURL& osdd_url) override {
    DCHECK_CALLED_ON_VALID_THREAD(thread_checker_);
    // Look up the tab helper dynamically rather than caching it, as the tab
    // helper may be replaced (e.g., on discard) or destroyed during the
    // document's lifetime.
    auto* web_contents =
        content::WebContents::FromRenderFrameHost(&render_frame_host());
    if (!web_contents) {
      return;
    }
    tabs::TabInterface* const tab =
        tabs::TabInterface::MaybeGetFromContents(web_contents);
    auto* tab_helper = tab ? SearchEngineTabHelper::From(tab) : nullptr;
    if (!tab_helper) {
      return;
    }
    tab_helper->OnPageHasOpenSearchDescriptionDocument(render_frame_host(),
                                                       page_url, osdd_url);
  }
};

// static
void SearchEngineTabHelper::BindOpenSearchDescriptionDocumentHandler(
    content::RenderFrameHost* rfh,
    mojo::PendingReceiver<chrome::mojom::OpenSearchDescriptionDocumentHandler>
        receiver) {
  // Silently drop ineligible frames rather than calling `ReportBadMessage()`:
  // non-associated `BrowserInterfaceBroker` requests can legitimately race with
  // navigations into BFCache/pending-deletion, GuestView frames can request
  // this interface, and deferred prerender binders execute in `GrantAll()`
  // where `mojo::ReportBadMessage()` is unsafe.
  if (!IsEligiblePrimaryMainDocument(rfh) || !receiver.is_valid()) {
    return;
  }

  auto* web_contents = content::WebContents::FromRenderFrameHost(rfh);
  if (!web_contents || rfh != web_contents->GetPrimaryMainFrame()) {
    return;
  }
  tabs::TabInterface* const tab =
      tabs::TabInterface::MaybeGetFromContents(web_contents);
  if (!tab || !SearchEngineTabHelper::From(tab)) {
    return;
  }

  base::MakeSelfDeleting<OpenSearchDescriptionDocumentHandlerImpl>(
      *rfh, std::move(receiver));
}

SearchEngineTabHelper::~SearchEngineTabHelper() = default;

// static
SearchEngineTabHelper* SearchEngineTabHelper::From(tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

void SearchEngineTabHelper::DidFinishNavigation(
    content::NavigationHandle* handle) {
  GenerateKeywordIfNecessary(handle);
}

void SearchEngineTabHelper::WebContentsDestroyed() {
  favicon_driver_observation_.Reset();
}

std::u16string SearchEngineTabHelper::GenerateKeywordFromNavigationEntry(
    NavigationEntry* entry) {
  // Don't autogenerate keywords for pages that are the result of form
  // submissions.
  if (IsFormSubmit(entry)) {
    return std::u16string();
  }

  // We want to use the user typed URL if available since that represents what
  // the user typed to get here, and fall back on the regular URL if not.
  GURL url = entry->GetUserTypedURL();
  if (!url.is_valid()) {
    url = entry->GetURL();
    if (!url.is_valid()) {
      return std::u16string();
    }
  }

  // Don't autogenerate keywords for referrers that
  // a) are anything other than HTTP/HTTPS or
  // b) have a path.
  //
  // If we relax the path constraint, we need to be sure to sanitize the path
  // elements and update AutocompletePopup to look for keywords using the path.
  // See http://b/issue?id=863583.
  if (!(url.SchemeIs(url::kHttpScheme) || url.SchemeIs(url::kHttpsScheme)) ||
      (url.GetPath().length() > 1)) {
    return std::u16string();
  }

  return TemplateURL::GenerateKeyword(url);
}

SearchEngineTabHelper::SearchEngineTabHelper(tabs::TabInterface& tab,
                                             WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {
  CHECK(web_contents, base::NotFatalUntil::M162);

  favicon::CreateContentFaviconDriverForWebContents(web_contents);
  favicon_driver_observation_.Observe(
      favicon::ContentFaviconDriver::FromWebContents(web_contents));
}

void SearchEngineTabHelper::OnPageHasOpenSearchDescriptionDocument(
    content::RenderFrameHost& rfh,
    const GURL& page_url,
    const GURL& osdd_url) {
  // Checks to see if we should generate a keyword based on the OSDD, and if
  // necessary uses TemplateURLFetcher to download the OSDD and create a
  // keyword.

  // Re-validate at dispatch time: `DocumentService` instances survive
  // transitions into the back-forward cache and pending deletion, and
  // non-associated messages can legitimately race with navigations.
  if (!web_contents() || !IsEligiblePrimaryMainDocument(&rfh) ||
      &rfh != web_contents()->GetPrimaryMainFrame()) {
    return;
  }

  // Make sure that the page is the current page and other basic checks.
  // When |page_url| has file: scheme, this method doesn't work because of
  // http://b/issue?id=863583. For that reason, this doesn't check and allow
  // urls referring to osdd urls with same schemes.
  if (!osdd_url.is_valid() || !osdd_url.SchemeIsHTTPOrHTTPS()) {
    return;
  }

  // `page_url` is renderer-supplied and only filters stale notifications across
  // same-document navigations or virtual URL mismatches; sender document
  // identity is enforced by `DocumentService` and the `rfh` checks above.
  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  if (page_url != web_contents()->GetLastCommittedURL() ||
      !TemplateURLFetcherFactory::GetForProfile(profile) ||
      profile->IsOffTheRecord()) {
    return;
  }

  // If the current page is a form submit, find the last page that was not a
  // form submit and use its url to generate the keyword from.
  NavigationController& controller = web_contents()->GetController();
  NavigationEntry* entry = controller.GetLastCommittedEntry();
  for (int index = controller.GetLastCommittedEntryIndex();
       (index > 0) && entry && IsFormSubmit(entry);
       entry = controller.GetEntryAtIndex(index)) {
    --index;
  }
  if (!entry || IsFormSubmit(entry)) {
    return;
  }

  // Autogenerate a keyword for the autodetected case; in the other cases we'll
  // generate a keyword later after fetching the OSDD.
  std::u16string keyword = GenerateKeywordFromNavigationEntry(entry);
  if (keyword.empty()) {
    return;
  }

  mojo::Remote<network::mojom::URLLoaderFactory> url_loader_factory;
  rfh.CreateNetworkServiceDefaultFactory(
      url_loader_factory.BindNewPipeAndPassReceiver());

  // Download the OpenSearch description document. If this is successful, a
  // new keyword will be created when done.
  TemplateURLFetcherFactory::GetForProfile(profile)->ScheduleDownload(
      keyword, osdd_url, entry->GetFavicon().url, rfh.GetLastCommittedOrigin(),
      url_loader_factory.get(), rfh.GetRoutingID(),
      content::GlobalRequestID::MakeBrowserInitiated().request_id);
}

void SearchEngineTabHelper::OnFaviconUpdated(
    favicon::FaviconDriver* driver,
    NotificationIconType notification_icon_type,
    const GURL& icon_url,
    bool icon_url_changed,
    const gfx::Image& image) {
  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  TemplateURLService* url_service =
      TemplateURLServiceFactory::GetForProfile(profile);
  if (url_service && url_service->loaded()) {
    url_service->UpdateProviderFavicons(driver->GetActiveURL(), icon_url);
  }
}

void SearchEngineTabHelper::GenerateKeywordIfNecessary(
    content::NavigationHandle* handle) {
  if (!handle->IsInPrimaryMainFrame() ||
      !handle->GetSearchableFormURL().is_valid()) {
    return;
  }

  Profile* profile =
      Profile::FromBrowserContext(web_contents()->GetBrowserContext());
  if (profile->IsOffTheRecord()) {
    return;
  }

  NavigationController& controller = web_contents()->GetController();
  int last_index = controller.GetLastCommittedEntryIndex();
  // When there was no previous page, the last index will be 0. This is
  // normally due to a form submit that opened in a new tab.
  // TODO(brettw) bug 916126: we should support keywords when form submits
  //              happen in new tabs.
  if (last_index <= 0) {
    return;
  }

  std::u16string keyword(GenerateKeywordFromNavigationEntry(
      controller.GetEntryAtIndex(last_index - 1)));
  if (keyword.empty()) {
    return;
  }

  TemplateURLService* url_service =
      TemplateURLServiceFactory::GetForProfile(profile);
  if (!url_service) {
    return;
  }

  if (!url_service->loaded()) {
    url_service->Load();
    return;
  }

  GURL url = handle->GetSearchableFormURL();
  if (!url_service->CanAddAutogeneratedKeyword(keyword, url)) {
    return;
  }

  TemplateURLData data;
  data.SetShortName(keyword);
  data.SetKeyword(keyword);
  data.SetURL(url.spec());
  CHECK(controller.GetLastCommittedEntry(), base::NotFatalUntil::M162);
  const GURL& current_favicon =
      controller.GetLastCommittedEntry()->GetFavicon().url;
  // If the favicon url isn't a valid HTTP(S) url, either there isn't a usable
  // favicon or the favicon url wasn't obtained before the load started. This
  // assumes the latter.
  // TODO(sky): Need a way to set the favicon that doesn't involve generating
  // its url.
  if (current_favicon.is_valid() && current_favicon.SchemeIsHTTPOrHTTPS()) {
    data.favicon_url = current_favicon;
  } else if (handle->GetReferrer().url.is_valid() &&
             handle->GetReferrer().url.SchemeIsHTTPOrHTTPS()) {
    data.favicon_url =
        TemplateURL::GenerateFaviconURL(handle->GetReferrer().url);
  }
  data.safe_for_autoreplace = true;
  data.input_encodings.push_back(handle->GetSearchableFormEncoding());

  // This Add() call may displace the previously auto-generated TemplateURL.
  // But it will never displace the Default Search Engine, nor will it displace
  // any OpenSearch document derived engines, which outrank this one.
  url_service->Add(std::make_unique<TemplateURL>(data));
}
