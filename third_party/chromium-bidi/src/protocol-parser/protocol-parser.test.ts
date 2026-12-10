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
import {z} from 'zod';

import {InvalidArgumentException} from '../protocol/protocol.js';

import {
  GoogBrowsingContext,
  GoogCdp,
  GoogSession,
  parseObject,
} from './protocol-parser.js';

describe('parseObject', () => {
  const schema = z.object({
    context: z.string(),
  });

  it('should default goog:params to an empty object when no goog: properties are provided', () => {
    const result = parseObject({context: 'ctx-1', unknownKey: 123}, schema);
    assert.deepEqual(result, {
      context: 'ctx-1',
      'goog:params': {},
    });
  });

  it('should move goog:-prefixed properties into goog:params with the prefix stripped', () => {
    const result = parseObject(
      {
        context: 'ctx-1',
        'goog:shrinkToPage': true,
        'goog:fromSurface': false,
        unknownKey: 123,
      },
      schema,
    );
    assert.deepEqual(result, {
      context: 'ctx-1',
      'goog:params': {
        shrinkToPage: true,
        fromSurface: false,
      },
    });
  });
});

describe('GoogCdp', () => {
  describe('parseSendCommandRequest', () => {
    it('should parse a CDP command', () => {
      const result: unknown = GoogCdp.parseSendCommandRequest({
        method: 'Page.navigate',
        params: {url: 'about:blank'},
        session: 'session-1',
      });
      assert.deepEqual(result, {
        method: 'Page.navigate',
        params: {url: 'about:blank'},
        session: 'session-1',
        'goog:params': {},
      });
    });

    it('should parse a CDP command without optional params and session', () => {
      const result: unknown = GoogCdp.parseSendCommandRequest({
        method: 'Page.enable',
      });
      assert.deepEqual(result, {
        method: 'Page.enable',
        'goog:params': {},
      });
    });

    it('should throw if the method is missing', () => {
      assert.throws(
        () => GoogCdp.parseSendCommandRequest({params: {}}),
        InvalidArgumentException,
      );
    });

    it('should throw if the method is not a string', () => {
      assert.throws(
        () => GoogCdp.parseSendCommandRequest({method: 123}),
        InvalidArgumentException,
      );
    });

    it('should throw if the params are not a record', () => {
      for (const params of [42, null, []]) {
        assert.throws(
          () =>
            GoogCdp.parseSendCommandRequest({method: 'Page.enable', params}),
          InvalidArgumentException,
        );
      }
    });

    it('should throw if the session is not a string', () => {
      assert.throws(
        () =>
          GoogCdp.parseSendCommandRequest({
            method: 'Page.enable',
            session: 123,
          }),
        InvalidArgumentException,
      );
    });
  });

  describe('parseGetSessionRequest', () => {
    it('should parse the context', () => {
      const result: unknown = GoogCdp.parseGetSessionRequest({
        context: 'context-1',
      });
      assert.deepEqual(result, {context: 'context-1', 'goog:params': {}});
    });

    it('should throw if the context is missing', () => {
      assert.throws(
        () => GoogCdp.parseGetSessionRequest({}),
        InvalidArgumentException,
      );
    });

    it('should throw if the context is not a string', () => {
      assert.throws(
        () => GoogCdp.parseGetSessionRequest({context: 123}),
        InvalidArgumentException,
      );
    });
  });

  describe('parseResolveRealmRequest', () => {
    it('should parse the realm', () => {
      const result: unknown = GoogCdp.parseResolveRealmRequest({
        realm: 'realm-1',
      });
      assert.deepEqual(result, {realm: 'realm-1', 'goog:params': {}});
    });

    it('should throw if the realm is missing', () => {
      assert.throws(
        () => GoogCdp.parseResolveRealmRequest({}),
        InvalidArgumentException,
      );
    });

    it('should throw if the realm is not a string', () => {
      assert.throws(
        () => GoogCdp.parseResolveRealmRequest({realm: 1}),
        InvalidArgumentException,
      );
    });
  });
});

describe('GoogBrowsingContext', () => {
  describe('parseGetAccessibilityTreeParams', () => {
    it('should parse the context', () => {
      const result: unknown =
        GoogBrowsingContext.parseGetAccessibilityTreeParams({
          context: 'context-1',
        });
      assert.deepEqual(result, {context: 'context-1', 'goog:params': {}});
    });

    it('should throw if the context is missing', () => {
      assert.throws(
        () => GoogBrowsingContext.parseGetAccessibilityTreeParams({}),
        InvalidArgumentException,
      );
    });

    it('should throw if the context is not a string', () => {
      assert.throws(
        () =>
          GoogBrowsingContext.parseGetAccessibilityTreeParams({context: 123}),
        InvalidArgumentException,
      );
    });
  });
});

describe('GoogSession', () => {
  describe('parseRequestAccessRequest', () => {
    it('should parse a batched request with navigable and non-navigable grants', () => {
      const params = {
        grants: [
          {
            commands: ['browsingContext.navigate'],
            events: ['browsingContext.navigationCommitted'],
            context: 'context-1',
          },
          {
            commands: ['browsingContext.getTree'],
            events: [],
            context: null,
          },
        ],
        reason: 'Fill in the checkout form.',
      };

      const result: unknown = GoogSession.parseRequestAccessRequest(params);
      // Both scopes, and an empty `events` list, round-trip unchanged.
      assert.deepEqual(result, {...params, 'goog:params': {}});
    });

    it('should parse a grant entry without context', () => {
      const params = {
        grants: [{commands: ['browsingContext.create'], events: []}],
      };

      const result: unknown = GoogSession.parseRequestAccessRequest(params);
      // `context` is optional; an absent one scopes the grant like `null`.
      assert.deepEqual(result, {...params, 'goog:params': {}});
    });

    it('should throw if a grant entry omits commands or events', () => {
      // Requested grants need both lists, even when one of them is empty.
      for (const grant of [{}, {commands: []}, {events: []}]) {
        assert.throws(
          () => GoogSession.parseRequestAccessRequest({grants: [grant]}),
          InvalidArgumentException,
        );
      }
    });

    it('should throw if grants is missing', () => {
      // `grants` is required in `RequestAccessParameters`.
      assert.throws(
        () => GoogSession.parseRequestAccessRequest({}),
        InvalidArgumentException,
      );
    });

    it('should throw if grants is an empty array', () => {
      // CDDL requires `[+ goog_session.AccessGrantRequest]`, so `[]` fails.
      assert.throws(
        () => GoogSession.parseRequestAccessRequest({grants: []}),
        InvalidArgumentException,
      );
    });

    it('should throw if commands or events are not string arrays', () => {
      // `commands` and `events` must be `[* text]`.
      for (const grant of [
        {commands: 'browsingContext.getTree', events: []},
        {commands: [123], events: []},
        {commands: [], events: 'log.entryAdded'},
        {commands: [], events: [123]},
      ]) {
        assert.throws(
          () => GoogSession.parseRequestAccessRequest({grants: [grant]}),
          InvalidArgumentException,
        );
      }
    });

    it('should throw if a grants element is not an object', () => {
      // Reject non-object entries in `grants` before ACL logic runs.
      assert.throws(
        () => GoogSession.parseRequestAccessRequest({grants: [null]}),
        InvalidArgumentException,
      );
    });

    it('should throw if context is neither a string nor null', () => {
      // `context` is one navigable ID or `null`, never a list.
      assert.throws(
        () =>
          GoogSession.parseRequestAccessRequest({
            grants: [
              {
                commands: ['browsingContext.getTree'],
                events: [],
                context: ['context-1'],
              },
            ],
          }),
        InvalidArgumentException,
      );
    });

    it('should throw if reason is not a string', () => {
      // Reject non-string `reason` at the protocol schema boundary.
      assert.throws(
        () =>
          GoogSession.parseRequestAccessRequest({
            grants: [{commands: ['browsingContext.getTree'], events: []}],
            reason: 1,
          }),
        InvalidArgumentException,
      );
    });
  });

  describe('parseRevokeAccessRequest', () => {
    it('should parse a list of grant IDs', () => {
      const params = {grants: ['grant-1']};

      const result: unknown = GoogSession.parseRevokeAccessRequest(params);
      // Valid grant list should round-trip with empty `goog:params`.
      assert.deepEqual(result, {...params, 'goog:params': {}});
    });

    it('should throw if grants is an empty array', () => {
      // CDDL requires `[+goog:session.GrantId]` so empty revoke lists fail parsing.
      assert.throws(
        () => GoogSession.parseRevokeAccessRequest({grants: []}),
        InvalidArgumentException,
      );
    });

    it('should throw if grants is missing', () => {
      // `grants` is required in `RevokeAccessParameters`.
      assert.throws(
        () => GoogSession.parseRevokeAccessRequest({}),
        InvalidArgumentException,
      );
    });

    it('should throw if grants contains a non-string', () => {
      // Reject non-string grant IDs at the protocol schema boundary.
      assert.throws(
        () => GoogSession.parseRevokeAccessRequest({grants: [123]}),
        InvalidArgumentException,
      );
    });
  });

  describe('parseSetAclRequest', () => {
    it('should parse an ACL with a reason', () => {
      const params = {
        acl: {
          default: {commands: ['browsingContext.getTree']},
          perNavigable: {
            'context-1': {commands: ['browsingContext.navigate']},
          },
        },
        reason: 'Fill in the checkout form.',
      };

      const result: unknown = GoogSession.parseSetAclRequest(params);
      assert.deepEqual(result, {...params, 'goog:params': {}});
    });

    it('should parse an empty ACL without a reason', () => {
      const result: unknown = GoogSession.parseSetAclRequest({acl: {}});
      assert.deepEqual(result, {acl: {}, 'goog:params': {}});
    });

    it('should throw if the ACL is missing', () => {
      assert.throws(
        () => GoogSession.parseSetAclRequest({}),
        InvalidArgumentException,
      );
    });

    it('should throw if the ACL is null', () => {
      assert.throws(
        () => GoogSession.parseSetAclRequest({acl: null}),
        InvalidArgumentException,
      );
    });

    it('should throw if the commands are not an array', () => {
      assert.throws(
        () =>
          GoogSession.parseSetAclRequest({
            acl: {default: {commands: 'browsingContext.getTree'}},
          }),
        InvalidArgumentException,
      );
    });

    it('should throw if the reason is not a string', () => {
      assert.throws(
        () => GoogSession.parseSetAclRequest({acl: {}, reason: 1}),
        InvalidArgumentException,
      );
    });
  });
});
