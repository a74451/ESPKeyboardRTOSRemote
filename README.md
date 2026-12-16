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
2.  **Delayed Inactivity Reboot (`pendingRebootTime`)**:
    Switching RF stacks dynamically can lead to memory allocation issues. The system mitigates this by scheduling a physical reboot after **4 seconds of user inactivity**. Actively navigating the menu resets this timer by 4 seconds, allowing users to adjust multiple parameters before the reboot executes.
3.  **GPIO 0 Boot Bypass**:
    Since the only button resides on GPIO 0, holding it down while inserting the USB cable forces the chip into ROM bootloader mode, blocking normal execution. Therefore, the factory recovery option is handled directly from the security interface rather than during early boot.

---

## 6. Physical Holding Interaction Logic (Real-Time Tuning)
To streamline navigation with a single physical button, the system implements a **Hold-to-Cycle / Hold-to-Increment** pattern via three custom helpers declared in `Display.h`:

*   `handleHoldToggle()`: Manages binary states (ON/OFF) with immediate color-coded visual feedback (Green for Active, Red for Disabled).
*   `handleHoldCycle()`: Cycles through closed lists of options (such as Screen Rotation or Remote Link Modes) every 700ms during button retention.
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
*   **`RadioManager.h`**: Controls exclusive transitions between wireless stacks (Wi-Fi AP, BLE, and ESP-NOW).
*   **`WebServerHandler.h`**: Hosts the Captive Portal, serves API routes, and handles live background configuration updates.
*   **`BleHandler.h`**: Manages the Bluetooth GATT service and parses incoming remote control packets.
*   **`MassStorage.h`**: Implements the USB Mass Storage Class (MSC) mode, exposing the MicroSD card directly to a computer as a removable storage device.
*   **`WebHTML.h` / `WebCSS.h` / `WebJS.h`**: Embedded frontend assets served to client browsers for device administration.
*   **`profiles/`**: Pre-configured macro suites (e.g., `sysadmin.json`, `gaming.json`, `demo.json`) read from storage.

---

## 10. Clipboard Bridge v2 (ESP-NOW, paired and encrypted)
Two ESPKeys (one per PC) keep both clipboards in sync, in both directions. Each PC runs `agent/agent.py`, which talks to its ESP over USB serial.

*   **Enter the mode**: `System Config > Clipboard > Activate Bridge` (hold 3 s). The device reboots into the bridge screen.
*   **Pair once**: on BOTH devices, hold the button: the options cycle (BACK, PAIR, EXIT) while held; release on PAIR (within 30 s of each other). They exchange X25519 public keys by broadcast and each derives the same pair key, which never travels over the air. Both screens show the same 4-digit code: check that it matches. The pair is stored in NVS (namespace `clip`). Releasing on EXIT leaves the mode; a quick tap lands on BACK and does nothing.
*   **Transport**: unicast to the paired MAC, encrypted by ESP-NOW with the derived LMK. Messages up to 16 KB go in 240-byte parts; the receiver ACKs a complete message; without an ACK in 1.2 s the whole message is resent (up to 3 times). Duplicates are ignored (and ACKed again). The radio callback only copies frames into a queue; everything else runs in the mode's loop.
*   **Air frame**: `[0xC1][0xB0][version=2][type][id lo][id hi][part][total][data]`, type 1 = data, 2 = ACK, 3 = pairing (data = 32-byte public key), 4 = remote-link macro.
*   **Serial protocol (agent <-> ESP)**, one line per message, clipboard text in base64 so newlines and accents survive:
    *   agent -> ESP: `PING` | `SEND <base64>` (any other line is sent as plain text, handy for Serial Monitor tests)
    *   ESP -> agent: `PONG v2 paired=<0|1> code=<nnnn>` | `RECV <id> <base64>` | `SENT <id> OK|FAIL` | `ERR <reason>` | `INFO <text>`
*   **Agent**: finds the ESP by the Espressif USB VID (or takes the port as an argument), reconnects by itself if the ESP reboots or the cable is pulled, never sends back what it just received, and skips texts over 16 KB.

## 11. Remote Link v2 (CONTROLLER -> RECEIVER)
One ESPKey (CONTROLLER, in your hand) runs its menu macros on the PC where the other ESPKey (RECEIVER) is plugged in.

*   **Choose the role**: `System Config > Link`, hold: the options cycle (OFF, CONTROLLER, RECEIVER); release on the one you want. The device restarts in that role (Wi-Fi and BLE turn off; the link uses the radio alone). The CONTROLLER shows a "LINK: CONTROLLER" screen at boot saying whether it is paired.
*   **Pair once**: on the CONTROLLER, hold the first menu item `LINK: PAIR NOW!` (after pairing it reads `LINK #code (re-pair)`); on the RECEIVER, hold the button and release on PAIR. Do both within 30 s. Both screens show the same 4-digit code. It is the same pairing engine (and the same stored pair) as the Clipboard Bridge, so pairing either one pairs the other.
*   **Use**: on the CONTROLLER, hold a macro: the screen shows "Waiting receiver..." and then **DELIVERED** (the receiver confirmed and is running it) or **NO REPLY** (receiver off, locked by PIN, or not paired). The footer shows `LNK #code` when paired.
*   **Security**: only the paired device is accepted, the traffic is encrypted with the pair key, and a RECEIVER locked by PIN ignores everything. Macros up to 16 KB.
*   **RECEIVER screen**: pair status, macros run and the last step. Hold for options: BACK, PAIR, EXIT LINK.

## 12. Wi-Fi password
Each device draws its own 8-character Wi-Fi password on first boot (stored in NVS, `system/wifi_pass`). It is shown with a QR code (phone camera joins directly) in `System Config > WiFi Info` and right after turning Wi-Fi on.
