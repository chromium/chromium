// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_VIZ_SERVICE_INPUT_MOCK_INPUT_MANAGER_H_
#define COMPONENTS_VIZ_SERVICE_INPUT_MOCK_INPUT_MANAGER_H_

#include "components/viz/service/input/input_manager.h"
#include "components/viz/service/input/render_input_router_support_base.h"

namespace viz {

class FrameSinkManagerImpl;

class MockInputManager : public InputManager {
 public:
  using InputManager::frame_sink_metadata_map_;
  using InputManager::rir_map_;

  explicit MockInputManager(FrameSinkManagerImpl* frame_sink_manager);

  MockInputManager(const MockInputManager&) = delete;
  MockInputManager& operator=(const MockInputManager&) = delete;

  ~MockInputManager() override;

  // Checks if a RenderInputRouter exists for |frame_sink_id|.
  bool RIRExistsForFrameSinkId(const FrameSinkId& frame_sink_id);
  int GetRenderInputRouterMapSize() { return rir_map_.size(); }

  RenderInputRouterSupportBase* GetSupportForFrameSink(const FrameSinkId& id);

  input::RenderInputRouter* GetRenderInputRouterForId(const FrameSinkId& id);

  int GetInputEventRouterMapSize() { return rwhier_map_.size(); }

  input::RenderWidgetHostInputEventRouter* GetInputEventRouter(
      const base::UnguessableToken& grouping_id) {
    auto it = rwhier_map_.find(grouping_id);
    return it == rwhier_map_.end() ? nullptr : it->second.get();
  }

#if BUILDFLAG(IS_ANDROID)
  AndroidStateTransferHandler& GetAndroidStateTransferHandler() {
    return android_state_transfer_handler_;
  }
#endif
};

}  // namespace viz

#endif  // COMPONENTS_VIZ_SERVICE_INPUT_MOCK_INPUT_MANAGER_H_
