// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "third_party/blink/renderer/platform/loader/fetch/url_loader/request_conversion.h"

#include <optional>
#include <string>

#include "net/http/http_request_headers.h"
#include "services/network/public/cpp/resource_request.h"
#include "services/network/public/mojom/referrer_policy.mojom-shared.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_load_priority.h"
#include "third_party/blink/renderer/platform/loader/fetch/resource_request.h"
#include "third_party/blink/renderer/platform/network/http_names.h"
#include "third_party/blink/renderer/platform/scheduler/test/task_environment.h"
#include "third_party/blink/renderer/platform/weborigin/kurl.h"
#include "third_party/blink/renderer/platform/weborigin/security_origin.h"
#include "third_party/blink/renderer/platform/wtf/text/atomic_string.h"
#include "third_party/blink/renderer/platform/wtf/text/wtf_string.h"

namespace blink {
namespace {

class PopulateResourceRequestTest : public testing::Test {
 protected:
  static ResourceRequestHead CreateRequest() {
    const KURL url("https://example.test/");
    ResourceRequestHead request(url);
    request.SetRequestorOrigin(SecurityOrigin::Create(url));
    request.SetReferrerPolicy(network::mojom::ReferrerPolicy::kNever);
    request.SetPriority(ResourceLoadPriority::kMedium);
    return request;
  }

  static network::ResourceRequest Populate(const ResourceRequestHead& src) {
    network::ResourceRequest dest;
    PopulateResourceRequest(src, ResourceRequestBody(), &dest);
    return dest;
  }

  test::TaskEnvironmentWithMainThreadScheduler task_environment_;
};

TEST_F(PopulateResourceRequestTest, ContentUserAgent) {
  const struct {
    const char* name;
    String content_user_agent;
    std::optional<std::string> expected;
  } kCases[] = {
      {"Null", String(), std::nullopt},
      {"Empty", g_empty_string, ""},
      {"Ascii", "Agent/1.0", "Agent/1.0"},
      // Encoded as UTF-8, like the User-Agent of a navigation request.
      {"NonAscii", String::FromUtf8("Caf\xC3\xA9/1.0 \xE5\xBE\xAE\xE4\xBF\xA1"),
       "Caf\xC3\xA9/1.0 \xE5\xBE\xAE\xE4\xBF\xA1"},
      // Trimmed like a header value.
      {"Whitespace", " Agent/1.0 ", "Agent/1.0"},
  };
  for (const auto& test_case : kCases) {
    SCOPED_TRACE(test_case.name);
    ResourceRequestHead src = CreateRequest();
    src.SetContentUserAgent(AtomicString(test_case.content_user_agent));

    network::ResourceRequest dest = Populate(src);

    EXPECT_EQ(test_case.expected, dest.content_user_agent);
    EXPECT_EQ(std::nullopt,
              dest.headers.GetHeader(net::HttpRequestHeaders::kUserAgent));
  }
}

TEST_F(PopulateResourceRequestTest, UserAgentHeaderAndContentUserAgent) {
  ResourceRequestHead src = CreateRequest();
  src.SetHttpHeaderField(http_names::kUserAgent, AtomicString("Header/1.0"));
  src.SetContentUserAgent(AtomicString("Context/1.0"));

  network::ResourceRequest dest = Populate(src);

  EXPECT_EQ("Header/1.0",
            dest.headers.GetHeader(net::HttpRequestHeaders::kUserAgent));
  EXPECT_EQ("Context/1.0", dest.content_user_agent);
}

}  // namespace
}  // namespace blink
