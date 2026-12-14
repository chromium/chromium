// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/at_exit.h"
#include "base/command_line.h"
#include "base/compiler_specific.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/logging.h"
#include "base/logging/logging_settings.h"
#include "base/path_service.h"
#include "base/strings/string_view_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "net/tools/transport_security_state_generator/input_file_parsers.h"
#include "net/tools/transport_security_state_generator/pinsets.h"
#include "net/tools/transport_security_state_generator/preloaded_state_generator.h"
#include "net/tools/transport_security_state_generator/transport_security_state_entry.h"

using net::transport_security_state::PinEntries;
using net::transport_security_state::Pinsets;
using net::transport_security_state::PreloadedStateGenerator;
using net::transport_security_state::StrongKeyEntries;
using net::transport_security_state::TransportSecurityStateEntries;

namespace {

// Print the command line help.
void PrintHelp() {
  std::cout << "transport_security_state_generator <mode> <mode-args>"
            << " [--v=1]" << std::endl;
  std::cout << "  --hsts <hsts-json-file> <template-file> <output-file>"
            << std::endl;
  std::cout
      << "  --pkp <pins-json-file> <pins-file> <template-file> <output-file>"
      << std::endl;
  std::cout
      << "  --strong-keys <strong-keys-json-file> <template-file> <output-file>"
      << std::endl;
}

// Checks if there are pins with the same name or the same hash.
bool CheckForDuplicatePins(const Pinsets& pinsets) {
  std::set<std::string_view> seen_names;
  std::map<std::string_view, std::string> seen_hashes;

  for (const auto& pin : pinsets.spki_hashes()) {
    if (seen_names.find(pin.first) != seen_names.cend()) {
      LOG(ERROR) << "Duplicate pin name " << pin.first << " in pins file";
      return false;
    }
    seen_names.emplace(pin.first);

    const std::string_view hash = base::as_string_view(pin.second.span());
    auto it = seen_hashes.find(hash);
    if (it != seen_hashes.cend()) {
      LOG(ERROR) << "Duplicate pin hash for " << pin.first
                 << ", already seen as " << it->second;
      return false;
    }
    seen_hashes.emplace(hash, pin.first);
  }

  return true;
}

// Checks if there are pinsets that reference non-existing pins, if two
// pinsets share the same name, or if there are unused pins.
bool CheckCertificatesInPinsets(const Pinsets& pinsets) {
  std::set<std::string_view> pin_names;
  for (const auto& pin : pinsets.spki_hashes()) {
    pin_names.emplace(pin.first);
  }

  std::set<std::string_view> used_pin_names;
  std::set<std::string_view> pinset_names;
  for (const auto& pinset : pinsets.pinsets()) {
    if (pinset_names.find(pinset.second->name()) != pinset_names.cend()) {
      LOG(ERROR) << "Duplicate pinset name " << pinset.second->name();
      return false;
    }
    pinset_names.emplace(pinset.second->name());

    const std::vector<std::string>& good_hashes =
        pinset.second->static_spki_hashes();
    const std::vector<std::string>& bad_hashes =
        pinset.second->bad_static_spki_hashes();

    for (const auto& pin_name : good_hashes) {
      if (pin_names.find(pin_name) == pin_names.cend()) {
        LOG(ERROR) << "Pinset " << pinset.second->name()
                   << " references pin " + pin_name << " which doesn't exist";
        return false;
      }
      used_pin_names.emplace(pin_name);
    }
    for (const auto& pin_name : bad_hashes) {
      if (pin_names.find(pin_name) == pin_names.cend()) {
        LOG(ERROR) << "Pinset " << pinset.second->name()
                   << " references pin " + pin_name << " which doesn't exist";
        return false;
      }
      used_pin_names.emplace(pin_name);
    }
  }

  for (const std::string_view pin_name : pin_names) {
    if (used_pin_names.find(pin_name) == used_pin_names.cend()) {
      LOG(ERROR) << "Pin " << pin_name << " is unused.";
      return false;
    }
  }

  return true;
}

// Checks if there are two or more entries for the same hostname.
template <typename Entries>
bool CheckDuplicateEntries(const Entries& entries) {
  std::set<std::string_view> seen_entries;
  bool has_duplicates = false;
  for (const auto& entry : entries) {
    if (seen_entries.find(entry->hostname) != seen_entries.cend()) {
      LOG(ERROR) << "Duplicate entry for " << entry->hostname;
      has_duplicates = true;
    }
    seen_entries.emplace(entry->hostname);
  }
  return !has_duplicates;
}

// Checks for entries which have no effect.
bool CheckNoopEntries(const TransportSecurityStateEntries& entries) {
  for (const auto& entry : entries) {
    if (!entry->force_https) {
      if (entry->hostname == "learn.doubleclick.net") {
        // This entry is deliberately used as an exclusion.
        continue;
      }

      LOG(ERROR) << "Entry for " << entry->hostname
                 << " has no mode and no pins";
      return false;
    }
  }
  return true;
}

bool IsLowercaseAlphanumeric(char c) {
  return ((c >= 'a') && (c <= 'z')) || ((c >= '0') && (c <= '9'));
}

bool CheckHostname(std::string_view hostname) {
  bool in_component = false;
  bool most_recent_component_started_alphanumeric = false;
  for (const char& c : hostname) {
    if (!in_component) {
      most_recent_component_started_alphanumeric = IsLowercaseAlphanumeric(c);
      if (!most_recent_component_started_alphanumeric && (c != '-') &&
          (c != '_')) {
        LOG(ERROR) << hostname << " is not in canonicalized form";
        return false;
      }
      in_component = true;
    } else if (c == '.') {
      in_component = false;
    } else if (!IsLowercaseAlphanumeric(c) && (c != '-') && (c != '_')) {
      LOG(ERROR) << hostname << " is not in canonicalized form";
      return false;
    }
  }

  if (!most_recent_component_started_alphanumeric) {
    LOG(ERROR) << "The last label of " << hostname
               << " must start with a lowercase alphanumeric character";
    return false;
  }

  if (!in_component) {
    LOG(ERROR) << hostname << " must not end with a \".\"";
    return false;
  }

  return true;
}

// Checks the well-formedness of the hostnames. All hostnames should be in their
// canonicalized form because they will be matched against canonicalized input.
template <typename Entries>
bool CheckHostnames(const Entries& entries) {
  for (const auto& entry : entries) {
    if (!CheckHostname(entry->hostname)) {
      return false;
    }
  }

  return true;
}

std::optional<std::string> ReadInputFile(
    const base::FilePath::StringType& path_arg,
    std::string_view description) {
  base::FilePath filepath(path_arg);
  if (!base::PathExists(filepath)) {
    LOG(ERROR) << description << " doesn't exist.";
    return std::nullopt;
  }
  filepath = base::MakeAbsoluteFilePath(filepath);
  std::string output;
  if (!base::ReadFileToString(filepath, &output)) {
    LOG(ERROR) << "Could not read " << description << ".";
    return std::nullopt;
  }
  return output;
}

int MainHsts(const base::CommandLine::StringVector& args) {
  if (args.size() < 3U) {
    PrintHelp();
    return 1;
  }

  std::optional<std::string> hsts_json_input =
      ReadInputFile(args[0], "Input HSTS JSON file");
  if (!hsts_json_input) {
    return 1;
  }

  TransportSecurityStateEntries entries;

  if (!ParseHstsJson(*hsts_json_input, &entries)) {
    LOG(ERROR) << "Error while parsing the input files.";
    return 1;
  }

  if (!CheckDuplicateEntries(entries) || !CheckNoopEntries(entries) ||
      !CheckHostnames(entries)) {
    LOG(ERROR) << "Checks failed. Aborting.";
    return 1;
  }

  std::optional<std::string> preload_template =
      ReadInputFile(args[1], "Template file");
  if (!preload_template) {
    return 1;
  }

  std::string output;
  PreloadedStateGenerator generator;
  output = generator.GenerateHsts(*preload_template, entries);
  if (output.empty()) {
    LOG(ERROR) << "Trie generation failed.";
    return 1;
  }

  base::FilePath output_path(args[2]);
  if (!base::WriteFile(output_path, output)) {
    LOG(ERROR) << "Failed to write output.";
    return 1;
  }

  VLOG(1) << "Wrote trie containing " << entries.size() << " entries to "
          << output_path.AsUTF8Unsafe() << std::endl;

  return 0;
}

int MainPkp(const base::CommandLine::StringVector& args) {
  if (args.size() < 4U) {
    PrintHelp();
    return 1;
  }

  std::optional<std::string> pins_json_input =
      ReadInputFile(args[0], "Input pins JSON file");
  if (!pins_json_input) {
    return 1;
  }

  std::optional<std::string> certs_input =
      ReadInputFile(args[1], "Input pins file");
  if (!certs_input) {
    return 1;
  }

  PinEntries pin_entries;
  Pinsets pinsets;
  base::Time timestamp;

  if (!ParseCertificatesFile(*certs_input, &pinsets, &timestamp) ||
      !ParsePkpJson(*pins_json_input, &pin_entries, &pinsets)) {
    LOG(ERROR) << "Error while parsing the input files.";
    return 1;
  }

  if (!CheckDuplicateEntries(pin_entries) || !CheckForDuplicatePins(pinsets) ||
      !CheckCertificatesInPinsets(pinsets) || !CheckHostnames(pin_entries)) {
    LOG(ERROR) << "Checks failed. Aborting.";
    return 1;
  }

  std::optional<std::string> preload_template =
      ReadInputFile(args[2], "Template file");
  if (!preload_template) {
    return 1;
  }

  std::string output;
  PreloadedStateGenerator generator;
  output =
      generator.GeneratePkp(*preload_template, pin_entries, pinsets, timestamp);
  if (output.empty()) {
    LOG(ERROR) << "Pins generation failed.";
    return 1;
  }

  base::FilePath output_path;
  output_path = base::FilePath(args[3]);

  if (!base::WriteFile(output_path, output)) {
    LOG(ERROR) << "Failed to write output.";
    return 1;
  }

  VLOG(1) << "Wrote pins containing " << pin_entries.size()
          << " entries, referencing " << pinsets.size() << " pinsets to "
          << output_path.AsUTF8Unsafe() << std::endl;

  return 0;
}

int MainStrongKeys(const base::CommandLine::StringVector& args) {
  if (args.size() < 3U) {
    PrintHelp();
    return 1;
  }

  std::optional<std::string> strong_keys_json_input =
      ReadInputFile(args[0], "Input strong keys JSON file");
  if (!strong_keys_json_input) {
    return 1;
  }

  StrongKeyEntries entries;
  if (!ParseStrongKeysJson(*strong_keys_json_input, &entries)) {
    LOG(ERROR) << "Error while parsing the input files.";
    return 1;
  }

  if (!CheckDuplicateEntries(entries) || !CheckHostnames(entries)) {
    LOG(ERROR) << "Checks failed. Aborting.";
    return 1;
  }

  std::optional<std::string> preload_template =
      ReadInputFile(args[1], "Template file");
  if (!preload_template) {
    return 1;
  }

  PreloadedStateGenerator generator;
  std::string output = generator.GenerateStrongKeys(*preload_template, entries);
  if (output.empty()) {
    LOG(ERROR) << "Strong keys generation failed.";
    return 1;
  }

  base::FilePath output_path(args[2]);
  if (!base::WriteFile(output_path, output)) {
    LOG(ERROR) << "Failed to write output.";
    return 1;
  }

  VLOG(1) << "Wrote strong keys list containing " << entries.size()
          << " entries to " << output_path.AsUTF8Unsafe() << std::endl;

  return 0;
}

}  // namespace

int main(int argc, char* argv[]) {
  base::AtExitManager at_exit_manager;
  base::CommandLine::Init(argc, argv);
  const base::CommandLine& command_line =
      *base::CommandLine::ForCurrentProcess();

  logging::LoggingSettings settings;
  settings.logging_dest =
      logging::LOG_TO_SYSTEM_DEBUG_LOG | logging::LOG_TO_STDERR;
  logging::InitLogging(settings);

  base::CommandLine::StringVector args = command_line.GetArgs();
  if (command_line.HasSwitch("hsts")) {
    return MainHsts(args);
  } else if (command_line.HasSwitch("pkp")) {
    return MainPkp(args);
  } else if (command_line.HasSwitch("strong-keys")) {
    return MainStrongKeys(args);
  }

  PrintHelp();
  return 1;
}
