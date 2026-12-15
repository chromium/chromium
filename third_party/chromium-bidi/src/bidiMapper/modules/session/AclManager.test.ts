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

import {beforeEach, describe, it} from 'node:test';

import {assert} from 'chai';
import sinon from 'sinon';

import {
  ChromiumBidi,
  type GoogSession,
  InvalidArgumentException,
  NoSuchFrameException,
  UnsupportedOperationException,
} from '../../../protocol/protocol.js';
import type {BrowsingContextImpl} from '../context/BrowsingContextImpl.js';
import {BrowsingContextStorage} from '../context/BrowsingContextStorage.js';

import {
  ACL_EXEMPT_COMMANDS,
  type AclHandler,
  AclManager,
  type OnAccessChangedListener,
  SUPPORTED_ACL_COMMANDS,
  SUPPORTED_ACL_EVENTS,
  type TabAccessLevel,
} from './AclManager.js';

const TOP_LEVEL_CONTEXT_1 = 'context-1';
const TOP_LEVEL_CONTEXT_2 = 'context-2';
const CHILD_CONTEXT = 'child-context';
const GRANDCHILD_CONTEXT = 'grandchild-context';
const CHILD_CONTEXT_2 = 'child-context-2';
const UNKNOWN_CONTEXT = 'unknown-context';
const SANDBOX = 'agent-sandbox';

describe('AclManager', () => {
  let browsingContextStorage: BrowsingContextStorage;
  let emitEvent: sinon.SinonStub;
  let aclManager: AclManager;

  beforeEach(() => {
    browsingContextStorage = new BrowsingContextStorage();
    // Register two top-level contexts and nested child (iframe) contexts.
    browsingContextStorage.addContext({
      id: TOP_LEVEL_CONTEXT_1,
      parentId: null,
      isTopLevelContext: () => true,
    } as unknown as BrowsingContextImpl);
    browsingContextStorage.addContext({
      id: TOP_LEVEL_CONTEXT_2,
      parentId: null,
      isTopLevelContext: () => true,
    } as unknown as BrowsingContextImpl);
    browsingContextStorage.addContext({
      id: CHILD_CONTEXT,
      parentId: TOP_LEVEL_CONTEXT_1,
      isTopLevelContext: () => false,
    } as unknown as BrowsingContextImpl);
    browsingContextStorage.addContext({
      id: GRANDCHILD_CONTEXT,
      parentId: CHILD_CONTEXT,
      isTopLevelContext: () => false,
    } as unknown as BrowsingContextImpl);
    browsingContextStorage.addContext({
      id: CHILD_CONTEXT_2,
      parentId: TOP_LEVEL_CONTEXT_2,
      isTopLevelContext: () => false,
    } as unknown as BrowsingContextImpl);

    // Records `goog:session.changed` events.
    emitEvent = sinon.stub();
    aclManager = new AclManager(browsingContextStorage, emitEvent);
  });

  it('always allows commands when disabled', () => {
    // Disabled by default, even though there are no grants.
    assert.isTrue(aclManager.isCommandAllowed('browsingContext.getTree'));
    assert.isTrue(
      aclManager.isCommandAllowed(
        'browsingContext.navigate',
        TOP_LEVEL_CONTEXT_1,
      ),
    );

    // Enabling enforces the grants.
    aclManager.enable();
    assert.isTrue(aclManager.isEnabled());
    assert.isFalse(aclManager.isCommandAllowed('browsingContext.getTree'));
  });

  describe('requestAccess', () => {
    it('adds one grant per item and returns the new grants in order', async () => {
      aclManager.enable();
      const {grants} = await aclManager.requestAccess({
        grants: [
          {commands: ['browsingContext.getTree'], events: []},
          {
            commands: ['browsingContext.navigate'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
        ],
        reason: 'Fill in the checkout form.',
      });

      // Each item gets a new grant with its own session-unique ID.
      assert.notStrictEqual(grants[0].grant, grants[1]!.grant);
      assert.deepEqual(grants, [
        {
          grant: grants[0].grant,
          source: 'agent',
          reason: 'Fill in the checkout form.',
          commands: ['browsingContext.getTree'],
          events: [],
          context: null,
          active: true,
        },
        {
          grant: grants[1]!.grant,
          source: 'agent',
          reason: 'Fill in the checkout form.',
          commands: ['browsingContext.navigate'],
          events: [],
          context: TOP_LEVEL_CONTEXT_1,
          active: true,
        },
      ]);
      // Each grant allows its commands in its own scope only.
      assert.isTrue(aclManager.isCommandAllowed('browsingContext.getTree'));
      assert.isTrue(
        aclManager.isCommandAllowed(
          'browsingContext.navigate',
          TOP_LEVEL_CONTEXT_1,
        ),
      );
      assert.isFalse(
        aclManager.isCommandAllowed(
          'browsingContext.navigate',
          TOP_LEVEL_CONTEXT_2,
        ),
      );
    });

    it('adds no grants if any item is invalid', async () => {
      aclManager.enable();
      let error: unknown;
      try {
        await aclManager.requestAccess({
          grants: [
            {commands: ['browsingContext.getTree'], events: []},
            // Navigable commands need a `context`.
            {commands: ['browsingContext.navigate'], events: []},
          ],
        });
      } catch (err) {
        error = err;
      }
      assert.instanceOf(error, InvalidArgumentException);

      // The valid item is not granted either.
      assert.isFalse(aclManager.isCommandAllowed('browsingContext.getTree'));
    });
  });

  describe('aclHandler', () => {
    let emitEvent: sinon.SinonStub;
    let requestAccess: sinon.SinonStub;
    let onAccessChanged: OnAccessChangedListener;

    beforeEach(() => {
      emitEvent = sinon.stub();
      requestAccess = sinon.stub().resolves({approved: true});
      const aclHandler: AclHandler = {
        requestAccess,
        setOnAccessChanged: (listener) => {
          onAccessChanged = listener;
        },
      };
      aclManager = new AclManager(
        browsingContextStorage,
        emitEvent,
        aclHandler,
      );
      aclManager.enable();
    });

    it('requests the highest level that the grants need per navigable', async () => {
      await aclManager.requestAccess({
        grants: [
          // Non-navigable items are not sent to the embedder.
          {commands: ['browsingContext.create'], events: []},
          {
            commands: ['browsingContext.captureScreenshot'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
          {
            commands: ['browsingContext.navigate'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
          // A trailing `read` grant must not downgrade `write` to `read`.
          {
            commands: ['browsingContext.locateNodes'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
          // An event-only grant needs `read`.
          {
            commands: [],
            events: ['log.entryAdded'],
            context: TOP_LEVEL_CONTEXT_2,
          },
        ],
        reason: 'Fill in the checkout form.',
      });

      // The embedder sees only navigables and levels.
      sinon.assert.calledOnceWithExactly(requestAccess, {
        [TOP_LEVEL_CONTEXT_1]: 'write',
        [TOP_LEVEL_CONTEXT_2]: 'read',
      });
      assert.isTrue(
        aclManager.isCommandAllowed(
          'browsingContext.navigate',
          TOP_LEVEL_CONTEXT_1,
        ),
      );
      assert.isTrue(
        aclManager.isEventAllowed('log.entryAdded', TOP_LEVEL_CONTEXT_2),
      );
    });

    it('maps every supported command to one level', async () => {
      const readCommands = [
        'browsingContext.captureScreenshot',
        'browsingContext.getTree',
        'browsingContext.locateNodes',
        'goog:browsingContext.getAccessibilityTree',
        'goog:webmcp.getTools',
        'script.callFunction',
        'script.evaluate',
      ];
      for (const command of SUPPORTED_ACL_COMMANDS) {
        // `browsingContext.create` takes no navigable, so it has no level.
        if (command === 'browsingContext.create') {
          continue;
        }
        requestAccess.resetHistory();
        await aclManager.requestAccess({
          grants: [
            {commands: [command], events: [], context: TOP_LEVEL_CONTEXT_1},
          ],
        });
        sinon.assert.calledOnceWithExactly(requestAccess, {
          [TOP_LEVEL_CONTEXT_1]: readCommands.includes(command)
            ? 'read'
            : 'write',
        });
      }
    });

    it('does not ask the embedder about requests without a navigable', async () => {
      await aclManager.requestAccess({
        grants: [{commands: ['browsingContext.create'], events: []}],
      });

      sinon.assert.notCalled(requestAccess);
      assert.isTrue(aclManager.isCommandAllowed('browsingContext.create'));
    });

    it('adds no grants if the embedder refuses', async () => {
      requestAccess.resolves({approved: false, reason: 'No active task'});

      let error: unknown;
      try {
        await aclManager.requestAccess({
          grants: [
            {commands: ['browsingContext.create'], events: []},
            {
              commands: ['browsingContext.navigate'],
              events: [],
              context: TOP_LEVEL_CONTEXT_1,
            },
          ],
        });
      } catch (err) {
        error = err;
      }

      assert.instanceOf(error, UnsupportedOperationException);
      assert.strictEqual(
        (error as Error).message,
        'The access request was refused: No active task',
      );
      // The request is all-or-nothing.
      assert.isFalse(aclManager.isCommandAllowed('browsingContext.create'));
      assert.isFalse(
        aclManager.isCommandAllowed(
          'browsingContext.navigate',
          TOP_LEVEL_CONTEXT_1,
        ),
      );
    });

    it('adds no grants if the embedder gives a malformed decision or fails', async () => {
      for (const setUp of [
        () => requestAccess.resolves(undefined),
        () => requestAccess.resolves({approved: 'yes'}),
        () => requestAccess.rejects(new Error('embedder failed')),
      ]) {
        setUp();
        let error: unknown;
        try {
          await aclManager.requestAccess({
            grants: [
              {
                commands: ['browsingContext.navigate'],
                events: [],
                context: TOP_LEVEL_CONTEXT_1,
              },
            ],
          });
        } catch (err) {
          error = err;
        }
        assert.instanceOf(error, Error);
        assert.isFalse(
          aclManager.isCommandAllowed(
            'browsingContext.navigate',
            TOP_LEVEL_CONTEXT_1,
          ),
        );
      }
    });

    it('removes the grants above the new level and emits `goog:session.changed`', async () => {
      const {grants} = await aclManager.requestAccess({
        grants: [
          {
            commands: ['browsingContext.captureScreenshot'],
            events: ['log.entryAdded'],
            context: TOP_LEVEL_CONTEXT_1,
          },
          {
            commands: ['browsingContext.navigate'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
          {
            commands: ['browsingContext.navigate'],
            events: [],
            context: TOP_LEVEL_CONTEXT_2,
          },
          {commands: ['browsingContext.create'], events: []},
        ],
      });

      // `read` keeps the read grant and removes the write grant.
      onAccessChanged({[TOP_LEVEL_CONTEXT_1]: 'read'}, 'The user revoked it');

      sinon.assert.calledOnceWithExactly(emitEvent, {
        type: 'event',
        method: ChromiumBidi.GoogSession.EventNames.Changed,
        params: {
          grants: [grants[0], grants[2], grants[3]],
          reason: 'The user revoked it',
        },
      });
      assert.isTrue(
        aclManager.isCommandAllowed(
          'browsingContext.captureScreenshot',
          TOP_LEVEL_CONTEXT_1,
        ),
      );
      assert.isFalse(
        aclManager.isCommandAllowed(
          'browsingContext.navigate',
          TOP_LEVEL_CONTEXT_1,
        ),
      );
      // Other navigables keep their access.
      assert.isTrue(
        aclManager.isCommandAllowed(
          'browsingContext.navigate',
          TOP_LEVEL_CONTEXT_2,
        ),
      );

      // `none`, and unknown levels, remove all grants of the navigable.
      emitEvent.resetHistory();
      onAccessChanged({
        [TOP_LEVEL_CONTEXT_1]: 'none',
        [TOP_LEVEL_CONTEXT_2]: 'unknown' as TabAccessLevel,
      });

      sinon.assert.calledOnceWithExactly(emitEvent, {
        type: 'event',
        method: ChromiumBidi.GoogSession.EventNames.Changed,
        params: {grants: [grants[3]]},
      });
      assert.isFalse(
        aclManager.isEventAllowed('log.entryAdded', TOP_LEVEL_CONTEXT_1),
      );
      assert.isTrue(aclManager.isCommandAllowed('browsingContext.create'));
    });

    it('emits no event if the access change removes no grant', async () => {
      await aclManager.requestAccess({
        grants: [
          {
            commands: ['browsingContext.captureScreenshot'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
        ],
      });

      // The level still covers the grant, and the other navigable has none.
      onAccessChanged({
        [TOP_LEVEL_CONTEXT_1]: 'write',
        [TOP_LEVEL_CONTEXT_2]: 'none',
      });
      onAccessChanged({[TOP_LEVEL_CONTEXT_1]: 'read'});

      sinon.assert.notCalled(emitEvent);
    });

    it('refuses the request if access is lowered before the request settles', async () => {
      for (const loweredLevel of ['read', 'none'] as const) {
        let resolveRequest!: (decision: {approved: true}) => void;
        requestAccess.returns(
          new Promise<{approved: true}>((resolve) => {
            resolveRequest = resolve;
          }),
        );

        const pending = aclManager.requestAccess({
          grants: [
            {commands: ['browsingContext.create'], events: []},
            {
              commands: ['browsingContext.navigate'],
              events: [],
              context: TOP_LEVEL_CONTEXT_1,
            },
          ],
        });

        // Resolve and lower access in the same turn before the await resumes.
        resolveRequest({approved: true});
        onAccessChanged({[TOP_LEVEL_CONTEXT_1]: loweredLevel});

        let error: unknown;
        try {
          await pending;
        } catch (err) {
          error = err;
        }
        assert.instanceOf(error, UnsupportedOperationException);
        assert.isFalse(aclManager.isCommandAllowed('browsingContext.create'));
        assert.isFalse(
          aclManager.isCommandAllowed(
            'browsingContext.navigate',
            TOP_LEVEL_CONTEXT_1,
          ),
        );
      }
    });

    it('refuses the request if its navigable closes before the request settles', async () => {
      // Holds the embedder's decision until the navigable closes.
      let resolveRequest!: (decision: {approved: true}) => void;
      requestAccess.returns(
        new Promise<{approved: true}>((resolve) => {
          resolveRequest = resolve;
        }),
      );
      const pending = aclManager.requestAccess({
        grants: [
          {
            commands: ['browsingContext.navigate'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
        ],
      });

      // Simulate closing TOP_LEVEL_CONTEXT_1 before the embedder approves.
      browsingContextStorage.deleteContextById(TOP_LEVEL_CONTEXT_1);
      resolveRequest({approved: true});

      let error: unknown;
      try {
        await pending;
      } catch (err) {
        error = err;
      }
      // A grant added after the close would outlive its navigable.
      assert.instanceOf(error, UnsupportedOperationException);
    });
  });

  describe('revokeAccess', () => {
    it('removes grants by ID and ignores unknown IDs', async () => {
      aclManager.enable();
      const {
        grants: [treeGrant, navigateGrant],
      } = await aclManager.requestAccess({
        grants: [
          {commands: ['browsingContext.getTree'], events: []},
          {
            commands: ['browsingContext.navigate'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
        ],
      });

      aclManager.revokeAccess({
        grants: [navigateGrant!.grant, 'unknown-grant'],
      });
      assert.isFalse(
        aclManager.isCommandAllowed(
          'browsingContext.navigate',
          TOP_LEVEL_CONTEXT_1,
        ),
      );
      // Other grants keep their access.
      assert.isTrue(aclManager.isCommandAllowed('browsingContext.getTree'));

      aclManager.revokeAccess({grants: [treeGrant.grant]});
      assert.isFalse(aclManager.isCommandAllowed('browsingContext.getTree'));
    });

    it('keeps the access of other grants with the same command', async () => {
      aclManager.enable();
      const request = {
        grants: [
          {
            commands: ['browsingContext.navigate'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
        ],
      } satisfies GoogSession.RequestAccessParameters;
      const {grants} = await aclManager.requestAccess(request);
      // An identical request adds an independent grant.
      await aclManager.requestAccess(request);

      aclManager.revokeAccess({grants: [grants[0].grant]});
      assert.isTrue(
        aclManager.isCommandAllowed(
          'browsingContext.navigate',
          TOP_LEVEL_CONTEXT_1,
        ),
      );
    });
  });

  describe('closed navigables', () => {
    it('removes the grants of a closed navigable and emits `goog:session.changed`', async () => {
      aclManager.enable();
      // One grant per scope: no navigable, the closing tab, another tab.
      const {
        grants: [overviewGrant, , otherTabGrant],
      } = await aclManager.requestAccess({
        grants: [
          {commands: ['browsingContext.getTree'], events: []},
          {
            commands: ['browsingContext.navigate'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
          {
            commands: ['browsingContext.navigate'],
            events: [],
            context: TOP_LEVEL_CONTEXT_2,
          },
        ],
      });
      // A `read`-level grant goes too: closing lowers access to `none`.
      await aclManager.requestAccess({
        grants: [
          {
            commands: [],
            events: [ChromiumBidi.Log.EventNames.LogEntryAdded],
            context: TOP_LEVEL_CONTEXT_1,
          },
        ],
      });

      // Simulate closing TOP_LEVEL_CONTEXT_1.
      browsingContextStorage.deleteContextById(TOP_LEVEL_CONTEXT_1);

      // The event lists all remaining grants.
      sinon.assert.calledOnceWithExactly(emitEvent, {
        type: 'event',
        method: ChromiumBidi.GoogSession.EventNames.Changed,
        params: {
          grants: [overviewGrant, otherTabGrant],
          reason: 'The browsing context was closed.',
        },
      });
      // Other grants keep their access.
      assert.isTrue(aclManager.isCommandAllowed('browsingContext.getTree'));
      assert.isTrue(
        aclManager.isCommandAllowed(
          'browsingContext.navigate',
          TOP_LEVEL_CONTEXT_2,
        ),
      );

      // Each closed navigable with grants gets its own event.
      emitEvent.resetHistory();
      browsingContextStorage.deleteContextById(TOP_LEVEL_CONTEXT_2);
      sinon.assert.calledOnceWithExactly(emitEvent, {
        type: 'event',
        method: ChromiumBidi.GoogSession.EventNames.Changed,
        params: {
          grants: [overviewGrant],
          reason: 'The browsing context was closed.',
        },
      });
    });

    it('does not emit `goog:session.changed` for navigables without grants', async () => {
      aclManager.enable();
      await aclManager.requestAccess({
        grants: [
          {
            commands: ['browsingContext.navigate'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
        ],
      });

      // Child navigables never hold grants, and TOP_LEVEL_CONTEXT_2 has none.
      for (const context of [
        GRANDCHILD_CONTEXT,
        CHILD_CONTEXT,
        TOP_LEVEL_CONTEXT_2,
      ]) {
        browsingContextStorage.deleteContextById(context);
      }

      sinon.assert.notCalled(emitEvent);
      // Closing an iframe keeps the grants of its tab.
      assert.isTrue(
        aclManager.isCommandAllowed(
          'browsingContext.navigate',
          TOP_LEVEL_CONTEXT_1,
        ),
      );
    });
  });

  describe('isCommandAllowed', () => {
    it('denies commands in closed navigables', async () => {
      aclManager.enable();
      await aclManager.requestAccess({
        grants: [
          {
            commands: ['browsingContext.navigate'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
        ],
      });

      // Simulate closing TOP_LEVEL_CONTEXT_1.
      browsingContextStorage.deleteContextById(TOP_LEVEL_CONTEXT_1);

      for (const context of [TOP_LEVEL_CONTEXT_1, CHILD_CONTEXT]) {
        assert.isFalse(
          aclManager.isCommandAllowed('browsingContext.navigate', context),
        );
      }
    });
  });

  describe('assertCommandAllowed', () => {
    it('allows any command and target when disabled', () => {
      for (const command of [
        'network.addIntercept',
        'goog:cdp.sendCommand',
        'unknown.command',
      ]) {
        assert.doesNotThrow(() => aclManager.assertCommandAllowed(command, {}));
      }
      assert.doesNotThrow(() =>
        aclManager.assertCommandAllowed('script.evaluate', {
          target: {realm: 'any-realm'},
        }),
      );
    });

    it('always allows exempt commands', () => {
      aclManager.enable();

      const expectedExemptCommands = [
        'goog:session.requestAccess',
        'goog:session.revokeAccess',
        'session.end',
        'session.new',
        'session.status',
        'session.subscribe',
        'session.unsubscribe',
      ];
      assert.sameMembers([...ACL_EXEMPT_COMMANDS], expectedExemptCommands);
      for (const command of expectedExemptCommands) {
        assert.doesNotThrow(() => aclManager.assertCommandAllowed(command, {}));
      }
    });

    it('throws unsupported operation for commands that grants cannot hold', () => {
      aclManager.enable();

      for (const command of [
        'network.addIntercept',
        'goog:cdp.sendCommand',
        'unknown.command',
      ]) {
        assert.throws(
          () =>
            aclManager.assertCommandAllowed(command, {
              context: TOP_LEVEL_CONTEXT_1,
            }),
          UnsupportedOperationException,
          `Command '${command}' is not supported in restricted sessions.`,
        );
      }
    });

    it('throws unsupported operation for commands that no grant allows', async () => {
      aclManager.enable();
      await aclManager.requestAccess({
        grants: [{commands: ['browsingContext.getTree'], events: []}],
      });

      assert.doesNotThrow(() =>
        aclManager.assertCommandAllowed('browsingContext.getTree', {}),
      );
      assert.throws(
        () =>
          aclManager.assertCommandAllowed('browsingContext.create', {
            type: 'tab',
          }),
        UnsupportedOperationException,
        "Command 'browsingContext.create' is not allowed by the session ACL.",
      );
      assert.throws(
        () =>
          aclManager.assertCommandAllowed('browsingContext.navigate', {
            context: TOP_LEVEL_CONTEXT_1,
            url: 'about:blank',
          }),
        UnsupportedOperationException,
        `Command 'browsingContext.navigate' is not allowed by the session ACL for browsing context '${TOP_LEVEL_CONTEXT_1}'.`,
      );
      assert.throws(
        () =>
          aclManager.assertCommandAllowed('script.evaluate', {
            target: {context: TOP_LEVEL_CONTEXT_1},
          }),
        UnsupportedOperationException,
        `Command 'script.evaluate' is not allowed by the session ACL for browsing context '${TOP_LEVEL_CONTEXT_1}'.`,
      );
    });

    const CONTEXT_TARGET_COMMANDS = [
      'browsingContext.captureScreenshot',
      'browsingContext.close',
      'browsingContext.handleUserPrompt',
      'browsingContext.locateNodes',
      'browsingContext.navigate',
      'browsingContext.reload',
      'browsingContext.traverseHistory',
      'goog:browsingContext.getAccessibilityTree',
      'goog:webmcp.cancelInvocation',
      'goog:webmcp.getTools',
      'goog:webmcp.invokeTool',
      'input.performActions',
      'input.releaseActions',
    ];

    it('covers every supported ACL command with a target rule test', () => {
      assert.sameMembers(
        [...SUPPORTED_ACL_COMMANDS],
        [
          'browsingContext.create',
          'browsingContext.getTree',
          ...CONTEXT_TARGET_COMMANDS,
          'script.callFunction',
          'script.evaluate',
        ],
      );
    });

    it('checks commands without a target against `context: null` grants only', async () => {
      aclManager.enable();
      for (const params of [
        {type: 'tab'},
        // Unlike most commands, `browsingContext.create` ignores these.
        {type: 'tab', referenceContext: TOP_LEVEL_CONTEXT_1},
        {type: 'tab', context: TOP_LEVEL_CONTEXT_1},
      ]) {
        assert.throws(
          () =>
            aclManager.assertCommandAllowed('browsingContext.create', params),
          UnsupportedOperationException,
          "Command 'browsingContext.create' is not allowed by the session ACL.",
        );
      }

      await aclManager.requestAccess({
        grants: [{commands: ['browsingContext.create'], events: []}],
      });
      assert.doesNotThrow(() =>
        aclManager.assertCommandAllowed('browsingContext.create', {
          type: 'tab',
          referenceContext: TOP_LEVEL_CONTEXT_1,
        }),
      );
    });

    it('scopes `browsingContext.getTree` by `root`', async () => {
      aclManager.enable();
      await aclManager.requestAccess({
        grants: [
          {
            commands: ['browsingContext.getTree'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
        ],
      });

      // A grant for a navigable allows `root` only in that navigable.
      for (const root of [TOP_LEVEL_CONTEXT_1, CHILD_CONTEXT]) {
        assert.doesNotThrow(() =>
          aclManager.assertCommandAllowed('browsingContext.getTree', {root}),
        );
      }
      for (const root of [TOP_LEVEL_CONTEXT_2, UNKNOWN_CONTEXT]) {
        assert.throws(
          () =>
            aclManager.assertCommandAllowed('browsingContext.getTree', {root}),
          UnsupportedOperationException,
          `Command 'browsingContext.getTree' is not allowed by the session ACL for browsing context '${root}'.`,
        );
      }
      // It doesn't allow the tab overview.
      assert.throws(
        () => aclManager.assertCommandAllowed('browsingContext.getTree', {}),
        UnsupportedOperationException,
        "Command 'browsingContext.getTree' is not allowed by the session ACL.",
      );

      // A `context: null` grant allows the tab overview, but not `root` in
      // other navigables.
      await aclManager.requestAccess({
        grants: [{commands: ['browsingContext.getTree'], events: []}],
      });
      assert.doesNotThrow(() =>
        aclManager.assertCommandAllowed('browsingContext.getTree', {}),
      );
      assert.throws(
        () =>
          aclManager.assertCommandAllowed('browsingContext.getTree', {
            root: TOP_LEVEL_CONTEXT_2,
          }),
        UnsupportedOperationException,
        `Command 'browsingContext.getTree' is not allowed by the session ACL for browsing context '${TOP_LEVEL_CONTEXT_2}'.`,
      );
    });

    it('checks `context` against the grants of its top-level navigable', async () => {
      aclManager.enable();
      for (const command of CONTEXT_TARGET_COMMANDS) {
        await aclManager.requestAccess({
          grants: [
            {commands: [command], events: [], context: TOP_LEVEL_CONTEXT_1},
          ],
        });

        for (const context of [
          TOP_LEVEL_CONTEXT_1,
          CHILD_CONTEXT,
          GRANDCHILD_CONTEXT,
        ]) {
          assert.doesNotThrow(() =>
            aclManager.assertCommandAllowed(command, {
              context,
            }),
          );
        }
        for (const context of [
          TOP_LEVEL_CONTEXT_2,
          CHILD_CONTEXT_2,
          UNKNOWN_CONTEXT,
        ]) {
          assert.throws(
            () => aclManager.assertCommandAllowed(command, {context}),
            UnsupportedOperationException,
            `Command '${command}' is not allowed by the session ACL for browsing context '${context}'.`,
          );
        }
        for (const params of [
          // Malformed or missing targets match no grant.
          {context: 42},
          {},
          null,
          // Only `script` commands run in `target`.
          {target: {context: TOP_LEVEL_CONTEXT_1}},
        ]) {
          assert.throws(
            () => aclManager.assertCommandAllowed(command, params),
            UnsupportedOperationException,
            `Command '${command}' is not allowed by the session ACL.`,
          );
        }
      }
    });

    for (const command of ['script.callFunction', 'script.evaluate'] as const) {
      it(`checks \`target.context\` against the grants of its top-level navigable for \`${command}\``, async () => {
        aclManager.enable();
        await aclManager.requestAccess({
          grants: [
            {commands: [command], events: [], context: TOP_LEVEL_CONTEXT_1},
          ],
        });

        for (const context of [
          TOP_LEVEL_CONTEXT_1,
          CHILD_CONTEXT,
          GRANDCHILD_CONTEXT,
        ]) {
          assert.doesNotThrow(() =>
            aclManager.assertCommandAllowed(command, {
              target: {context, sandbox: SANDBOX},
            }),
          );
        }
        for (const params of [
          {target: {context: CHILD_CONTEXT_2, sandbox: SANDBOX}},
          // `script` commands run in `target`, not in `context`.
          {
            context: TOP_LEVEL_CONTEXT_1,
            target: {context: CHILD_CONTEXT_2, sandbox: SANDBOX},
          },
        ]) {
          assert.throws(
            () => aclManager.assertCommandAllowed(command, params),
            UnsupportedOperationException,
            `Command '${command}' is not allowed by the session ACL for browsing context '${CHILD_CONTEXT_2}'.`,
          );
        }
        for (const params of [
          // Targets without a string `target.context` match no grant.
          {target: {context: 42, sandbox: SANDBOX}},
          {target: {realm: 'window-realm'}},
          {target: {realm: 'window-realm', sandbox: SANDBOX}},
          {target: {realm: 42}},
          {target: {}},
          {target: null},
          {target: TOP_LEVEL_CONTEXT_1},
          {},
          null,
        ]) {
          assert.throws(
            () => aclManager.assertCommandAllowed(command, params),
            UnsupportedOperationException,
            `Command '${command}' is not allowed by the session ACL.`,
          );
        }
      });

      it(`tracks write access separately from read-level \`${command}\` grants`, async () => {
        const requestAccess = sinon.stub().resolves({approved: true});
        let onAccessChanged:
          | ((navigables: Record<string, 'none' | 'read' | 'write'>) => void)
          | undefined;
        aclManager = new AclManager(browsingContextStorage, emitEvent, {
          requestAccess,
          setOnAccessChanged: (listener) => {
            onAccessChanged = listener;
          },
        });
        aclManager.enable();

        await aclManager.requestAccess({
          grants: [
            {commands: [command], events: [], context: TOP_LEVEL_CONTEXT_1},
          ],
        });
        sinon.assert.calledOnceWithExactly(requestAccess, {
          [TOP_LEVEL_CONTEXT_1]: 'read',
        });
        assert.isFalse(aclManager.hasWriteAccess(TOP_LEVEL_CONTEXT_1));
        assert.isFalse(aclManager.hasWriteAccess(CHILD_CONTEXT));

        await aclManager.requestAccess({
          grants: [
            {
              commands: ['browsingContext.navigate'],
              events: [],
              context: TOP_LEVEL_CONTEXT_1,
            },
          ],
        });
        assert.isTrue(aclManager.hasWriteAccess(TOP_LEVEL_CONTEXT_1));
        assert.isTrue(aclManager.hasWriteAccess(CHILD_CONTEXT));

        // Downgrading to `read` removes the write grant while keeping the script grant.
        onAccessChanged?.({[TOP_LEVEL_CONTEXT_1]: 'read'});
        assert.isFalse(aclManager.hasWriteAccess(TOP_LEVEL_CONTEXT_1));
        assert.isTrue(
          aclManager.isCommandAllowed(command, TOP_LEVEL_CONTEXT_1),
        );
      });
    }
  });

  describe('isEventAllowed', () => {
    const NAVIGATION_COMMITTED =
      ChromiumBidi.BrowsingContext.EventNames.NavigationCommitted;
    const LOG_ENTRY_ADDED = ChromiumBidi.Log.EventNames.LogEntryAdded;

    it('allows any event when disabled', () => {
      // Disabled by default, even though there are no grants.
      assert.isTrue(
        aclManager.isEventAllowed(
          ChromiumBidi.BrowsingContext.EventNames.ContextCreated,
          TOP_LEVEL_CONTEXT_1,
        ),
      );
      assert.isTrue(
        aclManager.isEventAllowed(
          ChromiumBidi.Network.EventNames.BeforeRequestSent,
          null,
        ),
      );
    });

    it('supports only the reviewed events', () => {
      // Spelled out, so adding an event to the ACL needs a test update.
      assert.sameMembers(
        [...SUPPORTED_ACL_EVENTS],
        [
          ChromiumBidi.BrowsingContext.EventNames.ContextCreated,
          ChromiumBidi.BrowsingContext.EventNames.ContextDestroyed,
          ChromiumBidi.BrowsingContext.EventNames.FragmentNavigated,
          ChromiumBidi.BrowsingContext.EventNames.HistoryUpdated,
          ChromiumBidi.BrowsingContext.EventNames.NavigationCommitted,
          ChromiumBidi.BrowsingContext.EventNames.UserPromptClosed,
          ChromiumBidi.BrowsingContext.EventNames.UserPromptOpened,
          ChromiumBidi.GoogWebmcp.EventNames.ToolInvoked,
          ChromiumBidi.GoogWebmcp.EventNames.ToolResponded,
          ChromiumBidi.GoogWebmcp.EventNames.ToolsAdded,
          ChromiumBidi.GoogWebmcp.EventNames.ToolsRemoved,
          ChromiumBidi.Log.EventNames.LogEntryAdded,
        ],
      );
    });

    it('allows the events of a grant only for its navigable and its children', async () => {
      aclManager.enable();
      await aclManager.requestAccess({
        grants: [
          {
            commands: [],
            events: [LOG_ENTRY_ADDED],
            context: TOP_LEVEL_CONTEXT_1,
          },
        ],
      });

      assert.isTrue(
        aclManager.isEventAllowed(LOG_ENTRY_ADDED, TOP_LEVEL_CONTEXT_1),
      );
      assert.isTrue(
        aclManager.isEventAllowed(LOG_ENTRY_ADDED, GRANDCHILD_CONTEXT),
      );
      assert.isFalse(
        aclManager.isEventAllowed(LOG_ENTRY_ADDED, TOP_LEVEL_CONTEXT_2),
      );
      assert.isFalse(aclManager.isEventAllowed(LOG_ENTRY_ADDED, null));
      assert.isFalse(
        aclManager.isEventAllowed(LOG_ENTRY_ADDED, UNKNOWN_CONTEXT),
      );
      // Grants allow only the events they contain.
      assert.isFalse(
        aclManager.isEventAllowed(NAVIGATION_COMMITTED, TOP_LEVEL_CONTEXT_1),
      );
    });

    it('stops the events of revoked grants', async () => {
      aclManager.enable();
      const {grants} = await aclManager.requestAccess({
        grants: [
          {
            commands: [],
            events: [LOG_ENTRY_ADDED],
            context: TOP_LEVEL_CONTEXT_1,
          },
        ],
      });
      assert.isTrue(
        aclManager.isEventAllowed(LOG_ENTRY_ADDED, TOP_LEVEL_CONTEXT_1),
      );

      aclManager.revokeAccess({grants: [grants[0].grant]});

      assert.isFalse(
        aclManager.isEventAllowed(LOG_ENTRY_ADDED, TOP_LEVEL_CONTEXT_1),
      );
    });
  });

  describe('normalizeAccessGrantRequest', () => {
    it('drops duplicates and sets an absent context to null', () => {
      // A non-navigable item without `context` gets `context: null`.
      assert.deepEqual(
        AclManager.normalizeAccessGrantRequest(
          {
            commands: ['browsingContext.create', 'browsingContext.create'],
            events: [],
          },
          browsingContextStorage,
        ),
        {commands: ['browsingContext.create'], events: [], context: null},
      );
      // A navigable item keeps its context and the first-seen order.
      assert.deepEqual(
        AclManager.normalizeAccessGrantRequest(
          {
            commands: ['script.evaluate', 'browsingContext.navigate'],
            events: [
              ChromiumBidi.Log.EventNames.LogEntryAdded,
              ChromiumBidi.Log.EventNames.LogEntryAdded,
            ],
            context: TOP_LEVEL_CONTEXT_1,
          },
          browsingContextStorage,
        ),
        {
          commands: ['script.evaluate', 'browsingContext.navigate'],
          events: [ChromiumBidi.Log.EventNames.LogEntryAdded],
          context: TOP_LEVEL_CONTEXT_1,
        },
      );
    });

    it('accepts `browsingContext.getTree` in both scopes', () => {
      // Without `context`, the item asks for the tab overview.
      assert.deepEqual(
        AclManager.normalizeAccessGrantRequest(
          {commands: ['browsingContext.getTree'], events: []},
          browsingContextStorage,
        ),
        {commands: ['browsingContext.getTree'], events: [], context: null},
      );
      // With `context`, the item asks for `root` in that navigable.
      assert.deepEqual(
        AclManager.normalizeAccessGrantRequest(
          {
            commands: ['browsingContext.getTree'],
            events: [],
            context: TOP_LEVEL_CONTEXT_1,
          },
          browsingContextStorage,
        ),
        {
          commands: ['browsingContext.getTree'],
          events: [],
          context: TOP_LEVEL_CONTEXT_1,
        },
      );
    });

    it('rejects items without commands and events', () => {
      // Empty items grant nothing, with or without a context.
      for (const context of [null, TOP_LEVEL_CONTEXT_1]) {
        assert.throws(
          () =>
            AclManager.normalizeAccessGrantRequest(
              {commands: [], events: [], context},
              browsingContextStorage,
            ),
          InvalidArgumentException,
        );
      }
    });

    it('rejects unsupported commands and events', () => {
      // Only reviewed commands can be granted.
      assert.throws(
        () =>
          AclManager.normalizeAccessGrantRequest(
            {commands: ['network.addIntercept'], events: []},
            browsingContextStorage,
          ),
        UnsupportedOperationException,
      );
      // Only reviewed events can be granted.
      assert.throws(
        () =>
          AclManager.normalizeAccessGrantRequest(
            {
              commands: [],
              events: ['goog:session.changed'],
              context: TOP_LEVEL_CONTEXT_1,
            },
            browsingContextStorage,
          ),
        UnsupportedOperationException,
      );
    });

    it('rejects commands and events outside the scope of the item', () => {
      // Navigable commands need a context.
      assert.throws(
        () =>
          AclManager.normalizeAccessGrantRequest(
            {commands: ['browsingContext.navigate'], events: [], context: null},
            browsingContextStorage,
          ),
        InvalidArgumentException,
      );
      // Script commands act in `target.context`, so they need one too.
      assert.throws(
        () =>
          AclManager.normalizeAccessGrantRequest(
            {commands: ['script.evaluate'], events: [], context: null},
            browsingContextStorage,
          ),
        InvalidArgumentException,
      );
      // Commands without a navigable target need `context: null`.
      assert.throws(
        () =>
          AclManager.normalizeAccessGrantRequest(
            {
              commands: ['browsingContext.create'],
              events: [],
              context: TOP_LEVEL_CONTEXT_1,
            },
            browsingContextStorage,
          ),
        InvalidArgumentException,
      );
      // Events come from a navigable, so they need a context too.
      assert.throws(
        () =>
          AclManager.normalizeAccessGrantRequest(
            {commands: [], events: [ChromiumBidi.Log.EventNames.LogEntryAdded]},
            browsingContextStorage,
          ),
        InvalidArgumentException,
      );
    });

    it('rejects unknown and non-top-level contexts', () => {
      // Unknown navigables fail like any unknown `context`.
      assert.throws(
        () =>
          AclManager.normalizeAccessGrantRequest(
            {
              commands: ['browsingContext.navigate'],
              events: [],
              context: UNKNOWN_CONTEXT,
            },
            browsingContextStorage,
          ),
        NoSuchFrameException,
      );
      // Grants scope whole tabs, so child navigables are invalid.
      assert.throws(
        () =>
          AclManager.normalizeAccessGrantRequest(
            {
              commands: ['browsingContext.navigate'],
              events: [],
              context: CHILD_CONTEXT,
            },
            browsingContextStorage,
          ),
        InvalidArgumentException,
      );
    });
  });
});
