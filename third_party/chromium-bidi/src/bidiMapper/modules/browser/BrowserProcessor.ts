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

import type Protocol from 'devtools-protocol';

import {
  type Browser,
  type EmptyResult,
  type GoogBrowser,
  InvalidArgumentException,
  NoSuchUserContextException,
  type Session,
  UnknownErrorException,
  UnsupportedOperationException,
} from '../../../protocol/protocol.js';
import {Mutex} from '../../../utils/Mutex.js';
import type {CdpClient} from '../../BidiMapper.js';
import type {BrowsingContextStorage} from '../context/BrowsingContextStorage.js';

import type {ContextConfigStorage} from './ContextConfigStorage.js';
import type {UserContextStorage} from './UserContextStorage.js';

export class BrowserProcessor {
  readonly #browserCdpClient: CdpClient;
  readonly #browsingContextStorage: BrowsingContextStorage;
  readonly #configStorage: ContextConfigStorage;
  readonly #userContextStorage: UserContextStorage;
  readonly #fileDialogBehaviorMutex = new Mutex();

  constructor(
    browserCdpClient: CdpClient,
    browsingContextStorage: BrowsingContextStorage,
    configStorage: ContextConfigStorage,
    userContextStorage: UserContextStorage,
  ) {
    this.#browserCdpClient = browserCdpClient;
    this.#browsingContextStorage = browsingContextStorage;
    this.#configStorage = configStorage;
    this.#userContextStorage = userContextStorage;
  }

  close(): EmptyResult {
    // Ensure that it is put at the end of the event loop.
    // This way we send back the response before closing the tab.
    // Always catch uncaught exceptions.
    setTimeout(
      () =>
        this.#browserCdpClient.sendCommand('Browser.close').catch(() => {
          // Silence any error
        }),
      0,
    );

    return {};
  }

  async createUserContext(
    params: GoogBrowser.CreateUserContextParameters,
  ): Promise<Browser.CreateUserContextResult> {
    // `params` includes the legacy `goog:` proxy parameters. Now as the `proxy`
    // parameter is specified, we should get rid of `goog:proxyServer` and
    // `goog:proxyBypassList`.

    const globalConfig = this.#configStorage.getGlobalConfig();
    if (params.acceptInsecureCerts !== undefined) {
      if (
        params.acceptInsecureCerts === false &&
        globalConfig.acceptInsecureCerts === true
      )
        // TODO: https://github.com/GoogleChromeLabs/chromium-bidi/issues/3398
        throw new UnknownErrorException(
          `Cannot set user context's "acceptInsecureCerts" to false, when a capability "acceptInsecureCerts" is set to true`,
        );
    }

    const request: Protocol.Target.CreateBrowserContextRequest = {};

    if (params.proxy) {
      const proxyStr = getProxyStr(params.proxy);
      if (proxyStr) {
        request.proxyServer = proxyStr;
      }
      if (params.proxy.noProxy) {
        request.proxyBypassList = params.proxy.noProxy.join(',');
      }
    } else {
      // TODO: remove after Puppeteer stops using it.
      if (params['goog:proxyServer'] !== undefined) {
        request.proxyServer = params['goog:proxyServer'];
      }
      if (params['goog:proxyBypassList']) {
        request.proxyBypassList = params['goog:proxyBypassList'].join(',');
      }
    }

    const context = await this.#browserCdpClient.sendCommand(
      'Target.createBrowserContext',
      request,
    );

    await this.#applyDownloadBehavior(
      globalConfig.downloadBehavior ?? null,
      context.browserContextId,
    );

    await this.#configStorage.updateConfig(
      {
        acceptInsecureCerts: params['acceptInsecureCerts'],
        userPromptHandler: params['unhandledPromptBehavior'],
      },
      undefined,
      [context.browserContextId],
    );

    return {
      userContext: context.browserContextId,
    };
  }

  async removeUserContext(
    params: Browser.RemoveUserContextParameters,
  ): Promise<EmptyResult> {
    const userContext = params.userContext;
    if (userContext === 'default') {
      throw new InvalidArgumentException(
        '`default` user context cannot be removed',
      );
    }
    try {
      await this.#browserCdpClient.sendCommand('Target.disposeBrowserContext', {
        browserContextId: userContext,
      });
    } catch (err) {
      // https://source.chromium.org/chromium/chromium/src/+/main:content/browser/devtools/protocol/target_handler.cc;l=1424;drc=c686e8f4fd379312469fe018f5c390e9c8f20d0d
      if ((err as Error).message.startsWith('Failed to find context with id')) {
        throw new NoSuchUserContextException((err as Error).message);
      }
      throw err;
    }
    return {};
  }

  async getUserContexts(): Promise<Browser.GetUserContextsResult> {
    return {
      userContexts: await this.#userContextStorage.getUserContexts(),
    };
  }

  async #getWindowInfo(targetId: string): Promise<Browser.ClientWindowInfo> {
    const windowInfo = await this.#browserCdpClient.sendCommand(
      'Browser.getWindowForTarget',
      {targetId},
    );
    return {
      // `active` is not supported in CDP yet.
      active: false,
      clientWindow: `${windowInfo.windowId}`,
      state: windowInfo.bounds.windowState ?? 'normal',
      height: windowInfo.bounds.height ?? 0,
      width: windowInfo.bounds.width ?? 0,
      x: windowInfo.bounds.left ?? 0,
      y: windowInfo.bounds.top ?? 0,
    };
  }

  async #getWindowBounds(windowId: number): Promise<Protocol.Browser.Bounds> {
    try {
      const {bounds} = await this.#browserCdpClient.sendCommand(
        'Browser.getWindowBounds',
        {windowId},
      );
      return bounds;
    } catch (err) {
      if ((err as Error).message.includes('Browser window not found')) {
        throw new UnknownErrorException('no such client window');
      }
      throw err;
    }
  }

  async setClientWindowState(
    params: Browser.SetClientWindowStateParameters,
  ): Promise<Browser.SetClientWindowStateResult> {
    const {clientWindow} = params;

    const bounds: Protocol.Browser.Bounds = {
      windowState: params.state,
    };

    if (params.state === 'normal') {
      if (params.width !== undefined) {
        bounds.width = params.width;
      }
      if (params.height !== undefined) {
        bounds.height = params.height;
      }
      if (params.x !== undefined) {
        bounds.left = params.x;
      }
      if (params.y !== undefined) {
        bounds.top = params.y;
      }
    }

    const windowId = Number.parseInt(clientWindow);
    if (isNaN(windowId)) {
      throw new UnknownErrorException('no such client window');
    }

    // Verify the window exists and fetch its current state.
    const currentBounds = await this.#getWindowBounds(windowId);
    const currentWindowState = currentBounds.windowState ?? 'normal';
    const hasDimensions =
      params.state === 'normal' &&
      (params.width !== undefined ||
        params.height !== undefined ||
        params.x !== undefined ||
        params.y !== undefined);

    // CDP rejects or ignores direct transitions and bounds updates from
    // non-normal states (`minimized`, `maximized`, `fullscreen`), so restore
    // the window to `normal` first before applying the target state/bounds.
    if (
      currentWindowState !== 'normal' &&
      (params.state !== currentWindowState || hasDimensions)
    ) {
      await this.#browserCdpClient.sendCommand('Browser.setWindowBounds', {
        windowId,
        bounds: {windowState: 'normal'},
      });
    }

    // Apply the target state or dimensions if not already satisfied by the
    // restore to `normal` above.
    if (
      params.state !== 'normal' ||
      currentWindowState === 'normal' ||
      hasDimensions
    ) {
      await this.#browserCdpClient.sendCommand('Browser.setWindowBounds', {
        windowId,
        bounds,
      });
    }

    // `Browser.setWindowBounds` returns an empty result, and the window manager
    // may clamp or ignore the requested state/dimensions, so fetch the actual
    // resulting bounds.
    const resultBounds = await this.#getWindowBounds(windowId);

    return {
      active: false,
      clientWindow: `${windowId}`,
      state: resultBounds.windowState ?? 'normal',
      height: resultBounds.height ?? 0,
      width: resultBounds.width ?? 0,
      x: resultBounds.left ?? 0,
      y: resultBounds.top ?? 0,
    };
  }

  async getClientWindows(): Promise<Browser.GetClientWindowsResult> {
    const topLevelTargetIds = this.#browsingContextStorage
      .getTopLevelContexts()
      .map((b) => b.cdpTarget.id);

    const clientWindows = await Promise.all(
      topLevelTargetIds.map(
        async (targetId) => await this.#getWindowInfo(targetId),
      ),
    );

    const uniqueClientWindowIds = new Set<string>();
    const uniqueClientWindows = new Array<Browser.ClientWindowInfo>();

    // Filter out duplicated client windows.
    for (const window of clientWindows) {
      if (!uniqueClientWindowIds.has(window.clientWindow)) {
        uniqueClientWindowIds.add(window.clientWindow);
        uniqueClientWindows.push(window);
      }
    }
    return {clientWindows: uniqueClientWindows};
  }

  #toCdpDownloadBehavior(
    downloadBehavior: Browser.DownloadBehavior | null,
  ): Protocol.Browser.SetDownloadBehaviorRequest {
    if (downloadBehavior === null)
      // CDP "default" behavior.
      return {
        behavior: 'default',
      };

    if (downloadBehavior?.type === 'denied')
      // Deny all the downloads.
      return {
        behavior: 'deny',
      };

    if (downloadBehavior?.type === 'allowed') {
      // CDP behavior "allow" means "save downloaded files to the specific download path".
      return {
        behavior: 'allow',
        downloadPath: downloadBehavior.destinationFolder,
      };
    }

    // Unreachable. Handled by params parser.
    throw new UnknownErrorException('Unexpected download behavior');
  }

  async #applyDownloadBehavior(
    downloadBehavior: Browser.DownloadBehavior | null,
    userContext: Browser.UserContext,
  ) {
    await this.#browserCdpClient.sendCommand('Browser.setDownloadBehavior', {
      ...this.#toCdpDownloadBehavior(downloadBehavior),
      browserContextId: userContext === 'default' ? undefined : userContext,
      // Required for enabling download events.
      eventsEnabled: true,
    });
  }

  async setDownloadBehavior(
    params: Browser.SetDownloadBehaviorParameters,
  ): Promise<EmptyResult> {
    await this.#configStorage.updateConfig(
      {
        downloadBehavior: params.downloadBehavior,
      },
      undefined,
      params.userContexts,
    );

    const userContexts =
      params.userContexts === undefined
        ? (await this.#userContextStorage.getUserContexts()).map(
            (c) => c.userContext,
          )
        : Array.from(new Set(params.userContexts));

    await Promise.all(
      userContexts.map(async (userContext) => {
        // Download behavior can be already set per user context, in which case the global
        // one should not be applied.
        const downloadBehavior =
          this.#configStorage.getActiveConfig(undefined, userContext)
            .downloadBehavior ?? null;
        await this.#applyDownloadBehavior(downloadBehavior, userContext);
      }),
    );

    return {};
  }

  async setFileDialogBehavior(
    params: Browser.SetFileDialogBehaviorParameters,
  ): Promise<EmptyResult> {
    return await this.#fileDialogBehaviorMutex.run(async () => {
      const {relatedBrowsingContexts, rollback} =
        await this.#configStorage.updateConfigWithRollback(
          {
            fileDialogBehavior: params.fileDialogBehavior,
          },
          undefined,
          params.userContexts,
        );

      try {
        await Promise.all(
          relatedBrowsingContexts.map(
            async (context) => await context.updateFileDialogInterception(),
          ),
        );
      } catch (err) {
        const contextsToResync = rollback();
        await Promise.allSettled(
          contextsToResync.map(
            async (context) => await context.updateFileDialogInterception(),
          ),
        );
        throw err;
      }

      return {};
    });
  }
}

/**
 * Proxy config parse implementation:
 * https://source.chromium.org/chromium/chromium/src/+/main:net/proxy_resolution/proxy_config.h;drc=743a82d08e59d803c94ee1b8564b8b11dd7b462f;l=107
 */
export function getProxyStr(
  proxyConfig: Session.ProxyConfiguration,
): string | undefined {
  if (
    proxyConfig.proxyType === 'direct' ||
    proxyConfig.proxyType === 'system'
  ) {
    // These types imply that Chrome should use its default behavior (e.g., direct
    // connection or system-configured proxy). No specific `proxyServer` string is
    // needed.
    return undefined;
  }

  if (proxyConfig.proxyType === 'pac') {
    throw new UnsupportedOperationException(
      `PAC proxy configuration is not supported per user context`,
    );
  }

  if (proxyConfig.proxyType === 'autodetect') {
    throw new UnsupportedOperationException(
      `Autodetect proxy is not supported per user context`,
    );
  }

  if (proxyConfig.proxyType === 'manual') {
    const servers: string[] = [];

    // HTTP Proxy
    if (proxyConfig.httpProxy !== undefined) {
      // servers.push(proxyConfig.httpProxy);
      servers.push(`http=${proxyConfig.httpProxy}`);
    }

    // SSL Proxy (uses 'https' scheme)
    if (proxyConfig.sslProxy !== undefined) {
      // servers.push(proxyConfig.sslProxy);
      servers.push(`https=${proxyConfig.sslProxy}`);
    }

    // SOCKS Proxy
    if (
      proxyConfig.socksProxy !== undefined ||
      proxyConfig.socksVersion !== undefined
    ) {
      // socksVersion is mandatory and must be a valid integer if socksProxy is
      // specified.
      if (proxyConfig.socksProxy === undefined) {
        throw new InvalidArgumentException(
          `'socksVersion' cannot be set without 'socksProxy'`,
        );
      }
      if (
        proxyConfig.socksVersion === undefined ||
        typeof proxyConfig.socksVersion !== 'number' ||
        !Number.isInteger(proxyConfig.socksVersion) ||
        proxyConfig.socksVersion < 0 ||
        proxyConfig.socksVersion > 255
      ) {
        throw new InvalidArgumentException(
          `'socksVersion' must be between 0 and 255`,
        );
      }
      servers.push(
        `socks=socks${proxyConfig.socksVersion}://${proxyConfig.socksProxy}`,
      );
    }

    if (servers.length === 0) {
      // If 'manual' proxyType is chosen but no specific proxy servers (http, ssl, socks)
      // are provided, it means no proxy server should be configured.
      return undefined;
    }
    return servers.join(';');
  }
  // Unreachable.
  throw new UnknownErrorException(`Unknown proxy type`);
}
