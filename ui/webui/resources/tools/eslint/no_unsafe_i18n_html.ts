// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import {AST_NODE_TYPES as Node, ESLintUtils} from '/third_party/node/node_modules/@typescript-eslint/utils/dist/index.js';
import type {TSESTree} from '/third_party/node/node_modules/@typescript-eslint/utils/dist/index.js';
import assert from 'node:assert';

import {getOpenTagAtOffset, HTML_COMMENT_REGEX, isIdentifier, LIT_IMPORT_REGEX} from './query_utils.js';
import type {OpenTagInfo} from './query_utils.js';

type Options = [];
type MessageIds = 'missingI18nHtmlImport'|'missingMarkersI18nRaw'|
    'unnecessaryHtmlTemplateMarkers'|'unquotedI18nPlaceholder'|
    'unsafeI18nPlaceholder'|'unsupportedI18nRaw';

const HTML_TEMPLATE_START_MARKER = '<!--_html_template_start_-->';
const HTML_TEMPLATE_END_MARKER = '<!--_html_template_end_-->';
const I18N_PLACEHOLDER_REGEX = /\$i18n\{[^}]*\}/g;
// Matches an opening or closing tag prefix immediately before `$i18n{...}`
// (e.g. `<$i18n{...}>`, `</$i18n{...}>`, or `<h$i18n{...}>`).
const I18N_TAG_NAME_PREFIX_REGEX = /<\/?[a-zA-Z0-9-]*$/;
// Uses `(?:\s[^>]*)?>` instead of `\b` so custom elements like `<style-foo>`
// or `<script-bar>` are not treated as raw-text `<style>`/`<script>` elements.
const RAW_TEXT_ELEMENT_REGEX =
    /<(style|script)(?:\s[^>]*)?>([\s\S]*?)<\/\1\s*>/gi;
// Extracts the attribute or Lit binding name (including `.prop`, `?bool`, or
// `@event` prefixes) immediately preceding an unclosed double-quoted value.
const ATTR_NAME_BEFORE_QUOTE_REGEX = /([a-zA-Z0-9_:@.?-]+)\s*=\s*"[^"]*$/;
const EVENT_HANDLER_ATTR_REGEX = /^on[a-z]+$/;
// Attributes and Lit property bindings where HTML-escaping `$i18n{}` does not
// prevent CSS, HTML, or script injection.
const DANGEROUS_ATTRS = new Set(
    ['style', 'srcdoc', '.style', '.srcdoc', '.innerhtml', '.outerhtml']);

function isDangerousI18nAttribute(tagName: string, attrName: string): boolean {
  const attr = attrName.toLowerCase();
  return DANGEROUS_ATTRS.has(attr) || EVENT_HANDLER_ATTR_REGEX.test(attr) ||
      (tagName.toLowerCase() === 'script' &&
       (attr === 'src' || attr === '.src'));
}

function getOutermostHtmlTemplate(node: TSESTree.TaggedTemplateExpression):
    TSESTree.TaggedTemplateExpression {
  let outermost = node;
  let current: TSESTree.Node|undefined = node.parent;
  while (current) {
    if (current.type === Node.TaggedTemplateExpression &&
        isIdentifier(current.tag) && current.tag.name === 'html') {
      outermost = current;
    }
    current = current.parent;
  }
  return outermost;
}

function hasHtmlTemplateMarkers(node: TSESTree.TaggedTemplateExpression):
    boolean {
  const quasis = node.quasi.quasis;
  return quasis.some(q => q.value.raw.includes(HTML_TEMPLATE_START_MARKER)) &&
      quasis.some(q => q.value.raw.includes(HTML_TEMPLATE_END_MARKER));
}

export const noUnsafeI18nHtml = ESLintUtils.RuleCreator.withoutDocs<
    Options, MessageIds>({
  meta: {
    type: 'problem',
    docs: {
      description:
          'Disallows $i18n{} placeholders in unsafe HTML contexts within Lit templates',
    },
    messages: {
      missingI18nHtmlImport:
          'Found $i18n{} placeholder in a Lit template without ' +
          '<!--_html_template_start_--> / <!--_html_template_end_--> ' +
          'markers. Import `html` from \'//resources/cr_elements/' +
          'i18n_html.js\' instead.',
      missingMarkersI18nRaw:
          'Found $i18nRaw{} placeholder in a Lit template without ' +
          '<!--_html_template_start_--> / <!--_html_template_end_--> ' +
          'markers. Use .innerHTML="${this.i18nAdvanced(...)}" instead.',
      unnecessaryHtmlTemplateMarkers:
          'Unnecessary <!--_html_template_start_--> / ' +
          '<!--_html_template_end_--> markers found when using i18n_html.js. ' +
          'Remove these markers to avoid double i18n replacement by C++.',
      unquotedI18nPlaceholder:
          'Unquoted i18n placeholder \'{{placeholder}}\' inside <{{tagName}}> tag. Wrap attribute values in double quotes (e.g. attr="{{placeholder}}").',
      unsafeI18nPlaceholder:
          'Unsafe i18n placeholder \'{{placeholder}}\' in {{context}}. Use a Lit binding or static markup instead.',
      unsupportedI18nRaw:
          '$i18nRaw{} is not supported when using i18n_html.js. Use ' +
          '.innerHTML="${this.i18nAdvanced(...)}" instead.',
    },
    schema: [],
  },
  defaultOptions: [],
  create(context) {
    assert.ok(context.filename.endsWith('.html.ts'));

    function reportUnsafe(
        reportNode: TSESTree.Node, placeholder: string, ctx: string) {
      context.report({
        node: reportNode,
        messageId: 'unsafeI18nPlaceholder',
        data: {placeholder, context: ctx},
      });
    }

    // Track whether the file imports Lit's or i18n_html's `html` tag (skips
    // non-Lit files such as Polymer `html_to_wrapper` templates; aliased `html`
    // imports are disallowed by `lit-element-template-structure`).
    let htmlTagImportType: 'lit_html'|'i18n_html'|null = null;
    const reportedMissingMarkers = new Set<TSESTree.TaggedTemplateExpression>();

    return {
      [`ImportDeclaration[source.value=/${LIT_IMPORT_REGEX}/]` +
          '[importKind=value] > ImportSpecifier[importKind!="type"]' +
          '[imported.name="html"]'](node: TSESTree.ImportSpecifier) {
        const source = (node.parent as TSESTree.ImportDeclaration).source.value;
        htmlTagImportType =
            source.endsWith('/i18n_html.js') ? 'i18n_html' : 'lit_html';
      },
      TaggedTemplateExpression(node: TSESTree.TaggedTemplateExpression) {
        if (htmlTagImportType === null || !isIdentifier(node.tag) ||
            node.tag.name !== 'html') {
          return;
        }

        if (htmlTagImportType === 'i18n_html' && node.quasi.quasis.some(q => {
              return q.value.raw.includes(HTML_TEMPLATE_START_MARKER) ||
                  q.value.raw.includes(HTML_TEMPLATE_END_MARKER);
            })) {
          context.report({
            node: node.quasi,
            messageId: 'unnecessaryHtmlTemplateMarkers',
          });
        }

        if (!node.quasi.quasis.some(q => {
              return q.value.raw.includes('$i18n{') ||
                  q.value.raw.includes('$i18nRaw{');
            })) {
          return;
        }

        // Strip HTML comments once per quasi, then join with a non-tag sentinel
        // so `<style>`/`<script>` bodies spanning `${...}` expressions are
        // still matched as a single block.
        const rawQuasis = node.quasi.quasis.map(
            q => q.value.raw.replace(HTML_COMMENT_REGEX, ''));
        const fullHtml = rawQuasis.join('__LIT_EXPR__');
        const hasI18n = fullHtml.includes('$i18n{');
        const hasI18nRaw = fullHtml.includes('$i18nRaw{');
        if (!hasI18n && !hasI18nRaw) {
          return;
        }

        if (htmlTagImportType === 'i18n_html' && hasI18nRaw) {
          context.report({
            node: node.quasi,
            messageId: 'unsupportedI18nRaw',
          });
        }

        if (htmlTagImportType === 'lit_html') {
          const outermost = getOutermostHtmlTemplate(node);
          if (!hasHtmlTemplateMarkers(outermost)) {
            if (hasI18n && !reportedMissingMarkers.has(outermost)) {
              reportedMissingMarkers.add(outermost);
              context.report({
                node: outermost.quasi,
                messageId: 'missingI18nHtmlImport',
              });
            }
            if (hasI18nRaw) {
              context.report({
                node: node.quasi,
                messageId: 'missingMarkersI18nRaw',
              });
            }
          }
        }

        if (!hasI18n) {
          return;
        }

        // 1. Disallow `$i18n{}` inside `<style>` / `<script>` raw-text bodies,
        // where HTML entity escaping does not apply.
        for (const m of fullHtml.matchAll(RAW_TEXT_ELEMENT_REGEX)) {
          const ctx = `<${m[1]!.toLowerCase()}> element`;
          for (const p of m[2]!.matchAll(I18N_PLACEHOLDER_REGEX)) {
            reportUnsafe(node.quasi, p[0], ctx);
          }
        }

        // `currentOpenTag` and `priorHtml` carry tag/attribute context across
        // `${...}` expression boundaries within the template.
        let currentOpenTag: OpenTagInfo|null = null;
        let priorHtml = '';
        for (let i = 0; i < node.quasi.quasis.length; i++) {
          const quasi = node.quasi.quasis[i]!;
          const raw = rawQuasis[i]!;
          for (const m of raw.matchAll(I18N_PLACEHOLDER_REGEX)) {
            const openTag = getOpenTagAtOffset(raw, m.index, currentOpenTag);
            const prefix = raw.slice(0, m.index);
            // 2. Disallow `$i18n{}` in tag names (e.g. `<$i18n{...}>` or
            // `<h$i18n{...}>`). Guard with `!openTag?.inQuote` so a literal `<`
            // inside a quoted attribute (e.g. `title="<$i18n{...}>"`) is not
            // mistaken for a tag name.
            if (!openTag?.inQuote && I18N_TAG_NAME_PREFIX_REGEX.test(prefix)) {
              reportUnsafe(quasi, m[0], 'tag name');
              continue;
            }
            if (!openTag) {
              // Outside any opening tag (text content, closing tags, or
              // raw-text `<style>`/`<script>` bodies already checked above).
              continue;
            }
            // 3. Inside an opening tag outside double quotes: unquoted
            // attribute values and attribute names allow injection even when
            // HTML-escaped, and single-quoted values are rejected because
            // `getOpenTagAtOffset()` only tracks double quotes.
            if (!openTag.inQuote) {
              context.report({
                node: quasi,
                messageId: 'unquotedI18nPlaceholder',
                data: {placeholder: m[0], tagName: openTag.tagName},
              });
              continue;
            }
            // 4. Inside a double-quoted attribute value: check `priorHtml +
            // prefix` so `$i18n{}` after `${...}` inside a dangerous attribute
            // (e.g. `style="${...} $i18n{...}"`) is still caught.
            const attrMatch =
                ATTR_NAME_BEFORE_QUOTE_REGEX.exec(priorHtml + prefix);
            if (attrMatch &&
                isDangerousI18nAttribute(openTag.tagName, attrMatch[1]!)) {
              reportUnsafe(
                  quasi, m[0],
                  `attribute '${attrMatch[1]!}' on <${openTag.tagName}>`);
            }
          }
          currentOpenTag = getOpenTagAtOffset(raw, raw.length, currentOpenTag);
          priorHtml = currentOpenTag ? priorHtml + raw + '__LIT_EXPR__' : '';
        }
      },
    };
  },
});
