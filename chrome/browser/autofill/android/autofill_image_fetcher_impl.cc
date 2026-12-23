// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/autofill/android/autofill_image_fetcher_impl.h"

#include <utility>

#include "base/android/jni_array.h"
#include "base/containers/span.h"
#include "base/containers/to_vector.h"
#include "base/notimplemented.h"
#include "chrome/browser/profiles/profile_key_android.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/image/image.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/autofill/android/jni_headers/AutofillImageFetcher_jni.h"

namespace autofill {

AutofillImageFetcherImpl::AutofillImageFetcherImpl(ProfileKey* key)
    : key_(key) {}

AutofillImageFetcherImpl::~AutofillImageFetcherImpl() = default;

void AutofillImageFetcherImpl::FetchCreditCardArtImagesForURLs(
    base::span<const GURL> image_urls,
    base::span<const AutofillImageFetcherBase::ImageSize> image_sizes) {
  if (image_urls.empty()) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();

  // TODO(crbug.com/388217006): Move all image fetch calls to the new API.
  std::vector<int> image_sizes_vector = base::ToVector(
      image_sizes,
      [](auto image_size) { return std::to_underlying(image_size); });
  GetOrCreateJavaImageFetcher()->prefetchCardArtImages(
      env, image_urls, base::android::ToJavaIntArray(env, image_sizes_vector));
}

void AutofillImageFetcherImpl::FetchPixAccountImagesForURLs(
    base::span<const GURL> image_urls) {
  if (image_urls.empty()) {
    return;
  }
  GetOrCreateJavaImageFetcher()->prefetchPixAccountImages(
      jni_zero::AttachCurrentThread(), image_urls);
}

void AutofillImageFetcherImpl::FetchValuableImagesForURLs(
    base::span<const GURL> image_urls) {
  if (image_urls.empty()) {
    return;
  }

  JNIEnv* env = jni_zero::AttachCurrentThread();
  GetOrCreateJavaImageFetcher()->prefetchValuableImages(env, image_urls);
}

const gfx::Image* AutofillImageFetcherImpl::GetCachedImageForUrl(
    const GURL& image_url,
    ImageType image_type) const {
  // The images are cached on the Java side on Android.
  return nullptr;
}

jni_zero::ScopedJavaLocalRef<JAutofillImageFetcher>
AutofillImageFetcherImpl::GetOrCreateJavaImageFetcher() {
  if (!java_image_fetcher_) {
    JNIEnv* env = jni_zero::AttachCurrentThread();
    // ProfileKey implements SimpleFactoryKeyHandle, and JNI mirror types have
    // a flat hierarchy.
    java_image_fetcher_ = AutofillImageFetcherJni::create(
        env, key_->GetProfileKeyAndroid()
                 ->GetJavaObject()
                 .As<JSimpleFactoryKeyHandle>());
  }

  return jni_zero::ScopedJavaLocalRef<JAutofillImageFetcher>(
      java_image_fetcher_);
}

}  // namespace autofill

DEFINE_JNI(AutofillImageFetcher)
