// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

import type {TSESLint, TSESTree} from '/third_party/node/node_modules/@typescript-eslint/utils/dist/index.js';
import {AST_NODE_TYPES as Node, ESLintUtils} from '/third_party/node/node_modules/@typescript-eslint/utils/dist/index.js';
import esquery from '/third_party/node/node_modules/esquery/dist/esquery.esm.min.js';
import ts from '/third_party/node/node_modules/typescript/lib/typescript.js';
import assert from 'node:assert';
import path from 'node:path';

// NOTE: Using `\u002F` instead of a forward slash, to workaround for
// https://github.com/eslint/eslint/issues/16555,
// https://eslint.org/docs/latest/extend/selectors#known-issues
// where forward slashes are not properly escaped in regular expressions
// appearing in AST selectors.
export const LIT_IMPORT_REGEX = '(' +
    ['(?:resources|third_party)', 'lit', 'v3_0', 'lit.rollup.js$'].join(
        '\\u002F') +
    '|' + ['resources', 'cr_elements', 'i18n_html.js$'].join('\\u002F') +
    '|^(?:\\.\\.?\\u002F)+i18n_html\\.js$)';

export const POLYMER_ELEMENT_EXTENDS_MIXIN_SELECTOR =
    'CallExpression[callee.name=/Mixin(Polymer)?$/][arguments.0.name="PolymerElement"]';

export const PROPERTIES_METHOD_PROPERTY_SELECTOR =
    'ClassBody > MethodDefinition[key.name="properties"] > FunctionExpression > BlockStatement > ReturnStatement > ObjectExpression > Property';

export const HTML_COMMENT_REGEX = /<!--[\s\S]*?-->/g;

const OPEN_TAG_START_REGEX = /^<([a-zA-Z][a-zA-Z0-9-]*)/;
const ID_ATTRIBUTE_REGEX = /\bid="([^\s"]+)"/;

export interface OpenTagInfo {
  tagName: string;
  // Value of the tag's static `id="..."` attribute, if present.
  tagId: string;
  // Whether the scan offset is currently inside a double-quoted attribute
  // value.
  inQuote: boolean;
}

// Returns info about the unclosed HTML opening tag containing `offset` in
// `raw` (a single template quasi with HTML comments already stripped), or null
// if `offset` is outside any opening tag (e.g. in text content or a closing
// tag).
//
// `prevOpenTag` carries state from the end of the previous quasi so that
// opening tags spanning `${...}` interpolations retain their `tagName`,
// `tagId`, and `inQuote` state.
export function getOpenTagAtOffset(
    raw: string, offset: number, prevOpenTag: OpenTagInfo|null): OpenTagInfo|
    null {
  let tagName = prevOpenTag ? prevOpenTag.tagName : '';
  let inheritedTagId = prevOpenTag ? prevOpenTag.tagId : '';
  let inQuote = prevOpenTag ? prevOpenTag.inQuote : false;
  let tagStartIndex = prevOpenTag ? 0 : -1;

  // Walk up to `offset`, toggling `inQuote` on `"` and resetting when an
  // unquoted `>` closes the current opening tag.
  for (let i = 0; i < offset; i++) {
    const ch = raw[i]!;
    if (tagName !== '') {
      if (ch === '"') {
        inQuote = !inQuote;
      } else if (!inQuote && ch === '>') {
        tagName = '';
        inheritedTagId = '';
        tagStartIndex = -1;
      }
    } else if (ch === '<') {
      const match = OPEN_TAG_START_REGEX.exec(raw.slice(i));
      if (match) {
        tagName = match[1]!;
        inQuote = false;
        tagStartIndex = i;
        i += match[0].length - 1;
      }
    }
  }

  if (tagName === '') {
    return null;
  }

  // Scan forward to the closing `>` of this opening tag so `id="..."` is found
  // even when it appears after `offset` in the same quasi.
  let scanInQuote = inQuote;
  let tagEndIndex = raw.length;
  for (let i = offset; i < raw.length; i++) {
    const ch = raw[i]!;
    if (ch === '"') {
      scanInQuote = !scanInQuote;
    } else if (!scanInQuote && ch === '>') {
      tagEndIndex = i;
      break;
    }
  }

  const fullTagChunk = raw.slice(tagStartIndex, tagEndIndex);
  const idMatch = ID_ATTRIBUTE_REGEX.exec(fullTagChunk);
  return {
    tagName,
    tagId: idMatch ? idMatch[1]! : inheritedTagId,
    inQuote,
  };
}

export const THIS_MEMBER_EXPRESSION_QUERY = esquery.parse(
    'MemberExpression[object.type="ThisExpression"], ' +
    'MemberExpression[object.type="Identifier"][object.name="this"]');

export function matchesTypeInHierarchy(
    type: ts.Type, checker: ts.TypeChecker, predicate: (t: ts.Type) => boolean,
    visited: Set<ts.Type> = new Set()): boolean {
  const nonNullableType = checker.getNonNullableType(type);
  if (visited.has(nonNullableType)) {
    return false;
  }
  visited.add(nonNullableType);

  if (predicate(nonNullableType)) {
    return true;
  }

  if ((nonNullableType.flags &
       (ts.TypeFlags.Any | ts.TypeFlags.Unknown | ts.TypeFlags.Never)) !== 0) {
    return false;
  }

  if ((nonNullableType.flags & ts.TypeFlags.TypeParameter) !== 0) {
    const constraint = checker.getBaseConstraintOfType(nonNullableType);
    return !!constraint &&
        matchesTypeInHierarchy(constraint, checker, predicate, visited);
  }

  if ((nonNullableType.flags & ts.TypeFlags.Union) !== 0) {
    const union = nonNullableType as ts.UnionType;
    return union.types.length > 0 &&
        union.types.every(
            (t: ts.Type) =>
                matchesTypeInHierarchy(t, checker, predicate, visited));
  }

  if ((nonNullableType.flags & ts.TypeFlags.Intersection) !== 0) {
    const intersection = nonNullableType as ts.IntersectionType;
    return intersection.types.some(
        (t: ts.Type) => matchesTypeInHierarchy(t, checker, predicate, visited));
  }

  if ((nonNullableType.flags & ts.TypeFlags.Object) !== 0 &&
      ((nonNullableType as ts.ObjectType).objectFlags &
       ts.ObjectFlags.ClassOrInterface) !== 0) {
    const baseTypes = checker.getBaseTypes(nonNullableType as ts.InterfaceType);
    return baseTypes.some(
        (baseType: ts.BaseType) =>
            matchesTypeInHierarchy(baseType, checker, predicate, visited));
  }

  return false;
}

export function isCrLitElementType(
    type: ts.Type, checker: ts.TypeChecker): boolean {
  return matchesTypeInHierarchy(
      type, checker, t => t.symbol?.name === 'CrLitElement');
}

export function isCrLitElementSubclass(
    node: TSESTree.ClassDeclaration,
    context: TSESLint.RuleContext<string, readonly unknown[]>): boolean {
  assert.ok(isType(node, Node.ClassDeclaration));

  if (!node.superClass || node.id?.name === 'CrLitElement') {
    return false;
  }

  const services = ESLintUtils.getParserServices(context);
  const checker = services.program.getTypeChecker();
  const tsNode = services.esTreeNodeToTSNodeMap.get(node);
  assert.ok(tsNode);
  const type = checker.getTypeAtLocation(tsNode);
  return isCrLitElementType(type, checker);
}

function hasTypeParameter(type: ts.Type): boolean {
  if ((type.flags & ts.TypeFlags.TypeParameter) !== 0) {
    return true;
  }
  if ((type.flags & ts.TypeFlags.Intersection) !== 0) {
    return (type as ts.IntersectionType).types.some(hasTypeParameter);
  }
  return false;
}

export function isMixinClass(
    node: TSESTree.ClassDeclaration,
    context: TSESLint.RuleContext<string, readonly unknown[]>): boolean {
  assert.ok(isType(node, Node.ClassDeclaration));

  if (!node.superClass) {
    return false;
  }

  const services = ESLintUtils.getParserServices(context);
  const checker = services.program.getTypeChecker();
  const superClassTsNode = services.esTreeNodeToTSNodeMap.get(node.superClass);
  assert.ok(superClassTsNode);
  const superClassType = checker.getTypeAtLocation(superClassTsNode);
  return hasTypeParameter(superClassType);
}

export function isPolymerElementSubclass(
    node: TSESTree.ClassDeclaration, programNode: TSESTree.Program): boolean {
  assert.ok(isType(node, Node.ClassDeclaration));

  if (!node.superClass) {
    return false;
  }

  if (isType(node.superClass, Node.Identifier)) {
    if (node.superClass.name === 'PolymerElement') {
      // Case1: 'MyElement extends PolymerElement {...}'
      return true;
    }

    // Case2:
    // const MyElementBase = SomeMixin(PolymerElement);
    // MyElement extends MyElementBase {...}'
    const baseClassSelector = esquery.parse(
        `Program > VariableDeclaration > VariableDeclarator[id.name="${
            node.superClass.name}"] ${POLYMER_ELEMENT_EXTENDS_MIXIN_SELECTOR}`);
    const matchingNodes = esquery.match(programNode, baseClassSelector);
    return matchingNodes.length > 0;
  }

  if (isType(node.superClass, Node.CallExpression)) {
    // Case3: 'MyElement extends
    // SomeMixin(SomeOtherMixin(PolymerElement)) {...}'
    const selector = esquery.parse(POLYMER_ELEMENT_EXTENDS_MIXIN_SELECTOR);
    const matchingNodes = esquery.match(node.superClass, selector);
    return matchingNodes.length > 0;
  }

  return false;
}

export function isIdentifier(node: TSESTree.Node) {
  return isType(node, Node.Identifier);
}

export function isLiteral(node: TSESTree.Node) {
  return isType(node, Node.Literal);
}

export function isType<T extends Node>(
    node: TSESTree.Node, type: T): node is Extract<TSESTree.Node, {type: T}> {
  return node.type === type;
}

export function camelCaseToDashCase(string: string): string {
  return string.replace(/([a-z0-9])([A-Z])/g, '$1-$2').toLowerCase();
}

export function dashCaseToCamelCase(string: string): string {
  return string.replace(/-([a-z])/g, group => group[1]!.toUpperCase());
}

interface ClassImportInfo {
  // The type of the "this" parameter in the getHtml() method.
  type: string;
  // The name of the file the class type is imported from.
  fileName: string;
}

// Extracts information about the imported element class from a Lit element
// template file.
export function extractClassImport(
    node: TSESTree.FunctionDeclarationWithName,
    programNode: TSESTree.Program): ClassImportInfo {
  assert.ok(
      isType(node, Node.FunctionDeclaration) && node.id.name === 'getHtml');
  const paramSelector = esquery.parse('Identifier[name="this"]');
  const matchingNodes =
      esquery.match(node, paramSelector) as TSESTree.Identifier[];
  if (matchingNodes.length === 0) {
    // Case where there is no "this" parameter for the getHtml() method
    return {
      type: '',
      fileName: '',
    };
  }

  const typeReference = matchingNodes[0]!.typeAnnotation!.typeAnnotation as
      TSESTree.TSTypeReference;
  const type = (typeReference.typeName as TSESTree.Identifier).name;

  // Find the URL of the import that imports the class.
  const importNodeQuery = esquery.parse('ImportDeclaration');
  const importNodes = esquery.match(programNode, importNodeQuery) as
      TSESTree.ImportDeclaration[];

  const classImportNode = importNodes.find(importNode => {
    return importNode.specifiers.some(specifier => {
      return specifier.local.name === type;
    });
  });
  assert.ok(!!classImportNode);

  return {
    type: type,
    fileName: path.basename(classImportNode.source.value).replace('.js', '.ts'),
  };
}

function isObjectType(type: ts.Type, typeStr: string): boolean {
  if ((type.flags &
       (ts.TypeFlags.Object | ts.TypeFlags.Intersection |
        ts.TypeFlags.TypeParameter)) !== 0) {
    return true;
  }
  return typeStr.startsWith('Record<') || typeStr.startsWith('{') ||
      typeStr === 'object';
}

export function getLitPropertyType(
    type: ts.Type, checker: ts.TypeChecker): string|null {
  const nonNullableType = checker.getNonNullableType(type);
  const nonNullableTypeStr = checker.typeToString(nonNullableType);
  if (nonNullableTypeStr === 'TrustedHTML') {
    return 'String';
  }

  if (checker.isTypeAssignableTo(nonNullableType, checker.getBooleanType())) {
    return 'Boolean';
  }

  if (checker.isTypeAssignableTo(nonNullableType, checker.getStringType())) {
    return 'String';
  }

  if (checker.isTypeAssignableTo(nonNullableType, checker.getNumberType())) {
    return 'Number';
  }

  if (checker.isArrayType(nonNullableType)) {
    return 'Array';
  }

  if (isObjectType(type, nonNullableTypeStr)) {
    return 'Object';
  }

  if ((type.flags & ts.TypeFlags.Union) !== 0) {
    const union = type as ts.UnionType;
    if (union.types.every((t: ts.Type) => checker.isArrayType(t))) {
      return 'Array';
    }
    if (union.types.some(
            (t: ts.Type) => isObjectType(t, checker.typeToString(t)))) {
      return 'Object';
    }
  }

  return null;
}

export function getSourceFiles(
    context: TSESLint.RuleContext<string, readonly unknown[]>):
    ts.SourceFile[] {
  const services = ESLintUtils.getParserServices(context);
  const compilerOptions = services.program.getCompilerOptions();
  return services.program.getSourceFiles().filter(
      f => f.fileName.startsWith(compilerOptions.rootDir + '/'));
}

export function parseSourceFile(
    file: ts.SourceFile,
    context: TSESLint.RuleContext<string, readonly unknown[]>):
    TSESTree.Program {
  const parser = context.languageOptions.parser as TSESLint.Parser.ParserModule;
  const parserOptions = context.languageOptions.parserOptions;
  assert.ok(parser && 'parse' in parser);
  return parser.parse(file.text, {
    ...parserOptions,
    filePath: file.fileName,
  }) as TSESTree.Program;
}

export function extractPropertiesFromClass(
    file: ts.SourceFile, className: string,
    context: TSESLint.RuleContext<string, readonly unknown[]>) {
  const ast = parseSourceFile(file, context);

  // Handle case where `className` points to a TSTypeAliasDeclaration in the
  // same file. For example className='FooBarElement' and the code is as follows
  //
  // export class SettingsFooBarElement extends CrLitElement {}
  // export type FooBarElement = SettingsFooBarElement;
  //
  // This pattern is temporarily used when migrating Polymer to Lit to minimize
  // the diff during the migration.
  const typeAliasQuery = esquery.parse(`TSTypeAliasDeclaration[id.name="${
      className}"] > TSTypeReference > Identifier`);
  const typeAliasMatches =
      esquery.match(ast, typeAliasQuery) as TSESTree.Identifier[];
  if (typeAliasMatches.length > 0) {
    className = typeAliasMatches[0]!.name;
  }

  // Match on class name suffix as well because some UIs use aliasing.
  const propertiesQuery = esquery.parse(`ClassDeclaration[id.name=/${
      className}/] > ${PROPERTIES_METHOD_PROPERTY_SELECTOR}`);
  return esquery.match(ast, propertiesQuery);
}

export function extractTemplateFromFile(
    templateFile: ts.SourceFile,
    context: TSESLint.RuleContext<string, readonly unknown[]>):
    TSESTree.BlockStatement|null {
  return extractTemplatesFromFile(templateFile, context)[0] || null;
}

export function extractTemplatesFromFile(
    templateFile: ts.SourceFile,
    context: TSESLint.RuleContext<string, readonly unknown[]>,
    sourceFiles: ts.SourceFile[] = [],
    visited: Set<ts.SourceFile> = new Set()): TSESTree.BlockStatement[] {
  if (visited.has(templateFile)) {
    return [];
  }
  visited.add(templateFile);

  const templateAst = parseSourceFile(templateFile, context);
  const blocks: TSESTree.BlockStatement[] = [];
  if (sourceFiles.length > 0) {
    const services = ESLintUtils.getParserServices(context);
    const checker = services.program.getTypeChecker();
    for (const statement of templateFile.statements) {
      if (!ts.isImportDeclaration(statement) || !statement.importClause ||
          statement.importClause.isTypeOnly ||
          !ts.isStringLiteral(statement.moduleSpecifier) ||
          !statement.moduleSpecifier.text.endsWith('.html.js')) {
        continue;
      }
      const {name, namedBindings} = statement.importClause;
      const hasValueSpecifier = !!name ||
          (!!namedBindings &&
           (ts.isNamespaceImport(namedBindings) ||
            namedBindings.elements.some(e => !e.isTypeOnly)));
      if (!hasValueSpecifier) {
        continue;
      }
      const symbol = checker.getSymbolAtLocation(statement.moduleSpecifier);
      const subTemplateFile = symbol?.valueDeclaration;
      if (subTemplateFile && ts.isSourceFile(subTemplateFile) &&
          sourceFiles.includes(subTemplateFile)) {
        blocks.push(...extractTemplatesFromFile(
            subTemplateFile, context, sourceFiles, visited));
      }
    }
  }
  for (const statement of templateAst.body) {
    const decl = isType(statement, Node.ExportNamedDeclaration) ?
        statement.declaration :
        statement;
    if (decl && isType(decl, Node.FunctionDeclaration) &&
        decl.id?.name === 'getHtml') {
      blocks.push(decl.body);
    }
  }
  return blocks;
}
