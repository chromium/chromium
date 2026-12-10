// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/clipboard/clipboard_ios.h"

#import <UIKit/UIKit.h>

#include <string_view>

#include "base/apple/foundation_util.h"
#include "base/auto_reset.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/sys_string_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/types/optional_util.h"
#include "skia/ext/skia_utils_base.h"
#include "skia/ext/skia_utils_ios.h"
#include "ui/base/clipboard/clipboard_constants.h"
#include "ui/base/clipboard/clipboard_metrics.h"
#include "ui/base/clipboard/custom_data_helper.h"
#include "ui/gfx/image/image.h"

namespace ui {

namespace {

UIPasteboard* GetPasteboard() {
  UIPasteboard* pasteboard = [UIPasteboard generalPasteboard];
  return pasteboard;
}

NSData* GetDataWithTypeFromPasteboard(UIPasteboard* pasteboard,
                                      NSString* type) {
  CHECK(pasteboard, base::NotFatalUntil::M163);
  auto items = [pasteboard dataForPasteboardType:type inItemSet:nil];
  if (!items) {
    return nullptr;
  }
  return [items firstObject];
}

// Builds `UIPasteboard` write options honoring `privacy_types`.
NSDictionary<UIPasteboardOption, id>* BuildPasteboardOptions(
    uint32_t privacy_types) {
  NSMutableDictionary<UIPasteboardOption, id>* options =
      [NSMutableDictionary dictionary];
  if (privacy_types & Clipboard::PrivacyTypes::kNoCloudClipboard) {
    options[UIPasteboardOptionLocalOnly] = @YES;
  }
  if (privacy_types & Clipboard::PrivacyTypes::kNoLocalClipboardHistory) {
    // Setting a short expiration matches `ClipboardMac`'s mechanism for
    // preventing ephemeral/incognito data from persisting indefinitely.
    // Use `NSDate` directly rather than `base::Time::Now()` because
    // `UIPasteboardOptionExpirationDate` is evaluated out-of-process by
    // `pboardd` against real OS wall-clock time (not in-process mock time).
    options[UIPasteboardOptionExpirationDate] =
        [NSDate dateWithTimeIntervalSinceNow:ClipboardIOS::kPrivacyExpiration
                                                 .InSecondsF()];
  }
  return options;
}

}  // namespace

Clipboard* Clipboard::Create() {
  return new ClipboardIOS;
}

// ClipboardIOS implementation.
ClipboardIOS::ClipboardIOS() {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
}

ClipboardIOS::~ClipboardIOS() {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
}

void ClipboardIOS::OnPreShutdown() {}

// DataTransferEndpoint is not used on this platform.
void ClipboardIOS::GetSource(ClipboardBuffer buffer,
                             GetSourceCallback callback) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  std::move(callback).Run(std::nullopt);
}

const ClipboardSequenceNumberToken& ClipboardIOS::GetSequenceNumber(
    ClipboardBuffer buffer) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);

  NSInteger sequence_number = [GetPasteboard() changeCount];
  if (sequence_number != clipboard_sequence_.sequence_number) {
    // Generate a unique token associated with the current sequence number.
    clipboard_sequence_ = {sequence_number, ClipboardSequenceNumberToken()};
  }
  return clipboard_sequence_.token;
}

void ClipboardIOS::GetAllAvailableFormats(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    base::OnceCallback<void(base::flat_set<ClipboardFormatType>)> callback)
    const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);

  NSArray<NSDictionary<NSString*, id>*>* items = GetPasteboard().items;
  base::flat_set<ClipboardFormatType> formats;
  for (NSDictionary<NSString*, id>* item in items) {
    for (NSString* type in item) {
      std::string type_utf8 = base::SysNSStringToUTF8(type);
      if (base::IsStringASCII(type_utf8)) {
        formats.insert(ClipboardFormatType::Deserialize(type_utf8));
      }
    }
  }

  if (formats.contains(ClipboardFormatType::PngType()) ||
      formats.contains(ClipboardFormatType::BitmapType())) {
    formats.insert(ClipboardFormatType::PngType());
    formats.insert(ClipboardFormatType::BitmapType());
  }

  std::move(callback).Run(std::move(formats));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardIOS::GetStandardFormats(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    GetStandardFormatsCallback callback) const {
  auto get_standard_formats =
      [](GetStandardFormatsCallback callback,
         base::flat_set<ClipboardFormatType> available_formats) {
        std::vector<std::u16string> types;
        if (available_formats.contains(ClipboardFormatType::PlainTextType())) {
          types.push_back(kMimeTypePlainText16);
        }
        if (available_formats.contains(ClipboardFormatType::HtmlType())) {
          types.push_back(kMimeTypeHtml16);
        }
        if (available_formats.contains(ClipboardFormatType::SvgType())) {
          types.push_back(kMimeTypeSvg16);
        }
        if (available_formats.contains(ClipboardFormatType::RtfType())) {
          types.push_back(kMimeTypeRtf16);
        }
        if (available_formats.contains(ClipboardFormatType::FilenamesType())) {
          types.push_back(kMimeTypeUriList16);
        }
        std::move(callback).Run(std::move(types));
      };

  GetAllAvailableFormats(
      buffer, data_dst,
      base::BindOnce(get_standard_formats, std::move(callback)));
}

bool ClipboardIOS::IsMarkedByOriginatorAsConfidential() const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  return [GetPasteboard() containsPasteboardTypes:@[ kUTTypeConfidentialData ]
                                        inItemSet:nil];
}

void ClipboardIOS::Clear(ClipboardBuffer buffer) {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);

  [GetPasteboard() setItems:@[]];
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardIOS::ReadAvailableTypes(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    ReadAvailableTypesCallback callback) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  GetStandardFormats(
      buffer, data_dst,
      base::BindOnce(
          [](ReadAvailableTypesCallback callback,
             std::vector<std::u16string> types) {
            NSData* data = GetDataWithTypeFromPasteboard(
                GetPasteboard(),
                (NSString*)kUTTypeChromiumDataTransferCustomData);
            if (data) {
              ReadCustomDataTypes(base::apple::NSDataToSpan(data), &types);
            }
            std::move(callback).Run(std::move(types));
          },
          std::move(callback)));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardIOS::ReadText(ClipboardBuffer buffer,
                            const std::optional<DataTransferEndpoint>& data_dst,
                            ReadTextCallback callback) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kText);

  std::u16string result;
  NSData* data = GetDataWithTypeFromPasteboard(
      GetPasteboard(), ClipboardFormatType::PlainTextType().ToNSString());
  if (data) {
    NSString* contents = [[NSString alloc] initWithData:data
                                               encoding:NSUTF8StringEncoding];
    result.assign(base::SysNSStringToUTF16(contents));
  }
  std::move(callback).Run(std::move(result));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardIOS::ReadAsciiText(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    ReadAsciiTextCallback callback) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kText);

  std::string result;
  NSData* data = GetDataWithTypeFromPasteboard(
      GetPasteboard(), ClipboardFormatType::PlainTextType().ToNSString());
  if (data) {
    NSString* contents = [[NSString alloc] initWithData:data
                                               encoding:NSUTF8StringEncoding];
    result.assign(base::SysNSStringToUTF8(contents));
  }
  std::move(callback).Run(std::move(result));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardIOS::ReadHTML(ClipboardBuffer buffer,
                            const std::optional<DataTransferEndpoint>& data_dst,
                            ReadHtmlCallback callback) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kHtml);

  std::u16string markup;
  NSString* best_type = nil;
  for (NSString* type in @[
         ClipboardFormatType::HtmlType().ToNSString(),
         ClipboardFormatType::RtfType().ToNSString(),
         ClipboardFormatType::PlainTextType().ToNSString()
       ]) {
    if ([GetPasteboard() containsPasteboardTypes:@[ type ]]) {
      best_type = type;
      break;
    }
  }

  NSData* data = GetDataWithTypeFromPasteboard(GetPasteboard(), best_type);
  if (data) {
    NSString* contents = [[NSString alloc] initWithData:data
                                               encoding:NSUTF8StringEncoding];
    markup = base::SysNSStringToUTF16(contents);
  }

  uint32_t fragment_start = 0;
  CHECK_LE(markup.length(), std::numeric_limits<uint32_t>::max(),
           base::NotFatalUntil::M163);
  uint32_t fragment_end = static_cast<uint32_t>(markup.length());

  // TODO: src_url
  std::move(callback).Run(std::move(markup), GURL(), fragment_start,
                          fragment_end);
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardIOS::ReadSvg(ClipboardBuffer buffer,
                           const std::optional<DataTransferEndpoint>& data_dst,
                           ReadSvgCallback callback) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kSvg);

  std::u16string result;
  NSData* data = GetDataWithTypeFromPasteboard(
      GetPasteboard(), ClipboardFormatType::SvgType().ToNSString());
  if (data) {
    NSString* contents = [[NSString alloc] initWithData:data
                                               encoding:NSUTF8StringEncoding];
    result = base::SysNSStringToUTF16(contents);
  }
  std::move(callback).Run(std::move(result));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardIOS::ReadRTF(ClipboardBuffer buffer,
                           const std::optional<DataTransferEndpoint>& data_dst,
                           ReadRTFCallback callback) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kRtf);

  ReadData(ClipboardFormatType::RtfType(), data_dst, std::move(callback));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardIOS::ReadPng(ClipboardBuffer buffer,
                           const std::optional<DataTransferEndpoint>& data_dst,
                           ReadPngCallback callback) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kPng);

  std::move(callback).Run(ReadPngInternal(buffer, GetPasteboard()));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardIOS::ReadDataTransferCustomData(
    ClipboardBuffer buffer,
    const std::u16string& type,
    const std::optional<DataTransferEndpoint>& data_dst,
    ReadDataTransferCustomDataCallback callback) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kCustomData);

  std::u16string result;
  NSData* data = GetDataWithTypeFromPasteboard(
      GetPasteboard(), (NSString*)kUTTypeChromiumDataTransferCustomData);
  if (data) {
    if (std::optional<std::u16string> maybe_result =
            ReadCustomDataForType(base::apple::NSDataToSpan(data), type);
        maybe_result) {
      result = std::move(*maybe_result);
    }
  }
  std::move(callback).Run(std::move(result));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardIOS::ReadFilenames(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    ReadFilenamesCallback callback) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kFilenames);

  auto items = [GetPasteboard()
      dataForPasteboardType:ClipboardFormatType::FilenamesType().ToNSString()
                  inItemSet:nil];
  if (!items) {
    std::move(callback).Run({});
    return;
  }

  std::vector<ui::FileInfo> files;
  for (NSData* item : items) {
    if (item) {
      NSString* file_str = [[NSString alloc] initWithData:item
                                                 encoding:NSUTF8StringEncoding];
      NSURL* file_url = [NSURL URLWithString:file_str];
      files.emplace_back(
          base::apple::NSURLToFilePath(file_url),
          base::apple::NSStringToFilePath(file_url.lastPathComponent));
    }
  }
  std::move(callback).Run(std::move(files));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardIOS::ReadURL(const std::optional<DataTransferEndpoint>& data_dst,
                           ReadUrlCallback callback) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kUrl);

  std::string url;
  NSData* url_data = GetDataWithTypeFromPasteboard(
      GetPasteboard(), ClipboardFormatType::UrlType().ToNSString());
  if (url_data) {
    NSString* contents = [[NSString alloc] initWithData:url_data
                                               encoding:NSUTF8StringEncoding];
    url.assign(base::SysNSStringToUTF8(contents));
  }

  std::u16string title;
  NSData* title_data =
      GetDataWithTypeFromPasteboard(GetPasteboard(), kUTTypeUrlName);
  if (title_data) {
    NSString* contents = [[NSString alloc] initWithData:title_data
                                               encoding:NSUTF8StringEncoding];
    title.assign(base::SysNSStringToUTF16(contents));
  }
  ClipboardUrlInfo url_info;
  url_info.url = GURL(url);
  url_info.title = std::move(title);
  std::move(callback).Run(std::move(url_info));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardIOS::ReadData(const ClipboardFormatType& format,
                            const std::optional<DataTransferEndpoint>& data_dst,
                            ReadDataCallback callback) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kData);

  std::string result;
  NSData* data =
      GetDataWithTypeFromPasteboard(GetPasteboard(), format.ToNSString());
  if (data) {
    result.assign(base::as_string_view(base::apple::NSDataToSpan(data)));
  }
  std::move(callback).Run(std::move(result));
}

// |data_src| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardIOS::WritePortableAndPlatformRepresentations(
    ClipboardBuffer buffer,
    const ObjectMap& objects,
    const std::vector<RawData>& raw_objects,
    std::vector<Clipboard::PlatformRepresentation> platform_representations,
    std::unique_ptr<DataTransferEndpoint> data_src,
    uint32_t privacy_types) {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);

  base::AutoReset<NSMutableArray<NSMutableDictionary<NSString*, id>*>*>
      pending_items_reset(&pending_items_, [NSMutableArray array]);

  DispatchPlatformRepresentations(std::move(platform_representations));
  for (const auto& object : objects) {
    DispatchPortableRepresentation(object.second);
  }
  for (const auto& raw_object : raw_objects) {
    DispatchPortableRepresentation(raw_object);
  }

  if (privacy_types & Clipboard::PrivacyTypes::kNoDisplay) {
    for (NSMutableDictionary<NSString*, id>* item in pending_items_) {
      if (!item[kUTTypeConfidentialData]) {
        item[kUTTypeConfidentialData] = [NSData data];
      }
    }
  }

  NSDictionary<UIPasteboardOption, id>* options =
      pending_items_.count ? BuildPasteboardOptions(privacy_types) : @{};
  [GetPasteboard() setItems:pending_items_ options:options];
}

void ClipboardIOS::WriteText(std::string_view text) {
  NSDictionary<NSString*, id>* text_item = @{
    ClipboardFormatType::PlainTextType().ToNSString() :
        base::SysUTF8ToNSString(text)
  };
  AddPendingItem(text_item);
}

void ClipboardIOS::WriteHTML(std::string_view markup,
                             std::optional<std::string_view> /* source_url */) {
  // We need to mark it as utf-8. (see crbug.com/40759159)
  std::string html_fragment_str("<meta charset='utf-8'>");
  html_fragment_str += markup;
  NSString* html = base::SysUTF8ToNSString(html_fragment_str);

  NSDictionary<NSString*, id>* html_item =
      @{ClipboardFormatType::HtmlType().ToNSString() : html};
  AddPendingItem(html_item);
}

void ClipboardIOS::WriteSvg(std::string_view markup) {
  NSDictionary<NSString*, id>* svg_item = @{
    ClipboardFormatType::SvgType().ToNSString() :
        base::SysUTF8ToNSString(markup)
  };
  AddPendingItem(svg_item);
}

void ClipboardIOS::WriteRTF(std::string_view rtf) {
  WriteData(ClipboardFormatType::RtfType(), base::as_byte_span(rtf));
}

void ClipboardIOS::WriteFilenames(std::vector<ui::FileInfo> filenames) {
  if (filenames.empty()) {
    return;
  }

  NSString* file_url_type = ClipboardFormatType::FilenamesType().ToNSString();
  for (const auto& file : filenames) {
    NSURL* url = base::apple::FilePathToNSURL(file.path);
    AddPendingItem(@{file_url_type : url.absoluteString});
  }
}

void ClipboardIOS::WriteURLs(base::span<const ClipboardUrlInfo> url_infos) {
  // TODO(crbug.com/563067141): Write all URLs. Only the first one is written
  // for now.
  const auto& url_info = url_infos.front();
  NSDictionary<NSString*, id>* bookmarkItem = @{
    ClipboardFormatType::UrlType().ToNSString() :
        base::SysUTF8ToNSString(url_info.url.spec()),
    kUTTypeUrlName : base::SysUTF16ToNSString(url_info.title),
  };

  AddPendingItem(bookmarkItem);
}

// Write an extra flavor that signifies WebKit was the last to modify the
// pasteboard. This flavor has no data.
void ClipboardIOS::WriteWebSmartPaste() {
  NSDictionary<NSString*, id>* item = @{
    ClipboardFormatType::WebKitSmartPasteType().ToNSString() : [NSData data]
  };
  AddPendingItem(item);
}

void ClipboardIOS::WriteBitmap(const SkBitmap& bitmap) {
  // The bitmap type is sanitized to be N32 before we get here. The conversion
  // to a UIImage would not explode if we got this wrong, so this is not a
  // security CHECK.
  CHECK_EQ(bitmap.colorType(), kN32_SkColorType, base::NotFatalUntil::M163);

  base::apple::ScopedCFTypeRef<CGColorSpaceRef> color_space(
      CGColorSpaceCreateDeviceRGB());
  UIImage* image =
      skia::SkBitmapToUIImageWithColorSpace(bitmap, 1.0f, color_space.get());
  CHECK(image) << "SkBitmapToUIImageWithColorSpace failed";

  NSData* png_data = UIImagePNGRepresentation(image);
  if (!png_data) {
    return;
  }
  AddPendingItem(@{ClipboardFormatType::PngType().ToNSString() : png_data});
}

void ClipboardIOS::WriteData(const ClipboardFormatType& format,
                             base::span<const uint8_t> data) {
  NSDictionary<NSString*, id>* data_item = @{
    format.ToNSString() : [NSData dataWithBytes:data.data() length:data.size()]
  };
  AddPendingItem(data_item);
}

void ClipboardIOS::AddPendingItem(NSDictionary<NSString*, id>* item) {
  CHECK(pending_items_);
  if (pending_items_.count > 0) {
    NSMutableDictionary<NSString*, id>* primary_item = pending_items_[0];
    bool has_collision = false;
    for (NSString* key in item) {
      if (primary_item[key]) {
        has_collision = true;
        break;
      }
    }
    if (!has_collision) {
      [primary_item addEntriesFromDictionary:item];
      return;
    }
  }
  [pending_items_ addObject:[item mutableCopy]];
}

std::vector<uint8_t> ClipboardIOS::ReadPngInternal(
    ClipboardBuffer buffer,
    UIPasteboard* pasteboard) const {
  CHECK(CalledOnValidThread(), base::NotFatalUntil::M163);
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  CHECK(pasteboard, base::NotFatalUntil::M163);

  UIImage* image = pasteboard.image;
  if (!image) {
    return std::vector<uint8_t>();
  }

  NSData* png_data = UIImagePNGRepresentation(image);
  if (!png_data) {
    return std::vector<uint8_t>();
  }

  auto png_span = base::apple::NSDataToSpan(png_data);
  return std::vector<uint8_t>(png_span.begin(), png_span.end());
}

}  // namespace ui
