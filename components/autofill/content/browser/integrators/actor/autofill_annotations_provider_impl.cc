// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/autofill/content/browser/integrators/actor/autofill_annotations_provider_impl.h"

#include "base/containers/map_util.h"
#include "base/functional/function_ref.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "components/autofill/content/browser/content_autofill_driver.h"
#include "components/autofill/core/browser/autofill_field.h"
#include "components/autofill/core/browser/data_manager/personal_data_manager.h"
#include "components/autofill/core/browser/form_types.h"
#include "components/autofill/core/browser/foundations/autofill_client.h"
#include "components/autofill/core/browser/foundations/autofill_manager.h"
#include "components/autofill/core/browser/integrators/actor/field_redaction.h"
#include "components/optimization_guide/content/browser/page_content_proto_util.h"
#include "components/optimization_guide/proto/features/common_quality_data.pb.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"

namespace optimization_guide {

using autofill::AutofillClient;
using autofill::AutofillField;
using autofill::AutofillManager;
using autofill::ContentAutofillDriver;
using autofill::DenseSet;
using autofill::FieldGlobalId;
using autofill::FieldRendererId;
using autofill::FieldType;
using autofill::FieldTypeGroup;
using autofill::FieldTypeSet;
using autofill::FormGlobalId;
using autofill::FormStructure;
using autofill::FormType;
using autofill::LocalFrameToken;
using autofill::PersonalDataManager;
using autofill::ValuablesDataManager;

namespace {

// Key for `base::SupportsUserData` aspects of `SectionMapping`.
const void* const kSectionMappingKey = &kSectionMappingKey;

std::string FormGlobalIdToString(FormGlobalId form_id) {
  return base::StrCat({form_id.frame_token.ToString(), "_",
                       base::NumberToString(form_id.renderer_id.value())});
}

class SectionMapping : public base::SupportsUserData::Data {
 public:
  SectionMapping();
  SectionMapping(const SectionMapping&) = delete;
  SectionMapping& operator=(const SectionMapping&) = delete;
  ~SectionMapping() override;

  static SectionMapping* GetInstance(
      ConvertAIPageContentToProtoSession& session);

  uint32_t GetOrCreateSectionIdentifier(const FormGlobalId& form_id,
                                        const std::string& section);

 private:
  base::flat_map<std::string, uint32_t> autofill_section_numbers_;
};

SectionMapping::SectionMapping() = default;
SectionMapping::~SectionMapping() = default;

// static
SectionMapping* SectionMapping::GetInstance(
    ConvertAIPageContentToProtoSession& session) {
  SectionMapping* mapping =
      static_cast<SectionMapping*>(session.GetUserData(kSectionMappingKey));
  if (!mapping) {
    auto new_mapping = std::make_unique<SectionMapping>();
    mapping = new_mapping.get();
    session.SetUserData(kSectionMappingKey, std::move(new_mapping));
  }
  return mapping;
}

uint32_t SectionMapping::GetOrCreateSectionIdentifier(
    const FormGlobalId& form_id,
    const std::string& section) {
  // Because different forms can have the same section titles, we use
  // (form_id, section) as the key for `section_numbers`.
  const std::string section_id = FormGlobalIdToString(form_id) + section;

  // Find the current section or create a new one.
  return autofill_section_numbers_
      .try_emplace(section_id, autofill_section_numbers_.size())
      .first->second;
}

const FormStructure* GetAutofillForm(
    content::RenderFrameHost& render_frame_host,
    const FieldGlobalId& field_global_id) {
  content::WebContents& web_contents =
      *content::WebContents::FromRenderFrameHost(&render_frame_host);

  // Use the `ContentAutofillDriver` of the main frame because forms are
  // flattened and propagated into the primary main frame `AutofillManager`.
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(
          web_contents.GetPrimaryMainFrame());
  if (!autofill_driver) {
    return nullptr;
  }

  AutofillManager& autofill_manager = autofill_driver->GetAutofillManager();
  return autofill_manager.FindCachedFormById(field_global_id);
}

// Returns the redaction reason for a given Autofill `field_type`.
AutofillFieldRedactionReason GetRedactionReason(FieldType field_type) {
  switch (autofill::GetAgentRedactionCategory(field_type)) {
    case autofill::AgentRedactionCategory::kPaymentCard:
      return AutofillFieldRedactionReason::kShouldRedactForPayments;
    case autofill::AgentRedactionCategory::kOneTimeCode:
      return AutofillFieldRedactionReason::kShouldRedactForOtp;
    case autofill::AgentRedactionCategory::kNone:
    case autofill::AgentRedactionCategory::kPassword:
    case autofill::AgentRedactionCategory::kIban:
    case autofill::AgentRedactionCategory::kIdentityDocument:
      // Password fields are redacted on the renderer side; IBANs and
      // obfuscated AutofillAi identity document numbers are redacted via
      // Blink `sensitive_value_filled_` when filled and do not yet have
      // browser-side APC redaction flags.
      return AutofillFieldRedactionReason::kNoRedactionNeeded;
  }
}

// Returns the AutofillFieldRedactionReason for a set of field types.
// Payment wins over OTP when both feature gates are enabled for the same field
// so mixed predictions resolve deterministically.
AutofillFieldRedactionReason GetRedactionReason(
    const FieldTypeSet& field_types) {
  bool should_redact_for_payments = false;
  bool should_redact_for_otp = false;

  for (const FieldType field_type : field_types) {
    switch (GetRedactionReason(field_type)) {
      case AutofillFieldRedactionReason::kNoRedactionNeeded:
        break;
      case AutofillFieldRedactionReason::kShouldRedactForPayments:
        should_redact_for_payments = true;
        break;
      case AutofillFieldRedactionReason::kShouldRedactForOtp:
        should_redact_for_otp = true;
        break;
    }
  }

  if (should_redact_for_payments &&
      IsAutofillRedactionReasonEnabled(
          AutofillFieldRedactionReason::kShouldRedactForPayments)) {
    return AutofillFieldRedactionReason::kShouldRedactForPayments;
  }
  if (should_redact_for_otp &&
      IsAutofillRedactionReasonEnabled(
          AutofillFieldRedactionReason::kShouldRedactForOtp)) {
    return AutofillFieldRedactionReason::kShouldRedactForOtp;
  }

  return AutofillFieldRedactionReason::kNoRedactionNeeded;
}

std::string CoarseFieldTypeToString(proto::CoarseAutofillFieldType type) {
  switch (type) {
    case proto::COARSE_AUTOFILL_FIELD_TYPE_UNSUPPORTED:
      return "COARSE_AUTOFILL_FIELD_TYPE_UNSUPPORTED";
    case proto::COARSE_AUTOFILL_FIELD_TYPE_ADDRESS:
      return "COARSE_AUTOFILL_FIELD_TYPE_ADDRESS";
    case proto::COARSE_AUTOFILL_FIELD_TYPE_CREDIT_CARD:
      return "COARSE_AUTOFILL_FIELD_TYPE_CREDIT_CARD";
    case proto::COARSE_AUTOFILL_FIELD_TYPE_OTP:
      return "COARSE_AUTOFILL_FIELD_TYPE_OTP";
    default:
      // Covers future extensions to the proto - if you see this logged please
      // add a case above!
      return "Unknown CoarseAutofillFieldType value";
  }
}

}  // namespace

AutofillAnnotationsProviderImpl::~AutofillAnnotationsProviderImpl() = default;

std::optional<AutofillFieldMetadata>
AutofillAnnotationsProviderImpl::GetAutofillFieldData(
    content::RenderFrameHost& render_frame_host,
    int32_t dom_node_id,
    ConvertAIPageContentToProtoSession& session) {
  // Determine `AutofillField` from Autofill.
  FieldGlobalId field_global_id = {
      LocalFrameToken(render_frame_host.GetFrameToken().value()),
      FieldRendererId(dom_node_id)};
  const FormStructure* form =
      GetAutofillForm(render_frame_host, field_global_id);
  if (!form) {
    // This vlog is very spammy, as we are called for every form control that
    // APC encounters.
    VLOG(3) << "GetAutofillFieldData - No form found for DOM node "
            << dom_node_id << " in render frame host for "
            << render_frame_host.GetLastCommittedOrigin();
    return std::nullopt;
  }
  const AutofillField* field = form->GetFieldById(field_global_id);
  if (!field) {
    // This vlog is very spammy, as we are called for every form control that
    // APC encounters.
    VLOG(3) << "GetAutofillFieldData - No field found for DOM node "
            << dom_node_id << " in render frame host for "
            << render_frame_host.GetLastCommittedOrigin();
    return std::nullopt;
  }

  AutofillFieldMetadata metadata;

  metadata.section_id =
      SectionMapping::GetInstance(session)->GetOrCreateSectionIdentifier(
          form->global_id(), field->section().ToString());

  const DenseSet<FormType>& form_types = field->Type().GetFormTypes();
  const FieldTypeSet& field_types = field->Type().GetTypes();

  metadata.coarse_field_type = [&] {
    if (form_types.contains(FormType::kAddressForm)) {
      return proto::COARSE_AUTOFILL_FIELD_TYPE_ADDRESS;
    } else if (form_types.contains(FormType::kCreditCardForm) ||
               form_types.contains(FormType::kStandaloneCvcForm)) {
      return proto::COARSE_AUTOFILL_FIELD_TYPE_CREDIT_CARD;
    } else if (form_types.contains(FormType::kOneTimePasswordForm)) {
      return proto::COARSE_AUTOFILL_FIELD_TYPE_OTP;
    }
    return proto::COARSE_AUTOFILL_FIELD_TYPE_UNSUPPORTED;
  }();

  metadata.redaction_reason = GetRedactionReason(field_types);

  VLOG(2) << "GetAutofillFieldData - DOM node " << dom_node_id << " ("
          << field->name() << ") in " << field->origin()
          << " has form_types: " << form_types
          << ", field_types: " << field_types << ", coarse_field_type: "
          << CoarseFieldTypeToString(metadata.coarse_field_type)
          << ", redaction_reason: " << metadata.redaction_reason;

  return metadata;
}

AutofillAvailability AutofillAnnotationsProviderImpl::GetAutofillAvailability(
    content::RenderFrameHost& render_frame_host) {
  content::WebContents& web_contents =
      *content::WebContents::FromRenderFrameHost(&render_frame_host);
  ContentAutofillDriver* autofill_driver =
      ContentAutofillDriver::GetForRenderFrameHost(
          web_contents.GetPrimaryMainFrame());
  if (!autofill_driver) {
    VLOG(2) << "GetAutofillAvailability - no autofill driver for "
            << render_frame_host.GetLastCommittedOrigin();
    return {};
  }

  AutofillClient& client = autofill_driver->GetAutofillClient();
  if (!client.HasPersonalDataManager()) {
    VLOG(2) << "GetAutofillAvailability - no personal data manager for "
            << render_frame_host.GetLastCommittedOrigin();
    return {};
  }
  const PersonalDataManager& pdm = client.GetPersonalDataManager();

  const bool address_autofill_enabled = client.IsAutofillProfileEnabled();
  const bool has_address_profiles =
      !pdm.address_data_manager().GetProfiles().empty();
  const bool payment_autofill_enabled =
      client.GetPaymentsAutofillClient()->IsAutofillPaymentMethodsEnabled();
  const bool has_credit_cards =
      !pdm.payments_data_manager().GetCreditCards().empty();

  VLOG(2) << "GetAutofillAvailability - url: "
          << render_frame_host.GetLastCommittedOrigin()
          << ", address_autofill_enabled: " << address_autofill_enabled
          << ", has_address_profiles: " << has_address_profiles
          << ", payment_autofill_enabled: " << payment_autofill_enabled
          << ", has_credit_cards: " << has_credit_cards;

  return AutofillAvailability{
      .has_fillable_address = address_autofill_enabled && has_address_profiles,
      .has_fillable_credit_card = payment_autofill_enabled && has_credit_cards,
  };
}

}  // namespace optimization_guide
