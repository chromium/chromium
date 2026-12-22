// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "content/browser/devtools/devtools_response_store.h"

#include <string>
#include <utility>

#include "base/strings/string_number_conversions.h"
#include "net/base/ip_address.h"
#include "net/base/ip_endpoint.h"
#include "net/cert/cert_status_flags.h"
#include "net/cert/x509_certificate.h"
#include "net/http/alternate_protocol_usage.h"
#include "net/ssl/ssl_info.h"
#include "net/test/cert_test_util.h"
#include "net/test/test_data_directory.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace content {

namespace {

DevToolsResponseStore::Record MakeRecord() {
  DevToolsResponseStore::Record record;
  record.cert_status = net::CERT_STATUS_DATE_INVALID;
  net::SSLInfo ssl_info;
  ssl_info.cert =
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem");
  ssl_info.cert_status = net::CERT_STATUS_DATE_INVALID;
  record.ssl_info = std::move(ssl_info);
  record.remote_endpoint = net::IPEndPoint(net::IPAddress(127, 0, 0, 1), 443);
  record.protocol = "h2";
  record.connection_reused = true;
  record.connection_id = 7;
  record.alternate_protocol_usage =
      net::AlternateProtocolUsage::ALTERNATE_PROTOCOL_USAGE_BROKEN;
  return record;
}

}  // namespace

TEST(DevToolsResponseStoreTest, FindsRecordWithEqualUrl) {
  DevToolsResponseStore store;
  store.Add("1", GURL("https://a.test/image.png"), MakeRecord());

  const DevToolsResponseStore::Record* record =
      store.Find("1", GURL("https://a.test/image.png"));
  ASSERT_TRUE(record);
  EXPECT_EQ(net::CERT_STATUS_DATE_INVALID, record->cert_status);
  ASSERT_TRUE(record->ssl_info);
  ASSERT_TRUE(record->ssl_info->cert);
  EXPECT_TRUE(record->ssl_info->cert->EqualsExcludingChain(
      net::ImportCertFromFile(net::GetTestCertsDirectory(), "ok_cert.pem")
          .get()));
  EXPECT_EQ(net::CERT_STATUS_DATE_INVALID, record->ssl_info->cert_status);
  EXPECT_EQ("h2", record->protocol);
  EXPECT_EQ(443, record->remote_endpoint.port());
  EXPECT_TRUE(record->connection_reused);
  EXPECT_EQ(7u, record->connection_id);
  EXPECT_EQ(net::AlternateProtocolUsage::ALTERNATE_PROTOCOL_USAGE_BROKEN,
            record->alternate_protocol_usage);
}

TEST(DevToolsResponseStoreTest, IgnoresFragment) {
  DevToolsResponseStore store;
  store.Add("1", GURL("https://a.test/image.png#stored"), MakeRecord());
  EXPECT_TRUE(store.Find("1", GURL("https://a.test/image.png#reported")));
  EXPECT_TRUE(store.Find("1", GURL("https://a.test/image.png")));
  EXPECT_EQ(1u, store.size());
}

// A renderer must not get the security data of one URL for a different URL.
TEST(DevToolsResponseStoreTest, RejectsDifferentUrl) {
  DevToolsResponseStore store;
  store.Add("1", GURL("https://a.test/image.png"), MakeRecord());
  EXPECT_FALSE(store.Find("1", GURL("https://b.test/image.png")));
  EXPECT_FALSE(store.Find("1", GURL("https://a.test/image.png?query")));
  EXPECT_FALSE(store.Find("1", GURL("http://a.test/image.png")));
}

TEST(DevToolsResponseStoreTest, UnknownRequestId) {
  DevToolsResponseStore store;
  EXPECT_FALSE(store.Find("1", GURL("https://a.test/image.png")));
  store.Add("1", GURL("https://a.test/image.png"), MakeRecord());
  EXPECT_FALSE(store.Find("2", GURL("https://a.test/image.png")));
}

// An empty request id cannot identify one request.
TEST(DevToolsResponseStoreTest, IgnoresEmptyRequestId) {
  DevToolsResponseStore store;
  store.Add("", GURL("https://a.test/image.png"), MakeRecord());
  EXPECT_EQ(0u, store.size());
  EXPECT_FALSE(store.Find("", GURL("https://a.test/image.png")));
}

// An invalid URL without its fragment is an empty URL. Two different invalid
// URLs must not be equal keys.
TEST(DevToolsResponseStoreTest, IgnoresInvalidUrl) {
  DevToolsResponseStore store;
  store.Add("1", GURL("invalid#fragment"), MakeRecord());
  store.Add("1", GURL(""), MakeRecord());
  EXPECT_EQ(0u, store.size());
  EXPECT_FALSE(store.Find("1", GURL("invalid#fragment")));
  EXPECT_FALSE(store.Find("1", GURL("other-invalid#fragment")));
  EXPECT_FALSE(store.Find("1", GURL()));

  store.Add("1", GURL("https://a.test/image.png"), MakeRecord());
  EXPECT_EQ(1u, store.size());
  EXPECT_FALSE(store.Find("1", GURL("invalid#fragment")));
  EXPECT_FALSE(store.Find("1", GURL()));
}

// A redirect chain has one request id. Each response of the chain keeps its
// record.
TEST(DevToolsResponseStoreTest, KeepsOneRecordForEachRedirectHop) {
  DevToolsResponseStore store;
  DevToolsResponseStore::Record redirect = MakeRecord();
  redirect.protocol = "http/1.1";
  store.Add("1", GURL("https://a.test/redirect"), std::move(redirect));
  store.Add("1", GURL("https://b.test/final"), MakeRecord());
  EXPECT_EQ(2u, store.size());

  const DevToolsResponseStore::Record* record =
      store.Find("1", GURL("https://a.test/redirect"));
  ASSERT_TRUE(record);
  EXPECT_EQ("http/1.1", record->protocol);

  record = store.Find("1", GURL("https://b.test/final"));
  ASSERT_TRUE(record);
  EXPECT_EQ("h2", record->protocol);
}

// A redirect chain can visit one URL two times (A, B, A). The later record of
// that URL replaces the earlier one.
TEST(DevToolsResponseStoreTest,
     RedirectChainThatVisitsUrlTwiceKeepsLaterRecord) {
  DevToolsResponseStore store;
  DevToolsResponseStore::Record first = MakeRecord();
  first.protocol = "http/1.1";
  store.Add("1", GURL("https://a.test/"), std::move(first));
  store.Add("1", GURL("https://b.test/"), MakeRecord());
  DevToolsResponseStore::Record third = MakeRecord();
  third.protocol = "h3";
  store.Add("1", GURL("https://a.test/"), std::move(third));
  EXPECT_EQ(2u, store.size());

  const DevToolsResponseStore::Record* record =
      store.Find("1", GURL("https://a.test/"));
  ASSERT_TRUE(record);
  EXPECT_EQ("h3", record->protocol);
}

// A renderer supplies the request id. An id that is too long gets no record,
// so the ids cannot make the store large.
TEST(DevToolsResponseStoreTest, IgnoresLongRequestId) {
  DevToolsResponseStore store;
  const std::string long_id(DevToolsResponseStore::kMaxRequestIdLength + 1,
                            'a');
  store.Add(long_id, GURL("https://a.test/"), MakeRecord());
  EXPECT_EQ(0u, store.size());
  EXPECT_FALSE(store.Find(long_id, GURL("https://a.test/")));

  const std::string max_id(DevToolsResponseStore::kMaxRequestIdLength, 'a');
  store.Add(max_id, GURL("https://a.test/"), MakeRecord());
  EXPECT_EQ(1u, store.size());
  EXPECT_TRUE(store.Find(max_id, GURL("https://a.test/")));
}

// The key has a digest of the URL, so the store has no limit for the length
// of a URL. A long URL gets a record, and only an equal URL finds it.
TEST(DevToolsResponseStoreTest, KeepsRecordForLongUrl) {
  DevToolsResponseStore store;
  const std::string long_url =
      "https://a.test/?" + std::string(100 * 1024, 'a');
  ASSERT_TRUE(GURL(long_url).is_valid());

  store.Add("1", GURL(long_url), MakeRecord());
  EXPECT_EQ(1u, store.size());
  EXPECT_TRUE(store.Find("1", GURL(long_url)));
  EXPECT_TRUE(store.Find("1", GURL(long_url + "#fragment")));
  // The URLs are different only in the last character.
  EXPECT_FALSE(store.Find("1", GURL(long_url + "a")));
  EXPECT_FALSE(store.Find("1", GURL(long_url.substr(0, long_url.size() - 1))));
}

TEST(DevToolsResponseStoreTest, SecondAddForSameUrlReplacesRecord) {
  DevToolsResponseStore store;
  store.Add("1", GURL("https://a.test/image.png"), MakeRecord());
  DevToolsResponseStore::Record second = MakeRecord();
  second.protocol = "h3";
  store.Add("1", GURL("https://a.test/image.png"), std::move(second));
  EXPECT_EQ(1u, store.size());

  const DevToolsResponseStore::Record* record =
      store.Find("1", GURL("https://a.test/image.png"));
  ASSERT_TRUE(record);
  EXPECT_EQ("h3", record->protocol);
}

TEST(DevToolsResponseStoreTest, RemovesLeastRecentlyUsedRecord) {
  DevToolsResponseStore store(/*max_size=*/2);
  store.Add("1", GURL("https://a.test/1"), MakeRecord());
  store.Add("2", GURL("https://a.test/2"), MakeRecord());
  // Use the first record, so that the second one is the oldest.
  EXPECT_TRUE(store.Find("1", GURL("https://a.test/1")));
  store.Add("3", GURL("https://a.test/3"), MakeRecord());
  EXPECT_EQ(2u, store.size());

  EXPECT_TRUE(store.Find("1", GURL("https://a.test/1")));
  EXPECT_FALSE(store.Find("2", GURL("https://a.test/2")));
  EXPECT_TRUE(store.Find("3", GURL("https://a.test/3")));
}

TEST(DevToolsResponseStoreTest, Clear) {
  DevToolsResponseStore store;
  store.Add("1", GURL("https://a.test/1"), MakeRecord());
  store.RecordMissedLookup("2", GURL("https://a.test/2"));
  store.AddUrlAlias("1", GURL("https://a.test/orig"), GURL("https://a.test/1"));
  store.Clear();
  EXPECT_EQ(0u, store.size());
  EXPECT_FALSE(store.Find("1", GURL("https://a.test/1")));
  EXPECT_FALSE(store.Add("2", GURL("https://a.test/2"), MakeRecord()));
  // Re-adding the target record must not match via the cleared alias.
  store.Add("1", GURL("https://a.test/1"), MakeRecord());
  EXPECT_FALSE(store.Find("1", GURL("https://a.test/orig")));
}

TEST(DevToolsResponseStoreTest, AddDetectsLateRecordAfterMissedLookup) {
  DevToolsResponseStore store;
  // Adding without a prior missed lookup returns false.
  EXPECT_FALSE(store.Add("1", GURL("https://a.test/1"), MakeRecord()));

  // Recording a missed lookup causes the next matching Add() to return true
  // once (ignoring URL fragments), and clears the missed-lookup entry.
  store.RecordMissedLookup("2", GURL("https://a.test/2#reported"));
  EXPECT_TRUE(store.Add("2", GURL("https://a.test/2#stored"), MakeRecord()));
  EXPECT_FALSE(store.Add("2", GURL("https://a.test/2"), MakeRecord()));

  // A different URL or request id does not match.
  store.RecordMissedLookup("3", GURL("https://a.test/3"));
  EXPECT_FALSE(store.Add("3", GURL("https://a.test/other"), MakeRecord()));
  EXPECT_FALSE(store.Add("4", GURL("https://a.test/3"), MakeRecord()));
  EXPECT_TRUE(store.Add("3", GURL("https://a.test/3"), MakeRecord()));
}

TEST(DevToolsResponseStoreTest, MissedLookupsAreBounded) {
  DevToolsResponseStore store;
  for (size_t i = 0; i <= DevToolsResponseStore::kMaxMissedLookups; ++i) {
    store.RecordMissedLookup(base::NumberToString(i),
                             GURL("https://a.test/item"));
  }
  // Entry 0 was evicted; the newest entry is still tracked.
  EXPECT_FALSE(store.Add("0", GURL("https://a.test/item"), MakeRecord()));
  EXPECT_TRUE(
      store.Add(base::NumberToString(DevToolsResponseStore::kMaxMissedLookups),
                GURL("https://a.test/item"), MakeRecord()));
}

TEST(DevToolsResponseStoreTest, UrlAliasFindsOverriddenRecord) {
  DevToolsResponseStore store;
  DevToolsResponseStore::Record record = MakeRecord();
  record.protocol = "http/1.1";
  store.AddUrlAlias("1", GURL("https://a.test/original#frag"),
                    GURL("http://b.test/overridden"));
  store.Add("1", GURL("http://b.test/overridden"), std::move(record));

  const DevToolsResponseStore::Record* found =
      store.Find("1", GURL("https://a.test/original"));
  ASSERT_TRUE(found);
  EXPECT_EQ("http/1.1", found->protocol);
  // A different request ID does not inherit the alias.
  EXPECT_FALSE(store.Find("2", GURL("https://a.test/original")));
}

TEST(DevToolsResponseStoreTest, UrlAliasFollowsChainAndIgnoresSelfAndCycles) {
  DevToolsResponseStore store;
  // Self-alias (ignoring fragment) is ignored and does not erase an existing
  // record for the same URL.
  store.Add("1", GURL("https://a.test/same"), MakeRecord());
  store.AddUrlAlias("1", GURL("https://a.test/same#a"),
                    GURL("https://a.test/same#b"));
  EXPECT_TRUE(store.Find("1", GURL("https://a.test/same")));

  // Chained aliases A -> B -> C resolve to C's record.
  DevToolsResponseStore::Record record = MakeRecord();
  record.protocol = "h3";
  store.AddUrlAlias("1", GURL("https://a.test/a"), GURL("https://b.test/b"));
  store.AddUrlAlias("1", GURL("https://b.test/b"), GURL("https://c.test/c"));
  store.Add("1", GURL("https://c.test/c"), std::move(record));

  const DevToolsResponseStore::Record* found =
      store.Find("1", GURL("https://a.test/a"));
  ASSERT_TRUE(found);
  EXPECT_EQ("h3", found->protocol);

  // Alias cycle terminates cleanly without hanging.
  store.AddUrlAlias("2", GURL("https://a.test/x"), GURL("https://a.test/y"));
  store.AddUrlAlias("2", GURL("https://a.test/y"), GURL("https://a.test/x"));
  EXPECT_FALSE(store.Find("2", GURL("https://a.test/x")));
}

TEST(DevToolsResponseStoreTest, UrlAliasAndRecordClearStaleEntriesOnWrite) {
  DevToolsResponseStore store;
  // Same-URL redirect loop: A loads first, then a second load of A is
  // overridden to B. Find(A) returns B's record rather than the stale A record.
  DevToolsResponseStore::Record stale = MakeRecord();
  stale.protocol = "h2";
  store.Add("1", GURL("https://a.test/loop"), std::move(stale));

  store.AddUrlAlias("1", GURL("https://a.test/loop"),
                    GURL("http://b.test/overridden"));
  DevToolsResponseStore::Record overridden = MakeRecord();
  overridden.protocol = "http/1.1";
  store.Add("1", GURL("http://b.test/overridden"), std::move(overridden));

  const DevToolsResponseStore::Record* found =
      store.Find("1", GURL("https://a.test/loop"));
  ASSERT_TRUE(found);
  EXPECT_EQ("http/1.1", found->protocol);

  // Reverse case: A is overridden to B, then B redirects back to A and loads A.
  // The fresh record for A supersedes the earlier alias.
  DevToolsResponseStore::Record fresh = MakeRecord();
  fresh.protocol = "h3";
  store.Add("1", GURL("https://a.test/loop"), std::move(fresh));
  found = store.Find("1", GURL("https://a.test/loop"));
  ASSERT_TRUE(found);
  EXPECT_EQ("h3", found->protocol);
}

TEST(DevToolsResponseStoreTest, RemoveErasesRecordAliasAndMissedLookup) {
  DevToolsResponseStore store;
  store.Add("1", GURL("https://a.test/1#frag"), MakeRecord());
  store.AddUrlAlias("1", GURL("https://a.test/orig"), GURL("https://a.test/1"));
  store.RecordMissedLookup("1", GURL("https://a.test/1"));

  store.Remove("1", GURL("https://a.test/1"));
  EXPECT_EQ(0u, store.size());
  EXPECT_FALSE(store.Find("1", GURL("https://a.test/1")));
  EXPECT_FALSE(store.Find("1", GURL("https://a.test/orig")));
  // Missed-lookup entry was also removed, and the alias pointing to the
  // removed target URL was erased so a later load of the target URL does not
  // match the old alias.
  EXPECT_FALSE(store.Add("1", GURL("https://a.test/1"), MakeRecord()));
  EXPECT_FALSE(store.Find("1", GURL("https://a.test/orig")));

  // Removing an alias source URL clears the alias itself.
  store.AddUrlAlias("1", GURL("https://a.test/orig2"),
                    GURL("https://a.test/1"));
  store.Remove("1", GURL("https://a.test/orig2"));
  EXPECT_FALSE(store.Find("1", GURL("https://a.test/orig2")));
  EXPECT_TRUE(store.Find("1", GURL("https://a.test/1")));
}

}  // namespace content
