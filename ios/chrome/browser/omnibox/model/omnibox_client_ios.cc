// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/chrome/browser/omnibox/model/omnibox_client_ios.h"

#include "base/strings/string_util.h"
#include "url/gurl.h"

bool OmniboxClientIOS::CurrentPageExists() const {
  return true;
}

const GURL& OmniboxClientIOS::GetURL() const {
  return GURL::EmptyGURL();
}

const std::u16string& OmniboxClientIOS::GetTitle() const {
  return base::EmptyString16();
}

ukm::SourceId OmniboxClientIOS::GetUKMSourceId() const {
  return ukm::kInvalidSourceId;
}

bookmarks::BookmarkModel* OmniboxClientIOS::GetBookmarkModel() {
  return nullptr;
}

TemplateURLService* OmniboxClientIOS::GetTemplateURLService() {
  return nullptr;
}

AutocompleteClassifier* OmniboxClientIOS::GetAutocompleteClassifier() {
  return nullptr;
}

bool OmniboxClientIOS::ShouldDefaultTypedNavigationsToHttps() const {
  return false;
}

int OmniboxClientIOS::GetHttpsPortForTesting() const {
  return 0;
}

bool OmniboxClientIOS::IsUsingFakeHttpsForHttpsUpgradeTesting() const {
  return false;
}

std::optional<lens::proto::LensOverlaySuggestInputs>
OmniboxClientIOS::GetLensOverlaySuggestInputs() const {
  return std::nullopt;
}

void OmniboxClientIOS::OnUserPastedInOmniboxResultingInValidURL() {}

omnibox::InputState OmniboxClientIOS::GetInputState() const {
  return omnibox::InputState();
}

bool OmniboxClientIOS::ShouldSkipZeroSuggestRequest() const {
  return false;
}

bool OmniboxClientIOS::ShouldSuppressVerbatimSuggestion() const {
  return false;
}

GURL OmniboxClientIOS::GetContextualTasksInnerFrameURL() const {
  return GURL();
}
