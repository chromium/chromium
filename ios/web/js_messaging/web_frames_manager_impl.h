// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef IOS_WEB_JS_MESSAGING_WEB_FRAMES_MANAGER_IMPL_H_
#define IOS_WEB_JS_MESSAGING_WEB_FRAMES_MANAGER_IMPL_H_

#import <map>
#import <memory>
#import <optional>
#import <string>

#import "base/memory/raw_ptr.h"
#import "base/memory/weak_ptr.h"
#import "base/observer_list.h"
#import "ios/web/public/js_messaging/web_frames_manager.h"

namespace web {
enum class ContentWorld;
class WebFrame;
class WebFramesManagerTreeDetails;

class WebFramesManagerImpl : public WebFramesManager {
 public:
  explicit WebFramesManagerImpl(ContentWorld content_world);
  ~WebFramesManagerImpl() override;

  WebFramesManagerImpl(const WebFramesManagerImpl&) = delete;
  WebFramesManagerImpl& operator=(const WebFramesManagerImpl&) = delete;

  // Adds `frame` to the list of web frames. A frame with the same frame ID must
  // not already be registered). Returns `false` and `frame` will be ignored if
  // `frame` is a main frame and a main frame has already been set. If
  // `parent_child_token` is provided for a subframe and frame tree details are
  // enabled, registers it with `frame_tree_details_` before notifying
  // observers.
  bool AddFrame(std::unique_ptr<WebFrame> frame,
                std::optional<std::string> parent_child_token = std::nullopt);
  // Removes the web frame with `frame_id`, if one exists, from the list of
  // associated web frames. If the frame manager does not contain a frame with
  // `frame_id`, operation is a no-op. `removing_all_frames` tells the observers
  // whether the frame is removed together with all the other frames.
  void RemoveFrameWithId(const std::string& frame_id, bool removing_all_frames);
  // Removes all the associated web frames, telling the observers that each
  // frame is removed together with all the other frames.
  void RemoveAllWebFrames();

  // WebFramesManager overrides.
  void AddObserver(Observer* observer) override;
  void RemoveObserver(Observer* observer) override;
  std::set<WebFrame*> GetAllWebFrames() override;
  WebFrame* GetMainWebFrame() override;
  WebFrame* GetFrameWithId(const std::string& frame_id) override;

  // Returns tree details for this manager, or nullptr if disabled.
  WebFramesManagerTreeDetails* GetFrameTreeDetails();

 private:
  // List of pointers to all web frames.
  std::map<std::string, std::unique_ptr<WebFrame>> web_frames_;

  // Frame tree details for managing tree hierarchy and parent-child tokens.
  std::unique_ptr<WebFramesManagerTreeDetails> frame_tree_details_;

  // Reference to the current main web frame.
  raw_ptr<WebFrame> main_web_frame_ = nullptr;
  base::ObserverList<Observer, /*check_empty=*/false> observers_;
  base::WeakPtrFactory<WebFramesManagerImpl> weak_factory_;
};

}  // namespace web

#endif  // IOS_WEB_JS_MESSAGING_WEB_FRAMES_MANAGER_IMPL_H_
