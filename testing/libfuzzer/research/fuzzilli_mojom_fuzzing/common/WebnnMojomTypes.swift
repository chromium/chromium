// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

/// Definitions for `webnn.mojom` types.
///
/// See `MojoCommonProfile.swift` for the naming conventions these definitions
/// follow and for how the lists below are registered.

extension CommonMojoStrings {
    static let webnnMojomDevice = "webnn.mojom.Device"
}

public let webnnMojomEnumerations: [ILType] = [
    .jsWebnnMojomDevice,
]

extension ILType {
    /// Only `kGpu` (1). `WebNNContextProviderImpl::CreateWebNNContext` answers
    /// `kCpu` (0) and `kNpu` (2) with a `kFallbackToInProcess` error, as the
    /// renderer is expected to run these devices in-process. These values never
    /// reach the rest of the WebNN service, so fuzzing them is wasted effort.
    public static let jsWebnnMojomDevice: ILType = .intEnumeration(
        ofName: CommonMojoStrings.webnnMojomDevice, withValues: [1]
    )
}
