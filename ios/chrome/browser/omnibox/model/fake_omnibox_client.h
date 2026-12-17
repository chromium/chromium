// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_OMNIBOX_MODEL_FAKE_OMNIBOX_CLIENT_H_
#define IOS_CHROME_BROWSER_OMNIBOX_MODEL_FAKE_OMNIBOX_CLIENT_H_

#import <optional>
#import <string>

#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "components/sessions/core/session_id.h"
#import "ios/chrome/browser/autocomplete/model/autocomplete_scheme_classifier_impl.h"
#import "ios/chrome/browser/omnibox/model/omnibox_client_ios.h"
#import "ui/base/mojom/window_open_disposition.mojom-forward.h"

class ProfileIOS;

/// Fake OmniboxClientIOS class used in tests.
class FakeOmniboxClient : public OmniboxClientIOS {
 public:
  explicit FakeOmniboxClient(ProfileIOS* profile);
  FakeOmniboxClient(const FakeOmniboxClient&) = delete;
  FakeOmniboxClient& operator=(const FakeOmniboxClient&) = delete;
  ~FakeOmniboxClient() override;

  // OmniboxClientIOS:
  bool CurrentPageExists() const override;
  const GURL& GetURL() const override;
  const std::u16string& GetTitle() const override;
  ukm::SourceId GetUKMSourceId() const override;
  SessionID GetSessionID() const override;
  PrefService* GetPrefs() override;
  const PrefService* GetPrefs() const override;
  bookmarks::BookmarkModel* GetBookmarkModel() override;
  TemplateURLService* GetTemplateURLService() override;
  const AutocompleteSchemeClassifier& GetSchemeClassifier() const override;
  AutocompleteClassifier* GetAutocompleteClassifier() override;
  bool ShouldDefaultTypedNavigationsToHttps() const override;
  int GetHttpsPortForTesting() const override;
  bool IsUsingFakeHttpsForHttpsUpgradeTesting() const override;
  std::u16string GetFormattedFullURL() const override;
  GURL GetNavigationEntryURL() const override;
  metrics::OmniboxEventProto::PageClassification GetPageClassification(
      bool is_prefetch) const override;
  std::optional<lens::proto::LensOverlaySuggestInputs>
  GetLensOverlaySuggestInputs() const override;
  void OnInputStateChanged() override;
  void OnFocusChanged(OmniboxFocusState state,
                      OmniboxFocusChangeReason reason) override;
  void OnUserPastedInOmniboxResultingInValidURL() override;
  void OnResultChanged(const AutocompleteResult& result,
                       bool default_match_changed,
                       bool should_preload,
                       const BitmapFetchedCallback& on_bitmap_fetched) override;
  void OnTextChanged(const AutocompleteMatch& current_match,
                     bool user_input_in_progress,
                     const std::u16string& user_text,
                     const AutocompleteResult& result,
                     bool has_focus) override;
  void OnRevert() override;
  void OnURLOpenedFromOmnibox(OmniboxLog* log) override;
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
  void OnThumbnailOnlyAccept() override;
  void OnInputInProgress(bool in_progress) override;
  void OnPopupVisibilityChanged(bool popup_is_open) override;
  void OnThumbnailRemoved() override;
  base::WeakPtr<OmniboxClientIOS> AsWeakPtr() override;

  // Setters for return values (for those not retrieved from ProfileIOS)
  void set_current_page_exists(bool exists) { current_page_exists_ = exists; }
  void set_url(const GURL& url) { url_ = url; }
  void set_title(const std::u16string& title) { title_ = title; }
  void set_prefs(PrefService* prefs) { prefs_ = prefs; }
  void set_ukm_source_id(ukm::SourceId id) { ukm_source_id_ = id; }
  void set_session_id(SessionID session_id) { session_id_ = session_id; }
  void set_should_default_typed_navigations_to_https(bool should_default) {
    should_default_typed_navigations_to_https_ = should_default;
  }
  void set_autocomplete_classifier(AutocompleteClassifier* classifier) {
    autocomplete_classifier_ = classifier;
  }
  void set_formatted_full_url(const std::u16string& url) {
    formatted_full_url_ = url;
  }
  void set_navigation_entry_url(const GURL& url) {
    navigation_entry_url_ = url;
  }
  void set_page_classification(
      metrics::OmniboxEventProto::PageClassification classification) {
    page_classification_ = classification;
  }
  void set_lens_overlay_suggest_inputs(
      const std::optional<lens::proto::LensOverlaySuggestInputs>& inputs) {
    lens_overlay_suggest_inputs_ = inputs;
  }
  void set_on_autocomplete_accept_destination_url(const GURL& url) {
    on_autocomplete_accept_destination_url_ = url;
  }
  GURL get_on_autocomplete_accept_destination_url() {
    return on_autocomplete_accept_destination_url_;
  }

 private:
  raw_ptr<ProfileIOS> profile_;
  AutocompleteSchemeClassifierImpl scheme_classifier_;

  // For overriding return values
  bool current_page_exists_ = false;
  GURL url_ = GURL();
  std::u16string title_ = u"";
  ukm::SourceId ukm_source_id_ = ukm::kInvalidSourceId;
  SessionID session_id_ = SessionID::InvalidValue();
  raw_ptr<PrefService> prefs_ = nullptr;
  raw_ptr<AutocompleteClassifier> autocomplete_classifier_ = nullptr;
  bool should_default_typed_navigations_to_https_ = false;
  std::u16string formatted_full_url_ = u"";
  GURL navigation_entry_url_ = GURL();
  metrics::OmniboxEventProto::PageClassification page_classification_ =
      metrics::OmniboxEventProto::OTHER;
  std::optional<lens::proto::LensOverlaySuggestInputs>
      lens_overlay_suggest_inputs_ = std::nullopt;
  GURL on_autocomplete_accept_destination_url_ = GURL();

  base::WeakPtrFactory<FakeOmniboxClient> weak_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_OMNIBOX_MODEL_FAKE_OMNIBOX_CLIENT_H_
