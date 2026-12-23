// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/bookmarks/bookmarks_service_host_factory.h"

#include <memory>

#include "base/check.h"
#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/bookmarks/combined_bookmarks_view.h"
#include "chrome/browser/bookmarks/managed_bookmark_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_selections.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/managed/managed_bookmark_service.h"
#include "components/browser_apis/bookmarks/bookmarks_service_host.h"
#include "components/browser_apis/bookmarks/bookmarks_view.h"
#include "components/prefs/pref_service.h"

namespace {

std::unique_ptr<bookmarks_api::BookmarksView> CreateCombinedBookmarksView(
    bookmarks::BookmarkModel* model,
    bookmarks::ManagedBookmarkService* managed_service) {
  return std::make_unique<CombinedBookmarksView>(model, managed_service);
}

}  // namespace

// static
bookmarks_api::BookmarksServiceHost* BookmarksServiceHostFactory::GetForProfile(
    Profile* profile) {
  return static_cast<bookmarks_api::BookmarksServiceHost*>(
      GetInstance()->GetServiceForBrowserContext(profile, /*create=*/true));
}

// static
BookmarksServiceHostFactory* BookmarksServiceHostFactory::GetInstance() {
  static base::NoDestructor<BookmarksServiceHostFactory> instance;
  return instance.get();
}

BookmarksServiceHostFactory::BookmarksServiceHostFactory()
    : ProfileKeyedServiceFactory(
          "BookmarksServiceHost",
          ProfileSelections::Builder()
              .WithRegular(ProfileSelection::kRedirectedToOriginal)
              // Use OTR profile for Guest session.
              // (Bookmarks can be enabled in Guest sessions under some
              // enterprise policies.)
              .WithGuest(ProfileSelection::kRedirectedToOriginal)
              // No service for system profile.
              .WithSystem(ProfileSelection::kNone)
              // ChromeOS creates various profiles (login, lock screen...) that
              // do not have/need access to bookmarks.
              .WithAshInternals(ProfileSelection::kNone)
              .Build()) {
  DependsOn(BookmarkModelFactory::GetInstance());
  DependsOn(ManagedBookmarkServiceFactory::GetInstance());
}

BookmarksServiceHostFactory::~BookmarksServiceHostFactory() = default;

std::unique_ptr<KeyedService>
BookmarksServiceHostFactory::BuildServiceInstanceForBrowserContext(
    content::BrowserContext* context) const {
  Profile* profile = Profile::FromBrowserContext(context);
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(context);
  CHECK(model);
  bookmarks::ManagedBookmarkService* managed_service =
      ManagedBookmarkServiceFactory::GetForProfile(profile);
  CHECK(managed_service);
  // `profile` is already redirected to the original profile via
  // `ProfileSelection::kRedirectedToOriginal`; `GetOriginalProfile()` is
  // defensive so editability policy and pref lifetime match `BookmarkModel` and
  // `ManagedBookmarkService`.
  PrefService* prefs = profile->GetOriginalProfile()->GetPrefs();
  CHECK(prefs);
  // Safe to use base::Unretained because this factory DependsOn both
  // BookmarkModelFactory and ManagedBookmarkServiceFactory, and
  // BookmarksServiceHost::Shutdown() resets the callback before either
  // dependency is shut down.
  return std::make_unique<bookmarks_api::BookmarksServiceHost>(
      model, prefs,
      base::BindOnce(&CreateCombinedBookmarksView, base::Unretained(model),
                     base::Unretained(managed_service)));
}
