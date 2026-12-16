/*
 * Copyright 2025 Google LLC.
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

import {
  InvalidArgumentException,
  NoSuchFrameException,
  NoSuchUserContextException,
} from '../../../protocol/protocol.js';
import type {BrowsingContextImpl} from '../context/BrowsingContextImpl.js';
import {BrowsingContextStorage} from '../context/BrowsingContextStorage.js';

import {ContextConfig} from './ContextConfig.js';
import {ContextConfigStorage} from './ContextConfigStorage.js';
import {UserContextStorage} from './UserContextStorage.js';

describe('ContextConfigStorage', () => {
  const USER_CONTEXT = 'some user context';
  const BROWSER_CONTEXT = 'some browsing context';

  let browsingContextStorage: BrowsingContextStorage;
  let userContextStorage: sinon.SinonStubbedInstance<UserContextStorage>;
  let storage: ContextConfigStorage;
  let browsingContext: BrowsingContextImpl;

  beforeEach(() => {
    browsingContextStorage = new BrowsingContextStorage();
    browsingContext = {
      id: BROWSER_CONTEXT,
      userContext: USER_CONTEXT,
      isTopLevelContext: () => true,
    } as unknown as BrowsingContextImpl;
    browsingContextStorage.addContext(browsingContext);

    userContextStorage = sinon.createStubInstance(UserContextStorage);
    userContextStorage.verifyUserContextIdList.resolves();
    storage = new ContextConfigStorage(
      browsingContextStorage,
      userContextStorage,
    );
  });

  describe('getActiveConfig', () => {
    // Test cases for various configuration scenarios.
    [
      // Global config only.
      {
        global: {acceptInsecureCerts: true, prerenderingDisabled: true},
        expected: {acceptInsecureCerts: true, prerenderingDisabled: true},
        name: 'should return the global config if no other configs are set',
      },
      // User context overrides global.
      {
        global: {acceptInsecureCerts: true, prerenderingDisabled: true},
        user: {acceptInsecureCerts: false},
        expected: {acceptInsecureCerts: false, prerenderingDisabled: true},
        name: 'should override global config with user context config',
      },
      // Browsing context overrides global and user context.
      {
        global: {acceptInsecureCerts: false, prerenderingDisabled: true},
        user: {acceptInsecureCerts: false, prerenderingDisabled: false},
        browsing: {acceptInsecureCerts: true},
        expected: {acceptInsecureCerts: true, prerenderingDisabled: false},
        name: 'should override global and user context configs with browsing context config',
      },
      // Undefined in user context does not override global.
      {
        global: {acceptInsecureCerts: true, prerenderingDisabled: true},
        user: {acceptInsecureCerts: undefined, prerenderingDisabled: false},
        expected: {acceptInsecureCerts: true, prerenderingDisabled: false},
        name: 'should not override with undefined from user context config',
      },
      // Undefined in browsing context does not override user context.
      {
        global: {acceptInsecureCerts: true, prerenderingDisabled: true},
        user: {acceptInsecureCerts: false, prerenderingDisabled: false},
        browsing: {acceptInsecureCerts: undefined, prerenderingDisabled: true},
        expected: {acceptInsecureCerts: false, prerenderingDisabled: true},
        name: 'should not override with undefined from browsing context config',
      },
      // Undefined in both user and browsing context does not override global.
      {
        global: {acceptInsecureCerts: true, prerenderingDisabled: true},
        user: {acceptInsecureCerts: undefined, prerenderingDisabled: false},
        browsing: {
          acceptInsecureCerts: undefined,
          prerenderingDisabled: undefined,
        },
        expected: {acceptInsecureCerts: true, prerenderingDisabled: false},
        name: 'should not override with undefined from either user or browsing context config',
      },
      // Sequential updates to global context.
      {
        global: [{acceptInsecureCerts: true}, {acceptInsecureCerts: undefined}],
        expected: {acceptInsecureCerts: true},
        name: 'should ignore undefined when updating global config',
      },
      // Sequential updates to user context.
      {
        global: {acceptInsecureCerts: true},
        user: [{acceptInsecureCerts: false}, {acceptInsecureCerts: undefined}],
        expected: {acceptInsecureCerts: false},
        name: 'should ignore undefined when updating user context config',
      },
      // Sequential updates to browsing context.
      {
        global: {acceptInsecureCerts: true},
        user: {acceptInsecureCerts: false},
        browsing: [
          {acceptInsecureCerts: true},
          {acceptInsecureCerts: undefined},
        ],
        expected: {acceptInsecureCerts: true},
        name: 'should ignore undefined when updating browsing context config',
      },
      // Null in user context falls back to global.
      {
        global: {viewport: {width: 1, height: 1}},
        user: {viewport: null},
        expected: {viewport: {width: 1, height: 1}},
        name: 'null should remove previously set value',
      },
      // Null in browsing context falls back to user context.
      {
        global: {viewport: {width: 1, height: 1}},
        user: {viewport: {width: 2, height: 2}},
        browsing: {viewport: null},
        expected: {viewport: {width: 2, height: 2}},
        name: 'null should remove previously set values',
      },
      // Value in browsing context overrides null in user context.
      {
        global: {viewport: {width: 1, height: 1}},
        user: {viewport: null},
        browsing: {viewport: {width: 3, height: 3}},
        expected: {viewport: {width: 3, height: 3}},
        name: 'should override null with value from browsing context config',
      },
      // ViewportMeta overrides across contexts.
      {
        global: {viewportMeta: true as const},
        expected: {viewportMeta: true as const},
        name: 'should return global viewportMeta config',
      },
      {
        global: [{viewportMeta: true as const}, {viewportMeta: null}],
        expected: {},
        name: 'null should remove previously set global viewportMeta value',
      },
      {
        global: {viewportMeta: true as const},
        user: {viewportMeta: null},
        expected: {viewportMeta: true as const},
        name: 'null in user context should fall back to global viewportMeta value',
      },
      {
        user: {viewportMeta: true as const},
        browsing: {viewportMeta: null},
        expected: {viewportMeta: true as const},
        name: 'null in browsing context should fall back to user context viewportMeta value',
      },
      {
        user: {viewportMeta: null},
        browsing: {viewportMeta: true as const},
        expected: {viewportMeta: true as const},
        name: 'viewportMeta true in browsing context should override null in user context',
      },
      {
        global: {textLayoutMode: 'mobile' as const},
        expected: {textLayoutMode: 'mobile' as const},
        name: 'should return global textLayoutMode config',
      },
      {
        global: [{textLayoutMode: 'mobile' as const}, {textLayoutMode: null}],
        expected: {},
        name: 'null should remove previously set global textLayoutMode value',
      },
      {
        global: {textLayoutMode: 'mobile' as const},
        user: {textLayoutMode: null},
        expected: {textLayoutMode: 'mobile' as const},
        name: 'null in user context should fall back to global textLayoutMode value',
      },
      {
        user: {textLayoutMode: 'mobile' as const},
        browsing: {textLayoutMode: null},
        expected: {textLayoutMode: 'mobile' as const},
        name: 'null in browsing context should fall back to user context textLayoutMode value',
      },
      {
        user: {textLayoutMode: null},
        browsing: {textLayoutMode: 'mobile' as const},
        expected: {textLayoutMode: 'mobile' as const},
        name: 'textLayoutMode in browsing context should override null in user context',
      },
    ].forEach(({name, global, user, browsing, expected}) => {
      it(name, async () => {
        if (global) {
          for (const config of Array.isArray(global) ? global : [global]) {
            await storage.updateConfig(config);
          }
        }
        if (user) {
          for (const config of Array.isArray(user) ? user : [user]) {
            await storage.updateConfig(config, undefined, [USER_CONTEXT]);
          }
        }
        if (browsing) {
          for (const config of Array.isArray(browsing)
            ? browsing
            : [browsing]) {
            await storage.updateConfig(config, [BROWSER_CONTEXT]);
          }
        }

        const activeConfig = storage.getActiveConfig(
          BROWSER_CONTEXT,
          USER_CONTEXT,
        );

        const expectedConfig = new ContextConfig();
        Object.assign(expectedConfig, expected);

        assert.deepEqual(activeConfig, expectedConfig);
      });
    });
  });

  describe('updateConfig', () => {
    let topLevelDefault: BrowsingContextImpl;
    let topLevelCustom: BrowsingContextImpl;
    let childContext: BrowsingContextImpl;

    beforeEach(() => {
      browsingContextStorage = new BrowsingContextStorage();
      storage = new ContextConfigStorage(
        browsingContextStorage,
        userContextStorage,
      );

      topLevelDefault = {
        id: 'top_default',
        userContext: 'default',
        isTopLevelContext: () => true,
      } as unknown as BrowsingContextImpl;
      topLevelCustom = {
        id: 'top_custom',
        userContext: 'custom_user_context',
        isTopLevelContext: () => true,
      } as unknown as BrowsingContextImpl;
      childContext = {
        id: 'child_context',
        userContext: 'default',
        parentId: 'top_default',
        isTopLevelContext: () => false,
      } as unknown as BrowsingContextImpl;

      browsingContextStorage.addContext(topLevelDefault);
      browsingContextStorage.addContext(topLevelCustom);
      browsingContextStorage.addContext(childContext);
    });

    it('returns all top-level contexts by default when neither is provided', async () => {
      const contexts = await storage.updateConfig({}, undefined, undefined);
      assert.deepEqual(contexts, [topLevelDefault, topLevelCustom]);
    });

    it('throws InvalidArgumentException when neither is provided and allowGlobal is false', async () => {
      try {
        await storage.updateConfig({}, undefined, undefined, false);
        assert.fail('Should have thrown');
      } catch (err) {
        assert.instanceOf(err, InvalidArgumentException);
      }
    });

    it('throws InvalidArgumentException when both contexts and userContexts are provided', async () => {
      try {
        await storage.updateConfig({}, ['top_default'], ['default']);
        assert.fail('Should have thrown');
      } catch (err) {
        assert.instanceOf(err, InvalidArgumentException);
      }
    });

    it('throws InvalidArgumentException when contexts is empty', async () => {
      try {
        await storage.updateConfig({}, [], undefined);
        assert.fail('Should have thrown');
      } catch (err) {
        assert.instanceOf(err, InvalidArgumentException);
      }
    });

    it('throws InvalidArgumentException when userContexts is empty', async () => {
      try {
        await storage.updateConfig({}, undefined, []);
        assert.fail('Should have thrown');
      } catch (err) {
        assert.instanceOf(err, InvalidArgumentException);
      }
    });

    it('throws InvalidArgumentException for non-top-level context', async () => {
      try {
        await storage.updateConfig({}, ['child_context'], undefined);
        assert.fail('Should have thrown');
      } catch (err) {
        assert.instanceOf(err, InvalidArgumentException);
      }
    });

    it('throws NoSuchFrameException for unknown context', async () => {
      try {
        await storage.updateConfig({}, ['unknown_context'], undefined);
        assert.fail('Should have thrown');
      } catch (err) {
        assert.instanceOf(err, NoSuchFrameException);
      }
    });

    it('throws NoSuchUserContextException for unknown user context', async () => {
      userContextStorage.verifyUserContextIdList.rejects(
        new NoSuchUserContextException('User context unknown not found'),
      );
      try {
        await storage.updateConfig({}, undefined, ['unknown']);
        assert.fail('Should have thrown');
      } catch (err) {
        assert.instanceOf(err, NoSuchUserContextException);
      }
    });

    it('deduplicates returned contexts', async () => {
      const contexts = await storage.updateConfig(
        {},
        ['top_default', 'top_default'],
        undefined,
      );
      assert.deepEqual(contexts, [topLevelDefault]);
    });

    it('updates global config when contexts and userContexts are undefined', async () => {
      const contexts = await storage.updateConfig(
        {acceptInsecureCerts: true},
        undefined,
        undefined,
      );
      assert.deepEqual(contexts, [topLevelDefault, topLevelCustom]);
      assert.strictEqual(
        storage.getActiveConfig('top_default', 'default').acceptInsecureCerts,
        true,
      );
      assert.strictEqual(
        storage.getActiveConfig('top_custom', 'custom_user_context')
          .acceptInsecureCerts,
        true,
      );
    });

    it('updates user context config when userContexts is provided', async () => {
      const contexts = await storage.updateConfig(
        {acceptInsecureCerts: true},
        undefined,
        ['custom_user_context'],
      );
      assert.deepEqual(contexts, [topLevelCustom]);
      assert.isUndefined(
        storage.getActiveConfig('top_default', 'default').acceptInsecureCerts,
      );
      assert.strictEqual(
        storage.getActiveConfig('top_custom', 'custom_user_context')
          .acceptInsecureCerts,
        true,
      );
    });

    it('updates browsing context config when contexts is provided', async () => {
      const contexts = await storage.updateConfig(
        {acceptInsecureCerts: true},
        ['top_default'],
        undefined,
      );
      assert.deepEqual(contexts, [topLevelDefault]);
      assert.strictEqual(
        storage.getActiveConfig('top_default', 'default').acceptInsecureCerts,
        true,
      );
      assert.isUndefined(
        storage.getActiveConfig('top_custom', 'custom_user_context')
          .acceptInsecureCerts,
      );
    });
  });

  describe('updateConfigWithRollback', () => {
    it('restores global keys without clobbering unrelated concurrent updates', async () => {
      await storage.updateConfig({
        fileDialogBehavior: {type: 'accept', paths: ['/tmp/a.txt']},
      });

      const {rollback} = await storage.updateConfigWithRollback({
        fileDialogBehavior: {type: 'dismiss'},
      });
      await storage.updateConfig({timezone: 'GMT+00:00'});

      const restoredContexts = rollback();

      assert.deepEqual(restoredContexts, [browsingContext]);
      assert.deepEqual(storage.getGlobalConfig().fileDialogBehavior, {
        type: 'accept',
        paths: ['/tmp/a.txt'],
      });
      assert.strictEqual(storage.getGlobalConfig().timezone, 'GMT+00:00');
    });

    it('restores unset user context override to global fallback even with duplicate IDs', async () => {
      await storage.updateConfig({
        fileDialogBehavior: {type: 'accept', paths: ['/tmp/a.txt']},
      });

      const {rollback} = await storage.updateConfigWithRollback(
        {fileDialogBehavior: {type: 'dismiss'}},
        undefined,
        [USER_CONTEXT, USER_CONTEXT],
      );
      assert.deepEqual(
        storage.getActiveConfig(BROWSER_CONTEXT, USER_CONTEXT)
          .fileDialogBehavior,
        {type: 'dismiss'},
      );

      const newMatchingContext = {
        id: 'new_matching_context',
        userContext: USER_CONTEXT,
        isTopLevelContext: () => true,
      } as unknown as BrowsingContextImpl;
      const otherUserContextTab = {
        id: 'other_user_context_tab',
        userContext: 'other user context',
        isTopLevelContext: () => true,
      } as unknown as BrowsingContextImpl;
      browsingContextStorage.addContext(newMatchingContext);
      browsingContextStorage.addContext(otherUserContextTab);

      const restoredContexts = rollback();

      assert.deepEqual(restoredContexts, [browsingContext, newMatchingContext]);
      assert.deepEqual(
        storage.getActiveConfig(BROWSER_CONTEXT, USER_CONTEXT)
          .fileDialogBehavior,
        {type: 'accept', paths: ['/tmp/a.txt']},
      );
      await storage.updateConfig({fileDialogBehavior: null});
      assert.isUndefined(
        storage.getActiveConfig(BROWSER_CONTEXT, USER_CONTEXT)
          .fileDialogBehavior,
      );
    });

    it('restores browsing context overrides', async () => {
      await storage.updateConfig({timezone: 'GMT+01:00'}, [BROWSER_CONTEXT]);

      const {rollback} = await storage.updateConfigWithRollback(
        {timezone: 'GMT+02:00'},
        [BROWSER_CONTEXT],
      );
      assert.strictEqual(
        storage.getActiveConfig(BROWSER_CONTEXT, USER_CONTEXT).timezone,
        'GMT+02:00',
      );

      const restoredContexts = rollback();

      assert.deepEqual(restoredContexts, [browsingContext]);
      assert.strictEqual(
        storage.getActiveConfig(BROWSER_CONTEXT, USER_CONTEXT).timezone,
        'GMT+01:00',
      );
    });
  });
});
