// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/media/media_engagement_preloaded_list.h"

#include <cstdint>
#include <optional>
#include <utility>

#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/files/file_util.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/path_service.h"
#include "base/strings/string_number_conversions.h"
#include "chrome/browser/media/media_engagement_preload.pb.h"
#include "net/base/lookup_string_in_fixed_set.h"
#include "url/origin.h"
#include "url/url_canon.h"
#include "url/url_constants.h"

// static
MediaEngagementPreloadedList* MediaEngagementPreloadedList::GetInstance() {
  static base::NoDestructor<MediaEngagementPreloadedList> instance;
  return instance.get();
}

// static
std::optional<std::vector<uint8_t>> MediaEngagementPreloadedList::ParseFromFile(
    const base::FilePath& path) {
  if (!base::PathExists(path)) {
    return std::nullopt;
  }

  std::string file_data;
  if (!base::ReadFileToString(path, &file_data)) {
    return std::nullopt;
  }

  chrome_browser_media::PreloadedData message;
  if (!message.ParseFromString(file_data)) {
    return std::nullopt;
  }

  return base::ToVector(base::as_byte_span(message.dafsa()));
}

MediaEngagementPreloadedList::MediaEngagementPreloadedList() {
  // This class is allowed to be instantiated on any thread.
  DETACH_FROM_SEQUENCE(sequence_checker_);
}

MediaEngagementPreloadedList::~MediaEngagementPreloadedList() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
}

bool MediaEngagementPreloadedList::loaded() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return is_loaded_;
}

bool MediaEngagementPreloadedList::empty() const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return dafsa_.empty();
}

base::WeakPtr<MediaEngagementPreloadedList>
MediaEngagementPreloadedList::GetWeakPtr() {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return weak_ptr_factory_.GetWeakPtr();
}

bool MediaEngagementPreloadedList::LoadFromFile(const base::FilePath& path) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  std::optional<std::vector<uint8_t>> dafsa = ParseFromFile(path);
  if (!dafsa.has_value()) {
    return false;
  }

  LoadFromData(std::move(*dafsa));
  return true;
}

void MediaEngagementPreloadedList::LoadFromData(std::vector<uint8_t> dafsa) {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  dafsa_ = std::move(dafsa);
  is_loaded_ = true;
}

bool MediaEngagementPreloadedList::CheckOriginIsPresent(
    const url::Origin& origin) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);

  // Check if we have loaded the data.
  if (!loaded()) {
    return false;
  }

  // Check if the data is empty.
  if (empty()) {
    return false;
  }

  // By default we are just searching for the hostname.
  std::string location(origin.host());

  // Add :<port> if we use a non-default port.
  if (origin.port() != url::DefaultPortForScheme(origin.scheme())) {
    location.push_back(':');
    std::string port(base::NumberToString(origin.port()));
    location.append(std::move(port));
  }

  // Check the string is present and check the scheme matches.
  DafsaResult result = CheckStringIsPresent(location);
  switch (result) {
    case DafsaResult::kFoundHttpsOnly:
      // Only HTTPS is allowed by default.
      if (origin.scheme() == url::kHttpsScheme) {
        return true;
      }
      break;
    case DafsaResult::kFoundHttpOrHttps:
      // Allow either HTTP or HTTPS.
      if (origin.scheme() == url::kHttpScheme ||
          origin.scheme() == url::kHttpsScheme) {
        return true;
      }
      break;
    case DafsaResult::kNotFound:
      break;
  }

  // If we do not match then we should return false.
  return false;
}

MediaEngagementPreloadedList::DafsaResult
MediaEngagementPreloadedList::CheckStringIsPresent(
    const std::string& input) const {
  DCHECK_CALLED_ON_VALID_SEQUENCE(sequence_checker_);
  return net::LookupStringInFixedSet(dafsa_, input)
      .transform([](int result) {
        return static_cast<MediaEngagementPreloadedList::DafsaResult>(result);
      })
      .value_or(DafsaResult::kNotFound);
}
