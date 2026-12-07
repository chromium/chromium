// Copyright 2016 Google Inc.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.!

#include "builder.h"

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "absl/container/flat_hash_map.h"
#include "absl/container/flat_hash_set.h"
#include "absl/log/absl_check.h"
#include "absl/log/absl_log.h"
#include "absl/status/status.h"
#include "absl/status/status_macros.h"
#include "absl/strings/numbers.h"
#include "absl/strings/str_cat.h"
#include "absl/strings/str_join.h"
#include "absl/strings/str_replace.h"
#include "absl/strings/str_split.h"
#include "absl/strings/string_view.h"
#include "absl/strings/strip.h"
#include "darts.h"
#include "filesystem.h"
#include "normalizer.h"
#include "ret_check.h"
#include "util.h"

#ifdef ENABLE_NFKC_COMPILE
#include <unicode/errorcode.h>
#include <unicode/locid.h>
#include <unicode/normlzr.h>
#include <unicode/numfmt.h>
#include <unicode/rbnf.h>
#include <unicode/utypes.h>
#endif  // ENABLE_NFKC_COMPILE

#ifndef DISABLE_EMBEDDED_DATA
#include "normalization_rule.h"
#endif

namespace sentencepiece::normalizer {
namespace {

// Limit recursion depth to prevent stack overflow on deep or cyclic tries.
// Must be at namespace scope (not local scope) to avoid MSVC lambda capture
// bugs (C3493) in DecompileCharsMap.
constexpr int kMaxDepth = 1000;

#ifndef ENABLE_NFKC_COMPILE
constexpr absl::string_view kCompileError =
    "NFK compile is not enabled. rebuild with -DSPM_ENABLE_NFKC_COMPILE=ON";
#endif

#ifdef ENABLE_NFKC_COMPILE
// Normalize `input` with ICU's normalizer with `mode`.
Builder::Chars UnicodeNormalize(UNormalizationMode mode,
                                const Builder::Chars& input) {
  const std::string utf8 = string_util::UnicodeTextToUTF8(input);
  ABSL_CHECK(!utf8.empty());

  icu::UnicodeString ustr = icu::UnicodeString::fromUTF8(utf8.c_str());

  UErrorCode status = U_ZERO_ERROR;
  icu::UnicodeString dst;
  icu::Normalizer::normalize(ustr, mode, 0, dst, status);
  ABSL_CHECK(U_SUCCESS(status));
  std::string normalized;
  normalized.reserve(dst.length() * 3);
  dst.toUTF8String(normalized);
  return string_util::UTF8ToUnicodeText(normalized);
}

Builder::Chars ToNFKD(const Builder::Chars& input) {
  return UnicodeNormalize(UNORM_NFKD, input);
}

Builder::Chars ToNFKC(const Builder::Chars& input) {
  return UnicodeNormalize(UNORM_NFKC, input);
}

Builder::Chars ToNFC(const Builder::Chars& input) {
  return UnicodeNormalize(UNORM_NFC, input);
}

Builder::Chars ToNFD(const Builder::Chars& input) {
  return UnicodeNormalize(UNORM_NFD, input);
}

// Given an NFKD-normalized string, returns a set of all strings which are
// normalized into the same `nfkd`. `norm2orig` is the normalized to
// un-normalized character mapping.
std::vector<Builder::Chars> ExpandUnnormalized(
    const Builder::Chars& nfkd,
    const absl::flat_hash_map<char32_t, absl::flat_hash_set<char32_t>>&
        norm2orig) {
  ABSL_CHECK(!nfkd.empty());
  std::vector<Builder::Chars> results;
  for (const auto c : norm2orig.at(nfkd[0])) {
    results.push_back({c});
  }
  for (size_t i = 1; i < nfkd.size(); ++i) {
    const auto& orig = norm2orig.at(nfkd[i]);
    std::vector<Builder::Chars> new_results;
    for (const auto& r : results) {
      for (const auto c : orig) {
        new_results.emplace_back(r);
        new_results.back().push_back(c);
      }
    }
    results = std::move(new_results);
  }
  ABSL_CHECK_EQ(nfkd.size(), results[0].size());
  return results;
}
#endif  // ENABLE_NFKC_COMPILE

// Normalizes `src` with `chars_map` and returns normalized Chars.
// `max_len` specifies the maximum length of the key in `chars_map`.
Builder::Chars Normalize(const Builder::CharsMap& chars_map,
                         const Builder::Chars& src, int max_len) {
  ABSL_CHECK_GE(max_len, 1);
  Builder::Chars normalized;

  for (size_t i = 0; i < src.size();) {
    auto it = chars_map.end();
    const size_t slice = std::min<size_t>(i + max_len, src.size());
    // starts with the longest prefix.
    Builder::Chars key(src.begin() + i, src.begin() + slice);
    while (!key.empty()) {
      it = chars_map.find(key);
      if (it != chars_map.end()) {
        break;
      }
      key.pop_back();  // remove the last character.
    }

    // Consumes one character when no rule is found.
    if (it == chars_map.end()) {
      normalized.push_back(src[i]);
      ++i;
    } else {
      std::copy(it->second.begin(), it->second.end(),
                std::back_inserter(normalized));
      i += it->first.size();
    }
  }

  return normalized;
}

absl::Status IsValidNormalizerData(absl::string_view blob_data) {
  NormalizerSpec spec;
  spec.set_precompiled_charsmap(blob_data.data(), blob_data.size());
  const Normalizer normalizer(spec);
  return normalizer.status();
}

}  // namespace

// static
absl::Status Builder::CompileCharsMap(const CharsMap& chars_map,
                                      std::string* output) {
  RET_CHECK(output);
  RET_CHECK(!chars_map.empty());

  ABSL_LOG(INFO) << "Loading CharsMap of size=" << chars_map.size();

  for (const auto& p : chars_map) {
    if (p.first.empty()) {
      return absl::InvalidArgumentError("Source string cannot be empty.");
    }
    if (p.first == p.second) {
      return absl::InvalidArgumentError("Identity conversion is not allowed.");
    }
  }

  // Aggregates the same target strings to save footprint.
  std::map<Chars, int> normalized2pos;
  for (const auto& p : chars_map) {
    normalized2pos[p.second] = 0;
  }

  std::string normalized;
  for (auto& p : normalized2pos) {
    p.second = normalized.size();  // stores the pointer (position).
    const std::string utf8_out = string_util::UnicodeTextToUTF8(p.first);
    RET_CHECK(string_util::IsStructurallyValid(utf8_out));
    normalized += utf8_out;
    normalized += '\0';
  }

  std::vector<std::pair<std::string, int>> kv;  // key-value of Trie.
  for (const auto& p : chars_map) {
    // The value of Trie stores the pointer to the normalized string.
    const std::string utf8_in = string_util::UnicodeTextToUTF8(p.first);
    RET_CHECK(!utf8_in.empty());
    RET_CHECK(string_util::IsStructurallyValid(utf8_in));
    kv.emplace_back(utf8_in, normalized2pos.at(p.second));
  }

  std::sort(kv.begin(), kv.end());
  std::vector<const char*> key(kv.size());
  std::vector<int> value(kv.size());
  for (size_t i = 0; i < kv.size(); ++i) {
    key[i] = kv[i].first.c_str();
    value[i] = kv[i].second;
  }

  Darts::DoubleArray trie;
  RET_CHECK_EQ(0, trie.build(key.size(), const_cast<char**>(key.data()),
                             nullptr, value.data()))
      << "cannot build double-array";

  int max_nodes_size = 0;
  std::vector<Darts::DoubleArray::result_pair_type> results(
      2 * Normalizer::kMaxTrieResultsSize);
  for (const char* str : key) {
    const int num_nodes = trie.commonPrefixSearch(str, results.data(),
                                                  results.size(), strlen(str));
    max_nodes_size = std::max(num_nodes, max_nodes_size);
  }
  RET_CHECK_LT(max_nodes_size, Normalizer::kMaxTrieResultsSize)
      << "This charmaps contain many shared prefix. "
      << "The number of shared prefix must be less than "
      << Normalizer::kMaxTrieResultsSize;

  absl::string_view trie_blob(static_cast<const char*>(trie.array()),
                              trie.size() * trie.unit_size());
  *output = Normalizer::EncodePrecompiledCharsMap(trie_blob, normalized);
  ABSL_RETURN_IF_ERROR(IsValidNormalizerData(*output));

  ABSL_LOG(INFO) << "Generated normalizer blob. size=" << output->size();

  return absl::OkStatus();
}

// static
absl::Status Builder::DecompileCharsMap(absl::string_view blob,
                                        Builder::CharsMap* chars_map) {
  RET_CHECK(chars_map);
  chars_map->clear();

  absl::string_view trie_blob;
  absl::string_view normalized;
  std::string buf;
  ABSL_RETURN_IF_ERROR(Normalizer::DecodePrecompiledCharsMap(
      blob, &trie_blob, &normalized, &buf));

  Darts::DoubleArray trie;
  // copy array as try_blob may not be 4-byte aligned.
  trie.copy_array(reinterpret_cast<const char*>(trie_blob.data()),
                  trie_blob.size());

  if (!trie.validate(normalized.size())) {
    return absl::InternalError(
        "Trie data contains out-of-bounds node references.");
  }

  std::string key;
  bool value_out_of_range = false;
  // Limit recursion depth to prevent stack overflow on deep or cyclic tries.
  bool depth_limit_exceeded = false;
  std::function<void(size_t, size_t, int)> traverse;

  traverse = [&traverse, &key, &trie, &normalized, &chars_map,
              &value_out_of_range, &depth_limit_exceeded](
                 size_t node_pos, size_t key_pos, int depth) -> void {
    if (depth > kMaxDepth) {
      depth_limit_exceeded = true;
      return;
    }
    for (int c = 0; c <= 255; ++c) {
      key.push_back(static_cast<char>(c));
      size_t copied_node_pos = node_pos;
      size_t copied_key_pos = key_pos;
      // Note: `copied_(node|key)_pos` are non-const references.
      // They store the new positions after node traversal.
      const Darts::DoubleArray::result_type result = trie.traverse(
          key.data(), copied_node_pos, copied_key_pos, key.size());
      if (result >= -1) {   // node exists.
        if (result >= 0) {  // has a value after transition.
          // The value is an offset into `normalized`. A crafted charsmap can
          // store an offset that points past the block, so bound it before
          // dereferencing.
          if (static_cast<size_t>(result) >= normalized.size()) {
            value_out_of_range = true;
          } else {
            const size_t null_pos = normalized.find('\0', result);
            if (null_pos == absl::string_view::npos) {
              value_out_of_range = true;
            } else {
              const absl::string_view value =
                  normalized.substr(result, null_pos - result);
              Chars key_chars;
              Chars value_chars;
              const auto key_unicode = string_util::UTF8ToUnicodeText(key);
              key_chars.reserve(key_unicode.size());
              for (const auto c : key_unicode) {
                key_chars.push_back(c);
              }
              const auto value_unicode = string_util::UTF8ToUnicodeText(value);
              value_chars.reserve(value_unicode.size());
              for (const auto c : value_unicode) {
                value_chars.push_back(c);
              }
              (*chars_map)[key_chars] = value_chars;
            }
          }
        }
        // Recursively traverse.
        traverse(copied_node_pos, copied_key_pos, depth + 1);
      }
      key.pop_back();
    }
  };

  traverse(0, 0, 0);

  if (value_out_of_range) {
    return absl::InternalError(
        "Normalization rule value offset is out of range.");
  }

  if (depth_limit_exceeded) {
    return absl::InternalError("Max recursion depth exceeded in decompile.");
  }

  return absl::OkStatus();
}

// static
absl::Status Builder::GetPrecompiledCharsMap(absl::string_view name,
                                             std::string* output) {
  RET_CHECK(output);

  if (name == "identity") {
    output->clear();
    return absl::OkStatus();
  }

  if (!std::all_of(name.begin(), name.end(), [](auto c) {
        return (c >= 'a' && c <= 'z') || c == '_' || c == '-';
      })) {
    return absl::StatusBuilder(absl::StatusCode::kInvalidArgument)
           << "Invalid charsmap name " << name;
  }

#ifndef DISABLE_EMBEDDED_DATA
  for (size_t i = 0; i < kNormalizationRules_size; ++i) {
    const auto* blob = &kNormalizationRules_blob[i];
    if (blob->name == name) {
      output->assign(blob->data, blob->size);
      return IsValidNormalizerData(*output);
    }
  }
#else   // DISABLE_EMBEDDED_DATA
  {
    const std::string filename =
        absl::StrCat(filesystem::JoinPath(GetDataDir(), name), ".bin");
    auto input = filesystem::NewReadableFile(filename, true /* is binary */);
    if (input->status().ok()) {
      input->ReadAll(output);
      return IsValidNormalizerData(*output);
    }
  }
#endif  // DISABLE_EMBEDDED_DATA

  return absl::StatusBuilder(absl::StatusCode::kNotFound)
         << "No precompiled charsmap is found: " << name << " in "
         << GetDataDir();
}

#ifdef ENABLE_NFKC_COMPILE
namespace {
absl::Status BuildMapInternal(
    Builder::CharsMap* chars_map,
    std::function<Builder::Chars(const Builder::Chars&)> composer,
    std::function<Builder::Chars(const Builder::Chars&)> decomposer) {
#ifdef ENABLE_NFKC_COMPILE
  // Set of fully NFKD decomposed characters.
  std::set<Builder::Chars> nfkd_decomposed;

  // Fully normalized one character to unnormalized one character map.
  absl::flat_hash_map<char32_t, absl::flat_hash_set<char32_t>> norm2orig;

  Builder::CharsMap nfkc_map;  // The final NFKC mapping.

  constexpr int kMaxUnicode = 0x10FFFF;
  for (char32_t cp = 1; cp <= kMaxUnicode; ++cp) {
    if (!U_IS_UNICODE_CHAR(cp)) {
      continue;
    }
    // Aggregates single character to fully NFKC normalized characters.
    const auto nfkc = composer({cp});
    if (nfkc.size() >= 2 || (nfkc.size() == 1 && nfkc[0] != cp)) {
      nfkc_map[{cp}] = nfkc;
    }
    const auto nfkd = decomposer({cp});
    if (nfkd.size() == 1) {
      // Aggregates reverse mapping from normalized to unnormalized character.
      norm2orig[nfkd[0]].insert(cp);
    } else {
      // One character is decomposed into multiple characters.
      nfkd_decomposed.insert(nfkd);
    }
  }

  for (const auto& nfkd : nfkd_decomposed) {
    const auto nfkc = composer(nfkd);
    // This case is already covered by single-character to NFKC mapping.
    if (nfkc == nfkd) {
      continue;
    }
    // Expand all possible sequences which are normalized into the same
    // `nfkd`.
    for (const auto& nfkd_orig : ExpandUnnormalized(nfkd, norm2orig)) {
      if (nfkd_orig != nfkc) {
        nfkc_map[nfkd_orig] = nfkc;
      }
    }
  }

  ABSL_RETURN_IF_ERROR(Builder::RemoveRedundantMap(&nfkc_map));
  *chars_map = std::move(nfkc_map);
#endif  // ENABLE_NFKC_COMPILE
  return absl::OkStatus();
}
}  // namespace
#endif  // ENABLE_NFKC_COMPILE

// static
absl::Status Builder::BuildNFKCMap(CharsMap* chars_map) {
#ifdef ENABLE_NFKC_COMPILE
  ABSL_LOG(INFO) << "Running BuildNFKCMap";
  return BuildMapInternal(chars_map, ToNFKC, ToNFKD);
#else
  ABSL_LOG(ERROR) << kCompileError;
  return absl::OkStatus();
#endif
}

// static
absl::Status Builder::BuildNFCMap(CharsMap* chars_map) {
#ifdef ENABLE_NFKC_COMPILE
  ABSL_LOG(INFO) << "Running BuildNFCMap";
  return BuildMapInternal(chars_map, ToNFC, ToNFD);
#else
  ABSL_LOG(ERROR) << kCompileError;
  return absl::OkStatus();
#endif
}

absl::Status Builder::BuildNmtNFKCMap(CharsMap* chars_map) {
#ifdef ENABLE_NFKC_COMPILE
  ABSL_LOG(INFO) << "Running BuildNmtNFKCMap";

  CharsMap nfkc_map;
  ABSL_RETURN_IF_ERROR(BuildNFKCMap(&nfkc_map));
  ABSL_RETURN_IF_ERROR(MergeNmtMap(&nfkc_map));
  ABSL_RETURN_IF_ERROR(RemoveRedundantMap(&nfkc_map));

  *chars_map = std::move(nfkc_map);
#else
  ABSL_LOG(ERROR) << kCompileError;
#endif

  return absl::OkStatus();
}

// static
absl::Status Builder::MergeUnicodeCaseFoldMap(Builder::CharsMap* chars_map) {
#ifdef ENABLE_NFKC_COMPILE
  for (auto& c : *chars_map) {
    std::vector<char32_t> trg;
    trg.reserve(c.second.size());
    for (char32_t c : c.second) {
      trg.push_back(u_foldCase(c, U_FOLD_CASE_DEFAULT));
    }
    c.second = trg;
  }

  constexpr int kMaxUnicode = 0x10FFFF;
  for (char32_t cp = 1; cp <= kMaxUnicode; ++cp) {
    if (!U_IS_UNICODE_CHAR(cp)) {
      continue;
    }
    if (chars_map->find({cp}) != chars_map->end()) continue;
    const char32_t trg = u_foldCase(cp, U_FOLD_CASE_DEFAULT);
    if (trg != cp) (*chars_map)[{cp}] = {trg};
  }

  ABSL_RETURN_IF_ERROR(RemoveRedundantMap(chars_map));
#endif

  return absl::OkStatus();
}

// static
absl::Status Builder::MergeNmtMap(Builder::CharsMap* chars_map) {
  // Other code points considered as whitespace.
  (*chars_map)[{0x0009}] = {0x20};  // TAB
  (*chars_map)[{0x000A}] = {0x20};  // LINE FEED
  (*chars_map)[{0x000C}] = {0x20};  // FORM FEED
  (*chars_map)[{0x000D}] = {0x20};  // CARRIAGE RETURN
  (*chars_map)[{0x061C}] = {0x20};  // ARABIC LETTER MARK
  (*chars_map)[{0x1680}] = {0x20};  // OGHAM SPACE MARK
  (*chars_map)[{0x200B}] = {0x20};  // ZERO WIDTH SPACE
  (*chars_map)[{0x200E}] = {0x20};  // LEFT-TO-RIGHT MARK
  (*chars_map)[{0x200F}] = {0x20};  // RIGHT-TO-LEFT MARK
  (*chars_map)[{0x2028}] = {0x20};  // LINE SEPARATOR
  (*chars_map)[{0x2029}] = {0x20};  // PARAGRAPH SEPARATOR
  (*chars_map)[{0x2581}] = {0x20};  // LOWER ONE EIGHT BLOCK
  (*chars_map)[{0xFEFF}] = {0x20};  // ZERO WIDTH NO-BREAK
  (*chars_map)[{0xFFFD}] = {0x20};  // REPLACEMENT CHARACTER
  (*chars_map)[{0x200C}] = {0x20};  // ZERO WIDTH NON-JOINER
  //  (*chars_map)[{0x200D}] = {0x20};  // ZERO WIDTH JOINER

  // Ascii Control characters
  (*chars_map)[{0x0001}] = {};
  (*chars_map)[{0x0002}] = {};
  (*chars_map)[{0x0003}] = {};
  (*chars_map)[{0x0004}] = {};
  (*chars_map)[{0x0005}] = {};
  (*chars_map)[{0x0006}] = {};
  (*chars_map)[{0x0007}] = {};
  (*chars_map)[{0x0008}] = {};
  (*chars_map)[{0x000B}] = {};
  (*chars_map)[{0x000E}] = {};
  (*chars_map)[{0x000F}] = {};
  (*chars_map)[{0x0010}] = {};
  (*chars_map)[{0x0011}] = {};
  (*chars_map)[{0x0012}] = {};
  (*chars_map)[{0x0013}] = {};
  (*chars_map)[{0x0014}] = {};
  (*chars_map)[{0x0015}] = {};
  (*chars_map)[{0x0016}] = {};
  (*chars_map)[{0x0017}] = {};
  (*chars_map)[{0x0018}] = {};
  (*chars_map)[{0x0019}] = {};
  (*chars_map)[{0x001A}] = {};
  (*chars_map)[{0x001B}] = {};
  (*chars_map)[{0x001C}] = {};
  (*chars_map)[{0x001D}] = {};
  (*chars_map)[{0x001E}] = {};
  (*chars_map)[{0x001F}] = {};

  //  <control-007F>..<control-009F>
  (*chars_map)[{0x007F}] = {};
  (*chars_map)[{0x008F}] = {};
  (*chars_map)[{0x009F}] = {};

  // Do not normalize FULL_WIDTH TILDE, since FULL_WIDTH TILDE
  // and HALF_WIDTH TILDE are used differently in Japanese.
  (*chars_map).erase({0xFF5E});

  return absl::OkStatus();
}

// static
absl::Status Builder::BuildNFKC_CFMap(CharsMap* chars_map) {
#ifdef ENABLE_NFKC_COMPILE
  CharsMap nfkc_map;
  ABSL_RETURN_IF_ERROR(Builder::BuildNFKCMap(&nfkc_map));
  ABSL_RETURN_IF_ERROR(Builder::MergeUnicodeCaseFoldMap(&nfkc_map));
  *chars_map = std::move(nfkc_map);
#else
  ABSL_LOG(ERROR) << kCompileError;
#endif

  return absl::OkStatus();
}

//  static
absl::Status Builder::BuildNmtNFKC_CFMap(CharsMap* chars_map) {
#ifdef ENABLE_NFKC_COMPILE
  CharsMap nfkc_map;
  ABSL_RETURN_IF_ERROR(Builder::BuildNmtNFKCMap(&nfkc_map));
  ABSL_RETURN_IF_ERROR(Builder::MergeUnicodeCaseFoldMap(&nfkc_map));
  *chars_map = std::move(nfkc_map);
#else
  ABSL_LOG(ERROR) << kCompileError;
#endif

  return absl::OkStatus();
}

// static
absl::Status Builder::BuildNFKDMap(CharsMap* chars_map) {
#ifdef ENABLE_NFKC_COMPILE
  constexpr int kMaxUnicode = 0x10FFFF;
  for (char32_t cp = 1; cp <= kMaxUnicode; ++cp) {
    if (!U_IS_UNICODE_CHAR(cp)) {
      continue;
    }
    const auto nfkd = ToNFKD({cp});
    if (nfkd.size() >= 2 || (nfkd.size() == 1 && nfkd[0] != cp)) {
      (*chars_map)[{cp}] = nfkd;
    }
  }
#else
  ABSL_LOG(ERROR) << kCompileError;
#endif
  return absl::OkStatus();
}

// static
absl::Status Builder::BuildNFDMap(CharsMap* chars_map) {
#ifdef ENABLE_NFKC_COMPILE
  constexpr int kMaxUnicode = 0x10FFFF;
  for (char32_t cp = 1; cp <= kMaxUnicode; ++cp) {
    if (!U_IS_UNICODE_CHAR(cp)) {
      continue;
    }
    const auto nfd = ToNFD({cp});
    if (nfd.size() >= 2 || (nfd.size() == 1 && nfd[0] != cp)) {
      (*chars_map)[{cp}] = nfd;
    }
  }

#else
  ABSL_LOG(ERROR) << kCompileError;
#endif
  return absl::OkStatus();
}

// static
absl::Status Builder::BuildNFKD_CFMap(CharsMap* chars_map) {
#ifdef ENABLE_NFKC_COMPILE
  CharsMap nfkd_map;
  ABSL_RETURN_IF_ERROR(Builder::BuildNFKDMap(&nfkd_map));
  ABSL_RETURN_IF_ERROR(Builder::MergeUnicodeCaseFoldMap(&nfkd_map));
  *chars_map = std::move(nfkd_map);
#else
  ABSL_LOG(ERROR) << kCompileError;
#endif
  return absl::OkStatus();
}

// static
absl::Status Builder::BuildNFC_CFMap(CharsMap* chars_map) {
#ifdef ENABLE_NFKC_COMPILE
  CharsMap nfc_map;
  ABSL_RETURN_IF_ERROR(Builder::BuildNFCMap(&nfc_map));
  ABSL_RETURN_IF_ERROR(Builder::MergeUnicodeCaseFoldMap(&nfc_map));
  *chars_map = std::move(nfc_map);
#else
  ABSL_LOG(ERROR) << kCompileError;
#endif
  return absl::OkStatus();
}

// static
absl::Status Builder::BuildNFD_CFMap(CharsMap* chars_map) {
#ifdef ENABLE_NFKC_COMPILE
  CharsMap nfd_map;
  ABSL_RETURN_IF_ERROR(Builder::BuildNFDMap(&nfd_map));
  ABSL_RETURN_IF_ERROR(Builder::MergeUnicodeCaseFoldMap(&nfd_map));
  *chars_map = std::move(nfd_map);
#else
  ABSL_LOG(ERROR) << kCompileError;
#endif
  return absl::OkStatus();
}

// static
absl::Status Builder::LoadCharsMap(absl::string_view filename,
                                   CharsMap* chars_map) {
  ABSL_LOG(INFO) << "Loading mapping file: " << filename.data();
  RET_CHECK(chars_map);

  auto input = filesystem::NewReadableFile(filename);

  ABSL_RETURN_IF_ERROR(input->status());

  std::string line;
  chars_map->clear();
  while (input->ReadLine(&line)) {
    std::vector<std::string> fields =
        absl::StrSplit(line, '\t', absl::AllowEmpty());
    ABSL_CHECK(!fields.empty());
    if (fields.size() == 1) {
      fields.emplace_back("");  // Deletion rule.
    }
    std::vector<char32_t> src;
    std::vector<char32_t> trg;
    for (auto s : absl::StrSplit(fields[0], ' ')) {
      if (s.empty()) {
        continue;
      }
      absl::ConsumePrefix(&s, "U+");
      uint32_t cp = 0;
      RET_CHECK(absl::SimpleHexAtoi(s, &cp)) << "Invalid hex codepoint: " << s;
      src.push_back(static_cast<char32_t>(cp));
    }
    for (auto s : absl::StrSplit(fields[1], ' ')) {
      if (s.empty()) {
        continue;
      }
      absl::ConsumePrefix(&s, "U+");
      uint32_t cp = 0;
      RET_CHECK(absl::SimpleHexAtoi(s, &cp)) << "Invalid hex codepoint: " << s;
      trg.push_back(static_cast<char32_t>(cp));
    }
    RET_CHECK(!src.empty());
    (*chars_map)[src] = trg;
  }

  return absl::OkStatus();
}

// static
absl::Status Builder::SaveCharsMap(absl::string_view filename,
                                   const Builder::CharsMap& chars_map) {
  auto output = filesystem::NewWritableFile(filename);
  ABSL_RETURN_IF_ERROR(output->status());

  for (const auto& c : chars_map) {
    std::vector<std::string> src;
    std::vector<std::string> trg;
    for (char32_t v : c.first) {
      src.push_back(absl::StrFormat("%X", v));
    }
    for (char32_t v : c.second) {
      trg.push_back(absl::StrFormat("%X", v));
    }
    std::string line = absl::StrJoin(src, " ") + "\t" +
                       absl::StrJoin(trg, " ") + "\t# " +
                       string_util::UnicodeTextToUTF8(c.first) + " => " +
                       string_util::UnicodeTextToUTF8(c.second);
    line = absl::StrReplaceAll(
        line,
        {{"\b", " "}, {"\v", " "}, {"\f", " "}, {"\n", " "}, {"\r", " "}});
    output->WriteLine(line);
  }

  return absl::OkStatus();
}

// static
absl::Status Builder::RemoveRedundantMap(CharsMap* chars_map) {
  RET_CHECK(chars_map);

  CharsMap new_chars_map;
  size_t max_len = 0;
  for (const auto& p : *chars_map) {
    max_len = std::max(p.first.size(), max_len);
    if (p.first.size() == 1) {
      new_chars_map.insert(p);
    }
  }
  RET_CHECK_GT(max_len, 0);

  // Checks whether the rules with size of `len` can be normalized by
  // the rules with size of [1 .. len - 1].
  for (size_t len = 2; len <= max_len; ++len) {
    for (const auto& p : *chars_map) {
      if (p.first.size() == len &&
          p.second != Normalize(new_chars_map, p.first, len - 1)) {
        new_chars_map.insert(p);
      }
    }
  }

  // Verify all characters in `chars_map` are normalized by `new_chars_map`.
  for (const auto& p : *chars_map) {
    RET_CHECK_EQ(p.second, Normalize(new_chars_map, p.first, max_len));
  }

  *chars_map = std::move(new_chars_map);

  return absl::OkStatus();
}
}  // namespace sentencepiece::normalizer
