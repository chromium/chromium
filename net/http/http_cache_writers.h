// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef NET_HTTP_HTTP_CACHE_WRITERS_H_
#define NET_HTTP_HTTP_CACHE_WRITERS_H_

#include <map>
#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "net/base/completion_once_callback.h"
#include "net/http/http_cache.h"
#include "net/http/http_response_info.h"

namespace net {

class CacheBodyCompressor;
class HttpResponseInfo;
class IOBuffer;
class PartialData;

// If multiple HttpCache::Transactions are accessing the same cache entry
// simultaneously, their access to the data read from network is synchronized
// by HttpCache::Writers. This enables each of those transactions to drive
// reading the response body from the network ensuring a slow consumer does not
// starve other consumers of the same resource.
//
// Writers represents the set of all HttpCache::Transactions that are reading
// from the network using the same network transaction and writing to the same
// cache entry. It is owned by the ActiveEntry. The writers object must be
// deleted when HttpCache::WritersDoneWritingToEntry is called as it doesn't
// expect any of its ongoing IO transactions (e.g., network reads or cache
// writers) to complete after that point and won't know what to do with them.
class NET_EXPORT_PRIVATE HttpCache::Writers {
 public:
  // This is the information maintained by Writers in the context of each
  // transaction.
  // |partial| is owned by the transaction and to be sure there are no
  // dangling pointers, it must be ensured that transaction's reference and
  // this information will be removed from writers once the transaction is
  // deleted.
  struct NET_EXPORT_PRIVATE TransactionInfo {
    TransactionInfo(PartialData* partial,
                    bool truncated,
                    HttpResponseInfo info);
    ~TransactionInfo();
    TransactionInfo& operator=(const TransactionInfo&);
    TransactionInfo(const TransactionInfo&);

    raw_ptr<PartialData> partial;
    bool truncated;
    HttpResponseInfo response_info;
  };

  // |cache| and |entry| must outlive this object.
  Writers(HttpCache* cache, scoped_refptr<HttpCache::ActiveEntry> entry);

  Writers(const Writers&) = delete;
  Writers& operator=(const Writers&) = delete;

  ~Writers();

  // Retrieves data from the network transaction associated with the Writers
  // object. This may be done directly (via a network read into |*buf->data()|)
  // or indirectly (by copying from another transactions buffer into
  // |*buf->data()| on network read completion) depending on whether or not a
  // read is currently in progress. May return the result synchronously or
  // return ERR_IO_PENDING: if ERR_IO_PENDING is returned, |callback| will be
  // run to inform the consumer of the result of the Read().
  // |transaction| may be removed while Read() is ongoing. In that case Writers
  // will still complete the Read() processing but will not invoke the
  // |callback|.
  int Read(scoped_refptr<IOBuffer> buf,
           int buf_len,
           CompletionOnceCallback callback,
           Transaction* transaction);

  // Invoked when StopCaching is called on a member transaction.
  // It stops caching only if there are no other transactions. Returns true if
  // caching can be stopped.
  // `keep_entry` should be true if the entry needs to be preserved after
  // truncation. Ignored (forced to false) when cache body compression is
  // active, since partially compressed or unfinalized entries cannot be
  // preserved. Note: dooming restarts queued transactions synchronously, which
  // may re-entrantly destroy `this` and the calling transaction.
  bool StopCaching(bool keep_entry);

  // Membership functions like AddTransaction and RemoveTransaction are invoked
  // by HttpCache on behalf of the HttpCache::Transaction.

  // Adds an HttpCache::Transaction to Writers.
  // Should only be invoked if CanAddWriters() returns true.
  // |parallel_writing_pattern| governs whether writing is an exclusive
  // operation implying that Writers can contain at most one transaction till
  // the completion of the response body. It is illegal to invoke with
  // |parallel_writing_pattern| as PARALLEL_WRITING_NOT_JOIN*  if there is
  // already a transaction present.
  // |transaction| can be destroyed at any point and it should invoke
  // HttpCache::DoneWithEntry() during its destruction. This will also ensure
  // any pointers in |info| are not accessed after the transaction is destroyed.
  void AddTransaction(Transaction* transaction,
                      ParallelWritingPattern initial_writing_pattern,
                      RequestPriority priority,
                      const TransactionInfo& info);

  // Invoked when the transaction is done working with the entry. If the last
  // writer is removed while compression is active (before finalization and
  // metadata persistence complete), the entry is doomed regardless of
  // `success`. Note: dooming restarts queued transactions synchronously, which
  // may re-entrantly destroy `this` and the calling transaction.
  void RemoveTransaction(Transaction* transaction, bool success);

  // Invoked when there is a change in a member transaction's priority or a
  // member transaction is removed.
  void UpdatePriority();

  // Returns true if this object is empty.
  bool IsEmpty() const { return all_writers_.empty(); }

  // Returns true if |transaction| is part of writers.
  bool HasTransaction(const Transaction* transaction) const {
    return all_writers_.contains(const_cast<Transaction*>(transaction));
  }

  // Returns true if more writers can be added for shared writing. Also fills in
  // the |reason| for why a transaction cannot be added.
  bool CanAddWriters(ParallelWritingPattern* reason);

  // Returns if only one transaction can be a member of writers.
  bool IsExclusive() const { return is_exclusive_; }

  // Returns the network transaction which may be nullptr for range requests.
  const HttpTransaction* network_transaction() const {
    return network_transaction_.get();
  }

  void CloseConnectionOnDestruction();

  // Returns the load state of the |network_transaction_| if present else
  // returns LOAD_STATE_IDLE.
  LoadState GetLoadState() const;

  // Sets the network transaction argument to |network_transaction_|. Must be
  // invoked before Read can be invoked.
  void SetNetworkTransaction(
      Transaction* transaction,
      std::unique_ptr<HttpTransaction> network_transaction);

  // Resets the network transaction to nullptr. Required for range requests as
  // they might use the current network transaction only for part of the
  // request. Must only be invoked for range requests.
  void ResetNetworkTransaction();

  // Returns if response is only being read from the network.
  bool network_read_only() const { return network_read_only_; }

  // Returns true if the writer is compressing body data for cache storage.
  // When true, the active writer must read from network (not cache) because
  // disk bytes are compressed while read_offset_ tracks uncompressed bytes.
  bool compressing_for_cache() const { return compressing_for_cache_; }

  // Returns true if the response stored in `response_info_truncation_` was
  // decoded with a shared dictionary (CDT).
  bool did_use_shared_dictionary() const {
    return response_info_truncation_.did_use_shared_dictionary;
  }

  // Disallows zstd cache compression and EOF stream-0 metadata writes on this
  // `Writers` instance. Called before a concurrent non-writer transaction
  // starts writing stream 0 on a shared-dictionary entry, preventing an
  // in-flight async stream-0 write (such as an external-file Blockfile write)
  // from racing with or being overwritten by `DoCacheWriteCompressedMetadata()`
  // or `UpdateEncodedBodySizeInCacheEntry()`. Must be called before `WriteData`
  // begins (so it also stays latched if a `READ`-mode `WriteData` fails without
  // dooming the entry), and when uncompressed (e.g. post-chunk-1 or with zstd
  // compression disabled) intentionally skips
  // `UpdateEncodedBodySizeInCacheEntry()` so stale `response_info_truncation_`
  // cannot overwrite the concurrent update (trading away cached Resource Timing
  // `encoded_body_size` on later hits).
  // Must only be called when `!compressing_for_cache_`.
  void BlockCompression();

  // Returns true if a new transaction can join this Writers group. Returns
  // false if compression is active and data has already been processed,
  // because a late-joiner would receive network data from the current offset
  // but interpret it as offset 0, causing silent data corruption.
  bool CanJoin() const;

  int GetTransactionsCount() const { return all_writers_.size(); }

  // Returns the current priority of the request. It is always the maximum of
  // all the writer transactions.
  RequestPriority priority() const { return priority_; }

 private:
  friend class WritersTest;

  enum class State {
    UNSET,
    NONE,
    NETWORK_READ,
    NETWORK_READ_COMPLETE,
    CACHE_WRITE_DATA,
    CACHE_WRITE_DATA_COMPLETE,
    CACHE_WRITE_COMPRESSED_FINALIZE,
    CACHE_WRITE_COMPRESSED_FINALIZE_COMPLETE,
    CACHE_WRITE_COMPRESSED_METADATA,
    CACHE_WRITE_COMPRESSED_METADATA_COMPLETE,
  };

  // These transactions are waiting on Read. After the active transaction
  // completes writing the data to the cache, their buffer would be filled with
  // the data and their callback will be invoked.
  struct WaitingForRead {
    scoped_refptr<IOBuffer> read_buf;
    int read_buf_len;
    int write_len = 0;
    CompletionOnceCallback callback;
    WaitingForRead(scoped_refptr<IOBuffer> read_buf,
                   int len,
                   CompletionOnceCallback consumer_callback);
    ~WaitingForRead();
    WaitingForRead(WaitingForRead&&);
  };
  using WaitingForReadMap = std::map<Transaction*, WaitingForRead>;

  using TransactionMap = std::map<Transaction*, TransactionInfo>;

  PartialData* GetPartial() const;

  // Runs the state transition loop. Resets and calls |callback_| on exit,
  // unless the return value is ERR_IO_PENDING.
  int DoLoop(int result);

  // State machine functions.
  int DoNetworkRead();
  int DoNetworkReadComplete(int result);
  int DoCacheWriteData(int num_bytes);
  int DoCacheWriteDataComplete(int result);
  int DoCacheWriteCompressedFinalize(int result);
  int DoCacheWriteCompressedFinalizeComplete(int result);
  int DoCacheWriteCompressedMetadata();
  int DoCacheWriteCompressedMetadataComplete(int result);

  // Returns true if the current response should be zstd-compressed on disk.
  bool ShouldCompressForCache() const;

  // Creates and initializes compressor_. On failure, compressing_for_cache_
  // remains false and the caller falls through to uncompressed write.
  void InitCompression();

  // Compresses `num_bytes` from `read_buf_` and writes the result to the
  // cache entry at `current_size`. Returns ERR_IO_PENDING for async disk
  // writes, 0 if zstd buffered internally (no disk write), the number of
  // compressed bytes on synchronous success, or a negative error code on
  // compression or disk write failure.
  int CompressAndWriteBlock(int num_bytes,
                            int current_size,
                            CompletionOnceCallback io_callback);

  // Persists zstd_uncompressed_body_size in the cached response metadata.
  // Prepares the pickle into metadata_buf_ but does not write to disk;
  // the CACHE_WRITE_COMPRESSED_METADATA state performs the actual write.
  void UpdateResponseInfoForCompression();

  // Shared EOF cleanup: erases transactions, notifies waiting readers, and
  // triggers the cache callback. Used by both the normal and compressed EOF
  // paths to avoid duplication.
  void CompleteWritingAndNotifyTransactions();

  // Helper functions for callback.
  void OnNetworkReadFailure(int result);
  void OnCacheWriteFailure();
  void OnDataReceived(int result);

  // Completes any pending IO_PENDING read operations by copying any received
  // bytes from read_buf_ to the given buffer and posts a task to run the
  // callback with |result|.
  void CompleteWaitingForReadTransactions(int result);

  // Removes idle writers, passing |result| which is to be used for any
  // subsequent read transaction.
  void RemoveIdleWriters(int result);

  // Invoked when |active_transaction_| fails to read from network or write to
  // cache. |error| indicates network read error code or cache write error.
  void ProcessFailure(int error);

  // Returns true if |this| only contains idle writers. Idle writers are those
  // that are waiting for Read to be invoked by the consumer.
  bool ContainsOnlyIdleWriters() const;

  // Returns true if its worth marking the entry as truncated.
  // TODO(shivanisha): Refactor this so that it could be const.
  bool ShouldTruncate();

  // Enqueues a truncation operation to the entry. Ignores the response.
  void TruncateEntry();

  // Updates the cached response info with the original encoded body size
  // from the network transaction. This ensures that future reads from cache
  // can report the correct encodedBodySize for Resource Timing.
  void UpdateEncodedBodySizeInCacheEntry();

  // Remove the transaction.
  void EraseTransaction(Transaction* transaction, int result);
  TransactionMap::iterator EraseTransaction(TransactionMap::iterator it,
                                            int result);
  void SetCacheCallback(bool success, const TransactionSet& make_readers);

  // IO Completion callback function.
  void OnIOComplete(int result);

  State next_state_ = State::NONE;

  // True if only reading from network and not writing to cache.
  bool network_read_only_ = false;

  raw_ptr<HttpCache> const cache_ = nullptr;

  // Owner of |this|.
  scoped_refptr<HttpCache::ActiveEntry> entry_;

  std::unique_ptr<HttpTransaction> network_transaction_;

  scoped_refptr<IOBuffer> read_buf_;

  int io_buf_len_ = 0;
  int write_len_ = 0;

  // Compression state for zstd cache write path.
  std::unique_ptr<CacheBodyCompressor> compressor_;
  bool compressing_for_cache_ = false;
  // Set by `BlockCompression()` when a concurrent non-writer initiates a
  // stream-0 write on a shared-dictionary entry. Suppresses both starting zstd
  // compression and `UpdateEncodedBodySizeInCacheEntry()` at EOF (even when
  // uncompressed, falling back on Resource Timing `encoded_body_size` on later
  // hits rather than clobbering stream 0 with stale
  // `response_info_truncation_`).
  bool compression_blocked_ = false;
  int compressed_write_len_ = 0;
  int finalize_remaining_ = 0;
  int finalize_rounds_ = 0;
  scoped_refptr<IOBuffer> metadata_buf_;
  int metadata_buf_len_ = 0;

  // The cache transaction that is the current consumer of network_transaction_
  // ::Read or writing to the entry and is waiting for the operation to be
  // completed. This is used to ensure there is at most one consumer of
  // network_transaction_ at a time.
  raw_ptr<Transaction> active_transaction_ = nullptr;

  // Transactions whose consumers have invoked Read, but another transaction is
  // currently the |active_transaction_|. After the network read and cache write
  // is complete, the waiting transactions will be notified.
  WaitingForReadMap waiting_for_read_;

  // Includes all transactions. ResetStateForEmptyWriters should be invoked
  // whenever all_writers_ becomes empty.
  TransactionMap all_writers_;

  // True if multiple transactions are not allowed e.g. for partial requests.
  bool is_exclusive_ = false;
  ParallelWritingPattern parallel_writing_pattern_ = PARALLEL_WRITING_NONE;

  // Current priority of the request. It is always the maximum of all the writer
  // transactions.
  RequestPriority priority_ = MINIMUM_PRIORITY;

  // Response info of the most recent transaction added to Writers will be used
  // to write back the headers along with the truncated bit set. This is done so
  // that we don't overwrite headers written by a more recent transaction with
  // older headers while truncating.
  HttpResponseInfo response_info_truncation_;

  // Do not mark a partial request as truncated if it is not already a truncated
  // entry to start with.
  bool partial_do_not_truncate_ = false;

  // True if the entry should be kept, even if the response was not completely
  // written.
  bool should_keep_entry_ = true;

  // The latest time `this` starts writing data to the disk cache.
  base::TimeTicks last_disk_cache_access_start_time_;

  CompletionOnceCallback callback_;  // Callback for active_transaction_.

  // Since cache_ can destroy |this|, |cache_callback_| is only invoked at the
  // end of DoLoop().
  base::OnceClosure cache_callback_;  // Callback for cache_.

  base::WeakPtrFactory<Writers> weak_factory_{this};
};

}  // namespace net

#endif  // NET_HTTP_HTTP_CACHE_WRITERS_H_
