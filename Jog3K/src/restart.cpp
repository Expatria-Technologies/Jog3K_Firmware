#include <Arduino.h>
#include <hardware/structs/watchdog.h>
#include <hardware/watchdog.h>

#include "restart.h"

// A crash is noted in two watchdog scratch registers, which keep their value through a watchdog
// restart but not through a loss of power. The SDK itself uses numbers 4 to 7.
static const uint32_t CRASH_MARK = 0x4A334B00;  // the low byte is the core number
static io_rw_32 &crash_mark = watchdog_hw->scratch[0];
static io_rw_32 &crash_address = watchdog_hw->scratch[1];

extern "C" void __attribute__((used, noreturn)) onHardFault(const uint32_t *frame) {
  crash_mark = CRASH_MARK | get_core_num();
  crash_address = frame[6];  // the program counter, stacked on entry
  watchdog_reboot(0, 0, 0);
  while (true)
    ;
}

// Replaces the SDK's handler, which stops the core for good. Passes on the stack that was in use.
extern "C" void __attribute__((naked)) isr_hardfault() {
  asm volatile(
    ".syntax unified\n"
    "movs r0, #4\n"
    "mov r1, lr\n"
    "tst r0, r1\n"
    "beq 1f\n"
    "mrs r0, psp\n"
    "b 2f\n"
    "1: mrs r0, msp\n"
    "2: ldr r1, =onHardFault\n"
    "bx r1\n"
    ".ltorg\n");
}

void restartReason(char *text, size_t size) {
  const uint32_t mark = crash_mark;
  crash_mark = 0;
  if ((mark & ~0xFFu) == CRASH_MARK) {
    snprintf(text, size, "Crash %u: %08lx", (unsigned)(mark & 0xFF), (unsigned long)crash_address);
    return;
  }

  const char *reason = "unknown";
  switch (rp2040.getResetReason()) {
    case RP2040::PWRON_RESET: reason = "power on"; break;
    case RP2040::RUN_PIN_RESET: reason = "reset pin"; break;
    case RP2040::WDT_RESET: reason = "hang"; break;
    case RP2040::SOFT_RESET:
    case RP2040::DEBUG_RESET: reason = "software"; break;
    default: break;
  }
  snprintf(text, size, "Start: %s", reason);
}
