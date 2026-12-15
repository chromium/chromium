// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {assert} from 'chai';
import sinon from 'sinon';

import type {CdpClient} from '../../../cdp/CdpClient.js';
import type {BrowsingContextImpl} from '../context/BrowsingContextImpl.js';
import type {BrowsingContextStorage} from '../context/BrowsingContextStorage.js';
import type {EventManager} from '../session/EventManager.js';

import {RealmStorage} from './RealmStorage.js';
import {WindowRealm} from './WindowRealm.js';

const CONTEXT_ID = 'context-1';
const SANDBOX_NAME = 'shared-sandbox';
const ORIGIN = 'https://example.com';

describe('RealmStorage', () => {
  afterEach(() => {
    sinon.restore();
  });

  it('distinguishes regular and sandbox worlds with the same sandbox name', () => {
    const realmStorage = new RealmStorage();
    const mockContext = {
      id: CONTEXT_ID,
      userContext: 'default',
    } as unknown as BrowsingContextImpl;
    const browsingContextStorage = {
      getContext: sinon.stub().withArgs(CONTEXT_ID).returns(mockContext),
    } as unknown as BrowsingContextStorage;
    const eventManager = {
      registerEvent: sinon.stub(),
    } as unknown as EventManager;
    const cdpClient = {} as CdpClient;

    const regularRealm = new WindowRealm(
      CONTEXT_ID,
      browsingContextStorage,
      cdpClient,
      eventManager,
      1,
      undefined,
      ORIGIN,
      'realm-regular',
      realmStorage,
      SANDBOX_NAME,
      false,
    );
    const sandboxWorldRealm = new WindowRealm(
      CONTEXT_ID,
      browsingContextStorage,
      cdpClient,
      eventManager,
      2,
      undefined,
      ORIGIN,
      'realm-sandbox-world',
      realmStorage,
      SANDBOX_NAME,
      true,
    );

    assert.deepEqual(
      realmStorage.findRealms({
        browsingContextId: CONTEXT_ID,
        sandbox: SANDBOX_NAME,
        isSandboxWorld: false,
      }),
      [regularRealm],
    );
    assert.deepEqual(
      realmStorage.findRealms({
        browsingContextId: CONTEXT_ID,
        sandbox: SANDBOX_NAME,
        isSandboxWorld: true,
      }),
      [sandboxWorldRealm],
    );
  });
});
