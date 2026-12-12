// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "ui/base/accelerators/accelerator_manager.h"

#include <algorithm>
#include <iterator>
#include <ostream>

#include "base/check.h"
#include "base/logging.h"
#include "build/build_config.h"

#if BUILDFLAG(IS_CHROMEOS)
#include "ui/base/ui_base_features.h"
#endif

namespace ui {

AcceleratorManager::AcceleratorManager() = default;

AcceleratorManager::~AcceleratorManager() = default;

void AcceleratorManager::Register(
    const std::vector<ui::Accelerator>& accelerators,
    HandlerPriority priority,
    AcceleratorTarget* target) {
  CHECK(target, base::NotFatalUntil::M163);

  for (const ui::Accelerator& accelerator : accelerators) {
    accelerators_.GetOrInsertDefault(accelerator)
        .RegisterWithPriority(target, priority);
  }
}

void AcceleratorManager::Unregister(const Accelerator& accelerator,
                                    AcceleratorTarget* target) {
  CHECK(target, base::NotFatalUntil::M163);
  AcceleratorTargetInfo* target_info = accelerators_.Find(accelerator);
  if (!target_info) {
    DLOG(WARNING) << "Unregistering non-existing accelerator";
    return;
  }

  const bool was_registered = target_info->Unregister(target);
  if (!was_registered) {
    DLOG(WARNING) << "Unregistering accelerator for wrong target";
    return;
  }

  // If the last target for the accelerator is removed, then erase the
  // entry from the map.
  if (!target_info->HasTargets())
    accelerators_.Erase(accelerator);
}

void AcceleratorManager::UnregisterAll(AcceleratorTarget* target) {
  for (auto map_iter = accelerators_.begin();
       map_iter != accelerators_.end();) {
    AcceleratorTargetInfo& target_info = map_iter->second;

    // Unregister the target and remove the entry if it was the last target.
    const bool was_registered = target_info.Unregister(target);
    if (was_registered && !target_info.HasTargets()) {
      Accelerator key_to_remove = map_iter->first;
      ++map_iter;
      accelerators_.Erase(key_to_remove);
      continue;
    }

    CHECK(target_info.HasTargets(), base::NotFatalUntil::M163);
    ++map_iter;
  }
}

#if DCHECK_IS_ON()
size_t AcceleratorManager::GetAcceleratorCountForTarget(
    AcceleratorTarget* target) const {
  size_t count = 0;
  for (const auto& [accelerator, target_info] : accelerators_) {
    if (target_info.Contains(target)) {
      ++count;
    }
  }
  return count;
}
#endif

bool AcceleratorManager::IsRegistered(const Accelerator& accelerator) const {
  const AcceleratorTargetInfo* target_info = accelerators_.Find(accelerator);

  // If the accelerator is in the map, the target list should not be empty.
  CHECK(!target_info || target_info->HasTargets(), base::NotFatalUntil::M163);
  return target_info != nullptr;
}

bool AcceleratorManager::Process(
    const Accelerator& accelerator,
    std::optional<HandlerPriority> priority_filter) {
  const AcceleratorTargetInfo* target_info = accelerators_.Find(accelerator);
  if (!target_info)
    return false;

  // If the accelerator is in the map, the target list should not be empty.
  CHECK(target_info->HasTargets(), base::NotFatalUntil::M163);

  // We have to copy the target list here, because processing the accelerator
  // event handler may modify the list.
  AcceleratorTargetInfo target_info_copy(*target_info);
  return target_info_copy.TryProcess(accelerator, priority_filter);
}

bool AcceleratorManager::HasPriorityHandler(
    const Accelerator& accelerator) const {
  const AcceleratorTargetInfo* target_info = accelerators_.Find(accelerator);
  return target_info && target_info->HasPriorityHandler();
}

#if BUILDFLAG(IS_CHROMEOS)
void AcceleratorManager::SetUsePositionalLookup(bool use_positional_lookup) {
  CHECK(::features::IsImprovedKeyboardShortcutsEnabled(),
        base::NotFatalUntil::M163);
  accelerators_.set_use_positional_lookup(use_positional_lookup);
}
#endif  // BUILDFLAG(IS_CHROMEOS)

AcceleratorManager::AcceleratorTargetInfo::AcceleratorTargetInfo() = default;

AcceleratorManager::AcceleratorTargetInfo::AcceleratorTargetInfo(
    const AcceleratorManager::AcceleratorTargetInfo& other) = default;

AcceleratorManager::AcceleratorTargetInfo&
AcceleratorManager::AcceleratorTargetInfo::operator=(
    const AcceleratorManager::AcceleratorTargetInfo& other) = default;

AcceleratorManager::AcceleratorTargetInfo::~AcceleratorTargetInfo() = default;

void AcceleratorManager::AcceleratorTargetInfo::RegisterWithPriority(
    AcceleratorTarget* target,
    HandlerPriority priority) {
  DCHECK(!Contains(target)) << "Registering the same target multiple times";

  // All priority accelerators go to the front of the line.
  if (priority == kHighPriority) {
    DCHECK(!has_priority_handler_)
        << "Only one high-priority handler can be registered";
    targets_.push_front(target);
    // Mark that we have a priority accelerator at the front.
    has_priority_handler_ = true;
  } else {
    // We are registering a normal priority handler. If no priority
    // accelerator handler has been registered before us, just add the new
    // handler to the front. Otherwise, register it after the first (only)
    // priority handler.
    if (has_priority_handler_) {
      CHECK(!targets_.empty(), base::NotFatalUntil::M163);
      targets_.insert(++targets_.begin(), target);
    } else {
      targets_.push_front(target);
    }
  }

  // Post condition. Ensure there's at least one target.
  CHECK(!targets_.empty(), base::NotFatalUntil::M163);
}

bool AcceleratorManager::AcceleratorTargetInfo::Unregister(
    AcceleratorTarget* target) {
  CHECK(!targets_.empty(), base::NotFatalUntil::M163);

  // Only one priority handler is allowed, so if we remove the first element we
  // no longer have a priority target.
  if (targets_.front() == target)
    has_priority_handler_ = false;

  // Attempt to remove the target and return true if it was present.
  auto iter = std::find(targets_.begin(), targets_.end(), target);
  if (iter != targets_.end()) {
    targets_.erase(iter);
    return true;
  }
  return false;
}

bool AcceleratorManager::AcceleratorTargetInfo::TryProcess(
    const Accelerator& accelerator,
    std::optional<HandlerPriority> priority_filter) {
  CHECK(!targets_.empty(), base::NotFatalUntil::M163);

  if (priority_filter == kHighPriority) {
    return HasPriorityHandler() &&
           targets_.front()->AcceleratorPressed(accelerator);
  }

  const auto begin =
      (priority_filter == kNormalPriority && has_priority_handler_)
          ? std::next(targets_.begin())
          : targets_.begin();
  for (auto iter = begin; iter != targets_.end(); ++iter) {
    AcceleratorTarget* target = *iter;
    if (target->CanHandleAccelerators() &&
        target->AcceleratorPressed(accelerator)) {
      return true;
    }
  }

  return false;
}

bool AcceleratorManager::AcceleratorTargetInfo::HasPriorityHandler() const {
  CHECK(!targets_.empty(), base::NotFatalUntil::M163);
  return has_priority_handler_ && targets_.front()->CanHandleAccelerators();
}

bool AcceleratorManager::AcceleratorTargetInfo::Contains(
    AcceleratorTarget* target) const {
  CHECK(target, base::NotFatalUntil::M163);
  return std::ranges::contains(targets_, target);
}

}  // namespace ui
