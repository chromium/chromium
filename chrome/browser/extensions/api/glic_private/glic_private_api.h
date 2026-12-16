// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_API_H_
#define CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_API_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/scoped_observation.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_function_base.h"
#include "chrome/browser/extensions/api/glic_private/glic_private_tab_sharing_api.h"
#include "chrome/browser/glic/public/glic_invoke_options.h"
#include "chrome/common/extensions/api/glic_private.h"
#include "components/signin/public/identity_manager/access_token_info.h"
#include "components/signin/public/identity_manager/identity_manager.h"
#include "extensions/browser/extension_function.h"
#include "google_apis/gaia/core_account_id.h"
#include "google_apis/gaia/google_service_auth_error.h"
#include "url/gurl.h"

namespace signin {
class AccessTokenFetcher;
}  // namespace signin

namespace extensions {

class GlicPrivateGetStateFunction : public GlicPrivateFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.getState", GLICPRIVATE_GETSTATE)

  GlicPrivateGetStateFunction();
  GlicPrivateGetStateFunction(const GlicPrivateGetStateFunction&) = delete;
  GlicPrivateGetStateFunction& operator=(const GlicPrivateGetStateFunction&) =
      delete;

 protected:
  ~GlicPrivateGetStateFunction() override;

  // ExtensionFunction:
  ResponseAction Run() override;
};

class GlicPrivateInvokeFunction : public GlicPrivateFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.invoke", GLICPRIVATE_INVOKE)

  GlicPrivateInvokeFunction();
  GlicPrivateInvokeFunction(const GlicPrivateInvokeFunction&) = delete;
  GlicPrivateInvokeFunction& operator=(const GlicPrivateInvokeFunction&) =
      delete;

 protected:
  ~GlicPrivateInvokeFunction() override;

  // ExtensionFunction:
  ResponseAction Run() override;

 private:
  ResponseValue GetPromptResponseValueAndLog(
      extensions::api::glic_private::ErrorCode result);

  void OnPromptRetrieved(
      glic::GlicInvokeOptions options,
      api::glic_private::InvocationSource invocation_source,
      bool in_new_tab,
      std::optional<GURL> target_url,
      const std::string& document_id,
      extensions::api::glic_private::ErrorCode result,
      std::optional<std::string> prompt,
      std::optional<std::vector<uint8_t>> serialized_metadata = std::nullopt);
};

class GlicPrivateHasConversationFunction : public GlicPrivateFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.hasConversation",
                             GLICPRIVATE_HASCONVERSATION)

  GlicPrivateHasConversationFunction();
  GlicPrivateHasConversationFunction(
      const GlicPrivateHasConversationFunction&) = delete;
  GlicPrivateHasConversationFunction& operator=(
      const GlicPrivateHasConversationFunction&) = delete;

 protected:
  ~GlicPrivateHasConversationFunction() override;

  // ExtensionFunction:
  ResponseAction Run() override;
};

class GlicPrivateHasActiveActuationTabFunction : public GlicPrivateFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.hasActiveActuationTab",
                             GLICPRIVATE_HASACTIVEACTUATIONTAB)

  GlicPrivateHasActiveActuationTabFunction();
  GlicPrivateHasActiveActuationTabFunction(
      const GlicPrivateHasActiveActuationTabFunction&) = delete;
  GlicPrivateHasActiveActuationTabFunction& operator=(
      const GlicPrivateHasActiveActuationTabFunction&) = delete;

 protected:
  ~GlicPrivateHasActiveActuationTabFunction() override;

  // ExtensionFunction:
  ResponseAction Run() override;
};

class GlicPrivateActivateTabWithConversationFunction
    : public GlicPrivateFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.activateTabWithConversation",
                             GLICPRIVATE_ACTIVATETABWITHCONVERSATION)

  GlicPrivateActivateTabWithConversationFunction();
  GlicPrivateActivateTabWithConversationFunction(
      const GlicPrivateActivateTabWithConversationFunction&) = delete;
  GlicPrivateActivateTabWithConversationFunction& operator=(
      const GlicPrivateActivateTabWithConversationFunction&) = delete;

 protected:
  ~GlicPrivateActivateTabWithConversationFunction() override;

  // ExtensionFunction:
  ResponseAction Run() override;
};

class GlicPrivateSwitchConversationFunction
    : public GlicPrivateTabSharingFeatureFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.switchConversation",
                             GLICPRIVATE_SWITCHCONVERSATION)

  GlicPrivateSwitchConversationFunction();
  GlicPrivateSwitchConversationFunction(
      const GlicPrivateSwitchConversationFunction&) = delete;
  GlicPrivateSwitchConversationFunction& operator=(
      const GlicPrivateSwitchConversationFunction&) = delete;

 protected:
  ~GlicPrivateSwitchConversationFunction() override;

  // ExtensionFunction:
  ResponseAction Run() override;
};

class GlicPrivateRegisterConversationFunction
    : public GlicPrivateTabSharingFeatureFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.registerConversation",
                             GLICPRIVATE_REGISTERCONVERSATION)

  GlicPrivateRegisterConversationFunction();
  GlicPrivateRegisterConversationFunction(
      const GlicPrivateRegisterConversationFunction&) = delete;
  GlicPrivateRegisterConversationFunction& operator=(
      const GlicPrivateRegisterConversationFunction&) = delete;

 protected:
  ~GlicPrivateRegisterConversationFunction() override;

  // ExtensionFunction:
  ResponseAction Run() override;
};

class GlicPrivateGetModelQualityClientIdFunction
    : public GlicPrivateTabSharingFeatureFunction {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.getModelQualityClientId",
                             GLICPRIVATE_GETMODELQUALITYCLIENTID)

  GlicPrivateGetModelQualityClientIdFunction();
  GlicPrivateGetModelQualityClientIdFunction(
      const GlicPrivateGetModelQualityClientIdFunction&) = delete;
  GlicPrivateGetModelQualityClientIdFunction& operator=(
      const GlicPrivateGetModelQualityClientIdFunction&) = delete;

 protected:
  ~GlicPrivateGetModelQualityClientIdFunction() override;

  // ExtensionFunction:
  ResponseAction Run() override;
};

class GlicPrivateGetContextUploadConfigFunction
    : public GlicPrivateTabSharingFeatureFunction,
      public signin::IdentityManager::Observer {
 public:
  DECLARE_EXTENSION_FUNCTION("glicPrivate.getContextUploadConfig",
                             GLICPRIVATE_GETCONTEXTUPLOADCONFIG)

  GlicPrivateGetContextUploadConfigFunction();
  GlicPrivateGetContextUploadConfigFunction(
      const GlicPrivateGetContextUploadConfigFunction&) = delete;
  GlicPrivateGetContextUploadConfigFunction& operator=(
      const GlicPrivateGetContextUploadConfigFunction&) = delete;

 protected:
  ~GlicPrivateGetContextUploadConfigFunction() override;

  // ExtensionFunction:
  ResponseAction Run() override;
  void OnBrowserContextShutdown() override;

  // signin::IdentityManager::Observer:
  void OnIdentityManagerShutdown(
      signin::IdentityManager* identity_manager) override;

 private:
  void OnAccessTokenFetched(std::string document_id,
                            CoreAccountId account_id,
                            std::optional<std::string> upload_grpc_url,
                            std::string upload_scotty_url,
                            GoogleServiceAuthError error,
                            signin::AccessTokenInfo token_info);

  base::ScopedObservation<signin::IdentityManager,
                          signin::IdentityManager::Observer>
      identity_manager_observation_{this};
  std::unique_ptr<signin::AccessTokenFetcher> access_token_fetcher_;
};

bool IsValidContextUploadUrlForTesting(const GURL& url);

}  // namespace extensions

#endif  // CHROME_BROWSER_EXTENSIONS_API_GLIC_PRIVATE_GLIC_PRIVATE_API_H_
