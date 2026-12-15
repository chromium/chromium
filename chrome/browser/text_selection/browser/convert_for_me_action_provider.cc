// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/text_selection/browser/convert_for_me_action_provider.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

#include "base/check.h"
#include "base/containers/flat_set.h"
#include "base/feature_list.h"
#include "base/i18n/icubridge/date_time_formatter.h"
#include "base/i18n/icubridge/icu_bridge.h"
#include "base/strings/strcat.h"
#include "base/time/time.h"
#include "chrome/browser/text_selection/browser/selection_action_provider.h"
#include "chrome/browser/text_selection/features.h"
#include "chrome/browser/text_selection/selection_classifier.h"
#include "components/enterprise/buildflags/buildflags.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/browser_thread.h"
#include "content/public/browser/clipboard_types.h"
#include "content/public/browser/page.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/user_browser_context.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/data_transfer_policy/data_transfer_endpoint.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/gfx/text_utils.h"
#include "ui/strings/grit/ui_strings.h"

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
#include "base/functional/bind.h"
#include "chrome/browser/enterprise/data_protection/data_protection_clipboard_utils.h"
#include "content/public/browser/weak_document_ptr.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/clipboard/clipboard_metadata.h"
#endif

namespace text_selection {
namespace {

struct FormattedForeignTimezone {
  // Plain local time copied to the clipboard without day-rollover clutter
  // (e.g., u"5:00 PM PST").
  std::u16string plain_time;
  // Compact visual day-rollover suffix (e.g., u" (-1d)"), empty when same day.
  std::u16string_view display_suffix;
  // Natural spoken day-rollover suffix for assistive technologies (e.g.,
  // u", previous day"), empty when same day.
  std::u16string_view accessible_suffix;
};

bool IsForeignTimezoneEnabled() {
  return base::FeatureList::IsEnabled(features::kTextSelectionActions) &&
         features::kEnableForeignTimezone.Get();
}

std::optional<FormattedForeignTimezone> FormatForeignTimezone(
    const ForeignTimezoneData& data) {
  // Reject null/infinite timestamps and day offsets outside the valid
  // International Date Line span [-2, +2] so malformed payloads fail closed
  // rather than displaying a fabricated time or wrong calendar date.
  if (data.utc_time.is_null() || data.utc_time.is_inf()) {
    return std::nullopt;
  }

  // TODO(b/592313595): Replace hardcoded English day-offset display and
  // accessible suffixes with translatable `.grdp` strings before non-en-US or
  // >5% rollout.
  std::u16string_view display_suffix;
  std::u16string_view accessible_suffix;
  switch (data.local_day_offset) {
    case -2:
      display_suffix = u" (-2d)";
      accessible_suffix = u", 2 days earlier";
      break;
    case -1:
      display_suffix = u" (-1d)";
      accessible_suffix = u", previous day";
      break;
    case 0:
      break;
    case 1:
      display_suffix = u" (+1d)";
      accessible_suffix = u", next day";
      break;
    case 2:
      display_suffix = u" (+2d)";
      accessible_suffix = u", 2 days later";
      break;
    default:
      return std::nullopt;
  }

  std::u16string plain_time =
      base::i18n::IcuBridge::GetInstance().date_time_formatter().Format(
          data.utc_time,
          base::i18n::datetime_options::T::Short()
              .with_time_precision(
                  base::i18n::DateTimeFormatterOptions::TimePrecision::kMinute)
              .with_time_zone_style(base::i18n::DateTimeFormatterOptions::
                                        TimeZoneStyle::kShortSpecific));
  if (plain_time.empty()) {
    return std::nullopt;
  }

  return FormattedForeignTimezone{std::move(plain_time), display_suffix,
                                  accessible_suffix};
}

std::optional<FormattedForeignTimezone> FormatSelection(
    const ClassifiedSelection& selection) {
  const auto* tz_data = std::get_if<ForeignTimezoneData>(&selection.payload);
  if (!tz_data) {
    return std::nullopt;
  }
  return FormatForeignTimezone(*tz_data);
}

void WriteTextToClipboard(content::RenderFrameHost* source_rfh,
                          std::unique_ptr<ui::DataTransferEndpoint> dte,
                          bool is_off_the_record,
                          std::u16string_view text) {
  ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste,
                                   std::move(dte));
  if (is_off_the_record) {
    writer.MarkAsOffTheRecord();
  }
  if (source_rfh) {
    content::AddSourceDataToClipboardWriter(writer, *source_rfh);
  }
  writer.WriteText(text);
}

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
void OnClipboardCopyPolicyChecked(
    content::WeakDocumentPtr source_document,
    std::unique_ptr<ui::DataTransferEndpoint> dte,
    bool is_off_the_record,
    const ui::ClipboardFormatType& data_type,
    const content::ClipboardPasteData& data,
    std::optional<std::u16string> replacement_data) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  // When policy blocks silently (empty `data.text` and no `replacement_data`),
  // leave the existing clipboard untouched.
  if (!replacement_data.has_value() && data.text.empty()) {
    return;
  }

  // Always commit non-empty policy results so
  // `LastReplacedClipboardDataObserver` (armed by both
  // `OnCopyDeepScanComplete()` and `CompleteAllowedCopy()`) flushes staged data
  // and an async `block_until_verdict` scan never leaves the scanning
  // placeholder stranded on the OS clipboard (matching `CopyTextToClipboard()`
  // and `ClipboardHostImpl`). Do not gate on a caller-captured sequence number
  // here: a Data Controls `WARN` dialog defers writing the scanning placeholder
  // until after the user bypasses, which would advance the sequence number and
  // falsely drop the approved copy. `ExecuteAction()` already verified the
  // frame was active on the tab's primary page at initiation; keep attributing
  // whenever the originating document is still alive (e.g., in BFCache) so
  // cross-profile Data Controls checks preserve source-profile context instead
  // of resolving as outside Chrome.
  //
  // TODO(b/592313595): Extend and reuse
  // `enterprise_data_protection::CopyTextToClipboard()` (adding
  // `GetUserBrowserContext()`, `MarkAsOffTheRecord()`,
  // `AddSourceDataToClipboardWriter()`, silent-block preservation,
  // `glic::WrapClipboardCopyAllowedCallback()`, and stale-clipboard gating
  // inside `enterprise_data_protection` before `AddDataToNextSeqno()`).
  content::RenderFrameHost* rfh = source_document.AsRenderFrameHostIfValid();
  WriteTextToClipboard(rfh, std::move(dte), is_off_the_record,
                       replacement_data ? std::u16string_view(*replacement_data)
                                        : std::u16string_view(data.text));
}
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)

}  // namespace

ConvertForMeActionProvider::ConvertForMeActionProvider() = default;
ConvertForMeActionProvider::~ConvertForMeActionProvider() = default;

base::flat_set<SelectionCategory>
ConvertForMeActionProvider::GetEligibleCategories(
    const tabs::TabInterface& source_tab) const {
  if (!IsForeignTimezoneEnabled()) {
    return {};
  }
  return {SelectionCategory::kForeignTimezone};
}

std::optional<SelectionAction> ConvertForMeActionProvider::BuildAction(
    const tabs::TabInterface& source_tab,
    const ClassifiedSelection& selection) {
  const std::optional<FormattedForeignTimezone> formatted =
      FormatSelection(selection);
  if (!formatted.has_value()) {
    return std::nullopt;
  }

  // TODO(b/592313595): Replace with dedicated translatable `.grdp` placeholder
  // strings before non-en-US or >5% rollout so RTL/locale word order can vary.
  const std::u16string copy_label =
      gfx::RemoveAccelerator(l10n_util::GetStringUTF16(IDS_APP_COPY));
  std::u16string pill_label =
      base::StrCat({formatted->plain_time, formatted->display_suffix,
                    u" \u00B7 ", copy_label});
  std::u16string menu_label = base::StrCat(
      {copy_label, u" ", formatted->plain_time, formatted->display_suffix});
  std::u16string accessible_name = base::StrCat(
      {copy_label, u" ", formatted->plain_time, formatted->accessible_suffix});
  return SelectionAction(std::move(pill_label), std::move(menu_label),
                         std::move(accessible_name), *this);
}

void ConvertForMeActionProvider::ExecuteAction(
    tabs::TabInterface& source_tab,
    content::RenderFrameHost& source_frame,
    const ClassifiedSelection& selection) {
  DCHECK_CURRENTLY_ON(content::BrowserThread::UI);
  std::optional<FormattedForeignTimezone> formatted =
      FormatSelection(selection);
  if (!formatted.has_value()) {
    return;
  }

  // Verify `source_frame` belongs to `source_tab`'s `WebContents` in addition
  // to checking `GetPage().IsPrimary()`, since inner-`WebContents` GuestViews
  // have their own primary page while `kGuestViewMPArch` is disabled.
  content::WebContents* tab_contents = source_tab.GetContents();
  if (!tab_contents || !source_frame.IsActive() ||
      content::WebContents::FromRenderFrameHost(&source_frame) !=
          tab_contents ||
      !source_frame.GetPage().IsPrimary()) {
    return;
  }

  content::BrowserContext* user_context =
      content::GetUserBrowserContext(source_frame);
  CHECK(user_context);
  const bool is_off_the_record = user_context->IsOffTheRecord();

#if BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
  content::ClipboardEndpoint source =
      content::CreateClipboardEndpoint(source_frame);
  std::unique_ptr<ui::DataTransferEndpoint> writer_dte =
      source.data_transfer_endpoint().has_value()
          ? std::make_unique<ui::DataTransferEndpoint>(
                *source.data_transfer_endpoint())
          : nullptr;

  content::ClipboardPasteData paste_data;
  paste_data.text = std::move(formatted->plain_time);
  ui::ClipboardMetadata metadata{
      .size = paste_data.size(),
      .format_type = ui::ClipboardFormatType::PlainTextType(),
  };

  enterprise_data_protection::IsClipboardCopyAllowedByPolicy(
      source, metadata, paste_data,
      base::BindOnce(&OnClipboardCopyPolicyChecked,
                     source_frame.GetWeakDocumentPtr(), std::move(writer_dte),
                     is_off_the_record));
#else
  std::optional<ui::DataTransferEndpoint> dte =
      content::CreateDataEndpoint(source_frame);
  WriteTextToClipboard(
      &source_frame,
      dte.has_value()
          ? std::make_unique<ui::DataTransferEndpoint>(*std::move(dte))
          : nullptr,
      is_off_the_record, formatted->plain_time);
#endif  // BUILDFLAG(ENTERPRISE_DATA_CONTROLS)
}

}  // namespace text_selection
