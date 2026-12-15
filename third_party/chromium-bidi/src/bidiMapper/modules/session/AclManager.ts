/**
 * Copyright 2026 Google LLC.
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

import {
  ChromiumBidi,
  GoogSession,
  InvalidArgumentException,
  UnsupportedOperationException,
  type BrowsingContext,
} from '../../../protocol/protocol.js';
import {uuidv4} from '../../../utils/uuid.js';
import {
  BrowsingContextStorageEvents,
  type BrowsingContextStorage,
} from '../context/BrowsingContextStorage.js';

/**
 * Access of a restricted session to a top-level navigable, as the embedder
 * (e.g. the browser) sees it:
 * - `none`: no access.
 * - `read`: commands and events that only read the state of the navigable.
 * - `write`: `read`, and commands that change the navigable.
 * The mapper maps each command and event to a level, so the embedder sees only
 * navigables and levels.
 */
export type TabAccessLevel = 'none' | 'read' | 'write';

/** Access level that the mapper can request from the embedder. */
export type RequestableTabAccessLevel = Exclude<TabAccessLevel, 'none'>;

/** Decision of the embedder on an access request. */
export type RequestAccessDecision =
  | {approved: true}
  | {
      approved: false;
      /** Optional embedder text that says why the request is refused. */
      reason?: string;
    };

/**
 * Listener that the embedder invokes when the access of the session changes
 * (e.g. when the user revokes access). `navigables` has the new level of each
 * changed top-level navigable; other navigables keep their level.
 */
export type OnAccessChangedListener = (
  navigables: Record<BrowsingContext.BrowsingContext, TabAccessLevel>,
  reason?: string,
) => void;

/**
 * Embedder interface for controlling the access of restricted sessions. The
 * mapper owns the access grants and the table that maps each command and
 * event to an access level.
 */
export interface AclHandler {
  /**
   * Called by `goog:session.requestAccess` with the highest level that the
   * requested grants need in each top-level navigable. The embedder approves
   * or refuses the whole request, e.g. by asking the user. The mapper adds the
   * grants only if the embedder approves. Requests that name no navigable do
   * not reach the embedder.
   *
   * The embedder must not approve a level that it lowered through the
   * `setOnAccessChanged` listener while the request was pending.
   */
  requestAccess: (
    navigables: Record<
      BrowsingContext.BrowsingContext,
      RequestableTabAccessLevel
    >,
  ) => Promise<RequestAccessDecision>;
  /**
   * Optional registration of the listener for embedder-initiated access
   * changes. Called once, when ACL enforcement is enabled (during startup in
   * `restrictedMode`, or during `session.new` for a restricted session).
   * Invoking the listener removes the grants that need more than the new level
   * of their navigable, and emits `goog:session.changed` if grants changed.
   * The mapper removes the grants of closed navigables itself, so the embedder
   * does not need to report them.
   */
  setOnAccessChanged?: (listener: OnAccessChangedListener) => void;
}

/**
 * Approves every request. Used when the embedder does not provide its own ACL
 * handler.
 */
const DEFAULT_ACL_HANDLER: AclHandler = {
  requestAccess: () => Promise.resolve({approved: true}),
};

/** Order of the access levels, from no access to full access. */
const ACCESS_LEVEL_RANK: Readonly<Record<TabAccessLevel, number>> = {
  none: 0,
  read: 1,
  write: 2,
};

/**
 * Returns whether `level` gives at least the access of `requiredLevel`. A
 * `level` that is not a known level gives no access.
 */
function coversAccessLevel(
  level: unknown,
  requiredLevel: RequestableTabAccessLevel,
): boolean {
  const rank =
    typeof level === 'string' && Object.hasOwn(ACCESS_LEVEL_RANK, level)
      ? ACCESS_LEVEL_RANK[level as TabAccessLevel]
      : ACCESS_LEVEL_RANK.none;
  return rank >= ACCESS_LEVEL_RANK[requiredLevel];
}

/** ACL rules for a command's unvalidated `params`. */
interface AclCommandRule {
  /**
   * Which access grants can hold the command: grants for a navigable,
   * `context: null` grants, or both.
   */
  readonly grantScope: 'navigable' | 'nonNavigable' | 'both';
  /**
   * Access level that a grant for a navigable needs from the embedder to hold
   * the command. Unused for `nonNavigable` commands.
   */
  readonly level: RequestableTabAccessLevel;
  /** Target browsing context ID, or `undefined` if `params` names none. */
  getTargetContext(params: object): BrowsingContext.BrowsingContext | undefined;
}

/** How a command names its target; shared by commands of both levels. */
type AclTargetRule = Omit<AclCommandRule, 'level'>;

/** A command that only reads the state of its navigable. */
function read(rule: AclTargetRule): AclCommandRule {
  return {...rule, level: 'read'};
}

/** A command that changes its navigable, or acts outside navigables. */
function write(rule: AclTargetRule): AclCommandRule {
  return {...rule, level: 'write'};
}

/** For commands with `params.context`. */
const CONTEXT_TARGET_RULE: AclTargetRule = {
  // `params.context` names the navigable that the command acts in.
  grantScope: 'navigable',
  getTargetContext(params) {
    if ('context' in params && typeof params.context === 'string') {
      return params.context;
    }
    return undefined;
  },
};

/** For commands without a target browsing context. */
const NO_TARGET_RULE: AclTargetRule = {
  // These commands act outside any navigable.
  grantScope: 'nonNavigable',
  getTargetContext() {
    return undefined;
  },
};

/**
 * For `browsingContext.getTree`. Access grants allow it in both scopes:
 * without `root` in a `context: null` grant (the tab overview), and with `root`
 * in a grant for the navigable of `root`.
 */
const GET_TREE_RULE: AclTargetRule = {
  grantScope: 'both',
  getTargetContext(params) {
    // `root` names the navigable; without it, the command lists the tabs.
    if ('root' in params && typeof params.root === 'string') {
      return params.root;
    }
    return undefined;
  },
};

/** For `script` commands, with `params.target`. */
const SCRIPT_TARGET_RULE: AclTargetRule = {
  // Scripts run in the navigable of `target.context`.
  grantScope: 'navigable',
  getTargetContext(params) {
    const context = (params as {target?: {context?: unknown}}).target?.context;
    if (typeof context === 'string') {
      return context;
    }
    return undefined;
  },
};

/**
 * Commands supported in an ACL, with the access level that each one needs in
 * its navigable. Each rule must match how the command's processor reads the
 * target from `params`.
 */
const SUPPORTED_ACL_COMMAND_RULES: ReadonlyMap<
  ChromiumBidi.Command['method'],
  AclCommandRule
> = new Map<ChromiumBidi.Command['method'], AclCommandRule>([
  // keep-sorted start
  ['browsingContext.captureScreenshot', read(CONTEXT_TARGET_RULE)],
  ['browsingContext.close', write(CONTEXT_TARGET_RULE)],
  // Creates a new tab; `referenceContext` only positions it.
  ['browsingContext.create', write(NO_TARGET_RULE)],
  // Lists the tabs without `root`, or the tree of the navigable of `root`.
  // TODO(crbug.com/586802864): Without `root`, list child navigables only for
  // tabs with a grant for `browsingContext.getTree`.
  ['browsingContext.getTree', read(GET_TREE_RULE)],
  ['browsingContext.handleUserPrompt', write(CONTEXT_TARGET_RULE)],
  // `{type: 'context'}` locators require `locator.value.context` to be a direct
  // child of `params.context`, so they stay in the same top-level navigable.
  ['browsingContext.locateNodes', read(CONTEXT_TARGET_RULE)],
  ['browsingContext.navigate', write(CONTEXT_TARGET_RULE)],
  ['browsingContext.reload', write(CONTEXT_TARGET_RULE)],
  ['browsingContext.traverseHistory', write(CONTEXT_TARGET_RULE)],
  ['goog:browsingContext.getAccessibilityTree', read(CONTEXT_TARGET_RULE)],
  ['goog:webmcp.cancelInvocation', write(CONTEXT_TARGET_RULE)],
  ['goog:webmcp.getTools', read(CONTEXT_TARGET_RULE)],
  ['goog:webmcp.invokeTool', write(CONTEXT_TARGET_RULE)],
  ['input.performActions', write(CONTEXT_TARGET_RULE)],
  ['input.releaseActions', write(CONTEXT_TARGET_RULE)],
  ['script.callFunction', read(SCRIPT_TARGET_RULE)],
  ['script.evaluate', read(SCRIPT_TARGET_RULE)],
  // keep-sorted end
]);

/** Commands that can appear in an ACL. */
export const SUPPORTED_ACL_COMMANDS: ReadonlySet<string> = new Set<string>(
  SUPPORTED_ACL_COMMAND_RULES.keys(),
);

/**
 * Session commands that are always allowed without an access grant. Clients can
 * subscribe to any event, but get only the events that the grants allow.
 */
export const ACL_EXEMPT_COMMANDS: ReadonlySet<string> = new Set([
  // keep-sorted start
  'goog:session.requestAccess',
  'goog:session.revokeAccess',
  'session.end',
  'session.new',
  'session.status',
  'session.subscribe',
  'session.unsubscribe',
  // keep-sorted end
] satisfies readonly ChromiumBidi.Command['method'][]);

/**
 * Events that can appear in an ACL. Each event has to be reviewed for data
 * leaks (e.g. URLs of other tabs, download file names, dialog text) before it's
 * added. Access grant checks assume that each event comes from a navigable.
 * Events only report the state of their navigable, so each one needs the
 * `read` access level.
 */
export const SUPPORTED_ACL_EVENTS: ReadonlySet<string> = new Set<string>([
  // keep-sorted start
  ChromiumBidi.BrowsingContext.EventNames.ContextCreated,
  ChromiumBidi.BrowsingContext.EventNames.ContextDestroyed,
  ChromiumBidi.BrowsingContext.EventNames.FragmentNavigated,
  ChromiumBidi.BrowsingContext.EventNames.HistoryUpdated,
  ChromiumBidi.BrowsingContext.EventNames.NavigationCommitted,
  ChromiumBidi.BrowsingContext.EventNames.UserPromptClosed,
  ChromiumBidi.BrowsingContext.EventNames.UserPromptOpened,
  // The `goog:webmcp` events carry only data of the tab that they belong to:
  // its tools, and the input and output of their invocations.
  ChromiumBidi.GoogWebmcp.EventNames.ToolInvoked,
  ChromiumBidi.GoogWebmcp.EventNames.ToolResponded,
  ChromiumBidi.GoogWebmcp.EventNames.ToolsAdded,
  ChromiumBidi.GoogWebmcp.EventNames.ToolsRemoved,
  ChromiumBidi.Log.EventNames.LogEntryAdded,
  // keep-sorted end
]);

/**
 * Manages the access grants of a restricted session, and checks whether
 * commands are allowed and events can be delivered: a command or an event needs
 * at least one active grant that contains it. Removes the grants of a closed
 * navigable, and emits `goog:session.changed` if it had grants.
 *
 * The embedder's `AclHandler` approves the requested grants and lowers the
 * access of navigables (e.g. when the user revokes access). It sees only
 * navigables and access levels; the grants stay in the mapper.
 */
export class AclManager {
  readonly #browsingContextStorage: BrowsingContextStorage;
  // Emits protocol events (such as `goog:session.changed`) directly through
  // `BidiServer`'s outgoing queue instead of `EventManager`, because
  // `EventManager` depends on `AclManager` and these events bypass
  // subscriptions, buffering, `goog:channel`, and ACL filtering.
  readonly #emitEvent: (event: ChromiumBidi.Event) => void;
  readonly #aclHandler: AclHandler;
  #enabled = false;
  readonly #grants = new Map<GoogSession.GrantId, GoogSession.AccessGrant>();
  // Tracks navigable access levels updated via `#handleAccessChanged` while
  // `requestAccess` calls are awaiting the embedder.
  readonly #inFlightAccessRequests = new Set<
    Map<BrowsingContext.BrowsingContext, unknown>
  >();

  constructor(
    browsingContextStorage: BrowsingContextStorage,
    emitEvent: (event: ChromiumBidi.Event) => void,
    aclHandler: AclHandler = DEFAULT_ACL_HANDLER,
  ) {
    this.#browsingContextStorage = browsingContextStorage;
    this.#emitEvent = emitEvent;
    this.#aclHandler = aclHandler;
    // The storage deletes a context only after it is destroyed, e.g. closed.
    browsingContextStorage.on(
      BrowsingContextStorageEvents.Deleted,
      ({browsingContextId}) => {
        // A closed navigable has no access left.
        this.#handleAccessChanged(
          {[browsingContextId]: 'none'},
          'The browsing context was closed.',
        );
      },
    );
  }

  /**
   * Validates `params.grants`, asks the embedder to approve the access levels
   * that they need, and adds one `"agent"` grant per item. Fails without adding
   * grants if any item is invalid or the embedder refuses. Returns the new
   * grants, in the order of the items.
   */
  async requestAccess(
    params: GoogSession.RequestAccessParameters,
  ): Promise<GoogSession.RequestAccessResult> {
    // Normalize every item first, so one invalid item adds no grants at all.
    const requests = params.grants.map((request) =>
      AclManager.normalizeAccessGrantRequest(
        request,
        this.#browsingContextStorage,
      ),
    );
    const navigables = AclManager.#getRequiredAccessLevels(requests);
    // The embedder decides on navigables only, so it does not see requests
    // that name none, e.g. for `browsingContext.create`.
    if (Object.keys(navigables).length > 0) {
      // Track access changes that arrive before this request settles, so a
      // revocation in the same turn or microtask is never overwritten.
      const changedLevels = new Map<BrowsingContext.BrowsingContext, unknown>();
      this.#inFlightAccessRequests.add(changedLevels);
      // If the embedder fails, so does the request, and no grants are added.
      let decision: RequestAccessDecision;
      try {
        decision = await this.#aclHandler.requestAccess(navigables);
      } catch (error) {
        if (error instanceof Error) {
          throw error;
        }
        throw new Error(String(error), {cause: error});
      } finally {
        this.#inFlightAccessRequests.delete(changedLevels);
      }
      // Only an explicit approval adds grants.
      if (decision?.approved !== true) {
        const reason =
          typeof decision?.reason === 'string' && decision.reason !== ''
            ? `: ${decision.reason}`
            : '.';
        throw new UnsupportedOperationException(
          `The access request was refused${reason}`,
        );
      }
      for (const [contextId, requiredLevel] of Object.entries(navigables)) {
        if (
          changedLevels.has(contextId) &&
          !coversAccessLevel(changedLevels.get(contextId), requiredLevel)
        ) {
          throw new UnsupportedOperationException(
            'The access request was refused: access changed while the request was pending.',
          );
        }
      }
    }
    const grants = requests.map((request) => {
      const grant: GoogSession.AccessGrant = {
        // A random UUID keeps the ID unique in the session.
        grant: uuidv4(),
        // Grants from `goog:session.requestAccess` are the agent's.
        source: GoogSession.GrantSource.Agent,
        // Kept with the grant as untrusted client text.
        reason: params.reason ?? null,
        ...request,
        // New grants give access until the browser suspends them.
        active: true,
      };
      this.#grants.set(grant.grant, grant);
      return grant;
    });
    // `params.grants` is non-empty, so `grants` is non-empty too.
    return {
      grants: grants as [GoogSession.AccessGrant, ...GoogSession.AccessGrant[]],
    };
  }

  /**
   * Removes the grants with an ID in `params.grants`. Ignores unknown IDs.
   */
  revokeAccess(params: GoogSession.RevokeAccessParameters): void {
    // All grants come from `goog:session.requestAccess` for now, so the client
    // can revoke any of them.
    for (const grantId of params.grants) {
      this.#grants.delete(grantId);
    }
    // TODO(crbug.com/586802864): Notify the embedder about revoked grants.
  }

  /**
   * Applies an access change from the embedder, or `none` for a closed
   * navigable: removes the grants that need more than the new level of their
   * navigable, and reports the remaining grants with `goog:session.changed` if
   * at least one grant was removed.
   */
  #handleAccessChanged: OnAccessChangedListener = (navigables, reason) => {
    // Embedder input is not validated by the type system at runtime.
    if (typeof navigables !== 'object' || navigables === null) {
      return;
    }
    for (const changedLevels of this.#inFlightAccessRequests) {
      for (const [contextId, level] of Object.entries(navigables)) {
        changedLevels.set(contextId, level);
      }
    }
    let changed = false;
    for (const [grantId, grant] of this.#grants) {
      // Grants without a navigable do not depend on navigable access.
      if (grant.context === null || !Object.hasOwn(navigables, grant.context)) {
        continue;
      }
      const requiredLevel = AclManager.#getRequiredAccessLevel(grant);
      if (!coversAccessLevel(navigables[grant.context], requiredLevel)) {
        this.#grants.delete(grantId);
        changed = true;
      }
    }
    if (!changed) {
      return;
    }
    this.#emitEvent({
      type: 'event',
      method: ChromiumBidi.GoogSession.EventNames.Changed,
      params: {
        grants: Array.from(this.#grants.values()),
        ...(typeof reason === 'string' ? {reason} : {}),
      },
    });
  };

  /**
   * Returns the access level that `grant` needs in its navigable: `write` if it
   * has a command that changes the navigable, and `read` otherwise.
   */
  static #getRequiredAccessLevel(grant: {
    commands: readonly string[];
  }): RequestableTabAccessLevel {
    for (const command of grant.commands) {
      const rule = SUPPORTED_ACL_COMMAND_RULES.get(
        command as ChromiumBidi.Command['method'],
      );
      // Grants hold only supported commands; fail closed for the others.
      if (rule === undefined || rule.level === 'write') {
        return 'write';
      }
    }
    // The other commands, and all events, only read the navigable.
    return 'read';
  }

  /**
   * Returns the highest access level that `requests` need in each top-level
   * navigable. Requests without a navigable are skipped.
   */
  static #getRequiredAccessLevels(
    requests: readonly Required<GoogSession.AccessGrantRequest>[],
  ): Record<BrowsingContext.BrowsingContext, RequestableTabAccessLevel> {
    const levels = new Map<
      BrowsingContext.BrowsingContext,
      RequestableTabAccessLevel
    >();
    for (const request of requests) {
      if (request.context === null) {
        continue;
      }
      const level = AclManager.#getRequiredAccessLevel(request);
      // `write` includes `read`, so it replaces `read` but not the reverse.
      if (level === 'write' || !levels.has(request.context)) {
        levels.set(request.context, level);
      }
    }
    return Object.fromEntries(levels);
  }

  /**
   * Whether ACL enforcement is enabled, i.e. the session is restricted.
   */
  isEnabled(): boolean {
    return this.#enabled;
  }

  /**
   * Enables ACL enforcement for the session and registers for
   * embedder-initiated access changes. Once enabled, it cannot be disabled.
   */
  enable(): void {
    if (this.#enabled) {
      return;
    }
    this.#enabled = true;
    try {
      this.#aclHandler.setOnAccessChanged?.(this.#handleAccessChanged);
    } catch (error) {
      if (error instanceof Error) {
        throw error;
      }
      throw new Error(String(error), {cause: error});
    }
  }

  /**
   * Checks whether an active grant allows `command` without a target (when
   * `contextId` is `undefined`) or in the top-level navigable containing
   * `contextId`. Always returns `true` when ACL enforcement is disabled.
   */
  isCommandAllowed(
    command: string,
    contextId?: BrowsingContext.BrowsingContext,
  ): boolean {
    if (!this.#enabled) {
      return true;
    }
    const rule = SUPPORTED_ACL_COMMAND_RULES.get(
      command as ChromiumBidi.Command['method'],
    );
    // Grants never contain unsupported commands.
    if (rule === undefined) {
      return false;
    }
    // Non-navigable commands ignore the target; only `context: null` matches.
    let context: BrowsingContext.BrowsingContext | null = null;
    if (rule.grantScope !== 'nonNavigable' && contextId !== undefined) {
      // Grants scope whole tabs, so child navigables use the grants of their
      // tab, and unknown navigables match no grant.
      context = this.#browsingContextStorage.findTopLevelContextId(contextId);
      if (context === null) {
        return false;
      }
    }
    for (const grant of this.#grants.values()) {
      // Suspended grants give no access.
      if (
        grant.active &&
        grant.context === context &&
        grant.commands.includes(command)
      ) {
        return true;
      }
    }
    return false;
  }

  /**
   * Checks whether an active grant allows `eventName` from the top-level
   * navigable containing `contextId`. Always returns `true` when ACL
   * enforcement is disabled.
   */
  isEventAllowed(
    eventName: string,
    contextId: BrowsingContext.BrowsingContext | null,
  ): boolean {
    if (!this.#enabled) {
      return true;
    }
    // Child navigables use the grants of their tab; `null` matches no grant.
    const topLevelContextId =
      this.#browsingContextStorage.findTopLevelContextId(contextId);
    if (topLevelContextId === null) {
      return false;
    }
    for (const grant of this.#grants.values()) {
      // Suspended grants give no access.
      if (
        grant.active &&
        grant.context === topLevelContextId &&
        grant.events.includes(eventName)
      ) {
        return true;
      }
    }
    return false;
  }

  /**
   * Checks whether an active write-level grant exists for the top-level
   * navigable containing `contextId`. Always returns `true` when ACL
   * enforcement is disabled.
   */
  hasWriteAccess(contextId: BrowsingContext.BrowsingContext): boolean {
    if (!this.#enabled) {
      return true;
    }
    const topLevelContextId =
      this.#browsingContextStorage.findTopLevelContextId(contextId);
    if (topLevelContextId === null) {
      return false;
    }
    for (const grant of this.#grants.values()) {
      if (
        grant.active &&
        grant.context === topLevelContextId &&
        AclManager.#getRequiredAccessLevel(grant) === 'write'
      ) {
        return true;
      }
    }
    return false;
  }

  /** Throws if no grant allows `command` with the given unvalidated `params`. */
  assertCommandAllowed(command: string, params: unknown): void {
    if (!this.#enabled || ACL_EXEMPT_COMMANDS.has(command)) {
      return;
    }
    const rule = SUPPORTED_ACL_COMMAND_RULES.get(
      command as ChromiumBidi.Command['method'],
    );
    if (rule === undefined) {
      throw new UnsupportedOperationException(
        `Command '${command}' is not supported in restricted sessions.`,
      );
    }
    let contextId: BrowsingContext.BrowsingContext | undefined;
    if (typeof params === 'object' && params !== null) {
      // Read the target before parsing, so ungranted calls fail first.
      contextId = rule.getTargetContext(params);
    }
    if (contextId === undefined) {
      // Without a target, only `context: null` grants can match.
      if (!this.isCommandAllowed(command)) {
        throw new UnsupportedOperationException(
          `Command '${command}' is not allowed by the session ACL.`,
        );
      }
    } else if (!this.isCommandAllowed(command, contextId)) {
      throw new UnsupportedOperationException(
        `Command '${command}' is not allowed by the session ACL for browsing context '${contextId}'.`,
      );
    }
  }

  /**
   * Validates `request`, one item of `goog:session.requestAccess`, and returns
   * it with duplicate commands and events removed and `context` set. Throws if
   * the item is empty, has unsupported or out-of-scope commands or events, or
   * targets an unknown or non-top-level navigable.
   */
  static normalizeAccessGrantRequest(
    request: GoogSession.AccessGrantRequest,
    browsingContextStorage: BrowsingContextStorage,
  ): Required<GoogSession.AccessGrantRequest> {
    // An item without commands and events would grant nothing.
    if (request.commands.length === 0 && request.events.length === 0) {
      throw new InvalidArgumentException(
        "At least one of 'commands' or 'events' must be non-empty.",
      );
    }
    // An absent `context` scopes the item like `null`.
    const context = request.context ?? null;

    for (const command of request.commands) {
      const rule = SUPPORTED_ACL_COMMAND_RULES.get(
        command as ChromiumBidi.Command['method'],
      );
      // Only reviewed commands can be granted.
      if (rule === undefined) {
        throw new UnsupportedOperationException(
          `Command '${command}' is not supported in restricted sessions.`,
        );
      }
      // Navigable commands act in one navigable, so they need its ID.
      if (rule.grantScope === 'navigable' && context === null) {
        throw new InvalidArgumentException(
          `Command '${command}' targets a navigable and requires 'context'.`,
        );
      }
      // Non-navigable commands act outside navigables, so they take no ID.
      if (rule.grantScope === 'nonNavigable' && context !== null) {
        throw new InvalidArgumentException(
          `Command '${command}' does not target a navigable and requires 'context' to be omitted or null.`,
        );
      }
    }

    for (const event of request.events) {
      // Only events reviewed for data leaks can be granted.
      if (!SUPPORTED_ACL_EVENTS.has(event)) {
        throw new UnsupportedOperationException(
          `Event '${event}' is not supported in restricted sessions.`,
        );
      }
      // All supported events come from a navigable.
      if (context === null) {
        throw new InvalidArgumentException(
          `Event '${event}' targets a navigable and requires 'context'.`,
        );
      }
    }

    if (context !== null) {
      // Fails with `no such frame` if unknown, `invalid argument` if a child.
      browsingContextStorage.verifyTopLevelContextsList([context]);
    }
    // Sets drop duplicates and keep the request order.
    return {
      commands: Array.from(new Set(request.commands)),
      events: Array.from(new Set(request.events)),
      context,
    };
  }
}
