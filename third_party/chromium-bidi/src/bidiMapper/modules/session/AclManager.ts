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
import type {BrowsingContextStorage} from '../context/BrowsingContextStorage.js';

// The embedder's view of the session access. The protocol uses access grants.
interface AclEntry {
  commands?: string[];
  events?: string[];
}
export interface AclConfig {
  default?: AclEntry;
  perNavigable?: Record<BrowsingContext.BrowsingContext, AclEntry>;
}
interface SetAclResult {
  acl: AclConfig;
  denied?: {
    acl: AclConfig;
    reason?: string;
  };
}

/**
 * Lets the embedder (e.g. the browser) decide on the requested ACL, e.g. by
 * asking the user. `reason` is untrusted client text. Resolves with the ACL the
 * embedder allows, which becomes the session ACL, and with what it refused, if
 * anything. Called on every client-requested ACL change (`goog:session.setAcl`),
 * so the embedder always knows the session ACL.
 */
export type UpdateAclHandler = (
  requestedAcl: AclConfig,
  reason?: string,
) => Promise<SetAclResult>;

/**
 * Listener invoked by the embedder when the user or browser updates the
 * session ACL (e.g. when the user revokes permissions).
 */
export type OnAclChangedListener = (acl: AclConfig, reason?: string) => void;

/**
 * Embedder interface for controlling the session ACL in restricted sessions.
 *
 * TODO(crbug.com/586802864): Adapt the interface to access grants, and use it
 * in `goog:session.requestAccess` and `goog:session.revokeAccess`. The members
 * still describe the removed `goog:session.setAcl` flow. Until then,
 * `AclManager` supports only `DEFAULT_ACL_HANDLER`.
 */
export interface AclHandler {
  /**
   * Called by `goog:session.setAcl` with the normalized desired ACL and
   * optional untrusted client `reason`. If the embedder invokes the
   * `setOnAclChanged` listener while a `setAcl` call is in flight, the pending
   * `setAcl` call must resolve with the latest effective ACL (accounting for
   * those updates) or reject, because its resolved `acl` overwrites the stored
   * ACL. Do not invoke the listener in the same turn (synchronously or in a
   * microtask) after resolving `setAcl`.
   */
  setAcl: UpdateAclHandler;
  /**
   * Optional callback registration for browser-initiated ACL updates. Called
   * when ACL enforcement is enabled (during startup in `restrictedMode`, or
   * during `session.new` for a restricted session). Because browsing contexts
   * are populated during `session.new`, any `perNavigable` entries pushed
   * during `setOnAclChanged` or before `session.new` completes are dropped by
   * normalization. Invoking the listener updates the session ACL immediately
   * without waiting on pending `setAcl` calls and emits `goog:session.changed`.
   */
  setOnAclChanged?: (listener: OnAclChangedListener) => void;
}

/**
 * Allows the requested ACL as is. Used when the embedder does not provide its
 * own ACL handler.
 */
const DEFAULT_ACL_HANDLER: AclHandler = {
  setAcl: (requestedAcl) => Promise.resolve({acl: requestedAcl}),
};

/** ACL rules for a command's unvalidated `params`. */
interface AclCommandRule {
  /**
   * Which access grants can hold the command: grants for a navigable,
   * `context: null` grants, or both.
   */
  readonly grantScope: 'navigable' | 'nonNavigable' | 'both';
  /** Target browsing context ID, or `undefined` if `params` names none. */
  getTargetContext(params: object): BrowsingContext.BrowsingContext | undefined;
  /**
   * Extra parameter check for restricted sessions. Throws an exception with a
   * detailed message if the command is not allowed with `params`.
   */
  assertParamsAllowed?(params: unknown): void;
}

/** For commands with `params.context`. */
const CONTEXT_TARGET_RULE: AclCommandRule = {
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
const NO_TARGET_RULE: AclCommandRule = {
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
const GET_TREE_RULE: AclCommandRule = {
  grantScope: 'both',
  getTargetContext(params) {
    // `root` names the navigable; without it, the command lists the tabs.
    if ('root' in params && typeof params.root === 'string') {
      return params.root;
    }
    return undefined;
  },
};

/** For `script` commands, with `params.target` and a required `sandbox`. */
const SANDBOXED_SCRIPT_TARGET_RULE: AclCommandRule = {
  // Scripts run in the navigable of `target.context`.
  grantScope: 'navigable',
  getTargetContext(params) {
    const context = (params as {target?: {context?: unknown}}).target?.context;
    if (typeof context === 'string') {
      return context;
    }
    return undefined;
  },
  assertParamsAllowed(params) {
    // An empty or missing `sandbox` runs in the page's default realm, while a
    // named `sandbox` runs in an isolated world.
    const target = (
      params as {target?: {context?: unknown; sandbox?: unknown}} | null
    )?.target;
    if (
      typeof target?.context !== 'string' ||
      typeof target?.sandbox !== 'string' ||
      target.sandbox === ''
    ) {
      throw new UnsupportedOperationException(
        "Restricted sessions require a browsing context target with a non-empty 'sandbox'.",
      );
    }
  },
};

/**
 * Commands supported in an ACL. Each rule must match how the command's
 * processor reads the target from `params`.
 */
const SUPPORTED_ACL_COMMAND_RULES: ReadonlyMap<
  ChromiumBidi.Command['method'],
  AclCommandRule
> = new Map<ChromiumBidi.Command['method'], AclCommandRule>([
  // keep-sorted start
  ['browsingContext.captureScreenshot', CONTEXT_TARGET_RULE],
  ['browsingContext.close', CONTEXT_TARGET_RULE],
  // Creates a new tab; `referenceContext` only positions it.
  ['browsingContext.create', NO_TARGET_RULE],
  // Lists the tabs without `root`, or the tree of the navigable of `root`.
  // TODO(crbug.com/586802864): Without `root`, list child navigables only for
  // tabs with a grant for `browsingContext.getTree`.
  ['browsingContext.getTree', GET_TREE_RULE],
  ['browsingContext.handleUserPrompt', CONTEXT_TARGET_RULE],
  // `{type: 'context'}` locators require `locator.value.context` to be a direct
  // child of `params.context`, so they stay in the same top-level navigable.
  ['browsingContext.locateNodes', CONTEXT_TARGET_RULE],
  ['browsingContext.navigate', CONTEXT_TARGET_RULE],
  ['browsingContext.reload', CONTEXT_TARGET_RULE],
  ['browsingContext.traverseHistory', CONTEXT_TARGET_RULE],
  ['goog:browsingContext.getAccessibilityTree', CONTEXT_TARGET_RULE],
  ['input.performActions', CONTEXT_TARGET_RULE],
  ['input.releaseActions', CONTEXT_TARGET_RULE],
  // Require a named sandbox for `script.callFunction` too, because default or
  // `{realm}` targets share globals with the page.
  ['script.callFunction', SANDBOXED_SCRIPT_TARGET_RULE],
  ['script.evaluate', SANDBOXED_SCRIPT_TARGET_RULE],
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
  ChromiumBidi.Log.EventNames.LogEntryAdded,
  // keep-sorted end
]);

/**
 * Manages the access grants of a restricted session, and checks whether
 * commands are allowed and events can be delivered: a command or an event needs
 * at least one active grant that contains it.
 *
 * TODO(crbug.com/586802864): Let the embedder add, suspend, and remove grants
 * (e.g. when the user revokes access or a navigable closes), and emit
 * `goog:session.changed` with all grants via `emitEvent` after each change.
 */
export class AclManager {
  readonly #browsingContextStorage: BrowsingContextStorage;
  #enabled = false;
  // TODO(crbug.com/586802864): Remove the grants of closed navigables.
  readonly #grants = new Map<GoogSession.GrantId, GoogSession.AccessGrant>();

  constructor(
    browsingContextStorage: BrowsingContextStorage,
    emitEvent: (event: ChromiumBidi.Event) => void,
    aclHandler: AclHandler = DEFAULT_ACL_HANDLER,
  ) {
    // Embedder decisions on grants are not supported yet, see `AclHandler`.
    if (aclHandler !== DEFAULT_ACL_HANDLER) {
      throw new UnsupportedOperationException(
        'Custom ACL handlers are not supported yet.',
      );
    }
    this.#browsingContextStorage = browsingContextStorage;
  }

  /**
   * Validates `params.grants` and adds one `"agent"` grant per item. Fails
   * without adding grants if any item is invalid. Returns the new grants, in
   * the order of the items.
   */
  requestAccess(
    params: GoogSession.RequestAccessParameters,
  ): GoogSession.RequestAccessResult {
    // Normalize every item first, so one invalid item adds no grants at all.
    const requests = params.grants.map((request) =>
      AclManager.normalizeAccessGrantRequest(
        request,
        this.#browsingContextStorage,
      ),
    );
    // TODO(crbug.com/586802864): Ask the embedder (e.g. the user) to approve
    // `requests` with `params.reason`, and fail if it refuses. Until then,
    // every valid request is granted.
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
   * Whether ACL enforcement is enabled, i.e. the session is restricted.
   */
  isEnabled(): boolean {
    return this.#enabled;
  }

  /**
   * Enables ACL enforcement for the session. Once enabled, it cannot be
   * disabled.
   */
  enable(): void {
    this.#enabled = true;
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
    rule.assertParamsAllowed?.(params);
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
