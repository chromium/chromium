// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/auxiliary_search/auxiliary_search_provider.h"

#include <algorithm>
#include <array>
#include <limits>

#include "base/android/callback_android.h"
#include "base/android/jni_array.h"
#include "base/android/jni_string.h"
#include "base/barrier_callback.h"
#include "base/check.h"
#include "base/check_deref.h"
#include "base/containers/span.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/numerics/byte_conversions.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/android/persisted_tab_data/sensitivity_persisted_tab_data_android.h"
#include "chrome/browser/android/tab_android.h"
#include "chrome/browser/auxiliary_search/fetch_and_rank_helper.h"
#include "chrome/browser/auxiliary_search/proto/auxiliary_search_group.pb.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"
#include "chrome/browser/visited_url_ranking/visited_url_ranking_service_factory.h"
#include "components/ntp_tiles/constants.h"
#include "components/visited_url_ranking/public/features.h"
#include "components/visited_url_ranking/public/fetch_options.h"
#include "components/visited_url_ranking/public/url_visit.h"
#include "components/visited_url_ranking/public/url_visit_util.h"
#include "components/visited_url_ranking/public/visited_url_ranking_service.h"
#include "crypto/hash.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/android/gurl_android.h"
#include "url/gurl.h"
#include "url/url_constants.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/browser/auxiliary_search/jni_headers/AuxiliarySearchBridge_jni.h"

using base::android::ToJavaByteArray;
using visited_url_ranking::Config;
using visited_url_ranking::Fetcher;
using visited_url_ranking::FetchOptions;
using visited_url_ranking::ResultStatus;
using visited_url_ranking::URLVisitAggregate;
using visited_url_ranking::URLVisitAggregatesTransformType;
using visited_url_ranking::URLVisitsMetadata;
using visited_url_ranking::VisitedURLRankingService;
using visited_url_ranking::VisitedURLRankingServiceFactory;

namespace {
using BackToJavaCallback = base::OnceCallback<void(
    std::unique_ptr<std::vector<base::WeakPtr<TabAndroid>>>)>;

class AuxiliarySearchProviderFactory : public ProfileKeyedServiceFactory {
 public:
  static AuxiliarySearchProvider* GetForProfile(Profile* profile) {
    return static_cast<AuxiliarySearchProvider*>(
        GetInstance()->GetServiceForBrowserContext(profile, true));
  }

  static AuxiliarySearchProviderFactory* GetInstance() {
    static base::NoDestructor<AuxiliarySearchProviderFactory> instance;
    return instance.get();
  }

  AuxiliarySearchProviderFactory()
      : ProfileKeyedServiceFactory(
            "AuxiliarySearchProvider",
            ProfileSelections::Builder()
                .WithRegular(ProfileSelection::kRedirectedToOriginal)
                .WithGuest(ProfileSelection::kNone)
                .Build()) {
    if (base::FeatureList::IsEnabled(
            chrome::android::kAndroidAppIntegrationMultiDataSource)) {
      DependsOn(VisitedURLRankingServiceFactory::GetInstance());
    }
  }

 private:
  friend base::NoDestructor<AuxiliarySearchProviderFactory>;

  // ProfileKeyedServiceFactory overrides
  std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
      content::BrowserContext* context) const override {
    Profile* profile = Profile::FromBrowserContext(context);
    CHECK(!profile->IsOffTheRecord(), base::NotFatalUntil::M161);

    if (base::FeatureList::IsEnabled(
            chrome::android::kAndroidAppIntegrationMultiDataSource)) {
      return std::make_unique<AuxiliarySearchProvider>(
          VisitedURLRankingServiceFactory::GetForProfile(profile));
    }
    return std::make_unique<AuxiliarySearchProvider>(nullptr);
  }
};

void CallJavaCallbackWithTabList(
    JNIEnv* env,
    const jni_zero::ScopedJavaGlobalRef<JCallback<JArray<jobject>>>&
        j_callback_obj,
    std::vector<base::WeakPtr<TabAndroid>> non_sensitive_tabs) {
  CHECK_LE(non_sensitive_tabs.size(),
           AuxiliarySearchProvider::kMaxDonatedTabsCount,
           base::NotFatalUntil::M161);
  std::vector<jni_zero::ScopedJavaLocalRef<jobject>> j_tabs_list;
  std::ranges::transform(non_sensitive_tabs, std::back_inserter(j_tabs_list),
                         [](const auto& tab) { return tab->GetJavaObject(); });
  base::android::RunObjectCallbackAndroid(
      j_callback_obj, base::android::ToJavaArrayOfObjects(env, j_tabs_list));
}

bool IsSchemeAllowed(const GURL& url) {
  return url.SchemeIsHTTPOrHTTPS();
}

base::WeakPtr<TabAndroid> FilterNonSensitiveSearchableTab(
    base::WeakPtr<TabAndroid> tab,
    PersistedTabDataAndroid* persisted_tab_data) {
  if (!tab) {
    return nullptr;
  }

  // PersistedTabAndroid::From() can yield nullptr, but the only time that
  // should happen in this code is if `tab` is gone; otherwise, it implies code
  // is unexpectedly clearing `SensitivityPersistedTabDataAndroid`.
  SensitivityPersistedTabDataAndroid* sensitivity_persisted_tab_data_android =
      static_cast<SensitivityPersistedTabDataAndroid*>(persisted_tab_data);

  if (sensitivity_persisted_tab_data_android->is_sensitive()) {
    return nullptr;
  }

  return tab;
}

void OnDataReady(
    JNIEnv* env,
    jni_zero::ScopedJavaGlobalRef<JCallback<JList<JAuxiliarySearchDataEntry>>>
        j_callback,
    std::vector<jni_zero::ScopedJavaLocalRef<JAuxiliarySearchDataEntry>>
        entries,
    const visited_url_ranking::URLVisitsMetadata& metadata) {
  AuxiliarySearchBridgeJni::onDataReady(env, entries, j_callback);
}

// Converts the first 8 bytes of a SHA-256 `digest` to a non-negative 63-bit
// visit ID.
int64_t ToVisitId(base::span<const uint8_t, crypto::hash::kSha256Size> digest) {
  return static_cast<int64_t>(
      base::U64FromBigEndian(digest.first<8u>()) &
      static_cast<uint64_t>(std::numeric_limits<int64_t>::max()));
}

}  // namespace

AuxiliarySearchProvider::AuxiliarySearchProvider(
    VisitedURLRankingService* ranking_service)
    : ranking_service_(ranking_service) {}

AuxiliarySearchProvider::~AuxiliarySearchProvider() = default;

void AuxiliarySearchProvider::GetNonSensitiveTabs(
    JNIEnv* env,
    std::vector<TabAndroid*> tabs,
    jni_zero::JavaRef<JCallback<JArray<jobject>>> j_callback_obj) const {
  GetNonSensitiveTabsInternal(
      std::move(tabs), kMaxDonatedTabsCount,
      base::BindOnce(&CallJavaCallbackWithTabList, env,
                     jni_zero::ScopedJavaGlobalRef<JCallback<JArray<jobject>>>(
                         j_callback_obj)));
}

void AuxiliarySearchProvider::GetNonSensitiveHistoryData(
    JNIEnv* env,
    jni_zero::JavaRef<JCallback<JList<JAuxiliarySearchDataEntry>>>
        j_callback_obj) const {
  CHECK(ranking_service_ != nullptr);
  scoped_refptr<FetchAndRankHelper> helper =
      base::MakeRefCounted<FetchAndRankHelper>(
          ranking_service_,
          base::BindOnce(&OnDataReady, env,
                         jni_zero::ScopedJavaGlobalRef<
                             JCallback<JList<JAuxiliarySearchDataEntry>>>(
                             j_callback_obj)));

  helper->StartFetching();
}

void AuxiliarySearchProvider::GetCustomTabs(
    JNIEnv* env,
    jni_zero::JavaRef<JGURL> j_url,
    int64_t j_begin_time,
    jni_zero::JavaRef<JCallback<JList<JAuxiliarySearchDataEntry>>>
        j_callback_obj) const {
  CHECK(ranking_service_ != nullptr);
  scoped_refptr<FetchAndRankHelper> helper =
      base::MakeRefCounted<FetchAndRankHelper>(
          ranking_service_,
          base::BindOnce(
              &OnDataReady, env,
              jni_zero::ScopedJavaGlobalRef<
                  JCallback<JList<JAuxiliarySearchDataEntry>>>(j_callback_obj)),
          url::GURLAndroid::ToNativeGURL(env, j_url),
          base::Time::FromMillisecondsSinceUnixEpoch(j_begin_time));

  helper->StartFetching();
}

// static
void AuxiliarySearchProvider::FilterTabsByScheme(
    std::vector<TabAndroid*>& tabs) {
  std::erase_if(
      tabs, [](const auto& tab) { return !IsSchemeAllowed(tab->GetURL()); });
}

void AuxiliarySearchProvider::GetNonSensitiveTabsInternal(
    std::vector<TabAndroid*> all_tabs,
    size_t max_donated_tabs_count,
    NonSensitiveTabsCallback callback) const {
  FilterTabsByScheme(all_tabs);

  auto barrier_cb = base::BarrierCallback<base::WeakPtr<TabAndroid>>(
      all_tabs.size(),
      // Filter out any tabs that are no longer live and ensure the results
      // are capped if needed.
      //
      // In theory, this could be folded into CallJavaCallbackWithTabList
      // instead of using a trampoline callback, but some tests exercise this
      // helper function directly.
      base::BindOnce(
          [](size_t max_donated_tabs_count,
             std::vector<base::WeakPtr<TabAndroid>> tabs) {
            std::erase_if(tabs, [](const auto& tab) { return !tab; });
            if (tabs.size() > max_donated_tabs_count) {
              tabs.resize(max_donated_tabs_count);
            }
            return tabs;
          },
          max_donated_tabs_count)
          .Then(std::move(callback)));

  for (const auto& tab : all_tabs) {
    SensitivityPersistedTabDataAndroid::From(
        tab, base::BindOnce(&FilterNonSensitiveSearchableTab,
                            tab->GetTabAndroidWeakPtr())
                 .Then(barrier_cb));
  }
}

static void JNI_AuxiliarySearchBridge_GetNonSensitiveTabs(
    JNIEnv* env,
    Profile* profile,
    std::vector<TabAndroid*> tabs,
    jni_zero::JavaRef<JCallback<JArray<jobject>>> j_callback_obj) {
  CHECK(profile);
  CHECK_DEREF(AuxiliarySearchProviderFactory::GetForProfile(profile))
      .GetNonSensitiveTabs(env, std::move(tabs), j_callback_obj);
}

static void JNI_AuxiliarySearchBridge_GetNonSensitiveHistoryData(
    JNIEnv* env,
    Profile* profile,
    jni_zero::JavaRef<JCallback<JList<JAuxiliarySearchDataEntry>>>
        j_callback_obj) {
  CHECK(profile);
  CHECK_DEREF(AuxiliarySearchProviderFactory::GetForProfile(profile))
      .GetNonSensitiveHistoryData(env, j_callback_obj);
}

static void JNI_AuxiliarySearchBridge_GetCustomTabs(
    JNIEnv* env,
    Profile* profile,
    jni_zero::JavaRef<JGURL> j_url,
    int64_t j_begin_time,
    jni_zero::JavaRef<JCallback<JList<JAuxiliarySearchDataEntry>>>
        j_callback_obj) {
  CHECK(profile);
  CHECK_DEREF(AuxiliarySearchProviderFactory::GetForProfile(profile))
      .GetCustomTabs(env, j_url, j_begin_time, j_callback_obj);
}

// static
int64_t AuxiliarySearchProvider::GetCustomTabVisitId(std::string_view url_key) {
  return ToVisitId(crypto::hash::Sha256(url_key));
}

// static
int64_t AuxiliarySearchProvider::GetTopSiteVisitId(
    const GURL& url,
    const std::u16string& title) {
  crypto::hash::Hasher hasher(crypto::hash::kSha256);
  // Prefixes each field with its length, so that moving characters between the
  // URL and the title changes the visit ID.
  const std::string& url_spec = url.possibly_invalid_spec();
  hasher.Update(base::U64ToBigEndian(url_spec.size()));
  hasher.Update(url_spec);
  hasher.Update(base::U64ToBigEndian(title.size()));
  hasher.Update(base::as_byte_span(title));
  std::array<uint8_t, crypto::hash::kSha256Size> digest;
  hasher.Finish(digest);
  return ToVisitId(digest);
}

// static
void AuxiliarySearchProvider::EnsureFactoryBuilt() {
  AuxiliarySearchProviderFactory::GetInstance();
}

DEFINE_JNI(AuxiliarySearchBridge)
