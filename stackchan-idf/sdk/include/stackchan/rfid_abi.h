#pragma once
#include <stdint.h>
enum {
    SC_RFID_OPEN = 231,
    SC_RFID_CLOSE,
    SC_RFID_CARD,
    SC_RFID_READ_NDEF,
    SC_RFID_WRITE_TEST_URI,
    SC_RFID_AVAILABLE
};
struct sc_rfid_card {
    uint8_t length, sak, uid[10];
};
enum { SC_NDEF_EMPTY, SC_NDEF_URI, SC_NDEF_TEXT, SC_NDEF_OTHER };
struct sc_rfid_ndef {
    struct sc_rfid_card card;
    uint16_t kind, size;
    char text[512];
};
