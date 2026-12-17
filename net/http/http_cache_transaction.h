// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// This file declares HttpCache::Transaction, a private class of HttpCache so
// it should only be included by http_cache.cc

#ifndef NET_HTTP_HTTP_CACHE_TRANSACTION_H_
#define NET_HTTP_HTTP_CACHE_TRANSACTION_H_

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <memory>
#include <optional>
#include <string>

#include "base/byte_size.h"
#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/raw_ptr_exclusion.h"
#include "base/memory/scoped_refptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/trace_event/trace_event.h"
#include "net/base/completion_once_callback.h"
#include "net/base/completion_repeating_callback.h"
#include "net/base/io_buffer.h"
#include "net/base/ip_endpoint.h"
#include "net/base/load_states.h"
#include "net/base/net_error_details.h"
#include "net/base/net_errors.h"
#include "net/base/request_priority.h"
#include "net/http/http_cache.h"
#include "net/http/http_cache_util.h"
#include "net/http/http_request_headers.h"
#include "net/http/http_response_headers.h"
#include "net/http/http_response_info.h"
#include "net/http/http_transaction.h"
#include "net/http/partial_data.h"
#include "net/log/net_log_with_source.h"
#include "net/socket/connection_attempts.h"
#include "net/websockets/websocket_handshake_stream_base.h"

namespace net {

class CacheBodyDecompressor;
class PartialData;
struct HttpRequestInfo;
struct LoadTimingInfo;
class SSLPrivateKey;

// This is the transaction that is returned by the HttpCache transaction
// factory.
class NET_EXPORT_PRIVATE HttpCache::Transaction : public HttpTransaction {
 public:
  // The transaction has the following modes, which apply to how it may access
  // its cache entry.
  //
  //  o If the mode of the transaction is NONE, then it is in "pass through"
  //    mode and all methods just forward to the inner network transaction.
  //
  //  o If the mode of the transaction is only READ, then it may only read from
  //    the cache entry.
  //
  //  o If the mode of the transaction is only WRITE, then it may only write to
  //    the cache entry.
  //
  //  o If the mode of the transaction is READ_WRITE, then the transaction may
  //    optionally modify the cache entry (e.g., possibly corresponding to
  //    cache validation).
  //
  //  o If the mode of the transaction is UPDATE, then the transaction may
  //    update existing cache entries, but will never create a new entry or
  //    respond using the entry read from the cache.
  enum Mode {
    NONE = 0,
    READ_META = 1 << 0,
    READ_DATA = 1 << 1,
    READ = READ_META | READ_DATA,
    WRITE = 1 << 2,
    READ_WRITE = READ | WRITE,
    UPDATE = READ_META | WRITE,  // READ_WRITE & ~READ_DATA
  };

  Transaction(RequestPriority priority, HttpCache* cache);

  Transaction(const Transaction&) = delete;
  Transaction& operator=(const Transaction&) = delete;

  ~Transaction() override;

  // Virtual so it can be extended for testing.
  virtual Mode mode() const;

  const std::string& method() const { return method_; }

  const std::string& key() const { return cache_key_; }

  // Returns the LoadState of the writer transaction of a given ActiveEntry. In
  // other words, returns the LoadState of this transaction without asking the
  // http cache, because this transaction should be the one currently writing
  // to the cache entry.
  LoadState GetWriterLoadState() const;

  void SetIOCallBackForTest(CompletionRepeatingCallback cb) {
    io_callback_ = cb;
  }

  // Returns the IO callback specific to HTTPCache callbacks. This is done
  // indirectly so the callbacks can be replaced when testing.
  // TODO(https://crbug.com/1454228/): Find a cleaner way to do this so the
  // callback can be called directly.
  const CompletionRepeatingCallback& cache_io_callback() {
    return cache_io_callback_;
  }
  void SetCacheIOCallBackForTest(CompletionRepeatingCallback cb) {
    cache_io_callback_ = cb;
  }

  const NetLogWithSource& net_log() const;

  // Bypasses the cache lock whenever there is lock contention.
  void BypassLockForTest() { bypass_lock_for_test_ = true; }

  void BypassLockAfterHeadersForTest() {
    bypass_lock_after_headers_for_test_ = true;
  }

  // Generates a failure when attempting to conditionalize a network request.
  void FailConditionalizationForTest() {
    fail_conditionalization_for_test_ = true;
  }

  // HttpTransaction methods:
  int Start(const HttpRequestInfo* request_info,
            CompletionOnceCallback callback,
            const NetLogWithSource& net_log) override;
  int RestartIgnoringLastError(CompletionOnceCallback callback) override;
  int RestartWithCertificate(scoped_refptr<X509Certificate> client_cert,
                             scoped_refptr<SSLPrivateKey> client_private_key,
                             CompletionOnceCallback callback) override;
  int RestartWithAuth(const AuthCredentials& credentials,
                      CompletionOnceCallback callback) override;
  bool IsReadyToRestartForAuth() override;
  int Read(IOBuffer* buf,
           int buf_len,
           CompletionOnceCallback callback) override;
  void StopCaching() override;
  base::ByteSize GetTotalReceivedBytes() const override;
  base::ByteSize GetTotalSentBytes() const override;
  base::ByteSize GetReceivedBodyBytes() const override;
  void DoneReading() override;
  const HttpResponseInfo* GetResponseInfo() const override;
  LoadState GetLoadState() const override;
  bool GetLoadTimingInfo(LoadTimingInfo* load_timing_info) const override;
  void PopulateLoadTimingInternalInfo(
      LoadTimingInternalInfo* load_timing_internal_info) const override;
  bool GetRemoteEndpoint(IPEndPoint* endpoint) const override;
  void PopulateNetErrorDetails(NetErrorDetails* details) const override;
  void SetPriority(RequestPriority priority) override;
  void SetWebSocketHandshakeStreamCreateHelper(
      WebSocketHandshakeStreamBase::CreateHelper* create_helper) override;
  void SetConnectedCallback(const ConnectedCallback& callback) override;
  void SetRequestHeadersCallback(RequestHeadersCallback callback) override;
  void SetResponseHeadersCallback(ResponseHeadersCallback callback) override;
  void SetEarlyResponseHeadersCallback(
      ResponseHeadersCallback callback) override;
  void SetModifyRequestHeadersCallback(
      base::RepeatingCallback<void(HttpRequestHeaders*)> callback) override;
  void SetIsSharedDictionaryReadAllowedCallback(
      base::RepeatingCallback<bool()> callback) override;
  ConnectionAttempts GetConnectionAttempts() const override;
  void CloseConnectionOnDestruction() override;

  // Invoked when parallel validation cannot proceed due to response failure
  // and this transaction needs to be restarted.
  void SetValidatingCannotProceed();

  // Invoked to remove the association between a transaction waiting to be
  // added to an entry and the entry.
  void ResetCachePendingState() { cache_pending_ = false; }

  void CancelEntryLockTimeout() {
    entry_lock_waiting_since_ = base::TimeTicks();
  }

  RequestPriority priority() const { return priority_; }
  PartialData* partial() { return partial_.get(); }
  bool is_truncated() { return truncated_; }

  // Invoked when this writer transaction is about to be removed from entry.
  // If result is an error code, a future Read should fail with |result|.
  void WriterAboutToBeRemovedFromEntry(int result);

  // Invoked when this transaction is about to become a reader because the cache
  // entry has finished writing.
  void WriteModeTransactionAboutToBecomeReader();

  // Add time spent writing data in the disk cache. Used for histograms.
  void AddDiskCacheWriteTime(base::TimeDelta elapsed);

 private:
  struct NetworkTransactionInfo {
    NetworkTransactionInfo();

    NetworkTransactionInfo(const NetworkTransactionInfo&) = delete;
    NetworkTransactionInfo& operator=(const NetworkTransactionInfo&) = delete;

    ~NetworkTransactionInfo();

    // Load timing information for the last network request, if any. Set in the
    // 304 and 206 response cases, as the network transaction may be destroyed
    // before the caller requests load timing information.
    std::unique_ptr<LoadTimingInfo> old_network_trans_load_timing;
    base::ByteSize total_received_bytes;
    base::ByteSize total_sent_bytes;
    base::ByteSize received_body_bytes;
    ConnectionAttempts old_connection_attempts;
    IPEndPoint old_remote_endpoint;
  };

  enum State {
    STATE_UNSET,

    // Normally, states are traversed in approximately this order.
    STATE_NONE,
    STATE_GET_BACKEND,
    STATE_GET_BACKEND_COMPLETE,
    STATE_INIT_ENTRY,
    STATE_OPEN_OR_CREATE_ENTRY,
    STATE_OPEN_OR_CREATE_ENTRY_COMPLETE,
    STATE_DOOM_ENTRY,
    STATE_DOOM_ENTRY_COMPLETE,
    STATE_CREATE_ENTRY,
    STATE_CREATE_ENTRY_COMPLETE,
    STATE_ADD_TO_ENTRY,
    STATE_ADD_TO_ENTRY_COMPLETE,
    STATE_DONE_HEADERS_ADD_TO_ENTRY_COMPLETE,
    STATE_CACHE_READ_RESPONSE,
    STATE_CACHE_READ_RESPONSE_COMPLETE,
    STATE_WRITE_UPDATED_PREFETCH_RESPONSE,
    STATE_WRITE_UPDATED_PREFETCH_RESPONSE_COMPLETE,
    STATE_CACHE_DISPATCH_VALIDATION,
    STATE_CACHE_QUERY_DATA,
    STATE_CACHE_QUERY_DATA_COMPLETE,
    STATE_START_PARTIAL_CACHE_VALIDATION,
    STATE_COMPLETE_PARTIAL_CACHE_VALIDATION,
    STATE_CACHE_UPDATE_STALE_WHILE_REVALIDATE_TIMEOUT,
    STATE_CACHE_UPDATE_STALE_WHILE_REVALIDATE_TIMEOUT_COMPLETE,
    STATE_CONNECTED_CALLBACK,
    STATE_CONNECTED_CALLBACK_COMPLETE,
    STATE_SETUP_ENTRY_FOR_READ,
    STATE_SEND_REQUEST,
    STATE_SEND_REQUEST_COMPLETE,
    STATE_SUCCESSFUL_SEND_REQUEST,
    STATE_UPDATE_CACHED_RESPONSE,
    STATE_CACHE_WRITE_UPDATED_RESPONSE,
    STATE_CACHE_WRITE_UPDATED_RESPONSE_COMPLETE,
    STATE_UPDATE_CACHED_RESPONSE_COMPLETE,
    STATE_OVERWRITE_CACHED_RESPONSE,
    STATE_CACHE_WRITE_RESPONSE,
    STATE_CACHE_WRITE_RESPONSE_COMPLETE,
    STATE_TRUNCATE_CACHED_DATA,
    STATE_TRUNCATE_CACHED_DATA_COMPLETE,
    STATE_PARTIAL_HEADERS_RECEIVED,
    STATE_HEADERS_PHASE_CANNOT_PROCEED,
    STATE_FINISH_HEADERS,
    STATE_FINISH_HEADERS_COMPLETE,

    // These states are entered from Read.
    STATE_NETWORK_READ_CACHE_WRITE,
    STATE_NETWORK_READ_CACHE_WRITE_COMPLETE,
    STATE_CACHE_READ_DATA,
    STATE_CACHE_READ_DATA_COMPLETE,
    // These states are entered if the request should be handled exclusively
    // by the network layer (skipping the cache entirely).
    STATE_NETWORK_READ,
    STATE_NETWORK_READ_COMPLETE,
  };

  // Action to take when restarting a transaction after a No-Vary-Search
  // failure.
  enum class RestartCacheEntryAction {
    kDontErase,  // Leave the entry in the NoVarySearchCache.
    kErase,      // Erase the entry from the NoVarySearchCache.
  };

  // Result of trying to apply No-Vary-Search to request.
  //
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(NoVarySearchUseResult)
  enum class NoVarySearchUseResult : uint8_t {
    kNotApplied = 0,    // Request unsuitable, or feature disabled.
    kNoMatch = 1,       // Not found in NoVarySearchCache.
    kURLUnchanged = 2,  // There was a match, but the URL was identical.
    kUsed = 3,          // Original URL was used.
    kNotSuitable = 4,   // Unusable according to in-memory hints.
    kNotOpenable = 5,   // Cache entry doesn't exist or couldn't be opened.
    kReadOnlyNeedsValidation = 6,  // Validation required but write not allowed.
    kIncompleteBody = 7,           // Cached response body was incomplete.
    kCouldntConditionalize = 8,    // Couldn't send conditional request.
    kValidated = 9,                // Original URL response was revalidated.
    kUpdated = 10,                 // Original URL response was updated.
    kCacheLockTimeout = 11,        // Failed to get cache lock; cache not used.
    kMaxValue = kCacheLockTimeout,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/net/enums.xml:NoVarySearchUseResult)

  // Reason why we ended up with status ENTRY_OTHER.
  //
  // These values are persisted to logs. Entries should not be renumbered and
  // numeric values should never be reused.
  //
  // LINT.IfChange(OtherStatusReason)
  enum class OtherStatusReason : uint8_t {
    kNoReason = 0,             // Status was not set to ENTRY_OTHER.
    kReadingAuthResponse = 1,  // Stopped caching to read auth response body.
    kNetworkError = 2,         // A network error happened.
    kResponseValidation = 3,   // Response validation failed.
    kDeleteFullEntry = 4,      // Need to delete a full entry.
    kPartialRequest = 5,       // Partial requests are hard to log.
    kRangeHeaderFound = 6,     // Request had Range header.
    kTruncatedEntry = 7,       // Cache entry was truncated.
    kPartialValidation = 8,    // Validating a partial entry.
    kPreConditionalized = 9,   // Externally conditionalized request.
    kValidatePartial = 10,     // Validating partial response failed.
    kIgnoreRangeRequest = 11,  // Very miscellaneous range failure.
    kBlockedByIpSpace = 12,    // Blocked by Private Network Access.
    kMaxValue = kBlockedByIpSpace,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/net/enums.xml:HttpCacheNotCoveredReason)

  // The status of the entry that we are considering to doom.
  //
  // LINT.IfChange(HttpCacheEntryRejectionStatus)
  enum class HttpCacheEntryRejectionStatus {
    // The cache entry was rejected.
    kRejection = 0,
    // The cache entry was not rejected because it is usable.
    kNoRejectionUsable = 1,
    // The cache entry was not rejected because the request is for a partial
    // cache entry.
    kNoRejectionPartial = 2,
    // The cache entry was not rejected because the transaction is not in
    // read-write mode.
    kNoRejectionNonReadWriteMode = 3,
    // The cache entry was not rejected because cache validation was skipped.
    kNoRejectionSkipCacheValidation = 4,
    // The cache entry was not rejected because the request was loaded only from
    // cache.
    kNoRejectionLoadOnlyFromCache = 5,
    // The cache entry should be rejected, but handled as not rejected because
    // kHttpCacheSkipUnusableEntry feature is disabled. This is intended to
    // measure the performance impact of the in-memory unusable flag.
    kNoRejectionHintDisabled = 6,
    kMaxValue = kNoRejectionHintDisabled,
  };
  // LINT.ThenChange(//tools/metrics/histograms/metadata/net/enums.xml:HttpCacheEntryRejectionStatus)

  // Runs the state transition loop. Resets and calls |callback_| on exit,
  // unless the return value is ERR_IO_PENDING.
  int DoLoop(int result);

  // Each of these methods corresponds to a State value.  If there is an
  // argument, the value corresponds to the return of the previous state or
  // corresponding callback.
  int DoGetBackend();
  int DoGetBackendComplete(int result);
  int DoInitEntry();
  int DoOpenOrCreateEntry();
  int DoOpenOrCreateEntryComplete(int result);
  int DoDoomEntry();
  int DoDoomEntryComplete(int result);
  int DoCreateEntry();
  int DoCreateEntryComplete(int result);
  int DoAddToEntry();
  int DoAddToEntryComplete(int result);
  int DoDoneHeadersAddToEntryComplete(int result);
  int DoCacheReadResponse();
  int DoCacheReadResponseComplete(int result);
  int DoCacheWriteUpdatedPrefetchResponse(int result);
  int DoCacheWriteUpdatedPrefetchResponseComplete(int result);
  int DoCacheDispatchValidation();
  int DoCacheQueryData();
  int DoCacheQueryDataComplete(int result);
  int DoCacheUpdateStaleWhileRevalidateTimeout();
  int DoCacheUpdateStaleWhileRevalidateTimeoutComplete(int result);
  int DoConnectedCallback();
  int DoConnectedCallbackComplete(int result);
  int DoSetupEntryForRead();
  int DoStartPartialCacheValidation();
  int DoCompletePartialCacheValidation(int result);
  int DoSendRequest();
  int DoSendRequestComplete(int result);
  int DoSuccessfulSendRequest();
  int DoUpdateCachedResponse();
  int DoCacheWriteUpdatedResponse();
  int DoCacheWriteUpdatedResponseComplete(int result);
  int DoUpdateCachedResponseComplete(int result);
  int DoOverwriteCachedResponse();
  int DoCacheWriteResponse();
  int DoCacheWriteResponseComplete(int result);
  int DoTruncateCachedData();
  int DoTruncateCachedDataComplete(int result);
  int DoTruncateCachedMetadata();
  int DoTruncateCachedMetadataComplete(int result);
  int DoPartialHeadersReceived();
  int DoHeadersPhaseCannotProceed(int result);
  int DoFinishHeaders(int result);
  int DoFinishHeadersComplete(int result);
  int DoNetworkReadCacheWrite();
  int DoNetworkReadCacheWriteComplete(int result);
  int DoCacheReadData();
  int DoCacheReadDataComplete(int result);
  int DoNetworkRead();
  int DoNetworkReadComplete(int result);

  // Adds time out handling while waiting to be added to entry or after headers
  // phase is complete.
  void AddCacheLockTimeoutHandler(ActiveEntry* entry);

  // Resets per-entry state and sets `request_` and fields derived from it.
  void SetRequest(const NetLogWithSource& net_log);

  // Returns true if the request should be handled exclusively by the network
  // layer (skipping the cache entirely).
  bool ShouldPassThrough();

  // Called to begin reading from the cache.  Returns network error code.
  int BeginCacheRead();

  // Called to begin validating the cache entry.  Returns network error code.
  int BeginCacheValidation();

  // Called to begin validating an entry that stores partial content.  Returns
  // a network error code.
  int BeginPartialCacheValidation();

  // Validates the entry headers against the requested range and continues with
  // the validation of the rest of the entry.  Returns a network error code.
  int ValidateEntryHeadersAndContinue();

  // Called to start requests which were given an "if-modified-since" or
  // "if-none-match" validation header by the caller (NOT when the request was
  // conditionalized internally in response to LOAD_VALIDATE_CACHE).
  // Returns a network error code.
  int BeginExternallyConditionalizedRequest();

  // Called to restart a network transaction after an error.  Returns network
  // error code.
  int RestartNetworkRequest();

  // Called to restart a network transaction with a client certificate.
  // Returns network error code.
  int RestartNetworkRequestWithCertificate(
      scoped_refptr<X509Certificate> client_cert,
      scoped_refptr<SSLPrivateKey> client_private_key);

  // Called to restart a network transaction with authentication credentials.
  // Returns network error code.
  int RestartNetworkRequestWithAuth(const AuthCredentials& credentials);

  // Called to determine if we need to validate the cache entry before using it,
  // and whether the validation should be synchronous or asynchronous.
  ValidationType RequiresValidation();

  // Called to make the request conditional (to ask the server if the cached
  // copy is valid).  Returns true if able to make the request conditional.
  bool ConditionalizeRequest();

  // Determines if saved response permits conditionalization, and extracts
  // etag/last-modified values. Only depends on |response_.headers|.
  // |*etag_value| and |*last_modified_value| will be set if true is returned,
  // but may also be modified in other cases.
  bool IsResponseConditionalizable(std::string* etag_value,
                                   std::string* last_modified_value) const;

  // Returns true if |method_| indicates that we should only try to open an
  // entry and not attempt to create.
  bool ShouldOpenOnlyMethods() const;

  HttpCacheEntryRejectionStatus GetHttpCacheEntryRejectionStatus(
      uint8_t in_memory_info);

  // Returns true if the resource info MemoryEntryDataHints bit flags in
  // |in_memory_info| and the current request & load flags suggest that
  // the cache entry in question is not actually usable for HTTP
  // (i.e. already expired, and nothing is forcing us to disregard that).
  bool MaybeRejectBasedOnEntryInMemoryData(uint8_t in_memory_info);

  // Returns true if response_ is such that, if saved to cache, it would only
  // be usable if load flags asked us to ignore caching headers.
  // (return value of false makes no statement as to suitability of the entry).
  bool ComputeUnusablePerCachingHeaders();

  // Makes sure that a 206 response is expected.  Returns true on success.
  // On success, handling_206_ will be set to true if we are processing a
  // partial entry.
  bool ValidatePartialResponse();

  // Handles a response validation error by bypassing the cache.
  void IgnoreRangeRequest();

  // Fixes the response headers to match expectations for a HEAD request.
  void FixHeadersForHead();

  // Called to write a response to the cache entry. `truncated` indicates if the
  // entry should be marked as incomplete. Must not be called by a non-writer
  // transaction while `entry_` is actively compressing its body.
  int WriteResponseInfoToEntry(const HttpResponseInfo& response,
                               bool truncated);

  // Helper function, should be called with result of WriteResponseInfoToEntry
  // (or the result of the callback, when WriteResponseInfoToEntry returns
  // ERR_IO_PENDING). Calls DoneWithEntry if |result| is not the right
  // number of bytes. It is expected that the state that calls this will
  // return whatever net error code this function returns, which currently
  // is always "OK".
  int OnWriteResponseInfoToEntryComplete(int result);

  // Configures the transaction to read from the network and stop writing to the
  // entry. It will release the entry if possible. Returns true if caching could
  // be stopped successfully. It will not be stopped if there are multiple
  // transactions writing to the cache simultaneously. Note: dooming the entry
  // restarts queued transactions synchronously, which may re-entrantly destroy
  // `this`.
  bool StopCachingImpl(bool success);

  // Informs the HttpCache that this transaction is done with the entry and
  // changes the mode to NONE. Set |entry_is_complete| to false if the
  // transaction has not yet finished fully writing or reading the request
  // to/from the entry. If |entry_is_complete| is false the result may be either
  // a truncated or a doomed entry based on whether the stored response can be
  // resumed or not. Note: dooming the entry restarts queued transactions
  // synchronously, which may re-entrantly destroy `this`.
  void DoneWithEntry(bool entry_is_complete);

  // Dooms the given entry so that it will not be reused for other requests,
  // then calls `DoneWithEntry()`.
  //
  // This happens when network conditions have changed since the entry was
  // cached, which results in deterministic failures when trying to use the
  // cache entry. In order to let future requests succeed, the cache entry
  // should be doomed.
  void DoomInconsistentEntry();

  // Returns an error to signal the caller that the current read failed. The
  // current operation |result| is also logged. If |restart| is true, the
  // transaction should be restarted.
  int OnCacheReadError(int result, bool restart);

  // Called when the cache lock timeout fires.
  void OnCacheLockTimeout(base::TimeTicks start_time);

  // Deletes the current partial cache entry (sparse), and optionally removes
  // the control object (partial_).
  void DoomPartialEntry(bool delete_object);

  // Performs the needed work after receiving data from the network, when
  // working with range requests.
  int DoPartialNetworkReadCompleted(int result);

  // Performs the needed work after receiving data from the cache, when
  // working with range requests.
  int DoPartialCacheReadCompleted(int result);

  // Restarts this transaction after deleting the cached data. It is meant to
  // be used when the current request cannot be fulfilled due to conflicts
  // between the byte range request and the cached entry. Must only be called
  // before response headers have been returned (`!reading_`).
  int DoRestartPartialRequest();

  // Resets the relevant internal state to remove traces of internal processing
  // related to range requests. Deletes |partial_| if |delete_object| is true.
  void ResetPartialState(bool delete_object);

  // Resets |network_trans_|, which must be non-NULL.  Also updates
  // |old_network_trans_load_timing_|, which must be NULL when this is called.
  void ResetNetworkTransaction();

  // Returns the currently active network transaction.
  const HttpTransaction* network_transaction() const;
  HttpTransaction* network_transaction();

  // Returns the network transaction from |this| or from writers only if it was
  // moved from |this| to writers. This is so that statistics of the network
  // transaction are not attributed to any other writer member.
  const HttpTransaction* GetOwnedOrMovedNetworkTransaction() const;

  // Returns true if we should bother attempting to resume this request if it is
  // aborted while in progress. If |has_data| is true, the size of the stored
  // data is considered for the result.
  bool CanResume(bool has_data);

  // Setter for response_ and auth_response_. It updates its cache entry status,
  // if needed.
  void SetResponse(const HttpResponseInfo& new_response);
  void SetAuthResponse(const HttpResponseInfo& new_response);

  void UpdateCacheEntryStatus(
      HttpResponseInfo::CacheEntryStatus new_cache_entry_status);

  void UpdateCacheEntryStatusToOther(OtherStatusReason reason);

  // Sets the response.cache_entry_status to the current cache_entry_status_.
  void SyncCacheEntryStatusToResponse();

  // Logs histograms for this transaction. It is invoked when the transaction is
  // either complete or is done writing to entry and will continue in
  // network-only mode.
  void RecordHistograms();

  // Returns true if this transaction is a member of entry_->writers.
  bool InWriters() const;

  // Returns true if this transaction may update cached response info (stream 0)
  // on `entry_`. Returns false if `entry_` is null or while `entry_`'s writer
  // is actively compressing the entry body so stream-0 compression metadata
  // finalized at EOF is not overwritten.
  bool CanUpdateCachedResponseInfo() const;

  // Called to signal completion of asynchronous IO. Note that this callback is
  // used in the conventional sense where one layer calls the callback of the
  // layer above it e.g. this callback gets called from the network transaction
  // layer. In addition, it is also used for HttpCache layer to let this
  // transaction know when it is out of a queued state in ActiveEntry and can
  // continue its processing.
  void OnIOComplete(int result);

  // Called to signal completion of an asynchronous HTTPCache operation. It
  // uses a separate callback from OnIoComplete so that cache transaction
  // operations and network IO can be run in parallel.
  void OnCacheIOComplete(int result);

  // When in a DoLoop, use this to set the next state as it verifies that the
  // state isn't set twice.
  void TransitionToState(State state);

  // Helper function to decide the next reading state.
  int TransitionToReadingState();

  // Saves network transaction info using |transaction|.
  void SaveNetworkTransactionInfo(const HttpTransaction& transaction);

  // Determines whether caching should be disabled for a response, given its
  // headers. Updates the appropriate data structures.
  bool UpdateAndReportCacheability(const HttpResponseHeaders& headers);

  // 304 revalidations of resources that set security headers and that get
  // forwarded might need to set these headers again to avoid being blocked.
  void UpdateSecurityHeadersBeforeForwarding();

  enum class DiskCacheAccessType {
    kRead,
    kWrite,
  };
  void BeginDiskCacheAccessTimeCount();
  void EndDiskCacheAccessTimeCount(DiskCacheAccessType type);

  void RecordEntrySizeHistograms(const disk_cache::Entry& entry);

  // Returns true if the current transaction is in-scope for No-Vary-Search
  // treatment.
  bool IsNoVarySearchApplicable() const;

  // Returns true if the current transaction is using a URL that was rewritten
  // by the NoVarySearchCache.
  bool IsUsingURLFromNoVarySearchCache() const;

  // Checks for a matching entry in the NoVarySearchCache. If one is found, and
  // the URL is different, modifies `request_` to use the matching entry, and
  // returns kUsed. Otherwise returns kNoMatch or KURLUnchanged.
  NoVarySearchUseResult LookupRequestInNoVarySearchCache();

  // Removes the used NoVarySearchCache entry from the NoVarySearchCache, sets
  // `use_no_vary_search_cache_` to false, and restarts the transaction from the
  // beginning.
  [[nodiscard]] int RestartWithoutNoVarySearchCache(
      RestartCacheEntryAction entry_action,
      NoVarySearchUseResult restart_reason);

  static std::string_view NoVarySearchUseResultToString(
      NoVarySearchUseResult result);

  // If `mutable_request_` has not been initialized, initialize it by making a
  // shallow copy of `request_`, and then modify `request_` to point to it.
  void EnsureMutableRequest();

  // Tears down `decompressor_` and resets `compressed_disk_offset_`, ensuring
  // the matching HTTP_CACHE_DECOMPRESS NetLog End event is emitted with the
  // given `reason`. No-op when `decompressor_` is null. Use this everywhere
  // a decompressor is destroyed outside the normal data-phase EOF/error
  // sites — destructor, restart paths, replacement-response branch — so
  // every BeginEvent is paired with an EndEvent.
  void TeardownDecompressor(std::string_view reason);

  State next_state_{STATE_NONE};

  // Set when a HTTPCache transaction is pending in parallel with other IO.
  bool waiting_for_cache_io_ = false;

  // If a pending async HTTPCache transaction takes longer than the parallel
  // Network IO, this will store the result of the Network IO operation until
  // the cache transaction completes (or times out).
  std::optional<int> pending_io_result_ = std::nullopt;

  // Used for state change trace events.
  const perfetto::Track track_for_state_change_;

  // Initial request with which Start() was invoked.
  raw_ptr<const HttpRequestInfo> initial_request_ = nullptr;

  // `mutable_request_` is assigned to `request_` after allocation. It must be
  // declared before `request_` so that it will be destroyed afterwards to
  // prevent that pointer from dangling.
  std::unique_ptr<HttpRequestInfo> mutable_request_;

  // The request this transaction is currently processing. Always points either
  // to `initial_request_` or `mutable_request_`. Is set back to
  // `initial_request_` when the transaction is restarted.
  raw_ptr<const HttpRequestInfo> request_ = nullptr;

  std::string method_;
  RequestPriority priority_;
  NetLogWithSource net_log_;
  // If extra_headers specified a "if-modified-since" or "if-none-match",
  // `external_validation_` contains the value of those headers.
  std::optional<http_cache_util::ValidationHeaders> external_validation_;
  base::WeakPtr<HttpCache> cache_;
  scoped_refptr<HttpCache::ActiveEntry> entry_;
  // This field is not a raw_ptr<> because it was filtered by the rewriter for:
  // #addr-of
  scoped_refptr<HttpCache::ActiveEntry> new_entry_;
  std::unique_ptr<HttpTransaction> network_trans_;
  CompletionOnceCallback callback_;  // Consumer's callback.
  HttpResponseInfo response_;
  HttpResponseInfo auth_response_;

  // This is only populated when we want to modify a prefetch request in some
  // way for future transactions, while leaving it untouched for the current
  // one. DoCacheReadResponseComplete() sets this to a copy of |response_|,
  // and modifies the members for future transactions. Then,
  // WriteResponseInfoToEntry() writes |updated_prefetch_response_| to the cache
  // entry if it is populated, or |response_| otherwise. Finally,
  // WriteResponseInfoToEntry() resets this to std::nullopt.
  std::unique_ptr<HttpResponseInfo> updated_prefetch_response_;

  raw_ptr<const HttpResponseInfo, AcrossTasksDanglingUntriaged> new_response_ =
      nullptr;
  std::string cache_key_;
  Mode mode_ = NONE;
  bool reading_ = false;          // We are already reading. Never reverts to
                                  // false once set.
  bool invalid_range_ = false;    // We may bypass the cache for this request.
  bool truncated_ = false;        // We don't have all the response data.
  bool is_sparse_ = false;        // The data is stored in sparse byte ranges.
  bool range_requested_ = false;  // The user requested a byte range.
  bool handling_206_ = false;     // We must deal with this 206 response.
  bool cache_pending_ = false;    // We are waiting for the HttpCache.

  // Signals that response headers were received from the network during
  // validation that did not match the existing cache entry, and this
  // transaction is attempting to allocate a replacement cache entry. If
  // replacement entry allocation fails with ERR_CACHE_RACE, this flag signals
  // to DoHeadersPhaseCannotProceed() that network headers were already
  // received, so the transaction should degrade cleanly to pass-through
  // (mode_ = NONE) rather than restarting the request over the network.
  bool done_headers_create_new_entry_ = false;

  bool vary_mismatch_ = false;  // The request doesn't match the stored vary
                                // data.
  bool couldnt_conditionalize_request_ = false;
  bool bypass_lock_for_test_ = false;  // A test is exercising the cache lock.
  bool bypass_lock_after_headers_for_test_ = false;  // A test is exercising the
                                                     // cache lock.
  bool fail_conditionalization_for_test_ =
      false;  // Fail ConditionalizeRequest.

  scoped_refptr<IOBuffer> read_buf_;

  // Length of the buffer passed in Read().
  int read_buf_len_ = 0;

  scoped_refptr<IOBuffer> cache_buf_;
  int io_buf_len_ = 0;
  int read_offset_ = 0;
  // Disk offset for reads on the compressed cache path. Advances by the
  // number of compressed bytes consumed from disk on each decompression
  // step. This is a disk position, not a count of bytes delivered to the
  // consumer, so it must not be compared against Content-Length.
  //
  // size_t: accumulated from size_t bytes_consumed (zstd output);
  // checked_cast<int> at the ReadData() call site.
  size_t compressed_disk_offset_ = 0;
  int effective_load_flags_ = 0;
  std::unique_ptr<PartialData> partial_;  // We are dealing with range requests.
  CompletionRepeatingCallback io_callback_;
  CompletionRepeatingCallback cache_io_callback_;  // cache-specific IO callback
  base::RepeatingCallback<bool()> is_shared_dictionary_read_allowed_callback_;

  // Error code to be returned from a subsequent Read call if shared writing
  // failed in a separate transaction.
  int shared_writing_error_ = OK;

  // --- Decompression state for zstd-compressed cache entries ---

  // Helper class that encapsulates all zstd decompression state and logic.
  // Created in DoCacheReadResponseComplete() when
  // zstd_uncompressed_body_size is present; destroyed when the read completes
  // or the transaction is destroyed.
  // Non-null indicates the cache entry body is zstd-compressed and needs
  // decompression.
  std::unique_ptr<CacheBodyDecompressor> decompressor_;

  // Members used to track data for histograms.
  // This cache_entry_status_ takes precedence over
  // response_.cache_entry_status. In fact, response_.cache_entry_status must be
  // kept in sync with cache_entry_status_ (via SetResponse and
  // UpdateCacheEntryStatus).
  HttpResponseInfo::CacheEntryStatus cache_entry_status_ =
      HttpResponseInfo::CacheEntryStatus::ENTRY_UNDEFINED;
  base::TimeTicks entry_lock_waiting_since_;
  base::TimeTicks first_cache_access_since_;
  base::TimeTicks send_request_since_;
  base::TimeTicks read_headers_since_;
  base::TimeTicks last_disk_cache_access_start_time_;
  std::optional<base::TimeDelta> total_disk_cache_read_time_;
  std::optional<base::TimeDelta> total_disk_cache_write_time_;
  base::TimeTicks first_nvs_cache_lookup_end_time_;
  bool recorded_histograms_ = false;
  bool has_opened_or_created_entry_ = false;
  bool record_entry_open_or_creation_time_ = false;
  bool recorded_response_freshness_is_zero_ = false;

  NetworkTransactionInfo network_transaction_info_;

  // True if this transaction created the network transaction that is now being
  // used by writers. This is used to check that only this transaction should
  // account for the network bytes and other statistics of the network
  // transaction.
  // TODO(shivanisha) Note that if this transaction dies mid-way and there are
  // other writer transactions, no transaction then accounts for those
  // statistics.
  bool moved_network_transaction_to_writers_ = false;

  // True if we should look up the URL in the NoVarySearchCache. Starts true if
  // the kHttpCacheNoVarySearch feature is enabled. Set to false if the
  // transaction needs to be restarted because the URL returned by the
  // NoVarySearchCache was not usable.
  bool read_no_vary_search_cache_;

  // The result of applying the No-Vary-Search to the request. For UMA.
  NoVarySearchUseResult no_vary_search_use_result_ =
      NoVarySearchUseResult::kNotApplied;

  // The first reason why `cache_entry_status_` ended up set to ENTRY_OTHER.
  // Logged to UMA on destruction when `cache_entry_status_` is ENTRY_OTHER.
  OtherStatusReason other_status_reason_ = OtherStatusReason::kNoReason;

  // If an entry in the NoVarySearchCache was found to be unhelpful, this
  // handle can be used to erase it. Only set if an entry was found in the
  // NoVerySearchCache and hasn't been erased already. This is also used as a
  // flag to indicate we are using a URL provided by the NoVarySearchCache.
  std::optional<NoVarySearchCache::EraseHandle>
      no_vary_search_cache_erase_handle_;

  // The helper object to use to create WebSocketHandshakeStreamBase
  // objects. Only relevant when establishing a WebSocket connection.
  // This is passed to the underlying network transaction. It is stored here in
  // case the transaction does not exist yet.
  raw_ptr<WebSocketHandshakeStreamBase::CreateHelper>
      websocket_handshake_stream_base_create_helper_ = nullptr;

  ConnectedCallback connected_callback_;
  RequestHeadersCallback request_headers_callback_;
  ResponseHeadersCallback early_response_headers_callback_;
  ResponseHeadersCallback response_headers_callback_;

  // True if the Transaction is currently processing the DoLoop.
  bool in_do_loop_ = false;

  base::WeakPtrFactory<Transaction> weak_factory_{this};
};

}  // namespace net

#endif  // NET_HTTP_HTTP_CACHE_TRANSACTION_H_
