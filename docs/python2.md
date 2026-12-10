# Konami Python 2 Config

## Config

A descriptor is an INI file with a single `[Game]` section.

```ini
[Game]
Name=DDR SuperNova 2
GameId=GDJJA
Region=NTSC-J

HddImagePath=gdj_jaa_2007100800.chd
HddIdPath=ps2_hdd_id.bin
NvRamPath=ps2_nvram.nvm
; IlinkIdPath=ilink_id.bin

DongleBlackPath=ds2430_black_gqgdjjaa.bin
DongleWhitePath=ds2430_white_gqfdhjaa.bin

InputType=2
DIPSW1=false
DIPSW2=false
DIPSW3=false
DIPSW4=false
Force31kHz=false

Player1Card=card1.txt
; Player2Card=card2.txt
PatchFile=ddrsn2j.pnach

ServerUrl=http://127.0.0.1:9550
PcbId=01123456789ABCDEF012
; Mcode=GQGDJJAA
```

## Field reference

| Field                     | Required                     | Description                                              |
|---------------------------|------------------------------|----------------------------------------------------------|
| `Name`                    | Yes                          | Friendly title shown in the game list.                   |
| `GameId`                  | No                           | Game identifier used as the serial.                      |
| `UniqueId`                | No                           | Per-game settings id.                                    |
| `Region`                  | No                           | Game-list region string. Defaults to `NTSC-J`.           |
| `HddImagePath`            | Yes                          | Raw or CHD-compressed HDD image.                         |
| `HddIdPath`               | Yes                          | HDD identity paired image.                               |
| `IlinkIdPath`             | Yes                          | Explicit i.Link ID data.                                 |
| `NvRamPath`               | One identity source required | Console NVRAM. Prefered over i.Link ID file.             |
| `DongleBlackPath`         | Authentication-dependent     | Black Dallas dongle data.                                |
| `DongleWhitePath`         | Authentication-dependent     | White Dallas dongle data.                                |
| `InputType`               | Yes for useful controls      | Input profile. See the mapping below. Defaults to `0`.   |
| `DIPSW1` through `DIPSW4` | No                           | Boolean DIP-switch states. Each defaults to `false`.     |
| `Force31kHz`              | No                           | Reports 31 kHz output through P2IO. Defaults to `false`. |
| `Player1Card`             | No                           | Text file containing a 16-character player card ID.      |
| `Player2Card`             | No                           | Text file containing a 16-character player card ID.      |
| `PatchFile`               | No                           | Extended PNACH patch file loaded.                        |
| `ServerUrl`               | No                           | e-amusement server `http://host:port`. Blank = offline.  |
| `PcbId`                   | No                           | 20-hex-digit e-amusement PCB ID. Blank = white dongle.   |
| `Mcode`                   | No                           | 8-character license for a signed black dongle.           |

### Dongle file layouts

The Python 2 dongle loader accepts the layouts commonly found in preservation sets:

- Legacy layout: 8-byte serial ID followed by the 32-byte encrypted payload.
- MAME-style layout: 32-byte encrypted payload followed by the 8-byte serial ID.

Keep the black and white devices associated with the correct title and hardware set.

## Network

With `ServerUrl` set, Python 2 networking is switched on for that game: the Sockets backend with the emulator's own DHCP and DNS. Every DNS answer the cabinet gets is the server's address and every TCP connection it opens goes to the server's host and port, the same way Python 1's `ServerUrl` works. If the host cannot be resolved the cabinet stays offline. With `ServerUrl` blank the game keeps whatever network settings it has. Without an Ethernet backend some games boot offline, but DDR SuperNOVA (Japan) stops in its bootloader, so give it a `ServerUrl`.

`PcbId` is the cabinet's e-amusement PCB ID, the same 20 hex digits used for every other game on the server (the example above is made up; use the one registered for your cabinet). It must start with `01`. The game sends it as `srcid` in every e-amusement request.

On a real cabinet this ID comes from the white dongle: the bootloader builds `01 40` followed by the dongle serial bytes 0, 6 to 1 and 7, and reports it as `sysid`. The emulator therefore signs a white dongle with the last 16 digits of `PcbId`, and patches the bootloader's constant `40` to the second byte of `PcbId` when the game first reads its dongles (the patch is found by an instruction pattern, not a fixed address, and is logged as `P2IO: bootloader PCB ID prefix at ... set to ..`). The bootloader uses the same constant for the black dongle's `softid` (sent as `hardid`), so that ID gets the same second byte. The black dongle itself, the game's license, comes from `DongleBlackPath`, or from `Mcode` (below) when there is no dump.

The patch goes into the copy of the bootloader that is actually called. Some installs also keep the bootloader's file image in memory (DDR SuperNOVA 2 does), and that copy is left alone.

`Mcode` is the license a black dongle carries, the `mcode` the bootloader prints at boot (`GKGDJUAA` for DDR SuperNOVA 2 USA). With `PcbId` set and no `DongleBlackPath`, the emulator signs a black dongle for it with the same serial as the white one, the way the dumped DDR SuperNOVA (Japan) pair shares one serial. The bootloader then fills `mcode`, the game code and `softid` from it, as on a cabinet. It is logged as `P2IO: black dongle signed for mcode ..`.

### Community "Midnight Special" installs

These installs replace the HDD's `dnasload.elf` with a cheat device loader (ps2rd style). It boots the bootloader from a copy embedded in itself, and on the way it hooks two kernel syscalls: `SetupThread` (60), through which its code engine patches every program that starts and then rewrites memory many times a second, and `LoadExecPS2` (6), whose handler it erases before the bootloader runs. On DDR SuperNOVA 2 the engine's codes stand in for the black dongle, clear the dongle check's error, pin the PCB ID to `99999992367354060312`, and wipe the credits whenever `softid` is empty, so coins never become credits.

The emulator removes the engine before it touches the game. It records the kernel syscall table each time a program calls `SetupThread`. When the next program starts and `SetupThread` points at a handler that a code engine installer registered (the installer is found by its `GetSyscallHandler(60)` and `SetSyscall(60, handler)` calls, not by a fixed address), every syscall the loader moved away from a kernel handler is put back, logged as `Python2: syscall .. pointed at .., left there by the cheat code engine's loader, restored to the kernel's ..`. The engine never runs, so give such an install `PcbId` and `Mcode` for the dongles it no longer fakes. Stock installs have no such engine and are left alone.

The loader also shows its own splash screen ("Midnight Special" over the game's model string) and holds it for five seconds before it starts the bootloader. The game's own files are untouched (on DDR SuperNOVA 2 every file on the game partition matches the MD5 in its `CONF/allfiles.lst`), so this splash is the only image the release adds. When a program starts, the emulator looks for a call to a function that loads a PNG image followed by a call that sleeps whole seconds, and skips both calls, logged as `Python2: the Midnight Special loader's splash screen (call at .., wait at ..) skipped`. The loader then goes straight on to the bootloader with a black screen.

The release also disables the PS2 HDD driver's genuine drive check in the copies of `atad` that run before the game: the MBR's copy and the HDD boot program's copy skip the call to the SCE identify command that decides "This is not SCE genuine Hdd". When the IOP registers a library called `atad`, the emulator looks in that module for the identify function (the one function that loads both the SCE command `0x8E` and the identify feature `0xEC`) and for the branch to that error message, and puts the call back if it is missing. This is logged as `Python2: atad's genuine HDD check at .. was disabled, restored its call to the SCE identify at ..`. Stock drivers already make the call and are left alone.

Both can also be set per game under **Game Properties > Python 2 > Network Settings**.

Servers often hand out service URLs on `127.0.0.1` (CARDINAL-GATE does in debug mode). The PS2 network stack (SCE INET) keeps any `127.x` traffic to itself, so with `ServerUrl` set the emulator disables that one loopback check in the loaded INET module the first time the game sends a packet (logged as `DEV9: INET loopback check at ... disabled`). Such connections then go out like any other and are redirected to the server.

## Display

Python 2 games draw the full 480 lines, which PCSX2's normal scan window (448 lines) crops. New Python 2 entries therefore default to **Show Overscan** on and **Horizontal Overscan** off (Graphics > Display, per game): the full height without the blank borders at the sides. Both are only defaults; a value set in Game Properties is kept. Horizontal Overscan is used by the paraLLEl-GS renderer.

## Input types

`InputType` selects the P2IO profile and controller bindings:

| Value | Profile |
|---|---|
| `0` | DrumMania |
| `1` | GuitarFreaks |
| `2` | Dance Dance Revolution |
| `3` | Toy's March |
| `4` | Thrill Drive 3 |
| `5` | Dance 86.4 Funky Radio Station |

P2IO is forced onto USB port 1 when a Python 2 game boots. Configure its bindings from that port's device settings.

![Python 2 I/O configuration](p2io-config.png)

## Card readers

A card reader takes a card only while the game has it open for one; one press of the card key inserts the card at that point. The reader logs `ICCA: reader N accepts a card` and `ICCA: reader N no longer accepts a card` when the game opens and closes it, `ICCA: reader N key K` for each keypad key the game reads, and `ICCA: reader N card inserted` or `card removed` when a press of the card key reaches the reader. The reader looks at the card key only when the game polls it, so a press shorter than one poll can be missed; hold the key until the `card inserted` line.
