// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/on_device_translation/translation_manager_impl.h"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string_view>

#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/i18n/language_tag.h"
#include "base/i18n/tag_converters.h"
#include "base/metrics/histogram_functions.h"
#include "base/numerics/safe_conversions.h"
#include "base/trace_event/trace_event.h"
#include "base/types/expected.h"
#include "build/build_config.h"
#include "chrome/browser/on_device_translation/service_controller_manager_factory.h"
#include "components/component_updater/component_updater_service.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/crx_file/id_util.h"
#include "components/on_device_translation/component_manager.h"
#include "components/on_device_translation/constants.h"
#include "components/on_device_translation/features.h"
#include "components/on_device_translation/installer.h"
#include "components/on_device_translation/metrics.h"
#include "components/on_device_translation/public/language_pack.h"
#include "components/on_device_translation/public/pref_names.h"
#include "components/on_device_translation/service_controller.h"
#include "components/on_device_translation/service_controller_manager.h"
#include "components/on_device_translation/translation_manager_util.h"
#include "components/on_device_translation/translator.h"
#include "components/permissions/permissions_client.h"
#include "mojo/public/cpp/bindings/pending_remote.h"
#include "mojo/public/cpp/bindings/remote_set.h"
#include "mojo/public/cpp/bindings/self_owned_receiver.h"
#include "services/on_device_model/public/mojom/download_observer.mojom.h"
#include "third_party/blink/public/common/features.h"
#include "third_party/blink/public/common/features_generated.h"
#include "third_party/blink/public/mojom/on_device_translation/translation_manager.mojom-shared.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/gurl.h"

namespace on_device_translation {

namespace {

const void* kTranslationManagerUserDataKey = &kTranslationManagerUserDataKey;

using blink::mojom::CanCreateTranslatorResult;
using blink::mojom::CreateTranslatorError;
using blink::mojom::CreateTranslatorResult;
using blink::mojom::TranslationManagerCreateTranslatorClient;
using blink::mojom::TranslatorLanguageCode;
using blink::mojom::TranslatorLanguageCodePtr;
using content::BrowserContext;
using content::RenderProcessHost;

blink::mojom::CanCreateTranslatorResult GetBlinkCanCreateTranslatorResult(
    OnDeviceTranslationController::CanTranslateResult result) {
  switch (result) {
    case OnDeviceTranslationController::CanTranslateResult::kReadily:
      return blink::mojom::CanCreateTranslatorResult::kReadily;
    case OnDeviceTranslationController::CanTranslateResult::
        kAfterDownloadLibraryNotReady:
      return blink::mojom::CanCreateTranslatorResult::
          kAfterDownloadLibraryNotReady;
    case OnDeviceTranslationController::CanTranslateResult::
        kAfterDownloadLibraryAndLanguagePackNotReady:
      return blink::mojom::CanCreateTranslatorResult::
          kAfterDownloadLibraryAndLanguagePackNotReady;
    case OnDeviceTranslationController::CanTranslateResult::
        kAfterDownloadLanguagePackNotReady:
      return blink::mojom::CanCreateTranslatorResult::
          kAfterDownloadLanguagePackNotReady;
    case OnDeviceTranslationController::CanTranslateResult::
        kNoNotSupportedLanguage:
      return blink::mojom::CanCreateTranslatorResult::kNoNotSupportedLanguage;
    case OnDeviceTranslationController::CanTranslateResult::
        kNoExceedsServiceCountLimitation:
      return blink::mojom::CanCreateTranslatorResult::
          kNoExceedsServiceCountLimitation;
    case OnDeviceTranslationController::CanTranslateResult::kNoServiceCrashed:
      return blink::mojom::CanCreateTranslatorResult::kNoServiceCrashed;
    case OnDeviceTranslationController::CanTranslateResult::
        kNoUnsupportedDevice:
      return blink::mojom::CanCreateTranslatorResult::kNoUnsupportedDevice;
    case OnDeviceTranslationController::CanTranslateResult::
        kNoNotEnoughDiskSpace:
      return blink::mojom::CanCreateTranslatorResult::kNoNotEnoughDiskSpace;
    case OnDeviceTranslationController::CanTranslateResult::kNoDataSaverEnabled:
      return blink::mojom::CanCreateTranslatorResult::kNoDataSaverEnabled;
    case OnDeviceTranslationController::CanTranslateResult::
        kNoMeteredConnectionBlocked:
      return blink::mojom::CanCreateTranslatorResult::
          kNoMeteredConnectionBlocked;
  }
}

blink::mojom::CanCreateTranslatorResult GetBlinkResultForEligibilityError(
    InstallError error) {
  switch (error) {
    case InstallError::kNotEnoughDiskSpace:
      return blink::mojom::CanCreateTranslatorResult::kNoNotEnoughDiskSpace;
    case InstallError::kDataSaverEnabled:
      return blink::mojom::CanCreateTranslatorResult::kNoDataSaverEnabled;
    case InstallError::kMeteredConnectionBlocked:
      return blink::mojom::CanCreateTranslatorResult::
          kNoMeteredConnectionBlocked;
    case InstallError::kFailed:
    case InstallError::kOffline:
      // `CheckDownloadEligibility()` only reports download-policy blockers.
      NOTREACHED();
  }
}

CreateTranslatorError GetBlinkCreateTranslatorErrorForEligibilityError(
    InstallError error) {
  switch (error) {
    case InstallError::kNotEnoughDiskSpace:
      return CreateTranslatorError::kNotEnoughDiskSpace;
    case InstallError::kDataSaverEnabled:
      return CreateTranslatorError::kDataSaverEnabled;
    case InstallError::kMeteredConnectionBlocked:
      return CreateTranslatorError::kMeteredConnectionBlocked;
    case InstallError::kFailed:
    case InstallError::kOffline:
      // `CheckDownloadEligibility()` only reports download-policy blockers.
      NOTREACHED();
  }
}

void RunTranslationAvailableCallbackWithMasking(
    bool mask_readily_result,
    TranslationManagerImpl::TranslationAvailableCallback callback,
    OnDeviceTranslationController::CanTranslateResult result) {
  blink::mojom::CanCreateTranslatorResult blink_result =
      GetBlinkCanCreateTranslatorResult(result);
  if (mask_readily_result &&
      (result == OnDeviceTranslationController::CanTranslateResult::kReadily ||
       result == OnDeviceTranslationController::CanTranslateResult::
                     kAfterDownloadLibraryNotReady)) {
    if (result == OnDeviceTranslationController::CanTranslateResult::kReadily) {
      blink_result =
          CanCreateTranslatorResult::kAfterDownloadTranslatorCreationRequired;
    }
    // Check language-pack download eligibility so uninitialized origins cannot
    // distinguish installed packs from missing packs when downloads are
    // blocked.
    if (auto* installer = OnDeviceTranslationInstaller::GetInstance()) {
      installer->CheckDownloadEligibility(
          /*needs_library=*/false, /*needs_language_packs=*/true,
          base::BindOnce(
              [](blink::mojom::CanCreateTranslatorResult fallback_result,
                 TranslationManagerImpl::TranslationAvailableCallback callback,
                 std::optional<InstallError> error) {
                std::move(callback).Run(
                    error.has_value()
                        ? GetBlinkResultForEligibilityError(*error)
                        : fallback_result);
              },
              blink_result, std::move(callback)));
      return;
    }
  }
  std::move(callback).Run(blink_result);
}

}  // namespace

TranslationManagerImpl* TranslationManagerImpl::translation_manager_for_test_ =
    nullptr;

TranslationManagerImpl::TranslationManagerImpl(
    base::PassKey<TranslationManagerImpl>,
    RenderProcessHost* process_host,
    BrowserContext* browser_context,
    const url::Origin& origin,
    component_updater::ComponentUpdateService* component_update_service)
    : TranslationManagerImpl(process_host,
                             browser_context,
                             origin,
                             component_update_service) {}

TranslationManagerImpl::TranslationManagerImpl(
    RenderProcessHost* process_host,
    BrowserContext* browser_context,
    const url::Origin& origin,
    component_updater::ComponentUpdateService* component_update_service)
    : process_host_(process_host),
      browser_context_(browser_context->GetWeakPtr()),
      origin_(origin) {
  CHECK(component_update_service);
  component_update_service_ = component_update_service;
}

TranslationManagerImpl::~TranslationManagerImpl() = default;

// static
base::AutoReset<TranslationManagerImpl*> TranslationManagerImpl::SetForTesting(
    TranslationManagerImpl* manager) {
  return base::AutoReset<TranslationManagerImpl*>(
      &translation_manager_for_test_, manager);
}

// static
bool TranslationManagerImpl::IsBindingAllowed(bool requires_explicit_enable) {
  if (!requires_explicit_enable) {
    return true;
  }
  // Mirrors `copied_from_base_feature_if: "overridden"` of the TranslationAPI
  // entry in
  // third_party/blink/renderer/platform/runtime_enabled_features.json5. Blink
  // checks `GetStateIfOverridden()` (not `IsFeatureOverridden()`), so a field
  // trial group with `OVERRIDE_USE_DEFAULT` leaves the API off even though the
  // base feature defaults to enabled.
  return base::FeatureList::GetStateIfOverridden(
             blink::features::kTranslationAPI)
      .value_or(false);
}

// static
void TranslationManagerImpl::Bind(
    RenderProcessHost* process_host,
    BrowserContext* browser_context,
    base::SupportsUserData* context_user_data,
    const url::Origin& origin,
    component_updater::ComponentUpdateService* component_update_service,
    mojo::PendingReceiver<blink::mojom::TranslationManager> receiver) {
  // TODO(crbug.com/364795294): Remove this check in the same CL that enables
  // `TranslationAPI` by default on Android in
  // `runtime_enabled_features.json5`.
  if (!IsBindingAllowed(/*requires_explicit_enable=*/BUILDFLAG(IS_ANDROID))) {
    // Drop the receiver. Only a renderer that was started with the Blink
    // feature on the command line (for example with
    // --enable-blink-features=TranslationAPI) sees the API here. Blink sets no
    // disconnect handler on this interface, so its availability() and create()
    // promises never settle. That is acceptable for a developer flag.
    return;
  }
  auto* manager = GetOrCreate(process_host, browser_context, context_user_data,
                              origin, component_update_service);
  CHECK(manager);
  CHECK_EQ(manager->origin_, origin);
  manager->receiver_set_.Add(manager, std::move(receiver));
}

// static
TranslationManagerImpl* TranslationManagerImpl::GetOrCreate(
    RenderProcessHost* process_host,
    BrowserContext* browser_context,
    base::SupportsUserData* context_user_data,
    const url::Origin& origin,
    component_updater::ComponentUpdateService* component_update_service) {
  // Use the testing instance of `TranslationManagerImpl*`, if it exists.
  if (translation_manager_for_test_) {
    return translation_manager_for_test_;
  }

  // TODO(crbug.com/322229993): Now that only one TranslationManager can be
  // bound, we can remove this.
  if (auto* manager = static_cast<TranslationManagerImpl*>(
          context_user_data->GetUserData(kTranslationManagerUserDataKey))) {
    return manager;
  }
  auto manager = std::make_unique<TranslationManagerImpl>(
      base::PassKey<TranslationManagerImpl>(), process_host, browser_context,
      origin, component_update_service);
  auto* manager_ptr = manager.get();
  context_user_data->SetUserData(kTranslationManagerUserDataKey,
                                 std::move(manager));
  return manager_ptr;
}

bool TranslationManagerImpl::AccessedFromValidStoragePartition() {
  if (process_host()->GetStoragePartition() !=
      browser_context()->GetDefaultStoragePartition()) {
    return !origin_.GetURL().SchemeIsHTTPOrHTTPS();
  }

  return true;
}

base::Value TranslationManagerImpl::GetInitializedTranslationsValue() {
  return permissions::PermissionsClient::Get()
      ->GetSettingsMap(browser_context())
      ->GetWebsiteSetting(origin_.GetURL(), origin_.GetURL(),
                          ContentSettingsType::INITIALIZED_TRANSLATIONS,
                          /*info=*/nullptr);
}

bool TranslationManagerImpl::HasInitializedTranslator(
    const std::string& source_language,
    const std::string& target_language) {
  const GURL url = origin_.GetURL();
  if (!url.is_valid() || url.SchemeIsFile()) {
    return transient_initialized_translations_.contains(
        {source_language, target_language});
  }

  base::Value initialized_translations_value =
      GetInitializedTranslationsValue();
  if (initialized_translations_value.is_dict()) {
    return initialized_translations_value.GetDict()
        .EnsureList(source_language)
        ->contains(target_language);
  }
  return false;
}

void TranslationManagerImpl::SetTranslatorInitializedContentSetting(
    base::Value initialized_translations) {
  permissions::PermissionsClient::Get()
      ->GetSettingsMap(browser_context())
      ->SetWebsiteSettingDefaultScope(
          origin_.GetURL(), origin_.GetURL(),
          ContentSettingsType::INITIALIZED_TRANSLATIONS,
          std::move(initialized_translations));
}

void TranslationManagerImpl::SetInitializedTranslation(
    const std::string& source_language,
    const std::string& target_language) {
  const GURL url = origin_.GetURL();
  if (!url.is_valid() || url.SchemeIsFile()) {
    transient_initialized_translations_.insert(
        {source_language, target_language});
    return;
  }

  base::Value initialized_translations_value =
      GetInitializedTranslationsValue();

  // Initialize a dictionary to store data, if none exists.
  if (!initialized_translations_value.is_dict()) {
    initialized_translations_value = base::Value(base::DictValue());
  }

  // Update or initialize the list of targets for the source language.
  base::ListValue* target_languages_list =
      initialized_translations_value.GetDict().EnsureList(source_language);
  if (!target_languages_list->contains(target_language)) {
    target_languages_list->Append(target_language);
  }
  SetTranslatorInitializedContentSetting(
      std::move(initialized_translations_value));
}

std::optional<std::string> TranslationManagerImpl::GetBestFitLanguageCode(
    std::string requested_language) {
  // The "crash" code is only allowed in testing. This code triggers the mock
  // TranslateKit lib to crash, so that we can test graceful handling of
  // TranslateKit crashes.
  if (CrashesAllowed() && requested_language == "crash") {
    return requested_language;
  }
  return on_device_translation::GetBestFitLanguageCode(requested_language);
}

bool TranslationManagerImpl::CrashesAllowed() {
  return false;
}

blink::mojom::CreateTranslatorError GetBlinkCreateTranslateError(
    OnDeviceTranslationController::CreateTranslatorError error) {
  switch (error) {
    case OnDeviceTranslationController::CreateTranslatorError::kInvalidBinary:
      return blink::mojom::CreateTranslatorError::kInvalidBinary;
    case OnDeviceTranslationController::CreateTranslatorError::
        kInvalidFunctionPointer:
      return blink::mojom::CreateTranslatorError::kInvalidFunctionPointer;
    case OnDeviceTranslationController::CreateTranslatorError::
        kFailedToInitialize:
      return blink::mojom::CreateTranslatorError::kFailedToInitialize;
    case OnDeviceTranslationController::CreateTranslatorError::
        kFailedToCreateTranslator:
      return blink::mojom::CreateTranslatorError::kFailedToCreateTranslator;
    case OnDeviceTranslationController::CreateTranslatorError::kInvalidVersion:
      return blink::mojom::CreateTranslatorError::kInvalidVersion;
    case OnDeviceTranslationController::CreateTranslatorError::kServiceCrashed:
      return blink::mojom::CreateTranslatorError::kServiceCrashed;
    case OnDeviceTranslationController::CreateTranslatorError::
        kNotSupportedLanguage:
      return blink::mojom::CreateTranslatorError::kNotSupportedLanguage;
    case OnDeviceTranslationController::CreateTranslatorError::
        kExceedsServiceCountLimitation:
      return blink::mojom::CreateTranslatorError::
          kExceedsServiceCountLimitation;
    case OnDeviceTranslationController::CreateTranslatorError::
        kExceedsPendingTaskCountLimitation:
      return blink::mojom::CreateTranslatorError::
          kExceedsPendingTaskCountLimitation;
    case OnDeviceTranslationController::CreateTranslatorError::
        kLibraryInstallFailed:
      return blink::mojom::CreateTranslatorError::kLibraryInstallFailed;
    case OnDeviceTranslationController::CreateTranslatorError::
        kLanguagePackDownloadFailed:
      return blink::mojom::CreateTranslatorError::kLanguagePackDownloadFailed;
    case OnDeviceTranslationController::CreateTranslatorError::
        kNotEnoughDiskSpace:
      return blink::mojom::CreateTranslatorError::kNotEnoughDiskSpace;
    case OnDeviceTranslationController::CreateTranslatorError::kOffline:
      return blink::mojom::CreateTranslatorError::kOffline;
    case OnDeviceTranslationController::CreateTranslatorError::
        kUnsupportedDevice:
      return blink::mojom::CreateTranslatorError::kUnsupportedDevice;
    case OnDeviceTranslationController::CreateTranslatorError::
        kDataSaverEnabled:
      return blink::mojom::CreateTranslatorError::kDataSaverEnabled;
    case OnDeviceTranslationController::CreateTranslatorError::
        kExceedsLanguagePackCountLimitation:
      return blink::mojom::CreateTranslatorError::
          kExceedsLanguagePackCountLimitation;
    case OnDeviceTranslationController::CreateTranslatorError::
        kMeteredConnectionBlocked:
      return blink::mojom::CreateTranslatorError::kMeteredConnectionBlocked;
  }
}

void TranslationManagerImpl::ReplyWithCreateTranslatorError(
    mojo::RemoteSetElementId client_id,
    CreateTranslatorError error) {
  if (TranslationManagerCreateTranslatorClient* client =
          pending_clients_.Get(client_id)) {
    client->OnResult(CreateTranslatorResult::NewError(error), nullptr, nullptr,
                     std::nullopt);
    pending_clients_.Remove(client_id);
  }
}

void TranslationManagerImpl::RemovePendingClient(
    mojo::RemoteSetElementId client_id) {
  pending_clients_.Remove(client_id);
}

void TranslationManagerImpl::CreateTranslatorImpl(
    mojo::RemoteSetElementId client_id,
    base::ScopedClosureRunner cleanup_pending_client,
    const std::string& source_language,
    const std::string& target_language,
    std::unique_ptr<optimization_guide::OnDeviceModelDownloadProgressManager>
        model_download_progress_manager,
    base::expected<void, OnDeviceTranslationController::CreateTranslatorError>
        result) {
  TranslationManagerCreateTranslatorClient* client =
      pending_clients_.Get(client_id);
  if (!client) {
    // Request was aborted or the frame was destroyed.
    return;
  }

  if (!result.has_value()) {
    const CreateTranslatorError blink_error =
        GetBlinkCreateTranslateError(result.error());
    base::UmaHistogramEnumeration(
        "Translate.TranslatorApi.CreateTranslatorError", blink_error);
    ReplyWithCreateTranslatorError(client_id, blink_error);
    return;
  }
  mojo::PendingRemote<::blink::mojom::Translator> blink_remote;
  // Safe because `translators_` is owned by `this` and destroyed before
  // `TranslationManagerImpl` and its `Translator::Delegate` subobject.
  translators_.Add(
      std::make_unique<Translator>(*this, source_language, target_language,
                                   GetServiceManager().GetInputBudget(origin_)),
      blink_remote.InitWithNewPipeAndPassReceiver());
  const int max_input_size = kTranslationAPIMaxInputSizeBytes.Get();
  const std::optional<uint64_t> input_quota =
      max_input_size > 0
          ? std::make_optional(base::checked_cast<uint64_t>(max_input_size))
          : std::nullopt;
  client->OnResult(
      CreateTranslatorResult::NewTranslator(std::move(blink_remote)),
      TranslatorLanguageCode::New(source_language),
      TranslatorLanguageCode::New(target_language), input_quota);
  pending_clients_.Remove(client_id);

  // TODO(crbug.com/414393698): Ensure stored WebsiteSetting is not
  // updated when create is aborted prior to download completion.
  //
  // Update the corresponding website setting if a translator has
  // been initialized as a result of translator creation.
  if (!HasInitializedTranslator(source_language, target_language)) {
    SetInitializedTranslation(source_language, target_language);
  }
}

bool TranslationManagerImpl::CanTranslate() {
  return browser_context_ && IsTranslatorAllowed(browser_context_.get());
}

void TranslationManagerImpl::Translate(
    const std::string& source_lang,
    const std::string& target_lang,
    const std::string& input,
    OnDeviceTranslationController::TranslateCallback callback) {
  if (!browser_context_) {
    std::move(callback).Run(base::unexpected(
        OnDeviceTranslationController::TranslateError::kServiceCrashed));
    return;
  }
  GetServiceManager().Translate(origin_, source_lang, target_lang, input,
                                std::move(callback));
}

void TranslationManagerImpl::SplitSentences(
    const std::string& source_lang,
    const std::string& target_lang,
    const std::string& input,
    OnDeviceTranslationController::SplitSentencesCallback callback) {
  if (!browser_context_) {
    std::move(callback).Run(base::unexpected(
        OnDeviceTranslationController::TranslateError::kServiceCrashed));
    return;
  }
  GetServiceManager().SplitSentences(origin_, source_lang, target_lang, input,
                                     std::move(callback));
}

void TranslationManagerImpl::CreateTranslator(
    mojo::PendingRemote<TranslationManagerCreateTranslatorClient> client,
    blink::mojom::TranslatorCreateOptionsPtr options) {
  TRACE_EVENT("on_device_translation",
              "TranslationManagerImpl::CreateTranslator");
  const mojo::RemoteSetElementId client_id =
      pending_clients_.Add(std::move(client));
  base::ScopedClosureRunner cleanup_pending_client(
      base::BindOnce(&TranslationManagerImpl::RemovePendingClient,
                     weak_ptr_factory_.GetWeakPtr(), client_id));

  std::optional<std::string> maybe_source_language =
      GetBestFitLanguageCode(options->source_lang->code);
  std::optional<std::string> maybe_target_language =
      GetBestFitLanguageCode(options->target_lang->code);

  // TranslationAvailable should have been called on these language codes which
  // has already verified that a best fit language code exists, but if the
  // renderer is compromised, the CreateTranslator mojo function could be called
  // directly with invalid values.
  if (!maybe_source_language.has_value() ||
      !maybe_target_language.has_value()) {
    ReplyWithCreateTranslatorError(
        client_id, CreateTranslatorError::kFailedToCreateTranslator);
    return;
  }

  std::string source_language = *std::move(maybe_source_language);
  std::string target_language = *std::move(maybe_target_language);

  RecordTranslatorApiCallForLanguagePair("Create", source_language,
                                         target_language);

  if (!IsTranslatorAllowed(browser_context())) {
    ReplyWithCreateTranslatorError(client_id,
                                   CreateTranslatorError::kDisallowedByPolicy);
    return;
  }

  if (!AccessedFromValidStoragePartition()) {
    ReplyWithCreateTranslatorError(
        client_id, CreateTranslatorError::kInvalidStoragePartition);
    return;
  }

  // If the pair is masked for this origin and all required packs are already
  // installed on disk, check download eligibility before opening the packs so
  // uninitialized origins cannot distinguish installed packs from missing packs
  // when downloads are blocked. Missing packs run the same checks (plus
  // `FreeDiskSpaceAtInstall`) in `InstallLanguagePack()`.
  if (auto* installer = OnDeviceTranslationInstaller::GetInstance();
      installer && ShouldMaskReadilyResult(source_language, target_language)) {
    const std::set<LanguagePackKey> required_packs =
        CalculateRequiredLanguagePacks(source_language, target_language);
    if (!required_packs.empty()) {
      const std::set<LanguagePackKey> installed_packs =
          installer->InstalledLanguagePacks();
      if (std::ranges::all_of(required_packs,
                              [&installed_packs](LanguagePackKey pack) {
                                return installed_packs.contains(pack);
                              })) {
        installer->CheckDownloadEligibility(
            /*needs_library=*/false, /*needs_language_packs=*/true,
            base::BindOnce(&TranslationManagerImpl::
                               OnCreateTranslatorDownloadEligibilityChecked,
                           weak_ptr_factory_.GetWeakPtr(), client_id,
                           std::move(cleanup_pending_client),
                           std::move(source_language),
                           std::move(target_language),
                           std::move(options->observer_remote)));
        return;
      }
    }
  }

  StartCreateTranslator(client_id, std::move(cleanup_pending_client),
                        std::move(source_language), std::move(target_language),
                        std::move(options->observer_remote));
}

void TranslationManagerImpl::OnCreateTranslatorDownloadEligibilityChecked(
    mojo::RemoteSetElementId client_id,
    base::ScopedClosureRunner cleanup_pending_client,
    std::string source_language,
    std::string target_language,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver>
        observer_remote,
    std::optional<InstallError> error) {
  if (!pending_clients_.Get(client_id) || !browser_context()) {
    return;
  }
  if (error.has_value()) {
    const CreateTranslatorError blink_error =
        GetBlinkCreateTranslatorErrorForEligibilityError(*error);
    base::UmaHistogramEnumeration(
        "Translate.TranslatorApi.CreateTranslatorError", blink_error);
    ReplyWithCreateTranslatorError(client_id, blink_error);
    return;
  }
  if (!IsTranslatorAllowed(browser_context())) {
    ReplyWithCreateTranslatorError(client_id,
                                   CreateTranslatorError::kDisallowedByPolicy);
    return;
  }
  StartCreateTranslator(client_id, std::move(cleanup_pending_client),
                        std::move(source_language), std::move(target_language),
                        std::move(observer_remote));
}

void TranslationManagerImpl::StartCreateTranslator(
    mojo::RemoteSetElementId client_id,
    base::ScopedClosureRunner cleanup_pending_client,
    std::string source_language,
    std::string target_language,
    mojo::PendingRemote<on_device_model::mojom::DownloadObserver>
        observer_remote) {
  std::unique_ptr<optimization_guide::OnDeviceModelDownloadProgressManager>
      model_download_progress_manager = nullptr;

  if (observer_remote) {
    base::flat_set<std::string> component_ids;
#if !BUILDFLAG(IS_ANDROID)
    // On Android, the library ships in Chrome's base APK, so only language
    // packs report download progress.
    component_ids.insert(crx_file::id_util::GenerateIdFromHash(
        component_updater::kTranslateKitPublicKeySHA256));
#endif  // !BUILDFLAG(IS_ANDROID)
    std::set<LanguagePackKey> language_pack_keys =
        CalculateRequiredLanguagePacks(source_language, target_language);

    for (const LanguagePackKey& language_pack_key : language_pack_keys) {
      const LanguagePackComponentConfig& config =
          GetLanguagePackComponentConfig(language_pack_key);
      component_ids.insert(
          crx_file::id_util::GenerateIdFromHash(config.public_key_sha));
    }

    if (!component_ids.empty()) {
      model_download_progress_manager = std::make_unique<
          optimization_guide::OnDeviceModelDownloadProgressManager>(
          component_update_service_, std::move(component_ids),
          /*enable_unloadable_progress=*/false);

      model_download_progress_manager->AddObserver(std::move(observer_remote));
    }
  }

  GetServiceManager().PrepareTranslator(
      origin_, source_language, target_language,
      base::BindOnce(&TranslationManagerImpl::CreateTranslatorImpl,
                     weak_ptr_factory_.GetWeakPtr(), client_id,
                     std::move(cleanup_pending_client), source_language,
                     target_language,
                     std::move(model_download_progress_manager)));
}

ServiceControllerManager& TranslationManagerImpl::GetServiceManager() {
  if (!manager_) {
    ServiceControllerManager* manager =
        ServiceControllerManagerFactory::GetInstance()->Get(browser_context());
    CHECK(manager);
    manager_ = manager;
  }
  return *manager_;
}

bool TranslationManagerImpl::ShouldMaskReadilyResult(
    const std::string& source_language,
    const std::string& target_language) {
  const std::vector<std::string_view> accept_languages =
      GetAcceptLanguages(browser_context());

  std::optional<base::i18n::LanguageTag> source_tag =
      source_language == "crash"
          ? std::nullopt
          : base::i18n::GetLanguageTagFromString(source_language);
  std::optional<base::i18n::LanguageTag> target_tag =
      target_language == "crash"
          ? std::nullopt
          : base::i18n::GetLanguageTagFromString(target_language);

  bool are_source_and_target_accept_or_english =
      (IsInAcceptLanguage(accept_languages, source_language) ||
       (source_tag && source_tag->language_subtag() == "en")) &&
      (IsInAcceptLanguage(accept_languages, target_language) ||
       (target_tag && target_tag->language_subtag() == "en"));

  return !HasInitializedTranslator(source_language, target_language) &&
         !are_source_and_target_accept_or_english;
}

void TranslationManagerImpl::TranslationAvailable(
    TranslatorLanguageCodePtr source_lang,
    TranslatorLanguageCodePtr target_lang,
    TranslationAvailableCallback callback) {
  TRACE_EVENT("on_device_translation",
              "TranslationManagerImpl::TranslationAvailable");
  std::optional<std::string> maybe_source_language =
      GetBestFitLanguageCode(std::move(source_lang->code));
  std::optional<std::string> maybe_target_language =
      GetBestFitLanguageCode(std::move(target_lang->code));

  if (!maybe_source_language.has_value() ||
      !maybe_target_language.has_value()) {
    std::move(callback).Run(CanCreateTranslatorResult::kNoNotSupportedLanguage);
    return;
  }

  std::string source_language = *std::move(maybe_source_language);
  std::string target_language = *std::move(maybe_target_language);

  RecordTranslatorApiCallForLanguagePair("Availability", source_language,
                                         target_language);

  if (!IsTranslatorAllowed(browser_context())) {
    std::move(callback).Run(CanCreateTranslatorResult::kNoDisallowedByPolicy);
    return;
  }

  if (!AccessedFromValidStoragePartition()) {
    std::move(callback).Run(
        CanCreateTranslatorResult::kNoInvalidStoragePartition);
    return;
  }

  const bool mask_readily_result =
      ShouldMaskReadilyResult(source_language, target_language);

  GetServiceManager().CanTranslate(
      origin_, std::move(source_language), std::move(target_language),
      base::BindOnce(&RunTranslationAvailableCallbackWithMasking,
                     mask_readily_result, std::move(callback)));
}
}  // namespace on_device_translation
