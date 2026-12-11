// Copyright 2011 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef BASE_NIX_MIME_UTIL_XDG_H_
#define BASE_NIX_MIME_UTIL_XDG_H_

#include <stdint.h>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "base/base_export.h"
#include "build/build_config.h"

namespace base {

class FilePath;

namespace nix {

// Mime type with weight.
struct WeightedMime {
  std::string mime_type;
  uint8_t weight;
};

// Map of file extension to weighted mime type.
using MimeTypeMap = std::map<std::string, WeightedMime, std::less<>>;

// Set of ASCII-lowercased MIME types.
using MimeTypeSet = std::set<std::string, std::less<>>;

// Map of ASCII-lowercased file extension (without leading '.') to all
// ASCII-lowercased MIME types associated with it in ReverseSuffixTree.
using ExtensionMimeTypesMap = std::map<std::string, MimeTypeSet, std::less<>>;

// Non-suffix glob entry from a mime.cache GLOB_LIST section.
struct BASE_EXPORT MimeGlob {
  std::string pattern;
  std::string mime_type;
  bool operator==(const MimeGlob&) const = default;
};

// Parsed data from a FreeDesktop shared-mime-info mime.cache file.
struct BASE_EXPORT MimeCacheInfo {
  MimeCacheInfo();
  MimeCacheInfo(MimeCacheInfo&&) noexcept;
  MimeCacheInfo& operator=(MimeCacheInfo&&) noexcept;
  ~MimeCacheInfo();

  // Map of ASCII-lowercased file extension (without leading '.') to all
  // ASCII-lowercased MIME types from ReverseSuffixTree across all weights,
  // ties, and case variations.
  ExtensionMimeTypesMap extension_mime_types;

  // All MIME types and aliases referenced in the cache (ASCII-lowercased),
  // collected from ReverseSuffixTree, ALIAS_LIST, PARENT_LIST, LITERAL_LIST,
  // GLOB_LIST, and MAGIC_LIST.
  MimeTypeSet known_mime_types;

  // Non-suffix glob patterns and their ASCII-lowercased MIME types from
  // GLOB_LIST (e.g. "*.[1-9]").
  std::vector<MimeGlob> globs;
};

// Parses a file at `file_path` which should be in the same format as the
// /usr/share/mime/mime.cache file on Linux.
// https://specifications.freedesktop.org/shared-mime-info-spec/shared-mime-info-spec-0.21.html#idm46058238280640
// `out_mime_types` will be populated with keys that are a file extension and a
// value that is a MIME type if a higher weighted mime is found that currently
// exists. Returns true if there was a valid list parsed from the file and false
// otherwise.
BASE_EXPORT bool ParseMimeTypes(const FilePath& file_path,
                                MimeTypeMap& out_mime_types);

// Like ParseMimeTypes(), but collects all MIME types per extension from
// ReverseSuffixTree (preserving ties, lower weights, and case variations) and
// also populates `known_mime_types` and `globs` from the other mime.cache
// tables. Returns std::nullopt if the file can't be read or parsed.
BASE_EXPORT std::optional<MimeCacheInfo> ParseMimeCache(
    const FilePath& file_path);

// Gets the mime type for a file at |filepath|.
//
// The mime type is calculated based only on the file name of |filepath|.  In
// particular |filepath| will not be touched on disk and |filepath| doesn't even
// have to exist.  This means that the function does not work for directories
// (i.e. |filepath| is assumed to be a path to a file).
//
// Note that this function might need to read from disk the mime-types data
// provided by the OS.  Therefore this function should not be called from
// threads that disallow blocking.
//
// If the mime type is unknown, this will return application/octet-stream.
BASE_EXPORT std::string GetFileMimeType(const FilePath& filepath);

}  // namespace nix
}  // namespace base

#endif  // BASE_NIX_MIME_UTIL_XDG_H_
