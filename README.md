# Lantiq WAVE300 driver for OpenWrt

This is a port from scratch of Lantiq's GPL driver 3.4.2.0.42 (as found in Telefónica's firmware library, see [Sources](#sources)) for the Lantiq WAVE300 Wi-Fi chip with PCI ID `1a30:0700`, and the OpenWrt packages for it.

I ported the vendor driver to Linux 6.12, added a cfg80211 layer, and fixed some bugs.

The driver supports nl80211, so you can set up the radio in LuCI or in `/etc/config/wireless`.

The WAVE300 chip supports 802.11a/b/g/n with 2 spatial streams, at up to 300 Mbit/s.

Currently, the driver supports only access point mode.

More information about the chip: [DeviWiki](https://deviwiki.com/wiki/Lantiq#WAVE300) and the [OpenWrt forum thread](https://forum.openwrt.org/t/support-for-wave-300-wi-fi-chip/24690).

## How it started

At the time of writing, the project was less than a week old. One evening, while cleaning up my closet, I found an old TD-W9980 router that I had flashed with OpenWrt 18 or 19 a few years ago and updated to OpenWrt 25 a few months ago. The router was unused, and its 5 GHz Wi-Fi had never worked.

That evening, I asked Claude whether it could fix the 5 GHz Wi-Fi on my router. Its answer began: "Not realistically, no". It said that nobody had got the WAVE300 working in over 10 years, and that a fix meant a new driver without chip documentation: "That's months of work, and OpenWrt would never accept it because of the blobs." It advised me to use the router only as a DSL modem or to retire it.

I replied: "Months of work for me. Hours for you." Claude agreed that writing the code would be fast, but expected dozens of test rounds with no guarantee of success, and said: "It will never be official OpenWrt. You'd be running your own custom build forever."

Claude asked whether I had a router and what ran on it. I replied that I had one with the official OpenWrt 25, and that the driver had to work with that release's kernel. Claude rebuilt the Linux 6.12.112 kernel of OpenWrt 25.12.6, ported the vendor driver of about 106,000 lines to it, and started a new control layer for nl80211 and cfg80211. It built the first test kit about 50 minutes after my first message, and wrote a handoff for Claude Code 25 minutes later.

Then I opened Claude Code and asked: "can you check what's going on here?" It said that the driver was ready, but nobody had tested it, and told me to run the test kit on the router. Instead, I gave it the router's address and let it run the tests itself. In the first 6 hours after the handoff, the router hung about 9 times, and I had to power-cycle it each time. A fix to the driver's DMA buffers ended that series of hangs. By the next morning, the access point worked with WPA2, LuCI and 40 MHz channels, and unloading and reloading the driver no longer crashed the kernel or needed a reboot. Recovery after a firmware crash and extra networks followed that day, and client mode worked the day after. On the fifth day, I started this repository to rebuild that work from the GPL source in clean commits.

Welcome to the singularity.

## Routers

- TP-Link TD-W8980 and TD-W9980: the WAVE300 is the 5 GHz radio. Subtarget `xrx200_legacy`, image profile `tplink_tdw8980`.
- TP-Link Archer VR200 and VR200v (**UNTESTED**): the WAVE300 is the 2.4 GHz radio. Subtarget `xrx200`, image profiles `tplink_vr200` and `tplink_vr200v`.

## What works

Tested and working on a TD-W9980 v1 with OpenWrt 25.12.6:

- Open networks.
- WPA2-PSK with CCMP.
- WPA/WPA2 mixed mode (`option encryption 'psk-mixed'`).
- Protected management frames (`option ieee80211w`).
- 20 and 40 MHz channels.
- The automatic channel choice (`option channel 'auto'`).
- 5 networks on the radio.
- Hidden networks (`option hidden`).
- The MAC address filter (`option macfilter`, `list maclist`), with allow and deny lists.
- Client isolation (`option isolate`).
- LDPC (`option ldpc`).
- The inactivity limit (`option max_inactivity`).
- The transmit power (`option txpower`). The driver applies the new value on restart.
- Retry limits (`iw phy <phy> set retry`).
- Fixed transmit rates (`iw dev <if> set bitrates`).
- The list of connected devices in LuCI and `iwinfo`, with signal, rates, and counters.
- Radar channels (DFS): the firmware checks the channel for radar, and the driver switches to another channel when the firmware reports radar.
- Recovery after a firmware crash: the driver restarts the chip and the networks in about 1 second, and the devices rejoin.

## Limitations

### Not supported by the chip or its firmware

- WPA3.
- The RTS threshold (`option rts`), because the WAVE300 is a single-radio chip.
- The noise level and SNR in LuCI: the firmware does not report a usable noise value.

### Not supported by the driver

- Client mode (`option mode 'sta'`).
- WPA1-only devices in mixed mode: the driver passes only the WPA2 element to the firmware.
- The MAC address filter on the second and later networks: hostapd passes the driver only the first network's list.
- The fragmentation threshold (`option frag`).
- Antenna selection (`option txantenna`, `option rxantenna`).
- The router's Wi-Fi LED.

## Installing

GitHub Actions runs `build.sh` for each push and pull request. Download the artifact `wave300-<subtarget>` of a run. It contains:

- `openwrt-25.12.6-lantiq-<subtarget>-<profile>-squashfs-sysupgrade.bin`: an OpenWrt 25.12.6 image with LuCI and the driver. Flash it with `sysupgrade`, or in LuCI under System, Backup / Flash Firmware.
- `kmod-ltq-wave300-*.apk`: the driver modules `mtlk.ko` and `mtlkroot.ko`. OpenWrt loads them at boot, `mtlk.ko` with the module parameter `ap=1`.
- `ltq-wave300-firmware-*.apk`: the firmware files and the ProgModel files. The driver loads the firmware into the chip at startup, and the ProgModel files whenever a network starts. The package installs both in `/lib/firmware`.

The 2 packages together take about 650 KB, which probably would not fit in the free flash space of the official image on the TD-W9980. Install the driver with the image and `sysupgrade` instead.

## Building

`build.sh` needs Docker. It runs the OpenWrt 25.12.6 SDK and ImageBuilder in an x86-64 container:

```sh
./build.sh xrx200_legacy    # or: ./build.sh xrx200
```

`build.sh` copies the packages to `bin/<subtarget>/`, and the ImageBuilder writes the images there. On the first run, Docker downloads the SDK and the ImageBuilder into the container image. The SDK downloads the source tarballs into `dl/`. To download the SDK and the ImageBuilder from another server, set `OPENWRT_MIRROR`, for example, `OPENWRT_MIRROR=https://ftp.snt.utwente.nl/pub/software/openwrt`.

## Layout

- `src/`: the driver source.
- `package/wave300/`: the driver package `kmod-ltq-wave300`.
- `package/wave300-firmware/`: the firmware package `ltq-wave300-firmware`.
- `package/wave300-vendor/`: a package that produces no `.apk` file. It extracts the firmware, the ProgModel files, and the tarball of the radio library (rflib) from the vendor GPL tarball `o2_IAD_6441_FW_1.01.40-GPL.tar.bz2`. The SDK checks the vendor tarball's SHA-256 hash.
- `package/wave300-rflib/`: a package that produces no `.apk` file. It unpacks the rflib source, and the driver package copies it into `src/wireless/driver/rflib/`.
- `docker/`: the Dockerfile and the script that runs in the container.

## Sources

The driver is based on the sources in o2's GPL archive [`o2_IAD_6441_FW_1.01.40-GPL.tar.bz2`](https://library.telefonica.de/firmware/o2_IAD_6441_FW_1.01.40-GPL.tar.bz2) from Telefónica's firmware library. The repository's first commit, [`7cf9d5a`](https://repo.or.cz/wave300.git/commit/7cf9d5a), is Petr Cvek's import of the same source from https://repo.or.cz/wave300.git. It exactly matches the driver source in the GPL archive. I also took 3 of Petr Cvek's bug fixes: [`c52ec44`](https://repo.or.cz/wave300.git/commit/c52ec44), [`2c11c7a`](https://repo.or.cz/wave300.git/commit/2c11c7a), and [`3474fe1`](https://repo.or.cz/wave300.git/commit/3474fe1).

Petr Cvek says in the README of his repository: "the source codes for v3.4 rflib are yet to be found", so he used rflib 3.5 with the 3.4 driver. However, the rflib 3.4 sources were in the same GPL archive all along.

Lantiq licensed the driver under "GPL or 2-clause BSD". See [`src/LICENSE`](src/LICENSE).

## Credits

Special thanks to all the people who ported the driver before me.

- Petr Cvek: fixes to the vendor driver 3.4 to keep it working with newer kernels in OpenWrt, and rflib 3.5 from Lantiq's driver 3.5.0.0.53, https://repo.or.cz/wave300.git and https://repo.or.cz/wave300_rflib.git.
- Ahmar (@ahmar20): Petr Cvek's port with a build procedure for OpenWrt 18.06, which Ahmar tested there without WPA/WPA2, https://github.com/ahmar20/wave300-openwrt.
- Thi Garlet (@garlett): fixes for kernel 5 and a build script for Ahmar's repository, https://github.com/garlett/wave300.
- Jorge Amorós-Argos, Vittorio Alfieri (@vittorio88), @Mandrake-Lee, @damiankaczkowski, @christianheyl, Bruno Pena (@brunompena), @kbridgers and @paldier.

## No warranty

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

## Disclaimer

This is a hobby project for educational purposes only, to revive old hardware that belongs in e-waste recycling. The author is not affiliated with Metalink, Lantiq, Intel, MaxLinear or any later owner of the WAVE300, and does not intend to infringe their intellectual property. All their copyrights apply. The firmware files are Lantiq's, taken unchanged from o2's GPL archive. All product names and trademarks belong to their owners.
