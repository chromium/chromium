// Copyright 2023 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_FOUNDATIONS_AUTOFILL_MANAGER_TEST_API_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_FOUNDATIONS_AUTOFILL_MANAGER_TEST_API_H_

#include "base/containers/flat_map.h"
#include "base/containers/to_vector.h"
#include "base/memory/raw_ref.h"
#include "components/autofill/core/browser/foundations/autofill_driver_test_api.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"

namespace autofill {

// Exposes some testing operations for AutofillManager.
class AutofillManagerTestApi {
 public:
  explicit AutofillManagerTestApi(AutofillManager* manager)
      : manager_(*manager) {}

  static AutofillManager::RendererEventPassKey pass_key() { return {}; }

  // Returns the cached FormStructures.
  const std::vector<const FormStructure*> form_structures() const {
    return base::ToVector(
        manager_->form_structures_,
        [](const auto& p) -> const FormStructure* { return p.second.get(); });
  }

  FormStructure* FindCachedFormById(const FormGlobalId& form_id) {
    return manager_->FindCachedFormById(form_id, /*pass_key=*/{});
  }

  const base::ObserverList<AutofillManager::Observer>& observers() {
    return manager_->observers_;
  }

  void OnLoadedServerPredictions(
      std::string response,
      const std::vector<FormSignature>& queried_form_signatures,
      const std::vector<FormData>& forms) {
    OnLoadedServerPredictions(
        AutofillCrowdsourcingManager::QueryResponse{response,
                                                    queried_form_signatures},
        forms);
  }

  void OnLoadedServerPredictions(
      AutofillCrowdsourcingManager::QueryResponse response,
      const std::vector<FormData>& forms) {
    std::vector<FormGlobalId> form_ids =
        base::ToVector(forms, &FormData::global_id);
    manager_->NotifyObservers(
        &AutofillManager::Observer::OnBeforeLoadedServerPredictions, form_ids);
    manager_->OnLoadedServerPredictions(forms, base::TimeTicks(),
                                        std::move(response));
  }

  // TODO(crbug.com/40232021): Rename to OnFieldTypesDeterminedImpl() once
  // AutofillManager::OnFormsParsed() is removed.
  void OnFormsParsed(const std::vector<FormData>& forms) {
    manager_->OnFieldTypesDeterminedImpl(
        base::ToVector(forms, &FormData::global_id),
        FieldTypeSource::kHeuristicsOrAutocomplete,
        /*triggered_by_forms_seen=*/true);
    manager_->OnFormsParsed(forms);
  }

  void QueryServerPredictions(const std::vector<FormData>& forms) {
    manager_->QueryServerPredictions(forms, base::TimeTicks());
  }

  FormStructure* AddSeenFormStructure(
      std::unique_ptr<FormStructure> form_structure) {
    const FormGlobalId id = form_structure->global_id();
    manager_->form_structures_[id] = std::move(form_structure);
    return manager_->form_structures_[id].get();
  }

  void ClearFormStructures() {
    manager_->form_structures_.clear();
    manager_->field_type_metrics_state_.clear();
  }

  void Reset() { manager_->Reset(); }

 private:
  raw_ref<AutofillManager> manager_;
};

inline AutofillManagerTestApi test_api(AutofillManager& manager) {
  return AutofillManagerTestApi(&manager);
}

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_FOUNDATIONS_AUTOFILL_MANAGER_TEST_API_H_
