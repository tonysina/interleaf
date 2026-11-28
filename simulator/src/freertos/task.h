#pragma once
#include <cstdint>
#include <cstring>

#include "FreeRTOS.h"
#include "esp_heap_caps.h"

// Thread-local pointer so ulTaskNotifyTake can find the current task's handle.
inline thread_local SimTaskHandle *tl_currentTaskHandle = nullptr;

inline SimTaskHandle *simMainTaskHandle() {
  static SimTaskHandle mainTask;
  static std::once_flag initFlag;
  std::call_once(initFlag, [] {
    mainTask.name = "main";
    mainTask.id = std::this_thread::get_id();
  });
  return &mainTask;
}

inline TaskHandle_t xTaskGetCurrentTaskHandle() {
  return tl_currentTaskHandle ? tl_currentTaskHandle : simMainTaskHandle();
}

// Create a real OS thread. The FreeRTOS task function signature is
// void(*)(void*). On the device a dynamic task's stack (stackDepth bytes in ESP-IDF)
// comes from the heap, so it is charged to the device pool until vTaskDelete.
inline BaseType_t simTaskCreate(void (*fn)(void *), const char *name,
                                uint32_t stackDepth, void *param,
                                TaskHandle_t *handle, bool chargeStack) {
  void *stack = chargeStack ? heap_caps_malloc(stackDepth, MALLOC_CAP_INTERNAL)
                            : nullptr;
  if (chargeStack && !stack)
    return 0; // errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY, like the device
  auto *h = new SimTaskHandle();
  h->stackReservation = stack;
  h->name = name ? name : "sim-task";
  h->stackUsage->budget = stackDepth;
  simStackCheckTaskBudget(h->name, stackDepth);
  h->thread =
      std::thread([fn, param, h, usage = h->stackUsage, taskName = h->name]() {
        tl_currentTaskHandle = h;
        h->id = std::this_thread::get_id();
        volatile char stackAnchor;
        simStackBegin(usage.get(), taskName,
                      reinterpret_cast<uintptr_t>(&stackAnchor));
        fn(param);
        simStackEnd();
      });
  if (handle)
    *handle = h;
  return 1; // pdPASS
}

inline BaseType_t xTaskCreate(void (*fn)(void *), const char *name,
                              uint32_t stackDepth, void *param,
                              BaseType_t /*priority*/, TaskHandle_t *handle) {
  return simTaskCreate(fn, name, stackDepth, param, handle, true);
}

// The host simulator has no FreeRTOS stack allocator. Keep the static-task
// API compatible while delegating thread creation to the normal simulator
// task path; the provided storage is only meaningful on firmware.
inline TaskHandle_t xTaskCreateStatic(void (*fn)(void *), const char *name,
                                      uint32_t stackDepth, void *param,
                                      BaseType_t priority,
                                      StackType_t * /*stack*/,
                                      StaticTask_t * /*taskStorage*/) {
  (void)priority; // the caller's static storage is already counted where it lives
  TaskHandle_t handle = nullptr;
  return simTaskCreate(fn, name, stackDepth, param, &handle, false) == pdPASS
             ? handle
             : nullptr;
}

// Core pinning has no meaning on the host; delegate to xTaskCreate and
// ignore the core ID.
inline BaseType_t xTaskCreatePinnedToCore(void (*fn)(void *), const char *name,
                                          uint32_t stackDepth, void *param,
                                          BaseType_t priority,
                                          TaskHandle_t *handle,
                                          BaseType_t /*coreId*/) {
  return xTaskCreate(fn, name, stackDepth, param, priority, handle);
}

// Block until notified (simulates ulTaskNotifyTake with clear-on-exit).
inline uint32_t ulTaskNotifyTake(int /*clearOnExit*/,
                                 uint32_t /*ticksToWait*/) {
  auto *h = xTaskGetCurrentTaskHandle();
  std::unique_lock<std::mutex> lk(h->mtx);
  h->cv.wait(lk, [h] { return h->notifyCount > 0; });
  h->notifyCount--;
  return 1;
}

// Wake a task by incrementing its notification counter and signalling its
// condvar.
inline void xTaskNotify(TaskHandle_t handle, uint32_t /*value*/,
                        int /*action*/) {
  if (!handle)
    return;
  {
    std::lock_guard<std::mutex> lk(handle->mtx);
    handle->notifyCount++;
  }
  handle->cv.notify_one();
}

inline const char *pcTaskGetName(TaskHandle_t h) {
  if (!h)
    h = xTaskGetCurrentTaskHandle();
  return h ? h->name : "main";
}
inline void vTaskDelete(TaskHandle_t h) {
  if (!h && tl_currentTaskHandle) { // self-delete: the device frees the stack
    heap_caps_free(tl_currentTaskHandle->stackReservation);
    tl_currentTaskHandle->stackReservation = nullptr;
  }
  if (h) {
    heap_caps_free(h->stackReservation);
    if (h->thread.joinable())
      h->thread.detach();
    delete h;
  }
}
// Zero means unavailable when stack instrumentation is disabled or for main.
// Instrumented values are sampled host headroom, not device measurements.
inline unsigned int uxTaskGetStackHighWaterMark(TaskHandle_t h) {
  if (!h || h == tl_currentTaskHandle)
    return simStackCurrentMinimumFree();
  return simStackMinimumFree(h->stackUsage.get());
}
inline void vTaskList(char *) {}
inline void vTaskDelay(int) {}
