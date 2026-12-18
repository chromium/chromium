// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/commerce/core/price_tracking_utils.h"

#include "base/android/callback_android.h"
#include "base/functional/bind.h"
#include "chrome/browser/bookmarks/bookmark_model_factory.h"
#include "chrome/browser/commerce/shopping_service_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/bookmarks/browser/bookmark_model.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "components/commerce/core/shopping_service.h"
#include "third_party/jni_zero/jni_zero.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/commerce/android/shopping_service_jni/PriceTrackingUtils_jni.h"

namespace commerce {

static void JNI_PriceTrackingUtils_SetPriceTrackingStateForBookmark(
    JNIEnv* env,
    Profile* profile,
    int64_t bookmark_id,
    bool enabled,
    base::OnceCallback<void(bool)> callback,
    bool bookmark_created_by_price_tracking) {
  CHECK(profile);

  ShoppingService* service =
      ShoppingServiceFactory::GetForBrowserContext(profile);
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(profile);

  CHECK(service);
  CHECK(model);

  const bookmarks::BookmarkNode* node = model->GetNodeById(bookmark_id);

  SetPriceTrackingStateForBookmark(service, model, node, enabled,
                                   std::move(callback),
                                   bookmark_created_by_price_tracking);
}

static void JNI_PriceTrackingUtils_IsBookmarkPriceTracked(
    JNIEnv* env,
    Profile* profile,
    int64_t bookmark_id,
    base::OnceCallback<void(bool)> callback) {
  CHECK(profile);

  ShoppingService* service =
      ShoppingServiceFactory::GetForBrowserContext(profile);
  bookmarks::BookmarkModel* model =
      BookmarkModelFactory::GetForBrowserContext(profile);

  CHECK(service);
  CHECK(model);

  const bookmarks::BookmarkNode* node = model->GetNodeById(bookmark_id);

  IsBookmarkPriceTracked(service, model, node, std::move(callback));
}

}  // namespace commerce

DEFINE_JNI(PriceTrackingUtils)
