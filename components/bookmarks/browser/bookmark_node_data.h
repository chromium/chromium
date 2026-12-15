// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_BOOKMARKS_BROWSER_BOOKMARK_NODE_DATA_H_
#define COMPONENTS_BOOKMARKS_BROWSER_BOOKMARK_NODE_DATA_H_

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/callback_forward.h"
#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "build/build_config.h"
#include "components/bookmarks/browser/bookmark_node.h"
#include "ui/base/clipboard/clipboard_buffer.h"
#include "url/gurl.h"

#if defined(TOOLKIT_VIEWS)
#include "ui/base/clipboard/clipboard_format_type.h"
#endif

namespace base {
class Pickle;
class PickleIterator;
}

#if defined(TOOLKIT_VIEWS)
namespace ui {
class OSExchangeData;
}
#endif

namespace bookmarks {

class BookmarkModel;

// BookmarkNodeData is used to represent the following:
//
// . A single URL.
// . A single node from the bookmark model.
// . A set of nodes from the bookmark model.
//
// BookmarkNodeData is used by bookmark related views to represent a dragged
// bookmark or bookmarks.
//
// Typical usage when writing data for a drag is:
//   BookmarkNodeData data(node_user_is_dragging);
//   data.Write(os_exchange_data_for_drag);
//
// Typical usage to read is:
//   BookmarkNodeData data;
//   if (data.Read(os_exchange_data))
//     // data is valid, contents are in elements.

struct BookmarkNodeData {
  // Element represents a single node.
  struct Element {
    Element();
    explicit Element(const BookmarkNode* node);
    Element(const Element& other);
    ~Element();

    // If true, this element represents a URL.
    bool is_url;

    // The URL, only valid if is_url is true.
    GURL url;

    // Title of the entry, used for both urls and folders.
    std::u16string title;

    // Date of when this node was created.
    base::Time date_added;

    // Date of the last modification. Only used for folders.
    base::Time date_folder_modified;

    // Children, only used for non-URL nodes.
    std::vector<Element> children;

    // Meta info for the bookmark node.
    BookmarkNode::MetaInfoMap meta_info_map;

    int64_t id() const { return id_; }
    void set_id(int64_t id) { id_ = id; }

   private:
    friend struct BookmarkNodeData;

#if !BUILDFLAG(IS_APPLE)
    // For reading/writing this Element.
    void WriteToLegacyPickle(base::Pickle* pickle) const;
    bool ReadFromLegacyPickle(base::PickleIterator* iterator, size_t depth = 0);

    // Serializes this Element to a pickle.
    base::Pickle ToPickle() const;
    // Deserializes this Element from an iterator. Returns true if the
    // operation succeeds.
    bool FromPickle(base::PickleIterator iterator, size_t depth = 0);
#endif

    // ID of the node.
    int64_t id_;
  };

  BookmarkNodeData();
  BookmarkNodeData(const BookmarkNodeData& other);

  // Created a BookmarkNodeData populated from the arguments.
  explicit BookmarkNodeData(const BookmarkNode* node);
  explicit BookmarkNodeData(
      const std::vector<raw_ptr<const BookmarkNode, DanglingUntriaged>>& nodes);

  ~BookmarkNodeData();

  static void ClipboardContainsBookmarks(
      base::OnceCallback<void(bool)> callback);

  // Reads bookmarks from the given vector.
  // Returns true if the operation succeeds, which also implies that this
  // contains valid data (is non-empty).
  bool ReadFromVector(
      const std::vector<raw_ptr<const BookmarkNode, DanglingUntriaged>>& nodes);

  // Creates a single-bookmark DragData from url/title pair.
  // Returns true if the operation succeeds, which also implies that this
  // contains valid data (is non-empty).
  bool ReadFromTuple(const GURL& url, const std::u16string& title);

  // Writes bookmarks to the specified clipboard.
  void WriteToClipboard(bool is_off_the_record);

  // Reads bookmarks from the specified clipboard. Prefers data written via
  // WriteToClipboard() but will also attempt to read a plain bookmark.
  // `callback` will always be called, returning the data on success (is
  // non-empty), or null on failure.
  static void ReadFromClipboard(
      ui::ClipboardBuffer buffer,
      base::OnceCallback<void(std::unique_ptr<BookmarkNodeData>)> callback);

  // Parses newline-delimited valid URLs from `text` into bookmark data.
  // Returns null if `text` is empty or any non-empty line is not a valid URL.
  static std::unique_ptr<BookmarkNodeData> FromText(std::u16string_view text);

  // Reads plain text from `buffer` and parses it via `FromText()`. Passes null
  // to `callback` if the clipboard does not contain valid plain-text URLs.
  // `notify_if_restricted` controls whether to notify the user if clipboard
  // access is restricted by policy.
  static void ReadFromTextClipboard(
      ui::ClipboardBuffer buffer,
      bool notify_if_restricted,
      base::OnceCallback<void(std::unique_ptr<BookmarkNodeData>)> callback);

#if defined(TOOLKIT_VIEWS)
  // Writes elements to data. If the first element is a URL, its URL and title
  // are written in a format other apps can use. If there are several elements
  // and all of them are URLs, they're also written as text, one per line, like
  // WriteToClipboard() does.
  // `profile_path` is used to identify which profile the data came from. Use an
  // empty path to indicate that the data is not associated with any profile.
  void Write(const base::FilePath& profile_path,
             ui::OSExchangeData* data) const;

  // Restores this data from the clipboard, returning true on success.
  bool Read(const ui::OSExchangeData& data);
#endif

#if !BUILDFLAG(IS_APPLE)
  // Writes the data for a drag to `pickle`.
  void WriteToPickle(const base::FilePath& profile_path,
                     base::Pickle* pickle) const;

  // Reads the data for a drag from `data_iterator`.
  // Returns true if the operation succeeds, which also implies that this
  // contains valid data (is non-empty).
  bool ReadFromPickle(base::PickleIterator data_iterator);
#endif

  // Returns the nodes represented by this DragData. If this DragData was
  // created from the same profile then the nodes from the model are returned.
  // If the nodes can't be found (may have been deleted), an empty vector is
  // returned.
  std::vector<raw_ptr<const BookmarkNode, DanglingUntriaged>> GetNodes(
      BookmarkModel* model,
      const base::FilePath& profile_path) const;

  // Convenience for getting the first node. Returns NULL if the data doesn't
  // match any nodes or there is more than one node.
  const BookmarkNode* GetFirstNode(BookmarkModel* model,
                                   const base::FilePath& profile_path) const;

  // Do we contain valid data?
  bool is_valid() const { return !elements.empty(); }

  // Returns true if there is a single url.
  bool has_single_url() const { return size() == 1 && elements[0].is_url; }

  // Number of elements.
  size_t size() const { return elements.size(); }

  // Clears the data.
  void Clear();

  // Sets `profile_path_`. This is useful for the constructors/readers that
  // don't set it. This should only be called if the profile path is not
  // already set.
  void SetOriginatingProfilePath(const base::FilePath& profile_path);

  // Returns true if this data is from the specified profile path.
  bool IsFromProfilePath(const base::FilePath& profile_path) const;

  // The actual elements written to the clipboard.
  std::vector<Element> elements;

 private:
#if !BUILDFLAG(IS_APPLE)
  // Returns the URL of each URL element and the title of each folder, one per
  // line.
  std::u16string GetText() const;
#endif

  // Path of the profile we originated from.
  base::FilePath profile_path_;
};

}  // namespace bookmarks

#endif  // COMPONENTS_BOOKMARKS_BROWSER_BOOKMARK_NODE_DATA_H_
