// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <stdint.h>

#include <optional>
#include <string>
#include <utility>

#include "base/test/task_environment.h"
#include "base/unguessable_token.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/fuzztest/src/fuzztest/fuzztest.h"
#include "url/fuzz_test_utils.h"
#include "url/gurl.h"
#include "url/mojom/origin.mojom.h"
#include "url/mojom/url_test.mojom.h"
#include "url/origin.h"
#include "url/scheme_host_port.h"
#include "url/url_util.h"

namespace url {

class UrlTestImpl : public mojom::UrlTest {
 public:
  explicit UrlTestImpl(mojo::PendingReceiver<mojom::UrlTest> receiver)
      : receiver_(this, std::move(receiver)) {}

  // UrlTest:
  void BounceUrl(const GURL& in, BounceUrlCallback callback) override {
    std::move(callback).Run(in);
  }

  void BounceOrigin(const Origin& in, BounceOriginCallback callback) override {
    std::move(callback).Run(in);
  }

 private:
  mojo::Receiver<UrlTest> receiver_;
};

class MojoGURLStructTraitsTest : public ::testing::Test {
 public:
  MojoGURLStructTraitsTest()
      : url_test_impl_(url_test_remote_.BindNewPipeAndPassReceiver()) {}

  GURL BounceUrl(const GURL& input) {
    GURL output;
    EXPECT_TRUE(url_test_remote_->BounceUrl(input, &output));
    return output;
  }

  void ExpectSerializationRoundtrips(const GURL& input) {
    SCOPED_TRACE(testing::Message()
                 << "Input GURL: " << input.possibly_invalid_spec());
    GURL output = BounceUrl(input);

    // We want to test each component individually to make sure its range was
    // correctly serialized and deserialized, not just the spec.
    EXPECT_EQ(input.possibly_invalid_spec(), output.possibly_invalid_spec());
    EXPECT_EQ(input.is_valid(), output.is_valid());
    EXPECT_EQ(input.GetScheme(), output.GetScheme());
    EXPECT_EQ(input.GetUsername(), output.GetUsername());
    EXPECT_EQ(input.GetPassword(), output.GetPassword());
    EXPECT_EQ(input.GetHost(), output.GetHost());
    EXPECT_EQ(input.GetPort(), output.GetPort());
    EXPECT_EQ(input.GetPath(), output.GetPath());
    EXPECT_EQ(input.GetQuery(), output.GetQuery());
    EXPECT_EQ(input.GetRef(), output.GetRef());
  }

  Origin BounceOrigin(const Origin& input) {
    Origin output;
    EXPECT_TRUE(url_test_remote_->BounceOrigin(input, &output));
    return output;
  }

 private:
  base::test::SingleThreadTaskEnvironment task_environment;
  mojo::Remote<mojom::UrlTest> url_test_remote_;
  UrlTestImpl url_test_impl_;
};

// Mojo version of chrome IPC test in url/ipc/url_param_traits_unittest.cc.
TEST_F(MojoGURLStructTraitsTest, Basic) {
  const char* serialize_cases[] = {
      "http://www.google.com/",
      "http://user:pass@host.com:888/foo;bar?baz#nop",
  };

  for (const char* test_input : serialize_cases) {
    SCOPED_TRACE(testing::Message() << "Test input: " << test_input);
    GURL input(test_input);
    ExpectSerializationRoundtrips(input);
  }
}

// Test of an excessively long GURL.
TEST_F(MojoGURLStructTraitsTest, ExcessivelyLongUrl) {
  const std::string url =
      std::string("http://example.org/").append(kMaxURLChars + 1, 'a');
  GURL input(url.c_str());
  GURL output = BounceUrl(input);
  EXPECT_TRUE(output.is_empty());
}

// Returns a URL string whose canonicalized spec is `canonical_length`
// characters long. The string itself is two characters shorter, because
// canonicalization escapes its space as "%20".
std::string MakeUrlStringWithCanonicalLength(size_t canonical_length) {
  std::string url_string = "http://example.org/";
  url_string.append(canonical_length - url_string.size() - 4, 'a');
  url_string.append(" b");
  return url_string;
}

// Test that a URL whose canonicalized spec is exactly kMaxURLChars long is
// accepted, even though canonicalization lengthened it.
TEST_F(MojoGURLStructTraitsTest, CanonicalizedSpecAtMaxURLChars) {
  std::string url_string = MakeUrlStringWithCanonicalLength(kMaxURLChars);
  GURL expected(url_string);
  ASSERT_LT(url_string.size(), kMaxURLChars);
  ASSERT_EQ(expected.possibly_invalid_spec().length(), kMaxURLChars);

  mojom::UrlPtr input = mojom::Url::New(std::move(url_string));
  GURL output;
  EXPECT_TRUE(mojo::test::SerializeAndDeserialize<mojom::Url>(input, output));
  EXPECT_TRUE(output == expected);
}

// Test that deserialization rejects a URL string within kMaxURLChars whose
// canonicalized spec is longer than kMaxURLChars.
TEST_F(MojoGURLStructTraitsTest, CanonicalizedSpecExceedsMaxURLChars) {
  std::string url_string = MakeUrlStringWithCanonicalLength(kMaxURLChars + 2);
  ASSERT_LE(url_string.size(), kMaxURLChars);
  ASSERT_GT(GURL(url_string).possibly_invalid_spec().length(), kMaxURLChars);

  mojom::UrlPtr input = mojom::Url::New(std::move(url_string));
  GURL output;
  EXPECT_FALSE(mojo::test::SerializeAndDeserialize<mojom::Url>(input, output));
}

// Test for the GURL testcase based on https://crbug.com/1214098 (which in turn
// was based on ContentSecurityPolicyBrowserTest.FileURLs).
TEST_F(MojoGURLStructTraitsTest, WindowsDriveInPathReplacement) {
  {
    // #1: Try creating a file URL with a non-empty hostname.
    GURL url_without_windows_drive_letter("file://hostname/");
    EXPECT_EQ("/", url_without_windows_drive_letter.GetPath());
    EXPECT_EQ("hostname", url_without_windows_drive_letter.GetHost());
    ExpectSerializationRoundtrips(url_without_windows_drive_letter);
  }

  {
    // #2: Use GURL::Replacement to create a GURL with 1) a path that starts
    // with a Windows drive letter and 2) has a non-empty hostname (inherited
    // from `url_without_windows_drive_letter` above). This used to not go
    // through the DoParseUNC path that normally strips the hostname (for more
    // details, see https://crbug.com/1214098#c4).
    GURL::Replacements repl;
    const std::string kNewPath = "/C:/dir/file.txt";
    repl.SetPathStr(kNewPath);
    GURL url_made_with_replace_components =
        GURL("file://hostname/").ReplaceComponents(repl);

    EXPECT_EQ(kNewPath, url_made_with_replace_components.GetPath());
    EXPECT_EQ("hostname", url_made_with_replace_components.GetHost());
    EXPECT_EQ("file://hostname/C:/dir/file.txt",
              url_made_with_replace_components.spec());
    // This is the MAIN VERIFICATION in this test. This used to fail on Windows,
    // see https://crbug.com/1214098.
    ExpectSerializationRoundtrips(url_made_with_replace_components);
  }

  {
    // #3: Try to create a URL with a Windows drive letter and a non-empty
    // hostname directly.
    GURL url_created_directly("file://hostname/C:/dir/file.txt");
    EXPECT_EQ("/C:/dir/file.txt", url_created_directly.GetPath());
    EXPECT_EQ("hostname", url_created_directly.GetHost());
    EXPECT_EQ("file://hostname/C:/dir/file.txt", url_created_directly.spec());
    ExpectSerializationRoundtrips(url_created_directly);

    // The URL created directly and the URL created through ReplaceComponents
    // should be the same.
    GURL::Replacements repl;
    const std::string kNewPath = "/C:/dir/file.txt";
    repl.SetPathStr(kNewPath);
    GURL url_made_with_replace_components =
        GURL("file://hostname/").ReplaceComponents(repl);
    EXPECT_EQ(url_created_directly.spec(),
              url_made_with_replace_components.spec());
  }

  {
    // #4: Try to create a URL with a Windows drive letter and "localhost" as
    // hostname directly.
    GURL url_created_directly("file://localhost/C:/dir/file.txt");
    EXPECT_EQ("/C:/dir/file.txt", url_created_directly.GetPath());
    EXPECT_EQ("", url_created_directly.GetHost());
    EXPECT_EQ("file:///C:/dir/file.txt", url_created_directly.spec());
    ExpectSerializationRoundtrips(url_created_directly);

    // The URL created directly and the URL created through ReplaceComponents
    // should be the same.
    GURL::Replacements repl;
    const std::string kNewPath = "/C:/dir/file.txt";
    repl.SetPathStr(kNewPath);
    GURL url_made_with_replace_components =
        GURL("file://localhost/").ReplaceComponents(repl);
    EXPECT_EQ(url_created_directly.spec(),
              url_made_with_replace_components.spec());
  }
}

// Test of basic Origin serialization.
TEST_F(MojoGURLStructTraitsTest, OriginSerialization) {
  Origin non_unique = Origin::UnsafelyCreateTupleOriginWithoutNormalization(
                          "http", "www.google.com", 80)
                          .value();
  Origin output = BounceOrigin(non_unique);
  EXPECT_EQ(non_unique, output);
  EXPECT_FALSE(output.opaque());

  Origin unique1;
  Origin unique2 = non_unique.DeriveNewOpaqueOrigin();
  EXPECT_NE(unique1, unique2);
  EXPECT_NE(unique2, unique1);
  EXPECT_NE(unique2, non_unique);
  output = BounceOrigin(unique1);
  EXPECT_TRUE(output.opaque());
  EXPECT_EQ(unique1, output);
  Origin output2 = BounceOrigin(unique2);
  EXPECT_EQ(unique2, output2);
  EXPECT_NE(unique2, output);
  EXPECT_NE(unique1, output2);

  Origin normalized =
      Origin::CreateFromNormalizedTuple("http", "www.google.com", 80);
  EXPECT_EQ(normalized, non_unique);
  output = BounceOrigin(normalized);
  EXPECT_EQ(normalized, output);
  EXPECT_EQ(non_unique, output);
  EXPECT_FALSE(output.opaque());
}

// Test that deserialization fails for an origin whose tuple (or precursor tuple
// if opaque) can't come from a valid GURL. For example, "chrome://" is not a
// valid GURL, so ("chrome", "", 0) is not a valid tuple. This is a regression
// test for https://crbug.com/586171393.
TEST_F(MojoGURLStructTraitsTest, OriginDeserializationWithEmptyHost) {
  ScopedSchemeRegistryForTests scoped_registry;
  AddStandardScheme("chrome", SCHEME_WITH_HOST);

  auto can_deserialize = [](std::string scheme, std::string host,
                            std::optional<base::UnguessableToken> nonce) {
    mojom::OriginPtr input =
        mojom::Origin::New(std::move(scheme), std::move(host), 0, nonce);
    Origin output;
    return mojo::test::SerializeAndDeserialize<mojom::Origin>(input, output);
  };
  const base::UnguessableToken nonce = base::UnguessableToken::Create();

  EXPECT_FALSE(can_deserialize("chrome", "", std::nullopt));
  EXPECT_FALSE(can_deserialize("chrome", "", nonce));
  EXPECT_TRUE(can_deserialize("chrome", "host", std::nullopt));
  EXPECT_TRUE(can_deserialize("chrome", "host", nonce));

  // Among `SCHEME_WITH_HOST` schemes, only file: may have an empty host.
  EXPECT_TRUE(can_deserialize("file", "", std::nullopt));
  EXPECT_TRUE(can_deserialize("file", "", nonce));
}

TEST_F(MojoGURLStructTraitsTest, OriginDeserializationWithNonCanonicalScheme) {
  ScopedSchemeRegistryForTests scoped_registry;
  AddStandardScheme("chrome-error", SCHEME_WITH_HOST);
  AddNoAccessScheme("chrome-error");

  auto can_deserialize = [](std::string scheme, std::string host,
                            uint16_t port) {
    mojom::OriginPtr input = mojom::Origin::New(
        std::move(scheme), std::move(host), port, std::nullopt);
    Origin output;
    return mojo::test::SerializeAndDeserialize<mojom::Origin>(input, output);
  };

  EXPECT_FALSE(can_deserialize("HTTPS", "example.com", 443));
  EXPECT_FALSE(can_deserialize("CHROME-ERROR", "chromewebdata", 0));
  EXPECT_FALSE(can_deserialize("chrome-error", "chromewebdata", 0));
  EXPECT_TRUE(can_deserialize("https", "example.com", 443));
}

TEST_F(MojoGURLStructTraitsTest, OriginDeserializationWithLocalNonStandard) {
  ScopedSchemeRegistryForTests scoped_registry;
  AddLocalScheme("content");

  auto can_deserialize = [](std::string host, uint16_t port,
                            std::optional<base::UnguessableToken> nonce) {
    mojom::OriginPtr input =
        mojom::Origin::New("content", std::move(host), port, nonce);
    Origin output;
    return mojo::test::SerializeAndDeserialize<mojom::Origin>(input, output);
  };
  const base::UnguessableToken nonce = base::UnguessableToken::Create();

  EXPECT_FALSE(can_deserialize("", 1, std::nullopt));
  EXPECT_FALSE(can_deserialize("", 1, nonce));
  EXPECT_FALSE(can_deserialize("\x15", 0, std::nullopt));
  EXPECT_FALSE(can_deserialize("a/b", 0, nonce));

  EXPECT_TRUE(can_deserialize("", 0, std::nullopt));
  EXPECT_TRUE(can_deserialize("host", 0, std::nullopt));
  EXPECT_TRUE(can_deserialize("host", 123, nonce));
}

// Test that the "kMaxURLChars" values are the same in url.mojom and
// url_constants.cc.
TEST_F(MojoGURLStructTraitsTest, TestMaxURLChars) {
  EXPECT_EQ(kMaxURLChars, mojom::kMaxURLChars);
}

namespace {

void ExpectOriginMojoRoundTrip(const Origin& origin) {
  Origin roundtrip;
  EXPECT_TRUE(
      mojo::test::SerializeAndDeserialize<mojom::Origin>(origin, roundtrip));
  EXPECT_EQ(origin, roundtrip);
}

class OriginMojomTraitsFuzzTest {
 public:
  void DeserializedOriginInvariants(const std::string& scheme,
                                    const std::string& host,
                                    uint16_t port,
                                    bool is_opaque) {
    // Use a hard-coded `kNonce` because the nonce value doesn't affect
    // deserialization (keeping the fuzzing effort focused on scheme, host, and
    // port).
    static const base::UnguessableToken kNonce =
        base::UnguessableToken::CreateForTesting(1, 2);
    std::optional<base::UnguessableToken> nonce =
        is_opaque ? std::optional(kNonce) : std::nullopt;

    mojom::OriginPtr input = mojom::Origin::New(scheme, host, port, nonce);
    Origin origin;
    if (!mojo::test::SerializeAndDeserialize<mojom::Origin>(input, origin)) {
      return;
    }

    EXPECT_EQ(is_opaque, origin.opaque());
    const SchemeHostPort& tuple = origin.GetTupleOrPrecursorTupleIfOpaque();
    EXPECT_EQ(scheme, tuple.scheme());
    EXPECT_EQ(host, tuple.host());
    EXPECT_EQ(port, tuple.port());
    ExpectOriginMojoRoundTrip(origin);

    if (origin.opaque()) {
      ExpectOpaqueOriginInvariants(origin);
    } else {
      ExpectNonOpaqueOriginInvariants(origin);
    }
  }

  void GurlToOriginInvariants(const std::string& url_str) {
    GURL url(url_str);
    Origin origin = Origin::Create(url);

    ExpectOriginMojoRoundTrip(origin);

    if (url.is_valid()) {
      EXPECT_TRUE(origin.CanBeDerivedFrom(url))
          << "url=" << url << " origin=" << origin;

      Origin derived = origin.DeriveNewOpaqueOrigin();
      ExpectOpaqueOriginInvariants(derived);
      ExpectOriginMojoRoundTrip(derived);
      EXPECT_TRUE(derived.CanBeDerivedFrom(url))
          << "url=" << url << " derived=" << derived;
    }

    if (origin.opaque()) {
      ExpectOpaqueOriginInvariants(origin);
      EXPECT_FALSE(origin.GetTupleOrPrecursorTupleIfOpaque().IsValid());
    } else {
      EXPECT_TRUE(url.is_valid());
      ExpectNonOpaqueOriginInvariants(origin);
    }
  }

 private:
  ScopedFuzzTestSchemes scoped_schemes_;
};

FUZZ_TEST_F(OriginMojomTraitsFuzzTest, DeserializedOriginInvariants)
    .WithDomains(FuzzSchemeDomain(),
                 FuzzHostDomain(),
                 FuzzPortDomain(),
                 fuzztest::Arbitrary<bool>())
    .WithSeeds({{"std-with-host", "", 0, false},
                {"std-with-host", "", 0, true},
                {"file", "", 0, false},
                {"https", "example.com", 443, false},
                {"https", "example.com", 443, true},
                {"", "", 0, true}});

FUZZ_TEST_F(OriginMojomTraitsFuzzTest, GurlToOriginInvariants)
    .WithDomains(FuzzUrlDomain())
    .WithSeeds({"https://example.com/", "blob:https://example.com/uuid",
                "blob:null/uuid", "filesystem:http://example.com/temporary/",
                "local-nonstandard://host:123/", "file:///etc/hosts"});

}  // namespace

}  // namespace url
