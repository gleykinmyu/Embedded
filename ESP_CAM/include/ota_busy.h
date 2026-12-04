#pragma once

/** Maintenance owns the bus from successful stop through flash or reboot. */
bool otaIsBusy();
bool maintenanceBegin();
void maintenanceEnd();

/** Callback acquires maintenance under DeviceLock and transmits all tracked stops. */
void otaBindHalt(bool (*fn)(void *ctx), void *ctx);
