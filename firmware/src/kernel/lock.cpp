#include "lock.h"
SemaphoreHandle_t g_lock = nullptr;
void lockInit() {
  if (!g_lock) g_lock = xSemaphoreCreateRecursiveMutex();
}
