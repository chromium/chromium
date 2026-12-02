// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {TSESLint, TSESTree} from '/third_party/node/node_modules/@typescript-eslint/utils/dist/index.js';
import {AST_NODE_TYPES as Node, ESLintUtils} from '/third_party/node/node_modules/@typescript-eslint/utils/dist/index.js';
import ts from '/third_party/node/node_modules/typescript/lib/typescript.js';
import assert from 'node:assert';

import {isIdentifier, isType} from './query_utils.js';

function isNarrowableBase(node: TSESTree.Expression): boolean {
  if (isType(node, Node.Identifier) || isType(node, Node.ThisExpression)) {
    return true;
  }
  if (isType(node, Node.TSNonNullExpression)) {
    return isNarrowableBase(node.expression);
  }
  if (isType(node, Node.MemberExpression) && !node.computed && !node.optional) {
    return isNarrowableBase(node.object);
  }
  return false;
}

// Returns whether `node` is a simple reference expression (e.g. `foo`,
// `this.foo`, `a.b.c`, `this.a!.b`) that TypeScript can narrow to `never`
// inside the `default` clause of a `switch` statement.
function isNarrowableDiscriminant(node: TSESTree.Expression): boolean {
  if (isType(node, Node.Identifier)) {
    return true;
  }
  if (isType(node, Node.MemberExpression) && !node.computed && !node.optional) {
    return isNarrowableBase(node.object);
  }
  return false;
}

// Note: Unions of enum literals (such as enum-tagged discriminated unions,
// whose `UnionType` lacks `ts.TypeFlags.EnumLiteral`) are not currently
// covered.
function isEnumType(type: ts.Type, checker: ts.TypeChecker): boolean {
  const nonNullableType = checker.getNonNullableType(type);
  if ((nonNullableType.flags &
       (ts.TypeFlags.Any | ts.TypeFlags.Unknown | ts.TypeFlags.Never)) !== 0) {
    return false;
  }
  return (nonNullableType.flags & ts.TypeFlags.EnumLiteral) !== 0;
}

function unwrapStatements(statements: TSESTree.Statement[]):
    TSESTree.Statement[] {
  if (statements.length === 1 && isType(statements[0]!, Node.BlockStatement)) {
    return statements[0]!.body;
  }
  return statements;
}

function extractCallExpression(stmt: TSESTree.Statement):
    TSESTree.CallExpression|null {
  if (isType(stmt, Node.ExpressionStatement) &&
      isType(stmt.expression, Node.CallExpression)) {
    return stmt.expression;
  }
  if (isType(stmt, Node.ReturnStatement) && stmt.argument &&
      isType(stmt.argument, Node.CallExpression)) {
    return stmt.argument;
  }
  return null;
}

function stripNonNull(node: TSESTree.Expression): TSESTree.Expression {
  while (isType(node, Node.TSNonNullExpression)) {
    node = node.expression;
  }
  return node;
}

function normalizeExprText(
    node: TSESTree.Expression, sourceCode: TSESLint.SourceCode): string {
  return sourceCode.getText(stripNonNull(node)).replace(/\s+/g, '');
}

function isMatchingDiscriminantArg(
    arg: TSESTree.CallExpressionArgument, discriminant: TSESTree.Expression,
    sourceCode: TSESLint.SourceCode): boolean {
  if (isType(arg, Node.SpreadElement) || isType(arg, Node.TSAsExpression) ||
      isType(arg, Node.TSTypeAssertion)) {
    return false;
  }
  const argText = normalizeExprText(arg, sourceCode);
  let current: TSESTree.Expression = discriminant;
  while (true) {
    if (argText === normalizeExprText(current, sourceCode)) {
      return true;
    }
    const unwrapped = stripNonNull(current);
    if (isType(unwrapped, Node.MemberExpression)) {
      current = unwrapped.object;
    } else {
      break;
    }
  }
  return false;
}

function hasValidAssertNotReachedCase(
    defaultCase: TSESTree.SwitchCase, discriminant: TSESTree.Expression,
    sourceCode: TSESLint.SourceCode): boolean {
  const statements = unwrapStatements(defaultCase.consequent);
  return statements.some(stmt => {
    const call = extractCallExpression(stmt);
    return call !== null && isIdentifier(call.callee) &&
        call.callee.name === 'assertNotReachedCase' &&
        call.arguments.length >= 1 &&
        isMatchingDiscriminantArg(call.arguments[0]!, discriminant, sourceCode);
  });
}

type Options = [];
type MessageIds = 'useAssertNotReachedCase';

export const useAssertNotReachedCase = ESLintUtils.RuleCreator.withoutDocs<
    Options, MessageIds>({
  meta: {
    type: 'problem',
    docs: {
      description:
          'Requires switch statements on enum types to call assertNotReachedCase() in the default clause.',
    },
    messages: {
      useAssertNotReachedCase:
          'Switch statements on enum types must call assertNotReachedCase({{discriminant}}) in the \'default\' clause.',
    },
    schema: [],
  },
  defaultOptions: [],
  create(context) {
    return {
      SwitchStatement(node: TSESTree.SwitchStatement) {
        // Leave missing or non-last `default` clauses to the presubmit
        // `default-case` and `default-case-last` rules to avoid overlapping
        // checks.
        const defaultCase = node.cases.at(-1);
        if (!defaultCase || defaultCase.test !== null) {
          return;
        }

        if (!isNarrowableDiscriminant(node.discriminant)) {
          return;
        }

        const services = ESLintUtils.getParserServices(context);
        const checker = services.program.getTypeChecker();
        const tsDiscriminant =
            services.esTreeNodeToTSNodeMap.get(node.discriminant);
        assert.ok(tsDiscriminant);

        const type = checker.getTypeAtLocation(tsDiscriminant);
        if (!isEnumType(type, checker)) {
          return;
        }

        if (!hasValidAssertNotReachedCase(
                defaultCase, node.discriminant, context.sourceCode)) {
          context.report({
            node: defaultCase,
            messageId: 'useAssertNotReachedCase',
            data: {
              discriminant: context.sourceCode.getText(node.discriminant),
            },
          });
        }
      },
    };
  },
});
