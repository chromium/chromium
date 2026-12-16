/**
 * Copyright 2023 Google LLC.
 * Copyright (c) Microsoft Corporation.
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

import type {
  Autofill,
  Bluetooth,
  Browser,
  BrowsingContext,
  GoogBrowser,
  GoogCdp,
  GoogScript,
  GoogSession,
  GoogStorage,
  Emulation,
  GoogBrowsingContext,
  GoogWebmcp,
  Input,
  Network,
  Permissions,
  Script,
  Session,
  WebExtension,
  UAClientHints,
  DigitalCredentials,
} from '../protocol/protocol.js';

export interface BidiCommandParameterParser {
  // Autofill module
  // keep-sorted start block=yes
  parseAutofillTriggerParams(params: unknown): Autofill.TriggerParameters;
  // keep-sorted end

  // Bluetooth module
  // keep-sorted start block=yes
  parseDisableSimulationParameters(
    params: unknown,
  ): Bluetooth.DisableSimulationParameters;
  parseHandleRequestDevicePromptParams(
    params: unknown,
  ): Bluetooth.HandleRequestDevicePromptParameters;
  parseSimulateAdapterParameters(
    params: unknown,
  ): Bluetooth.SimulateAdapterParameters;
  parseSimulateAdvertisementParameters(
    params: unknown,
  ): Bluetooth.SimulateAdvertisementParameters;
  parseSimulateCharacteristicParameters(
    params: unknown,
  ): Bluetooth.SimulateCharacteristicParameters;
  parseSimulateCharacteristicResponseParameters(
    params: unknown,
  ): Bluetooth.SimulateCharacteristicResponseParameters;
  parseSimulateDescriptorParameters(
    params: unknown,
  ): Bluetooth.SimulateDescriptorParameters;
  parseSimulateDescriptorResponseParameters(
    params: unknown,
  ): Bluetooth.SimulateDescriptorResponseParameters;
  parseSimulateGattConnectionResponseParameters(
    params: unknown,
  ): Bluetooth.SimulateGattConnectionResponseParameters;
  parseSimulateGattDisconnectionParameters(
    params: unknown,
  ): Bluetooth.SimulateGattDisconnectionParameters;
  parseSimulateGattMtuChangeParameters(
    params: unknown,
  ): Bluetooth.SimulateGattMtuChangeParameters;
  parseSimulatePreconnectedPeripheralParameters(
    params: unknown,
  ): Bluetooth.SimulatePreconnectedPeripheralParameters;
  parseSimulateServiceParameters(
    params: unknown,
  ): Bluetooth.SimulateServiceParameters;
  // keep-sorted end

  // Browser module
  // keep-sorted start block=yes
  // Include `goog:` extensions declared in `goog.cddl`.
  parseCreateUserContextParameters(
    params: unknown,
  ): GoogBrowser.CreateUserContextParameters;
  parseRemoveUserContextParameters(
    params: unknown,
  ): Browser.RemoveUserContextParameters;
  parseSetClientWindowStateParameters(
    params: unknown,
  ): Browser.SetClientWindowStateParameters;
  parseSetDownloadBehaviorParameters(
    params: unknown,
  ): Browser.SetDownloadBehaviorParameters;
  // Keep the parser contract aligned with the synced browser CDDL command.
  parseSetFileDialogBehaviorParameters(
    params: unknown,
  ): Browser.SetFileDialogBehaviorParameters;
  // keep-sorted end

  // Browsing Context module
  // keep-sorted start block=yes
  parseActivateParams(params: unknown): BrowsingContext.ActivateParameters;
  parseCaptureScreenshotParams(
    params: unknown,
  ): BrowsingContext.CaptureScreenshotParameters;
  parseCloseParams(params: unknown): BrowsingContext.CloseParameters;
  parseCreateParams(params: unknown): BrowsingContext.CreateParameters;
  parseGetTreeParams(params: unknown): BrowsingContext.GetTreeParameters;
  parseHandleUserPromptParams(
    params: unknown,
  ): BrowsingContext.HandleUserPromptParameters;
  parseLocateNodesParams(
    params: unknown,
  ): BrowsingContext.LocateNodesParameters;
  parseNavigateParams(params: unknown): BrowsingContext.NavigateParameters;
  parsePrintParams(params: unknown): BrowsingContext.PrintParameters;
  parseReloadParams(params: unknown): BrowsingContext.ReloadParameters;
  parseSetBypassCspParams(
    params: unknown,
  ): BrowsingContext.SetBypassCspParameters;
  parseSetViewportParams(
    params: unknown,
  ): BrowsingContext.SetViewportParameters;
  parseStartScreencastParams(
    params: unknown,
  ): BrowsingContext.StartScreencastParameters;
  parseStopScreencastParams(
    params: unknown,
  ): BrowsingContext.StopScreencastParameters;
  parseTraverseHistoryParams(
    params: unknown,
  ): BrowsingContext.TraverseHistoryParameters;
  // keep-sorted end

  // CDP module
  // keep-sorted start block=yes
  parseGetSessionParams(params: unknown): GoogCdp.GetSessionParameters;
  parseResolveRealmParams(params: unknown): GoogCdp.ResolveRealmParameters;
  parseSendCommandParams(params: unknown): GoogCdp.SendCommandParameters;
  // keep-sorted end

  // Goog BrowsingContext module
  // keep-sorted start block=yes
  parseGetAccessibilityTreeParams(
    params: unknown,
  ): GoogBrowsingContext.GetAccessibilityTreeParameters;
  // keep-sorted end

  // Goog WebMCP module
  // keep-sorted start block=yes
  parseCancelInvocationParams(
    params: unknown,
  ): GoogWebmcp.CancelInvocationParameters;
  parseGetToolsParams(params: unknown): GoogWebmcp.GetToolsParameters;
  parseInvokeToolParams(params: unknown): GoogWebmcp.InvokeToolParameters;
  // keep-sorted end

  // Emulation module
  // keep-sorted start block=yes
  parseSetClientHintsOverrideParams(
    params: unknown,
  ): UAClientHints.UserAgentClientHints.SetClientHintsOverrideCommand['params'];
  parseSetForcedColorsModeThemeOverrideParams(
    params: unknown,
  ): Emulation.SetForcedColorsModeThemeOverrideParameters;
  parseSetGeolocationOverrideParams(
    params: unknown,
  ): Emulation.SetGeolocationOverrideParameters;
  parseSetLocaleOverrideParams(
    params: unknown,
  ): Emulation.SetLocaleOverrideParameters;
  parseSetMediaFeaturesOverrideParams(
    params: unknown,
  ): Emulation.SetMediaFeaturesOverrideParameters;
  parseSetNetworkConditionsParams(
    params: unknown,
  ): Emulation.SetNetworkConditionsParameters;
  parseSetScreenOrientationOverrideParams(
    params: unknown,
  ): Emulation.SetScreenOrientationOverrideParameters;
  parseSetScreenSettingsOverrideParams(
    params: unknown,
  ): Emulation.SetScreenSettingsOverrideParameters;
  parseSetScriptingEnabledParams(
    params: unknown,
  ): Emulation.SetScriptingEnabledParameters;
  parseSetScrollbarTypeOverrideParams(
    params: unknown,
  ): Emulation.SetScrollbarTypeOverrideParameters;
  parseSetTextLayoutModeOverrideParams(
    params: unknown,
  ): Emulation.SetTextLayoutModeOverrideParameters;
  parseSetTimezoneOverrideParams(
    params: unknown,
  ): Emulation.SetTimezoneOverrideParameters;
  parseSetTouchOverrideParams(
    params: unknown,
  ): Emulation.SetTouchOverrideParameters;
  parseSetUserAgentOverrideParams(
    params: unknown,
  ): Emulation.SetUserAgentOverrideParameters;
  parseSetViewportMetaOverrideParams(
    params: unknown,
  ): Emulation.SetViewportMetaOverrideParameters;
  // keep-sorted end

  // Input module
  // keep-sorted start block=yes
  parsePerformActionsParams(params: unknown): Input.PerformActionsParameters;
  parseReleaseActionsParams(params: unknown): Input.ReleaseActionsParameters;
  parseSetFilesParams(params: unknown): Input.SetFilesParameters;
  // keep-sorted end

  // Permissions module
  // keep-sorted start block=yes
  parseSetPermissionsParams(
    params: unknown,
  ): Permissions.SetPermissionParameters;
  // keep-sorted end block=yes

  // Network module
  // keep-sorted start block=yes
  parseAddDataCollectorParams(
    params: unknown,
  ): Network.AddDataCollectorParameters;
  parseAddInterceptParams(params: unknown): Network.AddInterceptParameters;
  parseContinueRequestParams(
    params: unknown,
  ): Network.ContinueRequestParameters;
  parseContinueResponseParams(
    params: unknown,
  ): Network.ContinueResponseParameters;
  parseContinueWithAuthParams(
    params: unknown,
  ): Network.ContinueWithAuthParameters;
  parseDisownDataParams(params: unknown): Network.DisownDataParameters;
  parseFailRequestParams(params: unknown): Network.FailRequestParameters;
  parseGetDataParams(params: unknown): Network.GetDataParameters;
  parseProvideResponseParams(
    params: unknown,
  ): Network.ProvideResponseParameters;
  parseRemoveDataCollectorParams(
    params: unknown,
  ): Network.RemoveDataCollectorParameters;
  parseRemoveInterceptParams(
    params: unknown,
  ): Network.RemoveInterceptParameters;
  parseSetCacheBehaviorParams(
    params: unknown,
  ): Network.SetCacheBehaviorParameters;
  parseSetExtraHeadersParams(
    params: unknown,
  ): Network.SetExtraHeadersParameters;
  // keep-sorted end block=yes

  // Script module
  // keep-sorted start block=yes
  parseAddPreloadScriptParams(
    params: unknown,
  ): Script.AddPreloadScriptParameters;
  // Include `goog:` extensions declared in `goog.cddl`.
  parseCallFunctionParams(params: unknown): GoogScript.CallFunctionParameters;
  parseDisownParams(params: unknown): Script.DisownParameters;
  // Include `goog:` extensions declared in `goog.cddl`.
  parseEvaluateParams(params: unknown): GoogScript.EvaluateParameters;
  parseGetRealmsParams(params: unknown): Script.GetRealmsParameters;
  parseRemovePreloadScriptParams(
    params: unknown,
  ): Script.RemovePreloadScriptParameters;
  // keep-sorted end

  // Session module
  // keep-sorted start block=yes
  parseRequestAccessParams(
    params: unknown,
  ): GoogSession.RequestAccessParameters;
  parseRevokeAccessParams(params: unknown): GoogSession.RevokeAccessParameters;
  parseSubscribeParams(params: unknown): Session.SubscribeParameters;
  parseUnsubscribeParams(params: unknown): Session.UnsubscribeParameters;
  // keep-sorted end

  // Storage module
  // keep-sorted start block=yes
  // Include `goog:` extensions declared in `goog.cddl`.
  parseDeleteCookiesParams(
    params: unknown,
  ): GoogStorage.DeleteCookiesParameters;
  // Include `goog:` extensions declared in `goog.cddl`.
  parseGetCookiesParams(params: unknown): GoogStorage.GetCookiesParameters;
  // Include `goog:` extensions declared in `goog.cddl`.
  parseSetCookieParams(params: unknown): GoogStorage.SetCookieParameters;
  // keep-sorted end

  // WebExtenstion module
  // keep-sorted start block=yes
  parseInstallParams(params: unknown): WebExtension.InstallParameters;
  parseUninstallParams(params: unknown): WebExtension.UninstallParameters;
  // keep-sorted end

  // DigitalCredentials module
  // keep-sorted start block=yes
  parseSetVirtualWalletBehaviorParams(
    params: unknown,
  ): DigitalCredentials.SetVirtualWalletBehaviorParameters;
  // keep-sorted end
}
