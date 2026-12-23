# Additional permission for the ESP32 companion firmware

Copyright (C) 2026 T. Corven

The Burned ESP32 companion firmware (everything in this `esp32_companion/`
directory) is licensed under the GNU General Public License, version 3 or (at your
option) any later version (see `../LICENSE`), with the following additional permission.
It applies **only** to the files in `esp32_companion/`, not to the Flipper app.

---

**Additional permission under GNU GPL version 3 section 7**

If you modify this Program, or any covered work, by linking or combining it with the
Espressif ESP-IDF framework and the Arduino-ESP32 core, including the precompiled binary
libraries that Espressif distributes with them (for example the Wi-Fi, Bluetooth, PHY,
coexistence and ROM libraries), or a modified version of those libraries, containing parts
covered by the terms of Espressif's licenses for those libraries, the licensors of this
Program grant you additional permission to convey the resulting work. Corresponding Source
for a non-source form of such a combination shall include the source code for the parts of
those libraries for which Espressif publishes source code, as well as that of the covered
work, but need not include source code for the libraries that Espressif distributes only
in binary form.

---

Why this exists: ESP32 Wi-Fi and Bluetooth drivers are only available from Espressif as
compiled libraries. Without this permission, anyone sharing a compiled `.bin` of this
firmware could not fully meet GPL-3.0's requirement to provide source for the whole
program. The wording follows the Free Software Foundation's recommended template for
linking exceptions (GPL FAQ, "GPLIncompatibleLibs").

As GPL-3.0 section 7 allows, anyone who redistributes this firmware may remove this
additional permission from their copy.
