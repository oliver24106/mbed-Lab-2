#include "mbed.h"
using namespace std::chrono_literals;

/*
MAIN TASK 2 - Secure Access Controller (4-digit passcode using 6 buttons)

Requirements:
(i)   4-digit code entered using six tactile switches (digits 0..5)
(ii)  3 consecutive wrong codes -> WARNING (slow blink 30s), block new entries
(iii) 4th wrong code immediately after warning -> LOCKDOWN (1 minute):
      one LED steady ON, another LED blinks intermittently
(iv)  During LOCKDOWN only ADMIN code is accepted; all other inputs ignored
(v)   After admin override, reset to normal. Increment event log counter each lockdown
*/

// 1) ----- HARDWARE SETUP (buttons + LEDs + UART) ------

// UART to PC serial terminal
UnbufferedSerial uartUsb(USBTX, USBRX, 115200);

// Six buttons representing digits 0..5
DigitalIn btn0(D2, PullDown);
DigitalIn btn1(D3, PullDown);
DigitalIn btn2(D4, PullDown);
DigitalIn btn3(D5, PullDown);
DigitalIn btn4(D6, PullDown);
DigitalIn btn5(D7, PullDown);

// On-board LEDs
DigitalOut LED_OK(LED1);     // optional: flash when user code correct
DigitalOut LED_WARN(LED2);   // warning slow blink
DigitalOut LED_LOCK(LED3);   // lockdown steady ON

// 2) ------ CONFIG (codes + timing) ------

// 4-digit codes (digits must be 0..5)
const int USER_CODE[4]  = {1, 2, 3, 4};
const int ADMIN_CODE[4] = {5, 5, 0, 1};

// Debounce + mode timings
constexpr auto DEBOUNCE_TIME = 120ms;

constexpr auto WARNING_DURATION  = 30s;
constexpr auto LOCKDOWN_DURATION = 60s;

// Blink rates
constexpr auto WARNING_BLINK_RATE  = 500ms;  // slow blink
constexpr auto LOCKDOWN_BLINK_RATE = 250ms;  // intermittent blink


// 3) ------ STATE VARIABLES (tracks behaviour across time) ------

enum class Mode { NORMAL, WARNING, LOCKDOWN };
Mode mode = Mode::NORMAL;

// Stores the current 4-digit entry
int entry[4] = {-1, -1, -1, -1};
int entry_len = 0;

// Wrong attempt tracking
int wrong_streak = 0;
bool warning_just_finished = false;

// Event log counter increments per lockdown
int lockdown_events = 0;


// 4) ------ SMALL HELPER FUNCTIONS ------

static void all_leds_off() {
    LED_OK = 0;
    LED_WARN = 0;
    LED_LOCK = 0;
}

static void clear_entry() {
    for (int i = 0; i < 4; i++) entry[i] = -1;
    entry_len = 0;
}

// Compare two 4-digit arrays
static bool matches_code(const int a[4], const int b[4]) {
    for (int i = 0; i < 4; i++) {
        if (a[i] != b[i]) return false;
    }
    return true;
}

// Display lockdown_events on LEDs as binary (0..7)
// LED_OK=bit0, LED_WARN=bit1, LED_LOCK=bit2
static void show_event_counter(int count) {
    int v = count & 0x7;
    LED_OK   = (v >> 0) & 1;
    LED_WARN = (v >> 1) & 1;
    LED_LOCK = (v >> 2) & 1;
}

// Flash LED_OK when correct code entered
static void flash_ok() {
    LED_OK = 1;
    ThisThread::sleep_for(150ms);
    LED_OK = 0;
}

// Print current entry to PC
static void print_entry() {
    printf("Current entry: ");
    for (int i = 0; i < entry_len; i++) {
        printf("%d ", entry[i]);
    }
    printf("\r\n");
}

// Read ONE new digit press (0..5)
// Returns -1 if no new press.
static int read_digit_press() {
    static bool was_down[6] = {false,false,false,false,false,false};

    DigitalIn* buttons[6] = { &btn0,&btn1,&btn2,&btn3,&btn4,&btn5 };

    for (int i = 0; i < 6; i++) {
        bool down = buttons[i]->read();

        // rising edge: not down before, down now => new press
        if (down && !was_down[i]) {
            was_down[i] = true;
            ThisThread::sleep_for(DEBOUNCE_TIME);
            return i; // digit
        }

        // release tracking
        if (!down) was_down[i] = false;
    }

    return -1;
}


// 5) ------ REQUIREMENT: WARNING MODE (30s slow blink, block new entries) ------

static void warning_mode_30s() {
    mode = Mode::WARNING;
    clear_entry();
    LED_LOCK = 0;

    printf("\r\nWARNING MODE ACTIVE\r\n");
    printf("3 consecutive wrong codes entered\r\n");
    printf("System blocked for 30 seconds\r\n");

    Timer t;
    t.start();

    while (t.elapsed_time() < WARNING_DURATION) {
        LED_WARN = !LED_WARN;
        ThisThread::sleep_for(WARNING_BLINK_RATE);
    }

    LED_WARN = 0;
    mode = Mode::NORMAL;

    warning_just_finished = true;

    printf("WARNING MODE FINISHED\r\n");
    printf("Next wrong code will trigger LOCKDOWN\r\n\r\n");
}


// 6) ------ REQUIREMENT: LOCKDOWN MODE (1 min display + admin override) ------

// Collect digits during lockdown and check for admin code ONLY
static bool admin_override_entered() {
    int d = read_digit_press();

    if (d >= 0) {
        entry[entry_len++] = d;

        printf("Admin digit entered: %d\r\n", d);
        print_entry();

        if (entry_len >= 4) {
            bool ok = matches_code(entry, ADMIN_CODE);

            if (ok) {
                printf("ADMIN CODE CORRECT\r\n");
            } else {
                printf("ADMIN CODE WRONG\r\n");
            }

            clear_entry();
            return ok;
        }
    }

    return false;
}

static void lockdown_mode_1min() {
    mode = Mode::LOCKDOWN;
    clear_entry();

    // increment event log counter and display it
    lockdown_events++;
    printf("\r\nLOCKDOWN MODE ACTIVE\r\n");
    printf("Lockdown event count = %d\r\n", lockdown_events);
    printf("Only ADMIN code is accepted now\r\n");

    show_event_counter(lockdown_events);
    ThisThread::sleep_for(800ms);

    // LED behaviour: one steady ON + one blinking
    LED_LOCK = 1;

    Timer t;
    t.start();

    while (t.elapsed_time() < LOCKDOWN_DURATION) {

        // only admin override can reset
        if (admin_override_entered()) {
            mode = Mode::NORMAL;
            wrong_streak = 0;
            warning_just_finished = false;
            all_leds_off();
            printf("System reset by ADMIN override\r\n");
            printf("System returned to NORMAL mode\r\n\r\n");
            return;
        }

        // blink intermittently during lockdown
        LED_WARN = !LED_WARN;
        ThisThread::sleep_for(LOCKDOWN_BLINK_RATE);
    }

    printf("1 minute lockdown display finished\r\n");
    printf("System remains in LOCKDOWN until ADMIN override\r\n");

    // After 1 minute finishes, still remain in lockdown UNTIL admin override
    while (true) {

        if (admin_override_entered()) {
            mode = Mode::NORMAL;
            wrong_streak = 0;
            warning_just_finished = false;
            all_leds_off();
            printf("System reset by ADMIN override\r\n");
            printf("System returned to NORMAL mode\r\n\r\n");
            return;
        }

        LED_WARN = !LED_WARN;
        ThisThread::sleep_for(LOCKDOWN_BLINK_RATE);
    }
}


// 7) ------ MAIN LOOP: entry + checks + triggering modes ------

int main() {
    all_leds_off();
    clear_entry();

    printf("SECURE ACCESS CONTROLLER STARTED\r\n");
    printf("Use buttons D2 to D7 as digits 0 to 5\r\n");
    printf("USER CODE  = 1 2 3 4\r\n");
    printf("ADMIN CODE = 5 5 0 1\r\n");

    while (true) {

        // Only accept normal user code entry in NORMAL mode
        if (mode == Mode::NORMAL) {

            // read digits 0..5, build 4-digit passcode
            int digit = read_digit_press();

            if (digit >= 0) {
                entry[entry_len++] = digit;

                printf("Digit entered: %d\r\n", digit);
                print_entry();

                // When 4 digits entered, validate
                if (entry_len >= 4) {

                    printf("Checking entered code...\r\n");

                    // User code correct?
                    if (matches_code(entry, USER_CODE)) {
                        printf("USER CODE CORRECT\r\n\r\n");
                        flash_ok();
                        wrong_streak = 0;
                        warning_just_finished = false;
                    }
                    else {
                        // Wrong code entered
                        wrong_streak++;
                        printf("USER CODE WRONG\r\n");
                        printf("Wrong streak = %d\r\n\r\n", wrong_streak);

                        // 4th wrong immediately after warning => lockdown
                        if (warning_just_finished) {
                            warning_just_finished = false;
                            printf("Wrong code entered immediately after warning\r\n");
                            lockdown_mode_1min();
                        }
                        // 3 consecutive wrong => warning (30s)
                        else if (wrong_streak >= 3) {
                            wrong_streak = 3;
                            warning_mode_30s();
                        }
                    }

                    clear_entry();
                }
            }
        }

        ThisThread::sleep_for(10ms);
    }
}