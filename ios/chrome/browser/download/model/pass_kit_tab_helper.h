// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_DOWNLOAD_MODEL_PASS_KIT_TAB_HELPER_H_
#define IOS_CHROME_BROWSER_DOWNLOAD_MODEL_PASS_KIT_TAB_HELPER_H_

#import <Foundation/Foundation.h>

#import <memory>

#import "base/feature_list.h"
#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/metrics/field_trial_params.h"
#import "base/scoped_observation.h"
#import "ios/chrome/browser/shared/model/utils/rust_unzipper.h"
#import "ios/web/public/download/download_task_observer.h"
#import "ios/web/public/web_state_observer.h"
#import "ios/web/public/web_state_user_data.h"

@protocol WebContentCommands;
namespace web {
class DownloadTask;
class NavigationContext;
class WebState;
}  // namespace web

// Keys of the UMA Download.IOSDownload*PassKitResult histograms.
inline constexpr char kUmaDownloadPassKitResult[] =
    "Download.IOSDownloadPassKitResult";
inline constexpr char kUmaDownloadBundledPassKitResult[] =
    "Download.IOSDownloadBundledPassKitResult";

// Enables enforcing a maximum size limit on PassKit downloads and `.pkpasses`
// bundle extraction.
BASE_DECLARE_FEATURE(kIOSPassKitDownloadSizeLimit);

// Default maximum allowed size in bytes for a downloaded PassKit file and its
// total inflated `.pkpasses` contents (10 MiB). Apple documents up to 10 passes
// or 150 MB per bundle
// (https://developer.apple.com/documentation/walletpasses/distributing-and-updating-a-pass#Create-a-bundle-of-passes),
// but individual `.pkpass` files are typically a few hundred KiB and Chrome
// holds downloaded and extracted buffers simultaneously in memory (~2x peak)
// before `PKPass` parsing. A conservative 10 MiB default accommodates large
// high-resolution bundles while bounding in-process memory usage, and can be
// tuned via Finch based on `IOS.Download.PassKit.ExceededSizeLimit`.
inline constexpr int kMaxPassKitDownloadBytes = 10 * 1024 * 1024;

// Feature parameter overriding the maximum allowed PassKit download and
// inflated bundle size in bytes when `kIOSPassKitDownloadSizeLimit` is enabled.
// Non-positive values fall back to `kMaxPassKitDownloadBytes`.
extern const base::FeatureParam<int> kIOSPassKitDownloadSizeLimitBytes;

// Histogram recording the size (in MiB) of PassKit downloads rejected for
// exceeding the configured size limit.
inline constexpr char kIOSPassKitDownloadExceededSizeLimitHistogram[] =
    "IOS.Download.PassKit.ExceededSizeLimit";

// Enum for the Download.IOSDownloadPassKitResult UMA histogram to report the
// results of the PassKit download.
// Note: This enum is used to back the DownloadPassKitResult UMA enum, and
// should be treated as append-only.
// LINT.IfChange(DownloadPassKitResult)
enum class DownloadPassKitResult {
  kSuccessful = 0,
  // PassKit download failed for a reason other than wrong MIME type or 401/403
  // HTTP response.
  kOtherFailure = 1,
  // PassKit download failed due to either a 401 or 403 HTTP response.
  kUnauthorizedFailure = 2,
  // PassKit download did not download the correct MIME type. This can happen
  // when web server redirects to login page instead of returning PassKit data.
  kWrongMimeTypeFailure = 3,
  // There was a failure when parsing pass kit data.
  kParsingFailure = 4,
  // There was a failure when parsing some pass kit data, but the parsing
  // succeeded on some passes.
  kPartialFailure = 5,
  // PassKit download exceeded the configured download size limit.
  kDownloadSizeLimitExceeded = 6,
  // `.pkpasses` archive extraction exceeded configured size or entry limits.
  kUnzipLimitExceeded = 7,
  kMaxValue = kUnzipLimitExceeded,
};
// LINT.ThenChange(/tools/metrics/histograms/metadata/download/enums.xml:DownloadPassKitResult)

// TabHelper which downloads pkpass file, constructs PKPass object and passes
// that PKPass to the delegate.
class PassKitTabHelper : public web::WebStateUserData<PassKitTabHelper>,
                         public web::DownloadTaskObserver,
                         public web::WebStateObserver {
 public:
  PassKitTabHelper(const PassKitTabHelper&) = delete;
  PassKitTabHelper& operator=(const PassKitTabHelper&) = delete;

  ~PassKitTabHelper() override;

  // Asynchronously downloads pkpass file using the given `task` when the
  // WebState is visible; downloads triggered while hidden are dropped, and any
  // prior in-progress download is cancelled. Asks delegate to present "Add
  // pkpass" dialog when the download is complete.
  virtual void Download(std::unique_ptr<web::DownloadTask> task);

  // Set the web content handler, used to display the passkit UI.
  void SetWebContentsHandler(id<WebContentCommands> handler);

 protected:
  // Allow subclassing from PassKitTabHelper for testing purposes.
  explicit PassKitTabHelper(web::WebState* web_state);

 private:
  friend class web::WebStateUserData<PassKitTabHelper>;

  // web::WebStateObserver overrides:
  void WasHidden(web::WebState* web_state) override;
  void DidStartNavigation(web::WebState* web_state,
                          web::NavigationContext* navigation_context) override;
  void DidFinishNavigation(web::WebState* web_state,
                           web::NavigationContext* navigation_context) override;

  // web::DownloadTaskObserver overrides:
  void OnDownloadUpdated(web::DownloadTask* task) override;

  // Cancels the active download task and invalidates pending asynchronous
  // callbacks.
  void CancelPendingDownloads();

  // Called when the downloaded data of bundled passkits is available.
  void OnDownloadBundledPassesDataRead(DownloadPassKitResult uma_result,
                                       NSData* data);

  // Called when the downloaded data of a single passkit is available.
  void OnDownloadPassDataRead(DownloadPassKitResult uma_result, NSData* data);

  // Called when all the downloaded data are available.
  void OnDownloadDataAllRead(std::string uma_histogram,
                             DownloadPassKitResult uma_result,
                             NSArray<NSData*>* all_data);

  // Handles the result of the UnzipData operation.
  void OnUnzipCompleted(DownloadPassKitResult uma_result,
                        UnzipResultData result);

  raw_ptr<web::WebState> web_state_;
  __weak id<WebContentCommands> handler_ = nil;
  // Currently active download task, if any.
  std::unique_ptr<web::DownloadTask> task_;

  base::ScopedObservation<web::WebState, web::WebStateObserver>
      web_state_observation_{this};

  base::WeakPtrFactory<PassKitTabHelper> weak_factory_{this};
};

#endif  // IOS_CHROME_BROWSER_DOWNLOAD_MODEL_PASS_KIT_TAB_HELPER_H_
