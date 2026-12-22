# DiscTransfer

[![Latest release](https://img.shields.io/github/v/release/JackLiu56/DiscTransfer?style=flat-square&color=166454)](https://github.com/JackLiu56/DiscTransfer/releases/latest)
[![Release asset downloads](https://img.shields.io/github/downloads/JackLiu56/DiscTransfer/total?style=flat-square&color=316859)](https://github.com/JackLiu56/DiscTransfer/releases)
[![GitHub stars](https://img.shields.io/github/stars/JackLiu56/DiscTransfer?style=flat-square&color=a34429)](https://github.com/JackLiu56/DiscTransfer/stargazers)
[![Buy Me a Coffee](https://img.shields.io/badge/Buy%20Me%20a%20Coffee-Support%20my%20projects-yellow?logo=buymeacoffee)](https://www.buymeacoffee.com/jackliu56)

SFTP file transfer for the FiiO SNOWSKY DISC. This is an independent application for firmware that already supports third-party apps. It runs from the TF card and requires no firmware changes. It serves SFTP only. The current version is in [VERSION](VERSION). Replace all files in the existing application folder when upgrading, including the helper and Wi-Fi script.

**Validation level** — Compiled for MIPS and exercised under Linux emulation. Physical DISC acceptance is still pending. See [TESTING.md](TESTING.md) for the exact checks and limitations.

![DiscTransfer screens rendered with the SDK LVGL library under emulation](assets/screens.png)

> [!WARNING]
> **Data Safety & Disclaimer**
>
> Before using DiscTransfer, please back up all important files on your TF card to a separate storage device.
>
> DiscTransfer provides read and write access to files on your TF card. Accidental deletion, file overwriting, interrupted transfers, unexpected power loss, or software defects may result in data loss or corruption.
>
> This software is provided "as is", without warranty of any kind. The author assumes no responsibility for any data loss, file corruption, or other damages arising from its use.
>
> **Use DiscTransfer at your own risk. Always keep a backup of your important files.**

## Install and connect

1. Extract the `DiscTransfer-VX.Y.Z-TF.zip` asset from the desired release to the TF card root. Merge the `apps` directory with any existing one. Keep `apps/disctransfer/` intact. Back up important data before the first trial. The share now covers the entire card.
2. In the DISC file browser, open `apps/disctransfer/app.json`, confirm installation, and start **DiscTransfer** from the application menu. The launcher keeps an install record using its standard mechanism. Leave the card inserted.
3. Select **Find networks**. Tap a visible open or WPA/WPA2 Personal network. For protected networks, use **ABC**, **abc** and **1#** to switch keyboard layouts, then tap **Connect**. A mode key changes the layout once on release. **Show** and **Hide** only affect text currently being entered. Accepted keys are 8–63 printable ASCII characters or a 64-digit hexadecimal PSK. Hidden SSIDs, enterprise authentication, captive portals and WPA3-only access points are unsupported.
4. Once connected, use the back arrow. The Wi-Fi session stays up. Check the IPv4 address on the home screen. Connect the computer to the same LAN. Optionally configure a password as described below, then select **Start SFTP**.
5. Use the values below. Choose SFTP explicitly. Do not save the temporary password.

| Field | WinSCP | FileZilla Site Manager |
| --- | --- | --- |
| Protocol | SFTP | SFTP – SSH File Transfer Protocol |
| Host | IPv4 shown on DISC | Same IPv4 |
| Port | 2222 | 2222 |
| User | disc | disc |
| Password | Your custom password or displayed token including hyphens | Same value, preferably Ask for password |
| Remote path | / | / |

Tap **Key** and compare the entire Ed25519 SHA-256 fingerprint before trusting the server. Read all three lines in order without spaces. The host key changes on every server start, even when using a fixed password. Only random passwords rotate. If a client has a cached host key, verify the new fingerprint on the DISC before accepting a replacement. Never accept a mismatch. Prefer session-only trust when available.

## Battery display

The top of every screen shows the DISC battery level. A mint lightning bolt indicates positive charging current. At 15% or less, the indicator turns red unless the battery is charging. Two dashes mean the level is unavailable. A reading of 0% is a valid empty battery.

DiscTransfer checks the stock CW221X gauge every three seconds. It only reads capacity and current. The firmware still controls USB power and charging protection. A connected cable may supply power without charging the battery. Older firmware can report zero current even when charging, so the bolt may stay hidden.

## Credentials

**Wi-Fi.** A successful protected connection and DHCP lease save a per-SSID WPA key automatically. When a network says **Saved**, select it, leave the input empty and press **Connect**. Entering a new password instead replaces the saved profile only after success. Use **Forget** on that screen to delete the saved key. Disconnect first if that network is active. There is no automatic association on launch. Previously saved credentials are never filled into the visible text field.

**SSH authentication for SFTP.** Stop the listener before changing the password. On the home screen, tap **Password / Random** or **Password / Custom**. Type 10–64 printable ASCII characters, check with **Show** if needed, and tap **Save**. A successful save returns to the home screen. The password applies to the next start and persists across app restarts. **Random** deletes the saved verifier and restores rotating passwords. A custom password cannot be read back. This does not change the Linux login, enable an SSH shell or affect the Wi-Fi password.

**Storage.** Profiles are stored in the device data directory `/usr/data/fiio/disctransfer/`, outside the TF card and SFTP root. The app uses a private directory and owner-only files. The Wi-Fi helper derives a [WPA PSK](https://w1.fi/wpa_supplicant/devel/sha1-pbkdf2_8c.html) using the exact SSID bytes. A supplied 64-digit raw PSK is used directly. The stored PSK itself grants network access and must be protected. A custom SFTP password is stored as a [salted bcrypt hash](https://pkg.go.dev/golang.org/x/crypto/bcrypt). No plaintext password is saved in the application folder. Other privileged apps on this device must still be trusted. Firmware app removal may leave private settings behind. Use **Forget** and **Random** before uninstalling to clear individual credentials. No firmware image, OS account or system service is modified.

## Card sharing

Remote `/` maps to the TF card root at `/tmp/sdcard`. Browse and download ordinary files across the card. Create, upload, rename, overwrite and delete files in ordinary directories including Music and Podcasts. These operations can affect existing data. Refresh the firmware's music library after returning to the player if needed.

The following top-level names and their contents are read-only over SFTP. Matches ignore case and trailing spaces or dots. The server also compares identities for filesystem aliases. All root names starting with `$` are protected.

```text
apps   System Volume Information   $RECYCLE.BIN   RECYCLER
lost+found   LOST.DIR   FOUND.000   EFI   boot   System   Android
.Spotlight-V100   .Trashes   .fseventsd   .Trash-1000   .TemporaryItems
.fiio   .system   autorun.inf   desktop.ini
```

This is an explicit list, not automatic detection of every vendor-specific system file. Read-only means clients can still download those files. Check for sensitive files before sharing your card. On clients caching a starting directory, navigate to `/` to see the new root.

- The home screen shows active SFTP sessions, aggregate file data per second and available space on the card. A client may open multiple sessions. FileZilla can keep one browsing session and two transfers open. Set its simultaneous transfer count to two or fewer.
- Finish pending writes before tapping **Stop SFTP**. A forced stop or lost connection may leave partial files. Client-managed resume and temporary names such as WinSCP's `.filepart` are supported through positioned writes and renames. There is no server-side rollback.
- Stopping SFTP leaves Wi-Fi connected. Tap **Wi-Fi** and select the connected access point to disconnect, or turn Wi-Fi off. Switching networks stops the service first. A lost address or card stops the service. Restart it manually once the issue is resolved.
- Tap **Exit** when stopped, or **Key → Exit app** while running. Compatible firmware also provides the long power-button exit. A normal exit stops SFTP before releasing the network and display. To uninstall, use firmware app management, then remove only the application folder if desired. Music remains on the card.

## Rebuild with WSL Ubuntu

The source archive includes the application, vendored Go dependencies, Makefile, design assets, tests and notices. The SDK and compiler stay in the user's existing checkout. Run these commands in **x86-64 Ubuntu under WSL2**. The example uses the default Windows SDK path on drive E.

```sh
sudo apt-get update
sudo apt-get install -y make git curl ca-certificates unzip tar gzip dpkg \
    libgmp10 libmpfr6 libmpc3 zlib1g libstdc++6
# From the directory containing the source zip, in WSL
mkdir -p "$HOME/disc-work"
# Substitute the exact file name of the downloaded source archive.
unzip DiscTransfer-V0.2.2-Source.zip -d "$HOME/disc-work"
cd "$HOME/disc-work/DiscTransfer"
bash build-wsl.sh
```

Use a Linux build directory without spaces. The script defaults to `/mnt/e/Documents/snowsky_disc_third_party_application`. For another checkout, set `SDK_REPO=/path/to/repo` before invoking it. The default local SDK revision is `aebf97fe15fa25cf7fab8b80f7188d6e4fe21792`. To build against the public SDK used in CI, set `SDK_COMMIT=6289c1dde513f51773eb4c9e9f6382515e772755`. The checkout must contain the selected commit.

The script uses a read-only Git archive with automatic CRLF conversion disabled to extract a private SDK copy under `build/tools/`. This preserves LF, executable modes and case-sensitive header names. The first run downloads Go 1.27.5 for Linux amd64 and, only if needed by the SDK's GCC 8, libisl19 from the Debian archive. It checks the pinned SHA-256 values and uses a project-local cache. It runs tests and builds both executables. No SDK files are patched. Keep all shell scripts LF-only.

**Output** — Copy `build/tfcard/apps/disctransfer/` into `apps/` on the card. Run `explorer.exe build/tfcard` from WSL to open the staging folder. Keep the binaries executable on filesystems that store Unix permissions.

### Manual Makefile workflow

With an LF-clean SDK export, working host libraries, GNU make and Go 1.27.5 on PATH, these commands run offline. For the pinned release, the vendor tree is already present.

```sh
export SDK_ROOT=/absolute/path/to/sdk-export
make test
make -j2 package
"$SDK_ROOT/toolchain/bin/mips-linux-gnu-readelf" -h -d -l -V build/disctransfer
"$SDK_ROOT/toolchain/bin/mips-linux-gnu-readelf" -h build/disc-sftp
```

`make ui` builds the foreground binary with the SDK compiler. `make server` builds the independent static MIPS little-endian helper with Go. `make clean` removes the project build directory, including its local SDK/tool cache. Rebuild from clean when changing SDK snapshots. Use `--version` on either executable for a smoke test without opening hardware.

## Automatic GitHub releases

Keep the contents of `DiscTransfer/` at the repository root, including `.github/workflows/release.yml`, `VERSION`, `tools/` and `server/vendor/`. Enable GitHub Actions. Allow the workflow to create tags and releases using the built-in `GITHUB_TOKEN`. No personal access token or separate SDK secret is required.

The first commit containing `VERSION` establishes the baseline. Push normal work as often as needed. To release, edit only the root [VERSION](VERSION) once the code is ready. Use three decimal components without a prefix or leading zeros. For example, to move from 0.2.0 to 0.2.1, use the following commands on the default branch or merge the change into it.

```sh
printf '0.2.1\n' > VERSION
git add VERSION
git commit -m "Release V0.2.1"
git push
```

The [workflow](.github/workflows/release.yml) uses a [push path filter](https://docs.github.com/en/actions/reference/workflows-and-actions/workflow-syntax#onpushpull_requestpull_request_targetpathspaths-ignore) for `VERSION`. The version job compares both ends of the push on the default branch, including pushes with several commits. It skips a missing file, an unchanged number, whitespace edits and existing `VX.Y.Z` tags. An invalid new number fails before compilation. Make the version bump a small separate push when changing hundreds of files because GitHub limits path filters to the first 300 changed files.

The build job checks the release logic, fetches the [pinned public SDK](https://github.com/GoldMinerFangFish/snowsky_disc_third_party_application/commit/6289c1dde513f51773eb4c9e9f6382515e772755), runs the Wi-Fi and Go tests, then uses the same build script as WSL. The toolchain, headers and libraries in this snapshot match those used from `aebf97f`. The Makefile sets the version in the DISC UI, both `--version` outputs and the installed NOTICE. It leaves the firmware manifest schema unchanged.

Only the publish job has repository write access. After checking the archives, it [creates the release](https://cli.github.com/manual/gh_release_create) at the exact push commit with a matching tag, generated notes and three assets.

| Asset example | Contents |
| --- | --- |
| `DiscTransfer-V0.2.1-TF.zip` | Ready-to-install `apps/disctransfer/` |
| `DiscTransfer-V0.2.1-Source.zip` | Tracked source files, workflow, tests and vendored Go modules under `DiscTransfer/` |
| `DiscTransfer-V0.2.1-SHA256SUMS.txt` | SHA-256 checksums for both archives |

Do not create the tag manually. A failed build cannot publish. For a transient failure, rerun the failed jobs in Actions. If a tag already exists, inspect the existing release and use a new version for a correction. Protect the default branch and review changes to workflows before merging.

### Verify the release locally

Run `sh tests/release.sh` on Linux to test the version gate in a temporary Git repository. To reproduce the packaging step, use a clean Git checkout with `zip` and `unzip` installed, run `bash build-wsl.sh` and then `bash tools/package-release.sh "$(sh tools/version.sh)"`. The files appear under `build/release/`. This command does not create a tag or contact GitHub. A source ZIP without Git history can still build the TF card directory using `bash build-wsl.sh`.

## Implementation and isolation

| Component | Responsibility |
| --- | --- |
| `src/main.c` | 360 × 360, 32-bit double-buffered fbdev, 180° LVGL rotation, cst816t discovery, signal handling and display restoration |
| `src/home.c` | Touch navigation, credentials, host key, network checks, storage, throughput and the SFTP lifecycle |
| `src/process.c` | Private Unix socket pairs, foreground child ownership and parent-death handling |
| `src/wifi.c`, `wifi.sh` | Firmware rfkill, wlan0, wpa_supplicant, wpa_cli and a renewing udhcpc client. The radio survives page navigation |
| `server/device_linux.go` | Verify the wlan0 address, pin the direct card mount, enter the TF root, drop Linux capabilities, set resource limits and bind IPv4 |
| `server/settings_linux.go` | Wi-Fi key derivation and profiles, SFTP password verifier and private local settings commands |
| `server/service.go` | SSH handshake, per-start secrets, request filtering, concurrency, transfer counters and shutdown |
| `server/files.go` | SFTP v3 operations rooted in a single directory, streaming directory listings, file type checks and byte accounting |

The SDK exposes no Wi-Fi server API. This app uses the radio flow from Wooden Fish at `aebf97f` and accepts both `mq_player --app` and `mq_player --app-power` as complete arguments. A normal player process blocks startup. The helper owns only the processes it starts. The temporary WPA configuration is private to a randomly named directory under /tmp and is cleared after reconfiguration. No Bluetooth, DAC or PCM initialization is required. The manifest keeps firmware power management and long-press exit enabled.

The UI uses the SDK MIPS32r2 O32 hard-float toolchain, its LVGL 8.4 and FreeType libraries, and its fbdev/evdev sources. It uses the firmware Source Han font for SSIDs when available. No separate libdisc_hw or audio dependency is needed. The SFTP process has no shared C ABI with the UI. A separate `CGO_ENABLED=0 GOOS=linux GOARCH=mipsle GOMIPS=softfloat` build avoids a target OpenSSL installation. The trade-off is a roughly 5 MiB binary and a Go runtime during server use or short local settings operations. The Go heap target is a soft 20 MiB budget, not an RSS guarantee. Device throughput, free RAM and battery cost must be measured on hardware.

The server uses [Go SSH](https://pkg.go.dev/golang.org/x/crypto/ssh), [pkg/sftp request handlers](https://pkg.go.dev/github.com/pkg/sftp), and [os.Root](https://go.dev/blog/osroot). Dedicated handlers keep access policy and counters independent of a future browser interface. This avoids shipping a login daemon or relying on firmware accounts, shell commands, /etc/passwd edits, external sftp-server or a writable SSH configuration.

- The listener starts only on request and binds the verified wlan0 IPv4 on port 2222. A new Ed25519 host key is generated per start. Random authentication uses 60 bits of randomness per start. Three authentication attempts per connection, a 20-second handshake window, a five-minute read-idle timeout and up to three TCP connections bound resource use. Keepalives may extend a session.
- Only one session channel and an exact SFTP subsystem request per connection are allowed. Shell, exec, PTY, forwarding, SCP command mode and other subsystems are unavailable. No client-supplied string is sent to the Wi-Fi shell helper.
- The server requires a direct mount at `/tmp/sdcard`, procfs mount information, chroot privileges during startup and Linux no-new-privileges support. Unsafe roots and detected submounts anywhere under the card are rejected. Before listening, it changes root to the pinned card directory, applies the directory owner's credentials where applicable, drops Linux capabilities and limits file descriptors. There is no fallback to the system filesystem.
- Every exposed path is relative to an open root. Client dot components are normalized in the virtual namespace. Symlinks, multi-link regular files, devices, link creation, chmod and chown are blocked. Use ordinary UTF-8 names without backslashes, colons or line breaks. FAT/exFAT naming, maximum sizes and time precision still apply.
- Keep the device on a trusted LAN. Anyone with the current password and network access can alter shared files. Do not expose the port to the Internet. As with other DISC applications, the installed TF card binaries and scripts must be trusted. Do not edit or remove them during use.

## Troubleshooting

| Symptom | Check |
| --- | --- |
| No Wi-Fi or startup rejected | Launch from the app menu, use compatible firmware, confirm the WLAN tools exist, and check that no other network manager owns wlan0. |
| Cannot save or key not saved | Check that /usr/data/fiio is writable and the private settings directory does not grant access to other users. A Wi-Fi session can stay connected even if saving fails. |
| No IP | Check the access point and password, DHCP availability and the network's supported security type. |
| Cannot isolate TF card | Verify the exact mount path, no nested mounts, and support for chroot and Linux privilege controls. The server stays off on failure. |
| Connection timed out | Verify SFTP, the current address and port, LAN client isolation and active session count. |
| Permission or timestamp error | Check free space and card write access. Disable transfer options that try to preserve Unix owner or permissions. |
| Wrong host key | Compare the current on-screen key again. Cancel if the fingerprint differs. |

See [NOTICE.txt](NOTICE.txt) and [licenses](licenses/) for upstream notices. The application does not install a daemon, modify startup scripts, flash firmware or add a web service.

