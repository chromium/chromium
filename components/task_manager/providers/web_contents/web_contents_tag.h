// Copyright 2015 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_TASK_MANAGER_PROVIDERS_WEB_CONTENTS_WEB_CONTENTS_TAG_H_
#define COMPONENTS_TASK_MANAGER_PROVIDERS_WEB_CONTENTS_WEB_CONTENTS_TAG_H_

#include <memory>

#include "base/memory/raw_ptr.h"
#include "base/supports_user_data.h"

namespace content {
class WebContents;
}  // namespace content

namespace task_manager {

class RendererTask;
class WebContentsTaskProvider;

// Defines a TaskManager-specific UserData type for WebContents. This is an
// abstract base class for all concrete UserData types. They all share the same
// key. We have a concrete type for each WebContents owning service that the
// task manager is interested in tracking.
//
// The embedder creates the concrete tags and attaches them with Attach().
class WebContentsTag : public base::SupportsUserData::Data {
 public:
  WebContentsTag(const WebContentsTag&) = delete;
  WebContentsTag& operator=(const WebContentsTag&) = delete;
  ~WebContentsTag() override;

  // Retrieves the instance of the WebContentsTag that was attached to the
  // specified WebContents and returns it. If no instance was attached, returns
  // nullptr.
  static const WebContentsTag* FromWebContents(
      const content::WebContents* contents);

  // Attaches `tag` to `contents` and registers it with the
  // WebContentsTagsManager. `contents` must not have a tag yet.
  static void Attach(content::WebContents* contents,
                     std::unique_ptr<WebContentsTag> tag);

  // Removes the tag of `contents` from its task provider and destroys it.
  // Does nothing if `contents` has no tag.
  static void Detach(content::WebContents* contents);

  // The concrete Tags know how to instantiate a |RendererTask| that corresponds
  // to the owning WebContents and Service. This will be used by the
  // WebContentsTaskProvider to create the appropriate Tasks. |task_provicer| is
  // provided in case the task needs it for construction.
  virtual std::unique_ptr<RendererTask> CreateTask(
      WebContentsTaskProvider* task_provider) const = 0;

  content::WebContents* web_contents() const { return web_contents_; }

 protected:
  explicit WebContentsTag(content::WebContents* contents);

 private:
  // The user data key.
  static const void* kTagKey;

  // The owning WebContents.
  raw_ptr<content::WebContents> web_contents_;
};

}  // namespace task_manager

#endif  // COMPONENTS_TASK_MANAGER_PROVIDERS_WEB_CONTENTS_WEB_CONTENTS_TAG_H_
