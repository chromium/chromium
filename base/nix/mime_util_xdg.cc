// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "base/nix/mime_util_xdg.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include "base/byte_size.h"
#include "base/check.h"
#include "base/containers/span.h"
#include "base/containers/stack.h"
#include "base/environment.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/nix/xdg_util.h"
#include "base/no_destructor.h"
#include "base/numerics/byte_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/string_view_util.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "build/build_config.h"

#if !BUILDFLAG(IS_CHROMEOS)
#include "base/synchronization/lock.h"
#endif

namespace base::nix {
namespace {

// Ridiculously large size for a /usr/share/mime/mime.cache file.
// Default file is about 100KB, allow up to 10MB.
constexpr ByteSize kMaxMimeTypesFileSize = MiB(10);
// Maximum number of nodes to allow in reverse suffix tree.
// Default file has ~3K nodes, allow up to 30K.
constexpr size_t kMaxNodes = 30000;
// Maximum number of entries to allow in auxiliary mime.cache tables.
// Default file has <1K entries per table, allow up to 30K (same as kMaxNodes).
constexpr size_t kMaxTableEntries = 30000;
// Maximum file extension size.
constexpr size_t kMaxExtSize = 100;
// Header sizes in mime.cache files: v1.1 headers are 40 bytes (ending at
// GENERIC_ICONS_LIST_OFFSET); v1.2 headers add TYPES_LIST_OFFSET at offset 40,
// making the header 44 bytes.
constexpr uint32_t kHeaderSizeV1_1 = 40;
constexpr uint32_t kHeaderSizeV1_2 = 44;
constexpr uint16_t kSupportedMajorVersion = 1;
constexpr uint16_t kMinSupportedMinorVersion = 1;
constexpr uint16_t kMaxSupportedMinorVersion = 2;
// Largest valid unicode code point is U+10ffff.
constexpr uint32_t kMaxUnicode = 0x10ffff;
// Default mime glob weight is 50, max is 100.
constexpr uint8_t kDefaultGlobWeight = 50;

// Path and last modified of mime.cache file.
struct FileInfo {
  FilePath path;
  Time last_modified;
};

// Load all mime cache files on the system.
void LoadAllMimeCacheFiles(MimeTypeMap& map, std::vector<FileInfo>& files) {
  std::unique_ptr<Environment> env(Environment::Create());
  File::Info info;
  for (const auto& path : GetXDGDataSearchLocations(env.get())) {
    FilePath mime_cache = path.Append("mime/mime.cache");
    if (GetFileInfo(mime_cache, &info) && ParseMimeTypes(mime_cache, map)) {
      files.emplace_back(mime_cache, info.last_modified);
    }
  }
}

// Read 4 bytes from `buf` at `offset` as network order uint32_t.
// Returns false if `offset > buf.size() - 4` or `offset` is not aligned to a
// 4-byte word boundary, or `*result` is not between `min_result` and
// `max_result`. `field_name` is used in error message.
bool ReadInt(span<const uint8_t> buf,
             uint32_t offset,
             std::string_view field_name,
             uint32_t min_result,
             size_t max_result,
             uint32_t* result) {
  if (offset > buf.size() - 4 || (offset & 0x3)) {
    LOG(ERROR) << "Invalid offset=" << offset << " for " << field_name
               << ", size=" << buf.size();
    return false;
  }
  *result = U32FromBigEndian(buf.subspan(offset).first<4u>());
  if (*result < min_result || *result > max_result) {
    LOG(ERROR) << "Invalid " << field_name << "=" << *result
               << " not between min_result=" << min_result
               << " and max_result=" << max_result;
    return false;
  }
  return true;
}

bool HasTableRoom(size_t buf_size,
                  uint32_t offset,
                  uint32_t count,
                  uint32_t entry_size) {
  const uint64_t bytes = uint64_t{count} * uint64_t{entry_size};
  return uint64_t{offset} <= buf_size && bytes <= buf_size - offset;
}

struct MimeCacheHeader {
  uint32_t header_size = 0;
  uint32_t alias_list_offset = 0;
};

// Reads the null-terminated string whose offset is stored at `field_offset`.
// Returns std::nullopt if the offset is outside the string table or the string
// is empty.
std::optional<std::string_view> ReadStringAtField(
    span<const uint8_t> buf,
    uint32_t field_offset,
    std::string_view field_name,
    const MimeCacheHeader& header) {
  if (header.alias_list_offset <= header.header_size) {
    LOG(ERROR) << "Empty string table for " << field_name;
    return std::nullopt;
  }
  uint32_t str_offset = 0;
  if (!ReadInt(buf, field_offset, field_name, header.header_size,
               header.alias_list_offset - 1, &str_offset)) {
    return std::nullopt;
  }
  auto str = as_string_view(
      buf.subspan(str_offset, header.alias_list_offset - str_offset));
  str = str.substr(0u, str.find('\0'));
  if (str.empty()) {
    LOG(ERROR) << "Empty string for " << field_name;
    return std::nullopt;
  }
  return str;
}

bool ParseMimeCacheHeader(span<const uint8_t> buf, MimeCacheHeader* header) {
  // File format from
  // https://specifications.freedesktop.org/shared-mime-info-spec/shared-mime-info-spec-0.21.html#idm46070612075440
  // Header:
  // 2      CARD16    MAJOR_VERSION  1
  // 2      CARD16    MINOR_VERSION  1 or 2
  // 4      CARD32    ALIAS_LIST_OFFSET
  // 4      CARD32    PARENT_LIST_OFFSET
  // 4      CARD32    LITERAL_LIST_OFFSET
  // 4      CARD32    REVERSE_SUFFIX_TREE_OFFSET
  // 4      CARD32    GLOB_LIST_OFFSET
  // 4      CARD32    MAGIC_LIST_OFFSET
  // 4      CARD32    NAMESPACE_LIST_OFFSET
  // 4      CARD32    ICONS_LIST_OFFSET
  // 4      CARD32    GENERIC_ICONS_LIST_OFFSET
  // 4      CARD32    TYPES_LIST_OFFSET (v1.2 only)
  if (buf.size() < kHeaderSizeV1_1) {
    LOG(ERROR) << "Invalid mime.cache file size=" << buf.size();
    return false;
  }

  const uint16_t major_version = U16FromBigEndian(buf.first<2u>());
  const uint16_t minor_version = U16FromBigEndian(buf.subspan<2u, 2u>());
  if (major_version != kSupportedMajorVersion ||
      minor_version < kMinSupportedMinorVersion ||
      minor_version > kMaxSupportedMinorVersion) {
    LOG(ERROR) << "Invalid mime.cache version=" << major_version << "."
               << minor_version;
    return false;
  }
  const uint32_t header_size =
      minor_version == 1 ? kHeaderSizeV1_1 : kHeaderSizeV1_2;
  if (buf.size() < header_size) {
    LOG(ERROR) << "Invalid mime.cache file size=" << buf.size();
    return false;
  }

  // Strings are stored between `header_size` and `ALIAS_LIST_OFFSET`. When the
  // string table is non-empty (`alias_list_offset > header_size`), validate
  // `buf[alias_list_offset - 1]` is null to ensure that any null-terminated
  // strings dereferenced at addresses in `[header_size, alias_list_offset - 1]`
  // will not overflow. Valid empty mime.cache files have no string table
  // entries (`alias_list_offset == header_size`), and any entry attempting to
  // read a string offset in that empty range will fail `ReadStringAtField`.
  uint32_t alias_list_offset = 0;
  if (!ReadInt(buf, 4, "ALIAS_LIST_OFFSET", header_size, buf.size(),
               &alias_list_offset)) {
    return false;
  }
  if (alias_list_offset > header_size && buf[alias_list_offset - 1] != 0) {
    LOG(ERROR) << "Invalid mime.cache file does not contain null prior to "
                  "ALIAS_LIST_OFFSET="
               << alias_list_offset;
    return false;
  }

  header->header_size = header_size;
  header->alias_list_offset = alias_list_offset;
  return true;
}

bool ParseReverseSuffixTree(span<const uint8_t> buf,
                            const MimeCacheHeader& header,
                            MimeTypeMap* out_mime_types,
                            ExtensionMimeTypesMap* out_extension_mime_types,
                            MimeTypeSet* out_known_mime_types) {
  // ReverseSuffixTree:
  // 4      CARD32    N_ROOTS
  // 4      CARD32    FIRST_ROOT_OFFSET
  // ReverseSuffixTreeNode:
  // 4      CARD32    CHARACTER
  // 4      CARD32    N_CHILDREN
  // 4      CARD32    FIRST_CHILD_OFFSET
  // ReverseSuffixTreeLeafNode:
  // 4      CARD32    0
  // 4      CARD32    MIME_TYPE_OFFSET
  // 4      CARD32    WEIGHT in lower 8 bits
  //                  FLAGS in rest:
  //                  0x100 = case-sensitive
  uint32_t tree_offset = 0;
  if (!ReadInt(buf, 16, "REVERSE_SUFFIX_TREE_OFFSET", header.header_size,
               buf.size(), &tree_offset)) {
    return false;
  }

  struct Node {
    std::string ext;
    uint32_t n_children;
    uint32_t first_child_offset;
  };

  // Read root node and put it on the stack.
  Node root;
  if (!ReadInt(buf, tree_offset, "N_ROOTS", 0, kMaxUnicode, &root.n_children)) {
    return false;
  }
  if (!ReadInt(buf, tree_offset + 4, "FIRST_ROOT_OFFSET", tree_offset,
               buf.size(), &root.first_child_offset)) {
    return false;
  }
  stack<Node> stack;
  stack.push(std::move(root));

  uint32_t num_nodes = 0;
  while (!stack.empty()) {
    // Pop top node from the stack and process children.
    Node n = std::move(stack.top());
    stack.pop();
    uint32_t p = n.first_child_offset;
    for (uint32_t i = 0; i < n.n_children; i++) {
      uint32_t c = 0;
      if (!ReadInt(buf, p, "CHARACTER", 0, kMaxUnicode, &c)) {
        return false;
      }
      p += 4;

      // Leaf node, record MIME type(s).
      if (c == 0) {
        std::optional<std::string_view> mime_type =
            ReadStringAtField(buf, p, "mime type offset", header);
        if (!mime_type) {
          return false;
        }
        p += 4;
        uint8_t weight = kDefaultGlobWeight;
        if ((p + 3) < buf.size()) {
          weight = buf[p + 3];
        }
        p += 4;
        if (out_known_mime_types || out_extension_mime_types) {
          std::string mime_lower = ToLowerASCII(*mime_type);
          if (out_known_mime_types) {
            out_known_mime_types->insert(mime_lower);
          }
          if (out_extension_mime_types && n.ext.size() > 1 && n.ext[0] == '.') {
            std::string ext_lower =
                ToLowerASCII(std::string_view(n.ext).substr(1u));
            (*out_extension_mime_types)[std::move(ext_lower)].insert(
                std::move(mime_lower));
          }
        }
        if (out_mime_types && n.ext.size() > 0 && n.ext[0] == '.') {
          std::string_view ext = std::string_view(n.ext).substr(1u);
          auto it = out_mime_types->find(ext);
          if (it == out_mime_types->end() || weight > it->second.weight) {
            (*out_mime_types)[std::string(ext)] = {std::string(*mime_type),
                                                   weight};
          }
        }
        continue;
      }

      // Regular node, parse and add it to the stack.
      Node node;
      WriteUnicodeCharacter(static_cast<int>(c), &node.ext);
      node.ext += n.ext;
      if (!ReadInt(buf, p, "N_CHILDREN", 0, kMaxUnicode, &node.n_children)) {
        return false;
      }
      p += 4;
      if (!ReadInt(buf, p, "FIRST_CHILD_OFFSET", tree_offset, buf.size(),
                   &node.first_child_offset)) {
        return false;
      }
      p += 4;

      // Check limits.
      if (++num_nodes > kMaxNodes) {
        LOG(ERROR) << "Exceeded maxium number of nodes=" << kMaxNodes;
        return false;
      }
      if (node.ext.size() > kMaxExtSize) {
        LOG(WARNING) << "Ignoring large extension exceeds size=" << kMaxExtSize
                     << " ext=" << node.ext;
        continue;
      }

      stack.push(std::move(node));
    }
  }

  return true;
}

bool ParseAuxiliaryMimeTables(span<const uint8_t> buf,
                              const MimeCacheHeader& header,
                              MimeTypeSet& out_known_mime_types,
                              std::vector<MimeGlob>& out_globs) {
  // ALIAS_LIST: N_ALIASES, followed by (ALIAS_OFFSET, MIME_TYPE_OFFSET) pairs.
  uint32_t n_aliases = 0;
  if (!ReadInt(buf, header.alias_list_offset, "N_ALIASES", 0, kMaxTableEntries,
               &n_aliases) ||
      !HasTableRoom(buf.size(), header.alias_list_offset + 4, n_aliases, 8)) {
    return false;
  }
  for (uint32_t i = 0; i < n_aliases; ++i) {
    const uint32_t entry_offset = header.alias_list_offset + 4 + i * 8;
    std::optional<std::string_view> alias =
        ReadStringAtField(buf, entry_offset, "alias offset", header);
    std::optional<std::string_view> mime_type = ReadStringAtField(
        buf, entry_offset + 4, "alias mime type offset", header);
    if (!alias || !mime_type) {
      return false;
    }
    out_known_mime_types.insert(ToLowerASCII(*alias));
    out_known_mime_types.insert(ToLowerASCII(*mime_type));
  }

  // PARENT_LIST: N_ENTRIES, followed by (MIME_TYPE_OFFSET, PARENTS_OFFSET)
  // pairs, where PARENTS is (N_PARENTS, PARENT_OFFSET[N_PARENTS]).
  uint32_t parent_list_offset = 0;
  uint32_t n_parent_entries = 0;
  if (!ReadInt(buf, 8, "PARENT_LIST_OFFSET", header.header_size, buf.size(),
               &parent_list_offset) ||
      !ReadInt(buf, parent_list_offset, "N_PARENT_ENTRIES", 0, kMaxTableEntries,
               &n_parent_entries) ||
      !HasTableRoom(buf.size(), parent_list_offset + 4, n_parent_entries, 8)) {
    return false;
  }
  uint32_t total_parents = 0;
  for (uint32_t i = 0; i < n_parent_entries; ++i) {
    const uint32_t entry_offset = parent_list_offset + 4 + i * 8;
    std::optional<std::string_view> mime_type = ReadStringAtField(
        buf, entry_offset, "parent entry mime offset", header);
    uint32_t parents_offset = 0;
    uint32_t n_parents = 0;
    if (!mime_type ||
        !ReadInt(buf, entry_offset + 4, "PARENTS_OFFSET", header.header_size,
                 buf.size(), &parents_offset) ||
        !ReadInt(buf, parents_offset, "N_PARENTS", 0, kMaxTableEntries,
                 &n_parents) ||
        !HasTableRoom(buf.size(), parents_offset + 4, n_parents, 4)) {
      return false;
    }
    if (n_parents > kMaxTableEntries - total_parents) {
      return false;
    }
    total_parents += n_parents;
    out_known_mime_types.insert(ToLowerASCII(*mime_type));
    for (uint32_t j = 0; j < n_parents; ++j) {
      std::optional<std::string_view> parent_mime = ReadStringAtField(
          buf, parents_offset + 4 + j * 4, "parent mime offset", header);
      if (!parent_mime) {
        return false;
      }
      out_known_mime_types.insert(ToLowerASCII(*parent_mime));
    }
  }

  // LITERAL_LIST: N_LITERALS, followed by (LITERAL_OFFSET, MIME_TYPE_OFFSET,
  // WEIGHT_FLAGS) triples.
  uint32_t literal_list_offset = 0;
  uint32_t n_literals = 0;
  if (!ReadInt(buf, 12, "LITERAL_LIST_OFFSET", header.header_size, buf.size(),
               &literal_list_offset) ||
      !ReadInt(buf, literal_list_offset, "N_LITERALS", 0, kMaxTableEntries,
               &n_literals) ||
      !HasTableRoom(buf.size(), literal_list_offset + 4, n_literals, 12)) {
    return false;
  }
  for (uint32_t i = 0; i < n_literals; ++i) {
    std::optional<std::string_view> mime_type =
        ReadStringAtField(buf, literal_list_offset + 4 + i * 12 + 4,
                          "literal mime offset", header);
    if (!mime_type) {
      return false;
    }
    out_known_mime_types.insert(ToLowerASCII(*mime_type));
  }

  // GLOB_LIST: N_GLOBS, followed by (GLOB_OFFSET, MIME_TYPE_OFFSET,
  // WEIGHT_FLAGS) triples.
  uint32_t glob_list_offset = 0;
  uint32_t n_globs = 0;
  if (!ReadInt(buf, 20, "GLOB_LIST_OFFSET", header.header_size, buf.size(),
               &glob_list_offset) ||
      !ReadInt(buf, glob_list_offset, "N_GLOBS", 0, kMaxTableEntries,
               &n_globs) ||
      !HasTableRoom(buf.size(), glob_list_offset + 4, n_globs, 12)) {
    return false;
  }
  for (uint32_t i = 0; i < n_globs; ++i) {
    const uint32_t entry_offset = glob_list_offset + 4 + i * 12;
    std::optional<std::string_view> glob =
        ReadStringAtField(buf, entry_offset, "glob offset", header);
    std::optional<std::string_view> mime_type =
        ReadStringAtField(buf, entry_offset + 4, "glob mime offset", header);
    if (!glob || !mime_type) {
      return false;
    }
    std::string mime_lower = ToLowerASCII(*mime_type);
    out_known_mime_types.insert(mime_lower);
    out_globs.push_back({std::string(*glob), std::move(mime_lower)});
  }

  // MAGIC_LIST: (N_MATCHES, MAX_EXTENT, FIRST_MATCH_OFFSET), followed at
  // FIRST_MATCH_OFFSET by N_MATCHES 16-byte Match entries whose second uint32
  // is MIME_TYPE_OFFSET.
  uint32_t magic_list_offset = 0;
  uint32_t n_matches = 0;
  if (!ReadInt(buf, 24, "MAGIC_LIST_OFFSET", header.header_size, buf.size(),
               &magic_list_offset) ||
      !ReadInt(buf, magic_list_offset, "N_MATCHES", 0, kMaxTableEntries,
               &n_matches)) {
    return false;
  }
  if (n_matches > 0) {
    uint32_t first_match_offset = 0;
    if (!ReadInt(buf, magic_list_offset + 8, "FIRST_MATCH_OFFSET",
                 header.header_size, buf.size(), &first_match_offset) ||
        !HasTableRoom(buf.size(), first_match_offset, n_matches, 16)) {
      return false;
    }
    for (uint32_t i = 0; i < n_matches; ++i) {
      std::optional<std::string_view> mime_type = ReadStringAtField(
          buf, first_match_offset + i * 16 + 4, "magic mime offset", header);
      if (!mime_type) {
        return false;
      }
      out_known_mime_types.insert(ToLowerASCII(*mime_type));
    }
  }

  return true;
}

// Reads the mime.cache file at `file_path` and parses its header. Returns
// std::nullopt if the file can't be read or the header is invalid.
std::optional<std::vector<uint8_t>> ReadMimeCacheFile(const FilePath& file_path,
                                                      MimeCacheHeader* header) {
  std::optional<std::vector<uint8_t>> buf =
      ReadFileToBytesWithMaxSize(file_path, kMaxMimeTypesFileSize.InBytes());
  if (!buf.has_value()) {
    LOG(ERROR) << "Failed reading in mime.cache file: " << file_path;
    return std::nullopt;
  }
  if (!ParseMimeCacheHeader(*buf, header)) {
    return std::nullopt;
  }
  return buf;
}

}  // namespace

MimeCacheInfo::MimeCacheInfo() = default;
MimeCacheInfo::MimeCacheInfo(MimeCacheInfo&&) noexcept = default;
MimeCacheInfo& MimeCacheInfo::operator=(MimeCacheInfo&&) noexcept = default;
MimeCacheInfo::~MimeCacheInfo() = default;

bool ParseMimeTypes(const FilePath& file_path, MimeTypeMap& out_mime_types) {
  MimeCacheHeader header;
  std::optional<std::vector<uint8_t>> buf =
      ReadMimeCacheFile(file_path, &header);
  return buf && ParseReverseSuffixTree(*buf, header, &out_mime_types,
                                       /*out_extension_mime_types=*/nullptr,
                                       /*out_known_mime_types=*/nullptr);
}

std::optional<MimeCacheInfo> ParseMimeCache(const FilePath& file_path) {
  MimeCacheHeader header;
  std::optional<std::vector<uint8_t>> optional_buf =
      ReadMimeCacheFile(file_path, &header);
  if (!optional_buf) {
    return std::nullopt;
  }

  span<const uint8_t> buf(*optional_buf);
  MimeCacheInfo info;
  if (!ParseReverseSuffixTree(buf, header, /*out_mime_types=*/nullptr,
                              &info.extension_mime_types,
                              &info.known_mime_types) ||
      !ParseAuxiliaryMimeTables(buf, header, info.known_mime_types,
                                info.globs)) {
    return std::nullopt;
  }
  return info;
}

std::string GetFileMimeType(const FilePath& filepath) {
  std::string ext = filepath.Extension();
  if (ext.empty()) {
    return std::string();
  }

  static NoDestructor<std::vector<FileInfo>> xdg_mime_files;

  static NoDestructor<MimeTypeMap> mime_type_map([] {
    MimeTypeMap map;
    LoadAllMimeCacheFiles(map, *xdg_mime_files);
    return map;
  }());

  // Files never change on ChromeOS, but for linux, match xdgmime behavior and
  // check every 5s and reload if any files have changed.
#if !BUILDFLAG(IS_CHROMEOS)
  static Time last_check;
  // Lock is required since this may be called on any thread. The lock is held
  // until the function returns to ensure that the map lookup and result copy
  // are thread-safe if a reload occurs concurrently.
  static NoDestructor<Lock> lock;
  AutoLock scoped_lock(*lock);

  Time now = Time::Now();
  if (last_check + Seconds(5) < now) {
    if (std::ranges::any_of(*xdg_mime_files, [](const FileInfo& file_info) {
          File::Info info;
          return !GetFileInfo(file_info.path, &info) ||
                 info.last_modified != file_info.last_modified;
        })) {
      mime_type_map->clear();
      xdg_mime_files->clear();
      LoadAllMimeCacheFiles(*mime_type_map, *xdg_mime_files);
    }
    last_check = now;
  }
#endif

  auto it = mime_type_map->find(ext.substr(1));
  return it != mime_type_map->end() ? it->second.mime_type : std::string();
}

}  // namespace base::nix
