// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "net/http/http_cache_util.h"

#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace net::http_cache_util {

TEST(ValidationHeadersTest, Match) {
  HttpRequestHeaders if_none_match;
  if_none_match.SetHeader(HttpRequestHeaders::kIfNoneMatch, "v1");

  auto maybe_validation_headers = ValidationHeaders::MaybeCreate(if_none_match);
  // The result has both base::expected and std::optional
  ASSERT_TRUE(maybe_validation_headers.has_value());
  ASSERT_TRUE(maybe_validation_headers.value().has_value());

  ValidationHeaders validation_headers =
      std::move(maybe_validation_headers.value().value());

  EXPECT_TRUE(validation_headers.Match(
      *HttpResponseHeaders::Builder(HttpVersion(1, 1), "200 OK")
           .AddHeader("Etag", "v1")
           .Build()));

  EXPECT_FALSE(validation_headers.Match(
      *HttpResponseHeaders::Builder(HttpVersion(1, 1), "200 OK")
           .AddHeader("Etag", "v2")
           .Build()));

  EXPECT_FALSE(validation_headers.Match(
      *HttpResponseHeaders::Builder(HttpVersion(1, 1), "200 OK")
           .AddHeader("Etag", "")
           .Build()));

  EXPECT_FALSE(validation_headers.Match(
      *HttpResponseHeaders::Builder(HttpVersion(1, 1), "200 OK")
           .AddHeader("Last-Modified", "yesterday")
           .Build()));
}

}  // namespace net::http_cache_util
