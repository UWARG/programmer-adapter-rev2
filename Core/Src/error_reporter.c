#include "error_reporter.h"

static volatile uint32_t warning_counts[WARNING_MAX_COUNT] = {0};
volatile ErrorCode_t pending_error = ERROR_NONE;

const char* getErrorMessage(ErrorCode_t code) {
    switch (code) {
        // --- Tier 2: Runtime Error ---
        case ERROR_USB_TX_BUFFER_FULL:
            return "\a[ERR 1: USB_TX_FULL]\r\n";
        case ERROR_USB_RX_BUFFER_FULL:
            return "\a[ERR 2: USB_RX_FULL]\r\n";
        case ERROR_CAN_TX_BUFFER_FULL:
            return "\a[ERR 3: CAN_TX_FULL]\r\n";
        case ERROR_CAN_TX_RETRIES_EXCEEDED:
            return "\a[ERR 4: CAN_TX_RETRIES_EXCEEDED]\r\n";
        case ERROR_CAN_BUS_OFF:
            return "\a[ERR 13: CAN_BUS_OFF]\r\n";
            
        // --- SLCAN Protocol Strings ---
        case ERROR_SLCAN_INVALID_CMD:
            return "\a[ERR 5: SLCAN_BAD_CMD]\r\n";
        case ERROR_SLCAN_INVALID_DLC:
            return "\a[ERR 6: SLCAN_BAD_DLC]\r\n";
        case ERROR_SLCAN_LINE_BUFFER_FULL:
            return "\a[ERR 7: SLCAN_BUF_OVF]\r\n";
        case ERROR_SLCAN_INVALID_HEX:
            return "\a[ERR 8: SLCAN_BAD_HEX]\r\n";
        case ERROR_SLCAN_ENCODE_FAILED:
            return "\a[ERR 9: SLCAN_ENCODE_FAIL]\r\n";

        // --- Tier 1: Initialization Fatal Faults ---
        case ERROR_CAN_FILTER_CONFIG:
            return "\a[FATAL 10: CAN_FILTER_FAIL]\r\n";
        case ERROR_CAN_START:
            return "\a[FATAL 11: CAN_START_FAIL]\r\n";
        case ERROR_CAN_RX_NOTIFICATION:
            return "\a[FATAL 12: CAN_NOTIF_FAIL]\r\n";

        // Fallback for safetyw
        default:
            return "\a[ERR: UNKNOWN]\r\n";
    }
}

const char* getWarningMessage(WarningCode_t code) {
    switch (code) {
        case WARN_CAN_HW_OVERFLOW:
            return "[WARN: CAN_HW_OVERFLOW]";
        case WARN_USB_PMA_OVERRUN:
            return "[WARN: USB_PMA_OVERRUN]";
        case WARN_CAN_READ_FAILED:
            return "[WARN: CAN_READ_FAIL]";
        case WARN_CAN_INVALID_DLC:
            return "[WARN: CAN_INVALID_DLC]";
        case WARN_CAN_RX_BUFFER_FULL:
            return "[WARN: CAN_RX_FULL]";
        case WARN_CAN_TX_FAILED:
            return "[WARN: CAN_TX_FAILED]";
        case WARN_CAN_ARBITRATION_LOST:
            return "[WARN: CAN_ARBITRATION_LOST]";
        case WARN_CAN_ACK:
            return "[WARN: CAN_ACK]";
        case WARN_CAN_CRC:
            return "[WARN: CAN_CRC]";
        case WARN_CAN_STUFF:
            return "[WARN: CAN_STUFF]";
        case WARN_CAN_FORM:
            return "[WARN: CAN_FORM]";
        case WARN_CAN_BIT_RECESSIVE:
            return "[WARN: CAN_BIT_RECESSIVE]";
        case WARN_CAN_BIT_DOMINANT:
            return "[WARN: CAN_BIT_DOMINANT]";
        case WARN_CAN_ERROR_WARNING:
            return "[WARN: CAN_ERROR_WARNING]";
        case WARN_CAN_ERROR_PASSIVE:
            return "[WARN: CAN_ERROR_PASSIVE]";
        case WARN_CAN_BUS_OFF:
            return "[WARN: CAN_BUS_OFF]";
        default:
            return "[WARN: UNKNOWN]";
    }
}

void handle_diagnostic_request(void) {
    static char line[96];

    const char* header = "--- BRIDGE WARNING STATS ---\r\n";
    if (!usb_tx_push(&usb_tx_buffer, header, (uint16_t)__builtin_strlen(header))) {
        return;
    }

    for (uint16_t i = 0U; i < WARNING_MAX_COUNT; i++) {
        WarningCode_t code = (WarningCode_t)i;
        uint32_t count = warning_counts[i];

        int len = snprintf(line, sizeof(line), "%s - Count: %lu\r\n",
                           getWarningMessage(code), (unsigned long)count);

        if (len > 0 && len < (int)sizeof(line)) {
            if (!usb_tx_push(&usb_tx_buffer, line, (uint16_t)len)) {
                report_tier2_runtime(ERROR_USB_TX_BUFFER_FULL);
                break;
            }
        }
    }
}

void report_tier1_fatal(ErrorCode_t error_code) {
    CAN_SafeShutdown();

    USBD_CDC_HandleTypeDef *hcdc = (USBD_CDC_HandleTypeDef *)hUsbDeviceFS.pClassData;

    const char* error_mssg = getErrorMessage(error_code);
    usb_tx_push_error(&usb_tx_buffer, error_mssg, strlen(error_mssg));

    uint32_t safety_timeout = 2000000; // Generous fallback counter (e.g., ~100-200ms)
    
    while (safety_timeout > 0U) {
        bool sw_buffer_empty = CBIsEmpty(&usb_tx_buffer);
        bool hw_idle = (hcdc->TxState == 0U);

        if (sw_buffer_empty && hw_idle) {
            break;
        }

        hcdc = (USBD_CDC_HandleTypeDef *)hUsbDeviceFS.pClassData;
        safety_timeout--;
    }

    __disable_irq();

    CBreset(&usb_rx_buffer);
    CANQreset(&can_tx_queue);
    CANQreset(&can_rx_queue);

    while (1) {
        __NOP();
    }
}

void report_tier2_runtime(ErrorCode_t error_code) {
    const char* error_mssg = getErrorMessage(error_code);
    usb_tx_push_error(&usb_tx_buffer, error_mssg, strlen(error_mssg));

    CBreset(&usb_rx_buffer);
    CANQreset(&can_tx_queue);
    CANQreset(&can_rx_queue);

    current_bridge_state = BRIDGE_STATE_WAITING_FOR_SYNC;
}

void report_warning(WarningCode_t warning_code) {
    if (warning_code < WARNING_MAX_COUNT) {
        warning_counts[warning_code]++;
    }
}

void flag_error(ErrorCode_t e) {
    uint32_t primask = __get_PRIMASK();
    __disable_irq();
    if (pending_error == ERROR_NONE) {   // first error wins
        pending_error = e;
    }
    __set_PRIMASK(primask);
}