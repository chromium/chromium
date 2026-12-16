// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/skills/skills_functional_browsertest.h"

namespace skills {
namespace {
base::expected<std::string, std::string> GetStringValue(
    const base::DictValue& dict,
    std::string_view key,
    std::string_view error_context) {
  const std::string* value = dict.FindString(key);
  if (!value) {
    return base::unexpected("Missing '" + std::string(key) + "' field in " +
                            std::string(error_context) + ".");
  }
  return base::ok(*value);
}

base::expected<int, std::string> GetIntValue(const base::DictValue& dict,
                                             std::string_view key,
                                             std::string_view error_context) {
  std::optional<int> value = dict.FindInt(key);
  if (!value) {
    return base::unexpected("Missing '" + std::string(key) + "' field in " +
                            std::string(error_context) + ".");
  }
  return base::ok(*value);
}
}  // namespace

base::expected<glic::mojom::SkillPtr, std::string> ToMojoSkill(
    const base::Value& value) {
  if (!value.is_dict()) {
    return base::unexpected("Skill value is not a dictionary.");
  }

  const base::DictValue* preview_dict = value.GetDict().FindDict("preview");
  if (!preview_dict) {
    return base::unexpected("Missing 'preview' field in Skill base::Value.");
  }

  auto preview = glic::mojom::SkillPreview::New();

  ASSIGN_OR_RETURN(preview->id,
                   GetStringValue(*preview_dict, "id", "SkillPreview"));
  ASSIGN_OR_RETURN(preview->name,
                   GetStringValue(*preview_dict, "name", "SkillPreview"));
  ASSIGN_OR_RETURN(preview->icon,
                   GetStringValue(*preview_dict, "icon", "SkillPreview"));
  const std::string* description = preview_dict->FindString("description");
  preview->description = description ? *description : "";

  ASSIGN_OR_RETURN(int source,
                   GetIntValue(*preview_dict, "source", "SkillPreview"));
  preview->source = static_cast<glic::mojom::SkillSource>(source);

  auto skill = glic::mojom::Skill::New();
  skill->preview = std::move(preview);

  ASSIGN_OR_RETURN(skill->prompt, GetStringValue(value.GetDict(), "prompt",
                                                 "Skill base::Value"));

  // sourceSkillId is optional.
  const std::string* source_skill_id =
      value.GetDict().FindString("sourceSkillId");
  if (source_skill_id) {
    skill->source_skill_id = *source_skill_id;
  }

  return base::ok(std::move(skill));
}

}  // namespace skills
