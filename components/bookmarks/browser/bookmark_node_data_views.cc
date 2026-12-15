// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/bookmarks/browser/bookmark_node_data.h"

#include <algorithm>

#include "base/check.h"
#include "base/no_destructor.h"
#include "base/pickle.h"
#include "base/strings/utf_string_conversions.h"
#include "build/build_config.h"
#include "ui/base/clipboard/clipboard_format_type.h"
#include "ui/base/dragdrop/os_exchange_data.h"
#include "url/url_constants.h"

namespace bookmarks {

void BookmarkNodeData::Write(const base::FilePath& profile_path,
                             ui::OSExchangeData* data) const {
  DCHECK(data);

  // Dragging a folder can populate elements with both bookmark and
  // folder entries; only the first entry is a URL.
  if (elements.size() > 0 && elements[0].is_url) {
    if (elements[0].url.SchemeIs(url::kJavaScriptScheme)) {
      data->SetString(base::UTF8ToUTF16(elements[0].url.spec()));
    } else {
      // When dragging several URLs and no folders, also write all the URLs as
      // text, like WriteToClipboard() does. Since SetURL() is called too, drop
      // targets that want a URL use the first one rather than parse the text.
      // This has to come before SetURL(), which also writes the first URL as
      // text: only the first text written is read.
      if (size() > 1 && std::ranges::all_of(elements, &Element::is_url)) {
        data->SetString(GetText());
      }
      data->SetURL(elements[0].url, elements[0].title);
    }
  }

  base::Pickle data_pickle;
  WriteToPickle(profile_path, &data_pickle);

  data->SetPickledData(ui::ClipboardFormatType::BookmarkEntriesType(),
                       data_pickle);
}

bool BookmarkNodeData::Read(const ui::OSExchangeData& data) {
  elements.clear();

  profile_path_.clear();

  if (data.HasCustomFormat(ui::ClipboardFormatType::BookmarkEntriesType())) {
    if (std::optional<base::Pickle> drag_data_pickle =
            data.GetPickledData(ui::ClipboardFormatType::BookmarkEntriesType());
        drag_data_pickle.has_value()) {
      if (!ReadFromPickle(base::PickleIterator(*drag_data_pickle))) {
        return false;
      }
    }
  } else if (std::vector<ui::ClipboardUrlInfo> result =
                 data.GetURLs(ui::FilenameToURLPolicy::CONVERT_FILENAMES);
             !result.empty()) {
    ReadFromTuple(result.front().url, result.front().title);
  }

  return is_valid();
}

}  // namespace bookmarks
