// Copyright 2013 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/android/ntp/most_visited_sites_bridge.h"

#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/memory/raw_ptr.h"
#include "base/strings/utf_string_conversions.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/flags/android/chrome_feature_list.h"
#include "chrome/browser/history/history_service_factory.h"
#include "chrome/browser/new_tab_page/prefs/ntp_pref_names.h"
#include "chrome/browser/ntp_customization/ntp_customization_utils.h"
#include "chrome/browser/ntp_tiles/chrome_most_visited_sites_factory.h"
#include "chrome/browser/profiles/profile.h"
#include "components/favicon_base/favicon_types.h"
#include "components/history/core/browser/history_service.h"
#include "components/ntp_tiles/metrics.h"
#include "components/ntp_tiles/most_visited_sites.h"
#include "components/ntp_tiles/section_type.h"
#include "components/ntp_tiles/tile_source.h"
#include "components/prefs/pref_service.h"
#include "third_party/jni_zero/jni_zero.h"
#include "ui/gfx/android/java_bitmap.h"
#include "url/android/gurl_android.h"

// Must come after all headers that specialize FromJniType() / ToJniType().
#include "chrome/android/chrome_jni_headers/MostVisitedSitesBridge_jni.h"
#include "chrome/android/chrome_jni_headers/MostVisitedSites_jni.h"

using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;
using ntp_tiles::MostVisitedSites;
using ntp_tiles::NTPTilesVector;
using ntp_tiles::SectionType;
using ntp_tiles::TileSource;
using ntp_tiles::TileTitleSource;
using ntp_tiles::TileVisualType;

namespace {

class JavaHomepageClient : public MostVisitedSites::HomepageClient {
 public:
  JavaHomepageClient(JNIEnv* env, JavaRef<jobject> obj, Profile* profile);

  JavaHomepageClient(const JavaHomepageClient&) = delete;
  JavaHomepageClient& operator=(const JavaHomepageClient&) = delete;

  bool IsHomepageTileEnabled() const override;
  GURL GetHomepageUrl() const override;
  void QueryHomepageTitle(TitleCallback title_callback) override;

 private:
  void OnTitleEntryFound(TitleCallback title_callback,
                         history::QueryURLResult result);

  ScopedJavaGlobalRef<jobject> client_;
  raw_ptr<Profile> profile_;

  // Used in loading titles.
  base::CancelableTaskTracker task_tracker_;
};

JavaHomepageClient::JavaHomepageClient(JNIEnv* env,
                                       JavaRef<jobject> obj,
                                       Profile* profile)
    : client_(env, obj), profile_(profile) {
  CHECK(profile, base::NotFatalUntil::M161);
}

void JavaHomepageClient::QueryHomepageTitle(TitleCallback title_callback) {
  CHECK(!title_callback.is_null(), base::NotFatalUntil::M161);
  GURL url = GetHomepageUrl();
  if (url.is_empty()) {
    std::move(title_callback).Run(std::nullopt);
    return;
  }
  history::HistoryService* const history_service =
      HistoryServiceFactory::GetForProfileIfExists(
          profile_, ServiceAccessType::EXPLICIT_ACCESS);
  if (!history_service) {
    std::move(title_callback).Run(std::nullopt);
    return;
  }
  // If the client is destroyed, the tracker will cancel this task automatically
  // and the callback will not be called. Therefore, base::Unretained works.
  history_service->QueryURL(
      url,
      base::BindOnce(&JavaHomepageClient::OnTitleEntryFound,
                     base::Unretained(this), std::move(title_callback)),
      &task_tracker_);
}

void JavaHomepageClient::OnTitleEntryFound(TitleCallback title_callback,
                                           history::QueryURLResult result) {
  if (!result.success) {
    std::move(title_callback).Run(std::nullopt);
    return;
  }
  std::move(title_callback).Run(result.row.title());
}

bool JavaHomepageClient::IsHomepageTileEnabled() const {
  return Java_HomepageClient_isHomepageTileEnabled(AttachCurrentThread(),
                                                   client_);
}

GURL JavaHomepageClient::GetHomepageUrl() const {
  return GURL(
      Java_HomepageClient_getHomepageUrl(AttachCurrentThread(), client_));
}

}  // namespace

class MostVisitedSitesBridge::JavaObserver : public MostVisitedSites::Observer {
 public:
  JavaObserver(JNIEnv* env, JavaRef<jobject> obj);

  JavaObserver(const JavaObserver&) = delete;
  JavaObserver& operator=(const JavaObserver&) = delete;

  void OnURLsAvailable(
      bool is_user_triggered,
      const std::map<SectionType, NTPTilesVector>& sections) override;

  void OnIconMadeAvailable(const GURL& site_url) override;

 private:
  ScopedJavaGlobalRef<jobject> observer_;
};

MostVisitedSitesBridge::JavaObserver::JavaObserver(JNIEnv* env,
                                                   JavaRef<jobject> obj)
    : observer_(env, obj) {}

void MostVisitedSitesBridge::JavaObserver::OnURLsAvailable(
    bool is_user_triggered,
    const std::map<SectionType, NTPTilesVector>& sections) {
  JNIEnv* env = AttachCurrentThread();
  std::vector<jni_zero::ScopedJavaLocalRef<JSiteSuggestion>> suggestions;
  for (const auto& section : sections) {
    int32_t section_type = static_cast<int32_t>(section.first);
    const NTPTilesVector& tiles = section.second;
    for (const auto& tile : tiles) {
      suggestions.push_back(Java_MostVisitedSitesBridge_makeSiteSuggestion(
          env, tile.title, tile.url, static_cast<int32_t>(tile.title_source),
          static_cast<int32_t>(tile.source), section_type, tile.allow_user_edit,
          tile.allow_user_delete));
    }
  }
  Java_MostVisitedSitesBridge_onURLsAvailable(env, observer_, is_user_triggered,
                                              suggestions);
}

void MostVisitedSitesBridge::JavaObserver::OnIconMadeAvailable(
    const GURL& site_url) {
  JNIEnv* env = AttachCurrentThread();
  Java_MostVisitedSitesBridge_onIconMadeAvailable(env, observer_, site_url);
}

MostVisitedSitesBridge::MostVisitedSitesBridge(Profile* profile)
    : most_visited_(ChromeMostVisitedSitesFactory::NewForProfile(profile)),
      profile_(profile) {
  CHECK(!profile->IsOffTheRecord(), base::NotFatalUntil::M161);
  UpdateMostVisitedTileTypes();

  // Keeps enterprise shortcuts in sync with the NTPShortcuts policy and the
  // organization shortcuts pref.
  pref_change_registrar_.Init(profile_->GetPrefs());
  pref_change_registrar_.Add(
      ntp_prefs::kNtpEnterpriseShortcutsVisible,
      base::BindRepeating(&MostVisitedSitesBridge::UpdateMostVisitedTileTypes,
                          weak_ptr_factory_.GetWeakPtr()));
  MostVisitedSites::AddEnterpriseShortcutsObserver(
      pref_change_registrar_,
      base::BindRepeating(&MostVisitedSitesBridge::UpdateMostVisitedTileTypes,
                          weak_ptr_factory_.GetWeakPtr()));
}

MostVisitedSitesBridge::~MostVisitedSitesBridge() = default;

void MostVisitedSitesBridge::UpdateMostVisitedTileTypes() {
  most_visited_->EnableTileTypes(
      MostVisitedSites::EnableTileTypesOptions()
          .with_top_sites(true)
          .with_custom_links(true)
          .with_enterprise_shortcuts(
              ntp_customization::IsEnterpriseShortcutsVisible(
                  *profile_->GetPrefs())));
}

void MostVisitedSitesBridge::OnHomepageStateChanged() {
  most_visited_->RefreshTiles();
}

void MostVisitedSitesBridge::SetHomepageClient(JNIEnv* env,
                                               JavaRef<jobject> j_client) {
  most_visited_->SetHomepageClient(
      std::make_unique<JavaHomepageClient>(env, j_client, profile_));
}

void MostVisitedSitesBridge::SetObserver(JNIEnv* env,
                                         JavaRef<jobject> j_observer,
                                         int32_t num_sites) {
  java_observer_ = std::make_unique<JavaObserver>(env, j_observer);
  most_visited_->AddMostVisitedURLsObserver(java_observer_.get(), num_sites);
}

bool MostVisitedSitesBridge::AddCustomLinkTo(const std::u16string& name,
                                             const GURL& url,
                                             int32_t pos) {
  return most_visited_->AddCustomLinkTo(url, name, pos);
}

bool MostVisitedSitesBridge::AddCustomLink(const std::u16string& name,
                                           const GURL& url) {
  return most_visited_->AddCustomLink(url, name);
}

bool MostVisitedSitesBridge::AssignCustomLink(const GURL& key_url,
                                              const std::u16string& name,
                                              const GURL& url) {
  if (most_visited_->HasCustomLink(key_url)) {
    // Update existing Custom link. In rare cases (e.g., split-window editing
    // and/or race conditions) HasCustomLink() can output stale results. But
    // this is fine, since update / add functions in the backend would still
    // serialize and make reasonable changes or return error.
    // If the URL does not change, need to pass empty URL instead.
    const GURL& url_to_use = (key_url == url) ? GURL() : url;
    return most_visited_->UpdateCustomLink(key_url, url_to_use, name);
  }
  return most_visited_->AddCustomLink(url, name);
}

bool MostVisitedSitesBridge::DeleteCustomLink(const GURL& key_url) {
  return most_visited_->DeleteCustomLink(key_url);
}

bool MostVisitedSitesBridge::HasCustomLink(const GURL& key_url) {
  return most_visited_->HasCustomLink(key_url);
}

bool MostVisitedSitesBridge::ReorderCustomLink(const GURL& key_url,
                                               int32_t new_pos) {
  return most_visited_->ReorderCustomLink(key_url, new_pos);
}

void MostVisitedSitesBridge::AddOrRemoveBlockedUrl(const GURL& url,
                                                   bool add_url) {
  most_visited_->AddOrRemoveBlockedUrl(url, add_url);
}

static void JNI_MostVisitedSitesBridge_RecordPageImpression(
    int32_t jtiles_count) {
  ntp_tiles::metrics::RecordPageImpression(jtiles_count);
}

static void JNI_MostVisitedSitesBridge_RecordTileImpression(
    int32_t jindex,
    int32_t jvisual_type,
    int32_t jicon_type,
    int32_t jtitle_source,
    int32_t jsource,
    const GURL& url) {
  TileTitleSource title_source = static_cast<TileTitleSource>(jtitle_source);
  TileSource source = static_cast<TileSource>(jsource);
  TileVisualType visual_type = static_cast<TileVisualType>(jvisual_type);
  favicon_base::IconType icon_type =
      static_cast<favicon_base::IconType>(jicon_type);

  ntp_tiles::metrics::RecordTileImpression(ntp_tiles::NTPTileImpression(
      jindex, source, title_source, visual_type, icon_type, url));
}

static void JNI_MostVisitedSitesBridge_RecordOpenedMostVisitedItem(
    int32_t index,
    int32_t tile_type,
    int32_t title_source,
    int32_t source) {
  ntp_tiles::metrics::RecordTileClick(ntp_tiles::NTPTileImpression(
      index, static_cast<TileSource>(source),
      static_cast<TileTitleSource>(title_source),
      static_cast<TileVisualType>(tile_type), favicon_base::IconType::kInvalid,
      /*url_for_rappor=*/GURL()));
}

double MostVisitedSitesBridge::GetSuggestionScore(const GURL& url) {
  return most_visited_->GetSuggestionScore(url);
}

static jni_zero::JniUniquePtr<MostVisitedSitesBridge>
JNI_MostVisitedSitesBridge_Init(Profile* profile) {
  return jni_zero::MakeUnique<MostVisitedSitesBridge>(profile);
}

DEFINE_JNI(MostVisitedSitesBridge)
DEFINE_JNI(MostVisitedSites)
