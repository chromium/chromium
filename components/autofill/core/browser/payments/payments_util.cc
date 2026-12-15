// Copyright 2018 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/core/browser/payments/payments_util.h"

#include <stdint.h>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include "base/check.h"
#include "base/check_op.h"
#include "base/feature_list.h"
#include "base/strings/string_number_conversions.h"
#include "components/autofill/core/browser/data_manager/payments/payments_data_manager.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/data_model/payments/credit_card.h"
#include "components/autofill/core/browser/filling/filling_product.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/browser_autofill_manager.h"
#include "components/autofill/core/browser/payments/payments_customer_data.h"
#include "components/autofill/core/common/autofill_payments_features.h"
#include "components/autofill/core/common/credit_card_number_validation.h"
#include "url/origin.h"

namespace autofill::payments {

namespace {
constexpr int kCustomerHasNoBillingCustomerNumber = 0;
}

int64_t GetBillingCustomerId(const PaymentsDataManager& payments_data_manager) {
  // Get billing customer ID from the synced PaymentsCustomerData.
  const PaymentsCustomerData* const customer_data =
      payments_data_manager.GetPaymentsCustomerData();
  if (customer_data && !customer_data->customer_id.empty()) {
    int64_t billing_customer_id = 0;
    if (base::StringToInt64(customer_data->customer_id, &billing_customer_id)) {
      return billing_customer_id;
    }
  }
  return kCustomerHasNoBillingCustomerNumber;
}

std::optional<url::Origin> GetPrimaryMainFrameOriginForUnmask(
    const AutofillClient& client) {
  url::Origin origin =
      base::FeatureList::IsEnabled(
          features::kAutofillUsePrimaryMainFrameOriginForUnmask)
          ? client.GetLastCommittedPrimaryMainFrameOrigin()
          : url::Origin::Create(client.GetLastCommittedPrimaryMainFrameURL());
  if (origin.opaque()) {
    return std::nullopt;
  }
  return origin;
}

bool HasGooglePaymentsAccount(
    const PaymentsDataManager& payments_data_manager) {
  return GetBillingCustomerId(payments_data_manager) !=
         kCustomerHasNoBillingCustomerNumber;
}

bool IsCreditCardNumberSupported(
    const std::u16string& card_number,
    const std::vector<std::pair<int, int>>& supported_card_bin_ranges) {
  std::u16string stripped_number =
      StripSeparatorsAndNormalizeDigits(card_number);
  return std::ranges::any_of(supported_card_bin_ranges, [&](const auto& p) {
    auto& [bin_low, bin_high] = p;
    unsigned long range_num_of_digits = base::NumberToString(bin_low).size();
    DCHECK_EQ(range_num_of_digits, base::NumberToString(bin_high).size());
    // The first n digits of credit card number, where n is the number of
    // digits in range's starting/ending number.
    int first_digits_start, first_digits_end;
    base::StringToInt(stripped_number.substr(0, range_num_of_digits),
                      &first_digits_start);
    base::StringToInt(stripped_number.substr(0, range_num_of_digits),
                      &first_digits_end);
    return first_digits_start >= bin_low && first_digits_end <= bin_high;
  });
}

void FillOrPreviewCard(mojom::ActionPersistence action_persistence,
                       SuggestionType suggestion_type,
                       const Suggestion::Payload& payload,
                       BrowserAutofillManager& manager,
                       const FormGlobalId& form_id,
                       const FieldGlobalId& field_id,
                       AutofillTriggerSource trigger_source,
                       bool require_user_confirmation) {
  CHECK(std::holds_alternative<Suggestion::Guid>(payload));
  CHECK(action_persistence == mojom::ActionPersistence::kFill ||
        action_persistence == mojom::ActionPersistence::kPreview);

  const CreditCard* credit_card =
      manager.client()
          .GetPersonalDataManager()
          .payments_data_manager()
          .GetCreditCardByGUID(std::get<Suggestion::Guid>(payload).value());
  if (!credit_card) {
    return;
  }

  const CreditCard* card_to_fill = credit_card;
  std::optional<CreditCard> virtual_card;
  if (action_persistence == mojom::ActionPersistence::kFill &&
      suggestion_type == SuggestionType::kVirtualCreditCardEntry) {
    virtual_card = CreditCard::CreateVirtualCard(*credit_card);
    card_to_fill = &*virtual_card;
  }

  manager.FillOrPreviewForm(action_persistence, form_id, field_id,
                            FillingProduct::kCreditCard, card_to_fill,
                            trigger_source, require_user_confirmation,
                            /*blocked_fields=*/{});
}

}  // namespace autofill::payments
