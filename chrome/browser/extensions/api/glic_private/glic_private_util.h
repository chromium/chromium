// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_UTIL_H_
#define CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_UTIL_H_

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/flat_map.h"
#include "base/containers/flat_set.h"
#include "base/functional/function_ref.h"
#include "base/types/expected.h"
#include "base/unguessable_token.h"
#include "chrome/browser/glic/public/context/glic_sharing_manager.h"
#include "chrome/common/extensions/api/glic_private.h"
#include "components/tabs/public/tab_interface.h"

class Profile;

namespace content {
class RenderFrameHost;
}  // namespace content

namespace glic {
class GlicWebDocumentSession;
}  // namespace glic

namespace extensions {

// Validates that `document_id` resolves to an active, live primary main frame
// in `profile` whose committed origin is a Gemini Web origin, that Glic is
// enabled and consented for `profile`, and that the document's URL matches the
// signed-in primary account.
base::expected<content::RenderFrameHost*, std::string>
ValidateGeminiWebRenderFrameHost(Profile* profile,
                                 const std::string& document_id);

// Validates `document_id`, ensures a bound `GlicWebDocumentSession` exists for
// that document, and registers it with `GlicPrivateTabSharingEventRouter`.
base::expected<glic::GlicWebDocumentSession*, std::string>
EnsureValidatedGeminiWebSession(Profile* profile,
                                const std::string& document_id);
base::expected<glic::GlicWebDocumentSession*, std::string>
EnsureValidatedGeminiWebSession(
    Profile* profile,
    const std::string& document_id,
    const std::optional<std::string>& initial_conversation_id);

// Validates `document_id` and returns an existing attached
// `GlicWebDocumentSession` (or `nullptr` if none is attached yet) without
// creating a `GlicInstance` as a side effect.
base::expected<glic::GlicWebDocumentSession*, std::string>
GetExistingValidatedGeminiWebSession(Profile* profile,
                                     const std::string& document_id);

// Validates that `rfh` is an active, live GPCE `/tab_picker.html` subframe
// belonging to the component Glic extension in `profile` whose direct parent is
// the outermost primary main frame.
bool IsValidGlicTabPickerSubframe(Profile* profile,
                                  content::RenderFrameHost* rfh);
// Returns strictly the trimmed explicit page/WebUI title for `tab` (never
// `WebContents::GetTitle()` or `TabInterface::GetTitle()`, which fall back to
// formatted full URLs + query strings when `<title>` is absent).
std::string GetExplicitTabTitle(tabs::TabInterface* tab);

// Builds a privacy-minimized `TabData` (`tabId` + optional `title`, omitting
// URL, domain, and favicon URL) for `tab` using the caller-supplied per-session
// opaque `opaque_tab_id`.
api::glic_private::TabData BuildTabSharingTabData(tabs::TabInterface* tab,
                                                  std::string opaque_tab_id);

// Per-document bidirectional mapping between browser `tabs::TabHandle`s and
// random 128-bit `base::UnguessableToken` IDs, preventing raw monotonic
// `TabHandle` integers from leaking across process/session boundaries.
// Bounded via soft-cap LRU pruning that preserves protected (pinned and live
// `kWeb` surfaced) handles: if all existing entries are protected when
// inserting at `max_entries_`, the map temporarily exceeds `max_entries_`
// rather than evicting a protected handle, and drains back to `max_entries_`
// on subsequent inserts once entries are no longer protected.
class OpaqueTabIdMap {
 public:
  static constexpr size_t kDefaultMaxEntries = 512;

  OpaqueTabIdMap();
  explicit OpaqueTabIdMap(size_t max_entries);
  OpaqueTabIdMap(const OpaqueTabIdMap&) = delete;
  OpaqueTabIdMap& operator=(const OpaqueTabIdMap&) = delete;
  ~OpaqueTabIdMap();

  // Returns the existing opaque token for `handle` (refreshing its LRU
  // recency), or mints a fresh random token. When inserting at `max_entries_`,
  // invokes `get_protected_handles` and prunes closed unprotected tabs first,
  // then the oldest unprotected entries.
  base::UnguessableToken GetOrCreate(
      tabs::TabHandle handle,
      base::FunctionRef<base::flat_set<tabs::TabHandle>()>
          get_protected_handles,
      base::FunctionRef<bool(tabs::TabHandle)> is_tab_live);

  std::optional<base::UnguessableToken> FindToken(tabs::TabHandle handle) const;
  std::optional<tabs::TabHandle> Resolve(
      const base::UnguessableToken& token) const;
  std::optional<tabs::TabHandle> Resolve(
      std::string_view serialized_token) const;

  void Clear();
  size_t size() const { return handle_to_entry_.size(); }
  bool empty() const { return handle_to_entry_.empty(); }

 private:
  struct Entry {
    base::UnguessableToken token;
    uint64_t last_used_seq = 0;
  };

  void Prune(const base::flat_set<tabs::TabHandle>& protected_handles,
             base::FunctionRef<bool(tabs::TabHandle)> is_tab_live);

  const size_t max_entries_;
  uint64_t next_seq_ = 0;
  base::flat_map<tabs::TabHandle, Entry> handle_to_entry_;
  base::flat_map<base::UnguessableToken, tabs::TabHandle> token_to_handle_;
};

// Encodes `tab`'s current favicon (if valid) as PNG bytes.
std::optional<std::vector<uint8_t>> EncodeTabFaviconAsPng(
    tabs::TabInterface* tab);

// Normalizes a raw UTF-8 `getPinCandidates` search query by capping the raw
// UTF-8 byte length before UTF-16 conversion, trimming whitespace, and
// truncating to at most `max_utf16_length` UTF-16 code units without splitting
// a surrogate pair.
std::u16string NormalizePinCandidatesQuery(std::string_view raw_utf8_query,
                                           size_t max_utf16_length);

// Clamps an optional caller-supplied `maxCandidates` value to the hard
// browser-enforced cap for the active tab picker mode (`50` for `kIframe`,
// `5` for `kWeb`).
size_t ClampPinCandidateLimit(std::optional<int> requested, bool is_web_mode);

// Maps an IDL `UnpinTrigger` to `glic::GlicUnpinTrigger`.
glic::GlicUnpinTrigger ConvertUnpinTrigger(
    api::glic_private::UnpinTrigger trigger);

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_UTIL_H_
