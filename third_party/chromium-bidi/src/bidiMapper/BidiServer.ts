/**
 * Copyright 2021 Google LLC.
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

import type {CdpClient} from '../cdp/CdpClient.js';
import type {CdpConnection} from '../cdp/CdpConnection.js';
import type {Browser, ChromiumBidi} from '../protocol/protocol.js';
import {EventEmitter} from '../utils/EventEmitter.js';
import {type LoggerFn, LogType} from '../utils/log.js';
import {ProcessingQueue} from '../utils/ProcessingQueue.js';
import type {Result} from '../utils/result.js';

import type {BidiCommandParameterParser} from './BidiParser.js';
import type {BidiTransport} from './BidiTransport.js';
import {CommandProcessor, CommandProcessorEvents} from './CommandProcessor.js';
import type {MapperOptions} from './MapperOptions.js';
import {BluetoothProcessor} from './modules/bluetooth/BluetoothProcessor.js';
import {ContextConfigStorage} from './modules/browser/ContextConfigStorage.js';
import {UserContextStorage} from './modules/browser/UserContextStorage.js';
import {CdpTargetManager} from './modules/cdp/CdpTargetManager.js';
import {BrowsingContextStorage} from './modules/context/BrowsingContextStorage.js';
import {NetworkStorage} from './modules/network/NetworkStorage.js';
import {PreloadScriptStorage} from './modules/script/PreloadScriptStorage.js';
import {RealmStorage} from './modules/script/RealmStorage.js';
import {type AclHandler, AclManager} from './modules/session/AclManager.js';
import {
  EventManager,
  EventManagerEvents,
} from './modules/session/EventManager.js';
import {SpeculationProcessor} from './modules/speculation/SpeculationProcessor.js';
import {DigitalCredentialsProcessor} from './modules/digitalCredentials/DigitalCredentialsProcessor.js';
import {WebMcpProcessor} from './modules/webmcp/WebMcpProcessor.js';
import {OutgoingMessage} from './OutgoingMessage.js';

interface BidiServerEvent extends Record<string | symbol, unknown> {
  close: void;
  message: ChromiumBidi.Command;
}

export class BidiServer extends EventEmitter<BidiServerEvent> {
  #messageQueue: ProcessingQueue<OutgoingMessage>;
  #transport: BidiTransport;
  #commandProcessor: CommandProcessor;
  #eventManager: EventManager;

  #browsingContextStorage = new BrowsingContextStorage();
  #realmStorage = new RealmStorage();
  #preloadScriptStorage = new PreloadScriptStorage();
  #bluetoothProcessor: BluetoothProcessor;
  #speculationProcessor: SpeculationProcessor;
  #digitalCredentialsProcessor: DigitalCredentialsProcessor;
  #webMcpProcessor: WebMcpProcessor;

  #logger?: LoggerFn;
  #isClosed = false;

  #handleIncomingMessage = (message: ChromiumBidi.Command) => {
    if (this.#isClosed) {
      return;
    }
    void this.#commandProcessor.processCommand(message).catch((error) => {
      this.#logger?.(LogType.debugError)?.(error);
    });
  };

  #processOutgoingMessage = async (messageEntry: OutgoingMessage) => {
    if (this.#isClosed) {
      return;
    }
    const message = messageEntry.message;

    if (messageEntry.googChannel !== null) {
      message['goog:channel'] = messageEntry.googChannel;
    }

    await this.#transport.sendMessage(message);
  };

  private constructor(
    bidiTransport: BidiTransport,
    cdpConnection: CdpConnection,
    browserCdpClient: CdpClient,
    selfTargetId: string,
    defaultUserContextId: Browser.UserContext,
    defaultUserAgent: string,
    parser?: BidiCommandParameterParser,
    logger?: LoggerFn,
    restrictedMode = false,
    aclHandler?: AclHandler,
  ) {
    super();
    this.#logger = logger;
    this.#messageQueue = new ProcessingQueue<OutgoingMessage>(
      this.#processOutgoingMessage,
      this.#logger,
    );
    this.#transport = bidiTransport;
    const userContextStorage = new UserContextStorage(browserCdpClient);
    const contextConfigStorage = new ContextConfigStorage(
      this.#browsingContextStorage,
      userContextStorage,
    );
    // Shared by `EventManager` (filters events) and `CommandProcessor`
    // (checks commands and configures the ACL), so both see the same session
    // ACL.
    const aclManager = new AclManager(
      this.#browsingContextStorage,
      (event) => {
        // `goog:session.changed` is always delivered to restricted sessions
        // without `session.subscribe` and with no `goog:channel`.
        this.emitOutgoingMessage(
          OutgoingMessage.createResolved(event),
          event.method,
        );
      },
      aclHandler,
    );
    this.#eventManager = new EventManager(
      this.#browsingContextStorage,
      userContextStorage,
      aclManager,
    );
    const networkStorage = new NetworkStorage(
      this.#eventManager,
      this.#browsingContextStorage,
      browserCdpClient,
      logger,
    );
    this.#bluetoothProcessor = new BluetoothProcessor(
      this.#eventManager,
      this.#browsingContextStorage,
    );
    this.#speculationProcessor = new SpeculationProcessor(
      this.#eventManager,
      this.#logger,
    );
    this.#digitalCredentialsProcessor = new DigitalCredentialsProcessor(
      this.#browsingContextStorage,
      contextConfigStorage,
    );
    this.#webMcpProcessor = new WebMcpProcessor(
      this.#browsingContextStorage,
      this.#eventManager,
      this.#logger,
    );
    this.#commandProcessor = new CommandProcessor(
      cdpConnection,
      browserCdpClient,
      this.#eventManager,
      this.#browsingContextStorage,
      this.#realmStorage,
      this.#preloadScriptStorage,
      networkStorage,
      contextConfigStorage,
      this.#bluetoothProcessor,
      this.#digitalCredentialsProcessor,
      this.#webMcpProcessor,
      userContextStorage,
      aclManager,
      parser,
      async (options: MapperOptions) => {
        // This is required to ignore certificate errors when service worker is fetched.
        await browserCdpClient.sendCommand(
          'Security.setIgnoreCertificateErrors',
          {
            ignore: options.acceptInsecureCerts ?? false,
          },
        );
        await contextConfigStorage.updateConfig({
          acceptInsecureCerts: options.acceptInsecureCerts ?? false,
          userPromptHandler: options.unhandledPromptBehavior,
          prerenderingDisabled: options?.['goog:prerenderingDisabled'] ?? false,
          disableNetworkDurableMessages:
            options?.['goog:disableNetworkDurableMessages'],
        });
        new CdpTargetManager(
          cdpConnection,
          browserCdpClient,
          selfTargetId,
          this.#eventManager,
          this.#browsingContextStorage,
          this.#realmStorage,
          networkStorage,
          contextConfigStorage,
          this.#bluetoothProcessor,
          this.#speculationProcessor,
          this.#webMcpProcessor,
          this.#preloadScriptStorage,
          defaultUserContextId,
          defaultUserAgent,
          logger,
        );

        // Needed to get events about new targets.
        await browserCdpClient.sendCommand('Target.setDiscoverTargets', {
          discover: true,
        });

        // Needed to automatically attach to new targets.
        await browserCdpClient.sendCommand('Target.setAutoAttach', {
          autoAttach: true,
          waitForDebuggerOnStart: true,
          flatten: true,
          filter: [
            // Browser session should attach to `tab` targets instead of `page`
            // targets, so that prerendering is not blocked. `page` targets will
            // be auto-attached via their `tab` target.
            {
              type: 'page',
              exclude: true,
            },
            // `other` targets (such as DevTools windows) also have a `tab`
            // target and will be auto-attached via their `tab` target once
            // their initial `devtools://` URL is loaded.
            {
              type: 'other',
              exclude: true,
            },
            {},
          ],
        });

        await this.#topLevelContextsLoaded();
      },
      restrictedMode,
      this.#logger,
    );
    this.#eventManager.on(EventManagerEvents.Event, ({message, event}) => {
      this.emitOutgoingMessage(message, event);
    });
    this.#commandProcessor.on(
      CommandProcessorEvents.Response,
      ({message, event}) => {
        this.emitOutgoingMessage(message, event);
      },
    );
    if (restrictedMode) {
      // Restricted mode requires enabling ACL.
      aclManager.enable();
    }
    this.#transport.setOnMessage(this.#handleIncomingMessage);
  }

  /**
   * Creates and starts BiDi Mapper instance.
   */
  static async createAndStart(
    bidiTransport: BidiTransport,
    cdpConnection: CdpConnection,
    browserCdpClient: CdpClient,
    selfTargetId: string,
    parser?: BidiCommandParameterParser,
    logger?: LoggerFn,
    restrictedMode = false,
    aclHandler?: AclHandler,
  ): Promise<BidiServer> {
    // We rely on the embedder to pass a valid `aclHandler` and only check
    // the basic contract here.
    if (aclHandler !== undefined) {
      if (typeof aclHandler?.requestAccess !== 'function') {
        throw new TypeError('aclHandler.requestAccess must be a function');
      }
      if (
        aclHandler.setOnAccessChanged !== undefined &&
        typeof aclHandler.setOnAccessChanged !== 'function'
      ) {
        throw new TypeError('aclHandler.setOnAccessChanged must be a function');
      }
    }
    const [defaultUserContextId, version] = await Promise.all([
      this.#getDefaultUserContextId(browserCdpClient),
      // Fetch the default User Agent to be used in `CdpTarget`. This allows to avoid
      // round trips to the browser for every target override.
      browserCdpClient.sendCommand('Browser.getVersion'),
      // Required for `Browser.downloadWillBegin` events.
      browserCdpClient.sendCommand('Browser.setDownloadBehavior', {
        behavior: 'default',
        eventsEnabled: true,
      }),
    ]);

    const server = new BidiServer(
      bidiTransport,
      cdpConnection,
      browserCdpClient,
      selfTargetId,
      defaultUserContextId,
      version.userAgent,
      parser,
      logger,
      restrictedMode,
      aclHandler,
    );

    return server;
  }

  static async #getDefaultUserContextId(
    browserCdpClient: CdpClient,
  ): Promise<string> {
    // In chromium before `145.0.7578.0`, the default context is not exposed in
    // `Target.getBrowserContexts`, but can be observed via `Target.getTargets`.
    // If so, try to determine the default browser context by checking which one
    // is mentioned in `Target.getTargets` and not in
    // `Target.getBrowserContexts`.
    // TODO(after 2026-02-24): rely only on `defaultBrowserContextId` from
    // `Target.getBrowserContexts` after Chromium 145 reaches stable.
    const [{defaultBrowserContextId, browserContextIds}, {targetInfos}] =
      await Promise.all([
        browserCdpClient.sendCommand('Target.getBrowserContexts'),
        browserCdpClient.sendCommand('Target.getTargets'),
      ]);

    if (defaultBrowserContextId) {
      return defaultBrowserContextId;
    }

    for (const info of targetInfos) {
      if (
        info.browserContextId &&
        !browserContextIds.includes(info.browserContextId)
      ) {
        // The target belongs to a browser context that is not mentioned in
        // `Target.getBrowserContexts`. This is the default browser context.
        return info.browserContextId;
      }
    }
    // The browser context is unknown.
    return 'default';
  }

  /**
   * Sends BiDi message.
   */
  emitOutgoingMessage(
    messageEntry: Promise<Result<OutgoingMessage>>,
    event: string,
  ): void {
    if (this.#isClosed) {
      return;
    }
    this.#messageQueue.add(messageEntry, event);
  }

  close(): void {
    if (this.#isClosed) {
      return;
    }
    this.#isClosed = true;
    try {
      this.#transport.close();
    } finally {
      this.emit('close', undefined);
    }
  }

  async #topLevelContextsLoaded() {
    await Promise.all(
      this.#browsingContextStorage
        .getTopLevelContexts()
        .map((c) => c.lifecycleLoaded()),
    );
  }
}
