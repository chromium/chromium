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
  Script,
  Session,
  Permissions,
  Bluetooth,
  WebExtension,
  UAClientHints,
  DigitalCredentials,
} from '../protocol/protocol.js';

import type {BidiCommandParameterParser} from './BidiParser.js';

export class BidiNoOpParser implements BidiCommandParameterParser {
  // Autofill module
  // keep-sorted start block=yes
  parseAutofillTriggerParams(params: unknown): Autofill.TriggerParameters {
    return params as Autofill.TriggerParameters;
  }
  // keep-sorted end

  // Bluetooth module
  // keep-sorted start block=yes
  parseDisableSimulationParameters(
    params: unknown,
  ): Bluetooth.DisableSimulationParameters {
    return params as Bluetooth.DisableSimulationParameters;
  }
  parseHandleRequestDevicePromptParams(
    params: unknown,
  ): Bluetooth.HandleRequestDevicePromptParameters {
    return params as Bluetooth.HandleRequestDevicePromptParameters;
  }
  parseSimulateAdapterParameters(
    params: unknown,
  ): Bluetooth.SimulateAdapterParameters {
    return params as Bluetooth.SimulateAdapterParameters;
  }
  parseSimulateAdvertisementParameters(
    params: unknown,
  ): Bluetooth.SimulateAdvertisementParameters {
    return params as Bluetooth.SimulateAdvertisementParameters;
  }
  parseSimulateCharacteristicParameters(
    params: unknown,
  ): Bluetooth.SimulateCharacteristicParameters {
    return params as Bluetooth.SimulateCharacteristicParameters;
  }
  parseSimulateCharacteristicResponseParameters(
    params: unknown,
  ): Bluetooth.SimulateCharacteristicResponseParameters {
    return params as Bluetooth.SimulateCharacteristicResponseParameters;
  }
  parseSimulateDescriptorParameters(
    params: unknown,
  ): Bluetooth.SimulateDescriptorParameters {
    return params as Bluetooth.SimulateDescriptorParameters;
  }
  parseSimulateDescriptorResponseParameters(
    params: unknown,
  ): Bluetooth.SimulateDescriptorResponseParameters {
    return params as Bluetooth.SimulateDescriptorResponseParameters;
  }
  parseSimulateGattConnectionResponseParameters(
    params: unknown,
  ): Bluetooth.SimulateGattConnectionResponseParameters {
    return params as Bluetooth.SimulateGattConnectionResponseParameters;
  }
  parseSimulateGattDisconnectionParameters(
    params: unknown,
  ): Bluetooth.SimulateGattDisconnectionParameters {
    return params as Bluetooth.SimulateGattDisconnectionParameters;
  }
  parseSimulateGattMtuChangeParameters(
    params: unknown,
  ): Bluetooth.SimulateGattMtuChangeParameters {
    return params as Bluetooth.SimulateGattMtuChangeParameters;
  }
  parseSimulatePreconnectedPeripheralParameters(
    params: unknown,
  ): Bluetooth.SimulatePreconnectedPeripheralParameters {
    return params as Bluetooth.SimulatePreconnectedPeripheralParameters;
  }
  parseSimulateServiceParameters(
    params: unknown,
  ): Bluetooth.SimulateServiceParameters {
    return params as Bluetooth.SimulateServiceParameters;
  }
  // keep-sorted end

  // Browser module
  // keep-sorted start block=yes
  parseCreateUserContextParameters(
    params: unknown,
  ): GoogBrowser.CreateUserContextParameters {
    return params as GoogBrowser.CreateUserContextParameters;
  }
  parseRemoveUserContextParameters(
    params: unknown,
  ): Browser.RemoveUserContextParameters {
    return params as Browser.RemoveUserContextParameters;
  }
  parseSetClientWindowStateParameters(
    params: unknown,
  ): Browser.SetClientWindowStateParameters {
    return params as Browser.SetClientWindowStateParameters;
  }
  parseSetDownloadBehaviorParameters(
    params: unknown,
  ): Browser.SetDownloadBehaviorParameters {
    return params as Browser.SetDownloadBehaviorParameters;
  }
  parseSetFileDialogBehaviorParameters(
    params: unknown,
  ): Browser.SetFileDialogBehaviorParameters {
    // Pass trusted caller params through when Zod validation is bypassed.
    return params as Browser.SetFileDialogBehaviorParameters;
  }
  // keep-sorted end

  // Browsing Context module
  // keep-sorted start block=yes
  parseActivateParams(params: unknown): BrowsingContext.ActivateParameters {
    return params as BrowsingContext.ActivateParameters;
  }
  parseCaptureScreenshotParams(
    params: unknown,
  ): BrowsingContext.CaptureScreenshotParameters {
    return params as BrowsingContext.CaptureScreenshotParameters;
  }
  parseCloseParams(params: unknown): BrowsingContext.CloseParameters {
    return params as BrowsingContext.CloseParameters;
  }
  parseCreateParams(params: unknown): BrowsingContext.CreateParameters {
    return params as BrowsingContext.CreateParameters;
  }
  parseGetTreeParams(params: unknown): BrowsingContext.GetTreeParameters {
    return params as BrowsingContext.GetTreeParameters;
  }
  parseHandleUserPromptParams(
    params: unknown,
  ): BrowsingContext.HandleUserPromptParameters {
    return params as BrowsingContext.HandleUserPromptParameters;
  }
  parseLocateNodesParams(
    params: unknown,
  ): BrowsingContext.LocateNodesParameters {
    return params as BrowsingContext.LocateNodesParameters;
  }
  parseNavigateParams(params: unknown): BrowsingContext.NavigateParameters {
    return params as BrowsingContext.NavigateParameters;
  }
  parsePrintParams(params: unknown): BrowsingContext.PrintParameters {
    return params as BrowsingContext.PrintParameters;
  }
  parseReloadParams(params: unknown): BrowsingContext.ReloadParameters {
    return params as BrowsingContext.ReloadParameters;
  }
  parseSetBypassCspParams(
    params: unknown,
  ): BrowsingContext.SetBypassCspParameters {
    return params as BrowsingContext.SetBypassCspParameters;
  }
  parseSetViewportParams(
    params: unknown,
  ): BrowsingContext.SetViewportParameters {
    return params as BrowsingContext.SetViewportParameters;
  }
  parseStartScreencastParams(
    params: unknown,
  ): BrowsingContext.StartScreencastParameters {
    return params as BrowsingContext.StartScreencastParameters;
  }
  parseStopScreencastParams(
    params: unknown,
  ): BrowsingContext.StopScreencastParameters {
    return params as BrowsingContext.StopScreencastParameters;
  }
  parseTraverseHistoryParams(
    params: unknown,
  ): BrowsingContext.TraverseHistoryParameters {
    return params as BrowsingContext.TraverseHistoryParameters;
  }
  // keep-sorted end

  // CDP module
  // keep-sorted start block=yes
  parseGetSessionParams(params: unknown): GoogCdp.GetSessionParameters {
    return params as GoogCdp.GetSessionParameters;
  }
  parseResolveRealmParams(params: unknown): GoogCdp.ResolveRealmParameters {
    return params as GoogCdp.ResolveRealmParameters;
  }
  parseSendCommandParams(params: unknown): GoogCdp.SendCommandParameters {
    return params as GoogCdp.SendCommandParameters;
  }
  // keep-sorted end

  // Goog BrowsingContext module
  // keep-sorted start block=yes
  parseGetAccessibilityTreeParams(
    params: unknown,
  ): GoogBrowsingContext.GetAccessibilityTreeParameters {
    return params as GoogBrowsingContext.GetAccessibilityTreeParameters;
  }
  // keep-sorted end

  // Goog WebMCP module
  // keep-sorted start block=yes
  parseCancelInvocationParams(
    params: unknown,
  ): GoogWebmcp.CancelInvocationParameters {
    return params as GoogWebmcp.CancelInvocationParameters;
  }
  parseGetToolsParams(params: unknown): GoogWebmcp.GetToolsParameters {
    return params as GoogWebmcp.GetToolsParameters;
  }
  parseInvokeToolParams(params: unknown): GoogWebmcp.InvokeToolParameters {
    return params as GoogWebmcp.InvokeToolParameters;
  }
  // keep-sorted end

  // Emulation module
  // keep-sorted start block=yes
  parseSetClientHintsOverrideParams(
    params: unknown,
  ): UAClientHints.UserAgentClientHints.SetClientHintsOverrideCommand['params'] {
    return params as UAClientHints.UserAgentClientHints.SetClientHintsOverrideCommand['params'];
  }
  parseSetForcedColorsModeThemeOverrideParams(
    params: unknown,
  ): Emulation.SetForcedColorsModeThemeOverrideParameters {
    return params as Emulation.SetForcedColorsModeThemeOverrideParameters;
  }
  parseSetGeolocationOverrideParams(
    params: unknown,
  ): Emulation.SetGeolocationOverrideParameters {
    return params as Emulation.SetGeolocationOverrideParameters;
  }
  parseSetLocaleOverrideParams(
    params: unknown,
  ): Emulation.SetLocaleOverrideParameters {
    return params as Emulation.SetLocaleOverrideParameters;
  }
  parseSetMediaFeaturesOverrideParams(
    params: unknown,
  ): Emulation.SetMediaFeaturesOverrideParameters {
    return params as Emulation.SetMediaFeaturesOverrideParameters;
  }
  parseSetNetworkConditionsParams(
    params: unknown,
  ): Emulation.SetNetworkConditionsParameters {
    return params as Emulation.SetNetworkConditionsParameters;
  }
  parseSetScreenOrientationOverrideParams(
    params: unknown,
  ): Emulation.SetScreenOrientationOverrideParameters {
    return params as Emulation.SetScreenOrientationOverrideParameters;
  }
  parseSetScreenSettingsOverrideParams(
    params: unknown,
  ): Emulation.SetScreenSettingsOverrideParameters {
    return params as Emulation.SetScreenSettingsOverrideParameters;
  }
  parseSetScriptingEnabledParams(
    params: unknown,
  ): Emulation.SetScriptingEnabledParameters {
    return params as Emulation.SetScriptingEnabledParameters;
  }
  parseSetScrollbarTypeOverrideParams(
    params: unknown,
  ): Emulation.SetScrollbarTypeOverrideParameters {
    return params as Emulation.SetScrollbarTypeOverrideParameters;
  }
  parseSetTextLayoutModeOverrideParams(
    params: unknown,
  ): Emulation.SetTextLayoutModeOverrideParameters {
    return params as Emulation.SetTextLayoutModeOverrideParameters;
  }
  parseSetTimezoneOverrideParams(
    params: unknown,
  ): Emulation.SetTimezoneOverrideParameters {
    return params as Emulation.SetTimezoneOverrideParameters;
  }
  parseSetTouchOverrideParams(
    params: unknown,
  ): Emulation.SetTouchOverrideParameters {
    return params as Emulation.SetTouchOverrideParameters;
  }
  parseSetUserAgentOverrideParams(
    params: unknown,
  ): Emulation.SetUserAgentOverrideParameters {
    return params as Emulation.SetUserAgentOverrideParameters;
  }
  parseSetViewportMetaOverrideParams(
    params: unknown,
  ): Emulation.SetViewportMetaOverrideParameters {
    return params as Emulation.SetViewportMetaOverrideParameters;
  }
  // keep-sorted end

  // Script module
  // keep-sorted start block=yes
  parseAddPreloadScriptParams(
    params: unknown,
  ): Script.AddPreloadScriptParameters {
    return params as Script.AddPreloadScriptParameters;
  }
  parseCallFunctionParams(params: unknown): GoogScript.CallFunctionParameters {
    return params as GoogScript.CallFunctionParameters;
  }
  parseDisownParams(params: unknown): Script.DisownParameters {
    return params as Script.DisownParameters;
  }
  parseEvaluateParams(params: unknown): GoogScript.EvaluateParameters {
    return params as GoogScript.EvaluateParameters;
  }
  parseGetRealmsParams(params: unknown): Script.GetRealmsParameters {
    return params as Script.GetRealmsParameters;
  }
  parseRemovePreloadScriptParams(
    params: unknown,
  ): Script.RemovePreloadScriptParameters {
    return params as Script.RemovePreloadScriptParameters;
  }
  // keep-sorted end

  // Input module
  // keep-sorted start block=yes
  parsePerformActionsParams(params: unknown): Input.PerformActionsParameters {
    return params as Input.PerformActionsParameters;
  }
  parseReleaseActionsParams(params: unknown): Input.ReleaseActionsParameters {
    return params as Input.ReleaseActionsParameters;
  }
  parseSetFilesParams(params: unknown): Input.SetFilesParameters {
    return params as Input.SetFilesParameters;
  }
  // keep-sorted end

  // Network module
  // keep-sorted start block=yes
  parseAddDataCollectorParams(
    params: unknown,
  ): Network.AddDataCollectorParameters {
    return params as Network.AddDataCollectorParameters;
  }
  parseAddInterceptParams(params: unknown): Network.AddInterceptParameters {
    return params as Network.AddInterceptParameters;
  }
  parseContinueRequestParams(
    params: unknown,
  ): Network.ContinueRequestParameters {
    return params as Network.ContinueRequestParameters;
  }
  parseContinueResponseParams(
    params: unknown,
  ): Network.ContinueResponseParameters {
    return params as Network.ContinueResponseParameters;
  }
  parseContinueWithAuthParams(
    params: unknown,
  ): Network.ContinueWithAuthParameters {
    return params as Network.ContinueWithAuthParameters;
  }
  parseDisownDataParams(params: unknown): Network.DisownDataParameters {
    return params as Network.DisownDataParameters;
  }
  parseFailRequestParams(params: unknown): Network.FailRequestParameters {
    return params as Network.FailRequestParameters;
  }
  parseGetDataParams(params: unknown): Network.GetDataParameters {
    return params as Network.GetDataParameters;
  }
  parseProvideResponseParams(
    params: unknown,
  ): Network.ProvideResponseParameters {
    return params as Network.ProvideResponseParameters;
  }
  parseRemoveDataCollectorParams(
    params: unknown,
  ): Network.RemoveDataCollectorParameters {
    return params as Network.RemoveDataCollectorParameters;
  }
  parseRemoveInterceptParams(
    params: unknown,
  ): Network.RemoveInterceptParameters {
    return params as Network.RemoveInterceptParameters;
  }
  parseSetCacheBehaviorParams(
    params: unknown,
  ): Network.SetCacheBehaviorParameters {
    return params as Network.SetCacheBehaviorParameters;
  }
  parseSetExtraHeadersParams(
    params: unknown,
  ): Network.SetExtraHeadersParameters {
    return params as Network.SetExtraHeadersParameters;
  }
  // keep-sorted end

  // Permissions module
  // keep-sorted start block=yes
  parseSetPermissionsParams(
    params: unknown,
  ): Permissions.SetPermissionParameters {
    return params as Permissions.SetPermissionParameters;
  }
  // keep-sorted end

  // Session module
  // keep-sorted start block=yes
  parseRequestAccessParams(
    params: unknown,
  ): GoogSession.RequestAccessParameters {
    return params as GoogSession.RequestAccessParameters;
  }
  parseRevokeAccessParams(params: unknown): GoogSession.RevokeAccessParameters {
    return params as GoogSession.RevokeAccessParameters;
  }
  parseSubscribeParams(params: unknown): Session.SubscribeParameters {
    return params as Session.SubscribeParameters;
  }
  parseUnsubscribeParams(
    params: unknown,
  ): Session.UnsubscribeByAttributesRequest | Session.UnsubscribeByIdRequest {
    return params as
      Session.UnsubscribeByAttributesRequest | Session.UnsubscribeByIdRequest;
  }
  // keep-sorted end

  // Storage module
  // keep-sorted start block=yes
  parseDeleteCookiesParams(
    params: unknown,
  ): GoogStorage.DeleteCookiesParameters {
    return params as GoogStorage.DeleteCookiesParameters;
  }
  parseGetCookiesParams(params: unknown): GoogStorage.GetCookiesParameters {
    return params as GoogStorage.GetCookiesParameters;
  }
  parseSetCookieParams(params: unknown): GoogStorage.SetCookieParameters {
    return params as GoogStorage.SetCookieParameters;
  }
  // keep-sorted end

  // WebExtenstion module
  // keep-sorted start block=yes
  parseInstallParams(params: unknown): WebExtension.InstallParameters {
    return params as WebExtension.InstallParameters;
  }
  parseUninstallParams(params: unknown): WebExtension.UninstallParameters {
    return params as WebExtension.UninstallParameters;
  }
  // keep-sorted end

  // DigitalCredentials module
  // keep-sorted start block=yes
  parseSetVirtualWalletBehaviorParams(
    params: unknown,
  ): DigitalCredentials.SetVirtualWalletBehaviorParameters {
    return params as DigitalCredentials.SetVirtualWalletBehaviorParameters;
  }
  // keep-sorted end
}
