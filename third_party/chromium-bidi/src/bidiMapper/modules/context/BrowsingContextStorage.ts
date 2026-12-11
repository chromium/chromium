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

import {
  NoSuchFrameException,
  type BrowsingContext,
  InvalidArgumentException,
} from '../../../protocol/protocol.js';
import {EventEmitter} from '../../../utils/EventEmitter.js';

import type {BrowsingContextImpl} from './BrowsingContextImpl.js';

export const enum BrowsingContextStorageEvents {
  Added = 'added',
  Deleted = 'deleted',
}

interface BrowsingContextStorageEvent extends Record<string | symbol, unknown> {
  [BrowsingContextStorageEvents.Added]: {browsingContext: BrowsingContextImpl};
  // Only the ID: the deleted context is already disposed.
  [BrowsingContextStorageEvents.Deleted]: {
    browsingContextId: BrowsingContext.BrowsingContext;
  };
}

/**
 * Container class for browsing contexts. Emits events, so per-context state
 * (e.g. access grants) can follow added and deleted contexts.
 */
export class BrowsingContextStorage extends EventEmitter<BrowsingContextStorageEvent> {
  /** Map from context ID to context implementation. */
  readonly #contexts = new Map<
    BrowsingContext.BrowsingContext,
    BrowsingContextImpl
  >();

  /** Gets all top-level contexts, i.e. those with no parent. */
  getTopLevelContexts(): BrowsingContextImpl[] {
    return this.getAllContexts().filter((context) =>
      context.isTopLevelContext(),
    );
  }

  /** Gets all contexts. */
  getAllContexts(): BrowsingContextImpl[] {
    return Array.from(this.#contexts.values());
  }

  /**
   * Deletes the context with the given ID, and emits `deleted` if the context
   * was tracked.
   */
  deleteContextById(id: BrowsingContext.BrowsingContext): void {
    // Unknown IDs change nothing, so there is nothing to report.
    if (!this.#contexts.delete(id)) {
      return;
    }
    // Lets owners of per-context state, e.g. access grants, drop it.
    this.emit(BrowsingContextStorageEvents.Deleted, {browsingContextId: id});
  }

  /** Deletes the given context. */
  deleteContext(context: BrowsingContextImpl): void {
    // Reuses `deleteContextById`, so both paths emit `deleted`.
    this.deleteContextById(context.id);
  }

  /** Tracks the given context. */
  addContext(context: BrowsingContextImpl): void {
    this.#contexts.set(context.id, context);
    this.emit(BrowsingContextStorageEvents.Added, {
      browsingContext: context,
    });
  }

  /**
   * Waits for a context with the given ID to be added and returns it.
   */
  waitForContext(
    browsingContextId: BrowsingContext.BrowsingContext,
  ): Promise<BrowsingContextImpl> {
    if (this.#contexts.has(browsingContextId)) {
      return Promise.resolve(this.getContext(browsingContextId));
    }

    return new Promise((resolve) => {
      const listener = (event: {browsingContext: BrowsingContextImpl}) => {
        if (event.browsingContext.id === browsingContextId) {
          this.off(BrowsingContextStorageEvents.Added, listener);
          resolve(event.browsingContext);
        }
      };
      this.on(BrowsingContextStorageEvents.Added, listener);
    });
  }

  /** Returns true whether there is an existing context with the given ID. */
  hasContext(id: BrowsingContext.BrowsingContext): boolean {
    return this.#contexts.has(id);
  }

  /** Gets the context with the given ID, if any. */
  findContext(
    id: BrowsingContext.BrowsingContext,
  ): BrowsingContextImpl | undefined {
    return this.#contexts.get(id);
  }

  /** Returns the top-level context ID of the given context, if any. */
  findTopLevelContextId(
    id: BrowsingContext.BrowsingContext | null,
  ): BrowsingContext.BrowsingContext | null {
    if (id === null) {
      return null;
    }
    const maybeContext = this.findContext(id);
    if (!maybeContext) {
      return null;
    }
    const parentId = maybeContext.parentId ?? null;
    if (parentId === null) {
      return id;
    }
    return this.findTopLevelContextId(parentId);
  }

  findContextBySession(sessionId: string): BrowsingContextImpl | undefined {
    for (const context of this.#contexts.values()) {
      if (context.cdpTarget.cdpSessionId === sessionId) {
        return context;
      }
    }
    return;
  }

  /** Gets the context with the given ID, if any, otherwise throws. */
  getContext(id: BrowsingContext.BrowsingContext): BrowsingContextImpl {
    const result = this.findContext(id);
    if (result === undefined) {
      throw new NoSuchFrameException(`Context ${id} not found`);
    }
    return result;
  }

  verifyTopLevelContextsList(
    contexts: BrowsingContext.BrowsingContext[] | undefined,
  ): Set<BrowsingContextImpl> {
    const foundContexts = new Set<BrowsingContextImpl>();
    if (!contexts) {
      return foundContexts;
    }

    for (const contextId of contexts) {
      const context = this.getContext(contextId);
      if (context.isTopLevelContext()) {
        foundContexts.add(context);
      } else {
        throw new InvalidArgumentException(
          `Non top-level context '${contextId}' given.`,
        );
      }
    }
    return foundContexts;
  }

  verifyContextsList(contexts: BrowsingContext.BrowsingContext[]): void {
    if (!contexts.length) {
      return;
    }

    for (const contextId of contexts) {
      this.getContext(contextId);
    }
  }
}
