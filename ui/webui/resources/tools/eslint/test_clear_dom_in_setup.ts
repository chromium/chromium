// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {TSESTree} from '/third_party/node/node_modules/@typescript-eslint/utils/dist/index.js';
import {AST_NODE_TYPES as Node, ESLintUtils} from '/third_party/node/node_modules/@typescript-eslint/utils/dist/index.js';
import esquery from '/third_party/node/node_modules/esquery/dist/esquery.esm.min.js';

import {isIdentifier, isType} from './query_utils.js';

type Options = [];
type MessageIds =
    'missingClearInSetup'|'missingSetupWithClear'|'useReplaceChildren';

type FunctionBody = TSESTree.BlockStatement|TSESTree.Expression;

// Matches `document.body.replaceChildren(...)` (with or without arguments).
const DOC_BODY_REPLACE_CHILDREN_SELECTOR = 'CallExpression' +
    '[callee.computed=false][callee.property.name="replaceChildren"]' +
    '[callee.object.computed=false][callee.object.property.name="body"]' +
    '[callee.object.object.name="document"]';

// Matches `document.body.innerHTML = ...` (e.g. `getTrustedHTML` templates).
const DOC_BODY_INNER_HTML_SELECTOR = 'AssignmentExpression[operator="="]' +
    '[left.computed=false][left.property.name="innerHTML"]' +
    '[left.object.computed=false][left.object.property.name="body"]' +
    '[left.object.object.name="document"]';

const CLEAR_DOM_QUERY = esquery.parse(
    `${DOC_BODY_REPLACE_CHILDREN_SELECTOR}, ${DOC_BODY_INNER_HTML_SELECTOR}`);

const EMPTY_HTML_ASSIGNMENT_SELECTOR =
    `${DOC_BODY_INNER_HTML_SELECTOR}[right.computed=false]` +
    '[right.property.name="emptyHTML"]';

const TRUSTED_TYPES_EMPTY_HTML_REGEX =
    /^(?:(?:window|globalThis)\.)?trustedTypes!?\.emptyHTML$/;

function getCalleeNameFromExpr(expr: TSESTree.Expression): string|null {
  if (isIdentifier(expr)) {
    return expr.name;
  }
  if (isType(expr, Node.MemberExpression) && !expr.computed &&
      isIdentifier(expr.object) && isIdentifier(expr.property) &&
      (expr.property.name === 'skip' || expr.property.name === 'only')) {
    return expr.object.name;
  }
  if (isType(expr, Node.ConditionalExpression)) {
    const consequent = getCalleeNameFromExpr(expr.consequent);
    const alternate = getCalleeNameFromExpr(expr.alternate);
    return consequent && consequent === alternate ? consequent : null;
  }
  return null;
}

function getCalleeName(call: TSESTree.CallExpression): string|null {
  return getCalleeNameFromExpr(call.callee);
}

function getCallbackBody(
    call: TSESTree.CallExpression, argIndex: number): FunctionBody|null {
  const arg = call.arguments[argIndex];
  if (!arg) {
    return null;
  }
  if (isType(arg, Node.FunctionExpression) ||
      isType(arg, Node.ArrowFunctionExpression)) {
    return arg.body;
  }
  return null;
}

function bodyClearsDom(body: FunctionBody): boolean {
  if (!isType(body, Node.BlockStatement)) {
    return esquery.matches(body, CLEAR_DOM_QUERY);
  }
  return body.body.some(stmt => {
    return isType(stmt, Node.ExpressionStatement) &&
        esquery.matches(stmt.expression, CLEAR_DOM_QUERY);
  });
}

interface SuiteState {
  call: TSESTree.CallExpression;
  setupCalls: TSESTree.CallExpression[];
  clearsDom: boolean;
  hasDirectTest: boolean;
  hasNestedSuite: boolean;
}

export const testClearDomInSetup = ESLintUtils.RuleCreator.withoutDocs<
    Options, MessageIds>({
  meta: {
    type: 'problem',
    docs: {
      description:
          'Verify unit test suites clear document.body in setup() using ' +
          'document.body.replaceChildren() instead of trustedTypes.emptyHTML.',
    },
    messages: {
      missingClearInSetup:
          'Clear the DOM in setup() using document.body.replaceChildren() ' +
          'so state cannot leak between tests.',
      missingSetupWithClear: 'Add a setup() hook that clears the DOM using ' +
          'document.body.replaceChildren() so every test runs in a clean DOM.',
      useReplaceChildren:
          'Use document.body.replaceChildren() instead of assigning ' +
          'trustedTypes.emptyHTML to document.body.innerHTML.',
    },
    schema: [],
  },
  defaultOptions: [],
  create(context) {
    const suiteStack: SuiteState[] = [];

    return {
      [EMPTY_HTML_ASSIGNMENT_SELECTOR](node: TSESTree.AssignmentExpression) {
        const rhs = context.sourceCode.getText(node.right).replace(/\s+/g, '');
        if (TRUSTED_TYPES_EMPTY_HTML_REGEX.test(rhs)) {
          context.report({
            node,
            messageId: 'useReplaceChildren',
          });
        }
      },

      CallExpression(node: TSESTree.CallExpression) {
        const calleeName = getCalleeName(node);
        if (calleeName === 'test') {
          if (suiteStack.length > 0) {
            suiteStack[suiteStack.length - 1]!.hasDirectTest = true;
          }
          return;
        }

        if (calleeName !== 'suite') {
          return;
        }

        if (suiteStack.length > 0) {
          suiteStack[suiteStack.length - 1]!.hasNestedSuite = true;
        }

        const block = getCallbackBody(node, 1);
        if (!block || !isType(block, Node.BlockStatement)) {
          return;
        }

        const setupCalls: TSESTree.CallExpression[] = [];
        for (const stmt of block.body) {
          if (isType(stmt, Node.ExpressionStatement) &&
              isType(stmt.expression, Node.CallExpression) &&
              getCalleeName(stmt.expression) === 'setup') {
            setupCalls.push(stmt.expression);
          }
        }

        const clearsDom = setupCalls.some(call => {
          const body = getCallbackBody(call, 0);
          return body !== null && bodyClearsDom(body);
        });

        suiteStack.push({
          call: node,
          setupCalls,
          clearsDom,
          hasDirectTest: false,
          hasNestedSuite: false,
        });
      },

      'CallExpression:exit'(node: TSESTree.CallExpression) {
        if (suiteStack.length === 0 ||
            suiteStack[suiteStack.length - 1]!.call !== node) {
          return;
        }
        const state = suiteStack.pop()!;
        const parentClearsDom = suiteStack.some(s => s.clearsDom);
        if (parentClearsDom || state.clearsDom) {
          return;
        }

        // Allow an outer grouping suite with no direct test() calls when its
        // tests live in nested suites (which are checked individually).
        if (!state.hasDirectTest && state.hasNestedSuite) {
          return;
        }

        if (state.setupCalls.length > 0) {
          context.report({
            node: state.setupCalls[0]!,
            messageId: 'missingClearInSetup',
          });
        } else {
          context.report({
            node: state.call,
            messageId: 'missingSetupWithClear',
          });
        }
      },
    };
  },
});
