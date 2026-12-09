// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/content_suggestions/ui/cells/content_suggestions_tile_saver.h"

#import "base/apple/foundation_util.h"
#import "base/functional/bind.h"
#import "base/logging.h"
#import "base/memory/weak_ptr.h"
#import "base/strings/string_number_conversions.h"
#import "base/strings/string_util.h"
#import "base/strings/sys_string_conversions.h"
#import "base/task/thread_pool.h"
#import "base/threading/scoped_blocking_call.h"
#import "components/favicon/core/fallback_url_util.h"
#import "components/ntp_tiles/ntp_tile.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/base/signin_pref_names.h"
#import "crypto/obsolete/md5.h"
#import "google_apis/gaia/gaia_id.h"
#import "ios/chrome/browser/favicon/ui_bundled/favicon_attributes_provider.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/prefs/pref_names.h"
#import "ios/chrome/browser/signin/model/chrome_account_manager_service.h"
#import "ios/chrome/browser/signin/model/system_identity.h"
#import "ios/chrome/browser/widget_kit/model/features.h"
#import "ios/chrome/common/app_group/app_group_constants.h"
#import "ios/chrome/common/ntp_tile/ntp_tile.h"
#import "ios/chrome/common/ui/favicon/favicon_attributes.h"
#import "net/base/apple/url_conversions.h"

#if BUILDFLAG(ENABLE_WIDGET_KIT_EXTENSION)
#import "ios/chrome/browser/widget_kit/model/model_swift.h"
#endif

namespace content_suggestions_tile_saver {

// Writes the `most_visited_sites` to disk.
void WriteSavedMostVisited(
    NSDictionary<NSURL*, NTPTile*>* most_visited_sites,
    ChromeAccountManagerService* account_manager_service);

// Checks if every site in `tiles` has had its favicons fetched. If so, writes
// the info to disk, saving the favicons to `favicons_directory`.
void WriteToDiskIfComplete(NSDictionary<NSURL*, NTPTile*>* tiles,
                           NSURL* favicons_directory);

// Gets a name for the favicon file.
NSString* GetFaviconFileName(const GURL& url);

// Decodes `data` into a dictionary mapping `NSURL*` to `NTPTile*`. Returns an
// empty dictionary if `data` is malformed or contains unexpected types.
NSDictionary<NSURL*, NTPTile*>* DecodeData(NSData* data);

// If the sites currently saved include one with `tile`'s url, replace it by
// `tile`.
void WriteSingleUpdatedTileToDisk(NTPTile* tile);

// Gets the favicons using `favicon_provider` and writes them to disk.
void GetFaviconsAndSave(
    const ntp_tiles::NTPTilesVector& most_visited_data,
    __strong FaviconAttributesProvider* favicon_provider,
    __strong NSURL* favicons_directory,
    base::WeakPtr<ChromeAccountManagerService> weak_account_manager_service);

// Updates the list of tiles that must be displayed in the content suggestion
// widget.
void UpdateTileList(const ntp_tiles::NTPTilesVector& most_visited_data,
                    ChromeAccountManagerService* account_manager_service);

// Deletes icons contained in `favicons_directory` and corresponding to no URL
// in `most_visited_data`.
void ClearOutdatedIcons(const ntp_tiles::NTPTilesVector& most_visited_data,
                        NSURL* favicons_directory);

}  // namespace content_suggestions_tile_saver

namespace content_suggestions_tile_saver {

void UpdateTileList(const ntp_tiles::NTPTilesVector& most_visited_data,
                    ChromeAccountManagerService* account_manager_service) {
  NSMutableDictionary<NSURL*, NTPTile*>* tiles =
      [[NSMutableDictionary alloc] init];
  NSDictionary<NSURL*, NTPTile*>* old_tiles =
      ReadSavedMostVisited(account_manager_service);
  for (size_t i = 0; i < most_visited_data.size(); i++) {
    const ntp_tiles::NTPTile& ntp_tile = most_visited_data[i];
    NSURL* ns_url = net::NSURLWithGURL(ntp_tile.url);
    if (!ns_url) {
      // If the URL for a particular tile is invalid, skip including it.
      continue;
    }
    NTPTile* tile =
        [[NTPTile alloc] initWithTitle:base::SysUTF16ToNSString(ntp_tile.title)
                                   URL:ns_url
                              position:i];
    tile.faviconFileName = GetFaviconFileName(ntp_tile.url);
    NTPTile* old_tile = [old_tiles objectForKey:ns_url];
    if (old_tile) {
      // Keep fallback data.
      tile.fallbackMonogram = old_tile.fallbackMonogram;
      tile.fallbackTextColor = old_tile.fallbackTextColor;
      tile.fallbackIsDefaultColor = old_tile.fallbackIsDefaultColor;
      tile.fallbackBackgroundColor = old_tile.fallbackBackgroundColor;
    }
    [tiles setObject:tile forKey:tile.URL];
  }
  WriteSavedMostVisited(tiles, account_manager_service);
}

std::string Md5AsHexForFaviconUrl(std::string_view url) {
  return base::HexEncodeLower(crypto::obsolete::Md5::Hash(url));
}

NSString* GetFaviconFileName(const GURL& url) {
  return [base::SysUTF8ToNSString(Md5AsHexForFaviconUrl(url.spec()))
      stringByAppendingString:@".png"];
}

NSDictionary<NSURL*, NTPTile*>* DecodeData(NSData* data) {
  NSError* error = nil;
  NSKeyedUnarchiver* unarchiver =
      [[NSKeyedUnarchiver alloc] initForReadingFromData:data error:&error];
  if (!unarchiver || error) {
    DLOG(WARNING) << "Error creating unarchiver for most visited: "
                  << base::SysNSStringToUTF8([error description]);
    return @{};
  }

  unarchiver.requiresSecureCoding = YES;
  // Validate both the root container and every key/value entry at runtime.
  // `decodeDictionaryWithKeysOfClass:objectsOfClass:forKey:` has been observed
  // to return a non-dictionary plist scalar (e.g. `NSString`) from a crafted
  // archive without setting `unarchiver.error`; checking every entry provides
  // defense in depth across iOS versions.
  NSDictionary* decoded = base::apple::ObjCCast<NSDictionary>([unarchiver
      decodeDictionaryWithKeysOfClass:[NSURL class]
                       objectsOfClass:[NTPTile class]
                               forKey:NSKeyedArchiveRootObjectKey]);
  if (!decoded) {
    NSError* decode_error = unarchiver.error;
    DLOG(WARNING) << "Error decoding most visited: "
                  << (decode_error
                          ? base::SysNSStringToUTF8(decode_error.description)
                          : "unexpected root object.");
    return @{};
  }

  NSMutableDictionary<NSURL*, NTPTile*>* validated =
      [NSMutableDictionary dictionaryWithCapacity:decoded.count];
  for (id key in decoded) {
    NSURL* url = base::apple::ObjCCast<NSURL>(key);
    NTPTile* tile = base::apple::ObjCCast<NTPTile>(decoded[key]);
    if (!url || !tile) {
      return @{};
    }
    validated[url] = tile;
  }
  return validated;
}

void GetFaviconsAndSave(
    const ntp_tiles::NTPTilesVector& most_visited_data,
    __strong FaviconAttributesProvider* favicon_provider,
    __strong NSURL* favicons_directory,
    base::WeakPtr<ChromeAccountManagerService> weak_account_manager_service) {
  ChromeAccountManagerService* account_manager_service =
      weak_account_manager_service.get();
  if (!favicon_provider || !account_manager_service) {
    return;
  }

  for (size_t i = 0; i < most_visited_data.size(); i++) {
    const GURL& gurl = most_visited_data[i].url;
    UpdateSingleFavicon(gurl, favicon_provider, favicons_directory,
                        account_manager_service);
  }
}

void ClearOutdatedIcons(const ntp_tiles::NTPTilesVector& most_visited_data,
                        NSURL* favicons_directory) {
  NSMutableSet<NSString*>* allowed_files_name = [[NSMutableSet alloc] init];

  // Add in `allowed_files_name` information about all profiles.
  NSUserDefaults* shared_defaults = app_group::GetGroupUserDefaults();
  NSDictionary* suggested_items = [shared_defaults
      dictionaryForKey:app_group::kSuggestedItemsForMultiprofile];
  for (id value in suggested_items.allValues) {
    NSData* data_for_account = base::apple::ObjCCast<NSData>(value);
    if (!data_for_account) {
      continue;
    }
    NSArray<NTPTile*>* tiles = [DecodeData(data_for_account) allValues];
    // Add urls to the set of allowed_files_name.
    for (NTPTile* tile in tiles) {
      NSString* favicon_file_name = tile.faviconFileName;
      if (favicon_file_name.length > 0) {
        [allowed_files_name addObject:favicon_file_name];
      }
    }
  }

  [[NSFileManager defaultManager] createDirectoryAtURL:favicons_directory
                           withIntermediateDirectories:YES
                                            attributes:nil
                                                 error:nil];
  NSArray<NSURL*>* existing_files = [[NSFileManager defaultManager]
        contentsOfDirectoryAtURL:favicons_directory
      includingPropertiesForKeys:nil
                         options:0
                           error:nil];
  for (NSURL* file : existing_files) {
    if (![allowed_files_name containsObject:[file lastPathComponent]]) {
      [[NSFileManager defaultManager] removeItemAtURL:file error:nil];
    }
  }
}

void SaveMostVisitedToDisk(
    const ntp_tiles::NTPTilesVector& most_visited_data,
    __strong FaviconAttributesProvider* favicon_provider,
    __strong NSURL* favicons_directory,
    ChromeAccountManagerService* account_manager_service) {
  if (favicons_directory == nil || !account_manager_service) {
    return;
  }
  UpdateTileList(most_visited_data, account_manager_service);

  __weak FaviconAttributesProvider* weak_favicon_provider = favicon_provider;
  base::ThreadPool::PostTaskAndReply(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
      base::BindOnce(&ClearOutdatedIcons, most_visited_data,
                     favicons_directory),
      base::BindOnce(&GetFaviconsAndSave, most_visited_data,
                     weak_favicon_provider, favicons_directory,
                     account_manager_service->GetWeakPtr()));
}

void WriteSingleUpdatedTileToDisk(
    NTPTile* tile,
    ChromeAccountManagerService* account_manager_service) {
  NSMutableDictionary* tiles =
      [ReadSavedMostVisited(account_manager_service) mutableCopy];
  if (![tiles objectForKey:tile.URL]) {
    return;
  }
  [tiles setObject:tile forKey:tile.URL];
  WriteSavedMostVisited(tiles, account_manager_service);
}

// Updates the Shortcut's widget with the user's current most visited sites
void UpdateShortcutsWidget() {
#if BUILDFLAG(ENABLE_WIDGET_KIT_EXTENSION)
  [WidgetTimelinesUpdater reloadTimelinesOfKind:@"ShortcutsWidget"];
#endif
}

void WriteSavedMostVisited(
    NSDictionary<NSURL*, NTPTile*>* most_visited_data,
    ChromeAccountManagerService* account_manager_service) {
  DCHECK(account_manager_service);

  NSDate* last_modification_date = NSDate.date;
  NSError* error = nil;
  NSData* data = [NSKeyedArchiver archivedDataWithRootObject:most_visited_data
                                       requiringSecureCoding:YES
                                                       error:&error];
  if (!data || error) {
    DLOG(WARNING) << "Error serializing most visited: "
                  << base::SysNSStringToUTF8([error description]);
    return;
  }

  NSUserDefaults* sharedDefaults = app_group::GetGroupUserDefaults();

  NSMutableDictionary* suggested_items = [[sharedDefaults
      dictionaryForKey:app_group::kSuggestedItemsForMultiprofile] mutableCopy];
  if (suggested_items == nil) {
    suggested_items = [NSMutableDictionary dictionary];
  }

  NSMutableDictionary* last_modification_dates = [[sharedDefaults
      dictionaryForKey:app_group::
                           kSuggestedItemsLastModificationDateForMultiprofile]
      mutableCopy];
  if (last_modification_dates == nil) {
    last_modification_dates = [NSMutableDictionary dictionary];
  }

  std::string profileName = account_manager_service->GetProfileName();
  std::string personalProfileName = GetApplicationContext()
                                        ->GetAccountProfileMapper()
                                        ->GetPersonalProfileName();

  if (profileName == personalProfileName) {
    // If we are in personal profile, data is saved also to "No account". This
    // will be used to retrieve data for a widget with no signed-in account.
    [suggested_items setObject:data forKey:app_group::kNoAccount];
    [last_modification_dates setObject:last_modification_date
                                forKey:app_group::kNoAccount];
  }

  // Update "Default" scenario only if this is the last used profile.
  std::string lastUsedProfile =
      GetApplicationContext()->GetLocalState()->GetString(
          prefs::kLastUsedProfile);
  if (profileName == lastUsedProfile) {
    [suggested_items setObject:data forKey:app_group::kDefault];
    [last_modification_dates setObject:last_modification_date
                                forKey:app_group::kDefault];
  }

  // Update stored info for all identities in the current profile.
  for (id<SystemIdentity> identity in account_manager_service
           ->GetAllIdentities()) {
    NSString* gaia_id_string = identity.gaiaId.ToNSString();
    [suggested_items setObject:data forKey:gaia_id_string];
    [last_modification_dates setObject:last_modification_date
                                forKey:gaia_id_string];
  }

  // Update NSUserDefaults keys.
  [sharedDefaults setObject:suggested_items
                     forKey:app_group::kSuggestedItemsForMultiprofile];
  [sharedDefaults
      setObject:last_modification_dates
         forKey:app_group::kSuggestedItemsLastModificationDateForMultiprofile];

  UpdateShortcutsWidget();
}

NSDictionary* ReadSavedMostVisited(
    ChromeAccountManagerService* account_manager_service) {
  NSUserDefaults* sharedDefaults = app_group::GetGroupUserDefaults();
  NSDictionary* suggested_items = [sharedDefaults
      dictionaryForKey:app_group::kSuggestedItemsForMultiprofile];

  NSData* data = nil;

  if (!account_manager_service) {
    data = base::apple::ObjCCast<NSData>(suggested_items[app_group::kDefault]);
  } else {
    // Try to find data for any identity in this profile.
    for (id<SystemIdentity> identity in account_manager_service
             ->GetAllIdentities()) {
      NSString* gaia_id_string = identity.gaiaId.ToNSString();
      data = base::apple::ObjCCast<NSData>(suggested_items[gaia_id_string]);
      if (data) {
        break;
      }
    }

    // If personal profile and no identity data found, try kNoAccount.
    if (!data) {
      std::string profileName = account_manager_service->GetProfileName();
      std::string personalProfileName = GetApplicationContext()
                                            ->GetAccountProfileMapper()
                                            ->GetPersonalProfileName();
      if (profileName == personalProfileName) {
        data = base::apple::ObjCCast<NSData>(
            suggested_items[app_group::kNoAccount]);
      }
    }
  }
  return data ? DecodeData(data) : @{};
}

void UpdateSingleFavicon(const GURL& site_url,
                         FaviconAttributesProvider* favicon_provider,
                         NSURL* favicons_directory,
                         ChromeAccountManagerService* account_manager_service) {
  if (!account_manager_service) {
    return;
  }
  NSURL* siteNSURL = net::NSURLWithGURL(site_url);
  base::WeakPtr<ChromeAccountManagerService> weak_account_manager_service =
      account_manager_service->GetWeakPtr();

  void (^faviconAttributesBlock)(FaviconAttributes*) =
      ^(FaviconAttributes* attributes) {
        ChromeAccountManagerService* service =
            weak_account_manager_service.get();
        if (!service) {
          return;
        }
        if (attributes.faviconImage) {
          // Update the available icon.
          // If we have a fallback icon, do not remove it. The favicon will have
          // priority, and should anything happen to the image, the fallback
          // icon will be a nicer fallback.
          NSString* faviconFileName =
              GetFaviconFileName(net::GURLWithNSURL(siteNSURL));
          NSURL* fileURL =
              [favicons_directory URLByAppendingPathComponent:faviconFileName];
          NSData* imageData = UIImagePNGRepresentation(attributes.faviconImage);

          base::OnceCallback<void()> writeImage = base::BindOnce(^{
            base::ScopedBlockingCall scoped_blocking_call(
                FROM_HERE, base::BlockingType::WILL_BLOCK);
            [imageData writeToURL:fileURL atomically:YES];
          });

          base::ThreadPool::PostTaskAndReply(
              FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
              std::move(writeImage), base::BindOnce(&UpdateShortcutsWidget));
        } else {
          NSDictionary* tiles = ReadSavedMostVisited(service);
          NTPTile* tile = [tiles objectForKey:siteNSURL];
          if (!tile) {
            return;
          }
          tile.fallbackTextColor = attributes.textColor;
          tile.fallbackBackgroundColor = attributes.backgroundColor;
          tile.fallbackIsDefaultColor = attributes.defaultBackgroundColor;
          tile.fallbackMonogram = attributes.monogramString;
          WriteSingleUpdatedTileToDisk(tile, service);
          // Favicon is outdated. Delete it.
          NSString* faviconFileName =
              GetFaviconFileName(net::GURLWithNSURL(siteNSURL));
          NSURL* fileURL =
              [favicons_directory URLByAppendingPathComponent:faviconFileName];
          base::OnceCallback<void()> removeImage = base::BindOnce(^{
            base::ScopedBlockingCall scoped_blocking_call(
                FROM_HERE, base::BlockingType::WILL_BLOCK);
            [[NSFileManager defaultManager] removeItemAtURL:fileURL error:nil];
          });

          base::ThreadPool::PostTask(
              FROM_HERE, {base::MayBlock(), base::TaskPriority::BEST_EFFORT},
              std::move(removeImage));
        }
      };

  [favicon_provider fetchFaviconAttributesForURL:site_url
                                      completion:faviconAttributesBlock];
}
}  // namespace content_suggestions_tile_saver
