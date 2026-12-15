# Project-local Arduino BLE patch

Copied from the installed Arduino-ESP32 `3.3.11-cn/libraries/BLE` (library version 3.3.11). LICENSE and NOTICE are preserved. The original installed package is unchanged.

Original `src/BLEClient.cpp` SHA-256:
`D35D20B0822E41241CFE290A4CAA70807DCFECC9662AF99CC1FD4A0BE603BDE6`.

The active screen-board sdkconfig selects NimBLE. Its connect(address,type,timeoutMs) implementation did not use timeoutMs: both ble_gap_connect and the completion wait used m_connectTimeout, initialized to 30000. Thus connectTimeout(device,5000) did not impose the caller's intended 5-second attempt timeout.

The local patch assigns the supplied timeout to m_connectTimeout, rejecting zero and values that would overflow its signed range plus the existing 1000-ms completion grace. No other BLE behavior is intentionally changed. The completion grace means the worker can still wait approximately 6 seconds for a 5-second attempt; scan and service discovery are additional phases.

This is a candidate dependency fix. It needs explicit library selection during Arduino compilation and hardware verification. Source inspection alone does not prove that the observed 39-second reconnection delay was entirely caused by this defect.
