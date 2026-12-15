// Copyright 2020 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#import "ios/chrome/browser/webui/ui_bundled/policy/policy_ui_handler.h"

#import <UIKit/UIKit.h>

#import <algorithm>
#import <utility>
#import <vector>

#import "base/barrier_closure.h"
#import "base/functional/bind.h"
#import "base/functional/callback.h"
#import "base/functional/callback_helpers.h"
#import "base/strings/sys_string_conversions.h"
#import "base/time/time.h"
#import "base/values.h"
#import "components/enterprise/browser/controller/browser_dm_token_storage.h"
#import "components/enterprise/browser/controller/chrome_browser_cloud_management_controller.h"
#import "components/enterprise/browser/identifiers/profile_id_service.h"
#import "components/enterprise/browser/reporting/common_pref_names.h"
#import "components/enterprise/browser/reporting/report_scheduler.h"
#import "components/enterprise/browser/reporting/saas_usage/saas_usage_report_scheduler.h"
#import "components/policy/core/browser/policy_conversions.h"
#import "components/policy/core/browser/webui/json_generation.h"
#import "components/policy/core/browser/webui/machine_level_user_cloud_policy_status_provider.h"
#import "components/policy/core/browser/webui/policy_status_provider.h"
#import "components/policy/core/browser/webui/policy_webui_constants.h"
#import "components/policy/core/browser/webui/statistics_collector.h"
#import "components/policy/core/common/cloud/cloud_policy_core.h"
#import "components/policy/core/common/cloud/machine_level_user_cloud_policy_manager.h"
#import "components/policy/core/common/cloud/user_cloud_policy_manager.h"
#import "components/policy/core/common/enterprise_management_status_util.h"
#import "components/policy/core/common/local_test_policy_provider.h"
#import "components/policy/core/common/policy_logger.h"
#import "components/policy/core/common/policy_map.h"
#import "components/policy/core/common/policy_pref_names.h"
#import "components/policy/core/common/policy_types.h"
#import "components/policy/core/common/schema.h"
#import "components/policy/core/common/schema_map.h"
#import "components/policy/policy_constants.h"
#import "components/policy/resources/webui/mojom/policy.mojom-forward.h"
#import "components/prefs/pref_service.h"
#import "components/signin/public/identity_manager/identity_manager.h"
#import "components/strings/grit/components_strings.h"
#import "components/version_info/version_info.h"
#import "ios/chrome/browser/enterprise/identifiers/profile_id_service_factory_ios.h"
#import "ios/chrome/browser/policy/model/browser_management_service.h"
#import "ios/chrome/browser/policy/model/browser_management_service_factory.h"
#import "ios/chrome/browser/policy/model/browser_policy_connector_ios.h"
#import "ios/chrome/browser/policy/model/policy_conversions_client_ios.h"
#import "ios/chrome/browser/policy/model/profile_policy_connector.h"
#import "ios/chrome/browser/policy/model/reporting/cloud_profile_reporting_service_factory_ios.h"
#import "ios/chrome/browser/policy/model/reporting/cloud_profile_reporting_service_ios.h"
#import "ios/chrome/browser/shared/model/application_context/application_context.h"
#import "ios/chrome/browser/shared/model/profile/profile_ios.h"
#import "ios/chrome/browser/shared/ui/util/pasteboard_util.h"
#import "ios/chrome/browser/signin/model/identity_manager_factory.h"
#import "ios/chrome/browser/webui/ui_bundled/policy/policy_ui.h"
#import "ios/chrome/common/channel_info.h"
#import "ios/chrome/grit/ios_branded_strings.h"
#import "ios/chrome/grit/ios_strings.h"
#import "mojo/public/cpp/bindings/callback_helpers.h"
#import "mojo/public/cpp/bindings/pending_receiver.h"
#import "mojo/public/cpp/bindings/pending_remote.h"
#import "ui/base/l10n/l10n_util.h"
#import "ui/base/webui/web_ui_util.h"

PolicyUIHandler::PolicyUIHandler(ProfileIOS* profile)
    : PolicyUIHandler(mojo::NullReceiver(), mojo::NullRemote(), profile) {}

PolicyUIHandler::PolicyUIHandler(
    mojo::PendingReceiver<policy::mojom::PolicyPageHandler> receiver,
    mojo::PendingRemote<policy::mojom::PolicyPageClient> client,
    ProfileIOS* profile)
    : receiver_(this, std::move(receiver)),
      client_(std::move(client)),
      profile_(*profile) {
  GetPolicyService()->AddObserver(policy::POLICY_DOMAIN_CHROME, this);
  profile_->GetPolicyConnector()->GetSchemaRegistry()->AddObserver(this);

  policy::MachineLevelUserCloudPolicyManager* manager =
      GetApplicationContext()
          ->GetBrowserPolicyConnector()
          ->machine_level_user_cloud_policy_manager();
  policy::BrowserDMTokenStorage* dm_token_storage =
      policy::BrowserDMTokenStorage::Get();

  if (manager) {
    machine_status_provider_ =
        std::make_unique<policy::MachineLevelUserCloudPolicyStatusProvider>(
            manager->core(), manager->extension_install_core(),
            GetApplicationContext()->GetLocalState(),
            new policy::MachineLevelUserCloudPolicyContext(
                {dm_token_storage->RetrieveEnrollmentToken(),
                 dm_token_storage->RetrieveClientId(),
                 enterprise_reporting::kLastUploadSucceededTimestamp}));
    machine_status_provider_observation_.Observe(
        machine_status_provider_.get());
  }

  if (!machine_status_provider_) {
    machine_status_provider_ = std::make_unique<policy::PolicyStatusProvider>();
  }

  policy::UserCloudPolicyManager* user_cloud_policy_manager =
      profile_->GetUserCloudPolicyManager();
  signin::IdentityManager* identity_manager =
      IdentityManagerFactory::GetForProfile(&profile_.get());
  if (user_cloud_policy_manager && user_cloud_policy_manager->core() &&
      identity_manager) {
    user_policy_status_provider_ =
        std::make_unique<UserCloudPolicyStatusProvider>(
            this, user_cloud_policy_manager->core(), identity_manager);
  } else {
    user_policy_status_provider_ =
        std::make_unique<policy::PolicyStatusProvider>();
  }
}

PolicyUIHandler::~PolicyUIHandler() {
  GetPolicyService()->RemoveObserver(policy::POLICY_DOMAIN_CHROME, this);
  policy::SchemaRegistry* registry =
      profile_->GetPolicyConnector()->GetSchemaRegistry();
  registry->RemoveObserver(this);
  policy::RecordPolicyUIButtonUsage(reload_policies_count_,
                                    /*export_to_json_count=*/0,
                                    copy_to_json_count_, upload_report_count_);
}

void PolicyUIHandler::AddCommonLocalizedStringsToSource(
    web::WebUIIOSDataSource* source) {
  static constexpr webui::LocalizedString kStrings[] = {
      {"conflict", IDS_POLICY_LABEL_CONFLICT},
      {"superseding", IDS_POLICY_LABEL_SUPERSEDING},
      {"conflictValue", IDS_POLICY_LABEL_CONFLICT_VALUE},
      {"supersededValue", IDS_POLICY_LABEL_SUPERSEDED_VALUE},
      {"headerLevel", IDS_POLICY_HEADER_LEVEL},
      {"headerName", IDS_POLICY_HEADER_NAME},
      {"headerScope", IDS_POLICY_HEADER_SCOPE},
      {"headerSource", IDS_POLICY_HEADER_SOURCE},
      {"headerStatus", IDS_POLICY_HEADER_STATUS},
      {"headerValue", IDS_POLICY_HEADER_VALUE},
      {"warning", IDS_POLICY_HEADER_WARNING},
      {"levelMandatory", IDS_POLICY_LEVEL_MANDATORY},
      {"levelRecommended", IDS_POLICY_LEVEL_RECOMMENDED},
      {"error", IDS_POLICY_LABEL_ERROR},
      {"deprecated", IDS_POLICY_LABEL_DEPRECATED},
      {"future", IDS_POLICY_LABEL_FUTURE},
      {"info", IDS_POLICY_LABEL_INFO},
      {"ignored", IDS_POLICY_LABEL_IGNORED},
      {"notSpecified", IDS_POLICY_NOT_SPECIFIED},
      {"ok", IDS_POLICY_OK},
      {"restartRequired", IDS_POLICY_RESTART_REQUIRED},
      {"scopeDevice", IDS_POLICY_SCOPE_DEVICE},
      {"scopeUser", IDS_POLICY_SCOPE_USER},
      {"title", IDS_POLICY_TITLE},
      {"unknown", IDS_POLICY_UNKNOWN},
      {"unset", IDS_POLICY_UNSET},
      {"value", IDS_POLICY_LABEL_VALUE},
      {"sourceDefault", IDS_POLICY_SOURCE_DEFAULT},
      {"reloadingPolicies", IDS_POLICY_RELOADING_POLICIES},
      {"reloadPoliciesDone", IDS_POLICY_RELOAD_POLICIES_DONE},
      {"reportUploading", IDS_REPORT_UPLOADING},
      {"reportUploaded", IDS_REPORT_UPLOADED},
      {"copyPoliciesDone", IDS_COPY_POLICIES_DONE},
      {"exportPoliciesDone", IDS_EXPORT_POLICIES_JSON_DONE},
      {"sort", IDS_POLICY_TABLE_COLUMN_SORT},
      {"sortAscending", IDS_POLICY_TABLE_COLUMN_SORT_ASCENDING},
      {"sortDescending", IDS_POLICY_TABLE_COLUMN_SORT_DESCENDING},
  };
  source->AddLocalizedStrings(kStrings);
  source->AddLocalizedStrings(policy::kPolicySources);
  source->UseStringsJs();
}

void PolicyUIHandler::RegisterMessages() {
  web_ui()->RegisterMessageCallback(
      "listenPoliciesUpdates",
      base::BindRepeating(&PolicyUIHandler::SendInitialState,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "reloadPolicies",
      base::BindRepeating(&PolicyUIHandler::HandleReloadPolicies,
                          base::Unretained(this)));

  web_ui()->RegisterMessageCallback(
      "getPoliciesJson",
      base::BindRepeating(&PolicyUIHandler::HandleGetPoliciesJson,
                          base::Unretained(this)));

  web_ui()->RegisterMessageCallback(
      "uploadReport", base::BindRepeating(&PolicyUIHandler::HandleUploadReport,
                                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "setLocalTestPolicies",
      base::BindRepeating(&PolicyUIHandler::HandleSetLocalTestPolicies,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getAppliedTestPolicies",
      base::BindRepeating(&PolicyUIHandler::HandleGetAppliedTestPolicies,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "revertLocalTestPolicies",
      base::BindRepeating(&PolicyUIHandler::HandleRevertLocalTestPolicies,
                          base::Unretained(this)));

  web_ui()->RegisterMessageCallback(
      "restartBrowser",
      base::BindRepeating(&PolicyUIHandler::HandleRestartBrowser,
                          base::Unretained(this)));

  web_ui()->RegisterMessageCallback(
      "setUserAffiliation",
      base::BindRepeating(&PolicyUIHandler::HandleSetUserAffiliation,
                          base::Unretained(this)));
  web_ui()->RegisterMessageCallback(
      "getPolicyLogs",
      base::BindRepeating(&PolicyUIHandler::HandleGetPolicyLogs,
                          base::Unretained(this)));
}

void PolicyUIHandler::HandleUploadReport(const base::ListValue& args) {
  DCHECK_EQ(1u, args.size());
  UploadReportImpl(
      base::BindOnce(&PolicyUIHandler::OnReportUploadedWebUiWrapper,
                     weak_factory_.GetWeakPtr(), args[0].Clone()));
}

void PolicyUIHandler::UploadReport(UploadReportCallback callback) {
  UploadReportImpl(
      mojo::WrapCallbackWithDefaultInvokeIfNotRun(std::move(callback)));
}

void PolicyUIHandler::UploadReportImpl(base::OnceClosure on_report_uploaded) {
  upload_report_count_ += 1;

  auto* browser_controller = GetApplicationContext()
                                 ->GetBrowserPolicyConnector()
                                 ->chrome_browser_cloud_management_controller();
  auto* profile_reporting_service = enterprise_reporting::
      CloudProfileReportingServiceFactoryIOS::GetForProfile(&profile_.get());

  // Upload SaaS usage reports.
  auto* browser_saas_scheduler =
      browser_controller ? browser_controller->saas_usage_report_scheduler()
                         : nullptr;
  auto* profile_saas_scheduler =
      profile_reporting_service
          ? profile_reporting_service->saas_usage_report_scheduler()
          : nullptr;

  if (browser_saas_scheduler) {
    browser_saas_scheduler->TriggerReport();
  }
  if (profile_saas_scheduler) {
    profile_saas_scheduler->TriggerReport();
  }

  // Upload browser and profile reports.
  auto* report_scheduler =
      browser_controller ? browser_controller->report_scheduler() : nullptr;
  auto* profile_report_scheduler =
      profile_reporting_service ? profile_reporting_service->report_scheduler()
                                : nullptr;

  int report_count = 0;
  if (report_scheduler) {
    report_count++;
  }
  if (profile_report_scheduler) {
    report_count++;
  }

  base::OnceClosure on_done =
      base::BindOnce(&PolicyUIHandler::OnReportUploaded,
                     weak_factory_.GetWeakPtr(), std::move(on_report_uploaded));

  if (report_count == 0) {
    // Nothing to upload, return immediately.
    std::move(on_done).Run();
    return;
  }

  // Upload 1 or 2 reports depending on which type(s) of reporting are enabled.
  const auto barrier = base::BarrierClosure(report_count, std::move(on_done));
  if (report_scheduler) {
    report_scheduler->UploadReport(barrier);
  }
  if (profile_report_scheduler) {
    profile_report_scheduler->UploadReport(barrier);
  }
}

void PolicyUIHandler::HandleSetLocalTestPolicies(const base::ListValue& args) {
  const std::string& json_policies_string = args[1].GetString();
  SetLocalTestPoliciesImpl(json_policies_string);
  web_ui()->ResolveJavascriptCallback(args[0], true);
}

void PolicyUIHandler::SetLocalTestPolicies(
    const std::string& policies,
    const std::string& profile_separation_policy_response,
    SetLocalTestPoliciesCallback callback) {
  SetLocalTestPoliciesImpl(policies);
  std::move(callback).Run();
}

void PolicyUIHandler::SetLocalTestPoliciesImpl(const std::string& policies) {
  if (!PolicyUI::ShouldLoadTestPage(&profile_.get())) {
    return;
  }

  policy::LocalTestPolicyProvider* local_test_provider =
      static_cast<policy::LocalTestPolicyProvider*>(
          GetApplicationContext()
              ->GetBrowserPolicyConnector()
              ->local_test_policy_provider());

  CHECK(local_test_provider);

  if (local_test_provider->LoadJsonPolicies(policies)) {
    profile_->GetPolicyConnector()->UseLocalTestPolicyProvider();
  }
}

void PolicyUIHandler::HandleRevertLocalTestPolicies(
    const base::ListValue& args) {
  RevertLocalTestPolicies();
}

void PolicyUIHandler::RevertLocalTestPolicies() {
  if (!PolicyUI::ShouldLoadTestPage(&profile_.get())) {
    return;
  }

  profile_->GetPolicyConnector()->RevertUseLocalTestPolicyProvider();
}

void PolicyUIHandler::HandleRestartBrowser(const base::ListValue& args) {
  CHECK_EQ(args.size(), 1u);
  const std::string& policies = args[0].GetString();
  RestartBrowser(policies);
}

void PolicyUIHandler::RestartBrowser(const std::string& policies) {
  if (!PolicyUI::ShouldLoadTestPage(&*profile_)) {
    return;
  }

  // Set policies to preference
  PrefService* prefs = GetApplicationContext()->GetLocalState();
  prefs->SetString(policy::policy_prefs::kLocalTestPoliciesForNextStartup,
                   policies);
}

void PolicyUIHandler::HandleSetUserAffiliation(const base::ListValue& args) {
  CHECK_EQ(args.size(), 2u);
  bool affiliated = args[1].GetBool();
  SetUserAffiliatedImpl(affiliated);
  web_ui()->ResolveJavascriptCallback(args[0], true);
}

void PolicyUIHandler::SetUserAffiliated(bool affiliated,
                                        SetUserAffiliatedCallback callback) {
  SetUserAffiliatedImpl(affiliated);
  std::move(callback).Run();
}

void PolicyUIHandler::SetUserAffiliatedImpl(bool affiliated) {
  auto* local_test_provider = static_cast<policy::LocalTestPolicyProvider*>(
      GetApplicationContext()
          ->GetBrowserPolicyConnector()
          ->local_test_policy_provider());
  local_test_provider->SetUserAffiliated(affiliated);
}

void PolicyUIHandler::HandleGetAppliedTestPolicies(
    const base::ListValue& args) {
  CHECK_EQ(static_cast<int>(args.size()), 1);
  web_ui()->ResolveJavascriptCallback(args[0], GetAppliedTestPoliciesImpl());
}

void PolicyUIHandler::GetAppliedTestPolicies(
    GetAppliedTestPoliciesCallback callback) {
  std::move(callback).Run(GetAppliedTestPoliciesImpl());
}

const std::string& PolicyUIHandler::GetAppliedTestPoliciesImpl() {
  auto* local_test_provider = static_cast<policy::LocalTestPolicyProvider*>(
      GetApplicationContext()
          ->GetBrowserPolicyConnector()
          ->local_test_policy_provider());
  return local_test_provider->GetPolicies();
}

void PolicyUIHandler::HandleGetPolicyLogs(const base::ListValue& args) {
  CHECK_EQ(args.size(), 1u);
  policy::PolicyLogger::GetInstance()->GetAsList(
      base::BindOnce(&PolicyUIHandler::OnGetPolicyLogs,
                     weak_factory_.GetWeakPtr(), args[0].Clone()));
}

void PolicyUIHandler::OnGetPolicyLogs(base::Value callback_id,
                                      base::ListValue logs) {
  web_ui()->ResolveJavascriptCallback(callback_id, logs);
}

void PolicyUIHandler::GetPolicyLogs(GetPolicyLogsCallback callback) {
  policy::PolicyLogger::GetInstance()->GetAsMojoList(std::move(callback));
}

void PolicyUIHandler::OnSchemaRegistryUpdated(bool has_new_schemas) {
  // Update UI when new schema is added.
  if (has_new_schemas) {
    SendPolicies();
    SendSchema();
  }
}

void PolicyUIHandler::OnPolicyUpdated(const policy::PolicyNamespace& ns,
                                      const policy::PolicyMap& previous,
                                      const policy::PolicyMap& current) {
  SendPolicies();
  SendStatus();
}

void PolicyUIHandler::OnPolicyStatusChanged() {
  SendStatus();
}

base::flat_set<std::string> PolicyUIHandler::GetDeviceAffiliationIds() {
  return GetApplicationContext()
      ->GetBrowserPolicyConnector()
      ->GetDeviceAffiliationIds();
}

std::optional<std::string> PolicyUIHandler::GetProfileId() {
  auto* profile_id_service =
      enterprise::ProfileIdServiceFactoryIOS::GetForProfile(&profile_.get());
  return profile_id_service ? profile_id_service->GetProfileId() : std::nullopt;
}

void PolicyUIHandler::OnReportUploaded(base::OnceClosure on_report_uploaded) {
  std::move(on_report_uploaded).Run();
  SendStatus();
}

void PolicyUIHandler::OnReportUploadedWebUiWrapper(base::Value callback_id) {
  web_ui()->ResolveJavascriptCallback(callback_id,
                                      /*response=*/base::Value());
}

base::DictValue PolicyUIHandler::GetPolicyNames() const {
  policy::SchemaRegistry* registry =
      profile_->GetPolicyConnector()->GetSchemaRegistry();
  scoped_refptr<policy::SchemaMap> schema_map = registry->schema_map();

  // Add Chrome policy names.
  base::ListValue chrome_policy_names;
  policy::PolicyNamespace chrome_namespace(policy::POLICY_DOMAIN_CHROME, "");
  const policy::Schema* chrome_schema = schema_map->GetSchema(chrome_namespace);
  for (auto it = chrome_schema->GetPropertiesIterator(); !it.IsAtEnd();
       it.Advance()) {
    chrome_policy_names.Append(base::Value(it.key()));
  }

  base::DictValue chrome_values;
  chrome_values.Set(policy::kNameKey, policy::kChromePoliciesName);
  chrome_values.Set(policy::kPolicyNamesKey, std::move(chrome_policy_names));

  base::DictValue names;
  names.Set(policy::kChromePoliciesId, std::move(chrome_values));

  // Add precedence policy names.
  base::ListValue precedence_policy_names;
  for (auto* policy : policy::metapolicy::kPrecedence) {
    precedence_policy_names.Append(policy);
  }
  base::DictValue precedence_values;
  precedence_values.Set(policy::kNameKey, policy::kPrecedencePoliciesName);
  precedence_values.Set(policy::kPolicyNamesKey,
                        std::move(precedence_policy_names));
  names.Set(policy::kPrecedencePoliciesId, std::move(precedence_values));

  return names;
}

base::flat_map<std::string, policy::mojom::PolicyGroupNamesPtr>
PolicyUIHandler::GetPolicyNamesMojo() const {
  scoped_refptr<policy::SchemaMap> schema_map =
      profile_->GetPolicyConnector()->GetSchemaRegistry()->schema_map();
  std::vector<std::string> chrome_policy_names;
  const policy::Schema* chrome_schema = schema_map->GetSchema(
      policy::PolicyNamespace(policy::POLICY_DOMAIN_CHROME, ""));
  for (auto it = chrome_schema->GetPropertiesIterator(); !it.IsAtEnd();
       it.Advance()) {
    chrome_policy_names.emplace_back(it.key());
  }
  base::flat_map<std::string, policy::mojom::PolicyGroupNamesPtr> names;
  names.emplace(policy::kChromePoliciesId, policy::mojom::PolicyGroupNames::New(
                                               policy::kChromePoliciesName,
                                               std::move(chrome_policy_names)));
  names.emplace(
      policy::kPrecedencePoliciesId,
      policy::mojom::PolicyGroupNames::New(
          policy::kPrecedencePoliciesName,
          std::vector<std::string>(std::begin(policy::metapolicy::kPrecedence),
                                   std::end(policy::metapolicy::kPrecedence))));
  return names;
}

base::DictValue PolicyUIHandler::GetPolicyValues() const {
  base::ListValue policy_ids;
  policy_ids.Append(policy::kChromePoliciesId);
  policy_ids.Append(policy::kPrecedencePoliciesId);

  base::DictValue policy_values =
      policy::PolicyConversions(
          std::make_unique<PolicyConversionsClientIOS>(&profile_.get()))
          .UseChromePolicyConversions()
          .ToValueDict();

  base::DictValue dict;
  dict.Set(policy::kPolicyValuesKey, std::move(policy_values));
  dict.Set(policy::kPolicyIdsKey, std::move(policy_ids));
  return dict;
}

policy::mojom::PolicyGroupsResponsePtr PolicyUIHandler::GetPolicyValuesMojo()
    const {
  return policy::mojom::PolicyGroupsResponse::New(
      std::vector<std::string>{policy::kChromePoliciesId,
                               policy::kPrecedencePoliciesId},
      policy::PolicyConversions(
          std::make_unique<PolicyConversionsClientIOS>(&profile_.get()))
          .UseChromePolicyConversions()
          .ToMojoPolicyGroups());
}

void PolicyUIHandler::SendInitialState(const base::ListValue& args) {
  SendSchema();
  OnRefreshPoliciesDone();
}

void PolicyUIHandler::HandleReloadPolicies(const base::ListValue& args) {
  ReloadPolicies();
}

void PolicyUIHandler::ReloadPolicies() {
  reload_policies_count_ += 1;
  GetPolicyService()->RefreshPolicies(
      base::BindOnce(&PolicyUIHandler::OnRefreshPoliciesDone,
                     weak_factory_.GetWeakPtr()),
      policy::PolicyFetchReason::kUserRequest);
}

void PolicyUIHandler::SendPolicies() {
  if (IsMojoEnabled()) {
    client_->PoliciesUpdated(GetPolicyNamesMojo(), GetPolicyValuesMojo());
  } else {
    base::DictValue names = GetPolicyNames();
    base::DictValue values = GetPolicyValues();
    web_ui()->FireWebUIListener("policies-updated", names, values);
  }
}

void PolicyUIHandler::SendSchema() {
  if (!PolicyUI::ShouldLoadTestPage(&profile_.get())) {
    return;
  }

  if (IsMojoEnabled()) {
    client_->SchemaUpdated(PolicyUI::GetSchemaMojo(&profile_.get()));
  } else {
    web_ui()->FireWebUIListener("schema-updated",
                                PolicyUI::GetSchema(&profile_.get()));
  }
}

base::DictValue PolicyUIHandler::GetStatusValue() const {
  base::DictValue machine_status = machine_status_provider_->GetStatus();
  // Given that it's usual for users to bring their own devices and the fact
  // that device names could expose personal information. We do not show
  // this field in Device Policy Box
  machine_status.Remove(policy::kMachineKey);

  base::DictValue status;
  status.Set("machine", std::move(machine_status));
  status.Set("user", user_policy_status_provider_->GetStatus());

  return status;
}

base::flat_map<std::string, policy::mojom::StatusPtr>
PolicyUIHandler::GetStatus() {
  base::flat_map<std::string, policy::mojom::StatusPtr> result;
  CHECK(machine_status_provider_);
  if (auto machine_status = machine_status_provider_->GetStatusMojo()) {
    machine_status->machine.reset();
    result.emplace("machine", std::move(machine_status));
  }

  CHECK(user_policy_status_provider_);
  if (auto user_status = user_policy_status_provider_->GetStatusMojo()) {
    result.emplace("user", std::move(user_status));
  }
  return result;
}

void PolicyUIHandler::SendStatus() {
  if (IsMojoEnabled()) {
    client_->StatusUpdated(GetStatus());
  } else {
    web_ui()->FireWebUIListener("status-updated", GetStatusValue());
  }
}

void PolicyUIHandler::OnRefreshPoliciesDone() {
  SendPolicies();
  SendStatus();
}

policy::PolicyService* PolicyUIHandler::GetPolicyService() const {
  return profile_->GetPolicyConnector()->GetPolicyService();
}

void PolicyUIHandler::GetDebugString(GetDebugStringCallback callback) {
  std::move(callback).Run("Migrating chrome://policy to mojo (on iOS)!");
}

std::string PolicyUIHandler::GetPoliciesJsonImpl() {
  copy_to_json_count_ += 1;
  base::DictValue policy_values =
      policy::PolicyConversions(
          std::make_unique<PolicyConversionsClientIOS>(&profile_.get()))
          .ToValueDict();
  base::DictValue status = GetStatusValue();
  status.Set(policy::kManagementServiceKey,
             policy::GetManagementServiceStatus(
                 policy::BrowserManagementServiceFactory::GetForPlatform(),
                 policy::BrowserManagementServiceFactory::GetForProfile(
                     &profile_.get()),
                 GetPolicyService()));

  return policy::GenerateJson(
      std::move(policy_values), std::move(status),
      policy::JsonGenerationParams()
          .with_application_name(l10n_util::GetStringUTF8(IDS_IOS_PRODUCT_NAME))
          .with_channel_name(std::string(GetChannelString(GetChannel())))
          .with_processor_variation(l10n_util::GetStringUTF8(
              sizeof(void*) == 8 ? IDS_VERSION_UI_64BIT : IDS_VERSION_UI_32BIT))
          .with_os_name(std::string(version_info::GetOSType())));
}

void PolicyUIHandler::GetPoliciesJson(policy::mojom::GetPoliciesReason reason,
                                      GetPoliciesJsonCallback callback) {
  // On iOS policy export is not supported so this must have been used for
  // copying.
  CHECK_EQ(reason, policy::mojom::GetPoliciesReason::kCopy);
  std::move(callback).Run(GetPoliciesJsonImpl());
}

void PolicyUIHandler::HandleGetPoliciesJson(const base::ListValue& args) {
  web_ui()->ResolveJavascriptCallback(args[0], GetPoliciesJsonImpl());
}
