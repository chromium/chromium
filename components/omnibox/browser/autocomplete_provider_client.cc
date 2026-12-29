// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/autocomplete_provider_client.h"

#include <optional>
#include <string>

#include "base/notreached.h"
#include "components/omnibox/browser/omnibox_field_trial.h"
#include "components/search_engines/template_url.h"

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

bool AutocompleteProviderClient::IsFeaturedAgentSearchEnabled() const {
  return false;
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
