// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/autocomplete_provider_client.h"

#include <optional>
#include <string>

#include "base/feature_list.h"
#include "base/i18n/unicode_string_util.h"
#include "base/notreached.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search_engines/template_url.h"
#include "components/search_engines/template_url_data.h"
#include "components/search_engines/template_url_service.h"
#include "components/search_engines/template_url_starter_pack_data.h"

history_clusters::HistoryClustersService*
AutocompleteProviderClient::GetHistoryClustersService() {
  return nullptr;
}

GeolocationHeaderService*
AutocompleteProviderClient::GetGeolocationHeaderService() const {
  return nullptr;
}

DocumentSuggestionsService*
AutocompleteProviderClient::GetDocumentSuggestionsService() const {
  return nullptr;
}

bool AutocompleteProviderClient::IsAgentExtensionEnabled(
    const std::string& extension_id) const {
  return false;
}

bool AutocompleteProviderClient::IsEnabledAgentExtension(
    const TemplateURL* turl) const {
  return turl && turl->type() == TemplateURL::OMNIBOX_API_EXTENSION &&
         IsAgentExtensionEnabled(turl->GetExtensionId());
}

bool AutocompleteProviderClient::IsSupersededByAgentExtension(
    const TemplateURL& turl) const {
  if (!base::FeatureList::IsEnabled(omnibox::kFeaturedAgentExtensionSearch)) {
    return false;
  }
  const TemplateURLService* template_url_service = GetTemplateURLService();
  if (!template_url_service) {
    return false;
  }
  const TemplateURLData& data = turl.data();
  const std::u16string& keyword = data.keyword();
  if (!keyword.starts_with(u'@') || keyword.size() <= 1 || keyword[1] == u'@') {
    return false;
  }

  // Active built-in starter packs, active policy-featured enterprise engines,
  // and winning enabled agent extensions are never superseded.
  const bool is_active = data.is_active == TemplateURLData::ActiveStatus::kTrue;
  if ((data.starter_pack_id !=
           static_cast<int>(
               template_url_starter_pack_data::StarterPackId::kNone) &&
       is_active) ||
      (data.featured_by_policy && is_active) ||
      (IsEnabledAgentExtension(&turl) &&
       &turl == template_url_service->GetTemplateURLForKeyword(keyword))) {
    return false;
  }

  const TemplateURL* plain_turl =
      template_url_service->GetTemplateURLForKeyword(keyword.substr(1));
  return IsEnabledAgentExtension(plain_turl) &&
         !base::i18n::ContainsUnicodeControlOrFormat(plain_turl->keyword());
}

sessions::TabRestoreService* AutocompleteProviderClient::GetTabRestoreService()
    const {
  return nullptr;
}

AiModeButtonService* AutocompleteProviderClient::GetAiModeButtonService()
    const {
  return nullptr;
}

bool AutocompleteProviderClient::AllowDeletingBrowserHistory() const {
  return true;
}

std::string AutocompleteProviderClient::ProfileUserName() const {
  return "";
}

bool AutocompleteProviderClient::IsIncognitoModeAvailable() const {
  return true;
}

bool AutocompleteProviderClient::IsLensEnabled() const {
  return false;
}

bool AutocompleteProviderClient::AreLensEntrypointsVisible() const {
  return false;
}

bool AutocompleteProviderClient::CanOpenCoBrowsePanelWithoutLens() const {
  return false;
}

bool AutocompleteProviderClient::CanFulfillContextualSuggestionsWithoutLens()
    const {
  return false;
}

std::optional<bool> AutocompleteProviderClient::IsPagePaywalled() const {
  return std::nullopt;
}

bool AutocompleteProviderClient::ShouldSendContextualUrlSuggestParam() const {
  return false;
}

bool AutocompleteProviderClient::ShouldSendPageTitleSuggestParam() const {
  return false;
}

bool AutocompleteProviderClient::in_background_state() const {
  return false;
}


bool AutocompleteProviderClient::IsAskGShowChipEnabled() const {
  return false;
}

bool AutocompleteProviderClient::IsOmniboxNextAimPopupEnabled() const {
  return false;
}

bool AutocompleteProviderClient::IsGeminiStarterPackEnabled() const {
  return OmniboxFieldTrial::IsStarterPackExpansionEnabled();
}

base::WeakPtr<AutocompleteProviderClient>
AutocompleteProviderClient::GetWeakPtr() {
  return nullptr;
}

bool AutocompleteProviderClient::IsWebUiNtpEnabledForDesktopAndroid() const {
  return false;
}

std::optional<AutocompleteProviderClient::ActionChipsPrefetchParams>
AutocompleteProviderClient::GetActionChipsPrefetchParams() const {
  return std::nullopt;
}

bool AutocompleteProviderClient::ShouldOpenCoBrowsePanel() const {
  return false;
}

void AutocompleteProviderClient::OpenCoBrowsePanel() {}

bool AutocompleteProviderClient::ShouldOpenComposeboxForAskG() const {
  return false;
}

void AutocompleteProviderClient::OpenComposeboxForAskG() {}
