// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Fuzz tests for net::HttpNoVarySearchData. The class parses the untrusted
// `No-Vary-Search` response header and then decides whether two URLs are
// equivalent for HTTP cache / prefetch matching.

#include <stdint.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/containers/span.h"
#include "base/pickle.h"
#include "base/strings/strcat.h"
#include "net/base/pickle.h"
#include "net/http/http_no_vary_search_data.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"
#include "url/gurl.h"

namespace net {
namespace {

constexpr size_t kMaxQueryLength = 256;

GURL MakeUrl(std::string_view query) {
  return GURL(base::StrCat({"https://example.test/path?", query}));
}

// Applies the rules in `data` to two URLs that differ only in their queries.
// Since they have the same base URL, they are equivalent if and only if their
// canonicalized queries are equal.
void CompareUrls(const HttpNoVarySearchData& data,
                 std::string_view query_a,
                 std::string_view query_b) {
  const GURL a = MakeUrl(query_a);
  const GURL b = MakeUrl(query_b);
  // AreEquivalent() CHECKs that its arguments are valid.
  if (!a.is_valid() || !b.is_valid()) {
    return;
  }
  EXPECT_EQ(data.AreEquivalent(a, b),
            data.CanonicalizeQuery(a) == data.CanonicalizeQuery(b));
}

// Parses `header_value` and uses the result to compare two URLs.
void ParseHeaderAndCompareUrls(std::string_view header_value,
                               std::string_view query_a,
                               std::string_view query_b) {
  HttpNoVarySearchData::HasBooleanParamsMember(header_value);

  const auto parsed = HttpNoVarySearchData::ParseFromHeaderValue(header_value);
  if (!parsed.has_value()) {
    return;
  }
  CompareUrls(parsed.value(), query_a, query_b);

  // Whatever the serializer emits must parse back to an equal object.
  const std::optional<std::string> serialized = parsed->SerializeToString();
  if (serialized.has_value()) {
    const auto reparsed =
        HttpNoVarySearchData::ParseFromHeaderValue(*serialized);
    ASSERT_TRUE(reparsed.has_value());
    EXPECT_EQ(reparsed.value(), parsed.value());
  }
}

// Reads `pickle_data` as a pickled object, as when the persisted
// No-Vary-Search cache is loaded from disk, and uses the result to compare two
// URLs.
void DeserializeFromPickleAndCompareUrls(
    const std::vector<uint8_t>& pickle_data,
    std::string_view query_a,
    std::string_view query_b) {
  base::PickleIterator iterator = base::PickleIterator::WithData(pickle_data);
  const std::optional<HttpNoVarySearchData> data =
      ReadValueFromPickle<HttpNoVarySearchData>(iterator);
  if (!data.has_value()) {
    return;
  }
  CompareUrls(*data, query_a, query_b);

  // Anything that was accepted must survive being written out again.
  base::Pickle pickle;
  WriteToPickle(pickle, *data);
  EXPECT_EQ(ReadValueFromPickle<HttpNoVarySearchData>(pickle), data);
}

// Header values that reach every branch of the parser. These are attached to
// the domain rather than to the test, because an external fuzzing engine
// starts from the domain and never sees the seeds of the test.
std::vector<std::string> HeaderValueSeeds() {
  return {
      "params",
      "params=(\"a\")",
      "params=(\"a\" \"b\" \"c\")",
      "key-order",
      "key-order=?1",
      "params, except=(\"a\")",
      "params, except=(\"a\"), key-order",
      "params=?0",
      "params=()",
      "(\"a\")",
      "params, unknown=1",
      "params=5",
      "except=(\"a\")",
      "params, except=?1",
      "params, except=(a 1)",
      "key-order=1",
      "params=(\"a%20b\" \"c+d\")",
      "params=(\"a\" \"a\")",
      "params=(\"a\";x=1)",
  };
}

std::vector<std::string> QuerySeeds() {
  return {
      "a=1",     "a=2",       "a=1&b=2",       "b=2&a=1",    "a=1&a=2",
      "a=2&a=1", "a&b=&=c&&", "a+b=1&c%20d=2", "a=1+2#frag", "a=1&b=2&c=3&d=4",
  };
}

// Valid pickles, so that the fuzzer gets past the magic number check.
std::vector<std::vector<uint8_t>> PickleSeeds() {
  std::vector<std::vector<uint8_t>> seeds;
  const auto add_seed = [&](const HttpNoVarySearchData& data) {
    base::Pickle pickle;
    WriteToPickle(pickle, data);
    const base::span<const uint8_t> bytes = pickle.AsBytes();
    seeds.emplace_back(bytes.begin(), bytes.end());
  };
  add_seed(HttpNoVarySearchData::CreateFromNoVaryParams({}, false));
  add_seed(HttpNoVarySearchData::CreateFromNoVaryParams({"a"}, true));
  add_seed(HttpNoVarySearchData::CreateFromNoVaryParams({"a", "b"}, false));
  add_seed(HttpNoVarySearchData::CreateFromVaryParams({}, true));
  add_seed(HttpNoVarySearchData::CreateFromVaryParams({"a"}, false));
  return seeds;
}

auto HeaderValueDomain() {
  return fuzztest::String()
      .WithDictionary({"params", "key-order", "except", "?0", "?1", "=(", ")",
                       "\"", ", ", ";", "%20", "+"})
      .WithSeeds(&HeaderValueSeeds);
}

auto QueryDomain() {
  return fuzztest::String().WithMaxSize(kMaxQueryLength).WithSeeds(&QuerySeeds);
}

FUZZ_TEST(HttpNoVarySearchDataFuzzTest, ParseHeaderAndCompareUrls)
    .WithDomains(HeaderValueDomain(), QueryDomain(), QueryDomain());

FUZZ_TEST(HttpNoVarySearchDataFuzzTest, DeserializeFromPickleAndCompareUrls)
    .WithDomains(
        fuzztest::Arbitrary<std::vector<uint8_t>>().WithSeeds(&PickleSeeds),
        QueryDomain(),
        QueryDomain());

}  // namespace
}  // namespace net
