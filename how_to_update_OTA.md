# How to Update Firmware Over the Air (OTA)

Both boards can be updated without a USB cable:

| Board | Repo | How the update gets there |
|---|---|---|
| **CrowPanel** (indoor e-paper, ESP32-S3) | `cistern-water-level-monitor-eink-display` | Straight from your computer over Wi-Fi, to the CrowPanel at `192.168.194.113`. |
| **Outdoor sensor node** (ESP32) | `cistern-water-level-monitor` | Your computer uploads it to the CrowPanel, which stores it on the microSD. On the node's next report, the CrowPanel sends it to the node over ESP-NOW. |

The outdoor node never joins Wi-Fi. Its update travels over the same ESP-NOW radio link as its readings. That's why it works even though the router puts the two boards on different subnets (192.168.194.x and 192.168.251.x) and blocks traffic between them.

---

## Before You Start (One-Time Setup)

1.  **Password.** OTA uses the admin password, `ADMIN_PASS` in the CrowPanel repo's `include/secrets.h`. Export it in the terminal you'll upload from:

    ```sh
    export CISTERN_ADMIN_PASS='the ADMIN_PASS value'
    ```

    Add that line to `~/.zshrc` if you don't want to repeat it. If you change `ADMIN_PASS`, flash the CrowPanel once more (by USB, or by OTA with the old password still exported) so the new one takes effect.

2.  **Network.** Your computer has to reach the CrowPanel. Check by opening the admin page: `http://192.168.194.113:8080/`. `http://cistern.local:8080/` only works when your computer is on the same subnet as the CrowPanel. If the router ever gives the CrowPanel a new IP, update `upload_port` / `upload_command` in both repos' `platformio.ini`; a DHCP reservation on the router prevents that. Log in as `admin` with the same password.

3.  **First flash by USB.** OTA only works once a board runs firmware that includes it. Both boards have it as of December 2026. If a board is ever re-flashed with older code, flash it by USB first.

4.  **microSD card in the CrowPanel.** Node updates are stored on it. CrowPanel updates don't need it.

---

## Update the CrowPanel

### Option A: From PlatformIO (Recommended)

In the `cistern-water-level-monitor-eink-display` repo:

```sh
export CISTERN_ADMIN_PASS='...'
pio run -e ota -t upload
```

*   This builds the firmware and sends it to the CrowPanel's IP through HomeSpan's OTA server.
*   The progress bar should end with `Result: OK` and `Success`.
*   The CrowPanel restarts by itself. About 20 seconds later the e-paper redraws and the admin page is back.

### Option B: From the Admin Page

1.  Build the firmware: `pio run -e esp32-s3-devkitc-1`. The file is `.pio/build/esp32-s3-devkitc-1/firmware.bin`.
2.  Open the admin page. Under **CrowPanel firmware**, choose that file and click **Update CrowPanel**.
3.  The page reports "Updated. The CrowPanel is restarting" and refreshes after 15 seconds.

The page checks that the file is an ESP32-S3 image before flashing, so it refuses the outdoor node's firmware.

### Check It Worked

*   On the admin page, the **CrowPanel** card shows a new **Firmware** id (the first 8 characters of the image's md5) and an uptime of a few seconds.
*   Settings, the microSD history and the Apple Home pairing all survive an update.

---

## Update the Outdoor Sensor Node

### 1. Queue the Update

In the `cistern-water-level-monitor` repo:

```sh
export CISTERN_ADMIN_PASS='...'
pio run -e ota -t upload
```

This builds the node firmware and uploads it to the CrowPanel, which saves it as `/node.bin` on the microSD. It should end with `-> queued on CrowPanel`. Nothing changes on the node yet.

To do it from the admin page instead:

1.  Build with `pio run -e esp32dev`.
2.  Under **Outdoor node firmware**, choose `.pio/build/esp32dev/firmware.bin` and click **Queue update**.

The page refuses anything that isn't a plain ESP32 image.

### 2. Let the Node Pick It Up

The node collects the update on its next report. Either:

*   **wait for the next scheduled report** (every 15 minutes by default), or
*   **press BOOT** on the node to make it report now. Its OLED then shows `Updating` and a percentage.

During the update:

1.  The CrowPanel's reply to the report says an update is waiting, and gives its size and md5.
2.  The node pulls the image in 240-byte chunks over ESP-NOW. About 800 KB takes **35–40 seconds**.
3.  The node checks the md5, restarts into the new firmware and sends a fresh report.

### 3. Check It Worked

On the admin page, under **Outdoor node**:

*   **Firmware** shows the new id.
*   **Update** reads `updated to <id>`.

The node's settings (sensor gap, report interval) are kept in its flash and survive the update.

### Cancel a Queued Update

Click **Cancel pending** under **Outdoor node firmware**. The node then just reports as usual.

---

## If Something Goes Wrong

| Symptom | What to do |
|---|---|
| `curl: (7) Failed to connect` / `No response from the ESP` | The CrowPanel's IP has changed. Find the new one (router client list, or the CrowPanel's serial log at boot) and update `upload_port` / `upload_command` in `platformio.ini`. If it was just a hiccup, run the command again. |
| `curl: (22) ... 401` | The exported password doesn't match the CrowPanel's `ADMIN_PASS`. |
| CrowPanel upload sits at 0% | espota has the CrowPanel connect back to your computer. Allow the incoming connection if macOS asks, then run it again. |
| Node **Update** shows `fail:timeout@<offset>` | The node lost the CrowPanel partway through, often because of a weak signal at the cistern. The CrowPanel offers the update again on the next report. |
| Node **Update** shows `fail:md5` | The image arrived corrupted. It wasn't installed, and the node keeps running its old firmware. Queue the update again. |
| `... gave up` after 3 tries | The CrowPanel stops offering a failing update so it can't drain the node's battery. Fix the cause, then queue the update again. |
| The node doesn't come back after an update | The new firmware itself is faulty. Bring the node indoors and flash a known-good build by USB: `pio run -e esp32dev -t upload`. |
| The CrowPanel doesn't come back after an update | Flash it by USB: `pio run -e esp32-s3-devkitc-1 -t upload`. |

**Battery note:** a node update keeps the radio on for about 40 seconds. That's fine on charged cells, but avoid updating when the battery reads under about 20%.

---

## Flashing by USB (Fallback)

| Board | Command (run in its repo) |
|---|---|
| CrowPanel | `pio run -e esp32-s3-devkitc-1 -t upload` |
| Outdoor node | `pio run -e esp32dev -t upload` |

*   If PlatformIO picks the wrong port, add `--upload-port`, for example `/dev/cu.usbserial-0001` for the node. Your monitor's USB hub shows up as a serial port too.
*   Before plugging the outdoor node into a computer, turn its battery side off: unplug the TP4056's USB-C, then disconnect OUT+ or take both cells out. Never power it from the battery and USB at the same time.
