// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/shared/model/pasteboard/fake_pasteboard.h"

#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#import <memory>
#import <string>
#import <utility>

#import "base/apple/foundation_util.h"
#import "base/check.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "components/keyed_service/core/keyed_service.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "net/base/apple/url_conversions.h"

namespace {

// Extracts the `GURL` from a `PasteboardService::StoreURL` item (`UTTypeURL`
// holding a valid `NSURL` and `UTTypeUTF8PlainText` holding matching UTF-8
// `NSData`, with no extra keys). Returns `std::nullopt` if any key is missing,
// an unexpected key is present, a value has the wrong type, `ns_url` converts
// to an invalid `GURL`, or the UTF-8 data does not match `url.spec()`.
std::optional<GURL> ExtractURLItem(NSDictionary<NSString*, id>* item) {
  if (item.count != 2u) {
    return std::nullopt;
  }
  NSURL* ns_url = base::apple::ObjCCast<NSURL>(item[UTTypeURL.identifier]);
  NSData* plain_text_data =
      base::apple::ObjCCast<NSData>(item[UTTypeUTF8PlainText.identifier]);
  if (!ns_url || !plain_text_data) {
    return std::nullopt;
  }
  GURL url = net::GURLWithNSURL(ns_url);
  if (!url.is_valid()) {
    return std::nullopt;
  }
  const std::string& spec = url.spec();
  NSData* expected_data = [NSData dataWithBytes:spec.data() length:spec.size()];
  if (![plain_text_data isEqualToData:expected_data]) {
    return std::nullopt;
  }
  return url;
}

}  // namespace

FakePasteboard::TextAndURL::TextAndURL(NSString* text, GURL url)
    : text([text copy]), url(std::move(url)) {}

FakePasteboard::TextAndURL::TextAndURL(const TextAndURL&) = default;

FakePasteboard::TextAndURL& FakePasteboard::TextAndURL::operator=(
    const TextAndURL&) = default;

FakePasteboard::TextAndURL::TextAndURL(TextAndURL&&) noexcept = default;

FakePasteboard::TextAndURL& FakePasteboard::TextAndURL::operator=(
    TextAndURL&&) noexcept = default;

FakePasteboard::TextAndURL::~TextAndURL() = default;

FakePasteboard::FakePasteboard() : items_(@[]) {}

FakePasteboard::~FakePasteboard() = default;

PasteboardService::WriteItemsCallback FakePasteboard::Callback() {
  return base::BindRepeating(&FakePasteboard::WriteToFake,
                             weak_factory_.GetWeakPtr(),
                             std::optional<bool>(std::nullopt));
}

PasteboardService FakePasteboard::CreateService() {
  return PasteboardService(
      /*is_off_the_record=*/false,
      base::BindRepeating(&FakePasteboard::WriteToFake,
                          weak_factory_.GetWeakPtr(),
                          std::optional<bool>(false)));
}

KeyedServiceTestingFactoryIOS FakePasteboard::GetTestingFactory() {
  return base::BindOnce(&FakePasteboard::BuildService,
                        weak_factory_.GetWeakPtr());
}

void FakePasteboard::Reset() {
  write_count_ = 0;
  items_ = @[];
  last_options_ = std::nullopt;
  last_is_off_the_record_ = std::nullopt;
}

std::optional<GURL> FakePasteboard::StoredURL() const {
  if (items_.count != 1u) {
    return std::nullopt;
  }
  return ExtractURLItem(items_[0]);
}

std::optional<std::vector<GURL>> FakePasteboard::StoredURLs() const {
  if (items_.count == 0u) {
    return std::nullopt;
  }
  std::vector<GURL> result;
  result.reserve(items_.count);
  for (NSDictionary<NSString*, id>* item in items_) {
    std::optional<GURL> url = ExtractURLItem(item);
    if (!url.has_value()) {
      return std::nullopt;
    }
    result.push_back(std::move(*url));
  }
  return result;
}

NSString* FakePasteboard::StoredText() const {
  if (items_.count != 1u || items_[0].count != 1u) {
    return nil;
  }
  return base::apple::ObjCCast<NSString>(
      items_[0][UTTypeUTF8PlainText.identifier]);
}

std::optional<FakePasteboard::TextAndURL> FakePasteboard::StoredTextAndURL()
    const {
  if (items_.count != 2u) {
    return std::nullopt;
  }
  std::optional<GURL> url = ExtractURLItem(items_[0]);
  if (!url.has_value()) {
    return std::nullopt;
  }
  NSDictionary<NSString*, id>* text_item = items_[1];
  if (text_item.count != 2u) {
    return std::nullopt;
  }
  NSString* text =
      base::apple::ObjCCast<NSString>(text_item[UTTypeText.identifier]);
  NSData* plain_text_data =
      base::apple::ObjCCast<NSData>(text_item[UTTypeUTF8PlainText.identifier]);
  if (!text || !plain_text_data) {
    return std::nullopt;
  }
  NSData* expected_data = [text dataUsingEncoding:NSUTF8StringEncoding];
  if (!expected_data || ![plain_text_data isEqualToData:expected_data]) {
    return std::nullopt;
  }
  return TextAndURL(text, std::move(*url));
}

// static
std::unique_ptr<KeyedService> FakePasteboard::BuildService(
    base::WeakPtr<FakePasteboard> fake_pasteboard,
    ProfileIOS& profile) {
  const bool is_off_the_record = profile.IsOffTheRecord();
  return std::make_unique<PasteboardService>(
      is_off_the_record,
      base::BindRepeating(&FakePasteboard::WriteToFake,
                          std::move(fake_pasteboard),
                          std::optional<bool>(is_off_the_record)));
}

// static
void FakePasteboard::WriteToFake(base::WeakPtr<FakePasteboard> fake_pasteboard,
                                 std::optional<bool> is_off_the_record,
                                 NSArray<NSDictionary<NSString*, id>*>* items,
                                 PasteboardWriteOptions options,
                                 base::OnceClosure completion) {
  CHECK(items);
  if (fake_pasteboard) {
    fake_pasteboard->RecordWrite(is_off_the_record, items, options);
  }
  std::move(completion).Run();
}

void FakePasteboard::RecordWrite(std::optional<bool> is_off_the_record,
                                 NSArray<NSDictionary<NSString*, id>*>* items,
                                 PasteboardWriteOptions options) {
  ++write_count_;
  last_is_off_the_record_ = is_off_the_record;
  items_ = [items copy];
  last_options_ = options;
}
