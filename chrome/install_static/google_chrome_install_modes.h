// Copyright 2016 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// Brand-specific types and constants for Google Chrome.

#ifndef CHROME_INSTALL_STATIC_GOOGLE_CHROME_INSTALL_MODES_H_
#define CHROME_INSTALL_STATIC_GOOGLE_CHROME_INSTALL_MODES_H_

#include <array>

#include "chrome/app/chrome_dll_resource.h"
#include "chrome/common/chrome_icon_resources_win.h"
#include "chrome/install_static/install_constants.h"

namespace install_static {

// The brand-specific company name to be included as a component of the install
// and user data directory paths. May be empty if no such dir is to be used.
inline constexpr wchar_t kCompanyPathName[] = L"Google";

// The brand-specific product name to be included as a component of the install
// and user data directory paths.
inline constexpr wchar_t kProductPathName[] = L"Chrome";

// The brand-specific safe browsing client name.
inline constexpr char kSafeBrowsingName[] = "googlechrome";

// Note: This list of indices must be kept in sync with the brand-specific
// resource strings in chrome/installer/util/prebuild/create_string_rc.
enum InstallConstantIndex {
  STABLE_INDEX,
  BETA_INDEX,
  DEV_INDEX,
  CANARY_INDEX,
  NUM_INSTALL_MODES,
};

inline constexpr auto kOldTracingServiceIidsStable = std::to_array<IID>({
    // Replaced in 2026-09. Delete after 2028-09.
    // {056B3371-1C09-475B-A8D7-9E58BF45533E}
    {0x056b3371,
     0x1c09,
     0x475b,
     {0xa8, 0xd7, 0x9e, 0x58, 0xbf, 0x45, 0x53, 0x3e}},
    // Replaced in 2026-11. Delete after 2028-11.
    // {A780C41E-1D88-4E7C-98F9-B0689668055C}
    {0xa780c41e,
     0x1d88,
     0x4e7c,
     {0x98, 0xf9, 0xb0, 0x68, 0x96, 0x68, 0x05, 0x5c}},
});

inline constexpr auto kOldTracingServiceIidsBeta = std::to_array<IID>({
    // Replaced in 2026-09. Delete after 2028-09.
    // {A69D7D7D-9A08-422A-B6C6-B7B8D376A12C}
    {0xa69d7d7d,
     0x9a08,
     0x422a,
     {0xb6, 0xc6, 0xb7, 0xb8, 0xd3, 0x76, 0xa1, 0x2c}},
    // Replaced in 2026-11. Delete after 2028-11.
    // {14F7041D-19E4-4F7F-AB6C-858E09DE9F97}
    {0x14f7041d,
     0x19e4,
     0x4f7f,
     {0xab, 0x6c, 0x85, 0x8e, 0x09, 0xde, 0x9f, 0x97}},
});

inline constexpr auto kOldTracingServiceIidsDev = std::to_array<IID>({
    // Replaced in 2026-09. Delete after 2028-09.
    // {E08ADAE8-9334-46ED-B0CF-DD1780158D55}
    {0xe08adae8,
     0x9334,
     0x46ed,
     {0xb0, 0xcf, 0xdd, 0x17, 0x80, 0x15, 0x8d, 0x55}},
    // Replaced in 2026-11. Delete after 2028-11.
    // {AEFB2E52-D121-4617-A366-DD782246FB4B}
    {0xaefb2e52,
     0xd121,
     0x4617,
     {0xa3, 0x66, 0xdd, 0x78, 0x22, 0x46, 0xfb, 0x4b}},
});

inline constexpr auto kOldTracingServiceIidsSxS = std::to_array<IID>({
    // Replaced in 2026-09. Delete after 2028-09.
    // {6EFB8558-68D1-4826-A612-A180B3570375}
    {0x6efb8558,
     0x68d1,
     0x4826,
     {0xa6, 0x12, 0xa1, 0x80, 0xb3, 0x57, 0x03, 0x75}},
    // Replaced in 2026-11. Delete after 2028-11.
    // {4A5732F2-DC92-4EE4-B8F4-A3216967312A}
    {0x4a5732f2,
     0xdc92,
     0x4ee4,
     {0xb8, 0xf4, 0xa3, 0x21, 0x69, 0x67, 0x31, 0x2a}},
});

inline constexpr auto kInstallModes = std::to_array<InstallConstants>({
    // The primary install mode for stable Google Chrome.
    {
        .size = sizeof(InstallConstants),
        .index = STABLE_INDEX,  // The first mode is for stable/beta/dev.
        .install_switch =
            "",  // No install switch for the primary install mode.
        .install_suffix =
            L"",  // Empty install_suffix for the primary install mode.
        .logo_suffix = L"",  // No logo suffix for the primary install mode.
        .app_guid = L"{8A69D345-D564-463c-AFF1-A69D9E530F96}",
        .base_app_name = L"Google Chrome",        // A distinct base_app_name.
        .base_app_id = L"Chrome",                 // A distinct base_app_id.
        .browser_prog_id_prefix = L"ChromeHTML",  // Browser ProgID prefix.
        .browser_prog_id_description =
            L"Chrome HTML Document",  // Browser ProgID description.
        .direct_launch_url_scheme = "google-chrome",
        .pdf_prog_id_prefix = L"ChromePDF",  // PDF ProgID prefix.
        .pdf_prog_id_description =
            L"Chrome PDF Document",  // PDF ProgID description.
        .active_setup_guid =
            L"{8A69D345-D564-463c-AFF1-A69D9E530F96}",  // Active Setup
                                                        // GUID.
        .toast_activator_clsid = {0xA2C6CB58,
                                  0xC076,
                                  0x425C,
                                  {0xAC, 0xB7, 0x6D, 0x19, 0xD6, 0x44, 0x28,
                                   0xCD}},  // Toast Activator CLSID.
        .elevator_clsid = {0x708860E0,
                           0xF641,
                           0x4611,
                           {0x88, 0x95, 0x7D, 0x86, 0x7D, 0xD3, 0x67,
                            0x5B}},  // Elevator CLSID.
        .elevator_iid = {0x1bf5208b,
                         0x295f,
                         0x4992,
                         {0xb5, 0xf4, 0x3a, 0x9b, 0xb6, 0x49, 0x48,
                          0x38}},  // IElevator IID and TypeLib
        // {1BF5208B-295F-4992-B5F4-3A9BB6494838}.
        .old_elevator_iids = {},
        .tracing_service_clsid = {0x70457024,
                                  0xd309,
                                  0x462c,
                                  {0xb2, 0xe0, 0x49, 0xa7, 0x71, 0x48, 0x7e,
                                   0x46}},  // SystemTraceSession CLSID.
        .tracing_service_iid = {0xf99f1743,
                                0xa378,
                                0x48b2,
                                {0xbe, 0x53, 0x72, 0x5b, 0xbf, 0x4f, 0x18,
                                 0x8e}},  // ISystemTraceSessionChrome IID
                                          // and TypeLib
        .old_tracing_service_iids = kOldTracingServiceIidsStable,
        .default_channel_name = L"",  // The empty string means "stable".
        .channel_strategy = ChannelStrategy::FLOATING,
        .supports_system_level = true,  // Supports system-level installs.
        .supports_set_as_default_browser =
            true,  // Supports in-product set as default browser UX.
        .app_icon_resource_index =
            icon_resources::kApplicationIndex,  // App icon resource index.
        .app_icon_resource_id = IDR_MAINFRAME,  // App icon resource id.
        .html_doc_icon_resource_index =
            icon_resources::kHtmlDocIndex,  // HTML doc icon resource index.
        .pdf_doc_icon_resource_index =
            icon_resources::kPDFDocIndex,  // PDF doc icon resource index.
        .sandbox_sid_prefix =
            L"S-1-15-2-3251537155-1984446955-2931258699-841473695-"
            L"1938553385-"
            L"924012149-",  // App container sid prefix for sandbox.
    },
    // A secondary install mode for Google Chrome Beta
    {
        .size = sizeof(InstallConstants),
        .index = BETA_INDEX,  // The mode for the side-by-side beta channel.
        .install_switch = "chrome-beta",  // Install switch.
        .install_suffix = L" Beta",       // Install suffix.
        .logo_suffix = L"Beta",           // Logo suffix.
        .app_guid = L"{8237E44A-0054-442C-B6B6-EA0509993955}",  // A distinct
                                                                // app GUID.
        .base_app_name = L"Google Chrome Beta",    // A distinct base_app_name.
        .base_app_id = L"ChromeBeta",              // A distinct base_app_id.
        .browser_prog_id_prefix = L"ChromeBHTML",  // Browser ProgID prefix.
        .browser_prog_id_description =
            L"Chrome Beta HTML Document",  // Browser ProgID description.
        // Empty URL scheme for secondary modes.
        .direct_launch_url_scheme = "",
        .pdf_prog_id_prefix = L"ChromeBPDF",  // PDF ProgID prefix.
        .pdf_prog_id_description =
            L"Chrome Beta PDF Document",  // PDF ProgID description.
        .active_setup_guid =
            L"{8237E44A-0054-442C-B6B6-EA0509993955}",  // Active Setup
                                                        // GUID.
        .toast_activator_clsid = {0xB89B137F,
                                  0x96AA,
                                  0x4AE2,
                                  {0x98, 0xC4, 0x63, 0x73, 0xEA, 0xA1, 0xEA,
                                   0x4D}},  // Toast Activator CLSID.
        .elevator_clsid = {0xDD2646BA,
                           0x3707,
                           0x4BF8,
                           {0xB9, 0xA7, 0x3, 0x86, 0x91, 0xA6, 0x8F,
                            0xC2}},  // Elevator CLSID.
        .elevator_iid = {0xb96a14b8,
                         0xd0b0,
                         0x44d8,
                         {0xba, 0x68, 0x23, 0x85, 0xb2, 0xa0, 0x32,
                          0x54}},  // IElevator IID and TypeLib
        // {B96A14B8-D0B0-44D8-BA68-2385B2A03254}.
        .old_elevator_iids = {},
        .tracing_service_clsid = {0xe64e8e46,
                                  0x6756,
                                  0x467e,
                                  {0x9f, 0x61, 0x86, 0x16, 0xac, 0x13, 0xd1,
                                   0xef}},  // SystemTraceSession CLSID.
        .tracing_service_iid = {0xa3447e1a,
                                0xa35e,
                                0x4226,
                                {0x97, 0xb0, 0x8e, 0xc3, 0x48, 0xc7, 0xcb,
                                 0x1d}},  // ISystemTraceSessionChromeBeta IID
                                          // and TypeLib
        .old_tracing_service_iids = kOldTracingServiceIidsBeta,
        .default_channel_name = L"beta",  // Forced channel name.
        .channel_strategy = ChannelStrategy::FIXED,
        .supports_system_level = true,  // Supports system-level installs.
        .supports_set_as_default_browser =
            true,  // Supports in-product set as default browser UX.
        .app_icon_resource_index =
            icon_resources::kBetaApplicationIndex,  // App icon resource
                                                    // index.
        .app_icon_resource_id = IDR_X005_BETA,      // App icon resource id.
        // Using Beta icon instead of html/pdf-specific icons. The PDF bar
        // would
        // interfere with the 'B' on the icon.
        .html_doc_icon_resource_index =
            icon_resources::kBetaApplicationIndex,  // HTML doc icon
                                                    // resource
                                                    // index.
        .pdf_doc_icon_resource_index =
            icon_resources::kBetaApplicationIndex,  // PDF doc icon resource
                                                    // index.
        .sandbox_sid_prefix =
            L"S-1-15-2-3251537155-1984446955-2931258699-841473695-"
            L"1938553385-"
            L"924012151-",  // App container sid prefix for sandbox.
    },
    // A secondary install mode for Google Chrome Dev
    {
        .size = sizeof(InstallConstants),
        .index = DEV_INDEX,  // The mode for the side-by-side dev channel.
        .install_switch = "chrome-dev",  // Install switch.
        .install_suffix = L" Dev",       // Install suffix.
        .logo_suffix = L"Dev",           // Logo suffix.
        .app_guid = L"{401C381F-E0DE-4B85-8BD8-3F3F14FBDA57}",  // A distinct
                                                                // app GUID.
        .base_app_name = L"Google Chrome Dev",     // A distinct base_app_name.
        .base_app_id = L"ChromeDev",               // A distinct base_app_id.
        .browser_prog_id_prefix = L"ChromeDHTML",  // ProgID prefix.
        .browser_prog_id_description =
            L"Chrome Dev HTML Document",  // Browser ProgID description.
        // Empty URL scheme for secondary modes.
        .direct_launch_url_scheme = "",
        .pdf_prog_id_prefix = L"ChromeDPDF",  // PDF ProgID prefix.
        .pdf_prog_id_description =
            L"Chrome Dev PDF Document",  // PDF ProgID description.
        .active_setup_guid =
            L"{401C381F-E0DE-4B85-8BD8-3F3F14FBDA57}",  // Active Setup
                                                        // GUID.
        .toast_activator_clsid = {0xF01C03EB,
                                  0xD431,
                                  0x4C83,
                                  {0x8D, 0x7A, 0x90, 0x27, 0x71, 0xE7, 0x32,
                                   0xFA}},  // Toast Activator CLSID.
        .elevator_clsid = {0xDA7FDCA5,
                           0x2CAA,
                           0x4637,
                           {0xAA, 0x17, 0x7, 0x40, 0x58, 0x4D, 0xE7,
                            0xDA}},  // Elevator CLSID.
        .elevator_iid = {0x3fefa48e,
                         0xc8bf,
                         0x461f,
                         {0xae, 0xd6, 0x63, 0xf6, 0x58, 0xcc, 0x85,
                          0xa}},  // IElevator IID and TypeLib
                                  // {3FEFA48E-C8BF-461F-AED6-63F658CC850A}.
        .old_elevator_iids = {},
        .tracing_service_clsid = {0x48c5c553,
                                  0x20f9,
                                  0x4cdc,
                                  {0x83, 0x40, 0x85, 0x29, 0xab, 0x83, 0xc5,
                                   0x52}},  // SystemTraceSession CLSID.
        .tracing_service_iid = {0x0e984977,
                                0x8c36,
                                0x4ab1,
                                {0xa4, 0x5d, 0x12, 0x2c, 0xfd, 0xdb, 0xa5,
                                 0x21}},  // ISystemTraceSessionChromeDev IID
                                          // and TypeLib
        .old_tracing_service_iids = kOldTracingServiceIidsDev,
        .default_channel_name = L"dev",  // Forced channel name.
        .channel_strategy = ChannelStrategy::FIXED,
        .supports_system_level = true,  // Supports system-level installs.
        .supports_set_as_default_browser =
            true,  // Supports in-product set as default browser UX.
        .app_icon_resource_index =
            icon_resources::kDevApplicationIndex,  // App icon resource
                                                   // index.
        .app_icon_resource_id = IDR_X004_DEV,      // App icon resource id.
        // Using Dev icon instead of html/pdf-specific icons. The PDF bar
        // would
        // interfere with the 'D' on the icon.
        .html_doc_icon_resource_index =
            icon_resources::kDevApplicationIndex,  // HTML doc icon resource
                                                   // index.
        .pdf_doc_icon_resource_index =
            icon_resources::kDevApplicationIndex,  // PDF doc icon resource
                                                   // index.
        .sandbox_sid_prefix =
            L"S-1-15-2-3251537155-1984446955-2931258699-841473695-"
            L"1938553385-"
            L"924012152-",  // App container sid prefix for sandbox.
    },
    // A secondary install mode for Google Chrome SxS (canary).
    {
        .size = sizeof(InstallConstants),
        .index = CANARY_INDEX,  // The mode for the side-by-side canary channel.
        .install_switch = "chrome-sxs",  // Install switch.
        .install_suffix = L" SxS",       // Install suffix.
        .logo_suffix = L"Canary",        // Logo suffix.
        .app_guid = L"{4ea16ac7-fd5a-47c3-875b-dbf4a2008c20}",  // A distinct
                                                                // app GUID.
        .base_app_name = L"Google Chrome Canary",  // A distinct base_app_name.
        .base_app_id = L"ChromeCanary",            // A distinct base_app_id.
        .browser_prog_id_prefix = L"ChromeSSHTM",  // ProgID prefix.
        .browser_prog_id_description =
            L"Chrome Canary HTML Document",  // Browser ProgID description.
        // Empty URL scheme for secondary modes.
        .direct_launch_url_scheme = "",
        .pdf_prog_id_prefix = L"ChromeSSPDF",  // PDF ProgID prefix.
        .pdf_prog_id_description =
            L"Chrome Canary PDF Document",  // PDF ProgID description.
        .active_setup_guid =
            L"{4ea16ac7-fd5a-47c3-875b-dbf4a2008c20}",  // Active Setup
                                                        // GUID.
        .toast_activator_clsid = {0xFA372A6E,
                                  0x149F,
                                  0x4E95,
                                  {0x83, 0x2D, 0x8F, 0x69, 0x8D, 0x40, 0xAD,
                                   0x7F}},  // Toast Activator CLSID.
        .elevator_clsid = {0x704C2872,
                           0x2049,
                           0x435E,
                           {0xA4, 0x69, 0xA, 0x53, 0x43, 0x13, 0xC4,
                            0x2B}},  // Elevator CLSID.
        .elevator_iid = {0xff672e9f,
                         0x994,
                         0x4322,
                         {0x81, 0xe5, 0x3a, 0x5a, 0x97, 0x46, 0x14,
                          0xa}},  // IElevator IID and TypeLib
        // {FF672E9F-0994-4322-81E5-3A5A9746140A}.
        .old_elevator_iids = {},
        .tracing_service_clsid = {0x93010ef4,
                                  0x940e,
                                  0x4b87,
                                  {0x8d, 0x42, 0x40, 0x6b, 0xb1, 0xc8, 0x78,
                                   0xaf}},  // SystemTraceSession CLSID.
        // {93010EF4-940E-4B87-8D42-406BB1C878AF}.
        .tracing_service_iid = {0xf1c4b1d8,
                                0xb1f8,
                                0x48bb,
                                {0xae, 0x0f, 0xcf, 0xc9, 0x55, 0x8a, 0x60,
                                 0x3c}},  // ISystemTraceSessionChromeCanary IID
                                          // and TypeLib
        .old_tracing_service_iids = kOldTracingServiceIidsSxS,
        .default_channel_name = L"canary",  // Forced channel name.
        .channel_strategy = ChannelStrategy::FIXED,
        .supports_system_level =
            false,  // Does not support system-level installs.
        .supports_set_as_default_browser =
            false,  // Does not support in-product set as default browser
                    // UX.
        .app_icon_resource_index =
            icon_resources::kSxSApplicationIndex,  // App icon resource
                                                   // index.
        .app_icon_resource_id = IDR_SXS,           // App icon resource id.
        // Using Canary icon instead of html/pdf-specific icons.
        .html_doc_icon_resource_index =
            icon_resources::kSxSApplicationIndex,  // HTML doc icon resource
                                                   // index.
        .pdf_doc_icon_resource_index =
            icon_resources::kSxSApplicationIndex,  // PDF doc icon resource
                                                   // index.
        .sandbox_sid_prefix =
            L"S-1-15-2-3251537155-1984446955-2931258699-841473695-"
            L"1938553385-"
            L"924012150-",  // App container sid prefix for sandbox.
    },
});

}  // namespace install_static

#endif  // CHROME_INSTALL_STATIC_GOOGLE_CHROME_INSTALL_MODES_H_
