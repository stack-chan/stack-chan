#include <board/board.hpp>
#include <esp_log.h>
#include <nvs_flash.h>

void stackchan_mod_start(stackchan::board::Board& board);

extern "C" void app_main()
{
    ESP_ERROR_CHECK(nvs_flash_init());
    static auto board = stackchan::board::Board::begin();
    if (!board) {
        ESP_LOGE("stackchan", "Board initialization failed (%d)", static_cast<int>(board.error()));
        return;
    }
    stackchan_mod_start(*board);
}
