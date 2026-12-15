// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/task_manager/providers/web_contents/web_contents_tag.h"

#include "components/task_manager/providers/web_contents/web_contents_tags_manager.h"
#include "content/public/browser/web_contents.h"

namespace task_manager {

// static
const WebContentsTag* WebContentsTag::FromWebContents(
    const content::WebContents* contents) {
  CHECK(contents, base::NotFatalUntil::M162);
  return static_cast<const WebContentsTag*>(contents->GetUserData(kTagKey));
}

// static
void WebContentsTag::Attach(content::WebContents* contents,
                            std::unique_ptr<WebContentsTag> tag) {
  CHECK(contents, base::NotFatalUntil::M162);
  CHECK(tag, base::NotFatalUntil::M162);
  CHECK(!FromWebContents(contents), base::NotFatalUntil::M162);
  WebContentsTag* tag_ptr = tag.get();
  contents->SetUserData(kTagKey, std::move(tag));
  WebContentsTagsManager::GetInstance()->AddTag(tag_ptr);
}

// static
void WebContentsTag::Detach(content::WebContents* contents) {
  const WebContentsTag* tag = FromWebContents(contents);
  if (!tag) {
    return;
  }
  WebContentsTagsManager::GetInstance()->ClearFromProvider(tag);
  contents->RemoveUserData(kTagKey);
}

WebContentsTag::WebContentsTag(content::WebContents* contents)
    : web_contents_(contents) {
  CHECK(contents, base::NotFatalUntil::M162);
  // You can't tag the |contents| here. The object creation is not complete yet.
  // This is done by Attach().
}

WebContentsTag::~WebContentsTag() {
  WebContentsTagsManager::GetInstance()->RemoveTag(this);
}

// static
const void* WebContentsTag::kTagKey = &WebContentsTag::kTagKey;

}  // namespace task_manager
