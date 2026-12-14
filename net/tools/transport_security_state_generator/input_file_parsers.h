// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_TOOLS_TRANSPORT_SECURITY_STATE_GENERATOR_INPUT_FILE_PARSERS_H_
#define NET_TOOLS_TRANSPORT_SECURITY_STATE_GENERATOR_INPUT_FILE_PARSERS_H_

#include <optional>
#include <string>
#include <string_view>

#include "base/containers/span.h"
#include "base/functional/function_ref.h"
#include "base/values.h"
#include "net/tools/transport_security_state_generator/transport_security_state_entry.h"

namespace base {
class Time;
}  // namespace base

namespace net::transport_security_state {

class Pinsets;

// Parses `json` as a JSON object containing an "entries" list of host
// dictionaries, validates that each entry has a non-empty "name" string,
// contains only keys in `valid_keys`, and parses the optional boolean
// "include_subdomains" field (rejecting non-boolean values). Invokes `on_entry`
// for each validated entry; returning false from `on_entry` aborts parsing.
// Returns the parsed root dictionary on success, or std::nullopt on failure.
std::optional<base::DictValue> ParseJsonHostEntries(
    std::string_view json,
    std::string_view file_description,
    base::span<const std::string_view> valid_keys,
    base::FunctionRef<bool(const base::DictValue& entry_dict,
                           std::string hostname,
                           bool include_subdomains)> on_entry);

// Extracts SPKI information from the preloaded pins file. The SPKI's can be
// in the form of a PEM certificate, a PEM public key, or a BASE64 string.
//
// More info on the format can be found in
// net/http/transport_security_state_static.pins
bool ParseCertificatesFile(std::string_view certs_input,
                           Pinsets* pinsets,
                           base::Time* timestamp);

// Parses the `hsts_json` string; copies the items under the "entries" key to
// `entries`.
//
// More info on the format can be found in
// net/http/transport_security_state_static.json
bool ParseHstsJson(std::string_view hsts_json,
                   TransportSecurityStateEntries* entries);

// Parses the `pins_json` string; copies the pins under the "entries" key to
// `pin_entries` and the pinsets under the "pinsets" key to `pinsets`.
//
// More info on the format can be found in
// net/http/transport_security_state_static_pins.json
bool ParsePkpJson(std::string_view pins_json,
                  PinEntries* pin_entries,
                  Pinsets* pinsets);

// Parses the `strong_keys_json` string; copies the items under the "entries"
// key to `entries`.
//
// More info on the format can be found in
// net/cert/preloaded_strong_keys_static.json
bool ParseStrongKeysJson(std::string_view strong_keys_json,
                         StrongKeyEntries* entries);

}  // namespace net::transport_security_state

#endif  // NET_TOOLS_TRANSPORT_SECURITY_STATE_GENERATOR_INPUT_FILE_PARSERS_H_
