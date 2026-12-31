# ProsperoLight user guide

[← Back to README](../README.md) · [Video and performance](PERFORMANCE_GUIDE.md) · [Troubleshooting](TROUBLESHOOTING.md)

ProsperoLight streams applications and the desktop from a compatible Sunshine host to a homebrew-enabled PlayStation 5. A wired connection for both systems is recommended, particularly at high resolution or frame rates.

## Requirements

- A PS5 with a **compatible homebrew environment and title loader already installed**. This project does not provide an exploit or loader.
- A PC with [Sunshine](https://github.com/LizardByte/Sunshine) or a compatible GameStream host. **PyroWave** requires a host version that explicitly supports that codec; ordinary Sunshine works with H.264/HEVC.
- A working local network. Ethernet is strongly recommended; Wi-Fi quality varies.
- For Wake-on-LAN, a PC whose firmware/BIOS/UEFI, NIC driver and operating system support Wake on Magic Packet, on the same IPv4 broadcast domain as the PS5.
- A DualSense controller or a USB keyboard for the launcher. Additional controllers and supported USB keyboard/mouse devices can be used during streaming.

### Confirming the PC certificate (after 1.000.200)

The PIN exchange saves a certificate for the PC address and Sunshine port you paired. On the first upgrade from a version without saved host certificates, pair each PC once. A changed address, port or host certificate also requires pairing again. Confirm the PIN on the intended PC. Your existing client key and other PCs' certificates are retained.

## Install or update

### Install from a published release

1. Download the appropriate **`PPSA99002.zip`** and its checksum file from [GitHub Releases](https://github.com/BlackBearRevived/ProsperoLight/releases). Read the release notes: the `main` branch can contain features not yet shipped in a release.
2. Verify the ZIP against the accompanying `SHA256SUMS`, then extract it on your PC.
3. Fully close ProsperoLight on your console. Upload the **entire** `PPSA99002/` directory to `/data/homebrew/`, resulting in `/data/homebrew/PPSA99002/eboot.bin`. Do not upload only `eboot.bin` or the ZIP itself.
4. Refresh or restart your title loader (for example, ShadowMountPlus), or restart the console. Launch ProsperoLight and check its version in the launcher.

Releases also include **`PPSA99002.pkg`**, the same app as a fake-signed PS5 package, for installing with a package installer instead of copying the folder. Use either the folder or the package, not both. **Do not leave an old `PPSA99002.exfat` or `PPSA99002.ffpfsc` mounted alongside the folder copy**: duplicate title registrations can cause an older version to launch. App-folder deployment and release behavior are detailed in [Release packaging](RELEASE_ZIP.md).

> **VRR metadata changes:** The PS5 can cache a title's declared HFR/VRR capabilities when it registers the app. After updating to a build with changed `sce_sys/param.json` capabilities, you may need to remove its home-screen registration and let your title loader register it again. Do not delete `/data/prosperolight` as part of that process. See [Configuration](CONFIGURATION.md#frame-pacing-and-vsync).

### Update from inside the app

A compatible folder installation can offer **Update now** when an updated release is listed by [prosperostore.net](https://prosperostore.net/). The app downloads and verifies the release, then closes while an update helper installs it. The update may not be offered for unlisted, image-based or development builds. Use the manual method above when needed.

> **1.000.350 and earlier:** the catalog lists these versions without the version field those builds compare, so they never offer **Update now**. Update them once from [GitHub Releases](https://github.com/BlackBearRevived/ProsperoLight/releases); later releases read the catalog's version instead.

> **Note for older installs:** Builds that still query `homebrew.page` do not follow HTTP redirects. After the catalog moved to prosperostore.net, those builds may not see in-app updates and should be updated manually from [GitHub Releases](https://github.com/BlackBearRevived/ProsperoLight/releases).

Settings and pairing data are normally stored outside the application folder and survive a regular update.

## Sharing a PS5

**Settings → General → Profiles** starts at **One for everyone**. With filesystem access, choose **One per PS5 user**, then fully close ProsperoLight and reopen it under your account. Each user gets a one-time copy of the shared PCs and preferences on first launch. The launcher keeps the account it opened with for the entire session. Close it before another person launches it, including from a forwarder.

- **Client identity** defaults to **Shared with the console**. Anyone using that identity can use the console's existing pairings. Choose **Own identity**, restart and pair each PC again to give this user separate credentials. Each identity has its own console name. Switching back restores the console identity and its name.
- **Copy settings from** imports saved preferences from the shared profile or another user who has opened a profile. It keeps your PCs, per-PC overrides and pairing credentials. The import runs on your next launch.
- Choose **One for everyone** and restart to return to the original shared data. The individual profiles stay on disk for later use.

Profiles organize a household's settings. They do not lock other users out of shared PCs. Updates, diagnostic logs and shader caches remain console-wide. If the app has filesystem access but cannot identify the foreground user in per-user mode, it exits before opening a PC.

## Connect to a PC

Before pairing, open **Settings → General → Console name** to choose how your PS5 appears on the PC. ProsperoLight picks a name such as `PS5-3F9A` once and saves it with your settings. Use **About** to check which console you are managing on the PC.

1. Start Sunshine on your PC and ensure its streaming services are reachable from the PS5.
2. Open ProsperoLight, choose a discovered PC under **PCs**, or choose **Add a PC** and enter its IP address or host name.
3. Select **Pair this PC**. Enter the PIN on the PC's **PIN** page within about two minutes. If the PC requires a device name, copy the console name shown with the PIN. If the field is optional, leave it blank to use the name sent by ProsperoLight.
   With Apollo you can start on the PC instead: see [One-time PIN](#one-time-pin-apollo).
4. Open **Games**, choose **Desktop** or another application, and launch it with **Cross**.
5. End a session with **Touchpad + L1**. ProsperoLight returns to the launcher; by default, the host app keeps running so it can be resumed.

### One-time PIN (Apollo)

Create the PIN on the PC first, then finish pairing from the couch:

1. In Apollo's web interface, open **PIN**, choose the one-time PIN (OTP) tab and enter a passphrase of at least 4 letters or digits. Apollo shows a 4-digit PIN that works once, for 3 minutes. If you also enter a device name there, Apollo uses it instead of the console name.
2. In ProsperoLight, select the PC under **PCs** and choose **Use one-time PIN**. Type the PIN, then the passphrase. Capital letters matter.

If the PIN or passphrase does not match, try again: the PIN stays valid until its 3 minutes are over. ProsperoLight does not save or log either of them.

The button appears for an unpaired Apollo PC. Sunshine has no one-time PINs, and Vibepollo's web interface cannot create one, so those PCs show **Pair**.

On builds after 1.000.200, if you choose a different app while one is running, the launcher identifies both apps. Choose **Cancel** to keep the current session, **Quit and switch** to stop the running app and launch the target, or **Resume stream** when the running app is in the library. Quitting the app can lose unsaved progress.

You can save up to eight PCs. On builds with per-PC certificate pins, hold **Cross** on **Remove** to delete the selected local entry and its pin. **Unpair** keeps the entry and removes its pin. On hosts without a client-side unpair route, revoke the PS5 in the host’s paired-client list if you also want to remove the host’s authorization. Removing or unpairing one PC preserves access to the others. A host advertising itself on the LAN may appear again after a new discovery scan.

### Favourites, hidden apps, sorting and search

Press **Triangle** on the **Games** page to open the menu of the selected app:

| Item | What it does |
| --- | --- |
| **Add to favourites** / **Remove from favourites** | A favourite has a star and comes before the other apps in every order |
| **Hide this app** / **Unhide this app** | Leaves the app out of the page. The running app is always listed |
| **Game settings** | Stream settings of the selected app only; see [Settings for each game](#settings-for-each-game) |
| **Search** | Opens the on-screen keyboard, then lists only the apps whose name contains the text |
| **Sort in the PC's order** | The order Sunshine lists them in (the default) |
| **Sort by name** | Alphabetical, ignoring case and accents |
| **Sort by recently played** | The last app you started from this PS5 first. Apps not started yet follow in the PC's order |
| **Show hidden apps** | Lists hidden apps too, marked **Hidden**, so you can unhide them |

A search ignores case and accents and finds hidden apps only while they are shown. **Circle** on the page clears it, as does searching for nothing. It is not kept when you choose another PC, start a stream or close ProsperoLight. The keyboard types Latin letters, digits and `' - : .` only. In the keyboard, **Square** deletes, **L1** types a space and **Options** searches.

If every app is hidden, the page says so and **Cross** shows them again.

These choices are kept on the PS5, separately for each PC, and removing the PC deletes them. Nothing changes on the PC. ProsperoLight knows an app by its name: one renamed on the PC counts as a new app, and one that is removed and added back keeps its choices. A [forwarder](FORWARDER.md) can still start a hidden app. **Recently played** starts empty and counts streams started from the launcher or a forwarder.

### Host names and changing addresses

**Add a PC** takes an IPv4 address, an [IPv6 address](#ipv6) or a host name, with a port such as `:48989` if the PC does not use the default one. A name ending in `.local`, such as `my-pc.local`, is looked up on the local network with mDNS, so the router does not need to know it. Windows, macOS and Linux with Avahi answer to their computer name followed by `.local`. mDNS does not cross routers, VLANs or most VPNs: use an address or a DNS name there.

If a PC saved by IP address gets a new one, search for PCs again. ProsperoLight recognizes the PC, checks that it still has the certificate you paired with, then updates the saved address and keeps the pairing. A PC with another certificate is listed separately and the saved one stays as it was.

A PC saved by name keeps that name when a search finds it. If the name does not answer on the current network, for example a public DNS name used at home, the list also shows the address that was found. The pairing works for both.

### IPv6

Use IPv6 to reach a PC whose internet connection has no public IPv4 address. The console needs an IPv6 address of its own from the router. Streaming on the home network works as before without it.

- **Address:** enter `2001:db8::10`, or `[2001:db8::10]:48989` with a port. The **IPv6** layout of the on-screen keyboard has the digits, letters and brackets. Link-local addresses (`fe80::…`) are not supported.
- **Host name:** a DNS name can have an IPv4 and an IPv6 address. ProsperoLight tries IPv4 first and IPv6 a quarter of a second later, then streams over the one that answered. `.local` names use IPv4 only.
- **On the PC:** Sunshine, Apollo and Vibepollo listen on IPv4 only by default. Set **Address family** to **IPv4+IPv6** in the web interface (**Configuration → Network**), or `address_family = both` in the configuration file, and restart the host.
- **Firewall:** IPv6 has no port forwarding. Allow the host's ports to the PC's IPv6 address in the router's firewall and in the PC's own: TCP 47984, 47989 and 48010, and UDP 47998 to 48000 with the default port. Do not open 47990, the web interface.

Many PCs change their temporary IPv6 address daily. Use the stable one, or a dynamic DNS name.

A PC saved by IPv6 address keeps it when a search finds the PC's IPv4 address. PC search and Wake-on-LAN use IPv4. Detailed statistics show **IPv4** or **IPv6** in the **Link** row.

### Check the connection to a PC

**PCs → Check connection** asks the selected PC a few short questions and shows:

- whether its HTTP and HTTPS ports answer (47989 and 47984 by default);
- whether it still accepts this PS5's pairing;
- the average response time of ten requests, with the fastest and slowest. A wide range points to an unsteady network, often Wi-Fi.

It starts no stream and starts or closes no app. It does not measure speed or packet loss: for PyroWave, [test the network](#test-the-network-for-pyrowave). For any codec, play for a minute or more, and the launcher [suggests a bitrate](PERFORMANCE_GUIDE.md#bitrate-suggestions) when the stream gives a reason to.

### Test the network for PyroWave

**PCs → Test network** finds the highest PyroWave bitrate that the network between the PC and this PS5 carries reliably. It takes about 30 seconds:

1. The PC sends test packets for two seconds at a time, at several bitrates. The PS5 measures how many are lost and how late they arrive.
2. The best bitrate, a little lowered, is repeated with the packet bursts of a real stream at your frame rate. It has to pass twice in a row.
3. The result is shown with the bitrate you use now. **Use for this PC** saves it as this PC's PyroWave bitrate. **Not now** or **Circle** changes nothing.

**Cancel** or **Circle** stops the test at any time. The test starts no stream and no app. Other codecs, other PCs and the main settings are never changed.

The action appears for an online, paired PC that runs Vibepollo 2.0.1 or newer and can encode PyroWave. Sunshine and Apollo have no such test.

| Message | What to do |
|---|---|
| **The PC answers, but its test packets do not arrive** | Allow Vibepollo's UDP traffic in the PC's firewall. Between networks, the router must let the PS5 and the PC exchange UDP packets. |
| **The PC is streaming or being tested** | Close the stream on the other device, or wait a few seconds, and try again. |
| **No reliable bitrate was found** | Use wired Ethernet and stop large downloads, then try again. |
| **The PC stopped answering** | Use **Check connection**. |

The test measures the network only. PyroWave above 500 Mbps can also be more than the PS5 decodes smoothly at 4K, so the result says so when it is that high. With **Diagnostic logs** on, the session log has a `network-test` line for each measurement.

### Naming your console

Choose a name such as `Living Room PS5` that you can recognize in the PC's paired clients list. Use 1–32 characters from `A–Z`, `a–z`, `0–9`, spaces, `-` and `_`. A name cannot consist entirely of spaces. In the on-screen keyboard, **Triangle** switches case, **L1** inserts a space, **Square** deletes a character, **Options** saves and **Circle** cancels.

ProsperoLight sends this name the next time you pair with a PC. Sunshine and Vibepollo may use the name entered on the PC instead. Changing the name on the PS5 leaves existing pairings and their permissions alone. To change an existing entry, rename it on the PC if the host offers that option.

### Sunshine on a non-default port

Sunshine normally uses **47989** as its base port. Discovered hosts advertise their configured port. For a manual host, enter `192.168.1.50:48989` (replace the address and port with yours), or use **PCs → Change port**. An empty port entry restores the default. Each saved PC keeps its own host port.

### Wake a saved PC

ProsperoLight can wake a saved PC after learning a valid MAC from Sunshine. Pair with Sunshine first, then refresh the selected PC while it is awake; the MAC is stored in configuration and survives restart. Sunshine exposes the real MAC to authorized HTTPS clients, while unpaired HTTP `/serverinfo` returns a zero placeholder that ProsperoLight ignores. An older configuration that migrates to version 9 starts with no saved MAC, so each saved PC must answer a paired refresh once while awake before it can be awakened later.

When a saved PC is known offline and has a valid learned MAC, the primary PC button changes from **Try again** to **Wake PC**. Confirming it sends IPv4 Wake-on-LAN packets in the background and changes the button to disabled **Checking**. Without a learned MAC, **Try again** performs the normal refresh and no wake packet is sent. ProsperoLight never offers wake while the PC is online, and wakes a PC by itself only with the setting below.

The sender uses the selected PC's configured IPv4 address or resolved IPv4 result when available, limited broadcast `255.255.255.255`, and active non-loopback IPv4 interface broadcast addresses. It sends the standard 102-byte magic packet to deduplicated ports: `9`, `47009`, Sunshine HTTP base + `9`, `10`, `11`, `13`, and `21`. Port `7` is not used, and no `/24` or other subnet size is assumed. Routed/VLAN broadcasts, IPv6, and router or relay configuration are outside this implementation.

The PC must already support wake from the selected power state. Check firmware/BIOS/UEFI **Wake on Magic Packet** or equivalent, the NIC driver's wake setting, the operating system's wake policy, and the motherboard's standby/soft-off power. Wired Ethernet is the most reliable path; Wi-Fi wake support varies. Windows Fast Startup can make a "shutdown" behave like a hybrid state and may prevent wake from a full shutdown; test the exact sleep/shutdown state you intend to use. ProsperoLight does not change these settings.

After a successful send, ProsperoLight checks the selected PC every second for up to 30 seconds, then returns to its normal health cadence. **Wake packet sent** only confirms that at least one complete 102-byte datagram left the console. It does not prove that the PC woke. The PC waking and the launcher returning online are separate observations; if it does not appear, the launcher stops checking rather than asserting that wake failed.

A deliberate port change treats the endpoint as a different Sunshine instance and clears its saved identity and MAC until a refresh identifies it again. Missing or malformed `<mac>` data in a later response never erases a valid stored MAC. See [Troubleshooting](TROUBLESHOOTING.md#wake-pc-is-missing-or-the-pc-does-not-wake).

#### Wake the PC when ProsperoLight starts

Turn on **Settings → PC settings → Wake PC at start** for a PC you want woken automatically. It is **off by default** and set for each PC. When ProsperoLight starts and that PC is offline, it sends the same packets as **Wake PC**, once:

- Only the PC last selected is woken, or the one a [forwarder](FORWARDER.md) names. Other saved PCs are left alone.
- The PC must have a learned MAC. ProsperoLight first checks three times that the PC does not answer, so the packet can take several seconds to go out.
- It happens once each time the app starts. Coming back to the launcher after a stream never wakes the PC, so you can put it to sleep from the stream. If the PS5 rests with ProsperoLight open, resuming it may not count as a start.
- A forwarder waits up to 90 seconds after the packet for the PC to answer, instead of giving up after about 15.

### Put a PC to sleep

On the **PCs** page, an online, paired PC that runs Vibepollo 2.18.9 or newer has a **Sleep** action after **Check connection**. Sunshine, Apollo and older Vibepollo versions have no request for it, so the action is not shown. During a stream, a [server command](#pc-commands-apollo-and-vibepollo) can still do it.

Allow it on the PC first; it is off for every device:

1. Open Vibepollo's web page and go to **Devices**.
2. Edit this PS5 and turn on **Allow this device to put the PC to sleep**. This is separate from the streaming permissions.

**Sleep** asks before it does anything. The page then shows **Going to sleep** until the PC stops answering, and after that the PC is offline and can be woken with **Wake PC**. If the PC still answers after 30 seconds, a message says that it did not go to sleep; ProsperoLight does not ask it again by itself.

A PC that is in use refuses to sleep. A game you left with **Disconnect** counts too. If a game is running, the question names it and offers **Quit game and sleep**; unsaved progress is lost. Another device's stream or a remote session is never ended: the message says that the PC is in use.

See [Troubleshooting](TROUBLESHOOTING.md#the-pc-does-not-go-to-sleep-or-wakes-up-again).

### Multiple controllers

Up to four PS5 controllers can join the same streaming session. Turn on another controller and select a separate PS5 user when prompted, before or during the stream. The first controller controls the on-screen keyboard and mouse-mode toggle; **Touchpad + L1** and **Touchpad + R1** work on every controller. The host and individual games determine whether PlayStation-specific feedback is available.

### Controller battery

With **Settings → Controller → Send battery to PC** on (the default), the PC sees each DualSense's battery level and whether it is charging. On Windows with Sunshine or Vibepollo, programs that read PlayStation controllers, such as Steam, show it; Windows' own Bluetooth settings do not, because the host's virtual controller is a USB device, which Steam also shows as connected by USB.

An app on the PS5 cannot read the controller battery, so when a stream starts ProsperoLight sends a small helper, [ps5-hid-service](https://github.com/BlackBearRevived/ps5-hid-service), to the payload loader on port 9021. The helper answers only the console itself and exits a minute after the stream stops asking. ProsperoLight asks it every 30 seconds, so a new level or a plugged-in cable can take up to half a minute to show. If the helper cannot be sent (no payload loader on port 9021), stops answering, or answers with invalid data, every controller goes back to an unknown battery and the stream carries on unaffected. Settings then shows **Send battery to PC** grayed out with "Battery helper not working"; the next stream tries the helper again, and the setting returns once it works. With **Diagnostic logs** on, `[battery]` lines in `logs/debug-trace.txt` record the helper being sent and each battery update.

## Controls

The **touchpad button** is a click: press the touchpad down while using the second button. Create and PS remain console-owned; the special Back and Guide shortcuts send host-side actions.

### Launcher

| Input | Action |
| --- | --- |
| D-pad / left stick | Navigate PCs, games and settings |
| Cross | Select, pair, launch or confirm |
| Circle | Close a prompt, clear a search or go back one level |
| Hold Circle for 2 seconds on the PCs page | Close ProsperoLight; release to cancel |
| Square | Stop the running host application |
| Triangle on the PCs page | Rediscover Sunshine hosts |
| Triangle on the Games page | Favourite or hide the selected app, open its settings, search, sort the page, show hidden apps |
| L1 / R1 | Switch launcher pages |
| Options | Open the Settings grid |

### Streaming

| Input | Action |
| --- | --- |
| **Touchpad + L1** | End stream and return to launcher |
| **Touchpad + R1** | Cycle Compact → Detailed → Graphs → Off |
| **Touchpad + Square** | Toggle controller/mouse mode (first controller) |
| **Touchpad + Options** | Open/close the stream menu (first controller) |
| **Touchpad + Triangle** | Toggle on-screen keyboard (first controller) |
| **Touchpad + L3** | Send Back to host |
| **Touchpad + R3** | Send Guide to host |
| USB keyboard/mouse | Forward supported keys, clicks and scrolling to the host, except the [keyboard shortcuts](#usb-keyboard) |

In mouse mode, the left stick moves the pointer and the right stick scrolls (up/down, and left/right sideways; push further to scroll faster; a push close to straight up, down or sideways stays on that axis). The stream menu's Settings choose what the right stick does: **Smooth scroll** (the default, in fifths of a wheel notch), **Scroll by notch** (whole notches, for programs that ignore smaller steps) or **Pointer** (either stick moves the pointer, as in Moonlight). Cross/Circle/Square map to left/right/middle click, L1/R1 to side buttons, and the D-pad scrolls one notch per press. The touchpad also works like a PC touchpad: slide one finger to move the pointer (faster slides go further), tap for a left click, tap with two fingers for a right click, and slide two fingers to scroll. To drag, tap and then touch again at once, slide, and lift to drop; two quick taps are a double click. Pressing the touchpad down, as in the Touchpad shortcuts, never clicks or moves the pointer. The mouse speed setting applies to the touchpad too. The **stream menu** (Touchpad + Options) offers Keyboard (Triangle), Mouse mode (Square), Shortcuts (L1), Statistics (R1), [Send text](#send-text-to-the-pc), Settings (Options), PC commands (when turned on for the PC), Back to game (Circle), Disconnect (the game keeps running on the PC) and Quit game (press Cross twice; the game is closed on the PC).

The **on-screen keyboard** is a full-size keyboard: Esc and F1-F12, the main block, the navigation cluster, arrows and the numeric keypad. It comes in two layouts, **US** and Brazilian **ABNT2** (with Ç and the ´ ~ ^ ` ¨ dead keys); pick the one the PC uses in the stream menu's Settings (the default follows the launcher language). Keys are sent by physical position, so the PC's Windows keyboard layout decides the character, as with a USB keyboard. D-pad navigates (hold to repeat), Cross types, Square deletes, L1 types a space, Triangle latches Shift, Options sends Enter, and Circle closes it. Ctrl, Alt, AltGr and Win latch for the next key, so Ctrl then C sends Ctrl+C; pressing a latched modifier again sends it on its own (Win opens Start). Caps Lock toggles on the PC.

The stream panel is shown in English, or in Portuguese when the launcher language is Portuguese. **Shortcuts** sends Windows shortcuts to the PC (Task Manager, Alt+Tab, Alt+F4, Alt+Enter, Start, Win+D, Win+E, Game Bar, recording and screenshot). **+ New shortcut** opens the keyboard: Cross marks up to four keys, Square clears them, Options saves. Your shortcuts are kept in `prosperolight-shortcuts.txt` next to the settings; Square deletes the selected one.

**Settings** in the menu change the performance statistics, their style (compact, detailed or graphs) and the size of compact and detailed views (small, medium or large), statistics at start, mouse mode, mouse speed (25-300%), [gyro aiming](#gyro-aiming) and the keyboard layout without leaving the game. With Vibepollo on the PC, they also [change the bitrate](#change-the-bitrate-during-a-stream). Resolution, frame rate and codec stay in the launcher's Settings and in the [settings of each game](#settings-for-each-game).

### Change the bitrate during a stream

Open the stream menu (Touchpad + Options), choose **Settings** and go to **Bitrate**. Left and Right change it in steps of 10 Mbps, and the running stream follows shortly after your last press, without reconnecting. The row then shows the value the PC applied, which can be lower than the one you asked for.

- The change lasts for this stream. **Save bitrate for this PC** keeps the applied value for this PC and codec, like **Bitrate** in [Settings for each PC](#settings-for-each-pc). For a game with a bitrate [of its own](#settings-for-each-game) the row is **Save bitrate for this game** and changes that one.
- The PC must run **Vibepollo** with support for changing a running stream (2.18.9 has it). With Sunshine or Apollo the row is dimmed and says so.
- If the row says **Not allowed by the PC**, allow **View stream** for this PS5 in Vibepollo's web page.
- The range is 10-300 Mbps for H.264 and HEVC. PyroWave goes up to 500 Mbps: Vibepollo applies no more than that to a running stream, or less if the PC has a lower limit. A PyroWave stream that started above 500 Mbps can be lowered, after a second press, but not raised above 500 again until the next stream.
- Most graphics cards change the bitrate without interruption. If the encoder cannot, Vibepollo restarts it, which may cause a short hitch.

#### Automatic bitrate

Turn on **Automatic bitrate** in **Settings → PC settings**, or in the stream menu's **Settings**, where it also takes effect at once. It is **off by default**, set for each PC, and needs Vibepollo like the **Bitrate** row.

- **It lowers the bitrate** when frames are lost in two of the last five seconds, or decoding is too slow in three of them, and at once when [decoding falls so far behind](PERFORMANCE_GUIDE.md#when-decoding-falls-behind) that waiting frames are discarded. Usually it goes to three quarters of the current value, and to as little as half when many frames are lost, but not below 5 Mbps.
- **It raises the bitrate slowly**, by at most a tenth of your bitrate at a time, after at least 20 clean seconds in which the stream used the bitrate it had. If the trouble comes back, it returns to the value that worked and waits twice as long before the next try, up to about five minutes.
- **Your bitrate is the upper limit** and stays in the **Bitrate** row; the **Automatic bitrate** row shows what the PC uses now. **Save bitrate for this PC** keeps your value, not the lowered one. Turning automatic bitrate off returns to your bitrate.
- With **Detailed** statistics, **Auto bitrate** shows the current value and why it last changed.
- A PyroWave stream above 500 Mbps that is lowered stays at 500 Mbps or less until the next stream.
- Loss that has nothing to do with the amount of data, such as a weak Wi-Fi signal, can still lower the bitrate without helping. Turn it off there.

### USB keyboard

A USB keyboard connected to the PS5 controls ProsperoLight together with the controller. Button hints show keys after a key press and controller buttons after a button press. PS5 menus and the home screen are not affected.

| Key | In the launcher and the stream menu |
| --- | --- |
| Arrows | Move (hold to repeat) |
| Enter | Cross: open or confirm |
| Esc | Circle: go back; hold it on the PCs page to close ProsperoLight |
| Tab / Shift+Tab | R1 / L1: next or previous page |
| Page Down / Page Up | R2 / L2 (launcher only) |
| F1 | Options: Settings |
| F2 | Triangle: the page's menu |
| Delete | Square: stop the running app |

In a text field (an address, port, console name, one-time PIN, passphrase or search) type on the keyboard: Backspace deletes, Enter confirms and Esc cancels. Keys type as on a US keyboard, and each field accepts the same characters as its on-screen keyboard, which keeps working with the controller.

| Key | During a stream |
| --- | --- |
| **Ctrl+Alt+Shift+O** | Open/close the stream menu |
| **Ctrl+Alt+Shift+S** | Cycle the statistics view |
| **Ctrl+Alt+Shift+Q** | End the stream; also cancels while connecting |

Every other key goes to the PC. The PC sees Ctrl, Alt and Shift of a shortcut but not its letter. While the stream menu is open no key reaches the PC, and opening or closing it releases the keys that are held. With a keyboard connected, a stream also starts without a controller.

### Send text to the PC

**Send text** in the stream menu sends a whole text at once, such as a password, a link or a chat message. You see it before the PC gets it, and accents and symbols arrive as written whatever keyboard layout the PC uses. Write up to 500 characters with the on-screen keyboard or a USB keyboard (US layout), then choose:

| Action | What it does | Works with |
| --- | --- | --- |
| **Type it on the PC** | Types the text where the PC's cursor is and closes the menu | Hosts that support Moonlight text input, such as Sunshine, Apollo and Vibepollo |
| **Copy to the PC's clipboard** | Puts the text on the clipboard, to paste with Ctrl+V. Asks for a second Cross | Apollo and Vibepollo on Windows |
| **Hide text** | Shows a dot for each character | |

| Controller | USB keyboard | On this page |
| --- | --- | --- |
| Cross | Enter | Use the selected key or action |
| Square (hold to repeat) | Backspace or Delete | Delete the character before the cursor |
| Triangle / L1 | Shift / Space | Shift for the next character / a space |
| R1 | Tab | Change the last character to its next accented form: e, é, è, ê… Also ? to ¿, ! to ¡ and $ to € |
| Options | F1 | Type it on the PC |
| Circle | Esc | Back to the menu |

The keyboard's arrows, Home, End and Del move the cursor and delete on the page; its Enter goes to **Type it on the PC**. Keys that write nothing, such as Ctrl, are dimmed. With the **ABNT2** layout the dead keys join the next letter. After typing on a USB keyboard, Enter types the text on the PC, and the Right arrow goes to the other actions. A text is one line; press Enter on the PC with the normal on-screen keyboard. The keyboards have Latin letters only.

To copy to the clipboard, the PC must allow it: in Apollo's or Vibepollo's web page, open the client (this PS5) and allow **Clipboard Set**, then start the stream again. The action is not shown when the PC does not have it: Sunshine, and Apollo on Linux.

**Privacy:** the text is sent only when you choose one of the two actions. The PC's clipboard is never read. The text is never saved or logged, even with **Diagnostic logs** on (its length can be). It is erased from the PS5 after it is sent, when you leave the page and when the stream ends. A text on the clipboard can be read by other programs on the PC, and Windows may keep it in its clipboard history, so type passwords instead.

### Gyro aiming

With gyro aiming, turning the controller left, right, up or down moves the PC's mouse, while the sticks, buttons and triggers still reach the game as a gamepad. It is for games that accept a gamepad and a mouse at the same time; some games ignore one of them or keep switching their button prompts, which ProsperoLight cannot change. It works with any virtual controller the PC creates, Xbox or PlayStation, and only with the first controller.

It is **off by default**. Open the stream menu (Touchpad + Options) and choose **Settings**:

| Setting | Values | Default |
| --- | --- | --- |
| **Gyro aiming** | Off, While L2 is held, Always | Off |
| **Gyro sensitivity** | 25-400% | 100% |
| **Invert gyro vertical** | Off, On | Off |

- **While L2 is held** suits games that aim with L2, which still reaches the game. To recentre the controller, release L2, move it back and press L2 again.
- **Gyro sensitivity** is separate from **Mouse speed**. 100% is 20 mouse counts for each degree; how far the camera turns also depends on the game's own mouse sensitivity.
- If the pointer drifts, put the controller on a table for two seconds: ProsperoLight measures the gyro at rest and corrects it.
- A game can have its own mode; see [Settings for each game](#settings-for-each-game).
- Gyro aiming stops while the stream menu, the on-screen keyboard or the PS5's own menus are open.
- **Use either this or Steam Input's gyro to mouse, not both.** ProsperoLight still sends the controller's motion to a PC that asks for it, so with both on the mouse moves twice.

### Reconnect after a network drop

When the network fails during a stream, ProsperoLight shows its connecting screen with **Reconnecting to the PC** and tries for up to 60 seconds to resume the same game with the same settings. While it waits for the PC, the bar shows the time that is left. **Hold Circle** for a moment, or press **Touchpad + L1**, to stop and return to the launcher. A quick tap of Circle does nothing, because you may still be pressing it for the game.

- It only resumes. If the game is no longer running on the PC, or the PC runs another app, it stops and says so; it never starts, closes or switches a game.
- The game keeps running on the PC while the network is down. Pause it first if you can: ProsperoLight cannot do that for you.
- Mouse mode, the statistics view and a muted microphone stay as they were.
- After three drops in five minutes it returns to the launcher. Look at the network, or lower the bitrate.
- It does not reconnect when you disconnect, quit the game or reach the idle time, when the PC ends the stream, within 30 seconds of a [PC command](#pc-commands-apollo-and-vibepollo) such as sleep, or when a first connection never shows a picture.

It is **on by default** and set for each PC: **Settings → PC settings → Reconnect automatically**.

### Disconnect when idle

Turn on **Settings → PC settings → Disconnect when idle** to end a stream you walked away from. It is **off by default** and set for each PC: choose 10, 20, 30, 60 or 120 minutes. The time starts at the first picture and starts again with every input.

When the time is up, a 60-second countdown shows at the top of the picture. Press any button to keep streaming. That press is not sent to the game, and the idle time starts again. If nothing happens, the stream ends and the launcher says why.

**On idle** chooses what happens to the game:

- **Disconnect** (default) keeps it running on the PC, so you can resume it.
- **Quit game** closes it on the PC. Unsaved progress is lost.

This choice applies to idle stops whatever **Quit host app after stream** says.

Buttons, sticks, triggers and the touchpad of any controller count as input, and so do a keyboard and a mouse connected to the PS5. A button that stays held, stick drift, a finger at rest, controller motion, the microphone, and a controller that connects or disconnects do not. A long video or cutscene without input does reach the limit, so pick a time that is longer than those.

### PC commands (Apollo and Vibepollo)

Apollo and Vibepollo can run commands on the PC that you set up in their web page (**Server Commands**), such as sleep, lock or restarting Steam. ProsperoLight can run them during a stream. It is **off by default** for each PC: turn on **PC commands** under **Settings → PC settings**. The stream menu then has a **PC commands** row with the PC's commands, in the PC's order. Stock Sunshine has no commands, and the page says so.

The PC only lists commands to a client it allows to run them: in Apollo's web page, open the client (this PS5) and allow **Server Commands**. If the PC lists none, the page says whether the PC does not offer commands, does not allow this console or has none set up. The list is read when the stream starts, so changes on the PC show from the next stream.

On the PC commands page, Cross runs the selected command, Square opens its options, Triangle shows or leaves out hidden commands and Circle goes back. Each command's options are kept for this PC by command name:

| Option | Meaning |
| --- | --- |
| **Show in Shortcuts** | Lists the command at the top of the stream menu's Shortcuts, where Cross runs it |
| **Ask before running** | On by default. Used when **Ask before PC commands** is set to Marked commands |
| **Hide** | Leaves the command out of the list (Triangle shows it again) and out of Shortcuts |
| **After running** | Stay in the stream (default), Disconnect (the game keeps running on the PC) or Disconnect and close ProsperoLight |

**Ask before PC commands** (PC settings) chooses when a command needs Cross pressed twice: **Always** (default), **Marked commands** (only those with Ask before running on) or **Never**. **Reset PC command options** opens a confirmation for the selected PC. Confirming brings back hidden commands and clears their per-command options. The PC-wide confirmation policy stays the same. The PC does not report whether a command worked: ProsperoLight shows that it was sent. With **Diagnostic logs** on, the session log records the commands the PC listed, the permission it reported and each command sent.

See [DualSense support](DUALSENSE.md) for available motion, touch, light bar, rumble and adaptive-trigger forwarding and its host-side limitations.

## Settings overview

Press **Options** from PCs, Games or About to open Settings. Move with the D-pad or left stick and press **Cross** to open a topic. Each tile shows part of your current setup.

![The nine Settings topics with the current values for a sample PC](images/settings-topics.png)

| Left | Center | Right |
| --- | --- | --- |
| **Stream quality** · Resolution, FPS, codec, bitrate, HDR and chroma | **Video** · TV output, picture size, pacing, V-Sync, VRR and frame generation | **Picture calibration** · SDR adjustments, test pattern, HDR tone mapping and upscaling |
| **Audio** · Channels, menu sounds and microphone | **Controller** · Speaker volume, battery and stream shortcuts | **PC settings** · Network, display matching, host options and PC commands |
| **Decoder** · Native pipeline, CPU cores and buffering | **Diagnostics** · Statistics, graphs and logs | **General** · Language, console name and profiles (when available) |

Use **Up/Down** to choose a row and **Left/Right** to adjust its value. **Cross** toggles switches and selects actions. Changes save automatically. Open **General → Language** to follow the console language or select one of 31 languages. A check mark shows the saved choice. Press **Cross** to apply a change or **Circle** to return to General without changing it.

![Stream quality with settings on the left and decoder load and help on the right](images/settings-stream.png)

**Circle** closes a prompt, returns from a topic to its tile, then returns from the grid to the tab you came from. Reopening a topic restores the last available row. **L1/R1** switch tabs. **Reset picture**, **Reset PC settings** and **Reset PC command options** all start on **Cancel**. Picture reset restores the four SDR adjustments for every PC.

### 4K upscaling

**Upscaling** and **Frame generation** both start **Off**. Upscaling changes picture detail. Frame generation changes motion. You can use either one alone or combine them. The PC still sends the resolution and FPS selected in **Stream quality**.

1. Select a PC and turn **PC settings → Match PS5 display** off. Choose **1080p**, **60 FPS**, **4:2:0** and **HDR Off** under **Stream quality**.
2. In **Video**, choose **4K** explicitly for **TV output**, **Paced** and **V-Sync On**. Keep VRR off. **Match stream** would send 1080p to the TV. Choose **Frame generation** from the table below.
3. Open **Picture calibration → Upscaling**. Start at **Sharpness 50**, with **Debanding** and **Split preview** off. Reconnect to apply changes.
4. Check **Detailed** statistics for the actual filter, resolution, refresh rate and generated FPS. A 120 Hz signal can include repeated pictures.

| Goal with a 1080p60 stream | TV output | Frame generation | Upscaling |
| --- | --- | --- | --- |
| Leave scaling to the display chain | Match stream | Off | Off |
| Sharper picture on a 4K60 TV or avoid interpolation delay | 4K | Off | LS1 Quality or AMD FSR 1 |
| Bandwidth limits the PC to 1080p60 and the TV supports 4K120 | 4K | LSFG Quality | LS1 Quality, then LS1 Performance if needed |
| Fixed 4K120 without private files or interpolation | 4K | Hold | AMD FSR 1 or Adaptive luma |
| Smoother motion at matching 1080p120 | 1080p | LSFG Quality | Off |

For **8-bit SDR**, try **LS1 Quality**, **LS1 Performance**, then **AMD FSR 1** in that order. The first two were the favorites in a [PS5 comparison](UPSCALING.md#ps5-comparison). Both need your own supported `Lossless.dll` and a [prepared LS1 cache](UPSCALING.md#optional-ls1-setup). **AMD FSR 1** is the first choice without those files. Try **Adaptive luma** for lower GPU cost, or **Bilinear** as a comparison. **Off** skips the optional filter. A 1080p picture still has to fill a 4K output. With LSFG at 4K that final resize uses bilinear sampling.

**LSFG** needs the DLL alone and adds interpolation delay. Try LSFG Performance if motion processing falls behind. **Hold** keeps real pictures on screen at 120 Hz without creating intermediate pictures. **Redraw**, **Shadow** and **Predict** require 1080p output. See [frame generation](#frame-generation) for the trade-offs.

**Sharpness** changes in steps of 25 for LS1 and five for FSR 1 and Adaptive luma. At zero, FSR 1 still reconstructs edges. Turn **Debanding** on for visible steps in gradients. **Split preview** shows bilinear on the left and your filter on the right. Turn it off for normal play. These adjustments are unavailable with Off and Bilinear.

The upscaling profile applies across PCs for your user. A grayed-out row means you should check steps 1 and 2. HEVC and PyroWave **10-bit SDR** support FSR 1, Adaptive luma and Bilinear. **HDR10** offers Off and Bilinear. An unavailable saved enhancement falls back to Bilinear until you restore a compatible signal or select another filter. See [compatibility and fallback](UPSCALING.md#processing-and-fallback).

### Frame generation

Select the PC you want to play on, then open **Settings → Video → Frame generation**. The default is **Off**. The choice is saved for that PC and takes effect at the next connection. **Reset PC settings** clears it. The Video page also contains the settings previously under Display & VRR.

1. In **Stream quality**, choose 1080p, 60 FPS and 4:2:0. For the first test, use HDR Off (8-bit SDR). The PC still sends 60 FPS.
2. In **Video**, set output to 1080p or Match stream (or [explicit 4K](#4k-upscaling) for Hold and LSFG), frame pacing to Paced and V-Sync to On. Use fixed 120 Hz output on the PS5 and TV. Leave VRR off.
3. Choose a mode below. If a game overrides a required stream setting or the negotiated format is incompatible, generation stays inactive. Your saved preference remains available for other games.

#### Recommended order

Start with **LSFG Quality** for a game that sustains 60 FPS. Try the choices below in order, skipping ones that are unavailable. This is a setup recommendation. The options in the menu keep their original order.

| Priority | Video choice | When to use it |
| --- | --- | --- |
| 1 | **LSFG Quality** | First choice for smooth motion. Interpolates a full-size midpoint with full-resolution motion tracking. Requires your own compatible `Lossless.dll`. |
| 2 | **LSFG Performance** | Try this if Quality struggles to keep up. It uses half-resolution motion tracking and still renders full-size pictures. Requires the same file. |
| 3 | **Hold** | First choice without the DLL, for 8-bit SDR, 10-bit SDR and HDR10. Holds each real frame until the next arrives, with the least extra GPU work. |
| 4 | **120 Hz Shadow** | Shows the same real frames as Hold on 8-bit SDR while estimating motion in the background. Use it to compare with Predict. |
| 5 | **Predict (experimental)** | Try generated motion without a DLL on 8-bit SDR. Uses past pictures and skips uncertain predictions. Abrupt motion can look uneven. |
| 6 | **120 Hz Redraw** | Troubleshooting option. Draws the same picture twice to check how the second draw affects pacing. |

**Off** is the default. It disables generation while leaving [upscaling](#4k-upscaling) available at 4K60. Turn both settings off for standard playback. Only LSFG and Predict generate new pictures.

Both LSFG modes use the same scheduler and full-size output. They need the next decoded picture to generate the midpoint. Expect roughly one extra 120 Hz refresh (8.3 ms) plus processing compared with Hold. Performance uses the current interpolation and recovery code with a smaller motion field.

**10-bit SDR and HDR10** are experimental with HEVC Main10 and PyroWave. In **Stream quality → HDR**, select **10-bit SDR** to keep the TV in SDR or **On** for HDR10. Both LSFG profiles, Hold and Redraw are available. H.264 uses 8-bit SDR. HDR10 needs an HDR source and a TV input that accepts 1080p HDR at the chosen refresh rate.

**For HDR10**, set **PS5 Settings → Screen and Video → Video Output → HDR → On When Supported**. Enable HDR on the PC. Check the TV's signal information during playback. The detailed overlay shows `TV HDR` when the PS5 confirms HDR, `TV ?` while unconfirmed and `TV SDR` for a confirmed mismatch. If the TV stays in SDR, disconnect, turn off HDR on the PC and select **10-bit SDR**.

**120 Hz but uneven motion?** The display can refresh at 120 Hz while the PC delivers fewer than 60 pictures per second. LSFG skips intervals when the source slows or pictures arrive too late. Try a game that sustains 60 FPS and compare with **Hold** on the same scene. Check the launch screen for the actual requested bitrate. Game settings take priority over the PC's bitrate for that codec, then the global setting.

**Shadow or Predict grayed out?** Both need 8-bit SDR. Set **Stream quality → HDR → Off** to restore the saved mode. If only one game is affected, highlight it in **Games**, press **Triangle** and check **Game settings → HDR**. Choose **Use default** to follow the global setting. If the whole row is unavailable, check the PC selection and steps 1–2 above.

**LSFG grayed out?** Both modes remain visible in the details panel. The picker skips them until the file is available. Copy your own supported Steam [Lossless Scaling](https://store.steampowered.com/app/993090/Lossless_Scaling/) file (version 3.2.2.0) to `/data/prosperolight/lossless/Lossless.dll` on the PS5. Reopen settings. The file is not included in ProsperoLight. The menu checks file type and size. Streaming verifies the full file and GPU support. If initialization fails, the client uses real pictures. See [LSFG setup and verification](LSFG.md).

#### Comparing Hold and Shadow

Both show only real frames at 120 Hz. **Hold** skips motion estimation. **Shadow** runs the estimator and records when Predict would have generated a frame. Use Shadow to check whether a hitch also occurs when predictions stay off screen. Choose Hold if you want the same real-frame cadence with less GPU work.

All seven choices are saved under **Video**. Recording logs is optional. Enable **Settings → Diagnostics → Diagnostic logs** to save measurements. Changing logging or restarting the app leaves your Video choice intact.

The shared presenter runs after PyroWave, H.264 or HEVC decoding. See the [PS5 gameplay measurements](LSFG.md#hdr10-gameplay-results) for HEVC Main10 and PyroWave. See [how prediction and fallback work](POST_DECODE_FRAMEGEN.md).

### Setting details

| Setting | Meaning |
| --- | --- |
| **Console name** | The name sent when pairing with any PC. See [Naming your console](#naming-your-console). |
| **Stream resolution / Frame rate** | Choose 720p, 1080p, 1440p or 4K and 30, 60, 90 or 120 FPS. Select Custom to reveal a 30–120 FPS slider |
| **Output resolution** | Choose the TV signal independently in Video. Match stream uses 1080p for a 720p stream |
| **HDR / Chroma sampling** | **Off**, **10-bit SDR** or **On** (HDR10); see [10-bit SDR](#10-bit-sdr). Choosing 10-bit SDR or On with H.264 switches to HEVC. Choosing H.264 turns HDR off. Only PyroWave supports 4:4:4 |
| **Codec** | Native H.264/HEVC or optional PyroWave (requires compatible host). For PyroWave above about 600 Mbps, set the PC's network adapter to Transmit Buffers 2048 and Energy Efficient Ethernet off; see [PyroWave network guidance](PERFORMANCE_GUIDE.md#pyrowave-network-guidance) |
| **Bitrate** | Encoder target ceiling, not a promise of actual on-wire bitrate; see [performance](PERFORMANCE_GUIDE.md). A PC or a game can have its own value; see [Settings for each PC](#settings-for-each-pc) and [Settings for each game](#settings-for-each-game) |
| **Bitrate preset** | PyroWave only: **Low Latency**, **Balanced**, **Best quality** or **Custom** (default), each with the time a frame needs on a gigabit network. A preset sets the bitrate for the resolution, frame rate, chroma and bit depth and locks **Bitrate**; **Custom** brings your own value back. See [PyroWave bitrate and latency](PERFORMANCE_GUIDE.md#pyrowave-bitrate-and-latency) |
| **Bitrate suggestions** | On by default. After a stream, ProsperoLight may [suggest another bitrate](PERFORMANCE_GUIDE.md#bitrate-suggestions). Turn it off to stop these questions |
| **Frame generation** | [LSFG Quality, LSFG Performance, Hold, Shadow, Predict, Redraw or Off](#frame-generation), saved per PC |
| **Frame pacing** | Unpaced, fixed-refresh Paced or adaptive Paced+VRR |
| **VRR timing** | Low Latency / Balanced / Smooth; applies when variable output is actually active |
| **VRR at 60 Hz** | Off by default, Paced+VRR only. Streams up to 60 FPS use VRR at 60 Hz instead of 120 Hz. Turn it on when the TV switches to 1440p for a 4K stream, because it has 4K at 60 Hz but not at 120 Hz. On a 4K120 TV leave it off: 120 Hz has lower latency |
| **VRR immediate flips** | On by default, PyroWave with Paced+VRR only. Shows a frame at once while the TV is idle instead of waiting for a vblank, which keeps capped frame rates such as 60 FPS evenly spaced. Turn it off for the previous behaviour |
| **VRR re-flip repeats / repeat near minimum / Ask PC for VRR** | Experimental, off by default, Paced+VRR only. Re-flip (PyroWave) repeats by showing the same buffer again instead of drawing it; near minimum repeats only to stay above the TV's ~48 Hz VRR floor and shows 50–59 FPS once per frame instead of doubling it; Ask PC for VRR sends the host VRR request when **Host VRR** is left at Host default |
| **V-Sync** | Saved independently and applies in every pacing mode, Paced+VRR included. Off shows each frame at once, with lower latency and possible tearing |
| **Display area / audio** | Full image or TV-safe; stereo, 5.1 or 7.1 surround |
| **Decoder pipeline / cores** | Native codec tuning; Classic is the baseline, Adaptive is experimental |
| **Controller speaker volume** | 0–200% of the PC's level for Vibepollo sound on the DualSense speaker; 100% by default |
| **Microphone passthrough / volume** | Off by default. Sends your microphone (the controller's, or a headset's) to the PC as the DualSense microphone; needs a Vibepollo host with controller microphone support. Volume is 0–200%, 100% by default, limited instead of clipping. The stream menu's Settings can also mute it for that stream |
| **Send battery to PC** | On by default. Shows the DualSense battery level and charging state on the PC; see [Controller battery](#controller-battery). Off sends an unknown battery |
| **Picture calibration** | Brightness, contrast, saturation and color temperature of the streamed picture, for every codec in SDR (HDR streams are left unchanged). Selecting one of these rows shows a test pattern beside the settings: make the dark boxes (except the first) just visible with Brightness and the bright boxes (except the last) with Contrast. Applies from the next stream |
| **Upscaling / sharpness / debanding / split preview** | Off by default. Scales a 1080p60 stream to 4K output on the PS5; see [4K upscaling](#4k-upscaling). Saved per user and applies from the next stream |
| **HDR tone mapping / TV peak brightness** | Off by default. Rolls off HDR highlights brighter than the TV can show; see [HDR tone mapping](PERFORMANCE_GUIDE.md#hdr-tone-mapping). Applies from the next stream |
| **Language / menu sounds** | Console-language or manual localization; interface sounds on/off |
| **Show statistics at stream start** | Off by default. Touchpad + R1 cycles statistics for the current stream. |
| **Statistics graphs** | On by default. Adds the [Graphs page](PERFORMANCE_GUIDE.md#graphs) to the statistics cycle. |
| **Graph window** | Show the last 2, 5 (default) or 10 seconds. |
| **Diagnostic logs** | Detailed text and bounded performance traces for bug reports |

### 10-bit SDR

**Settings → Stream quality → HDR → 10-bit SDR** streams ten-bit video in normal SDR colours. Skies, fog and dark scenes show less banding than with 8-bit video, and the TV stays in SDR. It works with HEVC (Main10) and PyroWave, for every game or for one game in its **Stream settings**.

- The PC's display must be in SDR. If it is in HDR, the PC sends HDR and the stream stops with a message: turn HDR off on that display, or set **HDR** to **On**.
- In Vibeshine and Vibepollo, a game set to 10-bit SDR on the PC never sends HDR, so a stream with **HDR** set to **On** ends with an HDR error. Set **HDR** to **10-bit SDR** for that game.
- The PS5 sends the picture to the TV with 8 bits per colour. PyroWave dithers the ten-bit video to those 8 bits; HEVC rounds it.

### Settings for each PC

Open **Settings → PC settings** to edit the PC named on the screen. **PCs → PC settings** opens the same preferences directly at Network mode. **Circle** then takes you straight back to that PC. Resetting these preferences keeps the pairing and the settings of other PCs.

You can mute the PC's audio, optimize game/display settings or quit the host app after streaming. **Reconnect automatically** resumes the game after a network drop; see [Reconnect after a network drop](#reconnect-after-a-network-drop). **Disconnect when idle** ends a stream nobody is using; see [Disconnect when idle](#disconnect-when-idle). **Wake PC at start** wakes this PC when ProsperoLight starts; see [Wake the PC when ProsperoLight starts](#wake-the-pc-when-prosperolight-starts). **PC commands** runs the PC's Apollo server commands from the stream menu; see [PC commands](#pc-commands-apollo-and-vibepollo). Set **Host extensions** to **Vibepollo** to reveal Host VRR, Host display and Host resolution scale. Extensions are **off by default** for ordinary Sunshine compatibility. Host VRR affects capture on that PC. TV VRR, frame rate and codec apply across PCs.

**Bitrate** sets the bitrate for this PC and the selected codec, which the row names. H.264, HEVC and PyroWave each keep their own value, and changing the codec in Stream quality switches to that codec's value. HDR or 10-bit SDR with H.264 selected streams as HEVC. At the left end, **Use global setting** (the default), the PC uses the Bitrate or, for PyroWave, the **Bitrate preset** in Stream quality.

Turn on **Match PS5 display** to show **Fractional refresh rates** (Auto, Always or Never). While matching is on, the manual Host display and Host resolution scale controls are hidden. Turn matching off with Vibepollo enabled to see your previous values again.

#### Match the PC display to the PS5

Turn on **Settings → PC settings → Match PS5 display** for the PC you want to change. It starts **Off**. On launch or resume, the PC receives the stream resolution if **Output resolution** is **Match stream**, or the PS5 output size otherwise. The request uses the refresh rate reported during connection and asks for HDR only with HDR output and a 10-bit stream. Your stream FPS setting stays unchanged.

On Apollo or Vibepollo hosts that advertise virtual display support, matching requests a virtual display automatically. Make sure its driver is ready. Matching ignores the saved **Host display** and **Host resolution scale** until you switch it off.

Choose **Fractional refresh rates** for this PC.

- **Auto** (default) sends rates such as 59.94 and 119.88 Hz in millihertz to hosts advertising virtual display support. Sunshine gets whole numbers because its protocol version does not identify support for fractional rates.
- **Always** sends fractional rates in millihertz even without that signal. Use it if you have confirmed your Sunshine build accepts them.
- **Never** rounds to whole Hz, such as 60 or 120.

Open detailed statistics to check the request. For example, **Host mode: 2560x1440 @ 119.88 (matched)** means the client requested that mode. Check the PC's display settings to verify the applied mode. If the PS5 reports no refresh rate, the client uses the stream FPS.

**Network mode** defaults to **Auto** for each PC, including PCs saved by earlier versions. Auto uses the route to the PC. It starts with 1392-byte video packets on a directly connected LAN and 1024-byte packets on a detected IPv4 VPN or routed subnet. If the console cannot identify the route, or the PC is reached over IPv6, Moonlight uses its own address-based detection: a public IPv6 address counts as remote, and its packets are limited to 1184 bytes. Choose **Remote** for a VPN that looks local to the console, or **LAN** to force the larger packets on a routed home network.

With **Diagnostic logs** enabled, look for `[network] pre-handshake` in `logs/debug-trace.txt`. Once the client loads the PC’s settings, it records the requested mode, route probe result and proposed video packet size before asking the host to launch or resume the app. For Auto, the probe reports `LAN`, `Remote`, or `IPv6` or `unknown` (Moonlight will decide). Manual modes report `skipped`. After the RTSP handshake succeeds, a second entry records the effective mode, address family and final packet size.

The native stream report in `logs/performance-last.json` includes `network_mode_requested`, `network_route_probe` and `video_packet_size_proposed_bytes` when a proposal was made. The fields `network_mode_effective`, `network_address_family` and `video_packet_size_bytes` appear only after a successful handshake.

Settings may only apply when launching or resuming a host app; if an existing session retains an old encoder/display configuration, stop that host app and start a fresh session. More precise behavior is documented in [Configuration](CONFIGURATION.md).

### Settings for each game

On the **Games** page, press **Triangle** on an app and choose **Game settings**. Every row starts at **Use default**, which shows the value it stands for and follows later changes to it. Choosing another value affects only that app on that PC, from its next stream.

| Setting | Use default means |
| --- | --- |
| **Stream resolution**, **Frame rate**, **Video codec**, **HDR**, **Chroma sampling** | The value in Stream quality |
| **Bitrate** | The PC's bitrate for the codec, or else the one in Stream quality; a PyroWave preset follows the game's own resolution and frame rate |
| **Frame pacing** | The value in Video |
| **Start in mouse mode** | Off: the controller plays the game. **On** starts with the controller moving the pointer; Touchpad + Square switches back |
| **Gyro aiming** | The mode last chosen in the stream menu |

The panel on the right shows what the stream will use. HDR and H.264 cannot be combined here either: choosing 10-bit SDR or HDR selects HEVC, and choosing H.264 turns HDR off. Once a game has its own **Gyro aiming**, changing the mode in the stream menu is saved for that game and leaves the other games alone. A game's own bitrate is one value, whichever codec it uses.

Apps with their own settings carry a mark with two sliders on their cover. **Reset game settings** puts every row back to **Use default**; its question starts on **Cancel**. [Forwarders](FORWARDER.md) use the game's settings too. As with favourites, an app is known by its name, and removing the PC deletes the settings of its games.

## Diagnostics and saved data

If a problem is reproducible, enable **Settings → Diagnostics → Diagnostic logs**, run the failing scenario, and then stop the stream normally. Include firmware, host/version, codec, resolution, FPS, pacing mode, and whether the TV reported VRR. Fetch the relevant trace files over your existing file-access method before [opening an issue](https://github.com/BlackBearRevived/ProsperoLight/issues).

With filesystem access, data is stored under `/data/prosperolight/`:

| Location | Contents |
| --- | --- |
| `config/` | Shared saved hosts, settings, console name (`prosperolight-console-name.txt`) and learned MACs |
| `users/<id>/` | Per-user `config/`, forwarder catalog and optional private `pairing/` |
| `pairing/` | The PS5 client’s certificate and private key. Builds after 1.000.200 also store a certificate pin for each paired PC endpoint here. |
| `logs/debug-trace.txt` | Current diagnostic event trace; previous run in `debug-trace.prev.txt` |
| `logs/performance-last.json` | Latest stream performance report |
| `logs/crash-last.txt` | Last crash report, if one was produced |
| `cache/` | Regenerable UI shader cache |

When elevated storage access is unavailable, the app uses its own title storage (`/download0`). The **About** screen and startup logs indicate the active storage location.

The main configuration uses version 9. Versions 1-8 load without losing saved hosts, settings, manual flags, identities, or custom ports. A version-8 configuration migrates with each PC's learned MAC initially unknown; the upstream and PyroWave version-7 layouts remain supported. A learned MAC is six bytes, with all-zero meaning unknown. Valid Sunshine data replaces it, missing or malformed `<mac>` data never erases it, and a deliberate port change clears it until refresh identifies the endpoint again.

> **Privacy:** diagnostic traces may contain local IP addresses, PC names and application titles. Review them before posting. Do not publish the pairing private key (`pairing/key.pem`) or raw saved-data archives.

See [Troubleshooting](TROUBLESHOOTING.md) for individual failure modes and how to collect additional performance evidence. Developers can consult [Validation](VALIDATION.md) and [frame pacing measurements](frame-pacing-measurements.md).

### Live frame interval graph

H.264/HEVC and PyroWave use the same statistics panel and keyboard layout. The
statistics panel includes the latest 180 intervals between new-frame CPU
submissions, with a 0–50 ms scale. Repeated frames do not count as new pictures.
Sampling and graph drawing stop when the panel is hidden or the keyboard is open.
This graph measures submission cadence, not physical HDMI timing or input latency.
The PyroWave Output frequency is derived from software VideoOut counters, falling
back to the selected mode when counters are unavailable; it is not a TV measurement.
