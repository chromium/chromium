// Copyright 2017 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/zucchini/element_detection.h"

#include <stddef.h>
#include <stdint.h>

#include <algorithm>
#include <array>
#include <memory>
#include <optional>
#include <utility>

#include "base/check.h"
#include "base/compiler_specific.h"
#include "base/containers/span.h"
#include "base/functional/callback.h"
#include "base/numerics/safe_conversions.h"
#include "components/zucchini/buffer_view.h"
#include "components/zucchini/buildflags.h"
#include "components/zucchini/disassembler.h"
#include "components/zucchini/disassembler_no_op.h"
#include "components/zucchini/image_utils.h"
#include "components/zucchini/version_info.h"

#if BUILDFLAG(ENABLE_DEX)
#include "components/zucchini/disassembler_dex.h"
#endif  // BUILDFLAG(ENABLE_DEX)

#if BUILDFLAG(ENABLE_ELF)
#include "components/zucchini/disassembler_elf.h"
#endif  // BUILDFLAG(ENABLE_ELF)

#if BUILDFLAG(ENABLE_WIN)
#include "components/zucchini/disassembler_win32.h"
#endif  // BUILDFLAG(ENABLE_WIN)

#if BUILDFLAG(ENABLE_ZTF)
#include "components/zucchini/disassembler_ztf.h"
#endif  // BUILDFLAG(ENABLE_ZTF)

namespace zucchini {

namespace {

// Impose a minimal program size to eliminate pathological cases.
constexpr size_t kMinProgramSize = 16;

}  // namespace

/******** Utility Functions ********/

// Keep in sync with MakeDisassemblerOfType().
base::span<const DisassemblerVersionInfo> GetSupportedDisassemblers() {
  // DisassemblerNoOp::GetExeTypeString() returns "(Unknown)" for fallback
  // detection output; use a clearer label for -info.
  static constexpr auto kDisassemblers =
      std::to_array<DisassemblerVersionInfo>({
          {kExeTypeNoOp, "No-op (raw)", DisassemblerNoOp::kVersion},
#if BUILDFLAG(ENABLE_WIN)
          {kExeTypeWin32X86, Win32X86Traits::kExeTypeString,
           DisassemblerWin32X86::kVersion},
          {kExeTypeWin32X64, Win32X64Traits::kExeTypeString,
           DisassemblerWin32X64::kVersion},
#endif  // BUILDFLAG(ENABLE_WIN)
#if BUILDFLAG(ENABLE_ELF)
          {kExeTypeElfX86, Elf32IntelTraits::kExeTypeString,
           DisassemblerElfX86::kVersion},
          {kExeTypeElfX64, Elf64IntelTraits::kExeTypeString,
           DisassemblerElfX64::kVersion},
          {kExeTypeElfAArch32, ElfAArch32Traits::kExeTypeString,
           DisassemblerElfAArch32::kVersion},
          {kExeTypeElfAArch64, ElfAArch64Traits::kExeTypeString,
           DisassemblerElfAArch64::kVersion},
#endif  // BUILDFLAG(ENABLE_ELF)
#if BUILDFLAG(ENABLE_DEX)
          {kExeTypeDex, DisassemblerDex::kExeTypeString,
           DisassemblerDex::kVersion},
#endif  // BUILDFLAG(ENABLE_DEX)
#if BUILDFLAG(ENABLE_ZTF)
          {kExeTypeZtf, DisassemblerZtf::kExeTypeString,
           DisassemblerZtf::kVersion},
#endif  // BUILDFLAG(ENABLE_ZTF)
      });
  return base::span<const DisassemblerVersionInfo>(kDisassemblers);
}

std::unique_ptr<Disassembler> MakeDisassemblerWithoutFallback(
    ConstBufferView image) {
#if BUILDFLAG(ENABLE_WIN)
  if (DisassemblerWin32X86::QuickDetect(image)) {
    auto disasm = Disassembler::Make<DisassemblerWin32X86>(image);
    if (disasm && disasm->size() >= kMinProgramSize) {
      return disasm;
    }
  }

  if (DisassemblerWin32X64::QuickDetect(image)) {
    auto disasm = Disassembler::Make<DisassemblerWin32X64>(image);
    if (disasm && disasm->size() >= kMinProgramSize) {
      return disasm;
    }
  }
#endif  // BUILDFLAG(ENABLE_WIN)

#if BUILDFLAG(ENABLE_ELF)
  if (DisassemblerElfX86::QuickDetect(image)) {
    auto disasm = Disassembler::Make<DisassemblerElfX86>(image);
    if (disasm && disasm->size() >= kMinProgramSize) {
      return disasm;
    }
  }

  if (DisassemblerElfX64::QuickDetect(image)) {
    auto disasm = Disassembler::Make<DisassemblerElfX64>(image);
    if (disasm && disasm->size() >= kMinProgramSize) {
      return disasm;
    }
  }

  if (DisassemblerElfAArch32::QuickDetect(image)) {
    auto disasm = Disassembler::Make<DisassemblerElfAArch32>(image);
    if (disasm && disasm->size() >= kMinProgramSize) {
      return disasm;
    }
  }

  if (DisassemblerElfAArch64::QuickDetect(image)) {
    auto disasm = Disassembler::Make<DisassemblerElfAArch64>(image);
    if (disasm && disasm->size() >= kMinProgramSize) {
      return disasm;
    }
  }
#endif  // BUILDFLAG(ENABLE_ELF)

#if BUILDFLAG(ENABLE_DEX)
  if (DisassemblerDex::QuickDetect(image)) {
    auto disasm = Disassembler::Make<DisassemblerDex>(image);
    if (disasm && disasm->size() >= kMinProgramSize) {
      return disasm;
    }
  }
#endif  // BUILDFLAG(ENABLE_DEX)

#if BUILDFLAG(ENABLE_ZTF)
  if (DisassemblerZtf::QuickDetect(image)) {
    // This disallows very short examples like "ZTxtxtZ\n" in ensemble patching.
    auto disasm = Disassembler::Make<DisassemblerZtf>(image);
    if (disasm && disasm->size() >= kMinProgramSize) {
      return disasm;
    }
  }
#endif  // BUILDFLAG(ENABLE_ZTF)

  return nullptr;
}

// Keep in sync with GetSupportedDisassemblers().
std::unique_ptr<Disassembler> MakeDisassemblerOfType(ConstBufferView image,
                                                     ExecutableType exe_type) {
  switch (exe_type) {
#if BUILDFLAG(ENABLE_WIN)
    case kExeTypeWin32X86:
      return Disassembler::Make<DisassemblerWin32X86>(image);
    case kExeTypeWin32X64:
      return Disassembler::Make<DisassemblerWin32X64>(image);
#endif  // BUILDFLAG(ENABLE_WIN)
#if BUILDFLAG(ENABLE_ELF)
    case kExeTypeElfX86:
      return Disassembler::Make<DisassemblerElfX86>(image);
    case kExeTypeElfX64:
      return Disassembler::Make<DisassemblerElfX64>(image);
    case kExeTypeElfAArch32:
      return Disassembler::Make<DisassemblerElfAArch32>(image);
    case kExeTypeElfAArch64:
      return Disassembler::Make<DisassemblerElfAArch64>(image);
#endif  // BUILDFLAG(ENABLE_ELF)
#if BUILDFLAG(ENABLE_DEX)
    case kExeTypeDex:
      return Disassembler::Make<DisassemblerDex>(image);
#endif  // BUILDFLAG(ENABLE_DEX)
#if BUILDFLAG(ENABLE_ZTF)
    case kExeTypeZtf:
      return Disassembler::Make<DisassemblerZtf>(image);
#endif  // BUILDFLAG(ENABLE_ZTF)
    case kExeTypeNoOp:
      return Disassembler::Make<DisassemblerNoOp>(image);
    default:
      // If an architecture is disabled then null is handled gracefully.
      return nullptr;
  }
}

uint16_t DisassemblerVersionOfType(ExecutableType exe_type) {
  for (const DisassemblerVersionInfo& info : GetSupportedDisassemblers()) {
    if (info.exe_type == exe_type) {
      return info.version;
    }
  }
  // If an architecture is disabled then kInvalidVersion is handled gracefully.
  return kInvalidVersion;
}

std::optional<Element> DetectElementFromDisassembler(ConstBufferView image) {
  std::unique_ptr<Disassembler> disasm = MakeDisassemblerWithoutFallback(image);
  if (disasm) {
    return Element({0, disasm->size()}, disasm->GetExeType());
  }
  return std::nullopt;
}

/******** ElementFinder ********/

ElementFinder::ElementFinder(ConstBufferView image,
                             ElementDetector detector,
                             offset_t init_pos)
    // Images larger than `kOffsetBound` are unsupported; scan nothing.
    : image_(image.size() > kOffsetBound ? ConstBufferView() : image),
      detector_(std::move(detector)),
      pos_(std::min(init_pos, base::checked_cast<offset_t>(image_.size()))) {}

ElementFinder::~ElementFinder() = default;

std::optional<Element> ElementFinder::GetNext() {
  for (; pos_ < image_.size(); ++pos_) {
    ConstBufferView test_image = ConstBufferView::FromRange(
        UNSAFE_TODO(image_.begin() + pos_), image_.end());
    std::optional<Element> element = detector_.Run(test_image);
    if (element) {
      // Defensive only. `DetectElementFromDisassembler()` always returns an
      // element with size in `[kMinProgramSize, test_image.size()]`. The CHECK
      // and `pos_ + offset_t{1}` below guard against misbehaving custom
      // detectors (out-of-bounds or zero-size elements).
      CHECK(element->FitsIn(test_image.size()));
      element->offset += pos_;
      pos_ = std::max(element->EndOffset(), pos_ + offset_t{1});
      return element;
    }
  }
  return std::nullopt;
}

}  // namespace zucchini
