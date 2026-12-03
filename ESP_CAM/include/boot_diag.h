#pragma once

/** Сохранить esp_reset_reason() один раз при старте (до app_main продолжает работу). */
void bootDiagInit();

/** Текстовая метка причины сброса на старте этой загрузки. */
const char *bootDiagResetReasonText();