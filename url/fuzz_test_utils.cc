// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "url/fuzz_test_utils.h"

#include <stdint.h>

#include <array>
#include <string>
#include <utility>
#include <vector>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"
#include "url/gurl.h"
#include "url/origin.h"
#include "url/origin_abstract_tests.h"
#include "url/scheme_host_port.h"
#include "url/url_util.h"

namespace url {

void ExpectValidSchemeHostPortInvariants(const SchemeHostPort& tuple) {
  // Precondition of this function:
  EXPECT_TRUE(tuple.IsValid());

  // Verify round-tripping via component construction.
  EXPECT_EQ(tuple, SchemeHostPort(tuple.scheme(), tuple.host(), tuple.port()));

  // Verify round-tripping via `GetURL` and `Serialize`.
  GURL url = tuple.GetURL();
  EXPECT_TRUE(url.is_valid()) << "tuple=" << tuple;
  ExpectParsedUrlsEqual(GURL(tuple.Serialize()), url);
  EXPECT_EQ(tuple, SchemeHostPort(url));
}

void ExpectNonOpaqueOriginInvariants(const Origin& origin) {
  // Precondition of this function:
  EXPECT_FALSE(origin.opaque());

  // Verify that a non-opaque `origin` has a valid tuple.
  const SchemeHostPort& tuple = origin.GetTupleOrPrecursorTupleIfOpaque();
  ExpectValidSchemeHostPortInvariants(tuple);

  // Verify round-tripping via `GetURL` and `Serialize`.
  GURL origin_url = origin.GetURL();
  EXPECT_TRUE(origin_url.is_valid()) << "origin=" << origin;
  ExpectParsedUrlsEqual(GURL(origin.Serialize()), origin_url);

  // Verify round-tripping via `GetTupleOrPrecursorTupleIfOpaque`.
  GURL tuple_url = tuple.GetURL();
  EXPECT_EQ(origin, Origin::Create(tuple_url));
  EXPECT_TRUE(origin.CanBeDerivedFrom(tuple_url));
}

void ExpectOpaqueOriginInvariants(const Origin& origin) {
  // Precondition of this function:
  EXPECT_TRUE(origin.opaque());

  EXPECT_EQ("null", origin.Serialize());
  EXPECT_FALSE(origin.GetURL().is_valid());

  // Verify precursor-tuple invariants when a precursor is present.
  if (const SchemeHostPort& tuple = origin.GetTupleOrPrecursorTupleIfOpaque();
      tuple.IsValid()) {
    ExpectValidSchemeHostPortInvariants(tuple);
    GURL tuple_url = tuple.GetURL();
    EXPECT_EQ(tuple,
              Origin::Create(tuple_url).GetTupleOrPrecursorTupleIfOpaque());
    EXPECT_TRUE(origin.CanBeDerivedFrom(tuple_url));
  }
}

ScopedFuzzTestSchemes::ScopedFuzzTestSchemes() {
  AddStandardScheme("std-with-host", SCHEME_WITH_HOST);
  AddStandardScheme("std-with-host-and-port", SCHEME_WITH_HOST_AND_PORT);
  AddStandardScheme("std-without-authority", SCHEME_WITHOUT_AUTHORITY);

  AddStandardScheme("noaccess-std-with-host", SCHEME_WITH_HOST);
  AddNoAccessScheme("noaccess-std-with-host");

  AddStandardScheme("local-std-with-host", SCHEME_WITH_HOST);
  AddLocalScheme("local-std-with-host");

  AddLocalScheme("local-nonstandard");

  AddLocalScheme("local-noaccess");
  AddNoAccessScheme("local-noaccess");

  AddNoAccessScheme("noaccess");
}

ScopedFuzzTestSchemes::~ScopedFuzzTestSchemes() = default;

fuzztest::Domain<std::string> FuzzSchemeDomain() {
  // When adding new entries, please append at the end. (`known_schemes`
  // preserves this order for `ElementOf`, and FuzzTest stores choices by
  // index, so reordering can break saved crash reproducers and corpora.)
  std::vector<std::string> non_empty_schemes = {
      "http",
      "https",
      "ws",
      "wss",
      "ftp",
      "file",
      "filesystem",
      "about",
      "android",
      "data",
      "javascript",
      "blob",
      "std-with-host",
      "std-with-host-and-port",
      "std-without-authority",
      "noaccess-std-with-host",
      "local-std-with-host",
      "local-nonstandard",
      "local-noaccess",
      "noaccess",
      "unknown-scheme",
  };
  std::vector<std::string> known_schemes = {""};
  known_schemes.append_range(non_empty_schemes);
  std::vector<std::string> dict = std::move(non_empty_schemes);
  dict.append_range(std::to_array<std::string>({
      "HTTP",
      "HTTPS",
      "FILE",
      "NOACCESS-STD-WITH-HOST",
      "LOCAL-NONSTANDARD",
      "STD-WITH-HOST",
      std::string("\0", 1),
      ":",
      "+",
      "-",
      ".",
  }));
  return fuzztest::OneOf(
      fuzztest::ElementOf(std::move(known_schemes)),
      fuzztest::Arbitrary<std::string>().WithDictionary(dict));
}

fuzztest::Domain<std::string> FuzzHostDomain() {
  std::vector<std::string> dict = {
      "example.com",
      "localhost",
      "LOCALHOST",
      "127.0.0.1",
      "0.0.0.0",
      "127.0.0.1.",
      "0x7f.1",
      "2130706433",
      "[::1]",
      "[::]",
      "[::ffff:127.0.0.1]",
      "xn--n3h.net",
      "xn--",
      "☃.net",
      "a:80",
      "c:",
      "c|",
      ":",
      "/",
      "\\",
      "?",
      "#",
      "@",
      "%",
      "%20",
      "%00",
      "%2f",
      "%2F",
      "%3a",
      "%3A",
      "%5c",
      "%25",
      "..",
      ".",
      " ",
      "\r",
      "\n",
      "\t",
      std::string("\0", 1),
  };
  return fuzztest::OneOf(
      // When adding new entries, please append at the end. (FuzzTest stores
      // choices by index, so reordering can break saved crash reproducers and
      // corpora.)
      fuzztest::ElementOf<std::string>(
          {"", "example.com", "localhost", "127.0.0.1", "[::1]"}),
      fuzztest::Arbitrary<std::string>().WithDictionary(dict));
}

fuzztest::Domain<uint16_t> FuzzPortDomain() {
  return fuzztest::OneOf(
      // When adding new entries, please append at the end. (FuzzTest stores
      // choices by index, so reordering can break saved crash reproducers and
      // corpora.)
      fuzztest::ElementOf<uint16_t>({0, 21, 80, 443, 8080, 65535}),
      fuzztest::Arbitrary<uint16_t>());
}

fuzztest::Domain<std::string> FuzzUrlDomain() {
  std::vector<std::string> dict = {
      "http://",
      "https://",
      "ws://",
      "wss://",
      "ftp://",
      "file://",
      "file:///",
      "file://localhost/C:/",
      "filesystem:",
      "filesystem:http://example.com/temporary/",
      "filesystem:local-std-with-host://host/temporary/",
      "blob:",
      "blob:null/",
      "blob:https://example.com/",
      "blob:file:///",
      "blob:local-nonstandard://host/",
      "data:",
      "about:",
      "about:blank",
      "android://",
      "android:path",
      "javascript:",
      "std-with-host://",
      "std-with-host-and-port://",
      "std-without-authority://",
      "noaccess-std-with-host://",
      "local-std-with-host://",
      "local-nonstandard://",
      "local-nonstandard:",
      "local-noaccess://",
      "noaccess://",
      "unknown-scheme://",
      "localhost",
      "example.com",
      "127.0.0.1",
      "[::1]",
      "xn--n3h.net",
      ":0",
      ":21",
      ":80",
      ":443",
      ":8080",
      "/C:/",
      "%20",
      "%2f",
      "@",
      "?",
      "#",
      "\\",
  };
  return fuzztest::Arbitrary<std::string>().WithDictionary(dict);
}

}  // namespace url
