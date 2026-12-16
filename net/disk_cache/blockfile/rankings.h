// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// See net/disk_cache/disk_cache.h for the public interface.

#ifndef NET_DISK_CACHE_BLOCKFILE_RANKINGS_H_
#define NET_DISK_CACHE_BLOCKFILE_RANKINGS_H_

#include <array>
#include <list>
#include <memory>

#include "base/memory/raw_ptr.h"
#include "net/base/net_export.h"
#include "net/disk_cache/blockfile/addr.h"
#include "net/disk_cache/blockfile/mapped_file.h"
#include "net/disk_cache/blockfile/storage_block-inl.h"
#include "net/disk_cache/blockfile/storage_block.h"

namespace disk_cache {

class BackendImpl;
struct LruData;
class Rankings;
class RankingsBlockHandle;
struct RankingsNode;
typedef StorageBlock<RankingsNode> CacheRankingsBlock;

// Type of crashes generated for the unit tests.
enum RankCrashes {
  NO_CRASH = 0,
  INSERT_EMPTY_1,
  INSERT_EMPTY_2,
  INSERT_EMPTY_3,
  INSERT_ONE_1,
  INSERT_ONE_2,
  INSERT_ONE_3,
  INSERT_LOAD_1,
  INSERT_LOAD_2,
  REMOVE_ONE_1,
  REMOVE_ONE_2,
  REMOVE_ONE_3,
  REMOVE_ONE_4,
  REMOVE_HEAD_1,
  REMOVE_HEAD_2,
  REMOVE_HEAD_3,
  REMOVE_HEAD_4,
  REMOVE_TAIL_1,
  REMOVE_TAIL_2,
  REMOVE_TAIL_3,
  REMOVE_LOAD_1,
  REMOVE_LOAD_2,
  REMOVE_LOAD_3,
  MAX_CRASH
};

// Base class for Rankings iterator-related functionality; extracted for
// testability only.
class NET_EXPORT_PRIVATE RankingsIteratorTracker {
 public:
  RankingsIteratorTracker();
  ~RankingsIteratorTracker();

  typedef std::pair<CacheAddr, raw_ptr<RankingsBlockHandle>> IteratorPair;
  typedef std::list<IteratorPair> IteratorList;

  IteratorList& iterators_for_testing() { return iterators_; }

 protected:
  IteratorList& iterators() { return iterators_; }

 private:
  friend class RankingsBlockHandle;
  void TrackRankingsBlockHandle(RankingsBlockHandle& handle,
                                bool start_tracking);
  IteratorList iterators_;
};

// Keeps track of a unique_ptr<CacheRankingsBlock> that was received by
// iterating on a rankings list. It keeps it registered with the
// Rankings object to keep it up to date as mutations happen.
//
// Besides nodes, it can also represent positions before and after the end
// of the list.
class NET_EXPORT_PRIVATE RankingsBlockHandle {
 public:
  // Same as BeforeFirst().
  RankingsBlockHandle();

  // Takes ownership of `data`; expects `rankings` to outlast it.
  // Registers `this` with `rankings`.
  RankingsBlockHandle(RankingsIteratorTracker& rankings,
                      std::unique_ptr<CacheRankingsBlock> data);
  RankingsBlockHandle(const RankingsBlockHandle&) = delete;
  RankingsBlockHandle(RankingsBlockHandle&&);
  ~RankingsBlockHandle();

  RankingsBlockHandle& operator=(const RankingsBlockHandle&) = delete;
  RankingsBlockHandle& operator=(RankingsBlockHandle&&);

  // Represents a position past the end of a rankings list. It does not point to
  // a node (`get()` will return null), but Rankings::GetNext()/GetPrev()
  // understand it.
  static RankingsBlockHandle PastLast() {
    RankingsBlockHandle result;
    result.past_last_ = true;
    return result;
  }

  // Represent a position before the beginning of a rankings list. It does not
  // point to a node (`get()` will return null), but Rankings::GetNext()/
  // GetPrev() understand it.
  static RankingsBlockHandle BeforeFirst() { return RankingsBlockHandle(); }

  CacheRankingsBlock* get() const { return data_.get(); }

  bool IsPastLast() const;
  bool IsBeforeFirst() const;

  // Stops tracking the block, and extract it out. This should be used when
  // the block is about to become dead.
  std::unique_ptr<CacheRankingsBlock> ExtractBlock();

 private:
  void UpdateSubscription(bool start_tracking);

  raw_ptr<RankingsIteratorTracker> rankings_;
  std::unique_ptr<CacheRankingsBlock> data_;
  // `past_last_` == true, with `data_` null represents that this is
  // positioned after the end of the rankings chain.
  // `past_last_` == false with `data_` null represents that this is
  // positioned before the beginning of the rankings chain.
  bool past_last_;
};

// This class handles the ranking information for the cache.
class Rankings : public RankingsIteratorTracker {
 public:
  // Possible lists of entries.
  enum List {
    NO_USE = 0,   // List of entries that have not been reused.
    LOW_USE,      // List of entries with low reuse.
    HIGH_USE,     // List of entries with high reuse.
    RESERVED,     // Reserved for future use.
    DELETED,      // List of recently deleted or doomed entries.
    LAST_ELEMENT
  };

  // If we have multiple lists, we have to iterate through all at the same time.
  // This structure keeps track of where we are on the iteration.
  struct Iterator {
    Iterator();
    ~Iterator();
    void Reset();

    // Which entry was returned to the user.
    List list = List::NO_USE;
    // Nodes on the first three lists.
    std::array<RankingsBlockHandle, 3> nodes;
    bool initialized = false;
  };

  Rankings();

  Rankings(const Rankings&) = delete;
  Rankings& operator=(const Rankings&) = delete;

  ~Rankings();

  bool Init(BackendImpl* backend, bool count_lists);

  // Restores original state, leaving the object ready for initialization.
  void Reset();

  // Inserts a given entry at the head of the queue.
  void Insert(CacheRankingsBlock* node, List list);

  // Removes a given entry from the LRU list. If |strict| is true, this method
  // assumes that |node| is not pointed to by an active iterator. On the other
  // hand, removing that restriction allows the current "head" of an iterator
  // to be removed from the list (basically without control of the code that is
  // performing the iteration), so it should be used with extra care.
  void Remove(CacheRankingsBlock* node, List list, bool strict);

  // Moves a given entry to the head.
  void UpdateRank(CacheRankingsBlock* node, List list);

  // Iterates through the list.
  RankingsBlockHandle GetNext(const RankingsBlockHandle& handle, List list);
  RankingsBlockHandle GetPrev(const RankingsBlockHandle& handle, List list);

  // Peforms a simple self-check of the lists, and returns the number of items
  // or an error code (negative value).
  int SelfCheck();

  // Returns false if the entry is clearly invalid. from_list is true if the
  // node comes from the LRU list.
  bool SanityCheck(CacheRankingsBlock* node, bool from_list) const;
  bool DataSanityCheck(CacheRankingsBlock* node, bool from_list) const;

  // Sets the |contents| field of |node| to |address|.
  void SetContents(CacheRankingsBlock* node, CacheAddr address);

 private:

  void ReadHeads();
  void ReadTails();
  void WriteHead(List list);
  void WriteTail(List list);

  // Gets the rankings information for a given rankings node. We may end up
  // sharing the actual memory with a loaded entry, but we are not taking a
  // reference to that entry, so |rankings| must be short lived.
  bool GetRanking(CacheRankingsBlock* rankings);

  // Makes |rankings| suitable to live a long life.
  void ConvertToLongLived(CacheRankingsBlock* rankings);

  // Finishes a list modification after a crash.
  void CompleteTransaction();
  void FinishInsert(CacheRankingsBlock* rankings);
  void RevertRemove(CacheRankingsBlock* rankings);

  // Returns false if node is not properly linked. This method may change the
  // provided |list| to reflect the list where this node is actually stored.
  bool CheckLinks(CacheRankingsBlock* node, CacheRankingsBlock* prev,
                  CacheRankingsBlock* next, List* list);

  // Checks the links between two consecutive nodes.
  bool CheckSingleLink(CacheRankingsBlock* prev, CacheRankingsBlock* next);

  // Peforms a simple check of the list, and returns the number of items or an
  // error code (negative value).
  int CheckList(List list);

  // Walks a list in the desired direction until the nodes |end1| or |end2| are
  // reached. Returns an error code (0 on success), the number of items verified
  // and the addresses of the last nodes visited.
  int CheckListSection(List list, Addr end1, Addr end2, bool forward,
                       Addr* last, Addr* second_last, int* num_items);

  // Returns true if addr is the head or tail of any list. When there is a
  // match |list| will contain the list number for |addr|.
  bool IsHead(CacheAddr addr, List* list) const;
  bool IsTail(CacheAddr addr, List* list) const;

  // Updates the iterators whenever node is being changed.
  void UpdateIterators(CacheRankingsBlock* node);

  // Updates the iterators when node at address |addr| is being removed to point
  // to |next| instead.
  void UpdateIteratorsForRemoved(CacheAddr addr, CacheRankingsBlock* next);

  // Keeps track of the number of entries on a list.
  void IncrementCounter(List list);
  void DecrementCounter(List list);

  bool init_ = false;
  bool count_lists_;
  std::array<Addr, LAST_ELEMENT> heads_;
  std::array<Addr, LAST_ELEMENT> tails_;
  raw_ptr<BackendImpl> backend_;

  // Data related to the LRU lists.
  // May point to a mapped file's unmapped memory at destruction time.
  raw_ptr<LruData, DisableDanglingPtrDetection> control_data_;
};

}  // namespace disk_cache

#endif  // NET_DISK_CACHE_BLOCKFILE_RANKINGS_H_
