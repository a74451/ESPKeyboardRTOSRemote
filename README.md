# ESPKey System Briefing & Technical Documentation (AI-to-AI Handoff)

## 1. Project Overview
**ESPKey** is a physical USB HID keyboard/mouse emulator, portable macro pad, and wireless remote administration tool built on the **ESP32-S3** microcontroller. The device executes complex automation sequences (macros) stored locally on physical media or sent wirelessly over encrypted radio links.

---

## 2. Hardware Platform and Native Pinout
*   **MCU**: ESP32-S3 (Dual-Core Xtensa LX7 with native USB OTG).
*   **Display**: TFT ST7735 (160x80 pixels).
*   **Storage**: MicroSD card slot (configured in 4-bit SDMMC mode) with automatic fallback to internal Flash memory (`LittleFS`).
*   **Physical Control**: A single tactile button tied to **GPIO 0** (the chip's bootstrap pin).

---

## 3. Software Architecture & Task Allocation (FreeRTOS)
The firmware leverages the ESP-IDF FreeRTOS implementation to manage asynchronous operations across the two processing cores:

*   **Core 0 (System and Communication)**:
    *   Manages network stacks (Wi-Fi SoftAP, asynchronous Web Server, DNS Captive Portal, BLE, and ESP-NOW).
    *   Executes the graphics update task (`displayTask`) and coordinates horizontal text scrolling (`handleScrollText`).
    *   Checks the physical button state during early boot phases.
*   **Core 1 (Automation Execution)**:
    *   Runs the macro processing engine (`macroTask`) in an isolated loop. This prevents long typing sequences, precise pauses (*delays*), and repetition blocks (*loops*) from blocking system communication or freezing the user interface.

---

## 4. Shared Resource Management (Safety Mutexes)
To prevent hardware access collisions between asynchronous tasks running on different cores, the system implements two strict binary mutexes:

### A. Display and Storage Mutex (`spiMutex`)
*   **Context**: The TFT ST7735 display and the MicroSD card reader share the physical lines of the SPI bus. Simultaneous data transfer attempts cause signal corruption and file system damage.
*   **Mitigation**: Every screen drawing sequence or storage read/write transaction must acquire the `spiMutex` first. Graphic rendering helpers (`renderDisplay`, `renderLockScreen`, `renderForgotPinScreen`) manage this mutex internally to simplify calling code and minimize deadlocks.

### B. USB HID Mutex (`usbMutex`)
*   **Context**: The native TinyUSB stack on the ESP32-S3 is **not thread-safe**. Sending keyboard/mouse commands simultaneously from the Web Server (Core 0), BLE callbacks (Core 0), and background macros (Core 1) corrupts the USB stack memory, triggering intermittent chip reboots.
*   **Mitigation**: Any physical keypress or mouse event must acquire the `usbMutex` at the character/event level, enforcing mutual exclusion across cores.

---

## 5. Wireless Protocol Coexistence and RF Protection
The ESP32-S3 contains a single physical RF path (shared antenna). To prevent transceiver conflicts, the system uses a cross-disable logic stored in NVS (`preferences`) that restricts operation to one mode at a time:

1.  **Radio Modes**:
    *   `WiFi SoftAP`: Activates the Web Server; disables BLE and ESP-NOW.
    *   `BLE`: Activates Bluetooth; disables Wi-Fi and ESP-NOW.
    *   `Remote Link`: Activates ESP-NOW; disables Wi-Fi and BLE.
    *   **Radio test**: `tools/RadioTest/RadioTest.ino` turns on only the Wi-Fi network (`ESPKey_TEST`) and BLE advertising (`ESPKey_BLE_TEST`) and shows on the screen whether each is on the air. Flash it once with *USB Mode: Hardware CDC and JTAG* and once with *USB-OTG (TinyUSB)* to tell whether the USB mode affects the radio.
    *   **Checked, not assumed**: after starting, the firmware checks that the Wi-Fi network (`WiFi.softAP` result, one retry) and the BLE advertising (`isAdvertising`, up to 4 tries) are really on the air. The footer shows the name phones will list (`WiFi: ESPKey_XXXX` / `BLE: ESPKey_BLE_XXXX`) or the failure; the menu shows `[FAIL]` instead of `[ON]`; turning it on from the menu shows the name or `FAILED to start`. The `RADIO` command reports it over USB/BLE.
2.  **Delayed Inactivity Reboot (`pendingRebootTime`)**:
    Switching RF stacks dynamically can lead to memory allocation issues. The system mitigates this by scheduling a physical reboot after **4 seconds of user inactivity**. Actively navigating the menu resets this timer by 4 seconds, allowing users to adjust multiple parameters before the reboot executes.
3.  **GPIO 0 Boot Bypass**:
    Since the only button resides on GPIO 0, holding it down while inserting the USB cable forces the chip into ROM bootloader mode, blocking normal execution. Therefore, the factory recovery option is handled directly from the security interface rather than during early boot.

---

## 6. Physical Holding Interaction Logic (Real-Time Tuning)
To streamline navigation with a single physical button, the system implements a **Hold-to-Cycle / Hold-to-Increment** pattern via three custom helpers declared in `Display.h`:

*   `handleHoldToggle()`: Manages binary states (ON/OFF) with immediate color-coded visual feedback (Green for Active, Red for Disabled).
*   `handleHoldCycle()`: Cycles through closed lists of options (such as Screen Rotation or Remote Link Modes) every 800ms during button retention. Confirmations (Clipboard mode, Load Profile) use the same BACK-first cycle.
*   `handleHoldTuner()`: Increments numerical variables (such as typing delay, from 1ms to 50ms) every 150ms during button retention, rendering a proportional load bar.
*   *Interaction Isolation*: Setting the state `isTuningSetting = true` suspends the background text scrolling task (`handleScrollText`), preventing visual artifacts on the screen during parameter calibration.

---

## 7. Security Architecture, Lockouts, and Recovery

### A. Control Interface Restrictions
When the device status is set to locked (`isDeviceLocked = true`), either at boot or when accessing protected paths:
*   Critical Web Server routes (`/type`, `/execute`, `/save`, `/get-config`) reject requests with an `HTTP 403 Forbidden` code.
*   The root path `/` serves a plain text `HTTP 200` response ("Device Locked") so mobile captive portal detection does not drop the Wi-Fi connection.
*   The BLE characteristic write callback (`BleHandler::MyCallbacks::onWrite`) drops incoming packages before they reach the USB emulation layer.

### B. Single-Button PIN Entry (Gesture Model)
PIN code entry (4 digits) is handled entirely with the single physical button using three discrete gestures:
*   **Short Click**: Increments the selected digit (`+1`, rolling over from 9 to 0).
*   **Short Hold & Release**: Confirms the active digit and advances the cursor to the next position.
*   **Long Hold (> 1.5 seconds)**: Deletes the previous digit and moves the cursor back. The footer text updates to `Release:OK  Hold:Del` while holding, indicating what action will occur.

Digits are displayed on screen during entry to let the user verify the sequence, which removes the need for a secondary confirmation prompt when setting a new PIN. Only the digit segment is redrawn on state changes to prevent screen flickering.

### C. Cancel Actions and Accidental Lock Prevention
The "Set New PIN", "Confirm PIN", and "Unlock Security Area" screens allow cancellation. Performing a long hold while the cursor is on the first digit aborts the operation without committing changes, reducing the risk of locking the device with accidental values. The boot screen is an exception; it cannot be bypassed, and a long hold simply resets the current input.

### D. Wrong PIN Cooldown
To mitigate brute-force attempts, the system monitors consecutive failures (`pinAttemptCount` stored in RAM). After the 3rd wrong attempt, an escalating cooldown timer is applied (3s, 6s, 9s, capped at 30s) and displayed as a countdown. A successful login resets this counter. Note that resetting the power clears this RAM counter.

### E. Security Folder Access Gate
If PIN protection is enabled (`pinEnabled`), attempting to access the "Security" folder triggers the PIN entry screen, even if the device was unlocked at boot. This adds a layer of protection when the device is left unattended. If protection is disabled, the directory opens directly.

### F. Factory Reset Procedures
*   **Voluntary Wipe (Menu)**: Erases the active macro configuration (`config.json`) but **retains administrative settings** (such as PIN configuration and display rotation).
*   **PIN Recovery Wipe (Destructive)**: Accessed via the PIN entry screen after a failed login. Holding the physical button for 5 seconds disables PIN protection, resets the PIN to `1234`, and **completely deletes the macro configuration file** (`config.json`). Screen rotation settings stored in NVS are preserved. This deletion is designed to protect sensitive credentials stored in plain text inside macros if the physical device is lost.

---

## 8. Asynchronous Web Config Sync and Flash Preservation
The Web Control Panel updates system parameters asynchronously using AJAX calls to `/set-sys?delay=X&rotation=Y`.
*   To prevent premature flash wear from repeated sliders adjustments, the browser interface uses a **400ms debounce timer**.
*   The ESP32 firmware compares incoming values against the RAM state, performing a physical write to NVS **only if the values have actually changed**.

---

## 9. Project File Mapping
*   **`ESPKeyboardRTOSRemote.ino`**: Initializes FreeRTOS tasks, mounts storage systems, loads system settings, and executes the DNS Captive Portal loop.
*   **`Config.h`**: Maps physical hardware pins, sets system constants, and declares global variables.
*   **`FileSystem.h`**: Coordinates storage read/write operations and populates the menu tree (`appendSystemMenu`). Handles multi-profile configuration files.
*   **`Display.h`**: Contains graphic rendering engines for the UI, text scrolling tasks, and button retention gesture algorithms.
*   **`ActionEngine.h`**: Runs the USB keyboard/mouse emulation task on Core 1 and implements standard delays, loop limits, alt codes, and key holds.
*   **`LinkEngine.h`**: Wireless link between two ESPKeys (pairing, encrypted transport, CONTROLLER/RECEIVER/DUPLEX).
*   **`Commands.h`**: Text commands shared by USB serial and BLE.
*   **`RadioManager.h`**: Controls exclusive transitions between wireless stacks (Wi-Fi AP, BLE, and ESP-NOW).
*   **`WebServerHandler.h`**: Hosts the Captive Portal, serves API routes, and handles live background configuration updates.
*   **`BleHandler.h`**: Manages the Bluetooth GATT service and parses incoming remote control packets.
*   **`MassStorage.h`**: Implements the USB Mass Storage Class (MSC) mode, exposing the MicroSD card directly to a computer as a removable storage device.
*   **`WebHTML.h` / `WebCSS.h` / `WebJS.h`**: Embedded frontend assets served to client browsers for device administration.
*   **`profiles/`**: Pre-configured macro suites (e.g., `sysadmin.json`, `gaming.json`, `demo.json`) read from storage.

---

## 10. Wireless Link: CONTROLLER, RECEIVER, DUPLEX (ESP-NOW, paired and encrypted)
Two ESPKeys, one on each PC. `System Config > Link`, hold: the options cycle (OFF, CONTROLLER, RECEIVER, DUPLEX); release on the one you want. The device restarts in that role (Wi-Fi and BLE turn off; the link uses the radio alone). Engine: `LinkEngine.h`.

| Mode | Sends | Accepts from the other ESP |
|---|---|---|
| CONTROLLER | menu macros; text/keys/data from its USB port | only data for its USB port |
| RECEIVER | nothing | macros, text to type, data for its USB port |
| DUPLEX | everything | everything (it is both) |

*   **Pair once**: CONTROLLER/DUPLEX: hold the first menu item `LINK: PAIR NOW!` (afterwards it reads `LINK #code (re-pair)`); RECEIVER: hold and release on PAIR; or press **Pair** in the web app. Do both within 30 s. X25519 public keys are exchanged by broadcast and each side derives the same pair key (never sent over the air); both screens show the same 4-digit code. The pair is stored in NVS (namespace `clip`).
*   **Menu**: on CONTROLLER/DUPLEX, holding a macro runs it on the other PC: the screen shows **DELIVERED**, **REFUSED** (other ESP locked by PIN, or it is a CONTROLLER) or **NO REPLY**. Other link events show in the menu footer for 3 s.
*   **Transport**: unicast to the paired MAC, encrypted by ESP-NOW with the pair key. Messages up to 16 KB in 240-byte parts; the receiver answers ACK (accepted) or NACK (refused, with the reason); without an answer in 1.2 s the whole message is resent (up to 3 times). Duplicates are ignored (and ACKed again). The radio callback only queues frames; everything else runs in `linkTask`.
*   **Air frame**: `[0xC1][0xB0][version=2][type][id lo][id hi][part][total][data]`, type 1 = data for the USB port, 2 = ACK, 3 = pairing (32-byte public key), 4 = macro, 5 = text to type, 6 = NACK (reason: 1 locked, 2 mode), 7 = heartbeat (flags: 1 USB app open, 2 locked; mode).
*   **Connection feedback**: paired ESPs send a heartbeat every 3 s (and right away when the other one appears or the USB app opens/closes); no news for 10 s = offline. The menu footer shows `#code ESP` + signal bars (or `:OFF`) and `PC:ON` when the web app/agent has this ESP's USB port open. Short footer notices: other ESP connected/lost, other PC opened/closed the app, PC app connected/closed, phone connected (BLE), Wi-Fi device joined/left. The first contact after power-on shows a 1.5 s "CONNECTED" screen (skipped if you are using the device). The RECEIVER screen has an "Other ESP: online + bars" line.
*   **Data for the USB port** arrives as `RECV <id> <base64>` on the other ESP's USB serial. If nothing has the port open, the last message is kept and delivered when a program opens it.
*   **Clipboard bridge** = both ESPs in DUPLEX + `agent/agent.py` on both PCs (it sends the clipboard with `SEND` and writes what arrives with `RECV`). Without the agent, the web app's **Link** tab does the same by hand. `System Config > Clipboard > Bridge: Link DUPLEX` switches to DUPLEX; devices left in the old clipboard mode migrate to DUPLEX at boot.

## 11. Text commands over USB serial and BLE (`Commands.h`)
The same commands work on the USB serial port (web app over USB, agent, Arduino Serial Monitor, PowerShell) and over BLE. One command per line; answers come back on the same channel.

*   **This PC**: `T:<text>`, `K:<key or combo>`, `H:<mouse>`, `M:<id>` (menu shortcut), `STOP`, `PING` -> `PONG v2 mode=.. paired=.. code=.. layout=.. locked=..`, `REQ_HASH` -> `HASH:n`, `REQ_CONFIG` -> `CFG_START` / `CFG_PART:..` / `CFG_END`, `RADIO` -> `RADIO wifi=0|1 ap=0|1 ssid=.. ch=n clients=n ble=0|1 init=0|1 adv=0|1 phone=0|1 name=.. link=.. heap=n` (what is really on the air: `wifi`/`ble` = turned on, `ap`/`adv` = phones can see it).
*   **Other PC (link)**: `SEND <base64>` or `SENDTXT <text>` (data for its USB port), `TYPE <text>` or `TYPE64 <base64>` (it types), `RKEY <combo>`, `RMACRO <id>` (runs this menu's shortcut there), `PAIR`.
*   **Answers**: `QUEUED <id> <bytes>`, `SENT <id> OK|FAIL|REFUSED <locked|mode>`, `ERR <reason>`, `RECV <id> <base64>`, `INFO ..`, macro progress `STEP i/n` and `DONE ok|aborted`, other ESP state `PEER online=0|1 rssi=<dBm> com=0|1 mode=.. locked=0|1` (after `PONG` and on every change). Other lines are firmware logs: readers ignore what they do not know.
*   While locked by PIN only `PING`, `RADIO`, `REQ_HASH`, `REQ_CONFIG` and `STOP` work.
*   PowerShell example (no install): `$p = New-Object System.IO.Ports.SerialPort COM5,115200; $p.DtrEnable = $true; $p.Open(); $p.WriteLine("SENDTXT hello"); Start-Sleep 1; $p.ReadExisting(); $p.Close()` (`DtrEnable` is required: without it the ESP thinks nobody is listening).

**One-button navigation**: single click = next item; **double click = previous item** (within 320 ms); hold = open/confirm. While holding, a thin bar grows along the bottom edge until it confirms at 800 ms. In landscape the menu shows a `Click: next   2x: back` legend. System Config is ordered by how often items are used (connections and Layout first; Diagnostics, Save Menu and Help lower).

**Build settings (Arduino IDE > Tools)**: `USB Mode: USB-OTG (TinyUSB)` and `USB CDC On Boot: Enabled` (keyboard/mouse and the COM port at the same time; the sketch stops with a clear error otherwise), `Flash Size: 16MB`, `Partition Scheme: 16M Flash (2MB APP/12.5MB FATFS)` or similar with no OTA. FQBN: `esp32:esp32:esp32s3:USBMode=default,CDCOnBoot=cdc,FlashSize=16M,PartitionScheme=no_ota`. With USB-OTG the upload port is the app's COM port; if the upload does not start, hold the button (GPIO0) while plugging in.

## 12. Wi-Fi password
Each device draws its own 8-character Wi-Fi password on first boot (stored in NVS, `system/wifi_pass`). It is shown in `System Config > WiFi Info` and right after turning Wi-Fi on, in two views: **text** (network name in double size, password in triple size, no scrolling; in portrait the password splits into two lines) and **QR** (alone on the screen, with the standard 4-module white margin and medium error correction, so the phone camera joins directly). Click switches views; hold exits.
