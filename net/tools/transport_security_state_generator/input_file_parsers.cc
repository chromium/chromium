// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/tools/transport_security_state_generator/input_file_parsers.h"

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/fixed_flat_set.h"
#include "base/containers/span.h"
#include "base/functional/function_ref.h"
#include "base/json/json_reader.h"
#include "base/logging.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/time/time.h"
#include "base/values.h"
#include "net/tools/transport_security_state_generator/cert_util.h"
#include "net/tools/transport_security_state_generator/pinset.h"
#include "net/tools/transport_security_state_generator/pinsets.h"
#include "net/tools/transport_security_state_generator/spki_hash.h"
#include "third_party/boringssl/src/include/openssl/x509v3.h"

namespace net::transport_security_state {

namespace {

bool IsImportantWordInCertificateName(std::string_view name) {
  static constexpr auto kImportantWords =
      base::MakeFixedFlatSet<std::string_view>(
          {"Universal", "Global", "EV", "G1", "G2", "G3", "G4", "G5"});
  return kImportantWords.contains(name);
}

// Strips all characters not matched by the RegEx [A-Za-z0-9_] from |name| and
// returns the result.
std::string FilterName(std::string_view name) {
  std::string filtered;
  for (const char& character : name) {
    if ((character >= '0' && character <= '9') ||
        (character >= 'a' && character <= 'z') ||
        (character >= 'A' && character <= 'Z') || character == '_') {
      filtered += character;
    }
  }
  return base::ToLowerASCII(filtered);
}

// Returns true if |pin_name| is a reasonable match for the certificate name
// |name|.
bool MatchCertificateName(std::string_view name, std::string_view pin_name) {
  std::vector<std::string_view> words = base::SplitStringPiece(
      name, " ", base::TRIM_WHITESPACE, base::SPLIT_WANT_ALL);
  if (words.empty()) {
    LOG(ERROR) << "No words in certificate name for pin " << pin_name;
    return false;
  }
  std::string_view first_word = words[0];

  if (first_word.ends_with(",")) {
    first_word = first_word.substr(0, first_word.size() - 1);
  }

  if (first_word.starts_with("*.")) {
    first_word = first_word.substr(2, first_word.size() - 2);
  }

  size_t pos = first_word.find('.');
  if (pos != std::string::npos) {
    first_word = first_word.substr(0, first_word.size() - pos);
  }

  pos = first_word.find('-');
  if (pos != std::string::npos) {
    first_word = first_word.substr(0, first_word.size() - pos);
  }

  if (first_word.empty()) {
    LOG(ERROR) << "First word of certificate name (" << name << ") is empty";
    return false;
  }

  std::string filtered_word = FilterName(first_word);
  first_word = filtered_word;
  if (!base::EqualsCaseInsensitiveASCII(pin_name.substr(0, first_word.size()),
                                        first_word)) {
    LOG(ERROR) << "The first word of the certificate name (" << first_word
               << ") isn't a prefix of the variable name (" << pin_name << ")";
    return false;
  }

  for (size_t i = 0; i < words.size(); ++i) {
    std::string_view word = words[i];
    if (word == "Class" && (i + 1) < words.size()) {
      std::string class_name = base::StrCat({word, words[i + 1]});

      pos = pin_name.find(class_name);
      if (pos == std::string::npos) {
        LOG(ERROR)
            << "Certficate class specification doesn't appear in the variable "
               "name ("
            << pin_name << ")";
        return false;
      }
    } else if (word.size() == 1 && word[0] >= '0' && word[0] <= '9') {
      pos = pin_name.find(word);
      if (pos == std::string::npos) {
        LOG(ERROR) << "Number doesn't appear in the certificate variable name ("
                   << pin_name << ")";
        return false;
      }
    } else if (IsImportantWordInCertificateName(word)) {
      pos = pin_name.find(word);
      if (pos == std::string::npos) {
        LOG(ERROR) << std::string(word) +
                          " doesn't appear in the certificate variable name ("
                   << pin_name << ")";
        return false;
      }
    }
  }

  return true;
}

// Returns true iff |candidate| is not empty, the first character is in the
// range A-Z, and the remaining characters are in the ranges a-Z, 0-9, or '_'.
bool IsValidName(std::string_view candidate) {
  if (candidate.empty() || candidate[0] < 'A' || candidate[0] > 'Z') {
    return false;
  }

  bool isValid = true;
  for (const char& character : candidate) {
    isValid = (character >= '0' && character <= '9') ||
              (character >= 'a' && character <= 'z') ||
              (character >= 'A' && character <= 'Z') || character == '_';
    if (!isValid) {
      return false;
    }
  }
  return true;
}

static const char kStartOfCert[] = "-----BEGIN CERTIFICATE";
static const char kStartOfPublicKey[] = "-----BEGIN PUBLIC KEY";
static const char kEndOfCert[] = "-----END CERTIFICATE";
static const char kEndOfPublicKey[] = "-----END PUBLIC KEY";
static const char kStartOfSHA256[] = "sha256/";

enum class CertificateParserState {
  PRE_NAME,
  POST_NAME,
  IN_CERTIFICATE,
  IN_PUBLIC_KEY,
  PRE_TIMESTAMP,
};

// Valid keys for entries in the input JSON. These fields will be included in
// the output.
static constexpr char kNameJSONKey[] = "name";
static constexpr char kIncludeSubdomainsJSONKey[] = "include_subdomains";
static constexpr char kModeJSONKey[] = "mode";
static constexpr char kPinsJSONKey[] = "pins";
static constexpr char kTimestampName[] = "PinsListTimestamp";

// Additional valid keys for entries in the input JSON that will not be included
// in the output and contain metadata (e.g., for list maintenance).
static constexpr char kPolicyJSONKey[] = "policy";

}  // namespace

bool ParseCertificatesFile(std::string_view certs_input,
                           Pinsets* pinsets,
                           base::Time* timestamp) {
  if (certs_input.find("\r\n") != std::string_view::npos) {
    LOG(ERROR) << "CRLF line-endings found in the pins file. All files must "
                  "use LF (unix style) line-endings.";
    return false;
  }

  CertificateParserState current_state = CertificateParserState::PRE_NAME;
  bool timestamp_parsed = false;

  const base::CompareCase& compare_mode = base::CompareCase::INSENSITIVE_ASCII;
  std::string name;
  std::string buffer;
  std::string subject_name;
  bssl::UniquePtr<X509> certificate;
  SPKIHash hash;

  for (std::string_view line : SplitStringPiece(
           certs_input, "\n", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL)) {
    if (!line.empty() && line[0] == '#') {
      continue;
    }

    if (line.empty() && current_state == CertificateParserState::PRE_NAME) {
      continue;
    }

    switch (current_state) {
      case CertificateParserState::PRE_NAME:
        if (line == kTimestampName) {
          current_state = CertificateParserState::PRE_TIMESTAMP;
          break;
        }
        if (!IsValidName(line)) {
          LOG(ERROR) << "Invalid name in pins file: " << line;
          return false;
        }
        name = std::string(line);
        current_state = CertificateParserState::POST_NAME;
        break;
      case CertificateParserState::POST_NAME:
        if (base::StartsWith(line, kStartOfSHA256, compare_mode)) {
          if (!hash.FromString(line)) {
            LOG(ERROR) << "Invalid hash value in pins file for " << name;
            return false;
          }

          pinsets->RegisterSPKIHash(name, hash);
          current_state = CertificateParserState::PRE_NAME;
        } else if (base::StartsWith(line, kStartOfCert, compare_mode)) {
          buffer = std::string(line) + '\n';
          current_state = CertificateParserState::IN_CERTIFICATE;
        } else if (base::StartsWith(line, kStartOfPublicKey, compare_mode)) {
          buffer = std::string(line) + '\n';
          current_state = CertificateParserState::IN_PUBLIC_KEY;
        } else {
          LOG(ERROR) << "Invalid value in pins file for " << name;
          return false;
        }
        break;
      case CertificateParserState::IN_CERTIFICATE:
        buffer += std::string(line) + '\n';
        if (!base::StartsWith(line, kEndOfCert, compare_mode)) {
          continue;
        }

        certificate = GetX509CertificateFromPEM(buffer);
        if (!certificate) {
          LOG(ERROR) << "Could not parse certificate " << name;
          return false;
        }

        if (!CalculateSPKIHashFromCertificate(certificate.get(), &hash)) {
          LOG(ERROR) << "Could not extract SPKI from certificate " << name;
          return false;
        }

        if (!ExtractSubjectNameFromCertificate(certificate.get(),
                                               &subject_name)) {
          LOG(ERROR) << "Could not extract name from certificate " << name;
          return false;
        }

        if (!MatchCertificateName(subject_name, name)) {
          LOG(ERROR) << name << " is not a reasonable name for "
                     << subject_name;
          return false;
        }

        pinsets->RegisterSPKIHash(name, hash);
        current_state = CertificateParserState::PRE_NAME;
        break;
      case CertificateParserState::IN_PUBLIC_KEY:
        buffer += std::string(line) + '\n';
        if (!base::StartsWith(line, kEndOfPublicKey, compare_mode)) {
          continue;
        }

        if (!CalculateSPKIHashFromKey(buffer, &hash)) {
          LOG(ERROR) << "Could not parse the public key for " << name;
          return false;
        }

        pinsets->RegisterSPKIHash(name, hash);
        current_state = CertificateParserState::PRE_NAME;
        break;
      case CertificateParserState::PRE_TIMESTAMP:
        uint64_t timestamp_epoch;
        if (!base::StringToUint64(line, &timestamp_epoch) ||
            !base::IsValueInRangeForNumericType<time_t>(timestamp_epoch)) {
          LOG(ERROR) << "Could not parse the timestamp value";
          return false;
        }
        *timestamp = base::Time::FromTimeT(timestamp_epoch);
        if (timestamp_parsed) {
          LOG(ERROR) << "File contains multiple timestamps";
          return false;
        }
        timestamp_parsed = true;
        current_state = CertificateParserState::PRE_NAME;
        break;
      default:
        DCHECK(false) << "Unknown parser state";
    }
  }

  if (!timestamp_parsed) {
    LOG(ERROR) << "Timestamp is missing";
    return false;
  }
  return true;
}

std::optional<base::DictValue> ParseJsonHostEntries(
    std::string_view json,
    std::string_view file_description,
    base::span<const std::string_view> valid_keys,
    base::FunctionRef<bool(const base::DictValue& entry_dict,
                           std::string hostname,
                           bool include_subdomains)> on_entry) {
  std::optional<base::DictValue> root_dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_CHROMIUM_EXTENSIONS);
  if (!root_dict) {
    LOG(ERROR) << "Could not parse the input " << file_description
               << " JSON file";
    return std::nullopt;
  }

  const base::ListValue* entries_list = root_dict->FindList("entries");
  if (!entries_list) {
    LOG(ERROR) << "Could not parse the entries in the input "
               << file_description << " JSON";
    return std::nullopt;
  }

  for (size_t i = 0; i < entries_list->size(); ++i) {
    const base::DictValue* parsed = (*entries_list)[i].GetIfDict();
    if (!parsed) {
      LOG(ERROR) << "Could not parse entry " << base::NumberToString(i)
                 << " in the input " << file_description << " JSON";
      return std::nullopt;
    }

    const std::string* maybe_hostname = parsed->FindString(kNameJSONKey);
    if (!maybe_hostname) {
      LOG(ERROR) << "Could not extract the hostname for entry "
                 << base::NumberToString(i) << " from the input "
                 << file_description << " JSON";
      return std::nullopt;
    }

    if (maybe_hostname->empty()) {
      LOG(ERROR) << "The hostname for entry " << base::NumberToString(i)
                 << " is empty";
      return std::nullopt;
    }

    for (const auto [key, value] : *parsed) {
      if (!std::ranges::contains(valid_keys, key)) {
        LOG(ERROR) << "The entry for " << *maybe_hostname
                   << " contains an unknown " << key << " field";
        return std::nullopt;
      }
    }

    bool include_subdomains = false;
    if (const base::Value* include_subdomains_value =
            parsed->Find(kIncludeSubdomainsJSONKey)) {
      if (!include_subdomains_value->is_bool()) {
        LOG(ERROR) << "The entry for " << *maybe_hostname
                   << " has a non-boolean " << kIncludeSubdomainsJSONKey
                   << " field";
        return std::nullopt;
      }
      include_subdomains = include_subdomains_value->GetBool();
    }

    if (!on_entry(*parsed, *maybe_hostname, include_subdomains)) {
      return std::nullopt;
    }
  }

  return root_dict;
}

bool ParseHstsJson(std::string_view hsts_json,
                   TransportSecurityStateEntries* entries) {
  static constexpr std::array<std::string_view, 5> kValidHstsKeys = {
      kNameJSONKey, kPolicyJSONKey, kIncludeSubdomainsJSONKey,
      kModeJSONKey, kPinsJSONKey,
  };

  // See the comments in net/http/transport_security_state_static.json for more
  // info on these policies.
  static constexpr auto kValidPolicies =
      base::MakeFixedFlatSet<std::string_view>(
          {"test", "public-suffix", "google", "custom", "bulk-legacy",
           "bulk-18-weeks", "bulk-1-year", "public-suffix-requested"});

  return ParseJsonHostEntries(
             hsts_json, "HSTS", kValidHstsKeys,
             [entries](const base::DictValue& parsed, std::string hostname,
                       bool include_subdomains) {
               const std::string* policy = parsed.FindString(kPolicyJSONKey);
               if (!policy || !kValidPolicies.contains(*policy)) {
                 LOG(ERROR) << "The entry for " << hostname
                            << " does not have a valid policy";
                 return false;
               }

               const std::string* maybe_mode = parsed.FindString(kModeJSONKey);
               std::string mode = maybe_mode ? *maybe_mode : std::string();
               bool force_https = false;
               if (mode == "force-https") {
                 force_https = true;
               } else if (!mode.empty()) {
                 LOG(ERROR) << "An unknown mode is set for entry " << hostname;
                 return false;
               }

               auto entry = std::make_unique<TransportSecurityStateEntry>();
               entry->hostname = std::move(hostname);
               entry->force_https = force_https;
               entry->include_subdomains = include_subdomains;
               entries->push_back(std::move(entry));
               return true;
             })
      .has_value();
}

bool ParsePkpJson(std::string_view pins_json,
                  PinEntries* pin_entries,
                  Pinsets* pinsets) {
  static constexpr std::array<std::string_view, 3> kValidPinsKeys = {
      kNameJSONKey,
      kIncludeSubdomainsJSONKey,
      kPinsJSONKey,
  };

  std::optional<base::DictValue> pins_dict = ParseJsonHostEntries(
      pins_json, "pins", kValidPinsKeys,
      [pin_entries](const base::DictValue& parsed, std::string hostname,
                    bool include_subdomains) {
        const std::string* maybe_pinset = parsed.FindString(kPinsJSONKey);
        if (!maybe_pinset) {
          LOG(ERROR) << "Could not extract the pinset for entry " << hostname
                     << " from the input pins JSON";
          return false;
        }

        pin_entries->push_back(std::make_unique<PinEntry>(
            std::move(hostname), *maybe_pinset, include_subdomains));
        return true;
      });
  if (!pins_dict) {
    return false;
  }

  base::ListValue* pinsets_list = pins_dict->FindList("pinsets");
  if (!pinsets_list) {
    LOG(ERROR) << "Could not parse the pinsets in the input JSON";
    return false;
  }

  for (size_t i = 0; i < pinsets_list->size(); ++i) {
    const base::DictValue* parsed = (*pinsets_list)[i].GetIfDict();
    if (!parsed) {
      LOG(ERROR) << "Could not parse pinset " << base::NumberToString(i)
                 << " in the input JSON";
      return false;
    }

    const std::string* maybe_name = parsed->FindString("name");
    if (!maybe_name) {
      LOG(ERROR) << "Could not extract the name for pinset "
                 << base::NumberToString(i) << " from the input JSON";
      return false;
    }
    std::string name = *maybe_name;

    auto pinset = std::make_unique<Pinset>(name);

    const base::ListValue* pinset_static_hashes_list =
        parsed->FindList("static_spki_hashes");
    if (pinset_static_hashes_list) {
      for (const auto& hash : *pinset_static_hashes_list) {
        if (!hash.is_string()) {
          LOG(ERROR) << "Could not parse static spki hash "
                     << hash.DebugString() << " in the input JSON";
          return false;
        }
        pinset->AddStaticSPKIHash(hash.GetString());
      }
    }

    const base::ListValue* pinset_bad_static_hashes_list =
        parsed->FindList("bad_static_spki_hashes");
    if (pinset_bad_static_hashes_list) {
      for (const auto& hash : *pinset_bad_static_hashes_list) {
        if (!hash.is_string()) {
          LOG(ERROR) << "Could not parse bad static spki hash "
                     << hash.DebugString() << " in the input JSON";
          return false;
        }
        pinset->AddBadStaticSPKIHash(hash.GetString());
      }
    }

    pinsets->RegisterPinset(std::move(pinset));
  }

  return true;
}

bool ParseStrongKeysJson(std::string_view strong_keys_json,
                         StrongKeyEntries* entries) {
  static constexpr std::array<std::string_view, 2> kValidStrongKeysKeys = {
      kNameJSONKey,
      kIncludeSubdomainsJSONKey,
  };

  return ParseJsonHostEntries(
             strong_keys_json, "strong keys", kValidStrongKeysKeys,
             [entries](const base::DictValue& /*parsed*/, std::string hostname,
                       bool include_subdomains) {
               entries->push_back(std::make_unique<StrongKeyEntry>(
                   std::move(hostname), include_subdomains));
               return true;
             })
      .has_value();
}

}  // namespace net::transport_security_state
