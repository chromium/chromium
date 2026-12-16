// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * @fileoverview Converts raw Mojom AST modules into intermediate TypeScript
 * model definitions.
 *
 * This stage parses raw Mojom types, structs, unions, and enums into
 * intermediate TypeScript models (`MojomModel`, `Interface`, `Enum`). It
 * handles:
 * - Parsing `@glic_*` comment annotations (e.g., `@glic_type`,
 * `@glic_optional`, `@glic_ignore`).
 * - Mapping Mojom C++ primitive and system types to client-facing TypeScript
 * types.
 * - Resolving custom enum value mappings and optional default annotations.
 */

import type {MojomEnum, MojomField, MojomModule, MojomStruct, MojomType, MojomUnion} from './mojom_types.js';
import {parseTsType} from './ts_types.js';
import type {Enum, Field, Interface, TsEnumValue, TsOnlyField} from './ts_types.js';

export const ENUM_MAPPINGS: Record<string, Record<string, string|null>> = {
  'WebClientMode': {'kUnknown': null},
  'SettingsPageField': {'kNone': null},
  'PerformActionsErrorReason':
      {'kMissingTaskId': null, 'kInvalidProto': 'INVALID_ACTION_PROTO'},
};

export interface TypeRule {
  // Helper name in conversion_helpers.ts, 'id' for passthrough, or '{}' for
  // empty structs. Omitted when the type is not convertible in that direction;
  // omitting `fromClient` marks a type ToClient-only so enclosing structs skip
  // `*FromClient` generation.
  toClient?: string;
  fromClient?: string;
  // Default JS expression when `@glic_optional` on a non-nullable Mojom field.
  defaultExpr?: string;
}

export interface TypeMapping extends TypeRule {
  tsType: string;
}

const NUM: TypeMapping = {
  tsType: 'number',
  toClient: 'id',
  fromClient: 'id',
  defaultExpr: '0',
};
const BIGINT: TypeMapping = {
  tsType: 'number',
  toClient: 'numberToClient',
  fromClient: 'bigIntFromClient',
  defaultExpr: '0n',
};
const STR: TypeMapping = {
  tsType: 'string',
  toClient: 'id',
  fromClient: 'id',
  defaultExpr: '\'\'',
};

// Single source of truth for mapping built-in Mojom primitives and qualified
// named types to Glic API TS types and runtime conversion rules.
// `url.mojom.Url` and `mojo_base.mojom.UnguessableToken` are typemapped to
// `string` in Mojo TS bindings, so they pass through via `STR`.
export const TYPE_MAPPINGS: Record<string, TypeMapping> = {
  'string': STR,
  'bool': {
    tsType: 'boolean',
    toClient: 'id',
    fromClient: 'id',
    defaultExpr: 'false',
  },
  'double': NUM,
  'float': NUM,
  'int8': NUM,
  'int16': NUM,
  'int32': NUM,
  'uint8': NUM,
  'uint16': NUM,
  'uint32': NUM,
  'int64': BIGINT,
  'uint64': BIGINT,
  'url.mojom.Url': STR,
  'url.mojom.Origin':
      {tsType: 'SerializedOrigin', toClient: 'originToClientOpaqueAsNull'},
  'mojo_base.mojom.UnguessableToken': STR,
  'SafeBrowsingVerdictResult': {tsType: 'SafeBrowsingVerdict'},
  'mojo_base.mojom.ByteString': {
    tsType: 'string',
    toClient: 'byteStringToClient',
    fromClient: 'byteStringFromClient',
    defaultExpr: '{data: []}',
  },
  'gfx.mojom.Rect': {tsType: 'Rect', toClient: 'id', fromClient: 'id'},
  'gfx.mojom.Point': {tsType: 'Point', toClient: 'id', fromClient: 'id'},
  'mojo_base.mojom.Time': {tsType: 'Date', toClient: 'timeToClient'},
  'mojo_base.mojom.Empty': {
    tsType: '{}',
    toClient: '{}',
    fromClient: '{}',
    defaultExpr: '{}',
  },
};

export const MOJOM_FILE_TO_NS: Record<string, string> = {
  'glic.mojom-webui.js': 'mojomGlic',
  'actor_webui.mojom-webui.js': 'mojomActor',
  'glic_enums.mojom-webui.js': 'mojomGlicEnums',
  'gemini_enterprise.mojom-webui.js': 'mojomGeminiEnterprise',
  'ai_page_content_metadata.mojom-webui.js': 'mojomPageMetadata',
};

export function getMojomNamespace(mojomFile: string): string {
  const ns = MOJOM_FILE_TO_NS[mojomFile];
  if (!ns) {
    throw new Error(`Unknown mojom file for namespace mapping: ${mojomFile}`);
  }
  return ns;
}

export const STRINGLIKE_ID_RE = /(tab|window)(_i|I)d$/;

export function snakeToCamelCase(s: string): string {
  return s.replace(
      /([^_])_+([a-z0-9])/gi, (_, c1, c2) => c1 + c2.toUpperCase());
}

export function getMojoImportFile(filename: string): string {
  if (!filename) {
    return '';
  }
  const parts = filename.split('/');
  const base = parts[parts.length - 1]!;
  return base.replace('.mojom', '.mojom-webui.js');
}

function isIgnoredComment(line: string): boolean {
  const isLintComment =
      new RegExp('.*([L]INT.IfChange|[L]INT.ThenChange)').test(line);
  return isLintComment ||
      /\/\/\s*\/\/(components|chrome|tools|ui)\/.*/.test(line) ||
      /\/\/\s*Next version:/.test(line) || line.startsWith('///');
}

function isCompleteTsFieldDecl(decl: string): boolean {
  if (!decl.endsWith(';')) {
    return false;
  }
  let depth = 0;
  let quote: string|null = null;
  for (let i = 0; i < decl.length; i++) {
    const ch = decl[i]!;
    if (quote !== null) {
      if (ch === '\\') {
        i++;
      } else if (ch === quote) {
        quote = null;
      }
      continue;
    }
    if (ch === '\'' || ch === '"' || ch === '`') {
      quote = ch;
    } else if (ch === '(' || ch === '{' || ch === '[') {
      depth++;
    } else if (ch === ')' || ch === '}' || ch === ']') {
      depth = Math.max(0, depth - 1);
    }
  }
  return quote === null && depth === 0;
}

function parseTsFields(
    structName: string, bodyComments: string[]): TsOnlyField[] {
  const result: TsOnlyField[] = [];
  let pendingComments: string[] = [];
  let activeDecl: string|null = null;
  let activeComments: string[] = [];

  const finishDecl = (decl: string, comments: string[]) => {
    if (!/^[A-Za-z_$][A-Za-z0-9_$]*\??\s*[:(]/.test(decl)) {
      throw new Error(`Invalid @glic_ts_field declaration in struct '${
          structName}': '${decl}'`);
    }
    result.push({
      declaration: decl,
      ...(comments.length > 0 ? {comments} : {}),
    });
  };

  for (const raw of bodyComments) {
    const line = raw.trim();
    if (activeDecl !== null) {
      if (!line.startsWith('//') || line.includes('@glic_ts_field')) {
        throw new Error(`Unterminated @glic_ts_field declaration in struct '${
            structName}' (missing ';'): '${activeDecl}'`);
      }
      const cont = line.replace(/^\/\/\s?/, '').trim();
      activeDecl = `${activeDecl} ${cont}`.trim();
      if (isCompleteTsFieldDecl(activeDecl)) {
        finishDecl(activeDecl, activeComments);
        activeDecl = null;
        activeComments = [];
      }
      continue;
    }

    if (!line) {
      pendingComments = [];
      continue;
    }

    if (isIgnoredComment(line)) {
      continue;
    }

    if (line.includes('@glic_ts_field')) {
      const m = line.match(/^\/\/\s*@glic_ts_field\s+(.+)$/);
      if (!m) {
        throw new Error(`Invalid @glic_ts_field annotation in struct '${
            structName}': '${line}'`);
      }
      const decl = m[1]!.trim();
      const comments = pendingComments;
      pendingComments = [];
      if (isCompleteTsFieldDecl(decl)) {
        finishDecl(decl, comments);
      } else {
        activeDecl = decl;
        activeComments = comments;
      }
      continue;
    }

    pendingComments.push(line);
  }

  if (activeDecl !== null) {
    throw new Error(`Unterminated @glic_ts_field declaration in struct '${
        structName}' (missing ';'): '${activeDecl}'`);
  }
  return result;
}

const TS_TYPE_IDENT_RE = /\b[A-Z][A-Za-z0-9_]*\b/g;

function collectTsFieldReferencedTypes(declaration: string, out: Set<string>) {
  const sep = declaration.search(/[:(]/);
  if (sep === -1) {
    return;
  }
  const typeText = declaration.slice(sep + 1).replace(/'[^']*'|"[^"]*"/g, '');
  for (const match of typeText.matchAll(TS_TYPE_IDENT_RE)) {
    out.add(match[0]);
  }
}

interface ParsedComments {
  cleanComments: string[];
  generateApi: boolean;
  isOptional: boolean;
  isIgnored: boolean;
  typeOverride: string|null;
}

function parseComments(rawComments: string[]): ParsedComments {
  let generateApi = false;
  let isOptional = false;
  let isIgnored = false;
  let typeOverride: string|null = null;
  const cleanComments: string[] = [];

  for (const comment of rawComments) {
    const line = comment.trim();

    if (line.includes('@generate glic_api')) {
      generateApi = true;
      cleanComments.length = 0;  // Trim comments above @generate glic_api
      continue;
    }

    const typeMatch = line.match(/@glic_type\s+(\S+)/);
    if (typeMatch && typeMatch[1]) {
      typeOverride = typeMatch[1];
      if (typeOverride.endsWith('?')) {
        typeOverride = typeOverride.slice(0, -1);
        isOptional = true;
      }
      continue;
    }

    if (line.includes('@glic_optional')) {
      isOptional = true;
      continue;
    }

    if (line.includes('@glic_ignore')) {
      isIgnored = true;
      continue;
    }

    if (line.includes('@glic_ts_field')) {
      throw new Error(
          '@glic_ts_field must be placed after the last Mojom field inside ' +
          `the struct/union body: '${line}'`);
    }

    // Ignore lint and version comments
    if (isIgnoredComment(line)) {
      continue;
    }

    cleanComments.push(line);
  }

  return {
    cleanComments,
    generateApi,
    isOptional,
    isIgnored,
    typeOverride,
  };
}

export class MojomModel {
  generatedNames = new Set<string>();
  generatedInterfaces = new Set<string>();
  generatedEnums = new Set<string>();
  referencedTypes = new Set<string>();
  emptyStructs = new Set<string>(['mojo_base.mojom.Empty']);
  enums: Enum[] = [];
  interfaces: Interface[] = [];

  modules: MojomModule[];
  constructor(modules: MojomModule[]) {
    this.modules = modules;
    for (const module of this.modules) {
      for (const s of module.structs) {
        if (s.fields.length === 0) {
          this.emptyStructs.add(s.name);
        }
      }
    }
    this.convertEnums();
    this.convertStructs();
    this.convertUnions();
  }

  private lookupName(name: string, remap: Record<string, string|null>): string {
    if (!(name in remap)) {
      return name;
    }
    const val = remap[name]!;
    return val === null ? name : val;
  }

  private convertEnums(remappings = ENUM_MAPPINGS) {
    for (const module of this.modules) {
      for (const e of module.enums) {
        const parsed = parseComments(e.comments);
        if (parsed.generateApi) {
          this.convertEnum(
              e, parsed.cleanComments, remappings[e.name] || {},
              module.filename);
        }
      }
    }
  }

  private convertEnum(
      enumNode: MojomEnum, cleanComments: string[],
      remap: Record<string, string|null>, filename = '') {
    const enumName = enumNode.name;
    this.generatedNames.add(enumName);
    this.generatedEnums.add(enumName);
    const localRemap = {...remap};
    const values: TsEnumValue[] = [];
    for (const v of enumNode.values) {
      if (v.name in localRemap && localRemap[v.name] === null) {
        delete localRemap[v.name];
        continue;
      }
      const valueName = this.lookupName(v.name, localRemap);
      if (v.name in localRemap) {
        delete localRemap[v.name];
      }
      const parsedVal = parseComments(v.comments);
      values.push(
          {name: valueName, value: v.value, comments: parsedVal.cleanComments});
    }
    if (Object.keys(localRemap).length > 0) {
      throw new Error(
          `Unused remap for ${enumName}: ${JSON.stringify(localRemap)}`);
    }
    const defaultEnumValue = enumNode.values.find(v => v.isDefault)?.name;
    this.enums.push({
      name: enumName,
      comments: cleanComments,
      values,
      mojomFile: getMojoImportFile(filename),
      ...(defaultEnumValue !== undefined ? {defaultValue: defaultEnumValue} :
                                           {}),
    });
  }

  private convertStructs(typeMappings = TYPE_MAPPINGS) {
    for (const module of this.modules) {
      for (const s of module.structs) {
        const parsed = parseComments(s.comments);
        if (parsed.generateApi) {
          this.convertStruct(
              s, parsed.cleanComments, typeMappings, module.filename);
        }
      }
    }
  }

  private convertStruct(
      structNode: MojomStruct, cleanComments: string[],
      typeMappings: Record<string, TypeMapping>, filename = '') {
    const structName = structNode.name;
    this.generatedNames.add(structName);
    this.generatedInterfaces.add(structName);
    const fields = this.convertFields(
        structName, 'struct', structNode.fields, typeMappings);
    const tsFields = parseTsFields(structName, structNode.bodyComments ?? []);
    for (const tf of tsFields) {
      collectTsFieldReferencedTypes(tf.declaration, this.referencedTypes);
    }
    this.interfaces.push({
      name: structName,
      comments: cleanComments,
      fields,
      ...(tsFields.length > 0 ? {tsFields} : {}),
      isUnion: false,
      mojomFile: getMojoImportFile(filename),
    });
  }

  private convertUnions(typeMappings = TYPE_MAPPINGS) {
    for (const module of this.modules) {
      for (const u of module.unions) {
        const parsed = parseComments(u.comments);
        if (parsed.generateApi) {
          this.convertUnion(
              u, parsed.cleanComments, typeMappings, module.filename);
        }
      }
    }
  }

  private convertUnion(
      unionNode: MojomUnion, cleanComments: string[],
      typeMappings: Record<string, TypeMapping>, filename = '') {
    const unionName = unionNode.name;
    this.generatedNames.add(unionName);
    this.generatedInterfaces.add(unionName);
    const fields = this.convertFields(
        unionName, 'union', unionNode.fields, typeMappings, true);
    const tsFields = parseTsFields(unionName, unionNode.bodyComments ?? []);
    for (const tf of tsFields) {
      collectTsFieldReferencedTypes(tf.declaration, this.referencedTypes);
    }
    this.interfaces.push({
      name: unionName,
      comments: cleanComments,
      fields,
      ...(tsFields.length > 0 ? {tsFields} : {}),
      isUnion: true,
      ...(unionNode.isExtensible ? {isExtensible: true} : {}),
      mojomFile: getMojoImportFile(filename),
    });
  }

  private maybeAddReferencedType(typeName: string): boolean {
    // Check if it is alphanumeric (equivalent to isalnum in Python).
    if (!/^[a-zA-Z0-9]+$/.test(typeName)) {
      return false;
    }
    if (!['string', 'boolean', 'number', 'any', 'void', 'Date'].includes(
            typeName)) {
      this.referencedTypes.add(typeName);
    }
    return true;
  }

  private mapMojomTypeToTs(
      mojomType: MojomType, typeMappings: Record<string, TypeMapping>): string
      |null {
    if (mojomType.kind === 'array') {
      const itemType =
          this.mapMojomTypeToTs(mojomType.elementType, typeMappings);
      return itemType ? `${itemType}[]` : null;
    }
    if (mojomType.kind === 'map') {
      const keyTs = this.mapMojomTypeToTs(
          {kind: 'primitive', name: mojomType.keyType}, typeMappings);
      const valTs = this.mapMojomTypeToTs(mojomType.valueType, typeMappings);
      if (keyTs && valTs) {
        return `Record<${keyTs}, ${valTs}>`;
      }
      return null;
    }
    if (mojomType.kind !== 'named' && mojomType.kind !== 'primitive') {
      return null;
    }

    const typeStr = mojomType.name;
    let mappedType = typeStr;
    if (typeStr in typeMappings) {
      mappedType = typeMappings[typeStr]!.tsType;
      if (mappedType === '{}') {
        return mappedType;
      }
    } else {
      const parts = typeStr.split('.');
      mappedType = parts[parts.length - 1]!;
    }

    return this.maybeAddReferencedType(mappedType) ? mappedType : null;
  }

  private mapMojomFieldTypeToTs(
      field: MojomField, typeMappings: Record<string, TypeMapping>): string
      |null {
    const mojomType = field.mojomType;
    const isInt32 =
        mojomType.kind === 'primitive' && mojomType.name === 'int32';
    if (isInt32 && STRINGLIKE_ID_RE.test(field.name)) {
      return 'string';
    }
    return this.mapMojomTypeToTs(mojomType, typeMappings);
  }

  private convertFields(
      containerName: string, containerType: string, fields: MojomField[],
      typeMappings: Record<string, TypeMapping>,
      forceOptional = false): Field[] {
    const convertedFields: Field[] = [];
    for (const field of fields) {
      const parsed = parseComments(field.comments);
      let tsType: string|null = null;
      let isOptional = parsed.isOptional;
      const isIgnored = parsed.isIgnored;

      if (parsed.typeOverride) {
        tsType = parsed.typeOverride;
        if (!isIgnored) {
          this.maybeAddReferencedType(tsType);
        }
      }

      if (!tsType) {
        if (isIgnored) {
          tsType = 'any';
        } else {
          tsType = this.mapMojomFieldTypeToTs(field, typeMappings);
        }
      }

      if (!tsType) {
        throw new Error(
            `Unsupported Mojo type '${
                JSON.stringify(field.mojomType)}' for field` +
            ` '${field.name}' in ${containerType} '${containerName}'`);
      }

      const fieldName = snakeToCamelCase(field.name);
      const isStringlikeId = field.mojomType.kind === 'primitive' &&
          field.mojomType.name === 'int32' && tsType === 'string' &&
          STRINGLIKE_ID_RE.test(field.name);
      isOptional = forceOptional || field.isNullable || isOptional;
      convertedFields.push({
        name: fieldName,
        comments: parsed.cleanComments,
        typeInfo: {
          type: parseTsType(tsType),
          mojomType: field.mojomType,
          isOptional: isOptional,
          isNullable: field.isNullable,
          ...(isStringlikeId ? {isStringlikeId: true} : {}),
        },
        mojomName: field.name,
        isIgnored: isIgnored,
        ...(field.defaultValue !== undefined ?
                {defaultValue: field.defaultValue} :
                {}),
        ...(field.isDefault ? {isDefault: true} : {}),
      });
    }
    return convertedFields;
  }
}
