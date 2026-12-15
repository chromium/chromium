/**
 * Copyright 2022 Google LLC.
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

/**
 * @fileoverview Provides parsing and validator for WebDriver BiDi protocol.
 * Parser types should match the `../protocol` types.
 */
import {z, type ZodType} from 'zod';

import type * as Protocol from '../protocol/protocol.js';
import {InvalidArgumentException} from '../protocol/protocol.js';

import * as WebDriverBidiGoog from './generated/goog.js';
import * as WebDriverBidiAutofill from './generated/webdriver-bidi-autofill.js';
import * as WebDriverBidiBluetooth from './generated/webdriver-bidi-bluetooth.js';
import * as WebDriverBidiPermissions from './generated/webdriver-bidi-permissions.js';
import * as WebDriverBidiUAClientHints from './generated/webdriver-bidi-ua-client-hints.js';
import * as WebDriverBidiDigitalCredentials from './generated/webdriver-bidi-digital-credentials.js';
import * as WebDriverBidi from './generated/webdriver-bidi.js';

export function parseObject<T extends ZodType<object>>(
  obj: unknown,
  schema: T,
): Protocol.ChromiumBidi.WithGoogParams<z.infer<T>> {
  const parseResult = schema.safeParse(obj);
  if (parseResult.success) {
    // Move `goog:`-prefixed extension attributes stripped by Zod into
    // `goog:params` with the `goog:` prefix stripped.
    const googParams =
      typeof obj === 'object' && obj !== null
        ? Object.fromEntries(
            Object.entries(obj)
              .filter(([key]) => key.startsWith('goog:'))
              .map(([key, value]) => [key.slice('goog:'.length), value]),
          )
        : {};
    return {
      ...parseResult.data,
      'goog:params': googParams,
    };
  }
  const errorMessage = parseResult.error.issues
    .map(
      (e) =>
        `${e.message} in ` +
        `${e.path.map((p: unknown) => JSON.stringify(p)).join('/')}.`,
    )
    .join(' ');

  throw new InvalidArgumentException(errorMessage);
}

/** @see https://w3c.github.io/webdriver-bidi/#module-browser */
export namespace Browser {
  // keep-sorted start block=yes
  export function parseCreateUserContextParameters(
    params: unknown,
  ): Protocol.Browser.CreateUserContextParameters {
    // Work around of `cddlconv` https://github.com/google/cddlconv/issues/19.
    return parseObject(
      params,
      WebDriverBidi.Browser.CreateUserContextParametersSchema,
    ) as Protocol.Browser.CreateUserContextParameters;
  }
  export function parseRemoveUserContextParameters(
    params: unknown,
  ): Protocol.Browser.RemoveUserContextParameters {
    return parseObject(
      params,
      WebDriverBidi.Browser.RemoveUserContextParametersSchema,
    );
  }
  export function parseSetClientWindowStateParameters(
    params: unknown,
  ): Protocol.Browser.SetClientWindowStateParameters {
    return parseObject(
      params,
      WebDriverBidi.Browser.SetClientWindowStateParametersSchema,
    );
  }
  export function parseSetDownloadBehaviorParameters(
    params: unknown,
  ): Protocol.Browser.SetDownloadBehaviorParameters {
    return parseObject(
      params,
      WebDriverBidi.Browser.SetDownloadBehaviorParametersSchema,
    ) as Protocol.Browser.SetDownloadBehaviorParameters;
  }
  // keep-sorted end
}

/** @see https://w3c.github.io/webdriver-bidi/#module-network */
export namespace Network {
  // keep-sorted start block=yes

  export function parseAddDataCollectorParameters(params: unknown) {
    // Work around of `cddlconv` https://github.com/google/cddlconv/issues/19.
    return parseObject(
      params,
      WebDriverBidi.Network.AddDataCollectorParametersSchema,
    ) as Protocol.Network.AddDataCollectorParameters;
  }
  export function parseAddInterceptParameters(params: unknown) {
    // Work around of `cddlconv` https://github.com/google/cddlconv/issues/19.
    return parseObject(
      params,
      WebDriverBidi.Network.AddInterceptParametersSchema,
    ) as Protocol.Network.AddInterceptParameters;
  }
  export function parseContinueRequestParameters(
    params: unknown,
  ): Protocol.Network.ContinueRequestParameters {
    return parseObject(
      params,
      WebDriverBidi.Network.ContinueRequestParametersSchema,
    );
  }
  export function parseContinueResponseParameters(params: unknown) {
    // TODO: remove cast after https://github.com/google/cddlconv/issues/19 is fixed.
    return parseObject(
      params,
      WebDriverBidi.Network.ContinueResponseParametersSchema,
    ) as Protocol.Network.ContinueResponseParameters;
  }
  export function parseContinueWithAuthParameters(
    params: unknown,
  ): Protocol.Network.ContinueWithAuthParameters {
    return parseObject(
      params,
      WebDriverBidi.Network.ContinueWithAuthParametersSchema,
    );
  }
  export function parseDisownDataParameters(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Network.DisownDataParametersSchema,
    ) as Protocol.Network.DisownDataParameters;
  }
  export function parseFailRequestParameters(
    params: unknown,
  ): Protocol.Network.FailRequestParameters {
    return parseObject(
      params,
      WebDriverBidi.Network.FailRequestParametersSchema,
    );
  }
  export function parseGetDataParameters(params: unknown) {
    // Work around of `cddlconv` https://github.com/google/cddlconv/issues/19.
    return parseObject(
      params,
      WebDriverBidi.Network.GetDataParametersSchema,
    ) as Protocol.Network.GetDataParameters;
  }
  export function parseProvideResponseParameters(params: unknown) {
    // Work around of `cddlconv` https://github.com/google/cddlconv/issues/19.
    return parseObject(
      params,
      WebDriverBidi.Network.ProvideResponseParametersSchema,
    ) as Protocol.Network.ProvideResponseParameters;
  }
  export function parseRemoveDataCollectorParameters(params: unknown) {
    // Work around of `cddlconv` https://github.com/google/cddlconv/issues/19.
    return parseObject(
      params,
      WebDriverBidi.Network.RemoveDataCollectorParametersSchema,
    ) as Protocol.Network.RemoveDataCollectorParameters;
  }
  export function parseRemoveInterceptParameters(
    params: unknown,
  ): Protocol.Network.RemoveInterceptParameters {
    return parseObject(
      params,
      WebDriverBidi.Network.RemoveInterceptParametersSchema,
    );
  }
  export function parseSetCacheBehaviorParameters(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Network.SetCacheBehaviorParametersSchema,
    ) as Protocol.Network.SetCacheBehaviorParameters;
  }
  export function parseSetExtraHeadersParameters(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Network.SetExtraHeadersParametersSchema,
    ) as Protocol.Network.SetExtraHeadersParameters;
  }
  // keep-sorted end
}

/** @see https://w3c.github.io/webdriver-bidi/#module-script */
export namespace Script {
  // keep-sorted start block=yes

  export function parseAddPreloadScriptParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Script.AddPreloadScriptParametersSchema,
    ) as Protocol.Script.AddPreloadScriptParameters;
  }
  export function parseCallFunctionParams(
    params: unknown,
  ): Protocol.ChromiumBidi.WithGoogParams<Protocol.Script.CallFunctionParameters> {
    return parseObject(
      params,
      WebDriverBidi.Script.CallFunctionParametersSchema,
    ) as Protocol.ChromiumBidi.WithGoogParams<Protocol.Script.CallFunctionParameters>;
  }
  export function parseDisownParams(
    params: unknown,
  ): Protocol.Script.DisownParameters {
    return parseObject(params, WebDriverBidi.Script.DisownParametersSchema);
  }
  export function parseEvaluateParams(
    params: unknown,
  ): Protocol.ChromiumBidi.WithGoogParams<Protocol.Script.EvaluateParameters> {
    return parseObject(
      params,
      WebDriverBidi.Script.EvaluateParametersSchema,
    ) as Protocol.ChromiumBidi.WithGoogParams<Protocol.Script.EvaluateParameters>;
  }
  export function parseGetRealmsParams(
    params: unknown,
  ): Protocol.Script.GetRealmsParameters {
    return parseObject(params, WebDriverBidi.Script.GetRealmsParametersSchema);
  }
  export function parseRemovePreloadScriptParams(
    params: unknown,
  ): Protocol.Script.RemovePreloadScriptParameters {
    return parseObject(
      params,
      WebDriverBidi.Script.RemovePreloadScriptParametersSchema,
    );
  }
  // keep-sorted end
}

/** @see https://w3c.github.io/webdriver-bidi/#module-browsingContext */
export namespace BrowsingContext {
  // keep-sorted start block=yes

  export function parseActivateParams(
    params: unknown,
  ): Protocol.BrowsingContext.ActivateParameters {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.ActivateParametersSchema,
    );
  }
  export function parseCaptureScreenshotParams(
    params: unknown,
  ): Protocol.BrowsingContext.CaptureScreenshotParameters {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.CaptureScreenshotParametersSchema,
    );
  }
  export function parseCloseParams(
    params: unknown,
  ): Protocol.BrowsingContext.CloseParameters {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.CloseParametersSchema,
    );
  }
  export function parseCreateParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.CreateParametersSchema,
    ) as Protocol.BrowsingContext.CreateParameters;
  }
  export function parseGetTreeParams(
    params: unknown,
  ): Protocol.BrowsingContext.GetTreeParameters {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.GetTreeParametersSchema,
    );
  }
  export function parseHandleUserPromptParameters(
    params: unknown,
  ): Protocol.BrowsingContext.HandleUserPromptParameters {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.HandleUserPromptParametersSchema,
    );
  }
  export function parseLocateNodesParams(
    params: unknown,
  ): Protocol.BrowsingContext.LocateNodesParameters {
    // TODO: remove cast after https://github.com/google/cddlconv/issues/19 is fixed.
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.LocateNodesParametersSchema,
    ) as Protocol.BrowsingContext.LocateNodesParameters;
  }
  export function parseNavigateParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.NavigateParametersSchema,
    ) as Protocol.BrowsingContext.NavigateParameters;
  }
  export function parsePrintParams(
    params: unknown,
  ): Protocol.BrowsingContext.PrintParameters {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.PrintParametersSchema,
    );
  }
  export function parseReloadParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.ReloadParametersSchema,
    ) as Protocol.BrowsingContext.ReloadParameters;
  }
  export function parseSetBypassCspParams(
    params: unknown,
  ): Protocol.BrowsingContext.SetBypassCspParameters {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.SetBypassCspParametersSchema,
    ) as Protocol.BrowsingContext.SetBypassCspParameters;
  }
  export function parseSetViewportParams(
    params: unknown,
  ): Protocol.BrowsingContext.SetViewportParameters {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.SetViewportParametersSchema,
    ) as Protocol.BrowsingContext.SetViewportParameters;
  }
  export function parseStartScreencastParams(
    params: unknown,
  ): Protocol.BrowsingContext.StartScreencastParameters {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.StartScreencastParametersSchema,
    );
  }
  export function parseStopScreencastParams(
    params: unknown,
  ): Protocol.BrowsingContext.StopScreencastParameters {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.StopScreencastParametersSchema,
    );
  }
  export function parseTraverseHistoryParams(
    params: unknown,
  ): Protocol.BrowsingContext.TraverseHistoryParameters {
    return parseObject(
      params,
      WebDriverBidi.BrowsingContext.TraverseHistoryParametersSchema,
    );
  }
  // keep-sorted end
}

/** @see https://w3c.github.io/webdriver-bidi/#module-session */
export namespace Session {
  // keep-sorted start block=yes

  export function parseSubscribeParams(
    params: unknown,
  ): Protocol.Session.SubscribeParameters {
    return parseObject(
      params,
      WebDriverBidi.Session.SubscribeParametersSchema,
    ) as Protocol.Session.SubscribeParameters;
  }
  export function parseUnsubscribeParams(
    params: unknown,
  ): Protocol.Session.UnsubscribeParameters {
    if (params && typeof params === 'object' && 'subscriptions' in params) {
      return parseObject(
        params,
        WebDriverBidi.Session.UnsubscribeByIdRequestSchema,
      ) as Protocol.Session.UnsubscribeParameters;
    }
    return parseObject(
      params,
      WebDriverBidi.Session.UnsubscribeParametersSchema,
    ) as Protocol.Session.UnsubscribeParameters;
  }
  // keep-sorted end
}

export namespace Emulation {
  // keep-sorted start block=yes

  export function parseSetClientHintsOverrideParams(params: unknown) {
    const SetClientHintsOverrideParametersSchema = z.object({
      clientHints: z.union([
        WebDriverBidiUAClientHints.UserAgentClientHints
          .ClientHintsMetadataSchema,
        z.null(),
      ]),
      contexts: z.array(z.string()).min(1).optional(),
      userContexts: z.array(z.string()).min(1).optional(),
    });
    return parseObject(
      params,
      SetClientHintsOverrideParametersSchema,
    ) as Protocol.UAClientHints.UserAgentClientHints.SetClientHintsOverrideCommand['params'];
  }
  export function parseSetForcedColorsModeThemeOverrideParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetForcedColorsModeThemeOverrideParametersSchema,
    ) as Protocol.Emulation.SetForcedColorsModeThemeOverrideParameters;
  }
  export function parseSetGeolocationOverrideParams(params: unknown) {
    if ('coordinates' in (params as object) && 'error' in (params as object)) {
      // Zod picks the first matching parameter omitting the other. In this case, the
      // `parseObject` will remove `error` from the params. However, specification
      // requires to throw an exception.
      throw new InvalidArgumentException(
        'Coordinates and error cannot be set at the same time',
      );
    }
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetGeolocationOverrideParametersSchema,
    ) as Protocol.Emulation.SetGeolocationOverrideParameters;
  }
  export function parseSetLocaleOverrideParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetLocaleOverrideParametersSchema,
    ) as Protocol.Emulation.SetLocaleOverrideParameters;
  }
  export function parseSetMediaFeaturesOverrideParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetMediaFeaturesOverrideParametersSchema,
    ) as Protocol.Emulation.SetMediaFeaturesOverrideParameters;
  }
  export function parseSetNetworkConditionsParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetNetworkConditionsParametersSchema,
    ) as Protocol.Emulation.SetNetworkConditionsParameters;
  }
  export function parseSetScreenOrientationOverrideParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetScreenOrientationOverrideParametersSchema,
    ) as Protocol.Emulation.SetScreenOrientationOverrideParameters;
  }
  export function parseSetScreenSettingsOverrideParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetScreenSettingsOverrideParametersSchema,
    ) as Protocol.Emulation.SetScreenSettingsOverrideParameters;
  }
  export function parseSetScriptingEnabledParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetScriptingEnabledParametersSchema,
    ) as Protocol.Emulation.SetScriptingEnabledParameters;
  }
  export function parseSetScrollbarTypeOverrideParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetScrollbarTypeOverrideParametersSchema,
    ) as Protocol.Emulation.SetScrollbarTypeOverrideParameters;
  }
  export function parseSetTextLayoutModeOverrideParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetTextLayoutModeOverrideParametersSchema,
    ) as Protocol.Emulation.SetTextLayoutModeOverrideParameters;
  }
  export function parseSetTimezoneOverrideParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetTimezoneOverrideParametersSchema,
    ) as Protocol.Emulation.SetTimezoneOverrideParameters;
  }
  export function parseSetTouchOverrideParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetTouchOverrideParametersSchema,
    ) as Protocol.Emulation.SetTouchOverrideParameters;
  }
  export function parseSetUserAgentOverrideParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetUserAgentOverrideParametersSchema,
    ) as Protocol.Emulation.SetUserAgentOverrideParameters;
  }
  export function parseSetViewportMetaOverrideParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Emulation.SetViewportMetaOverrideParametersSchema,
    ) as Protocol.Emulation.SetViewportMetaOverrideParameters;
  }
  // keep-sorted end
}

export namespace Input {
  // keep-sorted start block=yes

  export function parsePerformActionsParams(params: unknown) {
    return parseObject(
      params,
      WebDriverBidi.Input.PerformActionsParametersSchema,
    ) as Protocol.Input.PerformActionsParameters;
  }
  export function parseReleaseActionsParams(
    params: unknown,
  ): Protocol.Input.ReleaseActionsParameters {
    return parseObject(
      params,
      WebDriverBidi.Input.ReleaseActionsParametersSchema,
    );
  }
  export function parseSetFilesParams(
    params: unknown,
  ): Protocol.Input.SetFilesParameters {
    return parseObject(params, WebDriverBidi.Input.SetFilesParametersSchema);
  }

  // keep-sorted end
}

export namespace Storage {
  // keep-sorted start block=yes

  export function parseDeleteCookiesParams(params: unknown) {
    // Work around of `cddlconv` https://github.com/google/cddlconv/issues/19.
    // The generated schema `SameSiteSchema` in `src/protocol-parser/webdriver-bidi.ts` is
    // of type `"none" | "strict" | "lax"` which is not assignable to generated enum
    // `SameSite` in `src/protocol/webdriver-bidi.ts`.
    // TODO: remove cast after https://github.com/google/cddlconv/issues/19 is fixed.
    return parseObject(
      params,
      WebDriverBidi.Storage.DeleteCookiesParametersSchema,
    ) as Protocol.Storage.DeleteCookiesParameters;
  }
  export function parseGetCookiesParams(params: unknown) {
    // Work around of `cddlconv` https://github.com/google/cddlconv/issues/19.
    // The generated schema `SameSiteSchema` in `src/protocol-parser/webdriver-bidi.ts` is
    // of type `"none" | "strict" | "lax"` which is not assignable to generated enum
    // `SameSite` in `src/protocol/webdriver-bidi.ts`.
    // TODO: remove cast after https://github.com/google/cddlconv/issues/19 is fixed.
    return parseObject(
      params,
      WebDriverBidi.Storage.GetCookiesParametersSchema,
    ) as Protocol.Storage.GetCookiesParameters;
  }
  export function parseSetCookieParams(params: unknown) {
    // Work around of `cddlconv` https://github.com/google/cddlconv/issues/19.
    // The generated schema `SameSiteSchema` in `src/protocol-parser/webdriver-bidi.ts` is
    // of type `"none" | "strict" | "lax"` which is not assignable to generated enum
    // `SameSite` in `src/protocol/webdriver-bidi.ts`.
    // TODO: remove cast after https://github.com/google/cddlconv/issues/19 is fixed.
    return parseObject(
      params,
      WebDriverBidi.Storage.SetCookieParametersSchema,
    ) as Protocol.Storage.SetCookieParameters;
  }
  // keep-sorted end
}

/** @see `src/protocol/goog.cddl` */
export namespace GoogCdp {
  // keep-sorted start block=yes

  export function parseGetSessionRequest(
    params: unknown,
  ): Protocol.GoogCdp.GetSessionParameters {
    return parseObject(
      params,
      WebDriverBidiGoog.GoogCdp.GetSessionParametersSchema,
    );
  }
  export function parseResolveRealmRequest(
    params: unknown,
  ): Protocol.GoogCdp.ResolveRealmParameters {
    return parseObject(
      params,
      WebDriverBidiGoog.GoogCdp.ResolveRealmParametersSchema,
    );
  }
  export function parseSendCommandRequest(
    params: unknown,
  ): Protocol.GoogCdp.SendCommandParameters {
    return parseObject(
      params,
      WebDriverBidiGoog.GoogCdp.SendCommandParametersSchema,
    );
  }
  // keep-sorted end
}

/** @see `src/protocol/goog.cddl` */
export namespace GoogBrowsingContext {
  // keep-sorted start block=yes

  export function parseGetAccessibilityTreeParams(
    params: unknown,
  ): Protocol.GoogBrowsingContext.GetAccessibilityTreeParameters {
    return parseObject(
      params,
      WebDriverBidiGoog.GoogBrowsingContext
        .GetAccessibilityTreeParametersSchema,
    );
  }
  // keep-sorted end
}

/** @see `src/protocol/goog.cddl` */
export namespace GoogSession {
  // keep-sorted start block=yes

  export function parseRequestAccessRequest(
    params: unknown,
  ): Protocol.GoogSession.RequestAccessParameters {
    return parseObject(
      params,
      WebDriverBidiGoog.GoogSession.RequestAccessParametersSchema,
    ) as Protocol.GoogSession.RequestAccessParameters;
  }
  export function parseRevokeAccessRequest(
    params: unknown,
  ): Protocol.GoogSession.RevokeAccessParameters {
    return parseObject(
      params,
      WebDriverBidiGoog.GoogSession.RevokeAccessParametersSchema,
    ) as Protocol.GoogSession.RevokeAccessParameters;
  }
  // keep-sorted end
}

/** @see `src/protocol/goog.cddl` */
export namespace GoogWebmcp {
  // keep-sorted start block=yes
  export function parseCancelInvocationParams(
    params: unknown,
  ): Protocol.GoogWebmcp.CancelInvocationParameters {
    return parseObject(
      params,
      WebDriverBidiGoog.GoogWebmcp.CancelInvocationParametersSchema,
    );
  }
  export function parseGetToolsParams(
    params: unknown,
  ): Protocol.GoogWebmcp.GetToolsParameters {
    return parseObject(
      params,
      WebDriverBidiGoog.GoogWebmcp.GetToolsParametersSchema,
    );
  }
  export function parseInvokeToolParams(
    params: unknown,
  ): Protocol.GoogWebmcp.InvokeToolParameters {
    return parseObject(
      params,
      WebDriverBidiGoog.GoogWebmcp.InvokeToolParametersSchema,
    );
  }
  // keep-sorted end
}

export namespace Permissions {
  // keep-sorted start block=yes

  export function parseSetPermissionsParams(
    params: unknown,
  ): Protocol.Permissions.SetPermissionParameters {
    return {
      // TODO: remove once "goog:" attributes are not needed.
      ...(params as object),
      ...(parseObject(
        params,
        WebDriverBidiPermissions.Permissions.SetPermissionParametersSchema,
      ) as Protocol.Permissions.SetPermissionParameters),
    };
  }
  // keep-sorted end
}

// TODO(https://crbug.com/40265040): Switch to the generated schema once
// https://github.com/whatwg/bluetooth/pull/672 merges.
// Kept outside `generated/` so `tools/update_bidi_types.py` does not drop it.
const SimulateGattMtuChangeParametersSchema = z.object({
  // Target browsing context ID.
  context: z.string(),
  // Simulated peripheral address.
  address: z.string(),
  // Proposed CDDL defines `mtu` as `uint`.
  mtu: z.number().int().nonnegative(),
});

export namespace Bluetooth {
  // keep-sorted start block=yes

  export function parseDisableSimulationParameters(
    params: unknown,
  ): Protocol.Bluetooth.DisableSimulationParameters {
    return parseObject(
      params,
      WebDriverBidiBluetooth.Bluetooth.DisableSimulationParametersSchema,
    ) as Protocol.Bluetooth.DisableSimulationParameters;
  }
  export function parseHandleRequestDevicePromptParams(
    params: unknown,
  ): Protocol.Bluetooth.HandleRequestDevicePromptParameters {
    return parseObject(
      params,
      WebDriverBidiBluetooth.Bluetooth
        .HandleRequestDevicePromptParametersSchema,
    ) as Protocol.Bluetooth.HandleRequestDevicePromptParameters;
  }
  export function parseSimulateAdapterParams(
    params: unknown,
  ): Protocol.Bluetooth.SimulateAdapterParameters {
    return parseObject(
      params,
      WebDriverBidiBluetooth.Bluetooth.SimulateAdapterParametersSchema,
    ) as Protocol.Bluetooth.SimulateAdapterParameters;
  }
  export function parseSimulateAdvertisementParams(
    params: unknown,
  ): Protocol.Bluetooth.SimulateAdvertisementParameters {
    return parseObject(
      params,
      WebDriverBidiBluetooth.Bluetooth.SimulateAdvertisementParametersSchema,
    ) as Protocol.Bluetooth.SimulateAdvertisementParameters;
  }
  export function parseSimulateCharacteristicParams(
    params: unknown,
  ): Protocol.Bluetooth.SimulateCharacteristicParameters {
    return parseObject(
      params,
      WebDriverBidiBluetooth.Bluetooth.SimulateCharacteristicParametersSchema,
    ) as Protocol.Bluetooth.SimulateCharacteristicParameters;
  }
  export function parseSimulateCharacteristicResponseParams(
    params: unknown,
  ): Protocol.Bluetooth.SimulateCharacteristicResponseParameters {
    return parseObject(
      params,
      WebDriverBidiBluetooth.Bluetooth
        .SimulateCharacteristicResponseParametersSchema,
    ) as Protocol.Bluetooth.SimulateCharacteristicResponseParameters;
  }
  export function parseSimulateDescriptorParams(
    params: unknown,
  ): Protocol.Bluetooth.SimulateDescriptorParameters {
    return parseObject(
      params,
      WebDriverBidiBluetooth.Bluetooth.SimulateDescriptorParametersSchema,
    ) as Protocol.Bluetooth.SimulateDescriptorParameters;
  }
  export function parseSimulateDescriptorResponseParams(
    params: unknown,
  ): Protocol.Bluetooth.SimulateDescriptorResponseParameters {
    return parseObject(
      params,
      WebDriverBidiBluetooth.Bluetooth
        .SimulateDescriptorResponseParametersSchema,
    ) as Protocol.Bluetooth.SimulateDescriptorResponseParameters;
  }
  export function parseSimulateGattConnectionResponseParams(
    params: unknown,
  ): Protocol.Bluetooth.SimulateGattConnectionResponseParameters {
    return parseObject(
      params,
      WebDriverBidiBluetooth.Bluetooth
        .SimulateGattConnectionResponseParametersSchema,
    ) as Protocol.Bluetooth.SimulateGattConnectionResponseParameters;
  }
  export function parseSimulateGattDisconnectionParams(
    params: unknown,
  ): Protocol.Bluetooth.SimulateGattDisconnectionParameters {
    return parseObject(
      params,
      WebDriverBidiBluetooth.Bluetooth
        .SimulateGattDisconnectionParametersSchema,
    ) as Protocol.Bluetooth.SimulateGattDisconnectionParameters;
  }
  export function parseSimulateGattMtuChangeParams(
    params: unknown,
  ): Protocol.Bluetooth.SimulateGattMtuChangeParameters {
    // Use the local schema until upstream CDDL includes this command.
    return parseObject(
      params,
      SimulateGattMtuChangeParametersSchema,
    ) as Protocol.Bluetooth.SimulateGattMtuChangeParameters;
  }
  export function parseSimulatePreconnectedPeripheralParams(
    params: unknown,
  ): Protocol.Bluetooth.SimulatePreconnectedPeripheralParameters {
    return parseObject(
      params,
      WebDriverBidiBluetooth.Bluetooth
        .SimulatePreconnectedPeripheralParametersSchema,
    ) as Protocol.Bluetooth.SimulatePreconnectedPeripheralParameters;
  }
  export function parseSimulateServiceParams(
    params: unknown,
  ): Protocol.Bluetooth.SimulateServiceParameters {
    return parseObject(
      params,
      WebDriverBidiBluetooth.Bluetooth.SimulateServiceParametersSchema,
    ) as Protocol.Bluetooth.SimulateServiceParameters;
  }
  // keep-sorted end
}

export namespace DigitalCredentials {
  export function parseSetVirtualWalletBehaviorParams(
    params: unknown,
  ): Protocol.DigitalCredentials.SetVirtualWalletBehaviorParameters {
    return parseObject(
      params,
      WebDriverBidiDigitalCredentials.DigitalCredentials
        .SetVirtualWalletBehaviorParametersSchema,
    ) as Protocol.DigitalCredentials.SetVirtualWalletBehaviorParameters;
  }
}

/** @see https://wicg.github.io/autofill-event/#webdriver-bidi-module */
export namespace Autofill {
  // keep-sorted start block=yes
  export function parseTriggerParams(
    params: unknown,
  ): Protocol.Autofill.TriggerParameters {
    return parseObject(
      params,
      WebDriverBidiAutofill.Autofill.TriggerParametersSchema,
    ) as Protocol.Autofill.TriggerParameters;
  }
  // keep-sorted end
}

/** @see https://w3c.github.io/webdriver-bidi/#module-webExtension */
export namespace WebModule {
  // keep-sorted start block=yes

  export function parseInstallParams(
    params: unknown,
  ): Protocol.WebExtension.InstallParameters {
    return parseObject(
      params,
      WebDriverBidi.WebExtension.InstallParametersSchema,
    );
  }
  export function parseUninstallParams(
    params: unknown,
  ): Protocol.WebExtension.UninstallParameters {
    return parseObject(
      params,
      WebDriverBidi.WebExtension.UninstallParametersSchema,
    );
  }
  // keep-sorted end
}
