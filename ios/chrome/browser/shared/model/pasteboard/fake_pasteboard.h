// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_FAKE_PASTEBOARD_H_
#define IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_FAKE_PASTEBOARD_H_

#import <Foundation/Foundation.h>
#import <stddef.h>

#import <memory>
#import <optional>
#import <vector>

#import "base/functional/callback_forward.h"
#import "base/memory/weak_ptr.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_write_options.h"
#import "ios/chrome/browser/shared/model/profile/test/testing_factories.h"
#import "url/gurl.h"

class KeyedService;
class ProfileIOS;

// In-memory fake pasteboard receiving `PasteboardService` writes synchronously.
class FakePasteboard {
 public:
  // Text and URL pair stored by `PasteboardService::StoreTextAndURL`.
  struct TextAndURL {
    TextAndURL(NSString* text, GURL url);
    TextAndURL(const TextAndURL&);
    TextAndURL& operator=(const TextAndURL&);
    TextAndURL(TextAndURL&&) noexcept;
    TextAndURL& operator=(TextAndURL&&) noexcept;
    ~TextAndURL();

    NSString* text = nil;
    GURL url;
  };

  FakePasteboard();
  FakePasteboard(const FakePasteboard&) = delete;
  FakePasteboard& operator=(const FakePasteboard&) = delete;
  ~FakePasteboard();

  // Returns a writer callback bound to this fake pasteboard. Writes arriving
  // after this `FakePasteboard` is destroyed are ignored while still running
  // their completion closure.
  PasteboardService::WriteItemsCallback Callback();

  // Returns a regular-profile `PasteboardService` writing to this fake
  // pasteboard. Writes arriving after this `FakePasteboard` is destroyed are
  // ignored while still running their completion closure.
  PasteboardService CreateService();

  // Returns a testing factory building a `PasteboardService` backed by this
  // fake pasteboard. Invoking the factory or writing after this
  // `FakePasteboard` is destroyed produces/runs a service whose writes are
  // ignored while still running their completion closure.
  KeyedServiceTestingFactoryIOS GetTestingFactory();

  // Returns the number of write calls recorded since construction or `Reset()`.
  size_t write_count() const { return write_count_; }

  // Clears recorded write count, items, and metadata back to initial state.
  void Reset();

  // Returns the URL when the most recent write contains a single
  // `PasteboardService::StoreURL` item (`UTTypeURL` holding a valid `NSURL` and
  // `UTTypeUTF8PlainText` holding matching UTF-8 `NSData`, with no extra keys);
  // otherwise returns `std::nullopt`.
  std::optional<GURL> StoredURL() const;

  // Returns all URLs when the most recent write contains one or more valid
  // `PasteboardService::StoreURL` items (with zero non-URL or malformed items);
  // otherwise returns `std::nullopt`.
  std::optional<std::vector<GURL>> StoredURLs() const;

  // Returns the string when the most recent write contains a single item with
  // only `UTTypeUTF8PlainText` holding an `NSString` (matching `StoreText` and
  // `StoreSensitiveText`); otherwise returns `nil`.
  NSString* StoredText() const;

  // Returns the text and URL when the most recent write contains two items in
  // `PasteboardService::StoreTextAndURL` order: a valid URL item at index 0,
  // and an item at index 1 with only `UTTypeText` (`NSString`) and
  // `UTTypeUTF8PlainText` (matching UTF-8 `NSData`); otherwise returns
  // `std::nullopt`.
  std::optional<TextAndURL> StoredTextAndURL() const;

  // Returns the raw items stored by the most recent write (for callers of
  // `PasteboardService::StoreItem`). Starts as non-nil `@[]` and is replaced on
  // each write or cleared by `Reset()`.
  NSArray<NSDictionary<NSString*, id>*>* items() const { return items_; }

  // Returns the options passed to the most recent write, or `std::nullopt`
  // before any write or after `Reset()`.
  const std::optional<PasteboardWriteOptions>& last_options() const {
    return last_options_;
  }

  // Returns whether the most recent service write was off-the-record, or
  // `std::nullopt` before any write, after `Reset()`, or for direct
  // `Callback()` writes.
  const std::optional<bool>& last_is_off_the_record() const {
    return last_is_off_the_record_;
  }

 private:
  // Builds a `PasteboardService` forwarding writes to `fake_pasteboard`.
  static std::unique_ptr<KeyedService> BuildService(
      base::WeakPtr<FakePasteboard> fake_pasteboard,
      ProfileIOS& profile);

  // Records a write to `fake_pasteboard` if still alive and always runs
  // `completion`.
  static void WriteToFake(base::WeakPtr<FakePasteboard> fake_pasteboard,
                          std::optional<bool> is_off_the_record,
                          NSArray<NSDictionary<NSString*, id>*>* items,
                          PasteboardWriteOptions options,
                          base::OnceClosure completion);

  // Replaces stored items and metadata and increments `write_count_`.
  void RecordWrite(std::optional<bool> is_off_the_record,
                   NSArray<NSDictionary<NSString*, id>*>* items,
                   PasteboardWriteOptions options);

  // Number of recorded writes since construction or `Reset()`.
  size_t write_count_ = 0;

  // Raw items from the most recent write; non-nil `@[]` initially and replaced
  // on each write or `Reset()`.
  NSArray<NSDictionary<NSString*, id>*>* items_;

  // Options from the most recent write; `std::nullopt` before any write or
  // after `Reset()`.
  std::optional<PasteboardWriteOptions> last_options_;

  // Off-the-record state from the most recent write; `std::nullopt` before any
  // write, after `Reset()`, or when written via `Callback()`.
  std::optional<bool> last_is_off_the_record_;

  base::WeakPtrFactory<FakePasteboard> weak_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_SHARED_MODEL_PASTEBOARD_FAKE_PASTEBOARD_H_
