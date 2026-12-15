// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/task_manager/providers/web_contents/web_contents_tags_manager.h"

#include <algorithm>

#include "base/memory/singleton.h"
#include "components/task_manager/providers/web_contents/web_contents_task_provider.h"

namespace task_manager {

// static
WebContentsTagsManager* WebContentsTagsManager::GetInstance() {
  return base::Singleton<WebContentsTagsManager>::get();
}

void WebContentsTagsManager::AddTag(WebContentsTag* tag) {
  CHECK(tag, base::NotFatalUntil::M162);
  tracked_tags_.push_back(tag);

  if (provider_) {
    provider_->OnWebContentsTagCreated(tag);
  }
}

void WebContentsTagsManager::RemoveTag(WebContentsTag* tag) {
  CHECK(tag, base::NotFatalUntil::M162);
  tracked_tags_.erase(std::ranges::find(tracked_tags_, tag));

  // No need to inform the provider here. The provider will create an entry
  // for each WebContents it's tracking which is a WebContentsObserver and
  // can be used to track the lifetime of the WebContents.

  // We must however make sure that the provider has already forgotten about the
  // tag and its associated web_contents.
  if (provider_) {
    CHECK(!provider_->HasWebContents(tag->web_contents()));
  }
}

void WebContentsTagsManager::SetProvider(WebContentsTaskProvider* provider) {
  CHECK(provider, base::NotFatalUntil::M162);
  CHECK(!provider_, base::NotFatalUntil::M162);
  provider_ = provider;
}

void WebContentsTagsManager::ClearProvider() {
  CHECK(provider_, base::NotFatalUntil::M162);
  provider_ = nullptr;
}

void WebContentsTagsManager::ClearFromProvider(const WebContentsTag* tag) {
  if (provider_) {
    provider_->OnWebContentsTagRemoved(tag);
  }
}

WebContentsTagsManager::WebContentsTagsManager() : provider_(nullptr) {}

WebContentsTagsManager::~WebContentsTagsManager() = default;

}  // namespace task_manager
