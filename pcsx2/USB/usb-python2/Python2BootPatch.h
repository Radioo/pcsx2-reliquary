// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#include <array>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace Python2BootPatch
{
	static constexpr u32 SYSCALL_COUNT = 128;

	using SyscallTable = std::array<u32, SYSCALL_COUNT>;

	struct SyscallRestore
	{
		u32 address;
		u32 number;
		u32 handler;
		u32 kernel_handler;

		bool operator==(const SyscallRestore&) const = default;
	};

	std::vector<u32> FindPcbIdPrefixLoads(std::span<const u32> code, u8 prefix);
	std::vector<u32> FindCalledPcbIdPrefixLoads(std::span<const u32> ram, u8 prefix);
	bool ApplyPcbId(u8 prefix);

	std::optional<SyscallTable> ReadSyscallTable(std::span<const u32> ram);
	std::vector<SyscallRestore> FindCodeEngineSyscalls(std::span<const u32> ram, const SyscallTable& at_last_program_start);
	struct LoaderSplash
	{
		u32 show_call;
		u32 hold_call;

		bool operator==(const LoaderSplash&) const = default;
	};

	std::vector<LoaderSplash> FindLoaderSplash(std::span<const u32> ram);
	struct AtaIdentifyRestore
	{
		u32 call_address;
		u32 identify_function;

		bool operator==(const AtaIdentifyRestore&) const = default;
	};

	std::optional<AtaIdentifyRestore> FindDisabledAtaIdentify(std::span<const u32> module, u32 module_address);
	void OnProgramStart();
	void OnIopLibraryRegistered(std::string_view library, u32 export_table);
}
