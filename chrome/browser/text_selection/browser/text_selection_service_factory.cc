// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/text_selection_service_factory.h"

#include <memory>
#include <utility>
#include <vector>

#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "chrome/browser/text_selection/browser/convert_for_me_action_provider.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/browser/text_selection_service.h"
#include "chrome/browser/text_selection/composite_selection_classifier.h"

namespace text_selection {

// static
TextSelectionService* TextSelectionServiceFactory::GetForProfile(
    Profile* profile) {
  return static_cast<TextSelectionService*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
TextSelectionServiceFactory* TextSelectionServiceFactory::GetInstance() {
  static base::NoDestructor<TextSelectionServiceFactory> instance;
  return instance.get();
}

TextSelectionServiceFactory::TextSelectionServiceFactory()
    : ProfileKeyedServiceFactory(
          "TextSelectionService",
          // Give Incognito its own isolated instance so pure on-device
          // conversions work in Incognito while future account-backed
          // providers can still opt out per-tab in `GetEligibleCategories()`.
          ProfileSelections::BuildForRegularAndIncognito()) {}

TextSelectionServiceFactory::~TextSelectionServiceFactory() = default;

std::unique_ptr<KeyedService>
TextSelectionServiceFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  std::vector<std::unique_ptr<SelectionActionProvider>> providers;
  providers.push_back(std::make_unique<ConvertForMeActionProvider>());
  return std::make_unique<TextSelectionService>(
      CompositeSelectionClassifier::CreateDefault(), std::move(providers));
}

}  // namespace text_selection
