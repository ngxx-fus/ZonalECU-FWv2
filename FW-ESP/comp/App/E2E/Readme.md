# About

AUTOSAR E2E Communication Protection (`AUTOSAR_PRS_E2EProtocol.pdf`, FO R20-11), used to protect SOME/IP events and
fields between the CCU and the ZECU. Theory: `document/E2E_Theory_Summary.md`.

| Folder | Content | Spec |
| :--- | :--- | :--- |
| `E2E_Types.h` | Function return codes, profile-independent check status, state machine status | 6.15.3, 7.1 |
| `Crc/` | `E2E_Crc32P4()`: CRC-32 with polynomial 0xF4ACFB13 used by Profile 4 | [PRS_E2E_00329] p.81 |
| `P04/` | Profile 4: 12 byte header, `E2E_P04Protect()`, `E2E_P04Check()`, status mapping | 6.5, p.79-96 |
| `SM/` | E2E state machine: `E2E_SMCheckInit()`, `E2E_SMCheck()` (classic, `TransitToInvalidExtended` = 0) | 6.15, p.276-288 |
| `test/` | Host test with the spec examples. Not built into the firmware. Run `FW-Common/scripts/e2e_host_test.sh` | Tables 6.37, 6.38 |

Scope: Profile 4 and the state machine only. Profile 4m (methods), the other profiles, `E2E_P04Forward()` and the
extended state machine are not implemented (see the project roadmap).

The module has no dependency on SOME-IP or on the driver: the caller passes the bytes, the length and the state. The
SOME/IP stack calls `E2E_P04Protect()` after the SOME/IP header is complete and `E2E_P04Check()` before the payload is
deserialized.
