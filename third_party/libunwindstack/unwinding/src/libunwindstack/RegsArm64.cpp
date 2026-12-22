/*
 * Copyright (C) 2016 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <stdint.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/ptrace.h>
#include <sys/uio.h>

#include <functional>

#if defined(__BIONIC__) && !defined(__ANDROID_NDK__)
#include <bionic/pac.h>
#endif

#include <unwindstack/Elf.h>
#include <unwindstack/MachineArm64.h>
#include <unwindstack/MapInfo.h>
#include <unwindstack/Memory.h>
#include <unwindstack/RegsArm64.h>
#include <unwindstack/UcontextArm64.h>
#include <unwindstack/UserArm64.h>

namespace unwindstack {

RegsArm64::RegsArm64()
    : RegsImpl<uint64_t>(ARM64_REG_LAST, ARM64_ALL_REG_LAST,
                         Location(LOCATION_REGISTER, ARM64_REG_LR)) {}

ArchEnum RegsArm64::Arch() const {
  return ARCH_ARM64;
}

uint64_t RegsArm64::pc() const {
  return regs_[ARM64_REG_PC];
}

uint64_t RegsArm64::sp() const {
  return regs_[ARM64_REG_SP];
}

static uint64_t strip_pac(uint64_t pc, uint64_t mask) {
  // If the target is aarch64 then the return address may have been
  // signed using the Armv8.3-A Pointer Authentication extension. The
  // original return address can be restored by stripping out the
  // authentication code using a mask or xpaclri. xpaclri is a NOP on
  // pre-Armv8.3-A architectures.
  if (mask) {
    pc &= ~mask;
  } else {
#if defined(__BIONIC__) && !defined(__ANDROID_NDK__)
    pc = __bionic_clear_pac_bits(pc);
#endif
  }
  return pc;
}

void RegsArm64::set_pc(uint64_t pc) {
  if ((0 != pc) && IsRASigned()) {
    pc = strip_pac(pc, pac_mask_);
  }
  regs_[ARM64_REG_PC] = pc;
}

void RegsArm64::set_sp(uint64_t sp) {
  regs_[ARM64_REG_SP] = sp;
}

void RegsArm64::set_vg(uint64_t vg) {
  regs_[ARM64_REG_VG] = vg;
}

void RegsArm64::fallback_pc() {
  // As a last resort, try stripping the PC of the pointer
  // authentication code.
  regs_[ARM64_REG_PC] = strip_pac(regs_[ARM64_REG_PC], pac_mask_);
}

bool RegsArm64::SetPcFromReturnAddress(Memory*) {
  uint64_t lr = regs_[ARM64_REG_LR];
  if (regs_[ARM64_REG_PC] == lr) {
    return false;
  }

  regs_[ARM64_REG_PC] = lr;
  return true;
}

void RegsArm64::IterateRegisters(std::function<void(const char*, uint64_t)> fn) const {
  fn("x0", regs_[ARM64_REG_R0]);
  fn("x1", regs_[ARM64_REG_R1]);
  fn("x2", regs_[ARM64_REG_R2]);
  fn("x3", regs_[ARM64_REG_R3]);
  fn("x4", regs_[ARM64_REG_R4]);
  fn("x5", regs_[ARM64_REG_R5]);
  fn("x6", regs_[ARM64_REG_R6]);
  fn("x7", regs_[ARM64_REG_R7]);
  fn("x8", regs_[ARM64_REG_R8]);
  fn("x9", regs_[ARM64_REG_R9]);
  fn("x10", regs_[ARM64_REG_R10]);
  fn("x11", regs_[ARM64_REG_R11]);
  fn("x12", regs_[ARM64_REG_R12]);
  fn("x13", regs_[ARM64_REG_R13]);
  fn("x14", regs_[ARM64_REG_R14]);
  fn("x15", regs_[ARM64_REG_R15]);
  fn("x16", regs_[ARM64_REG_R16]);
  fn("x17", regs_[ARM64_REG_R17]);
  fn("x18", regs_[ARM64_REG_R18]);
  fn("x19", regs_[ARM64_REG_R19]);
  fn("x20", regs_[ARM64_REG_R20]);
  fn("x21", regs_[ARM64_REG_R21]);
  fn("x22", regs_[ARM64_REG_R22]);
  fn("x23", regs_[ARM64_REG_R23]);
  fn("x24", regs_[ARM64_REG_R24]);
  fn("x25", regs_[ARM64_REG_R25]);
  fn("x26", regs_[ARM64_REG_R26]);
  fn("x27", regs_[ARM64_REG_R27]);
  fn("x28", regs_[ARM64_REG_R28]);
  fn("x29", regs_[ARM64_REG_R29]);
  fn("lr", regs_[ARM64_REG_LR]);
  fn("sp", regs_[ARM64_REG_SP]);
  fn("pc", regs_[ARM64_REG_PC]);
  fn("pst", regs_[ARM64_REG_PSTATE]);
  // Extra registers
  fn("esr", regs_[ARM64_REG_ESR]);
  fn("vg", regs_[ARM64_REG_VG]);
}

// Musl doesn't have this defined yet.
#if !defined(NT_ARM_SSVE)
#define NT_ARM_SSVE 0x40b
#endif

uint64_t RegsArm64::GetVgFromLocal() {
  int value = prctl(PR_SVE_GET_VL);
  if (value != -1) {
    return value / 8;
  }
  value = prctl(PR_SME_GET_VL);
  if (value == -1) {
    return 0;
  }
  return value / 8;
}

uint64_t RegsArm64::GetVgFromRemote(pid_t pid) {
  arm64_user_sve_header header;
  iovec io = {.iov_base = &header, .iov_len = sizeof(header)};
  if (ptrace(PTRACE_GETREGSET, pid, NT_ARM_SVE, reinterpret_cast<void*>(&io)) != -1) {
    // SVE registers are only active if the size of the response is greater than the size of the
    // header.
    if (header.size > sizeof(header)) {
      return header.vl / 8;
    }
  }

  // It's possible to have SVE not supported while SSVE is supported, so we have
  // to check both independently.
  io = {.iov_base = &header, .iov_len = sizeof(header)};
  if (ptrace(PTRACE_GETREGSET, pid, NT_ARM_SSVE, reinterpret_cast<void*>(&io)) != -1) {
    // Streaming SVE registers are only active if the size of the response is greater than the size
    // of the header.
    if (header.size > sizeof(header)) {
      return header.vl / 8;
    }
  }

  // This can happen if the device doesn't support SVE.
  return 0;
}

Regs* RegsArm64::Read(const void* remote_data, pid_t pid) {
  const arm64_user_regs* user = reinterpret_cast<const arm64_user_regs*>(remote_data);

  RegsArm64* regs = new RegsArm64();
  memcpy(regs->RawData(), &user->regs[0], sizeof(user->regs));
  if (pid != -1) {
    regs->regs_[ARM64_REG_VG] = GetVgFromRemote(pid);
  }
  return regs;
}

Regs* RegsArm64::CreateFromUcontext(void* ucontext) {
  // Get the normal aarch64 registers.
  arm64_ucontext_t* arm64_ucontext = reinterpret_cast<arm64_ucontext_t*>(ucontext);
  RegsArm64* regs = new RegsArm64();
  memcpy(regs->RawData(), &arm64_ucontext->uc_mcontext.regs[0],
         sizeof(arm64_ucontext->uc_mcontext.regs));

  // The reserved part of the mcontext contains extra information.
  uint64_t ctx = reinterpret_cast<uint64_t>(arm64_ucontext->uc_mcontext.reserved);
  uint64_t max_ctx_value = ctx + sizeof(arm64_ucontext->uc_mcontext.reserved);
  while ((ctx + sizeof(arm64_ctx)) <= max_ctx_value) {
    arm64_ctx* ctx_ptr = reinterpret_cast<arm64_ctx*>(ctx);
    if (ctx_ptr->size == 0) {
      break;
    }
    if (ctx_ptr->magic == kArm64EsrMagic) {
      if ((ctx + sizeof(arm64_esr_ctx)) > max_ctx_value) {
        break;
      }
      regs->regs_[ARM64_REG_ESR] = reinterpret_cast<arm64_esr_ctx*>(ctx_ptr)->esr;
    } else if (ctx_ptr->magic == kArm64SveMagic) {
      if ((ctx + sizeof(arm64_sve_ctx)) > max_ctx_value) {
        break;
      }
      regs->regs_[ARM64_REG_VG] = reinterpret_cast<arm64_sve_ctx*>(ctx_ptr)->vl / 8;
    } else if (ctx_ptr->magic == kArm64ExtraMagic) {
      // An extra_context entry is present if the reserved space is actually larger than 4096 bytes.
      // This can happen if the SVE register sizes are larger than 512 bits, where the
      // SVE_context entry wouldn't fit into the default 4096 byte reserved space. In this case,
      // scan through what fits in the original 4096 byte space which should include the VG size.
      ctx += ctx_ptr->size;
      if (ctx + sizeof(arm64_ctx) > max_ctx_value) {
        break;
      }
      // A null header must follow the extra_context entry.
      ctx_ptr = reinterpret_cast<arm64_ctx*>(ctx);
      if (ctx_ptr->magic != 0 || ctx_ptr->size != 0) {
        break;
      }

      // Iterate through the extra context data entries only looking for the SVE context.
      ctx = __builtin_align_up(ctx + sizeof(arm64_ctx), 16);
      while ((ctx + sizeof(arm64_ctx)) <= max_ctx_value) {
        arm64_ctx* ctx_ptr = reinterpret_cast<arm64_ctx*>(ctx);
        if (ctx_ptr->magic == kArm64SveMagic) {
          if ((ctx + sizeof(arm64_sve_ctx)) > max_ctx_value) {
            break;
          }
          regs->regs_[ARM64_REG_VG] = reinterpret_cast<arm64_sve_ctx*>(ctx_ptr)->vl / 8;
          break;
        } else if (ctx_ptr->size == 0) {
          break;
        }
        ctx += ctx_ptr->size;
      }
      break;
    }
    ctx += ctx_ptr->size;
  }
  return regs;
}

bool RegsArm64::StepIfSignalHandler(uint64_t elf_offset, Elf* elf, Memory* process_memory) {
  // Read from elf memory since it is usually more expensive to read from
  // process memory.
  uint64_t data;
  if (!elf->memory()->ReadFully(elf_offset, &data, sizeof(data))) {
    return false;
  }

  // Look for the kernel sigreturn function.
  // __kernel_rt_sigreturn:
  // 0xd2801168     mov x8, #0x8b
  // 0xd4000001     svc #0x0
  if (data != 0xd4000001d2801168ULL) {
    return false;
  }

  // SP + sizeof(siginfo_t) + uc_mcontext offset + X0 offset.
  if (!process_memory->ReadFully(regs_[ARM64_REG_SP] + 0x80 + 0xb0 + 0x08, regs_.data(),
                                 sizeof(uint64_t) * (ARM64_REG_PSTATE + 1))) {
    return false;
  }
  return true;
}

void RegsArm64::ResetPseudoRegisters(void) {
  // DWARF for AArch64 says RA_SIGN_STATE should be initialized to 0.
  pseudo_regs_[ARM64_PREG_RA_SIGN_STATE] = 0;
}

bool RegsArm64::SetPseudoRegister(uint16_t id, uint64_t value) {
  if (id >= ARM64_PREG_LAST) return false;

  pseudo_regs_[id] = value;
  return true;
}

bool RegsArm64::GetPseudoRegister(uint16_t id, uint64_t* value) const {
  if (id >= ARM64_PREG_LAST) return false;

  *value = pseudo_regs_[id];
  return true;
}

bool RegsArm64::IsRASigned() const {
  return pseudo_regs_[ARM64_PREG_RA_SIGN_STATE] != 0;
}

void RegsArm64::SetPACMask(uint64_t mask) {
  pac_mask_ = mask;
}

Regs* RegsArm64::Clone() const {
  return new RegsArm64(*this);
}

uint16_t RegsArm64::Convert(uint16_t reg) const {
  if (reg == kDwarfVGReg) return ARM64_REG_VG;
  if (reg >= ARM64_REG_LAST) return ARM64_ALL_REG_LAST;
  return reg;
}

}  // namespace unwindstack
