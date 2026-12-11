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

import {describe, it, beforeEach} from 'node:test';
import {assert} from 'chai';
import sinon from 'sinon';

import type {BrowsingContextImpl} from './BrowsingContextImpl.js';
import {
  BrowsingContextStorage,
  BrowsingContextStorageEvents,
} from './BrowsingContextStorage.js';

const CONTEXT_ID = 'context-id';

describe('BrowsingContextStorage', () => {
  let browsingContextStorage: BrowsingContextStorage;

  beforeEach(() => {
    browsingContextStorage = new BrowsingContextStorage();
  });

  it('initial state', () => {
    assert.isEmpty(browsingContextStorage.getAllContexts());
    assert.isEmpty(browsingContextStorage.getTopLevelContexts());
  });

  it('emits `deleted` once per tracked context, from both delete methods', () => {
    // Records `deleted` events.
    const onDeleted = sinon.stub();
    browsingContextStorage.on(BrowsingContextStorageEvents.Deleted, onDeleted);
    // The storage reads only `id` when adding and deleting.
    const context = {id: CONTEXT_ID} as unknown as BrowsingContextImpl;
    browsingContextStorage.addContext(context);

    browsingContextStorage.deleteContextById(CONTEXT_ID);

    sinon.assert.calledOnceWithExactly(onDeleted, {
      browsingContextId: CONTEXT_ID,
    });
    // An untracked ID changes nothing, so it emits nothing.
    browsingContextStorage.deleteContextById(CONTEXT_ID);
    sinon.assert.calledOnce(onDeleted);

    // Every deletion path must notify, including `deleteContext`.
    browsingContextStorage.addContext(context);
    browsingContextStorage.deleteContext(context);
    sinon.assert.calledTwice(onDeleted);
    sinon.assert.alwaysCalledWithExactly(onDeleted, {
      browsingContextId: CONTEXT_ID,
    });
  });

  describe('find top-level context ID', () => {
    it('top-level context', () => {
      assert.isNull(browsingContextStorage.findTopLevelContextId(null));
    });
  });
});
