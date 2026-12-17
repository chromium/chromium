// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_AREA_ACCOUNT_TAB_HELPER_H_
#define CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_AREA_ACCOUNT_TAB_HELPER_H_

#include <stddef.h>

#include <optional>
#include <string>
#include <vector>

#include "content/public/browser/web_contents_observer.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "third_party/blink/public/mojom/content_extraction/ai_page_content_metadata.mojom-forward.h"
#include "third_party/blink/public/mojom/content_extraction/frame_metadata_observer_registry.mojom.h"
#include "ui/base/unowned_user_data/scoped_unowned_user_data.h"

namespace content {
class WebContents;
}  // namespace content

namespace tabs {
class TabInterface;
}  // namespace tabs

namespace enterprise_connectors {

// Answers "which Google account is active in this tab right now?" from the
// `og-profile-acct` meta tag that Google web pages publish in <head>:
//
//   <meta name="og-profile-acct" content="user@example.com">
//
// While the tab shows an https google.com page that passes
// `CanRetrieveActiveUser()`, the helper asks the renderer of the primary main
// document to report that tag, now and whenever it changes, and keeps the
// latest report. Only the primary main document is observed, so tags of
// subframes are never seen. On any other page the helper observes nothing.
//
// The report belongs to one document. It is dropped as soon as the tab shows
// another page, so a new page never inherits the account of the previous one,
// and it is kept across same-document navigations.
//
// This class only checks the format of the tag. Callers must still check that
// the returned email belongs to an account that is signed in on the web before
// using it.
//
// Owned by the `TabFeatures` of a tab while `kEnterpriseActiveAccountMetaTag`
// is enabled, and created again when the contents of the tab are discarded.
class ContentAreaAccountTabHelper : public content::WebContentsObserver,
                                    public blink::mojom::MetaTagsObserver {
 public:
  DECLARE_USER_DATA(ContentAreaAccountTabHelper);

  // Returns the helper of `tab`, or null if `tab` is null or has no helper.
  static ContentAreaAccountTabHelper* From(tabs::TabInterface* tab);

  // Returns the helper of the tab that `web_contents` is the contents of, or
  // null if `web_contents` isn't the contents of a tab or the tab has no
  // helper.
  static ContentAreaAccountTabHelper* FromWebContents(
      content::WebContents* web_contents);

  // Name of the meta tag holding the email of the page's active account.
  static constexpr char kMetaTagName[] = "og-profile-acct";

  // Maximum accepted length of the tag's content, which is the maximum length
  // of an email address.
  static constexpr size_t kMaxEmailLength = 254;

  // The outcome of reading the tag. The values that describe a malformed tag
  // (`kEmpty`, `kTooLong`, `kNotAnEmail`) exist so that the consumer of the
  // helper can record why a tag was rejected, in
  // Enterprise.ContentAnalysis.ContentAreaAccount.InvalidTagReason, which
  // shows a producer changing the format of the tag.
  enum class TagStatus {
    // The tag holds a well-formed email.
    kValid,
    // There is nothing to read: the page isn't observed, it hasn't reported
    // its tags yet, or it has no usable tag.
    kMissing,
    // The tag is present but its content is empty or only whitespace.
    kEmpty,
    // The tag's content is longer than `kMaxEmailLength`.
    kTooLong,
    // The tag's content isn't a well-formed email address.
    kNotAnEmail,
  };

  struct TagResult {
    TagStatus status = TagStatus::kMissing;
    // Only set when `status` is `kValid`.
    std::string email;
  };

  // Extracts the account tag from the meta tags reported by a document. Tags
  // with other names are ignored. Surrounding whitespace is ignored. If the
  // document has several account tags that disagree, the result is `kMissing`.
  static TagResult ParseTag(
      const std::vector<blink::mojom::MetaTagPtr>& meta_tags);

  // `web_contents` is the contents of `tab` to observe.
  ContentAreaAccountTabHelper(tabs::TabInterface& tab,
                              content::WebContents* web_contents);
  ContentAreaAccountTabHelper(const ContentAreaAccountTabHelper&) = delete;
  ContentAreaAccountTabHelper& operator=(const ContentAreaAccountTabHelper&) =
      delete;
  ~ContentAreaAccountTabHelper() override;

  // Returns the tag last reported by the page currently shown in the tab.
  const TagResult& ReadTag() const;

  // Returns the email in the tag of the page currently shown in the tab, or
  // `std::nullopt` if `ReadTag()` doesn't return `kValid`.
  std::optional<std::string> GetActiveAccountEmail() const;

  bool is_observing_for_testing() const { return receiver_.is_bound(); }

 private:
  // content::WebContentsObserver:
  //
  // Called for every change of the primary page: a navigation to a new
  // document, a page restored from the back/forward cache and an activated
  // prerendered page.
  void PrimaryPageChanged(content::Page& page) override;

  // blink::mojom::MetaTagsObserver:
  void OnMetaTagsChanged(
      std::vector<blink::mojom::MetaTagPtr> meta_tags) override;

  // Forgets the previous document and, if the primary main document can
  // publish the tag, asks its renderer to report it.
  void ObservePrimaryMainDocument();

  // Called when the renderer of the observed document goes away.
  void OnObserverDisconnected();

  // Connects this object to the renderer of the observed document. Not bound
  // while no document is observed.
  mojo::Receiver<blink::mojom::MetaTagsObserver> receiver_{this};

  // The tag last reported by the observed document. `kMissing` until its first
  // report arrives.
  TagResult tag_;

  // Makes this object reachable from the tab with `From()`.
  ui::ScopedUnownedUserData<ContentAreaAccountTabHelper>
      scoped_unowned_user_data_;
};

}  // namespace enterprise_connectors

#endif  // CHROME_BROWSER_ENTERPRISE_CONNECTORS_ANALYSIS_CONTENT_AREA_ACCOUNT_TAB_HELPER_H_
