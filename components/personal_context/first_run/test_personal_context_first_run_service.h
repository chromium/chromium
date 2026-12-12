// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_PERSONAL_CONTEXT_FIRST_RUN_TEST_PERSONAL_CONTEXT_FIRST_RUN_SERVICE_H_
#define COMPONENTS_PERSONAL_CONTEXT_FIRST_RUN_TEST_PERSONAL_CONTEXT_FIRST_RUN_SERVICE_H_

#include <optional>

#include "components/personal_context/first_run/personal_context_first_run_service.h"

namespace personal_context {

class TestPersonalContextFirstRunService
    : public PersonalContextFirstRunService {
 public:
  TestPersonalContextFirstRunService();
  TestPersonalContextFirstRunService(
      const TestPersonalContextFirstRunService&) = delete;
  TestPersonalContextFirstRunService& operator=(
      const TestPersonalContextFirstRunService&) = delete;
  ~TestPersonalContextFirstRunService() override;

  // PersonalContextFirstRunService:
  void RecordAmbientAutofillNoticeImpression(uint32_t session_id) override;

  int ambient_autofill_notice_impressions() const {
    return ambient_autofill_notice_impressions_;
  }

 private:
  int ambient_autofill_notice_impressions_ = 0;
  std::optional<uint32_t> last_ambient_autofill_session_id_;
};

}  // namespace personal_context

#endif  // COMPONENTS_PERSONAL_CONTEXT_FIRST_RUN_TEST_PERSONAL_CONTEXT_FIRST_RUN_SERVICE_H_
