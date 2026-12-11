// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_PAGE_CONTENT_EXTRACTION_SERVICE_H_
#define COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_PAGE_CONTENT_EXTRACTION_SERVICE_H_

#include <stdint.h>

#include <memory>
#include <optional>
#include <set>
#include <variant>
#include <vector>

#include "base/callback_list.h"
#include "base/functional/callback_forward.h"
#include "base/memory/ref_counted.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/observer_list.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "components/page_content_annotations/content/producer.h"

#if BUILDFLAG(IS_ANDROID)
#include "base/android/jni_android.h"
#endif  // BUILDFLAG(IS_ANDROID)

namespace base {
class FilePath;
}  // namespace base

namespace content {
class Page;
class WebContents;
enum class Visibility;
}  // namespace content

namespace feature_engagement {
class Tracker;
}  // namespace feature_engagement

namespace os_crypt_async {
class OSCryptAsync;
}  // namespace os_crypt_async

namespace page_content_annotations {

using RefCountedAnnotatedPageContent =
    base::RefCountedData<optimization_guide::proto::AnnotatedPageContent>;
using RefCountedPDFText = base::RefCountedData<std::string>;
using RefCountedAnnotatedPageContentPtr =
    scoped_refptr<const RefCountedAnnotatedPageContent>;
using RefCountedPDFTextPtr = scoped_refptr<const RefCountedPDFText>;

using PageContent =
    std::variant<RefCountedAnnotatedPageContentPtr, RefCountedPDFTextPtr>;

// Returns true if `content` holds a non-null RefCountedAnnotatedPageContentPtr
// or RefCountedPDFTextPtr.
bool IsPageContentValid(const PageContent& content);

// Returns true if `content` holds a RefCountedAnnotatedPageContentPtr.
bool IsAnnotatedPageContentPtr(const PageContent& content);

// Returns true if `content` holds a RefCountedPDFTextPtr.
bool IsPDFTextPtr(const PageContent& content);

// Returns the RefCountedAnnotatedPageContentPtr if held in `content`, otherwise
// nullptr.
RefCountedAnnotatedPageContentPtr GetAnnotatedPageContentPtrFromPageContent(
    const PageContent& content);
RefCountedAnnotatedPageContentPtr GetAnnotatedPageContentPtrFromPageContent(
    PageContent&& content);

// Returns the RefCountedPDFTextPtr if held in `content`, otherwise nullptr.
RefCountedPDFTextPtr GetPDFTextPtrFromPageContent(const PageContent& content);
RefCountedPDFTextPtr GetPDFTextPtrFromPageContent(PageContent&& content);

// LINT.IfChange(PageContentExtractionEnablementReason)
// These values are persisted to logs. Entries should not be renumbered and
// numeric values should never be reused.
enum class PageContentExtractionEnablementReason {
  kAutomaticExtractionFeatureEnabled = 0,
  kObserverRegistered = 1,
  kBypassedObservers = 2,
  kDisabled = 3,
  kMaxValue = kDisabled,
};
// LINT.ThenChange(//tools/metrics/histograms/metadata/optimization/enums.xml:PageContentExtractionEnablementReason)

class AnnotatedPageContentRequest;
struct ExtractedPageContentResult;
class LogicalPageHandle;
class PageContentCacheHandler;

// A Profile-keyed service that manages the extraction, caching, and retrieval
// of page content (specifically `AnnotatedPageContent` for HTML pages and plain
// text for PDFs).
//
// This service coordinates:
// - Caching: Maintains an in-memory and on-disk cache of extracted page
//   content (for HTML pages). PDF extractions are not cached.
// - Observers and subscribers: Automatically extracts page content when an
//   `Observer` or `Producer<PageContent>` subscriber is registered and notifies
//   them upon extraction.
// - Lifecycle management: Cleans up cached content when tabs are closed,
//   handles tab visibility/backgrounding state, etc.
//
// Developers looking to fetch page content should prefer using this service
// over the more direct `optimization_guide::GetAIPageContent` to benefit from:
// 1. Shared Caching: Avoids running redundant extractions on the renderer if
//    multiple features query the same page.
// 2. Lifecycle Integration: Automatically handles waiting for the page to
//    load, settling of layout stability, and cache cleanup on tab closing.
//
// For a detailed integration guide, comparison matrix, and usage examples,
// see `components/page_content_annotations/content/pces_guide.md`.
class PageContentExtractionService : public KeyedService,
                                     public base::SupportsUserData,
                                     public Producer<PageContent> {
 public:
  using GetExtractedPageContentAndEligibilityCallback =
      base::OnceCallback<void(std::optional<ExtractedPageContentResult>)>;
  using GetServerUploadEligibilityCallback =
      base::OnceCallback<void(std::optional<bool>)>;
  using GetPageContentCallback = base::OnceCallback<void(
      std::optional<optimization_guide::proto::PageContext>)>;
  using GetAllTabIdsCallback = base::OnceCallback<void(std::vector<int64_t>)>;

  class Observer : public base::CheckedObserver {
   public:
    // Invoked when `page_content` is extracted for `page`, whether
    // automatically (once the page loads and settles, or when the tab is
    // hidden, depending on configuration) or on demand. May be invoked multiple
    // times for the same `page` (e.g., on eligible same-document navigations,
    // tab hides, or on-demand refreshes), or not at all if extraction is
    // skipped or fails. `page_content` holds either the APC for a non-PDF page
    // or the PDF text for a PDF page.
    //
    // For non-PDF pages, the extracted content and its server upload
    // eligibility are cached before this method is called, so synchronous
    // calls to `GetExtractedPageContentAndEligibilityForPage(page)` and
    // `GetServerUploadEligibilityForPage(page)` from within this method will
    // return the newly extracted result.
    virtual void OnPageContentExtracted(content::Page& page,
                                        PageContent page_content) {}

    // Invoked when a navigation of the primary main frame resets page content
    // tracking for its tab (discarding any previously extracted content), i.e.
    // whenever a new automatic extraction cycle begins. `current_page` is the
    // new primary page if the primary page changed, or the existing primary
    // page for a same-document navigation. This fires for every
    // cross-document navigation, and for same-document navigations that are
    // significant enough to trigger a new extraction (see
    // `AnnotatedPageContentRequest`). A matching `OnPageContentExtracted()`
    // for `current_page` follows if and when extraction succeeds, but is not
    // guaranteed (e.g. `current_page` is not eligible, or is navigated away
    // from first).
    //
    // By the time this is called, pending async requests for any discarded
    // content have already resolved with `std::nullopt`. Observers must not
    // synchronously call back into the service from this method.
    virtual void OnPageContentReset(content::Page& current_page,
                                    bool is_same_document) {}
  };

#if BUILDFLAG(IS_ANDROID)
  // Returns a Java object for the given service.
  static base::android::ScopedJavaLocalRef<jobject> GetJavaObject(
      PageContentExtractionService* service);
#endif  // BUILDFLAG(IS_ANDROID)

  PageContentExtractionService(os_crypt_async::OSCryptAsync* os_crypt_async,
                               const base::FilePath& profile_path,
                               feature_engagement::Tracker* tracker);
  ~PageContentExtractionService() override;

  void AddObserver(Observer* observer);
  void RemoveObserver(Observer* observer);

  // Producer<PageContent>:
  base::CallbackListSubscription Subscribe(
      ConsumerCallback<PageContent> callback) override;

  // Returns the reason why page content extraction is enabled. If
  // `is_on_demand` is true, also considers the on-demand observer-bypass
  // feature flag.
  PageContentExtractionEnablementReason
  GetPageContentExtractionEnablementReason(bool is_on_demand) const;

  // Returns whether page content extraction should be enabled.
  bool ShouldEnablePageContentExtraction(bool is_on_demand) const;

  // TODO(b/490161242): Improve the behavior in these functions: allow for
  // constructing an AnnotatedPageContentRequest if one doesn't already exist,
  // and, if not constructible, return the reason why via a base::expected.

  // Returns the cached APC for `page` and whether it is eligible for
  // server upload. Returns `std::nullopt` if not available or not supported,
  // for example:
  // - For PDFs, as PDF text extraction results are never cached.
  // - When the initial extraction is not complete (e.g., the triggering mode
  //   is 'on hidden' and the page is still visible).
  // - The request object lacks observers.
  //
  // When `kPageContentExtractionCompressCache` is enabled, the cache is kept
  // compressed, so each call inflates and parses it synchronously on the UI
  // thread (a few milliseconds for a text-heavy page) and returns a fresh
  // object; callers that need the content repeatedly should keep the result
  // rather than call this again.
  // Virtual for testing.
  virtual std::optional<ExtractedPageContentResult>
  GetExtractedPageContentAndEligibilityForPage(content::Page& page);

  // Returns whether the cached APC for `page` is eligible for server upload.
  // Will return nullopt if not available. See
  // `GetExtractedPageContentAndEligibilityForPage` for possible causes.
  // Virtual for testing.
  virtual std::optional<bool> GetServerUploadEligibilityForPage(
      content::Page& page);

  // Asynchronous versions of the getter methods above.
  // These methods will resolve immediately if the extraction is already
  // complete, or wait for the initial extraction to finish if there is one
  // pending. If the extraction request is cleared or reset (e.g. from a
  // navigation or destruction), the callbacks will resolve with std::nullopt.
  // If the initial extraction has not been triggered, it will be iff
  // `trigger_if_not_cached` is true. (This is not available for
  // GetServerUploadEligibilityForPageAsync.)
  //
  // When `kPageContentExtractionCompressCache` is enabled and content is
  // already cached, `GetExtractedPageContentAndEligibilityForPageAsync()`
  // currently inflates and parses it synchronously on the UI thread (see
  // `GetExtractedPageContentAndEligibilityForPage()`).
  // Virtual for testing.
  virtual void GetExtractedPageContentAndEligibilityForPageAsync(
      content::Page& page,
      GetExtractedPageContentAndEligibilityCallback callback,
      bool trigger_if_not_cached = true);
  virtual void GetServerUploadEligibilityForPageAsync(
      content::Page& page,
      GetServerUploadEligibilityCallback callback);

  // Extracts a new APC for `page` and computes its eligibility for server
  // upload, and caches the new result. It will wait for the initial
  // extraction to complete if there is one pending. If the extraction request
  // is cleared or reset (e.g. from a navigation or destruction), the callbacks
  // will resolve with std::nullopt. On-demand extraction is not supported for
  // PDFs and this function will also return a std::nullopt.
  // Virtual for testing.
  virtual void RefreshExtractedPageContentAndEligibilityForPage(
      content::Page& page,
      GetExtractedPageContentAndEligibilityCallback callback);

  // Called when a tab is closed.
  void OnTabClosed(int64_t tab_id);

  // Called when a closed tab is undone.
  void OnTabCloseUndone(int64_t tab_id);

  // Migrates any cached page content from `old_tab_id` to `new_tab_id`. Both
  // tab IDs must be positive. This should only be called when an existing tab
  // is assigned a new tab ID (e.g., during session restore or when discarding
  // a tab by replacing its `WebContents`).
  void UpdateTabId(int64_t old_tab_id, int64_t new_tab_id);

  // Called when the visibility of a WebContents changes.
  void OnVisibilityChanged(std::optional<int64_t> tab_id,
                           content::WebContents* web_contents,
                           content::Visibility visibility);

  // Called when a new navigation happens in a WebContents.
  void OnNewNavigation(std::optional<int64_t> tab_id,
                       content::WebContents* web_contents,
                       bool is_same_document);

  // Called when all the tab models are initialized to perform cleanup of stale
  // entries in the page content cache.
  void RunCleanUpTasksWithActiveTabs(const std::set<int64_t>& all_tab_ids);

  bool IsOnDiskCacheEnabled() const;

  // Asynchronously retrieves the on-disk cached page context for a specific
  // tab. This should be used when a tab is not active and has no WebContents.
  // While the cache checks the `AnnotatedPageContent` version, cached entries
  // may still have been written by an older or newer version of Chrome (or
  // modified on disk), so callers that rely on specific fields must validate
  // them directly.
  void GetPageContentFromOnDiskCache(int64_t tab_id,
                                     GetPageContentCallback callback);

  // Asynchronously retrieves all tab IDs that have cached page content on-disk.
  // Queries metadata only without validating the cached
  // `optimization_guide::proto::PageContext` (e.g. its `AnnotatedPageContent`
  // version), so `GetPageContentFromOnDiskCache()` may still return
  // `std::nullopt`.
  void GetOnDiskCachedTabIds(GetAllTabIdsCallback callback);

  // Returns a handle to the current logical page load for `page`.
  // `page.IsPrimary()` must be true, and this must not be called re-entrantly
  // for `page` while an invalidation callback on `page`'s outgoing handle is
  // running.
  LogicalPageHandle& GetOrCreateLogicalPageHandle(content::Page& page);

 protected:
  // Invoked when `page_content` (either the APC for a non-PDF page or the PDF
  // text for a PDF page) is extracted for `page` at `extraction_time`. Notifies
  // observers and `Producer<PageContent>` subscribers and, if enabled for
  // non-PDF pages, updates the on-disk cache using `tab_id`, `screenshot_data`,
  // and `extraction_time`.
  virtual void OnPageContentExtracted(
      content::Page& page,
      PageContent page_content,
      const std::vector<uint8_t>& screenshot_data,
      std::optional<int64_t> tab_id,
      base::Time extraction_time);

 private:
  friend class AnnotatedPageContentRequest;
  friend class PageContentCacheBrowserTest;

  // Producer<PageContent>:
  void OnSubscribersChanged() override;

  AnnotatedPageContentRequest* GetAnnotatedPageContentRequestFromWebContents(
      content::WebContents* web_contents);
  AnnotatedPageContentRequest* GetAnnotatedPageContentRequestFromPage(
      content::Page& page);

  base::ObserverList<Observer> observers_;
  SubscriberRegistry<PageContent> subscriber_registry_{*this};

  const bool is_page_content_cache_enabled_;
  const std::unique_ptr<PageContentCacheHandler> page_content_cache_handler_;

  base::WeakPtrFactory<PageContentExtractionService> weak_ptr_factory_{this};
};

}  // namespace page_content_annotations

#endif  // COMPONENTS_PAGE_CONTENT_ANNOTATIONS_CONTENT_PAGE_CONTENT_EXTRACTION_SERVICE_H_
