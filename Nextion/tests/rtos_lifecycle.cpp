// Built inside an exported standalone project by tests/rtos_lifecycle.py.
#include "board.hpp"
#include <v1/components.hpp>
using namespace nex::v1;
board::Serial uart;
extern "C" void USART2_IRQHandler() { uart.interrupt(); }
struct Profile : Config {
  static constexpr unsigned protocolStackWords = 768, uiStackWords = 768,
                            fifo = 1;
};
Ui ui;
Application<Profile> app(uart.link, ui);
StaticTask_t idleTask, control;
StackType_t idleStack[configMINIMAL_STACK_SIZE], workerStack[1024];
extern "C" void vApplicationGetIdleTaskMemory(StaticTask_t **task,
                                              StackType_t **stack,
                                              uint32_t *size) {
  *task = &idleTask;
  *stack = idleStack;
  *size = configMINIMAL_STACK_SIZE;
}
extern "C" void vApplicationStackOverflowHook(TaskHandle_t, char *) {
  taskDISABLE_INTERRUPTS();
  board::report("STACK\r\n");
  for (;;) {
  }
}
bool run() {
  auto start = os::now();
  vTaskDelay(configTICK_RATE_HZ / 10);
  auto elapsed = os::now() - start;
  if (elapsed < 85 || elapsed > 200)
    return false;
  for (int i = 0; i < 100; ++i) {
    if (!app.start())
      return false;
    auto since = os::now();
    while (!app.pagePrepared(0)) {
      if (os::now() - since > 3000)
        return false;
      os::pause();
    }
    if (app.navigate(1) != Error::Ok)
      return false;
    auto dp = app.readPageId();
    if (!dp || dp.value != 1 || app.currentPage() != 1)
      return false;
    if (app.stop() != Error::Ok || app.ready())
      return false;
    if (app.statistics().errors || app.statistics().timeouts)
      return false;
  }
  return true;
}
void worker(void *) {
  board::report(run() ? "PASS\r\n" : "FAIL\r\n");
  for (;;)
    vTaskSuspend(nullptr);
}
int main() {
  board::setup();
  if (uart.link.open({.baud = board::baud}) != io::SResult::Ok) return 1;
  NVIC_EnableIRQ(USART2_IRQn);
  xTaskCreateStatic(worker, "control", 1024, nullptr, 1, workerStack, &control);
  vTaskStartScheduler();
  for (;;) {
  }
}
