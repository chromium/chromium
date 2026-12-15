// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/ui/autofill_image_fetcher.h"

#include <memory>
#include <utility>

#include "base/check.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/location.h"
#include "base/notreached.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "components/autofill/core/browser/metrics/autofill_metrics.h"
#include "components/autofill/core/browser/ui/autofill_image_fetcher_base.h"
#include "components/image_fetcher/core/image_fetcher.h"
#include "components/image_fetcher/core/request_metadata.h"
#include "net/traffic_annotation/network_traffic_annotation.h"
#include "ui/gfx/image/image.h"

namespace autofill {

namespace {

constexpr char kUmaClientName[] = "AutofillImageFetcher";

constexpr net::NetworkTrafficAnnotationTag kCardArtImageTrafficAnnotation =
    net::DefineNetworkTrafficAnnotation("autofill_image_fetcher",
                                        R"(
      semantics {
        sender: "Autofill Image Fetcher"
        description:
          "Fetches images for Chrome Autofill data types like credit cards or "
          "loyalty cards stored in Chrome. Images are hosted on Google static "
          "content server, the data source may come from third parties (credit "
          "card or loyalty card issuers)."
        trigger: "When a new Autofill entry bundled with a custom image URL is "
          "sent to Chrome or when an Autofill entry in the web database is "
          "refreshed and any image is missing. Example: credit cards or "
          "loyalty cards."
        user_data {
          type: NONE
        }
        data: "URL of the image to be fetched."
        destination: GOOGLE_OWNED_SERVICE
        static_content: true
        internal {
          contacts {
            email: "chrome-payments-team@google.com"
          }
        }
        last_reviewed: "2025-04-14"
      }
      policy {
        cookies_allowed: NO
        setting:
          "Users can enable or disable this feature in Chromium settings by "
          "toggling 'Payment methods, offers, and addresses using Google Pay', "
          "under 'Advanced sync settings...'."
        chrome_policy {
          AutofillCreditCardEnabled {
            policy_options {mode: MANDATORY}
            AutofillCreditCardEnabled: false
          }
        }
      })");

// Time between fetch attempts.
static constexpr base::TimeDelta kRefetchDelay = base::Minutes(2);

// Maximum number of times to attempt fetching an image.
static constexpr int kMaxFetchAttempts = 2;

}  // namespace

AutofillImageFetcher::~AutofillImageFetcher() = default;

void AutofillImageFetcher::FetchCreditCardArtImagesForURLs(
    base::span<const GURL> image_urls,
    base::span<const AutofillImageFetcherBase::ImageSize> image_sizes_unused) {
  if (!GetImageFetcher()) {
    return;
  }

  for (const auto& image_url : image_urls) {
    FetchImageForURL(image_url, ImageType::kCreditCardArtImage);
  }
}

// Only implemented in Android clients. Pay with Pix is only available in Chrome
// on Android.
void AutofillImageFetcher::FetchPixAccountImagesForURLs(
    base::span<const GURL> image_urls) {
  NOTREACHED();
}

void AutofillImageFetcher::FetchValuableImagesForURLs(
    base::span<const GURL> image_urls) {
  if (!GetImageFetcher()) {
    return;
  }

  for (const auto& image_url : image_urls) {
    FetchImageForURL(image_url, ImageType::kValuableImage);
  }
}

const gfx::Image* AutofillImageFetcher::GetCachedImageForUrl(
    const GURL& image_url,
    ImageType image_type) const {
  GURL resolved_url = ResolveImageURL(image_url, image_type);
  auto it = cached_images_.find(resolved_url);
  if (it == cached_images_.end() || it->second->IsEmpty()) {
    return nullptr;
  }
  return it->second.get();
}

gfx::Image AutofillImageFetcher::ResolveImage(const GURL& image_url,
                                              const gfx::Image& image,
                                              ImageType image_type) {
  if (image.IsEmpty()) {
    return image;
  }
  switch (image_type) {
    case ImageType::kCreditCardArtImage:
      return ResolveCardArtImage(image_url, image);
    case ImageType::kPixAccountImage:
      NOTREACHED() << "Pix account images are available only on Android";
    case ImageType::kValuableImage:
      return ResolveValuableImage(image);
  }
}

AutofillImageFetcher::AutofillImageFetcher() = default;

void AutofillImageFetcher::OnImageFetched(
    const GURL& image_url,
    const GURL& resolved_url,
    ImageType image_type,
    const gfx::Image& image,
    const image_fetcher::RequestMetadata& metadata) {
  AutofillMetrics::LogImageFetchResult(image_type,
                                       /* succeeded= */ !image.IsEmpty());

  // Allow subclasses to specialize the card art image if desired.
  gfx::Image resolved_image = ResolveImage(image_url, image, image_type);

  // Unlike the `CachedImageFetcher`, the `AutofillImageFetcher` stores the
  // post-processed image in the in-memory cache.
  if (!resolved_image.IsEmpty()) {
    in_flight_fetches_.erase(resolved_url);
    // Preserve an existing cached entry so pointers returned by
    // `GetCachedImageForUrl()` remain valid.
    if (cached_images_
            .try_emplace(resolved_url,
                         std::make_unique<gfx::Image>(resolved_image))
            .second) {
      AutofillMetrics::LogImageFetchOverallResult(image_type,
                                                  /* succeeded= */ true);
    }
    return;
  }

  // Image fetching failed, and max retry attempts reached.
  if (fetch_attempt_counter_[resolved_url] >= kMaxFetchAttempts) {
    in_flight_fetches_.erase(resolved_url);
    AutofillMetrics::LogImageFetchOverallResult(image_type,
                                                /* succeeded= */ false);
    return;
  }

  // Keep `resolved_url` in `in_flight_fetches_` during backoff so overlapping
  // callers do not bypass the retry delay; `RetryFetchImageForURL()` clears it
  // before issuing the retry.
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(&AutofillImageFetcher::RetryFetchImageForURL, GetWeakPtr(),
                     image_url, resolved_url, image_type),
      kRefetchDelay);
}

void AutofillImageFetcher::RetryFetchImageForURL(
    const GURL& image_url,
    const GURL& previous_resolved_url,
    ImageType image_type) {
  in_flight_fetches_.erase(previous_resolved_url);
  FetchImageForURL(image_url, image_type);
}

void AutofillImageFetcher::FetchImageForURL(const GURL& image_url,
                                            ImageType image_type) {
  CHECK(image_url.is_valid());

  // Allow subclasses to specialize the URL if desired. Images are cached by
  // resolved URL so different scales can be cached independently.
  GURL resolved_url = ResolveImageURL(image_url, image_type);

  // Don't fetch the image if the in-memory cache already contains it.
  if (cached_images_.contains(resolved_url)) {
    return;
  }

  // Avoid issuing duplicate concurrent fetches for the same URL.
  if (!in_flight_fetches_.insert(resolved_url).second) {
    return;
  }

  // Update attempt counter for the URL.
  // Note: std::map::operator[] default-constructs the value (to 0) if
  // `resolved_url` is not present in the map yet.
  fetch_attempt_counter_[resolved_url]++;

  image_fetcher::ImageFetcherParams params(kCardArtImageTrafficAnnotation,
                                           kUmaClientName);
  GetImageFetcher()->FetchImage(
      resolved_url,
      base::BindOnce(&AutofillImageFetcher::OnImageFetched, GetWeakPtr(),
                     image_url, resolved_url, image_type),
      std::move(params));
}

}  // namespace autofill
