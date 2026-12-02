#include <stdio.h>

int sc_turn_test(void);
void app_main(void) {
    if (sc_turn_test() == 0)
        puts("conversation turn test passed");
}
