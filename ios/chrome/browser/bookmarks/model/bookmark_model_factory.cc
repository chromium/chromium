// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ios/chrome/browser/bookmarks/model/bookmark_model_factory.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/not_fatal_until.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_utils.h"
#include "components/keyed_service/core/service_access_type.h"
#include "components/undo/bookmark_undo_service.h"
#include "ios/chrome/browser/bookmarks/model/account_bookmark_sync_service_factory.h"
#include "ios/chrome/browser/bookmarks/model/bookmark_client_impl.h"
#include "ios/chrome/browser/bookmarks/model/bookmark_undo_service_factory.h"
#include "ios/chrome/browser/bookmarks/model/local_or_syncable_bookmark_sync_service_factory.h"
#include "ios/chrome/browser/bookmarks/model/managed_bookmark_service_factory.h"
#include "ios/chrome/browser/favicon/model/favicon_service_factory.h"
#include "ios/chrome/browser/history/model/history_service_factory.h"
#include "ios/chrome/browser/shared/model/profile/profile_ios.h"

namespace ios {

namespace {

favicon::FaviconService* GetFaviconService(
    base::WeakPtr<ProfileIOS> weak_profile) {
  ProfileIOS* profile = weak_profile.get();
  CHECK(profile, base::NotFatalUntil::M165);
  return profile ? ios::FaviconServiceFactory::GetForProfile(
                       profile, ServiceAccessType::EXPLICIT_ACCESS)
                 : nullptr;
}

history::HistoryService* GetHistoryService(
    base::WeakPtr<ProfileIOS> weak_profile) {
  ProfileIOS* profile = weak_profile.get();
  CHECK(profile, base::NotFatalUntil::M165);
  return profile ? ios::HistoryServiceFactory::GetForProfile(profile) : nullptr;
}

std::unique_ptr<KeyedService> BuildBookmarkModel(ProfileIOS& profile) {
  CHECK(!profile.IsOffTheRecord());
  auto bookmark_model = std::make_unique<bookmarks::BookmarkModel>(
      std::make_unique<BookmarkClientImpl>(
          profile.GetPrefs(),
          ManagedBookmarkServiceFactory::GetForProfile(profile),
          ios::LocalOrSyncableBookmarkSyncServiceFactory::GetForProfile(
              profile),
          ios::AccountBookmarkSyncServiceFactory::GetForProfile(profile),
          ios::BookmarkUndoServiceFactory::GetForProfile(profile),
          base::BindRepeating(&GetFaviconService, profile.AsWeakPtr()),
          base::BindRepeating(&GetHistoryService, profile.AsWeakPtr())));
  bookmark_model->Load(profile.GetStatePath());
  ios::BookmarkUndoServiceFactory::GetForProfile(profile)
      ->StartObservingBookmarkModel(bookmark_model.get());
  return bookmark_model;
}

}  // namespace

// static
BookmarkModelFactory::TestingFactory BookmarkModelFactory::GetDefaultFactory() {
  return base::BindOnce(&BuildBookmarkModel);
}

BookmarkModelFactory::BookmarkModelFactory(PassKey key)
    : TypedProfileKeyedServiceFactoryIOS(
          std::move(key),
          "BookmarkModel",
          ProfileSelection::kRedirectedInIncognito,
          TestingCreation::kNoServiceForTests) {
  DependsOn(ios::AccountBookmarkSyncServiceFactory::GetInstance());
  DependsOn(ios::LocalOrSyncableBookmarkSyncServiceFactory::GetInstance());
  DependsOn(ios::BookmarkUndoServiceFactory::GetInstance());
  DependsOn(ManagedBookmarkServiceFactory::GetInstance());
  // `HistoryServiceFactory` depends on `BookmarkModelFactory`, and
  // `FaviconServiceFactory` depends on `HistoryServiceFactory`, so neither can
  // be declared via `DependsOn(...)` here; they are resolved lazily via
  // callbacks instead.
}

void BookmarkModelFactory::RegisterProfilePrefs(
    user_prefs::PrefRegistrySyncable* registry) {
  bookmarks::RegisterProfilePrefs(registry);
}

std::unique_ptr<KeyedService> BookmarkModelFactory::BuildServiceInstanceFor(
    ProfileIOS& profile) const {
  return BuildBookmarkModel(profile);
}

}  // namespace ios
