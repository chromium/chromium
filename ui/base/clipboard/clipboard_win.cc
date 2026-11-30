// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Many of these functions are based on those found in
// webkit/port/platform/PasteboardWin.cpp

#include "ui/base/clipboard/clipboard_win.h"

#include <objidl.h>
#include <shellapi.h>
#include <shlobj.h>

#include <climits>
#include <cstdint>
#include <cstdlib>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/i18n/encoding_detection.h"
#include "base/i18n/icu_string_conversions.h"
#include "base/json/json_writer.h"
#include "base/lazy_instance.h"
#include "base/notreached.h"
#include "base/numerics/safe_conversions.h"
#include "base/numerics/safe_math.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/sys_string_conversions.h"
#include "base/strings/utf_offset_string_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/current_thread.h"
#include "base/task/task_traits.h"
#include "base/task/thread_pool.h"
#include "base/types/optional_util.h"
#include "base/values.h"
#include "base/win/message_window.h"
#include "base/win/scoped_gdi_object.h"
#include "base/win/scoped_hdc.h"
#include "base/win/scoped_hglobal.h"
#include "clipboard_util.h"
#include "net/base/filename_util.h"
#include "skia/ext/skia_utils_base.h"
#include "skia/ext/skia_utils_win.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/clipboard/clipboard_constants.h"
#include "ui/base/clipboard/clipboard_metrics.h"
#include "ui/base/clipboard/clipboard_monitor.h"
#include "ui/base/clipboard/clipboard_util.h"
#include "ui/base/clipboard/clipboard_util_win.h"
#include "ui/base/clipboard/custom_data_helper.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/ui_base_features.h"
#include "ui/gfx/canvas.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/size.h"
#include "url/gurl.h"

namespace ui {

namespace {

// A scoper to impersonate the anonymous token and revert when leaving scope
class AnonymousImpersonator {
 public:
  AnonymousImpersonator() {
    must_revert_ = ::ImpersonateAnonymousToken(::GetCurrentThread());
  }
  AnonymousImpersonator(const AnonymousImpersonator&) = delete;
  AnonymousImpersonator& operator=(const AnonymousImpersonator&) = delete;
  ~AnonymousImpersonator() {
    if (must_revert_)
      ::RevertToSelf();
  }

 private:
  BOOL must_revert_;
};

// A scoper to manage acquiring and automatically releasing the clipboard.
class ScopedClipboard {
 public:
  ScopedClipboard() : opened_(false) { }

  ~ScopedClipboard() {
    if (opened_)
      Release();
  }

  bool Acquire(HWND owner) {
    // On UI thread, an owner HWND is expected for proper clipboard ownership.
    // On worker threads, nullptr is acceptable for read-only clipboard access.
    CHECK(!base::CurrentUIThread::IsSet() || owner != nullptr);

    const int kMaxAttemptsToOpenClipboard = 5;

    CHECK(!opened_);

    // Attempt to open the clipboard, which will acquire the Windows clipboard
    // lock.  This may fail if another process currently holds this lock.
    // We're willing to try a few times in the hopes of acquiring it.
    //
    // This turns out to be an issue when using remote desktop because the
    // rdpclip.exe process likes to read what we've written to the clipboard and
    // send it to the RDP client.  If we open and close the clipboard in quick
    // succession, we might be trying to open it while rdpclip.exe has it open,
    // See Bug 815425.
    //
    // In fact, we believe we'll only spin this loop over remote desktop.  In
    // normal situations, the user is initiating clipboard operations and there
    // shouldn't be contention.

    for (int attempts = 0; attempts < kMaxAttemptsToOpenClipboard; ++attempts) {
      if (::OpenClipboard(owner)) {
        opened_ = true;
        return true;
      }

      // If we didn't manage to open the clipboard, sleep a bit and be hopeful.
      ::Sleep(5);
    }

    // We failed to acquire the clipboard.
    return false;
  }

  void Release() {
    CHECK(opened_);
    // Impersonate the anonymous token during the call to CloseClipboard
    // This prevents Windows 8+ capturing the broker's access token which
    // could be accessed by lower-privileges chrome processes leading to
    // a risk of EoP
    AnonymousImpersonator impersonator;
    ::CloseClipboard();
    opened_ = false;
  }

 private:
  bool opened_;
};

bool ClipboardOwnerWndProc(UINT message,
                           WPARAM wparam,
                           LPARAM lparam,
                           LRESULT* result) {
  switch (message) {
  case WM_RENDERFORMAT:
    // This message comes when SetClipboardData was sent a null data handle
    // and now it's come time to put the data on the clipboard.
    // We always set data, so there isn't a need to actually do anything here.
    break;
  case WM_RENDERALLFORMATS:
    // This message comes when SetClipboardData was sent a null data handle
    // and now this application is about to quit, so it must put data on
    // the clipboard before it exits.
    // We always set data, so there isn't a need to actually do anything here.
    break;
  case WM_DRAWCLIPBOARD:
    break;
  case WM_DESTROY:
    break;
  case WM_CHANGECBCHAIN:
    break;
  case WM_CLIPBOARDUPDATE:
    ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
    break;
  default:
    return false;
  }

  *result = 0;
  return true;
}

template <typename charT>
HGLOBAL CreateGlobalData(const std::basic_string<charT>& str) {
  HGLOBAL data =
    ::GlobalAlloc(GMEM_MOVEABLE, ((str.size() + 1) * sizeof(charT)));
  if (data) {
    charT* raw_data = static_cast<charT*>(::GlobalLock(data));
    UNSAFE_TODO(memcpy(raw_data, str.data(), str.size() * sizeof(charT)));
    UNSAFE_TODO(raw_data[str.size()] = '\0');
    ::GlobalUnlock(data);
  }
  return data;
}

bool BitmapHasInvalidPremultipliedColors(const SkPixmap& pixmap) {
  for (int x = 0; x < pixmap.width(); ++x) {
    for (int y = 0; y < pixmap.height(); ++y) {
      uint32_t pixel = *pixmap.addr32(x, y);
      if (SkColorGetR(pixel) > SkColorGetA(pixel) ||
          SkColorGetG(pixel) > SkColorGetA(pixel) ||
          SkColorGetB(pixel) > SkColorGetA(pixel))
        return true;
    }
  }
  return false;
}

void MakeBitmapOpaque(SkPixmap* pixmap) {
  for (int x = 0; x < pixmap->width(); ++x) {
    for (int y = 0; y < pixmap->height(); ++y) {
      *pixmap->writable_addr32(x, y) =
          SkColorSetA(*pixmap->addr32(x, y), SK_AlphaOPAQUE);
    }
  }
}

template <typename StringType>
void TrimAfterNull(StringType* result) {
  // Text copied to the clipboard may explicitly contain null characters that
  // should be ignored, depending on the application that does the copying.
  constexpr typename StringType::value_type kNull = 0;
  size_t pos = result->find_first_of(kNull);
  if (pos != StringType::npos)
    result->resize(pos);
}

bool ReadFilenamesAvailable() {
  return ::IsClipboardFormatAvailable(
             ClipboardFormatType::CFHDropType().ToFormatEtc().cfFormat) ||
         ::IsClipboardFormatAvailable(
             ClipboardFormatType::FilenameType().ToFormatEtc().cfFormat) ||
         ::IsClipboardFormatAvailable(
             ClipboardFormatType::FilenameAType().ToFormatEtc().cfFormat);
}

// Limit the size of clipboard data to 256 MiB to prevent allocation failures.
// See https://crbug.com/1164680.
constexpr auto kMaxClipboardSize = base::MiB(256);

// A DIB scanline is padded up to a whole number of 4-byte (32-bit DWORD)
// boundaries, so its byte length depends on this alignment rather than on
// width * bytes-per-pixel alone.
constexpr size_t kDibRowAlignmentBits = 32;
constexpr size_t kDibRowAlignmentBytes = 4;

HANDLE GetClipboardDataWithLimit(UINT format) {
  HANDLE data = ::GetClipboardData(format);
  if (!data) {
    return nullptr;
  }

  if (::GlobalSize(data) > kMaxClipboardSize.InBytes()) {
    return nullptr;
  }

  return data;
}

}  // namespace

// Clipboard factory method.
// static
Clipboard* Clipboard::Create() {
  return new ClipboardWin;
}

// ClipboardWin implementation.
ClipboardWin::ClipboardWin() {
  if (base::CurrentUIThread::IsSet())
    clipboard_owner_ = std::make_unique<base::win::MessageWindow>();

  ui::ClipboardMonitor::GetInstance()->SetNotifier(this);

  if (base::FeatureList::IsEnabled(features::kNonBlockingOsClipboardReads)) {
    worker_task_runner_ = base::ThreadPool::CreateSequencedTaskRunner(
        {base::MayBlock(), base::TaskPriority::USER_BLOCKING});
  }
}

ClipboardWin::~ClipboardWin() {
  if (ui::ClipboardMonitor::GetInstance()->GetNotifier() == this) {
    ui::ClipboardMonitor::GetInstance()->SetNotifier(nullptr);
  }
  if (monitoring_clipboard_changes_) {
    StopNotifying();
  }
}

void ClipboardWin::OnPreShutdown() {}

void ClipboardWin::GetSource(ClipboardBuffer buffer,
                             GetSourceCallback callback) const {
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);

  ScopedClipboard clipboard;
  if (!clipboard.Acquire(GetClipboardWindow())) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  HANDLE data = GetClipboardDataWithLimit(
      ClipboardFormatType::InternalSourceUrlType().ToFormatEtc().cfFormat);
  if (!data) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  std::string source_string;
  source_string.assign(static_cast<const char*>(::GlobalLock(data)),
                       ::GlobalSize(data));
  ::GlobalUnlock(data);
  TrimAfterNull(&source_string);

  GURL source_url(source_string);
  if (!source_url.is_valid()) {
    std::move(callback).Run(std::nullopt);
    return;
  }

  std::move(callback).Run(DataTransferEndpoint(std::move(source_url)));
}

const ClipboardSequenceNumberToken& ClipboardWin::GetSequenceNumber(
    ClipboardBuffer buffer) const {
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);

  DWORD sequence_number = ::GetClipboardSequenceNumber();
  if (sequence_number != clipboard_sequence_.sequence_number) {
    // Generate a unique token associated with the current sequence number.
    clipboard_sequence_ = {sequence_number, ClipboardSequenceNumberToken()};
  }
  return clipboard_sequence_.token;
}

void ClipboardWin::GetAllAvailableFormats(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    base::OnceCallback<void(base::flat_set<ClipboardFormatType>)> callback)
    const {
  ReadAsync(base::BindOnce(&ClipboardWin::GetAllAvailableFormatsInternal,
                           buffer, data_dst),
            std::move(callback));
}

// static
base::flat_set<ClipboardFormatType>
ClipboardWin::GetAllAvailableFormatsInternal(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    HWND owner_window) {
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  base::flat_set<ClipboardFormatType> types;

  // Acquire the clipboard to safely enumerate formats.
  ScopedClipboard clipboard;
  if (!clipboard.Acquire(owner_window)) {
    return types;
  }

  // 1. Enumerate all formats to capture custom formats.
  // Dynamically registered formats on Windows are in the range 0xC000 - 0xFFFF.
  UINT cf_format = 0;
  while ((cf_format = ::EnumClipboardFormats(cf_format)) != 0) {
    if (cf_format >= 0xC000) {
      wchar_t format_name[256];
      int len = ::GetClipboardFormatNameW(cf_format, format_name,
                                          std::size(format_name));
      if (len > 0) {
        std::string name_utf8 =
            base::WideToUTF8(std::wstring_view(format_name, len));
        if (base::IsStringASCII(name_utf8)) {
          types.insert(ClipboardFormatType::CustomPlatformType(name_utf8));
        }
      }
    }
  }

  // 2. Explicitly map known standard/semantic formats.
  // This guarantees that Chromium's semantic fallbacks (e.g. Images, Filenames)
  // are accurately populated regardless of exact string names or OS versions.
  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::PlainTextType().ToFormatEtc().cfFormat)) {
    types.insert(ClipboardFormatType::PlainTextType());
  }
  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::PlainTextAType().ToFormatEtc().cfFormat)) {
    types.insert(ClipboardFormatType::PlainTextAType());
  }
  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::HtmlType().ToFormatEtc().cfFormat)) {
    types.insert(ClipboardFormatType::HtmlType());
  }
  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::SvgType().ToFormatEtc().cfFormat)) {
    types.insert(ClipboardFormatType::SvgType());
  }
  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::RtfType().ToFormatEtc().cfFormat)) {
    types.insert(ClipboardFormatType::RtfType());
  }
  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::UrlType().ToFormatEtc().cfFormat)) {
    types.insert(ClipboardFormatType::UrlType());
  }
  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::UrlAType().ToFormatEtc().cfFormat)) {
    types.insert(ClipboardFormatType::UrlAType());
  }

  // Images: Chrome retrieves an image from the clipboard as either a bitmap
  // or PNG.
  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::PngType().ToFormatEtc().cfFormat) ||
      ::IsClipboardFormatAvailable(
          ClipboardFormatType::BitmapType().ToFormatEtc().cfFormat)) {
    types.insert(ClipboardFormatType::PngType());
    types.insert(ClipboardFormatType::BitmapType());
  }

  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::WebKitSmartPasteType().ToFormatEtc().cfFormat)) {
    types.insert(ClipboardFormatType::WebKitSmartPasteType());
  }
  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::WebCustomFormatMap().ToFormatEtc().cfFormat)) {
    types.insert(ClipboardFormatType::WebCustomFormatMap());
  }
  if (::IsClipboardFormatAvailable(ClipboardFormatType::DataTransferCustomType()
                                       .ToFormatEtc()
                                       .cfFormat)) {
    types.insert(ClipboardFormatType::DataTransferCustomType());
  }

  // Filenames: Chrome retrieves files from several potential Windows drop
  // formats.
  if (ReadFilenamesAvailable()) {
    types.insert(ClipboardFormatType::FilenameType());
    types.insert(ClipboardFormatType::FilenamesType());
  }

  return types;
}

void ClipboardWin::Clear(ClipboardBuffer buffer) {
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  {
    ScopedClipboard clipboard;
    if (!clipboard.Acquire(GetClipboardWindow())) {
      return;
    }

    ::EmptyClipboard();
  }

  // When monitoring clipboard from OS, upon clipboard change, the platform
  // sends WM_CLIPBOARDUPDATE message during which we already notify
  // the ClipboardMonitor of the clipboard data change.
  if (!monitoring_clipboard_changes_) {
    // This call must happen after `clipboard`'s destructor so that observers
    // are notified after the seqno has changed.
    ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
  }
}

void ClipboardWin::GetStandardFormats(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    GetStandardFormatsCallback callback) const {
  ReadAsync(base::BindOnce(
                [](ClipboardBuffer buffer,
                   const std::optional<DataTransferEndpoint>& data_dst,
                   HWND owner_window) {
                  return GetStandardFormatsInternal(buffer, data_dst);
                },
                buffer, data_dst),
            std::move(callback));
}

// static
// |data_dst| is not used, but is kept as it may be used in the future.
std::vector<std::u16string> ClipboardWin::GetStandardFormatsInternal(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst) {
  std::vector<std::u16string> types;
  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::PlainTextAType().ToFormatEtc().cfFormat)) {
    types.push_back(kMimeTypePlainText16);
  }
  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::HtmlType().ToFormatEtc().cfFormat)) {
    types.push_back(kMimeTypeHtml16);
  }
  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::SvgType().ToFormatEtc().cfFormat)) {
    types.push_back(kMimeTypeSvg16);
  }
  if (::IsClipboardFormatAvailable(
          ClipboardFormatType::RtfType().ToFormatEtc().cfFormat)) {
    types.push_back(kMimeTypeRtf16);
  }
  if (::IsClipboardFormatAvailable(CF_DIB)) {
    types.push_back(kMimeTypePng16);
  }
  if (ReadFilenamesAvailable()) {
    types.push_back(kMimeTypeUriList16);
  }
  return types;
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardWin::ReadText(ClipboardBuffer buffer,
                            const std::optional<DataTransferEndpoint>& data_dst,
                            ReadTextCallback callback) const {
  ReadAsync(base::BindOnce(&ClipboardWin::ReadTextInternal, buffer, data_dst),
            std::move(callback));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardWin::ReadAsciiText(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    ReadAsciiTextCallback callback) const {
  ReadAsync(
      base::BindOnce(&ClipboardWin::ReadAsciiTextInternal, buffer, data_dst),
      std::move(callback));
}

void ClipboardWin::ReadAvailableTypes(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    ReadAvailableTypesCallback callback) const {
  ReadAsync(base::BindOnce(&ClipboardWin::ReadAvailableTypesInternal, buffer,
                           data_dst),
            std::move(callback));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardWin::ReadHTML(ClipboardBuffer buffer,
                            const std::optional<DataTransferEndpoint>& data_dst,
                            ReadHtmlCallback callback) const {
  ReadAsync(base::BindOnce(
                [](ClipboardBuffer buffer,
                   const std::optional<DataTransferEndpoint>& data_dst,
                   HWND owner_window) {
                  ReadHTMLResult result;
                  ReadHTMLInternal(owner_window, buffer, data_dst,
                                   &result.markup, &result.src_url,
                                   &result.fragment_start,
                                   &result.fragment_end);
                  return result;
                },
                buffer, data_dst),
            base::BindOnce(
                [](ReadHtmlCallback callback, ReadHTMLResult result) {
                  std::move(callback).Run(
                      std::move(result.markup), GURL(result.src_url),
                      result.fragment_start, result.fragment_end);
                },
                std::move(callback)));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardWin::ReadSvg(ClipboardBuffer buffer,
                           const std::optional<DataTransferEndpoint>& data_dst,
                           ReadSvgCallback callback) const {
  ReadAsync(base::BindOnce(&ClipboardWin::ReadSvgInternal, buffer, data_dst),
            std::move(callback));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardWin::ReadRTF(ClipboardBuffer buffer,
                           const std::optional<DataTransferEndpoint>& data_dst,
                           ReadRTFCallback callback) const {
  ReadAsync(base::BindOnce(&ClipboardWin::ReadRTFInternal, buffer, data_dst),
            std::move(callback));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardWin::ReadDataTransferCustomData(
    ClipboardBuffer buffer,
    const std::u16string& type,
    const std::optional<DataTransferEndpoint>& data_dst,
    ReadDataTransferCustomDataCallback callback) const {
  ReadAsync(base::BindOnce(&ClipboardWin::ReadDataTransferCustomDataInternal,
                           buffer, type, data_dst),
            std::move(callback));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardWin::ReadData(const ClipboardFormatType& format,
                            const std::optional<DataTransferEndpoint>& data_dst,
                            ReadDataCallback callback) const {
  ReadAsync(base::BindOnce(&ClipboardWin::ReadDataInternal, format, data_dst),
            std::move(callback));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardWin::ReadFilenames(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    ReadFilenamesCallback callback) const {
  ReadAsync(
      base::BindOnce(ClipboardWin::ReadFilenamesInternal, buffer, data_dst),
      std::move(callback));
}

// static
// |data_dst| is not used, but is kept as it may be used in the future.
std::vector<std::u16string> ClipboardWin::ReadAvailableTypesInternal(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    HWND owner_window) {
  std::vector<std::u16string> types =
      GetStandardFormatsInternal(buffer, data_dst);

  // Read the custom type only if it's present on the clipboard.
  // See crbug.com/1477344 for details.
  if (!::IsClipboardFormatAvailable(
          ClipboardFormatType::DataTransferCustomType()
              .ToFormatEtc()
              .cfFormat)) {
    return types;
  }
  // Acquire the clipboard to read DataTransferCustomType types.
  ScopedClipboard clipboard;
  if (!clipboard.Acquire(owner_window)) {
    return types;
  }

  HANDLE hdata = GetClipboardDataWithLimit(
      ClipboardFormatType::DataTransferCustomType().ToFormatEtc().cfFormat);
  if (!hdata) {
    return types;
  }

  base::win::ScopedHGlobal<const uint8_t*> locked_data(hdata);
  ReadCustomDataTypes(locked_data, &types);

  return types;
}

// static
// |data_dst| is not used, but is kept as it may be used in the future.
std::u16string ClipboardWin::ReadTextInternal(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    HWND owner_window) {
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kText);

  std::u16string result;

  // Acquire the clipboard.
  ScopedClipboard clipboard;
  if (!clipboard.Acquire(owner_window)) {
    return result;
  }

  HANDLE data = GetClipboardDataWithLimit(CF_UNICODETEXT);
  if (!data) {
    return result;
  }

  result.assign(static_cast<const char16_t*>(::GlobalLock(data)),
                ::GlobalSize(data) / sizeof(char16_t));
  ::GlobalUnlock(data);
  TrimAfterNull(&result);
  return result;
}

// static
// |data_dst| is not used, but is kept as it may be used in the future.
std::string ClipboardWin::ReadAsciiTextInternal(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    HWND owner_window) {
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kText);
  std::string result;

  // Acquire the clipboard.
  ScopedClipboard clipboard;
  if (!clipboard.Acquire(owner_window)) {
    return result;
  }

  HANDLE data = GetClipboardDataWithLimit(CF_TEXT);
  if (!data)
    return result;

  result.assign(static_cast<const char*>(::GlobalLock(data)),
                ::GlobalSize(data));
  ::GlobalUnlock(data);
  TrimAfterNull(&result);
  return result;
}

// static
// |data_dst| is not used, but is kept as it may be used in the future.
void ClipboardWin::ReadHTMLInternal(
    HWND owner_window,
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    std::u16string* markup,
    std::string* src_url,
    uint32_t* fragment_start,
    uint32_t* fragment_end) {
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kHtml);

  markup->clear();
  // TODO(dcheng): Remove these checks, I don't think they should be optional.
  CHECK(src_url, base::NotFatalUntil::M163);
  if (src_url)
    src_url->clear();
  *fragment_start = 0;
  *fragment_end = 0;

  // Acquire the clipboard.
  ScopedClipboard clipboard;
  if (!clipboard.Acquire(owner_window)) {
    return;
  }

  HANDLE data = GetClipboardDataWithLimit(
      ClipboardFormatType::HtmlType().ToFormatEtc().cfFormat);
  if (!data)
    return;

  std::string cf_html(static_cast<const char*>(::GlobalLock(data)),
                      ::GlobalSize(data));
  ::GlobalUnlock(data);
  TrimAfterNull(&cf_html);

  size_t html_start = std::string::npos;
  size_t start_index = std::string::npos;
  size_t end_index = std::string::npos;
  clipboard_util::CFHtmlExtractMetadata(cf_html, src_url, &html_start,
                                        &start_index, &end_index);

  // This might happen if the contents of the clipboard changed and CF_HTML is
  // no longer available.
  if (start_index == std::string::npos ||
      end_index == std::string::npos ||
      html_start == std::string::npos)
    return;

  if (start_index < html_start || end_index < start_index)
    return;

  std::vector<size_t> offsets = {start_index - html_start,
                                 end_index - html_start};
  markup->assign(base::UTF8ToUTF16AndAdjustOffsets(
      UNSAFE_TODO(cf_html.data() + html_start), &offsets));
  // Ensure the Fragment points within the string; see https://crbug.com/607181.
  size_t end = std::min(offsets[1], markup->length());
  *fragment_start = base::checked_cast<uint32_t>(std::min(offsets[0], end));
  *fragment_end = base::checked_cast<uint32_t>(end);
}

// static
// |data_dst| is not used, but is kept as it may be used in the future.
std::u16string ClipboardWin::ReadSvgInternal(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    HWND owner_window) {
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kSvg);

  std::string data =
      ReadDataInternal(ClipboardFormatType::SvgType(), data_dst, owner_window);
  std::u16string result;
  if (base::FeatureList::IsEnabled(features::kUseUtf8EncodingForSvgImage)) {
    result = base::UTF8ToUTF16(data);
  } else {
    result.assign(UNSAFE_TODO(reinterpret_cast<const char16_t*>(data.data())),
                  data.size() / sizeof(char16_t));
  }
  TrimAfterNull(&result);
  return result;
}

// static
// |data_dst| is not used, but is kept as it may be used in the future.
std::string ClipboardWin::ReadRTFInternal(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    HWND owner_window) {
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kRtf);

  std::string result =
      ReadDataInternal(ClipboardFormatType::RtfType(), data_dst, owner_window);
  std::string encoding;
  if (base::DetectEncoding(result, &encoding)) {
    std::string normalized;
    if (base::ConvertToUtf8AndNormalize(result, encoding, &normalized)) {
      result = normalized;
    }
  }

  TrimAfterNull(&result);
  return result;
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardWin::ReadPng(ClipboardBuffer buffer,
                           const std::optional<DataTransferEndpoint>& data_dst,
                           ReadPngCallback callback) const {
  ReadAsync(base::BindOnce(&ClipboardWin::ReadPngInternal, buffer, data_dst),
            base::BindOnce(
                [](ReadPngCallback callback, ReadPngResult result) {
                  if (!result.first.empty()) {
                    std::move(callback).Run(std::move(result.first));
                    return;
                  }
                  if (result.second.drawsNothing()) {
                    std::move(callback).Run(std::vector<uint8_t>());
                    return;
                  }
                  base::ThreadPool::PostTaskAndReplyWithResult(
                      FROM_HERE,
                      {base::MayBlock(), base::TaskPriority::USER_BLOCKING},
                      base::BindOnce(&clipboard_util::EncodeBitmapToPng,
                                     std::move(result.second)),
                      std::move(callback));
                },
                std::move(callback)));
}

// static
// |data_dst| is not used, but is kept as it may be used in the future.
std::u16string ClipboardWin::ReadDataTransferCustomDataInternal(
    ClipboardBuffer buffer,
    const std::u16string& type,
    const std::optional<DataTransferEndpoint>& data_dst,
    HWND owner_window) {
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kCustomData);

  std::u16string result;
  // Acquire the clipboard.
  ScopedClipboard clipboard;
  if (!clipboard.Acquire(owner_window)) {
    return result;
  }

  HANDLE hdata = GetClipboardDataWithLimit(
      ClipboardFormatType::DataTransferCustomType().ToFormatEtc().cfFormat);
  if (!hdata) {
    return result;
  }

  base::win::ScopedHGlobal<const uint8_t*> locked_data(hdata);
  if (std::optional<std::u16string> maybe_result =
          ReadCustomDataForType(locked_data, type);
      maybe_result) {
    result = std::move(maybe_result.value());
  }
  return result;
}

// static
// |data_dst| is not used, but is kept as it may be used in the future.
std::vector<ui::FileInfo> ClipboardWin::ReadFilenamesInternal(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    HWND owner_window) {
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);
  RecordRead(ClipboardFormatMetric::kFilenames);

  std::vector<ui::FileInfo> result;
  if (!ReadFilenamesAvailable()) {
    return result;
  }

  // Acquire the clipboard.
  ScopedClipboard clipboard;
  if (!clipboard.Acquire(owner_window)) {
    return result;
  }

  HANDLE data = GetClipboardDataWithLimit(
      ClipboardFormatType::CFHDropType().ToFormatEtc().cfFormat);
  if (data) {
    {
      base::win::ScopedHGlobal<HDROP> hdrop(data);
      for (const auto& filename : clipboard_util::GetFilenames(hdrop.data())) {
        result.emplace_back(base::FilePath(filename), base::FilePath());
      }
    }
    return result;
  }

  data = GetClipboardDataWithLimit(
      ClipboardFormatType::FilenameType().ToFormatEtc().cfFormat);
  if (data) {
    {
      // filename using Unicode
      base::win::ScopedHGlobal<wchar_t*> filename(data);
      if (filename.data()) {
        std::wstring_view path(filename.data(),
                               filename.size() / sizeof(wchar_t));
        path = path.substr(0, path.find(L'\0'));
        if (!path.empty()) {
          result.emplace_back(base::FilePath(path), base::FilePath());
        }
      }
    }
    return result;
  }

  data = GetClipboardDataWithLimit(
      ClipboardFormatType::FilenameAType().ToFormatEtc().cfFormat);
  if (data) {
    {
      // filename using ASCII
      base::win::ScopedHGlobal<char*> filename(data);
      if (filename.data()) {
        std::string_view path(filename.data(), filename.size());
        path = path.substr(0, path.find('\0'));
        if (!path.empty()) {
          result.emplace_back(base::FilePath(base::SysNativeMBToWide(path)),
                              base::FilePath());
        }
      }
    }
  }

  return result;
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardWin::ReadURL(const std::optional<DataTransferEndpoint>& data_dst,
                           ReadUrlCallback callback) const {
  ReadURLs(data_dst,
           base::BindOnce(
               [](ReadUrlCallback callback,
                  std::vector<ClipboardUrlInfo> url_infos) {
                 std::move(callback).Run(url_infos.empty()
                                             ? ClipboardUrlInfo()
                                             : std::move(url_infos.front()));
               },
               std::move(callback)));
}

// |data_dst| is not used. It's only passed to be consistent with other
// platforms.
void ClipboardWin::ReadURLs(const std::optional<DataTransferEndpoint>& data_dst,
                            ReadUrlsCallback callback) const {
  RecordRead(ClipboardFormatMetric::kUrl);

  std::vector<ClipboardUrlInfo> url_infos;

  // Acquire the clipboard.
  ScopedClipboard clipboard;
  if (!clipboard.Acquire(GetClipboardWindow())) {
    std::move(callback).Run(std::move(url_infos));
    return;
  }

  // BookmarkListType holds every link of a multi-URL write.
  if (HANDLE data = GetClipboardDataWithLimit(
          ClipboardFormatType::BookmarkListType().ToFormatEtc().cfFormat)) {
    if (const void* locked_data = ::GlobalLock(data)) {
      std::u16string bookmark_list(static_cast<const char16_t*>(locked_data),
                                   ::GlobalSize(data) / sizeof(char16_t));
      ::GlobalUnlock(data);
      TrimAfterNull(&bookmark_list);
      clipboard_util::ParseBookmarkListData(bookmark_list, url_infos);
    }
  }

  // Otherwise fall back to CFSTR_INETURLW, which holds a single URL.
  if (url_infos.empty()) {
    if (HANDLE data = GetClipboardDataWithLimit(
            ClipboardFormatType::UrlType().ToFormatEtc().cfFormat)) {
      if (const void* locked_data = ::GlobalLock(data)) {
        std::u16string bookmark(static_cast<const char16_t*>(locked_data),
                                ::GlobalSize(data) / sizeof(char16_t));
        ::GlobalUnlock(data);
        TrimAfterNull(&bookmark);
        if (GURL url(base::UTF16ToUTF8(bookmark)); url.is_valid()) {
          url_infos.emplace_back(std::move(url), std::u16string());
        }
      }
    }
  }

  std::move(callback).Run(std::move(url_infos));
}

// static
// |data_dst| is not used, but is kept as it may be used in the future.
std::string ClipboardWin::ReadDataInternal(
    const ClipboardFormatType& format,
    const std::optional<DataTransferEndpoint>& data_dst,
    HWND owner_window) {
  RecordRead(ClipboardFormatMetric::kData);
  std::string result;

  ScopedClipboard clipboard;
  if (!clipboard.Acquire(owner_window)) {
    return result;
  }

  HANDLE data = GetClipboardDataWithLimit(format.ToFormatEtc().cfFormat);
  if (!data) {
    return result;
  }

  result.assign(static_cast<const char*>(::GlobalLock(data)),
                ::GlobalSize(data));
  ::GlobalUnlock(data);
  return result;
}

void ClipboardWin::WritePortableAndPlatformRepresentations(
    ClipboardBuffer buffer,
    const ObjectMap& objects,
    const std::vector<RawData>& raw_objects,
    std::vector<Clipboard::PlatformRepresentation> platform_representations,
    std::unique_ptr<DataTransferEndpoint> data_src,
    uint32_t privacy_types) {
  {
    ScopedClipboard clipboard;
    if (!clipboard.Acquire(GetClipboardWindow())) {
      return;
    }
    ::EmptyClipboard();

    DispatchPlatformRepresentations(std::move(platform_representations));
    for (const auto& object : objects) {
      DispatchPortableRepresentation(object.second);
    }
    for (const auto& raw_object : raw_objects) {
      DispatchPortableRepresentation(raw_object);
    }

    if (data_src && data_src->IsUrlType()) {
      HGLOBAL glob = CreateGlobalData(data_src->GetURL()->spec());
      WriteToClipboard(ClipboardFormatType::InternalSourceUrlType(), glob);
    }
    // Write privacy data if there is any.
    // On Windows, there is no special format to conceal passwords, but
    // don't save it in the history or cloud clipboard for privacy reasons.
    if (privacy_types & Clipboard::PrivacyTypes::kNoDisplay) {
      WriteConfidentialDataForPassword();
    } else {
      if (privacy_types & Clipboard::PrivacyTypes::kNoLocalClipboardHistory) {
        WriteClipboardHistory();
      }
      if (privacy_types & Clipboard::PrivacyTypes::kNoCloudClipboard) {
        WriteUploadCloudClipboard();
      }
    }
  }

  // When monitoring clipboard from OS, upon clipboard change, the platform
  // sends WM_CLIPBOARDUPDATE message during which we already notify
  // the ClipboardMonitor of the clipboard data change.
  if (!monitoring_clipboard_changes_) {
    // This call must happen after `clipboard`'s destructor so that observers
    // are notified after the seqno has changed.
    ClipboardMonitor::GetInstance()->NotifyClipboardDataChanged();
  }
}

void ClipboardWin::WriteText(std::string_view text) {
  HGLOBAL glob = CreateGlobalData(base::UTF8ToUTF16(text));

  WriteToClipboard(ClipboardFormatType::PlainTextType(), glob);
}

void ClipboardWin::WriteHTML(std::string_view markup,
                             std::optional<std::string_view> source_url) {
  // Add Windows specific headers to the HTML payload before writing to the
  // clipboard.
  std::string html_fragment =
      clipboard_util::HtmlToCFHtml(markup, source_url.value_or(""));
  HGLOBAL glob = CreateGlobalData(html_fragment);

  WriteToClipboard(ClipboardFormatType::HtmlType(), glob);
}

void ClipboardWin::WriteSvg(std::string_view markup) {
  HGLOBAL glob;
  if (base::FeatureList::IsEnabled(features::kUseUtf8EncodingForSvgImage)) {
    glob = CreateGlobalData(std::string(markup));
  } else {
    glob = CreateGlobalData(base::UTF8ToUTF16(markup));
  }

  WriteToClipboard(ClipboardFormatType::SvgType(), glob);
}

void ClipboardWin::WriteRTF(std::string_view rtf) {
  WriteData(ClipboardFormatType::RtfType(), base::as_byte_span(rtf));
}

void ClipboardWin::WriteFilenames(std::vector<ui::FileInfo> filenames) {
  STGMEDIUM storage = clipboard_util::CreateStorageForFileNames(filenames);
  if (storage.tymed == TYMED_NULL)
    return;
  WriteToClipboard(ClipboardFormatType::CFHDropType(), storage.hGlobal);
}

void ClipboardWin::WriteURLs(base::span<const ClipboardUrlInfo> url_infos) {
  CHECK(!url_infos.empty());
  if (url_infos.size() == 1) {
    // On Windows, CFSTR_INETURLW is expected to only contain the URL & not the
    // title separated by a newline.
    // https://docs.microsoft.com/en-us/windows/win32/shell/clipboard#cfstr_ineturl.
    HGLOBAL glob =
        CreateGlobalData(base::UTF8ToUTF16(url_infos.front().url.spec()));
    WriteToClipboard(ClipboardFormatType::UrlType(), glob);
    return;
  }

  // CFSTR_INETURLW holds a single URL, so it is not written for several links.
  // An application that prefers it would paste only the first one. The full
  // list is written to MozUrlType and BookmarkListType instead.
  std::u16string bookmarks;
  base::ListValue bookmark_entries;
  bookmark_entries.reserve(url_infos.size());
  std::string text_urls;
  for (const auto& url_info : url_infos) {
    if (!bookmarks.empty()) {
      bookmarks += u"\n";
      text_urls += "\r\n";
    }
    base::StrAppend(
        &bookmarks,
        {base::UTF8ToUTF16(url_info.url.spec()), u"\n",
         base::CollapseWhitespace(url_info.title,
                                  /*trim_sequences_with_line_breaks=*/false)});

    base::DictValue entry;
    entry.Set("url", url_info.url.spec());
    entry.Set("title", base::UTF16ToUTF8(url_info.title));
    bookmark_entries.Append(std::move(entry));

    text_urls += url_info.url.spec();
  }

  WriteToClipboard(ClipboardFormatType::MozUrlType(),
                   CreateGlobalData(bookmarks));

  base::Value bookmark_entries_value(std::move(bookmark_entries));
  std::string bookmark_list_json;
  if (base::JSONWriter::Write(bookmark_entries_value, &bookmark_list_json)) {
    WriteToClipboard(ClipboardFormatType::BookmarkListType(),
                     CreateGlobalData(base::UTF8ToUTF16(bookmark_list_json)));
  }

  WriteText(text_urls);
}

void ClipboardWin::WriteWebSmartPaste() {
  // TODO(crbug.com/586645271): CHECK-exclusion: Convert to a CHECK once we are
  // confident it won't be triggered.
  DCHECK_NE(clipboard_owner_->hwnd(), nullptr);
  ::SetClipboardData(
      ClipboardFormatType::WebKitSmartPasteType().ToFormatEtc().cfFormat,
      nullptr);
}

void ClipboardWin::WriteBitmap(const SkBitmap& bitmap) {
  CHECK_EQ(bitmap.colorType(), kN32_SkColorType);

  // On Windows there are 2 ways of writing a transparent image to the
  // clipboard: Using the DIBV5 format with correct header and format or using
  // the PNG format. Some programs only support one or the other. In particular,
  // Word support for DIBV5 is buggy and PNG format is needed for it. Writing
  // order is also important as some programs will use the first compatible
  // format that is available on the clipboard, and we want Word to choose the
  // PNG format.
  //
  // Encode the bitmap to a PNG from the UI thread. Ideally this CPU-intensive
  // encoding operation would be performed on a background thread, but
  // ui::base::Clipboard writes are (unfortunately) synchronous.
  // We could consider making writes async, then moving this image encoding to a
  // background sequence.
  std::vector<uint8_t> png_encoded_bitmap =
      clipboard_util::EncodeBitmapToPngAcceptJank(bitmap);
  if (!png_encoded_bitmap.empty()) {
    HGLOBAL png_hglobal = skia::CreateHGlobalForByteArray(png_encoded_bitmap);
    if (png_hglobal)
      WriteToClipboard(ClipboardFormatType::PngType(), png_hglobal);
  }
  HGLOBAL dibv5_hglobal = skia::CreateDIBV5ImageDataFromN32SkBitmap(bitmap);
  if (dibv5_hglobal)
    WriteToClipboard(ClipboardFormatType::BitmapType(), dibv5_hglobal);
}

void ClipboardWin::WriteData(const ClipboardFormatType& format,
                             base::span<const uint8_t> data) {
  HGLOBAL hdata = ::GlobalAlloc(GMEM_MOVEABLE, data.size());
  if (!hdata)
    return;

  char* hdata_ptr = static_cast<char*>(::GlobalLock(hdata));
  UNSAFE_TODO(memcpy(hdata_ptr, data.data(), data.size()));
  ::GlobalUnlock(hdata);
  WriteToClipboard(format, hdata);
}

void ClipboardWin::WriteClipboardHistory() {
  // Write a zero value to the clipboard to indicate that the clipboard history
  // is not available.
  DWORD value = 0;
  WriteData(ClipboardFormatType::ClipboardHistoryType(),
            base::byte_span_from_ref(value));
}

void ClipboardWin::WriteUploadCloudClipboard() {
  // Write a zero value to the clipboard to indicate that the cloud clipboard
  // is not available.
  DWORD value = 0;
  WriteData(ClipboardFormatType::UploadCloudClipboardType(),
            base::byte_span_from_ref(value));
}

void ClipboardWin::WriteConfidentialDataForPassword() {
  // Write a zero value to the clipboard to indicate that the clipboard history
  // and cloud clipboard are not available.
  DWORD value = 0;
  auto value_bytes = base::byte_span_from_ref(value);
  WriteData(ClipboardFormatType::ClipboardHistoryType(), value_bytes);
  WriteData(ClipboardFormatType::UploadCloudClipboardType(), value_bytes);
}

template <typename Result>
void ClipboardWin::ReadAsync(
    base::OnceCallback<Result(HWND)> read_func,
    base::OnceCallback<void(Result)> reply_func) const {
  if (!base::FeatureList::IsEnabled(features::kNonBlockingOsClipboardReads)) {
    Result result =
        std::move(read_func).Run(/*owner_window=*/GetClipboardWindow());
    std::move(reply_func).Run(std::move(result));
    return;
  }
  CHECK(worker_task_runner_);
  worker_task_runner_->PostTaskAndReplyWithResult(
      FROM_HERE, base::BindOnce(std::move(read_func), /*owner_window=*/nullptr),
      std::move(reply_func));
}

// static
// |data_dst| is not used, but is kept as it may be used in the future.
ClipboardWin::ReadPngResult ClipboardWin::ReadPngInternal(
    ClipboardBuffer buffer,
    const std::optional<DataTransferEndpoint>& data_dst,
    HWND owner_window) {
  ReadPngResult result;
  RecordRead(ClipboardFormatMetric::kPng);
  result.first = ReadPngTypeDataInternal(buffer, owner_window);
  // On Windows, PNG and bitmap are separate formats. Read PNG if possible,
  // otherwise fall back to reading as a bitmap.
  if (!result.first.empty()) {
    return result;
  }

  result.second = ReadBitmapInternal(buffer, owner_window);
  return result;
}

// static
std::vector<uint8_t> ClipboardWin::ReadPngTypeDataInternal(
    ClipboardBuffer buffer,
    HWND owner_window) {
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);

  // Acquire the clipboard.
  ScopedClipboard clipboard;
  if (!clipboard.Acquire(owner_window)) {
    return std::vector<uint8_t>();
  }

  HANDLE data = GetClipboardDataWithLimit(
      ClipboardFormatType::PngType().ToFormatEtc().cfFormat);

  if (!data)
    return std::vector<uint8_t>();

  std::string result(static_cast<const char*>(::GlobalLock(data)),
                     ::GlobalSize(data));
  ::GlobalUnlock(data);
  return std::vector<uint8_t>(result.begin(), result.end());
}

// static
SkBitmap ClipboardWin::ReadBitmapInternal(ClipboardBuffer buffer,
                                          HWND owner_window) {
  CHECK_EQ(buffer, ClipboardBuffer::kCopyPaste, base::NotFatalUntil::M163);

  // Acquire the clipboard.
  ScopedClipboard clipboard;
  if (!clipboard.Acquire(owner_window)) {
    return SkBitmap();
  }

  // CF_DIB includes the source BITMAPINFOHEADER, whose bit depth is needed to
  // locate the color table and pixel data correctly.
  HANDLE hdata = ::GetClipboardData(CF_DIB);
  if (!hdata) {
    return SkBitmap();
  }
  base::win::ScopedHGlobal<BITMAPINFO*> locked(hdata);
  BITMAPINFO* bitmap = locked.data();
  if (!bitmap)
    return SkBitmap();

  // The clipboard payload size is the only trustworthy bound on the DIB; the
  // header fields read below are supplied by whoever wrote the clipboard data
  // and are validated against it before any offset is dereferenced.
  const size_t dib_size = locked.size();
  // Reading any BITMAPINFOHEADER field when the payload is smaller than the
  // header would itself be out of bounds.
  if (dib_size < sizeof(BITMAPINFOHEADER)) {
    return SkBitmap();
  }

  // Reject LONG_MIN because abs(LONG_MIN) is undefined behavior,
  // and LONG_MIN is clearly not a valid image height.
  if (bitmap->bmiHeader.biHeight == LONG_MIN) {
    return SkBitmap();
  }
  // biHeight can be negative for top-down DIBs. Use absolute value for size
  // calculations and API calls that expect positive dimensions.
  const LONG bi_height_abs = std::abs(bitmap->bmiHeader.biHeight);
  int color_table_length = 0;

  size_t image_size_bytes;
  // Estimate the number of bytes per pixel. For images with fewer than one byte
  // pixel we will over-estimate the size. For compressed images we will
  // over-estimate the size, but some overestimating of the storage size is okay
  // and the calculation will be a good estimate of the decompressed size. The
  // reported bug was for uncompressed 32-bit images where this code will give
  // correct results.
  size_t bytes_per_pixel = bitmap->bmiHeader.biBitCount / 8;
  if (bytes_per_pixel == 0)
    bytes_per_pixel = 1;
  // Calculate the size of the bitmap. This is not an exact calculation but that
  // doesn't matter for this purpose. If the calculation overflows then the
  // image is too big. Return an empty image.
  if (!base::CheckMul(bitmap->bmiHeader.biWidth,
                      base::CheckMul(bi_height_abs, bytes_per_pixel))
           .AssignIfValid(&image_size_bytes)) {
    return SkBitmap();
  }
  // If the image size is too big then return an empty image.
  if (image_size_bytes > kMaxClipboardSize.InBytes()) {
    return SkBitmap();
  }

  // For more information on BITMAPINFOHEADER and biBitCount definition,
  // see https://docs.microsoft.com/en-us/windows/win32/wmdm/-bitmapinfoheader
  switch (bitmap->bmiHeader.biBitCount) {
    case 1:
    case 4:
    case 8:
      color_table_length = bitmap->bmiHeader.biClrUsed
                               ? bitmap->bmiHeader.biClrUsed
                               : 1 << bitmap->bmiHeader.biBitCount;
      break;
    case 16:
    case 32:
      if (bitmap->bmiHeader.biCompression == BI_BITFIELDS)
        color_table_length = 3;
      break;
    case 24:
      break;
    default:
      // Return an empty image for unsupported bit depths.
      return SkBitmap();
  }
  // The pixel bits follow the header and color table. Both offsets come from
  // header fields the clipboard writer controls, so their sum can already point
  // past the end of the payload.
  base::CheckedNumeric<size_t> checked_bits_offset = base::CheckAdd(
      size_t{bitmap->bmiHeader.biSize},
      base::CheckMul(static_cast<size_t>(color_table_length), sizeof(RGBQUAD)));

  // GDI reads each scanline as a run of bytes padded up to a DWORD, so the
  // pixel data spans row_stride * height; deriving it from width *
  // bytes-per-pixel would under-count a narrow sub-32bpp row and leave a
  // readable overrun.
  base::CheckedNumeric<size_t> checked_row_stride =
      (base::CheckMul(base::CheckedNumeric<size_t>(bitmap->bmiHeader.biWidth),
                      bitmap->bmiHeader.biBitCount) +
       (kDibRowAlignmentBits - 1)) /
      kDibRowAlignmentBits * kDibRowAlignmentBytes;

  // The full read extent is the pixel-data offset plus every padded scanline.
  base::CheckedNumeric<size_t> checked_required_size =
      checked_bits_offset +
      (checked_row_stride * static_cast<size_t>(bi_height_abs));

  // If a bogus header field overflowed the offset arithmetic, treat it as
  // invalid.
  size_t bits_offset = 0;
  if (!checked_bits_offset.AssignIfValid(&bits_offset)) {
    return SkBitmap();
  }
  // Likewise if the total read extent overflowed.
  size_t required_size = 0;
  if (!checked_required_size.AssignIfValid(&required_size)) {
    return SkBitmap();
  }
  // The declared geometry does not fit the payload; proceeding would let
  // ::SetDIBitsToDevice read adjacent process heap and expose it to the page
  // through async clipboard reads.
  if (required_size > dib_size) {
    return SkBitmap();
  }
  const void* bitmap_bits =
      UNSAFE_TODO(reinterpret_cast<const char*>(bitmap) + bits_offset);

  void* dst_bits;
  // dst_hbitmap is freed by the release_proc in skia_bitmap (below)
  base::win::ScopedGDIObject<HBITMAP> dst_hbitmap = skia::CreateHBitmapXRGB8888(
      bitmap->bmiHeader.biWidth, bi_height_abs, 0, &dst_bits);

  {
    base::win::ScopedCreateDC hdc(CreateCompatibleDC(nullptr));
    HBITMAP old_hbitmap =
        static_cast<HBITMAP>(SelectObject(hdc.Get(), dst_hbitmap.get()));
    ::SetDIBitsToDevice(hdc.Get(), 0, 0, bitmap->bmiHeader.biWidth,
                        bi_height_abs, 0, 0, 0, bi_height_abs, bitmap_bits,
                        bitmap, DIB_RGB_COLORS);
    SelectObject(hdc.Get(), old_hbitmap);
  }
  // Windows doesn't really handle alpha channels well in many situations. When
  // the source image is < 32 bpp, we force the bitmap to be opaque. When the
  // source image is 32 bpp, the alpha channel might still contain garbage data.
  // Since Windows uses premultiplied alpha, we scan for instances where
  // (R, G, B) > A. If there are any invalid premultiplied colors in the image,
  // we assume the alpha channel contains garbage and force the bitmap to be
  // opaque as well. This heuristic will fail on a transparent bitmap
  // containing only black pixels...
  SkPixmap device_pixels(
      SkImageInfo::MakeN32Premul(bitmap->bmiHeader.biWidth, bi_height_abs),
      dst_bits, bitmap->bmiHeader.biWidth * 4);

  {
    bool has_invalid_alpha_channel =
        bitmap->bmiHeader.biBitCount < 32 ||
        BitmapHasInvalidPremultipliedColors(device_pixels);
    if (has_invalid_alpha_channel) {
      MakeBitmapOpaque(&device_pixels);
    }
  }

  SkBitmap skia_bitmap;
  skia_bitmap.installPixels(
      device_pixels.info(), device_pixels.writable_addr(),
      device_pixels.rowBytes(),
      [](void* pixels, void* hbitmap) {
        DeleteObject(static_cast<HBITMAP>(hbitmap));
      },
      dst_hbitmap.release());
  return skia_bitmap;
}

void ClipboardWin::WriteToClipboard(ClipboardFormatType format, HANDLE handle) {
  UINT cf_format = format.ToFormatEtc().cfFormat;
  // TODO(crbug.com/587612996): CHECK-exclusion: Convert to a CHECK once we
  // are confident it won't be triggered.
  DCHECK_NE(clipboard_owner_->hwnd(), nullptr);
  if (handle && !::SetClipboardData(cf_format, handle)) {
    // TODO(crbug.com/583027040): CHECK-exclusion: Convert to a CHECK once we
    // are confident it won't be triggered.
    DCHECK_NE(GetLastError(),
              static_cast<unsigned long>(ERROR_CLIPBOARD_NOT_OPEN));
    ::GlobalFree(handle);
  }
}

void ClipboardWin::StartNotifying() {
  ::AddClipboardFormatListener(GetClipboardWindow());
  monitoring_clipboard_changes_ = true;
}

void ClipboardWin::StopNotifying() {
  ::RemoveClipboardFormatListener(GetClipboardWindow());
  monitoring_clipboard_changes_ = false;
}

HWND ClipboardWin::GetClipboardWindow() const {
  if (!clipboard_owner_)
    return nullptr;

  if (clipboard_owner_->hwnd() == nullptr)
    clipboard_owner_->Create(base::BindRepeating(&ClipboardOwnerWndProc));

  return clipboard_owner_->hwnd();
}

}  // namespace ui
