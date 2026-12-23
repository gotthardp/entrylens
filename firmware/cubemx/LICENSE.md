# Licences

This folder is an STM32CubeMX project: code of STMicroelectronics, Semtech and others, generated
from `firmware.ioc` with STM32CubeWL 1.7.0, X-CUBE-NFC7 2.0.0 and X-CUBE-TOF1 3.4.3. It is not under
the Mozilla Public License of the rest of the firmware. Where a file's header refers to "the LICENSE
file in the root directory of this software component", this table applies:

| Files | Copyright | Licence |
|---|---|---|
| `Core/`, `LoRaWAN/`, `STM32WLE5XX_FLASH.ld`, `cmake/`, except as below | STMicroelectronics | [SLA0048](LICENSE-SLA0048.txt): use only on STMicroelectronics devices |
| `LoRaWAN/App/`: `CayenneLpp.*`, `Commissioning.h`, `se-identity.h` | Semtech, STMicroelectronics | BSD-3-Clause for Semtech's code, SLA0048 for ST's changes |
| `Core/Src/system_stm32wlxx.c`, `startup_stm32wle5xx.s`, `Drivers/CMSIS/` | ARM Limited, STMicroelectronics | [Apache-2.0](Drivers/CMSIS/LICENSE.txt) |
| `Drivers/STM32WLxx_HAL_Driver/`, `Drivers/BSP/` | STMicroelectronics | BSD-3-Clause |
| `NFC7/`, `X-CUBE-TOF1/` | STMicroelectronics | BSD-3-Clause |
| `Utilities/` | STMicroelectronics, Semtech | BSD-3-Clause |
| `Middlewares/Third_Party/LoRaWAN/` | Semtech, STMicroelectronics | [BSD-3-Clause-Clear](Middlewares/Third_Party/LoRaWAN/LICENSE.txt) and BSD-3-Clause; `aes.*` (Brian Gladman) and `cmac.*` (Lander Casado, Philippas Tsigas): the terms in the files |
| `Middlewares/Third_Party/SubGHz_Phy/` | Semtech, STMicroelectronics | [BSD-3-Clause-Clear](Middlewares/Third_Party/SubGHz_Phy/LICENSE) and BSD-3-Clause |

The table follows the licence lists of the three ST packages. The changes between `USER CODE BEGIN`
and `END` are under the licence of their file.

## BSD-3-Clause

Copyright (c) STMicroelectronics, Semtech. All rights reserved.

Redistribution and use in source and binary forms, with or without modification, are permitted
provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions
   and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions
   and the following disclaimer in the documentation and/or other materials provided with the
   distribution.
3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse
   or promote products derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR
IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND
FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER
IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF
THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
