# Third-party notices

Burned is licensed GPL-3.0-or-later (see `LICENSE`). The ESP32 firmware has an extra
permission for Espressif's binary libraries (`esp32_companion/LICENSE-EXCEPTION.md`). The
original license and NOTICE files of the third-party data are in `third_party/`.

Burned's source code was written for this project. It contains no source code copied
from other projects. It does use the third-party **data**, **libraries** and **interfaces**
listed below.

## Data included in this project

### eye-spy (Apache License 2.0)
The Flock Safety / ALPR MAC prefixes (OUIs) and the BLE/SSID indicators in the ALPR section
of `flipper_app/files/signatures_default.txt` come from eye-spy.
License: `third_party/eye-spy/LICENSE` (Apache-2.0). Its NOTICE file (`third_party/eye-spy/NOTICE`) is reproduced below,
as that license and the NOTICE require:

```
eye-spy
Copyright 2024 SimeonOnSecurity (https://github.com/simeononsecurity)

This product is licensed under the Apache License, Version 2.0.
You may obtain a copy of the License at:

    http://www.apache.org/licenses/LICENSE-2.0

Attribution requirement: Any redistribution, derivative work, or product
that incorporates code from this project must retain this NOTICE file and
include clear attribution to the original author:

    SimeonOnSecurity — https://github.com/simeononsecurity/eye-spy
```

### IEEE Registration Authority: OUI (MA-L) public listing
The vendor MAC prefixes in `signatures_default.txt` and `docs/oui_extract.json` were taken from
the IEEE's public OUI registry (https://standards-oui.ieee.org/). This copy came via the
flock-you project (MIT License, Copyright (c) 2026 colonelpanichacks; `third_party/flock-you/LICENSE`),
which redistributes that listing.

### Bluetooth SIG Assigned Numbers
The BLE company identifiers (e.g. 0x01AB, 0x058E, 0x0D53, 0x03C2) and 16-bit service UUIDs
(e.g. 0xFD5F, 0xFFFA) are public assignments by the Bluetooth SIG. The research that pointed
to them for smart glasses is credited in README.md.

## Libraries the builds link against (not included in this repository)

| Component | Used by | License |
|---|---|---|
| Momentum firmware SDK / Flipper Zero API | `flipper_app` (.fap) | GPL-3.0 |
| Arduino-ESP32 core | `esp32_companion` binaries | LGPL-2.1 |
| Arduino-ESP32 BLE library | `esp32_companion` binaries | Apache-2.0 |
| ESP-IDF (incl. Wi-Fi/BT driver libraries) | `esp32_companion` binaries | Apache-2.0 (plus Espressif's binary-library terms) |

Espressif's Wi-Fi/Bluetooth/PHY drivers are binary-only. The additional permission in
`esp32_companion/LICENSE-EXCEPTION.md` lets the GPL-licensed firmware be shared in compiled
form together with them.

If you distribute the compiled ESP32 `.bin` files: they statically link the LGPL-2.1
Arduino core. Shipping this project's full source plus the build commands in
`esp32_companion/README.md` lets anyone rebuild and relink against a modified core, which is
what LGPL-2.1 §6 asks for.

## Interoperability (no code used)

* **ESP32 Marauder** (MIT License, Copyright (c) 2020 Just Call Me Koko). Burned sends
  Marauder's documented CLI commands and parses its text output. It contains no Marauder code.
* **ASTM F3411 / OpenDroneID** (opendroneid-core-c is Apache-2.0). The Remote ID decoder was
  written from the message layout; no OpenDroneID code was copied.
* **DetecX / SØPHIA**: design inspiration only.
