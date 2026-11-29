# Embedded Lab

A personal engineering laboratory for embedded systems, IoT, electronics, firmware development, and robotics.

This repository contains my experiments, prototypes, projects, reusable libraries, hardware designs, and documentation related to embedded development.

## Areas of Exploration

- **Embedded Systems** – Microcontroller programming and firmware development.
- **Internet of Things (IoT)** – Connected devices, sensors, automation, and communication protocols.
- **Electronics** – Circuit design, hardware prototyping, and PCB development.
- **Robotics** – Motor control, sensors, automation, and autonomous systems.
- **Networking** – Wi-Fi, Bluetooth, MQTT, and device communication.
- **Drone Technology** – Flight systems, sensors, and hardware integration.

## Hardware Platforms

| Platform | Description |
|---|---|
| ESP32 | Wi-Fi and Bluetooth-enabled microcontroller |
| ESP8266 | Wi-Fi-enabled microcontroller |
| Arduino | Microcontroller prototyping |
| Raspberry Pi | Single-board computer and IoT gateway |
| STM32 | ARM-based microcontroller development |

## Technology Stack

| Category | Technologies |
|---|---|
| Programming Languages | C, C++, Python |
| Firmware Frameworks | ESP-IDF, Arduino Framework |
| Development Tools | PlatformIO, VS Code |
| Communication Protocols | MQTT, HTTP, WebSocket, BLE |
| Hardware Design | KiCad |
| Simulation | Wokwi, Renode |
| Version Control | Git |

## Repository Structure

```text
embedded-lab/
├── projects/
│   ├── esp32/
│   ├── esp8266/
│   ├── arduino/
│   ├── raspberry-pi/
│   └── robotics/
│
├── libraries/
│   ├── sensor-drivers/
│   ├── mqtt-client/
│   └── utilities/
│
├── hardware/
│   ├── schematics/
│   ├── pcb/
│   ├── 3d-models/
│   └── datasheets/
│
├── documentation/
│   ├── networking/
│   ├── protocols/
│   └── tutorials/
│
├── tools/
│   ├── flashing/
│   ├── debugging/
│   └── scripts/
│
└── experiments/
    ├── sensors/
    ├── wireless/
    └── protocols/
```

## Project Documentation

Each project should have its own `README.md` containing:

- Project overview and objectives
- Hardware requirements
- Software requirements
- Wiring diagrams and pin configurations
- Installation and setup instructions
- Build and deployment instructions
- Testing results and observations

## Getting Started

Clone the repository:

```bash
git clone https://github.com/YOUR_USERNAME/embedded-lab.git
```

Navigate into the repository:

```bash
cd embedded-lab
```

Explore the `projects/` directory to find individual projects and their setup instructions.

## Development Guidelines

- Keep each project independently organized.
- Document hardware connections and pin configurations.
- Include schematics and wiring diagrams when applicable.
- Keep reusable code inside `libraries/`.
- Store experimental and proof-of-concept code inside `experiments/`.
- Exclude build artifacts, temporary files, and generated binaries from version control.
- Document dependencies and build instructions for reproducibility.

## Project Status

Projects may be in different development stages:

- **Planning** – Project concept and requirements.
- **In Progress** – Active development.
- **Completed** – Implementation and testing finished.
- **Experimental** – Research and proof of concept.

## License

Unless otherwise specified, projects in this repository are distributed under the license defined in the root `LICENSE` file.

Individual projects may have their own licensing requirements.

---

**Embedded Lab**  
*Building, experimenting, and learning through embedded systems engineering.*