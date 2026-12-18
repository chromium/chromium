// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_service.h"

#import <UIKit/UIKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <string>
#import <utility>

#import "base/check.h"
#import "base/functional/bind.h"
#import "ios/chrome/browser/shared/model/pasteboard/pasteboard_writer.h"
#import "net/base/apple/url_conversions.h"
#import "url/gurl.h"

namespace {

// Returns local-only, expiring write options for off-the-record and sensitive
// pasteboard writes.
PasteboardWriteOptions RestrictedWriteOptions() {
  return {
      .local_only = true,
      .expiration = kRestrictedPasteboardExpiration,
  };
}

// Builds a pasteboard item dictionary for a valid `url`.
NSDictionary<NSString*, id>* BuildPasteboardItemForURL(const GURL& url) {
  CHECK(url.is_valid());
  NSMutableDictionary<NSString*, id>* item = [[NSMutableDictionary alloc] init];
  if (NSURL* ns_url = net::NSURLWithGURL(url)) {
    item[UTTypeURL.identifier] = ns_url;
  }
  const std::string& spec = url.spec();
  item[UTTypeUTF8PlainText.identifier] = [NSData dataWithBytes:spec.data()
                                                        length:spec.size()];
  return item;
}

}  // namespace

PasteboardService::PasteboardService(bool is_off_the_record)
    : PasteboardService(is_off_the_record,
                        base::BindRepeating(&WriteItemsToGeneralPasteboard)) {}

PasteboardService::PasteboardService(bool is_off_the_record,
                                     WriteItemsCallback writer)
    : is_off_the_record_(is_off_the_record), writer_(std::move(writer)) {
  CHECK(writer_);
}

PasteboardService::~PasteboardService() = default;

void PasteboardService::Shutdown() {
  weak_factory_.InvalidateWeakPtrs();
}

base::WeakPtr<PasteboardService> PasteboardService::AsWeakPtr() {
  return weak_factory_.GetWeakPtr();
}

void PasteboardService::StoreURL(const GURL& url,
                                 base::OnceClosure completion) {
  StoreURLs(base::span_from_ref(url), std::move(completion));
}

void PasteboardService::StoreURLs(base::span<const GURL> urls,
                                  base::OnceClosure completion) {
  NSMutableArray<NSDictionary<NSString*, id>*>* items =
      [[NSMutableArray alloc] init];
  for (const GURL& url : urls) {
    // Invalid URLs can arrive in production (crbug.com/880525).
    if (!url.is_valid()) {
      continue;
    }
    [items addObject:BuildPasteboardItemForURL(url)];
  }

  if (items.count == 0) {
    std::move(completion).Run();
    return;
  }

  writer_.Run(items, WriteOptions(), std::move(completion));
}

void PasteboardService::StoreTextAndURL(NSString* text,
                                        const GURL& url,
                                        base::OnceClosure completion) {
  if (!text || !url.is_valid()) {
    std::move(completion).Run();
    return;
  }

  NSURL* ns_url = net::NSURLWithGURL(url);
  NSData* text_plain_text = [text dataUsingEncoding:NSUTF8StringEncoding];
  if (!ns_url || !text_plain_text) {
    std::move(completion).Run();
    return;
  }

  NSDictionary<NSString*, id>* copied_url = BuildPasteboardItemForURL(url);
  NSDictionary<NSString*, id>* copied_text = @{
    UTTypeText.identifier : [text copy],
    UTTypeUTF8PlainText.identifier : text_plain_text,
  };
  writer_.Run(@[ copied_url, copied_text ], WriteOptions(),
              std::move(completion));
}

void PasteboardService::StoreImage(UIImage* image,
                                   base::OnceClosure completion) {
  NSData* png_data = image ? UIImagePNGRepresentation(image) : nil;
  if (!png_data) {
    std::move(completion).Run();
    return;
  }

  writer_.Run(@[ @{UTTypePNG.identifier : png_data} ], WriteOptions(),
              std::move(completion));
}

void PasteboardService::StoreText(NSString* text,
                                  base::OnceClosure completion) {
  StoreTextWithOptions(text, WriteOptions(), std::move(completion));
}

void PasteboardService::StoreSensitiveText(NSString* text,
                                           base::OnceClosure completion) {
  StoreTextWithOptions(text, RestrictedWriteOptions(), std::move(completion));
}

void PasteboardService::StoreItem(NSDictionary<NSString*, id>* item,
                                  base::OnceClosure completion) {
  if (!item) {
    std::move(completion).Run();
    return;
  }

  writer_.Run(@[ [item copy] ], WriteOptions(), std::move(completion));
}

void PasteboardService::Clear(base::OnceClosure completion) {
  writer_.Run(@ [], PasteboardWriteOptions {}, std::move(completion));
}

void PasteboardService::StoreTextWithOptions(NSString* text,
                                             PasteboardWriteOptions options,
                                             base::OnceClosure completion) {
  if (!text) {
    Clear(std::move(completion));
    return;
  }

  NSDictionary<NSString*, id>* item = @{
    UTTypeUTF8PlainText.identifier : [text copy],
  };
  writer_.Run(@[ item ], options, std::move(completion));
}

PasteboardWriteOptions PasteboardService::WriteOptions() const {
  return is_off_the_record_ ? RestrictedWriteOptions()
                            : PasteboardWriteOptions{};
}
