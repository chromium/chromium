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

import type {Protocol} from 'devtools-protocol';

import type {CdpClient, CdpEvents} from '../../../cdp/CdpClient.js';
import {
  BrowsingContext,
  ChromiumBidi,
  type Emulation,
  type GoogBrowsingContext,
  InvalidArgumentException,
  InvalidSelectorException,
  NoSuchElementException,
  NoSuchFrameException,
  NoSuchHistoryEntryException,
  NoSuchNodeException,
  Script,
  Session,
  type UAClientHints,
  UnableToCaptureScreenException,
  UnknownErrorException,
  UnsupportedOperationException,
} from '../../../protocol/protocol.js';
import {assert} from '../../../utils/assert.js';
import {Deferred} from '../../../utils/Deferred.js';
import {type LoggerFn, LogType} from '../../../utils/log.js';
import {getTimestamp} from '../../../utils/time.js';
import {inchesFromCm} from '../../../utils/unitConversions.js';
import {urlMatchesAboutBlank} from '../../../utils/urlHelpers.js';
import {uuidv4} from '../../../utils/uuid.js';
import type {ContextConfigStorage} from '../browser/ContextConfigStorage.js';
import type {CdpTarget} from '../cdp/CdpTarget.js';
import type {Realm} from '../script/Realm.js';
import type {RealmStorage} from '../script/RealmStorage.js';
import {getSharedId, parseSharedId} from '../script/SharedId.js';
import {WindowRealm} from '../script/WindowRealm.js';
import type {EventManager} from '../session/EventManager.js';

import type {BrowsingContextStorage} from './BrowsingContextStorage.js';
import {
  NavigationEventName,
  NavigationResult,
  type NavigationState,
  NavigationTracker,
} from './NavigationTracker.js';

/** Subscribes to the events of a CDP client. */
interface CdpEventSubscriber {
  on<Event extends keyof CdpEvents>(
    event: Event,
    handler: (params: CdpEvents[Event]) => void,
  ): void;
}

// Shared across all BrowsingContextImpl instances (including sibling Mapper
// instances in the same tab) so internal helper sandboxes stay hidden across
// mappers.
const HIDDEN_SANDBOX = uuidv4();

export class BrowsingContextImpl {
  static readonly LOGGER_PREFIX: `${LogType.debug}:browsingContext` =
    `${LogType.debug}:browsingContext` as const;

  /** Direct children browsing contexts. */
  readonly #children = new Set<BrowsingContext.BrowsingContext>();
  /** The ID of this browsing context. */
  readonly #id: BrowsingContext.BrowsingContext;
  readonly userContext: string;
  // Maps active CDP download GUIDs initiated in this context to their info from
  // `Browser.downloadWillBegin`. Required to populate `browsingContext.downloadEnd`
  // because CDP's `Browser.downloadProgress` event only provides `guid`, `state`,
  // and `filePath` (and does not include the downloaded resource's `url` or the
  // associated BiDi `navigation` ID).
  readonly #downloadIdToInfoMap = new Map<
    string,
    {url: string; navigation: string | null}
  >();

  /**
   * The ID of the parent browsing context.
   * If null, this is a top-level context.
   */
  #loaderId?: Protocol.Network.LoaderId;
  #parentId: BrowsingContext.BrowsingContext | null = null;
  #originalOpener?: string;

  #lifecycle = {
    DOMContentLoaded: new Deferred<void>(),
    load: new Deferred<void>(),
  };

  #cdpTarget: CdpTarget;
  #defaultRealmDeferred = new Deferred<Realm>();
  readonly #browsingContextStorage: BrowsingContextStorage;
  readonly #eventManager: EventManager;
  readonly #logger?: LoggerFn;
  readonly #navigationTracker: NavigationTracker;
  readonly #realmStorage: RealmStorage;
  readonly #configStorage: ContextConfigStorage;
  // Tracks the CDP listeners installed by `#initListeners`.
  #cdpListeners = new DisposableStack();

  // Set when the user prompt is opened. Required to provide the type in closing event.
  #lastUserPromptType?: BrowsingContext.UserPromptType;

  private constructor(
    id: BrowsingContext.BrowsingContext,
    parentId: BrowsingContext.BrowsingContext | null,
    userContext: string,
    cdpTarget: CdpTarget,
    eventManager: EventManager,
    browsingContextStorage: BrowsingContextStorage,
    realmStorage: RealmStorage,
    configStorage: ContextConfigStorage,
    url: string,
    originalOpener?: string,
    logger?: LoggerFn,
  ) {
    this.#cdpTarget = cdpTarget;
    this.#id = id;
    this.#parentId = parentId;
    this.userContext = userContext;
    this.#eventManager = eventManager;
    this.#browsingContextStorage = browsingContextStorage;
    this.#realmStorage = realmStorage;
    this.#configStorage = configStorage;
    this.#logger = logger;
    this.#originalOpener = originalOpener;

    // Register helper realm as hidden, so that it will not be reported to the user.
    this.#realmStorage.hiddenSandboxes.add(HIDDEN_SANDBOX);

    this.#navigationTracker = new NavigationTracker(
      url,
      id,
      eventManager,
      logger,
      this.userContext,
    );
  }

  static create(
    id: BrowsingContext.BrowsingContext,
    parentId: BrowsingContext.BrowsingContext | null,
    userContext: string,
    cdpTarget: CdpTarget,
    eventManager: EventManager,
    browsingContextStorage: BrowsingContextStorage,
    realmStorage: RealmStorage,
    configStorage: ContextConfigStorage,
    url: string,
    originalOpener?: string,
    logger?: LoggerFn,
  ): BrowsingContextImpl {
    const context = new BrowsingContextImpl(
      id,
      parentId,
      userContext,
      cdpTarget,
      eventManager,
      browsingContextStorage,
      realmStorage,
      configStorage,
      url,
      originalOpener,
      logger,
    );

    context.#initListeners();

    browsingContextStorage.addContext(context);
    if (!context.isTopLevelContext()) {
      // The parent context may not be in storage yet (e.g. reconnect) or may
      // have been disposed ahead of an out-of-process child target.
      context.parent?.addChild(context.id);
    }
    // Re-link any out-of-process children that outlived a previous instance of
    // this parent frame or attached before it.
    for (const existingContext of browsingContextStorage.getAllContexts()) {
      if (existingContext.parentId === context.id) {
        context.addChild(existingContext.id);
        existingContext.#initListeners();
      }
    }

    // Hold on the `contextCreated` event until the target is unblocked. This is required,
    // as the parent of the context can be set later in case of reconnecting to an
    // existing browser instance + OOPiF.
    eventManager.registerPromiseEvent(
      context.targetUnblockedOrThrow().then(
        () => {
          return {
            kind: 'success',
            value: {
              type: 'event',
              method: ChromiumBidi.BrowsingContext.EventNames.ContextCreated,
              // TODO: Populate `hasPlannedNavigation`
              // (https://github.com/w3c/webdriver-bidi/pull/1151). Cast keeps
              // the wire payload unchanged until it is implemented.
              params: {
                ...context.serializeToBidiValue(),
                // Hack to provide the initial URL of the context, as it can be changed
                // between the page target is attached and unblocked, as the page is not
                // fully paused in MPArch session (https://crbug.com/372842894).
                // TODO: remove once https://crbug.com/372842894 is addressed.
                url,
              } as BrowsingContext.ContextCreatedParameters,
            },
          };
        },
        (error) => {
          return {
            kind: 'error',
            error,
          };
        },
      ),
      context.id,
      ChromiumBidi.BrowsingContext.EventNames.ContextCreated,
    );

    return context;
  }

  /**
   * @see https://html.spec.whatwg.org/multipage/document-sequences.html#navigable
   */
  get navigableId(): string | undefined {
    return this.#loaderId;
  }

  get navigationId(): string {
    return this.#navigationTracker.currentNavigationId;
  }

  dispose(emitContextDestroyed: boolean): void {
    // A disposed context must not react to CDP events anymore.
    this.#cdpListeners.dispose();
    this.#navigationTracker.dispose();

    // Reject any pending callers awaiting the default realm when the context
    // is destroyed before its default realm is created.
    this.#defaultRealmDeferred.reject(
      new NoSuchFrameException(`Context ${this.id} was destroyed`),
    );

    this.#realmStorage.deleteRealms({
      browsingContextId: this.id,
    });

    // Delete context from the parent. An out-of-process descendant's target
    // can detach after an ancestor frame was already disposed; in that case
    // `this.top` stops below the top-level context and the ancestor's
    // `contextDestroyed` event already covered this subtree.
    const parent = this.parent;
    if (parent !== null) {
      parent.#children.delete(this.id);
    }

    // Fail all ongoing navigations.
    this.#failLifecycleIfNotFinished();

    if (emitContextDestroyed && this.top.isTopLevelContext()) {
      this.#eventManager.registerEvent(
        {
          type: 'event',
          method: ChromiumBidi.BrowsingContext.EventNames.ContextDestroyed,
          params: this.serializeToBidiValue(null),
        },
        this.id,
      );
    }

    // Dispose same-target children after the events are emitted.
    this.#deleteAllChildren();

    this.#eventManager.clearBufferedEvents(this.id);

    this.#browsingContextStorage.deleteContextById(this.id);
  }

  /** Returns the ID of this context. */
  get id(): BrowsingContext.BrowsingContext {
    return this.#id;
  }

  /** Returns the parent context ID. */
  get parentId(): BrowsingContext.BrowsingContext | null {
    return this.#parentId;
  }

  /** Sets the parent context ID and updates parent's children. */
  set parentId(parentId: BrowsingContext.BrowsingContext | null) {
    if (this.#parentId !== null) {
      this.#logger?.(LogType.debugError)?.('Parent context already set');
      // Cannot do anything except logging, as throwing will stop event processing. So
      // just return,
      return;
    }
    if (parentId === null) {
      return;
    }
    const parent = this.#browsingContextStorage.findContext(parentId);
    if (parent === undefined) {
      this.#logger?.(LogType.debugError)?.(
        `Parent context ${parentId} not found`,
      );
      return;
    }
    // Reject parents that are descendants of this context to prevent cycles in
    // `top` and `allChildren`.
    for (
      let ancestor: BrowsingContextImpl | null = parent;
      ancestor !== null;
      ancestor = ancestor.parent
    ) {
      if (ancestor === this) {
        this.#logger?.(LogType.debugError)?.(
          `Parent context ${parentId} would create a cycle for ${this.id}`,
        );
        return;
      }
    }

    this.#parentId = parentId;
    parent.addChild(this.id);
    // The top-level context is known only now: move the dialog listeners to
    // its CDP target.
    this.#initListeners();
  }

  /** Returns the parent context, or null if top-level or already disposed. */
  get parent(): BrowsingContextImpl | null {
    if (this.parentId === null) {
      return null;
    }
    // Return null instead of throwing when an ancestor frame was disposed
    // before an out-of-process descendant's target detached.
    return this.#browsingContextStorage.findContext(this.parentId) ?? null;
  }

  /** Returns all direct children contexts. */
  get directChildren(): BrowsingContextImpl[] {
    return [...this.#children].map((id) =>
      this.#browsingContextStorage.getContext(id),
    );
  }

  /** Returns all children contexts, flattened. */
  get allChildren(): BrowsingContextImpl[] {
    const children = this.directChildren;
    return children.concat(...children.map((child) => child.allChildren));
  }

  /**
   * Returns true if this is a top-level context.
   * This is the case whenever the parent context ID is null.
   */
  isTopLevelContext(): boolean {
    return this.#parentId === null;
  }

  get top(): BrowsingContextImpl {
    // eslint-disable-next-line @typescript-eslint/no-this-alias
    let topContext: BrowsingContextImpl = this;
    let parent = topContext.parent;
    while (parent) {
      topContext = parent;
      parent = topContext.parent;
    }
    return topContext;
  }

  addChild(childId: BrowsingContext.BrowsingContext): void {
    this.#children.add(childId);
  }

  #deleteAllChildren(emitContextDestroyed: boolean = false) {
    // Dispose only same-process children (frames without their own target),
    // including ones inherited from a parent session before this frame moved to
    // its own target. Out-of-process children (`child.cdpTarget.id ===
    // child.id`) own their `CdpTarget` and are disposed on
    // `Target.detachedFromTarget`, preventing a parent renderer from evicting
    // and re-attaching them.
    for (const child of this.directChildren) {
      if (child.cdpTarget.id !== child.id) {
        child.dispose(emitContextDestroyed);
      }
    }
  }

  get cdpTarget(): CdpTarget {
    return this.#cdpTarget;
  }

  updateCdpTarget(cdpTarget: CdpTarget): void {
    this.#cdpTarget = cdpTarget;
    if (this.#defaultRealmDeferred.isFinished) {
      this.#defaultRealmDeferred = new Deferred<Realm>();
    }
    this.#initListeners();
  }

  get url(): string {
    return this.#navigationTracker.url;
  }

  async lifecycleLoaded(): Promise<void> {
    await this.#lifecycle.load;
  }

  async targetUnblockedOrThrow(): Promise<void> {
    const result = await this.#cdpTarget.unblocked;
    if (result.kind === 'error') {
      throw result.error;
    }
  }

  /** Returns a sandbox for internal helper scripts which is not exposed to the user.*/
  async getOrCreateHiddenSandbox(): Promise<Realm> {
    return await this.#getOrCreateSandboxInternal(HIDDEN_SANDBOX);
  }

  /** Returns a sandbox which is exposed to user. */
  async getOrCreateUserSandbox(
    sandbox: string | undefined,
    useSandboxWorld = false,
  ): Promise<Realm> {
    const realm = await this.#getOrCreateSandboxInternal(
      sandbox,
      useSandboxWorld,
    );
    if (realm.isHidden()) {
      throw new NoSuchFrameException(`Realm "${sandbox}" not found`);
    }
    return realm;
  }

  async #getOrCreateSandboxInternal(
    sandbox: string | undefined,
    useSandboxWorld = false,
  ): Promise<Realm> {
    // Always await the default realm first so that sandbox creation waits for
    // the active document to be ready rather than creating an isolated world
    // on a loading or provisional document.
    const defaultRealm = await this.#defaultRealmDeferred;

    if (sandbox === undefined || sandbox === '') {
      assert(!useSandboxWorld);
      return defaultRealm;
    }

    let maybeSandboxes = this.#realmStorage.findRealms({
      browsingContextId: this.id,
      sandbox,
      isSandboxWorld: useSandboxWorld,
    });

    if (maybeSandboxes.length === 0) {
      await this.#cdpTarget.cdpClient.sendCommand('Page.createIsolatedWorld', {
        frameId: this.id,
        worldName: sandbox,
        ...(useSandboxWorld ? {sandboxWorld: true} : {}),
      });
      // `Runtime.executionContextCreated` should be emitted by the time the
      // previous command is done.
      maybeSandboxes = this.#realmStorage.findRealms({
        browsingContextId: this.id,
        sandbox,
        isSandboxWorld: useSandboxWorld,
      });
      assert(maybeSandboxes.length !== 0);
    }
    // It's possible for more than one sandbox to be created due to provisional
    // frames. In this case, it's always the first one (i.e. the oldest one)
    // that is more relevant since the user may have set that one up already
    // through evaluation.
    return maybeSandboxes[0]!;
  }

  /**
   * Implements https://w3c.github.io/webdriver-bidi/#get-the-navigable-info.
   */
  serializeToBidiValue(
    maxDepth: number | null = 0,
    addParentField = true,
  ): BrowsingContext.Info {
    return {
      context: this.#id,
      url: this.url,
      userContext: this.userContext,
      originalOpener: this.#originalOpener ?? null,
      clientWindow: `${this.cdpTarget.windowId}`,
      children:
        maxDepth === null || maxDepth > 0
          ? this.directChildren.map((c) =>
              c.serializeToBidiValue(
                maxDepth === null ? maxDepth : maxDepth - 1,
                false,
              ),
            )
          : null,
      ...(addParentField ? {parent: this.#parentId} : {}),
    };
  }

  onTargetInfoChanged(params: Protocol.Target.TargetInfoChangedEvent): void {
    this.#navigationTracker.onTargetInfoChanged(params.targetInfo.url);
  }

  /**
   * Returns a subscriber to the given CDP client's events which remembers how
   * to unsubscribe, so that the listeners can be dropped when the context
   * changes its CDP target or is disposed.
   */
  #subscriberFor(cdpClient: CdpClient): CdpEventSubscriber {
    return {
      on: <Event extends keyof CdpEvents>(
        event: Event,
        handler: (params: CdpEvents[Event]) => void,
      ) => {
        cdpClient.on(event, handler);
        this.#cdpListeners.defer(() => cdpClient.off(event, handler));
      },
    };
  }

  #initListeners() {
    // Drop the listeners of the previous CDP target: events from a session
    // that no longer hosts this frame must not change its state.
    this.#cdpListeners.dispose();
    this.#cdpListeners = new DisposableStack();
    const cdpTargetClientSubscriber = this.#subscriberFor(
      this.#cdpTarget.cdpClient,
    );
    const cdpTargetBrowserClientSubscriber = this.#subscriberFor(
      this.#cdpTarget.browserCdpClient,
    );
    // JavaScript dialogs of any frame are reported by the top-level page
    // target, which also handles them (see `handleUserPrompt`).
    const dialogCdpClientSubscriber = this.#subscriberFor(
      this.top.#cdpTarget.cdpClient,
    );

    cdpTargetClientSubscriber.on('Network.loadingFailed', (params) => {
      // Detect navigation errors like `net::ERR_BLOCKED_BY_RESPONSE`.
      // Network related to navigation has request id equals to navigation's loader id.
      this.#navigationTracker.networkLoadingFailed(
        params.requestId,
        params.errorText,
      );
    });

    cdpTargetClientSubscriber.on('Page.fileChooserOpened', (params) => {
      if (this.id !== params.frameId) {
        return;
      }

      if (this.#loaderId === undefined) {
        this.#logger?.(LogType.debugError)?.(
          'LoaderId should be defined when file upload is shown',
          params,
        );
      } else {
        const element =
          params.backendNodeId === undefined
            ? undefined
            : {
                sharedId: getSharedId(
                  this.id,
                  this.#loaderId,
                  params.backendNodeId,
                ),
              };
        this.#eventManager.registerEvent(
          {
            type: 'event',
            method: ChromiumBidi.Input.EventNames.FileDialogOpened,
            params: {
              context: this.id,
              multiple: params.mode === 'selectMultiple',
              element,
              userContext: this.userContext,
            },
          },
          this.id,
        );
      }

      if (params.requestId !== undefined) {
        void this.#cdpTarget.handleFileChooser(params.requestId);
      }
    });

    cdpTargetClientSubscriber.on('Page.frameNavigated', (params) => {
      if (this.id !== params.frame.id) {
        return;
      }
      this.#navigationTracker.frameNavigated(
        params.frame.url + (params.frame.urlFragment ?? ''),
        params.frame.loaderId,
        // `unreachableUrl` indicates if the navigation failed.
        params.frame.unreachableUrl,
        params.type,
      );

      // If the execution context was reused (e.g. navigating from initial about:blank
      // to a same-site URL), no `Runtime.executionContextCreated` event is emitted.
      // If we reset the default realm deferred in `Page.frameStartedNavigating`,
      // we must resolve it here to prevent it from hanging forever.
      if (!this.#defaultRealmDeferred.isFinished) {
        const defaultRealms = this.#realmStorage.findRealms({
          browsingContextId: this.id,
          sandbox: null,
        });
        if (defaultRealms.length > 0) {
          this.#defaultRealmDeferred.resolve(defaultRealms[0]!);
        }
      }

      // At the point the page is initialized, all the nested iframes from the
      // previous page are detached and realms are destroyed.
      // Delete children from context.
      this.#deleteAllChildren();

      this.#documentChanged(params.frame.loaderId);
      if (params.type === 'BackForwardCacheRestore') {
        // BFCache restores do not re-emit `DOMContentLoaded` or `load` lifecycle
        // events because the restored document has already loaded.
        this.#lifecycle.DOMContentLoaded.resolve();
        this.#lifecycle.load.resolve();
      }
    });

    cdpTargetClientSubscriber.on('Page.frameStartedNavigating', (params) => {
      if (this.id !== params.frameId) {
        return;
      }

      // When a newly opened context (e.g. via `window.open(url)`) starts its
      // initial navigation to a non-`about:blank` URL, reset `#defaultRealmDeferred`
      // so that commands awaiting the context's default realm wait for the
      // navigating document's default realm to be created.
      if (
        this.#navigationTracker.isInitialNavigation &&
        !urlMatchesAboutBlank(params.url)
      ) {
        if (this.#defaultRealmDeferred.isFinished) {
          this.#defaultRealmDeferred = new Deferred<Realm>();
        }
      }

      this.#navigationTracker.frameStartedNavigating(
        params.url,
        params.loaderId,
        params.navigationType,
      );
    });

    cdpTargetClientSubscriber.on('Page.navigatedWithinDocument', (params) => {
      if (this.id !== params.frameId) {
        return;
      }
      this.#navigationTracker.navigatedWithinDocument(
        params.url,
        params.navigationType,
      );
      if (params.navigationType === 'historyApi') {
        this.#eventManager.registerEvent(
          {
            type: 'event',
            method: 'browsingContext.historyUpdated',
            params: {
              context: this.id,
              timestamp: getTimestamp(),
              url: this.#navigationTracker.url,
              userContext: this.userContext,
            },
          },
          this.id,
        );
        return;
      }
    });

    cdpTargetClientSubscriber.on('Page.lifecycleEvent', (params) => {
      if (this.id !== params.frameId) {
        return;
      }

      if (params.name === 'init') {
        this.#documentChanged(params.loaderId);
        return;
      }

      if (params.name === 'commit') {
        this.#loaderId = params.loaderId;
        return;
      }

      // If mapper attached to the page late, it might miss init and
      // commit events. In that case, save the first loaderId for this
      // frameId.
      if (!this.#loaderId) {
        this.#loaderId = params.loaderId;
      }

      // Ignore event from not current navigation.
      if (params.loaderId !== this.#loaderId) {
        return;
      }

      switch (params.name) {
        case 'DOMContentLoaded':
          if (!this.#navigationTracker.isInitialNavigation) {
            // Do not emit for the initial navigation.
            this.#eventManager.registerEvent(
              {
                type: 'event',
                method:
                  ChromiumBidi.BrowsingContext.EventNames.DomContentLoaded,
                params: {
                  context: this.id,
                  // The event belongs to the document of `params.loaderId`.
                  // It must not use the ID of a pending navigation, which
                  // has not committed yet (e.g. after a failed navigation,
                  // the error page can fire lifecycle events after the next
                  // navigation starts).
                  navigation: this.#navigationTracker.navigationIdForLoaderId(
                    params.loaderId,
                  ),
                  timestamp: getTimestamp(),
                  url: this.#navigationTracker.url,
                  userContext: this.userContext,
                },
              },
              this.id,
            );
          }
          this.#lifecycle.DOMContentLoaded.resolve();
          break;

        case 'load':
          if (!this.#navigationTracker.isInitialNavigation) {
            // Do not emit for the initial navigation.
            this.#eventManager.registerEvent(
              {
                type: 'event',
                method: ChromiumBidi.BrowsingContext.EventNames.Load,
                params: {
                  context: this.id,
                  // The event belongs to the document of `params.loaderId`.
                  // It must not use the ID of a pending navigation, which
                  // has not committed yet (e.g. after a failed navigation,
                  // the error page can fire lifecycle events after the next
                  // navigation starts).
                  navigation: this.#navigationTracker.navigationIdForLoaderId(
                    params.loaderId,
                  ),
                  timestamp: getTimestamp(),
                  url: this.#navigationTracker.url,
                  userContext: this.userContext,
                },
              },
              this.id,
            );
          }
          // The initial navigation is finished.
          this.#navigationTracker.loadPageEvent(params.loaderId);
          this.#lifecycle.load.resolve();
          break;
      }
    });

    cdpTargetClientSubscriber.on(
      'Runtime.executionContextCreated',
      (params) => {
        const {auxData, name, uniqueId, id} = params.context;
        if (!auxData || auxData.frameId !== this.id) {
          return;
        }

        if (
          (auxData.type === 'isolated' || auxData.type === 'sandbox') &&
          name === ''
        ) {
          // This is an internal isolated/sandbox realm and it is not expected to be exposed to
          // WebDriver BiDi users. Ignore it.
          return;
        }

        let origin: string;
        let sandbox: string | undefined;
        let isSandboxWorld = false;
        // Only these execution contexts are supported for now.
        switch (auxData.type) {
          case 'sandbox':
          case 'isolated':
            isSandboxWorld = auxData.type === 'sandbox';
            sandbox = name;
            // Sandbox should have the same origin as the context itself, but in CDP
            // it has an empty one.
            if (!this.#defaultRealmDeferred.isFinished) {
              this.#logger?.(LogType.debugError)?.(
                'Unexpectedly, isolated realm created before the default one',
              );
            }
            origin = this.#defaultRealmDeferred.isFinished
              ? this.#defaultRealmDeferred.result.origin
              : // This fallback is not expected to be ever reached.
                '';
            break;
          case 'default':
            origin = serializeOrigin(params.context.origin);
            break;
          default:
            return;
        }
        const realm = new WindowRealm(
          this.id,
          this.#browsingContextStorage,
          this.#cdpTarget.cdpClient,
          this.#eventManager,
          id,
          this.#logger,
          origin,
          uniqueId,
          this.#realmStorage,
          sandbox,
          isSandboxWorld,
        );

        if (auxData.isDefault) {
          // If `#defaultRealmDeferred` was already resolved to a previous realm
          // (without a preceding reset), replace it with a fresh Deferred so
          // calling `resolve(realm)` updates it to the new default realm.
          if (this.#defaultRealmDeferred.isFinished) {
            this.#defaultRealmDeferred = new Deferred<Realm>();
          }
          this.#defaultRealmDeferred.resolve(realm);
        }

        // Initialize ChannelProxy listeners for all the channels of all the
        // preload scripts related to this BrowsingContext and sandbox.
        void Promise.all(
          this.#cdpTarget
            .getChannels(sandbox)
            .map((channel) =>
              channel.startListenerFromWindow(realm, this.#eventManager),
            ),
        );
      },
    );

    cdpTargetClientSubscriber.on(
      'Runtime.executionContextDestroyed',
      (params) => {
        // If the destroyed context is the currently resolved default realm,
        // reset `#defaultRealmDeferred` to pending so subsequent callers wait
        // for the next default realm.
        if (
          this.#defaultRealmDeferred.isFinished &&
          this.#defaultRealmDeferred.result.executionContextId ===
            params.executionContextId
        ) {
          this.#defaultRealmDeferred = new Deferred<Realm>();
        }

        this.#realmStorage.deleteRealms({
          cdpSessionId: this.#cdpTarget.cdpSessionId,
          executionContextId: params.executionContextId,
        });
      },
    );

    cdpTargetClientSubscriber.on('Runtime.executionContextsCleared', () => {
      // Only replace `#defaultRealmDeferred` if it was already resolved.
      // If it is currently pending, do not reject it so callers waiting for
      // a navigating context's realm will resolve when the new default realm
      // is created.
      if (this.#defaultRealmDeferred.isFinished) {
        this.#defaultRealmDeferred = new Deferred<Realm>();
      }
      this.#realmStorage.deleteRealms({
        cdpSessionId: this.#cdpTarget.cdpSessionId,
      });
    });

    dialogCdpClientSubscriber.on('Page.javascriptDialogClosed', (params) => {
      // Checking for `params.frameId` for comptaibility with Chrome
      // versions that do not have a frameId. TODO: remove once
      // https://crrev.com/c/6487891 is in stable.
      if (params.frameId && this.id !== params.frameId) {
        return;
      }
      if (
        !params.frameId &&
        this.#parentId &&
        // Use `this.parent` so a disposed parent frame does not throw.
        this.#cdpTarget.cdpClient !== this.parent?.cdpTarget.cdpClient
      ) {
        // If CDP event `Page.javascriptDialogClosed` does not have a frameId, this
        // heuristic emits the event only for top-level per-cdp target context, ignoring
        // the event for same-process iframes. So the event will be emitted only once per
        // CDP target. TODO: remove once https://crrev.com/c/6487891 is in stable.
        return;
      }
      const accepted = params.result;
      if (this.#lastUserPromptType === undefined) {
        this.#logger?.(LogType.debugError)?.(
          'Unexpectedly no opening prompt event before closing one',
        );
      }
      this.#eventManager.registerEvent(
        {
          type: 'event',
          method: ChromiumBidi.BrowsingContext.EventNames.UserPromptClosed,
          params: {
            context: this.id,
            accepted,
            // `lastUserPromptType` should never be undefined here, so fallback to
            // `UNKNOWN`. The fallback is required to prevent tests from hanging while
            // waiting for the closing event. The cast is required, as the `UNKNOWN` value
            // is not standard.
            type:
              this.#lastUserPromptType ??
              ('UNKNOWN' as BrowsingContext.UserPromptType),
            userContext: this.userContext,
            userText:
              accepted && params.userInput ? params.userInput : undefined,
          },
        },
        this.id,
      );
      this.#lastUserPromptType = undefined;
    });

    dialogCdpClientSubscriber.on('Page.javascriptDialogOpening', (params) => {
      // Checking for `params.frameId` for comptaibility with Chrome
      // versions that do not have a frameId. TODO: remove once
      // https://crrev.com/c/6487891 is in stable.
      if (params.frameId && this.id !== params.frameId) {
        return;
      }
      if (
        !params.frameId &&
        this.#parentId &&
        // Use `this.parent` so a disposed parent frame does not throw.
        this.#cdpTarget.cdpClient !== this.parent?.cdpTarget.cdpClient
      ) {
        // If CDP event `Page.javascriptDialogClosed` does not have a frameId, this
        // heuristic emits the event only for top-level per-cdp target context, ignoring
        // the event for same-process iframes. So the event will be emitted only once per
        // CDP target. TODO: remove once https://crrev.com/c/6487891 is in stable.
        return;
      }
      const promptType = BrowsingContextImpl.#getPromptType(params.type);
      // Set the last prompt type to provide it in closing event.
      this.#lastUserPromptType = promptType;
      const promptHandler = this.#getPromptHandler(promptType);
      this.#eventManager.registerEvent(
        {
          type: 'event',
          method: ChromiumBidi.BrowsingContext.EventNames.UserPromptOpened,
          params: {
            context: this.id,
            handler: promptHandler,
            type: promptType,
            message: params.message,
            userContext: this.userContext,
            ...(params.type === 'prompt'
              ? {defaultValue: params.defaultPrompt}
              : {}),
          },
        },
        this.id,
      );

      const handlePromptAutomatically = (accept: boolean) => {
        void this.handleUserPrompt(accept).catch((error) => {
          // Another Mapper instance or session teardown may have already
          // closed the dialog or detached the session while this command was
          // in flight.
          if (
            !this.#cdpTarget.cdpClient.isCloseError(error) &&
            !(error as {message?: string})?.message?.includes(
              'No dialog is showing',
            )
          ) {
            this.#logger?.(LogType.debugError)?.(error);
          }
        });
      };

      switch (promptHandler) {
        // Based on `unhandledPromptBehavior`, check if the prompt should be handled
        // automatically (`accept`, `dismiss`) or wait for the user to do it.
        case Session.UserPromptHandlerType.Accept:
          handlePromptAutomatically(true);
          break;
        case Session.UserPromptHandlerType.Dismiss:
          handlePromptAutomatically(false);
          break;
        case Session.UserPromptHandlerType.Ignore:
          break;
      }
    });

    cdpTargetBrowserClientSubscriber.on(
      'Browser.downloadWillBegin',
      (params) => {
        if (this.id !== params.frameId) {
          return;
        }

        let openerContext: BrowsingContextImpl | undefined;
        if (
          this.#originalOpener !== undefined &&
          this.#navigationTracker.isInitialCommittedNavigation
        ) {
          openerContext = this.#browsingContextStorage.findContext(
            this.#originalOpener,
          );
        }
        const targetContext = openerContext ?? this;

        const navigation = this.#navigationTracker.downloadWillBegin();
        targetContext.#downloadIdToInfoMap.set(params.guid, {
          url: params.url,
          navigation,
        });

        if (openerContext !== undefined && navigation !== null) {
          // When a download starts in a temporary `_blank` browsing context
          // that has not committed any navigation, attribute the navigation
          // and download events to the opener context.
          this.#eventManager.registerEvent(
            {
              type: 'event',
              method: ChromiumBidi.BrowsingContext.EventNames.NavigationStarted,
              params: {
                context: openerContext.id,
                navigation,
                timestamp: getTimestamp(),
                url: params.url,
                userContext: openerContext.userContext,
              },
            },
            openerContext.id,
          );
        }

        this.#eventManager.registerEvent(
          {
            type: 'event',
            method: ChromiumBidi.BrowsingContext.EventNames.DownloadWillBegin,
            params: {
              context: targetContext.id,
              download: params.guid,
              suggestedFilename: params.suggestedFilename,
              navigation,
              timestamp: getTimestamp(),
              url: params.url,
              userContext: targetContext.userContext,
            },
          },
          targetContext.id,
        );
      },
    );

    cdpTargetBrowserClientSubscriber.on(
      'Browser.downloadProgress',
      (params) => {
        if (!this.#downloadIdToInfoMap.has(params.guid)) {
          // The event is not related to this browsing context.
          return;
        }

        if (params.state === 'inProgress') {
          // No need in reporting progress.
          return;
        }

        const {url, navigation} = this.#downloadIdToInfoMap.get(params.guid)!;
        this.#downloadIdToInfoMap.delete(params.guid);

        switch (params.state) {
          case 'canceled':
            this.#eventManager.registerEvent(
              {
                type: 'event',
                method: ChromiumBidi.BrowsingContext.EventNames.DownloadEnd,
                params: {
                  status: 'canceled',
                  context: this.id,
                  download: params.guid,
                  navigation,
                  timestamp: getTimestamp(),
                  url,
                  userContext: this.userContext,
                },
              },
              this.id,
            );
            break;
          case 'completed':
            this.#eventManager.registerEvent(
              {
                type: 'event',
                method: ChromiumBidi.BrowsingContext.EventNames.DownloadEnd,
                params: {
                  filepath: params.filePath ?? null,
                  status: 'complete',
                  context: this.id,
                  download: params.guid,
                  navigation,
                  timestamp: getTimestamp(),
                  url,
                  userContext: this.userContext,
                },
              },
              this.id,
            );
            break;
          default:
            // Unreachable.
            throw new UnknownErrorException(
              `Unknown download state: ${params.state}`,
            );
        }
      },
    );
  }

  static #getPromptType(
    cdpType: Protocol.Page.DialogType,
  ): BrowsingContext.UserPromptType {
    switch (cdpType) {
      case 'alert':
        return BrowsingContext.UserPromptType.Alert;
      case 'beforeunload':
        return BrowsingContext.UserPromptType.Beforeunload;
      case 'confirm':
        return BrowsingContext.UserPromptType.Confirm;
      case 'prompt':
        return BrowsingContext.UserPromptType.Prompt;
    }
  }

  /**
   * Returns either custom UserContext's prompt handler, global or default one.
   */
  #getPromptHandler(
    promptType: BrowsingContext.UserPromptType,
  ): Session.UserPromptHandlerType {
    const defaultPromptHandler = Session.UserPromptHandlerType.Dismiss;
    const contextConfig = this.#configStorage.getActiveConfig(
      this.top.id,
      this.userContext,
    );

    switch (promptType) {
      case BrowsingContext.UserPromptType.Alert:
        return (
          contextConfig.userPromptHandler?.alert ??
          contextConfig.userPromptHandler?.default ??
          defaultPromptHandler
        );
      case BrowsingContext.UserPromptType.Beforeunload:
        return (
          contextConfig.userPromptHandler?.beforeUnload ??
          contextConfig.userPromptHandler?.default ??
          // In WebDriver Classic spec, `beforeUnload` prompt should be accepted by
          // default. Step 4 of "Get the prompt handler" algorithm
          // (https://w3c.github.io/webdriver/#dfn-get-the-prompt-handler):
          // > If type is "beforeUnload", return a prompt handler configuration with
          //   handler "accept" and notify false.
          Session.UserPromptHandlerType.Accept
        );
      case BrowsingContext.UserPromptType.Confirm:
        return (
          contextConfig.userPromptHandler?.confirm ??
          contextConfig.userPromptHandler?.default ??
          defaultPromptHandler
        );
      case BrowsingContext.UserPromptType.Prompt:
        return (
          contextConfig.userPromptHandler?.prompt ??
          contextConfig.userPromptHandler?.default ??
          defaultPromptHandler
        );
    }
  }

  #documentChanged(loaderId?: Protocol.Network.LoaderId) {
    if (loaderId === undefined || this.#loaderId === loaderId) {
      return;
    }

    // Document changed.
    this.#resetLifecycleIfFinished();
    this.#loaderId = loaderId;
    // Delete all child iframes and notify about top level destruction.
    this.#deleteAllChildren(true);
  }

  #resetLifecycleIfFinished() {
    if (this.#lifecycle.DOMContentLoaded.isFinished) {
      this.#lifecycle.DOMContentLoaded = new Deferred();
    } else {
      this.#logger?.(BrowsingContextImpl.LOGGER_PREFIX)?.(
        'Document changed (DOMContentLoaded)',
      );
    }

    if (this.#lifecycle.load.isFinished) {
      this.#lifecycle.load = new Deferred();
    } else {
      this.#logger?.(BrowsingContextImpl.LOGGER_PREFIX)?.(
        'Document changed (load)',
      );
    }
  }

  #failLifecycleIfNotFinished() {
    if (!this.#lifecycle.DOMContentLoaded.isFinished) {
      this.#lifecycle.DOMContentLoaded.reject(
        new UnknownErrorException('navigation canceled'),
      );
    }

    if (!this.#lifecycle.load.isFinished) {
      this.#lifecycle.load.reject(
        new UnknownErrorException('navigation canceled'),
      );
    }
  }

  async navigate(
    url: string,
    wait: BrowsingContext.ReadinessState,
  ): Promise<BrowsingContext.NavigateResult> {
    try {
      new URL(url);
    } catch {
      throw new InvalidArgumentException(`Invalid URL: ${url}`);
    }

    await this.targetUnblockedOrThrow();

    const navigationState =
      this.#navigationTracker.createPendingNavigation(url);

    // Navigate and wait for the result. If the navigation fails, the error event is
    // emitted and the promise is rejected.
    const cdpNavigatePromise = (async () => {
      const cdpNavigateResult = await this.#cdpTarget.cdpClient.sendCommand(
        'Page.navigate',
        {
          url,
          frameId: this.id,
        },
      );

      if (cdpNavigateResult.errorText) {
        // If navigation failed, no pending navigation is left.
        this.#navigationTracker.failNavigation(
          navigationState,
          cdpNavigateResult.errorText,
        );
        throw new UnknownErrorException(cdpNavigateResult.errorText);
      }

      this.#navigationTracker.navigationCommandFinished(
        navigationState,
        cdpNavigateResult.loaderId,
      );

      this.#documentChanged(cdpNavigateResult.loaderId);
    })();

    // Wait for either the navigation is finished or canceled by another navigation.
    const result = await Promise.race([
      // No `loaderId` means same-document navigation.
      this.#waitNavigation(wait, cdpNavigatePromise, navigationState),
      // Throw an error if the navigation is canceled.
      navigationState.finished,
    ]);

    if (result instanceof NavigationResult) {
      if (
        // TODO: check after decision on the spec is done:
        //  https://github.com/w3c/webdriver-bidi/issues/799.
        result.eventName === NavigationEventName.NavigationAborted ||
        result.eventName === NavigationEventName.NavigationFailed
      ) {
        throw new UnknownErrorException(result.message ?? 'unknown exception');
      }
    }

    return {
      navigation: navigationState.navigationId,
      // Url can change due to redirects. Get the one from commandNavigation.
      url: navigationState.url,
    };
  }

  async #waitNavigation(
    wait: BrowsingContext.ReadinessState,
    cdpCommandPromise: Promise<void>,
    navigationState: NavigationState,
  ) {
    await Promise.all([navigationState.committed, cdpCommandPromise]);

    if (wait === BrowsingContext.ReadinessState.None) {
      return;
    }

    if (navigationState.isFragmentNavigation === true) {
      // After the cdp command is finished, the `fragmentNavigation` should be already
      // settled. If it's the fragment navigation, wait for the `navigationStatus` to be
      // finished, which happens after the fragment navigation happened. No need to wait for
      // DOM events.
      await navigationState.finished;
      return;
    }

    if (wait === BrowsingContext.ReadinessState.Interactive) {
      await this.#lifecycle.DOMContentLoaded;
      return;
    }

    if (wait === BrowsingContext.ReadinessState.Complete) {
      await this.#lifecycle.load;
      return;
    }

    throw new InvalidArgumentException(
      `Wait condition ${wait} is not supported`,
    );
  }

  // TODO: support concurrent navigations analogous to `navigate`.
  async reload(
    ignoreCache: boolean,
    wait: BrowsingContext.ReadinessState,
  ): Promise<BrowsingContext.NavigateResult> {
    await this.targetUnblockedOrThrow();

    this.#resetLifecycleIfFinished();

    const navigationState = this.#navigationTracker.createPendingNavigation(
      this.#navigationTracker.url,
    );

    const cdpReloadPromise = this.#cdpTarget.cdpClient.sendCommand(
      'Page.reload',
      {
        ignoreCache,
      },
    );

    // Wait for either the navigation is finished or canceled by another navigation.
    const result = await Promise.race([
      // No `loaderId` means same-document navigation.
      this.#waitNavigation(wait, cdpReloadPromise, navigationState),
      // Throw an error if the navigation is canceled.
      navigationState.finished,
    ]);

    if (result instanceof NavigationResult) {
      if (
        result.eventName === NavigationEventName.NavigationAborted ||
        result.eventName === NavigationEventName.NavigationFailed
      ) {
        throw new UnknownErrorException(result.message ?? 'unknown exception');
      }
    }

    return {
      navigation: navigationState.navigationId,
      // Url can change due to redirects. Get the one from commandNavigation.
      url: navigationState.url,
    };
  }

  async setViewport(
    viewport: BrowsingContext.Viewport | null,
    devicePixelRatio: number | null,
    screenOrientation: Emulation.ScreenOrientation | null,
  ): Promise<void> {
    // Set the target's viewport.
    const config = this.#configStorage.getActiveConfig(
      this.id,
      this.userContext,
    );
    await this.cdpTarget.setDeviceMetricsOverride(
      viewport,
      devicePixelRatio,
      screenOrientation,
      config.screenArea ?? null,
      config.scrollbarType ?? null,
      config.viewportMeta ?? null,
      config.textLayoutMode ?? null,
    );
  }

  async handleUserPrompt(accept?: boolean, userText?: string): Promise<void> {
    await this.top.#cdpTarget.cdpClient.sendCommand(
      'Page.handleJavaScriptDialog',
      {
        accept: accept ?? true,
        promptText: userText,
      },
    );
  }

  async activate(): Promise<void> {
    await this.#cdpTarget.cdpClient.sendCommand('Page.bringToFront');
  }

  async captureScreenshot(
    params: ChromiumBidi.WithGoogParams<BrowsingContext.CaptureScreenshotParameters>,
  ): Promise<BrowsingContext.CaptureScreenshotResult> {
    if (!this.isTopLevelContext()) {
      throw new UnsupportedOperationException(
        `Non-top-level 'context' (${params.context}) is currently not supported`,
      );
    }
    const formatParameters = getImageFormatParameters(params);

    let captureBeyondViewport = false;
    let script: string;
    params.origin ??= 'viewport';
    switch (params.origin) {
      case 'document': {
        script = String(() => {
          const element = document.documentElement;
          return {
            x: 0,
            y: 0,
            width: element.scrollWidth,
            height: element.scrollHeight,
          };
        });
        captureBeyondViewport = true;
        break;
      }
      case 'viewport': {
        script = String(() => {
          const viewport = window.visualViewport!;
          return {
            x: viewport.pageLeft,
            y: viewport.pageTop,
            width: viewport.width,
            height: viewport.height,
          };
        });
        break;
      }
    }
    const hiddenSandboxRealm = await this.getOrCreateHiddenSandbox();
    const originResult = await hiddenSandboxRealm.callFunction(script, false);
    assert(originResult.type === 'success');
    const origin = deserializeDOMRect(originResult.result);
    assert(origin);

    let rect = origin;
    if (params.clip) {
      const clip = params.clip;
      if (params.origin === 'viewport' && clip.type === 'box') {
        // For viewport origin, the clip is relative to the viewport, while the CDP
        // screenshot is relative to the document. So correction for the viewport position
        // is required.
        clip.x += origin.x;
        clip.y += origin.y;
      }
      rect = getIntersectionRect(await this.#parseRect(clip), origin);
    }

    if (rect.width === 0 || rect.height === 0) {
      throw new UnableToCaptureScreenException(
        `Unable to capture screenshot with zero dimensions: width=${rect.width}, height=${rect.height}`,
      );
    }

    // The specification requires `scale` to be reduced if the given `imageSize` dimensions
    // result in a smaller viewport scale relative to the unscaled CSS framebuffer dimensions.
    let scale = 1.0;
    if (params.imageSize) {
      if (
        params.imageSize.maxWidth !== undefined &&
        params.imageSize.maxWidth / rect.width < scale
      ) {
        scale = params.imageSize.maxWidth / rect.width;
      }
      if (
        params.imageSize.maxHeight !== undefined &&
        params.imageSize.maxHeight / rect.height < scale
      ) {
        scale = params.imageSize.maxHeight / rect.height;
      }
    }

    return await this.#cdpTarget.cdpClient.sendCommand(
      'Page.captureScreenshot',
      {
        // Standard BiDi options take precedence over `goog:` extensions.
        ...params['goog:params'],
        clip: {...rect, scale},
        ...formatParameters,
        captureBeyondViewport,
      } as Protocol.Page.CaptureScreenshotRequest,
    );
  }

  async print(
    params: ChromiumBidi.WithGoogParams<BrowsingContext.PrintParameters>,
  ): Promise<BrowsingContext.PrintResult> {
    if (!this.isTopLevelContext()) {
      throw new UnsupportedOperationException(
        'Printing of non-top level contexts is not supported',
      );
    }

    // Standard BiDi options set below take precedence over `goog:` extensions.
    const cdpParams: Protocol.Page.PrintToPDFRequest = {
      ...params['goog:params'],
    };

    if (params.background !== undefined) {
      cdpParams.printBackground = params.background;
    }
    if (params.margin?.bottom !== undefined) {
      cdpParams.marginBottom = inchesFromCm(params.margin.bottom);
    }
    if (params.margin?.left !== undefined) {
      cdpParams.marginLeft = inchesFromCm(params.margin.left);
    }
    if (params.margin?.right !== undefined) {
      cdpParams.marginRight = inchesFromCm(params.margin.right);
    }
    if (params.margin?.top !== undefined) {
      cdpParams.marginTop = inchesFromCm(params.margin.top);
    }
    if (params.orientation !== undefined) {
      cdpParams.landscape = params.orientation === 'landscape';
    }
    if (params.page?.height !== undefined) {
      cdpParams.paperHeight = inchesFromCm(params.page.height);
    }
    if (params.page?.width !== undefined) {
      cdpParams.paperWidth = inchesFromCm(params.page.width);
    }
    if (params.pageRanges !== undefined) {
      for (const range of params.pageRanges) {
        if (typeof range === 'number') {
          continue;
        }
        const rangeParts = range.split('-');
        if (rangeParts.length < 1 || rangeParts.length > 2) {
          throw new InvalidArgumentException(
            `Invalid page range: ${range} is not a valid integer range.`,
          );
        }
        if (rangeParts.length === 1) {
          void parseInteger(rangeParts[0] ?? '');
          continue;
        }
        let lowerBound: number;
        let upperBound: number;
        const [rangeLowerPart = '', rangeUpperPart = ''] = rangeParts;
        if (rangeLowerPart === '') {
          lowerBound = 1;
        } else {
          lowerBound = parseInteger(rangeLowerPart);
        }
        if (rangeUpperPart === '') {
          upperBound = Number.MAX_SAFE_INTEGER;
        } else {
          upperBound = parseInteger(rangeUpperPart);
        }
        if (lowerBound > upperBound) {
          throw new InvalidArgumentException(
            `Invalid page range: ${rangeLowerPart} > ${rangeUpperPart}`,
          );
        }
      }
      cdpParams.pageRanges = params.pageRanges.join(',');
    }
    if (params.scale !== undefined) {
      cdpParams.scale = params.scale;
    }
    if (params.shrinkToFit !== undefined) {
      cdpParams.preferCSSPageSize = !params.shrinkToFit;
    }

    try {
      const result = await this.#cdpTarget.cdpClient.sendCommand(
        'Page.printToPDF',
        cdpParams,
      );
      return {
        data: result.data,
      };
    } catch (error) {
      // Effectively zero dimensions.
      if (
        (error as Error).message ===
        'invalid print parameters: content area is empty'
      ) {
        throw new UnsupportedOperationException((error as Error).message);
      }
      throw error;
    }
  }

  /**
   * See
   * https://w3c.github.io/webdriver-bidi/#:~:text=If%20command%20parameters%20contains%20%22clip%22%3A
   */
  async #parseRect(clip: BrowsingContext.ClipRectangle) {
    switch (clip.type) {
      case 'box':
        return {x: clip.x, y: clip.y, width: clip.width, height: clip.height};
      case 'element': {
        const hiddenSandboxRealm = await this.getOrCreateHiddenSandbox();
        const result = await hiddenSandboxRealm.callFunction(
          String((element: unknown) => {
            return element instanceof Element;
          }),
          false,
          {type: 'undefined'},
          [clip.element],
        );
        if (result.type === 'exception') {
          throw new NoSuchElementException(
            `Element '${clip.element.sharedId}' was not found`,
          );
        }
        assert(result.result.type === 'boolean');
        if (!result.result.value) {
          throw new NoSuchElementException(
            `Node '${clip.element.sharedId}' is not an Element`,
          );
        }
        {
          // getBoundingClientRect() is viewport-relative; add viewport offset
          // for document coordinates.
          const result = await hiddenSandboxRealm.callFunction(
            String((element: Element) => {
              const rect = element.getBoundingClientRect();
              const viewport = window.visualViewport!;
              return {
                x: rect.x + viewport.pageLeft,
                y: rect.y + viewport.pageTop,
                height: rect.height,
                width: rect.width,
              };
            }),
            false,
            {type: 'undefined'},
            [clip.element],
          );
          assert(result.type === 'success');
          const rect = deserializeDOMRect(result.result);
          if (!rect) {
            throw new UnableToCaptureScreenException(
              `Could not get bounding box for Element '${clip.element.sharedId}'`,
            );
          }
          return rect;
        }
      }
    }
  }

  async close(): Promise<void> {
    await this.#cdpTarget.cdpClient.sendCommand('Page.close');
  }

  async traverseHistory(delta: number): Promise<void> {
    if (delta === 0) {
      return;
    }

    const history = await this.#cdpTarget.cdpClient.sendCommand(
      'Page.getNavigationHistory',
    );
    const entry = history.entries[history.currentIndex + delta];
    if (!entry) {
      throw new NoSuchHistoryEntryException(
        `No history entry at delta ${delta}`,
      );
    }
    await this.#cdpTarget.cdpClient.sendCommand('Page.navigateToHistoryEntry', {
      entryId: entry.id,
    });
  }

  async toggleModulesIfNeeded(): Promise<void> {
    await Promise.all([
      this.#cdpTarget.toggleNetworkIfNeeded(),
      this.#cdpTarget.toggleDeviceAccessIfNeeded(),
      this.#cdpTarget.togglePreloadIfNeeded(),
      this.#cdpTarget.toggleWebMcpIfNeeded(),
    ]);
  }

  async locateNodes(
    params: BrowsingContext.LocateNodesParameters,
  ): Promise<BrowsingContext.LocateNodesResult> {
    // TODO: create a dedicated sandbox instead of `#defaultRealm`.
    return await this.#locateNodesByLocator(
      await this.#defaultRealmDeferred,
      params.locator,
      params.startNodes ?? [],
      params.maxNodeCount,
      params.serializationOptions,
    );
  }

  #getLocatorDelegate(
    locator: BrowsingContext.Locator,
    maxNodeCount: number | undefined,
    startNodes: Script.SharedReference[],
  ): {
    functionDeclaration: string;
    argumentsLocalValues: Script.LocalValue[];
  } {
    switch (locator.type) {
      case 'context':
      case 'accessibility':
        throw new Error('Unreachable');
      case 'css':
        return {
          functionDeclaration: String(
            (
              cssSelector: string,
              maxNodeCount: number,
              ...startNodes: Node[]
            ) => {
              const locateNodesUsingCss = (element: Node) => {
                if (!(
                  element instanceof HTMLElement ||
                  element instanceof Document ||
                  element instanceof DocumentFragment ||
                  element instanceof SVGElement
                )) {
                  throw new Error(
                    'startNodes in css selector should be HTMLElement, SVGElement or Document or DocumentFragment',
                  );
                }
                return [...element.querySelectorAll(cssSelector)];
              };

              startNodes = startNodes.length > 0 ? startNodes : [document];
              const returnedNodes = startNodes
                .map((startNode) =>
                  // TODO: stop search early if `maxNodeCount` is reached.
                  locateNodesUsingCss(startNode),
                )
                .flat(1);
              return maxNodeCount === 0
                ? returnedNodes
                : returnedNodes.slice(0, maxNodeCount);
            },
          ),
          argumentsLocalValues: [
            // `cssSelector`
            {type: 'string', value: locator.value},
            // `maxNodeCount` with `0` means no limit.
            {type: 'number', value: maxNodeCount ?? 0},
            // `startNodes`
            ...startNodes,
          ],
        };
      case 'xpath':
        return {
          functionDeclaration: String(
            (
              xPathSelector: string,
              maxNodeCount: number,
              ...startNodes: Node[]
            ) => {
              // https://w3c.github.io/webdriver-bidi/#locate-nodes-using-xpath
              const evaluator = new XPathEvaluator();
              const expression = evaluator.createExpression(xPathSelector);
              const locateNodesUsingXpath = (element: Node) => {
                const xPathResult = expression.evaluate(
                  element,
                  XPathResult.ORDERED_NODE_SNAPSHOT_TYPE,
                );
                const returnedNodes = [];
                for (let i = 0; i < xPathResult.snapshotLength; i++) {
                  returnedNodes.push(xPathResult.snapshotItem(i));
                }
                return returnedNodes;
              };
              startNodes = startNodes.length > 0 ? startNodes : [document];
              const returnedNodes = startNodes
                .map((startNode) =>
                  // TODO: stop search early if `maxNodeCount` is reached.
                  locateNodesUsingXpath(startNode),
                )
                .flat(1);
              return maxNodeCount === 0
                ? returnedNodes
                : returnedNodes.slice(0, maxNodeCount);
            },
          ),
          argumentsLocalValues: [
            // `xPathSelector`
            {type: 'string', value: locator.value},
            // `maxNodeCount` with `0` means no limit.
            {type: 'number', value: maxNodeCount ?? 0},
            // `startNodes`
            ...startNodes,
          ],
        };
      case 'innerText':
        // https://w3c.github.io/webdriver-bidi/#locate-nodes-using-inner-text
        if (locator.value === '') {
          throw new InvalidSelectorException(
            'innerText locator cannot be empty',
          );
        }
        return {
          functionDeclaration: String(
            (
              innerTextSelector: string,
              fullMatch: boolean,
              ignoreCase: boolean,
              maxNodeCount: number,
              maxDepth: number,
              ...startNodes: Node[]
            ) => {
              const searchText = ignoreCase
                ? innerTextSelector.toUpperCase()
                : innerTextSelector;
              const locateNodesUsingInnerText: (
                node: Node,
                currentMaxDepth: number,
              ) => HTMLElement[] = (node: Node, currentMaxDepth: number) => {
                const returnedNodes: HTMLElement[] = [];
                if (
                  node instanceof DocumentFragment ||
                  node instanceof Document
                ) {
                  const children = [...node.children];
                  children.forEach((child) =>
                    // `currentMaxDepth` is not decremented intentionally according to
                    // https://github.com/w3c/webdriver-bidi/pull/713.
                    returnedNodes.push(
                      ...locateNodesUsingInnerText(child, currentMaxDepth),
                    ),
                  );
                  return returnedNodes;
                }

                if (!(node instanceof HTMLElement)) {
                  return [];
                }

                const element = node;
                const nodeInnerText = ignoreCase
                  ? element.innerText?.toUpperCase()
                  : element.innerText;
                if (!nodeInnerText.includes(searchText)) {
                  return [];
                }
                const childNodes = [];
                for (const child of element.children) {
                  if (child instanceof HTMLElement) {
                    childNodes.push(child);
                  }
                }
                if (childNodes.length === 0) {
                  if (fullMatch && nodeInnerText === searchText) {
                    returnedNodes.push(element);
                  } else {
                    if (!fullMatch) {
                      // Note: `nodeInnerText.includes(searchText)` is already checked
                      returnedNodes.push(element);
                    }
                  }
                } else {
                  const childNodeMatches =
                    // Don't search deeper if `maxDepth` is reached.
                    currentMaxDepth <= 0
                      ? []
                      : childNodes
                          .map((child) =>
                            locateNodesUsingInnerText(
                              child,
                              currentMaxDepth - 1,
                            ),
                          )
                          .flat(1);
                  if (childNodeMatches.length === 0) {
                    // Note: `nodeInnerText.includes(searchText)` is already checked
                    if (!fullMatch || nodeInnerText === searchText) {
                      returnedNodes.push(element);
                    }
                  } else {
                    returnedNodes.push(...childNodeMatches);
                  }
                }
                // TODO: stop search early if `maxNodeCount` is reached.
                return returnedNodes;
              };
              // TODO: stop search early if `maxNodeCount` is reached.
              startNodes = startNodes.length > 0 ? startNodes : [document];
              const returnedNodes = startNodes
                .map((startNode) =>
                  // TODO: stop search early if `maxNodeCount` is reached.
                  locateNodesUsingInnerText(startNode, maxDepth),
                )
                .flat(1);
              return maxNodeCount === 0
                ? returnedNodes
                : returnedNodes.slice(0, maxNodeCount);
            },
          ),
          argumentsLocalValues: [
            // `innerTextSelector`
            {type: 'string', value: locator.value},
            // `fullMatch` with default `true`.
            {type: 'boolean', value: locator.matchType !== 'partial'},
            // `ignoreCase` with default `false`.
            {type: 'boolean', value: locator.ignoreCase === true},
            // `maxNodeCount` with `0` means no limit.
            {type: 'number', value: maxNodeCount ?? 0},
            // `maxDepth` with default `1000` (same as default full serialization depth).
            {type: 'number', value: locator.maxDepth ?? 1000},
            // `startNodes`
            ...startNodes,
          ],
        };
    }
  }

  async #locateNodesByLocator(
    realm: Realm,
    locator: BrowsingContext.Locator,
    startNodes: Script.SharedReference[],
    maxNodeCount: number | undefined,
    serializationOptions: Script.SerializationOptions | undefined,
  ): Promise<BrowsingContext.LocateNodesResult> {
    if (locator.type === 'context') {
      return await this.#locateNodesByContextLocator(
        locator,
        startNodes,
        realm,
        serializationOptions,
      );
    }

    if (locator.type === 'accessibility') {
      return await this.#locateNodesByAccessibility(
        locator,
        startNodes,
        maxNodeCount,
        realm,
      );
    }

    // Select by injecting a script into the realm.
    const locatorDelegate = this.#getLocatorDelegate(
      locator,
      maxNodeCount,
      startNodes,
    );

    serializationOptions = {
      ...serializationOptions,
      // The returned object is an array of nodes, so no need in deeper JS serialization.
      maxObjectDepth: 1,
    };

    const locatorResult = await realm.callFunction(
      locatorDelegate.functionDeclaration,
      false,
      {type: 'undefined'},
      locatorDelegate.argumentsLocalValues,
      Script.ResultOwnership.None,
      serializationOptions,
    );

    if (locatorResult.type !== 'success') {
      this.#logger?.(BrowsingContextImpl.LOGGER_PREFIX)?.(
        'Failed locateNodesByLocator',
        locatorResult,
      );

      // Heuristic to detect invalid selector for different types of selectors.
      if (
        // CSS selector.
        locatorResult.exceptionDetails.text?.endsWith(
          'is not a valid selector.',
        ) ||
        // XPath selector.
        locatorResult.exceptionDetails.text?.endsWith(
          'is not a valid XPath expression.',
        )
      ) {
        throw new InvalidSelectorException(
          `Not valid selector ${typeof locator.value === 'string' ? locator.value : JSON.stringify(locator.value)}`,
        );
      }
      // Heuristic to detect if the `startNode` is not an `HTMLElement` in css selector.
      if (
        locatorResult.exceptionDetails.text ===
        'Error: startNodes in css selector should be HTMLElement, SVGElement or Document or DocumentFragment'
      ) {
        throw new InvalidArgumentException(
          'startNodes in css selector should be HTMLElement, SVGElement or Document or DocumentFragment',
        );
      }
      throw new UnknownErrorException(
        `Unexpected error in selector script: ${locatorResult.exceptionDetails.text}`,
      );
    }

    if (locatorResult.result.type !== 'array') {
      throw new UnknownErrorException(
        `Unexpected selector script result type: ${locatorResult.result.type}`,
      );
    }

    // Check there are no non-node elements in the result.
    const nodes = locatorResult.result.value!.map(
      (value): Script.NodeRemoteValue => {
        if (value.type !== 'node') {
          throw new UnknownErrorException(
            `Unexpected selector script result element: ${value.type}`,
          );
        }
        return value;
      },
    );

    return {nodes};
  }

  async #locateNodesByContextLocator(
    locator: BrowsingContext.ContextLocator,
    startNodes: Script.SharedReference[],
    realm: Realm,
    serializationOptions: Script.SerializationOptions | undefined,
  ): Promise<BrowsingContext.LocateNodesResult> {
    if (startNodes.length !== 0) {
      throw new InvalidArgumentException('Start nodes are not supported');
    }
    const contextId = locator.value.context;
    const context = this.#browsingContextStorage.getContext(contextId);
    const parent = context.parent;
    if (!parent) {
      throw new InvalidArgumentException('This context has no container');
    }
    if (parent.id !== this.id) {
      throw new InvalidArgumentException(
        `Context ${contextId} is not a child of context ${this.id}`,
      );
    }
    try {
      const {backendNodeId} = await parent.#cdpTarget.cdpClient.sendCommand(
        'DOM.getFrameOwner',
        {
          frameId: contextId,
        },
      );
      const {object} = await parent.#cdpTarget.cdpClient.sendCommand(
        'DOM.resolveNode',
        {
          backendNodeId,
        },
      );
      const locatorResult = await realm.callFunction(
        `function () { return this; }`,
        false,
        {handle: object.objectId!},
        [],
        Script.ResultOwnership.None,
        serializationOptions,
      );
      if (locatorResult.type === 'exception') {
        throw new Error('Unknown exception');
      }
      return {nodes: [locatorResult.result as Script.NodeRemoteValue]};
    } catch {
      throw new InvalidArgumentException('Context does not exist');
    }
  }

  async #locateNodesByAccessibility(
    locator: BrowsingContext.AccessibilityLocator,
    startNodes: Script.SharedReference[],
    maxNodeCount: number | undefined,
    realm: Realm,
  ) {
    if (!locator.value.name && !locator.value.role) {
      throw new InvalidSelectorException(
        'Either name or role has to be specified',
      );
    }
    await this.#cdpTarget.cdpClient.sendCommand('Accessibility.enable');

    const startBackendNodeIds: number[] = [];
    if (startNodes.length === 0) {
      // Fetch the root AX node of this frame to get its document backendNodeId.
      const {node: rootNode} = await this.#cdpTarget.cdpClient.sendCommand(
        'Accessibility.getRootAXNode',
        {
          frameId: this.id,
        },
      );
      if (rootNode.backendDOMNodeId !== undefined) {
        // Default to the current frame's document when no startNodes are given.
        startBackendNodeIds.push(rootNode.backendDOMNodeId);
      }
    } else {
      for (const node of startNodes) {
        if (node.sharedId) {
          const parsed = parseSharedId(node.sharedId);
          if (!parsed) {
            throw new NoSuchNodeException(`Invalid sharedId: ${node.sharedId}`);
          }
          // Reject stale sharedIds from unloaded documents.
          if (this.navigableId !== parsed.documentId) {
            throw new NoSuchNodeException(
              `SharedId "${node.sharedId}" belongs to different document. Current document is ${this.navigableId}.`,
            );
          }
          startBackendNodeIds.push(parsed.backendNodeId);
        } else {
          if (node.handle) {
            const {nodeId} = await this.#cdpTarget.cdpClient.sendCommand(
              'DOM.requestNode',
              {
                objectId: node.handle,
              },
            );
            const {node: describedNode} =
              await this.#cdpTarget.cdpClient.sendCommand('DOM.describeNode', {
                nodeId,
              });
            startBackendNodeIds.push(describedNode.backendNodeId);
          } else {
            throw new NoSuchNodeException(
              'Start node must have sharedId or handle',
            );
          }
        }
      }
    }

    const matchedBackendNodeIds = new Set<number>();
    const isMaxNodeCountReached = () =>
      maxNodeCount !== undefined &&
      maxNodeCount > 0 &&
      matchedBackendNodeIds.size >= maxNodeCount;
    for (const backendNodeId of startBackendNodeIds) {
      if (isMaxNodeCountReached()) {
        break;
      }
      const {nodes} = await this.#cdpTarget.cdpClient.sendCommand(
        'Accessibility.queryAXTree',
        {
          backendNodeId,
          accessibleName: locator.value.name,
          role: locator.value.role,
        },
      );

      for (const node of nodes) {
        if (node.backendDOMNodeId && node.role?.type === 'role') {
          matchedBackendNodeIds.add(node.backendDOMNodeId);
          if (isMaxNodeCountReached()) {
            break;
          }
        }
      }
    }

    const resultNodes = await Promise.all(
      Array.from(matchedBackendNodeIds).map(async (backendNodeId) => {
        const {object} = await this.#cdpTarget.cdpClient.sendCommand(
          'DOM.resolveNode',
          {
            backendNodeId,
            // Resolve the node in the requested realm instead of the main world.
            executionContextId: realm.executionContextId,
          },
        );
        // We need to use `serializeCdpObject` to convert it to BiDi format.
        // We use `Script.ResultOwnership.None` as `locateNodes` returns weak references (nodes).
        return await realm.serializeCdpObject(
          object,
          Script.ResultOwnership.None,
        );
      }),
    );

    return {
      nodes: resultNodes.filter((result) => result.type === 'node'),
    };
  }

  /**
   * Returns the accessibility tree of the document of this context. The tree
   * does not include the documents of the child contexts.
   */
  async getAccessibilityTree(): Promise<GoogBrowsingContext.GetAccessibilityTreeResult> {
    // `Accessibility.enable` keeps the accessibility node IDs consistent
    // between the calls.
    await this.#cdpTarget.cdpClient.sendCommand('Accessibility.enable');

    // A shared ID contains the document ID. Read the document ID before the
    // CDP command and compare it after the command. A different value shows
    // that the context navigated, and the nodes can belong to the previous
    // document.
    const documentId = this.#loaderId;
    if (documentId === undefined) {
      throw new UnsupportedOperationException(
        `Context ${this.id} has no document`,
      );
    }
    const {nodes: axNodes} = await this.#cdpTarget.cdpClient.sendCommand(
      'Accessibility.getFullAXTree',
      {frameId: this.id},
    );
    if (documentId !== this.#loaderId) {
      throw new UnsupportedOperationException(
        `Context ${this.id} navigated during the command`,
      );
    }
    return {root: this.#buildAccessibilityTree(axNodes, documentId)};
  }

  /**
   * Returns true if the CDP node is the root node of the document of a child
   * context. Only the root node of a document has the `frameId` attribute.
   */
  #isChildDocumentAxNode(axNode: Protocol.Accessibility.AXNode): boolean {
    return axNode.frameId !== undefined && axNode.frameId !== this.id;
  }

  #buildAccessibilityTree(
    axNodes: Protocol.Accessibility.AXNode[],
    documentId: string,
  ): GoogBrowsingContext.AccessibilityNode {
    const axNodesById = new Map<string, Protocol.Accessibility.AXNode>();
    for (const axNode of axNodes) {
      axNodesById.set(axNode.nodeId, axNode);
    }
    const axRoot = axNodes.find(
      (axNode) =>
        axNode.parentId === undefined && !this.#isChildDocumentAxNode(axNode),
    );
    if (axRoot === undefined) {
      throw new UnsupportedOperationException(
        `Context ${this.id} has no accessibility tree`,
      );
    }

    // CDP returns also the ignored nodes. The accessibility tree does not
    // contain them. The result contains the root node and each node that is
    // not ignored. The tree excludes the documents of the child contexts.
    const nodesById = new Map<string, GoogBrowsingContext.AccessibilityNode>();
    for (const axNode of axNodes) {
      if (
        this.#isChildDocumentAxNode(axNode) ||
        (axNode.ignored && axNode !== axRoot)
      ) {
        continue;
      }
      nodesById.set(
        axNode.nodeId,
        this.#toAccessibilityNode(axNode, documentId),
      );
    }

    for (const [nodeId, node] of nodesById) {
      node.children.push(
        ...this.#getAccessibilityNodeChildren(
          axNodesById.get(nodeId)!,
          axNodesById,
          nodesById,
        ),
      );
    }
    return nodesById.get(axRoot.nodeId)!;
  }

  /**
   * Returns the children of the given CDP node in the result tree, in tree
   * order.
   *
   * `nodesById` contains only the nodes of the result tree. A CDP child node
   * that is not in `nodesById` is an ignored node. The children of the ignored
   * node replace the ignored node. The replacement applies again to each
   * ignored node below. For example, the CDP tree
   *
   *   list
   *   ├── none (ignored)
   *   │   ├── listitem "A"
   *   │   └── listitem "B"
   *   └── listitem "C"
   *
   * gives the children `listitem "A"`, `listitem "B"`, `listitem "C"` for the
   * `list` node.
   *
   * The method uses a stack and not recursion, because a chain of ignored
   * nodes can be long.
   */
  #getAccessibilityNodeChildren(
    axNode: Protocol.Accessibility.AXNode,
    axNodesById: Map<string, Protocol.Accessibility.AXNode>,
    nodesById: Map<string, GoogBrowsingContext.AccessibilityNode>,
  ): GoogBrowsingContext.AccessibilityNode[] {
    const children: GoogBrowsingContext.AccessibilityNode[] = [];
    // The stack contains the IDs of the CDP nodes to examine. The last element
    // is the next node in tree order.
    const pendingIds = [...(axNode.childIds ?? [])].reverse();
    while (pendingIds.length > 0) {
      const axChild = axNodesById.get(pendingIds.pop()!);
      if (axChild === undefined || this.#isChildDocumentAxNode(axChild)) {
        continue;
      }
      const child = nodesById.get(axChild.nodeId);
      if (child !== undefined) {
        children.push(child);
        continue;
      }
      // The child is an ignored node. Examine its children in its place.
      pendingIds.push(...[...(axChild.childIds ?? [])].reverse());
    }
    return children;
  }

  #toAccessibilityNode(
    axNode: Protocol.Accessibility.AXNode,
    documentId: string,
  ): GoogBrowsingContext.AccessibilityNode {
    const toText = (value: unknown) =>
      typeof value === 'string' ? value : JSON.stringify(value);

    const node: GoogBrowsingContext.AccessibilityNode = {
      accessibilityId: axNode.nodeId,
      children: [],
    };
    const properties: Record<string, string> = {};
    for (const property of axNode.properties ?? []) {
      const {value, relatedNodes} = property.value;
      if (relatedNodes !== undefined) {
        // The data of a relation property is in `relatedNodes`. The value is
        // the space-separated list of the shared IDs of the related DOM nodes.
        properties[property.name] = relatedNodes
          .map((related) =>
            getSharedId(this.id, documentId, related.backendDOMNodeId),
          )
          .join(' ');
      } else if (value !== undefined) {
        properties[property.name] = toText(value);
      }
    }
    // The node type has no `description` and `value` fields. Add them to the
    // properties.
    if (
      axNode.description?.value !== undefined &&
      axNode.description.value !== ''
    ) {
      properties['description'] = toText(axNode.description.value);
    }
    if (axNode.value?.value !== undefined) {
      properties['value'] = toText(axNode.value.value);
    }

    if (axNode.name?.value !== undefined && axNode.name.value !== '') {
      node.name = toText(axNode.name.value);
    }
    if (Object.keys(properties).length > 0) {
      node.properties = properties;
    }
    if (axNode.role?.value !== undefined) {
      node.role = toText(axNode.role.value);
    }
    if (axNode.backendDOMNodeId !== undefined) {
      node.sharedId = getSharedId(this.id, documentId, axNode.backendDOMNodeId);
    }
    return node;
  }

  #getAllRelatedCdpTargets() {
    const targets = new Set<CdpTarget>();
    targets.add(this.cdpTarget);
    this.allChildren.forEach((c) => targets.add(c.cdpTarget));
    return Array.from(targets);
  }

  async setTimezoneOverride(timezone: string | null): Promise<void> {
    await Promise.all(
      this.#getAllRelatedCdpTargets().map(
        async (cdpTarget) => await cdpTarget.setTimezoneOverride(timezone),
      ),
    );
  }

  async updateFileDialogInterception(): Promise<void> {
    await Promise.all(
      this.#getAllRelatedCdpTargets().map(
        async (cdpTarget) => await cdpTarget.updateFileDialogInterception(),
      ),
    );
  }
  async setLocaleOverride(locale: string | null): Promise<void> {
    await Promise.all(
      this.#getAllRelatedCdpTargets().map(
        async (cdpTarget) => await cdpTarget.setLocaleOverride(locale),
      ),
    );
  }

  async setGeolocationOverride(
    geolocation:
      | Emulation.GeolocationCoordinates
      | Emulation.GeolocationPositionError
      | null,
  ): Promise<void> {
    await Promise.all(
      this.#getAllRelatedCdpTargets().map(
        async (cdpTarget) =>
          await cdpTarget.setGeolocationOverride(geolocation),
      ),
    );
  }

  async setBypassCSP(bypassCSP: true | null): Promise<void> {
    await Promise.all(
      this.#getAllRelatedCdpTargets().map(
        async (cdpTarget) => await cdpTarget.setBypassCSP(bypassCSP),
      ),
    );
  }

  async setScriptingEnabled(scriptingEnabled: false | null): Promise<void> {
    await Promise.all(
      this.#getAllRelatedCdpTargets().map(
        async (cdpTarget) =>
          await cdpTarget.setScriptingEnabled(scriptingEnabled),
      ),
    );
  }

  async setUserAgentAndAcceptLanguage(
    userAgent: string | null | undefined,
    acceptLanguage: string | null | undefined,
    clientHints:
      UAClientHints.UserAgentClientHints.ClientHintsMetadata | null | undefined,
  ): Promise<void> {
    await Promise.all(
      this.#getAllRelatedCdpTargets().map(
        async (cdpTarget) =>
          await cdpTarget.setUserAgentAndAcceptLanguage(
            userAgent,
            acceptLanguage,
            clientHints,
          ),
      ),
    );
  }

  async setEmulatedNetworkConditions(
    networkConditions: Emulation.NetworkConditions | null,
  ): Promise<void> {
    await Promise.all(
      this.#getAllRelatedCdpTargets().map(
        async (cdpTarget) =>
          await cdpTarget.setEmulatedNetworkConditions(networkConditions),
      ),
    );
  }

  async setTouchOverride(maxTouchPoints: number | null): Promise<void> {
    await Promise.allSettled(
      this.#getAllRelatedCdpTargets().map(
        async (cdpTarget) => await cdpTarget.setTouchOverride(maxTouchPoints),
      ),
    );
  }

  async setEmulatedMedia(
    mediaFeatures: Emulation.MediaFeatures | null,
    forcedColorsModeTheme: Emulation.ForcedColorsModeTheme | null,
  ): Promise<void> {
    await Promise.all(
      this.#getAllRelatedCdpTargets().map(
        async (cdpTarget) =>
          await cdpTarget.setEmulatedMedia(
            mediaFeatures,
            forcedColorsModeTheme,
          ),
      ),
    );
  }

  async setExtraHeaders(
    cdpExtraHeaders: Protocol.Network.Headers,
  ): Promise<Promise<any>> {
    await Promise.all(
      this.#getAllRelatedCdpTargets().map(
        async (cdpTarget) => await cdpTarget.setExtraHeaders(cdpExtraHeaders),
      ),
    );
  }

  async setScrollbarTypeOverride(
    scrollbarType: 'classic' | 'overlay' | null,
  ): Promise<void> {
    const config = this.#configStorage.getActiveConfig(
      this.id,
      this.userContext,
    );
    await this.cdpTarget.setDeviceMetricsOverride(
      config.viewport ?? null,
      config.devicePixelRatio ?? null,
      config.screenOrientation ?? null,
      config.screenArea ?? null,
      scrollbarType,
      config.viewportMeta ?? null,
      config.textLayoutMode ?? null,
    );
  }

  async setViewportMetaOverride(viewportMeta: true | null): Promise<void> {
    const config = this.#configStorage.getActiveConfig(
      this.id,
      this.userContext,
    );
    await this.cdpTarget.setDeviceMetricsOverride(
      config.viewport ?? null,
      config.devicePixelRatio ?? null,
      config.screenOrientation ?? null,
      config.screenArea ?? null,
      config.scrollbarType ?? null,
      viewportMeta,
      config.textLayoutMode ?? null,
    );
  }

  async setTextLayoutModeOverride(
    textLayoutMode: Emulation.TextLayoutMode | null,
  ): Promise<void> {
    const config = this.#configStorage.getActiveConfig(
      this.id,
      this.userContext,
    );
    await this.cdpTarget.setDeviceMetricsOverride(
      config.viewport ?? null,
      config.devicePixelRatio ?? null,
      config.screenOrientation ?? null,
      config.screenArea ?? null,
      config.scrollbarType ?? null,
      config.viewportMeta ?? null,
      textLayoutMode,
    );
  }
}

export function serializeOrigin(origin: string): string {
  // https://html.spec.whatwg.org/multipage/origin.html#ascii-serialisation-of-an-origin
  if (['://', ''].includes(origin)) {
    origin = 'null';
  }
  return origin;
}

function getImageFormatParameters(
  params: Readonly<BrowsingContext.CaptureScreenshotParameters>,
) {
  const {quality, type} = params.format ?? {
    type: 'image/png',
  };
  switch (type) {
    case 'image/png': {
      return {format: 'png'} as const;
    }
    case 'image/jpeg': {
      return {
        format: 'jpeg',
        ...(quality === undefined ? {} : {quality: Math.round(quality * 100)}),
      } as const;
    }
    case 'image/webp': {
      return {
        format: 'webp',
        ...(quality === undefined ? {} : {quality: Math.round(quality * 100)}),
      } as const;
    }
  }
  throw new InvalidArgumentException(
    `Image format '${type}' is not a supported format`,
  );
}

function deserializeDOMRect(
  result: Script.RemoteValue,
): Protocol.DOM.Rect | undefined {
  if (result.type !== 'object' || result.value === undefined) {
    return;
  }
  const x = result.value.find(([key]) => {
    return key === 'x';
  })?.[1];
  const y = result.value.find(([key]) => {
    return key === 'y';
  })?.[1];
  const height = result.value.find(([key]) => {
    return key === 'height';
  })?.[1];
  const width = result.value.find(([key]) => {
    return key === 'width';
  })?.[1];
  if (
    x?.type !== 'number' ||
    y?.type !== 'number' ||
    height?.type !== 'number' ||
    width?.type !== 'number'
  ) {
    return;
  }
  return {
    x: x.value,
    y: y.value,
    width: width.value,
    height: height.value,
  } as Protocol.DOM.Rect;
}

/** @see https://w3c.github.io/webdriver-bidi/#normalize-rect */
function normalizeRect(box: Readonly<Protocol.DOM.Rect>): Protocol.DOM.Rect {
  return {
    ...(box.width < 0
      ? {
          x: box.x + box.width,
          width: -box.width,
        }
      : {
          x: box.x,
          width: box.width,
        }),
    ...(box.height < 0
      ? {
          y: box.y + box.height,
          height: -box.height,
        }
      : {
          y: box.y,
          height: box.height,
        }),
  };
}

/** @see https://w3c.github.io/webdriver-bidi/#rectangle-intersection */
function getIntersectionRect(
  first: Readonly<Protocol.DOM.Rect>,
  second: Readonly<Protocol.DOM.Rect>,
): Protocol.DOM.Rect {
  first = normalizeRect(first);
  second = normalizeRect(second);
  const x = Math.max(first.x, second.x);
  const y = Math.max(first.y, second.y);
  return {
    x,
    y,
    width: Math.max(
      Math.min(first.x + first.width, second.x + second.width) - x,
      0,
    ),
    height: Math.max(
      Math.min(first.y + first.height, second.y + second.height) - y,
      0,
    ),
  };
}

function parseInteger(value: string) {
  value = value.trim();
  if (!/^[0-9]+$/.test(value)) {
    throw new InvalidArgumentException(`Invalid integer: ${value}`);
  }
  return parseInt(value);
}
