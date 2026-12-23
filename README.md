<p align="center">
  <img width="224" height="64" alt="ArmaX logo" src="https://github.com/user-attachments/assets/97d31f07-a397-4480-9d66-1a9fe73bda34" />
</p>

<p align="center">
  <img src="https://img.shields.io/badge/Boards-Pico%20%7C%20Pico%20W%20%7C%20Pico%202%20%7C%20Pico%202%20W-C51A4A?style=flat&logo=raspberrypi&logoColor=white" alt="Supported Boards">
  <img src="https://img.shields.io/badge/v1.26.0%20%E2%80%93%20v1.29.0-00979D?style=flat&logo=micropython&logoColor=white" alt="MicroPython">
  <img src="https://img.shields.io/badge/17-00599C?style=flat&logo=cplusplus&logoColor=white" alt="C++17">
  <img src="https://img.shields.io/badge/UI-Dear%20ImGui-4A90D9?style=flat" alt="Dear ImGui">
  <img src="https://custom-icon-badges.demolab.com/badge/10%20%7C%2011-0078D6?style=flat&logo=windows11&logoColor=white" alt="Windows 10 | 11">
</p>

## Overview

**ArmaX** is a retro `320x240` virtual display and MicroPython micro-OS for the **Raspberry Pi Pico** family, running over USB on Windows.

The entire user interface, shell, and graphics framebuffer are rendered directly on the microcontroller in MicroPython, while the Windows desktop application (built with C++, DirectX 9, and Dear ImGui) acts as the display, keyboard, and file transfer host.

## Current Features

* **Auto-Provisioning:** Automatically detects your board, lets you select your Pico model and MicroPython release, downloads and flashes the firmware in `BOOTSEL` mode, and uploads the firmware files with no external tools required.
* **Live `320x240` Framebuffer:** 1-bit monochrome rendering with an `8x8` pixel font, efficient dirty-row streaming over USB, and window scaling via `Alt+1` through `Alt+3`.
* **Built-in Shell & File Manager:** Includes command history, `Tab` auto-completion, paginated output, and full file/directory management (`ls`, `cd`, `mk`, `rm`, `mv`, `cp`, `write`, `view`).
* **Hardware Monitoring & Control:** View CPU, RAM, and disk summaries with `cpu`, `ram`, and `disk`, adjust clock frequency (`48`–`250` MHz), check uptime, and toggle the onboard LED.
* **WiFi:** Scan, connect, disconnect, and view connection info with `wifi` (Pico W / Pico 2 W only).
* **Bidirectional File Transfer:** Drag and drop files onto the window to upload them to the Pico, or download files directly from the board to your PC.
* **Python Script Execution:** Run `.py` scripts via `run` with direct access to the `display` API and keyboard input for building custom tools and mini-games.

## Quick Start

Clone the repository and build it on Windows using `make`:

```bash
git clone https://github.com/ArmanJabari/ArmaX.git
cd ArmaX
make
```

Launch the built executable and connect your **Raspberry Pi Pico** board via USB. ArmaX will automatically detect, provision, and connect to the board. Once the console prompt appears, type `help` to explore all available commands and features.
