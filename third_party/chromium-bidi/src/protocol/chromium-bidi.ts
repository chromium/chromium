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

import type * as Cdp from './cdp.js';
import type {
  GoogCommand,
  GoogResult,
  GoogSession as WebDriverBidiGoogSession,
  GoogWebmcp as WebDriverBidiGoogWebmcp,
} from './generated/goog.js';
import type * as WebDriverBidiAutofill from './generated/webdriver-bidi-autofill.js';
// Import via `bluetooth.ts` so `Command` includes pending unmerged commands.
import type * as WebDriverBidiBluetooth from './bluetooth.js';
import type * as WebDriverBidiSpeculation from './generated/webdriver-bidi-nav-speculation.ts';
import type * as WebDriverBidiPermissions from './generated/webdriver-bidi-permissions.js';
import type * as WebDriverBidiUAClientHints from './generated/webdriver-bidi-ua-client-hints.js';
import type * as WebDriverBidiDigitalCredentials from './generated/webdriver-bidi-digital-credentials.js';
import type * as WebDriverBidi from './generated/webdriver-bidi.js';

export type EventNames =
  // keep-sorted start
  | CdpEvent['method']
  | `${BiDiModule}`
  | `${Bluetooth.EventNames}`
  | `${BrowsingContext.EventNames}`
  | `${GoogSession.EventNames}`
  | `${GoogWebmcp.EventNames}`
  | `${Input.EventNames}`
  | `${Log.EventNames}`
  | `${Network.EventNames}`
  | `${Script.EventNames}`
  | `${Speculation.EventNames}`;
// keep-sorted end

export enum BiDiModule {
  // keep-sorted start
  Bluetooth = 'bluetooth',
  Browser = 'browser',
  BrowsingContext = 'browsingContext',
  Cdp = 'goog:cdp',
  Input = 'input',
  Log = 'log',
  Network = 'network',
  Script = 'script',
  Session = 'session',
  Speculation = 'speculation',
  WebMcp = 'goog:webmcp',
  // keep-sorted end
}

export namespace Script {
  export enum EventNames {
    // keep-sorted start
    Message = 'script.message',
    RealmCreated = 'script.realmCreated',
    RealmDestroyed = 'script.realmDestroyed',
    // keep-sorted end
  }
}

export namespace Log {
  export enum EventNames {
    LogEntryAdded = 'log.entryAdded',
  }
}

export namespace BrowsingContext {
  export enum EventNames {
    // keep-sorted start
    ContextCreated = 'browsingContext.contextCreated',
    ContextDestroyed = 'browsingContext.contextDestroyed',
    DomContentLoaded = 'browsingContext.domContentLoaded',
    DownloadEnd = 'browsingContext.downloadEnd',
    DownloadWillBegin = 'browsingContext.downloadWillBegin',
    FragmentNavigated = 'browsingContext.fragmentNavigated',
    HistoryUpdated = 'browsingContext.historyUpdated',
    Load = 'browsingContext.load',
    NavigationAborted = 'browsingContext.navigationAborted',
    NavigationCommitted = 'browsingContext.navigationCommitted',
    NavigationFailed = 'browsingContext.navigationFailed',
    NavigationStarted = 'browsingContext.navigationStarted',
    UserPromptClosed = 'browsingContext.userPromptClosed',
    UserPromptOpened = 'browsingContext.userPromptOpened',
    // keep-sorted end
  }
}

export namespace Input {
  export enum EventNames {
    // keep-sorted start
    FileDialogOpened = 'input.fileDialogOpened',
    // keep-sorted end
  }
}

export namespace Network {
  export enum EventNames {
    // keep-sorted start
    AuthRequired = 'network.authRequired',
    BeforeRequestSent = 'network.beforeRequestSent',
    FetchError = 'network.fetchError',
    ResponseCompleted = 'network.responseCompleted',
    ResponseStarted = 'network.responseStarted',
    // keep-sorted end
  }
}

export namespace Bluetooth {
  export enum EventNames {
    RequestDevicePromptUpdated = 'bluetooth.requestDevicePromptUpdated',
    GattConnectionAttempted = 'bluetooth.gattConnectionAttempted',
    CharacteristicEventGenerated = 'bluetooth.characteristicEventGenerated',
    DescriptorEventGenerated = 'bluetooth.descriptorEventGenerated',
  }
}

export namespace Speculation {
  export enum EventNames {
    PrefetchStatusUpdated = 'speculation.prefetchStatusUpdated',
  }
}

export namespace GoogSession {
  export enum EventNames {
    Changed = 'goog:session.changed',
  }
}

export namespace GoogWebmcp {
  export enum EventNames {
    // keep-sorted start
    ToolInvoked = 'goog:webmcp.toolInvoked',
    ToolResponded = 'goog:webmcp.toolResponded',
    ToolsAdded = 'goog:webmcp.toolsAdded',
    ToolsRemoved = 'goog:webmcp.toolsRemoved',
    // keep-sorted end
  }
}

type ExternalSpecCommand<T> = {
  // id is defined by the main WebDriver BiDi spec and extension specs do
  // not re-define it. Therefore, it's not part of generated types.
  id: WebDriverBidi.JsUint;
} & T;

type ExternalSpecEvent<T> = {
  // type is defined by the main WebDriver BiDi spec and extension specs do
  // not re-define it. Therefore, it's not part of generated types.
  type: 'event';
} & T &
  WebDriverBidi.Extensible;

export type Command = (
  | WebDriverBidi.Command
  | ExternalSpecCommand<GoogCommand>
  | ExternalSpecCommand<WebDriverBidiPermissions.PermissionsCommand>
  | ExternalSpecCommand<WebDriverBidiBluetooth.BluetoothCommand>
  | ExternalSpecCommand<WebDriverBidiUAClientHints.UserAgentClientHintsCommand>
  | ExternalSpecCommand<WebDriverBidiDigitalCredentials.DigitalCredentials.SetVirtualWalletBehavior>
  | ExternalSpecCommand<WebDriverBidiAutofill.AutofillCommand>
) & {'goog:channel'?: GoogChannel};

export type CommandResponse = WebDriverBidi.CommandResponse;

export type CdpEvent = ExternalSpecEvent<Cdp.EventData>;

export type BluetoothEvent =
  | ExternalSpecEvent<WebDriverBidiBluetooth.Bluetooth.RequestDevicePromptUpdated>
  | ExternalSpecEvent<WebDriverBidiBluetooth.Bluetooth.GattConnectionAttempted>
  | ExternalSpecEvent<WebDriverBidiBluetooth.Bluetooth.CharacteristicEventGenerated>
  | ExternalSpecEvent<WebDriverBidiBluetooth.Bluetooth.DescriptorEventGenerated>;

export type GoogSessionEvent =
  ExternalSpecEvent<WebDriverBidiGoogSession.Changed>;

export type SpeculationEvent =
  ExternalSpecEvent<WebDriverBidiSpeculation.Speculation.PrefetchStatusUpdated>;

export type GoogWebmcpEvent =
  | ExternalSpecEvent<WebDriverBidiGoogWebmcp.ToolInvoked>
  | ExternalSpecEvent<WebDriverBidiGoogWebmcp.ToolResponded>
  | ExternalSpecEvent<WebDriverBidiGoogWebmcp.ToolsAdded>
  | ExternalSpecEvent<WebDriverBidiGoogWebmcp.ToolsRemoved>;

export type Event =
  | WebDriverBidi.Event
  | CdpEvent
  | BluetoothEvent
  | GoogSessionEvent
  | GoogWebmcpEvent
  | SpeculationEvent;

// Subscribable event and module names. `goog:session.changed` is intentionally
// omitted because it is always delivered to restricted sessions without
// `session.subscribe`.
export const EVENT_NAMES: Set<string> = new Set([
  // keep-sorted start
  ...Object.values(BiDiModule),
  ...Object.values(Bluetooth.EventNames),
  ...Object.values(BrowsingContext.EventNames),
  ...Object.values(GoogWebmcp.EventNames),
  ...Object.values(Input.EventNames),
  ...Object.values(Log.EventNames),
  ...Object.values(Network.EventNames),
  ...Object.values(Script.EventNames),
  ...Object.values(Speculation.EventNames),
  // keep-sorted end
]);

export type ResultData = WebDriverBidi.ResultData | GoogResult;

export type GoogChannel = string | null;

export type WithGoogParams<T> = T & {
  'goog:params'?: Record<string, unknown>;
};

export type Message = (
  | WebDriverBidi.Message
  | CdpEvent
  | BluetoothEvent
  | GoogSessionEvent
  | GoogWebmcpEvent
  | SpeculationEvent
) & {
  'goog:channel'?: GoogChannel;
};
