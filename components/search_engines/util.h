// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEARCH_ENGINES_UTIL_H_
#define COMPONENTS_SEARCH_ENGINES_UTIL_H_

// This file contains utility functions for search engine functionality.

#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/time/time.h"
#include "components/lens/lens_overlay_invocation_source.h"
#include "components/lens/lens_overlay_mime_type.h"
#include "components/search_engines/keyword_web_data_service.h"
#include "components/search_engines/template_url_prepopulate_data_resolver.h"
#include "components/search_engines/template_url_service.h"
#include "third_party/omnibox_proto/chrome_aim_entry_point.pb.h"
#include "third_party/omnibox_proto/model_mode.pb.h"

class KeywordWebDataService;
class TemplateURL;

namespace lens {
class LensOverlayContextualInputs;
class LensOverlayRequestId;
}  // namespace lens

// Returns the short name of the default search engine, or the empty string if
// none is set.
std::u16string GetDefaultSearchEngineName(TemplateURLService* service);

// Returns a GURL that searches for |terms| using the default search engine of
// |service|.
GURL GetDefaultSearchURLForSearchTerms(TemplateURLService* service,
                                       const std::u16string& terms);

// Returns matching URL from |template_urls| or NULL.
TemplateURL* FindURLByPrepopulateID(
    const TemplateURLService::TemplateURLVector& template_urls,
    int prepopulate_id);

enum class TemplateURLMergeOption {
  kDefault,

  // Stick to properties from the reference `data_to_update`,  user-modified
  // fields and `safe_for_autoreplace` from `original_turl` are not
  // preserved.
  kOverwriteUserEdits,

  // Merge prepopulated entries with non-identical `prepopulate_id`, to carry
  // over user modifications on pre-migration, `original_turl` data and merge it
  // into the post-migration `data_to_update`.
  kSplitPrepopulatedEntry,

  // Flow-specific behaviour: When merging `original_turl` data from profile
  // prefs with prepopulated `data_to_update`, certain properties are affected
  // in the differently from other modes to stay consistent with the legacy
  // implementation.
  // TODO(crbug.com/446637115): Investigate removing this divergence.
  kSettingAsDefaultProvider,
};

// Modifies `data_to_update` so that it contains usage-related data from
// `original_turl`. Both `TemplateURLData` must have the matching
// `prepopulate_id` or `starter_pack_id`.
//
// WARNING: Changing merge_option from the default value can result in loss of
// user data. It should be set to kDefault unless in very specific
// circumstances. See `TemplateURLMergeOption` docs for details.
void MergeIntoEngineData(
    const TemplateURLData& original_turl,
    TemplateURLData& data_to_update,
    TemplateURLMergeOption merge_option = TemplateURLMergeOption::kDefault);

// CreateActionsFromCurrentPrepopulateData() and
// CreateActionsFromStarterPackData() (see below) takes in the current built-in
// (prepopulated or starter pack) URLs as well as the user's current URLs, and
// returns an instance of the following struct representing the changes
// necessary to bring the user's URLs in line with the built-in URLs.
//
// There are three types of changes:
// (1) Previous built-in engines that no longer exist in the current set of
//     built-in engines and thus should be removed from the user's current
//     URLs.
// (2) Previous built-in engines whose data has changed.  The existing
//     entries for these engines should be updated to reflect the new data,
//     except for any user-set names and keywords, which can be preserved.
// (3) New built-in engines not in the user's engine list, which should be
//     added.

// The pair of current search engine and its new value.
typedef std::pair<TemplateURL*, TemplateURLData> EditedSearchEngine;
typedef std::vector<EditedSearchEngine> EditedEngines;

struct ActionsFromCurrentData {
  ActionsFromCurrentData();
  ActionsFromCurrentData(const ActionsFromCurrentData& other);
  ~ActionsFromCurrentData();

  TemplateURLService::TemplateURLVector removed_engines;
  EditedEngines edited_engines;
  std::vector<TemplateURLData> added_engines;
};

// MergeEnginesFromPrepopulateData merges search engines from
// `prepopulated_engines` into `template_urls`. Calls
// CreateActionsFromCurrentPrepopulateData() to collect actions and then applies
// them on `template_urls`. MergeEnginesFromPrepopulateData is invoked when
// prepopulated metadata requires an update (version, country, or migration
// state) or a prepopulated row is rejected after a hash decryption failure or
// disallowed weak-hash check. If `removed_keyword_guids` is not
// nullptr, the Sync GUID of each item removed from the DB will be added to it.
// The function is exposed in header file to provide access from unittests.
void MergeEnginesFromPrepopulateData(
    KeywordWebDataService* service,
    TemplateURLPrepopulateData::PrepopulatedEngineSpan prepopulated_engines,
    TemplateURLService::OwnedTemplateURLVector* template_urls,
    TemplateURL* default_search_provider,
    const TemplateURLPrepopulateData::Resolver& template_url_data_resolver,
    std::set<std::string>* removed_keyword_guids);

// Given the user's current URLs and the current set of prepopulated engines,
// produces the set of actions (see above) required to make the user's URLs
// reflect the prepopulate data. `default_search_provider` is used to avoid
// placing the current default provider on the "to be removed" list.
ActionsFromCurrentData CreateActionsFromCurrentPrepopulateData(
    TemplateURLPrepopulateData::PrepopulatedEngineSpan prepopulated_engines,
    const TemplateURLService::OwnedTemplateURLVector& existing_urls,
    const TemplateURL* default_search_provider,
    const TemplateURLPrepopulateData::Resolver& template_url_data_resolver);

// MergeEnginesFromStarterPackData merges search engines from the built-in
// `template_url_starter_pack_data` class into `template_urls`. Calls
// CreateActionsFromCurrentStarterPackData() to collect actions and then applies
// them on `template_urls`. Invoked when the starter pack data version changes
// or a starter pack row is rejected after a hash decryption failure or
// disallowed weak-hash check. If `removed_keyword_guids` is not nullptr, the
// Sync GUID of each item removed from the DB will be added to it.
// `merge_option` specifies whether user-modified fields are preserved when
// merging.  It should be set to default except for very specific use cases
// where a reset to defaults is required.
void MergeEnginesFromStarterPackData(
    KeywordWebDataService* service,
    TemplateURLService::OwnedTemplateURLVector* template_urls,
    TemplateURL* default_search_provider,
    std::set<std::string>* removed_keyword_guids,
    TemplateURLMergeOption merge_option = TemplateURLMergeOption::kDefault);

// Given the user's current URLs and the current set of Starter Pack URLs,
// produces the set of actions (see above) required to make the user's URLs
// reflect the starter pack data.
// `merge_option` specifies whether user-modified fields are preserved when
// merging.  It should be set to default except for very specific use cases
// where a reset to defaults is required.
//
// NOTE: Takes ownership of, and clears, |starter_pack_urls|.
ActionsFromCurrentData CreateActionsFromCurrentStarterPackData(
    std::vector<std::unique_ptr<TemplateURLData>>* starter_pack_urls,
    const TemplateURLService::OwnedTemplateURLVector& existing_urls,
    TemplateURLMergeOption merge_option = TemplateURLMergeOption::kDefault);

// Takes in an ActionsFromCurrentData (see above) and applies the actions (add,
// edit, or remove) to the user's current URLs.  This is called by
// MergeEnginesFromPrepopulateData() and MergeEnginesFromStarterPackData().
void ApplyActionsFromCurrentData(
    ActionsFromCurrentData actions,
    KeywordWebDataService* service,
    TemplateURLService::OwnedTemplateURLVector* template_urls,
    TemplateURL* default_search_provider,
    std::set<std::string>* removed_keyword_guids);

// Processes the results of KeywordWebDataService::GetKeywords, combining it
// with prepopulated search providers to result in:
//  * a set of template_urls (search providers). The caller owns the
//    TemplateURL* returned in template_urls.
//  * `out_updated_keywords_metadata` indicating any required metadata updates.
//    Individual fields will be set to the new associated metadata and
//    `HasBuiltinKeywordData()` and `HasStarterPackData()` will indicate this.
// Hash decryption failures or disallowed weak-hash rejections on prepopulated
// or starter pack rows trigger reconciliation of the corresponding built-in
// set, without requiring a metadata change or an update to the other set.
// Only pass in a non-NULL value for service if the KeywordWebDataService should
// be updated. If `removed_keyword_guids` is not NULL, any TemplateURLs removed
// from the keyword table in the KeywordWebDataService will have their Sync
// GUIDs added to it. `default_search_provider` will be used to prevent removing
// the current user-selected DSE, regardless of changes in prepopulate data.
void GetSearchProvidersUsingKeywordResult(
    const WDKeywordsResult& result,
    KeywordWebDataService* service,
    const TemplateURLPrepopulateData::Resolver& template_url_data_resolver,
    TemplateURLService::OwnedTemplateURLVector* template_urls,
    TemplateURL* default_search_provider,
    const SearchTermsData& search_terms_data,
    WDKeywordsResult::Metadata& out_updated_keywords_metadata,
    std::set<std::string>* removed_keyword_guids);

// Like GetSearchProvidersUsingKeywordResult(), but allows the caller to pass in
// engines in |template_urls| instead of getting them via processing a web data
// service request.
// |in_out_keywords_metadata| should contain the metadata associated with the
// incoming keyword data (version numbers, etc). On exit, this will be
// set as in GetSearchProvidersUsingKeywordResult().
// `needs_prepopulated_reconciliation` forces regional prepopulation
// reconciliation even when that metadata is current.
// `needs_starter_pack_reconciliation` similarly forces starter pack
// reconciliation independently of the regional set.
void GetSearchProvidersUsingLoadedEngines(
    KeywordWebDataService* service,
    const TemplateURLPrepopulateData::Resolver& template_url_data_resolver,
    TemplateURLService::OwnedTemplateURLVector* template_urls,
    TemplateURL* default_search_provider,
    const SearchTermsData& search_terms_data,
    WDKeywordsResult::Metadata& in_out_keywords_metadata,
    bool needs_prepopulated_reconciliation,
    bool needs_starter_pack_reconciliation,
    std::set<std::string>* removed_keyword_guids);

// Due to a bug, the |input_encodings| field of TemplateURLData could have
// contained duplicate entries.  This removes those entries and returns whether
// any were found.
bool DeDupeEncodings(std::vector<std::string>* encodings);

// Removes (and deletes) TemplateURLs from |template_urls| and |service| if they
// have duplicate prepopulate ids. If |removed_keyword_guids| is not NULL, the
// Sync GUID of each item removed from the DB will be added to it. This is a
// helper used by GetSearchProvidersUsingKeywordResult(), but is declared here
// so it's accessible by unittests.
// The order of template_urls is preserved (except for duplicates) because it
// affects order of presentation in settings web-ui.
// See https://crbug.com/924268 for details.
void RemoveDuplicatePrepopulateIDs(
    KeywordWebDataService* service,
    TemplateURLPrepopulateData::PrepopulatedEngineSpan prepopulated_engines,
    TemplateURL* default_search_provider,
    TemplateURLService::OwnedTemplateURLVector* template_urls,
    const SearchTermsData& search_terms_data,
    std::set<std::string>* removed_keyword_guids);

TemplateURLService::OwnedTemplateURLVector::iterator FindTemplateURL(
    TemplateURLService::OwnedTemplateURLVector* urls,
    const TemplateURL* url);

// Returns whether the provided `url` leads to the AIM web page.
bool IsAimURL(const GURL& url);

// Returns whether the provided `url` leads to the AIM Zero State web page.
bool IsAimZeroStateURL(const GURL& url);

// Returns whether the provided `url` leads to either an AIM or AIM Zero State
// web page.
bool IsAimOrZeroStateURL(const GURL& url);

// TODO(crbug.com/488962351): Consider moving validation logic to
// template_url.cc or template_url_service.cc.
// Returns true if |name_input| is a valid search engine name to use.
bool IsSearchEngineNameValidToUse(const std::u16string& name_input);

// Returns true if |keyword_input| is a valid search engine keyword to use. The
// keyword is valid if it is non-empty and does not conflict with an existing
// entry. NOTE: this is just the keyword, not the title and url.
// |existing_url| is the TemplateURL currently being edited, or null if adding a
// new one.
bool IsSearchEngineKeywordValidToUse(const std::u16string& keyword_input,
                                     const TemplateURLService* service,
                                     const TemplateURL* existing_url);

// Returns true if `keyword` is a valid `@`-prefixed agent extension keyword:
// starts with a single `@` followed by at least one character (not `@`), and
// contains no Unicode control/format, whitespace, default-ignorable, width
// variant, or invalid (non-character or unpaired surrogate) code points.
bool IsValidAgentExtensionKeyword(std::u16string_view keyword);

// Returns true if |url_input| is a valid search engine URL to use.The URL is
// valid if it contains no search terms and is a valid url, or if it contains a
// search term and replacing that search term with a character results in a
// valid url.
// |existing_url| is the TemplateURL currently being edited, or null if adding a
// new one.
bool IsSearchEngineURLValidToUse(const std::string& url_input,
                                 const TemplateURLService* service,
                                 const TemplateURL* existing_url);

// Fixes up and returns the URL. The returned URL is suitable for use by
// TemplateURL.
std::string GetFixedUpSearchEngineUrl(const std::string& url_input,
                                      const SearchTermsData& search_terms_data);

// Retrieves the URL for the AIM web page.
// `aim_entrypoint` (aep) is required as it identifies the source of the
// request. `query_start_time` is the time that the user clicked the submit
// button.
GURL GetUrlForAim(
    TemplateURLService* turl_service,
    omnibox::ChromeAimEntryPoint aim_entrypoint,
    const base::Time& query_start_time,
    const std::u16string& query_text,
    const std::optional<lens::LensOverlayInvocationSource> invocation_source,
    std::map<std::string, std::string> additional_params);

// Retrieves the URL for the AIM web page if the a file was uploaded as part
// of the input.
// `aim_entrypoint` (aep) is the source of the request.
// `search_session_id` (gsessionid) is the search session id from the cluster
// info.
// `request_id` (vsrid) is the visual search request id used by lens to obtain
// the uploaded context.
// TODO(crbug.com/430070871): Make `lns_surface` a required parameter when
// the server supports it.
// TODO(crbug.com/446972028): Remove this method in favor of the one below that
// takes `contextual_inputs` once the server fully supports it.
GURL GetUrlForMultimodalSearch(
    TemplateURLService* turl_service,
    bool is_aim_search,
    omnibox::ChromeAimEntryPoint aim_entrypoint,
    const base::Time& query_start_time,
    const std::string& search_session_id,
    const std::unique_ptr<lens::LensOverlayRequestId> request_id,
    const std::optional<lens::LensOverlayInvocationSource> invocation_source =
        std::nullopt,
    const std::string& lns_surface = std::string(),
    const std::u16string& query_text = std::u16string(),
    std::map<std::string, std::string> additional_params = {});

// Retrieves the URL for the AIM web page if file(s) were uploaded as part
// of the input.
// `aim_entrypoint` (aep) is the source of the request.
// `search_session_id` (gsessionid) is the search session id from the cluster
// info.
// `contextual_inputs` (cinpts) are the visual search request ids used by lens
// to obtain the uploaded context.
// TODO(crbug.com/430070871): Make `lns_surface` a required parameter when
// the server supports it.
GURL GetUrlForMultimodalSearch(
    TemplateURLService* turl_service,
    bool is_aim_search,
    omnibox::ChromeAimEntryPoint aim_entrypoint,
    const base::Time& query_start_time,
    const std::string& search_session_id,
    const std::unique_ptr<lens::LensOverlayContextualInputs> contextual_inputs,
    const std::optional<lens::LensOverlayInvocationSource> invocation_source =
        std::nullopt,
    const std::string& lns_surface = std::string(),
    const std::u16string& query_text = std::u16string(),
    std::map<std::string, std::string> additional_params = {});

// Retrieves the URL for the Search results page. Unlike `GetUrlForAim()`, it
// doesn't add `udm`.
// `aim_entrypoint` (aep) is the source of the request.
// `contextual_inputs` (cinpts) are the uploaded inputs to send, if any. They're
// sent with `search_session_id` (gsessionid) and `lns_surface`.
GURL GetUrlForContextualSrp(
    TemplateURLService* turl_service,
    omnibox::ChromeAimEntryPoint aim_entrypoint,
    const base::Time& query_start_time,
    const std::u16string& query_text,
    const std::optional<lens::LensOverlayInvocationSource> invocation_source,
    std::map<std::string, std::string> additional_params,
    const std::string& search_session_id = std::string(),
    const lens::LensOverlayContextualInputs* contextual_inputs = nullptr,
    const std::string& lns_surface = std::string());

#endif  // COMPONENTS_SEARCH_ENGINES_UTIL_H_
