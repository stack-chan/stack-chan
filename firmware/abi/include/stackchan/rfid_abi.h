#pragma once
#include <stdint.h>
#define SC_RFID_OPEN 231u
#define SC_RFID_CLOSE 232u
#define SC_RFID_CARD 233u
#define SC_RFID_READ_NDEF 234u
#define SC_RFID_WRITE_TEST_URI 235u
#define SC_RFID_AVAILABLE 236u
struct sc_rfid_card {
    uint8_t length, sak, uid[10];
};
#define SC_NDEF_EMPTY 0u
#define SC_NDEF_URI 1u
#define SC_NDEF_TEXT 2u
#define SC_NDEF_OTHER 3u
struct sc_rfid_ndef {
    struct sc_rfid_card card;
    uint16_t kind, size;
    char text[512];
};
