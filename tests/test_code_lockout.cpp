/*
 * Standalone unit test for CodeLockout.
 *
 * Compile:  g++ -std=c++17 -o test_code_lockout tests/test_code_lockout.cpp && ./test_code_lockout
 */

#include "../components/bentel_kyo/code_lockout.h"

#include <cstdio>

using esphome::bentel_kyo::CodeLockout;

static int tests_run = 0;
static int tests_passed = 0;

#define EXPECT(actual, expected)                                                                 \
  do {                                                                                           \
    tests_run++;                                                                                 \
    const unsigned long a = (actual), e = (expected);                                            \
    if (a == e) {                                                                                \
      tests_passed++;                                                                            \
    } else {                                                                                     \
      std::fprintf(stderr, "FAIL %s:%d: expected %lu, got %lu\n", __FILE__, __LINE__, e, a);     \
    }                                                                                            \
  } while (0)

int main() {
  // --- Typos are forgiven, the 5th wrong code locks for 30 s ---
  {
    CodeLockout lockout;
    EXPECT(lockout.remaining_ms(0), 0);
    for (int i = 0; i < 4; i++) {
      lockout.record_failure(1000);
      EXPECT(lockout.remaining_ms(1000), 0);
    }
    lockout.record_failure(1000);
    EXPECT(lockout.remaining_ms(1000), 30000);
    EXPECT(lockout.remaining_ms(30999), 1);
    EXPECT(lockout.remaining_ms(31000), 0);
  }

  // --- Every further wrong code doubles the lock, up to 15 minutes ---
  {
    CodeLockout lockout;
    for (int i = 0; i < 5; i++)
      lockout.record_failure(0);
    const uint32_t expected_s[] = {60, 120, 240, 480, 900, 900};
    for (uint32_t s : expected_s) {
      lockout.record_failure(0);
      EXPECT(lockout.remaining_ms(0), s * 1000);
    }
    // The count saturates instead of wrapping back to free attempts
    for (int i = 0; i < 300; i++)
      lockout.record_failure(0);
    EXPECT(lockout.failures(), 255);
    EXPECT(lockout.remaining_ms(0), 900000);
  }

  // --- A valid code starts over ---
  {
    CodeLockout lockout;
    for (int i = 0; i < 6; i++)
      lockout.record_failure(0);
    lockout.reset();
    EXPECT(lockout.failures(), 0);
    EXPECT(lockout.remaining_ms(0), 0);
    lockout.record_failure(0);
    EXPECT(lockout.remaining_ms(0), 0);
  }

  // --- A reboot neither ends a lock nor gives new free attempts ---
  {
    CodeLockout lockout;
    lockout.restore(6, 500);
    EXPECT(lockout.remaining_ms(500), 60000);
    CodeLockout before_lock;
    before_lock.restore(4, 500);
    EXPECT(before_lock.remaining_ms(500), 0);
    before_lock.record_failure(500);
    EXPECT(before_lock.remaining_ms(500), 30000);
  }

  // --- millis() wrapping around during a lock ---
  {
    CodeLockout lockout;
    lockout.restore(5, UINT32_MAX - 9999);
    EXPECT(lockout.remaining_ms(0), 20000);
    EXPECT(lockout.remaining_ms(20000), 0);
  }

  std::printf("%d/%d tests passed\n", tests_passed, tests_run);
  return tests_passed == tests_run ? 0 : 1;
}
