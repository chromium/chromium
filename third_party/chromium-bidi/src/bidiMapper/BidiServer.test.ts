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

import {describe, it} from 'node:test';

import {assert} from 'chai';
import sinon from 'sinon';

import type {CdpClient} from '../cdp/CdpClient.js';
import type {CdpConnection} from '../cdp/CdpConnection.js';
import type {ChromiumBidi, GoogSession} from '../protocol/protocol.js';

import {BidiServer} from './BidiServer.js';
import type {BidiTransport} from './BidiTransport.js';
import type {AclHandler} from './modules/session/AclManager.js';

describe('BidiServer', () => {
  async function createTestServer(
    restrictedMode?: boolean,
    aclHandler?: AclHandler,
  ) {
    let onMessage: ((message: ChromiumBidi.Command) => void) | undefined;
    const sentMessages: ChromiumBidi.Message[] = [];
    const bidiTransport: BidiTransport = {
      setOnMessage(callback) {
        onMessage = callback;
      },
      sendMessage(message) {
        sentMessages.push(message);
        return Promise.resolve();
      },
      close: sinon.stub(),
    };

    const browserCdpClient = {
      sendCommand: sinon.stub().callsFake((method: string) => {
        switch (method) {
          case 'Target.getBrowserContexts':
            return Promise.resolve({
              defaultBrowserContextId: 'default',
              browserContextIds: ['default'],
            });
          case 'Target.getTargets':
            return Promise.resolve({targetInfos: []});
          case 'Browser.getVersion':
            return Promise.resolve({
              product: 'Chrome/test',
              revision: '1',
              userAgent: 'test-ua',
            });
          default:
            return Promise.resolve({});
        }
      }),
      on: sinon.stub(),
      off: sinon.stub(),
      isCloseError: sinon.stub().returns(false),
    } as unknown as CdpClient;

    const cdpConnection = {
      getCdpClient: sinon.stub().returns(browserCdpClient),
    } as unknown as CdpConnection;

    const server = await BidiServer.createAndStart(
      bidiTransport,
      cdpConnection,
      browserCdpClient,
      'self-target-id',
      undefined,
      undefined,
      restrictedMode,
      aclHandler,
    );

    const dispatchCommand = (command: ChromiumBidi.Command): void => {
      onMessage?.(command);
    };

    const waitForResponse = async (
      id: number,
    ): Promise<ChromiumBidi.Message> => {
      // Wait for the async message processing, but fail instead of hanging if
      // the response never arrives.
      for (let i = 0; i < 1000; i++) {
        const response = sentMessages.find(
          (message) => 'id' in message && message.id === id,
        );
        if (response !== undefined) {
          return response;
        }
        await new Promise((resolve) => setTimeout(resolve, 0));
      }
      assert.fail(`No response to command ${id}.`);
    };

    const sendCommand = async (
      command: ChromiumBidi.Command,
    ): Promise<ChromiumBidi.Message> => {
      dispatchCommand(command);
      return await waitForResponse(command.id);
    };

    return {server, sendCommand};
  }

  it('rejects commands other than session.new and session.status before session.new', async () => {
    const {server, sendCommand} = await createTestServer();
    try {
      const treeBeforeSession = await sendCommand({
        id: 1,
        method: 'browsingContext.getTree',
        params: {},
      });
      assert.deepEqual(treeBeforeSession, {
        type: 'error',
        id: 1,
        error: 'invalid session id',
        message:
          "Command 'browsingContext.getTree' requires a session. Call 'session.new' first.",
        stacktrace: undefined,
      });

      const requestAccessBeforeSession = await sendCommand({
        id: 2,
        method: 'goog:session.requestAccess',
        params: {grants: [{commands: ['browsingContext.getTree'], events: []}]},
      });
      assert.include(requestAccessBeforeSession, {
        type: 'error',
        id: 2,
        error: 'invalid session id',
      });

      const status = await sendCommand({
        id: 3,
        method: 'session.status',
        params: {},
      });
      assert.include(status, {type: 'success', id: 3});

      const standardSession = await sendCommand({
        id: 4,
        method: 'session.new',
        params: {capabilities: {}},
      });
      assert.include(standardSession, {type: 'success', id: 4});

      // The ACL of a standard session is not enforced.
      const treeAfterSession = await sendCommand({
        id: 5,
        method: 'browsingContext.getTree',
        params: {},
      });
      assert.deepEqual(treeAfterSession, {
        type: 'success',
        id: 5,
        result: {contexts: []},
      });
    } finally {
      server.close();
    }
  });

  it('requires a restricted session when restrictedMode is true', async () => {
    const {server, sendCommand} = await createTestServer(true);
    try {
      const rejectedSession = await sendCommand({
        id: 1,
        method: 'session.new',
        params: {capabilities: {}},
      });
      assert.include(rejectedSession, {
        type: 'error',
        id: 1,
        error: 'session not created',
        message:
          'Only restricted sessions are allowed. Request capability "goog:sessionType": "restricted".',
      });

      const restrictedSession = await sendCommand({
        id: 2,
        method: 'session.new',
        params: {
          capabilities: {
            alwaysMatch: {'goog:sessionType': 'restricted'},
          },
        },
      });
      assert.nestedInclude(restrictedSession, {
        type: 'success',
        id: 2,
        'result.capabilities.goog:sessionType': 'restricted',
      });

      // The ACL of the restricted session starts empty.
      const treeAfterSession = await sendCommand({
        id: 3,
        method: 'browsingContext.getTree',
        params: {},
      });
      assert.include(treeAfterSession, {
        type: 'error',
        id: 3,
        error: 'unsupported operation',
      });
    } finally {
      server.close();
    }
  });

  it('grants and revokes access in restricted sessions', async () => {
    const {server, sendCommand} = await createTestServer(true);
    try {
      await sendCommand({
        id: 1,
        method: 'session.new',
        params: {
          capabilities: {alwaysMatch: {'goog:sessionType': 'restricted'}},
        },
      });

      const requestAccess = await sendCommand({
        id: 2,
        method: 'goog:session.requestAccess',
        params: {grants: [{commands: ['browsingContext.getTree'], events: []}]},
      });
      assert.include(requestAccess, {type: 'success', id: 2});
      const {grants} = (
        requestAccess as unknown as {result: GoogSession.RequestAccessResult}
      ).result;
      assert.lengthOf(grants, 1);

      // The grant allows the command.
      assert.deepEqual(
        await sendCommand({
          id: 3,
          method: 'browsingContext.getTree',
          params: {},
        }),
        {type: 'success', id: 3, result: {contexts: []}},
      );

      assert.deepEqual(
        await sendCommand({
          id: 4,
          method: 'goog:session.revokeAccess',
          params: {grants: [grants[0].grant]},
        }),
        {type: 'success', id: 4, result: {}},
      );

      // Without the grant, the command fails again.
      assert.include(
        await sendCommand({
          id: 5,
          method: 'browsingContext.getTree',
          params: {},
        }),
        {type: 'error', id: 5, error: 'unsupported operation'},
      );
    } finally {
      server.close();
    }
  });

  it('rejects access grant commands in standard sessions', async () => {
    const {server, sendCommand} = await createTestServer();
    try {
      await sendCommand({
        id: 1,
        method: 'session.new',
        params: {capabilities: {}},
      });

      assert.include(
        await sendCommand({
          id: 2,
          method: 'goog:session.requestAccess',
          params: {
            grants: [{commands: ['browsingContext.getTree'], events: []}],
          },
        }),
        {
          type: 'error',
          id: 2,
          error: 'unsupported operation',
          message:
            'Command \'goog:session.requestAccess\' requires a restricted session. Request capability "goog:sessionType": "restricted" in session.new.',
        },
      );
      assert.include(
        await sendCommand({
          id: 3,
          method: 'goog:session.revokeAccess',
          params: {grants: ['grant-id']},
        }),
        {
          type: 'error',
          id: 3,
          error: 'unsupported operation',
          message:
            'Command \'goog:session.revokeAccess\' requires a restricted session. Request capability "goog:sessionType": "restricted" in session.new.',
        },
      );
    } finally {
      server.close();
    }
  });

  describe('aclHandler', () => {
    it('registers for access changes of a custom ACL handler in restricted mode', async () => {
      const setOnAccessChanged = sinon.stub();
      await createTestServer(true, {
        requestAccess: () => Promise.resolve({approved: true}),
        setOnAccessChanged,
      });

      // Restricted mode enables ACL enforcement during startup.
      sinon.assert.calledOnce(setOnAccessChanged);
      assert.isFunction(setOnAccessChanged.firstCall.args[0]);
    });

    it('rejects aclHandler without a callable requestAccess before sending CDP commands', async () => {
      for (const invalidHandler of [
        null,
        {},
        {requestAccess: 'not-a-function'},
      ]) {
        const setOnMessage = sinon.stub();
        const bidiTransport: BidiTransport = {
          setOnMessage,
          sendMessage: sinon.stub().resolves(),
          close: sinon.stub(),
        };
        const sendCommand = sinon.stub().resolves({});
        const browserCdpClient = {
          sendCommand,
          on: sinon.stub(),
          off: sinon.stub(),
          isCloseError: sinon.stub().returns(false),
        } as unknown as CdpClient;
        const cdpConnection = {
          getCdpClient: sinon.stub().returns(browserCdpClient),
        } as unknown as CdpConnection;

        let error: unknown;
        try {
          await BidiServer.createAndStart(
            bidiTransport,
            cdpConnection,
            browserCdpClient,
            'self-target-id',
            undefined,
            undefined,
            true,
            invalidHandler as unknown as AclHandler,
          );
        } catch (err) {
          error = err;
        }
        assert.instanceOf(error, TypeError);
        assert.strictEqual(
          (error as TypeError).message,
          'aclHandler.requestAccess must be a function',
        );
        sinon.assert.notCalled(setOnMessage);
        sinon.assert.notCalled(sendCommand);
      }
    });

    it('rejects aclHandler with non-callable setOnAccessChanged before sending CDP commands', async () => {
      for (const invalidSetOnAccessChanged of [null, 'not-a-function', {}]) {
        const setOnMessage = sinon.stub();
        const bidiTransport: BidiTransport = {
          setOnMessage,
          sendMessage: sinon.stub().resolves(),
          close: sinon.stub(),
        };
        const sendCommand = sinon.stub().resolves({});
        const browserCdpClient = {
          sendCommand,
          on: sinon.stub(),
          off: sinon.stub(),
          isCloseError: sinon.stub().returns(false),
        } as unknown as CdpClient;
        const cdpConnection = {
          getCdpClient: sinon.stub().returns(browserCdpClient),
        } as unknown as CdpConnection;

        let error: unknown;
        try {
          await BidiServer.createAndStart(
            bidiTransport,
            cdpConnection,
            browserCdpClient,
            'self-target-id',
            undefined,
            undefined,
            true,
            {
              requestAccess: () => Promise.resolve({approved: true}),
              setOnAccessChanged:
                invalidSetOnAccessChanged as unknown as AclHandler['setOnAccessChanged'],
            },
          );
        } catch (err) {
          error = err;
        }
        assert.instanceOf(error, TypeError);
        assert.strictEqual(
          (error as TypeError).message,
          'aclHandler.setOnAccessChanged must be a function',
        );
        sinon.assert.notCalled(setOnMessage);
        sinon.assert.notCalled(sendCommand);
      }
    });
  });
});
