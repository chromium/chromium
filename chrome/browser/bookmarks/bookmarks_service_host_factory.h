// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_BOOKMARKS_BOOKMARKS_SERVICE_HOST_FACTORY_H_
#define CHROME_BROWSER_BOOKMARKS_BOOKMARKS_SERVICE_HOST_FACTORY_H_

#include <memory>

#include "chrome/browser/profiles/profile_keyed_service_factory.h"

namespace base {
template <typename T>
class NoDestructor;
}  // namespace base

namespace bookmarks_api {
class BookmarksServiceHost;
}  // namespace bookmarks_api

class Profile;

class BookmarksServiceHostFactory : public ProfileKeyedServiceFactory {
 public:
  static bookmarks_api::BookmarksServiceHost* GetForProfile(Profile* profile);
  static BookmarksServiceHostFactory* GetInstance();

  BookmarksServiceHostFactory(const BookmarksServiceHostFactory&) = delete;
  BookmarksServiceHostFactory& operator=(const BookmarksServiceHostFactory&) =
      delete;

 private:
  friend base::NoDestructor<BookmarksServiceHostFactory>;

  BookmarksServiceHostFactory();
  ~BookmarksServiceHostFactory() override;

  // BrowserContextKeyedServiceFactory:
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override;
};

#endif  // CHROME_BROWSER_BOOKMARKS_BOOKMARKS_SERVICE_HOST_FACTORY_H_
