# DiscTransfer verification

## V0.2.2 battery display

The MIPS emulator runs the SDK LVGL code with simulated gauge files in a temporary directory. Production reads the firmware gauge at `/sys/class/power_supply/cw221X-bat`. The emulator verifies immediate display, the three-second refresh interval, 0% and 100%, charging and discharging, 15% and 16%, missing current, invalid capacity, missing files and recovery. The test checks that the indicator is on the top layer, does not intercept taps and fits over the password title. The transfer, Wi-Fi and keyboard smoke tests also run with the indicator visible.

Physical validation is pending. On a DISC, compare the percentage with the stock UI, then connect and disconnect USB during a transfer. Allow one refresh interval after the gauge changes. Check the indicator at the 80% charging protection limit if enabled. A zero or negative current should hide the bolt even with USB connected. Do not deliberately drain the battery during a write.

## V0.2.0 release checks

All network transfer tests used synthetic files and a temporary filesystem. No real TF card was mounted. No firmware files were written. The host session denied WSL access, so the SDK C compiler ran in an isolated x86-64 Linux guest. Go 1.27.5 cross-compiled the helper on Windows. The WSL wrapper was syntax-checked with Bash, and its build stages were checked separately. It still needs a start-to-finish run inside the user's Ubuntu installation.

| Check | Result |
| --- | --- |
| SDK snapshot | Exported aebf97fe15fa25cf7fab8b80f7188d6e4fe21792 with LF and executable modes preserved. Original working tree left alone. |
| Foreground ELF | SDK GCC 8.3.0, MIPS32r2 O32 little-endian non-PIE. Interpreter /lib/ld-linux-mipsn8.so.1. Maximum GLIBC symbol version 2.28. Dependencies libc, libm, libdl and libpthread. |
| Service ELF | Static Go executable, ELF32 MIPS little-endian O32, soft-float, no Go or SSH runtime to install on DISC. |
| Wi-Fi simulation | Accepted both manager modes with and without trailing arguments. Blocked ordinary playback and similar invalid flags. Checked scan records, WPA2 and open configurations, successful save, recall, forget, disconnect, DHCP deconfiguration and cleanup using mocked commands. |
| MIPS execution | QEMU Malta 24Kf, Debian MIPS little-endian Linux 6.1, 192 MiB guest RAM, virtual adapter named wlan0 and tmpfs mounted at /tmp/sdcard. Both binaries returned their version. The UI smoke test used the SDK libraries and a memory display. |
| UI and IPC | Rendered ten 360 × 360 frames. The simulated pointer tested short taps, a 1.2 s switch to symbols and a 1.5 s return to letters, Show/Hide with input preservation, saved network display, custom password save, listener start, stop and reset to random. Simulated a selected access point and navigation back. The UI launched the actual helper, read its READY record and stopped it while retaining the simulated link. Credentials, storage and rate shown in the screenshots are examples. |
| WinSCP | Windows WinSCP.com 6.5.6.16502 connected to the MIPS service via loopback port forwarding. Verified host fingerprint, logged in with a custom SFTP password, listed the card root, downloaded a fixture under /apps, created a folder under /Podcasts, uploaded 1,677,721 bytes, listed, renamed, downloaded, compared all bytes and removed file and folder. Default temporary file handling completed. |
| FileZilla | Debian FileZilla 3.63.0 fzsftp engine ran in the MIPS guest. Verified password authentication, folder creation, listing, upload, download and clean close. The 131,072-byte original, remote file and downloaded file had identical SHA-256 values. The Windows FileZilla GUI has not been tested. |
| Go tests on MIPS Linux | All six passed. Added read-only tree checks, cross-directory rename denial, successful ordinary writes, saved WPA key retrieval and deletion, custom login verification, wrong password rejection and reset. Checks include UTF-8 paths and round trips, directory batches, three parallel connections and refusal of a fourth, password rotation, session stop, bad credentials, command and shell refusal, forwarding refusal, alternate subsystems, traversal, symlinks, hard links and chmod. |
| Release assembly | Ran Makefile packaging against the compiled executables and compared the installed file hashes. Verified shell LF, manifest, 160 × 160 icon, ELF headers and ZIP integrity. |

In V0.1.0, a preliminary Windows-hosted test server hit an invalid-handle error during os.Root.Rename. The actual target is Linux. The native Linux implementation passed both the rename tests and the real Windows WinSCP client transfer. A Windows server is outside this project's scope.

## Repeatable checks

Run `make test` in the Linux build environment for the simulated Wi-Fi workflow and Go loopback tests. The latter create temporary directories and use an OS-assigned local port. The Go tests never invoke the device entry point. To compile the Go test suite for an isolated little-endian Linux MIPS emulator, run the following after building the project.

```sh
cd server
CGO_ENABLED=0 GOOS=linux GOARCH=mipsle GOMIPS=softfloat \
  go test -mod=vendor -c -o ../build/server-tests .
```

Run `./server-tests -test.v -test.timeout=90s` in the guest. Use an ordinary Unix filesystem for test fixtures because the suite also checks link rejection.

`make build/screens SDK_ROOT=/path/to/sdk-export` builds a separate emulator-only test. Run it only in a disposable, network-isolated Linux MIPS guest with its own wlan0 address, procfs, writable tmpfs mounted at /tmp/sdcard, a matching loader and SDK shared libraries. Put disc-sftp next to screens. In the disposable guest only, create /usr/data/fiio and seed the simulated Home Audio profile with `printf '%064d' 1 | ./disc-sftp --remember 486f6d6520417564696f`. This test changes application settings. Never run it against real profiles. This test briefly opens the real listener and writes eleven raw RGBA frames in its working directory. It does not emulate a physical LCD, real WLAN association, or actual power-key events. Neither test binary ships on the TF card.

## DISC acceptance checklist

1. Use a backed-up card on firmware with third-party app support. Record firmware version, kernel version, free memory, card filesystem and mount point. Confirm the package launches from the file browser installation record and returns to the original player.
2. Verify display rotation, all edge buttons, keyboard layouts, long or non-ASCII SSIDs, wrong-password recovery, WPA2, an open hotspot, re-scan, manual disconnect and reconnect. Return to the main page several times. The IPv4 address must survive navigation. Test Show/Hide and short and long presses on 1#. Exit, launch again, choose the saved SSID and connect with an empty field. Check replacement after success and Forget.
3. Before starting, confirm no listener. Start, verify the full host fingerprint and try WinSCP and Windows FileZilla on the same trusted LAN. Check browse, nested folders, non-ASCII filenames, upload, rename, overwrite, download and deletion on disposable music files.
4. Compare checksums for a large album. Observe throughput, RAM, remaining storage, battery and DHCP renewal. Test the actual card's large-file limit. Check cancellation, client resume and recovery with little free space.
5. Stop during a disposable transfer. Confirm open sessions close, Wi-Fi stays associated and the next start rotates both credentials. Verify network loss or an address change stops the listener. Check that /apps and reserved directories can be read but cannot be modified. The firmware filesystem and links outside the TF card must remain inaccessible. With the service stopped, set a custom password, exit and reopen the app, check login, then switch back to Random.
6. Test **Exit**, **Key → Exit app**, firmware long press, and launch again. Check that the listener and owned wireless helpers are gone and the original Wi-Fi and playback controls recover. Avoid physically removing the running application's TF card.

