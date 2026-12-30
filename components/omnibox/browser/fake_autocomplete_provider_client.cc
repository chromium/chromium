// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/fake_autocomplete_provider_client.h"

#include <memory>
#include <string>

#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/run_loop.h"
#include "base/task/thread_pool/thread_pool_instance.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/test/test_bookmark_client.h"
#include "components/history/core/browser/history_service.h"
#include "components/history/core/browser/keyword_id.h"
#include "components/history/core/test/history_service_test_util.h"
#include "components/omnibox/browser/in_memory_url_index.h"
#include "components/omnibox/browser/shortcuts_backend.h"
#include "components/omnibox/browser/zero_suggest_cache_service.h"
#include "components/omnibox/browser/zero_suggest_provider.h"
#include "components/omnibox/common/omnibox_features.h"

FakeAutocompleteProviderClient::FakeAutocompleteProviderClient() {
  set_template_url_service(
      search_engines_test_enviroment_.template_url_service());
  document_suggestions_service_ =
      std::make_unique<DocumentSuggestionsService>(
          /*identity_manager=*/nullptr,
          /*url_loader_factory=*/nullptr);

  on_device_tail_model_service_ =
      std::make_unique<FakeOnDeviceTailModelService>();
  scoring_model_service_ =
      std::make_unique<FakeAutocompleteScoringModelService>();

  fake_tab_group_sync_service_ =
      std::make_unique<tab_groups::FakeTabGroupSyncService>();

  ZeroSuggestProvider::RegisterProfilePrefs(
      search_engines_test_enviroment_.pref_service().registry());
  zero_suggest_cache_service_ = std::make_unique<ZeroSuggestCacheService>(
      std::make_unique<TestSchemeClassifier>(),
      &search_engines_test_enviroment_.pref_service());

  AimEligibilityService::RegisterProfilePrefs(
      search_engines_test_enviroment_.pref_service().registry());
  mock_aim_eligibility_service_ = std::make_unique<MockAimEligibilityService>(
      search_engines_test_enviroment_.pref_service(),
      search_engines_test_enviroment_.template_url_service(),
      /*url_loader_factory=*/nullptr,
      /*identity_manager=*/nullptr, AimEligibilityService::Configuration());
}

FakeAutocompleteProviderClient::~FakeAutocompleteProviderClient() {
  // `ShortcutsBackend` depends on `TemplateURLService` so it should be
  // destroyed before it.
  shortcuts_backend_.reset();

  // We explicitly set `TemplateURLService` to `nullptr` because the parent
  // `MockAutocompleteProviderClient` class  has a pointer to
  // `TemplateURLService` which lives in the `SearchEnginesTestEnvironment`
  // object in this class.
  set_template_url_service(nullptr);
  // The InMemoryURLIndex must be explicitly shut down or it will DCHECK() in
  // its destructor.
  if (in_memory_url_index_)
    in_memory_url_index_->Shutdown();
  if (history_service_)
    history_service_->Shutdown();
}

PrefService* FakeAutocompleteProviderClient::GetPrefs() const {
  return &search_engines_test_enviroment_.pref_service();
}

PrefService* FakeAutocompleteProviderClient::GetLocalState() {
  return &search_engines_test_enviroment_.local_state();
}

const AutocompleteSchemeClassifier&
FakeAutocompleteProviderClient::GetSchemeClassifier() const {
  return scheme_classifier_;
}

history::HistoryService* FakeAutocompleteProviderClient::GetHistoryService() {
  return history_service_.get();
}

void FakeAutocompleteProviderClient::DeleteMatchingURLsForKeywordFromHistory(
    history::KeywordID keyword_id,
    const std::u16string& term) {
  // Not all tests set up history.
  if (history_service_) {
    history_service_->DeleteMatchingURLsForKeyword(keyword_id, term);
  }
}

history_clusters::HistoryClustersService*
FakeAutocompleteProviderClient::GetHistoryClustersService() {
  return history_clusters_service_;
}

bookmarks::BookmarkModel* FakeAutocompleteProviderClient::GetBookmarkModel() {
  return bookmark_model_.get();
}

InMemoryURLIndex* FakeAutocompleteProviderClient::GetInMemoryURLIndex() {
  return in_memory_url_index_.get();
}

DocumentSuggestionsService*
FakeAutocompleteProviderClient::GetDocumentSuggestionsService() const {
  return document_suggestions_service_.get();
}

bool FakeAutocompleteProviderClient::IsFeaturedAgentSearchEnabled() const {
  return featured_agent_search_allowed_ &&
         base::FeatureList::IsEnabled(omnibox::kFeaturedAgentExtensionSearch);
}

bool FakeAutocompleteProviderClient::IsAgentExtensionEnabled(
    const std::string& extension_id) const {
  return enabled_agent_extension_ids_.contains(extension_id);
}

ZeroSuggestCacheService*
FakeAutocompleteProviderClient::GetZeroSuggestCacheService() {
  return zero_suggest_cache_service_.get();
}

const ZeroSuggestCacheService*
FakeAutocompleteProviderClient::GetZeroSuggestCacheService() const {
  return zero_suggest_cache_service_.get();
}

scoped_refptr<ShortcutsBackend>
FakeAutocompleteProviderClient::GetShortcutsBackend() {
  return shortcuts_backend_;
}

scoped_refptr<ShortcutsBackend>
FakeAutocompleteProviderClient::GetShortcutsBackendIfExists() {
  return shortcuts_backend_;
}

tab_groups::TabGroupSyncService*
FakeAutocompleteProviderClient::GetTabGroupSyncService() const {
  return fake_tab_group_sync_service_.get();
}

const TabMatcher& FakeAutocompleteProviderClient::GetTabMatcher() const {
  return fake_tab_matcher_;
}

scoped_refptr<history::TopSites> FakeAutocompleteProviderClient::GetTopSites() {
  return top_sites_;
}

bool FakeAutocompleteProviderClient::IsUrlDataCollectionActive() const {
  return is_url_data_collection_active_;
}

std::string FakeAutocompleteProviderClient::ProfileUserName() const {
  return "goodEmail@gmail.com";
}

OnDeviceTailModelService*
FakeAutocompleteProviderClient::GetOnDeviceTailModelService() const {
  return on_device_tail_model_service_.get();
}

FakeAutocompleteScoringModelService*
FakeAutocompleteProviderClient::GetAutocompleteScoringModelService() const {
  return scoring_model_service_.get();
}

AimEligibilityService*
FakeAutocompleteProviderClient::GetAimEligibilityService() const {
  return mock_aim_eligibility_service_.get();
}

void FakeAutocompleteProviderClient::ResetGeolocationPermissionToAsk(
    const GURL& url) const {
  last_reset_geolocation_url_ = url;
  reset_geolocation_call_count_++;
}
