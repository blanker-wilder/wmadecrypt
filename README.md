# wmadecrypt

**offline windows media drm (wmdrm) recovery for personally protected wma files.**

for more info: see https://ayaanjm.com/wmadecrypt

wmadecrypt is a small, native command-line preservation utility program that restores supported `.wma` files affected by microsoft's old personalv2 copy-protection mechanism within windows media drm (wmdrm). 

## what the program does

- reads a supported asf/wma file and checks its encryption metadata and packet structure;
- derives the necessary legacy key material entirely offline;
- decrypts the compressed audio payload directly, without decoding or re-encoding it;
- replaces the legacy encryption header with an equally sized asf padding object and clears the encrypted-stream flag;
- writes a new wma file while keeping the original untouched;
- processes entire directories and subdirectories natively, preserving relative paths;
- rejects unsupported structures and reports truncated source data when detected.

## compatibility: will my file work?

`PersonalV2` is a label used in the license-acquisition url, not a guarantee of a single cryptographic format. different windows media versions can produce different kinds of personally protected files. this release recognizes **both tested 24-character kid shapes**: unpadded base64 and 22 base64 characters followed by `==`. the asf packet layout still has to match.

| input or feature | status |
| --- | --- |
| historical personalv2 wma with unpadded 24-character kid | supported, subject to packet-layout checks |
| single audio stream, fixed-size asf packets, one payload per packet | supported for the tested layout |
| personalv2 wma with 22 base64 characters followed by `==` | supported for the tested runtime 10.00.00.3650 rip; broader samples welcome |
| files with an extended drm encryption object | not supported |
| commercial windows media licenses, subscription services, playready and unrelated drm | not supported |
| wmv video or multiple audio/video streams | not supported |
| other asf packet layouts, fragmented or multiple payloads, unsupported audio scrambling | not supported |
| unprotected wma | you're silly! you don't need this program. |
| mp3, flac, wav, aac, mp4 and other non-asf formats | not supported |
| incomplete or damaged source files | some recoverable; missing bytes cannot be recreated |

### how to check your own file

you do not need to recognize drm headers by hand. first [build the program](#build-from-source), then point it at an original file, without specifying an output:

```sh
./wmadecrypt --key 'old recording.wma'
```

if the header check prints key information, that is an encouraging sign, but not proof that every audio packet is supported. an unsupported header or missing encryption object means that this version cannot process the file as provided. it does not prove that all recovery methods would fail.

next try the actual recovery command in [restore a recording](#restore-a-recording) and listen to the result. a playable file and a complete source are separate questions.

## download a release

prebuilt packages are attached to each github release:

- **linux:** one archive per distribution and version, e.g. `wmadecrypt-ubuntu-24.04-x86_64.tar.gz`, `wmadecrypt-debian-12-x86_64.tar.gz` or `wmadecrypt-fedora-44-x86_64.tar.gz`. each contains the command-line tool, the desktop app and an installer:

  ```sh
  tar -xzf wmadecrypt-ubuntu-24.04-x86_64.tar.gz
  cd wmadecrypt-ubuntu-24.04-x86_64
  ./install.sh            # ~/.local, or /usr/local when run as root
  ```

  `./install.sh --uninstall` removes it again. the desktop app needs the gtk 3 runtime, which desktop installations already include.
- **windows:** `wmadecrypt-windows-x86_64.zip` (64-bit) or `wmadecrypt-windows-x86.zip` (32-bit), command line only.

`SHA256SUMS` lists the checksum of every file: `sha256sum -c SHA256SUMS --ignore-missing`.

maintainers: pushing a tag named `release-v<version>` (for example `git tag release-v1.1.0 && git push origin release-v1.1.0`) builds and tests every platform, then publishes the release with all packages.

## build from source

### linux

on debian or ubuntu, if you don't already have a compiler and make:

```sh
sudo apt install build-essential
```

```sh
make
make check
```


### linux desktop gui (optional)

there is also a small gtk 3 window, `wmadecrypt-gui`, for people who would rather not use a terminal. it uses the same recovery code as the command-line tool and is built separately, so the cli keeps building with nothing but a compiler.

install the gtk 3 development files for your distribution:

| distribution | command |
| --- | --- |
| debian, ubuntu, linux mint, pop!_os, elementary | `sudo apt install build-essential pkg-config libgtk-3-dev` |
| fedora, rhel, centos stream, rocky, alma | `sudo dnf install gcc gcc-c++ make pkgconf-pkg-config gtk3-devel` |
| arch, manjaro, endeavouros | `sudo pacman -S --needed base-devel gtk3` |
| opensuse leap / tumbleweed | `sudo zypper install gcc gcc-c++ make pkg-config gtk3-devel` |
| alpine | `sudo apk add build-base pkgconf gtk+3.0-dev` |
| void | `sudo xbps-install base-devel pkg-config gtk+3-devel` |

then build and run it:

```sh
make gui
./wmadecrypt-gui
```

to add it to your applications menu (installs to `/usr/local` by default; override with `PREFIX=`):

```sh
sudo make install install-gui
```

using the window:

1. **add files…** picks one or more `.wma` files; **add folder…** picks one or more folders, which are searched recursively for `.wma` files. you can also drag files and folders from your file manager onto the list, or pass them on the command line (`wmadecrypt-gui ~/Music old.wma`).
2. under **output**, choose where the new folder should be created and give it a name. it defaults to `<folder>-restored` next to the first folder you added, just like the cli.
3. leave **keep the subfolder structure** ticked to recreate `artist/album/` folders inside the output; untick it to put every file directly in the output folder (duplicate names become `name (2).wma`).
4. press **convert all**. each row shows restored, skipped or failed with the reason; **details** shows the full log. **stop** finishes the current file and stops; **open output** opens the new folder.

the same rules as the cli apply: originals are never modified, existing files in the output are skipped rather than overwritten, and the output folder may not be inside one of the folders you added.

### windows

i've personally developed this in linux, but this can be ran on windows pretty easily with [chocolatey](https://chocolatey.org/install). open an administrator powershell terminal and install gcc, g++ and gnu make:

```powershell
choco install mingw make -y
```

from the source directory:
```powershell
make CC=gcc CXX=g++
make check
```

run it directly from powershell:

```powershell
.\wmadecrypt.exe --self-test
.\wmadecrypt.exe 'protected recording.wma' 'restored recording.wma'
.\wmadecrypt.exe 'C:\Music' 'C:\Music-restored'
```


## restore a recording

1. keep the original file, preferably in a separate backup.
2. choose an output filename that does not already exist.
3. run the tool with the original filename first and the restored filename second.
4. open the restored file in a player that can decode wma audio and listen to the beginning, middle and end.

```sh
./wmadecrypt 'protected recording.wma' 'restored recording.wma'
```

if successful, the program prints the output path, packet count and processed payload byte count. the two files may have exactly the same size; this is intentional. the encrypted audio bytes and protection fields have changed, but the container structure has not been rebuilt.

### inspect a supported file

```sh
./wmadecrypt --key 'protected recording.wma'
```

this reports the kid and derived key information after header validation, without writing an audio file. it does not validate all audio packets. an unsupported header is rejected.

### recover a collection

```sh
# recover a folder into a separate output folder
./wmadecrypt '/path/to/music' '/path/to/restored-music'

# leave off the output path to create a sibling folder called music-restored
./wmadecrypt '/path/to/music'

# scan the current working directory and create its -restored sibling
/path/to/wmadecrypt .
```

artist and album subfolders are preserved, including names with spaces and unicode. the examples above use linux shell syntax; on windows, use `.\wmadecrypt.exe` with the same arguments and windows paths. the output root is created if necessary (its parent must already exist). the input and output trees must not overlap. symbolic links and windows junctions inside the input tree are not followed, and linked directories in the output tree are refused. other file extensions are ignored. existing output files are skipped rather than overwritten. files with no legacy encryption object are skipped if their headers otherwise pass the checks; unsupported or malformed files are reported as failures. neither is copied to the output.

one failed recording does not stop the rest. the final summary reports restored files, truncation warnings, skips and failures. a batch exits with status 1 if any file or directory operation failed, even if other files were successfully restored. otherwise it exits with status 0. a truncated result counts as restored with a warning, not as a complete reconstruction of missing audio. read the individual messages and keep the source files; the destination is not a full copy of your library.

## how the recovery works

normally the historical drm client obtains a key from a license and uses it to decrypt compressed audio. the missing license was the main problem with the old collection. studying the older windows media implementation revealed a deterministic key-generation mechanism using fixed material embedded in the client and the public kid. for the supported files, the original key can be reproduced locally rather than recovered through the retired service. a different key format, even with the same personalv2 label, may not share this property.

in simplified terms:

```text
historical asf/wma file
        |
        v
validate header and identify a supported kid format
        |
        v
reproduce historical key derivation
        |
        v
decrypt each supported compressed audio payload
        |
        v
replace encryption metadata with padding
        |
        v
write a new wma file of the original size
```

the implementation uses sha-1 during key derivation and the historical asf payload cipher (rc4, des and multiswap).


## licensing and attribution

**GNU General Public License, version 3 or (at your option) any later version**, see the included [COPYING](COPYING) for the license text and [COPYING.LESSER](COPYING.LESSER) for the retained upstream terms. this license allows use, study, modification and redistribution, subject to its terms. if you distribute a modified GPL-covered program or a binary, observe the applicable source and notice requirements. the program is provided without warranty.

`cipher.c` adapts Reimar Doeffinger's 2007 `asfcrypt.c` implementation from ffmpeg, based on freeme/freeme2. the existing LGPL-2.1-or-later notice and attribution are retained in that module. the native adaptation uses its own byte-order helpers and rc4 implementation, the bundled des implementation, rewritten multiswap arithmetic and a synthetic test vector. the combined program is distributed under GPLv3-or-later, using the compatible later-version option for the LGPL code. the original module notices are not removed. this is not an ffmpeg-linked program.

the small sha-1, sha-256 and des implementations in `crypto/` are adapted from Brad Conte's [crypto-algorithms](https://github.com/B-Con/crypto-algorithms), released into the public domain by the author. `crypto/LICENSE` retains the upstream dedication and `crypto/README.md` records the upstream file identifiers and portability changes. the project remains GPL-3.0-or-later, with the existing LGPL module notices intact. these primitives are not intended for modern secure cryptography; they are here to reproduce the old format, not improve it. see also [ffmpeg's licensing page](https://ffmpeg.org/legal.html).

use the tool only where you have the necessary rights or authorization. legal rules concerning access controls and distribution vary; an open-source license does not grant rights to music or override anti-circumvention law. the project is not affiliated with microsoft. no proprietary microsoft dlls, drm stores or recovered recordings are bundled.


