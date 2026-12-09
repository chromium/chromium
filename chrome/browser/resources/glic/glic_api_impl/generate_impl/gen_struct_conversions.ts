// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/**
 * Generates tree-shakeable top-level Mojo <-> Glic API struct and union
 * conversion functions from mojom_ast.json.
 */

import * as fs from 'fs';
import * as process from 'process';
import {pathToFileURL} from 'url';

import {CodeWriter} from './code_writer.js';
import {getMojomNamespace, MojomModel, TYPE_MAPPINGS} from './converter.js';
import type {TypeRule} from './converter.js';
import type {MojomAst, MojomDefaultValue, MojomMap, MojomType} from './mojom_types.js';
import {TsArrayType, TsNamedType} from './ts_types.js';
import type {Enum, Field, Interface, TsType} from './ts_types.js';

type Dir = 'toClient'|'fromClient';

// Conversion rules for fields that don't come directly from `TYPE_MAPPINGS`:
// - `@glic_type` overrides on raw byte arrays / ProtoWrapper / BigBuffer.
// - `int32` tab/window IDs tagged with `isStringlikeId` in `converter.ts`.
// - Any 0-field Mojom struct (normalized to a fresh `{}`).
// Built-in primitive and named-type rules live in `TYPE_MAPPINGS` in
// `converter.ts`.
const ID_RULE: TypeRule = {
  toClient: 'idToClient',
  fromClient: 'idFromClient',
  defaultExpr: '0',
};
const EMPTY_RULE: TypeRule = {
  toClient: '{}',
  fromClient: '{}',
  defaultExpr: '{}',
};
const OVERRIDE_RULES: Record<string, TypeRule> = {
  'array<uint8>:ArrayBuffer': {
    toClient: 'byteArrayToClient',
    fromClient: 'byteArrayFromClient',
    defaultExpr: '[]',
  },
  'array<uint8>:ReadableStream<Uint8Array>': {toClient: 'byteStreamToClient'},
  'mojo_base.mojom.ProtoWrapper:ReadableStream<Uint8Array>': {
    toClient: 'protoWrapperToClient',
  },
  'url.mojom.Origin:LegacyOrigin': {toClient: 'originToClient'},
  // BigBuffer conversion is fallible (returns null on invalid buffer), so keep
  // it unconvertible in both directions (omitted into `*ToClientBase`).
  'mojo_base.mojom.BigBuffer': {},
};

// Temporary errata for structs that cannot use a plain generated converter yet.
// Each entry forces emitting a `*Base` helper omitting the listed camelCase
// fields (or suppresses generation if all fields are omitted), and cascades
// `*Base` to outer structs referencing it so callers cannot bypass the wrapper.
// Every entry is validated against the parsed Mojom AST at generation time and
// should be removed once its follow-up lands.
export type ConversionErrata = Record<Dir, Record<string, string[]>>;

export const CONVERSION_ERRATA: ConversionErrata = {
  toClient: {
    // --- TS-only fields augmented via `declare module` in `glic_api.ts` ---
    // Remove these once TS-only fields are declared in mojom via
    // `@glic_ts_field`.

    // `tabDataToClient()` attaches lazy `favicon` getter respecting
    // `omitFaviconInTabData` (cascades `*Base` to `PinCandidate` and
    // `TabContextResult`).
    'TabData': [],
    // `panelOpeningDataToClient()` attaches deprecated `conversationId`
    // (remove via `@glic_ts_field`) and gates `autoSend` on
    // `!!promptSuggestion` (remove by moving the check to `host.cc`).
    'PanelOpeningData': ['autoSend'],
    // `skills_client.ts` attaches client-side `isContextual` per notification
    // (cascades `*Base` to `Skill`).
    'SkillPreview': [],
    // `glic_api_client.ts` attaches lazy `avatarIcon` getter.
    'UserProfileInfo': [],
    // `actor_client.ts` attaches lazy `getIcon` / `getAccountPicture` getters
    // (cascades `*Base` to `SelectCredentialDialogRequest`).
    'Credential': [],
    // `actor_client.ts` attaches `onDialogClosed` callback.
    'SelectCredentialDialogRequest': [],
    // `actor_client.ts` attaches lazy `getIcon` getter (cascades `*Base` to
    // `FormFillingRequest` and `SelectAutofillSuggestionsDialogRequest`).
    'AutofillSuggestion': [],
    // `actor_client.ts` attaches `onDialogClosed`, `onFormPresented`,
    // `onFormPreviewChanged`, and `onFormConfirmed` callbacks.
    'SelectAutofillSuggestionsDialogRequest': [],
    // `actor_client.ts` attaches `onDialogClosed` callback.
    'GmailOtpOptInRequest': [],
    // `actor_client.ts` attaches `onDialogClosed` callback.
    'GmailOtpConfirmationRequest': [],

    // --- Custom per-field conversion behavior ---

    // Normalizes `''` to `undefined` (`|| undefined`); `parts` is already
    // omitted because `AdditionalContextPart` is not generated. Remove by
    // omitting empty `name` and `frameUrl` in `glic_share_image_handler.cc`
    // and `glic_drag_and_drop_util.cc`.
    'AdditionalContext': ['name', 'frameUrl'],
    // Normalizes `''` to `undefined` (`|| undefined`); suppressing avoids a
    // duplicate export with `conversions.ts` (cascades `*Base` to
    // `InvokeOptions`). Remove by omitting empty `additional_content` in
    // `GlicInvokeHandler::CreateMojoOptions()`.
    'ZssConfig': ['additionalContent'],
    // Normalizes `''` to `undefined` (`|| undefined`), alongside wrapped
    // `context` and `zssConfig`. Remove by omitting empty `skill_id` in
    // `GlicInvokeHandler::CreateMojoOptions()`.
    'InvokeOptions': ['skillId'],
  },
  fromClient: {
    // Maps `clientData: ''` to `null` instead of `{data: []}`
    // (`byteStringFromClient`). Remove once empty-string `clientData` handling
    // is aligned with `byteStringFromClient`.
    'ConversationInfo': ['clientData'],
    // Validates `url` with `URL.canParse()` and maps invalid URLs to `''` so
    // Mojo `GURL` deserialization doesn't close the pipe. Remove by changing
    // `SendTabToSelfRequest.url` to `string?` in `glic.mojom` and validating
    // with `GURL` in C++.
    'SendTabToSelfRequest': ['url'],
    // `screenshot_compression_quality` has no `= kMedium` default in
    // `glic.mojom`, and the hand-written helper treats `0` as falsy and maps
    // `undefined` to a non-null struct. Remove by adding the mojom default,
    // making `TabContextOptions.screenshot_collection_options` nullable, and
    // preserving `0`-valued enums.
    'ScreenshotCollectionOptions':
        ['screenshotCompressionQuality', 'screenshotImageFormat'],
    // Applies JS byte-limit defaults, clamps `pdfSizeLimit`, and infers
    // `viewportScreenshot` when `screenshotCollectionOptions` is set (cascades
    // `*Base` to `CaptureRegionParams`). Remove by adding explicit defaults
    // and nullable `screenshot_collection_options?` in `glic.mojom`, inferring
    // screenshot capture and guarding `pdf_size_limit > 0` in
    // `glic_page_context_fetcher.cc`, and clamping `pdfSizeLimit` at call
    // sites.
    'TabContextOptions':
        ['innerTextBytesLimit', 'pdfSizeLimit', 'viewportScreenshot'],
    // Accepts `undefined` and returns `{accountId: ''}` instead of `null`;
    // omitting its only field suppresses duplicate export with
    // `conversions.ts`. Remove by defaulting in `showDrivePicker()`.
    'DrivePickerOptions': ['accountId'],
    // `actor_client.ts` overwrites `taskId` with trusted browser
    // `request.taskId` (and sets `@glic_ignore` `errorReason: null`). Remove
    // once C++ ignores renderer-supplied `task_id` (already `*Base` via
    // `error_reason`).
    'SelectCredentialDialogResponse': ['taskId'],
    // `experimental_triggering_client.ts` gates `metadata` behind
    // `enableStructuredYieldMetadata`. Remove the redundant TS-side gate (C++
    // already checks `features::kGlicStructuredYieldMetadata`).
    'ExperimentalTriggeringUpdate': ['metadata'],
    // Defaults `featureMode` to `UNSPECIFIED` and maps `actuationTabId: ''` to
    // `null` instead of `0`. Remove by dropping the redundant `featureMode`
    // default (`actor_task.cc` uses `value_or(kUnspecified)`) and normalizing
    // empty `actuationTabId` in `createTask()`.
    'TaskOptions': ['featureMode', 'actuationTabId'],
    // `highlight` has no `= true` default in `glic.mojom`, and `url` maps `''`
    // to `null` because C++ checks `params.url.has_value()`. Remove by adding
    // `highlight = true` in `glic.mojom` and checking `!params.url->is_empty()`
    // in `glic_annotation_manager.cc`.
    'ScrollToParams': ['highlight', 'url'],
    // `scriptToolRejectionsFromClient()` validates/normalizes `documentId` via
    // `normalizeUnguessableToken()` (invalid/all-zero tokens throw or close the
    // pipe), checks `reason` range, and filters empty `toolNames`/`documents`;
    // suppressing avoids exporting unguarded drop-in converters. Remove once
    // callers validate before conversion.
    'ScriptToolRejectionDocument': ['tabId', 'documentId', 'toolNames'],
    'ScriptToolRejection': ['reason', 'documents'],
  },
};

const DIR_CFG = {
  toClient: {
    suffix: 'ToClient',
    inNull: 'null',
    outNull: 'undefined',
    enumHelper: 'enumToClient',
  },
  fromClient: {
    suffix: 'FromClient',
    inNull: 'undefined',
    outNull: 'null',
    enumHelper: 'enumFromClient',
  },
} as const;

interface Plan {
  iface: Interface;
  isBase: boolean;
  fields: Field[];
  omitted: string[];
  unionDefault?: Field;
}

const lowerFirst = (s: string) => s ? s[0]!.toLowerCase() + s.slice(1) : s;
const shortName = (s: string) => s.slice(s.lastIndexOf('.') + 1);

function arrayElemTs(ts: TsType): TsType|null {
  return ts instanceof TsArrayType ? ts.elementType : null;
}

function mapValTs(t: MojomMap, ts: TsType): TsType|null {
  return t.keyType === 'string' && ts instanceof TsNamedType &&
          ts.name === 'Record' && ts.typeParams.length === 2 &&
          ts.typeParams[0]!.toString() === 'string' ?
      ts.typeParams[1]! :
      null;
}

export class Generator {
  private enums = new Map<string, Enum>();
  private ifaces = new Map<string, Interface>();
  private plans: Record<Dir, Map<string, Plan>> = {
    toClient: new Map(),
    fromClient: new Map(),
  };

  private emitting = false;
  private helpers = new Set<string>();
  private enumHelpers = new Set<string>();
  private typeFiles = new Set<string>();
  private valueFiles = new Set<string>();
  private needsOpt = false;

  constructor(
      private model: MojomModel,
      private errata: ConversionErrata = CONVERSION_ERRATA) {
    model.enums.forEach(e => this.enums.set(e.name, e));
    model.interfaces.forEach(i => this.ifaces.set(i.name, i));
    this.validateErrata();
    this.computePlans();
  }

  private validateErrata() {
    for (const dir of ['toClient', 'fromClient'] as const) {
      for (const [ifaceName, fields] of Object.entries(this.errata[dir])) {
        const iface = this.ifaces.get(ifaceName);
        if (!iface) {
          throw new Error(
              `CONVERSION_ERRATA.${
                  dir} references unknown @generate glic_api ` +
              `type '${ifaceName}'`);
        }
        const fieldNames = new Set(iface.fields.map(f => f.name));
        for (const fieldName of fields) {
          if (!fieldNames.has(fieldName)) {
            throw new Error(
                `CONVERSION_ERRATA.${dir}['${ifaceName}'] references unknown ` +
                `field '${fieldName}'`);
          }
        }
      }
    }
  }

  private use(set: Set<string>, name: string): string {
    if (this.emitting) {
      set.add(name);
    }
    return name;
  }

  private ruleFor(t: MojomType, ts: TsType, isStringlikeId = false): TypeRule
      |null {
    const tsStr = ts.toString();
    if (t.kind === 'primitive') {
      if (isStringlikeId) {
        return ID_RULE;
      }
      const mapping = TYPE_MAPPINGS[t.name];
      // Return null if `@glic_type` changed a primitive to a different TS type
      // (e.g. a non-ID int32 overridden to `string`).
      return mapping && mapping.tsType === tsStr ? mapping : null;
    }
    if (t.kind === 'array' && t.elementType.kind === 'primitive' &&
        t.elementType.name === 'uint8') {
      return OVERRIDE_RULES[`array<uint8>:${tsStr}`] ?? null;
    }
    if (t.kind === 'named') {
      const override =
          OVERRIDE_RULES[`${t.name}:${tsStr}`] ?? OVERRIDE_RULES[t.name];
      if (override) {
        return override;
      }
      if (this.model.emptyStructs.has(t.name) ||
          this.model.emptyStructs.has(shortName(t.name))) {
        return EMPTY_RULE;
      }
      const mapping = TYPE_MAPPINGS[t.name];
      return mapping && mapping.tsType === tsStr ? mapping : null;
    }
    return null;
  }

  private isIdentity(
      dir: Dir, t: MojomType, ts: TsType, isStringlikeId = false): boolean {
    const rule = this.ruleFor(t, ts, isStringlikeId);
    if (rule) {
      return rule[dir] === 'id';
    }
    if (t.kind === 'array') {
      const elem = arrayElemTs(ts);
      return elem !== null && this.isIdentity(dir, t.elementType, elem);
    }
    if (t.kind === 'map') {
      const val = mapValTs(t, ts);
      return val !== null && this.isIdentity(dir, t.valueType, val);
    }
    if (t.kind !== 'named') {
      return false;
    }
    const name = shortName(t.name);
    const nested = this.ifaces.get(name);
    const plan = this.plans[dir].get(name);
    return Boolean(
        nested && !nested.isUnion && plan && !plan.isBase &&
        nested.fields.length > 0 &&
        nested.fields.every(
            f => !f.isIgnored && !f.typeInfo.isNullable &&
                !(dir === 'fromClient' && f.typeInfo.isOptional) &&
                this.isIdentity(
                    dir, f.typeInfo.mojomType, f.typeInfo.type,
                    f.typeInfo.isStringlikeId)));
  }

  private hasToClientOnlyField(
      t: MojomType, ts: TsType, isStringlikeId = false,
      visited = new Set<string>()): boolean {
    const rule = this.ruleFor(t, ts, isStringlikeId);
    if (rule) {
      return !rule.fromClient;
    }
    if (t.kind === 'array') {
      const elem = arrayElemTs(ts);
      return elem !== null &&
          this.hasToClientOnlyField(t.elementType, elem, false, visited);
    }
    if (t.kind === 'map') {
      const val = ts instanceof TsNamedType && ts.name === 'Record' &&
              ts.typeParams.length === 2 ?
          ts.typeParams[1]! :
          null;
      return val !== null &&
          this.hasToClientOnlyField(t.valueType, val, false, visited);
    }
    if (t.kind !== 'named') {
      return false;
    }
    const name = shortName(t.name);
    if (visited.has(name)) {
      return false;
    }
    visited.add(name);
    const nested = this.ifaces.get(name);
    return Boolean(nested?.fields.some(
        f => !f.isIgnored &&
            this.hasToClientOnlyField(
                f.typeInfo.mojomType, f.typeInfo.type,
                f.typeInfo.isStringlikeId, visited)));
  }

  private defaultExpr(
      t: MojomType, ts: TsType, isStringlikeId = false,
      dv?: MojomDefaultValue): string|null {
    const rule = this.ruleFor(t, ts, isStringlikeId);
    if (rule) {
      if (dv !== undefined) {
        if (dv.kind !== 'literal' || t.kind !== 'primitive' || isStringlikeId) {
          return null;
        }
        if (t.name === 'int64' || t.name === 'uint64') {
          const lit = dv.value.replace(/^\+/, '');
          return /^-?(?:0|[1-9]\d*|0[xX][0-9a-fA-F]+)$/.test(lit) ? `${lit}n` :
                                                                    null;
        }
        if (t.name === 'string') {
          return /^"[^"\\\r\n]*"$/.test(dv.value) ? dv.value : null;
        }
        if (t.name === 'bool') {
          return dv.value === 'true' || dv.value === 'false' ? dv.value : null;
        }
        return dv.value;
      }
      return rule.defaultExpr ?? null;
    }
    if (t.kind === 'array') {
      return '[]';
    }
    if (t.kind === 'map') {
      return '{}';
    }
    if (t.kind !== 'named') {
      return null;
    }
    const e = this.enums.get(shortName(t.name));
    const enumKey =
        dv?.kind === 'identifier' ? shortName(dv.value) : e?.defaultValue;
    if (!e || !enumKey) {
      return null;
    }
    this.use(this.valueFiles, e.mojomFile);
    return `${getMojomNamespace(e.mojomFile)}.${e.name}.${enumKey}`;
  }

  private optExpr(dir: Dir, access: string): string {
    if (dir === 'toClient') {
      if (this.emitting) {
        this.needsOpt = true;
      }
      return `opt(${access})`;
    }
    return `${access} ?? null`;
  }

  private expr(dir: Dir, access: string, t: MojomType, ts: TsType, opts: {
    nullable?: boolean,
    optional?: boolean,
    isStringlikeId?: boolean,
    dv?: MojomDefaultValue,
  } = {}): string|null {
    const cfg = DIR_CFG[dir];
    const nullable = Boolean(opts.nullable);
    const needsDef =
        dir === 'fromClient' && Boolean(opts.optional) && !nullable;
    const def =
        needsDef ? this.defaultExpr(t, ts, opts.isStringlikeId, opts.dv) : null;
    if (needsDef && def === null) {
      return null;
    }
    const wrapNullOrDef = (e: string, emptyVal: string) => nullable ?
        `${access} ? ${e} : ${cfg.outNull}` :
        needsDef ? `${access} ? ${e} : ${emptyVal}` :
                   e;

    const rule = this.ruleFor(t, ts, opts.isStringlikeId);
    if (rule) {
      const op = rule[dir];
      if (!op) {
        return null;
      }
      if (op === '{}') {
        return nullable ? `${access} ? {} : ${cfg.outNull}` : '{}';
      }
      if (op === 'id') {
        return nullable ? this.optExpr(dir, access) :
            needsDef    ? `${access} ?? ${def}` :
                          access;
      }
      const call = `${this.use(this.helpers, op)}(${access})`;
      return needsDef ? `${call} ?? ${def}` : call;
    }
    if (t.kind === 'array') {
      const elem = arrayElemTs(ts);
      if (!elem) {
        return null;
      }
      if (this.isIdentity(dir, t.elementType, elem)) {
        return nullable ? this.optExpr(dir, access) :
            needsDef    ? `${access} ?? []` :
                          access;
      }
      const eExpr = this.expr(dir, 'x', t.elementType, elem);
      if (!eExpr) {
        return null;
      }
      if (nullable && dir === 'toClient') {
        return `${access}?.map(x => ${eExpr})`;
      }
      return wrapNullOrDef(`${access}.map(x => ${eExpr})`, '[]');
    }
    if (t.kind === 'map') {
      const val = mapValTs(t, ts);
      if (!val) {
        return null;
      }
      if (this.isIdentity(dir, t.valueType, val)) {
        return nullable ? this.optExpr(dir, access) :
            needsDef    ? `${access} ?? {}` :
                          access;
      }
      const vExpr = this.expr(dir, 'v', t.valueType, val);
      if (!vExpr) {
        return null;
      }
      const m = `Object.fromEntries(Object.entries(${
          access}).map(([k, v]) => [k, ${vExpr}]))`;
      return wrapNullOrDef(m, '{}');
    }
    if (t.kind !== 'named') {
      return null;
    }

    const name = shortName(t.name);
    if (this.enums.has(name)) {
      const call = `${this.use(this.enumHelpers, cfg.enumHelper)}(${access})`;
      return needsDef ? `${call} ?? ${def}` : call;
    }
    if (this.isIdentity(dir, t, ts)) {
      return nullable ? this.optExpr(dir, access) : access;
    }
    const plan = this.plans[dir].get(name);
    if (!plan || plan.isBase ||
        (dir === 'fromClient' && plan.iface.isUnion && !plan.unionDefault &&
         !nullable)) {
      return null;
    }
    return `${lowerFirst(name)}${cfg.suffix}(${access})`;
  }

  private fieldExpr(dir: Dir, iface: Interface, f: Field): string|null {
    return this.expr(
        dir, `v.${f.name}`, f.typeInfo.mojomType, f.typeInfo.type, {
          nullable: f.typeInfo.isNullable,
          optional: !iface.isUnion && f.typeInfo.isOptional,
          isStringlikeId: f.typeInfo.isStringlikeId,
          dv: f.defaultValue,
        });
  }

  private planInterface(dir: Dir, iface: Interface, partial: boolean): Plan
      |null {
    if (iface.isUnion &&
        (partial || iface.fields.some(f => f.typeInfo.isNullable))) {
      return null;
    }
    if (dir === 'fromClient' &&
        iface.fields.some(
            f => !f.isIgnored &&
                this.hasToClientOnlyField(
                    f.typeInfo.mojomType, f.typeInfo.type,
                    f.typeInfo.isStringlikeId))) {
      return null;
    }
    const manualOmit = new Set(this.errata[dir][iface.name] ?? []);
    const isErrata = iface.name in this.errata[dir];
    const candidates = dir === 'toClient' ?
        iface.fields.filter(f => !f.isIgnored) :
        iface.fields;

    if (!partial) {
      if (isErrata ||
          (dir === 'fromClient' && iface.fields.some(f => f.isIgnored)) ||
          !candidates.every(f => this.fieldExpr(dir, iface, f) !== null)) {
        return null;
      }
      const defField =
          iface.isUnion ? iface.fields.find(f => f.isDefault) : undefined;
      const unionDefault = defField &&
              (dir === 'toClient' ?
                   iface.isExtensible &&
                       this.ruleFor(
                           defField.typeInfo.mojomType,
                           defField.typeInfo.type) === EMPTY_RULE :
                   this.defaultExpr(
                       defField.typeInfo.mojomType, defField.typeInfo.type,
                       defField.typeInfo.isStringlikeId,
                       defField.defaultValue) !== null) ?
          defField :
          undefined;
      return {
        iface,
        isBase: false,
        fields: candidates,
        omitted: [],
        ...(unionDefault ? {unionDefault} : {}),
      };
    }

    const fields: Field[] = [];
    const omitted: string[] = [];
    for (const f of candidates) {
      if (f.isIgnored || manualOmit.has(f.name) ||
          this.fieldExpr(dir, iface, f) === null) {
        omitted.push(f.name);
      } else {
        fields.push(f);
      }
    }
    if (candidates.length > 0 && fields.length === 0) {
      return null;
    }
    return {iface, isBase: true, fields, omitted};
  }

  private computePlans() {
    for (let changed = true; changed;) {
      changed = false;
      for (const dir of ['toClient', 'fromClient'] as const) {
        for (const iface of this.model.interfaces) {
          if (!this.plans[dir].has(iface.name)) {
            const p = this.planInterface(dir, iface, false);
            if (p) {
              this.plans[dir].set(iface.name, p);
              changed = true;
            }
          }
        }
      }
    }
    for (const dir of ['toClient', 'fromClient'] as const) {
      for (const iface of this.model.interfaces) {
        if (!this.plans[dir].has(iface.name)) {
          const p = this.planInterface(dir, iface, true);
          if (p) {
            this.plans[dir].set(iface.name, p);
          }
        }
      }
    }
  }

  private emit(dir: Dir, w: CodeWriter, plan: Plan) {
    const cfg = DIR_CFG[dir];
    const {iface, isBase, fields, omitted, unionDefault} = plan;
    this.typeFiles.add(iface.mojomFile);
    const mojomType = `${getMojomNamespace(iface.mojomFile)}.${iface.name}`;
    const apiType = `glicApi.${iface.name}`;
    const inType = dir === 'toClient' ? mojomType : apiType;
    const fnName =
        `${lowerFirst(iface.name)}${cfg.suffix}${isBase ? 'Base' : ''}`;

    if (iface.isUnion) {
      const outType = dir === 'toClient' ? apiType : mojomType;
      const alwaysNonNull = dir === 'toClient' || Boolean(unionDefault);
      if (alwaysNonNull) {
        w.writeLine(`export function ${fnName}(v: ${inType}): ${outType};`);
        w.writeLine(`export function ${fnName}(v: ${inType}|${cfg.inNull}): ${
            outType}|${cfg.outNull};`);
      }
      w.writeLine(`export function ${fnName}(v: ${inType}|${cfg.inNull}): ${
          outType}|${cfg.outNull} {`);
      w.writeLine(`if (!v) return ${cfg.outNull};`);
      for (const f of fields) {
        const e = this.fieldExpr(dir, iface, f)!;
        w.writeLine(`if (v.${f.name} != null) return {${f.name}: ${e}};`);
      }
      if (unionDefault) {
        const def = dir === 'toClient' ?
            '{}' :
            this.defaultExpr(
                unionDefault.typeInfo.mojomType, unionDefault.typeInfo.type,
                unionDefault.typeInfo.isStringlikeId,
                unionDefault.defaultValue);
        w.writeLine(`return {${unionDefault.name}: ${def}};`);
      } else if (dir === 'toClient') {
        w.writeLine(`throw new Error('Unknown ${iface.name} variant');`);
      } else {
        w.writeLine('return null;');
      }
      w.writeLine('}');
      w.writeLine();
      return;
    }

    let outType = dir === 'toClient' ? apiType : mojomType;
    if (dir === 'toClient' && fields.length > 0 && plan.isBase) {
      outType = `Pick<${apiType}, ${fields.map(f => `'${f.name}'`).join('|')}>`;
    } else if (dir === 'fromClient' && omitted.length > 0) {
      outType = `Omit<${mojomType}, ${omitted.map(n => `'${n}'`).join('|')}>`;
    }

    const entries = fields.map(f => ({
                                 name: f.name,
                                 expr: this.fieldExpr(dir, iface, f)!,
                               }));
    const canSpread =
        omitted.length === 0 && iface.fields.every(f => !f.isIgnored);
    const changed = entries.filter(e => e.expr !== `v.${e.name}`);
    const passBytes = entries.reduce(
        (n, e) => e.expr === `v.${e.name}` ? n + e.name.length * 2 + 4 : n, 0);
    const useSpread = canSpread && passBytes > 5;
    const objLines = useSpread ?
        ['...v,', ...changed.map(e => `${e.name}: ${e.expr},`)] :
        entries.map(e => `${e.name}: ${e.expr},`);

    if (isBase) {
      w.writeLine(`export function ${fnName}(v: ${inType}): ${outType} {`);
    } else {
      w.writeLine(`export function ${fnName}(v: ${inType}): ${outType};`);
      w.writeLine(`export function ${fnName}(v: ${inType}|${cfg.inNull}): ${
          outType}|${cfg.outNull};`);
      w.writeLine(`export function ${fnName}(v: ${inType}|${cfg.inNull}): ${
          outType}|${cfg.outNull} {`);
    }
    if (fields.length === 0) {
      w.writeLine(isBase ? 'return {};' : `return v ? {} : ${cfg.outNull};`);
    } else if (canSpread && changed.length === 0) {
      w.writeLine(isBase ? 'return v;' : `return ${this.optExpr(dir, 'v')};`);
    } else {
      w.writeLine(isBase ? 'return {' : 'return v ? {');
      for (const line of objLines) {
        w.writeLine(line);
      }
      w.writeLine(isBase ? '};' : `} : ${cfg.outNull};`);
    }
    w.writeLine('}');
    w.writeLine();
  }

  generate(): string {
    const body = new CodeWriter();
    this.emitting = true;
    const names = this.model.interfaces.map(i => i.name).sort();
    for (const name of names) {
      for (const dir of ['toClient', 'fromClient'] as const) {
        const plan = this.plans[dir].get(name);
        if (plan) {
          this.emit(dir, body, plan);
        }
      }
    }

    const w = new CodeWriter();
    w.writeLines([
      '// Copyright 2026 The Chromium Authors',
      '// Use of this source code is governed by a BSD-style license that can be',
      '// found in the LICENSE file.',
      '',
      '// THIS IS A GENERATED FILE. DO NOT MODIFY.',
      '// Generated by chrome/browser/resources/glic/glic_api_impl/generate_impl/gen_struct_conversions.ts',
      '// clang-format off',
      '',
    ]);
    if (this.enumHelpers.size > 0) {
      w.writeLine(`import {${
              [...this.enumHelpers].sort().join(
                  ', ')}} from './enum_conversions.js';`);
    }
    for (const file of [...new Set([...this.typeFiles, ...this.valueFiles])]
             .sort()) {
      const typeOnly = this.valueFiles.has(file) ? '' : 'type ';
      w.writeLine(`import ${typeOnly}* as ${getMojomNamespace(file)} from './${
          file}';`);
    }
    w.writeLine('import type * as glicApi from \'./glic_api/glic_api.js\';');
    if (this.helpers.size > 0) {
      w.writeLine(`import {${
              [...this.helpers].sort().join(
                  ', ')}} from './glic_api_impl/conversion_helpers.js';`);
    }
    w.writeLine();
    if (this.needsOpt) {
      w.writeLine(
          'function opt<T>(v: T|null): T|undefined { return v ?? undefined; }');
      w.writeLine();
    }
    return w.toString() + '\n' + body.toString();
  }
}

function main() {
  const [astJsonPath, outputPath] = process.argv.slice(2);
  if (!astJsonPath || !outputPath) {
    console.error(
        'Usage: node gen_struct_conversions.js <ast_json_path> <output_path>');
    process.exit(1);
  }
  const ast = JSON.parse(fs.readFileSync(astJsonPath, 'utf-8')) as MojomAst;
  fs.writeFileSync(
      outputPath, new Generator(new MojomModel(ast.modules)).generate(),
      'utf-8');
}

if (process.argv[1] &&
    import.meta.url === pathToFileURL(fs.realpathSync(process.argv[1])).href) {
  main();
}
