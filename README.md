# Halcyon 1.9.6

An original 90s-style desktop operating system for the **Nintendo 3DS**, running
**bare metal**: no Horizon OS, no homebrew launcher, no emulator. Halcyon is a
bootable `halcyon.firm` that drives the screens, buttons, touchscreen, sound,
SD card, cameras and Wi-Fi itself, and comes with its own programs: a web
browser, email, chat, internet radio, a media player, a book reader, maps, Wikipedia,
games and more.

![Halcyon desktop on both screens](docs/screenshot-1.0.png)

## Contents
- [Features](#features)
- [What you need](#what-you-need)
- [Install](#install)
- [The demo for the HOME Menu](#the-demo-for-the-home-menu)
- [First start](#first-start)
- [Controls](#controls)
- [Building from source](#building-from-source)
- [Status](#status)
- [Licence and credits](#licence-and-credits)

## Features

**Desktop**
- Two-screen desktop: windows and the pointer move between the top and bottom screens.
- Windows you can drag, resize, maximise, minimise and close, plus a taskbar, a Start menu with folders, and desktop icons.
- Stylus, Circle Pad, D-pad and buttons; on-screen keyboard; copy, paste and Undo.
- **Themes**: complete looks in one tap, from classic grey to blurred glass or brushed silver with a dock. Save your own and share them.
- Make it yours: wallpapers (or your own picture), colours, title bars, your own icons, sounds, startup and shutdown pictures, screen savers (including animated GIFs) and brightness.
- Sleep with the lid or POWER, battery warnings, screenshots, and a freeze catcher that names a stuck program.
- **Halcyon Update**: finds, verifies and installs the newest Halcyon from GitHub, goes back to the one you had before (even without internet) or to any older release, and lets you know once a day if there is one.

**Internet** (Wi-Fi, WPA2)
- **Web**: modern pages with their style sheets (colours, sizes, boxes, columns), a Reader view that shows just the article, tables, pictures (PNG, JPEG, GIF, WebP, SVG), four tabs, history, smooth letters in three text sizes, forms, cookies, bookmarks, Find, modern JavaScript (New 3DS only; an Old 3DS has a small engine for old pages), and proxies (Protoweb) for old-web sites.
- Secure connections: TLS 1.3 and 1.2 (X25519, P-256, P-384; AES-GCM and ChaCha20-Poly1305), with certificates checked against Mozilla's root list.
- **Inbox**: notes, and email over POP3/TLS, including Gmail with Google sign-in (no app password needed). Halcyon reads mail and attachments, and alerts you to new mail; it doesn't send.
- **Radio**: internet radio (MP3 and AAC); find stations by name; sleep timer; wake to radio.
- **Podcasts**: episodes from any RSS feed; carries on where you stopped; saves episodes to the card for offline listening.
- **News** (RSS/Atom), **Weather** (Open-Meteo), **Wikipedia** (linked articles, five languages), **Maps** (OpenStreetMap, place search, offline cache).
- **Chat**: IRC rooms over TLS, with ignore and private messages off by default.
- **Calendar** with your own notes and your Google Calendar (read only).
- **YouTube**: search, categories, channels, related videos and thumbnails; plays in 144p, 240p or 360p. Subscriptions and history stay on the SD card. No account. (Unofficial: see [Status](#status).)
- **Video**: MP4 (H.264 and AAC) and Flash video (.flv) from web pages or the SD card.

**Programs**
- **Media Player**: MP3, M4A, AAC and WAV; visualizations on the top screen, an 8-band equalizer, playlists, skins, album pictures; long files carry on where you stopped.
- **Store** (New 3DS): more programs, made by anyone in JavaScript and kept apart from your files. Among them: Claude Chat (with an API key of your own) and Pocket Piano, with five famous pieces. [How to make one](docs/APPS.md).
- **Books**: manga and comics (CBZ, ZIP or folders of pictures; right to left or left to right, with zoom), and EPUB and text books on both screens, with chapters, text sizes and night pages; free classics from Project Gutenberg.
- Files (copy, rename, new folder, Recycle Bin), Pictures (slideshow, zoom, set as wallpaper), Sound Recorder, Camera (inner and outer, effects, self-timer, 640 x 480), Sketch, Abacus (scientific), and System > Clock (alarm, timer, stopwatch, world clocks).
- Games: **Chess**, **Reversi**, **Solitaire**, **Pinball** and **Sweeper**, all with Halcyon's own artwork.
- **Help** with topics and Find, and a Welcome window with tips.

![Media Player](docs/media-1.1.png) ![Themes](docs/glass-1.1.png)

![Violet Silver](docs/silver-1.1.png) ![Books](docs/books-1.1.png)

![Chess](docs/chess-1.0.png)

![Halcyon Update](docs/update-1.0.png)

Everything is Halcyon's own: the font, icons, artwork, sounds, games and code (see [Licence and credits](#licence-and-credits) for the few borrowed tables).

## What you need
- A Nintendo 3DS, 3DS XL, 2DS, New 3DS, New 3DS XL or New 2DS XL with **boot9strap** installed (for example with Luma3DS; see [3ds.hacks.guide](https://3ds.hacks.guide)). It has been run on a New 3DS XL.
- An SD card formatted **FAT32** (exFAT is not supported; cards of 64 GB and up usually come as exFAT and need reformatting).
- For the internet: a 2.4 GHz Wi-Fi network with WPA2 (or open), and a copy of your console's Wi-Fi firmware (see step 3 below).

## Install

Download from the [latest release](../../releases/latest):
- `halcyon.firm`: the operating system.
- `halcyon-sdcard.zip`: the `halcyon` folder for your SD card (wallpapers, the Gmail setup page, and folders for your own icons, sounds and pictures).

1. **Copy the firm.** Put `halcyon.firm` in `SD:/luma/payloads/` (for Luma3DS's chainloader).
2. **Copy the folder.** Unzip `halcyon-sdcard.zip` so the card has `SD:/halcyon/README.TXT` and `SD:/halcyon/wallpapers/`.
3. **Wi-Fi firmware (once, for the internet).** The Wi-Fi chip's firmware belongs to Atheros and Nintendo, so Halcyon doesn't include it; it uses the copy already in your console:
   1. Boot GodMode9, open `[1:] SYSNAND CTRNAND` > `title` > `00040130` > `00002d02` > `content`.
   2. Select the `.app` file, press A, choose the NCCH image options and decrypt it to the SD card (it goes to `SD:/gm9/out/`).
   3. Halcyon finds it there (or at `SD:/halcyon/nwm.app`). Keep it private: it's Nintendo's code.
4. **Boot it.** Hold START while powering on to open Luma's chainloader and pick `halcyon.firm`. GodMode9 (*Boot FIRM*) and fastboot3DS boot slots work too. Restarting from inside Halcyon comes straight back to Halcyon; hold START while it restarts to go through Luma instead.

To go back to your usual system, use Start > Power... > Power off.

**Updating:** from 1.0.1 on, Halcyon updates itself over Wi-Fi: Start > Halcyon Update (System > About > Updates before 1.0.3). Or copy the new `halcyon.firm` over the old one; your settings stay.

## The demo for the HOME Menu
A quick way to try Halcyon without starting the console with it: `release/halcyon-app-demo.cia` is Halcyon's **first version** (1.1) as an ordinary program for the HOME Menu. It has the desktop, its window manager and sounds, and seven programs: System, Files, Reader, Abacus, Sketch, Sweeper and Clock.

![The demo](docs/demo.png)

- **You need** a 3DS with Luma3DS, and FBI to install it (*Remote Install > Scan QR Code*, or copy the `.cia` to the card).
- It uses no internet and writes nothing to the SD card.
- Everything newer (Web, email, video, radio, Wi-Fi...) is in `halcyon.firm`.

## First start
- **Wi-Fi:** open Network Neighborhood (or System > Network), choose your network and type its password. Halcyon remembers up to 10 networks (their keys, never the passwords) in `SD:/halcyon/WIFI.CFG` and `WIFIMORE.CFG`, and joins the one that is there by itself next time.
- **Clock:** set the date and time in System > Clock (secure websites need it).
- **Email:** in Inbox, tap Mail > Account. For Gmail without an app password, open `SD:/halcyon/GMAIL-SETUP.HTML` on a computer: it walks you through a free Google sign-in key, and can include your Google Calendar.
- **Help** (Start > Help) explains every program, and the Welcome window shows tips.

Keep your SD card private: `WIFI.CFG`, `WIFIMORE.CFG`, `MAIL.CFG`, `CLAUDE.CFG` and `COOKIES.TXT` hold your sign-ins.

## Controls
| Input | Action |
|---|---|
| Stylus | tap to click, drag to drag (bottom screen) |
| Circle Pad / D-pad | move the pointer (D-pad: hold R for fast, L for precise) |
| A | click; hold to drag; press twice to open |
| B | secondary click; back / close in full-screen programs |
| X / Y | close / minimise the active window |
| START | Start menu |
| SELECT | switch windows; in the Start menu, put a program on the desktop |
| HOME | hide all windows / show them again |
| POWER | press: sleep; hold: shut down |
| Lid | close: sleep (Wi-Fi stays connected); open: wake |

## Building from source
You need `arm-none-eabi-gcc` (for example `apt install gcc-arm-none-eabi`) and Python 3.

    make            # -> halcyon.firm
    make sim        # the host simulator: build/sim/sim SCRIPT OUTPREFIX [sdcard.img]

The simulator runs the same code on a PC and writes screenshots (`.ppm`) from a script of taps and button presses (see `sim/*.txt`). With `SIM_TUN=1` it talks to the network through a TUN device.

    sudo tools/run_tests.sh   # every host test (needs root for the TUN tests)

The suites cover crypto (against RFC and FIPS vectors), RSA/ECDSA/ECDH (against Python's `cryptography`), X.509 chains, TLS 1.2/1.3 against OpenSSL, WPA2, TCP, POP3, the FAT writer (checked with `fsck`), PNG/JPEG/GIF/WebP, inflate, JavaScript (both engines, and what a page's scripts may not do), Flash video, the AAC decoder (against FFmpeg), Chess's move generator (perft), and the calculator.

Layout:

    src/arm11/   boot, screens, MMU, timers, power and RTC (MCU over I2C), touch/Circle Pad/sound (CODEC),
                 SD card, Wi-Fi (SDIO + Atheros WMI), cameras
    src/arm9/    the ARM9 stub: hands the SD slot to the ARM11, then waits
    src/common/  everything else, shared with the simulator: window manager, programs, network stack
                 (DHCP, DNS, TCP, HTTP, TLS), decoders, FAT
    demo/        the demo: Halcyon 1.1 on the 3DS's own system, through libctru
    src/app/     an app edition of today's Halcyon (unfinished)
    system/      files packed into the firm (help, sounds, licence, settings)
    sdcard/      the halcyon folder for the SD card
    store/       the Store's programs (store/apps) and its list
    tools/       font, sound and root-store generators, FIRM builder, tests
    sim/         the host simulator and its test programs

The demo is in `demo/`, and complete there. It needs devkitPro's devkitARM and libctru (`3ds-dev`), `makerom` and `bannertool`:

    make -C demo DEVKITPRO=/opt/devkitpro MAKEROM=makerom BANNERTOOL=bannertool   # -> demo/build/halcyon-app-demo.cia

`src/app/` is the start of an app edition of today's Halcyon, built from the same `src/common/` (`make app ...`). It isn't finished: on a real console its internet programs don't work yet.

## Status
Halcyon has been used day to day on a New 3DS XL. The Old 3DS (268 MHz, 128 MB) is checked on paper (memory map, the New-3DS-only parts, and the heaviest work: AAC radio, secure connections, Chess, maps), but not yet on a console: reports are welcome. Video plays more slowly there.

The YouTube program is unofficial and not connected with YouTube or Google. YouTube has no service for programs like this one, so Halcyon asks for videos the way one of YouTube's own apps does. That is not allowed by YouTube's terms of service, and it can stop working any day. The settings it uses are in `/halcyon/YOUTUBE.CFG` and can be changed without a new Halcyon. It shows no adverts and saves no videos.

Used there: Wi-Fi, the web, Gmail, Google Calendar, radio and podcasts, maps, Wikipedia, cameras, games and the rest. Not supported: 3D on the New 3DS (its 3D screen's controller is undocumented), exFAT cards, sending email, and HE-AAC's extra treble (SBR: AAC+ stations play without their top octave).

## Licence and credits
Halcyon is under the MIT-style licence in [LICENSE](LICENSE). It also contains:
- **minimp3** by lieff (public domain, CC0) for MP3.
- The H.264 decoder is Halcyon's own. The standard's number tables in `src/common/h264_tables.h` were taken from **FFmpeg** (LGPL 2.1 or later).
- **QuickJS** by Fabrice Bellard and Charlie Gordon (MIT licence) runs modern pages' scripts, with a page model of Halcyon's own (`src/js/page.js`). It runs the Store's programs too. Its mathematics come from newlib's libm.
- **Inter** by Rasmus Andersson and others ([SIL Open Font License 1.1](docs/OFL-Inter.txt)) is the smooth lettering of modern web pages; a few signs come from **DejaVu Sans**. `tools/genwebfont.py` makes `system/WEBFONT.BIN` from them.
- libwebp's VP8 tables (BSD licence, Google) for WebP.
- **libctru** by devkitPro and others (zlib licence), in the demo and the app edition only: the bare-metal edition doesn't use it.
- The five pieces in Pocket Piano (`store/apps/pocket-piano.js`) are performances from the **MAESTRO dataset v3.0.0** by Google (Hawthorne et al., ICLR 2019), under [CC BY-NC-SA 4.0](https://creativecommons.org/licenses/by-nc-sa/4.0/): share them with this credit, under the same licence, and not to make money.
- Mozilla's root certificate list, via certifi (MPL 2.0), for secure connections.
- The AAC tables (Huffman codebooks, scalefactor bands, TNS limits) are the values from ISO/IEC 14496-3, taken from FFmpeg's `aactab.c` (LGPL 2.1+).

Maps shows map data (c) OpenStreetMap contributors (ODbL). Wikipedia text is under CC BY-SA 4.0. Weather data is from Open-Meteo, and radio stations come from the Radio Browser directory. Books come from Project Gutenberg; check the copyright laws where you live before downloading.

Nintendo 3DS is a trademark of Nintendo. Halcyon is an independent project, not affiliated with or endorsed by Nintendo, Microsoft, Google, Anthropic or the Wikimedia Foundation.
