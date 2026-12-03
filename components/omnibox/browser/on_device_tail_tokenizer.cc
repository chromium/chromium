// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/omnibox/browser/on_device_tail_tokenizer.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/check.h"
#include "base/containers/fixed_flat_set.h"
#include "base/containers/flat_map.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/strings/string_util.h"
#include "components/omnibox/browser/omnibox_field_trial.h"

namespace {
// Maximum vocabulary file size that will be loaded in bytes.
static constexpr size_t kVocabFileSizeLimit = 64 * 1024;

// The max num of single char tokens where token IDs are directly mapped to
// ASCII characters.
// Token IDs greater than kNumSingleChar are special control tokens or
// multi-char tokens specified by the given vocabulary file.
static constexpr size_t kNumSingleChar = 256;

// Special control tokens.
static constexpr char kBeginQueryToken[] = "<Q>";
static constexpr char kEndQueryToken[] = "</Q>";
static constexpr char kEmptyPreviousQueryToken[] = "<NPQ>";
static constexpr char kUnknownToken[] = "<UNK>";

constexpr auto kControlTokens = base::MakeFixedFlatSet<std::string_view>(
    {kBeginQueryToken, kEndQueryToken, kEmptyPreviousQueryToken,
     kUnknownToken});

}  // namespace

OnDeviceTailTokenizer::Tokenization::Tokenization() = default;

OnDeviceTailTokenizer::Tokenization::~Tokenization() = default;

OnDeviceTailTokenizer::OnDeviceTailTokenizer() = default;

OnDeviceTailTokenizer::~OnDeviceTailTokenizer() = default;

bool OnDeviceTailTokenizer::Init(const base::FilePath& vocabulary_filepath) {
  std::string vocabulary_content;
  Reset();
  if (!base::ReadFileToStringWithMaxSize(
          vocabulary_filepath, &vocabulary_content, kVocabFileSizeLimit)) {
    DVLOG(1) << "Failed to read the vocabulary file "
             << vocabulary_filepath.LossyDisplayName();
    return false;
  }

  std::string token;
  max_token_length_ = 0;

  // The first 256 tokens are ASCII characters.
  for (size_t i = 0; i < kNumSingleChar; i++) {
    token = static_cast<char>(i);
    InsertTokenToMaps(token);
  }

  size_t found_control_tokens = 0;
  std::stringstream vocabulary(vocabulary_content);
  while (std::getline(vocabulary, token)) {
    if (token.empty()) {
      break;
    }

    // Duplicate tokens are not allowed.
    if (!InsertTokenToMaps(token)) {
      Reset();
      DVLOG(1) << "Duplicate token found: " << token;
      return false;
    }

    if (kControlTokens.contains(token)) {
      ++found_control_tokens;
    } else {
      max_token_length_ = std::max<size_t>(max_token_length_, token.size());
    }
  }

  // A valid vocabulary should include all control tokens.
  if (found_control_tokens != kControlTokens.size()) {
    DVLOG(1) << "Missing following control tokens: " << [&] {
      std::vector<std::string_view> missing_tokens;
      for (std::string_view control_token : kControlTokens) {
        if (!token_to_id_.contains(control_token)) {
          missing_tokens.push_back(control_token);
        }
      }
      return base::JoinString(missing_tokens, ", ");
    }();
    Reset();
    return false;
  }

  return IsReady();
}

bool OnDeviceTailTokenizer::IsReady() const {
  return !token_to_id_.empty();
}

void OnDeviceTailTokenizer::Reset() {
  token_to_id_.clear();
  id_to_token_.clear();
}

std::string OnDeviceTailTokenizer::IdToToken(const TokenId token_id) const {
  if (token_id < 0 || static_cast<size_t>(token_id) >= id_to_token_.size()) {
    return kUnknownToken;
  }
  return id_to_token_[token_id];
}

OnDeviceTailTokenizer::TokenId OnDeviceTailTokenizer::TokenToId(
    const std::string& token) const {
  auto match = token_to_id_.find(token);
  if (match == token_to_id_.end()) {
    // The ID for unknown token.
    return token_to_id_.find(kUnknownToken)->second;
  }
  return match->second;
}

bool OnDeviceTailTokenizer::IsBeginQueryTokenId(TokenId token_id) const {
  return token_id == TokenToId(kBeginQueryToken);
}

bool OnDeviceTailTokenizer::IsEndQueryTokenId(TokenId token_id) const {
  return token_id == TokenToId(kEndQueryToken);
}

OnDeviceTailTokenizer::TokenId OnDeviceTailTokenizer::GetEndQueryTokenId()
    const {
  return TokenToId(kEndQueryToken);
}

bool OnDeviceTailTokenizer::IsAmbiguousToken(std::string_view token) const {
  // Special tokens starting with '<' are never considered ambiguous.
  if (token.empty() || token[0] == '<') {
    return false;
  }
  // Since `token_to_id_` is sorted lexicographically and `token` is in the
  // vocabulary, it is a prefix of another vocabulary token iff the immediately
  // following entry starts with `token`.
  base::flat_map<std::string, TokenId>::const_iterator next =
      token_to_id_.upper_bound(token);
  return next != token_to_id_.end() && next->first.starts_with(token);
}

bool OnDeviceTailTokenizer::IsTokenPrintable(TokenId token_id) const {
  if (static_cast<size_t>(token_id) >= vocab_size()) {
    return false;
  }
  // If the token is not a single character, check whether it is a special
  // control token. Note other multi-char tokens which are extracted from
  // queries are always printable.
  if (static_cast<size_t>(token_id) >= kNumSingleChar) {
    return !kControlTokens.contains(id_to_token_[token_id]);
  }
  return base::IsAsciiPrintable(static_cast<char>(token_id));
}

OnDeviceTailTokenizer::TokenIds OnDeviceTailTokenizer::EncodeRawString(
    std::string_view raw_string) const {
  TokenIds token_ids;
  size_t i = 0;
  while (i < raw_string.size()) {
    // Tries longest possible matches first and reduces the length gradually
    // until a match is found.
    size_t len = std::min<size_t>(max_token_length_, raw_string.size() - i);
    while (len >= 1) {
      auto iter = token_to_id_.find(raw_string.substr(i, len));
      if (iter != token_to_id_.end()) {
        token_ids.push_back(iter->second);
        i += len;
        break;
      }
      len--;
    }

    // Unknown token is found.
    if (len == 0) {
      DVLOG(1) << "Invalid token found for raw string: " << raw_string;
      return {};
    }
  }
  return token_ids;
}

void OnDeviceTailTokenizer::TokenizePrevQuery(
    std::string_view prev_query,
    TokenIds* prev_query_token_ids) const {
  prev_query_token_ids->clear();

  if (prev_query.empty()) {
    // Uses the special control token <NPQ> to mark empty previous query.
    prev_query_token_ids->push_back(TokenToId(kEmptyPreviousQueryToken));
    return;
  }

  TokenIds token_ids = EncodeRawString(prev_query);

  if (OmniboxFieldTrial::ShouldEncodeLeadingSpaceForOnDeviceTailSuggest()) {
    prev_query_token_ids->reserve(token_ids.size() + 1);
    prev_query_token_ids->push_back(TokenToId(" "));
    prev_query_token_ids->insert(prev_query_token_ids->end(), token_ids.begin(),
                                 token_ids.end());
  } else {
    *prev_query_token_ids = std::move(token_ids);
  }
}

void OnDeviceTailTokenizer::CreatePrefixTokenization(
    std::string_view prefix,
    Tokenization* tokenization) const {
  TokenIds token_ids = EncodeRawString(prefix);
  if (token_ids.empty()) {
    return;
  }

  // Checks if the last token is ambiguous.
  std::string_view unambiguous_prefix = prefix;
  std::string_view last_token = id_to_token_[token_ids.back()];
  if (IsAmbiguousToken(last_token)) {
    DCHECK(unambiguous_prefix.ends_with(last_token));
    unambiguous_prefix.remove_suffix(last_token.size());
    tokenization->constraint_prefix = last_token;
    token_ids.pop_back();
  }

  const bool encode_leading_space =
      OmniboxFieldTrial::ShouldEncodeLeadingSpaceForOnDeviceTailSuggest();
  tokenization->unambiguous_ids.reserve(tokenization->unambiguous_ids.size() +
                                        token_ids.size() + 1 +
                                        encode_leading_space);
  // Always add begin query token at the front of the prefix.
  tokenization->unambiguous_ids.push_back(TokenToId(kBeginQueryToken));

  if (encode_leading_space) {
    tokenization->unambiguous_ids.push_back(TokenToId(" "));
  }

  tokenization->unambiguous_prefix += unambiguous_prefix;
  tokenization->unambiguous_ids.insert(tokenization->unambiguous_ids.end(),
                                       token_ids.begin(), token_ids.end());
}

bool OnDeviceTailTokenizer::InsertTokenToMaps(const std::string& token) {
  DCHECK(!token.empty());
  if (!token_to_id_.try_emplace(token, id_to_token_.size()).second) {
    return false;
  }
  id_to_token_.push_back(token);
  DCHECK_EQ(token_to_id_.size(), id_to_token_.size());
  return true;
}
