// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <algorithm>
#include <cstdint>
#include <string>

#include "base/test/task_environment.h"
#include "mojo/public/cpp/bindings/pending_receiver.h"
#include "mojo/public/cpp/bindings/receiver.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "mojo/public/cpp/test_support/test_utils.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/mojom/url_test.mojom-blink.h"
#include "url/url_constants.h"

namespace blink {
namespace {

class UrlTestImpl : public url::mojom::blink::UrlTest {
 public:
  explicit UrlTestImpl(
      mojo::PendingReceiver<url::mojom::blink::UrlTest> receiver)
      : receiver_(this, std::move(receiver)) {}

  // UrlTest:
  void BounceUrl(const KURL& in, BounceUrlCallback callback) override {
    std::move(callback).Run(in);
  }

  void BounceOrigin(const scoped_refptr<const SecurityOrigin>& in,
                    BounceOriginCallback callback) override {
    std::move(callback).Run(in);
  }

 private:
  mojo::Receiver<UrlTest> receiver_;
};

// Returns a URL string whose canonicalized spec is `canonical_length`
// characters long. The string itself is two characters shorter, because
// canonicalization escapes its space as "%20".
String MakeUrlStringWithCanonicalLength(size_t canonical_length) {
  std::string url_string = "http://example.org/";
  url_string.append(canonical_length - url_string.size() - 4, 'a');
  url_string.append(" b");
  return String::FromUtf8(url_string);
}

}  // namespace

// Mojo version of chrome IPC test in url/ipc/url_param_traits_unittest.cc.
TEST(KURLSecurityOriginStructTraitsTest, Basic) {
  base::test::TaskEnvironment task_environment;

  mojo::Remote<url::mojom::blink::UrlTest> remote;
  UrlTestImpl impl(remote.BindNewPipeAndPassReceiver());

  const char* serialize_cases[] = {
      "http://www.google.com/", "http://user:pass@host.com:888/foo;bar?baz#nop",
  };

  for (const char* test_case : serialize_cases) {
    KURL input(NullUrl(), test_case);
    KURL output;
    EXPECT_TRUE(remote->BounceUrl(input, &output));

    // We want to test each component individually to make sure its range was
    // correctly serialized and deserialized, not just the spec.
    EXPECT_EQ(input.GetString(), output.GetString());
    EXPECT_EQ(input.IsValid(), output.IsValid());
    EXPECT_EQ(input.Protocol(), output.Protocol());
    EXPECT_EQ(input.User(), output.User());
    EXPECT_EQ(input.Pass(), output.Pass());
    EXPECT_EQ(input.Host(), output.Host());
    EXPECT_EQ(input.Port(), output.Port());
    EXPECT_EQ(input.GetPath(), output.GetPath());
    EXPECT_EQ(input.Query(), output.Query());
    EXPECT_EQ(input.FragmentIdentifier(), output.FragmentIdentifier());
  }

  // Test an excessively long GURL.
  {
    const std::string url =
        std::string("http://example.org/").append(url::kMaxURLChars + 1, 'a');
    KURL input(NullUrl(), url.c_str());
    KURL output;
    EXPECT_TRUE(remote->BounceUrl(input, &output));
    EXPECT_TRUE(output.IsEmpty());
  }

  // Test basic Origin serialization.
  scoped_refptr<const SecurityOrigin> non_unique =
      SecurityOrigin::CreateFromValidTuple("http", "www.google.com", 80);
  scoped_refptr<const SecurityOrigin> output;
  EXPECT_TRUE(remote->BounceOrigin(non_unique, &output));
  EXPECT_TRUE(non_unique->IsSameOriginWith(output.get()));
  EXPECT_FALSE(output->IsOpaque());

  scoped_refptr<const SecurityOrigin> unique =
      SecurityOrigin::CreateUniqueOpaque();
  EXPECT_TRUE(remote->BounceOrigin(unique, &output));
  EXPECT_TRUE(output->IsOpaque());
}

// Test that a URL whose canonicalized spec is exactly kMaxURLChars long is
// accepted, even though canonicalization lengthened it.
TEST(KURLSecurityOriginStructTraitsTest, CanonicalizedSpecAtMaxURLChars) {
  String url_string = MakeUrlStringWithCanonicalLength(url::kMaxURLChars);
  KURL expected(NullUrl(), url_string);
  ASSERT_LT(url_string.length(), url::kMaxURLChars);
  ASSERT_EQ(expected.GetString().length(), url::kMaxURLChars);

  url::mojom::blink::UrlPtr input = url::mojom::blink::Url::New(url_string);
  KURL output;
  EXPECT_TRUE(mojo::test::SerializeAndDeserialize<url::mojom::blink::Url>(
      input, output));
  EXPECT_TRUE(output == expected);
}

// Test that deserialization rejects a URL string within kMaxURLChars whose
// canonicalized spec is longer than kMaxURLChars.
TEST(KURLSecurityOriginStructTraitsTest, CanonicalizedSpecExceedsMaxURLChars) {
  String url_string = MakeUrlStringWithCanonicalLength(url::kMaxURLChars + 2);
  ASSERT_LE(url_string.length(), url::kMaxURLChars);
  ASSERT_GT(KURL(NullUrl(), url_string).GetString().length(),
            url::kMaxURLChars);

  url::mojom::blink::UrlPtr input = url::mojom::blink::Url::New(url_string);
  KURL output;
  EXPECT_FALSE(mojo::test::SerializeAndDeserialize<url::mojom::blink::Url>(
      input, output));
}

// Test that deserialization rejects a non-ASCII URL string within
// kMaxURLChars UTF-8 bytes whose canonicalized spec is longer than
// kMaxURLChars. Each U+4E00 is 3 UTF-8 bytes but canonicalizes to the
// nine characters "%E4%B8%80".
TEST(KURLSecurityOriginStructTraitsTest,
     NonAsciiCanonicalizedSpecExceedsMaxURLChars) {
  std::string utf8_url_string = "http://example.org/";
  for (size_t i = 0; i < url::kMaxURLChars / 9 + 1; ++i) {
    utf8_url_string.append("\xE4\xB8\x80");
  }
  ASSERT_LE(utf8_url_string.size(), url::kMaxURLChars);
  String url_string = String::FromUtf8(utf8_url_string);
  ASSERT_GT(KURL(NullUrl(), url_string).GetString().length(),
            url::kMaxURLChars);

  url::mojom::blink::UrlPtr input = url::mojom::blink::Url::New(url_string);
  KURL output;
  EXPECT_FALSE(mojo::test::SerializeAndDeserialize<url::mojom::blink::Url>(
      input, output));
}

// Test that deserialization rejects invalid UTF-8 wire bytes rather than
// silently producing an empty KURL.
TEST(KURLSecurityOriginStructTraitsTest, InvalidUtf8) {
  url::mojom::blink::UrlPtr input =
      url::mojom::blink::Url::New("http://example.org/X");
  Vector<uint8_t> bytes = url::mojom::blink::Url::Serialize(&input);
  auto it = std::ranges::find(bytes, static_cast<uint8_t>('X'));
  ASSERT_NE(it, bytes.end());
  *it = 0xFF;

  KURL output;
  EXPECT_FALSE(url::mojom::blink::Url::Deserialize(bytes, &output));
}

// Test that an empty wire string deserializes to an empty, non-null KURL.
TEST(KURLSecurityOriginStructTraitsTest, EmptyUrlIsNonNull) {
  url::mojom::blink::UrlPtr input = url::mojom::blink::Url::New(g_empty_string);
  KURL output;
  EXPECT_TRUE(mojo::test::SerializeAndDeserialize<url::mojom::blink::Url>(
      input, output));
  EXPECT_TRUE(output.IsEmpty());
  EXPECT_FALSE(output.IsNull());
}

}  // namespace blink
