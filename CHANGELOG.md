# Changelog

## Unreleased

### Streaming

- **Paced+VRR remembers its timing buffer for each frame rate (#256).** With **VRR timing** on **Balanced** or **Smooth**, a game that moves between, for example, 30 FPS cutscenes and 110 FPS play gets the buffer that worked at that rate back at once, also after a short interruption, instead of learning it again. The limits stay at 8 and 16 ms, and **Low Latency** does not change.

- **Measure the wait for the TV's refresh (#255).** With **Diagnostic logs** on, the log says after a fixed 60 or 120 Hz stream how long pictures waited for the refresh, and how much of that a PC that matches its capture to the TV could save. Nothing changes in the stream. See [PERFORMANCE_GUIDE.md](docs/PERFORMANCE_GUIDE.md#waiting-for-the-tvs-refresh).

- **The measured delay from the PC to the screen (#254).** With a PC that sends the capture time of each frame, the detailed statistics and the report show **Capture to display** with its uncertainty, split into PC, network, decode and waiting for the display. It does not include the TV's own processing or the controller's input delay. Sunshine, Apollo, Vibepollo and Vibeshine do not send capture times yet; with them the statistics stay as they were. See [PERFORMANCE_GUIDE.md](docs/PERFORMANCE_GUIDE.md#capture-to-display).

- **Fewer lost H.264 and HEVC frames when packets arrive out of order (#70).** On Wi-Fi or over the internet, a packet of the next frame can overtake the last ones of the current frame, which was then dropped. Once packets have arrived out of order, ProsperoLight now waits up to 40 ms for the late ones. A connection that delivers in order, such as most wired networks, gets no extra delay. Late audio packets now also get the intended 30 ms instead of 10 ms.

## 1.000.460

### Upgrading from 1.000.440

Your saved PCs, pairings, settings and shortcuts carry over, and you do not need to change anything. **Frame generation** and **Upscaling** start **Off**, and **Bitrate preset** starts at **Custom**, which keeps your PyroWave bitrate.

### Streaming

- **Experimental [4K upscaling](docs/USER_GUIDE.md#4k-upscaling) (#187).** Upscaling defaults to Off. Use it alone for 1080p60 to 4K60 or combine it with Hold or LSFG at 4K120. Picture calibration offers bilinear, AMD FSR 1, Adaptive luma and optional [LS1](docs/UPSCALING.md#optional-ls1-setup) for 8-bit SDR, plus sharpness, debanding and split preview. HDR10 offers Off and bilinear. Detailed statistics show the active filter, real and generated frame rates and scaling GPU times.

- **Optional [frame generation](docs/USER_GUIDE.md#frame-generation) (#189).** Choose a mode per PC in **Settings → Video**. Existing and new PCs start with **Off**. For 1080p60 streams on a fixed 120 Hz display, try **LSFG Quality** first, then **LSFG Performance**. Without the DLL, try **Hold**, which shows real frames only. LSFG adds presentation delay and requires your own compatible `Lossless.dll`. The app does not include it.

- **HDR10 with frame generation.** HEVC Main10 and PyroWave support experimental HDR10 and 10-bit SDR with LSFG. For HDR10, set PS5 HDR to **On When Supported**. If the TV stays in SDR, use 10-bit SDR with host HDR off. H.264, Shadow and Predict require 8-bit SDR.

- **PyroWave HDR10 keeps playing when the PS5 output stays in SDR**, with or without frame generation. The stream used to stop with an error. ProsperoLight now asks the PS5 for HDR once more and continues. The statistics overlay shows `TV SDR` while the output is not HDR. Colors can look wrong until you set PS5 HDR to **On When Supported** or choose 10-bit SDR.

- **Test the network for PyroWave (#252).** **PCs → Test network** measures packet loss and delay at several bitrates, repeats the best with the packet bursts of a real stream, and shows the highest reliable one after about 30 seconds. **Use for this PC** saves it as that PC's PyroWave bitrate; nothing else changes. The PC needs Vibepollo 2.0.1 or newer with PyroWave available. See [USER_GUIDE.md](docs/USER_GUIDE.md#test-the-network-for-pyrowave).

- **PyroWave bitrate presets (#251).** With PyroWave, a higher bitrate also means more latency, because a frame is decoded only once all of it has arrived. The new **Settings → Stream quality → Bitrate preset** offers **Low Latency**, **Balanced** and **Best quality**, each with the time one frame needs on a gigabit network, and works out the bitrate from the resolution, frame rate, chroma and bit depth. **Custom** is the default and keeps the bitrate you have. A bitrate set for a PC or a game goes before the preset. See [PERFORMANCE_GUIDE.md](docs/PERFORMANCE_GUIDE.md#pyrowave-bitrate-and-latency).

- **PyroWave frames are decoded sooner (#250).** A frame now starts decoding as soon as it arrives. Before, it first waited until the display had a free image. With **Unpaced**, a newer frame replaces one that is still waiting for the display.

- **PyroWave copes better with bursts of packets (#248).** Packets are now received on a thread that does nothing else, and wait in a buffer of about 115 ms at 800 Mbps while frames are put together. A short pause in the app no longer makes the PS5 drop packets.

- **No long wait when the end of a PyroWave frame is lost (#249).** Such a frame used to wait until the next one started. If its essential data arrived, it is now shown without the missing part, after at most 3 ms without packets.

### Installation

Fully close ProsperoLight. For a folder installation, extract `PPSA99002.zip` and copy its complete `PPSA99002/` folder to `/data/homebrew/`. For a package installation, use `PPSA99002.pkg`. Install only one copy of the title. `SHA256SUMS` contains checksums for both downloads and for `ProsperoLight-1.000.460-source.tar.gz`, the complete source of this release with every dependency it was built from.

## 1.000.440

### Upgrading from 1.000.420

Your saved PCs, pairings, settings and shortcuts carry over, and you do not need to change anything. **HDR** keeps your choice, and **Bitrate suggestions** starts on. If you choose **10-bit SDR** in the main settings and go back to 1.000.420, it reads that choice as **Off**.

### Streaming

- **Steadier sound on Wi-Fi (#68).** A short network stall no longer makes the sound drop out again and again. ProsperoLight used to throw away 150 ms of sound at a time when delayed packets arrived together, and one stall could leave the sound late for the rest of the stream. It now keeps a small buffer that grows only while dropouts repeat, up to 150 ms, and shrinks again when the network calms down. A stall longer than the buffer is still heard as one short gap.

- **10-bit SDR (#242).** **HDR** is now **Off**, **10-bit SDR** or **On**, for every game and for each game. 10-bit SDR streams HEVC Main10 or 10-bit PyroWave in SDR colours, with less banding than 8-bit video, and leaves the TV in SDR. Games set to 10-bit SDR in Vibeshine, which ended with an HDR error, need this choice. The PC's display must be in SDR. See [USER_GUIDE.md](docs/USER_GUIDE.md#10-bit-sdr).

- **Turn off bitrate suggestions.** New switch **Settings → Stream quality → Bitrate suggestions** (on by default). Turn it off and the launcher no longer suggests another bitrate after a stream. It still explains a stream that was slow because the PC sent one slice per frame.

- **Quick recovery when decoding falls behind (#247).** When H.264 or HEVC frames wait more than 80 ms for the PS5's decoder and the queue does not clear by itself, ProsperoLight discards it and continues from a new keyframe, so the delay no longer stays. If that happens too often, a message says that the stream is too much for the decoder. **Automatic bitrate** now lowers the bitrate at once in this case. See [PERFORMANCE_GUIDE.md](docs/PERFORMANCE_GUIDE.md#when-decoding-falls-behind).

### Installation

Fully close ProsperoLight. For a folder installation, extract `PPSA99002.zip` and copy its complete `PPSA99002/` folder to `/data/homebrew/`. For a package installation, use `PPSA99002.pkg`. Install only one copy of the title. `SHA256SUMS` contains checksums for both downloads and for `ProsperoLight-1.000.440-source.tar.gz`, the complete source of this release with every dependency it was built from.

## 1.000.420

### Upgrading from 1.000.400

Your saved PCs, pairings, settings and shortcuts carry over. **Reconnect automatically** starts on for every PC; the other new options start off or follow your current settings. The settings for each PC are saved in a new format: if you go back to 1.000.400, it uses its defaults for each PC's settings.

On a TV with 4K at 60 Hz but not at 120 Hz, turn on **Settings → Display & VRR → VRR at 60 Hz** to keep 4K streams up to 60 FPS from switching to 1440p with **Paced+VRR**. This was a known issue in 1.000.400.

Changing the bitrate during a stream, automatic bitrate and putting the PC to sleep need Vibepollo on the PC.

### Streaming

- **Reconnect automatically after a network drop (#228).** When the network fails during a stream, ProsperoLight now shows a reconnecting screen and tries for up to 60 seconds to resume the same game with the same settings, instead of returning to the launcher with an error. Hold **Circle** to stop waiting. It only resumes: it never starts, closes or switches a game, and it stops after three drops in five minutes. It is on by default for each PC; turn it off with **Settings → PC settings → Reconnect automatically**.

- **Change the bitrate during a stream (#227).** In the stream menu's **Settings**, **Bitrate** changes the running stream with Left and Right, without reconnecting, and shows the value the PC applied. It lasts for that stream; **Save bitrate for this PC** keeps it for this PC and codec. When the game has its own bitrate, the row is **Save bitrate for this game** and keeps it for that game only. The PC must run Vibepollo: with Sunshine or Apollo the row is dimmed and says so. The PC applies at most 500 Mbps to a running stream, so a PyroWave stream that started higher asks before it is lowered. A stream whose bitrate was changed gets no [bitrate suggestion](docs/PERFORMANCE_GUIDE.md#bitrate-suggestions) afterwards. See [USER_GUIDE.md](docs/USER_GUIDE.md#change-the-bitrate-during-a-stream).

- **Automatic bitrate (#227).** Lowers the running stream's bitrate when frames are lost or decoding falls behind, and raises it slowly once the stream is clean, never above the bitrate you set. It is off by default, set for each PC in **PC settings** or in the stream menu, and needs Vibepollo on the PC. See [USER_GUIDE.md](docs/USER_GUIDE.md#automatic-bitrate).

- **Send text to the PC (#231).** **Send text** in the stream menu sends a whole text at once, such as a password, a link or a chat message. Write it with the on-screen keyboard or a USB keyboard, check it, then choose **Type it on the PC**, which gives the same characters whatever the PC's keyboard layout, or **Copy to the PC's clipboard** (Apollo and Vibepollo on Windows, when the PC allows **Clipboard Set** for this PS5). **R1** changes the last letter to its accented forms, and **Hide text** shows dots for passwords. The text is sent only when you choose, is never saved or logged, and is erased after sending, on leaving the page and at the end of the stream. See [USER_GUIDE.md](docs/USER_GUIDE.md#send-text-to-the-pc).

- **VRR at 60 Hz for TVs without 4K120.** New switch **Settings → Display & VRR → VRR at 60 Hz** (off by default, Paced+VRR only) keeps streams up to 60 FPS at 60 Hz. Turn it on when a 4K stream switches the TV to 1440p at 120 Hz. In 1.000.380 ProsperoLight tried to detect such TVs by itself, but the PS5 reports 4K to the app even while it sends 1440p, so the check never worked. On a 4K120 TV leave the switch off: nothing changes there.

- **Lower, steadier latency with VRR at 60 Hz.** A PC sends 60 FPS slightly faster than the TV's 59.94 Hz, so frames queued up until one was dropped, and latency rose and fell by tens of milliseconds. ProsperoLight now skips a frame as soon as it would wait most of a refresh, about one every 14 seconds, and no longer repeats a picture when the next one is only slightly late.

- **A reason for slow streams from some encoders (#49).** Some encoders, such as Sunshine's Vulkan encoder on Linux, send each frame as one slice, which the PS5 decodes much more slowly. When that made a stream fall behind, the launcher now says so after the stream and suggests a lower bitrate or another encoder, such as NVENC. The diagnostic log's `bitrate` line includes the slice count.

### PCs

- **Put the PC to sleep (#230).** On the **PCs** page, a paired PC that runs Vibepollo 2.18.9 or newer has a **Sleep** action. It asks first, and then shows **Going to sleep** until the PC is offline and **Wake PC** is offered. If a game is running, the question names it and offers **Quit game and sleep**. The PC's owner must allow it for this PS5 first. Sunshine and Apollo have no such request, so their PCs do not show the action. See [USER_GUIDE.md](docs/USER_GUIDE.md#put-a-pc-to-sleep).

### Launcher

- **Settings for each game (#229).** On the **Games** page, press **Triangle** on an app and choose **Game settings** to give it its own resolution, frame rate, codec, HDR, chroma sampling, bitrate and frame pacing, to start it in mouse mode, or to set its gyro aiming. Everything starts at **Use default**, which follows the normal settings. Apps with their own settings have a mark on their cover, forwarders use them too, and **Reset game settings** clears them. A bitrate suggested after a stream with the game's own bitrate is saved for that game. See [USER_GUIDE.md](docs/USER_GUIDE.md#settings-for-each-game).

- **Control ProsperoLight with a USB keyboard (#225).** A keyboard connected to the PS5 now works in the launcher, together with the controller: the arrows move, **Enter** opens, **Esc** goes back (hold it on the PCs page to close the app), **Tab** and **Shift+Tab** switch pages, **F2** opens a page's menu, **F1** the Settings and **Delete** stops the running app. Text fields can be typed into directly, with a US layout. During a stream, **Ctrl+Alt+Shift+O** opens the stream menu, which the same keys control, **Ctrl+Alt+Shift+S** changes the statistics view and **Ctrl+Alt+Shift+Q** ends the stream or cancels connecting; every other key still goes to the PC. Button hints show keys after a key press and controller buttons after a button press. A stream can also start with a keyboard and no controller. See [USER_GUIDE.md](docs/USER_GUIDE.md#usb-keyboard).

- **Hindi and Tamil text that starts with a Latin word** such as "PC" is now drawn correctly; its syllables overlapped before. Longer messages in the stream menu are no longer cut off.

### Installation

Fully close ProsperoLight. For a folder installation, extract `PPSA99002.zip` and copy its complete `PPSA99002/` folder to `/data/homebrew/`. For a package installation, use `PPSA99002.pkg`. Install only one copy of the title. `SHA256SUMS` contains checksums for both downloads and for `ProsperoLight-1.000.420-source.tar.gz`, the complete source of this release with every dependency it was built from.

## 1.000.400

### Upgrading from 1.000.380

Your saved PCs, pairings, settings and shortcuts carry over. New options start off: disconnect when idle, HDR tone mapping, gyro aiming and Wake PC at start, and every PC keeps using the global bitrate. On the **Games** page, **Triangle** now opens a menu for the selected app instead of refreshing the list, which still refreshes by itself every minute. The settings for each PC are saved in a new format: if you go back to 1.000.380, it uses its defaults for each PC's settings.

**Known issue:** on a TV with 4K at 60 Hz but not at 120 Hz, **Paced+VRR** can still switch a 4K stream up to 60 FPS to 1440p at 120 Hz. The check added in 1.000.380 does not detect these TVs. Use **Paced** to stay at 4K.

### Streaming

- **Slow-starting PCs no longer fail to connect (#194).** ProsperoLight now waits up to 2 minutes for the PC to start a game and up to 30 seconds for it to resume one, instead of 7 seconds. A PC that creates a virtual display first, such as Vibepollo with a per-client display, often needs longer than 7 seconds: the game started on the PC but the PS5 showed an error. Touchpad + L1 still cancels while it waits.

- **Disconnect when idle (#184).** **Settings → PC settings → Disconnect when idle** (off by default, for each PC) ends the stream after 10, 20, 30, 60 or 120 minutes without input. A 60-second countdown shows over the picture first; any button, key, click or movement cancels it, and that input is not sent to the game. **On idle** chooses whether the game keeps running on the PC (**Disconnect**, the default) or is closed (**Quit game**). Stick drift, a held button, controller motion and controllers nobody touches do not count as input. See [USER_GUIDE.md](docs/USER_GUIDE.md#disconnect-when-idle).

- **HDR tone mapping to your TV (#186).** **Settings → Picture calibration → HDR tone mapping** (off by default) fits an HDR stream to the peak brightness measured by the PS5's own HDR adjustment. When the PC's display is brighter than the TV, for example a virtual display that reports 1000 nits or more, highlights are rolled off smoothly instead of clipping; darker parts of the picture stay as they were, and nothing changes when the PC's display is not brighter. It works with HEVC and PyroWave, from the next stream. **TV peak brightness** replaces the measured value (400–4000 nits), and the panel beside these settings shows the PS5's calibration.

- **Gyro aiming (#180).** Turn the first controller to move the PC's mouse while the sticks and buttons keep working as a gamepad, for games that accept both at once. In the stream menu's Settings, **Gyro aiming** (off by default) works **While L2 is held** or **Always**, with its own sensitivity (25-400%) and an option to invert it vertically. The game still receives L2. The gyro's drift is corrected whenever the controller lies still. If Steam Input already turns the gyro into a mouse on the PC, use only one of the two. See [USER_GUIDE.md](docs/USER_GUIDE.md#gyro-aiming).

### PCs

- **PCs over IPv6 (#212).** **Add a PC** accepts IPv6 addresses such as `2001:db8::10` or `[2001:db8::10]:48989`, and DNS names that have one, to reach a PC whose connection has no public IPv4 address. A name with both kinds of address uses the one that answers. The on-screen keyboard has an **IPv6** layout, and detailed statistics show which one the stream uses. The PC's host must be set to listen on IPv6. See [USER_GUIDE.md](docs/USER_GUIDE.md#ipv6).

- **An address that does not answer delays less (#212).** When a name has several addresses, ProsperoLight tries the next after a quarter of a second instead of after a whole timeout.

- **`.local` names (#182).** **Add a PC** resolves names such as `my-pc.local` on the local network (mDNS), so they work when the router's DNS does not know them. The PC is found again after its address changes.

- **A PC stays paired when its address changes (#182).** When a search finds a paired PC at a new address, ProsperoLight checks the PC's certificate there, then updates the saved address and keeps the pairing. A device that only repeats the PC's identity is listed on its own and changes nothing.

- **A search keeps the name of a saved PC (#182).** A PC saved by host name no longer has its name replaced by the IP address a search finds, which also lost its pairing. If the name does not answer on this network, the address found is listed as well, already paired.

### Launcher

- **Search on the Games page (#181).** Press **Triangle** on **Games** and choose **Search** to list only the apps whose name contains what you type, ignoring case and accents. **Circle** clears the search.

- **Favourites, hidden apps and sorting on the Games page (#181).** Press **Triangle** on **Games** to add the selected app to your favourites, hide it, sort the page in the PC's order, by name or by recently played, or show hidden apps. Favourites come first in every order. The choices are kept on the PS5 for each PC and change nothing on the PC; forwarders can still start a hidden app. Triangle still searches for PCs on the **PCs** page. See [USER_GUIDE.md](docs/USER_GUIDE.md#favourites-hidden-apps-sorting-and-search).

- **Wake the PC when ProsperoLight starts (#188).** **Settings → PC settings → Wake PC at start** (off by default, for each PC) sends Wake-on-LAN once when ProsperoLight starts and the last selected PC, or the one a forwarder names, is offline. A forwarder then waits up to 90 seconds for the PC instead of about 15. Returning to the launcher after a stream never wakes the PC. See [USER_GUIDE.md](docs/USER_GUIDE.md#wake-the-pc-when-prosperolight-starts).

- **Forwarders wait for the app list.** A PC that came back while a forwarder was waiting could be reported as not having the app, because it answered before its app list arrived.

- **Pair with a one-time PIN from Apollo (#176).** Create a one-time PIN in Apollo's web interface, then choose **Use one-time PIN** under PCs and type the PIN and its passphrase on the PS5. The button appears for unpaired Apollo PCs; **Pair this PC** still shows a PIN on the TV.

- **Pairing works on the next try after a wrong PIN.** Hosts keep a failed attempt and refused the one after it. ProsperoLight now clears it first, and the message gives the real reason instead of "Sunshine does not support client-side unpair".

- **A bitrate for each PC and codec, suggested from real streams (#183).** **PC settings → Bitrate** sets the bitrate for that PC and the selected codec; H.264, HEVC and PyroWave each keep their own. It starts on **Use global setting**, so nothing changes after updating. When a stream of at least a minute ends, the launcher can suggest another value and says why: the network limited it, the PS5's decoder limited it, or it ran well right up to the setting. **Use for this PC** saves it for that PC and the codec that was streamed; **Not now** changes nothing. Short, idle and unclear streams give no suggestion. See [PERFORMANCE_GUIDE.md](docs/PERFORMANCE_GUIDE.md#bitrate-suggestions).

- **Check connection (#183).** **PCs → Check connection** reports whether the PC's HTTP and HTTPS ports answer, whether the pairing is still accepted, and the response time over ten short requests. It starts and closes nothing on the PC, and does not measure speed.

### Installation

Fully close ProsperoLight. For a folder installation, extract `PPSA99002.zip` and copy its complete `PPSA99002/` folder to `/data/homebrew/`. For a package installation, use `PPSA99002.pkg`. Install only one copy of the title. `SHA256SUMS` contains checksums for both downloads and for `ProsperoLight-1.000.400-source.tar.gz`, the complete source of this release with every dependency it was built from.

## 1.000.380

### Upgrading from 1.000.350

Your saved PCs, pairings, settings and shortcuts carry over. **Settings** is now a grid of nine topics, so most options have moved (see Launcher below). Every new option starts off or at its previous behaviour: profiles stay shared, PC commands, display matching and the microphone are off. The microphone settings are kept in `prosperolight-microphone.bin` and each PC's command options in `prosperolight-pc-<hash>-commands.txt`, next to the other settings.

### PS5 user profiles

- **Separate PCs and preferences for each player (#185).** Choose **Settings → General → Profiles** and restart to use the foreground PS5 account for the launcher and forwarders. Each account starts with the shared settings and PCs. You can copy saved settings or pair separately with **Own identity**. Shared mode remains the default.

### Streaming

- **VRR at 60 Hz (#192, #206).** Paced+VRR no longer needs 120 Hz output. When 120 Hz is refused (no 120 Hz TV, or 120 Hz turned off in the PS5's settings), VRR now runs at 60 Hz (59.94 Hz) instead of a fixed 60 Hz, in every codec. A stream up to 60 FPS still uses 120 Hz where the TV has it at the same resolution, as it did before: on a 4K120 TV it varies between about 48 and 120 Hz, so each frame shows as soon as it arrives. On a TV without a 4K120 mode, which 120 Hz would switch to 1440p120, a 4K stream up to 60 FPS stays at 4K with VRR at 60 Hz.

- **Run the PC's commands from the stream menu (#171).** Apollo and Vibepollo can run commands set up on the PC (**Server Commands**), such as sleep, lock or restarting Steam. With **PC commands** turned on for a PC (Settings → PC settings, off by default), the stream menu has a **PC commands** page listing them; Cross runs one. Each command can be shown in Shortcuts, asked before running, hidden, and can stay in the stream, disconnect or disconnect and close ProsperoLight afterwards; these options are kept for each PC. **Ask before PC commands** chooses Always, Marked commands or Never, and **Reset PC command options** clears them. The page says when the PC does not offer commands, does not allow this console or has none set up. Stock Sunshine has no commands. See [USER_GUIDE.md](docs/USER_GUIDE.md#pc-commands-apollo-and-vibepollo).

- **Microphone passthrough (#170).** Settings → Audio → **Microphone passthrough** (off by default) sends your microphone to the PC, which sees it as the DualSense's microphone, as with a controller plugged into it. It captures the input the console is using: the controller's microphone, or a headset on the controller or the console. **Microphone volume** goes from 0% to 200%, and loud peaks are limited instead of distorting. During a stream, the stream menu's Settings can turn it off, mute it for that stream, or change the volume. It needs a Vibepollo host with controller microphone support ([Nonary/Vibepollo PR #783](https://github.com/Nonary/Vibepollo/pull/783)) and its virtual DualSense. PS5 party voice chat is not involved.

### Launcher

- **Settings in nine topics (#202).** Options opens Settings as a 3×3 grid: Stream quality, Display & VRR, Picture calibration, Audio, Controller, PC settings, Decoder, Diagnostics and General. Each tile summarizes its current values; Cross opens the topic, Circle goes back to the same tile, and reopening a topic returns to the last row. Related options are grouped instead of in one long list, rows such as Custom frame rate, the VRR options, host extensions and display matching appear only when they apply, and the panel beside each topic shows help for the selected row. Language applies only when you press Cross, and **Reset picture**, **Reset PC settings** and **Reset PC command options** all start on Cancel. **PCs → PC settings** still opens the selected PC's settings directly. See [USER_GUIDE.md](docs/USER_GUIDE.md#settings-overview).

- **Console name when pairing (#178).** Each PS5 gets a saved name such as `PS5-3F9A`. Change it under **Settings → General → Console name** and check it in **About** or alongside the pairing PIN. If the PC asks for a name, enter the same one there. Existing pairings keep working.

- **Match PS5 display (#177).** **Settings → PC settings → Match PS5 display** (off by default) asks that PC for the PS5's output size, refresh rate and HDR state on launch and resume. Apollo and Vibepollo hosts with virtual display support get a virtual display request. **Fractional refresh rates** (Auto, Always, Never) chooses whether 59.94 and 119.88 Hz are sent as such or rounded to 60 and 120. Detailed statistics show the requested mode, for example `Host mode: 2560x1440 @ 119.88 (matched)`.

- **PC network adapter advice for PyroWave (#143).** With PyroWave selected, the **Codec** row in Stream quality and the bitrate warning above 500 Mbps suggest setting the PC's network adapter to Transmit Buffers 2048 and Energy Efficient Ethernet off. In tests at 4K120 and 800 Mbps on an Intel I211, this was the best setting measured, with about a third less packet loss than the adapter's defaults (512, EEE on); 1024 did about as well as 2048, and the larger buffers added no latency. [PERFORMANCE_GUIDE.md](docs/PERFORMANCE_GUIDE.md#pyrowave-network-guidance) has the PowerShell commands.

- **In-app updates are offered again (#205).** Since 1.000.200 the prosperostore.net catalog has listed ProsperoLight with no content version (`content_version` is null for versions without a leading zero, such as `1.000.350`), so the update check found nothing to compare and **Update now** never appeared. The check now uses the release's version instead when it has the same `N.NNN.NNN` form; the catalog's signature covers both. This helps from 1.000.380 on: 1.000.350 and earlier still need one manual update to 1.000.380, or a catalog that fills in `content_version` ([darkxex/ProsperoStore#70](https://github.com/darkxex/ProsperoStore/issues/70)).

### Diagnostics

- **Statistics graphs (#179).** Touchpad + R1, or Statistics in the stream menu, now cycles Compact → Detailed → Graphs → Off. The Graphs page plots frame time, network jitter, decode time and estimated latency, with marks for discarded and repeated frames and network recovery. **Settings → Diagnostics → Statistics graphs** leaves the page out, and **Graph window** shows 2, 5 or 10 seconds of history.

- **Round-trip time in PyroWave logs (#196).** The once-a-second `PyroWave live` line in the diagnostic log now ends with the round-trip time to the PC and its variance (`rtt=2+-1 ms valid=1`), as the H.264/HEVC line already did. Before, PyroWave showed it only on the overlay.

- **PyroWave receive-thread timing (#144).** The PyroWave session summary now reports how long the receive thread spends handing each frame over (`submit_mean_us`, `submit_max_us`) and how many frames were dropped because memory ran out (`allocation_failures`). Frame buffers are no longer zero-filled before being overwritten, and a failed allocation drops the frame instead of crashing the app.

### Installation

Fully close ProsperoLight. For a folder installation, extract `PPSA99002.zip` and copy its complete `PPSA99002/` folder to `/data/homebrew/`. For a package installation, use `PPSA99002.pkg`. Install only one copy of the title. `SHA256SUMS` contains checksums for both downloads and for `ProsperoLight-1.000.380-source.tar.gz`, the complete source of this release with every dependency it was built from.

## 1.000.350

### Upgrading from 1.000.320

Your saved PCs, pairings, settings and shortcuts carry over; nothing needs to be done. Picture calibration is kept in `prosperolight-video-calibration.bin` and the battery setting in `prosperolight-battery.bin`, next to the other settings.

### Streaming

- **A new look for the stream menu, keyboard and statistics (#172).** The overlays are drawn as rounded panels with PlayStation button icons, follow the TV's safe area and scale for 1440p and 4K. The menu, Shortcuts and Settings open in a dock on the right: the menu is a 2×2 grid of cards (Keyboard, Mouse, Shortcuts, Statistics), followed by Settings and Back to game, then Disconnect and Quit, which turns red while armed. In Settings, on/off options are switches. The on-screen keyboard spans the bottom of the screen with a hint bar of button icons. The detailed statistics are a card with FPS, the latency estimate (colored by quality) and ping at the top, then Network and Stream sections and the frame graph; the compact statistics are a bar across the top with a green, yellow or red latency dot. Thanks to GuiDev1994.
- **A more detailed statistics overlay.** Its twelve rows follow a frame from the PC to the screen: stream, output, frames, network, loss, decode, drops, host, arrival, queue, presentation and a latency estimate. As in Moonlight, the codec names its bit depth and 4:4:4, the frame rate the host sent is shown apart from the rate that arrived, and frames never shown are a share of the last second. Loss figures cover the last 60 seconds, as in moonlight-xbox, so the row clears once the network recovers; the session totals move to the logs. New figures include the rolling bitrate, FEC recovery, frame reassembly time and presentation timing. PyroWave streams now fill host processing, queue delay, flips per second (VRR repeats included) and rejected or partial frames instead of showing N/A. With Paced+VRR the output row shows the VRR timing profile, repeat factor and target, or "(VRR refused)" when the PS5 refuses VRR. The latency estimate leaves out input and the TV. [PERFORMANCE_GUIDE.md](docs/PERFORMANCE_GUIDE.md) explains each row.
- **Scroll with the right stick in mouse mode.** The right stick now scrolls the PC like a mouse wheel, up and down or sideways, and the further it is pushed the faster the page moves. It scrolls in fifths of a wheel notch, so pages move smoothly; a full push scrolls 10 notches a second in any direction. A push close to an axis stays on it, so scrolling down does not drift the page sideways. The left stick alone moves the pointer, and the D-pad still scrolls one notch per press.
- **Right stick setting.** The stream menu's Settings choose what the right stick does in mouse mode: Smooth scroll, Scroll by notch (whole notches, for programs that ignore smaller steps) or Pointer (either stick moves the pointer, as before). The choice is kept with the other stream settings.
- **The touchpad works like a PC touchpad in mouse mode (#141).** It used to do nothing there. Slide one finger to move the pointer, tap for a left click, tap with two fingers for a right click, and slide two fingers to scroll (up scrolls up). To drag a window, tap and touch again at once, then slide; lift to drop. Two quick taps are a double click. Faster slides move the pointer further, and **Mouse speed** applies to the touchpad as well. Pressing the touchpad down for a shortcut (Touchpad + Square, + Options, ...) never clicks or moves the pointer. The sticks, buttons and D-pad work as before.
- **Picture calibration.** Settings → **Picture calibration** adjusts **Brightness**, **Contrast**, **Saturation** and **Color temperature** of the streamed picture, for H.264, HEVC and PyroWave in SDR. HDR streams are left as the PC sends them: there the same steps would act very differently from the preview. The statistics overlay and stream menu keep their normal colors. While one of these rows is selected, the panel beside the settings shows a test pattern drawn with the new values: steps just above black and just below white, a gray ramp and color bars. **Reset picture** returns to the standard picture. Changes apply from the next stream and are kept in `prosperolight-video-calibration.bin`.
- **DualSense speaker volume.** Settings → Sound → **Controller speaker volume** sets the level of the Vibepollo sound played on the controller's speaker, from 0% (muted) to 200%. 100% is the PC's level; above it the sound is amplified, and loud peaks are limited instead of distorting.
- **DualSense battery on the PC (#173).** The PC now shows the controller's battery level and whether it is charging, as with a DualSense plugged into it, and follows it when the cable is plugged in or pulled out. On Windows with Sunshine or Vibepollo, programs that read PlayStation controllers, such as Steam, show it; Windows' own Bluetooth settings do not, because the host's virtual controller is a USB device, which Steam also shows as connected by USB. An app cannot read the battery itself, so when a stream starts ProsperoLight sends a small helper, [ps5-hid-service](https://github.com/BlackBearRevived/ps5-hid-service), to the payload loader on port 9021 and asks it every 30 seconds. If the helper cannot be sent, stops answering or answers with invalid data, the PC sees an unknown battery again, as before, and the setting is grayed out with a "Battery helper not working" message until a later stream gets it working. Settings → Controller → **Send battery to PC** (on by default) turns it off; the PC then sees an unknown battery, as before.
- **Bitrate and total latency in the compact statistics.** The one-line statistics now show the video bitrate in Mbps, the estimated total latency of the detailed Latency row, the PC's encode time and the decode time, as other Moonlight clients do: `120.0 FPS  2160p PyroWave HDR  937.0 Mbps  total 12.7 ms: enc 1.6 dec 0.3 RTT 1  loss 0.00%`.
- **PyroWave from a PC on 2.5 or 10 GbE.** On a LAN, ProsperoLight now tells Vibepollo the console's gigabit link (`x-ss-video[0].pyrowaveLinkMbps`), so a PC on a faster network paces PyroWave to what the PS5 can receive instead of sending bursts it drops.
- **More DualSense trigger effects (#77).** Bow, Galloping and Machine effects, which were rejected before, are now played as close as the PS5 allows: Bow resists over the draw and releases at the end, Galloping and Machine vibrate over their range at the requested frequency. With **Diagnostic logs** on, `debug-trace.txt` records the first approximated and the first rejected effect of each type, with its raw bytes.

### Launcher

- **720p stream resolution (#160).** **Resolution** adds **1280 × 720**, next to 1080p, 1440p and 4K, for H.264 and HEVC, in SDR and HDR.

### Documentation

- [PERFORMANCE_GUIDE.md](docs/PERFORMANCE_GUIDE.md) and [PYROWAVE.md](docs/PYROWAVE.md) describe the PC network adapter settings needed for PyroWave above 600 Mbps (#168).
- The README and the About page thank GuiDev1994 and solidv.

### Build

- The RADV build uses its own pinned and checksum-verified zlib 1.3.2 instead of downloading it, so CI no longer fails when zlib.net is unreachable (#175).

### Installation

Fully close ProsperoLight. For a folder installation, extract `PPSA99002.zip` and copy its complete `PPSA99002/` folder to `/data/homebrew/`. For a package installation, use `PPSA99002.pkg`. Install only one copy of the title. `SHA256SUMS` contains checksums for both downloads and for `ProsperoLight-1.000.350-source.tar.gz`, the complete source of this release with every dependency it was built from.

## 1.000.320

### Upgrading from 1.000.300

Your saved PCs, pairings and settings carry over; nothing needs to be done. Custom shortcuts made in the new stream menu are saved in `prosperolight-shortcuts.txt`, next to the settings.

### Streaming

- **Stream menu (#139).** Press **Touchpad + Options** during a stream for Keyboard (Triangle), Mouse mode (Square), Shortcuts (L1), Statistics (R1), Settings (Options), Back to game (Circle), Disconnect (the game keeps running on the PC) and Quit game (Cross twice; closes the game on the PC). The menu is in English, or in Portuguese when the launcher language is Portuguese.
- **Full-size on-screen keyboard (#139).** **Touchpad + Triangle** still opens it, now with Esc, F1-F12, the navigation keys, arrows and the numeric keypad, in **US** or **Brazilian ABNT2** layout. The layout follows the launcher language (ABNT2 for Portuguese (Brazil)) and can be changed in the menu's Settings. Keys are sent by position, so the PC's keyboard layout decides the character, as with a USB keyboard. Ctrl, Alt, AltGr and Win apply to the next key (Ctrl, then C sends Ctrl+C); pressing one again sends it alone, so Win opens Start. Holding the D-pad repeats.
- **Windows shortcuts (#139).** Ten built-in shortcuts (Task Manager, Alt+Tab, Alt+F4, Alt+Enter, Start, Win+D, Win+E, Game Bar, Record that, screenshot) and up to 16 of your own, of up to four keys each, built on the keyboard.
- **In-game settings (#139).** Performance statistics, statistics at start, mouse mode, mouse speed (25-300%) and keyboard layout can be changed without leaving the stream. Resolution, frame rate, bitrate and codec stay in the launcher.
- **USB keyboards with ABNT2 keys (#139).** The `/?` key next to the right Shift and the keypad's separator now reach the PC as the ABNT2 keys instead of the backslash key.
- **Audio on the DualSense speaker (#161).** With Vibepollo 2.0.2 or later and its USB DualSense (`gamepad = usbip_ds5`), sound a game sends to the controller, such as radio calls in Control or Cyberpunk 2077, plays on the DualSense's own speaker. Audio the game sends to both the TV and the pad is heard on both, as on a console. Other hosts and stereo, 5.1 and 7.1 audio are unaffected.

- **Streaming no longer crashes on system software without VRR (#82).** On 4.50 the PS5 has no VRR calls, and starting a stream crashed on the first one. ProsperoLight now checks for them and keeps the output at a fixed refresh rate when they are missing. Confirmed on a 4.50 console.
- **The launcher log lists functions the system software does not have.** At start, `prosperolight-launcher.log` shows an `unresolved imports` line. Each listed function would crash the app when first used, and `tools/name-imports.py` names them from the build. A crash report for such a call now says so.
- **7.1 surround audio (#137).** The **Audio** setting adds **7.1 surround**, next to Stereo and 5.1. The eight channels play through the PS5's 8-channel output, with the side and back pairs in the order the PS5 expects. As with 5.1, the stream falls back to stereo when the PS5's surround output is unavailable. To hear 7.1, set the PS5's audio output to Linear PCM and use a receiver or headset that handles 7.1; with Bitstream (Dolby or DTS) the PS5 mixes it down. The host must also be set up for 7.1.

### Launcher

- **Add a PC by host name (#125).** **Add a PC** accepts a host name such as `my-pc.dyndns.org:47989` as well as an IPv4 address, for a PC reached by a dynamic DNS name. The prompt has an **abc** layout next to the number pad. Names are saved in lower case, so one PC is kept once.

### Build

- **Dependency updates:** mbedTLS 3.6.8, Opus 1.6.1, miniz 3.1.2, zlib 1.4, PacBrew 0.41.1, googletest 1.18.0, and newer PyroWave, Granite and UI kit revisions (#158). The weekly workflow now keeps a single dependency pull request open and leaves out an update whose patches no longer apply (#157).
- Pull request builds are uploaded as separate ZIP and PKG artifacts, and CI caches are saved from `main` only (#140, #145).

### Installation

Fully close ProsperoLight. For a folder installation, extract `PPSA99002.zip` and copy its complete `PPSA99002/` folder to `/data/homebrew/`. For a package installation, use `PPSA99002.pkg`. Install only one copy of the title. `SHA256SUMS` contains checksums for both downloads and for `ProsperoLight-1.000.320-source.tar.gz`, the complete source of this release with every dependency it was built from.

## 1.000.300

### Upgrading from 1.000.280

Your saved PCs, pairings and settings carry over, including the decoder **Pipeline** and **CPU cores** values saved by earlier versions. ProsperoLight declares VRR support again: if the PS5 still keeps the TV at a fixed refresh rate during **Paced+VRR** on a folder installation, refresh the title's registration in the loader.

### Streaming

- **Smoother pointer in controller mouse mode (#127).** The sticks now move the pointer every 8 ms (125 Hz) instead of every 50 ms (20 Hz), the rate ProsperoLight took from Moonlight Qt and Android, which stepped visibly on a TV. The speed is unchanged, and slow stick movements still move the pointer. The speed curve now follows how far the stick is pushed in any direction instead of applying to each axis apart, as Moonlight Qt does: a circle drawn with the stick no longer comes out as a square, and diagonals no longer move at half speed. Up and left no longer move faster than down and right.
- **PyroWave with Paced+VRR: even frame pacing at capped frame rates.** New switch **VRR immediate flips**, on by default. While the TV is idle, a frame is shown as soon as it is submitted instead of at the next vblank. On an idle VRR display that vblank only comes when the TV refreshes by itself, so frames from a steady 60 FPS source reached the screen in uneven 8/34 ms pairs and the TV's refresh readout swung between 48 and 120 Hz. Flips within one scanout of the last one still wait for the vblank, to avoid tearing a scan in progress. If the PS5 refuses an immediate flip, the stream goes back to vblank flips. Turn the switch off to get the previous behaviour.
- **PyroWave with Paced+VRR follows the V-Sync setting.** It used to force V-Sync on whatever the setting said, while HEVC followed it. With V-Sync off, every frame is shown at once, with lower latency and possible tearing. The statistics overlay now shows the real V-Sync state.
- **PyroWave with Paced+VRR: fewer stalls.** The stream now uses five display images instead of three. With three, waiting for a free image could mean waiting for the idle TV's next refresh, about 21 ms at its 48 Hz minimum, so frames arrived in bursts. While the TV's refresh actually follows the game, every third frame was still held back about 21 ms: the PS5 started each frame's GPU work only at the next vblank, which an idle VRR TV only has when it refreshes by itself. PyroWave now tells the console right after each submission that the work can start, as the HEVC path does. The pacing trace (`pyrowave-decisions-mode2.csv`) now records when each frame got its image (`acquired`) and when the GPU finished it (`gpu-ready`).
- **VRR works without the PS5's "Apply to Unsupported Games" setting.** ProsperoLight declares VRR support again, as it did before 1.000.280. Without that declaration the PS5 kept the TV at a fixed 120 Hz during Paced+VRR, even with a 60 FPS game. On a Hisense U68SF the screen can go black for a moment after the launch artwork. A folder install may need its title registration refreshed in the loader before the PS5 sees the change.
- **Experimental Paced+VRR options (off by default):** three more switches below **VRR timing**, for testing VRR stutter. They apply only with **Paced+VRR**.
  - **VRR re-flip repeats** (PyroWave only) repeats the picture on screen by showing its buffer again, instead of drawing it into a new image. If the display path refuses, the stream goes back to drawing repeats.
  - **VRR repeat near minimum** repeats a picture only when the TV would otherwise drop below its roughly 48 Hz VRR minimum, not as soon as a frame is late. It also shows 50 to 59 FPS once per frame instead of doubling it, so the TV runs at the game's rate rather than about 100 to 118 Hz. Frame rates below 50 FPS still use frame repetition.
  - **Ask PC for VRR** sends the host's VRR request when this PC's **Host VRR** setting is left at **Host default**.
  - The debug trace records the active options (`PyroWave VRR options`, `host_vrr=` in the launch line), the re-flip count, immediate and vblank flip counts (`PyroWave VRR flips`), and any refusal. These labels are in English in every language for now.
- **Decoder settings:** the **Pipeline** (Classic / Adaptive) and **CPU cores** (3-5) controls are back under **Decoder** in Settings, and saved values are kept. Classic decodes one frame at a time and can drop frames on 4K 120 fps HEVC; Adaptive overlaps frames. New and migrated profiles still start on Classic with 3 cores.
- **Decoder sizing options (off by default):** **Size decoder for frame rate** configures the decoder at least at the level 01.000.090 used for the selected resolution and frame rate (HEVC 4K above 60 fps: level 5.2) instead of only the level the PC's encoder reports. **Reserve four decoder pictures** keeps at least four decoded pictures, as 01.000.090 did. The debug trace's `Native decoder ready` line records the configured level and picture count.

### Launcher

- **Output resolution** and its descriptions are translated into every supported language.

### Build

- **One manifest for every dependency.** `deps.json` pins each third-party dependency to an exact commit or SHA-256, and `tools/deps.py` fetches, verifies and patches it. The repository no longer carries submodules or copied upstream trees: the UI kit, the update-check and self-update kits and miniz are fetched at the upstream version they came from, with ProsperoLight's changes kept as patches in `patches/`. The PyroWave, haptics and pin scripts are gone, and the setup scripts no longer hold URLs or hashes. `make deps-outdated` and `make deps-update NAME=<name>` move a dependency to a newer version, a weekly workflow opens a pull request for each one, and the notices table is generated from the manifest. Releases carry a source bundle with every fetched source. See docs/DEPENDENCIES.md.
- The PS5 package is built with ps5-pkgkit 0.3.0 (#130).
- Weekly dependency update pull requests are opened by the project's GitHub App, so they are built and tested like any other (#135).

### Installation

Fully close ProsperoLight. For a folder installation, extract `PPSA99002.zip` and copy its complete `PPSA99002/` folder to `/data/homebrew/`. For a package installation, use `PPSA99002.pkg`. Install only one copy of the title. `SHA256SUMS` contains checksums for both downloads and for `ProsperoLight-1.000.300-source.tar.gz`, the complete source of this release with every dependency it was built from.

## 1.000.280

### Upgrading from 1.000.250

Your saved PCs, pairings and settings carry over. Stream statistics now start hidden. To show them from the first frame, enable **Settings → Diagnostics → Show statistics at stream start**.

### Display and streaming

- **Output resolution** (Match stream, 1920 × 1080, 2560 × 1440, 3840 × 2160) sets the size the PS5 sends to the TV. With a 1440p stream and 1440p output, the picture is shown 1:1 instead of being scaled up to 4K and back down by a TV that only does 120 Hz at 1440p. Existing settings start at 3840 × 2160, as before. The setting's labels are in English only for now.
- PyroWave reaches 120 Hz on package installations. The driver now asks the PS5 for 120 Hz instead of reading the title metadata, which a package installation cannot read.
- PyroWave drives 3840 × 2160, 2560 × 1440 and 1920 × 1080 display modes at 59.94 and 119.88 Hz. The bundled RADV driver is updated to PS5_Mesa `75238ae`.
- The title no longer requests VRR at startup, which left some TVs on a black screen after the launch image. **Paced+VRR** in Frame pacing still requests VRR when a stream starts, and 120 Hz support is kept.

### Launcher

- The launcher shows the app icon and the installed version beneath the title. The About and Settings pages no longer repeat the version.
- The full-moon launch image is back.
- **Touchpad + R1** still toggles stream statistics during play.

### Installation

Fully close ProsperoLight. For a folder installation, extract `PPSA99002.zip` and copy its complete `PPSA99002/` folder to `/data/homebrew/`. For a package installation, use `PPSA99002.pkg`. Install only one copy of the title. `SHA256SUMS` contains checksums for both downloads.

## 1.000.250

### Upgrading from 1.000.200

Pair each saved PC once after updating so ProsperoLight can verify the PIN exchange and save the host certificate. Your saved PCs, settings and PS5 client identity carry over. Removing or unpairing one PC preserves the certificates for your other PCs.

### Streaming and diagnostics

- Choose **Auto**, **LAN** or **Remote** in each PC’s settings. Auto checks the route to the PC, including VPNs with private IP addresses. LAN starts with 1392-byte video packets and Remote starts with 1024. Existing PCs default to Auto.
- With **Diagnostic logs** enabled, the debug trace records the requested mode, route probe result and proposed packet size before the host launch request. After the RTSP handshake it records the effective mode and packet size. The native performance report retains the proposal if the handshake fails.
- Short button taps between controller polls now reach the host on both primary and additional controllers.
- Updated the Moonlight streaming library to `94c65fd`.

### Launcher and host sessions

- After an interrupted stream, the game stays running on the PC so you can resume it, even with **Quit host app after stream** enabled. Deliberately disconnecting still honors that setting.
- Choosing another app while a host app is running asks for confirmation. **Cancel** preserves the running app and **Quit and switch** starts the selected one.
- A reachable PC stays online if its app list times out. The launcher keeps the last successful list and checks for library changes every minute.
- If a settings save fails during file replacement, the last saved settings and PC list survive a restart.

### Installation

Fully close ProsperoLight. For a folder installation, extract `PPSA99002.zip` and copy its complete `PPSA99002/` folder to `/data/homebrew/`. For a package installation, use `PPSA99002.pkg`. Install only one copy of the title. `SHA256SUMS` contains checksums for both downloads.

## 1.000.200

### Stable: DualSense haptics, Wake-on-LAN, faster decoder recovery, and a PKG

### New

- **DualSense waveform haptics:** with Vibepollo 2.0.1, the host's haptic audio drives the DualSense's own vibration at 48 kHz instead of plain rumble. When the host stops sending it, the last rumble the host asked for comes back.
- **Adaptive triggers:** multi-zone trigger effects now work. The app and its runtime declare a newer SDK, which the console needs before it accepts them.
- **Wake-on-LAN:** a saved PC that is offline shows **Wake PC**. ProsperoLight learns the PC's MAC address from Sunshine while it is paired, sends the magic packet, and switches to **Open games** once the PC is up. A PC counts as offline only after three failed checks in a row.
- **PS5 package:** releases now include `PPSA99002.pkg`, the same app as a fake-signed package for package installers. Install either the folder or the package, not both.

### Changed

- **Decoder recovery:** after a picture error, the decoder asks the host for a keyframe again every second until one arrives, and it no longer refuses keyframes and P-frames whose slice header crosses a read window or packet boundary. Streams that used to freeze after an error now recover.
- **Stream-aware decoder setup:** the native decoder is sized from the stream's own H.264/HEVC parameters instead of a fixed picture count, recovers with a larger configuration when it runs out of room, and recovers from ordinary corruption at the next keyframe.
- **Intel hosts:** QSV H.264 streams no longer end with a parameter error after a few hundred frames.
- **Launch errors:** when a host refuses to start or resume a game, the launcher shows the host's reason (for example, a missing **Launch applications** permission) instead of a generic error.
- **"Host ready":** the launcher footer says "Host ready" instead of "Sunshine ready", since Punktfunk, Apollo and Vibepollo answer the same way. All 31 languages are updated.
- Built on ps5-opengl SDK 1.0.4; the shader cache is rebuilt once on first start. The UI kit, Lapy and the update helper are updated, and an interrupted in-app update now recovers.
- Versions are written without a leading zero from this release on: `1.000.200` follows `01.000.110`.

### Installation / update

Title ID remains `PPSA99002`; saved PCs, settings and pairing are kept. Close the app before updating. Extract `PPSA99002.zip` and copy the complete `PPSA99002/` folder to `/data/homebrew/`, or install `PPSA99002.pkg` with a package installer instead. Keep only one installation for this title. `SHA256SUMS` verifies both downloads.

## 01.000.110

### Stable: Punktfunk hosts, more box art, no wait before the stream

### New

- **Punktfunk hosts:** the decoder now reserves six pictures by default, so Punktfunk's GameStream stream (five reference frames) decodes on a release build. Before, it showed no picture. Streams from other hosts are unaffected.
- **JPEG and WebP box art:** covers that hosts such as Punktfunk pass through as JPEG or WebP now appear, as PNG covers always did.
- **PyroWave from punktfunk:** punktfunk's PyroWave revision is accepted; its shaders and bitstream code are the same as the supported one.

### Changed

- **No wait before the stream:** the check for a newer version runs on its own. When homebrew.page could not be reached, starting a stream, a home-screen forwarder included, waited about a minute for that check to give up.
- **Box art:** covers over 1 MiB load, and covers already fetched are kept in memory, so scrolling back through a large library does not download them again.
- Built on ps5-opengl SDK 1.0.2.

### Installation / update

Title ID remains `PPSA99002`; saved PCs, settings and pairing are kept. Close the app before updating. Extract `PPSA99002.zip` and copy the complete `PPSA99002/` folder to `/data/homebrew/`. Keep only one installation for this title. `SHA256SUMS` verifies the download.

## 01.000.100

### Stable: a home-screen tile for each PC game

### New

- **Home-screen forwarders.** A separate tile on the PS5 home screen can now start one PC app or game directly. The tile opens ProsperoLight with `--pc`, `--app` and `--exit-after-stream`; ProsperoLight shows its connecting screen at once, with no opening animation and none of the launcher's pages, and goes straight into the stream. If the PC is off, not paired or has no such app, the launcher opens and says why. Tiles are made with tools that follow the PS5 Forwarder Format, such as Forwarder Manager. See [docs/FORWARDER.md](docs/FORWARDER.md).
- **A list for forwarder tools.** The saved PCs, their apps and box art are kept under `/data/prosperolight/forwarder`, so a tool can let you pick a PC and an app instead of typing their names.
- **Start-up timing** in the diagnostic log: how long system modules, the decoder warm-up and storage take before the first frame.

### Changed

- **Stop app tells the truth.** When the PC accepts the stop but keeps the app running, the launcher says so instead of "App stopped", and starting another app explains why it cannot.
- **Launch background:** the picture the console shows while ProsperoLight loads is now a plain dark gradient in the connecting screen's colours. The home-screen background is unchanged.
- **PyroWave:** the app's high-frame-rate declaration is read from the folder the app runs from.
- Updated the bundled PS5-Lapy-JB-Daemon helper.

### Installation / update

Title ID remains `PPSA99002`; saved PCs, settings and pairing are kept. Close the app before updating. Extract `PPSA99002.zip` and copy the complete `PPSA99002/` folder to `/data/homebrew/`. Keep only one installation for this title. `SHA256SUMS` verifies the download.

> [!NOTE]
> The new launch background appears once ProsperoLight is registered again: remove its old registration from the PS5 home screen, then let ShadowMountPlus register the app. Everything else works without this step.

## 01.000.095

### Stable: improved frame pacing and unified stream overlays

### New

- **Live frame graph** in the statistics overlay.
- **Hold Circle to close the app** from the PCs screen, with a progress bar and translated hint.
- **Escape key** on the streaming keyboard.
- **Extended diagnostics:** timed traces and frame-interval reports, controlled by the existing diagnostic logging switch.

### Changed

- **Frame pacing and VRR:** reworked fixed-refresh output, low-FPS repetition, cadence recovery and refresh-rate transitions. H.264, HEVC and PyroWave now share the scheduling policy.
- **VRR compatibility:** updated the app declaration for older firmware, including system software 6.02.
- **Stream overlays:** PyroWave now uses the same statistics and keyboard presentation as H.264 and HEVC. Fixed missing PyroWave overlay content and incorrect refresh-rate formatting.
- **Decoder settings:** hidden the Classic/Adaptive and CPU-core controls. All configurations now use Classic with 3 cores; experimental implementations remain available for development.
- **App libraries:** removed the 64-app limit and bounded poster texture caching for large libraries.
- Added a catalog fallback when homebrew.page cannot be reached.
- Added compiler caching and signed build provenance. Releases now contain only `PPSA99002.zip` and `SHA256SUMS`; disk images are no longer distributed.

### Installation / update

Title ID remains `PPSA99002`; saved PCs, settings and pairing are kept. Close the app before updating. Extract `PPSA99002.zip` and copy the complete `PPSA99002/` folder to `/data/homebrew/`. Keep only one installation for this title. `SHA256SUMS` verifies the download.

> [!WARNING]
> **Re-register ProsperoLight after updating to enable the updated VRR support.**
> Remove its old registration from the PS5 home screen, then let ShadowMountPlus register the app again. Otherwise, the console may continue using the old VRR declaration.
>
> **Keep the installed app files and `/data/prosperolight/` — do not delete your settings or pairing data.**

## 01.000.090

### Beta: updates from the app, 31 languages, PyroWave, more of the DualSense

Everything in beta **01.000.080** is included.

### New

- **Updates from the app.** When homebrew.page lists a newer release, a dialog offers it.
  **Update now** downloads, checks and installs it, and ProsperoLight closes while its files
  are replaced; **What's new** shows the release notes first. This is the first release that
  can do it: coming from 01.000.080, install this one by hand once.
- **31 languages.** The launcher follows the console's language, or the one chosen in
  Settings. Many texts were adapted from Moonlight Qt and the rest were written for
  ProsperoLight; they have not been reviewed by native speakers, so corrections are welcome.
  Long texts scroll slowly instead of being cut.
- **PyroWave.** A GPU wavelet codec decoded with Vulkan, chosen in Settings with 4:2:0 or
  4:4:4 chroma and SDR or HDR10. It needs a Vibepollo/Vibeshine host that offers it and a
  wired network; the bitrate slider reaches 1000 Mbps while it is selected. It was
  contributed and tested by its author; we could not test it on our own host.
- **More of the DualSense reaches the game:** adaptive triggers, light bar, motion, touchpad
  contacts, and haptics from hosts that send them.
- **Frame rate:** 30, 60, 90 and 120 FPS, or **Custom** for any rate from 30 to 120.
- **Frame pacing:** Unpaced (the default, as before), Paced and Paced+VRR.
- **Settings for each PC:** mute the PC's speakers, let the host optimise the game, quit the
  host app after the stream, and optional Vibepollo requests (VRR, virtual display, scale).
- **More switches in Settings:** menu sounds, diagnostic logs, and a six-picture decoder
  slot for hosts that need it (off by default).
- Two more stream shortcuts: Touchpad + L3 and Touchpad + R3 send the host's Back and Guide
  buttons.

### Changed

- **Starting a stream.** The launcher fades to black and the stream shows one connecting
  screen. The television often changes its mode at that moment, and the change used to cut
  the connecting screen in two.
- **Access to `/data/prosperolight`** now comes from the upstream PS5-Lapy-JB-Daemon helper,
  started for this app only, and works on more firmware versions. The app no longer carries
  its own elevation code.
- Fixed a slow drift between the host's frame cadence and the console's, stalls while
  PyroWave pictures were processed, and the connecting artwork at 4K.
- A matching V-Sync frame is shown as soon as it is ready.
- Every file in the release ZIP is stored open to all (0777), as the console expects of an
  app; a tool that keeps a ZIP's permissions no longer leaves an app that cannot start.
- Box art is decoded by libpng.
- Releases carry the app folder as a ZIP and a raw exFAT image; the compressed `.ffpfsc` image is no longer published, to prevent compatibility issues with
  the in-app update worker and ProsperoStore, which install from the ZIP.

### Known

- On one test console the system crashed once when the app was closed after several
  120 FPS streams. It did not happen again; please report it if you see it.

### Installation / update

Title ID remains `PPSA99002`; saved PCs, settings and pairing are kept. Extract
`PPSA99002.zip` and copy its `PPSA99002/` folder to `/data/homebrew`, or use the
raw image `PPSA99002.exfat`. Keep only one format installed for the title. Close the app before replacing its files, then restart ShadowMountPlus or the
console. `SHA256SUMS` covers every download.

### Thanks

LedyBacer (PyroWave, DualSense, pacing, languages, per-PC settings), KrisEnigma (V-Sync
frame matching, the six-picture slot) and everyone who reported results.

## 01.000.080

### Beta: a new launcher, four controllers, files that survive updates

Everything in experimental beta **01.000.070** is included; its notes below
still apply to the stream itself.

### New

- **A new launcher.** It is drawn by the GPU with the widgets of
  [ps5-homebrew-ui](https://github.com/blackbearreloaded/ps5-homebrew-ui), at
  up to 4K, in ProsperoLight's own Moonlight theme: frosted panels over a
  night-blue sky. Four tabs: PCs, Games, Settings, About.
  - **PCs.** Every saved PC is on screen with its state: ready, needs pairing,
    or offline. The panel beside the list shows its address, port, pairing, app
    count and running app. **Remove** must be held; **Unpair** asks first.
    Triangle searches the network again.
  - **Games.** Box art is shown as posters and the list scrolls. The selected
    app's name is the headline, the page takes its colours from the poster, and
    the running app carries a badge.
  - **Settings.** Rows are grouped, left and right change a value, and bitrate
    is a slider from 10 to 300 Mbps. At 4K a meter shows the bitrate against
    the decoder's measured limit.
  - **About.** Credits, the version, three steps to get started, and the
    folders the settings, the pairing and the logs are in.
  - Address and port are typed on a number pad inside the launcher.
  - The screen keeps moving while a PC is slow to answer.
- **Sounds.** Every widget has its sound: moving, choosing, tabs, sliders,
  dialogs, notices, and starting a stream.
- **Up to four controllers.** Every user signed in on the PS5 plays with their
  own controller. Turn on another controller, choose a user for it when the PS5
  asks, and it joins as the next one, before or during a stream. `Touchpad + L1`
  (leave the stream) and `Touchpad + R1` (statistics) work on every controller;
  mouse mode and the stream keyboard stay with the first one.
- **Sunshine port per PC.** The PCs page has a **Change port** button, and
  **Add a PC** accepts `address:port`. A PC found on the network uses the port
  Sunshine advertises.
- **One folder for everything the app writes.** When it starts, ProsperoLight
  asks the console's ELF loader for access to the filesystem, the way
  ProsperoEden does. Saved PCs and settings are then in
  `/data/prosperolight/config`, the pairing in `/data/prosperolight/pairing`,
  and the logs in `/data/prosperolight/logs`. An update or a reinstall does not
  touch them, and the first start brings the settings and the pairing over, so
  nothing is paired again. With no ELF loader on port 9021 the app uses its own
  storage as before.
- **One connecting screen.** The launcher's connecting screen stays on the
  television while the stream connects, its bar moving with each step; when the
  first picture arrives the bar runs to its end and the screen fades into the
  stream. `Touchpad + L1` still cancels.
- **New version notice.** Once per launch the app asks the homebrew.page
  catalog whether a newer ProsperoLight is listed, and says so in a notice that
  stays for ten seconds. Nothing is downloaded or installed.
- **Crash report.** If the app faults it writes `logs/crash-last.txt`;
  `tools/symbolize-crash.py` names the functions.
- **The stream shortcuts are named after their button.** They were written
  `Select + ...`; the button is the touchpad, so they are now `Touchpad + L1`,
  `Touchpad + R1`, `Touchpad + Square` and `Touchpad + Triangle`. The shortcuts
  themselves did not change, and buttons are shown as glyphs.

### Fixed

- No black screen when the app opens: the console's splash picture stays until
  the launcher has drawn its first frame.
- The launcher no longer stands still for a second every few seconds (its log
  is written by a thread of its own).
- Stopping a running app from the launcher no longer closes ProsperoLight.

### Good to know

- The app file grows from 5 MB to 32 MB: the launcher brings the ps5-opengl
  runtime, and the update check brings libcurl. The app folder has one more
  file, `sandbox-elevator.elf`, the helper the ELF loader runs.
- Opening the app takes about five seconds; the splash picture covers it. After
  a stream above 60 Hz or in HDR the screen stays black for five seconds before
  the launcher returns, while the television changes mode.
- PC and app names can use western and central European letters and Cyrillic.
  Other scripts are not drawn yet.
- Saved PCs and settings from earlier versions are kept. Going back to an
  earlier version resets them; pairing is kept.
- `pairing/key.pem` under `/data/prosperolight` is what lets this console
  connect to a paired PC: keep it private.

### What was tested

On a PS5 with a 4K television: the launcher and its four tabs, filesystem
access and the move of settings and pairing to `/data/prosperolight`, the
connecting screen handed to the stream, a stream and the return to the
launcher. On the PC: the launcher's screens and logic against a pretend
Sunshine network, and the unit tests.

## 01.000.070

### Experimental performance beta — new decode and presentation threads

This is a **prerelease**, not a replacement for stable **01.000.060**. It
supersedes beta 01.000.062.

- Decoding and presentation now run on separate threads. Decoding no longer
  waits for a flip, and every display refresh shows the newest decoded frame.
- A stream that outruns the decoder keeps playing at the decoder's pace. The
  rule that showed one frame every 100 ms once decoding fell behind is removed.
- Stream threads are kept off the CPUs reserved for the decoder, and the video
  receive thread has a CPU of its own.
- The flip wait uses flip events instead of polling or waiting for a vblank.
- The overlay separates network, decoded and displayed frame rates, and frames
  lost on the network from frames discarded because decoding fell behind.
  Decode time covers the last second (mean, 95th percentile and load).
- New settings: **V-Sync** (Off flips immediately and tears), **Decoder
  pipeline** (Classic by default; Adaptive is experimental) and **Decoder CPU
  cores** (3 by default; 4 and 5 are experimental).
- Bitrate presets gain 50, 60 and 70 Mbps.
- A failed stream now says whether the connection was lost while streaming or
  never completed, with the stage and the error code.
- moonlight-common-c is updated, and the performance summary is also written
  to klog.

### Know the bitrate limit

The PS5 decoder, not the network, limits the usable bitrate, and this beta
does not raise that limit. Measured at 4K HEVC: smooth up to 80 Mbps at
120 FPS and about 115 Mbps at 90 or 60 FPS; above 100 Mbps at 120 FPS and
145 Mbps at 90 FPS the stream freezes about once a second. The table and chart
are under [Bitrate limits](https://github.com/BlackBearRevived/ProsperoLight#bitrate-limits).

### What was tested

Run on one PS5 with one NVENC host at 4K, 120 FPS, HEVC SDR, with both decoder
pipelines. 1440p, 1080p, 60 and 90 FPS, HDR, H.264 and V-Sync Off use the same
code but were not re-run on a console for this beta. The Adaptive pipeline had
one defect fixed after its last console run; leave it on Classic unless you
want to help test it.

### Please report your results

Use [GitHub issues](https://github.com/BlackBearRevived/ProsperoLight/issues) and include:

- PS5 firmware; Sunshine/Vibepollo version; host GPU and driver.
- Codec/HDR, resolution/FPS, bitrate, stereo/5.1, Ethernet or Wi-Fi.
- The three new settings, and whether this beta is smoother, unchanged, or
  worse than `.062` or `.060` in the same game.
- With the overlay on (Touchpad + R1): the "Decoder", "Decode (last second)" and
  both "Frames dropped" lines.
- If available, attach `performance-last.json` and `performance-frames.csv` from
  the app's `/download0/moonlight/` save directory. These are overwritten by the
  next stream; the console may expose them inside the title's UFS2 `download0.dat`.
  **Do not upload the entire save image**: it may contain pairing credentials.

### Installation, update and rollback

Title ID stays **PPSA99002**. Choose `PPSA99002.ffpfsc`, or extract
`PPSA99002.zip` and copy its `PPSA99002/` folder to `/data/homebrew`.
Do not keep both formats installed. Close the app before replacing files, then
restart ShadowMountPlus or the console. `SHA256SUMS` covers both downloads.
Existing pairing and settings are retained. To roll back, replace the beta with
the corresponding `.062` or `.060` download and restart ShadowMountPlus or the
console.

Local reproduction:
`make ffpfsc FEC_SIMD=1 OPUS_SIMD=1 PERFORMANCE_DETAIL=1 FLIP_POLL_US=200 INPUT_POLL_US=2000 VIDEO_SLICES_PER_FRAME=8`.

## 01.000.062

### Experimental performance beta — help test 4K120

This is a **prerelease**, not a replacement for stable **01.000.060**.
Improved decode headroom; remaining 4K120 stuttering is under investigation.

- Requests eight slices per frame for increased decoder parallelism. Local HEVC
  tests confirmed eight slices and lower decode times, including comparable
  compressed-frame sizes. Gameplay windows included Windows/RDP login transitions:
  these are promising observations, not a controlled percentage improvement.
- Shortens input polling to a 2-ms target and accounts for polling work time.
  This does not establish a measured input-to-photon latency reduction.
- Enables CPU-feature-checked FEC SIMD and Opus SIMD, with 200-us flip polling.
- Reduces repeated GPU cache-flush work and avoids heap allocation for common
  socket polls. Preserves bounded presentation overlap and source ownership.
- Includes local performance summaries and bounded per-frame timing records for
  diagnosis. No streamed images, typed text, or automatic remote telemetry.
- Includes PC removal/re-pairing improvements for changing host software.

Decoder depth stays **one**, worker affinity/priority remain unchanged, every
decoded picture remains eligible for presentation, and experimental pacing and
audio-backlog dropping are **off**. No host configuration is modified. Eight
slices may behave differently with other encoders/codecs; report regressions.
Higher bitrate is not higher FPS, and sustained 120 FPS is not guaranteed.

### Please report your results

Use [GitHub issues](https://github.com/BlackBearRevived/ProsperoLight/issues) and include:

- PS5 firmware; Sunshine/Vibepollo version; host GPU and driver.
- Codec/HDR, resolution/FPS, bitrate, stereo/5.1, Ethernet or Wi-Fi.
- Game and whether this beta is smoother, unchanged, or worse than `.060`.
- Complete Windows/RDP login first, reconnect, then warm up for 30 seconds and
  play the same area for two minutes. Return with Touchpad + L1 and close the app.
  Separate login/menu/teardown time from gameplay. Stop early if unusable.
- If available, attach `performance-last.json` and `performance-frames.csv` from
  the app's `/download0/moonlight/` save directory. These are overwritten by the
  next stream; the console may expose them inside the title's UFS2 `download0.dat`.
  **Do not upload the entire save image**: it may contain pairing credentials.

### Installation, update and rollback

Title ID stays **PPSA99002**. Choose `PPSA99002.ffpfsc`, or extract
`PPSA99002.zip` and copy its `PPSA99002/` folder to `/data/homebrew`.
Do not keep both formats installed. Close the app before replacing files, then
restart ShadowMountPlus or the console. `SHA256SUMS` covers both downloads.
Existing pairing/settings are retained. To roll back, replace the beta with
the corresponding `.060` download and restart ShadowMountPlus or the console.

Local reproduction (ordinary `make` retains conservative development defaults):
`make ffpfsc FEC_SIMD=1 OPUS_SIMD=1 PERFORMANCE_DETAIL=1 FLIP_POLL_US=200 INPUT_POLL_US=2000 VIDEO_SLICES_PER_FRAME=8`.

## 01.000.060

### Smoother 4K120 streaming

- Enabled bounded decode/presentation overlap: the next picture can decode while
  the previous native flip completes, with at most one outstanding submission.
  Source surfaces and shared GPU memory remain protected until completion.
- Improved stale-frame handling, short-window FPS metrics, and fractional-refresh
  negotiation (for example, a 120 FPS request on 119.88 Hz output).
- Added a small local post-session performance summary and regression checks for
  presentation ownership, timeout handling, and incomplete report writes. No
  remote telemetry or streamed content is collected by this summary.

### 4K120 before / after

One paired Hollow Knight test on PS5 firmware 6.02, using wired Ethernet,
3840×2160 at a requested 120 FPS, HEVC SDR, 80 Mbps, stereo, and 119.88 Hz output:

| Measurement | Before: overlap off | After: overlap on |
| --- | ---: | ---: |
| Decoded / presented frames | 16,769 / 12,686 | 14,058 / 14,058 |
| Stale presentation skips | 4,083 (24.3%) | 0 (0%) |
| Mean enqueue-to-decoder-callback wait | 5.468 ms | 0.016 ms |
| Sampled pending video queue peak | 5 frames | 0 frames |
| Mean decoder-call time | 6.869 ms | 6.934 ms |
| p99 CPU-observed completion interval | 75.499 ms | 31.499 ms |

The tester reported **lots of stuttering before** and **much smoother playback
after**. Neither run reported network frame gaps or audio errors. The improvement
is in queueing and presentation, not faster hardware decoding.

These are whole-session measurements from one comparison, including startup and
menus, with different session lengths. The baseline was instrumented with overlap
disabled, not the exact public `01.000.055` binary. This is not a guarantee of
locked 120 FPS, lower input-to-photon latency, or a fix for every high-bitrate/Wi-Fi
setup. CPU-observed frame age increased from 12.560 to 16.854 ms; overlap changes
when completion is observed, and the baseline excludes skipped pictures from
that metric. It cannot establish an end-to-end latency change.

See the [Round 2 measurements and methodology](https://github.com/BlackBearRevived/ProsperoLight/blob/01.000.060/docs/PERFORMANCE_ROUND_2.md#release-checkpoint--01000060).
Further performance work is deferred to the next version: FEC SIMD, Opus SIMD,
audio catch-up, and shorter flip polling are **not enabled** in this release.

### Installation / update

Title ID remains `PPSA99002`; existing pairing and preferences are preserved.
Choose `PPSA99002.ffpfsc` or extract `PPSA99002.zip` and copy its `PPSA99002/`
folder to `/data/homebrew`. Do not keep both formats installed for the same
title. Close the app before replacing its files, then restart ShadowMountPlus
or the console. `SHA256SUMS` covers both downloads.

## 01.000.055

- Added a persistent Stereo / 5.1 surround setting.
- Added Moonlight-compatible 5.1 Opus negotiation and PS5 eight-channel AudioOut,
  with the unused side channels silenced and automatic stereo fallback when the
  surround port is unavailable.
- Compacted the Settings rows so all seven controls and the shortcut note remain
  visible above the footer.
- Replaced the temporary demo app cards with a clear loading state while the
  Sunshine application catalog refreshes.
- Unified the mbedTLS structure configuration across the C and C++ stream code,
  preventing identity initialization from overwriting the live PS5 pad state.

## 01.000.050

- Added independently selectable 90 and 120 FPS streaming at 1080p, 1440p,
  and 2160p, with native 4K/119.88 Hz output validated on PS5 hardware.
- Preserved native 4K presentation for high-resolution HFR streams and restored
  the launcher output cleanly when a stream ends.
- Added an application-side startup transition for TVs that resynchronize when
  an HFR-capable title opens.
- Moved Sunshine discovery behind the first rendered launcher frame for faster
  visible startup.
- Documented that HFR setting changes should be applied before launching, or
  followed by stopping and relaunching the active Sunshine application.
- Clarified that wired Ethernet is recommended for high-resolution and HFR
  streaming.
- Added guidance to tune bitrate per configuration because maximum bitrate can
  reduce smoothness at 4K or high frame rates.
