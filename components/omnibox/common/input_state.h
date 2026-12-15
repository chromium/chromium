// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OMNIBOX_COMMON_INPUT_STATE_H_
#define COMPONENTS_OMNIBOX_COMMON_INPUT_STATE_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/input_type_config.pb.h"
#include "third_party/omnibox_proto/model_config.pb.h"
#include "third_party/omnibox_proto/model_mode.pb.h"
#include "third_party/omnibox_proto/section_config.pb.h"
#include "third_party/omnibox_proto/tool_config.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"

namespace omnibox {

class SearchboxConfig;

inline constexpr int kDefaultMaxTotalInputs = 10;

using ToolKey = int32_t;
using ModelKey = int32_t;
inline constexpr ToolKey kUnspecifiedToolKey = ToolMode::TOOL_MODE_UNSPECIFIED;
inline constexpr ModelKey kUnspecifiedModelKey =
    ModelMode::MODEL_MODE_UNSPECIFIED;

// Represents a valid searchbox inputs state.
// LINT.IfChange(InputState)
struct InputState {
  InputState();
  InputState(const InputState&);
  InputState& operator=(const InputState&);
  ~InputState();

  size_t EstimateMemoryUsage() const;

  // Helper method to derive the default model from the allowed list.
  ModelKey GetDefaultModel() const;

  // The set of allowed tools, models, and input types.
  std::vector<ToolKey> allowed_tools;
  std::vector<ModelKey> allowed_models;
  std::vector<InputType> allowed_input_types;
  // The currently active tool and model.
  ToolKey active_tool = kUnspecifiedToolKey;
  ModelKey active_model = kUnspecifiedModelKey;
  // The set of currently disabled tools, models, and input types.
  std::vector<ToolKey> disabled_tools;
  std::vector<ModelKey> disabled_models;
  std::vector<InputType> disabled_input_types;
  // Configs containing the header, chip label, and hint text.
  std::vector<ToolConfig> tool_configs;
  std::vector<ModelConfig> model_configs;
  std::vector<InputTypeConfig> input_type_configs;
  std::optional<SectionConfig> tools_section_config;
  std::optional<SectionConfig> model_section_config;
  // The max number of inputs of a given type.
  std::map<InputType, int> max_inputs_by_type;
  int max_total_inputs = 0;
  std::string hint_text;

  // Returns whether both `TOOL_MODE_IMAGE_GEN` and `INPUT_TYPE_LENS_IMAGE` are
  // active. Needed for suggest requests with `TOOL_MODE_IMAGE_GEN_UPLOAD`.
  bool image_gen_upload_active = false;
  bool is_canvas_query_submitted = false;
  // Whether a query submitted in the current state will fulfill in AI Mode
  // (true) or standard Search Results Page (false).
  bool will_fulfill_in_aim = true;
};
// LINT.ThenChange(//components/omnibox/composebox/composebox_query.mojom:InputState)

// Sets the `*_key` fields in `config` that are 0 or empty from the deprecated
// enum fields they replace, since configs from before the server populated the
// keys (e.g. cached responses) only have the enums.
// TODO(crbug.com/584321720): Remove once the server clears the deprecated
// fields for Chrome and tests set the keys.
void FillMissingKeys(SearchboxConfig& config);

}  // namespace omnibox

#endif  // COMPONENTS_OMNIBOX_COMMON_INPUT_STATE_H_
