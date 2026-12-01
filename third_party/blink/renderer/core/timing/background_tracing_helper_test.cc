// Copyright 2021 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/core/timing/background_tracing_helper.h"

#include <optional>
#include <string_view>

#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/bindings/core/v8/v8_binding_for_testing.h"
#include "third_party/blink/renderer/platform/heap/garbage_collected.h"
#include "third_party/blink/renderer/platform/testing/task_environment.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"

namespace blink {

class BackgroundTracingHelperTest : public testing::Test {
 public:
  using SiteHashSet = BackgroundTracingHelper::SiteHashSet;

  BackgroundTracingHelperTest() = default;
  ~BackgroundTracingHelperTest() override = default;

  static size_t GetIdSuffixPos(StringView string) {
    return BackgroundTracingHelper::GetIdSuffixPos(string);
  }

  static uint32_t MD5Hash32(std::string_view string) {
    return BackgroundTracingHelper::MD5Hash32(string);
  }

  static uint64_t SHA256Hash64(std::string_view string) {
    return BackgroundTracingHelper::SHA256Hash64(string);
  }

  static std::pair<StringView, std::optional<uint32_t>> SplitMarkNameAndId(
      StringView mark_name) {
    return BackgroundTracingHelper::SplitMarkNameAndId(mark_name);
  }

  static bool MarkNameIsTrigger(StringView mark_name) {
    return BackgroundTracingHelper::MarkNameIsTrigger(mark_name);
  }

  static SiteHashSet ParsePerformanceMarkSiteHashes(
      const std::string& allow_list) {
    return BackgroundTracingHelper::ParsePerformanceMarkSiteHashes(allow_list);
  }

  static const std::string& GetSite(const BackgroundTracingHelper& helper) {
    return helper.site_;
  }

  static uint32_t GetSiteHash(const BackgroundTracingHelper& helper) {
    return helper.site_hash_;
  }

  test::TaskEnvironment task_environment_;
};

TEST_F(BackgroundTracingHelperTest, GetIdSuffixPos) {
  static constexpr char kFailNoSuffix[] = "nosuffixatall";
  static constexpr char kFailNoUnderscore[] = "missingunderscore123";
  static constexpr char kFailUnderscoreOnly[] = "underscoreonly_";
  static constexpr char kFailNoPrefix[] = "_123";
  EXPECT_EQ(0u, GetIdSuffixPos(kFailNoSuffix));
  EXPECT_EQ(0u, GetIdSuffixPos(kFailNoUnderscore));
  EXPECT_EQ(0u, GetIdSuffixPos(kFailUnderscoreOnly));
  EXPECT_EQ(0u, GetIdSuffixPos(kFailNoPrefix));

  static constexpr char kSuccess0[] = "success_1";
  static constexpr char kSuccess1[] = "thisworks_123";
  EXPECT_EQ(7u, GetIdSuffixPos(kSuccess0));
  EXPECT_EQ(9u, GetIdSuffixPos(kSuccess1));
}

TEST_F(BackgroundTracingHelperTest, MD5Hash32) {
  static constexpr char kFoo[] = "foo";
  static constexpr uint32_t kFooHash = 0xacbd18db;
  EXPECT_EQ(kFooHash, MD5Hash32(kFoo));

  static constexpr char kQuickFox[] =
      "the quick fox jumps over the lazy brown dog";
  static constexpr uint32_t kQuickFoxHash = 0x01275c33;
  EXPECT_EQ(kQuickFoxHash, MD5Hash32(kQuickFox));
}

TEST_F(BackgroundTracingHelperTest, SHA256Hash64) {
  static constexpr char kFoo[] = "foo";
  static constexpr uint64_t kFooHash = 0x2c26b46b68ffc68fULL;
  EXPECT_EQ(kFooHash, SHA256Hash64(kFoo));

  static constexpr char kBar[] = "bar";
  static constexpr uint64_t kBarHash = 0xfcde2b2edba56bf4ULL;
  EXPECT_EQ(kBarHash, SHA256Hash64(kBar));
}

TEST_F(BackgroundTracingHelperTest, MarkNameIsTrigger) {
  EXPECT_FALSE(MarkNameIsTrigger(""));
  EXPECT_FALSE(MarkNameIsTrigger("a"));
  EXPECT_FALSE(MarkNameIsTrigger("foo"));
  EXPECT_FALSE(MarkNameIsTrigger("aaaaaaaaa"));
  EXPECT_FALSE(MarkNameIsTrigger("trigger:"));
  EXPECT_TRUE(MarkNameIsTrigger("trigger:foo"));
}

TEST_F(BackgroundTracingHelperTest, GetMarkHashAndSequenceNumber) {
  static constexpr char kNoSuffix[] = "trigger:foo";
  static constexpr char kInvalidSuffix0[] = "trigger:foo_";
  static constexpr char kInvalidSuffix1[] = "trigger:foo123";
  static constexpr char kHasSuffix[] = "trigger:foo_123";
  static constexpr char kHasBigSuffix[] = "trigger:foo_2147483648";

  {
    auto result = SplitMarkNameAndId(kNoSuffix);
    EXPECT_EQ("foo", result.first);
    EXPECT_EQ(std::nullopt, result.second);
  }

  {
    auto result = SplitMarkNameAndId(kInvalidSuffix0);
    EXPECT_EQ("foo_", result.first);
    EXPECT_EQ(std::nullopt, result.second);
  }

  {
    auto result = SplitMarkNameAndId(kInvalidSuffix1);
    EXPECT_EQ("foo123", result.first);
    EXPECT_EQ(std::nullopt, result.second);
  }

  {
    auto result = SplitMarkNameAndId(kHasSuffix);
    EXPECT_EQ("foo", result.first);
    EXPECT_EQ(123u, result.second);
  }

  {
    auto result = SplitMarkNameAndId(kHasBigSuffix);
    EXPECT_EQ("foo", result.first);
    EXPECT_EQ(0x80000000, result.second);
  }
}

TEST_F(BackgroundTracingHelperTest, ParsePerformanceMarkSiteHashes) {
  // A list with a hash too long (> 16 chars) is invalid.
  EXPECT_EQ(SiteHashSet{},
            ParsePerformanceMarkSiteHashes("000011112222333344"));

  // Hashes shorter than 16 chars (e.g. legacy 32-bit MD5 hashes) are invalid.
  EXPECT_EQ(SiteHashSet{}, ParsePerformanceMarkSiteHashes(",abcd,"));
  EXPECT_EQ(SiteHashSet{}, ParsePerformanceMarkSiteHashes("aabbccdd"));
  EXPECT_EQ(SiteHashSet{}, ParsePerformanceMarkSiteHashes("00deadc0de"));
  EXPECT_EQ(SiteHashSet{},
            ParsePerformanceMarkSiteHashes("aabbccdd,123456789abcdef0"));

  // A list with a non-hex mark hash is invalid.
  EXPECT_EQ(SiteHashSet{}, ParsePerformanceMarkSiteHashes(
                               "123456789abcdef0,nothex0000000000"));

  // HashSet<uint64_t> empty/deleted sentinel values are invalid.
  EXPECT_EQ(SiteHashSet{}, ParsePerformanceMarkSiteHashes("0000000000000000"));
  EXPECT_EQ(SiteHashSet{}, ParsePerformanceMarkSiteHashes("ffffffffffffffff"));

  {
    auto hashes = ParsePerformanceMarkSiteHashes("");
    EXPECT_TRUE(hashes.empty());
  }

  {
    auto hashes = ParsePerformanceMarkSiteHashes(",123456789abcdef0,");
    EXPECT_EQ(1u, hashes.size());
    EXPECT_TRUE(hashes.Contains(0x123456789abcdef0ULL));
  }

  {
    // Uppercase hex with a leading zero is valid.
    auto hashes = ParsePerformanceMarkSiteHashes("0123456789ABCDEF");
    EXPECT_EQ(1u, hashes.size());
    EXPECT_TRUE(hashes.Contains(0x0123456789ABCDEFULL));
  }

  {
    // Multiple 64-bit hashes.
    auto hashes = ParsePerformanceMarkSiteHashes(
        "0123456789ABCDEF, FEDCBA9876543210, 123456789abcdef0");
    EXPECT_EQ(3u, hashes.size());
    EXPECT_TRUE(hashes.Contains(0x0123456789ABCDEFULL));
    EXPECT_TRUE(hashes.Contains(0xFEDCBA9876543210ULL));
    EXPECT_TRUE(hashes.Contains(0x123456789abcdef0ULL));
  }
}

TEST_F(BackgroundTracingHelperTest, AllowListRequiresSHA256Hash64) {
  V8TestingScope scope(KURL("https://example.com/"));
  ExecutionContext* context = scope.GetExecutionContext();

  // A 64-bit SHA-256 hash matches the origin and populates site_ and
  // site_hash_ (32-bit MD5 for trace symbolization).
  {
    SiteHashSet allow_list;
    allow_list.insert(SHA256Hash64("example.com"));
    auto* helper =
        MakeGarbageCollected<BackgroundTracingHelper>(context, allow_list);
    EXPECT_EQ("example.com", GetSite(*helper));
    EXPECT_EQ(MD5Hash32("example.com"), GetSiteHash(*helper));
  }

  // A 32-bit MD5 hash in the allow-list (even zero-padded to 64 bits) must not
  // match.
  {
    SiteHashSet allow_list;
    allow_list.insert(static_cast<uint64_t>(MD5Hash32("example.com")));
    auto* helper =
        MakeGarbageCollected<BackgroundTracingHelper>(context, allow_list);
    EXPECT_TRUE(GetSite(*helper).empty());
    EXPECT_EQ(0u, GetSiteHash(*helper));
  }

  // An unrelated 64-bit hash must not match.
  {
    SiteHashSet allow_list;
    allow_list.insert(SHA256Hash64("other.example"));
    auto* helper =
        MakeGarbageCollected<BackgroundTracingHelper>(context, allow_list);
    EXPECT_TRUE(GetSite(*helper).empty());
    EXPECT_EQ(0u, GetSiteHash(*helper));
  }
}

}  // namespace blink
