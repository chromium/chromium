// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef REMOTING_HOST_WIN_SECURITY_DESCRIPTOR_H_
#define REMOTING_HOST_WIN_SECURITY_DESCRIPTOR_H_

#include <windows.h>

#include <string>

#include "remoting/base/typed_buffer.h"

namespace remoting {

// SDDL for `paired-clients\secrets`: grants Generic All (GA) access only to
// Built-in Administrators (BA) and LocalSystem (SY), with a protected DACL (P)
// to block inheritance from parent keys so standard users cannot read secrets
// (matching `remoting_pairing_secrets_acl` in chromoting.wxs).
inline constexpr char kPairingRegistrySecretsSddl[] =
    "O:BAG:BAD:P(A;;GA;;;BA)(A;;GA;;;SY)";

// SDDL for `RdpDesktopSession` COM AppID LaunchPermission and AccessPermission:
// grants COM_RIGHTS_EXECUTE | COM_RIGHTS_EXECUTE_LOCAL |
// COM_RIGHTS_ACTIVATE_LOCAL (0xb) to LocalSystem (SY), Built-in Administrators
// (BA), and LocalService (LS), with mandatory label "no execute up" for Medium
// integrity level (matching `RdpSd` in chromoting.wxs).
inline constexpr char kRdpDesktopSessionComPermissionsSddl[] =
    "O:BAG:BAD:(A;;0xb;;;SY)(A;;0xb;;;BA)(A;;0xb;;;LS)S:(ML;;NX;;;ME)";

// Protected SDDL setting Owner and Group to Built-in Administrators (BA) and
// granting Generic All (GA) only to LocalSystem (SY) and BA. Used with
// `base::win::SecurityDescriptor::FromSddl()` to lock untrusted subdirectories
// before deletion and to remediate or write sensitive host configuration files
// (`host.json`).
inline constexpr wchar_t kAdminOnlyProtectedSddl[] =
    L"O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)";

// Protected SDDL for `host_unprivileged.json`: sets Owner and Group to Built-in
// Administrators (BA), marks the DACL protected (P), grants Generic All (GA) to
// LocalSystem (SY) and BA, and grants Generic Read (GR) to Authenticated Users
// (AU).
inline constexpr wchar_t kUnprivilegedHostConfigFileSddl[] =
    L"O:BAG:BAD:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GR;;;AU)";

// Protected SDDL for the host configuration directory in `%ProgramData%`: sets
// Owner and Group to Built-in Administrators (BA), marks the DACL protected
// (P) to block inherited write ACEs from `%ProgramData%`, grants inheritable
// Generic All (GA) to LocalSystem (SY) and BA, and grants non-inheritable
// `FILE_TRAVERSE` (0x20) to Built-in Users (BU). The BU ACE does not allow
// listing the directory; it only lets standard users reach
// `host_unprivileged.json` (which carries its own explicit read ACE) when
// "Bypass traverse checking" has been removed from them by policy (matching
// `config_files_dir_acl` in chromoting.wxs).
inline constexpr wchar_t kHostConfigDirSddl[] =
    L"O:BAG:BAD:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;;0x20;;;BU)";

// Protected SDDL for intermediate directories between `%ProgramData%` and the
// host configuration directory (e.g. `%ProgramData%\Google`), which may be
// shared with other products. Owned by BA and protected, granting inheritable
// Generic All (GA) to LocalSystem (SY) and BA and inheritable read/execute
// (GRGX) to Built-in Users (BU), with no non-admin delete, delete-child, or
// ACL-write rights.
inline constexpr wchar_t kHostConfigIntermediateDirSddl[] =
    L"O:BAG:BAD:P(A;OICI;GA;;;SY)(A;OICI;GA;;;BA)(A;OICI;GRGX;;;BU)";

typedef TypedBuffer<ACL> ScopedAcl;
typedef TypedBuffer<SECURITY_DESCRIPTOR> ScopedSd;
typedef TypedBuffer<SID> ScopedSid;

// Converts an SDDL string into a binary self-relative security descriptor.
ScopedSd ConvertSddlToSd(const std::string& sddl);

// Converts a SID into a text string.
std::string ConvertSidToString(SID* sid);

// Returns the logon SID of a token. Returns nullptr if the token does not
// specify a logon SID or in case of an error.
ScopedSid GetLogonSid(HANDLE token);

// Converts a security descriptor in self-relative format to a security
// descriptor in absolute format.
bool MakeScopedAbsoluteSd(const ScopedSd& relative_sd,
                          ScopedSd& absolute_sd,
                          ScopedAcl& dacl,
                          ScopedSid& group,
                          ScopedSid& owner,
                          ScopedAcl& sacl);

}  // namespace remoting

#endif  // REMOTING_HOST_WIN_SECURITY_DESCRIPTOR_H_
