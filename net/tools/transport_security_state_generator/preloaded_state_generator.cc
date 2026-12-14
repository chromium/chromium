// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/tools/transport_security_state_generator/preloaded_state_generator.h"

#include <algorithm>
#include <string>
#include <vector>

#include "base/logging.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/stringprintf.h"
#include "net/tools/huffman_trie/huffman/huffman_builder.h"
#include "net/tools/transport_security_state_generator/cert_util.h"
#include "net/tools/transport_security_state_generator/spki_hash.h"

namespace net::transport_security_state {

namespace {

static const char kNewLine[] = "\n";
static const char kIndent[] = "  ";

std::string FormatSPKIName(const std::string& name) {
  return "kSPKIHash_" + name;
}

std::string FormatAcceptedKeyName(const std::string& name) {
  return base::StrCat({"k", name, "AcceptableCerts"});
}

std::string FormatRejectedKeyName(const std::string& name) {
  return base::StrCat({"k", name, "RejectedCerts"});
}

std::string FormatPinsetName(const std::string& name) {
  return base::StrCat({"k", name, "Pinset"});
}

std::string FormatBool(bool value) {
  return value ? "true" : "false";
}

// Replaces the first occurrence of "[[" + name + "]]" in |*tpl| with
// |value|.
bool ReplaceTag(const std::string& name,
                const std::string& value,
                std::string* tpl) {
  std::string tag = base::StrCat({"[[", name, "]]"});

  size_t start_pos = tpl->find(tag);
  if (start_pos == std::string::npos) {
    return false;
  }

  tpl->replace(start_pos, tag.length(), value);
  return true;
}

// Formats the bytes in |bytes| as an C++ array initializer and returns the
// resulting string.
std::string FormatVectorAsArray(const std::vector<uint8_t>& bytes) {
  std::string output = "{";
  output.append(kNewLine);
  output.append(kIndent);
  output.append(kIndent);

  size_t bytes_on_current_line = 0;

  for (size_t i = 0; i < bytes.size(); ++i) {
    base::StringAppendF(&output, "0x%02x,", bytes[i]);

    bytes_on_current_line++;
    if (bytes_on_current_line >= 12 && i + 1 < bytes.size()) {
      output.append(kNewLine);
      output.append(kIndent);
      output.append(kIndent);

      bytes_on_current_line = 0;
    } else if (i + 1 < bytes.size()) {
      output.append(" ");
    }
  }

  output.append(kNewLine);
  output.append("}");

  return output;
}

std::string WritePinsetList(const std::string& name,
                            const std::vector<std::string>& pins) {
  std::string output = base::StrCat(
      {"static constexpr std::array<uint8_t, 32> const * ", name, "[] = {"});
  output.append(kNewLine);

  for (const auto& pin_name : pins) {
    output.append(kIndent);
    output.append(kIndent);
    output.append("&");
    output.append(FormatSPKIName(pin_name));
    output.append(",");
    output.append(kNewLine);
  }

  output.append("};");

  return output;
}

huffman_trie::HuffmanRepresentationTable ApproximateHuffman(
    const TransportSecurityStateEntries& entries) {
  huffman_trie::HuffmanBuilder huffman_builder;
  for (const auto& entry : entries) {
    for (const auto& c : entry->hostname) {
      huffman_builder.RecordUsage(c);
    }

    huffman_builder.RecordUsage(huffman_trie::kTerminalValue);
    huffman_builder.RecordUsage(huffman_trie::kEndOfTableValue);
  }

  return huffman_builder.ToTable();
}

}  // namespace

PreloadedStateGenerator::PreloadedStateGenerator() = default;

PreloadedStateGenerator::~PreloadedStateGenerator() = default;

std::string PreloadedStateGenerator::GenerateHsts(
    const std::string& preload_template,
    const TransportSecurityStateEntries& entries) {
  std::string output = preload_template;
  std::vector<std::unique_ptr<TransportSecurityStateTrieEntry>> trie_entries;
  std::vector<huffman_trie::TrieEntry*> raw_trie_entries;
  for (const auto& entry : entries) {
    auto trie_entry =
        std::make_unique<TransportSecurityStateTrieEntry>(entry.get());
    raw_trie_entries.push_back(trie_entry.get());
    trie_entries.push_back(std::move(trie_entry));
  }

  // The trie generation process is ran twice, the first time using an
  // approximate Huffman table. During this first run, the correct character
  // frequencies are collected which are then used to calculate the most space
  // efficient Huffman table for the given inputs. This table is used for the
  // second run.
  huffman_trie::HuffmanRepresentationTable table = ApproximateHuffman(entries);
  huffman_trie::HuffmanBuilder huffman_builder;
  huffman_trie::TrieWriter writer(table, &huffman_builder);
  uint32_t root_position;
  if (!writer.WriteEntries(raw_trie_entries, &root_position)) {
    return std::string();
  }

  huffman_trie::HuffmanRepresentationTable optimal_table =
      huffman_builder.ToTable();
  huffman_trie::TrieWriter new_writer(optimal_table, nullptr);

  if (!new_writer.WriteEntries(raw_trie_entries, &root_position)) {
    return std::string();
  }

  uint32_t new_length = new_writer.position();
  std::vector<uint8_t> huffman_tree = huffman_builder.ToVector();
  new_writer.Flush();

  ReplaceTag("HUFFMAN_TREE", FormatVectorAsArray(huffman_tree), &output);
  ReplaceTag("HSTS_TRIE", FormatVectorAsArray(new_writer.bytes()), &output);

  ReplaceTag("HSTS_TRIE_BITS", base::NumberToString(new_length), &output);
  ReplaceTag("HSTS_TRIE_ROOT", base::NumberToString(root_position), &output);

  VLOG(1) << "PreloadedStateGenerator wrote " << huffman_tree.size()
          << " bytes for the huffman table and " << new_writer.bytes().size()
          << " bytes for the trie.";

  return output;
}

std::string PreloadedStateGenerator::GeneratePkp(
    const std::string& preload_template,
    const PinEntries& pin_entries,
    const Pinsets& pinsets,
    base::Time timestamp) {
  std::string output = preload_template;

  ProcessSPKIHashes(pinsets, &output);

  ProcessPinsets(pinsets, &output);

  ProcessPinEntries(pin_entries, &output);

  ReplaceTag("PINS_LIST_TIMESTAMP", base::NumberToString(timestamp.ToTimeT()),
             &output);

  return output;
}

std::string PreloadedStateGenerator::GenerateStrongKeys(
    const std::string& preload_template,
    const StrongKeyEntries& entries) {
  std::string output = preload_template;

  std::string hosts_output;
  if (entries.empty()) {
    hosts_output =
        "base::fixed_flat_map<std::string_view, "
        "net::PreloadedStrongKeysSource::Entry, 0>()";
  } else {
    // Sort by hostname so constexpr fixed_flat_map construction does not hit
    // compiler step limits on large lists.
    std::vector<const StrongKeyEntry*> sorted_entries;
    sorted_entries.reserve(entries.size());
    for (const auto& entry : entries) {
      sorted_entries.push_back(entry.get());
    }
    std::ranges::sort(sorted_entries, {}, &StrongKeyEntry::hostname);

    hosts_output =
        base::StrCat({"base::MakeFixedFlatMap<std::string_view, "
                      "net::PreloadedStrongKeysSource::Entry>({",
                      kNewLine});
    for (const StrongKeyEntry* entry : sorted_entries) {
      base::StrAppend(&hosts_output,
                      {kIndent, "{\"", entry->hostname, "\", {",
                       FormatBool(entry->include_subdomains), "}},", kNewLine});
    }
    hosts_output.append("})");
  }

  ReplaceTag("STRONG_KEY_HOSTS", hosts_output, &output);
  return output;
}

void PreloadedStateGenerator::ProcessSPKIHashes(const Pinsets& pinset,
                                                std::string* tpl) {
  std::string output;

  const SPKIHashMap& hashes = pinset.spki_hashes();
  for (const auto& current : hashes) {
    const std::string& name = current.first;
    const SPKIHash& hash = current.second;

    base::StrAppend(&output, {"static constexpr std::array<uint8_t, 32> ",
                              FormatSPKIName(name), " = {"});
    output.append(kNewLine);

    for (size_t i = 0; i < hash.size() / 16; ++i) {
      output.append(kIndent);
      output.append(kIndent);

      for (size_t j = i * 16; j < ((i + 1) * 16); ++j) {
        base::StringAppendF(&output, "0x%02x, ", hash.span()[j]);
      }

      output.append(kNewLine);
    }

    output.append("};");
    output.append(kNewLine);
  }

  base::TrimString(output, kNewLine, &output);
  ReplaceTag("SPKI_HASHES", output, tpl);
}

void PreloadedStateGenerator::ProcessPinsets(const Pinsets& pinset,
                                             std::string* tpl) {
  std::string certs_output;
  std::string pinsets_output;

  const PinsetMap& pinsets = pinset.pinsets();
  for (const auto& current : pinsets) {
    const std::unique_ptr<Pinset>& pinset_ptr = current.second;
    std::string uppercased_name = pinset_ptr->name();
    uppercased_name[0] = base::ToUpperASCII(uppercased_name[0]);

    const std::string& accepted_pins_names =
        FormatAcceptedKeyName(uppercased_name);
    certs_output.append(
        WritePinsetList(accepted_pins_names, pinset_ptr->static_spki_hashes()));
    certs_output.append(kNewLine);

    // Initialized with a placeholder for when no public keys are rejected.
    std::string rejected_pins_names = "{}";

    if (pinset_ptr->bad_static_spki_hashes().size()) {
      rejected_pins_names = FormatRejectedKeyName(uppercased_name);
      certs_output.append(WritePinsetList(
          rejected_pins_names, pinset_ptr->bad_static_spki_hashes()));
      certs_output.append(kNewLine);
    }

    base::StrAppend(
        &pinsets_output,
        {"static constexpr net::TransportSecurityStatePinsSource::Pinset ",
         FormatPinsetName(uppercased_name), " = {", accepted_pins_names, ", ",
         rejected_pins_names, "};", kNewLine});
  }

  base::TrimString(certs_output, kNewLine, &certs_output);

  ReplaceTag("ACCEPTABLE_CERTS", certs_output, tpl);
  ReplaceTag("PINSETS", pinsets_output, tpl);
}

void PreloadedStateGenerator::ProcessPinEntries(const PinEntries& pin_entries,
                                                std::string* tpl) {
  std::string output =
      base::StrCat({"base::MakeFixedFlatMap<std::string_view, "
                    "net::TransportSecurityStatePinsSource::HostPin>({",
                    kNewLine});

  for (const auto& pin_entry : pin_entries) {
    std::string uppercased_name = pin_entry->pinset;
    uppercased_name[0] = base::ToUpperASCII(uppercased_name[0]);
    base::StrAppend(
        &output, {kIndent, "{\"", pin_entry->hostname, "\", {&",
                  FormatPinsetName(uppercased_name), ", ",
                  FormatBool(pin_entry->include_subdomains), "}},", kNewLine});
  }

  output.append("})");

  ReplaceTag("HOST_PINS", output, tpl);
}

}  // namespace net::transport_security_state
