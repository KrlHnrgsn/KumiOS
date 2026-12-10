#pragma once
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

// Globale, rekursive Sperre: UI-Task und Web-Task greifen auf dieselben Daten zu.
extern SemaphoreHandle_t g_lock;
void lockInit();

struct SysLock {
  SysLock() { xSemaphoreTakeRecursive(g_lock, portMAX_DELAY); }
  ~SysLock() { xSemaphoreGiveRecursive(g_lock); }
};
