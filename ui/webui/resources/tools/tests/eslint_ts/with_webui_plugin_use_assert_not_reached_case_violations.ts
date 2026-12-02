// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/** @fileoverview Test file for @webui-eslint/use-assert-not-reached-case */

declare function assertNotReached(message?: string): never;
declare function assertNotReachedCase(_param: never, message?: string): never;

enum NumEnum {
  A = 0,
  B = 1,
  C = 2,
}

enum StrEnum {
  FOO = 'foo',
  BAR = 'bar',
}

enum MojomStyleEnum {
  MIN_VALUE = 0,
  MAX_VALUE = 1,
  FIRST = 0,
  SECOND = 1,
}

enum EmptyEnum {
}

interface Holder {
  propEnum: NumEnum;
}

interface FooEvent {
  kind: StrEnum.FOO;
  fooVal: number;
}

interface BarEvent {
  kind: StrEnum.BAR;
  barVal: string;
}

type EnumTaggedUnion = FooEvent|BarEvent;

declare function getNumEnum(): NumEnum;

// --- Cases with violations ---

export function violationAssertNotReached(valAssertNotReached: NumEnum):
    number {
  switch (valAssertNotReached) {
    case NumEnum.A:
    case NumEnum.B:
    case NumEnum.C:
      return 1;
    default:
      assertNotReached();
  }
}

export function violationFallbackReturn(valFallbackReturn: StrEnum): string {
  switch (valFallbackReturn) {
    case StrEnum.FOO:
      return 'foo';
    default:
      return '';
  }
}

export function violationFallbackBreak(valFallbackBreak: NumEnum): number {
  let result = 0;
  switch (valFallbackBreak) {
    case NumEnum.A:
      result = 1;
      break;
    default:
      break;
  }
  return result;
}

export function violationEmptyDefault(valEmptyDefault: NumEnum): void {
  switch (valEmptyDefault) {
    case NumEnum.A:
      break;
    default:
  }
}

export function violationBlockDefault(valBlockDefault: NumEnum): number {
  switch (valBlockDefault) {
    case NumEnum.A:
      return 1;
    default: {
      assertNotReached();
    }
  }
}

export function violationMojomEnum(valMojom: MojomStyleEnum): number {
  switch (valMojom) {
    case MojomStyleEnum.FIRST:
      return 1;
    case MojomStyleEnum.SECOND:
      return 2;
    default:
      return 0;
  }
}

export function violationNullableEnum(valNullable: NumEnum|undefined): number {
  switch (valNullable) {
    case NumEnum.A:
    case NumEnum.B:
    case NumEnum.C:
      return 1;
    default:
      assertNotReached();
  }
}

export function violationAsNeverCast(valAsNever: NumEnum): number {
  switch (valAsNever) {
    case NumEnum.A:
      return 1;
    default:
      assertNotReachedCase(valAsNever as never);
  }
}

export class ViolationClass {
  accessor accessorProp: NumEnum = NumEnum.A;
  holder: Holder|null = null;

  checkAccessor(): number {
    switch (this.accessorProp) {
      case NumEnum.A:
      case NumEnum.B:
      case NumEnum.C:
        return 1;
      default:
        assertNotReached();
    }
  }

  checkMemberChain(): number {
    switch (this.holder!.propEnum) {
      case NumEnum.A:
      case NumEnum.B:
      case NumEnum.C:
        return 1;
      default:
        assertNotReached();
    }
  }

  get getterProp(): NumEnum {
    return NumEnum.A;
  }

  checkGetter(): number {
    switch (this.getterProp) {
      case NumEnum.A:
        return 1;
      default:
        return 0;
    }
  }
}

// --- Cases with no violations ---

export function validDirectCall(valValidDirect: NumEnum): number {
  switch (valValidDirect) {
    case NumEnum.A:
    case NumEnum.B:
    case NumEnum.C:
      return 1;
    default:
      assertNotReachedCase(valValidDirect);
  }
}

export function validWithMessage(valValidMsg: StrEnum): string {
  switch (valValidMsg) {
    case StrEnum.FOO:
      return 'foo';
    case StrEnum.BAR:
      return 'bar';
    default:
      assertNotReachedCase(valValidMsg, 'Unexpected value');
  }
}

export function validReturnCall(valValidReturn: StrEnum): string {
  switch (valValidReturn) {
    case StrEnum.FOO:
      return 'foo';
    case StrEnum.BAR:
      return 'bar';
    default:
      return assertNotReachedCase(valValidReturn);
  }
}

export function validBlockCall(valValidBlock: MojomStyleEnum): number {
  switch (valValidBlock) {
    case MojomStyleEnum.FIRST:
      return 1;
    case MojomStyleEnum.SECOND:
      return 2;
    default: {
      assertNotReachedCase(valValidBlock);
    }
  }
}

export function validNullableEnum(valValidNullable: NumEnum|undefined): number {
  switch (valValidNullable) {
    case NumEnum.A:
    case NumEnum.B:
    case NumEnum.C:
      return 1;
    case undefined:
      assertNotReached();
    default:
      assertNotReachedCase(valValidNullable);
  }
}

export function validDiscriminatedUnionParentArg(valUnion: EnumTaggedUnion):
    number {
  switch (valUnion.kind) {
    case StrEnum.FOO:
      return valUnion.fooVal;
    case StrEnum.BAR:
      return valUnion.barVal.length;
    default:
      assertNotReachedCase(valUnion);
  }
}

export function validNoDefault(valNoDefault: NumEnum): number {
  switch (valNoDefault) {
    case NumEnum.A:
      return 1;
    case NumEnum.B:
      return 2;
    case NumEnum.C:
      return 3;
      // no default
  }
}

export function validNonEnumTypes(
    valString: string, valNumber: number, valStrUnion: 'a'|'b',
    valSubset: NumEnum.A|NumEnum.B, valTwoEnums: NumEnum|StrEnum,
    valWidenedNum: number|NumEnum, valWidenedStr: string|StrEnum,
    valEmpty: EmptyEnum, valAny: any, valUnknown: unknown): number {
  switch (valString) {
    case 'a':
      return 1;
    default:
      return 0;
  }
  switch (valNumber) {
    case 1:
      return 1;
    default:
      return 0;
  }
  switch (valStrUnion) {
    case 'a':
      return 1;
    default:
      return 0;
  }
  switch (valSubset) {
    case NumEnum.A:
      return 1;
    default:
      return 0;
  }
  switch (valTwoEnums) {
    case NumEnum.A:
      return 1;
    default:
      return 0;
  }
  switch (valWidenedNum) {
    case NumEnum.A:
      return 1;
    default:
      return 0;
  }
  switch (valWidenedStr) {
    case StrEnum.FOO:
      return 1;
    default:
      return 0;
  }
  switch (valEmpty) {
    default:
      return 0;
  }
  switch (valAny) {
    default:
      return 0;
  }
  switch (valUnknown) {
    default:
      return 0;
  }
}

export function validNonNarrowableDiscriminants(
    valOptHolder: Holder|undefined, valNonNullArg: NumEnum|null): number {
  switch (getNumEnum()) {
    case NumEnum.A:
      return 1;
    default:
      return 0;
  }
  switch (valOptHolder?.propEnum) {
    case NumEnum.A:
      return 1;
    default:
      return 0;
  }
  switch (valNonNullArg!) {
    case NumEnum.A:
      return 1;
    default:
      return 0;
  }
}

export class ValidGetterClass {
  get validGetterProp(): NumEnum {
    return NumEnum.A;
  }

  checkGetter(): number {
    switch (this.validGetterProp) {
      case NumEnum.A:
      case NumEnum.B:
      case NumEnum.C:
        return 1;
      default:
        assertNotReachedCase(this.validGetterProp);
    }
  }
}
