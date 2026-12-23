// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/partnerbookmarks/partner_bookmarks_reader.h"

#include <utility>

#include "base/android/jni_string.h"
#include "base/functional/bind.h"
#include "base/logging.h"
#include "base/synchronization/waitable_event.h"
#include "base/threading/thread_restrictions.h"
#include "base/uuid.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/favicon/favicon_service_factory.h"
#include "chrome/browser/favicon/large_icon_service_factory.h"
#include "chrome/browser/partnerbookmarks/partner_bookmarks_shim.h"
#include "chrome/browser/profiles/profile.h"
#include "components/favicon/core/favicon_service.h"
#include "components/favicon/core/large_icon_service_impl.h"
#include "components/image_fetcher/core/image_fetcher.h"
#include "content/public/browser/browser_task_traits.h"
#include "content/public/browser/browser_thread.h"
#include "third_party/jni_zero/jni_zero.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/favicon_size.h"

// Must come after headers that provide symbols used by @JniType.
#include "chrome/browser/partnerbookmarks/jni_headers/PartnerBookmarksReader_jni.h"

using bookmarks::BookmarkNode;
using content::BrowserThread;
using jni_zero::AttachCurrentThread;
using jni_zero::JavaRef;
using jni_zero::ScopedJavaGlobalRef;

namespace {

const int kPartnerBookmarksMinimumFaviconSizePx = 16;

void SetFaviconTask(Profile* profile,
                    const GURL& page_url,
                    const GURL& icon_url,
                    const std::vector<unsigned char>& image_data,
                    favicon_base::IconType icon_type) {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  auto bitmap_data = base::MakeRefCounted<base::RefCountedBytes>(image_data);
  gfx::Size pixel_size(gfx::kFaviconSize, gfx::kFaviconSize);
  favicon::FaviconService* favicon_service =
      FaviconServiceFactory::GetForProfile(profile,
                                           ServiceAccessType::EXPLICIT_ACCESS);
  if (!favicon_service) {
    return;
  }

  favicon_service->MergeFavicon(page_url, page_url, icon_type, bitmap_data,
                                pixel_size);
}

void SetFaviconCallback(Profile* profile,
                        const GURL& page_url,
                        const GURL& icon_url,
                        const std::vector<unsigned char>& image_data,
                        favicon_base::IconType icon_type,
                        base::WaitableEvent* bookmark_added_event) {
  SetFaviconTask(profile, page_url, icon_url, image_data, icon_type);
  if (bookmark_added_event) {
    bookmark_added_event->Signal();
  }
}

const BookmarkNode* GetNodeByID(const BookmarkNode* parent, int64_t id) {
  if (parent->id() == id) {
    return parent;
  }
  for (const BookmarkNode* child : parent->children()) {
    const BookmarkNode* result = GetNodeByID(child, id);
    if (result) {
      return result;
    }
  }
  return nullptr;
}

std::unique_ptr<BookmarkNode> CreatePartnerBookmarksRoot(int id) {
  return std::make_unique<BookmarkNode>(id, base::Uuid::GenerateRandomV4(),
                                        GURL());
}

}  // namespace

PartnerBookmarksReader::PartnerBookmarksReader(
    PartnerBookmarksShim* partner_bookmarks_shim,
    Profile* profile)
    : partner_bookmarks_shim_(partner_bookmarks_shim),
      profile_(profile),
      large_icon_service_(nullptr),
      wip_next_available_id_(0) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  ui_weak_ptr_ = weak_ptr_factory_.GetWeakPtr();
}

PartnerBookmarksReader::~PartnerBookmarksReader() = default;

void PartnerBookmarksReader::PartnerBookmarksCreationComplete() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  partner_bookmarks_shim_->SetPartnerBookmarksRoot(
      std::move(wip_partner_bookmarks_root_));
  wip_next_available_id_ = 0;
}

void PartnerBookmarksReader::Destroy() {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  delete this;
}

void PartnerBookmarksReader::Reset() {
  CHECK_CURRENTLY_ON(BrowserThread::UI, base::NotFatalUntil::M161);
  wip_partner_bookmarks_root_.reset();
  wip_next_available_id_ = 0;
}

int64_t PartnerBookmarksReader::AddPartnerBookmark(
    JNIEnv* env,
    const std::u16string& url,
    const std::u16string& title,
    bool is_folder,
    int64_t parent_id,
    JavaRef<JArray<int8_t>> favicon,
    JavaRef<JArray<int8_t>> touchicon,
    bool fetch_uncached_favicons_from_server,
    int32_t desired_favicon_size_px,
    JavaRef<JPartnerBookmarksReader_FetchFaviconCallback> j_callback) {
  if (!url.empty()) {
    CHECK(!is_folder, base::NotFatalUntil::M161);
  }

  int64_t node_id = 0;
  if (wip_partner_bookmarks_root_.get()) {
    std::unique_ptr<BookmarkNode> node = std::make_unique<BookmarkNode>(
        wip_next_available_id_++, base::Uuid::GenerateRandomV4(), GURL(url));
    node->SetTitle(title);

    // Handle favicon and touchicon
    if (profile_ != nullptr) {
      if (!favicon.is_null() || !touchicon.is_null()) {
        JavaRef<JArray<int8_t>> icon =
            (!touchicon.is_null()) ? touchicon : favicon;
        const favicon_base::IconType icon_type =
            touchicon ? favicon_base::IconType::kTouchIcon
                      : favicon_base::IconType::kFavicon;
        SkBitmap icon_bitmap = gfx::PNGCodec::Decode(
            icon.CreateViewCritical<uint8_t>(env).as_span());
        if (!icon_bitmap.isNull()) {
          PrepareAndSetFavicon(icon_bitmap, node.get(), profile_, icon_type);
        }
      } else {
        // We should attempt to read the favicon from cache or retrieve it from
        // a server and cache it.
        j_callback->onFaviconFetch(env);
        GetFavicon(GURL(url), profile_, fetch_uncached_favicons_from_server,
                   desired_favicon_size_px,
                   base::BindOnce(
                       &PartnerBookmarksReader::OnFaviconFetched, ui_weak_ptr_,
                       ScopedJavaGlobalRef<
                           JPartnerBookmarksReader_FetchFaviconCallback>(
                           env, j_callback)));
      }
    }

    const BookmarkNode* parent =
        GetNodeByID(wip_partner_bookmarks_root_.get(), parent_id);
    if (!parent) {
      LOG(WARNING) << "partner_bookmarks_shim: invalid/unknown parent_id="
                   << parent_id << ": adding to the root";
      parent = wip_partner_bookmarks_root_.get();
    }
    node_id = node->id();
    const_cast<BookmarkNode*>(parent)->Add(std::move(node));
  } else {
    std::unique_ptr<BookmarkNode> node =
        CreatePartnerBookmarksRoot(wip_next_available_id_++);
    node_id = node->id();
    node->SetTitle(title);
    wip_partner_bookmarks_root_ = std::move(node);
  }
  return node_id;
}

// static
std::unique_ptr<BookmarkNode>
PartnerBookmarksReader::CreatePartnerBookmarksRootForTesting() {
  return CreatePartnerBookmarksRoot(/*id=*/0);
}

void PartnerBookmarksReader::GetFavicon(const GURL& page_url,
                                        Profile* profile,
                                        bool fallback_to_server,
                                        int desired_favicon_size_px,
                                        FaviconFetchedCallback callback) {
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(&PartnerBookmarksReader::GetFaviconImpl, ui_weak_ptr_,
                     page_url, profile, fallback_to_server,
                     desired_favicon_size_px, std::move(callback)));
}

void PartnerBookmarksReader::GetFaviconImpl(const GURL& page_url,
                                            Profile* profile,
                                            bool fallback_to_server,
                                            int desired_favicon_size_px,
                                            FaviconFetchedCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  if (!GetLargeIconService()) {
    std::move(callback).Run(
        FaviconFetchResult::FAILURE_ICON_SERVICE_UNAVAILABLE);
    return;
  }

  GetFaviconFromCacheOrServer(page_url, fallback_to_server,
                              false /* from_server */, desired_favicon_size_px,
                              std::move(callback));
}

favicon::LargeIconService* PartnerBookmarksReader::GetLargeIconService() {
  if (!large_icon_service_) {
    large_icon_service_ =
        LargeIconServiceFactory::GetForBrowserContext(profile_);
  }
  return large_icon_service_;
}

void PartnerBookmarksReader::GetFaviconFromCacheOrServer(
    const GURL& page_url,
    bool fallback_to_server,
    bool from_server,
    int desired_favicon_size_px,
    FaviconFetchedCallback callback) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  GetLargeIconService()->GetLargeIconRawBitmapOrFallbackStyleForPageUrl(
      page_url, kPartnerBookmarksMinimumFaviconSizePx, desired_favicon_size_px,
      base::BindOnce(&PartnerBookmarksReader::OnGetFaviconFromCacheFinished,
                     weak_ptr_factory_.GetWeakPtr(), page_url,
                     std::move(callback), fallback_to_server, from_server,
                     desired_favicon_size_px),
      &favicon_task_tracker_);
}

void PartnerBookmarksReader::OnGetFaviconFromCacheFinished(
    const GURL& page_url,
    FaviconFetchedCallback callback,
    bool fallback_to_server,
    bool from_server,
    int desired_favicon_size_px,
    favicon_base::LargeIconResult result) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  // |from_server| tells us if we fetched the image from the cache after we went
  // to server for it, so this successful cache retrieval should actually return
  // SUCCESS_FROM_SERVER.
  if (result.bitmap.is_valid()) {
    if (from_server) {
      std::move(callback).Run(FaviconFetchResult::SUCCESS_FROM_SERVER);
    } else {
      std::move(callback).Run(FaviconFetchResult::SUCCESS_FROM_CACHE);
    }
    return;
  }

  // We chose not to fetch from server if the cache failed, so return an empty
  // image.
  if (!fallback_to_server) {
    std::move(callback).Run(FaviconFetchResult::FAILURE_NOT_IN_CACHE);
    return;
  }

  // Try to fetch the favicon from a Google favicon server.
  net::NetworkTrafficAnnotationTag traffic_annotation =
      net::DefineNetworkTrafficAnnotation(
          "partner_bookmarks_reader_get_favicon", R"(
        semantics {
          sender: "Partner Bookmarks Reader"
          description:
            "Sends a request to a Google server to retrieve the favicon bitmap "
            "for a partner bookmark (URLs are public and provided by Google)."
          trigger:
            "A request can be sent if Chrome does not have a favicon for a "
            "particular partner bookmark."
          data: "Page URL and desired icon size."
          destination: GOOGLE_OWNED_SERVICE
          static_content: true
          internal {
            contacts {
              email: "wylieb@google.com"
            }
          }
          user_data {
            type: NONE
          }
          last_reviewed: "2023-01-01"
        }
        policy {
          cookies_allowed: NO
          setting: "This feature cannot be disabled by settings."
          policy_exception_justification: "Not implemented."
        })");
  GetLargeIconService()
      ->GetLargeIconOrFallbackStyleFromGoogleServerSkippingLocalCache(
          page_url, false /* should_trim_page_url_path */, traffic_annotation,
          base::BindOnce(
              &PartnerBookmarksReader::OnGetFaviconFromServerFinished,
              weak_ptr_factory_.GetWeakPtr(), page_url, desired_favicon_size_px,
              std::move(callback)));
}

void PartnerBookmarksReader::OnGetFaviconFromServerFinished(
    const GURL& page_url,
    int desired_favicon_size_px,
    FaviconFetchedCallback callback,
    favicon_base::GoogleFaviconServerRequestStatus status) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  if (status != favicon_base::GoogleFaviconServerRequestStatus::SUCCESS) {
    FaviconFetchResult result;
    if (status == favicon_base::GoogleFaviconServerRequestStatus::
                      FAILURE_CONNECTION_ERROR) {
      result = FaviconFetchResult::FAILURE_CONNECTION_ERROR;
    } else if (status == favicon_base::GoogleFaviconServerRequestStatus::
                             FAILURE_ON_WRITE) {
      result = FaviconFetchResult::FAILURE_WRITING_FAVICON_CACHE;
    } else {
      result = FaviconFetchResult::FAILURE_SERVER_ERROR;
    }
    std::move(callback).Run(result);
    return;
  }

  // The icon was successfully retrieved from the server, now we just have to
  // retrieve it from the cache where it was stored.
  GetFaviconFromCacheOrServer(page_url, false /* fallback_to_server */,
                              true /* from_server */, desired_favicon_size_px,
                              std::move(callback));
}

void PartnerBookmarksReader::OnFaviconFetched(
    JavaRef<JPartnerBookmarksReader_FetchFaviconCallback> j_callback,
    FaviconFetchResult result) {
  CHECK_CURRENTLY_ON(BrowserThread::UI);
  JNIEnv* env = AttachCurrentThread();
  j_callback->onFaviconFetched(env, static_cast<int>(result));
}

// static
void PartnerBookmarksReader::PrepareAndSetFavicon(
    const SkBitmap& icon_bitmap,
    BookmarkNode* node,
    Profile* profile,
    favicon_base::IconType icon_type) {
  std::optional<std::vector<uint8_t>> image_data =
      gfx::PNGCodec::EncodeBGRASkBitmap(icon_bitmap,
                                        /*discard_transparency=*/false);
  if (!image_data) {
    return;
  }

  // Since the bookmark URL is used as a key in the history's thumbnail DB,
  // this gives us a value which does not collide with others.
  GURL fake_icon_url = node->url();

  base::WaitableEvent event(base::WaitableEvent::ResetPolicy::AUTOMATIC,
                            base::WaitableEvent::InitialState::NOT_SIGNALED);
  content::GetUIThreadTaskRunner({})->PostTask(
      FROM_HERE,
      base::BindOnce(&SetFaviconCallback, profile, node->url(), fake_icon_url,
                     image_data.value(), icon_type, &event));

  {
    // Waiting is okay here because this is called from a background thread
    // in Java.
    CHECK(!::content::BrowserThread::CurrentlyOn(BrowserThread::UI),
          base::NotFatalUntil::M161);
    base::ScopedAllowBaseSyncPrimitives allow_sync;
    event.Wait();
  }
}

// ----------------------------------------------------------------

static void JNI_PartnerBookmarksReader_DisablePartnerBookmarksEditing() {
  PartnerBookmarksShim::DisablePartnerBookmarksEditing();
}

static int64_t JNI_PartnerBookmarksReader_Init(Profile* profile) {
  PartnerBookmarksShim* partner_bookmarks_shim =
      PartnerBookmarksShim::BuildForBrowserContext(profile);
  if (!partner_bookmarks_shim) {
    return 0;
  }

  PartnerBookmarksReader* reader =
      new PartnerBookmarksReader(partner_bookmarks_shim, profile);
  return reinterpret_cast<intptr_t>(reader);
}

static std::string JNI_PartnerBookmarksReader_GetNativeUrlString(
    const std::string& url) {
  return GURL(url).spec();
}

DEFINE_JNI(PartnerBookmarksReader)
