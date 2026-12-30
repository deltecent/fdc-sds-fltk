# FDC+ Serial Drive Server

Serves Altair disk images to an FDC+ Enhanced Floppy Disk Controller over a
serial port, or to the `fdcplus` device in [altairsim](https://altairsim.com)
over TCP. Runs on Linux, macOS, and Windows as a single self-contained
executable.

Based on the original Windows FDC+ Serial Drive Server by M. Douglas (DeRamp).

Version 2.0. Copyright © 2026 Deltec Enterprises LLC. MIT License.

## Installation

No installer is required. Download the archive for your platform from the
[Releases](https://github.com/deltecent/fdc-sds-fltk/releases) page, extract
it, and put `fdcsds` (`fdcsds.exe` on Windows) wherever you like.

| Platform | Download | Notes |
|---|---|---|
| Windows | [fdcsds-windows-x64.zip](https://github.com/deltecent/fdc-sds-fltk/releases/latest/download/fdcsds-windows-x64.zip) | Windows 10 or later. |
| macOS | [fdcsds-macos-universal.tar.gz](https://github.com/deltecent/fdc-sds-fltk/releases/latest/download/fdcsds-macos-universal.tar.gz) | macOS 11 or later, Apple Silicon and Intel. |
| Linux | [fdcsds-linux-x86_64.tar.gz](https://github.com/deltecent/fdc-sds-fltk/releases/latest/download/fdcsds-linux-x86_64.tar.gz) | Needs a desktop with GTK 3 (nearly all do). |

**macOS:** the program is not signed, so macOS blocks it the first time. Either
right-click it in Finder and choose **Open**, or clear the quarantine flag once:

    xattr -d com.apple.quarantine fdcsds

**Linux:** to use a serial port, your account must be in the `dialout` group
(`uucp` on some distributions). Log out and back in after adding it:

    sudo usermod -aG dialout $USER

## Using the server

### Choosing a connection

The drop-down at the top left selects how the server talks to the Altair.

- **Serial** - pick the serial port and baud rate. The server opens the port
  as soon as you choose either one. **Rescan** refreshes the port list, for
  example after plugging in a USB adapter.
- **TCP** - enter a port number (default 8800) and press Enter. The server
  listens for a connection on that port.

The line at the bottom of the window shows the current connection, such as
`Serial /dev/cu.usbserial-A10K at 403.2K` or
`TCP port 8800: connected to 127.0.0.1:50122`, or an error if the port could
not be opened.

### TCP and altairsim

**TCP mode does not work with a real FDC+.** The FDC+ card only has a serial
connection. TCP mode is for the `fdcplus` device in
[altairsim](https://github.com/deltecent/altairsim), which emulates the FDC+
and can use this server for its serial drive over the network. The byte stream
is exactly the FDC+ serial protocol.

To use it, select **TCP** in the server, load a bootable image in Disk 0, and
connect the simulator's FDC+ to the server with a `socket:HOST:PORT` endpoint.

Start `altairsim` with no arguments or TOML file, which gives its `default`
machine. Run it from a folder without an `altairsim.toml`, because altairsim
loads that file instead if it finds one. Then enter these commands at the
`altairsim>` prompt. For example, with both on the same computer:

```
$ altairsim
altairsim> BOARDS REMOVE dsk0
altairsim> BOARDS ADD fdcplus fdc0
altairsim> SET cpu0 clock_hz=2000000
altairsim> CONNECT fdc0:line socket:localhost:8800
altairsim> SET fdc0 DEBUG=error
altairsim> RUN FF00
```

Use the server computer's name or IP address instead of `localhost` if it is on
another machine. The simulator must not run at full speed; see
[CPU speed](#cpu-speed) below. `SET fdc0 DEBUG=error` makes altairsim print
error messages if the connection to the server fails; see
[Seeing errors in altairsim](#seeing-errors-in-altairsim) below.

The server accepts one connection at a time. If a new connection arrives, it
replaces the current one, so a restarted simulator can reconnect immediately.

### Serial and altairsim

The simulator's `fdcplus` device can also reach the server over a real serial
line, exactly as an FDC+ would. This is a good way to test a serial setup before
connecting a real Altair. The example below uses a Windows PC with two serial
ports, COM3 (the Serial Drive Server) and COM4 (altairsim), joined by a
null-modem cable. These COM port numbers may be different on your computer.
Wherever the example says COM3 or COM4, use your own port numbers. How to
find them is described after the example.

1. In the FDC+ Serial Drive Server window, select **Serial** in the drop-down
   at the top left. In the port drop-down to its right, choose **COM3**. In
   the baud rate drop-down next to it, choose **230.4K**. The line at the
   bottom of the window should then read `Serial COM3 at 230.4K`.
2. In the **Disk 0** panel of the same window, click **Load** and choose a
   bootable disk image, such as a CP/M 2.2 eight inch image.
3. Open a Command Prompt, change to a folder that does not contain an
   `altairsim.toml` file (altairsim loads that file instead if it finds one),
   and type `altairsim` with no arguments or TOML file. This starts
   altairsim's `default` machine and shows the `altairsim>` prompt.
4. Enter these commands at the `altairsim>` prompt, pressing Enter after each
   one. The `CONNECT` line uses COM4, the port for altairsim:

```
altairsim> BOARDS REMOVE dsk0
altairsim> BOARDS ADD fdcplus fdc0
altairsim> SET cpu0 clock_hz=2000000
altairsim> SET fdc0 baud=230400
altairsim> CONNECT fdc0:line serial:COM4
altairsim> SET fdc0 DEBUG=error
altairsim> RUN FF00
```

If everything is connected correctly, the **Receive** light in the FDC+ Serial
Drive Server window turns green, the **Disk Enable** and **Head Load** lights
in the **Disk 0** panel light up red, and the track number counts up as the
disk is read. After a few seconds, CP/M's `A>` prompt appears in altairsim.

If nothing happens, read the error messages altairsim prints (see
[Seeing errors in altairsim](#seeing-errors-in-altairsim) below), and check
that the null-modem cable is connected to both ports, that the server is using
one port and altairsim the other, and that both are set to the same baud rate.

The baud rate must be the same at both ends. 230.4K works on most USB serial
adapters; 403.2K and 460.8K are faster but need an adapter that supports them,
and 38.4K is slower but works almost anywhere. As with TCP, the simulator must
not run at full speed; see [CPU speed](#cpu-speed) below.

To find your COM port numbers, use either of these:

- **In the FDC+ Serial Drive Server window:** select **Serial** in the
  drop-down at the top left, then click the port drop-down to its right. It
  lists every serial port on the computer. If you plugged in a USB serial
  adapter after starting the server, click **Rescan** first.
- **In Windows Device Manager:** right-click the **Start** button, choose
  **Device Manager**, and expand **Ports (COM & LPT)**. Each port is listed
  with its number, for example "USB Serial Port (COM3)".

On macOS or Linux, use the device names instead, such as
`serial:/dev/cu.usbserial-A10K` or `serial:/dev/ttyUSB1`.

### Baud rate with the FDC+

The FDC+ serial drive runs at 403.2K, 460.8K, or 230.4K baud. These rates
usually need a USB-to-serial adapter rather than a built-in serial port. Always
choose the baud rate in the server; do not set it in the operating system's
port settings.

- **403.2K** is the default and first choice. Try it first even if you don't
  think your adapter supports it.
- **460.8K** is the second choice if 403.2K gives an error or doesn't work.
- **230.4K** works on almost every adapter. Eight inch disk operation is then
  slightly slower than a real drive; the Minidisk still runs at full speed.

If you change the baud rate in the server, make the same change on the FDC+
using its monitor.

On Linux, 403.2K needs a driver that supports arbitrary baud rates. FTDI and
CP210x adapters do; if the server reports that a rate is not supported, try the
next one.

### Baud rate with 88-2SIO serial CP/M

With the 88-2SIOJP, **76.8K** is ideal and gives performance similar to the
original Lifeboat or Burcon CP/M on a real disk drive. Not every USB adapter
supports 76.8K (FTDI adapters do). If it doesn't work, **38.4K** most likely
will. 57.6K, 19.2K, and 9.6K are also available.

### Seeing errors in altairsim

If nothing happens after `RUN FF00`, the server is not answering. The boot
PROM waits forever for the drive to be ready, just as it does with a real
FDC+, so without extra help there is no message at all.

The `SET fdc0 DEBUG=error` line in the examples above turns on altairsim's
error reports for the FDC+ serial line. altairsim then prints a message when:

- the server does not answer, for example
  `fdc0: server not answering (no STAT reply in 1 s)`, and again when it
  starts answering
- the server sends a bad or unexpected reply
- a track arrives with a bad checksum, or does not arrive in full
- the server does not accept a write

If altairsim says the server is not answering, look at the **Receive** light in
the FDC+ Serial Drive Server window:

- **Receive stays grey:** nothing from altairsim is reaching the server. Check
  that the server's connection type (Serial or TCP) and port match altairsim's,
  and on a serial line that the cable is plugged in at both ends and is a
  null-modem cable (a straight-through cable does not work).
- **Receive turns green:** data is arriving, but the server cannot understand
  it, so it does not reply. This is almost always a baud rate mismatch: make
  sure the server and altairsim use the same baud rate.

If altairsim prints no errors but nothing boots, the server is answering but
has nothing to boot from: load a bootable disk image in **Disk 0**.

`SET fdc0 DEBUG=link` shows the same errors, plus every request and every track
sent between altairsim and the server.

The `error` debug flag is newer than the `fdcplus` device itself. If altairsim
reports an unknown debug flag, your copy of altairsim is too old: update it, or
leave the `SET fdc0 DEBUG=error` line out.

### CPU speed

With the serial drive server, the FDC+ works with a 2 MHz or 4 MHz Z80 CPU
board. A 2 MHz CPU is required only for real 8" drives running original Altair
8" software (Disk BASIC, Altair DOS, CP/M for Altair) and for 1.5 MB CP/M,
because their data transfer loops depend on 2 MHz timing. Neither applies to
the serial drive. See [FDC+ Operation with a Z80 at 4MHz](https://deramp.com/downloads/altair/hardware/fdc+/Operation%20with%204MHz%20Z80.pdf).

In altairsim, the processor must have a set clock speed (`clock_hz`) rather
than run at full speed. CP/M gives up on a sector after a fixed number of
passes through a loop, so a whole track must arrive over the line within that
time. At full speed the loop ends in a few milliseconds and CP/M reports bad
sectors. A faster clock needs a faster line: 2 MHz works at every baud rate,
and 10 MHz works at 230.4K. The examples above use 2 MHz. See the `fdcplus`
section of the altairsim manual for details.

### Loading disk images

Each of the four drives, Disk 0 to Disk 3, has its own panel.

- **Load** opens a file chooser. Pick a disk image and the drive is mounted.
  The image must be writable, because the Altair can write to it.
- **Unload** unmounts the drive. Changes are already saved; every write from
  the Altair goes straight to the image file.

The file chooser starts in the folder you last loaded from.

Disk images usually have a `.dsk` extension, and you can recognize them by
size:

| Image | Size |
|---|---|
| Minidisk | 75K |
| Eight inch | 330K |
| 8Mb serial drive | 8768K |

The 8Mb image works only with a serial disk server; it looks like an Altair
eight inch drive with 2048 tracks instead of 77. The server does not care which
type is loaded, but the image type must match the drive type selected on the
FDC+.

Many disk images of original Altair software are linked from the
[FDC+ page](https://deramp.com/fdc_plus.html) at deramp.com.

### Managing files on a disk image

**Disk Manager**, at the top of the window, copies files between your computer
and CP/M disk images. Your computer's files are on the left and the disk image's
files are on the right, grouped by CP/M user number.

1. Click **Open DSK** and choose a disk image. It must not be loaded in a drive
   if you want to change it.
2. Click **Choose Folder** to pick the folder on your computer.
3. Select files on either side (Ctrl-click or Shift-click for several; Cmd-click
   on macOS), then click **Copy to DSK**, **Copy to PC**, or **Delete**.

You can also drag files. Drag selected files from one side to the other, or drop
files from Finder, File Explorer, or a Linux file manager onto the disk image's
side. Click a file to select it before dragging it. Files cannot be dragged from
the Disk Manager to other programs; drag them to the left side instead, which
copies them to the folder shown there.

After files are copied, the side they were copied to scrolls to them and selects
them.

Minidisk, eight inch, and 8Mb CP/M disks are supported. Altair DOS and Disk
BASIC disks are not, and the Disk Manager refuses to open them.

**A mounted image is read-only.** While an image is loaded in Disk 0 to Disk 3
you can copy files from it, but not change it, because CP/M keeps information
about the disk in memory. To change files on a disk the Altair is using:

1. On the Altair, return to the `A>` prompt.
2. Click **Unload** for that drive.
3. Make your changes in the Disk Manager, then click **Close**.
4. Click **Load** and choose the image again.
5. On the Altair, press Ctrl-C at the `A>` prompt before doing anything else.
   CP/M then reads the disk's directory again. Without this step, CP/M may
   write over the files you added.

This protects only against drives in the same copy of the server. Do not open an
image that another program is using.

Other details:

- **Backups:** before an image is changed, it is copied to a file with `.bak`
  added to its name, replacing any earlier backup. This is done for the first
  change after you start the program, and again for the first change after the
  image has been loaded in a drive. To go back, unload and close the image,
  then rename the backup in place of it. Clear **Back up DSK first** to turn
  backups off; the setting is remembered.
- **User numbers:** choose a user in the drop-down to see only that user's
  files and to copy files to that user. With **All users**, files go to user 0,
  or to user 3 if they are in a folder named `USER3`, for example. You can also
  select a `USER` folder to copy everything in it.
- **Put files in USER folders** sorts files copied from the disk into folders
  named `USER0` to `USER15`. It is off unless you turn it on.
- **Trim ^Z from text files** removes the padding CP/M adds to the end of text
  files. Files that are not plain text are never trimmed.
- **File names** that do not fit CP/M are shortened and changed to upper case.
  You are asked first if anything other than the case changes.
- Line endings are not changed. CP/M text files need a carriage return and line
  feed at the end of each line, as Windows text files have.

### Indicators

| Indicator | Meaning |
|---|---|
| **Receive** | Green while data is arriving from the Altair. |
| **Disk Enable** | Red when the Altair has selected this drive. |
| **Head Load** | Red when the drive's head is loaded. |
| **Track** | The current track number, also shown on the bargraph. |

When the software reads in blocks rather than whole tracks, as serial CP/M and
serial FLEX do, the label changes to **Block** and the bargraph rescales to
the highest block used.

All lights go out after 3 seconds with no activity.

### Saved settings

The connection type, serial port, baud rate, TCP port, window position,
last-used folder, and the Disk Manager's folder and options are saved when the
program exits and restored the next time it starts. Loaded disk images are not
remembered.

### Additional notes

The serial disk protocol uses tight timeouts so that disk performance is
realistic. Heavy activity on the same computer, such as video playback, can
occasionally cause disk errors on the Altair while disk I/O is in progress. If
this happens, avoid other work on the computer during disk access.

## References

- [FDC+ Enhanced Floppy Disk Controller](https://deramp.com/fdc_plus.html) -
  the FDC+ page at deramp.com, with manuals, disk images, and the original
  Windows server.
- [FDC+ Operation with a Z80 at 4MHz](https://deramp.com/downloads/altair/hardware/fdc+/Operation%20with%204MHz%20Z80.pdf) -
  which software needs a 2 MHz CPU.
- [altairsim](https://altairsim.com) - the Altair simulator, with the
  `fdcplus` device ([source on GitHub](https://github.com/deltecent/altairsim)).

## Building from source

Requires CMake 3.20+, a C++17 compiler, and git (to fetch FLTK, which is built
and linked statically).

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --config Release

The executable is `build/fdcsds` (`build/Release/fdcsds.exe` with Visual Studio).

To run the tests (about 15 seconds):

    ctest --test-dir build -C Release --output-on-failure

For a universal macOS binary, add
`-DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" -DCMAKE_OSX_DEPLOYMENT_TARGET=11.0`
when configuring.

Linux needs the X11/Wayland development packages FLTK uses, e.g. on Debian/Ubuntu:

    sudo apt install build-essential cmake git libx11-dev libxext-dev libxft-dev \
        libxinerama-dev libxcursor-dev libxrender-dev libxfixes-dev libpango1.0-dev \
        libcairo2-dev libwayland-dev wayland-protocols libxkbcommon-dev \
        libdbus-1-dev libgtk-3-dev

To build X11 only, add `-DFLTK_BACKEND_WAYLAND=OFF`.

GitHub Actions builds all three platforms on every push; pushing a `v*` tag
publishes a release.

### Source layout

| File | Purpose |
|---|---|
| `src/main.cpp` | FLTK user interface |
| `src/disk_manager.*` | Disk Manager window |
| `src/dropped_files.*` | Reads the file list from a drag and drop |
| `src/cpm_image.*` | CP/M file access on Altair disk images |
| `src/engine.*` | Protocol engine (runs on its own thread) |
| `src/transport.h` | Transport interface |
| `src/tcp_server.cpp` | TCP transport, on top of `net.h` |
| `src/serial_posix.cpp` | Serial transport for Linux and macOS |
| `src/serial_linux.cpp` / `serial_macos.cpp` | Custom baud rates, port enumeration |
| `src/serial_win32.cpp` | Serial transport for Windows |
| `src/net_posix.cpp` / `net_win32.cpp` | Sockets |
| `tests/engine_test.cpp` | Protocol engine tests |
| `tests/cpm_image_test.cpp` | CP/M file access tests |
| `tests/dropped_files_test.cpp` | Drag and drop tests |

The sources contain no conditional compilation; `CMakeLists.txt` picks the
platform files.
