// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_REPORTING_REPORTING_UPLOADER_H_
#define NET_REPORTING_REPORTING_UPLOADER_H_

#include <memory>
#include <string>

#include "base/functional/callback.h"
#include "base/functional/callback_helpers.h"
#include "net/base/net_export.h"

class GURL;

namespace url {
class Origin;
}  // namespace url

namespace net {

class IsolationInfo;
class URLRequest;
class URLRequestContext;

// Uploads already-serialized reports and converts responses to one of the
// specified outcomes.
class NET_EXPORT ReportingUploader {
 public:
  enum class Outcome { SUCCESS, REMOVE_ENDPOINT, FAILURE };

  using UploadCallback = base::OnceCallback<void(Outcome outcome)>;
  // Called before starting a payload request and when following a redirect on
  // a payload request, with the request and the target URL for the upcoming
  // hop (`request->url()` on initial start, `redirect_info.new_url` on
  // redirect). Implementations should remove any previously-attached headers
  // that are not eligible for the target URL.
  using PrepareUploadRequestCallback =
      base::RepeatingCallback<void(const GURL&, URLRequest*)>;

  virtual ~ReportingUploader();

  // Starts to upload the reports in |json| (properly tagged as JSON data) to
  // |url|, and calls |callback| when complete (whether successful or not).
  // All of the reports in |json| must describe requests to the same origin;
  // |report_origin| must be that origin. Credentials may be sent with the
  // upload if |eligible_for_credentials| is true. Embedded URL credentials are
  // never used, and cross-origin or CORS-tainted redirects to URLs with
  // embedded credentials fail.
  virtual void StartUpload(const url::Origin& report_origin,
                           const GURL& url,
                           const IsolationInfo& isolation_info,
                           const std::string& json,
                           int max_depth,
                           bool eligible_for_credentials,
                           UploadCallback callback) = 0;

  // Cancels pending uploads.
  virtual void OnShutdown() = 0;

  // Creates a real implementation of |ReportingUploader| that uploads reports
  // using |context|.
  static std::unique_ptr<ReportingUploader> Create(
      const URLRequestContext* context,
      PrepareUploadRequestCallback callback = base::DoNothing());

  virtual int GetPendingUploadCountForTesting() const = 0;
};

}  // namespace net

#endif  // NET_REPORTING_REPORTING_UPLOADER_H_
