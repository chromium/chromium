# Copyright 2022 The Chromium Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.
"""Validate mojo attributes are allowed in Chrome before generation."""

import mojom.generate.check as check
import mojom.generate.module as module

_COMMON_ATTRIBUTES = {
  'EnableIf',
  'EnableIfNot',
  'VendorSpecified',
}

# For struct, union & parameter lists.
_COMMON_FIELD_ATTRIBUTES = _COMMON_ATTRIBUTES | {
  'MinVersion',
  'RenamedFrom',
}

# Note: `Default`` goes on the default _value_, not on the enum.
# Note: [Stable] without [Extensible] is not allowed.
_ENUM_ATTRIBUTES = _COMMON_ATTRIBUTES | {
  'Extensible',
  'Native',
  'Stable',
  'RenamedFrom',
  'Uuid',
}

# TODO(crbug.com/40192185) MinVersion is not needed for EnumVal.
_ENUMVAL_ATTRIBUTES = _COMMON_ATTRIBUTES | {
  'Default',
  'MinVersion',
}

_INTERFACE_ATTRIBUTES = _COMMON_ATTRIBUTES | {
  'DispatchDebugAlias',
  'DirectReceiver',
  # Experimental, do not use without mojo owner approval.
  'GenerateDirectReturnStub',
  'RenamedFrom',
  'RequireContext',
  'RuntimeFeature',
  'ServiceSandbox',
  'Stable',
  'Uuid',
}

_METHOD_ATTRIBUTES = _COMMON_ATTRIBUTES | {
  'AllowedContext',
  'EstimateSize',
  'MinVersion',
  'NoInterrupt',
  'RuntimeFeature',
  'SendValidation',
  'SupportsUrgent',
  'Sync',
  'UnlimitedSize',
  # Experimental, do not use without mojo owner approval.
  # Used in conjunction with GenerateDirectReturnStub. This turns the return
  # back into a cb pattern. This is necessary if, for whatever reason, the
  # implementer needs to return by callback.
  'UseCbReturn',
}

_MODULE_ATTRIBUTES = _COMMON_ATTRIBUTES | {
  'JavaConstantsClassName',
  'JavaPackage',
  'IncludeSendValidation',
}

_PARAMETER_ATTRIBUTES = _COMMON_FIELD_ATTRIBUTES | {
  module.ATTRIBUTE_UNVERIFIED,
}

_RESPONSE_PARAMETER_ATTRIBUTES = _COMMON_FIELD_ATTRIBUTES

_STRUCT_ATTRIBUTES = _COMMON_ATTRIBUTES | {
  'CustomSerializer',
  'JavaClassName',
  'Native',
  'Stable',
  'RenamedFrom',
  'Uuid',
}

_STRUCT_FIELD_ATTRIBUTES = _COMMON_FIELD_ATTRIBUTES

_UNION_ATTRIBUTES = _COMMON_ATTRIBUTES | {
  'Extensible',
  'Stable',
  'RenamedFrom',
  'Uuid',
}

_UNION_FIELD_ATTRIBUTES = _COMMON_FIELD_ATTRIBUTES | {
  'Default',
}

# TODO(crbug.com/393179188): Remove this allowlist. Do not add new entries here.
_NATIVE_ALLOWLIST = {
  'chrome.mojom.FaviconUsageDataList',
  'chrome.mojom.ImportedBookmarkEntry',
  'chrome.mojom.ImporterAutofillFormDataEntry',
  'chrome.mojom.ImporterIE7PasswordInfo',
  'chrome.mojom.ImporterURLRow',
  'chrome.mojom.ImportItem',
  'chrome.mojom.SafeArchiveAnalyzerResults',
  'chrome.mojom.SearchEngineInfo',
  'chrome.mojom.SourceProfile',
  'content.mojom.DropData',
  'content.mojom.PageTransition',
  'content.mojom.WebPluginInfo',
  'media.mojom.AudioCodec',
  'media.mojom.AudioCodecProfile',
  'media.mojom.AudioDecoderType',
  'media.mojom.BufferingState',
  'media.mojom.BufferingStateChangeReason',
  'media.mojom.CdmMessageType',
  'media.mojom.CdmSessionType',
  'media.mojom.EmeInitDataType',
  'media.mojom.EncryptionScheme',
  'media.mojom.Exception',
  'media.mojom.FullscreenVideoStatus',
  'media.mojom.HdcpVersion',
  'media.mojom.KeyType',
  'media.mojom.MatrixID',
  'media.mojom.MediaContainerName',
  'media.mojom.MediaContentType',
  'media.mojom.MediaLogRecord',
  'media.mojom.MediaStatusState',
  'media.mojom.OutputDeviceStatus',
  'media.mojom.PrimaryID',
  'media.mojom.RangeID',
  'media.mojom.SampleFormat',
  'media.mojom.Status',
  'media.mojom.StreamType',
  'media.mojom.SubsampleEntry',
  'media.mojom.TransferID',
  'media.mojom.Type',
  'media.mojom.VideoCodec',
  'media.mojom.VideoCodecProfile',
  'media.mojom.VideoDecoderType',
  'media.mojom.VideoPixelFormat',
  'media.mojom.WaitingReason',
  'media.mojom.WatchTimeKey',
  'mojo.test.NativeEnum',
  'mojo.test.data_view.TestNativeStruct',
  'mojo.test.PickledEnum',
  'mojo.test.PickledStruct',
  'mojo.test.TestNativeStructMojom',
  'mojo.test.TestNativeStructWithAttachmentsMojom',
  'mojo.test.UnmappedNativeStruct',
  'network.mojom.ConnectionInfo',
  'network.mojom.EffectiveConnectionType',
  'network.mojom.P2PHostAndIPEndPoint',
  'network.mojom.P2PPacketInfo',
  'network.mojom.P2PPortRange',
  'network.mojom.P2PSendPacketMetrics',
  'network.mojom.P2PSocketOption',
  'network.mojom.P2PSocketType',
  'network.mojom.URLRequestRedirectInfo',
  'search.mojom.InstantMostVisitedInfo',
  'search.mojom.NTPLoggingEventType',
  'search.mojom.NtpTheme',
  'search.mojom.NTPTileImpression',
  'search.mojom.OmniboxFocusChangeReason',
  'search.mojom.OmniboxFocusState',
  'ui.mojom.EventPointerType',
  'ui.mojom.ScrollGranularity',
}


class Check(check.Check):
  def __init__(self, *args, **kwargs):
    super(Check, self).__init__(*args, **kwargs)

  def _Respell(self, allowed, attribute):
    for a in allowed:
      if a.lower() == attribute.lower():
        return f" - Did you mean: {a}?"
    return ""

  def _CheckAttributes(self, context, allowed, attributes):
    if not attributes:
      return
    for attribute in attributes:
      if attribute not in allowed:
        # Is there a close misspelling?
        hint = self._Respell(allowed, attribute)
        raise check.CheckException(
          self.module, f"attribute {attribute} not allowed on {context}{hint}"
        )

  def _CheckEnumAttributes(self, enum):
    if enum.attributes:
      self._CheckAttributes("enum", _ENUM_ATTRIBUTES, enum.attributes)
      full_name = f"{self.module.mojom_namespace}.{enum.mojom_name}"
      if 'Stable' in enum.attributes and 'Extensible' not in enum.attributes:
        raise check.CheckException(
          self.module, f"[Extensible] required on [Stable] enum {full_name}"
        )
      if 'Native' in enum.attributes and full_name not in _NATIVE_ALLOWLIST:
        raise check.CheckException(
          self.module,
          f"[Native] is not allowed on {full_name}; "
          "no new uses should be introduced",
        )
      if full_name in _NATIVE_ALLOWLIST and (
        not enum.attributes or 'Native' not in enum.attributes
      ):
        raise check.CheckException(
          self.module, f"{full_name} can be removed from _NATIVE_ALLOWLIST"
        )
    for enumval in enum.fields:
      self._CheckAttributes(
        "enum value", _ENUMVAL_ATTRIBUTES, enumval.attributes
      )

  def _CheckUnverifiedParameter(self, interface, method, param):
    val = param.attributes[module.ATTRIBUTE_UNVERIFIED]
    if val is not True:
      raise check.CheckException(
        self.module,
        f"attribute Unverified on parameter "
        f"{interface.mojom_name}.{method.mojom_name}.{param.mojom_name} "
        f"must not specify a value",
      )
    # Handles and [Native] structs (which may attach handles via C++
    # IPC::ParamTraits) are disallowed both at the top level and recursively
    # within structs/unions/containers as they contain unverifiable data that
    # could be mistakenly treated as verified. Other interface endpoints like
    # remotes and receivers are banned at the top level (as there would be no
    # point) but allowed recursively as (while unverifiable) they are explicitly
    # for IPC.
    # Note: This scan won't catch fields already filtered out by [EnableIf] so
    # there may be platform specific codegen failure here. Until we have at
    # least one other consumer for the stripped metadata it's not worth adding.
    if module.IsAnyHandleKind(param.kind):
      disallowed_kind = "handle"
    elif module.IsStructKind(param.kind) and param.kind.native_only:
      disallowed_kind = "[Native] struct"
    elif module.IsPendingRemoteKind(param.kind):
      disallowed_kind = "pending_remote"
    elif module.IsPendingReceiverKind(param.kind):
      disallowed_kind = "pending_receiver"
    elif module.IsPendingAssociatedRemoteKind(param.kind):
      disallowed_kind = "pending_associated_remote"
    elif module.IsPendingAssociatedReceiverKind(param.kind):
      disallowed_kind = "pending_associated_receiver"
    elif module.ContainsHandles(param.kind):
      disallowed_kind = "handle-containing"
    elif module.ContainsNativeStructs(param.kind):
      disallowed_kind = "[Native] struct-containing"
    else:
      assert not module.IsAnyHandleOrInterfaceKind(param.kind)
      return
    raise check.CheckException(
      self.module,
      f"attribute Unverified not allowed on {disallowed_kind} parameter "
      f"{interface.mojom_name}.{method.mojom_name}.{param.mojom_name}",
    )

  def _CheckInterfaceAttributes(self, interface):
    self._CheckAttributes(
      "interface", _INTERFACE_ATTRIBUTES, interface.attributes
    )
    for method in interface.methods:
      self._CheckAttributes("method", _METHOD_ATTRIBUTES, method.attributes)
      for param in method.parameters:
        self._CheckAttributes(
          "parameter", _PARAMETER_ATTRIBUTES, param.attributes
        )
        if param.attributes and module.ATTRIBUTE_UNVERIFIED in param.attributes:
          self._CheckUnverifiedParameter(interface, method, param)
      if method.response_parameters:
        # TODO(crbug.com/570738039): Add support for Unverified response params.
        for param in method.response_parameters:
          self._CheckAttributes(
            "response parameter",
            _RESPONSE_PARAMETER_ATTRIBUTES,
            param.attributes,
          )
    for enum in interface.enums:
      self._CheckEnumAttributes(enum)

  def _CheckModuleAttributes(self):
    self._CheckAttributes("module", _MODULE_ATTRIBUTES, self.module.attributes)

  def _CheckStructAttributes(self, struct):
    self._CheckAttributes("struct", _STRUCT_ATTRIBUTES, struct.attributes)
    full_name = f"{self.module.mojom_namespace}.{struct.mojom_name}"
    if struct.attributes and 'Native' in struct.attributes:
      if full_name not in _NATIVE_ALLOWLIST:
        raise check.CheckException(
          self.module,
          f"[Native] is not allowed on {full_name}; "
          "no new uses should be introduced",
        )
    if full_name in _NATIVE_ALLOWLIST and (
      not struct.attributes or 'Native' not in struct.attributes
    ):
      raise check.CheckException(
        self.module, f"{full_name} can be removed from _NATIVE_ALLOWLIST"
      )

    for field in struct.fields:
      self._CheckAttributes(
        "struct field", _STRUCT_FIELD_ATTRIBUTES, field.attributes
      )
    for enum in struct.enums:
      self._CheckEnumAttributes(enum)

  def _CheckUnionAttributes(self, union):
    self._CheckAttributes("union", _UNION_ATTRIBUTES, union.attributes)
    for field in union.fields:
      self._CheckAttributes(
        "union field", _UNION_FIELD_ATTRIBUTES, field.attributes
      )

  def CheckModule(self):
    """Note that duplicate attributes are forbidden at the parse phase.
    Consts do not have attributes so can be skipped."""
    self._CheckModuleAttributes()
    for interface in self.module.interfaces:
      self._CheckInterfaceAttributes(interface)
    for enum in self.module.enums:
      self._CheckEnumAttributes(enum)
    for struct in self.module.structs:
      self._CheckStructAttributes(struct)
    for union in self.module.unions:
      self._CheckUnionAttributes(union)
