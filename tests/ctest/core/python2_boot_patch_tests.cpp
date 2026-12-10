// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#include "USB/usb-python2/Python2BootPatch.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <vector>

namespace
{
	constexpr u32 PREFIX_LOAD_INDEX = 9;
	constexpr u32 EE_RAM_WORDS = 0x2000000 / 4;
	constexpr u32 LIVE_FUNCTION = 0x1800b60;
	constexpr u32 FILE_IMAGE_FUNCTION = 0x4e8fc0;
	constexpr u32 PROFILE_ID_OFFSET_IN_FUNCTION = 0x128;
	constexpr u32 PROFILE_ARGUMENT_OFFSET_IN_FUNCTION = 0x34;
	constexpr u32 FUNCTION_PROLOGUE = 0x27bdff20;
	constexpr u32 MOVE_PROFILE_FROM_A0 = 0x0080882d;
	constexpr u32 DONGLE_READER_CALL = 0x18012f4;
	constexpr std::array<u32, 2> DONGLE_READER_CALL_WORDS = {0x0c6002d8, 0x02a0202d};

	constexpr u32 SYSCALL_DISPATCH = 0x2f0;
	constexpr std::array<u32, 3> SYSCALL_DISPATCH_WORDS = {0x3c1a8001, 0x0343d021, 0x8f5a4f40};
	constexpr u32 SYSCALL_TABLE = 0x14f40;
	constexpr u32 KERNEL_HANDLER = 0x80001564;
	constexpr u32 LOAD_EXEC_PS2 = 6;
	constexpr u32 SETUP_THREAD = 60;
	constexpr u32 SIF_SET_DMA_HANDLER = 84;
	constexpr u32 SIF_DMA_STAT_HANDLER = 90;
	constexpr u32 STOCK_LOAD_EXEC_PS2 = 0x80005598;
	constexpr u32 STOCK_SETUP_THREAD = 0x80005190;
	constexpr u32 ELF_LOADER_LOAD_EXEC_PS2 = 0x000ff390;
	constexpr u32 CODE_ENGINE_SETUP_THREAD = 0x80080548;
	constexpr u32 KERNEL_PATCH_FIRST_SYSCALL = 85;
	constexpr std::array<u32, 5> HOSDSYS_KERNEL_PATCH_HANDLERS = {0x80075038, 0x800750c8, 0x80075108, 0x80075158, 0x800751a8};
	constexpr std::array<u32, 5> LOADER_KERNEL_PATCH_HANDLERS = {0x8007503c, 0x800750d4, 0x80075120, 0x8007517c, 0x800751d4};

	constexpr u32 CODE_ENGINE_INSTALLER = 0x80000;
	constexpr std::array<u32, 24> MIDNIGHT_SPECIAL_CODE_ENGINE_INSTALLER = {0x27bdfff0, 0xffbf0000, 0x0c0315ce, 0x2404003c, 0x3c0303ff,
		0x00023882, 0x3463ffff, 0x3c050008, 0x00e33824, 0x24a50548, 0x3c038000, 0x3c060008, 0x00a32825, 0x2404003c, 0x3c030800,
		0x00e33825, 0x3c030008, 0xac6207e4, 0x0c030224, 0xacc705bc, 0xdfbf0000, 0x0000102d, 0x03e00008, 0x27bd0010};
	constexpr u32 INSTALLER_SET_SYSCALL_CALL = 18;

	constexpr std::array<u32, 51> DDR_SUPERNOVA_JP_PROFILE_ID = {0x39ce0001, 0x9207000b, 0x262f0104, 0x92080004, 0x262200c3,
		0x9209000a, 0x01ee100b, 0x920b0009, 0x920a0008, 0x240f0040, 0x920c0007, 0x0000182d, 0x920d0006, 0x24460001, 0x920e0005,
		0x27a50080, 0xa3af0081, 0xa3a80082, 0xa3a90083, 0xa3ab0084, 0xa3aa0085, 0xa3ac0086, 0xa3ad0087, 0xa3ae0088, 0xa3a70089,
		0xa3be0080, 0x90ad0000, 0x00037840, 0x01e25821, 0x000d6902, 0x25ae0030, 0x29af000a, 0x15e00002, 0x25ac0037, 0x0180702d,
		0xa16e0000, 0x90af0000, 0x00c0582d, 0x31ed000f, 0x25ae0030, 0x29af000a, 0x15e00002, 0x25ac0037, 0x0180702d, 0x24630001,
		0xa16e0000, 0x24c60002, 0x286f000a, 0x15e0ffe9, 0x24a50001, 0xa0400014};

	template <size_t N>
	void Place(std::vector<u32>& ram, u32 address, const std::array<u32, N>& words)
	{
		std::copy(words.begin(), words.end(), ram.begin() + address / 4);
	}

	void PlaceDongleReader(std::vector<u32>& ram, u32 function)
	{
		ram[function / 4] = FUNCTION_PROLOGUE;
		ram[(function + PROFILE_ARGUMENT_OFFSET_IN_FUNCTION) / 4] = MOVE_PROFILE_FROM_A0;
		Place(ram, function + PROFILE_ID_OFFSET_IN_FUNCTION, DDR_SUPERNOVA_JP_PROFILE_ID);
	}

	std::vector<u32> SuperNova2BootRam()
	{
		std::vector<u32> ram(EE_RAM_WORDS);
		PlaceDongleReader(ram, LIVE_FUNCTION);
		PlaceDongleReader(ram, FILE_IMAGE_FUNCTION);
		Place(ram, DONGLE_READER_CALL, DONGLE_READER_CALL_WORDS);
		return ram;
	}

	Python2BootPatch::SyscallTable KernelSyscalls()
	{
		Python2BootPatch::SyscallTable table;
		table.fill(KERNEL_HANDLER);
		table[LOAD_EXEC_PS2] = STOCK_LOAD_EXEC_PS2;
		table[SETUP_THREAD] = STOCK_SETUP_THREAD;
		return table;
	}

	Python2BootPatch::SyscallTable SyscallsAtLoaderStart()
	{
		Python2BootPatch::SyscallTable table = KernelSyscalls();
		table[SIF_SET_DMA_HANDLER] = 0x00090100;
		table[SIF_DMA_STAT_HANDLER] = 0x0008c258;
		std::copy(HOSDSYS_KERNEL_PATCH_HANDLERS.begin(), HOSDSYS_KERNEL_PATCH_HANDLERS.end(), table.begin() + KERNEL_PATCH_FIRST_SYSCALL);
		return table;
	}

	Python2BootPatch::SyscallTable SyscallsAtBootloaderStart()
	{
		Python2BootPatch::SyscallTable table = SyscallsAtLoaderStart();
		table[LOAD_EXEC_PS2] = ELF_LOADER_LOAD_EXEC_PS2;
		table[SETUP_THREAD] = CODE_ENGINE_SETUP_THREAD;
		table[SIF_DMA_STAT_HANDLER] = 0x00129380;
		std::copy(LOADER_KERNEL_PATCH_HANDLERS.begin(), LOADER_KERNEL_PATCH_HANDLERS.end(), table.begin() + KERNEL_PATCH_FIRST_SYSCALL);
		return table;
	}

	void PlaceSyscalls(std::vector<u32>& ram, const Python2BootPatch::SyscallTable& table)
	{
		Place(ram, SYSCALL_DISPATCH, SYSCALL_DISPATCH_WORDS);
		Place(ram, SYSCALL_TABLE, table);
	}

	std::vector<u32> MidnightSpecialBootloaderStartRam()
	{
		std::vector<u32> ram = SuperNova2BootRam();
		PlaceSyscalls(ram, SyscallsAtBootloaderStart());
		Place(ram, CODE_ENGINE_INSTALLER, MIDNIGHT_SPECIAL_CODE_ENGINE_INSTALLER);
		return ram;
	}

	constexpr u32 LOADER_SPLASH_PNG = 0x39ce50;
	constexpr std::array<u32, 2> PNG_SIGNATURE = {0x474e5089, 0x0a1a0a0d};
	constexpr u32 LOADER_SPLASH_SHOW = 0x101de8;
	constexpr std::array<u32, 8> LOADER_SPLASH_SHOW_HEAD = {0x27bdff90, 0x3c02003a, 0xffbf0060, 0x3c04003a, 0xffb20050, 0x2484ce50,
		0xffb10040, 0x3c11003c};
	constexpr u32 LOADER_SLEEP_SECONDS = 0x124de8;
	constexpr std::array<u32, 12> LOADER_SLEEP_SECONDS_HEAD = {0x27bdffb0, 0x24020001, 0xffbf0040, 0xffb00030, 0x0080802d, 0xafa20004,
		0xafa00008, 0x0c0493e2, 0xafa00014, 0x3c030008, 0x03a0202d, 0x3463ca00};
	constexpr u32 LOADER_SLEEP_TICKS_LOW = 11;
	constexpr u32 LOADER_MAIN_SPLASH_SEQUENCE = 0x102308;
	constexpr std::array<u32, 12> LOADER_MAIN_SPLASH_SEQUENCE_WORDS = {0x0c0407f2, 0x0220202d, 0x0c040754, 0x00000000, 0x0c04077a,
		0x00000000, 0x0c046808, 0x8e44d644, 0x0c046c68, 0x8e44d644, 0x0c04937a, 0x24040005};
	constexpr u32 LOADER_SPLASH_SHOW_CALL = 0x102318;
	constexpr u32 LOADER_SPLASH_HOLD_CALL = 0x102330;

	std::vector<u32> MidnightSpecialLoaderRam()
	{
		std::vector<u32> ram(EE_RAM_WORDS);
		Place(ram, LOADER_SPLASH_PNG, PNG_SIGNATURE);
		Place(ram, LOADER_SPLASH_SHOW, LOADER_SPLASH_SHOW_HEAD);
		Place(ram, LOADER_SLEEP_SECONDS, LOADER_SLEEP_SECONDS_HEAD);
		Place(ram, LOADER_MAIN_SPLASH_SEQUENCE, LOADER_MAIN_SPLASH_SEQUENCE_WORDS);
		return ram;
	}

	constexpr u32 ATAD_TEXT = 0x4a400;
	constexpr u32 ATAD_SIZE = 0x2130;
	constexpr u32 ATAD_SCE_IDENTIFY = ATAD_TEXT + 0xc84;
	constexpr std::array<u32, 15> ATAD_SCE_IDENTIFY_HEAD = {0x27bdffd0, 0x00042100, 0x3084ffff, 0x2402008e, 0xafa4001c, 0x00a02021,
		0x24050001, 0x240600ec, 0x00003821, 0xafbf0028, 0xafa00010, 0xafa00014, 0xafa00018, 0x0c0129c8, 0xafa20020};
	constexpr u32 ATAD_SCE_COMMAND_IN_IDENTIFY = 3;
	constexpr u32 ATAD_DEVICE_CHECK = ATAD_TEXT + 0x1840;
	constexpr std::array<u32, 15> ATAD_DEVICE_CHECK_WORDS = {0x02202021, 0x0c012bdc, 0x240500ff, 0x02202021, 0x0c012c21, 0x2645ff86,
		0x10400009, 0x00000000, 0x3c040005, 0x2484c4bc, 0x0c01303d, 0x00000000, 0x02002021, 0x00002821, 0x0c013048};
	constexpr u32 ATAD_IDENTIFY_CALL = ATAD_TEXT + 0x1850;
	constexpr u32 MBR_ATAD_DISABLED_CALL = 0x3c050021;
	constexpr u32 HOSDSYS_ATAD_DISABLED_CALL = 0x00000000;
	constexpr u32 ATAD_GENUINE_HDD_ERROR = ATAD_TEXT + 0x20bc;
	constexpr std::array<u32, 11> ATAD_GENUINE_HDD_ERROR_TEXT = {0x3a415441, 0x72726520, 0x203a726f, 0x73696854, 0x20736920, 0x20746f6e,
		0x20454353, 0x756e6567, 0x20656e69, 0x0a646448, 0x00000000};

	template <size_t N>
	void PlaceInModule(std::vector<u32>& module, u32 address, const std::array<u32, N>& words)
	{
		std::copy(words.begin(), words.end(), module.begin() + (address - ATAD_TEXT) / 4);
	}

	std::vector<u32> AtadModule(u32 identify_call)
	{
		std::vector<u32> module(ATAD_SIZE / 4);
		PlaceInModule(module, ATAD_SCE_IDENTIFY, ATAD_SCE_IDENTIFY_HEAD);
		PlaceInModule(module, ATAD_DEVICE_CHECK, ATAD_DEVICE_CHECK_WORDS);
		PlaceInModule(module, ATAD_GENUINE_HDD_ERROR, ATAD_GENUINE_HDD_ERROR_TEXT);
		module[(ATAD_IDENTIFY_CALL - ATAD_TEXT) / 4] = identify_call;
		return module;
	}

	constexpr u32 STOCK_ATAD_IDENTIFY_CALL = 0x0c012c21;

	u32 SyscallSlot(u32 number) { return SYSCALL_TABLE + number * static_cast<u32>(sizeof(u32)); }

	u32 PrefixLoadIndex(u32 function) { return (function + PROFILE_ID_OFFSET_IN_FUNCTION) / 4 + PREFIX_LOAD_INDEX; }
}

TEST(Python2BootPatch, PatchesOnlyTheDongleReaderThatIsCalled)
{
	const std::vector<u32> ram = SuperNova2BootRam();
	EXPECT_EQ(Python2BootPatch::FindPcbIdPrefixLoads(ram, 0x12).size(), 2u);
	EXPECT_EQ(Python2BootPatch::FindCalledPcbIdPrefixLoads(ram, 0x12), std::vector<u32>{PrefixLoadIndex(LIVE_FUNCTION)});
}

TEST(Python2BootPatch, ReadsTheKernelSyscallTableThroughItsDispatcher)
{
	std::vector<u32> ram(EE_RAM_WORDS);
	PlaceSyscalls(ram, KernelSyscalls());
	EXPECT_EQ(Python2BootPatch::ReadSyscallTable(ram), KernelSyscalls());
}

TEST(Python2BootPatch, FindsNoSyscallTableWithoutTheDispatcher)
{
	std::vector<u32> ram(EE_RAM_WORDS);
	Place(ram, SYSCALL_TABLE, KernelSyscalls());
	EXPECT_FALSE(Python2BootPatch::ReadSyscallTable(ram).has_value());
}

TEST(Python2BootPatch, RestoresOnlyTheSyscallsTheCodeEngineLoaderPointedOutOfKernelMemory)
{
	const std::vector<Python2BootPatch::SyscallRestore> expected = {
		{SyscallSlot(LOAD_EXEC_PS2), LOAD_EXEC_PS2, ELF_LOADER_LOAD_EXEC_PS2, STOCK_LOAD_EXEC_PS2},
		{SyscallSlot(SETUP_THREAD), SETUP_THREAD, CODE_ENGINE_SETUP_THREAD, STOCK_SETUP_THREAD}};
	EXPECT_EQ(Python2BootPatch::FindCodeEngineSyscalls(MidnightSpecialBootloaderStartRam(), SyscallsAtLoaderStart()), expected);
}

TEST(Python2BootPatch, LeavesSyscallsAloneWithoutTheCodeEngine)
{
	std::vector<u32> ram = MidnightSpecialBootloaderStartRam();
	Place(ram, CODE_ENGINE_INSTALLER, std::array<u32, 24>{});
	EXPECT_TRUE(Python2BootPatch::FindCodeEngineSyscalls(ram, SyscallsAtLoaderStart()).empty());
}

TEST(Python2BootPatch, LeavesSyscallsAloneWhenTheEngineDoesNotOwnSetupThread)
{
	std::vector<u32> ram = MidnightSpecialBootloaderStartRam();
	Python2BootPatch::SyscallTable table = SyscallsAtBootloaderStart();
	table[SETUP_THREAD] = STOCK_SETUP_THREAD;
	PlaceSyscalls(ram, table);
	EXPECT_TRUE(Python2BootPatch::FindCodeEngineSyscalls(ram, SyscallsAtLoaderStart()).empty());
}

TEST(Python2BootPatch, IgnoresASyscallLookupThatInstallsNoHandler)
{
	std::vector<u32> ram = MidnightSpecialBootloaderStartRam();
	ram[(CODE_ENGINE_INSTALLER / 4) + INSTALLER_SET_SYSCALL_CALL] = 0;
	EXPECT_TRUE(Python2BootPatch::FindCodeEngineSyscalls(ram, SyscallsAtLoaderStart()).empty());
}


TEST(Python2BootPatch, FindsThePrefixLoadInTheBootloader)
{
	EXPECT_EQ(Python2BootPatch::FindPcbIdPrefixLoads(DDR_SUPERNOVA_JP_PROFILE_ID, 0x12), std::vector<u32>{PREFIX_LOAD_INDEX});
}

TEST(Python2BootPatch, FindsTheLoadAgainAfterItWasPatched)
{
	std::array<u32, 51> code = DDR_SUPERNOVA_JP_PROFILE_ID;
	code[PREFIX_LOAD_INDEX] = 0x240f0012;
	EXPECT_EQ(Python2BootPatch::FindPcbIdPrefixLoads(code, 0x12), std::vector<u32>{PREFIX_LOAD_INDEX});
}

TEST(Python2BootPatch, IgnoresALoadWithoutTheHexLoop)
{
	std::array<u32, 51> code = DDR_SUPERNOVA_JP_PROFILE_ID;
	code[30] = code[39] = 0;
	EXPECT_TRUE(Python2BootPatch::FindPcbIdPrefixLoads(code, 0x12).empty());
}

TEST(Python2BootPatch, IgnoresALoadThatIsNotStoredBesideTheHeader)
{
	std::array<u32, 51> code = DDR_SUPERNOVA_JP_PROFILE_ID;
	code[25] = 0;
	EXPECT_TRUE(Python2BootPatch::FindPcbIdPrefixLoads(code, 0x12).empty());
}

TEST(Python2BootPatch, FindsTheLoaderSplashAndItsHold)
{
	const std::vector<Python2BootPatch::LoaderSplash> expected = {{LOADER_SPLASH_SHOW_CALL, LOADER_SPLASH_HOLD_CALL}};
	EXPECT_EQ(Python2BootPatch::FindLoaderSplash(MidnightSpecialLoaderRam()), expected);
}

TEST(Python2BootPatch, FindsNoSplashWithoutThePng)
{
	std::vector<u32> ram = MidnightSpecialLoaderRam();
	Place(ram, LOADER_SPLASH_PNG, std::array<u32, 2>{});
	EXPECT_TRUE(Python2BootPatch::FindLoaderSplash(ram).empty());
}

TEST(Python2BootPatch, LeavesAPngDrawThatNoSecondsSleepHolds)
{
	std::vector<u32> ram = MidnightSpecialLoaderRam();
	ram[LOADER_SLEEP_SECONDS / 4 + LOADER_SLEEP_TICKS_LOW] = 0;
	EXPECT_TRUE(Python2BootPatch::FindLoaderSplash(ram).empty());
}

TEST(Python2BootPatch, FindsTheGenuineHddCheckTheMbrAtadSkips)
{
	const Python2BootPatch::AtaIdentifyRestore expected = {ATAD_IDENTIFY_CALL, ATAD_SCE_IDENTIFY};
	EXPECT_EQ(Python2BootPatch::FindDisabledAtaIdentify(AtadModule(MBR_ATAD_DISABLED_CALL), ATAD_TEXT), expected);
}

TEST(Python2BootPatch, FindsTheGenuineHddCheckTheHosdsysAtadSkips)
{
	const Python2BootPatch::AtaIdentifyRestore expected = {ATAD_IDENTIFY_CALL, ATAD_SCE_IDENTIFY};
	EXPECT_EQ(Python2BootPatch::FindDisabledAtaIdentify(AtadModule(HOSDSYS_ATAD_DISABLED_CALL), ATAD_TEXT), expected);
}

TEST(Python2BootPatch, LeavesAStockAtadAlone)
{
	EXPECT_FALSE(Python2BootPatch::FindDisabledAtaIdentify(AtadModule(STOCK_ATAD_IDENTIFY_CALL), ATAD_TEXT).has_value());
}

TEST(Python2BootPatch, LeavesAnAtadWithoutTheGenuineHddMessageAlone)
{
	std::vector<u32> module = AtadModule(MBR_ATAD_DISABLED_CALL);
	PlaceInModule(module, ATAD_GENUINE_HDD_ERROR, std::array<u32, 11>{});
	EXPECT_FALSE(Python2BootPatch::FindDisabledAtaIdentify(module, ATAD_TEXT).has_value());
}

TEST(Python2BootPatch, LeavesAnAtadWithoutTheSceIdentifyAlone)
{
	std::vector<u32> module = AtadModule(MBR_ATAD_DISABLED_CALL);
	module[(ATAD_SCE_IDENTIFY - ATAD_TEXT) / 4 + ATAD_SCE_COMMAND_IN_IDENTIFY] = 0;
	EXPECT_FALSE(Python2BootPatch::FindDisabledAtaIdentify(module, ATAD_TEXT).has_value());
}
