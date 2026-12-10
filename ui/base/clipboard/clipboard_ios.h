// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef UI_BASE_CLIPBOARD_CLIPBOARD_IOS_H_
#define UI_BASE_CLIPBOARD_CLIPBOARD_IOS_H_

#import <Foundation/Foundation.h>

#include <string_view>

#include "base/component_export.h"
#include "base/containers/span.h"
#include "base/time/time.h"
#include "ui/base/clipboard/clipboard.h"

@class UIPasteboard;

namespace ui {

class COMPONENT_EXPORT(UI_BASE_CLIPBOARD) ClipboardIOS : public Clipboard {
 public:
  // Expiration duration applied when `PrivacyTypes::kNoLocalClipboardHistory`
  // is requested, matching `ClipboardMac`.
  static constexpr base::TimeDelta kPrivacyExpiration = base::Minutes(5);

  ClipboardIOS(const ClipboardIOS&) = delete;
  ClipboardIOS& operator=(const ClipboardIOS&) = delete;

 private:
  friend class Clipboard;
  friend class ClipboardIOSTest;

  ClipboardIOS();
  ~ClipboardIOS() override;

  // Clipboard overrides:
  void OnPreShutdown() override;
  void GetSource(ClipboardBuffer buffer,
                 GetSourceCallback callback) const override;
  const ClipboardSequenceNumberToken& GetSequenceNumber(
      ClipboardBuffer buffer) const override;
  void GetStandardFormats(ClipboardBuffer buffer,
                          const std::optional<DataTransferEndpoint>& data_dst,
                          GetStandardFormatsCallback callback) const override;
  void GetAllAvailableFormats(
      ClipboardBuffer buffer,
      const std::optional<DataTransferEndpoint>& data_dst,
      base::OnceCallback<void(base::flat_set<ClipboardFormatType>)> callback)
      const override;
  bool IsMarkedByOriginatorAsConfidential() const override;

  void Clear(ClipboardBuffer buffer) override;

  void ReadAvailableTypes(ClipboardBuffer buffer,
                          const std::optional<DataTransferEndpoint>& data_dst,
                          ReadAvailableTypesCallback callback) const override;
  void ReadText(ClipboardBuffer buffer,
                const std::optional<DataTransferEndpoint>& data_dst,
                ReadTextCallback callback) const override;
  void ReadAsciiText(ClipboardBuffer buffer,
                     const std::optional<DataTransferEndpoint>& data_dst,
                     ReadAsciiTextCallback callback) const override;
  void ReadHTML(ClipboardBuffer buffer,
                const std::optional<DataTransferEndpoint>& data_dst,
                ReadHtmlCallback callback) const override;
  void ReadSvg(ClipboardBuffer buffer,
               const std::optional<DataTransferEndpoint>& data_dst,
               ReadSvgCallback callback) const override;
  void ReadRTF(ClipboardBuffer buffer,
               const std::optional<DataTransferEndpoint>& data_dst,
               ReadRTFCallback callback) const override;
  void ReadPng(ClipboardBuffer buffer,
               const std::optional<DataTransferEndpoint>& data_dst,
               ReadPngCallback callback) const override;
  void ReadDataTransferCustomData(
      ClipboardBuffer buffer,
      const std::u16string& type,
      const std::optional<DataTransferEndpoint>& data_dst,
      ReadDataTransferCustomDataCallback callback) const override;
  void ReadFilenames(ClipboardBuffer buffer,
                     const std::optional<DataTransferEndpoint>& data_dst,
                     ReadFilenamesCallback callback) const override;
  void ReadURL(const std::optional<DataTransferEndpoint>& data_dst,
               ReadUrlCallback callback) const override;
  void ReadData(const ClipboardFormatType& format,
                const std::optional<DataTransferEndpoint>& data_dst,
                ReadDataCallback callback) const override;

  void WritePortableAndPlatformRepresentations(
      ClipboardBuffer buffer,
      const ObjectMap& objects,
      const std::vector<RawData>& raw_objects,
      std::vector<Clipboard::PlatformRepresentation> platform_representations,
      std::unique_ptr<DataTransferEndpoint> data_src,
      uint32_t privacy_types) override;
  void WriteText(std::string_view text) override;
  void WriteHTML(std::string_view markup,
                 std::optional<std::string_view> source_url) override;
  void WriteSvg(std::string_view markup) override;
  void WriteRTF(std::string_view rtf) override;
  void WriteFilenames(std::vector<ui::FileInfo> filenames) override;
  void WriteURLs(base::span<const ClipboardUrlInfo> url_infos) override;
  void WriteWebSmartPaste() override;
  void WriteBitmap(const SkBitmap& bitmap) override;
  void WriteData(const ClipboardFormatType& format,
                 base::span<const uint8_t> data) override;

  // Merges `item` into the primary pending pasteboard item when keys do not
  // collide, or appends a new pending item dictionary otherwise (e.g., multiple
  // files in `WriteFilenames()`).
  void AddPendingItem(NSDictionary<NSString*, id>* item);

  std::vector<uint8_t> ReadPngInternal(ClipboardBuffer buffer,
                                       UIPasteboard* pasteboard) const;

  // Mapping of OS-provided sequence number to a unique token.
  mutable struct {
    NSInteger sequence_number;
    ClipboardSequenceNumberToken token;
  } clipboard_sequence_;

  // Items staged during `WritePortableAndPlatformRepresentations()` before
  // committing in a single `-[UIPasteboard setItems:options:]` call.
  NSMutableArray<NSMutableDictionary<NSString*, id>*>* pending_items_ = nil;
};

}  // namespace ui

#endif  // UI_BASE_CLIPBOARD_CLIPBOARD_IOS_H_
