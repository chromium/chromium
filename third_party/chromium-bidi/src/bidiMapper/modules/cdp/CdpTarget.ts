/*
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
 *
 */
import type {Protocol} from 'devtools-protocol';

import type {CdpClient} from '../../../cdp/CdpClient.js';
import {
  BiDiModule,
  Bluetooth,
  Speculation,
} from '../../../protocol/chromium-bidi.js';
import {
  type Browser,
  type BrowsingContext,
  type ChromiumBidi,
  Emulation,
  Session,
  type UAClientHints,
  UnknownErrorException,
  UnsupportedOperationException,
} from '../../../protocol/protocol.js';
import {CdpErrorConstants} from '../../../utils/cdpErrorConstants.js';
import {Deferred} from '../../../utils/Deferred.js';
import type {LoggerFn} from '../../../utils/log.js';
import {LogType} from '../../../utils/log.js';
import {Mutex} from '../../../utils/Mutex.js';
import type {Result} from '../../../utils/result.js';
import type {ContextConfig} from '../browser/ContextConfig.js';
import type {ContextConfigStorage} from '../browser/ContextConfigStorage.js';
import {BrowsingContextImpl} from '../context/BrowsingContextImpl.js';
import type {BrowsingContextStorage} from '../context/BrowsingContextStorage.js';
import {LogManager} from '../log/LogManager.js';
import {
  MAX_TOTAL_COLLECTED_SIZE,
  type NetworkStorage,
} from '../network/NetworkStorage.js';
import type {ChannelProxy} from '../script/ChannelProxy.js';
import type {PreloadScriptStorage} from '../script/PreloadScriptStorage.js';
import type {RealmStorage} from '../script/RealmStorage.js';
import type {EventManager} from '../session/EventManager.js';

interface FetchStages {
  request: boolean;
  response: boolean;
  auth: boolean;
}

type FileDialogInterceptionMode =
  'disabled' | 'legacy-cancel' | 'browser-cancel' | 'browser-handle';

const FILE_DIALOG_INTERCEPTION_PARAMS: Record<
  FileDialogInterceptionMode,
  Protocol.Page.SetInterceptFileChooserDialogRequest
> = {
  disabled: {enabled: false},
  'legacy-cancel': {
    enabled: true,
    // The intercepted dialog should be canceled.
    cancel: true,
  },
  'browser-cancel': {enabled: true, mode: 'cancel'},
  'browser-handle': {enabled: true, mode: 'handle'},
};

export class CdpTarget {
  readonly #id: Protocol.Target.TargetID;
  readonly #targetType: Protocol.Target.TargetInfo['type'];
  readonly #parentFrameId?: Protocol.Page.FrameId;
  readonly userContext: Browser.UserContext;
  readonly #cdpClient: CdpClient;
  readonly #browserCdpClient: CdpClient;
  readonly #parentCdpClient: CdpClient;
  readonly #realmStorage: RealmStorage;
  readonly #eventManager: EventManager;

  readonly #preloadScriptStorage: PreloadScriptStorage;
  readonly #browsingContextStorage: BrowsingContextStorage;
  readonly #networkStorage: NetworkStorage;
  readonly contextConfigStorage: ContextConfigStorage;

  readonly #unblocked = new Deferred<Result<void>>();
  readonly #resumed = new Deferred<void>();
  // Default user agent for the target. Required, as emulating client hints without user
  // agent is not possible. Cache it to avoid round trips to the browser for every target override.
  readonly #defaultUserAgent: string;
  readonly #logger: LoggerFn | undefined;

  /**
   * Target's window id. Is filled when the CDP target is created and do not reflect
   * moving targets from one window to another. The actual values
   * will be set during `unblock`.
   * */
  #windowId?: number;

  #deviceAccessEnabled = false;
  #cacheDisableState = false;
  #preloadEnabled = false;
  // Resolves when `WebMCP.enable` succeeded. Once enabled, the domain stays
  // enabled for the lifetime of the target.
  #webMcpEnabled: Promise<void> | undefined;
  #isWebMcpReplaying = false;
  #fileDialogInterceptionMode: FileDialogInterceptionMode = 'disabled';
  readonly #fileDialogInterceptionMutex = new Mutex();
  #fetchDomainStages: FetchStages = {
    request: false,
    response: false,
    auth: false,
  };

  static create(
    targetId: Protocol.Target.TargetID,
    cdpClient: CdpClient,
    browserCdpClient: CdpClient,
    parentCdpClient: CdpClient,
    realmStorage: RealmStorage,
    eventManager: EventManager,
    preloadScriptStorage: PreloadScriptStorage,
    browsingContextStorage: BrowsingContextStorage,
    networkStorage: NetworkStorage,
    configStorage: ContextConfigStorage,
    userContext: Browser.UserContext,
    defaultUserAgent: string,
    targetType: Protocol.Target.TargetInfo['type'],
    logger?: LoggerFn,
    parentFrameId?: Protocol.Page.FrameId,
  ): CdpTarget {
    const cdpTarget = new CdpTarget(
      targetId,
      cdpClient,
      browserCdpClient,
      parentCdpClient,
      eventManager,
      realmStorage,
      preloadScriptStorage,
      browsingContextStorage,
      configStorage,
      networkStorage,
      userContext,
      defaultUserAgent,
      targetType,
      logger,
      parentFrameId,
    );

    LogManager.create(cdpTarget, realmStorage, eventManager, logger);

    cdpTarget.#setEventListeners();

    return cdpTarget;
  }

  constructor(
    targetId: Protocol.Target.TargetID,
    cdpClient: CdpClient,
    browserCdpClient: CdpClient,
    parentCdpClient: CdpClient,
    eventManager: EventManager,
    realmStorage: RealmStorage,
    preloadScriptStorage: PreloadScriptStorage,
    browsingContextStorage: BrowsingContextStorage,
    configStorage: ContextConfigStorage,
    networkStorage: NetworkStorage,
    userContext: Browser.UserContext,
    defaultUserAgent: string,
    targetType: Protocol.Target.TargetInfo['type'],
    logger: LoggerFn | undefined,
    parentFrameId?: Protocol.Page.FrameId,
  ) {
    this.#defaultUserAgent = defaultUserAgent;
    this.userContext = userContext;
    this.#id = targetId;
    this.#targetType = targetType;
    this.#parentFrameId = parentFrameId;
    this.#cdpClient = cdpClient;
    this.#browserCdpClient = browserCdpClient;
    this.#parentCdpClient = parentCdpClient;
    this.#eventManager = eventManager;
    this.#realmStorage = realmStorage;
    this.#preloadScriptStorage = preloadScriptStorage;
    this.#networkStorage = networkStorage;
    this.#browsingContextStorage = browsingContextStorage;
    this.contextConfigStorage = configStorage;
    this.#logger = logger;
  }

  /**
   * Top-level page target (`page` or DevTools `other`); excludes OOPIFs and workers.
   */
  static isPageTarget(targetType: Protocol.Target.TargetInfo['type']): boolean {
    // The only `other` target kept attached is DevTools.
    return targetType === 'page' || targetType === 'other';
  }

  /**
   * Document frame target (`page`, DevTools `other`, or `iframe`); excludes workers.
   */
  static isFrameTarget(
    targetType: Protocol.Target.TargetInfo['type'],
  ): boolean {
    return CdpTarget.isPageTarget(targetType) || targetType === 'iframe';
  }

  get #isPageTarget(): boolean {
    return CdpTarget.isPageTarget(this.#targetType);
  }

  /** Dedicated workers do not expose the CDP Fetch domain. */
  get #isFetchSupported(): boolean {
    return this.#targetType !== 'worker';
  }

  /** Returns a deferred that resolves when the target is unblocked. */
  get unblocked(): Deferred<Result<void>> {
    return this.#unblocked;
  }

  /** Resolves once browser-side configuration finishes and debugger resume is sent. */
  get resumed(): Promise<void> {
    return this.#resumed;
  }

  get id(): Protocol.Target.TargetID {
    return this.#id;
  }

  get cdpClient(): CdpClient {
    return this.#cdpClient;
  }

  get parentCdpClient(): CdpClient {
    return this.#parentCdpClient;
  }

  get browserCdpClient(): CdpClient {
    return this.#browserCdpClient;
  }

  /** Needed for CDP escape path. */
  get cdpSessionId(): Protocol.Target.SessionID {
    // SAFETY we got the client by it's id for creating
    return this.#cdpClient.sessionId!;
  }

  /**
   * Window id the target belongs to. If not known, returns 0.
   */
  get windowId(): number {
    if (this.#windowId === undefined) {
      this.#logger?.(LogType.debugError)?.(
        'Getting windowId before it was set, returning 0',
      );
    }
    return this.#windowId ?? 0;
  }

  /**
   * Enables all the required CDP domains and unblocks the target.
   */
  async unblock(): Promise<void> {
    const config = this.contextConfigStorage.getActiveConfig(
      this.topLevelId,
      this.userContext,
    );

    const logRejectedResults = (results: PromiseSettledResult<unknown>[]) => {
      for (const result of results) {
        if (
          result.status === 'rejected' &&
          !this.#isExpectedError(result.reason)
        ) {
          // Ignore errors during configuring targets, just log them.
          this.#logger?.(LogType.debugError)?.(
            'Error happened when configuring a new target',
            result.reason,
          );
        }
      }
    };

    const browserStageSettled = Promise.allSettled([
      this.toggleFetchIfNeeded(),
      this.#cdpClient.sendCommand('Target.setAutoAttach', {
        autoAttach: true,
        waitForDebuggerOnStart: true,
        flatten: true,
      }),
      this.#updateWindowId(),
    ]);

    // Enqueue renderer-routed commands synchronously before resuming so browser-side
    // handlers (such as Emulation.setUserAgentOverride and preload scripts) apply
    // in FIFO order ahead of `Runtime.runIfWaitingForDebugger`.
    const rendererStagePromises: Promise<unknown>[] = [];

    if (CdpTarget.isFrameTarget(this.#targetType)) {
      // Page domain is only supported on frame targets.
      rendererStagePromises.push(
        this.#cdpClient.sendCommand('Page.enable', {
          enableFileChooserOpenedEvent: true,
        }),
      );
      rendererStagePromises.push(this.updateFileDialogInterception());
      // There can be some existing frames in the target, if reconnecting to an
      // existing browser instance, e.g. via Puppeteer. Need to restore the browsing
      // contexts for the frames to correctly handle further events, like
      // `Runtime.executionContextCreated`.
      // It's important to schedule this task together with enabling domains commands to
      // prepare the tree before the events (e.g. Runtime.executionContextCreated) start
      // coming.
      // https://github.com/GoogleChromeLabs/chromium-bidi/issues/2282
      rendererStagePromises.push(
        this.#cdpClient
          .sendCommand('Page.getFrameTree')
          .then((frameTree) =>
            this.#restoreFrameTreeState(frameTree.frameTree),
          ),
        this.#cdpClient.sendCommand('Page.setLifecycleEventsEnabled', {
          enabled: true,
        }),
      );
    }

    rendererStagePromises.push(
      this.#cdpClient.sendCommand('Runtime.enable'),
      // Enabling CDP Network domain is required for navigation detection:
      // https://github.com/GoogleChromeLabs/chromium-bidi/issues/2856.
      this.#cdpClient.sendCommand('Network.enable', {
        // If `googDisableNetworkDurableMessages` flag is set, do not enable durable
        // messages.
        enableDurableMessages: config.disableNetworkDurableMessages !== true,
        maxTotalBufferSize: MAX_TOTAL_COLLECTED_SIZE,
      }),
      this.toggleSetCacheDisabled(),
      this.#setUserContextConfig(config),
      this.#initAndEvaluatePreloadScripts(),
      this.toggleDeviceAccessIfNeeded(),
      this.togglePreloadIfNeeded(),
      this.toggleWebMcpIfNeeded(),
    );

    // Attach settlement handlers in the same turn so a target detach while
    // awaiting cross-session commands cannot trigger UnhandledPromiseRejection.
    const rendererStageSettled = Promise.allSettled(rendererStagePromises);

    let onPausedInFetch!: (
      event:
        Protocol.Fetch.RequestPausedEvent | Protocol.Fetch.AuthRequiredEvent,
    ) => void;
    const pausedInFetchPromise = new Promise<void>((resolve) => {
      onPausedInFetch = (event) => {
        if (
          this.#networkStorage.getRequestByFetchId(event.requestId)
            ?.interceptPhase !== undefined
        ) {
          resolve();
        }
      };
      this.#cdpClient.on('Fetch.requestPaused', onPausedInFetch);
      this.#cdpClient.on('Fetch.authRequired', onPausedInFetch);
    });

    try {
      logRejectedResults(await browserStageSettled);

      const pageResumeSettled = Promise.allSettled([
        this.#cdpClient.sendCommand('Runtime.runIfWaitingForDebugger'),
      ]);
      if (this.#isPageTarget) {
        // For top-level page targets, `#parentCdpClient` is the `tab` target session,
        // which was left paused in `CdpTargetManager` to be resumed by the page target.
        logRejectedResults(
          await Promise.allSettled([
            this.#parentCdpClient.sendCommand(
              'Runtime.runIfWaitingForDebugger',
            ),
          ]),
        );
      }

      this.#resumed.resolve();

      const allRendererSettled = (async () => {
        const [rendererResults, pageResumeResults] = await Promise.all([
          rendererStageSettled,
          pageResumeSettled,
        ]);
        logRejectedResults([...rendererResults, ...pageResumeResults]);
      })();

      // Under `noopener`, renderer-routed commands remain suspended until navigation
      // commits; unblock once either renderer configuration finishes or Fetch pauses.
      await Promise.race([allRendererSettled, pausedInFetchPromise]);
    } finally {
      this.#cdpClient.off('Fetch.requestPaused', onPausedInFetch);
      this.#cdpClient.off('Fetch.authRequired', onPausedInFetch);
      this.#resumed.resolve();
    }

    this.#unblocked.resolve({
      kind: 'success',
      value: undefined,
    });
  }

  async #restoreFrameTreeState(frameTree: Protocol.Page.FrameTree) {
    const frame = frameTree.frame;
    // The root of a target's frame tree must be the target's own frame.
    if (frame.id !== this.#id) {
      this.#logger?.(LogType.debugError)?.(
        `Ignoring getFrameTree root ${frame.id} for target ${this.#id}`,
      );
      return;
    }
    const rootContext = this.#browsingContextStorage.findContext(frame.id);
    // Only restore state for a root context hosted by this target.
    if (rootContext?.cdpTarget !== this) {
      this.#logger?.(LogType.debugError)?.(
        `Ignoring getFrameTree for ${frame.id}: context is not hosted by target ${this.#id}`,
      );
      return;
    }
    // Restoring parent of already known browsing context. This means the target is
    // OOPiF and the BiDi session was connected to already existing browser instance.
    const parentFrameId = this.#parentFrameId ?? frame.parentId;
    if (
      this.#targetType === 'iframe' &&
      rootContext.parentId === null &&
      parentFrameId !== null &&
      parentFrameId !== undefined
    ) {
      let parentBrowsingContext =
        this.#browsingContextStorage.findContext(parentFrameId);
      if (
        parentBrowsingContext === undefined &&
        this.#parentCdpClient.sessionId !== undefined
      ) {
        // On reconnect, the browser can attach an existing OOPIF before the
        // embedding target finishes `Page.getFrameTree` for nested frames.
        await this.#browsingContextStorage.findContextBySession(
          this.#parentCdpClient.sessionId,
        )?.cdpTarget.unblocked;
        if (
          this.#browsingContextStorage.findContext(frame.id) !== rootContext ||
          rootContext.cdpTarget !== this
        ) {
          return;
        }
        parentBrowsingContext =
          this.#browsingContextStorage.findContext(parentFrameId);
      }
      // Only attach to an existing parent context hosted by the embedding session.
      if (
        rootContext.parentId === null &&
        parentBrowsingContext !== undefined &&
        parentBrowsingContext.cdpTarget !== this &&
        parentBrowsingContext.cdpTarget.cdpClient === this.#parentCdpClient
      ) {
        rootContext.parentId = parentFrameId;
      } else if (
        rootContext.parentId === null &&
        parentBrowsingContext !== undefined
      ) {
        this.#logger?.(LogType.debugError)?.(
          `Ignoring getFrameTree parent ${parentFrameId} for ${frame.id}: parent session does not host ${parentFrameId}`,
        );
      }
    }
    frameTree.childFrames?.map((childFrameTree) =>
      this.#restoreChildFrameTreeState(childFrameTree, rootContext),
    );
  }

  #restoreChildFrameTreeState(
    frameTree: Protocol.Page.FrameTree,
    parentBrowsingContext: BrowsingContextImpl,
  ) {
    const frame = frameTree.frame;
    // A child frame entry must reference the enclosing parent in the tree.
    if (frame.parentId !== parentBrowsingContext.id) {
      this.#logger?.(LogType.debugError)?.(
        `Ignoring getFrameTree child ${frame.id}: parentId ${frame.parentId} does not match enclosing frame ${parentBrowsingContext.id}`,
      );
      return;
    }
    let context = this.#browsingContextStorage.findContext(frame.id);
    if (context === undefined) {
      // Restore not yet known nested frames. The top-level frame is created when the
      // target is attached.
      context = BrowsingContextImpl.create(
        frame.id,
        parentBrowsingContext.id,
        this.userContext,
        this,
        this.#eventManager,
        this.#browsingContextStorage,
        this.#realmStorage,
        this.contextConfigStorage,
        frame.url,
        undefined,
        this.#logger,
      );
    } else if (
      // Never re-parent or traverse into an existing context owned by another
      // target or attached under a different parent.
      context.cdpTarget !== this ||
      context.parentId !== parentBrowsingContext.id
    ) {
      this.#logger?.(LogType.debugError)?.(
        `Ignoring getFrameTree child ${frame.id}: context is already bound to target ${context.cdpTarget.id} and parent ${context.parentId}`,
      );
      return;
    }
    frameTree.childFrames?.map((childFrameTree) =>
      this.#restoreChildFrameTreeState(childFrameTree, context),
    );
  }

  async toggleFetchIfNeeded(): Promise<void> {
    if (!this.#isFetchSupported) {
      return;
    }
    const stages = this.#networkStorage.getInterceptionStages(this.topLevelId);

    if (
      this.#fetchDomainStages.request === stages.request &&
      this.#fetchDomainStages.response === stages.response &&
      this.#fetchDomainStages.auth === stages.auth
    ) {
      return;
    }
    const patterns: Protocol.Fetch.EnableRequest['patterns'] = [];

    this.#fetchDomainStages = stages;
    if (stages.request || stages.auth) {
      // CDP quirk we need request interception when we intercept auth
      patterns.push({
        urlPattern: '*',
        requestStage: 'Request',
      });
    }
    if (stages.response) {
      patterns.push({
        urlPattern: '*',
        requestStage: 'Response',
      });
    }
    if (patterns.length) {
      await this.#cdpClient.sendCommand('Fetch.enable', {
        patterns,
        handleAuthRequests: stages.auth,
      });
    } else {
      const blockedRequest = this.#networkStorage
        .getRequestsByTarget(this)
        .filter((request) => request.interceptPhase);
      void Promise.allSettled(
        blockedRequest.map((request) => request.waitNextPhase),
      )
        .then(async () => {
          const blockedRequest = this.#networkStorage
            .getRequestsByTarget(this)
            .filter((request) => request.interceptPhase);
          if (blockedRequest.length) {
            return await this.toggleFetchIfNeeded();
          }
          return await this.#cdpClient.sendCommand('Fetch.disable');
        })
        .catch((error) => {
          this.#logger?.(LogType.bidi)?.('Disable failed', error);
        });
    }
  }

  /**
   * Toggles CDP "Fetch" domain and enable/disable network cache.
   */
  async toggleNetworkIfNeeded(): Promise<void> {
    // Although the Network domain remains active, Fetch domain activation and caching
    // settings should be managed dynamically.
    try {
      await Promise.all([
        this.toggleSetCacheDisabled(),
        this.toggleFetchIfNeeded(),
      ]);
    } catch (err) {
      this.#logger?.(LogType.debugError)?.(err);
      if (!this.#isExpectedError(err)) {
        throw err;
      }
    }
  }

  async toggleSetCacheDisabled(): Promise<void> {
    const cacheDisabled =
      this.#networkStorage.getCacheBehavior(this.topLevelId) === 'bypass';

    if (this.#cacheDisableState === cacheDisabled) {
      return;
    }
    this.#cacheDisableState = cacheDisabled;
    try {
      await this.#cdpClient.sendCommand('Network.setCacheDisabled', {
        cacheDisabled,
      });
    } catch (err) {
      this.#logger?.(LogType.debugError)?.(err);
      this.#cacheDisableState = !cacheDisabled;
      if (!this.#isExpectedError(err)) {
        throw err;
      }
    }
  }

  async toggleDeviceAccessIfNeeded(): Promise<void> {
    if (!CdpTarget.isFrameTarget(this.#targetType)) {
      // DeviceAccess domain is only supported on frame targets.
      return;
    }
    const enabled = this.isSubscribedTo(
      Bluetooth.EventNames.RequestDevicePromptUpdated,
    );
    if (this.#deviceAccessEnabled === enabled) {
      return;
    }

    this.#deviceAccessEnabled = enabled;
    try {
      await this.#cdpClient.sendCommand(
        enabled ? 'DeviceAccess.enable' : 'DeviceAccess.disable',
      );
    } catch (err) {
      this.#logger?.(LogType.debugError)?.(err);
      this.#deviceAccessEnabled = !enabled;
      if (!this.#isExpectedError(err)) {
        throw err;
      }
    }
  }

  async togglePreloadIfNeeded(): Promise<void> {
    if (!CdpTarget.isFrameTarget(this.#targetType)) {
      // Preload domain is only supported on frame targets.
      return;
    }
    const enabled = this.isSubscribedTo(
      Speculation.EventNames.PrefetchStatusUpdated,
    );
    if (this.#preloadEnabled === enabled) {
      return;
    }

    this.#preloadEnabled = enabled;
    try {
      await this.#cdpClient.sendCommand(
        enabled ? 'Preload.enable' : 'Preload.disable',
      );
    } catch (err) {
      this.#logger?.(LogType.debugError)?.(err);
      this.#preloadEnabled = !enabled;
      if (!this.#isExpectedError(err)) {
        throw err;
      }
    }
  }

  /**
   * Whether `WebMCP.enable` is in flight. `WebMCP.enable` replays the tools that
   * are already registered as `WebMCP.toolsAdded` events before it responds.
   *
   * Unlike the other domains, this state lives here rather than in the module's
   * processor: the domain is enabled both from here, when the subscriptions
   * change, and by `WebMcpProcessor`, for its commands, and the processor must
   * tell replayed tools from new ones in either case.
   */
  get isWebMcpReplaying(): boolean {
    return this.#isWebMcpReplaying;
  }

  /**
   * Enables the CDP `WebMCP` domain once. The domain is not disabled again.
   * Rejects with "method not found" if the browser has no CDP `WebMCP` domain.
   * Enabling succeeds even if the WebMCP feature is disabled; the frames then
   * have no tools.
   */
  enableWebMcp(): Promise<void> {
    if (!CdpTarget.isFrameTarget(this.#targetType)) {
      // The WebMCP domain is only supported on frame targets.
      return Promise.resolve();
    }
    this.#webMcpEnabled ??= (async () => {
      this.#isWebMcpReplaying = true;
      try {
        await this.#cdpClient.sendCommand('WebMCP.enable');
      } catch (err) {
        // Allow a later call to retry.
        this.#webMcpEnabled = undefined;
        throw err;
      } finally {
        this.#isWebMcpReplaying = false;
      }
    })();
    return this.#webMcpEnabled;
  }

  /**
   * Enables the CDP `WebMCP` domain if the session is subscribed to the
   * `goog:webmcp` module, or to one of its events, for this target's top-level
   * browsing context.
   *
   * Unlike the other `toggle*IfNeeded` methods, this one never disables the
   * domain once it is enabled, e.g. after `session.unsubscribe`:
   * `WebMcpProcessor` answers `goog:webmcp.getTools` from the tools that the
   * domain reports, and they would go stale while it is disabled.
   */
  async toggleWebMcpIfNeeded(): Promise<void> {
    if (!this.isSubscribedTo(BiDiModule.WebMcp)) {
      return;
    }
    try {
      await this.enableWebMcp();
    } catch (err) {
      this.#logger?.(LogType.debugError)?.(err);
      // A browser without the CDP `WebMCP` domain fails with "method not
      // found". Subscribing still succeeds, and `goog:webmcp` commands report
      // `unsupported operation`.
      const isMethodNotFound =
        (err as {code?: unknown})?.code === CdpErrorConstants.METHOD_NOT_FOUND;
      if (!isMethodNotFound && !this.#isExpectedError(err)) {
        throw err;
      }
    }
  }

  /**
   * Heuristic checking if the error is due to the session being closed. If so, ignore the
   * error.
   */
  #isExpectedError(err: unknown): boolean {
    const error = err as {code?: unknown; message?: unknown};
    return (
      (error.code === -32001 &&
        error.message === 'Session with given id not found.') ||
      this.#cdpClient.isCloseError(err)
    );
  }

  #setEventListeners() {
    this.#cdpClient.on('*', (event, params) => {
      // We may encounter uses for EventEmitter other than CDP events,
      // which we want to skip.
      if (typeof event !== 'string') {
        return;
      }
      this.#eventManager.registerEvent(
        {
          type: 'event',
          method: `goog:cdp.${event}`,
          params: {
            event,
            params,
            session: this.cdpSessionId,
          },
        },
        this.id,
      );
    });
  }

  async #enableFetch(stages: FetchStages) {
    const patterns: Protocol.Fetch.EnableRequest['patterns'] = [];

    if (stages.request || stages.auth) {
      // CDP quirk we need request interception when we intercept auth
      patterns.push({
        urlPattern: '*',
        requestStage: 'Request',
      });
    }
    if (stages.response) {
      patterns.push({
        urlPattern: '*',
        requestStage: 'Response',
      });
    }
    if (patterns.length) {
      const oldStages = this.#fetchDomainStages;
      this.#fetchDomainStages = stages;
      try {
        await this.#cdpClient.sendCommand('Fetch.enable', {
          patterns,
          handleAuthRequests: stages.auth,
        });
      } catch {
        this.#fetchDomainStages = oldStages;
      }
    }
  }

  async #disableFetch() {
    const blockedRequest = this.#networkStorage
      .getRequestsByTarget(this)
      .filter((request) => request.interceptPhase);

    if (blockedRequest.length === 0) {
      this.#fetchDomainStages = {
        request: false,
        response: false,
        auth: false,
      };
      await this.#cdpClient.sendCommand('Fetch.disable');
    }
  }

  async toggleNetwork(): Promise<void> {
    // TODO: respect the data collectors once CDP Network domain is enabled on-demand:
    // const networkEnable = this.#networkStorage.getCollectorsForBrowsingContext(this.topLevelId).length > 0;

    if (!this.#isFetchSupported) {
      // Currently `Network.enable` is called unconditionally in `unblock`, and
      // this method only toggles the `Fetch` domain.
      return;
    }

    const stages = this.#networkStorage.getInterceptionStages(this.topLevelId);
    const fetchEnable = Object.values(stages).some((value) => value);
    const fetchChanged =
      this.#fetchDomainStages.request !== stages.request ||
      this.#fetchDomainStages.response !== stages.response ||
      this.#fetchDomainStages.auth !== stages.auth;

    this.#logger?.(LogType.debugInfo)?.(
      'Toggle Network',
      `Fetch (${fetchEnable}) ${fetchChanged}`,
    );

    if (fetchEnable && fetchChanged) {
      await this.#enableFetch(stages);
    }
    if (!fetchEnable && fetchChanged) {
      await this.#disableFetch();
    }
  }

  /**
   * All the ProxyChannels from all the preload scripts of the given
   * BrowsingContext and sandbox.
   */
  getChannels(sandbox?: string): ChannelProxy[] {
    return this.#preloadScriptStorage
      .find({
        targetId: this.topLevelId,
      })
      .filter((script) => script.sandbox === sandbox)
      .flatMap((script) => script.channels);
  }

  async #updateWindowId() {
    if (!CdpTarget.isFrameTarget(this.#targetType)) {
      // Only frame targets belong to a browser window.
      return;
    }
    const {windowId} = await this.#browserCdpClient.sendCommand(
      'Browser.getWindowForTarget',
      {targetId: this.id},
    );
    this.#windowId = windowId;
  }

  /** Loads all top-level preload scripts. */
  async #initAndEvaluatePreloadScripts() {
    if (!CdpTarget.isFrameTarget(this.#targetType)) {
      // Preload scripts are only supported on frame targets.
      return;
    }
    await Promise.all(
      this.#preloadScriptStorage
        .find({
          // Needed for OOPIF
          targetId: this.topLevelId,
        })
        .map((script) => {
          return script.initInTarget(this, true);
        }),
    );
  }

  async setDeviceMetricsOverride(
    viewport: BrowsingContext.Viewport | null,
    devicePixelRatio: number | null,
    screenOrientation: Emulation.ScreenOrientation | null,
    screenArea: Emulation.ScreenArea | null,
    scrollbarType: 'classic' | 'overlay' | null = null,
    viewportMeta: true | null = null,
    textLayoutMode: Emulation.TextLayoutMode | null = null,
  ): Promise<void> {
    if (!this.#isPageTarget) {
      // Device metrics overrides are only supported on top-level page targets.
      return;
    }
    if (
      viewport === null &&
      devicePixelRatio === null &&
      screenOrientation === null &&
      screenArea === null &&
      scrollbarType === null &&
      viewportMeta === null &&
      textLayoutMode === null
    ) {
      await this.cdpClient.sendCommand('Emulation.clearDeviceMetricsOverride');
      return;
    }

    const metricsOverride: Protocol.Emulation.SetDeviceMetricsOverrideRequest =
      {
        width: viewport?.width ?? 0,
        height: viewport?.height ?? 0,
        deviceScaleFactor: devicePixelRatio ?? 0,
        screenOrientation:
          this.#toCdpScreenOrientationAngle(screenOrientation) ?? undefined,
        mobile: false,
        screenWidth: screenArea?.width,
        screenHeight: screenArea?.height,
        scrollbarType: scrollbarType ?? 'default',
        viewportMeta: viewportMeta === true ? 'enable' : 'default',
        textLayoutMode: textLayoutMode === 'mobile' ? 'mobile' : 'default',
      };

    await this.cdpClient.sendCommand(
      'Emulation.setDeviceMetricsOverride',
      metricsOverride,
    );
  }

  /**
   * Immediately schedules all the required commands to configure user context
   * configuration and waits for them to finish. It's important to schedule them
   * in parallel, so that they are enqueued before any page's scripts.
   */
  async #setUserContextConfig(config: ContextConfig) {
    const promises = [];

    if (this.#isPageTarget) {
      // Prerendering, device metrics, and digital credentials only apply to top-level pages.
      promises.push(
        this.#cdpClient
          .sendCommand('Page.setPrerenderingAllowed', {
            isAllowed: !config.prerenderingDisabled,
          })
          .catch(() => {
            // Ignore CDP errors, as the command is not supported by prerendered pages.
            // Generic catch, as the error can vary between CdpClient implementations:
            // Tab vs Puppeteer.
          }),
      );

      if (
        config.viewport !== undefined ||
        config.devicePixelRatio !== undefined ||
        config.screenOrientation !== undefined ||
        config.screenArea !== undefined ||
        config.scrollbarType !== undefined ||
        config.viewportMeta !== undefined ||
        config.textLayoutMode !== undefined
      ) {
        promises.push(
          this.setDeviceMetricsOverride(
            config.viewport ?? null,
            config.devicePixelRatio ?? null,
            config.screenOrientation ?? null,
            config.screenArea ?? null,
            config.scrollbarType ?? null,
            config.viewportMeta ?? null,
            config.textLayoutMode ?? null,
          ).catch(() => {
            // Ignore CDP errors if the target does not support metrics override.
          }),
        );
      }

      if (config.digitalCredentialsBehavior) {
        promises.push(
          this.cdpClient
            .sendCommand('DigitalCredentials.setVirtualWalletBehavior', {
              action: config.digitalCredentialsBehavior.action,
              protocol: config.digitalCredentialsBehavior.protocol,
              response: config.digitalCredentialsBehavior.response,
            })
            .catch(() => {
              // Ignore CDP errors, as the command is not supported on older browser versions.
            }),
        );
      }
    }

    if (CdpTarget.isFrameTarget(this.#targetType)) {
      // CSP bypass, geolocation, script execution, certificate errors, touch,
      // and media emulation are only supported on frame targets.
      if (config.bypassCSP !== undefined) {
        promises.push(this.setBypassCSP(config.bypassCSP));
      }

      if (config.geolocation !== undefined && config.geolocation !== null) {
        promises.push(this.setGeolocationOverride(config.geolocation));
      }

      if (config.scriptingEnabled !== undefined) {
        promises.push(this.setScriptingEnabled(config.scriptingEnabled));
      }

      if (config.acceptInsecureCerts !== undefined) {
        promises.push(
          this.cdpClient.sendCommand('Security.setIgnoreCertificateErrors', {
            ignore: config.acceptInsecureCerts,
          }),
        );
      }

      if (config.maxTouchPoints !== undefined) {
        promises.push(this.setTouchOverride(config.maxTouchPoints));
      }

      if (
        config.mediaFeatures !== undefined ||
        config.forcedColorsModeTheme !== undefined
      ) {
        promises.push(
          this.setEmulatedMedia(
            config.mediaFeatures ?? null,
            config.forcedColorsModeTheme ?? null,
          ),
        );
      }
    }

    if (config.locale !== undefined) {
      promises.push(this.setLocaleOverride(config.locale));
    }

    if (config.timezone !== undefined) {
      promises.push(this.setTimezoneOverride(config.timezone));
    }

    if (config.extraHeaders !== undefined) {
      promises.push(this.setExtraHeaders(config.extraHeaders));
    }

    if (
      config.userAgent !== undefined ||
      config.locale !== undefined ||
      config.clientHints !== undefined
    ) {
      promises.push(
        this.setUserAgentAndAcceptLanguage(
          config.userAgent,
          config.locale,
          config.clientHints,
        ),
      );
    }

    if (config.emulatedNetworkConditions !== undefined) {
      promises.push(
        this.setEmulatedNetworkConditions(config.emulatedNetworkConditions),
      );
    }

    await Promise.all(promises);
  }

  get topLevelId(): string {
    return (
      this.#browsingContextStorage.findTopLevelContextId(this.id) ?? this.id
    );
  }

  isSubscribedTo(moduleOrEvent: ChromiumBidi.EventNames): boolean {
    return this.#eventManager.subscriptionManager.isSubscribedTo(
      moduleOrEvent,
      this.topLevelId,
    );
  }

  #getDesiredFileDialogInterceptionMode(): FileDialogInterceptionMode {
    const config = this.contextConfigStorage.getActiveConfig(
      this.topLevelId,
      this.userContext,
    );
    if (config.fileDialogBehavior?.type === 'accept') {
      return 'browser-handle';
    }
    if (config.fileDialogBehavior?.type === 'dismiss') {
      return 'browser-cancel';
    }
    const ignoreFileDialog =
      (config.userPromptHandler?.file ??
        config.userPromptHandler?.default ??
        Session.UserPromptHandlerType.Ignore) ===
      Session.UserPromptHandlerType.Ignore;
    return ignoreFileDialog ? 'disabled' : 'legacy-cancel';
  }

  async updateFileDialogInterception(): Promise<void> {
    if (!CdpTarget.isFrameTarget(this.#targetType)) {
      // Page domain is only supported on frame targets.
      return;
    }
    await this.#fileDialogInterceptionMutex.run(async () => {
      const desiredMode = this.#getDesiredFileDialogInterceptionMode();
      if (this.#fileDialogInterceptionMode === desiredMode) {
        return;
      }

      try {
        await this.#cdpClient.sendCommand(
          'Page.setInterceptFileChooserDialog',
          FILE_DIALOG_INTERCEPTION_PARAMS[desiredMode],
        );
        this.#fileDialogInterceptionMode = desiredMode;
      } catch (err) {
        this.#logger?.(LogType.debugError)?.(err);
        const code = (err as {code?: number})?.code;
        const message = (err as {message?: unknown})?.message;
        if (
          code === CdpErrorConstants.METHOD_NOT_FOUND ||
          (code === CdpErrorConstants.GENERIC_ERROR &&
            message === 'Not allowed')
        ) {
          throw new UnsupportedOperationException(
            'Setting file dialog behavior is not supported',
          );
        }
        if (!this.#isExpectedError(err)) {
          throw err;
        }
      }
    });
  }

  async handleFileChooser(requestId: string): Promise<void> {
    const config = this.contextConfigStorage.getActiveConfig(
      this.topLevelId,
      this.userContext,
    );
    const behavior = config.fileDialogBehavior;
    if (behavior?.type !== 'accept') {
      // Leave dialogs intercepted directly by `goog:cdp` clients alone; when
      // leaving `handle` mode via BiDi, Chromium cancels any pending choosers.
      return;
    }

    try {
      await this.#cdpClient.sendCommand('Page.handleFileChooser', {
        requestId,
        action: 'accept',
        paths: behavior.paths,
      });
    } catch (err) {
      this.#logger?.(LogType.debugError)?.(err);
      const code = (err as {code?: number})?.code;
      if (code !== CdpErrorConstants.INVALID_PARAMS) {
        return;
      }
      // The browser rejected the paths as invalid (e.g. relative paths or
      // `..` components). Cancel the pending dialog instead per
      // `WebDriver BiDi file dialog opened`.
      try {
        await this.#cdpClient.sendCommand('Page.handleFileChooser', {
          requestId,
          action: 'cancel',
        });
      } catch (cancelErr) {
        this.#logger?.(LogType.debugError)?.(cancelErr);
      }
    }
  }

  async setGeolocationOverride(
    geolocation:
      | Emulation.GeolocationCoordinates
      | Emulation.GeolocationPositionError
      | null,
  ): Promise<void> {
    if (!CdpTarget.isFrameTarget(this.#targetType)) {
      // Geolocation override is only supported on frame targets.
      return;
    }
    if (geolocation === null) {
      await this.cdpClient.sendCommand('Emulation.clearGeolocationOverride');
    } else if ('type' in geolocation) {
      if (geolocation.type !== 'positionUnavailable') {
        // Unreachable. Handled by params parser.
        throw new UnknownErrorException(
          `Unknown geolocation error ${geolocation.type}`,
        );
      }
      // Omitting latitude, longitude or accuracy emulates position unavailable.
      await this.cdpClient.sendCommand('Emulation.setGeolocationOverride', {});
    } else if ('latitude' in geolocation) {
      await this.cdpClient.sendCommand('Emulation.setGeolocationOverride', {
        latitude: geolocation.latitude,
        longitude: geolocation.longitude,
        accuracy: geolocation.accuracy ?? 1,
        // `null` value is treated as "missing".
        altitude: geolocation.altitude ?? undefined,
        altitudeAccuracy: geolocation.altitudeAccuracy ?? undefined,
        heading: geolocation.heading ?? undefined,
        speed: geolocation.speed ?? undefined,
      });
    } else {
      // Unreachable. Handled by params parser.
      throw new UnknownErrorException(
        'Unexpected geolocation coordinates value',
      );
    }
  }

  async setTouchOverride(maxTouchPoints: number | null): Promise<void> {
    if (!CdpTarget.isFrameTarget(this.#targetType)) {
      // Touch emulation is only supported on frame targets.
      return;
    }
    const touchEmulationParams: Protocol.Emulation.SetTouchEmulationEnabledRequest =
      {
        enabled: maxTouchPoints !== null,
      };
    if (maxTouchPoints !== null) {
      touchEmulationParams.maxTouchPoints = maxTouchPoints;
    }
    await this.cdpClient.sendCommand(
      'Emulation.setTouchEmulationEnabled',
      touchEmulationParams,
    );
  }

  #toCdpScreenOrientationAngle(
    orientation: Emulation.ScreenOrientation | null,
  ): Protocol.Emulation.ScreenOrientation | null {
    if (orientation === null) {
      return null;
    }
    // https://w3c.github.io/screen-orientation/#the-current-screen-orientation-type-and-angle
    if (orientation.natural === Emulation.ScreenOrientationNatural.Portrait) {
      switch (orientation.type) {
        case 'portrait-primary':
          return {
            angle: 0,
            type: 'portraitPrimary',
          };
        case 'landscape-primary':
          return {
            angle: 90,
            type: 'landscapePrimary',
          };
        case 'portrait-secondary':
          return {
            angle: 180,
            type: 'portraitSecondary',
          };
        case 'landscape-secondary':
          return {
            angle: 270,
            type: 'landscapeSecondary',
          };
        default:
          // Unreachable.
          throw new UnknownErrorException(
            `Unexpected screen orientation type ${orientation.type}`,
          );
      }
    }
    if (orientation.natural === Emulation.ScreenOrientationNatural.Landscape) {
      switch (orientation.type) {
        case 'landscape-primary':
          return {
            angle: 0,
            type: 'landscapePrimary',
          };
        case 'portrait-primary':
          return {
            angle: 90,
            type: 'portraitPrimary',
          };
        case 'landscape-secondary':
          return {
            angle: 180,
            type: 'landscapeSecondary',
          };
        case 'portrait-secondary':
          return {
            angle: 270,
            type: 'portraitSecondary',
          };
        default:
          // Unreachable.
          throw new UnknownErrorException(
            `Unexpected screen orientation type ${orientation.type}`,
          );
      }
    }
    // Unreachable.
    throw new UnknownErrorException(
      `Unexpected orientation natural ${orientation.natural}`,
    );
  }

  async setLocaleOverride(locale: string | null): Promise<void> {
    if (locale === null) {
      await this.cdpClient.sendCommand('Emulation.setLocaleOverride', {});
    } else {
      await this.cdpClient.sendCommand('Emulation.setLocaleOverride', {
        locale,
      });
    }
  }

  async setBypassCSP(bypassCSP: true | null): Promise<void> {
    if (!CdpTarget.isFrameTarget(this.#targetType)) {
      // Bypassing CSP is only supported on frame targets.
      return;
    }
    // In Chromium, `Page.setBypassCSP` only takes effect when a new document is
    // created (i.e. on the next navigation), and does not bypass
    // `frame-ancestors`.
    await this.cdpClient.sendCommand('Page.setBypassCSP', {
      enabled: bypassCSP === true,
    });
  }

  async setScriptingEnabled(scriptingEnabled: false | null): Promise<void> {
    if (!CdpTarget.isFrameTarget(this.#targetType)) {
      // Disabling script execution is only supported on frame targets.
      return;
    }
    await this.cdpClient.sendCommand('Emulation.setScriptExecutionDisabled', {
      value: scriptingEnabled === false,
    });
  }

  async setTimezoneOverride(timezone: string | null): Promise<void> {
    if (timezone === null) {
      await this.cdpClient.sendCommand('Emulation.setTimezoneOverride', {
        // If empty, disables the override and restores default host system timezone.
        timezoneId: '',
      });
    } else {
      await this.cdpClient.sendCommand('Emulation.setTimezoneOverride', {
        timezoneId: timezone,
      });
    }
  }

  async setExtraHeaders(headers: Protocol.Network.Headers): Promise<void> {
    await this.cdpClient.sendCommand('Network.setExtraHTTPHeaders', {
      headers,
    });
  }

  async setUserAgentAndAcceptLanguage(
    userAgent: string | null | undefined,
    acceptLanguage: string | null | undefined,
    clientHints?: UAClientHints.UserAgentClientHints.ClientHintsMetadata | null,
  ): Promise<void> {
    const userAgentMetadata = clientHints
      ? {
          brands: clientHints.brands?.map((b) => ({
            brand: b.brand,
            version: b.version,
          })),
          fullVersionList: clientHints.fullVersionList,
          platform: clientHints.platform ?? '',
          platformVersion: clientHints.platformVersion ?? '',
          architecture: clientHints.architecture ?? '',
          model: clientHints.model ?? '',
          mobile: clientHints.mobile ?? false,
          bitness: clientHints.bitness ?? undefined,
          wow64: clientHints.wow64 ?? undefined,
          formFactors: clientHints.formFactors ?? undefined,
        }
      : undefined;

    await this.cdpClient.sendCommand('Emulation.setUserAgentOverride', {
      // `userAgent` is required if `userAgentMetadata` is provided.
      userAgent: userAgent || (userAgentMetadata ? this.#defaultUserAgent : ''),
      acceptLanguage: acceptLanguage ?? undefined,
      // We need to provide the platform to enable platform emulation.
      // Note that the value might be different from the one expected by the
      // legacy `navigator.platform` (e.g. `Win32` vs `Windows`).
      // https://github.com/w3c/webdriver-bidi/issues/1065
      platform: clientHints?.platform ?? undefined,
      userAgentMetadata,
    });
  }

  async setEmulatedNetworkConditions(
    networkConditions: Emulation.NetworkConditions | null,
  ): Promise<void> {
    if (networkConditions !== null && networkConditions.type !== 'offline') {
      throw new UnsupportedOperationException(
        `Unsupported network conditions ${networkConditions.type}`,
      );
    }

    await Promise.all([
      this.cdpClient.sendCommand('Network.emulateNetworkConditionsByRule', {
        offline: networkConditions?.type === 'offline',
        matchedNetworkConditions: [
          {
            urlPattern: '',
            latency: 0,
            downloadThroughput: -1,
            uploadThroughput: -1,
          },
        ],
      }),
      this.cdpClient.sendCommand('Network.overrideNetworkState', {
        offline: networkConditions?.type === 'offline',
        // TODO: restore the original `latency` value when emulation is removed.
        latency: 0,
        downloadThroughput: -1,
        uploadThroughput: -1,
      }),
    ]);
  }

  async setEmulatedMedia(
    mediaFeatures: Emulation.MediaFeatures | null,
    forcedColorsModeTheme: Emulation.ForcedColorsModeTheme | null,
  ): Promise<void> {
    if (!CdpTarget.isFrameTarget(this.#targetType)) {
      // Media emulation is only supported on frame targets.
      return;
    }
    const featuresMap = new Map<string, string>();
    if (forcedColorsModeTheme !== null) {
      featuresMap.set('forced-colors', 'active');
      featuresMap.set('prefers-color-scheme', forcedColorsModeTheme);
    }
    // Explicit `emulation.setMediaFeaturesOverride` values take precedence over
    // the defaults derived from `forcedColorsModeTheme` (BiDi spec §8.3.2).
    // Note: in Blink (`InspectorEmulationAgent::setEmulatedMedia`),
    // `prefers-color-scheme` also selects the forced-colors palette and
    // `forced-colors: none` disables forced colors entirely, so CDP cannot
    // currently decouple the forced-colors palette from those media queries.
    for (const [name, value] of Object.entries(mediaFeatures ?? {})) {
      if (value !== null && value !== undefined) {
        featuresMap.set(name, String(value));
      }
    }
    const features: Protocol.Emulation.MediaFeature[] = Array.from(
      featuresMap,
      ([name, value]) => ({name, value}),
    );

    await this.cdpClient.sendCommand('Emulation.setEmulatedMedia', {
      features,
    });
  }
}
