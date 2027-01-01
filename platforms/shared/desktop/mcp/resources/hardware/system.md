# FM Towns — System Devices

## 1. Overview

The FM Towns board surrounds the 80386 with standard parts at FM Towns specific ports:

- Two 8259A interrupt controllers (master and slave)
- Two 8253 timers (six counters) and a timer control register, plus Interval Timer II on the 10F and later (the UX,
  the Marty) and a free-running microsecond timer on the UG and the Marty
- A uPD71071 DMA controller with four channels
- An MSM58321 real time clock
- System control registers (reset, power, machine ID, serial ID ROM, memory windows)
- A keyboard controller
- An RS-232C serial port

All registers are 8-bit and sparsely decoded. See the io_ports resource for the full map.

---

## 2. Interrupt Controllers (8259A)

| Port | Chip | Write | Read |
|---|---|---|---|
| 0000h | Master | ICW1 (bit 4 set), OCW2, OCW3 | IRR or ISR (OCW3), or poll result |
| 0002h | Master | ICW2-ICW4 during init, then OCW1 (IMR) | IMR |
| 0010h | Slave | ICW1, OCW2, OCW3 | IRR or ISR, or poll result |
| 0012h | Slave | ICW2-ICW4 during init, then OCW1 (IMR) | IMR |

The slave's INT output drives master IR7. The Model 1/2 BIOS programs:

| | ICW1 | ICW2 | ICW3 | ICW4 | IMR |
|---|---|---|---|---|---|
| Master | 19h: level, cascade, ICW4 | 40h: vectors 40h-47h | 80h: slave on IR7 | 0Dh: 8086, buffered master | FEh |
| Slave | 19h: level, cascade, ICW4 | 48h: vectors 48h-4Fh | 87h: slave ID 7 (bits 2-0) | 09h: 8086, buffered slave | FFh |

ICW1: bit 0 IC4 (ICW4 follows), bit 1 SNGL (single), bit 3 LTIM (level triggered), bit 4 = 1. Writing ICW1 clears
the IMR and special mask mode, selects the IRR for status reads and starts the sequence ICW2, ICW3, ICW4.
ICW4: bit 0 uPM (8086), bit 1 AEOI, bit 2 M/S, bit 3 BUF, bit 4 SFNM.
OCW2 (bits 4-3 = 00): 20h non-specific EOI, 6xh specific EOI for line x, A0h rotate on non-specific EOI, Exh
rotate on specific EOI, Cxh set lowest priority to line x. OCW3 (bits 4-3 = 01): 0Ah read IRR, 0Bh read ISR, 0Ch
poll, 68h/48h set/clear special mask.

Interrupt lines:

| IRQ | Source | IRQ | Source |
|---:|---|---:|---|
| 0 | Timer | 8 | SCSI |
| 1 | Keyboard | 9 | CD-ROM |
| 2 | RS-232C | 10 | I/O expansion |
| 3 | Expansion RS-232C | 11 | VSYNC |
| 4 | I/O expansion | 12 | Printer |
| 5 | I/O expansion | 13 | Sound (YM3438, RF5C68) |
| 6 | Floppy disk | 14 | I/O expansion |
| 7 | Slave PIC (cascade) | 15 | Reserved |

A handler for IRQ8-15 sends an EOI to the slave and then to the master.

---

## 3. Timers (8253) and Register 0060h

| Port | Counter | Clock | Use |
|---|---:|---|---|
| 0040h | 0 | 307.2 kHz | Interval timer (IRQ0) |
| 0042h | 1 | 307.2 kHz | I/O timeout (IRQ0) |
| 0044h | 2 | 307.2 kHz | Buzzer tone |
| 0046h | 0-2 | | Control word |
| 0050h | 3 | — | Reserved |
| 0052h | 4 | 1.2288 MHz | RS-232C baud rate |
| 0054h | 5 | — | Reserved |
| 0056h | 3-5 | | Control word |

Control word: bits 7-6 counter (0-2 within the chip), bits 5-4 access (00 latch, 01 LSB, 10 MSB, 11 LSB then
MSB), bits 3-1 mode, bit 0 BCD. Modes: 0 interrupt on terminal count, 1 one-shot, 2 rate generator, 3 square wave,
4 software strobe, 5 hardware strobe. No counter has a gate input on this board, so modes 1 and 5 never trigger. A
count of 0 means 65536 (10000 in BCD). Allow at least 1.3 µs between consecutive accesses to the timers.

Example: counter 0 in mode 3 with 0C00h gives 307200 / 3072 = 100 Hz.

Register 0060h:

| Bit | Read | Write |
|---:|---|---|
| 0 | Counter 0 timeout latched | Counter 0 timeout enable |
| 1 | Counter 1 timeout latched | Counter 1 timeout enable |
| 2 | Counter 0 enable | SOUND: buzzer on |
| 3 | Counter 1 enable | |
| 4 | SOUND | |
| 7 | | 1 clears the counter 0 latch |

IRQ0 is active while a latched timeout is enabled. Counter 0 is periodic and its latch is cleared through bit 7;
loading counter 1 clears its latch. The Model 1/2 BIOS writes 81h. Reading CFF98h also turns the buzzer on and
writing it turns the buzzer off.

### Interval Timer II (10F and later, the UX)

| Port | Read | Write |
|---|---|---|
| 0068h | Bit 7 interrupt disable, bit 6 timeout pending, bit 5 overrun; the read clears bits 6 and 5 | Bit 7 interrupt disable |
| 006Ah | Period low | Period low |
| 006Bh | Period high | Period high; starts an interval |

The period counts microseconds, 0 meaning 65536. Each expiry reloads it. The first timeout sets bit 6 and a later
one before the read sets bit 5. IRQ0 is also active while bit 6 is set and bit 7 clear, until 0068h is read; bit 7
masks the interrupt without stopping the count. The UX BIOS writes 80h to 0068h at reset.

### Free-running timer (UG, HG, the Marty)

0026h reads a 16-bit counter of microseconds, 0027h its high byte; read it as one word, so a carry between two byte
reads can't tear it. The Marty BIOS times its delays with it and doesn't start without it.

---

## 4. DMA Controller (uPD71071)

| Port | Register |
|---|---|
| 00A0h | Initialize (write): bit 0 resets the controller, bit 1 selects the 16-bit register interface |
| 00A1h | Channel select. Write: bits 1-0 channel, bit 2 base-only access. Read: bits 3-0 selected channel (one bit each), bit 4 base-only access |
| 00A2h-00A3h | Count, low and high: the number of transfers minus one |
| 00A4h-00A7h | Address, bits 0-7 to 24-31 |
| 00A8h-00A9h | Device control |
| 00AAh | Mode of the selected channel |
| 00ABh | Status: bits 3-0 terminal count (cleared by the read), bits 7-4 requests |
| 00ACh-00ADh | Temporary (memory-to-memory transfers, not used) |
| 00AEh | Software request bits (write) |
| 00AFh | Mask bits, 1 masks a channel |

Channels: 0 floppy, 1 SCSI, 2 printer, 3 CD-ROM. With base-only access clear, writing count and address loads both
the base and the current registers and reads return the current ones; the current registers count during a
transfer and reload from the base on auto-initialize. The controller counts address bits 0-23; bits 24-31 come
from a board register per channel, written through 00A7h with that channel selected and shared by its base and
current address, with no carry from bit 23. Mask a channel before reprogramming it.

Device control: bit 0 MTM, 1 AHLD, 2 DDMA (1 disables all DMA), 3 CMP, 4 ROT, 5 EXW, 6 RQL, 7 AKL, 8 BHLD, 9 WEV.
The Model 1/2 BIOS writes 20h to 00A8h and 00h to 00A9h (extended write, everything else off).

Mode: bit 0 word units, bits 3-2 direction (01 I/O to memory, 10 memory to I/O), bit 4 auto-initialize, bit 5
decrement, bits 7-6 service (00 demand, 01 single). The Model 1/2 BIOS uses 44h and 48h for floppy reads and writes
on channel 0, and 54h for CD-ROM reads on channel 3.

---

## 5. Real Time Clock (MSM58321)

| Port | Read | Write |
|---|---|---|
| 0070h | Bit 7 READY (low for about 427 µs once per second while the counters update), bits 3-0 data | Bits 3-0 register number or data |
| 0080h | | Bit 7 CHIP SELECT, bit 2 READ, bit 1 WRITE, bit 0 ADDRESS WRITE |

Access sequence:

1. Wait for READY (0070h bit 7) to be 1.
2. Write 80h to 0080h, the register number to 0070h, then 81h and 80h to 0080h to latch it.
3. To read, write 84h to 0080h, wait at least 2 µs and read 0070h. To write, put the value in 0070h, write 82h to
   0080h, wait at least 2 µs and write 80h.
4. Write 00h to 0080h to deselect the chip.

An access must end within 244 µs of READY going high.

| Register | Digit | Register | Digit |
|---:|---|---:|---|
| 0 | Seconds ones | 8 | Day tens; bits 3-2 leap year phase |
| 1 | Seconds tens | 9 | Month ones |
| 2 | Minutes ones | 10 | Month tens |
| 3 | Minutes tens | 11 | Year ones |
| 4 | Hours ones | 12 | Year tens |
| 5 | Hours tens; bit 3 24-hour, bit 2 PM | 13 | Divider reset (any write) |
| 6 | Weekday, 0-6 | 14 | Reference signals (read) |
| 7 | Day ones | | |

The year is two BCD digits with no century. February has 29 days when the year modulo 4 equals the leap phase;
there is no century rule. A write to register 13 resets the divider and READY stays low for about one second.

---

## 6. System Control

| Port | Read | Write |
|---|---|---|
| 0020h | Reset cause: bit 0 software reset, bit 1 CPU shutdown; the read clears them | Bit 0 reset the CPU, bit 6 power off, bit 7 write-protect the memory holding the NMI vector |
| 0022h | | Bit 6 power off; HG and HR: bit 7 turns the CRT off (the picture goes black) |
| 0024h | UG, HG and HR: capability flags, active low: bit 7 power-off flag valid, bit 6 CRT readback, bit 5 CRT power off, bit 4 free-running timer, bit 3 software power off; bits 2-0 read 1 (UG 2Fh, HG and HR 07h) | |
| 0025h | UX: 7Fh, bit 7 = 0 means the NMI mask exists | |
| 0028h | UX: bit 0 NMI masked | UX: bit 0 masks NMI; power-on reset clears it, a software reset keeps it |
| 0030h-0031h | Bits 15-3 machine ID, bits 2-0 CPU ID (001b = 80386DX, 010b = 486, 011b = 80386SX); 0101h on Model 1/2, 0201h on the 1F/2F, 0401h on the 10F/20F, 0501h on the CX, 0303h on the UX, 0603h on the UG, 0801h on the HG, 0702h on the HR, 4A03h on the Marty; UG, HG and HR: bit 15 reads 1 for 300 µs after power-on | UX: 0030h bit 0 LSPEED, two-wait RAM |
| 006Ch | 10F and later: 00h, and a 1 µs wait | 10F and later: a 1 µs wait |
| 0032h | Bit 0 serial ID ROM data | Bit 7 ID RESET, bit 6 ID CLK, bit 5 /CS |
| 00C0h | HR: bits 1-0 as written | HR: bit 0 CMEN enables the board cache in high speed mode, bit 1 RPINH stops replacement; the BIOS writes 0 at reset |
| 00C2h | HR: bit 3 as written | HR: bit 3 SDMOD, cache diagnostic mode |
| 0400h | Bit 0 resolution: 0 on Model 1/2 | |
| 0404h | Bit 7 low window: 0 FM-R devices, 1 RAM | Same |
| 0480h | Bit 1 boot window (0 ROM, 1 RAM), bit 0 dictionary and CMOS window | Same |
| 0484h | | Bits 3-0 dictionary bank |
| 048Ah | Memory card: bit 7 changed (cleared by the read), bit 5 battery dead, bit 4 battery low, bits 2-1 card detect (00 present, 11 absent), bit 0 write protect | |
| 04C8h | HR: bit 7 = 0 (CD-ROM cache present), bit 0 as written; older models read FFh | HR: bit 0 enables the CD-ROM cache in high speed mode |
| 05C0h | | Bit 3 expansion NMI enable |
| 05C2h | Bit 3: the expansion bus caused the NMI | |
| 05C8h | Bit 7 text VRAM written (cleared by the read) | |
| 05CAh | | Any write clears the VSYNC interrupt |
| 05E0h | | The Model 1/2 BIOS writes 01h at boot |
| 05E2h, 05E6h | 10F and later: the value written | Memory wait settings |
| 05E8h | 1F and later: installed RAM in MB, bits 4-0 | |
| 05ECh | CX: bit 7 = 0 means speed control exists, bit 0 the mode | CX: bit 0 high speed (1) or compatible (0) |
| 05EDh | UG, HG and HR: bit 7 = 0, bits 6-0 the maximum CPU clock in MHz | |
| 05EEh | HR: bit 7 = 0 (VRAM cache present), bit 0 as written | HR: bit 0 VCMEN admits VRAM to the cache in high speed mode |
| 0490h | JEIDA 4 models (CX, UX, HG, HR, Marty): the bank as written, bits 5-0 | UX, Marty: bits 5-0 the 1 MB bank of the card at D00000h; CX, HG, HR: bits 5-4 the 16 MB quarter at C1000000h |
| 0491h | JEIDA 4 models: bit 0 attribute space, bit 7 = 0 means JEIDA 4 capable | Bit 0: 0 card memory, 1 attribute space |

Both reset cause bits read 0 after power-on. Software masks the PICs before a software reset, never resets during
a DMA transfer, and executes HLT right after the reset write. The ports marked with a model read FFh and ignore
writes on machines without them; 006Ch delays reads and writes by 1 µs of CPU time at any CPU speed.

The serial ID ROM holds 256 bits, read one bit per ID CLK pulse after an ID RESET: a 0 nibble, `FUJITSU` in ASCII,
reserved ones, the model number (0101h on Model 1/2, 0303h on the UX, 4A03h on the Marty), nine serial number digits
and a final 00000h. The UX set's `mytownsux.rom` supplies it; without a serial ROM file the emulator builds one with
the model number and a zero serial number. The ports marked UX exist on the Marty too.

---

## 7. Keyboard

| Port | Read | Write |
|---|---|---|
| 0600h | Next byte; the read clears bit 0 of 0602h | Command parameters |
| 0602h | Bit 0 data available, bit 1 controller busy (writes ignored) | Command |
| 0604h | Bit 0 keyboard interrupt request, bit 1 keyboard NMI | Bit 0 keyboard IRQ1 enable |

Each key event is two bytes, a flag byte (bit 7 set) and a key code (bit 7 clear):

| Flag bit | Meaning |
|---:|---|
| 7 | 1: first byte of an event |
| 6-5 | Keyboard type: 01 JIS |
| 4 | 0 make (press), 1 break (release) |
| 3 | CTRL held |
| 2 | SHIFT held |
| 1-0 | Left and right thumb shift (thumb shift keyboard) |

Examples on the JIS keyboard: `A0 1E` A down, `B0 1E` A up, `A4 1E` A down with SHIFT. Key codes follow the
keyboard layout, for example 1Dh RETURN, 35h SPACE, 52h CTRL, 53h SHIFT, 5Dh PF1.

A held key repeats as a typematic message, `1 11 1 C S L R` then the key code: `F0 1E` is A repeating. Bits 6-4 all
set mark it and keep the previous keyboard type, so it is neither a make nor a break. The repeat starts after the
typematic delay and comes at the typematic interval, both set by the commands below.

Geartowns queues up to 32 bytes, 16 messages, for the CPU. A make needs room for itself and for the break of every key
still held, so a release is never lost; with the queue full, a new press is dropped and the key is not counted as held.
A program that never reads 0600h, such as the system ROM with no boot media, fills it with the repeats of a held
key.

Commands: A1h reset, A4h/A5h thumb shift chord monitoring on/off, A9h/AAh/ABh typematic delay 400/500/300 ms,
ACh/ADh/AEh typematic interval 50/30/20 ms, B0h/B1h diagonal cursor codes on/off, B2h NMI acknowledge. Parameters
go to 0600h first and the command to 0602h last.

---

## 8. RS-232C Serial Port

One 8251 USART, with its bit clock from timer counter 4 (0052h, 1.2288 MHz) and IRQ 2.

| Port | Read | Write |
|---|---|---|
| 0A00h | Received byte | Byte to send |
| 0A02h | Status | Mode after a reset, then commands |
| 0A04h | Bit 3 DSR, bit 2 CD, bit 1 CTS, bit 0 CI | |
| 0A06h | Enabled interrupt causes that are present: bit 2 CI, bit 1 CTS, bit 0 USART | |
| 0A08h | FFh | Bit 7 external transmit clock, bit 6 external receive clock, bit 5 force DTR, interrupt enables: bit 4 CI, bit 3 CTS, bit 2 SYNDET, bit 1 RXRDY, bit 0 TXRDY |
| 0A0Ah | FFh: no internal modem card | Ignored |
| 0A0Ch | Bit 7 FIFO on | Bit 7 FIFO on |
| 0A0Dh | Bit 7 clear when the FIFOs exist | |
| 0A0Eh | Bit 7 all sent, bit 6 transmit full, bit 5 transmit empty, bit 3 receive full, bit 2 receive empty | Bit 4 clears transmit, bit 1 clears receive |

- **Setup:** 00h, 00h, 00h and 40h to 0A02h reset the USART from any state. Then the mode, such as 4Eh (8N1, x16), and the
  command, such as 37h (transmit, receive, DTR, RTS and error reset).
- **Baud rate:** 1,228,800 / (counter 4 x 16) in x16 mode: 8 gives 9600, 64 gives 1200. Program counter 4 as a square wave
  with 76h to 0056h.
- **Status:** bit 0 TXRDY, bit 1 RXRDY, bit 2 TXEMPTY, bit 3 parity, bit 4 overrun, bit 5 framing, bit 6 break, bit 7 DSR.
  TXRDY here only means there is space for a byte.
- **Interrupt:** IRQ 2 stays active while an enabled cause is present. The TXRDY interrupt also needs the transmitter on
  and CTS.
- **FIFOs:** on the ME, MA, MX, MF/Fresh, EA, Fresh E, HC and Fresh FS. The ports 0A0Ch-0A0Eh don't exist on other models.
- **Nothing attached:** bytes leave at the line rate and vanish. DSR and CTS read 1, CD and CI read 0.
- **Not emulated:** synchronous transfers and SYNDET, external clocks, the internal modem card, and parity errors, framing
  errors and breaks in what arrives. Overrun is emulated.

### Host serial devices

The port can use a serial port or USB serial adapter of the host, chosen in the **Serial Port** menu or with `--serial`.

- **Format:** the device is asked for the speed and format the program sets. `format_refused` reports a rejected setting or
  a detected mismatch.
- **Lines:** DTR, RTS and break are forwarded where the device supports them. CTS, DSR, CI and CD come from it. With
  **Handshake Lines** on **Always Ready**, or when the host can't read them, CTS, DSR and CD are set and CI is clear.
- **Latency:** data and lines are exchanged once per frame, so a reply can take about one frame more than on a real machine.
- **Speed:** fast forward waits while data moves.
- **States:** the device isn't part of a save state. Loading one or rewinding drops the data on its way and can't undo what
  was sent.

---

## 9. Driving it from MCP

- `get_pic_status` shows each IRQ line of both 8259As (`source`, `level`, `requested`, `in_service`, `masked`,
  `vector`) and each PIC's decoded ICWs and modes. `get_pit_status` shows 0060h, the six 8253 counters (`mode`,
  `reload`, `count`, `out`, `period_ms`, `use`), Interval Timer II and the 0026h microsecond timer where present.
  `get_dma_status` shows control, mask, requests, terminal count and each channel's `device`, `mode`, addresses,
  counts, `masked` and `request`. `get_rtc_status` shows the date, time, the 0070h/0080h interface and the registers.
- `get_system_status` shows the model, CPU, clock, RAM, drives and firmware set, where each setting came from (`user`,
  `model`, `Auto`, game database) with `warnings`, the reset cause, the memory windows, NMI and RAM wait, the later
  models' registers and the serial ID ROM.
- `get_keyboard_status` shows data, status, IRQ, the last command, the queued bytes (make, break and typematic events
  with their key codes) and the held keys.
  `keyboard_key` presses, releases or taps a JIS key by name, `keyboard_type` types ASCII text (up to 256 characters,
  `frames_per_key`) and `host_key` sends a host key through the key map; see the input resource. A press the queue
  can't take comes back as `dropped` from `keyboard_key`, and counted in `dropped` by `keyboard_type` and
  `controller_macro`. Keys a tool holds stay held when the window loses focus.
- `get_serial_status` shows the RS-232C port with its registers, their bits decoded, the baud rate, the FIFOs and the IRQ
  line. `host_device` is null without a host device, otherwise it has its path and state. While connecting or connected it
  adds byte counts and the lines as the host reads them, and `applied`, the format, when known. Trace `serial.writes`
  (every register write), `serial.data` (bytes received and sent), `serial.control` (format, DTR, RTS and IRQ changes)
  and `serial.reads` (the program reading the received byte). The default is data plus control.
- `write_io_port` does an OUT to any port above, so the device reacts and `io.writes` sees it. `debug_reset` resets,
  with `boot` to hold the boot keys.
- Break on an interrupt line with `breakpoints` `set` and `irq` (0 timer, 1 keyboard, 2 RS-232C, 6 floppy, 9 CD-ROM,
  11 VSYNC, 13 sound), before the handler's first instruction.
- Trace `pic.requests`, `pic.mask`, `pic.commands`, `pic.init`, `timer.timeouts`, `timer.counters`,
  `timer.interrupt_control`, `dma.registers`, `dma.requests`, `dma.ends`, `keyboard.keys`, `keyboard.reads`,
  `keyboard.commands`, `system.reset`, `system.memory_map`, `system.rtc` and `system.memory_card`.
