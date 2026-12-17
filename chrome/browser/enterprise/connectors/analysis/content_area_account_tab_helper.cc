// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/enterprise/connectors/analysis/content_area_account_tab_helper.h"

#include <string_view>
#include <utility>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/strings/string_util.h"
#include "components/enterprise/connectors/core/content_area_user_provider.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "services/service_manager/public/cpp/interface_provider.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom.h"
#include "third_party/re2/src/re2/re2.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace enterprise_connectors {

namespace {

// Returns whether `text` is a valid e-mail address as defined by WHATWG for
// <input type="email"> (HTML, 4.10.5.1.5 "E-mail state"). This is the pattern
// `autofill::IsValidEmailAddress()` uses, repeated here to avoid depending on
// //components/autofill for it.
bool IsValidEmailAddress(std::string_view text) {
  // Compiled once and reused, because tags are validated on every page load.
  static const base::NoDestructor<re2::RE2> email_regex(
      "^[a-zA-Z0-9.!#$%&'*+/=?^_`{|}~-]+@[a-zA-Z0-9-]+(?:\\.[a-zA-Z0-9-]+)*$");
  return re2::RE2::FullMatch(text, *email_regex);
}

// `content` must already be trimmed.
ContentAreaAccountTabHelper::TagResult ValidateTagContent(
    std::string_view content) {
  using TagStatus = ContentAreaAccountTabHelper::TagStatus;
  if (content.empty()) {
    return {TagStatus::kEmpty};
  }
  if (content.size() > ContentAreaAccountTabHelper::kMaxEmailLength) {
    return {TagStatus::kTooLong};
  }
  if (!IsValidEmailAddress(content)) {
    return {TagStatus::kNotAnEmail};
  }
  return {TagStatus::kValid, std::string(content)};
}

}  // namespace

// static
ContentAreaAccountTabHelper::TagResult ContentAreaAccountTabHelper::ParseTag(
    const std::vector<blink::mojom::MetaTagPtr>& meta_tags) {
  std::optional<std::string_view> content;
  for (const auto& tag : meta_tags) {
    if (tag->name != kMetaTagName) {
      continue;
    }
    // Tags that differ only in surrounding whitespace name the same account.
    std::string_view tag_content =
        base::TrimWhitespaceASCII(tag->content, base::TRIM_ALL);
    if (content && *content != tag_content) {
      return {};
    }
    content = tag_content;
  }

  if (!content) {
    return {};
  }
  return ValidateTagContent(*content);
}

DEFINE_USER_DATA(ContentAreaAccountTabHelper);

// static
ContentAreaAccountTabHelper* ContentAreaAccountTabHelper::From(
    tabs::TabInterface* tab) {
  return tab ? Get(tab->GetUnownedUserDataHost()) : nullptr;
}

// static
ContentAreaAccountTabHelper* ContentAreaAccountTabHelper::FromWebContents(
    content::WebContents* web_contents) {
  // Content analysis also runs for contents that aren't tabs, which have no
  // helper.
  return web_contents
             ? From(tabs::TabInterface::MaybeGetFromContents(web_contents))
             : nullptr;
}

ContentAreaAccountTabHelper::ContentAreaAccountTabHelper(
    tabs::TabInterface& tab,
    content::WebContents* web_contents)
    : content::WebContentsObserver(web_contents),
      scoped_unowned_user_data_(tab.GetUnownedUserDataHost(), *this) {
  ObservePrimaryMainDocument();
}

ContentAreaAccountTabHelper::~ContentAreaAccountTabHelper() = default;

const ContentAreaAccountTabHelper::TagResult&
ContentAreaAccountTabHelper::ReadTag() const {
  return tag_;
}

std::optional<std::string> ContentAreaAccountTabHelper::GetActiveAccountEmail()
    const {
  if (tag_.status != TagStatus::kValid) {
    return std::nullopt;
  }
  return tag_.email;
}

void ContentAreaAccountTabHelper::PrimaryPageChanged(content::Page& page) {
  ObservePrimaryMainDocument();
}

void ContentAreaAccountTabHelper::OnMetaTagsChanged(
    std::vector<blink::mojom::MetaTagPtr> meta_tags) {
  tag_ = ParseTag(meta_tags);
}

void ContentAreaAccountTabHelper::ObservePrimaryMainDocument() {
  // Resetting the receiver also drops reports of the previous document that
  // haven't been delivered yet.
  receiver_.reset();
  tag_ = {};

  content::RenderFrameHost* main_frame = web_contents()->GetPrimaryMainFrame();
  const GURL& url = main_frame->GetLastCommittedURL();
  // An error page shown for a google.com URL isn't a page of that site, so it
  // has no account to report.
  if (!url.SchemeIs(url::kHttpsScheme) || !CanRetrieveActiveUser(url) ||
      main_frame->IsErrorDocument() || !main_frame->IsRenderFrameLive()) {
    return;
  }

  // The renderer reports the tag once the document has been parsed, or right
  // away if it already has been, as for a page restored from the back/forward
  // cache, and again after every change to the tag. The observer stays
  // registered for the lifetime of the document, so the registry remote isn't
  // kept.
  mojo::Remote<blink::mojom::FrameMetadataObserverRegistry> registry;
  main_frame->GetRemoteInterfaces()->GetInterface(
      registry.BindNewPipeAndPassReceiver());
  registry->AddMetaTagsObserver({std::string(kMetaTagName)},
                                receiver_.BindNewPipeAndPassRemote());
  receiver_.set_disconnect_handler(
      base::BindOnce(&ContentAreaAccountTabHelper::OnObserverDisconnected,
                     base::Unretained(this)));
}

void ContentAreaAccountTabHelper::OnObserverDisconnected() {
  receiver_.reset();
  tag_ = {};
}

}  // namespace enterprise_connectors
