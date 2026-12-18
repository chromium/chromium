// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_PASTEBOARD_SERVICE_H_
#define IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_PASTEBOARD_SERVICE_H_

#import <Foundation/Foundation.h>

#import "base/containers/span.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/memory/weak_ptr.h"
#import "base/time/time.h"
#import "components/keyed_service/core/keyed_service.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_write_options.h"

class GURL;
@class UIImage;

// Expiration applied to off-the-record and sensitive pasteboard writes.
inline constexpr base::TimeDelta kRestrictedPasteboardExpiration =
    base::Minutes(5);

// Profile-keyed service that writes content to the system pasteboard while
// enforcing off-the-record and sensitive-content restrictions.
class PasteboardService final : public KeyedService {
 public:
  // Callback writing non-nil `items` with `options` and running `completion`.
  using WriteItemsCallback =
      base::RepeatingCallback<void(NSArray<NSDictionary<NSString*, id>*>*,
                                   PasteboardWriteOptions,
                                   base::OnceClosure)>;

  // Constructs a service writing to the general pasteboard.
  explicit PasteboardService(bool is_off_the_record);

  // Constructs a service writing through `writer`.
  PasteboardService(bool is_off_the_record, WriteItemsCallback writer);
  PasteboardService(const PasteboardService&) = delete;
  PasteboardService& operator=(const PasteboardService&) = delete;
  ~PasteboardService() override;

  // KeyedService:
  void Shutdown() override;

  // Returns a weak pointer invalidated on `Shutdown()`.
  base::WeakPtr<PasteboardService> AsWeakPtr();

  // Stores `url` in the pasteboard and runs `completion`. Does not modify the
  // pasteboard if `url` is invalid, but still runs `completion`.
  void StoreURL(const GURL& url,
                base::OnceClosure completion = base::DoNothing());

  // Stores valid entries in `urls` in the pasteboard and runs `completion`.
  // Does not modify the pasteboard if no entries are valid, but still runs
  // `completion`.
  void StoreURLs(base::span<const GURL> urls,
                 base::OnceClosure completion = base::DoNothing());

  // Stores `text` and `url` as two items in the pasteboard and runs
  // `completion`. Does not modify the pasteboard if `text` is nil, `url` is
  // invalid, or inputs cannot be encoded, but still runs `completion`.
  void StoreTextAndURL(NSString* text,
                       const GURL& url,
                       base::OnceClosure completion = base::DoNothing());

  // Encodes `image` as PNG synchronously on the calling thread and stores it
  // in the pasteboard, then runs `completion`. Callers with large or
  // pre-encoded image data should prefer `StoreItem`. Does not modify the
  // pasteboard if `image` is nil or cannot be PNG-encoded, but still runs
  // `completion`.
  void StoreImage(UIImage* image,
                  base::OnceClosure completion = base::DoNothing());

  // Stores `text` in the pasteboard (or clears it when `text` is nil) and runs
  // `completion`.
  void StoreText(NSString* text,
                 base::OnceClosure completion = base::DoNothing());

  // Stores sensitive `text` (such as a password) locally with expiration even
  // in regular profiles (or clears the pasteboard when `text` is nil) and runs
  // `completion`.
  void StoreSensitiveText(NSString* text,
                          base::OnceClosure completion = base::DoNothing());

  // Stores a custom pasteboard `item` dictionary and runs `completion`. Does
  // not modify the pasteboard when `item` is nil, but still runs `completion`.
  void StoreItem(NSDictionary<NSString*, id>* item,
                 base::OnceClosure completion = base::DoNothing());

  // Clears the pasteboard and runs `completion`.
  void Clear(base::OnceClosure completion = base::DoNothing());

 private:
  friend class PasteboardServiceFactoryTest;

  // Stores `text` using `options`, or clears the pasteboard when `text` is nil.
  void StoreTextWithOptions(NSString* text,
                            PasteboardWriteOptions options,
                            base::OnceClosure completion);

  // Returns default pasteboard write options for this profile.
  PasteboardWriteOptions WriteOptions() const;

  const bool is_off_the_record_;
  WriteItemsCallback writer_;
  base::WeakPtrFactory<PasteboardService> weak_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_PASTEBOARD_SERVICE_H_
