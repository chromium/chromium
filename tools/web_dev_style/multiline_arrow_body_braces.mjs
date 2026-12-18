// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

export default {
  meta: {
    type: 'suggestion',
    docs: {
      description: 'Require curly braces for multiline arrow function bodies',
    },
    schema: [],
    messages: {
      requireBraces:
          'Use curly braces when the arrow function\'s body takes up multiple lines.',
    },
  },
  create(context) {
    return {
      ArrowFunctionExpression(node) {
        if (!node.expression ||
            node.body.type === 'TaggedTemplateExpression') {
          return;
        }
        if (node.body.loc.start.line !== node.body.loc.end.line) {
          context.report({
            node: node.body,
            messageId: 'requireBraces',
          });
        }
      },
    };
  },
};
