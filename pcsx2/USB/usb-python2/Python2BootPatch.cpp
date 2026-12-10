// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "USB/usb-python2/Python2BootPatch.h"

#include "USB/usb-python2/Python2Dongle.h"

#include "DebugTools/BiosDebugData.h"
#include "IopMem.h"
#include "Memory.h"
#include "common/Console.h"

#include <algorithm>
#include <array>

namespace
{
	constexpr u32 OPCODE_JAL = 0x03;
	constexpr u32 OPCODE_BEQ = 0x04;
	constexpr u32 OPCODE_ADDIU = 0x09;
	constexpr u32 OPCODE_SLTI = 0x0a;
	constexpr u32 OPCODE_ORI = 0x0d;
	constexpr u32 OPCODE_LUI = 0x0f;
	constexpr u32 OPCODE_LW = 0x23;
	constexpr u32 OPCODE_SB = 0x28;
	constexpr u32 OPCODE_SW = 0x2b;
	constexpr u32 REGISTER_ZERO = 0;
	constexpr u32 REGISTER_V0 = 2;
	constexpr u32 REGISTER_A0 = 4;
	constexpr u32 REGISTER_A1 = 5;
	constexpr u32 REGISTER_K0 = 26;
	constexpr u32 REGISTER_SP = 29;
	constexpr u32 IMMEDIATE_MASK = 0xffff;
	constexpr u32 JUMP_TARGET_MASK = 0x03ffffff;
	constexpr u32 PREFIX_STORE_WINDOW = 16;
	constexpr u32 HEADER_STORE_WINDOW = 24;
	constexpr u32 HEX_LOOP_WINDOW = 48;
	constexpr u32 HEX_DIGIT_BASE = 0x30;
	constexpr u32 HEX_LETTER_BASE = 0x37;
	constexpr u32 HEX_DIGIT_LIMIT = 0x0a;
	constexpr u32 FUNCTION_SEARCH_WINDOW = 1024;
	constexpr u32 SYSCALL_DISPATCH_HIGH = 0x2f0 / sizeof(u32);
	constexpr u32 SYSCALL_DISPATCH_LOW = 0x2f8 / sizeof(u32);
	constexpr u32 SETUP_THREAD = 60;
	constexpr u32 LOAD_SETUP_THREAD_NUMBER = 0x2404003c;
	constexpr u32 ENGINE_INSTALLER_WINDOW = 32;
	constexpr u32 PHYSICAL_MASK = 0x1fffffff;
	constexpr u32 KERNEL_START = 0x80000000;
	constexpr u32 KERNEL_END = 0x80080000;
	constexpr u32 NOP = 0;
	constexpr u32 JUMP_RETURN = 0x03e00008;
	constexpr std::array<u32, 2> PNG_SIGNATURE = {0x474e5089, 0x0a1a0a0d};
	constexpr u32 ADDRESS_PAIR_WINDOW = 8;
	constexpr u32 SPLASH_HOLD_WINDOW = 12;
	constexpr u32 SLEEP_FUNCTION_WINDOW = 64;
	constexpr u32 TIMER_TICKS_PER_SECOND = 576000;
	constexpr std::string_view ATA_LIBRARY = "atad";
	constexpr u32 LOAD_SCE_COMMAND = 0x2402008e;
	constexpr u32 LOAD_IDENTIFY_FEATURE = 0x240600ec;
	constexpr u32 IDENTIFY_ARGUMENT_WINDOW = 8;
	constexpr std::string_view GENUINE_HDD_ERROR = "This is not SCE genuine Hdd";
	constexpr u32 ERROR_BRANCH_WINDOW = 4;
	constexpr u32 IDENTIFY_CALL_BEFORE_BRANCH = 2;

	std::optional<Python2BootPatch::SyscallTable> s_syscalls_at_last_program_start;

	u32 Opcode(u32 word) { return word >> 26; }
	u32 Rs(u32 word) { return (word >> 21) & 0x1f; }
	u32 Rt(u32 word) { return (word >> 16) & 0x1f; }
	u32 Immediate(u32 word) { return word & IMMEDIATE_MASK; }
	s32 SignedImmediate(u32 word) { return static_cast<s16>(Immediate(word)); }
	u32 Physical(u32 address) { return address & PHYSICAL_MASK; }
	bool IsKernelHandler(u32 address) { return address >= KERNEL_START && address < KERNEL_END; }

	bool IsImmediateOp(u32 word, u32 opcode, u32 immediate)
	{
		return Opcode(word) == opcode && Immediate(word) == immediate;
	}

	bool IsStackByteStore(u32 word, u32 offset)
	{
		return Opcode(word) == OPCODE_SB && Rs(word) == REGISTER_SP && Immediate(word) == offset;
	}

	bool HasHexLoop(std::span<const u32> window)
	{
		const auto has = [&window](u32 opcode, u32 immediate) {
			return std::any_of(window.begin(), window.end(), [&](u32 word) { return IsImmediateOp(word, opcode, immediate); });
		};
		return has(OPCODE_ADDIU, HEX_DIGIT_BASE) && has(OPCODE_SLTI, HEX_DIGIT_LIMIT) && has(OPCODE_ADDIU, HEX_LETTER_BASE);
	}

	bool IsPcbIdPrefixLoad(std::span<const u32> code, u32 index)
	{
		const u32 word = code[index];
		if (Opcode(word) != OPCODE_ADDIU || Rs(word) != REGISTER_ZERO)
			return false;

		const std::span<const u32> after = code.subspan(index + 1);
		const std::span<const u32> prefix_window = after.first(std::min<size_t>(PREFIX_STORE_WINDOW, after.size()));
		const auto prefix_store = std::find_if(prefix_window.begin(), prefix_window.end(), [&](u32 candidate) {
			return Opcode(candidate) == OPCODE_SB && Rs(candidate) == REGISTER_SP && Rt(candidate) == Rt(word);
		});
		if (prefix_store == prefix_window.end() || Immediate(*prefix_store) == 0)
			return false;

		const u32 header_offset = Immediate(*prefix_store) - 1;
		const std::span<const u32> header_window = after.first(std::min<size_t>(HEADER_STORE_WINDOW, after.size()));
		if (std::none_of(header_window.begin(), header_window.end(), [&](u32 candidate) { return IsStackByteStore(candidate, header_offset); }))
			return false;

		return HasHexLoop(after.first(std::min<size_t>(HEX_LOOP_WINDOW, after.size())));
	}

	u32 WindowStart(u32 index, u32 window) { return index > window ? index - window : 0; }

	std::optional<u32> FindFunctionStart(std::span<const u32> ram, u32 index)
	{
		for (u32 candidate = index; candidate-- > WindowStart(index, FUNCTION_SEARCH_WINDOW);)
		{
			const u32 word = ram[candidate];
			if (Opcode(word) == OPCODE_ADDIU && Rs(word) == REGISTER_SP && Rt(word) == REGISTER_SP && SignedImmediate(word) < 0)
				return candidate;
		}
		return std::nullopt;
	}

	std::vector<u32> FindCallers(std::span<const u32> ram, u32 function)
	{
		const u32 call = (OPCODE_JAL << 26) | (function & JUMP_TARGET_MASK);
		std::vector<u32> out;
		for (u32 index = 0; index < ram.size(); index++)
		{
			if (ram[index] == call)
				out.push_back(index);
		}
		return out;
	}

	std::optional<u32> ReadHighLowPair(std::span<const u32> ram, u32 first, u32 low, u32 reg)
	{
		for (u32 high = low; high-- > first;)
		{
			if (Opcode(ram[high]) == OPCODE_LUI && Rt(ram[high]) == reg)
				return (Immediate(ram[high]) << 16) + SignedImmediate(ram[low]);
		}
		return std::nullopt;
	}

	std::optional<u32> FindSyscallTable(std::span<const u32> ram)
	{
		if (ram.size() <= SYSCALL_DISPATCH_LOW)
			return std::nullopt;

		const u32 high = ram[SYSCALL_DISPATCH_HIGH];
		const u32 low = ram[SYSCALL_DISPATCH_LOW];
		if (Opcode(high) != OPCODE_LUI || Rt(high) != REGISTER_K0 || Opcode(low) != OPCODE_LW || Rs(low) != REGISTER_K0 ||
			Rt(low) != REGISTER_K0)
			return std::nullopt;

		const u32 address = Physical((Immediate(high) << 16) + SignedImmediate(low));
		if (address % sizeof(u32) != 0 || address / sizeof(u32) + Python2BootPatch::SYSCALL_COUNT > ram.size())
			return std::nullopt;
		return address;
	}

	std::optional<u32> FindInstalledHandler(std::span<const u32> ram, u32 lookup)
	{
		const u32 end = std::min<u32>(lookup + ENGINE_INSTALLER_WINDOW, static_cast<u32>(ram.size()) - 1);
		bool saves_original = false;
		bool loads_number = false;
		std::optional<u32> handler;
		for (u32 index = lookup + 2; index < end; index++)
		{
			const u32 word = ram[index];
			saves_original |= Opcode(word) == OPCODE_SW && Rt(word) == REGISTER_V0;
			loads_number |= word == LOAD_SETUP_THREAD_NUMBER;
			if (Opcode(word) == OPCODE_ADDIU && Rs(word) == REGISTER_A1 && Rt(word) == REGISTER_A1)
				handler = ReadHighLowPair(ram, lookup + 2, index, REGISTER_A1);
			if (Opcode(word) == OPCODE_JAL)
			{
				if (saves_original && handler.has_value() && (loads_number || ram[index + 1] == LOAD_SETUP_THREAD_NUMBER))
					return Physical(*handler);
				return std::nullopt;
			}
		}
		return std::nullopt;
	}

	bool StartsWithPng(std::span<const u32> ram, u32 address)
	{
		const u32 index = Physical(address) / sizeof(u32);
		return address % sizeof(u32) == 0 && index + PNG_SIGNATURE.size() <= ram.size() &&
		       std::equal(PNG_SIGNATURE.begin(), PNG_SIGNATURE.end(), ram.begin() + index);
	}

	bool FormsPngAddress(std::span<const u32> ram, u32 index)
	{
		const u32 word = ram[index];
		if (Opcode(word) != OPCODE_ADDIU || Rs(word) == REGISTER_ZERO || Rs(word) == REGISTER_SP)
			return false;
		const std::optional<u32> address = ReadHighLowPair(ram, WindowStart(index, ADDRESS_PAIR_WINDOW), index, Rs(word));
		return address.has_value() && StartsWithPng(ram, *address);
	}

	bool LoadsTimerTicksPerSecond(std::span<const u32> ram, u32 index)
	{
		const u32 word = ram[index];
		if (Opcode(word) != OPCODE_ORI || Rs(word) != Rt(word) || Immediate(word) != (TIMER_TICKS_PER_SECOND & IMMEDIATE_MASK))
			return false;
		return std::any_of(ram.begin() + WindowStart(index, ADDRESS_PAIR_WINDOW), ram.begin() + index, [&](u32 high) {
			return Opcode(high) == OPCODE_LUI && Rt(high) == Rs(word) && Immediate(high) == TIMER_TICKS_PER_SECOND >> 16;
		});
	}

	bool IsSecondsSleep(std::span<const u32> ram, u32 function)
	{
		const u32 end = std::min<u32>(function + SLEEP_FUNCTION_WINDOW, static_cast<u32>(ram.size()));
		for (u32 index = function; index < end && ram[index] != JUMP_RETURN; index++)
		{
			if (LoadsTimerTicksPerSecond(ram, index))
				return true;
		}
		return false;
	}

	std::optional<u32> FindSplashHold(std::span<const u32> ram, u32 show_call)
	{
		const u32 end = std::min<u32>(show_call + SPLASH_HOLD_WINDOW, static_cast<u32>(ram.size()) - 1);
		for (u32 index = show_call + 2; index < end; index++)
		{
			const u32 word = ram[index];
			const u32 delay_slot = ram[index + 1];
			if (Opcode(word) == OPCODE_JAL && Opcode(delay_slot) == OPCODE_ADDIU && Rs(delay_slot) == REGISTER_ZERO &&
				Rt(delay_slot) == REGISTER_A0 && IsSecondsSleep(ram, Physical((word & JUMP_TARGET_MASK) << 2) / sizeof(u32)))
				return index;
		}
		return std::nullopt;
	}

	std::optional<u32> FindSceIdentify(std::span<const u32> module)
	{
		std::optional<u32> found;
		for (u32 index = 0; index + 1 < module.size(); index++)
		{
			if (module[index] != LOAD_SCE_COMMAND)
				continue;
			const std::span<const u32> arguments = module.subspan(index + 1);
			const std::span<const u32> window = arguments.first(std::min<size_t>(IDENTIFY_ARGUMENT_WINDOW, arguments.size()));
			if (std::find(window.begin(), window.end(), LOAD_IDENTIFY_FEATURE) == window.end())
				continue;
			const std::optional<u32> function = FindFunctionStart(module, index);
			if (!function.has_value() || (found.has_value() && *found != *function))
				return std::nullopt;
			found = function;
		}
		return found;
	}

	bool PointsAtGenuineHddError(std::span<const u32> module, u32 module_address, u32 address)
	{
		const std::span<const std::byte> bytes = std::as_bytes(module);
		if (address < module_address || address - module_address >= bytes.size())
			return false;
		const std::string_view text(reinterpret_cast<const char*>(bytes.data()) + (address - module_address), bytes.size() - (address - module_address));
		return text.substr(0, text.find('\0')).find(GENUINE_HDD_ERROR) != std::string_view::npos;
	}

	std::optional<u32> FindGenuineHddErrorBranch(std::span<const u32> module, u32 module_address)
	{
		for (u32 index = 0; index < module.size(); index++)
		{
			const u32 word = module[index];
			if (Opcode(word) != OPCODE_ADDIU || Rs(word) != REGISTER_A0 || Rt(word) != REGISTER_A0)
				continue;
			const std::optional<u32> address = ReadHighLowPair(module, WindowStart(index, ADDRESS_PAIR_WINDOW), index, REGISTER_A0);
			if (!address.has_value() || !PointsAtGenuineHddError(module, module_address, *address))
				continue;
			for (u32 branch = index; branch-- > WindowStart(index, ERROR_BRANCH_WINDOW);)
			{
				const u32 candidate = module[branch];
				if (Opcode(candidate) == OPCODE_BEQ && Rs(candidate) == REGISTER_V0 && Rt(candidate) == REGISTER_ZERO &&
					static_cast<s64>(branch) + 1 + SignedImmediate(candidate) > index)
					return branch;
			}
		}
		return std::nullopt;
	}

	std::optional<u32> FindCodeEngineHandler(std::span<const u32> ram)
	{
		for (u32 index = 0; index + 1 < ram.size(); index++)
		{
			if (Opcode(ram[index]) != OPCODE_JAL || ram[index + 1] != LOAD_SETUP_THREAD_NUMBER)
				continue;
			if (const std::optional<u32> handler = FindInstalledHandler(ram, index))
				return handler;
		}
		return std::nullopt;
	}
}

std::vector<u32> Python2BootPatch::FindPcbIdPrefixLoads(std::span<const u32> code, u8 prefix)
{
	std::vector<u32> out;
	for (u32 index = 0; index < code.size(); index++)
	{
		const u32 immediate = Immediate(code[index]);
		if ((immediate == Python2Dongle::BOOTLOADER_PCB_ID_PREFIX || immediate == prefix) && IsPcbIdPrefixLoad(code, index))
			out.push_back(index);
	}
	return out;
}

std::vector<u32> Python2BootPatch::FindCalledPcbIdPrefixLoads(std::span<const u32> ram, u8 prefix)
{
	std::vector<u32> out;
	for (const u32 load : FindPcbIdPrefixLoads(ram, prefix))
	{
		const std::optional<u32> function = FindFunctionStart(ram, load);
		if (function.has_value() && !FindCallers(ram, *function).empty())
			out.push_back(load);
	}
	return out;
}

bool Python2BootPatch::ApplyPcbId(u8 prefix)
{
	if (!eeMem)
		return false;

	const std::span<const u32> ram(reinterpret_cast<const u32*>(eeMem->Main), Ps2MemSize::MainRam / sizeof(u32));
	const std::vector<u32> loads = FindCalledPcbIdPrefixLoads(ram, prefix);
	if (loads.size() != 1)
	{
		if (!loads.empty())
			Console.Error("P2IO: found %zu bootloader PCB ID prefix loads, leaving them unpatched", loads.size());
		return false;
	}

	const u32 address = loads.front() * sizeof(u32);
	const u32 patched = (ram[loads.front()] & ~IMMEDIATE_MASK) | prefix;
	if (ram[loads.front()] != patched)
	{
		memWrite32(address, patched);
		Console.WriteLn("P2IO: bootloader PCB ID prefix at 0x%08x set to %02X", address, prefix);
	}
	return true;
}

std::optional<Python2BootPatch::SyscallTable> Python2BootPatch::ReadSyscallTable(std::span<const u32> ram)
{
	const std::optional<u32> address = FindSyscallTable(ram);
	if (!address.has_value())
		return std::nullopt;

	SyscallTable table;
	std::copy_n(ram.begin() + *address / sizeof(u32), table.size(), table.begin());
	return table;
}

std::vector<Python2BootPatch::SyscallRestore> Python2BootPatch::FindCodeEngineSyscalls(
	std::span<const u32> ram, const SyscallTable& at_last_program_start)
{
	const std::optional<u32> table_address = FindSyscallTable(ram);
	if (!table_address.has_value())
		return {};

	const std::span<const u32> table = ram.subspan(*table_address / sizeof(u32), SYSCALL_COUNT);
	if (IsKernelHandler(table[SETUP_THREAD]) || FindCodeEngineHandler(ram) != Physical(table[SETUP_THREAD]))
		return {};

	std::vector<SyscallRestore> out;
	for (u32 number = 0; number < SYSCALL_COUNT; number++)
	{
		const u32 before = at_last_program_start[number];
		if (table[number] != before && IsKernelHandler(before) && !IsKernelHandler(table[number]))
			out.push_back({*table_address + number * static_cast<u32>(sizeof(u32)), number, table[number], before});
	}
	return out;
}

std::vector<Python2BootPatch::LoaderSplash> Python2BootPatch::FindLoaderSplash(std::span<const u32> ram)
{
	std::vector<LoaderSplash> out;
	for (u32 index = 0; index < ram.size(); index++)
	{
		if (!FormsPngAddress(ram, index))
			continue;
		const std::optional<u32> function = FindFunctionStart(ram, index);
		if (!function.has_value())
			continue;
		for (const u32 call : FindCallers(ram, *function))
		{
			if (const std::optional<u32> hold = FindSplashHold(ram, call))
				out.push_back({call * static_cast<u32>(sizeof(u32)), *hold * static_cast<u32>(sizeof(u32))});
		}
	}
	return out;
}

void Python2BootPatch::OnProgramStart()
{
	if (!eeMem)
		return;

	const std::span<const u32> ram(reinterpret_cast<const u32*>(eeMem->Main), Ps2MemSize::MainRam / sizeof(u32));
	if (s_syscalls_at_last_program_start.has_value())
	{
		for (const SyscallRestore& restore : FindCodeEngineSyscalls(ram, *s_syscalls_at_last_program_start))
		{
			memWrite32(KERNEL_START | restore.address, restore.kernel_handler);
			Console.WriteLn("Python2: syscall %u pointed at 0x%08x, left there by the cheat code engine's loader, restored to the kernel's 0x%08x",
				restore.number, restore.handler, restore.kernel_handler);
		}
	}
	s_syscalls_at_last_program_start = ReadSyscallTable(ram);

	for (const LoaderSplash& splash : FindLoaderSplash(ram))
	{
		memWrite32(splash.show_call, NOP);
		memWrite32(splash.hold_call, NOP);
		Console.WriteLn("Python2: the Midnight Special loader's splash screen (call at 0x%08x, wait at 0x%08x) skipped", splash.show_call,
			splash.hold_call);
	}
}

std::optional<Python2BootPatch::AtaIdentifyRestore> Python2BootPatch::FindDisabledAtaIdentify(std::span<const u32> module, u32 module_address)
{
	const std::optional<u32> identify = FindSceIdentify(module);
	const std::optional<u32> branch = FindGenuineHddErrorBranch(module, module_address);
	if (!identify.has_value() || !branch.has_value() || *branch < IDENTIFY_CALL_BEFORE_BRANCH)
		return std::nullopt;

	const u32 call = *branch - IDENTIFY_CALL_BEFORE_BRANCH;
	if (Opcode(module[call]) == OPCODE_JAL)
		return std::nullopt;
	return AtaIdentifyRestore{module_address + call * static_cast<u32>(sizeof(u32)), module_address + *identify * static_cast<u32>(sizeof(u32))};
}

void Python2BootPatch::OnIopLibraryRegistered(std::string_view library, u32 export_table)
{
	if (library != ATA_LIBRARY || !iopMem)
		return;

	for (const IopMod& module : getIOPModules())
	{
		const u32 size = module.text_size + module.data_size;
		if (export_table < module.text_addr || export_table - module.text_addr >= size)
			continue;
		if (module.text_addr % sizeof(u32) != 0 || module.text_addr + size > Ps2MemSize::ExposedIopRam)
			return;

		const std::span<const u32> words(reinterpret_cast<const u32*>(iopMem->Main + module.text_addr), size / sizeof(u32));
		if (const std::optional<AtaIdentifyRestore> restore = FindDisabledAtaIdentify(words, module.text_addr))
		{
			iopMemWrite32(restore->call_address, (OPCODE_JAL << 26) | ((restore->identify_function >> 2) & JUMP_TARGET_MASK));
			Console.WriteLn("Python2: atad's genuine HDD check at 0x%08x was disabled, restored its call to the SCE identify at 0x%08x",
				restore->call_address, restore->identify_function);
		}
		return;
	}
	Console.Error("Python2: atad registered its library at 0x%08x outside every loaded IOP module, its genuine HDD check was not looked at",
		export_table);
}
