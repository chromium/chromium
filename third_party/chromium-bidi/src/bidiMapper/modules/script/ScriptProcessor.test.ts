// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {afterEach, beforeEach, describe, it} from 'node:test';
import {assert} from 'chai';
import sinon from 'sinon';

import {
  InvalidArgumentException,
  UnsupportedOperationException,
} from '../../../protocol/protocol.js';
import type {UserContextStorage} from '../browser/UserContextStorage.js';
import type {BrowsingContextImpl} from '../context/BrowsingContextImpl.js';
import type {BrowsingContextStorage} from '../context/BrowsingContextStorage.js';
import type {AclManager} from '../session/AclManager.js';
import type {EventManager} from '../session/EventManager.js';

import type {PreloadScriptStorage} from './PreloadScriptStorage.js';
import type {Realm} from './Realm.js';
import type {RealmStorage} from './RealmStorage.js';
import {ScriptProcessor} from './ScriptProcessor.js';

const CONTEXT_ID = 'context-1';
const SANDBOX_NAME = 'sandbox-1';

describe('ScriptProcessor', () => {
  let getOrCreateUserSandbox: sinon.SinonStub;
  let evaluateStub: sinon.SinonStub;
  let callFunctionStub: sinon.SinonStub;
  let isEnabledStub: sinon.SinonStub;
  let hasWriteAccessStub: sinon.SinonStub;
  let scriptProcessor: ScriptProcessor;

  beforeEach(() => {
    evaluateStub = sinon.stub().resolves({type: 'success'});
    callFunctionStub = sinon.stub().resolves({type: 'success'});
    const mockRealm = {
      evaluate: evaluateStub,
      callFunction: callFunctionStub,
    } as unknown as Realm;
    getOrCreateUserSandbox = sinon.stub().resolves(mockRealm);

    const mockContext = {
      getOrCreateUserSandbox,
    } as unknown as BrowsingContextImpl;

    const browsingContextStorage = {
      getContext: sinon.stub().withArgs(CONTEXT_ID).returns(mockContext),
    } as unknown as BrowsingContextStorage;

    const eventManager = {
      addSubscribeHook: sinon.stub(),
    } as unknown as EventManager;

    isEnabledStub = sinon.stub().returns(false);
    hasWriteAccessStub = sinon.stub().returns(true);
    const aclManager = {
      isEnabled: isEnabledStub,
      hasWriteAccess: hasWriteAccessStub,
    } as unknown as AclManager;

    scriptProcessor = new ScriptProcessor(
      eventManager,
      browsingContextStorage,
      {} as RealmStorage,
      {} as PreloadScriptStorage,
      {} as UserContextStorage,
      aclManager,
    );
  });

  afterEach(() => {
    sinon.restore();
  });

  it('uses sandbox world for script.evaluate when goog:useSandboxWorld is true in restricted sessions', async () => {
    isEnabledStub.returns(true);
    hasWriteAccessStub.returns(false);

    await scriptProcessor.evaluate({
      expression: '1 + 1',
      target: {context: CONTEXT_ID, sandbox: SANDBOX_NAME},
      awaitPromise: false,
      'goog:useSandboxWorld': true,
    });

    sinon.assert.calledOnceWithExactly(
      getOrCreateUserSandbox,
      SANDBOX_NAME,
      true,
    );
  });

  it('uses sandbox world for script.callFunction when goog:useSandboxWorld is true in restricted sessions', async () => {
    isEnabledStub.returns(true);
    hasWriteAccessStub.returns(false);

    await scriptProcessor.callFunction({
      functionDeclaration: '() => 1 + 1',
      target: {context: CONTEXT_ID, sandbox: SANDBOX_NAME},
      awaitPromise: false,
      'goog:useSandboxWorld': true,
    });

    sinon.assert.calledOnceWithExactly(
      getOrCreateUserSandbox,
      SANDBOX_NAME,
      true,
    );
  });

  it('requires write access in restricted sessions unless goog:useSandboxWorld is true', async () => {
    isEnabledStub.returns(true);
    hasWriteAccessStub.returns(false);

    try {
      await scriptProcessor.evaluate({
        expression: '1 + 1',
        target: {context: CONTEXT_ID, sandbox: SANDBOX_NAME},
        awaitPromise: false,
      });
      assert.fail('Expected UnsupportedOperationException');
    } catch (error) {
      assert.instanceOf(error, UnsupportedOperationException);
      assert.strictEqual(
        (error as Error).message,
        `Command 'script.evaluate' without 'goog:useSandboxWorld': true requires write access for browsing context '${CONTEXT_ID}'.`,
      );
    }

    try {
      await scriptProcessor.callFunction({
        functionDeclaration: '() => 1 + 1',
        target: {context: CONTEXT_ID, sandbox: SANDBOX_NAME},
        awaitPromise: false,
        'goog:useSandboxWorld': false,
      });
      assert.fail('Expected UnsupportedOperationException');
    } catch (error) {
      assert.instanceOf(error, UnsupportedOperationException);
      assert.strictEqual(
        (error as Error).message,
        `Command 'script.callFunction' without 'goog:useSandboxWorld': true requires write access for browsing context '${CONTEXT_ID}'.`,
      );
    }

    hasWriteAccessStub.returns(true);
    await scriptProcessor.evaluate({
      expression: '1 + 1',
      target: {context: CONTEXT_ID, sandbox: SANDBOX_NAME},
      awaitPromise: false,
    });
    sinon.assert.calledOnceWithExactly(
      getOrCreateUserSandbox,
      SANDBOX_NAME,
      false,
    );
  });

  it('rejects missing or empty sandbox when goog:useSandboxWorld is true in restricted sessions', async () => {
    isEnabledStub.returns(true);

    for (const target of [
      {context: CONTEXT_ID},
      {context: CONTEXT_ID, sandbox: ''},
    ]) {
      try {
        await scriptProcessor.evaluate({
          expression: '1 + 1',
          target,
          awaitPromise: false,
          'goog:useSandboxWorld': true,
        });
        assert.fail('Expected InvalidArgumentException');
      } catch (error) {
        assert.instanceOf(error, InvalidArgumentException);
        assert.strictEqual(
          (error as Error).message,
          "Parameter 'goog:useSandboxWorld' requires a non-empty 'sandbox' in target.",
        );
      }
    }
  });

  it('requires write access in restricted sessions when userActivation is true', async () => {
    isEnabledStub.returns(true);
    hasWriteAccessStub.returns(false);

    try {
      await scriptProcessor.evaluate({
        expression: '1 + 1',
        target: {context: CONTEXT_ID, sandbox: SANDBOX_NAME},
        awaitPromise: false,
        userActivation: true,
        'goog:useSandboxWorld': true,
      });
      assert.fail('Expected UnsupportedOperationException');
    } catch (error) {
      assert.instanceOf(error, UnsupportedOperationException);
      assert.strictEqual(
        (error as Error).message,
        `Command 'script.evaluate' with 'userActivation': true requires write access for browsing context '${CONTEXT_ID}'.`,
      );
    }

    try {
      await scriptProcessor.callFunction({
        functionDeclaration: '() => 1 + 1',
        target: {context: CONTEXT_ID, sandbox: SANDBOX_NAME},
        awaitPromise: false,
        userActivation: true,
        'goog:useSandboxWorld': true,
      });
      assert.fail('Expected UnsupportedOperationException');
    } catch (error) {
      assert.instanceOf(error, UnsupportedOperationException);
      assert.strictEqual(
        (error as Error).message,
        `Command 'script.callFunction' with 'userActivation': true requires write access for browsing context '${CONTEXT_ID}'.`,
      );
    }

    await scriptProcessor.evaluate({
      expression: '1 + 1',
      target: {context: CONTEXT_ID, sandbox: SANDBOX_NAME},
      awaitPromise: false,
      userActivation: false,
      'goog:useSandboxWorld': true,
    });
    sinon.assert.calledOnceWithExactly(
      getOrCreateUserSandbox,
      SANDBOX_NAME,
      true,
    );

    hasWriteAccessStub.returns(true);
    await scriptProcessor.evaluate({
      expression: '1 + 1',
      target: {context: CONTEXT_ID, sandbox: SANDBOX_NAME},
      awaitPromise: false,
      userActivation: true,
      'goog:useSandboxWorld': true,
    });
    await scriptProcessor.callFunction({
      functionDeclaration: '() => 1 + 1',
      target: {context: CONTEXT_ID, sandbox: SANDBOX_NAME},
      awaitPromise: false,
      userActivation: true,
      'goog:useSandboxWorld': true,
    });
    assert.strictEqual(getOrCreateUserSandbox.callCount, 3);
    sinon.assert.alwaysCalledWithExactly(
      getOrCreateUserSandbox,
      SANDBOX_NAME,
      true,
    );
  });

  it('ignores goog:useSandboxWorld and allows userActivation in unrestricted sessions', async () => {
    isEnabledStub.returns(false);
    hasWriteAccessStub.returns(false);

    await scriptProcessor.evaluate({
      expression: '1 + 1',
      target: {context: CONTEXT_ID, sandbox: SANDBOX_NAME},
      awaitPromise: false,
      userActivation: true,
      'goog:useSandboxWorld': true,
    });
    await scriptProcessor.callFunction({
      functionDeclaration: '() => 1 + 1',
      target: {context: CONTEXT_ID, sandbox: SANDBOX_NAME},
      awaitPromise: false,
      userActivation: true,
      'goog:useSandboxWorld': true,
    });

    assert.strictEqual(getOrCreateUserSandbox.callCount, 2);
    sinon.assert.alwaysCalledWithExactly(
      getOrCreateUserSandbox,
      SANDBOX_NAME,
      false,
    );
  });
});
