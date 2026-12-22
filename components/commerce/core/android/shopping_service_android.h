// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_COMMERCE_CORE_ANDROID_SHOPPING_SERVICE_ANDROID_H_
#define COMPONENTS_COMMERCE_CORE_ANDROID_SHOPPING_SERVICE_ANDROID_H_

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/supports_user_data.h"
#include "components/commerce/core/android/core_jni/ShoppingService_shared_jni.h"
#include "components/commerce/core/shopping_service.h"
#include "components/commerce/core/subscriptions/subscriptions_observer.h"
#include "third_party/jni_zero/jni_zero.h"

class GURL;

namespace commerce {

class ShoppingService;
struct CommerceSubscription;

class ShoppingServiceAndroid : public base::SupportsUserData::Data,
                               public SubscriptionsObserver {
 public:
  ShoppingServiceAndroid(const ShoppingServiceAndroid&) = delete;
  ShoppingServiceAndroid& operator=(const ShoppingServiceAndroid&) = delete;

  ShoppingServiceAndroid(ShoppingService* service);
  ~ShoppingServiceAndroid() override;

  ShoppingService* GetShoppingService();

  void GetProductInfoForUrl(
      JNIEnv* env,
      jni_zero::JavaRef<JGURL> j_gurl,
      jni_zero::JavaRef<JShoppingService_ProductInfoCallback> j_callback);

  jni_zero::ScopedJavaLocalRef<JShoppingService_ProductInfo>
  GetAvailableProductInfoForUrl(JNIEnv* env, jni_zero::JavaRef<JGURL> j_gurl);

  void GetMerchantInfoForUrl(
      JNIEnv* env,
      jni_zero::JavaRef<JGURL> j_gurl,
      jni_zero::JavaRef<JShoppingService_MerchantInfoCallback> j_callback);

  void GetPriceInsightsInfoForUrl(
      JNIEnv* env,
      jni_zero::JavaRef<JGURL> j_gurl,
      jni_zero::JavaRef<JShoppingService_PriceInsightsInfoCallback> j_callback);

  void GetDiscountInfoForUrl(
      JNIEnv* env,
      jni_zero::JavaRef<JGURL> j_gurl,
      jni_zero::JavaRef<JShoppingService_DiscountInfoCallback> j_callback);

  void GetAvailableDiscountInfoForUrl(
      JNIEnv* env,
      jni_zero::JavaRef<JGURL> j_gurl,
      jni_zero::JavaRef<JShoppingService_DiscountInfoCallback> j_callback);

  void FetchPriceEmailPref();

  void ScheduleSavedProductUpdate();

  void Subscribe(int32_t j_type,
                 int32_t j_id_type,
                 int32_t j_management_type,
                 const std::string& id,
                 const std::string& seen_offer_id,
                 int64_t seen_price,
                 const std::string& seen_country,
                 const std::string& seen_locale,
                 jni_zero::JavaRef<JCallback<JBoolean>> j_callback);

  void Unsubscribe(int32_t j_type,
                   int32_t j_id_type,
                   int32_t j_management_type,
                   const std::string& id,
                   jni_zero::JavaRef<JCallback<JBoolean>> j_callback);

  void IsSubscribed(int32_t j_type,
                    int32_t j_id_type,
                    int32_t j_management_type,
                    const std::string& id,
                    jni_zero::JavaRef<JCallback<JBoolean>> j_callback);

  bool IsSubscribedFromCache(int32_t j_type,
                             int32_t j_id_type,
                             int32_t j_management_type,
                             const std::string& j_id);

  void GetAllPriceTrackedBookmarks(
      jni_zero::JavaRef<JCallback<JList<JBookmarkId>>> j_callback);

  bool IsShoppingListEligible();

  bool IsMerchantViewerEnabled();

  bool IsPriceInsightsEligible();

  bool IsDiscountEligibleToShowOnNavigation();

  jni_zero::ScopedJavaGlobalRef<JShoppingService> java_ref() {
    return java_ref_;
  }

 private:
  void HandleProductInfoCallback(
      const jni_zero::ScopedJavaGlobalRef<JShoppingService_ProductInfoCallback>&
          callback,
      const GURL& url,
      const std::optional<const ProductInfo>& info);

  void HandleMerchantInfoCallback(
      const jni_zero::ScopedJavaGlobalRef<
          JShoppingService_MerchantInfoCallback>& callback,
      const GURL& url,
      std::optional<MerchantInfo> info);

  void HandlePriceInsightsInfoCallback(
      const jni_zero::ScopedJavaGlobalRef<
          JShoppingService_PriceInsightsInfoCallback>& callback,
      const GURL& url,
      const std::optional<PriceInsightsInfo>& info);

  void HandleDiscountInfoCallback(
      const jni_zero::ScopedJavaGlobalRef<
          JShoppingService_DiscountInfoCallback>& callback,
      const GURL& url,
      const std::vector<DiscountInfo> info);

  void OnSubscribe(const CommerceSubscription& sub, bool succeeded) override;
  void OnUnsubscribe(const CommerceSubscription& sub, bool succeeded) override;

  // A handle to the backing shopping service. This is held as a raw pointer
  // since this object's lifecycle is tied to the service itself. This object
  // will always be destroyed before the service is.
  raw_ptr<ShoppingService> shopping_service_;

  // A handle to the java side of this object.
  jni_zero::ScopedJavaGlobalRef<JShoppingService> java_ref_;

  base::ScopedObservation<ShoppingService, SubscriptionsObserver>
      scoped_subscriptions_observer_{this};

  base::WeakPtrFactory<ShoppingServiceAndroid> weak_ptr_factory_;
};

}  // namespace commerce

#endif  // COMPONENTS_COMMERCE_CORE_ANDROID_SHOPPING_SERVICE_ANDROID_H_
