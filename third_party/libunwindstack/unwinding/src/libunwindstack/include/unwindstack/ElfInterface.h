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

#pragma once

#include <elf.h>
#include <stdint.h>

#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include <unwindstack/DwarfSection.h>
#include <unwindstack/Error.h>
#include <unwindstack/SharedString.h>

namespace unwindstack {

// Forward declarations.
class Memory;
class Regs;
class Symbols;

struct LoadInfo {
  uint64_t offset = 0;
  uint64_t table_offset = 0;
  size_t table_size = 0;
};

struct SectionInfo {
  uint64_t offset = 0;
  uint64_t size = 0;
  uint64_t flags = 0;
  int64_t bias = 0;
};

enum : uint8_t {
  SONAME_UNKNOWN = 0,
  SONAME_VALID,
  SONAME_INVALID,
};

struct ElfTypes32 {
  using AddressType = uint32_t;
  using Chdr = Elf32_Chdr;
  using Dyn = Elf32_Dyn;
  using Ehdr = Elf32_Ehdr;
  using Nhdr = Elf32_Nhdr;
  using Phdr = Elf32_Phdr;
  using Shdr = Elf32_Shdr;
  using Sym = Elf32_Sym;
};

struct ElfTypes64 {
  using AddressType = uint64_t;
  using Chdr = Elf64_Chdr;
  using Dyn = Elf64_Dyn;
  using Ehdr = Elf64_Ehdr;
  using Nhdr = Elf64_Nhdr;
  using Phdr = Elf64_Phdr;
  using Shdr = Elf64_Shdr;
  using Sym = Elf64_Sym;
};

class ElfInterface {
 public:
  explicit ElfInterface(std::shared_ptr<Memory>& memory);
  virtual ~ElfInterface();

  ElfInterface(const ElfInterface&) = delete;
  ElfInterface& operator=(const ElfInterface&) = delete;
  ElfInterface(ElfInterface&&) = delete;
  ElfInterface& operator=(ElfInterface&&) = delete;

  virtual bool Init(int64_t* load_bias) = 0;

  virtual void InitHeaders() = 0;

  [[nodiscard]] virtual std::string GetSoname() = 0;

  virtual bool GetFunctionName(uint64_t addr, SharedString* name, uint64_t* offset) const = 0;

  [[nodiscard]] virtual bool GetGlobalVariable(const std::string& name,
                                               uint64_t* memory_address) const = 0;

  [[nodiscard]] virtual std::string GetBuildID() const = 0;

  [[nodiscard]] virtual bool Step(uint64_t rel_pc, Regs* regs, Memory* process_memory,
                                  bool* finished, bool* is_signal_frame);

  [[nodiscard]] virtual bool IsValidPc(uint64_t pc) const;

  [[nodiscard]] bool GetTextRange(uint64_t* addr, uint64_t* size) const;

  [[nodiscard]] std::shared_ptr<Memory> CreateGnuDebugdataMemory();

  [[nodiscard]] std::shared_ptr<Memory> memory() const { return memory_; }

  const std::unordered_map<uint64_t, LoadInfo>& pt_loads() const [[clang::lifetimebound]] {
    return pt_loads_;
  }

  void SetGnuDebugdataInterface(ElfInterface* interface) { gnu_debugdata_interface_ = interface; }

  [[nodiscard]] uint64_t dynamic_offset() const { return dynamic_offset_; }
  [[nodiscard]] uint64_t dynamic_vaddr_start() const { return dynamic_vaddr_start_; }
  [[nodiscard]] uint64_t dynamic_vaddr_end() const { return dynamic_vaddr_end_; }

  [[nodiscard]] uint64_t data_offset() const { return data_offset_; }
  [[nodiscard]] uint64_t data_vaddr_start() const { return data_vaddr_start_; }
  [[nodiscard]] uint64_t data_vaddr_end() const { return data_vaddr_end_; }

  const SectionInfo& eh_frame_hdr_info() const [[clang::lifetimebound]] {
    return eh_frame_hdr_info_;
  }
  const SectionInfo& eh_frame_info() const [[clang::lifetimebound]] { return eh_frame_info_; }
  const SectionInfo& debug_frame_info() const [[clang::lifetimebound]] { return debug_frame_info_; }

  [[nodiscard]] uint64_t gnu_debugdata_offset() const { return gnu_debugdata_offset_; }
  [[nodiscard]] uint64_t gnu_debugdata_size() const { return gnu_debugdata_size_; }

  [[nodiscard]] uint64_t gnu_build_id_offset() const { return gnu_build_id_offset_; }
  [[nodiscard]] uint64_t gnu_build_id_size() const { return gnu_build_id_size_; }

  const DwarfSection* eh_frame() const [[clang::lifetimebound]] { return eh_frame_.get(); }
  DwarfSection* eh_frame() [[clang::lifetimebound]] { return eh_frame_.get(); }
  const DwarfSection* debug_frame() const [[clang::lifetimebound]] { return debug_frame_.get(); }
  DwarfSection* debug_frame() [[clang::lifetimebound]] { return debug_frame_.get(); }

  const ErrorData& last_error() const [[clang::lifetimebound]] { return last_error_; }
  [[nodiscard]] ErrorCode LastErrorCode() const { return last_error_.code; }
  [[nodiscard]] uint64_t LastErrorAddress() const { return last_error_.address; }

  template <typename EhdrType, typename PhdrType>
  [[nodiscard]] static int64_t GetLoadBias(Memory* memory);

  template <typename EhdrType, typename ShdrType, typename NhdrType>
  [[nodiscard]] static std::string ReadBuildIDFromMemory(Memory* memory);

 protected:
  virtual void HandleUnknownType(uint32_t, uint64_t, uint64_t) {}

  std::shared_ptr<Memory> memory_;
  std::unordered_map<uint64_t, LoadInfo> pt_loads_;

  // Stored elf data.
  uint64_t dynamic_offset_ = 0;
  uint64_t dynamic_vaddr_start_ = 0;
  uint64_t dynamic_vaddr_end_ = 0;

  uint64_t data_offset_ = 0;
  uint64_t data_vaddr_start_ = 0;
  uint64_t data_vaddr_end_ = 0;

  SectionInfo eh_frame_hdr_info_ = {};
  SectionInfo eh_frame_info_ = {};
  SectionInfo debug_frame_info_ = {};

  uint64_t gnu_debugdata_offset_ = 0;
  uint64_t gnu_debugdata_size_ = 0;

  uint64_t gnu_build_id_offset_ = 0;
  uint64_t gnu_build_id_size_ = 0;

  uint64_t text_addr_ = 0;
  uint64_t text_size_ = 0;

  uint8_t soname_type_ = SONAME_UNKNOWN;
  std::string soname_;

  ErrorData last_error_{ERROR_NONE, 0};

  std::unique_ptr<DwarfSection> eh_frame_;
  std::unique_ptr<DwarfSection> debug_frame_;
  // The Elf object owns the gnu_debugdata interface object.
  ElfInterface* gnu_debugdata_interface_ = nullptr;

  std::vector<std::unique_ptr<Symbols>> symbols_;
  std::vector<std::pair<uint64_t, uint64_t>> strtabs_;
};

template <typename ElfTypes>
class ElfInterfaceImpl : public ElfInterface {
 public:
  using AddressType = typename ElfTypes::AddressType;
  using ChdrType = typename ElfTypes::Chdr;
  using DynType = typename ElfTypes::Dyn;
  using EhdrType = typename ElfTypes::Ehdr;
  using NhdrType = typename ElfTypes::Nhdr;
  using PhdrType = typename ElfTypes::Phdr;
  using ShdrType = typename ElfTypes::Shdr;
  using SymType = typename ElfTypes::Sym;

  ElfInterfaceImpl(std::shared_ptr<Memory>& memory) : ElfInterface(memory) {}
  virtual ~ElfInterfaceImpl() = default;

  bool Init(int64_t* load_bias) override { return ReadAllHeaders(load_bias); }

  void InitHeaders() override;

  [[nodiscard]] std::string GetSoname() override;

  bool GetFunctionName(uint64_t addr, SharedString* name, uint64_t* func_offset) const override;

  [[nodiscard]] bool GetGlobalVariable(const std::string& name,
                                       uint64_t* memory_address) const override;

  [[nodiscard]] std::string GetBuildID() const override { return ReadBuildID(); }

  static void GetMaxSize(Memory* memory, uint64_t* size);

 protected:
  [[nodiscard]] bool ReadAllHeaders(int64_t* load_bias);

  void ReadProgramHeaders(const EhdrType& ehdr, int64_t* load_bias);

  void ReadSectionHeaders(const EhdrType& ehdr);

  [[nodiscard]] std::string ReadBuildID() const;
};

using ElfInterface32 = ElfInterfaceImpl<ElfTypes32>;
using ElfInterface64 = ElfInterfaceImpl<ElfTypes64>;

}  // namespace unwindstack
