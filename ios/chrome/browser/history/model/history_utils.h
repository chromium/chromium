// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_CHROME_BROWSER_HISTORY_MODEL_HISTORY_UTILS_H_
#define IOS_CHROME_BROWSER_HISTORY_MODEL_HISTORY_UTILS_H_

class GURL;

namespace history {
struct QueryOptions;
}  // namespace history

namespace ios {

// Returns true if this looks like the type of URL that should be added to the
// history. This filters out URLs such a JavaScript.
bool CanAddURLToHistory(const GURL& url);

// Returns the default `history::QueryOptions` for querying browsing history
// in iOS surfaces (e.g., History UI and Tab Grid search). Sets
// `duplicate_policy` to `REMOVE_ALL_DUPLICATES` when `remove_all_duplicates`
// is true, or `REMOVE_DUPLICATES_PER_DAY` otherwise. Callers that paginate
// results should set `max_count` on the returned options.
history::QueryOptions CreateBrowsingHistoryQueryOptions(
    bool remove_all_duplicates);

}  // namespace ios

#endif  // IOS_CHROME_BROWSER_HISTORY_MODEL_HISTORY_UTILS_H_
